/**
 * @file bench_streaming_window.cpp
 * @brief Analytics workload fixtures and streaming window runtime-limit benchmarks.
 *
 * Covers the Q3 2026 roadmap item: "hardening of streaming and distributed runtime limits
 * under sustained load" (src/analytics/ROADMAP.md).
 *
 * Benchmarks:
 *   - BM_TumblingWindow_IngestThroughput      – baseline throughput, 1 M records
 *   - BM_TumblingWindow_SustainedLoad_Bounded – same with max_open_windows=10 (eviction overhead)
 *   - BM_TumblingWindow_FlushLatency          – flush() latency with N open windows
 *   - BM_SlidingWindow_IngestThroughput       – baseline throughput
 *   - BM_SlidingWindow_RecordLimitDrop        – throughput with max_records_per_window enforced
 *   - BM_SessionWindow_IngestThroughput       – baseline throughput, multi-key
 *   - BM_SessionWindow_BoundedSessions        – throughput with max_open_sessions=50 (eviction)
 *   - BM_DeterministicColumnarGroupBy         – in-memory columnar GROUP BY
 *   - BM_DeterministicKeyedSessions           – keyed session ingestion and flush
 *   - BM_DeterministicMultiShardDispatchAndMerge – concurrent shard dispatch and merge
 *
 * Measurement hygiene:
 *   - Canonical seed: 42
 *   - No file I/O; all data in-memory
 *   - UseRealTime() for all benchmarks (wall-clock; scheduler jitter amortised over 1 M ops)
 */

#include <benchmark/benchmark.h>

#include <analytics/columnar_execution.h>
#include <analytics/distributed_analytics.h>
#include <analytics/streaming_window.h>

#include <atomic>
#include <chrono>
#include <random>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

// ═══════════════════════════════════════════════════════════
// Constants
// ═══════════════════════════════════════════════════════════

constexpr uint64_t kCanonicalSeed     = 42;
constexpr int64_t  kNumRecords        = 1'000'000;
constexpr int      kNumPartitionKeys  = 100;
constexpr int64_t  kFixtureRows       = 4096;
constexpr int64_t  kFixtureKeys       = 64;
constexpr int64_t  kFixtureShards     = 4;

// ═══════════════════════════════════════════════════════════
// Test Data Generation
// ═══════════════════════════════════════════════════════════

/**
 * @brief Generates a fixed set of @p n stream records spread over @p span_minutes minutes,
 *        using @p num_keys distinct partition keys.
 *
 * The canonical seed (42) guarantees deterministic, reproducible workloads across runs.
 *
 * @param n           Number of records to generate.
 * @param span_minutes Time span in minutes covered by the records.
 * @param num_keys    Number of distinct partition keys.
 * @return Vector of StreamRecord with monotonically advancing event times.
 */
std::vector<themisdb::analytics::StreamRecord> makeRecords(int64_t n,
                                                           int     span_minutes = 60,
                                                           int     num_keys     = kNumPartitionKeys) {
    using namespace std::chrono;
    std::mt19937_64 rng(kCanonicalSeed);

    const auto    base    = system_clock::time_point{};
    const int64_t span_us = static_cast<int64_t>(span_minutes) * 60LL * 1'000'000LL;

    std::vector<themisdb::analytics::StreamRecord> records;
    records.reserve(static_cast<size_t>(n));

    for (int64_t i = 0; i < n; ++i) {
        themisdb::analytics::StreamRecord r;
        const int64_t offset_us = (n > 0 && span_us > 0) ? ((i * span_us) / n) : 0;
        r.event_time     = base + microseconds(offset_us);
        r.partition_key  = "key_" + std::to_string(static_cast<int>(rng() % static_cast<uint64_t>(num_keys)));
        r.set("value", static_cast<double>(rng() % 10000) / 100.0);
        records.push_back(std::move(r));
    }
    return records;
}

static void BM_DeterministicColumnarGroupBy(benchmark::State &state) {
    using namespace themisdb::analytics;
    ColumnBatch batch;
    auto key = std::make_shared<Column>("key", ColumnType::Int64);
    auto value = std::make_shared<Column>("value", ColumnType::Double);
    for (int64_t i = 0; i < kFixtureRows; ++i) {
        key->appendInt64(i % kFixtureKeys);
        value->appendDouble(1.0);
    }
    batch.addColumn(key);
    batch.addColumn(value);
    AggregateOperator aggregate({{"total", "value", AggregateSpec::Function::Sum, {"key"}}});

    for (auto _ : state) {
        auto result = aggregate.execute(batch);
        state.PauseTiming();
        const auto keys = result.getColumn("key");
        const auto totals = result.getColumn("total");
        std::unordered_set<int64_t> seen;
        bool valid = result.rowCount() == static_cast<size_t>(kFixtureKeys) && keys && totals;
        if (valid) {
            for (size_t i = 0; i < result.rowCount(); ++i) {
                const auto group = std::get<int64_t>(keys->get(i));
                valid = valid && group >= 0 && group < kFixtureKeys &&
                        seen.insert(group).second &&
                        std::get<double>(totals->get(i)) == kFixtureRows / kFixtureKeys;
            }
        }
        state.ResumeTiming();
        if (!valid) {
            state.SkipWithError("columnar fixture produced incorrect group totals");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * kFixtureRows);
    state.counters["rows"] = kFixtureRows;
    state.counters["source_rows"] = kFixtureRows;
    state.counters["cardinality"] = kFixtureKeys;
    state.counters["concurrency"] = 1;
    state.SetLabel("fixture=analytics-v1; columnar GROUP BY; in-memory");
}
BENCHMARK(BM_DeterministicColumnarGroupBy)->UseRealTime();

static void BM_DeterministicKeyedSessions(benchmark::State &state) {
    using namespace themisdb::analytics;
    using namespace std::chrono;
    std::vector<StreamRecord> records;
    std::unordered_set<std::string> expected_keys;
    records.reserve(kFixtureRows);
    for (int64_t i = 0; i < kFixtureRows; ++i) {
        StreamRecord record;
        record.event_time = system_clock::time_point{} + seconds(1) + microseconds(i);
        record.partition_key = "key_" + std::to_string(i % kFixtureKeys);
        expected_keys.insert(record.partition_key);
        records.push_back(std::move(record));
    }
    for (auto _ : state) {
        SessionWindowConfig cfg;
        cfg.gap = hours(1);
        cfg.session_expiry_check_interval_ms = hours(1);
        uint64_t sessions = 0;
        std::unordered_set<std::string> seen;
        bool valid = true;
        auto window = createSessionWindow(cfg);
        window->setResultCallback([&](WindowResult result) {
            ++sessions;
            valid = valid && expected_keys.count(result.partition_key) == 1 &&
                    seen.insert(result.partition_key).second &&
                    result.record_count == kFixtureRows / kFixtureKeys;
        });
        for (const auto &record : records) {
            valid = window->ingest(record) && valid;
        }
        window->flush();
        const auto stats = window->getStats();
        if (!valid || sessions != kFixtureKeys || stats.records_ingested != kFixtureRows ||
            stats.records_dropped != 0) {
            state.SkipWithError("keyed fixture lost records or produced incorrect sessions");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * kFixtureRows);
    state.counters["rows"] = kFixtureRows;
    state.counters["source_rows"] = kFixtureRows;
    state.counters["cardinality"] = kFixtureKeys;
    state.counters["concurrency"] = 1;
    state.SetLabel("fixture=analytics-v1; keyed sessions; in-memory");
}
BENCHMARK(BM_DeterministicKeyedSessions)->UseRealTime();

class DeterministicShardExecutor final
    : public themisdb::analytics::ShardQueryExecutor {
public:
    themis::analytics::OLAPResult execute(
        const std::string &,
        const themis::analytics::OLAPQuery &) override {
        const int current = active_.fetch_add(1, std::memory_order_relaxed) + 1;
        auto peak = peak_.load(std::memory_order_relaxed);
        while (peak < current &&
               !peak_.compare_exchange_weak(peak, current, std::memory_order_relaxed)) {
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        active_.fetch_sub(1, std::memory_order_relaxed);

        themis::analytics::OLAPResult partial;
        partial.columns = {"key", "total"};
        for (int64_t key = 0; key < kFixtureKeys; ++key) {
            themis::analytics::OLAPResult::Row row;
            row.values["key"] = std::to_string(key);
            row.values["total"] =
                static_cast<double>(kFixtureRows / kFixtureShards / kFixtureKeys);
            partial.rows.push_back(std::move(row));
        }
        partial.total_rows = kFixtureKeys;
        partial.grand_totals["total"] = kFixtureRows / kFixtureShards;
        return partial;
    }

    int peakConcurrency() const {
        return peak_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<int> active_{0};
    std::atomic<int> peak_{0};
};

static void BM_DeterministicMultiShardDispatchAndMerge(benchmark::State &state) {
    using themisdb::analytics::DistributedAnalyticsSharding;

    const auto hardware_threads = std::thread::hardware_concurrency();
    const int64_t available_workers =
        hardware_threads == 0 ? 1 : std::min<int64_t>(hardware_threads, 16);
    const int64_t effective_concurrency = std::min(kFixtureShards, available_workers);
    DistributedAnalyticsSharding::Config config;
    config.enable_circuit_breaker = false;
    config.max_parallel_shards = kFixtureShards;
    config.retry_config.max_retries = 0;
    config.shard_execution_timeout_ms = 1000;
    auto coordinator = std::make_shared<DistributedAnalyticsSharding>(config);
    auto executor = std::make_shared<DeterministicShardExecutor>();
    for (int64_t shard = 0; shard < kFixtureShards; ++shard) {
        coordinator->addShard("fixture-" + std::to_string(shard), executor);
    }

    themis::analytics::OLAPQuery query;
    query.collection = "analytics_fixture";
    query.tenant_id = "benchmark";
    query.dimensions.push_back({"key", "", true});
    themis::analytics::Measure measure;
    measure.name = "total";
    measure.field = "value";
    measure.function = themis::analytics::Measure::Function::Sum;
    query.measures.push_back(measure);

    std::unordered_set<std::string> expected_keys;
    for (int64_t key = 0; key < kFixtureKeys; ++key) {
        expected_keys.insert(std::to_string(key));
    }

    for (auto _ : state) {
        const auto distributed = coordinator->executeDistributed(query);
        const auto &result = distributed.merged;
        state.PauseTiming();
        std::unordered_set<std::string> seen;
        const auto grand_total = result.grand_totals.find("total");
        bool valid = distributed.total_shards == static_cast<size_t>(kFixtureShards) &&
                     distributed.successful_shards == static_cast<size_t>(kFixtureShards) &&
                     distributed.failure_class == "none" &&
                     result.rows.size() == static_cast<size_t>(kFixtureKeys) &&
                     grand_total != result.grand_totals.end() && grand_total->second == kFixtureRows;
        for (const auto &row : result.rows) {
            const auto key = row.values.find("key");
            const auto total = row.values.find("total");
            if (key == row.values.end() || total == row.values.end() ||
                !std::holds_alternative<std::string>(key->second) ||
                !std::holds_alternative<double>(total->second)) {
                valid = false;
                break;
            }
            const auto &name = std::get<std::string>(key->second);
            valid = expected_keys.count(name) == 1 && seen.insert(name).second &&
                    std::get<double>(total->second) == kFixtureRows / kFixtureKeys && valid;
        }
        state.ResumeTiming();
        if (!valid) {
            state.SkipWithError("multi-shard fixture produced incorrect group totals");
            break;
        }
    }
    const auto peak_concurrency = executor->peakConcurrency();
    if (peak_concurrency < 1 || peak_concurrency > effective_concurrency) {
        state.SkipWithError("multi-shard fixture did not exercise concurrent dispatch");
    }
    state.SetItemsProcessed(state.iterations() * kFixtureShards * kFixtureKeys);
    state.counters["rows"] = kFixtureRows;
    state.counters["source_rows"] = kFixtureRows;
    state.counters["partial_rows"] = kFixtureShards * kFixtureKeys;
    state.counters["cardinality"] = kFixtureKeys;
    state.counters["concurrency"] = kFixtureShards;
    state.counters["configured_concurrency"] = kFixtureShards;
    state.counters["effective_concurrency"] = effective_concurrency;
    state.counters["observed_peak_concurrency"] = peak_concurrency;
    state.counters["synthetic_shard_delay_ms"] = 1;
    state.counters["shards"] = kFixtureShards;
    state.SetLabel("fixture=analytics-v1; multi-shard dispatch and merge; in-memory fixture executors");
}
BENCHMARK(BM_DeterministicMultiShardDispatchAndMerge)->UseRealTime();

// ═══════════════════════════════════════════════════════════
// TumblingWindow benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * @brief Baseline throughput: 1 M records into a TumblingWindow without record/window limits.
 */
static void BM_TumblingWindow_IngestThroughput(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords);

    for (auto _ : state) {
        TumblingWindowConfig cfg;
        cfg.size = std::chrono::minutes(1);

        auto win = createTumblingWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_TumblingWindow_IngestThroughput)->UseRealTime()->Unit(benchmark::kMillisecond);

/**
 * @brief Sustained load with max_open_windows=10: measures overhead of window eviction
 *        when the open window count is bounded.
 */
static void BM_TumblingWindow_SustainedLoad_Bounded(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords);

    for (auto _ : state) {
        TumblingWindowConfig cfg;
        cfg.size             = std::chrono::minutes(1);
        cfg.max_open_windows = 10;

        auto win = createTumblingWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_TumblingWindow_SustainedLoad_Bounded)->UseRealTime()->Unit(benchmark::kMillisecond);

/**
 * @brief Flush latency with N open windows: measures the cost of a full flush()
 *        when there are many open windows pending.
 *
 * Parameterised over window count (8, 64, 512) to show latency scaling.
 */
static void BM_TumblingWindow_FlushLatency(benchmark::State &state) {
    using namespace themisdb::analytics;
    using namespace std::chrono;

    const int64_t window_count = state.range(0);
    // Use a 10-second window size; spread records so we open window_count distinct windows.
    const auto    window_size  = seconds(10);

    auto base = system_clock::now();

    for (auto _ : state) {
        state.PauseTiming();

        TumblingWindowConfig cfg;
        cfg.size = window_size;
        // Keep the entire fixture open until the measured flush.
        cfg.watermark.max_out_of_orderness = window_size * window_count;
        cfg.watermark.idle_timeout = milliseconds(0);

        auto win = createTumblingWindow(cfg);

        // Ingest one record per window slot to open exactly window_count windows.
        bool accepted = true;
        for (int64_t i = 0; i < window_count; ++i) {
            themisdb::analytics::StreamRecord r;
            r.event_time    = base + seconds(i * 10);
            r.partition_key = "key_0";
            r.set("value", static_cast<double>(i));
            accepted = win->ingest(r) && accepted;
        }
        const auto before = win->getStats();
        if (!accepted ||
            before.windows_opened - before.windows_closed != static_cast<uint64_t>(window_count)) {
            state.ResumeTiming();
            state.SkipWithError("Flush fixture did not retain the requested open windows");
            break;
        }

        state.ResumeTiming();
        win->flush();
        state.PauseTiming();
        const auto after = win->getStats();
        if (after.windows_closed != before.windows_closed + static_cast<uint64_t>(window_count)) {
            state.ResumeTiming();
            state.SkipWithError("Flush did not close the requested windows");
            break;
        }
        win.reset();
        state.ResumeTiming();
    }
}
BENCHMARK(BM_TumblingWindow_FlushLatency)
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond)
    ->Iterations(10)
    ->Arg(8)
    ->Arg(64)
    ->Arg(512);

// ═══════════════════════════════════════════════════════════
// SlidingWindow benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * @brief Baseline throughput for SlidingWindow without limits.
 */
static void BM_SlidingWindow_IngestThroughput(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords);

    for (auto _ : state) {
        SlidingWindowConfig cfg;
        cfg.size  = std::chrono::minutes(5);
        cfg.slide = std::chrono::minutes(1);

        auto win = createSlidingWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_SlidingWindow_IngestThroughput)->UseRealTime()->Unit(benchmark::kMillisecond);

/**
 * @brief Throughput with max_records_per_window enforced:
 *        measures drop-path overhead when every window is already full.
 */
static void BM_SlidingWindow_RecordLimitDrop(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords);

    for (auto _ : state) {
        SlidingWindowConfig cfg;
        cfg.size                   = std::chrono::minutes(5);
        cfg.slide                  = std::chrono::minutes(1);
        cfg.max_records_per_window = 100; // Small cap — most records will be dropped after initial fill.

        auto win = createSlidingWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_SlidingWindow_RecordLimitDrop)->UseRealTime()->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// SessionWindow benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * @brief Baseline throughput for SessionWindow with many partition keys.
 */
static void BM_SessionWindow_IngestThroughput(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords, 60, kNumPartitionKeys);

    for (auto _ : state) {
        SessionWindowConfig cfg;
        cfg.gap = std::chrono::seconds(30);

        auto win = createSessionWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_SessionWindow_IngestThroughput)->UseRealTime()->Unit(benchmark::kMillisecond);

/**
 * @brief Bounded sessions throughput: max_open_sessions=50 forces eviction of the oldest
 *        session when the 101st key arrives.  Measures eviction path overhead.
 */
static void BM_SessionWindow_BoundedSessions(benchmark::State &state) {
    using namespace themisdb::analytics;

    const auto records = makeRecords(kNumRecords, 60, kNumPartitionKeys);

    for (auto _ : state) {
        SessionWindowConfig cfg;
        cfg.gap              = std::chrono::seconds(30);
        cfg.max_open_sessions = 50; // Half the distinct keys — frequent eviction.

        auto win = createSessionWindow(cfg);
        for (const auto &r : records) {
            win->ingest(r);
        }
        benchmark::DoNotOptimize(win->getStats());
    }

    state.SetItemsProcessed(state.iterations() * kNumRecords);
}
BENCHMARK(BM_SessionWindow_BoundedSessions)->UseRealTime()->Unit(benchmark::kMillisecond);

} // namespace

BENCHMARK_MAIN();
