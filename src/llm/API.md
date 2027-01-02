---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2027-01-02"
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

## Backend measurement boundary

Retained evidence in
[`LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md`](../../ai_working/LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md)
measures the direct llama.cpp/Vulkan partial-offload backend for a pinned
30.5B-parameter Q4_K_M artifact on an RTX 3060 12 GiB. It records 8K and 32K
smoke runs and a 30-minute mixed 8K workload; it does **not** add a ThemisDB
API guarantee, supported-profile promise or product-complete status.

No public API consumer may infer from that evidence that `LLMPluginManager`,
HTTP/OpenAI E2E serving, production placement verification, quality,
256K-context operation or a clean CMake build has passed. The 24 GB discrete
and 48 GB unified-memory profiles also remain open. These gates are
independent evidence states and must be retained before API-level qualification.

`ILLMPlugin::loadModel()` requires an exact `config["placement_request"]`.
The request is measured once by `InferencePlacementPlanner`, reserved
atomically through `ModelLeaseRegistry`, and passed to llama.cpp without
resource, backend, context, layer, or attention fallbacks. Continuous-batch
admission requires an exact tokenizer callback and acquires a KV/lookup lease
before queue insertion; terminal completion, failure, and cancellation release
the lease.

KV residency is not inferred. Every `placement_request` must set
`kv_residency` to exactly one of:

- `gpu-only`: set llama.cpp `offload_kqv=true` and fail if KV cannot fit
  after the exact weights, compute and device reserve.
- `host-only`: set `offload_kqv=false` and require the complete host KV
  bytes to fit after host compute/residency and RAM reserve.
- `prefer-gpu-with-host-if-infeasible`: attempt the exact GPU plan first, then
  use host KV only because this policy explicitly authorizes that exact
  capacity fallback. A resulting plan records `authorized-host-fallback`.

`InferencePlacementPlan` schema v3 records KV bytes by host/device, the
`offload_kqv` value, the typed reason and whether authorized fallback was used.
After context creation, model load verifies the observed llama.cpp KV buffer
memory and location against the plan. `type_k` and `type_v` are both set from
the pinned `kv_cache_precision`; neither type nor placement is silently
changed.

`LoRAOrchestrator::updateAdapter` rejects incremental warm-start requests:
the backend has no warm-start input. Non-incremental updates use the real
training job path. The legacy
`PUT /api/v1/llm/lora/adapters/{id}` route remains 503 rather than fabricating
a version or training job.

The production tenant tensor mutation route is
`PUT /api/v1/llm/lora/adapters/{base_model_id}/tensor`. It requires the server
authorizer and a verified tenant; the body must contain `domain`, `mode_sizes`
and canonical TT `cores`. Each core supplies `r_left`, `n`, `r_right`, and finite
numeric `data`; bond ranks and data sizes are fail-closed. The HTTP host
stores the train through `AdapterRepository` under the verified tenant and
returns 200 with tenant/domain/model metadata, 400 for malformed input, 403
for missing tenant identity, 409 for repository rejection, or 503 when the
production mutator is unavailable.

## Public API surface

The canonical public interfaces are defined in:

- `include/llm/embedded_llm.h`
- `include/llm/model_capability_manifest.h`
- `include/llm/model_selection_profile.h`
- `include/llm/inference_placement_plan.h`
- `include/llm/model_router.h`
- `include/llm/prompt_policy.h`
- `include/llm/llm_plugin_manager.h`

### Capability-driven model selection

Phase 1 exposes strict v1 `ModelCapabilityManifest`,
`ModelSelectionProfile`, `InferencePlacementPlan` and
`ModelSelectionPolicy::select()` value contracts. JSON parsing rejects unknown
fields, duplicate set members, malformed or negative bounds, unsupported schema
versions, inconsistent dense/MoE topology, invalid SHA-256 strings, stale
manifests (router registration uses current time by default), out-of-range
[0,1] quality evidence, and incompatible memory or
layer-loop declarations. `ModelRouter::registerCapabilityManifest()` additionally
rejects duplicate/conflicting model IDs and an observed artifact-digest
mismatch.

The selection path uses only the profile's pinned candidate IDs plus registered
manifests. It validates task quality, immutable model/tokenizer identity,
license/edition/locality, egress, context, feature capability, quantization,
backend and resource/latency budgets. A profile deadline requires corresponding
latency evidence. A failed rule target, unsupported
candidate or infeasible host is a typed failure; it is never replaced with a
name/rank fallback. `fallback_profile_id` is a documented reference only.
For an identical profile, host inventory and manifest, the plan and lowercase
SHA-256 `decision_digest` are deterministic.

`InferenceEngineEnhanced` and `FinalLayerOrchestrator` consume
`ModelRouter::select()` when a request supplies both a pinned profile and host
inventory. Missing/failed selection is reported as a typed fail-closed outcome;
matched but unavailable runtime models and package targets are never silently
replaced. `LLMPluginManager` owns plugin capability-manifest registration and
replacement atomically with plugin lifecycle state and removes ownership on
unregister.

Phase 1 plans are selection records, not execution authorization. The zero GPU
layer counts and unspecified KV/compute reservations must not be converted
into backend load parameters. A production placement planner in Phase 2 must
supply and verify exact residency before loading or admission.

`LLMCapabilities` and the existing `ILLMPlugin` vtable remain unchanged.
Plugins that publish model-specific capability data implement the separate
`ILLMPluginCapabilityExtensionV1` interface and are rebuilt with that source
boundary. `parsePluginCapabilityManifestV1()` dynamically detects that
extension. Absence is unsupported for profile-aware selection; no synthetic
legacy capability is generated. This is a source-safe v1 extension, not a new
binary-compatible method appended to the v2 `ILLMPlugin` vtable.

### Query LoRA orchestrator provider

`initializeLoRAOrchestratorFactory()` is implemented by the full LLM module and
registers one shared `LoRAOrchestratorAdapter` for Query's built-in LoRA AQL
functions. `themis_server` calls it during startup when `THEMIS_ENABLE_LLM` is
enabled, before accepting requests. Other hosts using the full module must call
it before query execution; a host-specific factory can be registered afterward.
The lightweight API-only module does not provide the concrete initializer.
Without a registered provider, `createLoRAOrchestrator()` returns `nullptr` and
the AQL functions return their explicit unavailable-provider result.

### Tensor dtype conversion

`GPUTensor::to_dtype(DType)` returns a new tensor on the same device.
CPU tensors use the CPU quantization helpers. CUDA tensors require the native
FP32/FP16/BFLOAT16 kernels linked into the LLM target; FP16-to-BFLOAT16 and
the reverse use an on-device FP32 temporary. The method throws
`std::runtime_error` if the selected GPU backend has no native conversion path.
It no longer accepts injected conversion callbacks and does not fall back to a
host download/conversion/upload cycle, so callers must handle unsupported
backend errors explicitly.

The float-facing `upload(float*, count)`/`download(float*, count)` API converts
host values to or from the declared storage dtype and transfers exactly
`count * dtype_size(dtype())` bytes. Binary arithmetic and `matmul()` reject
different dtype operands with `std::invalid_argument`. Results preserve operand
dtype. CUDA uses native FP16/BF16 add, multiplication, scalar multiplication,
transpose and matmul kernels. HIP reduced-precision arithmetic fails closed;
Vulkan/DirectX retain their supported host-staging arithmetic path with
dtype-aware transfer, and no FP32 kernel is dispatched to 16-bit device memory.

### Local adapter artifact preparation

`prepareAdapterArtifacts()` streams a GGUF input and a safetensors input into
`AdapterBlobStore` using expected file digests, then returns ordered manifest
artifact descriptors derived from the verified CAS byte identities and Merkle
metadata. This is not artifact admission: the caller must separately verify
formats, provenance, base compatibility and converter-output integrity. No
retention, authorization, proposal or activation is performed. A failed
second write may leave the first blob in CAS; concurrent GC can remove either
blob. Callers must coordinate retention before depending on their availability.

`signPortableTensorBindingV1()` validates a stable safetensors file and returns
signed replacement metadata; the caller explicitly writes it with
`rewriteSafetensorsMetadata()` and checks the result. The binding is SHA-256
of compact sorted-key strict UTF-8 JSON with `format` set to
`themisdb.safetensors.binding.v1`, `metadata` containing all string metadata
except `themis.provenance.*` and the binding key itself, `tensors` containing
each tensor name and its exact `dtype`, `shape` and `data_offsets`, and
`tensor_data_sha256` containing the lowercase SHA-256 of the entire data
region. The digest is stored in
`themis.adapter.safetensors_binding.v1.sha256`, which the existing provenance
signer includes in its signed fields. Serialization is nlohmann JSON
`dump(-1, ' ', false, strict)`; JSON ordering, escapes and padding in the file
itself are not signed.

`prepareArtifactsWithSignedPortable()` requires that v1 digest, a valid
provenance signature and matching tensor bytes before the existing CAS helper.
It rejects duplicate JSON keys, unknown tensor fields and provenance keys,
more than 4 GiB per file, 8 MiB per header, 4,096 tensors, rank 16 or nesting
depth 7; the structural subset supports F16/BF16/F32 and requires bounded,
non-overlapping contiguous data covering the entire region. Unbound signatures
are rejected, without fallback. The caller must protect both paths and bytes
through verification and CAS reads and configure trustworthy keys. This does
not bind GGUF bytes or prove LoRA semantics, converter equivalence, authority,
retention or publication. It is not complete admission.

`finalizeTrainingPortableBindingV1()` accepts a successful
`TrainingJobResult` containing `raw_report.safetensors_path` and copies it
within a caller-protected job directory to a new staging path with an existing
explicit parent. It signs the v1 binding, rewrites and verifies metadata,
recomputes the binding and returns the staged path, whole-file SHA-256 and
verified provenance. The source is not rewritten; an existing destination or
`.tmp` sibling is rejected. It invokes the injected signer twice. Cancellation
is checked between operations, not during blocking I/O, hashing or signing;
created files are removed on failure where possible, with cleanup errors
reported. The caller must exclusively protect the root, source, destination
and temporary sibling against external access and mutation; canonical path
checks do not provide this protection.

This helper is **not wired into the production training or export path**.
The PEFT backend supplies a portable path; native AdaLoRA currently exports
only GGUF. The caller must establish trusted signer, tenant and snapshot
authority before signing backend-provided metadata. GGUF conversion/equality,
CAS retention, Raft publication and serving activation remain separate gates;
the signed file must still pass `prepareArtifactsWithSignedPortable()` when
the independently finalized serving artifact is available.

#### Portable training integration blockers

The callable finalizer above remains a preparation primitive, not a production
handoff. In the inspected C++ tree its only callers are focused tests; no
production construction/injection of `PeftSubprocessTrainingBackend`,
snapshot reader or adapter signer was found. The HTTP handler rejects
tenant-bound and inline training rather than providing a verified tenant
([`lora_api_handler.cpp`](../server/lora_api_handler.cpp)).

`createAdapterFromSnapshot()` checks the requested tenant against its injected
reader and requires a durable pin, but its contract requires the caller to
authorize the tenant and adapter operation; the registry is not tenant-scoped
([orchestrator header](../../include/llm/lora_framework/lora_orchestrator.h)).
The pin does not fence delayed commits, so re-reading the fingerprint before
signing does not prove a stable snapshot
([snapshot contract](../../include/llm/lora_framework/training_snapshot.h)).
The signer takes an injected signing service and key id, not a tenant/domain
authorization; an empty verifier key-id set imposes no key-id allowlist
([provenance implementation](lora_framework/adapter_provenance.cpp)).

The actual snapshot route converts rows into training data without copying the
fingerprint into dataset metadata
([dataset loader](lora_framework/lora_dataset_loader.cpp)); the orchestrator
holds the fingerprint separately and adds it later in `finalizeProvenance()`
([orchestrator](lora_framework/lora_orchestrator.cpp)). Calling the portable
finalizer directly on the backend result would therefore not bind that
fingerprint, and it would sign whatever metadata the backend supplied. The
orchestrator's current package copy/rewrite/conversion flow is path-based and
does not establish the finalizer's exclusive root/source/stage lifetime.
Exclusive input-directory creation and Windows process-tree termination do not
establish that ownership. An authorized host must first bind the principal,
tenant, snapshot and signer to the job and protect artifact bytes through
signing, conversion and admission; no pathname-only check supplies this.

The PEFT subprocess backend reports a successful training result only when its
GGUF, safetensors and the safetensors sibling `adapter_config.json` are regular
files resolving within that job's output directory. This prevents a reported
sidecar path from resolving outside the job at check time; it does not prevent
hard links, concurrent replacement or subsequent mutation. The server
constructs and injects this backend when the trainer and converter scripts are
available. The host must still protect job files through downstream use;
package validation and authorization remain separate gates.

When `sharding.lora_manifest_rpc.owner_publish` is configured, a successful
orchestrator job must additionally publish the verified GGUF/safetensors CAS
descriptors and signed snapshot metadata into the local owner Raft group. The
owner publication callback is fail-closed: it validates static federation
authorization, constructs a strict `themisdb.lora.manifest.v1` publish command,
waits for local commit/apply evidence, and only then creates the owner CAS
publication grant. A publication failure makes the training job fail rather
than registering an unpublished adapter.

Consumer follow is configured separately under
`sharding.lora_manifest_rpc.consumer_follow`. It reads the owner's committed
projection through the mTLS-bound gRPC endpoint, verifies tenant, domain,
adapter, owner shard/epoch and base-model identity, streams and verifies every
CAS artifact, retains the owner version, proposes a strict consumer `follow`,
waits for consumer commit/apply, activates the serving GGUF through the live
`MultiLoRAManager`, and only then permits that consumer to serve the CAS
artifacts onward. Blob transfer, Raft application and runtime activation are
therefore distinct evidence gates; no legacy or migration fallback is used.

Owner and consumer activation complete the state-machine round after local
runtime loading: a valid `loaded` receipt is Raft-committed and the version is
explicitly activated. The integrated host fails closed unless the configured
group contains exactly one local voter; it never claims receipts from remote
voters. Multi-voter receipt collection remains a separate implementation
requirement.

This Raft owner/consumer wiring applies to orchestrator training artifacts that
have both a signed portable safetensors package and a serving GGUF. The native
`AdaLoRATrainingPipeline` currently exports GGUF and its checkpoint directly,
so it remains an explicitly separate local training path and must not be
reported as Raft-distributed until a matching signed portable artifact is
produced and admitted.

On Windows the PEFT subprocess starts suspended and is resumed only after a
kill-on-close Job has been configured and the child assigned. Job setup or
assignment failure rejects launch; there is no uncontained fallback. The child
inherits only its standard handles. Wait or job-termination failures are
reported as backend failures; job close is a termination fallback. A five-second
termination wait and a two-second post-exit pipe-drain window are bounded;
unexpected pipe I/O errors and drain timeouts are failures. Callback execution
and operating-system calls are not preempted by those limits. This
controls the process tree, not file ownership or a security sandbox.

Training rejects an existing `output_dir/input` entry without deleting it.
Only the directory created by this invocation is cleaned up, best-effort;
crashes and cleanup errors can leave database-derived inputs behind. The host
must protect the output directory from other writers and replacements throughout
creation, training and cleanup. Existing output-directory permissions are not
changed. These pathname operations do not provide race-safe ownership.

### Local adapter CAS range reads

`AdapterBlobStore::putStream()` receives a bounded stream into store-managed
staging and verifies its declared size and SHA-256 before publication.
`AdapterBlobStore::inspectBlob()` verifies an existing exact digest and
extension and returns its size and Merkle metadata, or no value if absent.
`AdapterBlobStore::verifiedBlobPath()` returns a managed path only after that
verification; callers must keep the store alive and treat external CAS
mutation as unsupported. These operations do not authorize a cross-shard
transfer.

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

`ShardRPCClient::fetchTensorFragmentToSink()` delivers only validated ordered
frames to a borrowed-frame callback and checks the final declared size.
`ShardRPCServer` accepts either a bounded in-memory reader or one synchronous
`TensorFragmentStreamReader`; the latter is framed by
`TensorFragmentStreamFramer` without buffering the complete artifact.
The authenticated principal still requires an explicit fragment identity
binding, and the server exposes only CAS digests covered by a durable
publication grant for the requested shard.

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
and [roadmap](ROADMAP.md#wiki-secondary-index-phase-a-2026-07-27) distinguish
this separate reader path from the current Wiki plugin query.

## `InferenceRequest` tenant, trace, and cancellation context

`LlamaWrapper` serializes generation, draft and target logits, causal training
forward, embeddings, and model/LoRA load and unload on its shared llama
context. Other operations are not covered by this guarantee.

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

Optional async-response dedup is authorization-sensitive. When enabled, the
engine applies the current `PromptPolicy` before lookup and uses exact matching
only. The key binds the trusted tenant, effective prompt/system text, all
generation and structured-output inputs, policy snapshot, provider/model
generation and loaded adapter identity. A provider that cannot report a stable
loaded model generation (or the requested loaded adapter generation) is
deliberately cache-ineligible and executes normally. Only successful responses
are stored, and a hit receives the current request and tracing correlation.
For `image_paths`, each ordered file identity includes the path, byte length and
SHA-256 of the complete file contents. Replacing bytes at the same path creates
a cache miss. When dedup is enabled, a missing, unreadable, non-regular or
concurrently changed image produces a failed response; the engine does not
silently fall back to path-only identity.
The standalone semantic `LLMResponseCache::get()` remains semantic and must not
be used for this authorization boundary; async dedup calls `getExact()`.
The YAML-capable `AIOrchestrator` maps its trusted retrieval execution context
to these fields for RAG generation.

## Exact runtime-slot generation

Production multi-runtime generation uses `RuntimeSlotManager`, never a borrowed
shared default plugin. `InferenceEngineEnhanced::EnhancedInferenceRequest`
must provide `runtime_slot_id` for a model registered with
`registerRuntimeSlot()`. The engine rejects a missing slot, an absent slot, or
a slot whose immutable model identity differs from the selected model.
`AsyncInferenceEngine` accepts the manager and exact slot directly; subagents
do not implement a plugin compatibility adapter.

`RuntimeSlotManager::generateForSlot()` and `generateRAGForSlot()` acquire a
lifetime guard for one call and release it on return or exception. Slot-scoped
LoRA activation first validates the exact pinned adapter binding and then
calls `loadLoRAForSlot()`. `LLMPluginManager` legacy load/unload/list methods
route through that exact binding boundary and never target a shared default
plugin; raw model loading and unbound LoRA activation fail closed.

## Adapter training artifact lifecycle

`AdaLoRATrainingResult` is an artifact-only result. A successful export now
provides `adapter_id`, `artifact_sha256`, `artifact_bytes`, the exact
`base_model_id` / `base_model_sha256`, and explicit unsigned and not-requested
signature/admission states. Exporting or training never activates serving.

`AdapterLifecycleManager` is the production lifecycle boundary over
`AdapterRegistry` and `RuntimeSlotManager`:

- `registerCandidate(AdaLoRATrainingResult)` re-measures the file and rejects
  any changed SHA-256 or byte length.
- `bindingForSlot(adapter_id, runtime_slot_id)` derives the immutable
  `RuntimeLoRABindingIdentity` from the registered artifact.
- `admit(adapter_id, AdapterAdmissionDecision)` requires an approved policy,
  responsible identity and a verified registry signature.
- `promote(adapter_id, binding, AdapterPromotionPolicy, scale)` requires the
  same admission policy, verified Ed25519 signature matching the policy's exact
  trusted signer/public key, exact base-model identity, exact file
  SHA-256/size, and the runtime slot's configured binding before calling
  `RuntimeSlotManager::loadLoRAForSlot()`.
- `rollback(runtime_slot_id, reason)` unloads the active adapter and restores
  the previous lifecycle-managed binding, including its prior scale, when one
  exists. Promotion and rollback transitions for one slot are serialized.

`AdapterRegistryCandidateProvider` emits only deployed registry entries whose
base model, file size, SHA-256 and signature still verify. Callers integrate it
with `AIOrchestrator::setAdapterCandidateProvider()` at bootstrap; this provider
does not bypass the runtime binding boundary.

The promotion API is deliberately separate from
`AdapterRegistry::hotLoad()`, which remains an observation/distribution hook
and must not be used as an admission signal.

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
- `placement_request`
- `enable_ethical_guidelines`
- `ethical_guidelines_config`

Important semantics:

- a non-empty `model_path` requires an exact, complete `placement_request`;
  `EmbeddedLLM` forwards that object unchanged to the loader;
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
# Packet 4: canonical agent execution

Production agent generation is routed exclusively through
`AIOrchestrator::setRuntimeSlotManager()`. Model generation, RAG generation and
embedding resolve exact model/slot ownership in `RuntimeSlotManager`; no raw
default `ILLMPlugin` fallback is permitted. Adapter selection is materialized
only through `AdapterLifecycleManager`, including exact slot binding, digest,
base-model, signature and admission checks.

Agentic mode uses a bounded loop. Host policy can attenuate the hard ceilings
with `OrchestratorContext::agent_loop`; iteration, token and tool-call counts
cannot exceed the orchestrator's absolute maximums. Every tool remains subject
to the mode allow/deny policy and delegated tools additionally require exact
`tool.invoke` grants.

`registerDelegatedAqlTool()` installs one collection-bound, read-only AQL tool.
The host supplies principal, tenant, credential validation, engine, collection,
deadline and result limits as immutable binding data. AQL is rejected for
mutation, foreign collection references, invalid shape/size, policy or
credential denial, row/byte budget exhaustion, and timeout. Tool results use
explicit `denied`, `unavailable` and `timeout` outcomes rather than fallback
execution.

Host-selected skills receive the same exact runtime-slot provider as the server
inference bootstrap. A non-empty, ready slot is required; a wrong, unloaded or
unbound slot fails explicitly before inference. The legacy AQL `ReActAgent`
path is removed; canonical agent continuation is the bounded `AIOrchestrator`
Agentic loop.
