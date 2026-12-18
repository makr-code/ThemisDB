---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-06"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "ROADMAP.md"
  - "FUTURE_ENHANCEMENTS.md"
  - "../../include/training/adalora_training_pipeline.h"
  - "../../include/training/ada_lora_adapter.h"
  - "../../include/training/lora_data_selection.h"
Related_Milestone: "DOC-WEEKLY-2026-W46"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Training Module

<!-- Status: current | source paths and dataflow reviewed: 2026-12-05 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The training module composes auto-labeling and enrichment behavior, LoRA/AdaLoRA training lifecycle behavior, checkpoint/provenance handling, and training-pipeline orchestration into a bounded subsystem.

## Provider / consumer boundary

- **Provides:** [`DataSelectionPipeline`](../../include/training/lora_data_selection.h)
  is composed by the [RAG continuous-learning orchestrator](../rag/continuous_learning_orchestrator.cpp).
  [`AdaLoRATrainingPipeline`](../../include/training/adalora_training_pipeline.h)
  consumes source-neutral records and produces a result and adapter artifact.
- **Consumes:** `train()` adapts `TrainingDataIterator` through an AQL provider;
  `trainFromDocsDatabase()` constructs a read-only docs.db provider; both call
  `trainFromProvider()` with a dedicated `LlamaWrapper`. The
  [modular build](../../cmake/ModularBuild.cmake) includes the AdaLoRA pipeline
  only with `THEMIS_ENABLE_LLM`; its [model-backed test](../../tests/training/test_adalora_training_pipeline.cpp)
  skips without `THEMIS_TEST_MODEL_PATH`. Provider-only tests are not model
  training or serving evidence.
- **Contract:** provider and wrapper are borrowed for a synchronous call;
  the caller authorizes the source and must not concurrently use that model
  for inference. Bounded reads, provider errors, identity mismatch and export
  failures are reported in the result; training success does not imply signed
  artifact admission or serving authorization. The provider interface does not
  enforce tenant isolation. Native artifact admission, execution isolation and
  caller authorization are separate integration responsibilities.
- **Target:** preserve source adapters and typed composition, rather than a
  universal trainer base; [roadmap](ROADMAP.md) tracks source authorization,
  artifact trust, recovery and representative model-backed measurements. The
  proposed LoRETTA/SuperLoRA/TRAC and GaLore work shares job identity,
  provenance, admission and distribution contracts but keeps adapter-runtime
  activation distinct from full-model promotion; none of those method paths is
  currently implemented or validated.

The [developer-wiki status](../../ai_context/developer_llm_wiki/WIKI_STATUS.json)
was full-synced on 2026-12-06 and includes this proposal. It remains navigation
context only; source files and module contracts linked below determine current
behavior.

## Komponenten

1. Dataset preparation plane
- auto-labeling, domain labeling, modality parsing, and graph enrichment behavior

2. Adapter training plane
- LoRA/AdaLoRA adapter, merge, checkpoint, and serving-handoff behavior
- `AdaLoRAAdapter` stores the transposed internal factors `Qᵀ` and `Pᵀ`, a
  per-triplet Λ, mask, per-weight sensitivity/uncertainty EMAs, scores, and a
  successful optimizer-step counter. Its effective update is
  `alpha/(r_init+1e-5) · P·diag(Λ_masked)·Q`. Global top-budget allocation is
  deterministic and masks rather than moves triplets, so later scoring can
  reactivate them. `finalize()` compacts the active set; `exportToLoRA()` folds
  Λ and the AdaLoRA scale into standard factors at the requested target alpha.
- `setBudgetSchedule()` implements the exact cubic schedule. When a horizon and
  `delta_t` are supplied, successful optimizer steps trigger reallocation
  inside the budget phase. The analytical orthogonality penalty/gradients cover
  the full physical P/Q rank, including masked triplets; optimizer steps apply
  that term to all P/Q components while task-loss gradients and Λ updates remain
  mask-gated.
- Checkpoint v3 persists the factors, Λ, masks, sensitivity state, scores,
  schedule, step count, betas, regularization weight, and rank configuration.
  Loading rejects every non-v3 version and replaces adapter state only after
  complete validation and checksum verification.
- The provider pipeline finalizes rank allocation and calls `exportToLoRA()`
  before GGUF serialization. Its writer validates shard layouts, folds each
  active Λ into standard factors, and compensates for per-shard ranks when
  concatenating the output tensors. This closes the local math-to-GGUF fold;
  it does not wire the separate llama.cpp backend into signed admission.

3. Governance and orchestration plane
- provenance tracking, data selection, and end-to-end training pipeline behavior

## Datenfluss

- Prepared input paths: AQL built-in samples, custom/in-memory samples, JSON import, and `TrainingData` batch composition.
- DB-backed training paths: `TrainingPipeline` requires a
  `TrainingDataAccessPolicy` and evaluates it before labeling source reads and
  selection reads. `IncrementalLoRATrainer` requires an explicit caller and an
  allow decision for its configured training collection before AQL executes.
  Missing, denied, or throwing policy decisions are reported as failures
  without reading rows or falling back to synthetic data. The no-engine
  constructors remain the distinct offline/test path.
- AdaLoRA provider/consumer path: `ITrainingSampleProvider` normalizes source-specific records into bounded `TrainingSampleRecord` batches. `AqlTrainingSampleProvider` adapts `TrainingDataIterator` for authorized collections. `DocsDbTrainingSampleProvider` opens generated RocksDB read-only, prefers full `chunk_` records, and falls back to legacy `doc_` previews. `AdaLoRATrainingPipeline::trainFromProvider()` is the source-neutral consumer and owns tokenization, frozen-model forward passes, AdaLoRA updates, checkpoints, and GGUF export.
- Selection-to-training path: `TrainingPipeline` passes selected sample IDs to `IncrementalLoRATrainer::trainSelected()`. The DB query filters `_key` against the requested IDs before applying a limit equal to the unique selected-ID count. Empty, duplicate, or missing IDs and records with invalid/empty input or output fail closed; this path does not fall back to collection-wide or synthetic training.
- End-to-end path: `TrainingPipeline` wires the same `QueryEngine` and
  `TrainingDataAccessPolicy` through labeling, selection, and training; stage
  timings remain observable independently. The labeling source and
  selection/training target are separate policy decisions.
- Data-source timings are reported separately from LoRA updates; DB failures never count as a successful DB-backed run.
- The benchmark covers preparation-only and DB-backed CPU paths without a model artifact. Actual model-backed LoRA cases require a real GGUF and remain unmeasured when the preflight cannot find one.

### Collection pipeline to IncrementalLoRATrainer (source inspection; 2026-11-30)

`TrainingPipeline::run()` composes the optional preparation stages and then
calls `IncrementalLoRATrainer::train()` or `trainSelected()`. With an injected
`QueryEngine`, data selection reads up to `target_samples` from the configured
training/target collection, projects `_key`, `input`, and `output` into
selection candidates, and passes the selected `_key` values to the trainer.
The trainer runs a second query filtered by those keys before applying the
selected-count limit, validates unique/non-empty IDs and non-empty string
inputs/outputs, and fails if any selected key does not resolve. The query
returns only `_key`, `input`, and `output`; the loaded training vector retains
only input/output strings, not source IDs or revisions. Selection and training
are separate reads without a source revision or shared snapshot, so a mutable
record can change after selection while keeping the same `_key`.
`target_samples` and `max_training_samples` bound row counts, but the query
response and copied string pairs are materialized and this path has no explicit
per-record or aggregate text-byte limit. These counts do not establish an
end-to-end memory cap; no peak-memory measurement is claimed.

The orchestration stages named "quality" and "drift" are not current
data-validation guarantees: `checkDataQuality()` returns a zero-sample passing
report, and `detectLabelDrift()` returns no drift without querying a reference
or current dataset. Their stage timing/callbacks therefore do not prove that
the selected rows passed quality checks or that drift was measured.

This path does update LoRA matrices, but it is not the native base-model
language-model path: `encodeSample()` maps each text string to a fixed-size
deterministic character-hash-seeded Gaussian feature vector, and the CPU/GPU
training steps optimize MSE between those vectors. The LLM-enabled CPU path
uses the configured Adam/LoRA+ optimizer; the CUDA/HIP path uses its GPU SGD
optimizer. No tokenizer, frozen `LlamaWrapper`, token labels, or causal
attention mask participates. Without a
`QueryEngine`, the trainer intentionally uses deterministic synthetic vectors;
with `training_data.size() == 0`, that path can still execute steps while
reporting zero dataset samples. Without `THEMIS_ENABLE_LLM`, the update
dispatch returns a simulated loss; the normal non-throwing path can still
report success and register a version. Stored-version `evaluate()` has no
wired validation source and returns success with zero metrics ("not measured").
Do not treat these results as held-out language-model quality or compare their
MSE with AdaLoRA token cross-entropy.

The trainer's successful `registerVersion()` writes an in-process version
record only. A `TrainingPipeline::run()` does not activate a serving adapter;
`deployVersionEx()` is a separate operation and requires the caller's injected
router. Intermediate weight checkpoints are also distinct from the pipeline's
optional `LoRACheckpointManager`: `TrainingPipeline` initializes that manager
for calibration-manifest persistence, while trainer weight saves require its
checkpointing switch to be explicitly enabled. When enabled, the trainer saves
after configured update intervals; there is no unconditional final weight
checkpoint. The metadata records version, epoch, step, loss and accuracy,
while the payload stores LoRA weight tensors. It does not persist optimizer
moments, data cursor/source revision, or model/tokenizer identity.
`resumeFromCheckpoint()` restores available weights and calls
`train(INCREMENTAL)` again; this is not an exact restart at the saved data
position. The training APIs are synchronous and expose no cancellation token.
See [`training_pipeline.cpp`](training_pipeline.cpp),
[`incremental_lora_trainer.cpp`](incremental_lora_trainer.cpp), and the
[public ownership/error contract](../../include/training/TRAINING_CONTRACT.md).

### RAG continuous-learning consumer: selection is not training

The RAG `ContinuousLearningOrchestrator` constructs and calls the training
module's `DataSelectionPipeline` over interaction-derived candidates. In
`runLoRARetraining()`, the selected samples are not passed to
`IncrementalLoRATrainer` or another training backend: the source marks that
handoff as future work. The method can still reset feedback state, increment
`lora_retraining_count`, and optionally call `deployABTest()` for the existing
adapter ID. Those events therefore do not evidence that weights were trained
or a new artifact was activated. The injected `trainer_for_federation_` is
used by the separate federation-round handler to export gradients, not by this
retraining method. See
[`continuous_learning_orchestrator.cpp`](../rag/continuous_learning_orchestrator.cpp);
the training-roadmap gaps do not claim ownership of that RAG integration.

The provider boundary does not grant data access: callers must authorize a source
before use. The docs.db adapter is not a docs-specific trainer; it only translates
the repository's RocksDB record format. Cryptographic signing of trained artifacts
is not implemented by this path and remains a deployment gate.

### AdaLoRA end-to-end boundaries (source inspection; 2026-12-05)

1. **Local source to artifact.** A caller supplies an AQL iterator or the
   read-only docs.db provider to `trainFromProvider()`. The latter reads JSON
   under `chunk_` or, if absent, `doc_`; record keys become sample IDs and
   `doc_id`/`file_path` become source references. The extracted record and the
   `TrainingSampleRecord` interface do not carry a tenant. The caller must
   authorize the source. Provider batches are bounded, but the consumer
   materializes accepted records and tokenized samples; the default accepted
   text/identity byte limit is 64 MiB, not a bound on all model/logit memory.
   The synchronous API has no cancellation input. It checks the base GGUF
   digest, trains only output shards, writes a version-3 checkpoint, finalizes
   the active rank set, and folds the masked P·Λ·Q update into F32
   `output.weight.lora_a/b` tensors in GGUF. It does not load the exported
   artifact into the serving model. A failed export can leave the checkpoint
   on disk; there is no signed cluster publication in this path.
   Sources: [provider](docs_db_training_sample_provider.cpp),
   [consumer](adalora_training_pipeline.cpp), and
   [configuration](../../include/training/adalora_training_pipeline.h).
   No non-test job, service, CLI, or request-handler caller of these entry
   points was found in the inspected source references; this is a directly
   callable C++ path, not evidence of scheduled or request-triggered training.
   The model-backed [test](../../tests/training/test_adalora_training_pipeline.cpp)
   skips without `THEMIS_TEST_MODEL_PATH`; CMake omits it when
   `THEMIS_ENABLE_LLM` is off and classifies its target as benchmark tier.
   Registration or a test source is not proof of an executed model-backed run.
2. **MVCC source to orchestrated artifact.** The separate
   [snapshot reader](../llm/lora_framework/training_snapshot.cpp) reads
   `lora_ds:<collection>:<record_key>` at an HLC timestamp and fingerprints
   versioned JSON records. Its selector v1 and key have no explicit tenant;
   retention pinning is conditional on a configured registry.
   The [orchestrator](../llm/lora_framework/lora_orchestrator.cpp) passes
   materialized records to an injected backend, checks cancellation after the
   backend, verifies/stores the package, verifies snapshot provenance and,
   subject to signature policy and configured services, signs and converts.
   Its local job can complete with `registered=false`; this is not a serving
   or Raft-commit acknowledgement. The native provider pipeline is not wired
   as this backend in the inspected source. The snapshot reader first collects
   all matching base keys and then performs version lookups up to the selected
   record limit. Checked base-key and version scans now propagate storage
   failures without publishing partial rows or a fingerprint. The scans
   still lack a shared RocksDB snapshot and a materialization budget. An
   independently linked corruption test intermittently observed an unreleased
   pin after storage failure; pin-release handling remains under investigation.
3. **Artifact to serving and peers.** `LlamaWrapper` delegates adapter loading
   and request binding to `MultiLoRAManager`; the exported file alone does not
   establish authorization, durable cluster state or another shard's readiness.
   The [LLM architecture](../llm/ARCHITECTURE.md#adalora-publication-and-consumption-boundary)
   records the actual ingress, cache and distribution gaps.

These are source observations, not E2E runtime or performance measurements.
The [roadmap](ROADMAP.md#native-hybrid-specialization-proposal-target-q2-2027)
tracks tenant-scoped ownership, checked snapshot reads, cancellation and
recovery; no source documents should be sent to consumer shards.

## Schnittstellen

### Role in the native database/LLM hybrid (design target; 2026-11-13)

AdaLoRA is the specialization plane for smaller local base models; retrieval
remains the current, permission-aware evidence plane. The serving plane uses
approved Multi-LoRA artifacts, while tensor layers can organize/compress
artifacts and guide retrieval. These are complementary responsibilities, not
proof that training embeds all database knowledge or removes context limits.

The current native pipeline targets block-sharded `output.weight`, using
frozen-model hidden states/logits and bounded source-neutral batches. Do not
describe it as full-model or arbitrary-layer training. Training exports a GGUF
artifact only and does not load or promote it into serving. Export success is
not signed admission, Raft publication, replica reconciliation, serving
activation, proof of quality, or proof of concurrent multi-adapter composition.

### AdaLoRA identity and checkpoint boundary (source-verified; 2026-11-30)

In [`adalora_training_pipeline.cpp`](adalora_training_pipeline.cpp), the model
is loaded only when the wrapper has none; the loaded model fingerprint is then
compared with the SHA-256 of the configured path. A mismatch fails before
checkpoint reuse or export. The model-backed
[test](../../tests/training/test_adalora_training_pipeline.cpp) covers a
different already-loaded model and skips without the specified model artifact.

The current
[checkpoint writer/loader](ada_lora_adapter.cpp) writes version 3 and restores
the complete adapter state into a temporary implementation before swapping it
into place after validation. Versions 1 and 2 have no migration reader.
Before warm-start training, the
pipeline also checks ordered shard names, individual input/output dimensions,
maximum ranks and alpha against the model and requested configuration, without
copying weight tensors. Its FNV checksum detects accidental
corruption but is not artifact authentication; end-to-end resume and deployment
trust still require the [roadmap](ROADMAP.md) recovery and signing gates.

#### Dataset, token, checkpoint, and result identity

The provider record is exactly `sample_id`, `source_uri`, `instruction`,
`input`, `output`, and positive finite `weight`; it has no tenant, source
revision/snapshot, dataset digest, tokenizer identity, or model-generation
field. The AQL adapter consumes the `llm`-owned `TrainingDataIterator`: that
iterator accepts one-collection conjunctive read queries, materializes and
shuffles its bounded sample buffer, and assigns the entity `_key` as
`sample_id`. `TrainingDataIterator::initialize()` currently ignores the
`AdapterMetadata` supplied by the AQL adapter. The provider maps the sample ID
and optional `source_uri` metadata (otherwise `"aql"`) and copies only
instruction/input/output/weight; optional graph, vector, and relational context
fields are not forwarded. See
[`training_data_iterator.cpp`](../llm/training_data_iterator.cpp) and
[`training_sample_provider.h`](../../include/training/training_sample_provider.h).

The docs.db provider opens RocksDB read-only and selects the `chunk_` keyspace
when any chunk record is present, otherwise the `doc_` keyspace. It reads
`text` for chunks or `themis_metadata.vector.text_content` for legacy previews,
splits qualifying text into a fixed instruction/context and completion,
identifies the record key as `sample_id`, and uses `doc_id` or `file_path` as
`source_uri` (falling back to the key). Neither adapter pins or records a
source revision. They therefore provide source labels, not reproducible
dataset-snapshot identity.

`trainFromProvider()` validates configuration, initializes the provider with
`max_samples` and `provider_batch_size`, rejects records with empty output or
non-finite/non-positive weight, and counts identity plus text bytes against
`max_sample_bytes` and `max_training_data_bytes`. It then materializes accepted
records in a vector before tokenization; provider batch size bounds each read,
not total memory. `TrainingDataIterator` likewise materializes rows before
returning batches. The text-byte limits do not bound tokenizer/model activations
or the per-target full-vocabulary logits. The result does not report bytes
scanned, rejected-record reasons/counts, tokenization drops, or peak memory.
The [configuration defaults](../../include/training/adalora_training_pipeline.h)
are 1,024 samples, 16 provider records per read, 256 KiB per sample, 64 MiB
aggregate sample identity/text, and a 512-token sequence; these are configurable
limits, not measured memory ceilings.

The consumer concatenates non-empty instruction and input with a newline for
the prompt, tokenizes the output separately as targets, truncates targets to
the first `max_sequence_length - 1` tokens, and truncates an overlong prompt
from its left side to fit. There is no explicit padding or attention-mask
argument in this per-sample path; the per-sample optimizer step has one row per
output target token and uses the preceding causal-model hidden state/logits.
Prompt positions are context only and do not contribute loss. The actual
objective is softmax next-token cross-entropy over target tokens;
`AdaLoRAAdapter` clips the combined gradient norm and updates P, Λ, and Q
through its equivalent transposed factor storage, then periodically masks
triplets by the global rank budget.
Although a sample weight is passed for every target row, the adapter normalizes
by the sum of those same weights, so for the current one-sample optimizer call
the weight cancels and does not change its relative contribution.
`provider_batch_size` is not the optimizer batch size: updates are per sample
per epoch. Export writes F32 `output.weight.lora_a` with GGUF dimensions
`(hidden_size, total_active_rank)` and `output.weight.lora_b` with dimensions
`(total_active_rank, vocabulary_size)` after concatenating the vocabulary
shards. `exportToLoRA()` folds Λ and the initial-rank scale into the exported
factors; the writer adjusts each shard for the combined GGUF rank.

The configured base GGUF file is SHA-256 checked against the loaded wrapper;
this is the only persisted model identity. No tokenizer digest or independent
tokenizer generation is recorded. The version-3 AdaLoRA checkpoint stores the
base fingerprint, P/Λ/Q factors, masks, sensitivity EMAs, rank schedule, step
counter, betas, regularization weight, and rank configuration with an FNV-1a
accidental-corruption checksum. It does not store source/sample revision,
tokenizer, epoch/sample cursor, or optimizer state. A pre-existing checkpoint
is loaded as adapter weights before the configured epoch loop; that loop starts
again from its beginning, so this is a warm-start, not exact job resume.

After each configured epoch, the checkpoint is written through a `.tmp` file
and atomically replaced. GGUF export happens after checkpointing and refuses
to overwrite an existing final adapter path. Its metadata includes adapter
name/type/architecture, LoRA alpha, base-model SHA-256, and source name; it
does not include dataset revision/sample IDs, query, tokenizer identity,
training configuration, or loss/count metrics. The result reports success,
error text, paths, read/trained counts, target-token count, update count,
final rank, mean loss, and model fingerprint, but has no durable job ID or
stage-specific publication state. If export fails, the result is unsuccessful even though the checkpoint can
remain on disk. A retry with that existing final output path fails rather than
deduplicating the request. The pipeline does not perform local model activation;
artifact admission, cluster registration, and serving readiness remain separate
integration responsibilities.

For AdaLoRA result counts, `samples_read` is the accepted tokenizable sample
count after preparation, while `samples_trained` and `optimizer_steps`
increment per sample per epoch (not per unique source record); target-token
count and mean loss are also accumulated across epochs. On a failure after
training begins, these counters may describe partial work while `success`
remains false. The consumer must inspect both the success/error fields and
which files exist; a nonzero count alone is not a completed artifact.

Proposed lifecycle: authorize source -> bind sample/snapshot provenance ->
train under rank/token/memory limits -> checkpoint/export -> validate held-out
quality and artifact/base compatibility -> explicitly promote -> request-pinned
Multi-LoRA serving -> monitor/rollback. Keep training on a dedicated wrapper,
outside interactive request threads and without long-held DB locks.

Tensor export through
[`AdaLoraTTBridge`](../../include/training/adalora_tt_bridge.h) uses the folded
plain-LoRA factors, preserving the active mask, Λ values, and effective scale
before TT decomposition. It checks orthogonality of normalized active
directions against `eps_orth`; it does not orthogonalize them. Complete exports
are serialized through `TensorNetworkStorageEngine` metadata. Durable restart
behavior depends on the configured backend, and the fingerprint index is
in-process. `mapAdapter()` is an injectable hook, not a proven serving handoff;
no adapter-switch latency claim is supported. See [the detailed
backlog](FUTURE_ENHANCEMENTS.md) and [native inference
architecture](../llm/ARCHITECTURE.md).

`AdaLoraTTBridge` remains a library capability rather than an established
production job or serving path. Semantic call-hierarchy results locate
`exportToTT()` callers in tests only; the focused hardening test does not prove
host activation, authorization, or restart behavior with the configured
RocksDB backend.

| Contract | Behavior |
|---|---|
| dataset contract | deterministic sample extraction and enrichment behavior |
| training contract | explicit LoRA training, checkpoint, and resume semantics |
| adapter contract | bounded adapter merge and serving-handoff behavior |
| governance contract | explicit provenance and selection lifecycle behavior |

## Fehlerpfade und Resilienz

- invalid training or labeling inputs surface explicit failures.
- checkpoint and adapter lifecycle faults remain diagnosable and non-silent.
- enrichment and provenance failures remain observable.
- capability-gated GPU paths degrade explicitly by runtime configuration.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Provider as ITrainingSampleProvider
    participant Pipeline as AdaLoRATrainingPipeline
    participant Model as Frozen base model
    participant Artifact as Checkpoint / GGUF export
    Provider-->>Pipeline: bounded TrainingSampleRecord batches
    Pipeline->>Pipeline: tokenize and prepare batches
    Pipeline->>Model: frozen-model forward pass
    Model-->>Pipeline: hidden states / logits
    Pipeline->>Pipeline: apply AdaLoRA updates
    Pipeline->>Artifact: checkpoint and export
    Artifact-->>Pipeline: output status
```

**Kurzinterpretation:** This is the provider-based AdaLoRA path described for
`trainFromProvider()`. It does not imply full-model training, signed artifact
promotion, or that every training input uses this provider interface.

## Nicht-Ziele

- The current native pipeline does not establish full-transformer or arbitrary
  layer training; it targets block-sharded `output.weight`.
- This module enforces its explicit `TrainingDataAccessPolicy` for DB-backed
  incremental training and pipeline labeling/selection reads. It does not
  cryptographically sign trained artifacts or establish authorization for other
  direct provider consumers; those remain caller/integration responsibilities.
- Successful adapter loading is not a measured quality gate or proof of
  concurrent multi-adapter composition.

## Sourcecode Verification (Module: training/architecture)

- Verified files:
  - src/training/auto_labeler.cpp
  - src/training/incremental_lora_trainer.cpp
  - src/training/knowledge_graph_enricher.cpp
  - src/training/lora_adapter.cpp
  - src/training/ada_lora_adapter.cpp
  - src/training/adalora_training_pipeline.cpp
  - src/training/docs_db_training_sample_provider.cpp
  - src/training/lora_checkpoint_manager.cpp
  - src/training/lora_adapter_merger.cpp
  - src/training/provenance_tracker.cpp
  - src/training/training_pipeline.cpp
  - src/llm/training_data_iterator.cpp
  - include/training/adalora_training_pipeline.h
  - include/training/training_sample_provider.h
  - include/training/training_pipeline.h
  - include/training/TRAINING_CONTRACT.md
  - tests/training/test_adalora_training_pipeline.cpp
  - tests/training/CMakeLists.txt
  - cmake/ModularBuild.cmake
- Verified architecture claims:
  - dataset + adapter-training + governance/orchestration plane split
  - selected-ID collection refetch, missing source revision, and placeholder quality/drift results
  - distinction between feature-vector MSE, deterministic synthetic/no-LLM paths, and model-backed next-token AdaLoRA
  - separate training-result registration, local adapter load, router deployment, and signed artifact admission boundaries
  - AdaLoRA source/token/checkpoint/export identity and partial outcome boundaries
  - LLM build gate and model-backed test skip; no runtime E2E or performance evidence inferred

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| llm | `include/llm/` | LLM inference layer provides model interfaces for adapter training and serving handoff |
| rag | `include/rag/` | RAG module provides document/entity data feeds for auto-labeling and graph enrichment |
| index | `include/index/` | Index structures used for embedding lookups during data-selection and evaluation |
| storage | `include/storage/` | Persists training checkpoints and adapter artifacts |
| observability (utils) | `include/utils/tracing.h`, `audit_logger.h` | Training pipeline audit and telemetry |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| rag | `include/training/lora_data_selection.h` | `ContinuousLearningOrchestrator` composes `DataSelectionPipeline` for RAG retraining; see `include/rag/continuous_learning_orchestrator.h` and `src/rag/continuous_learning_orchestrator.cpp` |

## Integration Points

### Critical Integration: LLM Adapter Serving Handoff
**Files:** `src/training/incremental_lora_trainer.cpp`, `include/training/adapter_serving.h` ↔ the injected `ILLMRouter`.
**Contract:** `deployVersionEx()` and `rollbackVersionEx()` return a `DeployResult`; the caller checks the result and confirms the external router state. Router availability and the traffic-weight update are separate from training success.
**Thread Safety:** The trainer protects router access and serializes weight updates with `router_mutex_`. Atomic request-level routing behavior is the injected router implementation's contract, not an adapter-object swap performed by this module.

### Critical Integration: RAG LoRA Data Selection
**Files:** `src/rag/continuous_learning_orchestrator.cpp` ↔ `include/training/lora_data_selection.h`
**Contract:** The RAG continuous-learning orchestrator owns and calls `DataSelectionPipeline` to select candidate samples before retraining. This is separate from `TrainingPipeline`'s selection stage: the latter passes selected IDs to `trainSelected()`, whose DB query filters by those IDs before applying its bounded limit and rejects incomplete selected sets.
**Thread Safety:** Ownership and synchronization are defined by the RAG orchestrator and training selection interfaces; do not assume there is no shared mutable state without checking those contracts.

## Verweise

- [Module README](README.md) · [Module roadmap](ROADMAP.md) ·
  [Future enhancements](FUTURE_ENHANCEMENTS.md) · [API contract](API.md)
- [`adalora_training_pipeline.h`](../../include/training/adalora_training_pipeline.h) ·
  [`ada_lora_adapter.h`](../../include/training/ada_lora_adapter.h) ·
  [`lora_data_selection.h`](../../include/training/lora_data_selection.h)
- Implementation and test references are listed in the source verification and
  integration sections above.

## Planning Traceability

- Wave B dependency planning issue: `#5039`
- Upstream planning context: Wave C `#5040`, Wave A `#5038`
- Note:
  - Wave B tracking issue: `https://github.com/makr-code/ThemisDB/issues/5039`
  - dependent Wave A issue: `https://github.com/makr-code/ThemisDB/issues/5038`
  - follow-on Wave C issue: `https://github.com/makr-code/ThemisDB/issues/5040`
