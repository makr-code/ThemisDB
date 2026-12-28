#include <gtest/gtest.h>

#include "llm/inference_engine_enhanced.h"

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

using namespace themis::llm;

namespace {

class RecordingPlugin : public ILLMPlugin, public IMultiTokenBackend {
public:
    explicit RecordingPlugin(std::string id, bool supports = true)
        : id_(std::move(id)), supports_(supports) {}

    bool loadModel(const std::string&, const json&) override { return true; }
    void unloadModel() override {}
    std::optional<ModelInfo> getModelInfo() const override {
        ModelInfo info;
        info.model_id = id_;
        info.name = id_;
        info.vocab_size = 3;
        return info;
    }
    bool isModelLoaded() const override { return true; }
    bool loadLoRA(const std::string&, const std::string&, float) override {
        return true;
    }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<LoRAInfo> listLoRAs() const override { return {}; }
    InferenceResponse generate(const InferenceRequest&) override {
        ++ordinary_generation_calls;
        InferenceResponse response;
        response.success = true;
        response.text = "ordinary";
        return response;
    }
    InferenceResponse generateRAG(
        const RAGContext&, const InferenceRequest& request) override {
        return generate(request);
    }
    std::vector<float> embed(const std::string&) override { return {1.0F}; }
    LLMCapabilities getCapabilities() const override { return {}; }
    json getMemoryStats() const override { return {}; }
    json getPerformanceStats() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }

    MultiTokenBackendCapabilities multiTokenCapabilities() const noexcept override {
        MultiTokenBackendCapabilities capabilities;
        capabilities.exact_target_verification = supports_;
        capabilities.exact_draft_generation = supports_;
        capabilities.kv_rollback = supports_;
        capabilities.sampler_clone_apply_accept = supports_;
        capabilities.transformed_distributions = supports_;
        capabilities.max_proposal_tokens = supports_ ? 2 : 0;
        return capabilities;
    }

    MultiTokenSessionOpen<IDraftGenerationSession> openDraftGenerationSession(
        const InferenceRequest&, uint64_t) override {
        if (!supports_) {
            return {{MultiTokenStatus::UNSUPPORTED, "draft unsupported"}, {}};
        }
        return {{}, std::make_unique<DraftSession>(*this)};
    }

    MultiTokenSessionOpen<ITargetVerificationSession> openTargetVerificationSession(
        const InferenceRequest&, uint64_t) override {
        if (!supports_) {
            return {{MultiTokenStatus::UNSUPPORTED, "target unsupported"}, {}};
        }
        return {{}, std::make_unique<TargetSession>(*this)};
    }

    int ordinary_generation_calls = 0;
    bool draft_committed = false;
    bool target_committed = false;

private:
    class DraftSession final : public IDraftGenerationSession {
    public:
        explicit DraftSession(RecordingPlugin& owner) : owner_(owner) {}
        DraftProposal propose(size_t count) override {
            const std::vector<int> all_tokens{0, 1};
            const std::vector<std::vector<float>> all_distributions{
                {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}};
            count = std::min(count, all_tokens.size());
            return {{}, {all_tokens.begin(), all_tokens.begin() + count},
                    {all_distributions.begin(), all_distributions.begin() + count},
                    3, "fingerprint", "draft"};
        }
        MultiTokenOutcome commit(const MultiTokenCommit&) override {
            owner_.draft_committed = true;
            return {};
        }
        MultiTokenOutcome rollback() noexcept override { return {}; }
        RecordingPlugin& owner_;
    };

    class TargetSession final : public ITargetVerificationSession {
    public:
        explicit TargetSession(RecordingPlugin& owner) : owner_(owner) {}
        TargetVerification evaluate(const std::vector<int>& tokens) override {
            evaluated_tokens_ = tokens;
            std::vector<std::vector<float>> distributions;
            for (const int token : tokens) {
                distributions.push_back(token == 0
                    ? std::vector<float>{1.0F, 0.0F, 0.0F}
                    : std::vector<float>{0.0F, 1.0F, 0.0F});
            }
            distributions.push_back({0.0F, 0.0F, 1.0F});
            return {{}, std::move(distributions), 3, "fingerprint", "target"};
        }
        MultiTokenOutcome commit(const MultiTokenCommit& commit) override {
            owner_.target_committed = true;
            MultiTokenOutcome outcome;
            outcome.committed_token_ids.assign(
                evaluated_tokens_.begin(),
                evaluated_tokens_.begin() + commit.accepted_prefix);
            if (commit.terminal_token >= 0) {
                outcome.committed_token_ids.push_back(commit.terminal_token);
                outcome.committed_text = "committed";
            }
            return outcome;
        }
        MultiTokenOutcome rollback() noexcept override { return {}; }
        RecordingPlugin& owner_;
        std::vector<int> evaluated_tokens_;
    };

    std::string id_;
    bool supports_;
};

class PlainPlugin final : public ILLMPlugin {
public:
    bool loadModel(const std::string&, const json&) override { return true; }
    void unloadModel() override {}
    std::optional<ModelInfo> getModelInfo() const override {
        return ModelInfo{};
    }
    bool isModelLoaded() const override { return true; }
    bool loadLoRA(const std::string&, const std::string&, float) override {
        return true;
    }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<LoRAInfo> listLoRAs() const override { return {}; }
    InferenceResponse generate(const InferenceRequest&) override {
        ++calls;
        return {};
    }
    InferenceResponse generateRAG(
        const RAGContext&, const InferenceRequest&) override {
        ++calls;
        return {};
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    LLMCapabilities getCapabilities() const override { return {}; }
    json getMemoryStats() const override { return {}; }
    json getPerformanceStats() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }
    int calls = 0;
};

InferenceEngineEnhanced::Config engineConfig() {
    InferenceEngineEnhanced::Config config;
    config.enable_context_caching = false;
    config.enable_batch_processing = false;
    config.num_worker_threads = 1;
    config.enable_speculative_decoding = true;
    config.speculative_draft_tokens = 2;
    config.speculative_draft_model_id = "draft";
    return config;
}

InferenceHandle submit(
    InferenceEngineEnhanced& engine,
    std::string request_id = "request") {
    InferenceEngineEnhanced::EnhancedInferenceRequest request;
    request.base_request.model_id = "target";
    request.base_request.request_id = request_id;
    request.request_id = std::move(request_id);
    request.base_request.prompt = "prompt";
    request.base_request.max_tokens = 3;
    return engine.submit(request);
}

TEST(InferenceEngineMultiTokenIntegration, UnsupportedIsTypedAndNeverRestarts) {
    InferenceEngineEnhanced engine(engineConfig());
    auto target = std::make_shared<RecordingPlugin>("target", false);
    auto draft = std::make_shared<RecordingPlugin>("draft", false);
    engine.registerModel("target", target);
    engine.registerModel("draft", draft);
    engine.start();

    const auto response = submit(engine).get();
    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status,
              MultiTokenStatus::UNSUPPORTED);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(target->ordinary_generation_calls, 0);
    EXPECT_EQ(draft->ordinary_generation_calls, 0);
}

TEST(InferenceEngineMultiTokenIntegration, SessionsCommitExactAcceptedPrefixAndBonus) {
    InferenceEngineEnhanced engine(engineConfig());
    auto target = std::make_shared<RecordingPlugin>("target");
    auto draft = std::make_shared<RecordingPlugin>("draft");
    engine.registerModel("target", target);
    engine.registerModel("draft", draft);
    engine.start();

    const auto response = submit(engine).get();
    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status, MultiTokenStatus::OK);
    EXPECT_TRUE(response.success);
    EXPECT_TRUE(target->target_committed);
    EXPECT_TRUE(draft->draft_committed);
    EXPECT_EQ(response.metadata["multi_token_output_token_ids"],
              (nlohmann::json{0, 1, 2}));
    EXPECT_EQ(response.text, "committed");
    EXPECT_EQ(response.tokens_generated, 3);
    EXPECT_EQ(target->ordinary_generation_calls, 0);
    EXPECT_EQ(draft->ordinary_generation_calls, 0);
}

TEST(InferenceEngineMultiTokenIntegration, LookupCapabilityGapIsTypedAndNeverUsesMetadata) {
    auto config = engineConfig();
    config.enable_speculative_decoding = false;
    config.speculative_draft_model_id.clear();
    config.enable_lookup_decoding = true;
    InferenceEngineEnhanced engine(config);
    auto target = std::make_shared<PlainPlugin>();
    engine.registerModel("target", target);
    engine.start();

    const auto response = submit(engine, "lookup").get();
    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status,
              MultiTokenStatus::UNSUPPORTED);
    EXPECT_FALSE(response.success);
    EXPECT_FALSE(response.metadata.contains("lookup_decoding"));
    EXPECT_EQ(target->calls, 0);
}

TEST(InferenceEngineMultiTokenIntegration, MultipleProposalTransactionsReachRequestedBudget) {
    InferenceEngineEnhanced engine(engineConfig());
    auto target = std::make_shared<RecordingPlugin>("target");
    auto draft = std::make_shared<RecordingPlugin>("draft");
    engine.registerModel("target", target);
    engine.registerModel("draft", draft);
    engine.start();

    InferenceEngineEnhanced::EnhancedInferenceRequest request;
    request.base_request.model_id = "target";
    request.base_request.request_id = "oversized";
    request.base_request.prompt = "prompt";
    request.base_request.max_tokens = 4;
    const auto response = engine.submit(request).get();

    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status,
              MultiTokenStatus::OK);
    EXPECT_TRUE(response.success);
    EXPECT_EQ(response.tokens_generated, 4);
    EXPECT_TRUE(target->target_committed);
    EXPECT_TRUE(draft->draft_committed);
}

TEST(InferenceEngineMultiTokenIntegration, MaxTokensOneCommitsExactlyOneToken) {
    class OneTokenPlugin final : public RecordingPlugin {
    public:
        explicit OneTokenPlugin(std::string id)
            : RecordingPlugin(std::move(id)) {}
        MultiTokenSessionOpen<IDraftGenerationSession>
        openDraftGenerationSession(
            const InferenceRequest&, uint64_t) override {
            class EmptyDraft final : public IDraftGenerationSession {
            public:
                DraftProposal propose(size_t count) override {
                    if (count != 0) {
                        return {{MultiTokenStatus::INVALID_ARGUMENT,
                                 "one-token request proposed tokens"},
                                {}, {}, 3, "fingerprint", "draft"};
                    }
                    return {{}, {}, {}, 3, "fingerprint", "draft"};
                }
                MultiTokenOutcome commit(
                    const MultiTokenCommit&) override { return {}; }
                MultiTokenOutcome rollback() noexcept override { return {}; }
            };
            return {{}, std::make_unique<EmptyDraft>()};
        }
        MultiTokenSessionOpen<ITargetVerificationSession>
        openTargetVerificationSession(
            const InferenceRequest&, uint64_t) override {
            class OneTokenTarget final : public ITargetVerificationSession {
            public:
                TargetVerification evaluate(
                    const std::vector<int>& tokens) override {
                    if (!tokens.empty()) {
                        return {{MultiTokenStatus::INVALID_ARGUMENT,
                                 "unexpected draft token"},
                                {}, 3, "fingerprint", "target"};
                    }
                    return {{}, {{1.0F, 0.0F, 0.0F}},
                            3, "fingerprint", "target"};
                }
                MultiTokenOutcome commit(
                    const MultiTokenCommit&) override {
                    return {{}, {}, {0}, "x", false};
                }
                MultiTokenOutcome rollback() noexcept override { return {}; }
            };
            return {{}, std::make_unique<OneTokenTarget>()};
        }
    };

    InferenceEngineEnhanced engine(engineConfig());
    auto target = std::make_shared<OneTokenPlugin>("target");
    auto draft = std::make_shared<OneTokenPlugin>("draft");
    engine.registerModel("target", target);
    engine.registerModel("draft", draft);
    engine.start();

    InferenceEngineEnhanced::EnhancedInferenceRequest request;
    request.base_request.model_id = "target";
    request.base_request.max_tokens = 1;
    request.base_request.prompt = "one";
    const auto response = engine.submit(request).get();

    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status, MultiTokenStatus::OK);
    EXPECT_TRUE(response.success);
    EXPECT_EQ(response.tokens_generated, 1);
    EXPECT_EQ(response.text, "x");
    EXPECT_EQ(response.metadata["multi_token_output_token_ids"],
              (nlohmann::json{0}));
}

TEST(InferenceEngineMultiTokenIntegration, EndOfGenerationStopsWithoutOutputToken) {
    class EogPlugin final : public RecordingPlugin {
    public:
        explicit EogPlugin(std::string id)
            : RecordingPlugin(std::move(id)) {}
        MultiTokenSessionOpen<ITargetVerificationSession>
        openTargetVerificationSession(
            const InferenceRequest&, uint64_t) override {
            class EogTarget final : public ITargetVerificationSession {
            public:
                TargetVerification evaluate(
                    const std::vector<int>&) override {
                    return {{}, {{0.0F, 1.0F, 0.0F},
                                 {0.0F, 1.0F, 0.0F},
                                 {0.0F, 1.0F, 0.0F}},
                            3, "fingerprint", "target"};
                }
                MultiTokenOutcome commit(
                    const MultiTokenCommit&) override {
                    return {{}, {}, {}, "", true};
                }
                MultiTokenOutcome rollback() noexcept override { return {}; }
            };
            return {{}, std::make_unique<EogTarget>()};
        }
    };

    InferenceEngineEnhanced engine(engineConfig());
    auto target = std::make_shared<EogPlugin>("target");
    auto draft = std::make_shared<RecordingPlugin>("draft");
    engine.registerModel("target", target);
    engine.registerModel("draft", draft);
    engine.start();

    const auto response = submit(engine, "eog").get();
    ASSERT_TRUE(response.multi_token_outcome.has_value());
    EXPECT_EQ(response.multi_token_outcome->status, MultiTokenStatus::OK);
    EXPECT_TRUE(response.success);
    EXPECT_EQ(response.tokens_generated, 0);
    EXPECT_TRUE(response.text.empty());
    EXPECT_TRUE(response.multi_token_outcome->end_of_generation);
}

} // namespace
