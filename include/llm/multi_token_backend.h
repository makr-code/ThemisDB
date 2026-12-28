#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace themis {
namespace llm {

struct InferenceRequest;

enum class MultiTokenStatus {
    OK = 0,
    UNSUPPORTED,
    INVALID_ARGUMENT,
    CANCELLED,
    DEADLINE_EXCEEDED,
    BACKEND_ERROR
};

[[nodiscard]] inline const char* multiTokenStatusName(MultiTokenStatus status) noexcept {
    switch (status) {
        case MultiTokenStatus::OK: return "OK";
        case MultiTokenStatus::UNSUPPORTED: return "UNSUPPORTED";
        case MultiTokenStatus::INVALID_ARGUMENT: return "INVALID_ARGUMENT";
        case MultiTokenStatus::CANCELLED: return "CANCELLED";
        case MultiTokenStatus::DEADLINE_EXCEEDED: return "DEADLINE_EXCEEDED";
        case MultiTokenStatus::BACKEND_ERROR: return "BACKEND_ERROR";
    }
    return "UNKNOWN";
}

struct MultiTokenBackendCapabilities {
    bool exact_target_verification = false;
    bool exact_draft_generation = false;
    bool kv_rollback = false;
    bool sampler_clone_apply_accept = false;
    bool transformed_distributions = false;
    size_t max_proposal_tokens = 0;
};

struct MultiTokenOutcome {
    MultiTokenStatus status = MultiTokenStatus::OK;
    std::string error;
    /// Exact token ids exposed by the committed target transaction, excluding EOG.
    std::vector<int> committed_token_ids;
    /// Detokenized committed output corresponding to committed_token_ids.
    std::string committed_text;
    /// True when the committed transaction observed an end-of-generation token.
    bool end_of_generation = false;

    [[nodiscard]] bool ok() const noexcept {
        return status == MultiTokenStatus::OK;
    }
};

struct DraftProposal {
    MultiTokenOutcome outcome;
    std::vector<int> tokens;
    std::vector<std::vector<float>> distributions;
    size_t vocabulary_size = 0;
    std::string tokenizer_fingerprint;
    std::string backend_identity;
};

struct TargetVerification {
    MultiTokenOutcome outcome;
    std::vector<std::vector<float>> distributions;
    size_t vocabulary_size = 0;
    std::string tokenizer_fingerprint;
    std::string backend_identity;
};

struct MultiTokenCommit {
    size_t accepted_prefix = 0;
    int terminal_token = -1;
};

class IDraftGenerationSession {
public:
    virtual ~IDraftGenerationSession() = default;

    [[nodiscard]] virtual DraftProposal propose(size_t proposal_count) = 0;
    [[nodiscard]] virtual MultiTokenOutcome commit(const MultiTokenCommit& commit) = 0;
    /// Restore pre-transaction state; a non-OK result reports compensation failure.
    [[nodiscard]] virtual MultiTokenOutcome rollback() noexcept = 0;
};

class ITargetVerificationSession {
public:
    virtual ~ITargetVerificationSession() = default;

    [[nodiscard]] virtual TargetVerification evaluate(
        const std::vector<int>& draft_tokens) = 0;
    [[nodiscard]] virtual MultiTokenOutcome commit(const MultiTokenCommit& commit) = 0;
    /// Restore pre-transaction state; a non-OK result reports compensation failure.
    [[nodiscard]] virtual MultiTokenOutcome rollback() noexcept = 0;
};

template <typename Session>
struct MultiTokenSessionOpen {
    MultiTokenOutcome outcome;
    std::unique_ptr<Session> session;

    [[nodiscard]] bool ok() const noexcept {
        return outcome.ok() && session != nullptr;
    }
};

class IMultiTokenBackend {
public:
    virtual ~IMultiTokenBackend() = default;

    [[nodiscard]] virtual MultiTokenBackendCapabilities
    multiTokenCapabilities() const noexcept = 0;

    [[nodiscard]] virtual MultiTokenSessionOpen<IDraftGenerationSession>
    openDraftGenerationSession(
        const InferenceRequest& request,
        uint64_t sampler_seed) = 0;

    [[nodiscard]] virtual MultiTokenSessionOpen<ITargetVerificationSession>
    openTargetVerificationSession(
        const InferenceRequest& request,
        uint64_t sampler_seed) = 0;
};

} // namespace llm
} // namespace themis
