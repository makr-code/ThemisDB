// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file bench_chimera_dedicated_gates.cpp
 * @brief In-process CHIMERA helper microbenchmarks (CH-BM-01..CH-BM-04).
 *
 * Measures local router/merge stubs only. These cases are not database
 * measurements, product performance results, or release gates.
 *
 * ## Benchmark families
 *
 * ### CH-BM-01 — Stub query-routing throughput (8-thread)
 *
 * ### CH-BM-02 — Stub fallback invocation latency
 *
 * ### CH-BM-03 — Stub dispatch decision latency
 *
 * ### CH-BM-04 — Stub merge calculation (100 values)
 *
 * @see src/chimera/ROADMAP.md — benchmark-harness scope
 */

// SIMULATION NOTE: In-process stubs isolate helper overhead; they do not
// represent database behavior and must not be used in product code.

#include <benchmark/benchmark.h>

#include <atomic>
#include <cstdint>
#include <numeric>
#include <vector>

// ─────────────────────────────────────────────────────────────────────────────
// Stub primitives
// ─────────────────────────────────────────────────────────────────────────────

namespace {

struct RouterStub {
    std::atomic<uint64_t> counter{0};

    bool route(uint64_t query_id) {
        counter.fetch_add(1, std::memory_order_relaxed);
        (void)query_id;
        return true;
    }
    void fallback(uint64_t query_id) {
        (void)query_id;
        counter.fetch_add(1, std::memory_order_relaxed);
    }
};

inline double stubMerge(const std::vector<double>& rows) {
    return std::accumulate(rows.begin(), rows.end(), 0.0) / static_cast<double>(rows.size());
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// CH-BM-01: Hybrid query routing throughput
// ─────────────────────────────────────────────────────────────────────────────

static void BM_CH_BM_01_HybridQueryThroughput(benchmark::State& state) {
    RouterStub router;
    uint64_t id = 0;
    for (auto _ : state) {
        router.route(id++);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK(BM_CH_BM_01_HybridQueryThroughput)
    ->Threads(8)
    ->MinTime(1.0)
    ->UseRealTime();

// ─────────────────────────────────────────────────────────────────────────────
// CH-BM-02: Fallback path invocation latency
// ─────────────────────────────────────────────────────────────────────────────

static void BM_CH_BM_02_FallbackLatency(benchmark::State& state) {
    RouterStub router;
    uint64_t id = 0;
    for (auto _ : state) {
        router.fallback(id++);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK(BM_CH_BM_02_FallbackLatency)
    ->MinTime(1.0)
    ->UseRealTime();

// ─────────────────────────────────────────────────────────────────────────────
// CH-BM-03: Router dispatch decision latency
// ─────────────────────────────────────────────────────────────────────────────

static void BM_CH_BM_03_DispatchDecision(benchmark::State& state) {
    RouterStub router;
    uint64_t id = 0;
    for (auto _ : state) {
        bool ok = router.route(id++);
        benchmark::DoNotOptimize(ok);
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK(BM_CH_BM_03_DispatchDecision)
    ->MinTime(1.0)
    ->UseRealTime();

// ─────────────────────────────────────────────────────────────────────────────
// CH-BM-04: Result merge overhead (100-row)
// ─────────────────────────────────────────────────────────────────────────────

static void BM_CH_BM_04_ResultMerge(benchmark::State& state) {
    std::vector<double> rows(100);
    for (std::size_t i = 0; i < rows.size(); ++i) rows[i] = static_cast<double>(i + 1);
    for (auto _ : state) {
        double result = stubMerge(rows);
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK(BM_CH_BM_04_ResultMerge)
    ->MinTime(1.0)
    ->UseRealTime();

BENCHMARK_MAIN();
