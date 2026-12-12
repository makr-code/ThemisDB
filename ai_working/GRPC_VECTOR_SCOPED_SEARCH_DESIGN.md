---
Author: "ThemisDB Contributors"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# gRPC Collection-Scoped Vector Search Design

## Status and scope

This is a source-backed design draft, not an approved storage migration or
permission to treat vector RPCs as production-ready. It covers the isolation,
persistence, migration and recovery gates for built-in gRPC `VectorSearch`,
`FilteredVectorSearch`, and dense `HybridSearch`. `VectorSearch` now executes
only through an explicitly configured scoped provider; filtered and dense
hybrid operations remain fail-closed, and all operations retain the lifecycle
gates below.

## Verified current state

- The gRPC service authorizes the verified principal, configured tenant and
  requested collection. `main_server` initializes one scoped manager for each
  configured `vector_index.scoped_collections` entry and injects an exact
  resolver. `VectorSearch` uses that provider only after authorization; no
  mapping falls back to the global provider. A process-level test now verifies
  search through the config-built resolver using a test-seeded vector; it does
  not establish production ingestion into the scoped namespace.
  `FilteredVectorSearch` and dense `HybridSearch` remain `UNIMPLEMENTED`.
- A separate bounded index-core slice is implemented through
  `VectorIndexManager::initScoped()`: it uses length-prefixed `v2:vec:` keys,
  requires matching TVOWN v1, persists a versioned descriptor binding tenant,
  collection, logical index, dimension and metric, and validates that descriptor
  plus one exact-prefix RocksDB snapshot before publishing manager-local cache
  and built-in ANN state. First initialization rejects pre-existing scoped data
  without descriptor evidence. A versioned `:generation` sidecar is created
  atomically with the descriptor at zero and advanced once in the same
  transaction/write batch as each successful scoped mutation. Startup and
  rebuild validate the descriptor, generation and vector records from one
  snapshot; missing, malformed, unsupported, orphaned or old-descriptor-without-
  generation state fails closed. This commit counter is not a content digest,
  entry count, model contract, ANN snapshot, or backup/restore contract. Direct
  execution of `module_index_test_vector_write_validation_focused.exe
  --gtest_brief=1` passed 29 cases and skipped the HNSW-only case in the
  `build-e2e-local` Windows Debug build; the corresponding focused CTest passed
  1/1 on 2026-12-11. The generation change was subsequently verified in the
  Windows Debug HNSW-isolated build: direct execution passed all 31 cases and
  the focused CTest passed 1/1 on 2026-12-11. `main_server` now initializes
  configured scoped managers and injects their exact resolver into gRPC;
  the config-built process-search CTest passes with a test-seeded vector.
  Production host write routing remains unverified.
- `KeySchema::makeVectorKey(object_name, pk)` persists
  `vec:<object_name>:<pk>`. The configured index name is not an authenticated
  tenant or collection, and the primary key is supplied by the writer.
- `IVectorIndex::search` accepts a query, `k` and an evaluator; it has no
  tenant/collection argument. A provider created over `initScoped()` is bound
  to that manager's exact namespace by construction; a provider over the
  global manager remains unscoped. `VectorIndexManager::searchKnnFiltered`
  asks HNSW for an expanded candidate set and filters afterward.
  Post-filtering cannot provide candidate, score or timing noninterference.
- TVOWN v1 records the exact `(tenant_id, collection, logical_pk)` tuple.
  The manager's add/update and batch write guards compare incoming ownership
  with stored or pending ownership for the same key. They reject malformed
  metadata, owner changes, ownership removal and adoption of a previously
  unowned record. This guard is per-manager write validation: it neither
  authenticates the first owner nor coordinates concurrent managers or raw
  storage writers, and an unowned first insert remains possible on the
  unscoped path. The scoped manager separately requires an exact owner tuple
  for its writes and persisted records.
- The filesystem workflow can publish vector entities through an explicitly
  configured sink and host-supplied `VectorWriteContext`. The vector source
  companion row contains `source_file_id` and `content`, not an authoritative
  owner mapping or the complete vector/index generation. The sink's vector and
  source writes are not one transaction. If source-row publication fails after
  vector commit, `writeVectors()` reports partial publication while
  `vectorCount()` and the adapter-local `findByChunkId()` cache reflect the
  committed vector; neither proves source materialization. A focused filesystem
  workflow test now supplies a matching `initScoped()` manager to the sink,
  writes a vector, reopens the manager and verifies scoped retrieval. This
  proves the bounded sink/manager integration, not automatic host routing for
  all connectors.
- The legacy `vec:<object>:<pk>` key does not encode ownership, and the
  `IVectorIndex` interface still accepts an unscoped query. The scoped core
  keeps its own cache and candidate generation namespace-local, but cache/ANN
  state is not a durable content-generation contract. A scoped manager now
  holds an exclusive `RocksDBWrapper` lease that rejects overlapping writes
  through that wrapper, including pre-staged batches/transactions, and another
  manager for the same namespace. Separately, the directory ownership lease
  in `RocksDBWrapper::open()` rejects a second cooperating wrapper opening the
  same database directory, including across processes. The commit counter
  detects manager-observed mutations and rebuild checks it against its
  snapshot; it is not itself a writer fence. Direct access outside the wrapper
  contract, other filesystem aliases, and network/cluster filesystem
  semantics remain uncovered. `RocksDBProcessOwnershipTests` also verifies
  that a local NTFS directory-junction alias to the same database is rejected.
  Unscoped `rebuildFromStorage` and
  `incrementalReindex` reject unverified inputs; scoped `rebuildFromStorage`
  validates only its exact v2 prefix from one snapshot, while scoped
  `incrementalReindex` remains unsupported. Snapshot save/restore still
  requires generation evidence. The unscoped empty-cache fallback now uses the
  canonical `vec:` prefix, but an ad-hoc scan is not a recovery or completeness
  guarantee.
- Existing records without valid, trusted ownership cannot be assigned to a
  collection by parsing their keys or index names. The observed ingestion
  companion row alone cannot prove ownership; such records need an independent
  authoritative mapping or must remain unserved.

## Recommended architecture

1. **Resolve a typed namespace at the host boundary.** After policy
   authorization, resolve the verified `(tenant, collection)` and configured
   logical vector index to an immutable host-owned namespace handle. The
   `main_server` resolver now binds config entries to the verified tenant and
   authorized collection. Do not accept a physical index name, raw scope
   string or owner tuple from the RPC caller as authority.
2. **Make the physical namespace part of identity.** The scoped index core now
   uses a versioned, length-prefixed `v2:vec:` encoding for tenant, collection,
   logical index and primary key; delimiter concatenation and v1 fallback are
   not used. Complete the host/provider and lifecycle integration without
   serving unverified v1 records or adding a dual-read/key-parsing fallback.
3. **Generate candidates inside the namespace.** The scoped core now provides
   manager-local candidate generation for its own namespace, and `VectorSearch`
   resolves the provider before candidate generation. Do not pass security
   scope as an attribute post-filter. Keep attribute filters separate from the
   mandatory namespace scope. A backend without this property is not eligible
   for the RPC.
4. **Route every lifecycle operation through that namespace.** Add, update,
   delete, batch writes, cache publication, ANN publication, rotation,
   compaction, point reads, rebuild, snapshot, backup and restore must use the
   same typed namespace and generation. Generic `IVectorIndex` writes without
   trusted scope must not publish into a scoped generation. Preserve TVOWN as
   an integrity check, not as the isolation mechanism.
5. **Publish complete generations only.** Persist a manifest that binds the
   namespace, key-schema version, generation, vector dimension and metric,
   model/embedding contract, entry count and integrity evidence. Build a new
   generation from a consistent storage snapshot, validate all keys, ownership
   metadata, dimensions and counts, then atomically publish its generation
   pointer. Reopen must verify that manifest and reconstruct or load the exact
   matching ANN state before the namespace becomes queryable. Incomplete,
   ambiguous or mismatched state stays unavailable.
6. **Migrate from authority, never inference.** Inventory legacy records and
   writers first. Rebuild only from a separately verified tenant/collection
   mapping or re-ingest from an authoritative source with explicit host
   context. Keep ownerless, malformed, conflicting or unverified records
   outside the served namespace. Stage and verify the full new generation
   before a one-way cutover; retain no implicit v1 fallback.

## Required acceptance gates

- Same primary key and similar vectors in two authorized collections produce
  disjoint storage keys and candidate populations. Cross-collection inserts,
  deletes, scores, candidate counts and document results cannot affect one
  another.
- Denied requests make zero calls to namespace resolution, vector provider,
  ANN, cache or storage. Authorized requests resolve only the server-derived
  namespace and never accept a caller-selected physical index.
- Add/update/delete, duplicate keys, batch partial failure, concurrent
  writers, raw-writer interference, restart, backup/restore, snapshot load,
  rebuild, generation swap and crash-at-each-publication-boundary are tested.
- Missing, malformed, conflicting, unsupported-version and legacy ownership
  data remain unserved. Migration failure cannot publish a partial generation
  or silently fall back to v1.
- Every supported ANN backend proves namespace-local candidate generation.
  Performance targets must be set from a measured baseline before release;
  no numerical latency or throughput threshold is established by this draft.

## Scoped writer lease — implementation status (2026-12-11)

The scoped vector and descriptor keyspaces are reserved at the
`RocksDBWrapper` mutation boundary. A scoped manager acquires an exclusive
lease for its exact vector prefix and descriptor key before initialization and
holds it until destruction. A second manager for the same namespace is
rejected. Direct puts/deletes, `putBatch`, `WriteBatchWrapper`,
`WriteBatchWithIndexWrapper`, and `TransactionWrapper` reject overlapping
mutations, with commit-time rechecks for writes staged before lease acquisition.
Only the manager-held private capability may write inside its exact namespace.
`close()`, reopen, and checkpoint restore are also refused while a lease is
active to prevent lifecycle operations from bypassing the mutation fence.

The focused regression covers duplicate-manager rejection, raw direct/batch/
indexed-batch/transaction writes, pre-staged writes, manager-owned add/update/
delete and batch operations, and close/reopen refusal. An earlier CTest pass
used a stale executable with no linked GoogleTest cases and is not valid
evidence. The test target now has a fail-on-empty guard and a Windows-specific
main that preserves test registration. In `build-e2e-local`, a fresh target
build followed by direct GoogleTest execution passed 29 cases and skipped one
HNSW-only case; the focused CTest passed 1/1 on 2026-12-11.
The subsequent Windows Debug HNSW-isolated build passed all 31 cases directly,
and its focused CTest passed 1/1 on 2026-12-11.

The vector-key lease itself is wrapper-local and does not authenticate entity
ownership. Separately, `RocksDBWrapper::open()` holds the `.themis-rocksdb.lock`
directory lease; `RocksDBProcessOwnershipTests` verifies that a child process
cannot open the same directory until the holder exits and rejects a local NTFS
directory-junction alias to that directory. This covers cooperating wrappers,
not direct access outside the wrapper contract, other filesystem aliases,
network/cluster filesystem semantics, or source-row transactions.
Backup/restore and migration contracts remain open. `VectorSearch` now has a
host-configured scoped provider path, but it is not production-ready without
authoritative writes and lifecycle evidence; filtered-vector and dense-hybrid
handlers remain `UNIMPLEMENTED`.

## Scoped commit epoch — implementation status (2026-12-11)

The wrapper lease owns and fences `manifest_key + ":generation"` together with
the descriptor and exact vector prefix. Initial descriptor and generation-zero
creation share one manager-owned RocksDB write batch. Direct add/update/delete
advance the epoch atomically in the same transaction as the vector write;
manager-owned add/update/remove batches advance it once per successful batch,
and empty batches remain no-ops.

Startup and rebuild read the descriptor, epoch and vector records from one
RocksDB snapshot. Missing, malformed, unsupported or orphaned epoch state
fails closed. Existing static descriptors without an epoch are not silently
adopted or migrated. Rebuild rejects a snapshot whose epoch differs from the
manager's last committed epoch. After releasing the manager lease, the focused
regression closes and reopens RocksDB, reinitializes the manager from the
persisted epoch, and verifies the recovered index.

Focused tests verify epoch zero; no increment for invalid writes or empty
batches; monotonic increments for direct add/update/delete and manager-owned
batches; close/reopen recovery; malformed/missing epoch rejection; and raw
generic-writer fencing of the sidecar. Test registration fails rather than
passing when its executable contains zero GoogleTest cases.

The epoch remains a commit counter. Its manifest now also persists entry count
and a deterministic SHA-256 content digest; direct and owned-batch mutations
update the generation, count and digest atomically. This closes count/digest
consistency but still does not bind model identity, chunk profile, ANN snapshot
identity or backup/restore. The directory lease prevents a second cooperating
`RocksDBWrapper` from opening the same database directory, but the epoch cannot
detect mutations through access paths outside that wrapper contract. Those
remaining writer boundaries stay separate gates. The configured `VectorSearch`
path remains gated from production, and filtered-vector and dense-hybrid
routes remain `UNIMPLEMENTED`.

## Next bounded gates

The next work requires the decisions below before closing the remaining writer
boundaries or implementing migration. The directory lease and its process test
cover cooperating wrappers using the same database directory; the counter
cannot detect mutations through access paths outside that wrapper contract or
make source-row writes atomic. Path aliases, network/cluster filesystem
semantics, crash-at-every-publication-boundary recovery, migration, and
backup/restore readiness are not established.

The `themis-vector-legacy-assessment` CLI now provides a read-only inventory
of exact `vec:` candidates from the default column family, with deterministic
key/value hashes and unresolved owner-claim classifications. Its focused
Windows Debug CTest passes. It is an assessment aid only: use a closed database
or isolated checkpoint, and do not infer an authoritative owner mapping from
the report.

## Decisions required before implementation

- Identify the authoritative source and owner mapping for every existing
  vector writer and persisted record; decide which records must be re-ingested
  or permanently excluded.
- Decide namespace granularity when one tenant/collection has multiple vector
  indexes, and define the host-owned namespace registry and lifecycle. The
  current `main_server` configuration provides one server-owned tenant and a
  `vector_index.scoped_collections` entry per collection, each naming one
  logical index while sharing the configured dimension and metric. It does not
  support multiple logical indexes per collection; do not reinterpret a
  caller-supplied collection or index as authority.
- Define commit ordering for storage, cache and ANN state, including external
  transactional writes and concurrent manager instances.
- Specify the durable generation/manifest format, crash recovery protocol,
  backup/restore contract and operational behavior while a namespace is
  rebuilding.
- Set measured performance and capacity targets for each supported ANN backend.

## Canonical references

- [API contract](../src/api/API.md) and
  [API architecture](../src/api/ARCHITECTURE.md)
- [API roadmap](../src/api/ROADMAP.md)
- [Index vector-search roadmap](../src/index/ROADMAP.md) and
  [index future enhancements](../src/index/FUTURE_ENHANCEMENTS.md)
- [Vector-search roadmap](../src/vector_search/ROADMAP.md)
- [Ingestion roadmap](../src/ingestion/ROADMAP.md)
- `include/storage/key_schema.h`, `src/storage/key_schema.cpp`,
  `include/index/ann_index.h`, `include/themis/base/interfaces/index_interface.h`,
  `src/index/vector_index.cpp`, `src/index/index_manager.cpp`,
  `src/api/themisdb_grpc_service.cpp`, `src/main_server.cpp`, and
  `src/ingestion/ingestion_sinks.cpp`
