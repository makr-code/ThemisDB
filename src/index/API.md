---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-15"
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
  - "src/index/detail/vector_write_validation.h"
  - "include/index/vector_auto_buffer.h"
  - "src/index/vector_auto_buffer.cpp"
  - "tests/index/test_vector_write_validation.cpp"
  - "include/index/gpu_vector_index.h"
  - "include/index/index_manager.h"
  - "include/index/index_manifest_v1.h"
  - "include/index/index_error_codes.h"
  - "include/index/secondary_index.h"
  - "include/index/inverted_index.h"
  - "src/index/secondary_index.cpp"
  - "src/index/inverted_index.cpp"
  - "tests/index/test_secondary_index_generation.cpp"
  - "tests/index/test_secondary_index_staged_writes.cpp"
  - "tests/index/test_ann_frontdoor.cpp"
  - "include/index/property_graph.h"
  - "src/index/property_graph.cpp"
  - "tests/graph/test_property_graph_batch_key_guard.cpp"
Related: "Issue #7125; DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# Index API reference

`PropertyGraphManager::deleteNode()` validates node, edge and reciprocal
adjacency records using one storage snapshot before committing its cascade.
It rejects inconsistent scanned records, but callers must exclude concurrent
graph writers; legacy key ownership is not established by this check.

PropertyGraph edge writes reject empty required edge identifiers/endpoints and
the `:` key separator in graph ID, edge ID, endpoints or optional type. The
batch form rolls back if any record is invalid. `deleteEdge()` validates the
stored edge identity and key components before enqueuing deletion, while
`deleteNode()` rejects ambiguous caller graph/node components. These are
fail-closed guards against creating or acting on ambiguous keys; they do not
repair legacy records or fence concurrent, raw-storage or old-binary writers.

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
metric. Main operations include direct and manager-owned entity add/update/remove
plus external WriteBatch and transaction overloads that currently reject
mutations, `searchKnn()`, radius and filtered searches,
incremental reindex, storage rebuild, explicit save/load, statistics, and
shutdown. Check the returned `Status` (or status/statistics pair); do not
assume an error leaves a newly requested state available.
If cache publication fails after a direct or owned-batch write, the manager
rejects further cache-dependent operations; `getVectorCount()` throws. Storage
may already be committed, or a write may remain staged in an encrypted buffer
or an owned batch. The manager's external WriteBatch and MVCC add/update/delete
overloads now return an error before staging because their wrappers have no
commit-aware cache publication contract; the supplied batch/transaction and
manager remain unchanged. `write_staged` is false for these rejected calls.
This fail-closed boundary does not fence raw storage writers or other managers.
The direct overloads remain supported.
Direct, rotated and non-empty owned batch adds/updates require the vector
field name `embedding`; other names are rejected before mutation, including
when encryption or quantization is enabled. Empty owned batches remain no-ops.
`VectorAutoBuffer` rejects custom field adds/updates before enqueue in every
compression mode. If configuration changes to a custom field while writes are
queued, flush retains them until a supported configuration is restored; removes
remain independent of the field. This guard does not repair previously stored
custom-field records or establish complete search visibility after restart.
Unscoped empty-cache full-scan KNN uses the canonical `vec:<object>:` storage
prefix. Scoped managers do not use an ad-hoc storage scan for query candidates.
Radius-count estimation reports a count or sampling failure instead of
returning an empty estimate.
HTTP batch insert uses a manager-owned batch instead of external staging.
For unscoped managers, `rebuildFromStorage()` and `incrementalReindex()`
currently return an error without modifying the index: the legacy stored key
format cannot prove namespace ownership or a coordinated generation.

`initScoped(identity, objectName, ...)` is a separate, manager-bound API for
tenant/collection isolation. It encodes `tenant_id`, `collection`, the separate
logical index name, and logical PK as length-prefixed components in a
versioned `v2:vec:` physical key. This top-level prefix is disjoint from legacy
`vec:<object>:<pk>` keys. Delimiter bytes therefore do not create
aliases, and v1 `vec:<object>:<pk>` records are never read as fallback.
Scoped direct and manager-owned batch writes require strict TVOWN v1 metadata
whose tenant, collection and logical PK match the configured identity and
entity. A separate versioned namespace descriptor binds the tenant, collection,
logical index, dimension and metric. First initialization creates it only when
the exact scoped data prefix is empty; existing records without a descriptor
are rejected. Startup and `rebuildFromStorage()` validate the descriptor and
scan the exact v2 prefix from one RocksDB snapshot, checking all keys, entities,
owner tuples, dimensions and finite vector values before publishing cache/HNSW
state. A failed scan leaves the manager unavailable rather than exposing
partial candidates.
Point reads and deletes use the same physical namespace; deletes also validate
the stored owner record. The cache and built-in HNSW are manager-local, so
candidate generation begins within that one namespace. This API rejects
encrypted storage, alternative ANN backends, and snapshot save/restore because
the descriptor is not a content-generation or backup/restore contract. Scoped
`incrementalReindex()` remains unsupported. Scoped rebuild does not coordinate
concurrent raw writers or other managers; exclude them during recovery and
mutation. A scoped manager cannot modify global vector/HNSW encryption
settings. It accepts only plaintext `embedding` records; persisted encrypted,
SQ8, or lossless-compression representation fields are rejected even if a
plaintext embedding is also present. This API does not change `IVectorIndex`,
gRPC vector search, or dense hybrid search; those RPC handlers remain
`UNIMPLEMENTED`.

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

After successful GPU initialization, the same flag governs runtime search
failures: single and batch operations return empty results when fallback is
disabled, and otherwise search the retained CPU-side vector store.
Representative-device parity remains pending in the
[module roadmap](ROADMAP.md).

Direct graph edge rewrites approved under `INDEX-AUD-GI-01` accept the legacy
`_sensitive=true` selector and preserve its `_weight`/`metadata` encryption
semantics. The persisted rewritten entity instead uses `encrypt_fields` and no
longer contains `_sensitive`. Reads do not perform this migration. The
`INDEX-AUD-GI-02` caller-owned transaction overload remains fail-closed. Under
`INDEX-AUD-GI-03`, pre-v2.0 adjacency keys remain accepted by the graph parsers;
aggregate reads use that same path. Full storage migration and removal are
still pending v2.6.0 inventory evidence; approval by makr-code does not itself
claim that existing records have been converted.

## `IndexManager`

Declared in [`index_manager.h`](../../include/index/index_manager.h). The
facade injects optional evaluator/storage dependencies and wires concrete
managers when RocksDB is set. It exposes create/get/drop/list/type,
capability/statistics, and tenant-scoped variants for secondary, vector, and
graph indexes. Index creation can fail when backing storage has not been
initialized. Tenant-prefixed logical names are isolation namespaces, not
authentication or authorization.

This facade is not the common transport DDL provider in the current host
composition. HTTP index handlers and the MCP tool handlers call
`SecondaryIndexManager` directly; `HttpServer` removes MCP `create_index` and
`drop_index` from the network registry. RPC `create_index`/`drop_index` only
write/delete `_idx_meta:` descriptors, which its index-operations listing reads
back. These RPC descriptors are not installed secondary indexes. The adapter
semantics and remaining facade gaps are documented in
[`ARCHITECTURE.md`](ARCHITECTURE.md#generic-indexmanager-adapter-boundary).

## Full-text index lifecycle and search

`SecondaryIndexManager::createFulltextIndex()` in
[`secondary_index.h`](../../include/index/secondary_index.h) currently rejects
a table with existing relational entities; it does not backfill them.
`dropFulltextIndex()` removes its metadata and active-state markers, not its
posting, term-frequency or document-length keys. The regular transactional
entity-write path stages those full-text entries with the relational record,
but the separately injected [`InvertedIndex`](../../include/index/inverted_index.h)
uses direct per-key writes and a reverse-token key. These implementations share
key families but do not share lifecycle or atomicity guarantees.

`scanFulltextWithScores()` requires every query token and returns BM25-ranked
primary keys. The request-aware overload polls cancellation/deadline state
between work units; synchronous RocksDB reads and sorting remain
non-interruptible. Its posting scans are checked, but metadata and
term-frequency/document-length reads use the statusless `get()` API. The result
limit is applied after candidate materialization, scoring and full sorting, so
it does not bound candidate work or peak memory. Current scoring derives corpus
size and average document length from the query-token candidate union rather
than global index statistics; do not treat it as corpus-wide BM25 calibration.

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

Secondary-index handles observe read-your-writes: a later operation reads the
final staged entity and index key state instead of only the committed database.
Regular, composite, sparse and partial unique checks include both committed and
staged entries, including staged deletes. The first index mutation acquires a
`RocksDBWrapper`-level secondary-write lock held until commit/rollback, so direct
and caller-owned batch/transaction writes through that wrapper serialize their
unique check-and-stage window. A failed secondary-index operation makes the
handle non-committable, including validation, index staging, preimage read and
corrupt-preimage failures; callers must roll it back (or destroy it). A commit
attempt made after such an error returns `false`. This in-process protocol does
not authorize the operation and does not fence raw storage writes or a separate
wrapper/process. Checked regular, composite, sparse and partial unique-prefix
scan errors reject the write instead of treating an incomplete scan as absence.

### Secondary-index exact-key reads

`scanKeysEqual()`, `scanKeysEqualComposite()` and `scanKeysEqualPartial()` return
a failed `Status` with an empty key vector when their index metadata cannot be
read or prefix iteration fails. An empty vector with a successful `Status`
means that the scan completed and found no matches. The API currently carries
the storage diagnostic in `Status::message`; it does not expose a structured
storage error code.

This fail-closed result applies to regular/sparse equality, composite equality
and partial equality. Range, anchored-range, geo and full-text result
propagation are not covered by this guarantee and remain tracked in the index
roadmap.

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

## Secondary-index create and drop lifecycle

Regular, composite, range and sparse `create*Index()` paths scan existing
relational entities with checked iterators and stage old-key cleanup, backfill
entries, metadata and active state in one RocksDB `WriteBatch`. Unique builds
also check for duplicate values before publication. This makes the batch commit
atomic at RocksDB's write boundary, not an isolated build: the scan-to-commit
interval has no shared writer fence, so concurrent entity mutations can race
with the backfill.

Geo, partial and full-text creation currently reject a table that already has
relational entities instead of backfilling it. Drop cleanup is also
type-dependent: regular, composite, sparse, geo, partial and full-text drops
remove metadata/state without deleting all index entries. Range drop scans
legacy and v1 prefixes into a write batch, but uses void scans whose iterator
errors are not fully surfaced. Rebuild APIs return `void`: offline rebuild
deletes live entries and writes replacements individually, so callback abort
can leave a partial index advertised as active; online rebuild stages shadow
entries and promotes them in a batch but does not reconcile concurrent writes
or report scan/write/commit failures. Full-text rebuilds do not recreate the
TF/document-length data used for scoring.

Create/drop are synchronous; creation and online cutover can retain O(N)
entries in a write batch, unique builds additionally keep an O(N) value set,
and offline rebuild collects live keys before issuing individual deletes.
These APIs expose no common cancellation or memory-budget contract. These are
implementation constraints, not lifecycle guarantees for callers; see the
[index roadmap](ROADMAP.md).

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

## Spatial-index statistics

`SpatialIndexManager::getStats()` counts entries and Morton buckets from the
bucket-list keys. Per-primary-key sidecar records are storage mirrors and are
excluded from both counts, so each bucket-list entry contributes once to
`entry_count`. This does not deduplicate duplicate records within a bucket.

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
