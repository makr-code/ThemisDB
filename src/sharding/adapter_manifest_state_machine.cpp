/**
 * @file adapter_manifest_state_machine.cpp
 * @brief Durable deterministic apply for Raft-replicated LoRA manifests.
 */

#include "llm/lora_framework/adapter_manifest_command.h"
#include "llm/lora_framework/adapter_manifest_state_machine.h"

#include "sharding/raft_log.h"
#include "storage/rocksdb_wrapper.h"

#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace themis::llm::lora {
namespace {

using Json = AdapterManifestStateMachine::Json;
using Status = AdapterManifestStateMachine::Status;
using Cursor = AdapterManifestStateMachine::Cursor;
using Result = AdapterManifestStateMachine::Result;

constexpr std::string_view kProjectionSchema =
    "themisdb.lora.manifest-projection.v1";
constexpr std::string_view kSnapshotSchema =
    "themisdb.lora.manifest-snapshot.v1";
constexpr std::string_view kStateKeyPrefix = "lora:manifest-sm:v1:";
constexpr std::size_t kMaxOutcomeEntries = 100000;

[[nodiscard]] std::string sha256Hex(std::string_view bytes) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), digest.data(), &digest_size,
                   EVP_sha256(), nullptr) != 1 ||
        digest_size != 32U) {
        throw std::runtime_error("SHA-256 digest computation failed");
    }

    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int i = 0; i < digest_size; ++i) {
        result.push_back(kHex[digest[i] >> 4]);
        result.push_back(kHex[digest[i] & 0x0f]);
    }
    return result;
}

void appendLengthPrefixed(std::string& output, std::string_view value) {
    output += std::to_string(value.size());
    output.push_back(':');
    output.append(value.data(), value.size());
    output.push_back('\n');
}

[[nodiscard]] bool isLowerSha256(std::string_view value) noexcept {
    return value.size() == 64U &&
        std::all_of(value.begin(), value.end(), [](const char byte) {
            return (byte >= '0' && byte <= '9') ||
                   (byte >= 'a' && byte <= 'f');
        });
}

[[nodiscard]] bool isLowerHex(std::string_view value) noexcept {
    return std::all_of(value.begin(), value.end(), [](const char byte) {
        return (byte >= '0' && byte <= '9') ||
               (byte >= 'a' && byte <= 'f');
    });
}

[[nodiscard]] bool isIdentifier(std::string_view value) noexcept {
    if (value.empty() || value.size() > 128U) {
        return false;
    }
    const auto alphanumeric = [](unsigned char ch) {
        return (ch >= 'A' && ch <= 'Z') ||
               (ch >= 'a' && ch <= 'z') ||
               (ch >= '0' && ch <= '9');
    };
    if (!alphanumeric(static_cast<unsigned char>(value.front()))) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [&](char raw) {
        const auto ch = static_cast<unsigned char>(raw);
        return alphanumeric(ch) || ch == '_' || ch == '-' ||
               ch == '.' || ch == ':';
    });
}

[[nodiscard]] std::string versionKey(uint64_t version) {
    return std::to_string(version);
}

[[nodiscard]] uint64_t unsignedValue(const Json& value) {
    if (value.is_number_unsigned()) {
        return value.get<uint64_t>();
    }
    if (!value.is_number_integer()) {
        throw std::invalid_argument("persisted integer field has the wrong type");
    }
    const auto signed_value = value.get<int64_t>();
    if (signed_value < 0) {
        throw std::invalid_argument("persisted integer field is negative");
    }
    return static_cast<uint64_t>(signed_value);
}

[[nodiscard]] std::string jsonString(
    const Json& object, const char* field) {
    if (!object.is_object() || !object.contains(field) ||
        !object[field].is_string()) {
        throw std::invalid_argument(
            std::string("missing or malformed persisted field: ") + field);
    }
    return object[field].get<std::string>();
}

[[nodiscard]] uint64_t jsonUnsigned(
    const Json& object, const char* field) {
    if (!object.is_object() || !object.contains(field)) {
        throw std::invalid_argument(
            std::string("missing persisted integer field: ") + field);
    }
    return unsignedValue(object[field]);
}

[[nodiscard]] std::string entryBytes(
    const std::vector<uint8_t>& bytes) {
    return std::string(
        reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

[[nodiscard]] std::vector<uint8_t> bytesOf(std::string_view bytes) {
    return {bytes.begin(), bytes.end()};
}

[[nodiscard]] Result result(
    Status status, Cursor cursor = {}, std::string outcome = {},
    std::string error = {}) {
    return {status, std::move(cursor), std::move(outcome), std::move(error)};
}

[[nodiscard]] std::string aliasKey(
    std::string_view tenant_id, std::string_view shard_id,
    std::string_view adapter_id) {
    std::string key;
    appendLengthPrefixed(key, tenant_id);
    appendLengthPrefixed(key, shard_id);
    appendLengthPrefixed(key, adapter_id);
    return key;
}

[[nodiscard]] const Json* findVersion(
    const Json& alias, uint64_t version) {
    if (!alias.contains("versions") || !alias["versions"].is_object()) {
        return nullptr;
    }
    const auto key = versionKey(version);
    const auto it = alias["versions"].find(key);
    return it == alias["versions"].end() ? nullptr : &*it;
}

[[nodiscard]] Json* findVersion(Json& alias, uint64_t version) {
    if (!alias.contains("versions") || !alias["versions"].is_object()) {
        return nullptr;
    }
    const auto key = versionKey(version);
    const auto it = alias["versions"].find(key);
    return it == alias["versions"].end() ? nullptr : &*it;
}

[[nodiscard]] std::string servingDigest(const Json& payload) {
    return payload.at("artifacts").at(0).at("sha256").get<std::string>();
}

[[nodiscard]] std::string deterministicRoundId(uint64_t index) {
    return "r" + std::to_string(index);
}

}  // namespace

AdapterManifestStateMachine::AdapterManifestStateMachine(Config config)
    : config_(std::move(config)) {
    if (config_.shard_id.empty() || !config_.storage ||
        !config_.storage->isOpen() || !config_.federation) {
        throw std::invalid_argument(
            "manifest state machine requires a shard ID, open RocksDB and pinned federation");
    }
    const auto shard = std::find_if(
        config_.federation->shards().begin(),
        config_.federation->shards().end(),
        [&](const auto& item) { return item.shard_id == config_.shard_id; });
    if (shard == config_.federation->shards().end() || shard->voters.empty()) {
        throw std::invalid_argument(
            "manifest state machine shard is absent from static federation voters");
    }
    if (!isLowerSha256(config_.federation->digest())) {
        throw std::invalid_argument(
            "manifest state machine federation digest is invalid");
    }
}

std::string AdapterManifestStateMachine::stateKey() const {
    return std::string(kStateKeyPrefix) + config_.shard_id;
}

AdapterManifestStateMachine::Json
AdapterManifestStateMachine::genesisProjection() const {
    return Json{
        {"schema", kProjectionSchema},
        {"shard_id", config_.shard_id},
        {"bootstrap_config_sha256", config_.federation->digest()},
        {"cursor", {
            {"index", 0},
            {"term", 0},
            {"command_sha256", ""},
        }},
        {"aliases", Json::object()},
        {"dedup", Json::object()},
        {"outcomes", Json::array()},
    };
}

std::string AdapterManifestStateMachine::computeDomainConfigDigest(
    const themis::sharding::StaticDomainOwnership& ownership) {
    std::string canonical = "themisdb.lora.domain-config.v1\n";
    appendLengthPrefixed(canonical, ownership.tenant_id);
    appendLengthPrefixed(canonical, ownership.domain);
    appendLengthPrefixed(canonical, ownership.base_model_digest);
    appendLengthPrefixed(canonical, ownership.catalog_digest);
    appendLengthPrefixed(canonical, ownership.owner_shard);
    auto consumers = ownership.consumer_shards;
    std::sort(consumers.begin(), consumers.end());
    appendLengthPrefixed(
        canonical, std::to_string(AdapterManifestStateMachine::kBootstrapOwnerEpoch));
    for (const auto& consumer : consumers) {
        appendLengthPrefixed(canonical, consumer);
    }
    return sha256Hex(canonical);
}

std::string AdapterManifestStateMachine::computeGroupConfigDigest(
    std::string_view shard_id, const std::vector<std::string>& voters) {
    if (!isIdentifier(shard_id) || voters.empty()) {
        throw std::invalid_argument(
            "group digest requires a shard ID and a non-empty voter set");
    }
    auto normalized = voters;
    if (std::any_of(normalized.begin(), normalized.end(),
                    [](const auto& voter) { return !isIdentifier(voter); })) {
        throw std::invalid_argument("group digest contains an invalid voter ID");
    }
    std::sort(normalized.begin(), normalized.end());
    if (std::adjacent_find(normalized.begin(), normalized.end()) !=
        normalized.end()) {
        throw std::invalid_argument("group digest voter IDs must be unique");
    }
    std::string canonical = "themisdb.raft-group-config.v1\n";
    appendLengthPrefixed(canonical, shard_id);
    for (const auto& voter : normalized) {
        if (voter.empty()) {
            throw std::invalid_argument("group digest voter IDs must not be empty");
        }
        appendLengthPrefixed(canonical, voter);
    }
    return sha256Hex(canonical);
}

bool AdapterManifestStateMachine::validateProjection(
    const Json& projection, std::string& error) const {
    try {
        if (!projection.is_object() ||
            jsonString(projection, "schema") != kProjectionSchema ||
            jsonString(projection, "shard_id") != config_.shard_id ||
            jsonString(projection, "bootstrap_config_sha256") !=
                config_.federation->digest()) {
            error = "manifest projection schema, shard or pinned config identity mismatch";
            return false;
        }
        const auto& cursor = projection.at("cursor");
        const auto cursor_index = jsonUnsigned(cursor, "index");
        const auto cursor_term = jsonUnsigned(cursor, "term");
        const auto cursor_digest = jsonString(cursor, "command_sha256");
        if ((cursor_index == 0U) != (cursor_term == 0U) ||
            (cursor_index == 0U && !cursor_digest.empty()) ||
            (cursor_index != 0U && !isLowerSha256(cursor_digest))) {
            error = "manifest projection cursor invariants are invalid";
            return false;
        }
        if (!projection.contains("aliases") ||
            !projection["aliases"].is_object() ||
            !projection.contains("dedup") ||
            !projection["dedup"].is_object() ||
            projection["dedup"].size() > kMaxDedupEntries ||
            !projection.contains("outcomes") ||
            !projection["outcomes"].is_array() ||
            projection["outcomes"].size() > kMaxOutcomeEntries) {
            error = "manifest projection collections are malformed or exceed limits";
            return false;
        }

        for (auto alias_it = projection["aliases"].begin();
             alias_it != projection["aliases"].end(); ++alias_it) {
            const auto& alias = alias_it.value();
            if (!alias.is_object() ||
                jsonString(alias, "shard_id") != config_.shard_id ||
                jsonString(alias, "tenant_id").empty() ||
                jsonString(alias, "adapter_id").empty()) {
                error = "manifest alias identity is invalid";
                return false;
            }
            const auto role = jsonString(alias, "role");
            if (role != "owner" && role != "consumer") {
                error = "manifest alias role is invalid";
                return false;
            }
            const auto& domain = alias.at("domain");
            const auto& base_model = alias.at("base_model");
            const auto domain_name = jsonString(domain, "name");
            const auto base_digest = jsonString(base_model, "gguf_sha256");
            const auto ownership = std::find_if(
                config_.federation->domains().begin(),
                config_.federation->domains().end(),
                [&](const auto& candidate) {
                    return candidate.tenant_id ==
                               jsonString(alias, "tenant_id") &&
                           candidate.domain == domain_name &&
                           candidate.base_model_digest == base_digest;
                });
            if (ownership == config_.federation->domains().end() ||
                jsonUnsigned(domain, "owner_epoch") != kBootstrapOwnerEpoch ||
                jsonString(domain, "domain_config_sha256") !=
                    computeDomainConfigDigest(*ownership) ||
                jsonString(base_model, "name").empty()) {
                error = "manifest alias is inconsistent with pinned domain identity";
                return false;
            }
            const auto configured_model = std::find_if(
                config_.federation->baseModels().begin(),
                config_.federation->baseModels().end(),
                [&](const auto& candidate) {
                    return candidate.model_id ==
                               jsonString(base_model, "name") &&
                           candidate.sha256 == base_digest;
                });
            if (configured_model == config_.federation->baseModels().end()) {
                error = "manifest alias base model is absent from pinned catalog";
                return false;
            }
            const bool owner_role =
                ownership->owner_shard == config_.shard_id;
            const bool consumer_role =
                std::find(ownership->consumer_shards.begin(),
                          ownership->consumer_shards.end(),
                          config_.shard_id) !=
                ownership->consumer_shards.end();
            if ((role == "owner" && !owner_role) ||
                (role == "consumer" && !consumer_role)) {
                error = "manifest alias role is not permitted by pinned federation";
                return false;
            }
            const auto configured_group = std::find_if(
                config_.federation->shards().begin(),
                config_.federation->shards().end(),
                [&](const auto& item) {
                    return item.shard_id == config_.shard_id;
                });
            if (configured_group == config_.federation->shards().end()) {
                error = "manifest shard is absent from pinned voter config";
                return false;
            }
            const auto high_water = jsonUnsigned(alias, "publication_high_water");
            const auto alias_generation = jsonUnsigned(alias, "alias_generation");
            const auto active_version = jsonUnsigned(alias, "active_version");
            const auto active_digest = jsonString(alias, "active_digest");
            if (!alias.at("versions").is_object() ||
                !alias.at("erasure_holds").is_object() ||
                !alias.at("last_followed").is_object()) {
                error = "manifest alias state collections are malformed";
                return false;
            }
            uint64_t max_version = 0;
            bool has_open_activation = !alias.at("open_round").is_null();
            for (auto version_it = alias["versions"].begin();
                 version_it != alias["versions"].end(); ++version_it) {
                const auto version = std::stoull(version_it.key());
                if (version == 0U || versionKey(version) != version_it.key()) {
                    error = "manifest version key is not canonical";
                    return false;
                }
                max_version = std::max(max_version, static_cast<uint64_t>(version));
                const auto& record = version_it.value();
                const auto state = jsonString(record, "state");
                const auto version_role = jsonString(record, "role");
                if (state != "PUBLISHED" && state != "ACTIVATING" &&
                    state != "ACTIVE" && state != "SUPERSEDED" &&
                    state != "ABORTED" && state != "RETIRED" &&
                    state != "PURGED") {
                    error = "manifest version state is invalid";
                    return false;
                }
                if (version_role != role) {
                    error = "manifest version role differs from its alias role";
                    return false;
                }
                if ((state == "PUBLISHED" || state == "ACTIVATING") &&
                    !has_open_activation) {
                    error = "non-terminal manifest version has no open round";
                    return false;
                }
                if (!record.at("manifest").is_object() ||
                    !record.at("voters").is_array() ||
                    record.at("voters").empty() ||
                    !record.at("receipts").is_object() ||
                    !isLowerSha256(jsonString(record, "serving_sha256")) ||
                    !isLowerSha256(jsonString(record, "group_config_sha256"))) {
                    error = "manifest immutable version metadata is malformed";
                    return false;
                }
                if (                record.at("voters") != Json(configured_group->voters) ||
                    jsonString(record, "group_config_sha256") !=
                        computeGroupConfigDigest(
                            config_.shard_id, configured_group->voters) ||
                    record.at("manifest").at("tenant_id") !=
                        alias.at("tenant_id") ||
                    record.at("manifest").at("shard_id") !=
                        alias.at("shard_id") ||
                    record.at("manifest").at("adapter_id") !=
                        alias.at("adapter_id") ||
                    record.at("manifest").at("domain") !=
                        alias.at("domain") ||
                    record.at("manifest").at("base_model") !=
                        alias.at("base_model") ||
                    (role == "owner" &&
                     record.at("manifest").at("op") != "publish") ||
                    (role == "consumer" &&
                     record.at("manifest").at("op") != "follow") ||
                    record.at("manifest").at("artifacts").at(0).at("sha256") !=
                        record.at("serving_sha256")) {
                    error = "manifest version identity or voter snapshot is inconsistent";
                    return false;
                }
                for (const auto& voter : record.at("voters")) {
                    if (!voter.is_string() || voter.get<std::string>().empty()) {
                        error = "manifest voter snapshot is malformed";
                        return false;
                    }
                }
                for (const auto& receipt_entry :
                     record.at("receipts").items()) {
                    const auto voter = std::find(
                        record.at("voters").begin(),
                        record.at("voters").end(),
                        Json(receipt_entry.key()));
                    const auto& receipt = receipt_entry.value();
                    const auto node_state =
                        jsonString(receipt, "node_state");
                    if (voter == record.at("voters").end() ||
                        (node_state != "stored" && node_state != "loaded" &&
                         node_state != "failed") ||
                        jsonString(receipt, "round_id") !=
                            jsonString(record, "round_id") ||
                        jsonString(receipt, "serving_sha256") !=
                            jsonString(record, "serving_sha256") ||
                        jsonString(receipt, "node_incarnation").size() != 32U ||
                        !isLowerHex(jsonString(receipt, "node_incarnation"))) {
                        error = "manifest receipt projection is invalid";
                        return false;
                    }
                    (void)jsonUnsigned(receipt, "seq");
                    (void)jsonString(receipt, "error_code");
                }
            }
            if (high_water < max_version) {
                error = "publication high-water is below a persisted version";
                return false;
            }
            if (active_version == 0U) {
                if (!active_digest.empty()) {
                    error = "empty active alias has a non-empty digest";
                    return false;
                }
            } else {
                const auto* active = findVersion(alias, active_version);
                if (!active || jsonString(*active, "state") != "ACTIVE" ||
                    jsonString(*active, "serving_sha256") != active_digest) {
                    error = "active alias target does not match an ACTIVE version";
                    return false;
                }
            }
            if (alias_generation == 0U && active_version != 0U) {
                error = "active alias has a zero generation";
                return false;
            }
            (void)jsonUnsigned(alias.at("last_followed"), "owner_version");
            (void)jsonUnsigned(alias.at("last_followed"), "owner_committed_index");
            if (!alias.at("open_round").is_null()) {
                const auto& round = alias.at("open_round");
                const auto round_version = jsonUnsigned(round, "version");
                const auto* version = findVersion(alias, round_version);
                if (!version ||
                    jsonString(*version, "round_id") !=
                        jsonString(round, "round_id") ||
                    jsonUnsigned(round, "opened_index") == 0U ||
                    jsonUnsigned(round, "expected_alias_generation") !=
                        alias_generation) {
                    error = "open manifest activation round is inconsistent";
                    return false;
                }
                const auto kind = jsonString(round, "kind");
                if ((kind != "publish" && kind != "follow" &&
                     kind != "rollback") ||
                    (jsonString(*version, "state") != "PUBLISHED" &&
                     jsonString(*version, "state") != "ACTIVATING")) {
                    error = "open manifest round kind or version state is invalid";
                    return false;
                }
            }
        }
        for (auto dedup_it = projection["dedup"].begin();
             dedup_it != projection["dedup"].end(); ++dedup_it) {
            const auto& entry = dedup_it.value();
            if (!entry.is_object() ||
                !isLowerSha256(jsonString(entry, "payload_sha256")) ||
                jsonUnsigned(entry, "committed_index") == 0U ||
                jsonUnsigned(entry, "committed_index") > cursor_index ||
                jsonString(entry, "result").empty()) {
                error = "manifest request dedup entry is malformed";
                return false;
            }
        }
        uint64_t previous_outcome_index = 0;
        for (const auto& outcome : projection["outcomes"]) {
            const auto index = jsonUnsigned(outcome, "index");
            if (index < previous_outcome_index || index > cursor_index ||
                jsonString(outcome, "request_id").empty() ||
                jsonString(outcome, "operation").empty() ||
                jsonString(outcome, "result").empty()) {
                error = "manifest outcome history is malformed";
                return false;
            }
            previous_outcome_index = index;
        }
        return true;
    } catch (const std::exception& exception) {
        error = std::string("manifest projection validation failed: ") +
            exception.what();
        return false;
    }
}

AdapterManifestStateMachine::Result
AdapterManifestStateMachine::applyCommittedEntry(
    const themisdb::sharding::LogEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (entry.index == 0U || entry.term == 0U) {
        return result(Status::REJECTED, {}, {},
                      "committed manifest entry index and term must be nonzero");
    }
    if (!config_.storage->isOpen()) {
        return result(Status::STORAGE_ERROR, {}, {},
                      "manifest RocksDB is not open");
    }

    std::string command_digest;
    try {
        command_digest = sha256Hex(entry.command);
    } catch (const std::exception& exception) {
        return result(Status::STORAGE_ERROR, {}, {}, exception.what());
    }

    auto transaction = config_.storage->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return result(Status::STORAGE_ERROR, {}, {},
                      "unable to begin durable manifest apply transaction");
    }
    const auto key = stateKey();
    if (!transaction->getForUpdate(key)) {
        transaction->rollback();
        return result(Status::STORAGE_ERROR, {}, {},
                      "unable to lock manifest projection");
    }
    const auto stored = transaction->get(key);
    if (!stored) {
        transaction->rollback();
        return result(Status::STORAGE_ERROR, {}, {},
            "unable to read manifest projection: " + stored.error().message());
    }

    Json projection;
    try {
        if (stored.value()) {
            const auto serialized = entryBytes(*stored.value());
            projection = Json::parse(serialized);
            if (projection.dump() != serialized) {
                throw std::invalid_argument(
                    "persisted manifest projection is not canonical JSON");
            }
        } else {
            projection = genesisProjection();
        }
    } catch (const std::exception& exception) {
        transaction->rollback();
        return result(Status::STORAGE_ERROR, {}, {},
            std::string("persisted manifest projection is malformed: ") +
                exception.what());
    }
    std::string projection_error;
    if (!validateProjection(projection, projection_error)) {
        transaction->rollback();
        return result(Status::REJECTED, {}, {}, std::move(projection_error));
    }

    const auto& prior_cursor_json = projection["cursor"];
    Cursor cursor{
        jsonUnsigned(prior_cursor_json, "index"),
        jsonUnsigned(prior_cursor_json, "term"),
        jsonString(prior_cursor_json, "command_sha256")};
    if (entry.index == cursor.index) {
        transaction->rollback();
        if (entry.term == cursor.term &&
            command_digest == cursor.command_sha256) {
            return result(Status::ALREADY_APPLIED, cursor, "already_applied");
        }
        return result(Status::REJECTED, cursor, {},
                      "conflicting replay at manifest apply cursor");
    }
    if (entry.index < cursor.index ||
        cursor.index == std::numeric_limits<uint64_t>::max() ||
        entry.index != cursor.index + 1U) {
        transaction->rollback();
        return result(Status::REJECTED, cursor, {},
                      "manifest apply requires the next contiguous log index");
    }
    if (entry.term < cursor.term) {
        transaction->rollback();
        return result(Status::REJECTED, cursor, {},
                      "manifest apply term regresses the durable cursor");
    }

    Status apply_status = Status::APPLIED;
    std::string outcome = "applied:unrelated";
    std::string transition_rejection;
    std::optional<AdapterManifestCommand> decoded;
    try {
        decoded = AdapterManifestCommand::decode(entry.command);
    } catch (const std::exception& exception) {
        transaction->rollback();
        return result(Status::REJECTED, cursor, {},
            std::string("malformed prefixed manifest command: ") +
                exception.what());
    }

    if (decoded) {
        const auto& payload = decoded->payload();
        const auto request_id = decoded->requestId();
        const auto payload_digest = sha256Hex(decoded->canonicalJson());
        const auto dedup_it = projection["dedup"].find(request_id);
        if (dedup_it != projection["dedup"].end()) {
            if (jsonString(*dedup_it, "payload_sha256") != payload_digest) {
                apply_status = Status::RECORDED_REJECTION;
                outcome = "rejected:request_id_conflict";
                transition_rejection = "request_id_conflict";
            } else {
                const auto original_result = jsonString(*dedup_it, "result");
                outcome = "duplicate:" + original_result;
                apply_status = original_result.starts_with("rejected:")
                    ? Status::RECORDED_REJECTION
                    : Status::APPLIED;
            }
        } else {
            const auto recordOutcome =
                [&](const std::string& value, bool rejected) {
                    outcome = value;
                    if (rejected) {
                        apply_status = Status::RECORDED_REJECTION;
                        transition_rejection = value.substr(
                            std::string("rejected:").size());
                    }
                    projection["dedup"][request_id] = {
                        {"payload_sha256", payload_digest},
                        {"result", value},
                        {"committed_index", entry.index},
                    };
                };

            std::string rejection;
            const auto reject = [&](std::string reason) {
                if (rejection.empty()) {
                    rejection = std::move(reason);
                }
            };
            const auto op = decoded->operation();
            const auto tenant = payload.at("tenant_id").get<std::string>();
            if (tenant.empty()) {
                reject("tenant_required");
            } else if (payload.at("shard_id").get<std::string>() !=
                       config_.shard_id) {
                reject("wrong_shard");
            }

            const themis::sharding::StaticDomainOwnership* ownership = nullptr;
            if (rejection.empty() && (op == "publish" || op == "follow")) {
                const auto& domain = payload.at("domain");
                const auto& base_model = payload.at("base_model");
                for (const auto& candidate : config_.federation->domains()) {
                    if (candidate.tenant_id == tenant &&
                        candidate.domain ==
                            domain.at("name").get<std::string>() &&
                        candidate.base_model_digest ==
                            base_model.at("gguf_sha256").get<std::string>()) {
                        ownership = &candidate;
                        break;
                    }
                }
                if (!ownership) {
                    reject("unknown_domain");
                } else if (domain.at("owner_epoch").get<uint64_t>() !=
                               kBootstrapOwnerEpoch ||
                           !domain.contains("domain_config_sha256") ||
                           domain.at("domain_config_sha256").get<std::string>() !=
                               computeDomainConfigDigest(*ownership)) {
                    reject("domain_config_mismatch");
                } else {
                    const auto model = std::find_if(
                        config_.federation->baseModels().begin(),
                        config_.federation->baseModels().end(),
                        [&](const auto& candidate) {
                            return candidate.model_id ==
                                   base_model.at("name").get<std::string>() &&
                                   candidate.sha256 ==
                                   base_model.at("gguf_sha256").get<std::string>();
                        });
                    if (model == config_.federation->baseModels().end()) {
                        reject("base_model_not_configured");
                    }
                }
            }

            const auto storage_key = aliasKey(
                tenant, config_.shard_id,
                payload.at("adapter_id").get<std::string>());
            Json* alias = nullptr;
            bool created_alias = false;
            if (rejection.empty() && op != "begin_activation" &&
                op != "receipt" && op != "activate" &&
                op != "abort_activation" && op != "retire" &&
                op != "purge") {
                auto aliases_it = projection["aliases"].find(storage_key);
                if (aliases_it != projection["aliases"].end()) {
                    alias = &aliases_it.value();
                }
            } else if (rejection.empty()) {
                auto aliases_it = projection["aliases"].find(storage_key);
                if (aliases_it != projection["aliases"].end()) {
                    alias = &aliases_it.value();
                } else {
                    reject("alias_not_found");
                }
            }
            if (rejection.empty() && op == "erasure_hold" && alias != nullptr) {
                const auto domain_name =
                    alias->at("domain").at("name").get<std::string>();
                const auto base_digest =
                    alias->at("base_model").at("gguf_sha256")
                        .get<std::string>();
                for (const auto& candidate : config_.federation->domains()) {
                    if (candidate.tenant_id == tenant &&
                        candidate.domain == domain_name &&
                        candidate.base_model_digest == base_digest) {
                        ownership = &candidate;
                        break;
                    }
                }
                if (!ownership ||
                    alias->at("domain").at("owner_epoch").get<uint64_t>() !=
                        kBootstrapOwnerEpoch ||
                    alias->at("domain").at("domain_config_sha256")
                            .get<std::string>() !=
                        computeDomainConfigDigest(*ownership)) {
                    reject("domain_config_mismatch");
                }
            }

            if (rejection.empty() &&
                (op == "publish" || op == "follow" ||
                 op == "erasure_hold")) {
                const std::string expected_role =
                    op == "follow" ? "consumer" : "owner";
                if (ownership == nullptr) {
                    reject("unknown_domain");
                } else if ((expected_role == "owner" &&
                            ownership->owner_shard != config_.shard_id) ||
                           (expected_role == "consumer" &&
                            std::find(ownership->consumer_shards.begin(),
                                      ownership->consumer_shards.end(),
                                      config_.shard_id) ==
                                ownership->consumer_shards.end())) {
                    reject(expected_role == "owner"
                               ? "not_domain_owner"
                               : "not_configured_consumer");
                }

                if (rejection.empty() && op == "publish") {
                    const auto configured_group = std::find_if(
                        config_.federation->shards().begin(),
                        config_.federation->shards().end(),
                        [&](const auto& item) {
                            return item.shard_id == config_.shard_id;
                        });
                    if (configured_group == config_.federation->shards().end() ||
                        payload.at("voters") != configured_group->voters ||
                        payload.at("group_config_sha256").get<std::string>() !=
                            computeGroupConfigDigest(
                                config_.shard_id, configured_group->voters)) {
                        reject("group_config_mismatch");
                    }
                }

                if (rejection.empty() && op == "follow") {
                    const auto& owner_shard =
                        payload.at("owner_shard").get_ref<const std::string&>();
                    const auto& configured_group = config_.federation->shards();
                    const auto group = std::find_if(
                        configured_group.begin(), configured_group.end(),
                        [&](const auto& item) {
                            return item.shard_id == config_.shard_id;
                        });
                    if (owner_shard != ownership->owner_shard ||
                        payload.at("owner_epoch").get<uint64_t>() !=
                            kBootstrapOwnerEpoch ||
                        group == configured_group.end()) {
                        reject("follow_owner_or_group_mismatch");
                    }
                }

                if (rejection.empty() && alias != nullptr &&
                    alias->at("role").get<std::string>() != expected_role) {
                    reject("alias_role_conflict");
                }
                if (rejection.empty() && alias == nullptr &&
                    (op == "publish" || op == "follow")) {
                    Json new_alias{
                        {"tenant_id", tenant},
                        {"shard_id", config_.shard_id},
                        {"adapter_id", payload.at("adapter_id")},
                        {"role", expected_role},
                        {"domain", payload.at("domain")},
                        {"base_model", payload.at("base_model")},
                        {"publication_high_water", 0},
                        {"alias_generation", 0},
                        {"active_version", 0},
                        {"active_digest", ""},
                        {"open_round", nullptr},
                        {"last_followed", {
                            {"owner_version", 0},
                            {"owner_committed_index", 0},
                        }},
                        {"erasure_holds", Json::object()},
                        {"versions", Json::object()},
                    };
                    projection["aliases"][storage_key] = std::move(new_alias);
                    alias = &projection["aliases"][storage_key];
                    created_alias = true;
                }

                if (rejection.empty() && alias != nullptr) {
                    if (op == "publish") {
                        const auto high_water =
                            alias->at("publication_high_water").get<uint64_t>();
                        if (payload.at("expected_prev_version").get<uint64_t>() !=
                            high_water) {
                            reject("publication_high_water_conflict");
                        } else if (!alias->at("open_round").is_null()) {
                            reject("activation_round_open");
                        } else if (high_water ==
                                   std::numeric_limits<uint64_t>::max()) {
                            reject("version_exhausted");
                        } else {
                            const auto version = high_water + 1U;
                            const auto round_id = deterministicRoundId(entry.index);
                            const auto group_digest =
                                payload.at("group_config_sha256").get<std::string>();
                            (*alias)["publication_high_water"] = version;
                            (*alias)["open_round"] = {
                                {"version", version},
                                {"round_id", round_id},
                                {"opened_index", entry.index},
                                {"expected_alias_generation",
                                 alias->at("alias_generation")},
                                {"kind", "publish"},
                            };
                            (*alias)["versions"][versionKey(version)] = {
                                {"state", "PUBLISHED"},
                                {"manifest", payload},
                                {"role", "owner"},
                                {"round_id", round_id},
                                {"round_sequence", 1},
                                {"serving_sha256", servingDigest(payload)},
                                {"voters", payload.at("voters")},
                                {"group_config_sha256", group_digest},
                                {"receipts", Json::object()},
                                {"last_outcome", "accepted:publish"},
                            };
                            recordOutcome("accepted:publish", false);
                        }
                    } else if (op == "follow") {
                        auto& followed = (*alias)["last_followed"];
                        const auto owner_version =
                            payload.at("owner_version").get<uint64_t>();
                        const auto owner_index =
                            payload.at("owner_committed_index").get<uint64_t>();
                        if (owner_version <=
                                followed.at("owner_version").get<uint64_t>() ||
                            owner_index <=
                                followed.at("owner_committed_index").get<uint64_t>()) {
                            reject("follow_cursor_stale");
                        } else if (payload.at("expected_alias_generation")
                                       .get<uint64_t>() !=
                                   alias->at("alias_generation").get<uint64_t>()) {
                            reject("alias_generation_conflict");
                        } else if (!alias->at("open_round").is_null()) {
                            reject("activation_round_open");
                        } else if (alias->at("versions").contains(
                                       versionKey(owner_version))) {
                            reject("version_already_present");
                        } else {
                            const auto local_group = std::find_if(
                                config_.federation->shards().begin(),
                                config_.federation->shards().end(),
                                [&](const auto& item) {
                                    return item.shard_id == config_.shard_id;
                                });
                            const auto group_digest = computeGroupConfigDigest(
                                config_.shard_id, local_group->voters);
                            const auto round_id = deterministicRoundId(entry.index);
                            (*alias)["publication_high_water"] = std::max(
                                alias->at("publication_high_water").get<uint64_t>(),
                                owner_version);
                            followed["owner_version"] = owner_version;
                            followed["owner_committed_index"] = owner_index;
                            (*alias)["open_round"] = {
                                {"version", owner_version},
                                {"round_id", round_id},
                                {"opened_index", entry.index},
                                {"expected_alias_generation",
                                 alias->at("alias_generation")},
                                {"kind", "follow"},
                            };
                            (*alias)["versions"][versionKey(owner_version)] = {
                                {"state", "PUBLISHED"},
                                {"manifest", payload},
                                {"role", "consumer"},
                                {"round_id", round_id},
                                {"round_sequence", 1},
                                {"serving_sha256", servingDigest(payload)},
                                {"voters", local_group->voters},
                                {"group_config_sha256", group_digest},
                                {"receipts", Json::object()},
                                {"last_outcome", "accepted:follow"},
                            };
                            recordOutcome("accepted:follow", false);
                        }
                    } else {
                        const auto versions = payload.at("versions");
                        for (const auto& version_value : versions) {
                            const auto version = version_value.get<uint64_t>();
                            if (!findVersion(*alias, version) ||
                                findVersion(*alias, version)->at("state") ==
                                    "PURGED") {
                                reject("erasure_version_not_present");
                                break;
                            }
                        }
                        if (rejection.empty()) {
                            for (const auto& version_value : versions) {
                                const auto version =
                                    version_value.get<uint64_t>();
                                (*alias)["erasure_holds"][versionKey(version)] = {
                                    {"ticket_sha256",
                                     payload.at("erasure_ticket_sha256")},
                                    {"deadline_unix_s",
                                     payload.at("deadline_unix_s")},
                                };
                            }
                            recordOutcome("accepted:erasure_hold", false);
                        }
                    }
                }
            } else if (rejection.empty()) {
                const auto operation = decoded->operation();
                auto& alias_state = *alias;
                if (operation == "begin_activation") {
                    const auto version = payload.at("version").get<uint64_t>();
                    auto* record = findVersion(alias_state, version);
                    if (!record) {
                        reject("version_not_found");
                    } else if (record->at("state") != "SUPERSEDED") {
                        reject("invalid_activation_transition");
                    } else if (alias_state.at("erasure_holds").contains(
                                   versionKey(version))) {
                        reject("erasure_blocked");
                    } else if (!alias_state.at("open_round").is_null()) {
                        reject("activation_round_open");
                    } else if (payload.at("expected_alias_generation")
                                   .get<uint64_t>() !=
                               alias_state.at("alias_generation").get<uint64_t>()) {
                        reject("alias_generation_conflict");
                    } else if (record->at("round_sequence").get<uint64_t>() ==
                               std::numeric_limits<uint64_t>::max()) {
                        reject("activation_round_exhausted");
                    } else {
                        const auto next_round =
                            record->at("round_sequence").get<uint64_t>() + 1U;
                        const auto round_id = deterministicRoundId(entry.index);
                        (*record)["state"] = "ACTIVATING";
                        (*record)["round_sequence"] = next_round;
                        (*record)["round_id"] = round_id;
                        (*record)["receipts"] = Json::object();
                        (*record)["last_outcome"] = "accepted:begin_activation";
                        alias_state["open_round"] = {
                            {"version", version},
                            {"round_id", round_id},
                            {"opened_index", entry.index},
                            {"expected_alias_generation",
                             alias_state.at("alias_generation")},
                            {"kind", "rollback"},
                        };
                        recordOutcome("accepted:begin_activation", false);
                    }
                } else if (operation == "receipt") {
                    const auto version = payload.at("version").get<uint64_t>();
                    auto* record = findVersion(alias_state, version);
                    if (!record) {
                        reject("version_not_found");
                    } else if (alias_state.at("open_round").is_null() ||
                               alias_state.at("open_round").at("version") != version ||
                               alias_state.at("open_round").at("round_id") !=
                                   payload.at("round_id")) {
                        reject("round_closed");
                    } else if (payload.at("serving_sha256") !=
                               record->at("serving_sha256")) {
                        reject("receipt_digest_mismatch");
                    } else {
                        const auto node_id =
                            payload.at("node_id").get<std::string>();
                        const auto voter = std::find(
                            record->at("voters").begin(),
                            record->at("voters").end(), Json(node_id));
                        if (voter == record->at("voters").end()) {
                            reject("receipt_voter_not_configured");
                        } else {
                            auto receipts_it =
                                (*record)["receipts"].find(node_id);
                            const auto incarnation = payload.at(
                                "node_incarnation").get<std::string>();
                            const auto sequence =
                                payload.at("seq").get<uint64_t>();
                            bool newer = true;
                            if (receipts_it != (*record)["receipts"].end()) {
                                const auto prior_incarnation =
                                    receipts_it->at("node_incarnation")
                                        .get<std::string>();
                                if (prior_incarnation == incarnation) {
                                    newer = sequence >
                                        receipts_it->at("seq").get<uint64_t>();
                                }
                            }
                            if (!newer) {
                                reject("receipt_sequence_stale");
                            } else {
                                (*record)["receipts"][node_id] = {
                                    {"round_id", payload.at("round_id")},
                                    {"node_incarnation",
                                     payload.at("node_incarnation")},
                                    {"seq", sequence},
                                    {"node_state", payload.at("node_state")},
                                    {"serving_sha256",
                                     payload.at("serving_sha256")},
                                    {"error_code",
                                     payload.value("error_code", "")},
                                };
                                (*record)["last_outcome"] = "accepted:receipt";
                                recordOutcome("accepted:receipt", false);
                            }
                        }
                    }
                } else if (operation == "activate") {
                    const auto version = payload.at("version").get<uint64_t>();
                    auto* record = findVersion(alias_state, version);
                    if (!record) {
                        reject("version_not_found");
                    } else if (alias_state.at("open_round").is_null() ||
                               alias_state.at("open_round").at("version") != version ||
                               alias_state.at("open_round").at("round_id") !=
                                   payload.at("round_id")) {
                        reject("round_closed");
                    } else if (alias_state.at("alias_generation").get<uint64_t>() !=
                               payload.at("expected_alias_generation")
                                   .get<uint64_t>()) {
                        reject("alias_generation_conflict");
                    } else if (alias_state.at("erasure_holds").contains(
                                   versionKey(version))) {
                        reject("erasure_blocked");
                    } else {
                        bool all_loaded = true;
                        for (const auto& voter : record->at("voters")) {
                            const auto receipt_it = record->at("receipts").find(
                                voter.get<std::string>());
                            if (receipt_it == record->at("receipts").end() ||
                                receipt_it->at("round_id") !=
                                    payload.at("round_id") ||
                                receipt_it->at("node_state") != "loaded" ||
                                receipt_it->at("serving_sha256") !=
                                    record->at("serving_sha256")) {
                                all_loaded = false;
                                break;
                            }
                        }
                        if (!all_loaded) {
                            reject("activation_receipts_incomplete");
                        } else if (record->at("state") != "PUBLISHED" &&
                                   record->at("state") != "ACTIVATING") {
                            reject("invalid_activation_transition");
                        } else if (alias_state.at("alias_generation")
                                       .get<uint64_t>() ==
                                   std::numeric_limits<uint64_t>::max()) {
                            reject("alias_generation_exhausted");
                        } else {
                            const auto prior_active =
                                alias_state.at("active_version").get<uint64_t>();
                            if (prior_active != 0U && prior_active != version) {
                                auto* prior = findVersion(alias_state, prior_active);
                                if (prior == nullptr ||
                                    prior->at("state") != "ACTIVE") {
                                    reject("active_version_invariant");
                                } else {
                                    (*prior)["state"] = "SUPERSEDED";
                                    (*prior)["last_outcome"] =
                                        "superseded:activate";
                                }
                            }
                            if (rejection.empty()) {
                                (*record)["state"] = "ACTIVE";
                                (*record)["last_outcome"] = "accepted:activate";
                                alias_state["active_version"] = version;
                                alias_state["active_digest"] =
                                    record->at("serving_sha256");
                                alias_state["alias_generation"] =
                                    alias_state.at("alias_generation")
                                        .get<uint64_t>() + 1U;
                                alias_state["open_round"] = nullptr;
                                recordOutcome("accepted:activate", false);
                            }
                        }
                    }
                } else if (operation == "abort_activation") {
                    const auto version = payload.at("version").get<uint64_t>();
                    auto* record = findVersion(alias_state, version);
                    if (!record) {
                        reject("version_not_found");
                    } else if (alias_state.at("open_round").is_null() ||
                               alias_state.at("open_round").at("version") != version ||
                               alias_state.at("open_round").at("round_id") !=
                                   payload.at("round_id")) {
                        reject("round_closed");
                    } else {
                        const auto reason =
                            payload.at("reason").get<std::string>();
                        if (reason == "fatal_receipt") {
                            bool has_fatal_receipt = false;
                            for (const auto& receipt_entry :
                                 record->at("receipts").items()) {
                                if (receipt_entry.value().at("round_id") ==
                                        payload.at("round_id") &&
                                    receipt_entry.value().at("node_state") ==
                                        "failed") {
                                    has_fatal_receipt = true;
                                    break;
                                }
                            }
                            if (!has_fatal_receipt) {
                                reject("fatal_receipt_required");
                            }
                        }
                        if (rejection.empty()) {
                            const auto kind =
                                alias_state.at("open_round").at("kind")
                                    .get<std::string>();
                            const std::string terminal_state =
                                kind == "rollback" ? "SUPERSEDED" : "ABORTED";
                            (*record)["state"] = terminal_state;
                            (*record)["last_outcome"] =
                                "accepted:abort_activation";
                            alias_state["open_round"] = nullptr;
                            recordOutcome("accepted:abort_activation", false);
                        }
                    }
                } else if (operation == "retire") {
                    if (!alias_state.at("open_round").is_null()) {
                        reject("activation_round_open");
                    } else {
                        const bool all = payload.value("all", false);
                        std::vector<uint64_t> targets;
                        if (all) {
                            for (const auto& item :
                                 alias_state.at("versions").items()) {
                                targets.push_back(std::stoull(item.key()));
                            }
                        } else {
                            targets.push_back(
                                payload.at("version").get<uint64_t>());
                        }
                        const auto active =
                            alias_state.at("active_version").get<uint64_t>();
                        if (active != 0U &&
                            std::find(targets.begin(), targets.end(), active) !=
                                targets.end()) {
                            if (!payload.contains("expected_alias_generation") ||
                                payload.at("expected_alias_generation")
                                        .get<uint64_t>() !=
                                    alias_state.at("alias_generation")
                                        .get<uint64_t>()) {
                                reject("alias_generation_conflict");
                            } else if (alias_state.at("alias_generation")
                                           .get<uint64_t>() ==
                                       std::numeric_limits<uint64_t>::max()) {
                                reject("alias_generation_exhausted");
                            }
                        } else if (payload.contains(
                                       "expected_alias_generation") &&
                                   payload.at("expected_alias_generation")
                                           .get<uint64_t>() !=
                                       alias_state.at("alias_generation")
                                           .get<uint64_t>()) {
                            reject("alias_generation_conflict");
                        }
                        for (const auto version : targets) {
                            const auto* record = findVersion(alias_state, version);
                            if (!record) {
                                reject("version_not_found");
                                break;
                            }
                            const auto state =
                                record->at("state").get<std::string>();
                            if (state != "ACTIVE" && state != "SUPERSEDED" &&
                                state != "ABORTED" && state != "RETIRED") {
                                reject("invalid_retire_transition");
                                break;
                            }
                        }
                        if (rejection.empty()) {
                            for (const auto version : targets) {
                                auto* record = findVersion(alias_state, version);
                                if (record->at("state") != "RETIRED") {
                                    (*record)["state"] = "RETIRED";
                                    (*record)["last_outcome"] = "accepted:retire";
                                }
                            }
                            if (active != 0U &&
                                std::find(targets.begin(), targets.end(), active) !=
                                    targets.end()) {
                                alias_state["active_version"] = 0;
                                alias_state["active_digest"] = "";
                                alias_state["alias_generation"] =
                                    alias_state.at("alias_generation")
                                        .get<uint64_t>() + 1U;
                            }
                            recordOutcome("accepted:retire", false);
                        }
                    }
                } else if (operation == "purge") {
                    const auto version =
                        payload.at("version").get<uint64_t>();
                    auto* record = findVersion(alias_state, version);
                    if (!record) {
                        reject("version_not_found");
                    } else if (record->at("state") != "RETIRED") {
                        reject("invalid_purge_transition");
                    } else {
                        (*record)["state"] = "PURGED";
                        (*record)["last_outcome"] = "accepted:purge";
                        alias_state["erasure_holds"].erase(versionKey(version));
                        recordOutcome("accepted:purge", false);
                    }
                }
            }

            if (!rejection.empty()) {
                if (created_alias) {
                    projection["aliases"].erase(storage_key);
                    alias = nullptr;
                }
                recordOutcome("rejected:" + rejection, true);
                if (alias != nullptr && alias->contains("versions")) {
                    if (payload.contains("version")) {
                        Json* version = findVersion(
                            *alias, payload.at("version").get<uint64_t>());
                        if (version != nullptr) {
                            (*version)["last_outcome"] = outcome;
                        }
                    }
                }
            }
        }

        if (apply_status == Status::RECORDED_REJECTION) {
            projection["outcomes"].push_back({
                {"index", entry.index},
                {"request_id", request_id},
                {"operation", decoded->operation()},
                {"result", outcome},
            });
        } else if (outcome.starts_with("duplicate:")) {
            projection["outcomes"].push_back({
                {"index", entry.index},
                {"request_id", request_id},
                {"operation", decoded->operation()},
                {"result", outcome},
            });
        } else {
            projection["outcomes"].push_back({
                {"index", entry.index},
                {"request_id", request_id},
                {"operation", decoded->operation()},
                {"result", outcome},
            });
        }
        while (projection["dedup"].size() > kMaxDedupEntries) {
            auto oldest = projection["dedup"].begin();
            for (auto it = projection["dedup"].begin();
                 it != projection["dedup"].end(); ++it) {
                const auto current_index =
                    jsonUnsigned(it.value(), "committed_index");
                const auto oldest_index =
                    jsonUnsigned(oldest.value(), "committed_index");
                if (current_index < oldest_index ||
                    (current_index == oldest_index && it.key() < oldest.key())) {
                    oldest = it;
                }
            }
            projection["dedup"].erase(oldest);
        }
    }

    while (projection["outcomes"].size() > kMaxOutcomeEntries) {
        projection["outcomes"].erase(projection["outcomes"].begin());
    }

    Cursor next_cursor{entry.index, entry.term, command_digest};
    projection["cursor"] = {
        {"index", entry.index},
        {"term", entry.term},
        {"command_sha256", command_digest},
    };
    if (!validateProjection(projection, projection_error)) {
        transaction->rollback();
        return result(Status::STORAGE_ERROR, cursor, {},
                      "apply produced invalid projection: " + projection_error);
    }

    try {
        const auto serialized = projection.dump();
        if (!transaction->put(key, bytesOf(serialized))) {
            transaction->rollback();
            return result(Status::STORAGE_ERROR, cursor, {},
                          "unable to stage manifest projection");
        }
    } catch (const std::exception& exception) {
        transaction->rollback();
        return result(Status::STORAGE_ERROR, cursor, {}, exception.what());
    }
    if (transaction->commitWithOutcome() !=
        RocksDBWrapper::CommitOutcome::Committed) {
        return result(Status::STORAGE_ERROR, cursor, {},
                      "durable manifest apply transaction commit failed");
    }
    if (apply_status == Status::APPLIED && decoded &&
        outcome.starts_with("rejected:")) {
        apply_status = Status::RECORDED_REJECTION;
    }
    return result(apply_status, std::move(next_cursor),
                  std::move(outcome), std::move(transition_rejection));
}

AdapterManifestStateMachine::Result
AdapterManifestStateMachine::applyCommittedEntries(
    const themisdb::sharding::RaftLog& raft_log) {
    const auto commit_index = raft_log.getCommitIndexChecked();
    if (!commit_index) {
        return result(Status::REJECTED, {}, {},
                      "unable to read Raft commit index");
    }
    auto projection = readProjection();
    if (projection.status == Status::STORAGE_ERROR ||
        projection.status == Status::REJECTED) {
        return result(projection.status, projection.cursor, {},
                      std::move(projection.error));
    }
    auto cursor = projection.cursor;
    const auto snapshot_index = raft_log.getSnapshotIndex();
    const auto snapshot_term = raft_log.getSnapshotTerm();
    if (cursor.index < snapshot_index) {
        return result(Status::REJECTED, cursor, {},
                      "manifest cursor is behind the installed Raft snapshot");
    }
    if (cursor.index == snapshot_index && snapshot_index != 0U &&
        cursor.term != snapshot_term) {
        return result(Status::REJECTED, cursor, {},
                      "manifest cursor term differs from the Raft snapshot anchor");
    }
    if (cursor.index > *commit_index) {
        return result(Status::REJECTED, cursor, {},
                      "manifest cursor is ahead of the committed Raft prefix");
    }
    if (cursor.index > snapshot_index) {
        const auto cursor_entry = raft_log.getEntry(cursor.index);
        if (!cursor_entry || cursor_entry->index != cursor.index ||
            cursor_entry->term != cursor.term) {
            return result(
                Status::REJECTED, cursor, {},
                "manifest cursor does not match its retained Raft entry");
        }
        try {
            if (sha256Hex(cursor_entry->command) != cursor.command_sha256) {
                return result(
                    Status::REJECTED, cursor, {},
                    "manifest cursor command digest differs from its retained Raft entry");
            }
        } catch (const std::exception& exception) {
            return result(Status::STORAGE_ERROR, cursor, {}, exception.what());
        }
    }

    if (cursor.index == *commit_index) {
        return result(Status::APPLIED, cursor, "already_caught_up");
    }
    if (cursor.index == std::numeric_limits<uint64_t>::max()) {
        return result(Status::REJECTED, cursor, {},
                      "manifest cursor exceeds the committed Raft prefix");
    }
    Result last = result(Status::APPLIED, cursor, "already_caught_up");
    for (uint64_t index = cursor.index + 1U; index <= *commit_index; ++index) {
        const auto entry = raft_log.getEntry(index);
        if (!entry || entry->index != index) {
            return result(Status::REJECTED, cursor, {},
                          "committed Raft entry is missing during manifest replay");
        }
        last = applyCommittedEntry(*entry);
        if (!last.successful()) {
            return last;
        }
        cursor = last.cursor;
        if (index == std::numeric_limits<uint64_t>::max()) {
            break;
        }
    }
    return last;
}

AdapterManifestStateMachine::ProjectionResult
AdapterManifestStateMachine::readProjection() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!config_.storage->isOpen()) {
        return {Status::STORAGE_ERROR, {}, {},
                "manifest RocksDB is not open"};
    }
    auto transaction = config_.storage->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        return {Status::STORAGE_ERROR, {}, {},
                "unable to begin manifest projection read"};
    }
    const auto stored = transaction->get(stateKey());
    transaction->rollback();
    if (!stored) {
        return {Status::STORAGE_ERROR, {}, {},
                "unable to read manifest projection: " +
                    stored.error().message()};
    }
    Json projection;
    try {
        if (stored.value()) {
            const auto serialized = entryBytes(*stored.value());
            projection = Json::parse(serialized);
            if (projection.dump() != serialized) {
                throw std::invalid_argument(
                    "persisted manifest projection is not canonical JSON");
            }
        } else {
            projection = genesisProjection();
        }
    } catch (const std::exception& exception) {
        return {Status::STORAGE_ERROR, {}, {},
                std::string("persisted manifest projection is malformed: ") +
                    exception.what()};
    }
    std::string error;
    if (!validateProjection(projection, error)) {
        return {Status::REJECTED, {}, {}, std::move(error)};
    }
    const auto& cursor = projection.at("cursor");
    return {
        Status::READY,
        {jsonUnsigned(cursor, "index"), jsonUnsigned(cursor, "term"),
         jsonString(cursor, "command_sha256")},
        std::move(projection),
        {},
    };
}

std::vector<uint8_t> AdapterManifestStateMachine::captureSnapshot(
    uint64_t snapshot_index, uint64_t snapshot_term) const {
    if (snapshot_index == 0U || snapshot_term == 0U) {
        throw std::invalid_argument(
            "manifest snapshot boundary must have a positive index and term");
    }
    const auto current = readProjection();
    if (current.status != Status::READY ||
        current.cursor.index != snapshot_index ||
        current.cursor.term != snapshot_term) {
        throw std::runtime_error(
            "manifest consumer cursor is not exactly at the requested snapshot boundary");
    }
    Json payload{
        {"schema", kSnapshotSchema},
        {"shard_id", config_.shard_id},
        {"bootstrap_config_sha256", config_.federation->digest()},
        {"snapshot_index", snapshot_index},
        {"snapshot_term", snapshot_term},
        {"projection", current.projection},
    };
    const auto canonical = payload.dump();
    payload["sha256"] = sha256Hex(canonical);
    const auto serialized = payload.dump();
    return bytesOf(serialized);
}

void AdapterManifestStateMachine::restoreSnapshot(
    const themisdb::sharding::RaftSnapshot& snapshot,
    const std::vector<uint8_t>& extension_data) {
    Json extension;
    const auto serialized_extension = entryBytes(extension_data);
    try {
        extension = Json::parse(serialized_extension);
        if (extension.dump() != serialized_extension) {
            throw std::invalid_argument(
                "manifest snapshot extension is not canonical JSON");
        }
    } catch (const std::exception& exception) {
        throw std::invalid_argument(
            std::string("manifest snapshot extension is malformed: ") +
            exception.what());
    }
    if (!extension.is_object() ||
        jsonString(extension, "schema") != kSnapshotSchema ||
        jsonString(extension, "shard_id") != config_.shard_id ||
        jsonString(extension, "bootstrap_config_sha256") !=
            config_.federation->digest() ||
        jsonUnsigned(extension, "snapshot_index") != snapshot.snapshot_index ||
        jsonUnsigned(extension, "snapshot_term") != snapshot.snapshot_term ||
        snapshot.snapshot_index == 0U || snapshot.snapshot_term == 0U) {
        throw std::invalid_argument(
            "manifest snapshot schema, shard, config identity or boundary mismatch");
    }
    const auto checksum = jsonString(extension, "sha256");
    if (!isLowerSha256(checksum)) {
        throw std::invalid_argument(
            "manifest snapshot checksum is malformed");
    }
    auto checksum_payload = extension;
    checksum_payload.erase("sha256");
    if (sha256Hex(checksum_payload.dump()) != checksum) {
        throw std::invalid_argument(
            "manifest snapshot checksum validation failed");
    }
    const auto projection = extension.at("projection");
    std::string validation_error;
    if (!validateProjection(projection, validation_error)) {
        throw std::invalid_argument(
            "manifest snapshot projection is invalid: " + validation_error);
    }
    const auto& cursor = projection.at("cursor");
    if (jsonUnsigned(cursor, "index") != snapshot.snapshot_index ||
        jsonUnsigned(cursor, "term") != snapshot.snapshot_term) {
        throw std::invalid_argument(
            "manifest snapshot projection cursor does not match its boundary");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!config_.storage->isOpen()) {
        throw std::runtime_error("manifest RocksDB is not open during restore");
    }
    auto transaction = config_.storage->beginDurableTransaction(
        themis::RocksDBWrapper::TransactionIsolationLevel::Snapshot);
    if (!transaction || !transaction->isActive()) {
        throw std::runtime_error(
            "unable to begin durable manifest snapshot restore");
    }
    const auto key = stateKey();
    if (!transaction->getForUpdate(key)) {
        transaction->rollback();
        throw std::runtime_error(
            "unable to lock manifest projection for snapshot restore");
    }
    const auto serialized = projection.dump();
    if (!transaction->put(key, bytesOf(serialized))) {
        transaction->rollback();
        throw std::runtime_error(
            "unable to stage manifest projection snapshot");
    }
    if (transaction->commitWithOutcome() !=
        RocksDBWrapper::CommitOutcome::Committed) {
        throw std::runtime_error(
            "durable manifest snapshot restore commit failed");
    }
}

themisdb::sharding::RaftConsensus::CommittedEntriesConsumer
AdapterManifestStateMachine::makeCommittedEntriesConsumer(
    std::shared_ptr<AdapterManifestStateMachine> state_machine) {
    if (!state_machine) {
        throw std::invalid_argument(
            "manifest consumer factory requires a state machine");
    }
    const auto shared_state = std::move(state_machine);
    return {
        std::string(kConsumerName),
        {std::string(AdapterManifestCommand::kPrefix)},
        [shared_state](const themisdb::sharding::RaftLog& log,
                       std::string& error) {
            const auto applied = shared_state->applyCommittedEntries(log);
            if (applied.successful()) {
                return true;
            }
            error = applied.error.empty() ? applied.outcome : applied.error;
            return false;
        },
        std::string(kSnapshotExtensionName),
        [shared_state](uint64_t index, uint64_t term) {
            return shared_state->captureSnapshot(index, term);
        },
        [shared_state](
            const themisdb::sharding::RaftSnapshot& snapshot,
            const std::vector<uint8_t>& data) {
            shared_state->restoreSnapshot(snapshot, data);
        },
    };
}

}  // namespace themis::llm::lora
