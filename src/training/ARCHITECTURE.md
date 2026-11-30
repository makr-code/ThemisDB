---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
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

<!-- Status: current | source paths and dataflow reviewed: 2026-10-31 -->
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
  artifact trust, recovery and representative model-backed measurements.

## Komponenten

1. Dataset preparation plane
- auto-labeling, domain labeling, modality parsing, and graph enrichment behavior

2. Adapter training plane
- LoRA/AdaLoRA adapter, merge, checkpoint, and serving-handoff behavior

3. Governance and orchestration plane
- provenance tracking, data selection, and end-to-end training pipeline behavior

## Datenfluss

- Prepared input paths: AQL built-in samples, custom/in-memory samples, JSON import, and `TrainingData` batch composition.
- DB-backed paths: `LegalAutoLabeler` reads a source collection through an injected `QueryEngine`; generated samples are persisted to the configured target collection; `IncrementalLoRATrainer` reads bounded, validated samples from that collection; `TrainingDataIterator` executes AQL and yields batches.
- AdaLoRA provider/consumer path: `ITrainingSampleProvider` normalizes source-specific records into bounded `TrainingSampleRecord` batches. `AqlTrainingSampleProvider` adapts `TrainingDataIterator` for authorized collections. `DocsDbTrainingSampleProvider` opens generated RocksDB read-only, prefers full `chunk_` records, and falls back to legacy `doc_` previews. `AdaLoRATrainingPipeline::trainFromProvider()` is the source-neutral consumer and owns tokenization, frozen-model forward passes, AdaLoRA updates, checkpoints, and GGUF export.
- Selection-to-training path: `TrainingPipeline` passes selected sample IDs to `IncrementalLoRATrainer::trainSelected()`. The DB query filters `_key` against the requested IDs before applying a limit equal to the unique selected-ID count. Empty, duplicate, or missing IDs and records with invalid/empty input or output fail closed; this path does not fall back to collection-wide or synthetic training.
- End-to-end path: `TrainingPipeline` wires the same `QueryEngine` through labeling, sample persistence, selection, and training; stage timings remain observable independently.
- Data-source timings are reported separately from LoRA updates; DB failures never count as a successful DB-backed run.
- The benchmark covers preparation-only and DB-backed CPU paths without a model artifact. Actual model-backed LoRA cases require a real GGUF and remain unmeasured when the preflight cannot find one.

The provider boundary does not grant data access: callers must authorize a source
before use. The docs.db adapter is not a docs-specific trainer; it only translates
the repository's RocksDB record format. Cryptographic signing of trained artifacts
is not implemented by this path and remains a deployment gate.

### AdaLoRA end-to-end boundaries (source inspection; 2026-11-30)

1. **Local source to artifact.** A caller supplies an AQL iterator or the
   read-only docs.db provider to `trainFromProvider()`. The latter reads JSON
   under `chunk_` or, if absent, `doc_`; record keys become sample IDs and
   `doc_id`/`file_path` become source references. The extracted record and the
   `TrainingSampleRecord` interface do not carry a tenant. The caller must
   authorize the source. Provider batches are bounded, but the consumer
   materializes accepted records and tokenized samples; the default accepted
   text/identity byte limit is 64 MiB, not a bound on all model/logit memory.
   The synchronous API has no cancellation input. It checks the base GGUF
   digest, trains only output shards, writes a version-2 checkpoint and exports
   F32 `output.weight.lora_a/b` to GGUF. By default it then requests a local
   load; a load failure can therefore leave the checkpoint and export on disk.
   There is no signed cluster publication in this path.
   Sources: [provider](docs_db_training_sample_provider.cpp),
   [consumer](adalora_training_pipeline.cpp), and
   [configuration](../../include/training/adalora_training_pipeline.h).
   The model-backed [test](../../tests/training/test_adalora_training_pipeline.cpp)
   skips without a real model; its source is not proof of an executed cluster test.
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
describe it as full-model or arbitrary-layer training. Its optional
`load_for_inference` handoff calls the wrapper and reports rejected loading;
successful loading is not a measured quality gate, signed production promotion,
or proof of concurrent multi-adapter composition.

### AdaLoRA identity and checkpoint boundary (source-verified; 2026-11-30)

In [`adalora_training_pipeline.cpp`](adalora_training_pipeline.cpp), the model
is loaded only when the wrapper has none; the loaded model fingerprint is then
compared with the SHA-256 of the configured path. A mismatch fails before
checkpoint reuse or export. The model-backed
[test](../../tests/training/test_adalora_training_pipeline.cpp) covers a
different already-loaded model and skips without the specified model artifact.

The current
[checkpoint writer/loader](ada_lora_adapter.cpp) writes version 2 and restores
stored rank, alpha and importance into a temporary implementation before
swapping it into place after validation. Its FNV checksum detects accidental
corruption but is not artifact authentication; end-to-end resume and deployment
trust still require the [roadmap](ROADMAP.md) recovery and signing gates.

Proposed lifecycle: authorize source -> bind sample/snapshot provenance ->
train under rank/token/memory limits -> checkpoint/export -> validate held-out
quality and artifact/base compatibility -> explicitly promote -> request-pinned
Multi-LoRA serving -> monitor/rollback. Keep training on a dedicated wrapper,
outside interactive request threads and without long-held DB locks.

Tensor export through
[`AdaLoraTTBridge`](../../include/training/adalora_tt_bridge.h) preserves the
effective alpha/max-rank scaling and checks orthogonality of normalized active
directions against `eps_orth`; it does not orthogonalize them. Complete exports
are serialized through `TensorNetworkStorageEngine` metadata. Durable restart
behavior depends on the configured backend, and the fingerprint index is
in-process. `mapAdapter()` is an injectable hook, not a proven serving handoff;
no adapter-switch latency claim is supported. See [the detailed
backlog](FUTURE_ENHANCEMENTS.md) and [native inference
architecture](../llm/ARCHITECTURE.md).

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
- This module path does not cryptographically sign trained artifacts or enforce
  caller authorization for training data.
- Successful adapter loading is not a measured quality gate or proof of
  concurrent multi-adapter composition.

## Sourcecode Verification (Module: training/architecture)

- Verified files:
  - src/training/auto_labeler.cpp
  - src/training/incremental_lora_trainer.cpp
  - src/training/knowledge_graph_enricher.cpp
  - src/training/lora_adapter.cpp
  - src/training/ada_lora_adapter.cpp
  - src/training/lora_checkpoint_manager.cpp
  - src/training/lora_adapter_merger.cpp
  - src/training/provenance_tracker.cpp
  - src/training/training_pipeline.cpp
- Verified architecture claims:
  - dataset + adapter-training + governance/orchestration plane split
  - explicit failure boundaries for training, checkpoint, and enrichment faults
  - module-local ownership of training behavior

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
