#include <gtest/gtest.h>
#include <rocksdb/env.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "index/secondary_index.h"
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

    fs::path db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::shared_ptr<std::atomic<bool>> read_failure_;
    std::unique_ptr<IndexReadFailureEnv> read_failure_env_;
};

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
    ASSERT_TRUE(index_->put("regular", entity("regular-one")).ok);
    ASSERT_TRUE(index_->put("composite", entity("composite-one")).ok);
    ASSERT_TRUE(index_->put("sparse", entity("sparse-one")).ok);
    ASSERT_TRUE(index_->put("partial", entity("partial-one")).ok);
    db_->flush();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());

    read_failure_->store(true, std::memory_order_release);

    const auto expectStorageFailure =
        [](const std::pair<SecondaryIndexManager::Status,
                           std::vector<std::string>>& result) {
            EXPECT_FALSE(result.first.ok);
            EXPECT_TRUE(result.second.empty());
            EXPECT_NE(result.first.message.find("storage read failed"),
                      std::string::npos);
        };
    expectStorageFailure(
        index_->scanKeysEqual("regular", "value", "duplicate"));
    expectStorageFailure(index_->scanKeysEqual("sparse", "value", "duplicate"));
    expectStorageFailure(index_->scanKeysEqualComposite(
        "composite", {"first", "second"}, {"a", "b"}));
    expectStorageFailure(index_->scanKeysEqualPartial(
        "partial", "value", "duplicate"));

    read_failure_->store(false, std::memory_order_release);
    const auto [status, keys] =
        index_->scanKeysEqual("regular", "value", "duplicate");
    EXPECT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, std::vector<std::string>{"regular-one"});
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
        const std::string staged_batch_pk = "staged-" + batch_pk;
        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        batch->put(KeySchema::makeRelationalKey(kind, staged_batch_pk),
                   entity(staged_batch_pk, "old").serialize());

        read_failure_->store(true, std::memory_order_release);
        const auto batch_status =
            index_->put(kind, uniqueEntity(batch_pk, "existing"), *batch);
        EXPECT_FALSE(batch_status.ok);
        EXPECT_TRUE(
            batch_status.message.find("injected secondary-index read failure") !=
                std::string::npos ||
            batch_status.message.find("constraint violation") !=
                std::string::npos) << batch_status.message;
        EXPECT_FALSE(batch->commit())
            << "a failed uniqueness scan must poison the batch";
        batch->rollback();

        const std::string txn_pk = "transaction-" + kind;
        const std::string staged_txn_pk = "staged-" + txn_pk;
        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());
        ASSERT_TRUE(txn->put(
            KeySchema::makeRelationalKey(kind, staged_txn_pk),
            entity(staged_txn_pk, "old").serialize()));

        const auto txn_status =
            index_->put(kind, uniqueEntity(txn_pk, "existing"), *txn);
        EXPECT_FALSE(txn_status.ok);
        EXPECT_TRUE(
            txn_status.message.find("injected secondary-index read failure") !=
                std::string::npos ||
            txn_status.message.find("constraint violation") !=
                std::string::npos) << txn_status.message;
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
        for (const std::string_view pk :
             {std::string_view(staged_batch_pk),
              std::string_view(staged_txn_pk)}) {
            const auto stored =
                db_->get(KeySchema::makeRelationalKey(kind, pk));
            ASSERT_TRUE(stored) << stored.error().message();
            EXPECT_FALSE(stored.value());
        }
    }
}

}  // namespace
}  // namespace themis
