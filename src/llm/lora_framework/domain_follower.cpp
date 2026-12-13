#include "llm/lora_framework/domain_follower.h"
#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_blob_store.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <span>
#include <stdexcept>

namespace themis::llm::lora {

namespace {

bool isLowerHexSha256(const std::string& value) {
    if (value.size() != 64) {
        return false;
    }
    for (unsigned char ch : value) {
        if (!((ch >= '0' && ch <= '9') ||
              (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return true;
}

}  // namespace

DomainFollower::DomainFollower(
    Config config,
    std::shared_ptr<themisdb::sharding::RaftShardManager> manager,
    std::shared_ptr<themis::sharding::StaticFederationConfig> federation)
    : config_(std::move(config)),
      manager_(std::move(manager)),
      federation_(std::move(federation)) {
    if (config_.owner_shard_id.empty() ||
        config_.owner_node_id.empty() ||
        config_.consumer_shard_id.empty() ||
        config_.consumer_node_id.empty() ||
        config_.tenant_id.empty() ||
        config_.domain.empty() ||
        !isLowerHexSha256(config_.base_model_sha256) ||
        !config_.blob_retention_handler ||
        !config_.runtime_activation_handler ||
        !manager_ || !federation_) {
        throw std::invalid_argument(
            "DomainFollower requires complete owner/consumer identity, Raft, federation, "
            "blob-retention, and runtime-activation configuration");
    }
}

DomainFollower::Result DomainFollower::reconcile(
    themis::sharding::ShardRPCClient& client) {
    Result result;
    try {
        const auto domain = std::find_if(
            federation_->domains().begin(),
            federation_->domains().end(),
            [this](const themis::sharding::StaticDomainOwnership& candidate) {
                return candidate.tenant_id == config_.tenant_id &&
                    candidate.domain == config_.domain &&
                    candidate.base_model_digest ==
                        config_.base_model_sha256;
            });
        if (domain == federation_->domains().end() ||
            domain->owner_shard != config_.owner_shard_id ||
            std::find(
                domain->consumer_shards.begin(),
                domain->consumer_shards.end(),
                config_.consumer_shard_id) == domain->consumer_shards.end()) {
            result.error =
                "consumer domain is not authorized by pinned federation";
            return result;
        }

        const auto owner =
            client.getLoRAManifestState(
                config_.owner_node_id,
                config_.owner_shard_id,
                config_.read_timeout_ms);
        nlohmann::json projection =
            nlohmann::json::parse(owner.canonical_projection);
        if (!projection.is_object() ||
            projection.value("shard_id", "") != config_.owner_shard_id ||
            !projection.contains("aliases") ||
            !projection["aliases"].is_object() ||
            !projection.contains("cursor") ||
            !projection["cursor"].is_object() ||
            projection["cursor"].value("index", 0) !=
                owner.cursor_index ||
            projection["cursor"].value("term", 0) !=
                owner.cursor_term) {
            result.error = "owner projection identity or cursor mismatch";
            return result;
        }

        const nlohmann::json* selected_alias = nullptr;
        uint64_t selected_version = 0;
        for (const auto& [storage_key, alias] : projection["aliases"].items()) {
            (void)storage_key;
            if (!alias.is_object() ||
                !alias.contains("tenant_id") ||
                !alias.contains("domain") ||
                !alias.contains("base_model") ||
                !alias.contains("active_version") ||
                !alias.contains("versions")) {
                continue;
            }
            if (alias["tenant_id"].get<std::string>() != config_.tenant_id ||
                alias["domain"].value("name", "") != config_.domain ||
                alias["base_model"].value("gguf_sha256", "") !=
                    config_.base_model_sha256) {
                continue;
            }
            const auto active_version =
                alias["active_version"].get<uint64_t>();
            if (active_version == 0 ||
                !alias["versions"].is_object()) {
                continue;
            }
            const auto version_key = std::to_string(active_version);
            if (!alias["versions"].contains(version_key)) {
                continue;
            }
            const auto& record = alias["versions"][version_key];
            if (!record.is_object() ||
                record.value("state", "") != "ACTIVE") {
                continue;
            }
            selected_alias = &alias;
            selected_version = active_version;
            break;
        }
        if (!selected_alias) {
            result.error = "owner projection has no ACTIVE matching version";
            return result;
        }

        const auto& owner_record =
            selected_alias->at("versions")
                           .at(std::to_string(selected_version));
        const auto manifest = owner_record.at("manifest");
        if (!manifest.is_object()) {
            result.error = "ACTIVE owner version has no manifest";
            return result;
        }
        if (manifest.value("tenant_id", "") != config_.tenant_id ||
            manifest.value("shard_id", "") != config_.owner_shard_id ||
            !manifest.contains("domain") ||
            !manifest["domain"].is_object() ||
            manifest["domain"].value("name", "") != config_.domain ||
            manifest["domain"].value("owner_epoch", 0U) !=
                config_.owner_epoch ||
            !manifest.contains("base_model") ||
            !manifest["base_model"].is_object() ||
            manifest["base_model"].value("gguf_sha256", "") !=
                config_.base_model_sha256) {
            result.error =
                "ACTIVE owner manifest identity mismatches pinned domain";
            return result;
        }

        nlohmann::json follow = manifest;
        follow["op"] = "follow";
        follow.erase("expected_prev_version");
        follow.erase("voters");
        follow.erase("group_config_sha256");
        follow["shard_id"] = config_.consumer_shard_id;
        follow["proposer_node_id"] = config_.consumer_node_id;
        follow["owner_shard"] = config_.owner_shard_id;
        follow["owner_epoch"] = config_.owner_epoch;
        follow["owner_version"] = selected_version;
        follow["owner_committed_index"] = owner.cursor_index;
        follow["expected_alias_generation"] =
            selected_alias->value("alias_generation", 0);

        std::vector<std::string> consumer_voters;
        for (const auto& group : federation_->shards()) {
            if (group.shard_id == config_.consumer_shard_id) {
                consumer_voters = group.voters;
                break;
            }
        }
        if (consumer_voters.empty()) {
            result.error = "consumer shard is not present in pinned federation";
            return result;
        }

        const auto identity =
            config_.tenant_id + "\n" +
            config_.domain + "\n" +
            config_.base_model_sha256 + "\n" +
            config_.owner_shard_id + "\n" +
            std::to_string(selected_version) + "\n" +
            std::to_string(owner.cursor_index);
        const auto identity_digest =
            AdapterMerkle::toHex(AdapterMerkle::sha256(
                std::as_bytes(std::span(identity.data(), identity.size()))));
        follow["request_id"] =
            identity_digest.substr(0, 8) + "-" +
            identity_digest.substr(8, 4) + "-4" +
            identity_digest.substr(13, 3) + "-8" +
            identity_digest.substr(16, 3) + "-" +
            identity_digest.substr(19, 12);

        result.owner_version = selected_version;
        result.owner_committed_index = owner.cursor_index;
        result.request_id = follow["request_id"].get<std::string>();
        if (!config_.blob_retention_handler(
                config_.consumer_shard_id,
                manifest,
                result.request_id,
                result.owner_version,
                client)) {
            result.error = "consumer blob-retention handler failed";
            return result;
        }

        const auto proof =
            manager_->proposeAndVerifyAdapterManifest(
                config_.consumer_shard_id,
                follow,
                config_.proposal_timeout);
        result.consumer_raft_index = proof.raft_index;
        result.consumer_raft_term = proof.raft_term;
        result.reconciled = proof.applied;
        result.error = proof.error;
        if (result.reconciled &&
            !config_.runtime_activation_handler(
                config_.consumer_shard_id,
                manifest,
                result.request_id,
                result.owner_version)) {
            result.reconciled = false;
            result.error = "consumer runtime activation handler failed";
        }
        return result;
    } catch (const std::exception& error) {
        result.error = error.what();
        return result;
    }
}

}  // namespace themis::llm::lora
