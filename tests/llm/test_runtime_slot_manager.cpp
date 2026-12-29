#include "llm/runtime_slot_manager.h"
#include "llm/adapter_registry.h"
#include "training/adalora_training_pipeline.h"
#include "utils/checksum_utils.h"

#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using namespace themis::llm;

RuntimeSlotConfig exactConfig(std::string slot, std::string model) {
    RuntimeSlotConfig result;
    result.runtime_backend = "cpu";
    result.identity.runtime_slot_id = std::move(slot);
    result.identity.model_id = std::move(model);
    result.identity.artifact_sha256 = std::string(64, '1');
    result.identity.quantization_digest = std::string(64, '2');
    result.identity.placement_decision_digest = std::string(64, '3');
    result.placement.schema_version = 4;
    result.placement.runtime_slot_id = result.identity.runtime_slot_id;
    result.placement.model_id = result.identity.model_id;
    result.placement.artifact_sha256 = result.identity.artifact_sha256;
    result.placement.quantization = "q4";
    result.placement.quantization_digest =
        result.identity.quantization_digest;
    result.placement.effective_backend = "cpu";
    result.placement.host_inventory_generation = 11;
    result.placement.reason_code = ModelSelectionReasonCode::Selected;
    result.placement.decision_digest =
        result.identity.placement_decision_digest;
    result.placement.device_reservations.push_back(
        {"cpu", "cpu", 0, 0, 0, 0, 0});
    result.runtime_slot_digest = runtimeSlotDigest(result);
    return result;
}

ModelHostInventory inventory() {
    return {
        ModelHostInventory::kSchemaVersion,
        11,
        1024,
        1024,
        0,
        {"cpu"},
        {"cpu"},
        {{"cpu", "cpu", 1024}}
    };
}

class TestRuntimePlugin final : public ILLMPlugin, public RuntimePlugin {
public:
    explicit TestRuntimePlugin(RuntimeSlotIdentity identity)
        : identity_(std::move(identity)) {}

    const RuntimeSlotIdentity& identity() const noexcept override {
        return identity_;
    }
    RuntimeSlotStatus status() const override {
        return {RuntimeSlotStatus::kSchemaVersion, identity_.runtime_slot_id,
                loaded_ ? RuntimeSlotLifecycle::Ready
                        : RuntimeSlotLifecycle::Loading,
                "runtime-slot:" + identity_.runtime_slot_id,
                identity_.placement_decision_digest,
                RuntimeSlotErrorCode::None, {}};
    }
    bool loadModel(const std::string&, const json&) override {
        loaded_ = true;
        return true;
    }
    void unloadModel() override { loaded_ = false; }
    std::optional<ModelInfo> getModelInfo() const override {
        return loaded_ ? std::optional<ModelInfo>{} : std::nullopt;
    }
    bool isModelLoaded() const override { return loaded_; }
    bool loadLoRA(const std::string& id, const std::string&, float) override {
        loaded_adapters_.insert(id);
        return true;
    }
    bool unloadLoRA(const std::string& id) override {
        return loaded_adapters_.erase(id) == 1;
    }
    std::vector<LoRAInfo> listLoRAs() const override { return {}; }
    InferenceResponse generate(const InferenceRequest&) override {
        return {};
    }
    InferenceResponse generateRAG(const RAGContext&,
                                  const InferenceRequest&) override {
        return {};
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    LLMCapabilities getCapabilities() const override { return {}; }
    json getMemoryStats() const override { return json::object(); }
    json getPerformanceStats() const override { return json::object(); }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }

private:
    RuntimeSlotIdentity identity_;
    bool loaded_ = false;
    std::unordered_set<std::string> loaded_adapters_;
};

class TestRuntimeFactory final : public RuntimePluginFactory {
public:
    RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>> create(
        const RuntimeSlotConfig& config) override {
        return RuntimeSlotOutcome<std::unique_ptr<RuntimePlugin>>::success(
            std::make_unique<TestRuntimePlugin>(config.identity));
    }
};

class TestRuntimeProvider final : public RuntimePluginProvider {
public:
    RuntimeSlotOutcome<RuntimePluginFactory*> factoryFor(
        const std::string& runtime_backend) override {
        if (runtime_backend != "cpu") {
            return RuntimeSlotOutcome<RuntimePluginFactory*>::failure(
                RuntimeSlotErrorCode::ProviderUnavailable,
                "unexpected backend");
        }
        return RuntimeSlotOutcome<RuntimePluginFactory*>::success(&factory_);
    }

private:
    TestRuntimeFactory factory_;
};

std::string makeEd25519PrivateKeyPem() {
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(
        EVP_PKEY_CTX_new_from_name(nullptr, "ED25519", nullptr),
        &EVP_PKEY_CTX_free);
    if (!context || EVP_PKEY_keygen_init(context.get()) != 1) return {};
    EVP_PKEY* raw_key = nullptr;
    if (EVP_PKEY_generate(context.get(), &raw_key) != 1 || !raw_key) return {};
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(raw_key,
                                                             &EVP_PKEY_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> output(BIO_new(BIO_s_mem()),
                                                     &BIO_free);
    if (!output || PEM_write_bio_PrivateKey(
            output.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1) {
        return {};
    }
    const auto length = BIO_pending(output.get());
    std::string pem(static_cast<std::size_t>(length), '\0');
    if (BIO_read(output.get(), pem.data(),
                 static_cast<int>(pem.size())) != length) {
        return {};
    }
    return pem;
}

TEST(RuntimeSlotManagerFocused, RejectsInvalidIdentityBeforeProviderUse) {
    LlamaRuntimePluginProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    auto invalid = exactConfig("slot-a", "model-a");
    invalid.runtime_slot_digest = std::string(64, '0');

    const auto outcome = manager.load(invalid, "invalid.gguf", {});
    EXPECT_FALSE(outcome.ok());
    EXPECT_EQ(outcome.code, RuntimeSlotErrorCode::DigestMismatch);
    EXPECT_EQ(manager.leaseSnapshot().active_leases, 0U);
    EXPECT_TRUE(manager.listStatus().empty());
}

TEST(RuntimeSlotManagerFocused, FailureReleasesSharedReservationAndCanRestart) {
    LlamaRuntimePluginProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    const auto config = exactConfig("slot-a", "model-a");

    const auto first = manager.load(config, "missing-model.gguf", {});
    EXPECT_FALSE(first.ok());
    EXPECT_EQ(manager.leaseSnapshot().active_leases, 0U);
    ASSERT_TRUE(manager.getStatus("slot-a"));
    EXPECT_EQ(manager.getStatus("slot-a")->lifecycle,
              RuntimeSlotLifecycle::Failed);
    EXPECT_TRUE(manager.ownsModel("model-a"));

    const auto second = manager.restart(config, "missing-model.gguf", {});
    EXPECT_FALSE(second.ok());
    EXPECT_EQ(manager.leaseSnapshot().active_leases, 0U);
}

TEST(RuntimeSlotManagerFocused, RestartRequiresExactTerminalIdentity) {
    LlamaRuntimePluginProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    const auto config = exactConfig("slot-a", "model-a");
    EXPECT_FALSE(manager.load(config, "missing-model.gguf", {}).ok());

    auto changed = config;
    changed.identity.model_id = "model-b";
    changed.placement.model_id = "model-b";
    changed.runtime_slot_digest = runtimeSlotDigest(changed);

    const auto outcome =
        manager.restart(changed, "missing-model.gguf", {});
    EXPECT_FALSE(outcome.ok());
    EXPECT_EQ(outcome.code, RuntimeSlotErrorCode::DigestMismatch);
    EXPECT_TRUE(manager.ownsModel("model-a"));
    EXPECT_FALSE(manager.ownsModel("model-b"));
}

TEST(RuntimeSlotManagerFocused, ProductionProviderRejectsUnknownBackend) {
    LlamaRuntimePluginProvider provider;
    const auto outcome = provider.factoryFor("unregistered-runtime");
    EXPECT_FALSE(outcome.ok());
    EXPECT_EQ(outcome.code, RuntimeSlotErrorCode::ProviderUnavailable);
}

TEST(RuntimeSlotManagerFocused, ProductionProviderNormalizesBackendCase) {
    LlamaRuntimePluginProvider provider;
    EXPECT_TRUE(provider.factoryFor("Vulkan").ok());
    EXPECT_TRUE(provider.factoryFor("CUDA").ok());
    EXPECT_TRUE(provider.factoryFor("CPU").ok());
}

TEST(RuntimeSlotManagerFocused, MissingRuntimeIsNotAcquired) {
    LlamaRuntimePluginProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    EXPECT_FALSE(manager.hasModel("model-a"));
    EXPECT_FALSE(manager.hasSlot("slot-a"));
    EXPECT_FALSE(manager.acquireForModel("model-a").active());
    EXPECT_FALSE(manager.acquireForSlot("slot-a").active());
}



TEST(RuntimeSlotManagerFocused, AcquiredUseOutlivesManagerWithoutDanglingPlugin) {
    TestRuntimeProvider provider;
    RuntimeSlotUse use;
    {
        RuntimeSlotManager manager(provider, inventory());
        ASSERT_TRUE(manager.load(exactConfig("slot-a", "model-a"),
                                "model-a.gguf", json::object()).ok());
        use = manager.acquireForSlot("slot-a");
        ASSERT_TRUE(use.active());
    }
    ASSERT_TRUE(use.active());
    EXPECT_NE(use.plugin(), nullptr);
    EXPECT_EQ(use.identity().runtime_slot_id, "slot-a");
}

TEST(RuntimeSlotManagerFocused, GenerationRejectsMismatchedRequestModel) {
    TestRuntimeProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    const auto config = exactConfig("slot-a", "model-a");
    ASSERT_TRUE(manager.load(config, "model-a.gguf", json::object()).ok());

    InferenceRequest request;
    request.model_id = "model-b";
    EXPECT_THROW(manager.generate("model-a", request), std::runtime_error);
    EXPECT_THROW(manager.generateRAG("model-a", {}, request),
                 std::runtime_error);
}

TEST(RuntimeSlotManagerFocused, LoRARequiresAnExactReadySlot) {
    LlamaRuntimePluginProvider provider;
    RuntimeSlotManager manager(provider, inventory());
    RuntimeLoRABindingIdentity binding{
        "adapter-a", std::string(64, '4'), "slot-a", "model-a",
        std::string(64, '1'), 128
    };
    const auto outcome =
        manager.loadLoRAForSlot(binding, "missing-adapter.gguf", 1.0F);
    EXPECT_FALSE(outcome.ok());
    EXPECT_EQ(outcome.code, RuntimeSlotErrorCode::InvalidIdentity);
}

TEST(AdapterLifecycleFocused, PromotesAndRollsBackOnlyAfterExactAdmission) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("themis_adapter_lifecycle_" + std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto adapter_path = directory / "candidate.gguf";
    {
        std::ofstream output(adapter_path, std::ios::binary);
        ASSERT_TRUE(output.good());
        output << "exact-adapter-artifact";
    }

    const auto artifact_sha256 =
        themis::utils::calculateSHA256(adapter_path.string());
    const auto artifact_bytes = static_cast<std::uint64_t>(
        std::filesystem::file_size(adapter_path));
    themis::training::AdaLoRATrainingResult training_result;
    training_result.success = true;
    training_result.adapter_id = "adapter-a";
    training_result.adapter_path = adapter_path.string();
    training_result.artifact_sha256 = artifact_sha256;
    training_result.artifact_bytes = artifact_bytes;
    training_result.base_model_path = "model-a.gguf";
    training_result.base_model_id = "model-a";
    training_result.base_model_sha256 = std::string(64, '1');

    auto registry =
        std::make_shared<AdapterRegistry>(nullptr);
    TestRuntimeProvider provider;
    RuntimeSlotManager runtime(provider, inventory());
    AdapterLifecycleManager lifecycle(registry, runtime);
    ASSERT_TRUE(lifecycle.registerCandidate(training_result).success);

    const auto pem = makeEd25519PrivateKeyPem();
    ASSERT_FALSE(pem.empty());
    ASSERT_TRUE(registry->signAdapter("adapter-a", pem));
    ASSERT_TRUE(lifecycle.admit(
        "adapter-a", {true, "promotion-policy-v1", "test-admission", "verified"}).success);
    const auto signature = registry->getSignature("adapter-a");
    ASSERT_TRUE(signature);

    auto config = exactConfig("slot-a", "model-a");
    const auto binding_outcome =
        lifecycle.bindingForSlot("adapter-a", "slot-a");
    ASSERT_TRUE(binding_outcome.ok()) << binding_outcome.detail;
    const auto binding = *binding_outcome.value;
    config.lora_bindings.push_back(binding);
    config.placement.adapter_bytes = binding.adapter_bytes;
    ASSERT_FALSE(config.placement.device_reservations.empty());
    config.placement.device_reservations.front().adapter_bytes =
        binding.adapter_bytes;
    config.runtime_slot_digest = runtimeSlotDigest(config);
    const auto loaded =
        runtime.load(config, "model-a.gguf", json::object());
    ASSERT_TRUE(loaded.ok()) << loaded.detail;

    auto wrong_slot = binding;
    wrong_slot.runtime_slot_id = "slot-other";
    EXPECT_FALSE(runtime.loadLoRAForSlot(
        wrong_slot, adapter_path.string(), 1.0F).ok());
    auto wrong_base = binding;
    wrong_base.base_model_sha256 = std::string(64, '9');
    EXPECT_FALSE(runtime.loadLoRAForSlot(
        wrong_base, adapter_path.string(), 1.0F).ok());
    auto wrong_artifact = binding;
    wrong_artifact.artifact_sha256 = std::string(64, '8');
    EXPECT_FALSE(runtime.loadLoRAForSlot(
        wrong_artifact, adapter_path.string(), 1.0F).ok());

    const auto promotion = lifecycle.promote(
        "adapter-a", binding,
        {"promotion-policy-v1", signature->signer_identity,
         signature->public_key_pem, true},
        1.0F);
    ASSERT_TRUE(promotion.success) << promotion.error;
    ASSERT_TRUE(registry->getAdapter("adapter-a"));
    EXPECT_EQ(registry->getAdapter("adapter-a")->status,
              AdapterMetadata::Status::DEPLOYED);
    EXPECT_TRUE(lifecycle.snapshot("adapter-a"));
    EXPECT_EQ(lifecycle.snapshot("adapter-a")->state,
              AdapterLifecycleState::Active);

    AdapterRegistryCandidateProvider candidates(
        registry, "model-a", std::string(64, '1'));
    const auto selected = candidates.selectCandidates(
        {"session", "tenant", {}, 1, {}});
    ASSERT_EQ(selected.candidates.size(), 1U);
    EXPECT_EQ(selected.candidates.front().adapter_id, "adapter-a");

    const auto rollback = lifecycle.rollback("slot-a", "focused-test");
    ASSERT_TRUE(rollback.success) << rollback.error;
    EXPECT_EQ(lifecycle.snapshot("adapter-a")->state,
              AdapterLifecycleState::RolledBack);
    EXPECT_EQ(registry->getAdapter("adapter-a")->status,
              AdapterMetadata::Status::TRAINED);
    std::filesystem::remove_all(directory);
}

} // namespace
