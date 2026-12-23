/**
 * @file replication_coordinator.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/replication_coordinator.h"
#include "utils/logger.h"
#include <algorithm>
#include <iterator>

namespace themis {
namespace sharding {

ReplicationCoordinator::ReplicationCoordinator(std::shared_ptr<WALShipper> shipper)
    : shipper_(std::move(shipper)) {
    if (shipper_) {
        shipper_->setAcknowledgementObserver(
            [this](const std::string& replica_id, const LSN& lsn) {
                recordAcknowledgment(ReplicationAcknowledgment{
                    replica_id,
                    shipper_->getPrimaryId(),
                    shipper_->getSourceEpoch(),
                    lsn,
                    "applied"});
            },
            this);
    } else {
        THEMIS_WARN(
            "ReplicationCoordinator created without WALShipper; "
            "non-ONE write concerns will fail closed");
    }
}

ReplicationCoordinator::~ReplicationCoordinator() {
    enabled_.store(false, std::memory_order_release);

    // Clearing the observer synchronizes with an active callback before this
    // coordinator's pending state is destroyed.
    if (shipper_) {
        shipper_->clearAcknowledgementObserver(this);
    }

    pending_cv_.notify_all();
    
    try {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        for (auto& [lsn_key, pending] : pending_writes_) {
            try {
                if (pending.db_connection) {
                    pending.db_connection.reset();
                }
            } catch (...) {
                THEMIS_WARN("Exception during connection cleanup in destructor for LSN {}", lsn_key);
            }
        }
        pending_writes_.clear();
    } catch (...) {
        THEMIS_ERROR("Exception during ReplicationCoordinator destructor cleanup");
    }
}

/**
 * @brief Wait For Replication.
 * @param[in] entry_lsn Input parameter.
 * @param[in] concern Input parameter.
 * @return Return value.
 * @details Calls: getReplicaCount(), calculateRequiredReplicas(), std::chrono::steady_clock::now(), toString(), lock(), try_emplace(), wait_for(), find().
 */
ReplicationCoordinator::ReplicationResult ReplicationCoordinator::waitForReplication(
    const LSN& entry_lsn,
    const WriteConcernConfig& concern
) {
    ReplicationResult result;
    result.replicas_acknowledged = 1;
    result = preflightWriteConcern(concern);
    if (!result.success || concern.level == WriteConcern::ONE) {
        return result;
    }
    result.success = false;

    const auto replica_info = shipper_->getReplicaInfo();
    std::unordered_set<std::string> expected_replica_ids;
    expected_replica_ids.reserve(replica_info.size());
    for (const auto& replica : replica_info) {
        if (!replica.replica_id.empty()) {
            expected_replica_ids.insert(replica.replica_id);
        }
    }
    const size_t total_replicas = expected_replica_ids.size() + 1;
    const size_t required = std::max<size_t>(
        calculateRequiredReplicas(concern.level, total_replicas), 2);
    result.replicas_required = required;

    auto start = std::chrono::steady_clock::now();
    std::string lsn_key = entry_lsn.toString();

    // Register first. A durable ACK that arrives after registration is caught
    // by recordAcknowledgment(); one committed before the topology snapshot
    // is visible in ReplicaInfo and seeded below. This closes both sides of
    // the early-ACK race.
    {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        auto [pending, inserted] =
            pending_writes_.try_emplace(lsn_key, entry_lsn, concern,
                                        expected_replica_ids);
        if (!inserted) {
            result.error_message =
                "Replication wait already registered for LSN " + lsn_key;
            return result;
        }

        for (const auto& replica : replica_info) {
            if (!replica.replica_id.empty() &&
                replica.is_healthy &&
                !replica.shipping_blocked &&
                entry_lsn <= replica.last_confirmed_lsn) {
                pending->second.acknowledged_replicas.insert(
                    replica.replica_id);
            }
        }
        auto early = early_acknowledgements_.find(lsn_key);
        if (early != early_acknowledgements_.end()) {
            for (const auto& replica_id : early->second.replica_ids) {
                if (pending->second.expected_replica_ids.contains(replica_id)) {
                    pending->second.acknowledged_replicas.insert(replica_id);
                }
            }
            early_acknowledgements_.erase(early);
        }
        result.replicas_acknowledged =
            1 + pending->second.acknowledged_replicas.size();
    }

    bool met_concern = false;
    {
        std::unique_lock<std::mutex> lock(pending_mutex_);
        met_concern = pending_cv_.wait_for(
            lock,
            concern.timeout,
            [this, &lsn_key, total_replicas]() {
                if (!enabled_.load(std::memory_order_acquire)) {
                    return true;
                }
                auto it = pending_writes_.find(lsn_key);
                if (it == pending_writes_.end()) {
                    return true;
                }
                if (!enabled_.load(std::memory_order_acquire)) {
                    return true;
                }
                return hasMetConcern(it->second, total_replicas);
            }
        );
        if (!enabled_.load(std::memory_order_acquire)) {
            met_concern = false;
        }

        auto end = std::chrono::steady_clock::now();
        result.latency = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

        auto it = pending_writes_.find(lsn_key);
        if (it != pending_writes_.end()) {
            result.replicas_acknowledged =
                1 + it->second.acknowledged_replicas.size();
            it->second.completed = true;
        }

        if (it != pending_writes_.end()) {
            try {
                if (it->second.db_connection) {
                    it->second.db_connection.reset();
                }
            } catch (...) {
                // Suppress exception to ensure cleanup proceeds
                THEMIS_WARN("Exception during connection cleanup for LSN {}", lsn_key);
            }
        }

        pending_writes_.erase(lsn_key);
    }

    if (met_concern && enabled_.load(std::memory_order_acquire)) {
        result.success = true;
        THEMIS_DEBUG("Write concern {} met for LSN {} ({}/{} replicas, {}ms)",
                     toString(concern.level), lsn_key,
                     result.replicas_acknowledged, required, result.latency.count());
    } else {
        result.error_message = "Write concern timeout: only " +
                      std::to_string(result.replicas_acknowledged) + "/" +
                      std::to_string(required) + " replicas acknowledged within " +
                      std::to_string(concern.timeout.count()) + "ms";
        THEMIS_WARN("{}", result.error_message);
    }

    cleanupPendingWrites();

    return result;
}

ReplicationCoordinator::ReplicationResult
ReplicationCoordinator::preflightWriteConcern(
    const WriteConcernConfig& concern
) const {
    ReplicationResult result;
    result.replicas_acknowledged = 1;

    if (concern.level == WriteConcern::INVALID) {
        result.error_message = "Unsupported or malformed write concern";
        result.replicas_required = 1;
        return result;
    }

    if (concern.level == WriteConcern::ONE) {
        result.success = true;
        result.replicas_required = 1;
        return result;
    }

    result.replicas_required = 2;
    if (!preflightWriteConcern(concern.level, result.error_message)) {
        return result;
    }
    const auto replica_info = shipper_->getReplicaInfo();
    result.replicas_required = std::max<size_t>(
        calculateRequiredReplicas(
            concern.level, replica_info.size() + 1),
        2);

    result.success = true;
    return result;
}

/**
 * @brief Record Acknowledgment.
 * @param[in] replica_id Identifier of the replica.
 * @param[in] lsn Input parameter.
 * @details Calls: empty(), spdlog::error(), toString(), lock(), find(), end(), load(), fetch_add().
 */
void ReplicationCoordinator::recordAcknowledgment(
    const ReplicationAcknowledgment& acknowledgment) {
    if (!shipper_ || acknowledgment.replica_id.empty()) {
        spdlog::error("ReplicationCoordinator: rejecting acknowledgement without verified replica identity");
        return;
    }

    if (!enabled_.load(std::memory_order_acquire)) {
        return;
    }

    if (acknowledgment.outcome != "applied" ||
        acknowledgment.primary_id != shipper_->getPrimaryId() ||
        acknowledgment.source_epoch == 0 ||
        acknowledgment.source_epoch != shipper_->getSourceEpoch()) {
        THEMIS_WARN(
            "Ignoring unverified replication acknowledgement from '{}' for LSN {}",
            acknowledgment.replica_id, acknowledgment.applied_lsn.toString());
        return;
    }

    const auto configured_replicas = shipper_->getReplicaInfo();
    const bool configured = std::any_of(
        configured_replicas.begin(), configured_replicas.end(),
        [&acknowledgment](const ReplicaInfo& replica) {
            return replica.replica_id == acknowledgment.replica_id;
        });
    if (!configured) {
        THEMIS_WARN("Ignoring acknowledgement from unknown replica '{}' for LSN {}",
                    acknowledgment.replica_id, acknowledgment.applied_lsn.toString());
        return;
    }
    bool notify = false;
    bool covered_pending_write = false;

    {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        for (auto& [pending_lsn, pending] : pending_writes_) {
            if (pending.completed ||
                acknowledgment.applied_lsn < pending.lsn ||
                !pending.expected_replica_ids.contains(
                    acknowledgment.replica_id)) {
                continue;
            }
            covered_pending_write = true;
            if (pending.acknowledged_replicas
                    .insert(acknowledgment.replica_id).second) {
                notify = true;
                THEMIS_DEBUG(
                    "Replica {} acknowledged pending LSN {} through {}",
                    acknowledgment.replica_id, pending_lsn,
                    acknowledgment.applied_lsn.toString());
            }
        }
        if (!covered_pending_write) {
            constexpr size_t kMaxEarlyAcknowledgements = 10000;
            const std::string lsn_key =
                acknowledgment.applied_lsn.toString();
            if (early_acknowledgements_.size() >= kMaxEarlyAcknowledgements &&
                !early_acknowledgements_.contains(lsn_key)) {
                const auto now = std::chrono::steady_clock::now();
                for (auto early = early_acknowledgements_.begin();
                     early != early_acknowledgements_.end();) {
                    early = now - early->second.received_at >
                                    std::chrono::seconds(60)
                                ? early_acknowledgements_.erase(early)
                                : std::next(early);
                }
            }
            if (early_acknowledgements_.size() < kMaxEarlyAcknowledgements ||
                early_acknowledgements_.contains(lsn_key)) {
                early_acknowledgements_[lsn_key].replica_ids.insert(
                    acknowledgment.replica_id);
            } else {
                THEMIS_WARN(
                    "Ignoring early replication acknowledgement for LSN {}: "
                    "bounded registration cache is full",
                    lsn_key);
            }
        }
    }

    if (notify) {
        pending_cv_.notify_all();
    }
}

bool ReplicationCoordinator::preflightLogicalBatch(
    size_t entry_count,
    size_t serialized_bytes,
    std::string& error) const {
    if (!shipper_) {
        error = "canonical logical batch has no WAL shipper";
        return false;
    }
    return shipper_->preflightLogicalBatch(
        entry_count, serialized_bytes, error);
}

bool ReplicationCoordinator::preflightWriteConcern(
    WriteConcern concern,
    std::string& error) const {
    error.clear();
    if (concern == WriteConcern::INVALID) {
        error = "unsupported or malformed write concern";
        return false;
    }
    if (concern == WriteConcern::ONE) {
        return true;
    }
    if (!enabled_.load(std::memory_order_acquire)) {
        error = "Replication unavailable: coordinator is disabled";
        return false;
    }
    if (!shipper_) {
        error = "Replication unavailable: WAL shipper is unavailable";
        return false;
    }
    if (shipper_->getPrimaryId().empty() ||
        shipper_->getSourceEpoch() == 0) {
        error = "Replication source identity is unavailable";
        return false;
    }

    const auto replicas = shipper_->getReplicaInfo();
    size_t eligible_replicas = 0;
    for (const auto& replica : replicas) {
        if (!replica.replica_id.empty() &&
            replica.is_healthy &&
            !replica.shipping_blocked) {
            ++eligible_replicas;
        }
    }

    const size_t total_participants = replicas.size() + 1;
    const size_t required = std::max<size_t>(
        calculateRequiredReplicas(concern, total_participants), 2);
    const size_t eligible_participants = eligible_replicas + 1;
    if (eligible_participants < required) {
        error = "Write concern " + toString(concern) + " requires " +
                std::to_string(required) + " eligible participants but only " +
                std::to_string(eligible_participants) + " are available";
        return false;
    }
    return true;
}

size_t ReplicationCoordinator::getReplicaCount() const {
    if (!shipper_) {
      return 0;
    }
    return shipper_->getReplicaInfo().size();
}

/**
 * @brief Set Enabled.
 * @param[in] enabled Input parameter.
 * @details Calls: store(), notify_all().
 */
void ReplicationCoordinator::setEnabled(bool enabled) {
    enabled_.store(enabled, std::memory_order_release);
    if (!enabled) {
        // Wake up any waiting threads
        pending_cv_.notify_all();
    }
}

bool ReplicationCoordinator::isEnabled() const {
    return enabled_.load(std::memory_order_acquire);
}

std::vector<ReplicaInfo> ReplicationCoordinator::getReplicaInfo() const {
    if (shipper_) {
        return shipper_->getReplicaInfo();
    }
    return {};
}

WALShipperStats ReplicationCoordinator::getShipperStats() const {
    if (shipper_) {
        return shipper_->getStatistics();
    }
    return {};
}

bool ReplicationCoordinator::hasMetConcern(const PendingWrite& write, size_t total_replicas) const {
    size_t required = calculateRequiredReplicas(write.concern.level, total_replicas);
    required = std::max<size_t>(required, 2);
    const size_t current_acks = 1 + write.acknowledged_replicas.size();
    return current_acks >= required;
}

/**
 * @brief Cleanup Pending Writes.
 * @details Calls: std::chrono::steady_clock::now(), lock(), count(), load(), push_back(), find(), end(), reset().
 */
void ReplicationCoordinator::cleanupPendingWrites() {
    auto now = std::chrono::steady_clock::now();
    std::vector<std::string> to_remove;
    std::lock_guard<std::mutex> lock(pending_mutex_);
    for (const auto& [lsn, pending] : pending_writes_) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - pending.start_time
        );
        if (elapsed.count() > 60000 ||
            pending.completed) {
            to_remove.push_back(lsn);
        }
    }
    for (const auto& lsn : to_remove) {
        // Explicitly clean up connection before erasing
        auto it = pending_writes_.find(lsn);
        if (it != pending_writes_.end()) {
            try {
                if (it->second.db_connection) {
                    it->second.db_connection.reset();
                }
            } catch (...) {
                THEMIS_WARN("Exception during connection cleanup in cleanupPendingWrites for LSN {}", lsn);
            }
        }
        pending_writes_.erase(lsn);
    }
    for (auto it = early_acknowledgements_.begin();
         it != early_acknowledgements_.end();) {
        it = now - it->second.received_at > std::chrono::seconds(60)
            ? early_acknowledgements_.erase(it)
            : std::next(it);
    }
}

} // namespace sharding
} // namespace themis
