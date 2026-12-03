// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file bench_chimera_adapter.cpp
 * @brief In-process CHIMERA adapter microbenchmarks.
 *
 * Measures local adapter operations only. The default adapter uses in-process
 * state; these cases do not measure a live database or qualify a product release.
 *
 * ## Benchmark families
 *
 * ### CHM-01..03 — Adapter lifecycle operations
 *   CHM-01  ThemisDBAdapter::connect() local state transition
 *   CHM-02  ThemisDBAdapter::executeQuery() in-process query path
 *   CHM-03  ThemisDBAdapter::disconnect() cleanup
 *
 * ### CHM-04..05 — Batch operations
 *   CHM-04  ThemisDBAdapter::executeBatch() with 100 operations
 *   CHM-05  ThemisDBAdapter::transaction lifecycle (commit)
 *
 * ### CHM-06 — Error recovery
 *   CHM-06  ThemisDBAdapter error handling and retry logic
 *
 * ## Measurement limits
 *
 * Numeric thresholds are not enforced here. Results must not be compared with
 * live-backend measurements or treated as release acceptance evidence.
 *
 * @see src/chimera/ROADMAP.md — benchmark-harness scope
 * @see include/chimera/themisdb_adapter.hpp — adapter interface
 */

#include <benchmark/benchmark.h>

#include "chimera/themisdb_adapter.hpp"
#include "chimera/database_adapter.hpp"

#include <memory>
#include <string>
#include <vector>

using namespace chimera;

// ============================================================================
// Constants — deterministic, release-pinned
// ============================================================================

/// Canonical seed for all Chimera benchmarks.
static constexpr uint64_t kChimeraCanonicalSeed = 42;

/// Repetitions per benchmark for variance estimation.
static constexpr int kRepetitions = 5;

// ============================================================================
// Fixtures
// ============================================================================

class ChimeraAdapterFixture : public benchmark::Fixture {
protected:
    std::unique_ptr<ThemisDBAdapter> adapter_;

    void SetUp(const ::benchmark::State& /*state*/) override {
        adapter_ = std::make_unique<ThemisDBAdapter>();
        const auto connect_result = adapter_->connect("themisdb://benchmark.localhost:5432/themisdb_bench");
        benchmark::DoNotOptimize(connect_result);
    }

    void TearDown(const ::benchmark::State& /*state*/) override {
        if (adapter_) {
            const auto disconnect_result = adapter_->disconnect();
            benchmark::DoNotOptimize(disconnect_result);
        }
        adapter_.reset();
    }
};

// ============================================================================
// CHM-01: ThemisDBAdapter::connect() local state transition
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM01_ConnectWithPooling)
(benchmark::State& state) {
    for (auto _ : state) {
        auto connect_result = adapter_->connect("themisdb://benchmark.localhost:5432/themisdb_bench");
        benchmark::DoNotOptimize(connect_result);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM01_ConnectWithPooling)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(100)
    ->UseRealTime();

// ============================================================================
// CHM-02: ThemisDBAdapter::execute_query() in-process query path
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM02_ExecuteQuery)
(benchmark::State& state) {
    std::string query = "SELECT * FROM test_table WHERE id = 1";

    for (auto _ : state) {
        auto result = adapter_->execute_query(query, {});
        benchmark::DoNotOptimize(result);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM02_ExecuteQuery)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(500)
    ->UseRealTime();

// ============================================================================
// CHM-03: ThemisDBAdapter::disconnect() local cleanup
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM03_Disconnect)
(benchmark::State& state) {
    for (auto _ : state) {
        const auto connect_result = adapter_->connect("themisdb://benchmark.localhost:5432/themisdb_bench");
        benchmark::DoNotOptimize(connect_result);
        const auto disconnect_result = adapter_->disconnect();
        benchmark::DoNotOptimize(disconnect_result);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM03_Disconnect)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(200)
    ->UseRealTime();

// ============================================================================
// CHM-04: 100 sequential in-process query calls
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM04_ExecuteBatch)
(benchmark::State& state) {
    std::vector<std::string> queries;

    for (int i = 0; i < 100; ++i) {
        queries.push_back("INSERT INTO test_table VALUES (" + std::to_string(i) + ")");
    }

    for (auto _ : state) {
        for (const auto& q : queries) {
            auto result = adapter_->execute_query(q, {});
            benchmark::DoNotOptimize(result);
        }
    }
    state.SetItemsProcessed(state.iterations() * 100);
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM04_ExecuteBatch)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(10)
    ->UseRealTime();

// ============================================================================
// CHM-05: Local transaction-context lifecycle
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM05_TransactionCommit)
(benchmark::State& state) {
    for (auto _ : state) {
        auto tx_result = adapter_->begin_transaction({});
        benchmark::DoNotOptimize(tx_result);
        if (tx_result.is_ok()) {
            const auto tx_id = tx_result.value.value();
            auto exec_result = adapter_->execute_query("INSERT INTO test_table VALUES (1)", {});
            benchmark::DoNotOptimize(exec_result);
            auto commit_result = adapter_->commit_transaction(tx_id);
            benchmark::DoNotOptimize(commit_result);
        }
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM05_TransactionCommit)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(50)
    ->UseRealTime();

// ============================================================================
// CHM-06: In-process adapter error handling
// ============================================================================

BENCHMARK_DEFINE_F(ChimeraAdapterFixture, CHM06_ErrorHandling)
(benchmark::State& state) {
    for (auto _ : state) {
        try {
            auto result = adapter_->execute_query("INVALID QUERY", {});
            benchmark::DoNotOptimize(result);
        } catch (const std::exception& e) {
            benchmark::DoNotOptimize(e);
        }
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK_REGISTER_F(ChimeraAdapterFixture, CHM06_ErrorHandling)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(kRepetitions)
    ->Iterations(1000)
    ->UseRealTime();
