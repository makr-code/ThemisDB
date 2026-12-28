/**
 * @file inference_engine_enhanced.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/inference_engine_enhanced.h"
#include "llm/inference_admission.h"
#include <stdexcept>
#include "llm/lookup_decoder.h"
#include "llm/model_router.h"
#include "llm/prompt_safety_utils.h"
#include "llm/scoped_db_connection.h"
#include "llm/shared_worker_pool.h"
#include "llm/speculative_decoder.h"
#include "rag/targ_retrieval.h"
#include "sharding/remote_executor.h"
#include <spdlog/spdlog.h>
#include "utils/thread_join_utils.h"
#include "utils/checksum_utils.h"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <numeric>
#include <sstream>
#include <tuple>
#include <utility>
#include "utils/logger.h"

namespace themis {
namespace llm {

namespace {

/**
 * @brief Apply Self RAGSize T.
 * @param[in] cfg_json Input parameter.
 * @param[in] key Input parameter.
 * @param[in,out] target Input/output parameter.
 * @details Calls: find(), end(), is_number_unsigned(), is_number_integer().
 */
void applySelfRAGSizeT(const json& cfg_json, const char* key, size_t& target) {
    const auto it = cfg_json.find(key);
    if (it != cfg_json.end() && it->is_number_unsigned()) {
        target = it->get<size_t>();
    } else if (it != cfg_json.end() && it->is_number_integer()) {
        const auto value = it->get<int64_t>();
        if (value >= 0) {
            target = static_cast<size_t>(value);
        }
    }
}

/**
 * @brief Apply Self RAGDouble.
 * @param[in] cfg_json Input parameter.
 * @param[in] key Input parameter.
 * @param[in,out] target Input/output parameter.
 * @details Calls: find(), end(), is_number().
 */
void applySelfRAGDouble(const json& cfg_json, const char* key, double& target) {
    const auto it = cfg_json.find(key);
    if (it != cfg_json.end() && it->is_number()) {
        target = it->get<double>();
    }
}

/**
 * @brief Make Self RAGMetadata Object.
 * @return Return value.
 * @details Calls: json::object().
 */
json makeSelfRAGMetadataObject() {
    return json::object();
}

InferenceResponse multiTokenFailure(
    const InferenceRequest& request,
    MultiTokenOutcome outcome) {
    InferenceResponse response;
    response.request_id = request.request_id;
    response.model_id = request.model_id;
    response.success = false;
    response.error_message = outcome.error.empty()
        ? multiTokenStatusName(outcome.status)
        : outcome.error;
    response.multi_token_outcome = std::move(outcome);
    return response;
}

} // namespace

// ═══════════════════════════════════════════════════════════
// Constructor / Destructor
// ═══════════════════════════════════════════════════════════

InferenceEngineEnhanced::InferenceEngineEnhanced(const Config& config)
    : config_(config) {
    
    spdlog::info("Initializing Enhanced Inference Engine");
    spdlog::info("  Context Caching: {}", config_.enable_context_caching);
    spdlog::info("  Batch Processing: {}", config_.enable_batch_processing);
    spdlog::info("  Load Balancing: {}", config_.enable_load_balancing);
    spdlog::info("  Worker Threads: {}", config_.num_worker_threads);
    
    // Initialize prefix cache for context caching
    if (config_.enable_context_caching) {
        LLMPrefixCache::Config cache_config;
        cache_config.max_entries = config_.max_cache_entries;
        cache_config.similarity_threshold = config_.cache_similarity_threshold;
        cache_config.ttl_seconds = config_.cache_ttl_seconds;
        cache_config.enable_kv_caching = true;
        
        prefix_cache_ = std::make_unique<LLMPrefixCache>("inference_cache", cache_config);
        spdlog::info("  Prefix cache initialized with {} max entries", cache_config.max_entries);
    }
    
    // Initialize KV cache for paged attention
    PagedBlockManager::Config block_config;
    block_config.max_blocks = 4096;
    block_config.block_size_tokens = 16;
    block_manager_ = std::make_shared<PagedBlockManager>(block_config);
    
    PagedKVCache::Config kv_config;
    kv_config.enable_prefix_caching = config_.enable_context_caching;
    kv_config.num_blocks = 4096;
    kv_config.block_size = 16;
    
    kv_cache_ = std::make_shared<PagedKVCache>(kv_config, block_manager_);
    
    // Initialize batch scheduler if enabled
    if (config_.enable_batch_processing) {
        ContinuousBatchScheduler::SchedulerConfig sched_config;
        sched_config.max_batch_size = config_.max_batch_size;
        sched_config.max_tokens_per_batch = config_.max_tokens_per_batch;
        sched_config.enable_priority_scheduling = config_.enable_priority_scheduling;
        
        batch_scheduler_ = std::make_unique<ContinuousBatchScheduler>(
            sched_config, kv_cache_.get());
        spdlog::info("  Batch scheduler initialized (max batch size: {})", 
                     sched_config.max_batch_size);
    }

    spdlog::info("Enhanced Inference Engine initialized successfully");

    // Initialise speculative decoder when requested.
    if (config_.enable_speculative_decoding) {
        SpeculativeDecoder::Config sd_cfg;
        sd_cfg.k = config_.speculative_draft_tokens;
        sd_cfg.remote_draft_shard_id = config_.speculative_remote_draft_shard_id;
        speculative_decoder_ = std::make_unique<SpeculativeDecoder>(sd_cfg);

        if (config_.speculative_draft_model_id.empty()) {
            spdlog::info("Speculative decoder initialised: k={}, draft_model=auto-discover "
                         "(call setAdapterRegistry() with a DRAFT adapter registered to "
                         "enable family-based draft model selection)",
                         sd_cfg.k);
        } else {
            spdlog::info("Speculative decoder initialised: k={}, draft_model={}",
                         sd_cfg.k, config_.speculative_draft_model_id);
        }
    }

    // Initialise n-gram lookup decoder when requested (draft-model-free path).
    if (config_.enable_lookup_decoding) {
        LookupDecoder::Config ld_cfg;
        ld_cfg.ngram_min = config_.lookup_ngram_min;
        ld_cfg.ngram_max = config_.lookup_ngram_max;
        // Use the explicit max_draft_tokens config when set; otherwise default
        // to ngram_max (the maximum key length equals the default continuation
        // budget, which is the correct coupling for prompt lookup decoding).
        ld_cfg.max_draft_tokens = (config_.lookup_max_draft_tokens > 0)
                                      ? config_.lookup_max_draft_tokens
                                      : config_.lookup_ngram_max;
        lookup_decoder_ = std::make_unique<LookupDecoder>(ld_cfg);
        spdlog::info("Lookup decoder initialised: ngram_min={}, ngram_max={}, max_draft={}",
                     ld_cfg.ngram_min, ld_cfg.ngram_max, ld_cfg.max_draft_tokens);
    }
}

InferenceEngineEnhanced::InferenceEngineEnhanced(
    const Config& config,
    std::shared_ptr<SharedWorkerPool> pool
) : InferenceEngineEnhanced(config) {
    if (!pool) {
        throw std::invalid_argument("SharedWorkerPool cannot be null");
    }
    shared_pool_ = std::move(pool);
    spdlog::info("Enhanced Inference Engine will use shared worker pool ({} threads)",
                 shared_pool_->numThreads());
}

InferenceEngineEnhanced::~InferenceEngineEnhanced() noexcept {
    // Phase2-LLM-B1: exception_in_destructor — shutdown() may throw; must not
    // propagate out of the destructor or std::terminate() is invoked.
    try {
        shutdown();
    } catch (const std::exception& e) {
        spdlog::error("InferenceEngineEnhanced::~InferenceEngineEnhanced: exception during shutdown (suppressed): {}", e.what());
    } catch (...) {
        spdlog::error("InferenceEngineEnhanced::~InferenceEngineEnhanced: unknown exception during shutdown (suppressed)");
    }
}

/**
 * @brief Set Remote Executor.
 * @param[in,out] exec Input/output parameter.
 * @param[in] draft_shard Input parameter.
 */
void InferenceEngineEnhanced::setRemoteExecutor(
    sharding::RemoteExecutor* exec,
    const sharding::ShardInfo& draft_shard)
{
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    remote_executor_          = exec;
    remote_draft_shard_info_  = draft_shard;
    if (exec) {
        spdlog::info("InferenceEngineEnhanced: remote draft executor set "
                     "(shard='{}', endpoint='{}')",
                     draft_shard.shard_id, draft_shard.primary_endpoint);
    } else {
        spdlog::info("InferenceEngineEnhanced: remote draft executor detached");
    }
}

/**
 * @brief Set Federated Backend.
 * @param[in] backend Input parameter.
 */
void InferenceEngineEnhanced::setFederatedBackend(
    std::shared_ptr<IFederatedInferenceBackend> backend)
{
    /**
     * @brief Lock.
     * @param[in] federated_backend_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(federated_backend_mutex_);
    federated_backend_ = std::move(backend);
    if (federated_backend_) {
        spdlog::info("InferenceEngineEnhanced: federated inference backend attached "
                     "(cross-instance fan-out enabled)");
    } else {
        spdlog::info("InferenceEngineEnhanced: federated inference backend detached");
    }
}

/**
 * @brief Set Self RAGRetrieval Callback.
 * @param[in] cb Input parameter.
 * @details Calls: lock(), std::move().
 */
void InferenceEngineEnhanced::setSelfRAGRetrievalCallback(SelfRAGRetrievalCallback cb) {
    std::lock_guard<std::mutex> lock(self_rag_mutex_);
    self_rag_retrieval_cb_ = std::move(cb);
}

/**
 * @brief Set Self RAGCritic Callback.
 * @param[in] cb Input parameter.
 * @details Calls: lock(), std::move().
 */
void InferenceEngineEnhanced::setSelfRAGCriticCallback(SelfRAGCriticCallback cb) {
    std::lock_guard<std::mutex> lock(self_rag_mutex_);
    self_rag_critic_cb_ = std::move(cb);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Model Management ═══════════════════════════════════════════════════════════
 * @param[in] model_id Identifier of the model.
 * @param[in] plugin Input parameter.
 * @details Calls: empty(), spdlog::error(), lock(), spdlog::info(), emplace_back(), loadLoRA().
 */

void InferenceEngineEnhanced::registerModel(
    const std::string& model_id,
    std::shared_ptr<ILLMPlugin> plugin
) {
    // Fail-closed: reject empty model_id
    if (model_id.empty()) {
        spdlog::error("InferenceEngineEnhanced::registerModel: model_id is empty");
        return;
    }
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        const auto existing = models_.find(model_id);
        if (existing != models_.end() &&
            !existing->second.runtime_slot_id.empty()) {
            spdlog::error(
                "Cannot replace runtime-slot model '{}' with a raw shared plugin",
                model_id);
            return;
        }
    }

    std::optional<ModelCapabilityManifest> capability_manifest;
    if (plugin) {
        capability_manifest = parsePluginCapabilityManifestV1(*plugin);
    }
    bool replacing_model = false;
    {
        std::lock_guard<std::mutex> models_lock(models_mutex_);
        replacing_model = models_.contains(model_id);
        const auto old_manifest = registered_capability_model_ids_.find(model_id);
        if (capability_manifest) {
            if (old_manifest != registered_capability_model_ids_.end()) {
                model_router_.replaceCapabilityManifest(
                    old_manifest->second, capability_manifest->toJson());
            } else {
                model_router_.registerCapabilityManifest(capability_manifest->toJson());
            }
            registered_capability_model_ids_[model_id] =
                capability_manifest->model_id;
        } else if (old_manifest != registered_capability_model_ids_.end()) {
            model_router_.unregisterCapabilityManifest(old_manifest->second);
            registered_capability_model_ids_.erase(old_manifest);
        }
        {
            std::lock_guard<std::mutex> adapters_lock(lora_adapters_mutex_);
            for (auto& [adapter_id, entry] : lora_adapters_) {
                entry.loaded_model_ids.erase(model_id);
            }
        }
        ModelInfo info;
        info.model_id = model_id;
        info.plugin = plugin;
        info.is_available = true;
        models_[model_id] = info;
        model_cache_generations_[model_id] = next_model_cache_generation_++;
    }
    if (replacing_model) {
        clearCache();
    }
    spdlog::info("Registered model: {}", model_id);

    // Snapshot adapter metadata without holding the model lock during plugin calls.
    std::vector<std::tuple<std::string, std::string, float, std::string>> to_load;
    {
        std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
        for (const auto& [aid, entry] : lora_adapters_) {
            if (entry.model_id.empty() || entry.model_id == model_id) {
                to_load.emplace_back(aid, entry.path, entry.scale, entry.artifact_digest);
            }
        }
    }
    for (const auto& [aid, apath, ascale, artifact_digest] : to_load) {
        if (plugin && plugin->loadLoRA(aid, apath, ascale)) {
            spdlog::info("Pre-loaded LoRA adapter '{}' on newly registered model '{}'",
                         aid, model_id);
            markLoRAAdapterActiveOnModel(
                aid, model_id, apath, ascale, artifact_digest, plugin);
        }
    }
}

RuntimeSlotOutcome<RuntimeSlotStatus>
InferenceEngineEnhanced::registerRuntimeSlot(
    std::shared_ptr<RuntimeSlotManager> manager,
    const RuntimeSlotConfig& slot,
    const std::string& model_path,
    const json& plugin_config) {
    if (!manager || slot.identity.model_id.empty() ||
        slot.identity.runtime_slot_id.empty()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidIdentity,
            "runtime manager and complete slot identity are required");
    }
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        if (runtime_manager_ && runtime_manager_ != manager) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::DuplicateSlot,
                "engine is already bound to another runtime manager");
        }
        if (models_.contains(slot.identity.model_id)) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::DuplicateSlot,
                "model is already registered with this engine");
        }
        for (const auto& [model_id, model] : models_) {
            (void)model_id;
            if (model.runtime_slot_id == slot.identity.runtime_slot_id) {
                return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                    RuntimeSlotErrorCode::DuplicateSlot,
                    "runtime slot is already registered with this engine");
            }
        }
    }
    auto status = manager->load(slot, model_path, plugin_config);
    if (!status.ok() || !status.value) return status;
    auto use = manager->acquireForSlot(slot.identity.runtime_slot_id);
    if (!use.active() ||
        use.identity().model_id != slot.identity.model_id) {
        (void)manager->unload(slot.identity.runtime_slot_id);
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::DigestMismatch,
            "loaded runtime slot identity does not match registration");
    }
    const auto manifest = parsePluginCapabilityManifestV1(*use.plugin());
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        runtime_manager_ = std::move(manager);
        ModelInfo info;
        info.model_id = slot.identity.model_id;
        info.runtime_slot_id = slot.identity.runtime_slot_id;
        info.is_available = true;
        models_[info.model_id] = std::move(info);
        model_cache_generations_[slot.identity.model_id] =
            next_model_cache_generation_++;
        if (manifest) {
            registered_capability_model_ids_[slot.identity.model_id] =
                manifest->model_id;
            model_router_.registerCapabilityManifest(manifest->toJson());
        }
    }
    return status;
}

/**
 * @brief Unregister Model.
 * @param[in] model_id Identifier of the model.
 * @details Calls: lock(), erase(), spdlog::info().
 */
void InferenceEngineEnhanced::unregisterModel(const std::string& model_id) {
    bool removed_model = false;
    std::string runtime_slot_id;
    std::shared_ptr<RuntimeSlotManager> runtime_manager;
    {
        std::lock_guard<std::mutex> models_lock(models_mutex_);
        {
            std::lock_guard<std::mutex> adapters_lock(lora_adapters_mutex_);
            for (auto& [adapter_id, entry] : lora_adapters_) {
                entry.loaded_model_ids.erase(model_id);
            }
        }
        const auto model = models_.find(model_id);
        if (model != models_.end()) {
            runtime_slot_id = model->second.runtime_slot_id;
            runtime_manager = runtime_manager_;
        }
        removed_model = models_.erase(model_id) > 0;
        if (removed_model) {
            model_cache_generations_.erase(model_id);
            const auto manifest = registered_capability_model_ids_.find(model_id);
            if (manifest != registered_capability_model_ids_.end()) {
                model_router_.unregisterCapabilityManifest(manifest->second);
                registered_capability_model_ids_.erase(manifest);
            }
        }
    }
    if (removed_model) {
        if (runtime_manager && !runtime_slot_id.empty()) {
            const auto result = runtime_manager->unload(runtime_slot_id);
            if (!result.ok()) {
                spdlog::error(
                    "Runtime slot '{}' could not be unloaded: {}",
                    runtime_slot_id, result.detail);
            }
        }
        clearCache();
    }
    
    spdlog::info("Unregistered model: {}", model_id);
}

std::vector<std::string> InferenceEngineEnhanced::getAvailableModels() const {
    /**
     * @brief Lock.
     * @param[in] models_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(models_mutex_);
    
    std::vector<std::string> available = {};

    for (const auto& [id, info] : models_) {
        if (info.is_available) {
            available.push_back(id);
        }
    }
    
    return available;
}

/**
 * @brief Swap Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] new_plugin Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), find(), end(), std::move(), spdlog::info().
 */
void InferenceEngineEnhanced::swapModel(
    const std::string& model_id,
    std::shared_ptr<ILLMPlugin> new_plugin
) {
    if (!new_plugin) {
        throw std::invalid_argument("New plugin cannot be null");
    }
    const auto capability_manifest =
        parsePluginCapabilityManifestV1(*new_plugin);
    {
        std::lock_guard<std::mutex> models_lock(models_mutex_);
        const auto it = models_.find(model_id);
        if (it == models_.end()) {
            throw std::invalid_argument("Model not registered: " + model_id);
        }
        if (!it->second.runtime_slot_id.empty()) {
            throw std::invalid_argument(
                "Runtime-slot models cannot use a raw shared plugin");
        }
        const auto old_manifest = registered_capability_model_ids_.find(model_id);
        if (capability_manifest) {
            if (old_manifest != registered_capability_model_ids_.end()) {
                model_router_.replaceCapabilityManifest(
                    old_manifest->second, capability_manifest->toJson());
            } else {
                model_router_.registerCapabilityManifest(capability_manifest->toJson());
            }
            registered_capability_model_ids_[model_id] =
                capability_manifest->model_id;
        } else if (old_manifest != registered_capability_model_ids_.end()) {
            model_router_.unregisterCapabilityManifest(old_manifest->second);
            registered_capability_model_ids_.erase(old_manifest);
        }
        {
            std::lock_guard<std::mutex> adapters_lock(lora_adapters_mutex_);
            for (auto& [adapter_id, entry] : lora_adapters_) {
                entry.loaded_model_ids.erase(model_id);
            }
        }
        it->second.plugin = std::move(new_plugin);
        model_cache_generations_[model_id] = next_model_cache_generation_++;
    }
    clearCache();
    spdlog::info("Hot-swapped plugin for model: {}", model_id);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ LoRA Adapter Hot-Loading ═══════════════════════════════════════════════════════════
 * @param[in] registry Input parameter.
 * @details Calls: lock(), std::move(), spdlog::info().
 */

void InferenceEngineEnhanced::setAdapterRegistry(
    std::shared_ptr<AdapterRegistry> registry
) {
    std::lock_guard<std::mutex> lock(models_mutex_);
    adapter_registry_ = std::move(registry);
    spdlog::info("InferenceEngineEnhanced: adapter registry attached for DRAFT model discovery");
}

/**
 * @brief Load Lo RAAdapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] path Input parameter.
 * @param[in] scale Input parameter.
 * @param[in] model_id Identifier of the model.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), lock(), emplace_back(), loadLoRA(), spdlog::info(), spdlog::warn().
 */
void InferenceEngineEnhanced::loadLoRAAdapter(
    const std::string& adapter_id,
    const std::string& path,
    float scale,
    const std::string& model_id
) {
    if (adapter_id.empty()) {
        throw std::invalid_argument("adapter_id must not be empty");
    }

    if (path.empty()) {
        throw std::invalid_argument("path must not be empty");
    }

    const auto artifact_digest = utils::calculateSHA256(path);
    if (artifact_digest.empty()) {
        spdlog::warn("LoRA adapter '{}' could not be hashed; "
                     "response-cache reuse is disabled for this registration",
                     adapter_id);
    }

    // Register adapter metadata first (under lora_adapters_mutex_)
    {
        std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
        lora_adapters_[adapter_id] = {
            .path = path,
            .scale = scale,
            .model_id = model_id,
            .artifact_digest = artifact_digest
        };
    }

    // Propagate to model plugin(s) so the adapter is pre-loaded before any
    // request arrives.  Iterate under models_mutex_ to get a stable snapshot
    // of registered plugins; release the lock before calling into the plugin
    // to avoid holding two locks at once.
    std::vector<std::pair<std::string, std::shared_ptr<ILLMPlugin>>> targets;
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        for (const auto& [id, info] : models_) {
            if (model_id.empty() || id == model_id) {
                targets.emplace_back(id, info.plugin);
            }
        }
    }

    for (const auto& [mid, plugin] : targets) {
        if (plugin) {
            if (plugin->loadLoRA(adapter_id, path, scale)) {
                spdlog::info("Hot-loaded LoRA adapter '{}' on model '{}'",
                             adapter_id, mid);
                markLoRAAdapterActiveOnModel(
                    adapter_id, mid, path, scale, artifact_digest, plugin);
            } else {
                spdlog::warn("Hot-load of LoRA adapter '{}' on model '{}' "
                             "returned false", adapter_id, mid);
            }
        }
    }

    if (targets.empty()) {
        spdlog::info("Hot-loaded LoRA adapter '{}' (no matching models registered "
                     "yet; will be applied when a model is registered)", adapter_id);
    }
}

RuntimeSlotOutcome<RuntimeSlotStatus>
InferenceEngineEnhanced::loadLoRAAdapterForSlot(
    const RuntimeLoRABindingIdentity& binding,
    const std::string& path,
    float scale) {
    std::shared_ptr<RuntimeSlotManager> manager;
    std::string model_id;
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        manager = runtime_manager_;
        const auto model = std::find_if(
            models_.begin(), models_.end(),
            [&](const auto& entry) {
                return entry.second.runtime_slot_id ==
                    binding.runtime_slot_id;
            });
        if (model == models_.end()) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::InvalidIdentity,
                "runtime slot is not registered with this engine");
        }
        model_id = model->first;
    }
    if (!manager) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            "runtime slot manager is unavailable");
    }
    const auto result = manager->loadLoRAForSlot(binding, path, scale);
    if (!result.ok()) return result;
    {
        std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
        LoRAAdapterEntry entry;
        entry.path = path;
        entry.scale = scale;
        entry.model_id = model_id;
        entry.artifact_digest = binding.artifact_sha256;
        entry.loaded_model_ids.insert(model_id);
        lora_adapters_[binding.adapter_id] = std::move(entry);
    }
    return result;
}

void InferenceEngineEnhanced::markLoRAAdapterActiveOnModel(
    const std::string& adapter_id,
    const std::string& model_id,
    const std::string& path,
    float scale,
    const std::string& artifact_digest,
    const std::shared_ptr<ILLMPlugin>& plugin
) {
    std::lock_guard<std::mutex> models_lock(models_mutex_);
    const auto model_it = models_.find(model_id);
    if (model_it == models_.end() || model_it->second.plugin != plugin) {
        return;
    }

    std::lock_guard<std::mutex> adapters_lock(lora_adapters_mutex_);
    const auto adapter_it = lora_adapters_.find(adapter_id);
    if (adapter_it == lora_adapters_.end()) {
        return;
    }

    auto& entry = adapter_it->second;
    if (entry.path == path && entry.artifact_digest == artifact_digest &&
        (entry.model_id.empty() || entry.model_id == model_id)) {
        if (std::bit_cast<std::uint32_t>(entry.scale) ==
            std::bit_cast<std::uint32_t>(scale)) {
            entry.loaded_model_ids.insert(model_id);
        }
    }
}

/**
 * @brief Unload Lo RAAdapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] model_id Identifier of the model.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::debug(), erase(), empty(), emplace_back(), unloadLoRA().
 */
bool InferenceEngineEnhanced::unloadLoRAAdapter(
    const std::string& adapter_id,
    const std::string& model_id
) {
    // Remove registration first
    {
        std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
        auto it = lora_adapters_.find(adapter_id);
        if (it == lora_adapters_.end()) {
            spdlog::debug("unloadLoRAAdapter: '{}' not registered", adapter_id);
            return false;
        }
        lora_adapters_.erase(it);
    }

    // Propagate unload to model plugin(s)
    std::vector<std::pair<std::string, std::shared_ptr<ILLMPlugin>>> targets;
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        for (const auto& [id, info] : models_) {
            if (model_id.empty() || id == model_id) {
                targets.emplace_back(id, info.plugin);
            }
        }
    }

    for (const auto& [mid, plugin] : targets) {
        if (plugin) {
            if (plugin->unloadLoRA(adapter_id)) {
                spdlog::info("Hot-unloaded LoRA adapter '{}' from model '{}'",
                             adapter_id, mid);
            } else {
                spdlog::debug("LoRA adapter '{}' was not loaded on model '{}'",
                              adapter_id, mid);
            }
        }
    }

    return true;
}

std::vector<LoRAInfo> InferenceEngineEnhanced::getLoadedLoRAAdapters() const {
    /**
     * @brief Lock.
     * @param[in] lora_adapters_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
    std::vector<LoRAInfo> result = {};

    result.reserve(lora_adapters_.size());
    for (const auto& [id, entry] : lora_adapters_) {
        LoRAInfo info;
        info.id = id;
        // lora_id and adapter_id are documented aliases of id in LoRAInfo
        // (see llm_plugin_interface.h) — populate all three for compatibility.
        info.lora_id = id;
        info.adapter_id = id;
        info.path = entry.path;
        info.scale = entry.scale;
        info.base_model = entry.model_id;
        info.base_model_id = entry.model_id;
        info.is_loaded = true;
        result.push_back(std::move(info));
    }
    return result;
}

/**
 * @brief Set Model Quota.
 * @param[in] model_id Identifier of the model.
 * @param[in] quota Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), find(), end(), spdlog::info().
 */
void InferenceEngineEnhanced::setModelQuota(
    const std::string& model_id,
    const ModelResourceQuota& quota
) {
    std::lock_guard<std::mutex> lock(models_mutex_);
    auto it = models_.find(model_id);
    if (it == models_.end()) {
        throw std::invalid_argument("Model not registered: " + model_id);
    }
    it->second.quota = quota;
    spdlog::info("Set resource quota for model '{}': max_concurrent={}, max_memory_mb={}",
                 model_id, quota.max_concurrent_requests, quota.max_memory_mb);
}

InferenceEngineEnhanced::ModelResourceQuota InferenceEngineEnhanced::getModelQuota(
    const std::string& model_id
) const {
    /**
     * @brief Lock.
     * @param[in] models_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(models_mutex_);
    auto it = models_.find(model_id);
    if (it == models_.end()) {
        return ModelResourceQuota{};
    }
    return it->second.quota;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Inference Submission ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: std::chrono::steady_clock::now(), get_future(), share(), lock(), size(), stats_lock(), push(), req_lock().
 */

void InferenceEngineEnhanced::admitRequest(
    const EnhancedInferenceRequest& request,
    const std::shared_ptr<TrackedRequest>& tracked
) {
    try {
        tracked->request = request;
        tracked->deadline = std::chrono::steady_clock::now() + request.timeout;
        tracked->selected_model_id =
            selectModel(request, tracked->selected_plan);

        {
            std::lock_guard<std::mutex> lock(models_mutex_);
            const auto model = models_.find(tracked->selected_model_id);
            if (model == models_.end() || !model->second.is_available ||
                (!model->second.plugin &&
                 model->second.runtime_slot_id.empty())) {
                throw InferenceAdmissionRejected(
                    "Selected model is unavailable before queue admission");
            }
            const bool is_runtime = !model->second.runtime_slot_id.empty();
            if (is_runtime) {
                if (request.runtime_slot_id.empty() ||
                    request.runtime_slot_id != model->second.runtime_slot_id) {
                    throw InferenceAdmissionRejected(
                        "Runtime slot is absent or mismatches the selected model");
                }
                tracked->selected_runtime_slot_id =
                    model->second.runtime_slot_id;
            } else if (!request.runtime_slot_id.empty()) {
                throw InferenceAdmissionRejected(
                    "Runtime slot was supplied for a non-runtime model");
            }
            tracked->selected_plugin = model->second.plugin;
            const auto generation = model_cache_generations_.find(
                tracked->selected_model_id);
            if (generation == model_cache_generations_.end()) {
                throw InferenceAdmissionRejected(
                    "Selected model generation is unavailable");
            }
            tracked->selected_model_generation = generation->second;
        }

        ILLMPlugin* tokenizer_plugin = tracked->selected_plugin.get();
        RuntimeSlotUse token_use;
        if (!tracked->selected_runtime_slot_id.empty()) {
            if (!runtime_manager_) {
                throw InferenceAdmissionRejected(
                    "Runtime slot manager is unavailable");
            }
            token_use = runtime_manager_->acquireForSlot(
                tracked->selected_runtime_slot_id);
            if (!token_use.active() ||
                token_use.identity().runtime_slot_id !=
                    tracked->selected_runtime_slot_id ||
                token_use.identity().model_id != tracked->selected_model_id) {
                throw InferenceAdmissionRejected(
                    "Runtime slot is absent or identity-mismatched at admission");
            }
            tokenizer_plugin = token_use.plugin();
        }
        auto* tokenizer =
            dynamic_cast<ILLMPluginTokenizerExtensionV1*>(tokenizer_plugin);
        if (!tokenizer ||
            tokenizer->tokenizerExtensionVersion() !=
                ILLMPluginTokenizerExtensionV1::kExtensionVersion) {
            throw InferenceAdmissionRejected(
                "Selected model plugin does not provide tokenizer extension v1");
        }

        tracked->prompt_token_ids =
            tokenizer->tokenizeForRequestV1(request.base_request.prompt, false);
        if (request.base_request.system_prompt) {
            tracked->system_prompt_token_ids =
                tokenizer->tokenizeForRequestV1(
                    *request.base_request.system_prompt, false);
        }

        if (tracked->system_prompt_token_ids.size() >
            std::numeric_limits<size_t>::max() -
                tracked->prompt_token_ids.size()) {
            throw InferenceAdmissionRejected(
                "Exact request token count overflow");
        }
        tracked->admitted_token_count =
            tracked->prompt_token_ids.size() +
            tracked->system_prompt_token_ids.size();
        if (tracked->admitted_token_count >
            config_.max_tokens_per_batch) {
            throw InferenceAdmissionRejected(
                "Exact request token count exceeds max_tokens_per_batch: " +
                std::to_string(tracked->admitted_token_count) + " > " +
                std::to_string(config_.max_tokens_per_batch));
        }
    } catch (const ModelSelectionFailure&) {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        ++stats_.rejected_requests;
        throw;
    } catch (const InferenceAdmissionRejected&) {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        ++stats_.rejected_requests;
        throw;
    } catch (const std::exception& e) {
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            ++stats_.rejected_requests;
        }
        throw InferenceAdmissionRejected(
            "Exact request tokenization failed: " + std::string(e.what()));
    }
}

InferenceHandle InferenceEngineEnhanced::submit(const EnhancedInferenceRequest& request) {
    auto tracked = std::make_shared<TrackedRequest>();
    admitRequest(request, tracked);
    // cancel_token is default-initialised to false in TrackedRequest
    
    auto future = tracked->promise.get_future().share();
    
    {
        std::unique_lock<std::mutex> lock(queue_mutex_);
        
        // Check queue capacity
        if (request_queue_.size() >= config_.max_queue_size) {
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.rejected_requests++;
            }
            throw std::runtime_error("Request queue full");
        }
        
        request_queue_.push(tracked);
        
        // Track request
        {
            std::lock_guard<std::mutex> req_lock(requests_mutex_);
            tracked_requests_[request.request_id] = tracked;
        }
        
        {
            std::lock_guard<std::mutex> stats_lock(stats_mutex_);
            stats_.total_requests++;
            stats_.current_queue_size = request_queue_.size();
        }
    }
    
    queue_cv_.notify_one();
    
    // Share the cancel token with the handle so InferenceHandle::cancel()
    // propagates directly to this tracked request.
    return InferenceHandle(request.request_id, future, tracked->cancel_token);
}

std::string InferenceEngineEnhanced::submitAsync(
    const EnhancedInferenceRequest& request,
    std::function<void(const InferenceResponse&)> callback
) {
    auto tracked = std::make_shared<TrackedRequest>();
    admitRequest(request, tracked);
    tracked->callback = callback;
    
    {
        /**
         * @brief Lock.
         * @param[in] queue_mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::mutex> lock(queue_mutex_);
        
        if (request_queue_.size() >= config_.max_queue_size) {
            {
                /**
                 * @brief Stats lock.
                 * @param[in] stats_mutex_ Input parameter.
                 * @return Return value.
                 */
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.rejected_requests++;
            }
            throw std::runtime_error("Request queue full");
        }
        
        request_queue_.push(tracked);
        
        {
            /**
             * @brief Req lock.
             * @param[in] requests_mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> req_lock(requests_mutex_);
            tracked_requests_[request.request_id] = tracked;
        }
        
        {
            /**
             * @brief Stats lock.
             * @param[in] stats_mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> stats_lock(stats_mutex_);
            stats_.total_requests++;
            stats_.current_queue_size = request_queue_.size();
        }
    }
    
    queue_cv_.notify_one();
    
    return request.request_id;
}

/**
 * @brief Submit Streaming.
 * @param[in] request Input parameter.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: std::chrono::steady_clock::now(), std::move(), load(), compare_exchange_strong(), get_future(), share(), lock(), size().
 */
InferenceHandle InferenceEngineEnhanced::submitStreaming(
    const EnhancedInferenceRequest& request,
    TokenCallback                   callback
) {
    auto tracked     = std::make_shared<TrackedRequest>();
    admitRequest(request, tracked);
    // cancel_token is default-initialised to false in TrackedRequest

    // Wrap the TokenCallback so each decoded token is delivered with
    // is_final=false, and the final sentinel (is_final=true, empty token)
    // is fired exactly once regardless of whether the stream ends normally
    // or via cancellation.
    auto fired_final  = std::make_shared<std::atomic<bool>>(false);
    auto cb           = std::make_shared<TokenCallback>(std::move(callback));

    tracked->request.base_request.stream_callback =
        [cb, cancel_token = tracked->cancel_token, fired_final](const std::string& token) {
            if (cancel_token->load(std::memory_order_acquire)) {
                bool expected = false;
                if (fired_final->compare_exchange_strong(
                        expected, true, std::memory_order_acq_rel)) {
                    (*cb)(std::string_view{}, /*is_final=*/true);
                }
                return;
            }
            (*cb)(std::string_view{token}, /*is_final=*/false);
        };

    // Completion callback: fires the final sentinel when the batch step
    // completes (covers the non-cancelled path).
    tracked->callback =
        [cb, fired_final](const InferenceResponse&) {
            bool expected = false;
            if (fired_final->compare_exchange_strong(
                    expected, true, std::memory_order_acq_rel)) {
                (*cb)(std::string_view{}, /*is_final=*/true);
            }
        };

    auto future = tracked->promise.get_future().share();

    {
        std::unique_lock<std::mutex> lock(queue_mutex_);

        if (request_queue_.size() >= config_.max_queue_size) {
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.rejected_requests++;
            }
            throw std::runtime_error("Request queue full");
        }

        request_queue_.push(tracked);

        {
            std::lock_guard<std::mutex> req_lock(requests_mutex_);
            tracked_requests_[request.request_id] = tracked;
        }

        {
            std::lock_guard<std::mutex> stats_lock(stats_mutex_);
            stats_.total_requests++;
            stats_.current_queue_size = request_queue_.size();
        }
    }

    queue_cv_.notify_one();

    // Share the cancel token with the handle so InferenceHandle::cancel()
    // propagates directly to this tracked request.
    return InferenceHandle(request.request_id, future, tracked->cancel_token);
}

/**
 * @brief Cancel.
 * @param[in] request_id Identifier of the request.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), store(), set_exception(), std::make_exception_ptr(), std::runtime_error(), THEMIS_WARN().
 */
bool InferenceEngineEnhanced::cancel(const std::string& request_id) {
    std::lock_guard<std::mutex> lock(requests_mutex_);
    
    auto it = tracked_requests_.find(request_id);
    if (it == tracked_requests_.end()) {
        return false;
    }
    
    // Signal the cancel token first so any in-flight streaming stops.
    it->second->cancel_token->store(true, std::memory_order_release);

    // Set exception in promise
    try {
        it->second->promise.set_exception(
            std::make_exception_ptr(std::runtime_error("Request cancelled"))
        );
    } catch (...) {
        THEMIS_WARN("inference_engine_enhanced: unhandled exception caught");
        // Promise already satisfied
    }
    
    tracked_requests_.erase(it);
    
    spdlog::debug("Cancelled request: {}", request_id);
    return true;
}

/**
 * @brief Reprioritize.
 * @param[in] request_id Identifier of the request.
 * @param[in] new_priority Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::debug().
 */
bool InferenceEngineEnhanced::reprioritize(const std::string& request_id, int new_priority) {
    std::lock_guard<std::mutex> lock(requests_mutex_);
    
    auto it = tracked_requests_.find(request_id);
    if (it == tracked_requests_.end()) {
        return false;
    }
    
    it->second->request.priority = new_priority;
    
    spdlog::debug("Reprioritized request {} to priority {}", request_id, new_priority);
    return true;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Cache Management ═══════════════════════════════════════════════════════════
 * @details Calls: get(), clear(), spdlog::info().
 */

void InferenceEngineEnhanced::clearCache() {
    auto* cache = prefix_cache_.get();
    if (!cache) {
        return;
    }
    cache->clear();
    spdlog::info("Cleared inference cache");
}

/**
 * @brief Prewarm Cache.
 * @param[in] common_prompts Input parameter.
 * @details Prewarm entries use no fabricated token IDs; they remain
 *          exact-key-only because no generated response is stored.
 */
void InferenceEngineEnhanced::prewarmCache(const std::vector<std::string>& common_prompts) {
    auto* cache = prefix_cache_.get();
    if (!cache || !config_.enable_context_caching) {
        return;
    }

    spdlog::info("Prewarming cache with {} common prompts",common_prompts.size());

    size_t warmed = 0;
    for (const auto& prompt : common_prompts) {
        // Compute real embedding for embedding-based similarity lookup
        std::vector<float> embedding = computeEmbeddingForCache(prompt);

        // No selected runtime is available during prewarm, so do not fabricate
        // token IDs. No generated response is available either; the entry is
        // useful only for exact-key prefix-cache state.
        cache->put(prompt, {}, embedding, {});
        ++warmed;

        spdlog::debug("  Prewarmed prompt (length: {}, embedding dim={})",
                      prompt.length(), embedding.size());
    }

    spdlog::info("Cache prewarming complete: {}/{} prompts stored", warmed,common_prompts.size());
}

// ═══════════════════════════════════════════════════════════
// Statistics and Monitoring
// ═══════════════════════════════════════════════════════════

InferenceEngineEnhanced::Statistics InferenceEngineEnhanced::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    
    auto stats = stats_;
    
    // Calculate cache hit rate
    size_t total_cache_ops = stats.cache_hits + stats.cache_misses;
    if (total_cache_ops > 0) {
        stats.cache_hit_rate = static_cast<double>(stats.cache_hits) / total_cache_ops;
    }
    
    // Calculate load balance fairness (1.0 = perfectly balanced)
    if (!stats.requests_per_model.empty()) {
        double mean = 0.0;
        for (const auto& [model, count] : stats.requests_per_model) {
            mean += count;
        }
        mean /= static_cast<double>(stats.requests_per_model.size());
        
        double variance = 0.0;
        for (const auto& [model, count] : stats.requests_per_model) {
            variance += (count - mean) * (count - mean);
        }
        variance /= static_cast<double>(stats.requests_per_model.size());
        
        // Fairness: 1 - (stddev / mean), closer to 1 is more fair
        if (mean > 0) {
            stats.load_balance_fairness = 1.0 - (std::sqrt(variance) / mean);
        }
    }
    
    // Calculate percentiles
    if (!latency_samples_.empty()) {
        std::vector<double> sorted = latency_samples_;
        std::sort(sorted.begin(), sorted.end());
        
        size_t p95_idx = static_cast<size_t>(sorted.size() * 0.95);
        size_t p99_idx = static_cast<size_t>(sorted.size() * 0.99);
        
        stats.p95_latency_ms = sorted[std::min(p95_idx, sorted.size() - 1)];
        stats.p99_latency_ms = sorted[std::min(p99_idx, sorted.size() - 1)];
    }

    // Compute tokens/sec based on wall-clock elapsed time.
    double elapsed_s = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - engine_start_time_).count();
    if (elapsed_s > 0.0) {
        stats.tokens_per_second =
            static_cast<double>(stats.total_tokens_generated) / elapsed_s;
    }
    
    return stats;
}

json InferenceEngineEnhanced::getDetailedMetrics() const {
    auto stats = getStatistics();
    
    json metrics;
    
    // Cache metrics
    metrics["cache"]["hit_rate"] = stats.cache_hit_rate;
    metrics["cache"]["hits"] = stats.cache_hits;
    metrics["cache"]["misses"] = stats.cache_misses;
    metrics["cache"]["cache_miss"] = stats.cache_misses;
    metrics["cache"]["tokens_saved"] = stats.tokens_saved_by_cache;
    
    // Batch metrics
    metrics["batch"]["total_batches"] = stats.total_batches;
    metrics["batch"]["avg_size"] = stats.avg_batch_size;
    metrics["batch"]["max_size"] = stats.max_batch_size_seen;
    metrics["batch"]["throughput_improvement"] = stats.throughput_improvement;
    
    // Queue metrics
    metrics["queue"]["total_requests"] = stats.total_requests;
    metrics["queue"]["completed"] = stats.completed_requests;
    metrics["queue"]["timed_out"] = stats.timed_out_requests;
    metrics["queue"]["rejected"] = stats.rejected_requests;
    metrics["queue"]["current_size"] = stats.current_queue_size;
    
    // Load balancing
    metrics["load_balance"]["fairness"] = stats.load_balance_fairness;
    metrics["load_balance"]["requests_per_model"] = stats.requests_per_model;
    metrics["load_balance"]["avg_latency_per_model"] = stats.avg_latency_per_model;
    
    // Performance
    metrics["performance"]["avg_latency_ms"] = stats.avg_latency_ms;
    metrics["performance"]["p95_latency_ms"] = stats.p95_latency_ms;
    metrics["performance"]["p99_latency_ms"] = stats.p99_latency_ms;
    metrics["performance"]["tokens_per_second"] = stats.tokens_per_second;

    // Speculative decoding
    metrics["speculative"]["enabled"] = config_.enable_speculative_decoding;
    metrics["speculative"]["draft_tokens_total"] = stats.speculative_draft_tokens_total;
    metrics["speculative"]["drafted_tokens"] = stats.speculative_draft_tokens_total;
    metrics["speculative"]["accepted_tokens"]    = stats.speculative_accepted_tokens;
    metrics["speculative"]["rejected_tokens"]    = stats.speculative_rejected_tokens;
    metrics["speculative"]["avg_acceptance_rate"] = stats.speculative_avg_acceptance_rate;
    metrics["speculative"]["accept_rate"] = stats.speculative_avg_acceptance_rate;
    metrics["speculative"]["steps"]              = stats.speculative_steps;
    metrics["feature_flags"]["lookup_decoding"] = config_.enable_lookup_decoding;

    // Lookup decoder statistics (if enabled)
    if (lookup_decoder_) {
        const auto ls = lookup_decoder_->getStats();
        metrics["lookup_decoding"]["probe_calls"]           = ls.total_probe_calls;
        metrics["lookup_decoding"]["hits"]                  = ls.total_hits;
        metrics["lookup_decoding"]["hit_rate"]              = ls.hit_rate();
        metrics["lookup_decoding"]["draft_tokens_proposed"] = ls.total_draft_tokens_proposed;
    } else {
        metrics["lookup_decoding"]["probe_calls"]           = 0;
        metrics["lookup_decoding"]["hits"]                  = 0;
        metrics["lookup_decoding"]["hit_rate"]              = 0.0;
        metrics["lookup_decoding"]["draft_tokens_proposed"] = 0;
    }
    
    return metrics;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Lifecycle ═══════════════════════════════════════════════════════════
 * @details Calls: load(), store(), emplace_back(), spdlog::info(), numThreads(), std::thread().
 */

void InferenceEngineEnhanced::start() {
    if (running_.load(std::memory_order_acquire)) {
        return;
    }

    running_.store(true, std::memory_order_release);

    if (shared_pool_) {
        // ── Shared-pool path: one batch-coordinator thread ────────────
        // The coordinator forms batches from the internal queue and submits
        // processBatch() tasks to the shared pool.  Actual inference is
        // executed by the pool's worker threads, which may be shared with
        // AsyncInferenceEngine.
        worker_threads_.emplace_back(
            &InferenceEngineEnhanced::batchCoordinatorLoop, this);
        spdlog::info("Enhanced Inference Engine started with shared worker pool "
                     "({} threads, 1 batch coordinator)",
                     shared_pool_->numThreads());
    } else {
        // ── Private-worker path (original behaviour) ──────────────────
        for (size_t i = 0; i < config_.num_worker_threads; ++i) {
            worker_threads_.emplace_back(
                &InferenceEngineEnhanced::workerLoop, this, i);
        }
        spdlog::info("Enhanced Inference Engine started with {} private workers",
                     config_.num_worker_threads);
    }

    // Timeout monitor runs in both cases
    timeout_thread_ = std::thread(
        &InferenceEngineEnhanced::timeoutMonitorLoop, this);
}

/**
 * @brief Shutdown.
 * @details Calls: load(), spdlog::info(), store(), notify_all(), joinable(), themis::utils::joinThreadWithin(), spdlog::warn(), clear().
 */
void InferenceEngineEnhanced::shutdown() {
    if (!running_.load(std::memory_order_acquire)) {
        return;
    }
    
    spdlog::info("Shutting down Enhanced Inference Engine...");
    
    running_.store(false, std::memory_order_release);
    queue_cv_.notify_all();
    
    // Join worker threads
    for (auto& thread : worker_threads_) {
        if (thread.joinable()) {
            if (!themis::utils::joinThreadWithin(thread)) {
                spdlog::warn("Worker thread did not join within timeout, continuing shutdown");
            }
        }
    }
    worker_threads_.clear();
    
    // Join timeout thread
    if (timeout_thread_.joinable()) {
        if (!themis::utils::joinThreadWithin(timeout_thread_)) {
            spdlog::warn("Timeout thread did not join within timeout, continuing shutdown");
        }
    }
    
    spdlog::info("Enhanced Inference Engine shutdown complete");
}

bool InferenceEngineEnhanced::isRunning() const {
    return running_.load(std::memory_order_acquire);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Worker Loop ═══════════════════════════════════════════════════════════
 * @param[in] worker_id Identifier of the worker.
 * @details Calls: spdlog::debug(), load(), lock(), std::chrono::steady_clock::now(), std::chrono::milliseconds(), wait_until(), empty(), formBatch().
 */

void InferenceEngineEnhanced::workerLoop(size_t worker_id) {
    spdlog::debug("Worker {} started", worker_id);
    
    while (running_.load(std::memory_order_acquire)) {
        std::vector<std::shared_ptr<TrackedRequest>> batch;
        
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            
            // Wait for work or batch timeout
            auto wait_until = std::chrono::steady_clock::now() + 
                             std::chrono::milliseconds(config_.batch_timeout_ms);
            
            queue_cv_.wait_until(lock, wait_until, [this] {
                return !request_queue_.empty() || !running_.load(std::memory_order_acquire);
            });
            
            if (!running_.load(std::memory_order_acquire) && request_queue_.empty()) {
                break;
            }
            
            // Form batch
            if (config_.enable_batch_processing) {
                batch = formBatch();
            } else if (!request_queue_.empty()) {
                batch.push_back(request_queue_.front());
                request_queue_.pop();
            }
            
            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.current_queue_size = request_queue_.size();
            }
        }
        
        if (!batch.empty()) {
            processBatch(batch);
        }
    }
    
    spdlog::debug("Worker {} stopped", worker_id);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Batch Coordinator (shared-pool path) ═══════════════════════════════════════════════════════════
 * @details Calls: spdlog::debug(), load(), lock(), std::chrono::steady_clock::now(), std::chrono::milliseconds(), wait_until(), empty(), formBatch().
 */

void InferenceEngineEnhanced::batchCoordinatorLoop() {
    spdlog::debug("InferenceEngineEnhanced batch coordinator started");

    while (running_.load(std::memory_order_acquire)) {
        std::vector<std::shared_ptr<TrackedRequest>> batch;

        {
            std::unique_lock<std::mutex> lock(queue_mutex_);

            auto wait_until = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(config_.batch_timeout_ms);

            queue_cv_.wait_until(lock, wait_until, [this] {
                return !request_queue_.empty() || !running_.load(std::memory_order_acquire);
            });

            if (!running_.load(std::memory_order_acquire) && request_queue_.empty()) {
                break;
            }

            if (config_.enable_batch_processing) {
                batch = formBatch();
            } else if (!request_queue_.empty()) {
                batch.push_back(request_queue_.front());
                request_queue_.pop();
            }

            {
                std::lock_guard<std::mutex> stats_lock(stats_mutex_);
                stats_.current_queue_size = request_queue_.size();
            }
        }

        if (!batch.empty()) {
            // Determine scheduling priority from the highest-priority request
            // in the batch so the shared pool schedules this work correctly.
            int max_priority = 0;
            for (const auto& req : batch) {
                max_priority = std::max(max_priority, req->request.priority);
            }

            shared_pool_->submit(
                [this, b = std::move(batch)]() { processBatch(b); },
                max_priority
            );
        }
    }

    spdlog::debug("InferenceEngineEnhanced batch coordinator stopped");
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Timeout Monitoring ═══════════════════════════════════════════════════════════
 * @details Calls: spdlog::debug(), load(), checkAndHandleTimeouts(), std::this_thread::sleep_for(), std::chrono::milliseconds().
 */

void InferenceEngineEnhanced::timeoutMonitorLoop() {
    spdlog::debug("Timeout monitor started");
    
    while (running_.load(std::memory_order_acquire)) {
        checkAndHandleTimeouts();
        
        // Brief sleep to avoid busy-waiting while still being responsive
        // NOTE: This polling approach is acceptable for monitoring threads.
        // For high-frequency systems, consider using condition variables or event-driven timeouts.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    
    spdlog::debug("Timeout monitor stopped");
}

/**
 * @brief Check And Handle Timeouts.
 * @details Calls: std::chrono::steady_clock::now(), lock(), load(), push_back(), spdlog::warn(), find(), end(), store().
 */
void InferenceEngineEnhanced::checkAndHandleTimeouts() {
    auto now = std::chrono::steady_clock::now();
    std::vector<std::string> timed_out;
    
    {
        std::lock_guard<std::mutex> lock(requests_mutex_);
        
        for (auto& [id, tracked] : tracked_requests_) {
            // Skip requests that are already cancelled
            if (tracked->cancel_token->load(std::memory_order_acquire)) {
              continue;
            }
            if (now >= tracked->deadline) {
                timed_out.push_back(id);
            }
        }
    }
    
    // Handle timed out requests
    for (const auto& id : timed_out) {
        spdlog::warn("Request {} timed out", id);
        
        std::lock_guard<std::mutex> lock(requests_mutex_);
        auto it = tracked_requests_.find(id);
        if (it != tracked_requests_.end()) {
            // Signal cancel token to stop any in-flight streaming
            it->second->cancel_token->store(true, std::memory_order_release);

            try {
                InferenceResponse timeout_response;
                timeout_response.text = "";
                timeout_response.model_id = "";
                
                if (it->second->callback) {
                    it->second->callback(timeout_response);
                }
                
                it->second->promise.set_value(timeout_response);
            } catch (...) {
                THEMIS_WARN("inference_engine_enhanced: unhandled exception caught");
                // Promise already satisfied
            }
            
            tracked_requests_.erase(it);
            recordRequestTimeout();
        }
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Batch Processing ═══════════════════════════════════════════════════════════
 * @param[in] batch Input parameter.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: spdlog::debug(), size(), std::chrono::steady_clock::now(), load(), callback(), set_exception(), std::make_exception_ptr(), lock().
 */

void InferenceEngineEnhanced::processBatch(
    const std::vector<std::shared_ptr<TrackedRequest>>& batch
) {
    // Thread-safe: member accesses protected by respective mutexes
    spdlog::debug("Processing batch of {} requests",batch.size());
    
    auto batch_start = std::chrono::steady_clock::now();
    
    for (const auto& tracked : batch) {
        auto& req = tracked->request;
        
        try {
            // Skip cancelled requests
            if (tracked->cancel_token->load(std::memory_order_acquire)) {
                spdlog::debug("Skipping cancelled request {}", req.request_id);
                // Fire the completion callback only for streaming requests so
                // that their is_final=true sentinel is delivered.  For
                // non-streaming submitAsync() requests the callback is the
                // user's completion handler; calling it with an empty response
                // here would be unexpected and misleading.
                if (tracked->request.base_request.stream_callback && tracked->callback) {
                    try { tracked->callback(InferenceResponse{}); } catch (...) {}
                }
                try {
                    tracked->promise.set_exception(
                        std::make_exception_ptr(
                            std::runtime_error("Request cancelled")));
                } catch (...) {}
                std::lock_guard<std::mutex> lock(requests_mutex_);
                tracked_requests_.erase(req.request_id);
                continue;
            }

            auto req_start = std::chrono::steady_clock::now();

            // Selection, placement and tokenizer identity were resolved before
            // queue insertion. Re-resolving here could admit different models
            // and invalidate the exact token budget.
            const std::optional<InferencePlacementPlan> selected_plan =
                tracked->selected_plan;
            const std::string model_id = tracked->selected_model_id;
            const std::uint64_t model_generation =
                tracked->selected_model_generation;
            RuntimeSlotUse runtime_use;
            if (!tracked->selected_runtime_slot_id.empty()) {
                {
                    std::lock_guard<std::mutex> lock(models_mutex_);
                    const auto model = models_.find(model_id);
                    const auto generation =
                        model_cache_generations_.find(model_id);
                    if (model == models_.end() || !model->second.is_available ||
                        model->second.runtime_slot_id !=
                            tracked->selected_runtime_slot_id ||
                        generation == model_cache_generations_.end() ||
                        generation->second != model_generation) {
                        throw std::runtime_error(
                            "Selected runtime model changed after queue admission");
                    }
                }
                if (!runtime_manager_) {
                    throw std::runtime_error(
                        "Runtime slot manager is unavailable");
                }
                runtime_use = runtime_manager_->acquireForSlot(
                    tracked->selected_runtime_slot_id);
                if (!runtime_use.active() ||
                    runtime_use.identity().runtime_slot_id !=
                        tracked->selected_runtime_slot_id ||
                    runtime_use.identity().model_id != model_id) {
                    throw std::runtime_error(
                        "Runtime slot is absent or identity-mismatched");
                }
            }
            InferenceRequest cache_request = req.base_request;
            cache_request.model_id = selected_plan
                ? selected_plan->model_id : model_id;
            if (selected_plan) {
                cache_request.placement_plan = selected_plan;
            }
            
            // Check cache first
            std::optional<std::string> cache_key;
            std::optional<InferenceResponse> cached_response = {};

            if (config_.enable_context_caching && req.allow_caching) {
                cache_key = makeAdapterCacheKey(cache_request, model_generation);
                cached_response = checkCache(cache_request, cache_key);
                
                if (cached_response) {
                    spdlog::debug("Cache hit for request {}", req.request_id);
                    
                    // Deliver cached response
                    if (tracked->callback) {
                        tracked->callback(*cached_response);
                    }
                    tracked->promise.set_value(*cached_response);
                    
                    auto req_end = std::chrono::steady_clock::now();
                    double latency = std::chrono::duration<double, std::milli>(
                        req_end - req_start).count();
                    
                    recordRequestCompletion(latency, "cache");
                    continue;
                }
            }
            
            // Get model plugin
            std::shared_ptr<ILLMPlugin> plugin = tracked->selected_plugin;
            {
                std::lock_guard<std::mutex> lock(models_mutex_);
                auto it = models_.find(model_id);
                const auto generation_it =
                    model_cache_generations_.find(model_id);
                if (it == models_.end() || !it->second.is_available ||
                    it->second.runtime_slot_id !=
                        tracked->selected_runtime_slot_id ||
                    (!tracked->selected_runtime_slot_id.empty()
                        ? false
                        : it->second.plugin != plugin) ||
                    generation_it == model_cache_generations_.end() ||
                    generation_it->second != model_generation) {
                    throw std::runtime_error(
                        "Selected model changed after queue admission");
                }
                ++it->second.active_requests;
            }
            // Installed immediately after accounting the active request, so
            // runtime acquisition failures cannot leak the quota slot.
            ScopedDbConnection active_guard([this, model_id]() noexcept {
                std::lock_guard<std::mutex> lock(models_mutex_);
                auto active = models_.find(model_id);
                if (active != models_.end() &&
                    active->second.active_requests > 0) {
                    active->second.active_requests--;
                }
            });
            if (!tracked->selected_runtime_slot_id.empty()) {
                plugin = std::shared_ptr<ILLMPlugin>(
                    runtime_use.plugin(), [](ILLMPlugin*) {});
            }
            if (!plugin) {
                throw std::runtime_error("No available model for request");
            }

            // Re-snapshot adapter identity after resolving the plugin that will
            // execute this request; a model swap may have raced with cache lookup.
            if (config_.enable_context_caching && req.allow_caching) {
                cache_key = makeAdapterCacheKey(cache_request, model_generation);
            }

            // Validate requested LoRA adapter (if any) is registered.  Fail closed:
            // a request naming an adapter must never be served by the bare base model.
            if (req.base_request.lora_adapter_id.has_value() &&
                !req.base_request.lora_adapter_id->empty()) {
                const auto& aid = *req.base_request.lora_adapter_id;
                bool known = false;
                {
                    std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
                    known = lora_adapters_.find(aid) != lora_adapters_.end();
                }
                if (!known) {
                    spdlog::error("Request {} references unknown LoRA adapter '{}'; rejecting",
                                  req.request_id, aid);
                    throw std::runtime_error("Unknown LoRA adapter '" + aid + "'");
                }
            }

            // Build an effective request that wraps the stream_callback so
            // cancellation is propagated at every token boundary.
            InferenceRequest effective_request = req.base_request;
            effective_request.model_id = selected_plan
                ? selected_plan->model_id : model_id;
            if (selected_plan) {
                effective_request.placement_plan = selected_plan;
            }
            if (!effective_request.metadata.is_object()) {
                effective_request.metadata = json::object();
            }
            auto raid_sharding = effective_request.metadata.value("raid_sharding", json::object());
            if (!req.shard_routing_key.empty()) {
                raid_sharding["routing_key"] = req.shard_routing_key;
            }
            if (!req.target_instance_ids.empty()) {
                raid_sharding["target_instance_ids"] = req.target_instance_ids;
            }
            // Keep this boolean always present so downstream coordinators can
            // distinguish "explicitly disabled" from "field omitted".
            raid_sharding["allow_cross_instance_batching"] = req.allow_cross_instance_batching;
            effective_request.metadata["raid_sharding"] = std::move(raid_sharding);
            auto deadline = tracked->deadline;
            if (effective_request.deadline < deadline) {
                deadline = effective_request.deadline;
            }
            effective_request.deadline = deadline;
            effective_request.additional_cancellation_tokens.push_back(
                tracked->cancel_token);
            if (effective_request.stream_callback) {
                auto original_cb = std::move(effective_request.stream_callback);
                effective_request.stream_callback =
                    [original_cb, cancel_token = tracked->cancel_token, deadline](const std::string& token) {
                    if (cancel_token->load(std::memory_order_acquire)) {
                      return;
                    }
                    if (deadline != std::chrono::steady_clock::time_point{} &&
                        std::chrono::steady_clock::now() >= deadline) {
                        cancel_token->store(true, std::memory_order_release);
                        return;
                    }
                    original_cb(token);
                };
            }
            
            // Execute inference — use speculative decoding when:
            // 1. Enabled in config and the decoder is initialised.
            // 2. A draft model is registered.
            // 3. The request has no grammar constraints (speculative decoding
            //    cannot efficiently speculate grammar-constrained states).
            struct SelfRAGExecution {
                bool enabled = false;
                bool used_rag_context = false;
                std::string query;
                themis::rag::SelfRAGResult result;
                std::optional<RAGContext> rag_context;
            } self_rag;

            InferenceResponse response;
            bool used_speculative = false;

            const bool grammar_active =
                req.base_request.grammar_type.has_value() ||
                req.base_request.grammar_ebnf.has_value() ||
                req.base_request.json_schema.has_value() ||
                !req.base_request.tools.empty();

            // ── RAID fan-out: delegate to federated backend when requested ──
            // If a federated backend is attached and the request lists specific
            // target instances, delegate the request instead of running locally.
            // Merge strategy: first-wins (first successful instance result).
            {
                std::shared_ptr<IFederatedInferenceBackend> fed_backend;
                {
                    std::lock_guard<std::mutex> fb_lock(federated_backend_mutex_);
                    fed_backend = federated_backend_;
                }

                if (fed_backend && !req.target_instance_ids.empty()) {
                    spdlog::debug("InferenceEngineEnhanced: delegating request '{}' "
                                  "to federated backend ({} instance(s))",
                                  req.request_id,req.target_instance_ids.size());

                    const auto fan_results =
                        fed_backend->execute(req.target_instance_ids, effective_request);

                    // First-wins merge: pick first successful result.
                    bool merged = false;
                    for (const auto& fr : fan_results) {
                        if (fr.success) {
                            response = fr.response;
                            response.metadata["fan_out_instance"] = fr.instance_id;
                            response.metadata["fan_out_total"]    = fan_results.size();
                            merged = true;
                            break;
                        }
                    }

                    if (!merged) {
                        // All instances failed — build aggregated error and fan-out
                        // telemetry so downstream callers can classify the failure.
                        std::string agg = {};
                        std::vector<json> failure_envelope;
                        int total_attempts = 0;
                        for (const auto& fr : fan_results) {
                            total_attempts += std::max(1, fr.attempts);
                            failure_envelope.push_back(json::object({
                                {"instance_id", fr.instance_id},
                                {"error_code", fr.error_code},
                                {"error", fr.error},
                                {"attempts", fr.attempts},
                                {"dispatch_time_ms", fr.dispatch_time_ms}
                            }));
                            agg += "[" + fr.instance_id + ": " + fr.error_code + " (" + fr.error + ")] ";
                        }

                        if (!response.metadata.is_object()) {
                            response.metadata = json::object();
                        }
                        response.metadata["fan_out_total"] = static_cast<int>(fan_results.size());
                        response.metadata["fan_out_success_count"] = 0;
                        response.metadata["fan_out_failure_count"] = static_cast<int>(fan_results.size());
                        response.metadata["fan_out_total_attempts"] = total_attempts;
                        response.metadata["fan_out_partial_failure"] = false;
                        response.metadata["fan_out_failure_class"] = "LLM_FANOUT_ALL_FAILED";
                        response.metadata["fan_out_failure_envelope"] = std::move(failure_envelope);

                        spdlog::error("InferenceEngineEnhanced: all {} fan-out instances "
                                      "failed for request '{}': {}",
                                      fan_results.size(), req.request_id, agg);
                        response.success       = false;
                        response.error_message = "All fan-out instances failed: " + agg;
                    } else {
                        if (!response.metadata.is_object()) {
                            response.metadata = json::object();
                        }
                        int success_count = 0;
                        int failure_count = 0;
                        int total_attempts = 0;
                        std::vector<json> failure_envelope;
                        for (const auto& fr : fan_results) {
                            total_attempts += std::max(1, fr.attempts);
                            if (fr.success) {
                                ++success_count;
                            } else {
                                ++failure_count;
                                failure_envelope.push_back(json::object({
                                    {"instance_id", fr.instance_id},
                                    {"error_code", fr.error_code},
                                    {"error", fr.error},
                                    {"attempts", fr.attempts},
                                    {"dispatch_time_ms", fr.dispatch_time_ms}
                                }));
                            }
                        }
                        response.metadata["fan_out_total"] = static_cast<int>(fan_results.size());
                        response.metadata["fan_out_success_count"] = success_count;
                        response.metadata["fan_out_failure_count"] = failure_count;
                        response.metadata["fan_out_total_attempts"] = total_attempts;
                        response.metadata["fan_out_partial_failure"] = (success_count > 0 && failure_count > 0);
                        response.metadata["fan_out_failure_class"] =
                            (failure_count == 0) ? "LLM_FANOUT_NONE_FAILED"
                            : (success_count > 0 && failure_count > 0 ? "LLM_FANOUT_PARTIAL_FAILURE"
                                                                       : "LLM_FANOUT_ALL_FAILED");
                        response.metadata["fan_out_failure_envelope"] = std::move(failure_envelope);
                    }

                    // Skip local inference for fan-out requests.
                    // Jump to the result handling below.
                    goto fan_out_done; // NOLINT(cppcoreguidelines-avoid-goto)
                }
            }

            if (effective_request.metadata.is_object()) {
                const auto self_rag_it = effective_request.metadata.find("self_rag");
                if (self_rag_it != effective_request.metadata.end() &&
                    self_rag_it->is_object() &&
                    self_rag_it->value("enabled", false)) {
                    SelfRAGRetrievalCallback retrieval_cb;
                    SelfRAGCriticCallback critic_cb;
                    {
                        std::lock_guard<std::mutex> lock(self_rag_mutex_);
                        retrieval_cb = self_rag_retrieval_cb_;
                        critic_cb = self_rag_critic_cb_;
                    }

                    if (!retrieval_cb) {
                        throw std::runtime_error(
                            "InferenceEngineEnhanced: self_rag enabled but no retrieval callback set");
                    }

                    self_rag.enabled = true;
                    // Sanitize prompt to prevent injection attacks
                    std::string sanitized_prompt = effective_request.prompt;
                    std::string blocked_rule, blocked_reason;
                    if (!themis::llm::prompt_safety::sanitizePromptWithSharedPolicy(
                            sanitized_prompt, sanitized_prompt, &blocked_rule, &blocked_reason)) {
                        spdlog::warn("Prompt sanitization failed for self_rag query: rule={}, reason={}",
                                   blocked_rule, blocked_reason);
                    }
                    self_rag.query = self_rag_it->value("query", sanitized_prompt);

                    themis::rag::SelfRAGConfig self_rag_cfg;
                    const auto cfg_json = self_rag_it->value("config", json::object());
                    if (cfg_json.is_object()) {
                        applySelfRAGSizeT(cfg_json, "max_rounds", self_rag_cfg.max_rounds);
                        applySelfRAGSizeT(cfg_json, "top_k", self_rag_cfg.top_k);
                        applySelfRAGDouble(cfg_json, "relevant_threshold", self_rag_cfg.relevant_threshold);
                        applySelfRAGDouble(cfg_json, "partial_threshold", self_rag_cfg.partial_threshold);
                        applySelfRAGSizeT(cfg_json, "target_relevant_docs",
                                          self_rag_cfg.target_relevant_docs);
                        applySelfRAGDouble(cfg_json, "retrieval_confidence_threshold",
                                           self_rag_cfg.retrieval_confidence_threshold);
                    }

                    const double query_confidence = self_rag_it->value("query_confidence", 0.0);

                    themis::rag::SelfRAGController controller(self_rag_cfg);
                    controller.setRetrievalCallback(
                        [retrieval_cb, request = effective_request](
                            const std::string& query,
                            size_t             top_k) {
                            return retrieval_cb(query, top_k, request);
                        });
                    if (critic_cb) {
                        controller.setCriticCallback(
                            [critic_cb, request = effective_request](
                                const std::string& query,
                                const themis::rag::SelfRAGDocument& doc) {
                                return critic_cb(query, doc, request);
                            });
                    }

                    self_rag.result = controller.runRefinementLoop(self_rag.query, query_confidence);

                    if (self_rag.result.retrieval_triggered) {
                        RAGContext rag_context;
                        rag_context.query = self_rag.query;
                        rag_context.collection_name =
                            self_rag_it->value("collection_name", std::string{});
                        rag_context.top_k = static_cast<int>(self_rag_cfg.top_k);

                        const auto context_template_it = self_rag_it->find("context_template");
                        if (context_template_it != self_rag_it->end() &&
                            context_template_it->is_string()) {
                            rag_context.context_template =
                                context_template_it->get<std::string>();
                        }
                        const auto max_context_tokens_it =
                            self_rag_it->find("max_context_tokens");
                        if (max_context_tokens_it != self_rag_it->end() &&
                            max_context_tokens_it->is_number_integer()) {
                            rag_context.max_context_tokens =
                                max_context_tokens_it->get<int>();
                        }
                        const auto response_budget_tokens_it =
                            self_rag_it->find("response_budget_tokens");
                        if (response_budget_tokens_it != self_rag_it->end() &&
                            response_budget_tokens_it->is_number_integer()) {
                            rag_context.response_budget_tokens =
                                response_budget_tokens_it->get<int>();
                        }

                        auto append_docs =
                            [&rag_context](const std::vector<themis::rag::RatedDocument>& docs,
                                           const char* verdict) {
                            for (const auto& rated : docs) {
                                RAGContext::Document doc;
                                doc.content = rated.document.content;
                                doc.source = rated.document.id;
                                doc.relevance_score =
                                    static_cast<float>(rated.critic_score);
                                doc.metadata = makeSelfRAGMetadataObject();
                                doc.metadata["self_rag_verdict"] = verdict;
                                doc.metadata["critic_score"] = rated.critic_score;
                                doc.metadata["retrieval_score"] = rated.document.score;
                                rag_context.documents.push_back(std::move(doc));
                            }
                        };

                        append_docs(self_rag.result.relevant_docs, "relevant");
                        append_docs(self_rag.result.partial_docs, "partial");

                        if (!rag_context.documents.empty()) {
                            self_rag.rag_context = std::move(rag_context);
                            self_rag.used_rag_context = true;
                            effective_request.metadata["rag_enabled"] = true;
                        }
                    }
                }
            }

            if (grammar_active && config_.enable_speculative_decoding) {
                spdlog::debug("Speculative decoding disabled for request {} "
                              "(grammar constraints active)", req.request_id);
            }

            if (speculative_decoder_) {
                // speculative_decoder_ is non-null only when
                // enable_speculative_decoding == true.
                if (grammar_active) {
                    response = multiTokenFailure(
                        effective_request,
                        {MultiTokenStatus::UNSUPPORTED,
                         "Exact speculative decoding does not support constrained generation"});
                    used_speculative = true;
                } else {
                // Resolve the draft model ID dynamically: use the explicit
                // config value when set, otherwise auto-discover via the
                // adapter registry (DRAFT role, matching model family).

                const std::string draft_model_id = resolveDraftModelId(model_id);

                // Retrieve the draft model plugin.
                std::shared_ptr<ILLMPlugin> draft_plugin = {};

                if (!draft_model_id.empty()) {
                    std::lock_guard<std::mutex> lock(models_mutex_);
                    auto it = models_.find(draft_model_id);
                    if (it != models_.end() && it->second.is_available) {
                        draft_plugin = it->second.plugin;
                    }
                }

                    const auto outcome = trySpeculativeGeneration(
                        effective_request, plugin, std::move(draft_plugin), response);
                    used_speculative = true;
                    if (!outcome.ok()) {
                        response = multiTokenFailure(effective_request, outcome);
                    }
                }
            }

            // Lookup proposals require exact tokenization and transactional
            // target verification. The current backend session contract does
            // not expose a tokenizer or a lookup-draft distribution provider,
            // so fail closed rather than attaching unverified metadata.
            if (!used_speculative && lookup_decoder_) {
                response = multiTokenFailure(
                    effective_request,
                    {MultiTokenStatus::UNSUPPORTED,
                     "Lookup decoding requires an exact tokenizer and draft session"});
                used_speculative = true;
            }

            if (!used_speculative) {
                if (self_rag.rag_context.has_value()) {
                    response = plugin->managedGenerateRAG(*self_rag.rag_context, effective_request);
                } else {
                    response = plugin->managedGenerate(effective_request);
                }
            }

            fan_out_done: // Label for fan-out path (skips local inference)

            if (selected_plan) {
                response.placement_plan = selected_plan;
                response.model_id = selected_plan->model_id;
                response.model_used = selected_plan->model_id;
                response.fallback_reason = selected_plan->fallback_reason;
                if (!response.metadata.is_object()) {
                    response.metadata = json::object();
                }
                response.metadata["model_selection"] = selected_plan->toJson();
            }

            if (self_rag.enabled) {
                json self_rag_meta = makeSelfRAGMetadataObject();
                self_rag_meta["enabled"] = true;
                self_rag_meta["query"] = self_rag.query;
                self_rag_meta["retrieval_triggered"] = self_rag.result.retrieval_triggered;
                self_rag_meta["used_rag_context"] = self_rag.used_rag_context;
                self_rag_meta["relevant_docs"] = self_rag.result.relevant_docs.size();
                self_rag_meta["partial_docs"] = self_rag.result.partial_docs.size();
                self_rag_meta["rounds_used"] = self_rag.result.total_rounds_used;
                response.metadata["self_rag"] = std::move(self_rag_meta);
            }

            // After the (uninterruptible) plugin call returns, re-check whether
            // the request was cancelled or timed out during execution.  The
            // timeout monitor may have already resolved the promise; skip
            // delivery to avoid a double-set and a spurious error log.
            if (tracked->cancel_token->load(std::memory_order_acquire)) {
                spdlog::debug("Discarding late response for cancelled/timed-out request {}",
                             req.request_id);
                // Deliver the is_final=true streaming sentinel so that the
                // TokenCallback contract is upheld even when cancellation is
                // detected after inference completes.
                if (tracked->request.base_request.stream_callback && tracked->callback) {
                    try { tracked->callback(InferenceResponse{}); } catch (...) {}
                }
                std::lock_guard<std::mutex> lock(requests_mutex_);
                tracked_requests_.erase(req.request_id);
                continue;
            }
            
            // Update cache
            if (config_.enable_context_caching && req.allow_caching &&
                cache_key && !response.text.empty()) {
                updateCache(cache_request, response, *cache_key,
                            tracked->prompt_token_ids);
            }
            
            // Deliver response
            if (tracked->callback) {
                tracked->callback(response);
            }
            try {
                tracked->promise.set_value(response);
            } catch (...) {
                THEMIS_WARN("inference_engine_enhanced: unhandled exception caught");
                // Promise already resolved (rare race with timeout monitor) — ignore.
            }
            
            auto req_end = std::chrono::steady_clock::now();
            double latency = std::chrono::duration<double, std::milli>(
                req_end - req_start).count();
            
            recordRequestCompletion(latency, model_id,
                                    static_cast<size_t>(response.tokens_generated));
            updateModelStats(model_id, latency, response.success);
            
        } catch (const ModelSelectionFailure& e) {
            spdlog::error("Model selection failed for request {}: {} ({})",
                          req.request_id, e.what(), toString(e.code()));
            try {
                tracked->promise.set_exception(std::make_exception_ptr(e));
            } catch (...) {
                THEMIS_WARN("inference_engine_enhanced: unhandled exception caught");
            }
            if (tracked->callback) {
                InferenceResponse error_response;
                error_response.text = "Error: " + std::string(e.what());
                error_response.metadata = {
                    {"model_selection_reason_code", toString(e.code())}
                };
                try { tracked->callback(error_response); } catch (...) {}
            }
        } catch (const std::exception& e) {
            spdlog::error("Failed to process request {}: {}", req.request_id, e.what());
            
            InferenceResponse error_response;
            error_response.text = "Error: " + std::string(e.what());
            error_response.model_id = "";
            
            if (tracked->callback) {
                tracked->callback(error_response);
            }
            
            try {
                tracked->promise.set_value(error_response);
            } catch (...) {
                THEMIS_WARN("inference_engine_enhanced: unhandled exception caught");
                // Promise already satisfied
            }
        }
        
        // Remove from tracked requests
        {
            std::lock_guard<std::mutex> lock(requests_mutex_);
            tracked_requests_.erase(req.request_id);
        }
    }
    
    // Record batch completion
    recordBatchCompletion(batch.size());
    
    auto batch_end = std::chrono::steady_clock::now();
    double batch_time = std::chrono::duration<double, std::milli>(
        batch_end - batch_start).count();
    
    spdlog::debug("Batch of {} completed in {:.2f}ms",batch.size(), batch_time);
}

std::vector<std::shared_ptr<InferenceEngineEnhanced::TrackedRequest>> 
InferenceEngineEnhanced::formBatch() {
    // Already holding queue_mutex_
    
    std::vector<std::shared_ptr<TrackedRequest>> batch;
    size_t batch_tokens = 0;
    
    while (!request_queue_.empty() && 
           batch.size() < config_.max_batch_size) {
        
        auto req = request_queue_.front();
        
        // Check if we can add this request to batch
        if (!canAddToBatch(req, batch_tokens)) {
            break;
        }
        
        request_queue_.pop();
        batch.push_back(req);
        
        batch_tokens += req->admitted_token_count;
    }
    
    return batch;
}

/**
 * @brief Can Add To Batch.
 * @param[in] req Input parameter.
 * @param[in] current_batch_tokens Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: length().
 */
bool InferenceEngineEnhanced::canAddToBatch(
    const std::shared_ptr<TrackedRequest>& req,
    size_t current_batch_tokens
) {
    return req->admitted_token_count <=
           config_.max_tokens_per_batch - std::min(
               current_batch_tokens, config_.max_tokens_per_batch);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Cache Operations ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: get(), computeEmbeddingForCache(), empty(), size(), spdlog::warn(), clear(), recordCacheHit(), recordCacheMiss().
 */

std::optional<std::string> InferenceEngineEnhanced::makeAdapterCacheKey(
    const InferenceRequest& request,
    std::uint64_t model_generation
) const {
    if (model_generation == 0 || request.stream_callback || !request.image_paths.empty()) {
        return std::nullopt;
    }

    std::string adapter_identity = "<none>";
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::lock_guard<std::mutex> lock(lora_adapters_mutex_);
        const auto it = lora_adapters_.find(*request.lora_adapter_id);
        if (it == lora_adapters_.end() || it->second.artifact_digest.empty() ||
            !it->second.loaded_model_ids.contains(request.model_id)) {
            return std::nullopt;
        }

        const auto scale_bits = std::bit_cast<std::uint32_t>(it->second.scale);
        adapter_identity = *request.lora_adapter_id + "@" + it->second.artifact_digest +
                           "@scale_bits=" + std::to_string(scale_bits);
    }

    json tools = json::array();
    for (const auto& tool : request.tools) {
        tools.push_back({
            {"name", tool.name},
            {"description", tool.description},
            {"parameters", tool.parameters}
        });
    }

    return json{
        {"prompt", request.prompt},
        {"model_id", request.model_id},
        {"model_generation", model_generation},
        {"tenant_id", request.tenant_id},
        {"system_prompt", request.system_prompt
            ? json(*request.system_prompt) : json(nullptr)},
        {"max_tokens", request.max_tokens},
        {"temperature", request.temperature},
        {"top_p", request.top_p},
        {"top_k", request.top_k},
        {"repetition_penalty", request.repetition_penalty},
        {"lora", adapter_identity},
        {"grammar_type", request.grammar_type
            ? json(*request.grammar_type) : json(nullptr)},
        {"grammar_ebnf", request.grammar_ebnf
            ? json(*request.grammar_ebnf) : json(nullptr)},
        {"json_schema", request.json_schema
            ? *request.json_schema : json(nullptr)},
        {"tools", std::move(tools)},
        {"stop_sequences", request.stop_sequences},
        {"metadata", request.metadata},
        {"placement_plan", request.placement_plan
            ? json(request.placement_plan->toJson()) : json(nullptr)}
    }.dump();
}

std::optional<InferenceResponse> InferenceEngineEnhanced::checkCache(
    const InferenceRequest& request,
    const std::optional<std::string>& cache_key
) {
    auto* cache = prefix_cache_.get();
    if (!cache) {
        return std::nullopt;
    }
    if (!cache_key) {
        recordCacheMiss();
        return std::nullopt;
    }

    // Generated responses are request-specific and must never be returned for
    // an approximate semantic match.
    auto cached = cache->get(*cache_key, {});

    if (cached) {
        // Only return a cached response when we have a stored generated text.
        // Prewarm-only entries (generated_text is empty) prepare KV-tensor state
        // but must not short-circuit model inference; fall through to normal generation.
        if (!cached->generated_text.empty()) {
            recordCacheHit(cached->token_ids.size());

            InferenceResponse response;
            response.text = cached->generated_text;
            response.model_id = request.model_id;
            response.lora_used = request.lora_adapter_id;
            response.tokens_prompt = static_cast<int>(cached->token_ids.size());
            response.cache_hit = true;

            return response;
        }
    }

    recordCacheMiss();
    return std::nullopt;
}

/**
 * @brief Update Cache.
 * @param[in] request Input parameter.
 * @param[in] response Input parameter.
 * @param[in] cache_key Exact cache identity captured before execution.
 * @param[in] prompt_token_ids Exact selected-model token IDs captured at admission.
 * @details Stores the exact prompt token IDs captured during request admission.
 */
void InferenceEngineEnhanced::updateCache(
    const InferenceRequest& request,
    const InferenceResponse& response,
    const std::string& cache_key,
    const std::vector<int>& prompt_token_ids
) {
    (void)request;
    auto* cache = prefix_cache_.get();
    if (!cache || response.text.empty()) {
        return;
    }

    // KV cache tensors would be extracted from the model state in a full implementation
    std::vector<float> kv_cache;

    // Response-bearing entries have no embedding and cannot be retrieved by
    // approximate similarity; checkCache also performs exact-key lookup only.
    cache->put(cache_key, prompt_token_ids, {}, kv_cache, response.text);
}

/**
 * @brief Compute Embedding For Cache.
 * @param[in] text Input parameter.
 * @return Return value.
 * @details Calls: lock(), embed(), spdlog::warn(), what().
 */
std::vector<float> InferenceEngineEnhanced::computeEmbeddingForCache(const std::string& text) {
    // Strategy: use the first available, loaded plugin for embedding.
    // Rationale: all registered models share the same vocabulary space in the
    // common deployment scenario (single embedding model serving multiple LoRA
    // adapters).  A configurable embedding model ID can be added in the future
    // via Config::embedding_model_id if heterogeneous model types are needed.
    // The lock is released before embed() to avoid holding models_mutex_ during
    // a potentially slow GPU call.
    std::shared_ptr<ILLMPlugin> plugin;
    {
        std::lock_guard<std::mutex> lock(models_mutex_);
        for (const auto& [id, info] : models_) {
            if (info.is_available && info.plugin) {
                plugin = info.plugin;
                break;
            }
        }
    }

    if (!plugin) {
        return {};
    }

    try {
        return plugin->managedEmbed(text);
    } catch (const std::exception& e) {
        spdlog::warn("Embedding computation failed for cache lookup: {}", e.what());
        return {};
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Load Balancing ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), route(), find(), end(), spdlog::debug(), empty(), push_back(), fetch_add().
 */

std::string InferenceEngineEnhanced::selectModel(
    const EnhancedInferenceRequest& request,
    std::optional<InferencePlacementPlan>& selected_plan) {
    selected_plan.reset();
    std::lock_guard<std::mutex> lock(models_mutex_);

    if (request.selection_profile.has_value() != request.host_inventory.has_value()) {
        throw ModelSelectionFailure(
            ModelSelectionReasonCode::Unsupported,
            "Pinned profile and host inventory must be supplied together");
    }
    if (request.selection_profile && request.host_inventory) {
        const auto decision = model_router_.select(
            *request.selection_profile, *request.host_inventory,
            request.base_request.prompt, request.base_request.metadata);
        if (!decision.selected || !decision.plan) {
            throw ModelSelectionFailure(decision.reason_code, decision.reason);
        }
        std::string runtime_model_id;
        for (const auto& [registered_id, capability_id] :
             registered_capability_model_ids_) {
            if (capability_id != decision.plan->model_id) {
                continue;
            }
            if (!runtime_model_id.empty()) {
                throw ModelSelectionFailure(
                    ModelSelectionReasonCode::ModelUnavailable,
                    "Selected capability artifact has multiple registered runtimes");
            }
            runtime_model_id = registered_id;
        }
        const auto it = models_.find(runtime_model_id);
        if (runtime_model_id.empty() || it == models_.end() ||
            !it->second.is_available ||
            (it->second.quota.max_concurrent_requests > 0 &&
             it->second.active_requests >=
                 it->second.quota.max_concurrent_requests)) {
            throw ModelSelectionFailure(
                ModelSelectionReasonCode::ModelUnavailable,
                "Selected model '" + decision.plan->model_id +
                    "' is registered for routing but unavailable for inference");
        }
        selected_plan = decision.plan;
        return runtime_model_id;
    }

    // ── Step 1: Content-based / metadata-tag routing ────────────────────────
    // Evaluate ModelRouter rules before load-balancing strategies.
    // model_router_ uses its own internal mutex; it is safe to call while
    // holding models_mutex_ because no code ever acquires models_mutex_ while
    // already holding model_router_.mutex_.
    {
        RoutingResult routed = model_router_.route(
            request.base_request.prompt,
            request.base_request.metadata);
        if (routed.matched) {
            auto it = models_.find(routed.model_id);
            if (it != models_.end() && it->second.is_available) {
                const auto& quota = it->second.quota;
                if (quota.max_concurrent_requests == 0 ||
                    it->second.active_requests < quota.max_concurrent_requests) {
                    spdlog::debug("InferenceEngineEnhanced: content-routing rule '{}' selected model '{}'",
                                  routed.rule_id, routed.model_id);
                    return routed.model_id;
                }
            }
            throw ModelSelectionFailure(
                ModelSelectionReasonCode::ModelUnavailable,
                "Matched routing rule '" + routed.rule_id + "' selected unavailable model '" +
                    routed.model_id + "'");
        }
    }

    // ── Step 2: Explicit caller preference ──────────────────────────────────
    // If specific model requested and available, use it (honour concurrency quota)
    if (!request.preferred_model_id.empty()) {
        auto it = models_.find(request.preferred_model_id);
        if (it != models_.end() && it->second.is_available) {
            const auto& quota = it->second.quota;
            if (quota.max_concurrent_requests == 0 ||
                it->second.active_requests < quota.max_concurrent_requests) {
                return request.preferred_model_id;
            }
        }
        throw ModelSelectionFailure(
            ModelSelectionReasonCode::ModelUnavailable,
            "Preferred model '" + request.preferred_model_id +
                "' is unavailable for inference");
    }
    
    // Get available models (is_available and within concurrency quota)
    std::vector<std::string> available = {};

    for (const auto& [id, info] : models_) {
        if (!info.is_available) {
          continue;
        }
        if (info.quota.max_concurrent_requests > 0 &&
            info.active_requests >= info.quota.max_concurrent_requests) {
            continue;  // model at concurrency limit
        }
        available.push_back(id);
    }
    
    if (available.empty()) {
        throw std::runtime_error("No available models");
    }
    
    // Apply load balancing strategy
    switch (config_.load_balance_strategy) {
        case Config::LoadBalanceStrategy::ROUND_ROBIN: {
            // Use atomic fetch_add for thread-safe round-robin
            size_t index = round_robin_index_.fetch_add(1, std::memory_order_relaxed) % available.size();
            return available[index];
        }
            
        case Config::LoadBalanceStrategy::LEAST_LOADED: {
            auto least_loaded = available[0];
            size_t min_load = models_[least_loaded].active_requests;
            
            for (const auto& model_id : available) {
                auto load = models_[model_id].active_requests;
                if (load < min_load) {
                    min_load = load;
                    least_loaded = model_id;
                }
            }
            return least_loaded;
        }
        
        case Config::LoadBalanceStrategy::RESPONSE_TIME_WEIGHTED: {
            auto fastest = available[0];
            double min_time = models_[fastest].avg_response_time_ms;
            
            for (const auto& model_id : available) {
                auto time = models_[model_id].avg_response_time_ms;
                if (time < min_time && time > 0) {
                    min_time = time;
                    fastest = model_id;
                }
            }
            return fastest;
        }
    }
    
    throw ModelSelectionFailure(
        ModelSelectionReasonCode::Unsupported,
        "Unknown load-balancing strategy");
}

/**
 * @brief Update Model Stats.
 * @param[in] model_id Identifier of the model.
 * @param[in] latency_ms Input parameter.
 * @param[in] success Input parameter.
 * @details Calls: lock(), find(), end().
 */
void InferenceEngineEnhanced::updateModelStats(
    const std::string& model_id,
    double latency_ms,
    bool success
) {
    std::lock_guard<std::mutex> lock(models_mutex_);
    
    auto it = models_.find(model_id);
    if (it != models_.end()) {
        auto& info = it->second;
        
        if (success) {
            info.total_requests++;
            
            // Update moving average of response time
            if (info.avg_response_time_ms == 0.0) {
                info.avg_response_time_ms = latency_ms;
            } else {
                info.avg_response_time_ms = 
                    0.9 * info.avg_response_time_ms + 0.1 * latency_ms;
            }
        }
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Methods - Statistics ═══════════════════════════════════════════════════════════
 * @param[in] tokens_saved Input parameter.
 * @details Calls: lock().
 */

void InferenceEngineEnhanced::recordCacheHit(size_t tokens_saved) {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_.cache_hits++;
    stats_.tokens_saved_by_cache += tokens_saved;
}

/**
 * @brief Record Cache Miss.
 * @details Calls: lock().
 */
void InferenceEngineEnhanced::recordCacheMiss() {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_.cache_misses++;
}

/**
 * @brief Record Batch Completion.
 * @param[in] batch_size Input parameter.
 * @details Calls: lock().
 */
void InferenceEngineEnhanced::recordBatchCompletion(size_t batch_size) {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    
    stats_.total_batches++;
    
    // Update moving average
    if (stats_.avg_batch_size == 0.0) {
        stats_.avg_batch_size = static_cast<double>(batch_size);
    } else {
        stats_.avg_batch_size = 
            0.95 * stats_.avg_batch_size + 0.05 * static_cast<double>(batch_size);
    }
    
    if (batch_size > stats_.max_batch_size_seen) {
        stats_.max_batch_size_seen = batch_size;
    }
}

/**
 * @brief Record Request Completion.
 * @param[in] latency_ms Input parameter.
 * @param[in] model_id Identifier of the model.
 * @param[in] tokens_generated Input parameter.
 * @details Calls: lock(), push_back(), size(), erase(), begin(), std::accumulate(), end().
 */
void InferenceEngineEnhanced::recordRequestCompletion(
    double latency_ms,
    const std::string& model_id,
    size_t tokens_generated
) {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    
    stats_.completed_requests++;
    stats_.total_tokens_generated += tokens_generated;
    
    // Update latency stats
    latency_samples_.push_back(latency_ms);
    if (latency_samples_.size() > 10000) {
        latency_samples_.erase(latency_samples_.begin());
    }
    
    stats_.avg_latency_ms = 
        std::accumulate(latency_samples_.begin(), latency_samples_.end(), 0.0) / 
        latency_samples_.size();
    
    // Update per-model stats
    stats_.requests_per_model[model_id]++;
    
    auto& model_latency = stats_.avg_latency_per_model[model_id];
    if (model_latency == 0.0) {
        model_latency = latency_ms;
    } else {
        model_latency = 0.9 * model_latency + 0.1 * latency_ms;
    }
}

/**
 * @brief Record Request Timeout.
 * @details Calls: lock().
 */
void InferenceEngineEnhanced::recordRequestTimeout() {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_.timed_out_requests++;
}

/**
 * @brief Record Speculative Step.
 * @param[in] result Input parameter.
 * @details Calls: lock().
 */
void InferenceEngineEnhanced::recordSpeculativeStep(
    const SpeculativeDecoder::VerifyResult& result,
    size_t proposal_count
) {
    const size_t K = proposal_count;
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_.speculative_draft_tokens_total += K;
    stats_.speculative_accepted_tokens    += result.num_accepted;
    stats_.speculative_rejected_tokens    += (K - result.num_accepted);
    stats_.speculative_steps              += 1;

    if (stats_.speculative_steps == 1) {
        stats_.speculative_avg_acceptance_rate = result.acceptance_rate;
    } else {
        stats_.speculative_avg_acceptance_rate =
            0.95 * stats_.speculative_avg_acceptance_rate +
            0.05 * result.acceptance_rate;
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Speculative Generation Helper ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @param[in] target_plugin Input parameter.
 * @param[in] draft_plugin Input parameter.
 * @param[in,out] response Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::warn(), getModelInfo(), max(), lk(), getConfig(), empty(), post(), contains().
 */

MultiTokenOutcome InferenceEngineEnhanced::trySpeculativeGeneration(
    const InferenceRequest&     request,
    std::shared_ptr<ILLMPlugin> target_plugin,
    std::shared_ptr<ILLMPlugin> draft_plugin,
    InferenceResponse&          response
) {
    if (!target_plugin || !draft_plugin || !speculative_decoder_) {
        return {MultiTokenStatus::UNSUPPORTED,
                "Exact speculative decoding requires target and draft backends"};
    }

    const size_t response_budget = request.max_tokens > 0
        ? static_cast<size_t>(request.max_tokens)
        : 512;
    const size_t K = std::min(
        config_.speculative_draft_tokens,
        response_budget > 0 ? response_budget - 1 : 0);
    if (response_budget == 0) {
        return {MultiTokenStatus::INVALID_ARGUMENT,
                "Exact speculative response budget must be positive"};
    }
    if (request.isCancellationRequested()) {
        return {MultiTokenStatus::CANCELLED, "Request cancelled"};
    }
    if (request.isDeadlineExceeded()) {
        return {MultiTokenStatus::DEADLINE_EXCEEDED,
                "Request deadline exceeded"};
    }
    if (!config_.speculative_remote_draft_shard_id.empty() ||
        !speculative_decoder_->getConfig().remote_draft_shard_id.empty()) {
        return {MultiTokenStatus::UNSUPPORTED,
                "Remote draft transport does not implement multi-token sessions"};
    }

    const auto target_backend =
        std::dynamic_pointer_cast<IMultiTokenBackend>(target_plugin);
    const auto draft_backend =
        std::dynamic_pointer_cast<IMultiTokenBackend>(draft_plugin);
    if (!target_backend || !draft_backend) {
        return {MultiTokenStatus::UNSUPPORTED,
                "Registered model does not implement IMultiTokenBackend"};
    }

    const auto target_capabilities = target_backend->multiTokenCapabilities();
    const auto draft_capabilities = draft_backend->multiTokenCapabilities();
    if (!target_capabilities.exact_target_verification ||
        !target_capabilities.kv_rollback ||
        !target_capabilities.sampler_clone_apply_accept ||
        !target_capabilities.transformed_distributions ||
        !draft_capabilities.exact_draft_generation ||
        draft_capabilities.max_proposal_tokens < K) {
        return {MultiTokenStatus::UNSUPPORTED,
                "Exact speculative backend capabilities are insufficient"};
    }

    try {
        InferenceAdmissionLease draft_lease(
            *draft_plugin, request, InferenceWorkload::DraftGeneration);
        InferenceAdmissionLease target_lease(
            *target_plugin, request, InferenceWorkload::TargetVerification);
        const uint64_t sampler_seed =
            speculative_decoder_->getConfig().rng_seed;
        auto draft_open =
            draft_backend->openDraftGenerationSession(request, sampler_seed);
        if (!draft_open.ok()) {
            return draft_open.outcome;
        }
        auto target_open =
            target_backend->openTargetVerificationSession(request, sampler_seed);
        if (!target_open.ok()) {
            return target_open.outcome;
        }

        auto rollback_open_sessions =
            [&draft_open, &target_open](MultiTokenOutcome result) {
                const auto draft = draft_open.session->rollback();
                const auto target = target_open.session->rollback();
                const auto append = [&result](const char* source,
                                             const MultiTokenOutcome& outcome) {
                    if (outcome.ok()) return;
                    if (!result.error.empty()) result.error += "; ";
                    result.error += source;
                    result.error += " compensation failed: ";
                    result.error += outcome.error.empty()
                        ? multiTokenStatusName(outcome.status)
                        : outcome.error;
                    result.status = MultiTokenStatus::BACKEND_ERROR;
                };
                append("draft", draft);
                append("target", target);
                result.committed_token_ids.clear();
                result.committed_text.clear();
                result.end_of_generation = false;
                return result;
            };

        MultiTokenOutcome aggregate_outcome;
        size_t aggregate_accepted = 0;
        bool aggregate_all_accepted = true;
        float acceptance_sum = 0.0F;
        size_t verification_steps = 0;
        while (aggregate_outcome.committed_token_ids.size() < response_budget) {
            if (request.isCancellationRequested()) {
                return rollback_open_sessions(
                    {MultiTokenStatus::CANCELLED, "Request cancelled"});
            }
            if (request.isDeadlineExceeded()) {
                return rollback_open_sessions(
                    {MultiTokenStatus::DEADLINE_EXCEEDED,
                     "Request deadline exceeded"});
            }
            const size_t remaining =
                response_budget - aggregate_outcome.committed_token_ids.size();
            const size_t proposal_count = std::min(
                K, remaining > 0 ? remaining - 1 : 0);
            auto [outcome, verified] = speculative_decoder_->verifyAndCommit(
                *draft_open.session, *target_open.session, proposal_count);
            if (!outcome.ok()) {
                return outcome;
            }
            if (outcome.committed_token_ids.empty() &&
                !outcome.end_of_generation) {
                return rollback_open_sessions(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Exact speculative transaction committed no output"});
            }

            aggregate_outcome.committed_token_ids.insert(
                aggregate_outcome.committed_token_ids.end(),
                outcome.committed_token_ids.begin(),
                outcome.committed_token_ids.end());
            aggregate_outcome.committed_text += outcome.committed_text;
            aggregate_outcome.end_of_generation |= outcome.end_of_generation;
            aggregate_accepted += verified.num_accepted;
            aggregate_all_accepted = aggregate_all_accepted &&
                                     verified.all_accepted;
            acceptance_sum += verified.acceptance_rate;
            ++verification_steps;
            recordSpeculativeStep(verified, proposal_count);
            if (outcome.end_of_generation) {
                break;
            }
        }

        response.request_id = request.request_id;
        response.model_id = request.model_id;
        response.model_used = request.model_id;
        response.success = true;
        response.multi_token_outcome = aggregate_outcome;
        response.text = aggregate_outcome.committed_text;
        response.tokens_generated =
            static_cast<int>(aggregate_outcome.committed_token_ids.size());
        auto committed_tokens = aggregate_outcome.committed_token_ids;
        response.metadata["multi_token_output_token_ids"] =
            std::move(committed_tokens);
        response.metadata["speculative_accepted"] =
            static_cast<uint64_t>(aggregate_accepted);
        response.metadata["speculative_all_accepted"] =
            aggregate_all_accepted;
        response.metadata["speculative_acceptance_rate"] =
            verification_steps == 0 ? 0.0F
                : acceptance_sum / static_cast<float>(verification_steps);
        return {};
    } catch (const InferenceAdmissionRejected& error) {
        return {MultiTokenStatus::BACKEND_ERROR, error.what()};
    } catch (const std::exception& e) {
        return {MultiTokenStatus::BACKEND_ERROR, e.what()};
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Helper Methods ═══════════════════════════════════════════════════════════
 * @return Return value.
 * @details Calls: fetch_add(), std::chrono::system_clock::now(), time_since_epoch(), count(), str().
 */

std::string InferenceEngineEnhanced::generateRequestId() {
    auto count = request_counter_.fetch_add(1);
    auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    
    std::ostringstream oss = {};
    oss << "req_" << timestamp << "_" << count;
    return oss.str();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Content-based / metadata-tag routing ═══════════════════════════════════════════════════════════
 * @param[in] rule Input parameter.
 * @details Calls: addRule().
 */

void InferenceEngineEnhanced::addRoutingRule(const RoutingRule& rule) {
    model_router_.addRule(rule);
}

/**
 * @brief Remove Routing Rule.
 * @param[in] rule_id Identifier of the rule.
 * @return True when the operation succeeds.
 * @details Calls: removeRule().
 */
bool InferenceEngineEnhanced::removeRoutingRule(const std::string& rule_id) {
    return model_router_.removeRule(rule_id);
}

std::vector<RoutingRule> InferenceEngineEnhanced::getRoutingRules() const {
    return model_router_.getRules();
}

/**
 * @brief Clear Routing Rules.
 * @details Calls: clearRules().
 */
void InferenceEngineEnhanced::clearRoutingRules() {
    model_router_.clearRules();
}

// ═══════════════════════════════════════════════════════════
// Draft-model resolution via AdapterRegistry
// ═══════════════════════════════════════════════════════════

std::string InferenceEngineEnhanced::resolveDraftModelId(
    const std::string& target_model_id
) const {
    // Fast path: explicit draft model ID wins.
    if (!config_.speculative_draft_model_id.empty()) {
        return config_.speculative_draft_model_id;
    }

    // No registry attached → nothing to discover.
    if (!adapter_registry_) {
        return {};
    }

    // Determine the family/architecture of the target model.
    // First try the ModelInfo metadata (architecture tag); if absent fall
    // back to a simple heuristic of splitting the model_id on hyphens and
    // using the first token as the family (e.g. "llama-7b" → "llama").
    std::string family = {};
    {
        /**
         * @brief Lock.
         * @param[in] models_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(models_mutex_);
        auto it = models_.find(target_model_id);
        if (it != models_.end() && it->second.plugin) {
            auto info = it->second.plugin->getModelInfo();
            if (info) {
                // Prefer the architecture field from model metadata when present.
                if (!info->architecture.empty()) {
                    family = info->architecture;
                } else if (!info->name.empty()) {
                    // Fall back to first component of the model name.
                    family = info->name;
                    const auto pos = family.find('-');
                    if (pos != std::string::npos) {
                        family = family.substr(0, pos);
                    }
                }
            }
        }
    }

    if (family.empty()) {
        // Last resort: derive from the model ID itself.
        family = target_model_id;
        const auto pos = family.find('-');
        if (pos != std::string::npos) {
            family = family.substr(0, pos);
        }
    }

    // Query the registry for a DRAFT adapter matching this family.
    auto draft_opt = adapter_registry_->findDraftAdapterForFamily(family);
    if (!draft_opt.has_value()) {
        return {};
    }

    const std::string& draft_id = draft_opt->adapter_id;

    // Only use the draft adapter if its adapter_id is registered as a model
    // in this engine instance (so the engine can call plugin->generate()).
    {
        /**
         * @brief Lock.
         * @param[in] models_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(models_mutex_);
        if (models_.count(draft_id) && models_.at(draft_id).is_available) {
            spdlog::debug(
                "InferenceEngineEnhanced: auto-selected DRAFT model '{}' for target '{}'",
                draft_id, target_model_id);
            return draft_id;
        }
    }

    spdlog::debug(
        "InferenceEngineEnhanced: DRAFT adapter '{}' found in registry but not registered "
        "as a model — skipping auto-selection for target '{}'",
        draft_id, target_model_id);
    return {};
}

} // namespace llm
} // namespace themis
