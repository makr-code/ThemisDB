#include <benchmark/benchmark.h>

#include "tensor/tensor_mid_layer.h"
#include "tensor/adapter_repository.h"
#include "tensor/tensor_fingerprint_graph.h"
#include "tensor/compression_strategy.h"
#include "tensor/tensor_routing_strategy.h"
#include "tensor/tensor_redundancy_detection.h"
#include "tensor/tensor_ingestion_bridge.h"

#include <memory>
#include <vector>
#include <random>
#include <cstdint>

namespace themis::tensor::bench {

static TensorTrainCore makeSyntheticTrain(
        std::uint32_t seed,
        const std::vector<std::size_t>& mode_sizes,
        std::size_t rank) {
    TensorTrainCore core;
    core.train.mode_sizes = mode_sizes;
    core.cores.resize(mode_sizes.size());
    for (std::size_t i = 0; i < mode_sizes.size(); ++i) {
        auto& tt_core = core.cores[i];
        tt_core.r_left = i == 0 ? 1 : rank;
        tt_core.n = mode_sizes[i];
        tt_core.r_right = i + 1 == mode_sizes.size() ? 1 : rank;
    }

    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (auto& tt_core : core.cores) {
        tt_core.data.resize(tt_core.r_left * tt_core.n * tt_core.r_right);
        for (auto& value : tt_core.data) {
            value = dist(rng);
        }
    }
    return core;
}

static TensorTrainCore makeSyntheticTrain(std::uint32_t seed) {
    return makeSyntheticTrain(seed, {8u, 8u, 8u}, 2u);
}

static void BM_TensorIngestionBridge_DecomposeRankOne1024(benchmark::State& state) {
    constexpr std::size_t side = 32;
    std::vector<float> embedding(side * side);
    for (std::size_t row = 0; row < side; ++row) {
        for (std::size_t col = 0; col < side; ++col) {
            embedding[row * side + col] =
                static_cast<float>((row + 1) * (col + 1));
        }
    }

    TensorIngestionBridge bridge(0.05, 32, 1.3);
    const auto fixture = bridge.decompose(
        embedding, "benchmark:tt-ingest", "benchmark-source", 0.05, 32);
    if (fixture.serialized_train.empty()) {
        state.SkipWithError("TensorIngestionBridge rejected the valid rank-one fixture");
        return;
    }
    state.counters["serialized_bytes"] =
        static_cast<double>(fixture.serialized_train.size());
    state.counters["tt_rank"] = static_cast<double>(fixture.max_rank);

    for (auto _ : state) {
        const auto record = bridge.decompose(
            embedding, "benchmark:tt-ingest", "benchmark-source", 0.05, 32);
        if (record.serialized_train.empty()) {
            state.SkipWithError("TensorIngestionBridge failed during TT decomposition");
            break;
        }
        benchmark::DoNotOptimize(record);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_TensorIngestionBridge_DecomposeRankOne1024)->Unit(benchmark::kMicrosecond);

// ============================================================================
// Setup Fixtures
// ============================================================================

class TensorPipelineFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State&) override {
        mid_layer_ = std::make_shared<TensorMidLayer>();
        adapter_repo_ = std::make_shared<AdapterRepository>(
            std::make_shared<storage::InMemoryTensorBackend>(), "tenant1");
        fingerprint_graph_ = std::make_shared<TensorFingerprintGraph>();
        
        mid_layer_->setAdapterRepository(adapter_repo_);
        mid_layer_->setFingerprintGraph(fingerprint_graph_);
        adapter_repo_->setFingerprintGraph(fingerprint_graph_);
        
        // Pre-populate adapter repository with test data
        populateAdapters(1000);
    }

    void TearDown(const ::benchmark::State&) override {
        // Cleanup if needed
    }

protected:
    void populateAdapters(int count) {
        for (int i = 0; i < count; ++i) {
            const std::string base_model_id = i == 0
                ? "model"
                : "model:" + std::to_string(i);
            TensorTrainCore core = makeSyntheticTrain(static_cast<std::uint32_t>(i + 1));

            (void)adapter_repo_->store("domain1", base_model_id, core);
        }
    }

    std::shared_ptr<TensorMidLayer> mid_layer_;
    std::shared_ptr<AdapterRepository> adapter_repo_;
    std::shared_ptr<TensorFingerprintGraph> fingerprint_graph_;
};

class TensorGraphSearchMatrixFixture : public benchmark::Fixture {
public:
    void SetUp(const ::benchmark::State& state) override {
        graph_ = std::make_shared<TensorFingerprintGraph>();
        query_key_ = "matrix_query:tenant0";

        const auto shape_profile = state.range(2);
        const auto rank = state.range(3);
        if (state.range(0) <= 0 || state.range(1) <= 0 ||
            (shape_profile != 0 && shape_profile != 1) ||
            (rank != 2 && rank != 4)) {
            setup_error_ = "search matrix received an unsupported size, shape, or rank";
            return;
        }

        candidate_count_ = static_cast<std::size_t>(state.range(0));
        tenant_count_ = static_cast<std::size_t>(state.range(1));
        shape_profile_ = static_cast<std::size_t>(shape_profile);
        rank_ = static_cast<std::size_t>(rank);
        mode_sizes_ = shape_profile_ == 0
            ? std::vector<std::size_t>{8u, 8u, 8u}
            : std::vector<std::size_t>{4u, 8u, 16u};

        const auto query_train = makeSyntheticTrain(424242, mode_sizes_, rank_);
        if (!graph_->addAdapter(query_key_, query_train, "domain1", "matrix-query", "tenant0")) {
            setup_error_ = "TensorFingerprintGraph rejected matrix query fixture";
            return;
        }

        for (std::size_t i = 0; i < candidate_count_; ++i) {
            const auto tenant_id = "tenant" + std::to_string(i % tenant_count_);
            const auto adapter_key = "matrix_candidate:" + std::to_string(i);
            const auto train = makeSyntheticTrain(
                static_cast<std::uint32_t>(i + 1), mode_sizes_, rank_);
            if (!graph_->addAdapter(adapter_key, train, "domain1", adapter_key, tenant_id)) {
                setup_error_ = "TensorFingerprintGraph rejected matrix candidate fixture";
                return;
            }
        }

        const auto query_entry = graph_->entry(query_key_);
        if (!query_entry || query_entry->fingerprint.empty()) {
            setup_error_ = "TensorFingerprintGraph produced no matrix query fingerprint";
            return;
        }
        query_fingerprint_ = query_entry->fingerprint;

        exact_result_count_ = graph_->findSimilar(query_key_, 10).size();
        fingerprint_result_count_ =
            graph_->findSimilarByFingerprint(query_fingerprint_, 10, "tenant0").size();
        if (exact_result_count_ == 0 || fingerprint_result_count_ == 0) {
            setup_error_ = "TensorFingerprintGraph matrix query returned no candidates";
        }
    }

    std::shared_ptr<TensorFingerprintGraph> graph_;
    std::string query_key_;
    std::vector<float> query_fingerprint_;
    std::vector<std::size_t> mode_sizes_;
    std::string setup_error_;
    std::size_t candidate_count_ = 0;
    std::size_t tenant_count_ = 0;
    std::size_t shape_profile_ = 0;
    std::size_t rank_ = 0;
    std::size_t exact_result_count_ = 0;
    std::size_t fingerprint_result_count_ = 0;
};

// ============================================================================
// BENCH-001: Mid-Layer Planning
// ============================================================================

BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_AdapterScope)(benchmark::State& state) {
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 10;
    ctx.use_fingerprint_summary = true;
    
    for (auto _ : state) {
        auto plan = mid_layer_->plan(ctx);
        benchmark::DoNotOptimize(plan);
    }
}

BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_PackageScope)(benchmark::State& state) {
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.scope_id = "pkg:package1";
    ctx.use_fingerprint_summary = false;
    
    for (auto _ : state) {
        auto plan = mid_layer_->plan(ctx);
        benchmark::DoNotOptimize(plan);
    }
}

BENCHMARK_F(TensorPipelineFixture, MidLayerPlanning_ShardScope)(benchmark::State& state) {
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.scope_id = "shard:shard1";
    ctx.shard_aware = true;
    ctx.top_k = 50;
    
    for (auto _ : state) {
        auto plan = mid_layer_->plan(ctx);
        benchmark::DoNotOptimize(plan);
    }
}

// ============================================================================
// BENCH-002: Mid-Layer Summarization
// ============================================================================

BENCHMARK_F(TensorPipelineFixture, MidLayerSummarization_SingleScope)(benchmark::State& state) {
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 100;
    ctx.use_fingerprint_summary = true;
    
    for (auto _ : state) {
        auto summary = mid_layer_->summarize(ctx);
        benchmark::DoNotOptimize(summary);
    }
}

// ============================================================================
// BENCH-003: Fingerprint Graph Operations
// ============================================================================

BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilar_Top10)(benchmark::State& state) {
    std::string query_key = "adapter:model:v1:query";
    const TensorTrainCore query_core = makeSyntheticTrain(424242);
    if (!fingerprint_graph_->addAdapter(query_key, query_core, "tenant1", "domain1")) {
        state.SkipWithError("TensorFingerprintGraph rejected top-10 benchmark fixture");
        return;
    }
    const auto initial_results = fingerprint_graph_->findSimilar(query_key, 10);
    if (initial_results.empty()) {
        state.SkipWithError("TensorFingerprintGraph top-10 fixture has no candidates");
        return;
    }
    state.counters["result_count"] = static_cast<double>(initial_results.size());
    
    for (auto _ : state) {
        auto results = fingerprint_graph_->findSimilar(query_key, 10);
        if (results.size() != initial_results.size()) {
            state.SkipWithError("TensorFingerprintGraph top-10 result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilar_Top100)(benchmark::State& state) {
    std::string query_key = "adapter:model:v1:query";
    const TensorTrainCore query_core = makeSyntheticTrain(424243);
    if (!fingerprint_graph_->addAdapter(query_key, query_core, "tenant1", "domain1")) {
        state.SkipWithError("TensorFingerprintGraph rejected top-100 benchmark fixture");
        return;
    }
    const auto initial_results = fingerprint_graph_->findSimilar(query_key, 100);
    if (initial_results.empty()) {
        state.SkipWithError("TensorFingerprintGraph top-100 fixture has no candidates");
        return;
    }
    state.counters["result_count"] = static_cast<double>(initial_results.size());
    
    for (auto _ : state) {
        auto results = fingerprint_graph_->findSimilar(query_key, 100);
        if (results.size() != initial_results.size()) {
            state.SkipWithError("TensorFingerprintGraph top-100 result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_F(TensorPipelineFixture, FingerprintGraphFindSimilarByFingerprint_Top10)(
        benchmark::State& state) {
    const std::string query_key = "adapter:model:v1:fingerprint_query";
    const TensorTrainCore query_core = makeSyntheticTrain(424244);
    if (!fingerprint_graph_->addAdapter(query_key, query_core, "tenant1", "domain1")) {
        state.SkipWithError("TensorFingerprintGraph rejected fingerprint query fixture");
        return;
    }

    const auto query_entry = fingerprint_graph_->entry(query_key);
    if (!query_entry || query_entry->fingerprint.empty()) {
        state.SkipWithError("TensorFingerprintGraph produced no query fingerprint");
        return;
    }

    const auto initial_results = fingerprint_graph_->findSimilarByFingerprint(
        query_entry->fingerprint, 10, "tenant1");
    if (initial_results.empty()) {
        state.SkipWithError("TensorFingerprintGraph fingerprint query has no candidates");
        return;
    }
    state.counters["result_count"] = static_cast<double>(initial_results.size());

    for (auto _ : state) {
        const auto results = fingerprint_graph_->findSimilarByFingerprint(
            query_entry->fingerprint, 10, "tenant1");
        if (results.size() != initial_results.size()) {
            state.SkipWithError("TensorFingerprintGraph fingerprint result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_DEFINE_F(TensorGraphSearchMatrixFixture, ExactTop10)(benchmark::State& state) {
    if (!setup_error_.empty()) {
        state.SkipWithError(setup_error_.c_str());
        return;
    }

    state.counters["candidate_count"] = static_cast<double>(candidate_count_);
    state.counters["tenant_count"] = static_cast<double>(tenant_count_);
    state.counters["shape_profile"] = static_cast<double>(shape_profile_);
    state.counters["mode_dim_0"] = static_cast<double>(mode_sizes_[0]);
    state.counters["mode_dim_1"] = static_cast<double>(mode_sizes_[1]);
    state.counters["mode_dim_2"] = static_cast<double>(mode_sizes_[2]);
    state.counters["tt_rank"] = static_cast<double>(rank_);
    state.counters["result_count"] = static_cast<double>(exact_result_count_);
    for (auto _ : state) {
        const auto results = graph_->findSimilar(query_key_, 10);
        if (results.size() != exact_result_count_) {
            state.SkipWithError("TensorFingerprintGraph exact result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_REGISTER_F(TensorGraphSearchMatrixFixture, ExactTop10)
    ->Args({1000, 1, 0, 2})
    ->Args({1000, 10, 0, 2})
    ->Args({10000, 1, 0, 2})
    ->Args({10000, 10, 0, 2})
    ->Args({50000, 1, 0, 2})
    ->Args({50000, 10, 0, 2})
    ->Args({1000, 1, 0, 4})
    ->Args({1000, 1, 1, 2})
    ->Args({1000, 1, 1, 4})
    ->Args({1000, 10, 0, 4})
    ->Args({1000, 10, 1, 2})
    ->Args({1000, 10, 1, 4})
    ->Args({10000, 1, 0, 4})
    ->Args({10000, 1, 1, 2})
    ->Args({50000, 1, 0, 4})
    ->Args({50000, 1, 1, 2})
    ->Unit(benchmark::kMicrosecond);

BENCHMARK_DEFINE_F(TensorGraphSearchMatrixFixture, FingerprintTop10)(
        benchmark::State& state) {
    if (!setup_error_.empty()) {
        state.SkipWithError(setup_error_.c_str());
        return;
    }

    state.counters["candidate_count"] = static_cast<double>(candidate_count_);
    state.counters["tenant_count"] = static_cast<double>(tenant_count_);
    state.counters["shape_profile"] = static_cast<double>(shape_profile_);
    state.counters["mode_dim_0"] = static_cast<double>(mode_sizes_[0]);
    state.counters["mode_dim_1"] = static_cast<double>(mode_sizes_[1]);
    state.counters["mode_dim_2"] = static_cast<double>(mode_sizes_[2]);
    state.counters["tt_rank"] = static_cast<double>(rank_);
    state.counters["result_count"] = static_cast<double>(fingerprint_result_count_);
    for (auto _ : state) {
        const auto results = graph_->findSimilarByFingerprint(
            query_fingerprint_, 10, "tenant0");
        if (results.size() != fingerprint_result_count_) {
            state.SkipWithError("TensorFingerprintGraph fingerprint result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_REGISTER_F(TensorGraphSearchMatrixFixture, FingerprintTop10)
    ->Args({1000, 1, 0, 2})
    ->Args({1000, 10, 0, 2})
    ->Args({10000, 1, 0, 2})
    ->Args({10000, 10, 0, 2})
    ->Args({50000, 1, 0, 2})
    ->Args({50000, 10, 0, 2})
    ->Args({1000, 1, 0, 4})
    ->Args({1000, 1, 1, 2})
    ->Args({1000, 1, 1, 4})
    ->Args({1000, 10, 0, 4})
    ->Args({1000, 10, 1, 2})
    ->Args({1000, 10, 1, 4})
    ->Args({10000, 1, 0, 4})
    ->Args({10000, 1, 1, 2})
    ->Args({50000, 1, 0, 4})
    ->Args({50000, 1, 1, 2})
    ->Unit(benchmark::kMicrosecond);

BENCHMARK_F(TensorPipelineFixture, FingerprintGraphAddAdapter)(benchmark::State& state) {
    const TensorTrainCore core = makeSyntheticTrain(42);
    int counter = 0;
    for (auto _ : state) {
        std::string key = "bench_adapter:" + std::to_string(counter++);
        if (!fingerprint_graph_->addAdapter(key, core, "tenant1", "domain1")) {
            state.SkipWithError("TensorFingerprintGraph rejected add benchmark fixture");
            break;
        }
        benchmark::DoNotOptimize(key);

        state.PauseTiming();
        const bool removed = fingerprint_graph_->removeAdapter(key);
        state.ResumeTiming();
        if (!removed) {
            state.SkipWithError("TensorFingerprintGraph failed add benchmark cleanup");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations());
}

// ============================================================================
// BENCH-004: Adapter Repository Operations
// ============================================================================

BENCHMARK_F(TensorPipelineFixture, AdapterRepositoryStore)(benchmark::State& state) {
    const std::string key = "store_adapter:overwrite";
    const TensorTrainCore core = makeSyntheticTrain(42);
    if (!adapter_repo_->store("domain1", key, core)) {
        state.SkipWithError("AdapterRepository::store rejected benchmark fixture");
        return;
    }

    for (auto _ : state) {
        if (!adapter_repo_->store("tenant1", "domain1", key, core)) {
            state.SkipWithError("AdapterRepository::store failed during overwrite");
            break;
        }
        benchmark::DoNotOptimize(key);
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK_F(TensorPipelineFixture, AdapterRepositoryFindSimilar)(benchmark::State& state) {
    const auto registered_adapters = adapter_repo_->listAdapters();
    if (registered_adapters.size() != 1000) {
        state.SkipWithError("AdapterRepository fixture did not register 1000 adapters");
        return;
    }

    const auto initial_results =
        adapter_repo_->findSimilarAdapters("domain1", "model", 50);
    if (initial_results.empty()) {
        state.SkipWithError("AdapterRepository similarity fixture returned no results");
        return;
    }
    state.counters["candidate_count"] =
        static_cast<double>(registered_adapters.size());
    state.counters["result_count"] = static_cast<double>(initial_results.size());

    for (auto _ : state) {
        auto results = adapter_repo_->findSimilarAdapters("domain1", "model", 50);
        if (results.size() != initial_results.size()) {
            state.SkipWithError("AdapterRepository similarity result count changed");
            break;
        }
        benchmark::DoNotOptimize(results);
    }
    state.SetItemsProcessed(state.iterations());
}

// ============================================================================
// BENCH-005: Federated Shard Summarization
// ============================================================================

BENCHMARK_F(TensorPipelineFixture, FederatedShardSummarization_3Shards)(benchmark::State& state) {
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 50;
    ctx.shard_scope_ids = {"shard:shard0", "shard:shard1", "shard:shard2"};
    ctx.shard_aware = true;
    
    for (auto _ : state) {
        auto federated = mid_layer_->summarizeFederatedShards(ctx);
        benchmark::DoNotOptimize(federated);
    }
}

BENCHMARK_F(TensorPipelineFixture, FederatedShardSummarization_10Shards)(benchmark::State& state) {
    std::vector<std::string> shard_ids = {};

    for (int i = 0; i < 10; ++i) {
        shard_ids.push_back("shard:shard" + std::to_string(i));
    }
    
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 25;
    ctx.shard_scope_ids = shard_ids;
    ctx.shard_aware = true;
    
    for (auto _ : state) {
        auto federated = mid_layer_->summarizeFederatedShards(ctx);
        benchmark::DoNotOptimize(federated);
    }
}

// ============================================================================
// BENCH-006: Compression Strategy Performance
// ============================================================================

static void BM_CompressionStrategy_TTSVDDecomposition(benchmark::State& state) {
    TTDecompositionStrategy strategy;
    const std::vector<std::size_t> mode_sizes{8, 8, 8};
    std::vector<float> dense(8 * 8 * 8);
    for (std::size_t i = 0; i < 8; ++i) {
        for (std::size_t j = 0; j < 8; ++j) {
            for (std::size_t k = 0; k < 8; ++k) {
                dense[(i * 8 + j) * 8 + k] =
                    static_cast<float>((i + 1) * (j + 1) + (k + 1));
            }
        }
    }

    CompressionConfig config;
    config.max_tt_rank = 2;
    config.tt_epsilon = 1e-4f;

    for (auto _ : state) {
        auto result = strategy.compress(dense.data(), dense.size(), mode_sizes, config);
        if (!result.success) {
            state.SkipWithError(result.error_message.c_str());
            break;
        }
        benchmark::DoNotOptimize(result);
    }
}
BENCHMARK(BM_CompressionStrategy_TTSVDDecomposition)->Unit(benchmark::kMicrosecond);

// ============================================================================
// BENCH-007: Routing Strategy Selection
// ============================================================================

static void BM_RoutingStrategy_QualityBased(benchmark::State& state) {
    QualityBasedRouting strategy;

    std::vector<BaseTensorSummary> summaries;
    summaries.reserve(100);
    for (int i = 0; i < 100; ++i) {
        BaseTensorSummary s;
        s.id = "adapter:" + std::to_string(i);
        s.similarity_score = 0.5f + static_cast<float>(i) * 0.004f;
        summaries.push_back(std::move(s));
    }

    index::AnnQueryContext ctx;
    ctx.scope_id = "domain1";
    ctx.recall_target = 0.95;

    const auto fixture_decision =
        strategy.route(summaries, summaries.size(), 1.0f, ctx);
    if (fixture_decision.primary_target.empty() ||
        fixture_decision.reason_code.empty()) {
        state.SkipWithError("QualityBasedRouting returned an incomplete decision");
        return;
    }
    state.counters["input_summary_count"] = static_cast<double>(summaries.size());
    state.counters["decision_count"] = 1.0;

    for (auto _ : state) {
        auto decision = strategy.route(summaries, summaries.size(), 1.0f, ctx);
        if (decision.primary_target.empty() || decision.reason_code.empty()) {
            state.SkipWithError("QualityBasedRouting returned an incomplete decision");
            break;
        }
        benchmark::DoNotOptimize(decision);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_RoutingStrategy_QualityBased)->Unit(benchmark::kMicrosecond);

static void BM_RoutingStrategy_ShardAware(benchmark::State& state) {
    ShardAwareRouting strategy;

    std::vector<BaseTensorSummary> summaries;
    summaries.reserve(100);
    for (int i = 0; i < 100; ++i) {
        BaseTensorSummary s;
        s.id = "shard:" + std::to_string(i % 5) + ":adapter:" + std::to_string(i);
        s.similarity_score = 0.5f;
        summaries.push_back(std::move(s));
    }

    index::AnnQueryContext ctx;
    ctx.shard_aware = true;
    ctx.recall_target = 0.95;

    const auto fixture_decision =
        strategy.route(summaries, summaries.size(), 1.0f, ctx);
    if (fixture_decision.primary_target.empty() ||
        fixture_decision.reason_code.empty() ||
        fixture_decision.shard_hints.size() != summaries.size()) {
        state.SkipWithError("ShardAwareRouting returned incomplete shard hints");
        return;
    }
    state.counters["input_summary_count"] = static_cast<double>(summaries.size());
    state.counters["decision_count"] = 1.0;
    state.counters["shard_hint_count"] =
        static_cast<double>(fixture_decision.shard_hints.size());

    for (auto _ : state) {
        auto decision = strategy.route(summaries, summaries.size(), 1.0f, ctx);
        if (decision.primary_target.empty() ||
            decision.reason_code.empty() ||
            decision.shard_hints.size() != summaries.size()) {
            state.SkipWithError("ShardAwareRouting returned incomplete shard hints");
            break;
        }
        benchmark::DoNotOptimize(decision);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_RoutingStrategy_ShardAware)->Unit(benchmark::kMicrosecond);

// ============================================================================
// BENCH-008: Redundancy Detection
// ============================================================================

static void BM_RedundancyDetection_SimilarityBased(benchmark::State& state) {
    SimilarityBasedRedundancyDetector detector;

    std::vector<BaseTensorSummary> summaries;
    summaries.reserve(50);
    for (int i = 0; i < 50; ++i) {
        BaseTensorSummary s;
        s.id = "adapter:" + std::to_string(i);
        s.similarity_score = 0.5f + static_cast<float>(i) * 0.01f;
        summaries.push_back(std::move(s));
    }
    std::vector<const BaseTensorSummary*> ptrs = {};

    ptrs.reserve(summaries.size());
    for (const auto& s : summaries) {
        ptrs.push_back(&s);
    }

    for (auto _ : state) {
        auto metrics = detector.detect(ptrs, 0.9f);
        benchmark::DoNotOptimize(metrics);
    }
}
BENCHMARK(BM_RedundancyDetection_SimilarityBased)->Unit(benchmark::kMicrosecond);

}  // namespace themis::tensor::bench

BENCHMARK_MAIN();
