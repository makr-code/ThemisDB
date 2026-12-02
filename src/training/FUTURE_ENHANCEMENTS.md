---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Training Module - Future Enhancements

<!-- Source review: 2026-11-14; selected-ID semantics and bridge integrity are tested; production evidence gates remain open. -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md · TRAINING_PHASE_ACCEPTANCE_CHECKLIST.md -->

## Scope

- hardening and refinement of training runtime behavior
- deterministic reliability improvements for dataset/training/adapter paths
- stronger benchmark-backed guardrails for training hot paths
- benchmark coverage for the implemented bounded trainer collection-read and persisted-label pipeline paths
- benchmark coverage for the implemented pipeline selection-to-trainer path and production-backend persistence
- per-source benchmark coverage for supported in-memory/custom, JSON, AQL iterator, collection, and full-pipeline routes
- bounded DB-backed sample readers and selection-aware training for IncrementalLoRATrainer, TrainingDataIterator, and TrainingPipeline
- per-source benchmark coverage for built-in, in-memory/custom, JSON, trainBatch, AQL iterator, collection, and full-pipeline paths
- keep native AdaLoRA consumption source-neutral through bounded `ITrainingSampleProvider` batches; docs.db remains one read-only provider adapter rather than a docs-specific trainer

## Design Constraints

- training contracts remain backward compatible within major release line.
- labeling and adapter lifecycle outcomes remain explicit and deterministic.
- degraded checkpoint and enrichment paths remain observable and non-silent.
- acceleration-dependent training behavior remains bounded and diagnosable.
- selected-ID DB training filters before LIMIT and fails if any requested ID is duplicate, absent, malformed, or has empty input/output.
- AdaLoRA-TT scaling is explicit, orthogonality metadata is measured rather than asserted, and storage writes fail when no engine is configured.
- Native AdaLoRA training returns a finalized GGUF artifact only. It must not
  admit, sign, publish, reconcile, or activate the artifact in the serving
  runtime; those concerns stay behind explicit E2E gates.

## Required Interfaces

| Interface | Requirement |
|---|---|
| dataset interfaces | deterministic labeling and enrichment behavior |
| training interfaces | stable LoRA/AdaLoRA lifecycle semantics |
| checkpoint interfaces | explicit save/resume/verify behavior |
| adapter interfaces | bounded merge and serving-handoff behavior |
| DB sample reader | Existing trainer/pipeline `QueryEngine` paths retain bounded reads, input validation, and explicit failure reporting |
| DB training injection | Existing non-owning `QueryEngine` injection keeps its lifetime contract; selection-to-training behavior needs explicit integration semantics |
| Training sample provider | `ITrainingSampleProvider` emits bounded normalized records with sample ID and source URI; providers own source parsing and resource lifetime |
| AdaLoRA consumer | `AdaLoRATrainingPipeline::trainFromProvider()` owns model-backed optimization, checkpointing, and adapter export independently of source format |

## Implementation Notes

- tighten parity between checkpoint integrity behavior and training diagnostics.
- standardize incident taxonomy for labeling, enrichment, and serving classes.
- expand resilience tests for prolonged adapter lifecycle workloads.
- broaden benchmark depth for training-pipeline and checkpoint scenarios.
- preserve tested label-persistence and trainer collection-read behavior; selected IDs are filtered before the DB limit and incomplete selections fail without fallback.
- add separate DB read, conversion, and training measurements; never label synthetic or stub work as DB-backed training.
- persist auto-labeled samples before training and consume the configured target collection rather than an empty vector.
- retain focused tests for selected keys beyond the unfiltered query prefix and empty, duplicate, missing, malformed, and partial selections.
- validate TT export/import against reference adapter outputs at absolute tolerance `1e-5`; preserve effective `alpha/max_rank` and only mark orthogonality when normalized active B-column and A-row Gram matrices are each within `eps_orth`.
- validate storage reload with the configured RocksDB backend across bridge recreation/reopen before claiming restart durability; the in-memory backend test is API-path evidence only.
- verify the tensor-to-serving handoff with the real serving backend before claiming adapter activation, quality, or latency.
- keep DB read/convert/train timing separate; never label deterministic synthetic fallback as DB-backed training.
- preserve the source-neutral consumer contract: AQL and docs.db providers emit identical normalized records, and provider failures never switch to a synthetic or alternate source.
- Keep signed admission, Raft publication, replica reconciliation, and serving
  activation as independent acceptance stages rather than treating training
  export as promotion.

### Wave B B3: Multi-Task LoRA Training Enablement
**Priority:** High
**Target:** Q1–Q2 2027

- add shared LoRA base training path with task-specific projection handling
- add domain-gating support for task-conditional adapter usage during training
- add joint multi-task loss pipeline with configurable task weighting
- add ablation workflows for shared-base vs separate-adapter comparisons
- run three-task transfer/robustness benchmarks for Wave B acceptance tracking

## Test Strategy

- unit and integration suites for labeling, training, and adapter lifecycle behavior.
- regressions for checkpoint corruption, merge conflicts, and rollback edge cases.
- deterministic stress runs for training and adapter-serving handoff workloads.
- release-profile benchmark runs for mapped training targets.
- test the generated docs.db import path and model-backed `trainFromDocsDatabase()` integration with a real TinyLlama GGUF; provider unit tests alone are insufficient end-to-end evidence.
- retain focused RocksDB/QueryEngine coverage for bounded trainer reads, invalid collection names, empty data, persisted labels, and pipeline sample counts; add tests for selection-to-training semantics and remaining failure/batch boundaries.
- test selected-ID filtering before LIMIT, exact loaded-ID count, and fail-closed partial/duplicate selection behavior; verify TT scaling, orthogonality status, numerical round-trip, and storage reload.
- add benchmark smoke and comparison-report validation when per-route DB benchmarks are implemented; current `benchmarks/training/` targets do not provide those cases.

## Performance Targets

- capture same-host/profile p50/p95/p99, throughput, and peak memory for DB read, conversion/selection, LoRA update, checkpoint I/O, and end-to-end paths before release claims.
- block the mapped release gate on a throughput regression greater than 10% against its stored same-host/profile baseline; report missing model/backend/hardware coverage as not run.
- map supported input routes to benchmarks before claiming complete release-gate coverage.

## Security / Reliability

- maintain strict bounded behavior for training and checkpoint transitions.
- The docs.db provider must use read-only RocksDB access and bounded record/sample limits; caller authorization and cryptographic adapter signing remain mandatory deployment controls.
- preserve explicit failure signaling for labeling, adapter, and serving faults.
- enforce predictable degradation under capability or runtime pressure.
- keep diagnostics actionable for production training incidents.

## Native GPU LoRA/AdaLoRA Training (Target: Q2 2027 proposal)

### Scope

Implement real GPU Attention/MLP LoRA training in the patched llama.cpp fork,
then connect the existing native backend, AdaLoRA rank allocation and
source-neutral providers. Qualify Vulkan first, then CUDA; each GPU backend
requires its own capability and evidence gates. CPU-only native
tests and GPU inference offload are not GPU training evidence.

### Design Constraints

- Keep base weights frozen. Execute Attention/MLP forward/backward and LoRA
  optimizer tensor work on the selected GPU; CPU orchestration and artifact
  I/O are allowed, hidden CPU graph execution is not.
- Select backend and device explicitly. Reject missing backward/optimizer
  operators or unsupported dtype/quantization profiles before accepting a job.
  Qualify an F32 reference profile first; quantized bases and mixed precision
  need separate numerical and device-kernel validation.
- Reserve bounded VRAM for weights, activations, gradients, optimizer state
  and checkpoints before admission; isolate training contexts from serving
  and honor shared inference/database resource budgets.
- Preserve mandatory tenant identity and fenced ownership of
  `(tenant, domain, base_model_digest)`. Source documents and training records
  stay local; GPU use does not change adapter-only distribution policy.

### Required Interfaces

- Extend the existing training job/backend contract with selected backend,
  device identity, validated capability profile and memory budget; do not
  introduce a parallel trainer or implicit fallback.
- Report progress, cancellation and explicit device/operator/OOM failures.
  Checkpoints bind model/tokenizer, target shapes, rank masks, optimizer
  state, RNG state and dtype/profile for supported resume.
- Preserve the existing finalized artifact/admission interface and immutable
  digest identity; CPU/GPU serving consumes the same validated adapter format,
  not device pointers or distributed training documents.

### Implementation Notes

Inventory the actual forward/backward/optimizer operators for the native
Attention/MLP graph and implement missing device kernels in the fork before
enabling a profile. Verify device residency with execution traces, rather than
infer it from `n_gpu_layers` or a successful Vulkan/CUDA build. Synchronize GPU work
before checkpoint/export and release buffers only after outstanding work ends.
AdaLoRA mask/rank changes must update the device graph and optimizer state
without updating frozen base tensors.

### Test Strategy

- Use a real GPU and real GGUF fixtures to verify updates for every configured
  Attention/MLP A/B target, unchanged base bytes, finite gradients and reduced
  loss. Missing hardware is not run, never a passing simulation.
- For the F32 reference profile, compare CPU/GPU forward outputs, gradients
  and one-step updates with `atol=1e-5`, `rtol=1e-4`; define and record separate
  tolerances before admitting other profiles. Do not require byte-identical
  cross-device floating-point training.
- Exercise GPU-trained GGUF export/load/inference, rank changes,
  checkpoint/resume, cancellation, OOM, device loss and concurrent serving.
  Interrupted or stale-owner jobs must not publish partially trained artifacts.

### Performance Targets

Record time to the same target loss, training tokens/s, peak VRAM,
checkpoint/export time and concurrent inference/DB p95/p99 against an
equivalent CPU run with the same model, samples, rank and optimizer.
Peak usage must stay within the admitted device budget; the existing
same-profile throughput regression threshold of 10% also applies to GPU
training. Ratify hardware-specific speedup and contention budgets from real
baselines; no numerical speedup is claimed without those measurements.

### Security / Reliability

Authorize local samples before training and retain provenance, signing and
quality approval before publication. GPU failures stop the job explicitly;
there is no silent CPU fallback, synthetic gradient path or auto-promotion.
Cancellation and owner-epoch changes fence checkpoint/export/publication,
and release device resources without disrupting unrelated serving jobs.

## Native Specialization to Multi-LoRA Serving (Proposal; Q2 2027)

### Scope

Qualify authorized DB-backed AdaLoRA training and explicit promotion to
Multi-LoRA serving on smaller local models, optionally via tensor artifact
representations. Reuse existing providers/trainers/managers; this proposal
does not claim full-model training, signed deployment or current quality gains.

### Design Constraints

- Keep base weights frozen and declare actual target tensors; the current
  native pipeline trains block-sharded `output.weight`, not arbitrary
  transformer layers.
- Preserve bounded source-neutral sample batches, adaptive rank and gradient/
  token/memory limits; authorization is a caller/deployment obligation until
  the required path is explicitly enforced.
- Training and generation use separate wrapper contexts. Schedule training
  under shared DB/inference resource admission, not on request threads or
  inside long-held transactions.
- Separate artifact production, signing/validation, quality approval, serving
  residency and request activation; no automatic online learning from
  unreviewed answers or retrieved instructions.

### Required Interfaces

- A manifest binding source/sample or supported snapshot fingerprint,
  split/dedup policy, base/tokenizer identity, target tensor names/shapes,
  rank schedule/budget, alpha/scaling, optimizer, seed and output digest.
- Explicit promotion/revocation/rollback linked to Multi-LoRA artifact
  identity and per-request activation; concurrent composition is a separate
  backend capability from loading multiple adapters.
- Optional AdaLoRA-to-TT export/import with dtype/layout/profile, scale/rank,
  measured reconstruction error and verified consumer bridge.

### Implementation Notes

- Preserve the current GGUF handoff and explicit load rejection, but add
  owner-approved quality/trust gates before production promotion.
- Do not generalize the signed snapshot path in the LLM module to all native
  pipeline exports; signing/authorization gaps remain path-specific.
- Define incremental retraining on source/model/profile changes and revoke
  affected artifacts when policy requires it. Deleting source rows alone
  does not demonstrate removal of memorized training information from weights.
- TT storage/fingerprint similarity does not establish semantic adapter
  interchangeability, exact equivalence or direct compressed llama.cpp execution.

### Test Strategy

- Real-GGUF training/export/load/inference with measured loss and held-out task
  results; cover provider failure, bounded batches, rank reallocation,
  interrupted checkpoints and incompatible base/target shapes.
- Verify signed/trusted promotion where implemented, unauthorized source
  rejection at the owning boundary, and rollback with in-flight requests.
- Test TT round-trip of reconstructed scaled updates and downstream outputs
  against the native artifact; cover zero/pruned ranks and non-finite data.
- Ablate base-only, RAG, adapter-only, RAG+adapter and tensor-enabled variants;
  use source-grouped train/validation splits to avoid overlapping-chunk leakage.

### Performance Targets

Report held-out task quality/forgetting, rank/parameter count, samples/target
tokens, training/checkpoint/export/load time, RAM/VRAM, inference TTFT and DB
p95/p99 under contention. Ratify numeric gates after a real model-backed
baseline; lifecycle microbenchmarks alone are not end-to-end evidence.

### Security / Reliability

Bound datasets, artifact sizes, training resources and promotion privileges.
Require explicit provenance/consent policy, artifact trust and audit retention.
Reject required-adapter failure rather than silently serve base-model output.
Support policy-driven revocation/retraining; do not promise machine unlearning.

Research anchors: [LoRA](https://arxiv.org/abs/2106.09685) and
[AdaLoRA](https://arxiv.org/abs/2303.10512), already referenced in
[the module roadmap](ROADMAP.md), motivate low-rank specialization, not
ThemisDB-specific performance or full-model-training claims.

## Future DB-Backed Training Data Path Benchmarks

### Scope
- No DB-backed training-data benchmark currently exists in `benchmarks/training/`. Add measurements for trainer collection reads, persisted-label pipeline runs, and the separate `llm` AQL iterator; include other input routes only after verifying that the current implementation supports them.

### Design Constraints
- DB paths use an isolated RocksDB-backed `QueryEngine` fixture and deterministic records.
- Query/collection failure must not silently fall back to synthetic samples.
- Model-backed fine-tuning requires a real GGUF artifact and is reported separately from the CPU LoRA update-core benchmark.

### Required Interfaces
- Preserve the existing non-owning `QueryEngine` contracts for `IncrementalLoRATrainer` and `TrainingPipeline`.
- Measure trainer reads and pipeline persistence separately. When DB selection is enabled, `TrainingPipeline` passes selected IDs to `trainSelected()`; verify selection completeness and failure behavior independently.
- `TrainingDataIterator` is owned by `llm`; retain its bounded AQL batch contract and report it as a separate path.

### Test Strategy
- Extend the existing RocksDB tests to cover sample contents, malformed rows, limits, failed queries, and the selection/trainer boundary where applicable.
- Run benchmark executables separately from CTest; verify temporary database cleanup and machine-readable output when that reporting is implemented.
- `TrainingDataIterator` must execute a read-only AQL query and return bounded stable batches.
- `IncrementalLoRATrainer` and `TrainingPipeline` must accept a non-owning `QueryEngine` while preserving existing constructor call sites.
- Auto-labeled sample persistence and trainer reads must use the configured source/target collections.
- When data selection is enabled, training must be restricted to the returned sample IDs; no selected IDs or an unavailable DB engine is an explicit failure.

### Test Strategy
- Verify exact sample counts and content for each DB reader; cover empty, malformed, limited, and failed-query cases.
- Verify that the training sample count equals the selected ID count when data selection is enabled.
- Run each benchmark path in CTest with temporary DB cleanup and valid JSON output.

### Performance Targets
- Report database read, sample conversion, LoRA update, and end-to-end p50/p95 elapsed time, samples/s, and bytes/s separately.
- Compare the same host/profile against its stored baseline; flag throughput regression above 10 percent. Do not compare model-backed and CPU-core-only cases as equivalent workloads.

### Security / Reliability
- Validate collection identifiers before AQL construction and bind all data values.
- Bound result count and batch memory; expose skipped/invalid sample counts.
- Keep benchmark fixtures isolated; no model, prompt, or tenant data may be written outside the temporary benchmark DB.

## Planning Traceability

- Wave B dependency planning issue: `#5039`
- Upstream planning context: Wave C `#5040`, Wave A `#5038`
## Wave B Acceptance Gates (B3)

- average task performance gain ≥ +8% vs single-task baseline
- training-time increase ≤ 15% across benchmarked multi-task workloads
- robust convergence and stability across configured task-weight schedules

## Related Documents

- AI wave tracker: `../ai/ROADMAP.md`
- LLM wave tracker: `../llm/ROADMAP.md`
- bibliography: `../../docs/research/ml_enhancements_bibliography.md`
- issue scope: `https://github.com/makr-code/ThemisDB/issues/5039`
