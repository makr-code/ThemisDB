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

# llama_cpp Plugin — Architecture Guide

This page describes the module boundaries and runtime paths implemented in
`src/llama_cpp/`. The public contracts are in
[`../../include/llama_cpp/llama_cpp_plugin.h`](../../include/llama_cpp/llama_cpp_plugin.h)
and [`../../include/llm/llm_plugin_interface.h`](../../include/llm/llm_plugin_interface.h).

## Kontext

`LlamaCppPlugin` adapts `ILLMPlugin` to an optional `LlamaWrapper` backend. The module
CMake target is a static C++17 library; the `THEMIS_LLM_PLUGIN()` export macro
provides C-linkage entry points when plugin export support is enabled.

## Provider / consumer boundary

- **Provides:** [`LlamaCppPlugin`](../../include/llama_cpp/llama_cpp_plugin.h)
  implements typed generation, embedding and LoRA operations for `ILLMPlugin`;
  [`LLMPluginManager`](../llm/llm_plugin_manager.cpp) also recognizes it for
  identified embeddings. [`LlamaCppPluginRegistrar`](llama_cpp_registrar.cpp)
  can transfer a plugin to the manager, but a repository source search found
  `initFromServerConfig()` calls only in its focused tests, not server startup.
- **Consumes:** the plugin composes `LlamaWrapper` and RAG assembly; its
  [module build](CMakeLists.txt) is static and enables the wrapper bridge with
  `THEMIS_ENABLE_LLM`. Focused [tests](../../tests/llama_cpp/CMakeLists.txt)
  compile `THEMIS_LLAMA_CPP_STUB_MODE`; they are not production-model proof.
- **Contract:** the registrar transfers a `unique_ptr` to the manager; plugin
  destruction unloads its wrapper. Configured-path load failure is rejected in
  non-stub builds, but `createPlugin()` ignores the load result. Generation
  snapshots a raw wrapper pointer under the mutex and uses it after unlocking;
  concurrent unload/reload lifetime safety is not established. Policy callbacks
  are optional, not caller authorization. Native DLL admission, in-process
  execution isolation and per-operation caller authorization are separate host
  concerns; this static target does not establish a dynamic admission path.
- **Target:** retain direct typed composition, and close registrar failure and
  in-flight wrapper lifetime gaps under the existing
  [roadmap waves](ROADMAP.md#v250--production-contract-and-evidence-closure).
  Measure real backend behavior rather than infer performance from stubs.

## Komponenten

| Component | Responsibility |
|---|---|
| `llama_cpp_plugin.cpp` | Model state, generation, RAG assembly, embeddings, LoRA operations, statistics, and export entry points |
| `llama_cpp_registrar.cpp` | Creates the plugin/adapter and registers it with `LLMPluginManager` |
| `llama_cpp_plugin_validation_gates.cpp` | Separate model-validation helpers and C-linkage validator exports |
| `LlamaWrapper` | Optional real inference implementation, compiled in when the parent build enables `THEMIS_ENABLE_LLM` (`THEMIS_LLM_ENABLED` in this module) |

Model training, transport, caller authentication, and authorization are outside
this module. The validator helpers are not automatically called by `loadModel()`.

## Modelllebenszyklus

`loadModel(path, config)` records the supplied path and context length. It forwards
`n_gpu_layers`, `n_ctx` or `context_length`, `n_batch`, and `n_threads` to
`LlamaWrapper` when the real backend is compiled in and the path is non-empty.
Response caching and continuous batching are disabled for the wrapper instance.
An optional `verify_model_digest` / `expected_model_digest` comparison is performed
only after wrapper loading succeeds; the current digest is FNV-64, not a
cryptographic integrity or authenticity check.

Wrapper construction/load exceptions are caught. In non-stub builds a non-empty
configured path returns `false` if no wrapper loaded; an empty path can still set
the loaded flag without a real runtime. Stub-mode builds can also report loaded
without a wrapper. `hasRealRuntimeLoaded()` distinguishes that condition;
production readiness still requires a real inference probe.

`unloadModel()` clears the plugin state, LoRA registry, and wrapper. The
registrar's `initFromServerConfig()` is a no-op success when no non-empty
`llm.model_path` is configured; otherwise it creates and registers the plugin.
That entry point's server-startup wiring has not been established.

## Schnittstellen

The public plugin contract is `themis::llamacpp::LlamaCppPlugin` implementing
`themis::llm::ILLMPlugin`. The registrar exposes plugin/adapter creation,
`registerWithLLMManager()`, and `initFromServerConfig()`. Configuration keys
include `model_path`, `context_length` or `n_ctx`, `n_gpu_layers`, `n_batch`,
`n_threads`, and the optional digest-check settings.

## Datenfluss

### Source-traced functional paths

The following three paths are the implementation boundary of this review; they
do not imply that a real llama.cpp model or a server startup path is active.

1. **Load / model identity**
   [`llama_cpp_plugin.cpp`](llama_cpp_plugin.cpp) reads
   `context_length` before `n_ctx`, with 4096 as the plugin default, and forwards
   `n_gpu_layers`, `n_ctx` / `context_length`, `n_batch`, and `n_threads` to
   `LlamaWrapper::Config`. A non-empty path constructs and loads the wrapper,
   then optionally compares FNV-64 output with `expected_model_digest`. The
   plugin sets `model_id_` to the path and `model_loaded_` only after the success
   branch or an explicitly permitted stub/empty path. `model_loaded_` and wrapper
   presence are therefore separate conditions: use `hasRealRuntimeLoaded()` for
   the latter.

   [`llama_cpp_registrar.cpp`](llama_cpp_registrar.cpp) creates the plugin,
   calls `loadModel()` for a non-empty `model_path`, but discards the boolean
   result in `createPlugin()` and `registerWithLLMManager()` always transfers
   ownership and returns true unless creation/registration throws. Only
   `initFromServerConfig()` focused tests call this startup entry point; a
   repository call search found no server-startup caller. Direct composition is
   currently `LlamaCppPlugin -> LlamaWrapper -> llama.cpp bridge`; no host
   registrar, dynamic-admission or authorization role is established here.

2. **Generate / policy / deadline / cancellation / result**
   `generate()` snapshots `model_loaded_` and a raw `LlamaWrapper*` under
   `mutex_`, then snapshots an optional `PolicyFn`. The callback runs before the
   loaded-state, deadline and primary/additional-cancellation checks. A denial
   or pre-dispatch rejection returns a `success=false` response and does not call
   the wrapper or injected callback. The callback is a local policy hook, not
   authentication or caller authorization.

   Dispatch is live wrapper, then injected `GenerateFn`, then test-only echo,
   then unavailable-backend failure. A live wrapper exception is converted to
   `success=false` and is not retried through `GenerateFn`. The wrapper branch
   forcibly sets `success=true` after `LlamaWrapper::generate()` returns,
   although the wrapper is not required to set that field itself. Trace and span
   identifiers are copied into bridge/plugin failures; an injected bridge may
   supply its own `model_id` / `model_used`, otherwise the plugin path becomes
   both physical and response identity. Stream callbacks are best-effort:
   bad allocation aborts the callback retry path, while other exceptions are
   retried twice and increment `stream_retry_count`; the final callback failure
   increments `error_count` but does not manufacture a second terminal response.

3. **RAG and embed / LoRA lifecycle**
   `generateRAG()` snapshots loaded state and effective context length,
   sanitizes the query and evidence, validates finite relevance and RAG mode,
   bounds tensor modes to 1--16 slots and 80--1,200 chars per slot, and calls
   `RAGContextAssembler` with a response reservation before forwarding the
   augmented request through `generate()`. It returns a partial assembly
   metadata contract (`rag_documents_used`, `rag_context_truncated`,
   `rag_blocked_documents`), but no separate retriever identity or
   caller authorization is established. If no evidence fits or the prompt plus
   reservation exceeds the window, preparation throws `invalid_argument`;
   `generateRAG()` does not catch it, so callers receive an exception rather
   than a typed `InferenceResponse`.

   `embed()` holds the plugin mutex and chooses the live wrapper before an
   injected `EmbedFn`; empty/zero/non-finite vectors throw. Identified embedding
   also requires both a real wrapper and an empty-text guard. LoRA load/unload
   call the live wrapper; stub builds keep only metadata, and
   `importLoRA()` validates 8-byte to 2-GiB bounds plus GGUF magic but does not
   prove weights were admitted if no wrapper exists. `exportLoRA()` is empty
   without a wrapper. These are testable data contracts, not model-backed
   deployment evidence.

### Generation

`generate()` snapshots the model-loaded flag, then evaluates an installed
`PolicyFn`, checks that the plugin is marked loaded, and checks a supplied
deadline and cancellation token before dispatch. Backend selection is:

1. `LlamaWrapper::generate()` when a live wrapper exists.
2. The injected `GenerateFn`, when configured.
3. Synthetic echo/tool output only when `THEMIS_LLAMA_CPP_STUB_MODE` is defined.
4. A failure response when no route is available.

The policy callback is optional and is not authentication or authorization by
itself. The test stub and injected callback are not model inference.

### RAG

`generateRAG()` snapshots model state and context length, converts input documents
to retrieved chunks, and uses `RAGContextAssembler` to fit context and response
budgets. The default mode concatenates selected chunk content with the request.
`tensor_hybrid` and `tensor_prefix` compact high-relevance chunks into bounded
memory slots; these are prompt-assembly modes, not a separate model or retriever.
The augmented request is dispatched through `generate()`.

### Embeddings

`embed()` throws when unloaded or no backend is available. It uses the wrapper
when present, otherwise the injected `EmbedFn`, and rejects empty, zero or
non-finite results. Capability flags do not indicate that a usable embedding
backend is active.

### LoRA

`loadLoRA()`, `unloadLoRA()` and `listLoRAs()` delegate to a live wrapper.
Without one, non-stub load/unload fail and the list is empty; only empty-path
test-stub mode uses the metadata-only `{id, path, scale}` registry.
`importLoRA()` rejects data below 8 bytes, above 2 GiB, or without GGUF magic
before delegating to a live wrapper. Without a wrapper, validation success does
not load adapter weights. `exportLoRA()` returns an empty result if no wrapper
is available.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant C as Caller
    participant P as LlamaCppPlugin
    participant G as PolicyFn
    participant W as LlamaWrapper or fallback
    C->>P: generate(request)
    P->>P: snapshot loaded state
    opt policy configured
        P->>G: check request
        G-->>P: allow or deny
    end
    P->>P: check loaded state and cancellation
    alt live wrapper available
        P->>W: generate(request)
        W-->>P: response
    else callback or test stub available
        P->>W: dispatch configured fallback route
        W-->>P: response
    else no generation route
        P-->>C: failure response
    end
    P-->>C: response
```

Kurzinterpretation: generation follows a policy/state/cancellation check before
dispatch; only a live wrapper performs real model inference, while callback and
test-stub routes have distinct behavior.

## Fehlerpfade und Resilienz

- Digest mismatch returns `false` and leaves the plugin unloaded.
- A non-empty configured path fails if the wrapper cannot load in non-stub
  builds; empty-path and test-stub states still require a real readiness probe.
- An unloaded plugin, policy denial, pre-dispatch cancellation, or unavailable
  generation route returns a failure response. Test-only synthetic output
  requires `THEMIS_LLAMA_CPP_STUB_MODE` and does not bypass earlier state checks.
- Embedding backend absence or invalid vectors raises an exception; a wrapper
  failure is not retried through the injected callback.
- The independent validation helpers do not establish that checks ran during
  normal loading.
- `generateBatch()` invokes `generate()` sequentially and preserves request order.

## Nicht-Ziele

The plugin does not own model training, retrieval ranking, transport,
authentication, tenant authorization, admission control, cryptographic model
attestation, or deployment rollback. Its static capability flags and model-loaded
flag are not production readiness probes.

## State, concurrency, and observability

The mutex protects selected lifecycle, registry, callback, and wrapper operations.
It is not a blanket guarantee that every public method or backend call is
serialized; generation dispatch and some state reads occur outside a held lock.
Performance counters (`inference_count`, `error_count`, and
`stream_retry_count`) are atomic. `getCapabilities()` advertises static interface
support and is not a readiness probe; statistics expose counters and model
metadata, not latency histograms.

## Source-supported risk and target trace

### LLAMACPP-FUNC-01 — registrar and real-backend readiness

`createPlugin()` calls `loadModel()` but ignores its result
([llama_cpp_registrar.cpp:16-27](llama_cpp_registrar.cpp#L16-L27)); focused
startup tests only prove that stub-mode `/stub/model.gguf` can be accepted
([test_llama_cpp_registrar_integration_focused.cpp:93-108](../../src/llama_cpp/tests/test_llama_cpp_registrar_integration_focused.cpp#L93-L108)).
The static target and `THEMIS_ENABLE_LLM` gate are in
[`CMakeLists.txt`](CMakeLists.txt), while server startup has no confirmed caller.
Target: make configured-path load failure observable and reject registration
before ownership transfer, separate no-config/stub behavior from production
no-wrapper behavior, and add a real-wrapper/host-call acceptance test.

### LLAMACPP-FUNC-02 — generation identity and in-flight lifetime

`generate()` reads a raw wrapper pointer outside the lifecycle lock
([llama_cpp_plugin.cpp:328-388](llama_cpp_plugin.cpp#L328-L388)). It does not pin
or borrow the wrapper across `unloadModel()`/reload, and wrapper destruction
can race an in-flight call despite mutex-protected lifecycle state
([llama_cpp_plugin.cpp:149-158](llama_cpp_plugin.cpp#L149-L158)).
`generateBatch()` is a loop over `generate()` and has no queue/admission limit
([llama_cpp_plugin.cpp:928-935](llama_cpp_plugin.cpp#L928-L935)).
Target: typed shared/lifetime ownership or a pinned call guard, explicit
model-generation identity per dispatch, and bounded batch/deadline behavior;
policy remains a callback, not authorization.

### LLAMACPP-FUNC-03 — RAG assembly and partial/failure semantics

`prepareRAGRequest()` throws for invalid budgets, modes, scores, blocked
templates or when no evidence fits; it does not convert those cases into
`InferenceResponse` status
([rag_helpers.cpp:12-138](../../src/llm/rag_helpers.cpp#L12-L138)).
Evidence assembly is deterministic and budget-bounded, but candidate retrieval,
tenant/document authorization and actual model identity remain outside this
module ([RAG production requirements](../../src/rag/PRODUCTION_REQUIREMENTS.md)).
Target: document or expose a typed no-partial-failure contract at the plugin
boundary, preserve existing RAG metadata, and test exception, truncation,
blocked-context and deadline paths without adding a universal result wrapper.

### LLAMACPP-FUNC-04 — embedding and LoRA truthful lifecycle

`embed()` and identified embedding require either a live wrapper or an injected
embed callback and reject invalid vectors
([llama_cpp_plugin.cpp:546-590](llama_cpp_plugin.cpp#L546-L590)).
The `embedIdentified()` contract additionally requires real wrapper identity,
but load can still report success for empty/stub states.
LoRA metadata-only registry and validation-only import success are test modes,
not loaded adapters
([llama_cpp_plugin.cpp:207-268](llama_cpp_plugin.cpp#L207-L268),
[llama_cpp_plugin.cpp:715-736](llama_cpp_plugin.cpp#L715-L736)).
Target: separate backend presence from adapter residency and embedding identity,
and prove real-wrapper load/unload/import/export plus reload race behavior.

## Validation and tests

Focused module tests are defined by
[`../../tests/llama_cpp/CMakeLists.txt`](../../tests/llama_cpp/CMakeLists.txt);
they exercise contract and test-stub behavior, not production model quality.
The repository validation entry points are:

```bash
ctest --preset windows-release -R 'llama_cpp' --output-on-failure
python scripts/check_module_direct_doxygen.py --module llama_cpp
```

## Verweise

See [`README.md`](README.md), [`ROADMAP.md`](ROADMAP.md), and
[`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md) for user-facing usage,
delivery status, and deployment gates.
