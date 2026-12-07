/**
 * @file global_transaction_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Global Transaction Manager – multi-region ACID coordinator

#include "transaction/global_transaction_manager.h"
#include "transaction/two_phase_commit_wal_recovery.h"
#include "utils/logger.h"
#include <chrono>
#include <sstream>
#include <iomanip>
#include <stdexcept>

namespace themis::transaction {

namespace {
// Records remain stable while lifecycle calls run: recovery is externally
// serialized, and transactions are not erased after beginTransaction returns.
struct LifecycleGuard {
    explicit LifecycleGuard(std::mutex& mutex) : mutex(mutex) {}
    LifecycleGuard(const LifecycleGuard&) = delete;
    LifecycleGuard& operator=(const LifecycleGuard&) = delete;

    std::mutex& mutex;
    GlobalTxnRecord* record = nullptr;

    ~LifecycleGuard() {
        if (record) {
            std::lock_guard<std::mutex> lock(mutex);
            record->lifecycle_in_flight = false;
        }
    }
};
}

// ─────────────────────────────────────────────────────────────────────────────
// Constructor
// ─────────────────────────────────────────────────────────────────────────────

GlobalTransactionManager::GlobalTransactionManager(
    const std::string&                              coordinator_id,
    std::shared_ptr<themis::sharding::TrueTime>     truetime
)
    : GlobalTransactionManager(coordinator_id, std::move(truetime), Config{})
{
}

GlobalTransactionManager::GlobalTransactionManager(
    const std::string&                              coordinator_id,
    std::shared_ptr<themis::sharding::TrueTime>     truetime,
    const Config&                                   config
)
    : coordinator_id_(coordinator_id)
    , truetime_(std::move(truetime))
    , config_(config)
{
    if (!truetime_) {
        throw std::invalid_argument("GlobalTransactionManager: truetime must not be null");
    }

    if (!config_.wal_directory.empty()) {
        themis::sharding::WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = config_.wal_directory;
        wal_cfg.sync_on_write = config_.sync_wal_writes;
        wal_cfg.reject_incomplete_tail = true;
        wal_cfg.recovery_callback = [this](
            const themis::sharding::WALEntry& entry) {
            std::lock_guard<std::recursive_mutex> lock(wal_replay_mutex_);
            if (!wal_replay_error_.empty()) {
                return true;
            }
            try {
                applyRecoveryEntry(entry);
            } catch (const std::exception& ex) {
                wal_replay_error_ = ex.what();
            }
            return true;
        };
        wal_ = std::make_unique<themis::sharding::WALManager>(wal_cfg);
        THEMIS_INFO("GlobalTransactionManager [{}] WAL initialised at {}",
                    coordinator_id_, config_.wal_directory);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Region management
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Register Region.
 * @param[in] region_id Identifier of the region.
 * @param[in,out] participant Input/output parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), THEMIS_DEBUG().
 */
void GlobalTransactionManager::registerRegion(
    const std::string&        region_id,
    IGlobalRegionParticipant* participant
) {
    if (!participant) {
        throw std::invalid_argument("participant must not be null");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    regions_[region_id] = participant;
    THEMIS_DEBUG("GlobalTransactionManager [{}] registered region {}",
                 coordinator_id_, region_id);
}

/**
 * @brief Unregister Region.
 * @param[in] region_id Identifier of the region.
 * @return True when the operation succeeds.
 * @details Calls: lock(), erase().
 */
bool GlobalTransactionManager::unregisterRegion(const std::string& region_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    return regions_.erase(region_id) > 0;
}

size_t GlobalTransactionManager::regionCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return regions_.size();
}

// ─────────────────────────────────────────────────────────────────────────────
// Transaction lifecycle
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Begin Transaction.
 * @param[in] region_ids Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), lock(), find(), end(), generateTransactionId(), std::chrono::steady_clock::now(), nlohmann::json::array(), std::move().
 */
std::string GlobalTransactionManager::beginTransaction(
    const std::vector<std::string>& region_ids
) {
    if (region_ids.empty()) {
        throw std::invalid_argument("region_ids must not be empty");
    }

    std::lock_guard<std::mutex> lock(mutex_);

    // Validate all regions are registered
    for (const auto& rid : region_ids) {
        if (regions_.find(rid) == regions_.end()) {
            throw std::invalid_argument(
                "GlobalTransactionManager: unknown region: " + rid
            );
        }
    }

    const std::string txn_id = generateTransactionId();

    GlobalTxnRecord rec;
    rec.transaction_id = txn_id;
    rec.state          = GlobalTxnState::ACTIVE;
    rec.started_at     = std::chrono::steady_clock::now();

    for (const auto& rid : region_ids) {
        rec.region_ops[rid]     = nlohmann::json::array();
        RegionTxnRecord& rrec   = rec.region_records[rid];
        rrec.region_id          = rid;
    }

    transactions_[txn_id] = std::move(rec);
    total_transactions_.fetch_add(1, std::memory_order_relaxed);

    const bool begin_persisted = logToWAL(themis::sharding::WALEntryType::BEGIN_TX, txn_id, {
        {"transaction_id", txn_id},
        {"coordinator_id", coordinator_id_},
        {"regions", region_ids}
    }, true);
    if (wal_ && !begin_persisted) {
        transactions_.erase(txn_id);
        total_transactions_.fetch_sub(1, std::memory_order_relaxed);
        throw std::runtime_error("GlobalTransactionManager: BEGIN record was not durable");
    }

    THEMIS_DEBUG("GlobalTransactionManager [{}] began txn {} across {} region(s)",
                 coordinator_id_, txn_id,region_ids.size());
    return txn_id;
}

/**
 * @brief Add Operation.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] region_id Identifier of the region.
 * @param[in] op Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), THEMIS_WARN(), push_back().
 */
bool GlobalTransactionManager::addOperation(
    const std::string&    txn_id,
    const std::string&    region_id,
    const nlohmann::json& op
) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        THEMIS_WARN("GlobalTransactionManager [{}] addOperation: unknown txn {}",
                    coordinator_id_, txn_id);
        return false;
    }

    auto& rec = it->second;
    if (rec.state != GlobalTxnState::ACTIVE) {
        THEMIS_WARN("GlobalTransactionManager [{}] addOperation: txn {} not ACTIVE",
                    coordinator_id_, txn_id);
        return false;
    }

    auto ops_it = rec.region_ops.find(region_id);
    if (ops_it == rec.region_ops.end()) {
        THEMIS_WARN("GlobalTransactionManager [{}] addOperation: region {} not in txn {}",
                    coordinator_id_, region_id, txn_id);
        return false;
    }

    ops_it->second.push_back(op);
    return true;
}

/**
 * @brief Commit.
 * @param[in] txn_id Identifier of the txn.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), lock(), find(), end(), fetch_add(), runPhase1(), now(), count().
 */
GlobalTxnOutcome GlobalTransactionManager::commit(const std::string& txn_id) {
    GlobalTxnOutcome outcome;
    outcome.transaction_id = txn_id;
    LifecycleGuard owner{mutex_};

    const auto t0 = std::chrono::steady_clock::now();

    bool all_prepared = false;
    int64_t commit_ts = 0;
    GlobalTxnRecord prepare_snapshot;

    {
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = transactions_.find(txn_id);
        if (it == transactions_.end()) {
            outcome.result = GlobalTxnResult::FAILURE;
            outcome.reason = "transaction not found";
            total_errors_.fetch_add(1, std::memory_order_relaxed);
            return outcome;
        }

        auto& rec = it->second;

        if (rec.state == GlobalTxnState::COMPLETED) {
            // Idempotent: return the original outcome based on whether a commit
            // timestamp was recorded (only set on the COMMIT path).
            if (rec.commit_timestamp_ns != 0) {
                outcome.result              = GlobalTxnResult::COMMITTED;
                outcome.commit_timestamp_ns = rec.commit_timestamp_ns;
            } else {
                outcome.result = GlobalTxnResult::ABORTED;
                outcome.reason = "transaction was previously aborted";
            }
            return outcome;
        }
        if (rec.state != GlobalTxnState::ACTIVE) {
            outcome.result = GlobalTxnResult::FAILURE;
            outcome.reason = "transaction already in progress or failed";
            total_errors_.fetch_add(1, std::memory_order_relaxed);
            return outcome;
        }

        if (!wal_) {
            outcome.result = GlobalTxnResult::FAILURE;
            outcome.reason = "durable WAL is required before preparing participants";
            total_errors_.fetch_add(1, std::memory_order_relaxed);
            return outcome;
        }

        // ── Phase 1: PREPARE ────────────────────────────────────────────────
        rec.lifecycle_in_flight = true;
        owner.record = &rec;
        rec.abort_phase2_needed = true;
        rec.state = GlobalTxnState::PREPARING;
        prepare_snapshot = rec;
    }

    // Phase-1 participant callbacks may perform storage or network I/O and
    // must not hold the coordinator's admission/state mutex while doing so.
    all_prepared = runPhase1(prepare_snapshot);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& rec = transactions_.at(txn_id);
        for (auto& [region_id, snapshot_region] : prepare_snapshot.region_records) {
            if (auto it = rec.region_records.find(region_id);
                it != rec.region_records.end()) {
                it->second.voted = snapshot_region.voted;
            }
        }
        rec.state = all_prepared
            ? GlobalTxnState::COMMIT_DECIDED
            : GlobalTxnState::ABORT_DECIDED;

        if (all_prepared) {
            // Assign TrueTime timestamp while holding the lock (snapshot only)
            const auto interval = truetime_->now();
            commit_ts                 = static_cast<int64_t>(interval.latest.count());
            rec.commit_timestamp_ns   = commit_ts;
        }
    }

    // ── TrueTime commit-wait (outside lock to avoid blocking other ops) ──────
    if (all_prepared) {
        // External consistency: wait until commit_ts is definitely in the past
        truetime_->waitUntil(std::chrono::nanoseconds(commit_ts));
    }

    // Log the Phase 2 decision outside the lock (WAL I/O may block)
    const auto decision_type = all_prepared
        ? themis::sharding::WALEntryType::COMMIT_TX
        : themis::sharding::WALEntryType::ABORT_TX;
    if (!logToWAL(
        decision_type,
        txn_id,
        {
            {"transaction_id", txn_id},
            {"coordinator_id", coordinator_id_},
            {"decision",       all_prepared ? "commit" : "abort"},
            {"commit_timestamp_ns", commit_ts}
        },
        true)) {
        outcome.result = GlobalTxnResult::FAILURE;
        outcome.reason = "durable transaction decision could not be confirmed; participants remain unresolved";
        total_errors_.fetch_add(1, std::memory_order_relaxed);
        THEMIS_ERROR("GlobalTransactionManager [{}] txn {} decision was not confirmed durable; "
                     "Phase-2 delivery suppressed",
                     coordinator_id_, txn_id);
        return outcome;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        transactions_.at(txn_id).decision_durable = true;
    }

    // ── Phase 2: COMMIT or ABORT ─────────────────────────────────────────
    // Wave 4C T3: Snapshot the record under the lock, then release before
    // Phase-2 delivery. This prevents holding the global mutex while blocking
    // on potentially slow region commit/abort RPCs.
    GlobalTxnRecord rec_snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        rec_snapshot = transactions_.at(txn_id);  // copy snapshot
    }
    // Deliver Phase-2 outside the global lock (no mutex held during RPC calls).
    if (!runPhase2(rec_snapshot, all_prepared)) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& rec = transactions_.at(txn_id);
        for (auto& [region_id, snap_rrec] : rec_snapshot.region_records) {
            if (auto it = rec.region_records.find(region_id); it != rec.region_records.end()) {
                it->second.phase2_acked = snap_rrec.phase2_acked;
            }
        }
        rec.state = all_prepared
            ? GlobalTxnState::COMMIT_DECIDED
            : GlobalTxnState::ABORT_DECIDED;
        outcome.result = GlobalTxnResult::FAILURE;
        outcome.reason = "Phase-2 delivery incomplete; transaction remains unresolved";
        total_errors_.fetch_add(1, std::memory_order_relaxed);
        return outcome;
    }

    if (!logToWAL(decision_type, txn_id, {
            {"transaction_id", txn_id},
            {"coordinator_id", coordinator_id_},
            {"phase", "complete"}
        }, true)) {
        outcome.result = GlobalTxnResult::FAILURE;
        outcome.reason = "Phase-2 completed but its completion record was not confirmed durable";
        total_errors_.fetch_add(1, std::memory_order_relaxed);
        return outcome;
    }

    // Re-acquire to persist the COMPLETED state.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& rec = transactions_.at(txn_id);
        // Merge back acked flags from the snapshot (runPhase2 updates the copy).
        for (auto& [region_id, snap_rrec] : rec_snapshot.region_records) {
            if (auto it = rec.region_records.find(region_id); it != rec.region_records.end()) {
                it->second.phase2_acked = snap_rrec.phase2_acked;
            }
        }
        rec.state = GlobalTxnState::COMPLETED;
    }

    const double total_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    if (all_prepared) {
        total_commits_.fetch_add(1, std::memory_order_relaxed);
        outcome.result              = GlobalTxnResult::COMMITTED;
        outcome.commit_timestamp_ns = commit_ts;
        THEMIS_INFO("GlobalTransactionManager [{}] txn {} COMMITTED (ts={}ns, elapsed={:.1f}ms)",
                    coordinator_id_, txn_id, commit_ts, total_ms);
    } else {
        total_aborts_.fetch_add(1, std::memory_order_relaxed);
        outcome.result = GlobalTxnResult::ABORTED;
        outcome.reason = "one or more regions voted ABORT";
        THEMIS_INFO("GlobalTransactionManager [{}] txn {} ABORTED (elapsed={:.1f}ms)",
                    coordinator_id_, txn_id, total_ms);
    }

    return outcome;
}

/**
 * @brief Abort.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), THEMIS_WARN(), runPhase2(), fetch_add(), logToWAL(), THEMIS_INFO().
 */
bool GlobalTransactionManager::abort(const std::string& txn_id) {
    LifecycleGuard owner{mutex_};
    GlobalTxnRecord rec_snapshot;
    bool phase2_needed = false;
    bool decision_durable = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = transactions_.find(txn_id);
        if (it == transactions_.end()) {
            THEMIS_WARN("GlobalTransactionManager [{}] abort: unknown txn {}",
                        coordinator_id_, txn_id);
            return false;
        }

        auto& rec = it->second;

        if (rec.state == GlobalTxnState::COMPLETED) {
            return rec.commit_timestamp_ns == 0;
        }
        if (rec.lifecycle_in_flight || rec.state == GlobalTxnState::COMMIT_DECIDED ||
            rec.state == GlobalTxnState::FAILED) {
            return false;
        }
        if (rec.state != GlobalTxnState::ACTIVE &&
            rec.state != GlobalTxnState::PREPARING &&
            rec.state != GlobalTxnState::ABORT_DECIDED) {
            return false;
        }

        // Copy before claiming so a failed allocation leaves the record intact.
        rec_snapshot = rec;
        if (rec.state == GlobalTxnState::ACTIVE) {
            rec.abort_phase2_needed = false;
        }
        phase2_needed = rec.abort_phase2_needed;
        decision_durable = rec.decision_durable;
        rec.state = GlobalTxnState::ABORT_DECIDED;
        rec.lifecycle_in_flight = true;
        owner.record = &rec;
    }

    if (wal_ && !decision_durable &&
        !logToWAL(themis::sharding::WALEntryType::ABORT_TX, txn_id,
                  {{"decision", "abort"}}, true)) {
        THEMIS_ERROR("GlobalTransactionManager [{}] txn {} ABORT decision was not "
                     "confirmed durable; Phase-2 delivery suppressed",
                     coordinator_id_, txn_id);
        return false;
    }
    if (!wal_ && phase2_needed) {
        return false;
    }
    if (wal_ && !decision_durable) {
        std::lock_guard<std::mutex> lock(mutex_);
        owner.record->decision_durable = true;
    }

    // Broadcast ABORT to all participants that may have PREPAREd
    // (outside the global lock — no mutex held during RPC calls).
    if (phase2_needed && !runPhase2(rec_snapshot, /*do_commit=*/false)) {
        return false;
    }

    if (wal_ &&
        !logToWAL(themis::sharding::WALEntryType::ABORT_TX, txn_id, {
            {"transaction_id", txn_id},
            {"coordinator_id", coordinator_id_},
            {"phase", "complete"}
        }, true)) {
        return false;
    }

    // Re-acquire to persist the COMPLETED state.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = transactions_.find(txn_id);
        if (it == transactions_.end()) {
            return false; // Transaction was removed (concurrent cleanup)
        }
        
        auto& rec = it->second;
        if (rec.state == GlobalTxnState::COMPLETED) {
            return true; // Already completed by concurrent caller
        }
        
        // Merge back acked flags from the snapshot (runPhase2 updates the copy).
        for (auto& [region_id, snap_rrec] : rec_snapshot.region_records) {
            if (auto region_it = rec.region_records.find(region_id); region_it != rec.region_records.end()) {
                region_it->second.phase2_acked = snap_rrec.phase2_acked;
            }
        }
        rec.state = GlobalTxnState::COMPLETED;
    }

    total_aborts_.fetch_add(1, std::memory_order_relaxed);

    THEMIS_INFO("GlobalTransactionManager [{}] txn {} explicitly ABORTED",
                coordinator_id_, txn_id);
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Recovery
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Recover In Doubt Transactions.
 * @return Return value.
 * @details Requires complete physical replay and a confirmed durable tail.
 *          Compact callback state remains usable after serving-cache eviction.
 */
size_t GlobalTransactionManager::recoverInDoubtTransactions() {
    if (!wal_) {
      return 0;
    }

    THEMIS_INFO("GlobalTransactionManager [{}] recovering from WAL…", coordinator_id_);

    size_t resolved = 0;

    try {
        std::map<std::string, GlobalTxnRecord> recovered;
        std::map<std::string, bool> decisions;
        {
            std::lock_guard<std::recursive_mutex> replay_lock(wal_replay_mutex_);
            if (!wal_replay_error_.empty()) {
                throw std::runtime_error(wal_replay_error_);
            }
            if (!wal_->hasCompleteRecoveryReplay()) {
                throw std::runtime_error(
                    "physical WAL replay is incomplete; reconciliation required");
            }
            if (!wal_->flushDurable()) {
                throw std::runtime_error("cannot confirm WAL durability before recovery");
            }
            recovered = recovery_transactions_;
            decisions = recovery_decisions_;
        }

        // Wave 4C T3: Process each transaction's Phase-2 outside the global mutex.
        // Collect those needing Phase-2 while holding lock, then release.
        std::vector<std::pair<std::string, bool>> phase2_list;  // (txn_id, do_commit)
        {
            std::lock_guard<std::mutex> lock(mutex_);

            for (auto& [tid, rec] : recovered) {
                if (rec.state == GlobalTxnState::COMPLETED) {
                    transactions_[tid] = rec;
                    continue;
                }

                const auto dit = decisions.find(tid);
                if (dit == decisions.end()) {
                    THEMIS_WARN("GlobalTransactionManager [{}] in-doubt txn {} has no "
                                "decision – marking ABORT (manual resolution may be required)",
                                coordinator_id_, tid);
                    rec.state         = GlobalTxnState::ABORT_DECIDED;
                    transactions_[tid] = rec;
                    continue;
                }

                const bool do_commit = dit->second;
                rec.state = do_commit
                    ? GlobalTxnState::COMMIT_DECIDED
                    : GlobalTxnState::ABORT_DECIDED;
                rec.decision_durable = true;

                THEMIS_WARN("GlobalTransactionManager [{}] re-driving in-doubt txn {} "
                            "with decision {}",
                            coordinator_id_, tid, do_commit ? "COMMIT" : "ABORT");

                transactions_[tid] = rec;
                phase2_list.push_back({tid, do_commit});
            }
        }

        // Now process Phase-2 calls outside the global mutex
        for (const auto& [tid, do_commit] : phase2_list) {
            GlobalTxnRecord rec_snapshot;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = transactions_.find(tid);
                if (it == transactions_.end()) {
                    // Transaction was removed, skip
                    continue;
                }
                
                auto& rec = it->second;
                // Check if state is still COMMIT_DECIDED or ABORT_DECIDED (not completed by concurrent caller)
                if (rec.state == GlobalTxnState::COMPLETED) {
                    // Already processed by concurrent path (e.g., abort() or another recovery)
                    ++resolved;
                    continue;
                }
                
                rec_snapshot = rec;  // snapshot under lock
            }

            // Deliver Phase-2 outside the lock
            const bool phase2_ok = runPhase2(rec_snapshot, do_commit);
            const auto completion_type = do_commit
                ? themis::sharding::WALEntryType::COMMIT_TX
                : themis::sharding::WALEntryType::ABORT_TX;
            const bool completion_durable = phase2_ok &&
                logToWAL(completion_type, tid, {
                    {"transaction_id", tid},
                    {"coordinator_id", coordinator_id_},
                    {"phase", "complete"},
                    {"recovery", true}
                }, true);

            // Re-acquire to persist the COMPLETED state
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = transactions_.find(tid);
                if (it == transactions_.end()) {
                    continue;
                }

                auto& rec = it->second;
                if (!phase2_ok || !completion_durable) {
                    rec.state = do_commit
                        ? GlobalTxnState::COMMIT_DECIDED
                        : GlobalTxnState::ABORT_DECIDED;
                    continue;
                }
                // Double-check state hasn't been finalized by concurrent caller
                if (rec.state == GlobalTxnState::COMPLETED) {
                    ++resolved;
                    continue;
                }
                
                // Merge back acked flags from the snapshot
                for (auto& [region_id, snap_rrec] : rec_snapshot.region_records) {
                    if (auto region_it = rec.region_records.find(region_id); region_it != rec.region_records.end()) {
                        region_it->second.phase2_acked = snap_rrec.phase2_acked;
                    }
                }
                rec.state = GlobalTxnState::COMPLETED;
            }

            ++resolved;
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("GlobalTransactionManager [{}] WAL recovery failed closed: {}",
                     coordinator_id_, e.what());
        throw std::runtime_error(
            "GlobalTransactionManager WAL recovery failed closed: " +
            std::string(e.what()));
    }

    THEMIS_INFO("GlobalTransactionManager [{}] recovery complete – {} in-doubt txn(s) resolved",
                coordinator_id_, resolved);
    return resolved;
}

std::string GlobalTransactionManager::recoveryCoordinatorName() const {
    return "GlobalTransactionManager";
}

std::string GlobalTransactionManager::recoveryBackendName() const {
    return wal_ ? "WAL" : "disabled";
}

std::vector<RecoverableTwoPhaseTransaction>
GlobalTransactionManager::getRecoverableTransactions() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<RecoverableTwoPhaseTransaction> result = {};

    for (const auto& [txn_id, rec] : transactions_) {
        if (rec.state == GlobalTxnState::COMPLETED) {
            continue;
        }

        RecoverableTwoPhaseTransaction rt;
        rt.transaction_id = txn_id;

        switch (rec.state) {
        case GlobalTxnState::ACTIVE:
            rt.state = RecoverableTwoPhaseState::ACTIVE;
            break;
        case GlobalTxnState::PREPARING:
            rt.state = RecoverableTwoPhaseState::PREPARING;
            break;
        case GlobalTxnState::COMMIT_DECIDED:
            if (rec.decision_durable) {
                rt.state             = RecoverableTwoPhaseState::COMMITTING;
                rt.decision_recorded = true;
                rt.decision_commit   = true;
            }
            break;
        case GlobalTxnState::ABORT_DECIDED:
            if (rec.decision_durable) {
                rt.state             = RecoverableTwoPhaseState::ABORTING;
                rt.decision_recorded = true;
                rt.decision_commit   = false;
            }
            break;
        case GlobalTxnState::FAILED:
            rt.state = RecoverableTwoPhaseState::FAILED;
            break;
        default:
            rt.state = RecoverableTwoPhaseState::UNKNOWN;
            break;
        }

        result.push_back(std::move(rt));
    }

    return result;
}

// ─────────────────────────────────────────────────────────────────────────────
// Introspection
// ─────────────────────────────────────────────────────────────────────────────

std::optional<GlobalTxnState>
GlobalTransactionManager::getTransactionState(const std::string& txn_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
      return std::nullopt;
    }
    return it->second.state;
}

nlohmann::json GlobalTransactionManager::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    size_t active    = 0;
    size_t completed = 0;
    for (const auto& [tid, rec] : transactions_) {
        if (rec.state == GlobalTxnState::COMPLETED) {
          ++completed;
        }
        else                                         ++active;
    }

    const auto uptime = std::chrono::steady_clock::now() - start_time_;
    return {
        {"coordinator_id",         coordinator_id_},
        {"uptime_seconds",         static_cast<uint64_t>(
                                       std::chrono::duration_cast<std::chrono::seconds>(uptime).count())},
        {"registered_regions",regions_.size()},
        {"total_transactions",     total_transactions_.load()},
        {"total_commits",          total_commits_.load()},
        {"total_aborts",           total_aborts_.load()},
        {"total_errors",           total_errors_.load()},
        {"active_transactions",    active},
        {"completed_transactions", completed}
    };
}

/**
 * @brief Run PREPARE against a snapshot without holding the manager mutex.
 * @param[in,out] rec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: find(), end(), THEMIS_ERROR(), count(), at(), nlohmann::json::array(), prepare(), what().
 */

bool GlobalTransactionManager::runPhase1(GlobalTxnRecord& rec) {
    bool all_voted_commit = true;
    decltype(regions_) region_snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        region_snapshot = regions_;
    }

    for (auto& [region_id, rrec] : rec.region_records) {
        auto pit = region_snapshot.find(region_id);
        if (pit == region_snapshot.end()) {
            THEMIS_ERROR("GlobalTransactionManager [{}] Phase 1 – region {} not found for txn {}",
                         coordinator_id_, region_id, rec.transaction_id);
            rrec.voted = false;
            all_voted_commit = false;
            continue;
        }

        const nlohmann::json& ops = rec.region_ops.count(region_id)
            ? rec.region_ops.at(region_id)
            : nlohmann::json::array();

        bool vote = false;
        try {
            vote = pit->second->prepare(rec.transaction_id, ops);
        } catch (const std::exception& e) {
            THEMIS_ERROR("GlobalTransactionManager [{}] Phase 1 – region {} threw on PREPARE "
                         "for txn {}: {}",
                         coordinator_id_, region_id, rec.transaction_id, e.what());
            vote = false;
        }

        rrec.voted = vote;
        if (!vote) {
            THEMIS_INFO("GlobalTransactionManager [{}] region {} voted ABORT for txn {}",
                        coordinator_id_, region_id, rec.transaction_id);
            all_voted_commit = false;
        }
    }

    return all_voted_commit;
}

/**
 * @brief Run Phase2.
 * @param[in,out] rec Input/output parameter.
 * @param[in] do_commit Input parameter.
 * @return True only when every required region acknowledges Phase-2.
 * @details Calls: find(), end(), THEMIS_WARN(), commit(), abort(), THEMIS_ERROR(), what().
 */
bool GlobalTransactionManager::runPhase2(GlobalTxnRecord& rec, bool do_commit) {
    bool all_acked = true;
    for (auto& [region_id, rrec] : rec.region_records) {
        IGlobalRegionParticipant* participant = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto pit = regions_.find(region_id);
            if (pit != regions_.end()) {
                participant = pit->second;
            }
        }
        if (!participant) {
            THEMIS_WARN("GlobalTransactionManager [{}] Phase 2 – region {} not found for txn {} "
                        "(region may have been unregistered)",
                        coordinator_id_, region_id, rec.transaction_id);
            all_acked = false;
            continue;
        }

        try {
            if (do_commit) {
                participant->commit(rec.transaction_id, rec.commit_timestamp_ns);
            } else {
                participant->abort(rec.transaction_id);
            }
            rrec.phase2_acked = true;
        } catch (const std::exception& e) {
            all_acked = false;
            THEMIS_ERROR("GlobalTransactionManager [{}] Phase 2 – region {} threw on {} "
                         "for txn {}: {}",
                         coordinator_id_, region_id,
                         do_commit ? "COMMIT" : "ABORT",
                         rec.transaction_id, e.what());
        }
    }
    return all_acked;
}

/**
 * @brief Log To WAL.
 * @param[in] type Input parameter.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] data Input parameter.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), append(), flushDurable(), THEMIS_ERROR(), what().
 */
bool GlobalTransactionManager::logToWAL(
    themis::sharding::WALEntryType type,
    const std::string&             txn_id,
    const nlohmann::json&          data,
    bool                           force_sync
) {
    if (!wal_) {
      return false;
    }

    std::lock_guard<std::recursive_mutex> replay_lock(wal_replay_mutex_);
    try {
        themis::sharding::WALEntry entry;
        entry.type           = type;
        entry.transaction_id = txn_id;
        entry.timestamp      = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count()
        );
        entry.data = data;

        wal_->append(entry);
        if ((config_.sync_wal_writes || force_sync) && !wal_->flushDurable()) {
            return false;
        }
        applyRecoveryEntry(entry);
        return true;
    } catch (const std::exception& e) {
        wal_replay_error_ = std::string("live WAL replay reconstruction failed: ") +
                            e.what();
        THEMIS_ERROR("GlobalTransactionManager [{}] WAL write failed for txn {}: {}",
                     coordinator_id_, txn_id, e.what());
        return false;
    }
}

void GlobalTransactionManager::applyRecoveryEntry(
    const themis::sharding::WALEntry& entry
) {
    const std::string& tid = entry.transaction_id;
    if (tid.empty()) {
        if (entry.type == themis::sharding::WALEntryType::BEGIN_TX ||
            entry.type == themis::sharding::WALEntryType::COMMIT_TX ||
            entry.type == themis::sharding::WALEntryType::ABORT_TX) {
            throw std::runtime_error("transaction WAL record has no transaction ID");
        }
        return;
    }

    if (entry.type == themis::sharding::WALEntryType::BEGIN_TX) {
        if (recovery_transactions_.contains(tid)) {
            throw std::runtime_error("duplicate BEGIN for transaction " + tid);
        }
        if (!entry.data.contains("regions") || !entry.data.at("regions").is_array() ||
            entry.data.at("regions").empty()) {
            throw std::runtime_error(
                "BEGIN record missing region participants for transaction " + tid);
        }
        auto& record = recovery_transactions_[tid];
        record.transaction_id = tid;
        record.state = GlobalTxnState::ACTIVE;
        record.started_at = std::chrono::steady_clock::now();
        for (const auto& region : entry.data.at("regions")) {
            const auto region_id = region.get<std::string>();
            record.region_ops[region_id] = nlohmann::json::array();
            RegionTxnRecord region_record;
            region_record.region_id = region_id;
            record.region_records[region_id] = region_record;
        }
        return;
    }

    if (entry.type == themis::sharding::WALEntryType::COMMIT_TX) {
        if (!recovery_transactions_.contains(tid)) {
            throw std::runtime_error("COMMIT record without BEGIN for transaction " + tid);
        }
        const auto phase = entry.data.value("phase", "");
        if (!phase.empty() && phase != "complete") {
            throw std::runtime_error("invalid COMMIT phase for transaction " + tid);
        }
        if (phase == "complete") {
            if (entry.data.contains("decision") &&
                entry.data.at("decision") != "commit") {
                throw std::runtime_error(
                    "conflicting COMMIT completion for transaction " + tid);
            }
            const auto decision = recovery_decisions_.find(tid);
            if (decision == recovery_decisions_.end() || !decision->second) {
                throw std::runtime_error(
                    "COMMIT completion without matching decision for transaction " + tid);
            }
            recovery_transactions_.at(tid).state = GlobalTxnState::COMPLETED;
            return;
        }
        if (entry.data.value("decision", "") != "commit") {
            throw std::runtime_error("invalid COMMIT decision for transaction " + tid);
        }
        if (!entry.data.contains("commit_timestamp_ns")) {
            throw std::runtime_error(
                "COMMIT decision missing commit_timestamp_ns for transaction " + tid);
        }
        const auto timestamp =
            themis::transaction::detail::positive2PCCommitTimestamp(
                entry.data.at("commit_timestamp_ns"));
        const auto previous = recovery_decisions_.find(tid);
        if (previous != recovery_decisions_.end() &&
            (!previous->second ||
             recovery_transactions_.at(tid).commit_timestamp_ns != timestamp)) {
            throw std::runtime_error(
                "conflicting COMMIT decision for transaction " + tid);
        }
        recovery_transactions_.at(tid).commit_timestamp_ns = timestamp;
        recovery_decisions_[tid] = true;
        recovery_transactions_.at(tid).state = GlobalTxnState::COMMIT_DECIDED;
        return;
    }

    if (entry.type == themis::sharding::WALEntryType::ABORT_TX) {
        if (!recovery_transactions_.contains(tid)) {
            throw std::runtime_error("ABORT record without BEGIN for transaction " + tid);
        }
        const auto phase = entry.data.value("phase", "");
        if (!phase.empty() && phase != "complete") {
            throw std::runtime_error("invalid ABORT phase for transaction " + tid);
        }
        if (phase == "complete") {
            if (entry.data.contains("decision") &&
                entry.data.at("decision") != "abort") {
                throw std::runtime_error(
                    "conflicting ABORT completion for transaction " + tid);
            }
            const auto decision = recovery_decisions_.find(tid);
            if (decision == recovery_decisions_.end() || decision->second) {
                throw std::runtime_error(
                    "ABORT completion without matching decision for transaction " + tid);
            }
            recovery_transactions_.at(tid).state = GlobalTxnState::COMPLETED;
            return;
        }
        if (entry.data.value("decision", "") != "abort") {
            throw std::runtime_error("invalid ABORT decision for transaction " + tid);
        }
        const auto previous = recovery_decisions_.find(tid);
        if (previous != recovery_decisions_.end() && previous->second) {
            throw std::runtime_error("conflicting ABORT decision for transaction " + tid);
        }
        recovery_decisions_[tid] = false;
        recovery_transactions_.at(tid).state = GlobalTxnState::ABORT_DECIDED;
    }
}

/**
 * @brief Generate Transaction Id.
 * @return Return value.
 * @details Calls: fetch_add(), std::chrono::system_clock::now(), time_since_epoch(), count(), str().
 */
std::string GlobalTransactionManager::generateTransactionId() {
    const uint64_t counter = txn_counter_.fetch_add(1, std::memory_order_relaxed);
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    std::ostringstream oss = {};
    oss << "gtxn-" << coordinator_id_ << "-" << now_ms << "-" << counter;
    return oss.str();
}

} // namespace themis::transaction
