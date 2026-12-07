// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Unit tests for GlobalTransactionManager (multi-region ACID guarantees)
// AI-assisted durability regression coverage (2026-11-03); human review pending.

#include <gtest/gtest.h>
#include "transaction/global_transaction_manager.h"
#include "sharding/truetime.h"
#include <algorithm>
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

class BlockingPrepareRegionParticipant : public IGlobalRegionParticipant {
public:
    bool prepare(const std::string&, const nlohmann::json&) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            prepare_started_ = true;
        }
        cv_.notify_all();
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return release_prepare_; });
        return true;
    }

    void commit(const std::string&, int64_t) override {}
    void abort(const std::string&) override {}

    bool waitForPrepareStart(std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return prepare_started_; });
    }

    void releasePrepare() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            release_prepare_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool prepare_started_ = false;
    bool release_prepare_ = false;
};

class BlockingAbortRegionParticipant : public IGlobalRegionParticipant {
public:
    explicit BlockingAbortRegionParticipant(bool fail_first = false)
        : fail_first_(fail_first) {}

    bool prepare(const std::string&, const nlohmann::json&) override { return false; }
    void commit(const std::string&, int64_t) override { ++commits_; }
    void abort(const std::string&) override {
        const int call = ++aborts_;
        if (fail_first_ && call == 1) {
            throw std::runtime_error("first abort delivery failed");
        }
        std::unique_lock<std::mutex> lock(mutex_);
        started_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return released_; });
    }

    bool waitForAbortStart(std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [this] { return started_; });
    }
    void releaseAbort() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            released_ = true;
        }
        cv_.notify_all();
    }
    int abortCount() const { return aborts_.load(); }
    int commitCount() const { return commits_.load(); }

private:
    const bool fail_first_;
    std::atomic<int> aborts_{0};
    std::atomic<int> commits_{0};
    std::mutex mutex_;
    std::condition_variable cv_;
    bool started_ = false;
    bool released_ = false;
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

TEST_F(GlobalTransactionManagerTest, EvictedRealWalHistoryReplaysWithoutCacheLoss) {
    gtm_.reset();
    for (const auto type : {WALEntryType::BEGIN_TX, WALEntryType::COMMIT_TX,
                            WALEntryType::ABORT_TX}) {
        const auto dir = (std::filesystem::path(wal_directory_) /
                          std::to_string(static_cast<int>(type))).string();
        {
            WALManagerConfig cfg;
            cfg.wal_directory = dir;
            cfg.sync_on_write = false;
            WALManager wal(cfg);
            WALEntry begin;
            begin.type = WALEntryType::BEGIN_TX;
            begin.transaction_id = "old";
            begin.data = {{"regions", {"region"}}};
            wal.append(begin);
            if (type != WALEntryType::BEGIN_TX) {
                WALEntry decision;
                decision.type = type;
                decision.transaction_id = "old";
                decision.data = {{"decision", type == WALEntryType::COMMIT_TX ? "commit" : "abort"},
                                 {"commit_timestamp_ns", 1}};
                wal.append(decision);
            }
            WALEntry completed_begin;
            completed_begin.type = WALEntryType::BEGIN_TX;
            completed_begin.transaction_id = "already-completed";
            completed_begin.data = {{"regions", {"region"}}};
            wal.append(completed_begin);
            WALEntry completed_decision;
            completed_decision.type = WALEntryType::ABORT_TX;
            completed_decision.transaction_id = "already-completed";
            completed_decision.data = {{"decision", "abort"}};
            wal.append(completed_decision);
            WALEntry completion;
            completion.type = WALEntryType::ABORT_TX;
            completion.transaction_id = "already-completed";
            completion.data = {{"phase", "complete"}};
            wal.append(completion);
            WALEntry filler;
            filler.type = WALEntryType::CHECKPOINT;
            for (int i = 0; i < 10001; ++i) {
                wal.append(filler);
            }
            ASSERT_TRUE(wal.flushDurable());
            const auto cached = wal.readRange(wal.getOldestLSN());
            ASSERT_EQ(cached.size(), 10000u);
            EXPECT_TRUE(std::none_of(cached.begin(), cached.end(),
                [](const WALEntry& entry) { return entry.transaction_id == "old"; }));
        }
        GlobalTransactionManager::Config cfg;
        cfg.wal_directory = dir;
        cfg.sync_wal_writes = false;
        GlobalTransactionManager recovered("coord", truetime_, cfg);
        MockRegionParticipant region;
        recovered.registerRegion("region", &region);
        for (int i = 0; i < 2; ++i) {
            const auto report = GlobalTwoPhaseCommitRecoveryManager::recoverAll({&recovered});
            EXPECT_FALSE(report.recovery_failed);
            EXPECT_EQ(recovered.getTransactionState("already-completed"),
                      GlobalTxnState::COMPLETED);
            if (type == WALEntryType::BEGIN_TX) {
                EXPECT_TRUE(report.startupBlocked());
                EXPECT_EQ(region.commitCount(), 0);
                EXPECT_EQ(region.abortCount(), 0);
            } else {
                EXPECT_TRUE(report.ready_for_service);
                EXPECT_EQ(region.commitCount(), type == WALEntryType::COMMIT_TX ? 1 : 0);
                EXPECT_EQ(region.abortCount(), type == WALEntryType::ABORT_TX ? 1 : 0);
            }
        }
    }
}

TEST_F(GlobalTransactionManagerTest, CompleteHistorySnapshotTracksAppendsAndTruncation) {
    gtm_.reset();
    WALManagerConfig cfg;
    cfg.wal_directory = wal_directory_;
    cfg.sync_on_write = false;
    cfg.max_in_memory_entries = 2;
    WALManager wal(cfg);
    WALEntry entry;
    entry.type = WALEntryType::CHECKPOINT;
    EXPECT_TRUE(wal.readCompleteHistory().empty());
    wal.append(entry);
    EXPECT_EQ(wal.readCompleteHistory().size(), 1u);
    wal.append(entry);
    EXPECT_EQ(wal.readCompleteHistory().size(), 2u);
    wal.append(entry);
    EXPECT_THROW(static_cast<void>(wal.readCompleteHistory()), std::runtime_error);
    EXPECT_THROW(static_cast<void>(wal.readCompleteHistory()), std::runtime_error);
    EXPECT_THROW(wal.truncate(wal.getCurrentLSN()), std::runtime_error);
    EXPECT_THROW(static_cast<void>(wal.readCompleteHistory()), std::runtime_error);
}

TEST_F(GlobalTransactionManagerTest, NewEntriesCanEvictHistoryAfterSuccessfulRecovery) {
    gtm_.reset();
    {
        WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = wal_directory_;
        wal_cfg.sync_on_write = false;
        WALManager wal(wal_cfg);
        WALEntry filler;
        filler.type = WALEntryType::CHECKPOINT;
        for (int i = 0; i < 9998; ++i) wal.append(filler);
        ASSERT_TRUE(wal.flushDurable());
    }
    GlobalTransactionManager::Config cfg;
    cfg.wal_directory = wal_directory_;
    cfg.sync_wal_writes = false;
    gtm_ = std::make_unique<GlobalTransactionManager>("coord", truetime_, cfg);
    MockRegionParticipant region;
    gtm_->registerRegion("region", &region);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);
    const auto id = gtm_->beginTransaction({"region"});
    ASSERT_TRUE(gtm_->abort(id));
    const auto report = GlobalTwoPhaseCommitRecoveryManager::recoverAll({gtm_.get()});
    EXPECT_TRUE(report.ready_for_service);
    EXPECT_FALSE(report.recovery_failed);
}

TEST_F(GlobalTransactionManagerTest, DisabledTruncationPreservesRecoveryAfterReopen) {
    gtm_.reset();
    {
        WALManagerConfig cfg;
        cfg.wal_directory = wal_directory_;
        cfg.sync_on_write = false;
        cfg.segment_size = 100;
        WALManager wal(cfg);
        WALEntry entry;
        entry.type = WALEntryType::BEGIN_TX;
        entry.transaction_id = "old";
        entry.data = {{"regions", {"region"}}};
        wal.append(entry);
        EXPECT_THROW(wal.truncate(wal.getCurrentLSN()), std::runtime_error);
        EXPECT_EQ(wal.readCompleteHistory().size(), 1u);
        EXPECT_TRUE(wal.hasCompleteRecoveryReplay());
    }
    GlobalTransactionManager::Config cfg;
    cfg.wal_directory = wal_directory_;
    GlobalTransactionManager recovered("coord", truetime_, cfg);
    MockRegionParticipant region;
    recovered.registerRegion("region", &region);
    EXPECT_NO_THROW(EXPECT_EQ(recovered.recoverInDoubtTransactions(), 0u));
    EXPECT_EQ(region.commitCount(), 0);
    EXPECT_EQ(region.abortCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, IncompletePhysicalTailIsPreservedAcrossOpenAttempts) {
    gtm_.reset();
    std::filesystem::path segment;
    {
        WALManagerConfig cfg;
        cfg.wal_directory = wal_directory_;
        cfg.sync_on_write = false;
        WALManager wal(cfg);
        WALEntry entry;
        entry.type = WALEntryType::BEGIN_TX;
        entry.transaction_id = "old";
        entry.data = {{"regions", {"region"}}};
        wal.append(entry);
        ASSERT_TRUE(wal.flushDurable());
    }
    for (const auto& file : std::filesystem::directory_iterator(wal_directory_)) {
        if (file.path().extension() == ".log") segment = file.path();
    }
    ASSERT_FALSE(segment.empty());
    const auto size = std::filesystem::file_size(segment);
    ASSERT_GT(size, 1u);
    std::filesystem::resize_file(segment, size - 1);
    GlobalTransactionManager::Config cfg;
    cfg.wal_directory = wal_directory_;
    for (int i = 0; i < 2; ++i) {
        EXPECT_THROW((GlobalTransactionManager("coord", truetime_, cfg)), std::runtime_error);
        EXPECT_EQ(std::filesystem::file_size(segment), size - 1);
    }
}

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

    auto abort = std::async(std::launch::async, [this, &txn_id] {
        return gtm_->abort(txn_id);
    });
    const bool abort_returned =
        abort.wait_for(std::chrono::seconds{1}) == std::future_status::ready;
    participant.releaseCommit();
    const auto outcome = commit.get();
    const bool abort_result = abort.get();
    EXPECT_TRUE(state_query_completed)
        << "Transaction state queries must not wait for participant Phase-2 I/O";
    EXPECT_TRUE(abort_returned);
    EXPECT_FALSE(abort_result);
    EXPECT_TRUE(outcome.committed());
    if (state_during_phase2) {
        EXPECT_EQ(*state_during_phase2, GlobalTxnState::COMMIT_DECIDED);
    }
    EXPECT_FALSE(gtm_->abort(txn_id)); // A completed COMMIT is not an abort.
}

TEST_F(GlobalTransactionManagerTest, Phase1DeliveryDoesNotHoldManagerMutex) {
    BlockingPrepareRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto txn_id = gtm_->beginTransaction({"region"});

    auto commit = std::async(std::launch::async, [this, &txn_id] {
        return gtm_->commit(txn_id);
    });
    const bool prepare_started =
        participant.waitForPrepareStart(std::chrono::seconds{2});
    if (!prepare_started) {
        participant.releasePrepare();
        (void)commit.get();
        FAIL() << "Participant PREPARE callback did not start";
    }

    auto state = std::async(std::launch::async, [this, &txn_id] {
        return gtm_->getTransactionState(txn_id);
    });
    EXPECT_EQ(state.wait_for(std::chrono::seconds{1}), std::future_status::ready)
        << "PREPARE I/O must not block transaction-state access";
    if (state.wait_for(std::chrono::milliseconds{0}) ==
        std::future_status::ready) {
        EXPECT_EQ(state.get(), GlobalTxnState::PREPARING);
    }

    participant.releasePrepare();
    EXPECT_TRUE(commit.get().committed());
}

TEST_F(GlobalTransactionManagerTest, CommitAbortDeliveryHasExclusiveLifecycleOwner) {
    BlockingAbortRegionParticipant participant;
    gtm_->registerRegion("region", &participant);
    const auto id = gtm_->beginTransaction({"region"});
    auto commit = std::async(std::launch::async, [this, &id] { return gtm_->commit(id); });
    const bool started = participant.waitForAbortStart(std::chrono::seconds{2});
    if (!started) {
        participant.releaseAbort();
        (void)commit.get();
        FAIL() << "commit's ABORT delivery did not start";
    }
    auto abort = std::async(std::launch::async, [this, &id] { return gtm_->abort(id); });
    const bool returned = abort.wait_for(std::chrono::seconds{1}) == std::future_status::ready;
    participant.releaseAbort();
    const auto outcome = commit.get();
    const bool abort_result = abort.get();
    EXPECT_TRUE(returned);
    EXPECT_FALSE(abort_result);
    EXPECT_EQ(outcome.result, GlobalTxnResult::ABORTED);
    EXPECT_EQ(participant.abortCount(), 1);
    EXPECT_EQ(participant.commitCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, AbortRetryHasExclusiveLifecycleOwner) {
    BlockingAbortRegionParticipant participant(true);
    gtm_->registerRegion("region", &participant);
    const auto id = gtm_->beginTransaction({"region"});
    ASSERT_EQ(gtm_->commit(id).result, GlobalTxnResult::FAILURE);
    ASSERT_EQ(participant.abortCount(), 1);

    auto first = std::async(std::launch::async, [this, &id] { return gtm_->abort(id); });
    const bool started = participant.waitForAbortStart(std::chrono::seconds{2});
    if (!started) {
        participant.releaseAbort();
        (void)first.get();
        FAIL() << "retry's ABORT delivery did not start";
    }
    auto second = std::async(std::launch::async, [this, &id] { return gtm_->abort(id); });
    auto commit = std::async(std::launch::async, [this, &id] { return gtm_->commit(id); });
    const bool second_returned =
        second.wait_for(std::chrono::seconds{1}) == std::future_status::ready;
    const bool commit_returned =
        commit.wait_for(std::chrono::seconds{1}) == std::future_status::ready;
    participant.releaseAbort();
    const bool first_result = first.get();
    const bool second_result = second.get();
    const auto commit_result = commit.get();
    EXPECT_TRUE(second_returned);
    EXPECT_TRUE(commit_returned);
    EXPECT_TRUE(first_result);
    EXPECT_FALSE(second_result);
    EXPECT_EQ(commit_result.result, GlobalTxnResult::FAILURE);
    EXPECT_EQ(participant.abortCount(), 2);
    EXPECT_EQ(participant.commitCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, ExceptionalPrepareReleasesLifecycleOwnerForAbort) {
    class Participant : public IGlobalRegionParticipant {
    public:
        bool prepare(const std::string&, const nlohmann::json&) override { throw 7; }
        void commit(const std::string&, int64_t) override { ADD_FAILURE(); }
        void abort(const std::string&) override { ++aborts; }
        int aborts = 0;
    } participant;
    gtm_->registerRegion("region", &participant);
    const auto id = gtm_->beginTransaction({"region"});
    EXPECT_ANY_THROW(gtm_->commit(id));
    EXPECT_EQ(gtm_->getTransactionState(id), GlobalTxnState::PREPARING);
    EXPECT_TRUE(gtm_->abort(id));
    EXPECT_EQ(participant.aborts, 1);
}

TEST_F(GlobalTransactionManagerTest, ExceptionalAbortDeliveryReleasesLifecycleOwner) {
    class Participant : public IGlobalRegionParticipant {
    public:
        bool prepare(const std::string&, const nlohmann::json&) override { return false; }
        void commit(const std::string&, int64_t) override { ADD_FAILURE(); }
        void abort(const std::string&) override {
            if (++aborts == 1) { throw 7; }
        }
        int aborts = 0;
    } participant;
    gtm_->registerRegion("region", &participant);
    const auto id = gtm_->beginTransaction({"region"});
    EXPECT_ANY_THROW(gtm_->commit(id));
    EXPECT_EQ(gtm_->getTransactionState(id), GlobalTxnState::ABORT_DECIDED);
    EXPECT_TRUE(gtm_->abort(id));
    EXPECT_EQ(participant.aborts, 2);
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

TEST_F(GlobalTransactionManagerTest, ConflictingDecisionsRejectGlobalWALReplayBeforeDelivery) {
    using json = nlohmann::json;
    struct Entry {
        WALEntryType type;
        json data;
    };
    const Entry commit{WALEntryType::COMMIT_TX,
                       {{"decision", "commit"}, {"commit_timestamp_ns", 123}}};
    const Entry other_commit{WALEntryType::COMMIT_TX,
                             {{"decision", "commit"}, {"commit_timestamp_ns", 124}}};
    const Entry abort{WALEntryType::ABORT_TX, {{"decision", "abort"}}};
    const Entry complete_abort{WALEntryType::ABORT_TX, {{"phase", "complete"}}};
    const Entry complete_commit{WALEntryType::COMMIT_TX, {{"phase", "complete"}}};
    const std::vector<std::vector<Entry>> histories = {
        {commit, abort}, {abort, commit}, {commit, other_commit},
        {commit, complete_abort}, {abort, complete_commit},
        {commit, {WALEntryType::COMMIT_TX, {{"phase", "complete"}, {"decision", "abort"}}}},
        {abort, {WALEntryType::ABORT_TX, {{"phase", "complete"}, {"decision", "commit"}}}},
        {complete_abort}, {complete_commit}
    };
    gtm_.reset();
    for (size_t i = 0; i < histories.size(); ++i) {
        SCOPED_TRACE(i);
        GlobalTransactionManager::Config config;
        config.wal_directory = (std::filesystem::path(wal_directory_) /
                                std::to_string(i)).string();
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = config.wal_directory;
            WALManager wal(wal_config);
            WALEntry entry;
            entry.transaction_id = "txn";
            entry.type = WALEntryType::BEGIN_TX;
            entry.data = {{"regions", json::array({"region"})}};
            ASSERT_GT(wal.append(entry).offset, 0u);
            for (const auto& record : histories[i]) {
                entry.type = record.type;
                entry.data = record.data;
                ASSERT_GT(wal.append(entry).offset, 0u);
            }
            ASSERT_TRUE(wal.flushDurable());
        }
        MockRegionParticipant participant;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        gtm_->registerRegion("region", &participant);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_EQ(participant.commitCount(), 0);
        EXPECT_EQ(participant.abortCount(), 0);
        gtm_.reset();
    }
}

TEST_F(GlobalTransactionManagerTest, RepeatedMatchingGlobalCommitDecisionReplays) {
    gtm_.reset();
    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = config.wal_directory;
        WALManager wal(wal_config);
        WALEntry entry;
        entry.transaction_id = "txn";
        entry.type = WALEntryType::BEGIN_TX;
        entry.data = {{"regions", nlohmann::json::array({"region"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"decision", "commit"}, {"commit_timestamp_ns", 123}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        ASSERT_GT(wal.append(entry).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }
    MockRegionParticipant participant;
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(participant.commitCount(), 1);
    EXPECT_EQ(participant.lastCommitTs(), 123);
    EXPECT_EQ(participant.abortCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, MissingReplayParticipantsFailClosed) {
    using json = nlohmann::json;
    const std::vector<std::optional<json>> begins = {
        std::nullopt, json::object(), json{{"regions", json::array()}},
        json{{"regions", "region"}}, json{{"regions", json::array({42})}}
    };
    gtm_.reset();
    for (size_t i = 0; i < begins.size(); ++i) {
        SCOPED_TRACE(i);
        GlobalTransactionManager::Config config;
        config.wal_directory = (std::filesystem::path(wal_directory_) /
                                std::to_string(i)).string();
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = config.wal_directory;
            WALManager wal(wal_config);
            WALEntry entry;
            entry.transaction_id = "valid";
            entry.type = WALEntryType::BEGIN_TX;
            entry.data = {{"regions", json::array({"region"})}};
            ASSERT_GT(wal.append(entry).offset, 0u);
            entry.type = WALEntryType::COMMIT_TX;
            entry.data = {{"decision", "commit"}, {"commit_timestamp_ns", 123}};
            ASSERT_GT(wal.append(entry).offset, 0u);
            entry.transaction_id = "txn";
            if (begins[i]) {
                entry.type = WALEntryType::BEGIN_TX;
                entry.data = *begins[i];
                ASSERT_GT(wal.append(entry).offset, 0u);
            }
            entry.type = WALEntryType::COMMIT_TX;
            entry.data = {{"decision", "commit"}, {"commit_timestamp_ns", 123}};
            ASSERT_GT(wal.append(entry).offset, 0u);
            ASSERT_TRUE(wal.flushDurable());
        }
        MockRegionParticipant participant;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        gtm_->registerRegion("region", &participant);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_EQ(participant.commitCount(), 0);
        EXPECT_EQ(participant.abortCount(), 0);
        gtm_.reset();
    }
}

TEST_F(GlobalTransactionManagerTest, OrphanedOrUnidentifiedReplayRecordsFailClosed) {
    using json = nlohmann::json;
    struct Record {
        std::string id;
        WALEntryType type;
        json data;
    };
    const std::vector<Record> records = {
        {"txn", WALEntryType::ABORT_TX, {{"decision", "abort"}}},
        {"txn", WALEntryType::COMMIT_TX, {{"phase", "complete"}}},
        {"txn", WALEntryType::ABORT_TX, {{"phase", "complete"}}},
        {"", WALEntryType::BEGIN_TX, {{"regions", json::array({"region"})}}},
        {"", WALEntryType::COMMIT_TX, {{"decision", "commit"}, {"commit_timestamp_ns", 123}}},
        {"", WALEntryType::ABORT_TX, {{"decision", "abort"}}}
    };
    gtm_.reset();
    for (size_t i = 0; i < records.size(); ++i) {
        SCOPED_TRACE(i);
        GlobalTransactionManager::Config config;
        config.wal_directory = (std::filesystem::path(wal_directory_) /
                                std::to_string(i)).string();
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = config.wal_directory;
            WALManager wal(wal_config);
            WALEntry entry;
            entry.transaction_id = records[i].id;
            entry.type = records[i].type;
            entry.data = records[i].data;
            ASSERT_GT(wal.append(entry).offset, 0u);
            ASSERT_TRUE(wal.flushDurable());
        }
        MockRegionParticipant participant;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        gtm_->registerRegion("region", &participant);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_EQ(participant.commitCount(), 0);
        EXPECT_EQ(participant.abortCount(), 0);
        gtm_.reset();
    }
}

TEST_F(GlobalTransactionManagerTest, DuplicateBeginDoesNotChangeReplayParticipants) {
    gtm_.reset();
    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = config.wal_directory;
        WALManager wal(wal_config);
        WALEntry entry;
        entry.transaction_id = "txn";
        entry.type = WALEntryType::BEGIN_TX;
        entry.data = {{"regions", nlohmann::json::array({"region"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"decision", "commit"}, {"commit_timestamp_ns", 123}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::BEGIN_TX;
        entry.data = {{"regions", nlohmann::json::array({"other"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }
    MockRegionParticipant first;
    MockRegionParticipant other;
    gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
    gtm_->registerRegion("region", &first);
    gtm_->registerRegion("other", &other);
    EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
    EXPECT_EQ(first.commitCount(), 0);
    EXPECT_EQ(other.commitCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, MalformedDecisionRecordsFailClosedBeforeDelivery) {
    using json = nlohmann::json;
    struct Record {
        WALEntryType type;
        json data;
    };
    const std::vector<Record> invalid = {
        {WALEntryType::ABORT_TX, json::object()},
        {WALEntryType::ABORT_TX, {{"decision", "commit"}}},
        {WALEntryType::ABORT_TX, {{"decision", "abort"}, {"phase", "unknown"}}},
        {WALEntryType::COMMIT_TX, json::object()},
        {WALEntryType::COMMIT_TX, {{"decision", "abort"}}},
        {WALEntryType::COMMIT_TX,
         {{"decision", "commit"}, {"commit_timestamp_ns", 123}, {"phase", "unknown"}}}
    };
    gtm_.reset();
    for (size_t i = 0; i < invalid.size(); ++i) {
        SCOPED_TRACE(i);
        GlobalTransactionManager::Config config;
        config.wal_directory = (std::filesystem::path(wal_directory_) /
                                std::to_string(i)).string();
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = config.wal_directory;
            WALManager wal(wal_config);
            WALEntry entry;
            entry.transaction_id = "txn";
            entry.type = WALEntryType::BEGIN_TX;
            entry.data = {{"regions", json::array({"region"})}};
            ASSERT_GT(wal.append(entry).offset, 0u);
            entry.type = invalid[i].type;
            entry.data = invalid[i].data;
            ASSERT_GT(wal.append(entry).offset, 0u);
            ASSERT_TRUE(wal.flushDurable());
        }
        MockRegionParticipant participant;
        gtm_ = std::make_unique<GlobalTransactionManager>("test-coord", truetime_, config);
        gtm_->registerRegion("region", &participant);
        EXPECT_THROW(gtm_->recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_EQ(participant.commitCount(), 0);
        EXPECT_EQ(participant.abortCount(), 0);
        gtm_.reset();
    }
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

    {
        ScopedWALFsyncFailure failure;
        EXPECT_FALSE(gtm_->abort(txn_id));
    }
    EXPECT_EQ(gtm_->getTransactionState(txn_id), GlobalTxnState::ABORT_DECIDED);
    const auto unresolved = gtm_->getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().state, RecoverableTwoPhaseState::UNKNOWN);
    EXPECT_FALSE(unresolved.front().decision_recorded);
    EXPECT_FALSE(gtm_->addOperation(txn_id, "region", {{"key", "value"}}));
    EXPECT_EQ(gtm_->commit(txn_id).result, GlobalTxnResult::FAILURE);
    EXPECT_EQ(participant.prepareCount(), 0);
    EXPECT_EQ(participant.commitCount(), 0);
    EXPECT_EQ(participant.abortCount(), 0);
    EXPECT_EQ(gtm_->getStatistics().at("total_aborts"), 0);
    EXPECT_TRUE(gtm_->abort(txn_id));
    EXPECT_EQ(participant.abortCount(), 0); // ACTIVE was never prepared.
    EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());

    gtm_.reset();
    GlobalTransactionManager::Config config;
    config.wal_directory = wal_directory_;
    config.sync_wal_writes = false;
    gtm_ = std::make_unique<GlobalTransactionManager>("async-coord", truetime_, config);
    gtm_->registerRegion("region", &participant);
    EXPECT_EQ(gtm_->recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(participant.commitCount(), 0);
    EXPECT_EQ(participant.abortCount(), 0);
}

TEST_F(GlobalTransactionManagerTest, AbortDecisionRemainsReportedWhenCompletionFlushFails) {
    class Participant : public IGlobalRegionParticipant {
    public:
        bool prepare(const std::string&, const nlohmann::json&) override { return false; }
        void commit(const std::string&, int64_t) override {
            ADD_FAILURE() << "COMMIT must not be delivered";
        }
        void abort(const std::string&) override {
            if (++aborts == 1) {
                failure = std::make_unique<ScopedWALFsyncFailure>();
            }
        }
        int aborts = 0;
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
    EXPECT_TRUE(gtm_->abort(txn_id));
    EXPECT_EQ(participant.aborts, 2);
    EXPECT_TRUE(gtm_->getRecoverableTransactions().empty());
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
