// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

/**
 * @file performance_api_contract.h
 * @brief Frozen API contract for the ThemisDB performance module.
 * @version 1.0.0
 *
 * @section purpose Purpose
 * This header documents the binding contracts for the performance module:
 * measurement, cache statistics, cost validation, and bounded bottleneck
 * classification. The other public performance interfaces retain their own
 * header-specific result and failure contracts. Names in a module plan are not
 * made callable by this header.
 *
 * @section contracts API Contracts
 *
 * ### Implemented shared helpers
 * - `cacheHitRatePercent()` explicitly reports unavailable statistics when no
 *   lookup samples exist; an absent observation is not a successful zero.
 * - `validateCostEstimate()` rejects negative, NaN, and infinite values while
 *   accepting zero.
 * - `classifyBottleneck()` accepts caller-supplied thresholds and marks missing
 *   or invalid evidence as degraded. It does not invent a release target.
 *
 * ### Reserved error vocabulary
 * `PerfError` is a stable vocabulary for future and module-specific callers.
 * It does not establish that a query compiler, resource pool, or load balancer
 * implementation currently emits every value.
 *
 * @section error_taxonomy Error Taxonomy
 * | Code                      | Meaning                                      |
 * |---------------------------|----------------------------------------------|
 * | PERF_COMPILE_TIMEOUT      | Query compilation exceeded budget            |
 * | PERF_CACHE_EVICTION_FULL  | Cache eviction cannot free space             |
 * | PERF_POOL_EXHAUSTED       | Resource pool exhausted; timeout reached     |
 * | PERF_COST_MODEL_INVALID   | Cost model input out of valid range          |
 * | PERF_NO_HEALTHY_NODE      | Load balancer: no healthy node available     |
 * | PERF_PLAN_STALE           | Cached plan invalidated; recompilation needed|
 * | PERF_STATS_UNAVAILABLE    | Performance statistics not yet collected     |
 *
 * @section threading Threading Guarantees
 * - The header-only helpers are pure and thread-safe.
 * - Threading and lifetime guarantees for concrete implementations remain in
 *   their respective public headers.
 *
 * @section contract_freeze Contract Freeze
 * The numeric `PerfError` values and shared value types are frozen for
 * ThemisDB v2.x. Breaking changes require a major-version bump and a
 * deprecation notice in CHANGELOG.md. Helper behavior added for v2.5+ is
 * validated as a shared contract in the focused performance tests.
 *
 * @see src/performance/ROADMAP.md — Phase 1 / Phase 5 gates
 * @see benchmarks/performance/bench_performance_release_gates.cpp
 * @see tests/performance/test_performance_contract_hardening_focused.cpp
 */

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace themis::performance {

/// @brief Error codes for the performance module.
enum class PerfError : int32_t {
    kCompileTimeout    = 7100, ///< Query compilation exceeded budget
    kCacheEvictionFull = 7101, ///< Cache eviction cannot free space
    kPoolExhausted     = 7102, ///< Resource pool exhausted
    kCostModelInvalid  = 7103, ///< Cost model input invalid
    kNoHealthyNode     = 7104, ///< No healthy load-balancer target
    kPlanStale         = 7105, ///< Cached plan has been invalidated
    kStatsUnavailable  = 7106, ///< Statistics not yet collected
};

/// @brief Resource pool acquisition result.
struct PoolAcquireResult {
    bool     acquired{false};  ///< true if resource was obtained
    PerfError error{PerfError::kPoolExhausted}; ///< error if !acquired
};

/// @brief Cache statistics snapshot.
struct CacheStats {
    uint64_t hits{0};
    uint64_t misses{0};
    uint64_t evictions{0};
    double   hitRatePercent{0.0}; ///< [0, 100]
};

/// @brief Query cost estimate (non-negative).
using CostEstimate = double;

/// @brief Computed cache hit-rate value with explicit availability semantics.
struct CacheHitRateResult {
    double valuePercent{0.0}; ///< Computed percentage in [0, 100] when available.
    bool available{false};   ///< False when the hit/miss sample count is zero.
};

/**
 * @brief Compute a bounded cache hit rate without treating absent data as a hit.
 * @param hits Number of successful cache lookups.
 * @param misses Number of unsuccessful cache lookups.
 * @return A result marked available exactly when at least one lookup exists.
 * @note Overflow is avoided by evaluating the sum in extended precision.
 */
[[nodiscard]] inline CacheHitRateResult cacheHitRatePercent(
    uint64_t hits,
    uint64_t misses) noexcept {
    const long double total = static_cast<long double>(hits)
                            + static_cast<long double>(misses);
    if (total == 0.0L) {
        return {};
    }

    return {
        static_cast<double>(
            100.0L * static_cast<long double>(hits) / total),
        true,
    };
}

/**
 * @brief Validate a cost estimate before it is used for plan comparison.
 * @param estimate Candidate estimate. Zero is valid.
 * @return std::nullopt for a finite non-negative value, otherwise
 *         PerfError::kCostModelInvalid.
 */
[[nodiscard]] inline std::optional<PerfError> validateCostEstimate(
    CostEstimate estimate) noexcept {
    if (!std::isfinite(estimate) || estimate < 0.0) {
        return PerfError::kCostModelInvalid;
    }
    return std::nullopt;
}

/// @brief Bottleneck classes that can be derived from bounded runtime signals.
enum class BottleneckKind {
    kNone,
    kCacheMissBound,
    kPoolSaturation,
    kTailLatency,
    kInsufficientData,
    kInvalidConfiguration,
};

/// @brief Explicit threshold inputs for bottleneck classification.
struct BottleneckThresholds {
    double cacheMissRatePercent{0.0};  ///< Maximum acceptable cache miss rate.
    double poolWaitRatePercent{0.0};   ///< Maximum acceptable pool wait rate.
    double tailAmplificationRatio{0.0}; ///< Maximum acceptable p99/p95 ratio.
};

/// @brief Optional measured signals; an unavailable channel remains degraded.
struct BottleneckSignals {
    std::optional<double> cacheMissRatePercent; ///< Missing means unobserved.
    std::optional<double> poolWaitRatePercent;  ///< Missing means unobserved.
    std::optional<double> p95LatencyUs;         ///< Requires a matching p99.
    std::optional<double> p99LatencyUs;         ///< Requires a matching p95.
};

/// @brief A classification result and whether operation is degraded.
struct BottleneckAssessment {
    BottleneckKind kind{BottleneckKind::kInsufficientData}; ///< Classification.
    bool degraded{true}; ///< True for a bottleneck, invalid, or partial state.
};

/**
 * @brief Classify a bounded set of measured signals without inventing a target.
 * @param signals Optional cache, pool, and tail-latency measurements.
 * @param thresholds Caller-supplied release thresholds; percentage thresholds
 *        must be in [0, 100], and tail amplification must be finite and >= 1.
 * @return kInvalidConfiguration for invalid thresholds, kInsufficientData when
 *         no complete channel exists, otherwise the first applicable class in
 *         cache, pool, then tail-latency priority. Equality with a threshold
 *         is not a regression.
 * @note This classifier has no retries or unbounded fallback behavior. Missing
 *       evidence is explicitly degraded and never reported as success.
 */
[[nodiscard]] inline BottleneckAssessment classifyBottleneck(
    const BottleneckSignals& signals,
    const BottleneckThresholds& thresholds) noexcept {
    const bool invalid_threshold =
        !std::isfinite(thresholds.cacheMissRatePercent)
        || thresholds.cacheMissRatePercent < 0.0
        || thresholds.cacheMissRatePercent > 100.0
        || !std::isfinite(thresholds.poolWaitRatePercent)
        || thresholds.poolWaitRatePercent < 0.0
        || thresholds.poolWaitRatePercent > 100.0
        || !std::isfinite(thresholds.tailAmplificationRatio)
        || thresholds.tailAmplificationRatio < 1.0;
    if (invalid_threshold) {
        return {BottleneckKind::kInvalidConfiguration, true};
    }

    const bool partial_tail =
        signals.p95LatencyUs.has_value() != signals.p99LatencyUs.has_value();
    const bool invalid_cache =
        signals.cacheMissRatePercent
        && (!std::isfinite(*signals.cacheMissRatePercent)
            || *signals.cacheMissRatePercent < 0.0
            || *signals.cacheMissRatePercent > 100.0);
    const bool invalid_pool =
        signals.poolWaitRatePercent
        && (!std::isfinite(*signals.poolWaitRatePercent)
            || *signals.poolWaitRatePercent < 0.0
            || *signals.poolWaitRatePercent > 100.0);
    const bool invalid_tail =
        signals.p95LatencyUs
        && signals.p99LatencyUs
        && (!std::isfinite(*signals.p95LatencyUs)
            || !std::isfinite(*signals.p99LatencyUs)
            || *signals.p95LatencyUs <= 0.0
            || *signals.p99LatencyUs < 0.0
            || *signals.p99LatencyUs < *signals.p95LatencyUs);
    if (invalid_cache || invalid_pool || invalid_tail) {
        return {BottleneckKind::kInvalidConfiguration, true};
    }
    if (partial_tail) {
        return {BottleneckKind::kInsufficientData, true};
    }

    bool has_complete_signal = false;
    if (signals.cacheMissRatePercent) {
        has_complete_signal = true;
        if (*signals.cacheMissRatePercent > thresholds.cacheMissRatePercent) {
            return {BottleneckKind::kCacheMissBound, true};
        }
    }
    if (signals.poolWaitRatePercent) {
        has_complete_signal = true;
        if (*signals.poolWaitRatePercent > thresholds.poolWaitRatePercent) {
            return {BottleneckKind::kPoolSaturation, true};
        }
    }
    if (signals.p95LatencyUs && signals.p99LatencyUs) {
        has_complete_signal = true;
        const double ratio = *signals.p99LatencyUs / *signals.p95LatencyUs;
        if (ratio > thresholds.tailAmplificationRatio) {
            return {BottleneckKind::kTailLatency, true};
        }
    }

    return has_complete_signal
        ? BottleneckAssessment{BottleneckKind::kNone, false}
        : BottleneckAssessment{BottleneckKind::kInsufficientData, true};
}

} // namespace themis::performance
