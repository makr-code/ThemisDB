/**
 * @file consumer_group.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC Consumer Group Manager
 *
 * Implements consumer group semantics for the CDC changefeed:
 * - Durable per-group committed-offset tracking in RocksDB
 * - Key-hash partition assignment so consumers in a group each handle a
 *   disjoint subset of change events
 * - Resume-from-offset: consumers reconnect and continue from the last
 *   acknowledged sequence without scanning the full log
 *
 * RocksDB key layout:
 *   cdc_group:{group_id}:config   -> JSON-serialised ConsumerGroupConfig
 *   cdc_group:{group_id}:offset:{generation}:{partition}
 *                                 -> uint64 committed sequence (decimal string)
 *   cdc_group:{group_id}:owner:{generation}:{partition}
 *                                 -> JSON ownership lease and fencing epoch
 *   cdc_group:{group_id}:inflight:{generation}:{partition}:{sequence}
 *                                 -> durable in-flight delivery metadata
 *   cdc_group:{group_id}:offset   -> legacy group-wide sequence
 *
 * A legacy offset is migrated to every partition of the active generation in
 * one synchronous transaction. Its key is synchronously deleted only after
 * that transaction commits successfully.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include "cdc/cdc_error.h"
#include "utils/ntp_clock_provider.h"

#include <cstdint>
#include <string>
#include <vector>
#include <mutex>
#include <functional>
#include <chrono>
#include <unordered_map>
#include <nlohmann/json.hpp>

// Forward declarations
namespace rocksdb {
    class TransactionDB;
    class ColumnFamilyHandle;
}

namespace themis {
namespace cdc {

// ============================================================
// Data structures
// ============================================================

struct ConsumerGroupConfig {
    std::string group_id;       ///< Unique group identifier
    uint32_t consumer_count{1}; ///< Number of partitions (consumers) in this group
    uint64_t assignment_generation{1}; ///< Durable rebalance generation

    nlohmann::json toJson() const {
        return {
            {"group_id", group_id},
            {"consumer_count", consumer_count},
            {"assignment_generation", assignment_generation}
        };
    }

    /**
     * @brief From Json.
     * @param[in] j Input parameter.
     * @return Return value.
     * @details Calls: value().
     */
    static ConsumerGroupConfig fromJson(const nlohmann::json& j) {
        ConsumerGroupConfig cfg;
        cfg.group_id       = j.value("group_id", "");
        cfg.consumer_count = j.value("consumer_count", uint32_t{1});
        cfg.assignment_generation =
            j.value("assignment_generation", uint64_t{1});
        return cfg;
    }
};

struct ConsumerGroupInfo {
    ConsumerGroupConfig config;
    uint64_t committed_sequence{0}; ///< Last acked sequence for the group

    nlohmann::json toJson() const {
        return {
            {"config",             config.toJson()},
            {"committed_sequence", committed_sequence}
        };
    }
};

struct InFlightStats {
    std::string group_id;
    std::string consumer_id;
    size_t   inflight_count{0};            ///< Total in-flight events
    size_t   overdue_count{0};             ///< In-flight events past ack timeout
    uint64_t oldest_inflight_sequence{0};  ///< Lowest in-flight sequence (0 if none)
};

// ============================================================
// ConsumerGroupManager
// ============================================================

class ConsumerGroupManager {
public:
    using WallClockProvider =
        std::function<std::chrono::system_clock::time_point()>;

    /**
     * @brief Construct a consumer-group coordinator with durable leases.
     * @param db Open RocksDB TransactionDB used for group state.
     * @param cf Optional column family; nullptr selects the default family.
     * @param ownership_lease_duration Duration for which an inactive owner
     *        fences a different consumer instance.
     * @throws CDCException if @p db is null or the lease duration is not
     *         positive.
     * @note Every manager has a unique lease identity. A restarted or
     *       overlapping same-consumer manager fences its predecessor; a
     *       different consumer cannot take an unexpired lease. Expiry uses
     *       persisted wall-clock time and therefore requires bounded host
     *       clock skew across lease participants.
     */
    explicit ConsumerGroupManager(rocksdb::TransactionDB* db,
                                  rocksdb::ColumnFamilyHandle* cf = nullptr,
                                  std::chrono::milliseconds ownership_lease_duration =
                                      std::chrono::seconds(30));

    /**
     * @brief Construct a consumer-group coordinator with an injected wall
     *        clock for deterministic clock-skew qualification.
     * @param db Open RocksDB TransactionDB used for group state.
     * @param cf Optional column family; nullptr selects the default family.
     * @param ownership_lease_duration Positive durable lease duration.
     * @param wall_clock Thread-safe callable copied by the manager and invoked
     *        for lease and delivery timestamps. The callable must own all
     *        captured state and must not re-enter this manager.
     * @throws CDCException if @p db is null, the duration is not positive, or
     *         @p wall_clock is empty.
     * @note Production callers should use the standard overload. This overload
     *       does not make wall-clock skew safe beyond the configured lease
     *       duration; cross-host skew must remain bounded.
     */
    ConsumerGroupManager(
        rocksdb::TransactionDB* db,
        rocksdb::ColumnFamilyHandle* cf,
        std::chrono::milliseconds ownership_lease_duration,
        WallClockProvider wall_clock);

    /**
     * @brief Construct from the host-owned synchronized clock provider.
     * @param db Open RocksDB TransactionDB.
     * @param cf Optional column family.
     * @param ownership_lease_duration Positive durable lease duration.
     * @param wall_clock Non-null provider; lease calls fail closed while its
     *        synchronization state is stale or invalid.
     * @throws CDCException for invalid database, duration, or provider.
     * @note CDC consumes the provider contract only and does not own network
     *       time-server configuration or synchronization lifecycle.
     */
    ConsumerGroupManager(
        rocksdb::TransactionDB* db,
        rocksdb::ColumnFamilyHandle* cf,
        std::chrono::milliseconds ownership_lease_duration,
        std::shared_ptr<utils::IWallClockProvider> wall_clock);

    ~ConsumerGroupManager() = default;

    // Non-copyable, non-movable (owns mutex state)
    ConsumerGroupManager(const ConsumerGroupManager&) = delete;
    ConsumerGroupManager& operator=(const ConsumerGroupManager&) = delete;
    ConsumerGroupManager(ConsumerGroupManager&&) = delete;
    ConsumerGroupManager& operator=(ConsumerGroupManager&&) = delete;

    // --------------------------------------------------------
    // Group lifecycle
    // --------------------------------------------------------

    /**
     * @brief Create a group or update its partition count.
     * @param config Group identity and consumer/partition count.
     * @throws CDCException if validation or synchronous persistence fails.
     * @note Changing the partition count starts a new durable assignment
     *       generation with independent offset and owner keys. Reapplying the
     *       same partition count preserves existing owner fencing tokens.
     */
    void createGroup(const ConsumerGroupConfig& config);

    /**
     * @brief Delete Group.
     * @param[in] group_id Identifier of the group.
     */
    void deleteGroup(const std::string& group_id);

    /**
     * @brief Group Exists.
     * @param[in] group_id Identifier of the group.
     * @return True when the operation succeeds.
     */
    bool groupExists(const std::string& group_id) const;

    /**
     * @brief Get Group Config.
     * @param[in] group_id Identifier of the group.
     * @return Return value.
     */
    ConsumerGroupConfig getGroupConfig(const std::string& group_id) const;

    /**
     * @brief Get Group Info.
     * @param[in] group_id Identifier of the group.
     * @return Return value.
     */
    ConsumerGroupInfo getGroupInfo(const std::string& group_id) const;

    /**
     * @brief List Groups.
     * @return Return value.
     */
    std::vector<std::string> listGroups() const;

    // --------------------------------------------------------
    // Offset tracking
    // --------------------------------------------------------

    /// @brief Return the minimum committed sequence across all partitions.
    /// @param group_id Non-empty consumer-group identifier.
    /// @return The safe group-wide progress watermark.
    /// @throws CDCException if the group is missing, legacy migration cannot
    ///         complete, or any persisted offset is corrupt.
    /// @note Reads first complete the legacy-offset migration, if present.
    uint64_t getCommittedOffset(const std::string& group_id) const;

    /**
     * @brief Read durable progress for the consumer's owned partition.
     * @param group_id Non-empty consumer-group identifier.
     * @param consumer_id Persisted partition owner.
     * @return The partition sequence, zero when no ACK exists yet.
     * @throws CDCException when the group is missing, ownership is invalid, or
     *         persisted progress cannot be read and parsed.
     */
    uint64_t getCommittedOffset(const std::string& group_id,
                                const std::string& consumer_id) const;

    /**
     * @brief Durably claim a partition and record a delivered event as in-flight.
     * @param group_id Existing consumer-group identifier.
     * @param consumer_id Non-empty consumer identity.
     * @param event Event selected for this consumer's partition.
     * @throws CDCException for missing/deleted groups, ownership conflicts,
     *         lock acquisition failures, non-owned events, duplicate/committed
     *         delivery, or failed sync.
     * @note This is the only production entry point that authorizes a later ACK.
     *       The lease, fencing epoch, and exact in-flight event are persisted
     *       together by one synchronous-WAL transaction.
     */
    void recordDelivery(const std::string& group_id,
                        const std::string& consumer_id,
                        const Changefeed::ChangeEvent& event);

    // --------------------------------------------------------
    // Partition assignment
    // --------------------------------------------------------

    /**
     * @brief Get Consumer Partition.
     * @param[in] group_id Identifier of the group.
     * @param[in] consumer_id Identifier of the consumer.
     * @return Return value.
     */
    uint32_t getConsumerPartition(const std::string& group_id,
                                   const std::string& consumer_id) const;

    /**
     * @brief Consumer Handles Key.
     * @param[in] group_id Identifier of the group.
     * @param[in] consumer_id Identifier of the consumer.
     * @param[in] event_key Input parameter.
     * @return True when the operation succeeds.
     */
    bool consumerHandlesKey(const std::string& group_id,
                             const std::string& consumer_id,
                             const std::string& event_key) const;

    /**
     * @brief Get Partition For Key.
     * @param[in] group_id Identifier of the group.
     * @param[in] key Input parameter.
     * @return Return value.
     */
    uint32_t getPartitionForKey(const std::string& group_id,
                                 const std::string& key) const;

    // --------------------------------------------------------
    // Event fetching
    // --------------------------------------------------------

    /**
     * @brief Fetch events for a durably owned partition.
     * @note The current generation's owner key is claimed atomically before
     *       fetching. Conflicts and RocksDB lock failures are reported as
     *       CDCException; no process-local fallback owner is used.
     */
    std::vector<Changefeed::ChangeEvent> fetchEvents(
        const std::string& group_id,
        const std::string& consumer_id,
        const Changefeed& changefeed,
        size_t limit = 100);

    // --------------------------------------------------------
    // At-least-once delivery
    // --------------------------------------------------------

    /**
     * @brief Fetch new or overdue events for strict at-least-once ACK handling.
     * @note This claims or renews the durable lease and recovers in-flight
     *       records from RocksDB, including after manager or database restart.
     */
    std::vector<Changefeed::ChangeEvent> fetchEventsAtLeastOnce(
        const std::string& group_id,
        const std::string& consumer_id,
        const Changefeed& changefeed,
        size_t limit = 100,
        uint32_t ack_timeout_ms = 30000);

    /// @brief Persist and release an exact delivered in-flight prefix.
    /// @param group_id Existing consumer-group identifier.
    /// @param consumer_id Durable owner of the delivered partition.
    /// @param up_to_sequence An exact sequence currently in flight.
    /// @throws CDCException for missing ownership, stale assignment, duplicate,
    ///         backward/out-of-range ACK, or synchronous persistence failure.
    /// @note A single synchronous transaction revalidates the assignment,
    ///       current lease token, exact durable delivery, and offset. A stale
    ///       manager instance is rejected by the fencing epoch.
    void acknowledgeEvents(const std::string& group_id,
                           const std::string& consumer_id,
                           uint64_t up_to_sequence);

    /**
     * @brief Get In Flight Count.
     * @param[in] group_id Identifier of the group.
     * @param[in] consumer_id Identifier of the consumer.
     * @return Return value.
     */
    size_t getInFlightCount(const std::string& group_id,
                            const std::string& consumer_id) const;

    InFlightStats getInFlightStats(const std::string& group_id,
                                   const std::string& consumer_id,
                                   uint32_t ack_timeout_ms = 30000) const;

    /**
     * @brief -------------------------------------------------------- Static helpers (also useful for unit testing) --------------------------------------------------------
     * @param[in] s Input parameter.
     * @return Return value.
     */

    static uint32_t fnv1a32(const std::string& s);

    /**
     * @brief Partition For Key.
     * @param[in] key Input parameter.
     * @param[in] partition_count Input parameter.
     * @return Return value.
     */
    static uint32_t partitionForKey(const std::string& key,
                                     uint32_t partition_count);

    /**
     * @brief Partition For Consumer.
     * @param[in] consumer_id Identifier of the consumer.
     * @param[in] partition_count Input parameter.
     * @return Return value.
     */
    static uint32_t partitionForConsumer(const std::string& consumer_id,
                                          uint32_t partition_count);

private:
    rocksdb::TransactionDB*     db_;
    rocksdb::ColumnFamilyHandle* cf_;
    mutable std::mutex           mutex_;

    static constexpr const char* GROUP_KEY_PREFIX  = "cdc_group:";
    static constexpr const char* CONFIG_SUFFIX     = ":config";
    static constexpr const char* OFFSET_SUFFIX     = ":offset";
    static constexpr const char* OWNER_SUFFIX      = ":owner";
    static constexpr const char* INFLIGHT_SUFFIX   = ":inflight";

    /**
     * @brief Make Config Key.
     * @param[in] group_id Identifier of the group.
     * @return Return value.
     */
    std::string makeConfigKey(const std::string& group_id) const;
    std::string makeLegacyOffsetKey(const std::string& group_id) const;
    std::string makeOffsetKey(const std::string& group_id,
                              uint64_t generation,
                              uint32_t partition) const;
    std::string makeOwnerKey(const std::string& group_id,
                             uint64_t generation,
                             uint32_t partition) const;
    std::string makeInFlightPrefix(const ConsumerGroupConfig& config,
                                   uint32_t partition) const;
    std::string makeInFlightKey(const ConsumerGroupConfig& config,
                                uint32_t partition,
                                uint64_t sequence) const;

    /**
     * @brief Internal helpers (caller must hold mutex_)
     * @param[in] group_id Identifier of the group.
     * @return Return value.
     */
    ConsumerGroupConfig readConfigLocked(const std::string& group_id) const;
    /**
     * @brief Read Offset Locked.
     * @param[in] group_id Identifier of the group.
     * @return Return value.
     */
    uint64_t readOffsetLocked(const ConsumerGroupConfig& config,
                              uint32_t partition) const;
    std::string readOwnerLocked(const ConsumerGroupConfig& config,
                                uint32_t partition) const;
    /**
     * @brief Atomically migrate a legacy group-wide offset.
     * @param config Active group configuration.
     * @throws CDCException if the legacy value is malformed, the synchronous
     *         RocksDB transaction cannot commit, or post-commit deletion fails.
     * @note All current generation/partition keys become visible together.
     *       The legacy key is untouched until that commit succeeds.
     */
    void migrateLegacyOffsetLocked(const ConsumerGroupConfig& config) const;
    /**
     * @brief Write Config Locked.
     * @param[in] config Input parameter.
     */
    void                writeConfigLocked(const ConsumerGroupConfig& config);
    void claimOwnerLocked(const ConsumerGroupConfig& config,
                          uint32_t partition,
                          const std::string& consumer_id);

    // --------------------------------------------------------
    // Durable in-flight state. The collection below is a refreshed per-call
    // cache, never an authority.
    // --------------------------------------------------------

    struct InFlightRecord {
        uint64_t sequence = 0;
        uint64_t assignment_generation{0};
        uint32_t partition{0};
        std::chrono::system_clock::time_point delivered_at;
        uint32_t delivery_count{1};  ///< Times this event has been delivered
    };

    // group_id -> consumer_id -> in-flight records (protected by mutex_)
    mutable std::unordered_map<std::string,
        std::unordered_map<std::string,
            std::vector<InFlightRecord>>> inflight_;

    struct OwnershipLease {
        std::string consumer_id;
        std::string instance_id;
        uint64_t epoch{0};
        std::chrono::system_clock::time_point expires_at;
    };

    const std::string instance_id_;
    const std::chrono::milliseconds ownership_lease_duration_;
    const WallClockProvider wall_clock_;
    std::unordered_map<std::string,
        std::unordered_map<uint32_t, uint64_t>> local_lease_epochs_;

    OwnershipLease readOwnershipLease(const std::string& encoded,
                                      const std::string& group_id) const;
    std::string encodeOwnershipLease(const OwnershipLease& lease) const;
    [[nodiscard]] std::chrono::system_clock::time_point wallClockNow() const;
    void loadInFlightLocked(const ConsumerGroupConfig& config,
                            uint32_t partition,
                            const std::string& consumer_id) const;
};

} // namespace cdc
} // namespace themis
