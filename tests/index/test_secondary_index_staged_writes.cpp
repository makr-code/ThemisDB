#include <gtest/gtest.h>
#include <rocksdb/env.h>
#include <rocksdb/utilities/transaction_db.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/detail/graph_key_codec.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

namespace themis {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

class IndexReadFailureFile final : public rocksdb::RandomAccessFile {
public:
    IndexReadFailureFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        std::shared_ptr<std::atomic<bool>> fail_reads)
        : delegate_(std::move(delegate)),
          fail_reads_(std::move(fail_reads)) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        if (fail_reads_->load(std::memory_order_acquire)) {
            return rocksdb::Status::IOError(
                "injected secondary-index read failure");
        }
        return delegate_->Read(offset, bytes, result, scratch);
    }

    rocksdb::Status Prefetch(
        uint64_t offset, size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

    rocksdb::Status MultiRead(
        rocksdb::ReadRequest* requests,
        size_t count) override {
        if (!fail_reads_->load(std::memory_order_acquire)) {
            return delegate_->MultiRead(requests, count);
        }
        for (size_t index = 0; index < count; ++index) {
            requests[index].status = rocksdb::Status::IOError(
                "injected secondary-index read failure");
        }
        return rocksdb::Status::OK();
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    std::shared_ptr<std::atomic<bool>> fail_reads_;
};

class IndexReadFailureEnv final : public rocksdb::EnvWrapper {
public:
    explicit IndexReadFailureEnv(
        std::shared_ptr<std::atomic<bool>> fail_reads)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()),
          fail_reads_(std::move(fail_reads)) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(
            file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<IndexReadFailureFile>(
            std::move(*result), fail_reads_);
        return status;
    }

private:
    std::shared_ptr<std::atomic<bool>> fail_reads_;
};

class BlockingIndexReadFile final : public rocksdb::RandomAccessFile {
public:
    using BlockRead = std::function<void()>;

    BlockingIndexReadFile(std::unique_ptr<rocksdb::RandomAccessFile> delegate,
                          BlockRead block_read)
        : delegate_(std::move(delegate)),
          block_read_(std::move(block_read)) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        block_read_();
        return delegate_->Read(offset, bytes, result, scratch);
    }

    rocksdb::Status Prefetch(
        uint64_t offset, size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    BlockRead block_read_;
};

class BlockingIndexReadEnv final : public rocksdb::EnvWrapper {
public:
    BlockingIndexReadEnv()
        : rocksdb::EnvWrapper(rocksdb::Env::Default()) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(
            file_name, result, options);
        if (!status.ok() ||
            std::filesystem::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<BlockingIndexReadFile>(
            std::move(*result), [this] { blockIfArmed(); });
        return status;
    }

    void arm() {
        std::lock_guard<std::mutex> lock(mutex_);
        blocked_ = false;
        armed_ = true;
    }

    bool waitUntilBlocked(
        std::chrono::seconds timeout = std::chrono::seconds(5)) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return blocked_; });
    }

    void release() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            armed_ = false;
        }
        cv_.notify_all();
    }

    void onIteration(std::string_view) { blockIfArmed(); }

private:
    void blockIfArmed() {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!armed_) {
            return;
        }
        blocked_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return !armed_; });
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    bool armed_ = false;
    bool blocked_ = false;
};

class SecondaryIndexStagedWritesTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = fs::temp_directory_path() /
                   ("themis_secondary_staged_" +
                    std::to_string(std::chrono::steady_clock::now()
                                       .time_since_epoch().count()));
        RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_blobdb = false;
        config.enable_statistics = false;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
    }

    void TearDown() override {
        index_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        read_failure_env_.reset();
        blocking_read_env_.reset();
        std::error_code error;
        fs::remove_all(db_path_, error);
    }

    static BaseEntity entity(std::string pk,
                             std::string value = "duplicate") {
        BaseEntity result(std::move(pk));
        result.setField("value", std::move(value));
        result.setField("first", std::string("a"));
        result.setField("second", std::string("b"));
        result.setField("active", std::string("yes"));
        return result;
    }

    SecondaryIndexManager::Status createUnique(std::string_view kind) {
        if (kind == "regular") {
            return index_->createIndex("regular", "value", true);
        }
        if (kind == "composite") {
            return index_->createCompositeIndex(
                "composite", {"first", "second"}, true);
        }
        if (kind == "sparse") {
            return index_->createSparseIndex("sparse", "value", true);
        }
        return index_->createPartialIndex(
            "partial", "value", "active = 'yes'", true);
    }

    static BaseEntity uniqueEntity(std::string pk, std::string value) {
        auto result = entity(std::move(pk), value);
        result.setField("first", "first-" + value);
        result.setField("second", "second-" + value);
        return result;
    }

    static std::string prefix(std::string_view kind,
                              std::string_view value = "duplicate") {
        if (kind == "regular") {
            return "idx:regular:value:s%3A" + std::string(value) + ":";
        }
        if (kind == "composite") {
            return "idx:composite:first+second:s%3Afirst-" +
                   std::string(value) + ":s%3Asecond-" +
                   std::string(value) + ":";
        }
        if (kind == "sparse") {
            return "sidx:sparse:value:s%3A" + std::string(value) + ":";
        }
        return "pidx:partial:value:s%3A" + std::string(value) + ":";
    }

    [[nodiscard]] size_t countPrefix(std::string_view prefix) const {
        size_t count = 0;
        const auto result =
            db_->scanPrefix(prefix, [&count](std::string_view, std::string_view) {
                ++count;
                return true;
            });
        EXPECT_TRUE(result) << result.error().message();
        return count;
    }

    SecondaryIndexManager::Status createKind(std::string_view kind,
                                            std::string_view table) {
        if (kind == "regular") {
            return index_->createIndex(table, "value");
        }
        if (kind == "composite") {
            return index_->createCompositeIndex(
                table, {"first", "second"});
        }
        if (kind == "sparse") {
            return index_->createSparseIndex(table, "value");
        }
        return index_->createRangeIndex(table, "value");
    }

    bool hasKind(std::string_view kind, std::string_view table) {
        if (kind == "regular") {
            return index_->hasIndex(table, "value");
        }
        if (kind == "composite") {
            return index_->hasCompositeIndex(table, {"first", "second"});
        }
        if (kind == "sparse") {
            return index_->hasSparseIndex(table, "value");
        }
        return index_->hasRangeIndex(table, "value");
    }

    std::string entryPrefix(std::string_view kind, std::string_view table) {
        if (kind == "regular" || kind == "composite") {
            const std::string columns =
                kind == "regular" ? "value" : "first+second";
            return "idx:" + std::string(table) + ":" + columns + ":";
        }
        if (kind == "sparse") {
            return "sidx:" + std::string(table) + ":value:";
        }
        return "ridx:v1:" + std::string(table) + ":value:";
    }

    void reopen(
        rocksdb::Env* env = nullptr,
        std::function<void(std::string_view)> scan_iteration_hook = {}) {
        index_.reset();
        ASSERT_NE(db_, nullptr);
        db_->close();
        db_.reset();
        RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        config.enable_blobdb = false;
        config.enable_statistics = false;
        config.env = env;
        config.block_cache_size_mb = 0;
        config.bloom_bits_per_key = 0;
        config.cache_index_and_filter_blocks = false;
        config.pin_l0_filter_and_index_blocks_in_cache = false;
        config.scan_iteration_hook = std::move(scan_iteration_hook);
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
    }

    fs::path db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::shared_ptr<std::atomic<bool>> read_failure_;
    std::unique_ptr<IndexReadFailureEnv> read_failure_env_;
    std::unique_ptr<BlockingIndexReadEnv> blocking_read_env_;
};

TEST_F(SecondaryIndexStagedWritesTest,
       CreationFencesConcurrentPutAndDeleteForEveryBackfilledType) {
    const std::vector<std::string> kinds = {
        "regular", "composite", "sparse", "range"};
    for (const auto& kind : kinds) {
        const std::string table = "create_fence_" + kind;
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey(table, "keep"),
            entity("keep", "old").serialize()));
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey(table, "delete"),
            entity("delete", "deleted").serialize()));
    }
    db_->flush();

    blocking_read_env_ = std::make_unique<BlockingIndexReadEnv>();
    reopen(nullptr, [this](std::string_view key) {
        blocking_read_env_->onIteration(key);
    });

    for (const auto& kind : kinds) {
        const std::string table = "create_fence_" + kind;
        blocking_read_env_->arm();
        auto create = std::async(std::launch::async, [&] {
            return createKind(kind, table);
        });
        EXPECT_TRUE(blocking_read_env_->waitUntilBlocked());

        auto put = std::async(std::launch::async, [&] {
            return index_->put(table, entity("put", "new"));
        });
        auto erase = std::async(std::launch::async, [&] {
            return index_->erase(table, "delete");
        });
        EXPECT_EQ(put.wait_for(50ms), std::future_status::timeout);
        EXPECT_EQ(erase.wait_for(50ms), std::future_status::timeout);

        blocking_read_env_->release();
        const auto create_status = create.get();
        ASSERT_TRUE(create_status.ok) << create_status.message;
        ASSERT_TRUE(put.get().ok);
        ASSERT_TRUE(erase.get().ok);

        EXPECT_TRUE(hasKind(kind, table));
        if (kind == "composite") {
            auto [lookup_status, lookup] =
                index_->scanKeysEqualComposite(
                    table, {"first", "second"}, {"a", "b"});
            ASSERT_TRUE(lookup_status.ok);
            EXPECT_EQ(lookup, (std::vector<std::string>{"keep", "put"}));
        } else if (kind == "range") {
            auto [old_status, old_lookup] =
                index_->scanKeysRange(
                    table, "value", "old", "old", true, true);
            ASSERT_TRUE(old_status.ok);
            EXPECT_EQ(old_lookup, std::vector<std::string>{"keep"});
            auto [new_status, new_lookup] =
                index_->scanKeysRange(
                    table, "value", "new", "new", true, true);
            ASSERT_TRUE(new_status.ok);
            EXPECT_EQ(new_lookup, std::vector<std::string>{"put"});
            auto [deleted_status, deleted_lookup] =
                index_->scanKeysRange(
                    table, "value", "deleted", "deleted", true, true);
            ASSERT_TRUE(deleted_status.ok);
            EXPECT_TRUE(deleted_lookup.empty());
        } else {
            auto [old_status, old_lookup] =
                index_->scanKeysEqual(table, "value", "old");
            ASSERT_TRUE(old_status.ok);
            EXPECT_EQ(old_lookup, std::vector<std::string>{"keep"});
            auto [new_status, new_lookup] =
                index_->scanKeysEqual(table, "value", "new");
            ASSERT_TRUE(new_status.ok);
            EXPECT_EQ(new_lookup, std::vector<std::string>{"put"});
            auto [deleted_status, deleted_lookup] =
                index_->scanKeysEqual(table, "value", "deleted");
            ASSERT_TRUE(deleted_status.ok);
            EXPECT_TRUE(deleted_lookup.empty());
        }
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       CreationReturnsInProgressWithoutFallbackOnWriterContention) {
    auto writer = db_->createWriteBatch();
    ASSERT_TRUE(writer);
    ASSERT_TRUE(index_->put(
        "writer_fence", entity("held", "held"), *writer).ok);

    const std::vector<std::string> kinds = {
        "regular", "composite", "sparse", "range"};
    for (const auto& kind : kinds) {
        const auto status =
            createKind(kind, "contended_create_" + kind);
        EXPECT_FALSE(status.ok);
        EXPECT_EQ(status.outcome,
                  SecondaryIndexManager::Status::Outcome::InProgress)
            << status.message;
        EXPECT_TRUE(
            status.message.find("another secondary-index") !=
            std::string::npos);
    }
    writer->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       FailedCreationRollsBackRetriesAndSurvivesReopenForEveryType) {
    const std::vector<std::string> kinds = {
        "regular", "composite", "sparse", "range"};
    for (const auto& kind : kinds) {
        const std::string table = "create_rollback_" + kind;
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey(table, "valid"),
            entity("valid", "value-valid").serialize()));
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey(table, "corrupt"),
            std::vector<uint8_t>{'{'}));

        const auto failed = createKind(kind, table);
        ASSERT_FALSE(failed.ok);
        EXPECT_FALSE(hasKind(kind, table));
        EXPECT_EQ(countPrefix(entryPrefix(kind, table)), 0u);

        ASSERT_TRUE(db_->del(
            KeySchema::makeRelationalKey(table, "corrupt")));
        const auto retried = createKind(kind, table);
        ASSERT_TRUE(retried.ok) << retried.message;
        EXPECT_TRUE(hasKind(kind, table));
        EXPECT_EQ(countPrefix(entryPrefix(kind, table)), 1u);
    }

    reopen();
    for (const auto& kind : kinds) {
        const std::string table = "create_rollback_" + kind;
        EXPECT_TRUE(hasKind(kind, table));
        EXPECT_EQ(countPrefix(entryPrefix(kind, table)), 1u);
    }
}

TEST_F(SecondaryIndexStagedWritesTest, SameKeyMutationsObserveTheBatchOverlay) {
    ASSERT_TRUE(index_->createIndex("users", "value").ok);

    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    ASSERT_TRUE(index_->put("users", entity("u1", "old"), *batch).ok);
    ASSERT_TRUE(index_->put("users", entity("u1", "new"), *batch).ok);
    ASSERT_TRUE(batch->commit());

    EXPECT_EQ(countPrefix("idx:users:value:s%3Aold:"), 0u);
    EXPECT_EQ(countPrefix("idx:users:value:s%3Anew:"), 1u);

    batch = db_->createWriteBatch();
    ASSERT_TRUE(index_->put("users", entity("u2", "pending"), *batch).ok);
    ASSERT_TRUE(index_->erase("users", "u2", *batch).ok);
    ASSERT_TRUE(batch->commit());

    const auto u2 = db_->get(KeySchema::makeRelationalKey("users", "u2"));
    ASSERT_TRUE(u2);
    EXPECT_FALSE(u2.value());
    EXPECT_EQ(countPrefix("idx:users:value:s%3Apending:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OpenTransactionInsertIsVisibleToSecondaryIndexRead) {
    ASSERT_TRUE(index_->createIndex("visibility_insert", "value").ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "visibility_insert", entity("inserted", "staged"), *txn).ok);

    auto [status, keys] = index_->scanKeysEqual(
        "visibility_insert", "value", "staged", *txn);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, std::vector<std::string>{"inserted"});
    auto [entity_status, entities] = index_->scanEntitiesEqual(
        "visibility_insert", "value", "staged", *txn);
    ASSERT_TRUE(entity_status.ok) << entity_status.message;
    ASSERT_EQ(entities.size(), 1u);
    EXPECT_EQ(entities.front().getPrimaryKey(), "inserted");
    EXPECT_EQ(countPrefix(
        "idx:visibility_insert:value:s%3Astaged:"), 0u);

    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(countPrefix(
        "idx:visibility_insert:value:s%3Astaged:"), 1u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OpenTransactionUpdateIsVisibleToSecondaryIndexRead) {
    ASSERT_TRUE(index_->createIndex("visibility_update", "value").ok);
    ASSERT_TRUE(index_->put(
        "visibility_update", entity("updated", "old")).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "visibility_update", entity("updated", "new"), *txn).ok);

    auto [old_status, old_keys] = index_->scanKeysEqual(
        "visibility_update", "value", "old", *txn);
    ASSERT_TRUE(old_status.ok) << old_status.message;
    EXPECT_TRUE(old_keys.empty());
    auto [new_status, new_keys] = index_->scanKeysEqual(
        "visibility_update", "value", "new", *txn);
    ASSERT_TRUE(new_status.ok) << new_status.message;
    EXPECT_EQ(new_keys, std::vector<std::string>{"updated"});
    EXPECT_EQ(countPrefix(
        "idx:visibility_update:value:s%3Aold:"), 1u);
    EXPECT_EQ(countPrefix(
        "idx:visibility_update:value:s%3Anew:"), 0u);

    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(countPrefix(
        "idx:visibility_update:value:s%3Aold:"), 0u);
    EXPECT_EQ(countPrefix(
        "idx:visibility_update:value:s%3Anew:"), 1u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OpenTransactionDeleteIsVisibleToSecondaryIndexRead) {
    ASSERT_TRUE(index_->createIndex("visibility_delete", "value").ok);
    ASSERT_TRUE(index_->put(
        "visibility_delete", entity("deleted", "staged-delete")).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->erase(
        "visibility_delete", "deleted", *txn).ok);

    auto [status, keys] = index_->scanKeysEqual(
        "visibility_delete", "value", "staged-delete", *txn);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_TRUE(keys.empty());
    EXPECT_EQ(countPrefix(
        "idx:visibility_delete:value:s%3Astaged-delete:"), 1u);

    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(countPrefix(
        "idx:visibility_delete:value:s%3Astaged-delete:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       GraphDeleteNodeHonorsEdgesDeletedInSameTransaction) {
    GraphIndexManager graph(*db_);
    BaseEntity from("from");
    BaseEntity to("to");
    ASSERT_TRUE(graph.putNode(from).ok);
    ASSERT_TRUE(graph.putNode(to).ok);
    BaseEntity edge("edge");
    edge.setField("id", std::string("edge"));
    edge.setField("_from", std::string("from"));
    edge.setField("_to", std::string("to"));
    ASSERT_TRUE(graph.addEdge(edge).ok);

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    ASSERT_TRUE(graph.deleteEdge("edge", *txn).ok);
    const auto deleted = graph.deleteNode("from", *txn);
    EXPECT_TRUE(deleted.ok) << deleted.message;
    ASSERT_TRUE(txn->commit());

    const auto node =
        db_->get(KeySchema::makeGraphNodeKey("from"));
    ASSERT_TRUE(node);
    EXPECT_FALSE(node.value());
}

TEST_F(SecondaryIndexStagedWritesTest,
       FreshV2BoundedBfsIgnoresForeignGraphBeforeBudgetAndValidation) {
    GraphIndexManager graph(
        *db_, GraphIndexManager::StorageMode::FreshV2);
    const auto edge = [](std::string id, std::string graph_id) {
        BaseEntity value(id);
        value.setField("id", id);
        value.setField("_from", std::string("foreign-root"));
        value.setField("_to", "target-" + id);
        value.setField("_graph", std::move(graph_id));
        value.setField("_type", std::string("LINK"));
        return value;
    };
    ASSERT_TRUE(graph.addEdge(edge("foreign", "foreign")).ok);
    using namespace themis::index::detail;
    const std::string malformed_source(1025, 'x');
    const auto incoming = graphKey(
        GraphKeyFamily::index, GraphKeyKind::in,
        {"target-foreign", "foreign"});
    ASSERT_TRUE(db_->getRawDB()
        ->Put(
            rocksdb::WriteOptions{},
            rocksdb::Slice(incoming.data(), incoming.size()),
            rocksdb::Slice(malformed_source))
        .ok());

    size_t candidates = 0;
    const auto [status, result] = graph.boundedBfs(
        "root", "assets", 1, 4, 1, 2s, {},
        [&candidates](std::size_t count, std::size_t) {
            candidates += count;
            return true;
        });
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(result.nodes.size(), 1u);
    EXPECT_EQ(candidates, 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       SnapshotTransactionIgnoresLaterCommittedIndexEntries) {
    ASSERT_TRUE(index_->createIndex("visibility_snapshot", "value").ok);
    auto txn = db_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "visibility_snapshot", entity("later", "visible-later")).ok);

    auto [status, keys] = index_->scanKeysEqual(
        "visibility_snapshot", "value", "visible-later", *txn);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_TRUE(keys.empty());
    txn->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       SnapshotTransactionUsesSnapshotIndexMetadata) {
    auto txn = db_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->createIndex("snapshot_metadata", "value").ok);
    ASSERT_TRUE(index_->put(
        "snapshot_metadata", entity("later", "visible-later")).ok);

    auto [status, keys] = index_->scanKeysEqual(
        "snapshot_metadata", "value", "visible-later", *txn);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(keys.empty());
    EXPECT_NE(status.message.find("kein Index"), std::string::npos);
    txn->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       DirectEqualityRejectsMalformedEmptyPrimaryKey) {
    ASSERT_TRUE(index_->createIndex(
        "direct_malformed_match", "value").ok);
    ASSERT_TRUE(db_->put(
        "idx:direct_malformed_match:value:s%3Abad:",
        std::vector<uint8_t>{'x'}));

    auto [status, keys] = index_->scanKeysEqual(
        "direct_malformed_match", "value", "bad");
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(keys.empty());
    ASSERT_TRUE(status.storage_error);
    EXPECT_EQ(status.storage_error->code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
}

TEST_F(SecondaryIndexStagedWritesTest,
       MalformedCommittedMatchingIndexKeyFailsWithTypedCorruption) {
    ASSERT_TRUE(index_->createIndex("malformed_match", "value").ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    const std::string malformed =
        "idx:malformed_match:value:s%3Abad:";
    ASSERT_TRUE(db_->put(malformed, std::vector<uint8_t>{'x'}));

    auto [status, keys] = index_->scanKeysEqual(
        "malformed_match", "value", "bad", *txn);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(keys.empty());
    ASSERT_TRUE(status.storage_error);
    EXPECT_EQ(status.storage_error->code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    txn->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       StagedUniqueConflictPreservesErrorAndPublishesNothing) {
    ASSERT_TRUE(index_->createIndex(
        "visibility_unique", "value", true).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "visibility_unique", entity("first", "conflict"), *txn).ok);
    const auto conflict = index_->put(
        "visibility_unique", entity("second", "conflict"), *txn);
    ASSERT_FALSE(conflict.ok);
    EXPECT_EQ(
        conflict.message,
        "Unique constraint violation: visibility_unique.value = s:conflict");
    EXPECT_FALSE(txn->commit());
    txn->rollback();

    auto [status, keys] = index_->scanKeysEqual(
        "visibility_unique", "value", "conflict");
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_TRUE(keys.empty());
    for (const auto& pk : {"first", "second"}) {
        const auto stored = db_->get(
            KeySchema::makeRelationalKey("visibility_unique", pk));
        ASSERT_TRUE(stored);
        EXPECT_FALSE(stored.value());
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       RollbackHidesAllStagedSecondaryIndexState) {
    ASSERT_TRUE(index_->createIndex("visibility_rollback", "value").ok);
    ASSERT_TRUE(index_->put(
        "visibility_rollback", entity("kept", "committed")).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "visibility_rollback", entity("inserted", "staged"), *txn).ok);
    ASSERT_TRUE(index_->put(
        "visibility_rollback", entity("kept", "updated"), *txn).ok);
    ASSERT_TRUE(index_->erase(
        "visibility_rollback", "kept", *txn).ok);
    txn->rollback();

    auto [committed_status, committed_keys] = index_->scanKeysEqual(
        "visibility_rollback", "value", "committed");
    ASSERT_TRUE(committed_status.ok) << committed_status.message;
    EXPECT_EQ(committed_keys, std::vector<std::string>{"kept"});
    auto [staged_status, staged_keys] = index_->scanKeysEqual(
        "visibility_rollback", "value", "staged");
    ASSERT_TRUE(staged_status.ok) << staged_status.message;
    EXPECT_TRUE(staged_keys.empty());
    auto [updated_status, updated_keys] = index_->scanKeysEqual(
        "visibility_rollback", "value", "updated");
    ASSERT_TRUE(updated_status.ok) << updated_status.message;
    EXPECT_TRUE(updated_keys.empty());
}

TEST_F(SecondaryIndexStagedWritesTest,
       ConcurrentCommittedUniqueConflictUsesLatestIndexState) {
    ASSERT_TRUE(index_->createIndex(
        "visibility_concurrent", "value", true).ok);
    auto first = db_->beginTransaction();
    ASSERT_TRUE(first && first->isActive());
    ASSERT_TRUE(index_->put(
        "visibility_concurrent", entity("first", "taken"), *first).ok);

    std::promise<void> second_started;
    auto started = second_started.get_future();
    std::promise<SecondaryIndexManager::Status> second_result;
    auto result = second_result.get_future();
    auto competing = std::async(std::launch::async, [&] {
        auto second = db_->beginTransaction();
        second_started.set_value();
        auto status = index_->put(
            "visibility_concurrent", entity("second", "taken"), *second);
        second_result.set_value(status);
        if (status.ok) {
            if (!second->commit()) {
                ADD_FAILURE() << "second transaction did not commit";
            }
        } else {
            second->rollback();
        }
    });

    started.wait();
    EXPECT_EQ(result.wait_for(50ms), std::future_status::timeout);
    ASSERT_TRUE(first->commit());
    ASSERT_EQ(result.wait_for(2s), std::future_status::ready);
    const auto conflict = result.get();
    EXPECT_FALSE(conflict.ok);
    EXPECT_EQ(
        conflict.message,
        "Unique constraint violation: visibility_concurrent.value = s:taken");
    competing.get();

    auto [status, keys] = index_->scanKeysEqual(
        "visibility_concurrent", "value", "taken");
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, std::vector<std::string>{"first"});
}

TEST_F(SecondaryIndexStagedWritesTest,
       TransactionSavepointRestoresStagedIndexOverlay) {
    ASSERT_TRUE(index_->createIndex("savepoint_overlay", "value").ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());

    ASSERT_TRUE(index_->put(
        "savepoint_overlay", entity("saved", "before"), *txn).ok);
    txn->setSavePoint();
    ASSERT_TRUE(index_->put(
        "savepoint_overlay", entity("saved", "after"), *txn).ok);
    ASSERT_TRUE(txn->rollbackToSavePoint());

    auto [before_status, before_keys] = index_->scanKeysEqual(
        "savepoint_overlay", "value", "before", *txn);
    ASSERT_TRUE(before_status.ok) << before_status.message;
    EXPECT_EQ(before_keys, std::vector<std::string>{"saved"});
    auto [after_status, after_keys] = index_->scanKeysEqual(
        "savepoint_overlay", "value", "after", *txn);
    ASSERT_TRUE(after_status.ok) << after_status.message;
    EXPECT_TRUE(after_keys.empty());

    ASSERT_TRUE(txn->commit());
    auto [committed_status, committed_keys] = index_->scanKeysEqual(
        "savepoint_overlay", "value", "before");
    ASSERT_TRUE(committed_status.ok) << committed_status.message;
    EXPECT_EQ(committed_keys, std::vector<std::string>{"saved"});
}

TEST_F(SecondaryIndexStagedWritesTest,
       TransactionScansPreserveDelimiterPrimaryKeys) {
    ASSERT_TRUE(index_->createIndex("delimiter_pk", "value", true).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    const std::string pk = "left:middle%right";

    ASSERT_TRUE(index_->put(
        "delimiter_pk", entity(pk, "delimiter"), *txn).ok);
    auto [status, keys] = index_->scanKeysEqual(
        "delimiter_pk", "value", "delimiter", *txn);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, std::vector<std::string>{pk});
    auto [entity_status, entities] = index_->scanEntitiesEqual(
        "delimiter_pk", "value", "delimiter", *txn);
    ASSERT_TRUE(entity_status.ok) << entity_status.message;
    ASSERT_EQ(entities.size(), 1u);
    EXPECT_EQ(entities.front().getPrimaryKey(), pk);

    const auto conflict = index_->put(
        "delimiter_pk", entity("other:key%tail", "delimiter"), *txn);
    EXPECT_FALSE(conflict.ok);
    EXPECT_NE(conflict.message.find("constraint violation"),
              std::string::npos);
    EXPECT_FALSE(txn->commit());
    txn->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       TTLTransactionUpdateAndDeleteRemoveStagedEntries) {
    ASSERT_TRUE(index_->createTTLIndex(
        "ttl_transaction", "value", 60).ok);
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    const std::string pk = "ttl:left%right";

    ASSERT_TRUE(index_->put(
        "ttl_transaction", entity(pk, "first"), *txn).ok);
    std::this_thread::sleep_for(1100ms);
    ASSERT_TRUE(index_->put(
        "ttl_transaction", entity(pk, "second"), *txn).ok);
    ASSERT_TRUE(index_->erase(
        "ttl_transaction", pk, *txn).ok);
    ASSERT_TRUE(txn->commit());

    EXPECT_EQ(countPrefix("ttlidx:ttl_transaction:value:"), 0u);
    const auto stored = db_->get(
        KeySchema::makeRelationalKey("ttl_transaction", pk));
    ASSERT_TRUE(stored);
    EXPECT_FALSE(stored.value());
}

TEST_F(SecondaryIndexStagedWritesTest,
       TTLTransactionDeletePropagatesScanErrors) {
    ASSERT_TRUE(index_->createTTLIndex(
        "ttl_read_failure", "value", 60).ok);
    ASSERT_TRUE(index_->put(
        "ttl_read_failure", entity("expired", "value")).ok);
    ASSERT_TRUE(db_->put(
        "ttlidx:ttl_read_failure:value:malformed",
        std::vector<uint8_t>{'x'}));

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    const auto status =
        index_->erase("ttl_read_failure", "expired", *txn);
    EXPECT_FALSE(status.ok);
    ASSERT_TRUE(status.storage_error) << status.message;
    EXPECT_EQ(status.storage_error->code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    EXPECT_FALSE(txn->commit());
    txn->rollback();

    const auto stored = db_->get(
        KeySchema::makeRelationalKey("ttl_read_failure", "expired"));
    ASSERT_TRUE(stored);
    EXPECT_TRUE(stored.value());
    EXPECT_EQ(countPrefix("ttlidx:ttl_read_failure:value:"), 2u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       TTLCleanupRejectsInvalidTimestampBeforeDeletingExpiredData) {
    ASSERT_TRUE(index_->createTTLIndex(
        "ttl_cleanup_corruption", "value", 60).ok);
    ASSERT_TRUE(index_->put(
        "ttl_cleanup_corruption", entity("expired", "value")).ok);
    ASSERT_TRUE(db_->put(
        "ttlidx:ttl_cleanup_corruption:value:"
        "00000000000000000001:expired",
        std::vector<uint8_t>{'x'}));

    const std::string malformed_keys[] = {
        "ttlidx:ttl_cleanup_corruption:value:"
        "0000000000000000000x:bad-digits",
        "ttlidx:ttl_cleanup_corruption:value:"
        "9223372036854775808:overflow"};
    for (const auto& malformed : malformed_keys) {
        ASSERT_TRUE(db_->put(malformed, std::vector<uint8_t>{'x'}));
        EXPECT_EQ(countPrefix(
            "ttlidx:ttl_cleanup_corruption:value:"), 3u);
        const auto [status, deleted] =
            index_->cleanupExpiredEntities(
                "ttl_cleanup_corruption", "value");
        EXPECT_FALSE(status.ok);
        EXPECT_EQ(deleted, 0u);
        ASSERT_TRUE(status.storage_error);
        EXPECT_EQ(status.storage_error->code(),
                  errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        const auto stored = db_->get(KeySchema::makeRelationalKey(
            "ttl_cleanup_corruption", "expired"));
        ASSERT_TRUE(stored);
        EXPECT_TRUE(stored.value());
        EXPECT_TRUE(db_->get(malformed).value());
        ASSERT_TRUE(db_->del(malformed));
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       TTLCleanupSerializesConcurrentRefresh) {
    blocking_read_env_ = std::make_unique<BlockingIndexReadEnv>();
    reopen(nullptr, [this](std::string_view key) {
        blocking_read_env_->onIteration(key);
    });
    ASSERT_TRUE(index_->createTTLIndex(
        "ttl_cleanup_race", "value", 60).ok);
    ASSERT_TRUE(index_->put(
        "ttl_cleanup_race", entity("refresh", "old")).ok);
    ASSERT_TRUE(db_->del(
        "ttlidx:ttl_cleanup_race:value:00000000000000000001:refresh"));
    ASSERT_TRUE(db_->put(
        "ttlidx:ttl_cleanup_race:value:00000000000000000001:refresh",
        std::vector<uint8_t>{'x'}));

    blocking_read_env_->arm();
    auto cleanup = std::async(std::launch::async, [this] {
        return index_->cleanupExpiredEntities(
            "ttl_cleanup_race", "value");
    });
    ASSERT_TRUE(blocking_read_env_->waitUntilBlocked());
    auto refresh = std::async(std::launch::async, [this] {
        return index_->put(
            "ttl_cleanup_race", entity("refresh", "new"));
    });
    EXPECT_EQ(refresh.wait_for(50ms), std::future_status::timeout);
    blocking_read_env_->release();

    const auto [cleanup_status, deleted] = cleanup.get();
    ASSERT_TRUE(cleanup_status.ok) << cleanup_status.message;
    EXPECT_EQ(deleted, 1u);
    ASSERT_TRUE(refresh.get().ok);
    const auto stored = db_->get(KeySchema::makeRelationalKey(
        "ttl_cleanup_race", "refresh"));
    ASSERT_TRUE(stored && stored.value());
    EXPECT_EQ(
        BaseEntity::deserialize("refresh", *stored.value())
            .extractField("value"),
        std::optional<std::string>("s:new"));
}

TEST_F(SecondaryIndexStagedWritesTest,
       RejectsMalformedMetadataBeforePutDeleteAndRebuild) {
    struct Case {
        std::string table;
        std::string meta_key;
        std::string invalid_value;
    };
    const std::vector<Case> cases{
        {"regular_meta", "idxmeta:regular_meta:value", "sometimes"},
        {"composite_meta", "idxmeta:composite_meta:first+second", "sometimes"},
        {"range_meta", "ridxmeta:range_meta:value", "r2"},
        {"sparse_meta", "sidxmeta:sparse_meta:value", "sometimes"},
        {"geo_meta", "gidxmeta:geo_meta:value", "location"},
        {"ttl_meta", "ttlidxmeta:ttl_meta:value", "60junk"},
        {"fulltext_meta", "ftidxmeta:fulltext_meta:value", "{}"},
        {"partial_meta", "pidxmeta:partial_meta:value", "|unique"}};

    for (const auto& item : cases) {
        SCOPED_TRACE(item.table);
        if (item.table == "regular_meta") {
            ASSERT_TRUE(index_->createIndex(item.table, "value").ok);
        } else if (item.table == "composite_meta") {
            ASSERT_TRUE(index_->createCompositeIndex(
                item.table, {"first", "second"}).ok);
        } else if (item.table == "range_meta") {
            ASSERT_TRUE(index_->createRangeIndex(item.table, "value").ok);
        } else if (item.table == "sparse_meta") {
            ASSERT_TRUE(index_->createSparseIndex(item.table, "value").ok);
        } else if (item.table == "geo_meta") {
            ASSERT_TRUE(index_->createGeoIndex(item.table, "value").ok);
        } else if (item.table == "ttl_meta") {
            ASSERT_TRUE(index_->createTTLIndex(item.table, "value", 60).ok);
        } else if (item.table == "fulltext_meta") {
            ASSERT_TRUE(index_->createFulltextIndex(item.table, "value").ok);
        } else {
            ASSERT_TRUE(index_->createPartialIndex(
                item.table, "value", "active = 'yes'").ok);
        }

        const std::vector<uint8_t> invalid_value(
            item.invalid_value.begin(), item.invalid_value.end());
        ASSERT_TRUE(db_->put(item.meta_key, invalid_value));
        db_->secondaryIndexMetadataCache().invalidate(item.table);

        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        const auto status = index_->put(item.table, entity("bad"), *batch);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("metadata"), std::string::npos);
        EXPECT_FALSE(batch->commit());
        batch->rollback();

        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());
        const auto transaction_status =
            index_->put(item.table, entity("bad-transaction"), *txn);
        EXPECT_FALSE(transaction_status.ok);
        EXPECT_NE(transaction_status.message.find("metadata"), std::string::npos);
        EXPECT_FALSE(txn->commit());
        txn->rollback();

        const auto stored = db_->get(
            KeySchema::makeRelationalKey(item.table, "bad"));
        ASSERT_TRUE(stored);
        EXPECT_FALSE(stored.value());
    }

    ASSERT_TRUE(index_->createIndex("delete_meta", "value").ok);
    ASSERT_TRUE(index_->put("delete_meta", entity("kept", "old")).ok);
    ASSERT_TRUE(db_->del("idxstate:regular:delete_meta:value"));
    db_->secondaryIndexMetadataCache().invalidate("delete_meta");

    const auto erase = index_->erase("delete_meta", "kept");
    EXPECT_FALSE(erase.ok);
    const auto kept =
        db_->get(KeySchema::makeRelationalKey("delete_meta", "kept"));
    ASSERT_TRUE(kept);
    EXPECT_TRUE(kept.value());

    const auto before = countPrefix("idx:delete_meta:value:s%3Aold:");
    index_->rebuildIndex("delete_meta", "value");
    EXPECT_EQ(countPrefix("idx:delete_meta:value:s%3Aold:"), before);
    const auto online = index_->rebuildIndexOnline("delete_meta", "value");
    EXPECT_FALSE(online.ok);

    ASSERT_TRUE(index_->createIndex("missing_meta", "value").ok);
    ASSERT_TRUE(db_->del("idxmeta:missing_meta:value"));
    db_->secondaryIndexMetadataCache().invalidate("missing_meta");
    const auto missing = index_->put("missing_meta", entity("missing"));
    EXPECT_FALSE(missing.ok);
    EXPECT_NE(missing.message.find("metadata"), std::string::npos);
}

TEST_F(SecondaryIndexStagedWritesTest,
       RejectsMalformedCachedMetadataWithoutFreshReadFallback) {
    ASSERT_TRUE(index_->createIndex("cache_meta", "value").ok);
    SecondaryIndexMetadataCache::IndexMetadata malformed;
    malformed.strictly_validated = true;
    malformed.regular_indexes = {"value"};
    malformed.regular_indexes_set = {"value"};
    db_->secondaryIndexMetadataCache().set("cache_meta", malformed);

    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    const auto status = index_->put("cache_meta", entity("cached"), *batch);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("cached secondary-index metadata"),
              std::string::npos);
    EXPECT_FALSE(batch->commit());
    batch->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest, RejectsTTLExpiryOverflow) {
    ASSERT_TRUE(index_->createTTLIndex(
        "ttl_overflow", "value", std::numeric_limits<int64_t>::max()).ok);
    db_->secondaryIndexMetadataCache().invalidate("ttl_overflow");

    const auto status = index_->put("ttl_overflow", entity("overflow"));
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("overflow"), std::string::npos);
    const auto stored =
        db_->get(KeySchema::makeRelationalKey("ttl_overflow", "overflow"));
    ASSERT_TRUE(stored);
    EXPECT_FALSE(stored.value());
}

TEST_F(SecondaryIndexStagedWritesTest,
       TypedScalarEncodingSeparatesUniqueIndexValues) {
    ASSERT_TRUE(index_->createIndex("typed", "value", true).ok);

    for (const auto& [pk, value] :
         std::vector<std::pair<std::string, Value>>{
             {"string-42", Value{std::string("42")}},
             {"integer-42", Value{int64_t{42}}},
             {"double-42", Value{42.0}},
             {"string-true", Value{std::string("true")}},
             {"boolean-true", Value{true}}}) {
        BaseEntity candidate(pk);
        candidate.setField("value", value);
        ASSERT_TRUE(index_->put("typed", candidate).ok) << pk;
    }

    for (const auto& [value, pk] :
         std::vector<std::pair<std::string, std::string>>{
             {"s:42", "string-42"},
             {"i:42", "integer-42"},
             {"d:42.0", "double-42"},
             {"s:true", "string-true"},
             {"b:true", "boolean-true"}}) {
        auto [status, keys] = index_->scanKeysEqual("typed", "value", value);
        ASSERT_TRUE(status.ok) << status.message;
        EXPECT_EQ(keys, std::vector<std::string>{pk});
    }

    BaseEntity duplicate("duplicate");
    duplicate.setField("value", int64_t{42});
    const auto conflict = index_->put("typed", duplicate);
    EXPECT_FALSE(conflict.ok);
    EXPECT_NE(conflict.message.find("constraint violation"), std::string::npos);
}

TEST_F(SecondaryIndexStagedWritesTest,
       AllUniqueIndexFamiliesRejectSameBatchAndTransactionDuplicates) {
    for (const std::string kind : {"regular", "composite", "sparse", "partial"}) {
        SCOPED_TRACE(kind);
        ASSERT_TRUE(createUnique(kind).ok);

        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        ASSERT_TRUE(index_->put(kind, entity("one"), *batch).ok);
        const auto duplicate_batch =
            index_->put(kind, entity("two"), *batch);
        EXPECT_FALSE(duplicate_batch.ok);
        EXPECT_NE(duplicate_batch.message.find("constraint violation"),
                  std::string::npos);
        EXPECT_FALSE(batch->commit())
            << "a failed secondary-index operation must poison the batch";
        batch->rollback();
        EXPECT_EQ(countPrefix(prefix(kind)), 0u);

        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());
        ASSERT_TRUE(index_->put(kind, entity("one"), *txn).ok);
        const auto duplicate_txn =
            index_->put(kind, entity("two"), *txn);
        EXPECT_FALSE(duplicate_txn.ok);
        EXPECT_NE(duplicate_txn.message.find("constraint violation"),
                  std::string::npos);
        EXPECT_FALSE(txn->commit())
            << "a failed secondary-index operation must poison the transaction";
        txn->rollback();
        EXPECT_EQ(countPrefix(prefix(kind)), 0u);
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       CorruptTransactionPreimagesPoisonCommitAfterEarlierStagedMutation) {
    ASSERT_TRUE(index_->createIndex("users", "value").ok);
    const std::vector<uint8_t> corrupt =
        {'{', '"', 'v', 'a', 'l', 'u', 'e', '"', ':', 0};

    for (const bool erase : {false, true}) {
        SCOPED_TRACE(erase ? "erase" : "put");
        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());

        ASSERT_TRUE(index_->put("users", entity("staged"), *txn).ok);
        ASSERT_TRUE(txn->put(KeySchema::makeRelationalKey("users", "corrupt"),
                             corrupt));

        const auto status =
            erase ? index_->erase("users", "corrupt", *txn)
                  : index_->put("users", entity("corrupt"), *txn);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("existing entity is corrupt"),
                  std::string::npos);
        EXPECT_FALSE(txn->commit())
            << "a corrupt secondary-index preimage must poison the transaction";

        txn->rollback();
        const auto staged =
            db_->get(KeySchema::makeRelationalKey("users", "staged"));
        ASSERT_TRUE(staged);
        EXPECT_FALSE(staged.value());
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       StagedDeleteMakesUniqueValueReusableInTheSameHandle) {
    ASSERT_TRUE(index_->createIndex("users", "value", true).ok);
    ASSERT_TRUE(index_->put("users", entity("old")).ok);

    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    ASSERT_TRUE(index_->erase("users", "old", *batch).ok);
    ASSERT_TRUE(index_->put("users", entity("new"), *batch).ok);
    ASSERT_TRUE(batch->commit());
    EXPECT_EQ(countPrefix("idx:users:value:s%3Aduplicate:"), 1u);
    const auto old_value =
        db_->get(KeySchema::makeRelationalKey("users", "old"));
    ASSERT_TRUE(old_value);
    EXPECT_FALSE(old_value.value());
    const auto new_value =
        db_->get(KeySchema::makeRelationalKey("users", "new"));
    ASSERT_TRUE(new_value);
    EXPECT_TRUE(new_value.value());

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    ASSERT_TRUE(index_->erase("users", "new", *txn).ok);
    ASSERT_TRUE(index_->put("users", entity("third"), *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(countPrefix("idx:users:value:s%3Aduplicate:"), 1u);
    const auto third_value =
        db_->get(KeySchema::makeRelationalKey("users", "third"));
    ASSERT_TRUE(third_value);
    EXPECT_TRUE(third_value.value());
}

TEST_F(SecondaryIndexStagedWritesTest,
       MixedBatchAndTransactionWritersSerializeUntilCommit) {
    ASSERT_TRUE(index_->createIndex("users", "value", true).ok);
    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    ASSERT_TRUE(index_->put("users", entity("first"), *batch).ok);

    std::promise<void> entered;
    auto entered_future = entered.get_future();
    std::promise<SecondaryIndexManager::Status> completed;
    auto completed_future = completed.get_future();
    auto writer = std::async(std::launch::async, [&] {
        auto txn = db_->beginTransaction();
        entered.set_value();
        completed.set_value(index_->put("users", entity("second"), *txn));
        txn->rollback();
    });

    entered_future.wait();
    EXPECT_EQ(completed_future.wait_for(50ms), std::future_status::timeout);
    ASSERT_TRUE(batch->commit());
    ASSERT_EQ(completed_future.wait_for(2s), std::future_status::ready);
    EXPECT_FALSE(completed_future.get().ok);
    writer.get();
    EXPECT_EQ(countPrefix("idx:users:value:s%3Aduplicate:"), 1u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineRebuildCancellationPreservesAndRetriesPublishedIndex) {
    ASSERT_TRUE(index_->createIndex("offline", "value").ok);
    for (int i = 0; i < 6; ++i) {
        ASSERT_TRUE(index_->put(
            "offline", entity("offline-" + std::to_string(i),
                              "old-" + std::to_string(i))).ok);
    }

    for (int i = 0; i < 6; ++i) {
        const auto pk = "offline-" + std::to_string(i);
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey("offline", pk),
            entity(pk, "new-" + std::to_string(i)).serialize()));
    }

    const auto cancelled = index_->rebuildIndex(
        "offline", "value", [](size_t done, size_t) {
            return done < 3;
        });
    EXPECT_FALSE(cancelled.ok);
    auto [old_status, old_keys] =
        index_->scanKeysEqual("offline", "value", "old-0");
    ASSERT_TRUE(old_status.ok);
    EXPECT_EQ(old_keys, std::vector<std::string>{"offline-0"});
    auto [new_status, new_keys] =
        index_->scanKeysEqual("offline", "value", "new-0");
    ASSERT_TRUE(new_status.ok);
    EXPECT_TRUE(new_keys.empty());

    ASSERT_TRUE(index_->rebuildIndex("offline", "value").ok);
    auto [published_status, published_keys] =
        index_->scanKeysEqual("offline", "value", "new-0");
    ASSERT_TRUE(published_status.ok);
    EXPECT_EQ(published_keys, std::vector<std::string>{"offline-0"});
    EXPECT_EQ(countPrefix("__rb__:idx:offline:value:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OnlineRebuildCancellationPreservesAndRetriesPublishedIndex) {
    ASSERT_TRUE(index_->createIndex("online_cancel", "value").ok);
    for (int i = 0; i < 6; ++i) {
        ASSERT_TRUE(index_->put(
            "online_cancel", entity("online-" + std::to_string(i),
                                    "old-" + std::to_string(i))).ok);
    }
    for (int i = 0; i < 6; ++i) {
        const auto pk = "online-" + std::to_string(i);
        ASSERT_TRUE(db_->put(
            KeySchema::makeRelationalKey("online_cancel", pk),
            entity(pk, "new-" + std::to_string(i)).serialize()));
    }

    const auto cancelled = index_->rebuildIndexOnline(
        "online_cancel", "value", 0, [](size_t done, size_t) {
            return done < 3;
        });
    EXPECT_FALSE(cancelled.ok);
    auto [old_status, old_keys] =
        index_->scanKeysEqual("online_cancel", "value", "old-0");
    ASSERT_TRUE(old_status.ok);
    EXPECT_EQ(old_keys, std::vector<std::string>{"online-0"});
    auto [new_status, new_keys] =
        index_->scanKeysEqual("online_cancel", "value", "new-0");
    ASSERT_TRUE(new_status.ok);
    EXPECT_TRUE(new_keys.empty());

    ASSERT_TRUE(
        index_->rebuildIndexOnline("online_cancel", "value").ok);
    auto [published_status, published_keys] =
        index_->scanKeysEqual("online_cancel", "value", "new-0");
    ASSERT_TRUE(published_status.ok);
    EXPECT_EQ(published_keys, std::vector<std::string>{"online-0"});
    EXPECT_EQ(
        countPrefix("__rb__:idx:online_cancel:value:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       DirectAndOnlineRebuildFenceConcurrentWriterThroughPublication) {
    for (const bool online : {false, true}) {
        const std::string table = online ? "writer_online" : "writer_offline";
        ASSERT_TRUE(index_->createIndex(table, "value").ok);
        for (int i = 0; i < 32; ++i) {
            ASSERT_TRUE(index_->put(
                table, entity("old-" + std::to_string(i),
                              "value-" + std::to_string(i))).ok);
        }

        std::promise<void> writer_entered;
        auto writer_entered_future = writer_entered.get_future();
        std::promise<void> start_writer;
        auto start_writer_future = start_writer.get_future();
        auto writer = std::async(std::launch::async, [&] {
            start_writer_future.wait();
            writer_entered.set_value();
            return index_->put(
                table, entity("concurrent", "writer-value"));
        });

        bool fenced = false;
        bool started = false;
        auto progress = [&](size_t, size_t) {
            if (!started) {
                started = true;
                start_writer.set_value();
                if (writer_entered_future.wait_for(2s) !=
                    std::future_status::ready) {
                    EXPECT_TRUE(false) << "concurrent writer did not start";
                    return false;
                }
                fenced = writer.wait_for(20ms) == std::future_status::timeout;
            }
            return true;
        };
        const auto rebuilt = online
            ? index_->rebuildIndexOnline(table, "value", 0, progress)
            : index_->rebuildIndex(table, "value", progress);
        ASSERT_TRUE(rebuilt.ok) << rebuilt.message;
        ASSERT_TRUE(fenced)
            << "writer must not complete while the rebuild owns the gate";
        ASSERT_TRUE(writer.get().ok);

        auto [lookup_status, keys] =
            index_->scanKeysEqual(table, "value", "writer-value");
        ASSERT_TRUE(lookup_status.ok);
        EXPECT_EQ(keys, std::vector<std::string>{"concurrent"});
        EXPECT_EQ(countPrefix("__rb__:idx:" + table + ":value:"), 0u);
    }
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineRebuildRejectsUniqueViolationWithoutUnpublishing) {
    ASSERT_TRUE(index_->createIndex("unique_rebuild", "value", true).ok);
    ASSERT_TRUE(index_->put(
        "unique_rebuild", entity("first", "original")).ok);
    ASSERT_TRUE(db_->put(
        KeySchema::makeRelationalKey("unique_rebuild", "second"),
        entity("second", "duplicate").serialize()));
    ASSERT_TRUE(db_->put(
        KeySchema::makeRelationalKey("unique_rebuild", "third"),
        entity("third", "duplicate").serialize()));

    const auto status = index_->rebuildIndex("unique_rebuild", "value");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("unique constraint"), std::string::npos);
    auto [lookup_status, keys] =
        index_->scanKeysEqual("unique_rebuild", "value", "original");
    ASSERT_TRUE(lookup_status.ok);
    EXPECT_EQ(keys, std::vector<std::string>{"first"});

    ASSERT_TRUE(db_->put(
        KeySchema::makeRelationalKey("unique_rebuild", "third"),
        entity("third", "distinct").serialize()));
    ASSERT_TRUE(index_->rebuildIndex("unique_rebuild", "value").ok);
    EXPECT_EQ(countPrefix("idx:unique_rebuild:value:"), 3u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineRangeRebuildRemovesLegacyAndPublishesV1Generation) {
    ASSERT_TRUE(index_->createRangeIndex("range_rebuild", "value").ok);
    ASSERT_TRUE(index_->put(
        "range_rebuild", entity("first", "1")).ok);
    ASSERT_TRUE(index_->put(
        "range_rebuild", entity("second", "2")).ok);
    ASSERT_TRUE(db_->put(
        "ridx:range_rebuild:value:N1:first",
        std::string_view("stale")));

    ASSERT_TRUE(index_->rebuildIndex("range_rebuild", "value").ok);
    EXPECT_EQ(countPrefix("ridx:v1:range_rebuild:value:"), 2u);
    EXPECT_EQ(countPrefix("ridx:range_rebuild:value:"), 0u);
    EXPECT_EQ(countPrefix("__rb__:ridx:v1:range_rebuild:value:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineFulltextRebuildPublishesPostingsFrequenciesAndLengths) {
    ASSERT_TRUE(index_->createFulltextIndex("fulltext_rebuild", "value").ok);
    BaseEntity first("first");
    first.setField("value", std::string("alpha alpha beta"));
    BaseEntity second("second");
    second.setField("value", std::string("beta gamma"));
    ASSERT_TRUE(index_->put("fulltext_rebuild", first).ok);
    ASSERT_TRUE(index_->put("fulltext_rebuild", second).ok);
    ASSERT_TRUE(db_->del(
        "fttf:fulltext_rebuild:value:alpha:first"));
    ASSERT_TRUE(db_->put(
        "fttf:fulltext_rebuild:value:stale:ghost",
        std::string_view("9")));
    ASSERT_TRUE(db_->put(
        "ftdlen:fulltext_rebuild:value:ghost",
        std::string_view("9")));

    ASSERT_TRUE(index_->rebuildIndex("fulltext_rebuild", "value").ok);
    EXPECT_EQ(countPrefix("ftidx:fulltext_rebuild:value:"), 4u);
    EXPECT_EQ(countPrefix("fttf:fulltext_rebuild:value:"), 4u);
    EXPECT_EQ(countPrefix("ftdlen:fulltext_rebuild:value:"), 2u);
    EXPECT_EQ(countPrefix("fttf:fulltext_rebuild:value:stale:"), 0u);
    EXPECT_EQ(countPrefix("ftdlen:fulltext_rebuild:value:ghost"), 0u);

    const auto results =
        index_->scanFulltextWithScores("fulltext_rebuild", "value", "alpha");
    ASSERT_TRUE(results.first.ok);
    ASSERT_EQ(results.second.size(), 1u);
    EXPECT_EQ(results.second.front().pk, "first");
}

TEST_F(SecondaryIndexStagedWritesTest,
       MultiTokenBM25KeepsDocumentFrequenciesPairedWithTokens) {
    ASSERT_TRUE(index_->createFulltextIndex(
        "bm25_pairing", "body").ok);
    ASSERT_TRUE(index_->put(
        "bm25_pairing",
        BaseEntity::fromFields(
            "both", {{"body", "alpha beta"}})).ok);
    ASSERT_TRUE(index_->put(
        "bm25_pairing",
        BaseEntity::fromFields(
            "alpha-only", {{"body", "alpha"}})).ok);

    auto [status, results] = index_->scanFulltextWithScores(
        "bm25_pairing", "body", "alpha beta", 10);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results.front().pk, "both");

    constexpr double k1 = 1.2;
    constexpr double b = 0.75;
    const double denominator =
        1.0 + k1 * (1.0 - b + b * (2.0 / 1.5));
    const double expected =
        std::log((2.0 - 2.0 + 0.5) / (2.0 + 0.5) + 1.0) *
            ((1.0 * (k1 + 1.0)) / denominator) +
        std::log((2.0 - 1.0 + 0.5) / (1.0 + 0.5) + 1.0) *
            ((1.0 * (k1 + 1.0)) / denominator);
    EXPECT_DOUBLE_EQ(results.front().score, expected);
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineRebuildCorruptEntityPreservesPublishedIndex) {
    ASSERT_TRUE(index_->createIndex("parse_failure", "value").ok);
    ASSERT_TRUE(index_->put(
        "parse_failure", entity("preserved", "published")).ok);
    ASSERT_TRUE(db_->put(
        KeySchema::makeRelationalKey("parse_failure", "corrupt"),
        std::vector<uint8_t>{'{'}));

    const auto failed = index_->rebuildIndex("parse_failure", "value");
    EXPECT_FALSE(failed.ok);
    EXPECT_NE(failed.message.find("corrupt"), std::string::npos);

    auto [live_status, live_keys] =
        index_->scanKeysEqual("parse_failure", "value", "published");
    ASSERT_TRUE(live_status.ok);
    EXPECT_EQ(live_keys, std::vector<std::string>{"preserved"});

    ASSERT_TRUE(db_->del(
        KeySchema::makeRelationalKey("parse_failure", "corrupt")));
    ASSERT_TRUE(index_->rebuildIndex("parse_failure", "value").ok);
    EXPECT_EQ(countPrefix("idx:parse_failure:value:"), 1u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       ExactKeyReadsPreserveInjectedStorageErrors) {
    index_.reset();
    db_->close();
    db_.reset();

    read_failure_ = std::make_shared<std::atomic<bool>>(false);
    read_failure_env_ =
        std::make_unique<IndexReadFailureEnv>(read_failure_);
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.env = read_failure_env_.get();
    config.enable_high_parallel_tuning = false;
    config.block_cache_size_mb = 0;
    config.bloom_bits_per_key = 0;
    config.cache_index_and_filter_blocks = false;
    config.pin_l0_filter_and_index_blocks_in_cache = false;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    index_ = std::make_unique<SecondaryIndexManager>(*db_);

    ASSERT_TRUE(index_->createIndex("regular", "value").ok);
    ASSERT_TRUE(index_->createCompositeIndex(
                    "composite", {"first", "second"}).ok);
    ASSERT_TRUE(index_->createSparseIndex("sparse", "value").ok);
    ASSERT_TRUE(index_->createPartialIndex(
                    "partial", "value", "active = 'yes'").ok);
    ASSERT_TRUE(index_->createRangeIndex("range", "value").ok);
    ASSERT_TRUE(index_->createGeoIndex("geo", "location").ok);
    SecondaryIndexManager::FulltextConfig fulltext_config;
    ASSERT_TRUE(index_->createFulltextIndex(
                    "fulltext", "body", fulltext_config).ok);
    ASSERT_TRUE(index_->put("regular", entity("regular-one")).ok);
    ASSERT_TRUE(index_->put("composite", entity("composite-one")).ok);
    ASSERT_TRUE(index_->put("sparse", entity("sparse-one")).ok);
    ASSERT_TRUE(index_->put("partial", entity("partial-one")).ok);
    ASSERT_TRUE(index_->put("range", entity("range-one", "duplicate")).ok);
    ASSERT_TRUE(index_->put(
                    "geo",
                    BaseEntity::fromFields(
                        "geo-one",
                        {{"location_lat", "52.5200"},
                         {"location_lon", "13.4050"}})).ok);
    ASSERT_TRUE(index_->put(
                    "fulltext",
                    BaseEntity::fromFields(
                        "fulltext-one", {{"body", "archive alpha"}})).ok);
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    read_failure_->store(true, std::memory_order_release);

    const auto expectStorageFailure =
        [](const auto& result) {
            EXPECT_FALSE(result.first.ok);
            EXPECT_TRUE(result.second.empty());
            ASSERT_TRUE(result.first.storage_error);
            EXPECT_EQ(result.first.storage_error->code(),
                      errors::ErrorCode::ERR_STORAGE_IO_ERROR);
            EXPECT_EQ(result.first.outcome,
                      SecondaryIndexManager::Status::Outcome::Unavailable);
            EXPECT_TRUE(
                result.first.message.find("storage read failed") !=
                    std::string::npos ||
                result.first.message.find("storage failure") !=
                    std::string::npos);
            EXPECT_NE(
                result.first.storage_error->context().find(
                    "injected secondary-index read failure"),
                std::string::npos);
        };
    expectStorageFailure(
        index_->scanKeysEqual("regular", "value", "duplicate"));
    expectStorageFailure(index_->scanKeysEqual("sparse", "value", "duplicate"));
    expectStorageFailure(index_->scanKeysEqualComposite(
        "composite", {"first", "second"}, {"a", "b"}));
    expectStorageFailure(index_->scanKeysEqualPartial(
        "partial", "value", "duplicate"));
    expectStorageFailure(index_->scanKeysRange(
        "range", "value", "a", "z", true, true, 10, false));
    expectStorageFailure(index_->scanKeysRangeAnchored(
        "range", "value", "a", "z", true, true, 10, false,
        std::make_pair(std::string("a"), std::string("anchor"))));
    expectStorageFailure(index_->scanGeoBox(
        "geo", "location", 52.0, 53.0, 13.0, 14.0, 10));
    expectStorageFailure(index_->scanGeoRadius(
        "geo", "location", 52.52, 13.405, 10.0, 10));
    expectStorageFailure(index_->scanFulltextWithScores(
        "fulltext", "body", "alpha", 10));
    expectStorageFailure(index_->scanFulltextPhrase(
        "fulltext", "body", "archive alpha", 10));
    expectStorageFailure(index_->scanFulltextFuzzy(
        "fulltext", "body", "alpha", 1, 10));

    read_failure_->store(false, std::memory_order_release);
    const auto [status, keys] =
        index_->scanKeysEqual("regular", "value", "duplicate");
    EXPECT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, std::vector<std::string>{"regular-one"});

    ASSERT_TRUE(db_->close());
    const auto unavailable =
        index_->scanKeysEqual("regular", "value", "duplicate");
    EXPECT_FALSE(unavailable.first.ok);
    EXPECT_TRUE(unavailable.second.empty());
    ASSERT_TRUE(unavailable.first.storage_error);
    EXPECT_EQ(unavailable.first.storage_error->code(),
              errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    EXPECT_EQ(unavailable.first.outcome,
              SecondaryIndexManager::Status::Outcome::Unavailable);
}

TEST_F(SecondaryIndexStagedWritesTest,
       TransactionReadPreservesTypedInjectedStorageError) {
    index_.reset();
    db_->close();
    db_.reset();

    read_failure_ = std::make_shared<std::atomic<bool>>(false);
    read_failure_env_ =
        std::make_unique<IndexReadFailureEnv>(read_failure_);
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.env = read_failure_env_.get();
    config.enable_high_parallel_tuning = false;
    config.block_cache_size_mb = 0;
    config.bloom_bits_per_key = 0;
    config.cache_index_and_filter_blocks = false;
    config.pin_l0_filter_and_index_blocks_in_cache = false;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    index_ = std::make_unique<SecondaryIndexManager>(*db_);
    ASSERT_TRUE(index_->createIndex("typed_mvcc_read", "value").ok);
    ASSERT_TRUE(index_->put(
        "typed_mvcc_read", entity("one", "match")).ok);
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    read_failure_->store(true, std::memory_order_release);
    auto [status, keys] = index_->scanKeysEqual(
        "typed_mvcc_read", "value", "match", *txn);
    read_failure_->store(false, std::memory_order_release);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(keys.empty());
    ASSERT_TRUE(status.storage_error);
    EXPECT_EQ(status.storage_error->code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_EQ(status.outcome,
              SecondaryIndexManager::Status::Outcome::Unavailable);
    txn->rollback();
}

TEST_F(SecondaryIndexStagedWritesTest,
       OfflineRebuildReadFailurePreservesPublishedIndexAndCanRetry) {
    index_.reset();
    db_->close();
    db_.reset();

    read_failure_ = std::make_shared<std::atomic<bool>>(false);
    read_failure_env_ =
        std::make_unique<IndexReadFailureEnv>(read_failure_);
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.env = read_failure_env_.get();
    config.enable_high_parallel_tuning = false;
    config.block_cache_size_mb = 0;
    config.bloom_bits_per_key = 0;
    config.cache_index_and_filter_blocks = false;
    config.pin_l0_filter_and_index_blocks_in_cache = false;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    index_ = std::make_unique<SecondaryIndexManager>(*db_);

    ASSERT_TRUE(index_->createIndex("read_failure", "value").ok);
    ASSERT_TRUE(index_->put(
        "read_failure", entity("preserved", "published")).ok);
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    read_failure_->store(true, std::memory_order_release);
    const auto failed = index_->rebuildIndex("read_failure", "value");
    EXPECT_FALSE(failed.ok);
    EXPECT_TRUE(
        failed.message.find("storage read failed") != std::string::npos ||
        failed.message.find("injected secondary-index read failure") !=
            std::string::npos);

    read_failure_->store(false, std::memory_order_release);
    auto [live_status, live_keys] =
        index_->scanKeysEqual("read_failure", "value", "published");
    ASSERT_TRUE(live_status.ok);
    EXPECT_EQ(live_keys, std::vector<std::string>{"preserved"});
    ASSERT_TRUE(index_->rebuildIndex("read_failure", "value").ok);
    EXPECT_EQ(countPrefix("__rb__:idx:read_failure:value:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       DropScanFailurePreservesEverySecondaryIndexCategory) {
    index_.reset();
    db_->close();
    db_.reset();

    read_failure_ = std::make_shared<std::atomic<bool>>(false);
    read_failure_env_ =
        std::make_unique<IndexReadFailureEnv>(read_failure_);
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.env = read_failure_env_.get();
    config.enable_high_parallel_tuning = false;
    config.block_cache_size_mb = 0;
    config.bloom_bits_per_key = 0;
    config.cache_index_and_filter_blocks = false;
    config.pin_l0_filter_and_index_blocks_in_cache = false;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    index_ = std::make_unique<SecondaryIndexManager>(*db_);

    ASSERT_TRUE(index_->createIndex("regular", "value").ok);
    ASSERT_TRUE(index_->createCompositeIndex(
                    "composite", {"first", "second"}).ok);
    ASSERT_TRUE(index_->createSparseIndex("sparse", "value").ok);
    ASSERT_TRUE(index_->createPartialIndex(
                    "partial", "value", "active = 'yes'").ok);
    ASSERT_TRUE(index_->put("regular", entity("regular-one")).ok);
    ASSERT_TRUE(index_->put("composite", entity("composite-one")).ok);
    ASSERT_TRUE(index_->put("sparse", entity("sparse-one")).ok);
    ASSERT_TRUE(index_->put("partial", entity("partial-one")).ok);
    ASSERT_TRUE(index_->put("range", entity("range-one")).ok);
    ASSERT_TRUE(index_->createRangeIndex("range", "value").ok);
    ASSERT_TRUE(index_->createFulltextIndex("fulltext", "value").ok);
    ASSERT_TRUE(index_->put("fulltext", entity("fulltext-one")).ok);
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    const auto expectScanFailure = [this](
                                       const std::string& kind,
                                       const auto& drop) {
        SCOPED_TRACE(kind);
        ASSERT_TRUE(db_->close());
        ASSERT_TRUE(db_->open());
        read_failure_->store(true, std::memory_order_release);
        const auto failed = drop();
        read_failure_->store(false, std::memory_order_release);
        EXPECT_FALSE(failed.ok);
        EXPECT_TRUE(
            failed.message.find("scan failed") != std::string::npos ||
            failed.message.find("injected secondary-index read failure") !=
                std::string::npos)
            << failed.message;
    };

    expectScanFailure("regular",
                      [this] { return index_->dropIndex("regular", "value"); });
    EXPECT_TRUE(index_->hasIndex("regular", "value"));
    EXPECT_EQ(countPrefix("idx:regular:value:"), 1u);

    expectScanFailure(
        "composite",
        [this] {
            return index_->dropCompositeIndex(
                "composite", {"first", "second"});
        });
    EXPECT_TRUE(index_->hasCompositeIndex(
        "composite", {"first", "second"}));
    EXPECT_EQ(countPrefix("idx:composite:first+second:"), 1u);

    expectScanFailure(
        "sparse",
        [this] { return index_->dropSparseIndex("sparse", "value"); });
    EXPECT_TRUE(index_->hasSparseIndex("sparse", "value"));
    EXPECT_EQ(countPrefix("sidx:sparse:value:"), 1u);

    expectScanFailure(
        "range",
        [this] { return index_->dropRangeIndex("range", "value"); });
    EXPECT_TRUE(index_->hasRangeIndex("range", "value"));
    EXPECT_EQ(countPrefix("ridx:v1:range:value:"), 1u);

    expectScanFailure(
        "partial",
        [this] { return index_->dropPartialIndex("partial", "value"); });
    EXPECT_TRUE(index_->hasPartialIndex("partial", "value"));
    EXPECT_EQ(countPrefix("pidx:partial:value:"), 1u);

    expectScanFailure(
        "fulltext",
        [this] {
            return index_->dropFulltextIndex("fulltext", "value");
        });
    EXPECT_TRUE(index_->hasFulltextIndex("fulltext", "value"));
    EXPECT_EQ(countPrefix("ftidx:fulltext:value:"), 1u);
    EXPECT_GT(countPrefix("fttf:fulltext:value:"), 0u);
    EXPECT_GT(countPrefix("ftdlen:fulltext:value:"), 0u);
}

TEST_F(SecondaryIndexStagedWritesTest,
       UniqueWritesFailClosedOnInjectedIteratorErrors) {
    index_.reset();
    db_->close();
    db_.reset();

    read_failure_ = std::make_shared<std::atomic<bool>>(false);
    read_failure_env_ =
        std::make_unique<IndexReadFailureEnv>(read_failure_);
    RocksDBWrapper::Config config;
    config.db_path = db_path_.string();
    config.env = read_failure_env_.get();
    config.enable_high_parallel_tuning = false;
    config.block_cache_size_mb = 0;
    config.bloom_bits_per_key = 0;
    config.cache_index_and_filter_blocks = false;
    config.pin_l0_filter_and_index_blocks_in_cache = false;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    db_ = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    index_ = std::make_unique<SecondaryIndexManager>(*db_);

    for (const std::string kind :
         {"regular", "composite", "sparse", "partial"}) {
        SCOPED_TRACE(kind);
        ASSERT_TRUE(createUnique(kind).ok);
        ASSERT_TRUE(index_->put(
            kind, uniqueEntity("existing-" + kind, "existing")).ok);
        ASSERT_EQ(countPrefix(prefix(kind, "existing")), 1u);
    }
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    for (const std::string kind :
         {"regular", "composite", "sparse", "partial"}) {
        SCOPED_TRACE(kind);
        const std::string batch_pk = "batch-" + kind;
        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        batch->put(KeySchema::makeRelationalKey(kind, batch_pk),
                   entity(batch_pk, "candidate-old").serialize());

        read_failure_->store(true, std::memory_order_release);
        const auto batch_status =
            index_->put(kind, uniqueEntity(batch_pk, "existing"), *batch);
        EXPECT_FALSE(batch_status.ok);
        if (batch_status.storage_error) {
            EXPECT_EQ(batch_status.storage_error->code(),
                      errors::ErrorCode::ERR_STORAGE_IO_ERROR);
            EXPECT_EQ(batch_status.outcome,
                      SecondaryIndexManager::Status::Outcome::Unavailable);
            EXPECT_NE(batch_status.storage_error->context().find(
                          "injected secondary-index read failure"),
                      std::string::npos);
        } else {
            EXPECT_NE(batch_status.message.find("constraint violation"),
                      std::string::npos) << batch_status.message;
        }
        EXPECT_FALSE(batch->commit())
            << "a failed uniqueness scan must poison the batch";
        batch->rollback();

        const std::string txn_pk = "transaction-" + kind;
        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());
        ASSERT_TRUE(txn->put(
            KeySchema::makeRelationalKey(kind, txn_pk),
            entity(txn_pk, "candidate-old").serialize()));

        const auto txn_status =
            index_->put(kind, uniqueEntity(txn_pk, "existing"), *txn);
        EXPECT_FALSE(txn_status.ok);
        if (txn_status.storage_error) {
            EXPECT_EQ(txn_status.storage_error->code(),
                      errors::ErrorCode::ERR_STORAGE_IO_ERROR);
            EXPECT_EQ(txn_status.outcome,
                      SecondaryIndexManager::Status::Outcome::Unavailable);
            EXPECT_NE(txn_status.storage_error->context().find(
                          "injected secondary-index read failure"),
                      std::string::npos);
        } else {
            EXPECT_NE(txn_status.message.find("constraint violation"),
                      std::string::npos) << txn_status.message;
        }
        EXPECT_FALSE(txn->commit())
            << "a failed uniqueness scan must poison the transaction";
        txn->rollback();

        read_failure_->store(false, std::memory_order_release);
        for (const std::string_view pk : {std::string_view(batch_pk),
                                          std::string_view(txn_pk)}) {
            const auto stored =
                db_->get(KeySchema::makeRelationalKey(kind, pk));
            ASSERT_TRUE(stored) << stored.error().message();
            EXPECT_FALSE(stored.value());
        }
        EXPECT_EQ(countPrefix(prefix(kind, "existing")), 1u);
    }
}

}  // namespace
}  // namespace themis
