---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-06"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Module API Contract

AI provenance note: Exact model backend not verifiable from final document text alone.

This page summarizes the module-level API contract visible in the public LLM headers and the concrete implementation files under `src/llm`.

`LoRAOrchestrator::updateAdapter` rejects incremental warm-start requests:
the backend has no warm-start input. Non-incremental updates use the real
training job path. The separate LoRA HTTP update handler returns 503 rather
than reporting a fabricated version or training job.

## Public API surface

The canonical public interfaces are defined in:

- `include/llm/embedded_llm.h`
- `include/llm/model_router.h`
- `include/llm/prompt_policy.h`
- `include/llm/llm_plugin_manager.h`

### Local adapter CAS range reads

`AdapterBlobStore::fetchRangeToSink()` checks the exact expected blob size,
SHA-256, chunk count and Merkle root before emitting an ordered range of 1–256
chunks. It scans the complete file once per call, builds proofs from at most
65,536 leaf hashes, and rereads and verifies each chunk before its callback.
Callbacks receive borrowed data without store locks; later failures can leave a
partially delivered range. A caller-supplied stop token and monotonic deadline
are checked cooperatively between scan/delivery chunks and after proof
construction and callbacks; lock waits, I/O, proof construction and callbacks
cannot be interrupted. Callers must enforce hard RPC deadlines, discard
incomplete streams and establish metadata authenticity and reader authorization
separately. The file remains open during callbacks and concurrent GC may fail
on Windows. External CAS mutation is unsupported. This local API does not
implement or enable a blob RPC.

### Vision encoder construction

`VisionEncoder(path)` is the unambiguous default-configuration constructor.
Call `VisionEncoder(path, config, resource_monitor, verbosity)` to provide an
explicit `VisionConfig`; the configuration argument is intentionally required
for that overload. Both paths fail by throwing `std::runtime_error` when the
model is missing, invalid, rejected by policy, or cannot be loaded.

### Wiki index reader and RAG adapter

[`IWikiIndexReader`](../../include/llm/wiki_index_store.h#L141-L152) returns
only a chunk vector, not completeness or backend status. Current
`WikiIndexStore` may report ready after index initialization errors, and its
query builds candidates from IDs/scores without reloading stored chunk text.
`WikiRagSource` copies that text into the RAG result and cannot distinguish a
silent partial index failure from a complete result. Treat this as a
source-observed contract gap, not an assurance of usable citations or
entity-scoped authorization. The [architecture](ARCHITECTURE.md#wiki-index-to-rag-source-traced-boundary)
and [roadmap](ROADMAP.md#wiki-secondary-index--phase-a-2026-07-27) distinguish
this separate reader path from the current Wiki plugin query.

## `InferenceRequest` tenant, trace, and cancellation context

`InferenceRequest::tenant_id` must come from trusted caller context. The
`LlamaWrapper` rejects `enable_response_cache=true`: its request interface does
not yet establish trusted tenant identity and model/adapter lifecycle fencing.
The standalone semantic cache has no such partitions and requires external
isolation; see the [publication and consumption boundary](ARCHITECTURE.md#adalora-publication-and-consumption-boundary).
`trace_id` and `span_id` are optional validated trace identifiers. The cancellation token is a shared read-only signal to the
inference consumer; the caller owns the mutable atomic and may set it to request
cancellation; additional signals may be supplied independently. A finite
deadline and cancellation are checked by the llama.cpp plugin before model
execution and at cooperative generation boundaries.

`AsyncInferenceEngine::submit()` uses its positive timeout argument to set an
earliest cooperative deadline, propagates its cancellation signal through
`additional_cancellation_tokens`, and resolves the caller's future with a
timeout exception when the deadline expires. A zero timeout means no
engine-imposed deadline. The signal and deadline are cooperative: a plugin that
polls them can stop promptly, but a synchronous plugin may continue until its
current blocking call returns. The engine does not kill worker threads and
cannot guarantee that backend resources are released at the deadline.
YAML, tool arguments, and prompt text are not identity sources.
The YAML-capable `AIOrchestrator` maps its trusted retrieval execution context
to these fields for RAG generation.

## `EmbeddedLLM`

`EmbeddedLLM` is the primary entry point for generation and embedding use cases.

Core responsibilities:

- initialize or configure a runtime wrapper around the loaded model
- generate text with a simple or parameterized API
- handle chat formatting and multi-turn message exchange
- generate embeddings and batched embeddings
- expose streaming and SSE generation hooks
- manage a custom generate callback and custom embedding callback
- return an explicit failure when a real embedding backend is unavailable

Key config fields in `EmbeddedLLM::Config`:

- `model_path`
- `model_id`
- `n_gpu_layers`
- `n_ctx`
- `n_batch`
- `n_threads`
- `enable_caching`
- `enable_streaming`
- `enable_ethical_guidelines`
- `ethical_guidelines_config`

Important semantics:

- model-load and backend errors are surfaced;
- generation and embedding callbacks are explicit;
- embedding requests never substitute synthetic vectors for model output.

## `PromptPolicy`

`PromptPolicy` is the prompt-filtering boundary. Its contract is intentionally narrow and explicit:

- `addBlockRule(name, pattern)` rejects matching prompts
- `addRedactRule(name, pattern, replacement)` replaces matching content
- `removeRule(name)` removes a rule
- `ruleCount()` exposes the active count
- `apply(prompt)` returns `PolicyResult`

The `PolicyResult` object contains:

- `allowed`
- `sanitized_prompt`
- `rule_name`
- `reason`

This contract ensures that prompt-safety checks remain visible and testable.

## `ModelRouter`

`ModelRouter` is the model-selection boundary. The contract is defined by `RoutingRule` and `RoutingResult`:

- `RoutingRule` contains the route id, priority, target model, pattern list, metadata tags, and match mode
- `addRule()` validates input before storing the compiled regexes
- `removeRule()` removes by id
- `route(prompt, metadata)` resolves a matching model target
- `ruleCount()` exposes the configured count

`MatchMode::ANY` and `MatchMode::ALL` make the matching semantics explicit. The code ensures invalid route definitions fail at rule configuration time rather than later during request processing.

## `LLMPluginManager`

`LLMPluginManager` owns backend lifecycle and default plugin selection.

Core capabilities:

- `registerPlugin(name, plugin)`
- `unregisterPlugin(name)`
- `getPlugin(name)`
- `getDefaultPlugin()`
- `setDefaultPlugin(name)`
- `listPlugins()`
- `hasPlugin(name)`
- `loadModel(model_id, path)`
- `unloadModel(model_id)`

This API is designed to keep backend selection and model load state explicit. It is also the place where fallback choice between plugin backends is made visible to the rest of the module.

## Contract invariants

The module expects the following invariants to hold:

- rule IDs and target model IDs cannot be empty in the routing layer
- policy rules must compile successfully before they are installed
- a missing/invalid model path is not treated as success
- plugin registration should not accept a null plugin instance
- non-empty embedding requests must return a validated model result or an error

## Failure semantics

The public semantics are intentionally fail-closed:

- invalid rule configuration leads to `std::invalid_argument`
- policy match leads to explicit `PolicyResult::allowed == false`
- plugin lookup failure is surfaced as a missing plugin or invalid default behavior
- model checksum mismatch or invalid load state blocks a model from entering the inference path

## Conclusion

The LLM API is not a broad and ambiguous interface. It is a small, explicit runtime contract centered on generation, prompt safety, routing, plugin selection, and safe degraded behavior. This is the correct shape for a production-oriented inference module.
