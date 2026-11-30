#include <benchmark/benchmark.h>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <stdexcept>

#include "../benchmark_cleanup.h"
#include "storage/rocksdb_wrapper.h"

namespace fs = std::filesystem;
using namespace themis;

namespace {

void runContentionBench(benchmark::State& state, bool overlapping_keys) {
    const int threads = static_cast<int>(state.range(0));
    const int key_domain = overlapping_keys ? 16 : threads * 64; // small domain causes lock contention

    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    try {
        directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            fs::temp_directory_path(), overlapping_keys ? "bench_lock_overlap" : "bench_lock_disjoint");
    } catch (const std::exception& error) {
        state.SkipWithError(std::string("Cannot create lock benchmark directory: ") + error.what());
        return;
    }

    RocksDBWrapper::Config cfg;
    cfg.db_path = directory->path().string();
    cfg.enable_wal = true;
    cfg.disable_wal_for_benchmark = false;
    cfg.write_policy = RocksDBWrapper::Config::WritePolicy::WritePrepared;
    cfg.allow_concurrent_memtable_write = true;

    RocksDBWrapper db(cfg);
    if (!db.open()) {
        state.SkipWithError("Failed to open RocksDB");
        return;
    }

    const std::vector<uint8_t> value(64, 'x');
    std::atomic<int64_t> retries{0};

    for (auto _ : state) {
        std::vector<std::thread> workers;
        workers.reserve(threads);
        std::atomic<bool> failed{false};
        std::vector<std::string> errors(threads);

        for (int t = 0; t < threads; ++t) {
            workers.emplace_back([&, t]() {
                try {
                    bool committed = false;
                    for (int attempt = 0; attempt < 64 && !committed; ++attempt) {
                        auto txn = db.beginTransaction();
                        if (!txn || !txn->isActive()) {
                            throw std::runtime_error("Failed to begin transaction");
                        }
                        bool written = true;
                        for (int i = 0; i < 64; ++i) {
                            // Use a common lock order; a concurrent commit can still
                            // invalidate this transaction's snapshot.
                            int key_id = overlapping_keys ? (i % key_domain) : (t * 1000000 + i);
                            std::string key = "lc_" + std::to_string(key_id);
                            if (!txn->put(key, value)) {
                                written = false;
                                break;
                            }
                        }
                        // The wrapper uses single-phase commit (skip_prepare=true).
                        committed = written && txn->commit();
                        if (!committed) {
                            txn->rollback();
                            retries.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                    if (!committed) {
                        throw std::runtime_error("Transaction failed after 64 attempts");
                    }
                } catch (const std::exception& error) {
                    errors[t] = error.what();
                    failed.store(true);
                }
            });
        }
        for (auto& w : workers) {
          w.join();
        }
        if (failed.load()) {
          for (const auto& error : errors) {
              if (!error.empty()) {
                  state.SkipWithError(error);
                  break;
              }
          }
          break;
        }
    }

    state.SetItemsProcessed(state.iterations() * threads * 64);
    state.counters["transaction_retries"] = static_cast<double>(retries.load());
    db.close();
    std::error_code error;
    if (!directory->cleanup(error)) {
        const auto message = "Failed to clean lock benchmark directory: " + error.message();
        if (!state.skipped()) {
            state.SkipWithError(message);
        } else {
            std::fprintf(stderr, "%s\n", message.c_str());
        }
    }
}

} // namespace

static void BM_LockContention_Disjoint(benchmark::State& state) { runContentionBench(state, false); }
static void BM_LockContention_Overlapping(benchmark::State& state) { runContentionBench(state, true); }

BENCHMARK(BM_LockContention_Disjoint)->Arg(1)->Arg(4)->Arg(8)->Arg(16)->Arg(32)->UseRealTime();
BENCHMARK(BM_LockContention_Overlapping)->Arg(1)->Arg(4)->Arg(8)->Arg(16)->Arg(32)->UseRealTime();

BENCHMARK_MAIN();
