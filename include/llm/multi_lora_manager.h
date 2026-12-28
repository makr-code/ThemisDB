/**
 * @file multi_lora_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 96/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include "llm/llm_plugin_interface.h"
#include "llm/lora_security_validator.h"
#include "llm/llama_lora_adapter.h"
#include "llm/runtime_slot.h"

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <atomic>
#include <condition_variable>

#include <nlohmann/json.hpp>

struct llama_context;
struct llama_model;
struct llama_adapter_lora;

namespace themis {
namespace llm {

using json = nlohmann::json;

enum class MultiGPUStrategy {
    NONE = 0,           // Single GPU (default)
    ROUND_ROBIN = 1,    // Distribute LoRAs evenly across GPUs
    DATA_PARALLEL = 2,  // Replicate adapter on all GPUs
    MODEL_PARALLEL = 3  // Split large adapter across GPUs
};

enum class GPUPlacement {
    SINGLE_GPU = 0,     // LoRA on single GPU
    MULTI_GPU = 1       // LoRA spans multiple GPUs
};

struct MultiGPUConfig {
    bool enabled = false;
    std::vector<int> devices;                    // GPU device IDs to use (e.g., {0, 1, 2, 3})
    MultiGPUStrategy strategy = MultiGPUStrategy::ROUND_ROBIN;
    bool enable_peer_transfer = false;           // GPUDirect P2P
    // FIND-015: Use named constant for default max VRAM per GPU
    static constexpr size_t DEFAULT_MAX_VRAM_PER_GPU_MB = 24 * 1024;  // 24GB default
    size_t max_vram_per_gpu_mb = DEFAULT_MAX_VRAM_PER_GPU_MB;         // Max VRAM per GPU
    
    // Load balancing
    bool enable_load_balancing = true;
    float load_balance_threshold = 0.8f;         // Rebalance when GPU usage > 80%
    
    // Fault tolerance
    bool enable_fault_tolerance = true;
    int health_check_interval_sec = 30;
};

enum class QuantizationMode {
    NONE = 0,    // No quantization (FP32/FP16)
    INT8 = 1,    // 8-bit integer quantization (4× compression)
    INT4 = 2     // 4-bit integer quantization (8× compression)
};

struct LoRAQuantizationConfig {
    bool enabled = false;
    QuantizationMode mode = QuantizationMode::INT8;
    
    // Calibration parameters
    int calibration_samples = 100;       // Number of samples for scale calibration
    
    // Quantization strategy
    bool per_channel = true;             // Per-channel vs per-tensor scaling
    int group_size = 128;                // For INT4 grouping (0 = per-channel)
};

struct QuantizationStats {
    /**
     * @brief Quantization Stats.
     * @return Return value.
     */
    virtual ~QuantizationStats() = default;
    std::string lora_id;
    QuantizationMode mode = QuantizationMode::NONE;
    
    size_t original_bytes = 0;           // Original FP32 size
    size_t quantized_bytes = 0;          // Quantized size
    float compression_ratio = 1.0f;      // original_bytes / quantized_bytes
    
    float quantization_time_ms = 0.0f;   // Time to quantize
    float calibration_time_ms = 0.0f;    // Time for calibration
    
    // Per-channel statistics
    size_t num_channels = 0;
    float min_scale = 0.0f;              // Minimum scale factor
    float max_scale = 0.0f;              // Maximum scale factor
    float avg_scale = 0.0f;              // Average scale factor
};

enum class FusionStrategy {
    STATIC = 0,        // Fixed weights, cached permanently
    DYNAMIC = 1,       // Runtime adjustable weights
    SCHEDULED = 2      // Time-varying weights (A/B testing, smooth transitions)
};

enum class SchedulingStrategy {
    LINEAR = 0,        // Linear interpolation between weights
    EXPONENTIAL = 1,   // Exponential decay/growth between weights
    STEP_WISE = 2,     // Step-wise discrete transitions
    CUSTOM = 3         // User-defined custom schedule function
};

struct AlphaSchedule {
    /**
     * @brief Alpha Schedule.
     * @return Return value.
     */
    virtual ~AlphaSchedule() = default;
    std::string schedule_id;
    FusionStrategy strategy = FusionStrategy::STATIC;
    SchedulingStrategy scheduling_strategy = SchedulingStrategy::LINEAR;
    
    // Static weights (for STATIC strategy)
    std::vector<float> static_weights;
    
    // Target weights (for SCHEDULED strategy transitions)
    std::vector<float> target_weights;
    
    // Dynamic scheduling parameters
    std::chrono::system_clock::time_point start_time;
    std::chrono::seconds transition_duration{0};  // For smooth transitions
    
    // Exponential scheduling parameters
    float exponential_base = 2.0f;  // Controls curve steepness (higher = faster/slower transition)
    bool exponential_decay = true;  // true for decay, false for growth
    
    // Step-wise scheduling parameters
    std::vector<double> step_times;         // Time points (seconds) for step transitions
    std::vector<std::vector<float>> step_weights;  // Weight vectors at each step
    
    // Function pointer for custom scheduling logic
    // Returns weights vector based on current time offset (seconds since start)
    using ScheduleFunc = std::function<std::vector<float>(double time_offset)>;
    ScheduleFunc schedule_func;
    
    // A/B testing parameters (for backward compatibility)
    float a_weight = 0.5f;  // Weight for adapter A in A/B test
    float b_weight = 0.5f;  // Weight for adapter B in A/B test
    
    // Performance tracking for adaptive scheduling
    size_t total_requests = 0;
    std::vector<double> performance_scores;  // Per-adapter performance
};

struct FusionConfig {
    FusionStrategy strategy = FusionStrategy::STATIC;
    std::vector<std::string> source_lora_ids;
    std::vector<float> weights;
    
    // Caching behavior
    bool enable_cache = true;
    std::chrono::seconds cache_ttl{3600};  // 1 hour default
    
    // Compatibility checks
    bool enforce_quantization_match = true;
    bool enforce_gpu_placement_match = false;
    bool enforce_rank_match = false;
    
    // Alpha scheduling (for DYNAMIC/SCHEDULED strategies)
    AlphaSchedule alpha_schedule;
};

struct FusionCacheEntry {
    /**
     * @brief Fusion Cache Entry.
     * @return Return value.
     */
    virtual ~FusionCacheEntry() = default;
    std::string fusion_id;
    std::vector<std::string> source_lora_ids;
    std::vector<float> weights;
    
    std::chrono::system_clock::time_point created_at;
    std::chrono::system_clock::time_point last_used;
    size_t use_count = 0;
    
    FusionStrategy strategy = FusionStrategy::STATIC;
    
    // Performance metrics
    double avg_inference_time_ms = 0.0;
    size_t inference_count = 0;
};

struct FusionMetrics {
    /**
     * @brief Fusion Metrics.
     * @return Return value.
     */
    virtual ~FusionMetrics() = default;
    std::string fusion_id;
    FusionStrategy strategy;
    
    size_t total_fusions = 0;
    size_t cache_hits = 0;
    size_t cache_misses = 0;
    size_t invalidations = 0;
    
    double avg_fusion_time_ms = 0.0;
    double avg_inference_time_ms = 0.0;
    
    // Per-strategy breakdown
    std::map<FusionStrategy, size_t> fusions_by_strategy;
    std::map<FusionStrategy, double> avg_time_by_strategy;
};

struct LoRASlot {
    /**
     * @brief Lo RASlot.
     * @return Return value.
     */
    virtual ~LoRASlot() = default;
    std::string lora_id;
    std::string path;
    std::string base_model_id;
    std::string runtime_slot_id;
    /// Registration-time file identity; empty for slots not loaded from a file.
    std::string artifact_canonical_path;
    std::string artifact_sha256;
    std::string runtime_base_model_sha256;
    std::uint64_t runtime_adapter_bytes = 0;
    bool requested_quantization = false;
    LoRAQuantizationConfig registration_quantization;
    GPUPlacement requested_placement = GPUPlacement::SINGLE_GPU;
    
    /// llama.cpp adapter handle. Owned by @ref bound_model (freed together with
    /// that model; never call the deprecated llama_adapter_lora_free()).  Valid only while
    /// bound_model / bound_model_generation identify the currently loaded model instance.
    llama_adapter_lora* adapter_handle = nullptr;
    llama_model* bound_model = nullptr;          ///< Model the handle was initialised with
    std::uint64_t bound_model_generation = 0;    ///< Load generation of bound_model (0 = unknown)
    /// Contexts whose active adapter set contains this adapter. Used to rebuild the set on
    /// removal/unload because llama_set_adapters_lora replaces the full context set.
    std::vector<llama_context*> applied_contexts;
    /// Scalar GGUF KV metadata (general.*, adapter.*, themis.*) read from the adapter file.
    json gguf_metadata = json::object();
    float scale = 1.0f;
    
    size_t vram_bytes = 0;
    size_t rank = 0;                    // LoRA rank (r)
    size_t alpha = 0;                   // LoRA alpha
    
    std::chrono::system_clock::time_point loaded_at;
    std::chrono::system_clock::time_point last_used;
    size_t use_count = 0;
    
    bool is_active = false;             // Currently applied to model
    bool keep_loaded = false;           // Pin in memory
    
    // Quantization support (v1.4.0)
    bool is_quantized = false;
    QuantizationMode quantization_mode = QuantizationMode::NONE;
    size_t original_vram_bytes = 0;     // Original size before quantization
    std::vector<float> scale_factors;   // Per-channel scale factors
    std::vector<uint8_t> quantized_weights;  // Quantized weight data
    
    // Multi-GPU support (v1.4.0)
    GPUPlacement gpu_placement = GPUPlacement::SINGLE_GPU;
    std::vector<int> assigned_gpus;     // GPU device IDs where this LoRA is loaded
    int primary_gpu = 0;                 // Primary GPU for single-GPU or coordinator for multi-GPU
    
    // Security and audit (v1.5.0)
    std::string tenant_id;               // Tenant identifier for isolation
    bool is_replicated = false;          // True if replicated across multiple nodes/GPUs for HA
};

class MultiLoRAManager {
public:
    struct Config {
        // Memory limits
        size_t max_lora_vram_mb = 2048;  // 2 GB for all LoRAs
        size_t max_lora_slots = 16;      // Max concurrent LoRAs
        
        // Trusted directory: LoRA files must reside under this path (F1-1/F1-2 fix).
        // Defaults to an empty string which disables the check (legacy behaviour);
        // production deployments must set this to the managed LoRA storage directory.
        std::string lora_base_dir;

        // Cache policy
        std::chrono::seconds lora_ttl{1800};  // 30 min TTL
        bool enable_lazy_load = true;
        
        // Batching (vLLM-style)
        bool enable_multi_lora_batch = false;  // Multiple LoRAs in one batch
        size_t max_loras_per_batch = 4;
        
        // Adapter fusion
        bool enable_adapter_fusion = false;    // Merge multiple LoRAs
        
        // Quantization (v1.4.0)
        LoRAQuantizationConfig quantization;
        
        // Multi-GPU support (v1.4.0)
        MultiGPUConfig multi_gpu;

        // Security validation (v1.20.0): when set, loadLoRAInternal() calls
        // validateMetadata() before any GGUF parse.  Optional: null disables
        // validation (legacy / test deployments).
        std::shared_ptr<LoRASecurityValidator> security_validator;
        bool enforce_security_validation = true;
    };
    
    /**
     * @brief Multi Lo RAManager.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit MultiLoRAManager(const Config& config);
    ~MultiLoRAManager();
    
    MultiLoRAManager(MultiLoRAManager&& other) noexcept;
    
    MultiLoRAManager& operator=(MultiLoRAManager&& other) noexcept;
    
    // Delete copy constructor and assignment (Rule of Five)
    // Resources are not copyable due to unique_ptr and thread ownership
    MultiLoRAManager(const MultiLoRAManager&) = delete;
    MultiLoRAManager& operator=(const MultiLoRAManager&) = delete;
    
    /**
     * @brief Set Quantization Config.
     * @param[in] config Input parameter.
     */
    void setQuantizationConfig(const LoRAQuantizationConfig& config);
    
    /**
     * @brief Get Quantization Config.
     * @return Return value.
     */
    LoRAQuantizationConfig getQuantizationConfig() const;
    
    /**
     * @brief Register a file-backed adapter or reuse an identical registration.
     * @param lora_id Adapter identifier.
     * @param lora_path Adapter file path, within the configured trusted directory.
     * @param base_model_id Base-model identifier associated with the adapter.
     * @param scale Finite adapter scale; compared exactly on a cache hit.
     * @return false on load failure or if the existing id has a different canonical
     *         path, file SHA-256, base-model id, scale, quantization request/configuration
     *         or placement.
     * @note File hashing occurs under the manager mutex. File contents and parent
     *       directories must remain immutable and trusted
     *       throughout registration, binding and use; hashing is not an atomic open
     *       or an authorization/provenance check. Calls are serialized by the manager.
     *       The default quantization decision and registration use the same locked
     *       configuration snapshot.
     */
    bool loadLoRA(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        float scale = 1.0f
    );

    /**
     * @brief Register an adapter with an exact immutable runtime-slot binding.
     *
     * File SHA-256 and byte size must match @p binding. Runtime bindings are
     * never inferred from GPU-placement or base-model metadata.
     */
    [[nodiscard]] bool loadLoRAForRuntimeSlot(
        const RuntimeLoRABindingIdentity& binding,
        const std::string& lora_path,
        bool quantize = false,
        float scale = 1.0f);
    
    /**
     * @brief Load an adapter into a non-admitted staging state.
     * @param lora_id Unique runtime adapter identifier.
     * @param lora_path Verified immutable adapter path.
     * @param base_model_id Exact base-model identity.
     * @param scale Adapter scale.
     * @return True when the adapter is loaded but still unavailable to
     *         `applyLoRA()`.
     * @note The load and staged marking occur under one manager lock.
     */
    [[nodiscard]] bool loadLoRAStaged(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        float scale = 1.0f);

    /**
     * @brief Atomically admit a staged adapter for request application.
     * @param lora_id Loaded staged adapter identifier.
     * @return True when the adapter exists and is admitted, including an
     *         already-admitted idempotent retry.
     */
    [[nodiscard]] bool admitLoRA(const std::string& lora_id);

    /**
     * @brief Discard a staged replacement and retain the active version.
     * @return True when a staged adapter was removed, otherwise false.
     */
    [[nodiscard]] bool discardStagedLoRA(const std::string& lora_id);

    /**
     * @brief Whether an exact adapter slot is staged and ready for admission.
     * @note Shared read only; does not reserve admission.
     */
    [[nodiscard]] bool isLoRAStaged(const std::string& lora_id) const;

    /**
     * @brief Atomically bind and apply one admitted adapter to a request context.
     * @param lora_id Registered adapter identifier.
     * @param model Base model that owns the context.
     * @param context Context receiving the adapter set.
     * @param identity Exact base-model generation identity.
     * @return True only after binding and attachment complete without an
     *         intervening staged admission.
     * @note This is the request-facing variant; callers must still detach with
     *       `removeLoRA()` before releasing the context.
     */
    [[nodiscard]] bool bindLoRAForContext(
        const std::string& lora_id,
        llama_model* model,
        llama_context* context,
        const lora_gguf::BaseModelIdentity& identity);

    /**
     * @brief Register with an explicit quantization request.
     * @param lora_id Adapter identifier.
     * @param lora_path Trusted adapter file path.
     * @param base_model_id Base-model identifier.
     * @param quantize Requested quantization, part of cache identity.
     * @param scale Finite adapter scale.
     * @return true on successful load or matching cache hit; false on failure or conflict.
     * @note The file immutability and synchronization requirements above apply.
     */
    bool loadLoRA(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        bool quantize,
        float scale = 1.0f
    );
    
    /**
     * @brief Register with explicit quantization and placement.
     * @param lora_id Adapter identifier.
     * @param lora_path Trusted adapter file path.
     * @param base_model_id Base-model identifier.
     * @param quantize Requested quantization.
     * @param placement Requested GPU placement, part of cache identity.
     * @param scale Finite adapter scale.
     * @return true on successful load or matching cache hit; false on failure or conflict.
     * @note The file immutability and synchronization requirements above apply.
     */
    bool loadLoRA(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        bool quantize,
        GPUPlacement placement,
        float scale = 1.0f
    );
    
    /**
     * @brief Bind a registered adapter to a loaded base model (runtime hot-load).
     *
     * Reads the adapter GGUF KV metadata, verifies compatibility with @p model
     * (adapter.type == "lora", general.architecture, and themis.base_model.gguf /
     * themis.base_model.sha256 when both sides are known), then calls
     * llama_adapter_lora_init(model, path).  Idempotent per (adapter, model instance):
     * returns true without re-loading when the slot is already bound to the same
     * @p model pointer and @p identity.generation.  When the model instance changed
     * the adapter is re-initialised only after all tracked contexts are detached.
     * Handles for the same (model instance, canonical path, SHA-256) are reused across
     * unload/reload of the adapter because llama.cpp releases adapter memory only with
     * the model.
     *
     * @param[in] lora_id  Registered adapter id.
     * @param[in] model    Loaded base model; must be non-null and outlive the binding.
     * @param[in] identity Known identity of the base model (file name, sha256, generation).
     * @return true when the adapter is bound to @p model; false when the id is unknown,
     *         @p model is null, the GGUF metadata is missing/incompatible, llama.cpp
     *         rejects the adapter, the file differs from its registration digest, or
     *         a different binding is requested while tracked contexts still use it.
     *         Errors are logged with the rejection reason.
     * @note Thread-safe (internal mutex).  Must be called before applyLoRA() on every
     *       inference path. The file and its parents must remain trusted and immutable
     *       throughout registration, binding and use; hashing does not prevent replacement.
     *       Model teardown requires quiescence and explicit invalidateModelBindings().
     */
    [[nodiscard]] bool initializeLoRAWithModel(const std::string& lora_id,
                                               llama_model* model,
                                               const lora_gguf::BaseModelIdentity& identity = {});

    /**
     * @brief Verifies adapter GGUF KV metadata before llama_adapter_lora_init().
     * @param lora_id Adapter id.
     * @param gguf_kv Metadata from lora_gguf::readAdapterGgufMetadata().kv.
     * @param[out] error Rejection reason.
     * @return false to reject the adapter (hot-load fails closed).
     */
    using AdapterMetadataVerifier = std::function<bool(const std::string& lora_id,
                                                       const nlohmann::json& gguf_kv,
                                                       std::string& error)>;

    /**
     * @brief Install (or clear with nullptr) the metadata verifier consulted by
     *        initializeLoRAWithModel() after the base-model compatibility check
     *        (e.g. LoRA provenance signature verification).  Thread-safe.
     */
    void setAdapterMetadataVerifier(AdapterMetadataVerifier verifier);

    /**
     * @brief Forget all adapter handles bound to a model instance (model unload/reload).
     * @param[in] model Model whose bindings are dropped; nullptr drops all bindings.
     * @return Number of adapter slots whose binding was dropped.
     * @note Handles are not freed (llama.cpp frees them with the model).  Contexts are not
     *       touched because they are destroyed together with the model.  Thread-safe.
     */
    std::size_t invalidateModelBindings(const llama_model* model);
    
    /**
     * @brief Unload a registered adapter after removing it from its tracked contexts.
     * @param[in] lora_id Registered adapter identifier.
     * @param[in] force Permit unloading an adapter pinned with keep_loaded.
     * @return true when unloaded; false when the id is unknown, pinned without force,
     *         or still applied to a native context (even with force).
     * @note Thread-safe. Detach from all contexts with removeLoRA() before unloading.
     *       Explicit detach and model/context teardown must be externally serialized
     *       with inference.
     */
    [[nodiscard]] bool unloadLoRA(const std::string& lora_id, bool force = false);
    
    /**
     * @brief Get a borrowed mutable slot.
     * @param[in] lora_id Registered adapter identifier.
     * @return Non-owning pointer, or nullptr if absent.
     * @note The mutex is released before returning. The caller must externally exclude
     *       unload, eviction, replacement, manager destruction and concurrent slot access
     *       for the entire use of the pointer.
     */
    LoRASlot* getLoRA(const std::string& lora_id);
    
    using ApplyAdapterFn = std::function<bool(const LoRASlot& slot)>;
    using RemoveAdapterFn = std::function<bool(const LoRASlot& slot)>;

    /**
     * @brief Set Apply Adapter Fn.
     * @param[in] fn Input parameter.
     */
    void setApplyAdapterFn(ApplyAdapterFn fn);
    /**
     * @brief Set Remove Adapter Fn.
     * @param[in] fn Input parameter.
     */
    void setRemoveAdapterFn(RemoveAdapterFn fn);

    /**
     * @brief Attach a bound adapter to a context for the next decode calls.
     *
     * Adds the adapter to the active set on @p context using llama_set_adapters_lora;
     * previously applied adapters on that context remain active. The adapter must have
     * been bound with initializeLoRAWithModel() to the model owning @p context. When
     * @p context is null the registered ApplyAdapterFn bridge is used instead.
     * Stable public entry point used by the regular, speculative and continuous-batching
     * inference paths.
     *
     * @param[in] lora_id Registered adapter id.
     * @param[in,out] context Target llama context (nullptr = bridge mode).
     * @return true when the adapter is attached; false when unknown, not bound to
     *         the context's model, or llama.cpp rejected it. Callers must fail the
     *         request on false (no silent fallback to the base model).
     * @note Thread-safe.  Callers must call removeLoRA() for the same context when the
     *       request finishes so the next request does not inherit the adapter. The
     *       manager owns the complete adapter set for this context; direct adapter-set
     *       changes outside the manager are not tracked and may be replaced. Until
     *       detached, the adapter cannot be unloaded, evicted or migrated, even with
     *       force. This does not own or pin the context or model.
     */
    bool applyLoRA(const std::string& lora_id, llama_context* context);
    
    /**
     * @brief Remove an adapter from a context's active adapter set.
     * @param[in] lora_id Registered adapter id.
     * @param[in,out] context Context the adapter was applied to (nullptr = bridge mode).
     * @return true when the adapter is no longer active (including "was not attached");
     *         false when the id is unknown, the native adapter-set update fails, or the
     *         bridge rejects the removal.
     * @note Thread-safe.  The adapter handle stays bound to its model for reuse.
     *       Callers must serialize all use of the context and route adapter changes
     *       through this manager.
     */
    bool removeLoRA(const std::string& lora_id, llama_context* context);
    
    /**
     * @brief Run requests grouped by adapter while preserving their input order.
     * @param[in] requests Requests paired with registered LoRA ids.
     * @param[in,out] model_context Valid model context used for tokenization and generation.
     * @return One response per request in the original order. Missing or unapplied adapters
     *         produce failed responses with no generated text and no `lora_used` value.
     * @note Adapter-application failures are fail-closed: that adapter group is skipped rather
     *       than generated with base-model weights. Other groups are processed independently.
     *       Prompts exceeding the context or llama batch token limit fail before decode.
     *       Cancellation and deadlines are checked cooperatively between backend calls;
     *       a running decode is not interrupted. Normal and exception exits attempt
     *       to synchronize and detach the adapter. A failed normal detach throws.
     *       Each present adapter group records a lookup and an application attempt; after
     *       successful application it also records the number of requests in the group,
     *       including requests whose generation fails.
     *       Callers must externally serialize context/model use and adapter lifecycle
     *       operations, including unload and eviction, until inference and backend work
     *       have quiesced. This method does not pin a model or adapter for inference.
     */
    std::vector<InferenceResponse> batchInferenceMultiLoRA(
        const std::vector<std::pair<InferenceRequest, std::string>>& requests,
        llama_context* model_context
    );
    
    bool fuseLoRAs(
        const std::vector<std::string>& lora_ids,
        const std::string& fused_id,
        const std::vector<float>& weights = {}
    );
    
    /**
     * @brief Fuse Lo RAs Advanced.
     * @param[in] fused_id Identifier of the fused.
     * @param[in] config Input parameter.
     * @return True when the operation succeeds.
     */
    bool fuseLoRAsAdvanced(
        const std::string& fused_id,
        const FusionConfig& config
    );
    
    /**
     * @brief Update Fusion Weights.
     * @param[in] fusion_id Identifier of the fusion.
     * @param[in] new_weights Input parameter.
     * @return True when the operation succeeds.
     */
    bool updateFusionWeights(
        const std::string& fusion_id,
        const std::vector<float>& new_weights
    );
    
    /**
     * @brief Set Alpha Schedule.
     * @param[in] fusion_id Identifier of the fusion.
     * @param[in] schedule Input parameter.
     * @return True when the operation succeeds.
     */
    bool setAlphaSchedule(
        const std::string& fusion_id,
        const AlphaSchedule& schedule
    );
    
    /**
     * @brief Get Current Fusion Weights.
     * @param[in] fusion_id Identifier of the fusion.
     * @return Return value.
     */
    std::vector<float> getCurrentFusionWeights(const std::string& fusion_id) const;
    
    /**
     * @brief Invalidate Fusion Cache.
     * @param[in] fusion_id Identifier of the fusion.
     * @return True when the operation succeeds.
     */
    bool invalidateFusionCache(const std::string& fusion_id);
    
    /**
     * @brief Clear Fusion Cache.
     * @return Return value.
     */
    size_t clearFusionCache();
    
    /**
     * @brief Get Fusion Metrics.
     * @return Return value.
     */
    FusionMetrics getFusionMetrics() const;
    
    /**
     * @brief List Fusion Cache.
     * @return Return value.
     */
    std::vector<FusionCacheEntry> listFusionCache() const;
    
    /**
     * @brief Check Fusion Compatibility.
     * @param[in] lora_ids Input parameter.
     * @param[in] config Input parameter.
     * @return True when the operation succeeds.
     */
    bool checkFusionCompatibility(
        const std::vector<std::string>& lora_ids,
        const FusionConfig& config
    ) const;
    
    /**
     * @brief Pin Lo RA.
     * @param[in] lora_id Identifier of the lora.
     */
    void pinLoRA(const std::string& lora_id);
    
    /**
     * @brief Unpin Lo RA.
     * @param[in] lora_id Identifier of the lora.
     */
    void unpinLoRA(const std::string& lora_id);
    
    /**
     * @brief Is Lo RALoaded.
     * @param[in] lora_id Identifier of the lora.
     * @return True when the operation succeeds.
     */
    bool isLoRALoaded(const std::string& lora_id) const;
    
    /**
     * @brief Get Quantization Stats.
     * @param[in] lora_id Identifier of the lora.
     * @return Return value.
     */
    std::optional<QuantizationStats> getQuantizationStats(const std::string& lora_id) const;
    
    /**
     * @brief Get Multi GPUConfig.
     * @return Return value.
     */
    MultiGPUConfig getMultiGPUConfig() const;
    
    /**
     * @brief Set Multi GPUConfig.
     * @param[in] config Input parameter.
     */
    void setMultiGPUConfig(const MultiGPUConfig& config);
    
    /**
     * @brief Get Lo RAGPUPlacement.
     * @param[in] lora_id Identifier of the lora.
     * @return Return value.
     */
    std::vector<int> getLoRAGPUPlacement(const std::string& lora_id) const;
    
    std::unordered_map<int, size_t> getPerGPUMemoryUsage() const;
    
    /**
     * @brief Balance GPULoad.
     * @return Return value.
     */
    size_t balanceGPULoad();
    
    /**
     * @brief Get Usage Heatmap.
     * @return Return value.
     */
    json getUsageHeatmap() const;
    
    size_t evictResourceAware(int gpu_id = -1, size_t target_vram_mb = 0);
    
    json getSchedulingRecommendation(size_t lora_vram_bytes, int priority = 5) const;
    
    /**
     * @brief Migrate Lo RATo GPU.
     * @param[in] lora_id Identifier of the lora.
     * @param[in] target_gpu Input parameter.
     * @return True when the operation succeeds.
     */
    bool migrateLoRAToGPU(const std::string& lora_id, int target_gpu);
    
    /**
     * @brief Check GPUHealth And Migrate.
     * @return Return value.
     */
    size_t checkGPUHealthAndMigrate();
    
    /**
     * @brief List Lo RAs.
     * @return Return value.
     */
    std::vector<LoRAInfo> listLoRAs() const;
    
    /**
     * @brief Set Lo RATenant.
     * @param[in] lora_id Identifier of the lora.
     * @param[in] tenant_id Identifier of the tenant.
     */
    void setLoRATenant(const std::string& lora_id, const std::string& tenant_id);
    
    json getGPUTransferAuditLog(size_t limit = 100) const;

    /**
     * @brief List Lo RAs.
     * @param[in] base_model_id Identifier of the base model.
     * @return Return value.
     */
    std::vector<LoRAInfo> listLoRAs(const std::string& base_model_id) const;

    /**
     * @brief Get Lo RAInfo.
     * @param[in] lora_id Identifier of the lora.
     * @return Return value.
     */
    std::optional<LoRAInfo> getLoRAInfo(const std::string& lora_id) const;
    
    /**
     * @brief Evict one least-recently-used, unpinned adapter.
     * @param[in] target_vram_mb Reserved target amount; the current implementation evicts
     *            at most one adapter regardless of this value.
     * @return Whole MiB released; zero also covers adapters smaller than one MiB.
     * @note Thread-safe. Adapters applied to native contexts are not candidates.
     */
    size_t evictLRU(size_t target_vram_mb = 0);
    
    /**
     * @brief Evict expired adapters.
     * @return Number of adapters successfully unloaded; failed unloads remain registered.
     */
    size_t evictExpired();
    
    /**
     * @brief Get Memory Stats.
     * @return Return value.
     */
    json getMemoryStats() const;
    
    /**
     * @brief Get Cache Stats.
     * @return Return value.
     */
    json getCacheStats() const;

    // Compact typed statistics API for tests
    struct Stats {
        size_t total_loras_loaded = 0;
        size_t cache_hits = 0;
        size_t cache_misses = 0;
        size_t evictions = 0;
        size_t switches = 0;
    };

    /**
     * @brief Return access control statistics.
     * @return Access control statistics.
     */
    Stats getStatistics() const;

    // Backward-compat: legacy tests expect getStats()
    Stats getStats() const { return getStatistics(); }
    
    /**
     * @brief Export a registered adapter as its standalone serving artifact.
     *
     * Returns the exact bytes of the adapter GGUF file registered for @p lora_id.  All
     * adapter/training/base-model metadata travels inside the GGUF KV store
     * (general.*, adapter.*, themis.*), so the payload is self-describing.  Base-model
     * weights are never included or merged.
     *
     * @param[in] lora_id Registered adapter id.
     * @return GGUF bytes (starting with the "GGUF" magic); empty when the id is unknown,
     *         the registered file is missing/unreadable, is not a GGUF file, or exceeds
     *         2 × max_lora_vram_mb.  Errors are logged.
     * @note Thread-safe; file I/O happens outside the manager lock.
     */
    std::vector<uint8_t> exportLoRA(const std::string& lora_id);
    
    /**
     * @brief Import an adapter GGUF payload produced by exportLoRA() and register it.
     *
     * The payload is validated (size bound, GGUF magic, parseable GGUF KV store,
     * adapter.type == "lora", general.architecture present), written atomically to
     * `<Config::lora_base_dir>/imported/<lora_id>/<themis.adapter.version|unversioned>/adapter.gguf`
     * and registered for dynamic (runtime) loading.  Base-model compatibility is checked
     * when the adapter is bound to a model (initializeLoRAWithModel()).
     *
     * @param[in] lora_id Adapter id; must match [A-Za-z0-9._-]+ and not be "." or "..".
     * @param[in] data GGUF adapter bytes.
     * @param[in] base_model_id Identifier of the base model the adapter is registered for.
     * @return true when the adapter is stored and registered; false when
     *         Config::lora_base_dir is empty, the id is invalid or already registered,
     *         the payload is invalid, or storage fails.
     * @note Thread-safe.
     */
    bool importLoRA(
        const std::string& lora_id,
        const std::vector<uint8_t>& data,
        const std::string& base_model_id
    );
    
private:
    /// Adapter handle reuse entry: llama.cpp frees adapters only together with their
    /// model, so repeated hot-load/unload of the same file on the same model instance
    /// reuses the handle instead of accumulating copies in the model.
    struct BoundAdapterHandle {
        const llama_model* model = nullptr;
        std::uint64_t generation = 0;
        std::string file_key;                 ///< adapter id | canonical path | SHA-256
        llama_adapter_lora* handle = nullptr;
    };
    std::vector<BoundAdapterHandle> bound_adapter_handles_;  ///< protected by mutex_

    /// @brief Rebuild one context's adapter set while preserving other tracked bindings.
    /// @param[in,out] context Context whose complete adapter set will be replaced.
    /// @param[in] include Optional slot to add to the tracked active set.
    /// @param[in] exclude Optional slot to omit from the tracked active set.
    /// @return false for a null context, inconsistent binding, or llama.cpp rejection.
    /// @note Caller holds mutex_; adapters are ordered by id for deterministic calls.
    [[nodiscard]] bool replaceContextAdaptersLocked(
        llama_context* context,
        const LoRASlot* include,
        const LoRASlot* exclude);

    /// @brief Remove @p slot from all applied contexts and drop its binding reference.
    /// @param[in,out] slot Adapter slot to release.
    /// @return false if any context update fails; on failure, slot tracking remains for
    ///         retry, although prior contexts may already have been updated.
    /// @note Caller holds mutex_.
    [[nodiscard]] bool releaseAdapterBinding(LoRASlot& slot);
    /// Caller holds mutex_.
    size_t evictLRULocked(size_t target_vram_mb);

    Config config_;
    
    std::unordered_map<std::string, std::unique_ptr<LoRASlot>> loras_;
    std::unordered_map<std::string, std::unique_ptr<LoRASlot>> staged_loras_;
    std::unordered_map<
        std::string, std::vector<std::unique_ptr<LoRASlot>>> retired_loras_;
    
    // LOCK HIERARCHY ENFORCEMENT (§3.1):
    // ┌─ adapter_state_lock_ : std::shared_mutex
    // │  └─ adapter_cache_lock_ : std::mutex  (for modifications only)
    // │     └─ metrics_lock_ : std::mutex
    // └─ eviction_cv_ : std::condition_variable (paired with adapter_cache_lock_)
    
    mutable std::shared_mutex adapter_state_lock_;
    
    mutable std::mutex adapter_cache_lock_;

    mutable std::mutex mutex_;

    /// Optional GGUF metadata verifier (guarded by mutex_).
    AdapterMetadataVerifier metadata_verifier_;
    
    mutable std::mutex metrics_lock_;
    
    std::condition_variable eviction_cv_;
    
    // Statistics (protected by metrics_lock_)
    size_t total_vram_bytes_ = 0;
    size_t cache_hits_ = 0;
    size_t cache_misses_ = 0;
    size_t evictions_ = 0;
    size_t switches_ = 0;                // LoRA switch count
    
    // Multi-GPU state (v1.4.0) (protected by adapter_state_lock_)
    std::unordered_map<int, size_t> gpu_vram_usage_;  // Per-GPU VRAM tracking
    int next_round_robin_gpu_ = 0;                     // Round-robin counter
    
    // Enhanced tracking for v1.5.0 (protected by adapter_state_lock_)
    std::unordered_map<std::string, std::string> lora_tenants_;  // LoRA -> Tenant mapping
    
    // Audit log structure (v1.5.0) (protected by metrics_lock_)
    struct AuditEvent {
        std::chrono::system_clock::time_point timestamp;
        std::string event_type;  // "load", "unload", "migrate", "evict"
        std::string lora_id;
        std::string tenant_id;
        int source_gpu = 0;
        int target_gpu = 0;
        size_t vram_bytes = 0;
        std::string details;
    };
    std::vector<AuditEvent> audit_log_;
    size_t max_audit_log_size_ = 1000;
    
    // GPU health tracking (v1.5.0) (protected by adapter_state_lock_)
    std::unordered_map<int, bool> gpu_health_status_;  // GPU ID -> healthy status
    std::unordered_map<int, std::chrono::system_clock::time_point> gpu_last_health_check_;
    
    void logGPUTransferEvent(const std::string& event_type, const std::string& lora_id,
                             int source_gpu, int target_gpu, size_t vram_bytes,
                             const std::string& details = "");
    
    /**
     * @brief Helper for access frequency calculation
     * @param[in] lora Input parameter.
     * @param[in] now Input parameter.
     * @return Return value.
     */
    double calculateAccessFrequency(const LoRASlot* lora, 
                                   const std::chrono::system_clock::time_point& now) const;
    // Fusion cache and metrics (v1.5.0) (protected by adapter_cache_lock_)
    std::unordered_map<std::string, FusionCacheEntry> fusion_cache_;
    std::unordered_map<std::string, FusionConfig> fusion_configs_;
    std::unordered_map<std::string, AlphaSchedule> fusion_schedules_;
    
    FusionMetrics fusion_metrics_;
    size_t total_fusions_ = 0;
    size_t fusion_cache_hits_ = 0;
    size_t fusion_cache_misses_ = 0;
    size_t fusion_invalidations_ = 0;
    
    // Background eviction thread
    std::unique_ptr<std::thread> eviction_thread_;
    
    std::atomic<bool> eviction_thread_running_{false};
    
    std::atomic<bool> eviction_thread_done_{true};
    
    ApplyAdapterFn apply_adapter_fn_;
    RemoveAdapterFn remove_adapter_fn_;
    
    // Internal helpers
    /// Caller holds mutex_, including when selecting the default quantization setting.
    bool loadLoRALocked(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        bool quantize,
        GPUPlacement placement,
        float scale
    );

    LoRASlot* loadLoRAInternal(
        const std::string& lora_id,
        const std::string& lora_path,
        const std::string& base_model_id,
        float scale,
        bool quantize = false,
        GPUPlacement placement = GPUPlacement::SINGLE_GPU
    );

    /**
     * @brief Is Lo RAPath Trusted.
     * @param[in] lora_path Path to the lora.
     * @return True when the operation succeeds.
     */
    bool isLoRAPathTrusted(const std::string& lora_path) const;
    
    // Background eviction worker
    /**
     * @brief Eviction Worker.
     */
    void evictionWorker();
    /**
     * @brief Start Eviction Thread.
     */
    void startEvictionThread();
    /**
     * @brief Stop Eviction Thread.
     */
    void stopEvictionThread();
    
    /**
     * @brief Multi-GPU helpers (v1.
     * @param[in] vram_bytes Input parameter.
     * @return Return value.
     * @details 4.0)
     */
    int selectGPUForLoRA(size_t vram_bytes);  // Select best GPU for new LoRA
    /**
     * @brief Load Lo RAOn GPU.
     * @param[in,out] lora Input/output parameter.
     * @param[in] gpu_id Identifier of the gpu.
     * @return True when the operation succeeds.
     */
    bool loadLoRAOnGPU(LoRASlot* lora, int gpu_id);  // Load LoRA on specific GPU
    /**
     * @brief Load Lo RAMulti GPU.
     * @param[in,out] lora Input/output parameter.
     * @return True when the operation succeeds.
     */
    bool loadLoRAMultiGPU(LoRASlot* lora);  // Load LoRA across multiple GPUs
    /**
     * @brief Update GPUMemory Tracking.
     */
    void updateGPUMemoryTracking();  // Recalculate per-GPU memory usage
    /**
     * @brief Is GPUHealthy.
     * @param[in] gpu_id Identifier of the gpu.
     * @return True when the operation succeeds.
     */
    bool isGPUHealthy(int gpu_id) const;  // Check GPU health status
    /**
     * @brief Get Available GPUs.
     * @return Return value.
     */
    std::vector<int> getAvailableGPUs() const;  // Get list of available GPUs
    
    // Quantization helpers
    /**
     * @brief Quantize Lo RA.
     * @param[in,out] lora Input/output parameter.
     * @return True when the operation succeeds.
     */
    bool quantizeLoRA(LoRASlot* lora);
    /**
     * @brief Quantize INT8.
     * @param[in,out] lora Input/output parameter.
     * @param[in] weights Input parameter.
     */
    void quantizeINT8(LoRASlot* lora, const std::vector<float>& weights);
    /**
     * @brief Quantize INT4.
     * @param[in,out] lora Input/output parameter.
     * @param[in] weights Input parameter.
     */
    void quantizeINT4(LoRASlot* lora, const std::vector<float>& weights);
    /**
     * @brief Calibrate Scales.
     * @param[in] weights Input parameter.
     * @param[in,out] scales Input/output parameter.
     */
    void calibrateScales(const std::vector<float>& weights, std::vector<float>& scales);
    /**
     * @brief Simulate Weights.
     * @param[in] count Input parameter.
     * @return Return value.
     */
    std::vector<float> simulateWeights(size_t count);  // For testing without real weights
    
    /**
     * @brief Fusion helpers (v1.
     * @param[in] fused_id Identifier of the fused.
     * @param[in] config Input parameter.
     * @return True when the operation succeeds.
     * @details 5.0)
     */
    bool fuseLoRAsInternal(const std::string& fused_id, const FusionConfig& config);
    /**
     * @brief Compute Scheduled Weights.
     * @param[in] fusion_id Identifier of the fusion.
     * @return Return value.
     */
    std::vector<float> computeScheduledWeights(const std::string& fusion_id) const;
    /**
     * @brief Compute Linear Schedule.
     * @param[in] schedule Input parameter.
     * @param[in] time_offset Input parameter.
     * @return Return value.
     */
    std::vector<float> computeLinearSchedule(const AlphaSchedule& schedule, double time_offset) const;
    /**
     * @brief Compute Exponential Schedule.
     * @param[in] schedule Input parameter.
     * @param[in] time_offset Input parameter.
     * @return Return value.
     */
    std::vector<float> computeExponentialSchedule(const AlphaSchedule& schedule, double time_offset) const;
    /**
     * @brief Compute Step Wise Schedule.
     * @param[in] schedule Input parameter.
     * @param[in] time_offset Input parameter.
     * @return Return value.
     */
    std::vector<float> computeStepWiseSchedule(const AlphaSchedule& schedule, double time_offset) const;
    /**
     * @brief Validate Fusion Compatibility.
     * @param[in] source_loras Input parameter.
     * @param[in] config Input parameter.
     * @return True when the operation succeeds.
     */
    bool validateFusionCompatibility(
        const std::vector<LoRASlot*>& source_loras,
        const FusionConfig& config
    ) const;
    /**
     * @brief Update Fusion Metrics.
     * @param[in] fusion_id Identifier of the fusion.
     * @param[in] fusion_time_ms Input parameter.
     */
    void updateFusionMetrics(const std::string& fusion_id, double fusion_time_ms);
    /**
     * @brief Update Inference Metrics.
     * @param[in] fusion_id Identifier of the fusion.
     * @param[in] inference_time_ms Input parameter.
     */
    void updateInferenceMetrics(const std::string& fusion_id, double inference_time_ms);
    
    /**
     * @brief Has Capacity.
     * @param[in] vram_bytes Input parameter.
     * @return True when the operation succeeds.
     */
    bool hasCapacity(size_t vram_bytes) const;
    /**
     * @brief Update Memory Usage.
     */
    void updateMemoryUsage();
};

} // namespace llm
} // namespace themis
