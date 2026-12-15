// Vector Search Benchmarks (HNSW / Fallback)
// - efSearch Sweep (Latenz vs. Suchaufwand)
// - Insert-Throughput in Batches

#include <benchmark/benchmark.h>
#include <memory>
#include <random>
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>

#include "../benchmark_cleanup.h"
#include "index/detail/vector_ownership_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "index/vector_index.h"

using themis::RocksDBWrapper;
using themis::BaseEntity;
using themis::VectorIndexManager;

namespace {

struct VecUtil {
    static std::vector<float> randomVec(int dim, std::mt19937& rng, bool normalize = true) {
        std::uniform_real_distribution<float> dist(0.0f, 1.0f);
        std::vector<float> v(dim);
        for (int i = 0; i < dim; ++i) {
          v[i] = dist(rng);
        }
        if (normalize) {
            // L2-Normalisieren für COSINE stabilere Werte
            float s = 0.0f;
            for (float x : v) {
              s += x * x;
            }
            s = std::sqrt(std::max(s, 1e-12f));
            for (float& x : v) {
              x /= s;
            }
        }
        return v;
    }
};

struct ExactCaseEnv {
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    std::string db_path;
    std::shared_ptr<RocksDBWrapper> db;
    std::shared_ptr<VectorIndexManager> vix;
    std::vector<std::vector<float>> dataset;
};

ExactCaseEnv buildExactCaseEnv(
    int dim,
    size_t n_vectors,
    VectorIndexManager::Metric metric,
    bool normalize_for_cosine,
    const char* name_suffix
) {
    ExactCaseEnv env;
    env.directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
        std::filesystem::temp_directory_path(),
        std::string("themis_bench_vec_exact_") + name_suffix);
    env.db_path = env.directory->path().string();

    RocksDBWrapper::Config cfg;
    cfg.db_path = env.db_path;
    cfg.memtable_size_mb = 128;
    cfg.block_cache_size_mb = 256;
    cfg.compression_default = "lz4";
    cfg.compression_bottommost = "zstd";

    env.db = std::make_shared<RocksDBWrapper>(cfg);
    if (!env.db->open()) {
        throw std::runtime_error("Failed to open RocksDB for exact vector case");
    }

    env.vix = std::make_shared<VectorIndexManager>(*env.db);
    auto st = env.vix->init("chunks", dim, metric, /*M*/16, /*efC*/200, /*ef*/128);
    if (!st.ok) {
        throw std::runtime_error("VectorIndex init failed: " + st.message);
    }

    env.dataset.reserve(n_vectors);
    std::mt19937 rng(99);
    for (size_t i = 0; i < n_vectors; ++i) {
        auto vec = VecUtil::randomVec(dim, rng, normalize_for_cosine);
        env.dataset.push_back(vec);
        BaseEntity e("exact_" + std::to_string(i));
        e.setField("embedding", themis::Value{vec});
        auto rst = env.vix->addEntity(e);
        if (!rst.ok) {
            throw std::runtime_error("addEntity failed at i=" + std::to_string(i));
        }
    }

    return env;
}

struct SearchEnv {
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    std::shared_ptr<RocksDBWrapper> db;
    std::shared_ptr<VectorIndexManager> vix;
    int dim = 128;
    size_t N = 20000; // 20k Vektoren für flotte Laufzeiten
    bool ready = false;
    std::vector<std::vector<float>> dataset;

    static SearchEnv& instance() { static SearchEnv env; return env; }

    static std::string padInt(size_t v, int width = 8) {
        char buf[32]; std::snprintf(buf, sizeof(buf), "%0*zu", width, v); return std::string(buf);
    }

    void initOnce() {
        if (ready) {
          return;
        }
        directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
            std::filesystem::temp_directory_path(), "themis_bench_vector_search");
        const std::string db_path = directory->path().string();

        RocksDBWrapper::Config cfg; cfg.db_path = db_path; cfg.memtable_size_mb = 128; cfg.block_cache_size_mb = 256;
        cfg.compression_default = "lz4"; cfg.compression_bottommost = "zstd";
        db = std::make_shared<RocksDBWrapper>(cfg);
        if (!db->open()) {
          throw std::runtime_error("Failed to open RocksDB for vector benchmark");
        }

        vix = std::make_shared<VectorIndexManager>(*db);
        auto st = vix->init("chunks", dim, VectorIndexManager::Metric::COSINE, /*M*/16, /*efC*/200, /*ef*/64);
        if (!st.ok) {
          throw std::runtime_error("VectorIndex init failed: " + st.message);
        }

        // Datensatz generieren und einfügen
        dataset.reserve(N);
        std::mt19937 rng(42);
        for (size_t i = 0; i < N; ++i) {
            auto vec = VecUtil::randomVec(dim, rng);
            dataset.push_back(vec);
            BaseEntity e("v_" + padInt(i));
            e.setField("embedding", themis::Value{vec});
            auto rst = vix->addEntity(e);
            if (!rst.ok) {
              throw std::runtime_error("addEntity failed at i=" + std::to_string(i));
            }
        }

        ready = true;
    }
};

} // namespace

static void BM_ScopedHnswSearchTailLatency(benchmark::State& state) {
    constexpr int kDimension = 128;
    constexpr std::size_t kIndexSize = 5'000;
    constexpr std::size_t kK = 10;

    themis::bench::ScopedBenchmarkDirectory directory(
        std::filesystem::temp_directory_path(),
        "themis_bench_scoped_hnsw");
    RocksDBWrapper::Config config;
    config.db_path = directory.path().string();
    config.memtable_size_mb = 128;
    config.block_cache_size_mb = 256;
    config.compression_default = "lz4";
    config.compression_bottommost = "zstd";

    auto db = std::make_shared<RocksDBWrapper>(config);
    if (!db->open()) {
        state.SkipWithError("RocksDB open failed");
        return;
    }
    themis::VectorGenerationContract contract;
    contract.embedding_model_id = "benchmark-scoped-hnsw";
    contract.embedding_model_hash = "benchmark-scoped-hnsw-v1";
    contract.embedding_dim = kDimension;
    contract.chunking_profile_id = "benchmark-fixed-chunks";
    contract.chunking_profile_hash = "benchmark-fixed-chunks-v1";
    contract.index_schema_version = "2.0";
    contract.ann_backend = "hnsw";

    auto index = std::make_shared<VectorIndexManager>(*db);
    const themis::VectorNamespaceIdentity scope{"benchmark-tenant", "benchmark_docs"};
    const auto initialized = index->initScoped(
        scope, "benchmark_hnsw", kDimension,
        VectorIndexManager::Metric::COSINE, 16, 200, 64, "", contract);
    if (!initialized.ok) {
        state.SkipWithError(initialized.message.c_str());
        return;
    }

    std::mt19937 rng(20261214);
    std::vector<std::vector<float>> queries;
    queries.reserve(kIndexSize / 100);
    for (std::size_t i = 0; i < kIndexSize; ++i) {
        auto vector = VecUtil::randomVec(kDimension, rng);
        if (i % 100 == 0) {
            queries.push_back(vector);
        }
        BaseEntity entity("scoped_" + std::to_string(i));
        entity.setField("embedding", themis::Value{vector});
        const themis::index::detail::VectorOwnership ownership{
            themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
            scope.tenant_id, scope.collection, entity.getPrimaryKey()};
        const auto encoded =
            themis::index::detail::encodeVectorOwnership(ownership);
        if (!encoded) {
            state.SkipWithError("TVOWN encoding failed");
            return;
        }
        entity.setField("vector_ownership", *encoded);
        const auto added = index->addEntity(entity);
        if (!added.ok) {
            state.SkipWithError(added.message.c_str());
            return;
        }
    }

    std::vector<double> latency_us;
    latency_us.reserve(static_cast<std::size_t>(state.max_iterations));
    std::size_t query_index = 0;
    for (auto _ : state) {
        const auto started = std::chrono::steady_clock::now();
        const auto [status, results] =
            index->searchKnn(queries[query_index++ % queries.size()], kK);
        const auto finished = std::chrono::steady_clock::now();
        if (!status.ok) {
            state.SkipWithError(status.message.c_str());
            return;
        }
        benchmark::DoNotOptimize(results);
        latency_us.push_back(
            std::chrono::duration<double, std::micro>(finished - started)
                .count());
    }

    std::sort(latency_us.begin(), latency_us.end());
    const auto percentile = [&](double quantile) {
        if (latency_us.empty()) {
            return 0.0;
        }
        const auto index =
            std::min(latency_us.size() - 1,
                     static_cast<std::size_t>(latency_us.size() * quantile));
        return latency_us[index];
    };
    state.counters["vectors"] = static_cast<double>(kIndexSize);
    state.counters["dimension"] = static_cast<double>(kDimension);
    state.counters["k"] = static_cast<double>(kK);
    state.counters["p50_us"] = percentile(0.50);
    state.counters["p95_us"] = percentile(0.95);
    state.counters["p99_us"] = percentile(0.99);
}

// ---------------------------------------------------------------------------
// Search benchmark: sweep efSearch; k aus Args
// Args: {efSearch, k}
static void BM_VectorSearch_efSearch(benchmark::State& state) {
    const int ef = static_cast<int>(state.range(0));
    const int k = static_cast<int>(state.range(1));
    auto& env = SearchEnv::instance(); env.initOnce();

    // Kann auch im Fallback Modus (ohne HNSW) laufen; setEfSearch ist no-op dort
    env.vix->setEfSearch(ef);

    std::mt19937 rng(123);
    std::uniform_int_distribution<size_t> pick(0, env.N - 1);

    size_t queries = 0;
    for (auto _ : state) {
        const auto& q = env.dataset[pick(rng)];
        auto [status, res] = env.vix->searchKnn(q, static_cast<size_t>(k));
        if (!status.ok) { state.SkipWithError(status.message.c_str()); break; }
        benchmark::DoNotOptimize(res);
        ++queries;
    }
    state.counters["efSearch"] = ef;
    state.counters["k"] = k;
    state.counters["queries"] = static_cast<double>(queries);
    state.counters["vectors"] = static_cast<double>(env.N);
}

// ---------------------------------------------------------------------------
// Insert benchmark: batch 100 vectors per iteration
// Args: {dim}
static void BM_VectorInsert_Batch100(benchmark::State& state) {
    const int dim = static_cast<int>(state.range(0));
    themis::bench::ScopedBenchmarkDirectory directory(
        std::filesystem::temp_directory_path(), "themis_bench_vec_insert");
    const std::string db_path = directory.path().string();

    size_t inserted = 0;
    {
        RocksDBWrapper::Config cfg; cfg.db_path = db_path; cfg.memtable_size_mb = 128; cfg.block_cache_size_mb = 256;
        cfg.compression_default = "lz4"; cfg.compression_bottommost = "zstd";
        RocksDBWrapper db(cfg); if (!db.open()) { state.SkipWithError("RocksDB open failed"); return; }

        VectorIndexManager vix(db);
        auto st = vix.init("chunks", dim, VectorIndexManager::Metric::COSINE, 16, 200, 64);
        if (!st.ok) { state.SkipWithError(st.message.c_str()); return; }

        std::mt19937 rng(321);
        for (auto _ : state) {
            const size_t batch_start = inserted;
            for (int i = 0; i < 100; ++i) {
                auto vec = VecUtil::randomVec(dim, rng);
                BaseEntity e("vi_" + std::to_string(batch_start + i));
                e.setField("embedding", themis::Value{vec});
                auto rst = vix.addEntity(e);
                if (!rst.ok) {
                    state.SkipWithError(rst.message.c_str());
                    return;
                }
                ++inserted;
            }
        }
    }
    state.counters["inserted"] = static_cast<double>(inserted);
    state.SetLabel("100 individually committed vector inserts per iteration");
}

// ---------------------------------------------------------------------------
// Exact case: L2Distance/1000/512
static void BM_L2Distance_1000_512(benchmark::State& state) {
    auto env = buildExactCaseEnv(
        /*dim*/512,
        /*n_vectors*/1000,
        VectorIndexManager::Metric::L2,
        /*normalize_for_cosine*/false,
        "l2_1000_512"
    );

    std::mt19937 rng(1234);
    std::uniform_int_distribution<size_t> pick(0, env.dataset.size() - 1);
    size_t queries = 0;

    for (auto _ : state) {
        const auto& q = env.dataset[pick(rng)];
        auto [status, res] = env.vix->searchKnn(q, 10);
        if (!status.ok) {
            state.SkipWithError(status.message.c_str());
            break;
        }
        benchmark::DoNotOptimize(res);
        ++queries;
    }

    state.counters["vectors"] = 1000;
    state.counters["dim"] = 512;
    state.counters["k"] = 10;
    state.counters["queries"] = static_cast<double>(queries);
    state.counters["qps"] = benchmark::Counter(static_cast<double>(queries), benchmark::Counter::kIsRate);

    env.vix.reset();
    env.db->close();
    env.db.reset();
    std::error_code ec = {};
    if (!env.directory->cleanup(ec)) {
        state.SkipWithError(("Vector exact-case cleanup failed: " +
                             ec.message()).c_str());
    }
}

// ---------------------------------------------------------------------------
// Exact case: CosineDistance/1000/512
static void BM_CosineDistance_1000_512(benchmark::State& state) {
    auto env = buildExactCaseEnv(
        /*dim*/512,
        /*n_vectors*/1000,
        VectorIndexManager::Metric::COSINE,
        /*normalize_for_cosine*/true,
        "cos_1000_512"
    );

    std::mt19937 rng(5678);
    std::uniform_int_distribution<size_t> pick(0, env.dataset.size() - 1);
    size_t queries = 0;

    for (auto _ : state) {
        const auto& q = env.dataset[pick(rng)];
        auto [status, res] = env.vix->searchKnn(q, 10);
        if (!status.ok) {
            state.SkipWithError(status.message.c_str());
            break;
        }
        benchmark::DoNotOptimize(res);
        ++queries;
    }

    state.counters["vectors"] = 1000;
    state.counters["dim"] = 512;
    state.counters["k"] = 10;
    state.counters["queries"] = static_cast<double>(queries);
    state.counters["qps"] = benchmark::Counter(static_cast<double>(queries), benchmark::Counter::kIsRate);

    env.vix.reset();
    env.db->close();
    env.db.reset();
    std::error_code ec = {};
    if (!env.directory->cleanup(ec)) {
        state.SkipWithError(("Vector exact-case cleanup failed: " +
                             ec.message()).c_str());
    }
}

// ---------------------------------------------------------------------------
// Exact case: TopK/5000/50
static void BM_TopK_5000_50(benchmark::State& state) {
    auto env = buildExactCaseEnv(
        /*dim*/256,
        /*n_vectors*/5000,
        VectorIndexManager::Metric::COSINE,
        /*normalize_for_cosine*/true,
        "topk_5000_50"
    );

    env.vix->setEfSearch(256);

    std::mt19937 rng(2468);
    std::uniform_int_distribution<size_t> pick(0, env.dataset.size() - 1);
    size_t queries = 0;

    for (auto _ : state) {
        const auto& q = env.dataset[pick(rng)];
        auto [status, res] = env.vix->searchKnn(q, 50);
        if (!status.ok) {
            state.SkipWithError(status.message.c_str());
            break;
        }
        benchmark::DoNotOptimize(res);
        ++queries;
    }

    state.counters["vectors"] = 5000;
    state.counters["dim"] = 256;
    state.counters["k"] = 50;
    state.counters["queries"] = static_cast<double>(queries);
    state.counters["qps"] = benchmark::Counter(static_cast<double>(queries), benchmark::Counter::kIsRate);

    env.vix.reset();
    env.db->close();
    env.db.reset();
    std::error_code ec = {};
    if (!env.directory->cleanup(ec)) {
        state.SkipWithError(("Vector exact-case cleanup failed: " +
                             ec.message()).c_str());
    }
}

// Register
BENCHMARK(BM_VectorSearch_efSearch)
    ->Args({32, 10})
    ->Args({64, 10})
    ->Args({128, 10})
    ->Args({256, 10})
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();

BENCHMARK(BM_VectorInsert_Batch100)
    ->Args({64})  // dim=64
    ->Args({128}) // dim=128
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();

BENCHMARK(BM_ScopedHnswSearchTailLatency)
    ->Unit(benchmark::kMicrosecond)
    ->UseRealTime()
    ->MinTime(0.5);

BENCHMARK(BM_L2Distance_1000_512)->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK(BM_CosineDistance_1000_512)->Unit(benchmark::kMillisecond)->UseRealTime();
BENCHMARK(BM_TopK_5000_50)->Unit(benchmark::kMillisecond)->UseRealTime();
