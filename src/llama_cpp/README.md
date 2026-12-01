---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
---

> Exact model backend not verifiable from final document text alone.

<!-- Links: ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

# llama_cpp LLM Backend Plugin

LLM backend plugin for ThemisDB implementing the `ILLMPlugin` interface. The module
target is a static C++17 library; the plugin export macro supplies C-linkage entry
points when the plugin is built with export support.

## Zweck

`LlamaCppPlugin` adapts the optional `LlamaWrapper` backend to the plugin interface.
It exposes generation, RAG prompt assembly, embeddings, live LoRA adapter loading,
capability reporting, and performance counters. A synthetic generation path is
compiled only for focused tests; it is not a production model backend.

## Scope

**In scope:** Plugin lifecycle (`loadModel`/`unloadModel`), text generation (`generate`),
RAG-augmented generation (`generateRAG`), sentence embeddings (`embed`), LoRA adapter
management (`loadLoRA`/`unloadLoRA`/`listLoRAs`), capabilities reporting, performance stats.

**Out of scope:** Model weight training (handled by `training` module), KV-cache paging
(handled by `InferenceEngineEnhanced`), gRPC/REST transport (handled by `api` module).

## Relevant Interfaces

- `include/llm/llm_plugin_interface.h` — `ILLMPlugin`, `THEMIS_LLM_PLUGIN()`
- `include/llama_cpp/llama_cpp_plugin.h` — `LlamaCppPlugin`
- `include/llama_cpp/llama_cpp_registrar.h` — registration helpers and hot-reload callback type
- `src/llama_cpp/llama_cpp_plugin.cpp` — plugin implementation and dynamic loading entry points
- `src/llama_cpp/llama_cpp_registrar.cpp` — registrar factory/registration helpers

## Current Delivery Status

**Readiness:** Real inference and LoRA adapter operations require
`THEMIS_LLM_ENABLED` and a usable `LlamaWrapper`. Outside the explicit test-stub
build, a non-empty configured model path fails to load if the real wrapper cannot
open it; `hasRealRuntimeLoaded()` distinguishes that runtime from no-model
states, including test-stub mode. `LlamaCppPluginRegistrar` propagates that
failure and does not register an unusable configured backend. LoRA load/unload
calls delegate to the live wrapper and fail when its adapter bridge is
unavailable.

## Quickstart (Build/Run)

Build and run the focused module tests with the repository preset:

```bash
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release -R 'llama_cpp' --output-on-failure
python scripts/check_module_direct_doxygen.py --module llama_cpp
```

The focused targets use test fixtures and compile-time stub mode; they do not
validate loading a production model or its output quality. Use an approved model
artifact and an LLM-enabled build for real-backend validation.

### C++ example

```cpp
#include "llama_cpp/llama_cpp_plugin.h"

// Load a concrete model path and config before generating.
themis::llamacpp::LlamaCppPlugin plugin;
const nlohmann::json cfg = {
    {"model_path", "/models/demo.gguf"},
    {"n_ctx", 4096},
    {"n_gpu_layers", 20}
};
plugin.loadModel("/models/demo.gguf", cfg);
if (!plugin.hasRealRuntimeLoaded()) {
    // Do not report performance or accept requests without the real runtime.
}

themis::llm::InferenceRequest req;
req.prompt = "Was ist ThemisDB?";
auto resp = plugin.generate(req);
if (!resp.success) {
    // Handle the backend error.
}

// Dynamic loading
auto* p = themis_llm_create();
// ... use p as ILLMPlugin* ...
themis_llm_destroy(p);
```

## API/CLI Einstieg

The public plugin and registrar declarations are in
[`../../include/llama_cpp/llama_cpp_plugin.h`](../../include/llama_cpp/llama_cpp_plugin.h)
and [`../../include/llama_cpp/llama_cpp_registrar.h`](../../include/llama_cpp/llama_cpp_registrar.h).
There is no standalone command-line interface. The registrar exposes
`initFromServerConfig()`, but server-startup wiring has not been established.

## Integrationsueberblick

```mermaid
flowchart LR
    Caller["LLM caller"] --> Plugin["LlamaCppPlugin"]
    Plugin --> Policy["Optional PolicyFn"]
    Plugin --> Wrapper["LlamaWrapper (THEMIS_LLM_ENABLED)"]
    Plugin --> RAG["RAGContextAssembler"]
    Plugin --> Callbacks["Injected callbacks / test stub"]
```

Kurzinterpretation: the plugin applies its optional policy gate and dispatches
requests to the configured wrapper, RAG assembler, or explicitly injected/test
routes; the caller remains responsible for production readiness and access policy.

## Architecture Overview

```
┌────────────────────────────────────────┐
│         ILLMPlugin                     │  (include/llm/llm_plugin_interface.h)
└──────────────────┬─────────────────────┘
                   │ implements
       ┌───────────▼───────────────┐
       │     LlamaCppPlugin        │
       │  ┌───────────────────┐    │
       │  │  LoRA registry    │    │  test-stub metadata
       │  └───────────────────┘    │
       │  ┌───────────────────┐    │
       │  │  std::mutex       │    │  thread-safe load/unload
       │  └───────────────────┘    │
       └───────────────────────────┘
```

## Dependencies

| Dependency | Required | Purpose |
|---|---|---|
| `nlohmann_json` | ✅ | config, stats, and policy metadata |
| `llama.cpp` | ✅ when `THEMIS_LLM_ENABLED` is on | real inference backend via `LlamaWrapper` |
| `spdlog` | ✅ | operational logging for RAG and inference paths |

## Runtime Configuration Surfaces

`loadModel(model_path, config)` and registrar helpers consume JSON configuration:

| Key | Type | Behavior |
|---|---|---|
| `model_path` | string | Non-empty path triggers `LlamaWrapper` initialization when LLM backend is compiled in |
| `context_length` | number | Context window override (fallback key) |
| `n_ctx` | number | Preferred context window key forwarded to wrapper config |
| `n_gpu_layers` | number | GPU layer offload hint for llama.cpp |
| `n_batch` | number | Batch-size hint forwarded to wrapper |
| `n_threads` | number | CPU thread hint forwarded to wrapper |

## Known Limitations

- `loadModel()` reads context settings from `context_length` or `n_ctx`. In non-stub builds a non-empty configured path returns false if the wrapper cannot load, and the registrar returns `nullptr` or registration failure instead of transferring that plugin to the manager. An empty path is rejected in production; an explicit stub build can still report loaded without a wrapper. Verify readiness with a real inference probe.
- `generate()` applies an installed policy callback, checks plugin state and pre-dispatch cancellation, then uses the wrapper, an injected `GenerateFn`, or the test-only stub path. Without a usable route it returns `success=false`; the test stub is enabled by `THEMIS_LLAMA_CPP_STUB_MODE`.
- `generateRAG()` assembles bounded context with `RAGContextAssembler` and dispatches through `generate()`. Its optional tensor modes compact retrieved chunks; they do not provide model training or retrieval ranking.
- `embed()` throws when unloaded or no backend exists. It uses the wrapper when present, otherwise the injected `EmbedFn`; empty, all-zero and non-finite results are rejected, and backend exceptions propagate without fallback. See [`EMBEDDING.md`](EMBEDDING.md).
- `generateBatch()` is sequential and preserves request order; it is not a parallel batch backend.
- `loadLoRA()` delegates to a live wrapper; without one it fails in non-stub builds. The empty-path test-stub registry stores metadata only. `importLoRA()` checks minimum size, a 2 GiB maximum, and GGUF magic before optional wrapper delegation; without a wrapper, validated bytes do not load weights.
- The optional model-digest comparison uses FNV-64, not a cryptographic hash or authenticity check. The separate validation-gate helpers are not automatically invoked by `loadModel()`.

## Dynamic Loading Entry Points

| Symbol | Signature |
|---|---|
| `themis_llm_create` | `ILLMPlugin* ()` |
| `themis_llm_destroy` | `void (ILLMPlugin*)` |

The registrar helper `LlamaCppPluginRegistrar::initFromServerConfig()` registers
the plugin under `llama_cpp` for a non-empty `llm.model_path` only when
`loadModel()` succeeds. Empty configured production paths return failure. A
direct caller is therefore fail-closed, but no server-startup caller of this
helper is established in the repository.

## Installation

This module is built as part of ThemisDB. See the root `CMakeLists.txt` for build configuration.

## Usage

The implementation files in this module are compiled into the ThemisDB library.
See [`../../include/llama_cpp/README.md`](../../include/llama_cpp/README.md) for the public API.

## Troubleshooting

- **`generate()` returns "model not loaded"**: call `loadModel()` and provide a valid non-empty model path.
- **Output stays in fallback mode**: verify the build enables `THEMIS_LLM_ENABLED` and that model loading succeeds.
- **Embedding throws or has incompatible dimensions**: inspect the wrapper or, only without a wrapper, the injected `EmbedFn`; verify model readiness and index compatibility.
- **Registrar hot-reload does not activate model**: pass `config["model_path"]` when using `LlamaCppPluginRegistrar`.
- **Short/trimmed RAG responses**: tune `n_ctx` / `context_length`, `request.max_tokens`, and `rag_context.response_budget_tokens`.

## Verweise

- [`ARCHITECTURE.md`](ARCHITECTURE.md)
- [`ROADMAP.md`](ROADMAP.md)
- [`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md)
- [`SECURITY.md`](SECURITY.md)
- [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md)
- [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md)
- [`../../docs/en/llama_cpp/index.md`](../../docs/en/llama_cpp/index.md)
- [`../../docs/de/llama_cpp/index.md`](../../docs/de/llama_cpp/index.md)
