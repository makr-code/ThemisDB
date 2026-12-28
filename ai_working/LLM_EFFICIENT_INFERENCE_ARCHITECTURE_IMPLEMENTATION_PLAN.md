---
Author: "ThemisDB Team"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Efficient Model Inference Architecture Plan

## Decision

Implement one capability-driven inference path for supported local and
cluster-backed models. Leaderboards and model catalog rankings are candidate
discovery inputs only. Runtime selection is based on a pinned
`ModelSelectionProfile`, a validated model capability/artifact manifest, host
inventory and a reproducible `PlacementPlan`.

The first production target is the 27B–35B class:

1. **Local primary:** 27B–35B 4-bit model for general document and database
   workloads.
2. **Local specialist:** separately qualified coding, reasoning, multilingual
   or RAG model.
3. **Cluster/provider:** explicit opt-in only when local residency or quality
   constraints cannot be met.

No path may silently switch from GPU to CPU, local to cloud, dense to sparse
attention, one quantization to another, or one model identity to another.
Unsupported capabilities and infeasible placement fail with typed outcomes.

## Current anchors

Existing production anchors:

- Plugin boundary: `include/llm/llm_plugin_interface.h`,
  `LLMCapabilities`, `ModelInfo`, `InferenceRequest`
- Plugin selection and lifecycle: `src/llm/llm_plugin_manager.cpp`
- Rule-based model choice: `include/llm/model_router.h`,
  `src/llm/model_router.cpp`
- llama.cpp load/config path: `include/llm/llama_wrapper.h`,
  `src/llm/llama_wrapper.cpp`, `src/llm/model_loader.cpp`
- GPU/backend placement: `include/llm/llama_resource_manager.h`,
  `src/llm/llama_resource_manager.cpp`
- Current load validation: `src/llama_cpp/llama_cpp_plugin_validation_gates.cpp`
- Draft verification: `include/llm/speculative_decoder.h`,
  `src/llm/speculative_decoder.cpp`
- In-memory n-gram proposals: `include/llm/lookup_decoder.h`,
  `src/llm/lookup_decoder.cpp`
- Enhanced orchestration: `include/llm/inference_engine_enhanced.h`,
  `src/llm/inference_engine_enhanced.cpp`
- Admission/batching: `include/llm/continuous_batch_scheduler.h`,
  `src/llm/continuous_batch_scheduler.cpp`
- KV/cache APIs: `include/llm/paged_kv_cache.h`,
  `include/llm/paged_kv_cache_manager.h`,
  `include/llm/adaptive_vram_allocator.h`
- Candidate catalog: `config/llm_open_weight_library.yaml`

Current behavior to replace:

- Fixed 40-layer estimation in
  `BackendAwareLlamaModelHandle::determineOptimalGPULayers`.
- Rough full-model `1.5x` VRAM admission in
  `src/llama_cpp/llama_cpp_plugin_validation_gates.cpp`.
- CPU execution after a requested but unavailable GPU path.
- Leaderboard/model-name assumptions without immutable artifact identity.
- Character-based token estimation in scheduler admission where a tokenizer is
  available.
- Independent feature flags that do not produce one authoritative placement.

## Runtime-slot contract boundary

The multi-runtime/multi-device/multi-LoRA contract phase is frozen in
`include/llm/runtime_slot.h`. Integration agents validate
`RuntimeSlotConfig` with `validateRuntimeSlot()` or `validateRuntimeSlots()`,
then convert validated placements with `runtimeModelLeaseRequest()`. The
conversion delegates to `ModelLeaseRegistry::forModelLoad()` and does not add a
second accounting path. `RuntimePluginFactory` and `RuntimePluginProvider`
define the manager-agnostic creation/provider boundary. Contract validation
rejects duplicate slot/device identities, arithmetic overflow, digest/slot
mismatch, invalid LoRA bindings and incompatible model identities without
fallback. Runtime and manager integration is intentionally a later phase.

## Phase 1 — capability and selection contracts

### Scope

Add source-stable contracts without changing execution behavior.

### Files

Add:

- `include/llm/model_capability_manifest.h`
- `include/llm/model_selection_profile.h`
- `include/llm/inference_placement_plan.h`
- `src/llm/model_capability_manifest.cpp`
- `src/llm/model_selection_policy.cpp`

### Contract

`ModelCapabilityManifest`:

- Schema version
- Logical model ID and artifact SHA-256/digest
- Model/tokenizer family and tokenizer digest
- Architecture: dense or MoE
- Total and active parameter count
- Expert count and experts active per token
- GGUF format and supported quantizations
- Context limits
- Supported attention: full, flash, sparse, linear
- Draft strategy support: none, draft-model, prompt lookup, native
  multi-token prediction
- Layer-looping declaration and maximum loop count
- LoRA, multimodal, embedding, structured-output and grammar capabilities
- Locality/license/edition policy
- Minimum and measured memory envelopes
- Catalog and leaderboard provenance as separate non-authoritative metadata

`ModelSelectionProfile`:

- Task: general, document/RAG, code, reasoning, multilingual or embedding
- Required quality tier and workload-specific quality thresholds
- Locality and egress policy
- Maximum TTFT, TPOT and end-to-end deadline
- Maximum RAM, VRAM and disk-I/O budgets
- Context/output budgets
- Candidate model IDs and explicit fallback profile ID

`PlacementPlan`:

- Model and quantization digest
- Effective backend/devices
- Exact GPU layers per device
- CPU/mmap/mlock residency bytes
- KV-cache precision and maximum tokens/bytes
- Runtime compute-buffer bytes
- MoE resident experts and offload tier
- Attention and draft strategy
- Expected model-file and page-I/O bytes
- Admission reason and machine-readable reason code

`ModelLease`:

- Host-inventory generation under which the placement was computed
- Resident model/quantization and device reservations
- Request/tenant KV and lookup-table reservations
- Deadline/lifecycle state
- RAII release on load failure, admission cancellation, request completion,
  preemption, unload and process shutdown

### Integration

- Extend `LLMCapabilities` with feature capability fields, not feature enablement.
- Parse manifests at startup; malformed, duplicate, stale, missing or conflicting
  manifests reject model registration.
- Extend `ModelRouter` with a profile-aware selection entry point while retaining
  explicit rule routing as an input to policy composition. Remove any bypass
  that chooses a model solely from a name or rank.

### Acceptance

- Identical selection profile + host inventory + artifact digest produce an
  identical plan and decision digest.
- Unknown capability is `UNSUPPORTED`, not disabled-by-fallback.
- `LLMCapabilities` ABI policy is explicit before implementation. If plugin
  binary compatibility remains supported, new capability data must be exposed
  through a versioned capability-extension interface rather than by appending
  fields to the returned public struct. Otherwise the v3 plugin ABI transition
  and required rebuild boundary are documented in the migration plan.
- Tests cover malformed schema, digest mismatch, incompatible tokenizer,
  duplicate model ID, missing task profile, unsupported license/locality and
  deterministic tie-breaking.

## Phase 2 — exact memory inventory and placement

### Scope

Replace load-time guesses with one planner consumed before model loading and
again before request admission.

### Files

Modify:

- `include/llm/llama_resource_manager.h`
- `src/llm/llama_resource_manager.cpp`
- `src/llm/model_loader.cpp`
- `src/llama_cpp/llama_cpp_plugin.cpp`
- `src/llama_cpp/llama_cpp_plugin_validation_gates.cpp`
- `include/llm/llm_plugin_interface.h`
- `src/llm/adaptive_vram_allocator.cpp`

Add:

- `include/llm/inference_placement_planner.h`
- `src/llm/inference_placement_planner.cpp`
- `include/llm/model_lease.h`
- `src/llm/model_lease.cpp`

### Planner inputs

- GGUF tensor metadata and actual quantized byte sizes
- Layer/tensor residency requirements
- Host RAM, free VRAM and accelerator backend inventory
- Requested context and output reservation
- Attention mode
- KV-cache bytes per token
- Batch/sequence count
- Draft-model/lookup-table residency
- MoE active/resident experts and supported offload
- Optional safety reserve

### Required behavior

1. Build a placement candidate for exact, preferred, reduced-context and
   CPU-dominant modes as separate named profiles.
2. Select only the explicitly requested profile or return
   `PLACEMENT_INFEASIBLE`.
3. Convert the plan into llama.cpp parameters (`n_gpu_layers`, device split,
   mmap/mlock, context, cache and batch settings).
4. After model load, compare observed assigned bytes/devices with the plan.
   Any mismatch rejects readiness; record no success-shaped fallback.
5. Account request-level KV growth before admitting work in the scheduler.
6. Acquire one atomic RAII reservation from the current host inventory
   generation before loading or admitting additional KV work. No second
   planner result can reserve the same bytes; rollback is required on every
   load/admission failure path.

The minimal scheduler-facing reservation API is part of this phase. Phase 5
may extend telemetry and policy ranking, but Batch B must compile and test
plan-aware admission and model/request lease release before it is considered
complete.

### Removal

Delete the 40-layer heuristic and full-model `1.5x` gate after all call sites
consume `PlacementPlan`. No compatibility wrapper should retain them.

### Acceptance

- 27B–35B profile estimates include weights, KV, working buffers and expert
  cache separately.
- GPU layer count is never inferred from total parameter count alone.
- mmap bytes are never reported as resident VRAM or resident RAM.
- CUDA/backend absence after GPU placement was requested returns an explicit
  unavailable/infeasible outcome.
- 24 GB GPU and 48 GB unified-memory profiles complete cold load and reopen
  tests without a placement mismatch.
- Reservation overcommit, late release, double release, load failure,
cancellation, preemption, unload and restart recovery are covered by focused
concurrency tests.

## Phase 3 — multi-token generation and lookup

### Scope

Make one bounded proposal/verification pipeline while preserving exact
target-model validation.

### Files

Modify:

- `include/llm/inference_engine_enhanced.h`
- `src/llm/inference_engine_enhanced.cpp`
- `include/llm/speculative_decoder.h`
- `src/llm/speculative_decoder.cpp`
- `include/llm/lookup_decoder.h`
- `src/llm/lookup_decoder.cpp`
- `src/llm/llama_wrapper.cpp`
- `include/llm/llama_wrapper.h`

### Design

Introduce an internal, exact `DraftStrategy`:

- `NONE`
- `DRAFT_MODEL`
- `PROMPT_LOOKUP`
- `STATIC_LOOKUP`
- `NATIVE_MULTI_TOKEN`

All proposal results use:

- Proposal token IDs
- Backend/provider identity
- Proposal count and bytes
- Acceptance/rejection count
- Deadline/cancellation state
- Target verification provenance

Only a backend-advertised native multi-token path may enter
`NATIVE_MULTI_TOKEN`. The host must not emulate MTP heads by repeating generic
transformer layers or by substituting ordinary autoregressive generation.

The speculative path must use genuine draft probabilities and matching target
sampling transforms. A distribution-preserving acceptance implementation may
not floor acceptance probabilities with a minimum threshold. When tokens are
accepted, they are committed through the target context's matching KV and
sampler state; the engine must not discard `VerifyResult::accepted_tokens` and
regenerate the entire response. Add a backend contract for advancing the
selected target through accepted-token batches and produce the final bonus
token through the same sampler state.

Until a backend supports KV-preserving batch verification, speculative
generation remains disabled for that backend rather than executing a
success-shaped path without throughput or distribution guarantees.

### Lookup rollout

Phase 3.1:

- Qualify the existing in-memory prompt n-gram `LookupDecoder`.
- Add proposal-cap and tenant/model/tokenizer isolation.
- Emit hit rate, accepted-token yield and rejected proposal work.

Phase 3.2:

- Add an immutable RAM/SSD table format with schema version, tokenizer/model
  digest, table digest, bounded bytes/entries and atomic replacement.
- Memory-map the table directly; do not pre-materialize it as an unbounded C++
  map.
- SSD reads are explicit I/O; do not represent them as cache hits without
  latency accounting.

### Acceptance

- Draft and lookup proposals are verified by exact target logits.
- Genuine draft probabilities and target sampling transforms are required;
  threshold-floored acceptance is not used in exact/distribution-preserving
  mode.
- Accepted tokens reuse the target's matching KV/sampler state; the engine must
  not call `managedGenerate` from scratch after successful verification.
- All-rejected, partial-accept and all-accepted paths are deterministic under
  a fixed seed.
- Cancellation/deadline is checked before and after proposal and verification.
- Quality/correctness suite compares baseline and proposal-enabled output under
  fixed distribution settings; no unverified fallback is allowed.
- Lookup acceptance must yield a measured net benefit after proposal and I/O
  overhead.

## Phase 4 — attention, MoE and long-context qualification

### Scope

Expose only backend-native architecture capabilities and enforce context memory
admission.

### Files

Modify:

- `LLMCapabilities` and `ModelCapabilityManifest`
- `src/llm/llama_wrapper.cpp`
- `src/llm/model_loader.cpp`
- `include/llm/paged_kv_cache.h`
- `src/llm/attention/*`
- `src/llm/llama_resource_manager.cpp`

### Attention

- `full` and `flash` are converted through
  `llama_context_params::flash_attn_type`; context creation is followed by an
  exact post-create verification against the backend's resolved parameters.
- `sparse` and `linear` remain explicit `UNSUPPORTED` capability outcomes even
  when the immutable Phase 1 manifest declares them. No host approximation or
  capability-by-label enablement is permitted.
- Benchmark and validate at 8K, 32K and 256K supported context.

### MoE

- Account for total and active parameters independently.
- Keep total/active expert metadata in the manifest for catalog and admission.
- The pinned backend exposes only bounded `moe_cache_size` and
  `moe_cache_cpu_share` controls. They are range/byte-budget checked, passed
  through to llama.cpp, and verified after context creation.
- Deterministic resident experts, eviction order and offload tier are explicit
  `UNSUPPORTED` behavior. Existing residency fields may not be populated with
  non-zero values.

### Native MTP

- `native-multi-token` sets the pinned model's `load_mtp` declaration and is
  accepted only when llama.cpp verifies non-zero model NextN layers after load.
- ThemisDB does not emulate MTP in host code and does not claim native MTP from
  model-family labels.

### Layer looping

- Accept only model/backend-declared loop counts in the immutable manifest.
- Reject every loop request until the pinned backend exposes both a
  model-declared control and a post-load verification API.
- Do not repeat arbitrary transformer layers from host code.

### Acceptance

- No architecture feature becomes enabled solely from a catalog or leaderboard
  label.
- Exact output equivalence is required for distribution-preserving paths;
  non-equivalent paths require an approved task-quality bound.
- Long-context placement accounts KV bytes and runtime buffers before admission.

## Phase 5 — scheduler, telemetry and portfolio selection

### Scope

Integrate the new plan with concurrent serving and operational visibility.

### Files

Modify:

- `src/llm/continuous_batch_scheduler.cpp`
- `src/llm/llm_plugin_manager.cpp`
- `src/llm/model_router.cpp`
- `src/llm/grafana_metrics.cpp`
- `src/llm/openai_compat_adapter.cpp`
- `src/server/llm_api_handler.cpp`
- `config/llm_config.example.yaml`
- `config/llm_open_weight_library.yaml`

### Scheduler

- Replace fixed character-per-token admission with exact tokenizer counts when
  the selected backend supports them.
- Group batches only across compatible model digest, quantization, attention
  mode, placement and draft strategy.
- Charge actual KV growth from `PlacementPlan`.
- Reject before queueing when model/placement/resource admission cannot fit.

### Selection

Selection order:

1. Validate authenticated locality/egress/license policy.
2. Filter model artifacts by required capabilities and task profile.
3. Compute placements for host inventory and context/output budget.
4. Rank feasible plans by task quality floor, TTFT/TPOT deadline and measured
   resource cost.
5. Select deterministically and record the decision digest.
6. Use a named fallback plan only when the caller/profile explicitly permits
   it.

Leaderboard rank may change candidate evaluation order but cannot authorize a
model or change the current deployed selection automatically.

### Explicit fallback removal matrix

The following branches require direct migration and removal or a typed
rejection:

- `ILLMPlugin::generateDraftTokens()` production/default fallback in
  `include/llm/llm_plugin_interface.h` and
  `InferenceEngineEnhanced::trySpeculativeGeneration()`
- Backend selection fallback to CPU in
  `BackendAwareLlamaModelHandle::selectBestBackend()`
- Requested GPU validation that allows CPU execution in
  `validateMemoryAllocation()` when the configured accelerator is unavailable
- Requested flash-attention configuration that is forced off in
  `src/llm/model_loader.cpp`

Tests must invoke public load/inference entry points, not only the planner.

### Telemetry

Expose:

- Selected model/artifact/quantization digest
- Placement and fallback reason code
- TTFT, TPOT, end-to-end latency and output tokens/s
- Prompt/output token counts
- Model/quantization/RAM/VRAM/KV/SSD bytes
- GPU layers and device split
- Active experts, expert hits, misses and offload bytes
- Draft/lookup proposals, accept/reject count and net yield
- Attention mode and allocator fragmentation
- OOM, infeasible placement, unsupported capability and page-in rates

Do not include prompts, completions or retrieved content.

## Phase 6 — qualification and release evidence

### Focused tests

Add:

- `tests/llm/test_model_capability_manifest.cpp`
- `tests/llm/test_model_selection_policy.cpp`
- `tests/llm/test_inference_placement_planner.cpp`
- `tests/llm/test_llama_placement_integration.cpp`
- `tests/llm/test_multi_token_strategy.cpp`
- `tests/llm/test_lookup_table_persistence.cpp`
- `tests/llm/test_attention_capability_gates.cpp`
- `tests/llm/test_moe_residency_contract.cpp`

All `test_*.cpp` files remain discoverable through the existing glob in
`tests/llm/CMakeLists.txt`. Add explicit module target registration only where
the existing focused harness requires it.

Add all new production `.cpp` files to the modular source lists in
`cmake/ModularBuild.cmake` and to the non-modular source ownership used by
the full LLM target. Verify both `THEMIS_BUILD_MODULAR=ON` and the supported
non-modular configuration; test-source glob discovery alone is not production
registration.

### Real-model evidence

Run outside ordinary unit CTest on retained, versioned artifacts:

| Profile | Model class | Memory | Required context | Evidence |
|---|---|---:|---:|---|
| Unified laptop | 30B–35B Q4 dense/MoE | 48 GB unified | 8K, 32K, 256K where supported | Cold/warm load, TTFT/TPOT, output tokens/s, KV/RSS, page-in, 30-minute mixed workload |
| Discrete GPU | 30B–35B Q4 | 24 GB GPU + 48–64 GB RAM | 8K, 32K, qualified max | Full/partial layer placement, GPU/CPU split, no mismatch |
| Partial offload | 30B–35B Q4 | 8–16 GB GPU + 32–64 GB RAM | 8K, 32K | PCIe/page-in, throughput, stability, explicit degraded classification |

### Release gates

- Zero silent fallback or placement mismatch.
- Benchmark and quality inputs pin the workload mix, baseline source revision,
  model/tokenizer/quantization digests, sampling settings, concurrency levels,
  prompt/output lengths, seed policy, hardware/driver and quality-set version.
  Report per-optimization and aggregate results; no gate is evaluated from an
  unspecified baseline.
- At least 20% aggregate output-token throughput improvement at matched
  concurrency on the selected optimization, or retain the baseline.
- p99 TTFT/TPOT within the approved same-profile SLO.
- No more than 0.5 percentage-point degradation on the approved
  human-reviewed task/quality set unless an architecture-specific bound is
  approved.
- No unreported OOM, swap storm or stale placement during the 30-minute run.
- Distribution-preserving features require exact-output or deterministic
  equivalence under the fixed-seed test contract.
- No prompt/completion/secret content in metrics or audit events.
- No sanitizer/race failures in focused placement, scheduler and lookup tests.

## Delivery batches

1. **Batch A — contracts and validation:** Phase 1 plus unit tests.
2. **Batch B — placement planner:** Phase 2, remove both legacy heuristics,
   and add load/admission tests.
3. **Batch C — exact multi-token path:** KV-preserving draft/verify and
   in-memory lookup
   consolidation, plus net-yield benchmarks.
4. **Batch D — persistent lookup and architecture capabilities:** RAM/SSD
   table and strict attention/MoE/loop capability gates.
5. **Batch E — portfolio routing and observability:** deterministic selection,
   response metadata and benchmark/evidence publication.
6. **Batch F — 27B–35B hardware qualification:** run all three retained
   real-model profiles and update module/root release docs only from retained
   evidence.

## Non-goals

- No runtime scraping or automatic use of leaderboard rank.
- No host-side reimplementation of sparse/linear attention, native MTP or
  model-defined layer looping.
- No generic “CPU fallback” wrapper or retained legacy allocator heuristic.
- No promise that a 4-bit file fits without measured KV and runtime buffers.
- No exactly-once or quality guarantee from speculative acceptance alone.
- No production RAM/SSD lookup table before integrity, residency and tenant
  isolation evidence exists.

## Documentation and acceptance follow-through

Update in each completed batch:

- `src/llm/API.md` and public Doxygen comments
- `src/llm/ARCHITECTURE.md`
- `src/llm/ROADMAP.md`
- `src/llm/FUTURE_ENHANCEMENTS.md`
- `config/llm_config.example.yaml`
- benchmark manifest and retained evidence locator

Do not mark a roadmap checkbox complete from source presence or synthetic
benchmark registration alone. Require the exact source revision, build
target, CTest result, model artifact digest, hardware profile and retained
measurement artifact.
