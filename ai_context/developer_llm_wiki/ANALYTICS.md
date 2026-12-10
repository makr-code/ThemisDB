---
Author: "ThemisDB Team"
Created: "2026-12-07"
Last Updated: "2026-12-08"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Analytics — Developer LLM Wiki

## Authority and scope

This page is a source-linked developer overview, not a second source of truth.
Use the [module roadmap](../../src/analytics/ROADMAP.md), [API map](../../src/analytics/API.md),
[architecture](../../src/analytics/ARCHITECTURE.md), and
[future enhancements](../../src/analytics/FUTURE_ENHANCEMENTS.md) for normative
contracts and current acceptance state.

Analytics contains independent execution and integration surfaces; it is not
one end-to-end OLAP/ML pipeline. No index type should be assumed to provide
training data, model selection, or provenance automatically.

## Capability and provider/consumer boundaries

| Capability | Provider and boundary |
|---|---|
| OLAP and aggregation | Analytics execution APIs provide aggregation and query execution; callers supply authorized inputs and interpret the declared result/status. |
| Streaming windows and CEP | Component APIs process events and patterns. A component's existence does not prove a production transport or query caller is wired. |
| Forecasting and anomaly detection | In-process providers fit or score data supplied by the caller. Serialized model state does not itself provide durable model identity or dataset lineage. |
| Process mining | Analytics provides extraction/discovery APIs; caller-supplied collection access and authorization remain part of the boundary. Returned results do not carry an authoritative source revision. |
| Model serving | `ModelServingEngine` is an in-memory registry and inference/cache layer, not durable lifecycle storage. External ML serving is a separate configured backend boundary. |
| Distributed analytics and export | Analytics coordinates injected shard executors and optional export backends; partial-result and unsupported-capability outcomes must not be interpreted as complete success. |

Use the module [API map](../../src/analytics/API.md) and
[architecture](../../src/analytics/ARCHITECTURE.md) for source-backed call
boundaries and component limitations.

## AutoML artifact integration

The current internal `ModelArtifactStore` persists immutable model artifact
metadata and opaque bytes together in one `BaseEntity` value. It provides
tenant-keyed read/write/list/tombstone operations, SHA-256 integrity checking,
and compare-and-swap alias promotion/resolution. Tenant key separation is not
authentication; the HTTP host derives tenant identity from the authenticated
principal and applies the artifact read/write scopes. An `ACTIVE` artifact is
retrievable, not proof that its model format is valid or loaded for serving.
SHA-256 detects content changes but does not establish signer provenance.

Authenticated AQL exposes pinned, read-only `AUTOML_PREDICT` inference. The
inference provider is installed by the authenticated HTTP query handler;
direct query-engine callers receive no ambient artifact access. The current
AutoML snapshots support linear and logistic regression, decision trees,
random forests, KNN, and gradient-boosting regression/binary classification.
Gradient-boosting multiclass snapshots are rejected. This is not a claim that
all algorithms, model bytes, or index types are automatically integrated.

`automl-artifact-inference` is caller-side Skill guidance only: a Skill does
not grant authorization or provide a second transport. MCP adapters are
outside the current artifact-lifecycle scope.

On 2026-12-09, `module_analytics_test_model_serving_focused` passed 44/44
executed `ModelServingEngine` GTests in the isolated Windows build; one
performance benchmark was intentionally skipped. The suite covers retirement,
active-inference registration, snapshot restore, and existing serving behavior.

## Training-run lineage and lifecycle limits

The store can persist tenant-scoped training-run metadata and validate status
transitions. Its run ID is a tenant-scoped idempotency key: matching collection
and revision retries return `Unchanged`, while different references conflict.
On 2026-12-09, the isolated Windows focused executable for
`module_analytics_test_model_artifact_store_focused` passed 30/30 GTests,
including retention, tombstone, alias, training-run idempotency and restart
coverage. The live HTTP integration executable passed the authenticated
alias and training-run-listing cases individually (1/1 each). HTTP run
creation remains unwired because no authoritative dataset revision provider
exists.
The authenticated endpoint now accepts idempotent HTTP run creation with
`run_id`, `dataset_collection`, and `dataset_revision_ref`. The response and
stored listing explicitly mark `dataset_revision_verified=false`; this is
metadata admission, not lineage authority.
The authenticated endpoint also lists runs read-only;
returned dataset revision references are explicitly unverified, and HTTP run
creation remains unwired. No authoritative collection-wide dataset revision
provider is connected. The additive MVCC-v2 per-key identity primitive does
not establish complete collection history or make those references
authoritative; the confirmed commit-version contract still has outstanding
implementation and history-completeness gates. Do not treat
an opaque caller-supplied revision as verified lineage.

Tombstoning retains payload bytes and records its first available wall-clock
time. Internal retention assessment defaults to indefinite retention; finite
durations do not pass for undated tombstones or a clock behind the tombstone.
Conditional alias removal is internal and does not prove all references have
drained. Source now provides durable serving leases, alias snapshot checks,
retention-gated physical purge for BaseEntity payloads, and in-process serving
retirement plus active-inference counts. These paths await focused rebuild and
runtime execution. Shared cross-process serving leases, staged blob-provider
recovery, and automatic loading into the in-memory serving engine remain open.
Do not interpret elapsed retention as permission to delete or as recovery evidence.
The HTTP purge route is authenticated and write-scoped. It accepts a positive
finite retention window and only purges tombstoned, elapsed, alias-free,
lease-free local BaseEntity payloads. It is not a blob-provider purge, a
cross-process serving drain, or dataset-revision authority.

## Focused validation

The current focused targets cover AutoML serialization/prediction, pinned AQL
inference, HTTP artifact handling, and API ingress. The
[module roadmap](../../src/analytics/ROADMAP.md#in-progress) records exact
commands and evidence. As of 2026-12-07, the five focused targets built, but
CMake Tools CTest did not reach test execution; build success is not test-pass
evidence. Keep source-test coverage distinct from live HTTP, crash-recovery,
or production-backend evidence.
