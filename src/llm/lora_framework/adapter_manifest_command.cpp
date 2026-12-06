/**
 * @file adapter_manifest_command.cpp
 * @brief Strict validation and canonical serialization for manifest commands.
 */

#include "llm/lora_framework/adapter_manifest_command.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace themis::llm::lora {
namespace {

using Json = AdapterManifestCommand::Json;

constexpr std::uint64_t kChunkBytes = 1024U * 1024U;
constexpr std::uint64_t kMaxDeadlineMs = 300000U;

[[nodiscard]] bool isIdentifier(std::string_view value) noexcept {
    if (value.empty() || value.size() > 128U) {
        return false;
    }
    const auto isAlphanumeric = [](const unsigned char ch) noexcept {
        return (ch >= 'A' && ch <= 'Z') ||
               (ch >= 'a' && ch <= 'z') ||
               (ch >= '0' && ch <= '9');
    };
    if (!isAlphanumeric(static_cast<unsigned char>(value.front()))) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [&](const char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        return isAlphanumeric(byte) || byte == '_' || byte == '-' ||
               byte == '.' || byte == ':';
    });
}

[[nodiscard]] bool isLowerHex(std::string_view value) noexcept {
    return std::all_of(value.begin(), value.end(), [](const char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

void requireDigest(const Json& object, const char* field) {
    if (!object.contains(field) || !object[field].is_string()) {
        throw std::invalid_argument(std::string(field) + " must be a SHA-256 string");
    }
    const auto& value = object[field].get_ref<const std::string&>();
    if (value.size() != 64U || !isLowerHex(value)) {
        throw std::invalid_argument(std::string(field) + " must be lowercase SHA-256 hex");
    }
}

[[nodiscard]] bool isUuidV4(std::string_view value) noexcept {
    if (value.size() != 36U) {
        return false;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 8U || i == 13U || i == 18U || i == 23U) {
            if (value[i] != '-') {
                return false;
            }
            continue;
        }
        const char ch = value[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return value[14] == '4' &&
           (value[19] == '8' || value[19] == '9' ||
            value[19] == 'a' || value[19] == 'b');
}

void requireString(
    const Json& object,
    const char* field,
    bool allow_empty = false) {
    if (!object.contains(field) || !object[field].is_string()) {
        throw std::invalid_argument(std::string(field) + " must be a string");
    }
    const auto& value = object[field].get_ref<const std::string&>();
    if ((!allow_empty && value.empty()) ||
        value.size() > AdapterManifestCommand::kMaxCommandBytes) {
        throw std::invalid_argument(std::string(field) + " is empty or too long");
    }
}

void requireIdentifierField(const Json& object, const char* field) {
    requireString(object, field);
    if (!isIdentifier(object[field].get_ref<const std::string&>())) {
        throw std::invalid_argument(std::string(field) + " is not a valid identifier");
    }
}

[[nodiscard]] std::uint64_t requireUnsigned(
    const Json& object,
    const char* field,
    bool allow_zero = false) {
    if (!object.contains(field) || !object[field].is_number_integer()) {
        throw std::invalid_argument(std::string(field) + " must be an unsigned integer");
    }
    const auto& value = object[field];
    std::uint64_t result = 0;
    if (value.is_number_unsigned()) {
        result = value.get<std::uint64_t>();
    } else {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value < 0) {
            throw std::invalid_argument(std::string(field) + " must not be negative");
        }
        result = static_cast<std::uint64_t>(signed_value);
    }
    if (!allow_zero && result == 0U) {
        throw std::invalid_argument(std::string(field) + " must be positive");
    }
    return result;
}

void requireFiniteNumber(const Json& object, const char* field) {
    if (!object.contains(field) || !object[field].is_number()) {
        throw std::invalid_argument(std::string(field) + " must be numeric");
    }
    const auto value = object[field].get<double>();
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(field) + " must be finite and non-negative");
    }
}

void requireObject(const Json& object, const char* field) {
    if (!object.contains(field) || !object[field].is_object()) {
        throw std::invalid_argument(std::string(field) + " must be an object");
    }
}

void requireExactFields(
    const Json& object,
    const std::vector<std::string_view>& required,
    const std::vector<std::string_view>& optional = {}) {
    if (!object.is_object()) {
        throw std::invalid_argument("command fields must be a JSON object");
    }
    std::set<std::string_view> allowed(required.begin(), required.end());
    allowed.insert(optional.begin(), optional.end());
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (!allowed.contains(std::string_view(it.key()))) {
            throw std::invalid_argument("unknown command field '" + it.key() + "'");
        }
    }
    for (const auto field : required) {
        if (!object.contains(std::string(field))) {
            throw std::invalid_argument("missing command field '" + std::string(field) + "'");
        }
    }
}

void requireArray(const Json& object, const char* field) {
    if (!object.contains(field) || !object[field].is_array()) {
        throw std::invalid_argument(std::string(field) + " must be an array");
    }
}

void requireSortedUniqueIdentifiers(const Json& array, const char* field) {
    if (!array.is_array() || array.empty()) {
        throw std::invalid_argument(std::string(field) + " must be a non-empty array");
    }
    std::string previous;
    bool first = true;
    for (const auto& entry : array) {
        if (!entry.is_string()) {
            throw std::invalid_argument(std::string(field) + " entries must be strings");
        }
        const auto& value = entry.get_ref<const std::string&>();
        if (!isIdentifier(value) || (!first && previous >= value)) {
            throw std::invalid_argument(
                std::string(field) + " must contain sorted unique identifiers");
        }
        previous = value;
        first = false;
    }
}

void requireSortedUniqueVersions(const Json& array, const char* field) {
    if (!array.is_array() || array.empty()) {
        throw std::invalid_argument(std::string(field) + " must be a non-empty array");
    }
    std::uint64_t previous = 0;
    for (const auto& entry : array) {
        if (!entry.is_number_integer()) {
            throw std::invalid_argument(std::string(field) + " entries must be unsigned integers");
        }
        std::uint64_t value = 0;
        if (entry.is_number_unsigned()) {
            value = entry.get<std::uint64_t>();
        } else {
            const auto signed_value = entry.get<std::int64_t>();
            if (signed_value <= 0) {
                throw std::invalid_argument(std::string(field) + " entries must be positive");
            }
            value = static_cast<std::uint64_t>(signed_value);
        }
        if (value == 0U || value <= previous) {
            throw std::invalid_argument(std::string(field) + " must be sorted and unique");
        }
        previous = value;
    }
}

void validateDomain(const Json& domain) {
    requireExactFields(domain,
        {"name", "owner_epoch", "domain_config_sha256"});
    requireIdentifierField(domain, "name");
    (void)requireUnsigned(domain, "owner_epoch");
    requireDigest(domain, "domain_config_sha256");
}

void validateBaseModel(const Json& base_model) {
    requireExactFields(base_model, {"name", "gguf_sha256", "architecture"});
    requireIdentifierField(base_model, "name");
    requireDigest(base_model, "gguf_sha256");
    requireIdentifierField(base_model, "architecture");
}

void validateMetrics(const Json& metrics) {
    requireExactFields(metrics, {"eval_loss", "baseline_eval_loss"});
    requireFiniteNumber(metrics, "eval_loss");
    requireFiniteNumber(metrics, "baseline_eval_loss");
}

void validateTrainingSnapshot(const Json& snapshot) {
    requireExactFields(snapshot,
        {"merkle_root", "hlc_ts", "record_count", "classification"});
    requireDigest(snapshot, "merkle_root");
    requireString(snapshot, "hlc_ts");
    (void)requireUnsigned(snapshot, "record_count");
    requireString(snapshot, "classification");
}

void validateArtifacts(const Json& artifacts) {
    if (!artifacts.is_array() || artifacts.size() != 2U) {
        throw std::invalid_argument(
            "artifacts must contain one serving GGUF and one portable safetensors artifact");
    }
    std::set<std::string> roles;
    for (std::size_t index = 0; index < artifacts.size(); ++index) {
        const auto& artifact = artifacts[index];
        requireExactFields(artifact,
            {"role", "format", "sha256", "size", "chunk_size",
             "chunk_count", "chunk_merkle_root"});
        requireString(artifact, "role");
        requireString(artifact, "format");
        const auto role = artifact["role"].get<std::string>();
        const auto format = artifact["format"].get<std::string>();
        const auto expected_role = index == 0U ? "serving" : "portable";
        if (role != expected_role ||
            (role == "serving" && format != "gguf") ||
            (role == "portable" && format != "safetensors") ||
            (role != "serving" && role != "portable") ||
            !roles.insert(role).second) {
            throw std::invalid_argument(
                "artifacts must be ordered serving GGUF then portable safetensors");
        }
        requireDigest(artifact, "sha256");
        const auto size = requireUnsigned(artifact, "size");
        const auto chunk_size = requireUnsigned(artifact, "chunk_size");
        const auto chunk_count = requireUnsigned(artifact, "chunk_count");
        if (chunk_size != kChunkBytes ||
            chunk_count != (size / kChunkBytes + (size % kChunkBytes != 0U ? 1U : 0U))) {
            throw std::invalid_argument("artifact chunk geometry is inconsistent");
        }
        requireDigest(artifact, "chunk_merkle_root");
    }
    if (!roles.contains("serving") || !roles.contains("portable")) {
        throw std::invalid_argument("both serving and portable artifacts are required");
    }
}

void validateProvenance(const Json& provenance) {
    requireExactFields(provenance,
        {"canonical_sha256", "signature", "key_id", "alg"});
    requireDigest(provenance, "canonical_sha256");
    requireString(provenance, "signature");
    requireIdentifierField(provenance, "key_id");
    requireIdentifierField(provenance, "alg");
}

void validateActivation(const Json& activation) {
    requireExactFields(activation, {"policy", "deadline_ms"});
    requireString(activation, "policy");
    if (activation["policy"] != "all_voters") {
        throw std::invalid_argument("activation policy must be all_voters");
    }
    const auto deadline = requireUnsigned(activation, "deadline_ms");
    if (deadline > kMaxDeadlineMs) {
        throw std::invalid_argument("activation deadline exceeds five minutes");
    }
}

void validatePublishFields(const Json& payload, bool include_membership) {
    requireObject(payload, "domain");
    validateDomain(payload["domain"]);
    requireObject(payload, "base_model");
    validateBaseModel(payload["base_model"]);

    requireString(payload, "method");
    if (payload["method"] != "adalora" && payload["method"] != "lora") {
        throw std::invalid_argument("method must be adalora or lora");
    }
    requireString(payload, "engine");
    if (payload["engine"] != "peft" && payload["engine"] != "native") {
        throw std::invalid_argument("engine must be peft or native");
    }
    requireString(payload, "scope");
    if (payload["scope"] != "attn+mlp" &&
        payload["scope"] != "output.weight") {
        throw std::invalid_argument("scope is unsupported");
    }
    requireDigest(payload, "rank_pattern_sha256");
    (void)requireUnsigned(payload, "final_rank");

    requireObject(payload, "metrics");
    validateMetrics(payload["metrics"]);
    requireObject(payload, "training_snapshot");
    validateTrainingSnapshot(payload["training_snapshot"]);

    if (include_membership) {
        requireArray(payload, "voters");
        requireSortedUniqueIdentifiers(payload["voters"], "voters");
        requireDigest(payload, "group_config_sha256");
    }

    requireArray(payload, "artifacts");
    validateArtifacts(payload["artifacts"]);
    requireObject(payload, "provenance");
    validateProvenance(payload["provenance"]);
    requireObject(payload, "activation");
    validateActivation(payload["activation"]);
}

[[nodiscard]] std::vector<std::string_view> commonFields() {
    return {"schema", "op", "request_id", "tenant_id", "shard_id",
            "adapter_id", "proposer_node_id"};
}

void validateCommon(const Json& payload) {
    requireString(payload, "schema");
    if (payload["schema"] != "themisdb.lora.manifest.v1") {
        throw std::invalid_argument("unsupported manifest command schema");
    }
    requireString(payload, "op");
    requireString(payload, "request_id");
    if (!isUuidV4(payload["request_id"].get_ref<const std::string&>())) {
        throw std::invalid_argument("request_id must be a lowercase UUIDv4");
    }
    requireString(payload, "tenant_id", true);
    requireIdentifierField(payload, "shard_id");
    requireIdentifierField(payload, "adapter_id");
    requireIdentifierField(payload, "proposer_node_id");
}

void validateCommand(const Json& payload) {
    validateCommon(payload);
    const auto operation = payload["op"].get<std::string>();
    auto fields = commonFields();

    if (operation == "publish") {
        const std::vector<std::string_view> specific{
            "expected_prev_version", "domain", "base_model", "method", "engine",
            "scope", "rank_pattern_sha256", "final_rank", "metrics",
            "training_snapshot", "voters", "group_config_sha256", "artifacts",
            "provenance", "activation"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        (void)requireUnsigned(payload, "expected_prev_version", true);
        validatePublishFields(payload, true);
        return;
    }

    if (operation == "follow") {
        const std::vector<std::string_view> specific{
            "owner_shard", "owner_epoch", "owner_version", "owner_committed_index",
            "expected_alias_generation", "domain", "base_model", "method",
            "engine", "scope", "rank_pattern_sha256", "final_rank", "metrics",
            "training_snapshot", "artifacts", "provenance", "activation"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        requireIdentifierField(payload, "owner_shard");
        validatePublishFields(payload, false);
        const auto owner_epoch = requireUnsigned(payload, "owner_epoch");
        if (owner_epoch != requireUnsigned(payload["domain"], "owner_epoch")) {
            throw std::invalid_argument("follow owner epochs do not match");
        }
        (void)requireUnsigned(payload, "owner_version");
        (void)requireUnsigned(payload, "owner_committed_index");
        (void)requireUnsigned(payload, "expected_alias_generation", true);
        return;
    }

    if (operation == "erasure_hold") {
        const std::vector<std::string_view> specific{
            "versions", "erasure_ticket_sha256", "deadline_unix_s"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        requireArray(payload, "versions");
        requireSortedUniqueVersions(payload["versions"], "versions");
        requireDigest(payload, "erasure_ticket_sha256");
        (void)requireUnsigned(payload, "deadline_unix_s");
        return;
    }

    if (operation == "begin_activation") {
        const std::vector<std::string_view> specific{
            "version", "expected_alias_generation", "deadline_ms"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        (void)requireUnsigned(payload, "version");
        (void)requireUnsigned(payload, "expected_alias_generation", true);
        const auto deadline = requireUnsigned(payload, "deadline_ms");
        if (deadline > kMaxDeadlineMs) {
            throw std::invalid_argument("activation deadline exceeds five minutes");
        }
        return;
    }

    if (operation == "receipt") {
        const std::vector<std::string_view> specific{
            "version", "round_id", "node_id", "node_incarnation", "seq",
            "node_state", "serving_sha256"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields, {"error_code"});
        (void)requireUnsigned(payload, "version");
        requireIdentifierField(payload, "round_id");
        requireIdentifierField(payload, "node_id");
        requireString(payload, "node_incarnation");
        const auto& incarnation = payload["node_incarnation"].get_ref<const std::string&>();
        if (incarnation.size() != 32U || !isLowerHex(incarnation)) {
            throw std::invalid_argument(
                "node_incarnation must be 32 lowercase hexadecimal characters");
        }
        (void)requireUnsigned(payload, "seq", true);
        requireString(payload, "node_state");
        const auto state = payload["node_state"].get<std::string>();
        if (state != "stored" && state != "loaded" && state != "failed") {
            throw std::invalid_argument("node_state is unsupported");
        }
        requireDigest(payload, "serving_sha256");
        if (state == "failed") {
            requireString(payload, "error_code");
            if (!isIdentifier(payload["error_code"].get_ref<const std::string&>())) {
                throw std::invalid_argument("error_code is not a valid identifier");
            }
        } else if (payload.contains("error_code")) {
            requireString(payload, "error_code", true);
            if (!payload["error_code"].get_ref<const std::string&>().empty()) {
                throw std::invalid_argument("successful receipts must not contain error_code");
            }
        }
        return;
    }

    if (operation == "activate") {
        const std::vector<std::string_view> specific{
            "version", "round_id", "expected_alias_generation"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        (void)requireUnsigned(payload, "version");
        requireIdentifierField(payload, "round_id");
        (void)requireUnsigned(payload, "expected_alias_generation", true);
        return;
    }

    if (operation == "abort_activation") {
        const std::vector<std::string_view> specific{
            "version", "round_id", "reason"};
        fields.insert(fields.end(), specific.begin(), specific.end());
        requireExactFields(payload, fields);
        (void)requireUnsigned(payload, "version");
        requireIdentifierField(payload, "round_id");
        requireString(payload, "reason");
        if (payload["reason"] != "timeout" &&
            payload["reason"] != "fatal_receipt" &&
            payload["reason"] != "operator") {
            throw std::invalid_argument("abort reason is unsupported");
        }
        return;
    }

    if (operation == "retire") {
        requireExactFields(
            payload, fields, {"version", "all", "expected_alias_generation"});
        const bool has_version = payload.contains("version");
        const bool has_all = payload.contains("all");
        if (has_version == has_all) {
            throw std::invalid_argument("retire requires exactly one of version or all");
        }
        if (has_version) {
            (void)requireUnsigned(payload, "version");
        } else if (!payload["all"].is_boolean() || !payload["all"].get<bool>()) {
            throw std::invalid_argument("retire all must be true");
        }
        if (payload.contains("expected_alias_generation")) {
            (void)requireUnsigned(payload, "expected_alias_generation", true);
        }
        return;
    }

    if (operation == "purge") {
        fields.push_back("version");
        requireExactFields(payload, fields);
        (void)requireUnsigned(payload, "version");
        return;
    }

    throw std::invalid_argument("unsupported manifest operation '" + operation + "'");
}

[[nodiscard]] Json parseStrictJson(std::string_view text) {
    std::vector<std::set<std::string>> object_keys;
    bool duplicate_key = false;
    const auto callback = [&object_keys, &duplicate_key](
                              const int,
                              const Json::parse_event_t event,
                              Json& parsed) {
        switch (event) {
            case Json::parse_event_t::object_start:
                object_keys.emplace_back();
                break;
            case Json::parse_event_t::key:
                if (object_keys.empty() ||
                    !object_keys.back().insert(parsed.get<std::string>()).second) {
                    duplicate_key = true;
                }
                break;
            case Json::parse_event_t::object_end:
                if (!object_keys.empty()) {
                    object_keys.pop_back();
                }
                break;
            default:
                break;
        }
        return true;
    };

    Json payload;
    try {
        payload = Json::parse(text.begin(), text.end(), callback, true, false);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(
            std::string("invalid manifest command JSON: ") + error.what());
    }
    if (duplicate_key) {
        throw std::invalid_argument("manifest command contains duplicate object keys");
    }
    if (!payload.is_object()) {
        throw std::invalid_argument("manifest command payload must be a JSON object");
    }
    return payload;
}

[[nodiscard]] std::string canonicalize(const Json& payload) {
    try {
        return payload.dump(-1, ' ', false, Json::error_handler_t::strict);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(
            std::string("manifest command cannot be serialized: ") + error.what());
    }
}

}  // namespace

AdapterManifestCommand::AdapterManifestCommand(
    Json payload,
    std::string canonical_json,
    std::string operation,
    std::string request_id)
    : payload_(std::move(payload)),
      canonical_json_(std::move(canonical_json)),
      operation_(std::move(operation)),
      request_id_(std::move(request_id)) {}

std::string AdapterManifestCommand::encode(const Json& payload) {
    validateCommand(payload);
    auto canonical_json = canonicalize(payload);
    const auto total_size = kPrefix.size() + canonical_json.size();
    if (total_size > kMaxCommandBytes) {
        throw std::invalid_argument("manifest command exceeds 64 KiB");
    }
    return std::string(kPrefix) + canonical_json;
}

std::optional<AdapterManifestCommand> AdapterManifestCommand::decode(
    const std::string_view command) {
    if (!command.starts_with(kPrefix)) {
        return std::nullopt;
    }
    if (command.size() > kMaxCommandBytes) {
        throw std::invalid_argument("manifest command exceeds 64 KiB");
    }

    const auto json_text = command.substr(kPrefix.size());
    auto payload = parseStrictJson(json_text);
    validateCommand(payload);
    auto canonical_json = canonicalize(payload);
    if (canonical_json != json_text) {
        throw std::invalid_argument("manifest command JSON is not canonical");
    }

    const auto operation = payload["op"].get<std::string>();
    const auto request_id = payload["request_id"].get<std::string>();
    return AdapterManifestCommand(
        std::move(payload), std::move(canonical_json),
        operation, request_id);
}

}  // namespace themis::llm::lora
