---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-15"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Training API Reference

## Contract ownership

This page is an index to the public C++ API, not a duplicate declaration of
header contracts. The headers in [`include/training`](../../include/training/)
and their Doxygen comments are authoritative. Public types use the
`themis::training` namespace.

## Main interfaces

| Header | Primary interface | Inputs and outputs |
|---|---|---|
| `training_pipeline.h` | `TrainingPipeline` | `PipelineConfig`; full or individual stages return stats/results |
| `auto_labeler.h` | `LegalAutoLabeler` | source/target collections and label thresholds; returns `TrainingSample` values and `LabelingStats` |
| `modality_parser.h` | `ModalityDetector` | content, document ID, optional MIME hint; returns typed samples and parse statistics |
| `knowledge_graph_enricher.h` | `KnowledgeGraphEnricher` | sample/document IDs and enrichment settings; returns graph context or similar-document scores |
| `lora_data_selection.h` | `DataSelectionPipeline` | `DataSample` values and selection configuration; returns selected samples and audit metadata |
| `incremental_lora_trainer.h` | `IncrementalLoRATrainer`, `TrainingDataAccessPolicy` | training configuration, caller identity, and DB collection-read decision; returns metrics, adapter version, and explicit error text |
| `training_sample_provider.h` | `ITrainingSampleProvider` | bounded normalized `TrainingSampleRecord` batches with stable sample/source identifiers |
| `docs_db_training_sample_provider.h` | `DocsDbTrainingSampleProvider` | read-only docs.db RocksDB chunks or legacy document previews with record/scan limits |
| `adalora_training_pipeline.h` | `AdaLoRATrainingPipeline` | `trainFromProvider()` consumes any provider; `trainFromDocsDatabase()` is a convenience source adapter |
| `lora_checkpoint_manager.h` | `LoRACheckpointManager` | checkpoint directory and file/manifest metadata; returns checkpoint entries or `std::nullopt` |
| `provenance_tracker.h` | `ProvenanceTracker` | provenance records and optional query engine; returns write stats and lineage |
| `adapter_serving.h` | `ILLMRouter`, deployment helpers | adapter version and traffic weight; returns readiness/fingerprint or router result |

## AdaLoRA artifact identity

Successful `AdaLoRATrainingPipeline` calls return `AdaLoRATrainingResult` with
the exact exported `artifact_sha256` and `artifact_bytes`, plus
`base_model_id`, `base_model_path`, and `base_model_sha256`.
`signature_state` is `UNSIGNED` and `admission_state` is `NOT_REQUESTED` after
export. The GGUF embeds the base-model digest and the same initial lifecycle
state. The training result is not a serving authorization: registration,
signature verification, policy admission and exact runtime binding are owned by
the LLM `AdapterLifecycleManager`.

## Integration requirements

- Configure non-empty source/target/training collections where required; the
  pipeline rejects empty target collection and empty required selection
  language before execution.
- `AdaLoRATrainingPipeline` consumes the source-neutral provider contract. AQL
  supports any collection allowed by its caller; docs.db uses a read-only
  provider. The caller must authorize each source before training, and serving
  must remain gated on its deployment's artifact-signing/verification policy.
- Native training rejects records without prompt context or a target, as well as
  weights that are not positive finite floats. It normalizes accepted sample
  weights by their mean for optimizer-step scaling and reports token-weighted
  loss; provider contract violations fail before training.
- `AdaLoRAAdapter` implements masked P·Λ·Q rank allocation and v3 resumable
  checkpoints. Sensitivity updates take gradients for P, Λ, and Q in that
  order; callers exporting a plain-LoRA representation must use
  `exportToLoRA(target_alpha)` rather than interpreting `getWeights()` as
  already-folded factors. The native pipeline's GGUF finalizer has not yet been
  connected to this export API, so this adapter API alone does not establish
  pipeline artifact parity.
- `TrainingSampleRecord` has no tenant or snapshot field, and native training
  has no cancellation argument. A successful local GGUF export/load does not
  imply snapshot provenance, signed admission, Raft commit or remote readiness.
  See the [source-backed flow](ARCHITECTURE.md#adalora-end-to-end-boundaries-source-inspection-2026-11-30).
- `AdaLoRAAdapter::trainCausalLmBatch()` rejects non-finite logits, loss,
  gradient norm, weight updates and importance before applying the update.
  This protects the local output-projection trainer only; it is not evidence
  for Attention/MLP or GPU training.
- A database-backed labeler or provenance tracker needs its query engine wired
  in. A null engine is explicitly documented as offline/test behavior and does
  not fetch documents from the database.
- The DB-backed `IncrementalLoRATrainer` constructor requires a
  `TrainingDataAccessPolicy` with non-empty `caller_id` and
  `can_read_collection`. It evaluates the policy before executing the training
  AQL and fails closed when policy configuration, evaluation, or the decision
  is unsuccessful. `TrainingPipeline` uses the same policy before DB labeling
  and selection reads and propagates it to the trainer. The constructor without
  a `QueryEngine` is the explicit offline/test path and is not a fallback for
  denied DB access.
- Semantic similarity requires an initialized `VectorIndexManager` injected
  into `KnowledgeGraphEnricher`; the caller retains ownership. See
  [`EMBEDDING.md`](./EMBEDDING.md).
- An injected `ILLMRouter` is non-owning and must remain alive while the
  trainer may deploy or roll back versions.
- Checkpoint validation, retention, automatic fallback, and I/O timeout are
  controlled by `CheckpointManagerConfig`; choose settings deliberately for
  deployment requirements.

## Result and error handling

- Inspect result success flags and error fields; do not infer success from a
  non-throwing call alone.
- `TrainingPipeline::run()` returns `PipelineStats`, including stage counts,
  training outcome, timing, data-quality findings, selection counts, and
  provenance counts.
- DB authorization failures return `success=false` from trainer operations or
  populate the pipeline/stage error message. No sample read or synthetic-data
  fallback occurs after a missing, denied, or throwing policy decision.
- `LoRACheckpointManager::resume()` may return `std::nullopt`; use
  `resumeWithDiagnostics()` to see recovery attempts.
- `deployVersionEx()` and `rollbackVersionEx()` return a `DeployResult` with
  explicit reasons such as `invalid_split`, `integrity_failure`,
  `router_unavailable`, or `router_update_failed`.
- Callbacks can execute during stage work. The pipeline and related extraction
  paths sanitize callback/progress messages; preserve this contract when
  adding new output paths.

## Compatibility

`include/training/TRAINING_CONTRACT.md` documents the current v2.x lifecycle
and error-code compatibility expectations. An API or error-code change must
update that contract, relevant Doxygen comments, tests, and the module
changelog as required by
[`DOCUMENTATION_GOVERNANCE.md`](../../DOCUMENTATION_GOVERNANCE.md).

## Source references

- [`include/training/ARCHITECTURE.md`](../../include/training/ARCHITECTURE.md)
- [`include/training/TRAINING_CONTRACT.md`](../../include/training/TRAINING_CONTRACT.md)
- [`training_pipeline.h`](../../include/training/training_pipeline.h)
- [`incremental_lora_trainer.h`](../../include/training/incremental_lora_trainer.h)
- [`lora_checkpoint_manager.h`](../../include/training/lora_checkpoint_manager.h)

Related: [`IMPLEMENTATION.md`](./IMPLEMENTATION.md),
[`MODULE_GUIDE.md`](./MODULE_GUIDE.md), and
[`RUNBOOK.md`](./RUNBOOK.md).
