---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-29"
Status: "review"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/llm/embedded_llm.h"
  - "../../include/llm/async_inference_engine.h"
  - "../../include/llm/llm_plugin_interface.h"
  - "../../include/llm/model_router.h"
  - "../../include/llm/prompt_policy.h"
  - "../../include/llm/streaming_handler.h"
  - "../../include/agent_skills/skill_registry.h"
  - "../../include/llm/skill_tool_adapter.h"
  - "../../include/llm/lora_framework/training_snapshot.h"
  - "../../include/llm/lora_framework/adapter_provenance.h"
  - "../../include/storage/mvcc_snapshot_pins.h"
  - "embedded_llm.cpp"
  - "async_inference_engine.cpp"
  - "llm_plugin_manager.cpp"
  - "../server/llm_api_handler.cpp"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W46"
---

Exact model backend not verifiable from final document text alone.

# LLM Module Architecture

## Kontext

`src/llm/` owns model-backed inference runtime surfaces: embedded and asynchronous requests, model/backend selection, prompt policy, streaming response helpers, model/adapter lifecycle, and inference resource support. The module does not own client protocol endpoints, search ranking, or durable database storage.

## Provider / consumer boundary

- **Provides:** [`ILLMPlugin`](../../include/llm/llm_plugin_interface.h) and
  [`LLMPluginManager`](llm_plugin_manager.cpp) expose typed inference; the
  [server inference handler](../server/llm_api_handler.cpp) calls the manager.
  In-tree managed generation, RAG, embeddings, subagents, engine and
  orchestrator dispatches share non-queueing limits of 8 active calls
  process-wide and 4 per resolved model. GPU dispatch also requires configured
  per-device transient VRAM estimates and shared RAII reservations.
  `AsyncInferenceEngine` additionally accepts an injected plugin and returns
  handles; this is not the HTTP stream route's execution path.
- **Consumes:** the manager owns registered plugin handles and dispatches to a
  selected plugin; `LlamaWrapper` and the `llama_cpp` adapter are distinct
  implementations. In the [modular build](../../cmake/ModularBuild.cmake),
  `THEMIS_ENABLE_LLM` controls inclusion of llama-backed sources; the disabled
  build includes an [`EmbeddedLLM` stub](embedded_llm_stub.cpp), not proof of
  model inference.
- **Contract:** manager generation keeps a shared plugin handle during the call;
  async constructors accept either a raw or shared plugin, so raw-pointer callers
  must manage lifetime. In-tree direct plugin dispatches use managed wrappers;
  external consumers calling primitive plugin methods directly can bypass this
  admission contract. Queue limits, deadlines and cancellation apply to their
  respective engines, not automatically to other routes. Backend failure and
  policy handling vary by path. Host authentication/authorization, native
  artifact admission and process isolation are distinct from an `ILLMPlugin`
  interface; an in-process backend shares the host failure domain. See
  [plugin boundary](../llama_cpp/ARCHITECTURE.md#provider--consumer-boundary)
  and [streaming boundary](../llm_streaming/ARCHITECTURE.md#provider--consumer-boundary).
- **Target:** use direct typed dependencies and composition rather than a common
  base for unrelated providers; the [roadmap](ROADMAP.md) tracks independent
  compilation, backend contracts, fault tests and representative measurements.

### Retained partial-offload backend evidence (2026-12-27)

The repository retains direct llama.cpp/Vulkan measurement evidence for the
8–16 GB partial-offload design profile in
[`LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md`](../../ai_working/LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md).
The pinned Qwen3 Coder 30B A3B Instruct Q4_K_M run used 20 GPU layers on an
RTX 3060 12 GiB, completed 8K and 32K smoke runs, and completed a 30-minute
mixed 8K workload with 137/137 HTTP 200 responses and no OOM/error matches.

This is **measured backend evidence, not completed product architecture or
release qualification**. It does not prove the `LLMPluginManager`, server or
ThemisDB E2E path; it does not establish quality; and it does not close the
production placement, runtime verification or clean CMake build gates. The
24 GB discrete-GPU and 48 GB unified-memory profiles remain unmeasured, and
256K behavior remains open on every profile. Backend measurements must not be
promoted to a supported ThemisDB profile until those gates have retained,
profile-specific evidence.

The productive placement path now pins llama.cpp's exact 256-token context
alignment. Input plus output tokens are rounded up before request hashing,
reservation, parameter conversion and post-load validation, so a request for
8192 input plus 64 output tokens is planned as 8448 runtime tokens rather than
being reinterpreted by the backend after admission. Contexts above 6K use
bounded 2K/4K/6K no-allocation probes with a linear upper-bound check for KV
memory and a conservative projection for compute-buffer sizing; direct runtime
load still verifies the observed KV device/host bytes and `offload_kqv` value
against the exact plan. The `kv_bytes_host > 0` heuristic is not an authority
because host-visible llama.cpp buffers may coexist with GPU-resident KV.
llama.cpp display names such as `Q4_K - Medium` normalize to the canonical
configured quantization `Q4_K_M`, while the runtime-slot backend identity
accepts the backend registry's exact case (`Vulkan`) without changing the
digest-bound placement.

The separately retained ThemisDB native HTTP run in
[`LLM_HTTP_E2E_12GB_VULKAN_EVIDENCE.md`](../../ai_working/LLM_HTTP_E2E_12GB_VULKAN_EVIDENCE.md)
closes the bounded server-path gap for source
`6e86716f278233c2488c6e1418f4398ecd9c875c`: 1 warmup plus 5 measured 16-token
requests on `/api/v1/llm/inference`, zero HTTP failures, matching model and
artifact identity, and release-evidence-ready telemetry. It is one Debug,
concurrency-1, 12 GiB Vulkan profile and does not qualify throughput targets,
quality, 24/48 GiB hardware, multi-GPU, multi-LoRA, concurrent slots or 256K
contexts.

### Versioned model capability and selection boundary

`ModelRouter` has a second, authoritative selection entry point based on a
pinned `ModelSelectionProfile`, one host-inventory generation and validated
`ModelCapabilityManifest` values. The existing rule router remains an input
that constrains the candidate set; it cannot select a model outside the pinned
profile or fall through after a matched target fails. Selection emits a
deterministic `InferencePlacementPlan` decision digest.

The production plugin ABI remains the existing `ILLMPlugin` vtable and
`LLMCapabilities` layout. Model-specific phase-1 capability data crosses a
separate source-safe versioned interface,
`ILLMPluginCapabilityExtensionV1`. Hosts must recompile plugins that implement
the extension. A plugin without it is not admitted to profile-aware selection.
This avoids appending fields or virtual methods to the existing public plugin
boundary; it does not claim binary compatibility for new v1 extension
implementations.

Phase 1 owns manifest/profile parsing and selection only. It does not infer
runtime residency or change llama.cpp parameters. The plan's selection-only
residency fields must be replaced by the Phase 2 exact planner before model
loading.

### Tensor dtype conversion boundary

`GPUTensor::to_dtype()` keeps CPU conversion in-process and, for CUDA tensors,
dispatches directly to the linked FP16/BF16 conversion kernels. Cross-conversion
uses an on-device FP32 temporary; it does not download data or expose an
injected host callback. This closes the previous gap between the available
kernel implementation and the tensor dispatch path. A GPU backend without a
native conversion implementation fails closed with `std::runtime_error`;
operators must not interpret such a request as successful CPU fallback.
Focused tests cover CPU quantization semantics; CUDA execution still requires accelerator-backed validation.

The tensor ABI boundary is dtype-wide rather than float-wide: host-facing
`float` vectors are quantized for FP16/BFLOAT16, while GPU transfer buffers use
the 2-byte native representation exactly matching the allocation. Arithmetic,
`transpose()`, `matmul()`, `clone()` and `fill()` preserve the declared dtype.
CUDA dispatch selects the matching 16-bit kernel ABI. HIP has FP32 arithmetic
only and rejects reduced precision; Vulkan/DirectX may stage through the
dtype-aware transfer boundary. Unsupported combinations throw before a kernel
can access memory with an incompatible element type.

### Inference request-to-result chains: observed source

The following are distinct callers, not a single universal pipeline:

1. The built-in [`HttpServer`](../server/http_server.cpp#L6089-L6112)
   authorizes `/api/v1/llm/` and its
   [inference branch](../server/http_server.cpp#L6360-L6451) sends
   `prompt`, `model` (default `default`), `max_tokens` (default 256), and
   `temperature` to the singleton manager. It does not populate adapter,
   system prompt, tenant or deadline in this branch. A configured default
   model may bootstrap the direct `LlamaWrapper`; the
   [factory](llm_plugin_manager.cpp#L943-L1067) requires a real path outside
   test-only stub mode. This is separate from the
   [`LLMApiHandler`](../server/llm_api_handler.cpp#L164-L245), whose direct
   `handleRequest` dispatch and OpenAI chat endpoint are exercised by
   [handler tests](../../tests/llm/test_openai_compat_adapter.cpp#L689-L737);
   their publication through the built-in server is not established by those
   tests. Its [chat adapter](openai_compat_adapter.cpp#L73-L194) flattens
   messages to `User:`/`Assistant:` text plus a separate system prompt and
   passes sampling, stop and tools fields. The handler checks its policy engine
   only when configured and does not populate a tenant on this request.
2. The [manager](llm_plugin_manager.cpp#L392-L415) validates byte and sampling
   limits, admits work, then selects the default, an exact plugin name, or a
   plugin whose current model info matches the requested model. Its shared
   handle pins the plugin object through synchronous `generate`, not an
   immutable model generation. The [request and response](../../include/llm/llm_plugin_interface.h#L150-L299)
   carry prompt, model ID, optional system/adapter, sampling, stop, tools,
   cancellation and deadline, and response text, model, token counts,
   `success` and error; there is no finish-reason field. The manager returns
   the plugin result as-is. [Load/unload](llm_plugin_manager.cpp#L614-L626)
   uses the default plugin; [unload](llm_plugin_manager.cpp#L654-L672) uses
   the supplied ID for VRAM accounting but calls that plugin's unqualified
   unload. Neither the plugin handle nor logical ID alone proves a pinned
   model/tokenizer/adapter generation.
3. A direct caller can submit a copied `InferenceRequest` to
   [`AsyncInferenceEngine`](async_inference_engine.cpp#L215-L329), getting a
   future-backed handle and cancellation token. Private workers or an injected
   shared pool invoke a snapshot plugin; raw-pointer constructors use a
   non-owning shared pointer, whereas shared-pointer constructors retain
   ownership ([constructors](async_inference_engine.cpp#L47-L155)).
   [Tests](../../tests/llm/test_llm_single_model_integration.cpp#L175-L194)
   establish a direct test caller using a mock, not a deployed model-backed
   host. The separately injected enhanced engine is not this queue.

The modular build includes these sources under its LLM configuration
([sources](../../cmake/ModularBuild.cmake#L1309-L1326),
[server gate](../../cmake/ModularBuild.cmake#L1554-L1558)); the disabled build
and test-only paths do not demonstrate live inference. The
[`LlamaCppPlugin`](../llama_cpp/llama_cpp_plugin.cpp#L627-L638) advertises
chat, streaming, batching, LoRA and function calls, but flags are not proof
that a particular loaded model or request implements each behavior.
The [compiled API summary](../../ai_context/api_contracts/llm.md) describes
queued generation, interrupt and old-model completion guarantees more broadly
than these paths establish. The 2026-11-30 incremental developer-wiki snapshot
is not proof of current worktree behavior; source is authoritative here.

**Observed gaps, not completed guarantees:** regular
[`LlamaWrapper` generation](llama_wrapper.cpp#L3260-L3395) tokenizes
`request.prompt` only; the separate system prompt is sanitized earlier but is
not rendered into that input. The loop does not apply request stop sequences,
top-k, repetition penalty, tools or grammar; zero temperature/top-p are
replaced by defaults. The sampler
([source](llama_wrapper.cpp#L2505-L2600)) sorts only when `0 < top_p < 1`
and then picks the first candidate; it is not evidence of stochastic
temperature sampling. The reported prompt count is the actual tokenized
prompt, not a count for the omitted system text. Per-token vocabulary scanning
and sorting, and buffered HTTP streaming, are source-level cost risks, not
measured performance.

The wrapper returns an explicit failed response if required LoRA binding fails,
but the `THEMIS_LLM_ENABLED` [LlamaCppPlugin bridge](../llama_cpp/llama_cpp_plugin.cpp#L385-L405)
unconditionally sets `success = true` after a non-throwing wrapper return.
Both built-in HTTP inference and direct OpenAI handling serialize results without
checking `success`; OpenAI streaming discards the returned result and emits
`stop` plus `[DONE]`. The OpenAI non-stream formatter reports `stop` unless
tool calls exist, even for token-limit completion
([formatter](openai_compat_adapter.cpp#L207-L265),
[stream](../server/llm_api_handler.cpp#L2443-L2478)).
Thus exceptions and status-bearing failures are not equivalent, and the
response contract cannot currently distinguish EOS, length and decode error.

Async timeout monitoring can resolve a future while the plugin still runs
([monitor](async_inference_engine.cpp#L1350-L1383)); the
[callback wrapper](async_inference_engine.cpp) drops later
stream tokens rather than interrupting non-cooperative backend work. The
engine attaches its cancellation token and earliest deadline to the copied
request, so plugins that poll the request context can stop; no thread-kill or
hard synchronous deadline guarantee is provided. Async dedup is exact-only and
applies the current prompt policy before lookup. Its key includes trusted tenant
identity, the effective prompt and sampling/structured-output settings, the
policy snapshot, provider/model generation and requested loaded adapter
generation. Missing trustworthy model or adapter generation produces a miss,
and successful cache hits receive the current request's correlation identity.
Each file-backed image contributes its ordered path, byte length and SHA-256 of
the complete file contents. The engine hashes in a bounded streaming buffer,
validates that the file remained stable while hashing and does not use a
path-only fallback. If an image cannot be read or changes before the response is
stored, the request fails explicitly and the response is not cached.
This observation is separate from the enhanced-engine cache audit. See
[INF-C1–INF-C4](ROADMAP.md#inference-chain-contract-reconciliation) for
the remaining bounded corrections and fault tests; no real-model runtime
validation is implied.

### Wiki index to RAG: source-traced boundary

This is the separate `llm`-owned index path, not the current core LLM Wiki
plugin's in-memory query. A caller constructs
[`WikiIndexStore`](wiki_index_store.cpp#L109-L190) with borrowed secondary
index, vector index and embedding-provider references; all must outlive the
store and its in-flight calls. An optional
[`WikiRagSource`](wiki_rag_source.cpp#L63-L121) borrows an index reader and
can be supplied to a modular RAG host. The
[Phase B tests](../../tests/llm/test_wiki_index_store_phase_b.cpp#L83-L157)
construct real RocksDB/index managers with a deterministic embedding callback;
they skip when RocksDB cannot open. This does not establish deployed host
wiring or model-backed performance.

On writes, [`chunkToEntity`](wiki_index_store.cpp#L85-L99) maps chunk ID,
content, document/source metadata, line bounds and optional vector into a
generic `BaseEntity`. `SecondaryIndexManager::put` writes a relational key
derived from the configured table and chunk ID and commits its per-entity
primary/index batch ([source](../index/secondary_index.cpp#L1800-L1823),
[mapping](../index/secondary_index.cpp#L1864-L1903)). Wiki batch writes
perform those commits one chunk at a time; the subsequent vector update is
separate and failures are logged. The default table is `wiki_chunks`; this
contract contains no tenant or knowledge-entity scope. A table prefix or
chunk ID does not authenticate a caller.

On reads, BM25 and KNN supply candidate IDs and scores to fusion. The
[`WikiIndexStore` query](wiki_index_store.cpp#L368-L511) constructs fusion
documents with only those fields and does not reload the stored primary
entity. The [RRF fusion](../rag/hybrid_retriever.cpp#L213-L289) copies these
documents rather than fetching content; the query's in-process metadata maps
can fill document ID, section and path but not text or line bounds. Therefore
this path can return a matching chunk with empty text, including to
`WikiRagSource`, which copies `chunk.text` into the RAG candidate. After
restart the metadata maps are also empty until populated by new writes;
whether any particular deployment's data remains attributable needs actual
restart testing. The focused BM25 test
[checks ID and score](../../tests/llm/test_wiki_index_store_phase_b.cpp#L222-L242),
not returned content or source location.

The constructor logs index initialization failures before setting `ready_`
true ([source](wiki_index_store.cpp#L128-L190)); `isReady()` therefore does not
prove every selected backend initialized. Read failures may be logged and
fused as empty/partial input, while the RAG adapter reports success for the
resulting vector. The write and query interfaces lack entity authorization,
deadline and cancellation inputs. Status-bearing readiness, complete evidence
hydration and consistent index publication are proposed acceptance work,
not current guarantees.

Embedding-cache identity is derived from `doc_id` and content, not a model or
adapter revision ([source](wiki_index_store.cpp#L57-L61),
[cache key](wiki_index_store.cpp#L683-L695)). With persistent caching enabled,
the same material can reuse an embedding after a model change; optional legacy
lookup uses chunk ID alone. The query cache uses query text alone and has no
configured size bound; the chunk embedding cache's byte limit is disabled by
default ([configuration](../../include/llm/wiki_index_store.h#L120-L135)).
The query embedding lock covers the model call on a miss. These are
source-level correctness/resource risks, not measured regressions.

## Komponenten

### Database-native hybrid direction (design target; 2026-11-13)

ThemisDB prioritizes smaller local models and decentralized processing near
the data. Its llama.cpp integration is native inference, not merely a remote
provider adapter. This direction does not restrict every deployment to a fixed
parameter count or assume that a smaller model always matches a larger one.
Task quality must be measured for the selected model, quantization, hardware,
retrieval corpus, and context budget.

**Current evidence:** [`LlamaWrapper`](../../include/llm/llama_wrapper.h)
invokes llama.cpp and performs model-vocabulary tokenization;
[`generateRAG()`](llama_wrapper.cpp) uses the shared
[`prepareRAGRequest()`](../../include/llm/rag_helpers.h).
[`AgenticRAG`](../../include/rag/agentic_rag.h),
[`ReActAgent`](../../include/aql/aql_agent.h), and
[`AIOrchestrator`](../../include/llm/ai_orchestrator.h) already expose iterative
retrieval/tool/mode surfaces. Their presence does not establish uniform hard
budgets, safe execution of arbitrary tools, durable orchestration, or isolation.
RAG packing still uses estimated tokens; see the
[current retrieval/generation contract](../../docs/rag/API.md).

The following allocation is a proposal, not newly implemented behavior:

| Layer | Responsibility and authority |
|---|---|
| Database execution | QueryEngine/storage own plans, reads, indexes, authorization integration, and transaction commits. A model-generated query or tool call is untrusted input. |
| Native intelligence execution | Local llama.cpp generation/embeddings, prompt assembly, approved model/LoRA selection, and bounded retrieval/refinement/tool loops may run with the database. All consume explicit shared resource budgets. |
| Optional process/application coordination | Long-lived jobs, approval waits, cross-service effects, and recovery need their own durable state/authorization contract. They may be integrated or external; neither placement grants database privileges. |
| Framework interoperability | Python/.NET adapters expose supported operations without importing LangChain or another framework into core builds. |

### Proposed request lifecycle and safety boundaries

1. Authenticate and authorize at the owning boundary; resolve tenant, permitted
   collections/tools, locality, model/adapter, and finite request/session budgets.
2. Execute typed retrieval through QueryEngine and the common RAG provider;
   preserve source identity, revision and any supported read-consistency scope.
3. Rank/deduplicate evidence and budget the fully rendered prompt using the
   selected generation model's tokenizer, including templates, tools/history,
   output reservation and a safety margin.
4. Perform local inference. A bounded controller may propose another retrieval,
   select an allowlisted tool, or select an approved local model/LoRA; the
   trusted executor validates schema, arguments, permissions and remaining
   aggregate budget before each operation.
5. Return attributable output, an explicit insufficient-evidence outcome, or
   an error. A model/judge score is not a proof of factual correctness.
   Generated writes and external effects require a separately authorized,
   validated operation; generation itself is not a database commit.

Do not hold transaction locks across generation or human approval. Where
snapshot pinning is supported, bound its lifetime and report stale/expired
evidence; do not infer a global cross-shard snapshot from independent reads.
LLM planning supplies candidate requests, not a replacement for the trusted
query optimizer or authorization checks.

### Optional Agent Skill packages

The `agent_skills` module provides `SkillRegistry` read-only discovery from
explicitly configured filesystem roots. Refresh parses bounded `SKILL.md` YAML
frontmatter and reads the whole manifest under the combined size limit for its
SHA-256. `list()` returns metadata including that digest, while `load()` and
`readResource()` return instruction/resource content only after explicit
requests and reject a changed manifest. Resource digests identify the bytes
read, not an atomic package revision. `registerSkillTools()` optionally
adds `list_skills`, `load_skill`, and `read_skill_resource` to an existing
`ToolRegistry`; list entries include the manifest digest, and the active
`ModeSpec` allow/deny lists remain authoritative.

The opt-in C++ `bootstrapAgentSkillsHost()` helper configures and refreshes a
catalog and reports required versus optional startup failures. The HTTP server
process uses it at startup when LLM and HTTP support are built, retaining the
host until shutdown. Required failures stop startup; optional failures are
logged and leave the catalog unavailable. No refresh endpoint is wired. The
helper does not register tools, authenticate requests or start a listener.
Operators must protect configured roots; refresh is not authorization.
`SkillSelectionIssuer` additionally binds a trusted caller's selection to the
discovered package root and manifest digest, optionally including a resource
digest. It revalidates those bytes and rejects handles from another issuer;
it does not recheck policy or credential revocation. The host remains
responsible for authenticating the caller and enforcing current policy.
Neither component provides a network route or data-tool access.
`restrictToSkillMode()` builds a separate single-Agentic-mode pack by
intersecting its existing allow/deny rules with the three skill catalog tools;
it disables retrieval and never raises the configured token budget. This is
a C++ building block, not yet a server-wired authorization boundary. Hosts
must separately bound `OrchestratorContext::max_tokens`, which can override
the mode budget.
`registerSelectedSkillTool()` registers a delegated `load_skill` or
`read_skill_resource` for an exact issuer-validated selection. It accepts no
model-selected arguments and requires matching principal, tenant and mode,
exact tool and skill grants, a live host policy callback, and shared budgets.
The callback rechecks every grant before and after each bounded read; these
checks are snapshots, not atomic revocation synchronized with the host.
Resource selections additionally require an exact `skill.resource.read` grant
for `<name>/<normalized-relative-path>`. The host must bind policy checks to
the selected root and revisions and provide a request-scoped registry. Byte
charges occur after bounded registry reads, before returning content; they are
not physical-I/O admission. This adapter does not provide a server route,
credential service, or database authorization.
`SelectedSkillExecution` composes that adapter with the restricted mode and
an injected inference plugin for one manifest-only request. It fixes the
tenant, mode, token ceiling and deadline from trusted state, rejects reuse, and
discards late or policy-denied results. Backend interruption remains
cooperative. Failed inference is reported as an error without parsing or
dispatching its returned text. The execution is not yet attached to the server
or HTTP.
The shipped default Agentic mode does not allow `load_skill`; an operator must
explicitly allow it in a validated mode pack before this execution can start.

Skill text and resources are untrusted instructions, never permissions. The
registry rejects malformed or duplicate package metadata, symlinks, path
escapes, invalid UTF-8, and files over configured limits when observed during
its checks. Path checking and opening are not atomic against concurrent
replacement; configured roots, package contents and parent directories must
not be writable by untrusted users while the registry is in use. The registry
does not execute bundled scripts, persist packages in ThemisDB, select skills
with embeddings, or create an autonomous agent graph. Some packages can be
paired with separately registered native tools; `asset-impact-analysis` uses
the opt-in `analyze_asset_impact` executor, which requires host-bound graph,
edge-type, metric, and caller-scope configuration. The skill itself grants no
access. See [the Agent Skills catalog](../../config/agent_skills/README.md).
See the [skill interface contract](../../include/agent_skills/skill_registry.h) and
[LLM API contract](../../ai_context/api_contracts/llm.md).

The [Agent Skills extraction plan](ROADMAP.md#agent-skills-module-extraction)
places package discovery, validation and explicit loading in the separate
`themis_agent_skills` target; the optional ToolRegistry adapter remains in
`llm`. The existing C++ namespace is retained, but the registry and adapter
have separate header paths. Build matrix and release qualification remain open.

The [proposed Excerpt integration](../../docs/architecture/ADR-excerpt-knowledge-entities.md#skill-system-independent-modules-host-coordinated-integration)
defines two separate modules coordinated by the trusted host. Excerpt may store
an admitted skill identity/revision reference, but does not depend on the
registry; skills do not confer entity access. Loaded revisions, delegated
executor enforcement and shared provenance remain proposed. Existing RAG
handlers are not automatically constrained by delegation. The
[host-integration roadmap gate](ROADMAP.md#proposed-excerpt-and-skill-integration)
does not authorize package execution, generated package installation or
automatic knowledge publication.

### Locality, lifecycle, and failure domains

- Local model switching is an existing architectural concern, not something
  categorically excluded from the database. Remote/node routing requires an
  explicit deployment policy; local failure must not silently trigger cloud
  egress or a larger external model.
- Embedding encoder, generation model/tokenizer, and LoRA version are distinct.
  A generation-only change requires re-budgeting and cache/quality review,
  not automatically re-embedding an unchanged index.
- Admission control must cover query work, prompt prefill/decode, retries,
  iterative tools, and background training/indexing across CPU, RAM and VRAM.
  Source-level queue/quota helpers do not prove mixed-workload isolation.
- Inference unavailability must not disable ordinary database operations.
  An embedded shared-process backend still shares a crash/address-space
  failure domain; process isolation would require an explicit worker design.

Detailed acceptance work is in [the LLM backlog](FUTURE_ENHANCEMENTS.md) and
[the context-efficiency design](../rag/ARCHITECTURE.md). These proposals change
no existing API, plugin ABI, transaction guarantee, or deployment default.

### AdaLoRA, Multi-LoRA and tensor layers in the hybrid

These are architectural pillars, not incidental model-selection options:

1. **Retrieval supplies current evidence.** Source-backed facts, permissions
   and revisions stay in the database; an adapter is not a replacement for
   fresh, authorized retrieval.
2. **AdaLoRA specializes a frozen local base.** The current
   [native pipeline](../../include/training/adalora_training_pipeline.h)
   consumes bounded normalized samples, trains a block-sharded `output.weight`
   update from frozen-model hidden states/logits, exports GGUF and can request
   loading through the wrapper. This does not establish full-transformer
   fine-tuning, general domain-quality gains or signed deployment.
3. **Multi-LoRA serves approved specializations.**
   [MultiLoRAManager](../../include/llm/multi_lora_manager.h) manages adapter
   lifecycle and has actual llama.cpp load/apply calls. Multiple resident
   adapters, selecting one per request, applying several weighted updates to
   one context, and creating a fused artifact are different capabilities.
   The existing request field names one adapter; broader composition must
   be qualified per backend rather than inferred from the manager name.
4. **Tensor abstraction organizes and reduces artifacts/candidates.**
   [TensorMidLayer](../../include/tensor/tensor_mid_layer.h) handles
   adapter/package/fingerprint/shard scopes;
   [AdaLoraTTBridge](../../include/training/adalora_tt_bridge.h) exposes
   adapter-to-TT conversion, and
   [TensorRAGPipeline](../../include/rag/tensor_rag_pipeline.h) exposes
   retrieval-gate and layer handoffs. None alone proves direct compressed
   tensor execution in llama.cpp or expands its usable semantic context.

The proposed lifecycle is authorized samples -> bounded training -> evaluated,
versioned artifact -> explicit promotion -> request-pinned adapter/model ->
retrieval/context preparation -> inference -> monitored rollback if required.
Bind the base-model digest, tokenizer, target tensors/shapes, adapter revision,
rank/scaling and any composition weights; tensor artifacts additionally bind
layout/dtype/decomposition profile and approximation error.

Freeze adapter identity for a request or explicitly define a safe transition.
Mid-generation switching cannot assume old KV/prefix states remain valid:
invalidate/re-prefill or demonstrate backend-specific equivalence. Pin loaded
artifacts until in-flight use ends, reject incompatible/revoked adapters, and
partition caches by the actual model/adapter composition. Required-adapter
application failure is not permission to silently use the base model.
The current `batchInferenceMultiLoRA()` marks requests failed when an adapter
is missing or `applyLoRA()` fails
([implementation](multi_lora_manager.cpp#L1174),
[model-dependent test](../../tests/llm/test_lora_adapters.cpp)).
This source-level failure branch does not prove cache invalidation or safe
concurrent unload and inference.

Training runs separately from latency-sensitive request threads and competes
under shared admission budgets; the current pipeline requires a dedicated
wrapper, not concurrent inference on its training context. Promotion, signing
and authorization differ by training path: the snapshot-provenance flow below
must not be generalized to all AdaLoRA exports.

Use the [training plan](../training/FUTURE_ENHANCEMENTS.md) and
[tensor plan](../tensor/FUTURE_ENHANCEMENTS.md) for missing end-to-end gates.
RAG, adapters and tensor representations are complementary; compare them in
controlled ablations instead of assuming their gains add up.

### AdaLoRA publication and consumption boundary

The direct HTTP POST and job-status routes in
[HttpServer](../server/http_server.cpp) now return 503 instead of inventing a
queued job. Four focused loopback HTTP tests passed in an independently linked
binary using existing libraries; a clean CTest build remains outstanding.
The separate [LoRAApiHandler](../server/lora_api_handler.cpp#L448) can call
an injected orchestrator with a snapshot dataset or inline records; its
construction and dependency wiring were not found in the inspected `src`
server composition. A handler declaration is not evidence that the route is
published. Neither inspected snapshot selector nor native provider enforces the
required tenant/domain owner identity.

The [orchestrator](lora_framework/lora_orchestrator.cpp#L778) owns local
versioned artifact files and in-memory job/version maps. Its injected backend
returns GGUF and safetensors paths; validation, optional snapshot re-verification
and policy-controlled signing precede local completion. Registration failure is
reported as `registered=false` even when the job is completed. This means
local artifact completion, runtime residency and cluster activation are
different outcomes. Its worker count is bounded, but the inspected enqueue path
has no queue-capacity check and queued items retain training data.

Artifact finalization rejects malformed or empty GGUF, zero tensor descriptors,
non-LoRA `adapter.type`, missing architecture, mismatched adapter/base identity,
and provenance that fails the configured verification policy. The adapter ID
and each base-model identity field present in the validated safetensors metadata
must match the GGUF metadata. The GGUF parser
reads metadata and tensor descriptors with `no_alloc=true`; it does not read or
authenticate tensor bytes. The final GGUF file hash is recorded only in the
local convenience manifest, so neither that hash nor signed GGUF metadata proves
that converted tensor bytes are equivalent to the signed safetensors tensors.
Any future Raft manifest must bind the downloaded file digest for transfer
integrity, while converter-output equivalence remains a separate admission
requirement.

[MultiLoRAManager](multi_lora_manager.cpp) rejects same-ID registration
conflicts using canonical path, SHA-256, base, scale and load options. It hashes
the file under its mutex, including at model binding; the files and parent
directories must remain immutable and trusted, and latency impact is unmeasured.
Native context updates reject an adapter bound to a different model instance;
rebinding to another model or generation fails while tracked contexts still use
the old binding. Callers must detach those contexts or invalidate bindings only
after model teardown and backend quiescence. This is not a request lifetime pin.
While a native attachment is tracked, explicit unload (including forced unload),
TTL/LRU/resource-aware eviction and GPU migration reject or skip that adapter.
The regular and speculative wrapper paths and the batch method use native
attach/detach. Explicit `removeLoRA()`, direct context operations and
`invalidateModelBindings()` are not fenced by this protection. The batch API
borrows its context. It cooperatively checks cancellation/deadlines between
backend calls and attempts to synchronize and detach on normal and exception
exits; backend decode is not preempted and a failed detach cannot be repaired
automatically. Callers must serialize teardown and context use, including on failure. This
partial adapter-residency guard does not own the manager, model or context and
does not establish request-lifetime pinning.
On 2026-12-07, an independently linked Windows Debug focused executable using
the current manager and test objects plus existing build libraries passed all
30 `LoRAAdapterTest` cases with `models/default.gguf`. The model-dependent
binding case loaded two model instances and a generated compatible GGUF LoRA,
checked wrong-model and active-rebind rejection, then detached and rebound.
This is not a clean CMake rebuild, concurrency/lifetime qualification, or
distributed serving evidence.
Batch inference now copies adapter information instead of retaining a raw slot,
but does not pin the adapter or model while inference runs. Callers must
serialize lifecycle and context operations through backend quiescence. Safe
concurrent unload/use therefore needs evidence. In
[LlamaWrapper](llama_wrapper.cpp) now rejects response-cache enablement until
trusted tenant identity and model/adapter lifecycle fencing are established.
The standalone [response cache](llm_response_cache.cpp) performs semantic
similarity without an exact tenant/model/adapter metadata partition and
requires external isolation. Cache-hit authorization and freshness across
revoke/replacement remain requirements before wrapper caching can be restored.

**LoRA distribution status:** `lora_manifest_rpc` now wires the strict
`AdapterManifestCommand` stream into a per-shard `RaftShardManager` consumer.
Owner publication verifies that all manifest CAS descriptors exist and match
their stored digest, size, chunk count and Merkle root, then returns only
commit/apply evidence. Consumer reconciliation is a separate path: the pinned
static federation authorizes one exact tenant/domain/adapter/base-model tuple,
the follower reads the owner's committed projection over mTLS, streams every
blob into local CAS with bounded memory, verifies the complete blob set,
retains the owner version, proposes a consumer `follow`, waits for local apply,
and activates the serving GGUF through the live orchestrator registrar.

Publication, follow application and activation remain distinct gates. The
server does not expose a verified CAS digest until the shard has a durable
publication grant, and client streams reject identity, framing, declared-size,
digest, timeout and overrun failures. The consumer only creates its onward
publication grant after runtime activation succeeds. This path intentionally
has no compatibility or migration branch.

The owner and consumer state machines do not treat commit/apply alone as
activation. After local runtime loading, the host emits a `loaded` receipt and
an explicit `activate` command, and only an `ACTIVE` projection authorizes
further blob serving. The integrated host currently accepts this only for a
single local voter; multi-voter receipt collection is not synthesized and
remains an explicit qualification requirement.

`MultiLoRAManager` loads a candidate replacement into a staged slot while the
previous adapter remains request-admissible. `applyLoRA()` cannot select the
staged slot. The orchestrator admits the staged replacement only after the Raft
activation proof, and discards/restores the staged state on receipt, activation
or runtime-admission failure. This avoids exposing a PUBLISHED adapter and
preserves the prior serving version during failed activation attempts.

Native `AdaLoRATrainingPipeline` output is still a local GGUF/checkpoint path;
the strict Raft command currently requires both signed portable safetensors and
serving GGUF. Therefore native training is validated for local
training/Multi-LoRA serving, while the production Raft handoff currently uses
the orchestrator PEFT artifact path. Multi-process mTLS, restart/replay and
throughput qualification remain operational evidence requirements rather than
claims supplied by this integration.

## Schnittstellen

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Embedded inference | [`EmbeddedLLM`](../../include/llm/embedded_llm.h) | Configure model/runtime access and expose generation/embedding callbacks and methods. |
| Async execution | [`AsyncInferenceEngine`](../../include/llm/async_inference_engine.h), [`InferenceHandle`](../../include/llm/inference_handle.h) | Submit/manage asynchronous requests and represent request completion/cancellation state. |
| Backend and routing | [`ILLMPlugin`](../../include/llm/llm_plugin_interface.h), [`LLMPluginManager`](../../include/llm/llm_plugin_manager.h), [`ModelRouter`](../../include/llm/model_router.h) | Register/select backend plugins and route model requests. |
| Prompt and stream formatting | [`PromptPolicy`](../../include/llm/prompt_policy.h), [`StreamingHandler`](../../include/llm/streaming_handler.h) | Apply prompt rules; helper formats SSE/chunk strings and adapts a callback to a supplied sink. |
| Embedded stream callbacks | [`EmbeddedLLM`](../../include/llm/embedded_llm.h) | Pass generated text through callbacks and optionally format callback values as SSE. |
| Runtime resources | [`RuntimeSlotManager`](../../include/llm/runtime_slot_manager.h), [`SharedWorkerPool`](../../include/llm/shared_worker_pool.h), [`TokenQuotaManager`](../../include/llm/token_quota_manager.h), [`GPU memory manager`](../../include/llm/gpu_memory_manager.h) | Own exact provider-created runtimes, pin use during inference, schedule TBB work, and expose token/GPU controls. |

## Datenfluss

1. A caller submits through an embedded or asynchronous inference interface.
2. Where wired, prompt policy and routing determine whether and where the request proceeds; async execution uses worker-pool and request-management components.
3. The selected engine/plugin performs inference. `EmbeddedLLM::generateStreaming` supplies a callback to the inference request; `generateStreamingSSE` formats callback values through `LlamaWrapper::formatStreamTokenAsSSE`.
4. Backend status and request completion are returned through the corresponding synchronous result, handle, or callback.

For slot-aware generation, routing terminates at an exact
`runtime_slot_id` and model identity. The manager acquires that slot for the
call, holds a `RuntimeSlotUse` guard through backend execution, and releases it
before unload is permitted. Missing or mismatched slots fail closed. Subagent
factory, `AsyncInferenceEngine`, enhanced inference and LoRA activation use this
boundary directly; they do not wrap a slot in a borrowed shared plugin alias.

See [`embedded_llm.cpp`](embedded_llm.cpp), [`async_inference_engine.cpp`](async_inference_engine.cpp), [`llm_plugin_manager.cpp`](llm_plugin_manager.cpp), and [`model_router.cpp`](model_router.cpp). The sequence is configurable; not every request traverses every listed component.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Caller
    participant Interface as Embedded or async interface
    participant Engine as Selected engine or plugin
    Caller->>Interface: submit inference request
    Interface->>Engine: execute configured request
    Engine-->>Interface: result or completion status
    Interface-->>Caller: result, handle state, or callback
```

**Kurzinterpretation:** The diagram summarizes the common inference boundary.
Routing, prompt policy, worker-pool use, and callback delivery depend on the
selected API and wiring; this is not a claim that every request traverses every
listed component.

`AIOrchestrator` consumes the shared `rag::RAGProvider` through its injected
`QueryEngine` for retrieval-enabled RAG modes. Retrieval-enabled YAML `agentic`
modes run that same RAG path before the existing tool-call parser/dispatcher;
typed retrieval errors fail the run rather than becoming evidence. The
orchestrator receives authorization, deadline and cancellation only through the
per-call `OrchestratorContext::retrieval_execution`, not from YAML fields.
Application startup injection and tenant/row-level policy remain caller
responsibilities and are not established by this module-level path.

The HTTP route `GET /api/v1/llm/stream` is owned by
`LLMApiHandler::handleStreamInference`. It collects SSE events in a string and
returns a `http::string_body` response after generation completes; it does not
use `StreamingHandler` or write each event to the network as generated. The
route currently accepts `prompt`, `request_id`, and `max_tokens` query
parameters; `max_tokens` defaults to 512 and accepted values are capped at
4096. No dedicated streaming configuration or transport cancellation/
backpressure contract was verified.

The same handler exposes OpenAI-compatible `POST /v1/chat/completions`
streaming when the request body sets `stream: true`. It assigns an inference
callback that appends OpenAI-compatible SSE chunks, then returns the buffered
complete response with a final chunk and `[DONE]`; inference exceptions return
JSON errors. This path also does not write chunks incrementally to the network.
`AsyncInferenceEngine` cancellation/deadline controls apply to requests
submitted through that engine; these synchronous HTTP streaming paths do not
submit through it.

## Fehlerpfade und Resilienz

- Invalid prompt-rule regex/configuration is rejected when rules are installed.
- Missing model/plugin, model-load errors, backend failures and successful empty
  output should be distinguishable; some current consumers do not preserve
  the provider status (see INF-C2 above).
- Async queue, deadline, cancellation, and resource exhaustion affect request completion; callers must inspect the result/status.
- `EmbeddedLLM` propagates missing-model, callback, and invalid-vector failures; it never substitutes synthetic embeddings.

## LoRA training-data snapshot provenance (WP H)

LoRA/AdaLoRA adapters trained through
`LoRAOrchestrator::createAdapterFromSnapshot()` carry a hash-only fingerprint
of the records read for training. Signing depends on the configured policy.
The training data itself is not written into adapter metadata. This is not
yet a reproducible snapshot guarantee under concurrent writers.

- **Snapshot source and guarantee**
  (`include/llm/lora_framework/training_snapshot.h`).
  - Records live in `MVCCStore` under
    `lora_tenant_ds:v2:<hex tenant_id>:<hex collection>:<record_key>`, where each
    component is the lowercase hexadecimal encoding of its UTF-8 bytes.
    Tenant IDs must be nonempty valid UTF-8, at most 256 bytes, without ASCII
    control characters. No old unscoped key or selector fallback is provided.
    The reader is constructed with an explicit tenant and rejects selectors
    and fingerprints for another tenant before acquiring a pin.
    Each value is a JSON sample (`input`/`output`/`context`); an empty value
    is a tombstone.
  - `TrainingSnapshotReader::capture()` takes one fresh HLC tick T, pins T,
    then reads every key at T: the newest version with `ts <= T`, in
    ascending key order, up to `limit` records.
  - Before submission, `createAdapterFromSnapshot()` rejects any dataset
    conversion that skips a fingerprinted row or returns a different record
    count; it attempts to release the pin and records an unconfirmed lease for
    operator follow-up instead of training on an un-fingerprinted subset.
  - AQL reads (`LoRADatasetLoader::load`) see live data and cannot be pinned
    to T, so they are not used for snapshot-bound jobs.
  - Each capture or verification uses one RocksDB sequence for both key
    enumeration and version reads, but verification takes a new sequence.
    Key enumeration and selected records each have a 64 MiB accounted-byte
    limit; the key and version scans visit at most 10 million physical entries
    in total. Exceeding a limit
    fails the read without partial rows. These bounds exclude allocator overhead,
    RocksDB internals, later JSON materialization and blocking I/O duration.
    Transactions can allocate a timestamp ≤ T and commit after capture or
    even after the pre-signing re-verification. That check detects only changes
    visible at its execution; it cannot fence later commits. Pins prevent
    participating GC, not backdated or delayed writes.
- **Fingerprint.**
  - Merkle root (SHA-256) over leaves
    `0x00‖len‖collection‖len‖key‖u64be(version_ts)‖sha256(value bytes)`,
    sorted by key. Inner nodes are `SHA256(0x01‖L‖R)`; an odd node is
    promoted unchanged.
  - The fingerprint also includes `tenant_id`, `record_count`, the version 2 canonical selector JSON
    and its SHA-256, `split_seed` and `holdout_fraction`.
- **GC retention** (`include/storage/mvcc_snapshot_pins.h`).
  - `MVCCSnapshotPinRegistry` stores leases durably under
    `__mvcc_snapshot_pin__:<lease>`.
  - Pin recovery fails if its storage scan fails, rather than exposing a
    partial registry. Snapshot scan failures return no rows or fingerprint.
    If a failed capture or verification cannot release its newly acquired
    pin, its lease ID is returned and the orchestrator records it as
    `snapshot_unreleased_lease_id` for operator follow-up. Admission and
    worker failures also report an unconfirmed release before the job becomes
    terminal. Jobs retain the reader that acquired the pin even when the
    configured reader is replaced. Training cancellation is cooperative and
    waits for pin cleanup; publication is not interruptible. `waitForJob`
    waits for a terminal state or the requested timeout and rejects
    non-terminal jobs without managed workers instead of waiting indefinitely.
  - When the registry is attached through
    `MVCCStore::setSnapshotPinRegistry()` (the HTTP server does this), all
    GC paths keep the version visible at every pinned timestamp:
    `gcVersionsBefore`/`gcAllBefore`, `MvccCleanupHandler`,
    `MVCCChainPruner::pruneKey`.
  - Victim selection (`MVCCStore::selectGcVictims`) runs under the registry's
    shared GC guard. `acquire()` takes that guard exclusively, so a pin and a
    concurrent GC cannot race.
  - All stores on the same RocksDB wrapper share a registry fixed at first
    binding or observation. Replacement, detachment, and access after expiry
    are rejected. External GC paths must use the same registry. A pin database
    wrapper rejects a second live persistent registry.
    Stores sharing data also require a coordinated HLC; the registry does
    not fence independent clocks or explicitly backdated writes.
    Direct `deleteVersions` calls acquire
    the guard themselves; the pruner holds it across selection and deletion.
  - A pin cannot bring back versions that were already pruned. New capture
    issues its timestamp and publishes its pin under the same GC interlock.
    Snapshot-backed training rejects absent or in-memory pins.
    Verification with `acquire_pin=true` fails when no registry is
    bound. Persistent pin acquisition and release use synchronous WAL.
  - The lease of a successful job is kept and recorded in the artifact
    (`snapshot_lease_id`); `releaseSnapshotPin()` frees it.
- **Metadata binding** (`include/llm/lora_framework/adapter_provenance.h`).
  - The `themis.training.snapshot.*` keys are `tenant_id`, `collection`, `hlc_ts`,
    `query`, `query_sha256`, `record_count`, `merkle_root`, `split_seed`,
    `holdout_fraction` and `pinned`.
  - These keys are written to the safetensors `__metadata__`, then signed in
    C++.
  - Metadata rewriting closes the source before replacing it, including on
    Windows, and rejects copy or close errors. Callers must serialize changes
    to the file and its temporary sibling.
  - The `themis.provenance.*` keys are `canonical_json`, `canonical_sha256`,
    `signature` (hex), `key_id` and `alg`. The canonical JSON covers every
    `themis.*` key except `themis.provenance.*`, including
    `themis.adapter.sha256_tensors`, as a string map with sorted keys and no
    whitespace.
  - The GGUF is produced afterwards by the existing converter, which passes
    all `themis.*` keys through. The canonical payload is embedded because
    GGUF stores some keys as u32/f32.
- **Verification.**
  - Safetensors import verifies the signature and the tensor hash
    (`AdapterSignaturePolicy::require_signed_imports`).
  - GGUF hot-load checks the signature and that the GGUF KV exactly matches
    the payload, via `MultiLoRAManager::setAdapterMetadataVerifier`
    (`require_signed_hot_load`).
  - All policy flags default to `true` (fail closed). An invalid signature is
    always rejected.
  - Regeneration always fails closed: the adapter registry is not tenant-scoped.
    The artifact tenant is never accepted as a caller identity. HttpServer's
    training route and standalone handler reject both snapshot and inline
    training requests until verified tenant context and owner authorization are
    wired; no HTTP job is created or polled.
- **Known gaps.**
  - The tenant argument is a namespace, not authentication or authorization.
    Trusted callers must authorize collection and adapter access independently.
    The adapter/job registry is not tenant-scoped; snapshot scoping alone does
    not make the orchestrator safe for mutually untrusted tenants.
  - Reader-generated pins use a prefix-disjoint, hex-encoded tenant owner
    namespace; `releasePin(lease_id)` compares that prefix and deletes under
    the registry lock (durably for persistent registries). Readers for the
    same tenant share a namespace.
    Owner tags are not authentication: caller authorization and privileged
    direct registry access remain necessary. Old unmarked pins are not released
    by readers and require separate privileged operational cleanup.
    The pin and HTTP training/job gate changes have not been built or tested.
  - Durable reproducibility across concurrent writes requires a commit barrier
    or an equivalent durable snapshot contract, including all writer paths.
  - GGUF tensor bytes are not covered by the signature; only the safetensors
    tensor hash is signed, and the manifest records `gguf_sha256`.
  - Direct local orchestrator workflows can still train from inline/AQL data
    without a snapshot reference; those artifacts are not eligible for
    distributed publication. The HTTP handler rejects inline samples because
    it has no verified tenant context, and rejects job polling until a
    tenant-scoped job registry is available.

### Snapshot tenant change: local verification (2026-12-02)

The shared worktree was not reset and no shared build directory was used.
The scoped C++ impact search was textual, not semantic: CppTools and
`tool_search` were unavailable. The search covered C/C++ sources, headers,
tests, benchmarks and tools for `SnapshotSelector`, `TrainingSnapshotReader`,
`createAdapterFromSnapshot`, and `regenerateAdapter`; generated Doxygen is
not an API authority.

The following commands use the existing vcpkg installation read-only and an
isolated `F:` build. The Visual Studio setup printed environment errors;
CMake applied its direct MSVC path fallback and configured successfully.

```powershell
& $env:ComSpec /c 'set VSCMD_SKIP_SENDTELEMETRY=1 && call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" & cmake --preset vscode-windows-release -B F:/themis-snapshot-tenant-20261202-1524 -DVCPKG_MANIFEST_MODE=OFF -DTHEMIS_AUTO_BOOTSTRAP_DEPS=OFF -DTHEMIS_ENABLE_COMPILER_CACHE=OFF -DTHEMIS_ENABLE_GPU=OFF -DTHEMIS_ENABLE_VULKAN=OFF -DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_BENCHMARKS=OFF -DTHEMIS_TESTS_EXCLUDE_FROM_ALL=ON'
& $env:ComSpec /c 'set VSCMD_SKIP_SENDTELEMETRY=1 && call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" & cmake --build F:/themis-snapshot-tenant-20261202-1524 --target module_llm_test_lora_training_snapshot_provenance_focused module_server_test_lora_api_handler_focused_focused --parallel 4'
ctest --test-dir F:/themis-snapshot-tenant-20261202-1524 -R 'test_lora_training_snapshot_provenance_LlmFocusedTests|test_lora_api_handler_focused_server_FocusedTests' --output-on-failure --timeout 120
& $env:ComSpec /c 'set VSCMD_SKIP_SENDTELEMETRY=1 && call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" & cmake --build F:/themis-snapshot-tenant-20261202-1524 --target module_llm_test_lora_training_snapshot_provenance_focused module_server_test_lora_api_handler_focused_focused --parallel 8'
ctest --test-dir F:/themis-snapshot-tenant-20261202-1524 -R 'test_lora_training_snapshot_provenance_LlmFocusedTests|test_lora_api_handler_focused_server_FocusedTests' --output-on-failure --timeout 300
```

The first focused target build required 1,382 steps and was stopped; CTest then
attempted its on-demand build and the first test timed out after 120 seconds
before execution. The second test was stopped during its on-demand build.
The resumed eight-worker build succeeded and CTest reported 2/2 targets passed.
The server executable contained zero tests, so that target is not test
evidence. The LLM process completed successfully, but its wrapper suppressed
individual GoogleTest results. A subsequent direct filtered execution passed
47 LLM cases, including cross-tenant isolation and rejection of unscoped or
tampered selectors. A manually linked handler executable using a matching
GoogleTest registry ran 16 tests successfully, including the missing-tenant
503 case. Four HTTP tests against a separately linked mixed build yielded one
pass and three failures; neither run is clean HTTP-server qualification.
The five changed LLM/server implementation and
test translation units were compiled directly from the isolated
`compile_commands.json` with the following command (not a link or test):

```powershell
@'
import json, os, subprocess, sys
root = 'F:/themis-snapshot-tenant-20261202-1524'
items = json.load(open(root + '/compile_commands.json', encoding='utf-8'))
names = {'training_snapshot.cpp', 'lora_orchestrator.cpp', 'lora_api_handler.cpp', 'test_lora_training_snapshot_provenance.cpp', 'test_lora_api_handler_focused.cpp'}
failed = False
for item in items:
    if item['file'].replace('\\', '/').rsplit('/', 1)[-1] not in names:
        continue
    os.makedirs(os.path.dirname(item['output']), exist_ok=True)
    print('COMPILE', item['file'], flush=True)
    rc = subprocess.call(item['command'], cwd=item['directory'], shell=True)
    print('RESULT', rc, flush=True)
    failed |= rc != 0
sys.exit(1 if failed else 0)
'@ | & $env:ComSpec /c 'set VSCMD_SKIP_SENDTELEMETRY=1 && call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" & python -'
```

## Nicht-Ziele

- Owning HTTP/gRPC/WebSocket endpoint behavior.
- Owning search fusion/ranking or RAG retrieval candidate generation.
- Owning durable storage semantics for state/cache backends.
- Guaranteeing GPU availability, distributed inference, or a specific performance envelope for every build.

### Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| Search reranking | Search exposes an injected LLM reranker/backend interface; see [search architecture](../search/ARCHITECTURE.md) and [`search/llm_reranker.h`](../../include/search/llm_reranker.h). |
| Storage-backed state | LLM sources include storage interfaces for selected persisted state/model paths; see [storage architecture](../storage/ARCHITECTURE.md). |
| Query LoRA functions | `query/functions/lora_functions.cpp` obtains `ILoRAOrchestrator` through the lightweight factory API. The full LLM module implements `initializeLoRAOrchestratorFactory()`, and `main_server.cpp` calls it before serving requests when LLM support is enabled. Query-only/API-only builds without that provider return the functions' explicit unavailable-provider results. See [query architecture](../query/ARCHITECTURE.md) and [`llm_factory.h`](../../include/themis/llm/llm_factory.h). |

## Verweise

- [Module README](README.md) · [API contract](API.md) · [module roadmap](ROADMAP.md)
- [`llm_api_contract.h`](../../include/llm/llm_api_contract.h) · [`embedded_llm.h`](../../include/llm/embedded_llm.h) · [`llm_plugin_interface.h`](../../include/llm/llm_plugin_interface.h)
