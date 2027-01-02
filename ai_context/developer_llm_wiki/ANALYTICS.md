---
Author: "ThemisDB Team"
Created: "2026-12-07"
Last Updated: "2027-01-02"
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

## Streaming join component evidence

Issue #9454 tracks deterministic `HashJoin` and `IntervalJoin` fixtures in
[`test_streaming_join.cpp`](../../tests/analytics/test_streaming_join.cpp) and
direct workloads in
[`bench_streaming_join.cpp`](../../benchmarks/analytics/bench_streaming_join.cpp).
See the module [performance expectations](../../src/analytics/PERFORMANCE_EXPECTATIONS.md)
for workload and evidence limits. Component correctness and benchmark smoke
runs do not establish a production consumer, representative-hardware throughput,
or a release SLO; consumer discovery and resource bounds remain separate
[roadmap](../../src/analytics/ROADMAP.md) items.

## AutoML artifact integration

The current internal `ModelArtifactStore` is the approved local repository and
lifecycle provider for immutable AutoML/forecast artifacts. It persists model
metadata and payload bytes together in one `BaseEntity` value. It provides
tenant-keyed read/write/list/tombstone operations, SHA-256 integrity checking,
and compare-and-swap alias promotion/resolution. Tenant key separation is not
authentication; the HTTP host derives tenant identity from the authenticated
principal and applies the artifact read/write or dedicated purge scope. An
`ACTIVE` artifact is retrievable, digest-verified and kind-compatible, but is
not automatically loaded for serving. Publication admits only trained `automl`
and fitted `forecast` payloads; alias promotion and resolution reject
incompatible legacy targets.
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
alias and training-run-listing cases individually (1/1 each). On 2026-12-14,
the isolated F:-drive lifecycle CTests passed the focused authenticated
run-creation/purge ingress and model-artifact handler suites (2/2 registered
CTest targets).
The authenticated endpoint now accepts idempotent HTTP run creation with
`run_id`, `dataset_collection`, and `dataset_revision_ref`. Production
`HttpServer` wiring requires a successful tenant-scoped RocksDB snapshot
capture and stores exact sequence, count, bounded encoded bytes and SHA-256;
only then is `dataset_revision_verified=true`. This proves the point-in-time
metadata binding. The captured rows are atomically materialized for delayed
execution, and `RUNNING` transitions fail closed if that blob is missing or
corrupt.
The authenticated endpoint also lists runs read-only and exposes durable
compare-and-swap transitions at
`PATCH /api/v1/ml/artifacts/training-runs/{run_id}`. Returned references are
backed by the captured point-in-time fingerprint in production server wiring.
The snapshot is restart-durable but no separate trusted training executor is
connected. The additive
MVCC-v2 per-key identity primitive does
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
retirement plus active-inference counts. The focused HTTP and handler CTests
cover the local request path, but not recovery or distributed ownership.
Shared cross-process serving leases, staged blob-provider
recovery, and automatic loading into the in-memory serving engine remain open.
Do not interpret elapsed retention as permission to delete or as recovery evidence.
The HTTP purge route is authenticated and requires the dedicated purge scope.
It accepts an empty JSON object, applies the server-owned
`THEMIS_ANALYTICS_ARTIFACT_PURGE_MIN_RETENTION_MS` value (default 30 days), and
only purges tombstoned, elapsed, alias-free, lease-free local BaseEntity
payloads. Caller retention overrides are rejected. It is not a blob-provider purge, a
cross-process serving drain, or dataset-revision authority.
Successful HTTP run creation and transition, artifact publication and alias
promotion emit actor/tenant/resource-scoped `DATA_WRITE` events; tombstone and physical purge
emit `DATA_DELETE`. Correlation IDs are included when available. Unchanged and
failed operations do not add duplicate lifecycle audit events. Emission is
best-effort and does not make the underlying lifecycle operation transactional
with the audit sink.

## Focused validation

The current focused targets cover AutoML serialization/prediction, pinned AQL
inference, HTTP artifact handling, and API ingress. The
[module roadmap](../../src/analytics/ROADMAP.md#in-progress) records exact
commands and evidence. As of 2026-12-07, the five focused targets built, but
CMake Tools CTest did not reach test execution; build success is not test-pass
evidence. Keep source-test coverage distinct from live HTTP, crash-recovery,
or production-backend evidence.
