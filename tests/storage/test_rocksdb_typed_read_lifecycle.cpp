#include "storage/rocksdb_wrapper.h"
#include "storage/history_manager.h"
#include "storage/mvcc_store.h"
#include "storage/storage_engine.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <rocksdb/env.h>
#include <rocksdb/utilities/checkpoint.h>
#include <rocksdb/utilities/transaction_db.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#if defined(__has_include)
#if __has_include(<rocksdb/utilities/backup_engine.h>)
#define THEMIS_TEST_HAS_ROCKSDB_BACKUP 1
#else
#define THEMIS_TEST_HAS_ROCKSDB_BACKUP 0
#endif
#else
#define THEMIS_TEST_HAS_ROCKSDB_BACKUP 0
#endif

namespace {

using themis::RocksDBWrapper;
namespace errors = themis::errors;

class ReadControlState {
public:
    std::atomic<bool> block_reads{false};
    std::atomic<bool> fail_reads{false};
    std::atomic<bool> fail_next_read{false};
    std::atomic<bool> read_started{false};
    std::atomic<bool> release_read{false};
    std::mutex mutex;
    std::condition_variable cv;
};

class ControlledRandomAccessFile final : public rocksdb::RandomAccessFile {
public:
    ControlledRandomAccessFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        std::shared_ptr<ReadControlState> control)
        : delegate_(std::move(delegate)), control_(std::move(control)) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        if (control_->fail_reads.load(std::memory_order_acquire)) {
            return rocksdb::Status::IOError("deterministic test read failure");
        }
        if (control_->fail_next_read.exchange(
                false, std::memory_order_acq_rel)) {
            return rocksdb::Status::IOError(
                "deterministic one-shot test read failure");
        }
        if (control_->block_reads.load(std::memory_order_acquire)) {
            control_->read_started.store(true, std::memory_order_release);
            control_->cv.notify_all();
            std::unique_lock<std::mutex> lock(control_->mutex);
            control_->cv.wait(lock, [this] {
                return control_->release_read.load(std::memory_order_acquire);
            });
        }
        return delegate_->Read(offset, bytes, result, scratch);
    }

    rocksdb::Status Prefetch(
        uint64_t offset, size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    std::shared_ptr<ReadControlState> control_;
};

class ControlledReadEnv final : public rocksdb::EnvWrapper {
public:
    explicit ControlledReadEnv(std::shared_ptr<ReadControlState> control)
        : EnvWrapper(rocksdb::Env::Default()), control_(std::move(control)) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<ControlledRandomAccessFile>(
            std::move(*result), control_);
        return status;
    }

private:
    std::shared_ptr<ReadControlState> control_;
};

class WalSyncFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_release);
    }

    bool consume() noexcept {
        if (!armed_.exchange(false, std::memory_order_acq_rel)) {
            return false;
        }
        triggered_.store(true, std::memory_order_release);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class WalSyncFaultFile final : public rocksdb::WritableFileWrapper {
public:
    WalSyncFaultFile(std::unique_ptr<rocksdb::WritableFile> target,
                     WalSyncFailure& failure)
        : rocksdb::WritableFileWrapper(target.get()),
          target_(std::move(target)),
          failure_(failure) {}

    rocksdb::Status Sync() override {
        if (failure_.consume()) {
            return rocksdb::Status::IOError(
                "injected local commit WAL sync failure");
        }
        return rocksdb::WritableFileWrapper::Sync();
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    WalSyncFailure& failure_;
};

class WalSyncFaultEnv final : public rocksdb::EnvWrapper {
public:
    explicit WalSyncFaultEnv(WalSyncFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = rocksdb::EnvWrapper::NewWritableFile(
            filename, result, options);
        constexpr std::string_view suffix = ".log";
        if (status.ok() && filename.size() >= suffix.size() &&
            filename.compare(
                filename.size() - suffix.size(), suffix.size(), suffix) == 0) {
            *result = std::make_unique<WalSyncFaultFile>(
                std::move(*result), failure_);
        }
        return status;
    }

private:
    WalSyncFailure& failure_;
};

class RocksDbTypedReadLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-rocksdb-typed-read-" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count()));
        std::filesystem::create_directories(path_);
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
        std::filesystem::remove(
            path_.string() + ".themis-rocksdb-owner.lock", ignored);
        std::filesystem::remove_all(
            path_.string() + ".restore-staging", ignored);
        std::filesystem::remove_all(
            path_.string() + ".pre-restore", ignored);
        std::filesystem::remove(
            path_.string() + ".restore-transaction", ignored);
        std::filesystem::remove_all(
            path_.string() + ".backup-restore-materialized", ignored);
        std::filesystem::remove_all(
            path_.string() + ".pitr-pre-restore", ignored);
        std::filesystem::remove_all(
            path_.string() + ".pitr-failed-target", ignored);
        std::filesystem::remove(
            path_.string() + ".pitr-transaction", ignored);
        std::filesystem::remove_all(
            path_.string() + "-engine", ignored);
        std::filesystem::remove_all(
            path_.string() + "-external-wal", ignored);
        std::filesystem::remove_all(
            path_.string() + "-external-sst", ignored);
        std::filesystem::remove_all(
            path_.string() + "-external-checkpoint", ignored);
        std::filesystem::remove_all(
            path_.string() + "-backup-external-wal", ignored);
        std::filesystem::remove_all(
            path_.string() + "-backup-external-sst", ignored);
        std::filesystem::remove_all(
            path_.string() + "-external-backup", ignored);
    }

    RocksDBWrapper::Config config() const {
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.memtable_size_mb = 8;
        config.block_cache_size_mb = 1;
        config.enable_blobdb = false;
        config.enable_blob_streaming = false;
        return config;
    }

    std::filesystem::path path_;
};

TEST_F(RocksDbTypedReadLifecycleTest,
       LocalDurabilityReflectsEffectiveWriteOptions) {
    auto cfg = config();
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    EXPECT_EQ(db.localWriteDurability(),
              RocksDBWrapper::LocalWriteDurability::AsyncWal);

    auto durable = db.beginDurableTransaction();
    ASSERT_NE(durable, nullptr);
    EXPECT_EQ(durable->durability(),
              RocksDBWrapper::LocalWriteDurability::SynchronousWal);
    ASSERT_TRUE(durable->put("durable", std::vector<uint8_t>{1}));
    EXPECT_EQ(durable->commitWithOutcome(),
              RocksDBWrapper::CommitOutcome::Committed);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       UnsupportedDurabilityFailsClosed) {
    auto cfg = config();
    cfg.enable_wal = false;
    cfg.force_sync_on_write = true;
    RocksDBWrapper db(cfg);

    EXPECT_FALSE(db.open());
    EXPECT_FALSE(db.isOpen());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       DurableTransactionIsUnavailableWithoutWal) {
    auto cfg = config();
    cfg.enable_wal = false;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    EXPECT_EQ(db.localWriteDurability(),
              RocksDBWrapper::LocalWriteDurability::WalDisabled);
    EXPECT_EQ(db.beginDurableTransaction(), nullptr);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SynchronousCommitSyncFailureIsExplicitAndFailClosed) {
    WalSyncFailure failure;
    WalSyncFaultEnv env(failure);
    auto cfg = config();
    cfg.env = &env;
    cfg.force_sync_on_write = true;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    auto txn = db.beginTransaction();
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->put("sync-failure", std::vector<uint8_t>{7}));
    failure.arm();
    EXPECT_EQ(txn->commitWithOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_EQ(txn->getLastCommitOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_TRUE(failure.triggered());
    txn.reset();

    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());
    // The failed sync is indeterminate; only observe that recovery remains
    // readable, without interpreting either presence or absence as fallback.
    ASSERT_TRUE(db.get("sync-failure"));
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SynchronousWriteBatchSyncFailureIsExplicit) {
    WalSyncFailure failure;
    WalSyncFaultEnv env(failure);
    auto cfg = config();
    cfg.env = &env;
    cfg.force_sync_on_write = true;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    auto batch = db.createWriteBatch();
    ASSERT_NE(batch, nullptr);
    ASSERT_TRUE(batch->putChecked("batch-sync", std::vector<uint8_t>{1}));
    failure.arm();
    EXPECT_EQ(batch->commitWithOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_EQ(batch->getLastCommitOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_TRUE(failure.triggered());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SynchronousWriteBatchWithIndexSyncFailureIsExplicit) {
    WalSyncFailure failure;
    WalSyncFaultEnv env(failure);
    auto cfg = config();
    cfg.env = &env;
    cfg.force_sync_on_write = true;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    auto batch = db.createWriteBatchWithIndex();
    ASSERT_NE(batch, nullptr);
    ASSERT_TRUE(batch->putChecked(
        "indexed-batch-sync", std::vector<uint8_t>{2}));
    failure.arm();
    EXPECT_EQ(batch->commitWithOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_EQ(batch->getLastCommitOutcome(),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_TRUE(failure.triggered());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SynchronousDirectWriteSyncFailureIsExplicit) {
    WalSyncFailure failure;
    WalSyncFaultEnv env(failure);
    auto cfg = config();
    cfg.env = &env;
    cfg.force_sync_on_write = true;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    failure.arm();
    EXPECT_EQ(db.putWithOutcome(
                  "direct-sync", std::vector<uint8_t>{3}),
              RocksDBWrapper::CommitOutcome::DurabilityUnconfirmed);
    EXPECT_TRUE(failure.triggered());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CheckedBatchAdmissionRejectsForbiddenMutationWithoutFallback) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());

    auto batch = db.createWriteBatch();
    ASSERT_NE(batch, nullptr);
    batch->put("ordinary", std::vector<uint8_t>{1});
    EXPECT_FALSE(batch->putChecked(
        "node:forbidden", std::vector<uint8_t>{2}));
    EXPECT_EQ(batch->commitWithOutcome(),
              RocksDBWrapper::CommitOutcome::Failed);
    const auto ordinary = db.get("ordinary");
    ASSERT_TRUE(ordinary);
    EXPECT_FALSE(ordinary.value());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SingleAndMultiGetPreserveFoundNotFoundCardinalityAndOrder) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("a", std::string("A")));
    ASSERT_TRUE(db.put("empty", std::vector<uint8_t>{}));

    auto found = db.get("a");
    ASSERT_TRUE(found);
    ASSERT_TRUE(found.value());
    EXPECT_EQ(*found.value(), (std::vector<uint8_t>{'A'}));

    auto missing = db.get("missing");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing.value());

    auto empty = db.get("empty");
    ASSERT_TRUE(empty);
    ASSERT_TRUE(empty.value());
    EXPECT_TRUE(empty.value()->empty());

    const std::vector<std::string> keys{
        "missing", "a", "a", "empty", "later-missing"};
    auto batch = db.multiGet(keys);
    ASSERT_TRUE(batch);
    ASSERT_EQ(batch.value().size(), keys.size());
    ASSERT_TRUE(batch.value()[0]);
    EXPECT_FALSE(batch.value()[0].value());
    ASSERT_TRUE(batch.value()[1]);
    EXPECT_EQ(batch.value()[1].value(),
              (std::optional<std::vector<uint8_t>>{
                  std::vector<uint8_t>{'A'}}));
    ASSERT_TRUE(batch.value()[2]);
    EXPECT_EQ(batch.value()[2].value(), batch.value()[1].value());
    ASSERT_TRUE(batch.value()[3]);
    ASSERT_TRUE(batch.value()[3].value());
    EXPECT_TRUE(batch.value()[3].value()->empty());
    ASSERT_TRUE(batch.value()[4]);
    EXPECT_FALSE(batch.value()[4].value());

    auto empty_batch = db.multiGet({});
    ASSERT_TRUE(empty_batch);
    EXPECT_TRUE(empty_batch.value().empty());

    std::vector<std::string> large_keys;
    large_keys.reserve(4096);
    for (size_t i = 0; i < 4096; ++i) {
        large_keys.push_back((i % 11 == 0)
                                 ? "missing-" + std::to_string(i)
                                 : "a");
    }
    auto large_batch = db.multiGet(large_keys);
    ASSERT_TRUE(large_batch);
    ASSERT_EQ(large_batch.value().size(), large_keys.size());
    for (size_t i = 0; i < large_keys.size(); ++i) {
        ASSERT_TRUE(large_batch.value()[i]);
        EXPECT_EQ(large_batch.value()[i].value().has_value(),
                  i % 11 != 0);
    }
}

TEST_F(RocksDbTypedReadLifecycleTest, ClosedDatabaseIsOuterNotFoundFailure) {
    RocksDBWrapper db(config());
    auto single = db.get("key");
    ASSERT_FALSE(single);
    EXPECT_EQ(single.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto batch = db.multiGet({"key", "key"});
    ASSERT_FALSE(batch);
    EXPECT_EQ(batch.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto async_batch = db.multiGetWithAsyncIO({"key"});
    ASSERT_FALSE(async_batch);
    EXPECT_EQ(async_batch.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto blob = db.getBlob("key");
    ASSERT_FALSE(blob);
    EXPECT_EQ(blob.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    const auto prefix_scan =
        db.scanPrefix("key", [](std::string_view, std::string_view) {
            return true;
        });
    ASSERT_FALSE(prefix_scan);
    EXPECT_EQ(prefix_scan.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    for (const auto& scan : {
             db.scanWithAsyncIO("key"),
             db.rangeQueryWithAsyncIO("key", "key~"),
             db.reverseScanWithAsyncIO("key")}) {
        EXPECT_FALSE(scan);
        EXPECT_EQ(scan.error().code(),
                  errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    }
}

TEST_F(RocksDbTypedReadLifecycleTest,
       InjectedIoErrorRemainsPerKeyForSynchronousAndAsyncMultiGet) {
    auto control = std::make_shared<ReadControlState>();
    ControlledReadEnv env(control);
    auto cfg = config();
    cfg.env = &env;
    cfg.disable_wal_for_benchmark = true;

    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("stable", std::vector<uint8_t>(2 * 1024 * 1024, 0x5a)));
    db.flush();
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    control->fail_reads.store(true, std::memory_order_release);
    auto single = db.get("stable");
    ASSERT_FALSE(single);
    EXPECT_EQ(single.error().code(), errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    auto batch = db.multiGet({"stable", "missing", "stable"});
    ASSERT_TRUE(batch);
    ASSERT_EQ(batch.value().size(), 3u);
    ASSERT_FALSE(batch.value()[0]);
    EXPECT_EQ(batch.value()[0].error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    if (batch.value()[1]) {
        EXPECT_FALSE(batch.value()[1].value());
    } else {
        EXPECT_EQ(batch.value()[1].error().code(),
                  errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    }
    ASSERT_FALSE(batch.value()[2]);
    EXPECT_EQ(batch.value()[2].error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    auto async_batch =
        db.multiGetWithAsyncIO({"stable", "missing", "stable"});
    ASSERT_TRUE(async_batch);
    ASSERT_EQ(async_batch.value().size(), 3u);
    ASSERT_FALSE(async_batch.value()[0]);
    EXPECT_EQ(async_batch.value()[0].error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    if (async_batch.value()[1]) {
        EXPECT_FALSE(async_batch.value()[1].value());
    } else {
        EXPECT_EQ(async_batch.value()[1].error().code(),
                  errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    }
    ASSERT_FALSE(async_batch.value()[2]);
    EXPECT_EQ(async_batch.value()[2].error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    auto blob = db.getBlob("stable");
    ASSERT_FALSE(blob);
    EXPECT_EQ(blob.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    auto prefix_scan = db.scanPrefix(
        "", [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(prefix_scan);
    EXPECT_EQ(prefix_scan.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    auto async_scan = db.scanWithAsyncIO("", 100);
    ASSERT_FALSE(async_scan);
    EXPECT_EQ(async_scan.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    auto async_range = db.rangeQueryWithAsyncIO("", "zz");
    ASSERT_FALSE(async_range);
    EXPECT_EQ(async_range.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    auto async_reverse = db.reverseScanWithAsyncIO("", 100);
    ASSERT_FALSE(async_reverse);
    EXPECT_EQ(async_reverse.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       ConsumerPointIterationAndListPreserveInjectedIoIdentity) {
    auto control = std::make_shared<ReadControlState>();
    ControlledReadEnv env(control);
    auto cfg = config();
    cfg.env = &env;
    cfg.disable_wal_for_benchmark = true;
    auto db = std::make_shared<RocksDBWrapper>(cfg);
    ASSERT_TRUE(db->open());

    themis::MVCCStore mvcc(db);
    themis::HistoryManager history(db);
    themis::ConflictManager conflicts(db);

    const auto mvcc_ts =
        mvcc.putChecked("fault-mvcc", std::vector<uint8_t>{1, 2});
    ASSERT_TRUE(mvcc_ts);
    themis::HistoryRecord history_record;
    history_record.base_key = "fault-history";
    history_record.timestamp = themis::HLCTimestamp(1234);
    history_record.op = "put";
    history_record.value = {3, 4};
    ASSERT_TRUE(db->putChecked(
        themis::HistoryManager::historyKey(
            history_record.base_key, history_record.timestamp),
        themis::HistoryManager::serializeHistoryRecord(history_record)));

    themis::ConflictRecord conflict;
    conflict.conflict_id = "fault-conflict";
    conflict.base_key = "fault-conflict-key";
    conflict.detected_at = themis::HLCTimestamp(1235);
    ASSERT_TRUE(db->putChecked(
        themis::ConflictManager::conflictKey(conflict.conflict_id),
        themis::ConflictManager::serializeConflictRecord(conflict)));
    db->flush();
    ASSERT_TRUE(db->close());
    ASSERT_TRUE(db->open());

    control->fail_reads.store(true, std::memory_order_release);
    const auto mvcc_read = mvcc.getAtTimestamp(
        "fault-mvcc", mvcc_ts.value());
    ASSERT_FALSE(mvcc_read);
    EXPECT_EQ(mvcc_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    try {
        mvcc.scanVersions(
            "fault-mvcc",
            [](const themis::MVCCStore::VersionEntry&) { return true; });
        FAIL() << "MVCC iteration discarded the injected read failure";
    } catch (const themis::StorageReadException& error) {
        EXPECT_EQ(error.error().code(),
                  errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    }

    const auto history_read =
        history.getAtTimestamp("fault-history", themis::HLCTimestamp(UINT64_MAX));
    ASSERT_FALSE(history_read);
    EXPECT_EQ(history_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    const auto history_list = history.listVersions("fault-history");
    ASSERT_FALSE(history_list);
    EXPECT_EQ(history_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    const auto conflict_read = conflicts.getConflict("fault-conflict");
    ASSERT_FALSE(conflict_read);
    EXPECT_EQ(conflict_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    const auto conflict_list = conflicts.listConflicts();
    ASSERT_FALSE(conflict_list);
    EXPECT_EQ(conflict_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       HistorySeekFailureIsNotReplacedBySeekToLastSuccess) {
    auto control = std::make_shared<ReadControlState>();
    ControlledReadEnv env(control);
    auto cfg = config();
    cfg.env = &env;
    cfg.disable_wal_for_benchmark = true;
    auto db = std::make_shared<RocksDBWrapper>(cfg);
    ASSERT_TRUE(db->open());

    themis::HistoryRecord record;
    record.base_key = "one-shot-history";
    record.timestamp = themis::HLCTimestamp(50);
    record.op = "put";
    record.value = {1};
    ASSERT_TRUE(db->putChecked(
        themis::HistoryManager::historyKey(
            record.base_key, record.timestamp),
        themis::HistoryManager::serializeHistoryRecord(record)));
    db->flush();
    ASSERT_TRUE(db->close());
    ASSERT_TRUE(db->open());

    control->fail_next_read.store(true, std::memory_order_release);
    themis::HistoryManager history(db);
    const auto result = history.getAtTimestamp(
        record.base_key, themis::HLCTimestamp(UINT64_MAX));
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_FALSE(control->fail_next_read.load(std::memory_order_acquire));
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CheckedWritesAndArtifactsPreserveIoWithoutPublishingGeneratedIds) {
    WalSyncFailure failure;
    WalSyncFaultEnv env(failure);
    auto cfg = config();
    cfg.env = &env;
    cfg.force_sync_on_write = true;
    auto db = std::make_shared<RocksDBWrapper>(cfg);
    ASSERT_TRUE(db->open());

    failure.arm();
    const auto wrapper_write =
        db->putChecked("write-fault", std::vector<uint8_t>{1});
    ASSERT_FALSE(wrapper_write);
    EXPECT_EQ(wrapper_write.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    themis::MVCCStore mvcc(db);
    failure.arm();
    const auto mvcc_write =
        mvcc.putChecked("mvcc-write-fault", std::vector<uint8_t>{2});
    ASSERT_FALSE(mvcc_write);
    EXPECT_EQ(mvcc_write.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);

    themis::ConflictManager conflicts(db);
    themis::ConflictRecord conflict;
    conflict.base_key = "artifact-key";
    conflict.type = "busy";
    failure.arm();
    const auto artifact = conflicts.storeConflict(conflict);
    ASSERT_FALSE(artifact);
    EXPECT_EQ(artifact.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_TRUE(conflict.conflict_id.empty());
    EXPECT_EQ(conflict.detected_at.value, 0u);

    themis::ConflictSet conflict_set;
    conflict_set.affected_keys = {"artifact-key"};
    failure.arm();
    const auto set_artifact = conflicts.storeConflictSet(conflict_set);
    ASSERT_FALSE(set_artifact);
    EXPECT_EQ(set_artifact.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_TRUE(conflict_set.conflict_set_id.empty());
    EXPECT_EQ(conflict_set.detected_at.value, 0u);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       MalformedHistoryAndConflictRecordsAreCorruptionNotAbsence) {
    auto db = std::make_shared<RocksDBWrapper>(config());
    ASSERT_TRUE(db->open());
    themis::HistoryManager history(db);
    themis::ConflictManager conflicts(db);

    const auto history_key = themis::HistoryManager::historyKey(
        "malformed-history", themis::HLCTimestamp(7));
    auto malformed_history = themis::HistoryManager::serializeHistoryRecord({
        1, "malformed-history", themis::HLCTimestamp(7), "put", {1}, 0});
    malformed_history.back() ^= 0x80;
    ASSERT_TRUE(db->putChecked(history_key, malformed_history));

    themis::ConflictRecord conflict;
    conflict.conflict_id = "malformed-conflict";
    conflict.base_key = "key";
    conflict.detected_at = themis::HLCTimestamp(8);
    auto malformed_conflict =
        themis::ConflictManager::serializeConflictRecord(conflict);
    malformed_conflict.back() ^= 0x80;
    ASSERT_TRUE(db->putChecked(
        themis::ConflictManager::conflictKey(conflict.conflict_id),
        malformed_conflict));

    themis::ConflictSet conflict_set;
    conflict_set.conflict_set_id = "malformed-set";
    conflict_set.detected_at = themis::HLCTimestamp(9);
    auto malformed_set =
        themis::ConflictManager::serializeConflictSet(conflict_set);
    malformed_set.back() ^= 0x80;
    ASSERT_TRUE(db->putChecked(
        themis::ConflictManager::conflictSetKey(
            conflict_set.conflict_set_id),
        malformed_set));

    for (const auto& outcome :
         {history.getAtTimestamp(
              "malformed-history", themis::HLCTimestamp(UINT64_MAX)),
          history.getAtTimestamp("absent-history",
                                 themis::HLCTimestamp(UINT64_MAX))}) {
        if (outcome) {
            EXPECT_FALSE(outcome.value());
        } else {
            EXPECT_EQ(outcome.error().code(),
                      errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        }
    }
    const auto history_list = history.listVersions("malformed-history");
    ASSERT_FALSE(history_list);
    EXPECT_EQ(history_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    const auto conflict_read = conflicts.getConflict("malformed-conflict");
    ASSERT_FALSE(conflict_read);
    EXPECT_EQ(conflict_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    const auto conflict_list = conflicts.listConflicts();
    ASSERT_FALSE(conflict_list);
    EXPECT_EQ(conflict_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    const auto set_read = conflicts.getConflictSet("malformed-set");
    ASSERT_FALSE(set_read);
    EXPECT_EQ(set_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    const auto set_list = conflicts.listConflictSets();
    ASSERT_FALSE(set_list);
    EXPECT_EQ(set_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       InvalidPayloadIdentifiersAndMetadataAreRejected) {
    themis::HistoryRecord invalid_history;
    invalid_history.base_key = "history-key";
    invalid_history.timestamp = themis::HLCTimestamp(10);
    invalid_history.op = "put";

    invalid_history.version = 2;
    auto encoded =
        themis::HistoryManager::serializeHistoryRecord(invalid_history);
    EXPECT_FALSE(themis::HistoryManager::deserializeHistoryRecord(
        std::string_view(
            reinterpret_cast<const char*>(encoded.data()), encoded.size())));

    invalid_history.version = 1;
    invalid_history.op = "invalid";
    encoded = themis::HistoryManager::serializeHistoryRecord(invalid_history);
    EXPECT_FALSE(themis::HistoryManager::deserializeHistoryRecord(
        std::string_view(
            reinterpret_cast<const char*>(encoded.data()), encoded.size())));

    themis::ConflictRecord invalid_conflict;
    invalid_conflict.base_key = "conflict-key";
    auto conflict_bytes =
        themis::ConflictManager::serializeConflictRecord(invalid_conflict);
    EXPECT_FALSE(themis::ConflictManager::deserializeConflictRecord(
        std::string_view(
            reinterpret_cast<const char*>(conflict_bytes.data()),
            conflict_bytes.size())));

    themis::ConflictSet invalid_set;
    auto set_bytes =
        themis::ConflictManager::serializeConflictSet(invalid_set);
    EXPECT_FALSE(themis::ConflictManager::deserializeConflictSet(
        std::string_view(
            reinterpret_cast<const char*>(set_bytes.data()),
            set_bytes.size())));

    auto db = std::make_shared<RocksDBWrapper>(config());
    ASSERT_TRUE(db->open());
    themis::HistoryManager history(db);
    themis::ConflictManager conflicts(db);

    themis::HistoryRecord stored_history;
    stored_history.base_key = "payload-history";
    stored_history.timestamp = themis::HLCTimestamp(11);
    stored_history.op = "put";
    ASSERT_TRUE(db->putChecked(
        themis::HistoryManager::historyKey(
            "key-history", stored_history.timestamp),
        themis::HistoryManager::serializeHistoryRecord(stored_history)));
    auto history_read =
        history.getAtTimestamp("key-history", themis::HLCTimestamp(11));
    ASSERT_FALSE(history_read);
    EXPECT_EQ(history_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    themis::ConflictRecord stored_conflict;
    stored_conflict.conflict_id = "payload-conflict";
    stored_conflict.base_key = "conflict-key";
    ASSERT_TRUE(db->putChecked(
        themis::ConflictManager::conflictKey("key-conflict"),
        themis::ConflictManager::serializeConflictRecord(stored_conflict)));
    auto conflict_read = conflicts.getConflict("key-conflict");
    ASSERT_FALSE(conflict_read);
    EXPECT_EQ(conflict_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    themis::ConflictSet stored_set;
    stored_set.conflict_set_id = "payload-set";
    ASSERT_TRUE(db->putChecked(
        themis::ConflictManager::conflictSetKey("key-set"),
        themis::ConflictManager::serializeConflictSet(stored_set)));
    auto set_read = conflicts.getConflictSet("key-set");
    ASSERT_FALSE(set_read);
    EXPECT_EQ(set_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       InvalidHistoryAndConflictWritesFailBeforePersistence) {
    auto db = std::make_shared<RocksDBWrapper>(config());
    ASSERT_TRUE(db->open());
    themis::HistoryManager history(db);

    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn);
    const auto empty_put =
        history.recordPut(*txn, "", std::vector<uint8_t>{1});
    ASSERT_FALSE(empty_put);
    EXPECT_EQ(empty_put.error().code(),
              errors::ErrorCode::ERR_STORAGE_INVALID_STATE);
    const auto empty_del = history.recordDel(*txn, "");
    ASSERT_FALSE(empty_del);
    EXPECT_EQ(empty_del.error().code(),
              errors::ErrorCode::ERR_STORAGE_INVALID_STATE);
    txn->rollback();

    themis::ConflictManager conflicts(db);
    themis::ConflictRecord empty_base;
    empty_base.conflict_id = "invalid-empty-base";
    empty_base.type = "busy";
    const auto invalid_base = conflicts.storeConflict(empty_base);
    ASSERT_FALSE(invalid_base);
    EXPECT_EQ(invalid_base.error().code(),
              errors::ErrorCode::ERR_STORAGE_INVALID_STATE);

    themis::ConflictRecord invalid_type;
    invalid_type.conflict_id = "invalid-type";
    invalid_type.base_key = "key";
    invalid_type.type = "unknown";
    const auto invalid_type_result =
        conflicts.storeConflict(invalid_type);
    ASSERT_FALSE(invalid_type_result);
    EXPECT_EQ(invalid_type_result.error().code(),
              errors::ErrorCode::ERR_STORAGE_INVALID_STATE);

    const auto empty_base_read =
        conflicts.getConflict("invalid-empty-base");
    ASSERT_TRUE(empty_base_read);
    EXPECT_FALSE(empty_base_read.value());
    const auto invalid_type_read =
        conflicts.getConflict("invalid-type");
    ASSERT_TRUE(invalid_type_read);
    EXPECT_FALSE(invalid_type_read.value());
    const auto versions = history.listVersions("");
    ASSERT_TRUE(versions);
    EXPECT_TRUE(versions.value().empty());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       StorageEngineUnavailableIsDistinctFromMissing) {
    auto engine = themis::StorageEngine::createDefault();
    ASSERT_TRUE(engine->open(path_.string() + "-engine-outcomes"));
    const auto absent = engine->get("absent");
    ASSERT_FALSE(absent);
    EXPECT_EQ(absent.error().code(),
              errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND);

    engine->close();
    const auto unavailable_read = engine->get("absent");
    ASSERT_FALSE(unavailable_read);
    EXPECT_EQ(unavailable_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    const auto unavailable_write = engine->put("key", "value");
    ASSERT_FALSE(unavailable_write);
    EXPECT_EQ(unavailable_write.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    const auto unavailable_scan = engine->scanPrefix(
        "key", [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(unavailable_scan);
    EXPECT_EQ(unavailable_scan.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       StorageEngineCallbackReentryObservesClosingWithoutDeadlock) {
    auto engine = themis::StorageEngine::createDefault();
    ASSERT_TRUE(engine->open((path_.string() + "-engine")));
    ASSERT_TRUE(engine->put("scan-key", "value"));

    std::promise<void> close_finished;
    std::future<void> close_future = close_finished.get_future();
    std::atomic<bool> closing_observed{false};
    std::atomic<errors::ErrorCode> reentry_code{
        errors::ErrorCode::ERR_UNKNOWN};

    auto scan = engine->scanPrefix(
        "scan-key",
        [&](std::string_view, std::string_view) {
            std::thread closer([&] {
                engine->close();
                close_finished.set_value();
            });
            closer.detach();

            while (engine->rawDBShared()) {
                std::this_thread::yield();
            }

            closing_observed.store(true, std::memory_order_release);

            auto reentry = engine->get("scan-key");
            if (!reentry) {
                reentry_code.store(
                    reentry.error().code(), std::memory_order_release);
            }
            return true;
        });

    ASSERT_TRUE(scan);
    ASSERT_TRUE(closing_observed.load(std::memory_order_acquire));
    EXPECT_EQ(close_future.wait_for(std::chrono::seconds(5)),
              std::future_status::ready);
    EXPECT_EQ(reentry_code.load(std::memory_order_acquire),
              errors::ErrorCode::ERR_STORAGE_CLOSING);

    auto after_close = engine->get("scan-key");
    ASSERT_FALSE(after_close);
    EXPECT_EQ(after_close.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       StorageEngineCloseFromOwnScanCallbackDoesNotDeadlock) {
    auto engine = themis::StorageEngine::createDefault();
    ASSERT_TRUE(engine->open(path_.string() + "-engine-reentrant-close"));
    ASSERT_TRUE(engine->put("scan-key", "value"));

    auto future = std::async(std::launch::async, [&] {
        return engine->scanPrefix(
            "scan-key",
            [&](std::string_view, std::string_view) {
                engine->close();
                return true;
            });
    });

    ASSERT_EQ(future.wait_for(std::chrono::seconds(5)),
              std::future_status::ready);
    auto scan = future.get();
    ASSERT_TRUE(scan);
    auto after_close = engine->get("scan-key");
    ASSERT_FALSE(after_close);
    EXPECT_EQ(after_close.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       BlobLayoutSmallToLargeSurvivesReopenAndRemovesRegularValue) {
    auto cfg = config();
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 1024;
    cfg.blob_chunk_size_bytes = 4096;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    const std::vector<uint8_t> small(128, 0x11);
    const std::vector<uint8_t> large(10 * 1024, 0x22);
    ASSERT_TRUE(db.putBlob("layout", small));
    ASSERT_TRUE(db.putBlob("layout", large));
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    auto blob = db.getBlob("layout");
    ASSERT_TRUE(blob);
    ASSERT_TRUE(blob.value());
    EXPECT_EQ(*blob.value(), large);
    auto regular = db.get("layout");
    ASSERT_TRUE(regular);
    EXPECT_FALSE(regular.value());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       BlobLayoutLargeToSmallSurvivesReopenAndRemovesManifestAndChunks) {
    auto cfg = config();
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 1024;
    cfg.blob_chunk_size_bytes = 4096;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    const std::vector<uint8_t> large(10 * 1024, 0x33);
    const std::vector<uint8_t> small(128, 0x44);
    ASSERT_TRUE(db.putBlob("layout", large));
    ASSERT_TRUE(db.putBlob("layout", small));
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    auto blob = db.getBlob("layout");
    ASSERT_TRUE(blob);
    ASSERT_TRUE(blob.value());
    EXPECT_EQ(*blob.value(), small);
    auto manifest = db.get("__tmbs_m__:layout");
    ASSERT_TRUE(manifest);
    EXPECT_FALSE(manifest.value());
    std::size_t stale_chunks = 0;
    auto scan = db.scanPrefix(
        "__tmbs_c__:layout:",
        [&](std::string_view, std::string_view) {
            ++stale_chunks;
            return true;
        });
    ASSERT_TRUE(scan);
    EXPECT_EQ(stale_chunks, 0u);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       MissingAndCorruptBlobChunksReturnTypedCorruptionAfterReopen) {
    auto cfg = config();
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 1024;
    cfg.blob_chunk_size_bytes = 4096;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    const std::vector<uint8_t> payload(10 * 1024, 0x55);
    ASSERT_TRUE(db.putBlob("missing", payload));
    ASSERT_TRUE(db.putBlob("corrupt", payload));
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.del("__tmbs_c__:missing:000001"));
    ASSERT_TRUE(db.put(
        "__tmbs_c__:corrupt:000001", std::vector<uint8_t>{0x01}));
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    auto missing = db.getBlob("missing");
    ASSERT_FALSE(missing);
    EXPECT_EQ(missing.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    auto corrupt = db.getBlob("corrupt");
    ASSERT_FALSE(corrupt);
    EXPECT_EQ(corrupt.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       DelBlobRejectsMalformedManifestWithoutDeletingRegularValue) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("guarded", std::string("regular-value")));
    ASSERT_TRUE(db.put(
        "__tmbs_m__:guarded",
        std::vector<uint8_t>{0x01, 0x02, 0x03}));

    EXPECT_FALSE(db.delBlob("guarded"));

    auto regular = db.get("guarded");
    ASSERT_TRUE(regular);
    ASSERT_TRUE(regular.value());
    EXPECT_EQ(*regular.value(),
              (std::vector<uint8_t>{
                  'r', 'e', 'g', 'u', 'l', 'a', 'r', '-', 'v', 'a',
                  'l', 'u', 'e'}));
    auto manifest = db.get("__tmbs_m__:guarded");
    ASSERT_TRUE(manifest);
    ASSERT_TRUE(manifest.value());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       DelBlobAtomicallyRemovesManifestChunksAndStaleRegularValue) {
    auto cfg = config();
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 1024;
    cfg.blob_chunk_size_bytes = 4096;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());

    ASSERT_TRUE(db.putBlob(
        "streamed", std::vector<uint8_t>(10 * 1024, 0x7a)));
    ASSERT_TRUE(db.put("streamed", std::string("stale-regular")));
    ASSERT_TRUE(db.delBlob("streamed"));

    auto regular = db.get("streamed");
    ASSERT_TRUE(regular);
    EXPECT_FALSE(regular.value());
    auto manifest = db.get("__tmbs_m__:streamed");
    ASSERT_TRUE(manifest);
    EXPECT_FALSE(manifest.value());
    std::size_t chunks = 0;
    auto scan = db.scanPrefix(
        "__tmbs_c__:streamed:",
        [&chunks](std::string_view, std::string_view) {
            ++chunks;
            return true;
        });
    ASSERT_TRUE(scan);
    EXPECT_EQ(chunks, 0u);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       DelBlobManifestBackendFailureDoesNotFallBackToRegularDelete) {
    auto control = std::make_shared<ReadControlState>();
    ControlledReadEnv env(control);
    auto cfg = config();
    cfg.env = &env;
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 1024;
    cfg.blob_chunk_size_bytes = 4096;
    cfg.disable_wal_for_benchmark = true;

    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.putBlob(
        "io-failure", std::vector<uint8_t>(10 * 1024, 0x6b)));
    ASSERT_TRUE(db.put("io-failure", std::string("must-remain")));
    db.flush();
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    control->fail_reads.store(true, std::memory_order_release);
    EXPECT_FALSE(db.delBlob("io-failure"));
    control->fail_reads.store(false, std::memory_order_release);

    auto regular = db.get("io-failure");
    ASSERT_TRUE(regular);
    EXPECT_TRUE(regular.value());
    auto manifest = db.get("__tmbs_m__:io-failure");
    ASSERT_TRUE(manifest);
    EXPECT_TRUE(manifest.value());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       BlobWritesRejectProtectedGraphAndScopedVectorKeys) {
    auto cfg = config();
    cfg.enable_blob_streaming = true;
    cfg.blob_streaming_threshold_bytes = 16;
    cfg.blob_chunk_size_bytes = 32;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    const std::vector<uint8_t> small{1, 2, 3};
    const std::vector<uint8_t> large(128, 0x5b);
    for (const auto& key : std::vector<std::string>{
             "edge:blob:e", "graph:out:blob:n:e",
             "v2:vec:index:document", "v2:vec-meta:index"}) {
        EXPECT_FALSE(db.putBlob(key, small)) << key;
        EXPECT_FALSE(db.putBlob(key, large)) << key;
        EXPECT_FALSE(db.delBlob(key)) << key;
    }
    ASSERT_TRUE(db.put("v2:vec:ordinary", small));
    EXPECT_FALSE(db.delBlob("v2:vec:ordinary"));
    const auto preserved = db.get("v2:vec:ordinary");
    ASSERT_TRUE(preserved);
    EXPECT_TRUE(preserved.value());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CloseWaitsForAnActiveRealRocksDbRead) {
    auto control = std::make_shared<ReadControlState>();
    ControlledReadEnv env(control);
    auto cfg = config();
    cfg.env = &env;
    cfg.block_cache_size_mb = 1;
    cfg.disable_wal_for_benchmark = true;

    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    const std::vector<uint8_t> payload(4 * 1024 * 1024, 0x2d);
    ASSERT_TRUE(db.put("blocked", payload));
    db.flush();
    ASSERT_TRUE(db.close());
    ASSERT_TRUE(db.open());

    control->block_reads.store(true, std::memory_order_release);
    auto read = std::async(std::launch::async, [&] { return db.get("blocked"); });
    std::unique_lock<std::mutex> lock(control->mutex);
    ASSERT_TRUE(control->cv.wait_for(
        lock, std::chrono::seconds(10), [&] {
            return control->read_started.load(std::memory_order_acquire);
        }));
    lock.unlock();

    std::atomic<bool> close_finished{false};
    auto close = std::async(std::launch::async, [&] {
        const auto close_result = db.close();
        close_finished.store(true, std::memory_order_release);
        return close_result;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(close_finished.load(std::memory_order_acquire));

    control->release_read.store(true, std::memory_order_release);
    control->cv.notify_all();
    auto result = read.get();
    ASSERT_TRUE(close.get());
    EXPECT_TRUE(close_finished.load(std::memory_order_acquire));
    ASSERT_TRUE(result);
    ASSERT_TRUE(result.value());
    EXPECT_EQ(*result.value(), payload);
    EXPECT_FALSE(db.isOpen());
}

TEST_F(RocksDbTypedReadLifecycleTest, OpenCloseRaceRejectsOrCompletesAtomically) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    std::atomic<bool> open_result{false};
    std::thread opener([&] { open_result.store(db.open()); });
    auto close_result = std::async(
        std::launch::async, [&] { return db.close(); });
    opener.join();
    ASSERT_TRUE(close_result.get());
    EXPECT_TRUE(open_result.load(std::memory_order_acquire));
    if (!db.isOpen()) {
        EXPECT_TRUE(db.open());
    }
    ASSERT_TRUE(db.isOpen());
    ASSERT_TRUE(db.close());
    EXPECT_FALSE(db.isOpen());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       FailedOpenCanRetryAfterOwnershipIsReleased) {
    RocksDBWrapper owner(config());
    RocksDBWrapper contender(config());
    ASSERT_TRUE(owner.open());
    EXPECT_FALSE(contender.open());
    ASSERT_TRUE(owner.close());
    EXPECT_TRUE(contender.open());
    ASSERT_TRUE(contender.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CloseDrainsTransactionsAndWriteBatchCommitCannotOutliveIt) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());

    auto transaction = db.beginTransaction();
    ASSERT_TRUE(transaction->isActive());
    ASSERT_TRUE(transaction->put(
        "transaction-key", std::vector<uint8_t>{'t'}));

    std::atomic<bool> close_finished{false};
    auto close = std::async(std::launch::async, [&] {
        const auto close_result = db.close();
        close_finished.store(true, std::memory_order_release);
        return close_result;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(close_finished.load(std::memory_order_acquire));
    ASSERT_TRUE(transaction->commit());
    ASSERT_TRUE(close.get());
    EXPECT_FALSE(db.isOpen());
    EXPECT_TRUE(close_finished.load(std::memory_order_acquire));

    ASSERT_TRUE(db.open());
    auto committed = db.get("transaction-key");
    ASSERT_TRUE(committed);
    EXPECT_TRUE(committed.value());

    auto batch = db.createWriteBatch();
    ASSERT_TRUE(batch);
    batch->put("batch-key", std::vector<uint8_t>{'b'});
    std::atomic<bool> commit_result{false};
    std::thread batch_commit([&] {
        commit_result.store(batch->commit(),
                            std::memory_order_release);
    });
    ASSERT_TRUE(db.close());
    batch_commit.join();
    if (commit_result.load(std::memory_order_acquire)) {
        ASSERT_TRUE(db.open());
        auto read = db.get("batch-key");
        ASSERT_TRUE(read);
        EXPECT_TRUE(read.value());
    } else {
        ASSERT_TRUE(db.open());
        auto read = db.get("batch-key");
        ASSERT_TRUE(read);
        EXPECT_FALSE(read.value());
    }
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CloseRejectsNewTransactionsUntilAdmittedRollbackCompletes) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());

    auto transaction = db.beginTransaction();
    ASSERT_TRUE(transaction);
    ASSERT_TRUE(transaction->put(
        "rollback-key", std::vector<uint8_t>{'r'}));

    std::atomic<bool> close_finished{false};
    auto close = std::async(std::launch::async, [&] {
        const auto result = db.close();
        close_finished.store(true, std::memory_order_release);
        return result;
    });

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (db.beginTransaction() != nullptr) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline)
            << "close did not reject a new transaction";
        std::this_thread::yield();
    }
    EXPECT_FALSE(close_finished.load(std::memory_order_acquire));

    transaction->rollback();
    ASSERT_TRUE(close.get());
    EXPECT_TRUE(close_finished.load(std::memory_order_acquire));

    ASSERT_TRUE(db.open());
    const auto rolled_back = db.get("rollback-key");
    ASSERT_TRUE(rolled_back);
    EXPECT_FALSE(rolled_back.value());
    ASSERT_TRUE(db.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       DestroyingActiveTransactionUnblocksCloseAfterRollback) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());

    auto transaction = db.beginTransaction();
    ASSERT_TRUE(transaction);
    ASSERT_TRUE(transaction->put(
        "destroyed-key", std::vector<uint8_t>{'d'}));

    std::atomic<bool> close_finished{false};
    auto close = std::async(std::launch::async, [&] {
        const auto result = db.close();
        close_finished.store(true, std::memory_order_release);
        return result;
    });

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (db.beginTransaction() != nullptr) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline)
            << "close did not reject a new transaction";
        std::this_thread::yield();
    }
    EXPECT_FALSE(close_finished.load(std::memory_order_acquire));

    transaction.reset();
    ASSERT_TRUE(close.get());
    EXPECT_TRUE(close_finished.load(std::memory_order_acquire));

    ASSERT_TRUE(db.open());
    const auto destroyed = db.get("destroyed-key");
    ASSERT_TRUE(destroyed);
    EXPECT_FALSE(destroyed.value());
    ASSERT_TRUE(db.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       RestoreDrainsActiveOperationsAndReopensAtomically) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("before", std::string("checkpoint")));
    const auto checkpoint =
        (path_.parent_path() / (path_.filename().string() + "-checkpoint"))
            .string();
    ASSERT_TRUE(db.createCheckpoint(checkpoint));

    auto transaction = db.beginTransaction();
    ASSERT_TRUE(transaction->isActive());
    ASSERT_TRUE(transaction->put("after", std::vector<uint8_t>{'x'}));

    std::atomic<bool> restore_finished{false};
    bool restore_result = false;
    std::thread restore([&] {
        restore_result = db.restoreFromCheckpoint(checkpoint);
        restore_finished.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(restore_finished.load(std::memory_order_acquire));
    transaction->rollback();
    restore.join();
    EXPECT_TRUE(restore_result);
    EXPECT_TRUE(db.isOpen());

    auto before = db.getString("before");
    ASSERT_TRUE(before);
    EXPECT_EQ(before.value(), std::optional<std::string>{"checkpoint"});
    auto after = db.get("after");
    ASSERT_TRUE(after);
    EXPECT_FALSE(after.value());

    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       InvalidStagedRestorePreservesOriginalDatabase) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("original", std::string("preserved")));

    const auto invalid_checkpoint =
        path_.parent_path() /
        (path_.filename().string() + "-invalid-checkpoint");
    ASSERT_TRUE(std::filesystem::create_directories(invalid_checkpoint));
    {
        std::ofstream marker(invalid_checkpoint / "not-a-rocksdb", std::ios::binary);
        marker << "invalid staged restore";
    }

    const auto restore =
        db.restoreFromCheckpointDetailed(invalid_checkpoint.string());
    EXPECT_FALSE(restore.ok);
    EXPECT_EQ(restore.phase,
              RocksDBWrapper::CheckpointRestorePhase::Validation);
    EXPECT_TRUE(db.isOpen());
    const auto original = db.getString("original");
    ASSERT_TRUE(original);
    EXPECT_EQ(original.value(), std::optional<std::string>{"preserved"});
    ASSERT_TRUE(db.close());

    std::error_code ignored;
    std::filesystem::remove_all(invalid_checkpoint, ignored);
}

#if defined(_WIN32)
TEST_F(RocksDbTypedReadLifecycleTest,
       CheckpointCopyFailurePreservesOpenStoreAndExplicitPhase) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("copy-current", std::string("preserved")));
    const auto checkpoint =
        path_.parent_path() /
        (path_.filename().string() + "-copy-failure-checkpoint");
    ASSERT_TRUE(db.createCheckpoint(checkpoint.string()));

    const auto locked_file = checkpoint / "locked-source-file";
    {
        std::ofstream output(locked_file, std::ios::binary);
        output << "must fail while copying";
    }
    HANDLE locked_handle = CreateFileW(
        locked_file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(locked_handle, INVALID_HANDLE_VALUE);

    const auto restore =
        db.restoreFromCheckpointDetailed(checkpoint.string());
    CloseHandle(locked_handle);

    EXPECT_FALSE(restore.ok);
    EXPECT_EQ(restore.phase,
              RocksDBWrapper::CheckpointRestorePhase::Staging);
    EXPECT_TRUE(db.isOpen());
    const auto current = db.getString("copy-current");
    ASSERT_TRUE(current);
    EXPECT_EQ(current.value(), std::optional<std::string>{"preserved"});
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".restore-staging")));
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".pre-restore")));
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".restore-transaction")));
    ASSERT_TRUE(db.close());

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto after_restart = restarted.getString("copy-current");
    ASSERT_TRUE(after_restart);
    EXPECT_EQ(after_restart.value(),
              std::optional<std::string>{"preserved"});
    ASSERT_TRUE(restarted.close());

    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       PrePromotionRenameFailurePreservesOriginalAcrossRestart) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("promotion-current", std::string("preserved")));
    const auto checkpoint =
        path_.parent_path() /
        (path_.filename().string() + "-promotion-failure-checkpoint");
    ASSERT_TRUE(db.createCheckpoint(checkpoint.string()));

    HANDLE target_handle = CreateFileW(
        path_.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(target_handle, INVALID_HANDLE_VALUE);

    const auto restore =
        db.restoreFromCheckpointDetailed(checkpoint.string());
    CloseHandle(target_handle);

    EXPECT_FALSE(restore.ok);
    EXPECT_EQ(restore.phase,
              RocksDBWrapper::CheckpointRestorePhase::Publication);
    EXPECT_TRUE(db.isOpen());
    const auto current = db.getString("promotion-current");
    ASSERT_TRUE(current);
    EXPECT_EQ(current.value(), std::optional<std::string>{"preserved"});
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".restore-staging")));
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".pre-restore")));
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(path_.string() + ".restore-transaction")));
    ASSERT_TRUE(db.close());

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto after_restart = restarted.getString("promotion-current");
    ASSERT_TRUE(after_restart);
    EXPECT_EQ(after_restart.value(),
              std::optional<std::string>{"preserved"});
    ASSERT_TRUE(restarted.close());

    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
}
#endif

TEST_F(RocksDbTypedReadLifecycleTest,
       RestartRollsBackInterruptedPrePromotionRestore) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("interrupted-current", std::string("preserved")));
    const auto checkpoint =
        path_.parent_path() /
        (path_.filename().string() + "-interrupted-checkpoint");
    ASSERT_TRUE(db.createCheckpoint(checkpoint.string()));
    ASSERT_TRUE(db.close());

    const auto original = std::filesystem::path(
        path_.string() + ".pre-restore");
    const auto staging = std::filesystem::path(
        path_.string() + ".restore-staging");
    const auto transaction = std::filesystem::path(
        path_.string() + ".restore-transaction");
    std::error_code ec;
    std::filesystem::rename(path_, original, ec);
    ASSERT_FALSE(ec);
    std::filesystem::copy(
        checkpoint, staging,
        std::filesystem::copy_options::recursive, ec);
    ASSERT_FALSE(ec);
    {
        std::ofstream state(transaction, std::ios::binary | std::ios::trunc);
        state << "publishing";
    }

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto current = restarted.getString("interrupted-current");
    ASSERT_TRUE(current);
    EXPECT_EQ(current.value(), std::optional<std::string>{"preserved"});
    ASSERT_TRUE(restarted.close());
    EXPECT_FALSE(std::filesystem::exists(staging));
    EXPECT_FALSE(std::filesystem::exists(original));
    EXPECT_FALSE(std::filesystem::exists(transaction));

    std::filesystem::remove_all(checkpoint, ec);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       ActiveRestoreOwnerBlocksRecoveryBeforeMutation) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("owner-lock", std::string("active")));

    const auto transaction = std::filesystem::path(
        path_.string() + ".restore-transaction");
    const auto staging = std::filesystem::path(
        path_.string() + ".restore-staging");
    ASSERT_TRUE(std::filesystem::create_directories(staging));
    {
        std::ofstream output(transaction,
                             std::ios::binary | std::ios::trunc);
        output << "publishing";
    }

    RocksDBWrapper contender(config());
    EXPECT_FALSE(contender.open());
    EXPECT_TRUE(std::filesystem::exists(transaction));
    EXPECT_TRUE(std::filesystem::exists(staging));

    std::error_code ec;
    std::filesystem::remove(transaction, ec);
    ASSERT_FALSE(ec);
    std::filesystem::remove_all(staging, ec);
    ASSERT_FALSE(ec);
    ASSERT_TRUE(db.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       RestartCleansInterruptedBackupMaterializationWithoutMutation) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("backup-materialize", std::string("active")));
    ASSERT_TRUE(db.close());

    const auto materialized = std::filesystem::path(
        path_.string() + ".backup-restore-materialized");
    ASSERT_TRUE(std::filesystem::create_directories(materialized));
    {
        std::ofstream output(materialized / "partial");
        output << "incomplete";
    }
    const auto journal = std::filesystem::path(
        path_.string() + ".backup-manager-restore-transaction");
    {
        std::ofstream output(journal, std::ios::binary | std::ios::trunc);
        output << R"({"state":"materializing"})";
    }

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    EXPECT_FALSE(std::filesystem::exists(materialized));
    EXPECT_FALSE(std::filesystem::exists(journal));
    const auto value = restarted.getString("backup-materialize");
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), std::optional<std::string>{"active"});
    ASSERT_TRUE(restarted.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       RestartFinalizesCommittedCompressedPublicationJournal) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("published", std::string("active")));
    const auto materialized =
        std::filesystem::path(path_.string() + ".backup-restore-materialized");
    ASSERT_TRUE(db.createCheckpoint(materialized.string()));
    ASSERT_TRUE(db.close());

    const auto checkpoint_transaction =
        std::filesystem::path(path_.string() + ".restore-transaction");
    {
        std::ofstream output(
            checkpoint_transaction, std::ios::binary | std::ios::trunc);
        output << "committed";
    }
    const auto journal =
        std::filesystem::path(path_.string() +
                              ".backup-manager-restore-transaction");
    {
        std::ofstream output(journal, std::ios::binary | std::ios::trunc);
        output << R"({"state":"checkpoint-committed"})";
    }

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto value = restarted.getString("published");
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), std::optional<std::string>{"active"});
    EXPECT_FALSE(std::filesystem::exists(materialized));
    EXPECT_FALSE(std::filesystem::exists(journal));
    EXPECT_FALSE(std::filesystem::exists(checkpoint_transaction));
    ASSERT_TRUE(restarted.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       RestartRecoversArmedPitrToPreReplayState) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("pitr-live", std::string("pre-replay")));
    const auto pre_checkpoint =
        std::filesystem::path(path_.string() + ".pitr-pre-restore");
    ASSERT_TRUE(db.createCheckpoint(pre_checkpoint.string()));
    ASSERT_TRUE(db.put("pitr-partial", std::string("must-roll-back")));
    ASSERT_TRUE(db.close());

    const auto journal =
        std::filesystem::path(path_.string() + ".pitr-transaction");
    {
        std::ofstream output(journal, std::ios::binary | std::ios::trunc);
        output << nlohmann::json{
            {"state", "armed"},
            {"checkpoint", pre_checkpoint.string()},
            {"failed_target",
             (path_.string() + ".pitr-failed-target")}}.dump();
    }

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto live = restarted.getString("pitr-live");
    const auto partial = restarted.getString("pitr-partial");
    ASSERT_TRUE(live);
    ASSERT_TRUE(partial);
    EXPECT_EQ(live.value(), std::optional<std::string>{"pre-replay"});
    EXPECT_FALSE(partial.value());
    EXPECT_FALSE(std::filesystem::exists(journal));
    EXPECT_FALSE(std::filesystem::exists(pre_checkpoint));
    ASSERT_TRUE(restarted.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       RestartRemovesOrphanPitrCheckpointBeforeJournalPublication) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("orphan", std::string("active")));
    ASSERT_TRUE(db.close());

    const auto orphan =
        std::filesystem::path(path_.string() + ".pitr-pre-restore");
    const auto orphan_temp =
        std::filesystem::path(path_.string() + ".pitr-transaction.tmp");
    ASSERT_TRUE(std::filesystem::create_directories(orphan));
    {
        std::ofstream output(orphan_temp, std::ios::binary | std::ios::trunc);
        output << R"({"state":"armed"})";
    }

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    EXPECT_FALSE(std::filesystem::exists(orphan));
    EXPECT_FALSE(std::filesystem::exists(orphan_temp));
    const auto value = restarted.getString("orphan");
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), std::optional<std::string>{"active"});
    ASSERT_TRUE(restarted.close());
}

TEST_F(RocksDbTypedReadLifecycleTest,
       ClosedWrapperRestoreRecoversStalePitrBeforeMutation) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("direct-pitr", std::string("pre-replay")));
    const auto requested =
        path_.parent_path() /
        (path_.filename().string() + "-direct-requested-checkpoint");
    ASSERT_TRUE(db.createCheckpoint(requested.string()));
    const auto pitr_checkpoint =
        std::filesystem::path(path_.string() + ".pitr-pre-restore");
    std::error_code copy_ec;
    std::filesystem::copy(
        requested, pitr_checkpoint,
        std::filesystem::copy_options::recursive, copy_ec);
    ASSERT_FALSE(copy_ec);
    ASSERT_TRUE(db.put("direct-pitr-partial", std::string("discard")));
    ASSERT_TRUE(db.close());

    const auto journal =
        std::filesystem::path(path_.string() + ".pitr-transaction");
    {
        std::ofstream output(journal, std::ios::binary | std::ios::trunc);
        output << nlohmann::json{
            {"state", "replaying"},
            {"checkpoint", pitr_checkpoint.string()},
            {"failed_target",
             (path_.string() + ".pitr-failed-target")}}.dump();
    }

    RocksDBWrapper unopened(config());
    const auto restored =
        unopened.restoreFromCheckpointDetailed(requested.string());
    ASSERT_TRUE(restored.ok) << restored.message;
    EXPECT_FALSE(std::filesystem::exists(journal));
    EXPECT_FALSE(std::filesystem::exists(pitr_checkpoint));
    const auto value = unopened.getString("direct-pitr");
    const auto partial = unopened.getString("direct-pitr-partial");
    ASSERT_TRUE(value);
    ASSERT_TRUE(partial);
    EXPECT_EQ(value.value(), std::optional<std::string>{"pre-replay"});
    EXPECT_FALSE(partial.value());
    ASSERT_TRUE(unopened.close());

    std::filesystem::remove_all(requested, copy_ec);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       SuccessfulCheckpointRestoreSurvivesRestart) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("restart", std::string("checkpoint")));
    const auto checkpoint =
        path_.parent_path() /
        (path_.filename().string() + "-restart-checkpoint");
    ASSERT_TRUE(db.createCheckpoint(checkpoint.string()));
    ASSERT_TRUE(db.put("restart-later", std::string("discarded")));
    const auto restore = db.restoreFromCheckpointDetailed(checkpoint.string());
    ASSERT_TRUE(restore.ok);
    ASSERT_EQ(restore.phase,
              RocksDBWrapper::CheckpointRestorePhase::Complete);
    ASSERT_TRUE(db.close());

    RocksDBWrapper restarted(config());
    ASSERT_TRUE(restarted.open());
    const auto restored = restarted.getString("restart");
    const auto later = restarted.getString("restart-later");
    ASSERT_TRUE(restored);
    ASSERT_TRUE(later);
    EXPECT_EQ(restored.value(), std::optional<std::string>{"checkpoint"});
    EXPECT_FALSE(later.value());
    ASSERT_TRUE(restarted.close());

    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       CheckpointRestoreLocalizesExternalWalAndSstPaths) {
    auto cfg = config();
    const auto wal_dir = path_.string() + "-external-wal";
    const auto sst_dir = path_.string() + "-external-sst";
    ASSERT_TRUE(std::filesystem::create_directories(wal_dir));
    ASSERT_TRUE(std::filesystem::create_directories(sst_dir));
    cfg.wal_dir = wal_dir;
    cfg.db_paths.push_back({sst_dir, 64ULL * 1024 * 1024});
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("before-checkpoint", std::string("snapshot")));
    db.flush();
    ASSERT_TRUE(db.put("unflushed-before-checkpoint", std::string("snapshot")));
    const auto checkpoint = path_.string() + "-external-checkpoint";
    ASSERT_TRUE(db.createCheckpoint(checkpoint));
    ASSERT_TRUE(db.put("after-checkpoint", std::string("must-not-replay")));
    ASSERT_TRUE(db.restoreFromCheckpoint(checkpoint));
    const auto before = db.getString("before-checkpoint");
    const auto unflushed = db.getString("unflushed-before-checkpoint");
    const auto after = db.getString("after-checkpoint");
    ASSERT_TRUE(before);
    ASSERT_TRUE(unflushed);
    ASSERT_TRUE(after);
    EXPECT_EQ(before.value(), std::optional<std::string>{"snapshot"});
    EXPECT_EQ(unflushed.value(), std::optional<std::string>{"snapshot"});
    EXPECT_FALSE(after.value());
    ASSERT_TRUE(db.close());
    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
    std::filesystem::remove_all(wal_dir, ignored);
    std::filesystem::remove_all(sst_dir, ignored);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       PortableCheckpointIncludesUnflushedWalDisabledWrites) {
    auto cfg = config();
    const auto wal_dir = path_.string() + "-external-wal";
    ASSERT_TRUE(std::filesystem::create_directories(wal_dir));
    cfg.wal_dir = wal_dir;
    cfg.enable_wal = false;
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("before-checkpoint", std::string("snapshot")));
    const auto checkpoint = path_.string() + "-external-checkpoint";
    ASSERT_TRUE(db.createCheckpoint(checkpoint));
    ASSERT_TRUE(db.put("after-checkpoint", std::string("must-not-replay")));
    ASSERT_TRUE(db.restoreFromCheckpoint(checkpoint));
    const auto before = db.getString("before-checkpoint");
    const auto after = db.getString("after-checkpoint");
    ASSERT_TRUE(before);
    ASSERT_TRUE(after);
    EXPECT_EQ(before.value(), std::optional<std::string>{"snapshot"});
    EXPECT_FALSE(after.value());
    ASSERT_TRUE(db.close());

    std::error_code ignored;
    std::filesystem::remove_all(checkpoint, ignored);
    std::filesystem::remove_all(wal_dir, ignored);
}

#if THEMIS_TEST_HAS_ROCKSDB_BACKUP
TEST_F(RocksDbTypedReadLifecycleTest,
       CorruptBackupRestoreFailurePreservesAndReopensOriginalDatabase) {
    RocksDBWrapper db(config());
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("before-backup", std::string("original")));
    const auto backup_dir =
        path_.parent_path() /
        (path_.filename().string() + "-restore-failure-backup");
    std::error_code ec;
    std::filesystem::remove_all(backup_dir, ec);
    ASSERT_TRUE(db.createIncrementalBackup(backup_dir.string(), true));

    ASSERT_TRUE(db.put("after-backup", std::string("keep")));
    std::filesystem::path payload;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(backup_dir)) {
        if (entry.is_regular_file() &&
            entry.path().extension() == ".sst") {
            payload = entry.path();
            break;
        }
    }
    ASSERT_FALSE(payload.empty());
    ASSERT_TRUE(std::filesystem::remove(payload, ec));

    EXPECT_FALSE(db.restoreFromBackup(backup_dir.string()));
    EXPECT_TRUE(db.isOpen());
    auto after = db.getString("after-backup");
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value(), std::optional<std::string>{"keep"});
    ASSERT_TRUE(db.close());

    std::filesystem::remove_all(backup_dir, ec);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       BackupRestoreLocalizesExternalWalAndSstPaths) {
    auto cfg = config();
    const auto wal_dir = path_.string() + "-backup-external-wal";
    const auto sst_dir = path_.string() + "-backup-external-sst";
    ASSERT_TRUE(std::filesystem::create_directories(wal_dir));
    ASSERT_TRUE(std::filesystem::create_directories(sst_dir));
    cfg.wal_dir = wal_dir;
    cfg.db_paths.push_back({sst_dir, 64ULL * 1024 * 1024});
    RocksDBWrapper db(cfg);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.put("backup-before", std::string("snapshot")));
    const auto backup_dir = path_.string() + "-external-backup";
    ASSERT_TRUE(db.createIncrementalBackup(backup_dir, true));
    ASSERT_TRUE(db.put("backup-after", std::string("must-not-replay")));
    ASSERT_TRUE(db.restoreFromBackup(backup_dir));
    const auto before = db.getString("backup-before");
    const auto after = db.getString("backup-after");
    ASSERT_TRUE(before);
    ASSERT_TRUE(after);
    EXPECT_EQ(before.value(), std::optional<std::string>{"snapshot"});
    EXPECT_FALSE(after.value());
    ASSERT_TRUE(db.close());

    EXPECT_TRUE(std::filesystem::is_regular_file(
        path_ / ".themis-local-storage-layout-v1"));
    RocksDBWrapper restarted(cfg);
    ASSERT_TRUE(restarted.open());
    const auto restarted_before =
        restarted.getString("backup-before");
    const auto restarted_after =
        restarted.getString("backup-after");
    ASSERT_TRUE(restarted_before);
    ASSERT_TRUE(restarted_after);
    EXPECT_EQ(restarted_before.value(),
              std::optional<std::string>{"snapshot"});
    EXPECT_FALSE(restarted_after.value());
    ASSERT_TRUE(restarted.close());

    std::error_code ignored;
    std::filesystem::remove_all(backup_dir, ignored);
    std::filesystem::remove_all(wal_dir, ignored);
    std::filesystem::remove_all(sst_dir, ignored);
}
#endif

TEST_F(RocksDbTypedReadLifecycleTest,
       StorageConsumersPropagateClosedDatabaseErrors) {
    auto db = std::make_shared<RocksDBWrapper>(config());
    ASSERT_TRUE(db->open());
    themis::MVCCStore mvcc(db);
    themis::HistoryManager history(db);
    themis::ConflictManager conflicts(db);
    ASSERT_TRUE(db->close());

    auto mvcc_read = mvcc.getLatest("key");
    ASSERT_FALSE(mvcc_read);
    EXPECT_EQ(mvcc_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto history_read =
        history.getAtTimestamp("key", themis::HLCTimestamp{1});
    ASSERT_FALSE(history_read);
    EXPECT_EQ(history_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto history_list = history.listVersions("key");
    ASSERT_FALSE(history_list);
    EXPECT_EQ(history_list.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto conflict_read = conflicts.getConflict("id");
    ASSERT_FALSE(conflict_read);
    EXPECT_EQ(conflict_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    themis::ConflictRecord record;
    auto conflict_write = conflicts.storeConflict(record);
    ASSERT_FALSE(conflict_write);

    auto engine = themis::StorageEngine::createDefault();
    ASSERT_TRUE(engine->open(path_.string() + "-engine"));
    engine->close();
    auto engine_read = engine->get("key");
    ASSERT_FALSE(engine_read);
    EXPECT_EQ(engine_read.error().code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       HistoryRejectsBinaryExtendedBasePrefixCollisions) {
    auto db = std::make_shared<RocksDBWrapper>(config());
    ASSERT_TRUE(db->open());
    themis::HistoryManager history(db);

    const std::string base("a");
    const std::string extended(std::string("a\0extended", 10));
    const themis::HLCTimestamp base_timestamp{100};
    const themis::HLCTimestamp extended_timestamp{200};

    themis::HistoryRecord base_record;
    base_record.base_key = base;
    base_record.timestamp = base_timestamp;
    base_record.op = "put";
    base_record.value = std::vector<uint8_t>{'b', 'a', 's', 'e'};

    themis::HistoryRecord extended_record = base_record;
    extended_record.base_key = extended;
    extended_record.timestamp = extended_timestamp;
    extended_record.value =
        std::vector<uint8_t>{'e', 'x', 't', 'e', 'n', 'd', 'e', 'd'};

    ASSERT_TRUE(db->put(
        themis::HistoryManager::historyKey(base, base_timestamp),
        themis::HistoryManager::serializeHistoryRecord(base_record)));
    ASSERT_TRUE(db->put(
        themis::HistoryManager::historyKey(extended, extended_timestamp),
        themis::HistoryManager::serializeHistoryRecord(extended_record)));

    auto versions = history.listVersions(base);
    ASSERT_TRUE(versions);
    ASSERT_EQ(versions.value().size(), 1u);
    EXPECT_EQ(versions.value().front().base_key, base);
    EXPECT_EQ(versions.value().front().timestamp, base_timestamp);

    auto latest = history.getAtTimestamp(
        base, themis::HLCTimestamp{UINT64_MAX});
    ASSERT_TRUE(latest);
    ASSERT_TRUE(latest.value());
    EXPECT_EQ(latest.value()->base_key, base);
    EXPECT_EQ(latest.value()->timestamp, base_timestamp);
}

TEST_F(RocksDbTypedReadLifecycleTest,
       StorageEngineCloseSerializesWithAdmittedScansAndRejectsNewWork) {
    auto engine = themis::StorageEngine::createDefault();
    ASSERT_TRUE(engine->open(path_.string() + "-engine"));
    ASSERT_TRUE(engine->put("scan:key", "value"));
    std::atomic<bool> callback_entered{false};
    std::atomic<bool> release_callback{false};
    auto scan = std::async(std::launch::async, [&] {
        return engine->scanPrefix(
            "scan:", [&](std::string_view, std::string_view) {
                callback_entered.store(true, std::memory_order_release);
                while (!release_callback.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                return true;
            });
    });
    while (!callback_entered.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::atomic<bool> close_finished{false};
    auto close = std::async(std::launch::async, [&] {
        engine->close();
        close_finished.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(close_finished.load(std::memory_order_acquire));
    release_callback.store(true, std::memory_order_release);
    ASSERT_TRUE(scan.get());
    close.get();
    EXPECT_TRUE(close_finished.load(std::memory_order_acquire));
    EXPECT_FALSE(engine->get("scan:key"));
    EXPECT_FALSE(engine->put("after-close", "rejected"));
    EXPECT_FALSE(engine->del("scan:key"));
}

} // namespace
