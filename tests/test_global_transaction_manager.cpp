// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Unit tests for GlobalTransactionManager (multi-region ACID guarantees)
// AI-assisted durability regression coverage (2026-11-03); human review pending.

#include <gtest/gtest.h>
#include "transaction/global_transaction_manager.h"
#include "sharding/truetime.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace themis::transaction;
using namespace themis::sharding;

// ─────────────────────────────────────────────────────────────────────────────
// Helpers: mock participant
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief In-process mock region participant for testing.
 */
class MockRegionParticipant : public IGlobalRegionParticipant {
public:
    enum class PreparePolicy { ALWAYS_COMMIT, ALWAYS_ABORT, THROW };

    explicit MockRegionParticipant(PreparePolicy policy = PreparePolicy::ALWAYS_COMMIT)
        : policy_(policy) {}

    bool prepare(const std::string& txn_id, const nlohmann::json& /*ops*/) override {
        if (policy_ == PreparePolicy::THROW) {
            throw std::runtime_error("mock prepare failure");
        }
        {
            std::lock_guard<std::mutex> lk(str_mutex_);
            last_prepare_txn_ = txn_id;
        }
        ++prepare_count_;
        return policy_ == PreparePolicy::ALWAYS_COMMIT;
    }

    void commit(const std::string& txn_id, int64_t commit_ts) override {
        {
            std::lock_guard<std::mutex> lk(str_mutex_);
            last_commit_txn_ = txn_id;
        }
        last_commit_ts_.store(commit_ts);
        ++commit_count_;
    }

    void abort(const std::string& txn_id) override {
        {
            std::lock_guard<std::mutex> lk(str_mutex_);
            last_abort_txn_ = txn_id;
        }
        ++abort_count_;
    }

    // Query helpers
    int     prepareCount()    const { return prepare_count_.load(); }
    int     commitCount()     const { return commit_count_.load(); }
    int     abortCount()      const { return abort_count_.load(); }
    int64_t lastCommitTs()    const { return last_commit_ts_.load(); }

    std::string lastPrepareTxn() const {
        std::lock_guard<std::mutex> lk(str_mutex_);
        return last_prepare_txn_;
    }
    std::string lastCommitTxn() const {
        std::lock_guard<std::mutex> lk(str_mutex_);
        return last_commit_txn_;
    }
    std::string lastAbortTxn() const {
        std::lock_guard<std::mutex> lk(str_mutex_);
        return last_abort_txn_;
    }

private:
    PreparePolicy          policy_;
    std::atomic<int>       prepare_count_{0};
    std::atomic<int>       commit_count_{0};
    std::atomic<int>       abort_count_{0};
    std::atomic<int64_t>   last_commit_ts_{0};

    mutable std::mutex str_mutex_;
    std::string        last_prepare_txn_;
    std::string        last_commit_txn_;
    std::string        last_abort_txn_;
};

class CommitFailingRegionParticipant : public IGlobalRegionParticipant {
public:
    bool prepare(const std::string&, const nlohmann::json&) override {
        return true;
    }

    void commit(const std::string&, int64_t) override {
        throw std::runtime_error("mock commit failure");
    }

    void abort(const std::string&) override {}
};

class BlockingCommitRegionParticipant : public IGlobalRegionParticipant {
public:
    bool prepare(const std::string&, const nlohmann::json&) override {
        return true;
    }

    void commit(const std::string&, int64_t) override {
        std::unique_lock<std::mutex> lock(mutex_);
        commit_started_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return release_commit_; });
    }

    void abort(const std::string&) override {}

    bool waitForCommitStart(std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return commit_started_; });
    }

    void releaseCommit() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_commit_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool commit_started_ = false;
    bool release_commit_ = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// Fixture
// ─────────────────────────────────────────────────────────────────────────────

class GlobalTransactionManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Minimal TrueTime with a tiny uncertainty so tests don't wait long
        TrueTime::Config tt_cfg;
        tt_cfg.base_uncertainty_us  = 1;   // 1 µs → negligible commit-wait
        tt_cfg.sync_interval_s      = 300; // don't spawn NTP threads in tests
        truetime_ = std::make_shared<TrueTime>(tt_cfg);

        GlobalTransactionManager::Config cfg;
        wal_directory_ = (std::filesystem::temp_directory_path() /
            ("themis_global_txn_test_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()))).string();
        cfg.wal_directory = wal_directory_;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, cfg);
    }

    void TearDown() override {
        gtm_.reset();
        truetime_.reset();
        std::error_code ec;
        std::filesystem::remove_all(wal_directory_, ec);
        EXPECT_FALSE(ec) << ec.message();
    }

    void useAsyncWAL() {
        gtm_.reset();
        GlobalTransactionManager::Config config;
        config.wal_directory = wal_directory_;
        config.sync_wal_writes = false;
        gtm_ = std::make_unique<GlobalTransactionManager>("async-coord", truetime_, config);
    }

    std::shared_ptr<TrueTime>              truetime_;
    std::unique_ptr<GlobalTransactionManager> gtm_;
    std::string wal_directory_;
};

#ifndef _WIN32
// Reuse WALStorage's existing one-shot fsync failure hook; never leave it armed
// for another test or for fixture teardown.
class ScopedWALFsyncFailure {
public:
    ScopedWALFsyncFailure() {
        const char* previous = std::getenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE");
        if (previous) {
            previous_ = previous;
        }
        if (::setenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", "1", 1) != 0) {
            throw std::runtime_error("cannot arm WAL fsync failure");
        }
    }

    ~ScopedWALFsyncFailure() {
        if (previous_) {
            ::setenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE", previous_->c_str(), 1);
        } else {
            ::unsetenv("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE");
        }
    }

    ScopedWALFsyncFailure(const ScopedWALFsyncFailure&) = delete;
    ScopedWALFsyncFailure& operator=(const ScopedWALFsyncFailure&) = delete;

private:
    std::optional<std::string> previous_;
};
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Tests: region management
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, RegisterAndCountRegions) {
    MockRegionParticipant p1, p2;
    EXPECT_EQ(gtm_->regionCount(), 0u);

    gtm_->registerRegion("us-east-1", &p1);
    EXPECT_EQ(gtm_->regionCount(), 1u);

    gtm_->registerRegion("eu-west-1", &p2);
    EXPECT_EQ(gtm_->regionCount(), 2u);
}

TEST_F(GlobalTransactionManagerTest, UnregisterRegion) {
    MockRegionParticipant p1;
    gtm_->registerRegion("us-east-1", &p1);
    EXPECT_EQ(gtm_->regionCount(), 1u);

    EXPECT_TRUE(gtm_->unregisterRegion("us-east-1"));
    EXPECT_EQ(gtm_->regionCount(), 0u);

    EXPECT_FALSE(gtm_->unregisterRegion("us-east-1")); // already gone
}

TEST_F(GlobalTransactionManagerTest, RegisterNullParticipantThrows) {
    EXPECT_THROW(
        gtm_->registerRegion("us-east-1", nullptr),
        std::invalid_argument
    );
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: beginTransaction
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, BeginTransactionReturnsUniqueIds) {
    MockRegionParticipant p;
    gtm_->registerRegion("ap-northeast-1", &p);

    const auto id1 = gtm_->beginTransaction({"ap-northeast-1"});
    const auto id2 = gtm_->beginTransaction({"ap-northeast-1"});

    EXPECT_FALSE(id1.empty());
    EXPECT_FALSE(id2.empty());
    EXPECT_NE(id1, id2);
}

TEST_F(GlobalTransactionManagerTest, BeginTransactionEmptyRegionsThrows) {
    EXPECT_THROW(
        gtm_->beginTransaction({}),
        std::invalid_argument
    );
}

TEST_F(GlobalTransactionManagerTest, BeginTransactionUnknownRegionThrows) {
    EXPECT_THROW(
        gtm_->beginTransaction({"nonexistent-region"}),
        std::invalid_argument
    );
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: addOperation
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, AddOperationSuccess) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    nlohmann::json op = {{"type", "PUT"}, {"key", "users:1"}, {"value", "alice"}};

    EXPECT_TRUE(gtm_->addOperation(txn_id, "us-east-1", op));
}

TEST_F(GlobalTransactionManagerTest, AddOperationUnknownTxn) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    EXPECT_FALSE(gtm_->addOperation("no-such-txn", "us-east-1", {}));
}

TEST_F(GlobalTransactionManagerTest, AddOperationRegionNotInTxn) {
    MockRegionParticipant p1, p2;
    gtm_->registerRegion("us-east-1", &p1);
    gtm_->registerRegion("eu-west-1", &p2);

    // Transaction only involves us-east-1
    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    EXPECT_FALSE(gtm_->addOperation(txn_id, "eu-west-1", {}));
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: commit – happy path
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, CommitSingleRegionSuccess) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    const auto outcome = gtm_->commit(txn_id);

    EXPECT_TRUE(outcome.committed());
    EXPECT_EQ(outcome.transaction_id, txn_id);
    EXPECT_GT(outcome.commit_timestamp_ns, 0);

    // Participant must have been called in order
    EXPECT_EQ(p.prepareCount(), 1);
    EXPECT_EQ(p.commitCount(),  1);
    EXPECT_EQ(p.abortCount(),   0);
    EXPECT_EQ(p.lastPrepareTxn(), txn_id);
    EXPECT_EQ(p.lastCommitTxn(),  txn_id);
    EXPECT_EQ(p.lastCommitTs(),   outcome.commit_timestamp_ns);
}

TEST_F(GlobalTransactionManagerTest, Phase2DeliveryDoesNotHoldManagerMutex) {
    BlockingCommitRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});

    auto commit = std::async(std::launch::async, [this, &txn_id] {
        return gtm_->commit(txn_id);
    });
    const bool phase2_started = participant.waitForCommitStart(std::chrono::seconds{2});
    if (!phase2_started) {
        participant.releaseCommit();
        (void)commit.get();
        ADD_FAILURE() << "Participant Phase-2 callback did not start";
        return;
    }

    auto state = std::async(std::launch::async, [this, &txn_id] {
        return gtm_->getTransactionState(txn_id);
    });
    const bool state_query_completed =
        state.wait_for(std::chrono::seconds{1}) == std::future_status::ready;
    std::optional<GlobalTxnState> state_during_phase2;
    if (state_query_completed) {
        state_during_phase2 = state.get();
    }

    participant.releaseCommit();
    const auto outcome = commit.get();
    EXPECT_TRUE(state_query_completed)
        << "Transaction state queries must not wait for participant Phase-2 I/O";
    EXPECT_TRUE(outcome.committed());
    if (state_during_phase2) {
        EXPECT_EQ(*state_during_phase2, GlobalTxnState::COMMIT_DECIDED);
    }
}

TEST_F(GlobalTransactionManagerTest, MissingWALDoesNotPrepareParticipants) {
    GlobalTransactionManager::Config config;
    GlobalTransactionManager no_wal("no-wal-coord", truetime_, config);
    MockRegionParticipant participant;
    no_wal.registerRegion("region", &participant);
    const auto txn_id = no_wal.beginTransaction({"region"});

    const auto outcome = no_wal.commit(txn_id);

    EXPECT_EQ(outcome.result, GlobalTxnResult::FAILURE);
    EXPECT_EQ(participant.prepareCount(), 0);
    EXPECT_EQ(participant.commitCount(), 0);
    EXPECT_EQ(participant.abortCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, FailedPhase2DoesNotAcknowledgeCommit) {
    CommitFailingRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});

    const auto outcome = gtm_->commit(txn_id);

    EXPECT_EQ(outcome.result, GlobalTxnResult::FAILURE);
    EXPECT_EQ(gtm_->getTransactionState(txn_id), GlobalTxnState::COMMIT_DECIDED);
    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::COMMITTING);
    EXPECT_TRUE(unresolved.front().decision_recorded);
    EXPECT_TRUE(unresolved.front().decision_commit);
}

TEST_F(GlobalTransactionManagerTest, RecoveredUndecidedTransactionDoesNotClaimDurableAbort) {
    MockRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});
    gtm_.reset();

    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);

    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().transaction_id, txn_id);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::UNKNOWN);
    EXPECT_FALSE(unresolved.front().decision_recorded);
    EXPECT_EQ(participant.abortCount(), 0);

    const auto report = GlobalTwoPhaseCommitRecoveryManager::recoverAll({gtm_.get()});
    EXPECT_TRUE(report.startupBlocked());
    EXPECT_EQ(report.in_doubt_after, 1u);
    EXPECT_EQ(participant.abortCount(), 0);

    EXPECT_TRUE(gtm_->abort(txn_id));
    EXPECT_EQ(participant.abortCount(), 1);
    EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());
}

TEST_F(GlobalTransactionManagerTest, RecoveredDurableCommitRemainsReportedWhenDeliveryFails) {
    CommitFailingRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});
    EXPECT_EQ(gtm_->commit(txn_id).result, GlobalTxnResult::FAILURE);
    gtm_.reset();

    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);

    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().transaction_id, txn_id);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::COMMITTING);
    EXPECT_TRUE(unresolved.front().decision_recorded);
    EXPECT_TRUE(unresolved.front().decision_commit);
}

TEST_F(GlobalTransactionManagerTest, AsyncWALPersistsDecisionAndCompletionAcrossRestart) {
    gtm_.reset();
    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    config.sync_wal_writes = false;
    gtm_ = std::make_unique<GlobalTransactionManager>("async-coord", truetime_, config);
    MockRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});
    const auto outcome = gtm_->commit(txn_id);
    ASSERT_EQ(outcome.result, GlobalTxnResult::COMMITTED);

    gtm_.reset();
    WALManagerConfig wal_config;
    wal_config.wal_directory = wal_directory_;
    {
        WALManager wal(wal_config);
        const auto entries = wal.readRange(wal.getOldestLSN());
        ASSERT_EQ(entries.size(), 3u);
        EXPECT_EQ(entries[0].type, WALEntryType::BEGIN_TX);
        EXPECT_EQ(entries[1].type, WALEntryType::COMMIT_TX);
        EXPECT_EQ(entries[1].data.at("decision"), "commit");
        EXPECT_EQ(entries[1].data.at("commit_timestamp_ns"), outcome.commit_timestamp_ns);
        EXPECT_EQ(entries[2].data.at("phase"), "complete");
        for (const auto& entry : entries) {
            EXPECT_EQ(entry.transaction_id, txn_id);
        }
    }
    gtm_ = std::make_unique<GlobalTransactionManager>("async-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(gtm_->getTransactionState(txn_id), GlobalTxnState::COMPLETED);
    EXPECT_EQ(participant.commitCount(), 1);
}

TEST_F(GlobalTransactionManagerTest, MalformedCommitTimestampBlocksGlobalRecovery) {
    using json = nlohmann::json;
    const std::vector<json> invalid = {
        nullptr, 0, -1, true, "12", 12.75,
        uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
        (std::numeric_limits<uint64_t>::max)()
    };

    for (const auto& value : invalid) {
        SCOPED_TRACE(value.dump());
        gtm_.reset();
        std::filesystem::remove_all(wal_directory_);
        GlobalTransactionManager::Config config;
        config.wal_directory = wal_directory_;
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = wal_directory_;
            WALManager wal(wal_config);
            WALEntry begin;
            begin.transaction_id = "txn";
            begin.type = WALEntryType::BEGIN_TX;
            begin.data = {{"regions", json::array({"region"})}};
            ASSERT_GT(wal.append(begin).offset, 0u);
            WALEntry commit;
            commit.transaction_id = "txn";
            commit.type = WALEntryType::COMMIT_TX;
            commit.data = {
                {"decision", "commit"},
                {"commit_timestamp_ns", value}
            };
            ASSERT_GT(wal.append(commit).offset, 0u);
            ASSERT_TRUE(wal.flushDurable());
            EXPECT_EQ(wal.readRange(wal.getOldestLSN()).size(), 2u);
        }
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());
    }
}

TEST_F(GlobalTransactionManagerTest, MissingCommitTimestampBlocksGlobalWALReplay) {
    using json = nlohmann::json;
    gtm_.reset();
    for (const bool completed : {false, true}) {
        SCOPED_TRACE(completed);
        GlobalTransactionManager::Config config;
        config.wal_directory = (std::filesystem::path(wal_directory_) /
            (completed ? "completed" : "in_doubt")).string();
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = config.wal_directory;
            WALManager wal(wal_config);
            WALEntry begin;
            begin.transaction_id = "txn";
            begin.type = WALEntryType::BEGIN_TX;
            begin.data = {{"regions", json::array({"region"})}};
            ASSERT_GT(wal.append(begin).offset, 0u);
            WALEntry commit;
            commit.transaction_id = "txn";
            commit.type = WALEntryType::COMMIT_TX;
            commit.data = {{"decision", "commit"}};
            ASSERT_GT(wal.append(commit).offset, 0u);
            if (completed) {
                commit.data = {{"phase", "complete"}};
                ASSERT_GT(wal.append(commit).offset, 0u);
            }
            ASSERT_TRUE(wal.flushDurable());
        }
        MockRegionParticipant participant;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        gtm_->registerRegion("region", &participant);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());
        EXPECT_EQ(participant.commitCount(), 0);
        EXPECT_EQ(participant.abortCount(), 0);
        gtm_.reset();
        WALManagerConfig wal_config;
        wal_config.wal_directory = config.wal_directory;
        WALManager wal(wal_config);
        EXPECT_EQ(wal.readRange(wal.getOldestLSN()).size(), completed ? 3u : 2u);
    }
}

TEST_F(GlobalTransactionManagerTest, ValidCommitTimestampSurvivesGlobalWALReplay) {
    using json = nlohmann::json;
    gtm_.reset();
    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory_;
        WALManager wal(wal_config);
        WALEntry begin;
        begin.transaction_id = "txn";
        begin.type = WALEntryType::BEGIN_TX;
        begin.data = {{"regions", json::array({"region"})}};
        ASSERT_GT(wal.append(begin).offset, 0u);
        WALEntry commit;
        commit.transaction_id = "txn";
        commit.type = WALEntryType::COMMIT_TX;
        commit.data = {{"decision", "commit"}, {"commit_timestamp_ns", 123}};
        ASSERT_GT(wal.append(commit).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }
    MockRegionParticipant participant;
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(participant.commitCount(), 1);
    EXPECT_EQ(participant.lastCommitTs(), 123);
    EXPECT_EQ(participant.abortCount(), 0);
    EXPECT_EQ(gtm_->commit("txn").result, GlobalTxnResult::COMMITTED);
    gtm_.reset();
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(gtm_->commit("txn").result, GlobalTxnResult::COMMITTED);
    EXPECT_EQ(participant.commitCount(), 1);
}

#ifndef _WIN32
TEST_F(GlobalTransactionManagerTest, AsyncWALBeginFlushFailureDoesNotCreateTransaction) {
    useAsyncWAL();
    MockRegionParticipant participant;
    gtm_->registerRegion("region", &participant);

    ScopedWALFsyncFailure failure;
    EXPECT_THROW(gtm_->beginTransaction({"region"}), std::runtime_error);
    EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());
    EXPECT_EQ(gtm_->getStatistics().at("total_transactions"), 0);
    EXPECT_EQ(participant.prepareCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, AsyncWALDecisionFlushFailureSuppressesPhase2) {
    useAsyncWAL();
    MockRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});

    ScopedWALFsyncFailure failure;
    const auto outcome = gtm_->commit(txn_id);
    EXPECT_EQ(outcome.result, GlobalTxnResult::FAILURE);
    EXPECT_FALSE(outcome.reason.empty());
    EXPECT_EQ(participant.prepareCount(), 1);
    EXPECT_EQ(participant.commitCount(), 0);
    EXPECT_EQ(participant.abortCount(), 0);
    EXPECT_EQ(gtm_->getTransactionState(txn_id), GlobalTxnState::COMMIT_DECIDED);
    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::UNKNOWN);
    EXPECT_FALSE(unresolved.front().decision_recorded);
    EXPECT_EQ(gtm_->getStatistics().at("total_errors"), 1);
    EXPECT_FALSE(gtm_->abort(txn_id)); // Never reverse an uncertain COMMIT.
}

TEST_F(GlobalTransactionManagerTest, AbortFlushFailureDoesNotMarkCompleted) {
    useAsyncWAL();
    MockRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});

    ScopedWALFsyncFailure failure;
    EXPECT_FALSE(gtm_->abort(txn_id));
    EXPECT_EQ(gtm_->getTransactionState(txn_id), GlobalTxnState::ACTIVE);
    EXPECT_EQ(participant.abortCount(), 0);
    EXPECT_EQ(gtm_->getStatistics().at("total_aborts"), 0);
}

TEST_F(GlobalTransactionManagerTest, AbortDecisionRemainsReportedWhenCompletionFlushFails) {
    class Participant : public IGlobalRegionParticipant {
    public:
        bool prepare(const std::string&, const nlohmann::json&) override { return false; }
        void commit(const std::string&, int64_t) override {
            ADD_FAILURE() << "COMMIT must not be delivered";
        }
        void abort(const std::string&) override {
            failure = std::make_unique<ScopedWALFsyncFailure>();
        }
        std::unique_ptr<ScopedWALFsyncFailure> failure;
    } participant;

    useAsyncWAL();
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});
    EXPECT_EQ(gtm_->commit(txn_id).result, GlobalTxnResult::FAILURE);
    participant.failure.reset();

    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::ABORTING);
    EXPECT_TRUE(unresolved.front().decision_recorded);
    EXPECT_FALSE(unresolved.front().decision_commit);
}

#endif

TEST_F(GlobalTransactionManagerTest, CommitMultipleRegionsSuccess) {
    MockRegionParticipant p1, p2, p3;
    gtm_->registerRegion("us-east-1",      &p1);
    gtm_->registerRegion("eu-west-1",      &p2);
    gtm_->registerRegion("ap-northeast-1", &p3);

    const auto txn_id = gtm_->beginTransaction({"us-east-1", "eu-west-1", "ap-northeast-1"});
    gtm_->addOperation(txn_id, "us-east-1",      {{"type","PUT"},{"key","k1"}});
    gtm_->addOperation(txn_id, "eu-west-1",      {{"type","PUT"},{"key","k2"}});
    gtm_->addOperation(txn_id, "ap-northeast-1", {{"type","DEL"},{"key","k3"}});

    const auto outcome = gtm_->commit(txn_id);
    EXPECT_TRUE(outcome.committed());

    EXPECT_EQ(p1.prepareCount(), 1); EXPECT_EQ(p1.commitCount(), 1);
    EXPECT_EQ(p2.prepareCount(), 1); EXPECT_EQ(p2.commitCount(), 1);
    EXPECT_EQ(p3.prepareCount(), 1); EXPECT_EQ(p3.commitCount(), 1);
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: commit – abort paths
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, CommitAbortedWhenOneRegionVotesAbort) {
    MockRegionParticipant commit_p;
    MockRegionParticipant abort_p(MockRegionParticipant::PreparePolicy::ALWAYS_ABORT);

    gtm_->registerRegion("us-east-1", &commit_p);
    gtm_->registerRegion("eu-west-1", &abort_p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1", "eu-west-1"});
    const auto outcome = gtm_->commit(txn_id);

    EXPECT_EQ(outcome.result, GlobalTxnResult::ABORTED);
    EXPECT_FALSE(outcome.reason.empty());

    // Both participants receive an ABORT in Phase 2
    EXPECT_EQ(commit_p.abortCount(), 1);
    EXPECT_EQ(abort_p.abortCount(),  1);
    EXPECT_EQ(commit_p.commitCount(), 0);
    EXPECT_EQ(abort_p.commitCount(),  0);
}

TEST_F(GlobalTransactionManagerTest, CommitAbortedWhenParticipantThrows) {
    MockRegionParticipant throw_p(MockRegionParticipant::PreparePolicy::THROW);
    MockRegionParticipant ok_p;

    gtm_->registerRegion("us-east-1", &throw_p);
    gtm_->registerRegion("eu-west-1", &ok_p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1", "eu-west-1"});
    const auto outcome = gtm_->commit(txn_id);

    EXPECT_EQ(outcome.result, GlobalTxnResult::ABORTED);
    EXPECT_EQ(ok_p.commitCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, CommitUnknownTxnReturnsError) {
    const auto outcome = gtm_->commit("nonexistent-txn");
    EXPECT_EQ(outcome.result, GlobalTxnResult::FAILURE);
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: idempotent re-commit
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, IdempotentRecommit) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    const auto first  = gtm_->commit(txn_id);
    ASSERT_TRUE(first.committed());

    // Second commit should return COMMITTED without calling the participant again
    const auto second = gtm_->commit(txn_id);
    EXPECT_TRUE(second.committed());
    EXPECT_EQ(p.prepareCount(), 1);   // NOT incremented
    EXPECT_EQ(p.commitCount(),  1);   // NOT incremented
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: explicit abort
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, ExplicitAbortBeforeCommit) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    EXPECT_TRUE(gtm_->abort(txn_id));

    // Transaction is now completed (aborted); re-abort should succeed
    EXPECT_TRUE(gtm_->abort(txn_id));

    // No prepare was ever sent
    EXPECT_EQ(p.prepareCount(), 0);
    EXPECT_EQ(p.commitCount(),  0);
}

TEST_F(GlobalTransactionManagerTest, AbortUnknownTxnReturnsFalse) {
    EXPECT_FALSE(gtm_->abort("does-not-exist"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: transaction state introspection
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, GetTransactionStateAfterBegin) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    const auto state  = gtm_->getTransactionState(txn_id);

    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, GlobalTxnState::ACTIVE);
}

TEST_F(GlobalTransactionManagerTest, GetTransactionStateAfterCommit) {
    MockRegionParticipant p;
    gtm_->registerRegion("us-east-1", &p);

    const auto txn_id = gtm_->beginTransaction({"us-east-1"});
    gtm_->commit(txn_id);

    const auto state = gtm_->getTransactionState(txn_id);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, GlobalTxnState::COMPLETED);
}

TEST_F(GlobalTransactionManagerTest, GetTransactionStateUnknownTxn) {
    EXPECT_FALSE(gtm_->getTransactionState("no-such-txn").has_value());
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: statistics
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(GlobalTransactionManagerTest, StatisticsAfterCommitsAndAborts) {
    MockRegionParticipant p_ok;
    MockRegionParticipant p_abort(MockRegionParticipant::PreparePolicy::ALWAYS_ABORT);

    gtm_->registerRegion("us-east-1", &p_ok);
    gtm_->registerRegion("eu-west-1", &p_abort);

    // Two committed transactions (single-region)
    for (int i = 0; i < 2; ++i) {
        auto tid = gtm_->beginTransaction({"us-east-1"});
        gtm_->commit(tid);
    }

    // One aborted transaction (two-region – second region votes ABORT)
    auto tid_abort = gtm_->beginTransaction({"us-east-1", "eu-west-1"});
    gtm_->commit(tid_abort);

    const auto stats = gtm_->getStatistics();
    EXPECT_EQ(stats["total_transactions"].get<uint64_t>(), 3u);
    EXPECT_EQ(stats["total_commits"].get<uint64_t>(),      2u);
    EXPECT_EQ(stats["total_aborts"].get<uint64_t>(),       1u);
    EXPECT_EQ(stats["registered_regions"].get<size_t>(),   2u);
}

// ─────────────────────────────────────────────────────────────────────────────
// Tests: null TrueTime guard
// ─────────────────────────────────────────────────────────────────────────────

TEST(GlobalTransactionManagerNullTrueTimeTest, ConstructorThrowsOnNullTrueTime) {
    EXPECT_THROW(
        GlobalTransactionManager("coord", nullptr),
        std::invalid_argument
    );
}
