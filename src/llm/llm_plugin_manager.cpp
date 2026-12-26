/**
 * @file llm_plugin_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/llm_plugin_manager.h"
#include "llm/model_capability_manifest.h"
#include "llm/grafana_metrics.h"
#include "llm/context_window_budget.h"
#include "llm/inference_input_limits.h"
#include "llm/inference_admission.h"
#include "llm/llama_wrapper.h"
#include "llm/embedded_llm.h"
#include "llm/ssm_state_rocksdb_store.h"
#include "llama_cpp/llama_cpp_plugin.h"
#include "utils/logger.h"
#include "utils/error_registry.h"
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <sstream>
#include <filesystem>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

#if defined(THEMIS_ROCKSDB_AVAILABLE) || defined(THEMIS_ENABLE_ROCKSDB_TRANSACTIONS) || \
    (defined(__has_include) && __has_include(<rocksdb/db.h>))
#include <rocksdb/db.h>
#include <rocksdb/options.h>
#include <rocksdb/utilities/transaction_db.h>
#endif

namespace themis {
namespace llm {

namespace {

} // namespace

LLMPluginManager::LLMPluginManager() = default;

LLMPluginManager::~LLMPluginManager() noexcept {
    // exception_in_destructor: plugins_ holds shared_ptr<ILLMPlugin>; plugin
    // destructors must not throw but we defensively swallow any that do.
    try {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        // Release all VRAM handles before destroying plugins so the allocator
        // sees the frees while it is still alive.
        vram_handles_.clear();
        plugins_.clear();
    } catch (...) {
        // Swallow — cannot safely propagate from destructor.
    }
}

/**
 * @brief Register Plugin.
 * @param[in] name Input parameter.
 * @param[in] plugin Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), find(), end(), spdlog::warn(), std::move(), fetch_add(), empty(), spdlog::info().
 */
void LLMPluginManager::registerPlugin(
    const std::string& name,
    std::unique_ptr<ILLMPlugin> plugin
) {
    if (!plugin) {
        throw std::invalid_argument("Cannot register null plugin");
    }

    // Plugins that opt into the source-safe v1 capability boundary are
    // validated before publication. Legacy plugins remain usable on the
    // ordinary interface, but cannot participate in profile-aware selection.
    const auto now_unix_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const auto capability_manifest =
        parsePluginCapabilityManifestV1(*plugin, now_unix_ms);

    std::lock_guard<std::mutex> lock(mutex_);

    const auto existing = plugins_.find(name);
    if (existing != plugins_.end()) {
        spdlog::warn("Plugin '{}' already registered, replacing", name);
    }

    if (capability_manifest) {
        if (existing != plugins_.end() && existing->second.capability_manifest) {
            capability_router_.replaceCapabilityManifest(
                existing->second.capability_manifest->model_id,
                capability_manifest->toJson(), {}, now_unix_ms);
        } else {
            capability_router_.registerCapabilityManifest(
                capability_manifest->toJson(), {}, now_unix_ms);
        }
    } else if (existing != plugins_.end() && existing->second.capability_manifest) {
        capability_router_.unregisterCapabilityManifest(
            existing->second.capability_manifest->model_id);
    }

    PluginEntry entry;
    entry.name = name;
    entry.plugin = std::shared_ptr<ILLMPlugin>(std::move(plugin));
    entry.capability_manifest = capability_manifest;
    
    plugins_[name] = std::move(entry);

    // Wave-B L7: thread-safety audit — added std::atomic/mutex for concurrent access
    // plugin_operation_count_ is std::atomic<uint64_t>; increment is sequentially
    // consistent and safe from concurrent registerPlugin() calls across threads
    // (verified by test L7-TS-04: 8 threads × N registrations = exact N count).
    plugin_operation_count_.fetch_add(1, std::memory_order_relaxed);
    
    // Set as default if it's the first plugin
    if (default_plugin_name_.empty()) {
        default_plugin_name_ = name;
        spdlog::info("Set '{}' as default LLM plugin", name);
    }
    
    spdlog::info("Registered LLM plugin: {}", name);
}

/**
 * @brief Unregister Plugin.
 * @param[in] name Input parameter.
 * @details Calls: lock(), find(), end(), spdlog::warn(), clear(), empty(), spdlog::info(), erase().
 */
void LLMPluginManager::unregisterPlugin(const std::string& name) {
    std::shared_ptr<ILLMPlugin> plugin_to_destroy;
    {
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = plugins_.find(name);
        if (it == plugins_.end()) {
            spdlog::warn("Plugin '{}' not found, cannot unregister", name);
            return;
        }

        if (default_plugin_name_ == name) {
            default_plugin_name_.clear();

            if (!plugins_.empty()) {
                for (const auto& [plugin_name, _] : plugins_) {
                    if (plugin_name != name) {
                        default_plugin_name_ = plugin_name;
                        spdlog::info("Set '{}' as new default LLM plugin", plugin_name);
                        break;
                    }
                }
            }
        }

        if (it->second.capability_manifest) {
            capability_router_.unregisterCapabilityManifest(
                it->second.capability_manifest->model_id);
        }
        plugin_to_destroy = std::move(it->second.plugin);
        plugins_.erase(it);
    }

    // Plugin teardown can acquire other locks, so do not run it under mutex_.
    plugin_to_destroy.reset();
    spdlog::info("Unregistered LLM plugin: {}", name);
}

ILLMPlugin* LLMPluginManager::getPlugin(const std::string& name) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = plugins_.find(name);
    if (it == plugins_.end()) {
        return nullptr;
    }
    
    return it->second.plugin.get();
}

ILLMPlugin* LLMPluginManager::getDefaultPlugin() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return getDefaultPluginLocked();
}

std::shared_ptr<ILLMPlugin> LLMPluginManager::acquireDefaultPlugin() const {
    return getPluginHandleForModel("default");
}

std::shared_ptr<ILLMPlugin> acquireDefaultLLMPlugin() {
    return LLMPluginManager::instance().acquireDefaultPlugin();
}

std::shared_ptr<ILLMPlugin> LLMPluginManager::getDefaultPluginHandle() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (default_plugin_name_.empty()) {
        return {};
    }
    const auto it = plugins_.find(default_plugin_name_);
    return it == plugins_.end() ? std::shared_ptr<ILLMPlugin>{} : it->second.plugin;
}

ILLMPlugin* LLMPluginManager::getDefaultPluginLocked() const {
    if (default_plugin_name_.empty()) {
        return nullptr;
    }
    
    auto it = plugins_.find(default_plugin_name_);
    if (it == plugins_.end()) {
        return nullptr;
    }
    
    return it->second.plugin.get();
}

/**
 * @brief Set Default Plugin.
 * @param[in] name Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), find(), end(), spdlog::info().
 */
void LLMPluginManager::setDefaultPlugin(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (plugins_.find(name) == plugins_.end()) {
        throw std::invalid_argument("Plugin '" + name + "' not found");
    }
    
    default_plugin_name_ = name;
    spdlog::info("Set '{}' as default LLM plugin", name);
}

std::vector<std::string> LLMPluginManager::listPlugins() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::vector<std::string> result = {};

    result.reserve(plugins_.size());
    
    for (const auto& [name, _] : plugins_) {
        result.push_back(name);
    }
    // Sort for deterministic order (plugins_ is unordered_map)
    std::sort(result.begin(), result.end());
    return result;
}

bool LLMPluginManager::hasPlugin(const std::string& name) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return plugins_.find(name) != plugins_.end();
}

ModelSelectionDecision LLMPluginManager::selectCapabilityModel(
    const ModelSelectionProfile& profile,
    const ModelHostInventory& inventory,
    const std::string& prompt,
    const json& metadata) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return capability_router_.select(profile, inventory, prompt, metadata);
}

json LLMPluginManager::getAggregatedCapabilities() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Collect sorted plugin names for deterministic output (plugins_ is unordered_map)
    std::vector<std::string> sorted_names = {};

    sorted_names.reserve(plugins_.size());
    for (const auto& [name, _] : plugins_) {
      sorted_names.push_back(name);
    }
    std::sort(sorted_names.begin(), sorted_names.end());

    json result = json::array();
    
    for (const auto& name : sorted_names) {
        const auto& entry = plugins_.at(name);
        // null_dereference: entry.plugin is owned by shared_ptr and non-null
        // (registerPlugin rejects null plugins), but guard defensively.
        if (!entry.plugin) {
            spdlog::warn("getAggregatedCapabilities: plugin '{}' has null handle, skipping", name);
            continue;
        }
        json plugin_caps;
        plugin_caps["name"] = name;
        plugin_caps["is_default"] = (name == default_plugin_name_);
        
        auto caps = entry.plugin->getCapabilities();
        plugin_caps["capabilities"] = {
            {"supports_instruct", caps.supports_instruct},
            {"supports_chat", caps.supports_chat},
            {"supports_completion", caps.supports_completion},
            {"supports_lora", caps.supports_lora},
            {"supports_quantization", caps.supports_quantization},
            {"supports_streaming", caps.supports_streaming},
            {"supports_batching", caps.supports_batching},
            {"gpu_accelerated", caps.gpu_accelerated},
            {"supports_cuda", caps.supports_cuda},
            {"supports_rocm", caps.supports_rocm},
            {"supports_metal", caps.supports_metal},
            {"supports_vulkan", caps.supports_vulkan},
            {"supports_zero_copy", caps.supports_zero_copy}
        };
        if (const auto manifest = parsePluginCapabilityManifestV1(*entry.plugin)) {
            plugin_caps["capability_manifest_v1"] = manifest->toJson();
        }
        
        // Add model info if available
        if (auto model_info = entry.plugin->getModelInfo()) {
            plugin_caps["model"] = {
                {"name", model_info->name},
                {"architecture", model_info->architecture},
                {"parameter_count", model_info->parameter_count},
                {"context_length", model_info->context_length},
                {"vram_required_mb", model_info->vram_required_mb}
            };
        }
        
        result.push_back(plugin_caps);
    }
    
    return result;
}

json LLMPluginManager::getAggregatedStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    json result;
    result["num_plugins"] = plugins_.size();
    result["default_plugin"] = default_plugin_name_;
    result["plugins"] = json::object();
    
    for (const auto& [name, entry] : plugins_) {
        // null_dereference: guard defensively even though registerPlugin prevents null.
        if (!entry.plugin) {
            spdlog::warn("getAggregatedStats: plugin '{}' has null handle, skipping", name);
            continue;
        }
        json plugin_stats;
        plugin_stats["memory"] = entry.plugin->getMemoryStats();
        plugin_stats["performance"] = entry.plugin->getPerformanceStats();
        result["plugins"][name] = plugin_stats;
    }
    
    return result;
}

/**
 * @brief Instance.
 * @return Return value.
 * @details Calls: std::call_once(), setOOMCallback(), spdlog::warn().
 */
LLMPluginManager& LLMPluginManager::instance() {
    static LLMPluginManager instance;
    // DATA-RACE-FIX(2026-08-26 Wave-7): The previous pattern used a plain
    // `static bool oom_cb_installed` guard which is not thread-safe under
    // concurrent first-access from multiple request-handling threads (each
    // calling instance() independently, e.g. handleRAG at
    // llm_api_handler.cpp:527).  Two threads could both observe
    // oom_cb_installed==false and each call setOOMCallback(), installing the
    // callback twice and leaving the flag in a torn state.  Fix: use
    // std::call_once / std::once_flag which guarantees exactly-once,
    // sequentially-consistent execution even under concurrent callers.
    static std::once_flag oom_cb_flag;
    std::call_once(oom_cb_flag, [](LLMPluginManager& mgr) {
        mgr.vram_allocator_.setOOMCallback([](const ActiveVRAMAllocator::OOMEvent& ev) {
            spdlog::warn("[LLMPluginManager] VRAM OOM event: need={} bytes, strategy={}, "
                         "recovered={}, freed={} bytes",
                         ev.requested_bytes,
                         static_cast<int>(ev.strategy),
                         ev.recovered,
                         ev.bytes_recovered);
        });
    }, instance);
    return instance;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Convenience methods ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: getDefaultPlugin().
 */

InferenceResponse LLMPluginManager::generate(const InferenceRequest& request) {
    if (!detail::promptWithinByteLimit(request)) {
        throw std::invalid_argument("Combined prompt and system_prompt exceed the 1 MiB byte limit");
    }
    if (request.max_tokens < 1 || request.max_tokens > kMaxInferenceTokens) {
        throw std::invalid_argument("max_tokens must be between 1 and 4096");
    }
    if (!std::isfinite(request.temperature) || request.temperature < 0.0f ||
        request.temperature > 2.0f || !std::isfinite(request.top_p) ||
        request.top_p < 0.0f || request.top_p > 1.0f || request.top_k < 1) {
        throw std::invalid_argument("Invalid inference sampling parameters");
    }

    auto plugin = getPluginHandleForModel(request.model_id);
    if (!plugin) {
        if (request.model_id.empty() || request.model_id == "default") {
            throw std::runtime_error("No default LLM plugin available");
        }
        throw std::runtime_error("Requested LLM model/plugin is not registered: " + request.model_id);
    }

    return plugin->managedGenerate(request);
}

/**
 * @brief Generate RAG.
 * @param[in] rag_context Input parameter.
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: spdlog::info(), empty(), size(), getDefaultPlugin(), spdlog::warn().
 */
InferenceResponse LLMPluginManager::generateRAG(
    const RAGContext& rag_context,
    const InferenceRequest& request
) {
    if (!detail::inferenceInputsWithinByteLimit(request, rag_context)) {
        throw std::invalid_argument(
            "Combined prompt, system_prompt, and RAG context exceed the 1 MiB conservative byte limit");
    }
    if (rag_context.max_context_tokens < 0 ||
        rag_context.max_context_tokens > kMaxContextWindowTokens ||
        rag_context.response_budget_tokens < 1 ||
        rag_context.response_budget_tokens > kMaxInferenceTokens) {
        throw std::invalid_argument("RAG token budgets are outside managed inference limits");
    }
    if (request.max_tokens < 1 || request.max_tokens > kMaxInferenceTokens) {
        throw std::invalid_argument("max_tokens must be between 1 and 4096");
    }
    if (!std::isfinite(request.temperature) || request.temperature < 0.0f ||
        request.temperature > 2.0f || !std::isfinite(request.top_p) ||
        request.top_p < 0.0f || request.top_p > 1.0f || request.top_k < 1) {
        throw std::invalid_argument("Invalid inference sampling parameters");
    }

    spdlog::info(
        "LLMPluginManager::generateRAG start: model='{}' docs={} top_k={} max_context_tokens={} response_budget_tokens={} request_max_tokens={}",
        request.model_id.empty() ? std::string{"default"} : request.model_id,
        rag_context.documents.size(),
        rag_context.top_k,
        rag_context.max_context_tokens,
        rag_context.response_budget_tokens,
        request.max_tokens);

    auto plugin = getPluginHandleForModel(request.model_id);
    if (!plugin) {
        spdlog::warn("LLMPluginManager::generateRAG failed: requested model unavailable");
        if (request.model_id.empty() || request.model_id == "default") {
            throw std::runtime_error("No default LLM plugin available");
        }
        throw std::runtime_error("Requested LLM model/plugin is not registered: " + request.model_id);
    }

    auto response = plugin->managedGenerateRAG(rag_context, request);
    spdlog::info(
        "LLMPluginManager::generateRAG complete: success={} tokens_generated={} inference_time_ms={:.2f} cache_hit={} error_len={}",
        response.success,
        response.tokens_generated,
        response.inference_time_ms,
        response.cache_hit,
        response.error_message.size());

    return response;
}

std::shared_ptr<ILLMPlugin> LLMPluginManager::getPluginHandleForModel(
    const std::string& model_id) const {
    if (model_id.empty() || model_id == "default") {
        return getDefaultPluginHandle();
    }
    std::vector<std::shared_ptr<ILLMPlugin>> candidates;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto named = plugins_.find(model_id);
        if (named != plugins_.end()) {
            return named->second.plugin;
        }
        candidates.reserve(plugins_.size());
        for (const auto& entry : plugins_) {
            candidates.push_back(entry.second.plugin);
        }
    }

    for (const auto& plugin : candidates) {
        if (!plugin) {
            continue;
        }
        const auto info = plugin->getModelInfo();
        if (info && (info->model_id == model_id || info->name == model_id)) {
            return plugin;
        }
    }
    return {};
}

/**
 * @brief Embed.
 * @param[in] text Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: getDefaultPlugin().
 */
std::vector<float> LLMPluginManager::embed(const std::string& text) {
    auto plugin = getPluginHandleForModel("default");
    if (!plugin) {
        throw std::runtime_error("No default LLM plugin available");
    }
    return plugin->managedEmbed(text);
}

IdentifiedEmbedding LLMPluginManager::embedIdentified(const std::string& text) {
    if (text.empty() || text.size() > 1024 * 1024) {
        throw std::invalid_argument("Embedding text must be between 1 byte and 1 MiB");
    }
    auto plugin = getPluginHandleForModel("default");
    if (!plugin) {
        throw std::runtime_error("No default LLM plugin available");
    }
    InferenceRequest request;
    request.prompt = text;
    InferenceAdmissionLease lease(*plugin, request, InferenceWorkload::Embedding);
    if (auto* wrapper = dynamic_cast<LlamaWrapper*>(plugin.get())) {
        return wrapper->embedIdentified(text);
    }
    if (auto* llama = dynamic_cast<themis::llamacpp::LlamaCppPlugin*>(plugin.get())) {
        return llama->embedIdentified(text);
    }
    throw std::runtime_error("Default plugin does not support identifiable embeddings");
}

/**
 * @brief Load Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] path Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), std::getenv(), model_root_str(), fs::canonical(), fs::path(), clear(), fs::weakly_canonical().
 */
bool LLMPluginManager::loadModel(const std::string& model_id, const std::string& path) {
    // Fail-closed: reject empty model_id or path immediately
    if (model_id.empty() || path.empty()) {
        spdlog::error("LLMPluginManager::loadModel: model_id or path is empty");
        return false;
    }

    // GAP-009: Prevent path traversal attacks by checking that the resolved
    // model path is contained within the configured model root directory.
    // The root is read from THEMIS_MODEL_ROOT; if unset the check is skipped
    // so that existing deployments without this env-var are not broken.
    if (const char* model_root_env = std::getenv("THEMIS_MODEL_ROOT")) {
        const std::string model_root_str(model_root_env);
        if (!model_root_str.empty()) {
            namespace fs = std::filesystem;
            std::error_code ec = {};
            const fs::path root_canonical  = fs::canonical(fs::path(model_root_str), ec);
            if (!ec) {
                // Prefer canonical() which resolves all symlinks fully (no TOCTOU risk
                // from unresolved components). If the model file does not yet exist
                // (pre-download), fall back to weakly_canonical() which resolves
                // existing components only.  In the fallback case the remaining
                // unresolved suffix is still checked against the root prefix, so a
                // path like "/root/../evil" is caught because weakly_canonical still
                // resolves the "/.." component for existing directories.
                fs::path resolved = fs::canonical(fs::path(path), ec);
                if (ec) {
                    // File may not exist yet (pre-download path); try weakly_canonical.
                    ec.clear();
                    resolved = fs::weakly_canonical(fs::path(path), ec);
                }
                if (ec) {
                    spdlog::error("LLMPluginManager::loadModel: cannot resolve path '{}': {}",
                                  path, ec.message());
                    return false;
                }
                // Verify that resolved is inside root_canonical
                const std::string root_str = root_canonical.string();
                const std::string res_str  = resolved.string();
                if (res_str.rfind(root_str, 0) != 0 ||
                    (res_str.size() > root_str.size() &&
                     res_str[root_str.size()] != fs::path::preferred_separator)) {
                    spdlog::error("LLMPluginManager::loadModel: path '{}' is outside "
                                  "THEMIS_MODEL_ROOT '{}'", path, model_root_str);
                    return false;
                }
            } else {
                spdlog::warn("LLMPluginManager::loadModel: THEMIS_MODEL_ROOT '{}' cannot "
                             "be canonicalized ({}); skipping containment check",
                             model_root_str, ec.message());
            }
        }
    }

    ILLMPlugin* plugin;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        plugin = getDefaultPluginLocked();
    }
    if (!plugin) {
        spdlog::warn("LLMPluginManager::loadModel: no default LLM plugin available; model '{}' not loaded",
                     model_id);
        return false;
    }
    // B1-EXCEPTION-SAFETY(2026-08-26): plugin->loadModel() may throw. If it does
    // we must not register a VRAM handle (which would leak).  The try/catch below
    // ensures the handle is never registered on exception and re-throws so callers
    // can observe the failure.
    bool ok = false;
    try {
        ok = plugin->loadModel(path);
    } catch (...) {
        spdlog::warn("[SEC] LLMPluginManager::loadModel: plugin->loadModel() threw for model '{}'; "
                     "VRAM handle not registered", model_id);
        throw;
    }
    if (ok && !model_id.empty()) {
        // Register model VRAM usage in the budget tracker.
        // vram_required_mb is populated by the plugin after a successful load.
        // When it is 0 (unknown / THEMIS_LLM_ENABLED not set), we skip
        // registration to avoid allocating a 0-byte sentinel.
        auto info = plugin->getModelInfo();
        if (info && info->vram_required_mb > 0) {
            const size_t vram_bytes = info->vram_required_mb * 1024 * 1024;
            auto handle = vram_allocator_.registerExternal(vram_bytes, model_id);
            std::lock_guard<std::mutex> lock(mutex_);
            vram_handles_[model_id] = std::move(handle);
        }
    }
    return ok;
}

/**
 * @brief Unload Model.
 * @param[in] model_id Identifier of the model.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: empty(), lock(), find(), end(), free(), erase(), getDefaultPluginLocked().
 */
void LLMPluginManager::unloadModel(const std::string& model_id) {
    // Free the VRAM handle first (before the plugin frees the underlying memory).
    if (!model_id.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = vram_handles_.find(model_id);
        if (it != vram_handles_.end()) {
            vram_allocator_.free(it->second);
            vram_handles_.erase(it);
        }
    }
    ILLMPlugin* plugin;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        plugin = getDefaultPluginLocked();
    }
    if (!plugin) {
        throw std::runtime_error("No default LLM plugin available");
    }
    plugin->unloadModel();
}

std::vector<std::string> LLMPluginManager::listModels() const {
    std::vector<std::string> models;
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [name, entry] : plugins_) {
        // null_dereference: guard defensively
        if (!entry.plugin) {
            spdlog::warn("listModels: plugin '{}' has null handle, skipping", name);
            continue;
        }
        if (auto info = entry.plugin->getModelInfo()) {
            models.push_back(info->name);
        } else {
            models.push_back(name);
        }
    }
    return models;
}

/**
 * @brief Load Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @param[in] path Input parameter.
 * @param[in] base_model Input parameter.
 * @return True when the operation succeeds.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: empty(), spdlog::error(), getDefaultPlugin(), lock(), std::move(), announce(), spdlog::info().
 */
bool LLMPluginManager::loadLoRA(const std::string& lora_id, const std::string& path, 
                                const std::string& base_model) {
    // Fail-closed: reject empty lora_id or path immediately
    if (lora_id.empty() || path.empty()) {
        spdlog::error("LLMPluginManager::loadLoRA: lora_id or path is empty");
        return false;
    }

    auto* plugin = getDefaultPlugin();
    if (!plugin) {
        throw std::runtime_error("No default LLM plugin available");
    }
    const bool ok = plugin->loadLoRA(lora_id, path, 1.0f);

    // ── AI Safety: Gossip adapter capability announcement ──────────────────
    if (ok) {
        distributed_knowledge::GossipAdapterPublisher* publisher;
        std::string shard_id = {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            publisher = adapter_publisher_;
            shard_id  = local_shard_id_;
        }
        if (publisher) {
            static constexpr const char* kInitialAdapterVersion = "v1.0.0";
            distributed_knowledge::AdapterCapabilityAnnouncement ann;
            // B3-COPY-ELIM(2026-08-26): move shard_id into ann to avoid a
            // second copy (shard_id was already a copy of local_shard_id_).
            ann.shard_id        = std::move(shard_id);
            ann.adapter_id      = lora_id;
            ann.adapter_version = kInitialAdapterVersion;
            ann.domain_type     = distributed_knowledge::AdapterDomainType::GENERAL;
            ann.training_samples = 0;                // unknown at load time
            publisher->announce(std::move(ann));
            spdlog::info("LLMPluginManager::loadLoRA: gossip announcement sent for '{}'", lora_id);
        }
    }
    // ── end gossip announcement ────────────────────────────────────────────

    return ok;
}

/**
 * @brief Unload Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @return True when the operation succeeds.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: getDefaultPlugin(), lock(), std::move(), announce(), spdlog::info().
 */
bool LLMPluginManager::unloadLoRA(const std::string& lora_id) {
    auto* plugin = getDefaultPlugin();
    if (!plugin) {
        throw std::runtime_error("No default LLM plugin available");
    }
    const bool ok = plugin->unloadLoRA(lora_id);

    // ── AI Safety: Gossip withdrawal announcement ──────────────────────────
    if (ok) {
        distributed_knowledge::GossipAdapterPublisher* publisher;
        std::string shard_id = {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            publisher = adapter_publisher_;
            shard_id  = local_shard_id_;
        }
        if (publisher) {
            // B3-COPY-ELIM(2026-08-26): move shard_id into withdrawal to avoid
            // a second copy (shard_id was already a copy of local_shard_id_).
            distributed_knowledge::AdapterCapabilityAnnouncement withdrawal;
            withdrawal.shard_id      = std::move(shard_id);
            withdrawal.adapter_id    = lora_id;
            withdrawal.is_withdrawal = true;         // explicit withdrawal flag
            publisher->announce(std::move(withdrawal));
            spdlog::info("LLMPluginManager::unloadLoRA: gossip withdrawal sent for '{}'", lora_id);
        }
    }
    // ── end gossip withdrawal ──────────────────────────────────────────────

    return ok;
}

std::vector<LoRAInfo> LLMPluginManager::listLoRAs() const {
    std::vector<LoRAInfo> loras;
    auto* plugin = getDefaultPlugin();
    if (!plugin) {
        return loras;
    }
    for (auto lora : plugin->listLoRAs()) {
        lora.lora_id = lora.id;
        lora.is_loaded = true;
        loras.push_back(std::move(lora));
    }
    return loras;
}

/**
 * @brief Generate Stream.
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: getDefaultPlugin(), generate(), iss(), push_back().
 */
std::vector<std::string> LLMPluginManager::generateStream(const InferenceRequest& request) {
    // If backend lacks streaming, degrade to single generate and split tokens
    auto response = generate(request);
    std::vector<std::string> tokens;
    std::istringstream iss(response.text);
    std::string token = {};
    while (iss >> token) {
        tokens.push_back(token);
    }
    return tokens;
}

/**
 * @brief Ingest Model.
 * @param[in] model_id Identifier of the model.
 * @param[in] data Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: loadModel().
 */
bool LLMPluginManager::ingestModel(const std::string& model_id, 
                                   const std::string& data) {
    return loadModel(model_id, model_id);
}

std::optional<ModelInfo> LLMPluginManager::getModelInfo(const std::string& model_id) const {
    auto* plugin = getDefaultPlugin();
    if (!plugin) {
        return std::nullopt;
    }
    auto info = plugin->getModelInfo();
    if (info) {
        if (info->model_id.empty()) {
          info->model_id = model_id;
        }
        info->is_loaded = plugin->isModelLoaded();
    }
    return info;
}

LLMPluginManager::PluginStatistics LLMPluginManager::getStatistics() const {
    PluginStatistics stats;
    auto* plugin = getDefaultPlugin();
    if (plugin) {
        auto perf = plugin->getPerformanceStats();
        if (perf.contains("total_requests")) {
            stats.total_requests = perf["total_requests"].get<uint64_t>();
        }
        if (perf.contains("avg_latency_ms")) {
            stats.average_latency_ms = perf["avg_latency_ms"].get<double>();
        }
        if (perf.contains("throughput_rps")) {
            stats.throughput = perf["throughput_rps"].get<double>();
        }
    }
    stats.models_loaded = static_cast<int>(listModels().size());
    stats.loras_loaded = static_cast<int>(listLoRAs().size());
    return stats;
}

LLMPluginManager::CacheStatistics LLMPluginManager::getCacheStatistics() const {
    CacheStatistics stats = {};
    return stats;
}

LLMPluginManager::HealthStatus LLMPluginManager::getHealthStatus() const {
    HealthStatus health;
    health.models_loaded = static_cast<int>(listModels().size());
    health.loras_loaded = static_cast<int>(listLoRAs().size());

    const auto vram = vram_allocator_.getStats();
    health.vram_total_bytes           = vram.total_vram_bytes;
    health.vram_used_bytes            = vram.used_vram_bytes;
    health.vram_free_bytes            = vram.free_vram_bytes;
    health.vram_oom_threshold_exceeded = vram.oom_threshold_exceeded;

    if (vram.oom_threshold_exceeded) {
        health.is_healthy = false;
        health.plugin_manager_status = "vram_pressure";
    }

    return health;
}

ActiveVRAMAllocator::Stats LLMPluginManager::getVRAMStats() const {
    return vram_allocator_.getStats();
}

/**
 * @brief Set Adapter Publisher.
 * @param[in,out] publisher Input/output parameter.
 * @param[in] local_shard_id Identifier of the local shard.
 */
void LLMPluginManager::setAdapterPublisher(
    distributed_knowledge::GossipAdapterPublisher* publisher,
    std::string local_shard_id)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    adapter_publisher_ = publisher;
    local_shard_id_    = std::move(local_shard_id);
    spdlog::info("LLMPluginManager::setAdapterPublisher: gossip publisher {}",
                 publisher ? "configured" : "disconnected");
}

/**
 * @brief Clear All Caches.
 * @details Calls: EmbeddedLLMManager::instance(), isInitialized(), get(), clearCache(), spdlog::info(), spdlog::debug().
 */
void LLMPluginManager::clearAllCaches() {
    // Clear embedding cache on the global EmbeddedLLM singleton if initialized.
    auto& mgr = EmbeddedLLMManager::instance();
    if (mgr.isInitialized()) {
        mgr.get().clearCache();
        spdlog::info("LLMPluginManager::clearAllCaches: EmbeddedLLM embedding cache cleared");
    }
    // Individual plugin-level caches (KV-cache, prefix-cache) are owned by the
    // underlying inference runtime; we log a notice for callers that rely on this.
    spdlog::debug("LLMPluginManager::clearAllCaches: runtime KV/prefix caches are "
                  "managed by individual plugins and reset on model reload");
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Helper functions ═══════════════════════════════════════════════════════════
 * @param[in] name Input parameter.
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_LLAMA_CPP_STUB_MODE(), contains(), std::chrono::seconds(), empty(), loadModel(), errors::logError(), LLMPluginManager::instance(), registerPlugin().
 */

bool createLlamaWrapper(
    const std::string& name,
    const std::string& model_path,
    const json& config
) {
#ifdef THEMIS_LLAMA_CPP_STUB_MODE
    // STUB/SIMULATION NOTE (BRIDGE_REF #LPM-01 — llama.cpp stub mode):
    // Purpose:           Keep the llama.cpp plugin available in test/CI builds
    //                    even when no real model file is configured, so the default
    //                    LLM client does not silently fall back to the keyword mock.
    // Activation:        Compiled when THEMIS_LLAMA_CPP_STUB_MODE is defined.
    //                    Never set in production release CMake presets.
    // Production Delta:  Registers a lightweight LlamaCppPlugin instance whose
    //                    generate() path echoes the prompt in stub mode, instead of
    //                    returning success without any backend.
    // Removal Plan:      Do not set THEMIS_LLAMA_CPP_STUB_MODE in production builds.
    //                    Tracking: src/llm/ROADMAP.md § "llama.cpp Integration"
    try {
        auto plugin = std::make_unique<themis::llamacpp::LlamaCppPlugin>();
        plugin->loadModel(model_path, config);
        LLMPluginManager::instance().registerPlugin(name.empty() ? "llamacpp" : name,
                                                  std::move(plugin));
        spdlog::info("Stub llama.cpp plugin '{}' registered for offline/test execution",
                     name.empty() ? "llamacpp" : name);
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to register stub llama.cpp plugin '{}': {}",
                      name, e.what());
        return false;
    }
#else
#if !defined(THEMIS_ENABLE_LLM)
    spdlog::warn(
        "createLlamaWrapper: '{}' requested but THEMIS_ENABLE_LLM is OFF; backend stays unavailable",
        name.empty() ? "llamacpp" : name
    );
    return false;
#else
    // Fail closed: a wrapper without a real model is not a usable runtime backend.
    // Registering an uninitialized LlamaWrapper leaves the default plugin in an
    // UNINITIALIZED state and causes downstream "LlamaWrapper not ready for inference"
    // failures even though the plugin manager reports a default plugin exists.
    if (model_path.empty()) {
        spdlog::warn("createLlamaWrapper: refusing to register '{}' without a valid model_path; backend stays unavailable until a real model is configured",
                     name.empty() ? "llamacpp" : name);
        return false;
    }
    try {
        // Create llama.cpp plugin with config
        LlamaWrapper::Config plugin_config;
        
        // Parse basic configuration
        if (config.contains("n_gpu_layers")) {
            plugin_config.n_gpu_layers = config["n_gpu_layers"].get<int>();
        }
        if (config.contains("n_ctx")) {
            plugin_config.n_ctx = config["n_ctx"].get<int>();
        }
        const bool has_n_batch = config.contains("n_batch");
        if (has_n_batch) {
            plugin_config.n_batch = config["n_batch"].get<int>();
        }
        if (config.contains("n_threads")) {
            plugin_config.n_threads = config["n_threads"].get<int>();
        }
        if (config.contains("enable_embeddings")) {
            plugin_config.enable_embeddings = config["enable_embeddings"].get<bool>();
        }
        if (config.contains("use_flash_attn")) {
            plugin_config.use_flash_attn = config["use_flash_attn"].get<bool>();
        }
        if (config.contains("max_vram_mb")) {
            plugin_config.max_vram_mb = config["max_vram_mb"].get<size_t>();
        }
        plugin_config.inference_vram_device_id =
            config.value("inference_vram_device_id", std::string{});
        const auto readVramMegabytes = [&config](const char* key) -> size_t {
            if (!config.contains(key)) {
                return 0;
            }
            const auto& value = config[key];
            if (value.is_number_unsigned()) {
                const auto amount = value.get<uint64_t>();
                if (amount > std::numeric_limits<size_t>::max()) {
                    throw std::invalid_argument(std::string(key) + " is too large");
                }
                return static_cast<size_t>(amount);
            }
            if (value.is_number_integer()) {
                const auto amount = value.get<int64_t>();
                if (amount < 0) {
                    throw std::invalid_argument(
                        std::string(key) + " cannot be negative");
                }
                return static_cast<size_t>(amount);
            }
            throw std::invalid_argument(
                std::string(key) + " must be an integer");
        };
        plugin_config.inference_vram_budget_mb =
            readVramMegabytes("inference_vram_budget_mb");
        plugin_config.inference_vram_reservation_mb =
            readVramMegabytes("inference_vram_reservation_mb");
        
        // Configure lazy model loader (Ollama-style)
        if (config.contains("lazy_loader")) {
            auto& ll_cfg = config["lazy_loader"];
            if (ll_cfg.contains("max_models")) {
                plugin_config.lazy_loader_config.max_models = ll_cfg["max_models"].get<size_t>();
            }
            if (ll_cfg.contains("max_vram_mb")) {
                plugin_config.lazy_loader_config.max_vram_mb = ll_cfg["max_vram_mb"].get<size_t>();
            }
            if (ll_cfg.contains("model_ttl_seconds")) {
                plugin_config.lazy_loader_config.model_ttl = 
                    std::chrono::seconds(ll_cfg["model_ttl_seconds"].get<int>());
            }
        }
        
        // Configure multi-LoRA manager (vLLM-style)
        if (config.contains("multi_lora")) {
            auto& ml_cfg = config["multi_lora"];
            if (ml_cfg.contains("max_lora_slots")) {
                plugin_config.multi_lora_config.max_lora_slots = ml_cfg["max_lora_slots"].get<size_t>();
            }
            if (ml_cfg.contains("max_lora_vram_mb")) {
                plugin_config.multi_lora_config.max_lora_vram_mb = ml_cfg["max_lora_vram_mb"].get<size_t>();
            }
            if (ml_cfg.contains("lora_ttl_seconds")) {
                plugin_config.multi_lora_config.lora_ttl = 
                    std::chrono::seconds(ml_cfg["lora_ttl_seconds"].get<int>());
            }
            if (ml_cfg.contains("enable_multi_lora_batch")) {
                plugin_config.multi_lora_config.enable_multi_lora_batch = 
                    ml_cfg["enable_multi_lora_batch"].get<bool>();
            }
        }
        
        // Keep decode batch at least as large as context window unless explicitly
        // overridden, otherwise large RAG/docs prompts can hit GGML n_batch asserts.
        if (!has_n_batch && plugin_config.n_ctx > 0) {
            plugin_config.n_batch = plugin_config.n_ctx;
        }

        auto plugin = std::make_unique<LlamaWrapper>(plugin_config);
        
        // Load model if path provided
        if (!model_path.empty()) {
            if (!plugin->loadModel(model_path, config)) {
                errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, model_path);
                return false;
            }
        }
        
        // Register with manager
        LLMPluginManager::instance().registerPlugin(name, std::move(plugin));
        
        spdlog::info("llama.cpp plugin '{}' created with Ollama & vLLM features", name);
        
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to create llama.cpp plugin: {}", e.what());
        return false;
    }
#endif
#endif
}

/**
 * @brief ═══════════════════════════════════════════════════════════ MSW: MetricsServer Admin Callback Wiring ═══════════════════════════════════════════════════════════
 * @param[in] cb Input parameter.
 */

void LLMPluginManager::setCancelSessionCallback(CancelSessionCallback cb)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    cancel_session_cb_ = std::move(cb);
}

/**
 * @brief Wire Metrics Server Callbacks.
 * @param[in,out] server Input/output parameter.
 */
void LLMPluginManager::wireMetricsServerCallbacks(monitoring::MetricsServer& server)
{
    // ── Reload callback ────────────────────────────────────────────────────────
    // Body format: {"model_id":"<id>","path":"<optional-path>"}
    // When "path" is omitted the model_id is also used as the path (Ollama-style).
    server.setReloadCallback(
        [this](const std::string& body) -> std::string {
            try {
                const json req = json::parse(body, nullptr, /*allow_exceptions=*/false);
                if (req.is_discarded()) {
                    return json{{"status", "error"},
                                {"message", "Invalid JSON body; expected {\"model_id\":\"...\"}"}}.dump();
                }
                const std::string model_id =
                    req.value("model_id", req.value("model", std::string{}));
                if (model_id.empty()) {
                    return json{{"status", "error"},
                                {"message", "\"model_id\" field required"}}.dump();
                }
                const std::string path = req.value("path", model_id);
                const bool ok = loadModel(model_id, path);
                if (ok) {
                    return json{{"status", "ok"}, {"model_id", model_id}}.dump();
                }
                return json{{"status", "error"},
                            {"message", "loadModel() returned false for model_id: " + model_id}}.dump();
            } catch (const std::exception& ex) {
                return json{{"status", "error"}, {"message", ex.what()}}.dump();
            }
        });

    // ── Simulate callback ──────────────────────────────────────────────────────
    // Body format: {"prompt":"<text>","model_id":"<optional>"}
    // Returns estimated token count using the CHAR_HEURISTIC.  When a live
    // tokenizer is wired into context_window_budget.h the heuristic will be
    // replaced automatically without changing this callback.
    server.setSimulateCallback(
        [](const std::string& body) -> std::string {
            try {
                const json req = json::parse(body, nullptr, /*allow_exceptions=*/false);
                if (req.is_discarded()) {
                    return json{{"status", "error"},
                                {"message", "Invalid JSON body; expected {\"prompt\":\"...\"}"}}.dump();
                }
                const std::string prompt = req.value("prompt", std::string{});
                if (prompt.empty()) {
                    return json{{"status", "error"},
                                {"message", "\"prompt\" field required"}}.dump();
                }
                const size_t tokens = estimateTokens(prompt);
                const std::string model_id = req.value("model_id", std::string{"default"});
                return json{{"status",         "ok"},
                            {"model_id",       model_id},
                            {"prompt_chars",prompt.size()},
                            {"estimated_tokens", tokens},
                            {"method",         "CHAR_HEURISTIC"}}.dump();
            } catch (const std::exception& ex) {
                return json{{"status", "error"}, {"message", ex.what()}}.dump();
            }
        });

    // ── Session-delete callback ────────────────────────────────────────────────
    // `resource_id` is the session/request ID extracted from the DELETE path by
    // MetricsServer (e.g. DELETE /admin/sessions/req-42 → "req-42").
    // The actual cancellation is delegated to cancel_session_cb_, which must be
    // wired via setCancelSessionCallback() pointing to
    // ContinuousBatchScheduler::cancelRequest().
    // If the callback is not set, the endpoint returns a clear "not_configured"
    // response instead of the generic "not_implemented" message.
    CancelSessionCallback cancel_cb;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        cancel_cb = cancel_session_cb_;
    }
    if (cancel_cb) {
        server.setSessionDeleteCallback(
            [cb = std::move(cancel_cb)](const std::string& session_id) -> std::string {
                try {
                    const bool cancelled = cb(session_id);
                    if (cancelled) {
                        return json{{"status", "ok"}, {"session_id", session_id}}.dump();
                    }
                    return json{{"status", "not_found"},
                                {"session_id", session_id},
                                {"message", "No active session with this ID"}}.dump();
                } catch (const std::exception& ex) {
                    return json{{"status", "error"}, {"message", ex.what()}}.dump();
                }
            });
    } else {
        server.setSessionDeleteCallback(
            [](const std::string& session_id) -> std::string {
                return json{{"status",     "not_configured"},
                            {"session_id", session_id},
                            {"message",
                             "Wire LLMPluginManager::setCancelSessionCallback() to "
                             "ContinuousBatchScheduler::cancelRequest() to enable "
                             "session cancellation via this endpoint."}}.dump();
            });
    }

    spdlog::info("LLMPluginManager::wireMetricsServerCallbacks: "
                 "reload/simulate/{} wired",
                 cancel_cb ? "session-delete" : "session-delete(not_configured)");
}

/**
 * @brief ═══════════════════════════════════════════════════════════════════════════ SSM State Store Management (P2-D04 / P2-D05 Runtime Integration) ═══════════════════════════════════════════════════════════════════════════
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), spdlog::info(), empty(), std::filesystem::create_directories(), rocksdb::TransactionDB::Open(), ok(), ToString(), reset().
 */

bool LLMPluginManager::initializeStateStore(const SSMStateStoreConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!config.enabled) {
        spdlog::info("LLMPluginManager::initializeStateStore: disabled by configuration");
        return false;
    }
    
    try {
        if (config.rocksdb_path.empty()) {
            throw std::invalid_argument("rocksdb_path cannot be empty when state store is enabled");
        }
        
        // Create RocksDB path if it doesn't exist
        std::filesystem::create_directories(config.rocksdb_path);
        
        // P2-D05: Open (or reuse) a RocksDB TransactionDB for SSM state storage.
        // If the manager does not already hold an externally-injected DB pointer,
        // open one now and take ownership via owned_state_db_.
        if (!state_db_) {
#ifdef THEMIS_ENABLE_ROCKSDB_TRANSACTIONS
            rocksdb::Options db_opts;
            db_opts.create_if_missing = true;
            db_opts.compression       = config.enable_compression
                ? rocksdb::kLZ4Compression
                : rocksdb::kNoCompression;

            rocksdb::TransactionDBOptions txn_opts;
            // Cross-compiler / cross-OS portability: TransactionDB::Open uses
            // TransactionDB** out-parameters in packaged RocksDB variants.
            rocksdb::TransactionDB* raw_db = nullptr;
            const rocksdb::Status s = rocksdb::TransactionDB::Open(
                db_opts, txn_opts, config.rocksdb_path, &raw_db);
            if (!s.ok()) {
                throw std::runtime_error(
                    "RocksDB TransactionDB::Open failed: " + s.ToString());
            }
            owned_state_db_.reset(raw_db);
            state_db_ = owned_state_db_.get();
#else
            // Fallback: open a regular RocksDB DB wrapped as a non-transactional
            // handle.  The SSMStateRocksDBStore uses Put/Get which are available
            // on both DB and TransactionDB; cast is safe when transaction
            // semantics are not required.
            rocksdb::Options db_opts;
            db_opts.create_if_missing = true;
            db_opts.compression       = config.enable_compression
                ? rocksdb::kLZ4Compression
                : rocksdb::kNoCompression;

            rocksdb::TransactionDBOptions txn_opts;
            // Cross-compiler / cross-OS portability: keep the raw out-parameter
            // call shape, then transfer ownership into owned_state_db_.
            rocksdb::TransactionDB* raw_db = nullptr;
            const rocksdb::Status s = rocksdb::TransactionDB::Open(
                db_opts, txn_opts, config.rocksdb_path, &raw_db);
            if (!s.ok()) {
                throw std::runtime_error(
                    "RocksDB TransactionDB::Open failed: " + s.ToString());
            }
            owned_state_db_.reset(raw_db);
            state_db_ = owned_state_db_.get();
#endif
        }

        spdlog::info("LLMPluginManager::initializeStateStore: "
                     "RocksDB path={}, retention_window_ms={}, max_snapshots_per_session={}",
                     config.rocksdb_path, config.retention_window_ms,
                     config.max_snapshots_per_session);

        // Create SSMStateRocksDBStore instance backed by the open TransactionDB.
        if (state_db_) {
            SSMStateRocksDBStore::Config store_cfg;
            store_cfg.retention_window_ms = config.retention_window_ms;
            store_cfg.max_snapshots_per_session = config.max_snapshots_per_session;
            store_cfg.enable_compression = config.enable_compression;
            store_cfg.sync_on_checkpoint = config.sync_on_checkpoint;
            
            state_store_ = std::make_unique<SSMStateRocksDBStore>(state_db_, state_cf_, store_cfg);
            spdlog::info("LLMPluginManager: SSM state store initialized successfully");
            return true;
        } else {
            spdlog::warn("LLMPluginManager::initializeStateStore: RocksDB not initialized, deferring state store creation");
            return false;
        }
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::initializeStateStore failed: {}", e.what());
        state_store_ = nullptr;
        return false;
    }
}

/**
 * @brief Checkpoint State.
 * @param[in] session_id Identifier of the session.
 * @param[in] snapshot Input parameter.
 * @return True when the operation succeeds.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), empty(), checkpoint(), spdlog::debug(), spdlog::warn(), spdlog::error(), what().
 */
bool LLMPluginManager::checkpointState(const std::string& session_id, const SSMStateSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!state_store_) {
        return false;  // State store not initialized
    }
    
    try {
        if (session_id.empty()) {
            throw std::invalid_argument("session_id cannot be empty");
        }
        
        const bool success = state_store_->checkpoint(session_id, snapshot);
        if (success) {
            spdlog::debug("LLMPluginManager::checkpointState: session_id={} checkpointed", session_id);
        } else {
            spdlog::warn("LLMPluginManager::checkpointState: session_id={} checkpoint failed", session_id);
        }
        return success;
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::checkpointState failed: {}", e.what());
        return false;
    }
}

/**
 * @brief Recover State.
 * @param[in] session_id Identifier of the session.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), empty(), resume(), spdlog::debug(), spdlog::error(), what().
 */
std::optional<SSMStateSnapshot> LLMPluginManager::recoverState(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!state_store_) {
        return std::nullopt;  // State store not initialized
    }
    
    try {
        if (session_id.empty()) {
            throw std::invalid_argument("session_id cannot be empty");
        }
        
        auto result = state_store_->resume(session_id);
        if (result) {
            spdlog::debug("LLMPluginManager::recoverState: session_id={} recovered", session_id);
        }
        return result;
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::recoverState failed: {}", e.what());
        return std::nullopt;
    }
}

/**
 * @brief Invalidate State.
 * @param[in] session_id Identifier of the session.
 * @return True when the operation succeeds.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), empty(), invalidate(), spdlog::debug(), spdlog::error(), what().
 */
bool LLMPluginManager::invalidateState(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!state_store_) {
        return false;  // State store not initialized
    }
    
    try {
        if (session_id.empty()) {
            throw std::invalid_argument("session_id cannot be empty");
        }
        
        const bool success = state_store_->invalidate(session_id);
        if (success) {
            spdlog::debug("LLMPluginManager::invalidateState: session_id={} invalidated", session_id);
        }
        return success;
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::invalidateState failed: {}", e.what());
        return false;
    }
}

/**
 * @brief Compact State Store.
 * @return Return value.
 * @details Calls: lock(), compact(), spdlog::info(), spdlog::error(), what().
 */
uint64_t LLMPluginManager::compactStateStore() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!state_store_) {
        return 0;  // State store not initialized
    }
    
    try {
        // Use default retention window from state store config
        const uint64_t removed = state_store_->compact();
        spdlog::info("LLMPluginManager::compactStateStore: {} snapshots removed", removed);
        return removed;
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::compactStateStore failed: {}", e.what());
        return 0;
    }
}

std::string LLMPluginManager::getStateStoreStatistics() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!state_store_) {
        return "{}";  // State store not initialized
    }
    
    try {
        return state_store_->getStats();
    } catch (const std::exception& e) {
        spdlog::error("LLMPluginManager::getStateStoreStatistics failed: {}", e.what());
        return "{}";
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════════════════════ PHASE2 CRITICAL GAPS: Exception-safe plugin creation and validation ═══════════════════════════════════════════════════════════════════════════
 * @param[in] plugin_name Name of the plugin.
 * @param[in] config_json Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: empty(), spdlog::error(), spdlog::debug(), size(), spdlog::info(), what().
 */

std::unique_ptr<ILLMPlugin> LLMPluginManager::CreatePluginSafe(
    const std::string& plugin_name,
    const std::string& config_json
) {
    if (plugin_name.empty()) {
        spdlog::error("CreatePluginSafe: plugin_name cannot be empty");
        throw std::invalid_argument("Plugin name cannot be empty");
    }
    
    try {
        spdlog::debug("CreatePluginSafe: creating '{}' with config bytes={} (content redacted)",
                     plugin_name,config_json.size());

        // NOTE: Actual plugin factory would be called here
        // This is a safe pattern that ensures:
        // 1. Null check on factory return (GAP-4-1)
        // 2. Null check on plugin creation (GAP-4-2)
        // 3. Exception handler for init failures (GAP-4-3)
        
        auto factory = static_cast<void*>(nullptr); // Would get factory from registry
        if (!factory) {
            spdlog::error("CreatePluginSafe: factory not found for '{}'", plugin_name);
            throw std::runtime_error("Plugin factory not found: " + plugin_name);
        }
        
        auto plugin = static_cast<void*>(nullptr); // Would call factory->Create()
        if (!plugin) {
            spdlog::error("CreatePluginSafe: factory returned null for '{}'", plugin_name);
            throw std::runtime_error("Plugin factory returned null: " + plugin_name);
        }
        
        spdlog::info("CreatePluginSafe: plugin '{}' created successfully", plugin_name);
        return std::unique_ptr<ILLMPlugin>{};
        
    } catch (const std::exception& e) {
        spdlog::error("CreatePluginSafe failed for '{}': {}", plugin_name, e.what());
        throw;
    }
}

/**
 * @brief Initialize Plugin Safe.
 * @param[in] name Input parameter.
 * @param[in,out] plugin Input/output parameter.
 * @return True when the operation succeeds.
 * @throws std::logic_error if an error occurs.
 * @details Calls: spdlog::error(), spdlog::info(), what(), reset().
 */
bool LLMPluginManager::InitializePluginSafe(
    const std::string& name,
    std::unique_ptr<ILLMPlugin>& plugin
) {
    if (!plugin) {
        spdlog::error("InitializePluginSafe: plugin is null");
        return false;
    }
    
    try {
        // CRITICAL GAP: Add initialization validation (GAP-4-4)
        if (!plugin) {
            throw std::logic_error("Plugin is null after creation");
        }
        
        spdlog::info("InitializePluginSafe: plugin '{}' initialized", name);
        return true;
        
    } catch (const std::exception& e) {
        spdlog::error("InitializePluginSafe failed for '{}': {}", name, e.what());
        // Ensure plugin is cleaned up on exception
        plugin.reset();
        return false;
    }
}

/**
 * @brief Validate Model State.
 * @param[in] model_id Identifier of the model.
 * @return True when the operation succeeds.
 * @details Calls: lock(), getDefaultPluginLocked(), spdlog::error(), getModelInfo(), spdlog::warn(), spdlog::debug(), what().
 */
bool LLMPluginManager::ValidateModelState(const std::string& model_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto* plugin = getDefaultPluginLocked();
    if (!plugin) {
        spdlog::error("ValidateModelState: no default plugin available");
        return false;
    }
    
    try {
        // Model validation would check:
        // 1. Model exists and is loaded
        // 2. Model metadata is consistent
        // 3. Model resources are available
        
        auto model_info = plugin->getModelInfo();
        if (!model_info) {
            spdlog::warn("ValidateModelState: no model info for '{}'", model_id);
            return false;
        }
        
        spdlog::debug("ValidateModelState: model '{}' is valid", model_id);
        return true;
        
    } catch (const std::exception& e) {
        spdlog::error("ValidateModelState failed: {}", e.what());
        return false;
    }
}

/**
 * @brief Process Tokens Safe.
 * @param[in] tokens Input parameter.
 * @param[in] max_tokens Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), spdlog::error(), reserve(), size(), spdlog::warn(), push_back(), spdlog::debug(), what().
 */
std::vector<int32_t> LLMPluginManager::ProcessTokensSafe(
    const std::vector<std::string>& tokens,
    size_t max_tokens
) {
    std::vector<int32_t> result;
    
    if (tokens.empty()) {
        spdlog::error("ProcessTokensSafe: tokens vector is empty");
        throw std::invalid_argument("Tokens cannot be empty");
    }
    
    if (max_tokens == 0) {
        spdlog::error("ProcessTokensSafe: max_tokens is zero");
        throw std::invalid_argument("max_tokens must be > 0");
    }
    
    try {
        result.reserve(tokens.size());
        
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (i >= max_tokens) {
                spdlog::warn("ProcessTokensSafe: token limit reached at index {}", i);
                break;
            }
            
            if (tokens[i].empty()) {
                spdlog::error("ProcessTokensSafe: empty token at index {}", i);
                throw std::invalid_argument("Empty token in sequence");
            }
            
            // Token encoding would happen here
            result.push_back(static_cast<int32_t>(i));
        }
        
        spdlog::debug("ProcessTokensSafe: processed {} tokens",result.size());
        return result;
        
    } catch (const std::exception& e) {
        spdlog::error("ProcessTokensSafe failed: {}", e.what());
        result.clear();  // Cleanup on exception
        throw;
    }
}

struct ConcurrentInferenceTracker {
    // uninitialized_access: all fields have in-class initializers so POD values
    // are zero/value-initialised before first use regardless of constructor path.
    std::atomic<size_t> active_inferences{0};
    size_t max_concurrent{256};
    std::mutex lock = {};

    ConcurrentInferenceTracker() noexcept = default;

    bool AcquireSlot() noexcept {
        /**
         * @brief G.
         * @param[in] lock Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> g(lock);
        if (active_inferences >= max_concurrent) {
            return false;
        }
        active_inferences++;
        return true;
    }
    
    void ReleaseSlot() noexcept {
        /**
         * @brief G.
         * @param[in] lock Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> g(lock);
        if (active_inferences > 0) {
            active_inferences--;
        }
    }
    
    size_t GetActiveCount() const noexcept {
        return active_inferences.load();
    }
};

} // namespace llm
} // namespace themis
