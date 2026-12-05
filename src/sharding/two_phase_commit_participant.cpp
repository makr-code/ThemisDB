/**
 * @file two_phase_commit_participant.cpp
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
// Two-Phase Commit (2PC) Participant – shard-side handler

#include "sharding/two_phase_commit_participant.h"
#include "sharding/metrics_registry.h"
#include "sharding/prometheus_metrics.h"
#include "sharding/wal_logging_helper.h"
#include "transaction/two_phase_commit_wal_recovery.h"
#include "utils/logger.h"
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <vector>

namespace themis::sharding {

TwoPhaseCommitParticipant::TwoPhaseCommitParticipant(
    const std::string&          shard_id,
    ValidateAndLockCallback     validate,
    ApplyOperationsCallback     apply,
    ReleaseLockCallback         release
)
    : TwoPhaseCommitParticipant(shard_id, Config{}, std::move(validate), std::move(apply), std::move(release))
{}

TwoPhaseCommitParticipant::TwoPhaseCommitParticipant(
    const std::string&          shard_id,
    const Config&               config,
    ValidateAndLockCallback     validate,
    ApplyOperationsCallback     apply,
    ReleaseLockCallback         release
)
    : shard_id_(shard_id)
    , config_(config)
    , validate_and_lock_(std::move(validate))
    , apply_operations_(std::move(apply))
    , release_locks_(std::move(release))
{
    if (config_.shared_wal_owner &&
        !config_.wal_directory.empty()) {
        throw std::invalid_argument(
            "participant WAL cannot configure both a dedicated directory and a shared owner");
    }
    if (!config_.shared_wal_owner &&
        !config_.shared_wal_stream_id.empty()) {
        throw std::invalid_argument(
            "participant shared_wal_stream_id requires shared_wal_owner");
    }
    if (!config_.wal_directory.empty() || config_.shared_wal_owner) {
        WALManagerConfig wal_cfg;
        wal_cfg.wal_directory = config_.wal_directory;
        wal_cfg.sync_on_write = config_.sync_wal_writes;
        wal_cfg.shared_owner = config_.shared_wal_owner;
        wal_cfg.shared_stream_id = config_.shared_wal_stream_id;
        wal_cfg.shared_codec_id =
            std::string(kParticipant2PCSharedWALCodec);
        wal_cfg.shared_shard_id = shard_id_;
        wal_cfg.recovery_callback = [this](const WALEntry& entry) {
            applyRecoveredEntry(entry);
            return true;
        };
        recovery_complete_ = false;
        wal_ = std::make_unique<WALManager>(
            wal_cfg, WALTypeDomain::PARTICIPANT_2PC);
        recovery_complete_ = std::none_of(
            transactions_.begin(), transactions_.end(), [](const auto& item) {
                return item.second.state == ParticipantTxnState::PREPARED;
            });
        if (!recovery_complete_) {
            (void)recoverFromWAL();
        }
        THEMIS_INFO("2PC participant [{}] WAL initialised for {}",
                    shard_id_, config_.shared_wal_owner
                        ? "shared stream " + config_.shared_wal_stream_id
                        : config_.wal_directory);
    }
}

/**
 * @brief ───────────────────────────────────────────────────────────────────────────── ShardRPCServer::RequestHandler interface ─────────────────────────────────────────────────────────────────────────────
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] coordinator_shard_id Identifier of the coordinator shard.
 * @param[in] transaction_data Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::chrono::steady_clock::now(), lock(), find(), end(), THEMIS_DEBUG(), nlohmann::json::parse(), value(), nlohmann::json::array().
 */

bool TwoPhaseCommitParticipant::onPrepare(
    const std::string& transaction_id,
    const std::string& coordinator_shard_id,
    const std::string& transaction_data
) {
    if (transaction_id.empty() || coordinator_shard_id.empty()) {
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    nlohmann::json parsed;
    nlohmann::json ops;
    EpochToken token;
    bool payload_valid = true;
    try {
        parsed = nlohmann::json::parse(transaction_data);
        ops = parsed.value("operations", nlohmann::json::array());
        if (!ops.is_array() || !parsed.contains("fencing_token") ||
            !parsed["fencing_token"].is_object()) {
            payload_valid = false;
        } else {
            const auto& token_json = parsed["fencing_token"];
            token.epoch = token_json.at("epoch").get<EpochNumber>();
            token.issuer = token_json.at("issuer").get<NodeId>();
            token.shard_id = token_json.at("shard_id").get<std::string>();
            const auto issued_at_ms = token_json.at("issued_at_ms").get<int64_t>();
            token.issued_at = std::chrono::system_clock::time_point{
                std::chrono::milliseconds{issued_at_ms}};
        }
    } catch (const std::exception& e) {
        THEMIS_WARN("2PC participant [{}] PREPARE {}: failed to parse payload – aborting: {}",
                    shard_id_, transaction_id, e.what());
        payload_valid = false;
    }

    const auto matchesPreparedRequest = [&](const ParticipantTransaction& existing) {
        return payload_valid &&
               token.issuer == coordinator_shard_id &&
               token.issuer == existing.fencing_token.issuer &&
               token.shard_id == existing.fencing_token.shard_id &&
               token.epoch == existing.fencing_token.epoch &&
               ops == existing.operations;
    };

    std::unique_lock<std::mutex> lock(mutex_);
    if (!wal_ || durability_failed_ || !recovery_complete_) {
        return false;
    }
    if (!storageCallbacksConfigured()) {
        THEMIS_ERROR("2PC participant [{}] PREPARE rejected: storage and lock callbacks are required",
                     shard_id_);
        return false;
    }

    auto it = transactions_.find(transaction_id);
    if (it != transactions_.end()) {
        if (!matchesPreparedRequest(it->second)) {
            return false;
        }
        THEMIS_DEBUG("2PC participant [{}] duplicate PREPARE for {} – returning stored vote {}",
                     shard_id_, transaction_id, it->second.vote_committed);
        return it->second.vote_committed;
    }
    if (recoveryBlockersLocked() != 0) {
        return false;
    }

    lock.unlock();
    FencingResult fencing_result = FencingResult::INVALID_TOKEN;
    if (payload_valid && config_.fencing_manager &&
        config_.fencing_manager->config().shard_id == shard_id_ &&
        token.issuer == coordinator_shard_id) {
        fencing_result = config_.fencing_manager->checkToken(token, coordinator_shard_id);
    }
    lock.lock();

    if (!wal_ || durability_failed_ || !recovery_complete_) {
        return false;
    }

    it = transactions_.find(transaction_id);
    if (it != transactions_.end()) {
        if (!matchesPreparedRequest(it->second)) {
            return false;
        }
        return it->second.vote_committed;
    }
    if (recoveryBlockersLocked() != 0) {
        return false;
    }

    if (fencing_result != FencingResult::ALLOWED) {
        ParticipantTransaction txn;
        txn.transaction_id = transaction_id;
        txn.coordinator_shard_id = coordinator_shard_id;
        txn.state = ParticipantTxnState::ABORTED;
        txn.vote_committed = false;
        txn.prepared_at = std::chrono::steady_clock::now();
        transactions_[transaction_id] = std::move(txn);
        if (wal_ && !logToWAL(WALEntryType::PREPARE_TX, transaction_id, {
            {"transaction_id", transaction_id},
            {"coordinator_shard", coordinator_shard_id},
            {"shard_id", shard_id_},
            {"vote", false},
            {"fencing_result", toString(fencing_result)}
        }, true)) {
            durability_failed_ = true;
        }
        return false;
    }

    bool vote = false;
    try {
        vote = validate_and_lock_(transaction_id, ops);
    } catch (const std::exception& e) {
        THEMIS_WARN("2PC participant [{}] PREPARE {}: lock/validation error: {}",
                    shard_id_, transaction_id, e.what());
    }

    // Record state
    ParticipantTransaction txn;
    txn.transaction_id = transaction_id;
    txn.coordinator_shard_id = coordinator_shard_id;
    txn.operations     = std::move(ops);
    txn.fencing_token  = token;
    txn.vote_committed = vote;
    txn.prepared_at    = std::chrono::steady_clock::now();
    txn.state          = vote ? ParticipantTxnState::PREPARED : ParticipantTxnState::ABORTED;
    transactions_[transaction_id] = txn;

    // Log to WAL (must be durable before returning vote to coordinator)
    const bool prepare_wal_written = logToWAL(WALEntryType::PREPARE_TX, transaction_id, {
        {"transaction_id",      transaction_id},
        {"coordinator_shard",   coordinator_shard_id},
        {"shard_id",            shard_id_},
        {"vote",                vote},
        {"operations",          transactions_[transaction_id].operations},
        {"fencing_token", {
            {"epoch", token.epoch},
            {"issuer", token.issuer},
            {"shard_id", token.shard_id},
            {"issued_at_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                token.issued_at.time_since_epoch()).count()}
        }}
    }, true);
    if (wal_ && !prepare_wal_written) {
        durability_failed_ = true;
        if (release_locks_) {
            try { release_locks_(transaction_id); }
            catch (const std::exception& e) {
                THEMIS_WARN("2PC participant [{}] PREPARE {}: lock release failed after WAL error: {}",
                            shard_id_, transaction_id, e.what());
            }
        }
        auto& failed_txn = transactions_[transaction_id];
        failed_txn.vote_committed = false;
        failed_txn.state = ParticipantTxnState::ABORTED;
        vote = false;
    }

    total_prepares_.fetch_add(1, std::memory_order_relaxed);

    // Record Prometheus participant response latency
    const double latency_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCParticipantResponse(shard_id_, "prepare", latency_ms);
    }

    THEMIS_DEBUG("2PC participant [{}] PREPARE {} – vote={}",
                 shard_id_, transaction_id, vote ? "COMMIT" : "ABORT");
    return vote;
}

/**
 * @brief On Commit.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Retries a transaction with a previously durable COMMIT intent or
 *          acknowledges an already durable COMMIT. A first COMMIT without an
 *          authoritative timestamp is rejected.
 */
bool TwoPhaseCommitParticipant::onCommit(const std::string& transaction_id) {
    return onCommitInternal(transaction_id, std::nullopt);
}

bool TwoPhaseCommitParticipant::onCommitFromCoordinator(
    const std::string& transaction_id,
    const std::string& coordinator_shard_id
) {
    if (coordinator_shard_id.empty()) {
        return false;
    }
    return onCommitInternal(transaction_id, coordinator_shard_id);
}

bool TwoPhaseCommitParticipant::onCommitFromCoordinator(
    const std::string& transaction_id,
    const std::string& coordinator_shard_id,
    int64_t commit_timestamp_ns
) {
    if (coordinator_shard_id.empty() || commit_timestamp_ns <= 0) {
        return false;
    }
    return onCommitInternal(
        transaction_id, coordinator_shard_id, commit_timestamp_ns);
}

bool TwoPhaseCommitParticipant::onCommitInternal(
    const std::string& transaction_id,
    const std::optional<std::string>& coordinator_shard_id,
    std::optional<int64_t> commit_timestamp_ns
) {
    if (transaction_id.empty()) {
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);

    if (!wal_ || durability_failed_ || !recovery_complete_) {
        return false;
    }

    auto it = transactions_.find(transaction_id);
    if (coordinator_shard_id &&
        (it == transactions_.end() ||
         it->second.coordinator_shard_id != *coordinator_shard_id)) {
        THEMIS_ERROR("2PC participant [{}] COMMIT {} rejected: coordinator identity mismatch",
                     shard_id_, transaction_id);
        return false;
    }

    // Idempotency: already committed
    if (it != transactions_.end() && it->second.state == ParticipantTxnState::COMMITTED) {
        if (commit_timestamp_ns &&
            (*commit_timestamp_ns <= 0 ||
             it->second.commit_timestamp != *commit_timestamp_ns)) {
            THEMIS_ERROR("2PC participant [{}] duplicate COMMIT {} rejected: "
                         "timestamp differs from durable record",
                         shard_id_, transaction_id);
            return false;
        }
        THEMIS_DEBUG("2PC participant [{}] duplicate COMMIT for {} – idempotent ok",
                     shard_id_, transaction_id);
        return true;
    }
    // Cannot commit something we aborted or that we never prepared
    if (it == transactions_.end() || it->second.state == ParticipantTxnState::ABORTED) {
        THEMIS_ERROR("2PC participant [{}] COMMIT for unknown/aborted txn {}",
                     shard_id_, transaction_id);
        return false;
    }

    auto& txn = it->second;
    if (commit_timestamp_ns) {
        if (*commit_timestamp_ns <= 0 ||
            (txn.commit_timestamp != 0 &&
             txn.commit_timestamp != *commit_timestamp_ns)) {
            txn.resolution_pending = true;
            THEMIS_ERROR("2PC participant [{}] COMMIT {} rejected: timestamp conflicts "
                         "with prepared transaction", shard_id_, transaction_id);
            return false;
        }
        if (txn.commit_timestamp == 0) {
            if (!logToWAL(WALEntryType::COMMIT_INTENT, transaction_id, {
                    {"transaction_id", transaction_id},
                    {"coordinator_shard", txn.coordinator_shard_id},
                    {"shard_id", shard_id_},
                    {"phase", "commit_intent"},
                    {"commit_timestamp", *commit_timestamp_ns}
                }, true)) {
                durability_failed_ = true;
                txn.resolution_pending = true;
                THEMIS_ERROR("2PC participant [{}] COMMIT {} intent could not be durably "
                             "recorded; apply was not attempted",
                             shard_id_, transaction_id);
                return false;
            }
            txn.commit_timestamp = *commit_timestamp_ns;
        }
    } else if (txn.commit_timestamp == 0) {
        txn.resolution_pending = true;
        THEMIS_ERROR(
            "2PC participant [{}] COMMIT {} rejected: authoritative decision "
            "timestamp is required before intent or apply",
            shard_id_, transaction_id);
        return false;
    }
    if (txn.commit_timestamp <= 0) {
        txn.resolution_pending = true;
        return false;
    }

    if (!apply_operations_) {
        txn.resolution_pending = true;
        THEMIS_ERROR("2PC participant [{}] COMMIT {} rejected: storage apply callback is missing",
                     shard_id_, transaction_id);
        return false;
    }

    // Apply buffered operations to the storage engine
    bool applied = false;
    FencingResult fencing_result = FencingResult::INVALID_TOKEN;
    if (config_.fencing_manager &&
        config_.fencing_manager->config().shard_id == shard_id_) {
        try {
            fencing_result = config_.fencing_manager->applyWithToken(
                txn.fencing_token, txn.fencing_token.issuer, [&] {
                    applied = apply_operations_(
                        txn.coordinator_shard_id, transaction_id,
                        txn.operations, txn.commit_timestamp);
                });
        } catch (const std::exception& e) {
            THEMIS_ERROR("2PC participant [{}] COMMIT {}: apply error: {}",
                         shard_id_, transaction_id, e.what());
            applied = false;
        }
    }

    if (fencing_result != FencingResult::ALLOWED || !applied) {
        txn.resolution_pending = true;
        THEMIS_ERROR("2PC participant [{}] COMMIT {} rejected (fencing={}, applied={})",
                     shard_id_, transaction_id, toString(fencing_result), applied);
        return false;
    }

    // Durable commit record
    if (!logToWAL(WALEntryType::COMMIT_TX, transaction_id, {
        {"transaction_id", transaction_id},
        {"shard_id",       shard_id_},
        {"commit_timestamp", txn.commit_timestamp}
    }, true)) {
        THEMIS_ERROR("2PC participant [{}] COMMIT {} could not be durably recorded",
                     shard_id_, transaction_id);
        durability_failed_ = true;
        return false;
    }

    txn.state = ParticipantTxnState::COMMITTED;

    // Release locks only after the commit record is durable.
    if (release_locks_) {
        try { release_locks_(transaction_id); }
        catch (const std::exception& e) {
            THEMIS_WARN("2PC participant [{}] COMMIT {}: lock release error (ignored): {}",
                        shard_id_, transaction_id, e.what());
        }
    }

    total_commits_.fetch_add(1, std::memory_order_relaxed);

    // Record Prometheus participant response latency
    const double latency_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCParticipantResponse(shard_id_, "commit", latency_ms);
    }

    THEMIS_DEBUG("2PC participant [{}] COMMIT {} applied successfully", shard_id_, transaction_id);
    return true;
}

/**
 * @brief On Abort.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: std::chrono::steady_clock::now(), lock(), find(), end(), THEMIS_DEBUG(), THEMIS_ERROR(), release_locks_(), THEMIS_WARN().
 */
bool TwoPhaseCommitParticipant::onAbort(const std::string& transaction_id) {
    return onAbortInternal(transaction_id, std::nullopt);
}

bool TwoPhaseCommitParticipant::onAbortFromCoordinator(
    const std::string& transaction_id,
    const std::string& coordinator_shard_id
) {
    if (coordinator_shard_id.empty()) {
        return false;
    }
    return onAbortInternal(transaction_id, coordinator_shard_id);
}

bool TwoPhaseCommitParticipant::onAbortInternal(
    const std::string& transaction_id,
    const std::optional<std::string>& coordinator_shard_id
) {
    if (transaction_id.empty()) {
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);

    if (!wal_ || durability_failed_ || !recovery_complete_) {
        return false;
    }

    auto it = transactions_.find(transaction_id);
    if (it != transactions_.end() && it->second.commit_timestamp != 0) {
        THEMIS_ERROR("2PC participant [{}] ABORT {} rejected after durable COMMIT intent",
                     shard_id_, transaction_id);
        return false;
    }
    if (coordinator_shard_id && it != transactions_.end() &&
        it->second.coordinator_shard_id != *coordinator_shard_id) {
        THEMIS_ERROR("2PC participant [{}] ABORT {} rejected: coordinator identity mismatch",
                     shard_id_, transaction_id);
        return false;
    }

    // Idempotency: already aborted
    if (it != transactions_.end() && it->second.state == ParticipantTxnState::ABORTED) {
        THEMIS_DEBUG("2PC participant [{}] duplicate ABORT for {} – idempotent ok",
                     shard_id_, transaction_id);
        return true;
    }
    // If the transaction was committed, we cannot abort it
    if (it != transactions_.end() && it->second.state == ParticipantTxnState::COMMITTED) {
        THEMIS_ERROR("2PC participant [{}] ABORT for already-committed txn {}",
                     shard_id_, transaction_id);
        return false;
    }

    if (!logToWAL(WALEntryType::ABORT_TX, transaction_id, {
            {"transaction_id", transaction_id},
            {"coordinator_shard", coordinator_shard_id.value_or(
                it != transactions_.end() ? it->second.coordinator_shard_id : std::string{})},
            {"shard_id",       shard_id_}
        }, true)) {
        durability_failed_ = true;
        return false;
    }

    // Release locks (if any were acquired in PREPARE)
    if (release_locks_) {
        try { release_locks_(transaction_id); }
        catch (const std::exception& e) {
            THEMIS_WARN("2PC participant [{}] ABORT {}: lock release error (ignored): {}",
                        shard_id_, transaction_id, e.what());
        }
    }

    // Record abort
    if (it != transactions_.end()) {
        it->second.state = ParticipantTxnState::ABORTED;
    } else {
        // Never prepared – still record the abort for completeness
        ParticipantTransaction txn;
        txn.transaction_id = transaction_id;
        txn.coordinator_shard_id = coordinator_shard_id.value_or("");
        txn.state          = ParticipantTxnState::ABORTED;
        txn.vote_committed = false;
        txn.prepared_at    = std::chrono::steady_clock::now();
        transactions_[transaction_id] = std::move(txn);
    }

    total_aborts_.fetch_add(1, std::memory_order_relaxed);

    // Record Prometheus participant response latency
    const double latency_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    if (auto m = ShardingMetricsRegistry::instance().getMetrics()) {
        m->record2PCParticipantResponse(shard_id_, "abort", latency_ms);
    }

    THEMIS_DEBUG("2PC participant [{}] ABORT {} completed", shard_id_, transaction_id);
    return true;
}

ShardRPCServer::HealthInfo
TwoPhaseCommitParticipant::onHealthCheck() {
    std::lock_guard<std::mutex> lock(mutex_);
    ShardRPCServer::HealthInfo info;
    const auto uptime = std::chrono::steady_clock::now() - start_time_;
    info.is_healthy     = wal_ && storageCallbacksConfigured() &&
                          !durability_failed_ && recovery_complete_ &&
                          recoveryBlockersLocked() == 0;
    info.version        = "1.0";
    info.uptime_seconds = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(uptime).count());
    return info;
}

// ─────────────────────────────────────────────────────────────────────────────
// Participant-specific API
// ─────────────────────────────────────────────────────────────────────────────

std::optional<ParticipantTxnState>
TwoPhaseCommitParticipant::getTransactionState(const std::string& transaction_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
      return std::nullopt;
    }
    return it->second.state;
}

/**
 * @brief Mark expired PREPAREs unresolved without overriding the coordinator.
 * @return Zero; timeout monitoring never aborts a prepared transaction.
 */
size_t TwoPhaseCommitParticipant::abortTimedOutTransactions() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!recovery_complete_ || durability_failed_) {
        return 0;
    }
    auto now = std::chrono::steady_clock::now();
    for (auto& [txn_id, txn] : transactions_) {
        if (txn.state != ParticipantTxnState::PREPARED) {
          continue;
        }
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - txn.prepared_at
        );
        if (elapsed >= config_.prepare_timeout && !txn.timeout_reported) {
            THEMIS_WARN("2PC participant [{}] prepared txn {} timed out; retaining locks "
                        "until the coordinator decision is delivered",
                        shard_id_, txn_id);
            txn.resolution_pending = true;
            txn.timeout_reported = true;
            total_timeouts_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return 0;
}

/**
 * @brief Recover From WAL.
 * @return Return value.
 * @details Restores prepared locks after the WAL manager has streamed the full
 *          durable log into the transaction state map.
 */
size_t TwoPhaseCommitParticipant::recoverFromWAL() {
    if (!wal_) {
      return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);

    if (recovery_complete_) {
        return static_cast<size_t>(std::count_if(
            transactions_.begin(), transactions_.end(), [](const auto& item) {
                return item.second.state == ParticipantTxnState::PREPARED;
            }));
    }

    THEMIS_INFO("2PC participant [{}] recovering from WAL…", shard_id_);

    size_t in_doubt = 0;
    std::vector<std::string> restored_transactions;
    std::vector<std::string> attempted_lock_restores;

    try {
        for (const auto& [txn_id, txn] : transactions_) {
            if (txn.state == ParticipantTxnState::PREPARED) {
                restored_transactions.push_back(txn_id);
            }
        }

        if (!restored_transactions.empty() &&
            (!validate_and_lock_ || !release_locks_)) {
            throw std::runtime_error(
                "cannot restore prepared participant transactions without lock callbacks");
        }

        for (const auto& txn_id : restored_transactions) {
            const auto it = transactions_.find(txn_id);
            if (it == transactions_.end() ||
                it->second.state != ParticipantTxnState::PREPARED) {
                continue;
            }
            attempted_lock_restores.push_back(txn_id);
            if (!validate_and_lock_(txn_id, it->second.operations)) {
                throw std::runtime_error(
                    "could not restore participant locks for prepared transaction " + txn_id);
            }
        }

        // Count in-doubt transactions (prepared, no commit/abort)
        for (const auto& [txn_id, txn] : transactions_) {
            if (txn.state == ParticipantTxnState::PREPARED) {
                THEMIS_WARN("2PC participant [{}] in-doubt transaction found: {}",
                            shard_id_, txn_id);
                ++in_doubt;
            }
        }

        recovery_complete_ = true;
    } catch (const std::exception& e) {
        if (release_locks_) {
            for (const auto& txn_id : attempted_lock_restores) {
                try {
                    release_locks_(txn_id);
                } catch (...) {
                }
            }
        }
        durability_failed_ = true;
        THEMIS_ERROR("2PC participant [{}] WAL recovery failed: {}", shard_id_, e.what());
        throw;
    }

    THEMIS_INFO("2PC participant [{}] recovery complete – {} in-doubt transactions",
                shard_id_, in_doubt);
    return in_doubt;
}

void TwoPhaseCommitParticipant::applyRecoveredEntry(const WALEntry& entry) {
    if (entry.transaction_id.empty()) {
        return;
    }

    const auto& txn_id = entry.transaction_id;
    if (entry.type == WALEntryType::PREPARE_TX ||
        entry.type == WALEntryType::COMMIT_INTENT) {
        const auto existing = transactions_.find(txn_id);
        if (entry.type == WALEntryType::PREPARE_TX &&
            entry.data.value("phase", std::string{}) == "commit_intent") {
            throw std::runtime_error(
                "unsupported participant PREPARE_TX commit-intent encoding for " + txn_id);
        }
        if (entry.type == WALEntryType::COMMIT_INTENT) {
            int64_t commit_timestamp = 0;
            try {
                commit_timestamp = themis::transaction::detail::positive2PCCommitTimestamp(
                    entry.data.at("commit_timestamp"));
            } catch (const std::runtime_error&) {
                throw std::runtime_error(
                    "invalid participant COMMIT intent WAL timestamp for " + txn_id);
            }
            const auto coordinator =
                entry.data.value("coordinator_shard", std::string{});
            const auto shard =
                entry.data.value("shard_id", std::string{});
            if (existing == transactions_.end()) {
                throw std::runtime_error(
                    "participant WAL COMMIT intent has no matching PREPARE for " + txn_id);
            }
            if (existing->second.state != ParticipantTxnState::PREPARED) {
                throw std::runtime_error(
                    "participant WAL COMMIT intent conflicts with state for " + txn_id);
            }
            if (coordinator.empty() ||
                coordinator != existing->second.coordinator_shard_id ||
                shard != shard_id_ ||
                (existing->second.commit_timestamp != 0 &&
                 existing->second.commit_timestamp != commit_timestamp)) {
                throw std::runtime_error(
                    "participant WAL COMMIT intent conflicts for " + txn_id);
            }
            existing->second.commit_timestamp = commit_timestamp;
            existing->second.resolution_pending = true;
            return;
        }
        if (existing != transactions_.end()) {
            return;
        }

        ParticipantTransaction txn;
        txn.transaction_id = txn_id;
        txn.coordinator_shard_id =
            entry.data.value("coordinator_shard", std::string{});
        txn.vote_committed = entry.data.value("vote", true);
        txn.state = txn.vote_committed
            ? ParticipantTxnState::PREPARED
            : ParticipantTxnState::ABORTED;
        txn.resolution_pending = txn.vote_committed;
        txn.operations = entry.data.value("operations", nlohmann::json::array());
        if (entry.data.contains("fencing_token") &&
            entry.data["fencing_token"].is_object()) {
            const auto& token_json = entry.data["fencing_token"];
            txn.fencing_token.epoch = token_json.value("epoch", EpochNumber{0});
            txn.fencing_token.issuer = token_json.value("issuer", NodeId{});
            txn.fencing_token.shard_id = token_json.value("shard_id", std::string{});
            const auto issued_at_ms = token_json.value("issued_at_ms", int64_t{0});
            txn.fencing_token.issued_at = std::chrono::system_clock::time_point{
                std::chrono::milliseconds{issued_at_ms}};
            if (txn.coordinator_shard_id.empty()) {
                txn.coordinator_shard_id = txn.fencing_token.issuer;
            }
        }
        txn.prepared_at = std::chrono::steady_clock::now();
        transactions_[txn_id] = std::move(txn);
        return;
    }

    if (entry.type != WALEntryType::COMMIT_TX &&
        entry.type != WALEntryType::ABORT_TX) {
        return;
    }

    auto it = transactions_.find(txn_id);
    if (it == transactions_.end()) {
        ParticipantTransaction txn;
        txn.transaction_id = txn_id;
        txn.coordinator_shard_id =
            entry.data.value("coordinator_shard", std::string{});
        txn.prepared_at = std::chrono::steady_clock::now();
        txn.vote_committed = entry.type == WALEntryType::COMMIT_TX;
        it = transactions_.emplace(txn_id, std::move(txn)).first;
    }
    const auto terminal_coordinator =
        entry.data.value("coordinator_shard", std::string{});
    if (!terminal_coordinator.empty() &&
        !it->second.coordinator_shard_id.empty() &&
        terminal_coordinator != it->second.coordinator_shard_id) {
        throw std::runtime_error(
            "participant WAL terminal coordinator mismatch for " + txn_id);
    }

    if (entry.type == WALEntryType::COMMIT_TX) {
        if (it->second.state == ParticipantTxnState::ABORTED) {
            throw std::runtime_error("participant WAL contains COMMIT after ABORT for " + txn_id);
        }
        int64_t commit_timestamp = 0;
        if (entry.data.contains("commit_timestamp")) {
            try {
                commit_timestamp = themis::transaction::detail::positive2PCCommitTimestamp(
                    entry.data.at("commit_timestamp"));
            } catch (const std::runtime_error&) {
                throw std::runtime_error(
                    "invalid participant COMMIT WAL timestamp for " + txn_id);
            }
        }
        if (it->second.commit_timestamp != 0 &&
            (commit_timestamp == 0 ||
             it->second.commit_timestamp != commit_timestamp)) {
            throw std::runtime_error(
                "participant WAL COMMIT timestamp conflicts with prior intent for " + txn_id);
        }
        it->second.state = ParticipantTxnState::COMMITTED;
        if (commit_timestamp != 0) {
            it->second.commit_timestamp = commit_timestamp;
        }
    } else {
        if (it->second.state == ParticipantTxnState::COMMITTED) {
            throw std::runtime_error("participant WAL contains ABORT after COMMIT for " + txn_id);
        }
        if (it->second.commit_timestamp != 0) {
            throw std::runtime_error(
                "participant WAL contains ABORT after COMMIT intent for " + txn_id);
        }
        it->second.state = ParticipantTxnState::ABORTED;
    }
}

size_t TwoPhaseCommitParticipant::recoveryBlockersLocked() const {
    const auto now = std::chrono::steady_clock::now();
    return static_cast<size_t>(std::count_if(
        transactions_.begin(), transactions_.end(), [this, now](const auto& item) {
            return item.second.state == ParticipantTxnState::PREPARED &&
                   (item.second.resolution_pending ||
                    now - item.second.prepared_at >= config_.prepare_timeout);
        }));
}

nlohmann::json TwoPhaseCommitParticipant::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    size_t prepared_count  = 0;
    size_t committed_count = 0;
    size_t aborted_count   = 0;

    for (const auto& [id, txn] : transactions_) {
        switch (txn.state) {
            case ParticipantTxnState::PREPARED:   ++prepared_count;  break;
            case ParticipantTxnState::COMMITTED:  ++committed_count; break;
            case ParticipantTxnState::ABORTED:    ++aborted_count;   break;
        }
    }

    const auto uptime = std::chrono::steady_clock::now() - start_time_;
    std::string wal_recovery_status = "disabled";
    if (wal_) {
        switch (wal_->getRecoveryResult().status) {
            case themis::WALStorage::RecoveryStatus::InProgress:
                wal_recovery_status = "in_progress";
                break;
            case themis::WALStorage::RecoveryStatus::Complete:
                wal_recovery_status = "complete";
                break;
            case themis::WALStorage::RecoveryStatus::TruncatedTail:
                wal_recovery_status = "truncated_tail";
                break;
            case themis::WALStorage::RecoveryStatus::Corrupted:
                wal_recovery_status = "corrupted";
                break;
            case themis::WALStorage::RecoveryStatus::TimedOut:
                wal_recovery_status = "timed_out";
                break;
            case themis::WALStorage::RecoveryStatus::Failed:
                wal_recovery_status = "failed";
                break;
        }
    }

    const auto in_doubt_count = recoveryBlockersLocked();
    const bool ready = wal_ && storageCallbacksConfigured() && !durability_failed_ &&
                       recovery_complete_ && in_doubt_count == 0;
    return {
        {"shard_id",               shard_id_},
        {"uptime_seconds",         static_cast<uint64_t>(
                                       std::chrono::duration_cast<std::chrono::seconds>(uptime).count())},
        {"recovery_complete",      recovery_complete_},
        {"ready",                  ready},
        {"recovery_status",        !wal_ ? "disabled" :
                                   durability_failed_ ? "failed" :
                                   !recovery_complete_ ? "running" :
                                   !storageCallbacksConfigured() ? "blocked" :
                                   in_doubt_count != 0 ? "blocked" : "complete"},
        {"active_in_doubt",        in_doubt_count},
        {"wal_recovery_status",    wal_recovery_status},
        {"total_prepares",         total_prepares_.load()},
        {"total_commits",          total_commits_.load()},
        {"total_aborts",           total_aborts_.load()},
        {"total_timeouts",         total_timeouts_.load()},
        {"active_prepared",        prepared_count},
        {"active_committed",       committed_count},
        {"active_aborted",         aborted_count}
    };
}

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Log To WAL.
 * @param[in] type Input parameter.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] data Input parameter.
 * @details Calls: WALLoggingHelper::appendEntry(), get().
 */
bool TwoPhaseCommitParticipant::logToWAL(
    WALEntryType       type,
    const std::string& txn_id,
    const nlohmann::json& data,
    bool force_sync
) {
    if (!wal_) {
        return false;
    }
    return WALLoggingHelper::appendEntryWithResult(
        wal_.get(), type, txn_id, data,
        config_.sync_wal_writes || force_sync,
        "participant", shard_id_
    ).has_value();
}

} // namespace themis::sharding
