#include "../bench_fixtures.h"
#include "../benchmark_cleanup.h"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "Psapi.lib")
#elif defined(__linux__)
#include <fstream>
#include <unistd.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;
constexpr size_t kBoundedEntityCount = 256;

themis::BaseEntity makeEntity(size_t id, std::string_view value_prefix) {
    const std::string pk = "entity-" + std::to_string(id);
    themis::BaseEntity entity(pk);
    entity.setField("value", std::string(value_prefix) + std::to_string(id));
    return entity;
}

std::optional<uint64_t> currentProcessRssBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(
            GetCurrentProcess(), &counters, sizeof(counters))) {
        return std::nullopt;
    }
    return counters.WorkingSetSize;
#elif defined(__linux__)
    std::ifstream statm("/proc/self/statm");
    uint64_t resident_pages = 0;
    statm >> resident_pages >> resident_pages;
    if (!statm) {
        return std::nullopt;
    }
    return resident_pages * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
#else
    return std::nullopt;
#endif
}

class PeakRssMonitor {
public:
    PeakRssMonitor()
        : baseline_(currentProcessRssBytes()),
          peak_(baseline_.value_or(0)),
          thread_([this] {
              while (!stop_.load(std::memory_order_acquire)) {
                  const auto rss = currentProcessRssBytes();
                  if (rss && *rss > peak_.load(std::memory_order_relaxed)) {
                      peak_.store(*rss, std::memory_order_relaxed);
                  }
                  std::this_thread::sleep_for(std::chrono::milliseconds(1));
              }
          }) {}

    ~PeakRssMonitor() {
        stop_.store(true, std::memory_order_release);
        thread_.join();
    }

    void record(benchmark::State& state) {
        const auto final_rss = currentProcessRssBytes();
        if (baseline_ && final_rss) {
            peak_.store(
                std::max(peak_.load(std::memory_order_relaxed), *final_rss),
                std::memory_order_relaxed);
            state.counters["rss_monitor_available"] = 1;
            state.counters["peak_process_rss_bytes"] =
                static_cast<double>(peak_.load(std::memory_order_relaxed));
            state.counters["peak_process_rss_delta_bytes"] =
                static_cast<double>(
                    peak_.load(std::memory_order_relaxed) > *baseline_
                        ? peak_.load(std::memory_order_relaxed) - *baseline_
                        : 0);
        } else {
            state.counters["rss_monitor_available"] = 0;
        }
    }

private:
    std::optional<uint64_t> baseline_;
    std::atomic<uint64_t> peak_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

class RebuildResourceFixture : public benchmark::Fixture {
public:
    void SetUp(const benchmark::State& state) override {
        entity_count_ = static_cast<size_t>(state.range(0));
        directory_ = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            std::filesystem::current_path(), "bench_index_rebuild_bounded");

        themis::RocksDBWrapper::Config config;
        config.db_path = directory_->path().string();
        config.block_cache_size_mb = 8;
        config.memtable_size_mb = 8;
        config.enable_blobdb = false;
        config.enable_statistics = false;
        db_ = std::make_unique<themis::RocksDBWrapper>(config);
        if (!db_->open()) {
            throw std::runtime_error("failed to open bounded rebuild database");
        }
        index_ = std::make_unique<themis::SecondaryIndexManager>(*db_);
        const auto created = index_->createIndex("bench", "value");
        if (!created.ok) {
            throw std::runtime_error(
                "failed to create benchmark index: " + created.message);
        }
        for (size_t i = 0; i < entity_count_; ++i) {
            const auto status = index_->put("bench", makeEntity(i, "old-"));
            if (!status.ok) {
                throw std::runtime_error(
                    "failed to seed benchmark entity: " + status.message);
            }
        }
    }

    void TearDown(const benchmark::State& state) override {
        if (state.thread_index() != 0) {
            return;
        }
        index_.reset();
        db_.reset();
        std::error_code error;
        if (!directory_->cleanup(error)) {
            throw std::runtime_error(
                "bounded rebuild benchmark cleanup failed: " + error.message());
        }
    }

protected:
    [[nodiscard]] size_t countPrefix(std::string_view prefix) const {
        size_t count = 0;
        const auto result =
            db_->scanPrefix(prefix, [&count](std::string_view, std::string_view) {
                ++count;
                return true;
            });
        if (!result) {
            throw std::runtime_error(
                "bounded rebuild prefix scan failed: " +
                result.error().message());
        }
        return count;
    }

    void rewritePrimaryValues(std::string_view value_prefix) {
        for (size_t i = 0; i < entity_count_; ++i) {
            const auto entity = makeEntity(i, value_prefix);
            if (!db_->put(
                    themis::KeySchema::makeRelationalKey(
                        "bench", entity.getPrimaryKey()),
                    entity.serialize())) {
                throw std::runtime_error(
                    "failed to rewrite benchmark primary value");
            }
        }
    }

    void requireStatus(
        const themis::SecondaryIndexManager::Status& status,
        std::string_view operation) {
        if (!status.ok) {
            throw std::runtime_error(
                std::string(operation) + " failed: " + status.message);
        }
    }

    static double elapsedMilliseconds(Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(
                   Clock::now() - start)
            .count();
    }

    size_t entity_count_ = 0;
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::SecondaryIndexManager> index_;
};

BENCHMARK_DEFINE_F(RebuildResourceFixture, BoundedRebuildResources)
(benchmark::State& state) {
    for (auto _ : state) {
        const bool online = state.range(1) != 0;
        rewritePrimaryValues("rebuilt-");
        const auto live_before = countPrefix("idx:bench:value:");
        PeakRssMonitor memory;
        const auto started = Clock::now();
        const auto status = online
            ? index_->rebuildIndexOnline("bench", "value", 25)
            : index_->rebuildIndex("bench", "value");
        requireStatus(status, online ? "online rebuild" : "offline rebuild");
        const double elapsed_ms = elapsedMilliseconds(started);
        memory.record(state);

        // Logical entry proxy only: one shadow put, one live delete, one
        // shadow-to-live put, and one shadow delete per generated entry.
        // It intentionally excludes WAL, memtable, SST and compaction I/O.
        const double logical_writes =
            static_cast<double>(live_before + 3 * entity_count_);
        const auto live_after = countPrefix("idx:bench:value:");
        const auto shadow_after = countPrefix("__rb__:idx:bench:value:");
        if (live_after != entity_count_ || shadow_after != 0) {
            throw std::runtime_error(
                "bounded rebuild did not publish exactly one complete generation");
        }
        state.counters["mode_online"] = online ? 1.0 : 0.0;
        state.counters["entities"] = static_cast<double>(entity_count_);
        state.counters["live_entries_before"] =
            static_cast<double>(live_before);
        state.counters["live_entries_after"] = static_cast<double>(live_after);
        state.counters["shadow_entries_after"] =
            static_cast<double>(shadow_after);
        state.counters["logical_write_entries_proxy"] = logical_writes;
        state.counters["write_amplification_proxy"] =
            logical_writes / entity_count_;
        state.counters["elapsed_ms"] = elapsed_ms;
        state.counters["tracked_memory_available"] = 0;
        state.SetItemsProcessed(entity_count_);
    }
}
BENCHMARK_REGISTER_F(RebuildResourceFixture, BoundedRebuildResources)
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 0})
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 1})
    ->Unit(benchmark::kMillisecond)
    ->Iterations(1);

BENCHMARK_DEFINE_F(RebuildResourceFixture, BoundedCancellationRetry)
(benchmark::State& state) {
    for (auto _ : state) {
        const bool online = state.range(1) != 0;
        rewritePrimaryValues("retry-");
        PeakRssMonitor memory;
        const auto started = Clock::now();
        auto progress = [](size_t done, size_t) { return done < 32; };
        const auto cancelled = online
            ? index_->rebuildIndexOnline("bench", "value", 0, progress)
            : index_->rebuildIndex("bench", "value", progress);
        const double cancellation_elapsed_ms = elapsedMilliseconds(started);
        if (cancelled.ok) {
            throw std::runtime_error(
                "bounded cancellation callback did not stop rebuild");
        }
        if (countPrefix("idx:bench:value:s%3Aold-") == 0) {
            throw std::runtime_error(
                "cancelled rebuild replaced the published generation");
        }
        const auto preserved_old_entries =
            countPrefix("idx:bench:value:s%3Aold-");

        const auto retry_started = Clock::now();
        const auto retried = online
            ? index_->rebuildIndexOnline("bench", "value", 25)
            : index_->rebuildIndex("bench", "value");
        requireStatus(retried, online ? "online retry" : "offline retry");
        memory.record(state);
        const auto live_after_retry = countPrefix("idx:bench:value:");
        const auto shadow_after_retry =
            countPrefix("__rb__:idx:bench:value:");
        if (preserved_old_entries != entity_count_ ||
            live_after_retry != entity_count_ || shadow_after_retry != 0) {
            throw std::runtime_error(
                "bounded cancellation/retry did not preserve then republish");
        }

        state.counters["mode_online"] = online ? 1.0 : 0.0;
        state.counters["entities"] = static_cast<double>(entity_count_);
        state.counters["cancelled_preserved_old_entries"] =
            static_cast<double>(preserved_old_entries);
        state.counters["live_entries_after_retry"] =
            static_cast<double>(live_after_retry);
        state.counters["shadow_entries_after_retry"] =
            static_cast<double>(shadow_after_retry);
        state.counters["cancellation_elapsed_ms"] = cancellation_elapsed_ms;
        state.counters["retry_elapsed_ms"] =
            elapsedMilliseconds(retry_started);
        state.counters["tracked_memory_available"] = 0;
        state.SetItemsProcessed(2 * entity_count_);
    }
}
BENCHMARK_REGISTER_F(RebuildResourceFixture, BoundedCancellationRetry)
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 0})
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 1})
    ->Unit(benchmark::kMillisecond)
    ->Iterations(1);

BENCHMARK_DEFINE_F(RebuildResourceFixture, BoundedConcurrentWriterFence)
(benchmark::State& state) {
    for (auto _ : state) {
        const bool online = state.range(1) != 0;
        rewritePrimaryValues("fenced-");
        std::future<themis::SecondaryIndexManager::Status> writer;
        bool writer_fenced = false;
        bool writer_started = false;
        auto progress = [&](size_t, size_t) {
            if (!writer_started) {
                writer_started = true;
                writer = std::async(std::launch::async, [this] {
                    return index_->put(
                        "bench", makeEntity(entity_count_, "concurrent-"));
                });
                writer_fenced =
                    writer.wait_for(std::chrono::milliseconds(10)) ==
                    std::future_status::timeout;
            }
            return true;
        };

        PeakRssMonitor memory;
        const auto started = Clock::now();
        const auto rebuild = online
            ? index_->rebuildIndexOnline("bench", "value", 0, progress)
            : index_->rebuildIndex("bench", "value", progress);
        requireStatus(
            rebuild, online ? "online fenced rebuild" : "offline fenced rebuild");
        const auto write_status = writer.get();
        requireStatus(write_status, "concurrent writer");
        memory.record(state);
        const auto live_after_writer = countPrefix("idx:bench:value:");
        const auto shadow_after_writer =
            countPrefix("__rb__:idx:bench:value:");
        if (!writer_fenced || live_after_writer != entity_count_ + 1 ||
            shadow_after_writer != 0) {
            throw std::runtime_error(
                "bounded rebuild writer fence did not hold through publication");
        }

        state.counters["mode_online"] = online ? 1.0 : 0.0;
        state.counters["writer_fenced"] = writer_fenced ? 1.0 : 0.0;
        state.counters["live_entries_after_writer"] =
            static_cast<double>(live_after_writer);
        state.counters["shadow_entries_after_writer"] =
            static_cast<double>(shadow_after_writer);
        state.counters["elapsed_ms"] = elapsedMilliseconds(started);
        state.counters["tracked_memory_available"] = 0;
        state.SetItemsProcessed(entity_count_);
    }
}
BENCHMARK_REGISTER_F(RebuildResourceFixture, BoundedConcurrentWriterFence)
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 0})
    ->Args({static_cast<int64_t>(kBoundedEntityCount), 1})
    ->Unit(benchmark::kMillisecond)
    ->Iterations(1);

}  // namespace

BENCHMARK_MAIN();
