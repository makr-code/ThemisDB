/**
 * @file distributed_transaction.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Distributed Transaction Coordinator with Two-Phase Commit (2PC)
//
// CC-5 NOTE: ThemisDB contains three independent 2PC implementations with
// different state machines, WAL integration depths, and recovery logic:
//   1. two_phase_commit_coordinator.cpp  — standalone coordinator
//   2. cross_shard_transaction.cpp       — CrossShardTransactionCoordinator
//   3. distributed_transaction.cpp       (this file) — DistributedTransactionCoordinator
// A transaction begun with one coordinator CANNOT be recovered by another.
// Future work: unify under a single 2PC engine (Target: v2.0.0).
//
// This implementation provides ACID guarantees for transactions spanning multiple
// shards using the classical 2PC protocol enhanced with TrueTime for external
// consistency.
//
// Key Features:
// - Two-phase commit protocol (PREPARE → COMMIT/ABORT)
// - TrueTime integration for globally consistent timestamps
// - Parallel participant communication for better performance
// - Snapshot isolation for read-only transactions (wait-free)
// - Configurable timeouts and retry logic
//
// Protocol Flow:
//   1. BEGIN: Create transaction, register participants
//   2. OPERATIONS: Accumulate operations per shard
//   3. COMMIT:
//      a. Phase 1 (PREPARE): All participants vote COMMIT or ABORT
//      b. Assign TrueTime commit timestamp
//      c. Wait until timestamp is in the past (external consistency)
//      d. Phase 2 (COMMIT): Apply changes with timestamp
//   4. Transaction complete (COMMITTED or ABORTED)
//
// For detailed documentation, see docs/DISTRIBUTED_TRANSACTIONS.md

#include "sharding/distributed_transaction.h"
#include "sharding/wal_logging_helper.h"
#include "sharding/shard_rpc_client.h"
#include "sharding/metrics_registry.h"
#include "sharding/prometheus_metrics.h"
#include "transaction/two_phase_commit_wal_recovery.h"
#include "utils/logger.h"
#include "utils/thread_join_utils.h"
#include <random>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <set>
#include <map>
#include <unordered_map>
#include <chrono>
#include <future>

namespace themis::sharding {

/**
 * @brief Helper: return the configured coordinator ID, falling back to "default"
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: empty().
 */
static inline std::string coordinatorLabel(const DistributedTransactionCoordinator::Config& cfg) {
    return cfg.coordinator_id.empty() ? "default" : cfg.coordinator_id;
}

/**
 * @brief Is Usable Shard Endpoint.
 * @param[in] endpoint Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), rfind().
 */
static inline bool isUsableShardEndpoint(const std::string& endpoint) {
    return !endpoint.empty() && endpoint.rfind("shard://", 0) != 0;
}

/**
 * @brief Recovery Wal Component Id.
 * @param[in] cfg Input parameter.
 * @return Return value.
 * @details Calls: empty().
 */
static inline std::string_view recoveryWalComponentId(
    const DistributedTransactionCoordinator::Config& cfg
) {
    return cfg.coordinator_id.empty() ? std::string_view{"default"} : std::string_view{cfg.coordinator_id};
}

static void validateDistributedRecoveryEntry(
    const themis::transaction::TwoPhaseCommitWALRecovery::RecoveredTransactions& history,
    const WALEntry& entry
) {
    if (entry.type != WALEntryType::BEGIN_TX &&
        entry.type != WALEntryType::PREPARE_TX &&
        entry.type != WALEntryType::COMMIT_TX &&
        entry.type != WALEntryType::ABORT_TX) {
        return;
    }
    if (entry.transaction_id.empty() || !entry.data.is_object()) {
        throw std::runtime_error("invalid distributed coordinator WAL transaction metadata");
    }
    const auto previous = history.find(entry.transaction_id);
    const bool has_decision = previous != history.end() && previous->second.has_decision;
    const bool terminal = entry.type == WALEntryType::COMMIT_TX ||
                          entry.type == WALEntryType::ABORT_TX;
    const bool commit = entry.type == WALEntryType::COMMIT_TX;
    if (has_decision &&
        ((terminal && previous->second.decision_commit != commit) ||
         entry.type == WALEntryType::BEGIN_TX || entry.type == WALEntryType::PREPARE_TX)) {
        throw std::runtime_error("distributed coordinator WAL has conflicting decisions");
    }
    if (terminal && entry.data.contains("phase")) {
        const auto& phase = entry.data.at("phase");
        if (!phase.is_string() || (phase != "decision" && phase != "complete")) {
            throw std::runtime_error("invalid distributed coordinator WAL phase");
        }
        if (phase == "complete" && !has_decision) {
            throw std::runtime_error("distributed coordinator WAL completion has no decision");
        }
    }
    if (terminal && entry.data.contains("decision") &&
        entry.data.at("decision") != (commit ? "commit" : "abort")) {
        throw std::runtime_error("distributed coordinator WAL decision does not match record type");
    }
    const bool completion = terminal && entry.data.contains("phase") &&
                            entry.data.at("phase") == "complete";
    if (commit && !completion) {
        const char* timestamp_key = entry.data.contains("commit_timestamp_ns")
            ? "commit_timestamp_ns" : "commit_time";
        if (!entry.data.contains(timestamp_key)) {
            throw std::runtime_error("distributed COMMIT WAL decision has no timestamp");
        }
        const auto& timestamp = entry.data.at(timestamp_key);
        const auto parsed_timestamp =
            themis::transaction::detail::positive2PCCommitTimestamp(timestamp);
        if (has_decision && previous->second.commit_timestamp_ns &&
            *previous->second.commit_timestamp_ns != parsed_timestamp) {
            throw std::runtime_error("invalid or conflicting distributed commit timestamp");
        }
    }
}

DistributedTransactionCoordinator::DistributedTransactionCoordinator(
    std::shared_ptr<TrueTime> truetime,
    const Config& config
)
    : truetime_(truetime)
    , config_(config)
{
    // Initialize WAL manager if recovery logging is enabled
    if (config_.enable_recovery_log) {
        WALManagerConfig wal_config;
        if (config_.shared_wal_owner) {
            if (!config_.wal_directory.empty() ||
                config_.shared_wal_stream_id.empty() ||
                config_.shared_wal_shard_id.empty()) {
                throw std::invalid_argument(
                    "distributed coordinator shared WAL requires stream/shard "
                    "identity and forbids a dedicated directory");
            }
            wal_config.shared_owner = config_.shared_wal_owner;
            wal_config.shared_stream_id =
                config_.shared_wal_stream_id;
            wal_config.shared_codec_id =
                std::string(
                    kDistributedCoordinatorSharedWALCodec);
            wal_config.shared_shard_id =
                config_.shared_wal_shard_id;
        } else if (!config_.shared_wal_stream_id.empty() ||
                   !config_.shared_wal_shard_id.empty()) {
            throw std::invalid_argument(
                "distributed coordinator shared WAL identities require an owner");
        } else {
            wal_config.wal_directory = config_.wal_directory;
        }
        wal_config.segment_size = 16 * 1024 * 1024;  // 16 MB
        wal_config.sync_on_write = true;             // Durability
        wal_config.reject_incomplete_tail = true;
        wal_config.recovery_callback = [this](const WALEntry& entry) {
            validateDistributedRecoveryEntry(recovery_history_, entry);
            if (entry.type == WALEntryType::BEGIN_TX ||
                entry.type == WALEntryType::PREPARE_TX ||
                entry.type == WALEntryType::COMMIT_TX ||
                entry.type == WALEntryType::ABORT_TX) {
                themis::transaction::TwoPhaseCommitWALRecovery::applyEntry(
                    recovery_history_, entry);
            }
            return true;
        };
        
        wal_manager_ = std::make_unique<WALManager>(
            wal_config,
            config_.shared_wal_owner
                ? WALTypeDomain::DISTRIBUTED_COORDINATOR
                : WALTypeDomain::CANONICAL);
        
        // Recover any in-doubt transactions from WAL
        [[maybe_unused]] const auto recovered_count = recoverInDoubtTransactions();
    }
}

/**
 * @brief Begin Transaction.
 * @param[in] shard_ids Input parameter.
 * @param[in] isolation_level Input parameter.
 * @return Return value.
 * @details Calls: lock(), generateTransactionId(), now(), empty(), THEMIS_ERROR(), find(), end(), isUsableShardEndpoint().
 */
std::string DistributedTransactionCoordinator::beginTransaction(
    const std::vector<std::string>& shard_ids,
    DistributedIsolationLevel isolation_level
) {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    
    // Generate unique transaction ID
    std::string txn_id = generateTransactionId();
    
    // Create transaction
    DistributedTransaction txn;
    txn.transaction_id = txn_id;
    txn.state = TransactionState::ACTIVE;
    txn.isolation_level = isolation_level;
    txn.start_time = truetime_->now().latest;
    
    // Add participants — resolve real gRPC endpoint from registry when available
    for (const auto& shard_id : shard_ids) {
        // W2-S06: Consensus validation — validate shard_id before adding as participant
        if (shard_id.empty()) {
            THEMIS_ERROR("begin: empty shard_id in participant list, rejecting transaction");
            return "";
        }
        
        TransactionParticipant participant;
        participant.shard_id = shard_id;

        auto it = shard_endpoint_map_.find(shard_id);
        if (it != shard_endpoint_map_.end() && isUsableShardEndpoint(it->second)) {
            participant.endpoint = it->second;
        } else {
            participant.endpoint.clear();
            THEMIS_WARN("beginTransaction: shard {} has no registered real endpoint; commit path will fail closed until setShardEndpointMap() is provided",
                        shard_id);
        }

        participant.prepared  = false;
        participant.committed = false;
        txn.participants.push_back(participant);
    }
    
    if (config_.enable_recovery_log && !logBeginStateForRecovery(txn)) {
        THEMIS_ERROR("Transaction {} was not started because its BEGIN record was not durable",
                     txn_id);
        return "";
    }

    transactions_[txn_id] = std::move(txn);
    total_transactions_.fetch_add(1, std::memory_order_relaxed);
    
    THEMIS_DEBUG("Began distributed transaction {} with {} shards, isolation={}",
                txn_id,shard_ids.size(),
                isolation_level == DistributedIsolationLevel::SERIALIZABLE
                    ? "SERIALIZABLE" : "SNAPSHOT_ISOLATION");
    
    return txn_id;
}

/**
 * @brief Add Operation.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] operation Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), empty(), THEMIS_ERROR(), is_object(), is_array(), contains().
 */
bool DistributedTransactionCoordinator::addOperation(
    const std::string& txn_id,
    const std::string& shard_id,
    const nlohmann::json& operation
) {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    
    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        return false;
    }
    
    auto& txn = it->second;
    if (txn.state != TransactionState::ACTIVE) {
        return false;
    }
    
    // W2-S06: Consensus validation — ensure shard_id is valid before adding operation
    if (shard_id.empty()) {
        THEMIS_ERROR("addOperation: shard_id is empty for txn {}, rejecting operation", txn_id);
        return false;
    }
    if (std::none_of(txn.participants.begin(), txn.participants.end(),
                     [&shard_id](const auto& participant) {
                         return participant.shard_id == shard_id;
                     })) {
        THEMIS_ERROR("addOperation: shard {} is not a participant in txn {}", shard_id, txn_id);
        return false;
    }
    
    // W2-S06: Operation validation — ensure operation is not malformed
    if (!operation.is_object() && !operation.is_array()) {
        THEMIS_ERROR("addOperation: operation must be object or array for txn {}, rejecting", txn_id);
        return false;
    }
    
    // Add operation to transaction
    // CONSENSUS-AWARE: Log operation addition for durability
    if (!txn.operations.contains(shard_id)) {
        txn.operations[shard_id] = nlohmann::json::array();
    }
    txn.operations[shard_id].push_back(operation);
    
    if (config_.enable_recovery_log &&
        !logOperationAddedForRecovery(txn_id, shard_id, operation)) {
        txn.state = TransactionState::ABORTING;
        txn.error_detail = "Operation WAL append or sync failed; recovery must resolve the transaction";
        recovery_blockers_.insert(txn_id);
        THEMIS_ERROR("Transaction {} cannot proceed after operation WAL failure", txn_id);
        return false;
    }
    
    return true;
}

/**
 * @brief Commit.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), coordinatorLabel(), THEMIS_DEBUG(), unlock(), percolatorCommit(), THEMIS_ERROR().
 */
bool DistributedTransactionCoordinator::commit(const std::string& txn_id) {
    std::unique_lock<std::timed_mutex> lock(mutex_);
    
    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        return false;
    }
    
    auto& txn = it->second;
    if (txn.state != TransactionState::ACTIVE) {
        return false;
    }
    
    if (!config_.enable_recovery_log || !wal_manager_) {
        txn.error_detail =
            "Distributed commit requires a durable coordinator decision log";
        THEMIS_ERROR("Transaction {} cannot commit without a durable coordinator WAL", txn_id);
        return false;
    }

    const std::string coordinator_id = coordinatorLabel(config_);

    // -----------------------------------------------------------------------
    // Protocol selection:
    //   SNAPSHOT_ISOLATION + use_percolator_for_snapshot → Percolator path
    //   SERIALIZABLE (or flag disabled)               → 2PC path
    // -----------------------------------------------------------------------
    const bool use_percolator =
        config_.use_percolator_for_snapshot &&
        (txn.isolation_level == DistributedIsolationLevel::SNAPSHOT_ISOLATION);

    if (use_percolator) {
        txn.state = TransactionState::PREPARING;
        THEMIS_DEBUG("Transaction {} using Percolator commit path (SNAPSHOT_ISOLATION)",
                     txn_id);
        lock.unlock();
        
        bool committed = false;
        try {
            committed = percolatorCommit(txn);
        } catch (const std::exception& e) {
            THEMIS_ERROR("Exception during percolatorCommit for txn {}: {}", txn_id, e.what());
            // Try to re-acquire lock to update transaction state
            if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
                spdlog::error("Lock acquisition timeout after percolatorCommit exception for txn {}", txn_id);
                markRecoveryTimeoutBlocker(txn_id);
                return false;
            }
            if (txn.state == TransactionState::COMMITTING) {
                txn.error_detail =
                    "Percolator COMMIT decision is durable; recovery must finish delivery";
            } else {
                txn.state = TransactionState::ABORTING;
                txn.error_detail =
                    "Percolator phase outcome is uncertain; recovery must resolve the transaction";
            }
            recovery_blockers_.insert(txn_id);
            return false;
        }
        
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout after percolatorCommit for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }

        if (committed) {
            txn.state = TransactionState::COMMITTED;
            recovery_blockers_.erase(txn_id);
            committed_transactions_.fetch_add(1, std::memory_order_relaxed);
            if (config_.enable_recovery_log) {
                logTransactionForRecovery(txn);
            }
        } else {
            const bool unresolved = txn.state == TransactionState::ABORTING ||
                                    txn.state == TransactionState::COMMITTING;
            if (unresolved) {
                recovery_blockers_.insert(txn_id);
            } else {
                txn.state = TransactionState::ABORTED;
                recovery_blockers_.erase(txn_id);
                aborted_transactions_.fetch_add(1, std::memory_order_relaxed);
            }
            if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
                m->record2PCAbort(coordinator_id, "percolator_commit_failed");
                m->record2PCTransaction(coordinator_id, false);
            }
        }

        return committed;
    }

    // -----------------------------------------------------------------------
    // 2PC path (SERIALIZABLE or Percolator disabled).
    // -----------------------------------------------------------------------
    
    // Phase 1: Prepare
    txn.state = TransactionState::PREPARING;
    lock.unlock();
    
    auto prepare_start = std::chrono::steady_clock::now();
    bool prepared = false;
    try {
        prepared = preparePhase(txn);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception during preparePhase for txn {}: {}", txn_id, e.what());
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout after preparePhase exception for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }
        txn.state = TransactionState::ABORTING;
        txn.error_detail = "Prepare phase outcome is uncertain; recovery must resolve the transaction";
        recovery_blockers_.insert(txn_id);
        return false;
    }
    
    auto prepare_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - prepare_start).count();
    
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCPreparePhase(coordinator_id, prepare_ms, prepared);
    }
    
    if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
        spdlog::error("Lock acquisition timeout after preparePhase for txn {}", txn_id);
        markRecoveryTimeoutBlocker(txn_id);
        return false;
    }
    if (!prepared) {
        txn.state = TransactionState::ABORTING;
        txn.error_detail = "Prepare phase failed - one or more participants could not prepare";
        const bool abort_decision_durable =
            !config_.enable_recovery_log ||
            logDecisionStateForRecovery(txn, false, "decision", "prepare_phase_failed");
        if (!abort_decision_durable) {
            txn.error_detail += "; durable ABORT decision could not be confirmed";
            recovery_blockers_.insert(txn_id);
            return false;
        }
        recovery_blockers_.insert(txn_id);
        lock.unlock();
        
        // Abort transaction on all participants
        THEMIS_WARN("Transaction {} aborting - prepare phase failed", txn_id);
        bool all_aborted = true;
        for (auto& participant : txn.participants) {
            if (!sendAbort(participant, txn_id)) {
                all_aborted = false;
                THEMIS_ERROR("Failed to abort participant {} for transaction {}",
                           participant.shard_id, txn_id);
            }
        }
        
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout updating abort state after prepare "
                          "failure for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }
        if (!all_aborted) {
            txn.state = TransactionState::ABORTING;
            return false;
        }
        txn.state = TransactionState::ABORTED;
        recovery_blockers_.erase(txn_id);
        aborted_transactions_.fetch_add(1, std::memory_order_relaxed);
        if (config_.enable_recovery_log) {
            logTransactionForRecovery(txn);
        }

        if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
            m->record2PCAbort(coordinator_id, "prepare_phase_failed");
            m->record2PCTransaction(coordinator_id, false);
        }
        return false;
    }
    
    txn.state = TransactionState::PREPARED;
    
    // Log PREPARED state for recovery (in case coordinator crashes before commit)
    if (config_.enable_recovery_log && !logPreparedStateForRecovery(txn)) {
        txn.state = TransactionState::ABORTING;
        txn.error_detail = "Failed to durably log PREPARED state before COMMIT decision";
        const bool abort_decision_durable =
            logDecisionStateForRecovery(txn, false, "decision", "prepared_wal_logging_failed");
        if (!abort_decision_durable) {
            txn.error_detail += "; durable ABORT decision could not be confirmed";
            recovery_blockers_.insert(txn_id);
            return false;
        }
        recovery_blockers_.insert(txn_id);
        lock.unlock();
        bool all_aborted = true;
        for (auto& participant : txn.participants) {
            if (!sendAbort(participant, txn_id)) {
                all_aborted = false;
            }
        }
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout after PREPARED WAL failure for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }
        if (!all_aborted) {
            txn.state = TransactionState::ABORTING;
            return false;
        }
        txn.state = TransactionState::ABORTED;
        recovery_blockers_.erase(txn_id);
        if (config_.enable_recovery_log) {
            logTransactionForRecovery(txn);
        }
        aborted_transactions_.fetch_add(1, std::memory_order_relaxed);
        if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
            m->record2PCAbort(coordinator_id, "prepared_wal_logging_failed");
            m->record2PCTransaction(coordinator_id, false);
        }
        return false;
    }
    
    // Assign commit timestamp using TrueTime
    // Use the latest time to ensure all reads see this transaction
    txn.commit_time = truetime_->now().latest;
    
    // Wait until commit timestamp is definitely in the past
    // This is the key TrueTime operation for external consistency
    lock.unlock();
    
    try {
        truetime_->waitUntil(txn.commit_time);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception during TrueTime wait for txn {}: {}", txn_id, e.what());
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout after TrueTime wait exception for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }
        txn.state = TransactionState::ABORTING;
        txn.error_detail = "TrueTime wait failed after prepare; recovery must resolve the transaction";
        recovery_blockers_.insert(txn_id);
        return false;
    }
    
    if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
        spdlog::error("Lock acquisition timeout after TrueTime wait for txn {}", txn_id);
        markRecoveryTimeoutBlocker(txn_id);
        return false;
    }
    
    // Phase 2: Commit
    txn.state = TransactionState::COMMITTING;
    markCommitDecisionUncertain(txn_id);
    lock.unlock();

    // DTM-4: Write and durably flush the COMMIT decision to WAL *before*
    // broadcasting Phase 2 to participants.  A coordinator crash after flush
    // but before broadcast is recoverable; a crash before flush is not.
    bool decision_durable = false;
    try {
        decision_durable = logDecisionStateForRecovery(txn, true, "decision");
    } catch (const std::exception& error) {
        THEMIS_ERROR("COMMIT WAL write for transaction {} failed: {}", txn_id, error.what());
    }
    if (!decision_durable) {
        THEMIS_ERROR("COMMIT WAL outcome for transaction {} is uncertain; restart recovery is required",
                     txn_id);
        markRecoveryTimeoutBlocker(txn_id);
        if (lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            txn.error_detail = "COMMIT WAL outcome is uncertain; restart recovery is required";
            recovery_blockers_.insert(txn_id);
        }
        return false;
    }
    clearCommitDecisionUncertain(txn_id);

    auto commit_start = std::chrono::steady_clock::now();
    bool committed = false;
    try {
        committed = retryCommitPhase(txn);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception during retryCommitPhase for txn {}: {}", txn_id, e.what());
        if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
            spdlog::error("Lock acquisition timeout after retryCommitPhase exception for txn {}", txn_id);
            markRecoveryTimeoutBlocker(txn_id);
            return false;
        }
        txn.state = TransactionState::COMMITTING;
        txn.error_detail = "COMMIT delivery outcome is uncertain; recovery must retry the durable decision";
        recovery_blockers_.insert(txn_id);
        return false;
    }
    
    auto commit_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - commit_start).count();
    
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCCommitPhase(coordinator_id, commit_ms, committed);
        m->record2PCTransaction(coordinator_id, committed);
    }
    
    if (!lock.try_lock_for(std::chrono::milliseconds(config_.rpc_timeout_ms))) {
        spdlog::error("Lock acquisition timeout updating commit result for txn {}", txn_id);
        markRecoveryTimeoutBlocker(txn_id);
        return false;
    }
    if (committed) {
        txn.state = TransactionState::COMMITTED;
        recovery_blockers_.erase(txn_id);
        committed_transactions_.fetch_add(1, std::memory_order_relaxed);
        
        // Log successful commit for recovery
        if (config_.enable_recovery_log) {
            logTransactionForRecovery(txn);
        }
    } else {
        txn.state = TransactionState::COMMITTING;
        txn.error_detail =
            "Commit phase incomplete after retries; durable COMMIT decision will be retried by recovery";
        recovery_blockers_.insert(txn_id);
        
        THEMIS_ERROR("Transaction {} commit failed after {} retries", 
                    txn_id, txn.commit_retry_count);
    }
    
    return committed;
}

/**
 * @brief Abort.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), logDecisionStateForRecovery(), sendAbort(), fetch_add(), logTransactionForRecovery(), coordinatorLabel().
 */
bool DistributedTransactionCoordinator::abort(const std::string& txn_id) {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    
    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        return false;
    }
    
    auto& txn = it->second;
    if (txn.state != TransactionState::ACTIVE) {
        return false;
    }
    txn.state = TransactionState::ABORTING;

    if (config_.enable_recovery_log &&
        !logDecisionStateForRecovery(txn, false, "decision", "explicit_abort")) {
        txn.error_detail = "ABORT decision could not be durably recorded";
        recovery_blockers_.insert(txn_id);
        return false;
    }
    recovery_blockers_.insert(txn_id);
    
    // Send abort to all participants
    bool all_aborted = true;
    for (auto& participant : txn.participants) {
        if (!sendAbort(participant, txn_id)) {
            all_aborted = false;
        }
    }

    if (!all_aborted) {
        txn.error_detail = "ABORT delivery is incomplete; recovery must retry";
        recovery_blockers_.insert(txn_id);
        return false;
    }
    
    txn.state = TransactionState::ABORTED;
    recovery_blockers_.erase(txn_id);
    aborted_transactions_.fetch_add(1, std::memory_order_relaxed);
    if (config_.enable_recovery_log) {
        logTransactionForRecovery(txn);
    }
    
    const std::string coordinator_id = coordinatorLabel(config_);
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCAbort(coordinator_id, "explicit_abort");
        m->record2PCTransaction(coordinator_id, false);
    }
    
    return true;
}

/**
 * @brief Execute Read Only.
 * @param[in] shard_ids Input parameter.
 * @param[in] operations Input parameter.
 * @return Return value.
 * @details Calls: now(), nlohmann::json::object(), find(), end(), isUsableShardEndpoint(), THEMIS_ERROR(), client(), count().
 */
nlohmann::json DistributedTransactionCoordinator::executeReadOnly(
    const std::vector<std::string>& shard_ids,
    const nlohmann::json& operations
) {
    // Read-only transactions use TrueTime for snapshot isolation
    // 1. Get snapshot timestamp (latest bound ensures we see all committed data)
    auto snapshot_ts = truetime_->now().latest;
    
    // 2. Execute reads at snapshot timestamp (no locking needed)
    nlohmann::json results = nlohmann::json::object();
    
    for (const auto& shard_id : shard_ids) {
        // v1.3.0: Real RPC implementation for snapshot reads
        try {
            const auto endpoint_it = shard_endpoint_map_.find(shard_id);
            if (endpoint_it == shard_endpoint_map_.end() || !isUsableShardEndpoint(endpoint_it->second)) {
                THEMIS_ERROR("Snapshot read rejected for shard {}: no registered real endpoint", shard_id);
                results[shard_id] = {
                    {"status", "error"},
                    {"error", "missing_registered_endpoint"}
                };
                continue;
            }
            ShardRPCClient::Config rpc_config;
            rpc_config.endpoint = endpoint_it->second;
            rpc_config.timeout_ms = 5000;
            
            ShardRPCClient client(rpc_config);
            
            // Execute snapshot read at specific timestamp
            nlohmann::json query = nlohmann::json::object({
                {"shard_id", shard_id},
                {"snapshot_timestamp", snapshot_ts.count()}
            });
            
            auto shard_results = client.snapshotRead(snapshot_ts.count(), query);
            
            results[shard_id] = {
                {"status", "success"},
                {"snapshot_timestamp", snapshot_ts.count()},
                {"data", shard_results}
            };
            
        } catch (const std::exception& e) {
            THEMIS_ERROR("Snapshot read from shard {} failed: {}", shard_id, e.what());
            results[shard_id] = {
                {"status", "error"},
                {"error", e.what()}
            };
        }
    }
    
    readonly_transactions_.fetch_add(1, std::memory_order_relaxed);
    
    return results;
}

std::optional<TransactionState> DistributedTransactionCoordinator::getTransactionState(
    const std::string& txn_id
) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    
    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        return std::nullopt;
    }
    
    return it->second.state;
}

nlohmann::json DistributedTransactionCoordinator::getStatistics() const {
    return nlohmann::json{
        {"total_transactions", total_transactions_.load()},
        {"committed_transactions", committed_transactions_.load()},
        {"aborted_transactions", aborted_transactions_.load()},
        {"readonly_transactions", readonly_transactions_.load()},
        {"active_transactions",transactions_.size()}
    };
}

/**
 * @brief Recover In Doubt Transactions.
 * @return Return value.
 * @details Calls: recoverTransactions().
 */
size_t DistributedTransactionCoordinator::recoverInDoubtTransactions() {
    return recoverTransactions();
}

std::string DistributedTransactionCoordinator::recoveryCoordinatorName() const {
    return "DistributedTransactionCoordinator";
}

std::string DistributedTransactionCoordinator::recoveryBackendName() const {
    return (config_.enable_recovery_log && wal_manager_) ? "WAL" : "disabled";
}

std::vector<themis::transaction::RecoverableTwoPhaseTransaction>
DistributedTransactionCoordinator::getRecoverableTransactions() const {
    std::vector<themis::transaction::RecoverableTwoPhaseTransaction> recoverable;

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    std::lock_guard<std::mutex> timeout_lock(recovery_timeout_mutex_);
    recoverable.reserve(transactions_.size());
    for (const auto& [txn_id, txn] : transactions_) {
        if (txn.state == TransactionState::COMMITTED ||
            txn.state == TransactionState::ABORTED) {
            continue;
        }

        themis::transaction::RecoverableTwoPhaseTransaction info;
        info.transaction_id = txn_id;
        switch (txn.state) {
            case TransactionState::ACTIVE:
                info.state = themis::transaction::RecoverableTwoPhaseState::ACTIVE;
                break;
            case TransactionState::PREPARING:
                info.state = themis::transaction::RecoverableTwoPhaseState::PREPARING;
                break;
            case TransactionState::PREPARED:
                info.state = themis::transaction::RecoverableTwoPhaseState::PREPARED;
                break;
            case TransactionState::COMMITTING:
                info.state = themis::transaction::RecoverableTwoPhaseState::COMMITTING;
                info.decision_recorded = !uncertain_commit_decisions_.contains(txn_id) &&
                                         !unconfirmed_recovery_decisions_.contains(txn_id);
                info.decision_commit = true;
                break;
            case TransactionState::ABORTING:
                info.state = themis::transaction::RecoverableTwoPhaseState::ABORTING;
                info.decision_recorded = !unconfirmed_recovery_decisions_.contains(txn_id);
                info.decision_commit = false;
                break;
            case TransactionState::COMMITTED:
            [[fallthrough]];
            case TransactionState::ABORTED:
                info.state = themis::transaction::RecoverableTwoPhaseState::COMPLETED;
                break;
        }
        recoverable.push_back(std::move(info));
    }

    return recoverable;
}

size_t DistributedTransactionCoordinator::getRecoveryBlockerCount() const {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    auto blocker_count = recovery_blockers_.size();
    std::lock_guard<std::mutex> timeout_lock(recovery_timeout_mutex_);
    for (const auto& txn_id : recovery_timeout_blockers_) {
        if (!recovery_blockers_.contains(txn_id)) {
            ++blocker_count;
        }
    }
    return blocker_count;
}

void DistributedTransactionCoordinator::markRecoveryTimeoutBlocker(
    const std::string& txn_id
) {
    std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
    recovery_timeout_blockers_.insert(txn_id);
}

void DistributedTransactionCoordinator::clearRecoveryTimeoutBlocker(
    const std::string& txn_id
) {
    std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
    recovery_timeout_blockers_.erase(txn_id);
}

void DistributedTransactionCoordinator::markCommitDecisionUncertain(
    const std::string& txn_id
) {
    std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
    uncertain_commit_decisions_.insert(txn_id);
}

void DistributedTransactionCoordinator::clearCommitDecisionUncertain(
    const std::string& txn_id
) {
    std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
    uncertain_commit_decisions_.erase(txn_id);
}

void DistributedTransactionCoordinator::setRecoveryDecisionUnconfirmed(
    const std::string& txn_id, bool unconfirmed
) {
    std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
    if (unconfirmed) {
        unconfirmed_recovery_decisions_.insert(txn_id);
    } else {
        unconfirmed_recovery_decisions_.erase(txn_id);
    }
}

void DistributedTransactionCoordinator::setShardEndpointMap(
    std::unordered_map<std::string, std::string> map)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    for (auto it = map.begin(); it != map.end();) {
        if (it->first.empty() || !isUsableShardEndpoint(it->second)) {
            THEMIS_WARN("Ignoring invalid shard endpoint registration: shard_id='{}' endpoint='{}'",
                        it->first, it->second);
            it = map.erase(it);
        } else {
            ++it;
        }
    }
    shard_endpoint_map_ = std::move(map);
}

/**
 * @brief Prepare Phase.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: reserve(), size(), push_back(), std::async(), sendPrepare(), store(), lock(), THEMIS_ERROR().
 */
bool DistributedTransactionCoordinator::preparePhase(DistributedTransaction& txn) {
    // Send prepare to all participants in parallel with an explicit timeout so
    // that a slow or stuck shard cannot block the coordinator indefinitely.
    //
    // EXCEPTION SAFETY: This method guarantees strong exception safety by
    // using RAII to ensure all futures are properly waited on, even if an
    // exception is thrown during collection or processing of results.
    
    std::vector<std::future<void>> futures;
    futures.reserve(txn.participants.size());
    
    std::atomic<bool> all_prepared{true};
    std::mutex error_mutex = {};
    std::vector<std::string> error_details;

    // Phase 1: Launch all prepare tasks in parallel
    try {
        for (auto& participant : txn.participants) {
            futures.push_back(std::async(std::launch::async,
                [this, &participant, &txn, &all_prepared, &error_mutex, &error_details]() {
                    if (!sendPrepare(participant, txn.transaction_id)) {
                        all_prepared.store(false, std::memory_order_relaxed);
                        std::lock_guard<std::mutex> lock(error_mutex);
                        error_details.push_back("Shard " + participant.shard_id +
                                                " failed to prepare: " + participant.error_msg);
                    }
                }));
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception launching prepare phase: {}", e.what());
        // All futures already destructed; futures that were launched will complete
        // and drop their results automatically
        return false;
    }

    // Phase 2: Wait for all tasks to complete with timeout
    const auto deadline = std::chrono::milliseconds(config_.prepare_timeout_ms);
    try {
        for (auto& f : futures) {
            if (f.wait_for(deadline) == std::future_status::timeout) {
                all_prepared.store(false, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lock(error_mutex);
                error_details.push_back("prepare timed out after " +
                                        std::to_string(config_.prepare_timeout_ms) + "ms");
            }
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception waiting for prepare futures: {}", e.what());
        return false;
    }

    // Phase 3: Collect error details
    if (!all_prepared.load()) {
        std::lock_guard<std::mutex> lock(error_mutex);
        txn.error_detail = "Prepare failures: ";
        for (const auto& err : error_details) {
            txn.error_detail += err + "; ";
        }
    }

    return all_prepared.load();
}

/**
 * @brief Commit Phase.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: reserve(), size(), push_back(), std::async(), sendCommit(), store(), lock(), THEMIS_ERROR().
 */
bool DistributedTransactionCoordinator::commitPhase(DistributedTransaction& txn) {
    // Send commit to all participants in parallel with an explicit timeout so
    // that a slow or stuck shard cannot block the coordinator indefinitely.
    //
    // EXCEPTION SAFETY: This method guarantees strong exception safety by
    // using RAII to ensure all futures are properly waited on, even if an
    // exception is thrown during collection or processing of results.
    
    std::vector<std::future<void>> futures;
    futures.reserve(txn.participants.size());
    
    std::atomic<bool> all_committed{true};
    std::mutex error_mutex = {};
    std::vector<std::string> error_details;

    // Phase 1: Launch all commit tasks in parallel
    try {
        for (auto& participant : txn.participants) {
            futures.push_back(std::async(std::launch::async,
                [this, &participant, &txn, &all_committed, &error_mutex, &error_details]() {
                    if (!sendCommit(participant, txn.transaction_id, txn.commit_time)) {
                        all_committed.store(false, std::memory_order_relaxed);
                        std::lock_guard<std::mutex> lock(error_mutex);
                        error_details.push_back("Shard " + participant.shard_id +
                                                " failed to commit: " + participant.error_msg);
                    }
                }));
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception launching commit phase: {}", e.what());
        // All futures already destructed; futures that were launched will complete
        // and drop their results automatically
        return false;
    }

    // Phase 2: Wait for all tasks to complete with timeout
    const auto deadline = std::chrono::milliseconds(config_.commit_timeout_ms);
    try {
        for (auto& f : futures) {
            if (f.wait_for(deadline) == std::future_status::timeout) {
                all_committed.store(false, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lock(error_mutex);
                error_details.push_back("commit timed out after " +
                                        std::to_string(config_.commit_timeout_ms) + "ms");
            }
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception waiting for commit futures: {}", e.what());
        return false;
    }

    // Phase 3: Collect error details
    if (!all_committed.load()) {
        std::lock_guard<std::mutex> lock(error_mutex);
        txn.error_detail = "Commit failures: ";
        for (const auto& err : error_details) {
            txn.error_detail += err + "; ";
        }
    }

    return all_committed.load();
}

/**
 * @brief Send Prepare.
 * @param[in,out] participant Input/output parameter.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: isUsableShardEndpoint(), THEMIS_ERROR(), client(), nlohmann::json::array(), find(), end(), contains(), prepare().
 */
bool DistributedTransactionCoordinator::sendPrepare(
    TransactionParticipant& participant,
    const std::string& txn_id
) {
    // v1.3.0: Real RPC implementation for 2PC PREPARE
    if (!isUsableShardEndpoint(participant.endpoint)) {
        THEMIS_ERROR("PREPARE rejected for shard {}: no registered real endpoint", participant.shard_id);
        participant.prepared = false;
        return false;
    }
    try {
        ShardRPCClient::Config rpc_config;
        rpc_config.endpoint = participant.endpoint;
        rpc_config.timeout_ms = static_cast<int>(config_.rpc_timeout_ms);
        rpc_config.max_retries = config_.max_retries;
        
        ShardRPCClient client(rpc_config);
        
        // Get operations for this shard
        nlohmann::json operations = nlohmann::json::array();
        auto it = transactions_.find(txn_id);
        if (it != transactions_.end()) {
            auto& txn = it->second;
            if (txn.operations.contains(participant.shard_id)) {
                operations = txn.operations[participant.shard_id];
            }
        }
        
        if (!config_.fencing_token_provider) {
            THEMIS_ERROR("PREPARE rejected for shard {}: fencing token provider not configured",
                         participant.shard_id);
            participant.prepared = false;
            return false;
        }
        auto fencing_token = config_.fencing_token_provider(participant.shard_id);
        if (!fencing_token || fencing_token->epoch == 0 ||
            fencing_token->shard_id != participant.shard_id ||
            fencing_token->issuer.empty() || config_.coordinator_identity.empty() ||
            fencing_token->issuer != config_.coordinator_identity) {
            THEMIS_ERROR("PREPARE rejected for shard {}: fencing token or configured coordinator identity is invalid",
                         participant.shard_id);
            participant.prepared = false;
            return false;
        }

        bool vote_commit = client.prepare(txn_id, operations, *fencing_token);
        participant.prepared = vote_commit;
        
        THEMIS_DEBUG("PREPARE shard {}: vote={}", 
                    participant.shard_id, vote_commit ? "COMMIT" : "ABORT");
        
        return vote_commit;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("PREPARE RPC to shard {} failed: {}", 
                    participant.shard_id, e.what());
        participant.prepared = false;
        return false;
    }
}

/**
 * @brief Send Commit.
 * @param[in,out] participant Input/output parameter.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] commit_timestamp Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: isUsableShardEndpoint(), THEMIS_ERROR(), client(), commit(), count(), THEMIS_DEBUG(), what().
 */
bool DistributedTransactionCoordinator::sendCommit(
    TransactionParticipant& participant,
    const std::string& txn_id,
    std::chrono::nanoseconds commit_timestamp
) {
    // v1.3.0: Real RPC implementation for 2PC COMMIT
    if (!isUsableShardEndpoint(participant.endpoint)) {
        THEMIS_ERROR("COMMIT rejected for shard {}: no registered real endpoint", participant.shard_id);
        participant.committed = false;
        return false;
    }
    try {
        ShardRPCClient::Config rpc_config;
        rpc_config.endpoint = participant.endpoint;
        rpc_config.timeout_ms = static_cast<int>(config_.rpc_timeout_ms);
        rpc_config.max_retries = config_.max_retries;
        
        ShardRPCClient client(rpc_config);
        
        // Send COMMIT request with timestamp for MVCC
        bool committed = client.commit(
            txn_id, commit_timestamp.count(), config_.coordinator_identity);
        participant.committed = committed;
        
        THEMIS_DEBUG("COMMIT shard {}: success={}", 
                    participant.shard_id, committed);
        
        return committed;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("COMMIT RPC to shard {} failed: {}", 
                    participant.shard_id, e.what());
        participant.committed = false;
        return false;
    }
}

/**
 * @brief Send Abort.
 * @param[in,out] participant Input/output parameter.
 * @param[in] txn_id Identifier of the txn.
 * @return True when the operation succeeds.
 * @details Calls: isUsableShardEndpoint(), THEMIS_ERROR(), client(), abort(), THEMIS_DEBUG(), what().
 */
bool DistributedTransactionCoordinator::sendAbort(
    TransactionParticipant& participant,
    const std::string& txn_id
) {
    if (!isUsableShardEndpoint(participant.endpoint)) {
        THEMIS_ERROR("ABORT rejected for shard {}: no registered real endpoint", participant.shard_id);
        participant.prepared = false;
        participant.committed = false;
        return false;
    }
    // v1.3.0: Real RPC implementation for 2PC ABORT
    try {
        ShardRPCClient::Config rpc_config;
        rpc_config.endpoint = participant.endpoint;
        rpc_config.timeout_ms = static_cast<int>(config_.rpc_timeout_ms);
        rpc_config.max_retries = config_.max_retries;
        
        ShardRPCClient client(rpc_config);
        
        // Send ABORT request
        bool aborted = client.abort(txn_id, config_.coordinator_identity);
        participant.prepared = false;
        participant.committed = false;
        
        THEMIS_DEBUG("ABORT shard {}: success={}", 
                    participant.shard_id, aborted);
        
        return aborted;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("ABORT RPC to shard {} failed: {}", 
                    participant.shard_id, e.what());
        return false;
    }
}

/**
 * @brief Generate Transaction Id.
 * @return Return value.
 * @details Calls: gen(), rd(), std::setfill(), std::setw(), dis(), str().
 */
std::string DistributedTransactionCoordinator::generateTransactionId() {
    static std::random_device rd;
    static std::mt19937_64 gen(rd());
    static std::uniform_int_distribution<uint64_t> dis;
    
    std::ostringstream oss = {};
    oss << "txn-" << std::hex << std::setfill('0') << std::setw(16) << dis(gen);
    return oss.str();
}

/**
 * @brief Cleanup Old Transactions.
 * @details Calls: lock(), now(), std::chrono::hours(), begin(), end(), erase().
 */
void DistributedTransactionCoordinator::cleanupOldTransactions() {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    
    // Remove completed transactions older than 1 hour
    auto cutoff = truetime_->now().earliest - std::chrono::hours(1);
    
    auto it = transactions_.begin();
    while (it != transactions_.end()) {
        auto& txn = it->second;
        if ((txn.state == TransactionState::COMMITTED || 
             txn.state == TransactionState::ABORTED) &&
            txn.start_time < cutoff) {
            it = transactions_.erase(it);
        } else {
            ++it;
        }
    }
}

uint64_t DistributedTransactionCoordinator::calculateBackoffDelay(uint32_t retry_count) const {
    // Exponential backoff: base_ms * 2^retry_count, capped at max_backoff_ms
    uint64_t delay = config_.retry_backoff_base_ms * (1ULL << retry_count);
    return std::min(delay, config_.max_backoff_ms);
}

/**
 * @brief Retry Commit Phase.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: commitPhase(), calculateBackoffDelay(), THEMIS_WARN(), std::this_thread::sleep_for(), std::chrono::milliseconds(), THEMIS_INFO(), THEMIS_ERROR().
 */
bool DistributedTransactionCoordinator::retryCommitPhase(DistributedTransaction& txn) {
    // First attempt
    bool committed = commitPhase(txn);
    
    if (committed) {
        return true;
    }
    
    // Retry with exponential backoff
    txn.commit_retry_count = 1;
    while (txn.commit_retry_count <= config_.max_commit_retries) {
        uint64_t backoff_ms = calculateBackoffDelay(txn.commit_retry_count - 1);
        
        THEMIS_WARN("Transaction {} commit failed, retrying in {}ms (attempt {}/{})",
                   txn.transaction_id, backoff_ms, txn.commit_retry_count, 
                   config_.max_commit_retries);
        
        // Wait before retry
        std::this_thread::sleep_for(std::chrono::milliseconds(backoff_ms));
        
        // Retry commit phase
        committed = commitPhase(txn);
        
        if (committed) {
            THEMIS_INFO("Transaction {} committed successfully after {} retries",
                       txn.transaction_id, txn.commit_retry_count);
            return true;
        }
        
        txn.commit_retry_count++;
    }
    
    // All retries exhausted
    THEMIS_ERROR("Transaction {} commit failed after {} retries",
                txn.transaction_id, txn.commit_retry_count);
    return false;
}

/**
 * @brief Log Begin State For Recovery.
 * @param[in] txn Input parameter.
 * @details Calls: count(), nlohmann::json::array(), push_back(), WALLoggingHelper::appendEntry(), get(), recoveryWalComponentId().
 */
bool DistributedTransactionCoordinator::logBeginStateForRecovery(
    const DistributedTransaction& txn
) {
    if (!wal_manager_) {
        return false;
    }

    nlohmann::json begin_data = {
        {"transaction_id", txn.transaction_id},
        {"phase", "begin"},
        {"start_time", txn.start_time.count()},
        {"participants", nlohmann::json::array()}
    };

    for (const auto& participant : txn.participants) {
        begin_data["participants"].push_back({
            {"shard_id", participant.shard_id},
            {"endpoint", participant.endpoint}
        });
    }

    return appendRecoveryRecord(
        WALEntryType::BEGIN_TX,
        txn.transaction_id,
        begin_data
    ).has_value();
}

std::optional<LSN> DistributedTransactionCoordinator::appendRecoveryRecord(
    WALEntryType type, const std::string& txn_id, const nlohmann::json& data
) {
    std::lock_guard<std::mutex> lock(recovery_history_mutex_);
    const auto entry = WALLoggingHelper::buildEntry(type, txn_id, data);
    validateDistributedRecoveryEntry(recovery_history_, entry);
    const auto lsn = WALLoggingHelper::appendEntryWithResult(
        wal_manager_.get(), type, txn_id, data, /*sync=*/true,
        "distributed-coordinator-recovery", recoveryWalComponentId(config_));
    if (lsn) {
        if (type == WALEntryType::BEGIN_TX || type == WALEntryType::PREPARE_TX ||
            type == WALEntryType::COMMIT_TX || type == WALEntryType::ABORT_TX) {
            themis::transaction::TwoPhaseCommitWALRecovery::applyEntry(
                recovery_history_, entry);
        }
    }
    return lsn;
}

/**
 * @brief Log Operation Added For Recovery.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] operation Input parameter.
 * @details Calls: WALLoggingHelper::appendEntryWithResult(), get(), recoveryWalComponentId().
 */
bool DistributedTransactionCoordinator::logOperationAddedForRecovery(
    const std::string& txn_id,
    const std::string& shard_id,
    const nlohmann::json& operation
) {
    if (!wal_manager_) {
        return false;
    }

    const nlohmann::json operation_data = {
        {"transaction_id", txn_id},
        {"phase", "operation_append"},
        {"shard_id", shard_id},
        {"operation", operation}
    };

    return appendRecoveryRecord(
        WALEntryType::UPDATE,
        txn_id,
        operation_data
    ).has_value();
}

/**
 * @brief Log Decision State For Recovery.
 * @param[in] txn Input parameter.
 * @param[in] commit Input parameter.
 * @param[in] phase Input parameter.
 * @param[in] reason Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::string(), count(), nlohmann::json::array(), empty(), push_back(), WALLoggingHelper::appendEntryWithResult(), get(), recoveryWalComponentId().
 */
bool DistributedTransactionCoordinator::logDecisionStateForRecovery(
    const DistributedTransaction& txn,
    bool commit,
    std::string_view phase,
    std::string_view reason
) {
    if (!wal_manager_) {
        return false;
    }

    nlohmann::json recovery_data = {
        {"transaction_id", txn.transaction_id},
        {"phase", std::string(phase)},
        {"decision", commit ? "commit" : "abort"},
        {"commit_timestamp_ns", txn.commit_time.count()},
        {"participants", nlohmann::json::array()}
    };

    if (!reason.empty()) {
        recovery_data["reason"] = std::string(reason);
    }

    for (const auto& participant : txn.participants) {
        recovery_data["participants"].push_back({
            {"shard_id", participant.shard_id},
            {"endpoint", participant.endpoint},
            {"prepared", participant.prepared},
            {"committed", participant.committed}
        });
    }

    return appendRecoveryRecord(
        commit ? WALEntryType::COMMIT_TX : WALEntryType::ABORT_TX,
        txn.transaction_id,
        recovery_data
    ).has_value();
}

/**
 * @brief Log Transaction For Recovery.
 * @param[in] txn Input parameter.
 * @details Calls: count(), nlohmann::json::array(), push_back(), WALLoggingHelper::appendEntryWithResult(), get(), recoveryWalComponentId(), has_value(), THEMIS_INFO().
 */
void DistributedTransactionCoordinator::logTransactionForRecovery(
    const DistributedTransaction& txn
) {
    if (!wal_manager_) {
        return; // WAL not enabled
    }
    
    // Create recovery log entry
    nlohmann::json recovery_data = {
        {"transaction_id", txn.transaction_id},
        {"phase", "complete"},
        {"state", static_cast<int>(txn.state)},
        {"commit_time", txn.commit_time.count()},
        {"start_time", txn.start_time.count()},
        {"participants", nlohmann::json::array()}
    };
    
    for (const auto& participant : txn.participants) {
        recovery_data["participants"].push_back({
            {"shard_id", participant.shard_id},
            {"endpoint", participant.endpoint},
            {"prepared", participant.prepared},
            {"committed", participant.committed}
        });
    }
    
    const auto lsn = appendRecoveryRecord(
        txn.state == TransactionState::ABORTED
            ? WALEntryType::ABORT_TX
            : WALEntryType::COMMIT_TX,
        txn.transaction_id,
        recovery_data
    );
    if (lsn.has_value()) {
        THEMIS_INFO("Transaction {} logged for recovery at LSN {}",
                    txn.transaction_id, lsn->toString());
    }
}

/**
 * @brief Log Prepared State For Recovery.
 * @param[in] txn Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: count(), nlohmann::json::array(), push_back(), WALLoggingHelper::appendEntryWithResult(), get(), recoveryWalComponentId(), has_value(), THEMIS_DEBUG().
 */
bool DistributedTransactionCoordinator::logPreparedStateForRecovery(
    const DistributedTransaction& txn
) {
    if (!wal_manager_) {
        return false; // WAL not enabled
    }
    
    // Log PREPARED state with minimal metadata for audit trail
    // Operations are not included as they're already at participants
    nlohmann::json prepared_data = {
        {"transaction_id", txn.transaction_id},
        {"phase", "prepared"},
        {"state", static_cast<int>(TransactionState::PREPARED)},
        {"start_time", txn.start_time.count()},
        {"participants", nlohmann::json::array()}
    };
    
    for (const auto& participant : txn.participants) {
        prepared_data["participants"].push_back({
            {"shard_id", participant.shard_id},
            {"endpoint", participant.endpoint},
            {"prepared", participant.prepared}
        });
    }
    
    const auto lsn = appendRecoveryRecord(
        WALEntryType::PREPARE_TX,
        txn.transaction_id,
        prepared_data
    );
    if (!lsn.has_value()) {
        return false;
    }

    THEMIS_DEBUG("Transaction {} PREPARED state logged at LSN {}",
                 txn.transaction_id, lsn->toString());
    return true;
}

/**
 * @brief Recover Transactions.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), getOldestLSN(), getCurrentLSN(), readRange(), size(), themis::transaction::TwoPhaseCommitWALRecovery::reconstruct(), has_value(), std::chrono::nanoseconds().
 */
size_t DistributedTransactionCoordinator::recoverTransactions() {
    std::lock_guard<std::mutex> recovery_run_lock(recovery_run_mutex_);
    if (!wal_manager_) {
        recovery_initialized_.store(true, std::memory_order_relaxed);
        return 0; // WAL not enabled
    }

    const bool initial_recovery =
        !recovery_initialized_.load(std::memory_order_relaxed);
    std::unordered_set<std::string> retry_candidates;
    std::unordered_map<std::string, std::string> recovery_endpoints;
    {
        std::lock_guard<std::timed_mutex> lock(mutex_);
        recovery_endpoints = shard_endpoint_map_;
    }
    if (!initial_recovery) {
        {
            std::lock_guard<std::timed_mutex> lock(mutex_);
            retry_candidates = recovery_blockers_;
        }
        {
            std::lock_guard<std::mutex> lock(recovery_timeout_mutex_);
            retry_candidates.insert(
                recovery_timeout_blockers_.begin(), recovery_timeout_blockers_.end());
            for (const auto& txn_id : uncertain_commit_decisions_) {
                retry_candidates.erase(txn_id);
            }
        }
    }
    
    THEMIS_INFO("Starting transaction recovery from WAL");
    
    try {
        if (!wal_manager_->hasCompleteRecoveryReplay()) {
            throw std::runtime_error(
                "distributed coordinator WAL physical replay is incomplete; "
                "reconciliation required");
        }
        if (!wal_manager_->flushDurable()) {
            throw std::runtime_error(
                "cannot confirm WAL durability before distributed transaction recovery");
        }
        themis::transaction::TwoPhaseCommitWALRecovery::RecoveredTransactions recovered;
        {
            std::lock_guard<std::mutex> lock(recovery_history_mutex_);
            recovered = recovery_history_;
        }
        THEMIS_INFO("Found {} WAL transactions to process", recovered.size());

        size_t recovered_count = 0;
        for (const auto& [txn_id, replay_txn] : recovered) {
            if (!initial_recovery && !retry_candidates.contains(txn_id)) {
                continue;
            }

            DistributedTransaction recovery_txn;
            recovery_txn.transaction_id = txn_id;
            // commit_timestamp_ns is optional
            if (replay_txn.commit_timestamp_ns.has_value()) {
                recovery_txn.commit_time = std::chrono::nanoseconds(replay_txn.commit_timestamp_ns.value());
            }

            // Recovered participants are stable identifiers (node/shard IDs).
            bool participants_resolved = !replay_txn.participants.empty() &&
                                         !replay_txn.participants_invalid;
            if (replay_txn.participants_invalid) {
                THEMIS_WARN("recoverInDoubtTransactions: malformed participant metadata in txn {}",
                            txn_id);
            }
            for (const auto& pid : replay_txn.participants) {
                // W2-S06: Consensus validation — validate participant shard ID
                if (pid.empty()) {
                    participants_resolved = false;
                    THEMIS_WARN("recoverInDoubtTransactions: empty participant ID in recovery txn {}", txn_id);
                    continue;
                }
                
                TransactionParticipant participant;
                participant.shard_id = pid;
                auto endpoint_it = recovery_endpoints.find(pid);
                if (endpoint_it == recovery_endpoints.end() || !isUsableShardEndpoint(endpoint_it->second)) {
                    participants_resolved = false;
                    THEMIS_WARN("recoverInDoubtTransactions: shard {} in txn {} has no registered real endpoint",
                                pid, txn_id);
                    continue;
                }
                participant.endpoint = endpoint_it->second;
                // Durable WAL does not include per-participant prepared/committed flags
                participant.prepared = false;
                participant.committed = false;
                recovery_txn.participants.push_back(std::move(participant));
            }

            if (replay_txn.completed) {
                // Completed transactions: prefer recorded decision if present
                if (replay_txn.has_decision) {
                    recovery_txn.state = replay_txn.decision_commit ? TransactionState::COMMITTED : TransactionState::ABORTED;
                } else {
                    recovery_txn.state = TransactionState::ABORTED;
                }
                std::lock_guard<std::timed_mutex> lock(mutex_);
                transactions_[txn_id] = std::move(recovery_txn);
                recovery_blockers_.erase(txn_id);
                clearRecoveryTimeoutBlocker(txn_id);
                setRecoveryDecisionUnconfirmed(txn_id, false);
                continue;
            }

            bool success = participants_resolved;
            setRecoveryDecisionUnconfirmed(txn_id, true);
            if (replay_txn.has_decision && replay_txn.decision_commit) {
                recovery_txn.state = TransactionState::COMMITTING;
                THEMIS_WARN("Recovery: re-driving COMMIT for in-doubt txn {}", txn_id);
                if (success && !logDecisionStateForRecovery(recovery_txn, true, "decision")) {
                    success = false;
                    markCommitDecisionUncertain(txn_id);
                    recovery_txn.error_detail =
                        "Recovery COMMIT decision could not be durably reaffirmed";
                }
                if (success) {
                    setRecoveryDecisionUnconfirmed(txn_id, false);
                    success = commitPhase(recovery_txn);
                } else if (recovery_txn.error_detail.empty()) {
                    recovery_txn.error_detail =
                        "Recovery COMMIT replay is blocked because participant identities or endpoints are unresolved";
                }
                if (success) {
                    recovery_txn.state = TransactionState::COMMITTED;
                } else {
                    if (recovery_txn.error_detail.empty()) {
                        recovery_txn.error_detail =
                            "Recovery COMMIT replay failed; transaction remains in-doubt";
                    }
                }
            } else {
                recovery_txn.state = TransactionState::ABORTING;
                if (!replay_txn.has_decision) {
                    THEMIS_WARN("Recovery: txn {} has no durable final decision; aborting conservatively", txn_id);
                } else {
                    THEMIS_WARN("Recovery: re-driving ABORT for in-doubt txn {}", txn_id);
                }

                if (success && !logDecisionStateForRecovery(recovery_txn, false, "decision")) {
                    success = false;
                    recovery_txn.error_detail =
                        "Recovery ABORT decision could not be durably recorded";
                }
                if (success) {
                    setRecoveryDecisionUnconfirmed(txn_id, false);
                    for (auto& participant : recovery_txn.participants) {
                        if (!sendAbort(participant, txn_id)) {
                            success = false;
                            THEMIS_ERROR("Recovery: failed to send ABORT to shard {} for in-doubt txn {}",
                                        participant.shard_id, txn_id);
                        }
                    }
                } else if (recovery_txn.error_detail.empty()) {
                    recovery_txn.error_detail =
                        "Recovery ABORT replay is blocked because participant identities or endpoints are unresolved";
                }
                if (success) {
                    recovery_txn.state = TransactionState::ABORTED;
                } else {
                    if (recovery_txn.error_detail.empty()) {
                        recovery_txn.error_detail =
                            "Recovery ABORT replay failed; transaction remains in-doubt";
                    }
                }
            }

            {
                std::lock_guard<std::timed_mutex> lock(mutex_);
                transactions_[txn_id] = recovery_txn;
                if (success) {
                    recovery_blockers_.erase(txn_id);
                } else {
                    recovery_blockers_.insert(txn_id);
                }
            }

            if (!success) {
                continue;
            }

            logTransactionForRecovery(recovery_txn);
            {
                std::lock_guard<std::timed_mutex> lock(mutex_);
                recovery_blockers_.erase(txn_id);
            }
            clearRecoveryTimeoutBlocker(txn_id);
            ++recovered_count;
        }
        
        THEMIS_INFO("Transaction recovery complete - processed {} transactions", 
                   recovered_count);
        recovery_initialized_.store(true, std::memory_order_relaxed);
        return recovered_count;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("Transaction recovery failed: {}", e.what());
        throw;
    }
}

/**
 * @brief --------------------------------------------------------------------------- Percolator-style commit path (used for SNAPSHOT_ISOLATION transactions) ---------------------------------------------------------------------------
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: preparePhase(), THEMIS_WARN(), sendAbort(), now_with_uncertainty(), THEMIS_DEBUG(), count(), waitUntil(), emplace_back().
 */
bool DistributedTransactionCoordinator::percolatorCommit(DistributedTransaction& txn) {
    // Step 0: Cross-shard write-write conflict detection via the prepare phase.
    // Every participant must vote before the coordinator assigns a commit
    // timestamp.  This prevents write-skew anomalies where two overlapping
    // snapshot-isolation transactions both observe a consistent state and both
    // commit conflicting writes to different shards.
    if (!preparePhase(txn)) {
        THEMIS_WARN("Percolator conflict detected for txn {} — aborting: {}",
                    txn.transaction_id, txn.error_detail);
        {
            std::lock_guard<std::timed_mutex> lock(mutex_);
            txn.state = TransactionState::ABORTING;
            recovery_blockers_.insert(txn.transaction_id);
        }
        if (!logDecisionStateForRecovery(
                txn, false, "decision", "percolator_prepare_failed")) {
            txn.error_detail += "; durable ABORT decision could not be confirmed";
            return false;
        }
        // A participant that prepared but whose vote was lost must also receive
        // ABORT so it can release any locks or tentative writes it acquired.
        bool all_aborted = true;
        for (auto& participant : txn.participants) {
            if (!sendAbort(participant, txn.transaction_id)) {
                all_aborted = false;
            }
        }
        std::lock_guard<std::timed_mutex> lock(mutex_);
        if (!all_aborted) {
            return false;
        }
        txn.state = TransactionState::ABORTED;
        recovery_blockers_.erase(txn.transaction_id);
        return false;
    }

    // Step 1: Derive commit timestamp.
    // Use the *latest* bound so every concurrent snapshot read that started
    // before this commit is guaranteed to see either the old or new version.
    const auto tt_interval = truetime_->now_with_uncertainty();
    txn.commit_time         = tt_interval.latest;

    THEMIS_DEBUG("Percolator txn {} commit_ts={} (TrueTime [earliest={}, latest={}])",
                 txn.transaction_id,
                 txn.commit_time.count(),
                 tt_interval.earliest.count(),
                 tt_interval.latest.count());

    // Step 2: Commit-wait.
    // commit_time was drawn from now_with_uncertainty().latest which already
    // incorporates the uncertainty bound; waiting until commit_time is
    // sufficient to guarantee TT.now().earliest > commit_time.
    truetime_->waitUntil(txn.commit_time);

    {
        std::lock_guard<std::timed_mutex> lock(mutex_);
        txn.state = TransactionState::COMMITTING;
        markCommitDecisionUncertain(txn.transaction_id);
    }
    bool decision_durable = false;
    try {
        decision_durable = logDecisionStateForRecovery(txn, true, "decision");
    } catch (const std::exception& error) {
        THEMIS_ERROR("Percolator COMMIT WAL write for transaction {} failed: {}",
                     txn.transaction_id, error.what());
    }
    if (!decision_durable) {
        markRecoveryTimeoutBlocker(txn.transaction_id);
        std::lock_guard<std::timed_mutex> lock(mutex_);
        txn.error_detail = "Percolator COMMIT WAL outcome is uncertain; restart recovery is required";
        recovery_blockers_.insert(txn.transaction_id);
        return false;
    }
    clearCommitDecisionUncertain(txn.transaction_id);

    // Step 3: Send COMMIT to all participants.
    {
        std::lock_guard<std::timed_mutex> lock(mutex_);
        txn.state = TransactionState::COMMITTING;
        recovery_blockers_.insert(txn.transaction_id);
    }

    std::vector<std::thread> threads;
    std::atomic<bool> all_committed{true};
    std::mutex error_mutex = {};
    std::vector<std::string> error_details;

    for (auto& participant : txn.participants) {
        // Capture a stable pointer rather than the loop variable reference,
        // which would be reused across iterations and cause data races.
        TransactionParticipant* p_ptr = &participant;
        threads.emplace_back([this, p_ptr, &txn, &all_committed,
                              &error_mutex, &error_details]() {
            if (!sendCommit(*p_ptr, txn.transaction_id, txn.commit_time)) {
                all_committed.store(false, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lk(error_mutex);
                error_details.push_back("Shard " + p_ptr->shard_id +
                                        " failed Percolator commit: " +
                                        p_ptr->error_msg);
            }
        });
    }

    for (auto& t : threads) {
        const bool joined = themis::utils::joinThreadWithin(t);
        if (!joined) {
            all_committed.store(false, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lk(error_mutex);
            error_details.push_back("commit worker thread join timed out");
        }
    }

    if (!all_committed.load()) {
        std::lock_guard<std::mutex> lk(error_mutex);
        txn.error_detail = "Percolator commit failures: ";
        for (const auto& e : error_details) {
            txn.error_detail += e + "; ";
        }
        THEMIS_ERROR("Percolator commit failed for txn {}: {}",
                     txn.transaction_id, txn.error_detail);
        std::lock_guard<std::timed_mutex> lock(mutex_);
        recovery_blockers_.insert(txn.transaction_id);
    }

    return all_committed.load();
}

} // namespace themis::sharding
