#include "index/secondary_index.h"
#include "index/secondary_index_metadata_cache.h"
#include "metadata/schema_manager.h"
#include "sharding/raft_consensus.h"
#include "sharding/raft_db_state_machine.h"
#include "sharding/raft_log.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "sharding/epoch_fencing.h"
#include "sharding/two_phase_commit_coordinator.h"
#include "sharding/two_phase_commit_participant.h"
#include "sharding/static_federation_config.h"
#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "storage/hlc.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using themisdb::sharding::LogEntry;
using themisdb::sharding::RaftConsensus;
using themisdb::sharding::RaftDbStateMachine;
using themisdb::sharding::RaftLog;
using themisdb::sharding::RaftShardManager;
using themis::llm::lora::AdapterManifestCommand;
using themis::llm::lora::AdapterManifestStateMachine;

std::shared_ptr<const themis::sharding::StaticFederationConfig>
makeFederationConfig(
    const std::string& shard_id,
    const std::vector<std::string>& voters) {
    constexpr char kBaseDigest[] =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const std::vector<themis::sharding::BaseModelCatalogEntry> models{
        {"base", kBaseDigest}};
    const auto catalog_digest =
        themis::sharding::StaticFederationConfig::computeCatalogDigest(models);
    nlohmann::json voter_list = nlohmann::json::array();
    for (const auto& voter : voters) {
        voter_list.push_back(voter);
    }
    const auto config = nlohmann::json{
        {"schema_version", 2},
        {"cluster_id", "cluster-a"},
        {"authority_shard_id", shard_id},
        {"shards", nlohmann::json::array({
            {{"shard_id", shard_id}, {"voters", voter_list}},
        })},
        {"base_model_catalog", {
            {"digest", catalog_digest},
            {"models", {{{"model_id", "base"}, {"sha256", kBaseDigest}}}},
        }},
        {"domains", nlohmann::json::array({{
            {"tenant_id", "tenant-a"},
            {"domain", "domain-a"},
            {"base_model_digest", kBaseDigest},
            {"catalog_digest", catalog_digest},
            {"owner_shard", shard_id},
            {"consumer_shards", nlohmann::json::array()},
        }})},
    };
    return std::make_shared<const themis::sharding::StaticFederationConfig>(
        themis::sharding::StaticFederationConfig::fromJson(config.dump()));
}

std::vector<uint8_t> snapshotBoundaryBytes(uint64_t index, uint64_t term) {
    const auto text = std::to_string(index) + ":" + std::to_string(term);
    return std::vector<uint8_t>(text.begin(), text.end());
}

constexpr char kManifestBaseDigest[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kManifestServingDigest[] =
    "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee";

std::string manifestDigest(char byte) {
    return std::string(64, byte);
}

std::shared_ptr<const themis::sharding::StaticFederationConfig>
makeManifestFederation() {
    return makeFederationConfig("group-a", {"node-a", "node-b"});
}

std::shared_ptr<const themis::sharding::StaticFederationConfig>
makeManifestFederationWithConsumer() {
    const auto catalog_digest =
        themis::sharding::StaticFederationConfig::computeCatalogDigest({
            {"base", kManifestBaseDigest},
        });
    const auto config = nlohmann::json{
        {"schema_version", 2},
        {"cluster_id", "cluster-a"},
        {"authority_shard_id", "group-a"},
        {"shards", nlohmann::json::array({
            {{"shard_id", "group-a"},
             {"voters", nlohmann::json::array({"node-a", "node-b"})}},
            {{"shard_id", "group-b"},
             {"voters", nlohmann::json::array({"node-c", "node-d"})}},
        })},
        {"base_model_catalog", {
            {"digest", catalog_digest},
            {"models", {{{"model_id", "base"},
                         {"sha256", kManifestBaseDigest}}}},
        }},
        {"domains", nlohmann::json::array({{
            {"tenant_id", "tenant-a"},
            {"domain", "domain-a"},
            {"base_model_digest", kManifestBaseDigest},
            {"catalog_digest", catalog_digest},
            {"owner_shard", "group-a"},
            {"consumer_shards", nlohmann::json::array({"group-b"})},
        }})},
    };
    return std::make_shared<const themis::sharding::StaticFederationConfig>(
        themis::sharding::StaticFederationConfig::fromJson(config.dump()));
}

nlohmann::json makePublishPayload(
    const themis::sharding::StaticFederationConfig& federation,
    std::string request_id) {
    const auto& ownership = federation.domains().front();
    return {
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", "publish"},
        {"request_id", std::move(request_id)},
        {"tenant_id", "tenant-a"},
        {"shard_id", "group-a"},
        {"adapter_id", "adapter-a"},
        {"proposer_node_id", "node-a"},
        {"expected_prev_version", 0},
        {"domain", {
            {"name", ownership.domain},
            {"owner_epoch", AdapterManifestStateMachine::kBootstrapOwnerEpoch},
            {"domain_config_sha256",
             AdapterManifestStateMachine::computeDomainConfigDigest(ownership)},
        }},
        {"base_model", {
            {"name", "base"},
            {"gguf_sha256", kManifestBaseDigest},
            {"architecture", "llama"},
        }},
        {"method", "adalora"},
        {"engine", "native"},
        {"scope", "attn+mlp"},
        {"rank_pattern_sha256", manifestDigest('b')},
        {"final_rank", 8},
        {"metrics", {{"eval_loss", 0.25}, {"baseline_eval_loss", 0.5}}},
        {"training_snapshot", {
            {"merkle_root", manifestDigest('c')},
            {"hlc_ts", "20261206T101500Z"},
            {"record_count", 1},
            {"classification", "internal"},
        }},
        {"voters", federation.authorityVoters()},
        {"group_config_sha256",
         AdapterManifestStateMachine::computeGroupConfigDigest(
             "group-a", federation.authorityVoters())},
        {"artifacts", nlohmann::json::array({
            {
                {"role", "serving"}, {"format", "gguf"},
                {"sha256", kManifestServingDigest}, {"size", 1},
                {"chunk_size", 1024U * 1024U}, {"chunk_count", 1},
                {"chunk_merkle_root", manifestDigest('d')},
            },
            {
                {"role", "portable"}, {"format", "safetensors"},
                {"sha256", manifestDigest('f')}, {"size", 1},
                {"chunk_size", 1024U * 1024U}, {"chunk_count", 1},
                {"chunk_merkle_root", manifestDigest('1')},
            },
        })},
        {"provenance", {
            {"canonical_sha256", manifestDigest('2')},
            {"signature", "verified-by-admission"},
            {"key_id", "key-a"},
            {"alg", "ed25519"},
        }},
        {"activation", {{"policy", "all_voters"}, {"deadline_ms", 5000}}},
    };
}

nlohmann::json makeFollowPayload(
    const themis::sharding::StaticFederationConfig& federation,
    std::string request_id, uint64_t owner_version,
    uint64_t owner_committed_index) {
    auto payload = makePublishPayload(federation, std::move(request_id));
    payload.erase("expected_prev_version");
    payload.erase("voters");
    payload.erase("group_config_sha256");
    payload["op"] = "follow";
    payload["shard_id"] = "group-b";
    payload["proposer_node_id"] = "node-c";
    payload["owner_shard"] = "group-a";
    payload["owner_epoch"] = AdapterManifestStateMachine::kBootstrapOwnerEpoch;
    payload["owner_version"] = owner_version;
    payload["owner_committed_index"] = owner_committed_index;
    payload["expected_alias_generation"] = 0;
    return payload;
}

std::string manifestRequestId(uint32_t suffix) {
    constexpr char kHex[] = "0123456789abcdef";
    std::string id = "00000000-0000-4000-8000-000000000000";
    id[34] = kHex[(suffix >> 4) & 0x0fU];
    id[35] = kHex[suffix & 0x0fU];
    return id;
}

nlohmann::json makeManifestControlPayload(
    std::string operation, std::string request_id) {
    return {
        {"schema", "themisdb.lora.manifest.v1"},
        {"op", std::move(operation)},
        {"request_id", std::move(request_id)},
        {"tenant_id", "tenant-a"},
        {"shard_id", "group-a"},
        {"adapter_id", "adapter-a"},
        {"proposer_node_id", "node-a"},
    };
}

std::string manifestRoundId(uint64_t index) {
    return "r" + std::to_string(index);
}

AdapterManifestStateMachine::Result applyManifest(
    AdapterManifestStateMachine& state_machine,
    const nlohmann::json& payload,
    uint64_t index,
    uint64_t term = 1) {
    return state_machine.applyCommittedEntry({
        term, index, AdapterManifestCommand::encode(payload)});
}

RaftConsensus::CommittedEntriesConsumer makeTestConsumer(
    std::string name,
    std::vector<std::string> prefixes,
    RaftConsensus::CommittedEntriesCallback apply) {
    const auto extension_name = "tests." + name + ".snapshot";
    return {
        std::move(name),
        std::move(prefixes),
        std::move(apply),
        extension_name,
        [](uint64_t index, uint64_t term) {
            return snapshotBoundaryBytes(index, term);
        },
        [](const themisdb::sharding::RaftSnapshot& snapshot,
           const std::vector<uint8_t>& data) {
            if (data != snapshotBoundaryBytes(
                            snapshot.snapshot_index, snapshot.snapshot_term)) {
                throw std::runtime_error(
                    "test consumer snapshot boundary payload mismatch");
            }
        }};
}

bool addTestConsumer(
    RaftConsensus& raft,
    std::string name,
    std::vector<std::string> prefixes,
    RaftConsensus::CommittedEntriesCallback apply) {
    return raft.addCommittedEntriesConsumer(makeTestConsumer(
        std::move(name), std::move(prefixes), std::move(apply)));
}

class RaftDbStateMachineTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        database_directory_ = std::filesystem::temp_directory_path() /
            ("themis_raft_db_state_machine_" + std::to_string(nonce));
        std::filesystem::create_directories(database_directory_);
        ASSERT_TRUE(openDatabase());
    }

    void TearDown() override {
        manifest_state_machine_.reset();
        machine_.reset();
        secondary_index_.reset();
        if (storage_) {
            storage_->close();
            storage_.reset();
        }
        std::error_code error;
        std::filesystem::remove_all(database_directory_, error);
    }

    bool openDatabase() {
        themis::RocksDBWrapper::Config config;
        config.db_path = (database_directory_ / "db").string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        if (!storage_->open()) {
            return false;
        }
        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        machine_ = std::make_shared<RaftDbStateMachine>(
            storage_, secondary_index_,
            RaftDbStateMachine::Config{"group-a", "generation-a"});
        return true;
    }

    std::string entityKey(std::string_view table, std::string_view pk) const {
        return themis::KeySchema::makeRelationalKey(table, pk);
    }

    void usePerGroupJournalPaths(RaftShardManager::Config& config) const {
        const auto root = database_directory_;
        config.raft_journal_path_resolver =
            [root](const std::string& shard_id)
                -> std::optional<std::string> {
                return (root / (shard_id + "-raft.wal")).string();
            };
    }

    std::shared_ptr<AdapterManifestStateMachine> makeManifestStateMachine(
        std::shared_ptr<const themis::sharding::StaticFederationConfig> federation,
        std::string shard_id = "group-a") {
        manifest_state_machine_ =
            std::make_shared<AdapterManifestStateMachine>(
                AdapterManifestStateMachine::Config{
                    std::move(shard_id), storage_, std::move(federation)});
        return manifest_state_machine_;
    }

    std::vector<std::pair<std::string, std::string>> contents(
        themis::RocksDBWrapper& db) {
        std::vector<std::pair<std::string, std::string>> result;
        auto iterator_result = db.newSafeIterator();
        EXPECT_TRUE(iterator_result.has_value());
        if (!iterator_result) {
            return result;
        }
        auto iterator = std::move(iterator_result.value());
        for (iterator.SeekToFirst(); iterator.Valid(); iterator.Next()) {
            result.emplace_back(iterator.key(), iterator.value());
        }
        EXPECT_TRUE(iterator.statusMessage().empty()) << iterator.statusMessage();
        return result;
    }

    std::filesystem::path database_directory_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<RaftDbStateMachine> machine_;
    std::shared_ptr<AdapterManifestStateMachine> manifest_state_machine_;
};

TEST_F(RaftDbStateMachineTest,
       ManagerRejectsOwnershipDatabaseGenerationMismatchBeforeConsumers) {
    const auto canonical_path = [](const std::filesystem::path& path) {
        auto result = std::filesystem::weakly_canonical(path).generic_string();
#ifdef _WIN32
        std::transform(result.begin(), result.end(), result.begin(),
                       [](unsigned char byte) {
                           return static_cast<char>(std::tolower(byte));
                       });
#endif
        return result;
    };
    const auto journal_path = database_directory_ / "ownership-journal";
    const themis::sharding::RaftStorageOwnershipRecord record{
        themis::sharding::kRaftStorageOwnershipVersion,
        themis::sharding::DataShardId{"placement-a"},
        themis::sharding::RaftGroupId{"group-a"},
        themis::sharding::RaftStorageNodeId{"node-a"},
        themis::sharding::RaidGroupId{"raid-a"},
        themis::sharding::DatabaseGeneration{"wrong-generation"},
        themis::sharding::LocalStorageInstanceId{"storage-a"},
        {
            {themis::sharding::RaftStorageRootRole::Database,
             canonical_path(database_directory_ / "db")},
            {themis::sharding::RaftStorageRootRole::DatabaseWal,
             canonical_path(database_directory_ / "db-wal")},
            {themis::sharding::RaftStorageRootRole::SecondaryIndexes,
             canonical_path(database_directory_ / "indexes")},
            {themis::sharding::RaftStorageRootRole::RaftJournal,
             canonical_path(journal_path)},
            {themis::sharding::RaftStorageRootRole::RaftSnapshots,
             canonical_path(database_directory_ / "snapshots")},
            {themis::sharding::RaftStorageRootRole::RecoveryStaging,
             canonical_path(database_directory_ / "recovery")},
        },
        {themis::sharding::TrustPolicyIdentity{"trust-a"}, 1},
        themis::sharding::AuthorizedRaftGenesis{
            themis::sharding::OwnershipAuthorizationId{"genesis-a"}},
    };

    int adapter_resolver_calls = 0;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = journal_path.string();
    config.raft_storage_ownership_resolver =
        [record](const std::string&) {
            return std::optional<
                themis::sharding::RaftStorageOwnershipRecord>{record};
        };
    config.raft_db_state_machine_resolver =
        [this](const std::string&) { return machine_; };
    config.adapter_manifest_state_machine_resolver =
        [&adapter_resolver_calls](const std::string&) {
            ++adapter_resolver_calls;
            return nullptr;
        };

    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(adapter_resolver_calls, 0);
}

TEST_F(RaftDbStateMachineTest, ManifestConsumerReplaysCommittedPrefixAndSurvivesRestart) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    auto payload = makePublishPayload(*federation, manifestRequestId(1));

    RaftLog log;
    ASSERT_EQ(log.append(LogEntry{1, 1, "ordinary command"}), 1U);
    ASSERT_EQ(log.append(LogEntry{
                  1, 2, AdapterManifestCommand::encode(payload)}),
              2U);
    log.setCommitIndex(2);

    auto consumer =
        AdapterManifestStateMachine::makeCommittedEntriesConsumer(state_machine);
    EXPECT_EQ(consumer.name, AdapterManifestStateMachine::kConsumerName);
    ASSERT_EQ(consumer.command_prefixes.size(), 1U);
    EXPECT_EQ(consumer.command_prefixes.front(), AdapterManifestCommand::kPrefix);
    EXPECT_EQ(consumer.snapshot_extension_name,
              AdapterManifestStateMachine::kSnapshotExtensionName);

    std::string error;
    ASSERT_TRUE(consumer.callback(log, error)) << error;
    auto applied = state_machine->readProjection();
    ASSERT_EQ(applied.status, AdapterManifestStateMachine::Status::READY);
    EXPECT_EQ(applied.cursor.index, 2U);
    EXPECT_EQ(applied.cursor.term, 1U);
    ASSERT_EQ(applied.projection.at("aliases").size(), 1U);
    const auto& alias = applied.projection.at("aliases").begin().value();
    EXPECT_EQ(alias.at("publication_high_water"), 1U);
    EXPECT_EQ(alias.at("versions").at("1").at("state"), "PUBLISHED");
    EXPECT_EQ(alias.at("open_round").at("round_id"), "r2");
    ASSERT_TRUE(consumer.callback(log, error)) << error;
    EXPECT_EQ(state_machine->readProjection().cursor.index, 2U);

    state_machine.reset();
    manifest_state_machine_.reset();
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());
    state_machine = makeManifestStateMachine(federation);
    consumer =
        AdapterManifestStateMachine::makeCommittedEntriesConsumer(state_machine);
    const auto restarted = state_machine->readProjection();
    ASSERT_EQ(restarted.status, AdapterManifestStateMachine::Status::READY);
    EXPECT_EQ(restarted.cursor.index, 2U);
    EXPECT_EQ(restarted.cursor.command_sha256,
              applied.cursor.command_sha256);
    EXPECT_EQ(restarted.projection.at("aliases").begin().value()
                  .at("publication_high_water"), 1U);
    EXPECT_TRUE(consumer.callback(log, error)) << error;
}

TEST_F(RaftDbStateMachineTest,
       ManifestRaftShardStartupRestoresSnapshotBeforeSuffixReplay) {
    const auto federation = makeFederationConfig("group-a", {"node-a"});
    auto state_machine = makeManifestStateMachine(federation);
    const auto raft_path = database_directory_ / "manifest-snapshot-startup.wal";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "manifest-startup-snapshots").string()});
    const auto first_payload =
        makePublishPayload(*federation, manifestRequestId(26));
    auto suffix_payload =
        makeManifestControlPayload("receipt", manifestRequestId(27));
    suffix_payload["version"] = 1;
    suffix_payload["round_id"] = manifestRoundId(1);
    suffix_payload["node_id"] = "node-a";
    suffix_payload["node_incarnation"] = std::string(32, '1');
    suffix_payload["seq"] = 0;
    suffix_payload["node_state"] = "loaded";
    suffix_payload["serving_sha256"] = kManifestServingDigest;
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{
                      1, 1, AdapterManifestCommand::encode(first_payload)}),
                  1U);
        log.setCommitIndex(1U);
        const auto applied = state_machine->applyCommittedEntries(log);
        ASSERT_TRUE(applied.successful()) << applied.error;
        themisdb::sharding::RaftSnapshotExtensions extensions;
        extensions.emplace(
            std::string(AdapterManifestStateMachine::kSnapshotExtensionName),
            state_machine->captureSnapshot(1U, 1U));
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 1U, 1U, {'m'}, extensions));
        ASSERT_EQ(log.append(LogEntry{
                      1, 2, AdapterManifestCommand::encode(suffix_payload)}),
                  2U);
        log.setCommitIndex(2U);
    }

    state_machine.reset();
    manifest_state_machine_.reset();
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());
    state_machine = makeManifestStateMachine(federation);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {
        std::string(AdapterManifestCommand::kPrefix)};
    config.adapter_manifest_state_machine_resolver =
        [state_machine](const std::string& shard_id) {
            return shard_id == "group-a" ? state_machine : nullptr;
        };
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    const auto projection = state_machine->readProjection();
    ASSERT_EQ(projection.status, AdapterManifestStateMachine::Status::READY)
        << projection.error;
    EXPECT_EQ(projection.cursor.index, 2U);
    ASSERT_EQ(projection.projection.at("aliases").size(), 1U);
    const auto& alias =
        projection.projection.at("aliases").begin().value();
    EXPECT_EQ(alias.at("publication_high_water"), 1U);
    EXPECT_EQ(alias.at("versions").at("1").at("receipts")
                  .at("node-a").at("seq"), 0U);
    ASSERT_TRUE(manager.startShard("group-a"));
    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    const auto leader_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (std::chrono::steady_clock::now() < leader_deadline &&
           (!raft->isLeader() || !raft->hasQuorum())) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(raft->isLeader());
    ASSERT_TRUE(raft->hasQuorum());
    const auto publish_payload =
        makePublishPayload(*federation, manifestRequestId(28));
    const auto publish =
        manager.proposeAndVerifyAdapterManifest(
            "group-a", publish_payload, std::chrono::milliseconds{5000});
    EXPECT_TRUE(publish.applied) << publish.error;
    EXPECT_GT(publish.raft_index, 2U);
    EXPECT_GT(publish.raft_term, 0U);
    if (publish.applied) {
        EXPECT_EQ(publish.projection.at("cursor").at("index").get<uint64_t>(),
                  publish.raft_index);
    }
}

TEST_F(RaftDbStateMachineTest,
       ManifestResolverFailuresDoNotPublishOrStartPartialShard) {
    const auto federation = makeFederationConfig("group-a", {"node-a"});
    const auto state_machine = makeManifestStateMachine(federation);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = true;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "manifest-resolver-startup.wal").string();
    config.delegated_command_prefixes = {
        std::string(AdapterManifestCommand::kPrefix)};

    std::size_t resolver_attempts = 0;
    config.adapter_manifest_state_machine_resolver =
        [&state_machine, &resolver_attempts](const std::string& shard_id) {
            EXPECT_EQ(shard_id, "group-a");
            ++resolver_attempts;
            if (resolver_attempts == 1) {
                return std::shared_ptr<AdapterManifestStateMachine>{};
            }
            if (resolver_attempts == 2) {
                throw std::runtime_error("manifest resolver startup failure");
            }
            return state_machine;
        };

    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(resolver_attempts, 3U);
    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    const auto leader_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (std::chrono::steady_clock::now() < leader_deadline &&
           (!raft->isLeader() || !raft->hasQuorum())) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(raft->isLeader());
    ASSERT_TRUE(raft->hasQuorum());
    const auto publish = manager.proposeAndVerifyAdapterManifest(
        "group-a", makePublishPayload(*federation, manifestRequestId(29)));
    EXPECT_TRUE(publish.applied) << publish.error;
    EXPECT_EQ(state_machine->readProjection().cursor.index, publish.raft_index);
}

TEST_F(RaftDbStateMachineTest,
       ManifestResolverRequiresDelegatedPrefixBeforeRaftStartup) {
    const auto federation = makeFederationConfig("group-a", {"node-a"});
    const auto state_machine = makeManifestStateMachine(federation);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = true;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "manifest-consumer-startup.wal").string();
    config.adapter_manifest_state_machine_resolver =
        [state_machine](const std::string&) { return state_machine; };

    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest,
       ManifestResolverRejectsExplicitManifestConsumerRegistration) {
    const auto federation = makeFederationConfig("group-a", {"node-a"});
    const auto state_machine = makeManifestStateMachine(federation);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = true;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "manifest-duplicate-consumer.wal").string();
    config.delegated_command_prefixes = {
        std::string(AdapterManifestCommand::kPrefix)};
    config.committed_entry_consumers.push_back(
        AdapterManifestStateMachine::makeCommittedEntriesConsumer(state_machine));
    config.adapter_manifest_state_machine_resolver =
        [state_machine](const std::string&) { return state_machine; };

    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest,
       ManifestResolverRejectsStateMachineForDifferentShardBeforeStartup) {
    const auto federation = makeFederationConfig("group-b", {"node-a"});
    const auto state_machine =
        makeManifestStateMachine(federation, "group-b");

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = true;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "manifest-wrong-shard.wal").string();
    config.delegated_command_prefixes = {
        std::string(AdapterManifestCommand::kPrefix)};
    config.adapter_manifest_state_machine_resolver =
        [state_machine](const std::string&) { return state_machine; };

    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest, MalformedManifestAndIndexGapDoNotAdvanceCursor) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const std::string malformed =
        std::string(AdapterManifestCommand::kPrefix) +
        R"({"adapter_id":"adapter-a","adapter_id":"adapter-b"})";
    const auto malformed_result =
        state_machine->applyCommittedEntry(LogEntry{1, 1, malformed});
    EXPECT_EQ(malformed_result.status,
              AdapterManifestStateMachine::Status::REJECTED);
    EXPECT_FALSE(malformed_result.error.empty());
    EXPECT_EQ(state_machine->readProjection().cursor.index, 0U);

    const auto valid_payload =
        makePublishPayload(*federation, manifestRequestId(22));
    const auto gap_result = state_machine->applyCommittedEntry(LogEntry{
        1, 2, AdapterManifestCommand::encode(valid_payload)});
    EXPECT_EQ(gap_result.status, AdapterManifestStateMachine::Status::REJECTED);
    EXPECT_EQ(state_machine->readProjection().cursor.index, 0U);
}

TEST_F(RaftDbStateMachineTest, ManifestReplayRejectsConflictAtDurableCursor) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const LogEntry original_entry{
        1, 1, AdapterManifestCommand::encode(
                  makePublishPayload(*federation, manifestRequestId(22)))};
    ASSERT_TRUE(state_machine->applyCommittedEntry(original_entry).successful());
    ASSERT_EQ(state_machine->readProjection().cursor.index, 1U);

    const auto expect_conflict_rejected = [&](const LogEntry& cursor_entry) {
        RaftLog log;
        ASSERT_EQ(log.append(cursor_entry), 1U);
        ASSERT_EQ(log.append(LogEntry{
                      cursor_entry.term, 2,
                      AdapterManifestCommand::encode(makePublishPayload(
                          *federation, manifestRequestId(23)))}),
                  2U);
        log.setCommitIndex(2U);

        const auto replay = state_machine->applyCommittedEntries(log);
        EXPECT_EQ(replay.status, AdapterManifestStateMachine::Status::REJECTED)
            << replay.error;
        EXPECT_FALSE(replay.error.empty());
        const auto projection = state_machine->readProjection();
        ASSERT_EQ(projection.status, AdapterManifestStateMachine::Status::READY)
            << projection.error;
        EXPECT_EQ(projection.cursor.index, 1U);
    };

    expect_conflict_rejected(LogEntry{2, 1, original_entry.command});
    expect_conflict_rejected(LogEntry{
        1, 1, AdapterManifestCommand::encode(
                  makePublishPayload(*federation, manifestRequestId(24)))});

    RaftLog matching_log;
    ASSERT_EQ(matching_log.append(original_entry), 1U);
    ASSERT_EQ(matching_log.append(LogEntry{
                  1, 2, AdapterManifestCommand::encode(makePublishPayload(
                            *federation, manifestRequestId(25)))}),
              2U);
    matching_log.setCommitIndex(2U);
    const auto replayed = state_machine->applyCommittedEntries(matching_log);
    EXPECT_TRUE(replayed.successful()) << replayed.error;
    EXPECT_EQ(state_machine->readProjection().cursor.index, 2U);
}

TEST_F(RaftDbStateMachineTest, ManifestRecordsTransitionRejectionsWithoutMutatingAlias) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    auto payload = makePublishPayload(*federation, manifestRequestId(2));
    payload["expected_prev_version"] = 7;

    const auto applied = applyManifest(*state_machine, payload, 1);
    EXPECT_EQ(applied.status,
              AdapterManifestStateMachine::Status::RECORDED_REJECTION);
    EXPECT_EQ(applied.outcome, "rejected:publication_high_water_conflict");
    EXPECT_TRUE(applied.successful());

    const auto state = state_machine->readProjection();
    ASSERT_EQ(state.status, AdapterManifestStateMachine::Status::READY);
    EXPECT_EQ(state.cursor.index, 1U);
    EXPECT_TRUE(state.projection.at("aliases").empty());
    ASSERT_EQ(state.projection.at("outcomes").size(), 1U);
    EXPECT_EQ(state.projection.at("outcomes").front().at("result"),
              "rejected:publication_high_water_conflict");
}

TEST_F(RaftDbStateMachineTest, ManifestRequestIdDuplicateAndConflictAreDeterministic) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const auto payload = makePublishPayload(*federation, manifestRequestId(3));

    const auto first = applyManifest(*state_machine, payload, 1);
    ASSERT_EQ(first.status, AdapterManifestStateMachine::Status::APPLIED);
    const auto duplicate = applyManifest(*state_machine, payload, 2);
    EXPECT_EQ(duplicate.status, AdapterManifestStateMachine::Status::APPLIED);
    EXPECT_EQ(duplicate.outcome, "duplicate:accepted:publish");
    auto conflict_payload = payload;
    conflict_payload["expected_prev_version"] = 1;
    const auto conflict = applyManifest(*state_machine, conflict_payload, 3);
    EXPECT_EQ(conflict.status,
              AdapterManifestStateMachine::Status::RECORDED_REJECTION);
    EXPECT_EQ(conflict.outcome, "rejected:request_id_conflict");

    const auto state = state_machine->readProjection();
    ASSERT_EQ(state.status, AdapterManifestStateMachine::Status::READY);
    const auto& alias = state.projection.at("aliases").begin().value();
    EXPECT_EQ(state.cursor.index, 3U);
    EXPECT_EQ(alias.at("publication_high_water"), 1U);
    EXPECT_EQ(state.projection.at("dedup").size(), 1U);
}

TEST_F(RaftDbStateMachineTest, ManifestReceiptSequenceAndActivationBarriersAreEnforced) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const auto publish =
        makePublishPayload(*federation, manifestRequestId(4));
    ASSERT_EQ(applyManifest(*state_machine, publish, 1).status,
              AdapterManifestStateMachine::Status::APPLIED);

    const auto activation = [](uint32_t id) {
        auto command = makeManifestControlPayload(
            "activate", manifestRequestId(id));
        command["version"] = 1;
        command["round_id"] = manifestRoundId(1);
        command["expected_alias_generation"] = 0;
        return command;
    };
    const auto early_activation =
        applyManifest(*state_machine, activation(5), 2);
    EXPECT_EQ(early_activation.status,
              AdapterManifestStateMachine::Status::RECORDED_REJECTION);
    EXPECT_EQ(early_activation.outcome,
              "rejected:activation_receipts_incomplete");
    const auto rejected_state = state_machine->readProjection();
    ASSERT_EQ(rejected_state.status, AdapterManifestStateMachine::Status::READY);
    EXPECT_EQ(rejected_state.projection.at("aliases").begin().value()
                  .at("versions").at("1").at("last_outcome"),
              "rejected:activation_receipts_incomplete");

    const auto receipt = [](uint32_t request, const std::string& node,
                            const std::string& incarnation, uint64_t sequence) {
        auto command = makeManifestControlPayload(
            "receipt", manifestRequestId(request));
        command["version"] = 1;
        command["round_id"] = manifestRoundId(1);
        command["node_id"] = node;
        command["node_incarnation"] = incarnation;
        command["seq"] = sequence;
        command["node_state"] = "loaded";
        command["serving_sha256"] = kManifestServingDigest;
        return command;
    };
    ASSERT_EQ(applyManifest(
                  *state_machine,
                  receipt(6, "node-a", std::string(32, '1'), 0), 3).status,
              AdapterManifestStateMachine::Status::APPLIED);
    const auto stale_receipt = applyManifest(
        *state_machine,
        receipt(7, "node-a", std::string(32, '1'), 0), 4);
    EXPECT_EQ(stale_receipt.status,
              AdapterManifestStateMachine::Status::RECORDED_REJECTION);
    EXPECT_EQ(stale_receipt.outcome, "rejected:receipt_sequence_stale");
    ASSERT_EQ(applyManifest(
                  *state_machine,
                  receipt(8, "node-a", std::string(32, '1'), 1), 5).status,
              AdapterManifestStateMachine::Status::APPLIED);
    ASSERT_EQ(applyManifest(
                  *state_machine,
                  receipt(9, "node-b", std::string(32, '2'), 0), 6).status,
              AdapterManifestStateMachine::Status::APPLIED);
    const auto activated = applyManifest(*state_machine, activation(10), 7);
    ASSERT_EQ(activated.status, AdapterManifestStateMachine::Status::APPLIED)
        << activated.error << activated.outcome;
    const auto state = state_machine->readProjection();
    ASSERT_EQ(state.status, AdapterManifestStateMachine::Status::READY);
    const auto& alias = state.projection.at("aliases").begin().value();
    EXPECT_EQ(alias.at("active_version"), 1U);
    EXPECT_EQ(alias.at("alias_generation"), 1U);
    EXPECT_EQ(alias.at("versions").at("1").at("state"), "ACTIVE");
    EXPECT_TRUE(alias.at("open_round").is_null());
}

TEST_F(RaftDbStateMachineTest, ManifestSnapshotRequiresExactBoundaryAndRestoresIdempotently) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const auto publish =
        makePublishPayload(*federation, manifestRequestId(11));
    ASSERT_EQ(applyManifest(*state_machine, publish, 1, 3).status,
              AdapterManifestStateMachine::Status::APPLIED);

    const auto extension = state_machine->captureSnapshot(1, 3);
    EXPECT_THROW((void)state_machine->captureSnapshot(2, 3),
                 std::runtime_error);
    themisdb::sharding::RaftSnapshot snapshot;
    snapshot.snapshot_index = 1;
    snapshot.snapshot_term = 3;
    auto wrong_boundary = snapshot;
    wrong_boundary.snapshot_index = 2;
    EXPECT_THROW(state_machine->restoreSnapshot(wrong_boundary, extension),
                 std::invalid_argument);

    ASSERT_EQ(state_machine->applyCommittedEntry(
                  LogEntry{3, 2, "ordinary after snapshot"}).status,
              AdapterManifestStateMachine::Status::APPLIED);
    state_machine->restoreSnapshot(snapshot, extension);
    state_machine->restoreSnapshot(snapshot, extension);
    const auto restored = state_machine->readProjection();
    ASSERT_EQ(restored.status, AdapterManifestStateMachine::Status::READY);
    EXPECT_EQ(restored.cursor.index, 1U);
    EXPECT_EQ(restored.cursor.term, 3U);
    EXPECT_EQ(restored.projection.at("aliases").begin().value()
                  .at("publication_high_water"), 1U);
}

TEST_F(RaftDbStateMachineTest, ManifestFollowUsesPinnedConsumerVotersAndRejectsStaleOwnerVersion) {
    const auto federation = makeManifestFederationWithConsumer();
    auto state_machine = makeManifestStateMachine(federation, "group-b");
    const auto follow = makeFollowPayload(
        *federation, manifestRequestId(12), 4, 17);
    const auto applied = applyManifest(*state_machine, follow, 1);
    ASSERT_EQ(applied.status, AdapterManifestStateMachine::Status::APPLIED)
        << applied.error << applied.outcome;

    auto stale = makeFollowPayload(
        *federation, manifestRequestId(13), 4, 18);
    const auto rejected = applyManifest(*state_machine, stale, 2);
    EXPECT_EQ(rejected.status,
              AdapterManifestStateMachine::Status::RECORDED_REJECTION);
    EXPECT_EQ(rejected.outcome, "rejected:follow_cursor_stale");
    const auto state = state_machine->readProjection();
    ASSERT_EQ(state.status, AdapterManifestStateMachine::Status::READY);
    const auto& alias = state.projection.at("aliases").begin().value();
    EXPECT_EQ(alias.at("role"), "consumer");
    EXPECT_EQ(alias.at("last_followed").at("owner_version"), 4U);
    EXPECT_EQ(alias.at("versions").at("4").at("voters"),
              nlohmann::json::array({"node-c", "node-d"}));
    EXPECT_EQ(alias.at("versions").at("4").at("group_config_sha256"),
              AdapterManifestStateMachine::computeGroupConfigDigest(
                  "group-b", {"node-c", "node-d"}));
}

TEST_F(RaftDbStateMachineTest, ManifestRejectsPersistedStateFromDifferentPinnedConfig) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    ASSERT_EQ(applyManifest(
                  *state_machine,
                  makePublishPayload(*federation, manifestRequestId(14)), 1)
                  .status,
              AdapterManifestStateMachine::Status::APPLIED);
    state_machine.reset();
    manifest_state_machine_.reset();

    const auto different_config =
        makeFederationConfig("group-a", {"node-a", "node-c"});
    state_machine = makeManifestStateMachine(different_config);
    EXPECT_EQ(state_machine->readProjection().status,
              AdapterManifestStateMachine::Status::REJECTED);
    const auto next = state_machine->applyCommittedEntry(
        LogEntry{1, 2, "ordinary"});
    EXPECT_EQ(next.status, AdapterManifestStateMachine::Status::REJECTED);
}

TEST_F(RaftDbStateMachineTest, ManifestRetirePurgeAndErasureHoldFollowStateTransitions) {
    const auto federation = makeManifestFederation();
    auto state_machine = makeManifestStateMachine(federation);
    const auto publish =
        makePublishPayload(*federation, manifestRequestId(15));
    ASSERT_EQ(applyManifest(*state_machine, publish, 1).status,
              AdapterManifestStateMachine::Status::APPLIED);
    const auto receipt = [](uint32_t request, const std::string& node,
                            char incarnation) {
        auto command = makeManifestControlPayload(
            "receipt", manifestRequestId(request));
        command["version"] = 1;
        command["round_id"] = manifestRoundId(1);
        command["node_id"] = node;
        command["node_incarnation"] = std::string(32, incarnation);
        command["seq"] = 0;
        command["node_state"] = "loaded";
        command["serving_sha256"] = kManifestServingDigest;
        return command;
    };
    ASSERT_EQ(applyManifest(
                  *state_machine, receipt(16, "node-a", '1'), 2).status,
              AdapterManifestStateMachine::Status::APPLIED);
    ASSERT_EQ(applyManifest(
                  *state_machine, receipt(17, "node-b", '2'), 3).status,
              AdapterManifestStateMachine::Status::APPLIED);
    auto activate = makeManifestControlPayload(
        "activate", manifestRequestId(18));
    activate["version"] = 1;
    activate["round_id"] = manifestRoundId(1);
    activate["expected_alias_generation"] = 0;
    ASSERT_EQ(applyManifest(*state_machine, activate, 4).status,
              AdapterManifestStateMachine::Status::APPLIED);

    auto retire = makeManifestControlPayload(
        "retire", manifestRequestId(19));
    retire["version"] = 1;
    retire["expected_alias_generation"] = 1;
    ASSERT_EQ(applyManifest(*state_machine, retire, 5).status,
              AdapterManifestStateMachine::Status::APPLIED);
    auto hold = makeManifestControlPayload(
        "erasure_hold", manifestRequestId(20));
    hold["versions"] = nlohmann::json::array({1});
    hold["erasure_ticket_sha256"] = manifestDigest('3');
    hold["deadline_unix_s"] = 2000000000U;
    ASSERT_EQ(applyManifest(*state_machine, hold, 6).status,
              AdapterManifestStateMachine::Status::APPLIED);
    auto purge = makeManifestControlPayload(
        "purge", manifestRequestId(21));
    purge["version"] = 1;
    ASSERT_EQ(applyManifest(*state_machine, purge, 7).status,
              AdapterManifestStateMachine::Status::APPLIED);
    const auto state = state_machine->readProjection();
    ASSERT_EQ(state.status, AdapterManifestStateMachine::Status::READY);
    const auto& alias = state.projection.at("aliases").begin().value();
    EXPECT_EQ(alias.at("active_version"), 0U);
    EXPECT_EQ(alias.at("alias_generation"), 2U);
    EXPECT_EQ(alias.at("versions").at("1").at("state"), "PURGED");
    EXPECT_TRUE(alias.at("erasure_holds").empty());
}

TEST_F(RaftDbStateMachineTest, ConstructorRejectsForeignIndexBeforeDatabaseOperations) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    auto other = std::make_shared<themis::RocksDBWrapper>(config);
    auto other_index = std::make_shared<themis::SecondaryIndexManager>(*other);

    // Neither wrapper needs to be open for identity validation.
    config.db_path = (database_directory_ / "closed").string();
    auto closed = std::make_shared<themis::RocksDBWrapper>(config);
    EXPECT_THROW((void)RaftDbStateMachine(
        closed, other_index, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_NO_THROW((void)RaftDbStateMachine(
        other, other_index, {"group-a", "generation-a"}));
    EXPECT_FALSE(closed->isOpen());
    EXPECT_FALSE(other->isOpen());
    ASSERT_TRUE(other->open());
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index->createIndex("accounts", "email", true).ok);
    const auto first_before = contents(*storage_);
    const auto other_before = contents(*other);
    EXPECT_THROW((void)RaftDbStateMachine(
        storage_, other_index, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine(
        other, secondary_index_, {"group-a", "generation-a"}), std::invalid_argument);
    EXPECT_EQ(contents(*storage_), first_before);
    EXPECT_EQ(contents(*other), other_before);
    EXPECT_NO_THROW((void)RaftDbStateMachine(
        other, other_index, {"group-a", "generation-a"}));
}

TEST_F(RaftDbStateMachineTest, ForeignIndexHandlesCannotStageMutations) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index.createIndex("accounts", "email", true).ok);

    const themis::BaseEntity::FieldMap original_fields{{"email", std::string("old@test")}};
    const themis::BaseEntity::FieldMap replacement_fields{{"email", std::string("new@test")}};
    const auto original = themis::BaseEntity::fromFields("existing", original_fields);
    const auto replacement = themis::BaseEntity::fromFields("existing", replacement_fields);
    ASSERT_TRUE(secondary_index_->put("accounts", original).ok);
    ASSERT_TRUE(other_index.put("accounts", original).ok);

    for (const bool owner_is_other : {false, true}) {
        SCOPED_TRACE(owner_is_other);
        auto& owner = owner_is_other ? other : *storage_;
        auto& owner_index = owner_is_other ? other_index : *secondary_index_;
        auto& foreign_index = owner_is_other ? *secondary_index_ : other_index;
        for (const bool transactional : {false, true}) {
            SCOPED_TRACE(transactional);
            const auto first_before = contents(*storage_);
            const auto other_before = contents(other);
            for (const bool erase : {false, true}) {
                SCOPED_TRACE(erase);
                auto check_foreign = [&](auto& handle) {
                    const auto status = erase
                        ? foreign_index.erase("accounts", "existing", handle)
                        : foreign_index.put("accounts", replacement, handle);
                    EXPECT_FALSE(status.ok);
                    EXPECT_FALSE(status.message.empty());
                    EXPECT_TRUE(handle.commit());
                };
                if (transactional) {
                    auto handle = owner.beginTransaction();
                    ASSERT_NE(handle, nullptr);
                    ASSERT_TRUE(handle->isActive());
                    check_foreign(*handle);
                } else {
                    auto handle = owner.createWriteBatch();
                    ASSERT_NE(handle, nullptr);
                    check_foreign(*handle);
                }
                EXPECT_EQ(contents(*storage_), first_before);
                EXPECT_EQ(contents(other), other_before);
            }

            const auto valid = themis::BaseEntity::fromFields("valid", replacement_fields);
            if (transactional) {
                auto handle = owner.beginTransaction();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.put("accounts", valid, *handle).ok);
                ASSERT_TRUE(handle->commit());
                handle = owner.beginTransaction();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.erase("accounts", "valid", *handle).ok);
                ASSERT_TRUE(handle->commit());
            } else {
                auto handle = owner.createWriteBatch();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.put("accounts", valid, *handle).ok);
                ASSERT_TRUE(handle->commit());
                handle = owner.createWriteBatch();
                ASSERT_NE(handle, nullptr);
                ASSERT_TRUE(owner_index.erase("accounts", "valid", *handle).ok);
                ASSERT_TRUE(handle->commit());
            }
            EXPECT_EQ(contents(*storage_), first_before);
            EXPECT_EQ(contents(other), other_before);
        }
    }
}

TEST_F(RaftDbStateMachineTest, ForeignRejectionPreservesPreviouslyStagedWrites) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "foreign").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    const themis::BaseEntity::FieldMap fields{{"email", std::string("new@test")}};
    const auto entity = themis::BaseEntity::fromFields("new", fields);
    const std::vector<uint8_t> marker{'o', 'k'};
    for (const bool transactional : {false, true}) {
        const auto key = transactional ? "existing-transaction-write" : "existing-batch-write";
        if (transactional) {
            auto handle = other.beginTransaction();
            ASSERT_NE(handle, nullptr);
            ASSERT_TRUE(handle->put(key, marker));
            EXPECT_FALSE(secondary_index_->put("accounts", entity, *handle).ok);
            ASSERT_TRUE(handle->commit());
        } else {
            auto handle = other.createWriteBatch();
            ASSERT_NE(handle, nullptr);
            handle->put(key, marker);
            EXPECT_FALSE(secondary_index_->put("accounts", entity, *handle).ok);
            ASSERT_TRUE(handle->commit());
        }
        EXPECT_EQ(other.get(key), std::optional<std::vector<uint8_t>>(marker));
        EXPECT_FALSE(other.get(entityKey("accounts", "new")).has_value());
    }
}

TEST_F(RaftDbStateMachineTest, GenesisRefusesExistingDatabaseContents) {
    ASSERT_TRUE(storage_->put("existing-data", "preserve-me"));

    const auto result = machine_->initializeEmptyDatabase();

    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
    const auto existing = storage_->get("existing-data");
    ASSERT_TRUE(existing.has_value());
    EXPECT_EQ(std::string(existing->begin(), existing->end()), "preserve-me");
    EXPECT_EQ(machine_->getAppliedWatermark().status,
              RaftDbStateMachine::Status::REJECTED);
}

TEST_F(RaftDbStateMachineTest, IndexMetadataIsIsolatedAcrossDatabases) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "other-db").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);

    for (const bool first_unique : {false, true}) {
        for (const bool transactional : {false, true}) {
            const auto table = std::string(first_unique ? "unique_" : "ordinary_") +
                               (transactional ? "txn" : "direct");
            ASSERT_TRUE(secondary_index_->createIndex(table, "email", first_unique).ok);
            ASSERT_TRUE(other_index.createIndex(table, "email", !first_unique).ok);
            const themis::BaseEntity::FieldMap fields{{"email", std::string("same@example.test")}};
            ASSERT_TRUE(secondary_index_->put(table, themis::BaseEntity::fromFields("a", fields)).ok);

            if (transactional) {
                auto first = other.beginTransaction();
                ASSERT_NE(first, nullptr);
                ASSERT_TRUE(other_index.put(table, themis::BaseEntity::fromFields("b1", fields), *first).ok);
                ASSERT_TRUE(first->commit());
                first.reset();
                auto second = other.beginTransaction();
                ASSERT_NE(second, nullptr);
                const auto status = other_index.put(table, themis::BaseEntity::fromFields("b2", fields), *second);
                EXPECT_EQ(status.ok, first_unique) << status.message;
                if (status.ok) {
                    ASSERT_TRUE(second->commit());
                } else {
                    second->rollback();
                }
            } else {
                ASSERT_TRUE(other_index.put(table, themis::BaseEntity::fromFields("b1", fields)).ok);
                const auto status = other_index.put(table, themis::BaseEntity::fromFields("b2", fields));
                EXPECT_EQ(status.ok, first_unique) << status.message;
            }
            if (transactional) {
                auto removal = other.beginTransaction();
                ASSERT_NE(removal, nullptr);
                ASSERT_TRUE(other_index.erase(table, "b1", *removal).ok);
                ASSERT_TRUE(removal->commit());
            } else {
                ASSERT_TRUE(other_index.erase(table, "b1").ok);
            }
            const auto [first_status, first_keys] =
                secondary_index_->scanKeysEqual(table, "email", "same@example.test");
            const auto [other_status, other_keys] =
                other_index.scanKeysEqual(table, "email", "same@example.test");
            ASSERT_TRUE(first_status.ok);
            ASSERT_TRUE(other_status.ok);
            EXPECT_EQ(first_keys, std::vector<std::string>{"a"});
            EXPECT_EQ(other_keys, first_unique ? std::vector<std::string>{"b2"} :
                                                 std::vector<std::string>{});
        }
    }
}

TEST_F(RaftDbStateMachineTest, IndexCacheInvalidationIsSharedAndClearedOnReopen) {
    themis::SecondaryIndexManager another_manager(*storage_);
    const themis::BaseEntity::FieldMap warm_fields{
        {"email", std::string("warm@example.test")}};
    const themis::BaseEntity::FieldMap fields{{"email", std::string("same@example.test")}};
    ASSERT_TRUE(secondary_index_->put(
        "accounts", themis::BaseEntity::fromFields("warm", warm_fields)).ok);
    ASSERT_TRUE(another_manager.createIndex("accounts", "email", true).ok);
    ASSERT_TRUE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("first", fields)).ok);
    EXPECT_FALSE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("duplicate", fields)).ok);

    storage_->close();
    {
        themis::RocksDBWrapper::Config config;
        config.db_path = (database_directory_ / "db").string();
        themis::RocksDBWrapper replacement(config);
        ASSERT_TRUE(replacement.open());
        themis::SecondaryIndexManager replacement_index(replacement);
        ASSERT_TRUE(replacement_index.dropIndex("accounts", "email").ok);
        ASSERT_TRUE(replacement_index.createIndex("accounts", "email", false).ok);
    }
    ASSERT_TRUE(storage_->open());
    EXPECT_TRUE(secondary_index_->put("accounts", themis::BaseEntity::fromFields("after-reopen", fields)).ok);
}

TEST_F(RaftDbStateMachineTest, IndexCacheRejectsStalePublicationAndFollowsMove) {
    auto& cache = storage_->secondaryIndexMetadataCache();
    const auto [metadata, generation] = cache.getWithGeneration("accounts");
    EXPECT_FALSE(metadata.has_value());
    cache.invalidate("accounts");
    themis::SecondaryIndexMetadataCache::IndexMetadata scanned;
    scanned.regular_indexes = {"email"};
    EXPECT_FALSE(cache.setIfGeneration("accounts", scanned, generation));
    EXPECT_FALSE(cache.get("accounts").has_value());
    cache.set("accounts", scanned);

    machine_.reset();
    secondary_index_.reset();
    themis::RocksDBWrapper moved(std::move(*storage_));
    EXPECT_THROW((void)storage_->secondaryIndexMetadataCache(), std::logic_error);
    ASSERT_TRUE(moved.secondaryIndexMetadataCache().get("accounts").has_value());
    moved.close();
    EXPECT_FALSE(moved.secondaryIndexMetadataCache().get("accounts").has_value());
}

TEST_F(RaftDbStateMachineTest, IndexCacheMoveAssignmentAndAddressReuse) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "move-source").string();
    themis::RocksDBWrapper source(config);
    themis::SecondaryIndexMetadataCache::IndexMetadata metadata;
    metadata.regular_indexes = {"email"};
    source.secondaryIndexMetadataCache().set("accounts", metadata);

    std::optional<themis::RocksDBWrapper> target;
    target.emplace(config);
    auto* const reused_address = &*target;
    *target = std::move(source);
    ASSERT_TRUE(target->secondaryIndexMetadataCache().get("accounts").has_value());
    EXPECT_THROW((void)source.secondaryIndexMetadataCache(), std::logic_error);
    target.reset();
    target.emplace(config);
    EXPECT_EQ(&*target, reused_address);
    EXPECT_FALSE(target->secondaryIndexMetadataCache().get("accounts").has_value());
}

TEST_F(RaftDbStateMachineTest, SchemaManagerReadsOnlyItsDatabaseCache) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (database_directory_ / "schema-db").string();
    themis::RocksDBWrapper other(config);
    ASSERT_TRUE(other.open());
    themis::SecondaryIndexManager other_index(other);
    ASSERT_TRUE(secondary_index_->createIndex("accounts", "email", false).ok);
    ASSERT_TRUE(other_index.createIndex("accounts", "email", true).ok);
    const themis::BaseEntity::FieldMap fields{{"email", std::string("example@test")}};
    const auto entity = themis::BaseEntity::fromFields("a", fields);
    ASSERT_TRUE(storage_->put("accounts:a", entity.serialize()));
    ASSERT_TRUE(other.put("accounts:a", entity.serialize()));
    ASSERT_TRUE(secondary_index_->put("accounts", entity).ok);
    ASSERT_TRUE(other_index.put("accounts", entity).ok);

    themis::SchemaManager first(*storage_, secondary_index_.get());
    themis::SchemaManager second(other, &other_index);
    const auto first_table = first.getTable("accounts");
    const auto second_table = second.getTable("accounts");
    ASSERT_TRUE(first_table.has_value());
    ASSERT_TRUE(second_table.has_value());
    ASSERT_EQ(first_table->indexes.size(), 1);
    ASSERT_EQ(second_table->indexes.size(), 1);
    EXPECT_FALSE(first_table->indexes[0].unique);
    EXPECT_TRUE(second_table->indexes[0].unique);
}

TEST_F(RaftDbStateMachineTest, GenesisRetryRejectsExtraKeysWithoutMutatingDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    EXPECT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    for (const std::string key : {"aaa-extra", "zzz-extra"}) {
        SCOPED_TRACE(key);
        ASSERT_TRUE(storage_->put(key, "preserve-me"));
        const auto result = machine_->initializeEmptyDatabase();
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
        EXPECT_FALSE(result.error.empty());
        const auto value = storage_->get(key);
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(std::string(value->begin(), value->end()), "preserve-me");
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 0);
        ASSERT_TRUE(storage_->del(key));
    }
    EXPECT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
}

TEST_F(RaftDbStateMachineTest,
       CommittedPutRejectsMalformedEntityValueWithoutAdvancingWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto key = entityKey("users", "alice");
    const std::vector<uint8_t> corrupt_payload{'{'};
    ASSERT_TRUE(storage_->put(key, corrupt_payload));

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    const auto result = machine_->applyCommittedEntry(LogEntry{1, 1, command});

    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
    const auto persisted = storage_->get(key);
    ASSERT_TRUE(persisted.has_value());
    EXPECT_EQ(*persisted, corrupt_payload);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0U);
    EXPECT_EQ(watermark.watermark->term, 0U);
}

TEST_F(RaftDbStateMachineTest, RejectsAmbiguousEntityCommandWithoutDbChanges) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const std::string duplicate_table =
        "themisdb.db.entity.v1:{\"schema_version\":1,\"operation\":\"put\","
        "\"table\":\"users\",\"table\":\"admins\",\"primary_key\":\"alice\","
        "\"entity_json\":\"{\\\"name\\\":\\\"Alice\\\"}\"}";
    const std::string duplicate_entity_field =
        "themisdb.db.entity.v1:{\"schema_version\":1,\"operation\":\"put\","
        "\"table\":\"users\",\"primary_key\":\"alice\","
        "\"entity_json\":\"{\\\"name\\\":\\\"Alice\\\",\\\"name\\\":\\\"Mallory\\\"}\"}";

    for (const auto& command : {duplicate_table, duplicate_entity_field}) {
        const auto result = machine_->applyCommittedEntry(LogEntry{1, 1, command});
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED) << result.error;
        EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
        EXPECT_FALSE(storage_->get(entityKey("admins", "alice")).has_value());
    }
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, StrictParsingScopesKeysPerNestedObject) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto nested_objects =
        RaftDbStateMachine::encodeEntityPutCommand(
            "users", "objects",
            R"({"left":{"id":1},"right":{"id":2}})");
    const auto array_objects =
        RaftDbStateMachine::encodeEntityPutCommand(
            "users", "array",
            R"({"items":[{"id":1},{"id":2}]})");

    const auto first =
        machine_->applyCommittedEntry(LogEntry{1, 1, nested_objects});
    ASSERT_EQ(first.status, RaftDbStateMachine::Status::APPLIED) << first.error;
    const auto second =
        machine_->applyCommittedEntry(LogEntry{1, 2, array_objects});
    ASSERT_EQ(second.status, RaftDbStateMachine::Status::APPLIED) << second.error;
    EXPECT_TRUE(storage_->get(entityKey("users", "objects")).has_value());
    EXPECT_TRUE(storage_->get(entityKey("users", "array")).has_value());

    const std::string duplicate_nested =
        "themisdb.db.entity.v1:{\"schema_version\":1,\"operation\":\"put\","
        "\"table\":\"users\",\"primary_key\":\"invalid\","
        "\"entity_json\":\"{\\\"nested\\\":{\\\"id\\\":1,\\\"id\\\":2}}\"}";
    const auto rejected =
        machine_->applyCommittedEntry(LogEntry{1, 3, duplicate_nested});
    EXPECT_EQ(rejected.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(storage_->get(entityKey("users", "invalid")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 2);
}

TEST_F(RaftDbStateMachineTest, TwoPhaseCommitBatchIsAtomicAndPersistentAcrossReopen) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);
    ASSERT_TRUE(secondary_index_->put(
        "users",
        themis::BaseEntity::fromFields(
            "obsolete",
            {{"email", std::string("obsolete@example.test")}})).ok);

    const std::vector<Operation> operations{
        {Operation::Type::PUT, "users", "alice",
         R"({"email":"alice@example.test","name":"Alice"})"},
        {Operation::Type::PUT, "users", "bob",
         R"({"email":"bob@example.test","name":"Bob"})"},
        {Operation::Type::ERASE, "users", "obsolete", {}}
    };
    const auto command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 123, operations);
    RaftLog raft_log((database_directory_ / "batch-replay.wal").string());
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, command}), 1);
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, command}), 2);
    raft_log.setCommitIndex(1);
    const auto applied = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::APPLIED) << applied.error;
    ASSERT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    ASSERT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
    EXPECT_FALSE(storage_->get(entityKey("users", "obsolete")).has_value());

    const std::string alice_json =
        R"({"email":"alice@example.test","name":"Alice"})";
    const std::string bob_json =
        R"({"email":"bob@example.test","name":"Bob"})";
    const std::vector<uint8_t> alice_version(alice_json.begin(), alice_json.end());
    const std::vector<uint8_t> bob_version(bob_json.begin(), bob_json.end());
    EXPECT_EQ(
        storage_->get(entityKey("users", "alice")),
        std::optional<std::vector<uint8_t>>(alice_version));
    EXPECT_EQ(
        storage_->get(entityKey("users", "bob")),
        std::optional<std::vector<uint8_t>>(bob_version));
    themis::MVCCStore mvcc_store(storage_);
    auto mvcc_read = storage_->beginTransaction();
    ASSERT_TRUE(mvcc_read);
    const auto commit_timestamp =
        themis::HLCTimestamp::fromUnixNanoseconds(123);
    const themis::MVCCStore::VersionIdentity identity{
        "coordinator-a", "transaction-a"};
    EXPECT_EQ(
        mvcc_store.getVersionInTxn(
            *mvcc_read, entityKey("users", "alice"), commit_timestamp, identity),
        std::optional<std::vector<uint8_t>>(alice_version));
    EXPECT_EQ(
        mvcc_store.getVersionInTxn(
            *mvcc_read, entityKey("users", "bob"), commit_timestamp, identity),
        std::optional<std::vector<uint8_t>>(bob_version));
    const auto deleted_version = mvcc_store.getVersionInTxn(
        *mvcc_read, entityKey("users", "obsolete"), commit_timestamp, identity);
    ASSERT_TRUE(deleted_version.has_value());
    EXPECT_TRUE(deleted_version->empty());
    mvcc_read->rollback();
    mvcc_read.reset();

    const auto persisted_before = contents(*storage_);
    ASSERT_NE(std::find_if(
                  persisted_before.begin(), persisted_before.end(),
                  [](const auto& item) {
                      return item.first.starts_with(
                          "themisdb.raft.2pc-receipt.v1:");
                  }),
              persisted_before.end());

    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    const auto externally_changed = std::vector<uint8_t>{
        '{', '"', 'n', 'a', 'm', 'e', '"', ':', '"', 'X', '"', '}'};
    ASSERT_TRUE(storage_->put(entityKey("users", "alice"), externally_changed));
    raft_log.setCommitIndex(2);
    const auto retry = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(retry.status, RaftDbStateMachine::Status::APPLIED) << retry.error;
    ASSERT_TRUE(retry.watermark.has_value());
    EXPECT_EQ(retry.watermark->index, 2);
    EXPECT_EQ(storage_->get(entityKey("users", "alice")),
              std::optional<std::vector<uint8_t>>(externally_changed));
    ASSERT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
    EXPECT_FALSE(storage_->get(entityKey("users", "obsolete")).has_value());
    themis::MVCCStore reopened_mvcc_store(storage_);
    auto reopened_mvcc_read = storage_->beginTransaction();
    ASSERT_TRUE(reopened_mvcc_read);
    const auto reopened_commit_timestamp =
        themis::HLCTimestamp::fromUnixNanoseconds(123);
    const themis::MVCCStore::VersionIdentity reopened_identity{
        "coordinator-a", "transaction-a"};
    const std::string original_alice_json =
        R"({"email":"alice@example.test","name":"Alice"})";
    const std::vector<uint8_t> original_alice_version(
        original_alice_json.begin(), original_alice_json.end());
    EXPECT_EQ(
        reopened_mvcc_store.getVersionInTxn(
            *reopened_mvcc_read, entityKey("users", "alice"),
            reopened_commit_timestamp, reopened_identity),
        std::optional<std::vector<uint8_t>>(original_alice_version));
    const auto reopened_tombstone = reopened_mvcc_store.getVersionInTxn(
        *reopened_mvcc_read, entityKey("users", "obsolete"),
        reopened_commit_timestamp, reopened_identity);
    ASSERT_TRUE(reopened_tombstone.has_value());
    EXPECT_TRUE(reopened_tombstone->empty());
    reopened_mvcc_read->rollback();
}

TEST_F(RaftDbStateMachineTest,
       CheckpointCapturesExactCommittedBoundaryAndRestoresTwoPhaseCommitState) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    RaftLog raft_log((database_directory_ / "snapshot-checkpoint.wal").string());
    raft_log.persistHardState(1, {});
    const auto batch_command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "snapshot-transaction", 123,
            {{Operation::Type::PUT, "users", "snapshot-user",
              R"({"email":"snapshot@example.test","name":"Snapshot"})"}});
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, batch_command}), 1U);
    raft_log.setCommitIndex(1);
    const auto batch_applied = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(batch_applied.status, RaftDbStateMachine::Status::APPLIED)
        << batch_applied.error;

    const auto checkpoint_path = database_directory_ / "db-checkpoint";
    const auto checkpoint = machine_->createCheckpointAtRaftBoundary(
        raft_log, 1, 1, checkpoint_path.string());
    ASSERT_EQ(checkpoint.status, RaftDbStateMachine::Status::READY)
        << checkpoint.error;
    ASSERT_TRUE(checkpoint.watermark.has_value());
    EXPECT_EQ(checkpoint.watermark->index, 1U);
    EXPECT_EQ(checkpoint.watermark->term, 1U);

    const auto later_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "later-user", R"({"email":"later@example.test"})");
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, later_command}), 2U);
    raft_log.setCommitIndex(2);
    const auto later_applied = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(later_applied.status, RaftDbStateMachine::Status::APPLIED)
        << later_applied.error;
    ASSERT_TRUE(storage_->get(entityKey("users", "later-user")).has_value());

    themis::RocksDBWrapper::Config restored_config;
    restored_config.db_path = (database_directory_ / "restored-db").string();
    auto restored_storage =
        std::make_shared<themis::RocksDBWrapper>(restored_config);
    ASSERT_TRUE(restored_storage->restoreFromCheckpoint(checkpoint_path.string()));
    auto restored_index =
        std::make_shared<themis::SecondaryIndexManager>(*restored_storage);
    RaftDbStateMachine restored_machine(
        restored_storage, restored_index,
        RaftDbStateMachine::Config{"group-a", "generation-a"});

    const auto restored_watermark = restored_machine.getAppliedWatermark();
    ASSERT_EQ(restored_watermark.status, RaftDbStateMachine::Status::READY)
        << restored_watermark.error;
    ASSERT_TRUE(restored_watermark.watermark.has_value());
    EXPECT_EQ(restored_watermark.watermark->index, 1U);
    EXPECT_EQ(restored_watermark.watermark->term, 1U);
    EXPECT_EQ(restored_watermark.watermark->database_generation, "generation-a");

    const std::string snapshot_json =
        R"({"email":"snapshot@example.test","name":"Snapshot"})";
    const std::vector<uint8_t> snapshot_bytes(
        snapshot_json.begin(), snapshot_json.end());
    EXPECT_EQ(restored_storage->get(entityKey("users", "snapshot-user")),
              std::optional<std::vector<uint8_t>>(snapshot_bytes));
    EXPECT_FALSE(
        restored_storage->get(entityKey("users", "later-user")).has_value());

    const auto receipt = restored_machine.getTwoPhaseCommitReceipt(
        "coordinator-a", "snapshot-transaction");
    ASSERT_EQ(receipt.status, RaftDbStateMachine::Status::READY) << receipt.error;
    ASSERT_TRUE(receipt.receipt.has_value());
    EXPECT_EQ(receipt.receipt->first_index, 1U);
    EXPECT_EQ(receipt.receipt->first_term, 1U);

    const auto indexed = restored_index->scanKeysEqual(
        "users", "email", "snapshot@example.test");
    ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
    ASSERT_EQ(indexed.second.size(), 1U);
    EXPECT_EQ(indexed.second.front(), "snapshot-user");

    themis::MVCCStore restored_mvcc(restored_storage);
    auto mvcc_read = restored_storage->beginTransaction();
    ASSERT_TRUE(mvcc_read);
    const auto snapshot_version = restored_mvcc.getVersionInTxn(
        *mvcc_read, entityKey("users", "snapshot-user"),
        themis::HLCTimestamp::fromUnixNanoseconds(123),
        themis::MVCCStore::VersionIdentity{
            "coordinator-a", "snapshot-transaction"});
    EXPECT_EQ(snapshot_version,
              std::optional<std::vector<uint8_t>>(snapshot_bytes));
    mvcc_read->rollback();
}

TEST_F(RaftDbStateMachineTest,
       CheckpointRejectsInvalidBoundaryAndDoesNotReplaceExistingDestination) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "checkpoint-user", R"({"name":"Checkpoint"})");
    RaftLog raft_log((database_directory_ / "checkpoint-validation.wal").string());
    raft_log.persistHardState(1, {});
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, command}), 1U);

    const auto checkpoint_path = database_directory_ / "must-not-exist";
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  raft_log, 1, 1, checkpoint_path.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(std::filesystem::exists(checkpoint_path));

    raft_log.setCommitIndex(1);
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  raft_log, 1, 1, checkpoint_path.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(std::filesystem::exists(checkpoint_path));

    const auto applied = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::APPLIED) << applied.error;
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  raft_log, 1, 2, checkpoint_path.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(std::filesystem::exists(checkpoint_path));

    const auto nested_path =
        std::filesystem::path(storage_->getConfig().db_path) /
        "nested-checkpoint";
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  raft_log, 1, 1, nested_path.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(std::filesystem::exists(nested_path));

    ASSERT_TRUE(std::filesystem::create_directory(checkpoint_path));
    const auto sentinel_path = checkpoint_path / "do-not-remove";
    {
        std::ofstream sentinel(sentinel_path);
        ASSERT_TRUE(sentinel.is_open());
        sentinel << "preserve";
    }
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  raft_log, 1, 1, checkpoint_path.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_TRUE(std::filesystem::exists(sentinel_path));

    RaftLog volatile_log;
    ASSERT_EQ(volatile_log.append(LogEntry{1, 1, command}), 1U);
    volatile_log.setCommitIndex(1);
    const auto volatile_checkpoint = database_directory_ / "volatile-checkpoint";
    EXPECT_EQ(machine_->createCheckpointAtRaftBoundary(
                  volatile_log, 1, 1, volatile_checkpoint.string()).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(std::filesystem::exists(volatile_checkpoint));
}

TEST_F(RaftDbStateMachineTest, TwoPhaseCommitBatchRollsBackAllMutationsOnFailure) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);
    ASSERT_TRUE(secondary_index_->put(
        "users",
        themis::BaseEntity::fromFields(
            "existing",
            {{"email", std::string("occupied@example.test")}})).ok);
    const auto command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-atomic", 123,
            {{Operation::Type::PUT, "users", "alice",
              R"({"email":"free@example.test"})"},
             {Operation::Type::PUT, "users", "bob",
              R"({"email":"occupied@example.test"})"}});

    const auto rejected =
        machine_->applyCommittedEntry(LogEntry{1, 1, command});
    EXPECT_EQ(rejected.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    EXPECT_TRUE(storage_->get(entityKey("users", "existing")).has_value());
    themis::MVCCStore mvcc_store(storage_);
    auto mvcc_read = storage_->beginTransaction();
    ASSERT_TRUE(mvcc_read);
    const themis::MVCCStore::VersionIdentity identity{
        "coordinator-a", "transaction-atomic"};
    const auto timestamp = themis::HLCTimestamp::fromUnixNanoseconds(123);
    EXPECT_FALSE(mvcc_store.getVersionInTxn(
        *mvcc_read, entityKey("users", "alice"), timestamp, identity).has_value());
    EXPECT_FALSE(mvcc_store.getVersionInTxn(
        *mvcc_read, entityKey("users", "bob"), timestamp, identity).has_value());
    mvcc_read->rollback();
    const auto persisted = contents(*storage_);
    EXPECT_EQ(std::find_if(
                  persisted.begin(), persisted.end(),
                  [](const auto& item) {
                      return item.first.starts_with(
                          "themisdb.raft.2pc-receipt.v1:");
                  }),
              persisted.end());
    const auto indexed = secondary_index_->scanKeysEqual(
        "users", "email", "free@example.test");
    ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
    EXPECT_TRUE(indexed.second.empty());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, TwoPhaseCommitBatchRejectsConflictingRetry) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const std::vector<Operation> original{
        {Operation::Type::PUT, "users", "alice", R"({"b":2,"a":1})"}
    };
    const auto command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 123, original);
    ASSERT_EQ(
        machine_->applyCommittedEntry(LogEntry{1, 1, command}).status,
        RaftDbStateMachine::Status::APPLIED);

    const auto changed_payload =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 123,
            {{Operation::Type::PUT, "users", "alice", R"({"a":9,"b":2})"}});
    const auto changed_timestamp =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 124, original);
    for (const auto& conflict : {changed_payload, changed_timestamp}) {
        const auto rejected =
            machine_->applyCommittedEntry(LogEntry{1, 2, conflict});
        EXPECT_EQ(rejected.status, RaftDbStateMachine::Status::REJECTED);
    }

    const std::vector<Operation> reordered{
        {Operation::Type::PUT, "users", "alice", R"({"a":1,"b":2})"}
    };
    const auto canonical_retry =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 123, reordered);
    const auto retry =
        machine_->applyCommittedEntry(LogEntry{1, 2, canonical_retry});
    ASSERT_EQ(retry.status, RaftDbStateMachine::Status::APPLIED) << retry.error;
    ASSERT_TRUE(retry.watermark.has_value());
    EXPECT_EQ(retry.watermark->index, 2);
}

TEST_F(RaftDbStateMachineTest, TwoPhaseCommitBatchRollsBackOnMvccIdentityConflict) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto first_command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 123,
            {{Operation::Type::PUT, "users", "alice", R"({"name":"first"})"}});
    const auto first =
        machine_->applyCommittedEntry(LogEntry{1, 1, first_command});
    ASSERT_EQ(first.status, RaftDbStateMachine::Status::APPLIED) << first.error;
    const auto original_entity = storage_->get(entityKey("users", "alice"));
    ASSERT_TRUE(original_entity.has_value());

    const auto conflicting_command =
        RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-b", 123,
            {{Operation::Type::PUT, "users", "alice", R"({"name":"second"})"}});
    const auto conflicting =
        machine_->applyCommittedEntry(LogEntry{1, 2, conflicting_command});
    EXPECT_EQ(conflicting.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(storage_->get(entityKey("users", "alice")), original_entity);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);

    themis::MVCCStore mvcc_store(storage_);
    auto mvcc_read = storage_->beginTransaction();
    ASSERT_TRUE(mvcc_read);
    const auto timestamp = themis::HLCTimestamp::fromUnixNanoseconds(123);
    const auto first_identity_version = std::string(R"({"name":"first"})");
    const std::vector<uint8_t> expected_first(
        first_identity_version.begin(), first_identity_version.end());
    EXPECT_EQ(
        mvcc_store.getVersionInTxn(
            *mvcc_read, entityKey("users", "alice"), timestamp,
            {"coordinator-a", "transaction-a"}),
        std::optional<std::vector<uint8_t>>(expected_first));
    EXPECT_FALSE(mvcc_store.getVersionInTxn(
        *mvcc_read, entityKey("users", "alice"), timestamp,
        {"coordinator-a", "transaction-b"}).has_value());
    mvcc_read->rollback();
}

TEST_F(RaftDbStateMachineTest, TwoPhaseCommitBatchValidationIsStrict) {
    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 0,
            {{Operation::Type::ERASE, "users", "alice", {}}}),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 1,
            {{Operation::Type::ERASE, "users", "alice", {}},
             {Operation::Type::ERASE, "users", "alice", {}}}),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 1,
            {{Operation::Type::ERASE, "users:alias", "alice", {}}}),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 1,
            {{Operation::Type::ERASE, "users", "alice:alias", {}}}),
        std::invalid_argument);
    std::vector<Operation> too_many;
    too_many.reserve(
        RaftDbStateMachine::kMaxTwoPhaseCommitBatchOperations + 1);
    for (std::size_t i = 0;
         i <= RaftDbStateMachine::kMaxTwoPhaseCommitBatchOperations;
         ++i) {
        too_many.push_back(
            {Operation::Type::ERASE, "users",
             "entity-" + std::to_string(i), {}});
    }
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 1, too_many),
        std::invalid_argument);
    EXPECT_THROW(
        (void)RaftDbStateMachine::encodeTwoPhaseCommitBatchCommand(
            "coordinator-a", "transaction-a", 1,
            {{Operation::Type::PUT, "users", "large",
              "{\"padding\":\"" +
                  std::string(
                      themisdb::sharding::RaftAppendEntriesLimits::
                          max_command_bytes,
                      'x') +
                  "\"}"}}),
        std::invalid_argument);

    const std::string duplicate_operation_field =
        "themisdb.db.2pc-batch.v1:{\"schema_version\":1,"
        "\"coordinator_id\":\"coordinator-a\",\"transaction_id\":\"transaction-a\","
        "\"commit_timestamp_ns\":1,\"operations\":[{\"operation\":\"delete\","
        "\"operation\":\"put\",\"table\":\"users\",\"primary_key\":\"alice\"}]}";
    const auto rejected = machine_->applyCommittedEntry(
        LogEntry{1, 1, duplicate_operation_field});
    EXPECT_EQ(rejected.status, RaftDbStateMachine::Status::REJECTED);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, PutDeleteReplayAndRestartPreserveAppliedBoundary) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    const auto put_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"alice@example.test","name":"Alice"})");
    const LogEntry put_entry{1, 1, put_command};
    const auto applied = machine_->applyCommittedEntry(put_entry);
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::APPLIED) << applied.error;
    ASSERT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    ASSERT_TRUE(applied.watermark.has_value());
    EXPECT_EQ(applied.watermark->index, 1);
    EXPECT_EQ(applied.watermark->term, 1);

    const auto replay = machine_->applyCommittedEntry(put_entry);
    EXPECT_EQ(replay.status, RaftDbStateMachine::Status::ALREADY_APPLIED);

    const auto conflict_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"other@example.test","name":"Alice"})");
    const auto conflict = machine_->applyCommittedEntry(
        LogEntry{1, 1, conflict_command});
    EXPECT_EQ(conflict.status, RaftDbStateMachine::Status::REJECTED);
    const auto conflict_watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(conflict_watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(conflict_watermark.watermark.has_value());
    EXPECT_EQ(conflict_watermark.watermark->index, 1);

    const auto delete_command =
        RaftDbStateMachine::encodeEntityDeleteCommand("users", "alice");
    const auto deleted = machine_->applyCommittedEntry(LogEntry{1, 2, delete_command});
    ASSERT_EQ(deleted.status, RaftDbStateMachine::Status::APPLIED) << deleted.error;
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto deleted_index = secondary_index_->scanKeysEqual(
        "users", "email", "alice@example.test");
    ASSERT_TRUE(deleted_index.first.ok) << deleted_index.first.message;
    EXPECT_TRUE(deleted_index.second.empty());

    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    const auto recovered = machine_->getAppliedWatermark();
    ASSERT_EQ(recovered.status, RaftDbStateMachine::Status::READY) << recovered.error;
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->database_generation, "generation-a");
    EXPECT_EQ(recovered.watermark->index, 2);
    EXPECT_EQ(recovered.watermark->term, 1);
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
}

TEST_F(RaftDbStateMachineTest, VolatileJournalCannotAdvanceDurableDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog log;
    const auto empty = machine_->applyCommittedEntries(log);
    EXPECT_EQ(empty.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(empty.error.empty());

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(log.append(LogEntry{1, 1, command}), 1);
    log.setCommitIndex(1);
    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, UnhealthyJournalCannotAdvanceDurableDatabase) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto path = database_directory_ / "unhealthy.wal";
    RaftLog log(path.string());
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(log.append(LogEntry{1, 1, command}), 1);
    log.setCommitIndex(1);

    // Replace the closed journal file with a directory so the next durable
    // append fails and the real journal latches its persistence failure.
    std::filesystem::rename(path, database_directory_ / "saved.wal");
    ASSERT_TRUE(std::filesystem::create_directory(path));
    EXPECT_THROW(log.append(LogEntry{1, 2, command}), std::exception);
    ASSERT_FALSE(log.isPersistenceHealthy());

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "alice")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsVolatileJournalBeforePublishingGroup) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST(RaftDbStateMachineFederationTest, EnforcesPinnedMembershipBeforeInitialization) {
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.static_federation_config = makeFederationConfig(
        "authority-a", {"node-a"});
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("unconfigured", {"node-a"}));
    EXPECT_FALSE(manager.initializeShard(
        "authority-a", {"node-a", "node-b"}));
    EXPECT_TRUE(manager.initializeShard("authority-a", {"node-a"}));
}

TEST(RaftDbStateMachineFederationTest, RequiresVerifiedPeerConfigurationForVoterGroups) {
    RaftShardManager::Config config;
    config.replication_factor = 2;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.static_federation_config = makeFederationConfig(
        "authority-a", {"node-a", "node-b"});
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard(
        "authority-a", {"node-a", "node-b"}));
}

TEST_F(RaftDbStateMachineTest, AppliesOnlyCommittedPrefixAndResumesWhenCommitAdvances) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const auto first_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    const auto second_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"Bob"})");
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, first_command}), 1);
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, second_command}), 2);
    raft_log.setCommitIndex(1);

    const auto first_drain = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(first_drain.status, RaftDbStateMachine::Status::APPLIED)
        << first_drain.error;
    ASSERT_TRUE(first_drain.watermark.has_value());
    EXPECT_EQ(first_drain.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());

    EXPECT_EQ(machine_->applyCommittedEntries(raft_log).status,
              RaftDbStateMachine::Status::READY);

    raft_log.setCommitIndex(2);
    const auto second_drain = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(second_drain.status, RaftDbStateMachine::Status::APPLIED)
        << second_drain.error;
    ASSERT_TRUE(second_drain.watermark.has_value());
    EXPECT_EQ(second_drain.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
}

TEST_F(RaftDbStateMachineTest, ReplayRejectsConflictingAppliedBoundaryBeforeNewEntries) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto applied_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, applied_command}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto conflicting_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"different"})");
    const auto next_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"must-not-replay"})");

    for (const bool different_term : {false, true}) {
        SCOPED_TRACE(different_term);
        RaftLog log((database_directory_ /
            (different_term ? "different-term.wal" : "different-command.wal")).string());
        log.append(LogEntry{different_term ? 2u : 1u, 1,
                            different_term ? applied_command : conflicting_command});
        log.append(LogEntry{2, 2, next_command});
        log.setCommitIndex(2);
        const auto result = machine_->applyCommittedEntries(log);
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
        EXPECT_FALSE(result.error.empty());
        EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 1);
    }
}

TEST_F(RaftDbStateMachineTest, ReplayRejectsCompactedAppliedBoundaryWithoutProof) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    const auto next = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"must-not-replay"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    RaftLog log((database_directory_ / "compacted.wal").string());
    log.append(LogEntry{1, 1, first});
    log.setCommitIndex(1);
    log.compactUpTo(1, 1);
    log.append(LogEntry{1, 2, next});
    log.setCommitIndex(2);

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_FALSE(result.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ReplayChecksBoundaryEvenWhenAlreadyCaughtUp) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, command}).status,
              RaftDbStateMachine::Status::APPLIED);
    RaftLog log((database_directory_ / "caught-up.wal").string());
    log.append(LogEntry{1, 1, RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"different"})")});
    log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsConflictingAppliedBoundaryBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto applied = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, applied}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto raft_path = (database_directory_ / "conflicting-boundary.wal").string();
    {
        RaftLog log(raft_path);
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, RaftDbStateMachine::encodeEntityPutCommand(
            "users", "alice", R"({"name":"different"})")});
        log.append(LogEntry{1, 2, RaftDbStateMachine::encodeEntityPutCommand(
            "users", "bob", R"({"name":"must-not-replay"})")});
        log.setCommitIndex(2);
    }
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ManagerRestartsWithMatchingBoundaryAndReplaysNextEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"original"})");
    const auto next = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"name":"replayed"})");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    const auto raft_path = (database_directory_ / "matching-boundary.wal").string();
    {
        RaftLog log(raft_path);
        log.persistHardState(1, {});
        log.append(LogEntry{1, 1, first});
        log.append(LogEntry{1, 2, next});
        log.setCommitIndex(2);
    }
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    ASSERT_NE(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
    EXPECT_TRUE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 2);
}

TEST_F(RaftDbStateMachineTest, IndependentReplicasConvergeAfterQuorumLoss) {
    struct Replica {
        std::shared_ptr<themis::RocksDBWrapper> storage;
        std::shared_ptr<themis::SecondaryIndexManager> index;
        std::shared_ptr<RaftDbStateMachine> machine;
        std::unique_ptr<RaftShardManager> manager;
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
    };
    const std::vector<std::string> members{"node-a", "node-b", "node-c"};
    std::vector<Replica> replicas;
    replicas.reserve(members.size());
    for (const auto& member : members) {
        const auto root = database_directory_ / member;
        std::filesystem::create_directories(root);
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = (root / "db").string();
        Replica replica;
        replica.storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
        ASSERT_TRUE(replica.storage->open());
        replica.index = std::make_shared<themis::SecondaryIndexManager>(*replica.storage);
        replica.machine = std::make_shared<RaftDbStateMachine>(
            replica.storage, replica.index,
            RaftDbStateMachine::Config{"group-a", "generation-a"});
        ASSERT_EQ(replica.machine->initializeEmptyDatabase().status,
                  RaftDbStateMachine::Status::READY);
        ASSERT_TRUE(replica.index->createIndex("users", "email", true).ok);

        RaftShardManager::Config config;
        config.replication_factor = 3;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = member;
        config.raft_config.raft_config.persistence_path = (root / "raft.wal").string();
        config.raft_db_state_machine_resolver =
            [state_machine = replica.machine](const std::string&) { return state_machine; };
        replica.manager = std::make_unique<RaftShardManager>(config);
        ASSERT_TRUE(replica.manager->initializeShard("group-a", members));
        replica.raft = replica.manager->getRaftInstance("group-a");
        ASSERT_NE(replica.raft, nullptr);
        replicas.push_back(std::move(replica));
    }

    auto& leader = *replicas[0].raft;
    leader.getRaftState().becomeCandidate();
    themisdb::sharding::VoteRequest vote{};
    vote.candidate_id = "node-a";
    vote.term = leader.getCurrentTerm();
    const auto response = replicas[1].raft->getRaftState().handleVoteRequest(vote);
    ASSERT_TRUE(response.vote_granted);
    ASSERT_EQ(response.term, vote.term);
    leader.getRaftState().receiveVote("node-b", response.vote_granted, vote.term);
    ASSERT_TRUE(leader.isLeader());

    bool connected = true;
    leader.setReplicationCallback(
        [&](const std::string& peer, const themisdb::sharding::AppendEntriesRequest& request) {
            if (connected) {
                for (size_t i = 1; i < members.size(); ++i) {
                    if (peer == members[i]) {
                        return replicas[i].raft->getRaftState().handleAppendEntries(request);
                    }
                }
            }
            return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
        });

    const auto alice = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"alice@example.test"})");
    const auto bob = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"email":"bob@example.test"})");
    const auto carol = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "carol", R"({"email":"carol@example.test"})");
    ASSERT_EQ(leader.proposeWithIndex(alice), std::optional<uint64_t>{1});
    connected = false;
    EXPECT_FALSE(leader.proposeWithIndex(bob).has_value());
    EXPECT_EQ(leader.getRaftState().getLog().getCommitIndex(), 1);
    for (const auto& replica : replicas) {
        EXPECT_FALSE(replica.storage->get(entityKey("users", "bob")).has_value());
    }
    connected = true;
    ASSERT_EQ(leader.proposeWithIndex(carol), std::optional<uint64_t>{3});
    const auto& leader_log = leader.getRaftState().getLog();
    for (size_t i = 1; i < replicas.size(); ++i) {
        themisdb::sharding::AppendEntriesRequest catch_up;
        catch_up.term = leader.getCurrentTerm();
        catch_up.leader_id = "node-a";
        catch_up.leader_commit = 3;
        for (uint64_t index = 1; index <= 3; ++index) {
            const auto entry = leader_log.getEntry(index);
            ASSERT_TRUE(entry.has_value());
            catch_up.entries.push_back(*entry);
        }
        EXPECT_TRUE(replicas[i].raft->getRaftState().handleAppendEntries(catch_up).success);
    }
    for (const auto& replica : replicas) {
        const auto watermark = replica.machine->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 3);
        EXPECT_EQ(watermark.watermark->term, 1);
        for (const auto& key : {"alice", "bob", "carol"}) {
            const auto expected = replicas[0].storage->get(entityKey("users", key));
            const auto actual = replica.storage->get(entityKey("users", key));
            ASSERT_TRUE(expected.has_value());
            ASSERT_TRUE(actual.has_value());
            EXPECT_EQ(*actual, *expected);
            const auto email = std::string(key) + "@example.test";
            const auto indexed = replica.index->scanKeysEqual("users", "email", email);
            ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
            EXPECT_EQ(indexed.second, std::vector<std::string>{key});
        }
    }

    auto& restarted = replicas[2];
    restarted.raft.reset();
    restarted.manager.reset();
    restarted.machine.reset();
    restarted.index.reset();
    restarted.storage->close();
    restarted.storage.reset();

    themis::RocksDBWrapper::Config reopened_config;
    reopened_config.db_path = (database_directory_ / "node-c" / "db").string();
    restarted.storage = std::make_shared<themis::RocksDBWrapper>(reopened_config);
    ASSERT_TRUE(restarted.storage->open());
    restarted.index = std::make_shared<themis::SecondaryIndexManager>(*restarted.storage);
    restarted.machine = std::make_shared<RaftDbStateMachine>(
        restarted.storage, restarted.index,
        RaftDbStateMachine::Config{"group-a", "generation-a"});
    RaftShardManager::Config config;
    config.replication_factor = 3;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-c";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "node-c" / "raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = restarted.machine](const std::string&) { return state_machine; };
    restarted.manager = std::make_unique<RaftShardManager>(config);
    ASSERT_TRUE(restarted.manager->initializeShard("group-a", members));
    const auto recovered = restarted.machine->getAppliedWatermark();
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->index, 3);
    for (const auto& key : {"alice", "bob", "carol"}) {
        const auto expected = replicas[0].storage->get(entityKey("users", key));
        const auto actual = restarted.storage->get(entityKey("users", key));
        ASSERT_TRUE(expected.has_value());
        ASSERT_TRUE(actual.has_value());
        EXPECT_EQ(*actual, *expected);
        const auto indexed = restarted.index->scanKeysEqual(
            "users", "email", std::string(key) + "@example.test");
        ASSERT_TRUE(indexed.first.ok) << indexed.first.message;
        EXPECT_EQ(indexed.second, std::vector<std::string>{key});
    }
}

TEST_F(RaftDbStateMachineTest, ValidatesAndAdvancesAcrossCommittedTwoPhaseCommitEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const std::string decision_command =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-a\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123}";
    const auto entity_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"name":"Alice"})");
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, decision_command}), 1);
    ASSERT_EQ(raft_log.append(LogEntry{1, 2, entity_command}), 2);
    raft_log.setCommitIndex(2);

    const auto result = machine_->applyCommittedEntries(raft_log);
    ASSERT_EQ(result.status, RaftDbStateMachine::Status::APPLIED) << result.error;
    ASSERT_TRUE(result.watermark.has_value());
    EXPECT_EQ(result.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "alice")).has_value());
}

TEST_F(RaftDbStateMachineTest, RejectsMalformedTwoPhaseCommitEntryWithoutAdvancingWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    ASSERT_EQ(raft_log.append(LogEntry{
                  1, 1, "themisdb.2pc.decision.v1:{malformed"}),
              1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(result.error.empty());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, RejectsAmbiguousOrOversizedTwoPhaseCommitEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const std::string duplicate_group =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-b\",\"raft_group_id\":\"group-a\","
        "\"coordinator_id\":\"coordinator-a\",\"transaction_id\":\"transaction-a\","
        "\"decision\":\"commit\",\"commit_timestamp_ns\":123}";
    const std::string unexpected_field =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-a\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123,\"ignored\":true}";
    const std::string oversized =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-a\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123,\"padding\":\"" +
        std::string(
            themisdb::sharding::RaftAppendEntriesLimits::max_command_bytes + 1,
            'x') + "\"}";

    for (const auto& command : {duplicate_group, unexpected_field, oversized}) {
        const auto result = machine_->applyCommittedEntry(LogEntry{1, 1, command});
        EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED) << result.error;
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 0);
    }
}

TEST_F(RaftDbStateMachineTest, DecisionStoreAndDbRejectAmbiguousCommittedEntryAlike) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "decision-parity.wal").string();
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().startElection();
    ASSERT_TRUE(raft->isLeader());
    themis::sharding::RaftTwoPhaseCommitDecisionStore store(raft, "group-a");

    const std::string valid =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-a\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123}";
    ASSERT_EQ(raft->proposeWithIndex(valid), std::optional<uint64_t>{1});
    const auto valid_authority =
        store.lookup()("coordinator-a", "transaction-a");
    ASSERT_TRUE(valid_authority.has_value());
    EXPECT_TRUE(valid_authority->commit);
    EXPECT_EQ(valid_authority->commit_timestamp_ns, 123);
    const auto valid_db =
        machine_->applyCommittedEntries(raft->getRaftState().getLog());
    ASSERT_EQ(valid_db.status, RaftDbStateMachine::Status::APPLIED) << valid_db.error;

    const std::string duplicate_group =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-b\",\"raft_group_id\":\"group-a\","
        "\"coordinator_id\":\"coordinator-a\",\"transaction_id\":\"transaction-b\","
        "\"decision\":\"commit\",\"commit_timestamp_ns\":124}";
    ASSERT_EQ(raft->proposeWithIndex(duplicate_group), std::optional<uint64_t>{2});
    EXPECT_THROW(
        (void)store.lookup()("coordinator-a", "transaction-b"),
        std::runtime_error);
    EXPECT_THROW(
        (void)store.captureSnapshotState(2, raft->getCurrentTerm()),
        std::runtime_error);

    const auto rejected_db =
        machine_->applyCommittedEntries(raft->getRaftState().getLog());
    EXPECT_EQ(rejected_db.status, RaftDbStateMachine::Status::REJECTED);
    const auto persisted = machine_->getAppliedWatermark();
    ASSERT_EQ(persisted.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(persisted.watermark.has_value());
    EXPECT_EQ(persisted.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, RejectsForeignGroupTwoPhaseCommitEntry) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    const std::string decision_command =
        "themisdb.2pc.decision.v1:{\"schema\":\"themisdb.2pc.decision.v1\","
        "\"raft_group_id\":\"group-b\",\"coordinator_id\":\"coordinator-a\","
        "\"transaction_id\":\"transaction-a\",\"decision\":\"commit\","
        "\"commit_timestamp_ns\":123}";
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, decision_command}), 1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_NE(result.error.find("different group"), std::string::npos);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, RejectsUnsupportedCommandTypeWithoutAdvancingWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftLog raft_log((database_directory_ / "raft.wal").string());
    ASSERT_EQ(raft_log.append(LogEntry{1, 1, "unknown.command.v1:{}"}), 1);
    raft_log.setCommitIndex(1);

    const auto result = machine_->applyCommittedEntries(raft_log);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_NE(result.error.find("unsupported command type"), std::string::npos);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, OwnerCommittedTransitionsDuplicatesAndRestartReplay) {
    using Outcome = RaftDbStateMachine::OwnerOutcome;
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const RaftDbStateMachine::OwnerKey other{"tenant-b", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto moved = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 2, "owner-b", "owner-c");
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto path = (database_directory_ / "owner-raft.wal").string();
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = path;
    {
        config.raft_db_state_machine_resolver =
            [state_machine = machine_](const std::string&) { return state_machine; };
        RaftShardManager manager(config);
        ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
        auto raft = manager.getRaftInstance("group-a");
        ASSERT_NE(raft, nullptr);
        raft->getRaftState().becomeCandidate();
        ASSERT_TRUE(raft->isLeader());
        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{1});
        auto state = machine_->getOwnerState(key);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 1);
        EXPECT_EQ(state.owner->owner, "owner-a");
        EXPECT_EQ(state.owner->outcome, Outcome::TRANSITIONED);
        EXPECT_EQ(state.owner->command_index, state.watermark->index);
        EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
                  RaftDbStateMachine::Status::ALREADY_APPLIED);

        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{2});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->outcome, Outcome::DUPLICATE);
        EXPECT_EQ(state.owner->epoch, 1);
        ASSERT_EQ(raft->proposeWithIndex(moved), std::optional<uint64_t>{3});
        ASSERT_EQ(raft->proposeWithIndex(first), std::optional<uint64_t>{4});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 2);
        EXPECT_EQ(state.owner->owner, "owner-b");
        EXPECT_EQ(state.owner->outcome, Outcome::STALE);
        EXPECT_EQ(state.watermark->index, 4);
        ASSERT_EQ(raft->proposeWithIndex(moved), std::optional<uint64_t>{5});
        state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->outcome, Outcome::DUPLICATE);
        EXPECT_EQ(state.owner->command_index, 5);
        const auto absent = machine_->getOwnerState(other);
        EXPECT_EQ(absent.status, RaftDbStateMachine::Status::READY);
        EXPECT_FALSE(absent.owner.has_value());
    }
    config.raft_db_state_machine_resolver = {};
    machine_.reset();
    secondary_index_.reset();
    storage_->close();
    storage_.reset();
    ASSERT_TRUE(openDatabase());
    {
        RaftLog log(path);
        log.persistHardState(2, {});
        ASSERT_EQ(log.append(LogEntry{2, 6, next}), 6);
        log.setCommitIndex(6);
    }
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager recovered(config);
    ASSERT_TRUE(recovered.initializeShard("group-a", {"node-a"}));
    const auto state = machine_->getOwnerState(key);
    ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->epoch, 3);
    EXPECT_EQ(state.owner->owner, "owner-c");
    EXPECT_EQ(state.owner->outcome, Outcome::TRANSITIONED);
    EXPECT_EQ(state.owner->command_index, 6);
    EXPECT_EQ(state.owner->command_term, 2);
    EXPECT_EQ(state.watermark->index, 6);
    EXPECT_EQ(state.watermark->term, 2);
}

TEST_F(RaftDbStateMachineTest, OwnerAppliesOnlyCommittedAndRejectsTermOrReplayConflict) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    RaftLog log((database_directory_ / "owner-prefix.wal").string());
    ASSERT_EQ(log.append(LogEntry{2, 1, first}), 1);
    EXPECT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::READY);
    EXPECT_FALSE(machine_->getOwnerState(key).owner.has_value());
    log.setCommitIndex(1);
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 1, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 2, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 3, next}).status,
              RaftDbStateMachine::Status::REJECTED);
    const auto state = machine_->getOwnerState(key);
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->owner, "owner-a");
    EXPECT_EQ(state.owner->epoch, 1);
    EXPECT_EQ(state.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, OwnerTransitionSurvivesInProcessRaftLeaderChange) {
    struct Replica {
        std::shared_ptr<themis::RocksDBWrapper> storage;
        std::shared_ptr<themis::SecondaryIndexManager> index;
        std::shared_ptr<RaftDbStateMachine> machine;
        std::unique_ptr<RaftShardManager> manager;
        std::shared_ptr<themisdb::sharding::RaftConsensus> raft;
    };
    const std::vector<std::string> members{"node-a", "node-b", "node-c"};
    std::vector<Replica> replicas;
    replicas.reserve(members.size());
    for (const auto& member : members) {
        const auto root = database_directory_ / member;
        std::filesystem::create_directories(root);
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = (root / "db").string();
        Replica replica;
        replica.storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
        ASSERT_TRUE(replica.storage->open());
        replica.index = std::make_shared<themis::SecondaryIndexManager>(*replica.storage);
        replica.machine = std::make_shared<RaftDbStateMachine>(
            replica.storage, replica.index, RaftDbStateMachine::Config{"group-a", "generation-a"});
        ASSERT_EQ(replica.machine->initializeEmptyDatabase().status,
                  RaftDbStateMachine::Status::READY);
        RaftShardManager::Config config;
        config.replication_factor = 3;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = member;
        config.raft_config.raft_config.persistence_path = (root / "raft.wal").string();
        config.raft_db_state_machine_resolver =
            [machine = replica.machine](const std::string&) { return machine; };
        replica.manager = std::make_unique<RaftShardManager>(config);
        ASSERT_TRUE(replica.manager->initializeShard("group-a", members));
        replica.raft = replica.manager->getRaftInstance("group-a");
        ASSERT_NE(replica.raft, nullptr);
        replicas.push_back(std::move(replica));
    }

    auto elect = [&](size_t candidate, size_t voter) {
        auto& raft = *replicas[candidate].raft;
        raft.getRaftState().becomeCandidate();
        themisdb::sharding::VoteRequest request{};
        request.candidate_id = members[candidate];
        request.term = raft.getCurrentTerm();
        request.last_log_index = raft.getRaftState().getLog().getLastLogIndex();
        request.last_log_term = raft.getRaftState().getLog().getLastLogTerm();
        const auto response = replicas[voter].raft->getRaftState().handleVoteRequest(request);
        ASSERT_TRUE(response.vote_granted);
        raft.getRaftState().receiveVote(members[voter], response.vote_granted, request.term);
        ASSERT_TRUE(raft.isLeader());
    };
    auto wire = [&](size_t leader) {
        replicas[leader].raft->setReplicationCallback(
            [&](const std::string& peer, const themisdb::sharding::AppendEntriesRequest& request) {
                for (size_t i = 0; i < members.size(); ++i) {
                    if (peer == members[i]) {
                        return replicas[i].raft->getRaftState().handleAppendEntries(request);
                    }
                }
                return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
            });
    };
    auto catch_up = [&](size_t leader) {
        const auto& log = replicas[leader].raft->getRaftState().getLog();
        for (size_t i = 0; i < members.size(); ++i) {
            if (i == leader) continue;
            themisdb::sharding::AppendEntriesRequest request;
            request.term = replicas[leader].raft->getCurrentTerm();
            request.leader_id = members[leader];
            request.leader_commit = log.getCommitIndex();
            for (uint64_t index = 1; index <= request.leader_commit; ++index) {
                const auto entry = log.getEntry(index);
                ASSERT_TRUE(entry.has_value());
                request.entries.push_back(*entry);
            }
            ASSERT_TRUE(replicas[i].raft->getRaftState().handleAppendEntries(request).success);
        }
    };
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto moved = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    elect(0, 1);
    const auto unavailable_read =
        replicas[0].manager->readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(unavailable_read.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(unavailable_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(unavailable_read.quorum_barrier_index, 0);
    const auto before_quorum = replicas[0].machine->getAppliedWatermark();
    ASSERT_TRUE(before_quorum.watermark.has_value());
    EXPECT_EQ(before_quorum.watermark->index, 0);
    wire(0);
    ASSERT_EQ(replicas[0].raft->proposeWithIndex(first), std::optional<uint64_t>{1});
    const auto first_read =
        replicas[0].manager->readOwnerStateWithQuorum("group-a", key);
    ASSERT_EQ(first_read.status, RaftDbStateMachine::Status::READY) << first_read.error;
    EXPECT_EQ(first_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::QUORUM_COMMITTED);
    EXPECT_EQ(first_read.quorum_barrier_index, 2);
    ASSERT_TRUE(first_read.owner.has_value());
    EXPECT_EQ(first_read.owner->epoch, 1);
    ASSERT_TRUE(first_read.watermark.has_value());
    EXPECT_EQ(first_read.watermark->index, first_read.quorum_barrier_index);
    catch_up(0);
    elect(1, 2);
    EXPECT_EQ(replicas[1].raft->getCurrentTerm(), 2);
    wire(1);
    ASSERT_EQ(replicas[1].raft->proposeWithIndex(moved), std::optional<uint64_t>{3});
    ASSERT_EQ(replicas[1].raft->proposeWithIndex(first), std::optional<uint64_t>{4});
    const auto moved_read =
        replicas[1].manager->readOwnerStateWithQuorum("group-a", key);
    ASSERT_EQ(moved_read.status, RaftDbStateMachine::Status::READY) << moved_read.error;
    EXPECT_EQ(moved_read.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::QUORUM_COMMITTED);
    EXPECT_EQ(moved_read.quorum_barrier_index, 5);
    ASSERT_TRUE(moved_read.owner.has_value());
    EXPECT_EQ(moved_read.owner->epoch, 2);
    EXPECT_EQ(moved_read.owner->owner, "owner-b");
    catch_up(1);
    for (const auto& replica : replicas) {
        const auto state = replica.machine->getOwnerState(key);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.owner->epoch, 2);
        EXPECT_EQ(state.owner->owner, "owner-b");
        EXPECT_EQ(state.owner->outcome, RaftDbStateMachine::OwnerOutcome::STALE);
        EXPECT_EQ(state.watermark->index, 5);
        EXPECT_EQ(state.watermark->term, 2);
    }
    replicas[1].raft->setReplicationCallback(
        [](const std::string&, const themisdb::sharding::AppendEntriesRequest& request) {
            return themisdb::sharding::AppendEntriesResponse{request.term, false, 0};
        });
    const auto no_quorum =
        replicas[1].manager->readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(no_quorum.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(no_quorum.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(no_quorum.quorum_barrier_index, 0);
    const auto after_failure = replicas[1].machine->getAppliedWatermark();
    ASSERT_TRUE(after_failure.watermark.has_value());
    EXPECT_EQ(after_failure.watermark->index, 5);
    EXPECT_EQ(replicas[1].raft->getRaftState().getLog().getCommitIndex(), 5);
}

TEST_F(RaftDbStateMachineTest, OwnerQuorumReadRejectsMissingLocalApply) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "owner-read-no-apply.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().becomeCandidate();
    ASSERT_TRUE(raft->isLeader());
    raft->setCommittedEntriesCallback({});

    const RaftDbStateMachine::OwnerKey key{
        "tenant-a", "domain-a", std::string(64, 'a')};
    const auto result = manager.readOwnerStateWithQuorum("group-a", key);
    EXPECT_EQ(result.status, RaftDbStateMachine::Status::STORAGE_ERROR);
    EXPECT_EQ(result.consistency,
              RaftDbStateMachine::OwnerReadResult::Consistency::LOCAL_SNAPSHOT);
    EXPECT_EQ(result.quorum_barrier_index, 0);
    ASSERT_TRUE(result.watermark.has_value());
    EXPECT_EQ(result.watermark->index, 0);
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 1);
}

TEST_F(RaftDbStateMachineTest, OwnerReadBarrierRejectsMalformedAndForeignCommands) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const RaftDbStateMachine::OwnerKey key{
        "tenant-a", "domain-a", std::string(64, 'a')};
    const auto valid =
        RaftDbStateMachine::encodeOwnerReadBarrierCommand("group-a", key);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, valid}).status,
              RaftDbStateMachine::Status::APPLIED);

    const std::string prefix = "themisdb.lora.owner.read-barrier.v1:";
    auto invalid_key = key;
    invalid_key.base_model_digest.front() = 'A';
    EXPECT_THROW(
        static_cast<void>(
            RaftDbStateMachine::encodeOwnerReadBarrierCommand("group-a", invalid_key)),
        std::invalid_argument);

    EXPECT_EQ(machine_->applyCommittedEntry(
                  LogEntry{2, 1,
                      prefix + R"({"schema_version":1,"group_id":"group-b","tenant_id":"tenant-a","domain":"domain-a","base_model_digest":")" +
                          std::string(64, 'a') + R"("})"})
                  .status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(
                  LogEntry{2, 1,
                      prefix + R"({"schema_version":1,"group_id":"group-a","tenant_id":"tenant-a","domain":"domain-a","base_model_digest":")" +
                          std::string(64, 'A') + R"("})"})
                  .status,
              RaftDbStateMachine::Status::REJECTED);
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{2, 1, prefix + "{}"}).status,
              RaftDbStateMachine::Status::REJECTED);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, OwnerRejectsMalformedForeignAndDuplicateFields) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto valid = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto foreign = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-b", key, 0, "", "owner-a");
    const std::string prefix = "themisdb.lora.owner.v1:";
    const std::string duplicate =
        prefix + "{\"schema_version\":1,\"group_id\":\"group-a\","
        "\"tenant_id\":\"tenant-a\",\"tenant_id\":\"tenant-b\","
        "\"domain\":\"domain-a\",\"base_model_digest\":\"" + std::string(64, 'a') +
        "\",\"expected_epoch\":0,\"expected_owner\":\"\",\"new_owner\":\"owner-a\"}";
    auto replace = [](std::string value, const std::string& from, const std::string& to) {
        const auto position = value.find(from);
        if (position == std::string::npos) throw std::logic_error("missing test field");
        value.replace(position, from.size(), to);
        return value;
    };
    const std::vector<std::string> invalid_commands{
        foreign, duplicate, prefix + "{}", valid + "x",
        "themisdb.lora.owner.v2:{}",
        replace(valid, "\"tenant_id\":\"tenant-a\"", "\"tenant_id\":\"\""),
        replace(valid, "\"expected_epoch\":0", "\"expected_epoch\":-1"),
        replace(valid, "\"expected_epoch\":0", "\"expected_epoch\":0.0"),
        replace(valid, "\"expected_owner\":\"\"", "\"expected_owner\":\"owner-a\""),
        replace(valid, std::string(64, 'a'), std::string(64, 'A')),
        replace(valid, "\"tenant_id\":\"tenant-a\"", "\"tenant_id\":\"tenant\\u0000a\""),
        replace(valid, "\"schema_version\":1", "\"schema_version\":2"),
        replace(valid, "\"schema_version\":1", "\"schema_version\":1,\"extra\":true")
    };
    for (const auto& command : invalid_commands) {
        SCOPED_TRACE(command);
        EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, command}).status,
                  RaftDbStateMachine::Status::REJECTED);
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 0);
        EXPECT_FALSE(machine_->getOwnerState(key).owner.has_value());
    }
    auto invalid = key;
    invalid.tenant_id.clear();
    EXPECT_EQ(machine_->getOwnerState(invalid).status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", invalid, 0, "", "owner-a"), std::invalid_argument);
    invalid = key;
    invalid.base_model_digest = std::string(64, 'A');
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", invalid, 0, "", "owner-a"), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "", "owner-a"), std::invalid_argument);
    EXPECT_THROW((void)RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, std::numeric_limits<uint64_t>::max(), "owner-a", "owner-b"),
        std::invalid_argument);
}

TEST_F(RaftDbStateMachineTest, OwnerKeySeparatesTenantDomainDigestAndDelimiters) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const std::vector<RaftDbStateMachine::OwnerKey> keys{
        {"tenant:a", "b", std::string(64, 'a')},
        {"tenant", "a:b", std::string(64, 'a')},
        {"tenant:a", "b", std::string(64, 'b')}
    };
    RaftLog log((database_directory_ / "owner-keys.wal").string());
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto command = RaftDbStateMachine::encodeOwnerTransitionCommand(
            "group-a", keys[i], 0, "", "owner-" + std::to_string(i));
        ASSERT_EQ(log.append(LogEntry{1, i + 1, command}), i + 1);
    }
    log.setCommitIndex(keys.size());
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto state = machine_->getOwnerState(keys[i]);
        ASSERT_EQ(state.status, RaftDbStateMachine::Status::READY) << state.error;
        ASSERT_TRUE(state.owner.has_value());
        EXPECT_EQ(state.owner->epoch, 1);
        EXPECT_EQ(state.owner->owner, "owner-" + std::to_string(i));
        EXPECT_EQ(state.owner->command_index, i + 1);
    }
}

TEST_F(RaftDbStateMachineTest, OwnerInvalidCommittedEntryAndCompactionFailClosed) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    {
        RaftLog invalid((database_directory_ / "invalid-owner.wal").string());
        ASSERT_EQ(invalid.append(LogEntry{1, 1, "themisdb.lora.owner.v1:{}"}), 1);
        ASSERT_EQ(invalid.append(LogEntry{1, 2, first}), 2);
        invalid.setCommitIndex(2);
        EXPECT_EQ(machine_->applyCommittedEntries(invalid).status,
                  RaftDbStateMachine::Status::REJECTED);
        const auto state = machine_->getOwnerState(key);
        ASSERT_TRUE(state.watermark.has_value());
        EXPECT_EQ(state.watermark->index, 0);
        EXPECT_FALSE(state.owner.has_value());
    }
    RaftLog log((database_directory_ / "compacted-owner.wal").string());
    ASSERT_EQ(log.append(LogEntry{1, 1, first}), 1);
    log.setCommitIndex(1);
    ASSERT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::APPLIED);
    log.compactUpTo(1, 1);
    ASSERT_EQ(log.append(LogEntry{1, 2, next}), 2);
    log.setCommitIndex(2);
    EXPECT_EQ(machine_->applyCommittedEntries(log).status, RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto state = machine_->getOwnerState(key);
    ASSERT_TRUE(state.owner.has_value());
    ASSERT_TRUE(state.watermark.has_value());
    EXPECT_EQ(state.owner->owner, "owner-a");
    EXPECT_EQ(state.owner->epoch, 1);
    EXPECT_EQ(state.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, CorruptOwnerStateBlocksReadAndNextApply) {
    const RaftDbStateMachine::OwnerKey key{"tenant-a", "domain-a", std::string(64, 'a')};
    ASSERT_EQ(machine_->initializeEmptyDatabase().status, RaftDbStateMachine::Status::READY);
    const auto first = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 0, "", "owner-a");
    ASSERT_EQ(machine_->applyCommittedEntry(LogEntry{1, 1, first}).status,
              RaftDbStateMachine::Status::APPLIED);
    auto keys = contents(*storage_);
    const auto it = std::find_if(keys.begin(), keys.end(), [](const auto& item) {
        return item.first.starts_with("themisdb.raft.owner-state.v1:");
    });
    ASSERT_NE(it, keys.end());
    ASSERT_TRUE(storage_->put(it->first, "corrupt"));
    EXPECT_EQ(machine_->getOwnerState(key).status, RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto next = RaftDbStateMachine::encodeOwnerTransitionCommand(
        "group-a", key, 1, "owner-a", "owner-b");
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 2, next}).status,
              RaftDbStateMachine::Status::STORAGE_ERROR);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
}

TEST_F(RaftDbStateMachineTest, ManagerReplaysStartupPrefixAndAppliesLeaderCommit) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "manager-raft.wal").string();
    const auto startup_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "startup", R"({"name":"replayed"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{1, 1, startup_command}), 1);
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) {
            return state_machine;
        };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));

    const auto recovered = machine_->getAppliedWatermark();
    ASSERT_EQ(recovered.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(recovered.watermark.has_value());
    EXPECT_EQ(recovered.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "startup")).has_value());
    const auto recovered_info = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(recovered_info.has_value());
    ASSERT_TRUE(recovered_info->last_applied.has_value());
    EXPECT_EQ(*recovered_info->last_applied, 1);

    const auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().becomeCandidate();
    ASSERT_TRUE(raft->isLeader());
    const auto next_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "leader", R"({"name":"committed"})");
    const auto proposed = raft->proposeWithIndex(next_command);
    ASSERT_TRUE(proposed.has_value());
    EXPECT_EQ(*proposed, 2);

    const auto applied = machine_->getAppliedWatermark();
    ASSERT_EQ(applied.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(applied.watermark.has_value());
    EXPECT_EQ(applied.watermark->index, 2);
    EXPECT_TRUE(storage_->get(entityKey("users", "leader")).has_value());
    const auto info = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(info.has_value());
    ASSERT_TRUE(info->last_applied.has_value());
    EXPECT_EQ(*info->last_applied, info->commit_index);

    raft->setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected local apply failure";
            return false;
        });
    const auto unreported = raft->proposeWithIndex(
        RaftDbStateMachine::encodeEntityPutCommand(
            "users", "not-applied", R"({"name":"blocked"})"));
    EXPECT_FALSE(unreported.has_value());
    EXPECT_TRUE(raft->isReadOnly());
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 3);
    const auto failed_apply = machine_->getAppliedWatermark();
    ASSERT_EQ(failed_apply.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(failed_apply.watermark.has_value());
    EXPECT_EQ(failed_apply.watermark->index, 2);
    const auto unhealthy = manager.getShardRaftInfo("group-a");
    ASSERT_TRUE(unhealthy.has_value());
    EXPECT_FALSE(unhealthy->is_healthy);
    ASSERT_TRUE(unhealthy->last_applied.has_value());
    EXPECT_EQ(*unhealthy->last_applied, 2);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsInconsistentHardStateBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "inconsistent-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "blocked", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{2, 1, command}), 1);
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "blocked")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsRegressingRetainedTermsBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "regressing-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "blocked", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(3, {});
        raft_log.append(LogEntry{2, 1, command});
        raft_log.append(LogEntry{1, 2, command});
        raft_log.append(LogEntry{3, 3, command});
        raft_log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "blocked")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsStateMachineForDifferentGroupBeforeReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = (database_directory_ / "mismatched-group-raft.wal").string();
    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "foreign-group", R"({"name":"must-not-replay"})");
    {
        RaftLog raft_log(raft_path);
        raft_log.persistHardState(1, {});
        ASSERT_EQ(raft_log.append(LogEntry{1, 1, command}), 1);
        raft_log.setCommitIndex(1);
    }

    std::string requested_group;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path;
    config.raft_db_state_machine_resolver =
        [state_machine = machine_, &requested_group](const std::string& shard_id) {
            requested_group = shard_id;
            return state_machine;
        };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(requested_group, "group-b");
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
    EXPECT_FALSE(storage_->get(entityKey("users", "foreign-group")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, ManagerProvesTwoPhaseCommitBatchApplyAndReceipt) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "2pc-apply-proof.wal").string();
    config.raft_db_state_machine_resolver =
        [group_a = machine_](const std::string& shard_id) {
            return shard_id == "group-a" ? group_a :
                   std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    ASSERT_TRUE(manager.startShard("group-a"));
    const auto election_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (!manager.isShardLeader("group-a") &&
           std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(manager.isShardLeader("group-a"));

    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    const std::vector<Operation> operations{
        {Operation::Type::PUT, "users", "alice",
         R"({"email":"alice@example.test","name":"Alice"})"}};
    const auto proof = manager.proposeAndVerifyTwoPhaseCommitBatch(
        "group-a", "coordinator-a", "transaction-proof",
        424242, operations);

    ASSERT_TRUE(proof.applied) << proof.error;
    ASSERT_TRUE(proof.watermark.has_value());
    ASSERT_TRUE(proof.receipt.has_value());
    EXPECT_GT(proof.raft_index, 0U);
    EXPECT_GT(proof.raft_term, 0U);
    EXPECT_EQ(proof.watermark->database_generation, "generation-a");
    EXPECT_EQ(proof.watermark->index, proof.raft_index);
    EXPECT_EQ(proof.watermark->term, proof.raft_term);
    EXPECT_EQ(proof.receipt->coordinator_id, "coordinator-a");
    EXPECT_EQ(proof.receipt->transaction_id, "transaction-proof");
    EXPECT_EQ(proof.receipt->commit_timestamp_ns, 424242);
    EXPECT_EQ(proof.receipt->first_index, proof.raft_index);
    EXPECT_EQ(proof.receipt->first_term, proof.raft_term);

    const auto entity = storage_->get(entityKey("users", "alice"));
    ASSERT_TRUE(entity.has_value());
    EXPECT_EQ(
        std::string(entity->begin(), entity->end()),
        R"({"email":"alice@example.test","name":"Alice"})");

    const auto retry = manager.proposeAndVerifyTwoPhaseCommitBatch(
        "group-a", "coordinator-a", "transaction-proof",
        424242, operations);
    ASSERT_TRUE(retry.applied) << retry.error;
    ASSERT_TRUE(retry.watermark.has_value());
    ASSERT_TRUE(retry.receipt.has_value());
    EXPECT_GT(retry.raft_index, proof.raft_index);
    EXPECT_EQ(retry.watermark->index, retry.raft_index);
    EXPECT_EQ(retry.receipt->transaction_id, "transaction-proof");
    EXPECT_EQ(retry.receipt->commit_timestamp_ns, 424242);
    EXPECT_EQ(retry.receipt->first_index, proof.raft_index);
    EXPECT_EQ(retry.receipt->first_term, proof.raft_term);
}

TEST_F(RaftDbStateMachineTest,
       ParticipantApplyCallbackRequiresProofAndFailsWhenManagerIsRemoved) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "participant-apply-proof.wal").string();
    config.raft_db_state_machine_resolver =
        [group_a = machine_](const std::string& shard_id) {
            return shard_id == "group-a" ? group_a :
                   std::shared_ptr<RaftDbStateMachine>{};
        };
    auto manager = std::make_shared<RaftShardManager>(config);

    ASSERT_TRUE(manager->initializeShard("group-a", {"node-a"}));
    ASSERT_TRUE(manager->startShard("group-a"));
    const auto election_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (!manager->isShardLeader("group-a") &&
           std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(manager->isShardLeader("group-a"));

    const auto callback =
        manager->makeTwoPhaseCommitParticipantApplyCallback("group-a");
    ASSERT_TRUE(callback);
    const nlohmann::json operations = nlohmann::json::array({
        nlohmann::json{
            {"type", "put"},
            {"table", "users"},
            {"key", "alice"},
            {"entity", nlohmann::json{
                {"email", "alice@example.test"},
                {"name", "Alice"}}}
        }
    });
    EXPECT_TRUE(callback(
        "coordinator-a", "transaction-callback", operations, 424242));

    const nlohmann::json malformed = nlohmann::json::array({
        nlohmann::json{{"type", "unknown"},
                       {"table", "users"},
                       {"key", "alice"}}
    });
    EXPECT_FALSE(callback(
        "coordinator-a", "transaction-malformed", malformed, 424243));

    const nlohmann::json put_with_unknown_field = nlohmann::json::array({
        nlohmann::json{
            {"type", "put"},
            {"table", "users"},
            {"key", "bob"},
            {"entity", nlohmann::json{{"name", "Bob"}}},
            {"ignored", true}
        }
    });
    EXPECT_FALSE(callback(
        "coordinator-a", "transaction-extra-put-field",
        put_with_unknown_field, 424244));

    const nlohmann::json erase_with_unknown_field = nlohmann::json::array({
        nlohmann::json{
            {"type", "erase"},
            {"table", "users"},
            {"key", "alice"},
            {"ignored", true}
        }
    });
    EXPECT_FALSE(callback(
        "coordinator-a", "transaction-extra-erase-field",
        erase_with_unknown_field, 424245));
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());

    manager.reset();
    EXPECT_FALSE(callback(
        "coordinator-a", "transaction-stale", operations, 424246));

    RaftShardManager stack_manager(config);
    EXPECT_FALSE(
        stack_manager.makeTwoPhaseCommitParticipantApplyCallback("group-a"));
}

TEST_F(RaftDbStateMachineTest,
       TwoPhaseCommitCoordinatorParticipantRaftApplyAndWalRecovery) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    RaftShardManager::Config raft_config;
    raft_config.replication_factor = 1;
    raft_config.enable_auto_start = false;
    raft_config.raft_config.raft_config.node_id = "node-a";
    raft_config.raft_config.raft_config.persistence_path =
        (database_directory_ / "participant-e2e-raft.wal").string();
    raft_config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string& shard_id) {
            return shard_id == "group-a" ? state_machine :
                   std::shared_ptr<RaftDbStateMachine>{};
        };
    auto raft_manager = std::make_shared<RaftShardManager>(raft_config);
    ASSERT_TRUE(raft_manager->initializeShard("group-a", {"node-a"}));
    ASSERT_TRUE(raft_manager->startShard("group-a"));
    const auto election_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (!raft_manager->isShardLeader("group-a") &&
           std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(raft_manager->isShardLeader("group-a"));

    constexpr char kTransactionId[] = "transaction-participant-e2e";
    constexpr int64_t kCommitTimestampNs = 424242;
    const nlohmann::json operations = nlohmann::json::array({
        nlohmann::json{
            {"type", "put"},
            {"table", "users"},
            {"key", "e2e-user"},
            {"entity", nlohmann::json{{"name", "E2E"}}}
        }
    });

    themis::sharding::TwoPhaseCommitParticipant::Config participant_config;
    participant_config.wal_directory =
        (database_directory_ / "participant-e2e-wal").string();
    participant_config.sync_wal_writes = true;
    themis::sharding::EpochFencingConfig fencing_config;
    fencing_config.shard_id = "group-a";
    fencing_config.node_id = "coordinator-a";
    fencing_config.auto_stonith = false;
    participant_config.fencing_manager =
        std::make_shared<themis::sharding::EpochFencingManager>(
            fencing_config);

    themis::sharding::TwoPhaseCommitCoordinator::Config coordinator_config;
    coordinator_config.wal_directory =
        (database_directory_ / "coordinator-e2e-wal").string();
    coordinator_config.sync_wal_writes = true;
    coordinator_config.fencing_token_provider =
        [](const std::string& shard_id) {
            return std::optional<themis::sharding::EpochToken>{
                themis::sharding::EpochToken{
                    1, "coordinator-a", shard_id,
                    std::chrono::system_clock::now()}};
        };
    coordinator_config.commit_timestamp_provider =
        [kCommitTimestampNs](const std::string&) {
            return std::optional<int64_t>{kCommitTimestampNs};
        };

    bool participant_lock_held = false;
    const auto apply_callback =
        raft_manager->makeTwoPhaseCommitParticipantApplyCallback("group-a");
    ASSERT_TRUE(apply_callback);
    {
        themis::sharding::TwoPhaseCommitParticipant participant(
            "group-a", participant_config,
            [&participant_lock_held, &operations](
                const std::string&, const nlohmann::json& prepared_operations) {
                if (participant_lock_held ||
                    prepared_operations != operations) {
                    return false;
                }
                participant_lock_held = true;
                return true;
            },
            apply_callback,
            [&participant_lock_held](const std::string&) {
                participant_lock_held = false;
            });
        themis::sharding::TwoPhaseCommitCoordinator coordinator(
            "coordinator-a", coordinator_config);
        coordinator.registerParticipant("group-a", &participant);

        const auto outcome = coordinator.commit(
            kTransactionId, {{"group-a", operations}});
        ASSERT_TRUE(outcome.committed()) << outcome.reason;
        EXPECT_EQ(
            participant.getTransactionState(kTransactionId),
            themis::sharding::ParticipantTxnState::COMMITTED);
        EXPECT_EQ(
            coordinator.getTransactionState(kTransactionId),
            themis::sharding::CoordinatorTxnState::COMPLETED);
        EXPECT_FALSE(participant_lock_held);

        const auto entity = storage_->get(entityKey("users", "e2e-user"));
        ASSERT_TRUE(entity.has_value());
        EXPECT_EQ(std::string(entity->begin(), entity->end()), R"({"name":"E2E"})");

        const auto receipt = machine_->getTwoPhaseCommitReceipt(
            "coordinator-a", kTransactionId);
        ASSERT_EQ(receipt.status, RaftDbStateMachine::Status::READY);
        ASSERT_TRUE(receipt.receipt.has_value());
        EXPECT_EQ(
            receipt.receipt->commit_timestamp_ns, kCommitTimestampNs);
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, receipt.receipt->first_index);
    }

    themis::sharding::TwoPhaseCommitParticipant recovered_participant(
        "group-a", participant_config);
    EXPECT_EQ(
        recovered_participant.getTransactionState(kTransactionId),
        themis::sharding::ParticipantTxnState::COMMITTED);
    themis::sharding::TwoPhaseCommitCoordinator recovered_coordinator(
        "coordinator-a", coordinator_config);
    EXPECT_EQ(
        recovered_coordinator.getTransactionState(kTransactionId),
        themis::sharding::CoordinatorTxnState::COMPLETED);
}

TEST_F(RaftDbStateMachineTest, RocksDbDirectoryLockRejectsSecondWrapperInSameProcess) {
    themis::RocksDBWrapper::Config second_config;
    second_config.db_path = storage_->getConfig().db_path;
    auto second_storage =
        std::make_shared<themis::RocksDBWrapper>(second_config);

    EXPECT_FALSE(second_storage->open());
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsSeparateWrappersSharingDatabasePath) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    themis::RocksDBWrapper::Config other_config;
    other_config.db_path = machine_->getDatabasePath();
    auto other_storage =
        std::make_shared<themis::RocksDBWrapper>(other_config);
    auto other_index =
        std::make_shared<themis::SecondaryIndexManager>(*other_storage);
    auto group_b_machine = std::make_shared<RaftDbStateMachine>(
        other_storage, other_index,
        RaftDbStateMachine::Config{"group-b", "generation-b"});

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "shared-path-owner-guard.wal").string();
    usePerGroupJournalPaths(config);
    config.raft_db_state_machine_resolver =
        [group_a = machine_, group_b_machine](const std::string& shard_id) {
            if (shard_id == "group-a") {
                return group_a;
            }
            if (shard_id == "group-b") {
                return group_b_machine;
            }
            return std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsSharedJournalPathAcrossGroups) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    themis::RocksDBWrapper::Config other_config;
    other_config.db_path = (database_directory_ / "group-b-database").string();
    auto other_storage =
        std::make_shared<themis::RocksDBWrapper>(other_config);
    ASSERT_TRUE(other_storage->open());
    auto other_index =
        std::make_shared<themis::SecondaryIndexManager>(*other_storage);
    auto group_b_machine = std::make_shared<RaftDbStateMachine>(
        other_storage, other_index,
        RaftDbStateMachine::Config{"group-b", "generation-b"});
    ASSERT_EQ(group_b_machine->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "shared-group-journal.wal").string();
    config.raft_db_state_machine_resolver =
        [group_a = machine_, group_b_machine](const std::string& shard_id) {
            if (shard_id == "group-a") {
                return group_a;
            }
            if (shard_id == "group-b") {
                return group_b_machine;
            }
            return std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
}

TEST_F(RaftDbStateMachineTest, ManagerRetainsJournalAssignmentAfterGroupRemoval) {
    const auto assigned_path =
        std::make_shared<std::string>(
            (database_directory_ / "reserved-group-journal.wal").string());
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_journal_path_resolver =
        [assigned_path](const std::string&)
            -> std::optional<std::string> {
            return *assigned_path;
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    manager.removeShard("group-a");
    EXPECT_FALSE(manager.getRaftInstance("group-a"));

    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);

    *assigned_path =
        (database_directory_ / "changed-group-journal.wal").string();
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsDatabaseGenerationReuseAcrossGroups) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    themis::RocksDBWrapper::Config other_config;
    other_config.db_path = (database_directory_ / "group-b-different-db").string();
    auto other_storage =
        std::make_shared<themis::RocksDBWrapper>(other_config);
    auto other_index =
        std::make_shared<themis::SecondaryIndexManager>(*other_storage);
    auto group_b_machine = std::make_shared<RaftDbStateMachine>(
        other_storage, other_index,
        RaftDbStateMachine::Config{"group-b", "generation-a"});

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "generation-owner-guard.wal").string();
    usePerGroupJournalPaths(config);
    config.raft_db_state_machine_resolver =
        [group_a = machine_, group_b_machine](const std::string& shard_id) {
            if (shard_id == "group-a") {
                return group_a;
            }
            if (shard_id == "group-b") {
                return group_b_machine;
            }
            return std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
}

TEST_F(RaftDbStateMachineTest, ManagerRejectsSharedRocksDbWrapperAcrossGroups) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    themis::RocksDBWrapper::Config seed_config;
    seed_config.db_path = (database_directory_ / "group-b-seed-db").string();
    auto seed_storage =
        std::make_shared<themis::RocksDBWrapper>(seed_config);
    ASSERT_TRUE(seed_storage->open());
    auto seed_index =
        std::make_shared<themis::SecondaryIndexManager>(*seed_storage);
    auto seed_machine = std::make_shared<RaftDbStateMachine>(
        seed_storage, seed_index,
        RaftDbStateMachine::Config{"group-b", "generation-b"});
    ASSERT_EQ(seed_machine->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    const auto seeded_contents = contents(*seed_storage);
    const auto group_b_watermark = std::find_if(
        seeded_contents.begin(), seeded_contents.end(),
        [](const auto& entry) {
            return entry.first.starts_with("themisdb.raft.db.applied.v1:");
        });
    ASSERT_NE(group_b_watermark, seeded_contents.end());
    ASSERT_TRUE(storage_->put(group_b_watermark->first, group_b_watermark->second));

    auto group_b_machine = std::make_shared<RaftDbStateMachine>(
        storage_, secondary_index_,
        RaftDbStateMachine::Config{"group-b", "generation-b"});
    const auto group_b_state = group_b_machine->getAppliedWatermark();
    ASSERT_EQ(group_b_state.status, RaftDbStateMachine::Status::READY)
        << group_b_state.error;
    ASSERT_TRUE(group_b_state.watermark.has_value());
    EXPECT_EQ(group_b_state.watermark->index, 0);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "shared-wrapper-owner-guard.wal").string();
    usePerGroupJournalPaths(config);
    config.raft_db_state_machine_resolver =
        [group_a = machine_, group_b_machine](const std::string& shard_id) {
            if (shard_id == "group-a") {
                return group_a;
            }
            if (shard_id == "group-b") {
                return group_b_machine;
            }
            return std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.initializeShard("group-b", {"node-a"}));
    EXPECT_EQ(manager.getRaftInstance("group-b"), nullptr);
    const auto unchanged_group_b_state = group_b_machine->getAppliedWatermark();
    ASSERT_EQ(unchanged_group_b_state.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(unchanged_group_b_state.watermark.has_value());
    EXPECT_EQ(unchanged_group_b_state.watermark->index, 0);
}

TEST_F(RaftDbStateMachineTest, SeparateGroupsApplyToIsolatedDatabasesAndJournals) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    themis::RocksDBWrapper::Config other_config;
    other_config.db_path = (database_directory_ / "group-b-database").string();
    auto other_storage =
        std::make_shared<themis::RocksDBWrapper>(other_config);
    ASSERT_TRUE(other_storage->open());
    auto other_index =
        std::make_shared<themis::SecondaryIndexManager>(*other_storage);
    auto group_b_machine = std::make_shared<RaftDbStateMachine>(
        other_storage, other_index,
        RaftDbStateMachine::Config{"group-b", "generation-b"});
    ASSERT_EQ(group_b_machine->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    usePerGroupJournalPaths(config);
    config.raft_db_state_machine_resolver =
        [group_a = machine_, group_b_machine](const std::string& shard_id) {
            if (shard_id == "group-a") {
                return group_a;
            }
            if (shard_id == "group-b") {
                return group_b_machine;
            }
            return std::shared_ptr<RaftDbStateMachine>{};
        };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    ASSERT_TRUE(manager.initializeShard("group-b", {"node-a"}));
    ASSERT_TRUE(manager.startShard("group-a"));
    ASSERT_TRUE(manager.startShard("group-b"));
    const auto election_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while ((!manager.isShardLeader("group-a") ||
            !manager.isShardLeader("group-b")) &&
           std::chrono::steady_clock::now() < election_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    ASSERT_TRUE(manager.isShardLeader("group-a"));
    ASSERT_TRUE(manager.isShardLeader("group-b"));

    using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
    const std::vector<Operation> group_a_operations{{
        Operation::Type::PUT, "users", "same-key",
        nlohmann::json{{"owner", "group-a"}}.dump()
    }};
    const auto group_a_proof = manager.proposeAndVerifyTwoPhaseCommitBatch(
        "group-a", "coordinator-a", "transaction-a", 424242,
        group_a_operations);
    ASSERT_TRUE(group_a_proof.applied) << group_a_proof.error;

    const auto group_a_entity = storage_->get(entityKey("users", "same-key"));
    ASSERT_TRUE(group_a_entity.has_value());
    EXPECT_FALSE(other_storage->get(entityKey("users", "same-key")).has_value());

    const std::vector<Operation> group_b_operations{{
        Operation::Type::PUT, "users", "same-key",
        nlohmann::json{{"owner", "group-b"}}.dump()
    }};
    const auto group_b_proof = manager.proposeAndVerifyTwoPhaseCommitBatch(
        "group-b", "coordinator-b", "transaction-b", 424243,
        group_b_operations);
    ASSERT_TRUE(group_b_proof.applied) << group_b_proof.error;

    const auto group_a_after_group_b_write =
        storage_->get(entityKey("users", "same-key"));
    const auto group_b_entity = other_storage->get(
        entityKey("users", "same-key"));
    ASSERT_TRUE(group_a_after_group_b_write.has_value());
    ASSERT_TRUE(group_b_entity.has_value());
    EXPECT_EQ(
        std::string(group_a_after_group_b_write->begin(),
                    group_a_after_group_b_write->end()),
        R"({"owner":"group-a"})");
    EXPECT_EQ(
        std::string(group_b_entity->begin(), group_b_entity->end()),
        R"({"owner":"group-b"})");
}

TEST_F(RaftDbStateMachineTest,
       SeparateGroupsPreserveDatabaseAndJournalIdentityAcrossManagerRestart) {
    struct GroupDatabase {
        std::shared_ptr<themis::RocksDBWrapper> storage;
        std::shared_ptr<themis::SecondaryIndexManager> index;
        std::shared_ptr<RaftDbStateMachine> machine;
    };

    const auto group_root = database_directory_ / "restart-isolation";
    const auto open_group = [&group_root](
                                const std::string& shard_id,
                                const std::string& generation)
        -> std::shared_ptr<GroupDatabase> {
        auto group = std::make_shared<GroupDatabase>();
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path =
            (group_root / shard_id / "db").string();
        group->storage =
            std::make_shared<themis::RocksDBWrapper>(storage_config);
        if (!group->storage->open()) {
            return {};
        }
        group->index =
            std::make_shared<themis::SecondaryIndexManager>(*group->storage);
        group->machine = std::make_shared<RaftDbStateMachine>(
            group->storage, group->index,
            RaftDbStateMachine::Config{shard_id, generation});
        return group;
    };
    const auto make_manager = [this](
                                  const std::shared_ptr<GroupDatabase>& group_a,
                                  const std::shared_ptr<GroupDatabase>& group_b) {
        RaftShardManager::Config config;
        config.replication_factor = 1;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = "node-a";
        usePerGroupJournalPaths(config);
        config.raft_db_state_machine_resolver =
            [group_a, group_b](const std::string& shard_id) {
                if (shard_id == "group-a") {
                    return group_a->machine;
                }
                if (shard_id == "group-b") {
                    return group_b->machine;
                }
                return std::shared_ptr<RaftDbStateMachine>{};
            };
        return std::make_unique<RaftShardManager>(config);
    };
    const auto wait_for_leaders = [](RaftShardManager& manager) {
        const auto election_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while ((!manager.isShardLeader("group-a") ||
                !manager.isShardLeader("group-b")) &&
               std::chrono::steady_clock::now() < election_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
        return manager.isShardLeader("group-a") &&
               manager.isShardLeader("group-b");
    };

    auto group_a = open_group("group-a", "generation-a");
    auto group_b = open_group("group-b", "generation-b");
    ASSERT_TRUE(group_a);
    ASSERT_TRUE(group_b);
    ASSERT_EQ(group_a->machine->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_EQ(group_b->machine->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);

    uint64_t group_a_committed_index = 0;
    uint64_t group_b_committed_index = 0;
    {
        auto manager = make_manager(group_a, group_b);
        ASSERT_TRUE(manager->initializeShard("group-a", {"node-a"}));
        ASSERT_TRUE(manager->initializeShard("group-b", {"node-a"}));
        ASSERT_TRUE(manager->startShard("group-a"));
        ASSERT_TRUE(manager->startShard("group-b"));
        ASSERT_TRUE(wait_for_leaders(*manager));

        using Operation = RaftDbStateMachine::TwoPhaseCommitBatchOperation;
        const std::vector<Operation> group_a_operations{{
            Operation::Type::PUT, "users", "same-key",
            nlohmann::json{{"owner", "group-a"}}.dump()
        }};
        const auto group_a_proof = manager->proposeAndVerifyTwoPhaseCommitBatch(
            "group-a", "coordinator-a", "restart-transaction-a", 424242,
            group_a_operations);
        ASSERT_TRUE(group_a_proof.applied) << group_a_proof.error;
        group_a_committed_index = group_a_proof.raft_index;

        const std::vector<Operation> group_b_operations{{
            Operation::Type::PUT, "users", "same-key",
            nlohmann::json{{"owner", "group-b"}}.dump()
        }};
        const auto group_b_proof = manager->proposeAndVerifyTwoPhaseCommitBatch(
            "group-b", "coordinator-b", "restart-transaction-b", 424243,
            group_b_operations);
        ASSERT_TRUE(group_b_proof.applied) << group_b_proof.error;
        group_b_committed_index = group_b_proof.raft_index;
    }

    group_a->machine.reset();
    group_a->index.reset();
    group_a->storage->close();
    group_a->storage.reset();
    group_b->machine.reset();
    group_b->index.reset();
    group_b->storage->close();
    group_b->storage.reset();

    group_a = open_group("group-a", "generation-a");
    group_b = open_group("group-b", "generation-b");
    ASSERT_TRUE(group_a);
    ASSERT_TRUE(group_b);
    {
        auto manager = make_manager(group_a, group_b);
        ASSERT_TRUE(manager->initializeShard("group-a", {"node-a"}));
        ASSERT_TRUE(manager->initializeShard("group-b", {"node-a"}));
        ASSERT_TRUE(manager->startShard("group-a"));
        ASSERT_TRUE(manager->startShard("group-b"));
        ASSERT_TRUE(wait_for_leaders(*manager));

        const auto group_a_entity =
            group_a->storage->get(entityKey("users", "same-key"));
        ASSERT_TRUE(group_a_entity.has_value());
        EXPECT_EQ(
            std::string(group_a_entity->begin(), group_a_entity->end()),
            R"({"owner":"group-a"})");
        const auto group_a_receipt =
            group_a->machine->getTwoPhaseCommitReceipt(
                "coordinator-a", "restart-transaction-a");
        ASSERT_EQ(group_a_receipt.status, RaftDbStateMachine::Status::READY)
            << group_a_receipt.error;
        ASSERT_TRUE(group_a_receipt.receipt.has_value());
        ASSERT_TRUE(group_a_receipt.watermark.has_value());
        EXPECT_EQ(group_a_receipt.receipt->commit_timestamp_ns, 424242);
        EXPECT_EQ(group_a_receipt.receipt->first_index,
                  group_a_committed_index);
        EXPECT_EQ(group_a_receipt.watermark->database_generation,
                  "generation-a");
        EXPECT_GE(group_a_receipt.watermark->index,
                  group_a_committed_index);

        const auto group_b_entity =
            group_b->storage->get(entityKey("users", "same-key"));
        ASSERT_TRUE(group_b_entity.has_value());
        EXPECT_EQ(
            std::string(group_b_entity->begin(), group_b_entity->end()),
            R"({"owner":"group-b"})");
        const auto group_b_receipt =
            group_b->machine->getTwoPhaseCommitReceipt(
                "coordinator-b", "restart-transaction-b");
        ASSERT_EQ(group_b_receipt.status, RaftDbStateMachine::Status::READY)
            << group_b_receipt.error;
        ASSERT_TRUE(group_b_receipt.receipt.has_value());
        ASSERT_TRUE(group_b_receipt.watermark.has_value());
        EXPECT_EQ(group_b_receipt.receipt->commit_timestamp_ns, 424243);
        EXPECT_EQ(group_b_receipt.receipt->first_index,
                  group_b_committed_index);
        EXPECT_EQ(group_b_receipt.watermark->database_generation,
                  "generation-b");
        EXPECT_GE(group_b_receipt.watermark->index,
                  group_b_committed_index);
    }
}

TEST_F(RaftDbStateMachineTest, FollowerApplyFailureRequiresStartupReplayBeforeAck) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    RaftShardManager::Config config;
    config.replication_factor = 2;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-b";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "follower-raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) {
            return state_machine;
        };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);

    const auto command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "follower", R"({"name":"replicated"})");
    themisdb::sharding::AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node-a";
    request.entries.emplace_back(1, 1, command);
    request.leader_commit = 1;

    raft->setCommittedEntriesCallback(
        [](const RaftLog&, std::string& error) {
            error = "injected apply refusal";
            return false;
        });
    const auto refused = raft->getRaftState().handleAppendEntries(request);
    EXPECT_FALSE(refused.success);
    EXPECT_TRUE(raft->isReadOnly());
    EXPECT_EQ(raft->getRaftState().getLog().getCommitIndex(), 1);
    auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0);

    raft->setCommittedEntriesCallback(
        [state_machine = machine_](const RaftLog& log, std::string& error) {
            const auto result = state_machine->applyCommittedEntries(log);
            if (!result.successful()) {
                error = result.error;
                return false;
            }
            return true;
        });
    EXPECT_FALSE(raft->getRaftState().handleAppendEntries(request).success);
    EXPECT_TRUE(raft->isReadOnly());
    manager.removeShard("group-a");
    raft.reset();
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    EXPECT_FALSE(raft->isReadOnly());
    watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
    EXPECT_TRUE(storage_->get(entityKey("users", "follower")).has_value());
    EXPECT_TRUE(raft->getRaftState().handleAppendEntries(request).success);
}

TEST_F(RaftDbStateMachineTest, TwoPhaseAuthorityFailsClosedAfterRealDbApplyFailure) {
    ASSERT_TRUE(machine_->initializeEmptyDatabase().successful());
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path =
        (database_directory_ / "authority-raft.wal").string();
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    auto raft = manager.getRaftInstance("group-a");
    ASSERT_NE(raft, nullptr);
    raft->getRaftState().startElection();
    ASSERT_TRUE(raft->isLeader());
    themis::sharding::RaftTwoPhaseCommitDecisionStore store(raft, "group-a");
    ASSERT_TRUE(store.writer()("coord", "first", {true, 1}));
    ASSERT_TRUE(store.lookup()("coord", "first").has_value());
    auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful());
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1u);
    EXPECT_EQ(watermark.watermark->term, raft->getCurrentTerm());

    // A real unsupported committed command causes the actual DB drain to fail
    // after commit, leaving the durable watermark behind and latching failure.
    EXPECT_FALSE(raft->proposeWithIndex("unsupported-db-command").has_value());
    ASSERT_TRUE(raft->isReadOnly());
    ASSERT_EQ(raft->getRaftState().getLog().getCommitIndex(), 2u);
    watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful());
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1u);
    EXPECT_THROW((void)store.lookup()("coord", "first"), std::runtime_error);
    EXPECT_THROW((void)store.writer()("coord", "first", {true, 1}), std::runtime_error);
    EXPECT_THROW((void)store.captureSnapshotState(1, raft->getCurrentTerm()), std::runtime_error);
}

TEST_F(RaftDbStateMachineTest, RejectedGapGenerationAndUniqueIndexFailureDoNotAdvanceWatermark) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(secondary_index_->createIndex("users", "email", true).ok);

    const auto first_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "alice", R"({"email":"same@example.test"})");
    const auto first = machine_->applyCommittedEntry(LogEntry{1, 1, first_command});
    ASSERT_EQ(first.status, RaftDbStateMachine::Status::APPLIED) << first.error;

    const auto gap_command = RaftDbStateMachine::encodeEntityDeleteCommand(
        "users", "missing");
    EXPECT_EQ(machine_->applyCommittedEntry(LogEntry{1, 3, gap_command}).status,
              RaftDbStateMachine::Status::REJECTED);

    RaftDbStateMachine wrong_generation(
        storage_, secondary_index_,
        RaftDbStateMachine::Config{"group-a", "generation-b"});
    EXPECT_EQ(wrong_generation.applyCommittedEntry(
                  LogEntry{1, 2, gap_command}).status,
              RaftDbStateMachine::Status::REJECTED);

    const auto duplicate_command = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "bob", R"({"email":"same@example.test"})");
    const auto duplicate = machine_->applyCommittedEntry(
        LogEntry{1, 2, duplicate_command});
    EXPECT_EQ(duplicate.status, RaftDbStateMachine::Status::REJECTED);
    EXPECT_FALSE(duplicate.error.empty());
    EXPECT_FALSE(storage_->get(entityKey("users", "bob")).has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_EQ(watermark.status, RaftDbStateMachine::Status::READY);
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1);
    const auto matching_index = secondary_index_->scanKeysEqual(
        "users", "email", "same@example.test");
    ASSERT_TRUE(matching_index.first.ok) << matching_index.first.message;
    EXPECT_EQ(matching_index.second, std::vector<std::string>{"alice"});
}

TEST_F(RaftDbStateMachineTest, NamedCommittedConsumersPreservePrimaryAndDispatchByName) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.delegated_command_prefixes = {
        "consumer.alpha:", "consumer.zeta:"};
    config.raft_config.persistence_path =
        (database_directory_ / "named-consumers.wal").string();
    themisdb::sharding::RaftConsensus raft(config);
    std::vector<std::string> deliveries;
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.zeta", {"consumer.zeta:"},
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("zeta:" + std::to_string(log.getCommitIndex()));
            return true;
        }));
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.alpha", {"consumer.alpha:"},
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("alpha:" + std::to_string(log.getCommitIndex()));
            return true;
        }));
    EXPECT_FALSE(addTestConsumer(
        raft, "consumer.alpha", {"consumer.alpha:"},
        [](const RaftLog&, std::string&) { return true; }));
    EXPECT_THROW(
        addTestConsumer(raft, "invalid consumer", {"consumer.alpha:"},
                        [](const RaftLog&, std::string&) { return true; }),
        std::invalid_argument);
    EXPECT_THROW(addTestConsumer(
                     raft, "empty-callback", {"consumer.alpha:"}, {}),
                 std::invalid_argument);

    raft.setCommittedEntriesCallback(
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("primary:" +
                                 std::to_string(log.getCommitIndex()));
            return true;
        });
    raft.getRaftState().startElection();
    ASSERT_TRUE(raft.isLeader());
    ASSERT_EQ(raft.proposeWithIndex("consumer.alpha:committed"),
              std::optional<uint64_t>{1});
    EXPECT_EQ(deliveries,
              (std::vector<std::string>{
                  "primary:1", "alpha:1", "zeta:1"}));

    raft.setCommittedEntriesCallback({});
    deliveries.clear();
    ASSERT_EQ(raft.proposeWithIndex("consumer.alpha:primary-cleared"),
              std::optional<uint64_t>{2});
    EXPECT_EQ(deliveries,
              (std::vector<std::string>{"alpha:2", "zeta:2"}));

    EXPECT_TRUE(raft.removeCommittedEntriesConsumer("consumer.alpha"));
    EXPECT_FALSE(raft.removeCommittedEntriesConsumer("consumer.alpha"));
}

TEST_F(RaftDbStateMachineTest, EmptyOperationGuardPreservesStandaloneProposalBehavior) {
    RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.raft_config.persistence_path =
        (database_directory_ / "optional-operation-guard.wal").string();
    RaftConsensus raft(config);
    raft.setOperationGuard({});

    ASSERT_NO_THROW(raft.getRaftState().startElection());
    ASSERT_TRUE(raft.isLeader());
    EXPECT_EQ(raft.proposeWithIndex("unguarded-configuration"),
              std::optional<uint64_t>{1});
}

TEST_F(RaftDbStateMachineTest,
       ConsumerSnapshotCaptureRequiresExactCommittedBoundaryAndUniqueNames) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.raft_config.persistence_path =
        (database_directory_ / "consumer-snapshot-capture.wal").string();
    config.delegated_command_prefixes = {"capture.alpha:", "capture.beta:"};
    RaftConsensus raft(config);
    ASSERT_TRUE(addTestConsumer(
        raft, "capture-alpha", {"capture.alpha:"},
        [](const RaftLog&, std::string&) { return true; }));
    auto duplicate_extension = makeTestConsumer(
        "capture-beta", {"capture.beta:"},
        [](const RaftLog&, std::string&) { return true; });
    duplicate_extension.snapshot_extension_name =
        "tests.capture-alpha.snapshot";
    EXPECT_THROW(
        (void)raft.addCommittedEntriesConsumer(std::move(duplicate_extension)),
        std::invalid_argument);

    raft.getRaftState().startElection();
    ASSERT_TRUE(raft.isLeader());
    const auto index = raft.proposeWithIndex("capture.alpha:committed");
    ASSERT_EQ(index, std::optional<uint64_t>{1});
    const auto entry = raft.getRaftState().getLog().getEntry(*index);
    ASSERT_TRUE(entry.has_value());

    const auto captured =
        raft.captureCommittedEntryConsumerSnapshotExtensions(*index, entry->term);
    ASSERT_EQ(captured.size(), 1u);
    EXPECT_EQ(captured.at("tests.capture-alpha.snapshot"),
              snapshotBoundaryBytes(*index, entry->term));
    EXPECT_THROW(
        (void)raft.captureCommittedEntryConsumerSnapshotExtensions(
            *index, entry->term + 1),
        std::runtime_error);
    EXPECT_THROW(
        (void)raft.captureCommittedEntryConsumerSnapshotExtensions(
            *index + 1, entry->term),
        std::invalid_argument);
}

TEST_F(RaftDbStateMachineTest, NamedConsumerFailureMakesLeaderReadOnly) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.delegated_command_prefixes = {
        "consumer.a-refuses:", "consumer.z-after:"};
    config.raft_config.persistence_path =
        (database_directory_ / "consumer-failure.wal").string();
    themisdb::sharding::RaftConsensus raft(config);
    bool primary_called = false;
    bool later_consumer_called = false;
    raft.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string&) {
            primary_called = true;
            return true;
        });
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.a-refuses", {"consumer.a-refuses:"},
        [](const RaftLog&, std::string& error) {
            error = "manifest rejected";
            return false;
        }));
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.z-after", {"consumer.z-after:"},
        [&](const RaftLog&, std::string&) {
            later_consumer_called = true;
            return true;
        }));

    raft.getRaftState().startElection();
    ASSERT_TRUE(raft.isLeader());
    EXPECT_FALSE(raft.proposeWithIndex("consumer.a-refuses:committed").has_value());
    EXPECT_TRUE(primary_called);
    EXPECT_FALSE(later_consumer_called);
    EXPECT_TRUE(raft.isReadOnly());
    EXPECT_EQ(raft.getRaftState().getLog().getCommitIndex(), 1u);
}

TEST_F(RaftDbStateMachineTest, FollowerAcknowledgesOnlyAfterNamedConsumersApply) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-b";
    config.raft_config.cluster_members = {"node-a", "node-b"};
    config.delegated_command_prefixes = {
        "consumer.alpha:", "consumer.beta:"};
    config.raft_config.persistence_path =
        (database_directory_ / "follower-consumers.wal").string();
    themisdb::sharding::RaftConsensus raft(config);
    std::vector<std::string> deliveries;
    raft.setCommittedEntriesCallback(
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("primary:" +
                                 std::to_string(log.getCommitIndex()));
            return true;
        });
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.beta", {"consumer.beta:"},
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("beta:" +
                                 std::to_string(log.getCommitIndex()));
            return true;
        }));
    ASSERT_TRUE(addTestConsumer(
        raft,
        "consumer.alpha", {"consumer.alpha:"},
        [&](const RaftLog& log, std::string&) {
            deliveries.push_back("alpha:" +
                                 std::to_string(log.getCommitIndex()));
            return true;
        }));

    themisdb::sharding::AppendEntriesRequest request;
    request.term = 1;
    request.leader_id = "node-a";
    request.entries.emplace_back(1, 1, "consumer.alpha:committed");
    request.leader_commit = 1;
    const auto response = raft.getRaftState().handleAppendEntries(request);
    EXPECT_TRUE(response.success);
    EXPECT_EQ(deliveries,
              (std::vector<std::string>{
                  "primary:1", "alpha:1", "beta:1"}));
}

TEST_F(RaftDbStateMachineTest, DelegatedPrefixAdvancesDbCursorAndConsumerReplaysOnRestart) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    constexpr std::string_view delegated_prefix = "test.manifest.v1:";
    constexpr std::string_view delegated_command =
        "test.manifest.v1:committed-payload";
    const auto raft_path = database_directory_ / "delegated-replay.wal";
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, std::string(delegated_command)}), 1u);
        log.setCommitIndex(1);
    }

    constexpr std::string_view consumer_cursor_key =
        "test.manifest.consumer.cursor";
    std::vector<std::string> delivered;
    const auto make_config = [&]() {
        RaftShardManager::Config config;
        config.replication_factor = 1;
        config.enable_auto_start = false;
        config.raft_config.raft_config.node_id = "node-a";
        config.raft_config.raft_config.persistence_path = raft_path.string();
        config.delegated_command_prefixes = {std::string(delegated_prefix)};
        config.committed_entry_consumers.push_back(makeTestConsumer(
            "manifest-consumer", {std::string(delegated_prefix)},
             [storage = storage_, &delivered, consumer_cursor_key](
                 const RaftLog& log, std::string& error) {
                 uint64_t cursor = 0;
                 if (const auto persisted = storage->get(
                         std::string(consumer_cursor_key))) {
                     cursor = std::stoull(std::string(
                         persisted->begin(), persisted->end()));
                 }
                 for (uint64_t index = cursor + 1;
                      index <= log.getCommitIndex(); ++index) {
                     const auto entry = log.getEntry(index);
                     if (!entry) {
                         error = "consumer replay entry is unavailable";
                         return false;
                     }
                     if (entry->command.starts_with("test.manifest.v1:")) {
                         delivered.push_back(entry->command);
                     }
                     if (!storage->put(
                             std::string(consumer_cursor_key),
                             std::to_string(index))) {
                         error = "unable to persist consumer replay cursor";
                         return false;
                     }
                 }
                 return true;
             }));
        config.raft_db_state_machine_resolver =
            [state_machine = machine_](const std::string&) {
                return state_machine;
            };
        return config;
    };

    {
        RaftShardManager manager(make_config());
        ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
        EXPECT_EQ(delivered,
                  (std::vector<std::string>{std::string(delegated_command)}));
        const auto persisted_cursor =
            storage_->get(std::string(consumer_cursor_key));
        ASSERT_TRUE(persisted_cursor.has_value());
        EXPECT_EQ(std::string(
                      persisted_cursor->begin(), persisted_cursor->end()),
                  "1");
        const auto watermark = machine_->getAppliedWatermark();
        ASSERT_TRUE(watermark.successful()) << watermark.error;
        ASSERT_TRUE(watermark.watermark.has_value());
        EXPECT_EQ(watermark.watermark->index, 1u);
        EXPECT_FALSE(storage_->get("test.manifest.application-data").has_value());
    }

    // A newly registered consumer with an empty own cursor replays the prior
    // committed entry even though the DB state machine is already caught up.
    // Model a crash before its cursor transaction became durable.
    ASSERT_TRUE(storage_->put(
        std::string(consumer_cursor_key), "0"));
    delivered.clear();
    {
        RaftShardManager manager(make_config());
        ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
        EXPECT_EQ(delivered,
                  (std::vector<std::string>{std::string(delegated_command)}));
        const auto persisted_cursor =
            storage_->get(std::string(consumer_cursor_key));
        ASSERT_TRUE(persisted_cursor.has_value());
        EXPECT_EQ(std::string(
                      persisted_cursor->begin(), persisted_cursor->end()),
                  "1");
    }
}

TEST_F(RaftDbStateMachineTest,
       StartupRestoresConsumerSnapshotBeforeReplayingOnlyTheSuffix) {
    const auto raft_path = database_directory_ / "snapshot-startup.wal";
    auto snapshot_config =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "startup-snapshots").string()});
    const auto consumer_extension = "tests.manifest-consumer.snapshot";
    themisdb::sharding::RaftSnapshotExtensions extensions;
    extensions.emplace(consumer_extension, snapshotBoundaryBytes(2, 1));
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "test.manifest.v1:old-1"}), 1u);
        ASSERT_EQ(log.append(LogEntry{1, 2, "test.manifest.v1:old-2"}), 2u);
        ASSERT_EQ(log.append(LogEntry{1, 3, "test.manifest.v1:new-3"}), 3u);
        log.setCommitIndex(3);
        ASSERT_TRUE(snapshot_config->createAndInstall(
            log, 2, 1, {'s', 't', 'a', 't', 'e'}, extensions));
    }

    std::vector<std::string> events;
    uint64_t cursor = 0;
    auto consumer = makeTestConsumer(
        "manifest-consumer", {"test.manifest.v1:"},
        [&events, &cursor](const RaftLog& log, std::string& error) {
            for (auto index = cursor + 1; index <= log.getCommitIndex(); ++index) {
                const auto entry = log.getEntry(index);
                if (!entry) {
                    error = "suffix entry unavailable";
                    return false;
                }
                events.push_back("apply:" + std::to_string(entry->index));
                cursor = entry->index;
            }
            return true;
        });
    consumer.snapshot_extension_name = consumer_extension;
    consumer.restore_snapshot =
        [&events, &cursor](const themisdb::sharding::RaftSnapshot& snapshot,
                           const std::vector<uint8_t>& data) {
            if (data != snapshotBoundaryBytes(
                            snapshot.snapshot_index, snapshot.snapshot_term)) {
                throw std::runtime_error("consumer snapshot boundary mismatch");
            }
            cursor = snapshot.snapshot_index;
            events.push_back("restore:" + std::to_string(cursor));
        };

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.committed_entry_consumers.push_back(std::move(consumer));
    config.raft_snapshot_manager_resolver =
        [snapshot_config](const std::string&) { return snapshot_config; };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(events, (std::vector<std::string>{"restore:2", "apply:3"}));
    EXPECT_EQ(cursor, 3u);
    ASSERT_NE(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest,
       StartupRequiresEveryConsumerExtensionAndDoesNotPublishOnRestoreFailure) {
    const auto raft_path = database_directory_ / "snapshot-missing-extension.wal";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "missing-extension-snapshots").string()});
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "test.manifest.v1:old"}), 1u);
        ASSERT_EQ(log.append(LogEntry{1, 2, "test.manifest.v1:new"}), 2u);
        log.setCommitIndex(2);
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 1, 1, {'s'}, {}));
    }
    bool restore_called = false;
    auto consumer = makeTestConsumer(
        "manifest-consumer", {"test.manifest.v1:"},
        [](const RaftLog&, std::string&) { return true; });
    consumer.snapshot_extension_name = "tests.manifest.snapshot";
    consumer.restore_snapshot =
        [&restore_called](const themisdb::sharding::RaftSnapshot&,
                          const std::vector<uint8_t>&) {
            restore_called = true;
        };

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.committed_entry_consumers.push_back(std::move(consumer));
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(restore_called);
    EXPECT_FALSE(manager.getShardRaftInfo("group-a").has_value());
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);

    config.raft_snapshot_manager_resolver = {};
    RaftShardManager manager_without_snapshot_resolver(config);
    EXPECT_FALSE(
        manager_without_snapshot_resolver.initializeShard(
            "group-a", {"node-a"}));
    EXPECT_FALSE(
        manager_without_snapshot_resolver.getShardRaftInfo("group-a").has_value());
}

TEST_F(RaftDbStateMachineTest,
       StartupRejectsCorruptPersistedConsumerExtensionWithoutPublishing) {
    const auto raft_path = database_directory_ / "snapshot-corrupt-extension.wal";
    const auto snapshot_directory = database_directory_ / "corrupt-snapshots";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                snapshot_directory.string()});
    const std::string extension_name = "tests.corrupt.snapshot";
    themisdb::sharding::RaftSnapshotExtensions extensions;
    extensions.emplace(extension_name, snapshotBoundaryBytes(1, 1));
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "test.manifest.v1:covered"}), 1u);
        log.setCommitIndex(1);
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 1, 1, {'s'}, extensions));
    }

    const auto snapshot_path =
        snapshot_directory / "raft_snapshot_1.bin";
    std::fstream snapshot_file(
        snapshot_path, std::ios::in | std::ios::out | std::ios::binary);
    ASSERT_TRUE(snapshot_file.is_open());
    const auto extension_payload_offset =
        static_cast<std::streamoff>(64 + extension_name.size() + 64);
    snapshot_file.seekg(extension_payload_offset);
    char first_extension_byte = '\0';
    snapshot_file.read(&first_extension_byte, 1);
    ASSERT_TRUE(snapshot_file.good());
    snapshot_file.seekp(extension_payload_offset);
    snapshot_file.put(static_cast<char>(first_extension_byte ^ 0x01));
    snapshot_file.flush();
    ASSERT_TRUE(snapshot_file.good());
    snapshot_file.close();

    auto consumer = makeTestConsumer(
        "corrupt-consumer", {"test.manifest.v1:"},
        [](const RaftLog&, std::string&) { return true; });
    consumer.snapshot_extension_name = extension_name;
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.committed_entry_consumers.push_back(std::move(consumer));
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.getShardRaftInfo("group-a").has_value());
}

TEST_F(RaftDbStateMachineTest,
       FailedIdempotentRestoreCanRetryWithoutPublishingPartialShard) {
    const auto raft_path = database_directory_ / "snapshot-restore-retry.wal";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "restore-retry-snapshots").string()});
    themisdb::sharding::RaftSnapshotExtensions extensions;
    extensions.emplace("tests.retry.snapshot", snapshotBoundaryBytes(1, 1));
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "test.manifest.v1:covered"}), 1u);
        ASSERT_EQ(log.append(LogEntry{1, 2, "test.manifest.v1:suffix"}), 2u);
        log.setCommitIndex(2);
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 1, 1, {'s'}, extensions));
    }

    uint64_t consumer_cursor = 0;
    std::size_t restore_attempts = 0;
    auto consumer = makeTestConsumer(
        "retry-consumer", {"test.manifest.v1:"},
        [&consumer_cursor](const RaftLog& log, std::string& error) {
            for (auto index = consumer_cursor + 1; index <= log.getCommitIndex(); ++index) {
                if (!log.getEntry(index)) {
                    error = "suffix entry unavailable";
                    return false;
                }
                consumer_cursor = index;
            }
            return true;
        });
    consumer.snapshot_extension_name = "tests.retry.snapshot";
    consumer.restore_snapshot =
        [&consumer_cursor, &restore_attempts](
            const themisdb::sharding::RaftSnapshot& snapshot,
            const std::vector<uint8_t>& data) {
            if (data != snapshotBoundaryBytes(
                            snapshot.snapshot_index, snapshot.snapshot_term)) {
                throw std::runtime_error("retry consumer snapshot mismatch");
            }
            consumer_cursor = snapshot.snapshot_index;
            ++restore_attempts;
            if (restore_attempts == 1) {
                throw std::runtime_error("injected first restore failure");
            }
        };
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.committed_entry_consumers.push_back(std::move(consumer));
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.getShardRaftInfo("group-a").has_value());
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(restore_attempts, 2u);
    EXPECT_EQ(consumer_cursor, 2u);
    ASSERT_NE(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(RaftDbStateMachineTest,
       StartupRejectsPersistedSnapshotWhoseTermDiffersFromInstalledAnchor) {
    const auto raft_path = database_directory_ / "snapshot-term-mismatch.wal";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "mismatched-snapshots").string()});
    {
        RaftLog snapshot_source((database_directory_ / "snapshot-source.wal").string());
        snapshot_source.persistHardState(1, {});
        ASSERT_EQ(snapshot_source.append(LogEntry{1, 1, "one"}), 1u);
        ASSERT_EQ(snapshot_source.append(LogEntry{1, 2, "two"}), 2u);
        snapshot_source.setCommitIndex(2);
        ASSERT_TRUE(snapshots->createAndInstall(
            snapshot_source, 1, 1, {'s'}, {}));
    }
    {
        RaftLog installed_log(raft_path.string());
        installed_log.persistHardState(2, {});
        ASSERT_EQ(installed_log.append(LogEntry{2, 1, "one"}), 1u);
        ASSERT_EQ(installed_log.append(LogEntry{2, 2, "two"}), 2u);
        installed_log.setCommitIndex(2);
        installed_log.setSnapshotMeta(1, 2);
        installed_log.compactUpTo(1, 2);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.getShardRaftInfo("group-a").has_value());
}

TEST_F(RaftDbStateMachineTest,
       StartupValidatesDbSnapshotWatermarkAndReplaysFromKPlusOne) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = database_directory_ / "db-snapshot-startup.wal";
    const auto snapshots_directory = database_directory_ / "db-snapshot-files";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                snapshots_directory.string()});
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "snapshot-one", R"({"name":"one"})");
    const auto second = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "snapshot-two", R"({"name":"two"})");
    themisdb::sharding::RaftSnapshotExtensions extensions;
    extensions.emplace("tests.manifest.snapshot", snapshotBoundaryBytes(2, 1));
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, first}), 1u);
        ASSERT_EQ(log.append(LogEntry{1, 2, second}), 2u);
        ASSERT_EQ(log.append(LogEntry{1, 3, "test.manifest.v1:after-k"}), 3u);
        log.setCommitIndex(2);
        const auto applied = machine_->applyCommittedEntries(log);
        ASSERT_TRUE(applied.successful()) << applied.error;
        ASSERT_TRUE(applied.watermark.has_value());
        ASSERT_EQ(applied.watermark->index, 2u);
        log.setCommitIndex(3);
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 2, 1, {'d', 'b'}, extensions));
    }

    uint64_t consumer_cursor = 0;
    auto consumer = makeTestConsumer(
        "manifest-consumer", {"test.manifest.v1:"},
        [&consumer_cursor](const RaftLog& log, std::string& error) {
            for (auto index = consumer_cursor + 1;
                 index <= log.getCommitIndex(); ++index) {
                if (!log.getEntry(index)) {
                    error = "suffix entry unavailable";
                    return false;
                }
                consumer_cursor = index;
            }
            return true;
        });
    consumer.snapshot_extension_name = "tests.manifest.snapshot";
    consumer.capture_snapshot =
        [](uint64_t index, uint64_t term) {
            return snapshotBoundaryBytes(index, term);
        };
    consumer.restore_snapshot =
        [&consumer_cursor](const themisdb::sharding::RaftSnapshot& snapshot,
                           const std::vector<uint8_t>& data) {
            if (data != snapshotBoundaryBytes(
                            snapshot.snapshot_index, snapshot.snapshot_term)) {
                throw std::runtime_error("consumer snapshot boundary mismatch");
            }
            consumer_cursor = snapshot.snapshot_index;
        };
    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.committed_entry_consumers.push_back(std::move(consumer));
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    config.raft_db_state_machine_resolver =
        [machine = machine_](const std::string&) { return machine; };
    RaftShardManager manager(config);

    ASSERT_TRUE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_EQ(consumer_cursor, 3u);
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful()) << watermark.error;
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 3u);
    EXPECT_EQ(watermark.watermark->term, 1u);
}

TEST_F(RaftDbStateMachineTest,
       StartupRejectsDbWatermarkThatDoesNotEqualSnapshotBoundary) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = database_directory_ / "db-snapshot-mismatch.wal";
    auto snapshots =
        std::make_shared<themisdb::sharding::RaftSnapshotManager>(
            themisdb::sharding::RaftSnapshotManager::Config{
                (database_directory_ / "db-snapshot-mismatch-files").string()});
    const auto first = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "watermark-one", R"({"name":"one"})");
    const auto second = RaftDbStateMachine::encodeEntityPutCommand(
        "users", "watermark-two", R"({"name":"two"})");
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, first}), 1u);
        log.setCommitIndex(1);
        const auto applied = machine_->applyCommittedEntries(log);
        ASSERT_TRUE(applied.successful()) << applied.error;
        ASSERT_EQ(log.append(LogEntry{1, 2, second}), 2u);
        log.setCommitIndex(2);
        ASSERT_TRUE(snapshots->createAndInstall(
            log, 2, 1, {'d', 'b'}, {}));
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.raft_snapshot_manager_resolver =
        [snapshots](const std::string&) { return snapshots; };
    config.raft_db_state_machine_resolver =
        [machine = machine_](const std::string&) { return machine; };
    RaftShardManager manager(config);

    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    EXPECT_FALSE(manager.getShardRaftInfo("group-a").has_value());
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful()) << watermark.error;
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 1u);
}

TEST_F(RaftDbStateMachineTest, DelegatedPrefixWithoutConsumerFailsBeforeDbReplay) {
    ASSERT_EQ(machine_->initializeEmptyDatabase().status,
              RaftDbStateMachine::Status::READY);
    const auto raft_path = database_directory_ / "missing-consumer.wal";
    {
        RaftLog log(raft_path.string());
        log.persistHardState(1, {});
        ASSERT_EQ(log.append(LogEntry{1, 1, "test.manifest.v1:orphaned"}), 1u);
        log.setCommitIndex(1);
    }

    RaftShardManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_start = false;
    config.raft_config.raft_config.node_id = "node-a";
    config.raft_config.raft_config.persistence_path = raft_path.string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    config.raft_db_state_machine_resolver =
        [state_machine = machine_](const std::string&) { return state_machine; };
    RaftShardManager manager(config);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a"}));
    const auto watermark = machine_->getAppliedWatermark();
    ASSERT_TRUE(watermark.successful()) << watermark.error;
    ASSERT_TRUE(watermark.watermark.has_value());
    EXPECT_EQ(watermark.watermark->index, 0u);
}

TEST_F(RaftDbStateMachineTest, RemovingDelegatedConsumerBlocksItsNextCommittedApply) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.raft_config.persistence_path =
        (database_directory_ / "removed-consumer.wal").string();
    config.delegated_command_prefixes = {"test.manifest.v1:"};
    themisdb::sharding::RaftConsensus raft(config);
    bool primary_called = false;
    raft.setCommittedEntriesCallback(
        [&](const RaftLog&, std::string&) {
            primary_called = true;
            return true;
        });
    ASSERT_TRUE(addTestConsumer(
        raft,
        "manifest-consumer", {"test.manifest.v1:"},
        [](const RaftLog&, std::string&) { return true; }));
    ASSERT_TRUE(raft.removeCommittedEntriesConsumer("manifest-consumer"));
    raft.getRaftState().startElection();
    ASSERT_TRUE(raft.isLeader());

    EXPECT_FALSE(
        raft.proposeWithIndex("test.manifest.v1:unowned").has_value());
    EXPECT_FALSE(primary_called);
    EXPECT_TRUE(raft.isReadOnly());
}

TEST_F(RaftDbStateMachineTest, DelegatedCommandPrefixesRejectOverlap) {
    themisdb::sharding::RaftConsensus::Config config;
    config.raft_config.node_id = "node-a";
    config.raft_config.cluster_members = {"node-a"};
    config.raft_config.persistence_path =
        (database_directory_ / "overlapping-prefixes.wal").string();
    config.delegated_command_prefixes = {
        "test.manifest.v1:", "test.manifest.v1:child:"};
    EXPECT_THROW(
        (void)themisdb::sharding::RaftConsensus(config),
        std::invalid_argument);
}

// Independent encoding and real Ed25519 signing exercise the public wire
// contract as well as the actual manager startup path.
std::string genesisTestBytes(const RaftShardManager::GenesisManifest& manifest) {
    std::string bytes = "THEMISDB-RAFT-GENESIS";
    const auto put32 = [&bytes](uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            bytes.push_back(static_cast<char>((value >> shift) & 255));
        }
    };
    put32(manifest.version);
    put32(static_cast<uint32_t>(manifest.group_id.size()));
    bytes += manifest.group_id;
    put32(static_cast<uint32_t>(manifest.voters.size()));
    for (const auto& voter : manifest.voters) {
        put32(static_cast<uint32_t>(voter.size()));
        bytes += voter;
    }
    return bytes;
}

class GenesisSignatureTest : public ::testing::Test {
protected:
    using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        journal_directory_ = std::filesystem::temp_directory_path() /
            ("themis_genesis_journals_" + std::to_string(nonce));
        std::vector<uint8_t> seed(32, 0x31);
        key_.reset(EVP_PKEY_new_raw_private_key(
            EVP_PKEY_ED25519, nullptr, seed.data(), seed.size()));
        ASSERT_TRUE(key_);
        config_.enable_auto_start = false;
        config_.replication_factor = 1;
        config_.raft_config.raft_config.node_id = "node-a";
        config_.genesis_signature_check.emplace();
        auto& key = config_.genesis_signature_check->public_key;
        key.resize(32);
        size_t size = key.size();
        ASSERT_EQ(EVP_PKEY_get_raw_public_key(key_.get(), key.data(), &size), 1);
        ASSERT_EQ(size, 32u);
        bootstrap_permissions_ =
            std::make_shared<std::map<std::string, bool>>();
        (*bootstrap_permissions_)["node-a"] = true;
        (*bootstrap_permissions_)["node-b"] = true;
        config_.genesis_signature_check->consume_genesis_bootstrap_permission =
            [permissions = bootstrap_permissions_](
                const std::string& group_id, const std::string& node_id) {
                const auto it = permissions->find(node_id);
                if (group_id != "group-a" || it == permissions->end() ||
                    !it->second) {
                    return false;
                }
                it->second = false;
                return true;
            };
        config_.raft_journal_path_resolver =
            [journal_directory = journal_directory_](const std::string& group_id)
                -> std::optional<std::string> {
                return (journal_directory / (group_id + ".wal")).string();
            };
        manifest_.group_id = "group-a";
        manifest_.voters = {"node-a", "node-b"};
        sign();
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(journal_directory_, error);
    }

    void sign() {
        const auto bytes = genesisTestBytes(manifest_);
        Context context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
        ASSERT_TRUE(context);
        ASSERT_EQ(EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr,
                                     key_.get()), 1);
        manifest_.signature.resize(64);
        size_t size = manifest_.signature.size();
        ASSERT_EQ(EVP_DigestSign(
            context.get(), manifest_.signature.data(), &size,
            reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()), 1);
        ASSERT_EQ(size, 64u);
        config_.genesis_signature_check->manifests["group-a"] = manifest_;
    }

    void rejected(const std::string& group, const std::vector<std::string>& voters) {
        bool db_resolved = false;
        bool peer_resolved = false;
        config_.raft_db_state_machine_resolver = [&](const std::string&) {
            db_resolved = true;
            return std::shared_ptr<RaftDbStateMachine>{};
        };
        config_.raft_peer_config_resolver = [&](const std::string&)
            -> std::optional<themis::sharding::ShardRPCClient::Config> {
            peer_resolved = true;
            return std::nullopt;
        };
        RaftShardManager manager(config_);
        EXPECT_FALSE(manager.initializeShard(group, voters));
        EXPECT_EQ(manager.getRaftInstance(group), nullptr);
        EXPECT_FALSE(db_resolved);
        EXPECT_FALSE(peer_resolved);
    }

    Key key_{nullptr, EVP_PKEY_free};
    std::shared_ptr<std::map<std::string, bool>> bootstrap_permissions_;
    RaftShardManager::Config config_;
    RaftShardManager::GenesisManifest manifest_;
    std::filesystem::path journal_directory_;
};

TEST_F(GenesisSignatureTest, ValidSignatureAndUnorderedCallerVoters) {
    ASSERT_TRUE(manifest_.signingBytes());
    EXPECT_EQ(*manifest_.signingBytes(), genesisTestBytes(manifest_));
    RaftShardManager::GenesisManifest known;
    known.group_id = "g";
    known.voters = {"n"};
    const char expected[] = "THEMISDB-RAFT-GENESIS"
        "\x00\x00\x00\x01" "\x00\x00\x00\x01" "g"
        "\x00\x00\x00\x01" "\x00\x00\x00\x01" "n";
    ASSERT_TRUE(known.signingBytes());
    EXPECT_EQ(*known.signingBytes(), std::string(expected, sizeof(expected) - 1));
    {
        RaftShardManager manager(config_);
        EXPECT_TRUE(manager.initializeShard("group-a", {"node-b", "node-a"}));
        EXPECT_NE(manager.getRaftInstance("group-a"), nullptr);
    }
    EXPECT_FALSE(bootstrap_permissions_->at("node-a"));

    RaftShardManager recovered(config_);
    EXPECT_TRUE(recovered.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_NE(recovered.getRaftInstance("group-a"), nullptr);
}

TEST_F(GenesisSignatureTest, EachVoterConsumesIndependentJournalPermission) {
    auto peer_config = config_;
    peer_config.raft_config.raft_config.node_id = "node-b";
    peer_config.raft_journal_path_resolver =
        [journal_directory = journal_directory_](const std::string& group_id)
            -> std::optional<std::string> {
            return (journal_directory / (group_id + "-node-b.wal")).string();
        };
    RaftShardManager peer(peer_config);
    EXPECT_TRUE(peer.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_TRUE(peer.getRaftInstance("group-a") != nullptr);
    EXPECT_FALSE(bootstrap_permissions_->at("node-b"));
    EXPECT_TRUE(bootstrap_permissions_->at("node-a"));
}

TEST_F(GenesisSignatureTest, ConsumedPermissionCannotRebootstrapAfterJournalLoss) {
    {
        RaftShardManager manager(config_);
        ASSERT_TRUE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    }

    ASSERT_FALSE(bootstrap_permissions_->at("node-a"));
    const auto journal_path = journal_directory_ / "group-a.wal";
    ASSERT_TRUE(std::filesystem::exists(journal_path));
    ASSERT_TRUE(std::filesystem::remove(journal_path));

    RaftShardManager restarted(config_);
    EXPECT_FALSE(restarted.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_EQ(restarted.getRaftInstance("group-a"), nullptr);
}

TEST_F(GenesisSignatureTest, FailedStartupRequiresExternalReauthorization) {
    config_.raft_db_state_machine_resolver = [](const std::string&) {
        return std::shared_ptr<RaftDbStateMachine>{};
    };
    {
        RaftShardManager manager(config_);
        EXPECT_FALSE(manager.initializeShard("group-a", {"node-a", "node-b"}));
        EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
    }

    EXPECT_FALSE(bootstrap_permissions_->at("node-a"));
    EXPECT_FALSE(std::filesystem::exists(journal_directory_ / "group-a.wal"));

    config_.raft_db_state_machine_resolver = {};
    {
        RaftShardManager retry(config_);
        EXPECT_FALSE(retry.initializeShard("group-a", {"node-a", "node-b"}));
        EXPECT_EQ(retry.getRaftInstance("group-a"), nullptr);
    }

    (*bootstrap_permissions_)["node-a"] = true;
    RaftShardManager reauthorized(config_);
    EXPECT_TRUE(reauthorized.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_NE(reauthorized.getRaftInstance("group-a"), nullptr);
}

TEST_F(GenesisSignatureTest, RequiresPerGroupJournalResolver) {
    config_.raft_journal_path_resolver = {};
    RaftShardManager manager(config_);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(GenesisSignatureTest, RequiresOneShotPermissionForAbsentJournal) {
    config_.genesis_signature_check
        ->consume_genesis_bootstrap_permission = {};
    RaftShardManager manager(config_);
    EXPECT_FALSE(manager.initializeShard("group-a", {"node-a", "node-b"}));
    EXPECT_EQ(manager.getRaftInstance("group-a"), nullptr);
}

TEST_F(GenesisSignatureTest, RejectsMissingChangedOrWrongKey) {
    config_.genesis_signature_check->manifests.clear();
    rejected("group-a", {"node-a", "node-b"});
    sign();
    rejected("group-b", {"node-a", "node-b"});
    rejected("group-a", {"node-a", "node-c"});
    std::vector<uint8_t> other_seed(32, 0x32);
    Key other(EVP_PKEY_new_raw_private_key(
        EVP_PKEY_ED25519, nullptr, other_seed.data(), other_seed.size()),
        EVP_PKEY_free);
    ASSERT_TRUE(other);
    const auto original_key = config_.genesis_signature_check->public_key;
    size_t size = 32;
    ASSERT_EQ(EVP_PKEY_get_raw_public_key(
        other.get(), config_.genesis_signature_check->public_key.data(), &size), 1);
    rejected("group-a", {"node-a", "node-b"});
    config_.genesis_signature_check->public_key = original_key;
    config_.genesis_signature_check->manifests["group-a"].signature[0] ^= 1;
    rejected("group-a", {"node-a", "node-b"});
    config_.genesis_signature_check->manifests["group-a"].signature.clear();
    rejected("group-a", {"node-a", "node-b"});
    config_.genesis_signature_check->public_key.clear();
    rejected("group-a", {"node-a", "node-b"});
}

TEST_F(GenesisSignatureTest, RejectsSignedNoncanonicalAndDuplicateVoters) {
    manifest_.voters = {"node-b", "node-a"};
    sign();
    EXPECT_FALSE(manifest_.signingBytes());
    rejected("group-a", {"node-a", "node-b"});
    manifest_.voters = {"node-a", "node-a"};
    sign();
    EXPECT_FALSE(manifest_.signingBytes());
    rejected("group-a", {"node-a", "node-b"});
    rejected("group-a", {"node-a", "node-a"});
}

TEST_F(GenesisSignatureTest, RejectsSignedWrongGroupVersionAndOversizedIds) {
    manifest_.group_id = "group-b";
    sign();
    rejected("group-a", {"node-a", "node-b"});
    manifest_.group_id = "group-a";
    manifest_.version = 2;
    sign();
    rejected("group-a", {"node-a", "node-b"});
    manifest_.version = 1;
    manifest_.voters = {"node-a", std::string(257, 'x')};
    sign();
    rejected("group-a", manifest_.voters);
    manifest_.voters = {"node-a", "node/b"};
    sign();
    rejected("group-a", manifest_.voters);
    manifest_.voters.assign(257, "node-a");
    sign();
    rejected("group-a", manifest_.voters);
}

} // namespace
