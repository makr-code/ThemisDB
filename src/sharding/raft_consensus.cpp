/**
 * @file raft_consensus.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/raft_consensus.h"
#include "utils/logger.h"
#include <algorithm>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

namespace themisdb {
namespace sharding {

namespace {

struct VoterHealthCount {
    std::set<std::string> healthy_voters;
    bool local_present = false;
};

bool prefixesOverlap(const std::string& left, const std::string& right) {
    return left.starts_with(right) || right.starts_with(left);
}

void validateNonOverlappingPrefixes(
    const std::vector<std::string>& prefixes, const char* description) {
    for (size_t i = 0; i < prefixes.size(); ++i) {
        if (prefixes[i].empty()) {
            throw std::invalid_argument(
                std::string(description) + " cannot contain an empty prefix");
        }
        for (size_t j = 0; j < i; ++j) {
            if (prefixesOverlap(prefixes[i], prefixes[j])) {
                throw std::invalid_argument(
                    std::string(description) + " contains duplicate or overlapping prefixes");
            }
        }
    }
}

// The caller holds replica_mutex_. RaftState validates membership at construction.
VoterHealthCount countVoterHealth(
    const std::vector<std::string>& members,
    const std::string& local_id,
    const std::map<std::string, ReplicaState>& replicas,
    PartitionStatus* status) {
    VoterHealthCount count;
    for (const auto& member : members) {
        if (!local_id.empty() && member == local_id) {
            count.local_present = true;
            count.healthy_voters.insert(member);
            continue;
        }
        const auto replica = replicas.find(member);
        const bool reachable = replica != replicas.end() &&
            (replica->second.health == ReplicaHealth::HEALTHY ||
             replica->second.health == ReplicaHealth::DEGRADED);
        if (reachable) {
            count.healthy_voters.insert(member);
            if (status) {
                status->reachable_nodes.push_back(member);
            }
        } else if (status) {
            status->unreachable_nodes.push_back(member);
        }
    }
    return count;
}

} // namespace

RaftConsensus::RaftConsensus(const Config& config)
    : config_(config), raft_state_(config.raft_config) {
    validateNonOverlappingPrefixes(
        config_.delegated_command_prefixes, "delegated command prefixes");
    delegated_command_prefixes_ = config_.delegated_command_prefixes;
    initializeReplicaStates();
    partition_status_.is_partitioned = false;
    partition_status_.has_quorum = true;
}

RaftConsensus::~RaftConsensus() {
    stop();
}

RaftConsensus::InFlightProposalGuard::~InFlightProposalGuard() {
    if (active_) {
        owner_.finishProposal();
    }
}

bool RaftConsensus::beginProposal() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (!proposals_enabled_) {
        return false;
    }
    ++in_flight_proposals_;
    return true;
}

void RaftConsensus::finishProposal() {
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        --in_flight_proposals_;
    }
    lifecycle_cv_.notify_all();
}

/**
 * @brief Start.
 * @details Enables proposals and starts background worker threads.
 */
void RaftConsensus::start() {
    std::lock_guard<std::mutex> operation_lock(lifecycle_operation_mutex_);
    if (running_.load()) {
        return;  // Already running
    }
    std::string guard_error;
    if (!admitOperation("consensus startup", guard_error)) {
        throw std::runtime_error(guard_error);
    }

    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        proposals_enabled_ = true;
        running_.store(true);
    }

    try {
        heartbeat_thread_ = std::thread(&RaftConsensus::heartbeatLoop, this);
        election_thread_ = std::thread(&RaftConsensus::electionLoop, this);
        if (config_.enable_partition_detection) {
            partition_detector_thread_ =
                std::thread(&RaftConsensus::partitionDetectionLoop, this);
        }
    } catch (...) {
        {
            std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
            proposals_enabled_ = false;
            running_.store(false);
        }
        cv_.notify_all();
        if (heartbeat_thread_.joinable()) {
            heartbeat_thread_.join();
        }
        if (election_thread_.joinable()) {
            election_thread_.join();
        }
        if (partition_detector_thread_.joinable()) {
            partition_detector_thread_.join();
        }
        std::unique_lock<std::mutex> lifecycle_lock(lifecycle_mutex_);
        lifecycle_cv_.wait(lifecycle_lock, [this] {
            return in_flight_proposals_ == 0;
        });
        throw;
    }
}

/**
 * @brief Stop.
 * @details Fences new proposals, then blocks until workers and admitted
 *          proposals have drained.
 */
void RaftConsensus::stop() {
    std::lock_guard<std::mutex> operation_lock(lifecycle_operation_mutex_);
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        proposals_enabled_ = false;
        running_.store(false);
    }

    cv_.notify_all();

    // Do not detach: each worker owns a raw reference to this consensus object.
    if (heartbeat_thread_.joinable()) {
        heartbeat_thread_.join();
    }
    if (election_thread_.joinable()) {
        election_thread_.join();
    }
    if (partition_detector_thread_.joinable()) {
        partition_detector_thread_.join();
    }

    std::unique_lock<std::mutex> lifecycle_lock(lifecycle_mutex_);
    lifecycle_cv_.wait(lifecycle_lock, [this] {
        return in_flight_proposals_ == 0;
    });
}

/**
 * @brief Propose.
 * @param[in] command Input parameter.
 * @return Return value.
 * @details Delegates to proposeWithIndex() and resolves the future synchronously.
 */
std::future<bool> RaftConsensus::propose(const std::string& command) {
    std::promise<bool> promise;
    auto future = promise.get_future();
    InFlightProposalGuard proposal_guard(*this);
    if (!beginProposal()) {
        promise.set_value(false);
        return future;
    }
    proposal_guard.activate();
    promise.set_value(proposeWithIndexAdmitted(command).has_value());
    return future;
}

std::optional<uint64_t> RaftConsensus::proposeWithIndex(const std::string& command) {
    InFlightProposalGuard proposal_guard(*this);
    if (!beginProposal()) {
        return std::nullopt;
    }
    proposal_guard.activate();
    return proposeWithIndexAdmitted(command);
}

std::optional<uint64_t> RaftConsensus::proposeWithIndexAdmitted(
    const std::string& command) {
    std::string guard_error;
    if (!admitOperation("local proposal", guard_error)) {
        THEMIS_ERROR("[RaftConsensus] {}", guard_error);
        return std::nullopt;
    }
    ReplicationCallback cb;
    AppendEntriesRequest request;
    LogEntry captured_entry;
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        if (!proposals_enabled_) {
            return std::nullopt;
        }
        // Lock order is lifecycle_mutex_ then replica_mutex_ when both are held.
        std::lock_guard<std::mutex> lock(replica_mutex_);
        if (isReadOnly()) {
            return std::nullopt;
        }
        cb = replication_callback_;
        if (raft_state_.getClusterMembers().size() > 1 && !cb) {
            return std::nullopt;
        }

        try {
            auto proposal = raft_state_.appendProposalIfLeader(command);
            if (!proposal) {
                return std::nullopt;
            }
            request = std::move(*proposal);
            captured_entry = request.entries.back();
        } catch (const std::exception& error) {
            THEMIS_ERROR("[RaftConsensus] durable append failed: {}", error.what());
            latchLocalFailureLocked();
            return std::nullopt;
        }
    }

    std::set<std::string> acknowledgements{raft_state_.getNodeId()};

    if (cb) {
        for (const auto& member : raft_state_.getClusterMembers()) {
            if (member == raft_state_.getNodeId()) {
                continue;  // Skip self
            }

            if (!installSnapshotIfRequired(member, request.term)) {
                updateReplicaHealth(member, false);
                continue;
            }

            AppendEntriesRequest peer_request;
            try {
                peer_request = buildReplicationRequest(
                    member, captured_entry.index,
                    raft_state_.getLog().getCommitIndex(),
                    request.term);
            } catch (const std::exception& error) {
                THEMIS_WARN("[RaftConsensus] cannot build replication batch for {}: {}",
                            member, error.what());
                updateReplicaHealth(member, false);
                continue;
            }

            const auto response = replicateToFollower(member, peer_request, cb);
            if (response.term > request.term) {
                return std::nullopt;
            }
            // replicateToFollower returns only the prefix verified by this batch.
            if (response.term == request.term && response.success &&
                response.match_index >= captured_entry.index) {
                acknowledgements.insert(member);
                if (raft_state_.hasQuorum(acknowledgements)) {
                    break;
                }
            }
        }
    }

    if (!raft_state_.hasQuorum(acknowledgements)) {
        THEMIS_WARN("[RaftConsensus] proposal {} did not reach quorum", captured_entry.index);
        return std::nullopt;
    }

    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        std::lock_guard<std::mutex> lock(replica_mutex_);
        if (!admitOperation("local proposal commit", guard_error)) {
            THEMIS_ERROR("[RaftConsensus] {}", guard_error);
            return std::nullopt;
        }
        if (failure_read_only_.load()) {
            return std::nullopt;
        }
        try {
            if (!raft_state_.commitProposalIfLeader(captured_entry)) {
                THEMIS_WARN("[RaftConsensus] proposal {} lost leadership or its log entry",
                            captured_entry.index);
                return std::nullopt;
            }
        } catch (const std::exception& error) {
            THEMIS_ERROR("[RaftConsensus] durable commit update failed: {}", error.what());
            latchLocalFailureLocked();
            return std::nullopt;
        }
    }

    std::string apply_error;
    if (!dispatchCommittedEntries(raft_state_.getLog(), apply_error)) {
        THEMIS_ERROR(
            "[RaftConsensus] proposal {} committed but local application failed: {}",
            captured_entry.index, apply_error);
        latchLocalFailure();
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::lock_guard<std::mutex> lock(replica_mutex_);
    return failure_read_only_.load() || raft_state_.hasLocalBlock()
        ? std::nullopt
        : std::optional<uint64_t>{captured_entry.index};
}

bool RaftConsensus::dispatchCommittedEntries(
    const RaftLog& log, std::string& error) {
    error.clear();
    if (!admitOperation("committed-entry dispatch", error)) {
        return false;
    }
    CommittedEntriesCallback primary;
    std::vector<std::pair<std::string, RegisteredCommittedEntriesConsumer>> consumers;
    std::vector<std::string> delegated_prefixes;
    {
        std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
        primary = committed_entries_callback_;
        delegated_prefixes = delegated_command_prefixes_;
        consumers.reserve(committed_entry_consumers_.size());
        for (const auto& consumer : committed_entry_consumers_) {
            consumers.emplace_back(consumer.first, consumer.second);
        }
    }

    if (!delegated_prefixes.empty()) {
        const auto commit_index = log.getCommitIndexChecked();
        if (!commit_index) {
            error = "unable to read commit index while validating delegated commands";
            return false;
        }
        const uint64_t snapshot_index = log.getSnapshotIndex();
        const uint64_t snapshot_term = log.getSnapshotTerm();
        if (snapshot_index != 0 &&
            !consumers.empty()) {
            std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
            if (!restored_consumer_snapshot_boundary_ ||
                restored_consumer_snapshot_boundary_->first != snapshot_index ||
                restored_consumer_snapshot_boundary_->second != snapshot_term) {
                error = "named consumer snapshot restoration is not complete for "
                        "the installed Raft boundary";
                return false;
            }
        }
        if (*commit_index < snapshot_index) {
            error = "Raft commit index is behind the installed snapshot boundary";
            return false;
        }

        if (snapshot_index < std::numeric_limits<uint64_t>::max()) {
            for (uint64_t index = snapshot_index + 1;
             index <= *commit_index; ++index) {
            const auto entry = log.getEntry(index);
            if (!entry || entry->index != index) {
                error = "committed entry is unavailable while validating delegated commands";
                return false;
                }
            for (const auto& prefix : delegated_prefixes) {
                if (!entry->command.starts_with(prefix)) {
                    continue;
                }
                const bool has_owner = std::any_of(
                    consumers.begin(), consumers.end(),
                    [&](const auto& consumer) {
                        return std::find(
                                   consumer.second.command_prefixes.begin(),
                                   consumer.second.command_prefixes.end(),
                                   prefix) != consumer.second.command_prefixes.end();
                    });
                if (!has_owner) {
                    error = "committed command at index " +
                        std::to_string(index) + " uses delegated prefix '" +
                        prefix + "' with no registered consumer";
                    return false;
                }
            }
            if (index == std::numeric_limits<uint64_t>::max()) {
                break;
            }
            }
        }
    }

    const auto invoke = [this, &log, &error](
                            const CommittedEntriesCallback& callback,
                            const std::string& name) {
        if (!admitOperation("committed-entry consumer application", error)) {
            return false;
        }
        std::string cause;
        try {
            if (callback(log, cause)) {
                return true;
            }
            if (cause.empty()) {
                cause = "callback reported failure without a diagnostic";
            }
        } catch (const std::exception& exception) {
            cause = exception.what();
        } catch (...) {
            cause = "callback threw an unknown exception";
        }
        error = name + ": " + cause;
        return false;
    };

    if (primary && !invoke(primary, "primary committed-entry callback")) {
        return false;
    }
    for (const auto& consumer : consumers) {
        if (!invoke(consumer.second.callback,
                    "committed-entry consumer '" + consumer.first + "'")) {
            return false;
        }
    }
    return true;
}

bool RaftConsensus::addCommittedEntriesConsumer(
    CommittedEntriesConsumer consumer) {
    const auto is_alphanumeric = [](char value) {
        return (value >= 'a' && value <= 'z') ||
               (value >= 'A' && value <= 'Z') ||
               (value >= '0' && value <= '9');
    };
    if (consumer.name.empty() || !is_alphanumeric(consumer.name.front()) ||
        !std::all_of(consumer.name.begin(), consumer.name.end(), [&](char value) {
            return is_alphanumeric(value) || value == '.' ||
                   value == '_' || value == '-';
        }) || !consumer.callback || consumer.command_prefixes.empty() ||
        consumer.snapshot_extension_name.empty() ||
        consumer.snapshot_extension_name.size() > 128 ||
        !consumer.capture_snapshot || !consumer.restore_snapshot) {
        throw std::invalid_argument(
            "committed-entry consumer requires valid apply and snapshot contracts");
    }
    validateNonOverlappingPrefixes(
        consumer.command_prefixes, "committed-entry consumer prefixes");

    std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
    if (committed_entry_consumers_.contains(consumer.name)) {
        return false;
    }
    for (const auto& prefix : consumer.command_prefixes) {
        if (std::find(delegated_command_prefixes_.begin(),
                      delegated_command_prefixes_.end(), prefix) ==
            delegated_command_prefixes_.end()) {
            throw std::invalid_argument(
                "consumer prefix is not reserved as a delegated command prefix");
        }
    }
    for (const auto& existing : committed_entry_consumers_) {
        if (existing.second.snapshot_extension_name ==
            consumer.snapshot_extension_name) {
            throw std::invalid_argument(
                "committed-entry consumer snapshot extension names must be unique");
        }
        for (const auto& prefix : consumer.command_prefixes) {
            for (const auto& existing_prefix : existing.second.command_prefixes) {
                if (prefixesOverlap(prefix, existing_prefix)) {
                    throw std::invalid_argument(
                        "committed-entry consumer prefixes overlap");
                }
            }
        }
    }
    const auto inserted = committed_entry_consumers_.emplace(
        consumer.name,
        RegisteredCommittedEntriesConsumer{
            std::move(consumer.command_prefixes),
            std::move(consumer.callback),
            std::move(consumer.snapshot_extension_name),
            std::move(consumer.capture_snapshot),
            std::move(consumer.restore_snapshot)}).second;
    if (inserted) {
        restored_consumer_snapshot_boundary_.reset();
        refreshCommittedCallbackBridgeLocked();
    }
    return inserted;
}

RaftSnapshotExtensions
RaftConsensus::captureCommittedEntryConsumerSnapshotExtensions(
    uint64_t snapshot_index, uint64_t snapshot_term) const {
    const auto& log = raft_state_.getLog();
    const auto committed_index = log.getCommitIndexChecked();
    if (snapshot_index == 0 || !committed_index ||
        snapshot_index > *committed_index) {
        throw std::invalid_argument(
            "consumer snapshot boundary must be a positive committed Raft index");
    }
    const auto current_snapshot_index = log.getSnapshotIndex();
    const auto current_snapshot_term = log.getSnapshotTerm();
    if (snapshot_index == current_snapshot_index) {
        if (snapshot_term != current_snapshot_term) {
            throw std::runtime_error(
                "consumer snapshot term does not match the installed Raft anchor");
        }
    } else {
        const auto boundary = log.getEntry(snapshot_index);
        if (!boundary || boundary->index != snapshot_index ||
            boundary->term != snapshot_term) {
            throw std::runtime_error(
                "consumer snapshot boundary does not match the committed Raft log");
        }
    }

    std::vector<std::pair<std::string, RegisteredCommittedEntriesConsumer>>
        consumers;
    {
        std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
        consumers.reserve(committed_entry_consumers_.size());
        for (const auto& consumer : committed_entry_consumers_) {
            consumers.emplace_back(consumer.first, consumer.second);
        }
    }

    RaftSnapshotExtensions extensions;
    for (const auto& consumer_entry : consumers) {
        const auto& consumer = consumer_entry.second;
        auto data = consumer.capture_snapshot(snapshot_index, snapshot_term);
        if (!extensions.emplace(consumer.snapshot_extension_name,
                                std::move(data)).second) {
            throw std::runtime_error(
                "duplicate committed-entry consumer snapshot extension name");
        }
        const auto current_commit = log.getCommitIndexChecked();
        if (!current_commit || *current_commit < snapshot_index) {
            throw std::runtime_error(
                "consumer snapshot boundary ceased to be committed during capture");
        }
    }
    const auto final_commit = log.getCommitIndexChecked();
    const auto final_anchor_index = log.getSnapshotIndex();
    const auto final_anchor_term = log.getSnapshotTerm();
    const auto final_entry = snapshot_index == final_anchor_index
        ? std::optional<LogEntry>{}
        : log.getEntry(snapshot_index);
    const bool boundary_still_matches =
        final_commit && *final_commit >= snapshot_index &&
        ((snapshot_index == final_anchor_index &&
          snapshot_term == final_anchor_term) ||
         (final_entry && final_entry->index == snapshot_index &&
          final_entry->term == snapshot_term));
    if (!boundary_still_matches) {
        throw std::runtime_error(
            "consumer snapshot boundary changed during extension capture");
    }
    return extensions;
}

RaftSnapshot RaftConsensus::restoreCommittedEntryConsumerSnapshot(
    const RaftSnapshotManager& snapshot_manager) {
    const auto& log = raft_state_.getLog();
    const auto anchor_index = log.getSnapshotIndex();
    const auto anchor_term = log.getSnapshotTerm();
    if (anchor_index == 0 || log.getCommitIndex() < anchor_index) {
        throw std::runtime_error(
            "consumer snapshot restoration requires a nonzero committed Raft anchor");
    }
    auto snapshot = snapshot_manager.loadSnapshot(anchor_index);
    if (!snapshot ||
        snapshot->snapshot_index != anchor_index ||
        snapshot->snapshot_term != anchor_term) {
        throw std::runtime_error(
            "persisted consumer snapshot does not match the installed Raft anchor");
    }

    std::vector<std::pair<std::string, RegisteredCommittedEntriesConsumer>>
        consumers;
    {
        std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
        restored_consumer_snapshot_boundary_.reset();
        consumers.reserve(committed_entry_consumers_.size());
        for (const auto& consumer : committed_entry_consumers_) {
            consumers.emplace_back(consumer.first, consumer.second);
        }
    }

    for (const auto& [consumer_name, consumer] : consumers) {
        if (!snapshot->extensions.contains(consumer.snapshot_extension_name)) {
            throw std::runtime_error(
                "Raft snapshot is missing consumer extension '" +
                consumer.snapshot_extension_name + "' for '" + consumer_name + "'");
        }
    }

    for (const auto& [consumer_name, consumer] : consumers) {
        const auto extension =
            snapshot->extensions.find(consumer.snapshot_extension_name);
        try {
            consumer.restore_snapshot(*snapshot, extension->second);
        } catch (const std::exception& error) {
            throw std::runtime_error(
                "consumer snapshot restore failed for '" + consumer_name +
                "': " + error.what());
        } catch (...) {
            throw std::runtime_error(
                "consumer snapshot restore failed for '" + consumer_name +
                "' with an unknown exception");
        }
    }
    {
        std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
        restored_consumer_snapshot_boundary_ =
            std::make_pair(snapshot->snapshot_index, snapshot->snapshot_term);
    }
    return std::move(*snapshot);
}

bool RaftConsensus::removeCommittedEntriesConsumer(const std::string& name) {
    std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
    const bool removed = committed_entry_consumers_.erase(name) != 0;
    if (removed) {
        refreshCommittedCallbackBridgeLocked();
    }
    return removed;
}

bool RaftConsensus::replayCommittedEntries(std::string& error) {
    return dispatchCommittedEntries(raft_state_.getLog(), error);
}

void RaftConsensus::setCommittedEntriesCallback(
    CommittedEntriesCallback callback) {
    std::lock_guard<std::mutex> lock(committed_callbacks_mutex_);
    committed_entries_callback_ = std::move(callback);
    refreshCommittedCallbackBridgeLocked();
}

void RaftConsensus::setOperationGuard(OperationGuard guard) {
    raft_state_.setOperationGuard(std::move(guard));
}

bool RaftConsensus::admitOperation(
    std::string_view operation, std::string& error) const {
    return raft_state_.admitOperation(operation, error);
}

void RaftConsensus::refreshCommittedCallbackBridgeLocked() {
    if (!committed_entries_callback_ && committed_entry_consumers_.empty() &&
        delegated_command_prefixes_.empty()) {
        raft_state_.setCommittedEntriesCallback({});
        return;
    }
    raft_state_.setCommittedEntriesCallback(
        [this](const RaftLog& log, std::string& error) {
            return dispatchCommittedEntries(log, error);
        });
}

bool RaftConsensus::isLeader() const {
    return raft_state_.isLeader();
}

bool RaftConsensus::hasQuorum() const {
    return checkQuorum();
}

PartitionStatus RaftConsensus::getPartitionStatus() const {
    /**
     * @brief Lock.
     * @param[in] partition_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(partition_mutex_);
    return partition_status_;
}

bool RaftConsensus::isReadOnly() const {
    return failure_read_only_.load() || read_only_mode_.load() ||
           raft_state_.hasLocalBlock();
}

void RaftConsensus::latchLocalFailureLocked() {
    raft_state_.latchLocalFailure();
    failure_read_only_.store(true);
}

void RaftConsensus::latchLocalFailure() {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    latchLocalFailureLocked();
}

std::string RaftConsensus::getLeaderId() const {
    return raft_state_.getLeaderId();
}

uint64_t RaftConsensus::getCurrentTerm() const {
    return raft_state_.getCurrentTerm();
}

std::vector<ReplicaState> RaftConsensus::getReplicaStates() const {
    /**
     * @brief Lock.
     * @param[in] replica_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(replica_mutex_);
    std::vector<ReplicaState> states = {};

    states.reserve(replica_states_.size());
    for (const auto& pair : replica_states_) {
        states.push_back(pair.second);
    }
    return states;
}

/**
 * @brief Set Replication Callback.
 * @param[in] callback Input parameter.
 * @details Calls: lock(), std::move().
 */
void RaftConsensus::setReplicationCallback(ReplicationCallback callback) {
    // RAFT-2: Protect the write side under the same mutex used by propose()
    // to read the callback, preventing a data race on std::function.
    std::lock_guard<std::mutex> lock(replica_mutex_);
    replication_callback_ = std::move(callback);
}

void RaftConsensus::setSnapshotInstallCallback(
    SnapshotInstallCallback callback) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    snapshot_install_callback_ = std::move(callback);
}

void RaftConsensus::setVoteRequestCallback(VoteRequestCallback callback) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    vote_request_callback_ = std::move(callback);
}

/**
 * @brief Set Heartbeat Callback.
 * @param[in] callback Input parameter.
 * @details Calls: lock().
 */
void RaftConsensus::setHeartbeatCallback(HeartbeatCallback callback) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    heartbeat_callback_ = callback;
}

void RaftConsensus::receiveHeartbeat(const Heartbeat& heartbeat) {
    std::string guard_error;
    if (!admitOperation("heartbeat receive", guard_error)) {
        THEMIS_ERROR("[RaftConsensus] {}", guard_error);
        return;
    }
    try {
        if (raft_state_.acceptPeerHeartbeat(heartbeat.leader_id, heartbeat.term)) {
            read_only_mode_.store(false);
        } else {
            THEMIS_WARN("[RaftConsensus] rejected heartbeat from invalid member, zero or stale term, or unavailable journal");
        }
    } catch (const std::exception& error) {
        THEMIS_ERROR("[RaftConsensus] failed to persist heartbeat term: {}", error.what());
        latchLocalFailure();
    }
}

/**
 * @brief Receive Append Entries Response.
 * @param[in] node_id Identifier of the node.
 * @param[in] response Input parameter.
 * @details Rejects unknown peers, persists higher terms before stepping down, and
 *          advances replica progress only for current-term successful responses.
 */
void RaftConsensus::receiveAppendEntriesResponse(const std::string& node_id,
                                                 const AppendEntriesResponse& response) {
    std::string guard_error;
    if (!admitOperation("AppendEntries response handling", guard_error)) {
        THEMIS_ERROR("[RaftConsensus] {}", guard_error);
        return;
    }
    const auto members = raft_state_.getClusterMembers();
    if (node_id.empty() || node_id == raft_state_.getNodeId() ||
        std::find(members.begin(), members.end(), node_id) == members.end()) {
        THEMIS_WARN("[RaftConsensus] rejected AppendEntries response from non-member peer");
        return;
    }

    {
        std::lock_guard<std::mutex> lock(replica_mutex_);
        const auto it = replica_states_.find(node_id);
        if (it == replica_states_.end()) {
            return;
        }
        it->second.last_contact = std::chrono::steady_clock::now();
    }

    try {
        if (raft_state_.observeHigherPeerTerm(node_id, response.term)) {
            return;
        }
    } catch (const std::exception& error) {
        THEMIS_ERROR("[RaftConsensus] failed to persist higher AppendEntries response term {}: {}",
                     response.term, error.what());
        latchLocalFailure();
        return;
    }

    std::lock_guard<std::mutex> lock(replica_mutex_);
    auto it = replica_states_.find(node_id);
    if (it == replica_states_.end()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (response.term != raft_state_.getCurrentTerm() || !response.success) {
        if (response.term == raft_state_.getCurrentTerm() && !response.success) {
            const uint64_t decremented =
                it->second.next_index > 1 ? it->second.next_index - 1 : 1;
            const uint64_t follower_next =
                response.match_index == std::numeric_limits<uint64_t>::max()
                    ? response.match_index
                    : response.match_index + 1;
            it->second.next_index = std::max<uint64_t>(
                1, std::min(decremented, follower_next));
        }
        updateReplicaHealthLocked(it->second, false, now);
        return;
    }

    it->second.match_index = std::max(it->second.match_index, response.match_index);
    const auto next_index = response.match_index == std::numeric_limits<uint64_t>::max()
        ? response.match_index
        : response.match_index + 1;
    it->second.next_index = std::max(it->second.next_index, next_index);
    updateReplicaHealthLocked(it->second, true, now);
}

/**
 * @brief Heartbeat Loop.
 * @details Calls: isLeader(), sendHeartbeats(), lock(), wait_for(), std::chrono::milliseconds().
 */
void RaftConsensus::heartbeatLoop() {
    while (running_) {
        if (isLeader()) {
            sendHeartbeats();
        }
        
        std::unique_lock<std::mutex> lock(cv_mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(config_.raft_config.heartbeat_interval_ms),
                    [this] { return !running_; });
    }
}

/**
 * @brief Election Loop.
 * @details Calls: isFollower(), isCandidate(), isElectionTimeout(), isReadOnly(), startElection(), lock(), wait_for(), std::chrono::milliseconds().
 */
void RaftConsensus::electionLoop() {
    while (running_) {
        if ((raft_state_.isFollower() || raft_state_.isCandidate()) &&
            raft_state_.isElectionTimeout()) {
            if (!isReadOnly()) {  // Don't start election if in minority partition
                std::string guard_error;
                if (!admitOperation("local election start", guard_error)) {
                    THEMIS_ERROR("[RaftConsensus] {}", guard_error);
                    std::unique_lock<std::mutex> wait_lock(cv_mutex_);
                    cv_.wait_for(
                        wait_lock, std::chrono::milliseconds(50),
                        [this] { return !running_; });
                    continue;
                }
                bool election_started = false;
                const auto members = raft_state_.getClusterMembers();
                const bool requires_durable_journal = members.size() > 1;
                if (requires_durable_journal &&
                    (config_.raft_config.persistence_path.empty() ||
                     !raft_state_.getLog().isPersistenceHealthy())) {
                    THEMIS_ERROR("[RaftConsensus] refusing multi-node election without a healthy durable journal");
                    latchLocalFailure();
                } else {
                    try {
                        raft_state_.startElection();
                        election_started = true;
                    } catch (const std::exception& error) {
                        THEMIS_ERROR("[RaftConsensus] failed to persist election state: {}",
                                     error.what());
                        latchLocalFailure();
                    }
                }

                if (election_started) {
                    VoteRequestCallback vote_callback;
                    {
                        std::lock_guard<std::mutex> lock(replica_mutex_);
                        vote_callback = vote_request_callback_;
                    }

                    if (vote_callback) {
                        VoteRequest request;
                        request.candidate_id = raft_state_.getNodeId();
                        request.term = raft_state_.getCurrentTerm();
                        request.last_log_index = raft_state_.getLog().getLastLogIndex();
                        request.last_log_term = raft_state_.getLog().getLastLogTerm();

                        for (const auto& member : raft_state_.getClusterMembers()) {
                            if (member == request.candidate_id) {
                                continue;
                            }
                            if (!running_ || !raft_state_.isCandidate() ||
                                raft_state_.getCurrentTerm() != request.term) {
                                break;
                            }

                            try {
                                std::string guard_error;
                                if (!admitOperation(
                                        "vote request publication", guard_error)) {
                                    THEMIS_ERROR("[RaftConsensus] {}", guard_error);
                                    break;
                                }
                                const auto response = vote_callback(member, request);
                                if (response.voter_id != member) {
                                    updateReplicaHealth(member, false);
                                    continue;
                                }
                                if (response.term > request.term) {
                                    try {
                                        raft_state_.observeHigherPeerTerm(member, response.term);
                                    } catch (const std::exception& error) {
                                        THEMIS_ERROR(
                                            "[RaftConsensus] failed to persist higher vote-response term {}: {}",
                                            response.term, error.what());
                                        latchLocalFailure();
                                    }
                                    break;
                                }
                                if (!raft_state_.isCandidate() ||
                                    raft_state_.getCurrentTerm() != request.term) {
                                    break;
                                }
                                if (response.term != request.term) {
                                    updateReplicaHealth(member, false);
                                    continue;
                                }

                                updateReplicaHealth(member, true);
                                raft_state_.receiveVote(
                                    member, response.vote_granted, request.term);
                            } catch (const std::exception& error) {
                                THEMIS_WARN("[RaftConsensus] vote request to peer {} failed: {}",
                                            member, error.what());
                                updateReplicaHealth(member, false);
                            }
                        }
                    }
                }
            }
        }
        
        std::unique_lock<std::mutex> lock(cv_mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(50),
                    [this] { return !running_; });
    }
}

/**
 * @brief Partition Detection Loop.
 * @details Calls: detectPartition(), lock(), store(), wait_for().
 */
void RaftConsensus::partitionDetectionLoop() {
    while (running_) {
        auto status = detectPartition();
        
        {
            std::lock_guard<std::mutex> lock(partition_mutex_);
            partition_status_ = status;
        }
        
        // Enter read-only mode if we're in minority partition and configured to do so
        if (config_.read_only_on_partition && status.is_partitioned && !status.has_quorum) {
            read_only_mode_.store(true);
        } else {
            read_only_mode_.store(false);
        }
        
        std::unique_lock<std::mutex> lock(cv_mutex_);
        cv_.wait_for(lock, config_.partition_detection_interval,
                    [this] { return !running_; });
    }
}

/**
 * @brief Send Heartbeats.
 * @details Calls: getNodeId(), getCurrentTerm(), getLog(), getCommitIndex(), std::chrono::steady_clock::now(), lock(), reserve(), size().
 */
void RaftConsensus::sendHeartbeats() {
    std::string guard_error;
    if (!admitOperation("heartbeat publication", guard_error)) {
        THEMIS_ERROR("[RaftConsensus] {}", guard_error);
        return;
    }
    ReplicationCallback replication_cb;
    HeartbeatCallback heartbeat_cb;
    Heartbeat hb;
    hb.leader_id = raft_state_.getNodeId();
    hb.term = raft_state_.getCurrentTerm();
    hb.commit_index = raft_state_.getLog().getCommitIndex();
    hb.timestamp = std::chrono::steady_clock::now();
    
    // Collect reachable nodes
    {
        std::lock_guard<std::mutex> lock(replica_mutex_);
        replication_cb = replication_callback_;
        heartbeat_cb = heartbeat_callback_;
        if (!replication_cb && !heartbeat_cb) {
            return;
        }
        hb.reachable_nodes.reserve(replica_states_.size());
        for (const auto& pair : replica_states_) {
            if (pair.second.health == ReplicaHealth::HEALTHY ||
                pair.second.health == ReplicaHealth::DEGRADED) {
                hb.reachable_nodes.push_back(pair.first);
            }
        }
    }
    
    // Send to all followers
    for (const auto& member : raft_state_.getClusterMembers()) {
        if (member == raft_state_.getNodeId()) {
            continue;  // Skip self
        }
        if (!raft_state_.isLeader() || raft_state_.getCurrentTerm() != hb.term) {
            break;
        }
        
        bool success = false;
        if (replication_cb) {
            try {
                if (!installSnapshotIfRequired(member, hb.term)) {
                    updateReplicaHealth(member, false);
                    continue;
                }
                const auto request = buildReplicationRequest(
                    member, raft_state_.getLog().getLastLogIndex(),
                    hb.commit_index, hb.term);
                const auto response = replicateToFollower(
                    member, request, replication_cb);
                success = response.term == hb.term && response.success;
            } catch (const std::exception& error) {
                THEMIS_WARN("[RaftConsensus] heartbeat replication to {} failed: {}",
                            member, error.what());
                updateReplicaHealth(member, false);
            }
        } else {
            success = heartbeat_cb(member, hb);
            updateReplicaHealth(member, success);
        }
        if (!raft_state_.isLeader() || raft_state_.getCurrentTerm() != hb.term) {
            break;
        }
    }
}

/**
 * @brief Replicate To Follower.
 * @param[in] node_id Identifier of the node.
 * @param[in] request Input parameter.
 * @param[in] callback Input parameter.
 * @return The verified response, bounded to the requested prefix on success.
 */
AppendEntriesResponse RaftConsensus::replicateToFollower(
                                        const std::string& node_id,
                                        const AppendEntriesRequest& request,
                                        const ReplicationCallback& callback) {
    if (!callback) {
        return AppendEntriesResponse(raft_state_.getCurrentTerm(), false, 0);
    }
    
    AppendEntriesResponse response;
    try {
        std::string guard_error;
        if (!admitOperation("AppendEntries publication", guard_error)) {
            THEMIS_ERROR("[RaftConsensus] {}", guard_error);
            return AppendEntriesResponse(
                raft_state_.getCurrentTerm(), false, 0);
        }
        response = callback(node_id, request);
    } catch (const std::exception& error) {
        THEMIS_WARN("[RaftConsensus] AppendEntries to {} failed: {}",
                    node_id, error.what());
        updateReplicaHealth(node_id, false);
        return AppendEntriesResponse(raft_state_.getCurrentTerm(), false, 0);
    }

    const uint64_t required_match_index =
        request.entries.empty() ? request.prev_log_index : request.entries.back().index;
    const bool success = response.term == request.term && response.success &&
                         response.match_index >= required_match_index;
    if (response.term > request.term) {
        receiveAppendEntriesResponse(node_id, response);
    } else if (success) {
        response.match_index = required_match_index;
        receiveAppendEntriesResponse(node_id, response);
    } else if (!response.success) {
        receiveAppendEntriesResponse(node_id, response);
    } else {
        response.success = false;
        receiveAppendEntriesResponse(node_id, response);
    }
    return response;
}

bool RaftConsensus::installSnapshotIfRequired(const std::string& node_id,
                                             uint64_t term) {
    std::string guard_error;
    if (!admitOperation("outbound snapshot install", guard_error)) {
        THEMIS_ERROR("[RaftConsensus] {}", guard_error);
        return false;
    }
    const auto& log = raft_state_.getLog();
    if (log.getSnapshotIndex() == 0) {
        return true;
    }

    // Heartbeats and proposals may discover the same lagging peer. Wait for
    // its ongoing transfer without holding replica_mutex_, then read the
    // progress published by that transfer before deciding to start another.
    std::lock_guard<std::mutex> install_lock(snapshot_install_mutexes_.at(node_id));
    if (!raft_state_.isLeader() || raft_state_.getCurrentTerm() != term) {
        return false;
    }
    const uint64_t snapshot_index = log.getSnapshotIndex();
    const uint64_t snapshot_term = log.getSnapshotTerm();

    uint64_t next_index = 1;
    uint64_t match_index = 0;
    SnapshotInstallCallback callback;
    {
        std::lock_guard<std::mutex> lock(replica_mutex_);
        const auto replica = replica_states_.find(node_id);
        if (replica == replica_states_.end()) {
            return false;
        }
        next_index = std::max<uint64_t>(1, replica->second.next_index);
        match_index = replica->second.match_index;
        callback = snapshot_install_callback_;
    }
    if (next_index > snapshot_index && match_index >= snapshot_index) {
        return true;
    }
    if (!callback) {
        THEMIS_WARN("[RaftConsensus] peer {} requires snapshot {} but no installer is configured",
                    node_id, snapshot_index);
        return false;
    }

    try {
        const auto response =
            callback(node_id, term, snapshot_index, snapshot_term);
        if (response.term > term) {
            receiveAppendEntriesResponse(node_id, response);
            return false;
        }
        if (response.term != term || !response.success ||
            response.match_index < snapshot_index) {
            updateReplicaHealth(node_id, false);
            return false;
        }
        auto installed = response;
        installed.match_index = snapshot_index;
        receiveAppendEntriesResponse(node_id, installed);
        return raft_state_.isLeader() && raft_state_.getCurrentTerm() == term;
    } catch (const std::exception& error) {
        THEMIS_WARN("[RaftConsensus] snapshot install to {} failed: {}",
                    node_id, error.what());
        updateReplicaHealth(node_id, false);
        return false;
    }
}

AppendEntriesRequest RaftConsensus::buildReplicationRequest(
    const std::string& node_id,
    uint64_t target_index,
    uint64_t leader_commit,
    uint64_t term) const {
    uint64_t next_index = 1;
    uint64_t match_index = 0;
    {
        std::lock_guard<std::mutex> lock(replica_mutex_);
        const auto replica = replica_states_.find(node_id);
        if (replica == replica_states_.end()) {
            throw std::runtime_error("Raft replication requested for an unknown peer");
        }
        next_index = std::max<uint64_t>(1, replica->second.next_index);
        match_index = replica->second.match_index;
    }

    const auto& log = raft_state_.getLog();
    const uint64_t snapshot_index = log.getSnapshotIndex();
    const uint64_t snapshot_term = log.getSnapshotTerm();
    if (snapshot_index > 0 && next_index <= snapshot_index) {
        if (match_index < snapshot_index) {
            throw std::runtime_error(
                "Raft follower requires snapshot installation before AppendEntries catch-up");
        }
        next_index = snapshot_index + 1;
    }

    if (target_index != std::numeric_limits<uint64_t>::max() &&
        next_index > target_index + 1) {
        next_index = target_index + 1;
    }
    const uint64_t previous_index = next_index - 1;
    uint64_t previous_term = 0;
    if (previous_index == snapshot_index && snapshot_index > 0) {
        previous_term = snapshot_term;
    } else if (previous_index != 0) {
        const auto previous_entry = log.getEntry(previous_index);
        if (!previous_entry) {
            throw std::runtime_error("Raft replication anchor is not present in the local log");
        }
        previous_term = previous_entry->term;
    }

    AppendEntriesRequest request;
    request.term = term;
    request.leader_id = raft_state_.getNodeId();
    request.prev_log_index = previous_index;
    request.prev_log_term = previous_term;
    request.leader_commit = leader_commit;

    std::size_t payload_bytes = 0;
    uint64_t index = next_index;
    while (index <= target_index &&
           request.entries.size() < RaftAppendEntriesLimits::max_entries_per_rpc) {
        const auto entry = log.getEntry(index);
        if (!entry) {
            throw std::runtime_error("Raft replication range is not present in the local log");
        }
        if (entry->command.size() > RaftAppendEntriesLimits::max_command_bytes) {
            throw std::runtime_error("Raft command exceeds the transport's 1 MiB limit");
        }
        if (!request.entries.empty() &&
            entry->command.size() >
                RaftAppendEntriesLimits::max_payload_bytes - payload_bytes) {
            break;
        }
        if (entry->command.size() >
            RaftAppendEntriesLimits::max_payload_bytes - payload_bytes) {
            throw std::runtime_error("Raft replication batch exceeds the transport payload limit");
        }
        payload_bytes += entry->command.size();
        request.entries.push_back(*entry);
        if (index == std::numeric_limits<uint64_t>::max()) {
            break;
        }
        ++index;
    }
    return request;
}

/**
 * @brief Detect Partition.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), lock(), reserve(), size(), push_back(), getQuorumSize(), std::sort(), begin().
 */
PartitionStatus RaftConsensus::detectPartition() {
    PartitionStatus status;
    status.is_partitioned = false;
    status.detected_at = std::chrono::steady_clock::now();
    const auto members = raft_state_.getClusterMembers();
    const auto local_id = raft_state_.getNodeId();

    std::lock_guard<std::mutex> lock(replica_mutex_);
    status.reachable_nodes.reserve(members.size());
    status.unreachable_nodes.reserve(members.size());
    const auto count = countVoterHealth(members, local_id, replica_states_, &status);
    status.has_quorum =
        count.local_present && raft_state_.hasQuorum(count.healthy_voters);
    
    // Partition detected if we can't reach quorum
    if (!status.has_quorum) {
        status.is_partitioned = true;
    }
    
    // Generate partition ID based on reachable nodes
    std::sort(status.reachable_nodes.begin(), status.reachable_nodes.end());
    std::sort(status.unreachable_nodes.begin(), status.unreachable_nodes.end());
    status.partition_id = local_id;
    for (const auto& node : status.reachable_nodes) {
        status.partition_id += ":" + node;
    }
    
    return status;
}

/**
 * @brief Update Replica Health.
 * @param[in] node_id Identifier of the node.
 * @param[in] success Input parameter.
 * @details Calls: lock(), find(), end(), updateReplicaHealthLocked(), std::chrono::steady_clock::now().
 */
void RaftConsensus::updateReplicaHealth(const std::string& node_id, bool success) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    auto it = replica_states_.find(node_id);
    if (it == replica_states_.end()) {
        return;
    }

    updateReplicaHealthLocked(it->second, success, std::chrono::steady_clock::now());
}

bool RaftConsensus::checkQuorum() const {
    const auto members = raft_state_.getClusterMembers();
    const auto local_id = raft_state_.getNodeId();
    std::lock_guard<std::mutex> lock(replica_mutex_);
    const auto count = countVoterHealth(members, local_id, replica_states_, nullptr);
    return count.local_present && raft_state_.hasQuorum(count.healthy_voters);
}

/**
 * @brief Update Replica Health Locked.
 * @param[in,out] state Input/output parameter.
 * @param[in] success Input parameter.
 * @param[in] now Input parameter.
 * @details Implements updateReplicaHealthLocked without additional internal calls.
 */
void RaftConsensus::updateReplicaHealthLocked(ReplicaState& state,
                                              bool success,
                                              std::chrono::steady_clock::time_point now) {
    if (success) {
        state.consecutive_failures = 0;
        state.last_contact = now;
        state.health = ReplicaHealth::HEALTHY;
        return;
    }

    state.consecutive_failures++;
    const auto time_since_contact = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - state.last_contact);

    if (state.consecutive_failures >= config_.max_consecutive_failures ||
        time_since_contact > config_.heartbeat_timeout * 3) {
        state.health = ReplicaHealth::UNREACHABLE;
    } else {
        state.health = ReplicaHealth::DEGRADED;
    }
}

/**
 * @brief Initialize Replica States.
 * @details Calls: lock(), std::chrono::steady_clock::now().
 */
void RaftConsensus::initializeReplicaStates() {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    
    for (const auto& member : config_.raft_config.cluster_members) {
        if (member == config_.raft_config.node_id) {
            continue;  // Don't track self
        }
        
        ReplicaState state;
        state.node_id = member;
        state.health = ReplicaHealth::HEALTHY;
        state.next_index = 1;
        state.match_index = 0;
        state.last_contact = std::chrono::steady_clock::now();
        state.consecutive_failures = 0;
        
        replica_states_[member] = state;
        snapshot_install_mutexes_.try_emplace(member);
    }
}

/**
 * @brief Add Replica Node.
 * @param[in] node_id Identifier of the node.
 * @details Calls: lock(), find(), end(), getLog(), getLastLogIndex(), std::chrono::steady_clock::now().
 */
void RaftConsensus::addReplicaNode(const std::string& node_id) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    if (replica_states_.find(node_id) == replica_states_.end()) {
        ReplicaState state;
        state.node_id = node_id;
        state.health = ReplicaHealth::HEALTHY;
        state.next_index = raft_state_.getLog().getLastLogIndex() + 1;
        state.match_index = 0;
        state.last_contact = std::chrono::steady_clock::now();
        state.consecutive_failures = 0;
        replica_states_[node_id] = state;
    }
}

/**
 * @brief Remove Replica Node.
 * @param[in] node_id Identifier of the node.
 * @details Calls: lock(), erase().
 */
void RaftConsensus::removeReplicaNode(const std::string& node_id) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    replica_states_.erase(node_id);
}

/**
 * @brief Update Peer Address.
 * @param[in] node_id Identifier of the node.
 * @param[in] new_endpoint Input parameter.
 * @details Calls: lock(), find(), end().
 */
void RaftConsensus::updatePeerAddress(const std::string& node_id,
                                       const std::string& new_endpoint) {
    std::lock_guard<std::mutex> lock(replica_mutex_);
    auto it = replica_states_.find(node_id);
    if (it == replica_states_.end()) {
        std::cerr << "[RaftConsensus] updatePeerAddress: unknown peer '"
                  << node_id << "' — ignored\n";
        return;
    }
    it->second.endpoint = new_endpoint;
}

}  // namespace sharding
}  // namespace themisdb
