/**
 * @file adalora_training_pipeline.cpp
 * @brief AdaLoRA consumer for provider-backed TinyLlama training and GGUF artifact export.
 */
#include "training/adalora_training_pipeline.h"

#include "llm/llama_wrapper.h"
#include "llm/training_data_iterator.h"
#include "training/ada_lora_adapter.h"
#include "training/docs_db_training_sample_provider.h"
#include "utils/checksum_utils.h"

#include <ggml.h>
#include <gguf.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace themis::training {
namespace {

using GGUFContext = std::unique_ptr<gguf_context, decltype(&gguf_free)>;
using GGMLContext = std::unique_ptr<ggml_context, decltype(&ggml_free)>;

struct PreparedSample {
    std::vector<int> prompt_tokens;
    std::vector<int> target_tokens;
    float weight = 1.0f;
    float learning_rate = 0.0f;
};

void validateTrainingConfig(const AdaLoRATrainingConfig& config) {
    if (config.adapter_id.empty() || config.base_model_path.empty() ||
        config.adapter_output_path.empty() || config.checkpoint_path.empty() ||
        config.model_architecture != "llama" || config.max_samples == 0 ||
        config.max_sample_bytes == 0 || config.max_training_data_bytes == 0 ||
        config.provider_batch_size == 0 || config.max_sequence_length < 2 ||
        config.output_shard_count == 0 || config.initial_rank == 0 ||
        config.rank_budget < config.output_shard_count || config.epochs <= 0 ||
        !std::isfinite(config.alpha) || config.alpha <= 0.0f ||
        !std::isfinite(config.learning_rate) || config.learning_rate <= 0.0f ||
        !std::isfinite(config.max_gradient_norm) || config.max_gradient_norm <= 0.0f ||
        config.reallocate_every_steps == 0) {
        throw std::invalid_argument("Invalid AdaLoRA training pipeline configuration");
    }
    if (config.output_shard_count > std::numeric_limits<size_t>::max() / config.initial_rank ||
        config.rank_budget > config.output_shard_count * config.initial_rank) {
        throw std::invalid_argument("AdaLoRA rank budget exceeds output-shard capacity");
    }
}

void atomicallyReplaceFile(const std::filesystem::path& temporary,
                           const std::filesystem::path& destination) {
#ifdef _WIN32
    const BOOL replaced = std::filesystem::exists(destination)
        ? ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr)
        : MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH);
    if (!replaced) {
        throw std::runtime_error("Failed to atomically publish checkpoint: " +
                                 std::to_string(GetLastError()));
    }
#else
    std::error_code error;
    std::filesystem::rename(temporary, destination, error);
    if (error) {
        throw std::runtime_error("Failed to atomically publish checkpoint: " + error.message());
    }
#endif
}

std::string makePrompt(const TrainingSampleRecord& sample) {
    std::string prompt = sample.instruction;
    if (!sample.input.empty()) {
        if (!prompt.empty()) {
            prompt.push_back('\n');
        }
        prompt += sample.input;
    }
    return prompt;
}

class AqlTrainingSampleProvider final : public ITrainingSampleProvider {
public:
    AqlTrainingSampleProvider(llm::TrainingDataIterator& iterator,
                              const AdaLoRATrainingConfig& config)
        : iterator_(iterator), config_(config) {}

    void initialize(size_t max_samples, size_t batch_size) override {
        if (config_.aql_query.empty()) {
            throw std::invalid_argument("AQL training provider query is empty");
        }
        auto iterator_config = iterator_.getConfig();
        iterator_config.max_samples = std::min(iterator_config.max_samples, max_samples);
        iterator_config.batch_size = std::min(iterator_config.batch_size, batch_size);
        iterator_config.quality_filter.max_text_length = std::min(
            iterator_config.quality_filter.max_text_length, config_.max_sample_bytes);
        iterator_.setConfig(iterator_config);

        llm::AdapterMetadata metadata;
        metadata.adapter_id = config_.adapter_id;
        metadata.base_model_name = std::filesystem::path(config_.base_model_path).stem().string();
        metadata.architecture = config_.model_architecture;
        metadata.task_type = "causal-language-modeling";
        metadata.domain = "documentation";
        metadata.training_config.lora_rank = static_cast<int>(config_.initial_rank);
        metadata.training_config.lora_alpha = config_.alpha;
        metadata.training_config.learning_rate = config_.learning_rate;
        metadata.training_config.epochs = config_.epochs;
        metadata.training_config.max_seq_length = static_cast<int>(config_.max_sequence_length);
        metadata.training_config.target_modules = {"output"};
        metadata.provenance.dataset_name = config_.adapter_id + "_documentation";
        metadata.provenance.training_query = config_.aql_query;
        if (!iterator_.initialize(config_.aql_query, metadata)) {
            throw std::runtime_error("AQL training dataset initialization failed: " + iterator_.lastError());
        }
        initialized_ = true;
    }

    [[nodiscard]] bool hasNext() const noexcept override {
        return initialized_ && iterator_.hasNext();
    }

    [[nodiscard]] std::vector<TrainingSampleRecord> nextBatch() override {
        auto batch = iterator_.getNextBatch();
        if (!batch) {
            return {};
        }
        std::vector<TrainingSampleRecord> samples;
        samples.reserve(batch->samples.size());
        for (auto& sample : batch->samples) {
            TrainingSampleRecord record;
            const auto id = sample.metadata.find("sample_id");
            record.sample_id = id == sample.metadata.end()
                ? "aql-sample-" + std::to_string(next_sample_id_)
                : id->second;
            ++next_sample_id_;
            const auto source = sample.metadata.find("source_uri");
            record.source_uri = source == sample.metadata.end() ? "aql" : source->second;
            record.instruction = std::move(sample.instruction);
            record.input = std::move(sample.input);
            record.output = std::move(sample.output);
            record.weight = sample.weight;
            samples.push_back(std::move(record));
        }
        return samples;
    }

    [[nodiscard]] std::string_view sourceName() const noexcept override {
        return "aql";
    }

private:
    llm::TrainingDataIterator& iterator_;
    const AdaLoRATrainingConfig& config_;
    size_t next_sample_id_ = 0;
    bool initialized_ = false;
};

void writeAdapterGGUF(const std::vector<AdaLoRAExportLayer>& layers,
                      const AdaLoRATrainingConfig& config,
                      size_t hidden_size,
                      size_t vocabulary_size,
                      float export_alpha,
                      const std::string& model_fingerprint,
                      std::string_view training_source) {
    namespace fs = std::filesystem;
    const fs::path output_path(config.adapter_output_path);
    if (output_path.empty()) {
        throw std::invalid_argument("AdaLoRA adapter output path is empty");
    }
    if (fs::exists(output_path)) {
        throw std::runtime_error("Refusing to overwrite an existing AdaLoRA adapter: " + output_path.string());
    }
    if (!output_path.parent_path().empty()) {
        fs::create_directories(output_path.parent_path());
    }

    if (layers.empty()) {
        throw std::runtime_error("Cannot export an AdaLoRA adapter without output shards");
    }
    if (!std::isfinite(export_alpha) || export_alpha <= 0.0f ||
        hidden_size == 0 || vocabulary_size == 0) {
        throw std::runtime_error("Invalid AdaLoRA export dimensions or alpha");
    }

    size_t total_rank = 0;
    size_t total_vocabulary = 0;
    for (const auto& layer : layers) {
        if (layer.in_dim != hidden_size || layer.out_dim == 0 || layer.rank == 0 ||
            layer.alpha != export_alpha ||
            layer.rank > std::numeric_limits<size_t>::max() - total_rank ||
            layer.rank > std::numeric_limits<size_t>::max() / layer.in_dim ||
            layer.rank > std::numeric_limits<size_t>::max() / layer.out_dim ||
            layer.lora_a.size() != layer.rank * layer.in_dim ||
            layer.lora_b.size() != layer.out_dim * layer.rank ||
            layer.out_dim > vocabulary_size - total_vocabulary) {
            throw std::runtime_error("Invalid active AdaLoRA rank during GGUF export");
        }
        total_rank += layer.rank;
        total_vocabulary += layer.out_dim;
    }
    if (total_vocabulary != vocabulary_size || total_rank == 0) {
        throw std::runtime_error("AdaLoRA output shards do not cover the model vocabulary");
    }
    if (hidden_size > static_cast<size_t>(std::numeric_limits<int64_t>::max()) ||
        vocabulary_size > static_cast<size_t>(std::numeric_limits<int64_t>::max()) ||
        total_rank > static_cast<size_t>(std::numeric_limits<int64_t>::max()) ||
        hidden_size > std::numeric_limits<size_t>::max() / total_rank ||
        vocabulary_size > std::numeric_limits<size_t>::max() / total_rank) {
        throw std::runtime_error("AdaLoRA GGUF tensor dimensions overflow");
    }

    std::vector<float> lora_a(total_rank * hidden_size, 0.0f);
    std::vector<float> lora_b(vocabulary_size * total_rank, 0.0f);
    size_t rank_offset = 0;
    size_t vocabulary_offset = 0;
    for (const auto& layer : layers) {
        const double rank_compensation =
            static_cast<double>(total_rank) / static_cast<double>(layer.rank);
        for (size_t component = 0; component < layer.rank; ++component) {
            for (size_t hidden = 0; hidden < hidden_size; ++hidden) {
                const float value = layer.lora_a[component * hidden_size + hidden];
                if (!std::isfinite(value)) {
                    throw std::runtime_error("AdaLoRA export contains non-finite LoRA-A weights");
                }
                lora_a[(rank_offset + component) * hidden_size + hidden] = value;
            }
            for (size_t token = 0; token < layer.out_dim; ++token) {
                const double value =
                    static_cast<double>(layer.lora_b[token * layer.rank + component]) *
                    rank_compensation;
                if (!std::isfinite(value) ||
                    std::abs(value) > std::numeric_limits<float>::max()) {
                    throw std::runtime_error("AdaLoRA export contains non-finite LoRA-B weights");
                }
                lora_b[(vocabulary_offset + token) * total_rank + rank_offset + component] =
                    static_cast<float>(value);
            }
        }
        rank_offset += layer.rank;
        vocabulary_offset += layer.out_dim;
    }
    if (vocabulary_offset != vocabulary_size || rank_offset != total_rank) {
        throw std::runtime_error("AdaLoRA output shards do not cover the full model vocabulary");
    }

    const size_t metadata_bytes = 16 * ggml_tensor_overhead() + 4096;
    GGMLContext tensor_context(ggml_init({metadata_bytes, nullptr, true}), &ggml_free);
    GGUFContext gguf(gguf_init_empty(), &gguf_free);
    if (!tensor_context || !gguf) {
        throw std::runtime_error("Failed to initialize GGUF adapter writer contexts");
    }

    gguf_set_val_str(gguf.get(), "general.type", "adapter");
    gguf_set_val_str(gguf.get(), "general.architecture", config.model_architecture.c_str());
    gguf_set_val_str(gguf.get(), "general.name", config.adapter_id.c_str());
    gguf_set_val_str(gguf.get(), "adapter.type", "lora");
    gguf_set_val_f32(gguf.get(), "adapter.lora.alpha", export_alpha);
    gguf_set_val_str(gguf.get(), "themis.base_model.sha256", model_fingerprint.c_str());
    gguf_set_val_str(gguf.get(), "themis.adapter.signature_state", "unsigned");
    gguf_set_val_str(gguf.get(), "themis.adapter.admission_state", "not_requested");
    const std::string source_name(training_source);
    gguf_set_val_str(gguf.get(), "themis.training.source", source_name.c_str());

    auto* tensor_a = ggml_new_tensor_2d(tensor_context.get(), GGML_TYPE_F32,
        static_cast<int64_t>(hidden_size), static_cast<int64_t>(total_rank));
    auto* tensor_b = ggml_new_tensor_2d(tensor_context.get(), GGML_TYPE_F32,
        static_cast<int64_t>(total_rank), static_cast<int64_t>(vocabulary_size));
    if (!tensor_a || !tensor_b) {
        throw std::runtime_error("Failed to allocate GGUF LoRA tensor metadata");
    }
    ggml_set_name(tensor_a, "output.weight.lora_a");
    ggml_set_name(tensor_b, "output.weight.lora_b");
    gguf_add_tensor(gguf.get(), tensor_a);
    gguf_add_tensor(gguf.get(), tensor_b);
    gguf_set_tensor_data(gguf.get(), "output.weight.lora_a", lora_a.data());
    gguf_set_tensor_data(gguf.get(), "output.weight.lora_b", lora_b.data());

    fs::path temporary_path = output_path;
    temporary_path += ".tmp";
    std::error_code remove_error;
    fs::remove(temporary_path, remove_error);
    if (!gguf_write_to_file(gguf.get(), temporary_path.string().c_str(), false)) {
        fs::remove(temporary_path, remove_error);
        throw std::runtime_error("llama.cpp failed to write the AdaLoRA adapter GGUF");
    }
    atomicallyReplaceFile(temporary_path, output_path);
}

AdaLoRATrainingResult trainPreparedSamples(
    std::vector<TrainingSampleRecord> samples,
    llm::LlamaWrapper& model,
    const AdaLoRATrainingConfig& config,
    std::string_view training_source) {
    AdaLoRATrainingResult result;
    result.adapter_id = config.adapter_id;
    result.adapter_path = config.adapter_output_path;
    result.base_model_path = config.base_model_path;
    result.base_model_id =
        std::filesystem::path(config.base_model_path).stem().string();
    result.model_architecture = config.model_architecture;
    result.samples_read = samples.size();
    try {
        validateTrainingConfig(config);
        if (samples.empty()) {
            throw std::runtime_error("Training sample provider returned no usable samples");
        }
        if (!std::filesystem::is_regular_file(config.base_model_path)) {
            throw std::invalid_argument("Base model GGUF is not a regular file: " + config.base_model_path);
        }
        if (!model.isModelLoaded() && !model.loadModel(config.base_model_path)) {
            throw std::runtime_error("LlamaWrapper could not load base model " + config.base_model_path);
        }
        const auto loaded_model = model.getModelInfo();
        const auto loaded_fingerprint = model.getLoadedModelFingerprint();
        if (!loaded_model || loaded_model->path.empty() || loaded_fingerprint.empty()) {
            throw std::runtime_error("Could not identify and fingerprint the loaded base model");
        }
        const auto requested_fingerprint =
            llm::LlamaWrapper::calculateModelChecksum(config.base_model_path);
        if (requested_fingerprint.empty()) {
            throw std::runtime_error("Could not calculate the base model SHA-256 fingerprint");
        }
        if (loaded_fingerprint != requested_fingerprint) {
            throw std::runtime_error(
                "Loaded base model fingerprint does not match the requested base model: " +
                loaded_model->path + " != " + config.base_model_path);
        }
        result.model_fingerprint = loaded_fingerprint;
        result.base_model_sha256 = loaded_fingerprint;

        std::vector<PreparedSample> prepared;
        prepared.reserve(samples.size());
        size_t hidden_size = 0;
        size_t vocabulary_size = 0;
        for (const auto& sample : samples) {
            const std::string prompt = makePrompt(sample);
            if (prompt.empty()) {
                throw std::runtime_error(
                    "Training sample provider returned a sample without instruction or input");
            }
            auto prompt_tokens = model.tokenizeForBridge(prompt, true);
            auto target_tokens = model.tokenizeForBridge(sample.output, false);
            if (prompt_tokens.empty() || target_tokens.empty()) {
                throw std::runtime_error(
                    "Training sample tokenized to an empty prompt or target");
            }
            const size_t max_target = config.max_sequence_length - 1;
            if (target_tokens.size() > max_target) {
                target_tokens.resize(max_target);
            }
            const size_t max_prompt = config.max_sequence_length - target_tokens.size();
            if (prompt_tokens.size() > max_prompt) {
                prompt_tokens.erase(prompt_tokens.begin(), prompt_tokens.end() - static_cast<std::ptrdiff_t>(max_prompt));
            }
            PreparedSample item;
            item.prompt_tokens = std::move(prompt_tokens);
            item.target_tokens = std::move(target_tokens);
            item.weight = static_cast<float>(sample.weight);
            std::vector<int> probe = item.prompt_tokens;
            probe.insert(probe.end(), item.target_tokens.begin(), item.target_tokens.end());
            const auto forward = model.forwardCausalBatchForTraining(probe);
            hidden_size = forward.hidden_size;
            vocabulary_size = forward.vocabulary_size;
            prepared.push_back(std::move(item));
        }
        result.samples_read = prepared.size();
        if (prepared.empty() || hidden_size == 0 || vocabulary_size == 0) {
            throw std::runtime_error("No usable model-tokenized training samples");
        }
        double total_sample_weight = 0.0;
        for (const auto& sample : prepared) {
            total_sample_weight += static_cast<double>(sample.weight);
        }
        if (!std::isfinite(total_sample_weight) || total_sample_weight <= 0.0) {
            throw std::runtime_error("Training sample weights have an invalid total");
        }
        for (auto& sample : prepared) {
            const double relative_weight =
                static_cast<double>(sample.weight) * static_cast<double>(prepared.size()) /
                total_sample_weight;
            const double weighted_learning_rate =
                static_cast<double>(config.learning_rate) * relative_weight;
            if (!std::isfinite(weighted_learning_rate) || weighted_learning_rate <= 0.0 ||
                weighted_learning_rate > std::numeric_limits<float>::max()) {
                throw std::runtime_error(
                    "Training sample weight produces an invalid optimizer learning rate");
            }
            const float learning_rate = static_cast<float>(weighted_learning_rate);
            if (!std::isfinite(learning_rate) || learning_rate <= 0.0f) {
                throw std::runtime_error(
                    "Training sample weight produces an unrepresentable optimizer learning rate");
            }
            sample.learning_rate = learning_rate;
        }

        const size_t shard_count = std::min(config.output_shard_count, vocabulary_size);
        if (config.rank_budget < shard_count) {
            throw std::invalid_argument("AdaLoRA rank budget must provide at least rank one per output shard");
        }
        AdaLoRAAdapter adapter(config.initial_rank, config.alpha, config.rank_budget);
        size_t vocabulary_offset = 0;
        for (size_t shard = 0; shard < shard_count; ++shard) {
            const size_t shard_size = vocabulary_size / shard_count + (shard < vocabulary_size % shard_count ? 1 : 0);
            adapter.addLayer("output_shard_" + std::to_string(shard), hidden_size,
                             shard_size, config.initial_rank, config.alpha);
            vocabulary_offset += shard_size;
        }
        if (vocabulary_offset != vocabulary_size) {
            throw std::runtime_error("AdaLoRA output-shard partition does not cover the model vocabulary");
        }
        if (std::filesystem::exists(config.checkpoint_path)) {
            const auto expected_layout = adapter.getLayerStats();
            if (!AdaLoRAAdapter::isCacheValid(config.checkpoint_path, result.model_fingerprint)) {
                throw std::runtime_error("Existing AdaLoRA checkpoint belongs to a different base model");
            }
            const auto checkpoint_fingerprint = adapter.loadFromFile(config.checkpoint_path);
            if (checkpoint_fingerprint != result.model_fingerprint ||
                !adapter.matchesLayerLayout(expected_layout)) {
                throw std::runtime_error("AdaLoRA checkpoint metadata does not match model or output shards");
            }
        }
        const auto initial_allocation = adapter.reallocateRanks(config.rank_budget);
        if (!initial_allocation.success || initial_allocation.total_active_rank != config.rank_budget) {
            throw std::runtime_error("Could not apply the configured initial AdaLoRA rank budget");
        }

        double weighted_loss_sum = 0.0;
        double weighted_target_tokens = 0.0;
        size_t reallocation_step = 0;
        for (int epoch = 0; epoch < config.epochs; ++epoch) {
            for (const auto& sample : prepared) {
                std::vector<int> tokens = sample.prompt_tokens;
                const size_t target_begin = tokens.size();
                tokens.insert(tokens.end(), sample.target_tokens.begin(), sample.target_tokens.end());
                if (tokens.size() <= target_begin) {
                    throw std::runtime_error("Prepared training sample has no target tokens");
                }
                const auto forward = model.forwardCausalBatchForTraining(tokens);
                const size_t target_rows = tokens.size() - target_begin;
                std::vector<float> features(target_rows * hidden_size);
                std::vector<float> base_logits(target_rows * vocabulary_size);
                std::vector<size_t> targets(target_rows);
                for (size_t row = 0; row < target_rows; ++row) {
                    const size_t source_position = target_begin + row - 1;
                    std::copy_n(forward.hidden_states.data() + source_position * hidden_size,
                                hidden_size, features.data() + row * hidden_size);
                    std::copy_n(forward.logits.data() + source_position * vocabulary_size,
                                vocabulary_size, base_logits.data() + row * vocabulary_size);
                    targets[row] = static_cast<size_t>(tokens[target_begin + row]);
                }
                const auto step = adapter.trainCausalLmBatch(
                    features, base_logits, targets,
                    {}, target_rows, sample.learning_rate, config.max_gradient_norm);
                weighted_loss_sum += static_cast<double>(step.loss) *
                    static_cast<double>(target_rows) * static_cast<double>(sample.weight);
                weighted_target_tokens +=
                    static_cast<double>(target_rows) * static_cast<double>(sample.weight);
                result.target_tokens_trained += target_rows;
                ++result.samples_trained;
                ++result.optimizer_steps;
                if (++reallocation_step % config.reallocate_every_steps == 0) {
                    const auto allocation = adapter.reallocateRanks(config.rank_budget);
                    if (!allocation.success || allocation.total_active_rank != config.rank_budget) {
                        throw std::runtime_error("AdaLoRA rank reallocation did not meet the configured budget");
                    }
                }
            }
            const std::filesystem::path checkpoint_path(config.checkpoint_path);
            if (!checkpoint_path.parent_path().empty()) {
                std::filesystem::create_directories(checkpoint_path.parent_path());
            }
            auto temporary_checkpoint = checkpoint_path;
            temporary_checkpoint += ".tmp";
            adapter.saveToFile(temporary_checkpoint.string(), result.model_fingerprint);
            atomicallyReplaceFile(temporary_checkpoint, checkpoint_path);
        }
        if (result.target_tokens_trained == 0) {
            throw std::runtime_error("No next-token targets were processed");
        }
        if (!std::isfinite(weighted_loss_sum) || !std::isfinite(weighted_target_tokens) ||
            weighted_target_tokens <= 0.0) {
            throw std::runtime_error("Weighted training loss could not be calculated");
        }
        result.mean_loss = static_cast<float>(weighted_loss_sum / weighted_target_tokens);
        if (!std::isfinite(result.mean_loss)) {
            throw std::runtime_error("Weighted training loss is not finite");
        }
        const auto final_allocation = adapter.reallocateRanks(config.rank_budget);
        if (!final_allocation.success || final_allocation.total_active_rank == 0) {
            throw std::runtime_error("Could not finalize the AdaLoRA rank allocation");
        }
        result.final_rank = final_allocation.total_active_rank;
        const auto finalized_ranks = adapter.finalize();
        size_t finalized_rank = 0;
        for (const auto& [layer_name, rank] : finalized_ranks) {
            (void)layer_name;
            if (rank > std::numeric_limits<size_t>::max() - finalized_rank) {
                throw std::runtime_error("Final AdaLoRA rank total overflowed");
            }
            finalized_rank += rank;
        }
        if (finalized_rank != result.final_rank) {
            throw std::runtime_error("AdaLoRA finalization changed the allocated rank budget");
        }
        const double export_alpha_value =
            static_cast<double>(config.alpha) * static_cast<double>(result.final_rank) /
            (static_cast<double>(config.initial_rank) + 1.0e-5);
        if (!std::isfinite(export_alpha_value) || export_alpha_value <= 0.0 ||
            export_alpha_value > std::numeric_limits<float>::max()) {
            throw std::runtime_error("AdaLoRA GGUF export alpha is outside the supported range");
        }
        const float export_alpha = static_cast<float>(export_alpha_value);
        if (!std::isfinite(export_alpha) || export_alpha <= 0.0f) {
            throw std::runtime_error("AdaLoRA GGUF export alpha is not representable");
        }
        const auto exported_layers = adapter.exportToLoRA(export_alpha);
        writeAdapterGGUF(exported_layers, config, hidden_size, vocabulary_size,
                         export_alpha, result.model_fingerprint, training_source);
        result.artifact_sha256 = utils::calculateSHA256(config.adapter_output_path);
        std::error_code artifact_size_error;
        const auto artifact_size =
            std::filesystem::file_size(config.adapter_output_path, artifact_size_error);
        if (artifact_size_error || result.artifact_sha256.empty() ||
            artifact_size > std::numeric_limits<std::uint64_t>::max()) {
            throw std::runtime_error(
                "AdaLoRA adapter export identity could not be measured");
        }
        result.artifact_bytes = static_cast<std::uint64_t>(artifact_size);
        result.success = true;
    } catch (const std::exception& exception) {
        result.error_message = exception.what();
    }
    return result;
}

} // namespace

AdaLoRATrainingResult AdaLoRATrainingPipeline::train(
    llm::TrainingDataIterator& data_iterator,
    llm::LlamaWrapper& model,
    const AdaLoRATrainingConfig& config) {
    AqlTrainingSampleProvider provider(data_iterator, config);
    return trainFromProvider(provider, model, config);
}

AdaLoRATrainingResult AdaLoRATrainingPipeline::trainFromProvider(
    ITrainingSampleProvider& provider,
    llm::LlamaWrapper& model,
    const AdaLoRATrainingConfig& config) {
    AdaLoRATrainingResult result;
    result.adapter_id = config.adapter_id;
    result.adapter_path = config.adapter_output_path;
    result.base_model_path = config.base_model_path;
    result.base_model_id =
        std::filesystem::path(config.base_model_path).stem().string();
    result.model_architecture = config.model_architecture;
    std::vector<TrainingSampleRecord> samples;
    try {
        validateTrainingConfig(config);
        provider.initialize(config.max_samples, config.provider_batch_size);
        size_t total_sample_bytes = 0;
        while (provider.hasNext() && samples.size() < config.max_samples) {
            auto batch = provider.nextBatch();
            if (batch.empty()) {
                if (!provider.hasNext()) {
                    break;
                }
                throw std::runtime_error(
                    "Training sample provider returned an empty batch while reporting more samples");
            }
            for (auto& sample : batch) {
                if (samples.size() == config.max_samples) {
                    break;
                }
                if (sample.output.empty()) {
                    throw std::runtime_error("Training sample provider returned an empty target");
                }
                const float training_weight = static_cast<float>(sample.weight);
                if (!std::isfinite(sample.weight) || sample.weight <= 0.0 ||
                    !std::isfinite(training_weight) || training_weight <= 0.0f) {
                    throw std::runtime_error("Training sample provider returned an invalid sample weight");
                }
                if (makePrompt(sample).empty()) {
                    throw std::runtime_error(
                        "Training sample provider returned a sample without instruction or input");
                }
                const size_t sample_limit = std::min(config.max_sample_bytes,
                    config.max_training_data_bytes - total_sample_bytes);
                size_t sample_bytes = 0;
                const auto add_bytes = [&sample_bytes, sample_limit](size_t value) {
                    if (value > sample_limit - sample_bytes) {
                        throw std::runtime_error("Training sample byte limit exceeded");
                    }
                    sample_bytes += value;
                };
                add_bytes(sample.sample_id.size());
                add_bytes(sample.source_uri.size());
                add_bytes(sample.instruction.size());
                add_bytes(sample.input.size());
                add_bytes(sample.output.size());
                total_sample_bytes += sample_bytes;
                samples.push_back(std::move(sample));
            }
        }
        result.samples_read = samples.size();
        if (samples.empty()) {
            throw std::runtime_error("Training sample provider returned no usable samples");
        }
        return trainPreparedSamples(std::move(samples), model, config, provider.sourceName());
    } catch (const std::exception& exception) {
        result.samples_read = samples.size();
        result.error_message = exception.what();
    }
    return result;
}

AdaLoRATrainingResult AdaLoRATrainingPipeline::trainFromDocsDatabase(
    const std::string& docs_db_path,
    llm::LlamaWrapper& model,
    const AdaLoRATrainingConfig& config) {
    DocsDbTrainingSampleProvider provider({docs_db_path});
    return trainFromProvider(provider, model, config);
}

} // namespace themis::training
