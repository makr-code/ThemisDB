/**
 * @file raft_shard_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include "sharding/raft_consensus.h"
#include "sharding/raft_db_state_machine.h"
#include "sharding/shard_rpc_client.h"
#include "sharding/shard_topology.h"
#include "sharding/consistent_hash.h"
#include "sharding/static_federation_config.h"
#include <cstddef>
#include <memory>
#include <map>
#include <string>
#include <mutex>
#include <optional>
#include <functional>
#include <vector>

namespace themis::sharding {
class RaftTwoPhaseCommitDecisionStore;
}

namespace themisdb {
namespace sharding {

/**
 * @brief Raft instance information per shard
 */
struct ShardRaftInfo {
    std::string shard_id;                                ///< Shard identifier.
    RaftNodeState role;                                  ///< Current Raft role.
    uint64_t term;                                       ///< Current Raft term.
    uint64_t commit_index;                               ///< Last committed log index.
    /// Durable database applied index; unavailable until a DB state machine supplies it.
    /// An empty value is not index zero and must not be used as a snapshot boundary.
    std::optional<uint64_t> last_applied;
    std::string leader_id;                               ///< Current leader ID, empty when unknown.
    bool has_quorum;                                     ///< True when shard currently has quorum.
    bool is_healthy;                                     ///< Aggregated shard health flag.
    std::chrono::steady_clock::time_point last_heartbeat; ///< Last observed heartbeat timestamp.
    std::vector<std::string> replica_ids;               ///< Remote member node IDs in this shard's Raft group.
};

/**
 * @brief Manages Raft consensus instances per shard
 * 
 * This class creates and manages one RaftConsensus instance for each shard,
 * enabling per-shard leader election, write enforcement, and failover.
 * 
 * Key responsibilities:
 * - Create/destroy Raft instances as shards are added/removed
 * - Track leader status per shard
 * - Route writes to shard leaders
 * - Handle leader elections and failover
 * - Provide Raft health/metrics per shard
 */
class RaftShardManager {
public:
    /**
     * @brief Configuration for Raft per shard
     */
    struct Config {
        RaftConsensus::Config raft_config;                       ///< Base settings; nested RaftConfig::node_id identifies this process's replica.
        size_t replication_factor{3};                            ///< Required replica count per shard.
        bool enable_auto_start{true};                            ///< Start Raft immediately after initialization.
        std::chrono::milliseconds leader_check_interval{1000};   ///< Polling interval for leader checks/monitoring.
        /**
         * @brief Resolve a verified mTLS client configuration for one remote member.
         * @param peer_node_id Configured member whose endpoint and client identity are needed.
         * @return Complete client configuration, or `std::nullopt` to fail initialization.
         *         Resolver exceptions and invalid configurations also make
         *         `initializeShard()` return false.
         * @note Each result must identify this local node and the requested remote
         *       node explicitly. An absent resolver leaves multi-node RPC callbacks
         *       unset, so elections and proposals remain fail-closed.
         */
        std::function<std::optional<themis::sharding::ShardRPCClient::Config>(
            const std::string& peer_node_id)> raft_peer_config_resolver;

        /**
         * @brief Optional pinned federation bootstrap contract for managed groups.
         * @note When set, every initialized group must exist in the contract and
         *       its initial voter IDs must match exactly. Multi-voter groups also
         *       require the verified mTLS peer resolver. This is local
         *       configuration consistency only; it does not prove that every
         *       partition uses this contract or authenticate its source.
         */
        std::shared_ptr<const themis::sharding::StaticFederationConfig>
            static_federation_config;

        /**
         * @brief Resolve the local durable snapshot source for startup and follower catch-up.
         * @param shard_id Logical Raft group whose local snapshot should be sent.
         * @return Shared snapshot manager, or null when the group has no available snapshot.
         * @note Called during shard startup for a nonzero installed snapshot
         *       anchor and concurrently by Raft heartbeat workers. The resolver
         *       must be thread-safe. Missing startup snapshots fail shard
         *       initialization; without it, lagging followers behind compaction
         *       remain unable to catch up and the transport fails closed.
         */
        std::function<std::shared_ptr<RaftSnapshotManager>(
            const std::string& shard_id)> raft_snapshot_manager_resolver;

        /// Deadline used when streaming a snapshot to a lagging peer; must be 1–300000 ms.
        uint32_t raft_snapshot_timeout_ms{300000};

        /**
         * @brief Resolve an initialized or snapshot-restored DB state machine for a shard.
         * @param shard_id Logical Raft group whose local database is being applied.
         * @return Shared state machine, or null to reject shard initialization.
         * @note When configured, initialization validates the persisted watermark
         *       and replays the committed prefix before Raft starts. The same
         *       state machine applies leader commits and follower AppendEntries.
         *       The manager rejects a state machine whose configured shard/group
         *       ID differs from `initializeShard()`'s ID before watermark
         *       validation or replay. This check does not establish DB ownership.
         *       Prefix replay requires a healthy durable Raft journal even for
         *       a single-voter group; volatile journals reject initialization.
         *       The caller must initialize genesis only for an empty database or
         *       restore a coordinated application snapshot before returning it.
         *       Configured delegated consumers are installed before one
         *       coordinated replay. At a nonzero installed snapshot anchor,
         *       initialization requires the exact persisted snapshot, restores
         *       every named consumer extension, and requires the DB watermark
         *       to match the anchor before replay resumes at K+1. Restore hooks
         *       must validate payload boundaries and be idempotent. Runtime
         *       remote snapshot installation remains caller-configured and does
         *       not gain atomic application/consumer restore from this startup
         *       contract.
         */
        std::function<std::shared_ptr<RaftDbStateMachine>(
            const std::string& shard_id)> raft_db_state_machine_resolver;

        /**
         * @brief Reserved command prefixes that must have exactly one consumer.
         * @note Prefix declarations are independent of callbacks so startup
         *       fails closed when a required consumer is absent. Prefixes may
         *       neither duplicate nor overlap.
         */
        std::vector<std::string> delegated_command_prefixes;

        /**
         * @brief Named consumers installed before startup replay.
         * @note Each consumer owns one or more exact prefixes from
         *       `delegated_command_prefixes`, a unique snapshot extension, and
         *       exact-boundary capture/restore hooks. Restore callbacks must be
         *       idempotent because failed initialization may retry the same
         *       persisted snapshot.
         */
        std::vector<RaftConsensus::CommittedEntriesConsumer>
            committed_entry_consumers;
    };

    /**
     * @brief Construct manager for per-shard Raft instances.
     * @param config Base per-shard configuration.
     */
    explicit RaftShardManager(const Config& config);

    /** @brief Stop and destroy all managed Raft shard instances. */
    ~RaftShardManager();
    
    // Prevent copying
    RaftShardManager(const RaftShardManager&) = delete;
    RaftShardManager& operator=(const RaftShardManager&) = delete;
    
    /**
     * @brief Initialize Raft for a shard
     * Creates a new Raft consensus instance for the shard
     * @param shard_id Logical Raft group/shard identifier used as the manager key.
     * @param replica_ids Unique member node IDs, including the local ID configured in
     *        node ID in the manager's nested Raft configuration.
     * @return True only after snapshot/consumer/DB validation and committed replay
     *         succeed; false leaves the shard unregistered and not started.
     * @note Empty IDs, duplicate members, or a membership that omits the configured
     *       local node are rejected; the group ID is not treated as a node ID.
     * @note With a DB state-machine resolver, reusing the exact same
     *       RocksDBWrapper object for another active group in this manager is
     *       rejected before Raft construction, watermark validation, or replay.
     *       This process-local identity check does not prove distinct paths,
     *       volumes, or durable shard-to-database ownership.
     */
    bool initializeShard(const std::string& shard_id,
                        const std::vector<std::string>& replica_ids);
    
    /**
     * @brief Remove Raft instance for a shard
     * @param shard_id Shard identifier
     */
    void removeShard(const std::string& shard_id);
    
    /**
     * @brief Start Raft consensus for a shard
     * @param shard_id Shard identifier
     * @return true if successful
     */
    bool startShard(const std::string& shard_id);
    
    /**
     * @brief Stop Raft consensus for a shard
     * @param shard_id Shard identifier
     */
    void stopShard(const std::string& shard_id);
    
    /**
     * @brief Check if a shard is the leader
     * @param shard_id Shard identifier
     * @return true if this node is leader for the shard
     */
    bool isShardLeader(const std::string& shard_id) const;
    
    /**
     * @brief Get the leader shard ID for a given shard
     * @param shard_id Shard identifier
     * @return Leader shard ID, or empty if unknown
     */
    std::string getShardLeader(const std::string& shard_id) const;
    
    /**
     * @brief Propose a write to a shard (must be leader)
     * @param shard_id Shard identifier
     * @param command Command to replicate via Raft log
     * @return Future that resolves when committed or fails
     */
    std::future<bool> proposeWrite(const std::string& shard_id,
                                   const std::string& command);
    
    /**
     * @brief Get Raft info for a shard
     * @param shard_id Shard identifier
     * @return Raft info if shard exists
     */
    std::optional<ShardRaftInfo> getShardRaftInfo(const std::string& shard_id) const;
    
    /**
     * @brief Get Raft info for all shards
     * @return Map of shard_id to Raft info
     */
    std::map<std::string, ShardRaftInfo> getAllShardRaftInfo() const;
    
    /**
     * @brief Check if shard has quorum
     * @param shard_id Shard identifier
     * @return true if shard has quorum
     */
    bool hasQuorum(const std::string& shard_id) const;
    
    /**
     * @brief Obtain shared access to a shard's local Raft consensus instance.
     * @param shard_id Logical Raft group identifier.
     * @return Shared local consensus instance, or nullptr if the group is absent.
     * @note Typed adapters such as `RaftTwoPhaseCommitDecisionStore` use this
     *       handle to attach group-specific state. It does not route requests to
     *       a remote leader; each operation must still validate local authority.
     * @note Shared ownership keeps the object alive, but does not keep a removed
     *       group registered or running.
     */
    [[nodiscard]] std::shared_ptr<RaftConsensus> getRaftInstance(
        const std::string& shard_id) const;

    /**
     * @brief Read owner state after a quorum-committed barrier in one Raft group.
     * @param shard_id Registered group whose owner projection is queried.
     * @param key Mandatory tenant, domain and lowercase base-model SHA-256.
     * @return READY with the owner projection and QUORUM_COMMITTED consistency
     *         only after the group commits a barrier and the DB watermark reaches
     *         that index. Missing groups/appliers, unavailable leadership/quorum,
     *         rejected keys, stale registrations and storage failures return an
     *         explicit failure.
     * @note This proves freshness only within @p shard_id. It does not establish
     *       that the group is the cluster's unique owner authority, authorize a
     *       caller, or fence training/publication. Callers must still use one
     *       configured authority group and validate the epoch at each use site.
     */
    [[nodiscard]] RaftDbStateMachine::OwnerReadResult readOwnerStateWithQuorum(
        const std::string& shard_id,
        const RaftDbStateMachine::OwnerKey& key);

    /**
     * @brief Create the shared 2PC decision adapter for a managed shard.
     * @param shard_id Logical Raft group ID; also used as the decision-store group ID.
     * @param snapshot_manager Snapshot storage used to restore any installed decision state.
     * @return A decision store retaining the shard's Raft instance.
     * @throws std::invalid_argument if the shard has no managed Raft instance.
     * @throws std::runtime_error if its installed snapshot cannot be restored.
     * @note Callers should share the returned store among coordinators using this
     *       group so each observes the same restored in-memory decision state.
     *       The manager weakly tracks this instance for later snapshot refresh;
     *       it does not extend the store's lifetime.
     */
    [[nodiscard]] std::shared_ptr<
        themis::sharding::RaftTwoPhaseCommitDecisionStore>
    createTwoPhaseCommitDecisionStore(
        const std::string& shard_id,
        const RaftSnapshotManager& snapshot_manager) const;

    /**
     * @brief Refresh every live 2PC decision store after snapshot journal installation.
     * @param shard_id Logical Raft group whose snapshot was installed.
     * @param snapshot Verified snapshot whose boundary must equal the durable Raft anchor.
     * @return Number of live decision-store instances refreshed; zero when none exist.
     * @throws std::invalid_argument if the group is not managed.
     * @throws std::runtime_error if the installed boundary differs or a live store
     *         cannot restore the snapshot's decision extension.
     * @note Call only after application restoration and
     *       `RaftState::installSnapshotFromLeader()` succeed. The method serializes
     *       with store creation so no active adapter misses the refresh.
     */
    [[nodiscard]] std::size_t restoreActiveTwoPhaseCommitDecisionStores(
        const std::string& shard_id,
        const RaftSnapshot& snapshot) const;
    
    /**
     * @brief Get configuration
        * @return Immutable manager configuration snapshot.
     */
    const Config& getConfig() const { return config_; }
    
private:
    Config config_;  ///< Immutable manager configuration.
    
    // Map of shard_id to Raft consensus instance
    std::map<std::string, std::shared_ptr<RaftConsensus>> raft_instances_; ///< Managed Raft instances per shard.
    std::map<std::string, std::shared_ptr<RaftDbStateMachine>>
        db_state_machines_; ///< Optional local DB appliers retained per shard.
    mutable std::map<std::string, std::vector<std::weak_ptr<
        themis::sharding::RaftTwoPhaseCommitDecisionStore>>> active_decision_stores_;
    mutable std::mutex mutex_;                                              ///< Protects instance map and lifecycle operations.
    
    /**
     * @brief Create Raft configuration for a shard
        * @param shard_id Logical Raft group identifier.
        * @param replica_ids Unique member node IDs including the configured local node.
        * @return Fully populated RaftConsensus configuration for shard.
     */
    RaftConsensus::Config createRaftConfig(const std::string& shard_id,
                                          const std::vector<std::string>& replica_ids);
    void populateAppliedWatermark(const std::string& shard_id,
                                  ShardRaftInfo& info) const;
};

}  // namespace sharding
}  // namespace themisdb

// Helper function to convert RaftNodeState to string
namespace themisdb {
namespace sharding {

/**
 * @brief Convert Raft node state enum to readable string.
 * @param state Raft node state enum value.
 * @return "LEADER", "FOLLOWER", "CANDIDATE", or "UNKNOWN".
 */
inline std::string raftNodeStateToString(RaftNodeState state) {
    switch (state) {
        case RaftNodeState::LEADER: return "LEADER";
        case RaftNodeState::FOLLOWER: return "FOLLOWER";
        case RaftNodeState::CANDIDATE: return "CANDIDATE";
        default: return "UNKNOWN";
    }
}

}  // namespace sharding
}  // namespace themisdb
