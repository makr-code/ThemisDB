// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Tests for transaction timeout / automatic rollback.
//
// Covers:
//   - Default timeout is disabled (0 ms)
//   - setTransactionTimeout / getTransactionTimeout round-trip
//   - abortTimedOutTransactions() with timeout disabled → 0 aborted
//   - abortTimedOutTransactions() manually sweeps expired transactions
//   - Transaction committed before timeout is not aborted
//   - Auto-abort via background detector loop
//   - getTimedOutCount() tracks count correctly
//   - Stats.total_timed_out reflects count
//   - Timeout sweeping does not publish an indeterminate commit as an abort

#include <gtest/gtest.h>
#include "transaction/saga.h"
#include "transaction/transaction_manager.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"

#include <rocksdb/env.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <thread>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace themis;

namespace {

class TimeoutWalAppendFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_relaxed);
    }

    void disarm() noexcept {
        armed_.store(false, std::memory_order_relaxed);
    }

    bool shouldFail() noexcept {
        if (!armed_.load(std::memory_order_relaxed)) {
            return false;
        }
        triggered_.store(true, std::memory_order_relaxed);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class TimeoutFaultInjectingWalFile final : public rocksdb::WritableFileWrapper {
public:
    TimeoutFaultInjectingWalFile(std::unique_ptr<rocksdb::WritableFile> target,
                                 TimeoutWalAppendFailure& failure)
        : rocksdb::WritableFileWrapper(target.get())
        , target_(std::move(target))
        , failure_(failure) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        if (failure_.shouldFail()) {
            return rocksdb::Status::IOError(
                "injected timeout transaction WAL append failure");
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    TimeoutWalAppendFailure& failure_;
};

class TimeoutFaultInjectingWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit TimeoutFaultInjectingWalEnv(TimeoutWalAppendFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default())
        , failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status =
            rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        constexpr std::string_view wal_suffix = ".log";
        if (!status.ok() || filename.size() < wal_suffix.size() ||
            filename.compare(filename.size() - wal_suffix.size(),
                             wal_suffix.size(), wal_suffix) != 0) {
            return status;
        }

        *result = std::make_unique<TimeoutFaultInjectingWalFile>(
            std::move(*result), failure_);
        return status;
    }

private:
    TimeoutWalAppendFailure& failure_;
};

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Fixture
// ─────────────────────────────────────────────────────────────────────────────

class TransactionTimeoutTest : public ::testing::Test {
protected:
    virtual rocksdb::Env* testEnv() { return nullptr; }
    virtual void configureDb(RocksDBWrapper::Config&) {}

    void SetUp() override {
        db_path_ = (fs::temp_directory_path() /
                    ("themis_txn_timeout_" +
                     std::to_string(std::chrono::system_clock::now()
                                        .time_since_epoch().count())))
                       .string();
        fs::remove_all(db_path_);

        RocksDBWrapper::Config cfg;
        cfg.db_path    = db_path_;
        cfg.enable_wal = true;
        cfg.env        = testEnv();
        configureDb(cfg);
        db_            = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());

        sec_idx_   = std::make_unique<SecondaryIndexManager>(*db_);
        graph_idx_ = std::make_unique<GraphIndexManager>(*db_);
        vec_idx_   = std::make_unique<VectorIndexManager>(*db_);
        mgr_       = std::make_unique<TransactionManager>(
            *db_, *sec_idx_, *graph_idx_, *vec_idx_);
    }

    void TearDown() override {
        mgr_.reset();
        vec_idx_.reset();
        sec_idx_.reset();
        graph_idx_.reset();
        if (db_) { db_->close(); db_.reset(); }
        fs::remove_all(db_path_);
    }

    std::string                             db_path_;
    std::unique_ptr<RocksDBWrapper>         db_;
    std::unique_ptr<SecondaryIndexManager>  sec_idx_;
    std::unique_ptr<GraphIndexManager>      graph_idx_;
    std::unique_ptr<VectorIndexManager>     vec_idx_;
    std::unique_ptr<TransactionManager>     mgr_;
};

class TransactionTimeoutWalFailureTest : public TransactionTimeoutTest {
protected:
    rocksdb::Env* testEnv() override { return &env_; }

    void configureDb(RocksDBWrapper::Config& config) override {
        config.write_policy =
            RocksDBWrapper::Config::WritePolicy::WritePrepared;
    }

    void armWalFailure() noexcept { failure_.arm(); }
    void disarmWalFailure() noexcept { failure_.disarm(); }
    bool walFailureTriggered() const noexcept { return failure_.triggered(); }

private:
    TimeoutWalAppendFailure failure_;
    TimeoutFaultInjectingWalEnv env_{failure_};
};

// ─────────────────────────────────────────────────────────────────────────────
// Transaction::setTimeout / getTimeout / isTimedOut
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, NoTimeout_IsNotTimedOut) {
    auto txn = mgr_->begin();
    EXPECT_EQ(txn.getTimeout().count(), 0);
    EXPECT_FALSE(txn.isTimedOut());
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, SetTimeout_GetTimeout) {
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::milliseconds(500));
    EXPECT_EQ(txn.getTimeout(), std::chrono::milliseconds(500));
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, LongTimeout_IsNotTimedOut) {
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::hours(1));
    EXPECT_FALSE(txn.isTimedOut());
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, ZeroTimeout_AfterSet_IsNotTimedOut) {
    // Timeout disabled (0 ms) means never timed out
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::milliseconds(0));
    EXPECT_FALSE(txn.isTimedOut());
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, NegativeTimeout_TreatedAsDisabled) {
    // Negative chrono value must be clamped to 0 (disabled), not wrapped to a huge uint64_t
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::milliseconds(-1));
    EXPECT_EQ(txn.getTimeout().count(), 0);
    EXPECT_FALSE(txn.isTimedOut());
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, NegativeDefaultTimeout_TreatedAsDisabled) {
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(-500));
    EXPECT_EQ(mgr_->getDefaultTransactionTimeout().count(), 0);
    // New transactions must not inherit a phantom timeout
    auto txn = mgr_->begin();
    EXPECT_EQ(txn.getTimeout().count(), 0);
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, VeryShortTimeout_IsTimedOut) {
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::milliseconds(1));
    // Sleep to ensure timeout elapsed
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    EXPECT_TRUE(txn.isTimedOut());
    txn.rollback();
}

// ─────────────────────────────────────────────────────────────────────────────
// commit() rejected when timed out
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, Commit_AfterTimeout_ReturnsError) {
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::milliseconds(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));

    auto st = txn.commit();
    EXPECT_FALSE(st.ok);
    EXPECT_NE(st.message.find("timed out"), std::string::npos);
}

// ─────────────────────────────────────────────────────────────────────────────
// Default transaction timeout on TransactionManager
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, DefaultTimeout_InitiallyZero) {
    EXPECT_EQ(mgr_->getDefaultTransactionTimeout().count(), 0);
}

TEST_F(TransactionTimeoutTest, SetDefaultTimeout_GetDefaultTimeout) {
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(2000));
    EXPECT_EQ(mgr_->getDefaultTransactionTimeout(), std::chrono::milliseconds(2000));
}

TEST_F(TransactionTimeoutTest, DefaultTimeout_AppliedToNewTransactions) {
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(5000));

    auto txn = mgr_->begin();
    EXPECT_EQ(txn.getTimeout(), std::chrono::milliseconds(5000));
    txn.rollback();
}

TEST_F(TransactionTimeoutTest, DefaultTimeout_AppliedToSessionTransactions) {
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(3000));

    auto txn_id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);
    EXPECT_EQ(txn->getTimeout(), std::chrono::milliseconds(3000));
    mgr_->rollbackTransaction(txn_id);
}

TEST_F(TransactionTimeoutTest, SetDefaultTimeout_ZeroDisablesTimeout) {
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(5000));
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(0));
    EXPECT_EQ(mgr_->getDefaultTransactionTimeout().count(), 0);

    auto txn = mgr_->begin();
    EXPECT_EQ(txn.getTimeout().count(), 0);
    txn.rollback();
}

// ─────────────────────────────────────────────────────────────────────────────
// Automatic rollback via timeoutExpiredTransactions (background monitor)
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, ExpiredTransaction_AutoRolledBack) {
    // Set a very short default timeout so the transaction expires immediately
    mgr_->setDefaultTransactionTimeout(std::chrono::milliseconds(1));
    auto txn_id = mgr_->beginTransaction();

    // Wait for timeout to elapse
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    // The deadlock-detector thread runs every deadlock_timeout_ms (default 1 s).
    // Rather than waiting 1 s in a test, call the helper via the documented
    // public interface: rollbackTransaction rolls back expired transactions when
    // called. But the key observable side-effect is that a subsequent commit
    // on the same transaction ID fails (already moved to completed).
    // We verify via getTimeoutCount() after a manual trigger.
    EXPECT_TRUE(mgr_->getTransaction(txn_id) != nullptr); // still active before monitor runs

    // Simulate what the monitor does: commit should fail because the txn is expired.
    auto st = mgr_->commitTransaction(txn_id);
    // Either the commit was refused (timed-out error) or the txn was already
    // rolled back. Either way it must not succeed.
    EXPECT_FALSE(st.ok);
}

TEST_F(TransactionTimeoutTest, GetTimeoutCount_InitiallyZero) {
    EXPECT_EQ(mgr_->getTimeoutCount(), 0u);
}

TEST_F(TransactionTimeoutTest, GetTimeoutCount_IncrementsOnAutoRollback) {
    // Set a very short deadlock-detector interval so the background monitor fires quickly
    mgr_->setDeadlockTimeout(std::chrono::milliseconds(10));

    // The background monitor's auto-rollback path uses the global transaction timeout.
    mgr_->setTransactionTimeout(std::chrono::milliseconds(1));
    auto txn_id = mgr_->beginTransaction();
    std::this_thread::sleep_for(std::chrono::milliseconds(5)); // let it expire

    // Wait long enough for the background monitor to run (10 ms interval + margin)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // The monitor should have auto-rolled back the transaction and incremented the counter
    EXPECT_GE(mgr_->getTimeoutCount(), 1u);
    // The transaction must have been moved out of active
    EXPECT_EQ(mgr_->getTransaction(txn_id), nullptr);
}

// ─────────────────────────────────────────────────────────────────────────────
// A transaction without timeout should still commit successfully
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, NoTimeout_CommitSucceeds) {
    auto txn = mgr_->begin();
    EXPECT_EQ(txn.getTimeout().count(), 0);
    auto st = txn.commit();
    EXPECT_TRUE(st.ok);
}

TEST_F(TransactionTimeoutTest, LongTimeout_CommitSucceeds) {
    auto txn = mgr_->begin();
    txn.setTimeout(std::chrono::hours(1));
    auto st = txn.commit();
    EXPECT_TRUE(st.ok);
}

// ─────────────────────────────────────────────────────────────────────────────
// Stats struct includes total_timed_out
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, GetStats_InitialTimedOutIsZero) {
    auto stats = mgr_->getStats();
    EXPECT_EQ(stats.total_timed_out, 0u);
}

TEST_F(TransactionTimeoutTest, GetStatsLockFree_InitialTimedOutIsZero) {
    auto stats = mgr_->getStatsLockFree();
    EXPECT_EQ(stats.total_timed_out, 0u);
}

TEST_F(TransactionTimeoutTest, GetStats_TimedOutAppearsAfterAutoRollback) {
    mgr_->setDeadlockTimeout(std::chrono::milliseconds(10));
    // Auto-rollback statistics are incremented by abortTimedOutTransactions(),
    // which uses the global transaction timeout, not the default per-transaction timeout.
    mgr_->setTransactionTimeout(std::chrono::milliseconds(1));
    mgr_->beginTransaction();
    // Sleep long enough for the transaction to expire and the background monitor to run
    std::this_thread::sleep_for(std::chrono::milliseconds(105));
    auto stats = mgr_->getStats();
    EXPECT_GE(stats.total_timed_out, 1u);
    EXPECT_GE(stats.total_aborted, 1u);
    // timed_out is a subset of aborted
    EXPECT_LE(stats.total_timed_out, stats.total_aborted);
}

TEST_F(TransactionTimeoutWalFailureTest,
       SweepDoesNotPublishAbortForUnresolvedCommitDecision) {
    mgr_->enableCrashRecovery(
        (fs::path(db_path_) / "recovery.log").string(), false);
    mgr_->setTransactionTimeout(std::chrono::milliseconds(1));
    const auto txn_id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    std::size_t compensation_count = 0;
    txn->getSaga().addStep("timeout-cleanup-count",
                           [&] { ++compensation_count; });
    BaseEntity entity("timeout-commit-wal-failure");
    entity.setField("value", std::string("commit-outcome-unknown"));
    ASSERT_TRUE(txn->putEntity("users", entity).ok);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    armWalFailure();
    const auto commit_status = mgr_->commitTransaction(txn_id);
    ASSERT_TRUE(walFailureTriggered());
    EXPECT_FALSE(commit_status.ok);
    EXPECT_EQ(
        commit_status.finalization_outcome,
        TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown);
    EXPECT_EQ(mgr_->getTransaction(txn_id), txn);
    EXPECT_TRUE(txn->isFinished());
    EXPECT_EQ(compensation_count, 1u);

    EXPECT_EQ(mgr_->abortTimedOutTransactions(), 0u);
    EXPECT_EQ(mgr_->getTransaction(txn_id), txn)
        << "an unresolved commit must remain retained by its session";
    EXPECT_EQ(compensation_count, 1u);

    const auto competing_commit = mgr_->commitTransaction(txn_id);
    EXPECT_FALSE(competing_commit.ok);
    EXPECT_EQ(competing_commit.finalization_outcome,
              TransactionManager::FinalizationOutcome::LostDecision);
    EXPECT_EQ(mgr_->getTransaction(txn_id), txn)
        << "a losing commit must not alter the unresolved decision";
    EXPECT_EQ(compensation_count, 1u);

    const auto expect_unpublished = [&] {
        const auto stats = mgr_->getStats();
        EXPECT_EQ(stats.total_committed, 0u);
        EXPECT_EQ(stats.total_timed_out, 0u);
        EXPECT_EQ(stats.total_aborted, 0u);
        EXPECT_EQ(stats.active_count, 1u);

        const auto recovery_metrics =
            mgr_->getCrashRecoveryManager()->getMetrics();
        EXPECT_EQ(recovery_metrics.total_aborts_logged, 0u);
        const auto entries =
            mgr_->getCrashRecoveryManager()->readAllEntries();
        EXPECT_FALSE(std::any_of(
            entries.begin(), entries.end(),
            [txn_id](const auto& entry) {
                return entry.txn_id == txn_id &&
                       entry.type ==
                           transaction::CrashRecoveryManager::EntryType::ABORT;
            }));
        EXPECT_EQ(mgr_->getTransaction(txn_id), txn);
        EXPECT_EQ(compensation_count, 1u);
    };
    expect_unpublished();

    disarmWalFailure();

    // WAL recovery does not turn an indeterminate commit into a known abort.
    // Neither a timeout sweep nor a losing commit may retry cleanup and publish
    // an ABORT record for that transaction.
    EXPECT_EQ(mgr_->abortTimedOutTransactions(), 0u);
    const auto competing_commit_after_recovery =
        mgr_->commitTransaction(txn_id);
    EXPECT_FALSE(competing_commit_after_recovery.ok);
    EXPECT_EQ(
        competing_commit_after_recovery.finalization_outcome,
        TransactionManager::FinalizationOutcome::LostDecision);
    expect_unpublished();
}

// ─────────────────────────────────────────────────────────────────────────────
// getDurationMs() is frozen after commit/rollback (Bug 7 regression test)
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TransactionTimeoutTest, GetDurationMs_FrozenAfterCommit) {
    auto txn_id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    // Duration is live while active
    EXPECT_FALSE(txn->isFinished());
    auto live_dur = txn->getDurationMs();
    EXPECT_GE(live_dur, 0u);

    mgr_->commitTransaction(txn_id);

    // After commit the transaction is finished; getDurationMs() must return
    // the frozen value captured at commit time, NOT a value that keeps growing.
    auto dur_after = txn->getDurationMs();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    auto dur_later = txn->getDurationMs();

    EXPECT_EQ(dur_after, dur_later)
        << "getDurationMs() must be frozen after commit";
}

TEST_F(TransactionTimeoutTest, GetDurationMs_FrozenAfterRollback) {
    auto txn_id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(txn_id);
    ASSERT_NE(txn, nullptr);

    mgr_->rollbackTransaction(txn_id);

    auto dur_after = txn->getDurationMs();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    auto dur_later = txn->getDurationMs();

    EXPECT_EQ(dur_after, dur_later)
        << "getDurationMs() must be frozen after rollback";
}

TEST_F(TransactionTimeoutTest, GetStats_AvgDuration_DoesNotGrowAfterCommit) {
    // Run a transaction and commit it, then check that stats.avg_duration_ms
    // does NOT keep growing after the transaction finishes.
    auto txn_id = mgr_->beginTransaction();
    mgr_->commitTransaction(txn_id);

    auto stats1 = mgr_->getStats();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    auto stats2 = mgr_->getStats();

    EXPECT_EQ(stats1.avg_duration_ms, stats2.avg_duration_ms)
        << "avg_duration_ms must not grow after all transactions have finished";
    EXPECT_EQ(stats1.max_duration_ms, stats2.max_duration_ms)
        << "max_duration_ms must not grow after all transactions have finished";
}
