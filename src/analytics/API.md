---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2027-01-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Analytics API Map

## Audience and source of truth

This page maps public interfaces for developers integrating analytics
capabilities. Header declarations and Doxygen are normative; this summary is
not a replacement for signatures or complete error details.

| Capability | Public contract |
|---|---|
| Aggregation, OLAP, shared errors and limits | [`aggregation.h`](../../include/analytics/aggregation.h), [`olap.h`](../../include/analytics/olap.h), [`analytics_api_contract.h`](../../include/analytics/analytics_api_contract.h) |
| Streaming windows and joins | [`streaming_window.h`](../../include/analytics/streaming_window.h), [`streaming_join.h`](../../include/analytics/streaming_join.h) |
| CEP | [`cep_engine.h`](../../include/analytics/cep_engine.h) |
| Forecasting and anomaly detection | [`forecasting.h`](../../include/analytics/forecasting.h), [`anomaly_detection.h`](../../include/analytics/anomaly_detection.h) |
| In-process and external model serving | [`model_serving.h`](../../include/analytics/model_serving.h), [`ml_serving.h`](../../include/analytics/ml_serving.h) |
| Process mining and pattern matching | [`process_mining.h`](../../include/analytics/process_mining.h), [`process_pattern_matcher.h`](../../include/analytics/process_pattern_matcher.h) |
| Export and distributed coordination | [`analytics_export.h`](../../include/analytics/analytics_export.h), [`arrow_flight.h`](../../include/analytics/arrow_flight.h), [`distributed_analytics.h`](../../include/analytics/distributed_analytics.h) |
| NLP utilities | [`nlp_text_analyzer.h`](../../include/analytics/nlp_text_analyzer.h) |

## Integration rules

1. Construct requests from the component's declared types. For ML serving,
   tensor names, shapes, and row-major `float32` values must match the model;
   `inferFromDataPoint` extracts numeric features in deterministic field-name
   order.
2. Check the returned status before consuming output. Model serving may throw
   for absent named/versioned registry entries; external serving reports
   `UNAVAILABLE`, `INVALID_INPUT`, `BACKEND_ERROR`, `TIMEOUT`, or
   `POLICY_REJECTED`.
3. Set `BoundedExecutionPolicy` limits explicitly when the operation must be
   bounded. Zero means no timeout, no concurrency cap, or no queue cap,
   respectively.
4. Handle streaming late-event and backpressure outcomes at the producer.
   `WINDOW_EXPIRED` means the event was discarded; it is not a successful
   partial update.
5. For distributed queries, inspect `DistributedResult` fields such as
   `successful_shards`, `total_shards`, `shard_info`, `failure_class`, and
   `operator_hints`; a configured partial result must not be treated as a full
   result.
6. Use explicit export status and `supportsFormat()` checks. Optional Arrow
   capability absence is a not-supported condition, not a reason to reinterpret
   the output as another format.

## Streaming join bounds and event-time contract

`HashJoin` and `IntervalJoin` are direct in-memory component APIs declared in
[`streaming_join.h`](../../include/analytics/streaming_join.h) and implemented
in [`streaming_join.cpp`](streaming_join.cpp). No production caller of these
exact classes was found under `src/` or `include/`. Their focused tests
establish component behavior only, not host or query integration.

- `HashJoin::Config::max_build_rows == 0` leaves the build side unbounded.
  When a positive limit is reached, `addBuildBatch()` returns `false`; rows
  already accepted earlier in that same batch remain in the join. Retrying
  the whole batch is therefore not an atomic retry contract. `probe()` returns
  a fully materialized `ColumnBatch`; duplicate build keys can multiply output
  rows without an output limit. Composite keys retain value types and frame
  string lengths, so embedded separator and NUL bytes do not alias other keys.
- `IntervalJoin` has no build-row or byte limit. `addBuildBatch()` accumulates
  rows until `probe()` prunes rows older than the current probe batch's
  minimum timestamp minus `before_ms` and `slack_ms`. A later out-of-order
  probe may need rows that an earlier future-time probe already pruned.
  Timestamp candidates are scanned before join-key filtering, and the complete
  result is materialized before return.
- Interval endpoints and retention arithmetic saturate at `INT64_MIN` and
  `INT64_MAX`; both endpoints are inclusive. A probe timestamp of `INT64_MAX`
  participates in pruning like any other timestamp. The implementation reads
  configured timestamps through `int64Data()`; callers must supply non-null
  Int64 timestamps and non-negative interval/slack values. The constructor
  checks that `time_column` is named, but does not enforce those type/range
  preconditions. Input validation and resource bounds remain open contracts.
- Empty probes do not prune interval state. Empty build batches do not
  initialize a build schema; a non-empty keyed interval probe before any non-empty
  build batch throws `std::invalid_argument`, whereas a hash probe has no
  build fields to emit. Late probes cannot recover previously pruned rows.

The [roadmap](./ROADMAP.md#in-progress) tracks consumer discovery/removal,
atomic build-batch outcomes, resource bounds, and event-time semantics.
[`test_streaming_join.cpp`](../../tests/analytics/test_streaming_join.cpp)
provides deterministic component correctness and stress fixtures.
[`bench_streaming_join.cpp`](../../benchmarks/analytics/bench_streaming_join.cpp)
directly exercises both join APIs; these component workloads do not establish
production integration or representative-hardware performance.

## ML and data-mining provider/consumer contracts

### Process mining

`ProcessMining` is a real provider for collection and graph extraction,
directly-follows graphs and discovery algorithms. AQL/LET integration is a
query-consumer seam that forwards a query-local engine and collection access
callback. `registerProcessMiningFunctions()` registers the parser-callable
functions in the query registry. The same native provider implementation is
used on Linux and Windows; there is no platform stub fallback.
Collection extraction must receive caller authorization and collection scope;
event fields and timestamp semantics are not an automatic tenant or workspace
identity.

Required result interpretation:
- `Status::ok == false` is not an empty event log.
- Malformed documents are skipped by extraction; a caller must not interpret
  a partial log as complete without a completeness/skip count.
- DFG/discovery/conformance models carry no independent data snapshot revision
  or source-revision provenance.

### Forecasting

`ForecastModel` is an in-process ML provider. It owns fitted coefficients and
in-memory state; `serialize()`/`deserialize()` snapshot that state but do not
provide model-registry identity, tenant ownership, dataset lineage or retention.
CRC-32 detects serialisation mismatch but is not cryptographic artifact trust.
Auto-tuning and in-sample computation are synchronous work under a fit lock;
callers must not assume cancellation or a hard training deadline.
The existing serialized snapshot can be stored as the payload of an internal
`ModelArtifactStore` artifact; `ModelArtifactStoreFocusedTests` now includes a
real-RocksDB restart/prediction-parity case for this path. That test has not
yet been built or run, so runtime validation remains pending.

### External ML serving

`MLServingClient` is a provider/consumer bridge: ONNX or TensorFlow Serving
backend capability is provider state, while the caller owns model selection,
input schema and retry policy. Tensor/DataPoint conversion is not a model
schema discovery mechanism. `BoundedExecutionPolicy` controls implemented
concurrency and wall-clock timeout boundaries; `queue_depth` is currently
declarative and not an implemented waiting queue. Timeout does not cancel the
backend future.

## Planned contract: ML artifact CRUD and lifecycle

This section is a target contract, not a declaration of an existing public API.
`ModelServingEngine` CRUD-like methods mutate an in-memory registry;
its keys are exact `(name, version)` pairs, including when either contains
colons. The `makeModelKey()` display string is not an identity key.
`ForecastModel::serialize()` is a snapshot, not durable storage. The internal
`src/analytics/model_artifact_store.*` supplies the internal artifact repository
and lifecycle provider. Each artifact's metadata and binary payload
are fields in one canonical `BaseEntity` record. The HTTP server now exposes a
bounded adapter at `GET /api/v1/ml/artifacts`,
`GET|PUT|DELETE /api/v1/ml/artifacts/{kind}/{model_id}/{version}`. `PUT`
accepts non-empty `application/octet-stream` bytes; identical retries return
200, a new immutable identity returns 201, conflicting bytes return 409, and
DELETE is an idempotent tombstone. GET returns digest-verified bytes with an
ETag; tombstoned reads return 410. Listing returns tenant-scoped summaries and
an opaque cursor; clients may URL-encode it for the next request. Malformed
escapes, duplicate decoded parameters and cross-tenant cursors are rejected.
For an active existing identity, PUT verifies the stored payload before
reporting a conflict; corruption returns 500. If the stored payload exceeds the
current limit, PUT returns 413 without verifying its integrity, even when the
new request itself fits. Tombstoned identities still return 409.

The adapter authorizes with `analytics:artifacts:read`,
`analytics:artifacts:write`, or the separate `analytics:artifacts:purge` scope
and derives tenant identity from the authorized token result. Purge is not
equivalent to ordinary artifact mutation. It ignores `X-Tenant-ID`; a missing
authenticated tenant fails closed. `THEMIS_MAX_BODY_BYTES` bounds buffered
request/response payloads, and
`THEMIS_ANALYTICS_ARTIFACT_MAX_PAGE_SIZE` sets the list cap (default 100).
These limits do not establish a model-size SLO or per-tenant storage quota.
Publication is fail-closed by approved artifact kind. `automl` accepts only a
successfully deserialized, trained AutoML snapshot; `forecast` accepts only a
successfully deserialized, fitted forecast snapshot. Unknown kinds and
malformed, unsupported, or metadata-only snapshots return 422 and are not
stored. Existing immutable identities still return 409 when a different payload
is submitted. `ACTIVE` means digest-verified and admission-compatible, but it
does not automatically load the in-memory serving registry or establish signer
provenance.
`AutoMLModel::serialize()` stores versioned inference snapshots for trained
`LINEAR_REGRESSION`, `LOGISTIC_REGRESSION`, `DECISION_TREE`, `RANDOM_FOREST`
and `KNN` models. Gradient-boosting snapshots preserve the base value,
every weighted regression-tree stage, and task/class identity; the existing
implementation supports regression and binary classification, so multiclass
gradient-boosting snapshots are rejected. Logistic-regression snapshots retain
the class weight matrix, biases, label order and training parameters; the
existing binary regression-proxy task is also preserved. Decision-tree
snapshots preserve split/leaf nodes and class probabilities; random-forest
snapshots retain every constituent tree and the forest's task/class identity.
KNN snapshots retain the normalized training matrix, classification and
regression targets, and `k`; consequently payload size grows with the number
of training rows and features.
These snapshots preserve feature names, polynomial-expansion state, scaler
values and feature importance; deserialization validates dimensions, tree
topology, boosting stages, KNN row/target consistency, task/class identity
and finite values before restoring them. Unsupported algorithms and legacy
metadata-only snapshots remain untrained and are rejected by
`ModelServingEngine`, even when their SHA-256 matches. The repository validates
the same artifact-kind compatibility before publication and again when
promoting or resolving a serving alias. It does not automatically activate the
in-memory serving registry.
Direct AutoML prediction and explanation also throw `std::logic_error` for
untrained or moved-from instances, including empty batch requests.
Inference maps the original feature names by their training positions; a
literal name ending in `^2` remains a literal input even with polynomial
expansion enabled. Generated squared features use the corresponding original
input, not a second lookup by the generated name.
Generated feature labels can still duplicate literal names (for example,
`x^2`); explanation labels are ambiguous and the feature-importance map
merges entries with the same label.
The internal `ModelArtifactStore` now persists tenant-scoped training-run
records with the shared `training::JobStatus` values and compare-and-swap
transitions, and provides bounded key-ordered listing with tenant-bound opaque
cursors. Each page uses its own RocksDB snapshot; corrupt records or storage
failures return no partial page. Run creation accepts only an internal dataset
collection/revision reference; no authoritative dataset-revision provider
exists, so the store does not validate the reference or claim authoritative
dataset lineage. The authenticated server exposes idempotent `POST`, bounded
read-only `GET`, and CAS `PATCH` operations at
`/api/v1/ml/artifacts/training-runs`. Production run creation captures the
tenant-namespaced collection in one RocksDB snapshot and persists exact
sequence, count, bounded encoded bytes and SHA-256. It marks
`dataset_revision_verified=true` only on that successful capture. The metadata
fingerprint and the captured rows are stored atomically as a restart-durable
snapshot blob. A transition to `RUNNING` revalidates that blob against its
metadata and fails closed if bytes are missing or corrupt. Run creation does
not schedule training automatically. The trusted internal
`executeAutoMLTraining()` boundary enforces snapshot SHA-256 integrity, one
finite numeric feature schema and task/algorithm compatibility, trains through
AutoML and returns a serializable model. Durable worker orchestration and
output-artifact binding are provided by `executeAutoMLTrainingRun()`: queued
runs are CAS-claimed, running runs resume after restart, success atomically
publishes the immutable artifact and completion metadata, and training failures
persist a bounded error before the run becomes terminal. The training-run list
returns exact output identity/digest and terminal execution error when present.
`dispatchAutoMLTrainingRuns()` is the bounded in-process scheduling boundary:
it scans at most one configured page for one tenant, skips terminal runs and
invokes only worker-policy-approved requests. It is not an HTTP route,
background thread, queue or cross-process ownership mechanism.
HTTP hard purge uses the dedicated purge scope and an empty JSON request body.
The server owns the configured retention duration and rejects caller overrides;
malformed alias or lease records block purge even when associated with another
artifact. The HTTP adapter reconciles the BaseEntity lifecycle at startup:
artifact payload/digest/schema identity, aliases, and leases are validated; only
expired serving leases are removed durably. Malformed, incompatible, dangling,
cross-tenant or key/entity-mismatched records fail closed and keep the server
from admitting artifact operations. Cross-backend blob reconciliation and
cross-process reference coordination remain open.

Authenticated AQL inference acquires a bounded durable lease before deserializing
the pinned immutable model and releases it when request execution finishes.
Tombstoning blocks new leases while an already-pinned inference remains
protected from physical purge until its lease expires or is released.
Successful HTTP run metadata creation and transition, artifact publication and
alias promotion emit `DATA_WRITE`; tombstone and physical purge emit `DATA_DELETE`. Events
contain the authenticated actor, tenant, operation outcome and correlation
context. Unchanged and failed operations are not duplicated. Audit logging is
best-effort and does not establish transactional coupling to the artifact
operation.
The HTTP adapter now supports tenant-scoped compare-and-swap alias promotion and
resolution to verified bytes; this does not automatically load the
`ModelServingEngine` cache. Authenticated AQL provides pinned, read-only
inference, and the `automl-artifact-inference` Skill is caller-side guidance
only. MCP is explicitly out of scope. See the
[roadmap acceptance plan](./ROADMAP.md#in-progress) and
[target data flow](./ARCHITECTURE.md#ml-artifact-lifecycle-implemented-core-and-proposed-target).
A live-server alias ingress regression test has been added for authenticated
upload/promote/read, stale compare-and-swap conflict and foreign-tenant
not-found behavior, but it has not been run; there is no network-execution
evidence for this slice.

| Operation | Target semantics |
|---|---|
| Create/import | Authenticate and derive tenant from request context; validate model format, schema and limits; accept an idempotency key; persist immutable payload and metadata; publish `READY` only after digest verification. |
| Read/list | Authorize before payload access; scope every query by tenant; return metadata with stable pagination; verify SHA-256 before deserialization. Not-found is distinct from backend-unavailable and corrupt/incompatible data. |
| Update | Never replace a published version. Create a new immutable version with explicit parent/source lineage. |
| Train/run | Internal storage records a dataset collection plus an opaque revision reference and validates run-state CAS transitions. Authenticated HTTP can create idempotently and list tenant-scoped records, with revisions marked unverified; no authoritative revision provider exists. Metadata is not proof that training ran or completed. Scheduling/training remains separate. |
| Promote/serve | HTTP compare-and-swaps an alias to an exact active version and resolves it to verified bytes. It does not automatically activate the in-memory serving cache. AQL inference remains read-only, bounded, collection-authorized and pinned to an immutable version. |
| Delete | Idempotently tombstone and prevent new loads. Physical purge requires the dedicated scope, server-owned retention, no alias reference and no active serving lease; cross-process coordination and recovery remain open. |

Target identity is `(authenticated tenant, artifact kind, opaque ID,
immutable version)`. Metadata carries schema and serialization versions,
feature-schema digest, SHA-256, source dataset revision, provenance, state and
retention. The caller cannot select another tenant by supplying an ID prefix.
Idempotency keys are tenant-scoped and bind to a canonical request digest;
reusing a key with different content returns conflict.

The internal store uses a RocksDB transaction to atomically write the complete
artifact `BaseEntity`. If a later lifecycle implementation moves payload bytes
to the existing `BlobStorageManager`, blob and metadata writes will not share
an atomic commit: staging, publish, orphan cleanup and restart reconciliation
will be mandatory.
Authorization failures must not disclose artifact existence across tenants.
Integrity/schema failures never fall back to an older or unverified version.

**Transport target:** HTTP owns management and model-payload transfer with
explicit size/duration bounds. Streaming is conditional on the selected blob
provider; otherwise enforce a configured maximum and bounded buffering. MCP
integration is outside this artifact-lifecycle scope. Skills orchestrate
authorized transports but grant no access. AQL exposes bounded, read-only
inference against an authorized collection and pinned model version, but not
artifact mutation. The `AUTOML_PREDICT` request provider is installed only by
the authenticated HTTP query handler; direct QueryEngine callers receive no
ambient artifact access. The provider opts into `predictOneStrict()` to check
the exact raw numeric schema of the loaded snapshot, including polynomial
preprocessing, and to reject non-finite regression outputs; ordinary
`predictOne()` remains permissive. Schema matching does not validate the
meaning or provenance of supplied values. Transport and model-serving contracts
still require source-backed integration evidence before lifecycle acceptance.

## Namespace and compatibility notes

Analytics headers use both `themis::analytics` and `themisdb::analytics`
namespaces, and some integration headers bridge between them. Include the
component's public header and use its declared namespace/type rather than
assuming every analytics type has one namespace. The shared runtime contract
states stability within the active v1.x line; contract-breaking changes require
the documented major-version and migration process.

## Example: bounded external inference

The example deliberately uses the namespaces declared by the owning headers:
`MLServingRequest` is in `themisdb::analytics`, while
`BoundedExecutionPolicy` is in `themis::analytics`. Analytics headers do not
all share one namespace.

```cpp
themisdb::analytics::MLServingRequest request;
request.model_name = "risk-model";
request.inputs.push_back(input_tensor);  // Populate name, shape, and row-major data.

themis::analytics::BoundedExecutionPolicy policy;
policy.max_latency_ms = 500;
policy.max_concurrent_requests = 8;
policy.queue_depth = 0;

const auto response = client.infer(request, policy);
if (!response.ok()) {
    // Handle status/failure_class; do not consume outputs as a successful result.
}
```

The example's limits are illustrative, not production recommendations. See
[`PRODUCTION_REQUIREMENTS.md`](./PRODUCTION_REQUIREMENTS.md) for deployment
requirements and [TRUST.md](./TRUST.md) for boundary responsibilities.
