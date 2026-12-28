#pragma once

#include "llm/inference_placement_planner.h"
#include "llm/model_lease.h"
#include "llm/multi_token_backend.h"

/**
 * @file llm_plugin_interface.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.9.0-beta
 * @note Maturity: PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
*
 * @note **Plugin Interface**: Abstract interface for plugin system.
 *       No .cpp implementation needed. Implementations provided by plugins.
 */

#include "llm/json_schema_converter.h"
#include "plugins/plugin_interface.h"

#include <cstdint>
#include <chrono>
#include <functional>
#include <memory>
#include <atomic>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace themis {
namespace llm {

using json = nlohmann::json;

/// @brief Indicates a managed inference request was rejected by shared admission control.
/// @note Callers must not transparently queue or retry rejected requests.
class InferenceAdmissionRejected : public std::runtime_error {
public:
    explicit InferenceAdmissionRejected(
        const std::string& reason = "LLM inference capacity is full")
        : std::runtime_error(reason) {}
};

struct LLMCapabilities {
    // Model capabilities
    bool supports_instruct = false;      // Instruction-tuned models
    bool supports_chat = false;          // Chat/conversation models
    bool supports_completion = false;    // Text completion
    
    // Advanced features
    bool supports_lora = false;          // LoRA adapter support
    bool supports_quantization = false;  // Model quantization (Q4, Q8, etc.)
    bool supports_streaming = false;     // Token streaming
    bool supports_batching = false;      // Batch inference
    
    // Hardware acceleration
    bool gpu_accelerated = false;
    bool supports_cuda = false;
    bool supports_rocm = false;
    bool supports_metal = false;
    bool supports_vulkan = false;
    
    // Memory management
    bool supports_unified_memory = false;  // CUDA unified memory
    bool supports_zero_copy = false;       // Zero-copy from vector DB
    
    // Distributed features (for sharding architecture)
    bool supports_model_sharding = false;  // Model parallelism
    bool supports_pipeline_parallel = false;
    bool supports_tensor_parallel = false;

    // Multi-modal capabilities
    bool supports_multimodal = false;      // Image + text input (vision-language models)

    // Embedding / RAG / function-call support
    bool supports_embeddings = false;      // Text embedding (dense vector output)
    bool supports_rag = false;             // Retrieval-Augmented Generation
    bool supports_function_call = false;   // Structured function / tool calling

    // Plugin metadata
    std::string plugin_version;            // Semantic version of this plugin
};

/**
 * @brief An embedding and the immutable identity of its producing model and algorithm.
 * @note Vectors with differing identities or dimensions must not share an index.
 */
struct IdentifiedEmbedding {
    std::vector<float> embedding;
    std::string model_id;
};

struct ModelInfo {
    /**
     * @brief Model Info.
     * @return Return value.
     */
    virtual ~ModelInfo() = default;

    ModelInfo(ModelInfo&&) noexcept = default;

    ModelInfo& operator=(ModelInfo&&) noexcept = default;

    ModelInfo(const ModelInfo&) = default;
    ModelInfo& operator=(const ModelInfo&) = default;
    ModelInfo() = default;

    std::string name;              // e.g., "mistral-7b-instruct"
    std::string path;              // Path to model file
    std::string format;            // e.g., "gguf", "safetensors"
    std::string architecture;      // e.g., "llama", "mistral", "gpt"
    std::string model_id;          // Logical id
    bool is_loaded = false;        // Load state
    size_t size_bytes = 0;
    std::string quantization;      // e.g., q4_0
    std::string loaded_at;         // Timestamp string
    
    size_t parameter_count = 0;    // Model size (e.g., 7B, 13B)
    size_t context_length = 0;     // Max context tokens
    size_t vocab_size = 0;
    
    size_t vram_required_mb = 0;   // Estimated VRAM usage
    size_t ram_required_mb = 0;    // RAM for CPU offload
    
    json metadata;                 // Additional model metadata
};

struct LoRAInfo {
    /**
     * @brief Lo RAInfo.
     * @return Return value.
     */
    virtual ~LoRAInfo() = default;

    LoRAInfo(LoRAInfo&&) noexcept = default;

    LoRAInfo& operator=(LoRAInfo&&) noexcept = default;

    LoRAInfo(const LoRAInfo&) = default;
    LoRAInfo& operator=(const LoRAInfo&) = default;
    LoRAInfo() = default;

    std::string id;                // Unique identifier
    std::string name;              // Human-readable name
    std::string path;              // Path to LoRA weights
    std::string base_model;        // Compatible base model
    std::string lora_id;           // Alias
    std::string adapter_id;        // Test-facing adapter id (alias of id)
    std::string base_model_id;     // Test-facing base model id (alias of base_model)
    bool is_loaded = false;
    
    size_t size_bytes = 0;
    float scale = 1.0f;            // LoRA scaling factor
    
    json metadata;                 // Domain, version, etc.
};

struct InferenceRequest {
    std::string prompt;
    std::string model_id = "default";
    std::string request_id;      // Optional request identifier for tracing

    // OpenTelemetry distributed tracing context (W3C Trace Context format).
    // Populated by the caller when the request originates from a traced parent
    // span.  If non-empty, the inference engine propagates these values into
    // the response so downstream systems can correlate spans.
    // Format: lowercase hex — trace_id is 32 hex chars (128-bit),
    //                         span_id  is 16 hex chars (64-bit).
    std::string trace_id;        ///< W3C traceparent trace-id (128-bit hex, 32 chars)
    std::string span_id;         ///< W3C traceparent parent-id (64-bit hex, 16 chars)
    /// Absolute cooperative deadline; plugins check it before starting inference.
    std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::time_point::max();
    
    // Generation parameters
    int max_tokens = 512;
    float temperature = 0.7f;
    float top_p = 0.9f;
    int top_k = 40;
    float repetition_penalty = 1.1f;
    
    // Optional system prompt
    std::optional<std::string> system_prompt;
    
    // LoRA adapter to use (if any)
    std::optional<std::string> lora_adapter_id;
    
    // Grammar-constrained generation (Phase 3.2)
    std::optional<std::string> grammar_type;      // Built-in grammar: "json", "xml", "csv", "react_agent"
    std::optional<std::string> grammar_ebnf;      // Custom EBNF grammar text

    // JSON schema binding for structured output (Issue #1922)
    // When set, the output is constrained to produce valid JSON matching this schema.
    // Converted to grammar_ebnf via JsonSchemaConverter::schemaToEbnf() before inference.
    std::optional<json> json_schema;

    // Tool / function calling (Issue #1922)
    // When non-empty, the model is constrained to produce a tool call JSON:
    //   {"name": "<tool>", "arguments": {<args>}}
    // The tool call is parsed from response.text and stored in response.tool_calls.
    std::vector<ToolDefinition> tools;

    // Streaming callback
    std::function<void(const std::string& token)> stream_callback;
    
    // Stop sequences
    std::vector<std::string> stop_sequences;

    // Multi-modal image inputs (vision-language models).
    // When non-empty the inference engine encodes each image and injects the
    // resulting embeddings into the LLM context alongside the text prompt.
    // Requires the loaded model to have vision support (LLMCapabilities::supports_multimodal).
    std::vector<std::string> image_paths;   ///< Paths to image files (JPEG, PNG, …)
    
    // Metadata for tracking
    json metadata;

    /// Optional fail-closed portfolio selection contract.
    std::optional<ModelSelectionProfile> selection_profile;
    std::optional<ModelHostInventory> selection_host_inventory;
    /// Server-authorized runtime identity. Callers do not own this value.
    std::string runtime_slot_id;
    /// Exact plan authorized for this execution request, including Phase 2 data
    /// when supplied by a placement-aware runtime.
    std::optional<InferencePlacementPlan> placement_plan;
    
    // F2-3: Tenant identifier used for cache isolation.  Without this, two
    // tenants with identical prompts share a single cache entry, leaking
    // inference results across tenant boundaries.
    std::string tenant_id;

    // Per-request cancellation token. The caller creates a shared atomic<bool>
    // initialised to false; consumers may inspect it but must not mutate it.
    // The inference path checks this flag before starting (and, where the
    // underlying engine supports it, during) generation. When set to true,
    // generate() returns an error response with success=false and
    // error_message="Request cancelled".
    // When nullptr (the default) no cancellation is active.
    std::shared_ptr<const std::atomic<bool>> cancellation_token;
    /// Additional independently owned request cancellation signals.
    std::vector<std::shared_ptr<const std::atomic<bool>>> additional_cancellation_tokens;

    /**
     * @brief Check whether the caller has requested cancellation.
     * @return True when any configured cancellation signal is set.
     */
    [[nodiscard]] bool isCancellationRequested() const noexcept {
        if (cancellation_token &&
            cancellation_token->load(std::memory_order_acquire)) {
            return true;
        }
        for (const auto& token : additional_cancellation_tokens) {
            if (token && token->load(std::memory_order_acquire)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Check whether the cooperative inference deadline has elapsed.
     * @return True when the current steady-clock time is at or beyond deadline.
     */
    [[nodiscard]] bool isDeadlineExceeded() const noexcept {
        return std::chrono::steady_clock::now() >= deadline;
    }
};

struct InferenceResponse {
    /**
     * @brief Inference Response.
     * @return Return value.
     */
    virtual ~InferenceResponse() = default;

    InferenceResponse(InferenceResponse&&) noexcept = default;

    InferenceResponse& operator=(InferenceResponse&&) noexcept = default;

    InferenceResponse(const InferenceResponse&) = default;
    InferenceResponse& operator=(const InferenceResponse&) = default;
    InferenceResponse() = default;

    std::string request_id;      // Mirrors request id if provided
    std::string text;              // Generated text
    std::string model_id;          // Model identifier used
    bool cache_hit = false;        // Whether response came from cache

    // OpenTelemetry trace context propagated from the originating request.
    // The inference engine copies trace_id/span_id from InferenceRequest so
    // callers and observability pipelines can correlate the response to its
    // parent trace without accessing the original request object.
    std::string trace_id;        ///< W3C traceparent trace-id (echoed from request)
    std::string span_id;         ///< W3C traceparent parent-id (echoed from request)
    
    // Statistics
    int tokens_generated = 0;
    int tokens_prompt = 0;
    float inference_time_ms = 0.0f;
    float tokens_per_second = 0.0f;
    int64_t latency_ms = 0;        // Wall-clock latency in milliseconds
    
    // Model information
    std::string model_used;
    std::optional<std::string> lora_used;

    // Tool calls parsed from model output (Issue #1922).
    // Populated when InferenceRequest::tools is non-empty and the model
    // produces a valid tool call JSON object.
    std::vector<ToolCall> tool_calls;
    
    // Quality metrics (if available)
    std::optional<float> perplexity;
    std::vector<float> logprobs;   // Log probabilities per token
    
    json metadata;

    /// Present only when this response completed through a multi-token path.
    std::optional<MultiTokenOutcome> multi_token_outcome;

    // Status
    bool success = false;          // true when inference completed without error
    std::string error_message;     // Non-empty on failure

    /// Exact selection/execution plan propagated to response adapters.
    std::optional<InferencePlacementPlan> placement_plan;
    std::string fallback_reason;
};

struct RAGContext {
    /**
     * @brief RAGContext.
     * @return Return value.
     */
    virtual ~RAGContext() = default;

    RAGContext(RAGContext&&) noexcept = default;

    RAGContext& operator=(RAGContext&&) noexcept = default;

    RAGContext(const RAGContext&) = default;
    RAGContext& operator=(const RAGContext&) = default;
    RAGContext() = default;

    std::string query;             // User query
    std::string collection_name;
    int top_k = 0;
    
    // Retrieved documents/chunks
    struct Document {
        std::string content;
        std::string source;        // Document identifier
        float relevance_score = 0.0f;
        json metadata;
    };
    std::vector<Document> documents;
    
    // Context assembly parameters
    // NOTE: set from ModelInfo::context_length — do NOT hardcode.
    // Backend token-budget setting; managed entry points additionally impose
    // a conservative byte cap on the actual RAG context. Bytes are not tokens.
    int max_context_tokens = 0;    // 0 → falls back to kDefaultContextWindowTokens
    std::string context_template;  // How to format context

    // Response-budget reservation (tokens kept for the model answer).
    // The actual reservation is max(response_budget_tokens, 20 % of the window).
    int response_budget_tokens = 512;
};

/**
 * @brief Conservative peak incremental VRAM reservation reported by a backend.
 * @param device_id Stable identifier shared by plugins using the same physical device.
 * @param peak_incremental_vram_bytes Per-operation upper bound; must be positive.
 * @param device_vram_budget_bytes Configured transient inference headroom; must be positive.
 * @note The budget excludes resident model and adapter memory and is not a
 *       measurement of all device users.
 */
struct InferenceMemoryEstimate {
    std::string device_id;
    size_t peak_incremental_vram_bytes = 0;
    size_t device_vram_budget_bytes = 0;
};

/**
 * @brief Kind of backend work covered by an inference-memory estimate.
 * @note Backends may use the workload to return different conservative bounds.
 */
enum class InferenceWorkload {
    Generation,
    RagGeneration,
    Embedding,
    DraftGeneration,
    TargetVerification
};

class ILLMPlugin {
public:
    /**
     * @brief ILLMPlugin.
     * @return Return value.
     */
    virtual ~ILLMPlugin() = default;

    ILLMPlugin(ILLMPlugin&&) noexcept = default;

    ILLMPlugin& operator=(ILLMPlugin&&) noexcept = default;

    ILLMPlugin(const ILLMPlugin&) = delete;
    ILLMPlugin& operator=(const ILLMPlugin&) = delete;

protected:
    ILLMPlugin() = default;

public:

    // ═══════════════════════════════════════════════════════════
    // Model Management
    // ═══════════════════════════════════════════════════════════

    [[nodiscard]] virtual bool loadModel(
        const std::string& model_path,
        const json& config = {}
    ) = 0; ///< `config["placement_request"]` is the only authorized load input.
    
    /**
     * @brief Unload Model.
     */
    virtual void unloadModel() = 0;
    
    [[nodiscard]] virtual std::optional<ModelInfo> getModelInfo() const = 0;
    
    [[nodiscard]] virtual bool isModelLoaded() const = 0;
    
    // ═══════════════════════════════════════════════════════════
    // LoRA Management
    // ═══════════════════════════════════════════════════════════
    
    [[nodiscard]] virtual bool loadLoRA(
        const std::string& lora_id,
        const std::string& lora_path,
        float scale = 1.0f
    ) = 0;
    
    [[nodiscard]] virtual bool unloadLoRA(const std::string& lora_id) = 0;
    
    [[nodiscard]] virtual std::vector<LoRAInfo> listLoRAs() const = 0;
    
    // ═══════════════════════════════════════════════════════════
    // Inference
    // ═══════════════════════════════════════════════════════════

    [[nodiscard]] virtual InferenceResponse generate(const InferenceRequest& request) = 0;
    
    [[nodiscard]] virtual InferenceResponse generateRAG(
        const RAGContext& rag_context,
        const InferenceRequest& request
    ) = 0;
    
    [[nodiscard]] virtual std::vector<float> embed(const std::string& text) = 0;

    /**
     * @brief Report a conservative peak incremental VRAM upper bound for one operation.
     * @param request Effective inference request; embedding callers set prompt to the text.
     * @param workload Operation whose transient device memory must be reserved.
     * @return Device identity, request peak reservation, and configured inference headroom;
     *         nullopt means the backend cannot safely estimate the operation.
     * @note GPU-backed dispatch fails closed when this estimate is unavailable or invalid.
     *       The budget excludes resident model/adapter memory.
     */
    [[nodiscard]] virtual std::optional<InferenceMemoryEstimate>
    estimatePeakInferenceVram(const InferenceRequest& request,
                              InferenceWorkload workload) const {
        (void)request;
        (void)workload;
        return std::nullopt;
    }

    /**
     * @brief Dispatch generation through shared process/model/VRAM admission.
     * @param request Request forwarded unchanged to generate().
     * @return Backend response.
     * @throws InferenceAdmissionRejected when shared count or GPU-memory capacity is full,
     *         or a GPU backend cannot provide a valid estimate.
     */
    [[nodiscard]] InferenceResponse managedGenerate(const InferenceRequest& request);

    /**
     * @brief Dispatch RAG generation through shared process/model/VRAM admission.
     * @param rag_context Retrieved context forwarded unchanged to generateRAG().
     * @param request Request forwarded unchanged to generateRAG().
     * @return Backend response.
     * @throws InferenceAdmissionRejected when shared count or GPU-memory capacity is full,
     *         or a GPU backend cannot provide a valid estimate.
     */
    [[nodiscard]] InferenceResponse managedGenerateRAG(
        const RAGContext& rag_context,
        const InferenceRequest& request);

    /**
     * @brief Dispatch embedding through shared process/model/VRAM admission.
     * @param text Input passed unchanged to embed().
     * @return Backend embedding.
     * @throws InferenceAdmissionRejected when shared count or GPU-memory capacity is full,
     *         or a GPU backend cannot provide a valid estimate.
     */
    [[nodiscard]] std::vector<float> managedEmbed(const std::string& text);
    
    // ═══════════════════════════════════════════════════════════
    // Capabilities
    // ═══════════════════════════════════════════════════════════
    
    [[nodiscard]] virtual LLMCapabilities getCapabilities() const = 0;
    
    [[nodiscard]] virtual json getMemoryStats() const = 0;
    
    [[nodiscard]] virtual json getPerformanceStats() const = 0;
    
    // ═══════════════════════════════════════════════════════════
    // Distributed Features (for sharding architecture)
    // ═══════════════════════════════════════════════════════════
    
    [[nodiscard]] virtual std::vector<uint8_t> exportLoRA(const std::string& lora_id) = 0;
    
    [[nodiscard]] virtual bool importLoRA(
        const std::string& lora_id,
        const std::vector<uint8_t>& data
    ) = 0;
};

/**
 * @brief Versioned, source-recompiled tokenizer extension for LLM plugins.
 *
 * This optional interface intentionally does not modify ILLMPlugin's vtable
 * or LLMCapabilities. Implementations must return token IDs from the exact
 * vocabulary currently selected for the registered model; character-count
 * approximations and synthetic IDs are not permitted.
 *
 * @note This is a source-safe extension boundary, not an ABI compatibility
 *       promise. New extension versions must be introduced separately.
 */
class ILLMPluginTokenizerExtensionV1 {
public:
    static constexpr std::uint32_t kExtensionVersion = 1;
    virtual ~ILLMPluginTokenizerExtensionV1() = default;

    /// @return The version implemented by this extension interface.
    [[nodiscard]] virtual std::uint32_t tokenizerExtensionVersion() const noexcept {
        return kExtensionVersion;
    }

    /**
     * @brief Tokenize text with the currently loaded model vocabulary.
     * @param text Exact UTF-8 text to tokenize.
     * @param add_special_tokens Whether tokenizer special tokens are requested.
     * @return Model-vocabulary token IDs in tokenization order.
     * @throws std::runtime_error when the selected model tokenizer is unavailable
     *         or tokenization fails.
     */
    [[nodiscard]] virtual std::vector<int> tokenizeForRequestV1(
        const std::string& text,
        bool add_special_tokens) = 0;
};

class LLMPluginAdapter : public plugins::IThemisPlugin {
public:
    /**
     * @brief LLMPlugin Adapter.
     * @param[in] llm_plugin Input parameter.
     * @return Return value.
     */
    explicit LLMPluginAdapter(std::unique_ptr<ILLMPlugin> llm_plugin)
        : llm_plugin_(std::move(llm_plugin)) {}

    ~LLMPluginAdapter() override = default;

    LLMPluginAdapter(LLMPluginAdapter&&) noexcept = default;

    LLMPluginAdapter& operator=(LLMPluginAdapter&&) noexcept = default;

    LLMPluginAdapter(const LLMPluginAdapter&) = delete;
    LLMPluginAdapter& operator=(const LLMPluginAdapter&) = delete;
    
    // IThemisPlugin interface implementation
    const char* getName() const override { return "LLM Plugin"; }
    const char* getVersion() const override { return "1.0.0"; }
    plugins::PluginType getType() const override { 
        return plugins::PluginType::LLM_BACKEND;
    }
    
    plugins::PluginCapabilities getCapabilities() const override {
        auto llm_caps = llm_plugin_->getCapabilities();
        plugins::PluginCapabilities caps;
        caps.supports_streaming = llm_caps.supports_streaming;
        caps.supports_batching = llm_caps.supports_batching;
        caps.gpu_accelerated = llm_caps.gpu_accelerated;
        caps.thread_safe = true;
        return caps;
    }
    
    bool initialize(const char* config_json) override {
        try {
            json config = json::parse(config_json);
            if (config.contains("model_path")) {
                return llm_plugin_->loadModel(
                    config["model_path"].get<std::string>(),
                    config
                );
            }
            return true;
        } catch (...) {
            return false;
        }
    }
    
    void shutdown() override {
        llm_plugin_->unloadModel();
    }
    
    void* getInstance() override {
        return llm_plugin_.get();
    }
    
    /**
     * @brief Direct access to LLM plugin
     * @return Pointer to the result.
     * @details Calls: get().
     */
    ILLMPlugin* getLLMPlugin() { return llm_plugin_.get(); }
    const ILLMPlugin* getLLMPlugin() const { return llm_plugin_.get(); }
    
private:
    std::unique_ptr<ILLMPlugin> llm_plugin_;
};

} // namespace llm
} // namespace themis

/**
 * @brief Export macro for dynamic loading of LLM plugins.
 *
 * Add this macro once in the .cpp file of your LLM plugin implementation.
 */
#define THEMIS_LLM_PLUGIN()                                                        \
    extern "C" THEMIS_PLUGIN_EXPORT themis::llm::ILLMPlugin* themis_llm_create(); \
    extern "C" THEMIS_PLUGIN_EXPORT void themis_llm_destroy(themis::llm::ILLMPlugin* p);
