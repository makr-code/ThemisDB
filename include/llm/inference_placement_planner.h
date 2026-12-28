#pragma once

/**
 * @file inference_placement_planner.h
 * @brief Exact llama.cpp no-allocation inference placement contracts.
 */

#include "llm/inference_placement_plan.h"

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace themis::llm {

/// The only placement profiles accepted by the planner. Profiles are never
/// tried implicitly as fallbacks.
enum class InferencePlacementProfile {
    Exact,
    Preferred,
    ReducedContext,
    CpuDominant
};

/// Explicit authorization for the exact location of the KV cache.
enum class InferenceKvResidency {
    GpuOnly,
    HostOnly,
    PreferGpuWithHostIfInfeasible
};

/// Typed planner failure categories.
enum class InferencePlacementErrorCode {
    InvalidRequest,
    UnsupportedCapability,
    ArtifactIoFailure,
    ArtifactDigestMismatch,
    BackendUnavailable,
    PlacementInfeasible,
    ArithmeticOverflow,
    LlamaMetadataFailure
};

/// Exception for fail-closed exact placement failures.
class InferencePlacementError : public std::runtime_error {
public:
    InferencePlacementError(InferencePlacementErrorCode code, std::string reason);

    [[nodiscard]] InferencePlacementErrorCode code() const noexcept;

private:
    InferencePlacementErrorCode code_;
};

/// Exact layer and device request. Layer counts must be supplied for Exact.
struct InferenceDevicePlacement {
    std::string device;
    std::string backend;
    std::uint32_t gpu_layers = 0;
};

/**
 * @brief Inputs to one exact, deterministic placement measurement.
 *
 * The planner hashes the complete GGUF artifact, reads its tensor byte sizes,
 * and asks the pinned llama.cpp implementation to simulate the requested
 * model/context allocation without allocating model weights.
 */
struct InferencePlacementRequest {
    std::uint32_t schema_version = 1;
    std::string profile_id;
    std::string model_id;
    std::string artifact_sha256;
    std::filesystem::path gguf_path;
    std::string quantization;
    std::string attention;
    std::string draft_strategy = "none";
    InferencePlacementProfile placement_profile = InferencePlacementProfile::Exact;
    ModelHostInventory host;
    std::uint32_t context_tokens = 0;
    std::uint32_t output_tokens = 0;
    std::uint32_t batch_size = 1;
    std::uint32_t sequence_count = 1;
    std::uint32_t reduced_context_tokens = 0;
    std::uint64_t safety_reserve_bytes = 0;
    std::uint64_t draft_model_bytes = 0;
    std::uint64_t lookup_table_bytes = 0;
    /// @deprecated Deterministic expert residency is not exposed by the
    /// pinned backend. Non-zero values are rejected as UNSUPPORTED.
    std::uint64_t moe_resident_bytes = 0;
    /// @deprecated Deterministic expert residency is not exposed by the
    /// pinned backend. Non-zero values are rejected as UNSUPPORTED.
    std::uint32_t resident_moe_experts = 0;
    /// Bounded native llama.cpp expert cache size. Zero disables the cache.
    std::uint64_t moe_cache_size_bytes = 0;
    /// Fraction of cache misses computed on the CPU; must be in [0, 1].
    float moe_cache_cpu_share = 0.0F;
    /// Requested backend-native model-defined loop count. Non-zero remains
    /// UNSUPPORTED until the pinned backend exposes a verifiable control.
    std::uint32_t layer_loop_count = 0;
    std::string kv_cache_precision = "f16";
    /// GPU_ONLY is never downgraded. HOST_ONLY is explicit. PREFER_GPU_WITH...
    /// authorizes one exact host fallback only after measured GPU infeasibility.
    InferenceKvResidency kv_residency =
        InferenceKvResidency::GpuOnly;
    std::vector<InferenceDevicePlacement> devices;
    bool use_mmap = true;
    bool use_mlock = false;
};

/// Values to pass unchanged to the llama.cpp loading boundary.
struct InferenceLlamaParameters {
    std::int32_t n_gpu_layers = 0;
    std::vector<std::string> devices;
    std::vector<float> tensor_split;
    /// Pinned exact multi-device strategy. Layer splitting keeps per-device
    /// model, KV and compute observations attributable to one real device.
    std::string split_mode = "layer";
    bool use_mmap = false;
    bool use_mlock = false;
    std::uint32_t n_ctx = 0;
    std::uint32_t n_batch = 1;
    std::uint32_t n_ubatch = 1;
    std::uint32_t n_seq_max = 1;
    std::string kv_cache_precision;
    bool offload_kqv = false;
    bool flash_attention = false;
    bool load_mtp = false;
    std::uint64_t moe_cache_size_bytes = 0;
    float moe_cache_cpu_share = 0.0F;
};

/**
 * @brief Produces exact placement plans from the pinned llama.cpp backend.
 *
 * @thread_safety Concurrent calls are serialized around the pinned llama.cpp
 * model/context measurement.
 * @throws InferencePlacementError with a stable category on any mismatch.
 */
class InferencePlacementPlanner {
public:
    /**
     * @brief Measure the explicitly requested placement profile.
     * @param request Validated artifact, host and runtime request.
     * @return Exact placement plan; no alternate profile is attempted.
     */
    [[nodiscard]] static InferencePlacementPlan plan(
        const InferencePlacementRequest& request);

    /**
     * @brief Convert a successful plan to exact llama.cpp load settings.
     * @param plan A planner-produced plan with a Phase 2 decision digest.
     * @param request Original request that produced the plan.
     * @return Values suitable for a single model-load conversion boundary.
     * @throws InferencePlacementError if the plan/request identity differs or
     * any canonical load-affecting request field has changed.
     */
    [[nodiscard]] static InferenceLlamaParameters toLlamaParameters(
        const InferencePlacementPlan& plan,
        const InferencePlacementRequest& request);
};

/// @return Stable uppercase spelling for diagnostics and transport mapping.
[[nodiscard]] const char* toString(InferencePlacementErrorCode code);

/// @return Stable lowercase profile spelling used in placement digests.
[[nodiscard]] const char* toString(InferencePlacementProfile profile);

/// @return Stable lowercase KV residency spelling for config and digests.
[[nodiscard]] const char* toString(InferenceKvResidency residency);

} // namespace themis::llm
