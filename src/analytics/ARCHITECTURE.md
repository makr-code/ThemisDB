---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2027-01-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Analytics runtime architecture

The analytics module is a set of related runtime components, not one mandatory
pipeline. Public declarations live in [`../../include/analytics/`](../../include/analytics/),
implementations are in this directory, and focused tests are in
[`../../tests/analytics/`](../../tests/analytics/).

## Kontext

Analytics is a collection of independently used operators and services, not a
single mandatory processing pipeline. The module owns component behavior;
query parsing, storage, transport publication, and caller authorization remain
with their respective modules.

## Komponenten

| Area | Main interfaces and implementations |
|---|---|
| Aggregation, OLAP, and columnar execution | `aggregation.*`, `olap.*`, `columnar_execution.*`, `jit_aggregation.*`, `incremental_view.*` |
| Event streams | `streaming_window.*`, `streaming_join.*`, `cep_engine.*` |
| Predictive analysis and model integration | `forecasting.*`, `anomaly_detection.*`, `automl.*`, `model_serving.*`, `ml_serving.*` |
| Process, text, and knowledge analysis | `process_mining.*`, `process_pattern_matcher.*`, `nlp_text_analyzer.*`, `knowledge_base.*`, `expert_system_engine.*`, `llm_process_analyzer.*`, `lora_pattern_classifier.*` |
| Export and distributed coordination | `analytics_export.*`, `arrow_export.*`, `arrow_flight.*`, `distributed_analytics.*` |

These are source-file groupings, not guarantees that every optional backend is
compiled or available at runtime.

## Datenfluss

### Schnittstellen

**Provides:** [`DiffEngine`](../../include/analytics/diff_engine.h) computes
changefeed-based diffs. When CDC is enabled and dependencies initialize,
[`HttpServer`](../server/http_server.cpp) constructs it and a
[`DiffApiHandler`](../server/diff_api_handler.cpp); the transaction
`MergeEngine` also receives it. [`QueryEngine`](../query/query_engine.cpp)
constructs a query-local [`ProcessMining`](../../include/analytics/process_mining.h)
when a database and LET expressions are present.

**Consumes:** `DiffEngine` borrows the changefeed and optional snapshot
manager; the host must keep them alive. It materializes all events in the
requested sequence range before applying diff options, so a response limit
alone is not a bound on event memory. The query-local process miner borrows
the database and uses the same native implementation on every supported
platform. Neither component establishes host authorization by itself.

The diff result is currently inferred from event values and sequence ranges,
not guaranteed to be an exact before/after state comparison. Timestamp lookup
assumes time order matches feed order; the default diff is paginated even for
the merge consumer. The [roadmap](ROADMAP.md) tracks complete history,
classification and timestamp contracts.

**Target:** Bound diff work without changing results, and verify process-mining
availability and authorization through real query/build paths; see the
[roadmap](ROADMAP.md). [Analytics tests](../../tests/analytics/) are source
evidence, not a current pass.

`IncrementalViewManager` provides in-memory aggregates to consumers including
the CDC materialized-view bridge, which must be fed explicitly. Its change
records do not carry a durable source cursor; micro-batched application can be
observed between batches. FIRST/LAST state is not recomputed on deletion, and
group/filter behavior relies on string conversion. The
[analytics roadmap](ROADMAP.md) and [CDC roadmap](../cdc/ROADMAP.md) track
the missing correctness, identity and replay contracts; source presence does
not establish automatic host wiring or a runtime result.

- Callers construct component-specific requests using the public header
  declarations. The shared `analytics_api_contract.h` defines cross-cutting
  errors, limits, and selected runtime semantics.
- Each component validates its inputs and performs its own operation; there is
  no requirement that a request pass through every runtime area listed above.
- Export and serving paths return component-specific status and result metadata.
  Optional capabilities must be checked rather than inferred from the presence
  of a header.
- Distributed execution fans requests out to shard executors and aggregates
  their outcomes. A partial result is distinct from a result covering all
  shards.
- Query parsing, storage internals, server authentication, and authorization
  remain owned by their respective modules and integration boundaries.

### Streaming join provider and consumer boundary

`IStreamingJoin`, `HashJoin`, and `IntervalJoin` are in-memory
`ColumnBatch` components declared in
[`streaming_join.h`](../../include/analytics/streaming_join.h) and implemented
in [`streaming_join.cpp`](streaming_join.cpp). A source search found no
production caller of these exact classes under `src/` or `include/`; the
`HashJoin` enum in the performance accelerator is a different query-operator
representation. The focused join tests call these implementations directly,
which does not establish query-engine, host, or release wiring.

`HashJoin` retains projected build columns and a composite-key table. Its
`max_build_rows` is opt-in (`0` means no row cap), and `probe()` materializes
the full fan-out result. A failed capacity check can follow earlier rows from
the same build batch already being appended. `IntervalJoin` retains build rows
until a non-empty probe prunes by the minimum probe timestamp; it has no
configured build-row/byte cap and also materializes the full result before
returning. It scans timestamp candidates before filtering join keys. These
contracts leave memory, output fan-out, key skew, and out-of-order probe
behavior unbounded or underspecified.

The [API contract](API.md#streaming-join-bounds-and-event-time-contract)
documents length-framed string keys and saturated interval/retention arithmetic.
Issue #9454 adds deterministic component fixtures and direct build/probe
benchmarks; this is not production consumer wiring or release-performance
evidence. The existing [streaming roadmap](ROADMAP.md#in-progress) owns the
bounded consumer/API decision, missing limits, and input/event-time policy.
If no supported consumer exists, assess removing this
unused public surface rather than adding a pass-through wrapper or retaining
an unneeded compatibility path.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant H as HttpServer
    participant D as DiffEngine
    participant Q as QueryEngine
    participant P as ProcessMining
    participant J as Streaming joins
    H->>D: Construct when CDC dependencies initialize
    Q->>P: Construct for query LET expressions
    Note over H,P: Separate source-backed compositions
    Note over J: No production caller found under src/ or include/
```

**Kurzinterpretation:** The HTTP-to-diff and query-to-process-mining paths are
separate compositions. The sequence does not imply a shared analytics
pipeline, and the standalone streaming-join APIs are not wired into either
path.

## Source-verified ML and data-mining paths

Provider and consumer are concrete runtime roles below. They do not imply a
shared analytics base class or service locator.

### Flow 1: AQL/LET consumer to process mining

1. `QueryEngine` creates a query-local `ProcessMining` from a borrowed
   `RocksDBWrapper` when LET nodes are present
   ([`src/query/query_engine.cpp:4809-4828`](../../src/query/query_engine.cpp)).
2. `LetEvaluator` forwards that engine and the caller-provided collection
   access callback into `FunctionContext`
   ([`src/query/let_evaluator.cpp:489-496`](../../src/query/let_evaluator.cpp)).
3. `ProcessMining` scans collection records and builds `EventLog`,
   `ProcessTrace`, DFG, variants and discovered-process structures
   ([`src/analytics/process_mining.cpp:480-641`](process_mining.cpp)).
4. The native implementation supplies discovery and conformance operations on
   Linux and Windows; process mining has no production platform-stub fallback.
   The platform boundary is the configured RocksDB-backed AQL consumer, not a
   conditional implementation selection.

**Data contract:** `EventLogConfig` defines case ID, activity, timestamp,
optional resource/lifecycle fields and time/activity filters. `MiningConfig`
defines algorithm and thresholds. The provider operates on collection records
without a separate entity/revision envelope; malformed documents are skipped
and a caller receives only aggregate status/result.

**Ownership and authorization:** the RocksDB wrapper is borrowed and retained
for the lifetime of the query-local engine. Process mining must not claim
collection authorization itself; the AQL consumer must supply and enforce the
collection access callback. Parser-callable process-mining functions are
registered by the query function registry through
`registerProcessMiningFunctions()`. The analytics namespace's logging helper
is diagnostic output, not the consumer registry.

**Failure and performance:** database-not-open and malformed records return
or skip according to the implementation. Timestamp sorting and variant/trace
materialization require full log data in memory. Cancellation, per-operation
limits and partial-extraction completeness are not represented by the public
`Status` contract. Linux and Windows use the same provider implementation.

### Flow 2: time-series consumer to forecasting model

1. A caller constructs `TimeSeries` and `ForecastModel`, fits with
   `ForecastConfig`, then predicts or evaluates
   ([`include/analytics/forecasting.h`](../../include/analytics/forecasting.h)).
2. `ForecastModel` owns coefficients, residual state, training timestamps,
   in-sample quality and optional cache in a mutex-protected implementation
   ([`src/analytics/forecasting.cpp:1959-2079`](forecasting.cpp)).
3. `serialize()` persists model parameters and training metadata to text;
   `deserialize()` validates a CRC-32 model checksum before restoring state
   ([`src/analytics/forecasting.cpp:2379-2555`](forecasting.cpp)).

**Data contract:** timestamps and values are in-memory
`TimeSeriesPoint`; forecasts are timestamped values with lower/upper intervals.
Configuration controls method, seasonality, ARIMA/SARIMA/Prophet parameters,
confidence and ensemble weights. Serialisation is a model snapshot, not a
tenant-scoped model registry or dataset revision.

**Ownership and concurrency:** fit/predict/serialize are internally
mutex-protected; `fit()` holds the fit lock while launching tuning futures.
`update()` returns no-op for an unfitted model and mutates in-memory state.
No model/version/tenant/retention owner is enforced by this class.

**Failure and recovery:** invalid series, steps, seasonality and singular
ARIMA paths have explicit exceptions or fallbacks; ensemble component failure
is partial in the documented contract. CRC-32 detects accidental mismatch but
is not a trust-chain signature. Legacy models without checksum emit a warning
and remain accepted. Persistent model registry lifecycle and dataset provenance
remain separate module contracts.

### Flow 3: anomaly/analytics consumer to external ML serving

1. `MLServingClient` selects an ONNX or TensorFlow Serving backend and receives
   named row-major float32 tensors
   ([`include/analytics/ml_serving.h`](../../include/analytics/ml_serving.h)).
2. `inferFromDataPoint()` converts a `DataPoint` by sorting numeric field names;
   it is a typed feature adapter, not a model-schema validator
   ([`src/analytics/ml_serving.cpp:868-900`](ml_serving.cpp)).
3. The policy-aware overload enforces concurrency and wall-clock timeout,
   returns structured statuses and correlates operation IDs
   ([`src/analytics/ml_serving.cpp:794-855`](ml_serving.cpp)).

**Data contract:** `MLServingRequest` carries model name/version and named
tensor shapes/data. `MLServingResponse` carries status, outputs, latency,
operation/correlation ID, failure class and operator hints. Backend availability
is compile/runtime capability, not model authorization.

**Ownership and cancellation:** ONNX sessions and TF HTTP calls are backend
resources; the client owns backend selection and shared in-flight count.
Timeout uses an async future and does not preempt or cancel the underlying
inference. Queue depth is declared in `BoundedExecutionPolicy` but is not a
separately implemented waiting queue:
the implementation rejects immediately when `max_concurrent_requests` is reached
([`include/analytics/analytics_api_contract.h:246-286`](../../include/analytics/analytics_api_contract.h)).

**Failure and performance:** missing backend/model, invalid tensor shape,
backend and timeout/policy rejection are explicit statuses. There is no
automatic fallback after a backend error. External TF transport and ONNX
session/model loading require separate availability and integrity evidence;
representative latency and throughput are not established by unit/fallback
tests.

## ML artifact lifecycle: implemented core and proposed target

The source-backed gap is not another inference wrapper: AutoML's
[`ModelServingEngine`](../../include/analytics/model_serving.h) keeps a
thread-safe in-memory `(name, version)` registry and provides serialization/load
helpers ([`model_serving.cpp:240`](model_serving.cpp),
[`model_serving.cpp:487`](model_serving.cpp)). `ForecastModel` can serialize
and deserialize its fitted state
([`forecasting.h:318`](../../include/analytics/forecasting.h)), but that
format does not supply durable registry identity or authorization.
`AutoMLModel::serialize()` emits versioned inference snapshots for trained
`LINEAR_REGRESSION`, `LOGISTIC_REGRESSION`, `DECISION_TREE`,
`RANDOM_FOREST`, `GRADIENT_BOOSTING` and `KNN` models. Logistic-regression snapshots
preserve class weights, biases, label order and training parameters, including
the existing binary regression-proxy task. Tree snapshots preserve the node
graph, per-tree parameters and classifier probabilities; forest snapshots
retain every constituent tree and the forest's task/class identity.
Gradient-boosting snapshots retain the base value and each weighted
regression-tree stage; the current classifier is binary-only, and multiclass
snapshots are rejected. The serializers also preserve feature names,
polynomial-expansion state, scaler values and feature importance.
Deserialization validates weight dimensions, tree indices, unique parentage,
reachability, boosting-stage rates, task/class consistency and finite values
before restoring state ([`automl.cpp`](automl.cpp)). KNN snapshots preserve the
normalized training rows, both target vectors and `k`, and validate row
dimensions, finite values and task/class identity. Their size grows with
training-set cardinality; the configured artifact payload bound is enforced by
`ModelArtifactStore`, not by AutoML serialization. Generated ensembles and
legacy metadata-only snapshots remain untrained, and the serving registry
rejects them even when the supplied digest matches. Direct AutoML
prediction and explanation reject untrained and moved-from instances with
`std::logic_error`. This
algorithm-specific snapshot support does not by itself implement durable
serving activation. An internal
[`ModelArtifactStore`](model_artifact_store.h) provides a bounded, RocksDB-backed
core for immutable tenant/kind/model/version payloads. Each artifact is one
canonical `BaseEntity` record containing metadata and a binary payload field;
the RocksDB value is the serialized entity, not a separate raw-payload record.
The lower-level RocksDB transaction provides the durable write boundary. Reads
validate entity type, schema version, identity and SHA-256. List pages return
metadata summaries without copying payload fields into the result, but scanning
still reads and parses each complete entity value; per-record input is bounded
by the configured payload limit, and scan performance is not measured.
Deletion is a durable tombstone. Payload and page limits are required from the
host rather than guessed here. The tenant key is not authentication or
authorization, and SHA-256 detects content changes but does not establish
signer provenance. The store does not deserialize or validate model formats.
Focused real-RocksDB tests assert the BaseEntity representation and restart
behavior. On 2026-12-02, the three focused AutoML, model-serving and
model-artifact-store targets built in `build-msvc-windows-release`; their
registered test wrappers reported 105 passed and two opt-in performance tests
skipped. The end-to-end regression test covers training, canonical
`BaseEntity` persistence, database reopen, digest-verified read, serving load
and prediction parity.

This store is the internal RocksDB repository and lifecycle provider for the
approved immutable AutoML/forecast slice; it is not a public C++ or transport
provider. The HTTP server exposes an authenticated,
tenant-scoped CRUD adapter over this store at `/api/v1/ml/artifacts`; the host
derives tenant identity from the authorized token context and does not accept a
caller-selected tenant. It also exposes compare-and-swap alias promotion and
resolution at `/api/v1/ml/artifacts/{kind}/{model_id}/aliases/{alias}`. Alias
metadata is a separate BaseEntity, and resolution returns digest-verified bytes
for the exact target version without fallback. Request/response payloads use
the existing `THEMIS_MAX_BODY_BYTES` bound, and list pages use
`THEMIS_ANALYTICS_ARTIFACT_MAX_PAGE_SIZE` (default 100). Payload transfer is
buffered. Publication admits only deserialized, trained `automl` snapshots and
fitted `forecast` snapshots. Alias promotion and resolution repeat the
kind-aware inference-readiness check, and incompatible legacy targets fail
closed. Thus store state `ACTIVE` means retrievable, digest-verified and
admission-compatible, but not automatically loaded into `ModelServingEngine`.
Authenticated AQL provides
pinned read-only inference, while `automl-artifact-inference` is caller-side
Skill guidance only. Per-tenant cardinality/total-byte quotas, authoritative
dataset lineage, automatic serving activation, retention, purge and recovery
remain unimplemented. The store now persists internal tenant-scoped training
run metadata as BaseEntity records and validates status transitions using
`training::JobStatus`; it also lists runs in bounded, tenant-scoped pages. Each
page has an independent RocksDB snapshot, and corrupt/storage outcomes discard
partial results. Its dataset revision field is an opaque reference from a
trusted internal caller only; no authoritative revision provider exists and
HTTP run creation is not wired. MCP integration is explicitly outside this
work's scope.

The store keeps one BaseEntity per artifact in RocksDB rather than using
`BlobStorageManager`; that first slice can commit the complete entity
atomically, but does not provide blob cleanup, cross-backend reconciliation or
streaming.
`ModelServingEngine` remains the inference engine/cache, not a second source of
durable truth. Before any later blob composition, verify the existing
[`BlobStorageManager`](../../include/storage/blob_storage_manager.h), its
production host wiring, tenant-safe blob IDs, encryption, backend and
cleanup behavior. Its `put/get/remove` API does not provide an atomic
transaction with metadata in RocksDB, so the lifecycle must use staged states
and reconciliation rather than claiming cross-provider atomicity.

Target records are:

- immutable serialized AutoML/forecast model versions, keyed by authenticated
  tenant, kind, opaque model ID and immutable version;
- dataset lineage references to an authoritative collection/snapshot revision,
  not copied collection contents;
- training-run records with validated transitions and model-output references;
- serving aliases that point to an exact immutable version and use
  compare-and-swap promotion.

Create validates schema/format and authorization, stores bytes under a
tenant-isolated identifier, verifies SHA-256, then atomically publishes
metadata and the idempotency result in RocksDB. Updates create a new version.
Reads authorize before blob retrieval and verify integrity before model
deserialization. Delete first tombstones and blocks new promotion/loads; purge
waits for retention and references/in-flight inference to drain. Recovery
classifies staged metadata, missing/corrupt payloads and orphan blobs, and
never reports a partial object as ready.

HTTP owns management and model-payload transfer with explicit size/duration
bounds. Streaming is a target only if the selected blob provider supports it;
otherwise enforce a configured maximum and bounded buffering. MCP is outside
the current artifact-lifecycle scope. Skills orchestrate authorized transports
and do not provide authorization. AQL is limited to bounded, read-only
inference using an authorized collection and pinned model version. It must not
carry model bytes or mutate registry state inside query execution. Do not
introduce a transport-specific registry or duplicate feature-schema validation
in handlers. The current AQL/Skill and HTTP alias slices are implemented but
not yet build/test-verified; they do not complete the durable lifecycle.

## Fehlerpfade und Resilienz

- Use the component's declared result/status and the shared contract where
  applicable. Unsupported optional capabilities and invalid input are explicit
  failure conditions; do not reinterpret them as successful output.
- Streaming callers must handle configured window/resource limits,
  backpressure, and late-event outcomes.
- Serving and export callers must honor configured integrity, transport, and
  bounded-execution policies. A zero policy limit means unconstrained where the
  shared policy defines it that way.
- Distributed callers must inspect shard outcomes before treating an aggregate
  as complete.

For exact declarations and integration notes, see [API.md](./API.md) and
[IMPLEMENTATION.md](./IMPLEMENTATION.md). For focused build/test instructions,
see [MODULE_GUIDE.md](./MODULE_GUIDE.md).

## Nicht-Ziele

- Analytics does not own query-language parsing, canonical storage,
  authentication, or transport authorization.
- Current in-memory windows and joins do not provide durable checkpoint,
  source-offset, or sink-commit recovery.
- A declared API, registered test, or optional backend does not establish
  production host wiring or release-scale performance.

## Verweise

[API contract](./API.md) · [Roadmap](./ROADMAP.md) ·
[Performance expectations](./PERFORMANCE_EXPECTATIONS.md) ·
[Implementation guide](./IMPLEMENTATION.md) ·
[Focused tests](../../tests/analytics/)
