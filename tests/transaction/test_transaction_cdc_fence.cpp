#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <string_view>

namespace themis {
namespace {

class TransactionCDCFenceTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate =
                std::filesystem::temp_directory_path() /
                ("themis-transaction-cdc-fence-" +
                 std::to_string(
                     std::chrono::steady_clock::now()
                         .time_since_epoch()
                         .count()) +
                 "-" + std::to_string(random()) + "-" +
                 std::to_string(sequence.fetch_add(1)));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                root_ = candidate;
                break;
            }
            ASSERT_FALSE(error) << error.message();
        }
        ASSERT_FALSE(root_.empty());

        RocksDBWrapper::Config config;
        config.db_path = root_.string();
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_ = std::make_unique<GraphIndexManager>(*db_);
        vector_ = std::make_unique<VectorIndexManager>(*db_);
        manager_ = std::make_unique<TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
    }

    void TearDown() override {
        manager_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        if (!root_.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(root_, ignored);
        }
    }

    size_t cdcRecordCount() const {
        size_t count = 0;
        const auto result = db_->scanPrefix(
            "cdc_outbox:",
            [&count](std::string_view, std::string_view) {
                ++count;
                return true;
            });
        EXPECT_TRUE(result) << (result ? "" : result.error().message());
        return count;
    }

    bool valueExists(std::string_view key) const {
        const auto result = db_->get(key);
        return result && result.value().has_value();
    }

    std::filesystem::path root_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_;
    std::unique_ptr<GraphIndexManager> graph_;
    std::unique_ptr<VectorIndexManager> vector_;
    std::unique_ptr<TransactionManager> manager_;
};

TEST_F(TransactionCDCFenceTest, EntityCommitAtomicallyStagesOneCDCRecord) {
    const auto id = manager_->beginTransaction();
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    BaseEntity entity("atomic-entity");
    entity.setField("value", std::string("committed"));
    ASSERT_TRUE(transaction->putEntity("users", entity).ok);

    EXPECT_EQ(cdcRecordCount(), 0u);
    EXPECT_FALSE(valueExists("rel:users:atomic-entity"));
    ASSERT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_TRUE(valueExists("rel:users:atomic-entity"));
    EXPECT_EQ(cdcRecordCount(), 1u);
}

TEST_F(
    TransactionCDCFenceTest,
    GraphCommitStagesOneRecordAndAbsentDeleteIsANoOp) {
    const auto id = manager_->beginTransaction();
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    BaseEntity edge("atomic-edge");
    edge.setField("id", std::string("atomic-edge"));
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    ASSERT_TRUE(transaction->addEdge(edge).ok);
    ASSERT_TRUE(transaction->deleteEdge("absent-edge").ok);

    EXPECT_EQ(cdcRecordCount(), 0u);
    ASSERT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_TRUE(valueExists("edge:atomic-edge"));
    EXPECT_FALSE(valueExists("edge:absent-edge"));
    EXPECT_EQ(cdcRecordCount(), 1u);
}

TEST_F(TransactionCDCFenceTest, RollbackLeavesNoEntityOrGraphCDCRecord) {
    const auto id = manager_->beginTransaction();
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);
    BaseEntity entity("rolled-back-entity");
    ASSERT_TRUE(transaction->putEntity("users", entity).ok);
    BaseEntity edge("rolled-back-edge");
    edge.setField("id", std::string("rolled-back-edge"));
    edge.setField("_from", std::string("rollback-source"));
    edge.setField("_to", std::string("rollback-target"));
    ASSERT_TRUE(transaction->addEdge(edge).ok);

    EXPECT_TRUE(manager_->rollbackTransaction(id));
    EXPECT_EQ(cdcRecordCount(), 0u);
    EXPECT_FALSE(valueExists("rel:users:rolled-back-entity"));
    EXPECT_FALSE(valueExists("edge:rolled-back-edge"));
}

TEST_F(TransactionCDCFenceTest, DisabledCaptureRejectsMutationBeforeStaging) {
    manager_->setCDCOutboxEnabled(false);
    const auto id = manager_->beginTransaction();
    auto transaction = manager_->getTransaction(id);
    ASSERT_NE(transaction, nullptr);

    EXPECT_FALSE(
        transaction->putEntity("users", BaseEntity("unsupported-entity")).ok);
    BaseEntity edge("unsupported-edge");
    edge.setField("id", std::string("unsupported-edge"));
    edge.setField("_from", std::string("source"));
    edge.setField("_to", std::string("target"));
    EXPECT_FALSE(transaction->addEdge(edge).ok);
    EXPECT_FALSE(
        transaction->bulkPutEntities(
            "users", {BaseEntity("unsupported-bulk")}).ok);

    ASSERT_TRUE(manager_->commitTransaction(id).ok);
    EXPECT_FALSE(valueExists("rel:users:unsupported-entity"));
    EXPECT_FALSE(valueExists("edge:unsupported-edge"));
    EXPECT_EQ(cdcRecordCount(), 0u);
}

}  // namespace
}  // namespace themis
