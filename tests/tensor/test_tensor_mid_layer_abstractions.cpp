/**
 * @file test_tensor_mid_layer_abstractions.cpp
 * @brief Comprehensive tests for tensor mid-layer abstractions.
 * 
 * Tests cover:
 * - Compression strategies (TT, Quantization, Sampling, Hashing)
 * - Tensor summary types
 * - Routing and prioritization strategies
 * - Redundancy detection
 */

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "tensor/compression_strategy.h"
#include "tensor/tensor_routing_strategy.h"
#include "tensor/tensor_redundancy_detection.h"
#include "tensor/tensor_summary_types.h"

namespace themis {
namespace tensor {
namespace test {

static std::string utcTimestamp(
    std::chrono::seconds offset = std::chrono::seconds{0}) {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now()) + offset;
    const auto day = floor<days>(now);
    const year_month_day date{day};
    const hh_mm_ss time{now - day};

    std::ostringstream timestamp;
    timestamp << std::setfill('0')
              << std::setw(4) << static_cast<int>(date.year()) << '-'
              << std::setw(2) << static_cast<unsigned>(date.month()) << '-'
              << std::setw(2) << static_cast<unsigned>(date.day()) << 'T'
              << std::setw(2) << time.hours().count() << ':'
              << std::setw(2) << time.minutes().count() << ':'
              << std::setw(2) << time.seconds().count() << 'Z';
    return timestamp.str();
}

static void expectUnsupportedCompression(const CompressionResult& result) {
    EXPECT_FALSE(result.success);
    EXPECT_FALSE(result.error_message.empty());
    EXPECT_TRUE(result.compressed_data.empty());
    EXPECT_EQ(result.original_size, 0u);
    EXPECT_EQ(result.compressed_size, 0u);
    EXPECT_FLOAT_EQ(result.compression_ratio, 0.0f);
    EXPECT_FLOAT_EQ(result.achieved_error, 0.0f);
    EXPECT_EQ(result.achieved_rank, 0u);
    EXPECT_TRUE(result.compression_metadata.empty());
}

class RegistryTestCompressionStrategy final : public ICompressionStrategy {
public:
    RegistryTestCompressionStrategy(
        std::string strategy_name,
        std::shared_ptr<std::atomic<std::size_t>> call_count)
        : strategy_name_(std::move(strategy_name)),
          call_count_(std::move(call_count)) {}

    [[nodiscard]] std::string name() const noexcept override {
        return strategy_name_;
    }

    [[nodiscard]] CompressionResult compress(
        const float*,
        std::size_t,
        const std::vector<size_t>&,
        const CompressionConfig&) const override {
        ++(*call_count_);
        CompressionResult result;
        result.success = true;
        return result;
    }

    [[nodiscard]] CompressionResult compressTTTrain(
        const storage::TTTrain&,
        const CompressionConfig&) const override {
        ++(*call_count_);
        CompressionResult result;
        result.success = true;
        return result;
    }

    [[nodiscard]] float estimateRatio(
        const float*,
        std::size_t,
        const CompressionConfig&) const override {
        return 1.0f;
    }

private:
    std::string strategy_name_;
    std::shared_ptr<std::atomic<std::size_t>> call_count_;
};

// ============================================================================
// CompressionStrategy Tests
// ============================================================================

TEST(CompressionStrategyTest, TTDecompositionBasic) {
    TTDecompositionStrategy strategy;
    EXPECT_EQ(strategy.name(), "TT_DECOMPOSITION");

    float data[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    CompressionConfig config;
    config.tt_epsilon = 0.01f;
    config.max_tt_rank = 4;

    auto result = strategy.compress(data, 10, {2, 5}, config);
    EXPECT_TRUE(result.success);
    EXPECT_GT(result.compression_ratio, 0.0f);
    EXPECT_LE(result.achieved_error, config.tt_epsilon);
    ASSERT_FALSE(result.compressed_data.empty());
    EXPECT_EQ(result.compressed_size, result.compressed_data.size());
    EXPECT_NEAR(result.compression_ratio,
                static_cast<float>(result.original_size) /
                    static_cast<float>(result.compressed_size),
                1e-6f);

    const std::vector<std::uint8_t> serialized_train(
        result.compressed_data.begin(), result.compressed_data.end());
    const auto restored = storage::TTTrain::deserialize(serialized_train);
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->mode_sizes, (std::vector<std::size_t>{2, 5}));
    EXPECT_EQ(restored->maxRank(), result.achieved_rank);
}

TEST(CompressionStrategyTest, TTDecompositionReportsAndRejectsToleranceViolation) {
    TTDecompositionStrategy strategy;
    const std::vector<float> data{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    const std::vector<std::size_t> mode_sizes{2, 5};
    CompressionConfig config;
    config.tt_epsilon = 1e-8f;
    config.max_tt_rank = 1;

    const auto result = strategy.compress(data.data(), data.size(), mode_sizes, config);
    EXPECT_FALSE(result.success);
    EXPECT_GT(result.achieved_error, config.tt_epsilon);
    EXPECT_NE(result.error_message.find("exceeds configured tolerance"),
              std::string::npos);
    ASSERT_FALSE(result.compressed_data.empty());
    EXPECT_EQ(result.compressed_size, result.compressed_data.size());

    storage::TensorTrainConfig reference_config;
    reference_config.eps = config.tt_epsilon;
    reference_config.max_rank = static_cast<std::size_t>(config.max_tt_rank);
    storage::TensorTrainDecomposer decomposer;
    const auto reference_stats = decomposer.decompose(data, mode_sizes, reference_config).second;
    EXPECT_NEAR(result.achieved_error,
                static_cast<float>(reference_stats.achieved_eps),
                1e-6f);
}

TEST(CompressionStrategyTest, TTDecompositionRejectsInvalidEpsilon) {
    TTDecompositionStrategy strategy;
    const float data[] = {1.0f, 2.0f, 3.0f, 4.0f};
    CompressionConfig config;
    config.tt_epsilon = 0.0f;

    const auto result = strategy.compress(data, 4, {2, 2}, config);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.error_message, "TT epsilon must be finite and in (0, 1]");
}

TEST(CompressionStrategyTest, TTDecompositionRejectsInvalidShapeRankAndNonFiniteInput) {
    TTDecompositionStrategy strategy;
    const float data[] = {1.0f, 2.0f, 3.0f, 4.0f};
    CompressionConfig config;

    const auto mismatched_shape = strategy.compress(data, 4, {2, 3}, config);
    EXPECT_FALSE(mismatched_shape.success);
    EXPECT_EQ(mismatched_shape.error_message,
              "TT mode-size product does not match input dimension");

    config.max_tt_rank = -2;
    const auto invalid_rank = strategy.compress(data, 4, {2, 2}, config);
    EXPECT_FALSE(invalid_rank.success);
    EXPECT_EQ(invalid_rank.error_message,
              "Maximum TT rank must be -1, 0, or a positive value");

    config.max_tt_rank = -1;
    const float non_finite_data[] = {
        1.0f, std::numeric_limits<float>::quiet_NaN(), 3.0f, 4.0f
    };
    const auto non_finite = strategy.compress(non_finite_data, 4, {2, 2}, config);
    EXPECT_FALSE(non_finite.success);
    EXPECT_EQ(non_finite.error_message, "TT input contains non-finite values");
}

TEST(CompressionStrategyTest, TTDecompositionRejectsModeProductOverflow) {
    TTDecompositionStrategy strategy;
    const float data[] = {1.0f, 2.0f, 3.0f, 4.0f};
    CompressionConfig config;
    const std::vector<std::size_t> mode_sizes{
        std::numeric_limits<std::size_t>::max(), 2
    };

    const auto result = strategy.compress(data, 4, mode_sizes, config);
    EXPECT_FALSE(result.success);
    EXPECT_EQ(result.error_message, "TT mode-size product overflows size_t");
}

TEST(CompressionStrategyTest, TTDecompositionEstimate) {
    TTDecompositionStrategy strategy;
    float data[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CompressionConfig config;
    config.tt_epsilon = 0.01f;

    float ratio = strategy.estimateRatio(data, 16, config);
    EXPECT_GT(ratio, 1.0f);  // Should estimate compression
    EXPECT_LT(ratio, 100.0f);  // But not extreme
}

TEST(CompressionStrategyTest, TTTrainRecompressionFailsWithoutSyntheticMetrics) {
    TTDecompositionStrategy strategy;
    storage::TTTrain train;
    train.mode_sizes = {2, 2, 2};
    train.cores.resize(3);

    CompressionConfig config;
    const auto result = strategy.compressTTTrain(train, config);

    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("does not support TTTrain recompression"),
              std::string::npos);
    EXPECT_EQ(result.original_size, 0u);
    EXPECT_EQ(result.compressed_size, 0u);
    EXPECT_EQ(result.achieved_rank, 0u);
}

TEST(CompressionStrategyTest, QuantizationDoesNotReportUnsupportedCompression) {
    QuantizationStrategy strategy(8);
    EXPECT_EQ(strategy.name(), "QUANTIZE_INT8");

    float data[8] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f};
    CompressionConfig config;

    const auto dense_result = strategy.compress(data, 8, {}, config);
    expectUnsupportedCompression(dense_result);
    EXPECT_NE(dense_result.error_message.find("not implemented"),
              std::string::npos);

    storage::TTTrain train;
    const auto train_result = strategy.compressTTTrain(train, config);
    expectUnsupportedCompression(train_result);
    EXPECT_NE(train_result.error_message.find("not implemented"),
              std::string::npos);
}

TEST(CompressionStrategyTest, QuantizationINT16) {
    QuantizationStrategy strategy(16);
    EXPECT_EQ(strategy.name(), "QUANTIZE_INT16");

    auto config = CompressionConfig();
    float ratio = strategy.estimateRatio(nullptr, 100, config);
    EXPECT_EQ(ratio, 2.0f);  // float32 to int16
}

TEST(CompressionStrategyTest, SamplingDoesNotReportUnsupportedCompression) {
    SamplingStrategy strategy(0.5f);
    EXPECT_EQ(strategy.name(), "SAMPLING");

    float data[100];
    for (int i = 0; i < 100; ++i) {
      data[i] = i * 0.1f;
    }

    CompressionConfig config;
    const auto dense_result = strategy.compress(data, 100, {}, config);
    expectUnsupportedCompression(dense_result);
    EXPECT_NE(dense_result.error_message.find("not implemented"),
              std::string::npos);

    storage::TTTrain train;
    const auto train_result = strategy.compressTTTrain(train, config);
    expectUnsupportedCompression(train_result);
    EXPECT_NE(train_result.error_message.find("not implemented"),
              std::string::npos);
}

TEST(CompressionStrategyTest, HashingDoesNotReportUnsupportedCompression) {
    HashingStrategy strategy(64);
    EXPECT_EQ(strategy.name(), "HASHING");

    float data[256];
    for (int i = 0; i < 256; ++i) {
      data[i] = i * 0.01f;
    }

    CompressionConfig config;
    const auto dense_result = strategy.compress(data, 256, {}, config);
    expectUnsupportedCompression(dense_result);
    EXPECT_NE(dense_result.error_message.find("not implemented"),
              std::string::npos);

    storage::TTTrain train;
    const auto train_result = strategy.compressTTTrain(train, config);
    expectUnsupportedCompression(train_result);
    EXPECT_NE(train_result.error_message.find("not implemented"),
              std::string::npos);
}

TEST(CompressionFactoryTest, CreateValidStrategies) {
    auto tt = CompressionFactory::create("TT_DECOMPOSITION");
    EXPECT_NE(tt, nullptr);
    EXPECT_EQ(tt->name(), "TT_DECOMPOSITION");

    auto q8 = CompressionFactory::create("QUANTIZE_INT8");
    EXPECT_NE(q8, nullptr);

    auto samp = CompressionFactory::create("SAMPLING");
    EXPECT_NE(samp, nullptr);
}

TEST(CompressionFactoryTest, CreateInvalidStrategy) {
    auto invalid = CompressionFactory::create("NONEXISTENT_STRATEGY");
    EXPECT_EQ(invalid, nullptr);
}

TEST(CompressionFactoryTest, RegisteredHandlesRetainSafeSharedOwnershipOnReplacement) {
    constexpr char kStrategyName[] = "TEST_REGISTERED_SHARED_OWNERSHIP";
    const auto first_calls = std::make_shared<std::atomic<std::size_t>>(0);
    const auto second_calls = std::make_shared<std::atomic<std::size_t>>(0);

    CompressionFactory::registerStrategy(
        kStrategyName,
        std::make_unique<RegistryTestCompressionStrategy>(
            "CUSTOM_V1", first_calls));
    auto first = CompressionFactory::create(kStrategyName);
    ASSERT_NE(first, nullptr);

    CompressionFactory::registerStrategy(
        kStrategyName,
        std::make_unique<RegistryTestCompressionStrategy>(
            "CUSTOM_V2", second_calls));
    auto second = CompressionFactory::create(kStrategyName);
    ASSERT_NE(second, nullptr);

    EXPECT_NE(first.get(), second.get());
    EXPECT_EQ(first->name(), "CUSTOM_V1");
    EXPECT_EQ(second->name(), "CUSTOM_V2");

    const float data[] = {1.0f};
    const std::vector<std::size_t> mode_sizes{1};
    CompressionConfig config;
    EXPECT_TRUE(first->compress(data, 1, mode_sizes, config).success);
    EXPECT_TRUE(second->compress(data, 1, mode_sizes, config).success);
    EXPECT_EQ(first_calls->load(), 1u);
    EXPECT_EQ(second_calls->load(), 1u);
}

TEST(CompressionFactoryTest, ConcurrentCreateAndReplacementRemainValid) {
    constexpr char kStrategyName[] = "TEST_REGISTERED_CONCURRENT_ACCESS";
    constexpr std::size_t kWorkerCount = 4;
    constexpr std::size_t kCallsPerWorker = 200;
    const auto call_count = std::make_shared<std::atomic<std::size_t>>(0);
    std::atomic<std::size_t> failures{0};
    const auto make_strategy = [call_count]() {
        return std::make_unique<RegistryTestCompressionStrategy>(
            "CONCURRENT_CUSTOM", call_count);
    };

    CompressionFactory::registerStrategy(kStrategyName, make_strategy());
    std::vector<std::thread> workers;
    workers.reserve(kWorkerCount);
    for (std::size_t worker = 0; worker < kWorkerCount; ++worker) {
        workers.emplace_back([&]() {
            const float data[] = {1.0f};
            const std::vector<std::size_t> mode_sizes{1};
            CompressionConfig config;
            for (std::size_t i = 0; i < kCallsPerWorker; ++i) {
                auto strategy = CompressionFactory::create(kStrategyName);
                if (!strategy || strategy->name() != "CONCURRENT_CUSTOM" ||
                    !strategy->compress(data, 1, mode_sizes, config).success) {
                    ++failures;
                }
            }
        });
    }

    for (std::size_t i = 0; i < kCallsPerWorker; ++i) {
        CompressionFactory::registerStrategy(kStrategyName, make_strategy());
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_EQ(failures.load(), 0u);
    EXPECT_EQ(call_count->load(), kWorkerCount * kCallsPerWorker);
}

// ============================================================================
// TensorSummaryTypes Tests
// ============================================================================

TEST(TensorSummaryTypesTest, AdapterSummaryCreation) {
    CompressionResult comp_result;
    comp_result.success = true;
    comp_result.compression_ratio = 2.5f;
    comp_result.achieved_rank = 8;

    auto summary = SummaryFactory::createAdapterSummary(
        "__adapters__:t1:legal:llama3", "llama3-8b", comp_result);

    EXPECT_EQ(summary.adapter_key, "__adapters__:t1:legal:llama3");
    EXPECT_EQ(summary.base_model_id, "llama3-8b");
    EXPECT_TRUE(summary.inference_ready);
    EXPECT_EQ(summary.avg_tt_rank, 8);
}

TEST(TensorSummaryTypesTest, PackageSummaryCreation) {
    std::vector<std::string> adapter_keys = {
        "__adapters__:t1:legal:llama3",
        "__adapters__:t1:legal:gpt4"
    };

    auto summary = SummaryFactory::createPackageSummary(
        "legal_package_v1", adapter_keys);

    EXPECT_EQ(summary.package_id, "legal_package_v1");
    EXPECT_EQ(summary.adapter_count, 2);
    EXPECT_EQ(summary.adapter_keys.size(), 2);
    EXPECT_TRUE(summary.production_ready);
}

TEST(TensorSummaryTypesTest, ShardSummaryCreation) {
    CompressionResult comp_result;
    comp_result.success = true;
    comp_result.compression_ratio = 1.5f;

    auto summary = SummaryFactory::createShardSummary(
        "shard_0", 1000, comp_result);

    EXPECT_EQ(summary.shard_id, "shard_0");
    EXPECT_EQ(summary.candidates_before_compression, 1000);
    EXPECT_EQ(summary.candidates_after_compression, static_cast<size_t>(1000 / 1.5f));
    EXPECT_TRUE(summary.shard_healthy);
}

TEST(TensorSummaryTypesTest, BaseSummaryMetadata) {
    AdapterSummary summary;
    summary.id = "test_adapter";
    summary.tenant_id = "tenant_1";
    summary.domain = "legal";
    summary.similarity_score = 0.92f;
    summary.confidence = 0.95f;

    EXPECT_EQ(summary.id, "test_adapter");
    EXPECT_EQ(summary.similarity_score, 0.92f);
    EXPECT_EQ(summary.confidence, 0.95f);
}

// ============================================================================
// RoutingStrategy Tests
// ============================================================================

TEST(PrioritizationTest, SimilarityBased) {
    SimilarityBasedPrioritization strategy;
    EXPECT_EQ(strategy.name(), "SIMILARITY_BASED");

    std::vector<BaseTensorSummary> summaries;
    
    BaseTensorSummary s1;
    s1.similarity_score = 0.9f;
    s1.confidence = 0.8f;
    summaries.push_back(s1);

    BaseTensorSummary s2;
    s2.similarity_score = 0.7f;
    s2.confidence = 0.85f;
    summaries.push_back(s2);

    // Test sorting
    EXPECT_TRUE(strategy.sort(summaries));
    EXPECT_GE(summaries[0].similarity_score, summaries[1].similarity_score);
}

TEST(PrioritizationTest, RankBased) {
    RankBasedPrioritization strategy;
    EXPECT_EQ(strategy.name(), "RANK_BASED");

    std::vector<BaseTensorSummary> summaries;
    BaseTensorSummary s;
    s.similarity_score = 0.8f;
    summaries.push_back(s);

    EXPECT_TRUE(strategy.sort(summaries));
}

TEST(PrioritizationTest, RankBasedParsesStrictUtcTimestamps) {
    RankBasedPrioritization strategy;
    strategy.rank_weight = 0.0f;
    strategy.freshness_weight = 1.0f;

    BaseTensorSummary fresh;
    fresh.created_at = utcTimestamp();
    BaseTensorSummary fractional;
    fractional.created_at = utcTimestamp(std::chrono::seconds{-1});
    fractional.created_at.insert(fractional.created_at.size() - 1, ".5");
    BaseTensorSummary invalid_date;
    invalid_date.created_at = "2026-02-30T25:61:61Z";
    BaseTensorSummary unsupported_offset;
    unsupported_offset.created_at = "2026-11-30T21:00:00+00:00";
    BaseTensorSummary future;
    future.created_at = utcTimestamp(std::chrono::hours{2});

    const std::vector<const BaseTensorSummary*> summaries{
        &fresh, &fractional, &invalid_date, &unsupported_offset, &future
    };
    const auto priorities = strategy.prioritize(summaries);

    ASSERT_EQ(priorities.size(), summaries.size());
    EXPECT_FLOAT_EQ(priorities[0], 1.0f);
    EXPECT_FLOAT_EQ(priorities[1], 1.0f);
    EXPECT_EQ(priorities[2], 0.0f);
    EXPECT_EQ(priorities[3], 0.0f);
    EXPECT_EQ(priorities[4], 0.0f);
}

TEST(PrioritizationTest, CostBased) {
    CostBasedPrioritization strategy;
    EXPECT_EQ(strategy.name(), "COST_BASED");

    std::vector<BaseTensorSummary> summaries;
    BaseTensorSummary s;
    s.similarity_score = 0.8f;
    s.compression_info.compression_ratio = 2.0f;
    summaries.push_back(s);

    EXPECT_TRUE(strategy.sort(summaries));
}

TEST(RoutingStrategyTest, QualityBasedRouting) {
    QualityBasedRouting strategy;
    EXPECT_EQ(strategy.name(), "QUALITY_BASED");

    std::vector<BaseTensorSummary> summaries;
    BaseTensorSummary s;
    s.similarity_score = 0.95f;
    s.confidence = 0.9f;
    s.compression_info.compression_ratio = 3.0f;
    summaries.push_back(s);

    index::AnnQueryContext context;
    auto decision = strategy.route(summaries, 100, 3.0f, context);

    EXPECT_EQ(decision.primary_target, "GRAPH_VALIDATION");
    EXPECT_GT(decision.confidence, 0.5f);
}

TEST(RoutingStrategyTest, ShardAwareRouting) {
    ShardAwareRouting strategy;
    EXPECT_EQ(strategy.name(), "SHARD_AWARE");

    std::vector<BaseTensorSummary> summaries;
    ShardSummary s;
    s.shard_id = "shard_0";
    s.shard_healthy = true;
    s.retrieval_latency_ms = 50.0f;
    summaries.push_back(s);

    index::AnnQueryContext context;
    auto decision = strategy.route(summaries, 100, 2.0f, context);

    EXPECT_NE(decision.primary_target, "");
}

TEST(AdaptiveRoutingTest, RecordOutcome) {
    AdaptiveRouting strategy;
    EXPECT_EQ(strategy.name(), "ADAPTIVE");

    RoutingDecision decision;
    decision.primary_target = "GRAPH_VALIDATION";

    strategy.recordOutcome(decision, true, 50.0f);
    strategy.recordOutcome(decision, true, 45.0f);
    strategy.recordOutcome(decision, false, 100.0f);

    index::AnnQueryContext context;
    const auto learned = strategy.route({}, 0, 1.0f, context);
    EXPECT_EQ(learned.primary_target, "GRAPH_VALIDATION");
    EXPECT_NEAR(learned.expected_latency_ms, 65.0f, 1e-5f);
    EXPECT_NE(learned.reason.find("3 learned observations"), std::string::npos);
}

TEST(AdaptiveRoutingTest, UsesFiniteBaselineAndDeterministicScoring) {
    AdaptiveRouting strategy;
    index::AnnQueryContext context;

    const auto baseline = strategy.route({}, 0, 1.0f, context);
    EXPECT_EQ(baseline.primary_target, "GRAPH_VALIDATION");
    EXPECT_FLOAT_EQ(baseline.expected_latency_ms, 0.0f);
    EXPECT_TRUE(std::isfinite(baseline.expected_latency_ms));

    RoutingDecision target_z;
    target_z.primary_target = "Z_TARGET";
    RoutingDecision target_a;
    target_a.primary_target = "A_TARGET";
    RoutingDecision slow_target;
    slow_target.primary_target = "SLOW_TARGET";
    RoutingDecision failed_target;
    failed_target.primary_target = "FAILED_TARGET";
    RoutingDecision invalid_target;
    invalid_target.primary_target = "INVALID_TARGET";
    RoutingDecision negative_target;
    negative_target.primary_target = "NEGATIVE_TARGET";
    RoutingDecision empty_target;

    strategy.recordOutcome(target_z, true, 100.0f);
    strategy.recordOutcome(target_a, true, 100.0f);
    strategy.recordOutcome(slow_target, true, 1000.0f);
    strategy.recordOutcome(failed_target, false, 0.0f);
    strategy.recordOutcome(invalid_target, true,
                           std::numeric_limits<float>::quiet_NaN());
    strategy.recordOutcome(negative_target, true, -1.0f);
    strategy.recordOutcome(empty_target, true, 1.0f);

    const auto first = strategy.route(
        {}, 0, std::numeric_limits<float>::quiet_NaN(), context);
    const auto second = strategy.route({}, 0, 1.0f, context);
    EXPECT_EQ(first.primary_target, "A_TARGET");
    EXPECT_EQ(second.primary_target, "A_TARGET");
    EXPECT_FLOAT_EQ(first.expected_latency_ms, 100.0f);
    EXPECT_NE(first.reason.find("1 learned observations"), std::string::npos);
    EXPECT_LE(static_cast<unsigned>(first.priority), 100u);
}

TEST(AdaptiveRoutingTest, CopiesKeepIndependentMetricSnapshots) {
    AdaptiveRouting original;
    RoutingDecision path_a;
    path_a.primary_target = "PATH_A";
    original.recordOutcome(path_a, true, 10.0f);

    AdaptiveRouting copied(original);
    RoutingDecision path_b;
    path_b.primary_target = "PATH_B";
    original.recordOutcome(path_b, true, 0.0f);

    index::AnnQueryContext context;
    EXPECT_EQ(original.route({}, 0, 1.0f, context).primary_target, "PATH_B");
    EXPECT_EQ(copied.route({}, 0, 1.0f, context).primary_target, "PATH_A");

    AdaptiveRouting assigned;
    assigned = original;
    EXPECT_EQ(assigned.route({}, 0, 1.0f, context).primary_target, "PATH_B");
}

TEST(AdaptiveRoutingTest, ConcurrentOutcomesAndRoutingAreSafe) {
    constexpr std::size_t kThreadCount = 6;
    constexpr std::size_t kIterations = 300;
    AdaptiveRouting strategy;
    std::atomic<std::size_t> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);

    for (std::size_t thread_index = 0;
         thread_index < kThreadCount;
         ++thread_index) {
        threads.emplace_back([&, thread_index]() {
            RoutingDecision outcome;
            outcome.primary_target =
                "TARGET_" + std::to_string(thread_index % 3);
            index::AnnQueryContext context;
            for (std::size_t i = 0; i < kIterations; ++i) {
                strategy.recordOutcome(
                    outcome, (i % 4) != 0, static_cast<float>(i % 40));
                const auto decision = strategy.route({}, 0, 2.0f, context);
                if (decision.primary_target.empty() ||
                    !std::isfinite(decision.confidence) ||
                    !std::isfinite(decision.expected_latency_ms) ||
                    decision.expected_latency_ms < 0.0f ||
                    decision.priority > 100) {
                    ++failures;
                }
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(failures.load(), 0u);
}

TEST(RoutingFactoryTest, CreateValidRoutingStrategies) {
    auto quality = RoutingFactory::createRouting("QUALITY_BASED");
    EXPECT_NE(quality, nullptr);

    auto shard = RoutingFactory::createRouting("SHARD_AWARE");
    EXPECT_NE(shard, nullptr);

    auto adaptive = RoutingFactory::createRouting("ADAPTIVE");
    EXPECT_NE(adaptive, nullptr);
}

TEST(RoutingFactoryTest, CreateValidPrioritizationStrategies) {
    auto sim = RoutingFactory::createPrioritization("SIMILARITY_BASED");
    EXPECT_NE(sim, nullptr);

    auto rank = RoutingFactory::createPrioritization("RANK_BASED");
    EXPECT_NE(rank, nullptr);

    auto cost = RoutingFactory::createPrioritization("COST_BASED");
    EXPECT_NE(cost, nullptr);
}

// ============================================================================
// RedundancyDetection Tests
// ============================================================================

TEST(RedundancyDetectionTest, SimilarityBased) {
    SimilarityBasedDetector detector;
    EXPECT_EQ(detector.name(), "SIMILARITY_BASED");

    std::vector<BaseTensorSummary> summaries;
    
    BaseTensorSummary s1;
    s1.id = "s1";
    s1.similarity_score = 0.9f;
    summaries.push_back(s1);

    BaseTensorSummary s2;
    s2.id = "s2";
    s2.similarity_score = 0.91f;  // Very similar
    summaries.push_back(s2);

    BaseTensorSummary s3;
    s3.id = "s3";
    s3.similarity_score = 0.5f;  // Different
    summaries.push_back(s3);

    std::vector<const BaseTensorSummary*> ptrs = {&s1, &s2, &s3};
    auto metrics = detector.detect(ptrs, 0.05f);

    EXPECT_EQ(metrics.total_candidates, 3u);
    EXPECT_EQ(metrics.redundant_count, 1u);
    EXPECT_EQ(metrics.unique_count, 2u);
    EXPECT_NEAR(metrics.redundancy_ratio, 1.0f / 3.0f, 1e-6f);
}

TEST(RedundancyDetectionTest, DenseSimilarityMatchesCountCandidatesNotPairs) {
    SimilarityBasedDetector detector;
    std::vector<BaseTensorSummary> summaries(4);
    std::vector<const BaseTensorSummary*> ptrs;
    ptrs.reserve(summaries.size());
    for (std::size_t i = 0; i < summaries.size(); ++i) {
        summaries[i].similarity_score = 0.5f + static_cast<float>(i) * 0.01f;
        ptrs.push_back(&summaries[i]);
    }

    const auto metrics = detector.detect(ptrs, 0.1f);

    EXPECT_EQ(metrics.total_candidates, 4u);
    EXPECT_EQ(metrics.redundant_count, 3u);
    EXPECT_EQ(metrics.unique_count, 1u);
    EXPECT_EQ(metrics.redundant_count + metrics.unique_count,
              metrics.total_candidates);
}

TEST(RedundancyDetectionTest, ContentHashDetector) {
    ContentHashDetector detector;
    EXPECT_EQ(detector.name(), "CONTENT_HASH");

    std::vector<BaseTensorSummary> summaries;
    
    BaseTensorSummary s1;
    s1.id = "same";
    s1.domain = "legal";
    s1.tenant_id = "t1";
    summaries.push_back(s1);

    BaseTensorSummary s2;
    s2.id = "same";  // Same content
    s2.domain = "legal";
    s2.tenant_id = "t1";
    summaries.push_back(s2);

    auto copy_summaries = summaries;
    auto removed = detector.deduplicate(copy_summaries, 0.0f);
    EXPECT_GT(removed.size(), 0);
}

TEST(RedundancyDetectionTest, EmbeddingBased) {
    EmbeddingBasedDetector detector;
    EXPECT_EQ(detector.name(), "EMBEDDING_BASED");

    std::vector<BaseTensorSummary> summaries;
    
    BaseTensorSummary s1;
    s1.domain = "legal";
    summaries.push_back(s1);

    BaseTensorSummary s2;
    s2.domain = "legal";
    summaries.push_back(s2);

    std::vector<const BaseTensorSummary*> ptrs = {&s1, &s2};
    auto metrics = detector.detect(ptrs, 0.1f);

    EXPECT_EQ(metrics.total_candidates, 2);
    EXPECT_EQ(metrics.redundant_count, 1u);
    EXPECT_EQ(metrics.unique_count, 1u);
}

TEST(RedundancyDetectionTest, DenseEmbeddingMatchesCountCandidatesNotPairs) {
    EmbeddingBasedDetector detector;
    std::vector<BaseTensorSummary> summaries(4);
    std::vector<const BaseTensorSummary*> ptrs;
    ptrs.reserve(summaries.size());
    for (auto& summary : summaries) {
        summary.domain = "legal";
        ptrs.push_back(&summary);
    }

    const auto metrics = detector.detect(ptrs, 0.1f);

    EXPECT_EQ(metrics.total_candidates, 4u);
    EXPECT_EQ(metrics.redundant_count, 3u);
    EXPECT_EQ(metrics.unique_count, 1u);
}

TEST(RedundancyDetectionTest, MetadataBased) {
    MetadataBasedDetector detector;
    EXPECT_EQ(detector.name(), "METADATA_BASED");

    BaseTensorSummary s1;
    s1.domain = "legal";
    s1.tenant_id = "t1";

    BaseTensorSummary s2;
    s2.domain = "legal";
    s2.tenant_id = "t1";

    EXPECT_TRUE(detector.areRedundant(s1, s2, 0.0f));

    std::vector<BaseTensorSummary> summaries(4);
    for (std::size_t i = 0; i < 3; ++i) {
        summaries[i].domain = "legal";
        summaries[i].tenant_id = "t1";
    }
    summaries[3].domain = "finance";
    summaries[3].tenant_id = "t1";
    std::vector<const BaseTensorSummary*> ptrs;
    ptrs.reserve(summaries.size());
    for (const auto& summary : summaries) {
        ptrs.push_back(&summary);
    }

    const auto metrics = detector.detect(ptrs, 0.0f);

    EXPECT_EQ(metrics.total_candidates, 4u);
    EXPECT_EQ(metrics.redundant_count, 2u);
    EXPECT_EQ(metrics.unique_count, 2u);
}

TEST(RedundancyDetectionTest, CompositeDetector) {
    auto composite = RedundancyFactory::createDefaultComposite();
    EXPECT_EQ(composite->name(), "COMPOSITE");

    std::vector<BaseTensorSummary> summaries;
    BaseTensorSummary s;
    s.similarity_score = 0.9f;
    summaries.push_back(s);

    auto removed = composite->deduplicate(summaries, 0.0f);
    // Should handle gracefully even if no duplicates
}

TEST(RedundancyDetectionTest, CompositeRejectsInvalidStrategiesAndWeights) {
    CompositeDetector composite;

    EXPECT_THROW(composite.addDetector(nullptr), std::invalid_argument);
    EXPECT_THROW(
        composite.addDetector(std::make_unique<SimilarityBasedDetector>(), -0.01f),
        std::invalid_argument);
    EXPECT_THROW(
        composite.addDetector(std::make_unique<SimilarityBasedDetector>(), 1.01f),
        std::invalid_argument);
    EXPECT_THROW(
        composite.addDetector(
            std::make_unique<SimilarityBasedDetector>(),
            std::numeric_limits<float>::quiet_NaN()),
        std::invalid_argument);
    EXPECT_THROW(
        composite.addDetector(
            std::make_unique<SimilarityBasedDetector>(),
            std::numeric_limits<float>::infinity()),
        std::invalid_argument);

    composite.addDetector(std::make_unique<SimilarityBasedDetector>(), 0.0f);
    composite.addDetector(std::make_unique<SimilarityBasedDetector>(), 1.0f);
}

TEST(RedundancyDetectionTest, CompositeMetricsStayBoundedForDenseMatches) {
    CompositeDetector composite;
    composite.addDetector(std::make_unique<SimilarityBasedDetector>(), 1.0f);

    std::vector<BaseTensorSummary> summaries(4);
    std::vector<const BaseTensorSummary*> ptrs;
    ptrs.reserve(summaries.size());
    for (std::size_t i = 0; i < summaries.size(); ++i) {
        summaries[i].similarity_score = 0.5f + static_cast<float>(i) * 0.01f;
        ptrs.push_back(&summaries[i]);
    }

    const auto metrics = composite.detect(ptrs, 0.1f);

    EXPECT_EQ(metrics.total_candidates, 4u);
    EXPECT_EQ(metrics.redundant_count, 3u);
    EXPECT_EQ(metrics.unique_count, 1u);
    EXPECT_EQ(metrics.redundant_count + metrics.unique_count,
              metrics.total_candidates);
}

TEST(RedundancyFactoryTest, CreateDetectors) {
    auto sim = RedundancyFactory::create("SIMILARITY_BASED");
    EXPECT_NE(sim, nullptr);

    auto hash = RedundancyFactory::create("CONTENT_HASH");
    EXPECT_NE(hash, nullptr);

    auto embed = RedundancyFactory::create("EMBEDDING_BASED");
    EXPECT_NE(embed, nullptr);

    auto composite = RedundancyFactory::createDefaultComposite();
    EXPECT_NE(composite, nullptr);
}

} // namespace test
} // namespace tensor
} // namespace themis
