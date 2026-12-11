---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "ROADMAP.md"
  - "FUTURE_ENHANCEMENTS.md"
  - "../../include/tensor/tensor_index_manager.h"
  - "../../include/tensor/tensor_core_bridge.h"
  - "../../include/tensor/tensor_fingerprint_graph.h"
  - "../../include/tensor/dream_orchestrator.h"
  - "./DREAM_MODE_GATE_REPORT_SCHEMA.json"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

> Exact model backend not verifiable from final document text alone.

# Architecture - Tensor Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The tensor module composes tensor index management, bridge-oriented ingestion/runtime behavior, fingerprint graph operations, and tensor-specific structural helper paths into a bounded subsystem.

## Provider / consumer boundary

- **Provides:** `TensorIndexManager`, ingestion/core bridges and
  `TensorMidLayer` expose typed operations
  ([headers](../../include/tensor/tensor_index_manager.h),
  [core bridge](../../include/tensor/tensor_core_bridge.h),
  [mid-layer](../../include/tensor/tensor_mid_layer.h)).
  [`main_server.cpp`](../main_server.cpp) composes the manager and both
  bridges into the ingestion toolbox only with a `tensor_index` config section.
  [`TensorRAGPipeline`](../rag/tensor_rag_pipeline.cpp) accepts a mid-layer
  by injection; [tests](../../tests/tensor/test_tensor_phase3.cpp) exercise
  that setter, not proof of automatic host wiring.
- **Consumes:** The core bridge retains an injected storage backend, or uses
  the configured default factory/in-memory fallback
  ([implementation](tensor_core_bridge.cpp)); the host above explicitly
  supplies a RocksDB backend. The mid-layer retains injected repository,
  graph and optional ANN frontdoor
  ([implementation](tensor_mid_layer.cpp)). Optional target links and source
  de-duplication are governed by [CMake](CMakeLists.txt).
- **Contract:** A returned index pointer belongs to the manager and expires on
  index/tenant drop or manager destruction; `createIndex` documents its own
  synchronization ([header](../../include/tensor/tensor_index_manager.h)).
  Invalid core records or backend failures return errors; repository tenant
  mismatch is rejected, but tenant strings are not caller authentication.
  Attached RAG mid-layers require tenant and scope; authorization belongs to
  the host, and the RAG pipeline retains those values in its instance config
  rather than receiving them per `step()` call. The host's manager receives a
  RocksDB handle, but its index snapshots are file-based; shutdown explicitly
  calls `flushAll()`. Corrupt snapshots fail restore, snapshot paths are
  collision-free, and persistence operations serialize flush/drop/restore.
  Failed file or RocksDB deletion is returned as failure. Manager-owned raw
  index pointers still require callers to synchronize direct use against drop.
  See the [API contract](API.md) and [roadmap](ROADMAP.md).
- **Target:** Keep storage, selection and serving as separate typed roles.
  The roadmap tracks shape/error checks, tenant isolation, lifetime,
  real-consumer validation and measured performance. Routing estimates do not
  select the manager's flat index, and stub benchmarks are not production
  performance evidence ([roadmap](ROADMAP.md)).

## Komponenten

### Role in the native database/LLM hybrid (design target; 2026-11-13)

Tensor abstraction is not merely prompt formatting or an additional vector
index. Distinguish:

- **Representation/storage:** TT cores, ranks, dtype/layout and reconstruction
  error for vectors or adapter updates; persist the required metadata and
  lifetimes through the selected backend.
- **Selection/planning:** `TensorMidLayer` normalizes adapter/package/
  fingerprint/shard scopes and queries injected repositories/fingerprint
  graphs. Summaries reduce candidate work, not necessarily prompt tokens.
- **Training/serving bridge:** `AdaLoraTTBridge` exposes adapter conversion,
  while `TensorRAGPipeline` and final-layer interfaces expose routing/handoffs.
  Verify the actual decoder/ggml consumer before claiming compressed
  execution, zero-copy, KV injection or live adapter switching.
- **Decentralized artifacts:** distributed-tensor planners and injected
  fetchers can support summary-first/exact-on-demand design. Planning APIs and
  in-process callback execution are not a built-in distributed transport.

The proposed contract binds tenant/base-model/artifact versions, shape,
dtype/layout, rank/scaling, decomposition profile, measured approximation
error, provenance and storage/mapping ownership. Qualify approximate summaries
with exact artifact/evidence checks where required; similarity is neither
authorization nor adapter compatibility.

**Observed AdaLoRA bridge behavior:** [`AdaLoraTTBridge`](../training/adalora_tt_bridge.cpp)
stores the effective `alpha/rank` separately from the TT cores and marks
`orthogonal_validated` only when normalized active directions satisfy
`eps_orth`; it checks but does not orthogonalize them. `store()` validates and
serializes the export (maximum 256 MiB) to tenant/name-scoped metadata through
the injected `TensorNetworkStorageEngine`, then updates an instance-local
export cache and in-process fingerprint graph. `loadAdapter()` checks that
cache first and reads the backend on a miss. Metadata persistence therefore
depends on the configured backend, while the cache and similarity graph are
not durable state. The injectable `mapAdapter()` hook does not itself establish
a default llama.cpp serving handoff.

Tensor representations do not create an unlimited semantic context window.
The existing RAG `tensor_hybrid`/`tensor_prefix` text compatibility modes are
not direct tensor/KV injection. Native tensor consumption needs separate
backend capability, numerical/quality tests and runtime evidence. See
[the tensor backlog](FUTURE_ENHANCEMENTS.md),
[training](../training/ARCHITECTURE.md), and
[native LLM architecture](../llm/ARCHITECTURE.md).

1. Tensor index and retrieval plane
- `TensorIndexManager::routeFor()` obtains a `TensorRouter` decision from a dimension-derived profile; `createIndex(dim > 0)` now applies that decision: HNSW/HYBRID routes construct `HnswTTBridge`, while TENSOR_TRAIN constructs the flat TT index. `dim == 0` retains the explicit flat reference implementation.
- It re-ranks HNSW candidates in TT space, adds entries held outside the graph,
  and rejects incompatible first-core dimensions before index or HNSW access.
- If HNSW navigation fails, `HnswTTBridge` scans the authoritative TT store
  before re-ranking rather than treating a partial candidate set as complete.
- `.htb` restoration treats the file as untrusted, validates bounded counts,
  core payload sizes, rank chains, unique IDs, and consistent non-empty mode
  shapes, then swaps state only after the full file is accepted.

2. Bridge and ingestion plane
- `TensorIngestionBridge` produces TT artifacts; `TensorCoreStorageBridge` writes serialized records through an injected storage backend; `TensorMmapBridge` supplies lifetime-bound core slices. The default manager mapping copies into anonymous mapped memory; direct file mapping requires the separate FD or injected mapper path.

3. Fingerprint and structural plane
- `AdapterRepository` may register TT trains with `TensorFingerprintGraph`. The graph stores first-core fingerprints and registered trains; key-based search uses TT inner products, while raw-fingerprint search scans candidates using approximate cosine similarity. Structural helpers are separate public surfaces.

4. Dream-Mode validation plane
- `DreamOrchestrator` accepts completed evaluation, ethics, isolation, provenance, and security evidence and emits all five `BRAIN-DREAM-*` statuses in the versioned report schema. It does not execute those external checks; missing evidence maps to `hold`.
- Reports and run descriptors are keyed in the orchestrator's in-memory maps and are not durable across process restarts. Promotion-candidate lifecycle transitions require passing gate evidence.
- Manifest finalization consumes the caller's complete manifest and the stored
  run/report. The build-embedded canonical manifest schema is the validation authority;
  malformed packets and contradictory run/evidence fields produce an audit
  rejection, not a partially finalized manifest. Decision rationale and
  approval references are mandatory. This is an in-process artifact boundary,
  not approver authentication, durable publication, or production activation.
  Finalized packets are immutable until abort/failure clears them and
  invalidates the run's validation evidence.

## Datenfluss

1. A caller supplies dimensions and vector count to `routeFor()` for a routing estimate.
2. `createIndex(dim > 0)` applies the route: HNSW/HYBRID create `HnswTTBridge`, TENSOR_TRAIN creates the flat TT index. `dim == 0` keeps the flat reference path. `addFlat()`/`searchFlat()` and `add()`/`search()` remain available through `ITensorIndex`.
3. Ingestion records are serialized and passed to the configured tensor storage backend. Adapter storage uses its own required backend and can optionally wire the fingerprint graph.
4. Similarity requests use either registered-train comparison or the approximate first-core fingerprint path; invalid/missing registered-train state is rejected or skipped, with diagnostics on the corresponding error paths.

The HTTP host attaches its startup-configured `TensorIndexManager` to
`HttpServer`. The add/search routes resolve the tenant from validated identity
or fixed single-tenant server configuration and only access predeclared scopes;
index lifecycle and clean-shutdown snapshot flushing remain host-owned.

Server startup can declare route-specific scopes under `tensor_index.indexes`:

```yaml
tensor_index:
  data_dir: "/var/lib/themis/tensor_indexes"
  epsilon: 0.01
  max_rank: 32
  indexes:
    - tenant_id: "tenant-a"
      collection: "documents"
      field: "embedding"
      dim: 768
```

Each declaration requires non-empty tenant, collection and field values plus a
positive `dim`. Per-entry `max_rank` and `epsilon` override the module defaults.
The manager creates or restores each scope and the server flushes registered
indexes during shutdown.
5. Dream-Mode callers provide completed evaluation, ethics, and security evidence to `DreamOrchestrator`; its report is queryable by `run_id` for the lifetime of that orchestrator.

## Source-verified integration limits

- **Index lifecycle:** `main_server.cpp` calls `TensorIndexManager::create(db)`
  and configures a data directory. The manager writes `.ttidx` snapshots only
  when `flushAll()` is called; the host calls it during clean shutdown, not on
  each index mutation. Versioned snapshots encode tenant, collection and field
  independently. Restore, flush, and drop share a persistence lock; flush
  atomically replaces each snapshot. `mapCores()` holds the lifecycle lock
  through the manager-owned lookup and bridge copy, so concurrent index drop
  cannot invalidate that read. Tenant-wide drop removes the tenant snapshot
  directory; `tryDropTenantIndexes()` uses checked RocksDB scans and reports
  scan errors explicitly, then deletes matching database keys in one atomic
  WriteBatch. Filesystem cleanup, database mutation, and registry/cache cleanup
  are not one cross-resource transaction; a reported failure may require a
  retry. The existing void API logs failures. Ambiguous flat-layout snapshots from prior
  versions are not imported, and their
  presence blocks restore/deletion until they are rebuilt or explicitly
  removed; the tensor module cannot infer their owner.
- **Adapter to RAG:** `AdapterRepository::store()` rejects non-empty
  `AdapterMetadata` until the storage format supports it. It checks graph
  registration and rolls back a backend write when graph registration fails;
  failed rollback is surfaced as an exception. `setFingerprintGraph()` loads
  and validates existing tenant records into a staging graph, then atomically
  replaces only the repository tenant's graph entries; malformed records or
  key collisions leave the shared graph unchanged. Hydration uses one bounded
  atomic prefix snapshot with default `AdapterSnapshotLimits` and streams
  validated records into the staging graph rather than using separate list/get
  reads or retaining an additional vector of complete decoded trains. Backend
  and graph remain separate stores without a shared transaction. The
  RAG pipeline's configured tenant and scope are fixed per pipeline instance;
  hosts serving multiple tenants must not share that context without an
  external per-request authorization boundary. The opt-in
  `sharding.tensor_projection_publisher` host path calls
  `forEachAdapterSnapshot()` to build the graph consumed by
  `LocalProjectionPublisher`. One backend snapshot is streamed with configured
  record, aggregate-byte, per-record-byte, elapsed-time and cancellation
  limits. Aggregate and per-record decoded TTTrain-byte budgets are checked
  before vector allocations; those logical budgets do not include allocator
  overhead, spare capacity, or graph-derived data. The backend value view is
  decoded directly, without a per-record serialized-vector copy. Decoded
  descriptors are not accumulated in a second full vector.
  The graph retains each exact train once for similarity, while metadata-only
  candidate copies stay lightweight. Resident graph memory remains
  proportional to the bounded tenant snapshot and no measured peak-RSS result
  is established. `loadAdaptersSnapshot()` remains a
  bounded collecting convenience API. New exact-boundary, over-limit,
  elapsed-time, cancellation, decoded-byte and corrupt-record tests are source-only and
  unvalidated; existing tests cover concurrent atomic updates, tenant
  isolation and reopen.
- **Federated summary:** `TensorMidLayer::summarizeFederatedShards()` iterates
  the supplied scope IDs and calls the same local `summarize()` dependencies
  for each. A scope is counted as contributing only when it returns candidates.
  It performs no ShardRPC fetch or remote shard lookup. Treat it as in-process
  multi-scope aggregation, not distributed execution; the
  [distributed tensor architecture](../distributed_tensor/ARCHITECTURE.md)
  documents the separate opt-in publisher/fetcher path.

## Schnittstellen

| Contract | Behavior |
|---|---|
| index contract | deterministic tensor index lifecycle and lookup behavior |
| bridge contract | explicit ingestion/core/mmap bridge outcomes |
| fingerprint contract | observable insert/query/neighbour/export behavior |
| structural contract | bounded behavior for tensor helper and transformation paths |
| compression factory | synchronized registry with uniquely owned handles that retain shared registered implementations across replacement |
| freshness prioritization | strict UTC timestamps; invalid, unsupported-offset, or future values receive zero freshness |
| adaptive routing | synchronized outcome snapshots, finite latency metrics, deterministic positive-score ties, and independent copy snapshots |
| Dream gate contract | normalized `pass|hold|fail` report and fail-closed candidate transitions |

## Performance Expectations

- `TensorFingerprintGraph::findSimilar` targets bounded query latency under candidate growth by
  caching per-adapter self inner-products and avoiding repeated norm recomputation.
- `TensorFingerprintGraph::findSimilarByFingerprint` uses cached fingerprint squared norms and
  overlap-only dot products with explicit zero-padding semantics for dimension mismatch.
- `AdapterRepository::store` overwrite path updates aggregate stats in O(1) and must not inflate
  `total_adapters` on idempotent key replacement.
- Baseline SLO envelope (release profile, reference CI hardware):
  - key-based similarity at 10k candidates: p95 <= 80 ms, p99 <= 140 ms
  - fingerprint similarity at 10k candidates: p95 <= 15 ms, p99 <= 30 ms

## Fehlerpfade und Resilienz

- tensor index lifecycle and route mismatches are explicit.
- bridge ingestion/persistence faults remain diagnosable.
- fingerprint graph path failures surface deterministic outcomes.
- advanced structural path failures remain observable and non-silent.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Caller
    participant Manager as TensorIndexManager
    participant Router as TensorRouter
    participant Index as Route-selected index
    Caller->>Manager: routeFor(dimensions, vector count)
    Manager->>Router: derive routing profile
    Router-->>Manager: route estimate
    Manager-->>Caller: route decision
    Caller->>Manager: createIndex(...)
    Manager->>Index: HNSW/HYBRID: construct HnswTTBridge
    Manager->>Index: TENSOR_TRAIN: construct FlatTensorIndex
    Index-->>Manager: index result
    Manager-->>Caller: create result
```

**Kurzinterpretation:** `routeFor()` returns a routing estimate. For
`createIndex(dim > 0)`, this estimate now controls implementation selection;
`dim == 0` explicitly remains the flat reference path.

## Nicht-Ziele

- Tensor abstraction does not establish direct compressed execution in
  llama.cpp, zero-copy behavior, KV injection, or live adapter switching.
- Candidate summaries and tensor representations do not create an unlimited
  semantic context window.
- The module does not own external model-serving orchestration outside its
  tensor boundaries.

## Sourcecode Verification (Module: tensor/architecture)

- Verified files:
  - src/tensor/tensor_index.cpp
  - src/tensor/tensor_index_manager.cpp
  - src/tensor/tensor_core_bridge.cpp
  - src/tensor/tensor_ingestion_bridge.cpp
  - src/tensor/hnsw_tt_bridge.cpp
  - src/tensor/tensor_fingerprint_graph.cpp
  - src/tensor/adapter_repository.cpp
  - src/tensor/hyper_index_builder.cpp
  - src/tensor/hiss_structural_search.cpp
  - src/tensor/tnsr_task.cpp
- Verified architecture claims:
  - index/retrieval + bridge/ingestion + fingerprint/structural plane split
  - explicit failure boundaries for index, bridge, and graph-operation faults
  - module-local ownership of tensor-domain behavior

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| CMake target | Linkage | Purpose |
|--------|-----------------|---------|
| `Threads::Threads` | public | Threading used by the library interface |
| `spdlog::spdlog` | private | Internal logging |
| `themis_core`, `themis_index`, `themis_rag`, `themis_query` | private, when each target exists | Optional integration with targets already defined by the build |
| storage headers | source-level | TT representation/decomposition, routing, and tensor storage backend contracts |

`themis_tensor` is a static library target requiring C++17. The source list and
conditional links are defined in `src/tensor/CMakeLists.txt`; sources already
owned by static owners or shared owners with exported symbols are excluded and
the owner is linked privately (`THEMIS_TENSOR_DEDUP_OWNER_SOURCES`). Tensor
test targets apply the same source-ownership filter. Test and benchmark
registration are defined in `tests/tensor/CMakeLists.txt` and
`benchmarks/tensor/CMakeLists.txt`. There is no single tensor-module runtime
configuration file: behavior is controlled by API arguments, injected backends,
and optional compile-time guards.

## Integration Points

### Critical Integration: Storage Tensor Network Engine
**Files:** `src/tensor/tensor_core_bridge.cpp` ↔ `storage/tensor_network_storage_engine.h`
**Contract:** `TensorCoreStorageBridge` stores serialized `TensorCoreRecord` bytes through `ITensorStorageBackend`. A backend or default factory can be injected; absent either, the implementation uses an in-memory backend. The bridge does not add a separate signature-validation or durable-storage guarantee.

### Integration: Ingestion contract
**Files:** `src/tensor/tensor_core_bridge.cpp` ↔ `include/ingestion/ingestion_sinks.h`
**Contract:** `TensorCoreStorageBridge` implements `ingestion::ITensorCoreBridge`; it validates tenant and record fields and reports backend write failures through its result type.

## Verweise

- [Module README](README.md) · [Module roadmap](ROADMAP.md) ·
  [Future enhancements](FUTURE_ENHANCEMENTS.md) · [API notes](API.md)
- [`tensor_index_manager.h`](../../include/tensor/tensor_index_manager.h) ·
  [`tensor_core_bridge.h`](../../include/tensor/tensor_core_bridge.h) ·
  [`tensor_fingerprint_graph.h`](../../include/tensor/tensor_fingerprint_graph.h)
- Source implementation and build/test evidence are listed in the sections above.