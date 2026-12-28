/**
 * @file model_capability_manifest.cpp
 * @brief Strict parsers for the versioned model capability and selection contracts.
 */

#include "llm/model_capability_manifest.h"
#include "llm/model_selection_profile.h"
#include "llm/llm_plugin_interface.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace themis::llm {
namespace {

using json = nlohmann::json;

[[noreturn]] void malformed(const std::string& message) {
    throw ModelContractError(ModelContractErrorCode::MalformedSchema, message);
}

void requireObject(const json& value, const char* name) {
    if (!value.is_object()) {
        malformed(std::string(name) + " must be an object");
    }
}

void rejectUnknown(const json& value, const std::set<std::string>& allowed,
                   const char* context) {
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (!allowed.contains(it.key())) {
            malformed(std::string("Unknown field '") + it.key() + "' in " + context);
        }
    }
}

const json& required(const json& value, const char* key) {
    if (!value.contains(key)) {
        malformed(std::string("Missing required field '") + key + "'");
    }
    return value.at(key);
}

std::string stringField(const json& value, const char* key, bool allow_empty = false) {
    const auto& field = required(value, key);
    if (!field.is_string()) {
        malformed(std::string("Field '") + key + "' must be a string");
    }
    auto result = field.template get<std::string>();
    if (!allow_empty && result.empty()) {
        malformed(std::string("Field '") + key + "' must not be empty");
    }
    return result;
}

bool boolField(const json& value, const char* key) {
    const auto& field = required(value, key);
    if (!field.is_boolean()) {
        malformed(std::string("Field '") + key + "' must be a boolean");
    }
    return field.template get<bool>();
}

template <typename UInt>
UInt unsignedField(const json& value, const char* key) {
    const auto& field = required(value, key);
    if (!field.is_number_integer()) {
        malformed(std::string("Field '") + key + "' must be a non-negative integer");
    }
    std::uint64_t raw = 0;
    if (field.is_number_unsigned()) {
        raw = field.template get<std::uint64_t>();
    } else {
        const auto signed_raw = field.template get<std::int64_t>();
        if (signed_raw < 0) {
            malformed(std::string("Field '") + key + "' must be a non-negative integer");
        }
        raw = static_cast<std::uint64_t>(signed_raw);
    }
    if (raw > std::numeric_limits<UInt>::max()) {
        malformed(std::string("Field '") + key + "' exceeds the supported integer range");
    }
    return static_cast<UInt>(raw);
}

std::uint64_t optionalUnsignedField(const json& value, const char* key) {
    if (!value.contains(key)) {
        return 0;
    }
    const auto& field = value.at(key);
    if (!field.is_number_integer()) {
        malformed(std::string("Field '") + key + "' must be a non-negative integer");
    }
    if (field.is_number_unsigned()) {
        return field.template get<std::uint64_t>();
    }
    const auto raw = field.template get<std::int64_t>();
    if (raw < 0) malformed(std::string("Field '") + key + "' must be a non-negative integer");
    return static_cast<std::uint64_t>(raw);
}

std::vector<std::string> stringArray(const json& value, const char* key,
                                     bool require_non_empty = true) {
    const auto& field = required(value, key);
    if (!field.is_array() || (require_non_empty && field.empty())) {
        malformed(std::string("Field '") + key + "' must be " +
                  (require_non_empty ? "a non-empty" : "an") + " array");
    }
    std::vector<std::string> result;
    result.reserve(field.size());
    std::unordered_set<std::string> unique;
    for (const auto& entry : field) {
        if (!entry.is_string() || entry.template get_ref<const std::string&>().empty()) {
            malformed(std::string("Field '") + key + "' must contain non-empty strings");
        }
        auto text = entry.template get<std::string>();
        if (!unique.insert(text).second) {
            malformed(std::string("Field '") + key + "' contains duplicate value '" + text + "'");
        }
        result.push_back(std::move(text));
    }
    std::sort(result.begin(), result.end());
    return result;
}

std::vector<std::string> normalizedSet(std::vector<std::string> values) {
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

std::map<std::string, double> qualityMap(const json& value, const char* key,
                                         bool require_non_empty = false) {
    const auto& field = required(value, key);
    if (!field.is_object() || (require_non_empty && field.empty())) {
        malformed(std::string("Field '") + key + "' must be an object");
    }
    std::map<std::string, double> result;
    for (auto it = field.begin(); it != field.end(); ++it) {
        if (it.key().empty() || !it->is_number()) {
            malformed(std::string("Field '") + key +
                      "' must contain finite numeric values in [0,1]");
        }
        const double numeric = it->get<double>();
        if (!std::isfinite(numeric) ||
            numeric < 0.0 || numeric > 1.0) {
            malformed(std::string("Field '") + key +
                      "' must contain finite numeric values in [0,1]");
        }
        result.emplace(it.key(), numeric);
    }
    return result;
}

bool isSha256(std::string_view value) {
    return value.size() == 64 &&
           std::all_of(value.begin(), value.end(), [](unsigned char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

std::string enumString(const json& field, const char* key,
                       std::initializer_list<const char*> allowed) {
    if (!field.is_string()) {
        malformed(std::string("Field '") + key + "' must be a string");
    }
    auto result = field.template get<std::string>();
    if (std::find(allowed.begin(), allowed.end(), result) == allowed.end()) {
        malformed(std::string("Unsupported value '") + result + "' for field '" + key + "'");
    }
    return result;
}

ModelArchitecture parseArchitecture(const std::string& value) {
    if (value == "dense") return ModelArchitecture::Dense;
    if (value == "moe") return ModelArchitecture::MoE;
    malformed("Unsupported model architecture");
}

const char* architectureString(ModelArchitecture value) {
    return value == ModelArchitecture::Dense ? "dense" : "moe";
}

ModelLocality parseLocality(const std::string& value) {
    if (value == "local") return ModelLocality::Local;
    if (value == "cluster") return ModelLocality::Cluster;
    if (value == "provider") return ModelLocality::Provider;
    malformed("Unsupported model locality");
}

const char* localityString(ModelLocality value) {
    switch (value) {
        case ModelLocality::Local: return "local";
        case ModelLocality::Cluster: return "cluster";
        case ModelLocality::Provider: return "provider";
    }
    malformed("Unsupported model locality");
}

const char* attentionString(ModelAttention value) {
    switch (value) {
        case ModelAttention::Full: return "full";
        case ModelAttention::Flash: return "flash";
        case ModelAttention::Sparse: return "sparse";
        case ModelAttention::Linear: return "linear";
    }
    malformed("Unsupported attention value");
}

ModelAttention parseAttention(const std::string& value) {
    if (value == "full") return ModelAttention::Full;
    if (value == "flash") return ModelAttention::Flash;
    if (value == "sparse") return ModelAttention::Sparse;
    if (value == "linear") return ModelAttention::Linear;
    malformed("Unsupported attention value '" + value + "'");
}

const char* draftString(ModelDraftStrategy value) {
    switch (value) {
        case ModelDraftStrategy::None: return "none";
        case ModelDraftStrategy::DraftModel: return "draft-model";
        case ModelDraftStrategy::PromptLookup: return "prompt-lookup";
        case ModelDraftStrategy::NativeMultiToken: return "native-multi-token";
    }
    malformed("Unsupported draft strategy");
}

ModelDraftStrategy parseDraft(const std::string& value) {
    if (value == "none") return ModelDraftStrategy::None;
    if (value == "draft-model") return ModelDraftStrategy::DraftModel;
    if (value == "prompt-lookup") return ModelDraftStrategy::PromptLookup;
    if (value == "native-multi-token") return ModelDraftStrategy::NativeMultiToken;
    malformed("Unsupported draft strategy '" + value + "'");
}

const char* taskString(ModelTask value) {
    switch (value) {
        case ModelTask::General: return "general";
        case ModelTask::DocumentRag: return "document-rag";
        case ModelTask::Code: return "code";
        case ModelTask::Reasoning: return "reasoning";
        case ModelTask::Multilingual: return "multilingual";
        case ModelTask::Embedding: return "embedding";
    }
    malformed("Unsupported task");
}

ModelTask parseTask(const std::string& value) {
    if (value == "general") return ModelTask::General;
    if (value == "document-rag") return ModelTask::DocumentRag;
    if (value == "code") return ModelTask::Code;
    if (value == "reasoning") return ModelTask::Reasoning;
    if (value == "multilingual") return ModelTask::Multilingual;
    if (value == "embedding") return ModelTask::Embedding;
    malformed("Unsupported task '" + value + "'");
}

SelectionLocality parseSelectionLocality(const std::string& value) {
    if (value == "local-only") return SelectionLocality::LocalOnly;
    if (value == "cluster-only") return SelectionLocality::ClusterOnly;
    if (value == "provider-only") return SelectionLocality::ProviderOnly;
    if (value == "any") return SelectionLocality::Any;
    malformed("Unsupported locality policy '" + value + "'");
}

const char* selectionLocalityString(SelectionLocality value) {
    switch (value) {
        case SelectionLocality::LocalOnly: return "local-only";
        case SelectionLocality::ClusterOnly: return "cluster-only";
        case SelectionLocality::ProviderOnly: return "provider-only";
        case SelectionLocality::Any: return "any";
    }
    malformed("Unsupported locality policy");
}

} // namespace

ModelCapabilityStatus attentionCapabilityStatus(
    ModelAttention attention) noexcept {
    return attention == ModelAttention::Full ||
                   attention == ModelAttention::Flash
        ? ModelCapabilityStatus::BackendNative
        : ModelCapabilityStatus::Unsupported;
}

ModelCapabilityStatus layerLoopCapabilityStatus(
    const ModelCapabilityManifest& manifest) noexcept {
    (void)manifest;
    // A Phase 1 declaration is immutable model provenance, not an execution
    // gate. The pinned backend has no public loop-count declaration or
    // post-create verification control, so every execution request is closed.
    return ModelCapabilityStatus::Unsupported;
}

ModelContractError::ModelContractError(ModelContractErrorCode code, std::string message)
    : std::runtime_error(std::move(message)), code_(code) {}

ModelContractErrorCode ModelContractError::code() const noexcept {
    return code_;
}

ModelCapabilityManifest ModelCapabilityManifest::fromJson(
    const json& input, std::uint64_t now_unix_ms) {
    requireObject(input, "manifest");
    rejectUnknown(input, {
        "schema_version", "model_id", "artifact_sha256", "model_family",
        "tokenizer_family", "tokenizer_sha256", "architecture", "total_parameter_count",
        "active_parameter_count", "expert_count", "experts_active_per_token",
        "gguf", "supported_backends", "context_limits", "supported_attention",
        "draft_strategies", "layer_looping", "capabilities", "locality",
        "license", "memory", "quality", "performance", "valid_until_unix_ms",
        "catalog_provenance", "leaderboard_provenance"
    }, "manifest");

    ModelCapabilityManifest result;
    result.schema_version = unsignedField<std::uint32_t>(input, "schema_version");
    if (result.schema_version != kSchemaVersion) {
        throw ModelContractError(ModelContractErrorCode::UnsupportedSchemaVersion,
                                 "Unsupported model capability schema version");
    }
    result.model_id = stringField(input, "model_id");
    result.artifact_sha256 = stringField(input, "artifact_sha256");
    result.model_family = stringField(input, "model_family");
    result.tokenizer_family = stringField(input, "tokenizer_family");
    result.tokenizer_sha256 = stringField(input, "tokenizer_sha256");
    result.architecture = parseArchitecture(stringField(input, "architecture"));
    result.total_parameter_count = unsignedField<std::uint64_t>(input, "total_parameter_count");
    result.active_parameter_count = unsignedField<std::uint64_t>(input, "active_parameter_count");
    result.expert_count = unsignedField<std::uint32_t>(input, "expert_count");
    result.experts_active_per_token =
        unsignedField<std::uint32_t>(input, "experts_active_per_token");

    const auto& gguf = required(input, "gguf");
    requireObject(gguf, "gguf");
    rejectUnknown(gguf, {"format", "supported_quantizations"}, "gguf");
    result.gguf_format = stringField(gguf, "format");
    result.supported_quantizations = stringArray(gguf, "supported_quantizations");

    result.supported_backends = stringArray(input, "supported_backends");
    const auto& context = required(input, "context_limits");
    requireObject(context, "context_limits");
    rejectUnknown(context, {"minimum_tokens", "maximum_tokens"}, "context_limits");
    result.minimum_context_tokens =
        unsignedField<std::uint32_t>(context, "minimum_tokens");
    result.maximum_context_tokens =
        unsignedField<std::uint32_t>(context, "maximum_tokens");

    for (const auto& value : stringArray(input, "supported_attention")) {
        result.supported_attention.push_back(parseAttention(value));
    }
    for (const auto& value : stringArray(input, "draft_strategies")) {
        result.supported_draft_strategies.push_back(parseDraft(value));
    }

    const auto& looping = required(input, "layer_looping");
    requireObject(looping, "layer_looping");
    rejectUnknown(looping, {"declared", "maximum_loop_count"}, "layer_looping");
    result.layer_looping_declared = boolField(looping, "declared");
    result.maximum_loop_count =
        unsignedField<std::uint32_t>(looping, "maximum_loop_count");

    const auto& caps = required(input, "capabilities");
    requireObject(caps, "capabilities");
    rejectUnknown(caps, {"lora", "multimodal", "embedding", "structured_output", "grammar"},
                  "capabilities");
    result.supports_lora = boolField(caps, "lora");
    result.supports_multimodal = boolField(caps, "multimodal");
    result.supports_embeddings = boolField(caps, "embedding");
    result.supports_structured_output = boolField(caps, "structured_output");
    result.supports_grammar = boolField(caps, "grammar");

    const auto& locality = required(input, "locality");
    requireObject(locality, "locality");
    rejectUnknown(locality, {"policy", "egress"}, "locality");
    result.locality = parseLocality(stringField(locality, "policy"));
    result.supports_egress = boolField(locality, "egress");

    const auto& license = required(input, "license");
    requireObject(license, "license");
    rejectUnknown(license, {"id", "approved", "allowed_editions"}, "license");
    result.license_id = stringField(license, "id");
    result.license_approved = boolField(license, "approved");
    result.allowed_editions = stringArray(license, "allowed_editions", false);

    const auto& memory = required(input, "memory");
    requireObject(memory, "memory");
    rejectUnknown(memory, {
        "minimum_ram_bytes", "minimum_vram_bytes", "measured_ram_bytes",
        "measured_vram_bytes", "model_file_bytes", "page_io_bytes"
    }, "memory");
    result.memory.minimum_ram_bytes =
        unsignedField<std::uint64_t>(memory, "minimum_ram_bytes");
    result.memory.minimum_vram_bytes =
        unsignedField<std::uint64_t>(memory, "minimum_vram_bytes");
    result.memory.measured_ram_bytes =
        unsignedField<std::uint64_t>(memory, "measured_ram_bytes");
    result.memory.measured_vram_bytes =
        unsignedField<std::uint64_t>(memory, "measured_vram_bytes");
    result.memory.model_file_bytes =
        unsignedField<std::uint64_t>(memory, "model_file_bytes");
    result.memory.page_io_bytes = unsignedField<std::uint64_t>(memory, "page_io_bytes");

    const auto& quality = required(input, "quality");
    requireObject(quality, "quality");
    rejectUnknown(quality, {"tier", "measured"}, "quality");
    result.quality_tier = stringField(quality, "tier");
    result.measured_quality = qualityMap(quality, "measured");

    const auto& performance = required(input, "performance");
    requireObject(performance, "performance");
    rejectUnknown(performance, {"ttft_ms", "tpot_us", "end_to_end_ms"}, "performance");
    if (auto value = optionalUnsignedField(performance, "ttft_ms")) result.measured_ttft_ms = value;
    if (auto value = optionalUnsignedField(performance, "tpot_us")) result.measured_tpot_us = value;
    if (auto value = optionalUnsignedField(performance, "end_to_end_ms"))
        result.measured_end_to_end_ms = value;

    if (auto value = optionalUnsignedField(input, "valid_until_unix_ms")) {
        result.valid_until_unix_ms = value;
    }
    if (input.contains("catalog_provenance")) {
        if (!input.at("catalog_provenance").is_object()) malformed("catalog_provenance must be an object");
        result.catalog_provenance = input.at("catalog_provenance");
    }
    if (input.contains("leaderboard_provenance")) {
        if (!input.at("leaderboard_provenance").is_object()) malformed("leaderboard_provenance must be an object");
        result.leaderboard_provenance = input.at("leaderboard_provenance");
    }

    result.validate(now_unix_ms);
    return result;
}

void ModelCapabilityManifest::validate(std::uint64_t now_unix_ms) const {
    if (schema_version != kSchemaVersion) {
        throw ModelContractError(ModelContractErrorCode::UnsupportedSchemaVersion,
                                 "Unsupported model capability schema version");
    }
    if (model_id.empty() || model_family.empty() || tokenizer_family.empty() ||
        gguf_format != "gguf" || quality_tier.empty() || license_id.empty()) {
        malformed("Manifest identity, GGUF format, quality tier and license are required");
    }
    if (!isSha256(artifact_sha256) || !isSha256(tokenizer_sha256)) {
        malformed("Artifact and tokenizer digests must be lowercase SHA-256 hex");
    }
    if (total_parameter_count == 0 || active_parameter_count == 0 ||
        active_parameter_count > total_parameter_count) {
        malformed("Parameter counts must be positive and active count cannot exceed total count");
    }
    const bool moe = architecture == ModelArchitecture::MoE;
    if ((moe && (expert_count == 0 || experts_active_per_token == 0 ||
                 experts_active_per_token > expert_count)) ||
        (!moe && (expert_count != 0 || experts_active_per_token != 0))) {
        malformed("MoE expert topology is inconsistent with architecture");
    }
    if (supported_quantizations.empty() || supported_backends.empty() ||
        supported_attention.empty() || supported_draft_strategies.empty()) {
        malformed("Quantization, backend, attention and draft capability sets must not be empty");
    }
    if (minimum_context_tokens == 0 || maximum_context_tokens < minimum_context_tokens) {
        malformed("Context limits are invalid");
    }
    if ((layer_looping_declared && maximum_loop_count == 0) ||
        (!layer_looping_declared && maximum_loop_count != 0)) {
        malformed("Layer-looping declaration and maximum loop count conflict");
    }
    if (locality == ModelLocality::Local && supports_egress) {
        malformed("Local artifacts cannot declare egress support");
    }
    if (memory.minimum_ram_bytes == 0 || memory.model_file_bytes == 0 ||
        memory.measured_ram_bytes < memory.minimum_ram_bytes ||
        memory.measured_vram_bytes < memory.minimum_vram_bytes) {
        malformed("Declared memory envelope is invalid");
    }
    for (const auto& [metric, value] : measured_quality) {
        if (metric.empty() || !std::isfinite(value) || value < 0.0 || value > 1.0) {
            malformed("Measured quality values must be finite and in [0,1]");
        }
    }
    if (valid_until_unix_ms && now_unix_ms && *valid_until_unix_ms < now_unix_ms) {
        throw ModelContractError(ModelContractErrorCode::StaleManifest,
                                 "Model capability manifest is stale");
    }
}

nlohmann::json ModelCapabilityManifest::toJson() const {
    json attention = json::array();
    std::vector<std::string> attention_values;
    for (const auto value : supported_attention) {
        attention_values.push_back(attentionString(value));
    }
    std::sort(attention_values.begin(), attention_values.end());
    attention_values.erase(
        std::unique(attention_values.begin(), attention_values.end()),
        attention_values.end());
    for (const auto& value : attention_values) attention.push_back(value);
    json drafts = json::array();
    std::vector<std::string> draft_values;
    for (const auto value : supported_draft_strategies) {
        draft_values.push_back(draftString(value));
    }
    std::sort(draft_values.begin(), draft_values.end());
    draft_values.erase(
        std::unique(draft_values.begin(), draft_values.end()), draft_values.end());
    for (const auto& value : draft_values) drafts.push_back(value);
    const auto quantizations = normalizedSet(supported_quantizations);
    const auto backends = normalizedSet(supported_backends);
    const auto editions = normalizedSet(allowed_editions);
    json result = {
        {"schema_version", schema_version},
        {"model_id", model_id},
        {"artifact_sha256", artifact_sha256},
        {"model_family", model_family},
        {"tokenizer_family", tokenizer_family},
        {"tokenizer_sha256", tokenizer_sha256},
        {"architecture", architectureString(architecture)},
        {"total_parameter_count", total_parameter_count},
        {"active_parameter_count", active_parameter_count},
        {"expert_count", expert_count},
        {"experts_active_per_token", experts_active_per_token},
        {"gguf", {{"format", gguf_format}, {"supported_quantizations", quantizations}}},
        {"supported_backends", backends},
        {"context_limits", {{"minimum_tokens", minimum_context_tokens},
                            {"maximum_tokens", maximum_context_tokens}}},
        {"supported_attention", std::move(attention)},
        {"draft_strategies", std::move(drafts)},
        {"layer_looping", {{"declared", layer_looping_declared},
                           {"maximum_loop_count", maximum_loop_count}}},
        {"capabilities", {{"lora", supports_lora}, {"multimodal", supports_multimodal},
                          {"embedding", supports_embeddings},
                          {"structured_output", supports_structured_output},
                          {"grammar", supports_grammar}}},
        {"locality", {{"policy", localityString(locality)}, {"egress", supports_egress}}},
        {"license", {{"id", license_id}, {"approved", license_approved},
                     {"allowed_editions", editions}}},
        {"memory", {{"minimum_ram_bytes", memory.minimum_ram_bytes},
                    {"minimum_vram_bytes", memory.minimum_vram_bytes},
                    {"measured_ram_bytes", memory.measured_ram_bytes},
                    {"measured_vram_bytes", memory.measured_vram_bytes},
                    {"model_file_bytes", memory.model_file_bytes},
                    {"page_io_bytes", memory.page_io_bytes}}},
        {"quality", {{"tier", quality_tier}, {"measured", measured_quality}}},
        {"performance", json::object()},
        {"catalog_provenance", catalog_provenance},
        {"leaderboard_provenance", leaderboard_provenance}
    };
    if (measured_ttft_ms) result["performance"]["ttft_ms"] = *measured_ttft_ms;
    if (measured_tpot_us) result["performance"]["tpot_us"] = *measured_tpot_us;
    if (measured_end_to_end_ms) result["performance"]["end_to_end_ms"] = *measured_end_to_end_ms;
    if (valid_until_unix_ms) result["valid_until_unix_ms"] = *valid_until_unix_ms;
    return result;
}

ModelSelectionProfile ModelSelectionProfile::fromJson(const json& input) {
    requireObject(input, "profile");
    rejectUnknown(input, {
        "schema_version", "profile_id", "task", "required_quality_tier",
        "quality_thresholds", "locality", "allow_egress", "edition",
        "maximum_ttft_ms", "maximum_tpot_us", "maximum_end_to_end_ms",
        "maximum_ram_bytes", "maximum_vram_bytes", "maximum_disk_io_bytes",
        "context_tokens", "output_tokens", "candidate_model_ids",
        "required_quantizations", "required_tokenizer_family", "required_tokenizer_sha256",
        "required_attention", "required_draft_strategy",
        "required_capabilities", "fallback_profile_id"
    }, "profile");
    ModelSelectionProfile result;
    result.schema_version = unsignedField<std::uint32_t>(input, "schema_version");
    if (result.schema_version != kSchemaVersion) {
        throw ModelContractError(ModelContractErrorCode::UnsupportedSchemaVersion,
                                 "Unsupported model selection profile schema version");
    }
    result.profile_id = stringField(input, "profile_id");
    result.task = parseTask(stringField(input, "task"));
    result.required_quality_tier = stringField(input, "required_quality_tier");
    result.quality_thresholds = qualityMap(input, "quality_thresholds");
    result.locality = parseSelectionLocality(stringField(input, "locality"));
    result.allow_egress = boolField(input, "allow_egress");
    result.edition = stringField(input, "edition");
    result.maximum_ttft_ms = unsignedField<std::uint64_t>(input, "maximum_ttft_ms");
    result.maximum_tpot_us = unsignedField<std::uint64_t>(input, "maximum_tpot_us");
    result.maximum_end_to_end_ms =
        unsignedField<std::uint64_t>(input, "maximum_end_to_end_ms");
    result.maximum_ram_bytes = unsignedField<std::uint64_t>(input, "maximum_ram_bytes");
    result.maximum_vram_bytes = unsignedField<std::uint64_t>(input, "maximum_vram_bytes");
    result.maximum_disk_io_bytes =
        unsignedField<std::uint64_t>(input, "maximum_disk_io_bytes");
    result.context_tokens = unsignedField<std::uint32_t>(input, "context_tokens");
    result.output_tokens = unsignedField<std::uint32_t>(input, "output_tokens");
    result.candidate_model_ids = stringArray(input, "candidate_model_ids");
    if (input.contains("required_quantizations")) {
        result.required_quantizations =
            stringArray(input, "required_quantizations", false);
    }
    if (input.contains("required_tokenizer_family")) {
        result.required_tokenizer_family = stringField(input, "required_tokenizer_family");
    }
    if (input.contains("required_tokenizer_sha256")) {
        result.required_tokenizer_sha256 =
            stringField(input, "required_tokenizer_sha256");
    }
    if (input.contains("required_attention")) {
        for (const auto& value : stringArray(input, "required_attention", false)) {
            result.required_attention.push_back(parseAttention(value));
        }
    }
    if (input.contains("required_draft_strategy") && !input.at("required_draft_strategy").is_null()) {
        result.required_draft_strategy = parseDraft(stringField(input, "required_draft_strategy"));
    }

    if (input.contains("required_capabilities")) {
        const auto& caps = input.at("required_capabilities");
        requireObject(caps, "required_capabilities");
        rejectUnknown(caps, {"structured_output", "grammar", "lora", "multimodal", "embedding"},
                      "required_capabilities");
        if (caps.contains("structured_output")) result.require_structured_output =
            boolField(caps, "structured_output");
        if (caps.contains("grammar")) result.require_grammar = boolField(caps, "grammar");
        if (caps.contains("lora")) result.require_lora = boolField(caps, "lora");
        if (caps.contains("multimodal")) result.require_multimodal =
            boolField(caps, "multimodal");
        if (caps.contains("embedding")) result.require_embeddings =
            boolField(caps, "embedding");
    }
    if (input.contains("fallback_profile_id")) {
        result.fallback_profile_id = stringField(
            input, "fallback_profile_id", true);
    }
    result.validate();
    return result;
}

void ModelSelectionProfile::validate() const {
    if (schema_version != kSchemaVersion || profile_id.empty() ||
        required_quality_tier.empty() || edition.empty()) {
        malformed("Selection profile identity and quality tier are required");
    }
    if (maximum_ttft_ms == 0 || maximum_tpot_us == 0 || maximum_end_to_end_ms == 0 ||
        maximum_ram_bytes == 0 || maximum_vram_bytes == 0 ||
        maximum_disk_io_bytes == 0 || context_tokens == 0 ||
        output_tokens == 0 || candidate_model_ids.empty()) {
        malformed("Selection profile deadlines, resource limits, context and candidates must be positive");
    }
    if (locality == SelectionLocality::LocalOnly && allow_egress) {
        malformed("A local-only profile cannot allow egress");
    }
    if (task == ModelTask::Embedding && !require_embeddings) {
        malformed("An embedding task profile must require embeddings");
    }
    if (!fallback_profile_id.empty() && fallback_profile_id == profile_id) {
        malformed("Fallback profile cannot reference itself");
    }
    if ((!required_tokenizer_family.empty()) !=
        (!required_tokenizer_sha256.empty())) {
        malformed("Tokenizer family and digest constraints must be specified together");
    }
    if (!required_tokenizer_sha256.empty() && !isSha256(required_tokenizer_sha256)) {
        malformed("Required tokenizer digest must be lowercase SHA-256 hex");
    }
    for (const auto& [metric, value] : quality_thresholds) {
        if (metric.empty() || !std::isfinite(value) || value < 0.0 || value > 1.0) {
            malformed("Quality thresholds must be finite and in [0,1]");
        }
    }
}

nlohmann::json ModelSelectionProfile::toJson() const {
    json attention = json::array();
    std::vector<std::string> attention_values;
    for (const auto value : required_attention) {
        attention_values.push_back(attentionString(value));
    }
    std::sort(attention_values.begin(), attention_values.end());
    attention_values.erase(
        std::unique(attention_values.begin(), attention_values.end()),
        attention_values.end());
    for (const auto& value : attention_values) attention.push_back(value);
    const auto candidates = normalizedSet(candidate_model_ids);
    const auto quantizations = normalizedSet(required_quantizations);
    json result = {
        {"schema_version", schema_version},
        {"profile_id", profile_id},
        {"task", taskString(task)},
        {"required_quality_tier", required_quality_tier},
        {"quality_thresholds", quality_thresholds},
        {"locality", selectionLocalityString(locality)},
        {"allow_egress", allow_egress},
        {"edition", edition},
        {"maximum_ttft_ms", maximum_ttft_ms},
        {"maximum_tpot_us", maximum_tpot_us},
        {"maximum_end_to_end_ms", maximum_end_to_end_ms},
        {"maximum_ram_bytes", maximum_ram_bytes},
        {"maximum_vram_bytes", maximum_vram_bytes},
        {"maximum_disk_io_bytes", maximum_disk_io_bytes},
        {"context_tokens", context_tokens},
        {"output_tokens", output_tokens},
        {"candidate_model_ids", candidates},
        {"required_quantizations", quantizations},
        {"required_tokenizer_family", required_tokenizer_family},
        {"required_tokenizer_sha256", required_tokenizer_sha256},
        {"required_attention", std::move(attention)},
        {"required_draft_strategy", required_draft_strategy
             ? json(draftString(*required_draft_strategy)) : json(nullptr)},
        {"required_capabilities", {
            {"structured_output", require_structured_output},
            {"grammar", require_grammar},
            {"lora", require_lora},
            {"multimodal", require_multimodal},
            {"embedding", require_embeddings}
        }},
        {"fallback_profile_id", fallback_profile_id}
    };
    return result;
}

std::optional<ModelCapabilityManifest> parsePluginCapabilityManifestV1(
    const ILLMPlugin& plugin, std::uint64_t now_unix_ms) {
    const auto* extension =
        dynamic_cast<const ILLMPluginCapabilityExtensionV1*>(&plugin);
    if (!extension) {
        return std::nullopt;
    }
    if (extension->capabilityExtensionVersion() !=
        ILLMPluginCapabilityExtensionV1::kExtensionVersion) {
        throw ModelContractError(ModelContractErrorCode::UnsupportedSchemaVersion,
                                 "Plugin capability extension version is unsupported");
    }
    return ModelCapabilityManifest::fromJson(
        extension->modelCapabilityManifestJsonV1(), now_unix_ms);
}

} // namespace themis::llm
