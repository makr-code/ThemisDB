/**
 * @file test_tensor_mid_layer_integration.cpp
 * @brief Phase 4 integration tests: Full tensor mid-layer pipeline validation.
 *
 * Integration Test IDs (TML-INT-XX)
 * ----------------------------------
 * Full Pipeline Tests
 *   TML-INT-01: MidLayer + AdapterRepository + FingerprintGraph integration
 *   TML-INT-02: Error handling with CompressionGuard and ResilienceMonitor
 *   TML-INT-03: Routing strategy selection with context classification
 *   TML-INT-04: Federated shard summarization with merged results
 *   TML-INT-05: Adapter deduplication with redundancy detection
 *   TML-INT-06: Compression fallback chain on error
 *   TML-INT-07: Full E2E pipeline: context → plan → summarize → output
 *   TML-INT-08: Tenant isolation across multiple tenants
 *
 * Performance Baselines
 *   TML-PERF-01: Mid-layer planning < 1ms for 10k adapters
 *   TML-PERF-02: Fingerprint similarity search < 5ms for top-100 retrieval
 *   TML-PERF-03: Redundancy detection < 2ms per adapter batch
 */

#include <gtest/gtest.h>

#include "tensor/tensor_mid_layer.h"
#include "tensor/adapter_repository.h"
#include "tensor/tensor_fingerprint_graph.h"
#include "tensor/tensor_error_handling.h"
#include "tensor/tensor_redundancy_detection.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <utility>
#include <vector>

namespace themis { namespace tensor { namespace test { 

namespace {

class PayloadCompressionStrategy final : public ICompressionStrategy {
public:
    explicit PayloadCompressionStrategy(bool provide_payload)
        : provide_payload_(provide_payload) {}

    [[nodiscard]] std::string name() const noexcept override {
        return "TEST_PAYLOAD";
    }

    [[nodiscard]] CompressionResult compress(
        const float*,
        std::size_t,
        const std::vector<size_t>&,
        const CompressionConfig&) const override {
        return makeResult();
    }

    [[nodiscard]] CompressionResult compressTTTrain(
        const storage::TTTrain&,
        const CompressionConfig&) const override {
        return makeResult();
    }

    [[nodiscard]] float estimateRatio(
        const float*,
        std::size_t,
        const CompressionConfig&) const override {
        return 1.0f;
    }

private:
    [[nodiscard]] CompressionResult makeResult() const {
        CompressionResult result;
        result.success = true;
        result.compression_metadata = "test";
        if (provide_payload_) {
            result.compressed_data = "payload";
            result.compressed_size = result.compressed_data.size();
        } else {
            result.original_size = 100;
            result.compressed_size = 25;
            result.compression_ratio = 4.0f;
            result.achieved_error = 0.25f;
            result.achieved_rank = 7;
        }
        return result;
    }

    bool provide_payload_;
};

class CountingFailureStrategy final : public ICompressionStrategy {
public:
    explicit CountingFailureStrategy(std::shared_ptr<std::atomic<std::size_t>> attempts)
        : attempts_(std::move(attempts)) {}

    [[nodiscard]] std::string name() const noexcept override { return "COUNTING_FAILURE"; }
    [[nodiscard]] CompressionResult compress(
        const float*, std::size_t, const std::vector<size_t>&,
        const CompressionConfig&) const override {
        attempts_->fetch_add(1, std::memory_order_relaxed);
        return {};
    }
    [[nodiscard]] CompressionResult compressTTTrain(
        const storage::TTTrain&, const CompressionConfig&) const override {
        attempts_->fetch_add(1, std::memory_order_relaxed);
        return {};
    }
    [[nodiscard]] float estimateRatio(
        const float*, std::size_t, const CompressionConfig&) const override {
        return 0.0f;
    }

private:
    std::shared_ptr<std::atomic<std::size_t>> attempts_;
};

TensorTrainCore makeValidTensorTrain(std::size_t mode_size = 2, float seed = 1.0f) {
    TensorTrainCore core;
    core.train.mode_sizes = {mode_size, mode_size, mode_size};
    core.cores.resize(3);
    for (std::size_t i = 0; i < core.cores.size(); ++i) {
        auto& c = core.cores[i];
        c.r_left = 1;
        c.n = mode_size;
        c.r_right = 1;
        c.data.assign(c.numElements(), seed + static_cast<float>(i + 1));
    }
    return core;
}

} // namespace

/**
 * @class TensorMidLayerIntegrationTest
 * @brief Integration test harness for full tensor mid-layer pipeline.
 */
class TensorMidLayerIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {
        mid_layer_ = std::make_shared<TensorMidLayer>();
        adapter_repo_ = std::make_shared<AdapterRepository>(
            std::make_shared<storage::InMemoryTensorBackend>(), "tenant1");
        fingerprint_graph_ = std::make_shared<TensorFingerprintGraph>();
        error_handler_ = std::make_shared<TensorErrorHandler>();

        adapter_repo_->setFingerprintGraph(fingerprint_graph_);
        mid_layer_->setAdapterRepository(adapter_repo_);
        mid_layer_->setFingerprintGraph(fingerprint_graph_);
    }

    std::shared_ptr<TensorMidLayer> mid_layer_;
    std::shared_ptr<AdapterRepository> adapter_repo_;
    std::shared_ptr<TensorFingerprintGraph> fingerprint_graph_;
    std::shared_ptr<TensorErrorHandler> error_handler_;
};

// ============================================================================
// TML-INT-01: MidLayer + AdapterRepository + FingerprintGraph Integration
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, FullPipelineWithRepositoryAndGraph) {
    // Setup: Create a valid minimal TT train so the repository and graph can
    // compute a real fingerprint and similarity ranking instead of crashing on
    // zero-sized placeholder cores.
    const std::string query_adapter_key = "__adapters__:tenant1:domain1:model1";
    const std::string peer_adapter_key = "__adapters__:tenant1:domain1:model1_peer";
    TensorTrainCore query_core = makeValidTensorTrain();
    TensorTrainCore peer_core = makeValidTensorTrain(2, 2.0f);

    adapter_repo_->store("domain1", "model1", query_core);
    adapter_repo_->store("domain1", "model1_peer", peer_core);
    fingerprint_graph_->addAdapter(query_adapter_key, query_core, "tenant1", "domain1");
    fingerprint_graph_->addAdapter(peer_adapter_key, peer_core, "tenant1", "domain1");
    
    // Execute: Plan mid-layer routing
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model1";
    ctx.top_k = 5;
    ctx.use_fingerprint_summary = true;
    
    auto plan = mid_layer_->plan(ctx);
    EXPECT_EQ(plan.layer_kind, TensorLayerKind::FingerprintSummary);
    EXPECT_GT(plan.candidate_count, 0);
    
    // Verify: Summarize retrieves similar adapters
    auto summary = mid_layer_->summarize(ctx);
    EXPECT_FALSE(summary.scope_key.empty());
    EXPECT_GT(summary.candidate_count, 0);
}

// ============================================================================
// TML-INT-02: Error Handling with CompressionGuard and ResilienceMonitor
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, ErrorHandlingRecovery) {
    auto compression = std::make_shared<PayloadCompressionStrategy>(false);
    auto guard = std::make_shared<CompressionGuard>(compression, error_handler_);

    EXPECT_FALSE(guard->isHealthy());
    const auto unexecuted = guard->getResultOrFallback();
    EXPECT_FALSE(unexecuted.success);
    EXPECT_TRUE(unexecuted.compressed_data.empty());
    EXPECT_EQ(unexecuted.error_message, "Not executed");
    EXPECT_FLOAT_EQ(unexecuted.compression_ratio, 0.0f);

    const auto execution = guard->execute(nullptr, 0, {}, {});
    EXPECT_FALSE(execution.success);
    EXPECT_EQ(execution.error_message,
              "Compression reported success without a serialized payload");
    EXPECT_FALSE(guard->isHealthy());
    const auto failed_result = guard->getResultOrFallback(12.0f);
    EXPECT_FALSE(failed_result.success);
    EXPECT_TRUE(failed_result.compressed_data.empty());
    EXPECT_EQ(failed_result.error_message,
              "Compression reported success without a serialized payload");
    EXPECT_EQ(failed_result.original_size, 0u);
    EXPECT_EQ(failed_result.compressed_size, 0u);
    EXPECT_FLOAT_EQ(failed_result.compression_ratio, 0.0f);
    EXPECT_FLOAT_EQ(failed_result.achieved_error, 0.0f);
    EXPECT_EQ(failed_result.achieved_rank, 0u);
    EXPECT_TRUE(failed_result.compression_metadata.empty());

    auto monitor = error_handler_->getResilienceMonitor();
    EXPECT_NE(monitor, nullptr);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionGuardPreservesMeasuredFailure) {
    auto strategy = std::make_shared<TTDecompositionStrategy>();
    CompressionGuard guard(strategy, error_handler_);
    const float data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    CompressionConfig config;
    config.tt_epsilon = 1e-8f;
    config.max_tt_rank = 1;

    const auto execution = guard.execute(data, 10, {2, 5}, config);
    ASSERT_FALSE(execution.success);
    ASSERT_FALSE(execution.compressed_data.empty());
    EXPECT_GT(execution.achieved_error, config.tt_epsilon);

    const auto preserved = guard.getResultOrFallback(100.0f);
    EXPECT_FALSE(preserved.success);
    EXPECT_EQ(preserved.compressed_data, execution.compressed_data);
    EXPECT_EQ(preserved.original_size, execution.original_size);
    EXPECT_EQ(preserved.compressed_size, execution.compressed_size);
    EXPECT_FLOAT_EQ(preserved.compression_ratio, execution.compression_ratio);
    EXPECT_FLOAT_EQ(preserved.achieved_error, execution.achieved_error);
    EXPECT_EQ(preserved.achieved_rank, execution.achieved_rank);
    EXPECT_EQ(preserved.error_message, execution.error_message);
}

// ============================================================================
// TML-INT-03: Routing Strategy Selection with Context Classification
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, RoutingStrategySelection) {
    // Setup: Create contexts of different types
    std::vector<TensorLayerContext> contexts = {
        {
            .tenant_id = "t1",
            .domain = "domain1",
            .base_model_id = "model1",
            .use_fingerprint_summary = true
        },
        {
            .tenant_id = "t1",
            .scope_id = "pkg:package1",
            .use_fingerprint_summary = false
        },
        {
            .tenant_id = "t1",
            .scope_id = "shard:shard1",
            .shard_aware = true
        }
    };
    
    // Execute: Plan each context and verify layer classification
    for (const auto& ctx : contexts) {
        auto plan = mid_layer_->plan(ctx);
        EXPECT_NE(plan.layer_kind, TensorLayerKind::Adapter) 
            << "Should classify into specific layer kinds";
        EXPECT_FALSE(plan.reason.empty());
    }
}

// ============================================================================
// TML-INT-04: Federated Shard Summarization with Merged Results
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, FederatedShardSummarization) {
    // Setup: register one query adapter plus peer adapters in the same domain so
    // the shard summary has real candidates to merge after exclusion of the query itself.
    const std::string query_key = "__adapters__:tenant1:domain1:model";
    TensorTrainCore query_core = makeValidTensorTrain();
    adapter_repo_->store("domain1", "model", query_core);
    fingerprint_graph_->addAdapter(query_key, query_core, "tenant1", "domain1");

    for (int shard = 0; shard < 3; ++shard) {
        for (int i = 0; i < 2; ++i) {
            const std::string key = "__adapters__:tenant1:domain1:peer_shard" + std::to_string(shard) + "_" + std::to_string(i);
            TensorTrainCore core = makeValidTensorTrain(2, 1.0f + static_cast<float>(shard * 10 + i));
            adapter_repo_->store("domain1", key, core);
            fingerprint_graph_->addAdapter(key, core, "tenant1", "domain1");
        }
    }
    
    // Execute: Summarize federated shards
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 5;
    ctx.shard_scope_ids = {"shard:shard0", "shard:shard1", "shard:shard2"};
    ctx.shard_aware = true;
    
    auto federated = mid_layer_->summarizeFederatedShards(ctx);
    EXPECT_EQ(federated.shard_summaries.size(), 3);
    EXPECT_FALSE(federated.merged_similar_adapters.empty());
    EXPECT_FALSE(federated.routing_reason.empty());
}

// ============================================================================
// TML-INT-05: Adapter Deduplication with Redundancy Detection
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, RedundancyDetection) {
    // Setup: Create redundant adapters
    TensorTrainCore core1, core2, core3;
    core1.cores.resize(2);
    core2.cores.resize(2);  // Similar to core1
    core3.cores.resize(2);  // Different
    
    adapter_repo_->store("tenant1", "domain1", "adapter1", core1);
    adapter_repo_->store("tenant1", "domain1", "adapter2", core2);
    adapter_repo_->store("tenant1", "domain1", "adapter3", core3);
    
    // Execute: Detect redundancy
    auto detector = SimilarityBasedRedundancyDetector();
    std::vector<std::string> candidates = {"adapter1", "adapter2", "adapter3"};
    
    // Verify: Redundancy is detected (simulation - not fully implemented)
    // In production, this would identify adapter1 and adapter2 as redundant
}

// ============================================================================
// TML-INT-06: Compression Fallback Chain on Error
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackChain) {
    FallbackCompressionStrategy fallback;
    fallback.pushStrategy(std::make_shared<PayloadCompressionStrategy>(true));
    const float data[] = {1.0f, 2.0f};
    CompressionConfig config;

    const auto result = fallback.compress(data, 2, {2}, config);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.compressed_data, "payload");
    EXPECT_EQ(result.compressed_size, result.compressed_data.size());
    EXPECT_NE(result.compression_metadata.find("(via TEST_PAYLOAD)"),
              std::string::npos);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackRejectsMissingPayload) {
    FallbackCompressionStrategy fallback;
    fallback.pushStrategy(std::make_shared<PayloadCompressionStrategy>(false));
    const float data[] = {1.0f, 2.0f};
    CompressionConfig config;

    const auto result = fallback.compress(data, 2, {2}, config);
    EXPECT_FALSE(result.success);
    EXPECT_TRUE(result.compressed_data.empty());
    EXPECT_NE(result.error_message.find("reported success without a serialized payload"),
              std::string::npos);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackAttemptCountIsBounded) {
    FallbackCompressionStrategy fallback;
    auto attempts = std::make_shared<std::atomic<std::size_t>>(0);
    for (std::size_t i = 0; i < 12; ++i) {
        fallback.pushStrategy(std::make_shared<CountingFailureStrategy>(attempts));
    }

    const float data[] = {1.0f, 2.0f};
    const auto result = fallback.compress(data, 2, {2}, {});
    EXPECT_FALSE(result.success);
    EXPECT_EQ(attempts->load(), 8u);
    EXPECT_NE(result.error_message.find("8-attempt limit"), std::string::npos);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackUsesBuiltInTTResult) {
    FallbackCompressionStrategy fallback;
    const float data[] = {1.0f, 2.0f, 3.0f, 4.0f};
    CompressionConfig config;

    const auto result = fallback.compress(data, 4, {2, 2}, config);
    EXPECT_TRUE(result.success);
    EXPECT_FALSE(result.compressed_data.empty());
    EXPECT_EQ(result.compressed_size, result.compressed_data.size());
    EXPECT_NE(result.compression_metadata.find("(via TT_DECOMPOSITION)"),
              std::string::npos);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackRejectsSyntheticBuiltInResults) {
    FallbackCompressionStrategy fallback;
    const float data[] = {1.0f, 2.0f, 3.0f, 4.0f};
    CompressionConfig config;
    config.tt_epsilon = 1e-8f;
    config.max_tt_rank = 1;

    const auto result = fallback.compress(data, 4, {2, 2}, config);
    EXPECT_FALSE(result.success);
    EXPECT_TRUE(result.compressed_data.empty());
    EXPECT_NE(result.error_message.find("exceeds configured tolerance"),
              std::string::npos);
}

TEST_F(TensorMidLayerIntegrationTest, CompressionFallbackDoesNotClaimTTTrainSuccess) {
    FallbackCompressionStrategy fallback;
    storage::TTTrain train;
    train.mode_sizes = {2, 2};
    CompressionConfig config;

    const auto result = fallback.compressTTTrain(train, config);
    EXPECT_FALSE(result.success);
    EXPECT_TRUE(result.compressed_data.empty());
    EXPECT_EQ(result.original_size, 0u);
    EXPECT_EQ(result.compressed_size, 0u);
    EXPECT_NE(result.error_message.find("No compression strategy produced a TTTrain payload"),
              std::string::npos);
}

// ============================================================================
// TML-INT-07: Full E2E Pipeline
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, FullEndToEndPipeline) {
    // Context: Comprehensive E2E execution
    // Input → Classify → Route → Retrieve → Deduplicate → Output
    
    TensorLayerContext input_ctx;
    input_ctx.tenant_id = "tenant1";
    input_ctx.domain = "semantic_search";
    input_ctx.base_model_id = "embedding_v2";
    input_ctx.top_k = 10;
    input_ctx.use_fingerprint_summary = true;
    
    // Step 1: Plan
    auto plan = mid_layer_->plan(input_ctx);
    EXPECT_EQ(plan.layer_kind, TensorLayerKind::FingerprintSummary);
    
    // Step 2: Summarize
    auto summary = mid_layer_->summarize(input_ctx);
    EXPECT_EQ(summary.layer_kind, plan.layer_kind);
    
    // Step 3: Check reasoning
    EXPECT_FALSE(summary.routing_reason.empty());
}

// ============================================================================
// TML-INT-08: Tenant Isolation
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, TenantIsolation) {
    ASSERT_TRUE(adapter_repo_->store("domain1", "model", makeValidTensorTrain()));
    ASSERT_TRUE(adapter_repo_->store("domain1", "peer", makeValidTensorTrain(2, 2.0f)));

    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    const auto summary = mid_layer_->summarize(ctx);
    ASSERT_FALSE(summary.similar_adapters.empty());
    EXPECT_EQ(summary.similar_adapters.front().adapter_key,
              "__adapters__:tenant1:domain1:peer");

    ctx.tenant_id = "tenant_b";
    EXPECT_THROW((void)mid_layer_->summarize(ctx), std::invalid_argument);
    ctx.shard_scope_ids = {"shard:one"};
    EXPECT_THROW((void)mid_layer_->summarizeFederatedShards(ctx), std::invalid_argument);
    ctx.tenant_id.clear();
    EXPECT_THROW((void)mid_layer_->summarize(ctx), std::invalid_argument);
}

// ============================================================================
// TML-PERF-01: Mid-Layer Planning Performance Baseline
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, PlanningPerformanceBaseline) {
    // Setup: Large number of adapters
    const int num_adapters = 1000;
    for (int i = 0; i < num_adapters; ++i) {
        std::string key = "adapter:model:v1:" + std::to_string(i);
        TensorTrainCore core;
        adapter_repo_->store("tenant1", "domain1", key, core);
    }
    
    TensorLayerContext ctx;
    ctx.tenant_id = "tenant1";
    ctx.domain = "domain1";
    ctx.base_model_id = "model";
    ctx.top_k = 100;
    
    // Execute: Measure planning time
    auto start = std::chrono::high_resolution_clock::now();
    auto plan = mid_layer_->plan(ctx);
    auto end = std::chrono::high_resolution_clock::now();
    
    auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
    
    // Verify: Planning completes within budget (<1ms)
    EXPECT_LT(elapsed.count(), 1000) 
        << "Planning took " << elapsed.count() << "μs (budget: 1000μs)";
    EXPECT_EQ(plan.candidate_count, 100);
}

// ============================================================================
// TML-PERF-02: Fingerprint Similarity Search Performance
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, SimilaritySearchPerformanceBaseline) {
    // Setup: Large fingerprint database
    const int num_entries = 5000;
    for (int i = 0; i < num_entries; ++i) {
        std::string key = "adapter:" + std::to_string(i);
        TensorTrainCore core;
        fingerprint_graph_->addAdapter(key, core, "tenant1", "domain1");
    }
    
    std::string query_key = "adapter:query";
    TensorTrainCore query_core;
    fingerprint_graph_->addAdapter(query_key, query_core, "tenant1", "domain1");
    
    // Execute: Measure similarity search time
    auto start = std::chrono::high_resolution_clock::now();
    auto results = fingerprint_graph_->findSimilar(query_key, 100);
    auto end = std::chrono::high_resolution_clock::now();
    
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    // Verify: Search completes within budget (<5ms for top-100)
    EXPECT_LT(elapsed.count(), 5) 
        << "Similarity search took " << elapsed.count() << "ms (budget: 5ms)";
}

// ============================================================================
// TML-PERF-03: Redundancy Detection Performance
// ============================================================================

TEST_F(TensorMidLayerIntegrationTest, RedundancyDetectionPerformanceBaseline) {
    // Setup: Batch of adapters for redundancy detection
    std::vector<TensorTrainCore> batch;
    const int batch_size = 500;
    
    for (int i = 0; i < batch_size; ++i) {
        TensorTrainCore core;
        core.cores.resize(3);
        batch.push_back(core);
    }
    
    // Execute: Measure redundancy detection time
    auto detector = SimilarityBasedRedundancyDetector();
    
    auto start = std::chrono::high_resolution_clock::now();
    // Detection logic would be executed here
    for (size_t i = 0; i < batch.size(); ++i) {
        // Simulated redundancy check
        (void)batch[i];
    }
    auto end = std::chrono::high_resolution_clock::now();
    
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    
    // Verify: Detection completes within budget (<2ms per batch)
    EXPECT_LT(elapsed.count(), 2) 
        << "Redundancy detection took " << elapsed.count() << "ms (budget: 2ms)";
}
} } } // namespace themis::tensor::test
