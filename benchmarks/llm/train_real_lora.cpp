#include "llm/llama_wrapper.h"
#include "training/adalora_training_pipeline.h"
#include "training/docs_db_training_sample_provider.h"

#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <optional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;

class BenchmarkSampleProvider final
    : public themis::training::ITrainingSampleProvider {
public:
    explicit BenchmarkSampleProvider(
        std::vector<themis::training::TrainingSampleRecord> records)
        : records_(std::move(records)) {}

    void initialize(size_t max_samples, size_t batch_size) override {
        if (max_samples == 0 || batch_size == 0) {
            throw std::invalid_argument("training bounds must be positive");
        }
        max_samples_ = max_samples;
        batch_size_ = batch_size;
        cursor_ = 0;
    }

    [[nodiscard]] bool hasNext() const noexcept override {
        return cursor_ < records_.size() && cursor_ < max_samples_;
    }

    [[nodiscard]] std::vector<themis::training::TrainingSampleRecord>
    nextBatch() override {
        if (!hasNext()) {
            return {};
        }
        const size_t end = std::min({
            records_.size(), max_samples_, cursor_ + batch_size_});
        std::vector<themis::training::TrainingSampleRecord> batch(
            records_.begin() + static_cast<std::ptrdiff_t>(cursor_),
            records_.begin() + static_cast<std::ptrdiff_t>(end));
        cursor_ = end;
        return batch;
    }

    [[nodiscard]] std::string_view sourceName() const noexcept override {
        return "benchmark-native-adalora";
    }

private:
    std::vector<themis::training::TrainingSampleRecord> records_;
    size_t max_samples_ = 0;
    size_t batch_size_ = 0;
    size_t cursor_ = 0;
};

std::string requiredEnvironment(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        throw std::runtime_error(std::string("missing required environment variable ") +
                                 name);
    }
    return value;
}

bool environmentFlag(const char* name) {
    const char* value = std::getenv(name);
    return value && (*value == '1' || *value == 'Y' ||
                     *value == 'y' || *value == 'O' ||
                     *value == 'o');
}

size_t environmentSize(const char* name, size_t fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    const auto parsed = std::stoull(value);
    if (parsed == 0) {
        throw std::invalid_argument(std::string(name) + " must be positive");
    }
    return static_cast<size_t>(parsed);
}

float environmentFloat(const char* name, float fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    const float parsed = std::stof(value);
    if (!std::isfinite(parsed) || parsed <= 0.0f) {
        throw std::invalid_argument(std::string(name) +
                                    " must be finite and positive");
    }
    return parsed;
}

double environmentNonNegativeDouble(const char* name, double fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    const double parsed = std::stod(value);
    if (!std::isfinite(parsed) || parsed < 0.0) {
        throw std::invalid_argument(std::string(name) +
                                    " must be finite and non-negative");
    }
    return parsed;
}

double negativeLogLikelihood(
    const std::vector<float>& logits,
    int target_token) {
    const float max_logit = *std::max_element(logits.begin(), logits.end());
    double sum = 0.0;
    for (const float value : logits) {
        sum += std::exp(static_cast<double>(value - max_logit));
    }
    return std::log(sum) +
        static_cast<double>(max_logit - logits[static_cast<size_t>(target_token)]);
}

}  // namespace

int main() {
    try {
        const fs::path model_path = requiredEnvironment("THEMIS_LLM_MODEL_PATH");
        const fs::path output_path = requiredEnvironment("THEMIS_LLM_LORA_OUTPUT");
        if (!fs::is_regular_file(model_path)) {
            throw std::runtime_error("THEMIS_LLM_MODEL_PATH is not a regular file");
        }
        if (output_path.extension() != ".gguf") {
            throw std::runtime_error("THEMIS_LLM_LORA_OUTPUT must end in .gguf");
        }
        std::vector<themis::training::TrainingSampleRecord> docs_samples;
        std::string evaluation_source = "generic";
        if (const char* configured_docs =
                std::getenv("THEMIS_DOCS_DB_PATH");
            configured_docs && *configured_docs) {
            const fs::path docs_db_path(configured_docs);
            if (!fs::is_directory(docs_db_path)) {
                throw std::runtime_error(
                    "configured THEMIS_DOCS_DB_PATH is not a docs.db directory");
            }
            themis::training::DocsDbTrainingSampleProvider docs_provider(
                {docs_db_path.string()});
            docs_provider.initialize(
                environmentSize("THEMIS_DOCS_SAMPLE_COUNT", 32), 8);
            while (docs_provider.hasNext()) {
                auto batch = docs_provider.nextBatch();
                docs_samples.insert(
                    docs_samples.end(),
                    std::make_move_iterator(batch.begin()),
                    std::make_move_iterator(batch.end()));
            }
            evaluation_source = "themisdb.docs.db";
        } else {
            docs_samples = {
                {"generic-storage", "generic:benchmark",
                 "Answer the database question.",
                 "Which storage engine is commonly embedded in applications?",
                 "RocksDB is commonly used as an embedded storage engine.", 1.0},
                {"generic-index", "generic:benchmark",
                 "Answer the database question.",
                 "What structure supports approximate nearest-neighbor search?",
                 "HNSW supports approximate nearest-neighbor vector search.", 1.0},
                {"generic-transaction", "generic:benchmark",
                 "Answer the database question.",
                 "What property makes a transaction indivisible?",
                 "Atomicity makes a transaction indivisible.", 1.0},
                {"generic-replication", "generic:benchmark",
                 "Answer the database question.",
                 "What does consensus provide for replicas?",
                 "Consensus keeps replicas ordered and consistent.", 1.0},
                {"generic-vector", "generic:benchmark",
                 "Answer the database question.",
                 "What does a cosine similarity metric compare?",
                 "Cosine similarity compares the direction of two vectors.", 1.0},
                {"generic-cache", "generic:benchmark",
                 "Answer the database question.",
                 "What should an admission cache track?",
                 "An admission cache tracks current resource reservations.", 1.0},
                {"generic-lora", "generic:benchmark",
                 "Answer the database question.",
                 "How is a LoRA adapter applied at inference time?",
                 "A LoRA adapter is hot-loaded and scoped to a request.", 1.0},
                {"generic-benchmark", "generic:benchmark",
                 "Answer the database question.",
                 "What should performance gates measure?",
                 "Performance gates should measure real production paths.", 1.0},
            };
        }
        if (docs_samples.size() < 4) {
            throw std::runtime_error(
                "docs.db did not provide enough records for disjoint train/golden sets");
        }
        std::vector<themis::training::TrainingSampleRecord> training_samples;
        std::vector<themis::training::TrainingSampleRecord> golden_samples;
        for (size_t i = 0; i < docs_samples.size(); ++i) {
            if (i % 4 == 0) {
                golden_samples.push_back(docs_samples[i]);
            } else {
                training_samples.push_back(docs_samples[i]);
            }
        }

        fs::create_directories(output_path.parent_path());
        const fs::path checkpoint_path =
            output_path.parent_path() /
            (output_path.stem().string() + ".adalora");
        const bool verify_only = environmentFlag("THEMIS_LLM_VERIFY_ONLY");
        if (!verify_only && !environmentFlag("THEMIS_LLM_RESUME_CHECKPOINT")) {
            fs::remove(output_path);
            fs::remove(checkpoint_path);
        }

        themis::llm::LlamaWrapper::Config model_config;
        model_config.n_ctx = 2048;
        model_config.n_batch = 512;
        model_config.n_gpu_layers = 0;
        model_config.n_threads = 4;
        model_config.multi_lora_config.lora_base_dir =
            output_path.parent_path().string();
        themis::llm::LlamaWrapper model(model_config);
        if (!model.loadModel(model_path.string())) {
            throw std::runtime_error("failed to load the base GGUF model");
        }

        themis::training::AdaLoRATrainingConfig training_config;
        training_config.adapter_id = "benchmark_tinyllama_adalora";
        training_config.base_model_path = model_path.string();
        training_config.adapter_output_path = output_path.string();
        training_config.checkpoint_path = checkpoint_path.string();
        training_config.max_samples =
            environmentSize(
                "THEMIS_LLM_TRAIN_MAX_SAMPLES",
                training_samples.size());
        training_config.max_sequence_length = 32;
        training_config.output_shard_count = 32;
        training_config.initial_rank = 1;
        training_config.rank_budget = 32;
        training_config.reallocate_every_steps = 1;
        training_config.epochs = static_cast<int>(
            environmentSize("THEMIS_LLM_TRAIN_EPOCHS", 8));
        training_config.alpha = 2.0f;
        training_config.learning_rate =
            environmentFloat("THEMIS_LLM_TRAIN_LR", 0.01f);

        themis::training::AdaLoRATrainingResult result;
        if (verify_only) {
            result.success = fs::is_regular_file(output_path);
            if (!result.success) {
                throw std::runtime_error(
                    "verification requested but adapter does not exist");
            }
        } else {
            BenchmarkSampleProvider provider(training_samples);
            result =
                themis::training::AdaLoRATrainingPipeline::trainFromProvider(
                    provider, model, training_config);
            if (!result.success) {
                throw std::runtime_error(result.error_message.empty()
                                             ? "native AdaLoRA training failed"
                                             : result.error_message);
            }
        }

        struct GoldenLogits {
            std::vector<std::vector<float>> rows;
            std::vector<int> targets;
        };
        const auto evaluateGolden = [&](const std::optional<std::string>& adapter_id) {
            GoldenLogits evaluation;
            evaluation.rows.reserve(golden_samples.size());
            evaluation.targets.reserve(golden_samples.size());
            for (const auto& golden : golden_samples) {
                const auto target_tokens =
                    model.tokenizeForBridge(golden.output, false);
                if (target_tokens.empty()) {
                    throw std::runtime_error(
                        "golden target tokenization was empty");
                }
                themis::llm::InferenceRequest request;
                request.prompt =
                    golden.instruction + "\n\n" + golden.input + "\n\nAnswer:";
                request.temperature = 0.0f;
                request.lora_adapter_id = adapter_id;
                evaluation.rows.push_back(
                    model.computeTargetLogitsForTokens(
                        request, {}).front());
                evaluation.targets.push_back(target_tokens.front());
            }
            return evaluation;
        };
        const auto averageNll = [](const GoldenLogits& evaluation) {
            double sum = 0.0;
            for (size_t i = 0; i < evaluation.rows.size(); ++i) {
                sum += negativeLogLikelihood(
                    evaluation.rows[i], evaluation.targets[i]);
            }
            return sum / static_cast<double>(evaluation.rows.size());
        };
        const auto sliceNll = [&](const GoldenLogits& evaluation) {
            std::map<std::string, std::pair<double, size_t>> slices;
            for (size_t i = 0; i < evaluation.rows.size(); ++i) {
                std::string slice = "global";
                const auto slash =
                    golden_samples[i].source_uri.find_first_of("/\\");
                if (slash != std::string::npos && slash > 0) {
                    slice = golden_samples[i].source_uri.substr(0, slash);
                }
                auto& aggregate = slices[slice];
                aggregate.first += negativeLogLikelihood(
                    evaluation.rows[i], evaluation.targets[i]);
                ++aggregate.second;
            }
            std::map<std::string, double> result;
            for (const auto& [name, aggregate] : slices) {
                result[name] =
                    aggregate.first / static_cast<double>(aggregate.second);
            }
            return result;
        };
        const auto baseline_logits = evaluateGolden(std::nullopt);

        if (!model.loadLoRA(training_config.adapter_id, output_path.string())) {
            throw std::runtime_error("trained adapter could not be admitted for verification");
        }
        const auto adapted_logits =
            evaluateGolden(training_config.adapter_id);
        if (baseline_logits.rows.size() != adapted_logits.rows.size()) {
            throw std::runtime_error("baseline and adapted vocabularies differ");
        }

        double absolute_difference = 0.0;
        float maximum_difference = 0.0f;
        size_t logit_count = 0;
        for (size_t row = 0; row < baseline_logits.rows.size(); ++row) {
            if (baseline_logits.rows[row].size() !=
                adapted_logits.rows[row].size()) {
                throw std::runtime_error(
                    "baseline and adapted vocabulary rows differ");
            }
            for (size_t i = 0; i < baseline_logits.rows[row].size(); ++i) {
                const float difference = std::abs(
                    adapted_logits.rows[row][i] -
                    baseline_logits.rows[row][i]);
                absolute_difference += difference;
                maximum_difference =
                    std::max(maximum_difference, difference);
                ++logit_count;
            }
        }
        const double mean_absolute_difference =
            absolute_difference / static_cast<double>(logit_count);
        const double baseline_nll = averageNll(baseline_logits);
        const double adapted_nll = averageNll(adapted_logits);
        const auto baseline_slice_nll = sliceNll(baseline_logits);
        const auto adapted_slice_nll = sliceNll(adapted_logits);
        const double nll_delta = baseline_nll - adapted_nll;
        double incumbent_nll = baseline_nll;
        std::map<std::string, double> incumbent_slice_nll =
            baseline_slice_nll;
        std::optional<std::filesystem::path> incumbent_path;
        if (const char* configured =
                std::getenv("THEMIS_LLM_REFERENCE_LORA_PATH")) {
            incumbent_path = std::filesystem::path(configured);
        }
        if (incumbent_path) {
            if (!fs::is_regular_file(*incumbent_path) ||
                !model.unloadLoRA(training_config.adapter_id)) {
                throw std::runtime_error(
                    "candidate adapter cleanup failed before incumbent verification");
            }
            const std::string incumbent_id =
                "benchmark_incumbent_adalora";
            if (!model.loadLoRA(incumbent_id, incumbent_path->string())) {
                throw std::runtime_error(
                    "reference GGUF adapter could not be loaded");
            }
            const auto incumbent_logits =
                evaluateGolden(incumbent_id);
            incumbent_nll = averageNll(incumbent_logits);
            incumbent_slice_nll = sliceNll(incumbent_logits);
        }
        std::cerr << "verification baseline_nll=" << baseline_nll
                  << " adapted_nll=" << adapted_nll
                  << " nll_improvement=" << nll_delta
                  << " incumbent_nll=" << incumbent_nll
                  << " mean_logit_abs_diff=" << mean_absolute_difference
                  << " max_logit_abs_diff=" << maximum_difference << '\n';
        if (!std::isfinite(mean_absolute_difference) ||
            maximum_difference < 1.0e-4f) {
            throw std::runtime_error(
                "trained adapter did not produce a measurable target improvement");
        }
        const double required_improvement =
            environmentNonNegativeDouble(
                "THEMIS_LLM_MIN_NLL_IMPROVEMENT", 0.0);
        const double allowed_slice_regression =
            environmentNonNegativeDouble(
                "THEMIS_LLM_MAX_SLICE_REGRESSION", 0.0);
        for (const auto& [slice, adapted] : adapted_slice_nll) {
            const double baseline =
                baseline_slice_nll.at(slice);
            const double incumbent =
                incumbent_slice_nll.at(slice);
            if (adapted - baseline > allowed_slice_regression ||
                adapted - incumbent > allowed_slice_regression) {
                std::cerr << "slice_regression=" << slice
                          << " adapted_nll=" << adapted
                          << " baseline_nll=" << baseline
                          << " incumbent_nll=" << incumbent << '\n';
                throw std::runtime_error(
                    "candidate adapter regressed a docs golden slice");
            }
            std::cout << "slice_metrics=" << slice
                      << " adapted_nll=" << adapted
                      << " baseline_nll=" << baseline
                      << " incumbent_nll=" << incumbent << '\n';
        }
        if (adapted_nll >= incumbent_nll - required_improvement) {
            throw std::runtime_error(
                "candidate adapter does not beat the current incumbent "
                "on the docs.db golden set");
        }
        if (nll_delta < required_improvement) {
            throw std::runtime_error(
                "standalone adapter evidence is below the requested NLL improvement");
        }

        std::cout << "adapter_path=" << output_path.string() << '\n'
                  << "checkpoint_path=" << checkpoint_path.string() << '\n'
                  << "samples_trained=" << result.samples_trained << '\n'
                  << "optimizer_steps=" << result.optimizer_steps << '\n'
                  << "docs_train_samples=" << training_samples.size() << '\n'
                  << "docs_golden_samples=" << golden_samples.size() << '\n'
                  << "evaluation_source=" << evaluation_source << '\n'
                  << "training_epochs=" << training_config.epochs << '\n'
                  << "baseline_nll=" << baseline_nll << '\n'
                  << "adapted_nll=" << adapted_nll << '\n'
                  << "nll_improvement=" << nll_delta << '\n'
                  << "incumbent_nll=" << incumbent_nll << '\n'
                  << "incumbent_nll_improvement="
                  << incumbent_nll - adapted_nll << '\n'
                  << "mean_logit_abs_diff=" << mean_absolute_difference << '\n'
                  << "max_logit_abs_diff=" << maximum_difference << '\n'
                  << "adapter_bytes=" << fs::file_size(output_path) << '\n'
                  << "base_model_sha256=" << result.model_fingerprint << '\n';
        return 0;
    } catch (const std::exception& error) {
        const std::string reason = error.what();
        std::cerr << "native LoRA training failed: " << reason << '\n';
        if (environmentFlag("THEMIS_LLM_EXPECT_RELEASE_REJECTION") &&
            (reason.find("candidate adapter does not beat") !=
                 std::string::npos ||
             reason.find("standalone adapter evidence is below") !=
                 std::string::npos ||
             reason.find("regressed a docs golden slice") !=
                 std::string::npos)) {
            std::cout << "expected_release_rejection=true\n";
            return 0;
        }
        return 1;
    }
}
