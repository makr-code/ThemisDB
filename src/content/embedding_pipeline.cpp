/** @file embedding_pipeline.cpp @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata. @author makr-code @version 0.0.1 @date 2026-09-18 21:43:08 @note Maturity: 🟢 PRODUCTION-READY @note Score: 100/100 @note Lines: 145 @note Module Context: src/content @note Ownership Scope: production-code @note Primary Symbols: config_ @note PR History (last 5): #5950 [CP-1] Content Module Batch... (2026-08-15) | #3619 fix(content): build system ... (2026-03-12) | #3167 fix(content): add content_m... (2026-03-12) @note Governance: BranchModel=develop-first; CanonicalBranches=develop,community,military @note Release Context: GateModel=WaveA→B→C→D on develop @note Status: Production Ready @note Generator: .github/scripts/code_maturity_header_writer.py @note This block is auto-generated and will be overwritten. */

#include "content/embedding_pipeline.h"
#include "content/content_metrics.h"
#include "themis/llm/llm_factory.h"

#include <future>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <exception>
#include <stdexcept>

namespace themis {
namespace content {

// ─────────────────────────────────────────────────────────────────────────────
// Construction
// ─────────────────────────────────────────────────────────────────────────────

EmbeddingPipeline::EmbeddingPipeline(const EmbeddingPipelineConfig& config)
    : config_(config)
{
    // Clamp batch_size to the [1, 32] range documented in FUTURE_ENHANCEMENTS.
    if (config_.batch_size < 1) {
      config_.batch_size = 1;
    }
    if (config_.batch_size > 32) {
      config_.batch_size = 32;
    }

    // Minimum meaningful timeout is 100 ms.
    if (config_.timeout_ms < 100) {
      config_.timeout_ms = 100;
    }

    if (config_.embedding_dim > 0) {
        embedding_dim_.store(config_.embedding_dim);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Private helpers
// ─────────────────────────────────────────────────────────────────────────────

void EmbeddingPipeline::notifyFailure() const
{
    failure_count_.fetch_add(1, std::memory_order_relaxed);
    if (config_.metrics) {
        config_.metrics->recordEmbeddingFailure();
    }
}

/**
 * @brief Embed With Timeout.
 * @param[in] text Input parameter.
 * @return Return value.
 */
std::vector<float> EmbeddingPipeline::embedWithTimeout(const std::string& text)
{
    if (text.empty()) {
        return {};
    }

    // Launch the embed call on a detached future so we can enforce a deadline.
    auto future = std::async(std::launch::async, [text]() -> std::vector<float> {
        const auto provider = themis::llm::createEmbeddedLLM();
        return provider ? provider->embed(text) : std::vector<float>{};
    });

    auto status = future.wait_for(std::chrono::milliseconds(config_.timeout_ms));
    if (status != std::future_status::ready) {
        // Timeout – count failure; the future destructor blocks until the
        // thread finishes (bounded by the OS scheduler).
        notifyFailure();
        return {};
    }

    try {
        auto embedding = future.get();
        if (embedding.empty()) {
            notifyFailure();
            return {};
        }

        // Record dimension on first successful call.
        int dim = embedding.size();
        int expected = embedding_dim_.load(std::memory_order_relaxed);
        if (expected == 0) {
            embedding_dim_.store(dim, std::memory_order_relaxed);
        }

        return embedding;
    } catch (...) {
        notifyFailure();
        return {};
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Public API
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Generate Embedding.
 * @param[in] text Input parameter.
 * @return Return value.
 */
std::vector<float> EmbeddingPipeline::generateEmbedding(const std::string& text)
{
    if (!isEnabled()) {
        return {};
    }
    return embedWithTimeout(text);
}

/**
 * @brief Generate Embedding Batch.
 * @param[in] texts Input parameter.
 * @return Return value.
 */
std::vector<std::vector<float>> EmbeddingPipeline::generateEmbeddingBatch(
    const std::vector<std::string>& texts)
{
    std::vector<std::vector<float>> results(texts.size());

    if (!isEnabled() || texts.empty()) {
        return results;
    }

    // Process in sub-batches of at most config_.batch_size to amortise model
    // overhead while staying within the documented batch_size ≤ 32 constraint.
    const int batch = config_.batch_size;
    for (size_t start = 0; start < texts.size(); start += static_cast<size_t>(batch)) {
        size_t end = std::min(start + static_cast<size_t>(batch), texts.size());
        for (size_t i = start; i < end; ++i) {
            results[i] = embedWithTimeout(texts[i]);
        }
    }

    return results;
}

} // namespace content
} // namespace themis

