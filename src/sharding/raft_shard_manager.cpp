/**
 * @file raft_shard_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/raft_db_state_machine.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <set>
#include <stdexcept>
#include <utility>

namespace themisdb {
namespace sharding {

RaftShardManager::RaftShardManager(const Config& config)
    : config_(config) {
    spdlog::info("RaftShardManager initialized with replication_factor={}",
                 config_.replication_factor);
}

RaftShardManager::~RaftShardManager() {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Stop all Raft instances
    for (auto& [shard_id, raft] : raft_instances_) {
        if (raft) {
            spdlog::info("Stopping Raft instance for shard: {}", shard_id);
            raft->stop();
        }
    }
    
    raft_instances_.clear();
    db_state_machines_.clear();
    active_decision_stores_.clear();
}

/**
 * @brief Initialize Shard.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] replica_ids Input parameter.
 * @return True when the operation succeeds.
 * @details With a DB state-machine resolver, rejects a RocksDBWrapper object
 *          already retained for another active group before Raft construction,
 *          watermark validation, or committed-prefix replay. This does not
 *          validate storage paths.
 */
bool RaftShardManager::initializeShard(const std::string& shard_id,
                                      const std::vector<std::string>& replica_ids) {
    std::lock_guard<std::mutex> lock(mutex_);

    const auto& local_node_id = config_.raft_config.raft_config.node_id;
    if (shard_id.empty() || local_node_id.empty()) {
        spdlog::error("Raft shard and local node IDs must be configured");
        return false;
    }

    std::set<std::string> unique_members;
    for (const auto& replica_id : replica_ids) {
        if (replica_id.empty() || !unique_members.insert(replica_id).second) {
            spdlog::error("Raft group {} has an empty or duplicate member ID", shard_id);
            return false;
        }
    }
    if (unique_members.find(local_node_id) == unique_members.end()) {
        spdlog::error("Local node {} is not a member of Raft group {}",
                      local_node_id, shard_id);
        return false;
    }

    if (config_.static_federation_config) {
        if (!config_.static_federation_config->matchesShardVoters(
                shard_id, replica_ids)) {
            spdlog::error(
                "Raft group {} does not match the pinned federation voter configuration",
                shard_id);
            return false;
        }
        if (replica_ids.size() > 1 && !config_.raft_peer_config_resolver) {
            spdlog::error(
                "Federated multi-voter Raft group {} requires verified mTLS peer configuration",
                shard_id);
            return false;
        }
    }
    
    // Check if already initialized
    if (raft_instances_.find(shard_id) != raft_instances_.end()) {
        spdlog::warn("Raft instance already exists for shard: {}", shard_id);
        return false;
    }
    
    // Validate replica count
    if (replica_ids.size() < config_.replication_factor) {
        spdlog::error("Insufficient replicas for shard {}: got {}, expected {}",
                     shard_id,replica_ids.size(), config_.replication_factor);
        return false;
    }
    
    // Create Raft configuration
    auto raft_config = createRaftConfig(shard_id, replica_ids);
    
    // Create Raft instance
    try {
        std::shared_ptr<RaftDbStateMachine> db_state_machine;
        if (config_.raft_db_state_machine_resolver) {
            db_state_machine =
                config_.raft_db_state_machine_resolver(shard_id);
            if (!db_state_machine) {
                throw std::runtime_error(
                    "Raft DB state-machine resolver returned no instance");
            }
            if (db_state_machine->getShardId() != shard_id) {
                throw std::runtime_error(
                    "Raft DB state-machine group mismatch: resolver returned "
                    "group '" + db_state_machine->getShardId() +
                    "' for requested group '" + shard_id + "'");
            }
            for (const auto& [registered_group, registered_machine] :
                 db_state_machines_) {
                if (registered_group != shard_id && registered_machine &&
                    registered_machine->storage_.get() ==
                        db_state_machine->storage_.get()) {
                    throw std::runtime_error(
                        "Raft DB storage wrapper is already registered for "
                        "active group '" + registered_group +
                        "'; one RocksDBWrapper instance cannot serve multiple "
                        "Raft groups");
                }
            }
        }

        auto raft = std::make_shared<RaftConsensus>(raft_config);
        std::set<std::string> registered_prefixes;
        for (const auto& consumer : config_.committed_entry_consumers) {
            if (!raft->addCommittedEntriesConsumer(consumer)) {
                throw std::runtime_error(
                    "Duplicate committed-entry consumer name: " + consumer.name);
            }
            registered_prefixes.insert(
                consumer.command_prefixes.begin(),
                consumer.command_prefixes.end());
        }
        for (const auto& prefix : config_.delegated_command_prefixes) {
            if (!registered_prefixes.contains(prefix)) {
                throw std::runtime_error(
                    "Delegated command prefix has no registered consumer: " +
                    prefix);
            }
        }

        const auto& raft_log = raft->getRaftState().getLog();
        const auto snapshot_index = raft_log.getSnapshotIndex();
        std::optional<RaftSnapshot> installed_snapshot;
        std::optional<std::pair<uint64_t, uint64_t>> verified_snapshot_boundary;
        if (snapshot_index != 0) {
            if (!config_.raft_snapshot_manager_resolver) {
                throw std::runtime_error(
                    "installed Raft snapshot requires a snapshot manager during startup");
            }
            auto snapshot_manager =
                config_.raft_snapshot_manager_resolver(shard_id);
            if (!snapshot_manager) {
                throw std::runtime_error(
                    "Raft snapshot manager resolver returned no manager for startup");
            }
            installed_snapshot =
                raft->restoreCommittedEntryConsumerSnapshot(*snapshot_manager);
            verified_snapshot_boundary =
                std::make_pair(installed_snapshot->snapshot_index,
                               installed_snapshot->snapshot_term);
        }

        if (db_state_machine) {
            const auto watermark = db_state_machine->getAppliedWatermark();
            if (!watermark.successful() || !watermark.watermark.has_value()) {
                throw std::runtime_error(
                    "Raft DB state machine has no valid persisted watermark: " +
                    watermark.error);
            }
            if (verified_snapshot_boundary &&
                (watermark.watermark->index != verified_snapshot_boundary->first ||
                 watermark.watermark->term != verified_snapshot_boundary->second)) {
                throw std::runtime_error(
                    "Raft DB applied watermark does not match the installed snapshot boundary");
            }

            const auto delegated_prefixes =
                config_.delegated_command_prefixes;
            const auto apply_committed_entries =
                [db_state_machine, delegated_prefixes,
                 verified_snapshot_boundary](
                    const RaftLog& log, std::string& error) {
                    const auto applied =
                        db_state_machine->applyCommittedEntriesWithDelegatedPrefixes(
                            log, delegated_prefixes,
                            verified_snapshot_boundary);
                    if (!applied.successful()) {
                        error = applied.error;
                        return false;
                    }
                    return true;
                };
            raft->setCommittedEntriesCallback(apply_committed_entries);
        }

        std::string replay_error;
        if (!raft->replayCommittedEntries(replay_error)) {
            throw std::runtime_error(
                "Raft committed-prefix startup replay failed: " +
                replay_error);
        }

        if (config_.raft_peer_config_resolver && replica_ids.size() > 1) {
            auto peer_clients =
                std::make_shared<std::map<
                    std::string, std::shared_ptr<themis::sharding::ShardRPCClient>>>();
            for (const auto& peer_node_id : replica_ids) {
                if (peer_node_id == local_node_id) {
                    continue;
                }
                auto peer_config = config_.raft_peer_config_resolver(peer_node_id);
                if (!peer_config ||
                    peer_config->endpoint.empty() ||
                    peer_config->local_node_id != local_node_id ||
                    peer_config->expected_peer_node_id != peer_node_id ||
                    peer_config->expected_peer_identity_property !=
                        "x509_subject_alternative_name" ||
                    peer_config->expected_peer_identity_value.empty() ||
                    !peer_config->enable_mtls || !peer_config->tls_verify_server ||
                    peer_config->allow_insecure || peer_config->timeout_ms <= 0) {
                    throw std::runtime_error(
                        "Raft peer configuration must bind local/remote IDs to verified mTLS");
                }
                if (peer_config->shard_id.empty()) {
                    peer_config->shard_id = shard_id;
                }
                peer_clients->emplace(
                    peer_node_id,
                    std::make_shared<themis::sharding::ShardRPCClient>(*peer_config));
            }
            if (peer_clients->size() != replica_ids.size() - 1) {
                throw std::runtime_error("Raft peer transport configuration is incomplete");
            }

            const auto group_id = shard_id;
            // Let consensus distinguish transport failure from a peer's
            // AppendEntries rejection; only the latter can backtrack next_index.
            raft->setReplicationCallback(
                [peer_clients, group_id](const std::string& peer_node_id,
                                         const AppendEntriesRequest& request) {
                    const auto client = peer_clients->find(peer_node_id);
                    if (client == peer_clients->end() || !client->second) {
                        throw std::runtime_error("Raft peer has no configured RPC client");
                    }
                    return client->second->appendRaftEntries(
                        group_id, peer_node_id, request);
                });
            raft->setVoteRequestCallback(
                [peer_clients, group_id](const std::string& peer_node_id,
                                         const VoteRequest& request) {
                    const auto client = peer_clients->find(peer_node_id);
                    if (client == peer_clients->end() || !client->second) {
                        throw std::runtime_error("Raft voter has no configured RPC client");
                    }
                    return client->second->requestRaftVote(
                        group_id, peer_node_id, request);
                });
            if (config_.raft_snapshot_manager_resolver) {
                const auto snapshot_manager_resolver =
                    config_.raft_snapshot_manager_resolver;
                if (config_.raft_snapshot_timeout_ms == 0 ||
                    config_.raft_snapshot_timeout_ms > 300000) {
                    throw std::runtime_error(
                        "Raft snapshot timeout must be between 1 ms and five minutes");
                }
                const auto snapshot_timeout_ms =
                    config_.raft_snapshot_timeout_ms;
                raft->setSnapshotInstallCallback(
                    [peer_clients, group_id, snapshot_manager_resolver,
                     snapshot_timeout_ms](
                        const std::string& peer_node_id,
                        uint64_t leader_term,
                        uint64_t snapshot_index,
                        uint64_t snapshot_term) {
                        const auto client = peer_clients->find(peer_node_id);
                        if (client == peer_clients->end() || !client->second) {
                            throw std::runtime_error(
                                "Raft snapshot peer has no configured RPC client");
                        }
                        auto snapshots = snapshot_manager_resolver(group_id);
                        if (!snapshots) {
                            throw std::runtime_error(
                                "Raft snapshot source is unavailable for the group");
                        }
                        const auto result = client->second->installRaftSnapshot(
                            group_id, peer_node_id, *snapshots, leader_term,
                            snapshot_index, snapshot_term, snapshot_timeout_ms);
                        if (!result.installed ||
                            result.snapshot_index != snapshot_index ||
                            result.snapshot_term != snapshot_term) {
                            return AppendEntriesResponse(
                                result.term, false, result.snapshot_index);
                        }
                        return AppendEntriesResponse(
                            result.term, true, result.snapshot_index);
                    });
            }
            // RaftConsensus sends bounded AppendEntries batches from each
            // replica's tracked next_index on its heartbeat loop, allowing
            // the same authenticated transport to repair a lagging prefix.
        }
        // Auto-start if enabled
        if (config_.enable_auto_start) {
            raft->start();
        }

        raft_instances_[shard_id] = raft;
        if (db_state_machine) {
            db_state_machines_[shard_id] = std::move(db_state_machine);
        }
        spdlog::info("Initialized Raft instance for shard: {} with {} replicas",
                     shard_id, replica_ids.size());
        if (config_.enable_auto_start) {
            spdlog::info("Auto-started Raft instance for shard: {}", shard_id);
        }
        
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to initialize Raft for shard {}: {}", shard_id, e.what());
        return false;
    }
}

/**
 * @brief Remove Shard.
 * @param[in] shard_id Identifier of the shard.
 * @details Calls: lock(), find(), end(), stop(), erase(), spdlog::info().
 */
void RaftShardManager::removeShard(const std::string& shard_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it != raft_instances_.end()) {
        if (it->second) {
            it->second->stop();
        }
        raft_instances_.erase(it);
        db_state_machines_.erase(shard_id);
        active_decision_stores_.erase(shard_id);
        spdlog::info("Removed Raft instance for shard: {}", shard_id);
    }
}

/**
 * @brief Start Shard.
 * @param[in] shard_id Identifier of the shard.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::error(), start(), spdlog::info(), what().
 */
bool RaftShardManager::startShard(const std::string& shard_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        spdlog::error("No Raft instance found for shard: {}", shard_id);
        return false;
    }
    
    try {
        it->second->start();
        spdlog::info("Started Raft instance for shard: {}", shard_id);
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to start Raft for shard {}: {}", shard_id, e.what());
        return false;
    }
}

/**
 * @brief Stop Shard.
 * @param[in] shard_id Identifier of the shard.
 * @details Calls: lock(), find(), end(), stop(), spdlog::info().
 */
void RaftShardManager::stopShard(const std::string& shard_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it != raft_instances_.end() && it->second) {
        it->second->stop();
        spdlog::info("Stopped Raft instance for shard: {}", shard_id);
    }
}

bool RaftShardManager::isShardLeader(const std::string& shard_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        return false;
    }
    
    return it->second->isLeader();
}

std::string RaftShardManager::getShardLeader(const std::string& shard_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        return "";
    }
    
    return it->second->getLeaderId();
}

/**
 * @brief Propose Write.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] command Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), set_value(), get_future(), propose().
 */
std::future<bool> RaftShardManager::proposeWrite(const std::string& shard_id,
                                                 const std::string& command) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        std::promise<bool> promise;
        promise.set_value(false);
        return promise.get_future();
    }
    
    return it->second->propose(command);
}

std::optional<ShardRaftInfo> RaftShardManager::getShardRaftInfo(const std::string& shard_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        return std::nullopt;
    }
    
    const auto& raft = it->second;
    const auto& raft_state = raft->getRaftState();
    const auto& raft_log = raft_state.getLog();
    
    ShardRaftInfo info;
    info.shard_id = shard_id;
    info.role = raft_state.getState();
    info.term = raft->getCurrentTerm();
    info.commit_index = raft_log.getCommitIndex();
    info.leader_id = raft->getLeaderId();
    info.has_quorum = raft->hasQuorum();
    info.is_healthy = raft->hasQuorum() && !raft->isReadOnly();
    info.last_heartbeat = std::chrono::steady_clock::now();
    populateAppliedWatermark(shard_id, info);
    
    // Get replica states
    auto replica_states = raft->getReplicaStates();
    for (const auto& replica : replica_states) {
        info.replica_ids.push_back(replica.node_id);
    }
    
    return info;
}

std::map<std::string, ShardRaftInfo> RaftShardManager::getAllShardRaftInfo() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::map<std::string, ShardRaftInfo> all_info;
    
    for (const auto& [shard_id, raft] : raft_instances_) {
        if (!raft) {
          continue;
        }
        
        const auto& raft_state = raft->getRaftState();
        const auto& raft_log = raft_state.getLog();
        
        ShardRaftInfo info;
        info.shard_id = shard_id;
        info.role = raft_state.getState();
        info.term = raft->getCurrentTerm();
        info.commit_index = raft_log.getCommitIndex();
        info.leader_id = raft->getLeaderId();
        info.has_quorum = raft->hasQuorum();
        info.is_healthy = raft->hasQuorum() && !raft->isReadOnly();
        info.last_heartbeat = std::chrono::steady_clock::now();
        populateAppliedWatermark(shard_id, info);
        
        // Get replica states
        auto replica_states = raft->getReplicaStates();
        for (const auto& replica : replica_states) {
            info.replica_ids.push_back(replica.node_id);
        }
        
        all_info[shard_id] = info;
    }
    
    return all_info;
}

void RaftShardManager::populateAppliedWatermark(
    const std::string& shard_id,
    ShardRaftInfo& info) const {
    const auto state_machine = db_state_machines_.find(shard_id);
    if (state_machine == db_state_machines_.end() || !state_machine->second) {
        return;
    }

    const auto applied = state_machine->second->getAppliedWatermark();
    if (!applied.successful() || !applied.watermark.has_value()) {
        info.is_healthy = false;
        return;
    }
    info.last_applied = applied.watermark->index;
    if (applied.watermark->index < info.commit_index) {
        info.is_healthy = false;
    }
}

bool RaftShardManager::hasQuorum(const std::string& shard_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it == raft_instances_.end() || !it->second) {
        return false;
    }
    
    return it->second->hasQuorum();
}

std::shared_ptr<RaftConsensus> RaftShardManager::getRaftInstance(const std::string& shard_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = raft_instances_.find(shard_id);
    if (it != raft_instances_.end()) {
        return it->second;
    }
    
    return nullptr;
}

RaftDbStateMachine::OwnerReadResult RaftShardManager::readOwnerStateWithQuorum(
    const std::string& shard_id,
    const RaftDbStateMachine::OwnerKey& key) {
    std::shared_ptr<RaftConsensus> raft;
    std::shared_ptr<RaftDbStateMachine> state_machine;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto raft_it = raft_instances_.find(shard_id);
        const auto state_machine_it = db_state_machines_.find(shard_id);
        if (raft_it == raft_instances_.end() || !raft_it->second ||
            state_machine_it == db_state_machines_.end() || !state_machine_it->second) {
            return {RaftDbStateMachine::Status::REJECTED, std::nullopt, std::nullopt,
                    "Owner quorum read requires a registered Raft group and DB state machine"};
        }
        raft = raft_it->second;
        state_machine = state_machine_it->second;
    }

    if (state_machine->getShardId() != shard_id) {
        return {RaftDbStateMachine::Status::REJECTED, std::nullopt, std::nullopt,
                "Owner quorum read DB state machine belongs to a different group"};
    }

    const auto preflight = state_machine->getOwnerState(key);
    if (preflight.status != RaftDbStateMachine::Status::READY) {
        return preflight;
    }

    std::string barrier_command;
    try {
        barrier_command =
            RaftDbStateMachine::encodeOwnerReadBarrierCommand(shard_id, key);
    } catch (const std::invalid_argument& error) {
        return {RaftDbStateMachine::Status::REJECTED, std::nullopt, std::nullopt,
                error.what()};
    }
    const auto barrier_index = raft->proposeWithIndex(barrier_command);
    if (!barrier_index.has_value()) {
        return {RaftDbStateMachine::Status::REJECTED, std::nullopt, std::nullopt,
                "Owner read barrier did not reach quorum and local DB application"};
    }

    auto result = state_machine->getOwnerState(key);
    if (result.status != RaftDbStateMachine::Status::READY) {
        return result;
    }
    if (!result.watermark.has_value() ||
        result.watermark->index < *barrier_index) {
        return {RaftDbStateMachine::Status::STORAGE_ERROR, std::nullopt,
                result.watermark,
                "Owner DB watermark did not reach the quorum-committed read barrier"};
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto raft_it = raft_instances_.find(shard_id);
        const auto state_machine_it = db_state_machines_.find(shard_id);
        if (raft_it == raft_instances_.end() || raft_it->second != raft ||
            state_machine_it == db_state_machines_.end() ||
            state_machine_it->second != state_machine) {
            return {RaftDbStateMachine::Status::REJECTED, std::nullopt, std::nullopt,
                    "Raft group registration changed during owner quorum read"};
        }
    }

    result.consistency =
        RaftDbStateMachine::OwnerReadResult::Consistency::QUORUM_COMMITTED;
    result.quorum_barrier_index = *barrier_index;
    return result;
}

std::shared_ptr<themis::sharding::RaftTwoPhaseCommitDecisionStore>
RaftShardManager::createTwoPhaseCommitDecisionStore(
    const std::string& shard_id,
    const RaftSnapshotManager& snapshot_manager) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto raft_it = raft_instances_.find(shard_id);
    if (raft_it == raft_instances_.end() || !raft_it->second) {
        throw std::invalid_argument(
            "cannot create a 2PC decision store for an uninitialized Raft shard");
    }
    auto store = std::make_shared<
        themis::sharding::RaftTwoPhaseCommitDecisionStore>(
            raft_it->second, shard_id, snapshot_manager);
    auto& active_stores = active_decision_stores_[shard_id];
    active_stores.erase(
        std::remove_if(active_stores.begin(), active_stores.end(),
                       [](const auto& weak_store) {
                           return weak_store.expired();
                       }),
        active_stores.end());
    active_stores.emplace_back(store);
    return store;
}

std::size_t RaftShardManager::restoreActiveTwoPhaseCommitDecisionStores(
    const std::string& shard_id,
    const RaftSnapshot& snapshot) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto raft_it = raft_instances_.find(shard_id);
    if (raft_it == raft_instances_.end() || !raft_it->second) {
        throw std::invalid_argument(
            "cannot restore 2PC decision stores for an uninitialized Raft shard");
    }

    const auto& state = raft_it->second->getRaftState();
    if (state.getSnapshotIndex() != snapshot.snapshot_index ||
        state.getSnapshotTerm() != snapshot.snapshot_term) {
        throw std::runtime_error(
            "2PC snapshot refresh does not match the installed Raft boundary");
    }

    auto stores_it = active_decision_stores_.find(shard_id);
    if (stores_it == active_decision_stores_.end()) {
        return 0;
    }
    auto& active_stores = stores_it->second;
    std::vector<std::shared_ptr<
        themis::sharding::RaftTwoPhaseCommitDecisionStore>> stores;
    stores.reserve(active_stores.size());
    active_stores.erase(
        std::remove_if(active_stores.begin(), active_stores.end(),
                       [&stores](const auto& weak_store) {
                           if (auto store = weak_store.lock()) {
                               stores.emplace_back(std::move(store));
                               return false;
                           }
                           return true;
                       }),
        active_stores.end());
    if (stores.empty()) {
        return 0;
    }

    const auto extension = snapshot.extensions.find(
        std::string(themis::sharding::RaftTwoPhaseCommitDecisionStore::
                        kSnapshotExtensionName));
    if (extension == snapshot.extensions.end()) {
        throw std::runtime_error(
            "installed snapshot is missing the active 2PC decision-state extension");
    }
    for (const auto& store : stores) {
        store->restoreSnapshotState(snapshot.snapshot_index,
                                    snapshot.snapshot_term,
                                    extension->second);
    }
    return stores.size();
}

/**
 * @brief Create Raft Config.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] replica_ids Input parameter.
 * @return Return value.
 * @details Implements createRaftConfig without additional internal calls.
 */
RaftConsensus::Config RaftShardManager::createRaftConfig(
    const std::string& shard_id,
    const std::vector<std::string>& replica_ids) {
    
    RaftConsensus::Config raft_config = config_.raft_config;
    
    // The map key identifies the Raft group; node_id identifies this process's member.
    raft_config.raft_config.cluster_members = replica_ids;
    
    // Enable partition detection for production use
    raft_config.enable_partition_detection = true;
    raft_config.enable_split_brain_prevention = true;
    raft_config.delegated_command_prefixes =
        config_.delegated_command_prefixes;
    
    return raft_config;
}

}  // namespace sharding
}  // namespace themisdb
