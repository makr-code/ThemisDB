/**
 * @file model_loader.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/model_loader.h"
#include "llm/gguf_loader.h"
#include "utils/checksum_utils.h"
#include "utils/error_registry.h"
#include "utils/expected.h"
#include <spdlog/spdlog.h>
#include <fmt/format.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include "../../llama.cpp/src/llama-ext.h"
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <llama.h>

namespace fs = std::filesystem;

namespace themis {
namespace llm {

namespace {

struct LlamaLoadLogCaptureState {
    std::string pending_line = {};
    bool assigned_cpu = false;
    bool assigned_non_cpu = false;
    bool backend_cpu_only_hint = false;
    bool flash_attention_forced_off = false;
    ggml_log_callback passthrough_callback = nullptr;
    void* passthrough_user_data = nullptr;
};

InferencePlacementRequest decodePlacementRequest(const json& config,
                                                  const fs::path& model_path) {
    const auto& raw = config.at("placement_request");
    if (!raw.is_object()) {
        throw std::invalid_argument("placement_request must be an object");
    }
    InferencePlacementRequest result;
    result.profile_id = raw.at("profile_id").get<std::string>();
    result.model_id = raw.at("model_id").get<std::string>();
    result.artifact_sha256 = raw.at("artifact_sha256").get<std::string>();
    result.gguf_path = model_path;
    result.quantization = raw.at("quantization").get<std::string>();
    result.attention = raw.at("attention").get<std::string>();
    result.draft_strategy = raw.value("draft_strategy", std::string{"none"});
    const auto profile = raw.at("placement_profile").get<std::string>();
    if (profile == "exact") result.placement_profile = InferencePlacementProfile::Exact;
    else if (profile == "preferred") result.placement_profile = InferencePlacementProfile::Preferred;
    else if (profile == "reduced-context") result.placement_profile = InferencePlacementProfile::ReducedContext;
    else if (profile == "cpu-dominant") result.placement_profile = InferencePlacementProfile::CpuDominant;
    else throw std::invalid_argument("unknown placement_profile");
    const auto& host = raw.at("host");
    result.host.schema_version = host.at("schema_version").get<std::uint32_t>();
    result.host.generation = host.at("generation").get<std::uint64_t>();
    result.host.available_ram_bytes = host.at("available_ram_bytes").get<std::uint64_t>();
    result.host.available_vram_bytes = host.at("available_vram_bytes").get<std::uint64_t>();
    result.host.disk_io_budget_bytes = host.at("disk_io_budget_bytes").get<std::uint64_t>();
    result.host.available_backends = host.at("available_backends").get<std::vector<std::string>>();
    result.host.devices = host.at("devices").get<std::vector<std::string>>();
    for (const auto& device : host.at("device_capacity")) {
        result.host.device_capacity.push_back({
            device.at("name").get<std::string>(),
            device.at("backend").get<std::string>(),
            device.at("available_vram_bytes").get<std::uint64_t>()});
    }
    result.context_tokens = raw.at("context_tokens").get<std::uint32_t>();
    result.output_tokens = raw.at("output_tokens").get<std::uint32_t>();
    result.batch_size = raw.at("batch_size").get<std::uint32_t>();
    result.sequence_count = raw.at("sequence_count").get<std::uint32_t>();
    result.reduced_context_tokens = raw.value("reduced_context_tokens", 0U);
    result.safety_reserve_bytes = raw.value("safety_reserve_bytes", std::uint64_t{0});
    result.draft_model_bytes = raw.value("draft_model_bytes", std::uint64_t{0});
    result.lookup_table_bytes = raw.value("lookup_table_bytes", std::uint64_t{0});
    result.moe_resident_bytes = raw.value("moe_resident_bytes", std::uint64_t{0});
    result.resident_moe_experts = raw.value("resident_moe_experts", 0U);
    result.moe_cache_size_bytes =
        raw.value("moe_cache_size_bytes", std::uint64_t{0});
    result.moe_cache_cpu_share = raw.value("moe_cache_cpu_share", 0.0F);
    result.layer_loop_count = raw.value("layer_loop_count", 0U);
    result.kv_cache_precision = raw.at("kv_cache_precision").get<std::string>();
    const auto kv_residency = raw.at("kv_residency").get<std::string>();
    if (kv_residency == "gpu-only") {
        result.kv_residency = InferenceKvResidency::GpuOnly;
    } else if (kv_residency == "host-only") {
        result.kv_residency = InferenceKvResidency::HostOnly;
    } else if (kv_residency ==
               "prefer-gpu-with-host-if-infeasible") {
        result.kv_residency =
            InferenceKvResidency::PreferGpuWithHostIfInfeasible;
    } else {
        throw std::invalid_argument(
            "kv_residency must be exactly one of gpu-only, host-only, "
            "prefer-gpu-with-host-if-infeasible");
    }
    result.use_mmap = raw.at("use_mmap").get<bool>();
    result.use_mlock = raw.at("use_mlock").get<bool>();
    for (const auto& device : raw.at("devices")) {
        result.devices.push_back({
            device.at("device").get<std::string>(),
            device.at("backend").get<std::string>(),
            device.at("gpu_layers").get<std::uint32_t>()});
    }
    return result;
}

/**
 * @brief Llama Load Log Capture Callback.
 * @param[in] level Input parameter.
 * @param[in] text Input parameter.
 * @param[in,out] user_data Input/output parameter.
 * @details Calls: passthrough_callback(), append(), find(), substr(), erase().
 */
static void llamaLoadLogCaptureCallback(ggml_log_level level, const char* text, void* user_data) {
    if (text == nullptr || user_data == nullptr) {
        return;
    }

    auto* state = static_cast<LlamaLoadLogCaptureState*>(user_data);

    // Preserve pre-existing llama.cpp logging behavior so diagnostics are not hidden.
    if (state->passthrough_callback != nullptr && state->passthrough_callback != llamaLoadLogCaptureCallback) {
        state->passthrough_callback(level, text, state->passthrough_user_data);
    }

    // W1-L01: pending_line access is single-threaded via llama.cpp callback mechanism.
    // Callback is invoked sequentially by llama.cpp logging system; false positive data_race annotation.
    state->pending_line.append(text);

    size_t pos = 0;
    while ((pos = state->pending_line.find('\n')) != std::string::npos) {
        const std::string line = state->pending_line.substr(0, pos);
        // W1-L01: callback single-threaded; erase within single callback invocation; reviewed FP
        state->pending_line.erase(0, pos + 1);

        if (line.find("assigned to device") != std::string::npos) {
            if (line.find("device CPU") != std::string::npos || line.find(" device CPU") != std::string::npos) {
                state->assigned_cpu = true;
            } else {
                state->assigned_non_cpu = true;
            }
        }

        if (line.find("backend_ptrs.size() = 1") != std::string::npos ||
            line.find("assigned to device CPU") != std::string::npos) {
            state->backend_cpu_only_hint = true;
        }
        if (line.find("flash_attn is not compatible") != std::string::npos ||
            line.find("forcing off") != std::string::npos) {
            state->flash_attention_forced_off = true;
        }
    }
}

class ScopedLlamaLogCapture {
public:
    ScopedLlamaLogCapture() {
        llama_log_get(&previous_callback_, &previous_user_data_);
        state_.passthrough_callback = previous_callback_;
        state_.passthrough_user_data = previous_user_data_;
        llama_log_set(llamaLoadLogCaptureCallback, &state_);
    }

    ~ScopedLlamaLogCapture() noexcept {
        try {
            llama_log_set(previous_callback_, previous_user_data_);
        } catch (...) {
            // exception_in_destructor: swallow — cannot propagate from destructor
        }
    }

    const LlamaLoadLogCaptureState& state() const {
        return state_;
    }

private:
    ggml_log_callback previous_callback_ = nullptr;
    void* previous_user_data_ = nullptr;
    LlamaLoadLogCaptureState state_;
};

/**
 * @brief Normalize Checksum.
 * @param[in] checksum Input parameter.
 * @return Return value.
 * @details Calls: erase(), std::remove_if(), begin(), end(), std::isspace(), std::transform(), std::tolower().
 */
std::string normalizeChecksum(std::string checksum) {
    checksum.erase(std::remove_if(checksum.begin(), checksum.end(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    }), checksum.end());
    std::transform(checksum.begin(), checksum.end(), checksum.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return checksum;
}

/**
 * @brief Get Expected Model Checksum.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: is_object(), contains(), is_string(), normalizeChecksum().
 */
std::string getExpectedModelChecksum(const json& config) {
    if (!config.is_object()) {
        return {};
    }

    for (const char* key : {"expected_checksum", "model_checksum", "checksum", "sha256"}) {
        if (config.contains(key) && config[key].is_string()) {
            return normalizeChecksum(config[key].get<std::string>());
        }
    }

    if (config.contains("integrity") && config["integrity"].is_object()) {
        const auto& integrity = config["integrity"];
        for (const char* key : {"expected_checksum", "model_checksum", "checksum", "sha256"}) {
            if (integrity.contains(key) && integrity[key].is_string()) {
                return normalizeChecksum(integrity[key].get<std::string>());
            }
        }
    }

    return {};
}

} // namespace

CachedModel::~CachedModel() noexcept {
    try {
        if (context_handle != nullptr) {
            llama_free(reinterpret_cast<llama_context*>(context_handle));
            context_handle = nullptr;
        }
        if (model_handle != nullptr) {
            llama_model_free(reinterpret_cast<llama_model*>(model_handle));
            model_handle = nullptr;
        }
    } catch (...) {
        // exception_in_destructor: swallow — resource handles are C API (should not throw)
        // Log is best-effort; spdlog itself is noexcept on modern builds.
    }
}

bool LazyModelLoader::verifyModelChecksum(
    const std::string& model_id,
    const std::string& model_path,
    const json& config
) const {
    const json config_obj = config.is_object() ? config : json::object();

    const fs::path resolved_path = fs::absolute(fs::path(model_path));
    const std::string expected_checksum = getExpectedModelChecksum(config_obj);
    const bool require_integrity = config_obj.value("require_model_integrity", config_.require_model_integrity);

    if (expected_checksum.empty()) {
        if (require_integrity) {
            spdlog::error("[SECURITY] Model {} has no expected SHA-256 checksum configured; loading aborted: {}",
                         model_id, resolved_path.string());
            return false;
        }
        spdlog::warn("[SECURITY] Model {} has no expected SHA-256 checksum; loading without enforced integrity verification: {}",
                     model_id, resolved_path.string());
        return true;
    }

    const std::string calculated_checksum = normalizeChecksum(
        ::themis::utils::calculateSHA256(resolved_path.string()));
    if (calculated_checksum.empty()) {
        spdlog::error("Failed to calculate SHA-256 checksum for model {} at {}",
                      model_id, resolved_path.string());
        return false;
    }

    if (calculated_checksum != expected_checksum) {
        spdlog::error("Model checksum verification failed for {}: expected SHA-256 {}, calculated {}",
                      resolved_path.string(), expected_checksum, calculated_checksum);
        return false;
    }

    spdlog::info("Model checksum verified for {} ({})", model_id, resolved_path.string());
    return true;
}

LazyModelLoader::LazyModelLoader(const Config& config)
    : config_(config) {
    
    // Initialize llama.cpp backend (must be called before any model operations)
    // This initializes CUDA/Metal backends and sets up memory management
    static std::once_flag backend_init_flag;
    std::call_once(backend_init_flag, []() {
        spdlog::info("Initializing llama.cpp backend...");
        llama_backend_init();
        spdlog::info("✓ llama.cpp backend initialized");
        
        // Register cleanup to free backend resources at process exit
        std::atexit([]() {
            spdlog::debug("Freeing llama.cpp backend resources");
            llama_backend_free();
        });
    });
    
    spdlog::info("LazyModelLoader initialized (Ollama-style):");
    spdlog::info("  Max VRAM: {} MB", config_.max_vram_mb);
    spdlog::info("  Max models: {}", config_.max_models);
    spdlog::info("  Model TTL: {} seconds", config_.model_ttl.count());
    spdlog::info("  Lazy loading: {}", config_.enable_lazy_load ? "enabled" : "disabled");
}

LazyModelLoader::~LazyModelLoader() noexcept {
    try {
        // Drain any pending async loads before clearing the model cache so that
        // the async tasks cannot race against the model map being destroyed.
        std::unordered_map<std::string, std::future<CachedModel*>> pending_loads;
        {
            /**
             * @brief Lock.
             * @param[in] mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> lock(mutex_);
            pending_loads.swap(pending_loads_);
        }

        // Wait for (or discard) each pending future.  Explicit clear() ensures
        // the futures are waited on before proceeding to the final map clear.
        pending_loads.clear();

        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        models_.clear();
        total_vram_mb_ = 0;
        total_ram_mb_ = 0;
    } catch (...) {
        // exception_in_destructor: swallow — cannot safely propagate from dtor
        spdlog::error("[LazyModelLoader] Exception swallowed in destructor");
    }
}

/**
 * @brief Get Or Load Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] model_path Path to the model.
 * @param[in] load_config Input parameter.
 * @return Pointer to the result.
 * @details Calls: lock(), find(), end(), spdlog::debug(), fetch_add(), std::chrono::system_clock::now(), get(), spdlog::info().
 */
CachedModel* LazyModelLoader::getOrLoadModel(
    const std::string& model_id,
    const std::string& model_path,
    const json& load_config
) {
    std::unique_lock<std::mutex> lock(mutex_); // Use unique_lock for manual unlock/lock
    
    // Check if already loaded
    auto it = models_.find(model_id);
    if (it != models_.end()) {
        spdlog::debug("Model cache hit: {}", model_id);
        cache_hits_.fetch_add(1, std::memory_order_relaxed);
        
        // Update usage
        it->second->last_used = std::chrono::system_clock::now();
        it->second->use_count++;
        
        return it->second.get();
    }
    
    // Check if async preload is in progress
    auto pending_it = pending_loads_.find(model_id);
    if (pending_it != pending_loads_.end()) {
        spdlog::info("Waiting for async preload to complete: {}", model_id);
        
        // Move future out of map to avoid issues with iterator invalidation
        std::future<CachedModel*> future_model = std::move(pending_it->second);
        pending_loads_.erase(pending_it);
        
        // Release lock temporarily to allow async task to complete
        lock.unlock();
        
        try {
            // Wait for async load to complete (with timeout)
            auto status = future_model.wait_for(std::chrono::seconds(300)); // 5 minute timeout
            
            if (status == std::future_status::ready) {
                auto* model = future_model.get();
                
                // W1-L01: Re-acquire lock after releasing for async work. Lock contention expected to be low
                // in normal operation (cache operations are fast). 5min total timeout on async preload provides
                // overall timeout safety; sequential re-lock here does not risk indefinite block in practice.
                // Reviewed as acceptable pattern for this cache management use case.
                lock.lock();
                
                if (model) {
                    spdlog::info("Async preload completed for: {}", model_id);
                    cache_hits_.fetch_add(1, std::memory_order_relaxed); // Count as cache hit since it was preloaded
                    return model;
                } else {
                    spdlog::error("Async preload failed for: {}", model_id);
                    // Fall through to synchronous load attempt
                }
            } else {
                spdlog::error("Async preload timed out for: {}", model_id);
                // W1-L01: Lock re-acquisition after timeout. Contention expected low; single re-lock acceptable.
                lock.lock();
                // Fall through to synchronous load attempt
            }
        } catch (const std::exception& e) {
            spdlog::error("Exception waiting for async load: {}", e.what());
            if (!lock.owns_lock()) {
                // W1-L01: Lock re-acquisition in exception path. Conditional check ensures safe re-lock.
                lock.lock();
            }
            // Fall through to synchronous load attempt
        }
    }
    
    spdlog::info("Model cache miss: {} - loading lazily", model_id);
    cache_misses_.fetch_add(1, std::memory_order_relaxed);
    
    // Check if we need to evict
    if (models_.size() >= config_.max_models) {
        spdlog::info("Model cache full, evicting LRU");
        evictLRUUnlocked();
    }
    
    // Load model
    auto result = loadModelInternal(model_id, model_path, load_config);
    if (!result) {
        spdlog::error("Failed to load model {}: {}", model_id, result.error().message());
        return nullptr;
    }
    return *result;
}

/**
 * @brief Preload Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] model_path Path to the model.
 * @param[in] load_config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::info(), std::async(), load_lock(), spdlog::debug(), get().
 */
bool LazyModelLoader::preloadModel(
    const std::string& model_id,
    const std::string& model_path,
    const json& load_config
) {
    // W1-L01: Model preloading with integrity validation via loadModelInternal.
    // Reviewed: integrity checks delegated to loadModelInternal; no FP.
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Check if already loaded
    if (models_.find(model_id) != models_.end()) {
        spdlog::info("Model {} already loaded, skipping preload", model_id);
        return true;
    }
    
    // Check if already being loaded
    if (pending_loads_.find(model_id) != pending_loads_.end()) {
        spdlog::info("Model {} is already being preloaded", model_id);
        return true;
    }
    
    spdlog::info("Starting async preload for model: {}", model_id);
    
    // Launch async loading task
    pending_loads_[model_id] = std::async(std::launch::async, [this, model_id, model_path, load_config]() -> CachedModel* {
        try {
            // Acquire lock for the actual loading
            std::lock_guard<std::mutex> load_lock(mutex_);
            
            // Check again if model was loaded while we were waiting
            auto it = models_.find(model_id);
            if (it != models_.end()) {
                spdlog::debug("Model {} was loaded during async wait", model_id);
                return it->second.get();
            }
            
            // Perform the actual load
            auto result = loadModelInternal(model_id, model_path, load_config);
            if (result) {
                spdlog::info("Async preload completed successfully for: {}", model_id);
                return *result;
            } else {
                spdlog::error("Async preload failed for: {}: {}", model_id, result.error().message());
                return nullptr;
            }
            
        } catch (const std::exception& e) {
            spdlog::error("Exception during async model load for {}: {}", model_id, e.what());
            return nullptr;
        }
    });
    
    return true;
}

/**
 * @brief Load Async.
 * @param[in] model_id Identifier of the model.
 * @param[in] model_path Path to the model.
 * @param[in] progress_cb Input parameter.
 * @param[in] cancel_token Input parameter.
 * @param[in] load_config Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), spdlog::info(), set_value(), get(), get_future(), spdlog::warn().
 */
std::future<CachedModel*> LazyModelLoader::loadAsync(
    const std::string& model_id,
    const std::string& model_path,
    ProgressCallback progress_cb,
    CancellationToken cancel_token,
    const json& load_config
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Check if already loaded
    if (models_.find(model_id) != models_.end()) {
        spdlog::info("Model {} already loaded, returning immediately", model_id);
        // Return already-ready future
        std::promise<CachedModel*> promise;
        promise.set_value(models_[model_id].get());
        return promise.get_future();
    }
    
    // Check if already being loaded via preloadModel
    if (pending_loads_.find(model_id) != pending_loads_.end()) {
        spdlog::warn("Model {} is already being loaded via preloadModel(). "
                    "New progress callback will not be used. "
                    "Consider using preloadModel() for async loading without progress tracking.",
                    model_id);
        // For safety, just start a new async load rather than trying to share futures
        // This ensures each caller gets their own future they can safely use
    }
    
    spdlog::info("Starting async model load with progress tracking: {}", model_id);
    
    // Launch async loading task with progress reporting
    // Note: Each call to loadAsync() creates a new future to avoid sharing issues
    return std::async(std::launch::async, [this, model_id, model_path, load_config, progress_cb, cancel_token]() -> CachedModel* {
        try {
            LoadProgress progress;
            progress.start_time = std::chrono::steady_clock::now();
            
            // Phase 1: PARSING (0-20%)
            progress.phase = LoadPhase::PARSING;
            progress.phase_progress = 0.0;
            progress.overall_percent = 0.0;
            progress.status_msg = "Parsing GGUF file...";
            if (progress_cb) {
              progress_cb(progress);
            }
            
            // Check cancellation
            if (cancel_token.is_cancelled()) {
                spdlog::info("Model load cancelled during PARSING: {}", model_id);
                return nullptr;
            }
            
            // Report parsing phase progress
            progress.phase_progress = 1.0;
            progress.overall_percent = 20.0;
            if (progress_cb) {
              progress_cb(progress);
            }
            
            // Phase 2: ALLOCATING (20-70%)
            progress.phase = LoadPhase::ALLOCATING;
            progress.phase_progress = 0.0;
            progress.overall_percent = 20.0;
            progress.status_msg = "Allocating model weights...";
            if (progress_cb) {
              progress_cb(progress);
            }
            
            // Acquire lock for actual loading
            std::unique_lock<std::mutex> load_lock(mutex_);
            
            // Check again if model was loaded while waiting
            auto it = models_.find(model_id);
            if (it != models_.end()) {
                spdlog::debug("Model {} was loaded during async wait", model_id);
                return it->second.get();
            }
            
            // Perform the actual model load
            // Note: loadModelInternal is the heavy operation that does the real work
            // In a full implementation, this would report progress internally
            auto result = loadModelInternal(model_id, model_path, load_config);
            
            CachedModel* model = nullptr;
            if (result) {
                model = *result;
            } else {
                spdlog::error("Model load failed: {}", result.error().message());
            }
            
            load_lock.unlock();
            
            if (cancel_token.is_cancelled()) {
                spdlog::info("Model load cancelled after loading: {}", model_id);
                // Model was loaded but user cancelled, so unload it
                load_lock.lock();
                unloadModelUnlocked(model_id, true);
                load_lock.unlock();
                return nullptr;
            }
            
            // Report allocation phase complete
            progress.phase_progress = 1.0;
            progress.overall_percent = 70.0;
            if (progress_cb) {
              progress_cb(progress);
            }
            
            // Phase 3: INITIALIZING (70-100%)
            progress.phase = LoadPhase::INITIALIZING;
            progress.phase_progress = 0.0;
            progress.overall_percent = 70.0;
            progress.status_msg = "Initializing context...";
            if (progress_cb) {
              progress_cb(progress);
            }
            
            // Complete
            progress.phase = LoadPhase::INITIALIZING;
            progress.phase_progress = 1.0;
            progress.overall_percent = 100.0;
            progress.status_msg = "Model load complete";
            if (progress_cb) {
              progress_cb(progress);
            }
            
            if (model) {
                spdlog::info("Async model load completed successfully: {}", model_id);
            } else {
                spdlog::error("Async model load failed: {}", model_id);
            }
            
            return model;
            
        } catch (const std::exception& e) {
            spdlog::error("Exception during async model load for {}: {}", model_id, e.what());
            return nullptr;
        }
    });
}

/**
 * @brief Unload Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] force Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), unloadModelUnlocked().
 */
bool LazyModelLoader::unloadModel(const std::string& model_id, bool force) {
    // W1-L01: Model unload operation. Scanner flags as model_integrity_gap but this is
    // a cleanup function (not a load); integrity checks are irrelevant for unload path. False positive.
    std::lock_guard<std::mutex> lock(mutex_);
    return unloadModelUnlocked(model_id, force);
}

/**
 * @brief Unload Model Unlocked.
 * @param[in] model_id Identifier of the model.
 * @param[in] force Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: find(), end(), spdlog::warn(), spdlog::info(), erase().
 */
bool LazyModelLoader::unloadModelUnlocked(const std::string& model_id, bool force) {
    auto it = models_.find(model_id);
    if (it == models_.end()) {
        return false;
    }

    if (it->second->keep_loaded && !force) {
        spdlog::warn("Model {} is pinned, cannot unload (use force=true)", model_id);
        return false;
    }

    spdlog::info("Unloading model: {}", model_id);

    total_vram_mb_ = (total_vram_mb_ > it->second->vram_mb)
                         ? (total_vram_mb_ - it->second->vram_mb)
                         : 0;
    total_ram_mb_ = (total_ram_mb_ > it->second->ram_mb)
                        ? (total_ram_mb_ - it->second->ram_mb)
                        : 0;

    models_.erase(it);
    return true;
}

/**
 * @brief Pin Model.
 * @param[in] model_id Identifier of the model.
 * @details Calls: lock(), find(), end(), spdlog::info().
 */
void LazyModelLoader::pinModel(const std::string& model_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = models_.find(model_id);
    if (it != models_.end()) {
        it->second->keep_loaded = true;
        spdlog::info("Model pinned in memory: {}", model_id);
    }
}

/**
 * @brief Unpin Model.
 * @param[in] model_id Identifier of the model.
 * @details Calls: lock(), find(), end(), spdlog::info().
 */
void LazyModelLoader::unpinModel(const std::string& model_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = models_.find(model_id);
    if (it != models_.end()) {
        it->second->keep_loaded = false;
        spdlog::info("Model unpinned: {}", model_id);
    }
}

bool LazyModelLoader::isModelLoaded(const std::string& model_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return models_.find(model_id) != models_.end();
}

std::optional<ModelInfo> LazyModelLoader::getModelInfo(const std::string& model_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = models_.find(model_id);
    if (it == models_.end()) {
        return std::nullopt;
    }
    
    return it->second->info;
}

std::vector<std::string> LazyModelLoader::listLoadedModels() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::vector<std::string> result = {};

    result.reserve(models_.size());
    
    for (const auto& [id, _] : models_) {
        result.push_back(id);
    }
    
    return result;
}

/**
 * @brief Evict LRU.
 * @param[in] size_t Input parameter.
 * @return Return value.
 * @details Calls: lock(), evictLRUUnlocked().
 */
size_t LazyModelLoader::evictLRU(size_t target_vram_mb) {
    std::lock_guard<std::mutex> lock(mutex_);
    return evictLRUUnlocked(target_vram_mb);
}

/**
 * @brief Evict LRUUnlocked.
 * @param[in] target_vram_mb Input parameter.
 * @return Return value.
 * @details Calls: empty(), std::chrono::system_clock::now(), get(), spdlog::warn(), spdlog::info(), fetch_add(), unloadModelUnlocked().
 */
size_t LazyModelLoader::evictLRUUnlocked(size_t target_vram_mb) {
    if (models_.empty()) {
        return 0;
    }

    size_t total_freed_vram = 0;
    bool evicted_any = false;
    const bool single_eviction_mode = (target_vram_mb == 0);

    while (!models_.empty() && (!single_eviction_mode || !evicted_any) &&
           (single_eviction_mode || total_freed_vram < target_vram_mb)) {
        CachedModel* lru_model = nullptr;
        std::string lru_id = {};
        auto oldest_time = std::chrono::system_clock::now();

        for (auto& [id, model] : models_) {
            if (model->keep_loaded) {
                continue;  // Skip pinned models
            }

            if (model->last_used < oldest_time) {
                oldest_time = model->last_used;
                lru_model = model.get();
                lru_id = id;
            }
        }

        if (!lru_model) {
            if (!evicted_any) {
                spdlog::warn("All models are pinned, cannot evict");
            }
            break;
        }

        const size_t freed_vram = lru_model->vram_mb;
        spdlog::info("Evicting LRU model: {} (freed {} MB VRAM)", lru_id, freed_vram);

        evictions_.fetch_add(1, std::memory_order_relaxed);
        if (!unloadModelUnlocked(lru_id, true)) {
            break;
        }

        evicted_any = true;
        total_freed_vram += freed_vram;
    }

    return total_freed_vram;
}

/**
 * @brief Evict Expired.
 * @return Return value.
 * @details Calls: lock(), std::chrono::system_clock::now(), push_back(), spdlog::info(), unloadModelUnlocked().
 */
size_t LazyModelLoader::evictExpired() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto now = std::chrono::system_clock::now();
    size_t evicted = 0;
    
    std::vector<std::string> to_evict;
    
    for (const auto& [id, model] : models_) {
        if (model->keep_loaded) {
            continue;  // Skip pinned models
        }
        
        auto age = std::chrono::duration_cast<std::chrono::seconds>(
            now - model->last_used
        );
        
        if (age > config_.model_ttl) {
            to_evict.push_back(id);
        }
    }
    
    for (const auto& id : to_evict) {
        spdlog::info("Evicting expired model: {}", id);
        if (unloadModelUnlocked(id, true)) {
            evicted++;
        }
    }
    
    return evicted;
}

json LazyModelLoader::getMemoryStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    json stats;
    stats["vram_used_mb"] = total_vram_mb_;
    stats["vram_max_mb"] = config_.max_vram_mb;
    stats["vram_usage_pct"] = (config_.max_vram_mb > 0) 
        ? (total_vram_mb_ * 100.0 / config_.max_vram_mb) : 0.0;
    
    stats["ram_used_mb"] = total_ram_mb_;
    stats["ram_max_mb"] = config_.max_ram_mb;
    
    stats["models_loaded"] = models_.size();
    stats["models_max"] = config_.max_models;
    
    return stats;
}

json LazyModelLoader::getCacheStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Load atomic counters once to ensure consistency
    size_t hits = cache_hits_.load(std::memory_order_relaxed);
    size_t misses = cache_misses_.load(std::memory_order_relaxed);
    size_t evict = evictions_.load(std::memory_order_relaxed);
    size_t loaded = models_loaded_.load(std::memory_order_relaxed);
    
    json stats;
    stats["cache_hits"] = hits;
    stats["cache_misses"] = misses;
    stats["evictions"] = evict;
    stats["models_loaded"] = loaded;
    
    if ((hits + misses) > 0) {
        stats["hit_rate"] = static_cast<double>(hits) / (hits + misses);
    } else {
        stats["hit_rate"] = 0.0;
    }
    
    return stats;
}

LazyModelLoader::Stats LazyModelLoader::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    Stats s;
    s.cache_hits = cache_hits_.load(std::memory_order_relaxed);
    s.cache_misses = cache_misses_.load(std::memory_order_relaxed);
    s.evictions = evictions_.load(std::memory_order_relaxed);
    s.models_loaded = models_loaded_.load(std::memory_order_relaxed);
    return s;
}

/**
 * @brief Load Model Internal.
 * @param[in] model_id Identifier of the model.
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: is_object(), json::object(), spdlog::info(), std::chrono::system_clock::now(), fs::absolute(), fs::path(), fs::exists(), fs::is_regular_file().
 */
Result<CachedModel*> LazyModelLoader::loadModelInternal(
    const std::string& model_id,
    const std::string& model_path,
    const json& config
) {
    const json config_obj = config.is_object() ? config : json::object();

    // Already locked by caller
    // Verify the model path and, when available, the caller-provided SHA-256
    // checksum before handing the file to llama.cpp.
    spdlog::info("Loading model: {} from {}", model_id, model_path);

    auto model = std::make_shared<CachedModel>();
    model->model_id = model_id;
    model->model_path = model_path;
    model->loaded_at = std::chrono::system_clock::now();
    model->last_used = std::chrono::system_clock::now();
    model->use_count = 1;

    const fs::path model_file_path = fs::absolute(fs::path(model_path));

    // Check if file exists
    if (!fs::exists(model_file_path) || !fs::is_regular_file(model_file_path)) {
        errors::logError(errors::ErrorCode::ERR_LLM_MODEL_NOT_FOUND, model_file_path.string());
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_NOT_FOUND, 
            fmt::format("Model file not found: {}", model_file_path.string()));
    }

    if (!verifyModelChecksum(model_id, model_file_path.string(), config)) {
        errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, model_file_path.string());
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            fmt::format("Model checksum verification failed: {}", model_file_path.string()));
    }

    const std::string model_fingerprint =
        ::themis::utils::calculateSHA256(model_file_path.string());
    if (model_fingerprint.empty()) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            fmt::format("Failed to capture SHA-256 for model: {}", model_file_path.string()));
    }

    size_t size_bytes = static_cast<size_t>(fs::file_size(model_file_path));

    InferencePlacementRequest placement_request;
    InferencePlacementPlan placement_plan;
    InferenceLlamaParameters llama_parameters;
    std::optional<ModelLease> model_lease;
    try {
        placement_request = decodePlacementRequest(config_obj, model_file_path);
        if (placement_request.model_id != model_id) {
            return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
                "Placement model identity does not match the requested model_id");
        }
        placement_plan = InferencePlacementPlanner::plan(placement_request);
        llama_parameters =
            InferencePlacementPlanner::toLlamaParameters(placement_plan, placement_request);
        if (!lease_registry_) {
            lease_registry_ =
                std::make_shared<ModelLeaseRegistry>(placement_request.host);
        } else if (lease_registry_->snapshot().generation != placement_request.host.generation) {
            lease_registry_->replaceInventory(placement_request.host);
        }
        model_lease.emplace(lease_registry_->acquire(
            ModelLeaseRegistry::forModelLoad(placement_plan, "model:" + model_id)));
    } catch (const std::exception& error) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            error.what());
    }

    llama_model_params model_params = llama_model_default_params();
    model_params.n_gpu_layers = llama_parameters.n_gpu_layers;
    model_params.load_mtp = llama_parameters.load_mtp;
    std::vector<ggml_backend_dev_t> selected_devices;
    ggml_backend_load_all();
    selected_devices.reserve(placement_request.devices.size() + 1);
    for (const auto& requested : placement_request.devices) {
        ggml_backend_dev_t matched = nullptr;
        for (std::size_t index = 0; index < ggml_backend_dev_count(); ++index) {
            const auto device = ggml_backend_dev_get(index);
            if (device &&
                std::string(ggml_backend_dev_name(device)) == requested.device) {
                const auto* backend =
                    ggml_backend_reg_name(ggml_backend_dev_backend_reg(device));
                std::string actual_backend = backend ? backend : "";
                std::string requested_backend = requested.backend;
                std::transform(actual_backend.begin(), actual_backend.end(),
                               actual_backend.begin(), [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                std::transform(requested_backend.begin(), requested_backend.end(),
                               requested_backend.begin(), [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                if (actual_backend.empty() ||
                    actual_backend.find(requested_backend) == std::string::npos) {
                    return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
                        "Exact planned device changed backend");
                }
                matched = device;
                break;
            }
        }
        if (!matched) {
            return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
                "Exact planned device is unavailable: " + requested.device);
        }
        selected_devices.push_back(matched);
    }
    selected_devices.push_back(nullptr);
    model_params.devices =
        placement_request.devices.empty() ? nullptr : selected_devices.data();
    if (llama_parameters.split_mode != "layer") {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "Exact placement produced an unsupported llama.cpp split mode");
    }
    model_params.split_mode = LLAMA_SPLIT_MODE_LAYER;
    model_params.tensor_split =
        llama_parameters.tensor_split.empty() ? nullptr
                                              : llama_parameters.tensor_split.data();
    if (llama_parameters.use_mmap && llama_parameters.use_mlock) {
        model_params.load_mode = LLAMA_LOAD_MODE_MMAP_MLOCK;
    } else if (llama_parameters.use_mmap) {
        model_params.load_mode = LLAMA_LOAD_MODE_MMAP;
    } else if (llama_parameters.use_mlock) {
        model_params.load_mode = LLAMA_LOAD_MODE_MLOCK;
    } else {
        model_params.load_mode = LLAMA_LOAD_MODE_NONE;
    }

    llama_model* lmodel = nullptr;

    // Capture llama.cpp backend/device assignment logs during model load to
    // determine whether requested GPU offload became effective at runtime.
    ScopedLlamaLogCapture log_capture;
    
    lmodel = llama_model_load_from_file(model_file_path.string().c_str(), model_params);
    
    if (!lmodel) {
        errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, model_path);
        spdlog::error("Failed to load planned model");
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            fmt::format("{} (planned n_gpu_layers={})",
                        model_path, llama_parameters.n_gpu_layers));
    }

    // resource_leaked_in_exception: wrap lmodel in a RAII guard so it is
    // automatically freed if any exception is thrown before ownership transfers
    // to model->model_handle (e.g. during JSON metadata population).
    auto lmodel_guard = std::unique_ptr<llama_model, decltype(&llama_model_free)>(
        lmodel, llama_model_free);
    
    // Initialize context parameters
    llama_context_params ctx_params = llama_context_default_params();
    ctx_params.n_ctx = llama_parameters.n_ctx;
    if (llama_model_n_ctx_train(lmodel) < static_cast<int>(ctx_params.n_ctx)) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp model training context is below the exact planned context");
    }
    ctx_params.n_batch = llama_parameters.n_batch;
    ctx_params.n_ubatch = llama_parameters.n_ubatch;
    ctx_params.n_seq_max = llama_parameters.n_seq_max;
    ctx_params.offload_kqv = llama_parameters.offload_kqv;
    const auto llama_kv_type = [](const std::string& precision) -> ggml_type {
        if (precision == "f16") return GGML_TYPE_F16;
        if (precision == "bf16") return GGML_TYPE_BF16;
        if (precision == "q8_0") return GGML_TYPE_Q8_0;
        throw std::invalid_argument(
            "unsupported exact KV cache precision: " + precision);
    };
    ctx_params.type_k = llama_kv_type(llama_parameters.kv_cache_precision);
    ctx_params.type_v = llama_kv_type(llama_parameters.kv_cache_precision);
    ctx_params.n_threads = config_obj.value("n_threads", 8);
    ctx_params.flash_attn_type =
        llama_parameters.flash_attention
            ? LLAMA_FLASH_ATTN_TYPE_ENABLED
            : LLAMA_FLASH_ATTN_TYPE_DISABLED;
    ctx_params.moe_cache_size =
        static_cast<std::size_t>(llama_parameters.moe_cache_size_bytes);
    ctx_params.moe_cache_cpu_share = llama_parameters.moe_cache_cpu_share;
    
    // Configure RoPE scaling (Phase 3.1)
    if (config_obj.value("rope_scaling_enabled", false)) {
        std::string method = config_obj.value("rope_scaling_method", "yarn");
        int max_context = config_obj.value("rope_max_context", 32768);
        int original_context = config_obj.value("rope_original_context", 4096);
        
        // Calculate scaling factor
        float scale_factor = static_cast<float>(original_context) / static_cast<float>(max_context);
        
        if (method == "linear") {
            // Linear scaling: simple frequency scaling
            ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_LINEAR;
            ctx_params.rope_freq_scale = scale_factor;
            spdlog::info("RoPE Linear scaling: {} → {} tokens (scale: {:.4f})",
                        original_context, max_context, scale_factor);
        }
        else if (method == "ntk") {
            // NTK-Aware scaling: adjust base frequency
            ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_NONE;  // NTK uses freq_base
            float scaling_ratio = static_cast<float>(max_context) / static_cast<float>(original_context);
            ctx_params.rope_freq_base = 10000.0f * std::pow(scaling_ratio, 0.5f);
            spdlog::info("RoPE NTK scaling: {} → {} tokens (freq_base: {:.2f})",
                        original_context, max_context, ctx_params.rope_freq_base);
        }
        else if (method == "yarn") {
            // YaRN scaling: best quality for high factors
            ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_YARN;
            ctx_params.rope_freq_scale = scale_factor;
            
            // YaRN-specific parameters
            ctx_params.yarn_ext_factor = config_obj.value("rope_yarn_ext_factor", 1.0f);
            ctx_params.yarn_attn_factor = config_obj.value("rope_yarn_attn_factor", 1.0f);
            ctx_params.yarn_beta_fast = config_obj.value("rope_yarn_beta_fast", 32.0f);
            ctx_params.yarn_beta_slow = config_obj.value("rope_yarn_beta_slow", 1.0f);
            
            spdlog::info("RoPE YaRN scaling: {} → {} tokens (scale: {:.4f}, ext: {:.2f}, attn: {:.2f})",
                        original_context, max_context, scale_factor,
                        ctx_params.yarn_ext_factor, ctx_params.yarn_attn_factor);
        }
        else if (method == "dynamic") {
            // Dynamic scaling: adapts to input length
            ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_LINEAR;  // Use linear as base
            ctx_params.rope_freq_scale = scale_factor;
            spdlog::info("RoPE Dynamic scaling: {} → {} tokens (adaptive)",
                        original_context, max_context);
        }
        else {
            spdlog::warn("Unknown RoPE scaling method: {}, using YaRN", method);
            ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_YARN;
            ctx_params.rope_freq_scale = scale_factor;
        }
    }
    
    // Check for embeddings mode
    bool enable_embeddings = config_obj.value("enable_embeddings", false);
    if (enable_embeddings) {
        ctx_params.embeddings = true;
        spdlog::info("Embeddings mode enabled for model: {}", model_id);
    }
    
    // Create context — lmodel_guard still owns the model handle
    // resource_leaked_in_exception: wrap lctx in a RAII guard as well
    auto lctx_guard = std::unique_ptr<llama_context, decltype(&llama_free)>(
        llama_init_from_model(lmodel_guard.get(), ctx_params), llama_free);

    if (!lctx_guard) {
        errors::logError(errors::ErrorCode::ERR_LLM_CONTEXT_CREATION_FAILED, model_id);
        // lmodel_guard destructor releases the model — no manual free needed
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_CONTEXT_CREATION_FAILED,
            fmt::format("Failed to create context for model: {}", model_id));
    }
    if (!llama_graph_reserve(lctx_guard.get(), 1, 1, 1)) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp could not reserve the exact planned context graph");
    }
    if (llama_parameters.flash_attention &&
        log_capture.state().flash_attention_forced_off) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp forced off the exact planned Flash Attention mode");
    }
    if (llama_parameters.load_mtp &&
        llama_model_n_layer_nextn(lmodel_guard.get()) <= 0) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp model does not declare native MTP layers");
    }
    if (llama_parameters.moe_cache_size_bytes != 0 &&
        llama_model_n_expert(lmodel_guard.get()) <= 0) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "MoE cache controls were requested for a non-MoE model");
    }
    if (llama_n_ctx(lctx_guard.get()) != ctx_params.n_ctx) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp changed the exact planned context");
    }

    std::uint64_t observed_host_kv_bytes = 0;
    std::map<std::string, std::uint64_t> observed_device_kv_bytes;
    for (const auto& [buffer, memory] : llama_get_memory_breakdown(lctx_guard.get())) {
        if (memory.context == 0) continue;
        if (ggml_backend_buft_is_host(buffer)) {
            observed_host_kv_bytes += memory.context;
            continue;
        }
        auto* device = ggml_backend_buft_get_device(buffer);
        if (!device || !ggml_backend_dev_name(device)) {
            return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
                "llama.cpp reported KV memory without an exact device");
        }
        observed_device_kv_bytes[ggml_backend_dev_name(device)] += memory.context;
    }
    if (observed_host_kv_bytes != placement_plan.kv_bytes_host ||
        observed_device_kv_bytes != placement_plan.kv_bytes_per_device) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp observed KV device/memory differs from the exact placement plan");
    }
    if (llama_parameters.offload_kqv !=
        (placement_plan.kv_bytes_host == 0)) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp observed offload_kqv residency differs from the exact placement plan");
    }

    const std::string loaded_model_fingerprint =
        ::themis::utils::calculateSHA256(model_file_path.string());
    if (loaded_model_fingerprint.empty() || loaded_model_fingerprint != model_fingerprint) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            fmt::format("Model file changed while loading: {}", model_file_path.string()));
    }

    // Populate model info
    model->info.name = model_id;
    model->info.model_id = model_id;
    model->info.path = model_path;
    model->info.format = "gguf";
    model->info.architecture = "llama";
    model->info.context_length = ctx_params.n_ctx;
    model->info.size_bytes = size_bytes;
    model->info.is_loaded = true;
    model->info.metadata["themis.base_model.sha256"] = loaded_model_fingerprint;

    // Estimate VRAM/RAM usage
    size_t vram_mb = static_cast<size_t>(size_bytes / (1024ull * 1024ull));
    size_t ram_mb = vram_mb / 2;
    model->vram_mb = vram_mb;
    model->ram_mb = ram_mb;

    const bool gpu_offload_requested = llama_parameters.n_gpu_layers > 0;
    const bool gpu_offload_effective =
        log_capture.state().assigned_non_cpu && !log_capture.state().backend_cpu_only_hint;
    if (gpu_offload_requested != gpu_offload_effective) {
        return Err<CachedModel*>(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED,
            "llama.cpp runtime device assignment differs from the exact placement plan");
    }

    model->placement_plan = std::move(placement_plan);
    model->model_lease = std::move(model_lease);

    // Transfer ownership to model's opaque handle fields.
    // Safety: reinterpret_cast safe for type-erasure of C API handles.
    // release() is called only after all potentially-throwing operations above
    // have completed — if any of them threw, the RAII guards still clean up.
    model->model_handle   = reinterpret_cast<void*>(lmodel_guard.release());
    model->context_handle = reinterpret_cast<void*>(lctx_guard.release());

    model->info.metadata["runtime_gpu_offload_requested"] = gpu_offload_requested;
    model->info.metadata["runtime_gpu_offload_effective"] = gpu_offload_effective;
    model->info.metadata["runtime_gpu_layers_requested"] = llama_parameters.n_gpu_layers;
    model->info.metadata["runtime_gpu_layers_applied"] = llama_parameters.n_gpu_layers;
    model->info.metadata["runtime_llama_assigned_cpu_tensors"] = log_capture.state().assigned_cpu;
    model->info.metadata["runtime_llama_assigned_non_cpu_tensors"] = log_capture.state().assigned_non_cpu;
    model->info.metadata["runtime_llama_backend_cpu_only_hint"] = log_capture.state().backend_cpu_only_hint;
    model->info.metadata["runtime_kv_residency"] =
        placement_plan.kv_residency;
    model->info.metadata["runtime_offload_kqv"] =
        llama_parameters.offload_kqv;
    model->info.metadata["runtime_kv_bytes_host"] =
        observed_host_kv_bytes;
    model->info.metadata["runtime_kv_bytes_per_device"] =
        observed_device_kv_bytes;

    auto* result = model.get();
    models_[model_id] = model;

    // Update memory accounting and stats
    total_vram_mb_ += vram_mb;
    total_ram_mb_ += ram_mb;
    models_loaded_.fetch_add(1, std::memory_order_relaxed);

    // Log successful load with GPU configuration details
    spdlog::info("✓ Model loaded successfully: {}", model_id);
    spdlog::info("  Size: {} MB", vram_mb);
    spdlog::info("  GPU layers: {}", llama_parameters.n_gpu_layers);
    spdlog::info("  Context length: {} tokens", ctx_params.n_ctx);
    spdlog::info("  Flash Attention: {}", llama_parameters.flash_attention ? "ON" : "OFF");
    spdlog::info("  Memory-mapped: {}", llama_parameters.use_mmap ? "yes" : "no");
    if (gpu_offload_requested) {
        spdlog::info("  GPU offload runtime effective: {}",
                     gpu_offload_effective ? "yes" : "no (CPU assignment observed)");
    }
    
    return result;
}

/**
 * @brief Update Memory Usage.
 * @details Implements updateMemoryUsage without additional internal calls.
 */
void LazyModelLoader::updateMemoryUsage() {
    // Recalculate from scratch
    total_vram_mb_ = 0;
    total_ram_mb_ = 0;
    
    for (const auto& [_, model] : models_) {
        total_vram_mb_ += model->vram_mb;
        total_ram_mb_ += model->ram_mb;
    }
}

/**
 * @brief Thread-safe version that returns shared_ptr for safe cross-thread access
 * @param[in] model_id Identifier of the model.
 * @param[in] model_path Path to the model.
 * @param[in] load_config Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), fetch_add(), std::chrono::system_clock::now(), loadModelInternal(), has_value(), spdlog::error().
 */
std::shared_ptr<CachedModel> LazyModelLoader::getOrLoadModelShared(
    const std::string& model_id,
    const std::string& model_path,
    const json& load_config
) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = models_.find(model_id);
    if (it != models_.end()) {
        cache_hits_.fetch_add(1, std::memory_order_relaxed);
        it->second->last_used = std::chrono::system_clock::now();
        it->second->use_count++;
        return it->second;
    }

    cache_misses_.fetch_add(1, std::memory_order_relaxed);
    auto result = loadModelInternal(model_id, model_path, load_config);
    if (!result.has_value()) {
        spdlog::error("Model load failed for (shared): {}", result.error().message());
        return nullptr;
    }

    auto* loaded = *result;
    loaded->last_used = std::chrono::system_clock::now();
    loaded->use_count = 1;
    auto loaded_it = models_.find(model_id);
    if (loaded_it == models_.end()) {
        return nullptr;
    }
    return loaded_it->second;
}

} // namespace llm
} // namespace themis
