// SPDX-License-Identifier: Apache-2.0

#include <benchmark/benchmark.h>

#include "onnx_clip/onnx_clip_plugin.h"

#include <cstdint>
#include <string>
#include <vector>

namespace {

using themis::plugins::image::BackendType;
using themis::plugins::image::ONNXClipPlugin;
using themis::plugins::image::PluginConfig;

std::vector<uint8_t> makeImage() {
    std::vector<uint8_t> image(224U * 224U * 3U);
    for (std::size_t i = 0; i < image.size(); ++i) {
        image[i] = static_cast<uint8_t>(i % 251U);
    }
    return image;
}

class OnnxClipPluginFixture : public benchmark::Fixture {
public:
    void SetUp(benchmark::State& state) override {
        if (!plugin_.initialize(PluginConfig{}, BackendType::CPU)) {
            state.SkipWithError("ONNX CLIP reference plugin initialization failed");
        }
        plugin_.warmup();
        state.counters["degraded"] = 1;
    }

protected:
    ONNXClipPlugin plugin_;
    std::vector<uint8_t> image_ = makeImage();
};

BENCHMARK_F(OnnxClipPluginFixture, ReferenceSingleImage)(benchmark::State& state) {
    for (auto _ : state) {
        auto result = plugin_.generateEmbedding(image_);
        benchmark::DoNotOptimize(result);
        if (!result.success || !result.degraded) {
            state.SkipWithError("expected a successful degraded reference result");
            break;
        }
    }
}

BENCHMARK_DEFINE_F(OnnxClipPluginFixture, ReferenceBatch)(benchmark::State& state) {
    std::vector<std::vector<uint8_t>> images(
        static_cast<std::size_t>(state.range(0)), image_);
    for (auto _ : state) {
        auto results = plugin_.generateEmbeddingBatch(images);
        benchmark::DoNotOptimize(results);
        if (results.size() != images.size()) {
            state.SkipWithError("batch result count changed");
            break;
        }
    }
    state.SetItemsProcessed(
        state.iterations() * static_cast<int64_t>(state.range(0)));
}
BENCHMARK_REGISTER_F(OnnxClipPluginFixture, ReferenceBatch)
    ->Arg(1)
    ->Arg(8)
    ->Arg(16);

BENCHMARK_F(OnnxClipPluginFixture, ReferenceText)(benchmark::State& state) {
    const std::string text = "a reproducible reference prompt";
    for (auto _ : state) {
        auto result = plugin_.generateTextEmbedding(text);
        benchmark::DoNotOptimize(result);
        if (!result.success || !result.degraded) {
            state.SkipWithError("expected a successful degraded reference result");
            break;
        }
    }
}

static void ReferenceInitialization(benchmark::State& state) {
    for (auto _ : state) {
        ONNXClipPlugin plugin;
        bool initialized = plugin.initialize(PluginConfig{}, BackendType::CPU);
        benchmark::DoNotOptimize(initialized);
        if (!initialized) {
            state.SkipWithError("ONNX CLIP reference plugin initialization failed");
            break;
        }
    }
}
BENCHMARK(ReferenceInitialization);

} // namespace
