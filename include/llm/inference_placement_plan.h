#pragma once

/**
 * @file inference_placement_plan.h
 * @brief Deterministic phase-1 selection and placement-plan contracts.
 */

#include "llm/model_selection_profile.h"

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace themis::llm {

/// Exact currently available capacity for one accelerator device.
struct ModelHostDevice {
    std::string name;
    std::string backend;
    std::uint64_t available_vram_bytes = 0;
};

/// Host inventory generation used as an exact decision input. Values describe
/// currently available, not nominal, capacity.
struct ModelHostInventory {
    static constexpr std::uint32_t kSchemaVersion = 1;

    std::uint32_t schema_version = kSchemaVersion;
    std::uint64_t generation = 0;
    std::uint64_t available_ram_bytes = 0;
    std::uint64_t available_vram_bytes = 0;
    std::uint64_t disk_io_budget_bytes = 0;
    std::vector<std::string> available_backends;
    std::vector<std::string> devices;
    std::vector<ModelHostDevice> device_capacity;

    /// @return Canonical JSON suitable for deterministic decision hashing.
    [[nodiscard]] nlohmann::json toJson() const;
};

enum class ModelSelectionReasonCode {
    Selected,
    MissingTaskProfile,
    NoCandidate,
    CandidateNotRegistered,
    Unsupported,
    PlacementInfeasible,
    UnsupportedLocality,
    UnsupportedLicense,
    DigestMismatch,
    QualityBelowThreshold,
    MissingLatencyEvidence,
    ModelUnavailable
};

enum class InferenceKvPlacementReasonCode {
    Unspecified,
    ExactGpu,
    ExplicitHost,
    AuthorizedHostFallback
};

[[nodiscard]] const char* toString(InferenceKvPlacementReasonCode reason);

/// Contract-level KV residency policy. This is deliberately independent from
/// the planner request type so frozen placement consumers need not depend on a
/// planner implementation.
enum class RuntimeKvResidencyPolicy {
    GpuOnly,
    HostOnly,
    PreferGpuWithHostIfInfeasible
};

[[nodiscard]] const char* toString(RuntimeKvResidencyPolicy policy);

/**
 * @brief Exact reservation of one accelerator for one runtime.
 *
 * Every device may occur at most once in a plan. Byte fields are independent
 * categories and must not be folded into one another.
 */
struct RuntimeDeviceReservation {
    std::string device;
    std::string backend;
    std::uint32_t gpu_layers = 0;
    std::uint64_t model_bytes = 0;
    std::uint64_t context_bytes = 0;
    std::uint64_t compute_bytes = 0;
    std::uint64_t adapter_bytes = 0;
};

/// One exact, serializable decision. Phase 1 does not alter execution residency;
/// zero layer/device reservations are authoritative only for selection and
/// must be replaced by Phase 2's planner before model loading.
struct InferencePlacementPlan {
    std::uint32_t schema_version = 1;
    /// Stable identity of the runtime slot for which this plan is authoritative.
    std::string runtime_slot_id;
    std::string profile_id;
    std::string model_id;
    std::string artifact_sha256;
    std::string quantization;
    std::string quantization_digest;
    std::string placement_profile = "selection-only";
    std::uint64_t host_inventory_generation = 0;
    /// SHA-256 of the canonical request inputs that affect model loading.
    std::string request_fingerprint;
    std::string effective_backend;
    std::vector<std::string> effective_devices;
    std::map<std::string, std::uint32_t> gpu_layers_per_device;
    std::uint64_t cpu_resident_bytes = 0;
    /// Mapped host model bytes. These may be paged and are not reserved RAM.
    std::uint64_t mmap_resident_bytes = 0;
    /// Mapped or explicitly loaded host model bytes required to remain resident.
    std::uint64_t mlock_resident_bytes = 0;
    std::string kv_cache_precision = "unspecified";
    std::string kv_residency = "unspecified";
    bool offload_kqv = false;
    InferenceKvPlacementReasonCode kv_placement_reason =
        InferenceKvPlacementReasonCode::Unspecified;
    bool kv_host_fallback_used = false;
    std::uint64_t maximum_kv_tokens = 0;
    std::uint64_t maximum_kv_bytes = 0;
    std::uint64_t kv_bytes_host = 0;
    std::map<std::string, std::uint64_t> kv_bytes_per_device;
    std::uint64_t runtime_compute_buffer_bytes = 0;
    std::uint64_t compute_bytes_host = 0;
    std::uint64_t safety_reserve_bytes = 0;
    std::uint64_t artifact_file_bytes = 0;
    std::uint64_t gguf_tensor_bytes = 0;
    std::uint64_t model_resident_ram_bytes = 0;
    std::map<std::string, std::uint64_t> model_bytes_per_device;
    std::map<std::string, std::uint64_t> compute_bytes_per_device;
    /// Canonical per-device runtime reservations. Resource accounting consumers
    /// must use this list once, not in addition to the legacy aggregate maps.
    std::vector<RuntimeDeviceReservation> device_reservations;
    RuntimeKvResidencyPolicy kv_residency_policy =
        RuntimeKvResidencyPolicy::GpuOnly;
    /// Exact LoRA bytes, distributed across `device_reservations` and this plan's
    /// host-side accounting as appropriate for the pinned runtime.
    std::uint64_t adapter_bytes = 0;
    std::uint64_t draft_resident_bytes = 0;
    std::uint64_t lookup_table_bytes = 0;
    std::uint64_t moe_resident_bytes = 0;
    std::uint32_t resident_moe_experts = 0;
    std::string moe_offload_tier = "none";
    std::uint64_t moe_cache_size_bytes = 0;
    float moe_cache_cpu_share = 0.0F;
    std::string attention;
    std::string draft_strategy;
    std::uint64_t expected_model_file_io_bytes = 0;
    std::uint64_t expected_page_io_bytes = 0;
    std::string admission_reason = "selection-only; execution placement is not yet authorized";
    ModelSelectionReasonCode reason_code = ModelSelectionReasonCode::Selected;
    std::string decision_digest;
    /// Primary profile identifier when an explicitly named fallback was used.
    std::string fallback_from_profile_id;
    /// Typed primary failure that authorized the named fallback.
    std::string fallback_reason;

    /// @return Canonical JSON. `decision_digest` is included when non-empty.
    [[nodiscard]] nlohmann::json toJson() const;
};

struct ModelSelectionDecision {
    bool selected = false;
    ModelSelectionReasonCode reason_code = ModelSelectionReasonCode::Unsupported;
    std::string reason;
    std::optional<InferencePlacementPlan> plan;
    std::string attempted_fallback_profile_id;
    std::string fallback_reason;
};

/// Exception preserving a typed fail-closed selection outcome at runtime.
class ModelSelectionFailure : public std::runtime_error {
public:
    explicit ModelSelectionFailure(ModelSelectionReasonCode code, std::string reason)
        : std::runtime_error(std::move(reason)), code_(code) {}

    [[nodiscard]] ModelSelectionReasonCode code() const noexcept { return code_; }

private:
    ModelSelectionReasonCode code_;
};

/**
 * @brief Pure deterministic capability selection policy.
 *
 * No missing or incompatible candidate is replaced with a fallback. A failed
 * rule target is returned as the failure reason rather than skipping to another
 * model. Catalog rank and model name are not policy inputs.
 */
class ModelSelectionPolicy {
public:
    /**
     * @brief Validate and select exactly one compatible pinned candidate.
     * @param profile Pinned task, policy, latency and resource constraints.
     * @param inventory Available host resources and their generation.
     * @param candidates Validated registered capability manifests.
     * @param rule_model_id Optional matched rule candidate constraint.
     * @return Selected plan with digest, or an explicit typed failure.
     * @note No candidate, profile fallback, backend or resource fallback is attempted.
     */
    [[nodiscard]] static ModelSelectionDecision select(
        const ModelSelectionProfile& profile,
        const ModelHostInventory& inventory,
        const std::vector<ModelCapabilityManifest>& candidates,
        const std::optional<std::string>& rule_model_id = std::nullopt);
};

/// @return Stable uppercase machine-readable spelling of a selection reason.
[[nodiscard]] const char* toString(ModelSelectionReasonCode reason);

} // namespace themis::llm
