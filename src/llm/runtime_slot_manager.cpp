#include "llm/runtime_slot_manager.h"

#include "llama_cpp/llama_cpp_plugin.h"
#include "llm/inference_admission.h"
#include "llm/llama_wrapper.h"
#include "llm/model_capability_manifest.h"
#include "utils/checksum_utils.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <utility>
#include <unordered_set>

namespace themis::llm {
namespace {

[[nodiscard]] RuntimeSlotErrorCode leaseErrorCode(
    const ModelLeaseError& error) {
    return error.code() == ModelLeaseErrorCode::ReservationOverflow
        ? RuntimeSlotErrorCode::ReservationOverflow
        : RuntimeSlotErrorCode::ProviderUnavailable;
}

[[nodiscard]] RuntimeSlotStatus makeStatus(
    const RuntimeSlotConfig& config,
    RuntimeSlotLifecycle lifecycle,
    RuntimeSlotErrorCode error = RuntimeSlotErrorCode::None,
    std::string detail = {}) {
    return {
        RuntimeSlotStatus::kSchemaVersion,
        config.identity.runtime_slot_id,
        lifecycle,
        "runtime-slot:" + config.identity.runtime_slot_id,
        config.identity.placement_decision_digest,
        error,
        std::move(detail)
    };
}

[[nodiscard]] bool samePlacement(const InferencePlacementPlan& left,
                                 const InferencePlacementPlan& right) {
    return left.runtime_slot_id == right.runtime_slot_id &&
           left.model_id == right.model_id &&
           left.artifact_sha256 == right.artifact_sha256 &&
           left.quantization_digest == right.quantization_digest &&
           left.decision_digest == right.decision_digest &&
           left.host_inventory_generation ==
               right.host_inventory_generation;
}

class LlamaRuntimePlugin final
    : public LlamaWrapper,
      public RuntimePlugin,
      public ILLMPluginCapabilityExtensionV1 {
public:
    LlamaRuntimePlugin(RuntimeSlotIdentity identity,
                       const LlamaWrapper::Config& wrapper_config)
        : LlamaWrapper(wrapper_config), identity_(std::move(identity)),
          status_(RuntimeSlotStatus{
              RuntimeSlotStatus::kSchemaVersion,
              identity_.runtime_slot_id,
              RuntimeSlotLifecycle::Loading,
              "runtime-slot:" + identity_.runtime_slot_id,
              identity_.placement_decision_digest,
              RuntimeSlotErrorCode::None,
              {}
          }) {}

    [[nodiscard]] const RuntimeSlotIdentity& identity() const noexcept override {
        return identity_;
    }

    [[nodiscard]] RuntimeSlotStatus status() const override {
        return status_;
    }

    bool loadModel(const std::string& path, const json& config) override {
        try {
            const auto manifest =
                ModelCapabilityManifest::fromJson(
                    config.at("capability_manifest"));
            if (manifest.model_id != identity_.model_id ||
                manifest.artifact_sha256 != identity_.artifact_sha256 ||
                std::find(manifest.supported_quantizations.begin(),
                          manifest.supported_quantizations.end(),
                          config.at("quantization").get<std::string>()) ==
                    manifest.supported_quantizations.end()) {
                status_.lifecycle = RuntimeSlotLifecycle::Failed;
                return false;
            }
            capability_manifest_ = manifest.toJson();
        } catch (const std::exception& error) {
            status_.lifecycle = RuntimeSlotLifecycle::Failed;
            status_.error_code = RuntimeSlotErrorCode::InvalidIdentity;
            status_.error_detail =
                "invalid runtime capability manifest: " +
                std::string(error.what());
            return false;
        }
        if (!LlamaWrapper::loadModel(path, config)) return false;
        status_.lifecycle = RuntimeSlotLifecycle::Ready;
        return true;
    }

    [[nodiscard]] json modelCapabilityManifestJsonV1() const override {
        return capability_manifest_;
    }

    void unloadModel() override {
        status_.lifecycle = RuntimeSlotLifecycle::Draining;
        LlamaWrapper::unloadModel();
        status_.lifecycle = RuntimeSlotLifecycle::Unloaded;
    }

private:
    RuntimeSlotIdentity identity_;
    RuntimeSlotStatus status_;
    json capability_manifest_ = json::object();
};

[[nodiscard]] LlamaWrapper::Config wrapperConfig(const json& raw) {
    LlamaWrapper::Config result;
    result.n_gpu_layers = raw.value("n_gpu_layers", result.n_gpu_layers);
    result.n_ctx = raw.value("n_ctx", result.n_ctx);
    result.n_batch = raw.value("n_batch", result.n_batch);
    result.n_threads = raw.value("n_threads", result.n_threads);
    result.max_vram_mb = raw.value("max_vram_mb", result.max_vram_mb);
    result.use_flash_attn = raw.value("use_flash_attn", result.use_flash_attn);
    result.enable_embeddings =
        raw.value("enable_embeddings", result.enable_embeddings);
    result.inference_vram_device_id =
        raw.value("inference_vram_device_id",
                  result.inference_vram_device_id);
    result.inference_vram_budget_mb =
        raw.value("inference_vram_budget_mb",
                  result.inference_vram_budget_mb);
    result.inference_vram_reservation_mb =
        raw.value("inference_vram_reservation_mb",
                  result.inference_vram_reservation_mb);
    result.expected_model_sha256 =
        raw.value("expected_model_sha256", std::string{});
    result.require_model_integrity =
        raw.value("require_model_integrity", true);
    return result;
}

} // namespace

struct RuntimeSlotManager::Entry {
    RuntimeSlotConfig config;
    std::unique_ptr<RuntimePlugin> runtime;
    ILLMPlugin* plugin = nullptr;
    ModelLease lease;
    std::atomic<std::size_t> in_flight{0};
    std::unordered_set<std::string> loaded_adapters;
};

RuntimeSlotManager::RuntimeSlotManager(RuntimePluginProvider& provider,
                                       ModelHostInventory inventory)
    : provider_(provider), leases_(std::move(inventory)) {}

RuntimeSlotManager::~RuntimeSlotManager() noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        slots_.clear();
        model_to_slot_.clear();
        terminal_model_to_slot_.clear();
        terminal_configs_.clear();
    } catch (...) {
    }
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::load(
    const RuntimeSlotConfig& config,
    const std::string& model_path,
    const json& plugin_config) {
    return loadLocked(config, model_path, plugin_config, false);
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::restart(
    const RuntimeSlotConfig& config,
    const std::string& model_path,
    const json& plugin_config) {
    return loadLocked(config, model_path, plugin_config, true);
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::loadLocked(
    const RuntimeSlotConfig& config,
    const std::string& model_path,
    const json& plugin_config,
    const bool is_restart) {
    const auto validation = validateRuntimeSlot(config);
    if (!validation.ok()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            validation.code, validation.detail);
    }
    if (model_path.empty()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidIdentity,
            "model_path must be non-empty");
    }
    const auto request = runtimeModelLeaseRequest(config);
    if (!request.ok()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            request.code, request.detail);
    }

    const std::string& slot_id = config.identity.runtime_slot_id;
    const std::string& model_id = config.identity.model_id;
    std::unique_lock<std::mutex> lifecycle_lock(mutex_);
    const bool occupied_slot = slots_.contains(slot_id);
    const bool occupied_model = model_to_slot_.contains(model_id);
    if (occupied_slot || occupied_model) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::DuplicateSlot,
            occupied_slot
                ? "runtime slot is already live: " + slot_id
                : "model is already owned by a live runtime slot: " +
                      model_id);
    }
    if (is_restart) {
        const auto old = terminal_status_.find(slot_id);
        if (old == terminal_status_.end() ||
            (old->second.lifecycle != RuntimeSlotLifecycle::Failed &&
             old->second.lifecycle != RuntimeSlotLifecycle::Unloaded)) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::InvalidIdentity,
                "restart requires a failed or unloaded slot");
        }
        const auto old_config = terminal_configs_.find(slot_id);
        if (old_config == terminal_configs_.end() ||
            old_config->second.runtime_slot_digest !=
                config.runtime_slot_digest) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::DigestMismatch,
                "restart config must exactly match the prior slot identity");
        }
    } else if (terminal_status_.contains(slot_id)) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::DuplicateSlot,
            "runtime slot terminal identity requires restart: " + slot_id);
    }

    auto loading = makeStatus(config, RuntimeSlotLifecycle::Loading);
    ModelLease lease;
    try {
        lease = leases_.acquire(*request.value);
    } catch (const ModelLeaseError& error) {
        terminal_status_[slot_id] = loading;
        terminal_configs_[slot_id] = config;
        terminal_model_to_slot_[model_id] = slot_id;
        terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
        terminal_status_[slot_id].error_code = leaseErrorCode(error);
        terminal_status_[slot_id].error_detail = error.what();
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            leaseErrorCode(error), error.what());
    }

    std::unique_ptr<RuntimePlugin> runtime;
    try {
        auto factory = provider_.factoryFor(config.runtime_backend);
        if (!factory.ok() || !factory.value || !*factory.value) {
            throw std::runtime_error(factory.detail);
        }
        auto created = (*factory.value)->create(config);
        if (!created.ok() || !created.value || !*created.value) {
            throw std::runtime_error(created.detail);
        }
        runtime = std::move(*created.value);
    } catch (const std::exception& error) {
        terminal_status_[slot_id] = loading;
        terminal_configs_[slot_id] = config;
        terminal_model_to_slot_[model_id] = slot_id;
        terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
        terminal_status_[slot_id].error_code =
            RuntimeSlotErrorCode::ProviderUnavailable;
        terminal_status_[slot_id].error_detail = error.what();
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable, error.what());
    }

    auto* plugin = dynamic_cast<ILLMPlugin*>(runtime.get());
    if (!plugin) {
        terminal_status_[slot_id] = loading;
        terminal_configs_[slot_id] = config;
        terminal_model_to_slot_[model_id] = slot_id;
        terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
        terminal_status_[slot_id].error_code =
            RuntimeSlotErrorCode::ProviderUnavailable;
        terminal_status_[slot_id].error_detail =
            "runtime provider returned an object that is not an ILLMPlugin";
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            terminal_status_[slot_id].error_detail);
    }

    bool loaded = false;
    try {
        loaded = plugin->loadModel(model_path, plugin_config);
    } catch (const std::exception& error) {
        plugin->unloadModel();
        terminal_status_[slot_id] = loading;
        terminal_configs_[slot_id] = config;
        terminal_model_to_slot_[model_id] = slot_id;
        terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
        terminal_status_[slot_id].error_code =
            RuntimeSlotErrorCode::ProviderUnavailable;
        terminal_status_[slot_id].error_detail = error.what();
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable, error.what());
    }
    if (!loaded) {
        std::string load_error_detail =
            "runtime plugin rejected the model load";
        const auto runtime_status = runtime->status();
        if (!runtime_status.error_detail.empty()) {
            load_error_detail += ": " + runtime_status.error_detail;
        }
        if (auto* wrapper = dynamic_cast<LlamaWrapper*>(runtime.get())) {
            const auto history = wrapper->stateHistory();
            if (!history.empty() && !history.back().reason.empty()) {
                load_error_detail += ": " + history.back().reason;
            } else {
                load_error_detail +=
                    ": state=" + wrapper->stateString() +
                    ", transitions=" + std::to_string(history.size());
            }
        }
        plugin->unloadModel();
        terminal_status_[slot_id] = loading;
        terminal_configs_[slot_id] = config;
        terminal_model_to_slot_[model_id] = slot_id;
        terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
        terminal_status_[slot_id].error_code =
            RuntimeSlotErrorCode::ProviderUnavailable;
        terminal_status_[slot_id].error_detail = std::move(load_error_detail);
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            terminal_status_[slot_id].error_detail);
    }

    if (auto* wrapper = dynamic_cast<LlamaWrapper*>(runtime.get())) {
        const auto active_plan = wrapper->getActivePlacementPlan();
        if (!active_plan || !samePlacement(*active_plan, config.placement)) {
            plugin->unloadModel();
            terminal_status_[slot_id] = loading;
            terminal_configs_[slot_id] = config;
            terminal_model_to_slot_[model_id] = slot_id;
            terminal_status_[slot_id].lifecycle = RuntimeSlotLifecycle::Failed;
            terminal_status_[slot_id].error_code =
                RuntimeSlotErrorCode::DigestMismatch;
            if (active_plan) {
                terminal_status_[slot_id].error_detail =
                    "runtime placement mismatch: expected slot=" +
                    config.placement.runtime_slot_id + " decision=" +
                    config.placement.decision_digest + " quantization=" +
                    config.placement.quantization_digest +
                    " generation=" +
                    std::to_string(config.placement.host_inventory_generation) +
                    "; actual slot=" + active_plan->runtime_slot_id +
                    " decision=" + active_plan->decision_digest +
                    " quantization=" + active_plan->quantization_digest +
                    " generation=" +
                    std::to_string(active_plan->host_inventory_generation);
            } else {
                terminal_status_[slot_id].error_detail =
                    "runtime did not publish the exact placement decision";
            }
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::DigestMismatch,
                terminal_status_[slot_id].error_detail);
        }
    }

    auto entry = std::make_shared<Entry>();
    entry->config = config;
    entry->runtime = std::move(runtime);
    entry->plugin = plugin;
    entry->lease = std::move(lease);

    slots_.emplace(slot_id, std::move(entry));
    model_to_slot_.emplace(model_id, slot_id);
    terminal_status_.erase(slot_id);
    terminal_configs_.erase(slot_id);
    terminal_model_to_slot_.erase(model_id);
    const auto ready = makeStatus(config, RuntimeSlotLifecycle::Ready);
    return RuntimeSlotOutcome<RuntimeSlotStatus>::success(ready);
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::unload(
    const std::string& model_or_slot_id) {
    std::shared_ptr<Entry> entry;
    std::string slot_id;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto slot = slots_.find(model_or_slot_id);
        if (slot == slots_.end()) {
            const auto by_model = model_to_slot_.find(model_or_slot_id);
            if (by_model == model_to_slot_.end()) {
                return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                    RuntimeSlotErrorCode::InvalidIdentity,
                    "model or runtime slot is not registered");
            }

            slot = slots_.find(by_model->second);
        }
        if (slot->second->in_flight.load(std::memory_order_acquire) != 0) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::ProviderUnavailable,
                "runtime slot has in-flight generation and cannot unload");
        }
        entry = std::move(slot->second);
        slot_id = slot->first;
        slots_.erase(slot);
        model_to_slot_.erase(entry->config.identity.model_id);
    }
    entry->plugin->unloadModel();
    (void)entry->lease.release();
    auto unloaded = makeStatus(entry->config, RuntimeSlotLifecycle::Unloaded);
    std::lock_guard<std::mutex> lock(mutex_);
    terminal_status_[slot_id] = unloaded;
    terminal_configs_[slot_id] = entry->config;
    terminal_model_to_slot_[entry->config.identity.model_id] = slot_id;
    return RuntimeSlotOutcome<RuntimeSlotStatus>::success(unloaded);
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::loadLoRAForSlot(
    const RuntimeLoRABindingIdentity& binding,
    const std::string& adapter_path,
    const float scale) {
    if (binding.runtime_slot_id.empty() || binding.adapter_id.empty() ||
        binding.base_model_id.empty() || adapter_path.empty() ||
        !std::isfinite(scale) || scale <= 0.0F) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidLoraBinding,
            "LoRA slot, adapter, base model, path and scale must be complete");
    }

    auto use = acquireForSlot(binding.runtime_slot_id);
    if (!use.active()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidIdentity,
            "LoRA target runtime slot is not ready");
    }
    const auto& config = use.entry_->config;
    if (binding.base_model_id != config.identity.model_id ||
        binding.base_model_sha256 != config.identity.artifact_sha256) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::IncompatibleModelIdentity,
            "LoRA binding targets a different base model identity");
    }
    const auto configured = std::find_if(
        config.lora_bindings.begin(), config.lora_bindings.end(),
        [&](const RuntimeLoRABindingIdentity& item) {
            return item.adapter_id == binding.adapter_id;
        });
    if (configured == config.lora_bindings.end() ||
        configured->artifact_sha256 != binding.artifact_sha256 ||
        configured->runtime_slot_id != binding.runtime_slot_id ||
        configured->base_model_id != binding.base_model_id ||
        configured->base_model_sha256 != binding.base_model_sha256 ||
        configured->adapter_bytes != binding.adapter_bytes) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidLoraBinding,
            "LoRA identity is not the exact adapter binding of the slot");
    }
    const auto artifact_digest = utils::calculateSHA256(adapter_path);
    if (artifact_digest.empty() ||
        artifact_digest != binding.artifact_sha256) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::DigestMismatch,
            "LoRA artifact SHA-256 does not match the pinned binding");
    }
    std::error_code size_error;
    const auto artifact_bytes =
        std::filesystem::file_size(adapter_path, size_error);
    std::error_code status_error;
    const bool is_regular =
        std::filesystem::is_regular_file(adapter_path, status_error);
    if (size_error || status_error || !is_regular ||
        artifact_bytes != binding.adapter_bytes) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidLoraBinding,
            "LoRA artifact byte size does not match the pinned binding");
    }

    bool loaded = false;
    try {
        loaded = use.plugin()->loadLoRA(
            binding.adapter_id, adapter_path, scale);
    } catch (const std::exception& error) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable, error.what());
    }
    if (!loaded) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            "runtime plugin rejected the LoRA load");
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        use.entry_->loaded_adapters.insert(binding.adapter_id);
    }
    return RuntimeSlotOutcome<RuntimeSlotStatus>::success(
        makeStatus(config, RuntimeSlotLifecycle::Ready));
}

RuntimeSlotOutcome<RuntimeSlotStatus> RuntimeSlotManager::unloadLoRAForSlot(
    const std::string& runtime_slot_id,
    const std::string& adapter_id) {
    if (runtime_slot_id.empty() || adapter_id.empty()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidLoraBinding,
            "LoRA runtime slot and adapter must be non-empty");
    }
    auto use = acquireForSlot(runtime_slot_id);
    if (!use.active()) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::InvalidIdentity,
            "LoRA target runtime slot is not ready");
    }
    const auto& config = use.entry_->config;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!use.entry_->loaded_adapters.contains(adapter_id)) {
            return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
                RuntimeSlotErrorCode::InvalidLoraBinding,
                "LoRA adapter is not loaded into the target runtime slot");
        }
    }
    bool unloaded = false;
    try {
        unloaded = use.plugin()->unloadLoRA(adapter_id);
    } catch (const std::exception& error) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable, error.what());
    }
    if (!unloaded) {
        return RuntimeSlotOutcome<RuntimeSlotStatus>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            "runtime plugin rejected the LoRA unload");
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        use.entry_->loaded_adapters.erase(adapter_id);
    }
    return RuntimeSlotOutcome<RuntimeSlotStatus>::success(
        makeStatus(config, RuntimeSlotLifecycle::Ready));
}

RuntimeSlotUse RuntimeSlotManager::acquireForModel(
    const std::string& model_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto mapping = model_to_slot_.find(model_id);
    if (mapping == model_to_slot_.end()) return {};
    const auto slot = slots_.find(mapping->second);
    return slot == slots_.end() ? RuntimeSlotUse{}
                                : acquireLocked(slot->second);
}

RuntimeSlotUse RuntimeSlotManager::acquireForSlot(
    const std::string& slot_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto slot = slots_.find(slot_id);
    return slot == slots_.end() ? RuntimeSlotUse{}
                                : acquireLocked(slot->second);
}

RuntimeSlotUse RuntimeSlotManager::acquireLocked(
    std::shared_ptr<Entry> entry) {
    entry->in_flight.fetch_add(1, std::memory_order_relaxed);
    const auto identity = entry->config.identity.runtime_slot_id;
    return RuntimeSlotUse(std::move(entry), identity);
}

bool RuntimeSlotManager::hasModel(const std::string& model_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return model_to_slot_.contains(model_id);
}

bool RuntimeSlotManager::ownsModel(const std::string& model_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return model_to_slot_.contains(model_id) ||
           terminal_model_to_slot_.contains(model_id);
}

bool RuntimeSlotManager::hasSlot(const std::string& slot_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return slots_.contains(slot_id);
}

std::optional<RuntimeSlotStatus> RuntimeSlotManager::getStatus(
    const std::string& runtime_slot_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto slot = slots_.find(runtime_slot_id); slot != slots_.end()) {
        return makeStatus(slot->second->config, RuntimeSlotLifecycle::Ready);
    }
    const auto terminal = terminal_status_.find(runtime_slot_id);
    return terminal == terminal_status_.end()
        ? std::optional<RuntimeSlotStatus>{}
        : std::optional<RuntimeSlotStatus>{terminal->second};
}

std::optional<RuntimeSlotConfig> RuntimeSlotManager::getConfig(
    const std::string& runtime_slot_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto slot = slots_.find(runtime_slot_id); slot != slots_.end()) {
        return slot->second->config;
    }
    return std::nullopt;
}

std::vector<RuntimeSlotStatus> RuntimeSlotManager::listStatus() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RuntimeSlotStatus> result;
    result.reserve(slots_.size() + terminal_status_.size());
    for (const auto& [id, entry] : slots_) {
        (void)id;
        result.push_back(
            makeStatus(entry->config, RuntimeSlotLifecycle::Ready));
    }
    for (const auto& [id, status] : terminal_status_) {
        (void)id;
        result.push_back(status);
    }
    return result;
}

ModelLeaseSnapshot RuntimeSlotManager::leaseSnapshot() const {
    return leases_.snapshot();
}

InferenceResponse RuntimeSlotManager::generate(
    const std::string& model_id,
    const InferenceRequest& request) {
    auto use = acquireForModel(model_id);
    if (!use.active() || use.identity().model_id != model_id ||
        request.model_id != model_id) {
        throw std::runtime_error(
            "Runtime model identity does not match the requested model: " +
            model_id);
    }
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!use.entry_->loaded_adapters.contains(*request.lora_adapter_id)) {
            throw std::runtime_error(
                "Requested LoRA is not exactly bound and loaded for runtime slot " +
                use.entry_->config.identity.runtime_slot_id);
        }
    }
    return use.plugin()->managedGenerate(request);
}

InferenceResponse RuntimeSlotManager::generateForSlot(
    const std::string& runtime_slot_id,
    const InferenceRequest& request) {
    auto use = acquireForSlot(runtime_slot_id);
    if (!use.active()) {
        throw std::runtime_error(
            "Runtime slot is not registered or ready: " + runtime_slot_id);
    }
    if (use.identity().runtime_slot_id != runtime_slot_id ||
        use.identity().model_id != request.model_id) {
        throw std::runtime_error(
            "Runtime slot identity does not match the requested model");
    }
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!use.entry_->loaded_adapters.contains(*request.lora_adapter_id)) {
            throw std::runtime_error(
                "Requested LoRA is not exactly bound and loaded for runtime slot " +
                runtime_slot_id);
        }
    }
    return use.plugin()->managedGenerate(request);
}

InferenceResponse RuntimeSlotManager::generateRAG(
    const std::string& model_id,
    const RAGContext& context,
    const InferenceRequest& request) {
    auto use = acquireForModel(model_id);
    if (!use.active() || use.identity().model_id != model_id ||
        request.model_id != model_id) {
        throw std::runtime_error(
            "Runtime model identity does not match the requested model: " +
            model_id);
    }
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!use.entry_->loaded_adapters.contains(*request.lora_adapter_id)) {
            throw std::runtime_error(
                "Requested LoRA is not exactly bound and loaded for runtime slot " +
                use.entry_->config.identity.runtime_slot_id);
        }
    }
    return use.plugin()->managedGenerateRAG(context, request);
}

InferenceResponse RuntimeSlotManager::generateRAGForSlot(
    const std::string& runtime_slot_id,
    const RAGContext& context,
    const InferenceRequest& request) {
    auto use = acquireForSlot(runtime_slot_id);
    if (!use.active()) {
        throw std::runtime_error(
            "Runtime slot is not registered or ready: " + runtime_slot_id);
    }
    if (use.identity().runtime_slot_id != runtime_slot_id ||
        use.identity().model_id != request.model_id) {
        throw std::runtime_error(
            "Runtime slot identity does not match the requested model");
    }
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!use.entry_->loaded_adapters.contains(*request.lora_adapter_id)) {
            throw std::runtime_error(
                "Requested LoRA is not exactly bound and loaded for runtime slot " +
                runtime_slot_id);
        }
    }
    return use.plugin()->managedGenerateRAG(context, request);
}

std::vector<float> RuntimeSlotManager::embedForSlot(
    const std::string& runtime_slot_id,
    const InferenceRequest& request) {
    auto use = acquireForSlot(runtime_slot_id);
    if (!use.active() ||
        use.identity().runtime_slot_id != runtime_slot_id ||
        use.identity().model_id != request.model_id) {
        throw std::runtime_error(
            "Runtime slot identity does not match the embedding request");
    }
    return use.plugin()->managedEmbed(request.prompt);
}

std::vector<float> RuntimeSlotManager::embed(
    const std::string& model_id,
    const InferenceRequest& request) {
    auto use = acquireForModel(model_id);
    if (!use.active() || use.identity().model_id != model_id) {
        throw std::runtime_error(
            "Runtime model is not registered or ready: " + model_id);
    }
    return use.plugin()->managedEmbed(request.prompt);
}

IdentifiedEmbedding RuntimeSlotManager::embedIdentifiedForSlot(
    const std::string& runtime_slot_id,
    const InferenceRequest& request) {
    auto use = acquireForSlot(runtime_slot_id);
    if (!use.active() ||
        use.identity().runtime_slot_id != runtime_slot_id ||
        use.identity().model_id != request.model_id) {
        throw std::runtime_error(
            "Runtime slot identity does not match the embedding request");
    }
    InferenceAdmissionLease lease(
        *use.plugin(), request, InferenceWorkload::Embedding);
    if (auto* wrapper = dynamic_cast<LlamaWrapper*>(use.plugin())) {
        return wrapper->embedIdentified(request.prompt);
    }
    if (auto* llama =
            dynamic_cast<themis::llamacpp::LlamaCppPlugin*>(use.plugin())) {
        return llama->embedIdentified(request.prompt);
    }
    throw std::runtime_error(
        "Runtime slot does not support identifiable embeddings");
}

RuntimeSlotUse::RuntimeSlotUse(
    std::shared_ptr<RuntimeSlotManager::Entry> entry,
    std::string runtime_slot_id)
    : entry_(std::move(entry)),
      runtime_slot_id_(std::move(runtime_slot_id)) {}

RuntimeSlotUse::RuntimeSlotUse(RuntimeSlotUse&& other) noexcept {
    *this = std::move(other);
}

RuntimeSlotUse& RuntimeSlotUse::operator=(RuntimeSlotUse&& other) noexcept {
    if (this != &other) {
        if (entry_) entry_->in_flight.fetch_sub(1, std::memory_order_acq_rel);
        entry_ = std::move(other.entry_);
        runtime_slot_id_ = std::move(other.runtime_slot_id_);
        other.runtime_slot_id_.clear();
    }
    return *this;
}

RuntimeSlotUse::~RuntimeSlotUse() noexcept {
    if (entry_) entry_->in_flight.fetch_sub(1, std::memory_order_acq_rel);
}

bool RuntimeSlotUse::active() const noexcept {
    return entry_ && entry_->plugin;
}

ILLMPlugin* RuntimeSlotUse::plugin() const noexcept {
    return active() ? entry_->plugin : nullptr;
}

const RuntimeSlotIdentity& RuntimeSlotUse::identity() const {
    if (!active()) {
        throw std::runtime_error("runtime slot use is inactive");
    }
    return entry_->runtime->identity();
}

class LlamaRuntimePluginProvider::Factory final
    : public RuntimePluginFactory {
public:
    explicit Factory(json wrapper_config)
        : wrapper_config_(std::move(wrapper_config)) {}

    [[nodiscard]] RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>
    create(const RuntimeSlotConfig& config) override {
        const auto validation = validateRuntimeSlot(config);
        if (!validation.ok()) {
            return RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>::failure(
                validation.code, validation.detail);
        }
        try {
            auto concrete = wrapper_config_;
            concrete["expected_model_sha256"] =
                config.identity.artifact_sha256;
            concrete["require_model_integrity"] = true;
            return RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>::success(
                std::make_unique<LlamaRuntimePlugin>(
                    config.identity, wrapperConfig(concrete)));
        } catch (const std::exception& error) {
            return RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>::failure(
                RuntimeSlotErrorCode::ProviderUnavailable, error.what());
        }
    }

private:
    json wrapper_config_;
};

LlamaRuntimePluginProvider::LlamaRuntimePluginProvider(
    json wrapper_config)
    : factory_(std::make_unique<Factory>(std::move(wrapper_config))) {}

LlamaRuntimePluginProvider::~LlamaRuntimePluginProvider() = default;

RuntimeSlotOutcome<RuntimePluginFactory*>
LlamaRuntimePluginProvider::factoryFor(
    const std::string& runtime_backend) {
    auto canonical_backend = runtime_backend;
    std::transform(
        canonical_backend.begin(), canonical_backend.end(),
        canonical_backend.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
    if (canonical_backend != "cpu" &&
        canonical_backend != "cuda" &&
        canonical_backend != "metal" &&
        canonical_backend != "vulkan") {
        return RuntimeSlotOutcome<RuntimePluginFactory*>::failure(
            RuntimeSlotErrorCode::ProviderUnavailable,
            "llama.cpp provider does not support runtime backend '" +
                runtime_backend + "'");
    }
    return RuntimeSlotOutcome<RuntimePluginFactory*>::success(
        factory_.get());
}

} // namespace themis::llm
