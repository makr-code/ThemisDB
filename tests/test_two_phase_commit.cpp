/**
 * @file test_two_phase_commit.cpp
 * @brief Unit tests for the Two-Phase Commit (2PC) participant and coordinator
 *
 * Tests cover:
 *  - Normal commit path (prepare → commit)
 *  - Prepare failure / abort path
 *  - Idempotent handling of duplicate messages
 *  - Coordinator failure recovery (in-doubt transactions)
 *  - Transaction timeout / blocking in-doubt resolution
 *  - Multi-shard atomicity via MockCoordinator
 */

#include <gtest/gtest.h>
#include "sharding/distributed_transaction.h"
#include "sharding/two_phase_commit_participant.h"
#include "sharding/cross_shard_transaction.h"
#include "sharding/consensus_module.h"
#include "sharding/detail/two_phase_commit_contract.h"
#include "sharding/raft_consensus.h"
#include "sharding/raft_log.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "transaction/recoverable_two_phase_coordinator.h"
#include "test_crypto_material_utils.h"
#include <algorithm>
#include <vector>
#include <string>
#include <set>
#include <map>
#include <atomic>
#include <thread>
#include <mutex>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>
#include <system_error>
#if defined(THEMIS_ENABLE_GRPC) && __has_include("shard_rpc.grpc.pb.h")
#include <boost/asio.hpp>
#endif

using namespace themis::sharding;

// Serialise an ops JSON array into the coordinator payload format
static EpochToken testToken(const std::string& shard_id, const std::string& issuer) {
    EpochToken token;
    token.epoch = 1;
    token.issuer = issuer;
    token.shard_id = shard_id;
    token.issued_at = std::chrono::system_clock::now();
    return token;
}

static std::shared_ptr<EpochFencingManager> testFencingManager(const std::string& shard_id) {
    EpochFencingConfig fencing_cfg;
    fencing_cfg.shard_id = shard_id;
    fencing_cfg.node_id = "participant-" + shard_id;
    fencing_cfg.auto_stonith = false;
    return std::make_shared<EpochFencingManager>(std::move(fencing_cfg));
}

static auto testTokenProvider(const std::string& issuer) {
    return [issuer](const std::string& shard_id) -> std::optional<EpochToken> {
        return testToken(shard_id, issuer);
    };
}

static void configureCrossShard2PC(
    themisdb::sharding::CrossShardTransactionConfig& config) {
    config.coordinator_id = "coord-cross-test";
    config.fencing_token_provider = testTokenProvider(config.coordinator_id);
}

static std::string opsToPayload(const nlohmann::json& ops,
                               const std::string& shard_id = "shard-1",
                               const std::string& issuer = "coord") {
    nlohmann::json j;
    j["operations"] = ops;
    const auto token = testToken(shard_id, issuer);
    j["fencing_token"] = {
        {"epoch", token.epoch},
        {"issuer", token.issuer},
        {"shard_id", token.shard_id},
        {"issued_at_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
            token.issued_at.time_since_epoch()).count()}
    };
    return j.dump();
}

class TemporaryTransactionLog {
public:
    explicit TemporaryTransactionLog(const std::string& prefix) {
        const auto temp_root = std::filesystem::temp_directory_path();
        for (;;) {
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto suffix = std::random_device{}();
            directory_ = temp_root /
                (prefix + "_" + std::to_string(stamp) + "_" + std::to_string(suffix));

            std::error_code error;
            if (std::filesystem::create_directory(directory_, error)) {
                break;
            }
            if (error) {
                throw std::filesystem::filesystem_error(
                    "Unable to create temporary transaction log directory",
                    directory_,
                    error);
            }
        }
    }

    ~TemporaryTransactionLog() {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    [[nodiscard]] std::filesystem::path logPath() const {
        return directory_ / "transactions.log";
    }

private:
    std::filesystem::path directory_;
};

static std::string temporaryWALDirectory() {
    static std::vector<std::unique_ptr<TemporaryTransactionLog>> logs;
    auto log = std::make_unique<TemporaryTransactionLog>("themis_2pc");
    const auto directory = log->logPath().parent_path().string();
    logs.push_back(std::move(log));
    return directory;
}

static bool testValidateAndLock(const std::string&, const nlohmann::json&) {
    return true;
}

static bool testApplyOperations(
    const std::string&, const std::string&, const nlohmann::json&, int64_t) {
    return true;
}

static void testReleaseLocks(const std::string&) {}

// ─────────────────────────────────────────────────────────────────────────────
// Test Fixture
// ─────────────────────────────────────────────────────────────────────────────

class TwoPhaseCommitParticipantTest : public ::testing::Test {
protected:
    void SetUp() override {
        applied_ops_.clear();
        applied_coordinators_.clear();
        locked_txns_.clear();
        released_txns_.clear();

        TwoPhaseCommitParticipant::Config cfg;
        cfg.wal_directory    = temporaryWALDirectory();
        cfg.prepare_timeout  = std::chrono::milliseconds(200);
        cfg.sync_wal_writes  = false;
        fencing_manager_ = testFencingManager("shard-1");
        cfg.fencing_manager = fencing_manager_;

        participant_ = std::make_unique<TwoPhaseCommitParticipant>(
            "shard-1",
            cfg,
            /*validate*/  [this](const std::string& txn_id, const nlohmann::json& ops) -> bool {
                if (ops.contains("__force_abort") && ops["__force_abort"].get<bool>()) {
                    return false;
                }
                std::lock_guard<std::mutex> lk(mu_);
                locked_txns_.insert(txn_id);
                return true;
            },
            /*apply*/     [this](const std::string& coordinator_id,
                                const std::string& txn_id,
                                const nlohmann::json& ops,
                                int64_t commit_timestamp_ns) -> bool {
                std::lock_guard<std::mutex> lk(mu_);
                applied_coordinators_[txn_id] = coordinator_id;
                applied_ops_[txn_id] = ops;
                applied_timestamps_[txn_id] = commit_timestamp_ns;
                return true;
            },
            /*release*/   [this](const std::string& txn_id) {
                std::lock_guard<std::mutex> lk(mu_);
                released_txns_.insert(txn_id);
            }
        );
    }

    void TearDown() override {
        participant_.reset();
    }

    // Build a simple serialised transaction payload
    static std::string makePayload(const nlohmann::json& ops,
                                   bool force_abort = false,
                                   const std::string& issuer = "coord",
                                   const std::string& shard_id = "shard-1") {
        nlohmann::json j;
        j["operations"] = ops;
        const auto token = testToken(shard_id, issuer);
        j["fencing_token"] = {
            {"epoch", token.epoch},
            {"issuer", token.issuer},
            {"shard_id", token.shard_id},
            {"issued_at_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                token.issued_at.time_since_epoch()).count()}
        };
        if (force_abort) {
          j["operations"]["__force_abort"] = true;
        }
        return j.dump();
    }
    std::unique_ptr<TwoPhaseCommitParticipant> participant_;
    std::shared_ptr<EpochFencingManager> fencing_manager_;

    // Tracking callbacks
    mutable std::mutex mu_;
    std::map<std::string, nlohmann::json> applied_ops_;
    std::map<std::string, std::string>   applied_coordinators_;
    std::map<std::string, int64_t>        applied_timestamps_;
    std::set<std::string>                 locked_txns_;
    std::set<std::string>                 released_txns_;
};

TEST(RaftParticipantCommitAuthorityTest,
     DurableApplyDoesNotAppendDuplicateTerminalWalRecord) {
    TemporaryTransactionLog participant_log(
        "themis_2pc_raft_participant_authority");
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory =
        participant_log.logPath().parent_path().string();
    config.sync_wal_writes = true;
    config.fencing_manager = testFencingManager("shard-raft");

    {
        TwoPhaseCommitParticipant participant(
            "shard-raft",
            config,
            [](const std::string&, const nlohmann::json&) {
                return true;
            },
            ApplyOperationsCallback::raft(
                [](const std::string&, const std::string&,
                   const nlohmann::json&, int64_t) {
                    return true;
                }),
            [](const std::string&) {});

        const nlohmann::json operations =
            nlohmann::json::array({{{"key", "value"}}});
        const auto token = testToken("shard-raft", "coord-raft");
        const nlohmann::json payload = {
            {"operations", operations},
            {"fencing_token", {
                {"epoch", token.epoch},
                {"issuer", token.issuer},
                {"shard_id", token.shard_id},
                {"issued_at_ms",
                 std::chrono::duration_cast<std::chrono::milliseconds>(
                     token.issued_at.time_since_epoch()).count()}
            }}
        };
        ASSERT_TRUE(participant.onPrepare(
            "raft-authoritative", "coord-raft", payload.dump()));
        ASSERT_TRUE(participant.onCommitFromCoordinator(
            "raft-authoritative", "coord-raft", 424242));
        EXPECT_EQ(
            participant.getTransactionState("raft-authoritative"),
            ParticipantTxnState::COMMITTED);
    }

    WALManagerConfig wal_config;
    wal_config.wal_directory =
        participant_log.logPath().parent_path().string();
    wal_config.sync_on_write = true;
    WALManager wal(wal_config, WALTypeDomain::PARTICIPANT_2PC);
    const auto history = wal.readCompleteHistory();
    ASSERT_EQ(history.size(), 2u);
    EXPECT_EQ(history[0].type, WALEntryType::PREPARE_TX);
    EXPECT_EQ(history[1].type, WALEntryType::COMMIT_INTENT);
}

// ─────────────────────────────────────────────────────────────────────────────
// Normal commit path
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, NormalCommitPath) {
    const std::string txn = "txn-001";

    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"type", "insert"}, {"key", "k1"}, {"value", "v1"}});

    // Phase 1: PREPARE
    bool vote = participant_->onPrepare(txn, "coordinator",
                                        makePayload(ops, false, "coordinator"));
    EXPECT_TRUE(vote);

    auto state = participant_->getTransactionState(txn);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, ParticipantTxnState::PREPARED);

    // Phase 2: COMMIT
    bool ok = participant_->onCommitFromCoordinator(
        txn, "coordinator", 123456789);
    EXPECT_TRUE(ok);

    state = participant_->getTransactionState(txn);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, ParticipantTxnState::COMMITTED);

    // Applied & locks released
    EXPECT_TRUE(applied_ops_.count(txn) > 0);
    EXPECT_TRUE(released_txns_.count(txn) > 0);
}

TEST_F(TwoPhaseCommitParticipantTest, EmptyIdentifiersNeverProduceVotesOrTerminalAcks) {
    const auto payload = opsToPayload(nlohmann::json::array());
    EXPECT_FALSE(participant_->onPrepare("", "coord", payload));
    EXPECT_FALSE(participant_->onPrepare("empty-coordinator", "", payload));
    EXPECT_FALSE(participant_->onCommit(""));
    EXPECT_FALSE(participant_->onAbort(""));
    EXPECT_FALSE(participant_->getTransactionState("").has_value());
    EXPECT_TRUE(locked_txns_.empty());
    EXPECT_TRUE(participant_->onHealthCheck().is_healthy);
}

TEST(TwoPhaseCommitParticipantRecoveryTest, MissingWALNeverVotesOrAcknowledgesAbort) {
    TwoPhaseCommitParticipant::Config config;
    config.fencing_manager = testFencingManager("shard-1");
    TwoPhaseCommitParticipant participant("shard-1", config);
    EXPECT_FALSE(participant.onHealthCheck().is_healthy);
    EXPECT_FALSE(participant.onPrepare(
        "no-wal-vote", "coord", opsToPayload(nlohmann::json::array())));
    EXPECT_FALSE(participant.onAbort("no-wal-abort"));
    EXPECT_FALSE(participant.getStatistics()["ready"].get<bool>());
}

TEST(TwoPhaseCommitParticipantRecoveryTest, MissingStorageCallbacksNeverVoteCommit) {
    for (int missing = 0; missing < 3; ++missing) {
        SCOPED_TRACE(missing);
        TwoPhaseCommitParticipant::Config config;
        config.wal_directory = temporaryWALDirectory();
        config.fencing_manager = testFencingManager("shard-1");

        int locks = 0;
        ValidateAndLockCallback validate =
            [&locks](const std::string&, const nlohmann::json&) {
                ++locks;
                return true;
            };
        ApplyOperationsCallback apply =
            [](const std::string&, const std::string&,
               const nlohmann::json&, int64_t) {
                return true;
            };
        ReleaseLockCallback release = [](const std::string&) {};
        if (missing == 0) validate = nullptr;
        if (missing == 1) apply = nullptr;
        if (missing == 2) release = nullptr;

        TwoPhaseCommitParticipant participant(
            "shard-1", config, validate, apply, release);
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
        EXPECT_FALSE(participant.getStatistics()["ready"].get<bool>());
        EXPECT_FALSE(participant.onPrepare(
            "missing-callback", "coord",
            opsToPayload(nlohmann::json::array({{{"key", "x"}}}))));
        EXPECT_FALSE(participant.onCommit("missing-callback"));
        EXPECT_FALSE(participant.getTransactionState("missing-callback").has_value());
        EXPECT_EQ(locks, 0);
    }
}

TEST(TwoPhaseCommitParticipantRecoveryTest, MissingLockCallbacksBlockPreparedRecovery) {
    TemporaryTransactionLog log("themis_missing_participant_recovery_locks");
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_manager = testFencingManager("shard-1");
    {
        TwoPhaseCommitParticipant participant(
            "shard-1", config,
            [](const std::string&, const nlohmann::json&) { return true; },
            [](const std::string&, const std::string&,
               const nlohmann::json&, int64_t) { return true; },
            [](const std::string&) {});
        ASSERT_TRUE(participant.onPrepare(
            "prepared", "coord", opsToPayload(nlohmann::json::array())));
    }
    const ApplyOperationsCallback apply =
        [](const std::string&, const std::string&,
           const nlohmann::json&, int64_t) { return true; };
    const ValidateAndLockCallback validate =
        [](const std::string&, const nlohmann::json&) { return true; };
    const ReleaseLockCallback release = [](const std::string&) {};
    EXPECT_THROW(
        TwoPhaseCommitParticipant("shard-1", config, nullptr, apply, release),
        std::runtime_error);
    EXPECT_THROW(
        TwoPhaseCommitParticipant("shard-1", config, validate, apply, nullptr),
        std::runtime_error);
    {
        TwoPhaseCommitParticipant participant(
            "shard-1", config, validate, nullptr, release);
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
        EXPECT_FALSE(participant.onCommitFromCoordinator(
            "prepared", "coord", 123456789));
        EXPECT_EQ(participant.getTransactionState("prepared"),
                  ParticipantTxnState::PREPARED);
        EXPECT_FALSE(participant.onAbort("prepared"));
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
    }
}

TEST(TwoPhaseCommitParticipantRecoveryTest, DurableDecisionSurvivesParticipantRestart) {
    const auto wal_directory = (std::filesystem::temp_directory_path() /
        ("themis_participant_recovery_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string();
    const std::string transaction_id = "participant-restart-commit";
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    config.fencing_manager = testFencingManager("shard-recovery");

    {
        TwoPhaseCommitParticipant participant(
            "shard-recovery", config, testValidateAndLock,
            testApplyOperations, testReleaseLocks);
        const auto payload = opsToPayload(nlohmann::json::array({
            {{"type", "insert"}, {"key", "recovery-key"}, {"value", "recovery-value"}}
        }), "shard-recovery", "coordinator");
        ASSERT_TRUE(participant.onPrepare(transaction_id, "coordinator", payload));
    }

    std::atomic<int> applied_count{0};
    std::atomic<int> restored_lock_count{0};
    {
        TwoPhaseCommitParticipant participant(
            "shard-recovery", config, [&restored_lock_count](
                const std::string&, const nlohmann::json&) {
                restored_lock_count.fetch_add(1, std::memory_order_relaxed);
                return true;
            },             [&applied_count](
                const std::string&, const std::string&,
                const nlohmann::json&, int64_t) {
                applied_count.fetch_add(1, std::memory_order_relaxed);
                return true;
            }, testReleaseLocks);
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
        EXPECT_EQ(participant.recoverFromWAL(), 1u);
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
        EXPECT_EQ(participant.getStatistics()["active_in_doubt"], 1u);
        EXPECT_EQ(participant.getTransactionState(transaction_id),
                  ParticipantTxnState::PREPARED);
        EXPECT_EQ(restored_lock_count.load(std::memory_order_relaxed), 1);
        const auto operations = nlohmann::json::array({
            {{"type", "insert"}, {"key", "recovery-key"}, {"value", "recovery-value"}}
        });
        EXPECT_FALSE(participant.onPrepare(
            transaction_id, "other", opsToPayload(operations, "shard-recovery", "other")));
        EXPECT_TRUE(participant.onPrepare(
            transaction_id, "coordinator",
            opsToPayload(operations, "shard-recovery", "coordinator")));
        EXPECT_FALSE(participant.onCommitFromCoordinator(transaction_id, "other"));
        EXPECT_FALSE(participant.onAbortFromCoordinator(transaction_id, "other"));
        ASSERT_TRUE(participant.onCommitFromCoordinator(
            transaction_id, "coordinator", 123456789));
        EXPECT_TRUE(participant.onHealthCheck().is_healthy);
        EXPECT_EQ(applied_count.load(std::memory_order_relaxed), 1);
    }

    {
        TwoPhaseCommitParticipant participant("shard-recovery", config);
        EXPECT_EQ(participant.recoverFromWAL(), 0u);
        EXPECT_EQ(participant.getTransactionState(transaction_id),
                  ParticipantTxnState::COMMITTED);
        EXPECT_EQ(applied_count.load(std::memory_order_relaxed), 1);
        EXPECT_FALSE(participant.onCommitFromCoordinator(transaction_id, "other"));
        EXPECT_FALSE(participant.onAbortFromCoordinator(transaction_id, "coordinator"));
        EXPECT_TRUE(participant.onCommitFromCoordinator(transaction_id, "coordinator"));
        EXPECT_EQ(applied_count.load(std::memory_order_relaxed), 1);
    }

    std::filesystem::remove_all(wal_directory);
}

TEST(TwoPhaseCommitParticipantRecoveryTest,
     FailedApplyPersistsCommitIntentAndRejectsConflictingRestartTimestamp) {
    TemporaryTransactionLog log("themis_participant_failed_apply_intent");
    const std::string directory = log.logPath().parent_path().string();
    const std::string transaction_id = "failed-apply-crash-window";
    const int64_t durable_timestamp = 123456789;
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory;
    config.fencing_manager = testFencingManager("shard-intent-recovery");

    std::atomic<int> apply_attempts{0};
    {
        TwoPhaseCommitParticipant participant(
            "shard-intent-recovery", config, testValidateAndLock,
            [&apply_attempts, durable_timestamp](
                const std::string& coordinator_id, const std::string&,
                const nlohmann::json&, int64_t ts) {
                EXPECT_EQ(coordinator_id, "coordinator");
                EXPECT_EQ(ts, durable_timestamp);
                ++apply_attempts;
                return false;
            },
            testReleaseLocks);
        ASSERT_TRUE(participant.onPrepare(
            transaction_id, "coordinator",
            opsToPayload(nlohmann::json::array(), "shard-intent-recovery",
                         "coordinator")));
        EXPECT_FALSE(participant.onCommitFromCoordinator(
            transaction_id, "coordinator", durable_timestamp));
        EXPECT_EQ(participant.getTransactionState(transaction_id),
                  ParticipantTxnState::PREPARED);
        EXPECT_FALSE(participant.onAbortFromCoordinator(
            transaction_id, "coordinator"));
    }
    EXPECT_EQ(apply_attempts.load(), 1);

    {
        TwoPhaseCommitParticipant recovered(
            "shard-intent-recovery", config, testValidateAndLock,
            [&apply_attempts, durable_timestamp](
                const std::string& coordinator_id, const std::string&,
                const nlohmann::json&, int64_t ts) {
                EXPECT_EQ(coordinator_id, "coordinator");
                EXPECT_EQ(ts, durable_timestamp);
                ++apply_attempts;
                return true;
            },
            testReleaseLocks);
        EXPECT_EQ(recovered.getTransactionState(transaction_id),
                  ParticipantTxnState::PREPARED);
        EXPECT_FALSE(recovered.onCommitFromCoordinator(
            transaction_id, "coordinator", durable_timestamp + 1));
        EXPECT_FALSE(recovered.onCommitFromCoordinator(
            transaction_id, "other-coordinator", durable_timestamp));
        EXPECT_EQ(apply_attempts.load(), 1);
        ASSERT_TRUE(recovered.onCommitFromCoordinator(
            transaction_id, "coordinator", durable_timestamp));
        EXPECT_EQ(apply_attempts.load(), 2);
        EXPECT_EQ(recovered.getTransactionState(transaction_id),
                  ParticipantTxnState::COMMITTED);
    }

    {
        TwoPhaseCommitParticipant restarted(
            "shard-intent-recovery", config, testValidateAndLock,
            [&apply_attempts](
                const std::string&, const std::string&,
                const nlohmann::json&, int64_t) {
                ++apply_attempts;
                return true;
            },
            testReleaseLocks);
        EXPECT_FALSE(restarted.onCommitFromCoordinator(
            transaction_id, "coordinator", durable_timestamp + 1));
        EXPECT_TRUE(restarted.onCommitFromCoordinator(
            transaction_id, "coordinator", durable_timestamp));
        EXPECT_EQ(apply_attempts.load(), 2);
    }
}

TEST(TwoPhaseCommitParticipantRecoveryTest,
     FailedApplyPersistsAndReusesAuthoritativeIntent) {
    TemporaryTransactionLog log("themis_participant_authoritative_failed_apply_intent");
    const std::string directory = log.logPath().parent_path().string();
    const std::string transaction_id = "local-failed-apply-crash-window";
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory;
    config.fencing_manager = testFencingManager("shard-local-intent");
    std::optional<int64_t> first_timestamp;
    {
        TwoPhaseCommitParticipant participant(
            "shard-local-intent", config, testValidateAndLock,
            [&first_timestamp](
                const std::string&, const std::string&,
                const nlohmann::json&, int64_t timestamp) {
                first_timestamp = timestamp;
                return false;
            },
            testReleaseLocks);
        ASSERT_TRUE(participant.onPrepare(
            transaction_id, "coord",
            opsToPayload(nlohmann::json::array(), "shard-local-intent", "coord")));
        EXPECT_FALSE(participant.onCommitFromCoordinator(
            transaction_id, "coord", 0));
        EXPECT_FALSE(first_timestamp.has_value());
        EXPECT_FALSE(participant.onCommitFromCoordinator(
            transaction_id, "coord", 123456789));
        ASSERT_TRUE(first_timestamp.has_value());
        EXPECT_FALSE(participant.onAbort(transaction_id));
    }

    int apply_attempts = 0;
    {
        TwoPhaseCommitParticipant recovered(
            "shard-local-intent", config, testValidateAndLock,
            [&](const std::string&, const std::string&,
                const nlohmann::json&, int64_t timestamp) {
                ++apply_attempts;
                EXPECT_EQ(timestamp, first_timestamp);
                return true;
            },
            testReleaseLocks);
        EXPECT_EQ(recovered.getTransactionState(transaction_id),
                  ParticipantTxnState::PREPARED);
        EXPECT_TRUE(recovered.onCommit(transaction_id));
        EXPECT_EQ(apply_attempts, 1);
    }

    {
        TwoPhaseCommitParticipant restarted(
            "shard-local-intent", config, testValidateAndLock,
            [](const std::string&, const std::string&,
               const nlohmann::json&, int64_t) {
                ADD_FAILURE() << "terminal replay unexpectedly reapplied storage";
                return true;
            },
            testReleaseLocks);
        EXPECT_TRUE(restarted.onCommit(transaction_id));
        EXPECT_FALSE(restarted.onAbort(transaction_id));
    }
}

TEST(TwoPhaseCommitParticipantRecoveryTest, AuthenticatedAbortBeforePreparePersistsIdentity) {
    TemporaryTransactionLog log("themis_participant_abort_before_prepare");
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    const std::string transaction_id = "abort-before-prepare";

    {
        TwoPhaseCommitParticipant participant("shard-abort-before-prepare", config);
        EXPECT_TRUE(participant.onAbortFromCoordinator(transaction_id, "coordinator"));
        EXPECT_EQ(participant.getTransactionState(transaction_id),
                  ParticipantTxnState::ABORTED);
        EXPECT_FALSE(participant.onAbortFromCoordinator(transaction_id, "other"));
    }

    {
        TwoPhaseCommitParticipant participant("shard-abort-before-prepare", config);
        EXPECT_EQ(participant.getTransactionState(transaction_id),
                  ParticipantTxnState::ABORTED);
        EXPECT_FALSE(participant.onAbortFromCoordinator(transaction_id, "other"));
        EXPECT_TRUE(participant.onAbortFromCoordinator(transaction_id, "coordinator"));
    }
}

TEST(TwoPhaseCommitParticipantRecoveryTest, RecoversPrepareOlderThanServingCache) {
    TemporaryTransactionLog log("themis_participant_full_replay");
    const auto wal_directory = log.logPath().parent_path().string();
    const std::string transaction_id = "old-prepared-transaction";

    WALManagerConfig wal_config;
    wal_config.wal_directory = wal_directory;
    wal_config.sync_on_write = false;
    {
        WALManager wal(wal_config);
        WALEntry prepare;
        prepare.type = WALEntryType::PREPARE_TX;
        prepare.transaction_id = transaction_id;
        prepare.data = {
            {"vote", true},
            {"operations", nlohmann::json::array({
                nlohmann::json{{"key", "old-prepared"}}
            })},
            {"fencing_token", {
                {"epoch", 1},
                {"issuer", "coordinator"},
                {"shard_id", "shard-full-replay"},
                {"issued_at_ms", 1}
            }}
        };
        ASSERT_GT(wal.append(prepare).offset, 0u);
        for (const auto& decision : {
                 std::make_pair("old-committed", WALEntryType::COMMIT_TX),
                 std::make_pair("old-aborted", WALEntryType::ABORT_TX)}) {
            WALEntry terminal;
            terminal.transaction_id = decision.first;
            terminal.type = decision.second;
            terminal.data = nlohmann::json::object();
            ASSERT_GT(wal.append(terminal).offset, 0u);
        }

        for (size_t i = 0; i < 10'000; ++i) {
            WALEntry checkpoint;
            checkpoint.type = WALEntryType::CHECKPOINT;
            checkpoint.data = {{"index", i}};
            ASSERT_GT(wal.append(checkpoint).offset, 0u);
        }
    }
    {
        WALManager bounded_wal(wal_config);
        EXPECT_FALSE(bounded_wal.read(LSN(1, 1)).has_value());
    }

    std::atomic<int> restored_lock_count{0};
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    config.fencing_manager = testFencingManager("shard-full-replay");
    TwoPhaseCommitParticipant participant(
        "shard-full-replay", config,
        [&restored_lock_count](const std::string& txn_id, const nlohmann::json&) {
            EXPECT_EQ(txn_id, "old-prepared-transaction");
            restored_lock_count.fetch_add(1, std::memory_order_relaxed);
            return true;
        }, testApplyOperations, testReleaseLocks);

    EXPECT_FALSE(participant.onHealthCheck().is_healthy);
    EXPECT_TRUE(participant.getStatistics()["recovery_complete"].get<bool>());
    EXPECT_EQ(participant.getTransactionState(transaction_id),
              ParticipantTxnState::PREPARED);
    EXPECT_EQ(participant.recoverFromWAL(), 1u);
    EXPECT_EQ(restored_lock_count.load(std::memory_order_relaxed), 1);
    EXPECT_FALSE(participant.onHealthCheck().is_healthy);
    EXPECT_TRUE(participant.getStatistics()["recovery_complete"].get<bool>());
    EXPECT_EQ(participant.getStatistics()["wal_recovery_status"], "complete");
    EXPECT_TRUE(participant.onCommit("old-committed"));
    EXPECT_FALSE(participant.onAbort("old-committed"));
    EXPECT_TRUE(participant.onAbort("old-aborted"));
    EXPECT_FALSE(participant.onCommit("old-aborted"));
}

TEST(TwoPhaseCommitParticipantRecoveryTest, ContradictoryTerminalWalBlocksStartup) {
    TemporaryTransactionLog log("themis_participant_contradictory_decisions");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        for (const auto type : {WALEntryType::COMMIT_TX, WALEntryType::ABORT_TX}) {
            WALEntry entry;
            entry.type = type;
            entry.transaction_id = "contradictory";
            entry.data = nlohmann::json::object();
            ASSERT_GT(wal.append(entry).offset, 0u);
        }
    }
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    EXPECT_THROW(TwoPhaseCommitParticipant("shard-contradiction", config),
                 std::runtime_error);
}

TEST(TwoPhaseCommitParticipantRecoveryTest, PreservesTruncatedTailRecoveryStatus) {
    TemporaryTransactionLog log("themis_participant_truncated_tail");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        WALEntry checkpoint;
        checkpoint.type = WALEntryType::CHECKPOINT;
        checkpoint.data = nlohmann::json::object();
        ASSERT_GT(wal.append(checkpoint).offset, 0u);
    }

    const auto segment_path = std::filesystem::path(wal_directory) /
        themis::WALStorage::segmentName(1);
    {
        std::ofstream segment(segment_path, std::ios::binary | std::ios::app);
        ASSERT_TRUE(segment.is_open());
        const char partial_header[] = {0x34, 0x12, static_cast<char>(0xAB)};
        segment.write(partial_header, sizeof(partial_header));
    }

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    config.fencing_manager = testFencingManager("shard-truncated-tail");
    TwoPhaseCommitParticipant participant(
        "shard-truncated-tail", config, testValidateAndLock,
        testApplyOperations, testReleaseLocks);

    EXPECT_TRUE(participant.onHealthCheck().is_healthy);
    EXPECT_EQ(participant.getStatistics()["wal_recovery_status"], "truncated_tail");
}

TEST(TwoPhaseCommitParticipantRecoveryTest,
     HistoricalCanonicalCheckpointIsRecoveryNeutral) {
    TemporaryTransactionLog log("themis_participant_checkpoint_recovery");
    const auto directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = directory;
        WALManager wal(wal_config);
        WALEntry checkpoint;
        checkpoint.type = WALEntryType::CHECKPOINT;
        checkpoint.data = {{"index", 1}};
        ASSERT_GT(wal.append(checkpoint).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = directory;
    config.fencing_manager = testFencingManager("shard-checkpoint");
    EXPECT_NO_THROW({
        TwoPhaseCommitParticipant participant(
            "shard-checkpoint", config,
            testValidateAndLock, testApplyOperations, testReleaseLocks);
        EXPECT_TRUE(participant.onHealthCheck().is_healthy);
        EXPECT_EQ(participant.recoverFromWAL(), 0u);
    });
}

TEST(TwoPhaseCommitParticipantRecoveryTest, FailedLockRestoreRollsBackPartialRestoration) {
    TemporaryTransactionLog log("themis_participant_failed_lock_restore");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        for (const auto* txn_id : {"a-restore", "z-fail"}) {
            WALEntry prepare;
            prepare.type = WALEntryType::PREPARE_TX;
            prepare.transaction_id = txn_id;
            prepare.data = {
                {"vote", true},
                {"operations", nlohmann::json::array()}
            };
            ASSERT_GT(wal.append(prepare).offset, 0u);
        }
    }

    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    config.fencing_manager = testFencingManager("shard-restore-failure");
    std::set<std::string> released_transactions;
    EXPECT_THROW(
        TwoPhaseCommitParticipant(
            "shard-restore-failure", config,
            [](const std::string& txn_id, const nlohmann::json&) {
                return txn_id != "z-fail";
            },
            nullptr,
            [&released_transactions](const std::string& txn_id) {
                released_transactions.insert(txn_id);
            }),
        std::runtime_error);
    EXPECT_EQ(released_transactions,
              (std::set<std::string>{"a-restore", "z-fail"}));
}

TEST_F(TwoPhaseCommitParticipantTest, MissingFencingTokenVotesAbortBeforeLocking) {
    const auto payload = nlohmann::json{{"operations", nlohmann::json::array()}}.dump();
    EXPECT_FALSE(participant_->onPrepare("txn-missing-token", "coord", payload));
    EXPECT_TRUE(locked_txns_.empty());
    EXPECT_EQ(participant_->getTransactionState("txn-missing-token"),
              ParticipantTxnState::ABORTED);
}

TEST_F(TwoPhaseCommitParticipantTest, WrongShardFencingTokenVotesAbort) {
    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "wrong-shard"}});
    EXPECT_FALSE(participant_->onPrepare(
        "txn-wrong-shard", "coord", makePayload(ops, false, "coord", "shard-2")));
}

TEST_F(TwoPhaseCommitParticipantTest, FutureFencingTokenVotesAbort) {
    nlohmann::json ops = nlohmann::json::array();
    auto payload = nlohmann::json::parse(makePayload(ops));
    payload["fencing_token"]["epoch"] = 2;
    EXPECT_FALSE(participant_->onPrepare("txn-future-token", "coord", payload.dump()));
}

TEST_F(TwoPhaseCommitParticipantTest, EpochBumpBetweenPrepareAndCommitBlocksApply) {
    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "stale-after-prepare"}});
    ASSERT_TRUE(participant_->onPrepare(
        "txn-stale-after-prepare", "coord", makePayload(ops)));

    static_cast<void>(fencing_manager_->bumpEpoch("test failover"));
    EXPECT_FALSE(participant_->onCommitFromCoordinator(
        "txn-stale-after-prepare", "coord", 123456789));
    EXPECT_TRUE(applied_ops_.empty());
}

TEST(TwoPhaseCommitParticipantFencingTest, MissingFencingManagerVotesAbort) {
    TwoPhaseCommitParticipant::Config cfg;
    cfg.wal_directory = temporaryWALDirectory();
    cfg.fencing_manager = nullptr;
    cfg.sync_wal_writes = false;
    TwoPhaseCommitParticipant participant("shard-1", cfg);
    nlohmann::json ops = nlohmann::json::array();
    EXPECT_FALSE(participant.onPrepare("txn-no-manager", "coord", opsToPayload(ops)));
}

// ─────────────────────────────────────────────────────────────────────────────
// Prepare failure → abort path
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, PrepareFailureVotesAbort) {
    const std::string txn = "txn-002";

    // Force the validate callback to return false
    nlohmann::json ops = nlohmann::json::object();
    ops["__force_abort"] = true;

    bool vote = participant_->onPrepare(txn, "coordinator",
                                        makePayload(ops, false, "coordinator"));
    EXPECT_FALSE(vote);

    auto state = participant_->getTransactionState(txn);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, ParticipantTxnState::ABORTED);
}

TEST_F(TwoPhaseCommitParticipantTest, ExplicitAbortAfterPrepare) {
    const std::string txn = "txn-003";

    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"type", "update"}, {"key", "k2"}});

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_TRUE(participant_->onAbort(txn));

    auto state = participant_->getTransactionState(txn);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, ParticipantTxnState::ABORTED);

    // Locks must be released on abort
    EXPECT_TRUE(released_txns_.count(txn) > 0);
    // Operations must NOT have been applied
    EXPECT_EQ(applied_ops_.count(txn), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// Idempotency
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, DuplicatePrepareIsIdempotent) {
    const std::string txn = "txn-004";
    nlohmann::json ops    = nlohmann::json::array();

    bool v1 = participant_->onPrepare(txn, "coord", makePayload(ops));
    bool v2 = participant_->onPrepare(txn, "coord", makePayload(ops));
    EXPECT_EQ(v1, v2);

    // State should still be PREPARED, not reset
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::PREPARED);
}

TEST_F(TwoPhaseCommitParticipantTest, DuplicatePrepareRejectsMismatchedTokenIssuer) {
    const std::string txn = "txn-duplicate-issuer";
    const nlohmann::json ops = nlohmann::json::array();

    ASSERT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));

    auto mismatched_payload = nlohmann::json::parse(makePayload(ops, false, "spoofed-coordinator"));
    EXPECT_FALSE(participant_->onPrepare(txn, "coord", mismatched_payload.dump()));
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::PREPARED);
}

TEST_F(TwoPhaseCommitParticipantTest, DuplicatePrepareRejectsDifferentCoordinatorOrOperations) {
    const std::string txn = "txn-duplicate-binding";
    const auto ops = nlohmann::json::array({{{"key", "original"}}});
    ASSERT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));

    EXPECT_FALSE(participant_->onPrepare(txn, "other", makePayload(ops, false, "other")));
    const auto changed_ops = nlohmann::json::array({{{"key", "different"}}});
    EXPECT_FALSE(participant_->onPrepare(txn, "coord", makePayload(changed_ops)));
    auto other_epoch = nlohmann::json::parse(makePayload(ops));
    other_epoch["fencing_token"]["epoch"] = 2;
    EXPECT_FALSE(participant_->onPrepare(txn, "coord", other_epoch.dump()));
    EXPECT_FALSE(participant_->onPrepare(txn, "coord", makePayload(ops, false, "coord", "other-shard")));
    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_FALSE(participant_->onCommitFromCoordinator(txn, "other"));
    EXPECT_FALSE(participant_->onAbortFromCoordinator(txn, "other"));
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::PREPARED);
    EXPECT_FALSE(participant_->onCommitFromCoordinator(txn, "coord"));
    ASSERT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_EQ(applied_ops_.at(txn), ops);
}

TEST_F(TwoPhaseCommitParticipantTest, DuplicateCommitIsIdempotent) {
    const std::string txn = "txn-005";
    nlohmann::json ops    = nlohmann::json::array();

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_FALSE(participant_->onCommit(txn));
    EXPECT_TRUE(locked_txns_.contains(txn));
    EXPECT_FALSE(released_txns_.contains(txn));
    EXPECT_FALSE(applied_ops_.contains(txn));
    EXPECT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_TRUE(participant_->onCommit(txn)); // persisted COMMIT is idempotent

    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
}

TEST_F(TwoPhaseCommitParticipantTest, TimestampedCommitPreservesDurableDecisionTimestamp) {
    const std::string txn = "txn-durable-timestamp";
    const auto ops = nlohmann::json::array({{{"key", "timestamped"}}});
    ASSERT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));

    EXPECT_FALSE(participant_->onCommitFromCoordinator(txn, "coord", 0));
    EXPECT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_EQ(applied_coordinators_.at(txn), "coord");
    EXPECT_EQ(applied_timestamps_.at(txn), 123456789);
    EXPECT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_EQ(applied_timestamps_.at(txn), 123456789);
    EXPECT_FALSE(participant_->onCommitFromCoordinator(
        txn, "coord", 987654321));
}

TEST_F(TwoPhaseCommitParticipantTest, DuplicateAbortIsIdempotent) {
    const std::string txn = "txn-006";
    nlohmann::json ops    = nlohmann::json::array();

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_TRUE(participant_->onAbort(txn));
    EXPECT_TRUE(participant_->onAbort(txn)); // second ABORT → idempotent

    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::ABORTED);
}

TEST_F(TwoPhaseCommitParticipantTest, ApplyCallbackUsesStoredPrepareCoordinatorIdentity) {
    const std::string txn = "txn-apply-stored-coordinator";
    ASSERT_TRUE(participant_->onPrepare(
        txn, "coord", makePayload(nlohmann::json::array())));

    EXPECT_FALSE(participant_->onCommitFromCoordinator(
        txn, "different-coordinator", 123456789));
    EXPECT_FALSE(applied_coordinators_.contains(txn));
    EXPECT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_EQ(applied_coordinators_.at(txn), "coord");
}

TEST_F(TwoPhaseCommitParticipantTest, AbortWithoutPrepareIsIdempotent) {
    // Abort a transaction that was never prepared (e.g. coordinator crash before prepare)
    const std::string txn = "txn-unknown";
    EXPECT_TRUE(participant_->onAbort(txn));
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::ABORTED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Invalid state transitions
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, CommitAfterAbortFails) {
    const std::string txn = "txn-007";
    nlohmann::json ops    = nlohmann::json::array();

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_TRUE(participant_->onAbort(txn));

    // COMMIT after ABORT must fail
    EXPECT_FALSE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
}

TEST_F(TwoPhaseCommitParticipantTest, AbortAfterCommitFails) {
    const std::string txn = "txn-008";
    nlohmann::json ops    = nlohmann::json::array();

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));

    // ABORT after COMMIT must fail
    EXPECT_FALSE(participant_->onAbort(txn));
}

// ─────────────────────────────────────────────────────────────────────────────
// Prepare timeout / blocking in-doubt resolution
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, TimedOutPreparedTransactionRetainsLocksUntilCommit) {
    const std::string txn = "txn-timeout";
    nlohmann::json ops    = nlohmann::json::array();

    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::PREPARED);

    // Wait longer than prepare_timeout (200 ms)
    std::this_thread::sleep_for(std::chrono::milliseconds(250));

    EXPECT_FALSE(participant_->onHealthCheck().is_healthy);
    EXPECT_EQ(participant_->abortTimedOutTransactions(), 0u);
    EXPECT_EQ(participant_->abortTimedOutTransactions(), 0u);
    EXPECT_EQ(participant_->getTransactionState(txn), ParticipantTxnState::PREPARED);
    EXPECT_EQ(released_txns_.count(txn), 0u);
    EXPECT_EQ(participant_->getStatistics()["total_timeouts"], 1u);
    EXPECT_EQ(participant_->getStatistics()["total_aborts"], 0u);
    EXPECT_EQ(participant_->getStatistics()["recovery_status"], "blocked");
    EXPECT_FALSE(participant_->onPrepare("new-transaction", "coord", makePayload(ops)));
    EXPECT_TRUE(participant_->onPrepare(txn, "coord", makePayload(ops)));

    ASSERT_TRUE(participant_->onCommitFromCoordinator(
        txn, "coord", 123456789));
    EXPECT_TRUE(participant_->onCommit(txn));
    EXPECT_FALSE(participant_->onAbort(txn));
    EXPECT_EQ(released_txns_.count(txn), 1u);
    EXPECT_TRUE(participant_->onHealthCheck().is_healthy);
    EXPECT_EQ(participant_->getStatistics()["active_in_doubt"], 0u);
}

TEST(TwoPhaseCommitParticipantRecoveryTest, TimedOutPrepareNeverWritesAbortAcrossRestart) {
    TemporaryTransactionLog log("themis_participant_timeout_recovery");
    const auto wal_directory = log.logPath().parent_path().string();
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = wal_directory;
    config.prepare_timeout = std::chrono::milliseconds(0);
    config.fencing_manager = testFencingManager("shard-timeout");
    const auto payload = opsToPayload(nlohmann::json::array(),
                                      "shard-timeout", "coordinator");
    size_t releases = 0;
    {
        TwoPhaseCommitParticipant participant(
            "shard-timeout", config, testValidateAndLock, testApplyOperations,
            [&releases](const std::string&) { ++releases; });
        ASSERT_TRUE(participant.onPrepare("timeout-restart", "coordinator", payload));
        EXPECT_EQ(participant.abortTimedOutTransactions(), 0u);
        EXPECT_EQ(releases, 0u);
    }
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        const auto entries = wal.readRange(wal.getOldestLSN());
        ASSERT_FALSE(entries.empty());
        EXPECT_TRUE(std::none_of(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.type == WALEntryType::ABORT_TX;
        }));
    }
    {
        TwoPhaseCommitParticipant participant(
            "shard-timeout", config,
            testValidateAndLock, testApplyOperations,
            [&releases](const std::string&) { ++releases; });
        EXPECT_FALSE(participant.onHealthCheck().is_healthy);
        EXPECT_EQ(participant.abortTimedOutTransactions(), 0u);
        EXPECT_EQ(releases, 0u);
        ASSERT_TRUE(participant.onAbort("timeout-restart"));
        EXPECT_TRUE(participant.onAbort("timeout-restart"));
        EXPECT_FALSE(participant.onCommit("timeout-restart"));
        EXPECT_EQ(releases, 1u);
        EXPECT_TRUE(participant.onHealthCheck().is_healthy);
    }
    {
        TwoPhaseCommitParticipant participant(
            "shard-timeout", config, testValidateAndLock,
            testApplyOperations, testReleaseLocks);
        EXPECT_EQ(participant.getTransactionState("timeout-restart"),
                  ParticipantTxnState::ABORTED);
        EXPECT_TRUE(participant.onHealthCheck().is_healthy);
    }
}

TEST_F(TwoPhaseCommitParticipantTest, OrdinaryPrepareDoesNotBlockReadiness) {
    ASSERT_TRUE(participant_->onPrepare("live", "coord",
                                      makePayload(nlohmann::json::array())));
    EXPECT_TRUE(participant_->onHealthCheck().is_healthy);
    EXPECT_EQ(participant_->getStatistics()["active_in_doubt"], 0u);
    EXPECT_EQ(participant_->abortTimedOutTransactions(), 0u);
    EXPECT_EQ(participant_->getStatistics()["total_timeouts"], 0u);
    EXPECT_EQ(released_txns_.count("live"), 0u);
}

TEST(TwoPhaseCommitParticipantRecoveryTest, FailedApplyBlocksNewWorkButAllowsDecisionRetry) {
    bool accept_apply = false;
    TwoPhaseCommitParticipant::Config config;
    config.wal_directory = temporaryWALDirectory();
    config.fencing_manager = testFencingManager("shard-retry");
    TwoPhaseCommitParticipant participant(
        "shard-retry", config, testValidateAndLock,
        [&accept_apply](const std::string&, const std::string&,
                        const nlohmann::json&, int64_t) {
            return accept_apply;
        }, testReleaseLocks);
    const auto payload = opsToPayload(nlohmann::json::array(), "shard-retry", "coord");
    ASSERT_TRUE(participant.onPrepare("retry", "coord", payload));
    EXPECT_FALSE(participant.onCommit("retry"));
    EXPECT_FALSE(participant.onHealthCheck().is_healthy);
    EXPECT_FALSE(participant.onPrepare("new", "coord", payload));
    EXPECT_EQ(participant.getTransactionState("retry"), ParticipantTxnState::PREPARED);
    accept_apply = true;
    EXPECT_TRUE(participant.onCommitFromCoordinator(
        "retry", "coord", 123456789));
    EXPECT_TRUE(participant.onHealthCheck().is_healthy);
}

// ─────────────────────────────────────────────────────────────────────────────
// Statistics
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, StatisticsAreAccurate) {
    nlohmann::json ops = nlohmann::json::array();

    // 2 commits
    participant_->onPrepare("s1", "c", makePayload(ops, false, "c"));
    participant_->onCommitFromCoordinator("s1", "c", 123456789);
    participant_->onPrepare("s2", "c", makePayload(ops, false, "c"));
    participant_->onCommitFromCoordinator("s2", "c", 123456789);

    // 1 abort
    participant_->onPrepare("s3", "c", makePayload(ops, false, "c"));
    participant_->onAbort("s3");

    auto stats = participant_->getStatistics();
    EXPECT_EQ(stats["total_prepares"].get<int>(), 3);
    EXPECT_EQ(stats["total_commits"].get<int>(),  2);
    EXPECT_EQ(stats["total_aborts"].get<int>(),   1);
}

// ─────────────────────────────────────────────────────────────────────────────
// Coordinator failure recovery – in-doubt transactions
// ─────────────────────────────────────────────────────────────────────────────

/**
 * Simulates a coordinator that prepares multiple participants but
 * crashes before sending the COMMIT.  On restart the participants still
 * hold their votes.  The test verifies that:
 *  - Participants remember in-doubt state
 *  - A new coordinator can finish the commit
 */
TEST_F(TwoPhaseCommitParticipantTest, CoordinatorCrashRecovery) {
    // --- Three mock participants (simulate three shards) ---
    auto make_participant = [](const std::string& id) {
        TwoPhaseCommitParticipant::Config cfg;
        cfg.wal_directory   = temporaryWALDirectory();
        cfg.sync_wal_writes = false;
        cfg.fencing_manager = testFencingManager(id);
        return std::make_unique<TwoPhaseCommitParticipant>(
            id, cfg, testValidateAndLock, testApplyOperations, testReleaseLocks);
    };

    auto p1 = make_participant("shard-A");
    auto p2 = make_participant("shard-B");
    auto p3 = make_participant("shard-C");

    const std::string txn   = "txn-crash-recovery";
    nlohmann::json    ops   = nlohmann::json::array();
    ops.push_back({{"key", "x"}});

    // Phase 1 – coordinator prepares all participants, then crashes
    EXPECT_TRUE(p1->onPrepare(txn, "coord", opsToPayload(ops, "shard-A")));
    EXPECT_TRUE(p2->onPrepare(txn, "coord", opsToPayload(ops, "shard-B")));
    EXPECT_TRUE(p3->onPrepare(txn, "coord", opsToPayload(ops, "shard-C")));

    // All participants are in PREPARED state
    EXPECT_EQ(p1->getTransactionState(txn), ParticipantTxnState::PREPARED);
    EXPECT_EQ(p2->getTransactionState(txn), ParticipantTxnState::PREPARED);
    EXPECT_EQ(p3->getTransactionState(txn), ParticipantTxnState::PREPARED);

    // --- Coordinator "crashes" here ---

    // Phase 2 – new coordinator reads WAL, sees all prepared, re-sends COMMIT
    EXPECT_TRUE(p1->onCommitFromCoordinator(txn, "coord", 123456789));
    EXPECT_TRUE(p2->onCommitFromCoordinator(txn, "coord", 123456789));
    EXPECT_TRUE(p3->onCommitFromCoordinator(txn, "coord", 123456789));

    EXPECT_EQ(p1->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p2->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p3->getTransactionState(txn), ParticipantTxnState::COMMITTED);
}

/**
 * Simulates coordinator crash after partial commit: shard-A committed,
 * shard-B and shard-C are still PREPARED.  New coordinator must complete
 * the commit on remaining shards (idempotent on shard-A).
 */
TEST_F(TwoPhaseCommitParticipantTest, PartialCommitRecovery) {
    auto make_participant = [](const std::string& id) {
        TwoPhaseCommitParticipant::Config cfg;
        cfg.wal_directory   = temporaryWALDirectory();
        cfg.sync_wal_writes = false;
        cfg.fencing_manager = testFencingManager(id);
        return std::make_unique<TwoPhaseCommitParticipant>(
            id, cfg, testValidateAndLock, testApplyOperations, testReleaseLocks);
    };

    auto pA = make_participant("shard-A");
    auto pB = make_participant("shard-B");
    auto pC = make_participant("shard-C");

    const std::string txn  = "txn-partial";
    nlohmann::json    ops  = nlohmann::json::array();
    ops.push_back({{"key", "y"}});
    // All prepare
    EXPECT_TRUE(pA->onPrepare(txn, "coord", opsToPayload(ops, "shard-A")));
    EXPECT_TRUE(pB->onPrepare(txn, "coord", opsToPayload(ops, "shard-B")));
    EXPECT_TRUE(pC->onPrepare(txn, "coord", opsToPayload(ops, "shard-C")));

    // Coordinator commits A, then crashes
    EXPECT_TRUE(pA->onCommitFromCoordinator(txn, "coord", 123456789));
    EXPECT_EQ(pA->getTransactionState(txn), ParticipantTxnState::COMMITTED);

    // New coordinator re-sends COMMIT to all (idempotent on A)
    EXPECT_TRUE(pA->onCommit(txn));  // idempotent
    EXPECT_TRUE(pB->onCommitFromCoordinator(txn, "coord", 123456789));
    EXPECT_TRUE(pC->onCommitFromCoordinator(txn, "coord", 123456789));

    EXPECT_EQ(pA->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(pB->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(pC->getTransactionState(txn), ParticipantTxnState::COMMITTED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concurrent transactions
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, ConcurrentTransactionsAreSafe) {
    constexpr int N = 20;
    std::atomic<int> commits{0};
    std::atomic<int> aborts{0};

    std::vector<std::thread> threads = {};

    for (int i = 0; i < N; ++i) {
        threads.emplace_back([this, i, &commits, &aborts]() {
            const std::string txn = "concurrent-" + std::to_string(i);
            nlohmann::json ops    = nlohmann::json::array();
            ops.push_back({{"key", txn}});
            const std::string payload = opsToPayload(ops);

            bool vote = participant_->onPrepare(txn, "coord", payload);
            if (vote) {
                if (participant_->onCommitFromCoordinator(
                        txn, "coord", 123456789)) {
                  ++commits;
                }
            } else {
                participant_->onAbort(txn);
                ++aborts;
            }
        });
    }

    for (auto& t : threads) {
      t.join();
    }

    EXPECT_EQ(commits.load() + aborts.load(), N);
    // All transactions were decided (none left PREPARED)
    auto stats = participant_->getStatistics();
    EXPECT_EQ(stats["active_prepared"].get<int>(), 0);
}

// ─────────────────────────────────────────────────────────────────────────────
// Health check
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitParticipantTest, HealthCheckReturnsHealthy) {
    auto info = participant_->onHealthCheck();
    EXPECT_TRUE(info.is_healthy);
}

// =============================================================================
// TwoPhaseCommitCoordinator tests
// =============================================================================

#include "sharding/two_phase_commit_coordinator.h"

using namespace themis::sharding;

static_assert(static_cast<int>(CoordinatorTxnState::COMMIT_DECIDED) == 2);
static_assert(static_cast<int>(CoordinatorTxnState::ABORT_DECIDED) == 3);
static_assert(static_cast<int>(CoordinatorTxnState::COMPLETED) == 4);
static_assert(static_cast<int>(CoordinatorTxnState::FAILED) == 5);

// Coordinator protocol tests use explicit no-op participant callbacks.
static std::unique_ptr<TwoPhaseCommitParticipant>
makeParticipant(const std::string& id) {
    TwoPhaseCommitParticipant::Config cfg;
    cfg.wal_directory   = temporaryWALDirectory();
    cfg.sync_wal_writes = false;
    cfg.fencing_manager = testFencingManager(id);
    return std::make_unique<TwoPhaseCommitParticipant>(
        id, cfg, testValidateAndLock, testApplyOperations, testReleaseLocks);
}

class TwoPhaseCommitCoordinatorTest : public ::testing::Test {
protected:
    void SetUp() override {
        TwoPhaseCommitCoordinator::Config cfg;
        cfg.wal_directory   = wal_log_.logPath().parent_path().string();
        cfg.sync_wal_writes = false;
        cfg.fencing_token_provider = testTokenProvider("coord-test");
        cfg.commit_timestamp_provider = [](const std::string&) {
            return std::optional<int64_t>{123456789};
        };

        coord_ = std::make_unique<TwoPhaseCommitCoordinator>("coord-test", cfg);

        p1_ = makeParticipant("shard-1");
        p2_ = makeParticipant("shard-2");
        p3_ = makeParticipant("shard-3");

        coord_->registerParticipant("shard-1", p1_.get());
        coord_->registerParticipant("shard-2", p2_.get());
        coord_->registerParticipant("shard-3", p3_.get());
    }

    void TearDown() override {
        coord_.reset();
        p1_.reset(); p2_.reset(); p3_.reset();
    }

    TemporaryTransactionLog wal_log_{"themis_canonical_2pc"};
    std::unique_ptr<TwoPhaseCommitCoordinator> coord_;
    std::unique_ptr<TwoPhaseCommitParticipant> p1_, p2_, p3_;
};

namespace {

constexpr std::string_view kRaft2PCDecisionPrefix = "themisdb.2pc.decision.v1:";

TEST(RaftTwoPhaseCommitTimestampTest, CommittedLogReplayChecksTimestamp) {
    using json = nlohmann::json;
    struct Case { json value; bool valid; };
    const std::vector<Case> cases = {
        {nullptr, true}, {1, true}, {(std::numeric_limits<int64_t>::max)(), true},
        {0, false}, {-1, false}, {true, false}, {"12", false}, {12.75, false},
        {uint64_t{(std::numeric_limits<int64_t>::max)()} + 1, false},
        {(std::numeric_limits<uint64_t>::max)(), false}
    };
    for (const auto& test : cases) {
        SCOPED_TRACE(test.value.dump());
        TemporaryTransactionLog log("2pc_timestamp_raft_log");
        themisdb::sharding::RaftConsensus::Config cfg;
        cfg.raft_config.node_id = "coord";
        cfg.raft_config.cluster_members = {"coord"};
        cfg.raft_config.persistence_path =
            (log.logPath().parent_path() / "raft.journal").string();
        cfg.enable_partition_detection = false;
        const json payload = {
            {"schema", "themisdb.2pc.decision.v1"}, {"raft_group_id", "group"},
            {"coordinator_id", "coord"}, {"transaction_id", "txn"},
            {"decision", "commit"}, {"commit_timestamp_ns", test.value}
        };
        {
            auto raft = std::make_shared<themisdb::sharding::RaftConsensus>(cfg);
            raft->getRaftState().becomeCandidate();
            raft->getRaftState().becomeLeader();
            ASSERT_TRUE(raft->proposeWithIndex(
                std::string(kRaft2PCDecisionPrefix) + payload.dump()).has_value());
        }
        auto raft = std::make_shared<themisdb::sharding::RaftConsensus>(cfg);
        raft->getRaftState().becomeCandidate();
        raft->getRaftState().becomeLeader();
        RaftTwoPhaseCommitDecisionStore store(raft, "group");
        if (!test.valid) {
            EXPECT_THROW((void)store.lookup()("coord", "txn"), std::runtime_error);
        } else {
            const auto decision = store.lookup()("coord", "txn");
            ASSERT_TRUE(decision.has_value());
            EXPECT_TRUE(decision->commit);
            if (test.value.is_null()) {
                EXPECT_FALSE(decision->commit_timestamp_ns);
            } else {
                ASSERT_TRUE(decision->commit_timestamp_ns);
                EXPECT_EQ(*decision->commit_timestamp_ns, test.value.get<int64_t>());
            }
        }
    }
}

TEST(RaftTwoPhaseCommitTimestampTest, SnapshotRestoreChecksTimestamp) {
    using json = nlohmann::json;
    TemporaryTransactionLog log("2pc_timestamp_raft_snapshot");
    themisdb::sharding::RaftConsensus::Config cfg;
    cfg.raft_config.node_id = "coord";
    cfg.raft_config.cluster_members = {"coord"};
    cfg.raft_config.persistence_path =
        (log.logPath().parent_path() / "raft.journal").string();
    cfg.enable_partition_detection = false;
    auto raft = std::make_shared<themisdb::sharding::RaftConsensus>(cfg);
    raft->getRaftState().becomeCandidate();
    raft->getRaftState().becomeLeader();
    const auto index = raft->proposeWithIndex("snapshot-anchor");
    ASSERT_TRUE(index.has_value());
    const auto boundary = raft->getRaftState().getLog().getEntry(*index);
    ASSERT_TRUE(boundary.has_value());
    themisdb::sharding::RaftSnapshotManager::Config snapshot_cfg;
    snapshot_cfg.snapshot_directory =
        (log.logPath().parent_path() / "snapshots").string();
    themisdb::sharding::RaftSnapshotManager manager(snapshot_cfg);
    ASSERT_TRUE(manager.createAndInstall(
        raft->getRaftState(), *index, boundary->term, {'a'}));
    auto payloadFor = [&](const json& value, const char* decision = "commit") {
        const json payload = {
            {"schema", "themisdb.2pc.decision-state.v1"},
            {"raft_group_id", "group"}, {"snapshot_index", *index},
            {"snapshot_term", boundary->term},
            {"decisions", json::array({{
                {"coordinator_id", "coord"}, {"transaction_id", "txn"},
                {"decision", decision}, {"commit_timestamp_ns", value}
            }})}
        };
        const auto text = payload.dump();
        return std::vector<uint8_t>(text.begin(), text.end());
    };
    RaftTwoPhaseCommitDecisionStore invalid_store(raft, "group");
    EXPECT_THROW(invalid_store.restoreSnapshotState(
        *index, boundary->term, payloadFor(1, "abort")), std::runtime_error);
    for (const auto& value : std::vector<json>{
             0, -1, true, "12", 12.75,
             uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
             (std::numeric_limits<uint64_t>::max)()}) {
        SCOPED_TRACE(value.dump());
        EXPECT_THROW(invalid_store.restoreSnapshotState(
            *index, boundary->term, payloadFor(value)), std::runtime_error);
    }
    for (const auto& value : std::vector<json>{
             nullptr, 1, (std::numeric_limits<int64_t>::max)()}) {
        SCOPED_TRACE(value.dump());
        RaftTwoPhaseCommitDecisionStore store(raft, "group");
        ASSERT_NO_THROW(store.restoreSnapshotState(
            *index, boundary->term, payloadFor(value)));
        const auto decision = store.lookup()("coord", "txn");
        ASSERT_TRUE(decision.has_value());
        if (value.is_null()) {
            EXPECT_FALSE(decision->commit_timestamp_ns);
        } else {
            ASSERT_TRUE(decision->commit_timestamp_ns);
            EXPECT_EQ(*decision->commit_timestamp_ns, value.get<int64_t>());
        }
    }
    RaftTwoPhaseCommitDecisionStore abort_store(raft, "group");
    ASSERT_NO_THROW(abort_store.restoreSnapshotState(
        *index, boundary->term, payloadFor(nullptr, "abort")));
    const auto abort = abort_store.lookup()("coord", "txn");
    ASSERT_TRUE(abort.has_value());
    EXPECT_FALSE(abort->commit);
    EXPECT_FALSE(abort->commit_timestamp_ns);
}

} // namespace

TEST(RaftTwoPhaseCommitAuthorityTest, MultiVoterAuthorityFailsClosedAcrossRealMajorityAndTermChange) {
    using namespace themisdb::sharding;
    TemporaryTransactionLog storage("themis_2pc_authority_multivoter");
    const auto directory = storage.logPath().parent_path();
    RaftConsensus::Config config;
    config.raft_config.cluster_members = {"n1", "n2", "n3"};
    config.raft_config.node_id = "n1";
    config.raft_config.persistence_path = (directory / "n1.journal").string();
    config.max_consecutive_failures = 1;
    auto old_leader = std::make_shared<RaftConsensus>(config);
    config.raft_config.node_id = "n2";
    config.raft_config.persistence_path = (directory / "n2.journal").string();
    auto new_leader = std::make_shared<RaftConsensus>(config);
    config.raft_config.node_id = "n3";
    config.raft_config.persistence_path = (directory / "n3.journal").string();
    RaftState third(config.raft_config);

    auto elect_with_peer = [](RaftState& candidate, RaftState& voter) {
        candidate.startElection();
        const VoteRequest request{
            candidate.getNodeId(), candidate.getCurrentTerm(),
            candidate.getLog().getLastLogIndex(), candidate.getLog().getLastLogTerm()};
        const auto vote = voter.handleVoteRequest(request);
        EXPECT_TRUE(vote.vote_granted);
        EXPECT_EQ(vote.term, request.term);
        candidate.receiveVote(vote.voter_id, vote.vote_granted, request.term);
        EXPECT_TRUE(candidate.isLeader());
    };
    auto command = [](const std::string& transaction, int64_t timestamp) {
        const nlohmann::json payload = {
            {"schema", "themisdb.2pc.decision.v1"},
            {"raft_group_id", "group"},
            {"coordinator_id", "coord"},
            {"transaction_id", transaction},
            {"decision", "commit"},
            {"commit_timestamp_ns", timestamp}
        };
        return std::string(kRaft2PCDecisionPrefix) + payload.dump();
    };

    elect_with_peer(old_leader->getRaftState(), new_leader->getRaftState());
    ASSERT_TRUE(old_leader->isLeader());
    old_leader->setReplicationCallback(
        [&](const std::string& peer, const AppendEntriesRequest& request) {
            if (peer != "n2") {
                throw std::runtime_error("peer disconnected");
            }
            return new_leader->getRaftState().handleAppendEntries(request);
        });
    ASSERT_EQ(old_leader->proposeWithIndex(command("first", 1)), 1u);
    ASSERT_EQ(new_leader->getRaftState().getLog().getLastLogIndex(), 1u);
    AppendEntriesRequest heartbeat;
    heartbeat.term = old_leader->getCurrentTerm();
    heartbeat.leader_id = "n1";
    heartbeat.prev_log_index = 1;
    heartbeat.prev_log_term = heartbeat.term;
    heartbeat.leader_commit = 1;
    const auto committed = new_leader->getRaftState().handleAppendEntries(heartbeat);
    ASSERT_TRUE(committed.success);
    ASSERT_EQ(new_leader->getRaftState().getLog().getCommitIndex(), 1u);
    old_leader->receiveAppendEntriesResponse("n2", committed);

    // Isolate n1 and elect n2 using n3's actual durable vote.
    old_leader->setReplicationCallback(
        [](const std::string&, const AppendEntriesRequest&) -> AppendEntriesResponse {
            throw std::runtime_error("partitioned");
        });
    elect_with_peer(new_leader->getRaftState(), third);
    ASSERT_TRUE(new_leader->isLeader());
    new_leader->setReplicationCallback(
        [&](const std::string& peer, const AppendEntriesRequest& request) {
            if (peer != "n3") {
                throw std::runtime_error("peer disconnected");
            }
            return third.handleAppendEntries(request);
        });
    ASSERT_EQ(new_leader->proposeWithIndex(command("second", 2)), 2u);
    ASSERT_EQ(third.getLog().getLastLogIndex(), 2u);
    ASSERT_EQ(new_leader->getRaftState().getLog().getCommitIndex(), 2u);
    ASSERT_GT(new_leader->getCurrentTerm(), old_leader->getCurrentTerm());
    ASSERT_TRUE(old_leader->isLeader());
    ASSERT_TRUE(old_leader->hasQuorum()); // Deliberately stale health estimate.

    RaftTwoPhaseCommitDecisionStore old_store(old_leader, "group");
    RaftTwoPhaseCommitDecisionStore new_store(new_leader, "group");
    EXPECT_THROW((void)old_store.lookup()("coord", "second"), std::runtime_error);
    EXPECT_THROW((void)old_store.writer()("coord", "first", {true, 1}), std::runtime_error);
    EXPECT_THROW((void)old_store.writer()("coord", "new", {true, 3}), std::runtime_error);
    EXPECT_EQ(old_leader->getRaftState().getLog().getLastLogIndex(), 1u);
    EXPECT_THROW((void)new_store.lookup()("coord", "second"), std::runtime_error);
    EXPECT_THROW((void)new_store.writer()("coord", "second", {true, 2}), std::runtime_error);
    EXPECT_THROW((void)old_store.captureSnapshotState(1, heartbeat.term), std::runtime_error);

    RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory = (directory / "snapshots").string();
    RaftSnapshotManager snapshots(snapshot_config);
    EXPECT_THROW((void)old_store.createAndInstallSnapshot(
        snapshots, 1, heartbeat.term, {'d', 'b'}), std::runtime_error);
    EXPECT_EQ(old_leader->getRaftState().getSnapshotIndex(), 0u);
    EXPECT_FALSE(snapshots.loadSnapshot(1).has_value());

    old_leader->receiveAppendEntriesResponse(
        "n2", AppendEntriesResponse{old_leader->getCurrentTerm(), false, 0});
    old_leader->receiveAppendEntriesResponse(
        "n3", AppendEntriesResponse{old_leader->getCurrentTerm(), false, 0});
    ASSERT_FALSE(old_leader->hasQuorum());
    EXPECT_THROW((void)old_store.lookup()("coord", "second"), std::runtime_error);
    old_leader->removeReplicaNode("n2");
    old_leader->addReplicaNode("n2");
    ASSERT_TRUE(old_leader->hasQuorum());
    EXPECT_THROW((void)old_store.lookup()("coord", "second"), std::runtime_error);

    old_leader->receiveAppendEntriesResponse(
        "n2", AppendEntriesResponse{new_leader->getCurrentTerm(), false, 0});
    EXPECT_FALSE(old_leader->isLeader());
    EXPECT_THROW((void)old_store.lookup()("coord", "second"), std::runtime_error);
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       RecoveryReconcilesQuorumDecisionCommittedBeforeLocalWalDecision) {
    TemporaryTransactionLog coordinator_log("themis_2pc_raft_reconcile");
    TemporaryTransactionLog raft_log("themis_2pc_raft_journal");
    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-test";
    raft_config.raft_config.cluster_members = {"coord-test"};
    raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;

    {
        auto consensus = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
        auto& state = consensus->getRaftState();
        state.becomeCandidate();
        state.becomeLeader();

        auto decision_store =
            std::make_shared<RaftTwoPhaseCommitDecisionStore>(
                consensus, "coord-test-raft-group");
        TwoPhaseCommitCoordinator::Config config;
        config.wal_directory = coordinator_log.logPath().parent_path().string();
        config.sync_wal_writes = true;
        config.fencing_token_provider = testTokenProvider("coord-test");
        config.commit_timestamp_provider = [](const std::string&) {
            return std::optional<int64_t>{123456789};
        };
        config.decision_writer = decision_store->writer();
        config.decision_lookup = decision_store->lookup();
        TwoPhaseCommitCoordinator coordinator("coord-test", config);
        coordinator.registerParticipant("shard-1", p1_.get());
        coordinator.registerParticipant("shard-2", p2_.get());
        coordinator.registerParticipant("shard-3", p3_.get());

        auto shard_operations = nlohmann::json::array();
        shard_operations.push_back({{"key", "raft-reconcile"}});
        const std::map<std::string, nlohmann::json> operations = {
            {"shard-1", shard_operations},
            {"shard-2", shard_operations},
            {"shard-3", shard_operations}
        };
        ASSERT_TRUE(coordinator.prepare("txn-raft-reconcile", operations));

        const auto writer = decision_store->writer();
        ASSERT_TRUE(writer(
            "coord-test", "txn-raft-reconcile",
            TwoPhaseCommitDecision{true, 123456789}));
        const auto last_index =
            consensus->getRaftState().getLog().getLastLogIndex();
        EXPECT_TRUE(writer(
            "coord-test", "txn-raft-reconcile",
            TwoPhaseCommitDecision{true, 123456789}));
        EXPECT_FALSE(writer(
            "coord-test", "txn-raft-reconcile",
            TwoPhaseCommitDecision{false, std::nullopt}));
        EXPECT_EQ(consensus->getRaftState().getLog().getLastLogIndex(), last_index);
    }

    auto recovered_consensus =
        std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    recovered_consensus->getRaftState().becomeCandidate();
    recovered_consensus->getRaftState().becomeLeader();
    auto recovered_decision_store =
        std::make_shared<RaftTwoPhaseCommitDecisionStore>(
            recovered_consensus, "coord-test-raft-group");
    TwoPhaseCommitCoordinator::Config recovered_config;
    recovered_config.wal_directory = coordinator_log.logPath().parent_path().string();
    recovered_config.sync_wal_writes = true;
    recovered_config.fencing_token_provider = testTokenProvider("coord-test");
    recovered_config.decision_writer = recovered_decision_store->writer();
    recovered_config.decision_lookup = recovered_decision_store->lookup();

    TwoPhaseCommitCoordinator recovered("coord-test", recovered_config);
    recovered.registerParticipant("shard-1", p1_.get());
    recovered.registerParticipant("shard-2", p2_.get());
    recovered.registerParticipant("shard-3", p3_.get());
    EXPECT_EQ(recovered.recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(recovered.getTransactionState("txn-raft-reconcile"),
              CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(p1_->getTransactionState("txn-raft-reconcile"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p2_->getTransactionState("txn-raft-reconcile"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p3_->getTransactionState("txn-raft-reconcile"),
              ParticipantTxnState::COMMITTED);
    const auto recovered_record = recovered.getTransactionRecord("txn-raft-reconcile");
    ASSERT_TRUE(recovered_record.has_value());
    ASSERT_TRUE(recovered_record->commit_timestamp_ns.has_value());
    EXPECT_EQ(*recovered_record->commit_timestamp_ns, 123456789);
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       RetainedUncommittedRaftDecisionBlocksConflictingDecision) {
    TemporaryTransactionLog raft_log("themis_2pc_raft_retained_tail");
    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-test";
    raft_config.raft_config.cluster_members = {"coord-test"};
    raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;

    const nlohmann::json payload = {
        {"schema", "themisdb.2pc.decision.v1"},
        {"raft_group_id", "coord-test-raft-group"},
        {"coordinator_id", "coord-test"},
        {"transaction_id", "txn-retained-tail"},
        {"decision", "commit"},
        {"commit_timestamp_ns", 123456789}
    };
    const auto command = std::string(kRaft2PCDecisionPrefix) + payload.dump();
    {
        themisdb::sharding::RaftLog log(raft_config.raft_config.persistence_path);
        log.persistHardState(1, {});
        log.append(themisdb::sharding::LogEntry{1, 1, command});
    }
    auto consensus = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    auto& state = consensus->getRaftState();
    state.becomeCandidate();
    state.becomeLeader();

    RaftTwoPhaseCommitDecisionStore decision_store(
        consensus, "coord-test-raft-group");
    EXPECT_FALSE(decision_store.writer()(
        "coord-test", "txn-retained-tail",
        TwoPhaseCommitDecision{false, std::nullopt}));
    EXPECT_FALSE(decision_store.writer()(
        "coord-test", "txn-retained-tail",
        TwoPhaseCommitDecision{true, 123456789}));
    EXPECT_FALSE(decision_store.lookup()(
        "coord-test", "txn-retained-tail").has_value());
    EXPECT_EQ(state.getLog().getCommitIndex(), 0u);
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       CommitUsesDurableRaftDecisionBeforeParticipantPhaseTwo) {
    TemporaryTransactionLog coordinator_log("themis_2pc_raft_commit_path");
    TemporaryTransactionLog raft_log("themis_2pc_raft_commit_authority");
    TemporaryTransactionLog participant_log("themis_2pc_raft_commit_participant");
    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-test";
    raft_config.raft_config.cluster_members = {"coord-test"};
    raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;

    auto consensus = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    consensus->getRaftState().becomeCandidate();
    consensus->getRaftState().becomeLeader();
    auto decision_store = std::make_shared<RaftTwoPhaseCommitDecisionStore>(
        consensus, "coord-test-raft-group");

    bool authority_visible_when_apply_runs = false;
    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.wal_directory =
        participant_log.logPath().parent_path().string();
    participant_config.sync_wal_writes = true;
    participant_config.fencing_manager = testFencingManager("shard-1");
    TwoPhaseCommitParticipant participant(
        "shard-1", participant_config,
        [](const std::string&, const nlohmann::json&) { return true; },
        [&](const std::string& coordinator_id,
            const std::string& transaction_id,
            const nlohmann::json&, int64_t) {
            EXPECT_EQ(coordinator_id, "coord-test");
            const auto authority_decision = decision_store->lookup()(
                "coord-test", transaction_id);
            authority_visible_when_apply_runs =
                authority_decision.has_value() && authority_decision->commit;
            return authority_visible_when_apply_runs;
        },
        [](const std::string&) {});

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = coordinator_log.logPath().parent_path().string();
    config.sync_wal_writes = true;
    config.fencing_token_provider = testTokenProvider("coord-test");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    config.decision_writer = decision_store->writer();
    config.decision_lookup = decision_store->lookup();
    auto coordinator =
        std::make_unique<TwoPhaseCommitCoordinator>("coord-test", config);
    coordinator->registerParticipant("shard-1", &participant);

    auto operations_for_shard = nlohmann::json::array();
    operations_for_shard.push_back({{"key", "raft-backed-commit"}});
    const auto outcome = coordinator->commit(
        "txn-raft-backed-commit", {{"shard-1", operations_for_shard}});
    ASSERT_TRUE(outcome.committed()) << outcome.reason;

    const auto decision = decision_store->lookup()(
        "coord-test", "txn-raft-backed-commit");
    ASSERT_TRUE(decision.has_value());
    EXPECT_TRUE(decision->commit);
    EXPECT_TRUE(authority_visible_when_apply_runs);
    EXPECT_EQ(participant.getTransactionState("txn-raft-backed-commit"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(consensus->getRaftState().getLog().getCommitIndex(), 1u);

    coordinator.reset();
    WALManagerConfig local_wal_config;
    local_wal_config.wal_directory =
        coordinator_log.logPath().parent_path().string();
    local_wal_config.sync_on_write = true;
    WALManager local_wal(local_wal_config);
    const auto local_history = local_wal.readCompleteHistory();
    EXPECT_FALSE(local_history.empty());
    for (const auto& entry : local_history) {
        EXPECT_NE(entry.type, WALEntryType::COMMIT_TX);
        EXPECT_NE(entry.type, WALEntryType::ABORT_TX);
    }
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       DecisionStoreSnapshotSurvivesCompactionAndRestart) {
    TemporaryTransactionLog raft_log("themis_2pc_raft_decision_snapshot");
    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-test";
    raft_config.raft_config.cluster_members = {"coord-test"};
    raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;

    themisdb::sharding::RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory =
        (raft_log.logPath().parent_path() / "snapshots").string();
    themisdb::sharding::RaftSnapshotManager snapshot_manager(snapshot_config);
    const std::vector<uint8_t> application_state{'a', 'p', 'p'};
    const auto extension_name = std::string(
        RaftTwoPhaseCommitDecisionStore::kSnapshotExtensionName);

    uint64_t snapshot_index = 0;
    uint64_t snapshot_term = 0;
    {
        auto consensus =
            std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
        consensus->getRaftState().becomeCandidate();
        consensus->getRaftState().becomeLeader();
        RaftTwoPhaseCommitDecisionStore decision_store(
            consensus, "coord-test-raft-group");

        ASSERT_TRUE(decision_store.writer()(
            "coord-test", "txn-snapshot-restore",
            TwoPhaseCommitDecision{true, 987654321}));
        snapshot_index = consensus->getRaftState().getLog().getCommitIndex();
        EXPECT_THROW(
            (void)decision_store.createAndInstallSnapshot(
                snapshot_manager, snapshot_index + 1, snapshot_term,
                application_state),
            std::runtime_error);
        EXPECT_EQ(consensus->getRaftState().getSnapshotIndex(), 0u);
        const auto boundary =
            consensus->getRaftState().getLog().getEntry(snapshot_index);
        ASSERT_TRUE(boundary.has_value());
        snapshot_term = boundary->term;
        themisdb::sharding::RaftSnapshotExtensions consumer_extensions;
        consumer_extensions.emplace(
            "tests.consumer.snapshot", std::vector<uint8_t>{'c', '1'});
        const auto expected_decision_extension =
            decision_store.captureSnapshotState(snapshot_index, snapshot_term);
        auto colliding_extensions = consumer_extensions;
        colliding_extensions.emplace(
            extension_name, std::vector<uint8_t>{'x'});
        EXPECT_THROW(
            (void)decision_store.createAndInstallSnapshot(
                snapshot_manager, snapshot_index, snapshot_term,
                application_state, colliding_extensions),
            std::runtime_error);
        EXPECT_EQ(consensus->getRaftState().getSnapshotIndex(), 0u);
        ASSERT_TRUE(decision_store.createAndInstallSnapshot(
            snapshot_manager, snapshot_index, snapshot_term, application_state,
            consumer_extensions));

        const auto persisted = snapshot_manager.loadLatestSnapshot();
        ASSERT_TRUE(persisted.has_value());
        ASSERT_TRUE(persisted->extensions.contains(
            std::string(RaftTwoPhaseCommitDecisionStore::kSnapshotExtensionName)));
        EXPECT_EQ(
            persisted->extensions.at(extension_name),
            expected_decision_extension);
        EXPECT_EQ(
            persisted->extensions.at("tests.consumer.snapshot"),
            (std::vector<uint8_t>{'c', '1'}));

        const auto recovered = decision_store.lookup()(
            "coord-test", "txn-snapshot-restore");
        ASSERT_TRUE(recovered.has_value());
        EXPECT_TRUE(recovered->commit);
        ASSERT_TRUE(recovered->commit_timestamp_ns.has_value());
        EXPECT_EQ(*recovered->commit_timestamp_ns, 987654321);
    }

    auto restarted =
        std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    const auto persisted = snapshot_manager.loadLatestSnapshot();
    ASSERT_TRUE(persisted.has_value());
    ASSERT_EQ(persisted->snapshot_index, snapshot_index);
    auto restarted_store = std::make_shared<RaftTwoPhaseCommitDecisionStore>(
        restarted, "coord-test-raft-group", snapshot_manager);
    restarted->getRaftState().becomeCandidate();
    restarted->getRaftState().becomeLeader();

    const auto recovered = restarted_store->lookup()(
        "coord-test", "txn-snapshot-restore");
    ASSERT_TRUE(recovered.has_value());
    EXPECT_TRUE(recovered->commit);
    ASSERT_TRUE(recovered->commit_timestamp_ns.has_value());
    EXPECT_EQ(*recovered->commit_timestamp_ns, 987654321);
    EXPECT_TRUE(restarted_store->writer()(
        "coord-test", "txn-snapshot-restore",
        TwoPhaseCommitDecision{true, 987654321}));
    EXPECT_FALSE(restarted_store->writer()(
        "coord-test", "txn-snapshot-restore",
        TwoPhaseCommitDecision{false, std::nullopt}));

    ASSERT_TRUE(restarted_store->writer()(
        "coord-test", "txn-snapshot-restore-2",
        TwoPhaseCommitDecision{false, std::nullopt}));
    snapshot_index = restarted->getRaftState().getLog().getCommitIndex();
    const auto second_boundary =
        restarted->getRaftState().getLog().getEntry(snapshot_index);
    ASSERT_TRUE(second_boundary.has_value());
    snapshot_term = second_boundary->term;
    ASSERT_TRUE(restarted_store->createAndInstallSnapshot(
        snapshot_manager, snapshot_index, snapshot_term, application_state));
    const auto second_persisted = snapshot_manager.loadLatestSnapshot();
    ASSERT_TRUE(second_persisted.has_value());
    ASSERT_EQ(second_persisted->snapshot_index, snapshot_index);
    ASSERT_TRUE(second_persisted->extensions.contains(extension_name));
    const auto first_decision = restarted_store->lookup()(
        "coord-test", "txn-snapshot-restore");
    const auto second_decision = restarted_store->lookup()(
        "coord-test", "txn-snapshot-restore-2");
    ASSERT_TRUE(first_decision.has_value());
    ASSERT_TRUE(second_decision.has_value());
    EXPECT_TRUE(first_decision->commit);
    EXPECT_FALSE(second_decision->commit);

    const auto snapshot_path = std::filesystem::path(
        snapshot_config.snapshot_directory) /
        ("raft_snapshot_" + std::to_string(snapshot_index) + ".bin");
    std::fstream snapshot_file(
        snapshot_path, std::ios::in | std::ios::out | std::ios::binary);
    ASSERT_TRUE(snapshot_file.is_open());
    const auto extension_payload_offset =
        static_cast<std::streamoff>(64 + extension_name.size() + 64);
    snapshot_file.seekg(extension_payload_offset);
    char first_extension_byte = '\0';
    snapshot_file.read(&first_extension_byte, 1);
    ASSERT_TRUE(snapshot_file.good());
    snapshot_file.seekp(extension_payload_offset);
    snapshot_file.put(static_cast<char>(first_extension_byte ^ 0x01));
    snapshot_file.flush();
    ASSERT_TRUE(snapshot_file.good());
    snapshot_file.close();
    EXPECT_FALSE(snapshot_manager.loadSnapshot(snapshot_index).has_value());
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       DecisionStoreFailsClosedAfterRaftSnapshotCompaction) {
    TemporaryTransactionLog raft_log("themis_2pc_raft_snapshot_boundary");
    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-test";
    raft_config.raft_config.cluster_members = {"coord-test"};
    raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;

    auto consensus = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    consensus->getRaftState().becomeCandidate();
    consensus->getRaftState().becomeLeader();
    const auto snapshot_index = consensus->proposeWithIndex("snapshot-anchor");
    ASSERT_TRUE(snapshot_index.has_value());

    const auto entry = consensus->getRaftState().getLog().getEntry(*snapshot_index);
    ASSERT_TRUE(entry.has_value());

    themisdb::sharding::RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory =
        (raft_log.logPath().parent_path() / "snapshots").string();
    themisdb::sharding::RaftSnapshotManager snapshot_manager(snapshot_config);
    const std::vector<uint8_t> snapshot_state{'s', 't', 'a', 't', 'e'};
    EXPECT_FALSE(snapshot_manager.createAndInstall(
        consensus->getRaftState(), *snapshot_index + 1, entry->term,
        snapshot_state));
    EXPECT_EQ(consensus->getRaftState().getSnapshotIndex(), 0u);
    EXPECT_TRUE(consensus->getRaftState().getLog().getEntry(*snapshot_index).has_value());
    ASSERT_TRUE(snapshot_manager.createAndInstall(
        consensus->getRaftState(), *snapshot_index, entry->term,
        snapshot_state));
    const auto legacy_format_snapshot =
        snapshot_manager.loadSnapshot(*snapshot_index);
    ASSERT_TRUE(legacy_format_snapshot.has_value());
    EXPECT_TRUE(legacy_format_snapshot->extensions.empty());
    EXPECT_EQ(consensus->getRaftState().getSnapshotIndex(), *snapshot_index);
    EXPECT_EQ(consensus->getRaftState().getSnapshotTerm(), entry->term);
    EXPECT_EQ(consensus->getRaftState().getLog().getSnapshotIndex(), *snapshot_index);

    RaftTwoPhaseCommitDecisionStore decision_store(
        consensus, "coord-test-raft-group");
    EXPECT_THROW(
        RaftTwoPhaseCommitDecisionStore(
            consensus, "coord-test-raft-group", snapshot_manager),
        std::runtime_error);
    EXPECT_THROW(
        decision_store.lookup()("coord-test", "txn-after-snapshot"),
        std::runtime_error);
    EXPECT_THROW(
        decision_store.writer()(
            "coord-test", "txn-after-snapshot",
            TwoPhaseCommitDecision{true, std::nullopt}),
        std::runtime_error);
}

TEST_F(TwoPhaseCommitCoordinatorTest,
       FailedQuorumDecisionDoesNotSendParticipantPhaseTwo) {
    TemporaryTransactionLog coordinator_log("themis_2pc_raft_decision_gate");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = coordinator_log.logPath().parent_path().string();
    config.sync_wal_writes = true;
    config.fencing_token_provider = testTokenProvider("coord-test");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    config.decision_writer = [](
        const std::string&, const std::string&, const TwoPhaseCommitDecision&) {
        return false;
    };
    config.decision_lookup = [](
        const std::string&, const std::string&)
        -> std::optional<TwoPhaseCommitDecision> {
        return std::nullopt;
    };

    TwoPhaseCommitCoordinator coordinator("coord-test", config);
    coordinator.registerParticipant("shard-1", p1_.get());
    auto shard_operations = nlohmann::json::array();
    shard_operations.push_back({{"key", "quorum-gate"}});
    const auto outcome = coordinator.commit(
        "txn-quorum-unavailable",
        {{"shard-1", shard_operations}});

    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(p1_->getTransactionState("txn-quorum-unavailable"),
              ParticipantTxnState::PREPARED);
    const auto state = coordinator.getTransactionState("txn-quorum-unavailable");
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, CoordinatorTxnState::FAILED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Basic registration
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, RegisterParticipantsAndCount) {
    EXPECT_EQ(coord_->participantCount(), 3u);

    EXPECT_TRUE(coord_->unregisterParticipant("shard-3"));
    EXPECT_EQ(coord_->participantCount(), 2u);

    // Unregistering again returns false
    EXPECT_FALSE(coord_->unregisterParticipant("shard-3"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Happy-path commit across all shards
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, SuccessfulCommitAllShards) {
    const std::string txn = "coord-txn-001";

    nlohmann::json ops1 = nlohmann::json::array();
    ops1.push_back({{"type", "insert"}, {"key", "k1"}, {"value", "v1"}});

    nlohmann::json ops2 = nlohmann::json::array();
    ops2.push_back({{"type", "insert"}, {"key", "k2"}, {"value", "v2"}});

    auto outcome = coord_->commit(txn, {
        {"shard-1", ops1},
        {"shard-2", ops2}
    });

    EXPECT_TRUE(outcome.committed());
    EXPECT_EQ(outcome.transaction_id, txn);

    // Both participants should be COMMITTED
    EXPECT_EQ(p1_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p2_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    // shard-3 was not involved
    EXPECT_EQ(p3_->getTransactionState(txn), std::nullopt);
}

// ─────────────────────────────────────────────────────────────────────────────
// Single participant votes ABORT → all abort
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, OneAbortVoteAbortsAllShards) {
    const std::string txn = "coord-txn-002";

    // Participant that always votes ABORT
    TwoPhaseCommitParticipant::Config cfg;
    cfg.wal_directory = temporaryWALDirectory();
    cfg.fencing_manager = testFencingManager("shard-stat-abort");
    auto aborter = std::make_unique<TwoPhaseCommitParticipant>(
        "shard-abort",
        cfg,
        /*validate*/ [](const std::string&, const nlohmann::json&) { return false; },
        testApplyOperations,
        testReleaseLocks
    );
    coord_->registerParticipant("shard-abort", aborter.get());

    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "x"}});

    auto outcome = coord_->commit(txn, {
        {"shard-1",     ops},
        {"shard-abort", ops}
    });

    EXPECT_EQ(outcome.result, CoordinatorTxnResult::ABORTED);

    EXPECT_EQ(p1_->getTransactionState(txn),      ParticipantTxnState::ABORTED);
    EXPECT_EQ(aborter->getTransactionState(txn),  ParticipantTxnState::ABORTED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Empty ops_per_shard
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, EmptyOpsMapFailsBeforePrepare) {
    auto outcome = coord_->commit("coord-txn-empty", {});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
}

TEST(TwoPhaseCommitCoordinatorFencingTest, MissingTokenProviderFailsBeforePrepare) {
    TemporaryTransactionLog log("themis_coord_missing_provider");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    TwoPhaseCommitCoordinator coord("coord-no-provider", config);
    auto participant = makeParticipant("shard-1");
    coord.registerParticipant("shard-1", participant.get());

    nlohmann::json ops = nlohmann::json::array();
    const auto outcome = coord.commit("txn-no-provider", {{"shard-1", ops}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_FALSE(participant->getTransactionState("txn-no-provider").has_value());
}

TEST(TwoPhaseCommitCoordinatorFencingTest, FailedParticipantCommitIsNotReportedAsSuccess) {
    TemporaryTransactionLog log("themis_coord_failed_apply");
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory = log.logPath().parent_path().string();
    cfg.sync_wal_writes = false;
    cfg.fencing_token_provider = testTokenProvider("coord-failed-apply");
    cfg.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    TwoPhaseCommitCoordinator coord("coord-failed-apply", cfg);

    TwoPhaseCommitParticipant::Config participant_cfg;
    participant_cfg.wal_directory = temporaryWALDirectory();
    participant_cfg.fencing_manager = testFencingManager("shard-apply-fails");
    TwoPhaseCommitParticipant participant(
        "shard-apply-fails", participant_cfg, testValidateAndLock,
        [](const std::string&, const std::string&,
           const nlohmann::json&, int64_t) { return false; },
        testReleaseLocks);
    coord.registerParticipant("shard-apply-fails", &participant);

    nlohmann::json ops = nlohmann::json::array();
    const auto outcome = coord.commit("txn-apply-fails", {{"shard-apply-fails", ops}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(coord.getTransactionState("txn-apply-fails"),
              CoordinatorTxnState::COMMIT_DECIDED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Unknown shard returns FAILURE
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, UnknownShardReturnsError) {
    nlohmann::json ops = nlohmann::json::array();
    auto outcome = coord_->commit("coord-txn-unknown-shard", {
        {"shard-does-not-exist", ops}
    });
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
}

// ─────────────────────────────────────────────────────────────────────────────
// Idempotent re-commit of completed transaction
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, RecommittingCompletedTxnIsIdempotent) {
    const std::string txn = "coord-txn-idem";
    nlohmann::json ops    = nlohmann::json::array();
    ops.push_back({{"key", "y"}});

    auto o1 = coord_->commit(txn, {{"shard-1", ops}});
    EXPECT_TRUE(o1.committed());

    // Second call with same txn_id → must return COMMITTED idempotently
    auto o2 = coord_->commit(txn, {{"shard-1", ops}});
    EXPECT_TRUE(o2.committed());
}

TEST_F(TwoPhaseCommitCoordinatorTest, RecommittingAbortedTxnPreservesAbortDecision) {
    const std::string txn = "coord-txn-idem-abort";
    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "reject"}});

    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.wal_directory = temporaryWALDirectory();
    participant_config.fencing_manager = testFencingManager("shard-reject-prepare");
    TwoPhaseCommitParticipant rejecting_participant(
        "shard-reject-prepare", participant_config,
        [](const std::string&, const nlohmann::json&) { return false; },
        testApplyOperations, testReleaseLocks);
    coord_->registerParticipant("shard-reject-prepare", &rejecting_participant);

    const auto first = coord_->commit(txn, {{"shard-reject-prepare", ops}});
    ASSERT_EQ(first.result, CoordinatorTxnResult::ABORTED);

    const auto repeated = coord_->commit(txn, {{"shard-reject-prepare", ops}});
    EXPECT_EQ(repeated.result, CoordinatorTxnResult::ABORTED);
}

namespace {

class RejectingPhaseTwoParticipant final : public ShardRPCServer::RequestHandler {
public:
    explicit RejectingPhaseTwoParticipant(
        bool prepare_vote = true,
        bool commit_ack = false,
        bool abort_ack = true)
        : prepare_vote(prepare_vote)
        , commit_ack(commit_ack)
        , abort_ack(abort_ack) {}

    bool onPrepare(const std::string&, const std::string&, const std::string&) override {
        ++prepare_calls;
        return prepare_vote;
    }

    bool onCommit(const std::string&) override {
        ++commit_calls;
        return commit_ack;
    }
    bool onCommitFromCoordinator(
        const std::string& transaction_id,
        const std::string& coordinator_id) override {
        return !coordinator_id.empty() && onCommit(transaction_id);
    }
    bool onCommitFromCoordinator(
        const std::string& transaction_id,
        const std::string& coordinator_id,
        int64_t commit_timestamp_ns) override {
        return commit_timestamp_ns > 0 &&
               onCommitFromCoordinator(transaction_id, coordinator_id);
    }
    bool onAbort(const std::string&) override {
        ++abort_calls;
        return abort_ack;
    }
    bool onAbortFromCoordinator(
        const std::string& transaction_id,
        const std::string& coordinator_id) override {
        return !coordinator_id.empty() && onAbort(transaction_id);
    }

    ShardRPCServer::HealthInfo onHealthCheck() override {
        return {};
    }

    int prepare_calls = 0;
    int commit_calls = 0;
    int abort_calls = 0;
    bool prepare_vote;
    bool commit_ack;
    bool abort_ack;
};

class TwoArgumentOnlyParticipant final : public ShardRPCServer::RequestHandler {
public:
    bool onPrepare(const std::string&, const std::string&,
                   const std::string&) override {
        return true;
    }
    bool onCommit(const std::string&) override {
        ++commit_calls;
        return true;
    }
    bool onCommitFromCoordinator(
        const std::string& transaction_id,
        const std::string& coordinator_id) override {
        return !coordinator_id.empty() && onCommit(transaction_id);
    }
    bool onAbort(const std::string&) override { return true; }
    bool onAbortFromCoordinator(const std::string&, const std::string&) override {
        return true;
    }
    ShardRPCServer::HealthInfo onHealthCheck() override { return {}; }

    int commit_calls = 0;
};

} // namespace

TEST(TwoPhaseCommitCoordinatorSharedWalTest,
     SharedDecisionsSurviveStrictReopenAndRemainStreamIsolated) {
    TemporaryTransactionLog log("2pc_shared_coordinator_decisions");
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = log.logPath().parent_path().string();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"coordinator-a", std::string(kCoordinator2PCSharedWALCodec), "coord-a"},
        {"coordinator-b", std::string(kCoordinator2PCSharedWALCodec), "coord-b"}};

    {
        auto opened = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(opened);
        auto owner = std::move(*opened);

        TwoPhaseCommitCoordinator::Config first_config;
        first_config.shared_wal_owner = owner;
        first_config.shared_wal_stream_id = "coordinator-a";
        first_config.fencing_token_provider = testTokenProvider("coord-a");
        first_config.commit_timestamp_provider = [](const std::string&) {
            return std::optional<int64_t>{7001};
        };
        TwoPhaseCommitCoordinator::Config second_config = first_config;
        second_config.shared_wal_stream_id = "coordinator-b";
        second_config.fencing_token_provider = testTokenProvider("coord-b");
        second_config.commit_timestamp_provider = [](const std::string&) {
            return std::optional<int64_t>{7002};
        };

        RejectingPhaseTwoParticipant commit_participant(
            /*prepare_vote=*/true, /*commit_ack=*/true);
        RejectingPhaseTwoParticipant abort_participant(
            /*prepare_vote=*/false, /*commit_ack=*/true,
            /*abort_ack=*/true);
        TwoPhaseCommitCoordinator first("coord-a", first_config);
        TwoPhaseCommitCoordinator second("coord-b", second_config);
        first.registerParticipant("shard-a", &commit_participant);
        second.registerParticipant("shard-b", &abort_participant);

        ASSERT_TRUE(first.commit(
            "same-transaction-id",
            {{"shard-a", nlohmann::json::array()}}).committed());
        EXPECT_EQ(second.commit(
            "same-transaction-id",
            {{"shard-b", nlohmann::json::array()}}).result,
                  CoordinatorTxnResult::ABORTED);
        EXPECT_EQ(first.getTransactionDecision("same-transaction-id"), true);
        EXPECT_EQ(second.getTransactionDecision("same-transaction-id"), false);

        EXPECT_THROW(
            (void)TwoPhaseCommitCoordinator("coord-a", first_config),
            std::runtime_error);
        EXPECT_GT(commit_participant.commit_calls, 0);
        EXPECT_GT(abort_participant.abort_calls, 0);
    }

    auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened);
    auto owner = std::move(*reopened);
    TwoPhaseCommitCoordinator::Config first_config;
    first_config.shared_wal_owner = owner;
    first_config.shared_wal_stream_id = "coordinator-a";
    first_config.fencing_token_provider = testTokenProvider("coord-a");
    first_config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{7001};
    };
    TwoPhaseCommitCoordinator::Config second_config = first_config;
    second_config.shared_wal_stream_id = "coordinator-b";
    second_config.fencing_token_provider = testTokenProvider("coord-b");
    second_config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{7002};
    };
    TwoPhaseCommitCoordinator first("coord-a", first_config);
    TwoPhaseCommitCoordinator second("coord-b", second_config);

    EXPECT_EQ(first.getTransactionState("same-transaction-id"),
              CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(first.getTransactionDecision("same-transaction-id"), true);
    EXPECT_EQ(second.getTransactionState("same-transaction-id"),
              CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(second.getTransactionDecision("same-transaction-id"), false);
    EXPECT_TRUE(first.isReady());
    EXPECT_TRUE(second.isReady());
    EXPECT_FALSE(first.getTransactionRecord("unrelated").has_value());
    EXPECT_FALSE(second.getTransactionRecord("unrelated").has_value());
}

TEST(TwoPhaseCommitCoordinatorSharedWalTest,
     RejectsContradictoryDecisionAndIdentityBeforePhysicalAppend) {
    TemporaryTransactionLog log("2pc_shared_coordinator_rejection");
    WALManagerSharedConfig shared_config;
    shared_config.wal_directory = log.logPath().parent_path().string();
    shared_config.sync_on_write = true;
    shared_config.streams = {
        {"coordinator", std::string(kCoordinator2PCSharedWALCodec), "coord"}};

    {
        auto opened = WALManagerSharedOwner::open(shared_config);
        ASSERT_TRUE(opened);
        auto owner = std::move(*opened);
        WALManagerConfig manager_config;
        manager_config.sync_on_write = true;
        manager_config.shared_owner = owner;
        manager_config.shared_stream_id = "coordinator";
        manager_config.shared_codec_id =
            std::string(kCoordinator2PCSharedWALCodec);
        manager_config.shared_shard_id = "coord";
        WALManager wal(manager_config, WALTypeDomain::COORDINATOR_2PC);

        WALEntry entry;
        entry.type = WALEntryType::BEGIN_TX;
        entry.transaction_id = "immutable";
        entry.data = {
            {"transaction_id", "immutable"},
            {"coordinator_id", "coord"},
            {"shards", nlohmann::json::array({"shard"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {
            {"transaction_id", "immutable"},
            {"coordinator_id", "coord"},
            {"phase", "decision"},
            {"decision", "commit"}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        const auto sequence_after_commit = owner->lastSequence();

        entry.type = WALEntryType::ABORT_TX;
        entry.data = {
            {"transaction_id", "immutable"},
            {"coordinator_id", "coord"},
            {"phase", "decision"},
            {"decision", "abort"}};
        EXPECT_THROW((void)wal.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), sequence_after_commit);
        EXPECT_TRUE(wal.flushDurable());

        entry.type = WALEntryType::COMMIT_TX;
        entry.transaction_id = "identity";
        entry.data = {
            {"transaction_id", "identity"},
            {"coordinator_id", "other-coordinator"},
            {"phase", "decision"},
            {"decision", "commit"}};
        EXPECT_THROW((void)wal.append(entry), std::runtime_error);
        EXPECT_EQ(owner->lastSequence(), sequence_after_commit);
        EXPECT_TRUE(wal.flushDurable());
    }

    const auto reopened = WALManagerSharedOwner::open(shared_config);
    ASSERT_TRUE(reopened);
}

TEST(TwoPhaseCommitCoordinatorFailClosedTest,
     TimestampDispatchDoesNotFallBackToTwoArgumentHandler) {
    TemporaryTransactionLog log("themis-2pc-two-argument-fail-closed");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_token_provider = testTokenProvider("coord-1");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    TwoArgumentOnlyParticipant participant;
    TwoPhaseCommitCoordinator coordinator("coord-1", config);
    coordinator.registerParticipant("shard-1", &participant);

    const auto outcome = coordinator.commit(
        "timestamp-no-fallback", {{"shard-1", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant.commit_calls, 0);
    EXPECT_EQ(coordinator.getTransactionState("timestamp-no-fallback"),
              CoordinatorTxnState::COMMIT_DECIDED);
}

TEST(TwoPhaseCommitCoordinatorFailClosedTest,
     MissingAuthoritativeTimestampBlocksCommitBeforeParticipantPhaseTwo) {
    TemporaryTransactionLog log("themis-2pc-missing-authoritative-timestamp");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_token_provider = testTokenProvider("coord");
    TwoPhaseCommitCoordinator coordinator("coord", config);
    auto participant = makeParticipant("shard");
    coordinator.registerParticipant("shard", participant.get());

    const auto outcome = coordinator.commit(
        "missing-timestamp", {{"shard", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_FALSE(
        participant->getTransactionState("missing-timestamp").has_value());
    EXPECT_TRUE(participant->onHealthCheck().is_healthy);

    EXPECT_TRUE(coordinator.prepare(
        "prepare-without-timestamp",
        {{"shard", nlohmann::json::array()}}));
    EXPECT_EQ(participant->getTransactionState("prepare-without-timestamp"),
              ParticipantTxnState::PREPARED);
    const auto prepared_outcome = coordinator.commit(
        "prepare-without-timestamp",
        {{"shard", nlohmann::json::array()}});
    EXPECT_EQ(prepared_outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant->getTransactionState("prepare-without-timestamp"),
              ParticipantTxnState::PREPARED);
}

TEST(TwoPhaseCommitCoordinatorFailClosedTest,
     AllParticipantsReceiveTheSameAuthoritativeTimestamp) {
    TemporaryTransactionLog log("themis-2pc-shared-authoritative-timestamp");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_token_provider = testTokenProvider("coord");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{987654321};
    };
    TwoPhaseCommitCoordinator coordinator("coord", config);
    std::vector<int64_t> observed;
    std::mutex observed_mutex;
    std::vector<std::unique_ptr<TwoPhaseCommitParticipant>> participants;
    for (const auto& shard : {"shard-a", "shard-b", "shard-c"}) {
        TwoPhaseCommitParticipant::Config participant_config;
        participant_config.wal_directory = temporaryWALDirectory();
        participant_config.fencing_manager = testFencingManager(shard);
        participants.push_back(std::make_unique<TwoPhaseCommitParticipant>(
            shard, participant_config, testValidateAndLock,
            [&](const std::string&, const std::string&,
                const nlohmann::json&, int64_t timestamp) {
                std::lock_guard<std::mutex> lock(observed_mutex);
                observed.push_back(timestamp);
                return true;
            },
            testReleaseLocks));
        coordinator.registerParticipant(shard, participants.back().get());
    }

    const auto outcome = coordinator.commit(
        "shared-timestamp",
        {{"shard-a", nlohmann::json::array()},
         {"shard-b", nlohmann::json::array()},
         {"shard-c", nlohmann::json::array()}});
    EXPECT_TRUE(outcome.committed());
    ASSERT_EQ(observed.size(), 3u);
    EXPECT_TRUE(std::all_of(
        observed.begin(), observed.end(),
        [](int64_t timestamp) { return timestamp == 987654321; }));
}

TEST(TwoPhaseCommitCoordinatorFailClosedTest,
     InvalidProviderLeavesPreparedTransactionInDoubt) {
    TemporaryTransactionLog log("themis-2pc-invalid-authoritative-timestamp");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_token_provider = testTokenProvider("coord");
    config.commit_timestamp_provider =
        [](const std::string&) -> std::optional<int64_t> {
            return 0;
        };
    TwoPhaseCommitCoordinator coordinator("coord", config);
    auto participant = makeParticipant("shard");
    coordinator.registerParticipant("shard", participant.get());

    const auto outcome = coordinator.commit(
        "invalid-timestamp", {{"shard", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant->getTransactionState("invalid-timestamp"),
              ParticipantTxnState::PREPARED);
    EXPECT_TRUE(participant->onHealthCheck().is_healthy);
}

TEST(TwoPhaseCommitContractTest, DecisionPersistenceFailurePreventsPhaseTwo) {
    bool phase_two_called = false;
    const auto result = themis::sharding::detail::executeTwoPhaseCommit(
        [] { return true; },
        [](bool) { return false; },
        [&phase_two_called](bool) {
            phase_two_called = true;
            return true;
        });

    EXPECT_EQ(result, themis::sharding::detail::TwoPhaseCommitExecutionResult::EXECUTION_FAILED);
    EXPECT_FALSE(phase_two_called);
}

TEST(TwoPhaseCommitContractTest, FailedCommitAcknowledgementNeverChangesDecisionToAbort) {
    std::vector<std::string> events;
    const auto result = themis::sharding::detail::executeTwoPhaseCommit(
        [&events] {
            events.emplace_back("prepare");
            return true;
        },
        [&events](bool commit) {
            events.emplace_back(commit ? "persist-commit" : "persist-abort");
            return true;
        },
        [&events](bool commit) {
            events.emplace_back(commit ? "commit" : "abort");
            return false;
        });

    EXPECT_EQ(result, themis::sharding::detail::TwoPhaseCommitExecutionResult::EXECUTION_FAILED);
    EXPECT_EQ(events, (std::vector<std::string>{
        "prepare", "persist-commit", "commit"}));
}

TEST_F(TwoPhaseCommitCoordinatorTest, FailedCommitAcknowledgementReturnsErrorWithoutAbort) {
    RejectingPhaseTwoParticipant participant;
    coord_->registerParticipant("shard-reject-commit", &participant);
    const nlohmann::json ops = nlohmann::json::array({{{"key", "phase-two-failure"}}});

    const auto result = coord_->commit("txn-phase-two-failure", {
        {"shard-reject-commit", ops}
    });

    EXPECT_EQ(result.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant.commit_calls, 1);
    EXPECT_EQ(participant.abort_calls, 0);
    EXPECT_EQ(coord_->getTransactionState("txn-phase-two-failure"),
              CoordinatorTxnState::COMMIT_DECIDED);
    const auto recoverable = coord_->getRecoverableTransactions();
    ASSERT_EQ(recoverable.size(), 1u);
    EXPECT_TRUE(recoverable.front().decision_recorded);
    EXPECT_TRUE(recoverable.front().decision_commit);
}

TEST_F(TwoPhaseCommitCoordinatorTest, FailedAbortAcknowledgementReturnsError) {
    RejectingPhaseTwoParticipant participant(false, true, false);
    coord_->registerParticipant("shard-reject-abort", &participant);
    const nlohmann::json ops = nlohmann::json::array({{{"key", "abort-ack-failure"}}});

    const auto result = coord_->commit("txn-abort-ack-failure", {
        {"shard-reject-abort", ops}
    });

    EXPECT_EQ(result.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant.commit_calls, 0);
    EXPECT_EQ(participant.abort_calls, 1);
    EXPECT_EQ(coord_->getTransactionState("txn-abort-ack-failure"),
              CoordinatorTxnState::ABORT_DECIDED);
    const auto recoverable = coord_->getRecoverableTransactions();
    ASSERT_EQ(recoverable.size(), 1u);
    EXPECT_TRUE(recoverable.front().decision_recorded);
    EXPECT_FALSE(recoverable.front().decision_commit);
}
namespace themisdb::sharding {
class TwoPhaseContractConsensus final : public ConsensusModule {
public:
    ConsensusType getType() const override { return ConsensusType::RAFT; }
    bool initialize(const std::string&, const std::vector<std::string>&) override { return true; }
    bool start() override { return true; }
    void stop() override {}
    bool isLeader() const override { return true; }
    std::string getLeaderId() const override { return "contract-leader"; }
    ConsensusState getState() const override { return ConsensusState::LEADER; }
    std::optional<uint64_t> propose(const std::string&, const nlohmann::json&) override { return ++index_; }
    bool waitForCommit(uint64_t, std::chrono::milliseconds) override { return true; }
    std::vector<ConsensusLogEntry> readLog(uint64_t, std::optional<uint64_t>) override { return {}; }
    uint64_t getCommitIndex() const override { return index_; }
    uint64_t getLastLogIndex() const override { return index_; }
    bool addNode(const std::string&, const std::string&) override { return true; }
    bool removeNode(const std::string&) override { return true; }
    bool transferLeadership(const std::string&) override { return true; }
    bool takeSnapshot(const nlohmann::json&) override { return true; }
    bool restoreSnapshot(const nlohmann::json&) override { return true; }
    ConsensusStats getStats() const override { return {}; }
    nlohmann::json getStatus() const override { return nlohmann::json::object(); }
    void onCommit(std::function<void(const ConsensusLogEntry&)>) override {}
    void onStateChange(std::function<void(ConsensusState, ConsensusState)>) override {}
    void onLeaderChange(std::function<void(const std::string&, const std::string&)>) override {}
private:
    uint64_t index_ = 0;
};
}

static themisdb::sharding::CrossShardTransactionConfig
durableCrossShardConfig(const TemporaryTransactionLog& log) {
    themisdb::sharding::CrossShardTransactionConfig config;
    configureCrossShard2PC(config);
    config.transaction_log_path = log.logPath().string();
    config.data_dir = log.logPath().parent_path().string();
    config.enable_persistence = true;
    config.enable_deadlock_detection = false;
    config.fencing_token_provider = testTokenProvider(config.coordinator_id);
    config.in_process_rpc_response_handler =
        [](std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                return {{"vote", "commit"}, {"status", "prepared"}};
            }
            return {{"status", method == "commit" ? "committed" : "aborted"}};
        };
    return config;
}

TEST(CrossShardTwoPhaseCommitContractTest, InitialRegistrationUsesTrustedResolverConfiguration) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-resolver");
    auto config = durableCrossShardConfig(transaction_log);
    int resolve_mode = 0;
    int prepare_calls = 0;
    themisdb::sharding::CrossShardTransactionCoordinator* coordinator_ptr = nullptr;
    config.participant_endpoint_resolver =
        [&](const std::string& shard) -> std::optional<ShardRPCClient::Config> {
            EXPECT_EQ(shard, "shard-a");
            EXPECT_EQ(coordinator_ptr->getTransactionState("txn-resolver"),
                      themisdb::sharding::TransactionState::ACTIVE);
            if (resolve_mode == 0) {
                return std::nullopt;
            }
            if (resolve_mode == 1) {
                throw std::runtime_error("resolver unavailable");
            }
            ShardRPCClient::Config rpc;
            rpc.endpoint = resolve_mode == 2 ? "inproc://wrong" : "inproc://resolver";
            rpc.max_retries = 1;
            return rpc;
        };
    config.in_process_rpc_response_handler =
        [&](std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                ++prepare_calls;
                throw std::runtime_error("injected RPC failure");
            }
            return {{"status", "aborted"}};
        };
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    coordinator_ptr = &coordinator;
    ASSERT_TRUE(coordinator.initialize());
    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-resolver", themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));

    for (resolve_mode = 0; resolve_mode < 3; ++resolve_mode) {
        EXPECT_FALSE(coordinator.addParticipant(
            "txn-resolver", "shard-a", "inproc://resolver", {"write"}));
        const auto transaction = coordinator.getTransaction("txn-resolver");
        ASSERT_TRUE(transaction.has_value());
        EXPECT_TRUE(transaction->participants.empty());
    }
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-resolver", "shard-a", "inproc://resolver", {"write"}));
    EXPECT_FALSE(coordinator.prepare("txn-resolver"));
    EXPECT_EQ(prepare_calls, 1);
}

TEST(CrossShardTwoPhaseCommitContractTest, RegistrationRechecksStateAfterResolver) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-resolver-state");
    auto config = durableCrossShardConfig(transaction_log);
    themisdb::sharding::CrossShardTransactionCoordinator* coordinator_ptr = nullptr;
    config.participant_endpoint_resolver =
        [&](const std::string&) -> std::optional<ShardRPCClient::Config> {
            static_cast<void>(coordinator_ptr->abort("txn-resolver-state"));
            ShardRPCClient::Config rpc;
            rpc.endpoint = "inproc://resolver-state";
            return rpc;
        };
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    coordinator_ptr = &coordinator;
    ASSERT_TRUE(coordinator.initialize());
    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-resolver-state", themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    EXPECT_FALSE(coordinator.addParticipant(
        "txn-resolver-state", "shard-a", "inproc://resolver-state", {"write"}));
    const auto transaction = coordinator.getTransaction("txn-resolver-state");
    ASSERT_TRUE(transaction.has_value());
    EXPECT_NE(transaction->state, themisdb::sharding::TransactionState::ACTIVE);
    EXPECT_TRUE(transaction->participants.empty());
}

#if defined(THEMIS_WIRE_V1_PROTO_AVAILABLE)
TEST(CrossShardTwoPhaseCommitContractTest, InitialRegistrationLoadsResolvedMtlsCredentials) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-resolver-mtls");
    const auto material = themis::tests::generateSelfSignedPemMaterial(
        "42", "participant.test", {"participant.test"});
    const auto root = transaction_log.logPath().parent_path();
    const auto cert = root / "client-cert.pem";
    const auto key = root / "client-key.pem";
    {
        std::ofstream cert_file(cert, std::ios::binary);
        std::ofstream key_file(key, std::ios::binary);
        cert_file << material.certificate_pem;
        key_file << material.private_key_pem;
        ASSERT_TRUE(cert_file.good());
        ASSERT_TRUE(key_file.good());
    }

    auto config = durableCrossShardConfig(transaction_log);
    bool credentials_available = false;
    config.participant_endpoint_resolver =
        [&](const std::string& shard) -> std::optional<ShardRPCClient::Config> {
            ShardRPCClient::Config rpc;
            rpc.endpoint = "127.0.0.1:50051";
            rpc.shard_id = shard;
            if (credentials_available) {
                rpc.tls_cert_path = cert.string();
                rpc.tls_key_path = key.string();
                rpc.tls_ca_cert_path = cert.string();
            }
            return rpc;
        };
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());
    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-resolver-mtls", themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    EXPECT_FALSE(coordinator.addParticipant(
        "txn-resolver-mtls", "shard-a", "127.0.0.1:50051", {"write"}));
    credentials_available = true;
    EXPECT_TRUE(coordinator.addParticipant(
        "txn-resolver-mtls", "shard-a", "127.0.0.1:50051", {"write"}));
}
#endif

TEST(CrossShardTwoPhaseCommitContractTest, ExplicitPrepareCommitAndRepeatedCommitMatchCanonicalDecision) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-contract");
    TemporaryTransactionLog raft_log("themis-cross-shard-2pc-raft-authority");
    auto config = durableCrossShardConfig(transaction_log);
    config.prepare_timeout = std::chrono::milliseconds(20);
    config.commit_timeout = std::chrono::milliseconds(20);
    config.abort_timeout = std::chrono::milliseconds(20);
    themisdb::sharding::RaftShardManager::Config raft_manager_config;
    raft_manager_config.raft_config.raft_config.node_id = "coord-cross-test";
    raft_manager_config.raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_manager_config.replication_factor = 1;
    raft_manager_config.enable_auto_start = false;
    themisdb::sharding::RaftShardManager raft_manager(raft_manager_config);
    ASSERT_TRUE(raft_manager.initializeShard(
        "coord-cross-test-raft-group", {"coord-cross-test"}));
    auto consensus = raft_manager.getRaftInstance("coord-cross-test-raft-group");
    ASSERT_NE(consensus, nullptr);
    consensus->getRaftState().becomeCandidate();
    consensus->getRaftState().becomeLeader();
    themisdb::sharding::RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory =
        (raft_log.logPath().parent_path() / "snapshots").string();
    themisdb::sharding::RaftSnapshotManager snapshot_manager(snapshot_config);
    auto decision_store = raft_manager.createTwoPhaseCommitDecisionStore(
        "coord-cross-test-raft-group", snapshot_manager);
    auto active_store = raft_manager.createTwoPhaseCommitDecisionStore(
        "coord-cross-test-raft-group", snapshot_manager);
    EXPECT_THROW(
        (void)raft_manager.createTwoPhaseCommitDecisionStore(
            "missing-2pc-decision-group", snapshot_manager),
        std::invalid_argument);
    config.raft_decision_store = decision_store;

    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());

    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-contract",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-cross-2pc-contract", "shard-a", "inproc://contract-shard-a", {"write"}));
    ASSERT_TRUE(coordinator.prepare("txn-cross-2pc-contract"));
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-contract"),
              themisdb::sharding::TransactionState::PREPARED);
    const auto recoverable = coordinator.getRecoverableTransactions();
    ASSERT_EQ(recoverable.size(), 1u);
    EXPECT_EQ(recoverable.front().transaction_id, "txn-cross-2pc-contract");
    EXPECT_EQ(recoverable.front().state,
              themis::transaction::RecoverableTwoPhaseState::PREPARED);

    EXPECT_TRUE(coordinator.commit("txn-cross-2pc-contract"));
    EXPECT_TRUE(coordinator.commit("txn-cross-2pc-contract"));
    const auto authority_decision = decision_store->lookup()(
        config.coordinator_id, "txn-cross-2pc-contract");
    ASSERT_TRUE(authority_decision.has_value());
    EXPECT_TRUE(authority_decision->commit);
    EXPECT_EQ(consensus->getRaftState().getLog().getCommitIndex(), 1u);
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-contract"),
              themisdb::sharding::TransactionState::COMMITTED);

    const auto snapshot_entry =
        consensus->getRaftState().getLog().getEntry(1);
    ASSERT_TRUE(snapshot_entry.has_value());
    const std::vector<uint8_t> application_state{'s', 't', 'a', 't', 'e'};
    ASSERT_TRUE(decision_store->createAndInstallSnapshot(
        snapshot_manager, 1, snapshot_entry->term, application_state));
    const auto installed_snapshot = snapshot_manager.loadSnapshot(1);
    ASSERT_TRUE(installed_snapshot.has_value());
    auto snapshot_without_2pc = *installed_snapshot;
    snapshot_without_2pc.extensions.erase(std::string(
        RaftTwoPhaseCommitDecisionStore::kSnapshotExtensionName));
    EXPECT_THROW(
        (void)raft_manager.restoreActiveTwoPhaseCommitDecisionStores(
            "coord-cross-test-raft-group", snapshot_without_2pc),
        std::runtime_error);
    EXPECT_EQ(
        raft_manager.restoreActiveTwoPhaseCommitDecisionStores(
            "coord-cross-test-raft-group", *installed_snapshot),
        2u);
    const auto refreshed_decision = active_store->lookup()(
        config.coordinator_id, "txn-cross-2pc-contract");
    ASSERT_TRUE(refreshed_decision.has_value());
    EXPECT_TRUE(refreshed_decision->commit);
}

TEST(CrossShardTwoPhaseCommitContractTest, FailedCommitAcknowledgementRemainsUnknownWithoutAbort) {
    int prepare_calls = 0;
    int commit_calls = 0;
    int abort_calls = 0;
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-phase-two-failure");
    auto config = durableCrossShardConfig(transaction_log);
    config.commit_timeout = std::chrono::milliseconds(20);
    configureCrossShard2PC(config);
    config.in_process_rpc_response_handler =
        [&prepare_calls, &commit_calls, &abort_calls](
            std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                ++prepare_calls;
                return {{"vote", "commit"}, {"status", "prepared"}};
            }
            if (method == "commit") {
                ++commit_calls;
                return {{"status", "rejected"}};
            }
            if (method == "abort") {
                ++abort_calls;
                return {{"status", "aborted"}};
            }
            return {{"status", "error"}};
        };
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());

    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-phase-two-failure",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-cross-2pc-phase-two-failure",
        "shard-a",
        "inproc://contract-phase-two-failure",
        {"write"}));
    ASSERT_TRUE(coordinator.prepare("txn-cross-2pc-phase-two-failure"));
    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-endpoint-replacement",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));

    EXPECT_FALSE(coordinator.commit("txn-cross-2pc-phase-two-failure"));
    EXPECT_EQ(prepare_calls, 1);
    EXPECT_EQ(commit_calls, 1);
    EXPECT_EQ(abort_calls, 0);
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-phase-two-failure"),
              themisdb::sharding::TransactionState::UNKNOWN);

    EXPECT_FALSE(coordinator.addParticipant(
        "txn-cross-2pc-endpoint-replacement",
        "shard-a",
        "inproc://replacement-must-wait",
        {"write"}));
    EXPECT_FALSE(coordinator.beginTransaction(
        "txn-cross-2pc-blocked",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
}

TEST(CrossShardTwoPhaseCommitContractTest, FailedAbortAcknowledgementRemainsUnknown) {
    int abort_calls = 0;
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-abort-ack-failure");
    auto config = durableCrossShardConfig(transaction_log);
    config.in_process_rpc_response_handler =
        [&abort_calls](std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                return {{"vote", "abort"}, {"status", "rejected"}};
            }
            if (method == "abort") {
                ++abort_calls;
                return {{"status", "rejected"}};
            }
            return {{"status", "unexpected"}};
        };
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());

    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-abort-ack-failure",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-cross-2pc-abort-ack-failure",
        "shard-a",
        "inproc://contract-abort-ack-failure",
        {"write"}));

    EXPECT_FALSE(coordinator.commit("txn-cross-2pc-abort-ack-failure"));
    EXPECT_EQ(abort_calls, 1);
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-abort-ack-failure"),
              themisdb::sharding::TransactionState::UNKNOWN);
}

TEST(CrossShardTwoPhaseCommitContractTest,
     MissingRaftQuorumNeverSendsPrepareFailureAbort) {
    int abort_calls = 0;
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-abort-no-quorum");
    TemporaryTransactionLog raft_log("themis-cross-shard-2pc-abort-no-quorum-raft");
    auto config = durableCrossShardConfig(transaction_log);
    config.in_process_rpc_response_handler =
        [&abort_calls](std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                return {{"vote", "abort"}, {"status", "rejected"}};
            }
            if (method == "abort") {
                ++abort_calls;
                return {{"status", "aborted"}};
            }
            return {{"status", "unexpected"}};
        };

    themisdb::sharding::RaftShardManager::Config raft_manager_config;
    raft_manager_config.raft_config.raft_config.node_id = "coord-abort-no-quorum";
    raft_manager_config.raft_config.raft_config.persistence_path =
        (raft_log.logPath().parent_path() / "raft.journal").string();
    raft_manager_config.replication_factor = 3;
    raft_manager_config.enable_auto_start = false;
    themisdb::sharding::RaftShardManager raft_manager(raft_manager_config);
    ASSERT_TRUE(raft_manager.initializeShard(
        "coord-abort-no-quorum-group",
        {"coord-abort-no-quorum", "peer-a", "peer-b"}));
    auto consensus = raft_manager.getRaftInstance("coord-abort-no-quorum-group");
    ASSERT_NE(consensus, nullptr);
    auto& raft_state = consensus->getRaftState();
    raft_state.becomeCandidate();
    raft_state.receiveVote("peer-a", true, raft_state.getCurrentTerm());
    ASSERT_TRUE(raft_state.isLeader());

    themisdb::sharding::RaftSnapshotManager::Config snapshot_config;
    snapshot_config.snapshot_directory =
        (raft_log.logPath().parent_path() / "snapshots").string();
    themisdb::sharding::RaftSnapshotManager snapshot_manager(snapshot_config);
    config.raft_decision_store =
        raft_manager.createTwoPhaseCommitDecisionStore(
            "coord-abort-no-quorum-group", snapshot_manager);

    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());
    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-abort-no-quorum",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-cross-2pc-abort-no-quorum",
        "shard-a",
        "inproc://contract-abort-no-quorum",
        {"write"}));

    EXPECT_FALSE(coordinator.commit("txn-cross-2pc-abort-no-quorum"));
    EXPECT_EQ(abort_calls, 0);
    EXPECT_EQ(raft_state.getLog().getCommitIndex(), 0u);
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-abort-no-quorum"),
              themisdb::sharding::TransactionState::UNKNOWN);
}

TEST(CrossShardTwoPhaseCommitContractTest, EmptyPrepareFailureSelectsAbortAndIsIdempotent) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-abort-contract");
    auto config = durableCrossShardConfig(transaction_log);
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());

    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-abort",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    EXPECT_FALSE(coordinator.commit("txn-cross-2pc-abort"));
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-abort"),
              themisdb::sharding::TransactionState::ABORTED);
    EXPECT_TRUE(coordinator.abort("txn-cross-2pc-abort"));
}

TEST(CrossShardTwoPhaseCommitContractTest, ExplicitAbortBroadcastsAndCanBeRepeated) {
    TemporaryTransactionLog transaction_log("themis-cross-shard-2pc-explicit-abort");
    auto config = durableCrossShardConfig(transaction_log);
    config.abort_timeout = std::chrono::milliseconds(20);
    themisdb::sharding::CrossShardTransactionCoordinator coordinator(
        config, std::make_shared<themisdb::sharding::TwoPhaseContractConsensus>());
    ASSERT_TRUE(coordinator.initialize());

    ASSERT_TRUE(coordinator.beginTransaction(
        "txn-cross-2pc-explicit-abort",
        themisdb::sharding::TransactionProtocol::TWO_PHASE_COMMIT));
    ASSERT_TRUE(coordinator.addParticipant(
        "txn-cross-2pc-explicit-abort", "shard-a", "inproc://contract-abort-shard", {"write"}));

    EXPECT_TRUE(coordinator.abort("txn-cross-2pc-explicit-abort"));
    EXPECT_TRUE(coordinator.abort("txn-cross-2pc-explicit-abort"));
    EXPECT_FALSE(coordinator.commit("txn-cross-2pc-explicit-abort"));
    EXPECT_EQ(coordinator.getTransactionState("txn-cross-2pc-explicit-abort"),
              themisdb::sharding::TransactionState::ABORTED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Coordinator state tracking
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, TransactionStateAfterCommit) {
    const std::string txn = "coord-txn-state";
    nlohmann::json ops    = nlohmann::json::array();
    ops.push_back({{"key", "z"}});

    coord_->commit(txn, {{"shard-1", ops}});

    auto state = coord_->getTransactionState(txn);
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(*state, CoordinatorTxnState::COMPLETED);
}

TEST_F(TwoPhaseCommitCoordinatorTest, UnknownTransactionStateIsNullopt) {
    EXPECT_EQ(coord_->getTransactionState("does-not-exist"), std::nullopt);
}

// ─────────────────────────────────────────────────────────────────────────────
// Statistics
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, StatisticsAreAccurate) {
    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "a"}});

    coord_->commit("stat-txn-1", {{"shard-1", ops}});
    coord_->commit("stat-txn-2", {{"shard-2", ops}});

    // Force an abort
    TwoPhaseCommitParticipant::Config cfg;
    cfg.wal_directory = temporaryWALDirectory();
    auto aborter = std::make_unique<TwoPhaseCommitParticipant>(
        "shard-stat-abort", cfg,
        [](const std::string&, const nlohmann::json&) { return false; },
        testApplyOperations, testReleaseLocks
    );
    coord_->registerParticipant("shard-stat-abort", aborter.get());
    coord_->commit("stat-txn-3", {{"shard-stat-abort", ops}});

    auto stats = coord_->getStatistics();
    EXPECT_EQ(stats["total_transactions"].get<uint64_t>(), 3u);
    EXPECT_EQ(stats["total_commits"].get<uint64_t>(),      2u);
    EXPECT_EQ(stats["total_aborts"].get<uint64_t>(),       1u);
}

// ─────────────────────────────────────────────────────────────────────────────
// Multi-shard atomicity: all three shards must reach same decision
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, AllShardsReachSameDecision) {
    const std::string txn = "coord-txn-atomicity";
    nlohmann::json ops    = nlohmann::json::array();
    ops.push_back({{"key", "multi"}});

    auto outcome = coord_->commit(txn, {
        {"shard-1", ops},
        {"shard-2", ops},
        {"shard-3", ops}
    });

    EXPECT_TRUE(outcome.committed());

    EXPECT_EQ(p1_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p2_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
    EXPECT_EQ(p3_->getTransactionState(txn), ParticipantTxnState::COMMITTED);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concurrent coordinator transactions
// ─────────────────────────────────────────────────────────────────────────────

TEST_F(TwoPhaseCommitCoordinatorTest, ConcurrentCoordinatorTransactionsAreSafe) {
    // Use separate participants per transaction to avoid conflicting state
    constexpr int N = 10;
    std::atomic<int> commits{0}, aborts{0};

    // Create N independent participants so each thread operates independently
    std::vector<std::unique_ptr<TwoPhaseCommitParticipant>> parts(N);
    for (int i = 0; i < N; ++i) {
        parts[i] = makeParticipant("shard-cc-" + std::to_string(i));
        coord_->registerParticipant("shard-cc-" + std::to_string(i), parts[i].get());
    }

    std::vector<std::thread> threads = {};

    for (int i = 0; i < N; ++i) {
        threads.emplace_back([this, i, &commits, &aborts]() {
            const std::string txn     = "cc-txn-" + std::to_string(i);
            const std::string shard   = "shard-cc-" + std::to_string(i);
            nlohmann::json ops        = nlohmann::json::array();
            ops.push_back({{"key", txn}});

            auto outcome = coord_->commit(txn, {{shard, ops}});
            if (outcome.committed()) {
              ++commits;
            }
            else                    ++aborts;
        });
    }

    for (auto& t : threads) {
      t.join();
    }

    EXPECT_EQ(commits.load() + aborts.load(), N);

    auto stats = coord_->getStatistics();
    EXPECT_EQ(stats["total_transactions"].get<uint64_t>(), static_cast<uint64_t>(N));
}

// =============================================================================
// ShardRPCClientAdapter tests
// =============================================================================

#include "sharding/shard_rpc_client_adapter.h"

/**
 * The adapter wraps a ShardRPCClient and exposes the RequestHandler interface.
 * The ShardRPCClient in this environment uses the in-process simulation path
 * when the endpoint is not a valid gRPC host, so the tests verify adapter
 * construction and the protocol translation logic.
 */

// ─────────────────────────────────────────────────────────────────────────────
// Adapter construction
// ─────────────────────────────────────────────────────────────────────────────

TEST(ShardRPCClientAdapterTest, ConstructWithConfig) {
    ShardRPCClient::Config cfg;
    cfg.endpoint     = "localhost:50051";
    cfg.timeout_ms   = 1000;
    cfg.max_retries  = 0; // no retries so tests are fast
    cfg.allow_insecure = true;

    // Construction must not throw
    EXPECT_NO_THROW(ShardRPCClientAdapter adapter(cfg));
}

TEST(ShardRPCClientAdapterTest, HealthCheckReturnsStructuredInfo) {
    ShardRPCClient::Config cfg;
    cfg.endpoint     = "localhost:0"; // unreachable
    cfg.timeout_ms   = 50;
    cfg.max_retries  = 0;
    cfg.allow_insecure = true;

    ShardRPCClientAdapter adapter(cfg);

    // HealthInfo must always be populated (not crash); is_healthy may be false
    auto info = adapter.onHealthCheck();
    // No assertion on is_healthy – network is not available in tests
    (void)info;
}

// ─────────────────────────────────────────────────────────────────────────────
// Adapter payload parsing: malformed data → ABORT vote
// ─────────────────────────────────────────────────────────────────────────────

TEST(ShardRPCClientAdapterTest, MalformedPayloadVotesAbort) {
    ShardRPCClient::Config cfg;
    cfg.endpoint    = "localhost:0";
    cfg.timeout_ms  = 50;
    cfg.max_retries = 0;
    cfg.allow_insecure = true;

    ShardRPCClientAdapter adapter(cfg);

    // Invalid JSON → must return false (ABORT vote) without crashing
    bool vote = adapter.onPrepare("txn-bad", "coord", "{not-valid-json!!!}");
    EXPECT_FALSE(vote);
}

TEST(ShardRPCClientAdapterTest, MissingOrMismatchedFencingTokenVotesAbort) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "localhost:0";
    cfg.timeout_ms = 50;
    cfg.max_retries = 0;
    cfg.allow_insecure = true;

    ShardRPCClientAdapter adapter(cfg);

    const auto missing_token = nlohmann::json{
        {"operations", nlohmann::json::array()}
    }.dump();
    EXPECT_FALSE(adapter.onPrepare("txn-no-token", "coord", missing_token));

    auto mismatched = nlohmann::json::parse(
        opsToPayload(nlohmann::json::array(), "shard-1", "other-coordinator"));
    EXPECT_FALSE(adapter.onPrepare("txn-wrong-issuer", "coord", mismatched.dump()));
}

TEST(ShardRPCClientAdapterTest, FailedRemoteAbortIsNotReportedAsAcknowledged) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "localhost:0";
    cfg.timeout_ms = 50;
    cfg.max_retries = 0;
    cfg.allow_insecure = true;

    ShardRPCClientAdapter adapter(cfg);
    EXPECT_FALSE(adapter.onAbort("txn-abort-nack"));
}

TEST(ShardRPCClientAdapterTest, RemoteAbortRejectionIsNotReportedAsAcknowledged) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "inproc://adapter-abort-rejection";
    cfg.max_retries = 1;
    int abort_calls = 0;
    ShardRPCClientAdapter adapter(
        cfg,
        [&abort_calls](std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "abort") {
                ++abort_calls;
                return {{"status", "rejected"}};
            }
            return {{"status", "error"}};
        });

    EXPECT_FALSE(adapter.onAbort("txn-abort-rejected"));
    EXPECT_EQ(abort_calls, 1);
}

TEST(ShardRPCClientAdapterTest, CoordinatorDecisionsForwardIdentityAndFailClosed) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "inproc://adapter-coordinator-decisions";
    cfg.max_retries = 1;
    int calls = 0;
    bool acknowledge = true;
    ShardRPCClientAdapter adapter(
        cfg,
        [&](std::string method, nlohmann::json params) -> nlohmann::json {
            ++calls;
            EXPECT_EQ(params["transaction_id"], "txn-1");
            EXPECT_EQ(params["coordinator_shard_id"], "coord-1");
            if (!acknowledge) {
                return {{"status", "rejected"}};
            }
            return {{"status", method == "commit" ? "committed" : "aborted"}};
        });
    ShardRPCServer::RequestHandler& handler = adapter;

    EXPECT_FALSE(handler.onCommitFromCoordinator("txn-1", ""));
    EXPECT_TRUE(handler.onCommitFromCoordinator("txn-1", "coord-1"));
    EXPECT_FALSE(handler.onAbortFromCoordinator("txn-1", ""));
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(handler.onCommitFromCoordinator("txn-1", "coord-1", 123456789));
    EXPECT_TRUE(handler.onAbortFromCoordinator("txn-1", "coord-1"));
    acknowledge = false;
    EXPECT_FALSE(handler.onCommitFromCoordinator("txn-1", "coord-1", 123456789));
    EXPECT_FALSE(handler.onAbortFromCoordinator("txn-1", "coord-1"));
    EXPECT_EQ(calls, 5);
}

TEST(ShardRPCClientAdapterTest, InProcessHandlerRejectsRemoteEndpoint) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "shard-a:50051";

    EXPECT_THROW(
        ShardRPCClientAdapter adapter(cfg, {}),
        std::invalid_argument);
}

TEST(ShardRPCClientAdapterTest, RealEndpointRejectsTimestampFreeCoordinatorCommit) {
    ShardRPCClient::Config cfg;
    cfg.endpoint = "localhost:0";
    cfg.timeout_ms = 20;
    cfg.max_retries = 0;
    cfg.allow_insecure = true;
    ShardRPCClientAdapter adapter(cfg);

    EXPECT_FALSE(adapter.onCommitFromCoordinator(
        "txn-real-no-timestamp", "coord-1"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Coordinator: registerParticipantByEndpoint
// ─────────────────────────────────────────────────────────────────────────────

#if defined(THEMIS_ENABLE_GRPC) && __has_include("shard_rpc.grpc.pb.h")
class CountingParticipantHandler final : public ShardRPCServer::RequestHandler {
public:
    explicit CountingParticipantHandler(TwoPhaseCommitParticipant& participant)
        : participant_(participant) {}

    bool onPrepare(const std::string& id, const std::string& coordinator,
                   const std::string& payload) override {
        return participant_.onPrepare(id, coordinator, payload);
    }
    bool onCommit(const std::string& id) override {
        ++commit_calls;
        return participant_.onCommit(id);
    }
    bool onCommitFromCoordinator(const std::string& id,
                                 const std::string& coordinator) override {
        ++commit_calls;
        return participant_.onCommitFromCoordinator(id, coordinator);
    }
    bool onCommitFromCoordinator(
        const std::string& id,
        const std::string& coordinator,
        int64_t commit_timestamp_ns) override {
        ++commit_calls;
        return participant_.onCommitFromCoordinator(
            id, coordinator, commit_timestamp_ns);
    }
    bool onAbort(const std::string& id) override {
        return participant_.onAbort(id);
    }
    bool onAbortFromCoordinator(const std::string& id,
                                const std::string& coordinator) override {
        return participant_.onAbortFromCoordinator(id, coordinator);
    }
    ShardRPCServer::HealthInfo onHealthCheck() override {
        return participant_.onHealthCheck();
    }

    std::atomic<int> commit_calls{0};
private:
    TwoPhaseCommitParticipant& participant_;
};

class TwoPhaseCommitEndpointMtlsTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto root = log_.logPath().parent_path();
        const auto server_pem =
            themis::tests::generateSelfSignedPemMaterial("A100", "localhost", {"localhost"});
        const auto client_pem =
            themis::tests::generateSelfSignedPemMaterial("A101", "coord-mtls");
        const auto write = [&root](const std::string& name, const std::string& data) {
            const auto path = root / name;
            std::ofstream out(path, std::ios::binary);
            out << data;
            if (!out) {
                throw std::runtime_error("could not write temporary TLS material");
            }
            return path.string();
        };
        const auto server_cert = write("server-cert.pem", server_pem.certificate_pem);
        const auto server_key = write("server-key.pem", server_pem.private_key_pem);
        const auto client_cert = write("client-cert.pem", client_pem.certificate_pem);
        const auto client_key = write("client-key.pem", client_pem.private_key_pem);

        boost::asio::io_context io;
        boost::asio::ip::tcp::acceptor acceptor(io);
        acceptor.open(boost::asio::ip::tcp::v4());
        acceptor.bind({boost::asio::ip::address_v4::loopback(), 0});
        const auto port = acceptor.local_endpoint().port();
        acceptor.close();

        participant_config_.wal_directory = (root / "participant").string();
        participant_config_.fencing_manager = testFencingManager("shard-mtls");
        server_config_.listen_address = "127.0.0.1:" + std::to_string(port);
        server_config_.tls_cert_path = server_cert;
        server_config_.tls_key_path = server_key;
        server_config_.tls_ca_cert_path = client_cert;
        server_config_.coordinator_identity_bindings = {
            {"x509_common_name", "coord-mtls", "coord-mtls"}
        };
        ASSERT_TRUE(startParticipantServer());

        rpc_.endpoint = "localhost:" + std::to_string(port);
        rpc_.timeout_ms = 3000;
        rpc_.max_retries = 1;
        rpc_.tls_cert_path = client_cert;
        rpc_.tls_key_path = client_key;
        rpc_.tls_ca_cert_path = server_cert;
    }

    bool startParticipantServer() {
        participant_ = std::make_unique<TwoPhaseCommitParticipant>(
            "shard-mtls", participant_config_, testValidateAndLock,
            [this](const std::string&, const std::string&, const nlohmann::json&,
                   int64_t commit_timestamp_ns) {
                ++apply_calls_;
                applied_timestamp_.store(
                    commit_timestamp_ns, std::memory_order_relaxed);
                return true;
            }, testReleaseLocks);
        handler_ = std::make_unique<CountingParticipantHandler>(*participant_);
        server_ = std::make_unique<ShardRPCServer>(server_config_);
        server_->setRequestHandler(handler_.get());
        return server_->start();
    }

    bool restartParticipantServer() {
        server_->stop();
        server_.reset();
        handler_.reset();
        participant_.reset();
        return startParticipantServer();
    }

    TwoPhaseCommitCoordinator::Config config() const {
        TwoPhaseCommitCoordinator::Config result;
        result.wal_directory = (log_.logPath().parent_path() / "coordinator").string();
        result.fencing_token_provider = testTokenProvider("coord-mtls");
        result.participant_endpoint_resolver =
            [rpc = rpc_](const std::string&) { return std::optional{rpc}; };
        return result;
    }

    TemporaryTransactionLog log_{"themis-2pc-endpoint-mtls"};
    std::atomic<int> apply_calls_{0};
    std::atomic<int64_t> applied_timestamp_{0};
    TwoPhaseCommitParticipant::Config participant_config_;
    ShardRPCServer::Config server_config_;
    std::unique_ptr<TwoPhaseCommitParticipant> participant_;
    std::unique_ptr<CountingParticipantHandler> handler_;
    std::unique_ptr<ShardRPCServer> server_;
    ShardRPCClient::Config rpc_;
};

TEST_F(TwoPhaseCommitEndpointMtlsTest,
       TimestampedDurableCommitUsesMtlsGrpcAndSurvivesCoordinatorAndParticipantReconstruction) {
    ASSERT_NE(rpc_.endpoint.rfind("localhost:", 0), std::string::npos);
    ASSERT_TRUE(rpc_.enable_mtls);
    ASSERT_TRUE(rpc_.tls_verify_server);
    ASSERT_TRUE(server_config_.enable_mtls);
    ASSERT_TRUE(server_config_.tls_require_client_cert);

    themisdb::sharding::RaftConsensus::Config raft_config;
    raft_config.raft_config.node_id = "coord-mtls";
    raft_config.raft_config.cluster_members = {"coord-mtls"};
    raft_config.raft_config.persistence_path =
        (log_.logPath().parent_path() / "raft.journal").string();
    raft_config.enable_partition_detection = false;
    auto raft = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    raft->getRaftState().becomeCandidate();
    raft->getRaftState().becomeLeader();
    auto store = std::make_shared<RaftTwoPhaseCommitDecisionStore>(raft, "decision-group");
    auto cfg = config();
    cfg.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    cfg.decision_writer = store->writer();
    cfg.decision_lookup = store->lookup();
    const auto ops = nlohmann::json::array({{{"key", "mtls-key"}}});
    {
        TwoPhaseCommitCoordinator coordinator("coord-mtls", cfg);
        coordinator.registerParticipantByEndpoint("shard-mtls", rpc_);
        const auto outcome = coordinator.commit("timestamped", {{"shard-mtls", ops}});
        EXPECT_TRUE(outcome.committed()) << outcome.reason;
        const auto decision = store->lookup()("coord-mtls", "timestamped");
        ASSERT_TRUE(decision.has_value());
        EXPECT_TRUE(decision->commit);
        EXPECT_EQ(decision->commit_timestamp_ns, 123456789);
        EXPECT_EQ(coordinator.getTransactionState("timestamped"),
                  CoordinatorTxnState::COMPLETED);
        EXPECT_TRUE(coordinator.isReady());
        EXPECT_EQ(participant_->getTransactionState("timestamped"),
                  ParticipantTxnState::COMMITTED);
        EXPECT_EQ(handler_->commit_calls.load(), 1);
        EXPECT_EQ(apply_calls_.load(), 1);
        EXPECT_EQ(applied_timestamp_.load(std::memory_order_relaxed), 123456789);
    }
    ASSERT_TRUE(restartParticipantServer());
    EXPECT_EQ(participant_->getTransactionState("timestamped"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(handler_->commit_calls.load(), 0);
    EXPECT_EQ(apply_calls_.load(), 1);
    // This is a completed-decision, same-process object/WAL reconstruction:
    // participant state is rebuilt without reapplying the DB mutation, and
    // coordinator/Raft reconstruction finds no in-doubt work. It does not claim
    // an OS-process crash. The separate failed-apply test exercises unresolved
    // participant-intent retry across reconstruction.
    cfg.decision_writer = {};
    cfg.decision_lookup = {};
    store.reset();
    raft.reset();
    raft = std::make_shared<themisdb::sharding::RaftConsensus>(raft_config);
    raft->getRaftState().becomeCandidate();
    raft->getRaftState().becomeLeader();
    store = std::make_shared<RaftTwoPhaseCommitDecisionStore>(raft, "decision-group");
    cfg.decision_writer = store->writer();
    cfg.decision_lookup = store->lookup();
    cfg.commit_timestamp_provider = {};
    const auto persisted = store->lookup()("coord-mtls", "timestamped");
    ASSERT_TRUE(persisted.has_value());
    EXPECT_TRUE(persisted->commit);
    EXPECT_EQ(persisted->commit_timestamp_ns, 123456789);
    TwoPhaseCommitCoordinator recovered("coord-mtls", cfg);
    EXPECT_EQ(recovered.recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(recovered.getTransactionState("timestamped"),
              CoordinatorTxnState::COMPLETED);
    EXPECT_TRUE(recovered.isReady());
    EXPECT_EQ(participant_->getTransactionState("timestamped"),
              ParticipantTxnState::COMMITTED);
    EXPECT_EQ(handler_->commit_calls.load(), 0);
    EXPECT_EQ(apply_calls_.load(), 1);
    EXPECT_EQ(applied_timestamp_.load(std::memory_order_relaxed), 123456789);
}

TEST_F(TwoPhaseCommitEndpointMtlsTest, TimestampFreeGrpcDecisionFailsClosed) {
    TwoPhaseCommitCoordinator coordinator("coord-mtls", config());
    coordinator.registerParticipantByEndpoint("shard-mtls", rpc_);
    const auto outcome = coordinator.commit(
        "untimestamped", {{"shard-mtls", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_FALSE(participant_->getTransactionState("untimestamped").has_value());
    EXPECT_EQ(handler_->commit_calls.load(), 0);
    EXPECT_EQ(apply_calls_.load(), 0);
}
#endif

TEST(TwoPhaseCommitCoordinatorEndpointTest, TimestampedInProcessEndpointStillReceivesTimestamp) {
    TemporaryTransactionLog log("2pc-timestamp-inproc");
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = log.logPath().parent_path().string();
    config.fencing_token_provider = testTokenProvider("coord-inproc");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    std::optional<int64_t> observed;
    config.in_process_response_handler =
        [&observed](std::string method, nlohmann::json params) -> nlohmann::json {
        if (method == "prepare") {
            return {{"vote", "commit"}, {"status", "prepared"}};
        }
        if (method == "commit") {
            observed = params.at("commit_timestamp").get<int64_t>();
            return {{"status", "committed"}};
        }
        return {{"status", "aborted"}};
    };
    TwoPhaseCommitCoordinator coordinator("coord-inproc", config);
    ShardRPCClient::Config rpc;
    rpc.endpoint = "inproc://timestamp-test";
    coordinator.registerParticipantByEndpoint("shard-inproc", rpc);
    const auto outcome = coordinator.commit(
        "timestamp-inproc", {{"shard-inproc", nlohmann::json::array()}});
    EXPECT_TRUE(outcome.committed()) << outcome.reason;
    EXPECT_EQ(observed, 123456789);
}

TEST(TwoPhaseCommitCoordinatorEndpointTest, RegisterByEndpointIncreasesCount) {
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory   = temporaryWALDirectory();
    cfg.sync_wal_writes = false;
    cfg.fencing_token_provider = testTokenProvider("coord-ep");

    TwoPhaseCommitCoordinator coord("coord-ep", cfg);
    EXPECT_EQ(coord.participantCount(), 0u);

    ShardRPCClient::Config rpc_cfg;
    rpc_cfg.endpoint    = "shard-a:50051";
    rpc_cfg.timeout_ms  = 500;
    rpc_cfg.max_retries = 0;
    rpc_cfg.allow_insecure = true;

    coord.registerParticipantByEndpoint("shard-a", rpc_cfg);
    EXPECT_EQ(coord.participantCount(), 1u);

    coord.registerParticipantByEndpoint("shard-b", rpc_cfg);
    EXPECT_EQ(coord.participantCount(), 2u);
}

TEST(TwoPhaseCommitCoordinatorEndpointTest, UnregisterRemovesEndpointParticipant) {
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory   = temporaryWALDirectory();
    cfg.sync_wal_writes = false;
    cfg.fencing_token_provider = testTokenProvider("coord-ep2");

    TwoPhaseCommitCoordinator coord("coord-ep2", cfg);

    ShardRPCClient::Config rpc_cfg;
    rpc_cfg.endpoint    = "shard-x:50051";
    rpc_cfg.timeout_ms  = 500;
    rpc_cfg.max_retries = 0;
    rpc_cfg.allow_insecure = true;

    coord.registerParticipantByEndpoint("shard-x", rpc_cfg);
    EXPECT_EQ(coord.participantCount(), 1u);

    EXPECT_TRUE(coord.unregisterParticipant("shard-x"));
    EXPECT_EQ(coord.participantCount(), 0u);
}

TEST(TwoPhaseCommitCoordinatorEndpointTest, RegisterByEndpointCanBeOverwritten) {
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory   = temporaryWALDirectory();
    cfg.sync_wal_writes = false;
    cfg.fencing_token_provider = testTokenProvider("coord-ep3");

    TwoPhaseCommitCoordinator coord("coord-ep3", cfg);

    ShardRPCClient::Config rpc_cfg;
    rpc_cfg.endpoint    = "shard-y:50051";
    rpc_cfg.timeout_ms  = 500;
    rpc_cfg.max_retries = 0;
    rpc_cfg.allow_insecure = true;

    coord.registerParticipantByEndpoint("shard-y", rpc_cfg);

    // Re-register same shard with different endpoint (update)
    rpc_cfg.endpoint = "shard-y-new:50052";
    coord.registerParticipantByEndpoint("shard-y", rpc_cfg);

    // Count should still be 1 (overwrite, not duplicate)
    EXPECT_EQ(coord.participantCount(), 1u);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, RestoresEndpointForInDoubtPhaseTwoReplay) {
    TemporaryTransactionLog log("2pc_coord_endpoint_recovery");
    const auto wal_directory = log.logPath().parent_path().string();
    int prepare_calls = 0;
    int commit_calls = 0;
    bool reject_first_commit = true;

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = wal_directory;
    config.fencing_token_provider = testTokenProvider("coord-endpoint-recovery");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    config.in_process_response_handler =
        [&prepare_calls, &commit_calls, &reject_first_commit](
            std::string method, nlohmann::json) -> nlohmann::json {
            if (method == "prepare") {
                ++prepare_calls;
                return {{"vote", "commit"}, {"status", "prepared"}};
            }
            if (method == "commit") {
                ++commit_calls;
                if (reject_first_commit) {
                    return {{"status", "rejected"}};
                }
                return {{"status", "committed"}};
            }
            return {{"status", "error"}};
        };

    ShardRPCClient::Config rpc_config;
    rpc_config.endpoint = "inproc://canonical-endpoint-recovery";
    rpc_config.timeout_ms = 20;
    rpc_config.max_retries = 1;
    int resolver_calls = 0;
    config.participant_endpoint_resolver =
        [&rpc_config, &resolver_calls](const std::string& shard)
            -> std::optional<ShardRPCClient::Config> {
            ++resolver_calls;
            if (shard != "shard-endpoint") {
                return std::nullopt;
            }
            return rpc_config;
        };

    {
        TwoPhaseCommitCoordinator coordinator("coord-endpoint-recovery", config);
        EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 0u);
        coordinator.registerParticipantByEndpoint("shard-endpoint", rpc_config);
        const auto outcome = coordinator.commit(
            "txn-endpoint-recovery",
            {{"shard-endpoint", nlohmann::json::array({{{"write", "value"}}})}});
        EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
        EXPECT_EQ(prepare_calls, 1);
        EXPECT_EQ(commit_calls, 1);
        const auto recoverable = coordinator.getRecoverableTransactions();
        ASSERT_EQ(recoverable.size(), 1u);
        EXPECT_TRUE(recoverable.front().decision_recorded);
        EXPECT_TRUE(recoverable.front().decision_commit);
    }

    auto recovery_config = config;
    recovery_config.participant_endpoint_resolver = {};
    {
        TwoPhaseCommitCoordinator coordinator("coord-endpoint-recovery", recovery_config);
        EXPECT_THROW((void)coordinator.recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_FALSE(coordinator.isReady());
        EXPECT_EQ(commit_calls, 1);
    }

    recovery_config.participant_endpoint_resolver = [](const std::string&)
        -> std::optional<ShardRPCClient::Config> { return std::nullopt; };
    {
        TwoPhaseCommitCoordinator coordinator("coord-endpoint-recovery", recovery_config);
        EXPECT_THROW((void)coordinator.recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_FALSE(coordinator.isReady());
        EXPECT_EQ(commit_calls, 1);
    }

    recovery_config.participant_endpoint_resolver = [](const std::string&)
        -> std::optional<ShardRPCClient::Config> {
        ShardRPCClient::Config rpc;
        rpc.endpoint = "inproc://wrong-endpoint";
        return rpc;
    };
    {
        TwoPhaseCommitCoordinator coordinator("coord-endpoint-recovery", recovery_config);
        EXPECT_THROW((void)coordinator.recoverInDoubtTransactions(), std::runtime_error);
        EXPECT_FALSE(coordinator.isReady());
        EXPECT_EQ(commit_calls, 1);
    }

    reject_first_commit = false;
    {
        TwoPhaseCommitCoordinator coordinator("coord-endpoint-recovery", config);
        EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 1u);
        EXPECT_EQ(resolver_calls, 1);
        EXPECT_EQ(prepare_calls, 1);
        EXPECT_EQ(commit_calls, 2);
        EXPECT_TRUE(coordinator.getRecoverableTransactions().empty());
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Coordinator: recoverInDoubtTransactions
// ─────────────────────────────────────────────────────────────────────────────

TEST(TwoPhaseCommitCoordinatorRecoveryTest, MissingWALRejectsWritesAndIsNotReady) {
    TwoPhaseCommitCoordinator::Config config;
    config.fencing_token_provider = testTokenProvider("no-wal");
    TwoPhaseCommitCoordinator coordinator("no-wal", config);
    auto participant = makeParticipant("shard-1");
    coordinator.registerParticipant("shard-1", participant.get());
    EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 0u);
    EXPECT_FALSE(coordinator.isReady());
    const auto outcome = coordinator.commit(
        "no-wal-write", {{"shard-1", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
    EXPECT_FALSE(participant->getTransactionState("no-wal-write").has_value());
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, RecoverWithWALAfterCleanRun) {
    // A coordinator that committed all transactions cleanly should report 0
    // in-doubt transactions on recovery.
    //
    // Use a RAII guard to ensure the WAL directory is cleaned up even if
    // an assertion fails.
    const auto wal_dir = (std::filesystem::temp_directory_path() /
                          ("2pc_coord_wal_" +
                           std::to_string(::getpid()) + "_" +
                           std::to_string(
                               std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count())))
                             .string();

    struct WalDirGuard {
        const std::string& path;
        ~WalDirGuard() { std::filesystem::remove_all(path); }
    } guard{wal_dir};

    std::filesystem::create_directories(wal_dir);

    {
        TwoPhaseCommitCoordinator::Config cfg;
        cfg.wal_directory   = wal_dir;
        cfg.sync_wal_writes = false;
        cfg.fencing_token_provider = testTokenProvider("coord-wal-test");
        cfg.commit_timestamp_provider = [](const std::string&) {
            return std::optional<int64_t>{123456789};
        };

        TwoPhaseCommitCoordinator coord("coord-wal-test", cfg);
        EXPECT_EQ(coord.recoverInDoubtTransactions(), 0u);

        TwoPhaseCommitParticipant::Config p_cfg;
        p_cfg.wal_directory = temporaryWALDirectory();
        p_cfg.fencing_manager = testFencingManager("shard-wal");
        auto participant = std::make_unique<TwoPhaseCommitParticipant>(
            "shard-wal", p_cfg, testValidateAndLock,
            testApplyOperations, testReleaseLocks);
        coord.registerParticipant("shard-wal", participant.get());

        nlohmann::json ops = nlohmann::json::array();
        ops.push_back({{"key", "a"}});

        auto outcome = coord.commit("wal-txn-1", {{"shard-wal", ops}});
        EXPECT_TRUE(outcome.committed());
    }

    // "Restart": new coordinator instance reads the same WAL
    {
        TwoPhaseCommitCoordinator::Config cfg;
        cfg.wal_directory   = wal_dir;
        cfg.sync_wal_writes = false;
        cfg.fencing_token_provider = testTokenProvider("coord-wal-test");

        TwoPhaseCommitCoordinator coord("coord-wal-test", cfg);

        // All transactions were completed cleanly – nothing to re-drive
        size_t resolved = coord.recoverInDoubtTransactions();
        EXPECT_EQ(resolved, 0u);
    }
    // guard destructor removes wal_dir
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     CheckpointSurvivesRealCoordinatorWalCloseAndReopen) {
    TemporaryTransactionLog log("2pc_coord_checkpoint_reopen");
    const auto directory = log.logPath().parent_path().string();
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = directory;
    config.fencing_token_provider = testTokenProvider("coord-checkpoint");

    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = directory;
        wal_config.sync_on_write = true;
        WALManager wal(wal_config);
        WALEntry begin;
        begin.type = WALEntryType::BEGIN_TX;
        begin.transaction_id = "checkpoint-txn";
        begin.data = {
            {"transaction_id", "checkpoint-txn"},
            {"coordinator_id", "coord-checkpoint"},
            {"shards", nlohmann::json::array({"shard-1"})}
        };
        ASSERT_GT(wal.append(begin).offset, 0u);
        WALEntry checkpoint;
        checkpoint.type = WALEntryType::CHECKPOINT;
        checkpoint.data = {{"index", 1}};
        ASSERT_GT(wal.append(checkpoint).offset, 0u);
        WALEntry decision;
        decision.type = WALEntryType::COMMIT_TX;
        decision.transaction_id = "checkpoint-txn";
        decision.data = {
            {"transaction_id", "checkpoint-txn"},
            {"phase", "decision"},
            {"decision", "commit"}
        };
        ASSERT_GT(wal.append(decision).offset, 0u);
        WALEntry complete;
        complete.type = WALEntryType::COMMIT_TX;
        complete.transaction_id = "checkpoint-txn";
        complete.data = {
            {"transaction_id", "checkpoint-txn"},
            {"phase", "complete"},
            {"decision", "commit"}
        };
        ASSERT_GT(wal.append(complete).offset, 0u);
        ASSERT_TRUE(wal.flushDurable());
    }

    TwoPhaseCommitCoordinator reopened("coord-checkpoint", config);
    EXPECT_TRUE(reopened.isReady())
        << "checkpoint must remain a successful recovery no-op";
    EXPECT_EQ(reopened.getTransactionState("checkpoint-txn"),
              CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(reopened.recoverInDoubtTransactions(), 0u);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, ContradictoryDecisionWalBlocksStartup) {
    TemporaryTransactionLog log("2pc_coord_conflicting_decision");
    const auto directory = log.logPath().parent_path().string();
    {
        WALManagerConfig config;
        config.wal_directory = directory;
        WALManager wal(config);
        WALEntry entry;
        entry.transaction_id = "conflicting-coordinator-decision";
        entry.type = WALEntryType::BEGIN_TX;
        entry.data = {{"shards", nlohmann::json::array({"shard-1"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"phase", "decision"}, {"decision", "commit"}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::ABORT_TX;
        entry.data = {{"phase", "decision"}, {"decision", "abort"}};
        ASSERT_GT(wal.append(entry).offset, 0u);
    }
    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = directory;
    EXPECT_THROW(TwoPhaseCommitCoordinator("conflicting-coordinator", config),
                 std::runtime_error);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, CommitTimestampValidationOnWalReplay) {
    using json = nlohmann::json;
    const std::vector<json> invalid = {
        0, -1, true, "12", 12.75,
        uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
        (std::numeric_limits<uint64_t>::max)()
    };
    for (const char* key : {"commit_timestamp_ns", "commit_time"}) {
        auto values = invalid;
        if (std::string_view(key) == "commit_timestamp_ns") {
            values.emplace_back(nullptr);
        }
        for (const auto& value : values) {
            SCOPED_TRACE(std::string(key) + "=" + value.dump());
            TemporaryTransactionLog log("2pc_invalid_wal_timestamp");
            const auto directory = log.logPath().parent_path().string();
            {
                WALManagerConfig cfg;
                cfg.wal_directory = directory;
                WALManager wal(cfg);
                WALEntry entry;
                entry.transaction_id = "txn";
                entry.type = WALEntryType::BEGIN_TX;
                entry.data = {{"shards", json::array({"shard-1"})}};
                ASSERT_GT(wal.append(entry).offset, 0u);
                entry.type = WALEntryType::COMMIT_TX;
                entry.data = {{"phase", "decision"}, {key, value}};
                ASSERT_GT(wal.append(entry).offset, 0u);
            }
            TwoPhaseCommitCoordinator::Config cfg;
            cfg.wal_directory = directory;
            EXPECT_THROW(TwoPhaseCommitCoordinator("coord", cfg), std::runtime_error);
        }
    }

    for (const json& value : {json(1), json((std::numeric_limits<int64_t>::max)())}) {
        for (const char* key : {"commit_timestamp_ns", "commit_time"}) {
            SCOPED_TRACE(std::string(key) + "=" + value.dump());
            TemporaryTransactionLog log("2pc_valid_wal_timestamp");
            const auto directory = log.logPath().parent_path().string();
            {
                WALManagerConfig cfg;
                cfg.wal_directory = directory;
                WALManager wal(cfg);
                WALEntry entry;
                entry.transaction_id = "txn";
                entry.type = WALEntryType::BEGIN_TX;
                entry.data = {{"shards", json::array({"shard-1"})}};
                ASSERT_GT(wal.append(entry).offset, 0u);
                entry.type = WALEntryType::COMMIT_TX;
                entry.data = {{"phase", "decision"}, {key, value}};
                ASSERT_GT(wal.append(entry).offset, 0u);
            }
            TwoPhaseCommitCoordinator::Config cfg;
            cfg.wal_directory = directory;
            TwoPhaseCommitCoordinator coordinator("coord", cfg);
            const auto recovered = coordinator.getTransactionRecord("txn");
            ASSERT_TRUE(recovered.has_value());
            ASSERT_TRUE(recovered->commit_timestamp_ns.has_value());
            EXPECT_EQ(*recovered->commit_timestamp_ns, value.get<int64_t>());
        }
    }
}

TEST(TwoPhaseCommitWALRecoveryTimestampTest, OptionalAndMalformedValues) {
    using json = nlohmann::json;
    WALEntry entry;
    entry.transaction_id = "txn";
    entry.type = WALEntryType::COMMIT_TX;
    entry.data = {{"phase", "decision"}};
    using Recovery = themis::transaction::TwoPhaseCommitWALRecovery;
    EXPECT_FALSE(Recovery::reconstruct({entry}).at("txn").commit_timestamp_ns);
    entry.data["commit_time"] = nullptr;
    EXPECT_FALSE(Recovery::reconstruct({entry}).at("txn").commit_timestamp_ns);
    entry.data["commit_timestamp_ns"] = nullptr;
    entry.data["commit_time"] = 1;
    EXPECT_EQ(Recovery::reconstruct({entry}).at("txn").commit_timestamp_ns, 1);
    entry.data.erase("commit_timestamp_ns");
    for (const auto& value : std::vector<json>{
             0, -1, true, "12", 12.75,
             uint64_t{(std::numeric_limits<int64_t>::max)()} + 1,
             (std::numeric_limits<uint64_t>::max)()}) {
        SCOPED_TRACE(value.dump());
        entry.data["commit_time"] = value;
        EXPECT_THROW((void)Recovery::reconstruct({entry}), std::runtime_error);
    }
}

TEST(TwoPhaseCommitWALRecoveryTimestampTest, ForeignEntryTypeFailsInsteadOfCreatingState) {
    WALEntry entry;
    entry.transaction_id = "foreign";
    entry.type = WALEntryType::COMMIT_INTENT;
    entry.data = {{"commit_timestamp", 1}};

    using Recovery = themis::transaction::TwoPhaseCommitWALRecovery;
    EXPECT_THROW((void)Recovery::reconstruct({entry}), std::runtime_error);
}

TEST(TwoPhaseCommitWALRecoveryTimestampTest, CheckpointIsExplicitNoOp) {
    WALEntry checkpoint;
    checkpoint.type = WALEntryType::CHECKPOINT;
    checkpoint.data = {{"index", 1}};
    using Recovery = themis::transaction::TwoPhaseCommitWALRecovery;
    Recovery::RecoveredTransactions state;
    EXPECT_NO_THROW(Recovery::applyEntry(state, checkpoint));
    EXPECT_TRUE(state.empty());
    EXPECT_TRUE(Recovery::reconstruct({checkpoint}).empty());
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, ConflictingCommitTimeBlocksReplay) {
    TemporaryTransactionLog log("2pc_conflicting_wal_timestamp");
    const auto directory = log.logPath().parent_path().string();
    {
        WALManagerConfig cfg;
        cfg.wal_directory = directory;
        WALManager wal(cfg);
        WALEntry entry;
        entry.transaction_id = "txn";
        entry.type = WALEntryType::BEGIN_TX;
        entry.data = {{"shards", nlohmann::json::array({"shard-1"})}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.type = WALEntryType::COMMIT_TX;
        entry.data = {{"phase", "decision"}, {"commit_timestamp_ns", 1}};
        ASSERT_GT(wal.append(entry).offset, 0u);
        entry.data = {{"phase", "decision"}, {"commit_time", 2}};
        ASSERT_GT(wal.append(entry).offset, 0u);
    }
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory = directory;
    EXPECT_THROW(TwoPhaseCommitCoordinator("coord", cfg), std::runtime_error);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, MalformedParticipantMetadataFailsRecoveryClosed) {
    TemporaryTransactionLog log("2pc_coord_invalid_participants");
    const auto wal_directory = log.logPath().parent_path().string();
    const std::string transaction_id = "invalid-participant-list";

    WALManagerConfig wal_config;
    wal_config.wal_directory = wal_directory;
    {
        WALManager wal(wal_config);
        WALEntry begin_entry;
        begin_entry.type = WALEntryType::BEGIN_TX;
        begin_entry.transaction_id = transaction_id;
        begin_entry.data = {
            {"transaction_id", transaction_id},
            {"coordinator_id", "coord-invalid"},
            {"shards", "not-an-array"}
        };
        ASSERT_GT(wal.append(begin_entry).offset, 0u);
    }

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = wal_directory;
    config.fencing_token_provider = testTokenProvider("coord-invalid");
    TwoPhaseCommitCoordinator coordinator("coord-invalid", config);

    EXPECT_THROW(coordinator.recoverInDoubtTransactions(), std::runtime_error);
    EXPECT_EQ(coordinator.getTransactionState(transaction_id),
              CoordinatorTxnState::FAILED);
    const auto unresolved = coordinator.getRecoverableTransactions();
    ASSERT_EQ(unresolved.size(), 1u);
    EXPECT_EQ(unresolved.front().state,
              themis::transaction::RecoverableTwoPhaseState::FAILED);
    EXPECT_EQ(coordinator.getStatistics()["recovery_status"], "failed");
    EXPECT_TRUE(coordinator.getStatistics()["recovery_failed"].get<bool>());

    const auto outcome = coordinator.commit(
        "must-not-start", {{"shard-a", nlohmann::json::array()}});
    EXPECT_EQ(outcome.result, CoordinatorTxnResult::FAILURE);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, ReplaysTransactionsOlderThanServingCache) {
    TemporaryTransactionLog log("2pc_coord_full_replay");
    const auto wal_directory = log.logPath().parent_path().string();
    const std::string transaction_id = "older-than-cache";
    constexpr size_t filler_entries = 10'001;

    WALManagerConfig wal_config;
    wal_config.wal_directory = wal_directory;
    wal_config.sync_on_write = false;
    {
        WALManager wal(wal_config);
        WALEntry begin_entry;
        begin_entry.type = WALEntryType::BEGIN_TX;
        begin_entry.transaction_id = transaction_id;
        begin_entry.data = {
            {"transaction_id", transaction_id},
            {"coordinator_id", "coord-full-replay"},
            {"shards", nlohmann::json::array({"shard-old"})}
        };
        ASSERT_GT(wal.append(begin_entry).offset, 0u);

        for (size_t i = 0; i < filler_entries; ++i) {
            WALEntry filler;
            filler.type = WALEntryType::CHECKPOINT;
            filler.data = {{"ordinal", i}};
            ASSERT_GT(wal.append(filler).offset, 0u);
        }

        const auto retained = wal.readRange(LSN{0, 0});
        EXPECT_FALSE(std::any_of(
            retained.begin(), retained.end(), [&](const WALEntry& entry) {
                return entry.transaction_id == transaction_id;
            }));
    }

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = wal_directory;
    config.fencing_token_provider = testTokenProvider("coord-full-replay");
    TwoPhaseCommitCoordinator coordinator("coord-full-replay", config);
    TwoPhaseCommitParticipant::Config participant_config;
    participant_config.wal_directory = temporaryWALDirectory();
    participant_config.fencing_manager = testFencingManager("shard-old");
    TwoPhaseCommitParticipant participant(
        "shard-old", participant_config,
        testValidateAndLock, testApplyOperations,
        [](const std::string&) {});
    ASSERT_TRUE(participant.onPrepare(
        transaction_id, "coord-full-replay",
        opsToPayload(nlohmann::json::array({
            {{"type", "insert"}, {"key", "old-prepared"}, {"value", "value"}}
        }), "shard-old", "coord-full-replay")));
    coordinator.registerParticipant("shard-old", &participant);

    EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(coordinator.getTransactionState(transaction_id),
              CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(coordinator.getStatistics()["recovery_status"], "complete");
    EXPECT_EQ(coordinator.getStatistics()["wal_recovery_status"], "complete");
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, RejectsIncompleteTailAtStartup) {
    TemporaryTransactionLog log("2pc_coord_truncated_tail");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        WALEntry checkpoint;
        checkpoint.type = WALEntryType::CHECKPOINT;
        checkpoint.data = nlohmann::json::object();
        ASSERT_GT(wal.append(checkpoint).offset, 0u);
    }

    const auto segment_path = std::filesystem::path(wal_directory) /
        themis::WALStorage::segmentName(1);
    {
        std::ofstream segment(segment_path, std::ios::binary | std::ios::app);
        ASSERT_TRUE(segment.is_open());
        const char partial_header[] = {0x34, 0x12, static_cast<char>(0xAB)};
        segment.write(partial_header, sizeof(partial_header));
    }

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = wal_directory;
    EXPECT_THROW(
        TwoPhaseCommitCoordinator("coord-truncated-tail", config),
        std::runtime_error);

    for (int attempt = 0; attempt < 2; ++attempt) {
        EXPECT_THROW(
            TwoPhaseCommitCoordinator("coord-truncated-tail", config),
            std::runtime_error);
    }
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, DistributedCoordinatorRejectsIncompleteTailAtStartup) {
    TemporaryTransactionLog log("distributed_coord_truncated_tail");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        WALManager wal(wal_config);
        WALEntry checkpoint;
        checkpoint.type = WALEntryType::CHECKPOINT;
        checkpoint.data = nlohmann::json::object();
        ASSERT_GT(wal.append(checkpoint).offset, 0u);
    }

    const auto segment_path = std::filesystem::path(wal_directory) /
        themis::WALStorage::segmentName(1);
    {
        std::ofstream segment(segment_path, std::ios::binary | std::ios::app);
        ASSERT_TRUE(segment.is_open());
        const char partial_header[] = {0x34, 0x12, static_cast<char>(0xAB)};
        segment.write(partial_header, sizeof(partial_header));
    }

    DistributedTransactionCoordinator::Config config;
    config.wal_directory = wal_directory;
    auto truetime = std::make_shared<TrueTime>(TrueTime::Config{});
    EXPECT_THROW(
        DistributedTransactionCoordinator(truetime, config),
        std::runtime_error);
    EXPECT_THROW(
        DistributedTransactionCoordinator(truetime, config),
        std::runtime_error);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     MissingPhysicalPrefixBlocksBothCoordinatorPaths) {
    const auto create_wal_with_missing_prefix =
        [](const std::filesystem::path& directory) {
        {
            WALManagerConfig wal_config;
            wal_config.wal_directory = directory.string();
            wal_config.segment_size = 128;
            wal_config.sync_on_write = false;
            WALManager wal(wal_config);
            for (int i = 0; i < 20; ++i) {
                WALEntry entry;
                entry.type = WALEntryType::CHECKPOINT;
                entry.data = {
                    {"ordinal", i},
                    {"padding", std::string(256, static_cast<char>('a' + (i % 3)))}
                };
                ASSERT_GT(wal.append(entry).offset, 0u);
            }
            ASSERT_TRUE(wal.flushDurable());
        }

        std::vector<std::filesystem::path> segments;
        for (const auto& item : std::filesystem::directory_iterator(directory)) {
            if (item.path().filename().string().starts_with("wal_")) {
                segments.push_back(item.path());
            }
        }
        std::sort(segments.begin(), segments.end());
        ASSERT_GE(segments.size(), 2u);
        ASSERT_TRUE(std::filesystem::remove(segments.front()));
    };

    {
        TemporaryTransactionLog log("2pc_coord_missing_prefix");
        const auto directory = log.logPath().parent_path();
        create_wal_with_missing_prefix(directory);
        TwoPhaseCommitCoordinator::Config config;
        config.wal_directory = directory.string();
        TwoPhaseCommitCoordinator coordinator("coord-missing-prefix", config);
        EXPECT_FALSE(coordinator.isReady());
        EXPECT_EQ(coordinator.getStatistics()["recovery_status"], "failed");
        EXPECT_THROW(
            (void)coordinator.recoverInDoubtTransactions(),
            std::runtime_error);
        EXPECT_FALSE(coordinator.isReady());
    }

    {
        TemporaryTransactionLog log("distributed_coord_missing_prefix");
        const auto directory = log.logPath().parent_path();
        create_wal_with_missing_prefix(directory);
        DistributedTransactionCoordinator::Config config;
        config.wal_directory = directory.string();
        auto truetime = std::make_shared<TrueTime>(TrueTime::Config{});
        EXPECT_THROW(
            DistributedTransactionCoordinator(truetime, config),
            std::runtime_error);
    }
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     DistributedReplayUsesPhysicalHistoryBeyondServingCache) {
    TemporaryTransactionLog log("distributed_coord_full_replay");
    const auto wal_directory = log.logPath().parent_path().string();
    {
        WALManagerConfig wal_config;
        wal_config.wal_directory = wal_directory;
        wal_config.sync_on_write = false;
        WALManager wal(wal_config);

        WALEntry begin;
        begin.type = WALEntryType::BEGIN_TX;
        begin.transaction_id = "old-distributed-commit";
        begin.data = {{"participants", nlohmann::json::array({
            {{"shard_id", "shard-a"}, {"endpoint", "127.0.0.1:1"}}
        })}};
        ASSERT_GT(wal.append(begin).offset, 0u);

        WALEntry decision;
        decision.type = WALEntryType::COMMIT_TX;
        decision.transaction_id = begin.transaction_id;
        decision.data = {
            {"phase", "decision"},
            {"commit_timestamp_ns", 42}
        };
        ASSERT_GT(wal.append(decision).offset, 0u);

        WALEntry filler;
        filler.type = WALEntryType::CHECKPOINT;
        filler.data = nlohmann::json::object();
        for (size_t i = 0; i < wal_config.max_in_memory_entries + 1; ++i) {
            ASSERT_GT(wal.append(filler).offset, 0u);
        }
        ASSERT_TRUE(wal.flushDurable());
        EXPECT_EQ(wal.readRange(wal.getOldestLSN()).size(),
                  wal_config.max_in_memory_entries);
        EXPECT_TRUE(wal.hasCompleteRecoveryReplay());
    }

    DistributedTransactionCoordinator::Config config;
    config.wal_directory = wal_directory;
    auto truetime = std::make_shared<TrueTime>(TrueTime::Config{});
    DistributedTransactionCoordinator coordinator(truetime, config);
    EXPECT_EQ(coordinator.getTransactionState("old-distributed-commit"),
              TransactionState::COMMITTING);
    EXPECT_EQ(coordinator.getRecoveryBlockerCount(), 1u);
    EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 0u);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     ReplayIntegrityIsIndependentFromServingCacheButNotTruncation) {
    TemporaryTransactionLog log("wal_replay_integrity");
    WALManagerConfig config;
    config.wal_directory = log.logPath().parent_path().string();
    config.max_in_memory_entries = 2;
    config.sync_on_write = false;
    WALManager wal(config);
    WALEntry entry;
    entry.type = WALEntryType::CHECKPOINT;
    entry.data = nlohmann::json::object();
    ASSERT_GT(wal.append(entry).offset, 0u);
    ASSERT_GT(wal.append(entry).offset, 0u);
    ASSERT_GT(wal.append(entry).offset, 0u);
    EXPECT_TRUE(wal.hasCompleteRecoveryReplay());
    EXPECT_THROW((void)wal.readCompleteHistory(), std::runtime_error);

    EXPECT_THROW(wal.truncate(wal.getCurrentLSN()), std::runtime_error);
    EXPECT_TRUE(wal.hasCompleteRecoveryReplay());
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, ServingCacheHonorsByteAndEntryLimits) {
    TemporaryTransactionLog log("wal_cache_limits");
    WALManagerConfig config;
    config.wal_directory = log.logPath().parent_path().string();
    config.max_in_memory_entries = 100;
    config.max_in_memory_bytes = 128;
    config.sync_on_write = false;
    WALManager wal(config);

    WALEntry entry;
    entry.type = WALEntryType::CHECKPOINT;
    entry.data = {{"padding", std::string(96, 'x')}};
    wal.append(entry);
    wal.append(entry);

    EXPECT_TRUE(wal.hasCompleteRecoveryReplay());
    EXPECT_LE(wal.readRange(wal.getOldestLSN()).size(), 1u);
    EXPECT_THROW((void)wal.readCompleteHistory(), std::runtime_error);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, StartupRecoveryHonorsExplicitLimits) {
    TemporaryTransactionLog log("wal_recovery_limits");
    const auto directory = log.logPath().parent_path().string();
    {
        WALManagerConfig config;
        config.wal_directory = directory;
        config.sync_on_write = false;
        WALManager wal(config);
        WALEntry entry;
        entry.type = WALEntryType::CHECKPOINT;
        entry.data = nlohmann::json::object();
        wal.append(entry);
        wal.append(entry);
        wal.append(entry);
        ASSERT_TRUE(wal.flushDurable());
    }

    WALManagerConfig bounded;
    bounded.wal_directory = directory;
    bounded.max_recovery_records = 2;
    EXPECT_THROW((void)WALManager(bounded), std::runtime_error);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, RejectsOversizedLogicalEntries) {
    TemporaryTransactionLog log("wal_entry_limit");
    WALManagerConfig config;
    config.wal_directory = log.logPath().parent_path().string();
    config.max_entry_bytes = 128;
    config.sync_on_write = false;
    WALManager wal(config);

    WALEntry entry;
    entry.type = WALEntryType::CHECKPOINT;
    entry.data = {{"padding", std::string(256, 'x')}};
    EXPECT_THROW((void)wal.append(entry), std::runtime_error);
    EXPECT_EQ(wal.getStatistics().total_entries, 0u);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     StorageCheckpointKeepsNextAppendLSNStableAcrossReopen) {
    TemporaryTransactionLog log("wal_checkpoint_lsn");
    const auto directory = log.logPath().parent_path().string();
    LSN expected_next;
    {
        WALManagerConfig config;
        config.wal_directory = directory;
        config.sync_on_write = false;
        WALManager wal(config);
        wal.checkpoint();
        expected_next = wal.getCurrentLSN();
    }

    WALManagerConfig config;
    config.wal_directory = directory;
    config.sync_on_write = false;
    WALManager reopened(config);
    EXPECT_EQ(reopened.getCurrentLSN(), expected_next);
    WALEntry entry;
    entry.type = WALEntryType::CHECKPOINT;
    entry.data = nlohmann::json::object();
    EXPECT_EQ(reopened.append(entry), expected_next);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     FailedPhysicalCheckpointPermanentlyInvalidatesRecoveryReplay) {
    TemporaryTransactionLog log("wal_failed_checkpoint_replay");
    const auto directory = log.logPath().parent_path();
    {
        WALManagerConfig config;
        config.wal_directory = directory.string();
        config.sync_on_write = false;
        WALManager wal(config);
        WALEntry entry;
        entry.type = WALEntryType::CHECKPOINT;
        entry.data = nlohmann::json::object();
        wal.append(entry);
        ASSERT_TRUE(wal.flushDurable());
    }

    const auto first_segment = directory / themis::WALStorage::segmentName(1);
    const auto segment_size = std::filesystem::file_size(first_segment);
    ASSERT_TRUE(std::filesystem::create_directory(
        directory / themis::WALStorage::segmentName(2)));

    WALManagerConfig config;
    config.wal_directory = directory.string();
    config.segment_size = segment_size + 1;
    config.sync_on_write = false;
    WALManager wal(config);
    EXPECT_TRUE(wal.hasCompleteRecoveryReplay());

    ASSERT_GT(wal.checkpoint().offset, 0u);
    EXPECT_FALSE(wal.hasCompleteRecoveryReplay());
    EXPECT_FALSE(wal.flushDurable())
        << "a missing active segment cannot confirm durability";
    EXPECT_FALSE(wal.hasCompleteRecoveryReplay())
        << "a maintenance-checkpoint failure remains irreversible by flush";
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, RecoverWithWALReplaysDurableCommitDecision) {
    const auto wal_dir = (std::filesystem::temp_directory_path() /
                          ("2pc_coord_wal_replay_" +
                           std::to_string(::getpid()) + "_" +
                           std::to_string(
                               std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count())))
                             .string();

    struct WalDirGuard {
        const std::string& path;
        ~WalDirGuard() { std::filesystem::remove_all(path); }
    } guard{wal_dir};

    std::filesystem::create_directories(wal_dir);

    const std::string txn = "wal-txn-replay-commit";
    {
        WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = wal_dir;
        wal_cfg.sync_on_write = true;
        WALManager wal(wal_cfg);

        TwoPhaseCommitParticipant::Config p_cfg;
        p_cfg.wal_directory = temporaryWALDirectory();
        p_cfg.sync_wal_writes = false;
        p_cfg.fencing_manager = testFencingManager("shard-wal");
        auto prepared_participant =
            std::make_unique<TwoPhaseCommitParticipant>(
                "shard-wal", p_cfg, testValidateAndLock,
                testApplyOperations, testReleaseLocks);
        const auto ops = nlohmann::json::array();
        ASSERT_TRUE(prepared_participant->onPrepare(
            txn, "coord-wal-test", opsToPayload(ops, "shard-wal", "coord-wal-test")));
        ASSERT_EQ(prepared_participant->getTransactionState(txn),
                  ParticipantTxnState::PREPARED);

        WALEntry begin_entry;
        begin_entry.type = WALEntryType::BEGIN_TX;
        begin_entry.transaction_id = txn;
        begin_entry.data = {
            {"transaction_id", txn},
            {"coordinator_id", "coord-wal-test"},
            {"shards", nlohmann::json::array({"shard-wal"})}
        };
        wal.append(begin_entry);

        WALEntry decision_entry;
        decision_entry.type = WALEntryType::COMMIT_TX;
        decision_entry.transaction_id = txn;
        decision_entry.data = {
            {"transaction_id", txn},
            {"coordinator_id", "coord-wal-test"},
            {"phase", "decision"},
            {"decision", "commit"}
        };
        wal.append(decision_entry);
        wal.flush();
    }

    RejectingPhaseTwoParticipant participant;

    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory = wal_dir;
    cfg.sync_wal_writes = true;
    cfg.fencing_token_provider = testTokenProvider("coord-wal-test");

    TwoPhaseCommitCoordinator coord("coord-wal-test", cfg);
    coord.registerParticipant("shard-wal", &participant);

    EXPECT_EQ(coord.recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(coord.getStatistics()["recovery_status"], "blocked");
    EXPECT_EQ(coord.getTransactionState(txn), CoordinatorTxnState::COMMIT_DECIDED);
    auto in_doubt = coord.getRecoverableTransactions();
    ASSERT_EQ(in_doubt.size(), 1u);
    EXPECT_TRUE(in_doubt.front().decision_recorded);
    EXPECT_TRUE(in_doubt.front().decision_commit);
    EXPECT_EQ(coord.commit(
        "blocked-until-recovery", {{"shard-wal", nlohmann::json::array()}}).result,
        CoordinatorTxnResult::FAILURE);

    participant.commit_ack = true;
    EXPECT_EQ(coord.recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(coord.getStatistics()["recovery_status"], "complete");
    EXPECT_EQ(coord.getTransactionState(txn), CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(participant.commit_calls, 2);
    EXPECT_EQ(coord.recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(participant.commit_calls, 2);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, BlocksNewTransactionsUntilStartupRecoveryCompletes) {
    TemporaryTransactionLog log("2pc_coord_recovery_must_precede_transactions");
    const auto wal_dir = log.logPath().parent_path().string();
    const std::string in_doubt_txn = "wal-txn-recovery-before-traffic";
    {
        WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = wal_dir;
        wal_cfg.sync_on_write = true;
        WALManager wal(wal_cfg);

        WALEntry begin_entry;
        begin_entry.type = WALEntryType::BEGIN_TX;
        begin_entry.transaction_id = in_doubt_txn;
        begin_entry.data = {
            {"transaction_id", in_doubt_txn},
            {"coordinator_id", "coord-recovery-before-traffic"},
            {"shards", nlohmann::json::array({"shard-wal"})}
        };
        wal.append(begin_entry);

        WALEntry decision_entry;
        decision_entry.type = WALEntryType::COMMIT_TX;
        decision_entry.transaction_id = in_doubt_txn;
        decision_entry.data = {
            {"transaction_id", in_doubt_txn},
            {"coordinator_id", "coord-recovery-before-traffic"},
            {"phase", "decision"},
            {"decision", "commit"}
        };
        wal.append(decision_entry);
    }

    TwoPhaseCommitCoordinator::Config config;
    config.wal_directory = wal_dir;
    config.fencing_token_provider =
        testTokenProvider("coord-recovery-before-traffic");
    config.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    TwoPhaseCommitCoordinator coordinator("coord-recovery-before-traffic", config);
    RejectingPhaseTwoParticipant participant(
        /*prepare_vote=*/true, /*commit_ack=*/true);
    coordinator.registerParticipant("shard-wal", &participant);

    const auto before_recovery = coordinator.commit(
        "new-transaction-before-recovery",
        {{"shard-wal", nlohmann::json::array()}});
    EXPECT_EQ(before_recovery.result, CoordinatorTxnResult::FAILURE);
    EXPECT_EQ(participant.prepare_calls, 0);
    EXPECT_EQ(participant.commit_calls, 0);

    EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(coordinator.getStatistics()["recovery_status"], "complete");
    EXPECT_EQ(participant.commit_calls, 1);

    const auto after_recovery = coordinator.commit(
        "new-transaction-after-recovery",
        {{"shard-wal", nlohmann::json::array()}});
    EXPECT_EQ(after_recovery.result, CoordinatorTxnResult::COMMITTED);
    EXPECT_EQ(participant.prepare_calls, 1);
    EXPECT_EQ(participant.commit_calls, 2);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest,
     ConservativeAbortRemainsInDoubtUntilAcknowledged) {
    const auto wal_dir = (std::filesystem::temp_directory_path() /
                          ("2pc_coord_wal_abort_replay_" +
                           std::to_string(::getpid()) + "_" +
                           std::to_string(
                               std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count())))
                             .string();

    struct WalDirGuard {
        const std::string& path;
        ~WalDirGuard() { std::filesystem::remove_all(path); }
    } guard{wal_dir};

    std::filesystem::create_directories(wal_dir);
    const std::string txn = "wal-txn-conservative-abort";
    {
        WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = wal_dir;
        wal_cfg.sync_on_write = true;
        WALManager wal(wal_cfg);

        WALEntry begin_entry;
        begin_entry.type = WALEntryType::BEGIN_TX;
        begin_entry.transaction_id = txn;
        begin_entry.data = {
            {"transaction_id", txn},
            {"coordinator_id", "coord-wal-abort-test"},
            {"shards", nlohmann::json::array({"shard-abort"})}
        };
        wal.append(begin_entry);
        wal.flush();
    }

    RejectingPhaseTwoParticipant participant(false, true, false);
    TwoPhaseCommitCoordinator::Config cfg;
    cfg.wal_directory = wal_dir;
    cfg.sync_wal_writes = true;
    TwoPhaseCommitCoordinator coord("coord-wal-abort-test", cfg);
    coord.registerParticipant("shard-abort", &participant);

    EXPECT_EQ(coord.recoverInDoubtTransactions(), 0u);
    EXPECT_EQ(coord.getTransactionState(txn), CoordinatorTxnState::ABORT_DECIDED);
    const auto in_doubt = coord.getRecoverableTransactions();
    ASSERT_EQ(in_doubt.size(), 1u);
    EXPECT_TRUE(in_doubt.front().decision_recorded);
    EXPECT_FALSE(in_doubt.front().decision_commit);

    participant.abort_ack = true;
    EXPECT_EQ(coord.recoverInDoubtTransactions(), 1u);
    EXPECT_EQ(coord.getTransactionState(txn), CoordinatorTxnState::COMPLETED);
    EXPECT_EQ(participant.abort_calls, 2);
}

TEST(TwoPhaseCommitCoordinatorRecoveryTest, PersistsDecisionBeforeCompletionWithSyncDisabled) {
    const auto wal_dir = (std::filesystem::temp_directory_path() /
                          ("2pc_coord_wal_order_" +
                           std::to_string(::getpid()) + "_" +
                           std::to_string(
                               std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count())))
                             .string();

    struct WalDirGuard {
        const std::string& path;
        ~WalDirGuard() { std::filesystem::remove_all(path); }
    } guard{wal_dir};

    TwoPhaseCommitParticipant::Config participant_cfg;
    participant_cfg.wal_directory = temporaryWALDirectory();
    participant_cfg.fencing_manager = testFencingManager("shard-wal-order");
    auto participant =
        std::make_unique<TwoPhaseCommitParticipant>(
            "shard-wal-order", participant_cfg, testValidateAndLock,
            testApplyOperations, testReleaseLocks);

    const std::string txn = "wal-txn-decision-order";
    TwoPhaseCommitCoordinator::Config coordinator_cfg;
    coordinator_cfg.wal_directory = wal_dir;
    coordinator_cfg.sync_wal_writes = false;
    coordinator_cfg.fencing_token_provider = testTokenProvider("coord-wal-order");
    coordinator_cfg.commit_timestamp_provider = [](const std::string&) {
        return std::optional<int64_t>{123456789};
    };
    nlohmann::json ops = nlohmann::json::array();
    ops.push_back({{"key", "value"}});
    {
        TwoPhaseCommitCoordinator coordinator("coord-wal-order", coordinator_cfg);
        EXPECT_EQ(coordinator.recoverInDoubtTransactions(), 0u);
        coordinator.registerParticipant("shard-wal-order", participant.get());

        const auto outcome = coordinator.commit(txn, {{"shard-wal-order", ops}});
        ASSERT_TRUE(outcome.committed());
    }

    WALManagerConfig replay_cfg;
    replay_cfg.wal_directory = wal_dir;
    replay_cfg.sync_on_write = false;
    WALManager replay_wal(replay_cfg);
    const auto entries = replay_wal.readRange(LSN{0, 0});
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].type, WALEntryType::BEGIN_TX);
    EXPECT_EQ(entries[1].type, WALEntryType::COMMIT_TX);
    EXPECT_EQ(entries[1].data["phase"], "decision");
    EXPECT_EQ(entries[1].data["decision"], "commit");
    EXPECT_EQ(entries[2].data["phase"], "complete");
}

namespace {

class FakeRecoverableCoordinator
    : public themis::transaction::IRecoverableTwoPhaseCoordinator {
public:
    FakeRecoverableCoordinator(std::string name,
                               std::string backend,
                               size_t before,
                               size_t resolved,
                               size_t after)
        : name_(std::move(name))
        , backend_(std::move(backend))
        , before_(before)
        , resolved_(resolved)
        , after_(after) {}

    size_t recoverInDoubtTransactions() override {
        if (throw_on_recovery_) {
            throw std::runtime_error("synthetic recovery failure");
        }
        recovered_ = true;
        ++recovery_calls_;
        return resolved_;
    }

    std::string recoveryCoordinatorName() const override {
        if (throw_on_name_) {
            throw 42;
        }
        return name_;
    }
    std::string recoveryBackendName() const override { return backend_; }

    std::vector<themis::transaction::RecoverableTwoPhaseTransaction>
    getRecoverableTransactions() const override {
        ++snapshot_calls_;
        if (snapshot_calls_ == fail_snapshot_call_) {
            throw std::runtime_error("synthetic snapshot failure");
        }
        const auto count = recovered_ ? after_ : before_;
        std::vector<themis::transaction::RecoverableTwoPhaseTransaction> txns;
        txns.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            txns.push_back({
                "txn-" + std::to_string(i),
                themis::transaction::RecoverableTwoPhaseState::PREPARED,
                false,
                false
            });
        }
        return txns;
    }

    size_t recoveryCalls() const { return recovery_calls_; }
    size_t snapshotCalls() const { return snapshot_calls_; }
    void failRecovery() { throw_on_recovery_ = true; }
    void failName() { throw_on_name_ = true; }
    void failSnapshotOn(size_t call) { fail_snapshot_call_ = call; }

private:
    std::string name_;
    std::string backend_;
    size_t before_;
    size_t resolved_;
    size_t after_;
    mutable bool recovered_{false};
    size_t recovery_calls_{0};
    mutable size_t snapshot_calls_{0};
    size_t fail_snapshot_call_{0};
    bool throw_on_recovery_{false};
    bool throw_on_name_{false};
};

} // namespace

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, AggregatesCrossCoordinatorRecoveryReport) {
    FakeRecoverableCoordinator c1("coord-a", "WAL", 2, 2, 0);
    FakeRecoverableCoordinator c2("coord-b", "WAL/snapshot", 3, 1, 2);

    auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&c1, &c2});

    ASSERT_EQ(report.coordinator_count, 2u);
    EXPECT_EQ(report.in_doubt_before, 5u);
    EXPECT_EQ(report.resolved, 3u);
    EXPECT_EQ(report.in_doubt_after, 2u);
    EXPECT_TRUE(report.in_doubt_before_known);
    EXPECT_TRUE(report.resolved_known);
    EXPECT_TRUE(report.in_doubt_after_known);
    EXPECT_TRUE(report.startupBlocked());
    ASSERT_EQ(report.coordinators.size(), 2u);
    EXPECT_EQ(report.coordinators[0].coordinator_name, "coord-a");
    EXPECT_EQ(report.coordinators[1].backend_name, "WAL/snapshot");
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, RecoveryExceptionBlocksReadyAndIsReported) {
    FakeRecoverableCoordinator coordinator(
        "failing-coord", "WAL", 1, 0, 1);
    coordinator.failRecovery();
    coordinator.failSnapshotOn(2);

    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&coordinator});

    EXPECT_TRUE(report.recovery_failed);
    EXPECT_FALSE(report.ready_for_service);
    EXPECT_TRUE(report.startupBlocked());
    ASSERT_EQ(report.coordinators.size(), 1u);
    EXPECT_TRUE(report.coordinators.front().recovery_failed);
    EXPECT_EQ(report.coordinators.front().recovery_error,
              "synthetic recovery failure");
    EXPECT_TRUE(report.in_doubt_before_known);
    EXPECT_FALSE(report.resolved_known);
    EXPECT_FALSE(report.in_doubt_after_known);
    EXPECT_EQ(coordinator.snapshotCalls(), 1u);
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, NonStandardMetadataExceptionBlocksAndContinues) {
    FakeRecoverableCoordinator failing("failing", "WAL", 1, 0, 1);
    FakeRecoverableCoordinator healthy("healthy", "WAL", 0, 0, 0);
    failing.failName();

    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&failing, &healthy});

    ASSERT_EQ(report.coordinators.size(), 2u);
    EXPECT_TRUE(report.recovery_failed);
    EXPECT_TRUE(report.startupBlocked());
    EXPECT_EQ(report.coordinators[0].recovery_error, "unknown coordinator exception");
    EXPECT_FALSE(report.in_doubt_before_known);
    EXPECT_EQ(failing.recoveryCalls(), 0u);
    EXPECT_EQ(healthy.recoveryCalls(), 1u);
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, FailedBeforeSnapshotBlocksAndContinues) {
    FakeRecoverableCoordinator failing("failing", "WAL", 1, 0, 1);
    FakeRecoverableCoordinator healthy("healthy", "WAL", 2, 2, 0);
    failing.failSnapshotOn(1);

    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&failing, &healthy});

    ASSERT_EQ(report.coordinators.size(), 2u);
    EXPECT_TRUE(report.recovery_failed);
    EXPECT_TRUE(report.startupBlocked());
    EXPECT_EQ(report.coordinators[0].recovery_error, "synthetic snapshot failure");
    EXPECT_FALSE(report.in_doubt_before_known);
    EXPECT_FALSE(report.resolved_known);
    EXPECT_FALSE(report.in_doubt_after_known);
    EXPECT_EQ(failing.recoveryCalls(), 0u);
    EXPECT_EQ(healthy.recoveryCalls(), 1u);
    EXPECT_TRUE(report.coordinators[1].in_doubt_after_known);
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, FailedAfterSnapshotPreservesKnownResults) {
    FakeRecoverableCoordinator coordinator("coord", "WAL", 2, 1, 1);
    coordinator.failSnapshotOn(2);

    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&coordinator});

    ASSERT_EQ(report.coordinators.size(), 1u);
    EXPECT_TRUE(report.recovery_failed);
    EXPECT_TRUE(report.startupBlocked());
    EXPECT_EQ(report.coordinators[0].recovery_error, "synthetic snapshot failure");
    EXPECT_TRUE(report.in_doubt_before_known);
    EXPECT_TRUE(report.resolved_known);
    EXPECT_FALSE(report.in_doubt_after_known);
    EXPECT_EQ(report.in_doubt_before, 2u);
    EXPECT_EQ(report.resolved, 1u);
    EXPECT_EQ(coordinator.snapshotCalls(), 2u);
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, EmptyRecoveryPassDoesNotBlockStartup) {
    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll({});

    EXPECT_FALSE(report.startupBlocked());
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, MissingCoordinatorBlocksStartup) {
    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll({nullptr});

    EXPECT_FALSE(report.ready_for_service);
    EXPECT_TRUE(report.startupBlocked());
    EXPECT_FALSE(report.in_doubt_before_known);
    EXPECT_FALSE(report.resolved_known);
    EXPECT_FALSE(report.in_doubt_after_known);
}

TEST(GlobalTwoPhaseCommitRecoveryManagerTest, DisabledBackendWithUnresolvedTransactionsBlocksStartup) {
    FakeRecoverableCoordinator coordinator("coord-memory-only", "disabled", 2, 0, 2);

    const auto report =
        themis::transaction::GlobalTwoPhaseCommitRecoveryManager::recoverAll(
            {&coordinator});

    ASSERT_EQ(report.coordinators.size(), 1u);
    EXPECT_EQ(coordinator.recoveryCalls(), 1u);
    EXPECT_EQ(report.coordinators.front().in_doubt_before, 2u);
    EXPECT_EQ(report.coordinators.front().resolved, 0u);
    EXPECT_EQ(report.coordinators.front().in_doubt_after, 2u);
    EXPECT_EQ(report.in_doubt_after, 2u);
    EXPECT_TRUE(report.startupBlocked());
}
