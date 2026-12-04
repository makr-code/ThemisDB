#include <gtest/gtest.h>
#include "transaction/transaction_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include <atomic>
#include <filesystem>
#include <thread>
#include <chrono>

using namespace themis;

class TransactionManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Clean up any existing test database
    test_db_path_ = "./data/themis_transaction_manager_test";
        if (std::filesystem::exists(test_db_path_)) {
            std::filesystem::remove_all(test_db_path_);
        }
        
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
        db_->close();
        db_.reset();
        
        // Clean up test database
        if (std::filesystem::exists(test_db_path_)) {
            std::filesystem::remove_all(test_db_path_);
        }
    }
    
    std::string test_db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_index_;
    std::unique_ptr<GraphIndexManager> graph_index_;
    std::unique_ptr<VectorIndexManager> vector_index_;
    std::unique_ptr<TransactionManager> tx_manager_;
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
        EXPECT_FALSE(db_->get(new_key).has_value());
        const auto actual = db_->get(existing_key);
        ASSERT_TRUE(actual);
        EXPECT_EQ(*actual, original_bytes);
        EXPECT_TRUE(db_->get("entity:users:" + other_key).has_value());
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
    ASSERT_TRUE(json.has_value());
    EXPECT_NE(json->find("Alice"), std::string::npos);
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
    EXPECT_FALSE(json.has_value());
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

// ===== Graph Transaction Tests =====

TEST_F(TransactionManagerTest, GraphEdgeTransaction) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Create edge entity
    BaseEntity edge("edge1");
    edge.setField("id", std::string("edge1"));
    edge.setField("_from", std::string("user1"));
    edge.setField("_to", std::string("user2"));
    edge.setField("type", std::string("follows"));
    
    auto add_status = txn->addEdge(edge);
    EXPECT_TRUE(add_status.ok);
    
    // Commit
    auto commit_status = tx_manager_->commitTransaction(txn_id);
    EXPECT_TRUE(commit_status.ok);
    
    // Verify edge exists in graph index
    auto [status, neighbors] = graph_index_->outNeighbors("user1");
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(neighbors.size(), 1);
    EXPECT_EQ(neighbors[0], "user2");
}

TEST_F(TransactionManagerTest, GraphEdgeRollback) {
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    // Create edge
    BaseEntity edge("edge1");
    edge.setField("id", std::string("edge1"));
    edge.setField("_from", std::string("user1"));
    edge.setField("_to", std::string("user2"));
    
    EXPECT_TRUE(txn->addEdge(edge).ok);
    
    // Rollback
    tx_manager_->rollbackTransaction(txn_id);
    
    // Verify edge does NOT exist
    auto [status, neighbors] = graph_index_->outNeighbors("user1");
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(neighbors.size(), 0);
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
    
    // Transaction 2: Add user in Sales
    BaseEntity entity2("user2");
    entity2.setField("name", std::string("Bob"));
    entity2.setField("department", std::string("Sales"));
    EXPECT_TRUE(txn2->putEntity("users", entity2).ok);
    
    // Commit both
    EXPECT_TRUE(tx_manager_->commitTransaction(txn_id1).ok);
    EXPECT_TRUE(tx_manager_->commitTransaction(txn_id2).ok);
    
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
            db_->get("entity:users:terminal-" + std::to_string(iteration))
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
    tx_manager_->setDefaultTransactionTimeout(std::chrono::milliseconds(1));
    const auto id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("timed-out-commit");
    entity.setField("value", std::string("must-not-persist"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    const auto status = tx_manager_->commitTransaction(id);
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(status.finalization_outcome,
              TransactionManager::FinalizationOutcome::RolledBack);
    EXPECT_FALSE(db_->get("entity:users:timed-out-commit").has_value());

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
    EXPECT_FALSE(db_->get(KeySchema::makeVectorKey("documents", "doc1")));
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
    auto value = db_->get(key);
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
    const auto original = db_->get(key);
    ASSERT_TRUE(original);
    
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
    EXPECT_EQ(db_->get(key), original);
    EXPECT_EQ(vector_index_->getVectorByPk("doc3"), embedding1);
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
    const auto original = db_->get(key);
    ASSERT_TRUE(original);
    
    // Remove via transaction
    auto txn_id = tx_manager_->beginTransaction();
    auto txn = tx_manager_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    
    EXPECT_FALSE(txn->removeVector("doc4").ok);
    ASSERT_TRUE(tx_manager_->commitTransaction(txn_id).ok);
    EXPECT_EQ(db_->get(key), original);
    EXPECT_EQ(vector_index_->getVectorByPk("doc4"), embedding);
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
        if (e.key == "entity:users:user10" && e.operation == "put") {
          found_put    = true;
        }
        if (e.key == "entity:users:user11" && e.operation == "delete") {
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
    EXPECT_EQ(result->write_set[0].key, "entity:users:user20");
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
