/**
 * @file model_selection_policy.cpp
 * @brief Deterministic phase-1 model admission and selection.
 */

#include "llm/inference_placement_plan.h"

#include <algorithm>
#include <array>
#include <iomanip>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <openssl/evp.h>

namespace themis::llm {
namespace {

using json = nlohmann::json;

std::string sha256(std::string_view payload) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), payload.data(), payload.size()) != 1) {
        throw std::runtime_error("Unable to initialize SHA-256 decision hashing");
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int size = 0;
    if (EVP_DigestFinal_ex(context.get(), bytes.data(), &size) != 1 || size != 32) {
        throw std::runtime_error("Unable to finalize SHA-256 decision hashing");
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < size; ++i) {
        output << std::setw(2) << static_cast<unsigned int>(bytes[i]);
    }
    return output.str();
}

std::string taskKey(ModelTask task) {
    switch (task) {
        case ModelTask::General: return "general";
        case ModelTask::DocumentRag: return "document-rag";
        case ModelTask::Code: return "code";
        case ModelTask::Reasoning: return "reasoning";
        case ModelTask::Multilingual: return "multilingual";
        case ModelTask::Embedding: return "embedding";
    }
    return {};
}

int qualityRank(std::string_view tier) {
    if (tier == "basic") return 1;
    if (tier == "standard") return 2;
    if (tier == "high") return 3;
    if (tier == "premium") return 4;
    return 0;
}

bool localityAllowed(SelectionLocality policy, ModelLocality manifest) {
    return policy == SelectionLocality::Any ||
           (policy == SelectionLocality::LocalOnly && manifest == ModelLocality::Local) ||
           (policy == SelectionLocality::ClusterOnly && manifest == ModelLocality::Cluster) ||
           (policy == SelectionLocality::ProviderOnly && manifest == ModelLocality::Provider);
}

bool contains(std::vector<std::string> values, const std::string& wanted) {
    std::sort(values.begin(), values.end());
    return std::binary_search(values.begin(), values.end(), wanted);
}

std::optional<std::uint64_t> checkedAdd(std::uint64_t left, std::uint64_t right) {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) return std::nullopt;
    return left + right;
}

std::vector<std::string> normalizedSet(std::vector<std::string> values) {
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

struct Compatibility {
    ModelSelectionReasonCode reason = ModelSelectionReasonCode::Unsupported;
    std::string detail;
    std::string backend;
    std::string quantization;
};

Compatibility compatible(const ModelSelectionProfile& profile,
                         const ModelHostInventory& inventory,
                         const ModelCapabilityManifest& manifest) {
    Compatibility result;

    if (!profile.required_tokenizer_sha256.empty() &&
        (manifest.tokenizer_family != profile.required_tokenizer_family ||
         manifest.tokenizer_sha256 != profile.required_tokenizer_sha256)) {
        result.reason = ModelSelectionReasonCode::Unsupported;
        result.detail = "artifact tokenizer is incompatible with the pinned tokenizer identity";
        return result;
    }
    if (!localityAllowed(profile.locality, manifest.locality)) {
        result.reason = ModelSelectionReasonCode::UnsupportedLocality;
        result.detail = "artifact locality violates the profile";
        return result;
    }
    if (manifest.supports_egress && !profile.allow_egress) {
        result.reason = ModelSelectionReasonCode::UnsupportedLocality;
        result.detail = "artifact requires egress disallowed by the profile";
        return result;
    }
    if (!manifest.license_approved) {
        result.reason = ModelSelectionReasonCode::UnsupportedLicense;
        result.detail = "artifact license is not approved";
        return result;
    }
    if (!profile.edition.empty() && !contains(manifest.allowed_editions, profile.edition)) {
        result.reason = ModelSelectionReasonCode::UnsupportedLicense;
        result.detail = "artifact license does not permit the selected edition";
        return result;
    }
    if (qualityRank(manifest.quality_tier) == 0 ||
        qualityRank(profile.required_quality_tier) == 0 ||
        qualityRank(manifest.quality_tier) < qualityRank(profile.required_quality_tier)) {
        result.reason = ModelSelectionReasonCode::QualityBelowThreshold;
        result.detail = "manifest quality tier is below the required tier";
        return result;
    }
    if (!manifest.measured_quality.contains(taskKey(profile.task))) {
        result.reason = ModelSelectionReasonCode::MissingTaskProfile;
        result.detail = "manifest has no quality evidence for the requested task";
        return result;
    }
    for (const auto& [metric, threshold] : profile.quality_thresholds) {
        const auto it = manifest.measured_quality.find(metric);
        if (it == manifest.measured_quality.end() || it->second < threshold) {
            result.reason = ModelSelectionReasonCode::QualityBelowThreshold;
            result.detail = "manifest quality evidence is below threshold '" + metric + "'";
            return result;
        }
    }
    const auto token_budget =
        checkedAdd(profile.context_tokens, profile.output_tokens);
    if (!token_budget || profile.context_tokens < manifest.minimum_context_tokens ||
        *token_budget > manifest.maximum_context_tokens) {
        result.reason = ModelSelectionReasonCode::PlacementInfeasible;
        result.detail = "context and output budget cannot fit the artifact context window";
        return result;
    }
    if (manifest.memory.minimum_ram_bytes > profile.maximum_ram_bytes ||
        manifest.memory.minimum_ram_bytes > inventory.available_ram_bytes ||
        manifest.memory.minimum_vram_bytes > profile.maximum_vram_bytes ||
        manifest.memory.minimum_vram_bytes > inventory.available_vram_bytes ||
        manifest.memory.page_io_bytes > profile.maximum_disk_io_bytes ||
        manifest.memory.page_io_bytes > inventory.disk_io_budget_bytes) {
        result.reason = ModelSelectionReasonCode::PlacementInfeasible;
        result.detail = "manifest memory or disk-I/O envelope exceeds the available budget";
        return result;
    }
    if ((profile.maximum_ttft_ms && !manifest.measured_ttft_ms) ||
        (profile.maximum_tpot_us && !manifest.measured_tpot_us) ||
        (profile.maximum_end_to_end_ms && !manifest.measured_end_to_end_ms)) {
        result.reason = ModelSelectionReasonCode::MissingLatencyEvidence;
        result.detail = "artifact lacks latency evidence required by the profile";
        return result;
    }
    if ((profile.maximum_ttft_ms && manifest.measured_ttft_ms &&
         *manifest.measured_ttft_ms > profile.maximum_ttft_ms) ||
        (profile.maximum_tpot_us && manifest.measured_tpot_us &&
         *manifest.measured_tpot_us > profile.maximum_tpot_us) ||
        (profile.maximum_end_to_end_ms && manifest.measured_end_to_end_ms &&
         *manifest.measured_end_to_end_ms > profile.maximum_end_to_end_ms)) {
        result.reason = ModelSelectionReasonCode::PlacementInfeasible;
        result.detail = "measured artifact latency exceeds the profile deadline";
        return result;
    }
    if ((profile.require_structured_output && !manifest.supports_structured_output) ||
        (profile.require_grammar && !manifest.supports_grammar) ||
        (profile.require_lora && !manifest.supports_lora) ||
        (profile.require_multimodal && !manifest.supports_multimodal) ||
        (profile.require_embeddings && !manifest.supports_embeddings)) {
        result.reason = ModelSelectionReasonCode::Unsupported;
        result.detail = "required feature capability is not declared by the artifact";
        return result;
    }
    for (const auto required : profile.required_attention) {
        if (attentionCapabilityStatus(required) ==
            ModelCapabilityStatus::Unsupported) {
            result.reason = ModelSelectionReasonCode::Unsupported;
            result.detail =
                "sparse and linear attention are unsupported by the pinned backend";
            return result;
        }
        if (std::find(manifest.supported_attention.begin(),
                      manifest.supported_attention.end(), required) ==
            manifest.supported_attention.end()) {
            result.reason = ModelSelectionReasonCode::Unsupported;
            result.detail = "required attention capability is not declared by the artifact";
            return result;
        }
    }
    if (profile.required_draft_strategy &&
        std::find(manifest.supported_draft_strategies.begin(),
                  manifest.supported_draft_strategies.end(),
                  *profile.required_draft_strategy) ==
            manifest.supported_draft_strategies.end()) {
        result.reason = ModelSelectionReasonCode::Unsupported;
        result.detail = "required draft strategy is not declared by the artifact";
        return result;
    }

    std::vector<std::string> quantizations = manifest.supported_quantizations;
    if (!profile.required_quantizations.empty()) {
        std::vector<std::string> intersection;
        std::sort(quantizations.begin(), quantizations.end());
        for (const auto& required : profile.required_quantizations) {
            if (std::binary_search(quantizations.begin(), quantizations.end(), required)) {
                intersection.push_back(required);
            }
        }
        quantizations = std::move(intersection);
    }
    if (quantizations.empty()) {
        result.reason = ModelSelectionReasonCode::Unsupported;
        result.detail = "no permitted quantization is supported";
        return result;
    }
    std::sort(quantizations.begin(), quantizations.end());
    result.quantization = quantizations.front();

    std::optional<std::string> selected_backend;
    for (const auto& backend : manifest.supported_backends) {
        if (std::find(inventory.available_backends.begin(),
                      inventory.available_backends.end(), backend) !=
            inventory.available_backends.end()) {
            if (!selected_backend || backend < *selected_backend) selected_backend = backend;
        }
    }
    if (!selected_backend) {
        result.reason = ModelSelectionReasonCode::PlacementInfeasible;
        result.detail = "no supported backend is present in the host inventory";
        return result;
    }
    result.backend = *selected_backend;
    result.reason = ModelSelectionReasonCode::Selected;
    return result;
}

ModelSelectionDecision reject(ModelSelectionReasonCode code, std::string detail) {
    return ModelSelectionDecision{false, code, std::move(detail), std::nullopt};
}

} // namespace

const char* toString(ModelSelectionReasonCode reason) {
    switch (reason) {
        case ModelSelectionReasonCode::Selected: return "SELECTED";
        case ModelSelectionReasonCode::MissingTaskProfile: return "MISSING_TASK_PROFILE";
        case ModelSelectionReasonCode::NoCandidate: return "NO_CANDIDATE";
        case ModelSelectionReasonCode::CandidateNotRegistered: return "CANDIDATE_NOT_REGISTERED";
        case ModelSelectionReasonCode::Unsupported: return "UNSUPPORTED";
        case ModelSelectionReasonCode::PlacementInfeasible: return "PLACEMENT_INFEASIBLE";
        case ModelSelectionReasonCode::UnsupportedLocality: return "UNSUPPORTED_LOCALITY";
        case ModelSelectionReasonCode::UnsupportedLicense: return "UNSUPPORTED_LICENSE";
        case ModelSelectionReasonCode::DigestMismatch: return "DIGEST_MISMATCH";
        case ModelSelectionReasonCode::QualityBelowThreshold: return "QUALITY_BELOW_THRESHOLD";
        case ModelSelectionReasonCode::MissingLatencyEvidence: return "MISSING_LATENCY_EVIDENCE";
        case ModelSelectionReasonCode::ModelUnavailable: return "MODEL_UNAVAILABLE";
    }
    return "UNSUPPORTED";
}

const char* toString(InferenceKvPlacementReasonCode reason) {
    switch (reason) {
        case InferenceKvPlacementReasonCode::Unspecified: return "unspecified";
        case InferenceKvPlacementReasonCode::ExactGpu: return "exact-gpu";
        case InferenceKvPlacementReasonCode::ExplicitHost: return "explicit-host";
        case InferenceKvPlacementReasonCode::AuthorizedHostFallback:
            return "authorized-host-fallback";
    }
    return "invalid";
}

const char* toString(RuntimeKvResidencyPolicy policy) {
    switch (policy) {
        case RuntimeKvResidencyPolicy::GpuOnly: return "gpu-only";
        case RuntimeKvResidencyPolicy::HostOnly: return "host-only";
        case RuntimeKvResidencyPolicy::PreferGpuWithHostIfInfeasible:
            return "prefer-gpu-with-host-if-infeasible";
    }
    return "invalid";
}

nlohmann::json ModelHostInventory::toJson() const {
    const auto available_backends_sorted = normalizedSet(available_backends);
    const auto devices_sorted = normalizedSet(devices);
    nlohmann::json capacities = nlohmann::json::array();
    auto sorted_capacity = device_capacity;
    std::sort(sorted_capacity.begin(), sorted_capacity.end(),
              [](const ModelHostDevice& left, const ModelHostDevice& right) {
                  return std::tie(left.name, left.backend, left.available_vram_bytes) <
                         std::tie(right.name, right.backend, right.available_vram_bytes);
              });
    for (const auto& device : sorted_capacity) {
        capacities.push_back({
            {"name", device.name},
            {"backend", device.backend},
            {"available_vram_bytes", device.available_vram_bytes}
        });
    }
    return {
        {"schema_version", schema_version},
        {"generation", generation},
        {"available_ram_bytes", available_ram_bytes},
        {"available_vram_bytes", available_vram_bytes},
        {"disk_io_budget_bytes", disk_io_budget_bytes},
        {"available_backends", available_backends_sorted},
        {"devices", devices_sorted},
        {"device_capacity", std::move(capacities)}
    };
}

nlohmann::json InferencePlacementPlan::toJson() const {
    nlohmann::json reservations = nlohmann::json::array();
    for (const auto& reservation : device_reservations) {
        reservations.push_back({
            {"device", reservation.device},
            {"backend", reservation.backend},
            {"gpu_layers", reservation.gpu_layers},
            {"model_bytes", reservation.model_bytes},
            {"context_bytes", reservation.context_bytes},
            {"compute_bytes", reservation.compute_bytes},
            {"adapter_bytes", reservation.adapter_bytes}
        });
    }
    return {
        {"schema_version", schema_version},
        {"runtime_slot_id", runtime_slot_id},
        {"profile_id", profile_id},
        {"model_id", model_id},
        {"artifact_sha256", artifact_sha256},
        {"quantization", quantization},
        {"quantization_digest", quantization_digest},
        {"placement_profile", placement_profile},
        {"host_inventory_generation", host_inventory_generation},
        {"effective_backend", effective_backend},
        {"effective_devices", effective_devices},
        {"gpu_layers_per_device", gpu_layers_per_device},
        {"cpu_resident_bytes", cpu_resident_bytes},
        {"mmap_resident_bytes", mmap_resident_bytes},
        {"mlock_resident_bytes", mlock_resident_bytes},
        {"kv_cache_precision", kv_cache_precision},
        {"kv_residency", kv_residency},
        {"offload_kqv", offload_kqv},
        {"kv_placement_reason", toString(kv_placement_reason)},
        {"kv_host_fallback_used", kv_host_fallback_used},
        {"maximum_kv_tokens", maximum_kv_tokens},
        {"maximum_kv_bytes", maximum_kv_bytes},
        {"kv_bytes_host", kv_bytes_host},
        {"kv_bytes_per_device", kv_bytes_per_device},
        {"runtime_compute_buffer_bytes", runtime_compute_buffer_bytes},
        {"compute_bytes_host", compute_bytes_host},
        {"safety_reserve_bytes", safety_reserve_bytes},
        {"artifact_file_bytes", artifact_file_bytes},
        {"gguf_tensor_bytes", gguf_tensor_bytes},
        {"model_resident_ram_bytes", model_resident_ram_bytes},
        {"model_bytes_per_device", model_bytes_per_device},
        {"compute_bytes_per_device", compute_bytes_per_device},
        {"device_reservations", std::move(reservations)},
        {"kv_residency_policy", toString(kv_residency_policy)},
        {"adapter_bytes", adapter_bytes},
        {"draft_resident_bytes", draft_resident_bytes},
        {"lookup_table_bytes", lookup_table_bytes},
        {"moe_resident_bytes", moe_resident_bytes},
        {"resident_moe_experts", resident_moe_experts},
        {"moe_offload_tier", moe_offload_tier},
        {"moe_cache_size_bytes", moe_cache_size_bytes},
        {"moe_cache_cpu_share", moe_cache_cpu_share},
        {"attention", attention},
        {"draft_strategy", draft_strategy},
        {"expected_model_file_io_bytes", expected_model_file_io_bytes},
        {"expected_page_io_bytes", expected_page_io_bytes},
        {"admission_reason", admission_reason},
        {"reason_code", toString(reason_code)},
        {"decision_digest", decision_digest},
        {"fallback_from_profile_id", fallback_from_profile_id},
        {"fallback_reason", fallback_reason}
    };
}

ModelSelectionDecision ModelSelectionPolicy::select(
    const ModelSelectionProfile& profile,
    const ModelHostInventory& inventory,
    const std::vector<ModelCapabilityManifest>& candidates,
    const std::optional<std::string>& rule_model_id) {
    try {
        profile.validate();
        if (inventory.schema_version != ModelHostInventory::kSchemaVersion ||
            inventory.generation == 0 || inventory.available_backends.empty() ||
            inventory.available_ram_bytes == 0) {
            return reject(ModelSelectionReasonCode::PlacementInfeasible,
                          "host inventory is incomplete or has an unsupported schema");
        }
        std::unordered_map<std::string, const ModelCapabilityManifest*> by_id;
        for (const auto& candidate : candidates) {
            candidate.validate();
            if (!by_id.emplace(candidate.model_id, &candidate).second) {
                return reject(ModelSelectionReasonCode::Unsupported,
                              "duplicate or conflicting manifest for model '" +
                                  candidate.model_id + "'");
            }
        }

        std::vector<const ModelCapabilityManifest*> ordered;
        if (rule_model_id) {
            if (std::find(profile.candidate_model_ids.begin(),
                          profile.candidate_model_ids.end(),
                          *rule_model_id) == profile.candidate_model_ids.end()) {
                return reject(ModelSelectionReasonCode::Unsupported,
                              "matched rule target is outside the pinned candidate set");
            }
            auto it = by_id.find(*rule_model_id);
            if (it == by_id.end()) {
                return reject(ModelSelectionReasonCode::CandidateNotRegistered,
                              "matched rule target has no registered capability manifest");
            }
            ordered.push_back(it->second);
        } else {
            for (const auto& model_id : normalizedSet(profile.candidate_model_ids)) {
                auto it = by_id.find(model_id);
                if (it != by_id.end()) ordered.push_back(it->second);
            }
        }
        if (ordered.empty()) {
            return reject(ModelSelectionReasonCode::NoCandidate,
                          "no pinned candidate has a registered capability manifest");
        }

        struct Ranked {
            const ModelCapabilityManifest* manifest;
            Compatibility compatibility;
        };
        std::vector<Ranked> ranked;
        ModelSelectionDecision first_failure;
        bool have_failure = false;
        for (const auto* manifest : ordered) {
            auto result = compatible(profile, inventory, *manifest);
            if (result.reason == ModelSelectionReasonCode::Selected) {
                ranked.push_back({manifest, std::move(result)});
            } else if (!have_failure) {
                first_failure = reject(result.reason,
                                       manifest->model_id + ": " + result.detail);
                have_failure = true;
            }
        }
        if (ranked.empty()) return first_failure;
        const auto task = taskKey(profile.task);
        std::sort(ranked.begin(), ranked.end(), [&task](const Ranked& a, const Ranked& b) {
            if (a.manifest->quality_tier != b.manifest->quality_tier) {
                return qualityRank(a.manifest->quality_tier) >
                       qualityRank(b.manifest->quality_tier);
            }
            const auto a_quality = a.manifest->measured_quality.at(task);
            const auto b_quality = b.manifest->measured_quality.at(task);
            if (a_quality != b_quality) {
                return a_quality > b_quality;
            }
            return a.manifest->model_id < b.manifest->model_id;
        });

        const auto& chosen = *ranked.front().manifest;
        const auto& compatibility = ranked.front().compatibility;
        InferencePlacementPlan plan;
        plan.profile_id = profile.profile_id;
        plan.model_id = chosen.model_id;
        plan.artifact_sha256 = chosen.artifact_sha256;
        plan.quantization = compatibility.quantization;
        plan.quantization_digest = sha256(chosen.artifact_sha256 + "\n" +
                                          compatibility.quantization);
        plan.host_inventory_generation = inventory.generation;
        plan.effective_backend = compatibility.backend;
        if (!inventory.devices.empty()) {
            const auto sorted_devices = normalizedSet(inventory.devices);
            plan.effective_devices = {sorted_devices.front()};
            plan.gpu_layers_per_device[plan.effective_devices.front()] = 0;
        }
        const auto token_budget =
            checkedAdd(profile.context_tokens, profile.output_tokens);
        if (!token_budget) {
            return reject(ModelSelectionReasonCode::PlacementInfeasible,
                          "context and output token budget overflow");
        }
        plan.maximum_kv_tokens = *token_budget;
        // The pinned llama.cpp API exposes bounded cache controls, not
        // deterministic resident experts, eviction order or an offload tier.
        // Selection therefore never claims those unsupported residency values.
        plan.resident_moe_experts = 0;
        plan.attention = profile.required_attention.empty()
            ? "full" : [&] {
                switch (profile.required_attention.front()) {
                    case ModelAttention::Full: return "full";
                    case ModelAttention::Flash: return "flash";
                    case ModelAttention::Sparse: return "sparse";
                    case ModelAttention::Linear: return "linear";
                }
                return "full";
            }();
        plan.draft_strategy = profile.required_draft_strategy
            ? [&] {
                switch (*profile.required_draft_strategy) {
                    case ModelDraftStrategy::None: return "none";
                    case ModelDraftStrategy::DraftModel: return "draft-model";
                    case ModelDraftStrategy::PromptLookup: return "prompt-lookup";
                    case ModelDraftStrategy::NativeMultiToken: return "native-multi-token";
                }
                return "none";
            }() : "none";
        plan.expected_model_file_io_bytes = chosen.memory.model_file_bytes;
        plan.expected_page_io_bytes = chosen.memory.page_io_bytes;

        const json digest_input = {
            {"profile", profile.toJson()},
            {"host_inventory", inventory.toJson()},
            {"manifest", chosen.toJson()},
            {"rule_model_id", rule_model_id ? json(*rule_model_id) : json(nullptr)},
            {"plan", [&] {
                auto value = plan.toJson();
                value.erase("decision_digest");
                return value;
            }()}
        };
        plan.decision_digest = sha256(digest_input.dump());
        return {true, ModelSelectionReasonCode::Selected,
                "selected pinned candidate after capability and budget validation", plan};
    } catch (const ModelContractError& error) {
        return reject(ModelContractErrorCode::DigestMismatch == error.code()
                          ? ModelSelectionReasonCode::DigestMismatch
                          : ModelSelectionReasonCode::Unsupported,
                      error.what());
    }
}

} // namespace themis::llm
