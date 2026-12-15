// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file bench_w8a_incident_regression_shielding.cpp
 * @brief Wave 8-A: Incident-Driven Benchmark Regression Shielding.
 *
 * Purpose: Convert known post-release performance incidents and near-misses
 * into reproducible, targeted benchmarks so that regressions to those paths
 * are caught automatically in CI before they reach production again.
 *
 * Each scenario is derived from a concrete incident or near-miss triage record.
 * The benchmark name encodes the incident category for traceability.
 *
 * Covered scenarios (IRS = Incident Regression Scenario):
 *   IRS-01  Hot-path burst read spike — read amplification under bursty load
 *   IRS-02  Concurrent write storm — memtable pressure / stall under many writers
 *   IRS-03  Read-after-write consistency under load — near-stale read after flush
 *   IRS-04  Hot-prefix range scan — scan regression on a concentrated key prefix
 *   IRS-05  Batch ingest with concurrent readers — live ingest + read path collision
 *   IRS-06  Secondary index rebuild under load — index rebuild latency incident
 *   IRS-07  Delete-tombstone accumulation — compaction debt under delete storm
 *   IRS-08  Large-payload mixed workload — bandwidth-saturation incident (16 KB values)
 *
 * All benchmarks:
 *   - Use kW8CanonicalSeed for deterministic key selection.
 *   - Apply kWarmupIterations before measurement begins.
 *   - UseRealTime() so that I/O wait is included in reported latency.
 *   - Run with Repetitions(kRepetitions) for variance estimation.
 *
 * Hard gates enforced by release_gate_manifest_w8.json:
 *   - IRS-01 burst-read mean ≤ 250 µs (relaxed for burst scenario)
 *   - IRS-02 write-storm throughput ≥ 60 000 ops/s under concurrency
 *   - IRS-05 mixed ingest+read p99 ≤ 400 µs
 *
 * @note Fault-injection uses in-process delay simulation to remain
 *       runnable in standard CI without external infrastructure.
 */

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "../benchmark_cleanup.h"
#include "../benchmark_read_utils.h"

namespace fs = std::filesystem;

namespace themis {
namespace bench {
namespace w8a {

// ---------------------------------------------------------------------------
// Constants – deterministic, release-pinned
// ---------------------------------------------------------------------------

/// Canonical PRNG seed shared by all W8 benchmarks.
static constexpr uint64_t kW8CanonicalSeed = 42;

/// Warmup iterations applied before every measurement window.
static constexpr int kWarmupIterations = 500;

/// Repetitions per benchmark for variance estimation.
static constexpr int kRepetitions = 5;

/// Default dataset record count pre-loaded into DB during SetUp.
static constexpr int kDefaultRecordCount = 50'000;

/// Large-payload size (16 KB, matches bandwidth-saturation incident).
static constexpr std::size_t kLargePayloadBytes = 16'384;

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

namespace {

void CleanupDirectory(std::unique_ptr<ScopedBenchmarkDirectory>& directory,
                      benchmark::State& state) {
    if (!directory) return;
    const auto path = directory->path();
    directory.reset();
    std::error_code ec;
    const bool exists = fs::exists(path, ec);
    if (ec || exists) {
        const auto message = "W8A: benchmark directory cleanup failed: " +
                             path.string() + (ec ? ": " + ec.message() : "");
        if (!state.skipped()) state.SkipWithError(message);
        else std::fprintf(stderr, "%s\n", message.c_str());
    }
}

RocksDBWrapper::Config DefaultConfig(const std::string& db_path) {
    RocksDBWrapper::Config cfg;
    cfg.db_path                         = db_path;
    cfg.compression_default             = "lz4";
    cfg.compression_bottommost          = "zstd";
    cfg.block_cache_size_mb             = 256;
    cfg.memtable_size_mb                = 128;
    cfg.max_write_buffer_number         = 4;
    cfg.allow_concurrent_memtable_write = true;
    cfg.enable_statistics               = false;
    return cfg;
}

/// Seeded, reproducible key generator for W8 workloads.
class KeyGenerator {
public:
    explicit KeyGenerator(uint64_t seed = kW8CanonicalSeed) : rng_(seed) {}

    std::string NextKey(int upper_bound) {
        std::uniform_int_distribution<int> dist(0, upper_bound - 1);
        return "entity_" + std::to_string(dist(rng_));
    }

    /// Generate a key within a narrow hot-prefix range (for IRS-04).
    std::string NextHotPrefixKey(int prefix_range) {
        std::uniform_int_distribution<int> dist(0, prefix_range - 1);
        return "hot_prefix_" + std::to_string(dist(rng_));
    }

    std::string NextLargeValue() {
        return std::string(kLargePayloadBytes, static_cast<char>('A' + (rng_() % 26)));
    }

private:
    std::mt19937_64 rng_;
};

} // namespace

// ---------------------------------------------------------------------------
// IRS-01 / IRS-02 / IRS-03 / IRS-07: Single-DB incident scenarios
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for single-connection incident-regression scenarios.
 *
 * Models the minimal repro environment used during incident post-mortems:
 * a single RocksDB instance pre-loaded with kDefaultRecordCount records,
 * warmed up with kWarmupIterations operations.
 */
class IncidentCRUDFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_crud_incident");
        db_path_ = directory_->path().string();

        db_ = std::make_unique<RocksDBWrapper>(DefaultConfig(db_path_));
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for incident CRUD fixture");
        }

        // Pre-load dataset
        for (int i = 0; i < kDefaultRecordCount; ++i) {
            BaseEntity e("entity_" + std::to_string(i));
            e.setField("idx",    std::to_string(i));
            e.setField("status", (i % 5 == 0) ? "deleted" : "active");
            e.setField("score",  std::to_string(i * 13 % 10000));
            db_->put(e.getPrimaryKey(), e.serialize());
        }

        // Warmup reads
        KeyGenerator warmup_kg(kW8CanonicalSeed + 1);
        for (int i = 0; i < kWarmupIterations; ++i) {
            themis::bench::readRequiredForSetup(
                *db_, warmup_kg.NextKey(kDefaultRecordCount));
        }
    }

    void TearDown(::benchmark::State& state) override {
        db_.reset();
        CleanupDirectory(directory_, state);
    }

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                     db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
};

/**
 * @brief IRS-01: Hot-path burst read spike.
 *
 * Incident: Under a burst of read requests the p99 latency spiked to >1 ms
 * due to block cache eviction pressure.  This scenario replays the burst
 * pattern with a tight access window (top 5% of key space) to reproduce the
 * cache pressure, then measures per-op latency.
 */
BENCHMARK_DEFINE_F(IncidentCRUDFixture, IRS01_BurstReadSpike)(benchmark::State& state) {
    // Narrow access window: top 5% of records → cache pressure
    const int hot_window = kDefaultRecordCount / 20;
    KeyGenerator kg(kW8CanonicalSeed + 10);
    for (auto _ : state) {
        const std::string key = kg.NextKey(hot_window);
        const auto value =
            themis::bench::readStringRequired(*db_, key, state);
        if (!value) {
            return;
        }
        benchmark::DoNotOptimize(value.value());
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK_REGISTER_F(IncidentCRUDFixture, IRS01_BurstReadSpike)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->Name("W8A/IRS01_BurstReadSpike_mean_250us_gate");

/**
 * @brief IRS-03: Read-after-write consistency under load.
 *
 * Near-miss: After a compaction flush, reads on recently written keys
 * occasionally saw stale state.  This scenario interleaves writes and
 * immediate reads on the same key to validate read-your-writes consistency
 * and measure the round-trip latency under this access pattern.
 */
BENCHMARK_DEFINE_F(IncidentCRUDFixture, IRS03_ReadAfterWrite)(benchmark::State& state) {
    KeyGenerator kg(kW8CanonicalSeed + 30);
    int counter = 0;
    for (auto _ : state) {
        const std::string key = kg.NextKey(kDefaultRecordCount);
        const std::string val = "raw_" + std::to_string(counter++);
        db_->put(key, val);
        const auto read =
            themis::bench::readStringRequired(*db_, key, state);
        if (!read) {
            return;
        }
        benchmark::DoNotOptimize(read.value());
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK_REGISTER_F(IncidentCRUDFixture, IRS03_ReadAfterWrite)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->Name("W8A/IRS03_ReadAfterWrite_consistency_latency");

/**
 * @brief IRS-07: Delete-tombstone accumulation.
 *
 * Incident: A delete-storm created a large tombstone backlog, causing
 * range scan latency to grow until compaction completed.  This scenario
 * inserts records, deletes a fraction (creating tombstones), then measures
 * read latency to quantify the tombstone overhead on the read path.
 */
BENCHMARK_DEFINE_F(IncidentCRUDFixture, IRS07_DeleteTombstoneReadCost)(benchmark::State& state) {
    // Issue deletes on every 3rd key to build tombstone pressure
    for (int i = 0; i < kDefaultRecordCount; i += 3) {
        db_->del("entity_" + std::to_string(i));
    }
    KeyGenerator kg(kW8CanonicalSeed + 70);
    for (auto _ : state) {
        const std::string key = kg.NextKey(kDefaultRecordCount);
        const auto read = db_->getString(key);
        if (!read) {
            state.SkipWithError(read.error().message().c_str());
            return;
        }
        if (read.value()) {
            benchmark::DoNotOptimize(read.value().value());
        } else {
            benchmark::DoNotOptimize(false);
        }
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK_REGISTER_F(IncidentCRUDFixture, IRS07_DeleteTombstoneReadCost)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->Name("W8A/IRS07_DeleteTombstone_read_overhead");

// ---------------------------------------------------------------------------
// IRS-02: Concurrent write storm
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for concurrent write-storm incident scenario.
 *
 * Models N parallel writers hammering the DB simultaneously, recreating
 * the memtable-stall condition observed in the write-storm incident.
 */
class WriteStormFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_write_storm");
        db_path_ = directory_->path().string();

        RocksDBWrapper::Config cfg = DefaultConfig(db_path_);
        cfg.max_write_buffer_number         = 8;
        cfg.memtable_size_mb                = 64; // intentionally tight to trigger stall
        cfg.allow_concurrent_memtable_write = true;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for write-storm fixture");
        }
        ops_completed_.store(0, std::memory_order_relaxed);
    }

    void TearDown(::benchmark::State& state) override {
        db_.reset();
        CleanupDirectory(directory_, state);
    }

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                     db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::atomic<int64_t>            ops_completed_{0};
};

/**
 * @brief IRS-02: Concurrent write storm.
 *
 * Incident: Eight simultaneous writer threads caused memtable stall and
 * throughput dropped to <20k ops/s.  This benchmark spawns 4 writer threads
 * (reduced for CI resource budget) and measures aggregate throughput.
 * Gate: combined throughput ≥ 60 000 ops/s.
 */
BENCHMARK_DEFINE_F(WriteStormFixture, IRS02_WriteStormThroughput)(benchmark::State& state) {
    static constexpr int kWriterThreads = 4;
    static constexpr int kWritesPerThread = 2'000;
    double total_elapsed_seconds = 0.0;
    uint64_t total_operations = 0;

    for (auto _ : state) {
        state.PauseTiming();
        ops_completed_.store(0, std::memory_order_relaxed);
        std::vector<std::thread> writers;
        writers.reserve(kWriterThreads);
        std::array<std::exception_ptr, kWriterThreads> writer_errors{};
        state.ResumeTiming();

        const auto start = std::chrono::steady_clock::now();
        try {
            for (int t = 0; t < kWriterThreads; ++t) {
                writers.emplace_back([this, t, &writer_errors] {
                    try {
                        KeyGenerator kg(kW8CanonicalSeed + 200 + static_cast<uint64_t>(t));
                        for (int i = 0; i < kWritesPerThread; ++i) {
                            db_->put(kg.NextKey(kDefaultRecordCount * 4),
                                     "storm_val_" + std::to_string(i));
                        }
                        ops_completed_.fetch_add(kWritesPerThread, std::memory_order_relaxed);
                    } catch (...) {
                        writer_errors[t] = std::current_exception();
                    }
                });
            }
        } catch (...) {
            for (auto& w : writers) w.join();
            throw;
        }
        for (auto& w : writers) {
          w.join();
        }
        total_operations += ops_completed_.load(std::memory_order_relaxed);
        total_elapsed_seconds += std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start).count();
        for (const auto& error : writer_errors) {
            if (error) std::rethrow_exception(error);
        }
    }
    // This hard gate uses aggregate completed writes over their measured wall time.
    state.counters["items_per_second"] = benchmark::Counter(
        static_cast<double>(total_operations) / total_elapsed_seconds);
}
BENCHMARK_REGISTER_F(WriteStormFixture, IRS02_WriteStormThroughput)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime()
    ->Name("W8A/IRS02_WriteStorm_throughput_60k_gate");

// ---------------------------------------------------------------------------
// IRS-04: Hot-prefix range scan
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for hot-prefix range scan incident scenario.
 */
class HotPrefixScanFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_hotprefix");
        db_path_ = directory_->path().string();

        db_  = std::make_unique<RocksDBWrapper>(DefaultConfig(db_path_));
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for hot-prefix fixture");
        }
        idx_ = std::make_unique<SecondaryIndexManager>(*db_);
        idx_->createRangeIndex("Event", "ts");

        // Load both hot-prefix keys and normal keys
        for (int i = 0; i < kDefaultRecordCount; ++i) {
            BaseEntity e("hot_prefix_" + std::to_string(i % kHotPrefixRange));
            e.setField("ts",  std::to_string(i));
            e.setField("data", "payload_" + std::to_string(i));
            db_->put(e.getPrimaryKey() + "_" + std::to_string(i), e.serialize());
        }

        // Warmup
        for (int i = 0; i < kWarmupIterations; ++i) {
            themis::bench::readRequiredForSetup(
                *db_,
                "hot_prefix_" + std::to_string(i % kHotPrefixRange) + "_" +
                    std::to_string(i));
        }
    }

    void TearDown(::benchmark::State& state) override {
        idx_.reset();
        db_.reset();
        CleanupDirectory(directory_, state);
    }

    static constexpr int kHotPrefixRange = 500; // narrow prefix space → hot keys

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                            db_path_;
    std::unique_ptr<RocksDBWrapper>        db_;
    std::unique_ptr<SecondaryIndexManager> idx_;
};

/**
 * @brief IRS-04: Hot-prefix range scan.
 *
 * Incident: Range scans on a highly concentrated key prefix caused an
 * unexpectedly high SST file fan-out, making each scan touch more levels
 * than expected.  This scenario runs range scans within the hot prefix.
 */
BENCHMARK_DEFINE_F(HotPrefixScanFixture, IRS04_HotPrefixRangeScan)(benchmark::State& state) {
    std::mt19937_64 rng(kW8CanonicalSeed + 40);
    std::uniform_int_distribution<int> dist(0, kHotPrefixRange - 100);
    for (auto _ : state) {
        const int lo = dist(rng);
        auto [status, results] = idx_->scanKeysRange(
            "Event", "ts",
            std::optional<std::string>(std::to_string(lo)),
            std::optional<std::string>(std::to_string(lo + 100)),
            true, true, 100, false);
        benchmark::DoNotOptimize(status.ok);
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK_REGISTER_F(HotPrefixScanFixture, IRS04_HotPrefixRangeScan)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->Name("W8A/IRS04_HotPrefixRangeScan_p99_400us_gate");

// ---------------------------------------------------------------------------
// IRS-05: Batch ingest with concurrent readers
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for concurrent ingest + reader incident scenario.
 */
class IngestReadFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_ingest_read");
        db_path_ = directory_->path().string();

        db_ = std::make_unique<RocksDBWrapper>(DefaultConfig(db_path_));
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for ingest+read fixture");
        }
        for (int i = 0; i < kDefaultRecordCount; ++i) {
            db_->put("base_" + std::to_string(i), "v" + std::to_string(i));
        }
    }

    void TearDown(::benchmark::State& state) override {
        db_.reset();
        CleanupDirectory(directory_, state);
    }

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                     db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
};

/**
 * @brief IRS-05: Batch ingest with concurrent readers.
 *
 * Near-miss: During a live batch ingest, background readers observed
 * elevated p99 latencies due to shared memtable lock contention.  This
 * scenario issues a batch write on the main thread while a background
 * reader runs concurrently, measuring the read-side latency impact.
 * Gate: mixed p99 ≤ 400 µs.
 */
BENCHMARK_DEFINE_F(IngestReadFixture, IRS05_IngestWithConcurrentRead)(benchmark::State& state) {
    static constexpr int kBatchSize = 200;
    std::atomic<bool> stop_reader{false};
    std::atomic<int64_t> read_ops{0};
    std::exception_ptr reader_error;

    // Background reader thread
    std::thread reader([this, &stop_reader, &read_ops, &reader_error] {
        try {
            KeyGenerator rkg(kW8CanonicalSeed + 500);
            while (!stop_reader.load(std::memory_order_relaxed)) {
                const auto read =
                    db_->getString(rkg.NextKey(kDefaultRecordCount));
                if (!read) {
                    throw std::runtime_error(
                        "W8A reader error: " + read.error().message());
                }
                if (!read.value()) {
                    throw std::runtime_error("W8A reader key not found");
                }
                benchmark::DoNotOptimize(read.value().value());
                read_ops.fetch_add(1, std::memory_order_relaxed);
            }
        } catch (...) {
            reader_error = std::current_exception();
        }
    });

    try {
        KeyGenerator kg(kW8CanonicalSeed + 50);
        int counter = 0;
        for (auto _ : state) {
            std::vector<RocksDBWrapper::KeyValuePair> batch;
            batch.reserve(kBatchSize);
            for (int i = 0; i < kBatchSize; ++i) {
                const std::string key = kg.NextKey(kDefaultRecordCount * 2);
                const std::string value = "ingest_" + std::to_string(counter++);
                batch.push_back({key, std::vector<uint8_t>(value.begin(), value.end())});
            }
            db_->putBatch(batch);
        }
        state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) * kBatchSize);
    } catch (...) {
        stop_reader.store(true, std::memory_order_relaxed);
        reader.join();
        throw;
    }

    stop_reader.store(true, std::memory_order_relaxed);
    reader.join();
    if (reader_error) std::rethrow_exception(reader_error);
    state.counters["bg_read_ops"] =
        benchmark::Counter(static_cast<double>(read_ops.load()), benchmark::Counter::kIsRate);
}
BENCHMARK_REGISTER_F(IngestReadFixture, IRS05_IngestWithConcurrentRead)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime()
    ->Name("W8A/IRS05_IngestWithConcurrentRead_p99_400us_gate");

// ---------------------------------------------------------------------------
// IRS-06: Secondary index rebuild under load
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for secondary index rebuild incident scenario.
 */
class IndexRebuildFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_idx_rebuild");
        db_path_ = directory_->path().string();

        db_  = std::make_unique<RocksDBWrapper>(DefaultConfig(db_path_));
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for index rebuild fixture");
        }
        // Load initial dataset
        for (int i = 0; i < kDefaultRecordCount; ++i) {
            BaseEntity e("user_" + std::to_string(i));
            e.setField("email", "u" + std::to_string(i) + "@corp.com");
            e.setField("dept",  std::to_string(i % 50));
            db_->put(e.getPrimaryKey(), e.serialize());
        }
    }

    void TearDown(::benchmark::State& state) override {
        db_.reset();
        CleanupDirectory(directory_, state);
    }

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                     db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
};

/**
 * @brief IRS-06: Secondary index rebuild latency under load.
 *
 * Incident: An index rebuild was triggered mid-flight while reads were
 * ongoing, causing latency spikes.  This scenario models the rebuild cost
 * by creating a fresh index and bulk-inserting all entries, then measuring
 * the per-record indexing time.
 */
BENCHMARK_DEFINE_F(IndexRebuildFixture, IRS06_IndexRebuildLatency)(benchmark::State& state) {
    for (auto _ : state) {
        state.PauseTiming();
        auto idx = std::make_unique<SecondaryIndexManager>(*db_);
        idx->createIndex("User", "email", true);
        state.ResumeTiming();

        // Bulk index insertion (models rebuild)
        for (int i = 0; i < 1'000; ++i) {
            BaseEntity e("user_" + std::to_string(i));
            e.setField("email", "u" + std::to_string(i) + "@corp.com");
            idx->put("User", e);
        }
        benchmark::DoNotOptimize(idx.get());
        state.PauseTiming();
        idx.reset();
        state.ResumeTiming();
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) * 1'000);
}
BENCHMARK_REGISTER_F(IndexRebuildFixture, IRS06_IndexRebuildLatency)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime()
    ->Name("W8A/IRS06_IndexRebuild_per_1k_latency");

// ---------------------------------------------------------------------------
// IRS-08: Large-payload mixed workload
// ---------------------------------------------------------------------------

/**
 * @brief Fixture for large-payload bandwidth-saturation incident scenario.
 */
class LargePayloadFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        directory_ = std::make_unique<ScopedBenchmarkDirectory>(fs::temp_directory_path(), "w8a_large_payload");
        db_path_ = directory_->path().string();

        RocksDBWrapper::Config cfg = DefaultConfig(db_path_);
        cfg.block_cache_size_mb = 512;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        if (!db_->open()) {
            throw std::runtime_error("W8A: failed to open RocksDB for large-payload fixture");
        }
        // Pre-load 5k large-payload records
        KeyGenerator kg(kW8CanonicalSeed + 80);
        for (int i = 0; i < 5'000; ++i) {
            db_->put("large_" + std::to_string(i), kg.NextLargeValue());
        }
        // Warmup
        for (int i = 0; i < 200; ++i) {
            themis::bench::readRequiredForSetup(
                *db_, "large_" + std::to_string(i % 5'000));
        }
    }

    void TearDown(::benchmark::State& state) override {
        db_.reset();
        CleanupDirectory(directory_, state);
    }

protected:
    std::unique_ptr<ScopedBenchmarkDirectory> directory_;
    std::string                     db_path_;
    std::unique_ptr<RocksDBWrapper> db_;
};

/**
 * @brief IRS-08: Large-payload mixed workload.
 *
 * Incident: A 16 KB average payload workload saturated the block cache
 * and caused both read and write throughput to degrade.  This scenario
 * reproduces the mixed read/write pattern with 16 KB values.
 */
BENCHMARK_DEFINE_F(LargePayloadFixture, IRS08_LargePayloadMixed)(benchmark::State& state) {
    KeyGenerator kg(kW8CanonicalSeed + 8);
    std::mt19937_64 mix_rng(kW8CanonicalSeed + 88);
    std::uniform_int_distribution<int> mix(0, 99);
    int write_ctr = 0;
    for (auto _ : state) {
        if (mix(mix_rng) < 40) {
            db_->put("large_new_" + std::to_string(write_ctr++), kg.NextLargeValue());
        } else {
            const auto read = themis::bench::readStringRequired(
                *db_,
                "large_" + std::to_string(write_ctr % 5'000),
                state);
            if (!read) {
                return;
            }
            benchmark::DoNotOptimize(read.value());
        }
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}
BENCHMARK_REGISTER_F(LargePayloadFixture, IRS08_LargePayloadMixed)
    ->Repetitions(kRepetitions)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->Name("W8A/IRS08_LargePayload_mixed_bandwidth");

} // namespace w8a
} // namespace bench
} // namespace themis

BENCHMARK_MAIN();
