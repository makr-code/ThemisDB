#include <gtest/gtest.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/transaction_api_handler.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/crash_recovery_manager.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <thread>

namespace themis {
namespace {

class TransactionFinalizationTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        std::random_device random;
        const auto nonce = static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        test_dir_ = std::filesystem::temp_directory_path() /
            ("themis-transaction-finalization-" +
             std::to_string(nonce) + "-" + std::to_string(random()) + "-" +
             std::to_string(sequence.fetch_add(1)));
        std::filesystem::create_directories(test_dir_);

        RocksDBWrapper::Config config;
        config.db_path = test_dir_.string();
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_ = std::make_unique<GraphIndexManager>(*db_);
        vector_ = std::make_unique<VectorIndexManager>(*db_);
        manager_ = std::make_shared<TransactionManager>(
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
        std::error_code ignored;
        std::filesystem::remove_all(test_dir_, ignored);
    }

    std::filesystem::path test_dir_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> secondary_;
    std::unique_ptr<GraphIndexManager> graph_;
    std::unique_ptr<VectorIndexManager> vector_;
    std::shared_ptr<TransactionManager> manager_;
};

TEST_F(TransactionFinalizationTest, ConcurrentCommitAndRollbackHaveOnePublisher) {
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    BaseEntity entity("single-owner");
    entity.setField("value", std::string("staged"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);

    std::atomic<bool> start{false};
    TransactionManager::Status commit_status;
    TransactionManager::RollbackOutcome rollback_outcome =
        TransactionManager::RollbackOutcome::NotFound;
    std::thread commit_thread([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        commit_status = manager_->commitTransaction(id);
    });
    std::thread rollback_thread([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        rollback_outcome = manager_->rollbackTransactionOutcome(id);
    });
    start.store(true, std::memory_order_release);
    commit_thread.join();
    rollback_thread.join();

    const auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_committed + stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    EXPECT_TRUE(commit_status.ok ||
                commit_status.finalization_outcome ==
                    TransactionManager::FinalizationOutcome::LostDecision ||
                rollback_outcome ==
                    TransactionManager::RollbackOutcome::RolledBack);

    const auto persisted = db_->get("entity:users:single-owner");
    EXPECT_EQ(persisted.has_value(), commit_status.ok);
    EXPECT_FALSE(manager_->rollbackTransaction(id));
}

TEST_F(TransactionFinalizationTest, DirectHandleFinalizationUsesManagerPublication) {
    manager_->enableCrashRecovery((test_dir_ / "recovery.log").string(), false);
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    ASSERT_EQ(txn->rollbackOutcome(),
              TransactionManager::RollbackOutcome::RolledBack);
    EXPECT_EQ(manager_->rollbackTransactionOutcome(id),
              TransactionManager::RollbackOutcome::AlreadyCompleted);

    auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
    const auto metrics = manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(metrics.total_aborts_logged, 1u);
    EXPECT_EQ(metrics.total_commits_logged, 0u);

    const auto committed_id = manager_->beginTransaction();
    auto committed = manager_->getTransaction(committed_id);
    ASSERT_NE(committed, nullptr);
    ASSERT_TRUE(committed->commit().ok);
    const auto final_stats = manager_->getStats();
    EXPECT_EQ(final_stats.total_committed, 1u);
    EXPECT_EQ(final_stats.total_aborted, 1u);
    const auto final_metrics =
        manager_->getCrashRecoveryManager()->getMetrics();
    EXPECT_EQ(final_metrics.total_commits_logged, 1u);
    EXPECT_EQ(final_metrics.total_aborts_logged, 1u);
}

TEST_F(TransactionFinalizationTest, TimeoutWinnerSerializesAgainstMutation) {
    manager_->setTransactionTimeout(std::chrono::milliseconds(1));
    const auto id = manager_->beginTransaction();
    auto txn = manager_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    BaseEntity entity("timeout-race");
    TransactionManager::Status put_status;
    size_t timed_out = 0;
    std::thread operation([&] { put_status = txn->putEntity("users", entity); });
    std::thread timeout([&] {
        timed_out = manager_->abortTimedOutTransactions();
    });
    operation.join();
    timeout.join();

    EXPECT_FALSE(db_->get("entity:users:timeout-race").has_value());
    EXPECT_EQ(timed_out, 1u);
    EXPECT_EQ(manager_->getTimeoutCount(), 1u);
    EXPECT_EQ(manager_->getStats().total_aborted, 1u);
    EXPECT_EQ(manager_->getTransaction(id), nullptr);
}

TEST_F(TransactionFinalizationTest, HttpRollbackReportsUnknownAndConfirmedOutcomes) {
    auto handler = std::make_shared<server::TransactionApiHandler>(
        db_, manager_, nullptr);

    boost::beast::http::request<boost::beast::http::string_body> request;
    request.version(11);
    request.target("/transaction/rollback");
    request.method(boost::beast::http::verb::post);
    request.body() = R"({"transaction_id":999999})";
    request.prepare_payload();
    auto unknown = handler->handleRollback(request);
    EXPECT_EQ(unknown.result(), boost::beast::http::status::not_found);
    EXPECT_NE(unknown.body().find("not_found"), std::string::npos);

    const auto id = manager_->beginTransaction();
    request.body() =
        R"({"transaction_id":)" + std::to_string(id) + R"(})";
    request.prepare_payload();
    auto rolled_back = handler->handleRollback(request);
    EXPECT_EQ(rolled_back.result(), boost::beast::http::status::ok);
    EXPECT_NE(rolled_back.body().find("rolled_back"), std::string::npos);
}

TEST_F(TransactionFinalizationTest, HttpAggregateErrorFinalizesThroughManager) {
    auto handler = std::make_shared<server::TransactionApiHandler>(
        db_, manager_, nullptr);
    boost::beast::http::request<boost::beast::http::string_body> request;
    request.version(11);
    request.target("/transaction");
    request.method(boost::beast::http::verb::post);
    request.body() =
        R"({"operations":[{"type":"unsupported","table":"users","key":"aggregate"}]})";
    request.prepare_payload();

    const auto response = handler->handleTransaction(request);
    EXPECT_EQ(response.result(), boost::beast::http::status::conflict);
    EXPECT_NE(response.body().find(R"("status": "rolled_back")"),
              std::string::npos);
    EXPECT_FALSE(db_->get("entity:users:aggregate").has_value());
    const auto stats = manager_->getStats();
    EXPECT_EQ(stats.total_aborted, 1u);
    EXPECT_EQ(stats.active_count, 0u);
}

} // namespace
} // namespace themis
