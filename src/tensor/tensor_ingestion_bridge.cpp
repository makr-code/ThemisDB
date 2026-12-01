/**
 * @file tensor_ingestion_bridge.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/*
 * ThemisDB — TensorIngestionBridge implementation
 *
 * Bridges ingestion::ITensorDecompositionBackend to
 * storage::TensorTrainDecomposer::decompose().
 *
 * This file is the ONLY place in the codebase where the ingestion pipeline
 * and the tensor/storage modules are coupled.
 * See include/tensor/tensor_ingestion_bridge.h for the full design rationale.
 */

#include "tensor/tensor_ingestion_bridge.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace themis {
namespace tensor {

// ============================================================================
// Constructor
// ============================================================================

TensorIngestionBridge::TensorIngestionBridge(double      default_epsilon,
                                             std::size_t default_max_rank,
                                             double      default_min_kappa)
    : decomposer_()
    , default_epsilon_(default_epsilon)
    , default_max_rank_(default_max_rank)
    , default_min_kappa_(default_min_kappa)
    , pending_decompositions_(0)
{}

// Concurrent workload hardening constants
namespace {
constexpr size_t kMaxConcurrentDecompositions = 16;
}

// ============================================================================
// inferModeShape — balanced 2D factorisation
// ============================================================================

/**
 * @brief Infer Mode Shape.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Calls: std::sqrt().
 */
std::vector<std::size_t> TensorIngestionBridge::inferModeShape(std::size_t n) {
    // Find the largest factor ≤ √n so that the two factors are balanced.
    // This gives a 2D tensor that is as square as possible.
    std::size_t best_rows = 1;
    std::size_t sq        = static_cast<std::size_t>(std::sqrt(static_cast<double>(n)));
    for (std::size_t r = sq; r >= 1; --r) {
        if (n % r == 0) {
            best_rows = r;
            break;
        }
    }
    std::size_t best_cols = n / best_rows;
    return {best_rows, best_cols};
}

// ============================================================================
// shouldDecompose — κ-gate
// ============================================================================

bool TensorIngestionBridge::shouldDecompose(const std::vector<float>& embedding,
                                             double min_kappa) const {
    if (embedding.empty()) {
        return false;
    }

    // For very small embeddings the decomposition never compresses.
    if (embedding.size() < 4) {
        return false;
    }

    // Pilot sample: keep the budget high enough to preserve low-rank structure
    // in the common large-embedding workloads while still bounding the probe cost.
    // For dimension > 4096 we use a deterministic stratified sample instead of an
    // overly aggressive global Rademacher projection, which can flatten strong
    // low-rank patterns (e.g. rank-1 matrices) and cause false κ-gate skips.
    constexpr std::size_t kPilotMaxDim = 4096;
    std::vector<float> pilot;
    std::vector<std::size_t> pilot_shape;

    if (embedding.size() <= kPilotMaxDim) {
        pilot       = embedding;
        pilot_shape = inferModeShape(embedding.size());
    } else {
        pilot.resize(kPilotMaxDim);
        const std::size_t stride = embedding.size() / kPilotMaxDim;
        for (std::size_t j = 0; j < kPilotMaxDim; ++j) {
            const std::size_t base_index = std::min<std::size_t>(
                (j * embedding.size()) / kPilotMaxDim, embedding.size() - 1);
            const std::size_t window_start = std::min<std::size_t>(base_index, embedding.size() - 1);
            const std::size_t window_end   = std::min<std::size_t>(window_start + stride + 1, embedding.size());

            float window_sum = 0.0f;
            for (std::size_t i = window_start; i < window_end; ++i) {
                window_sum += embedding[i];
            }
            const float window_mean = (window_end > window_start)
                ? (window_sum / static_cast<float>(window_end - window_start))
                : embedding[base_index];
            pilot[j] = embedding[base_index] * 0.5f + window_mean * 0.5f;
        }
        pilot_shape = inferModeShape(kPilotMaxDim);
    }

    // Coarse pilot tolerance: 5× looser than production epsilon.
    // Use atomically-loaded default_epsilon_ for thread-safe config access
    const double effective_eps = default_epsilon_.load(std::memory_order_acquire);
    storage::TensorTrainConfig pilot_cfg;
    pilot_cfg.eps      = std::max(effective_eps * 5.0, 0.05);
    pilot_cfg.max_rank = 0; // no cap for pilot

    try {
        auto [train, stats] = decomposer_.decompose(pilot, pilot_shape, pilot_cfg);
        // κ = dense_elements / tt_parameters
        double kappa = stats.compression_ratio;
        if (kappa < min_kappa) {
            kappa_skip_count_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        spdlog::warn("[TensorIngestionBridge] shouldDecompose pilot failed: {}", e.what());
        return false;
    }
}

// ============================================================================
// decompose — main decomposition path
// ============================================================================

/**
 * @brief Decompose.
 * @param[in] embedding Input parameter.
 * @param[in] chunk_id Identifier of the chunk.
 * @param[in] source_file_id Identifier of the source file.
 * @param[in] epsilon Input parameter.
 * @param[in] max_rank Input parameter.
 * @return Return value.
 */
ingestion::TensorCoreRecord TensorIngestionBridge::decompose(
    const std::vector<float>& embedding,
    const std::string&        chunk_id,
    const std::string&        source_file_id,
    double                    epsilon,
    std::size_t               max_rank)
{
    decompose_count_.fetch_add(1, std::memory_order_relaxed);

    // Bound both active work and admission retries. Saturated callers fail
    // explicitly instead of spinning indefinitely behind slow decompositions.
    bool acquired = false;
    for (std::size_t attempt = 0; attempt < 4 && !acquired; ++attempt) {
        auto pending = pending_decompositions_.load(std::memory_order_acquire);
        if (pending >= kMaxConcurrentDecompositions) {
            break;
        }
        acquired = pending_decompositions_.compare_exchange_strong(
            pending, pending + 1, std::memory_order_acq_rel);
    }

    ingestion::TensorCoreRecord rec;
    rec.chunk_id       = chunk_id;
    rec.source_file_id = source_file_id;
    if (!acquired) {
        rec.metadata["tt_failure"] = "concurrency_limit_reached";
        spdlog::warn(
            "[TensorIngestionBridge] decompose rejected for chunk_id='{}': "
            "concurrency limit {} reached",
            chunk_id, kMaxConcurrentDecompositions);
        return rec;
    }
    auto peak = peak_pending_decompositions_.load(std::memory_order_relaxed);
    const auto active = pending_decompositions_.load(std::memory_order_relaxed);
    for (std::size_t attempt = 0;
         attempt < 4 && peak < active;
         ++attempt) {
        if (peak_pending_decompositions_.compare_exchange_weak(
                peak, active, std::memory_order_relaxed)) {
            break;
        }
    }

    struct DecomposeGuard {
        std::atomic<size_t>& op_count;
        ~DecomposeGuard() { op_count.fetch_sub(1, std::memory_order_release); }
    } decompose_guard{pending_decompositions_};

    if (embedding.empty()) {
        spdlog::warn("[TensorIngestionBridge] decompose called with empty embedding "
                     "for chunk_id='{}'", chunk_id);
        rec.metadata["tt_failure"] = "empty_embedding";
        return rec;
    }

    // Resolve effective configuration: per-call args override defaults.
    // Use atomically-loaded config values for thread-safe access
    const double      eff_eps      = (epsilon  > 0.0) ? epsilon  : default_epsilon_.load(std::memory_order_acquire);
    const std::size_t eff_max_rank = (max_rank > 0)   ? max_rank : default_max_rank_.load(std::memory_order_acquire);

    const auto mode_shape = inferModeShape(embedding.size());

    storage::TensorTrainConfig cfg;
    cfg.eps      = eff_eps;
    cfg.max_rank = eff_max_rank;

    try {
        auto [train, stats] = decomposer_.decompose(embedding, mode_shape, cfg);

        // Populate record from decomposition results
        rec.order              = train.order();
        rec.max_rank           = stats.max_rank;
        rec.compression_ratio  = stats.compression_ratio;
        rec.achieved_eps       = stats.achieved_eps;
        rec.serialized_train   = train.serialize();

        // Provenance metadata (FITKO / regulated-industry requirement)
        rec.metadata["tt_epsilon"]         = std::to_string(eff_eps);
        rec.metadata["tt_max_rank_cap"]    = std::to_string(eff_max_rank);
        rec.metadata["tt_order"]           = std::to_string(rec.order);
        rec.metadata["tt_achieved_rank"]   = std::to_string(rec.max_rank);
        rec.metadata["tt_compression"]     = std::to_string(rec.compression_ratio);
        rec.metadata["tt_achieved_eps"]    = std::to_string(rec.achieved_eps);
        rec.metadata["tt_dim_original"]    = std::to_string(embedding.size());
        rec.metadata["tt_mode_shape"]      =
            std::to_string(mode_shape[0]) + "x" + std::to_string(mode_shape[1]);

        spdlog::debug("[TensorIngestionBridge] decompose chunk='{}' "
                      "dim={} → κ={:.2f} ε={:.4f} rank={}",
                      chunk_id,embedding.size(),
                      rec.compression_ratio, rec.achieved_eps, rec.max_rank);

    } catch (const std::exception& e) {
        spdlog::error("[TensorIngestionBridge] decompose() failed for "
                      "chunk_id='{}': {}", chunk_id, e.what());
        rec.serialized_train.clear();
        rec.metadata["tt_failure"] = e.what();
    }

    return rec;
}

// ============================================================================
// description
// ============================================================================

std::string TensorIngestionBridge::description() const {
    // Atomically read config values for thread-safe serialization
    const double eps = default_epsilon_.load(std::memory_order_relaxed);
    const std::size_t rank = default_max_rank_.load(std::memory_order_relaxed);
    const double kappa = default_min_kappa_.load(std::memory_order_relaxed);
    
    return "TensorIngestionBridge → TensorTrainDecomposer "
           "(ε=" + std::to_string(eps) +
           ", max_rank=" + std::to_string(rank) +
           ", κ≥" + std::to_string(kappa) + ")";
}

} // namespace tensor
} // namespace themis
