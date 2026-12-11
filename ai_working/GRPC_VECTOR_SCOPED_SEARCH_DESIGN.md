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
permission to enable vector RPCs. It covers the isolation, persistence,
migration and recovery gates for built-in gRPC `VectorSearch`,
`FilteredVectorSearch`, and dense `HybridSearch`. Until the gates below are
implemented and verified, those operations remain fail-closed.

## Verified current state

- The gRPC service authorizes the verified principal, configured tenant and
  requested collection, but vector and dense-hybrid handlers return
  `UNIMPLEMENTED` before calling the configured provider. `main_server` may
  inject one `VectorIndexAdapter` over its configured `VectorIndexManager`.
- A separate bounded index-core slice is implemented through
  `VectorIndexManager::initScoped()`: it uses length-prefixed `v2:vec:` keys,
  requires matching TVOWN v1, and validates one exact-prefix RocksDB snapshot
  before publishing manager-local cache and built-in ANN state. The focused
  Windows Debug CTest passed 1/1, including scope isolation, reopen, corrupted
  ownership and unsupported encoded-representation rejection. HNSW-enabled
  runtime coverage remains open because `hnswlib` was unavailable in that
  build. This core is not wired to the gRPC provider.
- `KeySchema::makeVectorKey(object_name, pk)` persists
  `vec:<object_name>:<pk>`. The configured index name is not an authenticated
  tenant or collection, and the primary key is supplied by the writer.
- `IVectorIndex::search` accepts a query, `k` and an evaluator; it has no
  tenant/collection scope. Its adapter searches the manager's global index.
  `VectorIndexManager::searchKnnFiltered` asks HNSW for an expanded global
  candidate set and filters afterward. Post-filtering cannot provide candidate,
  score or timing noninterference.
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
  source writes are not one transaction. Other connectors are not covered by
  this bounded path.
- The legacy `vec:<object>:<pk>` key does not encode ownership, and the
  `IVectorIndex` interface still accepts an unscoped query. The scoped core
  keeps its own cache and candidate generation namespace-local, but cache/ANN
  state is not a durable generation contract and raw/other-manager writers are
  not fenced. Unscoped `rebuildFromStorage` and `incrementalReindex` reject
  unverified inputs; scoped `rebuildFromStorage` validates only its exact v2
  prefix from one snapshot, while scoped `incrementalReindex` remains
  unsupported. Snapshot save/restore still requires generation evidence. The
  unscoped empty-cache fallback now uses the canonical `vec:` prefix, but an
  ad-hoc scan is not a recovery or completeness guarantee.
- Existing records without valid, trusted ownership cannot be assigned to a
  collection by parsing their keys or index names. The observed ingestion
  companion row alone cannot prove ownership; such records need an independent
  authoritative mapping or must remain unserved.

## Recommended architecture

1. **Resolve a typed namespace at the host boundary.** After policy
   authorization, resolve the verified `(tenant, collection)` and configured
   logical vector index to an immutable host-owned namespace handle. Do not
   accept a physical index name, raw scope string or owner tuple from the RPC
   caller as authority.
2. **Make the physical namespace part of identity.** The scoped index core now
   uses a versioned, length-prefixed `v2:vec:` encoding for tenant, collection,
   logical index and primary key; delimiter concatenation and v1 fallback are
   not used. Complete the host/provider and lifecycle integration without
   serving unverified v1 records or adding a dual-read/key-parsing fallback.
3. **Generate candidates inside the namespace.** The scoped core now provides
   manager-local candidate generation for its own namespace. The gRPC path
   still needs a host-owned resolver that selects the verified namespace
   before candidate generation; do not pass it as an attribute post-filter.
   Keep attribute filters separate from the mandatory security scope. A
   backend without this property is not eligible for the RPC.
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

## Decisions required before implementation

- Identify the authoritative source and owner mapping for every existing
  vector writer and persisted record; decide which records must be re-ingested
  or permanently excluded.
- Decide namespace granularity when one tenant/collection has multiple vector
  indexes, and define the host-owned namespace registry and lifecycle.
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
