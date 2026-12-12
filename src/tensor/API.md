---
Author: "ThemisDB Contributors"
Created: "2026-10-21"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Tensor Module API Contract

## Public interfaces in scope

This module exposes a small set of public tensor-facing contracts that are used by other parts of ThemisDB:

### Compression strategies

- `TTDecompositionStrategy::compress()` performs TT-SVD on dense input and
  returns the serialized TTTrain payload in `compressed_data`. Its compressed
  size and ratio include the complete serialized representation, not only the
  core parameters. It reports the decomposer's measured relative error and
  retains the payload and measured metrics with `success=false` if the error is
  non-finite or exceeds `config.tt_epsilon`; it rejects non-finite data, invalid
  or overflowing mode shapes, invalid rank limits, and epsilon values outside
  finite `(0, 1]`.
- `TTDecompositionStrategy::compressTTTrain()` currently returns an explicit
  unsuccessful result: TT rounding is not implemented by this strategy, so it
  does not claim synthetic compressed sizes, ranks, or error metrics.
- `QuantizationStrategy`, `SamplingStrategy`, and `HashingStrategy` can still be
  created by the factory, but their dense and TTTrain `compress()` methods are
  unsupported and return `success=false`, an explanatory error, no payload,
  and zero size/ratio/error/rank metrics. Their `estimateRatio()` values are
  estimates only and do not indicate that an encoder exists. Hash fingerprints
  are not reversible compression payloads.
- `FallbackCompressionStrategy` accepts a candidate only when it reports
  success and supplies a non-empty serialized payload. Pushed strategies run in
  insertion order and replace the built-in chain; without pushed strategies,
  only the built-in TT-SVD strategy is tried because the other built-in
  compressors do not currently produce payloads. Exhaustion returns
  `success=false` with per-strategy diagnostics after at most eight non-null
  configured attempts. This bounds attempt count, not execution time; custom
  strategies must enforce their own resource deadlines. Exceptions propagate.
- `CompressionGuard` rejects a strategy result that reports success without a
  payload and clears its unsupported size, ratio, error, rank, and metadata
  claims. `getResultOrFallback()` returns the stored result unchanged: it does
  not invent success or replace measured failure details with a fallback ratio.
  Its legacy ratio argument is retained but ignored.
- `CompressionFactory` synchronizes registered strategy lookup and replacement.
  Each `create()` result is uniquely owned but forwards to the shared registered
  implementation; replacing a registration does not invalidate existing
  handles. Calls through different handles are not serialized, so custom
  strategy implementations must provide their own required call safety.
- `RankBasedPrioritization` parses strict UTC ISO timestamps (optionally with
  fractional seconds); invalid, unsupported-offset, or future values receive
  zero freshness rather than being interpreted in the host's local timezone.
- `AdaptiveRouting` synchronizes outcome recording and route snapshots, ignores
  empty targets and invalid latencies, and breaks equal positive scores by
  target name. Copies retain independent snapshots of learned metrics;
  `recordOutcome()` is potentially throwing so allocation or synchronization
  failures propagate instead of terminating. Direct calls remain compatible;
  callers storing a pointer to its former `noexcept` member-function type must
  update that type.

### `TensorCompressionRoutingAccelerator`

- `tryCompressToInt8()` and `tryComputeRoutingScores()` are the evidence-facing
  APIs: they distinguish successful empty output, invalid arguments and
  backend failure, and report `degraded=true` for a CPU fallback.
- The legacy vector-returning wrappers preserve successful callers but now
  throw `std::invalid_argument` for invalid scale, non-finite values, ragged
  route shapes, or CUDA dimension overflow.
- CUDA-to-CPU recovery is bounded to one failed dispatch followed by one CPU
  execution. It never retries indefinitely; aggregate fallback/error counts
  remain available through `stats()`.

### `TensorButterflyOperator` and TT decomposition

- `TensorButterflyOperator::apply()` validates mode metadata, rank continuity,
  terminal ranks, overflow-safe core sizes, data lengths and finite values
  before invoking native or injected transforms. An injected transform that
  changes fiber length is rejected rather than partially scattered.
- `TensorTrainDecomposer::decompose()` rejects zero modes, overflowing shape
  products, size mismatches, non-finite input and invalid epsilon values.
  `eps == 0` is the supported exact-decomposition setting; positive epsilon
  values request tolerance-based truncation.

### `TensorIndexManager`

Location: `include/tensor/tensor_index_manager.h`

Responsibilities:

- report a heuristic route recommendation using `routeFor()`
- create or retrieve index instances using `createIndex()` and `getIndex()`
- remove and list indexes through `dropIndex()`, `dropTenantIndexes()`, `listIndexes()`
- optionally pin TT-core pages using `mapCores()` and `ggmlCorePtrs()`
- persist indexes with `setDataDir()` and `flushAll()`

Contract notes:

- `routeFor()` returns `TENSOR_TRAIN`, `HYBRID`, or `HNSW` from dimension and
  estimated vector count.
- `createIndex(dim > 0)` applies the route: HNSW and HYBRID construct
  `HnswTTBridge`; TENSOR_TRAIN constructs `FlatTensorIndex`. `dim == 0` keeps
  the explicit flat reference implementation.
- HNSW/HYBRID persistence uses `.htb`; TENSOR_TRAIN persistence uses `.ttidx`.
- For a configured nonzero dimension, empty indexes retain that dimension
  after snapshot restore. Flat-index statistics report the logical vector
  dimension rather than the first TT mode. A populated snapshot incompatible
  with the configured dimension is rejected; an empty snapshot does not
  independently record that dimension.
- `createIndex()` rejects a scope with both route-specific snapshot types;
  `dropIndex()` removes both matching snapshot types so route changes cannot
  leave stale in-memory or on-disk ambiguity.
- `createIndex()` returns `nullptr` for invalid parameters or when a persisted
  snapshot cannot be restored; it never registers an empty index after a
  failed restore. `getIndex()` returns `nullptr` when the key is not registered.
- Snapshots use independently encoded tenant/collection/field components
  under `<data_dir>/v2/`. Ambiguous snapshots from the former flat filename
  layout are not imported; rebuild them from source data. Tenant deletion
  fails while any unscoped legacy snapshot remains, rather than claiming that
  all tenant files were removed.
- The `RocksDBWrapper` passed to `create()` is not the storage backend for the
  manager's `ITensorIndex` contents. Those contents are restored from and
  explicitly flushed to `.ttidx` files in `data_dir`; host startup currently
  flushes them during clean shutdown. Mutations are not automatically
  persisted, so this is not a crash-durable write contract.
- `tryDropTenantIndexes()` returns `false` on file/database deletion failures;
  for file-backed snapshots it removes the complete encoded tenant directory.
  Matching RocksDB keys are collected by checked prefix scans and deleted in
  one atomic database batch. Filesystem, database, and in-memory cleanup do not
  share a cross-resource transaction; retry tenant deletion after a reported
  failure.
  The existing `dropTenantIndexes()` void API delegates to this checked path
  and logs failures. `dropIndex()` returns `false` if its persisted file cannot
  be removed and leaves the live registry entry intact.
- Registry keys use length-prefixed components and snapshot paths encode each
  scope component independently, preventing delimiter and path aliases.
- `getIndex()` and `createIndex()` return manager-owned raw pointers. The
  pointer expires on drop or manager destruction; external users must
  coordinate those operations with access. `mapCores()` serializes its
  lookup-and-copy against manager drops and returns an independently owned
  bridge. `flushAll()`, restore, and drop are serialized so the manager does
  not destroy an index during its save.
- `flushAll()` writes a temporary snapshot and atomically replaces the
  destination. It remains an explicit flush operation, not per-mutation or
  power-loss durability; the host currently flushes during clean shutdown.
- Corrupt restore, filesystem deletion, and database deletion failures are
  logged and exposed through the relevant return value.
- `ggmlCorePtrs()` is deprecated; use the owning `mapCores()` API. Its cached
  bridge keeps pointers valid across index mutations, but cache eviction or
  manager destruction invalidates them.

### Tensor index HTTP ingress

When `tensor_index` is configured, `main_server.cpp` attaches the host-owned
`TensorIndexManager` to `HttpServer`. The HTTP surface is intentionally limited
to writes and searches on scopes already declared by `tensor_index.indexes`:

- `POST /api/v1/tensor/index/add` accepts `{collection, field, id, vector}`.
- `POST /api/v1/tensor/index/search` accepts
  `{collection, field, vector, top_k?}`; `top_k` defaults to 10 and is bounded
  to 1..1000.
- `vector` must have exactly the index's configured dimension and contain
  finite float32 values. `id` must fit signed 64-bit. Malformed input and
  dimension mismatch return HTTP 400; duplicate/rejected writes return 409.
- The tenant is derived from the validated authentication context. If that
  identity has no tenant, it comes from the server's configured
  `entity_tenant_id`. The caller cannot select a tenant; `tenant_id` in the
  body is rejected. Authenticated non-admin requests require the matching data
  scope and an explicit collection-level policy.
- An unattached manager returns 503 and an undeclared tenant/collection/field
  scope returns 404. Creating and dropping indexes remain host lifecycle
  operations, not HTTP operations.
- Writes update the live in-memory index. The host persists them via
  `TensorIndexManager::flushAll()` during clean shutdown; the API does not
  promise write-through or power-loss durability.

### `TensorFingerprintGraph`

Location: `include/tensor/tensor_fingerprint_graph.h`

Responsibilities:

- register adapter fingerprints via `addAdapter()`
- remove them with `removeAdapter()`
- query candidate similarity with `findSimilar()` and `findSimilarByFingerprint()`
- inspect graph state via `entry()`, `size()`, `adapterKeys()`, and `stats()`

Contract notes:

- `findSimilar()` excludes the query key and other tenants' candidates; callers
  must still authorize the query key themselves. Candidates are not restricted
  to the query's domain or base model; the repository regression suite
  intentionally expects a cross-base-model candidate. Callers must verify
  compatibility before applying a returned adapter.
- `findSimilarForTenant()` additionally rejects an empty or mismatching expected
  tenant while holding the graph lock; callers must authenticate that tenant
- `snapshotSimilarForTenant()` returns the query domain and base model with the
  selected candidates, or no snapshot for a missing query. Scoring can run
  after candidate selection and injected callbacks remain trusted.
- the request-aware `findSimilar(query_key, k, request, stop_reason)` overload
  polls while collecting candidates and between per-candidate similarity
  operations; it discards partial results and reports cancellation or deadline
  expiry through `stop_reason`
- each TT inner-product and injected exact-similarity callback remains
  synchronous and checkpoint-only, as does result sorting, so one such operation
  can overrun a deadline
- `findSimilarByFingerprint()` returns results sorted by descending similarity
- invalid magnitude, invalid scores, or missing candidate trains result in empty output with diagnostics rather than silent bad values

### `AdapterRepository`

Location: `include/tensor/adapter_repository.h`

Responsibilities:

- persist TT trains for a domain / base-model pair
- load adapter descriptors through `loadAdapter()`
- list domains and adapter keys
- optionally hook a `TensorFingerprintGraph` with `setFingerprintGraph()`

Contract notes:

- storage is tenant-scoped and keyed by domain + base-model metadata
- `store()` rejects trains that cannot be safely scored by the fingerprint
  graph before writing or replacing the stored adapter
- `tenantId()` exposes the repository's fixed namespace, not caller authentication
- `store()` currently rejects non-empty `AdapterMetadata`; it does not report
  success while silently discarding provenance.
- Explicit-tenant `store()` overloads require the supplied tenant to match the
  repository's fixed namespace. The serialized-train overload validates and
  deserializes the binary TTTrain payload before delegating to canonical store;
  malformed payloads and tenant mismatches fail without writing. Exceptions
  from serialization, backend, or graph operations propagate; an incomplete
  graph-update rollback reports `std::runtime_error`.
- `setFingerprintGraph()` rebuilds the tenant's graph entries from one bounded,
  atomic backend snapshot using default `AdapterSnapshotLimits`; hydration
  streams each validated descriptor into a staging graph and does not fall
  back to separate list/get calls. A backend without bounded snapshot support,
  a resource-limit failure, corrupt records, or key collisions fail without
  partially changing shared graph entries. A failed graph update after
  `store()` rolls the backend record back; if that rollback fails, the method
  throws. The backend and graph still do not share a cross-component
  transaction.
- `setAnnFrontdoor()` may run concurrently with repository reads and writes;
  operations take a shared pointer snapshot under the repository graph lock.
- `forEachAdapterSnapshot()` visits validated tenant adapter records from one
  backend point-in-time view. `AdapterSnapshotLimits` caps record count,
  aggregate key-plus-value bytes, per-record bytes, and elapsed time, and
  supports cooperative cancellation between records. Its decoded-byte limits
  cap aggregate and per-record logical TTTrain storage before vector
  allocations; they exclude allocator overhead, spare vector capacity, and
  derived fingerprint-graph memory. It does not use a list/get fallback. The
  callback receives one decoded descriptor at a time; it may have consumed
  earlier records if a later record fails.
- `loadAdaptersSnapshot()` remains a collecting convenience API with default
  limits of 10,000 records, 256 MiB serialized aggregate bytes, 32 MiB
  serialized per record, 30 seconds, 512 MiB aggregate logical train bytes, and
  64 MiB logical train bytes per record. These deterministic train-size budgets
  are not an RSS ceiling. It retains the complete decoded result, so callers
  handling large populations should use the visitor. The startup tensor
  publisher streams records into its local fingerprint graph rather than
  retaining a complete serialized snapshot plus a decoded descriptor vector.
  The snapshot visitor decodes its borrowed record view directly, without an
  intermediate serialized-vector copy. Its source ID remains an
  operator-supplied label, not a backend revision.
- missing or malformed adapter state is treated as a fail-safe condition

### `TensorMidLayer`

- When querying a configured repository by domain and base model, `summarize()`
  rejects an empty or different context tenant with `std::invalid_argument`.
- Graph fallback checks the registered query's tenant against the supplied
  context under the graph lock. Callers must still authenticate the tenant and
  authorize the scope. Injected similarity backends remain responsible for
  their own data access and candidate provenance.
- `summarizeFederatedShards()` loops over caller-supplied scope IDs and invokes
  the same local repository/graph dependencies; it is in-process scope
  aggregation, not remote federation, and a scope counts as participating only
  when candidates are returned. It does not fetch remote shards.
  `TensorRAGPipeline` supplies tenant and scope from its instance
  configuration, not from each `step()` request. These are host composition
  boundaries, not distributed transport or per-request authentication.

### `TensorMmapBridge`

Location: `include/tensor/tensor_mmap_bridge.h`

Responsibilities:

- represent pinned or mmap-backed TT-core views
- expose RAII ownership of mapped memory blocks
- keep pointer validity aligned with the lifetime of the bridge object

Contract notes:

- bridge lifetime must be kept alive as long as mapped slices are used
- memory resets and munmap behavior are part of the object contract
- the manager's `mapCores()` path currently builds from an in-memory TT train; the bridge uses anonymous mapping plus a copy unless an SST mapper is injected. `buildFromFd()` separately supports a file-backed `MAP_SHARED` path where available.

### `PersistentTensorFingerprintGraph`

- `rehydrate()` checks persisted entries and journal targets against the
  configured tenant and domain before replay or graph replacement. It preserves
  unrelated graph entries, atomically replaces this tenant/domain view for
  graph readers, and returns `false` for invalid, ambiguous, or conflicting data.
- Mutations use one stable journal slot per tenant/domain and replay pending
  intent before accepting another write. Multiple outstanding records targeting
  the same entry fail closed rather than relying on journal-key ordering.
- If an entry mutation succeeds but journal cleanup fails, the operation remains
  committed and its journal is replayed before a later write. An apply failure
  with an undeletable journal is likewise treated as accepted intent; cleanup
  failures are logged. Callers must still serialize mutations across wrappers.
- TT-train decoding rejects truncated data, overflowing lengths and trailing
  bytes; graph insertion additionally checks mode sizes, adjacent ranks,
  allocation-size overflow and finite core values. Decoding does not
  authenticate records or impose a fixed scoring resource limit.
- The RocksDB tensor backend reports read and iterator failures as exceptions,
  rather than treating them as missing records or a complete prefix scan.
  Existing callers of the backend must handle `std::runtime_error`.
- During recovery the caller must exclude graph readers and writers as well as
  backend mutations. All journal records are validated before replay, but replay
  may modify the backend before a later write or cleanup failure leaves recovery
  incomplete. Add/remove also require serialized mutations and reject conflicting
  tenant/domain graph keys. Recovery is not a transactional storage snapshot and
  callers must handle failures explicitly.

### `DreamOrchestrator`

Location: `include/tensor/dream_orchestrator.h`

Responsibilities:

- create research-mode runs and retain their descriptors by `run_id`
- aggregate completed evaluation, ethics, isolation, provenance, and security evidence
- retain and serialize the unified report with all five `BRAIN-DREAM-*` gate statuses

Contract notes:

- `DreamGateStatus` is the shared `pass|hold|fail` vocabulary. Missing evidence is
  `hold`; non-finite metrics and detected regressions fail closed.
- Ethics vetoes fail `BRAIN-DREAM-ETHICS-BOUNDARY`; unresolved security vetoes
  hold, and confirmed leakage fails the security outcome and isolation gate.
- Utility requires finite Recall@10 and nDCG@10 deltas, neither below baseline,
  and a positive gain in at least one. Positive hallucination or error-rate
  deltas fail nonregression.
- Reports conform to `src/tensor/DREAM_MODE_GATE_REPORT_SCHEMA.json` and are
  queryable by run ID for the orchestrator instance lifetime; they are not
  durable across process restarts. Callers must supply evidence from the
  evaluation, ethics, and security checks.
- Lifecycle transitions to R1/R2/R3 require all five gates and security to
  pass. Reaching R3 records lifecycle state only; it does not authorize or
  execute promotion transfer. Callers that previously transitioned without
  validation evidence must call `validateRun()` first and handle a rejected
  transition. Abort and failure retain the last report for audit, mark it
  ineligible for transitions, and require fresh validation before re-entry.
- `finalizeManifest(run_id, manifest)` validates the complete caller-supplied JSON
  against the build-embedded `DREAM_MODE_MANIFEST_SCHEMA.json` before publishing a
  result. Missing fields, wrong types, unknown closed-object properties, invalid
  hashes/timestamps, and invalid decision payloads are rejected rather than repaired.
- Decisions use exactly `no_go`, `research_only`, or `promotion_candidate`.
  Rationale and `approved_by` must contain non-whitespace text; the schema
  requires the approval reference for all three classes. A promotion candidate
  additionally requires fresh passing gate/security evidence. An approval
  reference records accountability; it does not authenticate an approver or
  authorize a production write.
- Finalization binds run identity, dataset name/reference, seeds, and reported
  evidence to the stored run/report. `dataset.name` must match the run's
  `dataset_ref`. Rejections return no manifest and append an audit reason.
  Returned manifests and audit records are instance-local, not a durable
  evidence archive. No live production activation or promotion transfer is
  performed.
- `getFinalizedManifestByRunId()` returns an owned copy. Identical finalization
  retries return the saved packet; changed packets, validation, and transitions
  are rejected after success. Abort/failure clears that packet and invalidates
  evidence before re-finalization. Nonnegative seeds are required at run creation
  so the descriptor can be represented by the manifest schema.
- Dataset hashes, build metadata, missing metrics, and latency measurements remain
  caller-supplied; schema validation does not establish their authenticity.
- Without fresh validation, manifests must report held gates and unsuccessful
  safety checks. Failed or reset evidence permits only a `no_go` decision;
  obtain fresh evidence before attempting a less restrictive classification.

## Error and edge-case contract

The module strongly prefers explicit failure to silent recovery. In API terms that means:

- `UTRConverter::fromDocument()` requires an available `ITextEncoder` or
  `EmbedFn` by default. Non-production callers may explicitly set
  `UTRConfig::allow_lexical_fallback=true`; that result carries
  `embedding_quality="lexical"`, `degraded=true`, and
  `degradation_reason="lexical_fallback"`. Production mode rejects the
  lexical fallback even when it is opted into. `documentMetadata()` exposes
  these fields for result consumers.

- `addAdapter()` returns `false` for empty or malformed TT cores.
- `ITensorIndex::add()` rejects malformed TT shape/rank metadata and mode sizes
  that differ from existing entries; `search()` returns no results for malformed
  queries or query modes incompatible with the index. `.ttidx` loading rejects
  mode/core count or dimension mismatches, including mixed shapes across entries,
  and leaves existing contents intact.
  Persisted files with incomplete or inconsistent mode metadata must be rebuilt
  from their source vectors.
- invalid exact-similarity math is rejected/skipped with diagnostics on the relevant `findSimilar()` paths; empty fingerprint input and `k == 0` return empty results directly.
- missing index or adapter is represented by `nullptr`, `false`, or an empty result according to the called API.
- ingestion decomposition saturation returns an empty train with
  `metadata["tt_failure"]="concurrency_limit_reached"`; it does not busy-wait.
- data persistence and cleanup must remain paired

This is the public behavior contract for the tensor module, and it is the contract that callers should rely on when integrating with higher-level retrieval flows.
