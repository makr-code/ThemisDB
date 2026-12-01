/**
 * @file global_transaction_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Global Transaction Manager — multi-region ACID guarantees
//
// Provides a single coordinator that drives ACID transactions spanning
// multiple geographic regions.  Each region exposes an
// IGlobalRegionParticipant interface; the manager runs a two-phase commit
// across all regions that participate in a given transaction and uses
// TrueTime to assign globally-monotone commit timestamps.
//
// Protocol Flow:
//   1. beginTransaction()  – register regions, obtain a global TXN-ID
//   2. addOperation()      – accumulate per-region operations
//   3. commit()            – 2PC across all regions with TrueTime wait
//      a. Phase 1 PREPARE  – each region locks its rows and votes
//      b. TrueTime stamp   – coordinator waits until timestamp is past
//      c. Phase 2 COMMIT   – each region applies changes
//   4. abort()             – durably decide ABORT; notify regions if PREPARE
//                            may have been sent
//
// Recovery: The manager writes a WAL (BEGIN_TX / COMMIT_TX / ABORT_TX)
// so that an in-doubt transaction can be re-driven after a coordinator
// restart by calling recoverInDoubtTransactions().
//
// Thread-safety:
//   GlobalTransactionManager itself is thread-safe for concurrent callers.
//   A single GlobalTransaction handle must only be used from one thread
//   at a time.
//   Registered participant objects must remain alive while lifecycle or
//   recovery calls that may use them are in progress.

#pragma once

#include "sharding/truetime.h"
#include "sharding/wal_manager.h"
#include "transaction/recoverable_two_phase_coordinator.h"
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace themis::transaction {

// ─────────────────────────────────────────────────────────────────────────────
// Region participant interface
// ─────────────────────────────────────────────────────────────────────────────

class IGlobalRegionParticipant {
public:
    /**
     * @brief IGlobal Region Participant.
     * @return Return value.
     */
    virtual ~IGlobalRegionParticipant() = default;

    [[nodiscard]] virtual bool prepare(
        const std::string&    txn_id,
        const nlohmann::json& ops
    ) = 0;

    /**
     * @brief Commit.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] commit_timestamp Input parameter.
     */
    virtual void commit(
        const std::string& txn_id,
        int64_t            commit_timestamp
    ) = 0;

    /**
     * @brief Abort.
     * @param[in] txn_id Identifier of the txn.
     */
    virtual void abort(const std::string& txn_id) = 0;
};

// ─────────────────────────────────────────────────────────────────────────────
// Result / state types
// ─────────────────────────────────────────────────────────────────────────────

enum class GlobalTxnResult {
    COMMITTED,  ///< All regions committed
    ABORTED,    ///< At least one region voted ABORT (or an error occurred)
    FAILURE       ///< Internal error; transaction state uncertain
};

struct GlobalTxnOutcome {
    GlobalTxnResult result        = GlobalTxnResult::FAILURE;
    std::string     transaction_id;
    std::string     reason;        ///< Populated on ABORTED / FAILURE
    int64_t         commit_timestamp_ns = 0; ///< TrueTime commit timestamp (0 if not committed)

    [[nodiscard]] bool committed() const {
        return result == GlobalTxnResult::COMMITTED;
    }
};

enum class GlobalTxnState {
    ACTIVE,          ///< Coordinator created; Phase 1 not yet sent
    PREPARING,       ///< Phase 1 in progress
    COMMIT_DECIDED,  ///< COMMIT selected; check decision_durable before assuming persistence.
    ABORT_DECIDED,   ///< ABORT selected or recovery is undecided; check decision_durable.
    COMPLETED,       ///< Phase 2 complete; transaction finished
    FAILED           ///< Unrecoverable error
};

struct RegionTxnRecord {
    std::string region_id;
    bool        voted    = false;  ///< true = COMMIT vote
    bool        phase2_acked = false;
};

struct GlobalTxnRecord {
    std::string                  transaction_id;
    GlobalTxnState               state  = GlobalTxnState::ACTIVE;
    std::chrono::steady_clock::time_point started_at;

    std::map<std::string, nlohmann::json> region_ops;

    std::map<std::string, RegionTxnRecord> region_records;

    int64_t commit_timestamp_ns = 0;
    bool decision_durable = false; ///< Confirmed by WAL flush or reconstructed from WAL replay.
    bool lifecycle_in_flight = false; ///< One lifecycle owner, including WAL and Phase-2 I/O.
    bool abort_phase2_needed = true; ///< Conservative for replay; false for an ACTIVE abort.
};

// ─────────────────────────────────────────────────────────────────────────────
// GlobalTransactionManager
// ─────────────────────────────────────────────────────────────────────────────

class GlobalTransactionManager : public IRecoverableTwoPhaseCoordinator {
public:
    struct Config {
        std::string wal_directory;

        bool sync_wal_writes = true;
    };

    /**
     * @brief Global Transaction Manager.
     * @param[in] coordinator_id Identifier of the coordinator.
     * @param[in] truetime Input parameter.
     * @return Return value.
     */
    explicit GlobalTransactionManager(
        const std::string&                          coordinator_id,
        std::shared_ptr<themis::sharding::TrueTime> truetime
    );

    /**
     * @brief Global Transaction Manager.
     * @param[in] coordinator_id Identifier of the coordinator.
     * @param[in] truetime Input parameter.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit GlobalTransactionManager(
        const std::string&                          coordinator_id,
        std::shared_ptr<themis::sharding::TrueTime> truetime,
        const Config&                               config
    );

    ~GlobalTransactionManager() = default;

    // Disable copy; allow move
    GlobalTransactionManager(const GlobalTransactionManager&)            = delete;
    GlobalTransactionManager& operator=(const GlobalTransactionManager&) = delete;


    /**
     * @brief Register Region.
     * @param[in] region_id Identifier of the region.
     * @param[in,out] participant Input/output parameter.
     */
    void registerRegion(
        const std::string&        region_id,
        IGlobalRegionParticipant* participant
    );

    /**
     * @brief Unregister Region.
     * @param[in] region_id Identifier of the region.
     * @return True when the operation succeeds.
     */
    bool unregisterRegion(const std::string& region_id);

    /**
     * @brief Region Count.
     * @return Return value.
     */
    size_t regionCount() const;


    /**
     * @brief Begin Transaction.
     * @param[in] region_ids Input parameter.
     * @return Return value.
     * @throws std::runtime_error when a configured WAL cannot persist BEGIN.
     */
    std::string beginTransaction(const std::vector<std::string>& region_ids);

    /**
     * @brief Add Operation.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] region_id Identifier of the region.
     * @param[in] op Input parameter.
     * @return True when the operation succeeds.
     */
    bool addOperation(
        const std::string&    txn_id,
        const std::string&    region_id,
        const nlohmann::json& op
    );

    /**
     * @brief Commit.
     * @param[in] txn_id Identifier of the txn.
     * @return Commit outcome; FAILURE if no durable decision can be confirmed.
     * @throws No exception is used to report WAL durability failures.
     */
    GlobalTxnOutcome commit(const std::string& txn_id);

    /**
     * @brief Abort.
     * @param[in] txn_id Identifier of the txn.
     * @return True for a completed abort; false for a committed transaction,
     *         a concurrent lifecycle owner, or an incomplete/uncertain abort.
     * @note Once selected, ABORT excludes COMMIT even if WAL durability could
     *       not be confirmed. A later abort() may retry the same decision.
     *       In-process retries skip Phase 2 if the transaction was ACTIVE
     *       when aborted. WAL replay conservatively assumes PREPARE may have
     *       been sent. Participant handlers must tolerate repeated delivery.
     */
    bool abort(const std::string& txn_id);

    // ── Recovery ─────────────────────────────────────────────────────────────

    /**
     * @brief Re-drive durable GlobalTransactionManager phase-2 decisions.
     * @return Number of in-doubt transactions resolved.
     * @throws std::runtime_error when WAL replay fails, COMMIT lacks a positive
     *         signed 64-bit nanosecond timestamp, decision or phase fields
     *         are invalid, decisions conflict, a completion lacks a matching
     *         earlier decision, an ID is empty,
     *         BEGIN is duplicated, or a transaction lacks a preceding BEGIN
     *         with a non-empty region list of strings. This also applies to
     *         completed transactions.
     *         No replayed Phase-2 calls are made for validation errors; callers
     *         must not report service ready after an exception.
     *         Incomplete physical replay throws, including a missing prefix or
     *         LSN gap. Serving-cache eviction alone is not a recovery loss:
     *         startup callbacks maintain compact transaction replay state.
     *         Explicit truncation or an ambiguous write still invalidates it.
     *         An incomplete physical tail causes construction to fail without
     *         truncating it.
     * @note Callers must serialize recovery with transaction lifecycle calls;
     *       it is not an online recovery or admission gate.
     */
    size_t recoverInDoubtTransactions() override;

    [[nodiscard]] std::string recoveryCoordinatorName() const override;

    [[nodiscard]] std::string recoveryBackendName() const override;

    /**
     * @brief Snapshot non-final transactions for recovery reporting.
     * @return Non-final states; a decision transition without confirmed WAL
     *         durability is UNKNOWN and has decision_recorded == false. False
     *         means unconfirmed, not proof that no record reached storage.
     * @note Callers must serialize recovery with transaction lifecycle calls;
     *       this snapshot does not gate service or enforce quiescence.
     */
    [[nodiscard]] std::vector<RecoverableTwoPhaseTransaction>
    getRecoverableTransactions() const override;


    /**
     * @brief Get Transaction State.
     * @param[in] txn_id Identifier of the txn.
     * @return Return value.
     */
    std::optional<GlobalTxnState> getTransactionState(
        const std::string& txn_id
    ) const;

    /**
     * @brief Return access control statistics.
     * @return Access control statistics.
     */
    nlohmann::json getStatistics() const;

private:
    const std::string                         coordinator_id_;
    std::shared_ptr<themis::sharding::TrueTime> truetime_;
    Config                                    config_;

    mutable std::mutex mutex_;
    std::map<std::string, IGlobalRegionParticipant*> regions_;
    std::map<std::string, GlobalTxnRecord>           transactions_;

    std::unique_ptr<themis::sharding::WALManager> wal_;
    mutable std::recursive_mutex wal_replay_mutex_;
    std::map<std::string, GlobalTxnRecord> recovery_transactions_;
    std::map<std::string, bool> recovery_decisions_;
    std::string wal_replay_error_;

    // Statistics
    std::atomic<uint64_t> total_transactions_{0};
    std::atomic<uint64_t> total_commits_{0};
    std::atomic<uint64_t> total_aborts_{0};
    std::atomic<uint64_t> total_errors_{0};

    const std::chrono::steady_clock::time_point start_time_{
        std::chrono::steady_clock::now()
    };

    std::atomic<uint64_t> txn_counter_{0};


    /**
     * @brief Run Phase1.
     * @param[in,out] rec Input/output parameter.
     * @return True when the operation succeeds.
     */
    bool runPhase1(GlobalTxnRecord& rec);

    /**
     * @brief Run Phase2.
     * @param[in,out] rec Input/output parameter.
     * @param[in] do_commit Input parameter.
     */
    bool runPhase2(GlobalTxnRecord& rec, bool do_commit);

    /**
     * @brief Log To WAL.
     * @param[in] type Input parameter.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] data Input parameter.
     * @param force_sync Flush even when asynchronous writes are configured.
     * @return True when the append and any requested flush succeed.
     */
    bool logToWAL(
        themis::sharding::WALEntryType type,
        const std::string&             txn_id,
        const nlohmann::json&          data,
        bool                           force_sync = false
    );

    void applyRecoveryEntry(const themis::sharding::WALEntry& entry);

    /**
     * @brief Generate Transaction Id.
     * @return Return value.
     */
    std::string generateTransactionId();
};

} // namespace themis::transaction
