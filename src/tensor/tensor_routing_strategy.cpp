/**
 * @file tensor_routing_strategy.cpp
 * @brief Routing and prioritization strategy implementations.
 */

#include "tensor/tensor_routing_strategy.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <string_view>
#include <unordered_map>

namespace themis {
namespace tensor {

// ============================================================================
// Helper: Parse ISO-8601 timestamp and compute freshness decay
// ============================================================================

/**
 * @brief Parse a UTC ISO-8601 timestamp and return seconds since Unix epoch.
 * 
 * Supports `YYYY-MM-DDTHH:MM:SSZ` and fractional seconds. Invalid dates,
 * times, suffixes, and incomplete fractions are rejected.
 * 
 * @param iso_timestamp ISO-8601 timestamp string
 * @return Time as seconds since Unix epoch, or 0 if parsing fails
 */
static double parseISO8601(const std::string& iso_timestamp) noexcept {
    const std::string_view timestamp(iso_timestamp);
    if (timestamp.size() < 20 ||
        timestamp[4] != '-' || timestamp[7] != '-' ||
        timestamp[10] != 'T' || timestamp[13] != ':' ||
        timestamp[16] != ':') {
        return 0.0;
    }

    const auto parse_digits = [&timestamp](std::size_t offset,
                                          std::size_t count,
                                          int& value) noexcept {
        value = 0;
        if (offset + count > timestamp.size()) {
            return false;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const char digit = timestamp[offset + i];
            if (digit < '0' || digit > '9') {
                return false;
            }
            value = value * 10 + (digit - '0');
        }
        return true;
    };

    int year_value = 0;
    int month_value = 0;
    int day_value = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (!parse_digits(0, 4, year_value) ||
        !parse_digits(5, 2, month_value) ||
        !parse_digits(8, 2, day_value) ||
        !parse_digits(11, 2, hour) ||
        !parse_digits(14, 2, minute) ||
        !parse_digits(17, 2, second) ||
        year_value == 0 || hour > 23 || minute > 59 || second > 59) {
        return 0.0;
    }

    const std::chrono::year_month_day date{
        std::chrono::year{year_value},
        std::chrono::month{static_cast<unsigned>(month_value)},
        std::chrono::day{static_cast<unsigned>(day_value)}};
    if (!date.ok()) {
        return 0.0;
    }

    std::size_t suffix = 19;
    double fractional_seconds = 0.0;
    if (timestamp[suffix] == '.') {
        ++suffix;
        if (suffix == timestamp.size() || timestamp[suffix] == 'Z') {
            return 0.0;
        }
        double place_value = 0.1;
        while (suffix < timestamp.size() && timestamp[suffix] != 'Z') {
            const char digit = timestamp[suffix++];
            if (digit < '0' || digit > '9') {
                return 0.0;
            }
            fractional_seconds += static_cast<double>(digit - '0') * place_value;
            place_value *= 0.1;
        }
    }
    if (suffix != timestamp.size() - 1 || timestamp[suffix] != 'Z') {
        return 0.0;
    }

    const auto days_since_epoch =
        std::chrono::sys_days{date}.time_since_epoch();
    return std::chrono::duration<double>(days_since_epoch).count() +
           static_cast<double>(hour * 3600 + minute * 60 + second) +
           fractional_seconds;
}

/**
 * @brief Compute freshness score based on age of tensor (0.0=stale, 1.0=fresh).
 * 
 * Freshness decay model:
 * - Younger than 1 hour: freshness = 1.0
 * - 1 to 24 hours: linear decay from 1.0 to 0.5
 * - 24+ hours: linear decay from 0.5 to 0.0 over next 24 hours
 * - Older than 48 hours: freshness = 0.0
 * 
 * @param created_at_timestamp Creation time in seconds since epoch
 * @return Freshness score in [0.0, 1.0]
 */
static float computeFreshnessDecay(double created_at_timestamp) noexcept {
    if (created_at_timestamp <= 0.0) {
        return 0.0f;  // Invalid timestamp
    }
    
    const auto now = std::chrono::system_clock::now();
    const double now_timestamp =
        std::chrono::duration<double>(now.time_since_epoch()).count();
    const double age_seconds = now_timestamp - created_at_timestamp;
    
    if (age_seconds < 0.0) {
        return 0.0f;  // Future timestamp (invalid)
    }
    
    constexpr double ONE_HOUR_SECONDS = 3600.0;
    constexpr double ONE_DAY_SECONDS = 86400.0;
    constexpr double TWO_DAYS_SECONDS = 172800.0;
    
    if (age_seconds < ONE_HOUR_SECONDS) {
        // Very fresh: < 1 hour
        return 1.0f;
    } else if (age_seconds < ONE_DAY_SECONDS) {
        // Moderately fresh: 1-24 hours, linear decay from 1.0 to 0.5
        double fraction = (age_seconds - ONE_HOUR_SECONDS) / (ONE_DAY_SECONDS - ONE_HOUR_SECONDS);
        return 1.0f - (0.5f * static_cast<float>(fraction));
    } else if (age_seconds < TWO_DAYS_SECONDS) {
        // Becoming stale: 24-48 hours, linear decay from 0.5 to 0.0
        double fraction = (age_seconds - ONE_DAY_SECONDS) / (TWO_DAYS_SECONDS - ONE_DAY_SECONDS);
        return 0.5f * (1.0f - static_cast<float>(fraction));
    } else {
        // Very stale: > 48 hours
        return 0.0f;
    }
}

// ============================================================================
// SimilarityBasedPrioritization implementation
// ============================================================================

std::string SimilarityBasedPrioritization::name() const noexcept {
    return "SIMILARITY_BASED";
}

std::vector<float> SimilarityBasedPrioritization::prioritize(
    const std::vector<const BaseTensorSummary*>& summaries) const {

    std::vector<float> priorities = {};

    priorities.reserve(summaries.size());

    for (const auto* summary : summaries) {
        if (!summary) {
            priorities.push_back(0.0f);
            continue;
        }

        float score = (summary->similarity_score * similarity_weight) +
                     (summary->confidence * confidence_weight);
        priorities.push_back(std::clamp(score, 0.0f, 1.0f));
    }

    return priorities;
}

bool SimilarityBasedPrioritization::sort(
    std::vector<BaseTensorSummary>& summaries) const {

    std::sort(summaries.begin(), summaries.end(),
              [this](const BaseTensorSummary& a, const BaseTensorSummary& b) {
                  float score_a = (a.similarity_score * similarity_weight) +
                                 (a.confidence * confidence_weight);
                  float score_b = (b.similarity_score * similarity_weight) +
                                 (b.confidence * confidence_weight);
                  return score_a > score_b;
              });

    return true;
}

// ============================================================================
// RankBasedPrioritization implementation
// ============================================================================

std::string RankBasedPrioritization::name() const noexcept {
    return "RANK_BASED";
}

std::vector<float> RankBasedPrioritization::prioritize(
    const std::vector<const BaseTensorSummary*>& summaries) const {

    std::vector<float> priorities = {};

    priorities.reserve(summaries.size());

    for (const auto* summary : summaries) {
        if (!summary) {
            priorities.push_back(0.0f);
            continue;
        }

        // Compute freshness score (0.0 if very old, 1.0 if very recent)
        double created_at_timestamp = parseISO8601(summary->created_at);
        float freshness = computeFreshnessDecay(created_at_timestamp);
        
        float score = (summary->similarity_score * rank_weight) +
                     (freshness * freshness_weight);
        priorities.push_back(std::clamp(score, 0.0f, 1.0f));
    }

    return priorities;
}

bool RankBasedPrioritization::sort(
    std::vector<BaseTensorSummary>& summaries) const {

    std::sort(summaries.begin(), summaries.end(),
              [this](const BaseTensorSummary& a, const BaseTensorSummary& b) {
                  // Compute age-based freshness from timestamp
                  double created_at_a = parseISO8601(a.created_at);
                  double created_at_b = parseISO8601(b.created_at);
                  float freshness_a = computeFreshnessDecay(created_at_a);
                  float freshness_b = computeFreshnessDecay(created_at_b);
                  
                  float score_a = (a.similarity_score * rank_weight) +
                                 (freshness_a * freshness_weight);
                  float score_b = (b.similarity_score * rank_weight) +
                                 (freshness_b * freshness_weight);
                  return score_a > score_b;
              });

    return true;
}

// ============================================================================
// CostBasedPrioritization implementation
// ============================================================================

std::string CostBasedPrioritization::name() const noexcept {
    return "COST_BASED";
}

std::vector<float> CostBasedPrioritization::prioritize(
    const std::vector<const BaseTensorSummary*>& summaries) const {

    std::vector<float> priorities = {};

    priorities.reserve(summaries.size());

    for (const auto* summary : summaries) {
        if (!summary) {
            priorities.push_back(0.0f);
            continue;
        }

        // Efficiency is inverse of expected cost
        float efficiency = 1.0f / std::max(0.001f, summary->compression_info.compression_ratio);
        
        float score = (summary->similarity_score * quality_weight) +
                     (efficiency * efficiency_weight);
        priorities.push_back(std::clamp(score, 0.0f, 1.0f));
    }

    return priorities;
}

bool CostBasedPrioritization::sort(
    std::vector<BaseTensorSummary>& summaries) const {

    std::sort(summaries.begin(), summaries.end(),
              [this](const BaseTensorSummary& a, const BaseTensorSummary& b) {
                  float eff_a = 1.0f / std::max(0.001f, a.compression_info.compression_ratio);
                  float eff_b = 1.0f / std::max(0.001f, b.compression_info.compression_ratio);
                  float score_a = (a.similarity_score * quality_weight) + (eff_a * efficiency_weight);
                  float score_b = (b.similarity_score * quality_weight) + (eff_b * efficiency_weight);
                  return score_a > score_b;
              });

    return true;
}

// ============================================================================
// QualityBasedRouting implementation
// ============================================================================

std::string QualityBasedRouting::name() const noexcept {
    return "QUALITY_BASED";
}

RoutingDecision QualityBasedRouting::route(
    const std::vector<BaseTensorSummary>& summaries,
    std::size_t                           candidate_count,
    float                                 compression_ratio,
    const index::AnnQueryContext&         query_context) const {

    RoutingDecision decision;
    decision.confidence = 0.9f;

    // Check confidence and compression quality
    bool high_quality = true;
    float avg_confidence = 0.0f;

    for (const auto& summary : summaries) {
        avg_confidence += summary.confidence;
        if (summary.confidence < confidence_threshold) {
            high_quality = false;
        }
    }

    if (!summaries.empty()) {
        avg_confidence /= summaries.size();
    }

    if (high_quality && compression_ratio > compression_ratio_threshold) {
        decision.primary_target = "GRAPH_VALIDATION";
        decision.fallback_target = "ENRICHMENT";
        decision.reason = "High-confidence, well-compressed results";
        decision.reason_code = "QUALITY_HIGH";
    } else if (avg_confidence >= confidence_threshold * 0.7f) {
        decision.primary_target = "GRAPH_VALIDATION";
        decision.fallback_target = "FALLBACK";
        decision.reason = "Moderate-confidence results with enhanced validation";
        decision.reason_code = "QUALITY_MODERATE";
    } else {
        decision.primary_target = "FALLBACK";
        decision.fallback_target = "ENRICHMENT";
        decision.reason = "Low-confidence results requiring fallback";
        decision.reason_code = "QUALITY_LOW";
        decision.confidence = 0.5f;
    }

    decision.enable_caching = (avg_confidence >= confidence_threshold);
    decision.cache_ttl_seconds = decision.enable_caching ? 3600 : 0;
    decision.priority = static_cast<uint8_t>(avg_confidence * 100);

    return decision;
}

bool QualityBasedRouting::shouldRetryOnFailure(
    const std::string& reason,
    int                attempt_count,
    int                max_attempts) const noexcept {

    // Retry up to max_attempts if we haven't exhausted retries
    return attempt_count < max_attempts;
}

// ============================================================================
// ShardAwareRouting implementation
// ============================================================================

std::string ShardAwareRouting::name() const noexcept {
    return "SHARD_AWARE";
}

RoutingDecision ShardAwareRouting::route(
    const std::vector<BaseTensorSummary>& summaries,
    std::size_t                           candidate_count,
    float                                 compression_ratio,
    const index::AnnQueryContext&         query_context) const {

    RoutingDecision decision;
    decision.confidence = 0.85f;
    decision.primary_target = "GRAPH_VALIDATION";
    decision.fallback_target = "FALLBACK";
    decision.reason = "Shard-aware routing with health checks";
    decision.reason_code = "SHARD_SELECTED";

    // Collect shard hints for healthy, low-latency shards.
    // The summaries vector contains BaseTensorSummary objects; shard-specific
    // fields live in `ShardSummary`. Use a heuristic: treat IDs prefixed with
    // "shard:" as shard summaries and prefer them as hints.
    for (const auto& summary : summaries) {
        if (!summary.id.empty() && summary.id.rfind("shard:", 0) == 0) {
            decision.shard_hints.push_back(summary.id);
        }
    }

    if (decision.shard_hints.empty()) {
        decision.confidence = 0.5f;
        decision.fallback_target = "ENRICHMENT";
    }

    return decision;
}

bool ShardAwareRouting::shouldRetryOnFailure(
    const std::string& reason,
    int                attempt_count,
    int                max_attempts) const noexcept {

    // Retry with fallback shard selection if possible
    return attempt_count < max_attempts;
}

// ============================================================================
// AdaptiveRouting implementation
// ============================================================================

AdaptiveRouting::AdaptiveRouting(const AdaptiveRouting& other) {
    std::lock_guard lock(other.metrics_mutex_);
    metrics_ = other.metrics_;
}

AdaptiveRouting& AdaptiveRouting::operator=(const AdaptiveRouting& other) {
    if (this == &other) {
        return *this;
    }

    std::scoped_lock lock(metrics_mutex_, other.metrics_mutex_);
    auto copied_metrics = other.metrics_;
    metrics_.swap(copied_metrics);
    return *this;
}

std::string AdaptiveRouting::name() const noexcept {
    return "ADAPTIVE";
}

RoutingDecision AdaptiveRouting::route(
    const std::vector<BaseTensorSummary>& summaries,
    std::size_t                           candidate_count,
    float                                 compression_ratio,
    const index::AnnQueryContext&         query_context) const {

    (void)query_context;  // May be used for context-specific adaptations in future
    (void)candidate_count;

    RoutingDecision decision;
    std::unordered_map<std::string, RouteMetrics> metrics_snapshot;
    {
        std::lock_guard lock(metrics_mutex_);
        metrics_snapshot = metrics_;
    }

    constexpr double kMaximumNormalizedLatency = 1000.0;
    constexpr double kLatencyPenalty = 0.1;
    double best_score = 0.0;
    float best_success_rate = 0.0f;
    float best_avg_latency = 0.0f;
    std::uint64_t best_observation_count = 0;
    bool has_positive_observation = false;
    std::string best_target = "GRAPH_VALIDATION";

    for (const auto& [target, metrics] : metrics_snapshot) {
        if (target.empty() || metrics.observation_count == 0 ||
            !std::isfinite(metrics.success_rate) ||
            !std::isfinite(metrics.avg_latency_ms) ||
            metrics.success_rate < 0.0f || metrics.success_rate > 1.0f ||
            metrics.avg_latency_ms < 0.0f) {
            continue;
        }

        const double normalized_latency = std::clamp(
            static_cast<double>(metrics.avg_latency_ms) /
                kMaximumNormalizedLatency,
            0.0,
            1.0);
        const double score = static_cast<double>(metrics.success_rate) -
                             normalized_latency * kLatencyPenalty;
        if (score > best_score ||
            (has_positive_observation && score == best_score &&
             target < best_target)) {
            best_score = score;
            best_target = target;
            best_success_rate = metrics.success_rate;
            best_avg_latency = metrics.avg_latency_ms;
            best_observation_count = metrics.observation_count;
            has_positive_observation = true;
        }
    }

    float confidence = 0.0f;
    if (has_positive_observation) {
        const auto confidence_observations =
            std::min<std::uint64_t>(100, best_observation_count);
        confidence = best_success_rate *
            (0.5f + 0.5f * static_cast<float>(confidence_observations) / 100.0f);
    }

    decision.primary_target = best_target;
    decision.fallback_target = (best_target == "GRAPH_VALIDATION") ? "FALLBACK" : "GRAPH_VALIDATION";
    decision.confidence = std::clamp(confidence, 0.5f, 0.95f);  // Keep in reasonable range
    decision.expected_latency_ms = best_avg_latency;
    decision.reason = "Adaptive routing based on " +
                      std::to_string(best_observation_count) +
                      " learned observations";
    decision.reason_code = "ADAPTIVE_LEARNED";

    // Cache based on high confidence in learned routing
    decision.enable_caching = (confidence >= 0.8f);
    decision.cache_ttl_seconds = decision.enable_caching ? 1800 : 600;

    // Priority reflects compression efficiency + confidence
    const float safe_compression_ratio =
        std::isfinite(compression_ratio) && compression_ratio > 0.0f
            ? std::max(0.1f, compression_ratio)
            : 0.1f;
    decision.priority = static_cast<uint8_t>(std::clamp(
        confidence * 100.0f * safe_compression_ratio / 2.0f, 10.0f, 100.0f));

    return decision;
}

bool AdaptiveRouting::shouldRetryOnFailure(
    const std::string& reason,
    int                attempt_count,
    int                max_attempts) const noexcept {

    return attempt_count < max_attempts;
}

void AdaptiveRouting::recordOutcome(
    const RoutingDecision& decision,
    bool                   success,
    float                  latency_ms) {
    if (decision.primary_target.empty() ||
        !std::isfinite(latency_ms) || latency_ms < 0.0f) {
        return;
    }

    std::lock_guard lock(metrics_mutex_);
    auto& metrics = metrics_[decision.primary_target];

    if (metrics.observation_count == 0) {
        metrics.success_rate = success ? 1.0f : 0.0f;
        metrics.avg_latency_ms = latency_ms;
    } else {
        const double next_count =
            static_cast<double>(metrics.observation_count) + 1.0;
        const double success_delta =
            (success ? 1.0 : 0.0) - metrics.success_rate;
        const double latency_delta =
            static_cast<double>(latency_ms) - metrics.avg_latency_ms;
        metrics.success_rate = static_cast<float>(
            metrics.success_rate + success_delta / next_count);
        metrics.avg_latency_ms = static_cast<float>(
            metrics.avg_latency_ms + latency_delta / next_count);
    }

    if (metrics.observation_count < std::numeric_limits<std::uint64_t>::max()) {
        ++metrics.observation_count;
    }
}

// ============================================================================
// RoutingFactory implementation
// ============================================================================

/**
 * @brief Create Routing.
 * @param[in] strategy_name Name of the strategy.
 * @return Return value.
 * @details Implements createRouting without additional internal calls.
 */
std::unique_ptr<IRoutingStrategy> RoutingFactory::createRouting(
    const std::string& strategy_name) {

    if (strategy_name == "QUALITY_BASED") {
        return std::make_unique<QualityBasedRouting>();
    } else if (strategy_name == "SHARD_AWARE") {
        return std::make_unique<ShardAwareRouting>();
    } else if (strategy_name == "ADAPTIVE") {
        return std::make_unique<AdaptiveRouting>();
    }

    return nullptr;
}

/**
 * @brief Create Prioritization.
 * @param[in] strategy_name Name of the strategy.
 * @return Return value.
 * @details Implements createPrioritization without additional internal calls.
 */
std::unique_ptr<IPrioritizationStrategy> RoutingFactory::createPrioritization(
    const std::string& strategy_name) {

    if (strategy_name == "SIMILARITY_BASED") {
        return std::make_unique<SimilarityBasedPrioritization>();
    } else if (strategy_name == "RANK_BASED") {
        return std::make_unique<RankBasedPrioritization>();
    } else if (strategy_name == "COST_BASED") {
        return std::make_unique<CostBasedPrioritization>();
    }

    return nullptr;
}

} // namespace tensor
} // namespace themis
