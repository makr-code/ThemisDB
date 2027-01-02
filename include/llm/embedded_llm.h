/**
 * @file embedded_llm.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "llm/llama_wrapper.h"
#include "llm/ethical_guidelines_manager.h"
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>
#include <functional>

namespace themis {
namespace llm {

class EmbeddedLLM {
public:
    using GenerateFullFn = std::function<InferenceResponse(const InferenceRequest&)>;
    using EmbedFn = std::function<std::vector<float>(const std::string&)>;

    struct Config {
        std::string model_path = "models/default.gguf";
        std::string model_id = "default";
        int n_gpu_layers = 0;          // 0 = CPU only
        int n_ctx = 2048;              // TinyLlama default context; explicit configs may override.
        int n_batch = 2048;
        int n_threads = 4;             // CPU threads
        bool enable_caching = true;    // Response caching
        bool enable_streaming = false; // Default: no streaming
        /**
         * @brief Exact placement admission request forwarded unchanged to the
         *        loader when model_path is non-empty.
         * @note An empty value intentionally fails closed at load time.
         */
        nlohmann::json placement_request = nlohmann::json::object();
        
        // Ethical guidelines configuration
        bool enable_ethical_guidelines = true;  // Enable ethical guidelines system
        std::string ethical_guidelines_config = "config/ethical_guidelines.yaml";
    };
    
    /**
     * @brief Embedded LLM.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit EmbeddedLLM(const Config& config);
    /**
     * @brief Embedded LLM.
     * @return Return value.
     */
    explicit EmbeddedLLM(); // Default constructor
    ~EmbeddedLLM();
    
    // ═══════════════════════════════════════════════════════════
    // Simple text generation (for AQL, content analysis, etc.)
    // ═══════════════════════════════════════════════════════════
    
    std::string generate(const std::string& prompt, int max_tokens = 512);
    
    std::string generateWithParams(
        const std::string& prompt,
        float temperature = 0.7f,
        float top_p = 0.9f,
        int max_tokens = 512
    );
    
    // ═══════════════════════════════════════════════════════════
    // Chat interface (for multi-turn conversations)
    // ═══════════════════════════════════════════════════════════
    
    std::string chat(
        const std::vector<ChatMessage>& messages,
        ChatFormat format = ChatFormat::ChatML
    );
    
    /**
     * @brief Chat Simple.
     * @param[in] system_prompt Input parameter.
     * @param[in] user_message Input parameter.
     * @return Return value.
     */
    std::string chatSimple(
        const std::string& system_prompt,
        const std::string& user_message
    );
    
    /// @brief Generates an L2-normalized embedding from the configured model or callback.
    /// @param text Text to embed; empty input returns an empty vector without backend work.
    /// @return A normalized model embedding, or an empty vector for empty input.
    /// @throws std::exception if the backend is unavailable or returns an empty,
    ///         zero, or non-finite vector; non-standard backend exceptions propagate.
    std::vector<float> embed(const std::string& text);
    
    /// @brief Generates one model-backed embedding for each input text.
    /// @param texts Texts to embed; empty entries produce empty vectors.
    /// @return Embeddings in input order.
    /// @throws std::exception if any non-empty input cannot be embedded; no
    ///         partial batch is returned. Non-standard backend exceptions propagate.
    std::vector<std::vector<float>> embedBatch(const std::vector<std::string>& texts);
    
    // ═══════════════════════════════════════════════════════════
    // Streaming (for SSE, real-time UI)
    // ═══════════════════════════════════════════════════════════
    
    /// @brief Generates text synchronously while forwarding callback deltas.
    /// @param prompt Non-empty prompt accepted by the configured safety policy.
    /// @param callback Optional delta sink. It is invoked for provider callbacks,
    ///        or once with the complete response only when the provider emitted
    ///        no deltas. Copying, concurrency, and re-entrancy are caller-owned.
    /// @param max_tokens Positive requested token budget enforced by the backend.
    /// @return The complete generated text.
    /// @throws std::runtime_error when generation fails or returns success=false.
    /// @note The call is synchronous and provides no transport cancellation.
    ///       A provider that emits deltas before later returning success=false can
    ///       already have invoked the callback; transport owners must buffer or
    ///       otherwise suppress partial publication on failure.
    std::string generateStreaming(
        const std::string& prompt,
        std::function<void(const std::string& token)> callback,
        int max_tokens = 512
    );
    
    /// @brief Generates text and forwards SSE-formatted callback deltas.
    /// @param prompt Non-empty prompt accepted by the configured safety policy.
    /// @param callback SSE event sink; the empty callback is rejected by the
    ///        underlying provider contract when streaming is unavailable.
    /// @param request_id Correlation value embedded in each SSE token payload.
    /// @param max_tokens Positive requested token budget enforced by the backend.
    /// @return The complete generated text after provider completion.
    /// @throws std::runtime_error when generation fails or returns success=false.
    /// @note This method does not emit a terminal event or manage a network
    ///       transport, cancellation, retries, or backpressure.
    std::string generateStreamingSSE(
        const std::string& prompt,
        std::function<void(const std::string& sse_event)> callback,
        const std::string& request_id = "",
        int max_tokens = 512
    );
    
    // ═══════════════════════════════════════════════════════════
    // Output formatting (for MCP, AQL, JSON responses)
    // ═══════════════════════════════════════════════════════════
    
    json generateAsMCP(const std::string& prompt, int max_tokens = 512);
    
    json generateAsJsonMarkdown(const std::string& prompt, int max_tokens = 512);
    
    /**
     * @brief Generate Full.
     * @param[in] request Input parameter.
     * @return Return value.
     */
    InferenceResponse generateFull(const InferenceRequest& request);
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ Utility methods ═══════════════════════════════════════════════════════════
     * @return True when the operation succeeds.
     */
    
    bool isReady() const;
    
    /**
     * @brief Get Model Info.
     * @return Return value.
     */
    std::string getModelInfo() const;
    
    /**
     * @brief Get Stats.
     * @return Return value.
     */
    json getStats() const;

    /**
     * @brief Set Generate Full Fn.
     * @param[in] fn Input parameter.
     */
    void setGenerateFullFn(GenerateFullFn fn);

    /**
     * @brief Set Embed Fn.
     * @param[in] fn Input parameter.
     */
    void setEmbedFn(EmbedFn fn);
    
    /**
     * @brief Clear Cache.
     */
    void clearCache();
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ Ethical Guidelines Support ═══════════════════════════════════════════════════════════
     * @return Pointer to the result.
     */
    
    EthicalGuidelinesManager* getEthicalGuidelines();
    
    /**
     * @brief Has Ethical Guidelines.
     * @return True when the operation succeeds.
     */
    bool hasEthicalGuidelines() const;

    /**
     * @brief Access the underlying LlamaWrapper's serving MultiLoRAManager
     *        (forwards to LlamaWrapper::loraManager()).
     *
     * Used by the server wiring to hot-load published adapters and to install the
     * adapter provenance verifier (MultiLoRAManager::setAdapterMetadataVerifier()).
     * Ownership stays with the wrapper owned by this EmbeddedLLM; the pointer is valid
     * for the lifetime of this EmbeddedLLM and must not be deleted.
     *
     * @return Non-owning pointer, or nullptr when no wrapper/manager exists.
     * @note Thread-safe (the wrapper and manager are created in the constructor and
     *       never replaced; the manager synchronises internally).
     */
    [[nodiscard]] MultiLoRAManager* loraManager() noexcept;

    /**
     * @brief Const overload of loraManager(); same lifetime and thread-safety rules.
     * @return Non-owning const pointer, or nullptr.
     */
    [[nodiscard]] const MultiLoRAManager* loraManager() const noexcept;
    
private:
    std::unique_ptr<LlamaWrapper> wrapper_;
    Config config_;
    std::unique_ptr<EthicalGuidelinesManager> ethical_guidelines_;

    mutable std::mutex callback_mutex_;
    GenerateFullFn generate_full_fn_;
    EmbedFn embed_fn_;

    // Embedding cache: text → embedding vector (thread-safe via cache_mutex_)
    mutable std::mutex cache_mutex_;
    std::unordered_map<std::string, std::vector<float>> embedding_cache_;
    
    // Internal helpers
    InferenceRequest createRequest(
        const std::string& prompt,
        int max_tokens,
        float temperature = 0.7f,
        float top_p = 0.9f
    );
    
    // Apply ethical guidelines to prompt if enabled
    std::string applyEthicalGuidelines(
        const std::string& prompt,
        const std::string& context_text = ""
    );
};

class EmbeddedLLMManager {
public:
    /**
     * @brief Instance.
     * @return Return value.
     */
    static EmbeddedLLMManager& instance();
    
    /**
     * @brief Initialize.
     * @param[in] config Input parameter.
     */
    void initialize(const EmbeddedLLM::Config& config);
    
    /**
     * @brief Get.
     * @return Return value.
     */
    EmbeddedLLM& get();
    
    /**
     * @brief Is Initialized.
     * @return True when the operation succeeds.
     */
    bool isInitialized() const;
    
private:
    EmbeddedLLMManager() = default;
    ~EmbeddedLLMManager() = default;
    
    std::unique_ptr<EmbeddedLLM> llm_;
    mutable std::mutex mutex_;
    bool initialized_ = false;
};

// Convenience macros for common use cases
#define THEMIS_LLM() themis::llm::EmbeddedLLMManager::instance().get()
#define THEMIS_LLM_GENERATE(prompt) THEMIS_LLM().generate(prompt)
#define THEMIS_LLM_EMBED(text) THEMIS_LLM().embed(text)
#define THEMIS_LLM_CHAT(messages) THEMIS_LLM().chat(messages)

} // namespace llm
} // namespace themis
