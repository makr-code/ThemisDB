#include "transaction/transaction_manager.h"
#include <gtest/gtest.h>
#include "transaction/saga.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include <rocksdb/env.h>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <limits>
#include <thread>
#include <chrono>

using namespace themis;

class TransactionReadFailureFile final : public rocksdb::RandomAccessFile {
public:
    TransactionReadFailureFile(
        std::unique_ptr<rocksdb::RandomAccessFile> delegate,
        const std::atomic<bool>& enabled)
        : delegate_(std::move(delegate)), enabled_(enabled) {}

    rocksdb::Status Read(
        uint64_t offset, size_t bytes, rocksdb::Slice* result,
        char* scratch) const override {
        if (enabled_.load(std::memory_order_acquire)) {
            return rocksdb::Status::IOError(
                "injected transaction entity read failure");
        }
        return delegate_->Read(offset, bytes, result, scratch);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    const std::atomic<bool>& enabled_;
};

class TransactionReadFailureEnv final : public rocksdb::EnvWrapper {
public:
    TransactionReadFailureEnv()
        : rocksdb::EnvWrapper(rocksdb::Env::Default()) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = target()->NewRandomAccessFile(file_name, result, options);
        if (status.ok() &&
            std::filesystem::path(file_name).extension() == ".sst") {
            *result = std::make_unique<TransactionReadFailureFile>(
                std::move(*result), enabled_);
        }
        return status;
    }

    void enable() noexcept {
        enabled_.store(true, std::memory_order_release);
    }

private:
    std::atomic<bool> enabled_{false};
};

class TransactionManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        const auto suffix = std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(sequence.fetch_add(1));
        test_db_path_ = (std::filesystem::temp_directory_path() /
                         ("themis_transaction_manager_test-" + suffix)).string();
        ASSERT_TRUE(std::filesystem::create_directory(test_db_path_));
        owns_db_path_ = true;
        
        // Create RocksDB wrapper
        RocksDBWrapper::Config config;
        config.db_path = test_db_path_;
        config.memtable_size_mb = 64;
        config.block_cache_size_mb = 128;
        
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        
        // Create index managers
        secondary_index_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_index_ = std::make_unique<GraphIndexManager>(*db_);
        vector_index_ = std::make_unique<VectorIndexManager>(*db_);
        
        // Create transaction manager
        tx_manager_ = std::make_unique<TransactionManager>(*db_, *secondary_index_, *graph_index_, *vector_index_);
    }
    
    void TearDown() override {
        tx_manager_.reset();
        vector_index_.reset();
        secondary_index_.reset();
        graph_index_.reset();
        if (db_) {
            EXPECT_TRUE(db_->close());
        }
        db_.reset();

        if (owns_db_path_) {
            std::filesystem::remove_all(test_db_path_);
        }
    }
    
    std::string test_db_path_;
    bool owns_db_path_{false};
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_index_;
    std::unique_ptr<GraphIndexManager> graph_index_;
    std::unique_ptr<VectorIndexManager> vector_index_;
    std::unique_ptr<TransactionManager> tx_manager_;

    [[nodiscard]] std::optional<std::vector<uint8_t>> read(std::string_view key) {
        auto result = db_->get(key);
        EXPECT_TRUE(result) << (result ? "" : result.error().message());
        return result ? std::move(result.value()) : std::nullopt;
    }
};

// ===== Basic Transaction Tests =====

TEST_F(TransactionManagerTest, RejectedVectorOperationsDoNotStageEntityMutations) {
    ASSERT_TRUE(vector_index_->init("documents", 3).ok);
    BaseEntity original("existing");
    original.setField("embedding", std::vector<float>{1.0f, 2.0f, 3.0f});
    const auto original_bytes = original.serialize();
    const auto existing_key = KeySchema::makeVectorKey("documents", "existing");
    const auto new_key = KeySchema::makeVectorKey("documents", "new");
    ASSERT_TRUE(db_->put(existing_key, original_bytes));

    BaseEntity replacement("existing");
    replacement.setField("embedding", std::vector<float>{4.0f, 5.0f, 6.0f});
    BaseEntity added("new");
    added.setField("embedding", std::vector<float>{7.0f, 8.0f, 9.0f});
    for (int operation = 0; operation < 3; ++operation) {
        SCOPED_TRACE(operation);
        auto id = tx_manager_->beginTransaction();
        auto txn = tx_manager_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        const auto other_key = "other" + std::to_string(operation);
        BaseEntity unrelated(other_key);
        unrelated.setField("name", std::string("preserved"));
        ASSERT_TRUE(txn->putEntity("users", unrelated).ok);
        const auto status = operation == 0 ? txn->addVector(added)
                          : operation == 1 ? txn->updateVector(replacement)
                                           : txn->removeVector("existing");
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
        ASSERT_TRUE(tx_manager_->commitTransaction(id).ok);
        EXPECT_FALSE(read(new_key).has_value());
        const auto actual = read(existing_key);
        ASSERT_TRUE(actual);
        EXPECT_EQ(*actual, original_bytes);
        EXPECT_TRUE(read("rel:users:" + other_key).has_value());
    }
}

TEST_F(TransactionManagerTest, BeginTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    EXPECT_GT(txn_id, 0);
    
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    EXPECT_EQ(txn->getId(), txn_id);
    EXPECT_FALSE(txn->isFinished());
}

TEST_F(TransactionManagerTest, BeginMultipleTransactions) {
    auto txn_id1 = tx_manager_->beginTransaction();
    auto txn_id2 = tx_manager_->beginTransaction();
    auto txn_id3 = tx_manager_->beginTransaction();
    
    EXPECT_NE(txn_id1, txn_id2);
    EXPECT_NE(txn_id2, txn_id3);
    EXPECT_NE(txn_id1, txn_id3);
    
    auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_begun, 3);
    EXPECT_EQ(stats.active_count, 3);
}

TEST_F(TransactionManagerTest, TransactionMultiGetPreservesOrderAndOwnWrites) {
    ASSERT_TRUE(db_->put("alpha", "a"));
    ASSERT_TRUE(db_->put("gamma", "g"));

    auto txn = db_->beginTransaction();
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->put("beta", std::vector<uint8_t>{'b'}));

    const auto result =
        txn->multiGetChecked({"beta", "missing", "alpha", "beta", "gamma"});
    ASSERT_TRUE(result) << result.error().message();
    ASSERT_EQ(result.value().size(), 5u);
    ASSERT_TRUE(result.value()[0]);
    EXPECT_EQ(*result.value()[0], (std::vector<uint8_t>{'b'}));
    EXPECT_FALSE(result.value()[1]);
    ASSERT_TRUE(result.value()[2]);
    EXPECT_EQ(*result.value()[2], (std::vector<uint8_t>{'a'}));
    ASSERT_TRUE(result.value()[3]);
    EXPECT_EQ(*result.value()[3], (std::vector<uint8_t>{'b'}));
    ASSERT_TRUE(result.value()[4]);
    EXPECT_EQ(*result.value()[4], (std::vector<uint8_t>{'g'}));
    txn->rollback();
}

TEST_F(TransactionManagerTest, TransactionMultiGetHonorsSnapshotAndInactiveState) {
    ASSERT_TRUE(db_->put("snapshot-key", "before"));
    auto txn = db_->beginTransaction(
        RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(db_->put("snapshot-key", "after"));

    const auto result = txn->multiGetChecked({"snapshot-key"});
    ASSERT_TRUE(result) << result.error().message();
    ASSERT_EQ(result.value().size(), 1u);
    ASSERT_TRUE(result.value()[0]);
    EXPECT_EQ(
        std::string(
            result.value()[0]->begin(), result.value()[0]->end()),
        "before");
    txn->rollback();
    EXPECT_FALSE(txn->multiGetChecked({"snapshot-key"}));
}

TEST_F(TransactionManagerTest, CommitTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Add entity in transaction
    BaseEntity entity("user1");
    entity.setField("name", std::string("Alice"));
    entity.setField("age", int64_t(30));
    
    auto put_status = txn->putEntity("users", entity);
    EXPECT_TRUE(put_status.ok);
    
    // Commit
    auto commit_status = tx_manager_->commitTransaction(txn_id);
    EXPECT_TRUE(commit_status.ok);
    
    // Verify transaction is finished
    EXPECT_TRUE(txn->isFinished());
    
    // Verify stats
    auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_committed, 1);
    EXPECT_EQ(stats.active_count, 0);
}

TEST_F(TransactionManagerTest, RollbackTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Add entity in transaction
    BaseEntity entity("user1");
    entity.setField("name", std::string("Bob"));
    
    auto put_status = txn->putEntity("users", entity);
    EXPECT_TRUE(put_status.ok);
    
    // Rollback
    tx_manager_->rollbackTransaction(txn_id);
    
    // Verify transaction is finished
    EXPECT_TRUE(txn->isFinished());
    
    // Verify stats
    auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_aborted, 1);
    EXPECT_EQ(stats.active_count, 0);
}

TEST_F(TransactionManagerTest, ReadEntityJsonReturnsUncommittedWriteInSameTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("user-read-1");
    entity.setField("name", std::string("Alice"));
    entity.setField("age", int64_t(42));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    auto json = txn->readEntityJson("users", "user-read-1");
    ASSERT_TRUE(json);
    ASSERT_TRUE(json.value());
    EXPECT_NE(json.value()->find("Alice"), std::string::npos);
}

TEST_F(TransactionManagerTest, ReadEntityJsonUsesCanonicalRelationalKey) {
    BaseEntity entity("user-canonical-read");
    entity.setField("name", std::string("Canonical"));
    ASSERT_TRUE(secondary_index_->put("users", entity).ok);

    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    const auto json = txn->readEntityJson("users", "user-canonical-read");
    ASSERT_TRUE(json);
    ASSERT_TRUE(json.value());
    EXPECT_NE(json.value()->find("Canonical"), std::string::npos);
    tx_manager_->rollbackTransaction(txn_id);
}

TEST_F(TransactionManagerTest, CheckedReadDistinguishesAbsenceAndFailure) {
    const auto id = tx_manager_->beginTransaction("tenant-a");
    auto txn = tx_manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("one");
    entity.setField("name", std::string("Alice"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    const auto found = txn->readEntityJsonChecked("users", "one");
    ASSERT_TRUE(found);
    ASSERT_TRUE(found->has_value());
    EXPECT_NE(found->value().find("Alice"), std::string::npos);
    const auto missing = txn->readEntityJsonChecked("users", "missing");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing->has_value());
    const auto serialized = entity.serialize();
    const auto exact_limit = txn->readEntityJsonChecked(
        "users", "one", serialized.size());
    ASSERT_TRUE(exact_limit);
    EXPECT_TRUE(exact_limit->has_value());
    const auto below_limit = txn->readEntityJsonChecked(
        "users", "one", serialized.size() - 1);
    ASSERT_FALSE(below_limit);
    EXPECT_EQ(below_limit.error().code(),
              errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
    const auto invalid_limit = txn->readEntityJsonChecked("users", "one", 0);
    ASSERT_FALSE(invalid_limit);
    EXPECT_EQ(invalid_limit.error().code(),
              errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
    const auto invalid = txn->readEntityJsonChecked("users:bad", "one");
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code(), errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
    ASSERT_TRUE(tx_manager_->rollbackTransaction(id));
    const auto inactive = txn->readEntityJsonChecked("users", "one");
    ASSERT_FALSE(inactive);
    EXPECT_EQ(inactive.error().code(), errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED);
}

TEST_F(TransactionManagerTest, CheckedReadReportsCorruptEntityAndIsolatesTenants) {
    const auto writer_id = tx_manager_->beginTransaction("tenant-a");
    auto writer = tx_manager_->getTransaction(writer_id);
    ASSERT_NE(writer, nullptr);
    BaseEntity entity("one");
    entity.setField("name", std::string("private"));
    ASSERT_TRUE(writer->putEntity("users", entity).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(writer_id).ok);

    const auto other_id = tx_manager_->beginTransaction("tenant-b");
    auto other = tx_manager_->getTransaction(other_id);
    ASSERT_NE(other, nullptr);
    const auto other_result = other->readEntityJsonChecked("users", "one");
    ASSERT_TRUE(other_result);
    EXPECT_FALSE(other_result->has_value());
    ASSERT_TRUE(tx_manager_->rollbackTransaction(other_id));

    ASSERT_TRUE(db_->put("rel:tenant:tenant-a:users:corrupt", "not-a-serialized-entity"));
    const auto reader_id = tx_manager_->beginTransaction("tenant-a");
    auto reader = tx_manager_->getTransaction(reader_id);
    ASSERT_NE(reader, nullptr);
    const auto corrupted = reader->readEntityJsonChecked("users", "corrupt");
    ASSERT_FALSE(corrupted);
    EXPECT_EQ(corrupted.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    ASSERT_TRUE(tx_manager_->rollbackTransaction(reader_id));

    ASSERT_TRUE(db_->put(
        "rel:tenant:tenant-a:users:malformed-binary",
        std::vector<uint8_t>{0x7e, 0x01, 0x02}));
    BaseEntity nonfinite("nonfinite");
    nonfinite.setField("value", std::numeric_limits<double>::quiet_NaN());
    ASSERT_TRUE(db_->put(
        "rel:tenant:tenant-a:users:nonfinite", nonfinite.serialize()));

    const auto malformed_id = tx_manager_->beginTransaction("tenant-a");
    auto malformed_reader = tx_manager_->getTransaction(malformed_id);
    ASSERT_NE(malformed_reader, nullptr);
    const auto malformed_binary = malformed_reader->readEntityJsonChecked(
        "users", "malformed-binary");
    ASSERT_FALSE(malformed_binary);
    EXPECT_EQ(malformed_binary.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    const auto nonfinite_result = malformed_reader->readEntityJsonChecked(
        "users", "nonfinite");
    ASSERT_FALSE(nonfinite_result);
    EXPECT_EQ(nonfinite_result.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    ASSERT_TRUE(tx_manager_->rollbackTransaction(malformed_id));
}

TEST_F(TransactionManagerTest, EntityVersionRejectsMalformedOCCMarkers) {
    const std::array<std::pair<std::string, std::vector<uint8_t>>, 3> markers{{
        {"short", std::vector<uint8_t>(7, 1)},
        {"oversized", std::vector<uint8_t>(9, 1)},
        {"zero", std::vector<uint8_t>(8, 0)},
    }};
    for (const auto& [primary_key, bytes] : markers) {
        ASSERT_TRUE(db_->put(
            "tenant:tenant-a:occ:ver:users:" + primary_key, bytes));
    }

    const auto id = tx_manager_->beginTransaction("tenant-a");
    auto transaction = tx_manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    for (const auto& [primary_key, bytes] : markers) {
        SCOPED_TRACE(primary_key);
        (void)bytes;
        const auto version =
            transaction->getEntityVersion("users", primary_key);
        ASSERT_FALSE(version);
        EXPECT_EQ(version.error().code(),
                  errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    }
    ASSERT_TRUE(tx_manager_->rollbackTransaction(id));
}

TEST_F(TransactionManagerTest, ReadEntityJsonUsesCheckedErrorsAcrossCloseReopen) {
    const auto writer_id = tx_manager_->beginTransaction("tenant-a");
    auto writer = tx_manager_->getTransaction(writer_id);
    ASSERT_NE(writer, nullptr);
    BaseEntity entity("durable");
    entity.setField("name", std::string("persistent"));
    ASSERT_TRUE(writer->putEntity("users", entity).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(writer_id).ok);

    tx_manager_.reset();
    graph_index_.reset();
    vector_index_.reset();
    secondary_index_.reset();
    ASSERT_TRUE(db_->close());
    ASSERT_TRUE(db_->open());
    secondary_index_ =
        std::make_unique<SecondaryIndexManager>(*db_);
    graph_index_ = std::make_unique<GraphIndexManager>(*db_);
    vector_index_ = std::make_unique<VectorIndexManager>(*db_);
    tx_manager_ = std::make_unique<TransactionManager>(
        *db_, *secondary_index_, *graph_index_, *vector_index_);

    const auto id = tx_manager_->beginTransaction("tenant-a");
    auto reader = tx_manager_->getTransaction(id);
    ASSERT_NE(reader, nullptr);
    const auto found = reader->readEntityJson("users", "durable");
    ASSERT_TRUE(found);
    ASSERT_TRUE(found->has_value());
    EXPECT_NE(found->value().find("persistent"), std::string::npos);
    const auto missing = reader->readEntityJson("users", "missing");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing->has_value());
    const auto invalid = reader->readEntityJson("users:invalid", "durable");
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code(),
              errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
    ASSERT_TRUE(tx_manager_->rollbackTransaction(id));
    const auto inactive = reader->readEntityJson("users", "durable");
    ASSERT_FALSE(inactive);
    EXPECT_EQ(inactive.error().code(),
              errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED);
}

TEST(TransactionManagerReadFault, BackendFailureIsNotAbsence) {
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_transaction_read_fault_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    TransactionReadFailureEnv environment;
    RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.env = &environment;
    config.memtable_size_mb = 8;
    config.block_cache_size_mb = 1;
    config.enable_blobdb = false;
    config.enable_blob_streaming = false;
    auto db = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    SecondaryIndexManager secondary(*db);
    GraphIndexManager graph(*db);
    VectorIndexManager vector(*db);
    TransactionManager transactions(*db, secondary, graph, vector);
    const auto id = transactions.beginTransaction();
    auto transaction = transactions.getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    BaseEntity stored("fault");
    stored.setField("payload", std::string(2 * 1024 * 1024, 'x'));
    ASSERT_TRUE(db->put(
        KeySchema::makeRelationalKey("users", "fault"),
        stored.serialize()));
    db->flush();
    environment.enable();
    const auto result =
        transaction->readEntityJsonChecked("users", "fault");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_NE(result.error().message().find(
        "injected transaction entity read failure"), std::string::npos);
    (void)transactions.rollbackTransactionOutcome(id);
    EXPECT_TRUE(db->close());
    std::filesystem::remove_all(path);
}

TEST_F(TransactionManagerTest, PutEntityWritesOnlyCanonicalRelationalKey) {
    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("user-canonical-write");
    entity.setField("name", std::string("Canonical"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    const auto commit_status = tx_manager_->commitTransaction(txn_id);
    ASSERT_TRUE(commit_status.ok) << commit_status.message;

    auto canonical = read("rel:users:user-canonical-write");
    ASSERT_TRUE(canonical);
    auto stale = read("entity:users:user-canonical-write");
    EXPECT_FALSE(stale);

    const auto result = tx_manager_->explainTransaction(txn_id);
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->write_set.size(), 1u);
    EXPECT_EQ(result->write_set[0].key, "rel:users:user-canonical-write");
}

TEST_F(TransactionManagerTest, BulkPutPrefetchedPreimagesHandleDuplicatePrimaryKeys) {
    ASSERT_TRUE(secondary_index_->createIndex("users", "city").ok);

    BaseEntity original("duplicate-bulk");
    original.setField("city", std::string("Original"));
    ASSERT_TRUE(secondary_index_->put("users", original).ok);

    BaseEntity first("duplicate-bulk");
    first.setField("city", std::string("First"));
    BaseEntity last("duplicate-bulk");
    last.setField("city", std::string("Last"));

    const auto txn_id = tx_manager_->beginTransaction();
    const auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->bulkPutEntities("users", {first, last}).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);

    const auto stored = db_->get(
        KeySchema::makeRelationalKey("users", "duplicate-bulk"));
    ASSERT_TRUE(stored);
    ASSERT_TRUE(stored.value());
    const auto decoded =
        BaseEntity::deserialize("duplicate-bulk", *stored.value());
    EXPECT_EQ(decoded.getFieldAsString("city"), "Last");

    auto [original_status, original_keys] =
        secondary_index_->scanKeysEqual("users", "city", "Original");
    EXPECT_TRUE(original_status.ok);
    EXPECT_TRUE(original_keys.empty());
    auto [first_status, first_keys] =
        secondary_index_->scanKeysEqual("users", "city", "First");
    EXPECT_TRUE(first_status.ok);
    EXPECT_TRUE(first_keys.empty());
    auto [last_status, last_keys] =
        secondary_index_->scanKeysEqual("users", "city", "Last");
    EXPECT_TRUE(last_status.ok);
    EXPECT_EQ(last_keys, (std::vector<std::string>{"duplicate-bulk"}));
}

TEST_F(TransactionManagerTest, PutEntityRejectsInvalidRelationalKeyComponents) {
    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("user:invalid");
    EXPECT_FALSE(txn->putEntity("users", entity).ok);
    EXPECT_FALSE(txn->putEntity("user:table", BaseEntity("user-valid")).ok);
    EXPECT_FALSE(txn->eraseEntity("users", "user:invalid").ok);
    EXPECT_FALSE(txn->optimisticPut("user:table", BaseEntity("user-valid"), 0).ok);
    EXPECT_FALSE(txn->optimisticErase("users", "user:invalid", 1).ok);
    EXPECT_FALSE(txn->bulkPutEntities(
        "users", {BaseEntity("valid"), entity}).ok);
    EXPECT_FALSE(txn->bulkEraseEntities("users", {"valid", "user:invalid"}).ok);
    EXPECT_FALSE(txn->readEntityJson("user:table", "user-valid").has_value());
    EXPECT_FALSE(txn->getEntityVersion("users", "user:invalid"));
    auto missing = txn->readEntityJson("users", "valid");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing.value());
    auto entity_missing = read("entity:users:valid");
    EXPECT_FALSE(entity_missing);
    tx_manager_->rollbackTransaction(txn_id);

    const auto invalid_tenant_id = tx_manager_->beginTransaction("tenant:invalid");
    const auto invalid_tenant_txn = tx_manager_->getTransaction(invalid_tenant_id);
    EXPECT_EQ(invalid_tenant_txn, nullptr);
}

TEST_F(TransactionManagerTest, UnscopedTransactionsRejectTenantNamespaceTableNames) {
    constexpr std::string_view tenant_id = "a";
    constexpr std::string_view logical_table = "users";
    constexpr std::string_view global_alias = "tenant_61_users";
    constexpr std::string_view primary_key = "shared-primary";

    const auto tenant_txn_id = tx_manager_->beginTransaction(tenant_id);
    auto tenant_txn = tx_manager_->getTransaction(tenant_txn_id);
    ASSERT_NE(tenant_txn, nullptr);
    ASSERT_TRUE(tenant_txn->putEntity(logical_table, BaseEntity(std::string(primary_key))).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(tenant_txn_id).ok);
    auto tenant_record =
        read("rel:tenant:a:users:shared-primary");
    ASSERT_TRUE(tenant_record);

    const auto global_txn_id = tx_manager_->beginTransaction();
    auto global_txn = tx_manager_->getTransaction(global_txn_id);
    ASSERT_NE(global_txn, nullptr);

    EXPECT_FALSE(global_txn->readEntityJson(global_alias, primary_key));
    EXPECT_FALSE(global_txn->putEntity(global_alias, BaseEntity(std::string(primary_key))).ok);
    EXPECT_FALSE(global_txn->eraseEntity(global_alias, primary_key).ok);
    EXPECT_FALSE(global_txn->optimisticPut(
        global_alias, BaseEntity(std::string(primary_key)), 0).ok);
    EXPECT_FALSE(global_txn->optimisticErase(global_alias, primary_key, 0).ok);

    std::vector<BaseEntity> entities;
    entities.emplace_back(std::string(primary_key));
    EXPECT_FALSE(global_txn->bulkPutEntities(global_alias, entities).ok);
    EXPECT_FALSE(global_txn->bulkEraseEntities(
        global_alias, std::vector<std::string>{std::string(primary_key)}).ok);

    tx_manager_->rollbackTransaction(global_txn_id);
}

TEST_F(TransactionManagerTest, ReadEntityJsonSeesDeleteInSameTransaction) {
    auto seed_txn_id = tx_manager_->beginTransaction();
    auto seed_txn = tx_manager_->getTransaction(seed_txn_id);
    ASSERT_NE(seed_txn, nullptr);

    BaseEntity entity("user-read-2");
    entity.setField("name", std::string("Bob"));
    ASSERT_TRUE(seed_txn->putEntity("users", entity).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(seed_txn_id).ok);

    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    ASSERT_TRUE(txn->eraseEntity("users", "user-read-2").ok);
    auto json = txn->readEntityJson("users", "user-read-2");
    ASSERT_TRUE(json);
    EXPECT_FALSE(json.value());
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    auto rel_deleted = read("rel:users:user-read-2");
    EXPECT_FALSE(rel_deleted);
    auto entity_deleted = read("entity:users:user-read-2");
    EXPECT_FALSE(entity_deleted);
}

TEST_F(TransactionManagerTest, FailedEraseRollsBackItsStagingAndPreservesEarlierWrites) {
    const auto relational_key = KeySchema::makeRelationalKey("users", "malformed");
    ASSERT_TRUE(db_->put(relational_key, "not-a-serialized-entity"));
    ASSERT_TRUE(db_->put("entity:users:malformed", "legacy-value"));

    const auto txn_id = tx_manager_->beginTransaction();
    const auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("staged-before-erase")).ok);

    const auto erase_status = txn->eraseEntity("users", "malformed");
    EXPECT_FALSE(erase_status.ok);
    EXPECT_NE(erase_status.message.find("malformed entity preimage"), std::string::npos);

    EXPECT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    EXPECT_TRUE(read(relational_key).has_value());
    const auto legacy_value = read("entity:users:malformed");
    ASSERT_TRUE(legacy_value.has_value());
    EXPECT_EQ(std::string(legacy_value->begin(), legacy_value->end()), "legacy-value");
    EXPECT_TRUE(read(KeySchema::makeRelationalKey(
        "users", "staged-before-erase")).has_value());
}

TEST_F(TransactionManagerTest, SecondaryIndexEraseRejectsMalformedPreimageWithoutStaging) {
    const auto relational_key = KeySchema::makeRelationalKey("users", "malformed-json");
    ASSERT_TRUE(db_->put(relational_key, "{\"broken\":"));

    auto txn = db_->beginTransaction();
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->isActive());
    const auto status = secondary_index_->erase("users", "malformed-json", *txn);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("corrupt"), std::string::npos);
    EXPECT_FALSE(txn->commit());
    txn->rollback();
    const auto stored = read(relational_key);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(std::string(stored->begin(), stored->end()), "{\"broken\":");
}

TEST_F(TransactionManagerTest, SecondaryIndexPutRejectsMalformedPreimageWithoutStaging) {
    const auto relational_key = KeySchema::makeRelationalKey("users", "malformed-json");
    ASSERT_TRUE(db_->put(relational_key, "{\"broken\":"));
    auto txn = db_->beginTransaction();
    ASSERT_NE(txn, nullptr);
    const auto status = secondary_index_->put("users", BaseEntity("malformed-json"), *txn);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("corrupt"), std::string::npos);
    EXPECT_FALSE(txn->commit());
    txn->rollback();
    const auto stored = read(relational_key);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(std::string(stored->begin(), stored->end()), "{\"broken\":");
}

TEST_F(TransactionManagerTest, FailedPutPreservesEarlierWritesOnMalformedPreimage) {
    const auto relational_key = KeySchema::makeRelationalKey("users", "malformed-json");
    ASSERT_TRUE(db_->put(relational_key, "{\"broken\":"));
    const auto txn_id = tx_manager_->beginTransaction();
    const auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(txn->putEntity("users", BaseEntity("staged-before-put")).ok);
    const auto status = txn->putEntity("users", BaseEntity("malformed-json"));
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("malformed entity preimage"), std::string::npos);
    const auto commit_status = tx_manager_->commitTransaction(txn_id);
    ASSERT_TRUE(commit_status.ok) << commit_status.message;
    const auto stored = read(relational_key);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(std::string(stored->begin(), stored->end()), "{\"broken\":");
    EXPECT_TRUE(read(KeySchema::makeRelationalKey("users", "staged-before-put")).has_value());
}

// ===== Atomicity Tests =====

TEST_F(TransactionManagerTest, AtomicMultiEntityCommit) {
    // Create index for testing
    secondary_index_->createIndex("users", "city");
    
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Add multiple entities in single transaction
    BaseEntity entity1("user1");
    entity1.setField("name", std::string("Alice"));
    entity1.setField("city", std::string("Berlin"));
    
    BaseEntity entity2("user2");
    entity2.setField("name", std::string("Bob"));
    entity2.setField("city", std::string("Munich"));
    
    BaseEntity entity3("user3");
    entity3.setField("name", std::string("Charlie"));
    entity3.setField("city", std::string("Berlin"));
    
    EXPECT_TRUE(txn->putEntity("users", entity1).ok);
    EXPECT_TRUE(txn->putEntity("users", entity2).ok);
    EXPECT_TRUE(txn->putEntity("users", entity3).ok);
    
    // Commit all at once
    auto commit_status = tx_manager_->commitTransaction(txn_id);
    EXPECT_TRUE(commit_status.ok);
    
    // Verify all entities exist
    auto [status1, keys1] = secondary_index_->scanKeysEqual("users", "city", "Berlin");
    EXPECT_TRUE(status1.ok);
    EXPECT_EQ(keys1.size(), 2);  // user1 and user3
    
    auto [status2, keys2] = secondary_index_->scanKeysEqual("users", "city", "Munich");
    EXPECT_TRUE(status2.ok);
    EXPECT_EQ(keys2.size(), 1);  // user2
}

TEST_F(TransactionManagerTest, AtomicRollbackPreventsPersistence) {
    // Create index
    secondary_index_->createIndex("users", "email");
    
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Add entities
    BaseEntity entity1("user1");
    entity1.setField("email", std::string("alice@test.com"));
    
    BaseEntity entity2("user2");
    entity2.setField("email", std::string("bob@test.com"));
    
    EXPECT_TRUE(txn->putEntity("users", entity1).ok);
    EXPECT_TRUE(txn->putEntity("users", entity2).ok);
    
    // Rollback instead of commit
    tx_manager_->rollbackTransaction(txn_id);
    
    // Verify NO entities exist in index
    auto [status1, keys1] = secondary_index_->scanKeysEqual("users", "email", "alice@test.com");
    EXPECT_TRUE(status1.ok);
    EXPECT_EQ(keys1.size(), 0);
    
    auto [status2, keys2] = secondary_index_->scanKeysEqual("users", "email", "bob@test.com");
    EXPECT_TRUE(status2.ok);
    EXPECT_EQ(keys2.size(), 0);
}

TEST_F(TransactionManagerTest, FailedCommitFenceRollsBackStagedEntityWrite) {
    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("fenced-user");
    entity.setField("name", std::string("must-not-commit"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    const auto result = txn->commitWithFence([] {
        return std::optional<int>{};
    });

    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.message.find("authorization revalidation failed"),
              std::string::npos);
    EXPECT_TRUE(txn->isFinished());
    EXPECT_FALSE(read("entity:users:fenced-user").has_value());
    EXPECT_FALSE(read("rel:users:fenced-user").has_value());
}

TEST_F(TransactionManagerTest, FailedIndexFenceDoesNotCommitPartialEntityWrite) {
    const std::string legacy_key = "entity:users:partial-user";
    const auto legacy_value = BaseEntity("partial-user").serialize();
    ASSERT_TRUE(db_->put(legacy_key, legacy_value));

    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    ASSERT_TRUE(db_->put("idxddl:generation", "1"));

    const auto put_status =
        txn->putEntity("users", BaseEntity("partial-user"));
    EXPECT_FALSE(put_status.ok);
    EXPECT_NE(put_status.message.find("DDL fence"), std::string::npos);

    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);

    const auto remaining_legacy_value = read(legacy_key);
    ASSERT_TRUE(remaining_legacy_value.has_value());
    EXPECT_EQ(*remaining_legacy_value, legacy_value);
    EXPECT_FALSE(read("rel:users:partial-user").has_value());
}

TEST_F(TransactionManagerTest, IndexBackfillRejectsMalformedEntitiesWithoutReplacingExistingIndex) {
    for (int kind = 0; kind < 4; ++kind) {
        SCOPED_TRACE(kind);
        const auto table = "backfill" + std::to_string(kind);
        BaseEntity entity("valid");
        entity.setField("first", std::string("value"));
        entity.setField("second", std::string("other"));
        ASSERT_TRUE(secondary_index_->put(table, entity).ok);
        const auto create = [&]() {
            switch (kind) {
            case 0: return secondary_index_->createIndex(table, "first", true);
            case 1: return secondary_index_->createCompositeIndex(
                table, {"first", "second"}, true);
            case 2: return secondary_index_->createRangeIndex(table, "first");
            default: return secondary_index_->createSparseIndex(table, "first", true);
            }
        };
        ASSERT_TRUE(create().ok);
        const auto active = [&]() {
            switch (kind) {
            case 0: return secondary_index_->hasIndex(table, "first");
            case 1: return secondary_index_->hasCompositeIndex(table, {"first", "second"});
            case 2: return secondary_index_->hasRangeIndex(table, "first");
            default: return secondary_index_->hasSparseIndex(table, "first");
            }
        };
        ASSERT_TRUE(active());
        const auto prefix = kind == 0 ? "idx:" + table + ":first:"
                          : kind == 1 ? "idx:" + table + ":first+second:"
                          : kind == 2 ? "ridx:v1:" + table + ":first:"
                                      : "sidx:" + table + ":first:";
        std::vector<std::pair<std::string, std::string>> before;
        const auto snapshot = [&](auto& entries) {
            return db_->scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
                entries.emplace_back(key, value);
                return true;
            });
        };
        ASSERT_TRUE(db_->put(KeySchema::makeRelationalKey(table, "corrupt"),
                             std::vector<uint8_t>{'{'}));
        ASSERT_TRUE(snapshot(before));
        ASSERT_FALSE(before.empty());
        const auto status = create();
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("Entity-Scan"), std::string::npos);
        EXPECT_TRUE(active());
        std::vector<std::pair<std::string, std::string>> after;
        ASSERT_TRUE(snapshot(after));
        EXPECT_EQ(before, after);
    }
}

TEST_F(TransactionManagerTest, IndexBackfillRejectsMalformedEntitiesWithoutActivatingNewIndex) {
    for (int kind = 0; kind < 4; ++kind) {
        SCOPED_TRACE(kind);
        const auto table = "newbackfill" + std::to_string(kind);
        ASSERT_TRUE(db_->put(KeySchema::makeRelationalKey(table, "corrupt"),
                             std::vector<uint8_t>{'{'}));
        SecondaryIndexManager::Status status;
        bool active = false;
        switch (kind) {
        case 0:
            status = secondary_index_->createIndex(table, "first", true);
            active = secondary_index_->hasIndex(table, "first");
            break;
        case 1:
            status = secondary_index_->createCompositeIndex(table, {"first", "second"}, true);
            active = secondary_index_->hasCompositeIndex(table, {"first", "second"});
            break;
        case 2:
            status = secondary_index_->createRangeIndex(table, "first");
            active = secondary_index_->hasRangeIndex(table, "first");
            break;
        default:
            status = secondary_index_->createSparseIndex(table, "first", true);
            active = secondary_index_->hasSparseIndex(table, "first");
            break;
        }
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("Entity-Scan"), std::string::npos);
        EXPECT_FALSE(active);
    }
}

TEST_F(TransactionManagerTest, OlderSnapshotCannotWriteAcrossUniqueIndexDdl) {
    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    BaseEntity entity("stale-writer");
    entity.setField("email", std::string("stale@example.test"));
    const auto put_status = txn->putEntity("users", entity);

    EXPECT_FALSE(put_status.ok);
    EXPECT_NE(put_status.message.find("DDL fence"), std::string::npos);
    tx_manager_->rollbackTransaction(txn_id);
    EXPECT_FALSE(read("rel:users:stale-writer").has_value());
}

// ===== Graph Transaction Tests =====

TEST_F(TransactionManagerTest, GraphOperationsStageAtomicallyWithEntityState) {
    const auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("preserved");
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    BaseEntity edge("new");
    edge.setField("id", std::string("new"));
    edge.setField("_from", std::string("user1"));
    edge.setField("_to", std::string("user2"));
    ASSERT_TRUE(txn->addEdge(edge).ok);
    ASSERT_TRUE(txn->deleteEdge("absent").ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);

    EXPECT_TRUE(read("edge:new").has_value());
    EXPECT_TRUE(read("graph:out:user1:new").has_value());
    EXPECT_TRUE(read("graph:in:user2:new").has_value());
    EXPECT_TRUE(read("rel:users:preserved").has_value());
}

// ===== Isolation Level Tests =====

TEST_F(TransactionManagerTest, IsolationLevelReadCommitted) {
    auto txn_id = tx_manager_->beginTransaction(IsolationLevel::ReadCommitted);
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    EXPECT_EQ(txn->getIsolationLevel(), IsolationLevel::ReadCommitted);
}

TEST_F(TransactionManagerTest, IsolationLevelSnapshot) {
    auto txn_id = tx_manager_->beginTransaction(IsolationLevel::Snapshot);
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    EXPECT_EQ(txn->getIsolationLevel(), IsolationLevel::Snapshot);
}

// ===== Concurrent Transaction Tests =====

TEST_F(TransactionManagerTest, ConcurrentTransactionsNonConflicting) {
    // Create index
    secondary_index_->createIndex("users", "department");
    
    // Start two transactions concurrently
    auto txn_id1 = tx_manager_->beginTransaction();
    auto txn_id2 = tx_manager_->beginTransaction();
    
    auto txn1 = tx_manager_->getTransaction(txn_id1);
    auto txn2 = tx_manager_->getTransaction(txn_id2);
    
    ASSERT_NE(txn1, nullptr);
    ASSERT_NE(txn2, nullptr);
    
    // Transaction 1: Add user in Engineering
    BaseEntity entity1("user1");
    entity1.setField("name", std::string("Alice"));
    entity1.setField("department", std::string("Engineering"));
    EXPECT_TRUE(txn1->putEntity("users", entity1).ok);

    const auto commit1 = tx_manager_->commitTransaction(txn_id1);
    EXPECT_TRUE(commit1.ok) << commit1.message;

    // Transaction 2: Add user in Sales
    BaseEntity entity2("user2");
    entity2.setField("name", std::string("Bob"));
    entity2.setField("department", std::string("Sales"));
    const auto put_status = txn2->putEntity("users", entity2);
    EXPECT_TRUE(put_status.ok) << put_status.message;
    
    const auto commit2 = tx_manager_->commitTransaction(txn_id2);
    EXPECT_TRUE(commit2.ok) << commit2.message;
    
    // Verify both exist
    auto [status1, eng_keys] = secondary_index_->scanKeysEqual("users", "department", "Engineering");
    EXPECT_TRUE(status1.ok);
    EXPECT_EQ(eng_keys.size(), 1);
    
    auto [status2, sales_keys] = secondary_index_->scanKeysEqual("users", "department", "Sales");
    EXPECT_TRUE(status2.ok);
    EXPECT_EQ(sales_keys.size(), 1);
}

TEST_F(TransactionManagerTest, TransactionDurationTracking) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Sleep for a short duration
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    
    auto duration = txn->getDurationMs();
    EXPECT_GE(duration, 50);
    EXPECT_LT(duration, 200);  // Should be less than 200ms
    
    tx_manager_->commitTransaction(txn_id);
}

// ===== Statistics Tests =====

TEST_F(TransactionManagerTest, StatisticsTracking) {
    // Begin 5 transactions
    auto txn_id1 = tx_manager_->beginTransaction();
    auto txn_id2 = tx_manager_->beginTransaction();
    auto txn_id3 = tx_manager_->beginTransaction();
    auto txn_id4 = tx_manager_->beginTransaction();
    auto txn_id5 = tx_manager_->beginTransaction();
    
    // Commit 3, rollback 2
    tx_manager_->commitTransaction(txn_id1);
    tx_manager_->commitTransaction(txn_id2);
    tx_manager_->rollbackTransaction(txn_id3);
    tx_manager_->commitTransaction(txn_id4);
    tx_manager_->rollbackTransaction(txn_id5);
    
    auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_begun, 5);
    EXPECT_EQ(stats.total_committed, 3);
    EXPECT_EQ(stats.total_aborted, 2);
    EXPECT_EQ(stats.active_count, 0);
}

TEST_F(TransactionManagerTest, MaxDurationTracking) {
    // Transaction 1: Short duration
    auto txn_id1 = tx_manager_->beginTransaction();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    tx_manager_->commitTransaction(txn_id1);
    
    // Transaction 2: Longer duration
    auto txn_id2 = tx_manager_->beginTransaction();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    tx_manager_->commitTransaction(txn_id2);
    
    auto stats = tx_manager_->getStats();
    EXPECT_GE(stats.max_duration_ms, 100);
    EXPECT_GE(stats.avg_duration_ms, 50);  // Average should be at least 50ms
}

// ===== Error Handling Tests =====

TEST_F(TransactionManagerTest, CommitNonExistentTransaction) {
    auto status = tx_manager_->commitTransaction(99999);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("not found"), std::string::npos);
    EXPECT_EQ(status.finalization_outcome,
              TransactionManager::FinalizationOutcome::NotAttempted);
}

TEST_F(TransactionManagerTest, DoubleCommit) {
    auto txn_id = tx_manager_->beginTransaction();
    
    // First commit
    auto status1 = tx_manager_->commitTransaction(txn_id);
    EXPECT_TRUE(status1.ok);
    
    // Second commit should fail
    auto status2 = tx_manager_->commitTransaction(txn_id);
    EXPECT_FALSE(status2.ok);
    EXPECT_EQ(status2.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
    EXPECT_NE(status2.message.find("already completed"), std::string::npos);
}

TEST_F(TransactionManagerTest, RollbackAfterCommit) {
    auto txn_id = tx_manager_->beginTransaction();
    
    // Commit
    auto status = tx_manager_->commitTransaction(txn_id);
    EXPECT_TRUE(status.ok);
    
    // Rollback should do nothing (transaction already completed)
    tx_manager_->rollbackTransaction(txn_id);
    
    // Stats should show commit, not rollback
    auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_committed, 1);
    EXPECT_EQ(stats.total_aborted, 0);
}

TEST_F(TransactionManagerTest, ConcurrentCommitAndRollbackHaveOneWinner) {
    for (int iteration = 0; iteration < 20; ++iteration) {
        SCOPED_TRACE(iteration);
        const auto id = tx_manager_->beginTransaction();
        auto txn = tx_manager_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        BaseEntity entity("terminal-" + std::to_string(iteration));
        entity.setField("value", std::string("single-decision"));
        ASSERT_TRUE(txn->putEntity("users", entity).ok);

        std::atomic<bool> start{false};
        TransactionManager::Status commit;
        TransactionManager::RollbackOutcome rollback =
            TransactionManager::RollbackOutcome::NotFound;
        std::thread commit_thread([&] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            commit = tx_manager_->commitTransaction(id);
        });
        std::thread rollback_thread([&] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            rollback = tx_manager_->rollbackTransactionOutcome(id);
        });
        start.store(true, std::memory_order_release);
        commit_thread.join();
        rollback_thread.join();

        EXPECT_EQ(
            static_cast<int>(commit.ok) +
                static_cast<int>(
                    rollback == TransactionManager::RollbackOutcome::RolledBack),
            1);
        if (rollback ==
            TransactionManager::RollbackOutcome::RolledBack) {
            EXPECT_FALSE(commit.ok);
            EXPECT_EQ(commit.finalization_outcome,
                      TransactionManager::FinalizationOutcome::LostDecision);
        } else {
            EXPECT_TRUE(commit.ok);
            EXPECT_NE(rollback,
                      TransactionManager::RollbackOutcome::RolledBack);
        }
        EXPECT_EQ(
            read("rel:users:terminal-" + std::to_string(iteration))
                .has_value(),
            commit.ok);
        EXPECT_EQ(
            tx_manager_->rollbackTransactionOutcome(id),
            TransactionManager::RollbackOutcome::AlreadyCompleted);
    }

    const auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_committed + stats.total_aborted, 20u);
    EXPECT_EQ(stats.active_count, 0u);
}

TEST_F(TransactionManagerTest, TimeoutCommitPublishesConfirmedAbortOnlyOnce) {
    tx_manager_->enableCrashRecovery(
        (std::filesystem::path(test_db_path_) / "recovery.log").string(),
        false);
    const auto id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("timed-out-commit");
    entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    txn->setTimeout(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    const auto status = tx_manager_->commitTransaction(id);
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(status.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(read("rel:users:timed-out-commit").has_value());

    const auto stats = tx_manager_->getStats();
    EXPECT_EQ(stats.total_committed, 0u);
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    const auto metrics =
        tx_manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(metrics.total_aborts_logged, 1u);

    EXPECT_EQ(tx_manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);
    EXPECT_FALSE(tx_manager_->rollbackTransaction(id));
    const auto repeated_stats = tx_manager_->getStats();
    EXPECT_EQ(repeated_stats.total_aborted, 1u);
    EXPECT_EQ(tx_manager_->getCrashRecoveryManager()->getMetrics()
                  .total_aborts_logged,
              1u);
}

// ===== Cleanup Tests =====

TEST_F(TransactionManagerTest, CleanupOldTransactions) {
    // Create and commit a transaction
    auto txn_id = tx_manager_->beginTransaction();
    tx_manager_->commitTransaction(txn_id);
    
    // Cleanup with 0 seconds max age (should remove all completed)
    tx_manager_->cleanupOldTransactions(std::chrono::seconds(0));
    
    // Transaction should no longer be retrievable
    auto txn = tx_manager_->getTransaction(txn_id);
    EXPECT_EQ(txn, nullptr);
}

TEST_F(TransactionManagerTest, AutoRollbackOnDestruction) {
    secondary_index_->createIndex("users", "status");
    
    {
        auto txn = tx_manager_->begin();  // Legacy API
        
        BaseEntity entity("user1");
        entity.setField("status", std::string("pending"));
        
        txn.putEntity("users", entity);
        
        // Transaction destroyed without commit -> auto-rollback
    }
    
    // Verify entity does NOT exist
    auto [status, keys] = secondary_index_->scanKeysEqual("users", "status", "pending");
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(keys.size(), 0);
}

// ===== Vector Index Transaction Tests =====

TEST_F(TransactionManagerTest, VectorAddTransaction) {
    ASSERT_TRUE(vector_index_->init("documents", 3, VectorIndexManager::Metric::COSINE).ok);
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("doc1");
    entity.setField("embedding", std::vector<float>{0.1f, 0.2f, 0.3f});
    EXPECT_FALSE(txn->addVector(entity).ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    EXPECT_FALSE(read(KeySchema::makeVectorKey("documents", "doc1")));
    EXPECT_FALSE(vector_index_->getVectorByPk("doc1"));
}

TEST_F(TransactionManagerTest, VectorRollbackTransaction) {
    ASSERT_TRUE(vector_index_->init("documents", 3, VectorIndexManager::Metric::COSINE).ok);
    
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Create entity with embedding
    BaseEntity entity("doc2");
    entity.setField("title", std::string("Rollback Test"));
    std::vector<float> embedding = {0.4f, 0.5f, 0.6f};
    entity.setField("embedding", embedding);
    
    EXPECT_FALSE(txn->addVector(entity, "embedding").ok);
    
    // Rollback
    tx_manager_->rollbackTransaction(txn_id);
    
    const auto key = KeySchema::makeVectorKey("documents", "doc2");
    auto value = read(key);
    EXPECT_FALSE(value.has_value());
    EXPECT_FALSE(vector_index_->getVectorByPk("doc2"));
}

TEST_F(TransactionManagerTest, VectorUpdateTransaction) {
    // Initialize vector index
    ASSERT_TRUE(vector_index_->init("documents", 3, VectorIndexManager::Metric::COSINE).ok);
    
    // First add a vector (outside transaction for setup)
    BaseEntity entity1("doc3");
    entity1.setField("title", std::string("Original"));
    std::vector<float> embedding1 = {0.1f, 0.1f, 0.1f};
    entity1.setField("embedding", embedding1);
    ASSERT_TRUE(vector_index_->addEntity(entity1, "embedding").ok);
    const auto key = KeySchema::makeVectorKey("documents", "doc3");
    const auto original = read(key);
    ASSERT_TRUE(original);
    const auto original_vector = vector_index_->getVectorByPk("doc3");
    ASSERT_TRUE(original_vector);
    
    // Update via transaction
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    BaseEntity entity2("doc3");
    entity2.setField("title", std::string("Updated"));
    std::vector<float> embedding2 = {0.9f, 0.9f, 0.9f};
    entity2.setField("embedding", embedding2);
    
    EXPECT_FALSE(txn->updateVector(entity2, "embedding").ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    EXPECT_EQ(read(key), original);
    EXPECT_EQ(vector_index_->getVectorByPk("doc3"), original_vector);
}

TEST_F(TransactionManagerTest, VectorRemoveTransaction) {
    // Initialize vector index
    ASSERT_TRUE(vector_index_->init("documents", 3, VectorIndexManager::Metric::COSINE).ok);
    
    // Add a vector (outside transaction for setup)
    BaseEntity entity("doc4");
    entity.setField("title", std::string("To Delete"));
    std::vector<float> embedding = {0.7f, 0.8f, 0.9f};
    entity.setField("embedding", embedding);
    ASSERT_TRUE(vector_index_->addEntity(entity, "embedding").ok);
    const auto key = KeySchema::makeVectorKey("documents", "doc4");
    const auto original = read(key);
    ASSERT_TRUE(original);
    const auto original_vector = vector_index_->getVectorByPk("doc4");
    ASSERT_TRUE(original_vector);
    
    // Remove via transaction
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    EXPECT_FALSE(txn->removeVector("doc4").ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    EXPECT_EQ(read(key), original);
    EXPECT_EQ(vector_index_->getVectorByPk("doc4"), original_vector);
}

// ===== Transaction Explain Tests =====

TEST_F(TransactionManagerTest, ExplainActiveTransactionWriteSet) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity1("user10");
    entity1.setField("name", std::string("Diana"));
    txn->putEntity("users", entity1);

    BaseEntity entity2("user11");
    entity2.setField("name", std::string("Eve"));
    txn->eraseEntity("users", "user11");

    auto result = tx_manager_->explainTransaction(txn_id);
    ASSERT_TRUE(result.has_value());

    EXPECT_EQ(result->txn_id, txn_id);
    EXPECT_EQ(result->isolation_level, "READ_COMMITTED");
    EXPECT_FALSE(result->is_finished);
    EXPECT_GE(result->duration_ms, 0u);

    // Write set must contain both operations
    ASSERT_EQ(result->write_set.size(), 2u);
    bool found_put    = false;
    bool found_delete = false;
    for (const auto& e : result->write_set) {
        if (e.key == "rel:users:user10" && e.operation == "put") {
          found_put    = true;
        }
        if (e.key == "rel:users:user11" && e.operation == "delete") {
          found_delete = true;
        }
    }
    EXPECT_TRUE(found_put);
    EXPECT_TRUE(found_delete);

    tx_manager_->rollbackTransaction(txn_id);
}

TEST_F(TransactionManagerTest, ExplainIsolationLevelReported) {
    auto txn_id = tx_manager_->beginTransaction(IsolationLevel::Snapshot);
    auto result = tx_manager_->explainTransaction(txn_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->isolation_level, "REPEATABLE_READ");
    tx_manager_->rollbackTransaction(txn_id);
}

TEST_F(TransactionManagerTest, ExplainFinishedTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    BaseEntity entity("user20");
    entity.setField("name", std::string("Frank"));
    txn->putEntity("users", entity);

    tx_manager_->commitTransaction(txn_id);

    // explain() should still work on a completed transaction
    auto result = tx_manager_->explainTransaction(txn_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->is_finished);
    ASSERT_EQ(result->write_set.size(), 1u);
    EXPECT_EQ(result->write_set[0].key, "rel:users:user20");
    EXPECT_EQ(result->write_set[0].operation, "put");
}

TEST_F(TransactionManagerTest, ExplainNotFoundReturnsNullopt) {
    auto result = tx_manager_->explainTransaction(99999);
    EXPECT_FALSE(result.has_value());
}

TEST_F(TransactionManagerTest, ExplainEmptyWriteSet) {
    auto txn_id = tx_manager_->beginTransaction();
    auto result = tx_manager_->explainTransaction(txn_id);
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->write_set.empty());
    tx_manager_->rollbackTransaction(txn_id);
}
