/**
 * @file raft_consensus.h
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

#include "sharding/raft_state.h"
#include "sharding/raft_log.h"
#include <functional>
#include <future>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace themisdb {
namespace sharding {

/**
 * @brief Heartbeat message for partition detection
 */
struct Heartbeat {
    std::string leader_id;                             ///< Current leader node ID.
    uint64_t term;                                    ///< Leader term associated with heartbeat.
    uint64_t commit_index;                            ///< Leader commit index at send time.
    std::chrono::steady_clock::time_point timestamp;  ///< Local send timestamp.
    std::vector<std::string> reachable_nodes;         ///< Peers currently reachable by the leader.
};

/**
 * @brief Health status of a replica
 */
enum class ReplicaHealth {
    HEALTHY,        ///< Responding normally.
    DEGRADED,       ///< Responding but showing failures or latency.
    UNREACHABLE,    ///< Currently unreachable.
    PARTITIONED     ///< Known to be in a different network partition.
};

/**
 * @brief Replica state tracking
 */
struct ReplicaState {
    std::string node_id;          ///< Replica node identifier.
    std::string endpoint;           ///< Network endpoint ("host:port" or URL); updated by updatePeerAddress()
    ReplicaHealth health;        ///< Current health classification.
    uint64_t next_index;         ///< Next log index to send to replica.
    uint64_t match_index;        ///< Highest log index known replicated on replica.
    std::chrono::steady_clock::time_point last_contact; ///< Last successful contact timestamp.
    uint32_t consecutive_failures; ///< Consecutive failed contact attempts.
};

/**
 * @brief Partition detection result
 */
struct PartitionStatus {
    bool is_partitioned = 0;                                ///< True when partition symptoms are detected.
    std::vector<std::string> reachable_nodes;           ///< Configured remote voters tracked as healthy or degraded.
    std::vector<std::string> unreachable_nodes;         ///< Configured remote voters unreachable or missing from tracking.
    bool has_quorum;                                    ///< True when reachable set still forms quorum.
    std::string partition_id;                           ///< Deterministic identifier for current reachable set.
    std::chrono::steady_clock::time_point detected_at;  ///< Time partition status was computed.
};

/**
 * @brief Enhanced Raft Consensus with Partition Detection
 * 
 * Extends basic Raft implementation with:
 * - Network partition detection
 * - Split-brain prevention
 * - Quorum-enforced operations
 * - Automatic partition healing
 */
class RaftConsensus {
public:
    /**
     * @brief Transport contract for one follower AppendEntries RPC.
     * @note Successful responses must attest the request term and its complete
     *       matched prefix, and may be returned only after durable follower append.
     *       Consensus progress and quorum accounting never use a reported match
     *       index beyond the prefix sent in this request. Transport failures
     *       should throw rather than return a follower's log rejection.
     */
    using ReplicationCallback = std::function<AppendEntriesResponse(
        const std::string& node_id, const AppendEntriesRequest& request)>;
    using SnapshotInstallCallback = std::function<AppendEntriesResponse(
        const std::string& node_id,
        uint64_t leader_term,
        uint64_t snapshot_index,
        uint64_t snapshot_term)>;
    using VoteRequestCallback = std::function<VoteResponse(
        const std::string& voter_id, const VoteRequest& request)>;
    using HeartbeatCallback = std::function<bool(const std::string& node_id,
                                                 const Heartbeat& heartbeat)>;
    using CommittedEntriesCallback = RaftState::CommittedEntriesCallback;
    using OperationGuard = RaftState::OperationGuard;
    using SnapshotCaptureCallback =
        std::function<std::vector<uint8_t>(uint64_t snapshot_index,
                                           uint64_t snapshot_term)>;
    using SnapshotRestoreCallback =
        std::function<void(const RaftSnapshot& snapshot,
                           const std::vector<uint8_t>& extension_data)>;

    /**
     * @brief Stable declaration, apply callback, and snapshot hooks for a consumer.
     * @note Restore callbacks must validate their payload against the exact
     *       snapshot boundary and be idempotent: startup may retry the same
     *       verified snapshot after an earlier consumer restore failed.
     */
    struct CommittedEntriesConsumer {
        std::string name;
        std::vector<std::string> command_prefixes;
        CommittedEntriesCallback callback;
        std::string snapshot_extension_name;
        SnapshotCaptureCallback capture_snapshot;
        SnapshotRestoreCallback restore_snapshot;
    };
    
    /**
     * @brief Consensus configuration
     */
    struct Config {
        RaftConfig raft_config;                                        ///< Core Raft timing and membership config.
        std::chrono::milliseconds heartbeat_timeout{500};              ///< Timeout used to judge heartbeat staleness.
        std::chrono::milliseconds partition_detection_interval{1000};  ///< Poll interval for partition detection.
        uint32_t max_consecutive_failures{3};                          ///< Failure threshold before replica becomes unreachable.
        bool enable_partition_detection{true};                         ///< Enables background partition detector thread.
        bool enable_split_brain_prevention{true};                      ///< Enables partition-aware safety measures.
        bool read_only_on_partition{true};                             ///< Enter read-only mode in minority partition.
        /**
         * @brief Reserved command prefixes that require a registered consumer.
         * @note Each prefix must be assigned to exactly one registered consumer
         *       before startup replay. Entries with these prefixes are never
         *       silently treated as ordinary DB no-ops.
         */
        std::vector<std::string> delegated_command_prefixes;
    };

    /**
     * @brief Construct enhanced Raft consensus engine.
     * @param config Consensus configuration and timing thresholds. The initial
     *        Raft membership must contain unique, non-empty IDs including the
     *        non-empty local node ID.
     * @throws std::invalid_argument for invalid initial membership, before opening
     *         the Raft journal.
     * @throws std::runtime_error if the configured journal cannot be opened or replayed.
     * @note Initial membership is caller-supplied and is not authenticated or
     *       verified against durable committed membership.
     */
    explicit RaftConsensus(const Config& config);

    /**
     * @brief Stop background threads and release owned resources.
     * @note Stop fences new proposals and blocks until all admitted proposals
     *       and background callbacks have finished. Admitted proposals may
     *       complete while shutdown drains, but none can commit or report
     *       success after stop() returns. Transport and apply callbacks must
     *       enforce finite per-call deadlines and must not call start() or
     *       stop() on this consensus object.
     */
    ~RaftConsensus();
    
    // Prevent copying
    RaftConsensus(const RaftConsensus&) = delete;
    RaftConsensus& operator=(const RaftConsensus&) = delete;
    
    /**
     * @brief Start consensus protocol and re-enable proposals after stop().
     */
    void start();
    
    /**
     * @brief Fence proposals, stop workers, and drain all in-flight activity.
     */
    void stop();
    
    /**
     * @brief Propose a new log entry (leader only)
     * @param command Command to replicate
     * @return Future that resolves when entry is committed or fails
     * @note Proposals remain permitted before the first start() call. A
     *       proposal after stop() is rejected until start() re-enables them.
     */
    std::future<bool> propose(const std::string& command);

    /**
     * @brief Propose an entry and return its assigned index when commit is reported.
     * @param command Command to append and send through the configured replication callback.
     *        Multi-node proposals larger than
     *        RaftAppendEntriesLimits::max_command_bytes are rejected before log append.
     * @return The actual appended index when the existing quorum mechanism reports commit;
     *         std::nullopt on rejection or failure. Failure does not prove that the entry
     *         can never be committed later. Uncommitted entries are retained for Raft recovery.
     *         Every invocation appends a distinct entry, even when its command bytes
     *         match an uncommitted entry; retries therefore have normal at-least-once
     *         semantics because this API has no request ID or idempotency contract.
     * @note This call runs synchronously and may block in the replication callback. A callback
     *       must return success only after the follower durably stores the request's verified
     *       prefix. This contract does not itself provide network transport or safe membership
     *       changes. Multi-node proposals require a healthy durable journal on the leader and
     *       fail closed without one or without a callback. Callbacks must enforce finite
     *       per-call deadlines and must not call start() or stop() on this object. Shutdown
     *       rejects a proposal if it closes admission before append; an already-appended
     *       proposal may finish while stop() drains it. Leadership or term changes still
     *       prevent commit reporting.
     */
    [[nodiscard]] std::optional<uint64_t> proposeWithIndex(const std::string& command);
    
    /**
     * @brief Check if this node is the leader
        * @return True when underlying Raft state is leader.
     */
    bool isLeader() const;
    
    /**
     * @brief Check the estimated reachability of the configured voter quorum.
     * @return True when the local voter and enough distinct configured remote
     *         voters are tracked as healthy or degraded.
     * @note Missing voter records are unreachable; tracked non-voters and a
     *       tracked local replica are ignored. This is a health estimate, not
     *       proof of actual votes, durable acknowledgements, or committed membership.
     */
    bool hasQuorum() const;
    
    /**
     * @brief Get current partition status.
     * @return Snapshot of the latest detection result, listing only configured
     *         remote voters; missing voter records are listed as unreachable.
     */
    PartitionStatus getPartitionStatus() const;
    
    /**
     * @brief Check whether proposals and background elections are blocked.
     * @return True for a minority partition, pending follower apply, or a latched
     *         local failure.
     * @note Persistence and committed-apply failures remain latched for this
     *       instance, including across stop/start. The latches are not persisted
     *       and reconstructing an instance is not proof of recovery. The mutable
     *       log exposed by RaftState remains a lower-level bypass.
     */
    bool isReadOnly() const;
    
    /**
     * @brief Get current leader ID
        * @return Current known leader identifier, possibly empty.
     */
    std::string getLeaderId() const;
    
    /**
     * @brief Get current term
        * @return Current Raft term.
     */
    uint64_t getCurrentTerm() const;
    
    /**
     * @brief Get replica states
        * @return Copy of tracked follower replication/health states.
     */
    std::vector<ReplicaState> getReplicaStates() const;
    
    /**
     * @brief Set the AppendEntries transport callback used for quorum replication.
     * @param callback Transport that sends a request to one peer and returns its response.
     *        A successful response must report the request term and a match index covering
     *        the complete request prefix, and only after durable follower append.
     *        An empty callback is permitted but multi-node proposals then fail closed.
     */
    void setReplicationCallback(ReplicationCallback callback);

    /**
     * @brief Configure snapshot catch-up for followers behind the compacted log.
     * @param callback Transfers the exact local snapshot boundary to one peer.
     *        Success must attest that its application, durable Raft journal,
     *        and active protocol state were all restored.
     * @note The callback is invoked outside consensus locks. An absent callback
     *       leaves compacted-prefix catch-up fail-closed.
     */
    void setSnapshotInstallCallback(SnapshotInstallCallback callback);

    /**
     * @brief Set the peer transport used to request votes during elections.
     * @param callback Sends one request to the named voter and returns its response.
     *        A response is counted only when its voter identity and term match the
     *        expected peer and election. Transport calls must have bounded deadlines;
     *        an empty callback leaves multi-node candidates unable to win elections.
     * @note This callback is a transport seam, not a network implementation or
     *       peer-authentication mechanism. The configured transport must bind the
     *       authenticated remote identity to @p voter_id.
     */
    void setVoteRequestCallback(VoteRequestCallback callback);
    
    /**
     * @brief Set the heartbeat transport callback.
     * @param callback Sends an AppendEntries heartbeat to a peer and returns true
     *        only when the response term matches the heartbeat and its match index
     *        covers the requested prefix.
     * @note When a replication callback is installed, heartbeat traffic uses it
     *       to send bounded batches from each peer's tracked next index. This
     *       callback remains the fallback for configurations without replication
     *       transport.
     */
    void setHeartbeatCallback(HeartbeatCallback callback);

    /**
     * @brief Install committed-prefix application for this replica.
     * @param callback Applies the durable committed prefix in log order and
     *        returns false with a diagnostic on failure. An empty callback
     *        disables application dispatch.
     * @note Followers invoke it before successful AppendEntries acknowledgements.
     *       Leaders invoke it after durable commit; failure makes the leader
     *       read-only and the proposal result is empty even though quorum commit
     *       may already have occurred. Leader-side failures are latched for the
     *       lifetime of this consensus instance. Followers also latch failures
     *       and serialize AppendEntries through apply and acknowledgement.
     *       The callback runs outside Raft state/replica mutexes; follower
     *       callbacks must not re-enter handleAppendEntries. In-flight entries
     *       may already have been appended or committed before failure is latched.
     */
    void setCommittedEntriesCallback(CommittedEntriesCallback callback);

    /**
     * @brief Configure admission for every potentially mutating Raft operation.
     * @param guard Thread-safe bounded callback that returns false with a
     *        diagnostic when local operation authority is unavailable.
     * @note The guard is propagated to the underlying RaftState so direct
     *       follower RPC paths cannot bypass it. Install it before `start()` or
     *       `replayCommittedEntries()`. An empty guard preserves behavior for
     *       normal configurations. The callback must not capture an owning
     *       manager raw pointer.
     */
    void setOperationGuard(OperationGuard guard);

    /**
     * @brief Re-inspect local admission authority before an external durable side effect.
     * @param operation Stable operation name included in diagnostics.
     * @param error Receives the explicit rejection reason.
     * @return True when no guard is configured or the guard admits the operation.
     */
    [[nodiscard]] bool admitOperation(
        std::string_view operation, std::string& error) const;

    /**
     * @brief Register a named committed-prefix consumer with snapshot support.
     * @param consumer Non-empty name, exact reserved command prefixes, apply
     *        callback, unique non-empty snapshot extension name (at most 128
     *        bytes), capture hook, and idempotent restore hook.
     * @return False if a consumer with the supplied name is already registered.
     * @throws std::invalid_argument if any identity, prefix, or callback is invalid.
     * @note The primary callback remains first; additional consumers are called
     *       sequentially in lexicographic name order. Before any callback runs,
     *       committed commands with reserved prefixes are checked for an owner.
     *       All callbacks run outside Raft state and replica mutexes. Removing
     *       a consumer prevents future dispatches;
     *       a dispatch that already copied its callback may finish afterward.
     *       Any apply callback failure fails application and puts this replica
     *       into its existing fail-closed/read-only state. Consumer snapshot
     *       restoration is required before dispatch at a nonzero snapshot anchor.
     */
    [[nodiscard]] bool addCommittedEntriesConsumer(
        CommittedEntriesConsumer consumer);

    /**
     * @brief Capture every named consumer extension at one committed Raft boundary.
     * @param snapshot_index Positive index no greater than the commit index.
     * @param snapshot_term Exact term at the requested retained entry or current
     *        installed anchor.
     * @return Map of unique registered extension names to captured opaque bytes.
     * @throws std::invalid_argument for a zero or uncommitted boundary.
     * @throws std::runtime_error if the term does not match, a consumer capture
     *         fails, or the boundary changes validation during capture.
     * @note Every capture hook must reject consumer state that is not exactly at
     *       this boundary. The returned map does not include 2PC state.
     */
    [[nodiscard]] RaftSnapshotExtensions
    captureCommittedEntryConsumerSnapshotExtensions(
        uint64_t snapshot_index, uint64_t snapshot_term) const;

    /**
     * @brief Restore all registered consumer extensions from the installed snapshot.
     * @param snapshot_manager Manager used to load and checksum-validate the
     *        persisted snapshot at the durable Raft anchor.
     * @return The verified persisted snapshot, moved to the caller.
     * @throws std::runtime_error for an anchor mismatch, absent extension, or
     *         failed consumer restore; also when the exact snapshot is missing
     *         or corrupt.
     * @note Restore hooks must validate boundary-specific payload data and be
     *       idempotent. Dispatch remains blocked at a nonzero anchor until every
     *       hook succeeds; a failed restore does not mark the boundary ready.
     */
    [[nodiscard]] RaftSnapshot restoreCommittedEntryConsumerSnapshot(
        const RaftSnapshotManager& snapshot_manager);

    /**
     * @brief Remove a previously registered named committed-prefix consumer.
     * @param name Consumer name supplied at registration.
     * @return True if the consumer was registered and has been removed.
     * @note An in-flight dispatch owns its callback copy and may finish after
     *       this method returns; removal cannot invalidate that dispatch.
     */
    bool removeCommittedEntriesConsumer(const std::string& name);

    /**
     * @brief Replay one committed prefix through the primary and all consumers.
     * @param error Receives the first failure diagnostic.
     * @return True only if every callback applied its committed prefix.
     * @note Startup uses this single dispatch after registering all consumers.
     *       At a nonzero snapshot anchor, named consumer dispatch remains blocked
     *       until the exact installed snapshot has restored every consumer.
     *       Delegated-prefix validation then starts at K+1; entries at or below
     *       K are represented by the verified snapshot.
     */
    bool replayCommittedEntries(std::string& error);
    
    /**
     * @brief Handle an authenticated configured peer's leader heartbeat.
     * @param heartbeat Leader ID and term; non-members, the local ID, zero or
     *        stale terms, and unavailable or unhealthy durable journals are rejected.
     * @note Membership and term are checked atomically with the follower
     *       transition and timeout update. The caller must authenticate the
     *       sender and bind it to the leader ID. Persistence errors put this
     *       consensus instance in read-only mode.
     */
    void receiveHeartbeat(const Heartbeat& heartbeat);
    
    /**
     * @brief Process an AppendEntries response from a configured follower.
     * @param node_id Follower identifier.
     * @param response AppendEntries RPC response from the follower.
     * @note A response term strictly higher than the current term is durably
     *       persisted before this node steps down. Multi-node groups require a
     *       healthy durable journal. Unknown peers and stale-term responses cannot
     *       advance replica progress; delayed successes never regress match/next index.
     *       The caller must bind @p node_id to the authenticated peer identity.
     */
    void receiveAppendEntriesResponse(const std::string& node_id,
                                     const AppendEntriesResponse& response);
    
    /**
     * @brief Get reference to underlying Raft state
        * @return Mutable reference to underlying Raft state machine.
     */
    RaftState& getRaftState() { return raft_state_; }
        /** @brief Return const reference to underlying Raft state machine. */
    const RaftState& getRaftState() const { return raft_state_; }

    /**
     * @brief Register a new peer node for replication and health tracking
     *
     * Called after a membership change is committed so that the new node
     * appears in replica_states_ and will receive heartbeats/AppendEntries.
     *
     * @param node_id The new peer's node identifier
     */
    void addReplicaNode(const std::string& node_id);

    /**
     * @brief Remove a peer node from replication and health tracking
     *
     * Called after a membership change is committed so the removed node is
     * no longer contacted for heartbeats/AppendEntries or counted in quorum.
     *
     * @param node_id The removed peer's node identifier
     */
    void removeReplicaNode(const std::string& node_id);

    /**
     * @brief Update the network endpoint (address) of a known peer.
     *
     * Called during hardware migration (Phase 5) to reflect a shard's new
     * physical host:port after the operator runs
     * `POST /api/v1/shards/{id}/migrate-hardware`.
     *
     * Thread-safe.  Logs a warning (via spdlog) if node_id is not present in
     * replica_states_; the call is a no-op in that case.
     *
     * @param node_id      The peer whose endpoint is changing (must match an
     *                     existing replica state entry).
     * @param new_endpoint New "host:port" or URL string.
     */
    void updatePeerAddress(const std::string& node_id,
                           const std::string& new_endpoint);

private:
    bool dispatchCommittedEntries(const RaftLog& log, std::string& error);
    void refreshCommittedCallbackBridgeLocked();

    struct RegisteredCommittedEntriesConsumer {
        std::vector<std::string> command_prefixes;
        CommittedEntriesCallback callback;
        std::string snapshot_extension_name;
        SnapshotCaptureCallback capture_snapshot;
        SnapshotRestoreCallback restore_snapshot;
    };

    Config config_;
    RaftState raft_state_;
    
    // Callbacks
    ReplicationCallback replication_callback_;   ///< Log replication transport callback.
    SnapshotInstallCallback snapshot_install_callback_; ///< Authenticated snapshot transfer callback.
    VoteRequestCallback vote_request_callback_;  ///< Peer vote-request transport callback.
    HeartbeatCallback heartbeat_callback_;       ///< Heartbeat transport callback.
    CommittedEntriesCallback committed_entries_callback_; ///< Local committed-prefix application callback.
    std::vector<std::string> delegated_command_prefixes_;
    std::map<std::string, RegisteredCommittedEntriesConsumer>
        committed_entry_consumers_;
    std::optional<std::pair<uint64_t, uint64_t>>
        restored_consumer_snapshot_boundary_;
    mutable std::mutex committed_callbacks_mutex_;
    
    // Replica tracking
    mutable std::mutex replica_mutex_;
    std::map<std::string, ReplicaState> replica_states_; ///< Per-replica replication and health state.
    std::map<std::string, std::mutex> snapshot_install_mutexes_; ///< Fixed per configured voter at construction.
    
    // Partition detection
    mutable std::mutex partition_mutex_;
    PartitionStatus partition_status_;               ///< Latest detected partition status.
    std::atomic<bool> read_only_mode_{false};        ///< Transient partition-related restriction.
    std::atomic<bool> failure_read_only_{false};     ///< Instance-lifetime local failure latch.
    
    // Background threads
    std::atomic<bool> running_{false};               ///< Lifecycle flag shared by background threads.
    std::thread heartbeat_thread_;                   ///< Leader heartbeat worker thread.
    std::thread election_thread_;                    ///< Election timeout worker thread.
    std::thread partition_detector_thread_;          ///< Partition detector worker thread.
    
    // Thread synchronization
    std::condition_variable cv_ = {};
    std::mutex cv_mutex_;                            ///< Wait mutex for worker thread sleep/wake.

    // Lifecycle methods serialize thread ownership. lifecycle_mutex_ also
    // protects proposal admission/draining; when both are needed, acquire it
    // before replica_mutex_.
    std::mutex lifecycle_operation_mutex_;
    std::mutex lifecycle_mutex_;
    std::condition_variable lifecycle_cv_;
    bool proposals_enabled_{true};  ///< Initially permits the existing pre-start proposal behavior.
    size_t in_flight_proposals_{0};

    class InFlightProposalGuard {
    public:
        explicit InFlightProposalGuard(RaftConsensus& owner) : owner_(owner) {}
        ~InFlightProposalGuard();
        void activate() { active_ = true; }
        InFlightProposalGuard(const InFlightProposalGuard&) = delete;
        InFlightProposalGuard& operator=(const InFlightProposalGuard&) = delete;

    private:
        RaftConsensus& owner_;
        bool active_{false};
    };

    bool beginProposal();
    void finishProposal();
    std::optional<uint64_t> proposeWithIndexAdmitted(const std::string& command);
    void latchLocalFailureLocked();
    void latchLocalFailure();
    
    /**
     * @brief Heartbeat loop (for leader)
     */
    void heartbeatLoop();
    
    /**
     * @brief Election timeout loop (for followers)
     */
    void electionLoop();
    
    /**
     * @brief Partition detection loop
     */
    void partitionDetectionLoop();
    
    /**
     * @brief Send heartbeats to all followers
     */
    void sendHeartbeats();
    
    /**
     * @brief Send an AppendEntries request to a follower.
     * @param node_id Follower identifier.
     * @param request Leader term, matched prefix and entries to replicate.
     * @param callback Transport callback to invoke.
     * @return The verified response. A same-term success acknowledges exactly
     *         the requested prefix, never an overclaimed index. A short
     *         same-term or lower-term success is rejected. Negative responses
     *         retain their conflict hint; higher-term responses are preserved
     *         to fence the leader regardless of their success flag.
     */
    AppendEntriesResponse replicateToFollower(const std::string& node_id,
                                               const AppendEntriesRequest& request,
                                               const ReplicationCallback& callback);

    /**
     * @brief Install a compacted snapshot when tracked peer progress requires it.
     * @details Serializes snapshot installation per peer and rechecks progress
     *          after any in-flight transfer finishes.
     * @return True when no installation is needed or the exact snapshot boundary
     *         was durably installed and this leader is still in the request term.
     */
    bool installSnapshotIfRequired(const std::string& node_id, uint64_t term);

    /**
     * @brief Build one bounded AppendEntries batch from a peer's tracked next index.
     * @param node_id Configured follower whose durable prefix is being advanced.
     * @param target_index Highest local log index to include in this batch.
     * @param leader_commit Commit index advertised by this leader.
     * @param term Current leader term for this replication attempt.
     * @return A contiguous request containing at most 256 entries and 3 MiB of
     *         command payload. A peer behind a compacted snapshot boundary
     *         cannot be repaired through AppendEntries and is rejected.
     * @throws std::runtime_error If the peer is unknown, the requested anchor is
     *         unavailable, snapshot installation is required, or one command
     *         exceeds the transport's 1 MiB limit.
     */
    [[nodiscard]] AppendEntriesRequest buildReplicationRequest(
        const std::string& node_id,
        uint64_t target_index,
        uint64_t leader_commit,
        uint64_t term) const;
    
    /**
     * @brief Detect network partition
        * @return Newly computed partition status snapshot.
     */
    PartitionStatus detectPartition();
    
    /**
     * @brief Update replica health status
        * @param node_id Replica identifier.
        * @param success True when the most recent contact succeeded.
     */
    void updateReplicaHealth(const std::string& node_id, bool success);

    /**
     * @brief Update a single replica state's health with replica_mutex_ already held
        * @param state Mutable replica state to update.
        * @param success True when the most recent contact succeeded.
        * @param now Timestamp used for staleness calculations.
     */
    void updateReplicaHealthLocked(ReplicaState& state,
                                   bool success,
                                   std::chrono::steady_clock::time_point now);
    
    /**
     * @brief Check if have quorum of healthy replicas
        * @return True when reachable healthy/degraded nodes satisfy quorum.
     */
    bool checkQuorum() const;
    
    /**
     * @brief Initialize replica states
     */
    void initializeReplicaStates();
};

}  // namespace sharding
}  // namespace themisdb
