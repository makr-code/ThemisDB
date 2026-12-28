// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#ifndef THEMIS_TEST_BUILD
#define THEMIS_TEST_BUILD 1
#endif

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "llm/applications/themis_help_lora.h"
#include "exporters/jsonl_llm_exporter.h"
#include "llm/llama_wrapper.h"
#include "llm/training_data_iterator.h"
#include "query/query_engine.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "training/ada_lora_adapter.h"
#include "training/adalora_training_pipeline.h"
#include "training/training_sample_provider.h"
#include "utils/rocksdb_open_compat.h"

#include <gguf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <rocksdb/db.h>
#include <rocksdb/options.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <utility>
#include <vector>

namespace {

class TemporaryTrainingDirectory {
public:
    TemporaryTrainingDirectory() {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("themis_adalora_pipeline_" + std::to_string(nonce));
        std::filesystem::create_directories(path_);
    }

    ~TemporaryTrainingDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

class SingleSampleProvider final : public themis::training::ITrainingSampleProvider {
public:
    SingleSampleProvider() : sample_(makeDefaultSample()) {}

    explicit SingleSampleProvider(themis::training::TrainingSampleRecord sample)
        : sample_(std::move(sample)) {}

    void initialize(size_t, size_t) override { consumed_ = false; }

    [[nodiscard]] bool hasNext() const noexcept override {
        return !consumed_;
    }

    [[nodiscard]] std::vector<themis::training::TrainingSampleRecord> nextBatch() override {
        consumed_ = true;
        return {sample_};
    }

    [[nodiscard]] std::string_view sourceName() const noexcept override {
        return "identity-test";
    }

private:
    static themis::training::TrainingSampleRecord makeDefaultSample() {
        themis::training::TrainingSampleRecord sample;
        sample.sample_id = "identity-check";
        sample.instruction = "Describe the database.";
        sample.output = "The database stores documents.";
        return sample;
    }

    themis::training::TrainingSampleRecord sample_;
    bool consumed_ = false;
};

class MultiSampleProvider final : public themis::training::ITrainingSampleProvider {
public:
    explicit MultiSampleProvider(std::vector<themis::training::TrainingSampleRecord> samples)
        : samples_(std::move(samples)) {}

    void initialize(size_t max_samples, size_t batch_size) override {
        cursor_ = 0;
        end_ = std::min(samples_.size(), max_samples);
        batch_size_ = batch_size;
    }

    [[nodiscard]] bool hasNext() const noexcept override {
        return cursor_ < end_;
    }

    [[nodiscard]] std::vector<themis::training::TrainingSampleRecord> nextBatch() override {
        const size_t count = std::min(batch_size_, end_ - cursor_);
        const auto first = samples_.begin() + static_cast<std::ptrdiff_t>(cursor_);
        const auto last = first + static_cast<std::ptrdiff_t>(count);
        cursor_ += count;
        return std::vector<themis::training::TrainingSampleRecord>(first, last);
    }

    [[nodiscard]] std::string_view sourceName() const noexcept override {
        return "multi-sample-weight-test";
    }

private:
    std::vector<themis::training::TrainingSampleRecord> samples_;
    size_t cursor_ = 0;
    size_t end_ = 0;
    size_t batch_size_ = 0;
};

class EmptyBatchWithMoreSamplesProvider final
    : public themis::training::ITrainingSampleProvider {
public:
    void initialize(size_t, size_t) override {}

    [[nodiscard]] bool hasNext() const noexcept override {
        return true;
    }

    [[nodiscard]] std::vector<themis::training::TrainingSampleRecord> nextBatch() override {
        ++batch_requests_;
        return {};
    }

    [[nodiscard]] std::string_view sourceName() const noexcept override {
        return "empty-batch-contract-test";
    }

    [[nodiscard]] size_t batchRequests() const noexcept {
        return batch_requests_;
    }

private:
    size_t batch_requests_ = 0;
};

std::string readGgufStringMetadata(const std::filesystem::path& path, const char* key) {
    gguf_init_params params{};
    params.no_alloc = true;
    auto context = std::unique_ptr<gguf_context, decltype(&gguf_free)>(
        gguf_init_from_file(path.string().c_str(), params), &gguf_free);
    if (!context) {
        return {};
    }
    const auto key_id = gguf_find_key(context.get(), key);
    if (key_id < 0) {
        return {};
    }
    const auto* value = gguf_get_val_str(context.get(), key_id);
    return value ? value : "";
}

float readGgufFloatMetadata(const std::filesystem::path& path, const char* key) {
    gguf_init_params params{};
    params.no_alloc = true;
    auto context = std::unique_ptr<gguf_context, decltype(&gguf_free)>(
        gguf_init_from_file(path.string().c_str(), params), &gguf_free);
    if (!context) {
        throw std::runtime_error("Failed to read GGUF metadata from " + path.string());
    }
    const auto key_id = gguf_find_key(context.get(), key);
    if (key_id < 0 || gguf_get_kv_type(context.get(), key_id) != GGUF_TYPE_FLOAT32) {
        throw std::runtime_error("Missing or invalid GGUF float metadata: " + std::string(key));
    }
    return gguf_get_val_f32(context.get(), key_id);
}

struct GgufF32Tensor {
    int64_t dimension_0 = 0;
    int64_t dimension_1 = 0;
    std::vector<float> values;
};

GgufF32Tensor readGgufF32Tensor(const std::filesystem::path& path, const char* name) {
    ggml_context* tensor_context_raw = nullptr;
    gguf_init_params params{};
    params.no_alloc = true;
    params.ctx = &tensor_context_raw;
    auto context = std::unique_ptr<gguf_context, decltype(&gguf_free)>(
        gguf_init_from_file(path.string().c_str(), params), &gguf_free);
    auto tensor_context = std::unique_ptr<ggml_context, decltype(&ggml_free)>(
        tensor_context_raw, &ggml_free);
    if (!context || !tensor_context) {
        throw std::runtime_error("Failed to read GGUF tensor metadata from " + path.string());
    }
    const auto tensor_id = gguf_find_tensor(context.get(), name);
    if (tensor_id < 0 || gguf_get_tensor_type(context.get(), tensor_id) != GGML_TYPE_F32) {
        throw std::runtime_error("Missing or invalid GGUF F32 tensor: " + std::string(name));
    }
    const auto* dimensions = gguf_get_tensor_ne(context.get(), tensor_id);
    if (!dimensions || dimensions[0] <= 0 || dimensions[1] <= 0) {
        throw std::runtime_error("Invalid GGUF tensor dimensions: " + std::string(name));
    }
    const size_t byte_count = gguf_get_tensor_size(context.get(), tensor_id);
    if (byte_count % sizeof(float) != 0 ||
        byte_count > static_cast<size_t>(std::numeric_limits<std::streamsize>::max()) ||
        gguf_get_tensor_offset(context.get(), tensor_id) >
            std::numeric_limits<size_t>::max() - gguf_get_data_offset(context.get())) {
        throw std::runtime_error("Invalid GGUF tensor byte range: " + std::string(name));
    }

    const size_t offset =
        gguf_get_data_offset(context.get()) + gguf_get_tensor_offset(context.get(), tensor_id);
    if (offset > static_cast<size_t>(std::numeric_limits<std::streamoff>::max())) {
        throw std::runtime_error("GGUF tensor offset is not representable: " + std::string(name));
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Failed to open GGUF tensor data: " + path.string());
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    GgufF32Tensor tensor;
    tensor.dimension_0 = dimensions[0];
    tensor.dimension_1 = dimensions[1];
    tensor.values.resize(byte_count / sizeof(float));
    input.read(reinterpret_cast<char*>(tensor.values.data()),
               static_cast<std::streamsize>(byte_count));
    if (!input || input.gcount() != static_cast<std::streamsize>(byte_count)) {
        throw std::runtime_error("Truncated GGUF tensor data: " + std::string(name));
    }
    return tensor;
}

void expectGgufMatchesAdaLoRAExport(
    const std::filesystem::path& adapter_path,
    const std::filesystem::path& checkpoint_path,
    const themis::training::AdaLoRATrainingConfig& config,
    const themis::training::AdaLoRATrainingResult& result) {
    themis::training::AdaLoRAAdapter adapter(
        config.initial_rank, config.alpha, config.rank_budget);
    ASSERT_EQ(adapter.loadFromFile(checkpoint_path.string()), result.model_fingerprint);
    const auto allocation = adapter.reallocateRanks(config.rank_budget);
    ASSERT_TRUE(allocation.success);
    ASSERT_EQ(allocation.total_active_rank, result.final_rank);
    (void)adapter.finalize();

    const double alpha_value =
        static_cast<double>(config.alpha) * static_cast<double>(result.final_rank) /
        (static_cast<double>(config.initial_rank) + 1.0e-5);
    ASSERT_TRUE(std::isfinite(alpha_value));
    ASSERT_GT(alpha_value, 0.0);
    ASSERT_LE(alpha_value, std::numeric_limits<float>::max());
    const float export_alpha = static_cast<float>(alpha_value);
    const auto exported_layers = adapter.exportToLoRA(export_alpha);
    ASSERT_FALSE(exported_layers.empty());

    size_t total_rank = 0;
    size_t total_vocabulary = 0;
    const size_t hidden_size = exported_layers.front().in_dim;
    for (const auto& layer : exported_layers) {
        ASSERT_EQ(layer.in_dim, hidden_size);
        ASSERT_EQ(layer.alpha, export_alpha);
        ASSERT_GT(layer.rank, 0u);
        ASSERT_LE(layer.rank, std::numeric_limits<size_t>::max() - total_rank);
        ASSERT_LE(layer.out_dim, std::numeric_limits<size_t>::max() - total_vocabulary);
        total_rank += layer.rank;
        total_vocabulary += layer.out_dim;
    }
    ASSERT_EQ(total_rank, result.final_rank);

    std::vector<float> expected_lora_a(total_rank * hidden_size, 0.0f);
    std::vector<float> expected_lora_b(total_vocabulary * total_rank, 0.0f);
    size_t rank_offset = 0;
    size_t vocabulary_offset = 0;
    for (const auto& layer : exported_layers) {
        const double rank_compensation =
            static_cast<double>(total_rank) / static_cast<double>(layer.rank);
        for (size_t component = 0; component < layer.rank; ++component) {
            std::copy_n(layer.lora_a.data() + component * hidden_size, hidden_size,
                        expected_lora_a.data() + (rank_offset + component) * hidden_size);
            for (size_t token = 0; token < layer.out_dim; ++token) {
                expected_lora_b[(vocabulary_offset + token) * total_rank +
                                rank_offset + component] = static_cast<float>(
                    static_cast<double>(layer.lora_b[token * layer.rank + component]) *
                    rank_compensation);
            }
        }
        rank_offset += layer.rank;
        vocabulary_offset += layer.out_dim;
    }

    EXPECT_FLOAT_EQ(readGgufFloatMetadata(adapter_path, "adapter.lora.alpha"), export_alpha);
    const auto actual_lora_a =
        readGgufF32Tensor(adapter_path, "output.weight.lora_a");
    const auto actual_lora_b =
        readGgufF32Tensor(adapter_path, "output.weight.lora_b");
    EXPECT_EQ(actual_lora_a.dimension_0, static_cast<int64_t>(hidden_size));
    EXPECT_EQ(actual_lora_a.dimension_1, static_cast<int64_t>(total_rank));
    EXPECT_EQ(actual_lora_b.dimension_0, static_cast<int64_t>(total_rank));
    EXPECT_EQ(actual_lora_b.dimension_1, static_cast<int64_t>(total_vocabulary));
    ASSERT_EQ(actual_lora_a.values.size(), expected_lora_a.size());
    ASSERT_EQ(actual_lora_b.values.size(), expected_lora_b.size());
    for (size_t i = 0; i < expected_lora_a.size(); ++i) {
        EXPECT_FLOAT_EQ(actual_lora_a.values[i], expected_lora_a[i]);
    }
    for (size_t i = 0; i < expected_lora_b.size(); ++i) {
        EXPECT_FLOAT_EQ(actual_lora_b.values[i], expected_lora_b[i]);
    }
}

TEST(AdaLoRATrainingPipelineTest, RejectsEmptyBatchWhileProviderReportsMoreSamples) {
    TemporaryTrainingDirectory temporary_directory;
    themis::llm::LlamaWrapper::Config model_config;
    themis::llm::LlamaWrapper model(model_config);
    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "empty_batch_contract";
    config.base_model_path = (temporary_directory.path() / "unused.gguf").string();
    config.adapter_output_path = (temporary_directory.path() / "adapter.gguf").string();
    config.checkpoint_path = (temporary_directory.path() / "checkpoint.adalora").string();
    EmptyBatchWithMoreSamplesProvider provider;

    const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        provider, model, config);

    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find(
                  "returned an empty batch while reporting more samples"),
              std::string::npos);
    EXPECT_EQ(provider.batchRequests(), 1u);
    EXPECT_FALSE(std::filesystem::exists(config.adapter_output_path));
}

TEST(AdaLoRATrainingPipelineTest, RejectsInvalidProviderRecordsWithoutPartialTraining) {
    TemporaryTrainingDirectory temporary_directory;
    themis::llm::LlamaWrapper::Config model_config;
    themis::llm::LlamaWrapper model(model_config);
    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "invalid_provider_record";
    config.base_model_path = (temporary_directory.path() / "unused.gguf").string();
    config.adapter_output_path = (temporary_directory.path() / "adapter.gguf").string();
    config.checkpoint_path = (temporary_directory.path() / "checkpoint.adalora").string();

    for (const auto invalid_record : {0, 1, 2, 3, 4}) {
        themis::training::TrainingSampleRecord sample;
        sample.sample_id = "invalid-record";
        sample.instruction = "Describe the database.";
        sample.output = "The database stores documents.";
        if (invalid_record == 0) {
            sample.output.clear();
        } else if (invalid_record == 1) {
            sample.weight = 0.0;
        } else if (invalid_record == 2) {
            sample.weight = std::numeric_limits<double>::denorm_min();
        } else if (invalid_record == 3) {
            sample.weight = std::numeric_limits<double>::max();
        } else {
            sample.instruction.clear();
        }
        SingleSampleProvider provider(std::move(sample));

        const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
            provider, model, config);

        EXPECT_FALSE(result.success);
        EXPECT_EQ(result.samples_read, 0u);
        EXPECT_FALSE(std::filesystem::exists(config.adapter_output_path));
        if (invalid_record == 0) {
            EXPECT_NE(result.error_message.find("empty target"), std::string::npos);
        } else if (invalid_record <= 3) {
            EXPECT_NE(result.error_message.find("invalid sample weight"), std::string::npos);
        } else {
            EXPECT_NE(result.error_message.find("without instruction or input"),
                      std::string::npos);
        }
    }
}

TEST(AdaLoRATrainingPipelineTest, RelativeSampleWeightsChangeNativeAdapterUpdates) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path || !std::filesystem::is_regular_file(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    const auto root = temporary_directory.path();
    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_ctx = 64;
    model_config.n_batch = 64;
    model_config.n_gpu_layers = 0;
    model_config.n_threads = 4;
    model_config.multi_lora_config.lora_base_dir = root.string();
    themis::llm::LlamaWrapper model(model_config);

    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "weighted_samples";
    config.base_model_path = model_path;
    config.adapter_output_path = (root / "weighted.gguf").string();
    config.checkpoint_path = (root / "weighted.adalora").string();
    config.max_samples = 2;
    config.provider_batch_size = 2;
    config.max_sequence_length = 32;
    config.output_shard_count = 4;
    config.initial_rank = 2;
    config.rank_budget = 4;
    config.reallocate_every_steps = 8;
    config.epochs = 1;
    config.alpha = 4.0f;
    config.learning_rate = 0.01f;

    ASSERT_TRUE(model.loadModel(config.base_model_path));
    std::vector<themis::training::TrainingSampleRecord> equal_weight_samples(2);
    equal_weight_samples[0].sample_id = "sample-1";
    equal_weight_samples[0].source_uri = "test:sample-1";
    equal_weight_samples[0].instruction = "Answer the question.";
    equal_weight_samples[0].input = "Question: What stores ThemisDB documents?";
    equal_weight_samples[0].output = "RocksDB stores the documents.";
    equal_weight_samples[1].sample_id = "sample-2";
    equal_weight_samples[1].source_uri = "test:sample-2";
    equal_weight_samples[1].instruction = "Answer the question.";
    equal_weight_samples[1].input = "Question: Which format does the adapter use?";
    equal_weight_samples[1].output = "The adapter uses the GGUF format.";

    MultiSampleProvider equal_weight_provider(equal_weight_samples);
    const auto equal_weight_result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        equal_weight_provider, model, config);
    ASSERT_TRUE(equal_weight_result.success) << equal_weight_result.error_message;

    auto weighted_samples = std::move(equal_weight_samples);
    weighted_samples[1].weight = 4.0;
    config.adapter_id = "relative_weighted_samples";
    config.adapter_output_path = (root / "relative_weighted.gguf").string();
    config.checkpoint_path = (root / "relative_weighted.adalora").string();
    MultiSampleProvider weighted_provider(std::move(weighted_samples));
    const auto weighted_result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        weighted_provider, model, config);
    ASSERT_TRUE(weighted_result.success) << weighted_result.error_message;

    const auto equal_weights_a = readGgufF32Tensor(
        equal_weight_result.adapter_path, "output.weight.lora_a");
    const auto weighted_a = readGgufF32Tensor(
        weighted_result.adapter_path, "output.weight.lora_a");
    const auto equal_weights_b = readGgufF32Tensor(
        equal_weight_result.adapter_path, "output.weight.lora_b");
    const auto weighted_b = readGgufF32Tensor(
        weighted_result.adapter_path, "output.weight.lora_b");
    ASSERT_EQ(equal_weights_a.values.size(), weighted_a.values.size());
    ASSERT_EQ(equal_weights_b.values.size(), weighted_b.values.size());
    EXPECT_TRUE(equal_weights_a.values != weighted_a.values ||
                equal_weights_b.values != weighted_b.values);
}

TEST(AdaLoRATrainingPipelineTest, ValidatesCheckpointShardLayoutBeforeWarmStart) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path || !std::filesystem::is_regular_file(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_ctx = 64;
    model_config.n_batch = 64;
    model_config.n_gpu_layers = 0;
    model_config.n_threads = 2;
    themis::llm::LlamaWrapper model(model_config);
    ASSERT_TRUE(model.loadModel(model_path));
    const auto fingerprint = model.getLoadedModelFingerprint();
    ASSERT_FALSE(fingerprint.empty());
    const auto probe_tokens = model.tokenizeForBridge("Layout probe", true);
    ASSERT_FALSE(probe_tokens.empty());
    const auto probe = model.forwardCausalBatchForTraining(probe_tokens);
    ASSERT_GT(probe.hidden_size, 0u);
    ASSERT_GT(probe.vocabulary_size, 3u);

    // Choose an uneven partition so swapping shard dimensions preserves the
    // vocabulary sum but changes which token range each shard represents.
    size_t shard_count = 2;
    while (shard_count < probe.vocabulary_size && shard_count < 64 &&
           probe.vocabulary_size % shard_count == 0) {
        ++shard_count;
    }
    ASSERT_LT(shard_count, probe.vocabulary_size);
    ASSERT_NE(probe.vocabulary_size % shard_count, 0u);

    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "layout_check";
    config.base_model_path = model_path;
    config.adapter_output_path = (temporary_directory.path() / "adapter.gguf").string();
    config.checkpoint_path = (temporary_directory.path() / "checkpoint.adalora").string();
    config.output_shard_count = shard_count;
    config.initial_rank = 1;
    config.rank_budget = shard_count;
    config.alpha = 2.0f;
    config.epochs = 1;
    config.max_sequence_length = 32;
    config.reallocate_every_steps = 1;

    enum class Layout { Correct, SwappedSizes, SwappedNames, WrongInput, WrongRank, WrongAlpha };
    const auto write_checkpoint = [&](Layout variant) {
        themis::training::AdaLoRAAdapter adapter(1, config.alpha, shard_count);
        for (size_t i = 0; i < shard_count; ++i) {
            size_t size_index = i;
            size_t name_index = i;
            if (variant == Layout::SwappedSizes) {
                if (i == 0) size_index = shard_count - 1;
                else if (i == shard_count - 1) size_index = 0;
            }
            if (variant == Layout::SwappedNames) {
                if (i == 0) name_index = shard_count - 1;
                else if (i == shard_count - 1) name_index = 0;
            }
            const size_t output_dim = probe.vocabulary_size / shard_count +
                (size_index < probe.vocabulary_size % shard_count ? 1 : 0);
            adapter.addLayer("output_shard_" + std::to_string(name_index),
                probe.hidden_size + (variant == Layout::WrongInput && i == 0 ? 1 : 0),
                output_dim,
                variant == Layout::WrongRank && i == 0 ? 2 : 1,
                variant == Layout::WrongAlpha && i == 0 ? 3.0f : config.alpha);
        }
        adapter.saveToFile(config.checkpoint_path, fingerprint);
    };
    const auto checkpoint_bytes = [&]() {
        std::ifstream in(config.checkpoint_path, std::ios::binary);
        return std::vector<char>(std::istreambuf_iterator<char>(in), {});
    };

    for (const auto variant : {Layout::SwappedSizes, Layout::SwappedNames,
                               Layout::WrongInput, Layout::WrongRank, Layout::WrongAlpha}) {
        SCOPED_TRACE(static_cast<int>(variant));
        write_checkpoint(variant);
        const auto before = checkpoint_bytes();
        ASSERT_FALSE(before.empty());
        SingleSampleProvider provider;
        const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
            provider, model, config);
        EXPECT_FALSE(result.success);
        EXPECT_NE(result.error_message.find("checkpoint metadata does not match"), std::string::npos);
        EXPECT_EQ(result.optimizer_steps, 0u);
        EXPECT_EQ(checkpoint_bytes(), before);
        EXPECT_FALSE(std::filesystem::exists(config.adapter_output_path));
    }

    write_checkpoint(Layout::Correct);
    SingleSampleProvider provider;
    const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        provider, model, config);
    ASSERT_TRUE(result.success) << result.error_message;
    EXPECT_GT(result.optimizer_steps, 0u);
    EXPECT_TRUE(std::filesystem::is_regular_file(config.adapter_output_path));
}

TEST(AdaLoRATrainingPipelineTest, TrainsFromAqlAndServesTwoAdaptersWithoutImplicitActivation) {
    const char* model_path_env = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path_env || !std::filesystem::is_regular_file(model_path_env)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    const auto root = temporary_directory.path();
    const auto db_path = root / "docs.db";
    const auto adapter_path = root / "tinyllama_docs.gguf";
    const auto checkpoint_path = root / "tinyllama_docs.adalora";

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = db_path.string();
    db_config.create_if_missing = true;
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());
    auto indexes = std::make_unique<themis::SecondaryIndexManager>(*db);
    auto query_engine = std::make_unique<themis::query::QueryEngine>(*db, *indexes);

    themis::BaseEntity sample("sample_001");
    sample.setField("instruction", std::string("Answer using ThemisDB documentation."));
    sample.setField("context", std::string("Question: What storage engine stores documents?"));
    sample.setField("output", std::string("ThemisDB stores documents in RocksDB."));
    sample.setField("weight", 1.0);
    sample.setField("kind", std::string("training"));
    ASSERT_TRUE(indexes->put("training_samples", sample).ok);

    themis::exporters::JSONLLLMConfig exporter_config;
    exporter_config.style = themis::exporters::JSONLFormat::Style::INSTRUCTION_TUNING;
    exporter_config.field_mapping.instruction_field = "instruction";
    exporter_config.field_mapping.input_field = "context";
    exporter_config.field_mapping.output_field = "output";
    exporter_config.weighting.enable_weights = true;
    exporter_config.weighting.weight_field = "weight";
    exporter_config.quality.min_text_length = 1;
    exporter_config.quality.max_text_length = 512;
    auto exporter = std::make_shared<themis::exporters::JSONLLLMExporter>(exporter_config);

    themis::llm::TrainingDataIterator::Config iterator_config;
    iterator_config.batch_size = 1;
    iterator_config.max_samples = 1;
    iterator_config.shuffle_data = false;
    themis::llm::TrainingDataIterator iterator(
        db, exporter, iterator_config, query_engine.get());

    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_ctx = 64;
    model_config.n_batch = 64;
    model_config.n_gpu_layers = 0;
    model_config.n_threads = 4;
    model_config.multi_lora_config.lora_base_dir = root.string();
    themis::llm::LlamaWrapper model(model_config);

    themis::training::AdaLoRATrainingConfig training_config;
    training_config.adapter_id = "tinyllama_docs_e2e";
    training_config.base_model_path = model_path_env;
    training_config.aql_query = "FOR sample IN training_samples RETURN sample";
    training_config.adapter_output_path = adapter_path.string();
    training_config.checkpoint_path = checkpoint_path.string();
    training_config.max_samples = 1;
    training_config.max_sequence_length = 32;
    training_config.output_shard_count = 32;
    training_config.initial_rank = 1;
    training_config.rank_budget = 32;
    training_config.reallocate_every_steps = 1;
    training_config.epochs = 1;
    training_config.alpha = 2.0f;
    training_config.learning_rate = 0.01f;
    training_config.max_gradient_norm = 1.0f;

    ASSERT_TRUE(model.loadModel(training_config.base_model_path));
    const auto result = themis::training::AdaLoRATrainingPipeline::train(
        iterator, model, training_config);
    ASSERT_TRUE(result.success) << result.error_message;
    EXPECT_EQ(result.model_fingerprint, model.getLoadedModelFingerprint());
    EXPECT_EQ(result.base_model_sha256, model.getLoadedModelFingerprint());
    EXPECT_EQ(result.base_model_id,
              std::filesystem::path(training_config.base_model_path).stem().string());
    EXPECT_EQ(result.adapter_id, training_config.adapter_id);
    EXPECT_EQ(result.artifact_sha256,
              themis::llm::LlamaWrapper::calculateModelChecksum(adapter_path.string()));
    EXPECT_EQ(result.artifact_bytes, std::filesystem::file_size(adapter_path));
    EXPECT_EQ(result.signature_state,
              themis::training::AdaLoRATrainingResult::SignatureState::UNSIGNED);
    EXPECT_EQ(result.admission_state,
              themis::training::AdaLoRATrainingResult::AdmissionState::NOT_REQUESTED);
    EXPECT_TRUE(themis::training::AdaLoRAAdapter::isCacheValid(
        checkpoint_path.string(), result.model_fingerprint));
    EXPECT_EQ(readGgufStringMetadata(adapter_path, "themis.base_model.sha256"),
              model.getLoadedModelFingerprint());
    EXPECT_EQ(result.samples_read, 1u);
    EXPECT_EQ(result.samples_trained, 1u);
    EXPECT_GT(result.target_tokens_trained, 0u);
    EXPECT_EQ(result.final_rank, training_config.rank_budget);
    EXPECT_TRUE(std::isfinite(result.mean_loss));
    EXPECT_TRUE(std::filesystem::is_regular_file(checkpoint_path));
    ASSERT_TRUE(std::filesystem::is_regular_file(adapter_path));
    EXPECT_GT(std::filesystem::file_size(adapter_path), 1024u);
    expectGgufMatchesAdaLoRAExport(adapter_path, checkpoint_path, training_config, result);
    EXPECT_TRUE(model.listLoRAs().empty())
        << "training must not bypass artifact admission by loading directly into serving";

    auto second_training_config = training_config;
    second_training_config.adapter_id = "tinyllama_docs_e2e_second";
    second_training_config.adapter_output_path = (root / "tinyllama_docs_second.gguf").string();
    second_training_config.checkpoint_path = (root / "tinyllama_docs_second.adalora").string();
    SingleSampleProvider second_provider;
    const auto second_result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        second_provider, model, second_training_config);
    ASSERT_TRUE(second_result.success) << second_result.error_message;
    EXPECT_EQ(second_result.model_fingerprint, result.model_fingerprint);
    EXPECT_TRUE(std::filesystem::is_regular_file(second_training_config.adapter_output_path));
    EXPECT_TRUE(std::filesystem::is_regular_file(second_training_config.checkpoint_path));

    // Explicit loading here validates GGUF interoperability; training itself remains artifact-only.
    ASSERT_TRUE(model.loadLoRA(training_config.adapter_id, adapter_path.string()));
    ASSERT_TRUE(model.loadLoRA(second_training_config.adapter_id,
                               second_training_config.adapter_output_path));
    ASSERT_EQ(model.listLoRAs().size(), 2u);

    themis::llm::InferenceRequest inference_request;
    inference_request.prompt = "What stores ThemisDB documents?";
    inference_request.max_tokens = 1;
    inference_request.lora_adapter_id = training_config.adapter_id;
    const auto first_inference_response = model.generate(inference_request);
    ASSERT_TRUE(first_inference_response.success) << first_inference_response.error_message;
    ASSERT_TRUE(first_inference_response.lora_used.has_value());
    EXPECT_EQ(*first_inference_response.lora_used, training_config.adapter_id);

    inference_request.lora_adapter_id = second_training_config.adapter_id;
    const auto second_inference_response = model.generate(inference_request);
    ASSERT_TRUE(second_inference_response.success) << second_inference_response.error_message;
    ASSERT_TRUE(second_inference_response.lora_used.has_value());
    EXPECT_EQ(*second_inference_response.lora_used, second_training_config.adapter_id);

    auto first_request = inference_request;
    first_request.lora_adapter_id = training_config.adapter_id;
    auto second_request = inference_request;
    std::promise<void> start_promise;
    const auto start = start_promise.get_future().share();
    auto first_future = std::async(std::launch::async, [&start, &model, &first_request] {
        start.get();
        return model.generate(first_request);
    });
    decltype(first_future) second_future;
    try {
        second_future = std::async(std::launch::async, [&start, &model, &second_request] {
            start.get();
            return model.generate(second_request);
        });
    } catch (...) {
        // Wake the first task without running inference, then preserve the launch error.
        start_promise.set_exception(std::current_exception());
        first_future.wait();
        throw;
    }
    start_promise.set_value();
    const auto first_concurrent = first_future.get();
    const auto second_concurrent = second_future.get();
    ASSERT_TRUE(first_concurrent.success) << first_concurrent.error_message;
    ASSERT_TRUE(second_concurrent.success) << second_concurrent.error_message;
    ASSERT_TRUE(first_concurrent.lora_used.has_value());
    ASSERT_TRUE(second_concurrent.lora_used.has_value());
    EXPECT_EQ(*first_concurrent.lora_used, training_config.adapter_id);
    EXPECT_EQ(*second_concurrent.lora_used, second_training_config.adapter_id);

    ASSERT_TRUE(model.unloadLoRA(second_training_config.adapter_id));
    ASSERT_TRUE(model.unloadLoRA(training_config.adapter_id));
    EXPECT_TRUE(model.listLoRAs().empty());

    training_config.adapter_output_path = (root / "tinyllama_docs_resumed.gguf").string();
    SingleSampleProvider resume_provider;
    const auto resumed_result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        resume_provider, model, training_config);
    ASSERT_TRUE(resumed_result.success) << resumed_result.error_message;
    EXPECT_EQ(resumed_result.model_fingerprint, result.model_fingerprint);
    EXPECT_TRUE(themis::training::AdaLoRAAdapter::isCacheValid(
        checkpoint_path.string(), resumed_result.model_fingerprint));
    EXPECT_EQ(readGgufStringMetadata(training_config.adapter_output_path,
                                    "themis.base_model.sha256"),
              model.getLoadedModelFingerprint());
    EXPECT_TRUE(model.listLoRAs().empty())
        << "checkpoint resume must also leave serving state unchanged";

    query_engine.reset();
    indexes.reset();
    exporter.reset();
    db->close();
    db.reset();
}

TEST(AdaLoRATrainingPipelineTest, RejectsDifferentAlreadyLoadedBaseModel) {
    const char* model_path_env = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path_env || !std::filesystem::is_regular_file(model_path_env)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    const auto requested_model_path = temporary_directory.path() / "other_model.gguf";
    {
        std::ofstream requested_model(requested_model_path, std::ios::binary);
        ASSERT_TRUE(requested_model);
        requested_model << "different model contents";
    }

    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_gpu_layers = 0;
    themis::llm::LlamaWrapper model(model_config);
    ASSERT_TRUE(model.loadModel(model_path_env));
    ASSERT_NE(model.getLoadedModelFingerprint(), "");

    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "identity_mismatch";
    config.base_model_path = requested_model_path.string();
    config.adapter_output_path = (temporary_directory.path() / "adapter.gguf").string();
    config.checkpoint_path = (temporary_directory.path() / "checkpoint.adalora").string();
    SingleSampleProvider provider;

    const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        provider, model, config);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("fingerprint does not match"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(config.adapter_output_path));
    EXPECT_FALSE(std::filesystem::exists(config.checkpoint_path));
}

#ifndef _WIN32
TEST(AdaLoRATrainingPipelineTest, RejectsBaseFileChangedAfterModelWasLoaded) {
    const char* model_path_env = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path_env || !std::filesystem::is_regular_file(model_path_env)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    const auto requested_model_path = temporary_directory.path() / "base_model.gguf";
    const auto replacement_model_path = temporary_directory.path() / "replacement.gguf";
    {
        std::ofstream replacement_model(replacement_model_path, std::ios::binary);
        ASSERT_TRUE(replacement_model);
        replacement_model << "replacement model contents";
    }
    std::filesystem::create_symlink(
        std::filesystem::absolute(model_path_env), requested_model_path);

    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_gpu_layers = 0;
    themis::llm::LlamaWrapper model(model_config);
    ASSERT_TRUE(model.loadModel(requested_model_path.string()));
    const auto loaded_fingerprint = model.getLoadedModelFingerprint();
    ASSERT_FALSE(loaded_fingerprint.empty());

    std::filesystem::remove(requested_model_path);
    std::filesystem::create_symlink(replacement_model_path, requested_model_path);
    ASSERT_NE(loaded_fingerprint,
              themis::llm::LlamaWrapper::calculateModelChecksum(requested_model_path.string()));

    themis::training::AdaLoRATrainingConfig config;
    config.adapter_id = "changed_file";
    config.base_model_path = requested_model_path.string();
    config.adapter_output_path = (temporary_directory.path() / "adapter.gguf").string();
    config.checkpoint_path = (temporary_directory.path() / "checkpoint.adalora").string();
    SingleSampleProvider provider;

    const auto result = themis::training::AdaLoRATrainingPipeline::trainFromProvider(
        provider, model, config);
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error_message.find("fingerprint does not match"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(config.adapter_output_path));
    EXPECT_FALSE(std::filesystem::exists(config.checkpoint_path));
}
#endif

TEST(AdaLoRATrainingPipelineTest, TrainsFromDocsDatabaseWithoutServingActivation) {
    const char* model_path_env = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path_env || !std::filesystem::is_regular_file(model_path_env)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a TinyLlama GGUF model";
    }

    TemporaryTrainingDirectory temporary_directory;
    const auto root = temporary_directory.path();
    const auto db_path = root / "docs.db";
    const auto adapter_path = root / "tinyllama_docsdb.gguf";
    const auto checkpoint_path = root / "tinyllama_docsdb.adalora";
    const std::string documentation_text =
        "ThemisDB stores documents in RocksDB and exposes read-only AQL queries for "
        "documentation. Training providers read bounded documentation chunks without "
        "modifying the source database. AdaLoRA learns a small output adapter while "
        "TinyLlama remains frozen, and the exported GGUF can be loaded for inference.";

    {
        rocksdb::Options options;
        options.create_if_missing = true;
        rocksdb::DB* raw_db = nullptr;
        const auto open_status = themis::storage::detail::openDbCompat(
            options, db_path.string(), &raw_db);
        ASSERT_TRUE(open_status.ok()) << open_status.ToString();
        std::unique_ptr<rocksdb::DB> docs_db(raw_db);
        ASSERT_TRUE(docs_db);
        const nlohmann::json chunk = {
            {"chunk_id", "chunk-0001"},
            {"doc_id", "docs/training/rocksdb.md"},
            {"text", documentation_text},
            {"token_count", 56}
        };
        ASSERT_TRUE(docs_db->Put(rocksdb::WriteOptions{}, "chunk_000000", chunk.dump()).ok());
    }

    themis::llm::LlamaWrapper::Config model_config;
    model_config.n_ctx = 128;
    model_config.n_batch = 128;
    model_config.n_gpu_layers = 0;
    model_config.n_threads = 4;
    model_config.multi_lora_config.lora_base_dir = root.string();
    themis::llm::LlamaWrapper model(model_config);

    themis::training::AdaLoRATrainingConfig training_config;
    training_config.adapter_id = "tinyllama_docsdb_e2e";
    training_config.base_model_path = model_path_env;
    training_config.adapter_output_path = adapter_path.string();
    training_config.checkpoint_path = checkpoint_path.string();
    training_config.max_samples = 1;
    training_config.provider_batch_size = 1;
    training_config.max_sequence_length = 64;
    training_config.output_shard_count = 32;
    training_config.initial_rank = 1;
    training_config.rank_budget = 32;
    training_config.reallocate_every_steps = 1;
    training_config.epochs = 1;
    training_config.alpha = 2.0f;
    training_config.learning_rate = 0.01f;
    training_config.max_gradient_norm = 1.0f;

    const auto result = themis::training::AdaLoRATrainingPipeline::trainFromDocsDatabase(
        db_path.string(), model, training_config);
    ASSERT_TRUE(result.success) << result.error_message;
    EXPECT_EQ(result.samples_read, 1u);
    EXPECT_EQ(result.samples_trained, 1u);
    EXPECT_GT(result.target_tokens_trained, 0u);
    EXPECT_EQ(result.final_rank, training_config.rank_budget);
    EXPECT_TRUE(std::isfinite(result.mean_loss));
    EXPECT_TRUE(std::filesystem::is_regular_file(checkpoint_path));
    ASSERT_TRUE(std::filesystem::is_regular_file(adapter_path));
    EXPECT_TRUE(model.listLoRAs().empty())
        << "training must produce an artifact without activating it in serving";
}

} // namespace