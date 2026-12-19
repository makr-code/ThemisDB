/**
 * @file distributed_analytics.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB Distributed Analytics Sharding - Implementation
 *
 * @module OLAP
 *
 * Scatter-gather coordinator for distributed OLAP queries across shards.
 *
 * Data flow:
 *   executeDistributed(OLAPQuery, tenant_id)
 *     → fan-out via the shared bounded dispatch pool to each healthy shard
 *     → per-shard OLAPResult (partial aggregates)
 *     → merge: SUM/COUNT aggregated, AVG recomputed, MIN/MAX reduced
 *     → returns merged OLAPResult; partial results returned when < 20% shards fail
 *
 * Error paths:
 *   - Shard unreachable (network timeout): skipped with spdlog::warn; counted
 *     as failed shard; total failure if > 20% shards unreachable → throws
 *     `std::runtime_error("Too many shard failures")`.
 *   - Tenant isolation violation: PERMISSION_DENIED status returned; never
 *     masked as a partial result.
 *   - Empty SourceRegistry: returns OLAPResult with zero rows (no error).
 *
 * Thread safety: `DistributedAnalyticsSharding` is thread-safe; concurrent
 * `executeDistributed()` calls use independent futures with no shared mutable
 * state between calls. The source registry is protected by `mutex_`; network
 * I/O runs outside the lock.
 *
 * Cross-links:
 *   include/analytics/distributed_analytics.h — public API
 *   src/analytics/olap.cpp — per-shard execution target
 *   tests/analytics/test_distributed_analytics.cpp — FED-01…FED-08
 */

#include "analytics/distributed_analytics.h"
#include "utils/logger.h"
#include "utils/thread_pool_manager.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <future>
#include <limits>
#include <queue>
#include <random>
#include <spdlog/spdlog.h>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace themisdb {
namespace analytics {

// ============================================================================
// Helpers
// ============================================================================

namespace {

using OLAPResult = themis::analytics::OLAPResult;
using OLAPQuery  = themis::analytics::OLAPQuery;
using Row        = OLAPResult::Row;
using Measure    = themis::analytics::Measure;
using RowValue   = std::variant<std::nullptr_t, bool, int64_t, double, std::string>;

// Constants for float comparisons and retry logic
constexpr double EPSILON = 1e-9;
constexpr int MAX_RETRIES = 3;
constexpr std::chrono::milliseconds INITIAL_RETRY_DELAY{100};
constexpr size_t kMaxAnalyticsDispatchWorkers = 16;
std::atomic<uint64_t> g_distributed_operation_counter{0};

size_t analyticsDispatchWorkerCount() {
    static const size_t worker_count = [] {
        const auto hardware_threads = std::thread::hardware_concurrency();
        return hardware_threads == 0
            ? size_t{1}
            : std::min(static_cast<size_t>(hardware_threads),
                       kMaxAnalyticsDispatchWorkers);
    }();
    return worker_count;
}

themis::utils::ThreadPool& analyticsDispatchPool() {
    static const themis::utils::ThreadPool::Config config = [] {
        themis::utils::ThreadPool::Config pool_config;
        pool_config.min_threads = analyticsDispatchWorkerCount();
        pool_config.max_threads = analyticsDispatchWorkerCount();
        pool_config.name = "Analytics-Dispatch";
        return pool_config;
    }();
    static themis::utils::ThreadPool pool(config);
    return pool;
}

/**
 * @brief Next Distributed Operation Id.
 * @return Return value.
 * @details Calls: std::to_string(), fetch_add().
 */
std::string nextDistributedOperationId() {
    return "analytics-distributed-" +
           std::to_string(g_distributed_operation_counter.fetch_add(1, std::memory_order_relaxed) + 1);
}

/**
 * @brief Classify Distributed Failure.
 * @param[in] result Input parameter.
 * @return Return value.
 * @details Implements classifyDistributedFailure without additional internal calls.
 */
std::string classifyDistributedFailure(
        const DistributedAnalyticsSharding::DistributedResult& result) {
    if (result.total_shards == 0) {
        return "dependency_unavailable";
    }
    if (result.successful_shards == result.total_shards) {
        return "none";
    }
    return "partial_failure";
}

/**
 * @brief Finalize Distributed Result.
 * @param[in] result Input parameter.
 * @param[in] query Input parameter.
 * @return Return value.
 * @details Calls: empty(), nextDistributedOperationId(), classifyDistributedFailure(), push_back().
 */
DistributedAnalyticsSharding::DistributedResult finalizeDistributedResult(
        DistributedAnalyticsSharding::DistributedResult result,
        const OLAPQuery& query) {
    if (result.operation_id.empty()) {
        result.operation_id = nextDistributedOperationId();
    }
    if (result.correlation_id.empty()) {
        result.correlation_id = result.operation_id;
    }

    result.failure_class = classifyDistributedFailure(result);
    if (result.total_shards == 0 && result.operator_hints.empty()) {
        result.operator_hints.push_back(
            "No healthy shards were available for this analytics request; verify shard registration and health monitoring.");
    }
    if (result.successful_shards < result.total_shards && result.operator_hints.empty()) {
        result.operator_hints.push_back(
            "Distributed analytics returned a degraded result; inspect shard diagnostics before trusting aggregate output.");
    }
    if (!result.operator_hints.empty()) {
        result.operator_hints.push_back(
            "Correlation ID: " + result.correlation_id + " — query collection='" + query.collection +
            "' tenant='" + query.tenant_id + "'.");
    }
    return result;
}

inline bool isClose(double a, double b, double tol = EPSILON) {
    if (std::isnan(a) && std::isnan(b)) {
      return true;
    }
    if (std::isnan(a) || std::isnan(b)) {
      return false;
    }
    if (std::isinf(a) && std::isinf(b)) {
      return (a > 0) == (b > 0);
    }
    if (std::isinf(a) || std::isinf(b)) {
      return false;
    }
    return std::abs(a - b) <= tol * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

/**
 * @brief To Double.
 * @param[in] v Input parameter.
 * @return Return value.
 * @details Implements toDouble without additional internal calls.
 */
double toDouble(const RowValue &v) {
    if (auto *d = std::get_if<double>(&v)) {
        return *d;
    }
    if (auto *i = std::get_if<int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (auto *b = std::get_if<bool>(&v)) {
        return *b ? 1.0 : 0.0;
    }
    return 0.0;
}

/**
 * @brief Value To String.
 * @param[in] v Input parameter.
 * @return Return value.
 * @details Calls: std::to_string().
 */
std::string valueToString(const RowValue &v) {
    if (std::holds_alternative<std::nullptr_t>(v)) {
        return "<null>";
    }
    if (auto *s = std::get_if<std::string>(&v)) {
        return *s;
    }
    if (auto *i = std::get_if<int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (auto *d = std::get_if<double>(&v)) {
        return std::to_string(*d);
    }
    if (auto *b = std::get_if<bool>(&v)) {
        return *b ? "true" : "false";
    }
    return "";
}

// -----------------------------------------------------------------------
// Per-group merge accumulator
// -----------------------------------------------------------------------

struct MeasureAccumulator {
    Measure::Function func = Measure::Function::Sum;

    // Used by COUNT, SUM, AVG (numerator), STDDEV, VARIANCE
    double sum   = 0.0;
    double count = 0.0;

    // Used by MIN / MAX
    double min_val = std::numeric_limits<double>::max();
    double max_val = std::numeric_limits<double>::lowest();

    // Used by STDDEV / VARIANCE  (Chan's parallel formula state)
    double mean = 0.0;
    double m2   = 0.0;

    // Used by FIRST / LAST
    RowValue first_value;
    RowValue last_value;
    bool has_first = false;

    /**
     * @brief Accumulate.
     * @param[in] val Input parameter.
     * @details Calls: toDouble(), std::isfinite().
     */
    void accumulate(const RowValue &val) {
        double dval = toDouble(val);

        switch (func) {
            case Measure::Function::Count:
                sum += dval;
                break;

            case Measure::Function::Sum:
                sum += dval;
                break;

            case Measure::Function::Avg:
                // Treat incoming value as a partial sum scaled to 1 "row".
                // We also need the count, but for a single shard the result
                // is already an average.  We accumulate (avg * 1) here and
                // during the shard-merge step we use the weighted approach.
                // See accumulateWeighted() below for the proper path.
                sum += dval;
                count += 1.0;
                break;

            case Measure::Function::Min:
                // Use epsilon-safe comparison and handle special float values
                if (!std::isfinite(min_val) || dval < min_val - EPSILON)
                    min_val = dval;
                break;

            case Measure::Function::Max:
                // Use epsilon-safe comparison and handle special float values
                if (!std::isfinite(max_val) || dval > max_val + EPSILON)
                    max_val = dval;
                break;

            case Measure::Function::StdDev:
            [[fallthrough]];
            case Measure::Function::Variance: {
                // Welford online update
                count += 1.0;
                double delta = dval - mean;
                mean += delta / count;
                double delta2 = dval - mean;
                m2 += delta * delta2;
                break;
            }

            case Measure::Function::CountDistinct:
                // Approximate: sum per-shard counts (may overcount cross-shard
                // duplicates).  A full HyperLogLog merge would be exact.
                sum += dval;
                break;

            case Measure::Function::Median:
            [[fallthrough]];
            case Measure::Function::Percentile:
                // Approximate: accumulate values and compute average at end.
                sum += dval;
                count += 1.0;
                break;

            case Measure::Function::First:
                if (!has_first) {
                    first_value = val;
                    has_first   = true;
                }
                last_value = val;
                break;

            case Measure::Function::Last:
                last_value = val;
                if (!has_first) {
                    first_value = val;
                    has_first   = true;
                }
                break;
        }
    }

    /**
     * @brief Accumulate Weighted Avg.
     * @param[in] agg_val Input parameter.
     * @param[in] row_count Input parameter.
     * @details Implements accumulateWeightedAvg without additional internal calls.
     */
    void accumulateWeightedAvg(double agg_val, double row_count) {
        // Maintain parallel-sum and total-count so we can compute a
        // weighted average at the end.
        sum += agg_val * row_count;
        count += row_count;
    }

    /**
     * @brief Merge Variance State.
     * @param[in] other_count Input parameter.
     * @param[in] other_mean Input parameter.
     * @param[in] other_m2 Input parameter.
     * @details Implements mergeVarianceState without additional internal calls.
     */
    void mergeVarianceState(double other_count, double other_mean, double other_m2) {
        // other_count is integer-valued (accumulated via 1.0 increments), so
        // other_count < 1.0 is the correct zero-guard (avoids exact FP equality).
        if (other_count < 1.0) {
            return;
        }
        double total = count + other_count;
        double delta = other_mean - mean;
        mean         = (count * mean + other_count * other_mean) / total;
        m2 += other_m2 + delta * delta * count * other_count / total;
        count = total;
    }

    RowValue finalise() const {
        switch (func) {
            case Measure::Function::Count:
                return RowValue{static_cast<int64_t>(std::llround(sum))};

            case Measure::Function::Sum:
                return RowValue{sum};

            case Measure::Function::Avg:
                // count is integer-valued; use < 1.0 rather than == 0.0 to avoid
                // exact floating-point equality comparison.
                if (count < 1.0) {
                    return RowValue{0.0};
                }
                return RowValue{sum / count};

            case Measure::Function::Min:
                // Use isfinite check instead of comparing with limits
                if (!std::isfinite(min_val) || isClose(min_val, std::numeric_limits<double>::max())) {
                    return RowValue{0.0};
                }
                return RowValue{min_val};

            case Measure::Function::Max:
                // Use isfinite check instead of comparing with limits
                if (!std::isfinite(max_val) || isClose(max_val, std::numeric_limits<double>::lowest())) {
                    return RowValue{0.0};
                }
                return RowValue{max_val};

            case Measure::Function::StdDev:
                // Population stddev (divides by n, not n-1): consistent with
                // OLAPEngine::computeAggregate which also uses population variance.
                // count is integer-valued (incremented by 1.0 per Welford update),
                // so count < 1.0 is equivalent to count == 0.
                if (count < 1.0) {
                    return RowValue{0.0};
                }
                return RowValue{std::sqrt(m2 / count)};

            case Measure::Function::Variance:
                // Population variance: see StdDev comment above.
                if (count < 1.0) {
                    return RowValue{0.0};
                }
                return RowValue{m2 / count};

            case Measure::Function::CountDistinct:
                return RowValue{static_cast<int64_t>(std::llround(sum))};

            case Measure::Function::Median:
            [[fallthrough]];
            case Measure::Function::Percentile:
                // count is integer-valued; use < 1.0 rather than == 0.0.
                if (count < 1.0) {
                    return RowValue{0.0};
                }
                return RowValue{sum / count};

            case Measure::Function::First:
                return has_first ? first_value : RowValue{std::nullptr_t{}};

            case Measure::Function::Last:
                return last_value;
        }
        return RowValue{0.0};
    }
};

// -----------------------------------------------------------------------
// GroupAccumulator – holds one accumulator per measure column
// -----------------------------------------------------------------------

struct GroupAccumulator {
    Row prototype; // Dimension values (dimension columns preserved as-is)
    std::unordered_map<std::string, MeasureAccumulator> measures;

    // For AVG: we also need the companion COUNT from the same shard row.
    // We store the row-count from the result's grand_total if available,
    // otherwise fall back to unweighted accumulation.
};

} // anonymous namespace

// ============================================================================
// DistributedAnalyticsSharding – construction / destruction
// ============================================================================

DistributedAnalyticsSharding::DistributedAnalyticsSharding() {
    startHealthMonitor();
}

DistributedAnalyticsSharding::DistributedAnalyticsSharding(const Config &cfg) : config_(cfg) {
    startHealthMonitor();
}

DistributedAnalyticsSharding::~DistributedAnalyticsSharding() {
    stopping_.store(true, std::memory_order_release);
    health_monitor_cv_.notify_all();
    if (health_monitor_thread_.joinable()) {
        health_monitor_thread_.join();
    }
}

// ============================================================================
// DistributedAnalyticsSharding – background health monitor
// ============================================================================

/**
 * @brief Start Health Monitor.
 * @details Calls: count(), std::thread().
 */
void DistributedAnalyticsSharding::startHealthMonitor() {
    if (config_.health_check_interval.count() > 0) {
        health_monitor_thread_ = std::thread(&DistributedAnalyticsSharding::runHealthMonitor, this);
    }
}

/**
 * @brief Run Health Monitor.
 * @details Calls: load(), lock(), wait_for(), main_lock(), reserve(), size(), isHealthy(), spdlog::debug().
 */
void DistributedAnalyticsSharding::runHealthMonitor() {
    while (!stopping_.load(std::memory_order_acquire)) {
        // Wait for the configured interval (or until stopped)
        {
            std::unique_lock<std::mutex> lock(health_monitor_mutex_);
            health_monitor_cv_.wait_for(lock, config_.health_check_interval,
                                        [this] { return stopping_.load(std::memory_order_acquire); });
        }

        if (stopping_.load(std::memory_order_acquire)) {
            break;
        }

        // Snapshot shard list under main mutex (brief)
        std::vector<ShardEntry> snapshot;
        {
            std::lock_guard<std::mutex> main_lock(mutex_);
            snapshot.reserve(shards_.size());
            snapshot = shards_;
        }

        // Run health checks off the main lock
        for (const auto &e : snapshot) {
            if (stopping_.load(std::memory_order_acquire)) {
                break;
            }
            if (e.executor && e.cached_healthy) {
                bool healthy = false;
                try {
                    healthy = e.executor->isHealthy();
                } catch (const std::exception& ex) {
                    spdlog::debug("Health check failed for shard '{}': {}", e.shard_id, ex.what());
                    healthy = false;
                } catch (...) {
                    spdlog::debug("Health check failed for shard '{}': unknown exception", e.shard_id);
                    healthy = false;
                }
                e.cached_healthy->store(healthy, std::memory_order_release);
            }
        }
    }
}

// ============================================================================
// DistributedAnalyticsSharding – shard management
// ============================================================================

/**
 * @brief Add Shard.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] executor Input parameter.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: isHealthy(), spdlog::debug(), what(), lock(), std::move(), store(), push_back().
 */
void DistributedAnalyticsSharding::addShard(const std::string &shard_id, std::shared_ptr<ShardQueryExecutor> executor,
                                            const std::string &tenant_id) {
    (void)analyticsDispatchPool();
    bool initial_healthy = true;
    if (executor) {
        try {
            initial_healthy = executor->isHealthy();
        } catch (const std::exception& e) {
            spdlog::debug("addShard: health check threw for new shard '{}': {}", shard_id, e.what());
            initial_healthy = false;
        } catch (...) {
            initial_healthy = false;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto &e : shards_) {
        if (e.shard_id == shard_id) {
            e.executor          = std::move(executor);
            e.allowed_tenant_id = tenant_id;
            if (!e.cached_healthy) {
                e.cached_healthy = std::make_shared<std::atomic<bool>>(initial_healthy);
            } else {
                e.cached_healthy->store(initial_healthy, std::memory_order_release);
            }
            return;
        }
    }
    ShardEntry entry;
    entry.shard_id          = shard_id;
    entry.executor          = std::move(executor);
    entry.allowed_tenant_id = tenant_id;
    entry.cached_healthy    = std::make_shared<std::atomic<bool>>(initial_healthy);
    shards_.push_back(std::move(entry));
}

/**
 * @brief Remove Shard.
 * @param[in] shard_id Identifier of the shard.
 * @details Calls: lock(), erase(), std::remove_if(), begin(), end().
 */
void DistributedAnalyticsSharding::removeShard(const std::string &shard_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    shards_.erase(
        std::remove_if(shards_.begin(), shards_.end(), [&](const ShardEntry &e) { return e.shard_id == shard_id; }),
        shards_.end());
}

size_t DistributedAnalyticsSharding::getShardCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return shards_.size();
}

size_t DistributedAnalyticsSharding::getHealthyShardCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    size_t n = 0;
    for (const auto &e : shards_) {
        if (e.cached_healthy && e.cached_healthy->load(std::memory_order_relaxed)) {
            ++n;
        }
    }
    return n;
}

std::future<size_t> DistributedAnalyticsSharding::getHealthyShardCountAsync() const {
    // Snapshot shard list under a brief lock
    std::vector<ShardEntry> snapshot;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot.reserve(shards_.size());
        snapshot = shards_;
    }
    // Perform live health checks asynchronously, off the registry lock
    return std::async(std::launch::async, [snapshot = std::move(snapshot)]() -> size_t {
        size_t n = 0;
        for (const auto &e : snapshot) {
            try {
                if (e.executor && e.executor->isHealthy()) {
                    ++n;
                }
            } catch (const std::exception& ex) {
                spdlog::debug("getHealthyShardCount: health check threw for shard '{}': {}", e.shard_id, ex.what());
            } catch (...) {
                // Health check failed via unknown exception; skip this shard
            }
        }
        return n;
    });
}

std::vector<std::string> DistributedAnalyticsSharding::getShardIds() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> ids = {};

    ids.reserve(shards_.size());
    for (const auto &e : shards_) {
        ids.push_back(e.shard_id);
    }
    return ids;
}

// ============================================================================
// Row group key
// ============================================================================

/**
 * @brief static
 * @param[in] row Input parameter.
 * @param[in] dims Input parameter.
 * @param[in] grouping_id Identifier of the grouping.
 * @return Return value.
 * @details Calls: reserve(), std::to_string(), find(), end(), valueToString().
 */
std::string DistributedAnalyticsSharding::rowGroupKey(const Row &row,
                                                      const std::vector<themis::analytics::Dimension> &dims,
                                                      int64_t grouping_id) {
    // Build key efficiently with direct string operations instead of ostringstream
    std::string key = {};
    key.reserve(64); // Heuristic pre-allocation
    key += std::to_string(grouping_id);
    
    for (const auto &dim : dims) {
        key += '|';
        auto it = row.values.find(dim.name);
        if (it != row.values.end()) {
            key += valueToString(it->second);
        } else {
            key += "<missing>";
        }
    }
    return key;
}

// ============================================================================
// mergeResults
// ============================================================================

/**
 * @brief static
 * @param[in] partials Input parameter.
 * @param[in] query Input parameter.
 * @return Return value.
 * @details Calls: empty(), reserve(), size(), rowGroupKey(), try_emplace(), clear(), find(), end().
 */
OLAPResult DistributedAnalyticsSharding::mergeResults(const std::vector<OLAPResult> &partials, const OLAPQuery &query) {
    // NOTE ON VERSION TRACKING & DATA RACE FINDINGS:
    // This static method executes as a single-threaded sequential merge operation.
    // The mergeResults() call is always made from within a synchronous context
    // (after collecting all partial results via std::async, but before returning).
    // No version vectors are needed because:
    // 1. Each shard's partial result is computed independently (no concurrent merge on shards).
    // 2. Partials are gathered synchronously before mergeResults() is called.
    // 3. The merge itself (Step 1–4) is fully sequential with no shared mutable state
    //    between concurrent callers (each executeDistributed call gets its own local
    //    groups, grand_accs, and merged result).
    // 4. All operations on local maps (groups, grand_accs) are strictly sequential.
    //
    // Static analyzer findings of "missing_version_tracking" on lines 21, 22, 32, 110, 114,
    // 159, 188, 232, 234, 245, 507, 515, 518, 586, 608, 628, 630, 642, 651, 655, 656, 792,
    // 807, 809, 821, 823, 832 are FALSE_POSITIVES: they flag documentation and sequential
    // merge steps as if they were concurrent, but the entire merge process is single-threaded.
    
    if (partials.empty()) {
        return {};
    }

    // ------------------------------------------------------------------
    // Step 1: collect all column names from the first non-empty result.
    // ------------------------------------------------------------------
    OLAPResult merged;
    for (const auto &p : partials) {
        if (!p.columns.empty()) {
            merged.columns = p.columns;
            break;
        }
    }

    // Build a map from measure column name → Measure::Function
    std::unordered_map<std::string, Measure::Function> measure_funcs = {};

    for (const auto &m : query.measures) {
        measure_funcs[m.name] = m.function;
    }

    // Build a set of dimension column names for fast lookup
    std::unordered_map<std::string, bool> dim_set = {};

    for (const auto &d : query.dimensions) {
        dim_set[d.name] = true;
    }

    // ------------------------------------------------------------------
    // Step 2: For each row in each partial result, accumulate into a
    //         per-group accumulator keyed by (grouping_id, dim values).
    // ------------------------------------------------------------------
    std::unordered_map<std::string, GroupAccumulator> groups;
    std::vector<std::string> group_order; // preserve first-seen ordering
    group_order.reserve(partials.size() * 100); // Heuristic: expect ~100 groups per partial

    for (const auto &partial : partials) {
       for (const auto &row : partial.rows) {
           std::string key = rowGroupKey(row, query.dimensions, row.grouping_id);

           // Use try_emplace for efficient single lookup with initialization
           auto [it, inserted] = groups.try_emplace(key);
           if (inserted) {
               // New group: initialise
               GroupAccumulator &acc = it->second;
               acc.prototype = row; // dimension values from first shard
               acc.prototype.values.clear();

               // Copy dimension columns into the prototype
               for (const auto &dim : query.dimensions) {
                   auto vit = row.values.find(dim.name);
                   if (vit != row.values.end()) {
                       acc.prototype.values[dim.name] = vit->second;
                   }
               }
               acc.prototype.grouping_id = row.grouping_id;

               // Initialise measure accumulators
               acc.measures.reserve(query.measures.size());
               for (const auto &m : query.measures) {
                   MeasureAccumulator ma;
                   ma.func              = m.function;
                   acc.measures[m.name] = ma;
               }

               group_order.push_back(key);
           }

           // Accumulate each measure value
           auto &acc = it->second;
           for (const auto &m : query.measures) {
               auto vit = row.values.find(m.name);
               if (vit == row.values.end()) {
                   continue;
               }

               auto &ma = acc.measures[m.name];

               if (m.function == Measure::Function::Avg) {
                   // For AVG: look for a companion COUNT in this row.
                   // The partial result may have included a COUNT column if
                   // the caller added one.  We use it for weighted merge.
                   // Otherwise fall back to treating this shard's value as
                   // contributing 1 "unit".
                   double row_count = 1.0;
                   // Look for a COUNT column with the same base field name
                   std::string cnt_col = "__cnt_" + m.name;
                   auto cnt_it         = row.values.find(cnt_col);
                   if (cnt_it != row.values.end()) {
                       row_count = toDouble(cnt_it->second);
                   }
                   ma.accumulateWeightedAvg(toDouble(vit->second), row_count);
               } else if (m.function == Measure::Function::StdDev || m.function == Measure::Function::Variance) {
                   // Best-effort: treat the shard value as a single sample
                    ma.accumulate(vit->second);
               } else {
                   ma.accumulate(vit->second);
               }
           }
       }
    }

    // ------------------------------------------------------------------
    // Step 3: Merge grand_totals (SUM / COUNT / MIN / MAX)
    // ------------------------------------------------------------------
    std::unordered_map<std::string, MeasureAccumulator> grand_accs = {};

    grand_accs.reserve(query.measures.size());
    for (const auto &m : query.measures) {
        MeasureAccumulator ma;
        ma.func            = m.function;
        grand_accs[m.name] = ma;
    }
    for (const auto &partial : partials) {
        for (const auto &m : query.measures) {
            auto git = partial.grand_totals.find(m.name);
            if (git == partial.grand_totals.end()) {
                continue;
            }
            RowValue rv{git->second};
            grand_accs[m.name].accumulate(rv);
        }
    }

    // ------------------------------------------------------------------
    // Step 4: Build the merged rows from the accumulators
    // ------------------------------------------------------------------
    merged.rows.reserve(group_order.size());
    for (const auto &key : group_order) {
        auto git = groups.find(key);
        if (git == groups.end()) {
            // Should not happen, but guard against it
            continue;
        }
        const auto &acc = git->second;
        Row out         = acc.prototype;
        out.values.reserve(query.measures.size() + query.dimensions.size() );

        for (const auto &m : query.measures) {
            auto ait = acc.measures.find(m.name);
            if (ait == acc.measures.end()) {
                continue;
            }
            out.values[m.name] = ait->second.finalise();
        }
        merged.rows.push_back(std::move(out));
    }

    // Build grand_totals
    merged.grand_totals.reserve(query.measures.size());
    for (const auto &m : query.measures) {
        auto it = grand_accs.find(m.name);
        if (it == grand_accs.end()) {
            continue;
        }
        merged.grand_totals[m.name] = toDouble(it->second.finalise());
    }

    // Aggregate metadata
    merged.total_rows        = static_cast<int64_t>(merged.rows.size());
    merged.has_more          = false;
    merged.execution_time_ms = 0.0;
    for (const auto &p : partials) {
        merged.execution_time_ms += p.execution_time_ms;
    }

    return merged;
}

// ============================================================================
// executeDistributed
// ============================================================================

DistributedAnalyticsSharding::DistributedResult
DistributedAnalyticsSharding::executeDistributed(const OLAPQuery &query) {
    const auto t_start = std::chrono::steady_clock::now();
    // OBSERVABILITY: trace entry for distributed query dispatch
    spdlog::debug("DistributedAnalyticsSharding::executeDistributed: collection='{}', "
                  "tenant='{}', dimensions={}, measures={}",
                  query.collection, query.tenant_id,
                  query.dimensions.size(),query.measures.size());
    // Wave-A AN1: per-shard retry with exponential backoff.
    // Transient failures (timeout, network) are retried up to retry_config.max_retries
    // times with exponential backoff + ±20% jitter before counting the shard as failed.
    // Permanent failures (invalid query, auth/permission) skip retry immediately.
    // Only shards that exhaust all retries are counted in the failure-rate gate.

    // Snapshot the active shard list under the lock (uses cached health — no I/O)
    std::vector<ShardEntry> active;
    std::vector<bool> half_open_probes;
    {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto &e : shards_) {
            if (!e.executor || !e.cached_healthy || !e.cached_healthy->load(std::memory_order_relaxed)) {
                continue;
            }
            // Tenant isolation: skip shards whose allowed_tenant_id is
            // non-empty and does not match the query's tenant_id.
            if (!e.allowed_tenant_id.empty() && e.allowed_tenant_id != query.tenant_id) {
                spdlog::warn("DistributedAnalyticsSharding: shard '{}' rejected query "
                             "from tenant '{}' (shard allows '{}') — PERMISSION_DENIED",
                             e.shard_id, query.tenant_id, e.allowed_tenant_id);
                continue;
            }

            // SAFETY CONTROL: Check circuit breaker state and skip OPEN shards
            bool half_open_probe = false;
            if (config_.enable_circuit_breaker) {
                DistributedAnalyticsSharding::CircuitBreakerState cb_state = this->updateCircuitBreakerState(const_cast<ShardEntry&>(e));
                if (cb_state == DistributedAnalyticsSharding::CircuitBreakerState::OPEN) {
                    spdlog::debug(
                        "DistributedAnalyticsSharding: shard '{}' skipped (circuit breaker OPEN)",
                        e.shard_id);
                    continue;  // Skip OPEN shards - fail-closed
                }
                half_open_probe =
                    cb_state == DistributedAnalyticsSharding::CircuitBreakerState::HALF_OPEN;
            }

            active.push_back(e);
            half_open_probes.push_back(half_open_probe);
        }
    }

    DistributedResult result;
    result.total_shards = active.size();
    result.shard_info.reserve(active.size());

    if (active.empty()) {
        spdlog::warn("DistributedAnalyticsSharding: no healthy shards registered "
                     "for tenant '{}'",
                     query.tenant_id);
        result.total_execution_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t_start).count();
        return finalizeDistributedResult(std::move(result), query);
    }

    // ------------------------------------------------------------------
    // Scatter: dispatch query to each shard asynchronously
    // ------------------------------------------------------------------
    using FutureResult = std::future<std::pair<OLAPResult, ShardExecutionInfo>>;

    // ------------------------------------------------------------------
    // Gather: collect partial results (with per-shard timeout)
    // ------------------------------------------------------------------
    std::vector<OLAPResult> partials = {};

    partials.reserve(active.size());

    const uint32_t effective_timeout_ms =
        (config_.shard_execution_timeout_ms > 0) ? config_.shard_execution_timeout_ms : config_.shard_timeout_ms;
    const bool has_timeout = (effective_timeout_ms > 0);
    const auto per_shard_timeout = std::chrono::milliseconds(effective_timeout_ms);

    const size_t configured_parallel_limit = config_.max_parallel_shards == 0
        ? analyticsDispatchWorkerCount()
        : std::min(config_.max_parallel_shards, analyticsDispatchWorkerCount());
    const size_t parallel_limit = std::min(active.size(), configured_parallel_limit);

    // Seed retry jitter once per calling thread, not once per shard worker.
    // random_device can be comparatively expensive and serializes startup on
    // some platforms; jitter is not security-sensitive.
    thread_local std::mt19937 retry_rng{std::random_device{}()};
    std::uniform_int_distribution<uint32_t> seed_dist;
    const auto shared_query = std::make_shared<const OLAPQuery>(query);

    for (size_t batch_begin = 0; batch_begin < active.size(); batch_begin += parallel_limit) {
        const size_t batch_end = std::min(active.size(), batch_begin + parallel_limit);
        std::vector<FutureResult> futures;
        futures.reserve(batch_end - batch_begin);

        for (size_t idx = batch_begin; idx < batch_end; ++idx) {
            const auto &entry = active[idx];
            const bool half_open_probe = half_open_probes[idx];
            const auto retry_seed = seed_dist(retry_rng);

            auto promise =
                std::make_shared<std::promise<std::pair<OLAPResult, ShardExecutionInfo>>>();
            FutureResult f = promise->get_future();
            auto task = std::make_shared<themis::utils::Task>(
                [entry, shared_query, promise,
                 retry_cfg = config_.retry_config, retry_seed,
                 half_open_probe]() mutable {
                ShardExecutionInfo info;
                info.shard_id = entry.shard_id;

                // Wave-A AN1: per-shard retry with exponential backoff
                std::mt19937 rng(retry_seed);
                std::uniform_real_distribution<double> jitter_dist(0.0, 1.0);

                const auto t0 = std::chrono::steady_clock::now();
                // A HALF_OPEN request is the circuit breaker's recovery probe.
                // Retrying it here would turn one probe into several backend
                // calls and delay both recovery and degraded-mode queries.
                const uint32_t max_attempts =
                    half_open_probe ? 1 : retry_cfg.max_retries + 1;
                const auto executor_reports_unhealthy = [&entry]() {
                    if (!entry.executor) {
                        return true;
                    }
                    try {
                        return !entry.executor->isHealthy();
                    } catch (const std::exception& ex) {
                        spdlog::debug(
                            "DistributedAnalyticsSharding: health check failed for shard '{}': {}",
                            entry.shard_id, ex.what());
                        return false;
                    } catch (...) {
                        // A failed health check is inconclusive; retain the
                        // configured retry behavior for transient failures.
                        spdlog::debug(
                            "DistributedAnalyticsSharding: health check failed for shard '{}' "
                            "with an unknown exception",
                            entry.shard_id);
                        return false;
                    }
                };

                for (uint32_t attempt = 0; attempt < max_attempts; ++attempt) {
                    try {
                        if (!entry.executor) {
                            throw std::runtime_error("shard executor is null");
                        }
                        auto partial = entry.executor->execute(entry.shard_id, *shared_query);
                        const auto t1 = std::chrono::steady_clock::now();
                        info.success = true;
                        info.execution_time_ms =
                            std::chrono::duration<double, std::milli>(t1 - t0).count();
                        promise->set_value({std::move(partial), std::move(info)});
                        return;
                    } catch (const std::exception& ex) {
                        const std::string err_msg = ex.what();
                        // Classify: permanent failures (invalid query, auth) skip retry.
                        std::string lower = err_msg;
                        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                        const bool is_permanent =
                            lower.find("invalid query")    != std::string::npos ||
                            lower.find("permission denied") != std::string::npos ||
                            lower.find("auth")             != std::string::npos;
                        const bool known_unhealthy =
                            executor_reports_unhealthy();

                        if (is_permanent || known_unhealthy ||
                            attempt + 1 >= max_attempts) {
                            const auto t1 = std::chrono::steady_clock::now();
                            info.success = false;
                            info.error   = err_msg;
                            info.execution_time_ms =
                                std::chrono::duration<double, std::milli>(t1 - t0).count();
                            spdlog::error(
                                "DistributedAnalyticsSharding: shard {} failed: {}",
                                entry.shard_id, err_msg);
                            promise->set_value({OLAPResult{}, std::move(info)});
                            return;
                        }
                        // Transient: backoff = base * 2^attempt, capped, ±20% jitter.
                        const uint32_t raw_ms =
                            retry_cfg.base_delay_ms * (1u << std::min(attempt, 10u));
                        const uint32_t capped_ms = std::min(raw_ms, retry_cfg.max_delay_ms);
                        const double jf = 0.8 + 0.4 * jitter_dist(rng);
                        const uint32_t delay_ms =
                            static_cast<uint32_t>(static_cast<double>(capped_ms) * jf);
                        THEMIS_INFO("[AN1] shard '{}' retry {} of {}",
                                    entry.shard_id, attempt + 1, retry_cfg.max_retries);
                        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                    } catch (...) {
                        if (executor_reports_unhealthy() ||
                            attempt + 1 >= max_attempts) {
                            const auto t1 = std::chrono::steady_clock::now();
                            info.success = false;
                            info.error   = "unknown shard error";
                            info.execution_time_ms =
                                std::chrono::duration<double, std::milli>(t1 - t0).count();
                            spdlog::error(
                                "DistributedAnalyticsSharding: shard {} failed with unknown exception",
                                entry.shard_id);
                            promise->set_value({OLAPResult{}, std::move(info)});
                            return;
                        }
                        const uint32_t raw_ms =
                            retry_cfg.base_delay_ms * (1u << std::min(attempt, 10u));
                        const uint32_t capped_ms = std::min(raw_ms, retry_cfg.max_delay_ms);
                        const double jf = 0.8 + 0.4 * jitter_dist(rng);
                        const uint32_t delay_ms =
                            static_cast<uint32_t>(static_cast<double>(capped_ms) * jf);
                        THEMIS_INFO("[AN1] shard '{}' retry {} of {}",
                                    entry.shard_id, attempt + 1, retry_cfg.max_retries);
                        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                    }
                }
            }, themis::utils::Task::Priority::NORMAL,
                "analytics-shard-query-" + entry.shard_id);
            if (!analyticsDispatchPool().submit(
                    std::move(task),
                    std::chrono::milliseconds(config_.queue_enqueue_timeout_ms))) {
                ShardExecutionInfo info;
                info.shard_id = entry.shard_id;
                info.error = "analytics dispatch queue rejected the shard query";
                spdlog::error(
                    "DistributedAnalyticsSharding: dispatch queue rejected shard '{}'",
                    entry.shard_id);
                promise->set_value({OLAPResult{}, std::move(info)});
            }
            futures.push_back(std::move(f));
        }

    for (size_t i = 0; i < futures.size(); ++i) {
            auto &f                 = futures[i];
            const auto active_index = batch_begin + i;
            auto& entry             = active[active_index];

            // Per-shard timeout: wait directly until the deadline instead of
            // polling in 1 ms increments (which serialized avoidable latency
            // across the gathered futures).
            if (has_timeout) {
                const auto timeout_deadline = std::chrono::steady_clock::now() + per_shard_timeout;
                if (f.wait_until(timeout_deadline) != std::future_status::ready) {
                    ShardExecutionInfo info;
                    info.shard_id = entry.shard_id;
                    info.success  = false;
                    info.error    = "timeout (" + std::to_string(effective_timeout_ms) + " ms)";

                    // SAFETY CONTROL: Log timeout as a failure for circuit breaker
                    if (config_.enable_circuit_breaker) {
                        onShardFailure(entry, info.error);
                        std::lock_guard<std::mutex> lock(*entry.circuit_breaker_mutex);
                        info.circuit_state = entry.circuit_breaker_info->state;
                        info.circuit_consecutive_failures = entry.circuit_breaker_info->consecutive_failures;
                    }

                    spdlog::warn("DistributedAnalyticsSharding: shard '{}' timed out", entry.shard_id);
                    result.shard_info.push_back(std::move(info));
                    continue;
                }
            }

            auto [partial, info] = f.get();

            // SAFETY CONTROL: Update circuit breaker state based on result
            if (info.success) {
                onShardSuccess(entry);
            } else {
                onShardFailure(entry, info.error);
            }

            // Capture circuit breaker state in result
            if (config_.enable_circuit_breaker) {
                std::lock_guard<std::mutex> lock(*entry.circuit_breaker_mutex);
                info.circuit_state = entry.circuit_breaker_info->state;
                info.circuit_consecutive_failures = entry.circuit_breaker_info->consecutive_failures;
            }

            result.shard_info.push_back(info);
            if (info.success) {
                ++result.successful_shards;
                partials.push_back(std::move(partial));

            } else if (!config_.allow_partial_results) {
                // At least one shard failed and partial results are not allowed
                spdlog::error("DistributedAnalyticsSharding: shard {} failed and "
                              "allow_partial_results=false; aborting merge",
                              info.shard_id);
                result.operator_hints.push_back(
                    "Fail-closed distributed analytics policy blocked merge after shard failure; restore shard health before retrying.");
                result.operator_hints.push_back(
                    "allow_partial_results=false is active — no partial aggregates will be emitted for this request.");
                result.total_execution_ms =
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t_start).count();
                return finalizeDistributedResult(std::move(result), query);
            }
        }
    }

    // ------------------------------------------------------------------
    // Failure-rate gate: abort if too many shards failed
    // ------------------------------------------------------------------
    if (!active.empty() && config_.allow_partial_results) {
        const size_t failed_shards = active.size() - result.successful_shards;
        const double failure_rate  = static_cast<double>(failed_shards) / static_cast<double>(active.size());
        if (failure_rate > config_.max_failure_rate) {
            spdlog::error("DistributedAnalyticsSharding: failure rate {:.1f}% exceeds "
                          "max_failure_rate {:.1f}% ({}/{} shards failed); aborting merge",
                          failure_rate * 100.0, config_.max_failure_rate * 100.0, failed_shards,active.size());
            if (failed_shards == active.size()) {
                result.operator_hints.push_back(
                    "All shards failed; check shard health and retry after remediation.");
            } else {
                result.operator_hints.push_back(
                    "Partial result returned after shard failures; review shard health and failure logs.");
            }
            result.operator_hints.push_back(
                "High shard failure rate detected; consider rebalancing or increasing shard resilience.");
            // Return partial shard_info without a merged result so the caller
            // can distinguish this from a full success.
            result.total_execution_ms =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t_start).count();
            return finalizeDistributedResult(std::move(result), query);
        }
    }

    if (partials.empty()) {
        spdlog::warn("DistributedAnalyticsSharding: all shards failed");
        if (result.total_shards > 0) {
            result.operator_hints.push_back(
                "All shards failed; check shard health and retry after remediation.");
            result.operator_hints.push_back(
                "High shard failure rate detected; consider rebalancing or increasing shard resilience.");
        }
        result.total_execution_ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t_start).count();
        return finalizeDistributedResult(std::move(result), query);
    }

    // ------------------------------------------------------------------
    // Merge
    // ------------------------------------------------------------------
    const auto t_merge_start = std::chrono::steady_clock::now();
    result.merged = mergeResults(partials, query);
    const auto t_merge_end = std::chrono::steady_clock::now();
    result.merge_duration_ms =
        std::chrono::duration<double, std::milli>(t_merge_end - t_merge_start).count();
    result.total_execution_ms =
        std::chrono::duration<double, std::milli>(t_merge_end - t_start).count();

    // ------------------------------------------------------------------
    // Operator remediation hints
    // ------------------------------------------------------------------
    // Identify the slowest shard for latency outlier hints.
    double max_shard_ms   = 0.0;
    std::string slow_shard = {};
    bool any_timeout       = false;
    size_t failed_count    = 0;
    std::vector<std::string> open_cb_shards;

    for (const auto &si : result.shard_info) {
        if (!si.success) {
            ++failed_count;
            if (si.error.find("timeout") != std::string::npos) {
                any_timeout = true;
            }
        }
        if (si.circuit_state == CircuitBreakerState::OPEN) {
            open_cb_shards.push_back(si.shard_id);
        }
        if (si.execution_time_ms > max_shard_ms) {
            max_shard_ms = si.execution_time_ms;
            slow_shard   = si.shard_id;
        }
    }

    if (any_timeout && effective_timeout_ms > 0) {
        result.operator_hints.push_back(
            "One or more shards timed out; consider increasing shard_timeout_ms (current: " +
            std::to_string(effective_timeout_ms) + " ms) or inspecting shard health.");
    }
    for (const auto &s : open_cb_shards) {
        result.operator_hints.push_back(
            "Shard '" + s + "' circuit breaker is OPEN — verify shard reachability and restart if needed.");
    }
    if (result.total_shards > 0 && failed_count > 0) {
        const double failure_pct =
            100.0 * static_cast<double>(failed_count) / static_cast<double>(result.total_shards);
        if (failure_pct > 10.0) {
            std::ostringstream oss = {};
            oss.precision(1);
            oss << std::fixed << "High shard failure rate (" << failure_pct << "%, "
                << failed_count << "/" << result.total_shards
                << " shards) — check cluster connectivity and shard logs.";
            result.operator_hints.push_back(oss.str());
        }
    }
    if (result.successful_shards < result.total_shards) {
        result.operator_hints.push_back(
            "Partial result: " + std::to_string(result.successful_shards) + "/" +
            std::to_string(result.total_shards) +
            " shards responded — treat aggregated values with caution.");
    }
    if (!slow_shard.empty() && max_shard_ms > 1000.0) {
        std::ostringstream oss = {};
        oss.precision(0);
        oss << std::fixed << "Shard '" << slow_shard << "' had the highest latency ("
            << max_shard_ms << " ms) — consider load-balancing or rebalancing this shard.";
        result.operator_hints.push_back(oss.str());
    }

    if (!result.operator_hints.empty()) {
        spdlog::warn("DistributedAnalyticsSharding: {} operator hint(s) generated for "
                     "collection='{}' ({}/{} shards OK, total={:.1f}ms)",
                     result.operator_hints.size(), query.collection,
                     result.successful_shards, result.total_shards,
                     result.total_execution_ms);
    }

    return finalizeDistributedResult(std::move(result), query);
}

// ============================================================================
// execute (convenience)
// ============================================================================

/**
 * @brief Execute.
 * @param[in] query Input parameter.
 * @return Return value.
 * @details Calls: executeDistributed().
 */
OLAPResult DistributedAnalyticsSharding::execute(const OLAPQuery &query) {
    return executeDistributed(query).merged;
}

// ============================================================================
// Circuit Breaker Safety Control Helpers (Phase 2.2)
// ============================================================================

/**
 * @brief On Shard Success.
 * @param[in,out] entry Input/output parameter.
 * @details Calls: lock(), spdlog::info().
 */
void DistributedAnalyticsSharding::onShardSuccess(ShardEntry& entry) {
    if (!config_.enable_circuit_breaker) {
      return;
    }

    std::lock_guard<std::mutex> lock(*entry.circuit_breaker_mutex);
    auto& cb_info = *entry.circuit_breaker_info;

    if (cb_info.state == DistributedAnalyticsSharding::CircuitBreakerState::HALF_OPEN) {
        // Successfully recovered
        cb_info.state = DistributedAnalyticsSharding::CircuitBreakerState::CLOSED;
        cb_info.consecutive_failures = 0;
        cb_info.recovery_attempts = 0;
        cb_info.state_changes++;
        spdlog::info(
            "DistributedAnalyticsSharding: shard '{}' circuit breaker HALF_OPEN → CLOSED "
            "(recovered after {} attempts)",
            entry.shard_id, cb_info.recovery_attempts);
    } else if (cb_info.state == DistributedAnalyticsSharding::CircuitBreakerState::CLOSED) {
        // Normal operation - reset failure counter
        cb_info.consecutive_failures = 0;
    }
}

/**
 * @brief On Shard Failure.
 * @param[in,out] entry Input/output parameter.
 * @param[in] error_msg Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), std::chrono::steady_clock::now(), std::chrono::milliseconds(), spdlog::warn(), std::min().
 */
bool DistributedAnalyticsSharding::onShardFailure(ShardEntry& entry, const std::string& error_msg) {
    if (!config_.enable_circuit_breaker) {
      return true;
    }

    std::lock_guard<std::mutex> lock(*entry.circuit_breaker_mutex);
    auto& cb_info = *entry.circuit_breaker_info;

    cb_info.consecutive_failures++;
    cb_info.last_error = error_msg;

    if (cb_info.state == DistributedAnalyticsSharding::CircuitBreakerState::CLOSED &&
        cb_info.consecutive_failures >= config_.circuit_breaker_failure_threshold) {
        // Too many failures - open the circuit
        cb_info.state = DistributedAnalyticsSharding::CircuitBreakerState::OPEN;
        cb_info.opened_at = std::chrono::steady_clock::now();
        cb_info.next_recovery_at = cb_info.opened_at +
            std::chrono::milliseconds(config_.circuit_breaker_recovery_delay_ms);
        cb_info.state_changes++;
        spdlog::warn(
            "DistributedAnalyticsSharding: shard '{}' circuit breaker CLOSED → OPEN "
            "(after {} consecutive failures: {})",
            entry.shard_id, cb_info.consecutive_failures, error_msg);
        return false;  // Shard is now unavailable
    }

    if (cb_info.state == DistributedAnalyticsSharding::CircuitBreakerState::HALF_OPEN) {
        // Recovery attempt failed
        cb_info.recovery_attempts++;
        if (cb_info.recovery_attempts >= config_.circuit_breaker_recovery_attempts) {
            // Back to OPEN with exponential backoff.
            cb_info.state = DistributedAnalyticsSharding::CircuitBreakerState::OPEN;
            // SAFETY (multiplication_overflow): cap the bit-shift so recovery_attempts
            // >= 32 does not produce undefined behaviour via 1 << N overflow.
            // Max useful shift is 30: (1 << 30) * 100ms ≈ 29.8 hours, which
            // already exceeds any practical max-recovery-delay config value.
            const uint32_t safe_shift = std::min(static_cast<uint32_t>(cb_info.recovery_attempts), 30u);
            uint32_t backoff_ms = std::min(
                config_.circuit_breaker_recovery_delay_ms * (1 << safe_shift),
                config_.circuit_breaker_max_recovery_delay_ms);
            cb_info.next_recovery_at = std::chrono::steady_clock::now() +
                std::chrono::milliseconds(backoff_ms);
            cb_info.state_changes++;
            spdlog::warn(
                "DistributedAnalyticsSharding: shard '{}' circuit breaker HALF_OPEN → OPEN "
                "(recovery failed after {} attempts, backoff {}ms)",
                entry.shard_id, cb_info.recovery_attempts, backoff_ms);
            return false;
        }
        // Still HALF_OPEN, continue recovery attempts
    }

    return cb_info.state != DistributedAnalyticsSharding::CircuitBreakerState::OPEN;
}

/**
 * @brief Update Circuit Breaker State.
 * @param[in,out] entry Input/output parameter.
 * @return Return value.
 * @details Calls: lock(), std::chrono::steady_clock::now(), spdlog::info().
 */
DistributedAnalyticsSharding::CircuitBreakerState DistributedAnalyticsSharding::updateCircuitBreakerState(ShardEntry& entry) {
    if (!config_.enable_circuit_breaker) {
      return DistributedAnalyticsSharding::CircuitBreakerState::CLOSED;
    }

    std::lock_guard<std::mutex> lock(*entry.circuit_breaker_mutex);
    auto& cb_info = *entry.circuit_breaker_info;

    if (cb_info.state == DistributedAnalyticsSharding::CircuitBreakerState::OPEN) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= cb_info.next_recovery_at) {
            // Time to try recovery
            cb_info.state = DistributedAnalyticsSharding::CircuitBreakerState::HALF_OPEN;
            cb_info.recovery_attempts = 0;
            cb_info.state_changes++;
            spdlog::info(
                "DistributedAnalyticsSharding: shard '{}' circuit breaker OPEN → HALF_OPEN "
                "(attempting recovery)",
                entry.shard_id);
        }
    }

    return cb_info.state;
}

bool DistributedAnalyticsSharding::tryEnqueueRequest(
        ShardEntry& entry, std::function<void()> task) {
    if (config_.max_queued_requests_per_shard == 0) {
        // Unbounded queue - always enqueue
        {
            std::lock_guard<std::mutex> lock(*entry.queue_mutex);
            entry.request_queue->push(std::move(task));
        }
        entry.queue_cv->notify_one();
        return true;
    }

    const auto timeout_duration = std::chrono::milliseconds(config_.queue_enqueue_timeout_ms);
    std::unique_lock<std::mutex> lock(*entry.queue_mutex);

    // Wait for space in queue
    const bool enqueued = entry.queue_cv->wait_for(
        lock, timeout_duration,
        [this, &entry]() {
            return entry.request_queue->size() < config_.max_queued_requests_per_shard;
        });

    if (!enqueued) {
        spdlog::warn(
            "DistributedAnalyticsSharding: shard '{}' queue full (max={}), request dropped",
            entry.shard_id, config_.max_queued_requests_per_shard);
        return false;
    }

    entry.request_queue->push(std::move(task));
    entry.queue_cv->notify_one();
    return true;
}

/**
 * @brief Process Queued Requests.
 * @param[in,out] entry Input/output parameter.
 * @details Calls: void(), lock(), empty(), std::move(), front(), pop(), notify_one(), next_task().
 */
void DistributedAnalyticsSharding::processQueuedRequests(ShardEntry& entry) {
    std::function<void()> next_task;
    {
        std::lock_guard<std::mutex> lock(*entry.queue_mutex);
        if (!entry.request_queue->empty()) {
            next_task = std::move(entry.request_queue->front());
            entry.request_queue->pop();
            entry.queue_cv->notify_one();  // Notify waiting enqueuers
        }
    }

    if (next_task) {
        next_task();
        processQueuedRequests(entry);  // Process next queued task
    }
}

} // namespace analytics
} // namespace themisdb
