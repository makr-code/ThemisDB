#pragma once

#include "llm/ai_orchestrator.h"
#include "llm/runtime_slot_manager.h"

#include <memory>
#include <stdexcept>
#include <string>

namespace themis::llm::test {

class DelegatingRuntimePlugin final : public ILLMPlugin, public RuntimePlugin {
public:
    DelegatingRuntimePlugin(std::shared_ptr<ILLMPlugin> plugin,
                            RuntimeSlotIdentity identity)
        : plugin_(std::move(plugin)), identity_(std::move(identity)) {}

    const RuntimeSlotIdentity& identity() const noexcept override {
        return identity_;
    }
    RuntimeSlotStatus status() const override {
        return {RuntimeSlotStatus::kSchemaVersion, identity_.runtime_slot_id,
                plugin_->isModelLoaded()
                    ? RuntimeSlotLifecycle::Ready
                    : RuntimeSlotLifecycle::Loading,
                "runtime-slot:" + identity_.runtime_slot_id,
                identity_.placement_decision_digest,
                RuntimeSlotErrorCode::None, {}};
    }
    bool loadModel(const std::string& path, const json& config) override {
        return plugin_->loadModel(path, config);
    }
    void unloadModel() override { plugin_->unloadModel(); }
    std::optional<ModelInfo> getModelInfo() const override {
        return plugin_->getModelInfo();
    }
    bool isModelLoaded() const override { return plugin_->isModelLoaded(); }
    bool loadLoRA(const std::string& id, const std::string& path,
                  float scale) override {
        return plugin_->loadLoRA(id, path, scale);
    }
    bool unloadLoRA(const std::string& id) override {
        return plugin_->unloadLoRA(id);
    }
    std::vector<LoRAInfo> listLoRAs() const override {
        return plugin_->listLoRAs();
    }
    InferenceResponse generate(const InferenceRequest& request) override {
        return plugin_->generate(request);
    }
    InferenceResponse generateRAG(
        const RAGContext& context, const InferenceRequest& request) override {
        return plugin_->generateRAG(context, request);
    }
    std::vector<float> embed(const std::string& text) override {
        return plugin_->embed(text);
    }
    LLMCapabilities getCapabilities() const override {
        return plugin_->getCapabilities();
    }
    json getMemoryStats() const override { return plugin_->getMemoryStats(); }
    json getPerformanceStats() const override {
        return plugin_->getPerformanceStats();
    }
    std::vector<uint8_t> exportLoRA(const std::string& id) override {
        return plugin_->exportLoRA(id);
    }
    bool importLoRA(const std::string& id,
                    const std::vector<uint8_t>& data) override {
        return plugin_->importLoRA(id, data);
    }

private:
    std::shared_ptr<ILLMPlugin> plugin_;
    RuntimeSlotIdentity identity_;
};

class DelegatingRuntimeFactory final : public RuntimePluginFactory {
public:
    explicit DelegatingRuntimeFactory(std::shared_ptr<ILLMPlugin> plugin)
        : plugin_(std::move(plugin)) {}

    RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>> create(
        const RuntimeSlotConfig& config) override {
        return RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>::success(
            std::make_unique<DelegatingRuntimePlugin>(
                plugin_, config.identity));
    }

private:
    std::shared_ptr<ILLMPlugin> plugin_;
};

class DelegatingRuntimeProvider final : public RuntimePluginProvider {
public:
    explicit DelegatingRuntimeProvider(std::shared_ptr<ILLMPlugin> plugin)
        : factory_(std::move(plugin)) {}

    RuntimeSlotOutcome<RuntimePluginFactory*> factoryFor(
        const std::string& backend) override {
        if (backend != "cpu") {
            return RuntimeSlotOutcome<RuntimePluginFactory*>::failure(
                RuntimeSlotErrorCode::ProviderUnavailable,
                "test runtime requires cpu");
        }
        return RuntimeSlotOutcome<RuntimePluginFactory*>::success(&factory_);
    }

private:
    DelegatingRuntimeFactory factory_;
};

[[nodiscard]] inline std::shared_ptr<RuntimeSlotManager>
makeRuntimePlugin(std::shared_ptr<ILLMPlugin> plugin,
                  std::string model_id = "test-model",
                  std::string runtime_slot_id = "test-runtime-slot") {
    ModelHostInventory inventory{
        ModelHostInventory::kSchemaVersion, 1, 1024, 0, 0,
        {"cpu"}, {"cpu"}, {{"cpu", "cpu", 0}}};
    RuntimeSlotConfig config;
    config.runtime_backend = "cpu";
    config.identity.runtime_slot_id = runtime_slot_id;
    config.identity.model_id = model_id;
    config.identity.artifact_sha256 = std::string(64, '1');
    config.identity.quantization_digest = std::string(64, '2');
    config.identity.placement_decision_digest = std::string(64, '3');
    config.placement.schema_version = 4;
    config.placement.runtime_slot_id = runtime_slot_id;
    config.placement.model_id = model_id;
    config.placement.artifact_sha256 = config.identity.artifact_sha256;
    config.placement.quantization = "q4";
    config.placement.quantization_digest =
        config.identity.quantization_digest;
    config.placement.effective_backend = "cpu";
    config.placement.host_inventory_generation = inventory.generation;
    config.placement.reason_code = ModelSelectionReasonCode::Selected;
    config.placement.decision_digest =
        config.identity.placement_decision_digest;
    config.placement.device_reservations.push_back(
        {"cpu", "cpu", 0, 0, 0, 0, 0});
    config.runtime_slot_digest = runtimeSlotDigest(config);

    struct State {
        std::unique_ptr<RuntimePluginProvider> provider;
        std::unique_ptr<RuntimeSlotManager> manager;
    };
    auto state = std::make_shared<State>();
    state->provider =
        std::make_unique<DelegatingRuntimeProvider>(std::move(plugin));
    state->manager = std::make_unique<RuntimeSlotManager>(
        *state->provider, std::move(inventory));
    const auto loaded = state->manager->load(
        config, "test-model.gguf", json::object());
    if (!loaded.ok()) {
        throw std::runtime_error(
            "could not load test runtime slot: " + loaded.detail);
    }
    std::shared_ptr<RuntimeSlotManager> manager(
        state, state->manager.get());
    return manager;
}

[[nodiscard]] inline std::shared_ptr<RuntimeSlotManager>
attachRuntimePlugin(AIOrchestrator& orchestrator,
                    std::shared_ptr<ILLMPlugin> plugin,
                    std::string runtime_slot_id = "test-runtime-slot") {
    const ModeSpec* mode = orchestrator.defaultMode();
    if (!mode && !orchestrator.modePack().modes.empty()) {
        mode = &orchestrator.modePack().modes.front();
    }
    if (!mode) {
        throw std::invalid_argument("test orchestrator has no mode");
    }
    const auto model_id =
        mode->model_id.empty() ? std::string{"test-model"} : mode->model_id;
    auto manager = makeRuntimePlugin(
        std::move(plugin), model_id, runtime_slot_id);
    orchestrator.setRuntimeSlotManager(manager, runtime_slot_id);
    return manager;
}

} // namespace themis::llm::test
