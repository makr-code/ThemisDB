#pragma once

/**
 * @file llm_plugin_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 96/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "distributed_knowledge/adapter_capability_announcement.h"
#include "llm/active_vram_allocator.h"
#include "llm/grafana_metrics.h"
#include "llm/llm_plugin_interface.h"
#include "llm/llm_api_contract.h"
#include "llm/model_router.h"
#include "llm/runtime_slot.h"
#include "llm/ssm_state_store.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace rocksdb {
    class TransactionDB;
    class ColumnFamilyHandle;
}

namespace themis {
namespace llm {

// Forward declaration
class SSMStateRocksDBStore;
class RuntimeSlotManager;
class RuntimePluginProvider;

class LLMPluginManager {
public:
    LLMPluginManager();
    ~LLMPluginManager() noexcept;
    
    // Prevent copying
    LLMPluginManager(const LLMPluginManager&) = delete;
    LLMPluginManager& operator=(const LLMPluginManager&) = delete;
    
    /**
     * @brief Register Plugin.
     * @param[in] name Input parameter.
     * @param[in] plugin Input parameter.
     */
    void registerPlugin(
        const std::string& name,
        std::unique_ptr<ILLMPlugin> plugin
    );
    
    /**
     * @brief Unregister Plugin.
     * @param[in] name Input parameter.
     */
    void unregisterPlugin(const std::string& name);
    
    /**
     * @brief Get Plugin.
     * @param[in] name Input parameter.
     * @return Pointer to the result.
     */
    ILLMPlugin* getPlugin(const std::string& name) const;
    
    /**
     * @brief Get Default Plugin.
     * @return Pointer to the result.
     */
    ILLMPlugin* getDefaultPlugin() const;

    /**
     * @brief Acquire a lifetime-pinned handle to the current default plugin.
     * @return Shared owner or null when no default plugin is registered.
     * @note This prevents unregister/destruction of the plugin object while the
     *       handle lives. It does not by itself reserve model weights; inference
     *       and model unloading remain serialized by the concrete plugin.
     */
    [[nodiscard]] std::shared_ptr<ILLMPlugin> acquireDefaultPlugin() const;

    /**
     * @brief Acquire shared ownership of the current default plugin.
     * @return A shared plugin handle, or an empty handle when no default exists.
     * @throws std::system_error if locking the manager state fails.
     * @note Selection is synchronized with registration, removal and default
     *       changes. The handle keeps the selected plugin alive across those
     *       changes and manager destruction; it does not synchronize plugin calls.
     */
    [[nodiscard]] std::shared_ptr<ILLMPlugin> getDefaultPluginHandle() const;
    
    /**
     * @brief Set Default Plugin.
     * @param[in] name Input parameter.
     */
    void setDefaultPlugin(const std::string& name);
    
    /**
     * @brief List Plugins.
     * @return Return value.
     */
    std::vector<std::string> listPlugins() const;
    
    /**
     * @brief Has Plugin.
     * @param[in] name Input parameter.
     * @return True when the operation succeeds.
     */
    bool hasPlugin(const std::string& name) const;

    /**
     * @brief Select from capability manifests owned by registered plugins.
     * @return Exact selected plan or an explicit typed rejection.
     * @note Plugin replacement and unregister update manifest ownership under
     *       the same manager lock used by this selection snapshot.
     */
    [[nodiscard]] ModelSelectionDecision selectCapabilityModel(
        const ModelSelectionProfile& profile,
        const ModelHostInventory& inventory,
        const std::string& prompt,
        const json& metadata = json::object()) const;

    /**
     * @brief Register a named fallback profile.
     * @note Registration alone never authorizes fallback; the primary profile
     *       must explicitly name this exact profile ID.
     */
    void registerSelectionProfile(const ModelSelectionProfile& profile);

    bool unregisterSelectionProfile(const std::string& profile_id);
    
    /**
     * @brief Get Aggregated Capabilities.
     * @return Return value.
     */
    json getAggregatedCapabilities() const;
    
    /**
     * @brief Get Aggregated Stats.
     * @return Return value.
     */
    json getAggregatedStats() const;
    
    /**
     * @brief Instance.
     * @return Return value.
     */
    static LLMPluginManager& instance();
    
    /// @brief Route a managed generation request to its selected model plugin.
    /// @param request Request whose prompt and generation budget are bounded.
    /// @return The selected plugin's inference response.
    /// @throws ModelSelectionFailure when a pinned selection profile or exact
    ///         host inventory is missing, or policy/placement rejects the request.
    /// @throws std::invalid_argument if inputs exceed managed limits.
    /// @throws InferenceAdmissionRejected if the process-wide or per-model active-call cap is full.
    /// @throws std::runtime_error if the requested model or default plugin is unavailable.
    InferenceResponse generate(const InferenceRequest& request);
    
    /**
     * @brief Route a managed retrieval-augmented generation request.
     * @param rag_context Retrieved content and token budgets subject to managed limits.
     * @param request Request whose prompt and generation budget are bounded.
     * @return The selected plugin's RAG inference response.
     * @throws ModelSelectionFailure when a pinned selection profile or exact
     *         host inventory is missing, or policy/placement rejects the request.
     * @throws std::invalid_argument if input bytes or token budgets exceed managed limits.
     * @throws InferenceAdmissionRejected if the process-wide or per-model active-call cap is full.
     * @throws std::runtime_error if the requested model or default plugin is unavailable.
     */
    InferenceResponse generateRAG(
        const RAGContext& rag_context,
        const InferenceRequest& request
    );
    
    /**
     * @brief Embed text with the default plugin under shared managed admission.
     * @param text Input passed to the selected embedding backend.
     * @return The embedding produced by the default plugin.
     * @throws InferenceAdmissionRejected if the process-wide or per-model request cap is full.
     * @throws std::runtime_error if no default plugin is available.
     * @note Calls are rejected immediately rather than queued; these count limits do not reserve GPU memory.
     */
    std::vector<float> embed(const std::string& text);

    /**
     * @brief Embed using the default plugin with a content-derived model identity.
     * @param text Non-empty input, at most 1 MiB.
     * @return The vector and identity of the model and extraction algorithm.
     * @throws std::invalid_argument if the input is empty or too large.
     * @throws InferenceAdmissionRejected if the process-wide or per-model request cap is full.
     * @throws std::runtime_error if an identifiable embedding backend is unavailable.
     * @note Calls are rejected immediately rather than queued; this does not reserve GPU memory.
     *       Currently requires the llama.cpp plugin and an immutable model file.
     */
    IdentifiedEmbedding embedIdentified(const std::string& text);

    /**
     * @brief Convenience wrappers for model management
     * @param[in] model_id Identifier of the model.
     * @param[in] path Input parameter.
     * @return True when the operation succeeds.
     */
    bool loadModel(const std::string& model_id, const std::string& path);
    /// Configure the exact multi-runtime path. The manager owns the provider.
    void configureRuntimeSlots(
        ModelHostInventory inventory,
        std::unique_ptr<RuntimePluginProvider> provider);
    /// Configure the production llama.cpp runtime-slot provider.
    void configureLlamaRuntimeSlots(
        ModelHostInventory inventory,
        const json& wrapper_config = json::object());
    /// Pin the server-owned profile, host snapshot and exact active runtime.
    void configureServerInference(
        ModelSelectionProfile profile,
        ModelHostInventory inventory,
        std::string runtime_slot_id);
    [[nodiscard]] std::shared_ptr<RuntimeSlotManager>
    runtimeSlotManager() const;
    [[nodiscard]] std::string serverRuntimeSlotId() const;
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> loadRuntimeModel(
        const RuntimeSlotConfig& slot,
        const std::string& path,
        const json& plugin_config);
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> registerRuntimeSlot(
        const RuntimeSlotConfig& slot,
        const std::string& path,
        const json& plugin_config);
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> loadLoRAForSlot(
        const RuntimeLoRABindingIdentity& binding,
        const std::string& adapter_path,
        float scale = 1.0F);
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> restartRuntimeModel(
        const RuntimeSlotConfig& slot,
        const std::string& path,
        const json& plugin_config);
    [[nodiscard]] std::optional<RuntimeSlotStatus> getRuntimeSlotStatus(
        const std::string& runtime_slot_id) const;
    [[nodiscard]] std::vector<RuntimeSlotStatus> listRuntimeSlots() const;
    /**
     * @brief Unload Model.
     * @param[in] model_id Identifier of the model.
     */
    void unloadModel(const std::string& model_id);
    /**
     * @brief List Models.
     * @return Return value.
     */
    std::vector<std::string> listModels() const;

    /**
     * @brief Convenience wrappers for LoRA management
     * @param[in] lora_id Identifier of the lora.
     * @param[in] path Input parameter.
     * @param[in] base_model Input parameter.
     * @return True when the operation succeeds.
     */
    bool loadLoRA(const std::string& lora_id, const std::string& path, const std::string& base_model);
    /**
     * @brief Unload Lo RA.
     * @param[in] lora_id Identifier of the lora.
     * @return True when the operation succeeds.
     */
    bool unloadLoRA(const std::string& lora_id);
    /**
     * @brief List Lo RAs.
     * @return Return value.
     */
    std::vector<LoRAInfo> listLoRAs() const;

    /**
     * @brief Streaming and ingestion helpers
     * @param[in] request Input parameter.
     * @return Return value.
     * @throws InferenceAdmissionRejected if the process-wide or per-model request cap is full.
     */
    std::vector<std::string> generateStream(const InferenceRequest& request);
    /**
     * @brief Ingest Model.
     * @param[in] model_id Identifier of the model.
     * @param[in] data Input parameter.
     * @return True when the operation succeeds.
     */
    bool ingestModel(const std::string& model_id, const std::string& data);
    /**
     * @brief Get Model Info.
     * @param[in] model_id Identifier of the model.
     * @return Return value.
     */
    std::optional<ModelInfo> getModelInfo(const std::string& model_id) const;

    uint64_t getPluginOperationCount() const {
        return plugin_operation_count_.load(std::memory_order_acquire);
    }

    struct PluginStatistics {
        int models_loaded = 0;
        int loras_loaded = 0;
        uint64_t total_requests = 0;
        double throughput = 0.0;
        double average_latency_ms = 0.0;
        double cache_hit_rate = 0.0;
        int active_workers = 0;
        int queue_depth = 0;
    };

    struct CacheStatistics {
        size_t response_cache_hits = 0;
        size_t response_cache_misses = 0;
        size_t response_cache_entries = 0;
        double response_cache_hit_rate = 0.0;
        size_t prefix_cache_hits = 0;
        size_t prefix_cache_misses = 0;
        size_t prefix_cache_entries = 0;
        double prefix_cache_hit_rate = 0.0;
    };

    struct HealthStatus {
        bool is_healthy = true;
        std::string plugin_manager_status = "ok";
        std::string async_engine_status = "ok";
        int models_loaded = 0;
        int loras_loaded = 0;
        // VRAM pressure summary (populated from ActiveVRAMAllocator)
        size_t vram_total_bytes = 0;
        size_t vram_used_bytes  = 0;
        size_t vram_free_bytes  = 0;
        bool   vram_oom_threshold_exceeded = false;
    };

    struct SSMStateStoreConfig {
        // Enable SSM state persistence
        bool enabled = false;

        // Path to RocksDB database directory for state storage
        std::string rocksdb_path = "";

        // Retention window for snapshots (milliseconds)
        int64_t retention_window_ms = 24 * 60 * 60 * 1000;  // 24 hours

        // Maximum snapshots per session
        int32_t max_snapshots_per_session = 100;

        // Enable compression for stored snapshots
        bool enable_compression = true;

        // Sync writes to disk (safety vs. performance tradeoff)
        bool sync_on_checkpoint = false;
    };

    /**
     * @brief Return access control statistics.
     * @return Access control statistics.
     */
    PluginStatistics getStatistics() const;
    /**
     * @brief Get Cache Statistics.
     * @return Return value.
     */
    CacheStatistics getCacheStatistics() const;
    /**
     * @brief Get Health Status.
     * @return Return value.
     */
    HealthStatus getHealthStatus() const;
    /**
     * @brief Clear All Caches.
     */
    void clearAllCaches();

    /**
     * @brief Get VRAMStats.
     * @return Return value.
     */
    ActiveVRAMAllocator::Stats getVRAMStats() const;

    // ── MSW: MetricsServer Admin Callback Wiring ─────────────────────────────

    using CancelSessionCallback = std::function<bool(const std::string& session_id)>;

    /**
     * @brief Set Cancel Session Callback.
     * @param[in] cb Input parameter.
     */
    void setCancelSessionCallback(CancelSessionCallback cb);

    /**
     * @brief Wire Metrics Server Callbacks.
     * @param[in,out] server Input/output parameter.
     */
    void wireMetricsServerCallbacks(monitoring::MetricsServer& server);
    void setAdapterPublisher(
        distributed_knowledge::GossipAdapterPublisher* publisher,
        std::string local_shard_id = "");

    /**
     * @brief ═══════════════════════════════════════════════════════════ SSM State Store Management (P2-D04 / P2-D05 Runtime Integration) ═══════════════════════════════════════════════════════════
     * @param[in] config Input parameter.
     * @return True when the operation succeeds.
     */

    bool initializeStateStore(const SSMStateStoreConfig& config);

    /**
     * @brief Checkpoint State.
     * @param[in] session_id Identifier of the session.
     * @param[in] snapshot Input parameter.
     * @return True when the operation succeeds.
     */
    bool checkpointState(const std::string& session_id, const SSMStateSnapshot& snapshot);

    /**
     * @brief Recover State.
     * @param[in] session_id Identifier of the session.
     * @return Return value.
     */
    std::optional<SSMStateSnapshot> recoverState(const std::string& session_id);

    /**
     * @brief Invalidate State.
     * @param[in] session_id Identifier of the session.
     * @return True when the operation succeeds.
     */
    bool invalidateState(const std::string& session_id);

    /**
     * @brief Compact State Store.
     * @return Return value.
     */
    uint64_t compactStateStore();

    /**
     * @brief Get State Store Statistics.
     * @return Return value.
     */
    std::string getStateStoreStatistics() const;


    std::vector<int32_t> ProcessTokensSafe(
        const std::vector<std::string>& tokens,
        size_t max_tokens = 8192
    );

private:
    struct PluginEntry {
        std::string name;
        std::shared_ptr<ILLMPlugin> plugin;
        std::optional<ModelCapabilityManifest> capability_manifest;
    };
    
    std::unordered_map<std::string, PluginEntry> plugins_;
    std::string default_plugin_name_;
    mutable std::mutex mutex_;
    ModelRouter capability_router_;

    // Wave-B L7: thread-safety audit — added std::atomic/mutex for concurrent access
    // plugin_operation_count_ tracks total registerPlugin() calls atomically so that
    // concurrent registrations from multiple threads yield an exact final count
    // (verified by test L7-TS-04 via 8-thread stress).
    std::atomic<uint64_t> plugin_operation_count_{0};
    ActiveVRAMAllocator vram_allocator_;
    
    // THREAD-SAFETY: Protects vram_allocator_ and vram_handles_ to ensure
    // atomic registration/deregistration and prevent data races during
    // loadModel() / unloadModel() / getHealthStatus() sequences.
    mutable std::mutex vram_mutex_;

    std::unordered_map<std::string, ActiveVRAMAllocator::AllocationHandle> vram_handles_;

    CancelSessionCallback cancel_session_cb_;
    distributed_knowledge::GossipAdapterPublisher* adapter_publisher_ = nullptr;

    std::string local_shard_id_;

    std::unique_ptr<SSMStateRocksDBStore> state_store_;
    
    std::unique_ptr<rocksdb::TransactionDB> owned_state_db_;
    std::unique_ptr<RuntimePluginProvider> runtime_provider_;
    std::shared_ptr<RuntimeSlotManager> runtime_slots_;
    std::optional<ModelSelectionProfile> server_selection_profile_;
    std::optional<ModelHostInventory> server_host_inventory_;
    std::string server_runtime_slot_id_;

    rocksdb::TransactionDB* state_db_ = nullptr;
    
    rocksdb::ColumnFamilyHandle* state_cf_ = nullptr;
    
    /**
     * @brief Get Default Plugin Locked.
     * @return Pointer to the result.
     */
    ILLMPlugin* getDefaultPluginLocked() const;
    std::shared_ptr<ILLMPlugin> getPluginHandleForModel(
        const std::string& model_id) const;
};

/**
 * @brief Create and register the llama.cpp plugin for a model.
 * @param name Registry name; an empty value uses "llamacpp".
 * @param model_path Path to the model file; an empty path is rejected.
 * @param config Optional configuration object. In particular,
 *        `enable_embeddings` configures embedding extraction on the model
 *        context and wrapper.
 * @return True when the model loads and the plugin is registered; false when
 *         configuration, model loading, or plugin setup fails.
 */
[[nodiscard]] bool createLlamaWrapper(
    const std::string& name = "llamacpp",
    const std::string& model_path = "",
    const json& config = {}
);

} // namespace llm
} // namespace themis
