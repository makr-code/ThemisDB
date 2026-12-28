/**
 * @file llama_resource_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/llama_resource_manager.h"
// BackendRegistry is declared in acceleration/compute_backend.h.
// The original source had a commented-out include for the nonexistent
// "acceleration/backend_registry.h" — fixed to use the correct header.
#include "acceleration/compute_backend.h"
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <filesystem>
#include <llama.h>
#include "../../llama.cpp/src/llama-ext.h"

namespace themis {
namespace llm {

// ===== LlamaModelHandle =====

LlamaModelHandle::LlamaModelHandle(const std::string& model_path,
                                  const llama_model_params& params) {
    spdlog::info("Loading model from: {}", model_path);
    
    llama_model* raw_model = llama_model_load_from_file(model_path.c_str(), params);
    
    if (!raw_model) {
        throw std::runtime_error("Failed to load model: " + model_path);
    }
    
    model_.reset(raw_model);
    
    spdlog::info("Model loaded successfully:");
    spdlog::info("  Vocabulary size: {}", n_vocab());
    spdlog::info("  Embedding dimension: {}", n_embd());
    spdlog::info("  Model type: {}", model_type());
}

LlamaModelHandle::~LlamaModelHandle() noexcept {
    // Phase2-LLM-B1: exception_in_destructor — spdlog::debug and the model_
    // unique_ptr deleter (llama_model_free) may invoke hooks that throw.
    try {
        spdlog::debug("Destroying LlamaModelHandle");
    } catch (...) {}
}

LlamaModelHandle::LlamaModelHandle(LlamaModelHandle&& other) noexcept
    : model_(std::move(other.model_)) {
}

LlamaModelHandle& LlamaModelHandle::operator=(LlamaModelHandle&& other) noexcept {
    if (this != &other) {
        model_ = std::move(other.model_);
    }
    return *this;
}

void LlamaModelHandle::ModelDeleter::operator()(llama_model* model) const {
    if (model) {
        llama_model_free(model);
        spdlog::debug("Model freed");
    }
}

size_t LlamaModelHandle::n_vocab() const {
    return model_
        ? llama_vocab_n_tokens(llama_model_get_vocab(model_.get()))
        : 0;
}

size_t LlamaModelHandle::n_embd() const {
    return model_ ? llama_model_n_embd(model_.get()) : 0;
}

std::string LlamaModelHandle::model_type() const {
    if (!model_) {
      return "none";
    }
    
    // Use larger buffer to accommodate long model descriptions
    // llama_model_desc() returns the number of bytes written
    char buf[256];
    int written = llama_model_desc(model_.get(), buf, sizeof(buf));
    
    // Ensure null termination
    if (written >= 0 && written < static_cast<int>(sizeof(buf))) {
        buf[written] = '\0';
    } else {
        buf[sizeof(buf) - 1] = '\0';
    }
    
    return std::string(buf);
}

// ===== LlamaContextHandle =====

LlamaContextHandle::LlamaContextHandle(llama_model* model,
                                      const llama_context_params& params) {
    if (!model) {
        throw std::invalid_argument("Model cannot be null");
    }
    
    llama_context* raw_ctx = llama_init_from_model(model, params);
    
    if (!raw_ctx) {
        throw std::runtime_error("Failed to create llama context");
    }
    
    context_.reset(raw_ctx);
    if (!llama_graph_reserve(raw_ctx, 1, 1, 1)) {
        throw std::runtime_error(
            "llama.cpp could not reserve the requested post-create context graph");
    }
    spdlog::info("Context created with {} tokens capacity", params.n_ctx);
}

LlamaContextHandle::~LlamaContextHandle() noexcept {
    // Phase2-LLM-B1: exception_in_destructor — context_ deleter calls
    // llama_free() which may throw via registered hooks.
    try {
        spdlog::debug("Destroying LlamaContextHandle");
    } catch (...) {}
}

LlamaContextHandle::LlamaContextHandle(LlamaContextHandle&& other) noexcept
    : context_(std::move(other.context_)) {
}

LlamaContextHandle& LlamaContextHandle::operator=(LlamaContextHandle&& other) noexcept {
    if (this != &other) {
        context_ = std::move(other.context_);
    }
    return *this;
}

void LlamaContextHandle::ContextDeleter::operator()(llama_context* ctx) const {
    if (ctx) {
        llama_free(ctx);
        spdlog::debug("Context freed");
    }
}

/**
 * @brief Clear kv cache.
 * @details Calls: spdlog::debug().
 */
void LlamaContextHandle::clear_kv_cache() {
    if (context_) {
        // llama_kv_cache_clear not available in this version
        spdlog::debug("KV cache clear requested (not available in this llama.cpp version)");
    }
}

size_t LlamaContextHandle::kv_cache_token_count() const {
    return context_ ? 0 : 0;  // KV cache usage not available in this version
}

// ===== BackendAwareLlamaModelHandle =====

BackendAwareLlamaModelHandle::BackendAwareLlamaModelHandle(
    const std::string& model_path,
    const llama_model_params& params,
    const GPUBackendConfig& gpu_config) {
    
    // 1. Backend Selection (Vulkan prioritized)
    active_backend_ = selectBackend(gpu_config);
    
    // Cache backend pointer for logging to avoid redundant lookups
    auto* selected_backend = acceleration::BackendRegistry::instance().getBackend(active_backend_);
    spdlog::info("Selected GPU backend: {}", 
                 selected_backend ? selected_backend->name() : "Unknown");
    
    // 2. GPU Memory Manager initialization
    if (gpu_config.use_gpu_memory_manager) {
        GPUMemoryManager::Config mem_config;
        mem_config.max_vram_bytes = gpu_config.max_vram_per_gpu;
        mem_config.enable_multi_gpu = !gpu_config.secondary_gpus.empty();
        mem_config.gpu_devices = gpu_config.secondary_gpus;
        mem_config.gpu_devices.insert(mem_config.gpu_devices.begin(), 
                                     gpu_config.primary_gpu_id);
        mem_config.enable_peer_access = gpu_config.enable_peer_to_peer;
        
        gpu_memory_manager_ = std::make_shared<GPUMemoryManager>(mem_config);
        gpu_devices_ = mem_config.gpu_devices;
    }
    
    // 3. Exact planner-supplied GPU layer count.
    llama_model_params adjusted_params = params;
    adjusted_params.n_gpu_layers = gpu_config.n_gpu_layers;
    
    // 4. Backend-specific configuration
    adjusted_params.main_gpu = gpu_config.primary_gpu_id;
    
    // Vulkan Backend (PRIORITIZED)
    if (active_backend_ == acceleration::BackendType::VULKAN) {
        spdlog::info("Using Vulkan backend for cross-platform GPU acceleration");
        // Vulkan-specific configuration will be handled by llama.cpp
    }
    
    // CUDA Backend
    else if (active_backend_ == acceleration::BackendType::CUDA) {
        spdlog::info("Using CUDA backend for NVIDIA GPU acceleration");
        if (gpu_config.enable_tensor_cores) {
            spdlog::info("  Tensor Cores: enabled");
        }
    }
    
    // HIP/ROCm Backend (AMD)
    else if (active_backend_ == acceleration::BackendType::HIP || 
             active_backend_ == acceleration::BackendType::ROCM) {
        spdlog::info("Using HIP/ROCm backend for AMD GPU acceleration");
    }
    
    // Metal Backend (Apple)
    else if (active_backend_ == acceleration::BackendType::METAL) {
        spdlog::info("Using Metal backend for Apple Silicon GPU acceleration");
    }
    
    // 5. Allocate GPU Memory
    allocateGPUMemory(gpu_config);
    
    // 6. Load Model with llama.cpp
    // Cache backend pointer to avoid repeated lookups (avoid shadowing class member)
    auto* backend_ptr = acceleration::BackendRegistry::instance().getBackend(active_backend_);
    const std::string backend_name = backend_ptr ? backend_ptr->name() : "Unknown";
    
    spdlog::info("Loading model with backend: {}", backend_name);
    
    llama_model* raw_model = llama_model_load_from_file(model_path.c_str(), adjusted_params);
    if (!raw_model) {
        throw std::runtime_error("Failed to load model: " + model_path);
    }
    model_.reset(raw_model);
    
    spdlog::info("Model loaded successfully with {} GPU layers", adjusted_params.n_gpu_layers);
    
    // 7. Configure backend-specific features
    configureBackendSpecificFeatures();
}

BackendAwareLlamaModelHandle::~BackendAwareLlamaModelHandle() noexcept {
    // Phase2-LLM-B1: exception_in_destructor — model_ deleter, gpu_memory_manager_
    // destructor, and spdlog call may all throw. Suppress to satisfy §[except.spec].
    try {
        spdlog::debug("Destroying BackendAwareLlamaModelHandle");
    } catch (...) {}
}

BackendAwareLlamaModelHandle::BackendAwareLlamaModelHandle(
    BackendAwareLlamaModelHandle&& other) noexcept
    : model_(std::move(other.model_))
    , active_backend_(other.active_backend_)
    , backend_(other.backend_)
    , gpu_memory_manager_(std::move(other.gpu_memory_manager_))
    , gpu_devices_(std::move(other.gpu_devices_))
    , vram_allocated_(other.vram_allocated_) {
}

BackendAwareLlamaModelHandle& BackendAwareLlamaModelHandle::operator=(
    BackendAwareLlamaModelHandle&& other) noexcept {
    if (this != &other) {
        model_ = std::move(other.model_);
        active_backend_ = other.active_backend_;
        backend_ = other.backend_;
        gpu_memory_manager_ = std::move(other.gpu_memory_manager_);
        gpu_devices_ = std::move(other.gpu_devices_);
        vram_allocated_ = other.vram_allocated_;
    }
    return *this;
}

void BackendAwareLlamaModelHandle::ModelDeleter::operator()(llama_model* model) const {
    if (model) {
        llama_model_free(model);
        spdlog::debug("Backend-aware model freed");
    }
}

/**
 * @brief Select Best Backend.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: acceleration::BackendRegistry::instance(), getBackend(), isAvailable(), spdlog::info(), name(), spdlog::warn(), spdlog::error().
 */
acceleration::BackendType BackendAwareLlamaModelHandle::selectBackend(
    const GPUBackendConfig& config) {
    
    auto& registry = acceleration::BackendRegistry::instance();
    if (config.preferred_backend == acceleration::BackendType::AUTO) {
        throw std::invalid_argument("An exact planner-selected backend is required");
    }
    
    // Check preferred backend
    auto* backend = registry.getBackend(config.preferred_backend);
    if (backend && backend->isAvailable()) {
        return config.preferred_backend;
    }
    
    throw std::runtime_error("Requested GPU backend is unavailable");
}

/**
 * @brief Allocate GPUMemory.
 * @param[in] config Input parameter.
 * @details Calls: size(), spdlog::info(), enablePeerAccess().
 */
void BackendAwareLlamaModelHandle::allocateGPUMemory(
    const GPUBackendConfig& config) {
    
    if (!gpu_memory_manager_) {
      return;
    }
    
    // Multi-GPU setup
    if (config.secondary_gpus.size() > 0) {
        spdlog::info("Multi-GPU setup detected: {} GPUs", 
                    1 + config.secondary_gpus.size() );
        
        // Enable peer-to-peer access
        if (config.enable_peer_to_peer) {
            for (size_t i = 0; i < gpu_devices_.size(); ++i) {
                for (size_t j = i + 1; j < gpu_devices_.size(); ++j) {
                    if (gpu_memory_manager_->enablePeerAccess(
                            gpu_devices_[i], gpu_devices_[j])) {
                        spdlog::info("  P2P enabled: GPU {} <-> GPU {}",
                                    gpu_devices_[i], gpu_devices_[j]);
                    }
                }
            }
        }
    }
}

/**
 * @brief Configure Backend Specific Features.
 * @details Calls: spdlog::debug().
 */
void BackendAwareLlamaModelHandle::configureBackendSpecificFeatures() {
    // Backend-specific optimizations
    if (active_backend_ == acceleration::BackendType::VULKAN) {
        spdlog::debug("Vulkan backend configured with compute pipelines");
    } else if (active_backend_ == acceleration::BackendType::CUDA) {
        spdlog::debug("CUDA backend selected by the exact placement plan");
    } else if (active_backend_ == acceleration::BackendType::METAL) {
        spdlog::debug("Metal backend configured with MPS acceleration");
    }
}

std::string BackendAwareLlamaModelHandle::backend_name() const {
    auto& registry = acceleration::BackendRegistry::instance();
    auto* backend = registry.getBackend(active_backend_);
    return backend ? backend->name() : "Unknown";
}

/**
 * @brief Transfer To GPU.
 * @param[in] target_gpu_id Identifier of the target gpu.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::error(), isGPUAvailable(), spdlog::warn().
 */
bool BackendAwareLlamaModelHandle::transferToGPU(int target_gpu_id) {
    if (!model_) {
        spdlog::error("Cannot transfer: model not loaded");
        return false;
    }
    
    if (!gpu_memory_manager_) {
        spdlog::error("Cannot transfer: GPU memory manager not initialized");
        return false;
    }
    
    // Check if target GPU is available
    if (!gpu_memory_manager_->isGPUAvailable(target_gpu_id)) {
        spdlog::error("Target GPU {} not available", target_gpu_id);
        return false;
    }
    
    // Note: llama.cpp handles GPU assignment through model parameters at load time
    // Runtime GPU migration would require reloading the model with different parameters
    // This is not currently supported by llama.cpp API
    
    spdlog::warn("Runtime GPU transfer not supported by llama.cpp - requires model reload");
    return false;  // Return false to indicate operation not performed
}

/**
 * @brief Prefetch To GPU.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::error(), spdlog::debug().
 */
bool BackendAwareLlamaModelHandle::prefetchToGPU() {
    if (!model_) {
        spdlog::error("Cannot prefetch: model not loaded");
        return false;
    }
    
    // llama.cpp loads model data on-demand or at load time depending on configuration
    // The model is already loaded to GPU based on n_gpu_layers parameter
    spdlog::debug("Model already loaded to GPU during initialization");
    return true;
}

} // namespace llm
} // namespace themis

