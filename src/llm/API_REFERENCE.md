---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Module - API Reference

<!-- Status: audit preview | in-tree managed dispatch uses shared count and configured VRAM bounds; runtime evidence pending -->
<!-- Links: README.md · ARCHITECTURE.md · THREADING.md -->

Version: 1.0 (Phase 6)
Last Updated: 2026-12-01
Module Path: src/llm/ & include/llm/

---

## Core Interfaces

### EmbeddedLLM (Primary Interface)

**Header:** `include/llm/embedded_llm.h`

**Purpose:** Main inference engine providing synchronous, asynchronous, and streaming inference.

#### Lifecycle Methods

```cpp
class EmbeddedLLM {
public:
    /// @brief Initialize the LLM module with default or custom configuration.
    /// @param config Optional configuration; uses environment/file if not provided.
    /// @return Status::kOk on success; error status otherwise.
    Status initialize(const std::optional<LLMConfig>& config = std::nullopt);
    
    /// @brief Gracefully shutdown the module.
    /// - Cancels pending requests
    /// - Unloads all models
    /// - Deallocates GPU memory
    /// - Flushes caches
    Status shutdown();
    
    /// @brief Check if module is initialized.
    bool isInitialized() const;
};
```

#### Model Management Methods

```cpp
/// @brief Load a model from file.
/// @param model_path Path to GGUF model file.
/// @param config Load configuration (GPU fraction, threads, etc.).
/// @return Status::kOk on success.
/// @throws Status::kNotFound if file doesn't exist.
/// @throws Status::kOutOfMemory if insufficient GPU/CPU memory.
Status loadModel(
    const std::string& model_path,
    const LoadConfig& config = LoadConfig{}
);

/// @brief Load model asynchronously.
/// @param model_path Path to GGUF model file.
/// @param config Load configuration.
/// @param callback Invoked when load completes or fails.
/// @return Handle for monitoring load progress.
LoadHandle loadModelAsync(
    const std::string& model_path,
    const LoadConfig& config,
    std::function<void(Status)> callback
);

/// @brief Unload a model, freeing GPU/CPU memory.
/// @param model_name Name/path of model to unload.
/// @return Status::kOk on success.
/// @note Waits for active queries to complete before unloading.
Status unloadModel(const std::string& model_name);

/// @brief Hot-swap to a different model without reloading adapters.
/// @param model_name Name of currently loaded model.
/// @param new_model_path Path to new model.
/// @return Status::kOk on success.
Status switchModel(
    const std::string& model_name,
    const std::string& new_model_path
);

/// @brief List all currently loaded models.
std::vector<ModelInfo> listLoadedModels() const;

/// @brief Get memory usage for a loaded model.
Result<ModelMemoryStats> getModelMemoryStats(
    const std::string& model_name
) const;
```

#### Synchronous Inference

```cpp
/// @brief Execute inference synchronously (blocks until complete).
/// @param prompt Input prompt/query.
/// @param config Inference configuration (timeout, batch size, etc.).
/// @return CompletionResponse with generated text.
/// @throws Status::kDeadlineExceeded if exceeds timeout.
/// @throws Status::kPolicyViolation if prompt violates safety policy.
Result<CompletionResponse> complete(
    const std::string& prompt,
    const CompletionConfig& config = CompletionConfig{}
);

/// @brief Execute inference with structured output (JSON schema).
/// @param prompt Input prompt.
/// @param schema JSON schema for output validation.
/// @param config Inference configuration.
/// @return CompletionResponse with JSON output matching schema.
Result<CompletionResponse> completeWithSchema(
    const std::string& prompt,
    const std::string& json_schema,
    const CompletionConfig& config = CompletionConfig{}
);
```

#### Asynchronous Inference

```cpp
/// @brief Submit inference request asynchronously.
/// @param prompt Input prompt.
/// @param config Inference configuration.
/// @return Handle for polling/cancelling the request.
RequestHandle submit(
    const std::string& prompt,
    const CompletionConfig& config = CompletionConfig{}
);

/// @brief Poll result of asynchronous inference request.
/// @param handle Request handle from submit().
/// @param block_until_ready If true, blocks until ready; else non-blocking.
/// @return Result if ready; nullopt if still executing.
std::optional<Result<CompletionResponse>> poll(
    RequestHandle handle,
    bool block_until_ready = false
);

/// @brief Cancel an in-flight inference request.
/// @param handle Request handle from submit().
/// @return Status::kOk on success.
Status cancel(RequestHandle handle);

/// @brief Wait for request completion with timeout.
/// @param handle Request handle.
/// @param timeout_ms Maximum time to wait in milliseconds.
/// @return Result if completed; error if timeout.
Result<CompletionResponse> wait(
    RequestHandle handle,
    int64_t timeout_ms = 300000
);
```

#### Streaming Inference

```cpp
/// EmbeddedLLM callback APIs declared in include/llm/embedded_llm.h.
std::string generateStreaming(
    const std::string& prompt,
    std::function<void(const std::string&)> callback,
    int max_tokens = 512
);

std::string generateStreamingSSE(
    const std::string& prompt,
    std::function<void(const std::string&)> callback,
    const std::string& request_id = "",
    int max_tokens = 512
);
```

These are synchronous `EmbeddedLLM` methods, not members of a `Completion`
client API. With the Llama backend, generated token text is passed to the
callback during inference; the no-LLM stub invokes it once with its generated
text (and the SSE stub emits a terminal callback event). The server route
`GET /api/v1/llm/stream` calls `generateStreamingSSE`, buffers callback events,
then returns a complete HTTP `string_body` response. It does not provide
incremental network writes. No stream-specific configuration, cancellation,
or backpressure API is declared here.

#### Embedding & RAG

```cpp
/// @brief Generate embedding for text.
/// @param text Input text.
/// @param config Embedding configuration.
/// @return Vector of embeddings.
Result<std::vector<float>> embed(
    const std::string& text,
    const EmbedConfig& config = EmbedConfig{}
);

/// @brief Generate embeddings for batch of texts.
/// @param texts Vector of input texts.
/// @param config Embedding configuration.
/// @return Vector of embedding vectors.
Result<std::vector<std::vector<float>>> embedBatch(
    const std::vector<std::string>& texts,
    const EmbedConfig& config = EmbedConfig{}
);
```

#### Query & Monitoring

```cpp
/// @brief Check if GPU is available and healthy.
bool isGPUHealthy() const;

/// @brief Get current system state (GPU memory, CPU load, etc.).
SystemState getSystemState() const;

/// @brief Get memory usage statistics.
MemoryStats getMemoryStats() const;

/// @brief Get inference metrics (throughput, latency, etc.).
InferenceMetrics getMetrics() const;

/// @brief Get state of a pending request.
RequestState getRequestState(RequestHandle handle) const;

/// @brief Get number of active queries for a model.
int32_t getActiveQueryCount(const std::string& model_name) const;
```

---

## Configuration Types

### LLMConfig

```cpp
struct LLMConfig {
    // GPU Configuration
    bool gpu_enabled = true;
    int32_t gpu_device_id = -1;           // -1 = auto-select
    float gpu_memory_fraction = 0.8f;     // 0.0-1.0
    bool fallback_to_cpu = true;
    
    // Inference
    std::string default_model;
    int32_t num_workers = -1;             // -1 = auto (CPU core count)
    int32_t batch_size = 1024;
    int32_t batch_timeout_ms = 100;
    int64_t default_timeout_ms = 300000;  // desired timeout, not a hard deadline for synchronous backends
    int32_t max_concurrent_requests = -1; // scheduler setting; does not change the managed process-wide cap of 8
    
    // Cache
    int32_t response_cache_size_mb = 1024;
    bool kv_cache_offload_to_cpu = false;
    
    // Logging
    LogLevel log_level = LogLevel::kInfo;
    bool metrics_enabled = true;
};
```

#### Managed Inference Bounds

`LLMPluginManager` routes a non-default `model_id` to the matching registered
plugin/model and rejects unknown IDs; it does not silently route them to the
default plugin. Calls through `LLMPluginManager` allow at most 8 active
requests process-wide and 4 active requests per resolved model across manager
instances. In-tree managed generation, RAG, embedding, subagent, engine,
orchestrator, speculative draft and target-logit paths use the same
non-queueing controller; excess calls raise `InferenceAdmissionRejected` (HTTP
handlers return 429 with `Retry-After: 1`). External consumers that call the
primitive plugin methods directly instead of managed wrappers are outside this
contract.

GPU-backed plugins must supply a per-operation peak incremental VRAM estimate,
device identity and configured per-device inference budget. Same-device
reservations aggregate across plugin instances and are released on return or
exception. Missing, invalid or exhausted estimates reject the request without
queueing, CPU fallback, retry or model eviction. `LlamaCppPlugin` obtains these
values from `inference_vram_device_id`, `inference_vram_budget_mb` and
`inference_vram_reservation_mb`; the configured reservation is a conservative
per-call upper bound, not a measurement, and the budget excludes resident model
and adapter memory. Hardware, real-model and TSan validation remain separate
open evidence gates.

The combined input byte limit is 1 MiB across prompt, system prompt, and (for
RAG) query/template/document content and metadata. It is a byte limit, not a
token estimate. Generated-token limits are at most 4096; the RAG context-window
token ceiling is a separate backend token setting.

`TaskDecomposer::decompose()` calls its configured plugin directly, so it
enforces the same 1 MiB combined prompt/system-prompt byte limit before each
plugin call rather than relying on `LLMPluginManager`. Combined raw task and
additional-context inputs above 1 MiB are rejected before prompt assembly;
rendered prompt and system-prompt bytes are then checked on each attempt. A
request that exceeds the limit returns an unsuccessful decomposition result
without invoking the plugin for that attempt. This also applies to retry
prompts, so an over-limit retry is not sent. Its `max_tokens` configuration is
capped at 4096 (or defaults to 512 for a non-positive value). The 1 MiB input
bound is not a tokenizer-derived context limit; RAG context-window token
budgets are enforced separately by managed RAG inference.

The synchronous `ILLMPlugin::generate()` interface cannot enforce a wall-clock
deadline for a backend that does not cooperate with cancellation. Timeout
settings are therefore not hard-deadline guarantees.

### CompletionConfig

```cpp
struct CompletionConfig {
    std::string model;                     // Model name
    int32_t max_tokens = 512;
    float temperature = 0.7f;              // 0.0-2.0
    float top_p = 0.9f;                    // nucleus sampling
    int32_t top_k = 40;                    // top-k sampling
    bool do_sample = true;
    int32_t num_beams = 1;                 // 1 = greedy
    int64_t timeout_ms = 300000;
    std::vector<std::string> active_adapters;
    bool use_cache = true;
    std::string system_prompt;             // System context
};
```

---

## Status Codes

```cpp
enum class StatusCode {
    kOk,
    kCancelled,
    kInvalidArgument,
    kNotFound,
    kAlreadyExists,
    kPermissionDenied,
    kResourceExhausted,
    kFailedPrecondition,
    kAborted,
    kOutOfRange,
    kUnimplemented,
    kInternal,
    kUnavailable,
    kDataLoss,
    kDeadlineExceeded,
    kUnauthenticated
};
```

---

## Response Types

### CompletionResponse

```cpp
struct CompletionResponse {
    std::string text;                      // Generated text
    int32_t token_count;                   // Tokens generated
    int64_t latency_ms;                    // Total latency
    bool is_complete;                      // Fully complete?
    std::string model;                     // Model used
    CompletionStats stats;                 // Detailed statistics
};
```

### StreamToken

```cpp
struct StreamToken {
    std::string text;                      // Token text
    int32_t token_id;                      // Token ID
    float logprob;                         // Log probability
    bool is_final;                         // Is this the last token?
};
```

---

## Usage Examples

### Example 1: Simple Inference

```cpp
#include <llm/embedded_llm.h>

int main() {
    EmbeddedLLM llm;
    llm.initialize();
    llm.loadModel("model.gguf");
    
    auto result = llm.complete("What is 2+2?");
    if (result.ok()) {
        std::cout << result.value().text << std::endl;
    }
    
    llm.shutdown();
}
```

### Example 2: Embedded callback streaming

```cpp
auto text = llm.generateStreaming(
    "Tell me a story",
    [](const std::string& token_text) { std::cout << token_text; },
    500);
```

### Example 3: Asynchronous with Polling

```cpp
auto handle = llm.submit("Generate code snippet", config);

// Do other work while inference runs
while (true) {
    auto result = llm.poll(handle, false);  // Non-blocking
    if (result) {
        std::cout << result.value().value().text << std::endl;
        break;
    }
    std::cout << "Still processing..." << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}
```

### Example 4: Batch Processing

```cpp
std::vector<std::string> prompts = {"Q1", "Q2", "Q3"};
std::vector<RequestHandle> handles;

// Submit all
for (const auto& prompt : prompts) {
    handles.push_back(llm.submit(prompt));
}

// Collect results
std::vector<std::string> results;
for (auto handle : handles) {
    auto result = llm.wait(handle);
    if (result.ok()) {
        results.push_back(result.value().text);
    }
}
```

---

**Last Updated:** 2026-12-01
**Status:** AUDIT PREVIEW (not GA; no real-model, TSan, or hardware validation evidence asserted)
