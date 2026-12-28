#include "llm/model_router.h"
#include "llm/final_layer_orchestrator.h"
#include "llm/inference_engine_enhanced.h"
#include "llm/llm_plugin_manager.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>
#include <vector>

namespace themis::llm {
namespace {

nlohmann::json manifestJson(const std::string& model_id,
                            const std::string& artifact_suffix = "1") {
    std::string artifact_sha(64, '0');
    artifact_sha.back() = artifact_suffix.front();
    std::string tokenizer_sha(64, 'a');
    return {
        {"schema_version", 1},
        {"model_id", model_id},
        {"artifact_sha256", artifact_sha},
        {"model_family", "llama"},
        {"tokenizer_family", "llama3"},
        {"tokenizer_sha256", tokenizer_sha},
        {"architecture", "dense"},
        {"total_parameter_count", 32000000000ULL},
        {"active_parameter_count", 32000000000ULL},
        {"expert_count", 0},
        {"experts_active_per_token", 0},
        {"gguf", {{"format", "gguf"},
                  {"supported_quantizations", {"Q4_K_M", "Q8_0"}}}},
        {"supported_backends", {"cpu", "cuda"}},
        {"context_limits", {{"minimum_tokens", 1024},
                            {"maximum_tokens", 131072}}},
        {"supported_attention", {"full", "flash"}},
        {"draft_strategies", {"none", "prompt-lookup"}},
        {"layer_looping", {{"declared", false}, {"maximum_loop_count", 0}}},
        {"capabilities", {{"lora", true}, {"multimodal", false},
                          {"embedding", false}, {"structured_output", true},
                          {"grammar", true}}},
        {"locality", {{"policy", "local"}, {"egress", false}}},
        {"license", {{"id", "approved-open"}, {"approved", true},
                     {"allowed_editions", {"community", "enterprise"}}}},
        {"memory", {{"minimum_ram_bytes", 24ULL * 1024 * 1024 * 1024},
                    {"minimum_vram_bytes", 8ULL * 1024 * 1024 * 1024},
                    {"measured_ram_bytes", 26ULL * 1024 * 1024 * 1024},
                    {"measured_vram_bytes", 10ULL * 1024 * 1024 * 1024},
                    {"model_file_bytes", 19ULL * 1024 * 1024 * 1024},
                    {"page_io_bytes", 128ULL * 1024 * 1024}}},
        {"quality", {{"tier", "high"},
                     {"measured", {{"general", 0.91}, {"document-rag", 0.93},
                                   {"code", 0.88}, {"reasoning", 0.87},
                                   {"multilingual", 0.86}}}}},
        {"performance", {{"ttft_ms", 150}, {"tpot_us", 12000},
                         {"end_to_end_ms", 2000}}},
        {"catalog_provenance", {{"source", "pinned-catalog"}}},
        {"leaderboard_provenance", {{"source", "discovery-only"}}}
    };
}

nlohmann::json profileJson() {
    return {
        {"schema_version", 1},
        {"profile_id", "local-general-v1"},
        {"task", "general"},
        {"required_quality_tier", "standard"},
        {"quality_thresholds", {{"general", 0.80}}},
        {"locality", "local-only"},
        {"allow_egress", false},
        {"edition", "community"},
        {"maximum_ttft_ms", 500},
        {"maximum_tpot_us", 30000},
        {"maximum_end_to_end_ms", 10000},
        {"maximum_ram_bytes", 48ULL * 1024 * 1024 * 1024},
        {"maximum_vram_bytes", 24ULL * 1024 * 1024 * 1024},
        {"maximum_disk_io_bytes", 1024ULL * 1024 * 1024},
        {"context_tokens", 32768},
        {"output_tokens", 1024},
        {"candidate_model_ids", {"model-a", "model-b"}},
        {"required_quantizations", {"Q4_K_M"}},
        {"required_tokenizer_family", "llama3"},
        {"required_tokenizer_sha256", std::string(64, 'a')},
        {"required_attention", {"flash"}},
        {"required_draft_strategy", "prompt-lookup"},
        {"required_capabilities", {{"structured_output", true},
                                   {"grammar", true},
                                   {"lora", false},
                                   {"multimodal", false},
                                   {"embedding", false}}},
        {"fallback_profile_id", "must-not-be-activated"}
    };
}

ModelHostInventory inventory() {
    return {
        1,
        42,
        64ULL * 1024 * 1024 * 1024,
        24ULL * 1024 * 1024 * 1024,
        2ULL * 1024 * 1024 * 1024,
        {"cuda", "cpu"},
        {"gpu0"}
    };
}

std::vector<ModelCapabilityManifest> manifests() {
    auto first = manifestJson("model-a", "1");
    auto second = manifestJson("model-b", "2");
    second["quality"] = first["quality"];
    return {
        ModelCapabilityManifest::fromJson(second),
        ModelCapabilityManifest::fromJson(first)
    };
}

class CapabilityPlugin final : public ILLMPlugin,
                               public ILLMPluginCapabilityExtensionV1 {
public:
    explicit CapabilityPlugin(nlohmann::json manifest)
        : manifest_(std::move(manifest)) {}

    bool loadModel(const std::string&, const json&) override { return true; }
    void unloadModel() override {}
    std::optional<ModelInfo> getModelInfo() const override { return std::nullopt; }
    bool isModelLoaded() const override { return true; }
    bool loadLoRA(const std::string&, const std::string&, float) override { return false; }
    bool unloadLoRA(const std::string&) override { return false; }
    std::vector<LoRAInfo> listLoRAs() const override { return {}; }
    InferenceResponse generate(const InferenceRequest&) override { return {}; }
    InferenceResponse generateRAG(const RAGContext&, const InferenceRequest&) override {
        return {};
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    LLMCapabilities getCapabilities() const override { return {}; }
    json getMemoryStats() const override { return json::object(); }
    json getPerformanceStats() const override { return json::object(); }
    std::vector<std::uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<std::uint8_t>&) override {
        return false;
    }
    nlohmann::json modelCapabilityManifestJsonV1() const override {
        return manifest_;
    }

private:
    nlohmann::json manifest_;
};

TEST(ModelSelectionPolicyTest, RejectsMalformedSchemaAndUnknownFields) {
    auto malformed = manifestJson("model-a");
    malformed["architecture"] = "unknown";
    EXPECT_THROW((void)ModelCapabilityManifest::fromJson(malformed), ModelContractError);

    malformed = manifestJson("model-a");
    malformed["surprise"] = true;
    EXPECT_THROW((void)ModelCapabilityManifest::fromJson(malformed), ModelContractError);
}

TEST(ModelSelectionPolicyTest, RejectsObservedArtifactDigestMismatch) {
    ModelRouter router;
    auto manifest = manifestJson("model-a");
    EXPECT_THROW(router.registerCapabilityManifest(
        manifest, std::string(64, 'f')), ModelContractError);
}

TEST(ModelSelectionPolicyTest, RejectsDuplicateAndConflictingModelIds) {
    ModelRouter router;
    auto first = manifestJson("model-a");
    router.registerCapabilityManifest(first);
    EXPECT_THROW(router.registerCapabilityManifest(first), ModelContractError);

    auto conflict = first;
    conflict["tokenizer_family"] = "other";
    EXPECT_THROW(router.registerCapabilityManifest(conflict), ModelContractError);
}

TEST(ModelSelectionPolicyTest, RegistersVersionedPluginCapabilityExtension) {
    CapabilityPlugin plugin(manifestJson("model-a"));
    ModelRouter router;
    EXPECT_NO_THROW(router.registerPluginCapabilityManifest(plugin));
    EXPECT_EQ(router.ruleCount(), 0);
}

TEST(ModelSelectionPolicyTest, SelectsDeterministicallyByModelIdForExactTies) {
    const auto profile = ModelSelectionProfile::fromJson(profileJson());
    const auto candidates = manifests();
    const auto first = ModelSelectionPolicy::select(profile, inventory(), candidates);
    const auto second = ModelSelectionPolicy::select(profile, inventory(), candidates);
    ASSERT_TRUE(first.selected);
    ASSERT_TRUE(second.selected);
    ASSERT_TRUE(first.plan);
    ASSERT_TRUE(second.plan);
    EXPECT_EQ(first.plan->model_id, "model-a");
    EXPECT_EQ(first.plan->decision_digest, second.plan->decision_digest);
}

TEST(ModelSelectionPolicyTest, RejectsIncompatiblePinnedTokenizer) {
    auto profile = profileJson();
    profile["required_tokenizer_sha256"] = std::string(64, 'b');
    auto decision = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profile), inventory(), manifests());
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::Unsupported);
}

TEST(ModelSelectionPolicyTest, UsesOnlyRegisteredExplicitNamedFallback) {
    auto primary_json = profileJson();
    primary_json["candidate_model_ids"] = {"model-primary"};
    primary_json["fallback_profile_id"] = "reduced-v1";
    const auto primary = ModelSelectionProfile::fromJson(primary_json);

    auto fallback_json = profileJson();
    fallback_json["profile_id"] = "reduced-v1";
    fallback_json["candidate_model_ids"] = {"model-fallback"};
    fallback_json["fallback_profile_id"] = "";
    const auto fallback = ModelSelectionProfile::fromJson(fallback_json);

    ModelRouter router;
    router.registerCapabilityManifest(manifestJson("model-fallback", "2"));

    auto rejected = router.select(
        primary, inventory(), "ordinary", nlohmann::json::object());
    EXPECT_FALSE(rejected.selected);
    EXPECT_EQ(rejected.attempted_fallback_profile_id, "reduced-v1");
    EXPECT_FALSE(rejected.fallback_reason.empty());

    router.registerSelectionProfile(fallback);
    const auto selected = router.select(
        primary, inventory(), "ordinary", nlohmann::json::object());
    ASSERT_TRUE(selected.selected);
    ASSERT_TRUE(selected.plan);
    EXPECT_EQ(selected.plan->model_id, "model-fallback");
    EXPECT_EQ(selected.plan->profile_id, "reduced-v1");
    EXPECT_EQ(selected.plan->fallback_from_profile_id, "local-general-v1");
    EXPECT_FALSE(selected.plan->fallback_reason.empty());
}

TEST(ModelSelectionPolicyTest, NamedFallbackDoesNotInheritPrimaryRuleTarget) {
    auto primary_json = profileJson();
    primary_json["candidate_model_ids"] = {"model-primary"};
    primary_json["fallback_profile_id"] = "reduced-v1";
    const auto primary = ModelSelectionProfile::fromJson(primary_json);

    auto fallback_json = profileJson();
    fallback_json["profile_id"] = "reduced-v1";
    fallback_json["candidate_model_ids"] = {"model-fallback"};
    fallback_json["fallback_profile_id"] = "";
    const auto fallback = ModelSelectionProfile::fromJson(fallback_json);

    ModelRouter router;
    router.registerCapabilityManifest(manifestJson("model-fallback", "2"));
    router.registerSelectionProfile(fallback);
    RoutingRule rule;
    rule.id = "primary-only";
    rule.target_model_id = "model-primary";
    rule.prompt_patterns = {"primary request"};
    router.addRule(rule);

    const auto selected = router.select(
        primary, inventory(), "primary request", nlohmann::json::object());
    ASSERT_TRUE(selected.selected);
    ASSERT_TRUE(selected.plan);
    EXPECT_EQ(selected.plan->model_id, "model-fallback");
    EXPECT_EQ(selected.plan->fallback_from_profile_id, primary.profile_id);
}

TEST(ModelSelectionPolicyTest, RejectsMissingTaskEvidence) {
    auto candidate = manifestJson("model-a");
    candidate["quality"]["measured"].erase("general");
    auto decision = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        {ModelCapabilityManifest::fromJson(candidate)});
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::MissingTaskProfile);
}

TEST(ModelSelectionPolicyTest, RejectsUnapprovedLicenseAndUnsupportedLocality) {
    auto candidate = manifestJson("model-a");
    candidate["license"]["approved"] = false;
    auto profile = ModelSelectionProfile::fromJson(profileJson());
    auto decision = ModelSelectionPolicy::select(
        profile, inventory(), {ModelCapabilityManifest::fromJson(candidate)});
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::UnsupportedLicense);

    candidate = manifestJson("model-a");
    candidate["locality"] = {{"policy", "provider"}, {"egress", true}};
    decision = ModelSelectionPolicy::select(
        profile, inventory(), {ModelCapabilityManifest::fromJson(candidate)});
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::UnsupportedLocality);
}

TEST(ModelSelectionPolicyTest, UnknownFeatureIsUnsupportedWithoutFallback) {
    auto profile_json = profileJson();
    profile_json["required_capabilities"]["multimodal"] = true;
    profile_json["fallback_profile_id"] = "fallback-that-must-not-run";
    auto decision = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profile_json), inventory(), manifests());
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::Unsupported);
}

TEST(ModelSelectionPolicyTest, RouterMatchedRuleCannotBypassPinnedCandidatesOrFallback) {
    ModelRouter router;
    router.registerCapabilityManifest(manifestJson("model-a"));
    router.registerCapabilityManifest(manifestJson("model-b", "2"));
    RoutingRule rule;
    rule.id = "outside-rule";
    rule.priority = 10;
    rule.target_model_id = "outside-model";
    rule.prompt_patterns = {"special"};
    router.addRule(rule);
    auto decision = router.select(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        "special", nlohmann::json::object());
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::Unsupported);
}

TEST(ModelSelectionPolicyTest, RejectsStaleManifestAtRegistrationTime) {
    auto stale = manifestJson("model-a");
    stale["valid_until_unix_ms"] = 1000;
    try {
        (void)ModelCapabilityManifest::fromJson(stale, 2000);
        FAIL() << "Expected stale manifest rejection";
    } catch (const ModelContractError& error) {
        EXPECT_EQ(error.code(), ModelContractErrorCode::StaleManifest);
    }
}

TEST(ModelSelectionPolicyTest, RouterRegistrationUsesCurrentTimeByDefault) {
    ModelRouter router;
    auto stale = manifestJson("model-a");
    stale["valid_until_unix_ms"] = 1;
    EXPECT_THROW(router.registerCapabilityManifest(stale), ModelContractError);
}

TEST(ModelSelectionPolicyTest, RequiresLatencyEvidenceForDemandingProfile) {
    auto candidate = manifestJson("model-a");
    candidate["performance"].erase("ttft_ms");
    const auto decision = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        {ModelCapabilityManifest::fromJson(candidate)});
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::MissingLatencyEvidence);
}

TEST(ModelSelectionPolicyTest, RejectsOutOfRangeQualityValuesInManifestAndProfile) {
    auto candidate = manifestJson("model-a");
    candidate["quality"]["measured"]["general"] = 1.01;
    EXPECT_THROW((void)ModelCapabilityManifest::fromJson(candidate), ModelContractError);

    auto profile = profileJson();
    profile["quality_thresholds"]["general"] = -0.01;
    EXPECT_THROW((void)ModelSelectionProfile::fromJson(profile), ModelContractError);
}

TEST(ModelSelectionPolicyTest, NormalizesUnorderedSetArraysForStableDigest) {
    auto first_manifest = manifestJson("model-a");
    auto second_manifest = first_manifest;
    first_manifest["gguf"]["supported_quantizations"] = {"Q8_0", "Q4_K_M"};
    second_manifest["gguf"]["supported_quantizations"] = {"Q4_K_M", "Q8_0"};
    first_manifest["supported_backends"] = {"cuda", "cpu"};
    second_manifest["supported_backends"] = {"cpu", "cuda"};
    auto first_inventory = inventory();
    auto second_inventory = inventory();
    first_inventory.available_backends = {"cuda", "cpu"};
    second_inventory.available_backends = {"cpu", "cuda"};
    first_inventory.devices = {"gpu1", "gpu0"};
    second_inventory.devices = {"gpu0", "gpu1"};

    const auto first = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profileJson()), first_inventory,
        {ModelCapabilityManifest::fromJson(first_manifest)});
    const auto second = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profileJson()), second_inventory,
        {ModelCapabilityManifest::fromJson(second_manifest)});
    ASSERT_TRUE(first.plan);
    ASSERT_TRUE(second.plan);
    EXPECT_EQ(first.plan->decision_digest, second.plan->decision_digest);
    EXPECT_EQ(first.plan->effective_devices, second.plan->effective_devices);
}

TEST(ModelSelectionPolicyTest, RejectsCheckedContextOutputBudgetExceedingManifest) {
    auto profile = profileJson();
    profile["context_tokens"] = std::numeric_limits<std::uint32_t>::max();
    profile["output_tokens"] = std::numeric_limits<std::uint32_t>::max();
    auto candidate = manifestJson("model-a");
    candidate["context_limits"]["maximum_tokens"] =
        std::numeric_limits<std::uint32_t>::max();
    const auto decision = ModelSelectionPolicy::select(
        ModelSelectionProfile::fromJson(profile), inventory(),
        {ModelCapabilityManifest::fromJson(candidate)});
    EXPECT_FALSE(decision.selected);
    EXPECT_EQ(decision.reason_code, ModelSelectionReasonCode::PlacementInfeasible);
}

TEST(ModelSelectionPolicyTest, PluginManagerKeepsReplacementAndUnregisterOwnershipAtomic) {
    LLMPluginManager manager;
    manager.registerPlugin(
        "primary", std::make_unique<CapabilityPlugin>(manifestJson("model-a")));
    auto selected = manager.selectCapabilityModel(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        "ordinary prompt");
    ASSERT_TRUE(selected.plan);
    EXPECT_EQ(selected.plan->model_id, "model-a");

    auto replacement = manifestJson("model-b", "2");
    replacement["quality"] = manifestJson("model-a")["quality"];
    manager.registerPlugin(
        "primary", std::make_unique<CapabilityPlugin>(replacement));
    selected = manager.selectCapabilityModel(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        "ordinary prompt");
    ASSERT_TRUE(selected.plan);
    EXPECT_EQ(selected.plan->model_id, "model-b");

    manager.unregisterPlugin("primary");
    selected = manager.selectCapabilityModel(
        ModelSelectionProfile::fromJson(profileJson()), inventory(),
        "ordinary prompt");
    EXPECT_FALSE(selected.selected);
    EXPECT_EQ(selected.reason_code, ModelSelectionReasonCode::NoCandidate);
}

TEST(ModelSelectionPolicyTest, PluginManagerRejectsNameOnlyProductionSelection) {
    LLMPluginManager manager;
    manager.registerPlugin(
        "model-a", std::make_unique<CapabilityPlugin>(manifestJson("model-a")));
    InferenceRequest request;
    request.prompt = "pinned profile required";
    request.model_id = "model-a";
    try {
        (void)manager.generate(request);
        FAIL() << "Expected fail-closed profile selection";
    } catch (const ModelSelectionFailure& error) {
        EXPECT_EQ(error.code(), ModelSelectionReasonCode::MissingTaskProfile);
    }
}

TEST(ModelSelectionPolicyTest, EnginePinnedSelectionDoesNotFallBackAfterRemoval) {
    InferenceEngineEnhanced::Config config;
    config.num_worker_threads = 1;
    InferenceEngineEnhanced engine(config);
    engine.registerModel(
        "model-a", std::make_shared<CapabilityPlugin>(manifestJson("model-a")));
    engine.registerModel(
        "model-b", std::make_shared<CapabilityPlugin>(manifestJson("model-b", "2")));
    engine.start();

    engine.unregisterModel("model-a");
    InferenceEngineEnhanced::EnhancedInferenceRequest request;
    request.request_id = "typed-selection-failure";
    request.base_request.prompt = "pinned request";
    request.allow_caching = false;
    auto profile = profileJson();
    profile["candidate_model_ids"] = {"model-a"};
    request.selection_profile = ModelSelectionProfile::fromJson(profile);
    request.host_inventory = inventory();
    auto handle = engine.submit(request);
    EXPECT_THROW({
        try {
            (void)handle.get();
        } catch (const ModelSelectionFailure& error) {
            EXPECT_EQ(error.code(), ModelSelectionReasonCode::NoCandidate);
            throw;
        }
    }, ModelSelectionFailure);
    engine.shutdown();
}

TEST(ModelSelectionPolicyTest, FinalLayerProfileSelectionDoesNotUseSinglePackageFallback) {
    auto router = std::make_shared<ModelRouter>();
    router->registerCapabilityManifest(manifestJson("model-a"));
    FinalLayerOrchestrator orchestrator;
    orchestrator.setModelRouter(router);
    ASSERT_TRUE(orchestrator.registerPackage({
        "only-package", "model-b", "llama", "v1", "adapter-b",
        "", "", "", FinalLayerPackageStatus::ACTIVE,
        FinalLayerDeploymentStage::PRODUCTION
    }));

    FinalLayerRequest request;
    auto profile = profileJson();
    profile["candidate_model_ids"] = {"model-a"};
    request.selection_profile = ModelSelectionProfile::fromJson(profile);
    request.host_inventory = inventory();
    const auto resolution = orchestrator.resolve(request);
    EXPECT_FALSE(resolution.resolved);
    ASSERT_TRUE(resolution.model_selection);
    EXPECT_EQ(resolution.model_selection->reason_code,
              ModelSelectionReasonCode::Selected);
    EXPECT_FALSE(resolution.errors.empty());

    RoutingRule rule;
    rule.id = "missing-package";
    rule.target_model_id = "model-a";
    rule.prompt_patterns = {"special"};
    router->addRule(rule);
    FinalLayerRequest rule_request;
    rule_request.prompt = "special";
    const auto rule_resolution = orchestrator.resolve(rule_request);
    EXPECT_FALSE(rule_resolution.resolved);
    ASSERT_TRUE(rule_resolution.model_selection);
    EXPECT_EQ(rule_resolution.model_selection->reason_code,
              ModelSelectionReasonCode::ModelUnavailable);
}

TEST(ModelSelectionPolicyTest, EngineMatchedRuleUnavailableDoesNotUseLoadBalancerFallback) {
    InferenceEngineEnhanced::Config config;
    config.num_worker_threads = 1;
    InferenceEngineEnhanced engine(config);
    engine.registerModel("model-a", std::make_shared<CapabilityPlugin>(
        manifestJson("model-a")));
    engine.registerModel("model-b", std::make_shared<CapabilityPlugin>(
        manifestJson("model-b", "2")));
    RoutingRule rule;
    rule.id = "model-a-only";
    rule.target_model_id = "model-a";
    rule.prompt_patterns = {"route-only"};
    engine.addRoutingRule(rule);
    engine.unregisterModel("model-a");
    engine.start();

    InferenceEngineEnhanced::EnhancedInferenceRequest request;
    request.request_id = "rule-selection-failure";
    request.base_request.prompt = "route-only";
    request.allow_caching = false;
    auto handle = engine.submit(request);
    EXPECT_THROW({
        try {
            (void)handle.get();
        } catch (const ModelSelectionFailure& error) {
            EXPECT_EQ(error.code(), ModelSelectionReasonCode::ModelUnavailable);
            throw;
        }
    }, ModelSelectionFailure);
    engine.shutdown();
}

} // namespace
} // namespace themis::llm
