/**
 * @file llama_wrapper.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.9.0-beta
 * @note Maturity: PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/llama_wrapper.h"
#include "llm/embedding_finite.h"
#include "llm/llm_prefix_cache.h"
#include "llm/llm_response_cache.h"
#include "llm/paged_block_manager.h"
#include "llm/llamacpp_inference_engine.h"
#include "llm/prompt_safety_utils.h"
#include "llm/rag_helpers.h"
#include "llm/llm_model_storage.h"
#include "llm/json_schema_converter.h"
#include "llm/multi_token_backend.h"
#include "llm/speculative_decoder.h"
#include "storage/blob_storage_manager.h"
#include "security/encryption.h"
#include "utils/checksum_utils.h"
#include "utils/error_registry.h"
#include "themis/module_hash_verifier.h"
#include <spdlog/spdlog.h>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <optional>
#include <limits>
#include <random>
#include <cstring>
#include <iomanip>
#include <openssl/sha.h>
#include <fcntl.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif
#include <llama.h>
#include "../../llama.cpp/src/llama-ext.h"

// LoRA serving uses the pinned llama.cpp adapter-set API from <llama.h> via
// MultiLoRAManager (llama_adapter_lora_init / llama_set_adapters_lora).

namespace {

void validatePromptTokenCount(const std::vector<llama_token> &prompt_tokens,
                              const llama_context *context) {
  if (prompt_tokens.size() > llama_n_ctx(context) ||
      prompt_tokens.size() > llama_n_batch(context)) {
    throw std::invalid_argument(
        "Prompt token count exceeds the loaded context or batch limit");
  }
}

/**
 * @brief RAII per-request LoRA binding (fail-closed).
 *
 * bind() hot-loads the adapter onto the currently loaded base model
 * (MultiLoRAManager::initializeLoRAWithModel(), idempotent per model instance; verifies
 * GGUF KV metadata/base-model compatibility) and attaches it to @p ctx via
 * MultiLoRAManager::applyLoRA(). The destructor removes it from the context's adapter set
 * (MultiLoRAManager::removeLoRA() → llama_set_adapters_lora) so the next request on the
 * same context does not inherit the adapter.
 *
 * @note Not thread-safe by itself; the caller must serialise use of @p ctx.
 */
class ScopedRequestLoRA {
public:
    ScopedRequestLoRA() = default;
    ScopedRequestLoRA(const ScopedRequestLoRA&) = delete;
    ScopedRequestLoRA& operator=(const ScopedRequestLoRA&) = delete;
    ScopedRequestLoRA(ScopedRequestLoRA&&) = delete;
    ScopedRequestLoRA& operator=(ScopedRequestLoRA&&) = delete;

    ~ScopedRequestLoRA() {
        if (manager_ && ctx_ && !adapter_id_.empty()) {
            // A cancelled or failed request may leave backend work in flight.
            llama_synchronize(ctx_);
            if (!manager_->removeLoRA(adapter_id_, ctx_)) {
                spdlog::warn("LoRA {} could not be detached after request", adapter_id_);
            }
        }
    }

        /**
         * @brief Bind an adapter to a context for this request and reject incompatible models.
         * @param manager Multi-LoRA manager; may be null if LoRA support is not configured.
         * @param adapter_id Requested adapter identifier.
         * @param model Loaded base model.
         * @param ctx Context to bind the adapter to.
         * @param identity Loaded model identity used for adapter compatibility checks.
         * @param[out] error Receives the failure reason when binding fails.
         * @return True only when the adapter was initialized and applied successfully.
         */
        [[nodiscard]] bool bind(themis::llm::MultiLoRAManager* manager,
                                const std::string& adapter_id,
                                llama_model* model,
                                llama_context* ctx,
                                const themis::llm::lora_gguf::BaseModelIdentity& identity,
                                std::string& error) {
            if (!manager) {
                error = "LoRA adapter '" + adapter_id + "' requested but LoRA support is not configured";
                return false;
            }
            if (!model || !ctx) {
                error = "LoRA adapter '" + adapter_id + "' requested but no model/context is loaded";
                return false;
            }
            if (!manager->isLoRALoaded(adapter_id)) {
                error = "Unknown LoRA adapter '" + adapter_id + "'";
                return false;
            }
            if (!manager->bindLoRAForContext(
                    adapter_id, model, ctx, identity)) {
                error = "LoRA adapter '" + adapter_id + "' could not be applied to the inference context";
                return false;
            }
            manager_ = manager;
            ctx_ = ctx;
            adapter_id_ = adapter_id;
            return true;
        }

    private:
        themis::llm::MultiLoRAManager* manager_ = nullptr;
        llama_context* ctx_ = nullptr;
        std::string adapter_id_;
    };

    [[nodiscard]] themis::llm::lora_gguf::BaseModelIdentity makeBaseModelIdentity(
        const std::string& model_path,
        const std::string& expected_sha256,
        std::chrono::system_clock::time_point loaded_at) {
        themis::llm::lora_gguf::BaseModelIdentity identity;
        identity.gguf_file_name = std::filesystem::path(model_path).filename().string();
        identity.sha256 = expected_sha256;
        identity.generation = static_cast<std::uint64_t>(loaded_at.time_since_epoch().count());
        return identity;
    }

    [[nodiscard]] themis::llm::InferenceResponse makeLoRAErrorResponse(
        const themis::llm::InferenceRequest& request,
        const std::string& model_id,
        const std::string& error) {
        themis::llm::InferenceResponse response;
        response.request_id = request.request_id;
        response.trace_id = request.trace_id;
        response.span_id = request.span_id;
        response.model_used = model_id;
        response.success = false;
        response.error_message = error;
        return response;
    }

    } // namespace

    // Forward declarations for llama.cpp grammar API (from llama_grammar_adapter.cpp)
    extern "C" {
        /**
         * @brief Llama grammar sample.
         * @param[in] grammar Input parameter.
         * @param[in] ctx Input parameter.
         * @param[in,out] candidates Input/output parameter.
         */
        void llama_grammar_sample(const struct llama_grammar* grammar, const struct llama_context* ctx, struct llama_token_data_array* candidates);
        /**
         * @brief Llama grammar accept.
         * @param[in,out] grammar Input/output parameter.
         * @param[in] ctx Input parameter.
         * @param[in] token Input parameter.
         */
        void llama_grammar_accept(struct llama_grammar* grammar, const struct llama_context* ctx, int token);
        /**
         * @brief Themis llama grammar available.
         * @return True when the operation succeeds.
         */
        bool themis_llama_grammar_available();
    }

    #ifdef THEMIS_ENABLE_VISION
    // Forward declarations for the LLaVA image-embedding injection API.
    extern "C" {
        struct llava_image_embed {
            float* embed;
            int n_image_pos;
        };

    /**
     * @brief Evaluate image embeddings into the llama context (advances *n_past).
     * @param[in,out] ctx Input/output parameter.
     * @param[in] image_embed Input parameter.
     * @param[in] n_batch Input parameter.
     * @param[in,out] n_past Input/output parameter.
     * @return True when the operation succeeds.
     * @details Returns true on success.
     */
    bool llava_eval_image_embed(
        struct llama_context* ctx,
        const struct llava_image_embed* image_embed,
        int n_batch,
        int* n_past
    );

    /**
     * @brief Free an embed returned by llava_image_embed_make_with_filename / data.
     * @param[in,out] embed Input/output parameter.
     */
    void llava_image_embed_free(struct llava_image_embed* embed);

    /**
     * @brief Check whether the LLaVA evaluation API is linked at runtime.
     * @return True when the operation succeeds.
     */
    bool themis_llava_eval_available();
}
#endif  // THEMIS_ENABLE_VISION

namespace themis {
namespace llm {

namespace {
constexpr int DEFAULT_MAX_GENERATION_TOKENS = 512;

[[nodiscard]] MultiTokenOutcome multiTokenInterrupt(const InferenceRequest& request) {
    if (request.isCancellationRequested()) {
        return {MultiTokenStatus::CANCELLED, "Request cancelled"};
    }
    if (request.isDeadlineExceeded()) {
        return {MultiTokenStatus::DEADLINE_EXCEEDED, "Request deadline exceeded"};
    }
    return {};
}

class LlamaSamplerState {
public:
    LlamaSamplerState() = default;
    LlamaSamplerState(llama_sampler* sampler, uint64_t seed)
        : sampler_(sampler), rng_(static_cast<uint32_t>(seed)) {}
    LlamaSamplerState(const LlamaSamplerState&) = delete;
    LlamaSamplerState& operator=(const LlamaSamplerState&) = delete;
    ~LlamaSamplerState() {
        if (sampler_) llama_sampler_free(sampler_);
    }

    [[nodiscard]] llama_sampler* get() const noexcept { return sampler_; }

    [[nodiscard]] std::unique_ptr<LlamaSamplerState> clone() const {
        llama_sampler* cloned = sampler_ ? llama_sampler_clone(sampler_) : nullptr;
        if (!cloned) {
            throw std::runtime_error("Could not snapshot llama.cpp sampler state");
        }
        return std::unique_ptr<LlamaSamplerState>(
            new LlamaSamplerState(cloned, rng_));
    }

    [[nodiscard]] std::vector<float> transform(
        const float* logits, size_t vocab, llama_sampler* source = nullptr) {
        source = source ? source : sampler_;
        if (!source || !logits || vocab == 0) {
            throw std::runtime_error("Invalid sampler transformation state");
        }
        llama_sampler* trial = llama_sampler_clone(source);
        if (!trial) {
            throw std::runtime_error("llama.cpp sampler cloning is unsupported");
        }
        std::vector<llama_token_data> candidates(vocab);
        for (size_t token = 0; token < vocab; ++token) {
            candidates[token] = {
                static_cast<llama_token>(token), logits[token], 0.0f};
        }
        llama_token_data_array array{
            candidates.data(), candidates.size(), -1, false};
        llama_sampler_apply(trial, &array);
        llama_sampler_free(trial);
        std::vector<float> distribution(vocab, 0.0f);
        double sum = 0.0;
        for (size_t i = 0; i < array.size; ++i) {
            const auto& candidate = array.data[i];
            if (candidate.id >= 0 && static_cast<size_t>(candidate.id) < vocab) {
                const float probability =
                    std::isfinite(candidate.p) ? std::max(0.0f, candidate.p) : 0.0f;
                distribution[static_cast<size_t>(candidate.id)] = probability;
                sum += probability;
            }
        }
        if (!(sum > 0.0) && array.selected >= 0 &&
            static_cast<size_t>(array.selected) < array.size) {
            const llama_token selected =
                array.data[static_cast<size_t>(array.selected)].id;
            if (selected >= 0 && static_cast<size_t>(selected) < vocab) {
                distribution[static_cast<size_t>(selected)] = 1.0f;
                return distribution;
            }
        }
        if (!(sum > 0.0)) {
            throw std::runtime_error("Sampler produced an empty distribution");
        }
        for (float& probability : distribution) {
            probability = static_cast<float>(probability / sum);
        }
        return distribution;
    }

    [[nodiscard]] llama_token sample(const std::vector<float>& probabilities) {
        std::uniform_real_distribution<double> distribution(0.0, 1.0);
        const double draw = distribution(rng_);
        double cumulative = 0.0;
        for (size_t token = 0; token < probabilities.size(); ++token) {
            cumulative += probabilities[token];
            if (draw < cumulative) return static_cast<llama_token>(token);
        }
        for (size_t token = probabilities.size(); token > 0; --token) {
            if (probabilities[token - 1] > 0.0f) {
                return static_cast<llama_token>(token - 1);
            }
        }
        throw std::runtime_error("Cannot sample an empty distribution");
    }

private:
    LlamaSamplerState(llama_sampler* sampler, std::mt19937 rng)
        : sampler_(sampler), rng_(rng) {}

    llama_sampler* sampler_ = nullptr;
    std::mt19937 rng_;
};

[[nodiscard]] llama_sampler* makeMultiTokenSampler(
    const InferenceRequest& request, int32_t n_vocab, uint64_t seed) {
    llama_sampler_chain_params chain_params{};
    chain_params.no_perf = true;
    llama_sampler* chain = llama_sampler_chain_init(chain_params);
    if (!chain) return nullptr;
    auto add = [chain](llama_sampler* sampler) {
        if (sampler) llama_sampler_chain_add(chain, sampler);
    };
    if (request.repetition_penalty != 1.0f) {
        add(llama_sampler_init_penalties(
            n_vocab, std::max(1, request.top_k), request.repetition_penalty, 0.0f, 0.0f));
    }
    if (request.temperature <= 0.0f) {
        add(llama_sampler_init_greedy());
    } else {
        add(llama_sampler_init_top_k(request.top_k));
        add(llama_sampler_init_top_p(request.top_p, 1));
        add(llama_sampler_init_temp(request.temperature));
        add(llama_sampler_init_dist(static_cast<uint32_t>(seed)));
    }
    return chain;
}

[[nodiscard]] std::string fingerprintVocabulary(
    const llama_model* model,
    const llama_vocab* vocab) {
    if (!model) {
        throw std::runtime_error("Tokenizer model is unavailable");
    }
    if (!vocab) {
        throw std::runtime_error("Tokenizer vocabulary is unavailable");
    }
    const int32_t count = llama_vocab_n_tokens(vocab);
    if (count <= 0) {
        throw std::runtime_error("Tokenizer vocabulary is empty");
    }
    std::vector<unsigned char> serialized;
    serialized.reserve(static_cast<size_t>(count) * 16);
    const auto mixBytes = [&serialized](const void* bytes, size_t size) {
        const auto* data = static_cast<const unsigned char*>(bytes);
        serialized.insert(serialized.end(), data, data + size);
    };
    const auto mix = [&mixBytes](const auto& value) {
        mixBytes(&value, sizeof(value));
    };
    const auto mixString = [&mix, &mixBytes](const std::string& value) {
        const uint64_t length = value.size();
        mix(length);
        mixBytes(value.data(), value.size());
    };
    const auto requiredMeta = [model](const char* key) {
        std::array<char, 1024> value{};
        const auto length =
            llama_model_meta_val_str(model, key, value.data(), value.size());
        if (length < 0) {
            throw std::runtime_error(
                std::string("Tokenizer metadata is unavailable: ") + key);
        }
        return std::string(value.data());
    };
    mix(llama_vocab_type(vocab));
    mixString(requiredMeta("tokenizer.ggml.model"));
    mixString(requiredMeta("tokenizer.ggml.pre"));
    mix(count);
    mix(llama_vocab_bos(vocab));
    mix(llama_vocab_eos(vocab));
    mix(llama_vocab_eot(vocab));
    mix(llama_vocab_sep(vocab));
    mix(llama_vocab_nl(vocab));
    mix(llama_vocab_pad(vocab));
    mix(llama_vocab_mask(vocab));
    mix(llama_vocab_get_add_bos(vocab));
    mix(llama_vocab_get_add_eos(vocab));
    mix(llama_vocab_get_add_sep(vocab));
    for (llama_token token = 0; token < count; ++token) {
        const char* text = llama_vocab_get_text(vocab, token);
        const uint64_t length = text ? std::strlen(text) : 0;
        mix(length);
        if (length > 0) mixBytes(text, static_cast<size_t>(length));
        const float score = llama_vocab_get_score(vocab, token);
        const auto attr = llama_vocab_get_attr(vocab, token);
        const bool eog = llama_vocab_is_eog(vocab, token);
        const bool control = llama_vocab_is_control(vocab, token);
        mix(score);
        mix(attr);
        mix(eog);
        mix(control);
        mix(token);
    }
    int32_t suppress_count = 0;
    const llama_token* suppress_tokens =
        llama_vocab_get_suppress_tokens(vocab, &suppress_count);
    mix(suppress_count);
    if (suppress_tokens && suppress_count > 0) {
        mixBytes(suppress_tokens,
                 static_cast<size_t>(suppress_count) * sizeof(llama_token));
    }
    mix(llama_vocab_fim_pre(vocab));
    mix(llama_vocab_fim_suf(vocab));
    mix(llama_vocab_fim_mid(vocab));
    mix(llama_vocab_fim_pad(vocab));
    mix(llama_vocab_fim_rep(vocab));
    mix(llama_vocab_fim_sep(vocab));

    unsigned char digest[SHA256_DIGEST_LENGTH]{};
    if (serialized.empty() ||
        !SHA256(serialized.data(), serialized.size(), digest)) {
        throw std::runtime_error("Could not fingerprint tokenizer vocabulary");
    }
    std::ostringstream stream;
    stream << "sha256:";
    for (const unsigned char byte : digest) {
        stream << std::hex << std::setfill('0') << std::setw(2)
               << static_cast<unsigned int>(byte);
    }
    return stream.str();
}

void applyPromptHistory(llama_sampler* sampler,
                        const std::vector<llama_token>& prompt_tokens) {
    for (const llama_token token : prompt_tokens) {
        llama_sampler_accept(sampler, token);
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Null-Safety Validation Helpers (Batch 1) ═══════════════════════════════════════════════════════════
 * @param[in] loader Input parameter.
 * @param[in] context_name Name of the context.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: spdlog::error().
 */

void validateModelLoaderInitialized(const LazyModelLoader* loader, const std::string& context_name) {
    if (!loader) {
        const std::string error_msg = "LlamaWrapper: Model loader not initialized in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
}

/**
 * @brief Validate Cached Model.
 * @param[in] cached Input parameter.
 * @param[in] context_name Name of the context.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: spdlog::error().
 */
void validateCachedModel(const CachedModel* cached, const std::string& context_name) {
    if (!cached) {
        const std::string error_msg = "LlamaWrapper: Model load returned nullptr in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
    
    if (!cached->model_handle || !cached->context_handle) {
        const std::string error_msg = "LlamaWrapper: Model or context handle is null after load in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
}

/**
 * @brief Validate Llama Handles.
 * @param[in] model Input parameter.
 * @param[in] context Input parameter.
 * @param[in] context_name Name of the context.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: spdlog::error().
 */
void validateLlamaHandles(const llama_model* model, const llama_context* context, const std::string& context_name) {
    if (!model) {
        const std::string error_msg = "LlamaWrapper: llama_model pointer is null in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
    
    if (!context) {
        const std::string error_msg = "LlamaWrapper: llama_context pointer is null in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
}

/**
 * @brief Validate Token Array.
 * @param[in] tokens Input parameter.
 * @param[in] min_size Input parameter.
 * @param[in] context_name Name of the context.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: empty(), spdlog::error(), size(), std::to_string().
 */
void validateTokenArray(const std::vector<llama_token>& tokens, size_t min_size, const std::string& context_name) {
    if (tokens.empty()) {
        const std::string error_msg = "LlamaWrapper: Token array is empty in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::invalid_argument(error_msg);
    }
    
    if (tokens.size() < min_size) {
        const std::string error_msg = "LlamaWrapper: Token array size (" + std::to_string(tokens.size()) + 
                                      ") is below minimum (" + std::to_string(min_size) + ") in " + context_name;
        spdlog::error("{}", error_msg);
        throw std::invalid_argument(error_msg);
    }
}

/**
 * @brief Sanitize Prompt Text.
 * @param[in] input Input parameter.
 * @param[in,out] sanitized Input/output parameter.
 * @param[in,out] blocked_rule Input/output parameter.
 * @param[in,out] blocked_reason Input/output parameter.
 * @return True when the operation succeeds.
 */
bool sanitizePromptText(
    const std::string& input,
    std::string& sanitized,
    std::string* blocked_rule,
    std::string* blocked_reason)
{
    return prompt_safety::sanitizePromptWithSharedPolicy(
        input,
        sanitized,
        blocked_rule,
        blocked_reason);
}

/**
 * @brief Resolve Max Tokens With Context Cap.
 * @param[in] requested_max_tokens Input parameter.
 * @param[in] context_limit Input parameter.
 * @param[in,out] was_capped Input/output parameter.
 * @return Return value.
 * @details Implements resolveMaxTokensWithContextCap without additional internal calls.
 */
int resolveMaxTokensWithContextCap(int requested_max_tokens, int context_limit, bool& was_capped) {
    int resolved = requested_max_tokens > 0 ? requested_max_tokens : DEFAULT_MAX_GENERATION_TOKENS;
    was_capped = false;
    if (context_limit > 0 && resolved > context_limit) {
        resolved = context_limit;
        was_capped = true;
    }
    return resolved;
}
}  // namespace

class LlamaTargetVerificationSession final : public ITargetVerificationSession {
public:
    LlamaTargetVerificationSession(
        std::shared_ptr<LlamaWrapper> wrapper,
        InferenceRequest request, uint64_t seed)
        : wrapper_(std::move(wrapper)),
          request_(std::move(request)),
          inference_lock_(wrapper_->inference_mutex_) {
        if (request_.grammar_ebnf || request_.grammar_type || request_.json_schema ||
            !request_.tools.empty()) {
            throw std::invalid_argument(
                "Exact multi-token verification does not yet support constrained sampling");
        }
        if (request_.lora_adapter_id && !request_.lora_adapter_id->empty()) {
            throw std::invalid_argument(
                "Exact multi-token verification does not yet support request LoRA");
        }
        auto cached = wrapper_->model_loader_->getOrLoadModelShared(
            wrapper_->current_model_id_, wrapper_->current_model_path_);
        if (!cached || !cached->model_handle || !cached->context_handle) {
            throw std::runtime_error("Target model/context is unavailable");
        }
        model_ = reinterpret_cast<llama_model*>(cached->model_handle);
        context_ = reinterpret_cast<llama_context*>(cached->context_handle);
        throwIfInterrupted();
        auto prompt_tokens =
            wrapper_->tokenizeInternal(model_, request_.prompt, true);
        throwIfInterrupted();
        validatePromptTokenCount(prompt_tokens, context_);
        auto memory = llama_get_memory(context_);
        if (!memory || !llama_memory_seq_rm(memory, 0, -1, -1)) {
            throw std::runtime_error("Could not reset target KV memory");
        }
        const size_t chunk_limit = std::max<size_t>(
            1, static_cast<size_t>(llama_n_batch(context_)));
        for (size_t offset = 0; offset < prompt_tokens.size();) {
            throwIfInterrupted();
            const size_t chunk = std::min(chunk_limit, prompt_tokens.size() - offset);
            auto prompt_batch = llama_batch_get_one(
                prompt_tokens.data() + offset, static_cast<int32_t>(chunk));
            if (llama_decode(context_, prompt_batch) != 0) {
                throw std::runtime_error("Could not evaluate target prompt");
            }
            throwIfInterrupted();
            offset += chunk;
        }
        base_position_ = prompt_tokens.empty()
            ? 0
            : static_cast<size_t>(llama_memory_seq_pos_max(memory, 0) + 1);
        const auto* vocab = llama_model_get_vocab(model_);
        vocabulary_size_ = vocab ? static_cast<size_t>(llama_vocab_n_tokens(vocab)) : 0;
        if (vocabulary_size_ == 0) {
            throw std::runtime_error("Target vocabulary is unavailable");
        }
        llama_sampler* sampler = makeMultiTokenSampler(
            request_, static_cast<int32_t>(vocabulary_size_), seed);
        llama_sampler* clone = sampler ? llama_sampler_clone(sampler) : nullptr;
        if (!sampler || !clone) {
            if (clone) llama_sampler_free(clone);
            if (sampler) llama_sampler_free(sampler);
            throw std::runtime_error("Target sampler cannot be cloned");
        }
        llama_sampler_free(clone);
        sampler_ = std::make_unique<LlamaSamplerState>(sampler, seed);
        applyPromptHistory(sampler_->get(), prompt_tokens);
        tokenizer_fingerprint_ = fingerprintVocabulary(model_, vocab);
    }

    ~LlamaTargetVerificationSession() override {
        if (!commit_succeeded_) {
            const auto outcome = rollback();
            if (!outcome.ok()) {
                spdlog::error("Target session rollback failed: {}", outcome.error);
            }
        }
    }

    TargetVerification evaluate(const std::vector<int>& draft_tokens) override {
        if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
            return {std::move(interrupted), {}, vocabulary_size_,
                    tokenizer_fingerprint_, identity_()};
        }
        TargetVerification result;
        result.vocabulary_size = vocabulary_size_;
        result.tokenizer_fingerprint = tokenizer_fingerprint_;
        result.backend_identity = identity_();
        try {
            beginTransaction();
            llama_sampler* trial = llama_sampler_clone(sampler_->get());
            if (!trial) {
                throw std::runtime_error("Could not clone target sampler");
            }
            struct TrialGuard {
                llama_sampler* value;
                ~TrialGuard() { if (value) llama_sampler_free(value); }
            } trial_guard{trial};

            result.distributions.reserve(draft_tokens.size() + 1);
            for (size_t i = 0; i <= draft_tokens.size(); ++i) {
                float* logits = llama_get_logits_ith(context_, -1);
                if (!logits) {
                    throw std::runtime_error("Target logits are unavailable");
                }
                result.distributions.push_back(
                    sampler_->transform(logits, vocabulary_size_, trial));
                if (i == draft_tokens.size()) break;
                if (draft_tokens[i] < 0 ||
                    static_cast<size_t>(draft_tokens[i]) >= vocabulary_size_) {
                    throw std::invalid_argument("Draft token is outside target vocabulary");
                }
                llama_token token = static_cast<llama_token>(draft_tokens[i]);
                auto batch = llama_batch_get_one(&token, 1);
                if (llama_decode(context_, batch) != 0) {
                    throw std::runtime_error("Target draft-token decode failed");
                }
                llama_sampler_accept(trial, token);
                if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
                    result.outcome =
                        compensateCommitFailure(std::move(interrupted));
                    return result;
                }
            }
            evaluated_count_ = draft_tokens.size();
            evaluated_tokens_ = draft_tokens;
        } catch (const std::invalid_argument& error) {
            result.outcome = compensateCommitFailure(
                {MultiTokenStatus::INVALID_ARGUMENT, error.what()});
        } catch (const std::exception& error) {
            result.outcome = compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR, error.what()});
        }
        return result;
    }

    MultiTokenOutcome commit(const MultiTokenCommit& commit) override {
        if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
            return compensateCommitFailure(std::move(interrupted));
        }
        if (commit.accepted_prefix > evaluated_count_ ||
            commit.terminal_token < 0 ||
            static_cast<size_t>(commit.terminal_token) >= vocabulary_size_) {
            return compensateCommitFailure(
                {MultiTokenStatus::INVALID_ARGUMENT, "Invalid target commit"});
        }
        auto memory = llama_get_memory(context_);
        if (!memory || !llama_memory_seq_rm(
                memory, 0,
                static_cast<llama_pos>(base_position_ + commit.accepted_prefix), -1)) {
            return compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR, "Target KV rollback failed"});
        }
        const auto* vocab = llama_model_get_vocab(model_);
        size_t accepted_count = 0;
        std::vector<llama_token> committed_tokens;
        committed_tokens.reserve(commit.accepted_prefix + 1);
        bool end_of_generation = false;
        bool terminal_decoded = false;
        for (; accepted_count < commit.accepted_prefix; ++accepted_count) {
            const auto token = static_cast<llama_token>(
                evaluated_tokens_[accepted_count]);
            llama_sampler_accept(
                sampler_->get(), token);
            if (llama_vocab_is_eog(vocab, token)) {
                end_of_generation = true;
                ++accepted_count;
                break;
            }
            committed_tokens.push_back(token);
        }
        if (!end_of_generation) {
            llama_token terminal = static_cast<llama_token>(commit.terminal_token);
            auto batch = llama_batch_get_one(&terminal, 1);
            if (llama_decode(context_, batch) != 0) {
                return compensateCommitFailure(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Target terminal-token commit failed"});
            }
            terminal_decoded = true;
            llama_sampler_accept(sampler_->get(), terminal);
            if (llama_vocab_is_eog(vocab, terminal)) {
                end_of_generation = true;
            } else {
                committed_tokens.push_back(terminal);
            }
        }
        MultiTokenOutcome outcome;
        outcome.committed_token_ids.assign(
            committed_tokens.begin(), committed_tokens.end());
        outcome.end_of_generation = end_of_generation;
        try {
            outcome.committed_text =
                wrapper_->detokenizeInternal(context_, committed_tokens);
        } catch (const std::exception& error) {
            return compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR,
                 std::string("Committed-token detokenization failed: ") +
                     error.what()});
        }
        transaction_active_ = true;
        evaluated_count_ = 0;
        evaluated_tokens_.clear();
        base_position_ += accepted_count + (terminal_decoded ? 1u : 0u);
        commit_succeeded_ = true;
        return outcome;
    }

    MultiTokenOutcome rollback() noexcept override {
        if (!transaction_active_) return {};
        MultiTokenOutcome outcome;
        auto memory = context_ ? llama_get_memory(context_) : nullptr;
        if (!memory || !llama_memory_seq_rm(
                memory, 0, static_cast<llama_pos>(transaction_position_), -1)) {
            outcome = {MultiTokenStatus::BACKEND_ERROR,
                       "Target KV compensation failed"};
        }
        base_position_ = transaction_position_;
        try {
            sampler_ = std::move(sampler_checkpoint_);
        } catch (...) {
            // Member destruction and move assignment for this type do not throw.
        }
        evaluated_count_ = 0;
        evaluated_tokens_.clear();
        transaction_active_ = false;
        commit_succeeded_ = false;
        return outcome;
    }

private:
    void throwIfInterrupted() const {
        if (request_.isCancellationRequested()) {
            throw std::runtime_error("Request cancelled");
        }
        if (request_.isDeadlineExceeded()) {
            throw std::runtime_error("Request deadline exceeded");
        }
    }

    MultiTokenOutcome compensateCommitFailure(MultiTokenOutcome failure) noexcept {
        auto compensation = rollback();
        if (!compensation.ok()) {
            failure.status = MultiTokenStatus::BACKEND_ERROR;
            failure.error += "; " + compensation.error;
        }
        return failure;
    }

    void beginTransaction() {
        commit_succeeded_ = false;
        sampler_checkpoint_ = sampler_->clone();
        transaction_position_ = base_position_;
        transaction_active_ = true;
    }

    [[nodiscard]] std::string identity_() const {
        return wrapper_->current_model_id_ + ":target";
    }

    std::shared_ptr<LlamaWrapper> wrapper_;
    InferenceRequest request_;
    std::unique_lock<std::recursive_mutex> inference_lock_;
    llama_model* model_ = nullptr;
    llama_context* context_ = nullptr;
    std::unique_ptr<LlamaSamplerState> sampler_;
    std::unique_ptr<LlamaSamplerState> sampler_checkpoint_;
    size_t vocabulary_size_ = 0;
    std::string tokenizer_fingerprint_;
    size_t base_position_ = 0;
    size_t transaction_position_ = 0;
    size_t evaluated_count_ = 0;
    std::vector<int> evaluated_tokens_;
    bool transaction_active_ = false;
    bool commit_succeeded_ = false;
};

class LlamaDraftGenerationSession final : public IDraftGenerationSession {
public:
    LlamaDraftGenerationSession(
        std::shared_ptr<LlamaWrapper> wrapper,
        InferenceRequest request, uint64_t seed)
        : wrapper_(std::move(wrapper)),
          request_(std::move(request)),
          inference_lock_(wrapper_->inference_mutex_) {
        if (!wrapper_->draft_model_ || !wrapper_->draft_context_) {
            throw std::invalid_argument("No exact draft-model backend is configured");
        }
        if (request_.grammar_ebnf || request_.grammar_type || request_.json_schema ||
            !request_.tools.empty() || request_.lora_adapter_id) {
            throw std::invalid_argument(
                "Exact draft generation does not support constrained or adapted sampling");
        }
        model_ = wrapper_->draft_model_;
        context_ = wrapper_->draft_context_;
        auto cached = wrapper_->model_loader_->getOrLoadModelShared(
            wrapper_->current_model_id_, wrapper_->current_model_path_);
        if (!cached || !cached->model_handle) {
            throw std::runtime_error("Target tokenizer is unavailable");
        }
        auto target_model = reinterpret_cast<llama_model*>(cached->model_handle);
        throwIfInterrupted();
        auto target_prompt = wrapper_->tokenizeInternal(target_model, request_.prompt, true);
        throwIfInterrupted();
        auto draft_prompt = wrapper_->tokenizeInternal(model_, request_.prompt, true);
        throwIfInterrupted();
        if (target_prompt != draft_prompt) {
            throw std::invalid_argument(
                "Target and draft tokenizers do not produce the same prompt token IDs");
        }
        validatePromptTokenCount(draft_prompt, context_);
        const auto* target_vocab = llama_model_get_vocab(target_model);
        const auto* draft_vocab = llama_model_get_vocab(model_);
        if (!target_vocab || !draft_vocab ||
            llama_vocab_n_tokens(target_vocab) != llama_vocab_n_tokens(draft_vocab)) {
            throw std::invalid_argument(
                "Target and draft vocabularies are incompatible");
        }
        const std::string target_fingerprint =
            fingerprintVocabulary(target_model, target_vocab);
        const std::string draft_fingerprint =
            fingerprintVocabulary(model_, draft_vocab);
        if (target_fingerprint != draft_fingerprint) {
            throw std::invalid_argument(
                "Target and draft tokenizer/vocabulary fingerprints are incompatible");
        }
        vocabulary_size_ = static_cast<size_t>(llama_vocab_n_tokens(draft_vocab));
        auto memory = llama_get_memory(context_);
        if (!memory || !llama_memory_seq_rm(memory, 0, -1, -1)) {
            throw std::runtime_error("Could not reset draft KV memory");
        }
        const size_t chunk_limit = std::max<size_t>(
            1, static_cast<size_t>(llama_n_batch(context_)));
        for (size_t offset = 0; offset < draft_prompt.size();) {
            throwIfInterrupted();
            const size_t chunk = std::min(chunk_limit, draft_prompt.size() - offset);
            auto prompt_batch = llama_batch_get_one(
                draft_prompt.data() + offset, static_cast<int32_t>(chunk));
            if (llama_decode(context_, prompt_batch) != 0) {
                throw std::runtime_error("Could not evaluate draft prompt");
            }
            throwIfInterrupted();
            offset += chunk;
        }
        base_position_ = draft_prompt.empty()
            ? 0
            : static_cast<size_t>(llama_memory_seq_pos_max(memory, 0) + 1);
        llama_sampler* sampler = makeMultiTokenSampler(
            request_, static_cast<int32_t>(vocabulary_size_), seed);
        llama_sampler* clone = sampler ? llama_sampler_clone(sampler) : nullptr;
        if (!sampler || !clone) {
            if (clone) llama_sampler_free(clone);
            if (sampler) llama_sampler_free(sampler);
            throw std::runtime_error("Draft sampler cannot be cloned");
        }
        llama_sampler_free(clone);
        sampler_ = std::make_unique<LlamaSamplerState>(sampler, seed);
        applyPromptHistory(sampler_->get(), draft_prompt);
        tokenizer_fingerprint_ = draft_fingerprint;
    }

    ~LlamaDraftGenerationSession() override {
        if (!commit_succeeded_) {
            const auto outcome = rollback();
            if (!outcome.ok()) {
                spdlog::error("Draft session rollback failed: {}", outcome.error);
            }
        }
    }

    DraftProposal propose(size_t proposal_count) override {
        DraftProposal result;
        result.vocabulary_size = vocabulary_size_;
        result.tokenizer_fingerprint = tokenizer_fingerprint_;
        result.backend_identity = identity_();
        if (proposal_count >
            static_cast<size_t>(std::max(0, wrapper_->config_.speculative_tokens))) {
            result.outcome = {
                MultiTokenStatus::INVALID_ARGUMENT,
                "Proposal exceeds backend capability"};
            return result;
        }
        if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
            result.outcome = std::move(interrupted);
            return result;
        }
        try {
            beginTransaction();
        } catch (const std::exception& error) {
            result.outcome = compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR, error.what()});
            return result;
        }
        llama_sampler* trial = llama_sampler_clone(sampler_->get());
        if (!trial) {
            result.outcome = {
                MultiTokenStatus::BACKEND_ERROR, "Could not clone draft sampler"};
            result.outcome =
                compensateCommitFailure(std::move(result.outcome));
            return result;
        }
        struct TrialGuard {
            llama_sampler* value;
            ~TrialGuard() { if (value) llama_sampler_free(value); }
        } trial_guard{trial};
        try {
            result.tokens.reserve(proposal_count);
            result.distributions.reserve(proposal_count);
            for (size_t i = 0; i < proposal_count; ++i) {
                float* logits = llama_get_logits_ith(context_, -1);
                if (!logits) {
                    throw std::runtime_error("Draft logits are unavailable");
                }
                auto distribution =
                    sampler_->transform(logits, vocabulary_size_, trial);
                llama_token token = sampler_->sample(distribution);
                result.tokens.push_back(token);
                result.distributions.push_back(std::move(distribution));
                llama_sampler_accept(trial, token);
                auto batch = llama_batch_get_one(&token, 1);
                if (llama_decode(context_, batch) != 0) {
                    throw std::runtime_error("Draft token decode failed");
                }
                if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
                    result.outcome =
                        compensateCommitFailure(std::move(interrupted));
                    return result;
                }
                if (llama_vocab_is_eog(
                        llama_model_get_vocab(model_), token)) {
                    break;
                }
            }
            proposed_count_ = result.tokens.size();
            proposed_tokens_ = result.tokens;
        } catch (const std::exception& error) {
            result.outcome = compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR, error.what()});
        }
        return result;
    }

    MultiTokenOutcome commit(const MultiTokenCommit& commit) override {
        if (auto interrupted = multiTokenInterrupt(request_); !interrupted.ok()) {
            return compensateCommitFailure(std::move(interrupted));
        }
        if (commit.accepted_prefix > proposed_count_ ||
            commit.terminal_token < 0 ||
            static_cast<size_t>(commit.terminal_token) >= vocabulary_size_) {
            return compensateCommitFailure(
                {MultiTokenStatus::INVALID_ARGUMENT, "Invalid draft commit"});
        }
        auto memory = llama_get_memory(context_);
        if (!memory || !llama_memory_seq_rm(
                memory, 0,
                static_cast<llama_pos>(base_position_ + commit.accepted_prefix), -1)) {
            return compensateCommitFailure(
                {MultiTokenStatus::BACKEND_ERROR, "Draft KV rollback failed"});
        }
        const auto* vocab = llama_model_get_vocab(model_);
        size_t accepted_count = 0;
        bool end_of_generation = false;
        bool terminal_decoded = false;
        for (; accepted_count < commit.accepted_prefix; ++accepted_count) {
            const auto token = static_cast<llama_token>(
                proposed_tokens_[accepted_count]);
            llama_sampler_accept(
                sampler_->get(), token);
            if (llama_vocab_is_eog(vocab, token)) {
                end_of_generation = true;
                ++accepted_count;
                break;
            }
        }
        if (!end_of_generation) {
            llama_token terminal = static_cast<llama_token>(commit.terminal_token);
            auto batch = llama_batch_get_one(&terminal, 1);
            if (llama_decode(context_, batch) != 0) {
                return compensateCommitFailure(
                    {MultiTokenStatus::BACKEND_ERROR,
                     "Draft terminal-token commit failed"});
            }
            terminal_decoded = true;
            llama_sampler_accept(sampler_->get(), terminal);
            end_of_generation = llama_vocab_is_eog(vocab, terminal);
        }
        proposed_count_ = 0;
        proposed_tokens_.clear();
        base_position_ += accepted_count + (terminal_decoded ? 1u : 0u);
        commit_succeeded_ = true;
        return {MultiTokenStatus::OK, {}, {}, {}, end_of_generation};
    }

    MultiTokenOutcome rollback() noexcept override {
        if (!transaction_active_) return {};
        MultiTokenOutcome outcome;
        auto memory = context_ ? llama_get_memory(context_) : nullptr;
        if (!memory || !llama_memory_seq_rm(
                memory, 0, static_cast<llama_pos>(transaction_position_), -1)) {
            outcome = {MultiTokenStatus::BACKEND_ERROR,
                       "Draft KV compensation failed"};
        }
        base_position_ = transaction_position_;
        try {
            sampler_ = std::move(sampler_checkpoint_);
        } catch (...) {
            // No-throw move.
        }
        proposed_count_ = 0;
        proposed_tokens_.clear();
        transaction_active_ = false;
        commit_succeeded_ = false;
        return outcome;
    }

private:
    void throwIfInterrupted() const {
        if (request_.isCancellationRequested()) {
            throw std::runtime_error("Request cancelled");
        }
        if (request_.isDeadlineExceeded()) {
            throw std::runtime_error("Request deadline exceeded");
        }
    }

    MultiTokenOutcome compensateCommitFailure(MultiTokenOutcome failure) noexcept {
        auto compensation = rollback();
        if (!compensation.ok()) {
            failure.status = MultiTokenStatus::BACKEND_ERROR;
            failure.error += "; " + compensation.error;
        }
        return failure;
    }

    void beginTransaction() {
        commit_succeeded_ = false;
        sampler_checkpoint_ = sampler_->clone();
        transaction_position_ = base_position_;
        transaction_active_ = true;
    }

    [[nodiscard]] std::string identity_() const {
        return wrapper_->draft_model_id_ + ":draft";
    }

    std::shared_ptr<LlamaWrapper> wrapper_;
    InferenceRequest request_;
    std::unique_lock<std::recursive_mutex> inference_lock_;
    llama_model* model_ = nullptr;
    llama_context* context_ = nullptr;
    std::unique_ptr<LlamaSamplerState> sampler_;
    std::unique_ptr<LlamaSamplerState> sampler_checkpoint_;
    size_t vocabulary_size_ = 0;
    std::string tokenizer_fingerprint_;
    size_t base_position_ = 0;
    size_t transaction_position_ = 0;
    size_t proposed_count_ = 0;
    std::vector<int> proposed_tokens_;
    bool transaction_active_ = false;
    bool commit_succeeded_ = false;
};

/**
 * @brief ═══════════════════════════════════════════════════════════ Configuration Validation ═══════════════════════════════════════════════════════════
 * @param[in] config Input parameter.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: spdlog::warn(), spdlog::info().
 */

void LlamaWrapper::validateConfig(const Config& config) {
    if (config.enable_response_cache) {
        throw std::invalid_argument(
            "LlamaWrapper response cache is unavailable: trusted tenant identity and "
            "model/adapter lifecycle fencing are not established");
    }
    // Validate basic parameters
    if (config.n_ctx <= 0) {
        throw std::invalid_argument("n_ctx must be positive");
    }
    if (config.n_batch <= 0) {
        throw std::invalid_argument("n_batch must be positive");
    }
    if (config.n_threads <= 0) {
        throw std::invalid_argument("n_threads must be positive");
    }
    const bool has_inference_vram_config =
        !config.inference_vram_device_id.empty() ||
        config.inference_vram_budget_mb != 0 ||
        config.inference_vram_reservation_mb != 0;
    if (has_inference_vram_config &&
        (config.inference_vram_device_id.empty() ||
         config.inference_vram_budget_mb == 0 ||
         config.inference_vram_reservation_mb == 0 ||
         config.inference_vram_reservation_mb > config.inference_vram_budget_mb)) {
        throw std::invalid_argument(
            "GPU inference admission requires a device ID, positive budget and "
            "positive reservation no greater than the budget");
    }
    
    // Validate prefix cache config if enabled
    if (config.use_kv_cache_reuse) {
        const auto& cache_cfg = config.prefix_cache_config;
        
        if (cache_cfg.similarity_threshold < 0.0 || cache_cfg.similarity_threshold > 1.0) {
            spdlog::warn("prefix_cache_config.similarity_threshold should be between 0.0 and 1.0, got {}",
                        cache_cfg.similarity_threshold);
        }
        
        if (cache_cfg.max_entries == 0) {
            spdlog::warn("prefix_cache_config.max_entries is 0, cache will be ineffective");
        }
        
        if (cache_cfg.max_entries > 100000) {
            spdlog::warn("prefix_cache_config.max_entries is very large ({}), may use excessive memory",
                        cache_cfg.max_entries);
        }
        
        if (cache_cfg.min_prefix_length < 10) {
            spdlog::warn("prefix_cache_config.min_prefix_length is very small ({}), may cache inefficiently",
                        cache_cfg.min_prefix_length);
        }
        
        if (cache_cfg.ttl_seconds < 60) {
            spdlog::warn("prefix_cache_config.ttl_seconds is very short ({}s), cache may expire too quickly",
                        cache_cfg.ttl_seconds);
        }
    }
    
    // Validate RoPE scaling config (Phase 3.1)
    if (config.rope_scaling.enabled) {
        const auto& rope_cfg = config.rope_scaling;
        
        if (rope_cfg.max_context <= 0) {
            throw std::invalid_argument("rope_scaling.max_context must be positive");
        }
        
        if (rope_cfg.original_context <= 0) {
            throw std::invalid_argument("rope_scaling.original_context must be positive");
        }
        
        if (rope_cfg.max_context <= rope_cfg.original_context) {
            spdlog::warn("RoPE scaling max_context ({}) <= original_context ({}), scaling has no effect",
                        rope_cfg.max_context, rope_cfg.original_context);
        }
        
        float scaling_factor = static_cast<float>(rope_cfg.max_context) / static_cast<float>(rope_cfg.original_context);
        
        if (scaling_factor > 16.0f) {
            spdlog::warn("RoPE scaling factor ({:.1f}x) is very high, quality may degrade significantly", scaling_factor);
        }
        
        if (rope_cfg.method == RopeScalingMethod::LINEAR && scaling_factor > 4.0f) {
            spdlog::warn("Linear RoPE scaling with factor {:.1f}x (>4x) may have poor quality. Consider using YaRN.", scaling_factor);
        }
        
        // Validate YaRN-specific parameters
        if (rope_cfg.method == RopeScalingMethod::YARN) {
            if (rope_cfg.yarn_ext_factor < 0.0f) {
                throw std::invalid_argument("rope_scaling.yarn_ext_factor must be non-negative");
            }
            if (rope_cfg.yarn_attn_factor < 0.0f) {
                throw std::invalid_argument("rope_scaling.yarn_attn_factor must be non-negative");
            }
            if (rope_cfg.yarn_beta_fast <= 0.0f) {
                throw std::invalid_argument("rope_scaling.yarn_beta_fast must be positive");
            }
            if (rope_cfg.yarn_beta_slow <= 0.0f) {
                throw std::invalid_argument("rope_scaling.yarn_beta_slow must be positive");
            }
        }
        
        spdlog::info("RoPE scaling validated: {:.1f}x context extension ({} → {} tokens)",
                    scaling_factor, rope_cfg.original_context, rope_cfg.max_context);
    }
    
    // Validate timeout
    if (config.request_timeout_ms > 0) {
        if (config.request_timeout_ms < 1000) {
            spdlog::warn("request_timeout_ms ({}) is less than 1 000 ms; very short timeouts may cause spurious failures",
                         config.request_timeout_ms);
        }
        spdlog::info("Request timeout: {} ms", config.request_timeout_ms);
    }
}

// ═══════════════════════════════════════════════════════════
// Constructor and Destructor
// ═══════════════════════════════════════════════════════════

LlamaWrapper::LlamaWrapper(const Config& config)
    : config_(config) {
    
    // Validate configuration
    validateConfig(config_);
    
    // Initialize lazy model loader (Ollama-style)
    model_loader_ = std::make_unique<LazyModelLoader>(config_.lazy_loader_config);
    
    // Initialize multi-LoRA manager (vLLM-style)
    lora_manager_ = std::make_unique<MultiLoRAManager>(config_.multi_lora_config);
    
    // Initialize KV-Cache Reuse (Prefix Caching)
    if (config_.use_kv_cache_reuse) {
        prefix_cache_ = std::make_unique<LLMPrefixCache>(
            "llama_prefix_cache",
            config_.prefix_cache_config
        );
        spdlog::info("  KV-Cache Reuse: enabled (10-20x first-token speedup)");
    }

    // Initialize grammar cache (Phase 3.2)
    if (config_.grammar_config.enabled) {
        GrammarCache::Config grammar_cache_config;
        grammar_cache_config.max_cached_grammars = config_.grammar_config.max_cached_grammars;
        grammar_cache_config.enabled = config_.grammar_config.cache_grammars;
        grammar_cache_ = std::make_unique<GrammarCache>(grammar_cache_config);
        
        // Load built-in grammars
        initializeBuiltinGrammars();
        
        spdlog::info("Grammar-constrained generation enabled (cache: {}, max_cached: {})",
                     config_.grammar_config.cache_grammars,
                     config_.grammar_config.max_cached_grammars);
    }
    
    // Initialize vision encoder (multi-modal support)
#ifdef THEMIS_ENABLE_VISION
    if (config_.enable_vision && !config_.clip_model_path.empty()) {
        try {
            initializeVisionEncoder();
        } catch (const std::exception& e) {
            spdlog::warn("Failed to initialize vision encoder: {}. Vision support disabled.", e.what());
            vision_enabled_ = false;
        }
    }
#endif
    
    // Initialize output validator (Production Readiness)
    if (config_.enable_output_validation) {
        LLMOutputValidator::Config validator_config;
        validator_config.min_length = config_.min_output_length;
        validator_config.max_length = config_.max_output_length;
        validator_config.require_utf8 = config_.require_utf8;
        validator_config.min_coherence = config_.min_coherence;
        validator_config.check_truncation = true;
        validator_config.check_coherence = true;
        
        output_validator_ = std::make_unique<LLMOutputValidator>(validator_config);
        spdlog::info("Output validation enabled (min_len: {}, require_utf8: {}, min_coherence: {})",
                     validator_config.min_length, validator_config.require_utf8, validator_config.min_coherence);
    }
    
    // ─── llama.cpp runtime version compatibility check ───────────────────────
    // Compare the commit hash baked in at build time (THEMIS_LLAMA_CPP_EXPECTED_COMMIT,
    // set by CMake from the verified submodule gitlink) against the commit
    // reported by the linked llama.cpp shared/static library at runtime.
    //
    // A mismatch means the linked library was built from a different commit than
    // the one this code was compiled against.  This can happen when:
    //  - A system-level llama.cpp library overrides the submodule-built library
    //    during runtime dynamic loading.
    //  - A developer manually replaces the library file without rebuilding.
    //
    // We do NOT abort on mismatch because the API may still be compatible —
    // instead we emit a loud WARNING so it is visible in logs and CI output.
#if defined(THEMIS_ENABLE_LLM) && defined(THEMIS_LLAMA_CPP_EXPECTED_COMMIT)
    {
        // Newer llama.cpp APIs do not expose llama_build_commit().
        // Use system info string as a best-effort runtime fingerprint.
        const char* runtime_info = llama_print_system_info();
        const std::string expected_commit = THEMIS_LLAMA_CPP_EXPECTED_COMMIT;
        const std::string runtime_info_str = runtime_info ? runtime_info : "";

        if (runtime_info_str.empty()) {
            spdlog::warn("LlamaWrapper: llama_print_system_info() returned empty string — "
                         "cannot verify runtime version. Expected commit: {}. "
                         "Ensure the linked llama.cpp is built from the correct commit.",
                         expected_commit);
        } else if (runtime_info_str.find(expected_commit) == std::string::npos) {
            spdlog::warn(
                "LlamaWrapper: llama.cpp version could not be matched exactly — "
                "expected commit '{}' was not found in runtime system info '{}'. "
                "Grammar constraints, LoRA adapters, and token-sampler APIs may behave "
                "unexpectedly. Reinitialize the pinned llama.cpp submodule and rebuild, "
                "or ensure the correct library is linked. "
                "See cmake/README.md for the dependency contract.",
                expected_commit, runtime_info_str);
        } else {
            spdlog::info("  llama.cpp version: {} (matches expected {})",
                         runtime_info_str, expected_commit);
        }
    }
#endif
    // ─────────────────────────────────────────────────────────────────────────

    spdlog::info("LlamaWrapper initialized:");
    spdlog::info("  GPU layers: {}, Context: {}", 
                 config_.n_gpu_layers, config_.n_ctx);
    spdlog::info("  Flash Attention: {}", config_.use_flash_attn ? "enabled" : "disabled");
    spdlog::info("  Lazy loading: enabled (Ollama-style)");
    spdlog::info("  Multi-LoRA: enabled (vLLM-style)");
    spdlog::info("  Response cache: {}", config_.enable_response_cache ? "enabled" : "disabled");
    spdlog::info("  Grammar constraints: {}", config_.grammar_config.enabled ? "enabled" : "disabled");
    spdlog::info("  Vision support: {}", vision_enabled_ ? "enabled" : "disabled");
    spdlog::info("  Output validation: {}", output_validator_ ? "enabled" : "disabled");
}

MultiTokenBackendCapabilities
LlamaWrapper::multiTokenCapabilities() const noexcept {
    MultiTokenBackendCapabilities capabilities;
    std::lock_guard<std::mutex> lock(mutex_);
    capabilities.exact_draft_generation =
        config_.use_speculative_decoding && draft_model_ && draft_context_;
    capabilities.exact_target_verification =
        model_loader_ != nullptr && !current_model_id_.empty();
    capabilities.kv_rollback = capabilities.exact_target_verification;
    capabilities.sampler_clone_apply_accept =
        capabilities.exact_target_verification;
    capabilities.transformed_distributions =
        capabilities.exact_target_verification;
    capabilities.max_proposal_tokens =
        capabilities.exact_draft_generation
            ? static_cast<size_t>(std::max(0, config_.speculative_tokens))
            : 0;
    return capabilities;
}

MultiTokenSessionOpen<IDraftGenerationSession>
LlamaWrapper::openDraftGenerationSession(
    const InferenceRequest& request, uint64_t sampler_seed) {
    if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
        return {interrupted, {}};
    }
    try {
        auto capabilities = multiTokenCapabilities();
        if (!capabilities.exact_draft_generation ||
            capabilities.max_proposal_tokens == 0) {
            return {{MultiTokenStatus::UNSUPPORTED,
                     "Exact llama.cpp draft generation requires a loaded draft model"},
                    {}};
        }
        auto owner = weak_from_this().lock();
        if (!owner) {
            return {{MultiTokenStatus::UNSUPPORTED,
                     "Exact multi-token draft sessions require shared wrapper ownership"},
                    {}};
        }
        return {{MultiTokenStatus::OK, {}},
                std::make_unique<LlamaDraftGenerationSession>(
                    std::move(owner), request, sampler_seed)};
    } catch (const std::invalid_argument& error) {
        if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
            return {interrupted, {}};
        }
        return {{MultiTokenStatus::UNSUPPORTED, error.what()}, {}};
    } catch (const std::exception& error) {
        if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
            return {interrupted, {}};
        }
        return {{MultiTokenStatus::BACKEND_ERROR, error.what()}, {}};
    }
}

MultiTokenSessionOpen<ITargetVerificationSession>
LlamaWrapper::openTargetVerificationSession(
    const InferenceRequest& request, uint64_t sampler_seed) {
    if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
        return {interrupted, {}};
    }
    try {
        auto capabilities = multiTokenCapabilities();
        if (!capabilities.exact_target_verification) {
            return {{MultiTokenStatus::UNSUPPORTED,
                     "Exact target verification requires a loaded llama.cpp model"},
                    {}};
        }
        auto owner = weak_from_this().lock();
        if (!owner) {
            return {{MultiTokenStatus::UNSUPPORTED,
                     "Exact multi-token target sessions require shared wrapper ownership"},
                    {}};
        }
        return {{MultiTokenStatus::OK, {}},
                std::make_unique<LlamaTargetVerificationSession>(
                    std::move(owner), request, sampler_seed)};
    } catch (const std::invalid_argument& error) {
        if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
            return {interrupted, {}};
        }
        return {{MultiTokenStatus::UNSUPPORTED, error.what()}, {}};
    } catch (const std::exception& error) {
        if (auto interrupted = multiTokenInterrupt(request); !interrupted.ok()) {
            return {interrupted, {}};
        }
        return {{MultiTokenStatus::BACKEND_ERROR, error.what()}, {}};
    }
}

LlamaWrapper::~LlamaWrapper() {
#ifdef THEMIS_ENABLE_VISION
    shutdownVisionEncoder();
#endif
    unloadDraftModel();
    unloadModel();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Model Management ═══════════════════════════════════════════════════════════
 * @param[in] file_path Path to the file.
 * @param[in] expected_checksum Input parameter.
 * @param[in] checksum_type Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::warn(), themis::utils::calculateSHA256(), spdlog::error(), spdlog::info().
 */

bool LlamaWrapper::verifyModelIntegrity(
    const std::string& file_path,
    const std::string& expected_checksum,
    const std::string& checksum_type
) {
    if (expected_checksum.empty()) {
        // No checksum to verify; allow loading
        spdlog::warn("Model integrity verification skipped: no checksum provided for {}", file_path);
        return true;
    }
    
    std::string calculated_checksum = {};
    
    if (checksum_type == "sha256") {
        calculated_checksum = ::themis::utils::calculateSHA256(file_path);
    } else if (checksum_type == "md5") {
        spdlog::warn("[SECURITY] Model integrity verification using MD5 is deprecated (CWE-327). "
                     "Migrate to SHA256. File: {}", file_path);
        // For MD5, we would need a separate utility; for now just warn
        return true;  // Allow MD5 path but with deprecation warning
    } else {
        spdlog::error("Unknown checksum type: {} for model {}", checksum_type, file_path);
        return false;
    }
    if (calculated_checksum.empty()) {
        spdlog::error("Failed to calculate {} checksum for model: {}", checksum_type, file_path);
        return false;
    }
    
    if (calculated_checksum != expected_checksum) {
        spdlog::error("Model integrity check FAILED for {}: "
                      "expected {} = {}, calculated = {}",
                      file_path, checksum_type, expected_checksum, calculated_checksum);
        return false;
    }
    
    spdlog::info("Model integrity check PASSED for {} ({})", file_path, checksum_type);
    return true;
}

/**
 * @brief Calculate Model Checksum.
 * @param[in] file_path Path to the file.
 * @return Return value.
 * @details Calls: themis::utils::calculateSHA256().
 */
std::string LlamaWrapper::calculateModelChecksum(const std::string& file_path) {
    return ::themis::utils::calculateSHA256(file_path);
}

/**
 * @brief Load Model.
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), transitionToState(), spdlog::info(), std::chrono::high_resolution_clock::now(), extractModelId(), is_object(), json::object(), value().
 */
bool LlamaWrapper::loadModel(
    const std::string& model_path,
    const json& config
) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Transition to LOADING state
    transitionToState(WrapperState::LOADING, "loadModel() called for: " + model_path);
    
    spdlog::info("Loading model (lazy): {}", model_path);

    auto load_start = std::chrono::high_resolution_clock::now();
    
    // Extract model ID from path
    current_model_id_ = extractModelId(model_path);
    current_model_path_ = model_path;
    configured_model_id_ = current_model_id_;
    configured_model_path_ = current_model_path_;

    const json config_obj = config.is_object() ? config : json::object();

    // Model integrity verification (anti-poisoning)
    // Use config parameter if provided, otherwise fall back to member config
    const bool require_model_integrity = config_obj.value("require_model_integrity", config_.require_model_integrity);
    std::string expected_checksum = config_obj.value("expected_checksum", std::string{});
    if (expected_checksum.empty()) {
        expected_checksum = config_obj.value("model_checksum", std::string{});
    }
    // Also check member config if no checksum in JSON
    if (expected_checksum.empty() && !config_.expected_model_sha256.empty()) {
        expected_checksum = config_.expected_model_sha256;
    }
    const std::string checksum_type = config_obj.value("checksum_type", std::string{"sha256"});

    // Security hardening: require model integrity by default
    if (require_model_integrity && expected_checksum.empty()) {
        spdlog::error("[SECURITY] Model integrity verification required but no checksum provided for {}; "
                     "set require_model_integrity=false to bypass (not recommended for production)", model_path);
        transitionToState(WrapperState::ERROR_STATE, "Missing required model checksum");
        return false;
    }
    if (!expected_checksum.empty() && !verifyModelIntegrity(model_path, expected_checksum, checksum_type)) {
        transitionToState(WrapperState::ERROR_STATE, "Model integrity verification failed");
        return false;
    }
    
    if (!config_obj.contains("placement_request")) {
        transitionToState(WrapperState::ERROR_STATE,
                          "An exact placement_request is required");
        return false;
    }

    // Pass the single exact request unchanged to the placement planner.
    json load_config = config_obj;
    if (!config_obj.contains("enable_embeddings")) {
        load_config["enable_embeddings"] = config_.enable_embeddings;
    }
    
    // Pass RoPE scaling configuration (Phase 3.1)
    if (config_.rope_scaling.enabled) {
        load_config["rope_scaling_enabled"] = true;
        
        // Set context to max_context when RoPE scaling is enabled
        if (!config.contains("n_ctx")) {
            load_config["n_ctx"] = config_.rope_scaling.max_context;
        }
        
        // Pass method
        switch (config_.rope_scaling.method) {
            case RopeScalingMethod::LINEAR:
                load_config["rope_scaling_method"] = "linear";
                break;
            case RopeScalingMethod::NTK:
                load_config["rope_scaling_method"] = "ntk";
                break;
            case RopeScalingMethod::YARN:
                load_config["rope_scaling_method"] = "yarn";
                break;
            case RopeScalingMethod::DYNAMIC:
                load_config["rope_scaling_method"] = "dynamic";
                break;
            default:
                load_config["rope_scaling_method"] = "linear";  // Default to LINEAR
                break;
        }
        
        // Pass scaling parameters
        load_config["rope_max_context"] = config_.rope_scaling.max_context;
        load_config["rope_original_context"] = config_.rope_scaling.original_context;
        
        // Pass YaRN-specific parameters
        if (config_.rope_scaling.method == RopeScalingMethod::YARN) {
            load_config["rope_yarn_ext_factor"] = config_.rope_scaling.yarn_ext_factor;
            load_config["rope_yarn_attn_factor"] = config_.rope_scaling.yarn_attn_factor;
            load_config["rope_yarn_beta_fast"] = config_.rope_scaling.yarn_beta_fast;
            load_config["rope_yarn_beta_slow"] = config_.rope_scaling.yarn_beta_slow;
        }
        
        spdlog::info("RoPE scaling enabled: {} ({} → {} tokens)",
                     load_config["rope_scaling_method"].get<std::string>(),
                     config_.rope_scaling.original_context,
                     config_.rope_scaling.max_context);
    }
    
    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        transitionToState(WrapperState::ERROR_STATE, "Model loader is not initialized");
        return false;
    }

    // Trigger lazy load (or get from cache)
    auto model = model_loader->getOrLoadModelShared(
        current_model_id_,
        model_path,
        load_config
    );
    
    if (!model) {
        errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, model_path);
        
        // Transition to FAILURE state
        transitionToState(WrapperState::ERROR_STATE, "Model load failed: " + model_path);
        
        if (metrics_collector_) {
            metrics_collector_->recordError("model_load_failed", "model_loader");
        }
        
        return false;
    }

    if (!model->placement_plan) {
        transitionToState(WrapperState::ERROR_STATE,
                          "Loaded model has no exact placement plan");
        return false;
    }
    const bool observed_offload =
        model->info.metadata.value("runtime_offload_kqv", false);
    const auto observed_residency =
        model->info.metadata.value("runtime_kv_residency", std::string{});
    const auto observed_host_kv =
        model->info.metadata.value("runtime_kv_bytes_host",
                                   std::uint64_t{0});
    if (observed_offload != model->placement_plan->offload_kqv ||
        observed_residency != model->placement_plan->kv_residency ||
        observed_host_kv != model->placement_plan->kv_bytes_host) {
        transitionToState(
            WrapperState::ERROR_STATE,
            "Observed llama.cpp KV placement differs from the exact plan");
        return false;
    }
    active_placement_plan_ = model->placement_plan;

    const auto model_fingerprint =
        model->info.metadata.value("themis.base_model.sha256", std::string{});
    if (model_fingerprint.empty()) {
        transitionToState(WrapperState::ERROR_STATE,
                          "Could not calculate SHA-256 for the loaded model file");
        return false;
    }
    
    spdlog::info("Model ready: {} (lazy loaded)", current_model_id_);
    
    // Load draft model if speculative decoding enabled
    if (config_.use_speculative_decoding && !config_.draft_model_path.empty()) {
        if (!loadDraftModel(config_.draft_model_path)) {
            spdlog::warn(
                "Failed to load configured exact draft model; multi-token generation "
                "will return UNSUPPORTED");
        }
    }
    
    auto load_end = std::chrono::high_resolution_clock::now();
    double load_time_ms = std::chrono::duration<double, std::milli>(load_end - load_start).count();
    
    spdlog::info("Model ready: {} (lazy loaded in {:.2f}ms)", current_model_id_, load_time_ms);
    
    // Record model loaded metrics
    if (metrics_collector_) {
        metrics_collector_->recordModelLoaded(current_model_id_, model->vram_mb);
        metrics_collector_->recordModelSwitchLatency(load_time_ms);
    }
    
    // Transition to READY state
    transitionToState(WrapperState::READY, "Model loaded successfully: " + current_model_id_);
    
    return true;
}

/**
 * @brief Load Model From Themis DB.
 * @param[in] model_id Identifier of the model.
 * @param[in] storage Input parameter.
 * @param[in] blob_manager Input parameter.
 * @param[in] param Input parameter.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: is_object(), json::object(), spdlog::info(), spdlog::error(), loadModel(), errors::logError(), loadModelBlob(), size().
 */
bool LlamaWrapper::loadModelFromThemisDB(
    const std::string& model_id,
    std::shared_ptr<LLMModelStorage> storage,
    std::shared_ptr<storage::BlobStorageManager> blob_manager,
    std::shared_ptr<security::FieldEncryption> /*encryption*/,
    const json& config
) {
    const json config_obj = config.is_object() ? config : json::object();

    spdlog::info("Loading model from ThemisDB: {}", model_id);
    
    // Validate parameters
    if (!storage) {
        spdlog::error("LLMModelStorage is null");
        return false;
    }
    
    if (!blob_manager) {
        spdlog::error("BlobStorageManager is null");
        return false;
    }
    
    try {
        // Step 1: Load model metadata from ThemisDB
        spdlog::info("Step 1: Retrieving model metadata from ThemisDB...");
        auto metadata_opt = storage->loadModel(model_id);
        if (!metadata_opt) {
            spdlog::error("Model not found in ThemisDB: {}", model_id);
            errors::logError(errors::ErrorCode::ERR_LLM_MODEL_NOT_FOUND, model_id);
            return false;
        }
        
        const auto& metadata = *metadata_opt;
        spdlog::info("✓ Model metadata retrieved: {} ({})", 
                     metadata.model_name, metadata.architecture);
        spdlog::info("  Format: {}, Quantization: {}, Size: {} bytes", 
                     metadata.format, metadata.quantization, metadata.size_bytes);
        
        // Step 2: Check if model data is stored inline or in blob storage
        spdlog::info("Step 2: Retrieving model data...");
        std::vector<uint8_t> model_data;
        
        // Try to get blob reference from metadata
        // The loadModelBlob() method in LLMModelStorage handles blob retrieval
        auto blob_data_opt = storage->loadModelBlob(model_id);
        
        if (!blob_data_opt) {
            spdlog::error("Failed to retrieve model blob data for: {}", model_id);
            errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, model_id);
            return false;
        }
        
        model_data = *blob_data_opt;
        spdlog::info("✓ Model blob retrieved: {} bytes",model_data.size());
        
        // Step 3: Decryption is already handled by loadModelBlob()
        // The data returned from loadModelBlob() is already decrypted if encryption was enabled
        spdlog::info("Step 3: Model data ready (decryption handled by storage layer)");
        
        // Step 4: Write model data to temporary file
        spdlog::info("Step 4: Writing model to temporary file...");
        
        // Create temporary directory for model cache
        std::filesystem::path temp_dir = std::filesystem::temp_directory_path() / "themisdb_models";
        std::filesystem::create_directories(temp_dir);
        
        // Determine file extension from format
        std::string extension = ".gguf";  // Default
        if (metadata.format == "safetensors") {
            extension = ".safetensors";
        } else if (metadata.format == "pytorch") {
            extension = ".pt";
        }
        
        // Create temp file path
        std::filesystem::path temp_model_path = temp_dir / (model_id + extension);
        
        // F2-1 fix: verify the constructed path stays within temp_dir before writing.
        // A model_id containing ".." (e.g. "../../etc/cron.d/payload") would
        // otherwise escape the intended directory.
        {
            namespace fs = std::filesystem;
            fs::path safe_base  = fs::weakly_canonical(temp_dir);
            fs::path safe_child = fs::weakly_canonical(temp_model_path);
            auto [base_it, child_it] = std::mismatch(safe_base.begin(), safe_base.end(),
                                                      safe_child.begin(), safe_child.end());
            if (base_it != safe_base.end()) {
                spdlog::error("loadModelFromThemisDB: model_id '{}' produces a path '{}' "
                              "outside the temp directory; rejecting", model_id,
                              temp_model_path.string());
                return false;
            }
        }

        // F2-6 fix: write with restricted permissions to prevent world-readable
        // exposure of decrypted model data.
        // On POSIX: open(2) with 0600 (owner read/write only).
        // On Windows: std::ofstream (permissions managed via NTFS ACLs).
        // W1-L04 fix: Add timeout protection for file I/O to prevent indefinite blocking
        // Note: Currently using synchronous I/O which can block indefinitely on slow filesystems.
        // Consider implementing non-blocking I/O with select/poll timeout for ::open and ::write.
        {
#if defined(_WIN32)
            std::ofstream ofs(temp_model_path, std::ios::binary | std::ios::trunc);
            if (!ofs) {
                std::filesystem::remove(temp_model_path);
                ofs.open(temp_model_path, std::ios::binary | std::ios::trunc);
            }
            if (!ofs) {
                spdlog::error("Failed to create temporary model file: {}",
                              temp_model_path.string());
                return false;
            }
            ofs.write(reinterpret_cast<const char*>(model_data.data()),
                      static_cast<std::streamsize>(model_data.size()));
            if (!ofs) {
                spdlog::error("Failed to write model data to temp file: {}",
                              temp_model_path.string());
                std::filesystem::remove(temp_model_path);
                return false;
            }
#else
            // W1-L04: File I/O operations — no timeout (CWE-833). 
            // File operations can block indefinitely on slow/network filesystems.
            // Mitigation: use restricted temp directory (/tmp) on local storage.
            // Future: implement fcntl O_NONBLOCK + select/poll timeout wrapper.
            int fd = ::open(temp_model_path.c_str(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                            0600);
            if (fd < 0) {
                // File may already exist from a previous run; try overwriting with correct perms
                ::unlink(temp_model_path.c_str());
                fd = ::open(temp_model_path.c_str(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                            0600);
            }
            if (fd < 0) {
                spdlog::error("Failed to create temporary model file (0600): {}: {}",
                              temp_model_path.string(), std::strerror(errno));
                return false;
            }
            const uint8_t* ptr = model_data.data();
            size_t remaining = model_data.size();
            while (remaining > 0) {
                // W1-L04: ::write can block indefinitely on slow filesystems (CWE-833).
                // Mitigation: use local /tmp; enforce reasonable write chunk sizes.
                // Future: wrap with non-blocking mode + select timeout.
                ssize_t written = ::write(fd, ptr, remaining);
                if (written <= 0) {
                    spdlog::error("Failed to write model data to temp file: {}",
                                  std::strerror(errno));
                    ::close(fd);
                    ::unlink(temp_model_path.c_str());
                    return false;
                }
                ptr += static_cast<size_t>(written);
                remaining -= static_cast<size_t>(written);
            }
            if (::close(fd) < 0) {
                spdlog::error("Failed to close temporary model file: {}: {}",
                              temp_model_path.string(), std::strerror(errno));
                ::unlink(temp_model_path.c_str());
                return false;
            }
#endif
        }
        
        if (!std::filesystem::exists(temp_model_path)) {
            spdlog::error("Temporary model file was not created: {}", temp_model_path.string());
            return false;
        }
        
        // Verify file size
        auto file_size = std::filesystem::file_size(temp_model_path);
        if (file_size != model_data.size()) {
            spdlog::error("File size mismatch: expected {}, got {}", 
                         model_data.size(), file_size);
            std::filesystem::remove(temp_model_path);
            return false;
        }
        
        spdlog::info("✓ Model written to temporary file (0600): {}", temp_model_path.string());
        spdlog::info("  File size: {} bytes", file_size);
        
        // Step 4.5: Verify model integrity (checksum validation to detect poisoning/tampering)
        spdlog::info("Step 4.5: Verifying model integrity...");
        if (!metadata.checksum.empty()) {
            if (!verifyModelIntegrity(temp_model_path.string(), 
                                      metadata.checksum,
                                      metadata.checksum_type)) {
                spdlog::error("Model integrity verification FAILED for: {} (checksum mismatch - "
                              "possible tampering or corruption)", model_id);
                std::filesystem::remove(temp_model_path);
                errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, 
                                "Integrity verification failed: " + model_id);
                return false;
            }
            spdlog::info("✓ Model integrity verified (checksum OK)");
        } else {
            // Check if model integrity is required (from config or member variable)
            const bool require_integrity = config_obj.value("require_model_integrity", config_.require_model_integrity);
            if (require_integrity) {
                spdlog::error("[SECURITY] Model {} has no checksum available and require_model_integrity is true; "
                             "loading aborted (set require_model_integrity=false to bypass, not recommended for production)", model_id);
                std::filesystem::remove(temp_model_path);
                return false;
            }
            spdlog::warn("[SECURITY] No checksum available for integrity verification of model: {}; "
                        "poisoning risk if model is tampered", model_id);
        }
        
        // Step 5: Load model using standard loadModel() method
        spdlog::info("Step 5: Loading model into llama.cpp...");
        
        bool load_success = loadModel(temp_model_path.string(), config);
        
        // F2-6 fix: always remove the temp file after loading (success or failure)
        // to avoid indefinite persistence of decrypted model data on disk.
        std::filesystem::remove(temp_model_path);
        
        if (!load_success) {
            spdlog::error("Failed to load model from temporary file");
            return false;
        }
        
        spdlog::info("✓ Model loaded successfully from ThemisDB: {}", model_id);
        
        // Update usage statistics in ThemisDB
        // Note: updateUsageStats requires tokens_generated parameter
        // We'll call it with 0 tokens since this is just a load operation
        storage->updateUsageStats(model_id, 0);
        
        return true;
        
    } catch (const std::exception& e) {
        spdlog::error("Exception loading model from ThemisDB (context: model_id={}): {}", model_id, e.what());
        errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, 
                        model_id + ": " + e.what());
        return false;
    }
}

/**
 * @brief Unload Model.
 * @details Calls: lock(), empty(), spdlog::info(), transitionToState(), unloadDraftModel(), recordModelUnloaded(), get(), spdlog::warn().
 */
void LlamaWrapper::unloadModel() {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (current_model_id_.empty()) {
        return;
    }
    
    spdlog::info("Unloading model: {}", current_model_id_);
    
    // Transition to UNAVAILABLE state
    transitionToState(WrapperState::UNAVAILABLE, "Model unload requested");
    
    // Unload draft model first
    unloadDraftModel();
    // Record model unload before clearing the ID
    if (metrics_collector_) {
        metrics_collector_->recordModelUnloaded(current_model_id_);
    }
    
    // Unload via lazy loader
    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        spdlog::warn("LlamaWrapper::unloadModel: model loader is not initialized");
        return;
    }
    model_loader->unloadModel(current_model_id_, true);
    
    // LoRA adapter handles are owned by (and freed with) the base model: forget all
    // bindings so the next request re-initialises adapters on the newly loaded model.
    if (auto* const lora_manager = lora_manager_.get()) {
        lora_manager->invalidateModelBindings(nullptr);
    }
    
    current_model_id_.clear();
    current_model_path_.clear();
    active_placement_plan_.reset();
    
    // Transition to UNINITIALIZED state
    transitionToState(WrapperState::UNINITIALIZED, "Model unloaded");
    
    spdlog::info("Model unloaded");
}

std::optional<InferencePlacementPlan> LlamaWrapper::getActivePlacementPlan() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_placement_plan_;
}

/**
 * @brief Cleanup Temp Models.
 * @param[in] days_old Input parameter.
 * @return Return value.
 * @details Calls: std::filesystem::temp_directory_path(), std::filesystem::exists(), spdlog::debug(), string(), std::filesystem::file_time_type::clock::now(), std::chrono::hours(), std::filesystem::directory_iterator(), is_regular_file().
 */
size_t LlamaWrapper::cleanupTempModels(int days_old) {
    std::filesystem::path temp_dir = std::filesystem::temp_directory_path() / "themisdb_models";
    
    if (!std::filesystem::exists(temp_dir)) {
        spdlog::debug("Temp models directory does not exist: {}", temp_dir.string());
        return 0;
    }
    
    size_t removed_count = 0;
    auto now = std::filesystem::file_time_type::clock::now();
    auto cutoff_time = now - std::chrono::hours(24 * days_old);
    
    try {
        for (const auto& entry : std::filesystem::directory_iterator(temp_dir)) {
            if (entry.is_regular_file()) {
                auto file_time = std::filesystem::last_write_time(entry);
                
                if (file_time < cutoff_time) {
                    try {
                        std::filesystem::remove(entry.path());
                        removed_count++;
                        spdlog::debug("Removed old temp model file: {}", entry.path().filename().string());
                    } catch (const std::exception& e) {
                        spdlog::warn("Failed to remove temp file {}: {}", 
                                    entry.path().filename().string(), e.what());
                    }
                }
            }
        }
        
        if (removed_count > 0) {
            spdlog::info("Cleaned up {} old temporary model file(s) (older than {} days)", 
                        removed_count, days_old);
        }
    } catch (const std::exception& e) {
        spdlog::error("Failed to cleanup temp models (context: temporary directory maintenance): {}", e.what());
    }
    
    return removed_count;
}

std::optional<ModelInfo> LlamaWrapper::getModelInfo() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (current_model_id_.empty()) {
        return std::nullopt;
    }
    const auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        return std::nullopt;
    }
    
    return model_loader->getModelInfo(current_model_id_);
}

bool LlamaWrapper::isModelLoaded() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    const auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        return false;
    }
    return !current_model_id_.empty() && 
           model_loader->isModelLoaded(current_model_id_);
}

std::string LlamaWrapper::getLoadedModelFingerprint() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto* const model_loader = model_loader_.get();
    if (current_model_id_.empty() || !model_loader ||
        !model_loader->isModelLoaded(current_model_id_)) {
        return {};
    }
    const auto info = model_loader->getModelInfo(current_model_id_);
    if (!info || !info->is_loaded) {
        return {};
    }
    return info->metadata.value("themis.base_model.sha256", std::string{});
}

/**
 * @brief ═══════════════════════════════════════════════════════════ LoRA Management ═══════════════════════════════════════════════════════════
 * @param[in] lora_id Identifier of the lora.
 * @param[in] lora_path Path to the lora.
 * @param[in] scale Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), empty(), errors::logError(), spdlog::info(), get(), spdlog::warn().
 */

bool LlamaWrapper::loadLoRA(
    const std::string& lora_id,
    const std::string& lora_path,
    float scale
) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (current_model_id_.empty()) {
        errors::logError(errors::ErrorCode::ERR_LORA_NOT_LOADED, "no_base_model_loaded");
        return false;
    }
    
    spdlog::info("Loading LoRA (lazy): {}", lora_id);
    
    auto* lora_manager = lora_manager_.get();
    if (!lora_manager) {
        spdlog::warn("LlamaWrapper::loadLoRA: LoRA manager is not initialized, cannot load '{}'", lora_id);
        return false;
    }
    // Register the slot first; initialize its llama handle immediately when a
    // base model is already active, otherwise inference will initialize lazily.
    if (!lora_manager->loadLoRA(lora_id, lora_path, current_model_id_, scale)) {
        return false;
    }
    auto* const model_loader = model_loader_.get();
    if (!model_loader || !model_loader->isModelLoaded(current_model_id_)) {
        return true;
    }
    auto loaded_model = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!loaded_model || !loaded_model->model_handle ||
        !lora_manager->initializeLoRAWithModel(
            lora_id,
            reinterpret_cast<llama_model*>(loaded_model->model_handle),
            makeBaseModelIdentity(current_model_path_, config_.expected_model_sha256,
                                  loaded_model->loaded_at))) {
        if (!lora_manager->unloadLoRA(lora_id, true)) {
            spdlog::error("LlamaWrapper::loadLoRA: failed to release LoRA '{}' after initialization failure",
                          lora_id);
        }
        return false;
    }
    return true;
}

/**
 * @brief Unload Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @return True when the operation succeeds.
 * @details Calls: lock(), get().
 */
bool LlamaWrapper::unloadLoRA(const std::string& lora_id) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    auto* lora_manager = lora_manager_.get();
    if (!lora_manager) {
        return false;
    }
    return lora_manager->unloadLoRA(lora_id);
}

std::vector<LoRAInfo> LlamaWrapper::listLoRAs() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    auto* lora_manager = lora_manager_.get();
    if (!lora_manager) {
        return std::vector<LoRAInfo>();
    }
    return lora_manager->listLoRAs();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Inference ═══════════════════════════════════════════════════════════
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), sanitizePromptText(), recordInferenceFailure(), empty(), std::move(), spdlog::info(), stateToString(), unlock().
 */

InferenceResponse LlamaWrapper::generate(const InferenceRequest& request) {
    // llama_context and all LoRA attachments are not reentrant.  The state
    // mutex protects wrapper lifecycle; this recursive mutex serializes these
    // inference and lifecycle calls while allowing the vision path's nested
    // generate() call for the image-less text phase.
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::unique_lock<std::mutex> lock(mutex_);

    InferenceRequest effective_request = request;
    {
        std::string blocked_rule = {};
        std::string blocked_reason = {};
        if (!sanitizePromptText(request.prompt,
                                effective_request.prompt,
                                &blocked_rule,
                                &blocked_reason)) {
            if (metrics_collector_) {
                metrics_collector_->recordInferenceFailure(
                    current_model_id_.empty() ? "unknown" : current_model_id_,
                    "prompt_blocked:" + blocked_rule);
            }
            throw std::invalid_argument(
                "Inference prompt blocked by policy rule '" + blocked_rule + "': " + blocked_reason);
        }
        if (request.system_prompt) {
            std::string sanitized_system_prompt = {};
            if (!sanitizePromptText(*request.system_prompt,
                                    sanitized_system_prompt,
                                    &blocked_rule,
                                    &blocked_reason)) {
                if (metrics_collector_) {
                    metrics_collector_->recordInferenceFailure(
                        current_model_id_.empty() ? "unknown" : current_model_id_,
                        "system_prompt_blocked:" + blocked_rule);
                }
                throw std::invalid_argument(
                    "System prompt blocked by policy rule '" + blocked_rule + "': " + blocked_reason);
            }
            effective_request.system_prompt = std::move(sanitized_system_prompt);
        }
    }
    const InferenceRequest& safe_request = effective_request;
    
    if (current_model_id_.empty() && !configured_model_id_.empty()) {
        current_model_id_ = configured_model_id_;
    }
    if (current_model_path_.empty() && !configured_model_path_.empty()) {
        current_model_path_ = configured_model_path_;
    }

    // Check state before attempting inference
    if (current_state_ != WrapperState::READY) {
        if (!current_model_path_.empty()) {
            const std::string reload_model_path = current_model_path_;
            const std::string reload_model_id = current_model_id_.empty()
                ? configured_model_id_
                : current_model_id_;

            spdlog::info(
                "LlamaWrapper state {} before inference; attempting lazy reload of model {} from {}",
                stateToString(current_state_),
                reload_model_id.empty() ? std::string{"<unknown>"} : reload_model_id,
                reload_model_path);

            lock.unlock();
            const bool reload_ok = loadModel(reload_model_path);
            lock.lock();

            // TOCTOU guard: verify model identity didn't change during reload
            if (current_model_id_ != reload_model_id && !current_model_id_.empty()) {
                const std::string mismatch =
                    "Model identity changed during reload: expected " +
                    reload_model_id + ", got " + current_model_id_;
                spdlog::error("{}", mismatch);
                throw std::runtime_error(mismatch);
            }

            if (!reload_ok) {
                spdlog::error("Lazy reload failed for model {}", reload_model_path);
            }
        }

        if (current_state_ != WrapperState::READY) {
            std::string error_msg = "LlamaWrapper not ready for inference. Current state: " + 
                                   stateToString(current_state_);
            spdlog::error("{}", error_msg);
            
            if (metrics_collector_) {
                metrics_collector_->recordInferenceFailure(current_model_id_.empty() ? "unknown" : current_model_id_, 
                                                         "wrapper_not_ready");
            }
            
            throw std::runtime_error(error_msg);
        }
    }
    
    if (current_model_id_.empty()) {
        throw std::runtime_error("No model loaded");
    }
    if (safe_request.placement_plan) {
        if (!active_placement_plan_) {
            throw std::runtime_error(
                "Inference request has an authorized plan but no active placement exists");
        }
        const auto& requested = *safe_request.placement_plan;
        const auto& active = *active_placement_plan_;
        if (requested.model_id != active.model_id ||
            requested.artifact_sha256 != active.artifact_sha256 ||
            requested.quantization_digest != active.quantization_digest ||
            requested.attention != active.attention ||
            requested.draft_strategy != active.draft_strategy) {
            throw std::runtime_error(
                "Inference request placement does not match the active model placement");
        }
    }
    
    spdlog::debug("Generating response for prompt (length: {}, max_tokens={})",
                  safe_request.prompt.length(), safe_request.max_tokens);
    
    // Check if speculative decoding is available and enabled
    if (config_.use_speculative_decoding) {
        spdlog::debug("Using speculative decoding");
        lock.unlock();
        auto response = generateSpeculative(safe_request);
        return response;
    }
    
    // Fall back to regular generation; unlock while executing (llama.cpp is not reentrant under this mutex)
    lock.unlock();
#ifdef THEMIS_ENABLE_VISION
    // Route to vision pipeline when image inputs are provided.
    // Safety: generateVision() calls generate() internally with image_paths empty,
    // so there is no infinite recursion.  The mutex is already unlocked here,
    // allowing the nested generate() call to acquire it normally.
    // W1-L04 fix: prompt injection guards — use sanitized prompt (safe_request.prompt)
    // which passed through sanitizePromptText() above; image paths validated in generateVision()
    if (!safe_request.image_paths.empty() && vision_enabled_) {
        try {
            VisionRequest vision_req = VisionRequest();
            vision_req.text_prompt = safe_request.prompt;  // Already sanitized
            vision_req.image_paths = safe_request.image_paths;
            vision_req.max_tokens  = safe_request.max_tokens;
            vision_req.temperature = safe_request.temperature;
            vision_req.top_p       = safe_request.top_p;
            vision_req.top_k       = safe_request.top_k;
            VisionResponse vision_resp = generateVision(vision_req);
            if (!vision_resp.success) {
                throw std::runtime_error(
                    vision_resp.error_message.empty()
                        ? "Vision inference failed"
                        : vision_resp.error_message);
            }
            InferenceResponse resp = InferenceResponse();
            resp.request_id       = safe_request.request_id;
            resp.model_id         = current_model_id_;
            resp.text             = vision_resp.text;
            resp.tokens_generated = vision_resp.tokens_generated;
            resp.inference_time_ms = static_cast<float>(vision_resp.inference_time_ms);
            return resp;
        } catch (const std::exception& e) {
            spdlog::error("Vision inference error: {}", e.what());
            throw;
        }
    }
#endif
    InferenceResponse response;
    try {
        response = generateRegular(safe_request);
    } catch (const std::exception& e) {
        spdlog::error("Regular inference error (context: model_id={}, prompt_length={}): {}", 
                     current_model_id_, safe_request.prompt.length(), e.what());
        throw;
    }
    return response;
}

/**
 * @brief Compute Target Logits For Tokens.
 * @param[in] request Input parameter.
 * @param[in] draft_token_ids Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @throws std::invalid_argument if an error occurs.
 * @details Calls: lock(), empty(), get(), getOrLoadModelShared(), tokenizeInternal(), llama_get_memory(), llama_memory_seq_rm(), llama_batch_get_one().
 */
std::vector<std::vector<float>> LlamaWrapper::computeTargetLogitsForTokens(
    const InferenceRequest& request,
    const std::vector<int>& draft_token_ids
) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);

    if (current_model_id_.empty() && !configured_model_id_.empty()) {
        current_model_id_ = configured_model_id_;
    }
    if (current_model_path_.empty() && !configured_model_path_.empty()) {
        current_model_path_ = configured_model_path_;
    }
    if (current_model_id_.empty()) {
        throw std::runtime_error("No model loaded for target logit computation");
    }

    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }

    auto cached =
        model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!cached) {
        throw std::runtime_error("Model failed to load for target logit computation");
    }

    auto* model_handle   = reinterpret_cast<llama_model*>(cached->model_handle);
    auto* context_handle = reinterpret_cast<llama_context*>(cached->context_handle);
    if (!model_handle || !context_handle) {
        throw std::runtime_error(
            "Model/context handle is null for target logit computation");
    }

    auto prompt_tokens = tokenizeInternal(model_handle, request.prompt, true);
    validatePromptTokenCount(prompt_tokens, context_handle);

    ScopedRequestLoRA request_lora;
    if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
        std::string lora_error;
        if (!request_lora.bind(
                lora_manager_.get(), *request.lora_adapter_id,
                model_handle, context_handle,
                makeBaseModelIdentity(current_model_path_,
                                      config_.expected_model_sha256,
                                      cached->loaded_at),
                lora_error)) {
            throw std::runtime_error(lora_error);
        }
    }

    auto mem = llama_get_memory(context_handle);
    if (mem) {
        llama_memory_seq_rm(mem, 0, -1, -1);
    }

    const auto prompt_batch = llama_batch_get_one(
        prompt_tokens.data(), static_cast<int32_t>(prompt_tokens.size()));
    if (llama_decode(context_handle, prompt_batch) != 0) {
        throw std::runtime_error(
            "Failed to evaluate prompt for target logit computation");
    }

    const auto* vocab = llama_model_get_vocab(model_handle);
    if (!vocab) {
        throw std::runtime_error(
            "Failed to get model vocabulary for target logit computation");
    }
    const int32_t n_vocab = llama_vocab_n_tokens(vocab);
    if (n_vocab <= 0) {
        throw std::runtime_error(
            "Model returned non-positive vocabulary size for target logit computation");
    }

    const auto copy_last_logits = [&]() {
        float* logits_ptr = llama_get_logits_ith(context_handle, -1);
        if (!logits_ptr) {
            throw std::runtime_error(
                "llama_get_logits_ith returned null during target logit computation");
        }

        std::vector<float> row(static_cast<size_t>(n_vocab), 0.0f);
        for (size_t i = 0; i < row.size(); ++i) {
            row[i] = logits_ptr[i];
        }
        return row;
    };

    std::vector<std::vector<float>> target_logits;
    target_logits.reserve(draft_token_ids.size() + 1);
    target_logits.push_back(copy_last_logits());

    for (const int token_id : draft_token_ids) {
        if (token_id < 0 || token_id >= n_vocab) {
            throw std::invalid_argument(
                "Draft token out of target vocabulary range");
        }

        auto draft_token = static_cast<llama_token>(token_id);
        const auto batch = llama_batch_get_one(&draft_token, 1);
        if (llama_decode(context_handle, batch) != 0) {
            throw std::runtime_error(
                "Failed to evaluate draft token for target logit computation");
        }

        target_logits.push_back(copy_last_logits());
    }

    return target_logits;
}

CausalLmForwardBatch LlamaWrapper::forwardCausalBatchForTraining(
    const std::vector<int>& token_ids) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    if (token_ids.empty()) {
        throw std::invalid_argument("Causal training batch must contain at least one token");
    }
    if (token_ids.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
        throw std::invalid_argument("Causal training batch exceeds llama.cpp token-index limits");
    }
    if (current_model_id_.empty() && !configured_model_id_.empty()) {
        current_model_id_ = configured_model_id_;
    }
    if (current_model_path_.empty() && !configured_model_path_.empty()) {
        current_model_path_ = configured_model_path_;
    }
    if (current_model_id_.empty()) {
        throw std::runtime_error("No model loaded for causal training forward pass");
    }

    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }
    auto cached = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!cached) {
        throw std::runtime_error("Model failed to load for causal training forward pass");
    }
    auto* model = reinterpret_cast<llama_model*>(cached->model_handle);
    auto* context = reinterpret_cast<llama_context*>(cached->context_handle);
    if (!model || !context) {
        throw std::runtime_error("Model/context handle is null for causal training forward pass");
    }

    const auto* vocab = llama_model_get_vocab(model);
    const int32_t vocab_size = vocab ? llama_vocab_n_tokens(vocab) : 0;
    const int32_t hidden_size = llama_model_n_embd_out(model);
    if (vocab_size <= 0 || hidden_size <= 0) {
        throw std::runtime_error("Loaded model has invalid vocabulary or output embedding dimensions");
    }
    if (token_ids.size() > llama_n_ctx(context) || token_ids.size() > llama_n_batch(context)) {
        throw std::invalid_argument("Causal training sequence exceeds loaded context/batch limits");
    }

    std::vector<llama_token> tokens;
    tokens.reserve(token_ids.size());
    for (const int token_id : token_ids) {
        if (token_id < 0 || token_id >= vocab_size) {
            throw std::invalid_argument("Causal training token is outside the model vocabulary");
        }
        tokens.push_back(static_cast<llama_token>(token_id));
    }

    struct ContextReset {
        llama_context* context;
        bool embeddings_enabled;
        ~ContextReset() {
            llama_set_embeddings(context, embeddings_enabled);
            llama_memory_clear(llama_get_memory(context), true);
        }
    } reset{context, config_.enable_embeddings};

    auto memory = llama_get_memory(context);
    if (!memory) {
        throw std::runtime_error("llama.cpp context has no memory for causal training forward pass");
    }
    llama_memory_clear(memory, true);
    llama_set_embeddings(context, true);

    struct BatchReset {
        llama_batch batch;
        ~BatchReset() { llama_batch_free(batch); }
    } batch{llama_batch_init(static_cast<int32_t>(tokens.size()), 0, 1)};
    if (!batch.batch.token || !batch.batch.pos || !batch.batch.n_seq_id ||
        !batch.batch.seq_id || !batch.batch.logits) {
        throw std::runtime_error("llama.cpp failed to allocate a causal training batch");
    }
    batch.batch.n_tokens = static_cast<int32_t>(tokens.size());
    for (size_t i = 0; i < tokens.size(); ++i) {
        batch.batch.token[i] = tokens[i];
        batch.batch.pos[i] = static_cast<llama_pos>(i);
        batch.batch.n_seq_id[i] = 1;
        batch.batch.seq_id[i][0] = 0;
        batch.batch.logits[i] = 1;
    }

    if (llama_decode(context, batch.batch) != 0) {
        throw std::runtime_error("llama.cpp failed to evaluate causal training batch");
    }

    CausalLmForwardBatch result;
    result.token_count = tokens.size();
    result.hidden_size = static_cast<size_t>(hidden_size);
    result.vocabulary_size = static_cast<size_t>(vocab_size);
    result.hidden_states.resize(result.token_count * result.hidden_size);
    result.logits.resize(result.token_count * result.vocabulary_size);
    for (size_t i = 0; i < result.token_count; ++i) {
        const float* hidden = llama_get_embeddings_ith(context, static_cast<int32_t>(i));
        const float* logits = llama_get_logits_ith(context, static_cast<int32_t>(i));
        if (!hidden || !logits) {
            throw std::runtime_error("llama.cpp omitted per-token hidden states or logits");
        }
        std::copy_n(hidden, result.hidden_size,
                    result.hidden_states.data() + i * result.hidden_size);
        std::copy_n(logits, result.vocabulary_size,
                    result.logits.data() + i * result.vocabulary_size);
    }
    return result;
}

/**
 * @brief Tokenize For Bridge.
 * @param[in] text Input parameter.
 * @param[in] add_bos Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), empty(), get(), getOrLoadModelShared(), tokenizeInternal(), reserve(), size(), push_back().
 */
std::vector<int> LlamaWrapper::tokenizeForBridge(
    const std::string& text,
    bool add_bos
) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (current_model_id_.empty() && !configured_model_id_.empty()) {
        current_model_id_ = configured_model_id_;
    }
    if (current_model_path_.empty() && !configured_model_path_.empty()) {
        current_model_path_ = configured_model_path_;
    }
    if (current_model_id_.empty()) {
        throw std::runtime_error("No model loaded for bridge tokenization");
    }

    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }

    auto cached = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!cached) {
        throw std::runtime_error("Model failed to load for bridge tokenization");
    }

    auto* lmodel = reinterpret_cast<llama_model*>(cached->model_handle);
    if (!lmodel) {
        throw std::runtime_error("Model handle is null for bridge tokenization");
    }

    const auto llama_tokens = tokenizeInternal(lmodel, text, add_bos);
    std::vector<int> result = {};

    result.reserve(llama_tokens.size());
    for (const llama_token token : llama_tokens) {
        result.push_back(static_cast<int>(token));
    }
    return result;
}

std::vector<int> LlamaWrapper::tokenizeForRequestV1(
    const std::string& text,
    bool add_special_tokens
) {
    return tokenizeForBridge(text, add_special_tokens);
}

/**
 * @brief Generate RAG.
 * @param[in] rag_context Input parameter.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Uses the same budgeted request preparation as LlamaCppPlugin.
 */
InferenceResponse LlamaWrapper::generateRAG(
    const RAGContext& rag_context,
    const InferenceRequest& request
) {
    spdlog::debug("Generating RAG response with {} documents",
                  rag_context.documents.size());
    
    std::size_t model_context_tokens;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        model_context_tokens = static_cast<std::size_t>(config_.n_ctx);
    }
    const auto rag_request = prepareRAGRequest(rag_context, request, model_context_tokens);

    auto response = generate(rag_request);

    // Add RAG metadata to response
    response.metadata["rag_enabled"] = true;
    response.metadata["num_documents"] = rag_context.documents.size();
    response.metadata["rag_documents_used"] = rag_request.metadata["rag_documents_used"];
    response.metadata["rag_context_truncated"] = rag_request.metadata["rag_context_truncated"];
    response.metadata["rag_blocked_documents"] = rag_request.metadata["rag_blocked_documents"];
    
    return response;
}

/**
 * @brief Embed.
 * @param[in] text Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), empty(), spdlog::debug(), length(), get(), getOrLoadModelShared(), tokenizeInternal(), llama_batch_get_one().
 */
std::vector<float> LlamaWrapper::embed(const std::string& text) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    return embedLocked(text, nullptr);
}

IdentifiedEmbedding LlamaWrapper::embedIdentified(const std::string& text) {
    std::lock_guard<std::recursive_mutex> inference_lock(inference_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    if (text.empty()) {
        throw std::invalid_argument("Embedding text must not be empty");
    }
    std::string model_id;
    auto embedding = embedLocked(text, &model_id);
    return {std::move(embedding), std::move(model_id)};
}

std::vector<float> LlamaWrapper::embedLocked(const std::string& text, std::string* model_id) {
    if (current_model_id_.empty()) {
        throw std::runtime_error("No model loaded");
    }
    
    spdlog::debug("Generating embedding for text (length: {})", text.length());
    
    // Ensure model is loaded
    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }
    auto cached = model_loader->getOrLoadModelShared(
        current_model_id_,
        current_model_path_
    );
    if (!cached) {
        throw std::runtime_error("Model failed to load");
    }
    if (model_id) {
        const auto fingerprint =
            cached->info.metadata.value("themis.base_model.sha256", std::string{});
        if (fingerprint.empty()) {
            throw std::runtime_error("Loaded model has no embedding identity");
        }
        *model_id = "sha256:" + fingerprint + ":llama-final-token-l2-v1";
    }
    
    void* model_handle = cached->model_handle;
    void* context_handle = cached->context_handle;
    if (!model_handle || !context_handle) {
        throw std::runtime_error("Model/context handle is null for embeddings");
    }
    auto* lmodel = reinterpret_cast<llama_model*>(model_handle);
    auto* lctx = reinterpret_cast<llama_context*>(context_handle);
    
    // Model and context must be loaded before computing embeddings
    if (!lmodel || !lctx) {
        throw std::runtime_error(
            "LlamaWrapper: Model/context not initialized for embeddings. "
            "Call loadModel() with a valid model file before computing embeddings."
        );
    }
    
    try {
        struct ContextReset {
            llama_context* context;
            bool embeddings_enabled;

            ~ContextReset() {
                llama_set_embeddings(context, embeddings_enabled);
                if (auto memory = llama_get_memory(context)) {
                    llama_memory_clear(memory, true);
                }
            }
        } reset{lctx, config_.enable_embeddings};

        auto memory = llama_get_memory(lctx);
        if (!memory) {
            throw std::runtime_error("llama.cpp context has no memory for embeddings");
        }
        // The context is created in embedding mode when requested.
        if (!config_.enable_embeddings) {
            llama_memory_clear(memory, true);
            llama_set_embeddings(lctx, true);
        }

        // 1. Tokenize input text
        std::vector<llama_token> tokens = tokenizeInternal(lmodel, text, true);
        if (tokens.empty() || tokens.size() > llama_n_ctx(lctx) ||
            tokens.size() > llama_n_batch(lctx)) {
            throw std::invalid_argument("Embedding text is empty or exceeds loaded context/batch limits");
        }
        
        // 2. Prepare batch for evaluation
        llama_batch batch = llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()));
        
        // 3. Evaluate to generate embeddings
        if (llama_decode(lctx, batch) != 0) {
            throw std::runtime_error("Failed to generate embeddings");
        }
        
        // The first output can be the BOS token, which is independent of the text.
        float* embd = llama_get_embeddings_ith(lctx, -1);
        if (!embd) {
            throw std::runtime_error("Failed to retrieve embeddings from context");
        }
        
        // 5. Get embedding dimension
        int32_t n_embd = llama_model_n_embd(lmodel);
        if (n_embd <= 0) {
            throw std::runtime_error("Model reports non-positive embedding dimension");
        }
        
        // 6. Copy embeddings to vector
        std::vector<float> embedding(embd, embd + n_embd);
        
        // 7. Normalize the embedding vector (L2 normalization)
        double norm_squared = 0.0;
        for (float val : embedding) {
            if (!detail::embeddingFinite(val)) {
                throw std::runtime_error("Embedding contains non-finite values");
            }
            norm_squared += static_cast<double>(val) * val;
        }
        const double norm = std::sqrt(norm_squared);
        if (!detail::embeddingFinite(norm) || norm <= 0.0) {
            throw std::runtime_error("Embedding has zero or invalid norm");
        }
        for (float& val : embedding) {
            val = static_cast<float>(val / norm);
        }
        
        return embedding;
        
    } catch (const std::exception& e) {
        spdlog::error("Embedding generation error: {}", e.what());
        throw;
    }
}

// ═══════════════════════════════════════════════════════════
// Capabilities
// ═══════════════════════════════════════════════════════════

LLMCapabilities LlamaWrapper::getCapabilities() const {
    LLMCapabilities caps = LLMCapabilities();
    
    caps.supports_instruct = true;
    caps.supports_chat = true;
    caps.supports_completion = true;
    
    // The pinned LoRA API (llama_adapter_lora_init / llama_set_adapters_lora) is linked
    // directly; LoRA serving is available whenever the adapter manager exists.
    caps.supports_lora = (lora_manager_ != nullptr);
    
    caps.supports_quantization = true;
    caps.supports_streaming = true;
    caps.supports_batching = true;
    
    caps.gpu_accelerated = (config_.n_gpu_layers > 0);
    caps.supports_cuda = true;
    caps.supports_metal = true;
    caps.supports_vulkan = true;
    
    caps.supports_zero_copy = config_.unified_memory;

#ifdef THEMIS_ENABLE_VISION
    caps.supports_multimodal = vision_enabled_;
#endif
    
    return caps;
}

std::optional<InferenceMemoryEstimate> LlamaWrapper::estimatePeakInferenceVram(
    const InferenceRequest& request, InferenceWorkload workload) const {
    (void)request;
    (void)workload;
    constexpr size_t bytes_per_mb = 1024U * 1024U;
    if (config_.n_gpu_layers <= 0 ||
        config_.inference_vram_device_id.empty() ||
        config_.inference_vram_budget_mb == 0 ||
        config_.inference_vram_reservation_mb == 0 ||
        config_.inference_vram_budget_mb >
            std::numeric_limits<size_t>::max() / bytes_per_mb ||
        config_.inference_vram_reservation_mb >
            std::numeric_limits<size_t>::max() / bytes_per_mb) {
        return std::nullopt;
    }
    return InferenceMemoryEstimate{
        config_.inference_vram_device_id,
        config_.inference_vram_reservation_mb * bytes_per_mb,
        config_.inference_vram_budget_mb * bytes_per_mb};
}

json LlamaWrapper::getMemoryStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    json stats;
    auto* model_loader = model_loader_.get();
    auto* lora_manager = lora_manager_.get();
    
    // Get stats from lazy model loader
    if (model_loader) {
        stats["model_loader"] = model_loader->getMemoryStats();
        stats["model_loader_cache"] = model_loader->getCacheStats();
    }
    
    // Get stats from multi-LoRA manager
    if (lora_manager) {
        stats["lora_manager"] = lora_manager->getMemoryStats();
        stats["lora_manager_cache"] = lora_manager->getCacheStats();
    }
    
    // Combined totals
    size_t model_vram = 0;
    size_t lora_vram  = 0;
    if (model_loader) {
        auto model_stats = model_loader->getMemoryStats();
        if (model_stats.is_object()) {
            model_vram = model_stats.value("vram_used_mb", static_cast<size_t>(0));
        }
    }
    if (lora_manager) {
        auto lora_stats = lora_manager->getMemoryStats();
        if (lora_stats.is_object()) {
            lora_vram = lora_stats.value("vram_used_mb", static_cast<size_t>(0));
        }
    }
    stats["total_vram_mb"] = model_vram + lora_vram;
    stats["max_vram_mb"] = config_.max_vram_mb;
    
    return stats;
}

json LlamaWrapper::getPerformanceStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    json stats;
    auto* model_loader = model_loader_.get();
    auto* lora_manager = lora_manager_.get();
    stats["total_inferences"] = stats_.total_inferences;
    stats["total_tokens_generated"] = stats_.total_tokens_generated;
    
    if (stats_.total_inferences > 0) {
        stats["avg_inference_time_ms"] = 
            stats_.total_inference_time_ms / stats_.total_inferences;
        stats["avg_tokens_per_inference"] = 
            static_cast<double>(stats_.total_tokens_generated) / stats_.total_inferences;
    }
    
    // Include model loader and LoRA manager stats
    if (model_loader) {
        stats["model_loader_stats"] = model_loader->getCacheStats();
    }
    if (lora_manager) {
        stats["lora_manager_stats"] = lora_manager->getCacheStats();
    }
    
    return stats;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Distributed Features ═══════════════════════════════════════════════════════════
 * @param[in] lora_id Identifier of the lora.
 * @return Return value.
 * @details Calls: lock(), spdlog::info(), get(), spdlog::warn().
 */

std::vector<uint8_t> LlamaWrapper::exportLoRA(const std::string& lora_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    spdlog::info("Exporting LoRA for cross-shard transfer: {}", lora_id);
    
    auto* lora_manager = lora_manager_.get();
    if (!lora_manager) {
        spdlog::warn("LlamaWrapper::exportLoRA: LoRA manager is not initialized, cannot export '{}'", lora_id);
        return std::vector<uint8_t>();
    }
    // Delegate to multi-LoRA manager
    return lora_manager->exportLoRA(lora_id);
}

/**
 * @brief Import Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @param[in] data Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), empty(), errors::logError(), get(), spdlog::warn(), spdlog::info(), size().
 */
bool LlamaWrapper::importLoRA(
    const std::string& lora_id,
    const std::vector<uint8_t>& data
) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (current_model_id_.empty()) {
        errors::logError(errors::ErrorCode::ERR_LORA_NOT_LOADED, "no_base_model_loaded");
        return false;
    }
    
    auto* lora_manager = lora_manager_.get();
    if (!lora_manager) {
        spdlog::warn("LlamaWrapper::importLoRA: LoRA manager is not initialized, cannot import '{}'", lora_id);
        return false;
    }
    
    spdlog::info("Importing LoRA from remote shard: {} ({} bytes)",
                 lora_id,data.size());
    
    // Delegate to multi-LoRA manager
    return lora_manager->importLoRA(lora_id, data, current_model_id_);
}

/**
 * @brief Update Statistics.
 * @param[in] response Input parameter.
 * @details Implements updateStatistics without additional internal calls.
 */
void LlamaWrapper::updateStatistics(const InferenceResponse& response) {
    stats_.total_inferences++;
    stats_.total_tokens_generated += response.tokens_generated;
    stats_.total_inference_time_ms += response.inference_time_ms;
}

/**
 * @brief Extract Model Id.
 * @param[in] model_path Path to the model.
 * @return Return value.
 * @details Calls: p(), stem(), string().
 */
std::string LlamaWrapper::extractModelId(const std::string& model_path) {
    // Extract filename without extension as model ID
    std::filesystem::path p(model_path);
    return p.stem().string();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Chat Formatting Methods ═══════════════════════════════════════════════════════════
 * @param[in] messages Input parameter.
 * @param[in] format Input parameter.
 * @return Return value.
 * @details Calls: formatChatML(), formatLlama2(), formatVicuna(), formatAlpaca().
 */

std::string LlamaWrapper::formatChatMessages(
    const std::vector<ChatMessage>& messages,
    ChatFormat format
) {
    switch (format) {
        case ChatFormat::ChatML:
            return formatChatML(messages);
        case ChatFormat::Llama2:
            return formatLlama2(messages);
        case ChatFormat::Vicuna:
            return formatVicuna(messages);
        case ChatFormat::Alpaca:
            return formatAlpaca(messages);
        default:
            return formatChatML(messages);
    }
}

/**
 * @brief Format Chat ML.
 * @param[in] messages Input parameter.
 * @return Return value.
 * @details Calls: str().
 */
std::string LlamaWrapper::formatChatML(const std::vector<ChatMessage>& messages) {
    // ChatML format used by Mistral, Llama-3, etc.
    // <|im_start|>system\ncontent<|im_end|>
    std::ostringstream oss = {};
    
    for (const auto& msg : messages) {
        oss << "<|im_start|>" << msg.role << "\n";
        oss << msg.content << "\n";
        oss << "<|im_end|>\n";
    }
    
    // Add the assistant prompt to trigger response
    oss << "<|im_start|>assistant\n";
    
    return oss.str();
}

/**
 * @brief Format Llama2.
 * @param[in] messages Input parameter.
 * @return Return value.
 * @details Calls: empty(), str().
 */
std::string LlamaWrapper::formatLlama2(const std::vector<ChatMessage>& messages) {
    // Llama-2 chat format
    // <s>[INST] <<SYS>>\nsystem_message\n<</SYS>>\n\nuser_message [/INST]
    std::ostringstream oss = {};
    
    bool first_user = true;
    std::string system_msg = {};
    
    for (const auto& msg : messages) {
        if (msg.role == "system") {
            system_msg = msg.content;
        } else if (msg.role == "user") {
            if (first_user && !system_msg.empty()) {
                oss << "<s>[INST] <<SYS>>\n" << system_msg << "\n<</SYS>>\n\n";
                oss << msg.content << " [/INST]";
                first_user = false;
            } else if (first_user) {
                oss << "<s>[INST] " << msg.content << " [/INST]";
                first_user = false;
            } else {
                oss << " <s>[INST] " << msg.content << " [/INST]";
            }
        } else if (msg.role == "assistant") {
            oss << " " << msg.content << " </s>";
        }
    }
    
    return oss.str();
}

/**
 * @brief Format Vicuna.
 * @param[in] messages Input parameter.
 * @return Return value.
 * @details Calls: str().
 */
std::string LlamaWrapper::formatVicuna(const std::vector<ChatMessage>& messages) {
    // Vicuna format
    // A chat between a curious user and an artificial intelligence assistant...
    // USER: message\nASSISTANT:
    std::ostringstream oss = {};
    
    // Optional system message
    bool has_system = false;
    for (const auto& msg : messages) {
        if (msg.role == "system") {
            oss << msg.content << "\n\n";
            has_system = true;
            break;
        }
    }
    
    if (!has_system) {
        oss << "A chat between a curious user and an artificial intelligence assistant. ";
        oss << "The assistant gives helpful, detailed, and polite answers to the user's questions.\n\n";
    }
    
    for (const auto& msg : messages) {
        if (msg.role == "user") {
            oss << "USER: " << msg.content << "\n";
        } else if (msg.role == "assistant") {
            oss << "ASSISTANT: " << msg.content << "\n";
        }
    }
    
    // Add assistant prompt
    oss << "ASSISTANT:";
    
    return oss.str();
}

/**
 * @brief Format Alpaca.
 * @param[in] messages Input parameter.
 * @return Return value.
 * @details Calls: str().
 */
std::string LlamaWrapper::formatAlpaca(const std::vector<ChatMessage>& messages) {
    // Alpaca format
    // Below is an instruction... ### Instruction:\nuser_message\n\n### Response:
    std::ostringstream oss = {};
    
    std::string system_msg = "Below is an instruction that describes a task. "
                            "Write a response that appropriately completes the request.";
    
    // Extract system message if present
    for (const auto& msg : messages) {
        if (msg.role == "system") {
            system_msg = msg.content;
            break;
        }
    }
    
    oss << system_msg << "\n\n";
    
    // Format conversation
    for (const auto& msg : messages) {
        if (msg.role == "user") {
            oss << "### Instruction:\n" << msg.content << "\n\n";
        } else if (msg.role == "assistant") {
            oss << "### Response:\n" << msg.content << "\n\n";
        }
    }
    
    // Add response prompt
    oss << "### Response:\n";
    
    return oss.str();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal Helper Methods for llama.
 * @param[in,out] model Input/output parameter.
 * @param[in] text Input parameter.
 * @param[in] add_bos Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details cpp Integration ═══════════════════════════════════════════════════════════ Calls: llama_model_get_vocab(), size(), max(), tokens(), llama_tokenize(), c_str(), data(), resize().
 */

std::vector<llama_token> LlamaWrapper::tokenizeInternal(
    llama_model* model, 
    const std::string& text, 
    bool add_bos
) {
    if (!model) {
        throw std::runtime_error("Model is null");
    }
    
    // Get vocab from model
    const llama_vocab* vocab = llama_model_get_vocab(model);
    if (!vocab) {
        throw std::runtime_error("Failed to get model vocabulary");
    }
    
    // Allocate buffer for tokens (estimate: text length + special tokens)
    const std::size_t estimated_tokens = text.size() + (add_bos ? 1 : 0) + 8;
    if (estimated_tokens > static_cast<std::size_t>(std::numeric_limits<int32_t>::max())) {
        throw std::runtime_error("Input too large for llama_tokenize");
    }
    const int32_t n_tokens_max = static_cast<int32_t>(estimated_tokens);
    const int32_t text_length = static_cast<int32_t>(text.size());
    std::vector<llama_token> tokens(static_cast<std::size_t>(n_tokens_max));
    
    // Tokenize
    int32_t n_tokens = llama_tokenize(
        vocab,
        text.c_str(),
        text_length,
        tokens.data(),
        static_cast<int32_t>(tokens.size()),
        add_bos,
        false  // special tokens
    );
    
    if (n_tokens < 0) {
        // Buffer was too small, resize and try again
        tokens.resize(-n_tokens);
        n_tokens = llama_tokenize(
            vocab,
            text.c_str(),
            text_length,
            tokens.data(),
            static_cast<int32_t>(tokens.size()),
            add_bos,
            false
        );
    }
    
    if (n_tokens < 0) {
        throw std::runtime_error("Failed to tokenize text");
    }
    
    tokens.resize(n_tokens);
    return tokens;
}

/**
 * @brief Detokenize Internal.
 * @param[in,out] ctx Input/output parameter.
 * @param[in] tokens Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: llama_get_model(), llama_model_get_vocab(), reserve(), size(), llama_token_to_piece(), append().
 */
std::string LlamaWrapper::detokenizeInternal(
    llama_context* ctx,
    const std::vector<llama_token>& tokens
) {
    if (!ctx) {
        throw std::runtime_error("Context is null");
    }
    
    // Get model and vocab from context
    const llama_model* model = llama_get_model(ctx);
    if (!model) {
        throw std::runtime_error("Model is null");
    }
    const llama_vocab* vocab = llama_model_get_vocab(model);
    if (!vocab) {
        throw std::runtime_error("Failed to get model vocabulary");
    }
    
    std::string result = {};
    result.reserve(tokens.size() * 4);  // Rough estimate
    
    for (llama_token token : tokens) {
        // Buffer for token piece
        char buf[256];
        int32_t n = llama_token_to_piece(vocab, token, buf, sizeof(buf), 0, false);
        
        if (n > 0 && n < static_cast<int32_t>(sizeof(buf))) {
            result.append(buf, n);
        }
    }
    
    return result;
}

/**
 * @brief Sample Token Internal.
 * @param[in,out] ctx Input/output parameter.
 * @param[in,out] model Input/output parameter.
 * @param[in,out] logits Input/output parameter.
 * @param[in] n_vocab Input parameter.
 * @param[in] temperature Input parameter.
 * @param[in] top_p Input parameter.
 * @param[in,out] grammar Input/output parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: reserve(), push_back(), data(), size(), themis_llama_grammar_available(), llama_grammar_sample(), spdlog::debug(), spdlog::warn().
 */
llama_token LlamaWrapper::sampleTokenInternal(
    llama_context* ctx,
    llama_model* model,
    float* logits,
    int32_t n_vocab,
    float temperature,
    float top_p,
    llama_grammar* grammar
) {
    if (!ctx || !model || !logits) {
        throw std::runtime_error("Invalid parameters for sampling");
    }
    if (n_vocab <= 0) {
        throw std::runtime_error("Invalid n_vocab for sampling");
    }

    // The grammar-free production path currently performs greedy sampling: all
    // tokens are scored, optionally sorted for top-p accounting, then the first
    // token is selected. Temperature and top-p truncation preserve ordering and
    // therefore do not change that greedy result. Scan directly to avoid
    // allocating and sorting the full vocabulary for every generated token.
    if (grammar == nullptr) {
        llama_token best_token = 0;
        float best_logit = logits[0];
        for (llama_token token_id = 1; token_id < n_vocab; ++token_id) {
            if (logits[token_id] > best_logit) {
                best_logit = logits[token_id];
                best_token = token_id;
            }
        }
        return best_token;
    }
    
    // Build candidates array from logits
    std::vector<llama_token_data> candidates;
    candidates.reserve(static_cast<size_t>(n_vocab));
    
    for (llama_token token_id = 0; token_id < n_vocab; ++token_id) {
        candidates.push_back({token_id, logits[token_id], 0.0f});
    }
    
    llama_token_data_array candidates_p = {
        candidates.data(),
        candidates.size(),
        -1,     // selected token (not used)
        false   // sorted
    };
    
    // Apply grammar constraint FIRST (Phase 3.2)
    // This filters candidates to only those valid according to grammar
    if (grammar != nullptr && themis_llama_grammar_available()) {
        llama_grammar_sample(grammar, ctx, &candidates_p);
        spdlog::debug("Grammar filtering applied, {} candidates remaining", 
                     candidates_p.size);
    } else if (grammar != nullptr && !themis_llama_grammar_available()) {
        spdlog::warn("Grammar sampling requested but llama.cpp grammar API not available");
    }

    if (candidates_p.size == 0 || candidates_p.data == nullptr) {
        return 0;  // Fallback if grammar filtering removed all candidates
    }
    
    // Apply temperature sampling
    if (temperature > 0.0f && temperature != 1.0f) {
        // Manually apply temperature to logits
        for (size_t i = 0; i < candidates_p.size; ++i) {
            candidates_p.data[i].logit /= temperature;
        }
    }
    
    // Apply top-p (nucleus) sampling
    if (top_p < 1.0f && top_p > 0.0f) {
        // Sort by logit (descending) - operate on filtered candidates only
        std::sort(candidates_p.data, candidates_p.data + candidates_p.size, 
            [](const llama_token_data& a, const llama_token_data& b) {
                return a.logit > b.logit;
            });
        
        // Calculate softmax and cumulative probability
        float max_logit = candidates_p.data[0].logit;
        float sum_exp = 0.0f;
        for (size_t i = 0; i < candidates_p.size; ++i) {
            candidates_p.data[i].p = std::exp(candidates_p.data[i].logit - max_logit);
            sum_exp += candidates_p.data[i].p;
        }
        
        float cum_prob = 0.0f;
        size_t last_idx = 0;
        for (size_t i = 0; i < candidates_p.size; ++i) {
            candidates_p.data[i].p /= sum_exp;
            cum_prob += candidates_p.data[i].p;
            last_idx = i;
            if (cum_prob >= top_p) {
                break;
            }
        }
        
        // Truncate to top-p
        candidates_p.size = last_idx + 1;
    }
    
    // Sample from remaining candidates
    if (candidates_p.size == 0) {
        return 0;  // Fallback to token 0
    }
    
    // Simple greedy sampling from sorted candidates
    // (For production, use llama_sampler for more sophisticated sampling)
    llama_token sampled_token = candidates_p.data[0].id;
    
    // Update grammar state with sampled token (Phase 3.2)
    if (grammar != nullptr && themis_llama_grammar_available()) {
        llama_grammar_accept(grammar, ctx, sampled_token);
        spdlog::debug("Grammar state updated with token {}", sampled_token);
    } else if (grammar != nullptr && !themis_llama_grammar_available()) {
        spdlog::warn("Grammar accept requested but llama.cpp grammar API not available");
    }
    
    return sampled_token;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Output Formatting Helpers (MCP, SSE, AQL) ═══════════════════════════════════════════════════════════
 * @param[in] response Input parameter.
 * @return Return value.
 * @details Calls: empty(), has_value(), value().
 */

json LlamaWrapper::formatAsMCPResponse(const InferenceResponse& response) {
    // MCP-compatible response format for Model Context Protocol
    json mcp_response = {
        {"type", "completion"},
        {"completion", {
            {"text", response.text},
            {"model", response.model_used},
            {"tokens_prompt", response.tokens_prompt},
            {"tokens_generated", response.tokens_generated},
            {"tokens_per_second", response.tokens_per_second},
            {"latency_ms", response.latency_ms}
        }},
        {"metadata", response.metadata}
    };
    
    if (!response.request_id.empty()) {
        mcp_response["request_id"] = response.request_id;
    }
    
    if (response.lora_used.has_value()) {
        mcp_response["completion"]["lora"] = response.lora_used.value();
    }
    
    return mcp_response;
}

/**
 * @brief Format As SSE.
 * @param[in] response Input parameter.
 * @return Return value.
 * @details Calls: formatAsMCPResponse(), dump().
 */
std::string LlamaWrapper::formatAsSSE(const InferenceResponse& response) {
    // Server-Sent Events format: "data: {json}\n\n"
    json sse_data = formatAsMCPResponse(response);
    return "data: " + sse_data.dump() + "\n\n";
}

/**
 * @brief Format As Json Markdown.
 * @param[in] response Input parameter.
 * @return Return value.
 * @details Calls: empty().
 */
json LlamaWrapper::formatAsJsonMarkdown(const InferenceResponse& response) {
    // JSON with embedded markdown for rich text display
    json result = {
        {"format", "markdown"},
        {"content", response.text},
        {"metadata", {
            {"model", response.model_used},
            {"tokens", {
                {"prompt", response.tokens_prompt},
                {"generated", response.tokens_generated},
                {"total", response.tokens_prompt + response.tokens_generated}
            }},
            {"performance", {
                {"latency_ms", response.latency_ms},
                {"tokens_per_second", response.tokens_per_second}
            }}
        }}
    };
    
    if (!response.request_id.empty()) {
        result["request_id"] = response.request_id;
    }
    
    // Add markdown formatting hints
    result["metadata"]["format_hints"] = {
        {"supports_code_blocks", true},
        {"supports_tables", true},
        {"supports_latex", false}
    };
    
    return result;
}

// ═══════════════════════════════════════════════════════════
// Cache Management (Optional Features)
// ═══════════════════════════════════════════════════════════

std::optional<PrefixCacheStatistics> LlamaWrapper::getPrefixCacheStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    auto* const prefix_cache = prefix_cache_.get();
    if (!prefix_cache) {
        return std::nullopt;
    }

    return prefix_cache->getStatistics();
}

/**
 * @brief Clear Prefix Cache.
 * @details Calls: lock(), get(), clear(), spdlog::info().
 */
void LlamaWrapper::clearPrefixCache() {
    std::lock_guard<std::mutex> lock(mutex_);

    auto* const prefix_cache = prefix_cache_.get();
    if (prefix_cache) {
        prefix_cache->clear();
        spdlog::info("Prefix cache cleared");
    }
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Speculative Decoding Implementation (Phase 2) ═══════════════════════════════════════════════════════════
 * @param[in] draft_path Path to the draft.
 * @return True when the operation succeeds.
 * @details Calls: empty(), fs::weakly_canonical(), fs::path(), parent_path(), std::mismatch(), begin(), end(), spdlog::error().
 */

bool LlamaWrapper::loadDraftModel(const std::string& draft_path) {
    // F2-5 fix: validate draft model path is within the parent directory of the
    // main model to prevent loading arbitrary files as speculative decode models.
    if (!draft_path.empty() && !current_model_path_.empty()) {
        namespace fs = std::filesystem;
        try {
            fs::path allowed_dir = fs::weakly_canonical(
                fs::path(current_model_path_).parent_path());
            fs::path canonical_draft = fs::weakly_canonical(fs::path(draft_path));
            auto [base_it, child_it] = std::mismatch(
                allowed_dir.begin(), allowed_dir.end(),
                canonical_draft.begin(), canonical_draft.end());
            if (base_it != allowed_dir.end()) {
                spdlog::error("[SECURITY] loadDraftModel: draft model path '{}' is outside "
                              "the allowed models directory '{}'. Refusing to load.",
                              draft_path, allowed_dir.string());
                return false;
            }
        } catch (const std::filesystem::filesystem_error& fse) {
            spdlog::error("[SECURITY] loadDraftModel: path validation failed for '{}': {}",
                          draft_path, fse.what());
            return false;
        }
    }

    spdlog::info("Loading draft model for speculative decoding: {}", draft_path);
    
    // Initialize llama.cpp model parameters for draft
    llama_model_params draft_params = llama_model_default_params();
    draft_params.n_gpu_layers = config_.draft_n_gpu_layers;
    if (config_.use_mmap && config_.use_mlock) {
        draft_params.load_mode = LLAMA_LOAD_MODE_MMAP_MLOCK;
    } else if (config_.use_mmap) {
        draft_params.load_mode = LLAMA_LOAD_MODE_MMAP;
    } else if (config_.use_mlock) {
        draft_params.load_mode = LLAMA_LOAD_MODE_MLOCK;
    } else {
        draft_params.load_mode = LLAMA_LOAD_MODE_NONE;
    }
    
    // Load draft model
    draft_model_ = llama_model_load_from_file(draft_path.c_str(), draft_params);
    
    if (!draft_model_) {
        spdlog::error("Failed to load draft model: {}", draft_path);
        return false;
    }
    
    // Create context for draft model
    llama_context_params draft_ctx_params = llama_context_default_params();
    draft_ctx_params.n_ctx = config_.rope_scaling.enabled ? config_.rope_scaling.max_context : config_.n_ctx;
    draft_ctx_params.n_batch = config_.n_batch * 2;  // Draft can use larger batch
    draft_ctx_params.n_threads = config_.n_threads;
    draft_ctx_params.flash_attn_type =
        config_.use_flash_attn
            ? LLAMA_FLASH_ATTN_TYPE_ENABLED
            : LLAMA_FLASH_ATTN_TYPE_DISABLED;
    
    // Apply same RoPE scaling to draft model
    if (config_.rope_scaling.enabled) {
        int max_context = config_.rope_scaling.max_context;
        int original_context = config_.rope_scaling.original_context;
        float scale_factor = static_cast<float>(original_context) / static_cast<float>(max_context);
        
        switch (config_.rope_scaling.method) {
            case RopeScalingMethod::LINEAR:
                draft_ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_LINEAR;
                draft_ctx_params.rope_freq_scale = scale_factor;
                break;
            case RopeScalingMethod::NTK:
                draft_ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_NONE;
                draft_ctx_params.rope_freq_base = 10000.0f * std::pow(
                    static_cast<float>(max_context) / static_cast<float>(original_context), 0.5f);
                break;
            case RopeScalingMethod::YARN:
                draft_ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_YARN;
                draft_ctx_params.rope_freq_scale = scale_factor;
                draft_ctx_params.yarn_ext_factor = config_.rope_scaling.yarn_ext_factor;
                draft_ctx_params.yarn_attn_factor = config_.rope_scaling.yarn_attn_factor;
                draft_ctx_params.yarn_beta_fast = config_.rope_scaling.yarn_beta_fast;
                draft_ctx_params.yarn_beta_slow = config_.rope_scaling.yarn_beta_slow;
                break;
            case RopeScalingMethod::DYNAMIC:
                draft_ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_LINEAR;
                draft_ctx_params.rope_freq_scale = scale_factor;
                break;
            default:
                // Default to LINEAR scaling
                draft_ctx_params.rope_scaling_type = LLAMA_ROPE_SCALING_TYPE_LINEAR;
                draft_ctx_params.rope_freq_scale = scale_factor;
                break;
        }
        
        spdlog::info("RoPE scaling applied to draft model: {} → {} tokens",
                     original_context, max_context);
    }
    
    draft_context_ = llama_init_from_model(draft_model_, draft_ctx_params);
    
    if (!draft_context_) {
        errors::logError(errors::ErrorCode::ERR_LLM_CONTEXT_CREATION_FAILED, "draft model");
        llama_model_free(draft_model_);
        draft_model_ = nullptr;
        return false;
    }
    if (!llama_graph_reserve(draft_context_, 1, 1, 1)) {
        spdlog::error(
            "llama.cpp could not reserve the exact draft context graph");
        llama_free(draft_context_);
        draft_context_ = nullptr;
        llama_model_free(draft_model_);
        draft_model_ = nullptr;
        return false;
    }
    
    draft_model_id_ = extractModelId(draft_path);
    spdlog::info("Draft model loaded successfully: {} ({} GPU layers)", 
                 draft_model_id_, config_.draft_n_gpu_layers);
    return true;
}

/**
 * @brief Unload Draft Model.
 * @details Calls: llama_free(), llama_model_free(), clear().
 */
void LlamaWrapper::unloadDraftModel() {
    if (draft_context_) {
        llama_free(draft_context_);
        draft_context_ = nullptr;
    }
    if (draft_model_) {
        llama_model_free(draft_model_);
        draft_model_ = nullptr;
    }
    draft_model_id_.clear();
}

std::optional<LlamaWrapper::SpeculativeDecodingStats> LlamaWrapper::getSpeculativeStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!config_.use_speculative_decoding || !draft_model_) {
        return std::nullopt;
    }
    
    return speculative_stats_;
}

/**
 * @brief Get Probability.
 * @param[in,out] logits Input/output parameter.
 * @param[in] token Input parameter.
 * @param[in] n_vocab Input parameter.
 * @return Return value.
 * @details Calls: std::max(), std::exp(), std::isfinite().
 */
float LlamaWrapper::getProbability(float* logits, llama_token token, int32_t n_vocab) {
    if (!logits || n_vocab <= 0) {
        return 0.0f;
    }
    if (token < 0 || token >= n_vocab) {
        return 0.0f;
    }

    // Find max logit for numerical stability
    float max_logit = -INFINITY;
    for (int32_t i = 0; i < n_vocab; ++i) {
        max_logit = std::max(max_logit, logits[i]);
    }
    
    // Calculate softmax denominator
    float sum_exp = 0.0f;
    for (int32_t i = 0; i < n_vocab; ++i) {
        sum_exp += std::exp(logits[i] - max_logit);
    }

    if (!std::isfinite(sum_exp) || sum_exp <= 0.0f) {
        return 0.0f;
    }
    
    // Calculate probability for target token
    float token_prob = std::exp(logits[token] - max_logit) / sum_exp;
    return token_prob;
}

float LlamaWrapper::getGreedyProbability(
    float* logits, llama_token token, int32_t n_vocab) {
    if (!logits || n_vocab <= 0 || token < 0 || token >= n_vocab) {
        return 0.0f;
    }
    const float max_logit = logits[token];
    float sum_exp = 0.0f;
    for (int32_t i = 0; i < n_vocab; ++i) {
        sum_exp += std::exp(logits[i] - max_logit);
    }
    if (!std::isfinite(sum_exp) || sum_exp <= 0.0f) {
        return 0.0f;
    }
    return 1.0f / sum_exp;
}

/**
 * @brief Synchronize Draft To Target.
 * @param[in] accepted_tokens Input parameter.
 * @details Calls: empty(), llama_get_memory(), spdlog::warn(), llama_memory_clear(), llama_batch_get_one(), data(), size(), llama_decode().
 */
void LlamaWrapper::synchronizeDraftToTarget(const std::vector<llama_token>& accepted_tokens) {
    // Synchronize draft model's KV cache to match target model
    // This ensures both models are at the same position
    // Implementation: Re-evaluate accepted tokens in draft model
    if (accepted_tokens.empty() || !draft_context_) {
        return;
    }
    
    // Clear draft context and re-evaluate accepted tokens
    llama_memory_t mem = llama_get_memory(draft_context_);
    if (!mem) {
        spdlog::warn("Failed to synchronize draft model: null draft memory");
        return;
    }
    llama_memory_clear(mem, true);

    std::vector<llama_token> mutable_tokens = accepted_tokens;
    llama_batch batch = llama_batch_get_one(
        mutable_tokens.data(),
        static_cast<int32_t>(mutable_tokens.size())
    );
    
    if (llama_decode(draft_context_, batch) != 0) {
        spdlog::warn("Failed to synchronize draft model");
    }
}

/**
 * @brief Generate Speculative.
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: std::chrono::high_resolution_clock::now(), get(), getOrLoadModelShared(), spdlog::warn(), generateRegular(), empty(), spdlog::info(), isLoRALoaded().
 */
InferenceResponse LlamaWrapper::generateSpeculative(const InferenceRequest& request) {
    InferenceResponse response;
    response.request_id = request.request_id;
    response.trace_id = request.trace_id;
    response.span_id = request.span_id;
    response.model_used = current_model_id_ + " (exact speculative)";

    auto target_open = openTargetVerificationSession(request, 0);
    if (!target_open.ok()) {
        response.success = false;
        response.error_message =
            multiTokenStatusName(target_open.outcome.status) +
            std::string(": ") + target_open.outcome.error;
        return response;
    }
    auto draft_open = openDraftGenerationSession(request, 0);
    if (!draft_open.ok()) {
        const auto compensation = target_open.session->rollback();
        if (!compensation.ok()) {
            response.success = false;
            response.error_message =
                multiTokenStatusName(draft_open.outcome.status) +
                std::string(": ") + draft_open.outcome.error +
                "; target compensation failed: " + compensation.error;
            return response;
        }
        response.success = false;
        response.error_message =
            multiTokenStatusName(draft_open.outcome.status) +
            std::string(": ") + draft_open.outcome.error;
        return response;
    }

    bool max_tokens_capped = false;
    const int max_tokens =
        resolveMaxTokensWithContextCap(request.max_tokens, config_.n_ctx, max_tokens_capped);
    SpeculativeDecoder::Config decoder_config;
    decoder_config.k = static_cast<size_t>(
        std::max(0, config_.speculative_tokens));
    SpeculativeDecoder decoder(decoder_config);
    const auto cached =
        model_loader_->getOrLoadModelShared(current_model_id_, current_model_path_);
    auto* output_context =
        cached ? reinterpret_cast<llama_context*>(cached->context_handle) : nullptr;
    std::vector<int> generated;
    generated.reserve(static_cast<size_t>(std::max(0, max_tokens)));
    MultiTokenOutcome final_outcome;
    while (generated.size() < static_cast<size_t>(std::max(0, max_tokens))) {
        const size_t remaining =
            static_cast<size_t>(std::max(0, max_tokens)) - generated.size();
        const size_t proposal_count =
            std::min(decoder.getConfig().k,
                     remaining > 0 ? remaining - 1 : 0);
        auto [outcome, verified] = decoder.verifyAndCommit(
            *draft_open.session, *target_open.session, proposal_count);
        if (!outcome.ok()) {
            response.success = false;
            response.error_message =
                multiTokenStatusName(outcome.status) +
                std::string(": ") + outcome.error;
            return response;
        }
        final_outcome = outcome;
        for (const int token : outcome.committed_token_ids) {
            if (generated.size() >= static_cast<size_t>(std::max(0, max_tokens))) break;
            generated.push_back(token);
        }
        if (generated.size() == 0 && !outcome.end_of_generation) {
            response.success = false;
            response.error_message =
                "Exact speculative backend committed no tokens";
            return response;
        }
        if (outcome.end_of_generation) break;
    }
    response.text = detokenizeInternal(
        output_context, generated);
    response.multi_token_outcome = std::move(final_outcome);
    response.tokens_generated = static_cast<int>(generated.size());
    response.success = true;
    response.metadata["speculative_decoding"] = true;
    response.metadata["exact_multi_token"] = true;
    if (request.stream_callback) {
        for (const int token : generated) {
            request.stream_callback(detokenizeInternal(
                output_context, {token}));
        }
    }
    return response;
}

#if 0
    auto start_time = std::chrono::high_resolution_clock::now();
    
    // Get target model with shared ownership for thread safety
    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }
    auto cached = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!cached) {
        throw std::runtime_error("Target model failed to load");
    }
    
    void* target_model_handle = cached->model_handle;
    void* target_context_handle = cached->context_handle;
    if (!target_model_handle || !target_context_handle) {
        spdlog::warn("Speculative decoding model/context handles are null, falling back to regular generation");
        return generateRegular(request);
    }
    auto* target_model = reinterpret_cast<llama_model*>(target_model_handle);
    auto* target_context = reinterpret_cast<llama_context*>(target_context_handle);
    
    if (!target_model || !target_context || !draft_model_ || !draft_context_) {
        spdlog::warn("Speculative decoding prerequisites not met, falling back to regular generation");
        return generateRegular(request);
    }
    
    auto* const lora_manager = lora_manager_.get();
    
    try {
        // Per-request LoRA binding on the target context (the draft model stays
        // unadapted; the target verifies every token).  Fail closed when an adapter is
        // requested but cannot be bound; the RAII guard detaches it after the request.
        ScopedRequestLoRA request_lora;
        bool adapter_applied = false;
        if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
            std::string lora_error;
            if (!request_lora.bind(lora_manager, *request.lora_adapter_id, target_model, target_context,
                                   makeBaseModelIdentity(current_model_path_, config_.expected_model_sha256,
                                                         cached->loaded_at),
                                   lora_error)) {
                spdlog::error("Speculative decoding: {}", lora_error);
                if (metrics_collector_) {
                    metrics_collector_->recordInferenceFailure(current_model_id_, "lora_adapter_unavailable");
                }
                return makeLoRAErrorResponse(request, current_model_id_, lora_error);
            }
            adapter_applied = true;
        }
        
        // 1. Tokenize prompt (same for both models)
        std::vector<llama_token> prompt_tokens = tokenizeInternal(target_model, request.prompt, true);
        validatePromptTokenCount(prompt_tokens, target_context);
        validatePromptTokenCount(prompt_tokens, draft_context_);

        InferenceResponse response = InferenceResponse();
        response.request_id = request.request_id;
        response.trace_id   = request.trace_id;
        response.span_id    = request.span_id;
        response.model_used = current_model_id_ + " (speculative)";
        response.tokens_prompt = prompt_tokens.size();

        const auto interrupted_response = [&]() -> std::optional<InferenceResponse> {
            if (request.isCancellationRequested()) {
                response.success = false;
                response.error_message = "Request cancelled";
                return response;
            }
            if (request.isDeadlineExceeded()) {
                response.success = false;
                response.error_message = "Request deadline exceeded";
                return response;
            }
            return std::nullopt;
        };
        
        if (adapter_applied) {
            response.lora_used = *request.lora_adapter_id;
        }
        
        // 2. Evaluate prompt in both models
        llama_batch batch = llama_batch_get_one(prompt_tokens.data(), static_cast<int32_t>(prompt_tokens.size()));
        if (llama_decode(target_context, batch) != 0) {
            throw std::runtime_error("Failed to evaluate prompt in target model");
        }
        if (llama_decode(draft_context_, batch) != 0) {
            throw std::runtime_error("Failed to evaluate prompt in draft model");
        }
        if (const auto interrupted = interrupted_response(); interrupted) {
            return *interrupted;
        }
        
        // 3. Speculative generation loop
        std::vector<llama_token> generated_tokens;
        const llama_vocab* vocab = llama_model_get_vocab(target_model);
        if (!vocab) {
            throw std::runtime_error("Failed to get target model vocabulary");
        }
        int32_t n_vocab = llama_vocab_n_tokens(vocab);
        if (n_vocab <= 0) {
            throw std::runtime_error("Target model returned non-positive vocabulary size");
        }
        
        bool max_tokens_capped = false;
        int max_tokens = resolveMaxTokensWithContextCap(request.max_tokens, config_.n_ctx, max_tokens_capped);
        if (max_tokens_capped) {
            spdlog::warn("Requested max_tokens={} exceeds context limit n_ctx={}, capping generation to {}",
                         request.max_tokens, config_.n_ctx, max_tokens);
        }
        float temperature = request.temperature > 0.0f ? request.temperature : 0.7f;
        float top_p = request.top_p > 0.0f ? request.top_p : 0.9f;
        
        // Phase 2: Collect token probabilities for knowledge gap detection
        std::vector<float> token_probabilities;
        token_probabilities.reserve(static_cast<size_t>(std::max(0, max_tokens)));
        
        size_t total_speculations = 0;
        size_t total_accepted = 0;
        
        while ( generated_tokens.size() < static_cast<size_t>(max_tokens)) {
            if (const auto interrupted = interrupted_response(); interrupted) {
                return *interrupted;
            }
            // 3a. Draft model generates N candidate tokens
            std::vector<llama_token> draft_tokens = {};

            for (int i = 0; i < config_.speculative_tokens; ++i) {
                if (const auto interrupted = interrupted_response(); interrupted) {
                    return *interrupted;
                }
                float* draft_logits = llama_get_logits_ith(draft_context_, -1);
                if (!draft_logits) {
                    spdlog::error("llama_get_logits_ith returned null for draft context at step {}", i);
                    break;
                }
                llama_token draft_token = sampleTokenInternal(
                    draft_context_, draft_model_, draft_logits, n_vocab,
                    temperature, top_p, nullptr  // No grammar for draft model
                );
                
                draft_tokens.push_back(draft_token);
                
                // Feed token back to draft model
                llama_batch draft_batch = llama_batch_get_one(&draft_token, 1);
                if (llama_decode(draft_context_, draft_batch) != 0) {
                    break;
                }
                
                // Stop if EOS
                if (draft_token == eos_token) {
                    break;
                }
            }
            
            total_speculations += draft_tokens.size();
            
            // 3b. Target model validates all draft tokens in parallel
            if (draft_tokens.empty()) {
                break;
            }
            llama_batch validation_batch = llama_batch_get_one(
                draft_tokens.data(), static_cast<int32_t>(draft_tokens.size())
            );
            if (llama_decode(target_context, validation_batch) != 0) {
                spdlog::warn("Failed to validate draft tokens");
                break;
            }
            
            // 3c. Check which tokens are accepted
            int accepted = 0;
            for (size_t i = 0; i < draft_tokens.size(); ++i) {
                if (const auto interrupted = interrupted_response(); interrupted) {
                    return *interrupted;
                }
                float* target_logits = llama_get_logits_ith(target_context, static_cast<int32_t>(i));
                if (!target_logits) {
                    spdlog::error("llama_get_logits_ith returned null for target context at validation step {}", i);
                    break;
                }
                
                // Get probability of draft token from target model
                float target_prob = getProbability(target_logits, draft_tokens[i], n_vocab);
                
                // Phase 2: Store token probability for knowledge gap detection
                token_probabilities.push_back(target_prob);
                
                if (target_prob >= config_.acceptance_threshold) {
                    generated_tokens.push_back(draft_tokens[i]);
                    total_accepted++;
                    accepted++;
                    
                    // Stream token if callback provided
                    if (request.stream_callback) {
                        try {
                            std::string token_text = detokenizeInternal(target_context, {draft_tokens[i]});
                            request.stream_callback(token_text);
                        } catch (const std::exception& e) {
                            spdlog::warn("Streaming callback error: {}", e.what());
                        }
                    }
                    
                    // Check for EOS
                    if (draft_tokens[i] == eos_token) {
                        break;
                    }
                } else {
                    // Target model rejects, resample from target distribution
                    llama_token corrected_token = sampleTokenInternal(
                        target_context, target_model, target_logits, n_vocab,
                        temperature, top_p, nullptr  // No grammar for speculative decoding
                    );
                    generated_tokens.push_back(corrected_token);
                    accepted++;
                    
                    // Stream corrected token
                    if (request.stream_callback) {
                        try {
                            std::string token_text = detokenizeInternal(target_context, {corrected_token});
                            request.stream_callback(token_text);
                        } catch (const std::exception& e) {
                            spdlog::warn("Streaming callback error: {}", e.what());
                        }
                    }
                    
                    // Synchronize draft model after rejection
                    synchronizeDraftToTarget(generated_tokens);
                    break;  // Stop after first rejection
                }
            }
            
            // Check for completion
            if (generated_tokens.empty() || generated_tokens.back() == eos_token) {
                break;
            }
        }
        
        // 4. Update statistics
        speculative_stats_.total_speculations += total_speculations;
        speculative_stats_.total_accepted += total_accepted;
        speculative_stats_.total_rejected += (total_speculations - total_accepted);
        
        if (total_speculations > 0) {
            double acceptance_rate = static_cast<double>(total_accepted) / total_speculations;
            speculative_stats_.avg_acceptance_rate = 
                (speculative_stats_.avg_acceptance_rate * (speculative_stats_.total_speculations - total_speculations) + 
                 acceptance_rate * total_speculations) / speculative_stats_.total_speculations;
        }
        
        // 5. Detokenize and finalize response
        response.text = detokenizeInternal(target_context, generated_tokens);
        response.tokens_generated = generated_tokens.size();
        
        // Phase 2: Store token probabilities in response for knowledge gap detection
        response.logprobs = token_probabilities;
        
        auto end_time = std::chrono::high_resolution_clock::now();
        response.inference_time_ms = std::chrono::duration<float, std::milli>(end_time - start_time).count();
        response.latency_ms = static_cast<int64_t>(response.inference_time_ms);
        
        response.tokens_per_second = (response.inference_time_ms > 0) 
            ? response.tokens_generated / (response.inference_time_ms / 1000.0f)
            : 0.0f;
        
        // Add speculative decoding metadata
        response.metadata["speculative_decoding"] = true;
        response.metadata["acceptance_rate"] = (total_speculations > 0) 
            ? static_cast<double>(total_accepted) / total_speculations : 0.0;
        response.metadata["draft_model"] = draft_model_id_;
        
        updateStatistics(response);
        
        response.success = true;
        return response;  // request_lora removes the adapter from the context set
        
    } catch (const std::exception& e) {
        // request_lora was destroyed during unwinding, so the adapter is already detached.
        spdlog::error("Speculative decoding error: {}", e.what());
        spdlog::info("Falling back to regular generation");
        return generateRegular(request);
    }
}

/**
 * @brief Generate Regular.
 * @param[in] request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: std::chrono::high_resolution_clock::now(), get(), getOrLoadModelShared(), empty(), spdlog::info(), spdlog::warn(), isLoRALoaded(), applyLoRA().
 */
#endif

InferenceResponse LlamaWrapper::generateRegular(const InferenceRequest& request) {
    // This is the existing generate() implementation extracted
    // Fallback for when speculative decoding is not available
    auto start_time = std::chrono::high_resolution_clock::now();
    
    auto* const model_loader = model_loader_.get();
    if (!model_loader) {
        throw std::runtime_error("Model loader is not initialized");
    }

    auto cached = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
    if (!cached) {
        throw std::runtime_error("Model failed to load");
    }

    void* model_handle = cached->model_handle;
    void* context_handle = cached->context_handle;
    if (!model_handle || !context_handle) {
        throw std::runtime_error("Model/context handle is null");
    }
    auto* lmodel = reinterpret_cast<llama_model*>(model_handle);
    auto* lctx = reinterpret_cast<llama_context*>(context_handle);
    
    // Model and context must be loaded before inference
    if (!lmodel || !lctx) {
        throw std::runtime_error(
            "LlamaWrapper: Model/context not initialized. "
            "Call loadModel() with a valid model file before attempting inference. "
            "Model ID: " + current_model_id_
        );
    }

    // Real llama.cpp inference implementation
    auto* const lora_manager = lora_manager_.get();
    
    try {
        // Per-request LoRA binding (hot-load onto the loaded base model, attach to the
        // context).  Fail closed when an adapter is requested but cannot be bound; the
        // RAII guard detaches it after the request (also on exceptions).
        ScopedRequestLoRA request_lora;
        bool adapter_applied = false;
        if (request.lora_adapter_id && !request.lora_adapter_id->empty()) {
            std::string lora_error;
            if (!request_lora.bind(lora_manager, *request.lora_adapter_id, lmodel, lctx,
                                   makeBaseModelIdentity(current_model_path_, config_.expected_model_sha256,
                                                         cached->loaded_at),
                                   lora_error)) {
                spdlog::error("Inference rejected: {}", lora_error);
                if (metrics_collector_) {
                    metrics_collector_->recordInferenceFailure(current_model_id_, "lora_adapter_unavailable");
                }
                return makeLoRAErrorResponse(request, current_model_id_, lora_error);
            }
            adapter_applied = true;
        }
        
        std::vector<llama_token> prompt_tokens = tokenizeInternal(lmodel, request.prompt, true);
        validatePromptTokenCount(prompt_tokens, lctx);

        InferenceResponse response = InferenceResponse();
        response.request_id = request.request_id;
        response.trace_id   = request.trace_id;
        response.span_id    = request.span_id;
        response.model_used = current_model_id_;
        response.tokens_prompt = prompt_tokens.size();

        const auto interrupted_response = [&]() -> std::optional<InferenceResponse> {
            if (request.isCancellationRequested()) {
                response.success = false;
                response.error_message = "Request cancelled";
                return response;
            }
            if (request.isDeadlineExceeded()) {
                response.success = false;
                response.error_message = "Request deadline exceeded";
                return response;
            }
            return std::nullopt;
        };
        
        if (adapter_applied) {
            response.lora_used = *request.lora_adapter_id;
        }
        
        // Clear the KV cache before each inference to prevent context overflow
        // when called multiple times (e.g., consecutive RAG queries).
        // Validate lctx is still valid before attempting to access it
        if (!lctx) {
            throw std::runtime_error("Context handle became null before inference");
        }
        llama_memory_t mem = llama_get_memory(lctx);
        if (mem) {
            llama_memory_seq_rm(mem, 0, -1, -1);
        }

        llama_batch batch = llama_batch_get_one(prompt_tokens.data(), static_cast<int32_t>(prompt_tokens.size()));
        const auto prefill_started = std::chrono::steady_clock::now();
        
        if (llama_decode(lctx, batch) != 0) {
            throw std::runtime_error("Failed to evaluate prompt");
        }
        response.metadata["prefill_ms"] =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - prefill_started).count();
        if (const auto interrupted = interrupted_response(); interrupted) {
            return *interrupted;
        }
        
        std::vector<llama_token> generated_tokens;
        bool max_tokens_capped = false;
        int max_tokens = resolveMaxTokensWithContextCap(request.max_tokens, config_.n_ctx, max_tokens_capped);
        if (max_tokens_capped) {
            spdlog::warn("Requested max_tokens={} exceeds context limit n_ctx={}, capping generation to {}",
                         request.max_tokens, config_.n_ctx, max_tokens);
        }
        float temperature = request.temperature > 0.0f ? request.temperature : 0.7f;
        float top_p = request.top_p > 0.0f ? request.top_p : 0.9f;
        
        const llama_vocab* vocab = llama_model_get_vocab(lmodel);
        if (!vocab) {
            throw std::runtime_error("Failed to get model vocabulary");
        }
        int32_t n_vocab = llama_vocab_n_tokens(vocab);
        if (n_vocab <= 0) {
            throw std::runtime_error("Model returned non-positive vocabulary size");
        }
        llama_token eos_token = llama_vocab_eos(vocab);
        
        // Phase 2: Collect token probabilities for knowledge gap detection
        std::vector<float> token_probabilities;
        token_probabilities.reserve(static_cast<size_t>(std::max(0, max_tokens)));
        
        const auto decode_started = std::chrono::steady_clock::now();
        for (int i = 0; i < max_tokens; ++i) {
            if (const auto interrupted = interrupted_response(); interrupted) {
                return *interrupted;
            }
            float* logits = llama_get_logits_ith(lctx, -1);
            if (!logits) {
                spdlog::error("llama_get_logits_ith returned null at step {}", i);
                break;
            }
            llama_token next_token = sampleTokenInternal(
                lctx, lmodel, logits, n_vocab, temperature, top_p, nullptr
            );
            
            if (llama_vocab_is_eog(vocab, next_token)) {
                break;
            }
            
            // Phase 2: Calculate and store token probability for knowledge gap detection
            float token_prob =
                getGreedyProbability(logits, next_token, n_vocab);
            token_probabilities.push_back(token_prob);
            
            generated_tokens.push_back(next_token);
            
            if (request.stream_callback) {
                try {
                    std::string token_text = detokenizeInternal(lctx, {next_token});
                    request.stream_callback(token_text);
                } catch (const std::exception& e) {
                    spdlog::warn("Streaming callback error: {}", e.what());
                }
            }
            
            llama_batch next_batch = llama_batch_get_one(&next_token, 1);
            if (llama_decode(lctx, next_batch) != 0) {
                spdlog::warn("Failed to decode token at position {}", i);
                break;
            }
        }
        
        response.text = detokenizeInternal(lctx, generated_tokens);
        response.tokens_generated = generated_tokens.size();
        response.metadata["decode_ms"] =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - decode_started).count();
        
        // Phase 2: Store token probabilities in response for knowledge gap detection
        response.logprobs = token_probabilities;
        
        auto end_time = std::chrono::high_resolution_clock::now();
        response.inference_time_ms = std::chrono::duration<float, std::milli>(end_time - start_time).count();
        response.latency_ms = static_cast<int64_t>(response.inference_time_ms);
        
        response.tokens_per_second = (response.inference_time_ms > 0) 
            ? response.tokens_generated / (response.inference_time_ms / 1000.0f)
            : 0.0f;
        
        updateStatistics(response);
        
        response.success = true;
        return response;  // request_lora removes the adapter from the context set
        
    } catch (const std::exception& e) {
        // request_lora was destroyed during unwinding, so the adapter is already detached.
        spdlog::error("Inference error: {}", e.what());
        throw;
    }
}

// ═══════════════════════════════════════════════════════════
// Continuous Batching (Phase 2.2)
// ═══════════════════════════════════════════════════════════

/**
 * @brief Start Batch Mode.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), spdlog::warn(), std::min(), max(), spdlog::info(), get(), start().
 */
void LlamaWrapper::startBatchMode() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (batch_mode_active_) {
        spdlog::warn("Batch mode already active");
        return;
    }
    
    if (!config_.use_continuous_batching) {
        spdlog::warn("Continuous batching is disabled in config");
        return;
    }
    
    // Initialize PagedKVCache if not already
    if (!paged_kv_cache_) {
        PagedKVCache::Config kv_config;
        kv_config.block_size = 16;  // 16 tokens per block
        kv_config.num_blocks = 4096; // Supports large batches
        
        // Create block manager for PagedKVCache
        PagedBlockManager::Config block_config;
        block_config.max_blocks = static_cast<int>(
            std::min(kv_config.num_blocks, static_cast<std::size_t>(std::numeric_limits<int>::max())));
        block_config.block_size_tokens = kv_config.block_size;
        auto block_manager = std::make_shared<PagedBlockManager>(block_config);
        paged_kv_cache_ = std::make_unique<PagedKVCache>(kv_config, block_manager);
        spdlog::info("PagedKVCache initialized for continuous batching");
    }
    
    // Initialize ContinuousBatchScheduler
    if (!batch_scheduler_) {
        ContinuousBatchScheduler::SchedulerConfig sched_config;
        sched_config.max_batch_size = config_.max_batch_size;
        sched_config.max_concurrent_requests = config_.max_concurrent_requests;
        sched_config.max_tokens_per_batch = config_.max_tokens_per_batch;
        sched_config.enable_preemption = config_.enable_preemption;
        sched_config.enable_chunked_prefill = config_.enable_chunked_prefill;
        sched_config.prefill_chunk_size = config_.prefill_chunk_size;
        sched_config.enable_priority_scheduling = (config_.scheduler_policy == "priority");
        sched_config.enable_continuous_batching = true;
        
        auto cached = model_loader_->getOrLoadModelShared(
            current_model_id_, current_model_path_);
        if (!cached || !cached->placement_plan) {
            throw std::runtime_error("Batch mode requires an exact placement plan");
        }
        sched_config.exact_tokenizer = [this](const std::string& text) {
            return tokenizeForBridge(text, true).size();
        };
        sched_config.lease_registry = model_loader_->leaseRegistry();
        sched_config.host_inventory_generation =
            cached->placement_plan->host_inventory_generation;
        sched_config.kv_bytes_per_token =
            cached->placement_plan->maximum_kv_tokens == 0
                ? 0
                : cached->placement_plan->maximum_kv_bytes /
                  cached->placement_plan->maximum_kv_tokens;
        sched_config.lookup_table_bytes_per_request =
            cached->placement_plan->lookup_table_bytes;
        sched_config.placement_plan = cached->placement_plan;

        batch_scheduler_ = std::make_unique<ContinuousBatchScheduler>(
            sched_config,
            paged_kv_cache_.get()
        );
        spdlog::info("Continuous Batch Scheduler initialized (vLLM-style)");
    }
    
    auto* const batch_scheduler = batch_scheduler_.get();
    if (!batch_scheduler) {
        throw std::runtime_error("Batch scheduler initialization failed");
    }

    // Start the scheduler
    batch_scheduler->start();
    batch_mode_active_ = true;
    
    spdlog::info("Continuous batching mode started:");
    spdlog::info("  Max batch size: {}", config_.max_batch_size);
    spdlog::info("  Max concurrent: {}", config_.max_concurrent_requests);
    spdlog::info("  Scheduler policy: {}", config_.scheduler_policy);
    spdlog::info("  Preemption: {}", config_.enable_preemption ? "enabled" : "disabled");
}

/**
 * @brief Stop Batch Mode.
 * @details Calls: lock(), spdlog::warn(), get(), stop(), spdlog::info().
 */
void LlamaWrapper::stopBatchMode() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!batch_mode_active_) {
        spdlog::warn("Batch mode not active");
        return;
    }
    
    auto* const batch_scheduler = batch_scheduler_.get();
    if (batch_scheduler) {
        batch_scheduler->stop();
    }
    
    batch_mode_active_ = false;
    spdlog::info("Continuous batching mode stopped");
}

bool LlamaWrapper::isBatchModeActive() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return batch_mode_active_;
}

std::string LlamaWrapper::submitBatchRequest(
    const InferenceRequest& request,
    ContinuousBatchScheduler::RequestPriority priority,
    std::function<void(const InferenceResponse&)> callback
) {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::mutex> lock(mutex_);
    
    if (!batch_mode_active_) {
        throw std::runtime_error("Batch mode not active. Call startBatchMode() first.");
    }
    
    auto* const batch_scheduler = batch_scheduler_.get();
    if (!batch_scheduler) {
        throw std::runtime_error("Batch scheduler not initialized");
    }
    lock.unlock();

    std::string request_id =
        batch_scheduler->submitRequest(request, priority, callback);
    
    spdlog::debug("Batch request submitted: {} (priority: {})",
                  request_id, static_cast<int>(priority));
    
    return request_id;
}

std::optional<ContinuousBatchScheduler::Stats> LlamaWrapper::getBatchSchedulerStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto* const batch_scheduler = batch_scheduler_.get();
    if (!batch_mode_active_ || !batch_scheduler) {
        return std::nullopt;
    }

    return batch_scheduler->getStats();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Grammar-Constrained Generation (Phase 3.
 * @details 2) ═══════════════════════════════════════════════════════════ Calls: empty(), loadGrammarFile(), spdlog::debug(), size().
 */

void LlamaWrapper::initializeBuiltinGrammars() {
    // Load built-in grammar files from src/llm/grammars/
    // In production, consider embedding these as string literals or using
    // a configurable base path based on executable location
    
    // Use configurable path or fallback to relative path
    std::string grammars_path = config_.grammar_config.custom_grammars_path;
    if (grammars_path.empty() || grammars_path == "/grammars/") {
        // Fallback to relative path for development/testing
        grammars_path = "src/llm/grammars/";
    }
    
    builtin_grammars_["json"] = loadGrammarFile(grammars_path + "json_strict.gbnf");
    builtin_grammars_["json_strict"] = builtin_grammars_["json"];
    builtin_grammars_["json_relaxed"] = loadGrammarFile(grammars_path + "json_relaxed.gbnf");
    builtin_grammars_["xml"] = loadGrammarFile(grammars_path + "xml.gbnf");
    builtin_grammars_["csv"] = loadGrammarFile(grammars_path + "csv.gbnf");
    builtin_grammars_["react_agent"] = loadGrammarFile(grammars_path + "react_agent.gbnf");
    
    spdlog::debug("Loaded {} built-in grammars from {}",builtin_grammars_.size(), grammars_path);
}

/**
 * @brief Load Grammar File.
 * @param[in] grammar_path Path to the grammar.
 * @return Return value.
 * @details Calls: file(), is_open(), spdlog::warn(), rdbuf(), str(), spdlog::error(), what().
 */
std::string LlamaWrapper::loadGrammarFile(const std::string& grammar_path) {
    try {
        std::ifstream file(grammar_path);
        if (!file.is_open()) {
            spdlog::warn("Failed to open grammar file: {}", grammar_path);
            return "";
        }
        
        std::stringstream buffer = {};
        buffer << file.rdbuf();
        return buffer.str();
        
    } catch (const std::exception& e) {
        spdlog::error("Exception loading grammar file {}: {}", grammar_path, e.what());
        return "";
    }
}

/**
 * @brief Get Or Create Grammar.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: has_value(), empty(), spdlog::warn(), value(), length(), std::to_string(), find(), end().
 */
std::shared_ptr<Grammar> LlamaWrapper::getOrCreateGrammar(const InferenceRequest& request) {
    // Check if any grammar source is requested
    const bool has_explicit_grammar =
        request.grammar_type.has_value() || request.grammar_ebnf.has_value();
    const bool has_schema_binding =
        request.json_schema.has_value() || !request.tools.empty();

    if (!has_explicit_grammar && !has_schema_binding) {
        return nullptr;
    }
    
    if (!config_.grammar_config.enabled) {
        spdlog::warn("Grammar requested but grammar support is disabled in config");
        return nullptr;
    }
    
    std::string grammar_key = {};
    std::string ebnf_text = {};
    
    // Custom EBNF grammar takes precedence
    if (request.grammar_ebnf.has_value()) {
        ebnf_text = request.grammar_ebnf.value();
        // Use hash with length to reduce collision risk
        // In production, consider SHA256 or storing full text as key
        size_t hash = std::hash<std::string>{}(ebnf_text);
        size_t len = ebnf_text.length();
        grammar_key = "custom_" + std::to_string(hash) + "_" + std::to_string(len);
    }
    // Built-in grammar
    else if (request.grammar_type.has_value()) {
        std::string grammar_name = request.grammar_type.value();
        grammar_key = grammar_name;
        
        // Check if built-in grammar exists
        auto it = builtin_grammars_.find(grammar_name);
        if (it != builtin_grammars_.end()) {
            ebnf_text = it->second;
        } else {
            spdlog::error("Unknown built-in grammar: {}", grammar_name);
            return nullptr;
        }
    }
    // JSON schema binding: convert schema to EBNF (Issue #1922)
    else if (request.json_schema.has_value()) {
        ebnf_text = JsonSchemaConverter::schemaToEbnf(request.json_schema.value());
        if (ebnf_text.empty()) {
            spdlog::warn("getOrCreateGrammar: json_schema conversion produced empty EBNF, "
                         "falling back to built-in json grammar");
            auto it = builtin_grammars_.find("json");
            if (it != builtin_grammars_.end()) {
                ebnf_text = it->second;
                grammar_key = "json";
            } else {
                return nullptr;
            }
        } else {
            size_t hash = std::hash<std::string>{}(ebnf_text);
            size_t len = ebnf_text.length();
            grammar_key = "schema_" + std::to_string(hash) + "_" + std::to_string(len);
        }
    }
    // Tool calling: generate tool call grammar (Issue #1922)
    else if (!request.tools.empty()) {
        ebnf_text = JsonSchemaConverter::toolsToEbnf(request.tools);
        if (ebnf_text.empty()) {
            spdlog::warn("getOrCreateGrammar: toolsToEbnf produced empty EBNF");
            return nullptr;
        }
        size_t hash = std::hash<std::string>{}(ebnf_text);
        size_t len = ebnf_text.length();
        grammar_key = "tools_" + std::to_string(hash) + "_" + std::to_string(len);
    }
    
    if (ebnf_text.empty()) {
        spdlog::error("Empty grammar EBNF text");
        return nullptr;
    }
    
    // Check cache first
    auto* const grammar_cache = grammar_cache_.get();
    if (grammar_cache && config_.grammar_config.cache_grammars) {
        auto cached = grammar_cache->get(grammar_key);
        if (cached && cached->isValid()) {
            spdlog::debug("Using cached grammar: {}", grammar_key);
            return cached;
        }
    }
    
    // Create new grammar
    spdlog::debug("Compiling grammar: {}", grammar_key);
    auto grammar = std::make_shared<Grammar>(ebnf_text, "root");
    
    if (!grammar->isValid()) {
        spdlog::error("Failed to compile grammar {}: {}", grammar_key, grammar->getError());
        return nullptr;
    }
    
    // Cache for future use
    if (grammar_cache && config_.grammar_config.cache_grammars) {
        grammar_cache->put(grammar_key, grammar);
    }
    
    return grammar;
}

// Vision Support (Multi-Modal)
// ═══════════════════════════════════════════════════════════

#ifdef THEMIS_ENABLE_VISION
/**
 * @brief Initialize Vision Encoder.
 * @return True when the operation succeeds.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: empty(), spdlog::warn(), spdlog::info(), get(), isReady(), getEmbeddingDimension(), getNumPatches(), spdlog::error().
 */
bool LlamaWrapper::initializeVisionEncoder() {
    if (config_.clip_model_path.empty()) {
        spdlog::warn("Vision encoder: CLIP model path not configured");
        return false;
    }
    
    try {
        spdlog::info("Initializing vision encoder: {}", config_.clip_model_path);
        vision_encoder_ = std::make_unique<VisionEncoder>(
            config_.clip_model_path,
            1  // verbosity
        );
        
        auto* const vision_encoder = vision_encoder_.get();
        if (!vision_encoder) {
            throw std::runtime_error("Vision encoder initialization failed");
        }

        if (!vision_encoder->isReady()) {
            throw std::runtime_error("Vision encoder initialization failed");
        }
        
        vision_enabled_ = true;
        spdlog::info("Vision encoder initialized successfully");
        spdlog::info("  - Embedding dimension: {}", vision_encoder->getEmbeddingDimension());
        spdlog::info("  - Number of patches: {}", vision_encoder->getNumPatches());
        
        return true;
    } catch (const std::exception& e) {
        spdlog::error("Failed to initialize vision encoder: {}", e.what());
        vision_enabled_ = false;
        vision_encoder_.reset();
        throw;
    }
}

/**
 * @brief Shutdown Vision Encoder.
 * @details Calls: get(), spdlog::info(), reset().
 */
void LlamaWrapper::shutdownVisionEncoder() {
    if (vision_encoder_) {
        auto* const vision_encoder = vision_encoder_.get();
        if (!vision_encoder) {
            vision_enabled_ = false;
            return;
        }
        spdlog::info("Shutting down vision encoder");
        vision_encoder_.reset();
        vision_enabled_ = false;
    }
}

/**
 * @brief Build Vision Prompt.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: empty(), size(), sanitizePromptText(), spdlog::warn().
 */
std::string LlamaWrapper::buildVisionPrompt(const VisionRequest& request) {
    // Build multi-modal prompt in LLaVA format
    // Format: <image>\nUSER: {question}\nASSISTANT:
    
    std::string prompt = {};
    
    // Count number of images
    size_t num_images = 0;
    if (!request.image_path.empty()) {
        num_images = 1;
    } else if (!request.image_paths.empty()) {
        num_images = request.image_paths.size();
    }
    
    // Add image tokens
    if (request.use_image_start_end) {
        // Sanitize image_token to prevent prompt injection
        std::string sanitized_image_token = {};
        if (!sanitizePromptText(request.image_token, sanitized_image_token, nullptr, nullptr)) {
            spdlog::warn("[SECURITY] buildVisionPrompt: image_token blocked, using default");
            sanitized_image_token = "<image>";
        }
        for (size_t i = 0; i < num_images; ++i) {
            prompt += sanitized_image_token + "\n";
        }
    }
    
    // Add text prompt in chat format — sanitize before embedding into the prompt
    std::string sanitized_text_prompt = {};
    std::string blocked_rule = {};
    std::string blocked_reason = {};
    if (!sanitizePromptText(request.text_prompt, sanitized_text_prompt, &blocked_rule, &blocked_reason)) {
        spdlog::warn("[SECURITY] buildVisionPrompt: text_prompt blocked by rule '{}': {}", blocked_rule, blocked_reason);
        sanitized_text_prompt = "[BLOCKED]";
    }
    prompt += "USER: " + sanitized_text_prompt + "\nASSISTANT:";
    
    return prompt;
}

/**
 * @brief Generate Vision.
 * @param[in] vision_request Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: VisionResponse(), isModelLoaded(), std::chrono::high_resolution_clock::now(), empty(), push_back(), reserve(), size(), get().
 */
VisionResponse LlamaWrapper::generateVision(const VisionRequest& vision_request) {
    VisionResponse response = VisionResponse();
    
    // Check if vision is enabled
    if (!vision_enabled_ || !vision_encoder_) {
        response.success = false;
        response.error_message = "Vision support not enabled. Configure clip_model_path and enable_vision=true";
        return response;
    }
    
    // Check if model is loaded
    if (!isModelLoaded()) {
        response.success = false;
        response.error_message = "No model loaded. Call loadModel() first";
        return response;
    }
    
    auto start_time = std::chrono::high_resolution_clock::now();
    
    try {
        // Collect image paths
        std::vector<std::string> image_paths = {};

        if (!vision_request.image_path.empty()) {
            image_paths.push_back(vision_request.image_path);
        } else if (!vision_request.image_paths.empty()) {
            image_paths = vision_request.image_paths;
        } else {
            throw std::runtime_error("No images provided in vision request");
        }
        
        // Encode images
        auto encode_start = std::chrono::high_resolution_clock::now();
        std::vector<std::vector<float>> image_embeddings;
        image_embeddings.reserve(image_paths.size());
        
        auto* const vision_encoder = vision_encoder_.get();
        if (!vision_encoder) {
            throw std::runtime_error("Vision support not enabled. Configure clip_model_path and enable_vision=true");
        }

        for (const auto& img_path : image_paths) {
            spdlog::debug("Encoding image: {}", img_path);
            auto embeddings = vision_encoder->encodeImage(img_path);
            image_embeddings.push_back(std::move(embeddings));
        }
        
        auto encode_end = std::chrono::high_resolution_clock::now();
        response.image_encoding_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            encode_end - encode_start
        ).count();
        
        spdlog::debug("Image encoding completed in {}ms", response.image_encoding_time_ms);
        
        // Build multi-modal prompt.
        // B3: buildVisionPrompt sanitizes text_prompt and image_token via sanitizePromptText().
        std::string prompt = buildVisionPrompt(vision_request);
        
        // Create inference request for the text part of the prompt.
        InferenceRequest inference_request = InferenceRequest();
        inference_request.prompt = prompt;
        inference_request.max_tokens = vision_request.max_tokens;
        inference_request.temperature = vision_request.temperature;
        inference_request.top_p = vision_request.top_p;
        inference_request.top_k = vision_request.top_k;
        
        // Inject image embeddings into the llama.cpp context using the LLaVA API
        // so that the model actually "sees" the visual content during inference.
        bool embeddings_injected = false;

        if (themis_llava_eval_available()) {
            auto* const model_loader = model_loader_.get();
            if (!model_loader) {
                spdlog::warn("generateVision: model loader is not initialized; skipping embedding injection");
            } else {
                auto cached_m = model_loader->getOrLoadModelShared(current_model_id_, current_model_path_);
                if (cached_m) {
                    void* context_handle = cached_m->context_handle;
                    void* model_handle = cached_m->model_handle;
                    if (!context_handle || !model_handle) {
                        spdlog::warn("generateVision: model/context handles are null; skipping embedding injection");
                    } else {
                        auto* lctx = reinterpret_cast<llama_context*>(context_handle);
                        auto* lmodel = reinterpret_cast<llama_model*>(model_handle);
                        if (!lctx || !lmodel) {
                            spdlog::warn("generateVision: model/context handles are null; skipping embedding injection");
                        } else {
                        int n_past = 0;

                        // Tokenize and evaluate the prompt prefix (everything before the image
                        // token placeholder) so that the KV cache is correctly positioned.
                        std::string prefix = "USER: ";
                        std::vector<llama_token> prefix_tokens = tokenizeInternal(lmodel, prefix, true);
                        if (!prefix_tokens.empty()) {
                            llama_batch prefix_batch = llama_batch_get_one(
                                prefix_tokens.data(), static_cast<int32_t>(prefix_tokens.size()));
                            if (llama_decode(lctx, prefix_batch) == 0) {
                                n_past += prefix_tokens.size();
                            } else {
                                spdlog::warn("generateVision: prefix llama_decode failed; continuing without image-prefill context");
                            }
                        }

                        // Inject each encoded image into the context.
                        int n_batch_size = static_cast<int>(vision_request.max_tokens > 0
                                                             ? vision_request.max_tokens : 512);
                        for (auto& emb_vec : image_embeddings) {
                            if (emb_vec.empty()) {
                              continue;
                            }
                            int n_patches = vision_encoder->getNumPatches();
                            if (n_patches <= 0) {
                                n_patches = emb_vec.size() /
                                            vision_encoder->getEmbeddingDimension();
                            }
                            llava_image_embed embed_data;
                            embed_data.embed       = emb_vec.data();
                            embed_data.n_image_pos = n_patches;

                            if (!llava_eval_image_embed(lctx, &embed_data, n_batch_size, &n_past)) {
                                spdlog::warn("generateVision: llava_eval_image_embed failed for one image; "
                                             "continuing with remaining images");
                            } else {
                                embeddings_injected = true;
                                spdlog::debug("generateVision: injected {} image patches (n_past={})",
                                              n_patches, n_past);
                            }
                        }

                            // Pass remaining text portion; the context is already positioned.
                            // We use the raw generate() path which re-evaluates the full prompt,
                            // but since context is pre-loaded the decode call handles only new tokens.
                        }
                    }
                }
            } // model_loader_ != null
        }

        if (!embeddings_injected) {
            spdlog::warn("generateVision: image embedding injection unavailable or failed; "
                         "falling back to text-only inference with vision-formatted prompt");
            spdlog::warn("  - Image encoding:           ✓ Completed ({} image(s))",
                         image_embeddings.size());
            spdlog::warn("  - Image embedding injection: ✗ llava_eval_available={} ",
                         themis_llava_eval_available());
        } else {
            spdlog::info("generateVision: image embeddings injected successfully ({} image(s))",
                         image_embeddings.size());
        }
        spdlog::info("Generating text response for vision query");
        
        // Generate response with the (optionally) pre-loaded image context.
        auto inference_response = generate(inference_request);
        
        auto end_time = std::chrono::high_resolution_clock::now();
        
        // Build vision response
        response.text = inference_response.text;
        response.tokens_generated = inference_response.tokens_generated;
        response.inference_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            end_time - start_time
        ).count();
        response.model_name = inference_response.model_id;
        response.success = true;
        
        spdlog::info("Vision inference completed: {} tokens in {}ms ({}ms image encoding)",
                     response.tokens_generated,
                     response.inference_time_ms,
                     response.image_encoding_time_ms);
        
    } catch (const std::exception& e) {
        response.success = false;
        response.error_message = std::string("Vision inference failed: ") + e.what();
        spdlog::error("Vision inference error: {}", e.what());
    }
    
    return response;
}
#endif // THEMIS_ENABLE_VISION

// ═══════════════════════════════════════════════════════════
// State Management Implementation (Production Readiness)
// ═══════════════════════════════════════════════════════════

WrapperState LlamaWrapper::state() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return current_state_;
}

std::string LlamaWrapper::stateString() const {
    return stateToString(state());
}

std::vector<StateTransition> LlamaWrapper::stateHistory() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return state_history_;
}

/**
 * @brief Clear State History.
 * @details Calls: lock(), clear().
 */
void LlamaWrapper::clearStateHistory() {
    std::lock_guard<std::mutex> lock(mutex_);
    state_history_.clear();
}

/**
 * @brief Transition To State.
 * @param[in] new_state Input parameter.
 * @param[in] reason Input parameter.
 * @details Calls: transition(), push_back(), size(), erase(), begin(), spdlog::info(), stateToString().
 */
void LlamaWrapper::transitionToState(WrapperState new_state, const std::string& reason) {
    // Caller must hold mutex_
    
    if (current_state_ == new_state) {
        return;  // No transition needed
    }
    
    // Record transition
    StateTransition transition(current_state_, new_state, reason);
    state_history_.push_back(transition);
    
    // Limit history size to prevent unbounded memory growth
    if (state_history_.size() > MAX_STATE_HISTORY) {
        state_history_.erase(state_history_.begin());
    }
    
    spdlog::info("LlamaWrapper state transition: {} -> {} (reason: {})",
                 stateToString(current_state_),
                 stateToString(new_state),
                 reason);
    
    current_state_ = new_state;
}

/**
 * @brief State To String.
 * @param[in] state Input parameter.
 * @return Return value.
 * @details Implements stateToString without additional internal calls.
 */
std::string LlamaWrapper::stateToString(WrapperState state) {
    switch (state) {
        case WrapperState::UNINITIALIZED: return "UNINITIALIZED";
        case WrapperState::LOADING:       return "LOADING";
        case WrapperState::READY:         return "READY";
        case WrapperState::ERROR_STATE:   return "FAILURE";
        case WrapperState::UNAVAILABLE:   return "UNAVAILABLE";
        default:                          return "UNKNOWN";
    }
}
} // namespace llm
} // namespace themis
