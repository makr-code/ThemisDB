---
Author: "ThemisDB Team"
Created: "2026-09-09"
Last Updated: "2026-12-26"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Index Module

Module path: `src/index/`. Public declarations are in `include/index/`.
This page describes component boundaries; it is not an API/ABI guarantee.

## Provider / consumer boundary

**Current:** Index managers provide retrieval and mutation operations to query
and transaction consumers; [`VectorIndexManager`](../../include/index/vector_index.h)
consumes `RocksDBWrapper` directly. Manager state, locks and external transaction
publication have distinct lifetimes and error behavior; the vector limitations
below and [ROADMAP.md](ROADMAP.md) govern those paths. The
[`tests/index`](../../tests/index/) sources are evidence of test coverage
intent, not a current execution result.

For secondary-index DDL, `HttpServer` passes the same `SecondaryIndexManager`
to `IndexApiHandler` and `QueryApiHandler`; AQL equality execution can consume
it through `scanKeysEqual()`. When enabled, HTTP MCP attaches the same
`RocksDBWrapper` and the host-owned `SecondaryIndexManager` identity;
`McpServer::attachDatabase()` no longer constructs a local secondary-index
manager. It can still construct its MCP-local graph/query dependencies after
the host attaches the index manager, which is outside the Batch B1 list-read
slice. The HTTP MCP registry retains its existing mutation removals. RPC query
methods are different: they do not
use `QueryEngine` or `SecondaryIndexManager`; see the
[server API contract](../server/API.md#index-ddl-provider-boundary-across-transports).
The source wiring is not a substitute for real-RocksDB cross-route E2E evidence.

Batch B1 makes `IndexListReadOperation` the module-owned MCP `list_indexes`
operation. It consumes the shared `SchemaManager` to enumerate tables and the
same host-owned `SecondaryIndexManager` to read each table's index statistics.
It requires trusted context and exact `READ_SCHEMA`; missing providers/database
and denied grants are terminal typed outcomes. Calls are synchronous. No local
index manager, empty-list fallback, or alternate registration is present.
The explicit registration is contributed before startup. Effective network
availability still remains an open E2E gate and is not inferred from
registration alone.

Batch B7 extends the explicit index-owned MCP boundary to
`vector_index_list`. The network host composes `VectorIndexListReadOperation`
from its exact `ScopedVectorWriterRegistry`, policy, authentication and tenant
identity. `ScopedVectorWriterRegistry::listForTenant()` returns only copies for
the verified tenant; it has no global snapshot method. Explicit filters are
authorized before lookup, and omitted-filter enumeration authorizes every
returned collection before any manager getter is used. The operation compares
the registry binding with the real scoped manager identity and publishes
dimension, metric and count; denied or cross-tenant bindings are never
disclosed. The legacy host vector manager is not a fallback provider.

Batch B8 adds the separate `VectorIndexInventoryOperation`. It is composed only
from the same host-owned registry and the credential provider, with
`ScopedVectorWriterRegistry::inventorySnapshot()` as the sole global source.
Register, successful unregister and clear advance its monotonic generation.
The operation requires the exact `vector:index:inventory` AuthMiddleware
commit-fence capability after MCP's existing administrative network admission
and before registry access. It validates every binding against the exact
manager namespace/object metadata and reports one generation-bound
`complete`/`partial`/`failed` result. Missing or inconsistent manager bindings
are explicit issues in a partial page; a source mutation is a failed
generation-mismatch outcome, never a best-effort list.

Inventory pagination is operation-owned: one opaque in-memory continuation
cursor, one immutable server-bounded page limit, principal/tenant/credential/
generation binding and bounded expiry. No offset is accepted. Audit records
contain scope, principal, source generation and completeness but not enumerated
cross-tenant entries. `vector_index_list` remains tenant-scoped and unchanged.
ANN probing/readiness, secondary-index inference, legacy/global manager
fallback and retrieval fallback are not inventory providers.

**Target:** Expose only explicit domain operations to transport consumers and
retain storage/index ownership without per-operation passthrough wrappers. See
the [cross-module migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Generic IndexManager adapter boundary

The generic `IndexManager` facade is separate from the current transport
providers. HTTP `IndexApiHandler` and the local MCP index-tool handlers call
`SecondaryIndexManager` directly; `HttpServer` unregisters MCP
`create_index`/`drop_index` before network exposure. RPC create/drop instead
persist and remove `_idx_meta:<collection>:<name>` descriptors, and
`get_index_operations` lists those descriptors. The RPC path does not install
or remove a queryable `SecondaryIndexManager` index. `QueryEngine`'s
`IIndexManager` constructor stores the pointer but the inspected query-engine
implementation has no index-operation consumer.

`StorageEngine::createDefaultIndexManager()` returns a no-op implementation:
its create methods can return a successful `Result` containing `nullptr`, and
its drop is a successful no-op. The default query-engine factory stores this
implementation; its constructor rejects production mode. Treat this as a
non-functional default, not evidence that an index was installed.

`IndexManager::createSecondaryIndex()` adapts `ISecondaryIndex` to
`SecondaryIndexManager`. The adapter's `insert()` builds a new entity containing
only the indexed field and sends it through `put()`, which serializes that
entity at the relational key; it can therefore replace other fields on an
existing entity and remove their old index entries. `remove()` calls `erase()`
and removes the entire relational entity, not only one index entry. Lookup and
range-scan failures are logged and returned as empty key lists, so callers
cannot distinguish a failed scan from no matches. The generic interface has no
status-bearing result for those search methods.

The facade accepts range, full-text, geo and sparse create configurations, but
`dropIndex()` selects `dropPartialIndex()` only for partial indexes and uses
regular `dropIndex()` for every other secondary adapter. These findings are
latent facade risks: no production call to `IndexManager::createSecondaryIndex`
was found in the inspected source; the current HTTP and MCP handlers bypass it.
Additional field adapters are keyed as `name##field`, while `dropIndex(name)`
looks up and erases only the unqualified name; a drop through the facade can
therefore leave additional field adapters and their underlying indexes behind.
See the [index roadmap](ROADMAP.md) for type-correct lifecycle and adapter
contract tests.

## Overview

The index module implements index data structures, routing, and lifecycle
operations used by retrieval and query components. Exact behavior, configuration,
and failure semantics are defined by each public header and implementation.

## Main Execution Planes

1. Core indexes
- vector, secondary, spatial, graph, and full-text index structures
- storage integration is provided through the relevant manager interfaces

2. Retrieval and acceleration
- ANN routing over registered backends
- GPU-aware vector paths, quantization, and compression helpers

3. Lifecycle and coordination
- vector reindexing, tier migration, distributed and multi-GPU helpers
- workload replay and adaptive recommendation components

4. Other retrieval structures
- approximate-radius and multi-vector search helpers
- graph analytics and temporal graph components

## Core Contracts

| Area | Source-defined responsibility |
|---|---|
| Index interfaces | Per-header input, result, and error semantics |
| ANN routing | Backend selection and routing metadata in `AnnFrontdoor` |
| Backend selection | Build/runtime-dependent capabilities and configured fallback |
| Lifecycle | Manager-specific reindex, migration, and persistence behavior |

### Secondary-index write boundary

The `WriteBatchWrapper` and `TransactionWrapper` secondary-index paths retain
the final staged value or deletion for each key. Preimage reads and regular,
composite, sparse and partial unique scans therefore use the combined
committed/staged view. A batch or transaction acquires the wrapper's secondary
write lock on its first index mutation and retains it through commit or
rollback. This serializes check-and-stage through commit for direct, caller
batch and MVCC callers sharing the same `RocksDBWrapper`; RocksDB transaction
sentinels remain in place for regular/composite transactions.

A failed secondary-index operation marks the handle unusable: commit is
rejected until rollback/destruction, preventing a partial staged primary/index
update from being committed after an error. That includes batch/transaction
preimage read failures and undecodable preimages, which are errors rather than
cleanup fallback inputs. Regular, composite, sparse and partial unique-prefix
scan failures are also propagated as operation errors and never interpreted as
proof that no conflict exists. This is an in-process manager protocol, not a
fence for raw storage writers or a second wrapper/process opening the same
database.
Callers must still resolve each batch/transaction terminally rather than
retaining it across unrelated work.

### Secondary-index read boundary

Exact-key secondary reads for regular/sparse equality, composite equality and
partial equality translate checked metadata-read failures into a failed
`Status` and an empty result vector. Checked prefix iteration also discards
accumulated keys when RocksDB reports an iterator error. A backend failure is
therefore distinct from a successful scan that has no matches for these exact
lookup paths. Range, anchored-range, geo and full-text read families still
have separate metadata/scoring propagation work tracked in the roadmap.

The ordinary `put(table, entity)` and `erase(table, pk)` overloads still create
a `WriteBatchWrapper` and delegate to these batch overloads. In the current
HTTP source, however, single `EntityApiHandler` PUT/DELETE use
`TransactionManager` and the transaction overloads; they do not use the
ordinary WriteBatch overloads. The transaction path avoids the batch
overload's statusless old-entity read, but remains subject to its own
committed-index scan and unique-sentinel limits described above.
The HTTP multi-operation batch still writes the `rel:` primary record and
index entries without advancing TransactionManager's separate `entity:`
record or OCC version marker; callers must not infer that batch changes are
visible to the transaction version API.
WriteBatch overloads obtain the prior entity through statusless
`RocksDBWrapper::get()`, which maps any non-OK read (including a backend error)
to `nullopt`. A put then skips removal of old index keys when the read fails or
the prior entity cannot be decoded, and may commit new primary/index values
alongside stale entries. An erase treats the same result or a deserialize
failure as an unknown prior entity: its fallback scan removes
regular/composite, range and partial entries, but returns success without
handling sparse, geo, TTL or fulltext entries. The fallback uses void
`scanPrefix()`, which logs and discards checked-scan errors. Thus a failed read
or cleanup scan can be mistaken for absence or successful cleanup before the
primary mutation is committed.
The [index roadmap](ROADMAP.md) and [server roadmap](../server/ROADMAP.md)
still define pending fault-injection, cross-process and ingress evidence.

`putBatch` commits chunks independently and checks each primary key during
that chunk, so later validation errors can follow earlier commits. Index
metadata helpers also use non-unique or default interpretations for some
missing or malformed values, and TTL expiry addition is unchecked. These
are source observations; the roadmap specifies validation, overflow and
partial-progress contracts without claiming they are implemented.

### Secondary-index lifecycle boundary

Regular, composite, sparse and range creation now scan existing relational
entities with checked iterators and stage stale-key cleanup, backfill entries,
metadata and active state in one RocksDB `WriteBatch`; unique builds reject
duplicates found during that scan. The batch is atomic at commit, but creation
does not hold a shared writer fence across scan and publication, so it is not
an isolated generation when entity writes run concurrently. Geo, partial and
full-text creation reject populated tables instead of backfilling.

Drop remains type-dependent. Regular, composite, sparse, geo, partial and
full-text drops remove metadata/state without deleting all index entries;
range cleanup scans legacy and v1 prefixes through void scan APIs, so iterator
errors can be lost before the batch commit. Rebuild APIs return `void`.
Offline rebuild first removes live entries, then performs unchecked scans and
individual unchecked writes; callback abort or storage failure can leave a
partial generation while its active marker remains. Online rebuild writes a
shadow prefix and promotes it in a batch, but the scans and writes are also
unchecked and concurrent mutations are not reconciled before cutover. Its
range path marks the state `rebuilding` before scanning and only restores
`active` at successful promotion. Full-text rebuilds do not rebuild term
frequencies or document lengths.

The HTTP `/index/drop` handler exposes only regular drop by default and range
drop for `type: "range"`; other type values fall through to regular drop rather
than dispatching the manager's composite/sparse/geo/partial/full-text methods.
The HTTP `/index/rebuild` handler calls the void manager API and returns
`success: true` after reading stats, even when the rebuild returned early or
did no work. These are not verified lifecycle outcomes. The gaps and required
recovery evidence are tracked in the [index roadmap](ROADMAP.md); query
consumers must require a complete generation or return an exact fallback/error
as tracked in the [query roadmap](../query/ROADMAP.md).

### Secondary-index result-scan error boundary

Equality, composite/partial equality, range and geo result scans use
`scanPrefixChecked()` and return a failed status with no partial key set when
iteration fails. QueryEngine propagates the equality-scan status; its
missing-index full-scan fallback is selected when the index is unavailable,
not after a checked scan fails. This corrects older documentation that
described these result scans as statusless.

The boundary is not universal. Index-availability metadata and several
statistics reads still use optional/statusless `get()` calls, while unique
prechecks, some rebuild operations and cleanup paths still use void
`scanPrefix()`. Those calls can conflate backend failure with absence or
successful completion and remain in the
[index roadmap](ROADMAP.md). Checked candidate scans also do not make
subsequent statusless entity hydration reads distinguish not-found from a
backend read failure.

### Full-text lifecycle and consumer boundary

`SecondaryIndexManager::createFulltextIndex()` refuses a table that already
contains relational entities instead of backfilling them. On an empty table it
publishes metadata and active state, while `dropFulltextIndex()` removes only
those markers and leaves posting (`ftidx:`), term-frequency (`fttf:`) and
document-length (`ftdlen:`) keys behind. Re-creation clears the posting prefix
but not the scoring keys. This is a source-derived lifecycle limitation, not a
reproduced data-loss result.

The normal entity transaction path stages the relational record and its
full-text postings, term frequencies and document length in the same
RocksDB transaction; updates stage old-posting removal before new postings.
HTTP `POST /search/fulltext` and AQL `FULLTEXT()` consume
`SecondaryIndexManager::scanFulltextWithScores()` directly. They do not route
through `src/search/HybridSearch`. The optional `ProcessModelManager`
integration instead accepts a standalone `InvertedIndex`, whose overlapping
key schema and separate lifecycle/write behavior are not an adapter contract;
the inspected source does not establish that the process index setter is
called by a production host.

For `SecondaryIndexManager`, posting-prefix scans in BM25 search use checked
iteration, but index/configuration checks and per-document TF/document-length
reads use statusless `RocksDBWrapper::get()`. An unavailable read can therefore
be confused with absence or a default score input. Candidate postings and
their union are materialized in memory, every candidate is scored, and the
complete score vector is sorted before `limit` is applied. The current BM25
corpus size and average document length are derived from the union of the
query's posting sets, not all indexed documents. These are source-observed
work/ranking properties, not measured latency or relevance results; the
[search roadmap](../search/ROADMAP.md) owns request-budget acceptance.

The separate `InvertedIndex` uses the same `ftidx:`/`fttf:`/`ftdlen:` key
families, adds `ftrev:` reverse keys, performs per-key writes/deletes without a
transaction, and its search uses the void `scanPrefix()` API. Its status and
thread-safety guarantees therefore differ from the
`SecondaryIndexManager` path. Do not mix both writers for one logical index
until ownership, cleanup and failure contracts are explicitly reconciled.
See the [process architecture](../process/ARCHITECTURE.md) for its optional
consumer.

### Index read error boundary

The public equality, composite, partial, range and geo read paths currently
call storage scans that log iterator errors instead of returning them. Some
APIs can therefore return collected keys with success after an incomplete scan.
The `SecondaryIndexManager` BM25, phrase and fuzzy posting scans use checked
iteration, but its statusless metadata and per-key reads remain ambiguous; the
standalone `InvertedIndex` search still uses unchecked prefix scans. Query and
adapter consumers must not treat any incomplete candidate set as complete. The
checked-scan and error-propagation contract remains open in the
[index](ROADMAP.md) and [query](../query/ROADMAP.md) roadmaps.

### RocksDB and vector-search boundary

`VectorIndexManager` holds a reference to `RocksDBWrapper` rather than routing
through `StorageEngine`. Direct, owned-batch and externally managed transaction
paths have different publication rules; external vector mutations currently
fail closed before staging. See the [index roadmap](ROADMAP.md) for the open
cross-instance and commit-aware publication contract.

In the non-whitelist brute-force path, an empty vector cache triggers a
storage-prefix scan and entity deserialization. The code skips malformed
entries and some decryption failures; a returned result therefore does not
prove that every stored candidate was considered. The search and mutation
paths use the manager's state mutex. Scan cost and lock contention are
workload-dependent risks, not measured regressions. See
[`vector_index.cpp`](vector_index.cpp) and the [storage boundary](../storage/ARCHITECTURE.md).

`POST /vector/search` is not an `AnnFrontdoor` route: `HttpServer` composes the
manager directly through `VectorApiHandler` and passes no whitelist. Current
`searchKnn` selection is therefore manager-local: HNSW when enabled,
otherwise ScaNN/DiskANN when `ann_backend_` is configured, otherwise cache or
storage brute force. A selected HNSW or ANN exception is returned as an error;
it is not automatically retried through another backend. The current KNN
implementation does not dispatch to `advanced_index_`, even when a
FAISS-backed `AdvancedVectorIndex` was initialized, so that configuration is
not evidence that this HTTP query route is using the advanced ANN backend.
Cooperative cancellation/deadline polling is available on this direct route,
but synchronous backend calls and individual storage/deserialization/distance
operations are checkpoint-only. See
[`include/server/vector_api_handler.h`](../../include/server/vector_api_handler.h),
[`src/server/vector_api_handler.cpp`](../server/vector_api_handler.cpp), and
the [server integration boundary](../server/ARCHITECTURE.md#critical-integration-vector-and-rag-http-apis).

`GPUVectorIndex` retains the CPU-side vector store regardless of the active
backend, but runtime delegation is fail-closed by configuration. A Vulkan,
CUDA, or HIP search failure uses that CPU copy only when `allowCPUFallback` is
enabled; otherwise the single or batch operation returns an empty result
without changing the active backend.

The human-approved `INDEX-AUD-GI-01` direct-write graph migration is incremental:
legacy `_sensitive=true` input continues to encrypt `_weight` and `metadata`,
but a successful rewrite stores the canonical `encrypt_fields` list and omits
the obsolete selector. This preserves legacy behavior without silently
rewriting records on read. `INDEX-AUD-GI-02` remains approved, but its
caller-owned transaction overload is fail-closed and currently has no active
migration caller. `INDEX-AUD-GI-03` keeps pre-v2.0 `graph:out` and
`graph:in` parsing active; temporal aggregation now consumes that one parser
path instead of a second aggregate-only key interpretation. Neither mechanism
proves complete inventory migration. The compatibility paths retain a v2.6.0
removal target after makr-code-approved migration evidence is available.

### Graph storage boundary

`GraphIndexManager::boundedBfs` checks all visible incoming entries in the
selected graph against their outgoing counterparts, then checks each examined
outgoing adjacency, its edge document and matching incoming adjacency in one
snapshot. The graph-wide incoming scan consumes the same bounded work budget
as traversal; it may reject queries whose reachable subgraph is small. At depth
zero it does not scan. This detects a missing outgoing entry if its incoming
entry is visible; it cannot detect an edge with both entries missing or prove
ownership. This is limited
to that traversal: graph-index and property-graph delimiter-based keys can
collide, and other readers, PropertyGraph writers and temporal paths remain
unprotected.

PropertyGraph direct and batch edge writes reject empty required edge
identifiers/endpoints and colon-bearing graph, edge, endpoint or optional type
components. `deleteEdge` verifies the stored identity and endpoints and refuses
ambiguous components before enqueuing deletions. Node cascade deletion rejects
colon-bearing caller graph/node IDs and empty or colon-bearing adjacency
suffixes. These guards prevent new or directly addressed ambiguous keys from
being acted on, but they do not prove ownership of single-component legacy
keys, repair existing data, or fence concurrent, raw-storage or old-binary
writers.

PropertyGraph type and typed-outgoing queries retain the complete edge-ID
suffix after the requested prefix, including colons, and read index and
document from one snapshot. A type query errors if a matching ID/type document
lacks endpoints; a typed-outgoing query errors if a matching ID/source
document lacks a target or disagrees with the adjacency value, even if its
type differs from the filter. Iterator failures also return errors; no partial
results are returned. Candidates with a different ID, type or source may be
prefix aliases and are not classified as corruption. This does not establish
ownership, discover missing keys, or prove completeness when keys collide.
The private `graph:v2:` codec is a candidate only, not a reserved namespace,
on-disk version, migration, or recovery protocol. A live cutover requires an
approved, coordinated version/ownership and recovery contract, existing-data
and namespace assessment, and conversion of all direct consumers. Snapshot
consistency does not establish that ambiguous existing data is safe.

As an interim data-preservation guard, GraphIndex edge add (direct, batch and
transaction) rejects colons in the edge ID and endpoints. Delete rejects
colon-containing IDs or stored endpoints and missing/empty endpoints before
enqueuing deletion, including when a caller subsequently commits the batch or
transaction. Before staging, every add overload also reads the committed edge
document and rejects it if it cannot be decoded or verified, has missing or
inconsistent identity/endpoints, contains colon-bearing key components, or
marks either endpoint encrypted. This closes the sequential overwrite of an
ambiguous same-ID legacy document through these manager add paths. The
preflight is not atomic with the later write and does not inspect writes already
staged in a caller-owned batch or transaction. It does not prove ownership,
protect against concurrent, PropertyGraph or raw writers, old binaries, or
pre-existing corruption, and does not make graph traversal complete. Existing
ambiguous records need authoritative recovery, not an inferred repair. Do not
enable graph E2E on this basis.
Cutover must cover direct storage consumers and temporal paths, fence old
binaries, and use validated authoritative data and a crash-safe recovery
protocol; neither a marker ignored by old binaries nor legacy key parsing
provides that protection.

The narrowed Developer DB exception is a **fresh-v2-only mode**, selected
explicitly by host configuration. Its empty-database constructor writes an
ownership marker; marked restarts reject legacy graph keys. In this mode
`GraphIndexManager` uses only `graph:v2:` index-family keys for edge documents
and adjacency, length-prefixed components permit separator-bearing IDs, and
query/HTTP/MCP consumers obtain documents through the manager. There is no
dual-read, fallback or migration. `PropertyGraphManager` refuses construction
on a marked v2 store, and all of its fenced mutation paths reject an active
process-local v2 ownership claim. This also invalidates PropertyGraph objects
constructed before v2 activation. This slice does not close the general production graph
migration, old-binary fencing or cross-instance release gates.

## Failure Semantics

- Check the return type and error metadata of the specific operation; not every
  component uses the same error model.
- CPU fallback is configuration-dependent for `GPUVectorIndex`; it is not a
  module-wide guarantee.
- ANN frontdoor can return degraded or partial results. Consumers must inspect
  result metadata rather than infer success from a route label.

## Canonical implementation entry points

The following files are useful starting points; consult their matching headers
for public contracts:

| Area | Implementation | Public declaration |
|---|---|---|
| ANN routing | `ann_frontdoor.cpp` | `include/index/ann_frontdoor.h` |
| Vector index | `vector_index.cpp` | `include/index/vector_index.h` |
| Index manager | `index_manager.cpp` | `include/index/index_manager.h` |
| Secondary/full-text index | `secondary_index.cpp`, `inverted_index.cpp` | `include/index/secondary_index.h`, `include/index/inverted_index.h` |
| GPU vector index | `gpu_vector_index.cpp` | `include/index/gpu_vector_index.h` |
| Tiered/distributed vector index | `tiered_index_manager.cpp`, `distributed_vector_index.cpp` | Matching headers under `include/index/` |

## Integration and validation references

- [API behavior and known caveats](API.md)
- [Developer integration guide](MODULE_GUIDE.md)
- [Focused test registration](../../tests/index/CMakeLists.txt)
- [Current readiness and open gates](ROADMAP.md)
