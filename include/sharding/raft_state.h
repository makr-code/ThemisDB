/**
 * @file raft_state.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include "sharding/raft_log.h"
#include "sharding/consensus_module.h"  // For VoteRequest/VoteResponse

namespace themisdb {
namespace sharding {

/**
 * @brief Raft Consensus Protocol Implementation
 * 
 * Sources:
 * - Algorithm: Raft Consensus Protocol
 * - Paper: Ongaro, D., & Ousterhout, J. (2014)
 *          "In Search of an Understandable Consensus Algorithm"
 *          USENIX Annual Technical Conference (ATC '14)
 * - URL: https://raft.github.io/
 * - Extended Paper: https://raft.github.io/raft.pdf
 * - License: Algorithm is freely implementable (no license restrictions)
 * - ThemisDB Implementation: Custom implementation with:
 *   - Integration with RocksDB for persistent log storage
 *   - Support for ThemisDB's VCC-URN sharding scheme
 *   - mTLS support for secure cluster communication
 *   - Optimized for database replication workloads
 */

/**
 * @brief Raft node states
 */
enum class RaftNodeState {
    FOLLOWER,   ///< Receives heartbeats and votes in elections.
    CANDIDATE,  ///< Campaigns for leadership.
    LEADER      ///< Sends heartbeats and drives log replication.
};

// VoteRequest and VoteResponse are defined in consensus_module.h

/**
 * @brief Raft configuration
 */
struct RaftConfig {
    std::string node_id;                        ///< Local node identifier.
    std::vector<std::string> cluster_members;   ///< Current cluster member IDs.
    std::string persistence_path;                ///< Optional journal file path; empty selects volatile mode.
                                                    ///< A configured corrupt or unavailable journal rejects initialization.
    /**
     * @brief Expected SHA-256 identity of a prevalidated genesis statement.
     * @note This pins journal configuration; it does not authenticate journal
     *       contents or establish committed membership. Direct callers are
     *       responsible for validating the statement before setting this value.
     */
    std::optional<std::string> journal_genesis_binding;
    /**
     * @brief Permit creation of the first genesis record for an absent journal.
     * @note Existing empty, unbound, corrupt, or mismatched journals are never
     *       initialized, repaired, or migrated by this option.
     */
    bool allow_journal_genesis_bootstrap = false;
    uint32_t election_timeout_min_ms = 150;     ///< Lower bound for randomized election timeout.
    uint32_t election_timeout_max_ms = 300;     ///< Upper bound for randomized election timeout.
    uint32_t heartbeat_interval_ms = 50;        ///< Leader heartbeat interval.
};

/**
 * @brief Raft consensus state machine
 * 
 * Implements the core Raft consensus algorithm for leader election.
 * Handles state transitions (FOLLOWER → CANDIDATE → LEADER) and
 * maintains term-based leadership.
 * 
 * Thread-safe for concurrent access.
 */
class RaftState {
public:
    /**
     * @brief Apply the committed Raft prefix before a follower acknowledges it.
     * @param log Durable local Raft log containing the new committed prefix.
     * @param error Receives an explicit diagnostic when application fails.
     * @return True only when the committed prefix is applied successfully.
     * @note Invoked without the Raft state mutex held. Follower invocations are
     *       serialized; the callback must not re-enter handleAppendEntries.
     *       Implementations must be thread-safe and report partial apply as failure.
     */
    using CommittedEntriesCallback =
        std::function<bool(const RaftLog& log, std::string& error)>;
    /**
     * @brief Admission guard for operations that can mutate local Raft or applied state.
     * @param operation Stable diagnostic operation name.
     * @param error Receives an explicit diagnostic when admission is denied.
     * @return True only when the operation may proceed.
     * @note An empty callback preserves the standalone Raft behavior. A
     *       configured callback must be thread-safe, bounded, and may be invoked
     *       repeatedly as a caller crosses mutation boundaries. Exceptions and
     *       false returns fail closed without persisting Raft state.
     */
    using OperationGuard =
        std::function<bool(std::string_view operation, std::string& error)>;

    /**
     * @brief Construct a Raft state using a locally supplied initial voter list.
     * @param config Configuration with a non-empty local node ID and a non-empty
     *        list of unique, non-empty voter IDs containing that node.
     * @throws std::invalid_argument if the local ID or initial voter list is invalid,
     *         before opening the journal.
     * @throws std::runtime_error if the configured journal cannot be opened or
     *         replayed, a nonempty log or snapshot has a zero term or term above
     *         the recovered hard-state term, retained log terms regress or
     *         conflict with the snapshot anchor, term zero contains a vote, or
     *         the configured genesis journal binding is missing or mismatched.
     * @throws std::invalid_argument if genesis binding is malformed, bootstrap
     *         is requested without a binding, or a binding is used without a
     *         durable journal path.
     * @note This input validation does not authenticate members or verify the
     *       supplied list against durable committed membership. Recovery scans
     *       the retained log after journal replay; truncated entries are excluded.
     *       Genesis bootstrap is permitted only for an absent journal; existing
     *       journals are never migrated or repaired.
     */
    explicit RaftState(const RaftConfig& config);

    /**
     * @brief Destructor
     */
    ~RaftState() = default;

    // Prevent copying
    RaftState(const RaftState&) = delete;
    RaftState& operator=(const RaftState&) = delete;

    /**
     * @brief Step down for the current or a newer term.
     * @param term Requested term; an older term is ignored without changing state.
     * @throws std::runtime_error if a newer term cannot be durably persisted.
     * @note Equal-term transitions remain available for authenticated leader
     *       messages and explicit local step-down. Callers must validate the source.
     */
    void becomeFollower(uint64_t term);

    /**
     * @brief Become candidate and promote to leader when the self-vote is quorum.
     * @note A valid one-member cluster becomes leader immediately; larger clusters
     *       remain candidates until peer votes establish quorum.
     * @throws std::runtime_error if a local failure is latched, a
     *         multi-node group lacks a healthy durable journal, or if its election
     *         hard state cannot be persisted.
     * @throws std::overflow_error if the term is exhausted.
     * @note An election is deferred while follower apply is in progress.
     */
    void becomeCandidate();

    /**
     * @brief Become leader after winning an election.
     * @note Does nothing unless this node is a candidate with quorum and no
     *       follower apply is pending or local failure is latched.
     */
    void becomeLeader();

    /**
     * @brief Start a new election
     * @note Increments the term and persists the self-vote. The caller must send
     *       peer vote requests and deliver validated responses to receiveVote().
     * @throws std::runtime_error if a local failure is latched, a
     *         multi-node group lacks a healthy durable journal, or if its election
     *         hard state cannot be persisted.
     * @throws std::overflow_error if the term is exhausted.
     * @note An election is deferred while follower apply is in progress.
     */
    void startElection();

    /**
     * @brief Validate and handle a peer's Raft vote request.
     * @param request Remote member identity, positive term, and last-log
     *        index/term (both zero for an empty log, otherwise both positive).
     * @return Response identifying this voter and its current term. A vote is
     *         denied for zero or stale terms, malformed or stale logs, local
     *         IDs, non-members, an existing vote for
     *         another candidate, a missing/unhealthy durable journal, or failed
     *         durable hard-state persistence, pending follower apply, or a
     *         latched local failure.
     * @note The transport must authenticate the peer and bind its identity to
     *       the candidate ID; this state-machine method does not authenticate RPCs.
     *       A newer term from a valid remote member is persisted even when
     *       the candidate's log anchor is subsequently rejected.
     */
    VoteResponse handleVoteRequest(const VoteRequest& request);

    /**
     * @brief Count an authenticated peer's response only for the current election.
     * @param voter_id Configured remote voter ID; unknown IDs and the local ID are ignored.
     * @param granted Whether the peer granted its vote.
     * @param election_term Term of the election request to which the response belongs.
     * @note Responses for another term, a node that is not a candidate, a
     *       pending follower apply, or a latched local failure are ignored. The caller must
     *       authenticate the peer, validate its response
     *       term, and pass the originating request term; this method does not
     *       authenticate responses. Validation and promotion are serialized
     *       with election state transitions.
     */
    void receiveVote(const std::string& voter_id, bool granted, uint64_t election_term);

    /**
     * @brief Reset election timeout
     * 
     * Called when receiving heartbeat from leader or granting vote.
     */
    void resetElectionTimeout();

    /**
     * @brief Check if election timeout has occurred
     * @return True if election timeout has passed
     */
    bool isElectionTimeout() const;

    /**
     * @brief Send heartbeat (as leader)
     * 
     * Resets election timeouts on followers.
     */
    void sendHeartbeat();

    /**
     * @brief Check if heartbeat interval has passed
     * @return True if should send heartbeat
     */
    bool shouldSendHeartbeat() const;

    /**
     * @brief Get current state
     * @return Current Raft state
     */
    RaftNodeState getState() const;

    /**
     * @brief Get current term
     * @return Current term number
     */
    uint64_t getCurrentTerm() const;

    /**
     * @brief Get current leader ID
     * @return Leader ID (empty if no known leader)
     */
    std::string getLeaderId() const;

    /**
     * @brief Check if this node is the leader
     * @return True if this node is the leader
     */
    bool isLeader() const;

    /**
     * @brief Check if this node is a follower
     * @return True if this node is a follower
     */
    bool isFollower() const;

    /**
     * @brief Check if this node is a candidate
     * @return True if this node is a candidate
     */
    bool isCandidate() const;

    /**
     * @brief Validate and durably apply an AppendEntries request from the leader.
     * @param request Remote leader ID and positive term, previous-log anchor
     *                (index and term both zero or both positive), contiguous
     *                entries with positive nondecreasing terms no greater than
     *                the leader term, and commit index.
     * @return Response with success and the highest prefix verified by this request.
     *         Returns failure when the journal is unavailable, the term is stale,
     *         the leader is empty, local, or outside configured membership, the prefix
     *         conflicts, entries are malformed, durable updates fail, or a
     *         local failure is latched. A
     *         non-member is rejected before the term or journal can be changed.
     * @note Success is never reported in volatile mode; it is an acknowledgement only
     *       after the configured Raft journal has persisted the requested prefix
     *       and the configured application callback has succeeded. A local
     *       failure blocks subsequent acknowledgements for this instance.
     *       A newer term from a valid remote member is persisted even when
     *       the log anchor or entries are subsequently rejected. The caller
     *       must authenticate the peer and bind its identity to the leader ID.
     */
    [[nodiscard]] AppendEntriesResponse handleAppendEntries(
        const AppendEntriesRequest& request);

    /**
     * @brief Install the local committed-prefix apply callback.
     * @param callback Callback invoked after durable log/commit processing and
     *        before a successful AppendEntries acknowledgement; an empty callback
     *        disables application dispatch.
     * @note The callback is copied under the state mutex and invoked after that
     *       mutex is released, so it may read the Raft log and perform DB I/O.
     *       Replacing the callback does not clear a prior apply failure.
     */
    void setCommittedEntriesCallback(CommittedEntriesCallback callback);

    /**
     * @brief Install the process-local guard for mutating Raft operations.
     * @note The callback is copied and must not retain a raw owning manager
     *       pointer. Configure it before startup, replay, or remote service
     *       admission; replacing it does not roll back prior accepted mutations.
     */
    void setOperationGuard(OperationGuard guard);

    /**
     * @brief Install a previously validated snapshot received from a Raft member.
     * @param leader_id Configured member that supplied the snapshot.
     * @param leader_term Current term asserted by that member.
     * @param snapshot_index Last log index represented by the snapshot.
     * @param snapshot_term Term of the entry at @p snapshot_index.
     * @return False when the sender is not another configured member, the term is
     *         stale, metadata is invalid, follower apply is pending, a local
     *         failure is latched, or
     *         the journal is not durable/healthy;
     *         true only after durable install.
     * @throws std::runtime_error if the snapshot conflicts with committed local
     *         history, a later boundary has a term below the local committed
     *         boundary, or the durable journal cannot be replaced.
     * @note The caller must validate and durably store the snapshot payload before
     *       invoking this method, and restore the application state before serving
     *       requests. Journal anchor and hard state are replaced in one durable
     *       operation. A prior vote in the same term is retained even when it
     *       names another member; this method does not persist or apply the payload.
     *       The term check cannot establish shared history, provenance, authority,
     *       or crash-atomic application-state activation.
     */
    [[nodiscard]] bool installSnapshotFromLeader(
        const std::string& leader_id,
        uint64_t leader_term,
        uint64_t snapshot_index,
        uint64_t snapshot_term);

    /**
     * @brief Inspect this state's Raft log without bypassing state transitions.
     * @return A read-only reference, valid for the lifetime of this RaftState.
     * @note Log operations are individually synchronized; separate reads do not
     *       form an atomic snapshot. Mutation requires the Raft state APIs.
     */
    const RaftLog& getLog() const;

    /**
     * @brief Get node ID
     * @return This node's ID
     */
    std::string getNodeId() const;

    /**
     * @brief Get cluster members.
     * @return Validated unique, non-empty voter IDs, including the local ID.
     * @note The list cannot be replaced during this instance's lifetime; it
     *       is caller-supplied and is not proof of durable committed membership.
     */
    std::vector<std::string> getClusterMembers() const;

    /**
     * @brief Reject direct voter-list replacement until replicated reconfiguration exists.
     * @param members Requested voter list; no value is currently accepted.
     * @throws std::logic_error Always, without changing the state or log.
     * @note A caller's assertion that a change committed is not sufficient to
     *       establish durable membership or joint quorums. This method is not a
     *       membership-change or recovery mechanism.
     */
    void setClusterMembers(const std::vector<std::string>& members);

    /**
     * @brief Get quorum size
     * @return Number of nodes needed for quorum (n/2 + 1)
     */
    size_t getQuorumSize() const;

    /**
     * @brief Get who this node voted for in current term
     * @return Candidate ID (empty if haven't voted)
     */
    std::string getVotedFor() const;

    /**
     * @brief Get votes received in current election
     * @return Number of votes received
     */
    size_t getVotesReceived() const;

    /**
     * @brief Compact the log at a committed snapshot boundary and synchronize state metadata.
     * @param index Last committed log index represented by the durable snapshot.
     * @param term Term of the entry at @p index.
     * @throws std::runtime_error if the boundary is uncommitted, regresses, or
     *         does not match the retained log or existing snapshot anchor, or
     *         if follower apply is pending or a local failure has been latched.
     * @note The caller must persist the complete application state snapshot
     *       before invoking this method. The method does not restore application state.
     * @note Log compaction and the RaftState snapshot metadata update are serialized
     *       with Raft state transitions.
     */
    void compactLogForSnapshot(uint64_t index, uint64_t term);

    // ------------------------------------------------------------------
    // Snapshot state (persistent – survives restarts / log compaction)
    // ------------------------------------------------------------------

    /**
     * @brief Record the index and term of the most recently installed snapshot
     *
     * The caller is responsible for a valid, persisted application snapshot
     * and a matching compacted log boundary.
     *
     * @param index Index of the last log entry covered by the snapshot
     * @param term  Term of the last log entry covered by the snapshot
     * @throws std::runtime_error if follower apply is pending or a local failure
     *         has been latched, or if the log cannot persist the metadata.
     * @note The update is serialized with Raft state transitions. It does not
     *       restore application state or provide crash-atomic snapshot activation.
     */
    void setSnapshotMeta(uint64_t index, uint64_t term);

    /**
     * @brief Get the index of the last installed snapshot
     * @return Snapshot index (0 if no snapshot has been taken)
     */
    uint64_t getSnapshotIndex() const;

    /**
     * @brief Get the term of the last installed snapshot
     * @return Snapshot term (0 if no snapshot has been taken)
     */
    uint64_t getSnapshotTerm() const;

private:
    friend class RaftConsensus;

    bool admitOperation(std::string_view operation, std::string& error) const;
    bool hasLocalBlock() const;
    void latchLocalFailure();
    void becomeLeaderLocked();
    bool observeHigherPeerTerm(const std::string& peer_id, uint64_t term);
    bool acceptPeerHeartbeat(const std::string& peer_id, uint64_t term);

    // Both operations serialize with state transitions and AppendEntries.
    std::optional<AppendEntriesRequest> appendProposalIfLeader(const std::string& command);
    bool commitProposalIfLeader(const LogEntry& entry);

    /**
     * @brief Calculate random election timeout
        * @return Random timeout in configured [min,max] range.
     */
    std::chrono::milliseconds getRandomElectionTimeout();

    /**
     * @brief Check if have enough votes to become leader
        * @return True when granted voter IDs satisfy the active configuration quorum.
     */
    bool hasQuorum() const;
    bool hasQuorum(const std::set<std::string>& voter_ids) const;

    // Configuration
    RaftConfig config_;

    // Persistent state is recovered from the configured Raft journal.
    std::atomic<uint64_t> current_term_{0};     ///< Latest term observed by this node.
    std::string voted_for_;                     ///< Candidate ID voted for in current term.
    RaftLog log_;                               ///< Durable replicated log abstraction.
    CommittedEntriesCallback committed_entries_callback_; ///< Local committed-prefix application hook.
    OperationGuard operation_guard_; ///< Optional mutation admission policy.
    mutable std::mutex operation_guard_mutex_; ///< Protects operation guard replacement/copy.
    mutable std::mutex committed_apply_mutex_;  ///< Serializes follower AppendEntries through apply/ACK.
    bool apply_in_progress_{false};              ///< Protected by state_mutex_.
    bool local_failure_{false};                  ///< Instance-lifetime failure latch, protected by state_mutex_.

    // Persistent snapshot state (§7 of the Raft paper)
    uint64_t snapshot_index_{0};   ///< Index of the last installed snapshot.
    uint64_t snapshot_term_{0};    ///< Term of the last installed snapshot.

    // Volatile state
    mutable std::mutex state_mutex_;            ///< Protects mutable consensus state.
    RaftNodeState state_{RaftNodeState::FOLLOWER};
    std::string leader_id_;                     ///< Current known leader ID.
    
    // Election state
    std::chrono::steady_clock::time_point election_timeout_time_;
    std::chrono::steady_clock::time_point last_heartbeat_time_;
    std::map<std::string, bool> votes_received_;  ///< Votes collected in active election.
    
    // Random number generator for election timeout
    mutable std::random_device rd_;
    mutable std::mt19937 rng_{rd_()};
};

}  // namespace sharding
}  // namespace themisdb
