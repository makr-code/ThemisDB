#include <gtest/gtest.h>

#include "tensor/tensor_compression_routing_accelerator.h"
#include "tensor/tensor_workflow_observability.h"

#include <limits>
#include <stdexcept>

namespace themis { namespace tensor { namespace test { 

TEST(TensorAccelerationTest, CompressionAndRoutingMatchCpuReference) {
    TensorCompressionRoutingAccelerator accelerator;

    const std::vector<float> input = {0.1f, -0.3f, 1.2f, -2.4f};
    const float scale = 0.1f;

    const auto cpu_quantized = accelerator.compressToInt8(input, scale, true);
    const auto dispatch_quantized = accelerator.compressToInt8(input, scale, false);
    EXPECT_EQ(dispatch_quantized, cpu_quantized);

    const std::vector<std::vector<float>> routes = {
        {1.0f, 0.0f, 0.5f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.5f},
    };

    const auto cpu_scores = accelerator.computeRoutingScores(input, routes, true);
    const auto dispatch_scores = accelerator.computeRoutingScores(input, routes, false);
    ASSERT_EQ(dispatch_scores.size(), cpu_scores.size());
    for (std::size_t i = 0; i < dispatch_scores.size(); ++i) {
        EXPECT_NEAR(dispatch_scores[i], cpu_scores[i], 1e-5f);
    }
}

TEST(TensorAccelerationTest, InvalidInputsHaveExplicitFailureState) {
    TensorCompressionRoutingAccelerator accelerator;

    const auto nan_compression = accelerator.tryCompressToInt8(
        {std::numeric_limits<float>::quiet_NaN()}, 0.1f, true);
    EXPECT_EQ(nan_compression.status, TensorAccelerationStatus::InvalidArgument);
    EXPECT_TRUE(nan_compression.data.empty());

    const auto invalid_scale = accelerator.tryCompressToInt8(
        {1.0f}, std::numeric_limits<float>::infinity(), true);
    EXPECT_EQ(invalid_scale.status, TensorAccelerationStatus::InvalidArgument);

    const auto ragged_scores = accelerator.tryComputeRoutingScores(
        {1.0f, 2.0f}, {{1.0f}, {2.0f, 3.0f}}, true);
    EXPECT_EQ(ragged_scores.status, TensorAccelerationStatus::InvalidArgument);
    EXPECT_TRUE(ragged_scores.data.empty());

    const auto overflowed_scores = accelerator.tryComputeRoutingScores(
        {std::numeric_limits<float>::max()},
        {{2.0f}}, true);
    EXPECT_EQ(overflowed_scores.status,
              TensorAccelerationStatus::BackendFailure);
    EXPECT_TRUE(overflowed_scores.data.empty());

    EXPECT_THROW(accelerator.compressToInt8({1.0f}, 0.0f, true),
                 std::invalid_argument);
}

TEST(TensorAccelerationTest, EmptyInputsAreSuccessfulAndDistinguishable) {
    TensorCompressionRoutingAccelerator accelerator;

    const auto compressed = accelerator.tryCompressToInt8({}, 0.1f, true);
    EXPECT_EQ(compressed.status, TensorAccelerationStatus::Success);
    EXPECT_TRUE(compressed.data.empty());

    const auto routed = accelerator.tryComputeRoutingScores({}, {}, true);
    EXPECT_EQ(routed.status, TensorAccelerationStatus::Success);
    EXPECT_TRUE(routed.data.empty());
}

TEST(TensorObservabilityTest, EmitsPrometheusAndDetectsSloViolation) {
    TensorWorkflowObservability obs;

    obs.recordPersistenceOp(4.0, true);
    obs.recordPersistenceOp(8.0, false);
    obs.recordTrainingTransition(TensorWorkflowObservability::TrainingState::Queued);
    obs.recordTrainingTransition(TensorWorkflowObservability::TrainingState::Running);
    obs.recordTrainingTransition(TensorWorkflowObservability::TrainingState::Retry);
    obs.recordTrainingTransition(TensorWorkflowObservability::TrainingState::Failed);
    obs.recordTrainingLatency(120.0);
    obs.recordTrainingLatency(360.0);
    obs.recordGpuDispatch(true, true, true);
    obs.recordCompressionLatency(5.0);
    obs.recordCompressionLatency(45.0);
    obs.recordRoutingLatency(3.0);
    obs.recordRoutingLatency(30.0);

    const auto text = obs.exportPrometheusText();
    EXPECT_NE(text.find("tensor_persistence_ops_total 2"), std::string::npos);
    EXPECT_NE(text.find("tensor_gpu_fallback_total 1"), std::string::npos);
    EXPECT_NE(text.find("tensor_training_latency_p95_ms"), std::string::npos);

    TensorWorkflowSloConfig cfg;
    cfg.max_p95_training_ms = 200.0;
    cfg.max_p95_compression_ms = 10.0;
    cfg.max_p95_routing_ms = 10.0;
    cfg.max_error_rate = 0.05;

    const auto summary = obs.evaluateSlo(cfg);
    EXPECT_FALSE(summary.healthy);
    EXPECT_GT(summary.p95_latency_ms.at("training"), cfg.max_p95_training_ms);
    EXPECT_FALSE(summary.violations.empty());
}
} } } // namespace themis::tensor::test
