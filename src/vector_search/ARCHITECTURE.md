---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent; GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Architecture — Vector Search Module

## Kontext

`src/vector_search/` is a documentation boundary only. The runtime belongs to
the shared index subsystem in `include/index/` and `src/index/`. The public
contracts most directly relevant to this module are
`VectorIndexManager` and `MultiVectorSearch`; neither is implemented in this
directory.

## Provider / consumer boundary

**Provides.** This directory provides documentation, not a runtime contract.
The shared [`VectorIndexManager`](../../include/index/vector_index.h) provides
typed writes and KNN; [`QueryEngine`](../query/query_engine.cpp) and
[`VectorApiHandler`](../server/vector_api_handler.cpp) call KNN.
[`MultiVectorSearch`](../../include/index/multi_vector_search.h) fuses manager
results; [`tests/test_multi_vector_search.cpp`](../../tests/test_multi_vector_search.cpp)
constructs it, but a production caller was not established by this inspection.
A public method alone does not publish an endpoint.

**Consumes.** The manager borrows a `RocksDBWrapper`; `MultiVectorSearch`
borrows the manager, which must outlive it. Search uses the manager's
configured cache/backend and optional whitelist; advanced ANN is build and
configuration dependent. [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt)
includes the shared index sources. HNSW, FAISS, ScaNN and DiskANN support and
fallbacks must be checked for the particular build, not inferred from a header.

**Contract.** An index namespace or whitelist is not authorization: the
integrating caller owns trusted tenant/collection policy and result filtering.
The request-aware manager overload reports cancellation/deadline separately,
polls brute-force work, and discards late ANN results; synchronous ANN calls
are not preempted. `MultiVectorSearch` calls the overload without request
context; its batch returns an error rather than earlier results on a failed
query. Its mutable statistics have no synchronization in
[`multi_vector_search.cpp`](../index/multi_vector_search.cpp); synchronize
shared use, statistics reads and reset. Manager shutdown returns a status;
destruction cannot preserve pending writes. Writes can be staged or committed
before a later publication failure; inspect `Status` and the specific API.
HNSW snapshot save/restore and storage rebuild currently reject unsafe
operations; non-HNSW fallback snapshots are plaintext and do not guarantee
power-loss durability. See the [header](../../include/index/vector_index.h).

**Target (proposed).** Track request cancellation and shared-fusion concurrency
in the [roadmap](ROADMAP.md#v250-plan--reliability-and-evidence), alongside
existing field-routing and recovery work. The
[`vector_search` tests](../../tests/vector_search/CMakeLists.txt) and
[dedicated benchmark](../../benchmarks/vector_search/bench_vector_search_dedicated_gates.cpp)
use flat in-process fixtures, not the production ANN path. Registration is not
execution or a performance baseline.

## Komponenten

- **VectorIndexManager:** owns a vector namespace backed by RocksDB. It exposes
  entity mutation, KNN and filtered search, statistics, reindex/rebuild, and
  save/load operations. HNSW acceleration is optional and build-dependent;
  brute-force search is also supported.
- **MultiVectorSearch:** combines results from vector queries, query expansions,
  or keyword scores using configured fusion strategies. The current
  `searchMultiField()` implementation does not select field-specific indexes;
  it repeats one query vector through the shared manager.
- **AdvancedVectorIndex:** optional backend integration configured through the
  shared index API. `setAdvancedIndexConfig()` and `init()` report unsupported
  configurations through `Status`; an unavailable DiskANN/FAISS backend or
  advanced-index load/init failure does not silently fall back to HNSW.
- **DistributedVectorIndex:** a separate in-process, sharded ANN implementation
  in `src/index/`. Its presence does not imply durable replication or a
  production multi-node service.

## Schnittstellen

The public contracts are `VectorIndexManager` in `include/index/vector_index.h`
and `MultiVectorSearch` in `include/index/multi_vector_search.h`. The manager
returns `Status` plus result data for KNN operations; the aggregation methods
return `Result<MultiSearchResult>` (or a vector of those results for batch
search). Mutations and index lifecycle remain the manager's responsibility.

## Datenfluss

```mermaid
flowchart LR
    caller[Caller] -->|KNN or mutation| manager[VectorIndexManager]
    caller -->|multi-query fusion| multi[MultiVectorSearch]
    multi --> manager
    manager --> store[(RocksDB namespace)]
    manager --> cache[In-memory cache]
    manager --> ann[Optional HNSW or ANN backend]
    manager --> result[Status and ranked results]
```

Kurzinterpretation: Vector entities are stored through the shared RocksDB
namespace; searches use the configured in-memory or optional ANN path. Fusion
delegates individual searches to the manager and does not add another storage
backend.

Vector inputs and index configuration are passed through the shared public
interfaces. The manager reports failures through `Status`; manager-owned direct
and batch writes call `validateVectorWrite` and reject mismatched dimensions,
unsupported fields, and NaN/Inf values. External batch/MVCC mutations are
rejected until publication can be coordinated. The API does not define the numeric
E5400-series error taxonomy claimed by older module documents.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    actor Caller
    participant Multi as MultiVectorSearch
    participant Manager as VectorIndexManager
    participant Backend as Cache or optional ANN
    Caller->>Multi: search(query, config)
    Multi->>Manager: searchKnn(vector, fetch_k)
    Manager->>Backend: search using initialized metric
    Backend-->>Manager: candidates and distances
    Manager-->>Multi: Status and ranked results
    Multi-->>Caller: fused Result
```

Kurzinterpretation: The manager checks the query dimension and returns a status
with ranked candidates; multi-vector search fuses those candidates. A single
vector query may call the manager directly.

## Fehlerpfade und Resilienz

- Initialization rejects an empty namespace or a non-positive dimension.
- `searchKnn()` rejects a query dimension that does not match the initialized
  index. Search does not accept a separate metric argument; the index metric is
  selected at initialization.
- Entity operations can fail when the manager is uninitialized, the vector
  field is absent or malformed, storage operations fail, or optional encryption
  fails.
- Advanced index configuration can return an error when the requested support
  is unavailable in the build.
- FAISS advanced configurations require `THEMIS_GPU_ENABLED`; ScaNN is
  initialized without that flag. If DiskANN support is not compiled in,
  initialization returns an error rather than falling back.
- `MultiVectorSearch::SearchConfig::index_name` and `ef_search` are declared
  but are not read by the current implementation.
- Current write validation checks dimensions and finite values; KNN, filtered
  KNN, and radius queries also reject non-finite values. Backend result quality
  requires separate evidence.
- HNSW availability is conditional; callers must not assume a particular
  backend solely from the module name.
- `searchMultiField()` and `MultiQuery` field metadata do not currently implement
  field-specific routing or `require_all_fields` behavior.
- HNSW snapshot save/restore currently return errors; non-HNSW fallback has
  narrower plaintext snapshot support. This does not establish distributed
  persistence or replication.

## Validation evidence

The module-specific high-cardinality stress and integration soak fixtures use
flat in-process indexes. The dedicated benchmark also uses a synthetic flat
index. These are useful fixture-level checks but do not validate the production
runtime's ANN performance or release readiness. See
[performance expectations](PERFORMANCE_EXPECTATIONS.md) and
[module gaps](MODULE_GAPS.md). A CTest result from a preset with tests disabled
is not validation evidence; [the audit](AUDIT.md) records the current validation
status and limits.

## Nicht-Ziele

- Duplicating the index runtime under `src/vector_search/`.
- Treating optional backends or in-process sharding as production guarantees.
- Publishing benchmark thresholds as measured production baselines without
  runtime-backed measurements.

## Verweise

- [README](README.md) · [API](API.md) · [Implementation](IMPLEMENTATION.md)
- [Roadmap](ROADMAP.md) · [Security](SECURITY.md)
- [`VectorIndexManager`](../../include/index/vector_index.h)
- [`MultiVectorSearch`](../../include/index/multi_vector_search.h)
- [`DistributedVectorIndex`](../../include/index/distributed_vector_index.h)
