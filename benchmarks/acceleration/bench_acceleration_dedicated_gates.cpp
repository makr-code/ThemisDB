// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file bench_acceleration_dedicated_gates.cpp
 * @brief Wave D dedicated benchmark gates for acceleration module hot paths.
 *
 * Gates ACC-BM-01..04 lock the acceptable performance envelope for the
 * acceleration module Wave D operability deliverables.
 *
 * Wave D Acceleration Benchmark Gates
 * ─────────────────────────────────────────────────────────────────────────────
 * ACC-BM-01  GPU→CPU fallback routing decision latency     ≤ 1 µs   (per-call)
 * ACC-BM-02  Kernel dispatch enqueue/dequeue latency       ≤ 1 µs   (per-call)
 * ACC-BM-03  CPU fallback executor throughput              ≥ 1 000 ops/sec
 * ACC-BM-04  Concurrent kernel dispatch (8 workers)        ≥ 500 ops/sec total
 *
 * @version 1.0.0
 * @see docs/operability/RUNBOOK_ACCELERATION.md
 * @see src/acceleration/ROADMAP.md — Wave D gate closure
 */

#include <benchmark/benchmark.h>

#include "acceleration/cpu_backend.h"
#include "acceleration/kernel_fallback_dispatcher.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace {

using themis::acceleration::ANNKernelFallbackDispatcher;
using themis::acceleration::CPUVectorBackend;
using themis::acceleration::RetryPolicy;

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// ACC-BM-01: GPU→CPU fallback routing decision ≤ 1 µs per call
// ─────────────────────────────────────────────────────────────────────────────
static void ACCBM01_FallbackRoutingDecision(benchmark::State& state) {
    CPUVectorBackend cpu_backend;
    ANNKernelFallbackDispatcher dispatcher(
        {}, cpu_backend.populateANNDispatch(), RetryPolicy{1, 0, 0, 1.0f});

    for (auto _ : state) {
        const auto dispatch = dispatcher.resolvedDispatch();
        benchmark::DoNotOptimize(dispatch.launchL2Distance);
    }
    state.SetLabel("ACC-BM-01: fallback routing ≤ 1 µs");
}
BENCHMARK(ACCBM01_FallbackRoutingDecision)
    ->Repetitions(5)
    ->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// ACC-BM-02: Kernel dispatch enqueue/dequeue latency ≤ 1 µs per call
// ─────────────────────────────────────────────────────────────────────────────
static void ACCBM02_KernelDispatchLatency(benchmark::State& state) {
    CPUVectorBackend cpu_backend;
    ANNKernelFallbackDispatcher dispatcher(
        {}, cpu_backend.populateANNDispatch(), RetryPolicy{1, 0, 0, 1.0f});
    const std::array<float, 4> query{1.0f, 2.0f, 3.0f, 4.0f};
    const std::array<float, 4> vector{2.0f, 3.0f, 4.0f, 5.0f};
    float distance = 0.0f;

    for (auto _ : state) {
        const int rc = dispatcher.launchL2Distance(
            query.data(), vector.data(), &distance, 1, 1, 4, nullptr);
        benchmark::DoNotOptimize(rc);
        benchmark::DoNotOptimize(distance);
    }
    state.SetLabel("ACC-BM-02: kernel dispatch ≤ 1 µs");
}
BENCHMARK(ACCBM02_KernelDispatchLatency)
    ->Repetitions(5)
    ->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// ACC-BM-03: CPU fallback executor throughput ≥ 1 000 ops/sec
// ─────────────────────────────────────────────────────────────────────────────
static void ACCBM03_CPUFallbackThroughput(benchmark::State& state) {
    CPUVectorBackend cpu_backend;
    const std::array<float, 4> query{1.0f, 2.0f, 3.0f, 4.0f};
    const std::array<float, 4> vector{2.0f, 3.0f, 4.0f, 5.0f};

    for (auto _ : state) {
        const auto distances = cpu_backend.computeDistances(
            query.data(), 1, 4, vector.data(), 1, true);
        benchmark::DoNotOptimize(distances);
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
    state.SetLabel("ACC-BM-03: CPU fallback ≥ 1 000 ops/sec");
}
BENCHMARK(ACCBM03_CPUFallbackThroughput)
    ->Repetitions(5)
    ->Unit(benchmark::kMicrosecond);

// ─────────────────────────────────────────────────────────────────────────────
// ACC-BM-04: Concurrent kernel dispatch ≥ 500 ops/sec (8 workers)
// ─────────────────────────────────────────────────────────────────────────────
static void ACCBM04_ConcurrentKernelDispatch(benchmark::State& state) {
    CPUVectorBackend cpu_backend;
    ANNKernelFallbackDispatcher dispatcher(
        {}, cpu_backend.populateANNDispatch(), RetryPolicy{1, 0, 0, 1.0f});
    std::atomic<uint64_t> total_ops{0};

    for (auto _ : state) {
        constexpr int kWorkers = 8;
        constexpr int kOps     = 256;
        std::vector<std::thread> workers;
        for (int w = 0; w < kWorkers; ++w) {
            workers.emplace_back([&, w]() {
                const std::array<float, 4> query{
                    static_cast<float>(w), 1.0f, 2.0f, 3.0f};
                const std::array<float, 4> vector{
                    static_cast<float>(w + 1), 2.0f, 3.0f, 4.0f};
                float distance = 0.0f;
                for (int i = 0; i < kOps; ++i) {
                    const int rc = dispatcher.launchL2Distance(
                        query.data(), vector.data(), &distance,
                        1, 1, 4, nullptr);
                    benchmark::DoNotOptimize(rc);
                    benchmark::DoNotOptimize(distance);
                    ++total_ops;
                }
            });
        }
        for (auto& t : workers) t.join();
        benchmark::DoNotOptimize(total_ops.load());
    }
    state.SetItemsProcessed(static_cast<int64_t>(total_ops.load()));
    state.SetLabel("ACC-BM-04: concurrent kernel dispatch ≥ 500 ops/sec");
}
BENCHMARK(ACCBM04_ConcurrentKernelDispatch)
    ->Repetitions(3)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();

BENCHMARK_MAIN();
