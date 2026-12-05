// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "training/ada_lora_adapter.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace themis::training;

TEST(TrainingAdaLoRAEdgeRegressions, AddLayerDeterministicInitializationByName) {
    AdaLoRAAdapter first(4, 8.0f, 16);
    AdaLoRAAdapter second(4, 8.0f, 16);

    first.addLayer("stable_layer", 16, 16, 4, 8.0f);
    second.addLayer("stable_layer", 16, 16, 4, 8.0f);

    const auto [b1, a1] = first.getWeights("stable_layer");
    const auto [b2, a2] = second.getWeights("stable_layer");

    ASSERT_EQ(b1.size(), b2.size());
    ASSERT_EQ(a1.size(), a2.size());
    for (size_t i = 0; i < b1.size(); ++i) {
        EXPECT_FLOAT_EQ(b1[i], b2[i]);
    }
    for (size_t i = 0; i < a1.size(); ++i) {
        EXPECT_FLOAT_EQ(a1[i], a2[i]);
    }
}

TEST(TrainingAdaLoRAEdgeRegressions, ReallocateRanksBudgetBelowLayerCountThrows) {
    AdaLoRAAdapter adapter(4, 8.0f, 16);
    adapter.addLayer("layer_1", 32, 32, 4, 8.0f);
    adapter.addLayer("layer_2", 32, 32, 4, 8.0f);
    adapter.addLayer("layer_3", 32, 32, 4, 8.0f);

    EXPECT_THROW(adapter.reallocateRanks(2), std::invalid_argument);
}

TEST(TrainingAdaLoRAEdgeRegressions, ReallocateRanksZeroImportanceDeterministicDistribution) {
    AdaLoRAAdapter adapter(4, 8.0f, 16);
    adapter.addLayer("layer_a", 32, 32, 4, 8.0f);
    adapter.addLayer("layer_b", 32, 32, 4, 8.0f);
    adapter.addLayer("layer_c", 32, 32, 4, 8.0f);

    const auto result = adapter.reallocateRanks(5);
    EXPECT_TRUE(result.success);
    EXPECT_EQ(result.total_active_rank, 5u);
    EXPECT_EQ(adapter.getActiveRank("layer_a"), 2u);
    EXPECT_EQ(adapter.getActiveRank("layer_b"), 2u);
    EXPECT_EQ(adapter.getActiveRank("layer_c"), 1u);
}

TEST(TrainingAdaLoRAEdgeRegressions, SensitivityEmaIncludesPQLambdaTripletTerms) {
    AdaLoRAAdapter adapter(1, 2.0f, 1);
    adapter.addLayer("projection", 1, 1, 1);
    adapter.setWeights("projection", {1.0f}, {1.0f});
    adapter.setSensitivityBetas(0.5f, 0.5f);

    adapter.updateImportanceFromGradients("projection", {1.0f}, {1.0f}, {1.0f});
    EXPECT_NEAR(adapter.getTripletScores("projection").at(0), 0.375f, 1e-7f);
    adapter.updateImportanceFromGradients("projection", {1.0f}, {1.0f}, {1.0f});
    EXPECT_NEAR(adapter.getTripletScores("projection").at(0), 0.5625f, 1e-7f);
    EXPECT_EQ(adapter.sensitivityBetas(), (std::pair<float, float>{0.5f, 0.5f}));
    EXPECT_THROW(adapter.setSensitivityBetas(1.0f, 0.5f), std::invalid_argument);
}

TEST(TrainingAdaLoRAEdgeRegressions, TiedGlobalRankAllocationUsesStableOrder) {
    AdaLoRAAdapter adapter(2, 4.0f, 5);
    adapter.addLayer("first", 1, 1, 2);
    adapter.addLayer("second", 1, 1, 2);
    adapter.addLayer("third", 1, 1, 2);

    const auto result = adapter.reallocateRanks(5);
    EXPECT_EQ(result.total_active_rank, 5u);
    EXPECT_EQ(adapter.getActiveRank("first"), 2u);
    EXPECT_EQ(adapter.getActiveRank("second"), 2u);
    EXPECT_EQ(adapter.getActiveRank("third"), 1u);
    EXPECT_THROW(adapter.reallocateRanks(2), std::invalid_argument);
    EXPECT_THROW(adapter.reallocateRanks(7), std::invalid_argument);
}

TEST(TrainingAdaLoRAEdgeRegressions, CubicScheduleReallocatesAtDeltaTInsideBudgetPhase) {
    AdaLoRAAdapter adapter(2, 4.0f, 2);
    adapter.addLayer("projection", 1, 1, 2);
    adapter.setWeights("projection", {1.0f, 1.0f}, {0.0f, 0.0f});
    adapter.setBudgetSchedule(2, 1, 2, 2, 8, 2);

    for (size_t step = 0; step < 3; ++step) {
        (void)adapter.trainBatch("projection", {1.0f}, {1.0f}, 1, 0.001f);
        EXPECT_EQ(adapter.getActiveRank("projection"), 2u);
    }
    (void)adapter.trainBatch("projection", {1.0f}, {1.0f}, 1, 0.001f);
    EXPECT_EQ(adapter.stepCount(), 4u);
    EXPECT_EQ(adapter.getActiveRank("projection"), 1u);
}

TEST(TrainingAdaLoRAEdgeRegressions, CubicScheduleUsesFlooredCubicBudget) {
    AdaLoRAAdapter adapter(12, 4.0f, 12);
    adapter.setBudgetSchedule(10, 2, 2, 2, 10, 2);

    EXPECT_EQ(adapter.budgetAt(2, 10), 10u);
    EXPECT_EQ(adapter.budgetAt(4, 10), 5u);
    EXPECT_EQ(adapter.budgetAt(6, 10), 3u);
    EXPECT_EQ(adapter.budgetAt(8, 10), 2u);
}

TEST(TrainingAdaLoRAEdgeRegressions, OrthogonalityPenaltyIncludesMaskedTriplets) {
    AdaLoRAAdapter adapter(2, 4.0f, 1);
    adapter.addLayer("projection", 1, 1, 2);
    adapter.setWeights("projection", {1.0f, 100.0f}, {1.0f, 100.0f});
    const auto penalty = adapter.orthogonalityPenalty("projection");
    const auto gradients = adapter.orthogonalityPenaltyGradients("projection");
    ASSERT_GT(penalty, 0.0);
    ASSERT_NE(gradients.first[1], 0.0f);
    ASSERT_NE(gradients.second[1], 0.0f);

    (void)adapter.reallocateRanks(1);

    EXPECT_DOUBLE_EQ(adapter.orthogonalityPenalty("projection"), penalty);
    const auto gradients_after = adapter.orthogonalityPenaltyGradients("projection");
    EXPECT_EQ(gradients_after.first, gradients.first);
    EXPECT_EQ(gradients_after.second, gradients.second);
}

TEST(TrainingAdaLoRAEdgeRegressions, MseRegularizerUpdatesMaskedFactors) {
    AdaLoRAAdapter adapter(2, 4.0f, 1);
    adapter.addLayer("projection", 1, 1, 2);
    adapter.setWeights("projection", {1.0f, 100.0f}, {1.0f, 100.0f});
    (void)adapter.reallocateRanks(1);
    adapter.setOrthogonalityRegWeight(1.0e-8f);
    const auto before = adapter.getWeights("projection");

    (void)adapter.trainBatch("projection", {1.0f}, {2.0f}, 1, 0.1f);

    const auto after = adapter.getWeights("projection");
    EXPECT_NE(after.first[1], before.first[1]);
    EXPECT_NE(after.second[1], before.second[1]);
}

TEST(TrainingAdaLoRAEdgeRegressions, CausalLmRegularizerUpdatesMaskedFactors) {
    AdaLoRAAdapter adapter(2, 4.0f, 1);
    adapter.addLayer("projection", 1, 1, 2);
    adapter.setWeights("projection", {1.0f, 100.0f}, {1.0f, 100.0f});
    (void)adapter.reallocateRanks(1);
    adapter.setOrthogonalityRegWeight(1.0e-8f);
    const auto before = adapter.getWeights("projection");

    (void)adapter.trainCausalLmBatch(
        {1.0f}, {0.0f}, {0}, {}, 1, 0.1f, 1.0f);

    const auto after = adapter.getWeights("projection");
    EXPECT_NE(after.first[1], before.first[1]);
    EXPECT_NE(after.second[1], before.second[1]);
}

TEST(TrainingAdaLoRAEdgeRegressions, MaskedTripletsCanReactivateUntilFinalize) {
    AdaLoRAAdapter adapter(2, 4.0f, 1);
    adapter.addLayer("projection", 1, 1, 2);
    adapter.setWeights("projection", {1.0f, 1.0f}, {1.0f, 1.0f});

    ASSERT_EQ(adapter.reallocateRanks(1).total_active_rank, 1u);
    EXPECT_FLOAT_EQ(adapter.forward("projection", {1.0f}, 1).at(0),
                    4.0f / (2.0f + 1.0e-5f));
    adapter.updateImportanceFromGradients(
        "projection", {0.0f, 10.0f}, {0.0f, 0.0f}, {0.0f, 0.0f});
    ASSERT_EQ(adapter.reallocateRanks(1).total_active_rank, 1u);
    const auto scores = adapter.getTripletScores("projection");
    EXPECT_GT(scores[1], scores[0]);
    EXPECT_FLOAT_EQ(adapter.forward("projection", {1.0f}, 1).at(0),
                    4.0f / (2.0f + 1.0e-5f));

    const auto ranks = adapter.finalize();
    ASSERT_EQ(ranks.size(), 1u);
    EXPECT_EQ(ranks.front(), (std::pair<std::string, size_t>{"projection", 1}));
    EXPECT_EQ(adapter.getMaxRank("projection"), 1u);
    EXPECT_THROW(adapter.reallocateRanks(1), std::logic_error);
}

TEST(TrainingAdaLoRAEdgeRegressions, ExportFoldsMaskedLambdaIntoPlainLoRA) {
    AdaLoRAAdapter adapter(2, 4.0f, 2);
    adapter.addLayer("projection", 2, 2, 2);
    adapter.setWeights("projection", {1.0f, 0.5f, -0.25f, 2.0f},
                       {0.75f, -1.0f, 1.5f, 0.25f});
    (void)adapter.trainBatch("projection", {1.0f, -0.5f}, {0.2f, 0.7f}, 1, 0.01f);
    ASSERT_EQ(adapter.reallocateRanks(1).total_active_rank, 1u);

    const std::vector<float> input = {0.25f, -1.0f};
    const auto expected = adapter.forward("projection", input, 1);
    const auto exported = adapter.exportToLoRA(3.0f);
    ASSERT_EQ(exported.size(), 1u);
    ASSERT_EQ(exported.front().rank, 1u);
    EXPECT_FLOAT_EQ(exported.front().alpha, 3.0f);
    std::vector<float> actual(2, 0.0f);
    const auto& layer = exported.front();
    for (size_t output = 0; output < layer.out_dim; ++output) {
        for (size_t component = 0; component < layer.rank; ++component) {
            double hidden = 0.0;
            for (size_t feature = 0; feature < layer.in_dim; ++feature)
                hidden += input[feature] *
                    layer.lora_a[component * layer.in_dim + feature];
            actual[output] += static_cast<float>(hidden *
                layer.lora_b[output * layer.rank + component] *
                layer.alpha / layer.rank);
        }
    }
    EXPECT_NEAR(actual[0], expected[0], 1e-5f);
    EXPECT_NEAR(actual[1], expected[1], 1e-5f);
}

TEST(TrainingAdaLoRAEdgeRegressions, V3CheckpointRoundTripAndLoadAreAtomic) {
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_adalora_v3_" + std::to_string(nonce) + ".bin");
    const auto cleanup = [&] {
        std::error_code error;
        std::filesystem::remove(path, error);
    };

    AdaLoRAAdapter source(2, 4.0f, 2);
    source.addLayer("projection", 2, 1, 2, 3.0f);
    source.setWeights("projection", {0.5f, 1.5f, -1.0f, 2.0f}, {0.25f, -0.75f});
    source.setSensitivityBetas(0.6f, 0.7f);
    source.setOrthogonalityRegWeight(0.125f);
    source.setBudgetSchedule(2, 1, 1, 1, 10, 2);
    (void)source.trainBatch("projection", {1.0f, -0.5f}, {0.4f}, 1, 0.01f);
    source.saveToFile(path.string(), "model-fingerprint");

    AdaLoRAAdapter restored;
    EXPECT_EQ(restored.loadFromFile(path.string()), "model-fingerprint");
    EXPECT_EQ(restored.getWeights("projection"), source.getWeights("projection"));
    EXPECT_EQ(restored.getTripletScores("projection"),
              source.getTripletScores("projection"));
    EXPECT_EQ(restored.getActiveRank("projection"), source.getActiveRank("projection"));
    EXPECT_EQ(restored.stepCount(), source.stepCount());
    EXPECT_EQ(restored.sensitivityBetas(), source.sensitivityBetas());
    EXPECT_FLOAT_EQ(restored.orthogonalityRegWeight(),
                    source.orthogonalityRegWeight());
    EXPECT_EQ(restored.budgetAt(5, 10), source.budgetAt(5, 10));

    std::ifstream input(path, std::ios::binary);
    std::vector<char> corrupt(std::istreambuf_iterator<char>(input), {});
    ASSERT_GT(corrupt.size(), 16u);
    corrupt[corrupt.size() - 9] ^= 0x1;
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(corrupt.data(), static_cast<std::streamsize>(corrupt.size()));
    }
    AdaLoRAAdapter target;
    target.addLayer("keep", 1, 1, 1);
    const auto before = target.getWeights("keep");
    EXPECT_THROW(target.loadFromFile(path.string()), std::runtime_error);
    EXPECT_EQ(target.layerNames(), (std::vector<std::string>{"keep"}));
    EXPECT_EQ(target.getWeights("keep"), before);

    cleanup();
}
