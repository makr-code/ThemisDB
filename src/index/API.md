---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-11-29"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: level1
SOT_Domain: api-contract
Canonical_Sources:
  - "include/index/ann_frontdoor.h"
  - "src/index/ann_frontdoor.cpp"
  - "include/index/vector_index.h"
  - "include/index/gpu_vector_index.h"
  - "include/index/index_manager.h"
  - "include/index/index_manifest_v1.h"
  - "include/index/index_error_codes.h"
  - "include/index/secondary_index.h"
  - "src/index/secondary_index.cpp"
  - "tests/index/test_ann_frontdoor.cpp"
Related: "Issue #7125; DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# Index API reference

## Purpose and reader

This page is for developers calling public interfaces declared under
`include/index/`. It summarizes the currently declared module contracts.
Declarations and implementation take precedence over a generic `IIndex`
summary or a stale contract narrative when they disagree.

## `AnnFrontdoor`

Declared in [`ann_frontdoor.h`](../../include/index/ann_frontdoor.h).

- `registerBackend(scope_id, backend, kind)` installs a non-null `IAnnIndex`;
  null is rejected with `std::invalid_argument`. Registration and scope
  registration must complete before concurrent queries.
- `registerVectorIndexManager()` requires a non-null pointer. A null tiered
  manager is allowed and disables tier routing.
- `planStrategy()`, `planRetrieval()`, and `explainStrategy()` expose the
  planned route; planning is not a guarantee of implementation availability
  or target recall/latency.
- `search(query_vector, dim, k, context)` rejects a null pointer or `dim == 0`
  with `std::invalid_argument`. `k <= 0` selects `Config::default_k`; if that
  is still invalid, search returns an empty result carrying configuration
  error fields. Results include route/fallback metadata and distributed shard
  counts.
- Search caps the result count at `k` and removes negative and NaN distances.
  Consumers must still check errors/degradation and partial-result metadata.
  Positive infinity is not filtered by the current validation code.

The declared strategies are HNSW, ScaNN, DiskANN, distributed, and flat brute
force; scope kinds include Generic, Adapter, Package, ShardSummary, Document,
Chunk, and Entity. Config defaults are source-defined in the header and are
not deployment SLAs.

## `VectorIndexManager`

Declared in [`vector_index.h`](../../include/index/vector_index.h). It
initializes an entity namespace with a dimension and `L2`, `COSINE`, or `DOT`
metric. Main operations include entity add/update/remove (direct, write-batch,
or transaction overloads), `searchKnn()`, radius and filtered searches,
incremental reindex, storage rebuild, explicit save/load, statistics, and
shutdown. Check the returned `Status` (or status/statistics pair); do not
assume an error leaves a newly requested state available.

The exact distance/result semantics, preconditions, overloads, and defaults
are declared in the header. Search filter forms differ: whitelist IDs,
post-filter attributes, secondary-index prefilters, and evaluator-aware
methods are not interchangeable. Evaluator-aware behavior is restricted by
the header's JSON-context contract; unsupported evaluator types can fall back
to the unfiltered search path. Do not use a search filter as an authorization
boundary.

`searchWithRotation(..., RequestContext, StopReason*)` is the bounded RoPE
variant. It checks stop state before and after positional rotation, then passes
the context to KNN and discards results when stopped. Rotation and synchronous
ANN backend calls are checkpoint-only; cooperative cache/storage scans poll.
The legacy overload remains unbounded.

## `GPUVectorIndex`

Declared in [`gpu_vector_index.h`](../../include/index/gpu_vector_index.h).
`initialize(dimension)` fails for a non-positive dimension. Requested backend
availability is build/runtime dependent. `Config::allowCPUFallback=true`
allows CPU failover on backend failure; `false` fails closed when the requested
backend cannot initialize. Operation methods return booleans or result
vectors, so callers should distinguish empty/no-result outcomes from
successful retrieval via available lifecycle/status information. The
configuration and statistics include active backend and memory/oversubscription
observations.

CPU fallback tests do not establish numerical parity on GPU hardware.
Representative-device parity remains pending in the
[module roadmap](ROADMAP.md).

## `IndexManager`

Declared in [`index_manager.h`](../../include/index/index_manager.h). The
facade injects optional evaluator/storage dependencies and wires concrete
managers when RocksDB is set. It exposes create/get/drop/list/type,
capability/statistics, and tenant-scoped variants for secondary, vector, and
graph indexes. Index creation can fail when backing storage has not been
initialized. Tenant-prefixed logical names are isolation namespaces, not
authentication or authorization.

## `SecondaryIndexManager` transaction writes

The caller-owned MVCC transaction overloads of `put()` and `erase()` return a
failed `Status` when reading the existing entity, decoding it, or staging an
entity/index mutation fails. These failures are not swallowed as success.
Because an error can occur after earlier writes were staged in the transaction,
the caller must roll back and must not commit that transaction.

The caller-owned write-batch and transaction `put()`/`erase()` overloads reject
handles belonging to a different `RocksDBWrapper` object before staging any
mutation. This rejection leaves existing handle contents untouched; it does not
roll them back. Other failures may occur after staging, so callers must roll back.
The wrapper must outlive the manager and its handles and must not be moved while
they are in use. Object identity is not a database-generation or ownership proof.

### Secondary-index metadata cache

Each `RocksDBWrapper` owns its metadata cache; index managers and the schema
manager using that wrapper share invalidations. Close clears the cache, move
transfers it, and destruction releases it. Managers hold a reference to their
wrapper and must be recreated after moving it. Close, move and destruction
must be serialized with index operations.

The former `SecondaryIndexMetadataCache::instance()` API was removed; callers
must use `db.secondaryIndexMetadataCache()` and rebuild against the changed
wrapper layout. Statistics and TTL settings are now per wrapper. An invalidation
prevents an older metadata scan from repopulating the cache, but does not stop
an already-running write using old metadata. Callers must externally serialize
index create/drop operations with writes and transactions using that schema.
For transactional writes, a valid cached snapshot with no index definitions
skips index-entry maintenance after the relational entity is staged. Cache
misses and snapshots containing any supported index type retain the ordinary
maintenance path; the existing schema serialization requirement is unchanged.

## Manifest and error interfaces

[`IndexManifestV1`](../../include/index/index_manifest_v1.h) offers JSON
serialization/parsing, history rotation, previous-version lookup, and a
rollback-availability predicate. It is explicitly not thread-safe. It does
not itself persist into RocksDB or execute rollback. See
[`index_manifest_v1.cpp`](index_manifest_v1.cpp) for the actual serialization.

[`index_error_codes.h`](../../include/index/index_error_codes.h) defines
backend, rebuild, and distribution error categories. Use a structured error
when the calling interface returns one; do not map a partial result to full
success without checking its metadata.

## Secondary range-index caveat

`SecondaryIndexManager::createRangeIndex()` writes a v1 range-index metadata
marker, atomically removes legacy/v1 range entries for that table and column,
and backfills existing relational records into the versioned range key space.
The range codec is separate from `encodeKeyComponent()` and supports exact
decimal/exponent classification plus numeric-before-text ordering. Values
outside the supported typed numeric contract remain text values.

Direct `SecondaryIndexManager::scanKeysRange()` recognizes v1 metadata and
uses the exact relational-scan comparator for v1 ranges while the key format
is migration-hardened. It retains a read-only legacy prefix fallback for
existing indexes that have not yet been recreated or migrated. Range-index
maintenance uses the v1 key builder for subsequent puts and deletes. Dropping
the index removes both legacy and v1 key prefixes atomically.

The v1 lifecycle state is persisted as `ridxstate:<table>:<column>` with
`active`, `rebuilding`, or `invalid` values. `rebuilding` and `invalid` states
make range scans unavailable until rebuild completion or explicit repair.

`QueryEngine` range predicates and `ORDER BY` still use exact collection scan
paths while direct range-index compatibility and migration hardening are
validated; this prevents unsafe legacy key ordering from changing query
results. The remaining migration and storage-backed validation work is tracked
in the [index roadmap](ROADMAP.md).

## Contract validation and canonical references

Focused contract tests: [`test_ann_frontdoor.cpp`](../../tests/index/test_ann_frontdoor.cpp),
[`test_index_manager_di.cpp`](../../tests/index/test_index_manager_di.cpp),
[`test_index_manifest_v1.cpp`](../../tests/index/test_index_manifest_v1.cpp),
and [`test_gpu_vector_index_llm_paths_focused.cpp`](../../tests/index/test_gpu_vector_index_llm_paths_focused.cpp).
Their CTest registrations are in
[`tests/index/CMakeLists.txt`](../../tests/index/CMakeLists.txt).
The generic [`INDEX_CONTRACT.md`](../../include/index/INDEX_CONTRACT.md)
contains descriptions that do not all match current header fields; verify
claims against the declarations and implementation linked above before relying
on it as a contract.
