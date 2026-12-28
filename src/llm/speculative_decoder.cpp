/**
 * @file speculative_decoder.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 99/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/speculative_decoder.h"

#include <stdexcept>
#include <algorithm>
#include <numeric>
#include <cmath>
#include <sstream>

#include <spdlog/spdlog.h>

namespace themis {
namespace llm {

namespace {

MultiTokenOutcome compensate(
    MultiTokenOutcome failure,
    IDraftGenerationSession& draft_session,
    ITargetVerificationSession& target_session) {
    failure.committed_token_ids.clear();
    failure.committed_text.clear();
    failure.end_of_generation = false;
    auto append_failure = [&failure](std::string_view source,
                                    const MultiTokenOutcome& outcome) {
        if (outcome.ok()) return;
        if (!failure.error.empty()) failure.error += "; ";
        failure.error += source;
        failure.error += " compensation failed: ";
        failure.error += outcome.error.empty()
            ? multiTokenStatusName(outcome.status)
            : outcome.error;
        failure.status = MultiTokenStatus::BACKEND_ERROR;
    };
    append_failure("draft", draft_session.rollback());
    append_failure("target", target_session.rollback());
    return failure;
}

} // namespace

// ═══════════════════════════════════════════════════════════
// Constructor
// ═══════════════════════════════════════════════════════════

SpeculativeDecoder::SpeculativeDecoder()
    : SpeculativeDecoder(Config{}) {
}

SpeculativeDecoder::SpeculativeDecoder(const Config& config)
    : config_(config)
{
    if (config_.rng_seed == 0) {
        std::random_device rd = {};
        rng_.seed(rd());
    } else {
        // Use std::seed_seq to honour all 64 bits of the seed rather than
        // truncating to 32 bits with a direct seed() call.
        const uint32_t lo = static_cast<uint32_t>(config_.rng_seed & 0xFFFFFFFFu);
        const uint32_t hi = static_cast<uint32_t>(config_.rng_seed >> 32);
        std::seed_seq seq{lo, hi};
        rng_.seed(seq);
    }
    spdlog::debug("SpeculativeDecoder initialised: k={}", config_.k);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Core verification (Leviathan et al.
 * @param[in] draft_tokens Input parameter.
 * @param[in] draft_logits Input parameter.
 * @param[in] target_logits Input parameter.
 * @return Verification result.
 * @throws std::invalid_argument if an error occurs.
 * @details , Algorithm 1) ═══════════════════════════════════════════════════════════ Calls: size(), str(), empty(), lk(), reserve(), uniform(), spdlog::warn(), softmax().
 */

SpeculativeDecoder::VerifyResult SpeculativeDecoder::verify(
    const std::vector<int>&                      draft_tokens,
    const std::vector<std::vector<float>>&       draft_distributions,
    const std::vector<std::vector<float>>&       target_distributions
) {
    // ── Pre-condition checks ─────────────────────────────────────────
    if (draft_tokens.size() != draft_distributions.size()) {
        throw std::invalid_argument(
            "draft_tokens.size() must equal draft_distributions.size()");
    }
    if (target_distributions.size() != draft_tokens.size() + 1) {
        std::ostringstream msg = {};
        msg << "target_distributions.size() (" << target_distributions.size()
            << ") must be draft_tokens.size() + 1 ("
            << (draft_tokens.size() + 1) << ")";
        throw std::invalid_argument(msg.str());
    }
    const size_t K = draft_tokens.size();

    // All logit rows must share the same vocab size.
    const size_t vocab_size = target_distributions[0].size();
    if (vocab_size == 0) {
        throw std::invalid_argument("vocab_size must be > 0");
    }
    for (size_t i = 0; i < K; ++i) {
        if (draft_distributions[i].size() != vocab_size) {
            throw std::invalid_argument("All logit rows must have the same vocab_size");
        }
        if (target_distributions[i].size() != vocab_size) {
            throw std::invalid_argument("All logit rows must have the same vocab_size");
        }
    }
    if (target_distributions[K].size() != vocab_size) {
        throw std::invalid_argument("All logit rows must have the same vocab_size");
    }

    const auto validate_distribution = [](const std::vector<float>& row) {
        double sum = 0.0;
        for (const float value : row) {
            if (!std::isfinite(value) || value < 0.0f) {
                throw std::invalid_argument(
                    "Speculative distributions must contain finite, non-negative values");
            }
            sum += value;
        }
        if (!(sum > 0.0) || std::abs(sum - 1.0) > 1.0e-3) {
            throw std::invalid_argument(
                "Speculative distributions must be normalized");
        }
    };
    for (const auto& row : draft_distributions) validate_distribution(row);
    for (const auto& row : target_distributions) validate_distribution(row);

    // ── Acceptance / rejection loop ──────────────────────────────────
    // Acquire the lock covering both rng_ and stats_ for the entire loop.
    // Precondition checks above are intentionally outside the lock because
    // they only inspect the caller-supplied const arguments.
    std::lock_guard<std::mutex> lk(verify_mutex_);

    VerifyResult result;
    result.accepted_tokens.reserve(K);

    std::uniform_real_distribution<float> uniform(0.0f, 1.0f);

    size_t accepted_count = 0;
    bool   rejected = false;

    for (size_t i = 0; i < K; ++i) {
        const int    t_draft = draft_tokens[i];

        // Guard against out-of-range token ids.
        if (t_draft < 0 || static_cast<size_t>(t_draft) >= vocab_size) {
            throw std::invalid_argument(
                "Speculative draft token is outside the probability distribution");
        }

        const auto& target_probs = target_distributions[i];
        const auto& draft_probs = draft_distributions[i];

        const float p_t = target_probs[static_cast<size_t>(t_draft)];
        const float q_t = draft_probs [static_cast<size_t>(t_draft)];

        // Acceptance probability: min(1, p/q).
        // If q == 0 the draft token has zero probability — reject immediately.
        float acceptance_prob = 0.0f;
        if (q_t > 0.0f) {
            acceptance_prob = std::min(1.0f, p_t / q_t);
        }
        const float r = uniform(rng_);

        if (r < acceptance_prob) {
            // Accept this draft token.
            result.accepted_tokens.push_back(t_draft);
            ++accepted_count;
        } else {
            // Reject: resample correction token from adjusted distribution.
            auto adjusted = adjustedDistribution(target_probs, draft_probs);
            result.bonus_token = sampleToken(adjusted, rng_);
            rejected = true;
            break;
        }
    }

    // If all K draft tokens were accepted, sample one bonus token from target.
    if (!rejected) {
        result.all_accepted = true;
        result.bonus_token = sampleToken(target_distributions[K], rng_);
    }

    result.num_accepted   = accepted_count;
    result.acceptance_rate =
        K > 0 ? static_cast<float>(accepted_count) / static_cast<float>(K) : 0.0f;

    spdlog::debug("SpeculativeDecoder::verify: accepted={}/{}, all_accepted={}, "
                  "bonus_token={}",
                  accepted_count, K, result.all_accepted, result.bonus_token);

    // ── Update cumulative statistics ─────────────────────────────────
    // (still holding verify_mutex_ from the top of the acceptance loop)
    stats_.total_draft_tokens    += K;
    stats_.total_accepted_tokens += accepted_count;
    stats_.total_rejected_tokens += (K - accepted_count);
    stats_.total_steps           += 1;

    // Exponential moving average of acceptance rate.
    if (stats_.total_steps == 1) {
        stats_.avg_acceptance_rate = result.acceptance_rate;
    } else {
        stats_.avg_acceptance_rate =
            0.95 * stats_.avg_acceptance_rate +
            0.05 * result.acceptance_rate;
    }

    return result;
}

std::pair<MultiTokenOutcome, SpeculativeDecoder::VerifyResult>
SpeculativeDecoder::verifyAndCommit(
    IDraftGenerationSession& draft_session,
    ITargetVerificationSession& target_session,
    size_t proposal_count) {
    auto proposal = draft_session.propose(proposal_count);
    if (!proposal.outcome.ok()) {
        return {compensate(std::move(proposal.outcome),
                           draft_session, target_session), {}};
    }
    auto target = target_session.evaluate(proposal.tokens);
    if (!target.outcome.ok()) {
        return {compensate(std::move(target.outcome),
                           draft_session, target_session), {}};
    }
    if (proposal.tokens.empty() && proposal_count != 0) {
        return {compensate(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Draft backend returned no proposals"},
                    draft_session, target_session), {}};
    }
    if (proposal.tokens.size() > proposal_count ||
        proposal.distributions.size() != proposal.tokens.size() ||
        proposal.vocabulary_size == 0 ||
        proposal.tokenizer_fingerprint.empty() ||
        proposal.vocabulary_size != target.vocabulary_size ||
        proposal.tokenizer_fingerprint != target.tokenizer_fingerprint ||
        target.distributions.size() != proposal.tokens.size() + 1) {
        return {compensate(
                    {MultiTokenStatus::INVALID_ARGUMENT,
                     "Draft and target tokenizer/vocabulary distributions are incompatible"},
                    draft_session, target_session), {}};
    }

    VerifyResult verified;
    try {
        verified = verify(
            proposal.tokens, proposal.distributions, target.distributions);
    } catch (const std::invalid_argument& error) {
        return {compensate({MultiTokenStatus::INVALID_ARGUMENT, error.what()},
                           draft_session, target_session), {}};
    } catch (const std::exception& error) {
        return {compensate({MultiTokenStatus::BACKEND_ERROR, error.what()},
                           draft_session, target_session), {}};
    }

    if (verified.bonus_token < 0) {
        return {compensate(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Exact verifier did not produce a correction or bonus token"},
                    draft_session, target_session), {}};
    }

    const MultiTokenCommit commit{
        verified.num_accepted, verified.bonus_token};
    auto target_commit = target_session.commit(commit);
    if (!target_commit.ok()) {
        return {compensate(std::move(target_commit),
                           draft_session, target_session), {}};
    }
    if (target_commit.committed_token_ids.size() >
        proposal.tokens.size() + 1) {
        return {compensate(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Target backend committed more tokens than the verified proposal"},
                    draft_session, target_session), {}};
    }
    auto draft_commit = draft_session.commit(commit);
    if (!draft_commit.ok()) {
        return {compensate(std::move(draft_commit),
                           draft_session, target_session), {}};
    }
    return {std::move(target_commit), std::move(verified)};
}

// ═══════════════════════════════════════════════════════════
// Statistics
// ═══════════════════════════════════════════════════════════

SpeculativeDecoder::Statistics SpeculativeDecoder::getStatistics() const {
    /**
     * @brief Lk.
     * @param[in] verify_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(verify_mutex_);
    return stats_;
}

/**
 * @brief Reset Statistics.
 * @details Calls: lk().
 */
void SpeculativeDecoder::resetStatistics() {
    std::lock_guard<std::mutex> lk(verify_mutex_);
    stats_ = Statistics{};
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Static helpers ═══════════════════════════════════════════════════════════
 * @param[in] logits Input parameter.
 * @return Return value.
 * @details Calls: empty(), std::max_element(), begin(), end(), probs(), size(), std::exp().
 */

std::vector<float> SpeculativeDecoder::softmax(const std::vector<float>& logits) {
    if (logits.empty()) return {};

    // Numerically stable softmax: subtract max before exp.
    const float max_val = *std::max_element(logits.begin(), logits.end());

    std::vector<float> probs(logits.size());
    float sum = 0.0f;
    for (size_t i = 0; i < logits.size(); ++i) {
        probs[i] = std::exp(logits[i] - max_val);
        sum += probs[i];
    }
    if (sum > 0.0f) {
        for (float& p : probs) {
          p /= sum;
        }
    }
    return probs;
}

/**
 * @brief Adjusted Distribution.
 * @param[in] target_probs Input parameter.
 * @param[in] draft_probs Input parameter.
 * @return Return value.
 * @details Calls: size(), adjusted(), std::max(), std::fill(), begin(), end().
 */
std::vector<float> SpeculativeDecoder::adjustedDistribution(
    const std::vector<float>& target_probs,
    const std::vector<float>& draft_probs
) {
    if (target_probs.size() != draft_probs.size() ||
        target_probs.empty()) {
        throw std::invalid_argument(
            "target and draft distributions must have equal non-zero vocabulary size");
    }
    const size_t n = target_probs.size();
    std::vector<float> adjusted(n);

    float sum = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float dp = draft_probs[i];
        adjusted[i] = std::max(0.0f, target_probs[i] - dp);
        sum += adjusted[i];
    }

    // Renormalise.
    if (sum > 0.0f) {
        for (float& v : adjusted) {
          v /= sum;
        }
    } else {
        throw std::runtime_error(
            "Cannot normalize an exact correction distribution with zero mass");
    }

    return adjusted;
}

/**
 * @brief Sample Token.
 * @param[in] probs Input parameter.
 * @param[in,out] rng Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), uniform(), size().
 */
int SpeculativeDecoder::sampleToken(
    const std::vector<float>& probs,
    std::mt19937&              rng
) {
    if (probs.empty()) {
      return -1;
    }

    std::uniform_real_distribution<float> uniform(0.0f, 1.0f);
    const float r = uniform(rng);

    float cumulative = 0.0f;
    for (size_t i = 0; i < probs.size(); ++i) {
        cumulative += probs[i];
        if (r < cumulative) {
            return static_cast<int>(i);
        }
    }
    // Fallback: return last token (handles floating-point rounding).
    return static_cast<int>(probs.size() - 1);
}

} // namespace llm
} // namespace themis
