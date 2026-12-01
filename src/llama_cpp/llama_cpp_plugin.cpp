#include "llama_cpp/llama_cpp_plugin.h"
#include "llm/context_window_budget.h"
#include "llm/embedding_finite.h"
#include "llm/json_schema_converter.h"
#include <stdexcept>
#include "llm/rag_helpers.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

#ifndef THEMIS_NO_SPDLOG
#include <spdlog/spdlog.h>
#else
namespace spdlog {
template <typename... Args>
inline void info(const char*, Args&&...) {}
template <typename... Args>
inline void debug(const char*, Args&&...) {}
template <typename... Args>
inline void warn(const char*, Args&&...) {}
} // namespace spdlog
#endif

namespace themis {
namespace llamacpp {

namespace {
constexpr size_t kDefaultDraftFallbackVocabSize = 32000;
constexpr size_t kMaxDraftFallbackVocabSize = 65536;
constexpr size_t kMinContextLength = 128;
constexpr size_t kMaxContextLength = 131072;

template <typename T>
bool readBoundedInteger(const json& config, const char* key, T minimum, T maximum,
                        T& value) {
    if (!config.contains(key)) {
        return true;
    }
    const auto& entry = config[key];
    if (!entry.is_number_integer()) {
        return false;
    }
    const auto raw = entry.get<int64_t>();
    if (raw < static_cast<int64_t>(minimum) ||
        raw > static_cast<int64_t>(maximum)) {
        return false;
    }
    value = static_cast<T>(raw);
    return true;
}

bool validateRuntimeConfig(const json& config) {
    try {
        int ignored_int = 0;
        size_t ignored_size = 0;
        return readBoundedInteger(config, "context_length", kMinContextLength,
                                  kMaxContextLength, ignored_size) &&
               readBoundedInteger(
                   config, "n_ctx", static_cast<int>(kMinContextLength),
                   static_cast<int>(kMaxContextLength), ignored_int) &&
               readBoundedInteger(config, "n_batch", int{1}, int{16384},
                                  ignored_int) &&
               readBoundedInteger(config, "n_threads", int{1}, int{256},
                                  ignored_int) &&
               readBoundedInteger(config, "n_gpu_layers", int{-1}, int{10000},
                                  ignored_int) &&
               (!config.value("verify_model_digest", false) ||
                !config.value("expected_model_digest", std::string{}).empty());
    } catch (const nlohmann::json::exception&) {
        return false;
    }
}
} // namespace

LlamaCppPlugin::LlamaCppPlugin() = default;
LlamaCppPlugin::~LlamaCppPlugin() { unloadModel(); }

/**
 * @brief ── loadModel / unloadModel ───────────────────────────────────────────────────
 * @param[in] model_path Path to the model.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), empty(), contains(), is_number(), reset(), std::move(), getModelInfo(), value().
 */

bool LlamaCppPlugin::loadModel(const std::string& model_path, const json& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!config.is_object() || !validateRuntimeConfig(config)) {
        return false;
    }
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    if (model_path.empty()) {
        return false;
    }
#endif
    model_loaded_ = false;
    model_path_   = model_path;
    model_id_     = model_path.empty() ? "stub" : model_path;
    gpu_accelerated_ = !config.contains("n_gpu_layers") ||
        !config["n_gpu_layers"].is_number() ||
        config["n_gpu_layers"].get<int>() > 0;

    // Read context window size from config (keys: "context_length" or "n_ctx").
    // Fall back to 4 096 when neither key is present or the value is 0.
    size_t ctx = 0;
    if (config.contains("context_length") && config["context_length"].is_number()) {
        ctx = config["context_length"].get<size_t>();
    } else if (config.contains("n_ctx") && config["n_ctx"].is_number()) {
        ctx = config["n_ctx"].get<size_t>();
    }
    context_length_ = (ctx > 0) ? ctx : llm::kDefaultContextWindowTokens;

#ifdef THEMIS_LLM_ENABLED
    // When a real model path is supplied, attempt to create a LlamaWrapper and
    // load the model through it. Any exception or load failure leaves the
    // wrapper unavailable; production builds reject that configured path below.
    wrapper_.reset();
    if (!model_path.empty()) {
        try {
            llm::LlamaWrapper::Config wrapper_cfg;
            if (config.contains("n_gpu_layers") && config["n_gpu_layers"].is_number())
                wrapper_cfg.n_gpu_layers = config["n_gpu_layers"].get<int>();
            if (config.contains("n_ctx") && config["n_ctx"].is_number())
                wrapper_cfg.n_ctx = config["n_ctx"].get<int>();
            else if (config.contains("context_length") && config["context_length"].is_number())
                wrapper_cfg.n_ctx = static_cast<int>(config["context_length"].get<size_t>());
            if (config.contains("n_batch") && config["n_batch"].is_number())
                wrapper_cfg.n_batch = config["n_batch"].get<int>();
            if (config.contains("n_threads") && config["n_threads"].is_number())
                wrapper_cfg.n_threads = config["n_threads"].get<int>();
            wrapper_cfg.inference_vram_device_id =
                config.value("inference_vram_device_id", std::string{});
            const auto readVramMegabytes = [&config](const char* key) -> size_t {
                if (!config.contains(key)) {
                    return 0;
                }
                const auto& value = config[key];
                if (value.is_number_unsigned()) {
                    const auto amount = value.get<uint64_t>();
                    if (amount > std::numeric_limits<size_t>::max()) {
                        throw std::invalid_argument(std::string(key) + " is too large");
                    }
                    return static_cast<size_t>(amount);
                }
                if (value.is_number_integer()) {
                    const auto amount = value.get<int64_t>();
                    if (amount < 0) {
                        throw std::invalid_argument(std::string(key) + " cannot be negative");
                    }
                    return static_cast<size_t>(amount);
                }
                throw std::invalid_argument(std::string(key) + " must be an integer");
            };
            wrapper_cfg.inference_vram_budget_mb =
                readVramMegabytes("inference_vram_budget_mb");
            wrapper_cfg.inference_vram_reservation_mb =
                readVramMegabytes("inference_vram_reservation_mb");
            // Disable the response cache to avoid an unconditional RocksDB
            // initialisation during startup (matches LlamaWrapper default comment).
            wrapper_cfg.enable_response_cache = false;
            // Continuous batching is managed externally; keep it off in the plugin.
            wrapper_cfg.use_continuous_batching = false;

            auto w = std::make_unique<llm::LlamaWrapper>(wrapper_cfg);
            if (w->loadModel(model_path, config)) {
                wrapper_ = std::move(w);
                // Prefer the wrapper's richer context-length information.
                auto info = wrapper_->getModelInfo();
                if (info && info->context_length > 0)
                    context_length_ = info->context_length;

                // Opt-in model integrity: when config["verify_model_digest"] is
                // true and config["expected_model_digest"] is set, compute a
                // file digest and compare. Fail-closed on mismatch.
                if (config.value("verify_model_digest", false)) {
                    const std::string expected =
                        config.value("expected_model_digest", "");
                    if (!expected.empty()) {
                        const std::string actual = computeFileDigest(model_path);
                        if (actual != expected) {
                            wrapper_.reset();
                            model_loaded_ = false;
                            return false; // Digest mismatch — fail-closed
                        }
                    }
                }
            }
        } catch (...) {
            // Leave wrapper_ null; only the test-only stub build may continue.
            wrapper_.reset();
        }
    }
#endif

#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    // A configured model path must never be reported as loaded when the real
    // llama.cpp runtime failed to open it. This keeps malformed artifacts and
    // unavailable runtime bridges visible to production callers.
    if (!model_path.empty()) {
#ifdef THEMIS_LLM_ENABLED
        if (!wrapper_) {
            return false;
        }
#else
        return false;
#endif
    }
#endif

    model_loaded_ = true;
    return true;
}

bool LlamaCppPlugin::hasRealRuntimeLoaded() const {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef THEMIS_LLM_ENABLED
    return model_loaded_ && wrapper_ != nullptr;
#else
    return false;
#endif
}

bool LlamaCppPlugin::isModelLoaded() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return model_loaded_;
}

/**
 * @brief Unload Model.
 * @details Calls: lock(), clear(), reset().
 */
void LlamaCppPlugin::unloadModel() {
    std::lock_guard<std::mutex> lock(mutex_);
    model_loaded_ = false;
    model_id_.clear();
    model_path_.clear();
    loras_.clear();
#ifdef THEMIS_LLM_ENABLED
    wrapper_.reset();
#endif
}

// ── getModelInfo ──────────────────────────────────────────────────────────────

std::optional<llm::ModelInfo> LlamaCppPlugin::getModelInfo() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (!model_loaded_) {
      return std::nullopt;
    }
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        auto info = wrapper_->getModelInfo();
        if (info) {
          return info;
        }
    }
#endif
    llm::ModelInfo info;
    info.model_id       = model_id_;
    info.path           = model_path_;
    info.context_length = context_length_;
    return info;
}

std::string LlamaCppPlugin::getModelId() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return model_id_;
}

/**
 * @brief ── LoRA management ───────────────────────────────────────────────────────────
 * @param[in] lora_id Identifier of the lora.
 * @param[in] lora_path Path to the lora.
 * @param[in] scale Input parameter.
 * @return True when the operation succeeds.
 * @details Delegates to the live LlamaWrapper/LoRA runtime. The metadata-only
 *          registry is available exclusively to test-stub builds without a model.
 */

bool LlamaCppPlugin::loadLoRA(const std::string& lora_id,
                               const std::string& lora_path, float scale) {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        return model_loaded_ && wrapper_->loadLoRA(lora_id, lora_path, scale);
    }
#endif
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    // A real configured model requires the live wrapper/adapter bridge.
    return false;
#else
    // Test-only metadata registry for plugin contract tests without a model.
    if (!model_path_.empty()) {
        return false;
    }
    // Remove existing entry with same id
    loras_.erase(std::remove_if(loras_.begin(), loras_.end(),
                                [&](const LoRAEntry& e){ return e.id == lora_id; }),
                 loras_.end());
    loras_.push_back({lora_id, lora_path, scale});
    return true;
#endif
}

/**
 * @brief Unload Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @return True when the operation succeeds.
 * @details Delegates adapter removal to the live LlamaWrapper/LoRA runtime.
 */
bool LlamaCppPlugin::unloadLoRA(const std::string& lora_id) {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        return wrapper_->unloadLoRA(lora_id);
    }
#endif
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    return false;
#else
    if (!model_path_.empty()) {
        return false;
    }
    const auto before = loras_.size();
    loras_.erase(std::remove_if(loras_.begin(), loras_.end(),
                                [&](const LoRAEntry& e){ return e.id == lora_id; }),
                 loras_.end());
    return loras_.size() < before;
#endif
}

std::vector<llm::LoRAInfo> LlamaCppPlugin::listLoRAs() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        return wrapper_->listLoRAs();
    }
#endif
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    return {};
#else
    if (!model_path_.empty()) {
        return {};
    }
    std::vector<llm::LoRAInfo> result = {};

    result.reserve(loras_.size());
    for (const auto& e : loras_) {
        llm::LoRAInfo info;
        info.lora_id   = e.id;
        info.path      = e.path;
        info.scale     = e.scale;
        result.push_back(std::move(info));
    }
    return result;
#endif
}

/**
 * @brief ── generate ──────────────────────────────────────────────────────────────────
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: stream_callback(), lock(), get(), policy_fn(), load(), what(), generate_fn(), empty().
 */

llm::InferenceResponse LlamaCppPlugin::generate(const llm::InferenceRequest& request) {
    llm::InferenceResponse response;

    // Stream-callback retry wrapper.
    // Invokes request.stream_callback(token) with up to kMaxRetries attempts
    // for transient exceptions. std::bad_alloc is treated as non-retryable.
    // Each failed transient attempt (except the last) increments
    // stream_retry_count_; a final failure increments error_count_.
    constexpr int kStreamCallbackMaxRetries = 3;
    auto invokeStreamCallback = [&](const std::string& token) {
        for (int attempt = 0; attempt < kStreamCallbackMaxRetries; ++attempt) {
            try {
                request.stream_callback(token);
                return; // success
            } catch (const std::bad_alloc&) {
                ++error_count_;
                return; // non-retryable; abort immediately
            } catch (...) {
                if (attempt < kStreamCallbackMaxRetries - 1) {
                    ++stream_retry_count_; // transient — will retry
                } else {
                    ++error_count_; // all retries exhausted
                }
            }
        }
    };

    // Snapshot state under lock; do not hold lock during (potentially long) inference.
    bool loaded = false;
    size_t context_length = llm::kDefaultContextWindowTokens;
#ifdef THEMIS_LLM_ENABLED
    std::shared_ptr<llm::LlamaWrapper> w;
#endif
    {
        std::lock_guard<std::mutex> lock(mutex_);
        loaded = model_loaded_;
        context_length = context_length_;
#ifdef THEMIS_LLM_ENABLED
        w = wrapper_;
#endif
    }

    // Policy gate: checked before any inference work, after snapshotting state.
    {
        PolicyFn policy_fn;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            policy_fn = policy_fn_;
        }
        if (policy_fn) {
            std::string denial_reason = {};
            if (!policy_fn(request, denial_reason)) {
                ++error_count_;
                llm::InferenceResponse denied;
                denied.success       = false;
                denied.error_message = "Request denied by policy: " + denial_reason;
                denied.trace_id      = request.trace_id;
                denied.span_id       = request.span_id;
                return denied;
            }
        }
    }

    if (!loaded) {
        ++error_count_;
        response.success       = false;
        response.error_message = "LlamaCppPlugin: model not loaded";
        return response;
    }

    if (request.prompt.empty()) {
        ++error_count_;
        response.success = false;
        response.error_message = "Prompt must not be empty";
        response.trace_id = request.trace_id;
        response.span_id = request.span_id;
        return response;
    }
    if (request.max_tokens <= 0 ||
        static_cast<size_t>(request.max_tokens) > context_length) {
        ++error_count_;
        response.success = false;
        response.error_message =
            "max_tokens must be within the configured context window";
        response.trace_id = request.trace_id;
        response.span_id = request.span_id;
        return response;
    }
    if (!std::isfinite(request.temperature) ||
        request.temperature < 0.0f || request.temperature > 2.0f ||
        !std::isfinite(request.top_p) ||
        request.top_p < 0.0f || request.top_p > 1.0f) {
        ++error_count_;
        response.success = false;
        response.error_message = "Invalid sampling parameters";
        response.trace_id = request.trace_id;
        response.span_id = request.span_id;
        return response;
    }

    // Per-request deadline and cancellation checks run before model execution.
    if (request.isDeadlineExceeded()) {
        ++error_count_;
        response.success       = false;
        response.error_message = "Request deadline exceeded";
        response.trace_id      = request.trace_id;
        response.span_id       = request.span_id;
        return response;
    }
    if (request.isCancellationRequested()) {
        ++error_count_;
        response.success       = false;
        response.error_message = "Request cancelled";
        response.trace_id      = request.trace_id;
        response.span_id       = request.span_id;
        return response;
    }

#ifdef THEMIS_LLM_ENABLED
    if (w) {
        ++inference_count_;
        try {
            response = w->generate(request);
        } catch (const std::exception& e) {
            ++error_count_;
            response.success       = false;
            response.error_message = e.what();
            response.trace_id      = request.trace_id;
            response.span_id       = request.span_id;
        }
        return response;
    }
#endif

    GenerateFn generate_fn;
    std::string bridged_model_id = {};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        generate_fn = generate_fn_;
        bridged_model_id = model_id_;
    }
    if (generate_fn) {
        try {
            auto safe_request = request;
            bool callback_invoked = false;
            if (safe_request.stream_callback) {
                auto caller_callback = safe_request.stream_callback;
                safe_request.stream_callback =
                    [caller_callback = std::move(caller_callback),
                     &callback_invoked](const std::string& token) mutable {
                        callback_invoked = true;
                        caller_callback(token);
                    };
            }

            auto bridged = generate_fn(safe_request);
            if (request.isCancellationRequested() || request.isDeadlineExceeded()) {
                ++error_count_;
                response.success = false;
                response.error_message = request.isCancellationRequested()
                    ? "Request cancelled"
                    : "Request deadline exceeded";
                response.trace_id = request.trace_id;
                response.span_id = request.span_id;
                return response;
            }
            // `model_id` is the identifier the caller sees on the response;
            // `model_used` tracks which physical model actually produced the
            // tokens (useful when a router may forward to a different backend).
            // Both are set to the same local `model_id_` when the bridge does
            // not populate them, so that callers always get a non-empty value
            // in both fields.
            if (!bridged.model_id.empty()) {
                bridged.model_used = bridged.model_id;
            } else if (bridged.model_used.empty()) {
                bridged.model_id = bridged_model_id;
                bridged.model_used = bridged_model_id;
            }
            if (bridged.trace_id.empty()) {
                bridged.trace_id = request.trace_id;
            }
            if (bridged.span_id.empty()) {
                bridged.span_id = request.span_id;
            }
            if (bridged.success &&
                safe_request.stream_callback &&
                !callback_invoked &&
                !bridged.text.empty()) {
                safe_request.stream_callback(bridged.text);
            }
            ++inference_count_;
            return bridged;
        } catch (const std::exception& e) {
            ++error_count_;
            response.success = false;
            response.error_message = std::string("LlamaCppPlugin generate bridge failed: ") + e.what();
            response.trace_id = request.trace_id;
            response.span_id = request.span_id;
            return response;
        } catch (...) {
            ++error_count_;
            response.success = false;
            response.error_message = "LlamaCppPlugin generate bridge failed";
            response.trace_id = request.trace_id;
            response.span_id = request.span_id;
            return response;
        }
    }

    // Production no-model path: fail closed when the backend is unavailable.
    // This is the explicit error path for callers that did not load a model
    // or compiled without `THEMIS_LLM_ENABLED`.
#ifdef THEMIS_LLAMA_CPP_STUB_MODE
    // Test-only override: preserve the echo behavior for focused unit tests.
    {
        ++inference_count_;

        std::string text = {};
        if (!request.tools.empty()) {
            const auto& first_tool = request.tools.front();
            nlohmann::json tool_call_json = {
                {"name", first_tool.name},
                {"arguments", first_tool.parameters.contains("properties")
                    ? nlohmann::json::object()
                    : nlohmann::json::object()}
            };
            text = tool_call_json.dump();
            auto parsed = llm::JsonSchemaConverter::parseToolCall(text);
            if (parsed.has_value()) {
                response.tool_calls.push_back(std::move(parsed.value()));
            }
        } else {
            text = "[stub:" + request.prompt.substr(0, 40) + "]";
        }

        if (request.stream_callback) {
            invokeStreamCallback(text);
        }
        response.text             = text;
        response.success          = true;
        response.tokens_generated = static_cast<int>(text.size() / 4 + 1);
        response.trace_id         = request.trace_id;
        response.span_id          = request.span_id;
        return response;
    }
#endif
    ++error_count_;
    response.success       = false;
    response.error_message = "Model not loaded — call loadModel() before generate()";
    response.trace_id      = request.trace_id;
    response.span_id       = request.span_id;
    return response;
}

/**
 * @brief Generate RAG.
 * @param[in] rag_context Input parameter.
 * @param[in] request Input parameter.
 * @return Return value.
 * @details Calls: lock(), reserve(), size(), push_back(), std::move(), is_object(), find(), end().
 */
llm::InferenceResponse LlamaCppPlugin::generateRAG(
        const llm::RAGContext& rag_context,
        const llm::InferenceRequest& request) {
    // Snapshot shared state under the mutex to eliminate data races on
    // model_loaded_ and context_length_ that may be concurrently written
    // by loadModel() / unloadModel().
    bool   snap_model_loaded = {};
    size_t snap_context_length = {};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snap_model_loaded   = model_loaded_;
        snap_context_length = context_length_;
    }

    // Early-out if model is not loaded (mirrors generate() behaviour).
    if (!snap_model_loaded) {
        llm::InferenceResponse err;
        err.success       = false;
        err.error_message = "Model not loaded — call loadModel() before generateRAG()";
        err.trace_id      = request.trace_id;
        err.span_id       = request.span_id;
        ++error_count_;
        return err;
    }

    const auto augmented = llm::prepareRAGRequest(rag_context, request, snap_context_length);
    auto response = generate(augmented);
    response.metadata["rag_enabled"] = true;
    response.metadata["num_documents"] = rag_context.documents.size();
    response.metadata["rag_documents_used"] = augmented.metadata["rag_documents_used"];
    response.metadata["rag_context_truncated"] = augmented.metadata["rag_context_truncated"];
    response.metadata["rag_blocked_documents"] = augmented.metadata["rag_blocked_documents"];
    return response;
}

/**
 * @brief ── embed ─────────────────────────────────────────────────────────────────────
 * @param[in] text Input parameter.
 * @return Return value.
 * @details Calls: lock(), embed_fn_(), empty().
 */

std::vector<float> LlamaCppPlugin::embed(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    return embedLocked(text);
}

llm::IdentifiedEmbedding LlamaCppPlugin::embedIdentified(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef THEMIS_LLM_ENABLED
    if (text.empty() || !model_loaded_ || !wrapper_) {
        throw std::runtime_error("Identifiable model embedding backend is unavailable");
    }
    return wrapper_->embedIdentified(text);
#else
    (void)text;
    throw std::runtime_error("Identifiable model embedding backend is unavailable");
#endif
}

std::vector<float> LlamaCppPlugin::embedLocked(const std::string& text) {
    if (!model_loaded_) {
        throw std::runtime_error("No model loaded for embedding");
    }

    std::vector<float> result;
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        result = wrapper_->embed(text);
    } else
#endif
    if (embed_fn_) {
        result = embed_fn_(text);
    } else {
        throw std::runtime_error("No embedding backend available");
    }

    bool nonzero = false;
    for (const float value : result) {
        if (!llm::detail::embeddingFinite(value)) {
            throw std::runtime_error("Embedding backend returned non-finite values");
        }
        nonzero = nonzero || value != 0.0f;
    }
    if (!nonzero) {
        throw std::runtime_error("Embedding backend returned an empty or zero vector");
    }
    return result;
}

/**
 * @brief ── setEmbedFn ────────────────────────────────────────────────────────────────
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */

void LlamaCppPlugin::setEmbedFn(EmbedFn fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    embed_fn_ = std::move(fn);
}

/**
 * @brief Set Generate Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void LlamaCppPlugin::setGenerateFn(GenerateFn fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    generate_fn_ = std::move(fn);
}

/**
 * @brief Set Policy Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void LlamaCppPlugin::setPolicyFn(PolicyFn fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    policy_fn_ = std::move(fn);
}

// ── capabilities / stats ──────────────────────────────────────────────────────

llm::LLMCapabilities LlamaCppPlugin::getCapabilities() const {
    llm::LLMCapabilities cap;
    cap.supports_instruct     = true;
    cap.supports_chat         = true;
    cap.supports_completion   = true;
    cap.supports_streaming    = true;
    cap.supports_batching     = true;
    cap.supports_lora         = true;
    cap.supports_embeddings   = true;
    cap.supports_rag          = true;
    cap.supports_function_call = true;
    cap.plugin_version        = "2.1.0";
    std::lock_guard<std::mutex> lock(mutex_);
    cap.gpu_accelerated = gpu_accelerated_;
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        cap.gpu_accelerated = wrapper_->getCapabilities().gpu_accelerated;
    }
#endif
    return cap;
}

std::optional<llm::InferenceMemoryEstimate> LlamaCppPlugin::estimatePeakInferenceVram(
    const llm::InferenceRequest& request,
    llm::InferenceWorkload workload) const {
#ifdef THEMIS_LLM_ENABLED
    std::lock_guard<std::mutex> lock(mutex_);
    if (wrapper_) {
        return wrapper_->estimatePeakInferenceVram(request, workload);
    }
#else
    (void)request;
    (void)workload;
#endif
    return std::nullopt;
}

json LlamaCppPlugin::getMemoryStats() const {
    json stats = {{"plugin", "llama_cpp"}};
    std::lock_guard<std::mutex> lock(mutex_);
    stats["model_loaded"] = model_loaded_;
    stats["model_id"] = model_id_;
#ifdef THEMIS_LLM_ENABLED
    if (wrapper_) {
        stats["lora_count"] = wrapper_->listLoRAs().size();
        auto info = wrapper_->getModelInfo();
        if (info.has_value()) {
            stats["model_vram_required_mb"] = info->vram_required_mb;
            stats["model_ram_required_mb"] = info->ram_required_mb;
            if (info->metadata.contains("runtime_gpu_offload_requested")) {
                stats["runtime_gpu_offload_requested"] = info->metadata["runtime_gpu_offload_requested"];
            }
            if (info->metadata.contains("runtime_gpu_offload_effective")) {
                stats["runtime_gpu_offload_effective"] = info->metadata["runtime_gpu_offload_effective"];
            }
            if (info->metadata.contains("runtime_llama_assigned_cpu_tensors")) {
                stats["runtime_llama_assigned_cpu_tensors"] = info->metadata["runtime_llama_assigned_cpu_tensors"];
            }
            if (info->metadata.contains("runtime_llama_assigned_non_cpu_tensors")) {
                stats["runtime_llama_assigned_non_cpu_tensors"] = info->metadata["runtime_llama_assigned_non_cpu_tensors"];
            }
            if (info->metadata.contains("runtime_llama_backend_cpu_only_hint")) {
                stats["runtime_llama_backend_cpu_only_hint"] = info->metadata["runtime_llama_backend_cpu_only_hint"];
            }
        }
    } else {
        stats["lora_count"] = loras_.size();
    }
#else
    stats["lora_count"] = loras_.size();
#endif

    return stats;
}

json LlamaCppPlugin::getPerformanceStats() const {
    return {
        {"plugin",              "llama_cpp"},
        {"inference_count",     inference_count_.load()},
        {"error_count",         error_count_.load()},
        {"stream_retry_count",  stream_retry_count_.load()}
    };
}

/**
 * @brief ── LoRA import/export ────────────────────────────────────────────────────────
 * @param[in] lora_id Identifier of the lora.
 * @return Return value.
 * @details Calls: lock(), else().
 */

std::vector<uint8_t> LlamaCppPlugin::exportLoRA(const std::string& lora_id) {
#ifdef THEMIS_LLM_ENABLED
    std::lock_guard<std::mutex> lock(mutex_);
    if (wrapper_) {
        return wrapper_->exportLoRA(lora_id);
    }
#else
    (void)lora_id;
#endif
    return {};
}

/**
 * @brief Import Lo RA.
 * @param[in] lora_id Identifier of the lora.
 * @param[in] data Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), lock(), else().
 */
bool LlamaCppPlugin::importLoRA(const std::string& lora_id,
                                 const std::vector<uint8_t>& data) {
    // SECURITY: Validate GGUF magic bytes and size bound before processing.
    // GGUF magic: 0x47 0x47 0x55 0x46 ('G','G','U','F')
    constexpr size_t kMinLoRASize = 8;
    constexpr size_t kMaxLoRASize = size_t{2} * 1024 * 1024 * 1024; // 2 GB

    if (data.size() < kMinLoRASize) {
        return false; // Too small — cannot contain a valid header
    }
    if (data.size() > kMaxLoRASize) {
        return false; // Size bound — prevent heap exhaustion
    }
    // Magic bytes check: GGUF signature
    if (data[0] != 0x47 || data[1] != 0x47 || data[2] != 0x55 || data[3] != 0x46) {
        return false; // Invalid GGUF magic
    }

#ifdef THEMIS_LLM_ENABLED
    std::lock_guard<std::mutex> lock(mutex_);
    if (wrapper_) {
      return wrapper_->importLoRA(lora_id, data);
    }
#else
    (void)lora_id;
#endif
#ifdef THEMIS_LLAMA_CPP_STUB_MODE
    // Stub mode: validation passed, no real adapter to load.
    return true;
#else
    return false;
#endif
}

/**
 * @brief ── computeFileDigest ─────────────────────────────────────────────────────────
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: f(), read(), gcount(), std::setw(), std::setfill(), str().
 */

std::string LlamaCppPlugin::computeFileDigest(const std::string& path) {
    // NOTE: This implementation uses FNV-64 as a CI-safe placeholder for
    // SHA-256.  Production deployments should replace this with OpenSSL
    // EVP_DigestFinal (or libcrypto equivalent) once the dependency is
    // available.  The FNV-64 output is sufficient for correctness testing of
    // the opt-in integrity gate in loadModel().
    std::ifstream f(path, std::ios::binary);
    if (!f) {
      return "";
    }
    constexpr uint64_t kFnvPrime = 0x00000100000001B3ULL;
    uint64_t hash = 0xcbf29ce484222325ULL;
    char buf[4096];
    while (f.read(buf, sizeof(buf)) || f.gcount() > 0) {
        for (std::streamsize i = 0; i < f.gcount(); ++i) {
            hash ^= static_cast<uint8_t>(buf[i]);
            hash *= kFnvPrime;
        }
    }
    std::ostringstream oss = {};
    oss << std::hex << std::setw(16) << std::setfill('0') << hash;
    return oss.str();
}

/**
 * @brief ── generateDraftTokens ────────────────────────────────────────────────────────
 * @param[in] request Input parameter.
 * @param[in] k Input parameter.
 * @param[in] vocab_size_hint Input parameter.
 * @return Return value.
 * @details Calls: lock(), std::min(), spdlog::warn(), push_back(), logits(), std::move(), empty(), size().
 */

llm::ILLMPlugin::DraftTokensResult LlamaCppPlugin::generateDraftTokens(
        const llm::InferenceRequest& request,
        size_t                       k,
        size_t                       vocab_size_hint) {
    std::lock_guard<std::mutex> lock(mutex_);

    // Fast-path: k=0 is a valid (no-op) call; return empty result immediately.
    if (k == 0) {
        llm::ILLMPlugin::DraftTokensResult empty;
        empty.vocab_size = (vocab_size_hint > 0)
                               ? std::min(vocab_size_hint, kMaxDraftFallbackVocabSize)
                               : kDefaultDraftFallbackVocabSize;
        return empty;
    }

    llm::ILLMPlugin::DraftTokensResult result;
    const size_t requested_vocab_size =
        (vocab_size_hint > 0) ? vocab_size_hint : kDefaultDraftFallbackVocabSize;
    result.vocab_size = std::min(requested_vocab_size, kMaxDraftFallbackVocabSize);
    if (result.vocab_size != requested_vocab_size) {
        spdlog::warn(
            "LlamaCppPlugin::generateDraftTokens capped vocab_size_hint={} to {} for fallback safety",
            requested_vocab_size, result.vocab_size);
    }
    
#ifdef THEMIS_LLM_ENABLED
    if (!wrapper_) {
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
        throw std::runtime_error(
            "LlamaCppPlugin draft-token backend is unavailable");
#endif
    } else {
    // Phase 2: Real draft-logit pipeline using llama.cpp
    try {
        llm::InferenceRequest draft_req = request;
        draft_req.max_tokens = static_cast<int>(k);
        draft_req.stream_callback = nullptr;

        const auto real_result = wrapper_->generateDraftTokens(
            draft_req,
            k,
            vocab_size_hint > 0 ? vocab_size_hint : result.vocab_size);

        if (!real_result.tokens.empty() &&
            real_result.tokens.size() == real_result.logits.size() &&
            real_result.vocab_size > 0) {
            return real_result;
        }

        spdlog::warn("LlamaCppPlugin::generateDraftTokens got invalid real result, using fallback");
    } catch (const std::exception& e) {
        spdlog::warn("LlamaCppPlugin::generateDraftTokens failed: {}", e.what());
    }
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
        throw std::runtime_error(
            "LlamaCppPlugin draft-token backend returned an invalid result");
#endif
    }
#else
#ifndef THEMIS_LLAMA_CPP_STUB_MODE
    throw std::runtime_error(
        "LlamaCppPlugin draft-token backend is unavailable without THEMIS_LLM_ENABLED");
#endif
#endif

#ifdef THEMIS_LLAMA_CPP_STUB_MODE
    constexpr float kPeak = 5.0f;
    constexpr float kBaseline = -5.0f;
    for (size_t i = 0; i < k; ++i) {
        const int token_id = (i + 1) % static_cast<int>(result.vocab_size);
        result.tokens.push_back(token_id);
        std::vector<float> logits(result.vocab_size, kBaseline);
        logits[token_id] = kPeak;
        result.logits.push_back(std::move(logits));
    }
#endif
    return result;
}

/**
 * @brief Compute Target Logits For Tokens.
 * @param[in] request Input parameter.
 * @param[in] draft_token_ids Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), else().
 */
std::vector<std::vector<float>> LlamaCppPlugin::computeTargetLogitsForTokens(
    const llm::InferenceRequest& request,
    const std::vector<int>& draft_token_ids
) {
    std::lock_guard<std::mutex> lock(mutex_);

#ifdef THEMIS_LLM_ENABLED
    if (!wrapper_) {
        throw std::runtime_error(
            "LlamaCppPlugin target-logit bridge requires a loaded llama wrapper");
    }
    return wrapper_->computeTargetLogitsForTokens(request, draft_token_ids);
#else
    (void)request;
    (void)draft_token_ids;
    throw std::runtime_error(
        "LlamaCppPlugin target-logit bridge unavailable without THEMIS_LLM_ENABLED");
#endif
}

// ── generateStream ────────────────────────────────────────────────────────────

llm::InferenceResponse LlamaCppPlugin::generateStream(
        llm::InferenceRequest request,
        std::function<void(const std::string& token)> token_callback) {
    // Inject the caller-supplied callback and delegate to generate(), which
    // already dispatches stream_callback when it is set.
    request.stream_callback = std::move(token_callback);
    return generate(request);
}

/**
 * @brief ── generateBatch ─────────────────────────────────────────────────────────────
 * @param[in] requests Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), push_back(), generate().
 */

std::vector<llm::InferenceResponse> LlamaCppPlugin::generateBatch(
        const std::vector<llm::InferenceRequest>& requests) {
    std::vector<llm::InferenceResponse> results = {};

    results.reserve(requests.size());
    for (const auto& req : requests) {
        results.push_back(generate(req));
    }
    return results;
}

} // namespace llamacpp
} // namespace themis

// ── dynamic-loading entry points ──────────────────────────────────────────────

#if !defined(THEMIS_TEST_BUILD) && defined(THEMIS_PLUGIN_EXPORTS)
// RAII note: C-linkage ABI requires a raw pointer return. Ownership is fully
// transferred to the caller. The caller MUST invoke themis_llm_destroy() to
// release the object; failing to do so will leak memory. Do NOT delete the
// pointer via any other mechanism — always use the paired destroy function.
extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis llm create.
 * @return Pointer to the result.
 * @details Calls: themis::llamacpp::LlamaCppPlugin().
 */
themis::llm::ILLMPlugin* themis_llm_create() {
    return new themis::llamacpp::LlamaCppPlugin();
}

extern "C" THEMIS_PLUGIN_EXPORT
/**
 * @brief Themis llm destroy.
 * @param[in,out] p Input/output parameter.
 * @details Implements themis_llm_destroy without additional internal calls.
 */
void themis_llm_destroy(themis::llm::ILLMPlugin* p) {
    delete p;
}
#endif
