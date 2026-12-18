/**
 * @file parallel_executor.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.13
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Parallel Query Execution (Intra-Query) – v1.7.0
//
// Morsel-driven parallelism for three query operators:
//   1. Parallel table scan with predicate filtering
//   2. Partitioned parallel hash join
//   3. Two-phase parallel aggregation
//
// All parallel paths use Intel TBB task_group so that ThemisDB's
// existing TBB thread pool is reused; no extra OS threads are created.

#include "query/parallel_executor.h"

#include <atomic>
#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <utility>
#include <functional>

#if defined(__has_include)
#if __has_include(<tbb/task_arena.h>)
#define THEMIS_HAS_TBB 1
#include <tbb/task_arena.h>
#include <tbb/task_group.h>
#else
#define THEMIS_HAS_TBB 0
#endif
#else
#define THEMIS_HAS_TBB 0
#endif

#include "utils/error_registry.h"
#include "utils/logger.h"
#include "query/task_group_timeout.h"

namespace themis {

#if !THEMIS_HAS_TBB
namespace tbb {
class task_group {
public:
    template <typename F>
    /**
     * @brief Run.
     * @param[in] f Input parameter.
     * @details Calls: emplace_back().
     */
    void run(F&& f) {
        if (cancelled_.load(std::memory_order_acquire)) {
            return;
        }
        tasks_.emplace_back(std::forward<F>(f));
    }

    /**
     * @brief Wait.
     * @details Calls: task(), clear().
     */
    void wait() {
        for (auto& task : tasks_) {
            if (isCancelled()) {
                break;
            }
            if (task) {
                task();
            }
        }
        tasks_.clear();
    }

    /**
     * @brief Request cancellation for the fallback task group.
     * @details Marks queued work as cancelled so subsequent tasks are skipped
     * and the timeout watchdog can unblock a stalled wait path.
     * @note Thread-safe: the cancellation flag is published with release
     * semantics so waiting code observes the stop request promptly.
     */
    void cancel_group_execution() noexcept {
        cancelled_.store(true, std::memory_order_release);
    }

    /**
     * @brief Compatibility alias for cancel_group_execution().
     * @details Kept for older call sites that still use the generic cancel()
     * entry point. The fallback implementation simply delegates to the TBB-
     * compatible cancellation path without taking any additional locks.
     * @deprecated Use cancel_group_execution() instead.
     */
    [[deprecated("Use cancel_group_execution() instead")]]
    void cancel() noexcept {
        cancel_group_execution();
    }

private:
    bool isCancelled() const {
        return cancelled_.load(std::memory_order_acquire);
    }

    std::atomic<bool> cancelled_{false};
    std::vector<std::function<void()>> tasks_;
};

class task_arena {
public:
    /**
     * @brief Task arena.
     * @param[in] int Input parameter.
     * @return Return value.
     * @details Implements task_arena without additional internal calls.
     */
    explicit task_arena(int) {}

    template <typename F>
    /**
     * @brief Execute.
     * @param[in] f Input parameter.
     * @details Implements execute without additional internal calls.
     */
    void execute(F&& f) {
        std::forward<F>(f)();
    }
};
} // namespace tbb
#endif

// ============================================================================
// Task Timeout Helper (Batch 1D null-safety gate)
// ============================================================================

inline bool waitWithTimeout(tbb::task_group& tg, double timeout_seconds = 5.0) {
    bool timed_out = false;
    const auto timeout = std::chrono::milliseconds(
        static_cast<long long>(timeout_seconds * 1000.0));
    query::detail::waitForTaskGroup(tg, timeout, [&]() noexcept {
        timed_out = true;
#if THEMIS_HAS_TBB
        tg.cancel();
#else
        tg.cancel_group_execution();
#endif
    });
    return !timed_out;
}

// ============================================================================
// Construction / validation
// ============================================================================

// static
void ParallelExecutor::validateConfig(ParallelConfig& cfg) noexcept {
    if (cfg.max_threads == 0) {
      cfg.max_threads = 1;
    }
    if (cfg.morsel_size  == 0) {
      cfg.morsel_size  = 1;
    }
}

ParallelExecutor::ParallelExecutor()
    : ParallelExecutor(ParallelConfig{}) {}

ParallelExecutor::ParallelExecutor(ParallelConfig config)
    : config_(std::move(config)) {
    validateConfig(config_);
}

// ============================================================================
// Helpers
// ============================================================================

size_t ParallelExecutor::resolveThreads(
    size_t requested, const ParallelConfig& config) noexcept {
    const size_t t = (requested == 0) ? config.max_threads : requested;
    return std::max<size_t>(1, std::min(t, config.max_threads));
}

/**
 * @brief Group Key.
 * @param[in] e Input parameter.
 * @param[in] group_by Input parameter.
 * @return Return value.
 * @details Calls: empty(), getFieldAsString(), value_or(), std::to_string(), size().
 */
std::string ParallelExecutor::groupKey(
    const BaseEntity&             e,
    const std::vector<std::string>& group_by) {
    if (group_by.empty()) return {};
    // Length-prefixed encoding: "len:value|len:value|..."
    // The length prefix makes the encoding collision-free even when field
    // values contain the '|' separator character.
    std::string key = {};
    for (const auto& field : group_by) {
        if (!key.empty()) {
          key += '|';
        }
        auto v = e.getFieldAsString(field);
        const std::string& sv = v.value_or("");
        key += std::to_string(sv.size());
        key += ':';
        key += sv;
    }
    return key;
}

/**
 * @brief Merge Partial.
 * @param[in,out] dst Input/output parameter.
 * @param[in] src Input parameter.
 * @details Calls: std::min(), std::max().
 */
void ParallelExecutor::mergePartial(PartialMap& dst, const PartialMap& src) {
    for (const auto& [k, s] : src) {
        auto& d  = dst[k];
        d.sum   += s.sum;
        d.count += s.count;
        d.min    = std::min(d.min, s.min);
        d.max    = std::max(d.max, s.max);
    }
}

/**
 * @brief Finalise.
 * @param[in] p Input parameter.
 * @param[in] fn Input parameter.
 * @return Return value.
 * @details Implements finalise without additional internal calls.
 */
double ParallelExecutor::finalise(const PartialAgg& p, AggregateFunction fn) {
    switch (fn) {
        case AggregateFunction::Count: return p.count;
        case AggregateFunction::Sum:   return p.sum;
        case AggregateFunction::Avg:
            return (p.count > 0.0) ? (p.sum / p.count) : 0.0;
        case AggregateFunction::Min:
            return (p.count > 0.0) ? p.min : 0.0;
        case AggregateFunction::Max:
            return (p.count > 0.0) ? p.max : 0.0;
    }
    return 0.0; // unreachable
}

// ============================================================================
// Sequential helpers
// ============================================================================

/**
 * @brief Sequential Scan.
 * @param[in] input Input parameter.
 * @param[in] filter Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), filter(), push_back().
 */
ParallelExecutor::Table ParallelExecutor::sequentialScan(
    const Table& input, const FilterFn& filter) {
    Table out;
    out.reserve(input.size());
    for (const auto& e : input) {
        if (filter(e)) {
          out.push_back(e);
        }
    }
    return out;
}

/**
 * @brief Sequential Hash Join.
 * @param[in] left Input parameter.
 * @param[in] right Input parameter.
 * @param[in] spec Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), getFieldAsString(), emplace(), std::move(), equal_range(), THEMIS_WARN(), push_back().
 */
std::vector<ParallelExecutor::JoinTuple> ParallelExecutor::sequentialHashJoin(
    const Table& left, const Table& right, const JoinSpec& spec) {
    // Build phase: index right side by join key.
    std::unordered_multimap<std::string, const BaseEntity*> ht = {};

    ht.reserve(right.size());
    for (const auto& r : right) {
        auto key = r.getFieldAsString(spec.right_key);
        if (key) {
          ht.emplace(std::move(*key), &r);
        }
    }
    // Probe phase.
    std::vector<JoinTuple> out = {};

    for (const auto& l : left) {
        auto lkey = l.getFieldAsString(spec.left_key);
        if (!lkey) {
          continue;
        }
        auto [beg, end] = ht.equal_range(*lkey);
        for (auto it = beg; it != end; ++it) {
            // [W9-10-FIX: null_dereference — parallel_executor.cpp:201]
            // The hash table stores const BaseEntity* values.  Guard against
            // a null pointer before dereferencing to produce JoinTuple.
            if (!it->second) {
                THEMIS_WARN("ParallelExecutor::sequentialHashJoin: null BaseEntity* "
                            "in hash table for key='{}'; skipping", *lkey);
                continue;
            }
            out.push_back({l, *it->second});
        }
    }
    return out;
}

/**
 * @brief Sequential Aggregate.
 * @param[in] input Input parameter.
 * @param[in] spec Input parameter.
 * @return Return value.
 * @details Calls: groupKey(), getFieldAsDouble(), std::min(), std::max(), reserve(), size(), finalise().
 */
ParallelExecutor::AggregateResult ParallelExecutor::sequentialAggregate(
    const Table& input, const AggregateSpec& spec) {
    PartialMap partial;
    for (const auto& e : input) {
        const std::string gk = groupKey(e, spec.group_by);
        auto& p = partial[gk];
        if (spec.function == AggregateFunction::Count) {
            p.count += 1.0;
        } else {
            auto v = e.getFieldAsDouble(spec.field);
            if (!v) {
              continue;
            }
            p.sum   += *v;
            p.count += 1.0;
            p.min    = std::min(p.min, *v);
            p.max    = std::max(p.max, *v);
        }
    }
    AggregateResult result;
    result.reserve(partial.size());
    for (const auto& [k, p] : partial) {
        result[k] = finalise(p, spec.function);
    }
    return result;
}

// ============================================================================
// parallelScan
// ============================================================================

Result<ParallelExecutor::Table> ParallelExecutor::parallelScan(
    const Table&    input,
    const FilterFn& filter,
    size_t          num_threads) const {
    if (!filter) {
        return Err<Table>(errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
                          "parallelScan: filter must be callable");
    }

    const size_t n = input.size();
    const auto config = snapshotConfig();

    // Fall back to sequential path when parallelism is disabled, thread count
    // is 1, or the input fits inside a single morsel.
    const size_t threads = resolveThreads(num_threads, config);
    if (!config.enable_parallel_scan || threads <= 1 ||
        n <= config.morsel_size) {
        // [WAVE3B-FIX: null_dereference asymmetry — parallel_executor.cpp sequential path]
        // TBB path guards against empty/null input inside the morsel lambda.
        // Mirror that guard here so the sequential path is equally safe.
        if (input.empty()) return Ok(Table{});
        return Ok(sequentialScan(input, filter));
    }

    const size_t morsel  = config.morsel_size;
    const size_t nmors   = (n + morsel - 1) / morsel;
    /**
     * @brief Buckets.
     * @param[in] nmors Input parameter.
     * @return Return value.
     */
    std::vector<Table> buckets(nmors);
    std::vector<unsigned char> morsels_complete(nmors, 0);
    bool timed_out = false;

    tbb::task_arena arena(static_cast<int>(threads));
    arena.execute([&]() {
        tbb::task_group tg;
        for (size_t m = 0; m < nmors; ++m) {
            tg.run([&, m]() {
                // Defensive check: ensure input is not nullptr before dereferencing
                if (!input.data() || input.empty()) {
                    THEMIS_WARN("ParallelExecutor::parallelScan: null or empty input in morsel {}", m);
                    return;  // Early return for this morsel
                }
                
                const size_t start = m * morsel;
                const size_t end   = std::min(start + morsel, n);
                Table local;
                local.reserve(end - start);
                for (size_t i = start; i < end; ++i) {
                    if (filter(input[i])) {
                      local.push_back(input[i]);
                    }
                }
                buckets[m] = std::move(local);
                morsels_complete[m] = 1;
            });
        }
        if (!waitWithTimeout(tg, 5.0)) {
            timed_out = true;
        }
    });
    if (timed_out || std::find(morsels_complete.begin(), morsels_complete.end(), 0) != morsels_complete.end()) {
        return Err<Table>(errors::ErrorCode::ERR_QUERY_TIMEOUT,
                          "parallelScan: parallel task did not complete; partial results discarded");
    }

    // Merge morsel buckets (preserves input order across morsel boundaries).
    Table out;
    for (auto& b : buckets) {
        out.insert(out.end(),
                   std::make_move_iterator(b.begin()),
                   std::make_move_iterator(b.end()));
    }
    return Ok(std::move(out));
}

// ============================================================================
// parallelHashJoin
// ============================================================================

Result<std::vector<ParallelExecutor::JoinTuple>> ParallelExecutor::parallelHashJoin(
    const Table&    left,
    const Table&    right,
    const JoinSpec& spec,
    size_t          num_threads) const {
    if (spec.left_key.empty() || spec.right_key.empty()) {
        return Err<std::vector<JoinTuple>>(
            errors::ErrorCode::ERR_QUERY_INVALID_INPUT,
            "parallelHashJoin: join keys must not be empty");
    }

    const auto config = snapshotConfig();
    const size_t threads = resolveThreads(num_threads, config);
    if (!config.enable_parallel_join || threads <= 1) {
        return Ok(sequentialHashJoin(left, right, spec));
    }

    const size_t P      = threads;
    const size_t morsel = config.morsel_size;

    // ── Parallel partitioning ─────────────────────────────────────────────
    // Each morsel of left/right is processed by a separate TBB task that
    // writes into a per-morsel, per-partition sub-buffer (no locking needed).
    // After all tasks complete, the per-morsel buffers are merged sequentially.

    bool partition_timed_out = false;
    auto partitionRowsByHash = [&](const Table& rows, std::string_view key_field)
        -> std::vector<Table>
    {
        /**
         * @brief Parts.
         * @param[in] P Input parameter.
         * @return Return value.
         */
        std::vector<Table> parts(P);
        if (rows.empty()) {
          return parts;
        }

        const size_t n = rows.size();
        const size_t nmors = (n + morsel - 1) / morsel;

        // [morsel_idx][partition_idx]
        std::vector<std::vector<Table>> morsel_partitions(nmors, std::vector<Table>(P));
        std::vector<unsigned char> morsel_complete(nmors, 0);

        tbb::task_group tg;
        for (size_t m = 0; m < nmors; ++m) {
            tg.run([&, m]() {
                const size_t start = m * morsel;
                const size_t end   = std::min(start + morsel, n);
                for (size_t i = start; i < end; ++i) {
                    auto k = rows[i].getFieldAsString(key_field);
                    if (!k) {
                      continue;
                    }
                    const size_t slot = std::hash<std::string>{}(*k) % P;
                    morsel_partitions[m][slot].push_back(rows[i]);
                }
                morsel_complete[m] = 1;
            });
        }
        if (!waitWithTimeout(tg, 5.0) ||
            std::find(morsel_complete.begin(), morsel_complete.end(), 0) != morsel_complete.end()) {
            partition_timed_out = true;
            return std::vector<Table>{};
        }

        // Merge per-morsel buffers into global partitions.
        for (size_t p = 0; p < P; ++p) {
            for (size_t m = 0; m < nmors; ++m) {
                parts[p].insert(parts[p].end(),
                    std::make_move_iterator(morsel_partitions[m][p].begin()),
                    std::make_move_iterator(morsel_partitions[m][p].end()));
            }
        }
        return parts;
    };

    // Execute all parallel work (partitioning + join) inside a scoped arena
    // so the thread count is enforced by the TBB scheduler.
    tbb::task_arena arena(static_cast<int>(threads));

    std::vector<Table> left_parts;
    std::vector<Table> right_parts;
    std::vector<unsigned char> partition_work_complete(2, 0);
    arena.execute([&]() {
        left_parts  = partitionRowsByHash(left,  spec.left_key);
        partition_work_complete[0] = 1;
        right_parts = partitionRowsByHash(right, spec.right_key);
        partition_work_complete[1] = 1;
    });
    if (partition_timed_out ||
        std::find(partition_work_complete.begin(), partition_work_complete.end(), 0) != partition_work_complete.end()) {
        return Err<std::vector<JoinTuple>>(
            errors::ErrorCode::ERR_QUERY_TIMEOUT,
            "parallelHashJoin: partition task did not complete; partial join discarded");
    }

    /**
     * @brief Part results.
     * @param[in] P Input parameter.
     * @return Return value.
     */
    std::vector<std::vector<JoinTuple>> part_results(P);
    std::vector<unsigned char> parts_complete(P, 0);
    bool join_timed_out = false;

    arena.execute([&]() {
        tbb::task_group tg;
        for (size_t p = 0; p < P; ++p) {
            tg.run([&, p]() {
                part_results[p] = sequentialHashJoin(
                    left_parts[p], right_parts[p], spec);
                parts_complete[p] = 1;
            });
        }
        if (!waitWithTimeout(tg, 5.0)) {
            join_timed_out = true;
        }
    });
    if (join_timed_out ||
        std::find(parts_complete.begin(), parts_complete.end(), 0) != parts_complete.end()) {
        return Err<std::vector<JoinTuple>>(
            errors::ErrorCode::ERR_QUERY_TIMEOUT,
            "parallelHashJoin: join task did not complete; partial results discarded");
    }

    // Merge partition results.
    std::vector<JoinTuple> out = {};

    for (auto& pr : part_results) {
        out.insert(out.end(),
                   std::make_move_iterator(pr.begin()),
                   std::make_move_iterator(pr.end()));
    }
    return Ok(std::move(out));
}

// ============================================================================
// parallelAggregate
// ============================================================================

Result<ParallelExecutor::AggregateResult> ParallelExecutor::parallelAggregate(
    const Table&         input,
    const AggregateSpec& spec,
    size_t               num_threads) const {
    const size_t n = input.size();

    const auto config = snapshotConfig();
    const size_t threads = resolveThreads(num_threads, config);
    if (!config.enable_parallel_aggregate || threads <= 1 ||
        n <= config.morsel_size) {
        return Ok(sequentialAggregate(input, spec));
    }

    // Phase 1: compute per-morsel partial aggregates.
    const size_t morsel = config.morsel_size;
    const size_t nmors  = (n + morsel - 1) / morsel;
    /**
     * @brief Partials.
     * @param[in] nmors Input parameter.
     * @return Return value.
     */
    std::vector<PartialMap> partials(nmors);
    std::vector<unsigned char> morsels_complete(nmors, 0);
    bool timed_out = false;

    tbb::task_arena arena(static_cast<int>(threads));
    arena.execute([&]() {
        tbb::task_group tg;
        for (size_t m = 0; m < nmors; ++m) {
            tg.run([&, m]() {
                const size_t start = m * morsel;
                const size_t end   = std::min(start + morsel, n);
                PartialMap& pm = partials[m];
                for (size_t i = start; i < end; ++i) {
                    const BaseEntity& e = input[i];
                    const std::string gk = groupKey(e, spec.group_by);
                    auto& p = pm[gk];
                    if (spec.function == AggregateFunction::Count) {
                        p.count += 1.0;
                    } else {
                        auto v = e.getFieldAsDouble(spec.field);
                        if (!v) {
                          continue;
                        }
                        p.sum   += *v;
                        p.count += 1.0;
                        p.min    = std::min(p.min, *v);
                        p.max    = std::max(p.max, *v);
                    }
                }
                morsels_complete[m] = 1;
            });
        }
        if (!waitWithTimeout(tg, 5.0)) {
            timed_out = true;
        }
    });
    if (timed_out ||
        std::find(morsels_complete.begin(), morsels_complete.end(), 0) != morsels_complete.end()) {
        return Err<AggregateResult>(
            errors::ErrorCode::ERR_QUERY_TIMEOUT,
            "parallelAggregate: parallel task did not complete; partial aggregates discarded");
    }

    // Phase 2: merge all partial maps into a single map.
    PartialMap merged;
    for (auto& pm : partials) {
        mergePartial(merged, pm);
    }

    AggregateResult result;
    result.reserve(merged.size());
    for (const auto& [k, p] : merged) {
        result[k] = finalise(p, spec.function);
    }
    return Ok(std::move(result));
}

} // namespace themis
