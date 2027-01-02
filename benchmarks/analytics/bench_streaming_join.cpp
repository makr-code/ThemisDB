/**
 * @file bench_streaming_join.cpp
 * @brief Direct streaming join build/probe workloads with deterministic inputs.
 *
 * Arguments: distinct build keys, duplicates per key, logical probe rows.
 * Baseline: 1024/1/256; hot-key fanout: 1/128/64; high cardinality:
 * 65536/1/1024. Storage reserves exceed logical rows. Probe setup, interval
 * sorting warmup, output checks and destruction are excluded from probe time.
 * Build cases time addBuildBatch only, excluding construction/destruction.
 * These component microbenchmarks do not establish production-consumer SLOs.
 */

#include <benchmark/benchmark.h>
#include "analytics/streaming_join.h"

#include <cstdint>
#include <memory>
#include <string>

namespace {
using namespace themisdb::analytics;

ColumnBatch buildBatch(int64_t keys, int64_t fanout) {
    const auto rows = static_cast<size_t>(keys * fanout);
    ColumnBatch batch(rows + 1024);
    auto id = std::make_shared<Column>("id", ColumnType::Int64);
    auto ts = std::make_shared<Column>("ts", ColumnType::Int64);
    auto value = std::make_shared<Column>("build_value", ColumnType::Int64);
    id->reserve(rows + 1024);
    ts->reserve(rows + 1024);
    value->reserve(rows + 1024);
    for (int64_t key = 0; key < keys; ++key) {
        for (int64_t d = 0; d < fanout; ++d) {
            id->appendInt64(key);
            ts->appendInt64(key);
            value->appendInt64(key * fanout + d);
        }
    }
    batch.addColumn(id);
    batch.addColumn(ts);
    batch.addColumn(value);
    return batch;
}

ColumnBatch probeBatch(int64_t keys, int64_t rows) {
    ColumnBatch batch(static_cast<size_t>(rows + 1024));
    auto id = std::make_shared<Column>("id", ColumnType::Int64);
    auto ts = std::make_shared<Column>("ts", ColumnType::Int64);
    auto value = std::make_shared<Column>("probe_value", ColumnType::Int64);
    for (int64_t row = 0; row < rows; ++row) {
        id->appendInt64(row % keys);
        ts->appendInt64(row % keys);
        value->appendInt64(row);
    }
    batch.addColumn(id);
    batch.addColumn(ts);
    batch.addColumn(value);
    return batch;
}

HashJoin::Config hashConfig() {
    HashJoin::Config cfg;
    cfg.join_keys = {"id"};
    cfg.build_select = {"id", "build_value"};
    return cfg;
}

IntervalJoin::Config intervalConfig() {
    IntervalJoin::Config cfg;
    cfg.join_keys = {"id"};
    cfg.time_column = "ts";
    cfg.build_select = {"id", "build_value"};
    // Exact-time windows avoid an accidental full-buffer scan in the
    // high-cardinality case. Every probe batch includes timestamp zero,
    // so repeated probes retain the entire build state under current pruning.
    return cfg;
}

void counters(benchmark::State& state, bool probe) {
    const auto build_rows = state.range(0) * state.range(1);
    const auto output_rows = probe ? state.range(2) * state.range(1) : 0;
    state.counters["build_rows"] = static_cast<double>(build_rows);
    state.counters["distinct_keys"] = static_cast<double>(state.range(0));
    state.counters["fanout"] = static_cast<double>(state.range(1));
    state.counters["probe_rows"] = probe ? static_cast<double>(state.range(2)) : 0.0;
    state.counters["output_rows"] = static_cast<double>(output_rows);
    state.counters["retained_build_rows"] = static_cast<double>(build_rows);
    state.SetItemsProcessed(state.iterations() * (probe ? state.range(2) : build_rows));
    if (probe) {
        state.counters["output_rows_per_second"] = benchmark::Counter(
            static_cast<double>(state.iterations()) * static_cast<double>(output_rows),
            benchmark::Counter::kIsRate);
    }
}

void BM_HashJoin_Build(benchmark::State& state) {
    const auto build = buildBatch(state.range(0), state.range(1));
    for (auto _ : state) {
        state.PauseTiming();
        auto join = std::make_unique<HashJoin>(hashConfig());
        state.ResumeTiming();
        bool accepted = join->addBuildBatch(build);
        benchmark::DoNotOptimize(accepted);
        state.PauseTiming();
        if (!accepted || join->buildSideSize() != build.rowCount()) {
            state.SkipWithError("HashJoin build state mismatch");
        }
        join.reset();
        state.ResumeTiming();
    }
    counters(state, false);
}

void BM_IntervalJoin_Build(benchmark::State& state) {
    const auto build = buildBatch(state.range(0), state.range(1));
    for (auto _ : state) {
        state.PauseTiming();
        auto join = std::make_unique<IntervalJoin>(intervalConfig());
        state.ResumeTiming();
        join->addBuildBatch(build);
        benchmark::ClobberMemory();
        state.PauseTiming();
        if (join->buildSideSize() != build.rowCount()) {
            state.SkipWithError("IntervalJoin build state mismatch");
        }
        join.reset();
        state.ResumeTiming();
    }
    counters(state, false);
}

void BM_HashJoin_Probe(benchmark::State& state) {
    const auto build = buildBatch(state.range(0), state.range(1));
    const auto probe = probeBatch(state.range(0), state.range(2));
    HashJoin join(hashConfig());
    if (!join.addBuildBatch(build)) {
        state.SkipWithError("HashJoin build rejected");
        return;
    }
    const auto expected = static_cast<size_t>(state.range(2) * state.range(1));
    // Same warmup policy for both joins, outside benchmark iteration timing.
    if (join.probe(probe).rowCount() != expected) {
        state.SkipWithError("HashJoin warmup mismatch");
        return;
    }
    for (auto _ : state) {
        auto result = join.probe(probe);
        benchmark::DoNotOptimize(result);
        state.PauseTiming();
        if (result.rowCount() != expected || join.buildSideSize() != build.rowCount()) {
            state.SkipWithError("HashJoin probe/state mismatch");
        }
        result = ColumnBatch{};
        state.ResumeTiming();
    }
    counters(state, true);
}

void BM_IntervalJoin_Probe(benchmark::State& state) {
    const auto build = buildBatch(state.range(0), state.range(1));
    const auto probe = probeBatch(state.range(0), state.range(2));
    IntervalJoin join(intervalConfig());
    join.addBuildBatch(build);
    const auto expected = static_cast<size_t>(state.range(2) * state.range(1));
    // Initial sort and allocation warmup are intentionally not timed.
    if (join.probe(probe).rowCount() != expected) {
        state.SkipWithError("IntervalJoin warmup mismatch");
        return;
    }
    for (auto _ : state) {
        auto result = join.probe(probe);
        benchmark::DoNotOptimize(result);
        state.PauseTiming();
        if (result.rowCount() != expected || join.buildSideSize() != build.rowCount()) {
            state.SkipWithError("IntervalJoin probe/state mismatch");
        }
        result = ColumnBatch{};
        state.ResumeTiming();
    }
    counters(state, true);
}

BENCHMARK(BM_HashJoin_Build)->Args({1024, 1, 256})->Args({1, 128, 64})->Args({65536, 1, 1024});
BENCHMARK(BM_HashJoin_Probe)->Args({1024, 1, 256})->Args({1, 128, 64})->Args({65536, 1, 1024});
BENCHMARK(BM_IntervalJoin_Build)->Args({1024, 1, 256})->Args({1, 128, 64})->Args({65536, 1, 1024});
BENCHMARK(BM_IntervalJoin_Probe)->Args({1024, 1, 256})->Args({1, 128, 64})->Args({65536, 1, 1024});

} // namespace
