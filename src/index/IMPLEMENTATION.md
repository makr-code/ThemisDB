---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-11-27"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: level1
SOT_Domain: module-behavior
Canonical_Sources:
  - "include/index/index_manager.h"
  - "src/index/index_manager.cpp"
  - "include/index/vector_index.h"
  - "src/index/vector_index.cpp"
  - "include/index/ann_index.h"
  - "src/index/ann_index.cpp"
  - "include/index/index_manifest_v1.h"
  - "src/index/index_manifest_v1.cpp"
  - "tests/index/test_index_manager_di.cpp"
  - "tests/index/test_index_manifest_v1.cpp"
Related: "Issue #7125; DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# Index implementation guide

## Purpose and reader

This guide is for developers implementing index behavior or integrating the
index manager with storage, evaluators, retrieval, and lifecycle code. It
describes current ownership and call contracts visible in source; it is not a
prescription to add behavior to an unrelated storage or embedding subsystem.

## Component boundaries

- `IndexManager` is a dependency-injected facade. It owns registry/adapters and
  delegates vector, secondary, and graph work to concrete managers. The
  evaluator and storage are optional constructor inputs; `setRocksDB()` wires
  the backing managers. Creating index instances before storage is wired can
  return `ERR_INDEX_NOT_INITIALIZED`, as tested by
  [`test_index_manager_di.cpp`](../../tests/index/test_index_manager_di.cpp).
- `VectorIndexManager` persists entity vectors using the RocksDB wrapper and
  `KeySchema::makeVectorKey`, with optional HNSW state/cache and a search
  fallback path. Its behavior depends on compile-time support and configured
  backends.
- `AnnFrontdoor` is an ANN routing/execution boundary over registered
  `IAnnIndex` backends and optional vector/tier managers. Registration is
  setup-time work and must finish before concurrent searches.
- `IndexManifestV1` converts manifest data to/from JSON strings. The class
  itself is not a RocksDB persistence adapter and does not provide
  synchronization.

## Vector lifecycle and invariants

1. Apply `setAdvancedIndexConfig()` before `init()` when an advanced config is
   required. The implementation rejects enabling it after initialization;
   unsupported feature builds may return an error.
2. Initialize the namespace with a positive dimension and an explicit metric.
3. Add/update/remove entity vectors through direct operations or their
   `WriteBatchWrapper`/`TransactionWrapper` overloads when the caller owns a
   transaction boundary. Check every returned `Status`.
4. For the legacy unscoped API, `incrementalReindex()` and
   `rebuildFromStorage()` return an error without changing the index because
   legacy keys cannot establish namespace ownership or a coordinated
   generation. A manager initialized with `initScoped()` is the bounded
   exception: it takes one RocksDB snapshot, scans only the exact v2 key
   prefix, validates every record and TVOWN tuple, then atomically replaces
   its manager-local cache and built-in HNSW state. A failed scan leaves the
   manager unavailable.
5. Scoped `saveIndex()` and `loadIndex()` use the generation- and contract-bound
   JSON format `scoped-ann-snapshot.json`. Its immutable target directory must
   not already exist. The payload binds scope, logical index, metric/dimension,
   HNSW or brute-force backend, ANN parameters, the complete generation
   contract, generation, manifest count/digest and one storage hash per PK.
   It contains no ANN binary and no authoritative vectors. Load requires an
   initialized manager, validates all snapshot and current RocksDB fields, and
   rebuilds cache/HNSW only from authoritative storage. Any failure leaves the
   manager state unchanged. Unscoped HNSW `saveIndex()` and `loadIndex()` remain
   unavailable, and unscoped HNSW initialization rejects unverified artifacts.
   In non-HNSW RocksDB builds the unscoped plaintext
   fallback supports uncompressed `embedding` fields, with no active advanced
   backend or enabled/invalid vector or HNSW encryption configuration.
   The snapshot includes vectors and storage digests. Loading verifies all
   entries against the current RocksDB contents before replacing state and can
   initialize an empty manager. Mismatches and old fallback metadata without
   vector data are rejected. Exclude concurrent direct writes by other managers
   during save/load. Snapshot replacement is not a power-loss durability or
   backup guarantee. Auto-save is not a substitute for validating storage.

`initScoped(VectorNamespaceIdentity, logical_index_name, ...)` keeps tenant,
collection, logical index name, and logical PK as separately length-prefixed
physical key components. It never reads legacy `vec:` records. Scoped writes
require exact TVOWN v1 ownership and plaintext embedding data; encrypted,
SQ8, and lossless-compression representation fields are rejected even when a
plaintext embedding is also present. Encrypted persistence and alternative ANN
backends remain rejected. Scoped snapshot save/load is limited to this
storage-authoritative JSON recovery slice; it does not provide ANN binary
restoration or a standalone backup. The manager-local cache/HNSW keeps candidate
generation namespace-bounded, but does not fence other managers or raw storage
writers. Scoped managers cannot mutate global vector/HNSW encryption settings.
This slice does not enable gRPC VectorSearch, FilteredVectorSearch, or dense
HybridSearch; they remain `UNIMPLEMENTED`.

For KNN and radius search, a supplied empty allowlist matches nothing;
`nullptr` means unrestricted. HNSW candidate growth replaces earlier partial
results when a later search supplies enough candidates, avoiding duplicates.
The non-HNSW radius path keeps the nearest `max_results` among available
candidates, with bounded result memory when the limit is nonzero. HNSW radius
search remains approximate, and cache/restore completeness limitations still
apply to all paths.
Non-HNSW allowlist KNN and radius searches decode encrypted, SQ8, lossless
and plaintext stored vectors on cache miss without filling the cache. A missing
key is skipped; a storage or decoding failure returns an error without partial
results. These point reads are not a multi-key snapshot; raw storage writers
and other managers remain outside this manager's cache-coordination contract.

The API details and defaults are in
[`vector_index.h`](../../include/index/vector_index.h); the implementation is
in [`vector_index.cpp`](vector_index.cpp). Vector operations can fail for
uninitialized managers, missing/wrongly typed vector fields, dimension
mismatch, persistence errors, or backend errors. On failure, callers must not
publish success or assume the in-memory and persisted states are equivalent.
When vector encryption is enabled, owned `addBatch()` encrypts each selected
vector before committing the batch and returns an error if encryption fails.
Owned `updateBatch()` uses the same encryption and commits storage before
publishing cache and backend changes. Owned `removeBatch()` also commits before
changing cache or HNSW. All three first commit any pending direct encrypted
writes; a later owned-batch failure does not undo that earlier commit. Neither
update nor removal provides
transactional backend publication: reported HNSW/ANN publication errors occur
after storage commit and retry is not guaranteed safe; the generic ANN interface
has no generic deletion or guaranteed replacement operation. Owned `addBatch()` and
`updateBatch()` publish to ScaNN after the storage commit for L2 only; batches
using other ANN backends or metrics fail before their batch is committed.
Owned adds retain the validated vectors before commit for publication, increasing
batch peak memory but avoiding a second entity extraction after commit.
If ANN batch publication fails after commit, that manager rejects searches,
statistics, point reads and snapshot saves; the committed storage is not rolled
back. This is not a recovery or cross-manager fencing mechanism. ScaNN direct
encrypted writes commit before ANN publication. ScaNN direct and owned batch
deletions update the backend and require a verified mapping for stored keys;
other alternative ANN deletions and externally managed ANN writes are rejected
before staging or committing. ScaNN's own `add()` replaces an existing label,
including moving it to the nearest trained leaf and refreshing its PQ code;
each insertion scans existing labels, and this does not make manager-level
storage and ANN updates transactional. ScaNN refuses to save an untrained or
mixed buffered/trained index instead of overwriting a snapshot without its
buffered vectors. A failed lazy training reports an error and retains its
buffered vectors. A rebuild replaces the previous index only after successful
training; non-finite inputs and numerical overflow during training are rejected.
Loading validates the native binary layout, lengths and finite
values before replacing state; loaded vectors are searched without PQ codes.
Neither loading nor these checks establish a matching storage generation or
model identity. Manager configuration rejects zero leaf counts, zero PQ
subspaces and PQ bit counts outside 1–8. Successful saves remain non-atomic
and are not bound to a storage generation. ScaNN manager initialization rejects
existing matching storage and unbound snapshot artifacts instead of loading or
starting with incomplete labels. All backends reject storage rebuild and
incremental reindex. Prefix ambiguity can reject
other namespaces, and these checks do not fence other managers or raw writers.
Manager shutdown reports an alternative ANN save failure;
successful saving still does not establish a generation-consistent snapshot.
Non-ANN external write-batch and transaction adds
and updates encrypt the selected vector field when enabled, but mutate cache
before commit or rollback. Writers reject malformed or unreadable vector
encryption configuration before mutation; concurrent configuration changes
across transactions or managers are not synchronized.
Cosine distance is independent of whether stored vectors are encrypted:
searches and distance statistics use `1 - cosine` on the vector values.
SQ8 writes replace the selected vector field with the quantized payload while
preserving unrelated fields. Binary payloads are decoded by `BaseEntity`.
SQ8 rejects nonzero vectors whose maximum magnitude is below 127 times the
smallest positive normal float; this prevents invalid scales when
flush-to-zero is enabled. Zero vectors remain supported, and maximum finite
float inputs are quantized with a scale that does not overflow during decoding.
On a cache miss, a point lookup can decode encrypted, SQ8 or plaintext stored
vectors; invalid payloads are logged and rejected. A point lookup does not
populate the index cache or establish cache completeness or key ownership.
An HNSW publication failure invalidates this manager's backend; later searches
and statistics return errors, while point lookup logs the error and returns
no vector. External batch/transaction staging also invalidates HNSW even
after rollback because the caller owns the commit boundary. Other managers and
raw writers remain outside this protection.

`VectorAutoBuffer` flushes adjacent operations of the same type in enqueue
order. It retires each batch reported successful before attempting the next;
if a batch fails, it and the subsequent operations remain queued. Enqueue
success does not confirm a storage commit or ANN visibility, and the index
batch paths' existing failure-reporting and cache limitations still apply.
`flushWithStatus()` reports failure separately from the successful-prefix count;
the count alone cannot establish ANN consistency.
Size-triggered flush failures return an error: the submitted operation is
retained for retry and might already have committed. A background flush can
retry it; callers must not submit it again.
The estimated queued-byte limit applies to add, update and remove; other entity
fields and allocator overhead are excluded from the estimate. An oversized
operation or failed capacity flush is reported before the new operation is
enqueued. Earlier operations in a failed capacity flush may have committed.
The background worker is joined before the final flush and destruction;
shutdown can therefore wait indefinitely on a blocked index operation. Start
and stop are serialized. Configuration reads return copies, and changing the
flush interval wakes the worker; changing `async_flush` takes effect on the
next start. The `getConfig()` return-type and class-layout changes require
dependent C++ components to be rebuilt. The index must outlive the buffer,
and destruction must not race with public operations.

## Routing and concurrent access

`AnnFrontdoor::search()` requires a non-null query pointer and positive
dimension. A non-positive `k` uses `Config::default_k`; an invalid resulting
`k` is returned as an empty result with configuration-error metadata. Backend
registration methods mutate internal maps and are not safe to race with search:
complete setup before concurrent readers. Search result metadata communicates
the route, fallback, correlation/policy identifiers, and distributed shard
outcomes; downstream code must inspect `partial_results` and not mistake a
degraded result for a complete one.

The frontdoor currently validates result count and filters NaN/negative
distances. It does not verify candidate completeness or reject positive
infinity. Its brute-force helper is currently a stub returning an empty list;
do not implement a caller expectation from the route label alone. See
[`ann_frontdoor.cpp`](ann_frontdoor.cpp) and
[`ann_frontdoor.h`](../../include/index/ann_frontdoor.h).

## Index manager and tenant namespace

The facade provides create/get/drop/list/type/capability/statistics methods for
secondary, vector, and graph interfaces. Tenant-aware overloads construct
logical index names using `tenant:<id>:<name>` and reject empty components,
components longer than 512 bytes, `:` and NUL. The prefix is a namespace
mechanism, not an authorization decision; the calling service must authorize
the tenant and index operation independently.

## Manifest behavior

Manifest serialization is minified JSON; parse failures are logged and
re-thrown. `add_version_history()` mutates the vector and timestamp and is not
thread-safe. The C++ structs and JSON schema currently differ; no schema
validator is called by these methods. See
[`index_manifest_v1.cpp`](index_manifest_v1.cpp) and
[`EMBEDDING.md`](EMBEDDING.md) before changing version metadata.

## Validation path

Start with focused tests:

- ANN route/result behavior:
  [`test_ann_frontdoor.cpp`](../../tests/index/test_ann_frontdoor.cpp)
- ScaNN label replacement and leaf reassignment:
  [`test_scann_upsert.cpp`](../../tests/index/test_scann_upsert.cpp)
- Post-commit allocation failures for ScaNN publication (GNU/Linux static core):
  [`test_scann_publication_fault.cpp`](../../tests/index/test_scann_publication_fault.cpp)
- Manager dependency wiring and adapters:
  [`test_index_manager_di.cpp`](../../tests/index/test_index_manager_di.cpp)
- Manifest serialization/history behavior:
  [`test_index_manifest_v1.cpp`](../../tests/index/test_index_manifest_v1.cpp)
- GPU fallback boundaries:
  [`test_gpu_vector_index_llm_paths_focused.cpp`](../../tests/index/test_gpu_vector_index_llm_paths_focused.cpp)

The test names and targets are registered in
[`tests/index/CMakeLists.txt`](../../tests/index/CMakeLists.txt). Hardware-only
GPU parity remains an open validation gate; stub and CPU tests do not close it.
