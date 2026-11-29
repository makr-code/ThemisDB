/**
 * @file bench_lora_framework.cpp
 * @brief Google Benchmark performance tests for LoRA framework components
 */

#ifndef THEMIS_BENCHMARK_BUILD
#define THEMIS_BENCHMARK_BUILD 1
#endif

#include <benchmark/benchmark.h>
#include "llm/lora_framework/lora_storage_service.h"
#include "llm/lora_framework/lora_training_service.h"
#include "llm/lora_framework/lora_orchestrator.h"
#include "benchmark_artifact_preflight.h"
#include "../benchmark_cleanup.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace themis::llm::lora;

namespace {

class ScopedBenchmarkDirectory {
public:
    ScopedBenchmarkDirectory(const std::filesystem::path& root, const std::string& prefix) {
        std::error_code error;
        std::filesystem::create_directories(root, error);
        if (error) {
            throw std::runtime_error("Cannot create benchmark directory root: " + error.message());
        }
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = root / (prefix + "_" +
                std::to_string(id) + "_" + std::to_string(attempt));
            error.clear();
            if (std::filesystem::create_directory(candidate, error)) {
                path_ = candidate;
                return;
            }
            if (error) {
                throw std::runtime_error("Cannot create benchmark directory: " +
                                         error.message());
            }
        }
        throw std::runtime_error("Cannot allocate unique benchmark directory");
    }

    ScopedBenchmarkDirectory(const ScopedBenchmarkDirectory&) = delete;
    ScopedBenchmarkDirectory& operator=(const ScopedBenchmarkDirectory&) = delete;

    ~ScopedBenchmarkDirectory() {
        std::error_code error;
        if (!themis::bench::removeBenchmarkDirectory(path_, error)) {
            std::fprintf(stderr, "LoRA benchmark directory cleanup failed: %s\n",
                         error.message().c_str());
        }
    }

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

AdapterWeights generateTestWeights(int rank, size_t num_bytes) {
    AdapterWeights weights;
    weights.hyperparameters.rank = rank;
    weights.hyperparameters.alpha = 16.0f;
    weights.data.resize(num_bytes);
    weights.size_bytes = num_bytes;

    std::mt19937 generator(42);
    std::uniform_int_distribution<int> distribution(0, 255);
    for (auto& byte : weights.data) {
        byte = static_cast<uint8_t>(distribution(generator));
    }

    return weights;
}

AdapterMetadata generateTestMetadata(const std::string& adapter_id) {
    AdapterMetadata metadata;
    metadata.adapter_id = adapter_id;
    metadata.version = "v1";
    metadata.base_model = "llama-2-7b";
    metadata.description = "LoRA benchmark adapter";
    metadata.training_samples = 1000;
    metadata.validation_accuracy = 0.95f;
    metadata.created_at = std::chrono::system_clock::now();
    metadata.updated_at = metadata.created_at;
    return metadata;
}

TrainingData generateTrainingData(const std::string& dataset_name, int sample_count) {
    TrainingData data;
    data.dataset_name = dataset_name;
    data.samples.reserve(static_cast<size_t>(sample_count));

    for (int i = 0; i < sample_count; ++i) {
        TrainingDataSample sample;
        sample.input = "Question " + std::to_string(i);
        sample.output = "Answer " + std::to_string(i);
        data.samples.push_back(std::move(sample));
    }

    return data;
}

LoRAStorageService::Config createStorageConfig(const std::filesystem::path& path) {
    LoRAStorageService::Config config;
    config.backend = LoRAStorageService::Backend::FileSystem;
    config.filesystem_path = path.string();
    config.enable_encryption = false;
    config.enable_signatures = false;
    return config;
}

bool configureTrainingModel(benchmark::State& state, LoRATrainingService::Config& config) {
    const auto* model_path = std::getenv("THEMIS_LLM_MODEL_PATH");
    const auto* model_dir = std::getenv("THEMIS_MODEL_DIR");
    if ((!model_path || !*model_path) && (!model_dir || !*model_dir)) {
        state.SkipWithMessage(
            "Optional tokenizer-backed standalone LoRA benchmark skipped: set "
            "THEMIS_LLM_MODEL_PATH or THEMIS_MODEL_DIR to opt in to a GGUF model.");
        return false;
    }
    config.base_model_path = themis::bench::resolveModelPath();
    if (config.base_model_path.empty()) {
        state.SkipWithError("Configured model path did not resolve to a GGUF model artifact");
        return false;
    }
    return true;
}

}  // namespace

static void BM_Storage_SaveAdapter_64KB(benchmark::State& state) {
    ScopedBenchmarkDirectory directory(std::filesystem::temp_directory_path(), "themis_lora_bench_save");
    LoRAStorageService storage(createStorageConfig(directory.path()));
    size_t operation = 0;

    for (auto _ : state) {
        auto weights = generateTestWeights(8, 64 * 1024);
        auto adapter_id = "bench_save_" + std::to_string(operation++);
        auto metadata = generateTestMetadata(adapter_id);
        if (!storage.saveAdapter(adapter_id, weights, metadata)) {
            state.SkipWithError("Failed to save benchmark adapter");
            return;
        }
    }

    state.SetItemsProcessed(state.iterations());
    state.SetBytesProcessed(state.iterations() * 64 * 1024);
}
BENCHMARK(BM_Storage_SaveAdapter_64KB)->UseRealTime();

static void BM_Storage_LoadMetadata(benchmark::State& state) {
    ScopedBenchmarkDirectory directory(std::filesystem::temp_directory_path(), "themis_lora_bench_metadata");
    LoRAStorageService storage(createStorageConfig(directory.path()));

    const int precreated = static_cast<int>(state.range(0));
    for (int i = 0; i < precreated; ++i) {
        auto adapter_id = "bench_meta_" + std::to_string(i);
        auto weights = generateTestWeights(8, 8 * 1024);
        auto metadata = generateTestMetadata(adapter_id);
        if (!storage.saveAdapter(adapter_id, weights, metadata)) {
            state.SkipWithError("Failed to prepare benchmark metadata");
            return;
        }
    }

    int read_index = 0;
    for (auto _ : state) {
        auto adapter_id = "bench_meta_" + std::to_string(read_index % precreated);
        const auto metadata = storage.loadMetadata(adapter_id);
        if (!metadata || metadata->adapter_id != adapter_id) {
            state.SkipWithError("Failed to load expected benchmark metadata");
            return;
        }
        ++read_index;
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_Storage_LoadMetadata)->Range(1, 128)->UseRealTime();

static void BM_Storage_ListAdapters(benchmark::State& state) {
    ScopedBenchmarkDirectory directory(std::filesystem::temp_directory_path(), "themis_lora_bench_list");
    LoRAStorageService storage(createStorageConfig(directory.path()));

    const int precreated = static_cast<int>(state.range(0));
    for (int i = 0; i < precreated; ++i) {
        auto adapter_id = "bench_list_" + std::to_string(i);
        auto weights = generateTestWeights(4, 4 * 1024);
        auto metadata = generateTestMetadata(adapter_id);
        if (!storage.saveAdapter(adapter_id, weights, metadata)) {
            state.SkipWithError("Failed to prepare benchmark adapters");
            return;
        }
    }

    for (auto _ : state) {
        const auto adapters = storage.listAdapters();
        if (adapters.size() != static_cast<size_t>(precreated)) {
            state.SkipWithError("Unexpected number of benchmark adapters");
            return;
        }
        benchmark::DoNotOptimize(adapters);
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_Storage_ListAdapters)->Range(10, 1000)->UseRealTime();

static void BM_Training_OnTheFly_8Samples(benchmark::State& state) {
    LoRATrainingService::Config config;
    if (!configureTrainingModel(state, config)) {
        return;
    }
    ScopedBenchmarkDirectory checkpoints(std::filesystem::absolute("data/lora_checkpoints"),
                                         "bench_lora_framework");
    config.checkpoint_dir = checkpoints.path().string();
    LoRATrainingService training(config);
    size_t operation = 0;

    for (auto _ : state) {
        auto adapter_id = "bench_train_otf_" + std::to_string(operation++);
        auto data = generateTrainingData("small_dataset", 8);
        auto result = training.trainOnTheFly(adapter_id, data);
        if (!result.success) {
            const auto message = "On-the-fly training failed: " + result.error_message;
            state.SkipWithError(message.c_str());
            return;
        }
    }

    state.SetItemsProcessed(state.iterations() * 8);
}
BENCHMARK(BM_Training_OnTheFly_8Samples)->UseRealTime();

static void BM_Training_Batch_4x16(benchmark::State& state) {
    LoRATrainingService::Config config;
    if (!configureTrainingModel(state, config)) {
        return;
    }
    ScopedBenchmarkDirectory checkpoints(std::filesystem::absolute("data/lora_checkpoints"),
                                         "bench_lora_framework");
    config.checkpoint_dir = checkpoints.path().string();
    LoRATrainingService training(config);
    size_t operation = 0;

    std::vector<TrainingData> batch;
    batch.reserve(4);
    for (int i = 0; i < 4; ++i) {
        batch.push_back(generateTrainingData("batch_" + std::to_string(i), 16));
    }

    for (auto _ : state) {
        auto adapter_id = "bench_train_batch_" + std::to_string(operation++);
        auto result = training.trainBatch(adapter_id, batch);
        if (!result.success) {
            const auto message = "Batch training failed: " + result.error_message;
            state.SkipWithError(message.c_str());
            return;
        }
    }

    state.SetItemsProcessed(state.iterations() * 64);
}
BENCHMARK(BM_Training_Batch_4x16)->UseRealTime();

static void BM_Orchestrator_HealthCheck(benchmark::State& state) {
    ScopedBenchmarkDirectory directory(std::filesystem::temp_directory_path(), "themis_lora_bench_health");
    LoRAOrchestrator::Config config;
    config.storage_config = createStorageConfig(directory.path());
    config.enable_job_queue = false;
    config.enable_health_monitoring = true;

    LoRAOrchestrator orchestrator(config);

    for (auto _ : state) {
        benchmark::DoNotOptimize(orchestrator.healthCheck());
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_Orchestrator_HealthCheck)->UseRealTime();

static void BM_Orchestrator_GetStats(benchmark::State& state) {
    ScopedBenchmarkDirectory directory(std::filesystem::temp_directory_path(), "themis_lora_bench_stats");
    LoRAOrchestrator::Config config;
    config.storage_config = createStorageConfig(directory.path());
    config.enable_job_queue = false;

    LoRAOrchestrator orchestrator(config);

    for (auto _ : state) {
        auto stats = orchestrator.getStats();
        benchmark::DoNotOptimize(stats.dump().size());
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_Orchestrator_GetStats)->UseRealTime();

BENCHMARK_MAIN();
