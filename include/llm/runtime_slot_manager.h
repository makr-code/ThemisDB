#pragma once

/**
 * @file runtime_slot_manager.h
 * @brief Thread-safe ownership and lifecycle manager for runtime slots.
 */

#include "llm/llm_plugin_interface.h"
#include "llm/model_lease.h"
#include "llm/runtime_slot.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis::llm {

class RuntimeSlotUse;

/**
 * Owns exactly one plugin per live runtime slot and one shared reservation
 * registry across all slots. Provider and registry lifetimes are controlled by
 * this object; the provider must therefore remain valid for this manager.
 */
class RuntimeSlotManager {
public:
    RuntimeSlotManager(RuntimePluginProvider& provider,
                       ModelHostInventory inventory);
    ~RuntimeSlotManager() noexcept;

    RuntimeSlotManager(const RuntimeSlotManager&) = delete;
    RuntimeSlotManager& operator=(const RuntimeSlotManager&) = delete;

    /// Create, reserve and load one slot as one all-or-nothing operation.
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> load(
        const RuntimeSlotConfig& config,
        const std::string& model_path,
        const json& plugin_config);

    /// Retry a failed or unloaded slot. A failed retry leaves the prior status.
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> restart(
        const RuntimeSlotConfig& config,
        const std::string& model_path,
        const json& plugin_config);

    /// Rejects an unload while an operation is in flight.
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> unload(
        const std::string& model_or_slot_id);
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> loadLoRAForSlot(
        const RuntimeLoRABindingIdentity& binding,
        const std::string& adapter_path,
        float scale);
    [[nodiscard]] RuntimeSlotOutcome<RuntimeSlotStatus> unloadLoRAForSlot(
        const std::string& runtime_slot_id,
        const std::string& adapter_id);

    [[nodiscard]] RuntimeSlotUse acquireForModel(const std::string& model_id);
    [[nodiscard]] RuntimeSlotUse acquireForSlot(const std::string& slot_id);

    [[nodiscard]] bool hasModel(const std::string& model_id) const;
    [[nodiscard]] bool ownsModel(const std::string& model_id) const;
    [[nodiscard]] bool hasSlot(const std::string& slot_id) const;
    [[nodiscard]] std::optional<RuntimeSlotStatus> getStatus(
        const std::string& runtime_slot_id) const;
    [[nodiscard]] std::optional<RuntimeSlotConfig> getConfig(
        const std::string& runtime_slot_id) const;
    [[nodiscard]] std::vector<RuntimeSlotStatus> listStatus() const;
    [[nodiscard]] ModelLeaseSnapshot leaseSnapshot() const;

    InferenceResponse generate(const std::string& model_id,
                               const InferenceRequest& request);
    InferenceResponse generateForSlot(const std::string& runtime_slot_id,
                                      const InferenceRequest& request);
    InferenceResponse generateRAG(const std::string& model_id,
                                  const RAGContext& context,
                                  const InferenceRequest& request);
    InferenceResponse generateRAGForSlot(const std::string& runtime_slot_id,
                                         const RAGContext& context,
                                         const InferenceRequest& request);
    std::vector<float> embedForSlot(const std::string& runtime_slot_id,
                                    const InferenceRequest& request);
    std::vector<float> embed(const std::string& model_id,
                             const InferenceRequest& request);
    IdentifiedEmbedding embedIdentifiedForSlot(
        const std::string& runtime_slot_id,
        const InferenceRequest& request);

private:
    struct Entry;

    RuntimeSlotOutcome<RuntimeSlotStatus> loadLocked(
        const RuntimeSlotConfig& config,
        const std::string& model_path,
        const json& plugin_config,
        bool is_restart);
    [[nodiscard]] RuntimeSlotUse acquireLocked(
        std::shared_ptr<Entry> entry);

    friend class RuntimeSlotUse;

    RuntimePluginProvider& provider_;
    ModelLeaseRegistry leases_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<Entry>> slots_;
    std::unordered_map<std::string, std::string> model_to_slot_;
    std::unordered_map<std::string, std::string> terminal_model_to_slot_;
    std::unordered_map<std::string, RuntimeSlotStatus> terminal_status_;
    std::unordered_map<std::string, RuntimeSlotConfig> terminal_configs_;
};

/**
 * Lifetime guard preventing unload while one manager-routed inference call is
 * in progress. It does not own or expose a permanent plugin alias.
 */
class RuntimeSlotUse {
public:
    RuntimeSlotUse() = default;
    RuntimeSlotUse(RuntimeSlotUse&& other) noexcept;
    RuntimeSlotUse& operator=(RuntimeSlotUse&& other) noexcept;
    RuntimeSlotUse(const RuntimeSlotUse&) = delete;
    RuntimeSlotUse& operator=(const RuntimeSlotUse&) = delete;
    ~RuntimeSlotUse() noexcept;

    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] ILLMPlugin* plugin() const noexcept;
    [[nodiscard]] const RuntimeSlotIdentity& identity() const;

private:
    friend class RuntimeSlotManager;
    RuntimeSlotUse(std::shared_ptr<RuntimeSlotManager::Entry> entry,
                   std::string runtime_slot_id);
    std::shared_ptr<RuntimeSlotManager::Entry> entry_;
    std::string runtime_slot_id_;
};

/**
 * Production provider that creates one independently owned LlamaWrapper for
 * each slot. Backend names other than the concrete llama.cpp set are rejected.
 */
class LlamaRuntimePluginProvider final : public RuntimePluginProvider {
public:
    explicit LlamaRuntimePluginProvider(json wrapper_config = json::object());
    ~LlamaRuntimePluginProvider() override;

    [[nodiscard]] RuntimeSlotOutcome<RuntimePluginFactory*>
    factoryFor(const std::string& runtime_backend) override;

private:
    class Factory;
    std::unique_ptr<Factory> factory_;
};

} // namespace themis::llm
