// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "storage/tensor_network_storage_engine.h"
#include "training/adalora_tt_bridge.h"

#include <memory>
#include <stdexcept>
#include <vector>

namespace {

themis::training::AdaLoRAAdapter makeAdapter(bool orthogonal = true) {
    themis::training::AdaLoRAAdapter adapter(2, 4.0f);
    adapter.addLayer("projection", 3, 3, 2, 6.0f);
    const std::vector<float> b = orthogonal
        ? std::vector<float>{1, 0, 0, 1, 0, 0}
        : std::vector<float>{1, 0, 1, 1, 0, 0};
    const std::vector<float> a{1, 0, 0, 0, 1, 0};
    adapter.setWeights("projection", b, a);
    return adapter;
}

std::shared_ptr<themis::storage::TensorNetworkStorageEngine> makeEngine() {
    return std::make_shared<themis::storage::TensorNetworkStorageEngine>(
        std::make_shared<themis::storage::InMemoryTensorBackend>());
}

}  // namespace

TEST(AdaLoraTTBridgeHardening, ExportPreservesEffectiveScalingAndUpdate) {
    auto adapter = makeAdapter();
    themis::training::AdaLoraTTBridge bridge(nullptr);

    const auto exported = bridge.exportToTT(adapter, "test-adapter");
    ASSERT_EQ(exported.layers.size(), 1u);
    EXPECT_FLOAT_EQ(exported.layers.front().scaling, 0.5f);
    EXPECT_TRUE(exported.layers.front().orthogonal_validated);

    const auto imported = bridge.importFromTT(exported);
    const auto original_output = adapter.forward("projection", {2.0f, 3.0f, 7.0f}, 1);
    const auto imported_output = imported.forward("projection", {2.0f, 3.0f, 7.0f}, 1);
    ASSERT_EQ(imported_output.size(), original_output.size());
    for (std::size_t i = 0; i < original_output.size(); ++i) {
        EXPECT_NEAR(imported_output[i], original_output[i], 1e-5f);
    }
}

TEST(AdaLoraTTBridgeHardening, ExportRoundTripPreservesLearnedLambdaAndNonPrefixMask) {
    themis::training::AdaLoRAAdapter adapter(2, 4.0f, 2);
    adapter.addLayer("projection", 2, 2, 2, 4.0f);
    adapter.setWeights("projection", {1.0f, 0.5f, 0.25f, 1.5f},
                       {0.5f, 0.25f, 1.0f, 0.75f});
    (void)adapter.trainBatch("projection", {1.0f, 2.0f}, {0.0f, 0.0f}, 1, 0.05f);

    const auto [b, a] = adapter.getWeights("projection");
    themis::training::AdaLoRAAdapter without_lambda(2, 4.0f, 2);
    without_lambda.addLayer("projection", 2, 2, 2, 4.0f);
    without_lambda.setWeights("projection", b, a);
    const auto trained_output = adapter.forward("projection", {1.0f, 2.0f}, 1);
    const auto unit_lambda_output =
        without_lambda.forward("projection", {1.0f, 2.0f}, 1);
    ASSERT_EQ(trained_output.size(), unit_lambda_output.size());
    EXPECT_NE(trained_output, unit_lambda_output);

    adapter.setSensitivityBetas(0.5f, 0.0f);
    adapter.updateImportanceFromGradients(
        "projection", std::vector<float>(4, 0.0f), {0.0f, 1000.0f},
        std::vector<float>(4, 0.0f));
    const auto scores = adapter.getTripletScores("projection");
    ASSERT_EQ(scores.size(), 2u);
    ASSERT_GT(scores[1], scores[0]);
    const auto allocation = adapter.reallocateRanks(1);
    ASSERT_TRUE(allocation.success);
    ASSERT_EQ(adapter.getActiveRank("projection"), 1u);

    themis::training::AdaLoraTTBridge bridge(nullptr);
    const auto exported = bridge.exportToTT(adapter, "masked-adapter");
    ASSERT_EQ(exported.layers.size(), 1u);
    EXPECT_EQ(exported.layers.front().active_rank, 1u);

    const auto imported = bridge.importFromTT(exported);
    const auto expected = adapter.forward("projection", {1.0f, 2.0f}, 1);
    const auto actual = imported.forward("projection", {1.0f, 2.0f}, 1);
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_NEAR(actual[i], expected[i], 1e-5f);
    }
}

TEST(AdaLoraTTBridgeHardening, NonOrthogonalExportIsNotMarkedValidated) {
    auto adapter = makeAdapter(false);
    themis::training::AdaLoraTTBridge bridge(nullptr);

    const auto exported = bridge.exportToTT(adapter, "non-orthogonal");

    ASSERT_EQ(exported.layers.size(), 1u);
    EXPECT_FALSE(exported.layers.front().orthogonal_validated);
    EXPECT_EQ(bridge.stats().orth_violations, 1u);
}

TEST(AdaLoraTTBridgeHardening, FalseOrthogonalityClaimIsRejected) {
    auto adapter = makeAdapter(false);
    themis::training::AdaLoraTTBridge bridge(makeEngine());
    auto exported = bridge.exportToTT(adapter, "unvalidated");
    exported.layers.front().orthogonal_validated = true;

    EXPECT_THROW(bridge.importFromTT(exported), std::invalid_argument);
    EXPECT_FALSE(bridge.store(exported));
}

TEST(AdaLoraTTBridgeHardening, StoreRequiresEngineAndReloadsFromStorage) {
    auto adapter = makeAdapter();
    themis::training::AdaLoraTTBridge no_storage(nullptr);
    const auto exported = no_storage.exportToTT(adapter, "stored-adapter", "tenant");
    EXPECT_FALSE(no_storage.store(exported));

    auto engine = makeEngine();
    themis::training::AdaLoraTTBridge writer(engine);
    ASSERT_TRUE(writer.store(exported));

    themis::training::AdaLoraTTBridge reader(engine);
    const auto loaded = reader.loadAdapter("tenant", "stored-adapter");
    ASSERT_TRUE(loaded.has_value());
    const auto original_output = adapter.forward("projection", {2.0f, 3.0f, 7.0f}, 1);
    const auto loaded_output = loaded->forward("projection", {2.0f, 3.0f, 7.0f}, 1);
    ASSERT_EQ(loaded_output.size(), original_output.size());
    for (std::size_t i = 0; i < original_output.size(); ++i) {
        EXPECT_NEAR(loaded_output[i], original_output[i], 1e-5f);
    }
}
