#include "llm/lora_framework/domain_follower.h"

#include "llm/lora_framework/adapter_blob_store.h"
#include "llm/lora_framework/adapter_manifest_command.h"

#include <algorithm>
#include <span>
#include <stdexcept>
#include <utility>

namespace themis::llm::lora {
namespace {

bool isLowerHexSha256(const std::string& value) {
    if (value.size() != 64U) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

bool isLowerHexIncarnation(const std::string& value) {
    if (value.size() != 32U) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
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
        !isLowerHexIncarnation(config_.node_incarnation) ||
        config_.tenant_id.empty() ||
        config_.domain.empty() ||
        config_.adapter_id.empty() ||
        !isLowerHexSha256(config_.base_model_sha256) ||
        !config_.blob_retention_handler ||
        !config_.runtime_activation_handler ||
        !config_.runtime_commit_handler ||
        !config_.runtime_rollback_handler ||
        !manager_ || !federation_) {
        throw std::invalid_argument(
            "DomainFollower requires complete owner/consumer identity, Raft, "
            "federation, blob-retention and runtime-activation configuration");
    }
}

DomainFollower::Result DomainFollower::reconcile(
    themis::sharding::ShardRPCClient& client) {
    Result result;
    bool runtime_staged = false;
    try {
        const auto domain = std::find_if(
            federation_->domains().begin(),
            federation_->domains().end(),
            [this](const themis::sharding::StaticDomainOwnership& candidate) {
                return candidate.tenant_id == config_.tenant_id &&
                    candidate.domain == config_.domain &&
                    candidate.base_model_digest == config_.base_model_sha256;
            });
        if (domain == federation_->domains().end() ||
            domain->owner_shard != config_.owner_shard_id ||
            std::find(domain->consumer_shards.begin(),
                      domain->consumer_shards.end(),
                      config_.consumer_shard_id) ==
                domain->consumer_shards.end()) {
            result.error = "consumer domain is not authorized by pinned federation";
            return result;
        }

        const auto owner = client.getLoRAManifestState(
            config_.owner_node_id,
            config_.owner_shard_id,
            config_.read_timeout_ms);
        const auto projection = nlohmann::json::parse(owner.canonical_projection);
        if (!projection.is_object() ||
            projection.value("shard_id", "") != config_.owner_shard_id ||
            projection.value(
                "bootstrap_config_sha256", "") != federation_->digest() ||
            !projection.contains("aliases") ||
            !projection["aliases"].is_object() ||
            !projection.contains("cursor") ||
            !projection["cursor"].is_object() ||
            projection["cursor"].value("index", 0U) != owner.cursor_index ||
            projection["cursor"].value("term", 0U) != owner.cursor_term) {
            result.error = "owner projection identity or cursor mismatch";
            return result;
        }

        const nlohmann::json* selected_alias = nullptr;
        std::uint64_t selected_version = 0;
        for (const auto& [storage_key, alias] : projection["aliases"].items()) {
            (void)storage_key;
            if (!alias.is_object() ||
                !alias.contains("tenant_id") ||
                !alias.contains("adapter_id") ||
                !alias.contains("domain") ||
                !alias.contains("base_model") ||
                !alias.contains("active_version") ||
                !alias.contains("versions")) {
                continue;
            }
            if (alias["tenant_id"] != config_.tenant_id ||
                alias["adapter_id"] != config_.adapter_id ||
                alias["domain"].value("name", "") != config_.domain ||
                alias["base_model"].value("gguf_sha256", "") !=
                    config_.base_model_sha256) {
                continue;
            }
            const auto active_version =
                alias["active_version"].get<std::uint64_t>();
            const auto version_key = std::to_string(active_version);
            if (active_version == 0 ||
                !alias["versions"].is_object() ||
                !alias["versions"].contains(version_key)) {
                continue;
            }
            const auto& record = alias["versions"][version_key];
            if (record.is_object() && record.value("state", "") == "ACTIVE") {
                selected_alias = &alias;
                selected_version = active_version;
                break;
            }
        }
        if (!selected_alias) {
            result.error = "owner projection has no ACTIVE matching version";
            return result;
        }

        const auto& owner_record =
            selected_alias->at("versions").at(std::to_string(selected_version));
        const auto& manifest = owner_record.at("manifest");
        if (!manifest.is_object() ||
            manifest.value("tenant_id", "") != config_.tenant_id ||
            manifest.value("adapter_id", "") != config_.adapter_id ||
            manifest.value("shard_id", "") != config_.owner_shard_id ||
            !manifest.contains("domain") ||
            !manifest["domain"].is_object() ||
            manifest["domain"].value("name", "") != config_.domain ||
            manifest["domain"].value("owner_epoch", 0U) != config_.owner_epoch ||
            manifest["domain"].value(
                "domain_config_sha256", "") !=
                AdapterManifestStateMachine::computeDomainConfigDigest(
                    *domain) ||
            !manifest.contains("base_model") ||
            !manifest["base_model"].is_object() ||
            manifest["base_model"].value("gguf_sha256", "") !=
                config_.base_model_sha256) {
            result.error = "ACTIVE owner manifest identity mismatches pinned domain";
            return result;
        }

        auto follow = manifest;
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
        nlohmann::json consumer_projection;
        std::string consumer_projection_error;
        if (!manager_->readAdapterManifestProjection(
                config_.consumer_shard_id,
                consumer_projection,
                consumer_projection_error)) {
            result.error =
                "consumer manifest projection is unavailable: " +
                consumer_projection_error;
            return result;
        }
        std::uint64_t consumer_alias_generation = 0;
        bool existing_consumer_record = false;
        if (!consumer_projection.contains("aliases") ||
            !consumer_projection["aliases"].is_object()) {
            result.error = "consumer manifest projection aliases are invalid";
            return result;
        }
        for (const auto& [storage_key, alias] :
             consumer_projection["aliases"].items()) {
            (void)storage_key;
            if (alias.is_object() &&
                alias.value("tenant_id", "") == config_.tenant_id &&
                alias.value("adapter_id", "") == config_.adapter_id &&
                alias.contains("domain") &&
                alias["domain"].is_object() &&
                alias["domain"].value("name", "") == config_.domain &&
                alias.contains("base_model") &&
                alias["base_model"].is_object() &&
                alias["base_model"].value("gguf_sha256", "") ==
                    config_.base_model_sha256) {
                consumer_alias_generation =
                    alias.value("alias_generation", 0U);
                const auto version_key = std::to_string(selected_version);
                existing_consumer_record =
                    alias.contains("versions") &&
                    alias["versions"].is_object() &&
                    alias["versions"].contains(version_key) &&
                    alias["versions"][version_key].is_object() &&
                    (alias["versions"][version_key].value("state", "") ==
                         "PUBLISHED" ||
                     alias["versions"][version_key].value("state", "") ==
                         "ACTIVE");
                break;
            }
        }
        follow["expected_alias_generation"] =
            consumer_alias_generation;

        const auto consumer_group = std::find_if(
            federation_->shards().begin(),
            federation_->shards().end(),
            [this](const auto& group) {
                return group.shard_id == config_.consumer_shard_id;
            });
        if (consumer_group == federation_->shards().end() ||
            consumer_group->voters.empty() ||
            consumer_group->voters.size() != 1U ||
            consumer_group->voters.front() != config_.consumer_node_id) {
            result.error =
                "consumer activation requires exactly one configured local voter";
            return result;
        }

        const auto identity =
            config_.tenant_id + "\n" +
            config_.domain + "\n" +
            config_.adapter_id + "\n" +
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

        auto follow_projection = consumer_projection;
        if (!existing_consumer_record) {
            const auto proof = manager_->proposeAndVerifyAdapterManifest(
                config_.consumer_shard_id,
                follow,
                config_.proposal_timeout);
            result.consumer_raft_index = proof.raft_index;
            result.consumer_raft_term = proof.raft_term;
            result.error = proof.error;
            follow_projection = proof.projection;
            if (!proof.applied) {
                std::string read_error;
                if (!manager_->readAdapterManifestProjection(
                        config_.consumer_shard_id,
                        follow_projection,
                        read_error)) {
                    result.error = proof.error.empty()
                        ? "consumer follow was not applied"
                        : proof.error;
                    return result;
                }
            }
        }

        const nlohmann::json* consumer_alias = nullptr;
        const nlohmann::json* consumer_record = nullptr;
        if (!follow_projection.contains("aliases") ||
            !follow_projection["aliases"].is_object()) {
            result.error =
                "consumer follow projection has no valid aliases";
            return result;
        }
        for (const auto& [storage_key, alias] :
             follow_projection["aliases"].items()) {
            (void)storage_key;
            if (!alias.is_object() ||
                alias.value("tenant_id", "") != config_.tenant_id ||
                alias.value("adapter_id", "") != config_.adapter_id ||
                !alias.contains("domain") ||
                !alias["domain"].is_object() ||
                alias["domain"].value("name", "") != config_.domain ||
                !alias.contains("base_model") ||
                !alias["base_model"].is_object() ||
                alias["base_model"].value("gguf_sha256", "") !=
                    config_.base_model_sha256 ||
                !alias.contains("versions") ||
                !alias["versions"].is_object()) {
                continue;
            }
            const auto version_key =
                std::to_string(result.owner_version);
            if (!alias["versions"].contains(version_key)) {
                continue;
            }
            consumer_alias = &alias;
            consumer_record = &alias["versions"][version_key];
            break;
        }
        if (!consumer_alias || !consumer_record ||
            !consumer_record->is_object() ||
            consumer_record->value("serving_sha256", "") !=
                manifest["artifacts"][0]["sha256"]
                    .get<std::string>()) {
            result.error =
                "consumer follow was not recorded for the owner version";
            return result;
        }

        bool runtime_loaded = false;
        try {
            runtime_loaded = config_.runtime_activation_handler(
                config_.consumer_shard_id,
                manifest,
                result.request_id,
                result.owner_version);
        } catch (const std::exception& exception) {
            result.error = exception.what();
        }
        if (!runtime_loaded) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
            if (result.error.empty()) {
                result.error =
                    "consumer runtime activation handler failed";
            }
            return result;
        }
        runtime_staged = true;

        const auto record_state =
            consumer_record->value("state", std::string{});
        if (record_state == "ACTIVE") {
            bool runtime_committed = false;
            try {
                runtime_committed = config_.runtime_commit_handler(
                    config_.consumer_shard_id,
                    manifest,
                    result.request_id,
                    result.owner_version);
            } catch (const std::exception& exception) {
                result.error = exception.what();
            }
            if (!runtime_committed) {
                (void)config_.runtime_rollback_handler(
                    config_.consumer_shard_id, config_.adapter_id);
                if (result.error.empty()) {
                    result.error =
                        "consumer runtime commit handler failed";
                }
                return result;
            }
            result.reconciled = true;
            result.error.clear();
            runtime_staged = false;
            return result;
        }
        if (record_state != "PUBLISHED" ||
            !consumer_alias->contains("open_round") ||
            consumer_alias->at("open_round").is_null()) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
            result.error =
                "consumer version has no open PUBLISHED activation round";
            return result;
        }

        const auto activation_consumer_group = std::find_if(
            federation_->shards().begin(),
            federation_->shards().end(),
            [this](const auto& group) {
                return group.shard_id == config_.consumer_shard_id;
            });
        if (activation_consumer_group == federation_->shards().end() ||
            activation_consumer_group->voters.size() != 1U ||
            activation_consumer_group->voters.front() !=
                config_.consumer_node_id) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
            result.error =
                "consumer activation requires one configured local voter";
            return result;
        }

        const auto make_request_id =
            [this, owner_version = result.owner_version](
                std::string_view operation) {
            const auto identity =
                config_.consumer_shard_id + "\n" +
                config_.adapter_id + "\n" +
                config_.node_incarnation + "\n" +
                std::to_string(config_.owner_epoch) + "\n" +
                std::to_string(owner_version) + "\n" +
                std::string(operation);
            const auto digest =
                AdapterMerkle::toHex(AdapterMerkle::sha256(
                    std::as_bytes(
                        std::span(identity.data(), identity.size()))));
            return digest.substr(0, 8) + "-" +
                digest.substr(8, 4) + "-4" +
                digest.substr(13, 3) + "-8" +
                digest.substr(16, 3) + "-" +
                digest.substr(19, 12);
        };
        const auto round_id =
            consumer_record->at("round_id").get<std::string>();
        const auto receipt_sequence =
            follow_projection["cursor"].value("index", 0U) + 1U;
        const bool receipt_already_loaded =
            consumer_record->contains("receipts") &&
            consumer_record->at("receipts").contains(
                config_.consumer_node_id) &&
            consumer_record->at("receipts")
                    .at(config_.consumer_node_id)
                    .value("round_id", "") == round_id &&
            consumer_record->at("receipts")
                    .at(config_.consumer_node_id)
                    .value("node_incarnation", "") ==
                config_.node_incarnation &&
            consumer_record->at("receipts")
                    .at(config_.consumer_node_id)
                    .value("node_state", "") == "loaded";
        nlohmann::json receipt = {
            {"schema", "themisdb.lora.manifest.v1"},
            {"op", "receipt"},
            {"request_id", make_request_id("receipt")},
            {"tenant_id", config_.tenant_id},
            {"shard_id", config_.consumer_shard_id},
            {"adapter_id", config_.adapter_id},
            {"proposer_node_id", config_.consumer_node_id},
            {"version", result.owner_version},
            {"round_id", round_id},
            {"node_id", config_.consumer_node_id},
            {"node_incarnation", config_.node_incarnation},
            {"seq", receipt_sequence},
            {"node_state", "loaded"},
            {"serving_sha256",
             consumer_record->at("serving_sha256")},
        };
        if (!receipt_already_loaded) {
            const auto receipt_proof =
                manager_->proposeAndVerifyAdapterManifest(
                    config_.consumer_shard_id,
                    receipt,
                    config_.proposal_timeout);
            if (!receipt_proof.applied) {
                (void)config_.runtime_rollback_handler(
                    config_.consumer_shard_id, config_.adapter_id);
                result.error = "consumer receipt apply failed: " +
                    receipt_proof.error;
                return result;
            }
        }

        nlohmann::json activate = {
            {"schema", "themisdb.lora.manifest.v1"},
            {"op", "activate"},
            {"request_id", make_request_id("activate")},
            {"tenant_id", config_.tenant_id},
            {"shard_id", config_.consumer_shard_id},
            {"adapter_id", config_.adapter_id},
            {"proposer_node_id", config_.consumer_node_id},
            {"version", result.owner_version},
            {"round_id", round_id},
            {"expected_alias_generation",
             consumer_alias->value(
                 "alias_generation", std::uint64_t{0})},
        };
        const auto activate_proof =
            manager_->proposeAndVerifyAdapterManifest(
                config_.consumer_shard_id,
                activate,
                config_.proposal_timeout);
        result.consumer_raft_index = activate_proof.raft_index;
        result.consumer_raft_term = activate_proof.raft_term;
        if (!activate_proof.applied) {
            nlohmann::json latest_projection;
            std::string latest_error;
            if (manager_->readAdapterManifestProjection(
                    config_.consumer_shard_id,
                    latest_projection,
                    latest_error)) {
                for (const auto& [storage_key, alias] :
                     latest_projection["aliases"].items()) {
                    (void)storage_key;
                    if (alias.value("tenant_id", "") ==
                            config_.tenant_id &&
                        alias.value("adapter_id", "") ==
                            config_.adapter_id &&
                        alias.contains("domain") &&
                        alias["domain"].is_object() &&
                        alias["domain"].value("name", "") ==
                            config_.domain &&
                        alias.contains("base_model") &&
                        alias["base_model"].is_object() &&
                        alias["base_model"].value(
                            "gguf_sha256", "") ==
                            config_.base_model_sha256 &&
                        alias.value(
                            "active_version",
                            std::uint64_t{0}) ==
                            result.owner_version) {
                        const auto version_key =
                            std::to_string(result.owner_version);
                        if (!alias.contains("versions") ||
                            !alias["versions"].is_object() ||
                            !alias["versions"].contains(
                                version_key)) {
                            continue;
                        }
                        const auto& active_record =
                            alias["versions"][version_key];
                        if (!active_record.contains("manifest") ||
                            active_record["manifest"].value(
                                "request_id", "") !=
                                result.request_id ||
                            active_record.value(
                                "serving_sha256", "") !=
                                consumer_record->value(
                                    "serving_sha256", "")) {
                            continue;
                        }
                        bool runtime_committed = false;
                        try {
                            runtime_committed =
                                config_.runtime_commit_handler(
                                    config_.consumer_shard_id,
                                    manifest,
                                    result.request_id,
                                    result.owner_version);
                        } catch (const std::exception& exception) {
                            result.error = exception.what();
                        }
                        if (!runtime_committed) {
                            (void)config_.runtime_rollback_handler(
                                config_.consumer_shard_id,
                                config_.adapter_id);
                            if (result.error.empty()) {
                                result.error =
                                    "consumer runtime commit failed after "
                                    "observing ACTIVE";
                            }
                            return result;
                        }
                        result.reconciled = true;
                        result.error.clear();
                        return result;
                    }
                }
            }
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
            result.error = "consumer activation apply failed: " +
                activate_proof.error;
            return result;
        }
        bool runtime_committed = false;
        try {
            runtime_committed = config_.runtime_commit_handler(
                config_.consumer_shard_id,
                manifest,
                result.request_id,
                result.owner_version);
        } catch (const std::exception& exception) {
            result.error = exception.what();
        }
        if (!runtime_committed) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
            if (result.error.empty()) {
                result.error =
                    "consumer runtime commit handler failed after Raft ACTIVE";
            }
            return result;
        }
        result.reconciled = true;
        result.error.clear();
        runtime_staged = false;
        return result;
    } catch (const std::exception& error) {
        if (runtime_staged) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
        }
        result.error = error.what();
        return result;
    } catch (...) {
        if (runtime_staged) {
            (void)config_.runtime_rollback_handler(
                config_.consumer_shard_id, config_.adapter_id);
        }
        result.error =
            "consumer reconciliation threw a non-standard exception";
        return result;
    }
}

}  // namespace themis::llm::lora
