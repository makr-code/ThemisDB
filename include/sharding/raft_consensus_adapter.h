/**
 * @file raft_consensus_adapter.h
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

#include "sharding/consensus_module.h"
#include "sharding/raft_consensus.h"
#include "sharding/raft_configuration.h"
#include <memory>
#include <mutex>

namespace themisdb {
namespace sharding {

/**
 * @brief Adapter for existing RaftConsensus implementation
 * 
 * Adapts the existing Raft implementation to the ConsensusModule interface,
 * allowing it to be used interchangeably with other consensus algorithms.
 */
class RaftConsensusAdapter : public ConsensusModule {
public:
    /**
     * @brief Construct Raft adapter from generic consensus configuration.
     * @param config Consensus configuration values mapped to Raft settings.
     */
    explicit RaftConsensusAdapter(const ConsensusConfig& config);

    /** @brief Stop running Raft instance during destruction. */
    ~RaftConsensusAdapter() override;
    
    // ConsensusModule interface
    ConsensusType getType() const override { return ConsensusType::RAFT; }

    /**
     * @brief Initialize Raft from the supplied initial voter configuration.
     * @param node_id Non-empty local member ID.
     * @param cluster_nodes Non-empty, unique member IDs including node_id; none may be blank.
     * @return True when the configuration is valid and Raft construction succeeds; false otherwise.
     * @note This validates bootstrap configuration only. It does not authenticate peers,
     *       admit members, or replicate later membership changes.
     */
    bool initialize(
        const std::string& node_id,
        const std::vector<std::string>& cluster_nodes
    ) override;
    
    bool start() override;
    void stop() override;
    
    bool isLeader() const override;
    std::string getLeaderId() const override;
    ConsensusState getState() const override;
    
    /**
     * @brief Propose an operation and return its assigned index when commit is reported.
     * @param operation Operation name encoded in the command. CONFIG_JOINT and
     *        CONFIG_NEW are reserved for unavailable membership changes and rejected.
     * @param data Operation payload encoded in the command.
     * @return Actual appended index on reported quorum commit, or std::nullopt on failure.
     *         Rejected reserved operations are not appended. Other failures do not prove
     *         the operation can never commit after a leadership change.
     * @note This call may block in the Raft replication callback. It does not itself establish
     *       durable network replication or end-to-end transaction guarantees.
     */
    [[nodiscard]] std::optional<uint64_t> propose(
        const std::string& operation,
        const nlohmann::json& data
    ) override;
    
    bool waitForCommit(
        uint64_t log_index,
        std::chrono::milliseconds timeout
    ) override;
    
    std::vector<ConsensusLogEntry> readLog(
        uint64_t start_index,
        std::optional<uint64_t> end_index = std::nullopt
    ) override;
    
    uint64_t getCommitIndex() const override;
    uint64_t getLastLogIndex() const override;
    
    /**
     * @brief Reject adding a voter until durable replicated reconfiguration exists.
     * @param node_id Requested new node ID.
     * @param endpoint Requested node endpoint.
     * @return Always false; logs the unavailable operation without changing state.
     * @note This intentional fail-closed restriction applies even to leaders.
     */
    bool addNode(
        const std::string& node_id,
        const std::string& endpoint
    ) override;
    
    /**
     * @brief Reject removing a voter until durable replicated reconfiguration exists.
     * @param node_id Requested node ID to remove.
     * @return Always false; logs the unavailable operation without changing state.
     * @note This intentional fail-closed restriction applies even to leaders.
     */
    bool removeNode(const std::string& node_id) override;
    
    bool transferLeadership(const std::string& target_node_id) override;
    
    bool takeSnapshot(const nlohmann::json& snapshot_data) override;
    bool restoreSnapshot(const nlohmann::json& snapshot_data) override;
    
    ConsensusStats getStats() const override;
    nlohmann::json getStatus() const override;
    
    void onCommit(
        std::function<void(const ConsensusLogEntry&)> callback
    ) override;
    
    void onStateChange(
        std::function<void(ConsensusState, ConsensusState)> callback
    ) override;
    
    void onLeaderChange(
        std::function<void(const std::string&, const std::string&)> callback
    ) override;
    
private:
    // -------------------------------------------------------------------------
    // Lock hierarchy for RaftConsensusAdapter (always acquire in this order):
    //   state_mutex_ (1) < callbacks_mutex_ (2) < cluster_mutex_ (3) < snapshot_mutex_ (4)
    // Never acquire a lower-numbered mutex while holding a higher-numbered one.
    // -------------------------------------------------------------------------

    /**
     * @brief Convert RaftState to ConsensusState
        * @param state Current Raft state object.
        * @return Equivalent generic consensus state.
     */
    static ConsensusState convertState(const RaftState& state);
    
    /**
     * @brief Convert LogEntry to ConsensusLogEntry
        * @param entry Raft log entry with serialized command payload.
        * @return Generic consensus log entry representation.
     */
    static ConsensusLogEntry convertLogEntry(const LogEntry& entry);

        ConsensusConfig config_;                     ///< Adapter runtime configuration.
        std::unique_ptr<RaftConsensus> raft_;        ///< Owned Raft engine implementation.
        std::string node_id_;                        ///< Local node identifier.
    
    // Cluster nodes with synchronization
    mutable std::mutex cluster_mutex_;
    std::vector<std::string> cluster_nodes_;     ///< Current authoritative cluster member list.
    
    // Callbacks
    mutable std::mutex callbacks_mutex_;
    std::function<void(const ConsensusLogEntry&)> on_commit_callback_; ///< Commit callback hook.
    std::function<void(ConsensusState, ConsensusState)> on_state_change_callback_; ///< State-change callback hook.
    std::function<void(const std::string&, const std::string&)> on_leader_change_callback_; ///< Leader-change callback hook.
    
    // State tracking
    mutable std::mutex state_mutex_;
    mutable ConsensusState current_state_;       ///< Cached adapter state when Raft is unavailable.
    std::string current_leader_;                 ///< Cached leader identifier.

    // Snapshot storage (in-adapter, index-tracked)
    mutable std::mutex snapshot_mutex_;
    nlohmann::json snapshot_data_;               ///< Last captured/restored snapshot payload.
    uint64_t snapshot_index_{0};                 ///< Snapshot index metadata.
    uint64_t snapshot_term_{0};                  ///< Snapshot term metadata.

    // Joint-consensus membership tracker (Raft v2)
    std::unique_ptr<themis::sharding::RaftConfiguration> membership_; ///< Membership transition tracker.
};

} // namespace sharding
} // namespace themisdb
