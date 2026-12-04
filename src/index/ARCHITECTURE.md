---
Author: "ThemisDB Team"
Created: "2026-09-09"
Last Updated: "2026-12-04"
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

**Target:** Expose only explicit domain operations to transport consumers and
retain storage/index ownership without per-operation passthrough wrappers. See
the [cross-module migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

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

The `WriteBatchWrapper` overloads read old entities and scan unique indexes
from the database rather than from earlier operations staged in that batch.
An atomic batch commit therefore does not establish read-your-writes,
per-operation rollback or uniqueness across concurrent writers. In
particular, the HTTP multi-operation batch caller can continue after an index
error even when that operation already staged mutations. The transaction
overload reads its old entity through the transaction, but checks uniqueness by
scanning the database; regular/composite sentinel locks do not make that scan
include staged entries. Sparse and partial unique paths do not acquire those
sentinels.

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
These are source-derived risks, not reproduced violations;
the [index roadmap](ROADMAP.md) and [server roadmap](../server/ROADMAP.md)
define the pending real-RocksDB and ingress evidence.

`putBatch` commits chunks independently and checks each primary key during
that chunk, so later validation errors can follow earlier commits. Index
metadata helpers also use non-unique or default interpretations for some
missing or malformed values, and TTL expiry addition is unchecked. These
are source observations; the roadmap specifies validation, overflow and
partial-progress contracts without claiming they are implemented.

### Secondary-index lifecycle boundary

Regular, composite, sparse and partial creation publishes metadata without
backfilling existing entities; their drop operations remove metadata but leave
entries. Index consumers can therefore see an incomplete or stale generation.
Offline rebuild deletes live entries and writes replacements individually,
while online rebuild promotes a shadow batch without reconciling concurrent
writes. Cancellation and storage failures do not provide a complete outcome
contract. Range creation and online promotion use batches, but unchecked scans
or state writes and concurrent mutations limit what atomic publication proves.
The [index roadmap](ROADMAP.md) defines the missing lifecycle and recovery
contracts; the [query roadmap](../query/ROADMAP.md) covers consumer fallback.

### Index read error boundary

The public equality, composite, partial, range, geo and fulltext read paths
currently call storage scans that log iterator errors instead of returning
them. Some APIs can therefore return collected keys with success after an
incomplete scan. Query and adapter consumers must not treat that result as a
complete candidate set. The checked-scan and error-propagation contract remains
open in the [index](ROADMAP.md) and [query](../query/ROADMAP.md) roadmaps.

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
