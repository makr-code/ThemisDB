/**
 * @file runtime_slot.cpp
 * @brief Validation and deterministic digest logic for runtime-slot contracts.
 */

#include "llm/runtime_slot.h"

#include <openssl/evp.h>

#include <algorithm>
#include <iomanip>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace themis::llm {
namespace {

[[nodiscard]] bool validSha256(std::string_view value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](const char ch) {
            return (ch >= '0' && ch <= '9') ||
                   (ch >= 'a' && ch <= 'f');
        });
}

[[nodiscard]] std::string sha256Text(std::string_view input) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned int digest_size = 0;
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), input.data(), input.size()) != 1 ||
        EVP_DigestFinal_ex(context.get(), digest, &digest_size) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("unable to compute runtime-slot SHA-256");
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (unsigned int index = 0; index < digest_size; ++index) {
        output << std::setw(2) << static_cast<unsigned int>(digest[index]);
    }
    return output.str();
}

[[nodiscard]] bool checkedAdd(std::uint64_t left, std::uint64_t right,
                              std::uint64_t& output) noexcept {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) return false;
    output = left + right;
    return true;
}

[[nodiscard]] RuntimeSlotValidation reject(RuntimeSlotErrorCode code,
                                           std::string detail) {
    return {code, std::move(detail)};
}

[[nodiscard]] InferenceKvPlacementReasonCode parseKvPlacementReason(
    const std::string& value) {
    if (value == "unspecified") return InferenceKvPlacementReasonCode::Unspecified;
    if (value == "exact-gpu") return InferenceKvPlacementReasonCode::ExactGpu;
    if (value == "explicit-host") return InferenceKvPlacementReasonCode::ExplicitHost;
    if (value == "authorized-host-fallback") {
        return InferenceKvPlacementReasonCode::AuthorizedHostFallback;
    }
    throw std::invalid_argument("invalid KV placement reason in runtime slot");
}

[[nodiscard]] RuntimeKvResidencyPolicy parseKvResidencyPolicy(
    const std::string& value) {
    if (value == "gpu-only") return RuntimeKvResidencyPolicy::GpuOnly;
    if (value == "host-only") return RuntimeKvResidencyPolicy::HostOnly;
    if (value == "prefer-gpu-with-host-if-infeasible") {
        return RuntimeKvResidencyPolicy::PreferGpuWithHostIfInfeasible;
    }
    throw std::invalid_argument("invalid KV residency policy in runtime slot");
}

[[nodiscard]] ModelSelectionReasonCode parseSelectionReason(
    const std::string& value) {
    if (value == "SELECTED") return ModelSelectionReasonCode::Selected;
    throw std::invalid_argument(
        "runtime-slot placement reason must be SELECTED");
}

} // namespace

const char* toString(RuntimeSlotErrorCode code) {
    switch (code) {
        case RuntimeSlotErrorCode::None: return "NONE";
        case RuntimeSlotErrorCode::InvalidSchema: return "INVALID_SCHEMA";
        case RuntimeSlotErrorCode::InvalidIdentity: return "INVALID_IDENTITY";
        case RuntimeSlotErrorCode::DuplicateSlot: return "DUPLICATE_SLOT";
        case RuntimeSlotErrorCode::DuplicateDevice: return "DUPLICATE_DEVICE";
        case RuntimeSlotErrorCode::ReservationOverflow:
            return "RESERVATION_OVERFLOW";
        case RuntimeSlotErrorCode::DigestMismatch: return "DIGEST_MISMATCH";
        case RuntimeSlotErrorCode::SlotMismatch: return "SLOT_MISMATCH";
        case RuntimeSlotErrorCode::InvalidLoraBinding:
            return "INVALID_LORA_BINDING";
        case RuntimeSlotErrorCode::IncompatibleModelIdentity:
            return "INCOMPATIBLE_MODEL_IDENTITY";
        case RuntimeSlotErrorCode::ProviderUnavailable:
            return "PROVIDER_UNAVAILABLE";
    }
    return "INVALID_IDENTITY";
}

const char* toString(RuntimeSlotLifecycle lifecycle) {
    switch (lifecycle) {
        case RuntimeSlotLifecycle::Unregistered: return "unregistered";
        case RuntimeSlotLifecycle::Reserved: return "reserved";
        case RuntimeSlotLifecycle::Loading: return "loading";
        case RuntimeSlotLifecycle::Ready: return "ready";
        case RuntimeSlotLifecycle::Draining: return "draining";
        case RuntimeSlotLifecycle::Failed: return "failed";
        case RuntimeSlotLifecycle::Unloaded: return "unloaded";
    }
    return "unregistered";
}

nlohmann::json RuntimeSlotIdentity::toJson() const {
    return {
        {"schema_version", schema_version},
        {"runtime_slot_id", runtime_slot_id},
        {"model_id", model_id},
        {"artifact_sha256", artifact_sha256},
        {"quantization_digest", quantization_digest},
        {"placement_decision_digest", placement_decision_digest}
    };
}

nlohmann::json RuntimeLoRABindingIdentity::toJson() const {
    return {
        {"adapter_id", adapter_id},
        {"artifact_sha256", artifact_sha256},
        {"runtime_slot_id", runtime_slot_id},
        {"base_model_id", base_model_id},
        {"base_model_sha256", base_model_sha256},
        {"adapter_bytes", adapter_bytes}
    };
}

nlohmann::json RuntimeSlotConfig::toJson(const bool include_digest) const {
    nlohmann::json bindings = nlohmann::json::array();
    for (const auto& binding : lora_bindings) bindings.push_back(binding.toJson());
    auto result = nlohmann::json{
        {"schema_version", schema_version},
        {"identity", identity.toJson()},
        {"runtime_backend", runtime_backend},
        {"placement", placement.toJson()},
        {"lora_bindings", std::move(bindings)}
    };
    if (include_digest) result["runtime_slot_digest"] = runtime_slot_digest;
    return result;
}

nlohmann::json RuntimeSlotStatus::toJson() const {
    return {
        {"schema_version", schema_version},
        {"runtime_slot_id", runtime_slot_id},
        {"lifecycle", toString(lifecycle)},
        {"reservation_id", reservation_id},
        {"placement_decision_digest", placement_decision_digest},
        {"error_code", toString(error_code)},
        {"error_detail", error_detail}
    };
}

std::string runtimeSlotDigest(const RuntimeSlotConfig& config) {
    return sha256Text(config.toJson(false).dump());
}

ModelHostInventory modelHostInventoryFromJson(const nlohmann::json& value) {
    ModelHostInventory result;
    result.schema_version = value.at("schema_version").get<std::uint32_t>();
    result.generation = value.at("generation").get<std::uint64_t>();
    result.available_ram_bytes =
        value.at("available_ram_bytes").get<std::uint64_t>();
    result.available_vram_bytes =
        value.at("available_vram_bytes").get<std::uint64_t>();
    result.disk_io_budget_bytes =
        value.at("disk_io_budget_bytes").get<std::uint64_t>();
    result.available_backends =
        value.at("available_backends").get<std::vector<std::string>>();
    result.devices = value.at("devices").get<std::vector<std::string>>();
    for (const auto& raw : value.at("device_capacity")) {
        result.device_capacity.push_back({
            raw.at("name").get<std::string>(),
            raw.at("backend").get<std::string>(),
            raw.at("available_vram_bytes").get<std::uint64_t>()});
    }
    if (result.schema_version != ModelHostInventory::kSchemaVersion ||
        result.generation == 0 || result.available_ram_bytes == 0 ||
        result.available_backends.empty()) {
        throw std::invalid_argument("host inventory is incomplete");
    }
    return result;
}

RuntimeSlotConfig runtimeSlotConfigFromJson(const nlohmann::json& value) {
    RuntimeSlotConfig result;
    result.schema_version = value.at("schema_version").get<std::uint32_t>();
    const auto& identity = value.at("identity");
    result.identity.schema_version =
        identity.at("schema_version").get<std::uint32_t>();
    result.identity.runtime_slot_id =
        identity.at("runtime_slot_id").get<std::string>();
    result.identity.model_id = identity.at("model_id").get<std::string>();
    result.identity.artifact_sha256 =
        identity.at("artifact_sha256").get<std::string>();
    result.identity.quantization_digest =
        identity.at("quantization_digest").get<std::string>();
    result.identity.placement_decision_digest =
        identity.at("placement_decision_digest").get<std::string>();
    result.runtime_backend = value.at("runtime_backend").get<std::string>();

    const auto& raw = value.at("placement");
    auto& plan = result.placement;
    plan.schema_version = raw.at("schema_version").get<std::uint32_t>();
    plan.runtime_slot_id = raw.at("runtime_slot_id").get<std::string>();
    plan.profile_id = raw.at("profile_id").get<std::string>();
    plan.model_id = raw.at("model_id").get<std::string>();
    plan.artifact_sha256 = raw.at("artifact_sha256").get<std::string>();
    plan.quantization = raw.at("quantization").get<std::string>();
    plan.quantization_digest =
        raw.at("quantization_digest").get<std::string>();
    plan.placement_profile = raw.at("placement_profile").get<std::string>();
    plan.host_inventory_generation =
        raw.at("host_inventory_generation").get<std::uint64_t>();
    plan.request_fingerprint = raw.value("request_fingerprint", std::string{});
    plan.effective_backend = raw.at("effective_backend").get<std::string>();
    plan.effective_devices =
        raw.at("effective_devices").get<std::vector<std::string>>();
    plan.gpu_layers_per_device =
        raw.at("gpu_layers_per_device").get<std::map<std::string, std::uint32_t>>();
    plan.cpu_resident_bytes =
        raw.at("cpu_resident_bytes").get<std::uint64_t>();
    plan.mmap_resident_bytes =
        raw.at("mmap_resident_bytes").get<std::uint64_t>();
    plan.mlock_resident_bytes =
        raw.at("mlock_resident_bytes").get<std::uint64_t>();
    plan.kv_cache_precision = raw.at("kv_cache_precision").get<std::string>();
    plan.kv_residency = raw.at("kv_residency").get<std::string>();
    plan.offload_kqv = raw.at("offload_kqv").get<bool>();
    plan.kv_placement_reason =
        parseKvPlacementReason(raw.at("kv_placement_reason").get<std::string>());
    plan.kv_host_fallback_used =
        raw.at("kv_host_fallback_used").get<bool>();
    plan.maximum_kv_tokens =
        raw.at("maximum_kv_tokens").get<std::uint64_t>();
    plan.maximum_kv_bytes =
        raw.at("maximum_kv_bytes").get<std::uint64_t>();
    plan.kv_bytes_host = raw.at("kv_bytes_host").get<std::uint64_t>();
    plan.kv_bytes_per_device =
        raw.at("kv_bytes_per_device").get<std::map<std::string, std::uint64_t>>();
    plan.runtime_compute_buffer_bytes =
        raw.at("runtime_compute_buffer_bytes").get<std::uint64_t>();
    plan.compute_bytes_host =
        raw.at("compute_bytes_host").get<std::uint64_t>();
    plan.safety_reserve_bytes =
        raw.at("safety_reserve_bytes").get<std::uint64_t>();
    plan.artifact_file_bytes =
        raw.at("artifact_file_bytes").get<std::uint64_t>();
    plan.gguf_tensor_bytes =
        raw.at("gguf_tensor_bytes").get<std::uint64_t>();
    plan.model_resident_ram_bytes =
        raw.at("model_resident_ram_bytes").get<std::uint64_t>();
    plan.model_bytes_per_device =
        raw.at("model_bytes_per_device").get<std::map<std::string, std::uint64_t>>();
    plan.compute_bytes_per_device =
        raw.at("compute_bytes_per_device").get<std::map<std::string, std::uint64_t>>();
    for (const auto& reservation : raw.at("device_reservations")) {
        plan.device_reservations.push_back({
            reservation.at("device").get<std::string>(),
            reservation.at("backend").get<std::string>(),
            reservation.at("gpu_layers").get<std::uint32_t>(),
            reservation.at("model_bytes").get<std::uint64_t>(),
            reservation.at("context_bytes").get<std::uint64_t>(),
            reservation.at("compute_bytes").get<std::uint64_t>(),
            reservation.at("adapter_bytes").get<std::uint64_t>()});
    }
    plan.kv_residency_policy =
        parseKvResidencyPolicy(raw.at("kv_residency_policy").get<std::string>());
    plan.adapter_bytes = raw.at("adapter_bytes").get<std::uint64_t>();
    plan.draft_resident_bytes =
        raw.at("draft_resident_bytes").get<std::uint64_t>();
    plan.lookup_table_bytes =
        raw.at("lookup_table_bytes").get<std::uint64_t>();
    plan.moe_resident_bytes =
        raw.at("moe_resident_bytes").get<std::uint64_t>();
    plan.resident_moe_experts =
        raw.at("resident_moe_experts").get<std::uint32_t>();
    plan.moe_offload_tier = raw.at("moe_offload_tier").get<std::string>();
    plan.moe_cache_size_bytes =
        raw.at("moe_cache_size_bytes").get<std::uint64_t>();
    plan.moe_cache_cpu_share =
        raw.at("moe_cache_cpu_share").get<float>();
    plan.attention = raw.at("attention").get<std::string>();
    plan.draft_strategy = raw.at("draft_strategy").get<std::string>();
    plan.expected_model_file_io_bytes =
        raw.at("expected_model_file_io_bytes").get<std::uint64_t>();
    plan.expected_page_io_bytes =
        raw.at("expected_page_io_bytes").get<std::uint64_t>();
    plan.admission_reason = raw.at("admission_reason").get<std::string>();
    plan.reason_code =
        parseSelectionReason(raw.at("reason_code").get<std::string>());
    plan.decision_digest = raw.at("decision_digest").get<std::string>();
    plan.fallback_from_profile_id =
        raw.at("fallback_from_profile_id").get<std::string>();
    plan.fallback_reason = raw.at("fallback_reason").get<std::string>();

    for (const auto& raw_binding : value.at("lora_bindings")) {
        result.lora_bindings.push_back({
            raw_binding.at("adapter_id").get<std::string>(),
            raw_binding.at("artifact_sha256").get<std::string>(),
            raw_binding.at("runtime_slot_id").get<std::string>(),
            raw_binding.at("base_model_id").get<std::string>(),
            raw_binding.at("base_model_sha256").get<std::string>(),
            raw_binding.at("adapter_bytes").get<std::uint64_t>()});
    }
    result.runtime_slot_digest =
        value.at("runtime_slot_digest").get<std::string>();
    const auto validation = validateRuntimeSlot(result);
    if (!validation.ok()) {
        throw std::invalid_argument("invalid runtime slot: " + validation.detail);
    }
    return result;
}

RuntimeSlotValidation validateRuntimeSlot(const RuntimeSlotConfig& config) {
    if (config.schema_version != RuntimeSlotConfig::kSchemaVersion ||
        config.identity.schema_version != RuntimeSlotIdentity::kSchemaVersion) {
        return reject(RuntimeSlotErrorCode::InvalidSchema,
                      "runtime-slot contract schema version is unsupported");
    }
    const auto& identity = config.identity;
    const auto& plan = config.placement;
    if (identity.runtime_slot_id.empty() || identity.model_id.empty() ||
        !validSha256(identity.artifact_sha256) ||
        !validSha256(identity.quantization_digest) ||
        !validSha256(identity.placement_decision_digest) ||
        config.runtime_backend.empty()) {
        return reject(RuntimeSlotErrorCode::InvalidIdentity,
                      "runtime slot, model and digest identities must be complete");
    }
    if (plan.runtime_slot_id != identity.runtime_slot_id) {
        return reject(RuntimeSlotErrorCode::SlotMismatch,
                      "placement is bound to a different runtime slot");
    }
    if (plan.schema_version != 4 ||
        plan.model_id != identity.model_id ||
        plan.artifact_sha256 != identity.artifact_sha256 ||
        plan.decision_digest != identity.placement_decision_digest ||
        plan.quantization_digest != identity.quantization_digest) {
        return reject(RuntimeSlotErrorCode::IncompatibleModelIdentity,
                      "placement and runtime model identities are incompatible");
    }
    if (!config.runtime_backend.empty() &&
        config.runtime_backend != plan.effective_backend) {
        return reject(RuntimeSlotErrorCode::IncompatibleModelIdentity,
                      "runtime backend does not match the pinned placement");
    }
    if (runtimeSlotDigest(config) != config.runtime_slot_digest) {
        return reject(RuntimeSlotErrorCode::DigestMismatch,
                      "runtime-slot digest does not match its canonical identity");
    }

    std::set<std::string> devices;
    std::uint64_t adapter_bytes = 0;
    for (const auto& reservation : plan.device_reservations) {
        if (reservation.device.empty() || reservation.backend.empty()) {
            return reject(RuntimeSlotErrorCode::InvalidIdentity,
                          "runtime device reservation identity is incomplete");
        }
        if (!devices.insert(reservation.device).second) {
            return reject(RuntimeSlotErrorCode::DuplicateDevice,
                          "runtime device occurs more than once in a placement");
        }
        if (!checkedAdd(adapter_bytes, reservation.adapter_bytes,
                        adapter_bytes)) {
            return reject(RuntimeSlotErrorCode::ReservationOverflow,
                          "runtime device adapter-byte arithmetic overflow");
        }
        std::uint64_t total = 0;
        if (!checkedAdd(reservation.model_bytes, reservation.context_bytes,
                        total) ||
            !checkedAdd(total, reservation.compute_bytes, total) ||
            !checkedAdd(total, reservation.adapter_bytes, total)) {
            return reject(RuntimeSlotErrorCode::ReservationOverflow,
                          "runtime device reservation arithmetic overflow");
        }
    }
    if (adapter_bytes != plan.adapter_bytes) {
        return reject(RuntimeSlotErrorCode::InvalidLoraBinding,
                      "placement adapter bytes must equal per-device adapter bytes");
    }

    std::set<std::string> adapters;
    std::uint64_t bound_adapter_bytes = 0;
    for (const auto& binding : config.lora_bindings) {
        if (binding.adapter_id.empty() || !validSha256(binding.artifact_sha256) ||
            !validSha256(binding.base_model_sha256) ||
            binding.adapter_bytes == 0) {
            return reject(RuntimeSlotErrorCode::InvalidLoraBinding,
                          "LoRA binding identity and byte size must be complete");
        }
        if (!adapters.insert(binding.adapter_id).second ||
            binding.runtime_slot_id != identity.runtime_slot_id) {
            return reject(RuntimeSlotErrorCode::InvalidLoraBinding,
                          "LoRA binding is duplicate or bound to another runtime slot");
        }
        if (binding.base_model_id != identity.model_id ||
            binding.base_model_sha256 != identity.artifact_sha256) {
            return reject(RuntimeSlotErrorCode::IncompatibleModelIdentity,
                          "LoRA binding targets an incompatible base model");
        }
        if (!checkedAdd(bound_adapter_bytes, binding.adapter_bytes,
                        bound_adapter_bytes)) {
            return reject(RuntimeSlotErrorCode::ReservationOverflow,
                          "LoRA binding byte arithmetic overflow");
        }
    }
    if (bound_adapter_bytes != plan.adapter_bytes) {
        return reject(RuntimeSlotErrorCode::InvalidLoraBinding,
                      "LoRA bindings must equal the exact planned adapter bytes");
    }
    return {};
}

RuntimeSlotValidation validateRuntimeSlots(
    const std::vector<RuntimeSlotConfig>& configs) {
    std::set<std::string> slots;
    for (const auto& config : configs) {
        if (!slots.insert(config.identity.runtime_slot_id).second) {
            return reject(RuntimeSlotErrorCode::DuplicateSlot,
                          "runtime slot identity occurs more than once");
        }
        const auto result = validateRuntimeSlot(config);
        if (!result.ok()) return result;
    }
    return {};
}

RuntimeSlotOutcome<ModelLeaseRequest> runtimeModelLeaseRequest(
    const RuntimeSlotConfig& config) {
    const auto validation = validateRuntimeSlot(config);
    if (!validation.ok()) {
        return RuntimeSlotOutcome<ModelLeaseRequest>::failure(
            validation.code, validation.detail);
    }
    try {
        return RuntimeSlotOutcome<ModelLeaseRequest>::success(
            ModelLeaseRegistry::forModelLoad(
                config.placement, "runtime-slot:" + config.identity.runtime_slot_id));
    } catch (const ModelLeaseError& error) {
        return RuntimeSlotOutcome<ModelLeaseRequest>::failure(
            error.code() == ModelLeaseErrorCode::ReservationOverflow
                ? RuntimeSlotErrorCode::ReservationOverflow
                : RuntimeSlotErrorCode::InvalidIdentity,
            error.what());
    }
}

} // namespace themis::llm

