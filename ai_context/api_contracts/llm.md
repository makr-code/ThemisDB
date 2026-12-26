---
Author: "ThemisDB Team"
Created: "2026-10-29"
Last Updated: "2026-12-14"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM Module Contract

Datum: 2026-12-07
**Status:** Active  
**Module:** llm (LLM inference, model switching, context mgmt)  
**Primary:** include/llm/inference_engine.h, src/llm/ROADMAP.md

## Public API Surface

`prepareAdapterArtifacts()` streams two expected-digest files to the local
adapter CAS and returns byte-derived manifest descriptors only. It does not
perform artifact admission, pin content, establish authority or publish.
See [the module API](../../src/llm/API.md#local-adapter-artifact-preparation)
for failure and retention limits.
`prepareArtifactsWithSignedPortable()` requires the signed v1 tensor-descriptor,
metadata and tensor-data binding before that preparation. The signing helper,
bounded profile, source immutability and authority limits are in the same
module API.

### Query LoRA orchestrator provider

`initializeLoRAOrchestratorFactory()` is implemented by the full LLM module and
registers a shared `LoRAOrchestratorAdapter` for Query's built-in LoRA AQL
functions. `themis_server` calls it during startup when `THEMIS_ENABLE_LLM` is
enabled, before accepting requests. Other hosts using the full module must
initialize the factory before query execution; a host-specific provider may be
registered afterward because initialization replaces any earlier registration.
The lightweight API-only module does not provide the concrete initializer.
Without a registered provider, `createLoRAOrchestrator()` returns `nullptr` and
the AQL functions return their explicit unavailable-provider result. Factory
registration and lookup are synchronized; the callback runs outside the lock.

### RAG knowledge and generation boundary

Knowledge retrieval is owned by `rag::RAGProvider`, not by an LLM backend.
See [the common RAG contract](../../docs/rag/API.md). AQL and YAML consumers can
retain an existing QueryEngine with `setQueryEngine()`. Both llama.cpp wrappers
use `llm::prepareRAGRequest()` for shared sanitization, templates and estimated
context budgeting; GPU/attention configuration stays in the inference provider.
The existing `ILLMPlugin` vtable and `RAGContext` layout are unchanged.

| API | Namespace | Input Contract | Output Contract | Errors | Thread-Safety | Ownership/Lifetime | Notes |
|---|---|---|---|---|---|---|---|
| `createInferenceEngine()` | `themis::llm` | Backend type (ONNX/Llama/HF), model spec | std::unique_ptr<IInferenceEngine> | ModelNotFoundError, InitError if GPU unavailable | 🔒 Single-threaded factory call | Caller owns returned pointer; valid for lifetime of use | P0; Phase 2 complete |
| `embed()` | `themis::llm::IInferenceEngine` | Text (1-4K UTF-8), options (timeout, batch-size) | std::vector<float> (embedding, dim 384/768/1024 per model) | InputValidationError, TimeoutError, OOMError | ✅ Multi-call-thread-safe (one engine per thread recommended) | Embedding owned by return; caller may modify | P0; GATE-LLM-01 ≤100µs |
| `embedBatch()` | `themis::llm::IInferenceEngine` | Vec<string> (1-1K items), batch options | Vec<Embedding> (same order as input), may be cached | TimeoutError (batch-level timeout), InputError | ✅ Thread-safe (serialized via internal queue) | Embeddings borrowed; valid for ~1min or next call | P0; GATE-LLM-02 ≤50µs/item |
| `generateText()` | `themis::llm::IInferenceEngine` | Prompt (UTF-8, ≤8K tokens), generation config | std::string (generated text, at most max_tokens) | GenerationTimeout, ContextLimitExceeded, HallucinationFilter triggered | ✅ Thread-safe (async queue internal) | Text owned by return; immutable copy safe | P1 (slower path); defaults 30s timeout |
| `switchModel()` | `themis::llm::IModelRouter` | Target model name (registered via registry) | void (engine reloads in background, serves old model during reload) | ModelNotRegisteredError | 🔒 Single-writer per router instance | N/A (mutation); no references affected | Internal; P2 (rare admin op) |
| `getModelInfo()` | `themis::llm::IModelRouter` | Model name (or null for current) | ModelMetadata (dim, context_size, supported_tasks) | NotFoundError | ✅ Lock-free (immutable metadata) | Metadata borrowed; valid for app lifetime | P1; utility |
| `modelRegistry()` | `themis::llm` | N/A (accessor) | IModelRegistry* (borrowed, global) | None | ✅ Lock-free accessor | Global registry; append-only after init | Internal API |
| `contextManager()` | `themis::llm::IInferenceEngine` | N/A (accessor) | IContextManager* (borrowed) | None | ✅ Provides ref to context controller | Borrowed ref; valid for engine lifetime | Internal; context is stateful |
| `cancel()` | `themis::llm::IInferenceEngine` | CancellationToken (or call without param) | void (inference aborted, partial result may be available) | None | ✅ Thread-safe (signal-based) | N/A (cancellation only) | P0 (interrupt path) |

### Versioned model capability selection

`ModelCapabilityManifest::fromJson()` and `ModelSelectionProfile::fromJson()`
are strict v1 parsers. Unknown fields, malformed digests, schema mismatch,
invalid resource topology, duplicate set values and stale manifests are
rejected. `ModelRouter::select()` uses a pinned candidate set and host
generation; a matched rule only constrains policy and never authorizes an
out-of-profile target or fallback. Unsupported model, tokenizer, license,
locality and resource/deadline requirements return a typed `ModelSelectionDecision`.
Identical validated inputs produce the same plan and SHA-256 decision digest.

The existing `ILLMPlugin` vtable and `LLMCapabilities` layout are unchanged.
`ILLMPluginCapabilityExtensionV1` is a separately versioned, source-recompiled
extension interface. Plugin implementations lacking it remain outside
profile-aware selection, without synthetic legacy capability values or alias
behavior. Phase 1 plans are decisions only and must not be used to load models
until the exact Phase 2 placement/reservation contract is implemented.

### Optional Agent Skill package API

`themis::llm::SkillRegistry` is an opt-in, read-only filesystem catalog. Call
`refresh()` to scan configured roots, then `list()` to obtain metadata including
the manifest digest. `load(name)` reads one `SKILL.md` instruction body; `readResource()`
reads a package-relative UTF-8 text file. Metadata, instructions and resources
are bounded by explicit `SkillRegistryOptions` limits. Refresh returns metadata
only but reads the whole manifest under the combined frontmatter and instruction
limit and records its SHA-256. Per refresh, `max_entries_scanned` defaults to
4,096 immediate entries and `max_total_manifest_bytes` to 64 MiB across all
roots; non-directory entries count toward the former. Both are configurable.
Exceeding either returns `ERR_LLM_SKILL_SCAN_LIMIT` and preserves the previous
snapshot. A manifest is read once, including its body; zero body-byte I/O is
not provided. The new fields are appended to `SkillRegistryOptions`, so
existing aggregate initializers may omit them after recompilation; prebuilt
consumers must be rebuilt because the public struct layout changes. Existing
catalogs above either default now fail refresh unless the host explicitly
raises the relevant budget. Hosts supplying the shared error-registry
implementation must register the new scan-limit code as well. Load and
resource reads reject a changed manifest.
`readResourceWithRevision()` returns manifest and resource digests for the bytes
read; resource contents are not pinned across calls. Refresh publishes a
complete snapshot atomically; failed refresh preserves the last successful
snapshot. Path validation and opening are not atomic against concurrent
filesystem replacement: roots, package contents, and their parent directories
must not be writable by untrusted users while the registry is in use.
Initial opt-in guidance packages and host integration steps are documented in
[`config/agent_skills/README.md`](../../config/agent_skills/README.md).

`registerSkillTools()` optionally registers `list_skills`, `load_skill`, and
`read_skill_resource` in the existing `ToolRegistry`. List entries and load
output include `revision_sha256`, and resource output includes `manifest_sha256` and
`resource_sha256`; these do not establish an atomic package revision.
Calls continue to pass
through its active `ModeSpec` tool allow/deny checks. Skills cannot grant
permissions, execute scripts, access database state, or commit effects. Errors
use these distinct codes: `ERR_LLM_SKILL_NOT_FOUND`,
`ERR_LLM_SKILL_INVALID_METADATA`, `ERR_LLM_SKILL_DUPLICATE_NAME`,
`ERR_LLM_SKILL_SIZE_LIMIT`, `ERR_LLM_SKILL_PATH_ESCAPE`,
`ERR_LLM_SKILL_IO_FAILED`, `ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED`, and
`ERR_LLM_SKILL_INVALID_CONTENT`. Discovery entry or aggregate manifest-byte
budget exhaustion uses `ERR_LLM_SKILL_SCAN_LIMIT`.

The production HTTP host has a separate, opt-in read-only catalog surface:
`THEMIS_AGENT_SKILLS_ROOT` supplies an absolute operator-owned root, which
`HttpServer` scans during construction and fails closed if configured scanning
fails. `GET /api/v1/llm/skills` lists metadata; `POST /api/v1/llm/skills/load`
accepts a selected name and exact manifest digest.
Both require the general `llm` access gate and explicit `llm.skill.list` or
`llm.skill.read` policy on the catalog or exact skill resource. The authenticated
principal and optional tenant are sourced from authorization, never from
request data. The load response marks instructions as untrusted and performs
no tool dispatch, retrieval, script execution or publication.

`POST /api/v1/llm/rag` optionally accepts a paired `skill_name` and exact
`skill_revision_sha256`; it requires `llm.skill.read` for that package and
`data.read` for the requested collection, bound to the same verified principal
and non-empty tenant; either missing identity value denies a selected-skill
request. The default selected-instruction cap is 16 KiB and only one skill
may be attached per request. The skill is untrusted context, not authority; the
route performs retrieval and generation only and never dispatches tools,
scripts, or mutations. Authorization is checked on each request; in-flight
inference is not recalled on revocation, and static policy-file updates require
the host's supported reload or restart. The existing RAG deadline is
cooperative and does not bound synchronous inference. This host integration is
source-wired but remains unqualified until the focused HTTP tests and platform
gates pass; see the [server API contract](../../src/server/API.md) and
[Agent Skills roadmap](../../src/agent_skills/ROADMAP.md#priority-action-packets).

### Host-side skill permission attenuation

`themis::llm::SkillDelegationContext` is an additive host-side primitive. Its
`createRoot()` requires a trusted host `PermissionAuthorizer`; that callback
must validate each exact action/resource grant against the authenticated
principal and tenant and deny on policy failure. Raw identities and requested
grants alone do not authorize a root. Root creation also requires a monotonic
expiry and aggregate tool-call/candidate/content-byte ceilings. `attenuate()`
preserves identity and shares the same budget while allowing only a subset of
exact grants and an expiry no later than its parent. Wildcard permissions are
rejected. Budget charges are atomic across all three dimensions and cannot be
reset by copying or deriving a context. Invalid identity, expiry, grants, or a
missing callback return `ERR_UTIL_INVALID_ARGUMENT`; denied grants and
permission/expiry escalation return `ERR_QUERY_ACCESS_DENIED`. Standard
exceptions from the authorizer also fail closed with
`ERR_QUERY_ACCESS_DENIED`.
Budget operations synchronize concurrent charges across descendants. Expired
contexts deny capability checks, new derivations, and budget consumption.

Register a handler with `ToolRegistry::registerDelegatedTool()` to require
delegated dispatch. The context-aware `invokeTool()` overload requires both
the mode allowlist and the exact `tool.invoke` capability for the tool name,
then charges one shared tool call before handler execution. The ordinary
`invokeTool()` overload rejects delegated registrations; the context-aware
overload rejects ordinary handlers. `OrchestratorContext` can carry the
host-issued context for agentic dispatch; do not populate it from request
arguments, model output, `extra`, or skill text.

Delegated handlers must independently check resource-specific grants and
charge candidate/content budgets before protected operations. Existing handlers
and RAG remain on their prior authorization paths and are not constrained by
this context. A host must not expose root creation to skill text, model output,
or tool arguments and must only issue roots after authorization.

### Optional native time series comparison

With the built-in TSStore available, call `registerTimeseriesAnalysisTool()`
from [`timeseries_analysis_tool.h`](../../include/llm/timeseries_analysis_tool.h)
and allow `compare_timeseries_windows` in the active mode. This is separate
from loading the skill package. The host fixes the collection and metric;
the entity document's primary key must match the TSStore entity ID.
This direct storage path does not run Query Engine or HTTP authorization:
authorize the entire bound collection and the corresponding series in the
bound store for the caller before registration, and keep the registry scoped
to that caller. No existing host or endpoint enables the tool by default.

The tool accepts non-negative integer epoch milliseconds for
`baseline_start_ms` and `current_start_ms`, and `duration_ms` (1 ms through
31 days). The baseline must end no later than the current window starts.
Both windows are half-open. Optional `geo: {lon, lat, radius_m}` selects
stored JSON documents with a two-coordinate GeoJSON `location` Point inside
the radius (at most 1,000 km). Missing locations are counted and skipped;
invalid locations fail the request. Without `geo`, location is not read.

The response contains per-entity sample counts, unweighted sample means,
`delta` (current minus baseline), and optional `distance_m`. Empty windows
have count zero and a null mean; a missing mean also makes the delta null.
The tool fails rather than returning truncated results beyond 64 documents
or 4,096 samples per entity and window. Geo reads also cap each document at
64 KiB. These limits are not execution deadlines or storage I/O budgets.
Reads are synchronous and not atomic across the two windows. The tool uses
`TSStore::queryStrict()` so malformed matching raw records or compressed chunks
return an error rather than being silently skipped; this does not establish a
snapshot or detect valid-but-missing source measurements.

### Optional native graph and time-series asset impact analysis

With the built-in TSStore available, call `registerAssetImpactAnalysisTool()`
from [`asset_impact_analysis_tool.h`](../../include/llm/asset_impact_analysis_tool.h)
and allow `analyze_asset_impact` in the active mode. This is separate from
loading `asset-impact-analysis`. The host binds one graph ID, one outgoing
edge type, one metric, and caller-authorized graph and time-series sources;
none can be selected by tool arguments. Authorize the complete bound graph
and its associated series before registration, and keep the registry
principal-scoped. No existing host or endpoint enables this tool by default.

The tool compares two non-overlapping half-open time windows for the start
asset and up to three outgoing graph levels. It returns no partial traversal:
it fails if the traversal exceeds 64 vertices, 256 examined adjacency entries,
or the cooperative 500 ms graph deadline. Each node document is limited to
64 KiB and each window to 4,096 samples per asset. Optional GeoJSON Point
filtering uses a radius up to 1,000 km; missing locations are skipped and
counted, while malformed location data fails the request. Empty windows
produce null means; `delta` is null unless both means exist.
The `edges_examined` count includes both graph-wide incoming preflight entries
and reachable outgoing entries. JSON-backed node reads preserve nested
locations; locations already discarded by earlier writes cannot be recovered.

`GraphIndexManager::boundedBfs()` uses graph-scoped persisted adjacency keys
and reports iterator errors through `RocksDBWrapper::SafeIterator`. These
limits do not make reads atomic across graph and time-series storage, interrupt
a synchronous RocksDB operation, or replace host authorization. TSStore reads
use `queryStrict()` to reject malformed matching records/chunks; empty but
valid windows remain successful with null means.

For delegated execution, use
`registerDelegatedAssetImpactAnalysisTool()` instead of the mode-only
registration. The delegated variant requires `graph.read` on the exact bound
graph ID and `timeseries.read` on the exact bound metric; dispatch separately
requires `tool.invoke` on `analyze_asset_impact`. The graph traversal, node
documents, TSStore records/chunks, and decoded samples consume shared
candidate/content-byte budgets. Serialized document/chunk bytes and decrypted
Gorilla payload bytes are charged after storage retrieval but before parsing or
decoding. Decoded samples are candidate-charged before emission; the bounded
decoder can parse a small SIMD batch before the per-sample charge. This is work
metering, not physical storage-I/O admission. Budget
denial returns an error without partial results, but already accepted charges
are not refunded. The existing mode-authorized registration remains available
and is not constrained by delegation context.
For binary rebuild and host migration steps, see the
[v2.4.x to v3.0.0 migration guide](../../docs/migration/v2.4-to-v3.0.md).

## Model Registration & Switching

| Operation | Contract | Notes |
|---|---|---|
| Register model | Done at startup via registry; immutable after | registry.register("gpt-4-turbo", spec) |
| List models | Returns Vec<ModelMetadata>, read-only | registry.listModels() |
| Switch model | Async; old model continues serving until switch ready | router.switchModel("qwen2.5") |
| Query current | Returns name of model currently serving | router.currentModel() |

## Embedding Invariants

| Invariant | Enforcement |
|---|---|
| Same text → same embedding (deterministic) | Verified by test_embedded_llm_batch_contract.cpp |
| Dimension matches model spec | Runtime check; returns ErrorDimMismatch if cached embedding has wrong dim |
| Batch order preserved | Unit test: test_llm_embedding_order_preservation.cpp |
| Batch fallback: embedBatch() → N×embed() | Verified for EmbeddedLLM stub (Phase 2 complete) |

## Concurrency & Threading Model

`ILLMPlugin::managedGenerate()`, `managedGenerateRAG()`,
`managedGenerateDraftTokens()` and `managedEmbed()` acquire the shared
process-wide non-queueing admission controller. In-tree manager, engine,
orchestrator and subagent dispatches use these managed entry points. The
controller permits at most 8 active operations globally and 4 for one resolved
model identity; rejected calls raise `InferenceAdmissionRejected`. It does not
queue, retry, evict models or fall back to CPU. Direct external calls to the
primitive plugin methods are not automatically intercepted.

GPU-backed managed operations require a backend-reported device ID,
peak-incremental-VRAM reservation and configured device inference budget.
Reservations aggregate by device across plugin instances and are released with
RAII on normal return and exceptions. Missing, invalid or exhausted estimates
fail closed. The `LlamaCppPlugin` configuration keys are
`inference_vram_device_id`, `inference_vram_budget_mb` and
`inference_vram_reservation_mb`; the reservation is a conservative configured
per-call bound, not a measured runtime value, and the budget excludes resident
model/adapter memory.

Focused source tests cover success, admission rejection, aggregate GPU budget,
embedding workload selection and exception cleanup. Build/CTest execution,
real-model, TSan and hardware evidence remain pending; this contract is not
evidence of a latency or throughput gate.

## Performance Commitments (Release Gates)

| Gate | Latency | Model | Test |
|---|---|---|---|
| GATE-LLM-01 | embed() ≤100 µs | Sentence-BERT 384D | bench_llm_inference_gates.cpp |
| GATE-LLM-02 | embedBatch() ≤50 µs/item | Via GPU batching | bench_llm_batch_inference.cpp |
| GATE-LLM-03 | generateText() ≤30s P95 | GPT-2 small (100 tokens) | bench_llm_generation.cpp |
| GATE-LLM-04 | modelSwitch prep ≤5s | Model load time + CUDA warmup | bench_llm_model_switch.cpp |

## Error Categories

| Error | When | Recovery |
|---|---|---|
| ModelNotFoundError | Model name not in registry | Check registry; register model first |
| TimeoutError | embed() exceeds timeout_ms (default 30s) | Increase timeout or use smaller batch |
| HallucinationFilterTriggered | Generated text violates safety policy | Retry with different seed/temp or different model |
| ContextLimitExceeded | Prompt + generation would exceed max_tokens | Truncate prompt or reduce max_tokens |
| OOMError | GPU/CPU memory exhausted | Reduce batch size or model dim; fallback to CPU if available |

## API Stability

| Item | Status | Stability |
|---|---|---|
| IInferenceEngine interface | Public v1.x | Frozen (breaking change = major version) |
| embed() signature | Public v1.x | Stable; may add optional params with defaults |
| Model registry format | Internal | Fluid; may change between patch versions |
| generateText() | Beta (internal) | Will finalize in Q4 2026 |

---

**Zuletzt geprueft (LLM contracts):** 2026-12-07
