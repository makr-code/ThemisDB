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
#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "plugins/pinned_ed25519_verifier.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <iomanip>
#include <openssl/sha.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace themisdb {
namespace sharding {

namespace {
std::string normalizedStoragePath(std::string_view path) {
    if (path.empty()) {
        return {};
    }
    std::filesystem::path native(path);
    std::error_code ec;
    const auto weak = std::filesystem::weakly_canonical(native, ec);
    const auto absolute = ec
        ? std::filesystem::absolute(native, ec)
        : weak;
    if (ec || absolute.empty()) {
        return std::string(path);
    }
    auto normalized = absolute.lexically_normal().string();
#ifdef _WIN32
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return normalized;
}

const themis::sharding::RaftStorageRoot& ownershipRoot(
    const themis::sharding::RaftStorageOwnershipRecord& record,
    themis::sharding::RaftStorageRootRole role) {
    const auto root = std::find_if(
        record.roots.begin(), record.roots.end(),
        [role](const auto& candidate) {
            return candidate.role == role;
        });
    if (root == record.roots.end()) {
        throw std::invalid_argument(
            "validated Raft storage ownership record is missing a required root");
    }
    return *root;
}

bool validGenesisId(const std::string& id) {
    if (id.empty() || id.size() > 256) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == ':' || c == '-';
    });
}

void appendU32(std::string& bytes, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xff));
    }
}

std::string genesisJournalBinding(
    const std::vector<uint8_t>& public_key,
    const RaftShardManager::GenesisManifest& manifest) {
    const auto signing_bytes = manifest.signingBytes();
    if (public_key.size() != 32 || !signing_bytes || manifest.signature.size() != 64) {
        throw std::invalid_argument("cannot bind an invalid signed Raft genesis manifest");
    }

    constexpr std::string_view domain = "THEMISDB-RAFT-JOURNAL-BINDING";
    std::string material(domain);
    material.push_back('\0');
    material.append(
        reinterpret_cast<const char*>(public_key.data()), public_key.size());
    material.append(*signing_bytes);
    material.append(
        reinterpret_cast<const char*>(manifest.signature.data()),
        manifest.signature.size());

    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(
        reinterpret_cast<const unsigned char*>(material.data()),
        material.size(),
        digest.data());
    std::ostringstream encoded;
    encoded << std::hex << std::setfill('0');
    for (const auto byte : digest) {
        encoded << std::setw(2) << static_cast<unsigned int>(byte);
    }
    return encoded.str();
}
}

std::optional<std::string> RaftShardManager::GenesisManifest::signingBytes() const {
    if (version != 1 || !validGenesisId(group_id) ||
        voters.empty() || voters.size() > 256) {
        return std::nullopt;
    }
    for (size_t i = 0; i < voters.size(); ++i) {
        if (!validGenesisId(voters[i]) || (i != 0 && voters[i - 1] >= voters[i])) {
            return std::nullopt;
        }
    }
    std::string bytes = "THEMISDB-RAFT-GENESIS";
    appendU32(bytes, version);
    appendU32(bytes, static_cast<uint32_t>(group_id.size()));
    bytes += group_id;
    appendU32(bytes, static_cast<uint32_t>(voters.size()));
    for (const auto& voter : voters) {
        appendU32(bytes, static_cast<uint32_t>(voter.size()));
        bytes += voter;
    }
    return bytes;
}

RaftShardManager::RaftShardManager(const Config& config)
    : config_(config) {
    spdlog::info("RaftShardManager initialized with replication_factor={}",
                 config_.replication_factor);
}

void RaftShardManager::validateStorageOwnershipFenceLocked(
    const std::string& shard_id) const {
    const auto fence = storage_ownership_fences_.find(shard_id);
    const auto proof = storage_ownership_proofs_.find(shard_id);
    if (fence == storage_ownership_fences_.end() &&
        proof == storage_ownership_proofs_.end()) {
        return;
    }
    if (fence == storage_ownership_fences_.end() ||
        !fence->second ||
        proof == storage_ownership_proofs_.end()) {
        throw std::runtime_error(
            "Raft storage ownership fence state is incomplete");
    }
    themis::sharding::validateRaftStorageOwnershipFenceProof(
        *fence->second, proof->second);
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
    adapter_manifest_state_machines_.clear();
    storage_ownership_fences_.clear();
    storage_ownership_proofs_.clear();
    raft_journal_paths_.clear();
    active_decision_stores_.clear();
}

/**
 * @brief Initialize Shard.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] replica_ids Input parameter.
 * @return True when the operation succeeds.
 * @details Resolves and validates the adapter-manifest consumer before
 *          constructing or starting Raft, so a resolver failure cannot publish
 *          a partially initialized shard. With a DB state-machine resolver,
 *          rejects a RocksDBWrapper object already retained for another active
 *          group before Raft construction, watermark validation, or
 *          committed-prefix replay. This does not validate storage paths.
 */
bool RaftShardManager::initializeShard(const std::string& shard_id,
                                      const std::vector<std::string>& replica_ids) {
    std::lock_guard<std::mutex> lock(mutex_);

    const auto& local_node_id = config_.raft_config.raft_config.node_id;
    if (shard_id.empty() || local_node_id.empty()) {
        spdlog::error("Raft shard and local node IDs must be configured");
        return false;
    }

    if (config_.genesis_signature_check && replica_ids.size() > 256) {
        spdlog::error("Raft group {} exceeds genesis voter limit", shard_id);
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

    if (config_.genesis_signature_check) {
        const auto& check = *config_.genesis_signature_check;
        const auto it = check.manifests.find(shard_id);
        if (it == check.manifests.end()) {
            spdlog::error("Raft group {} has no genesis signature", shard_id);
            return false;
        }
        const auto& manifest = it->second;
        const auto bytes = manifest.signingBytes();
        if (!bytes || manifest.group_id != shard_id ||
            manifest.voters.size() != unique_members.size() ||
            !std::equal(manifest.voters.begin(), manifest.voters.end(),
                        unique_members.begin()) ||
            !themis::plugins::pinned_ed25519::verifyRaw(
                check.public_key, *bytes, manifest.signature)) {
            spdlog::error("Raft group {} failed genesis signature check", shard_id);
            return false;
        }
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
    
    try {
        std::optional<themis::sharding::RaftStorageOwnershipRecord>
            ownership_record;
        if (config_.raft_storage_ownership_resolver) {
            if (!config_.raft_storage_ownership_authority) {
                throw std::runtime_error(
                    "Raft storage ownership integration requires a configured external authority");
            }
            ownership_record =
                config_.raft_storage_ownership_resolver(shard_id);
            if (!ownership_record) {
                throw std::runtime_error(
                    "Raft storage ownership resolver returned no record");
            }
            themis::sharding::validateRaftStorageOwnershipRecord(
                *ownership_record);
            if (ownership_record->raft_group_id.value() != shard_id) {
                throw std::runtime_error(
                    "Raft storage ownership group does not match the requested shard");
            }
            if (ownership_record->node_id.value() != local_node_id) {
                throw std::runtime_error(
                    "Raft storage ownership node does not match the configured local node");
            }
        }

        if (config_.genesis_signature_check &&
            !config_.raft_journal_path_resolver) {
            spdlog::error(
                "Raft group {} requires a per-group durable journal path with genesis validation",
                shard_id);
            return false;
        }

        // Resolve and bind the durable journal before invoking any consumer
        // resolver or consuming a one-shot genesis permission.
        auto raft_config = createRaftConfig(shard_id, replica_ids);
        std::optional<std::string> journal_path;
        if (config_.raft_journal_path_resolver) {
            journal_path = config_.raft_journal_path_resolver(shard_id);
            if (!journal_path || journal_path->empty()) {
                spdlog::error(
                    "Raft group {} has no resolved durable journal path", shard_id);
                return false;
            }
            raft_config.raft_config.persistence_path = *journal_path;
        } else if (!raft_config.raft_config.persistence_path.empty()) {
            journal_path = raft_config.raft_config.persistence_path;
        }

        std::optional<std::string> normalized_journal_path;
        if (journal_path) {
            normalized_journal_path = normalizedStoragePath(*journal_path);
            if (normalized_journal_path->empty()) {
                throw std::runtime_error(
                    "Raft journal path could not be normalized");
            }
        }
        if (ownership_record) {
            if (!normalized_journal_path) {
                throw std::runtime_error(
                    "Raft storage ownership requires a configured durable journal path");
            }
            const auto ownership_journal_path = normalizedStoragePath(
                ownershipRoot(
                    *ownership_record,
                    themis::sharding::RaftStorageRootRole::RaftJournal)
                    .canonical_path);
            auto ownership_journal_prefix = ownership_journal_path;
            if (!ownership_journal_prefix.empty() &&
                ownership_journal_prefix.back() !=
                    std::filesystem::path::preferred_separator) {
                ownership_journal_prefix.push_back(
                    std::filesystem::path::preferred_separator);
            }
            if (ownership_journal_path.empty() ||
                normalized_journal_path->size() <=
                    ownership_journal_path.size() ||
                !normalized_journal_path->starts_with(
                    ownership_journal_prefix)) {
                throw std::runtime_error(
                    "Raft journal path does not match the storage ownership record");
            }
        }

        std::shared_ptr<themis::sharding::RaftStorageLocalFence>
            ownership_fence;
        std::optional<themis::sharding::RaftStorageOwnershipFenceProof>
            ownership_proof;
        if (ownership_record) {
            ownership_fence =
                std::shared_ptr<themis::sharding::RaftStorageLocalFence>(
                    themis::sharding::RaftStorageLocalFence::acquire(
                        *ownership_record));
            ownership_proof =
                config_.raft_storage_ownership_authority->authorizeFence(
                    *ownership_record, ownership_fence->descriptor());
            themis::sharding::validateRaftStorageOwnershipFenceProof(
                *ownership_fence, *ownership_proof);
        }

        std::shared_ptr<RaftDbStateMachine> db_state_machine;
        const auto resolve_db_state_machine = [&]() {
            auto resolved =
                config_.raft_db_state_machine_resolver(shard_id);
            if (!resolved) {
                throw std::runtime_error(
                    "Raft DB state-machine resolver returned no instance");
            }
            if (resolved->getShardId() != shard_id) {
                throw std::runtime_error(
                    "Raft DB state-machine group mismatch: resolver returned "
                    "group '" + resolved->getShardId() +
                    "' for requested group '" + shard_id + "'");
            }
            if (ownership_record &&
                resolved->getDatabaseGeneration() !=
                    ownership_record->database_generation.value()) {
                throw std::runtime_error(
                    "Raft DB state-machine database generation does not match "
                    "the storage ownership record");
            }
            const auto db_path =
                normalizedStoragePath(resolved->getDatabasePath());
            if (db_path.empty()) {
                throw std::runtime_error(
                    "Raft DB state machine has an empty database data root");
            }
            if (ownership_record) {
                const auto ownership_database_path = normalizedStoragePath(
                    ownershipRoot(
                        *ownership_record,
                        themis::sharding::RaftStorageRootRole::Database)
                        .canonical_path);
                if (ownership_database_path.empty() ||
                    ownership_database_path != db_path) {
                    throw std::runtime_error(
                        "Raft DB data root does not match the storage ownership record");
                }
            }
            for (const auto& [registered_group, registered_machine] :
                 db_state_machines_) {
                if (registered_group != shard_id && registered_machine) {
                    if (registered_machine->storage_.get() ==
                            resolved->storage_.get()) {
                        throw std::runtime_error(
                            "Raft DB storage wrapper is already registered for "
                            "active group '" + registered_group +
                            "'; one RocksDBWrapper instance cannot serve multiple "
                            "Raft groups");
                    }
                    const auto registered_path = normalizedStoragePath(
                        registered_machine->getDatabasePath());
                    if (!registered_path.empty() && registered_path == db_path) {
                        throw std::runtime_error(
                            "Raft DB data root is already registered for "
                            "active group '" + registered_group +
                            "'; one database path cannot serve multiple Raft groups");
                    }
                    if (registered_machine->getDatabaseGeneration() ==
                        resolved->getDatabaseGeneration()) {
                        throw std::runtime_error(
                            "Raft DB database generation is already registered for "
                            "active group '" + registered_group +
                            "'; one database generation cannot serve multiple Raft groups");
                    }
                }
            }
            return resolved;
        };

        // Ownership-enabled startup completes every supported DB binding before
        // any one-shot side effect. Preserve the pre-I1 resolver ordering when
        // the optional integration is not configured.
        if (ownership_record && config_.raft_db_state_machine_resolver) {
            db_state_machine = resolve_db_state_machine();
        }

        std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine>
            manifest_state_machine;
        auto committed_entry_consumers = config_.committed_entry_consumers;
        if (config_.adapter_manifest_state_machine_resolver) {
            manifest_state_machine =
                config_.adapter_manifest_state_machine_resolver(shard_id);
            if (!manifest_state_machine) {
                throw std::runtime_error(
                    "Raft manifest state-machine resolver returned no instance");
            }
            if (manifest_state_machine->shardId() !=
                std::string_view{shard_id}) {
                throw std::runtime_error(
                    "Raft manifest state-machine group does not match requested shard");
            }

            const auto manifest_prefix =
                std::string(themis::llm::lora::AdapterManifestCommand::kPrefix);
            const auto manifest_consumer_name =
                std::string(themis::llm::lora::AdapterManifestStateMachine::kConsumerName);
            const auto has_configured_manifest_consumer =
                std::any_of(
                    committed_entry_consumers.begin(),
                    committed_entry_consumers.end(),
                    [&manifest_prefix, &manifest_consumer_name](const auto& consumer) {
                        return consumer.name == manifest_consumer_name ||
                            std::find(
                                consumer.command_prefixes.begin(),
                                consumer.command_prefixes.end(),
                                manifest_prefix) != consumer.command_prefixes.end();
                    });
            const auto has_delegated_manifest_prefix =
                std::find(
                    config_.delegated_command_prefixes.begin(),
                    config_.delegated_command_prefixes.end(),
                    manifest_prefix) != config_.delegated_command_prefixes.end();
            if (has_configured_manifest_consumer) {
                throw std::runtime_error(
                    "Raft manifest consumer is created from the resolved state machine; "
                    "remove its explicit consumer registration");
            }
            if (!has_delegated_manifest_prefix) {
                throw std::runtime_error(
                    "Raft manifest resolver requires its delegated command prefix");
            }
            committed_entry_consumers.push_back(
                themis::llm::lora::AdapterManifestStateMachine::
                    makeCommittedEntriesConsumer(manifest_state_machine));
        }

        if (normalized_journal_path) {
            const auto& normalized_path = *normalized_journal_path;
            for (const auto& [registered_group, registered_path] :
                 raft_journal_paths_) {
                if (registered_group != shard_id &&
                    registered_path == normalized_path) {
                    throw std::runtime_error(
                        "Raft journal path is already reserved for group '" +
                        registered_group + "'");
                }
            }
            const auto existing_path = raft_journal_paths_.find(shard_id);
            if (existing_path != raft_journal_paths_.end() &&
                existing_path->second != normalized_path) {
                throw std::runtime_error(
                    "Raft journal path changed for an existing group assignment");
            }
            raft_journal_paths_.insert_or_assign(shard_id, normalized_path);
        }

        if (config_.genesis_signature_check) {
            if (!journal_path) {
                spdlog::error(
                    "Raft group {} has no resolved durable journal path", shard_id);
                return false;
            }
            std::error_code journal_status_error;
            const bool journal_exists =
                std::filesystem::exists(*journal_path, journal_status_error);
            if (journal_status_error) {
                throw std::runtime_error(
                    "could not inspect the Raft journal path: " +
                    journal_status_error.message());
            }
            const auto manifest =
                config_.genesis_signature_check->manifests.find(shard_id);
            if (manifest == config_.genesis_signature_check->manifests.end()) {
                spdlog::error(
                    "Raft group {} lost its validated genesis manifest", shard_id);
                return false;
            }
            raft_config.raft_config.journal_genesis_binding =
                genesisJournalBinding(
                    config_.genesis_signature_check->public_key, manifest->second);
            if (!journal_exists) {
                const auto& consume_permission =
                    config_.genesis_signature_check
                        ->consume_genesis_bootstrap_permission;
                if (!consume_permission ||
                    !consume_permission(shard_id, local_node_id)) {
                    spdlog::error(
                        "Raft group {} has no consumable one-shot genesis bootstrap permission",
                        shard_id);
                    return false;
                }
                raft_config.raft_config.allow_journal_genesis_bootstrap = true;
            }
        }

        if (!ownership_record && config_.raft_db_state_machine_resolver) {
            db_state_machine = resolve_db_state_machine();
        }

        if (ownership_fence) {
            themis::sharding::validateRaftStorageOwnershipFenceProof(
                *ownership_fence, *ownership_proof);
        }

        // Create Raft instance
        auto raft = std::make_shared<RaftConsensus>(raft_config);
        if (ownership_fence) {
            // The callback owns exactly the held fence and one fixed proof.
            // It deliberately does not capture this manager or renew authority.
            const auto held_fence = ownership_fence;
            const auto held_proof = *ownership_proof;
            raft->setOperationGuard(
                [held_fence, held_proof](
                    std::string_view operation, std::string& error) {
                    try {
                        themis::sharding::validateRaftStorageOwnershipFenceProof(
                            *held_fence, held_proof);
                        return true;
                    } catch (const std::exception& failure) {
                        error = "storage ownership fence/proof invalid for " +
                            std::string(operation) + ": " + failure.what();
                        return false;
                    }
                });
        }
        std::set<std::string> registered_prefixes;
        for (const auto& consumer : committed_entry_consumers) {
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
        if (ownership_fence) {
            storage_ownership_fences_[shard_id] =
                std::move(ownership_fence);
            storage_ownership_proofs_[shard_id] =
                *ownership_proof;
        }
        if (db_state_machine) {
            db_state_machines_[shard_id] = std::move(db_state_machine);
        }
        if (manifest_state_machine) {
            adapter_manifest_state_machines_[shard_id] =
                std::move(manifest_state_machine);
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
        adapter_manifest_state_machines_.erase(shard_id);
        storage_ownership_fences_.erase(shard_id);
        storage_ownership_proofs_.erase(shard_id);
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
        validateStorageOwnershipFenceLocked(shard_id);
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
    try {
        validateStorageOwnershipFenceLocked(shard_id);
        return it->second->propose(command);
    } catch (const std::exception& error) {
        spdlog::error("Refusing Raft proposal for shard {}: {}",
                      shard_id, error.what());
        std::promise<bool> promise;
        promise.set_value(false);
        return promise.get_future();
    }
}

RaftShardManager::AdapterManifestApplyProof
RaftShardManager::proposeAndVerifyAdapterManifest(
    const std::string& shard_id,
    const nlohmann::json& payload,
    std::chrono::milliseconds timeout) {
    AdapterManifestApplyProof proof;
    if (timeout <= std::chrono::milliseconds::zero()) {
        proof.error = "adapter manifest apply proof timeout must be positive";
        return proof;
    }

    std::shared_ptr<RaftConsensus> raft;
    std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine> state_machine;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto raft_it = raft_instances_.find(shard_id);
        const auto manifest_it = adapter_manifest_state_machines_.find(shard_id);
        if (raft_it == raft_instances_.end() || !raft_it->second) {
            proof.error = "adapter manifest requires an initialized Raft group";
            return proof;
        }
        if (manifest_it == adapter_manifest_state_machines_.end() ||
            !manifest_it->second) {
            proof.error = "adapter manifest requires a registered local state machine";
            return proof;
        }
        try {
            validateStorageOwnershipFenceLocked(shard_id);
        } catch (const std::exception& error) {
            proof.error =
                std::string("adapter manifest ownership fence invalid: ") +
                error.what();
            return proof;
        }
        raft = raft_it->second;
        state_machine = manifest_it->second;
    }

    if (!raft->isLeader()) {
        proof.error = "adapter manifest may only be proposed by the local leader";
        return proof;
    }
    if (!raft->hasQuorum()) {
        proof.error = "adapter manifest requires quorum";
        return proof;
    }

    std::string command;
    try {
        command = themis::llm::lora::AdapterManifestCommand::encode(payload);
    } catch (const std::exception& error) {
        proof.error = std::string("invalid adapter manifest payload: ") + error.what();
        return proof;
    }

    const auto proposed = raft->proposeWithIndex(command);
    if (!proposed.has_value()) {
        proof.error = "adapter manifest did not reach quorum";
        return proof;
    }
    proof.raft_index = *proposed;

    const auto entry = raft->getRaftState().getLog().getEntry(*proposed);
    if (!entry.has_value()) {
        proof.error = "adapter manifest committed entry is unavailable";
        return proof;
    }
    proof.raft_term = entry->term;

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto projection = state_machine->readProjection();
        if (projection.status == themis::llm::lora::AdapterManifestStateMachine::Status::STORAGE_ERROR ||
            projection.status == themis::llm::lora::AdapterManifestStateMachine::Status::REJECTED) {
            proof.error = projection.error.empty()
                ? "adapter manifest local apply failed"
                : projection.error;
            return proof;
        }
        if (projection.cursor.index >= proof.raft_index) {
            if (projection.cursor.index != proof.raft_index ||
                projection.cursor.term != proof.raft_term) {
                proof.error =
                    "adapter manifest local cursor does not match the committed index/term";
                return proof;
            }
            proof.projection = projection.projection;
            proof.applied = true;
            return proof;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    proof.error = "adapter manifest quorum commit has no matching local apply";
    return proof;
}

RaftShardManager::TwoPhaseCommitApplyProof
RaftShardManager::proposeAndVerifyTwoPhaseCommitBatch(
    const std::string& shard_id,
    std::string_view coordinator_id,
    std::string_view transaction_id,
    int64_t commit_timestamp_ns,
    const std::vector<RaftDbStateMachine::TwoPhaseCommitBatchOperation>&
        operations,
    std::chrono::milliseconds timeout) {
    TwoPhaseCommitApplyProof proof;
    if (timeout <= std::chrono::milliseconds::zero()) {
        proof.error = "2PC Raft apply proof timeout must be positive";
        return proof;
    }

    std::shared_ptr<RaftConsensus> raft;
    std::shared_ptr<RaftDbStateMachine> state_machine;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto raft_it = raft_instances_.find(shard_id);
        const auto state_machine_it = db_state_machines_.find(shard_id);
        if (raft_it == raft_instances_.end() || !raft_it->second) {
            proof.error = "2PC Raft batch requires an initialized Raft group";
            return proof;
        }
        if (state_machine_it == db_state_machines_.end() ||
            !state_machine_it->second) {
            proof.error = "2PC Raft batch requires a registered DB state machine";
            return proof;
        }
        try {
            validateStorageOwnershipFenceLocked(shard_id);
        } catch (const std::exception& error) {
            proof.error =
                std::string("2PC Raft ownership fence invalid: ") +
                error.what();
            return proof;
        }
        raft = raft_it->second;
        state_machine = state_machine_it->second;
    }

    if (state_machine->getShardId() != shard_id) {
        proof.error = "2PC Raft batch DB state machine belongs to a different group";
        return proof;
    }
    if (!raft->isLeader()) {
        proof.error = "2PC Raft batch may only be proposed by the local leader";
        return proof;
    }
    if (!raft->hasQuorum()) {
        proof.error = "2PC Raft batch requires quorum";
        return proof;
    }

    std::string command;
    try {
        command = RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            coordinator_id, transaction_id, commit_timestamp_ns, operations);
    } catch (const std::exception& error) {
        proof.error = std::string("Invalid 2PC Raft batch: ") + error.what();
        return proof;
    }

    const auto proposed = raft->proposeWithIndex(command);
    if (!proposed.has_value()) {
        proof.error = "2PC Raft batch did not reach quorum or was rejected";
        return proof;
    }
    proof.raft_index = *proposed;

    const auto entry = raft->getRaftState().getLog().getEntry(*proposed);
    if (!entry.has_value()) {
        proof.error = "2PC Raft batch committed entry is unavailable";
        return proof;
    }
    proof.raft_term = entry->term;

    const auto deadline =
        std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto watermark = state_machine->getAppliedWatermark();
        if (watermark.successful() && watermark.watermark.has_value() &&
            watermark.watermark->index >= proof.raft_index) {
            proof.watermark = watermark.watermark;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }

    if (!proof.watermark.has_value()) {
        proof.error = "2PC Raft batch quorum commit has no matching DB watermark";
        return proof;
    }
    if (proof.watermark->index != proof.raft_index ||
        proof.watermark->term != proof.raft_term) {
        proof.error =
            "2PC Raft batch DB watermark does not match the committed Raft index/term";
        return proof;
    }

    const auto receipt = state_machine->getTwoPhaseCommitReceipt(
        coordinator_id, transaction_id);
    if (receipt.status != RaftDbStateMachine::Status::READY ||
        !receipt.receipt.has_value()) {
        proof.error = receipt.error.empty()
            ? "2PC Raft batch receipt is missing"
            : receipt.error;
        return proof;
    }
    if (receipt.receipt->commit_timestamp_ns != commit_timestamp_ns ||
        receipt.receipt->first_index == 0 ||
        receipt.receipt->first_term == 0 ||
        receipt.receipt->first_index > proof.raft_index ||
        receipt.receipt->first_term > proof.raft_term) {
        proof.error =
            "2PC Raft batch receipt conflicts with committed Raft or timestamp state";
        return proof;
    }

    proof.receipt = receipt.receipt;
    proof.applied = true;
    return proof;
}

std::function<bool(
    const std::string&, const std::string&, const nlohmann::json&, int64_t)>
RaftShardManager::makeTwoPhaseCommitParticipantApplyCallback(
    const std::string& shard_id) {
    if (shard_id.empty()) {
        return {};
    }

    std::weak_ptr<RaftShardManager> weak_manager = weak_from_this();
    if (weak_manager.expired()) {
        return {};
    }

    return [weak_manager, shard_id](
               const std::string& coordinator_id,
               const std::string& transaction_id,
               const nlohmann::json& operations,
               int64_t commit_timestamp_ns) -> bool {
        if (commit_timestamp_ns <= 0 ||
            !operations.is_array() ||
            operations.empty() ||
            operations.size() >
                RaftDbStateMachine::kMaxTwoPhaseCommitBatchOperations) {
            return false;
        }

        std::vector<RaftDbStateMachine::TwoPhaseCommitBatchOperation> mutations;
        mutations.reserve(operations.size());
        for (const auto& operation : operations) {
            if (!operation.is_object() ||
                !operation.contains("type") ||
                !operation["type"].is_string() ||
                !operation.contains("table") ||
                !operation["table"].is_string() ||
                !operation.contains("key") ||
                !operation["key"].is_string()) {
                return false;
            }

            const auto type = operation["type"].get<std::string>();
            const auto table = operation["table"].get<std::string>();
            const auto key = operation["key"].get<std::string>();
            if (type == "put") {
                if (operation.size() != 4 ||
                    !operation.contains("entity") ||
                    !operation["entity"].is_object()) {
                    return false;
                }
                mutations.push_back({
                    RaftDbStateMachine::TwoPhaseCommitBatchOperation::Type::PUT,
                    table,
                    key,
                    operation["entity"].dump()
                });
            } else if (type == "erase") {
                if (operation.size() != 3) {
                    return false;
                }
                mutations.push_back({
                    RaftDbStateMachine::TwoPhaseCommitBatchOperation::Type::ERASE,
                    table,
                    key,
                    {}
                });
            } else {
                return false;
            }
        }

        const auto manager = weak_manager.lock();
        if (!manager) {
            return false;
        }
        const auto proof = manager->proposeAndVerifyTwoPhaseCommitBatch(
            shard_id, coordinator_id, transaction_id,
            commit_timestamp_ns, mutations);
        return proof.applied;
    };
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
