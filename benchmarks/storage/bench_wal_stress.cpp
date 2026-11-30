#include <benchmark/benchmark.h>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <atomic>

#include "../benchmark_cleanup.h"
#include "storage/rocksdb_wrapper.h"

namespace fs = std::filesystem;
using namespace themis;

namespace {

void runWalStress(benchmark::State& state, bool sync_on) {
    const int threads = static_cast<int>(state.range(0));
    const int batch = static_cast<int>(state.range(1));

    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    try {
        directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            fs::temp_directory_path(), sync_on ? "bench_wal_sync" : "bench_wal_nosync");
    } catch (const std::exception& error) {
        state.SkipWithError(std::string("Cannot create WAL benchmark directory: ") + error.what());
        return;
    }

    RocksDBWrapper::Config cfg;
    cfg.db_path = directory->path().string();
    cfg.enable_wal = sync_on;
    cfg.disable_wal_for_benchmark = !sync_on;

    RocksDBWrapper db(cfg);
    if (!db.open()) {
        state.SkipWithError("Failed to open RocksDB");
        return;
    }

    std::atomic<int64_t> counter{0};
    const std::string value(128, 'v');

    for (auto _ : state) {
        std::vector<std::thread> workers;
        workers.reserve(threads);
        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([&, t]() {
                for (int i = 0; i < batch; ++i) {
                    int64_t id = counter.fetch_add(1, std::memory_order_relaxed);
                    std::string key = "w" + std::to_string(id);
                    db.put(key, value);
                }
            });
        }
        for (auto& w : workers) {
          w.join();
        }
    }

    state.SetItemsProcessed(state.iterations() * threads * batch);
    db.close();
    std::error_code error;
    if (!directory->cleanup(error)) {
        const auto message = "Failed to clean WAL benchmark directory: " + error.message();
        state.SkipWithError(message);
    }
}

} // namespace

static void BM_WAL_Sync(benchmark::State& state) { runWalStress(state, true); }
static void BM_WAL_NoSync(benchmark::State& state) { runWalStress(state, false); }

BENCHMARK(BM_WAL_Sync)->Args({1,64})->Args({4,64})->Args({8,64})->Args({16,64})->UseRealTime();
BENCHMARK(BM_WAL_NoSync)->Args({1,64})->Args({4,64})->Args({8,64})->Args({16,64})->UseRealTime();

BENCHMARK_MAIN();
