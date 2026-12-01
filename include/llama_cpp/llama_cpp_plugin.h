#pragma once

#include "llm/llm_plugin_interface.h"
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <functional>
#include <nlohmann/json.hpp>

#ifdef THEMIS_LLM_ENABLED
#include "llm/llama_wrapper.h"
#endif

namespace themis {
namespace llamacpp {

using json = nlohmann::json;

/**
 * @brief Standalone llama_cpp plugin that wraps the existing LlamaWrapper
 *        and exposes it through the ILLMPlugin interface for dynamic loading.
 *
 * This plugin bridges the existing LlamaWrapper implementation with the
 * plugin system. It can be loaded dynamically via THEMIS_LLM_PLUGIN() and
 * registered in the PluginManager.
 *
 * Usage without model (test/stub mode):
 *   - initialize() returns true without loading any model
 *   - generate() returns an empty InferenceResponse
 *
 * Usage with model:
 *   - initialize() calls loadModel() with model_path from config
 *
 * Streaming:
 *   - Set InferenceRequest::stream_callback to receive tokens one-by-one.
 *   - Alternatively call generateStream(request, callback) directly.
 *
 * Batch inference:
 *   - generateBatch(requests) iterates over each request and calls generate().
 */
class LlamaCppPlugin : public llm::ILLMPlugin {
public:
    LlamaCppPlugin();
    ~LlamaCppPlugin() override;

    LlamaCppPlugin(LlamaCppPlugin&&) noexcept = default;
    LlamaCppPlugin& operator=(LlamaCppPlugin&&) noexcept = default;

    // ── ILLMPlugin ────────────────────────────────────────────────────────
    /// A non-empty model path succeeds only when the real wrapper loads it.
    bool loadModel(const std::string& model_path, const json& config) override;
    void unloadModel() override;
    std::optional<llm::ModelInfo> getModelInfo() const override;
    /// @copydoc llm::ILLMPlugin::isModelLoaded
    [[nodiscard]] bool isModelLoaded() const override;

    /**
     * @brief Return whether a real llama.cpp wrapper is loaded.
     *
     * Unlike isModelLoaded(), this is false for the test-only no-model stub.
     */
    bool hasRealRuntimeLoaded() const;

    /// Loads the adapter through the active LlamaWrapper/LoRA runtime.
    /// Returns false when no real model runtime or adapter bridge is available.
    bool loadLoRA(const std::string& lora_id, const std::string& lora_path,
                  float scale) override;
    /// @copydoc llm::ILLMPlugin::unloadLoRA
    bool unloadLoRA(const std::string& lora_id) override;
    /// @copydoc llm::ILLMPlugin::listLoRAs
    std::vector<llm::LoRAInfo> listLoRAs() const override;

    llm::InferenceResponse generate(const llm::InferenceRequest& request) override;
    llm::InferenceResponse generateRAG(const llm::RAGContext& rag_context,
                                        const llm::InferenceRequest& request) override;
    /**
     * @brief Computes an embedding using the loaded model or injected backend.
     * @param text Text passed to the backend.
     * @return A nonempty, finite, nonzero vector; injected output is not normalized.
     * @throws std::runtime_error if no model or backend is available or output is invalid.
     * @note Backend exceptions propagate; calls are serialized with model lifecycle operations.
     */
    std::vector<float> embed(const std::string& text) override;

    /**
     * @brief Computes an embedding and its model-content/algorithm identity atomically.
     * @param text Non-empty text to embed.
     * @return Valid embedding with a SHA-256-based identity.
     * @throws std::runtime_error if a real, identifiable model or valid output is unavailable.
     * @note The model file must remain immutable for the lifetime of the loaded model.
     *       Model lifecycle operations and this call are serialized.
     */
    llm::IdentifiedEmbedding embedIdentified(const std::string& text);
    
    /**
     * @brief Generate K draft tokens with per-token logit distributions.
     *
     * This API is intended for speculative-decoding verification flows when a
     * real llama.cpp backend is available. It returns a token list and the
     * corresponding logit rows used to validate the draft sequence.
     *
     * @param request        Inference request (prompt + generation parameters).
     * @param k              Number of draft tokens to produce (0 is valid).
     * @param vocab_size_hint Expected vocabulary size; this is used as a
     *                       capacity hint when constructing the result object.
     * @return DraftTokensResult with k tokens and k logit rows (empty when k==0).
     */
    llm::ILLMPlugin::DraftTokensResult generateDraftTokens(
        const llm::InferenceRequest& request,
        size_t                       k,
        size_t                       vocab_size_hint) override;

    /**
     * @brief Compute exact target-model logits for supplied speculative draft tokens.
     *
     * Forwards to the live `LlamaWrapper` when a real llama.cpp model is loaded.
     * The returned matrix contains exactly `draft_token_ids.size() + 1` rows and
     * is directly compatible with `SpeculativeDecoder::verify()`.
     *
     * @param request Verification request whose prompt defines the current prefix.
     * @param draft_token_ids Draft token IDs to evaluate in target-vocabulary space.
     * @return `(K+1) x vocab_size` raw target-logit matrix.
     *
     * @throws std::runtime_error if no live llama.cpp wrapper/model is available.
     * @throws std::invalid_argument if any supplied token is outside the loaded vocabulary range.
     */
    [[nodiscard]] std::vector<std::vector<float>> computeTargetLogitsForTokens(
        const llm::InferenceRequest& request,
        const std::vector<int>& draft_token_ids
    );

    llm::LLMCapabilities getCapabilities() const override;
    [[nodiscard]] std::optional<llm::InferenceMemoryEstimate>
    estimatePeakInferenceVram(const llm::InferenceRequest& request,
                              llm::InferenceWorkload workload) const override;
    json getMemoryStats() const override;
    json getPerformanceStats() const override;

    std::vector<uint8_t> exportLoRA(const std::string& lora_id) override;
    bool importLoRA(const std::string& lora_id,
                    const std::vector<uint8_t>& data) override;

    // ── Extended API (beyond ILLMPlugin) ──────────────────────────────────

    /**
     * @brief Inject a custom embedding backend for stub/test environments.
     *
     * When no real wrapper is loaded, `embed()` delegates to @p fn.
     *
     * @param fn  Callable `std::vector<float>(const std::string& text)`.
     *            Exceptions propagate; empty, zero, and non-finite vectors fail.
     *            A loaded model is still required. Passing nullptr clears it.
     *            The callable must not re-enter this plugin while it is running.
     */
    using EmbedFn = std::function<std::vector<float>(const std::string& text)>;
    void setEmbedFn(EmbedFn fn);

    /**
     * @brief Inject a custom generation backend for stub/test environments.
     *
     * When set, `generate()` delegates to @p fn before using the built-in
     * fail-closed stub path. This allows non-llama.cpp builds to forward text
     * generation into an external backend while preserving the existing error
     * response when no callback is configured. A backend that emits stream
     * callbacks owns the deltas for that request; the plugin emits the returned
     * full text only when no delta was emitted and the response succeeded.
     * A failed response never receives a synthetic full-text callback.
     *
     * @note The callback must not assume serialized concurrent invocation.
     */
    using GenerateFn = std::function<llm::InferenceResponse(const llm::InferenceRequest&)>;
    void setGenerateFn(GenerateFn fn);

    /**
     * @brief Set an optional inference policy gate.
     *
     * When set, generate() and generateRAG() invoke this function before
     * dispatching to the inference backend.  The gate receives the request and
     * an output parameter for a human-readable denial reason.  Returning
     * @c false causes the call to return success=false with the denial reason
     * as error_message.  Returning @c true allows inference to proceed.
     *
     * This is the recommended integration point for governance policy engines
     * (e.g. PolicyEngine::checkInferencePermission()) without introducing a
     * compile-time dependency on the governance library.
     *
     * Thread-safe: stored under mutex_.
     *
     * @param fn  Callable matching PolicyFn; nullptr disables the gate (default).
     */
    using PolicyFn = std::function<bool(const llm::InferenceRequest&, std::string& denial_reason)>;
    void setPolicyFn(PolicyFn fn);

    /**
     * @brief Streaming generation convenience wrapper.
     *
     * Calls generate() with the given request, injecting @p token_callback into
     * InferenceRequest::stream_callback.  When a real llama.cpp model is wired in,
     * each sampled token is forwarded to the callback before the full response is
     * returned.  In stub mode the callback receives the stub response as a single
     * "token" so that callers always get at least one callback invocation.
     *
     * @param request       Inference parameters (stream_callback field is overwritten).
     * @param token_callback Called once per token; must not throw.
     * @return Full InferenceResponse (same as generate()).
     */
    llm::InferenceResponse generateStream(
        llm::InferenceRequest request,
        std::function<void(const std::string& token)> token_callback);

    /**
     * @brief Batch inference over multiple requests.
     *
     * Iterates over @p requests and calls generate() for each one.
     * Order of responses mirrors order of requests.
     *
     * @param requests Vector of inference requests.
     * @return Vector of InferenceResponse, same size as @p requests.
     */
    std::vector<llm::InferenceResponse> generateBatch(
        const std::vector<llm::InferenceRequest>& requests);

    std::string getPluginVersion() const { return "2.1.0"; }
    std::string getModelId() const;

private:
    bool        model_loaded_ = false;
    bool gpu_accelerated_ = false;
    std::string model_path_;
    std::string model_id_;
    size_t      context_length_ = 4096; ///< Model context window (tokens); set by loadModel()
    mutable std::mutex mutex_;

    std::atomic<uint64_t> inference_count_{0};
    std::atomic<uint64_t> error_count_{0};
    /// Streaming retry counter — incremented by Sub-Agent D retry logic.
    std::atomic<uint64_t> stream_retry_count_{0};

    struct LoRAEntry {
        std::string id;
        std::string path;
        float       scale = 1.0f;
    };
    std::vector<LoRAEntry> loras_;

/// Injected embedding backend (Stub #200 injection API).
    EmbedFn embed_fn_;
    std::vector<float> embedLocked(const std::string& text);
    GenerateFn generate_fn_;
    /// Optional inference policy gate (nullptr = no check).
    PolicyFn policy_fn_;

    /// @brief Compute a hex digest of the file at @p path.
    /// Uses FNV-64 as a CI-safe placeholder; swap for SHA-256 (OpenSSL EVP)
    /// in production deployments where libcrypto is available.
    /// Returns empty string on I/O error.
    static std::string computeFileDigest(const std::string& path);

#ifdef THEMIS_LLM_ENABLED
    /// Real llama.cpp inference backend, created when a non-empty model path is
    /// provided to loadModel().  Null in stub/CI mode (empty model path).
    std::shared_ptr<llm::LlamaWrapper> wrapper_;
#endif
};

} // namespace llamacpp
} // namespace themis

// Export macro for dynamic loading
THEMIS_LLM_PLUGIN();
