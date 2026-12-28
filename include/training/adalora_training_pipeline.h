/**
 * @file adalora_training_pipeline.h
 * @brief Native AdaLoRA fine-tuning from ThemisDB AQL samples into llama.cpp GGUF adapters.
 */
#pragma once

#include "training/training_sample_provider.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace themis::llm {
class LlamaWrapper;
class TrainingDataIterator;
}

namespace themis::training {

struct AdaLoRATrainingConfig {
    std::string adapter_id;
    std::string base_model_path;
    std::string aql_query;
    std::string adapter_output_path;
    std::string checkpoint_path;
    std::string model_architecture = "llama";
    size_t max_samples = 1024;
    size_t max_sample_bytes = 256 * 1024;
    size_t max_training_data_bytes = 64 * 1024 * 1024;
    size_t max_sequence_length = 512;
    size_t output_shard_count = 16;
    size_t initial_rank = 4;
    size_t rank_budget = 32;
    size_t reallocate_every_steps = 8;
    size_t provider_batch_size = 16; ///< Maximum records per provider batch; must be positive.
    int epochs = 1;
    float alpha = 8.0f;
    float learning_rate = 1e-4f;
    float max_gradient_norm = 1.0f;
};

struct AdaLoRATrainingResult {
    enum class SignatureState {
        UNSIGNED,
        SIGNED,
        INVALID
    };

    enum class AdmissionState {
        NOT_REQUESTED,
        PENDING,
        APPROVED,
        REJECTED
    };

    bool success = false;
    std::string error_message;
    std::string adapter_id;
    std::string adapter_path;
    std::string artifact_sha256;
    std::uint64_t artifact_bytes = 0;
    std::string base_model_path;
    std::string base_model_id;
    std::string base_model_sha256;
    std::string model_architecture = "llama";
    std::string format = "GGUF";
    SignatureState signature_state = SignatureState::UNSIGNED;
    AdmissionState admission_state = AdmissionState::NOT_REQUESTED;
    size_t samples_read = 0;
    size_t samples_trained = 0;
    size_t target_tokens_trained = 0;
    size_t optimizer_steps = 0;
    size_t final_rank = 0;
    float mean_loss = 0.0f;
    std::string model_fingerprint; ///< Legacy alias of base_model_sha256.
};

/**
 * @brief Trains adaptive-rank LoRA factors from validated ThemisDB AQL samples.
 *
 * The frozen llama.cpp base model supplies final hidden states and base logits;
 * AdaLoRA applies exact next-token cross-entropy gradients to a block-sharded
 * `output.weight` adapter. The pipeline writes a GGUF output artifact only; it
 * does not admit, distribute, promote, load, or activate that artifact for
 * serving. Callers must use the authorized admission and publication path.
 */
class AdaLoRATrainingPipeline final {
public:
    /**
     * @brief Run one bounded training job.
     * @param data_iterator Open, configured iterator whose QueryEngine outlives the call.
     * @param model Dedicated LlamaWrapper; its loaded base-model SHA-256 must match
     *        the configured GGUF file, or this call fails before training/checkpoint reuse.
     * @param config Model, AQL, rank, optimizer, checkpoint, and output settings.
     * @return Counts, measured loss, fingerprint, and adapter path; failures are fail-closed.
     * @throws std::invalid_argument if required configuration or query is invalid.
     * @note Do not share @p model with concurrent inference during training; the wrapper
     *       serializes its context. A successful result is not a serving activation.
     */
    [[nodiscard]] static AdaLoRATrainingResult train(
        llm::TrainingDataIterator& data_iterator,
        llm::LlamaWrapper& model,
        const AdaLoRATrainingConfig& config);

    /**
     * @brief Consume normalized batches from an injected source and train one adapter.
    * @param provider Source-specific provider; initialized by this call and not used concurrently.
     * @param model Dedicated LlamaWrapper; its loaded base-model SHA-256 must match
     *        the configured GGUF file, or this call fails before training/checkpoint reuse.
     * @param config Model, rank, optimizer, checkpoint, and output settings.
     * @return Training result; provider, model, checkpoint, and export failures are explicit.
     * @throws std::bad_alloc if bounded sample or model buffers cannot be allocated.
     * @note The caller remains responsible for authorizing the provider's source before use.
     *       Sample weights are normalized across the accepted records and scale each
     *       optimizer step relative to the mean sample weight; loss is token-weighted.
     *       A successful result is an artifact only; this method neither loads it
     *       into the serving model nor authorizes publication.
     */
    [[nodiscard]] static AdaLoRATrainingResult trainFromProvider(
        ITrainingSampleProvider& provider,
        llm::LlamaWrapper& model,
        const AdaLoRATrainingConfig& config);

    /**
     * @brief Train an AdaLoRA adapter directly from a generated documentation RocksDB.
     * @param docs_db_path Path to the docs.db RocksDB directory produced by the
     *        repository documentation importer.
     * @param model Dedicated LlamaWrapper; its loaded base-model SHA-256 must match
     *        the configured GGUF file, or this call fails before training/checkpoint reuse.
     * @param config Model, rank, optimizer, checkpoint, and output settings; aql_query
     *        is not used by this source path.
     * @return Counts, measured loss, fingerprint, and adapter path; malformed or empty
     *         databases and invalid model paths fail closed.
     * @throws std::invalid_argument if the path or training configuration is invalid.
     * @note The database is opened read-only. Complete `chunk_` records are preferred;
     *       older databases fall back to `doc_` records containing a text preview.
     *       The caller must ensure the documentation database is authorized for training.
     *       Success exports an artifact but does not load or activate it for serving.
     *       This method is synchronous; schedule it outside latency-sensitive request threads.
     */
    [[nodiscard]] static AdaLoRATrainingResult trainFromDocsDatabase(
        const std::string& docs_db_path,
        llm::LlamaWrapper& model,
        const AdaLoRATrainingConfig& config);
};

} // namespace themis::training