#include <gtest/gtest.h>

#include "llm/multi_token_backend.h"
#include "llm/llm_plugin_interface.h"
#include "llm/speculative_decoder.h"

#include <atomic>
#include <limits>

using namespace themis::llm;

namespace {

class RecordingDraftSession final : public IDraftGenerationSession {
public:
    DraftProposal proposal{{}, {}, {}, 3, "test-vocab-fingerprint", "draft"};
    MultiTokenCommit committed;
    bool rolled_back = false;

    DraftProposal propose(size_t) override { return proposal; }
    MultiTokenOutcome commit(const MultiTokenCommit& commit) override {
        committed = commit;
        return {};
    }
    MultiTokenOutcome rollback() noexcept override {
        rolled_back = true;
        return {};
    }
};

class RecordingTargetSession : public ITargetVerificationSession {
public:
    TargetVerification verification{{}, {}, 3, "test-vocab-fingerprint", "target"};
    MultiTokenCommit committed;
    bool rolled_back = false;

    TargetVerification evaluate(const std::vector<int>&) override {
        return verification;
    }
    MultiTokenOutcome commit(const MultiTokenCommit& commit) override {
        committed = commit;
        return {};
    }
    MultiTokenOutcome rollback() noexcept override {
        rolled_back = true;
        return {};
    }
};

class UnsupportedBackend final : public IMultiTokenBackend {
public:
    MultiTokenBackendCapabilities multiTokenCapabilities() const noexcept override {
        return {};
    }
    MultiTokenSessionOpen<IDraftGenerationSession> openDraftGenerationSession(
        const InferenceRequest&, uint64_t) override {
        return {{MultiTokenStatus::UNSUPPORTED, "draft backend unsupported"}, {}};
    }
    MultiTokenSessionOpen<ITargetVerificationSession> openTargetVerificationSession(
        const InferenceRequest&, uint64_t) override {
        return {{MultiTokenStatus::UNSUPPORTED, "target backend unsupported"}, {}};
    }
};

} // namespace

TEST(MultiTokenExact, AllAcceptedCommitsPrefixAndTargetBonus) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {1, 2};
    draft.proposal.distributions = {
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}};

    RecordingTargetSession target;
    target.verification.distributions = {
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 0.0f, 0.0f}};

    SpeculativeDecoder::Config config;
    config.k = 2;
    config.rng_seed = 7;
    SpeculativeDecoder decoder(config);
    auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, config.k);

    ASSERT_EQ(outcome.status, MultiTokenStatus::OK);
    EXPECT_TRUE(result.all_accepted);
    EXPECT_EQ(result.accepted_tokens, (std::vector<int>{1, 2}));
    EXPECT_EQ(result.bonus_token, 0);
    EXPECT_EQ(target.committed.accepted_prefix, 2u);
    EXPECT_EQ(target.committed.terminal_token, 0);
    EXPECT_EQ(draft.committed.accepted_prefix, 2u);
}

TEST(MultiTokenExact, RejectionUsesNormalizedPQCorrectionAndRollsBackSuffix) {
    SpeculativeDecoder::Config config;
    config.k = 1;
    config.rng_seed = 1;
    SpeculativeDecoder decoder(config);

    const std::vector<int> tokens{1};
    const std::vector<std::vector<float>> draft{{0.0f, 1.0f, 0.0f}};
    const std::vector<std::vector<float>> target{
        {0.0f, 0.0f, 1.0f},
        {0.0f, 0.0f, 1.0f}};

    auto result = decoder.verify(tokens, draft, target);
    EXPECT_EQ(result.num_accepted, 0u);
    EXPECT_FALSE(result.all_accepted);
    EXPECT_EQ(result.bonus_token, 2);
}

TEST(MultiTokenExact, PartialAcceptanceCommitsExactPrefixAndCorrection) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0, 1};
    draft.proposal.distributions = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f}};
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 0.0f, 0.0f}};

    SpeculativeDecoder::Config config;
    config.k = 2;
    config.rng_seed = 5;
    SpeculativeDecoder decoder(config);
    auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, config.k);

    ASSERT_EQ(outcome.status, MultiTokenStatus::OK);
    EXPECT_EQ(result.accepted_tokens, (std::vector<int>{0}));
    EXPECT_EQ(result.bonus_token, 2);
    EXPECT_EQ(target.committed.accepted_prefix, 1u);
    EXPECT_EQ(target.committed.terminal_token, 2);
    EXPECT_EQ(draft.committed.accepted_prefix, 1u);
}

TEST(MultiTokenExact, InvalidDistributionDoesNotCommitAndRollsBackBothSessions) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{2.0f}};
    RecordingTargetSession target;
    target.verification.distributions = {{1.0f}, {1.0f}};

    SpeculativeDecoder decoder({1, 9});
    auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::INVALID_ARGUMENT);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
    EXPECT_EQ(draft.committed.accepted_prefix, 0u);
    EXPECT_EQ(target.committed.accepted_prefix, 0u);
}

TEST(MultiTokenExact, EqualDistributionsHaveZeroCorrectionMassAndAreRejectedAsInvalid) {
    std::vector<float> equal{0.5f, 0.5f};
    EXPECT_THROW(
        SpeculativeDecoder::adjustedDistribution(equal, equal),
        std::runtime_error);
}

TEST(MultiTokenExact, UnsupportedBackendIsTypedAndHasNoSession) {
    UnsupportedBackend backend;
    auto opened = backend.openTargetVerificationSession(
        InferenceRequest{}, 1);
    EXPECT_EQ(opened.outcome.status, MultiTokenStatus::UNSUPPORTED);
    EXPECT_EQ(opened.session, nullptr);
    EXPECT_FALSE(backend.multiTokenCapabilities().exact_target_verification);
}

TEST(MultiTokenExact, CancellationIsPropagatedBeforeVerification) {
    RecordingDraftSession draft;
    draft.proposal.outcome = {
        MultiTokenStatus::CANCELLED, "Request cancelled"};
    RecordingTargetSession target;

    SpeculativeDecoder decoder({1, 3});
    auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::CANCELLED);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_EQ(target.verification.distributions.size(), 0u);
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, DeadlineExceededCommitIsRolledBackAndPropagated) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{1.0f, 0.0f}};
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0f, 0.0f}, {1.0f, 0.0f}};
    target.committed = {};
    SpeculativeDecoder decoder({1, 4});

    class DeadlineTarget : public RecordingTargetSession {
    public:
        MultiTokenOutcome commit(const MultiTokenCommit&) override {
            return {MultiTokenStatus::DEADLINE_EXCEEDED, "Deadline exceeded"};
        }
    } deadline_target;
    deadline_target.verification = target.verification;

    auto [outcome, result] =
        decoder.verifyAndCommit(draft, deadline_target, 1);
    EXPECT_EQ(outcome.status, MultiTokenStatus::DEADLINE_EXCEEDED);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
}

TEST(MultiTokenExact, ProposalFailureRollsBackBothSessions) {
    RecordingDraftSession draft;
    draft.proposal.outcome = {
        MultiTokenStatus::BACKEND_ERROR, "proposal failed"};
    RecordingTargetSession target;

    SpeculativeDecoder decoder({1, 3});
    auto [outcome, result] = decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::BACKEND_ERROR);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, TokenizerFingerprintMismatchRollsBackBothSessions) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{1.0f, 0.0f, 0.0f}};
    draft.proposal.tokenizer_fingerprint = "draft-vocab";
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};
    target.verification.tokenizer_fingerprint = "target-vocab";

    SpeculativeDecoder decoder({1, 3});
    auto [outcome, result] = decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::INVALID_ARGUMENT);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, VocabularySizeMismatchRollsBackBothSessions) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{1.0f, 0.0f, 0.0f}};
    draft.proposal.vocabulary_size = 3;
    RecordingTargetSession target;
    target.verification.vocabulary_size = 4;
    target.verification.distributions = {
        {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};

    SpeculativeDecoder decoder({1, 3});
    auto [outcome, result] = decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::INVALID_ARGUMENT);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, DraftCommitFailureCompensatesTargetAndDraft) {
    class FailingDraft final : public IDraftGenerationSession {
    public:
        DraftProposal proposal{{},
                                {0},
                                {{1.0f, 0.0f, 0.0f}},
                                3,
                                "test-vocab-fingerprint",
                                "draft"};
        bool rolled_back = false;
        DraftProposal propose(size_t) override { return proposal; }
        MultiTokenOutcome commit(const MultiTokenCommit&) override {
            return {MultiTokenStatus::BACKEND_ERROR, "draft commit failed"};
        }
        MultiTokenOutcome rollback() noexcept override {
            rolled_back = true;
            return {};
        }
    } draft;
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}};

    SpeculativeDecoder decoder({1, 3});
    auto [outcome, result] = decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::BACKEND_ERROR);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, CompensationFailureIsExplicitAndSuccessIsCleared) {
    class FailingDraft final : public IDraftGenerationSession {
    public:
        DraftProposal proposal{{},
                                {0},
                                {{1.0F, 0.0F, 0.0F}},
                                3,
                                "test-vocab-fingerprint",
                                "draft"};
        bool rolled_back = false;
        DraftProposal propose(size_t) override { return proposal; }
        MultiTokenOutcome commit(const MultiTokenCommit&) override {
            return {MultiTokenStatus::BACKEND_ERROR, "draft commit failed"};
        }
        MultiTokenOutcome rollback() noexcept override {
            rolled_back = true;
            return {MultiTokenStatus::BACKEND_ERROR, "draft KV remains dirty"};
        }
    } draft;
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}};

    SpeculativeDecoder decoder({1, 3});
    const auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::BACKEND_ERROR);
    EXPECT_NE(outcome.error.find("compensation failed"), std::string::npos);
    EXPECT_TRUE(outcome.committed_token_ids.empty());
    EXPECT_FALSE(outcome.end_of_generation);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, TokenizerTypeAndPretokenizerIdentityMismatchIsRejected) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{1.0F, 0.0F, 0.0F}};
    draft.proposal.tokenizer_fingerprint =
        "sha256:vocab;type=BPE;pre=default";
    RecordingTargetSession target;
    target.verification.distributions = {
        {1.0F, 0.0F, 0.0F}, {1.0F, 0.0F, 0.0F}};
    target.verification.tokenizer_fingerprint =
        "sha256:vocab;type=SPM;pre=llama-bpe";

    SpeculativeDecoder decoder({1, 3});
    const auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::INVALID_ARGUMENT);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

TEST(MultiTokenExact, PrefillCancellationIsPropagatedWithoutCommit) {
    RecordingDraftSession draft;
    draft.proposal.tokens = {0};
    draft.proposal.distributions = {{1.0F, 0.0F, 0.0F}};
    class CancelledDuringPrefill final : public RecordingTargetSession {
    public:
        TargetVerification evaluate(const std::vector<int>&) override {
            return {{MultiTokenStatus::CANCELLED, "Cancelled during target prefill"},
                    {}, 3, "fingerprint", "target"};
        }
    } target;

    SpeculativeDecoder decoder({1, 3});
    const auto [outcome, result] =
        decoder.verifyAndCommit(draft, target, 1);

    EXPECT_EQ(outcome.status, MultiTokenStatus::CANCELLED);
    EXPECT_TRUE(result.accepted_tokens.empty());
    EXPECT_TRUE(draft.rolled_back);
    EXPECT_TRUE(target.rolled_back);
}

