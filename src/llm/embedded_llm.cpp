/**
 * @file embedded_llm.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/embedded_llm.h"
#include "themis/llm/llm_factory.h"
#include "llm/embedding_finite.h"
#include "llm/prompt_safety_utils.h"
#ifdef THEMIS_ENABLE_GGML_BRIDGE
#include "storage/ggml_tensor_bridge.h"
#endif
#include "utils/error_registry.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <spdlog/spdlog.h>

namespace {

void validateAndNormalizeEmbedding(std::vector<float>& embedding) {
    if (embedding.empty()) {
        throw std::runtime_error("Embedding backend returned an empty vector");
    }

    double norm_squared = 0.0;
    for (const float value : embedding) {
        if (!themis::llm::detail::embeddingFinite(value)) {
            throw std::runtime_error("Embedding backend returned a non-finite value");
        }
        norm_squared += static_cast<double>(value) * value;
    }
    const double norm = std::sqrt(norm_squared);
    if (!themis::llm::detail::embeddingFinite(norm) || norm <= 0.0) {
        throw std::runtime_error("Embedding backend returned a zero or invalid vector");
    }

    for (float& value : embedding) {
        value = static_cast<float>(value / norm);
    }
}

#ifdef THEMIS_ENABLE_GGML_BRIDGE
/**
 * @brief Register Ggml Bridge Types Once.
 * @details Calls: std::call_once(), themis::storage::registerGgmlTypeTT(), spdlog::info().
 */
void registerGgmlBridgeTypesOnce() {
    static std::once_flag once;
    std::call_once(once, [] {
        const int type_id = themis::storage::registerGgmlTypeTT();
        if (type_id >= 0) {
            spdlog::info("EmbeddedLLM: ggml TT type registration ready (type_id={})", type_id);
        } else {
            spdlog::info("EmbeddedLLM: ggml TT type already registered (type_id={})", type_id);
        }
    });
}
#endif

} // namespace

namespace themis {
namespace llm {

namespace {

class RegisteredEmbeddedLLM final : public IEmbeddedLLM {
public:
    bool isReady() const override { return impl().isReady(); }
    std::string generate(const std::string& prompt) override {
        return impl().generate(prompt);
    }
    void generateStreaming(
        const std::string& prompt,
        const std::function<void(const std::string&)>& token_cb) override {
        (void)impl().generateStreaming(prompt, token_cb);
    }
    std::vector<float> embed(const std::string& text) override {
        return impl().embed(text);
    }
    std::vector<std::vector<float>> embedBatch(
        const std::vector<std::string>& texts) override {
        return impl().embedBatch(texts);
    }
    std::string generateWithParams(
        const std::string& prompt, float temperature, float top_p,
        int max_tokens) override {
        return impl().generateWithParams(prompt, temperature, top_p, max_tokens);
    }
    std::string chat(
        const std::vector<ChatMessage>& messages,
        ChatFormat format) override {
        return impl().chat(messages, format);
    }
    nlohmann::json generateAsMCP(
        const std::string& prompt, int max_tokens) override {
        return impl().generateAsMCP(prompt, max_tokens);
    }
    nlohmann::json generateAsJsonMarkdown(
        const std::string& prompt, int max_tokens) override {
        return impl().generateAsJsonMarkdown(prompt, max_tokens);
    }
    InferenceResponse generateFull(const InferenceRequest& request) override {
        return impl().generateFull(request);
    }
    bool hasEthicalGuidelines() const override {
        return impl().hasEthicalGuidelines();
    }
    EthicalGuidelinesManager* getEthicalGuidelines() override {
        return impl().getEthicalGuidelines();
    }
    nlohmann::json getStats() const override { return impl().getStats(); }
    void clearCache() override { impl().clearCache(); }
    std::string getModelInfo() const override { return impl().getModelInfo(); }

private:
    static EmbeddedLLM& impl() {
        return EmbeddedLLMManager::instance().get();
    }
};

const bool embedded_llm_factory_registered = [] {
    registerEmbeddedLLMFactory(
        [] { return std::make_shared<RegisteredEmbeddedLLM>(); });
    return true;
}();

} // namespace

// ═══════════════════════════════════════════════════════════
// EmbeddedLLM Implementation
// ═══════════════════════════════════════════════════════════

EmbeddedLLM::EmbeddedLLM()
    : EmbeddedLLM(Config{}) {
}

EmbeddedLLM::EmbeddedLLM(const Config& config)
    : config_(config) {
    
    // Configure LlamaWrapper
    LlamaWrapper::Config wrapper_config;
    wrapper_config.n_gpu_layers = config.n_gpu_layers;
    wrapper_config.n_ctx = config.n_ctx;
    wrapper_config.n_batch = config.n_batch > 0 ? config.n_batch : config.n_ctx;

    wrapper_ = std::make_unique<LlamaWrapper>(wrapper_config);

#ifdef THEMIS_ENABLE_GGML_BRIDGE
    registerGgmlBridgeTypesOnce();
#endif
    
    // Initialize ethical guidelines if enabled
    if (config.enable_ethical_guidelines) {
        try {
            ethical_guidelines_ = std::make_unique<EthicalGuidelinesManager>(
                config.ethical_guidelines_config
            );
            spdlog::info("Ethical guidelines enabled: {}", config.ethical_guidelines_config);
        } catch (const std::exception& e) {
            spdlog::warn("Failed to load ethical guidelines: {}. Continuing without.", e.what());
            ethical_guidelines_ = nullptr;
        }
    }
    
    // Load model
    if (!config.model_path.empty()) {
        nlohmann::json load_config = nlohmann::json::object();
        if (config.placement_request.is_object() &&
            !config.placement_request.empty()) {
            load_config["placement_request"] = config.placement_request;
        }
        if (!wrapper_->loadModel(config.model_path, load_config)) {
            errors::logError(errors::ErrorCode::ERR_LLM_MODEL_LOAD_FAILED, config.model_path);
        } else {
            spdlog::info("EmbeddedLLM initialized with model: {}", config.model_path);
        }
    }
}

EmbeddedLLM::~EmbeddedLLM() {
    if (wrapper_) {
        wrapper_->unloadModel();
    }
}

MultiLoRAManager* EmbeddedLLM::loraManager() noexcept {
    return wrapper_ ? wrapper_->loraManager() : nullptr;
}

const MultiLoRAManager* EmbeddedLLM::loraManager() const noexcept {
    return wrapper_ ? static_cast<const LlamaWrapper&>(*wrapper_).loraManager() : nullptr;
}

/**
 * @brief Set Generate Full Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void EmbeddedLLM::setGenerateFullFn(GenerateFullFn fn) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    generate_full_fn_ = std::move(fn);
}

/**
 * @brief Set Embed Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void EmbeddedLLM::setEmbedFn(EmbedFn fn) {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    embed_fn_ = std::move(fn);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Simple text generation ═══════════════════════════════════════════════════════════
 * @param[in] prompt Input parameter.
 * @param[in] max_tokens Input parameter.
 * @return Return value.
 * @details Calls: applyEthicalGuidelines(), createRequest(), generateFull(), hasEthicalGuidelines(), detectEthicalContext(), augmentResponse().
 */

std::string EmbeddedLLM::generate(const std::string& prompt, int max_tokens) {
    // Apply ethical guidelines to prompt
    std::string final_prompt = applyEthicalGuidelines(prompt);
    
    InferenceRequest request = createRequest(final_prompt, max_tokens);
    auto response = generateFull(request);
    
    // Apply ethical guidelines to response (add disclaimer if needed)
    if (hasEthicalGuidelines()) {
        auto detection_result = ethical_guidelines_->detectEthicalContext(prompt);
        response.text = ethical_guidelines_->augmentResponse(response.text, detection_result);
    }
    
    return response.text;
}

/**
 * @brief Generate With Params.
 * @param[in] prompt Input parameter.
 * @param[in] temperature Input parameter.
 * @param[in] top_p Input parameter.
 * @param[in] max_tokens Input parameter.
 * @return Return value.
 * @details Calls: applyEthicalGuidelines(), createRequest(), generateFull(), hasEthicalGuidelines(), detectEthicalContext(), augmentResponse().
 */
std::string EmbeddedLLM::generateWithParams(
    const std::string& prompt,
    float temperature,
    float top_p,
    int max_tokens
) {
    // Apply ethical guidelines to prompt
    std::string final_prompt = applyEthicalGuidelines(prompt);
    
    InferenceRequest request = createRequest(final_prompt, max_tokens, temperature, top_p);
    auto response = generateFull(request);
    
    // Apply ethical guidelines to response
    if (hasEthicalGuidelines()) {
        auto detection_result = ethical_guidelines_->detectEthicalContext(prompt);
        response.text = ethical_guidelines_->augmentResponse(response.text, detection_result);
    }
    
    return response.text;
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Chat interface ═══════════════════════════════════════════════════════════
 * @param[in] messages Input parameter.
 * @param[in] format Input parameter.
 * @return Return value.
 * @details Calls: formatChatMessages(), generate().
 */

std::string EmbeddedLLM::chat(
    const std::vector<ChatMessage>& messages,
    ChatFormat format
) {
    // Format messages using the chat template
    std::string formatted_prompt = wrapper_->formatChatMessages(messages, format);
    
    // Generate response
    return generate(formatted_prompt);
}

/**
 * @brief Chat Simple.
 * @param[in] system_prompt Input parameter.
 * @param[in] user_message Input parameter.
 * @return Return value.
 * @details Calls: chat().
 */
std::string EmbeddedLLM::chatSimple(
    const std::string& system_prompt,
    const std::string& user_message
) {
    std::vector<ChatMessage> messages = {
        {"system", system_prompt},
        {"user", user_message}
    };
    
    return chat(messages);
}

/**
 * @brief Generate a normalized embedding from the configured model or callback.
 * @param[in] text Text to embed; empty text returns an empty vector without backend work.
 * @return L2-normalized model embedding, or an empty vector for empty input.
 * @throws std::exception if no model backend is available or it returns an invalid vector.
 * @note Backend and callback failures propagate; no synthetic embedding is substituted.
 */

std::vector<float> EmbeddedLLM::embed(const std::string& text) {
    if (text.empty()) {
        return {};
    }

    EmbedFn embed_fn;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        embed_fn = embed_fn_;
    }
    if (embed_fn) {
        auto result = embed_fn(text);
        validateAndNormalizeEmbedding(result);
        return result;
    }

    {
        std::lock_guard<std::mutex> lk(cache_mutex_);
        auto it = embedding_cache_.find(text);
        if (it != embedding_cache_.end()) {
            return it->second;
        }
    }

    if (!wrapper_) {
        throw std::runtime_error("Embedding model backend is not configured");
    }

    auto embedding = wrapper_->managedEmbed(text);
    validateAndNormalizeEmbedding(embedding);
    {
        std::lock_guard<std::mutex> lk(cache_mutex_);
        embedding_cache_.emplace(text, embedding);
    }
    return embedding;
}

/**
 * @brief Embed Batch.
 * @param[in] texts Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), push_back(), embed().
 */
std::vector<std::vector<float>> EmbeddedLLM::embedBatch(const std::vector<std::string>& texts) {
    std::vector<std::vector<float>> embeddings;
    embeddings.reserve(texts.size());
    
    for (const auto& text : texts) {
        embeddings.push_back(embed(text));  // reuse cached embed()
    }
    
    return embeddings;
}

// ═══════════════════════════════════════════════════════════
// Streaming
// ═══════════════════════════════════════════════════════════

std::string EmbeddedLLM::generateStreaming(
    const std::string& prompt,
    std::function<void(const std::string& token)> callback,
    int max_tokens
) {
    InferenceRequest request = createRequest(prompt, max_tokens);
    request.stream_callback = callback;
    auto response = generateFull(request);
    if (!response.success) {
        throw std::runtime_error(
            response.error_message.empty()
                ? "LLM streaming generation failed"
                : response.error_message);
    }
    return response.text;
}

std::string EmbeddedLLM::generateStreamingSSE(
    const std::string& prompt,
    std::function<void(const std::string& sse_event)> callback,
    const std::string& request_id,
    int max_tokens
) {
    if (!callback) {
        throw std::invalid_argument("SSE stream callback must not be empty");
    }
    // Wrapper callback that formats tokens as SSE
    auto sse_callback = [&callback, &request_id](const std::string& token) {
        std::string sse_event = LlamaWrapper::formatStreamTokenAsSSE(token, request_id);
        callback(sse_event);
    };
    
    return generateStreaming(prompt, sse_callback, max_tokens);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Output formatting ═══════════════════════════════════════════════════════════
 * @param[in] prompt Input parameter.
 * @param[in] max_tokens Input parameter.
 * @return Return value.
 * @details Calls: createRequest(), generateFull(), LlamaWrapper::formatAsMCPResponse().
 */

json EmbeddedLLM::generateAsMCP(const std::string& prompt, int max_tokens) {
    InferenceRequest request = createRequest(prompt, max_tokens);
    auto response = generateFull(request);
    return LlamaWrapper::formatAsMCPResponse(response);
}

/**
 * @brief Generate As Json Markdown.
 * @param[in] prompt Input parameter.
 * @param[in] max_tokens Input parameter.
 * @return Return value.
 * @details Calls: createRequest(), generateFull(), LlamaWrapper::formatAsJsonMarkdown().
 */
json EmbeddedLLM::generateAsJsonMarkdown(const std::string& prompt, int max_tokens) {
    InferenceRequest request = createRequest(prompt, max_tokens);
    auto response = generateFull(request);
    return LlamaWrapper::formatAsJsonMarkdown(response);
}

/**
 * @brief Generate Full.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: prompt_safety::sanitizePromptWithSharedPolicy(), spdlog::warn(), std::move(), lock(), generate_full_fn_(), empty(), stream_callback(), what().
 */
InferenceResponse EmbeddedLLM::generateFull(const InferenceRequest& request) {
    std::string sanitized_prompt = {};
    std::string blocked_rule = {};
    std::string blocked_reason = {};
    if (!prompt_safety::sanitizePromptWithSharedPolicy(
            request.prompt, sanitized_prompt, &blocked_rule, &blocked_reason)) {
        spdlog::warn("EmbeddedLLM: prompt blocked by safety policy '{}': {}",
                     blocked_rule, blocked_reason);
        InferenceResponse resp;
        resp.request_id = request.request_id;
        resp.model_id = request.model_id;
        resp.trace_id = request.trace_id;
        resp.span_id = request.span_id;
        resp.success = false;
        resp.error_message = "Prompt blocked by safety policy: " + blocked_rule;
        resp.metadata = json{{"llm_enabled", false}, {"backend", "safety-blocked"}, {"model_backend_ready", false}};
        return resp;
    }

    InferenceRequest safe_req = request;
    safe_req.prompt = std::move(sanitized_prompt);

    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        if (generate_full_fn_) {
            try {
                bool callback_invoked = false;
                if (safe_req.stream_callback) {
                    auto caller_callback = safe_req.stream_callback;
                    safe_req.stream_callback =
                        [caller_callback = std::move(caller_callback),
                         &callback_invoked](const std::string& token) mutable {
                            callback_invoked = true;
                            caller_callback(token);
                        };
                }
                auto response = generate_full_fn_(safe_req);
                if (response.success && safe_req.stream_callback && !callback_invoked &&
                    !response.text.empty()) {
                    try {
                        safe_req.stream_callback(response.text);
                    } catch (const std::exception& e) {
                        spdlog::warn("EmbeddedLLM stream callback failed: {}", e.what());
                    } catch (...) {
                        spdlog::warn("EmbeddedLLM stream callback threw a non-std exception; stream token delivery skipped");
                    }
                }
                return response;
            } catch (const std::exception& e) {
                spdlog::warn("EmbeddedLLM generate bridge callback failed: {}", e.what());
                InferenceResponse resp;
                resp.request_id = safe_req.request_id;
                resp.model_id = safe_req.model_id;
                resp.model_used = safe_req.model_id;
                resp.trace_id = safe_req.trace_id;
                resp.span_id = safe_req.span_id;
                resp.success = false;
                resp.error_message = e.what();
                resp.metadata = json{{"llm_enabled", false},
                                     {"backend", "provider-error"},
                                     {"model_backend_ready", false}};
                return resp;
            } catch (...) {
                spdlog::warn("EmbeddedLLM generate bridge callback threw a non-std exception; returning fail-closed response");
                InferenceResponse resp;
                resp.request_id = safe_req.request_id;
                resp.model_id = safe_req.model_id;
                resp.model_used = safe_req.model_id;
                resp.trace_id = safe_req.trace_id;
                resp.span_id = safe_req.span_id;
                resp.success = false;
                resp.error_message = "Embedded LLM provider failed with an unknown exception";
                resp.metadata = json{{"llm_enabled", false},
                                     {"backend", "provider-error"},
                                     {"model_backend_ready", false}};
                return resp;
            }
        }
    }

    if (!wrapper_ || !wrapper_->isModelLoaded()) {
        InferenceResponse resp;
        resp.request_id = safe_req.request_id;
        resp.model_id = safe_req.model_id;
        resp.model_used = safe_req.model_id;
        resp.trace_id = safe_req.trace_id;
        resp.span_id = safe_req.span_id;
        resp.success = false;
        resp.error_message = "LLM backend not initialized — configure a model or build with THEMIS_ENABLE_LLM";
        resp.metadata = json{{"llm_enabled", false}, {"backend", "no-backend-fail-closed"}, {"model_backend_ready", false}};
        return resp;
    }

    try {
        return wrapper_->managedGenerate(safe_req);
    } catch (const std::exception& e) {
        InferenceResponse resp;
        resp.request_id = safe_req.request_id;
        resp.model_id = safe_req.model_id;
        resp.trace_id = safe_req.trace_id;
        resp.span_id = safe_req.span_id;
        resp.success = false;
        resp.error_message = e.what();
        resp.metadata = json{{"llm_enabled", false}, {"backend", "no-backend-fail-closed"}, {"model_backend_ready", false}};
        return resp;
    }
}

// ═══════════════════════════════════════════════════════════
// Utility methods
// ═══════════════════════════════════════════════════════════

bool EmbeddedLLM::isReady() const {
    {
        /**
         * @brief Lock.
         * @param[in] callback_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(callback_mutex_);
        if (generate_full_fn_ || embed_fn_) {
            return true;
        }
    }
    return wrapper_ && wrapper_->isModelLoaded();
}

std::string EmbeddedLLM::getModelInfo() const {
    if (!wrapper_) {
        return "No model loaded";
    }
    
    auto info = wrapper_->getModelInfo();
    if (!info) {
        return "Model info unavailable";
    }
    
    return info->model_id + " (loaded)";
}

json EmbeddedLLM::getStats() const {
    /**
     * @brief Lock.
     * @param[in] callback_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(callback_mutex_);
    const bool has_backend = static_cast<bool>(generate_full_fn_);
    const bool model_ready = wrapper_ && wrapper_->isModelLoaded();

    json stats = json{
        {"llm_enabled", false},
        {"embedding_enabled", true},
        {"initialized", true},
        {"backend", has_backend ? "injected-callback" : (model_ready ? "llama-cpp-backend" : "no-backend-fail-closed")},
        {"override_generate_backend", has_backend},
        {"override_embedding_backend", static_cast<bool>(embed_fn_)},
        {"model_backend_ready", model_ready}
    };

    if (wrapper_ && model_ready) {
        auto perf = wrapper_->getPerformanceStats();
        stats.update(perf);
    }

    return stats;
}

/**
 * @brief Clear Cache.
 * @details Calls: lk(), size(), clear(), spdlog::info().
 */
void EmbeddedLLM::clearCache() {
    std::size_t count = {};
    {
        std::lock_guard<std::mutex> lk(cache_mutex_);
        count = embedding_cache_.size();
        embedding_cache_.clear();
    }
    spdlog::info("EmbeddedLLM: embedding cache cleared ({} entries removed)", count);
}

/**
 * @brief ═══════════════════════════════════════════════════════════ Internal helpers ═══════════════════════════════════════════════════════════
 * @param[in] prompt Input parameter.
 * @param[in] max_tokens Input parameter.
 * @param[in] temperature Input parameter.
 * @param[in] top_p Input parameter.
 * @return Return value.
 * @details Implements createRequest without additional internal calls.
 */

InferenceRequest EmbeddedLLM::createRequest(
    const std::string& prompt,
    int max_tokens,
    float temperature,
    float top_p
) {
    InferenceRequest request;
    request.prompt = prompt;
    request.max_tokens = max_tokens;
    request.temperature = temperature;
    request.top_p = top_p;
    request.model_id = config_.model_id;
    
    return request;
}

/**
 * @brief Apply Ethical Guidelines.
 * @param[in] prompt Input parameter.
 * @param[in] context_text Input parameter.
 * @return Return value.
 * @details Calls: isEnabled(), empty(), detectEthicalContext(), augmentPrompt().
 */
std::string EmbeddedLLM::applyEthicalGuidelines(
    const std::string& prompt,
    const std::string& context_text) {
    
    if (!ethical_guidelines_ || !ethical_guidelines_->isEnabled()) {
        return prompt;
    }
    
    // Detect ethical context in prompt (and optionally in context)
    std::string text_to_check = context_text.empty() ? prompt : prompt + " " + context_text;
    auto detection_result = ethical_guidelines_->detectEthicalContext(text_to_check);
    
    // Augment prompt if ethical context detected or if always_apply_default is true
    return ethical_guidelines_->augmentPrompt(prompt, detection_result);
}

/**
 * @brief Get Ethical Guidelines.
 * @return Pointer to the result.
 * @details Calls: get().
 */
EthicalGuidelinesManager* EmbeddedLLM::getEthicalGuidelines() {
    return ethical_guidelines_.get();
}

bool EmbeddedLLM::hasEthicalGuidelines() const {
    return ethical_guidelines_ != nullptr && ethical_guidelines_->isEnabled();
}

/**
 * @brief ═══════════════════════════════════════════════════════════ EmbeddedLLMManager Implementation (Singleton) ═══════════════════════════════════════════════════════════
 * @return Return value.
 * @details Implements instance without additional internal calls.
 */

EmbeddedLLMManager& EmbeddedLLMManager::instance() {
    static EmbeddedLLMManager instance;
    return instance;
}

/**
 * @brief Initialize.
 * @param[in] config Input parameter.
 * @details Calls: lock(), spdlog::warn(), spdlog::info().
 */
void EmbeddedLLMManager::initialize(const EmbeddedLLM::Config& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (initialized_) {
        spdlog::warn("EmbeddedLLMManager already initialized");
        return;
    }
    
    llm_ = std::make_unique<EmbeddedLLM>(config);
    initialized_ = true;
    
    spdlog::info("EmbeddedLLMManager initialized");
}

/**
 * @brief Get.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock().
 */
EmbeddedLLM& EmbeddedLLMManager::get() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (!initialized_) {
        throw std::runtime_error("EmbeddedLLMManager not initialized. Call initialize() first.");
    }
    
    return *llm_;
}

bool EmbeddedLLMManager::isInitialized() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return initialized_;
}

} // namespace llm
} // namespace themis
