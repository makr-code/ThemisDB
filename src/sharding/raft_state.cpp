/**
 * @file raft_state.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/raft_state.h"
#include "sharding/raft_configuration.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <iostream>
#include <limits>
#include <set>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <utility>

namespace themisdb {
namespace sharding {

bool RaftState::admitOperation(
    std::string_view operation, std::string& error) const {
    error.clear();
    OperationGuard guard;
    {
        std::lock_guard<std::mutex> lock(operation_guard_mutex_);
        guard = operation_guard_;
    }
    if (!guard) {
        return true;
    }
    try {
        if (guard(operation, error)) {
            return true;
        }
        if (error.empty()) {
            error = "operation guard rejected without a diagnostic";
        }
    } catch (const std::exception& exception) {
        error = exception.what();
    } catch (...) {
        error = "operation guard threw an unknown exception";
    }
    error = "Raft " + std::string(operation) +
        " blocked by operation guard: " + error;
    return false;
}

void RaftState::setOperationGuard(OperationGuard guard) {
    std::lock_guard<std::mutex> lock(operation_guard_mutex_);
    operation_guard_ = std::move(guard);
}

namespace {

RaftConfig validateInitialConfig(const RaftConfig& config) {
    std::set<std::string> members;
    for (const auto& member : config.cluster_members) {
        if (member.empty() || !members.insert(member).second) {
            throw std::invalid_argument(
                "Raft initial membership must contain unique, non-empty member IDs");
        }
    }
    if (config.node_id.empty() || members.count(config.node_id) == 0) {
        throw std::invalid_argument(
            "Raft initial membership must contain the non-empty local node ID");
    }
    return config;
}

}  // namespace

RaftState::RaftState(const RaftConfig& config)
    : config_(validateInitialConfig(config)),
      log_(config_.persistence_path,
           config_.journal_genesis_binding,
           config_.allow_journal_genesis_bootstrap) {
    const auto [term, vote] = log_.getHardState();
    const auto last_log_index = log_.getLastLogIndex();
    const auto last_log_term = log_.getLastLogTerm();
    const auto snapshot_index = log_.getSnapshotIndex();
    const auto snapshot_term = log_.getSnapshotTerm();
    if ((term == 0 && !vote.empty()) ||
        (last_log_index != 0 && (last_log_term == 0 || last_log_term > term)) ||
        (snapshot_index != 0 && (snapshot_term == 0 || snapshot_term > term))) {
        throw std::runtime_error(
            "Raft journal log or snapshot term is inconsistent with durable hard state");
    }
    log_.validateRecoveredTerms();
    current_term_ = term;
    voted_for_ = vote;
    snapshot_index_ = snapshot_index;
    snapshot_term_ = snapshot_term;
    resetElectionTimeout();
    last_heartbeat_time_ = std::chrono::steady_clock::now();
}

std::optional<AppendEntriesRequest> RaftState::appendProposalIfLeader(
    const std::string& command) {
    std::string guard_error;
    if (!admitOperation("local proposal append", guard_error)) {
        spdlog::error("{}", guard_error);
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (state_ != RaftNodeState::LEADER || apply_in_progress_ || local_failure_ ||
        !log_.isPersistenceHealthy()) {
        return std::nullopt;
    }
    if (config_.cluster_members.size() > 1 && !log_.hasDurableJournal()) {
        spdlog::error("Raft rejected multi-node proposal because the leader has no durable journal");
        return std::nullopt;
    }
    if (config_.cluster_members.size() > 1 &&
        command.size() > RaftAppendEntriesLimits::max_command_bytes) {
        spdlog::warn("Raft rejected multi-node proposal larger than the AppendEntries command limit");
        return std::nullopt;
    }

    auto proposal = log_.appendProposal(current_term_.load(), command);
    if (!proposal) {
        return std::nullopt;
    }

    AppendEntriesRequest request;
    request.term = proposal->first.term;
    request.leader_id = config_.node_id;
    request.prev_log_index = proposal->first.index - 1;
    request.prev_log_term = proposal->second;
    request.leader_commit = log_.getCommitIndex();
    request.entries.push_back(std::move(proposal->first));
    return request;
}

bool RaftState::commitProposalIfLeader(const LogEntry& entry) {
    std::string guard_error;
    if (!admitOperation("local proposal commit", guard_error)) {
        spdlog::error("{}", guard_error);
        return false;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (state_ != RaftNodeState::LEADER || apply_in_progress_ || local_failure_ ||
        current_term_.load() != entry.term) {
        return false;
    }

    const auto current = log_.getEntry(entry.index);
    if (!current || current->term != entry.term || current->command != entry.command) {
        return false;
    }

    if (log_.getCommitIndex() < entry.index) {
        log_.setCommitIndex(entry.index);
    }
    return log_.getCommitIndex() >= entry.index;
}

/**
 * @brief Become Follower.
 * @param[in] term Input parameter.
 * @details Calls: lock(), clear(), resetElectionTimeout().
 */
void RaftState::becomeFollower(uint64_t term) {
    std::string guard_error;
    if (term >= current_term_.load() &&
        !admitOperation("follower transition", guard_error)) {
        throw std::runtime_error(guard_error);
    }
    std::lock_guard<std::mutex> lock(state_mutex_);

    if (term < current_term_.load()) {
        return;
    }

    if (term > current_term_) {
        log_.persistHardState(term, {});
        current_term_ = term;
        voted_for_.clear();
    }
    
    state_ = RaftNodeState::FOLLOWER;
    votes_received_.clear();
    resetElectionTimeout();
}

bool RaftState::observeHigherPeerTerm(const std::string& peer_id, uint64_t term) {
    std::string guard_error;
    if (!admitOperation("peer term observation", guard_error)) {
        spdlog::error("{}", guard_error);
        return false;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (peer_id.empty() || peer_id == config_.node_id ||
        std::find(config_.cluster_members.begin(), config_.cluster_members.end(),
                  peer_id) == config_.cluster_members.end() ||
        term <= current_term_.load()) {
        return false;
    }

    if (config_.cluster_members.size() > 1 &&
        (!log_.hasDurableJournal() || !log_.isPersistenceHealthy())) {
        throw std::runtime_error(
            "Raft higher peer term requires a healthy durable journal");
    }

    log_.persistHardState(term, {});
    current_term_ = term;
    voted_for_.clear();
    state_ = RaftNodeState::FOLLOWER;
    leader_id_.clear();
    votes_received_.clear();
    resetElectionTimeout();
    return true;
}

bool RaftState::acceptPeerHeartbeat(const std::string& peer_id, uint64_t term) {
    std::string guard_error;
    if (!admitOperation("heartbeat receive", guard_error)) {
        spdlog::error("{}", guard_error);
        return false;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (peer_id.empty() || peer_id == config_.node_id || term == 0 ||
        std::find(config_.cluster_members.begin(), config_.cluster_members.end(),
                  peer_id) == config_.cluster_members.end() ||
        term < current_term_.load() ||
        !log_.hasDurableJournal() || !log_.isPersistenceHealthy()) {
        return false;
    }

    if (term > current_term_.load()) {
        log_.persistHardState(term, {});
        current_term_ = term;
        voted_for_.clear();
    }
    state_ = RaftNodeState::FOLLOWER;
    leader_id_ = peer_id;
    votes_received_.clear();
    resetElectionTimeout();
    return true;
}

/**
 * @brief Become Candidate.
 * @details Persists the self-vote and promotes a one-member cluster immediately.
 */
void RaftState::becomeCandidate() {
    std::string guard_error;
    if (!admitOperation("local election start", guard_error)) {
        throw std::runtime_error(guard_error);
    }
    std::lock_guard<std::mutex> lock(state_mutex_);

    if (local_failure_) {
        throw std::runtime_error("Raft election blocked by local failure");
    }
    if (apply_in_progress_) {
        spdlog::warn("Raft election deferred while follower apply is in progress");
        return;
    }
    if (config_.cluster_members.size() > 1 &&
        (!log_.hasDurableJournal() || !log_.isPersistenceHealthy())) {
        throw std::runtime_error(
            "Raft multi-node election requires a healthy durable journal");
    }

    const uint64_t next_term = current_term_.load() + 1;
    if (next_term == 0) {
        throw std::overflow_error("Raft term exhausted");
    }
    log_.persistHardState(next_term, config_.node_id);
    current_term_ = next_term;
    voted_for_ = config_.node_id;
    state_ = RaftNodeState::CANDIDATE;
    votes_received_.clear();
    votes_received_[config_.node_id] = true;
    leader_id_.clear();

    resetElectionTimeout();
    if (config_.cluster_members.size() == 1 &&
        config_.cluster_members.front() == config_.node_id && hasQuorum()) {
        becomeLeaderLocked();
    }
}

/**
 * @brief Become Leader.
 * @details Calls: lock(), hasQuorum(), clear(), std::chrono::steady_clock::now().
 */
void RaftState::becomeLeader() {
    std::string guard_error;
    if (!admitOperation("leader promotion", guard_error)) {
        spdlog::error("{}", guard_error);
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    if (state_ != RaftNodeState::CANDIDATE || apply_in_progress_ || local_failure_) {
        return;  // Can only become leader from candidate state
    }
    
    if (!hasQuorum()) {
        return;  // Need quorum to become leader
    }
    
    becomeLeaderLocked();
}

void RaftState::becomeLeaderLocked() {
    state_ = RaftNodeState::LEADER;
    leader_id_ = config_.node_id;
    votes_received_.clear();
    
    // Reset heartbeat timer
    last_heartbeat_time_ = std::chrono::steady_clock::now();
}

/**
 * @brief Start Election.
 * @details Calls: becomeCandidate(). Peer requests are sent by RaftConsensus.
 */
void RaftState::startElection() {
    becomeCandidate();
}

/**
 * @brief Handle Vote Request.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: lock(), clear(), empty(), resetElectionTimeout().
 */
VoteResponse RaftState::handleVoteRequest(const VoteRequest& request) {
    std::string guard_error;
    if (!admitOperation("vote request", guard_error)) {
        spdlog::error("{}", guard_error);
        VoteResponse response;
        response.term = current_term_;
        response.voter_id = config_.node_id;
        response.vote_granted = false;
        response.reason = guard_error;
        return response;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    VoteResponse response;
    response.term = current_term_;
    response.voter_id = config_.node_id;
    response.vote_granted = false;
    
    if (!log_.hasDurableJournal() || !log_.isPersistenceHealthy()) {
        spdlog::error("Raft rejected vote request because a healthy durable journal is required");
        return response;
    }

    const auto candidate = std::find(config_.cluster_members.begin(),
                                     config_.cluster_members.end(),
                                     request.candidate_id);
    if (request.candidate_id.empty() || request.candidate_id == config_.node_id ||
        candidate == config_.cluster_members.end() || request.term == 0) {
        spdlog::warn("Raft rejected vote request with an invalid peer identity or zero term");
        return response;
    }

    // If request term is older, reject
    if (request.term < current_term_) {
        return response;
    }
    
    // If request term is newer, update our term and become follower
    if (request.term > current_term_) {
        try {
            log_.persistHardState(request.term, {});
        } catch (const std::exception& error) {
            spdlog::error("Raft rejected vote request because hard state could not be persisted: {}",
                          error.what());
            return response;
        }
        current_term_ = request.term;
        voted_for_.clear();
        state_ = RaftNodeState::FOLLOWER;
        leader_id_.clear();
        response.term = current_term_;
    }

    if (apply_in_progress_ || local_failure_) {
        spdlog::warn("Raft vote rejected because follower apply is pending or local failure is latched");
        return response;
    }
    
    const auto last_log_index = log_.getLastLogIndex();
    const auto last_log_term = log_.getLastLogTerm();
    const bool candidate_log_is_current =
        request.last_log_term > last_log_term ||
        (request.last_log_term == last_log_term &&
         request.last_log_index >= last_log_index);
    if ((request.last_log_index == 0) != (request.last_log_term == 0) ||
        request.last_log_term > request.term) {
        spdlog::warn("Raft rejected vote request with a malformed log anchor");
        return response;
    }
    if (!candidate_log_is_current) {
        return response;
    }

    // Grant vote if:
    // 1. Haven't voted in this term, OR already voted for this candidate
    bool can_vote = voted_for_.empty() || voted_for_ == request.candidate_id;
    
    if (can_vote) {
        try {
            log_.persistHardState(current_term_.load(), request.candidate_id);
        } catch (const std::exception& error) {
            spdlog::error("Raft rejected vote because it could not be persisted: {}", error.what());
            response.term = current_term_.load();
            return response;
        }
        voted_for_ = request.candidate_id;
        response.vote_granted = true;
        resetElectionTimeout();  // Reset timeout when granting vote
    }
    
    return response;
}

void RaftState::receiveVote(
    const std::string& voter_id, bool granted, uint64_t election_term) {
    std::string guard_error;
    if (!admitOperation("vote response application", guard_error)) {
        spdlog::error("{}", guard_error);
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);

    if (state_ != RaftNodeState::CANDIDATE || apply_in_progress_ || local_failure_ ||
        current_term_.load() != election_term) {
        spdlog::debug("Ignoring Raft vote outside its candidate election term");
        return;
    }
    if (voter_id.empty() || voter_id == config_.node_id ||
        std::find(config_.cluster_members.begin(), config_.cluster_members.end(),
                  voter_id) == config_.cluster_members.end()) {
        spdlog::warn("Ignoring Raft vote from an invalid or local voter ID");
        return;
    }

    votes_received_[voter_id] = granted;

    if (hasQuorum()) {
        becomeLeaderLocked();
    }
}

/**
 * @brief Reset Election Timeout.
 * @details Calls: getRandomElectionTimeout(), std::chrono::steady_clock::now().
 */
void RaftState::resetElectionTimeout() {
    auto timeout = getRandomElectionTimeout();
    election_timeout_time_ = std::chrono::steady_clock::now() + timeout;
}

bool RaftState::isElectionTimeout() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    if (state_ == RaftNodeState::LEADER) {
        return false;  // Leaders don't have election timeouts
    }
    
    return std::chrono::steady_clock::now() >= election_timeout_time_;
}

/**
 * @brief Send Heartbeat.
 * @details Calls: lock(), std::chrono::steady_clock::now().
 */
void RaftState::sendHeartbeat() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    if (state_ != RaftNodeState::LEADER) {
        return;  // Only leaders send heartbeats
    }
    
    last_heartbeat_time_ = std::chrono::steady_clock::now();
    
    // In a real implementation, would send AppendEntries RPCs to all peers here
    // For now, this is handled by the caller
}

bool RaftState::shouldSendHeartbeat() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    if (state_ != RaftNodeState::LEADER) {
        return false;
    }
    
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - last_heartbeat_time_);
    
    return elapsed.count() >= config_.heartbeat_interval_ms;
}

RaftNodeState RaftState::getState() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return state_;
}

uint64_t RaftState::getCurrentTerm() const {
    return current_term_.load();
}

std::string RaftState::getLeaderId() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return leader_id_;
}

bool RaftState::isLeader() const {
    return getState() == RaftNodeState::LEADER;
}

bool RaftState::isFollower() const {
    return getState() == RaftNodeState::FOLLOWER;
}

bool RaftState::isCandidate() const {
    return getState() == RaftNodeState::CANDIDATE;
}

std::string RaftState::getNodeId() const {
    return config_.node_id;
}

std::vector<std::string> RaftState::getClusterMembers() const {
    return config_.cluster_members;
}

void RaftState::setClusterMembers(const std::vector<std::string>&) {
    throw std::logic_error(
        "Direct Raft voter replacement is unavailable without durable replicated reconfiguration");
}

size_t RaftState::getQuorumSize() const {
    return (config_.cluster_members.size() / 2) + 1;
}

std::string RaftState::getVotedFor() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return voted_for_;
}

size_t RaftState::getVotesReceived() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    
    size_t count = 0;
    for (const auto& vote : votes_received_) {
        if (vote.second) {
            count++;
        }
    }
    return count;
}

/**
 * @brief Handle Append Entries.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: lock(), clear(), resetElectionTimeout(), hasEntry(), getLastLogIndex(), getEntry(), has_value(), truncateFrom().
 */
AppendEntriesResponse RaftState::handleAppendEntries(const AppendEntriesRequest& request) {
    std::string guard_error;
    if (!admitOperation("AppendEntries receive", guard_error)) {
        spdlog::error("{}", guard_error);
        return AppendEntriesResponse(current_term_, false, 0);
    }
    std::lock_guard<std::mutex> apply_lock(committed_apply_mutex_);
    std::unique_lock<std::mutex> lock(state_mutex_);
    
    AppendEntriesResponse response;
    response.term = current_term_;
    response.success = false;
    response.match_index = 0;

    if (!log_.hasDurableJournal() || !log_.isPersistenceHealthy()) {
        spdlog::error("Raft rejected AppendEntries because a healthy durable journal is required");
        return response;
    }

    const auto leader = std::find(config_.cluster_members.begin(),
                                  config_.cluster_members.end(),
                                  request.leader_id);
    if (request.leader_id.empty() || request.leader_id == config_.node_id ||
        leader == config_.cluster_members.end() || request.term == 0) {
        spdlog::warn("Raft rejected AppendEntries with an invalid peer identity or zero term");
        return response;
    }
    
    // 1. Reply false if term < currentTerm
    if (request.term < current_term_) {
        return response;
    }
    
    // If RPC request or response contains term T > currentTerm:
    // set currentTerm = T, convert to follower
    if (request.term > current_term_) {
        try {
            log_.persistHardState(request.term, {});
        } catch (const std::exception& error) {
            spdlog::error("Raft rejected AppendEntries because hard state could not be persisted: {}",
                          error.what());
            return response;
        }
        current_term_ = request.term;
        voted_for_.clear();
        state_ = RaftNodeState::FOLLOWER;
        votes_received_.clear();
    }
    response.term = current_term_.load();

    if (local_failure_) {
        spdlog::error("Raft rejected AppendEntries because a local failure is latched");
        return response;
    }

    if ((request.prev_log_index == 0) != (request.prev_log_term == 0) ||
        request.prev_log_term > request.term) {
        spdlog::warn("Raft rejected AppendEntries with a malformed log anchor");
        return response;
    }

    uint64_t expected_index = request.prev_log_index;
    uint64_t previous_term = request.prev_log_term;
    for (const auto& entry : request.entries) {
        if (expected_index == std::numeric_limits<uint64_t>::max() ||
            entry.index != expected_index + 1 || entry.term == 0 ||
            entry.term < previous_term ||
            entry.term > request.term) {
            spdlog::warn("Raft rejected AppendEntries with malformed entry indices or terms");
            return response;
        }
        expected_index = entry.index;
        previous_term = entry.term;
    }
    
    // Valid leader, reset election timeout
    leader_id_ = request.leader_id;
    resetElectionTimeout();
    
    // If candidate or leader, step down
    if (state_ != RaftNodeState::FOLLOWER) {
        state_ = RaftNodeState::FOLLOWER;
    }
    
    // 2. Reply false if log doesn't contain an entry at prevLogIndex
    //    whose term matches prevLogTerm
    if (!log_.hasEntry(request.prev_log_index, request.prev_log_term)) {
        response.match_index = log_.getLastLogIndex();
        return response;
    }
    
    try {
        // 3. If an existing entry conflicts with a new one (same index but different terms),
        //    delete the existing entry and all that follow it
        for (const auto& entry : request.entries) {
            auto existing = log_.getEntry(entry.index);
            if (existing) {
                if (existing->term == entry.term) {
                    if (existing->command != entry.command ||
                        existing->timestamp_ns != entry.timestamp_ns) {
                        return response;
                    }
                    continue;
                }
                if (entry.index <= log_.getCommitIndex()) {
                    return response;
                }
                log_.truncateFrom(entry.index);
            }

            const auto last_index = log_.getLastLogIndex();
            if (last_index == std::numeric_limits<uint64_t>::max() ||
                entry.index != last_index + 1) {
                return response;
            }
            log_.append(entry);
        }
    
        const uint64_t match_index =
            request.entries.empty() ? request.prev_log_index : request.entries.back().index;
        if (request.leader_commit > log_.getCommitIndex()) {
            const uint64_t new_commit = std::min(request.leader_commit, match_index);
            log_.setCommitIndex(new_commit);
        }
    } catch (const std::exception& error) {
        spdlog::error("Raft rejected AppendEntries because durable log update failed: {}",
                      error.what());
        return response;
    }

    response.match_index =
        request.entries.empty() ? request.prev_log_index : request.entries.back().index;
    const auto apply_committed_entries = committed_entries_callback_;
    apply_in_progress_ = static_cast<bool>(apply_committed_entries);
    lock.unlock();

    bool applied = true;
    bool application_guard_blocked = false;
    if (apply_committed_entries) {
        std::string apply_error;
        if (!admitOperation("committed-entry application", apply_error)) {
            spdlog::error(
                "Raft follower withheld AppendEntries acknowledgement: {}",
                apply_error);
            applied = false;
            application_guard_blocked = true;
        } else
        try {
            if (!apply_committed_entries(log_, apply_error)) {
                spdlog::error(
                    "Raft follower withheld AppendEntries acknowledgement because committed "
                    "application failed: {}",
                    apply_error.empty() ? "callback reported failure without a diagnostic"
                                        : apply_error);
                applied = false;
            }
        } catch (const std::exception& error) {
            spdlog::error(
                "Raft follower withheld AppendEntries acknowledgement after committed "
                "application threw: {}",
                error.what());
            applied = false;
        } catch (...) {
            spdlog::error(
                "Raft follower withheld AppendEntries acknowledgement after committed "
                "application threw an unknown exception");
            applied = false;
        }
    }

    lock.lock();
    apply_in_progress_ = false;
    if (!applied) {
        if (!application_guard_blocked) {
            local_failure_ = true;
        }
        state_ = RaftNodeState::FOLLOWER;
        leader_id_.clear();
        votes_received_.clear();
        response.term = current_term_.load();
        return response;
    }
    if (local_failure_) {
        response.term = current_term_.load();
        return response;
    }
    response.success = true;
    response.term = current_term_.load();
    
    return response;
}

void RaftState::setCommittedEntriesCallback(
    CommittedEntriesCallback callback) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    committed_entries_callback_ = std::move(callback);
}

bool RaftState::hasLocalBlock() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return apply_in_progress_ || local_failure_;
}

void RaftState::latchLocalFailure() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    local_failure_ = true;
    state_ = RaftNodeState::FOLLOWER;
    leader_id_.clear();
    votes_received_.clear();
}

bool RaftState::installSnapshotFromLeader(
    const std::string& leader_id,
    uint64_t leader_term,
    uint64_t snapshot_index,
    uint64_t snapshot_term) {
    std::string guard_error;
    if (!admitOperation("snapshot install", guard_error)) {
        spdlog::error("{}", guard_error);
        return false;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);

    if (apply_in_progress_ || local_failure_ ||
        !log_.hasDurableJournal() || !log_.isPersistenceHealthy()) {
        return false;
    }
    if (leader_id.empty() || leader_id == config_.node_id ||
        std::find(config_.cluster_members.begin(),
                  config_.cluster_members.end(),
                  leader_id) == config_.cluster_members.end() ||
        snapshot_index == 0 || snapshot_term == 0 || snapshot_term > leader_term ||
        leader_term < current_term_ || snapshot_index < snapshot_index_ ||
        (snapshot_index == snapshot_index_ &&
         snapshot_term != snapshot_term_)) {
        return false;
    }
    const std::string installed_vote =
        leader_term > current_term_ ? std::string{} : voted_for_;
    log_.installSnapshotWithHardState(
        snapshot_index, snapshot_term, leader_term, installed_vote);

    snapshot_index_ = snapshot_index;
    snapshot_term_ = snapshot_term;
    current_term_ = leader_term;
    voted_for_ = installed_vote;
    state_ = RaftNodeState::FOLLOWER;
    leader_id_ = leader_id;
    votes_received_.clear();
    resetElectionTimeout();
    return true;
}

/**
 * @brief Get Log.
 * @return Return value.
 * @details Implements getLog without additional internal calls.
 */
const RaftLog& RaftState::getLog() const {
    return log_;
}

/**
 * @brief Get Random Election Timeout.
 * @return Return value.
 * @details Calls: dist(), std::chrono::milliseconds().
 */
std::chrono::milliseconds RaftState::getRandomElectionTimeout() {
    std::uniform_int_distribution<uint32_t> dist(
        config_.election_timeout_min_ms,
        config_.election_timeout_max_ms);
    return std::chrono::milliseconds(dist(rng_));
}

bool RaftState::hasQuorum() const {
    std::set<std::string> granted_voters;
    for (const auto& vote : votes_received_) {
        if (vote.second) {
            granted_voters.insert(vote.first);
        }
    }
    return hasQuorum(granted_voters);
}

bool RaftState::hasQuorum(const std::set<std::string>& voter_ids) const {
    const themis::sharding::RaftConfiguration membership(
        std::set<std::string>(
            config_.cluster_members.begin(), config_.cluster_members.end()));
    return membership.hasQuorum(voter_ids);
}

void RaftState::compactLogForSnapshot(uint64_t index, uint64_t term) {
    std::string guard_error;
    if (!admitOperation("snapshot log compaction", guard_error)) {
        throw std::runtime_error(guard_error);
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (apply_in_progress_ || local_failure_) {
        throw std::runtime_error("Raft snapshot compaction blocked by pending apply or local failure");
    }
    if (index == 0 || index > log_.getCommitIndex()) {
        throw std::runtime_error("Raft snapshot boundary must reference a committed entry");
    }

    const auto current_snapshot_index = log_.getSnapshotIndex();
    const auto current_snapshot_term = log_.getSnapshotTerm();
    if (index < current_snapshot_index) {
        throw std::runtime_error("Raft snapshot boundary cannot regress");
    }
    if (index == current_snapshot_index) {
        if (term != current_snapshot_term) {
            throw std::runtime_error("Raft snapshot term conflicts with the current anchor");
        }
    } else {
        const auto entry = log_.getEntry(index);
        if (!entry || entry->term != term) {
            throw std::runtime_error("Raft snapshot boundary does not match the retained log");
        }
    }

    log_.compactUpTo(index, term);
    if (log_.getSnapshotIndex() != index || log_.getSnapshotTerm() != term) {
        throw std::runtime_error("Raft log did not advance to the requested snapshot boundary");
    }
    snapshot_index_ = index;
    snapshot_term_ = term;
}

/**
 * @brief Set Snapshot Meta.
 * @param[in] index Input parameter.
 * @param[in] term Input parameter.
 * @details Calls: lock().
 */
void RaftState::setSnapshotMeta(uint64_t index, uint64_t term) {
    std::string guard_error;
    if (!admitOperation("snapshot metadata update", guard_error)) {
        throw std::runtime_error(guard_error);
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (apply_in_progress_ || local_failure_) {
        throw std::runtime_error("Raft snapshot metadata update blocked by pending apply or local failure");
    }
    log_.setSnapshotMeta(index, term);
    snapshot_index_ = index;
    snapshot_term_  = term;
}

uint64_t RaftState::getSnapshotIndex() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return snapshot_index_;
}

uint64_t RaftState::getSnapshotTerm() const {
    /**
     * @brief Lock.
     * @param[in] state_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(state_mutex_);
    return snapshot_term_;
}

}  // namespace sharding
}  // namespace themisdb
