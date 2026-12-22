---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-20
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: ThemisDB documentation orchestration specialist, GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Source level: level1
SOT domain: architecture-governance
Canonical source references:
  - ../../include/graph/
  - ../../src/graph/
  - ../../include/index/graph_index.h
Related milestone: DOC-WEEKLY-2026-44
AI_Model_Note: Exact model backend not verifiable from final document text alone.
---

# Architecture - Graph Module

<!-- Historical source-structure validation: 2026-09-09; see the status notice above. -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · MODULE_GAPS.md -->

> **Status notice:** The 2026-06 scanner report below is historical and not current audit
> evidence. Dependencies and integration statements further down are summaries; verify ownership
> and exact contracts in current headers/source. See [`API.md`](API.md) for the current boundary
> summary.

## Historical L0 Verification Report (2026-06-25; not current audit evidence)

> The following values and conclusions reproduce an older scanner summary; they were not
> independently revalidated during this documentation update and do not establish readiness.

**Reported risk level: INFO — 0 verified gaps; scanner classified findings as defensive patterns**

| Dimension | Finding | Impact |
|-----------|---------|--------|
| **Completeness** | 9 initial detections; 8 GUARDED_STUB + 1 FALSE_POSITIVE (reported) | Historical scanner conclusion; not revalidated |
| **Severity** | All downgraded from CRITICAL/HIGH → INFO (reported) | Historical scanner conclusion; not revalidated |
| **Release Status** | Marked production-ready by the snapshot | Not a current release decision |

**Pattern Examples:**
- `explain_plan::toDot()` (line 68): Empty plan → empty DOT output (correct semantics)
- `ontology_manager::parseString()` (line 73): Parse error → empty string (documented behavior)
- `rotate_completion::entityEmbedding()` (line 95): Untrained model → empty vector (defensive guard)

**Analysis recorded by the snapshot**: Findings were described as defensive patterns. This
analysis was not rechecked against current code. The archived summary is retained in
[`GAP_CLOSURE.md`](../../docs/ARCHIVED/ai-working-history/compact/GAP_CLOSURE.md);
the standalone JSON is not present at the previously referenced path, and neither artifact is
current audit evidence.

---

## Kontext

The graph module contains planning, traversal, constraints, and advanced
graph-processing components. Their resource bounds are operation-specific.

## Komponenten

1. Planning and optimization plane
- cost-based query planning and algorithm selection
- rewrite and explain-plan generation surfaces

2. Traversal and execution plane
- BFS/DFS/shortest-path style execution and parallel traversal
- distributed and GPU-assisted traversal routes with fallback controls

3. Semantic and reasoning plane
- ontology-aware constraints and knowledge-graph reasoning behavior
- refresh and watermark flows for evolving graph states

4. Tensor graph utility plane
- tensor-fingerprint graph similarity operations
- deduplication/persistence support for tensor graph data

## Schnittstellen

### Provider / consumer boundary

**Provides:** [`GraphQueryOptimizer`](../../include/graph/graph_query_optimizer.h)
provides graph planning and execution operations. The
[`GraphApiHandler`](../server/graph_api_handler.cpp) constructs an optimizer
only when its graph index is present; its construction alone does not
establish that every graph operation is published or authorized.

**Consumes:** The optimizer borrows a `GraphIndexManager` reference, so the
index must outlive it. The handler retains the index as a shared dependency;
other components and optional GPU/distributed paths have separate contracts.
Thread safety, cancellation and tenant/resource enforcement must be assessed
per path, not inferred from this relationship. [Graph tests](../../tests/graph/)
are source evidence only.

**Target:** Make host ownership, concurrent teardown and trusted ingress
authorization explicit in the [roadmap](ROADMAP.md), retaining direct typed
composition rather than a wrapper per graph method.

The [HTTP route registry](../../include/server/route_auth_policy.inc) requires
`data:read` for traversal and `data:write` for edge mutations; the
[`HttpServer` gate](../server/http_server.cpp) enforces these scopes before
dispatch. These operation scopes do not provide tenant/resource isolation:
`GraphApiHandler` receives no verified principal or tenant context, and the
graph key encoding is unscoped. The dispatcher also holds the shared
`api_handlers_mutex_` while each graph handler runs. A long traversal therefore
serializes graph HTTP operations and other guarded handler calls; this is a
source-derived contention risk, not measured latency evidence.

### Edge mutation to traversal boundary

The following describes the inspected worktree, not a proposed common graph
schema or a runtime test result. The index and property-graph managers borrow
their `RocksDBWrapper`; it must remain open and outlive their calls. The HTTP
host constructs `GraphApiHandler` with shared storage and index dependencies
and dispatches edge and traversal routes under its handler mutex
([`http_server.cpp`](../server/http_server.cpp)). That mutex does not fence
other manager instances or external writers. It is held for the complete
handler call, so concurrent graph requests do not execute in parallel through
this dispatch path. The optimizer borrows the index.

| Provider and contract | Consumer and actual outcome |
|---|---|
| [`GraphIndexManager`](../index/graph_index.cpp) accepts a `BaseEntity` with nonempty `id`, `_from`, `_to`; its manager-owned batch stores `edge:<id>`, `graph:out:<from>:<id> -> <to>`, and `graph:in:<to>:<id> -> <from>`. `_graph` is an optional document/topology attribute, **not** a persisted key scope. Components containing `:` are rejected on this write path. | HTTP create/delete delegates the complete document and adjacency mutation to this manager; it performs no redundant generic graph-key write. A same-ID create validates any existing identity, deletes its old outgoing/incoming keys, and commits the replacement document and new keys in one batch. The manager returns the exact fenced predecessor with the commit result, and the handler reports success/notifies incremental queries only after that commit. |
| [`PropertyGraphManager`](../index/property_graph.cpp) instead stores `edge:<graph>:<id>`, `graph:out:<graph>:<from>:<id>`, `graph:in:<graph>:<to>:<id>`, and optionally `type:<graph>:<type>:<id>`. This graph-scoped encoding and the unscoped encoding share prefixes but are not interchangeable; separator guards do not establish ownership of old data. | `GraphIndexManager::boundedBfs` reads the property-graph form. The opt-in asset-impact registration binds a trusted graph/type and holds shared dependencies; no production registration caller was found in the inspected `src` and `include` tree. It is not evidence that HTTP traversal uses this bounded path ([`asset_impact_analysis_tool.h`](../../include/llm/asset_impact_analysis_tool.h)). |
| Direct manager mutations acquire a wrapper-local graph-writer guard and commit document and adjacency in one RocksDB batch. Generic graph writes and generic batches remain rejected. `GraphIndexManager` may grant its transaction overloads a private capability that acquires the same graph mutex lazily and retains it through transaction commit/rollback; those overloads use graph-private staging methods and invalidate a loaded topology cache rather than publishing speculative state. Raw DB access and other wrappers/processes are outside that guard. | `ScheduledGraphEdgeRefreshEngine::applyBatch` remains rejected because it supplies a generic batch. Canonical `TransactionManager::addEdge/putNode/deleteEdge/deleteNode` use the manager capability and additionally stage exact `graph-v1` outbox coverage. A transaction with a missing/mismatched graph outbox rolls back on canonical commit. PropertyGraph and ingestion paths that have no canonical transaction/outbox dependency remain unsupported under canonical mode. See [`transaction_manager.cpp`](../transaction/transaction_manager.cpp). |
| Same-ID `GraphIndexManager` add validates the existing unscoped identity and stages removal of its old adjacency before writing the new document and adjacency. If loaded, cached topology is replaced under the topology lock only after a successful RocksDB batch commit; failed commit leaves the prior cache unchanged. Repeated same-identity add removes the prior cache entry before insertion, so it is idempotent. | Same-ID endpoint or `_type` replacement is complete for the unscoped `GraphIndexManager` encoding. PropertyGraph remains a separate encoding and is not a compatibility or migration fallback. Wrapper-local serialization does not fence raw handles, another wrapper, or an external process. |

`boundedBfs` uses one snapshot, checks incoming entries graph-wide before
reachable outgoing entries at nonzero depth, and validates edge document and
reverse adjacency; failures and meter denials return no partial result. The
incoming preflight consumes the same edge budget, including unrelated
components, and timeout checks are cooperative between synchronous reads.
An edge missing both indices remains undetectable. In contrast, HTTP
`handleTraverse` uses unscoped `bfs` with a depth cap of 50 but no explicit
vertex, edge, byte or time budget; unloaded fallback scans all outgoing keys
for each expanded vertex. The optimizer uses `outNeighbors` and its own
constraints, not `boundedBfs`; its timeout is checked at traversal levels,
not inside a neighbor scan. Their separate failure and partial-result
contracts must not be conflated. See [`graph_index.cpp`](../index/graph_index.cpp)
and [`graph_query_optimizer.cpp`](graph_query_optimizer.cpp).

**Proposed work:** [GR-EDGE-01 through GR-EDGE-04](ROADMAP.md#edge-mutation-and-traversal-contract)
coordinate these consumer outcomes with the existing
[index graph-storage integrity work](../index/ROADMAP.md), including migration,
fencing and authoritative recovery; they do not declare a new schema or
grant tenant authorization.

| Contract | Behavior |
|---|---|
| planning contract | Plan and constraint APIs; determinism and failure behavior depend on the selected operation. |
| traversal contract | Local, parallel and distributed surfaces have separate limits and failure contracts. |
| semantic contract | Ontology/reasoning and explainability APIs must be invoked explicitly by a caller. |
| tensor utility contract | Fingerprint and deduplication APIs; verify persistence and concurrency per path. |

## Datenfluss

1. `main_server.cpp` creates `GraphIndexManager` over the shared
   `RocksDBWrapper`; `HttpServer` injects the storage and manager into
   `GraphApiHandler`. `GraphQueryOptimizer` borrows the same index.
2. Outside canonical replication, HTTP edge creation/deletion uses the
   manager-owned graph batch. Under canonical replication it uses
   `TransactionManager`, which stages graph data/index, CDC and exact
   `graph-v1` outbox state together, commits once, and synchronously publishes
   the logical WAL before returning. Transactional graph-index overloads
   return the exact predecessor captured while the graph-writer capability is
   held. After commit and WAL publication, the HTTP handler uses that
   predecessor to emit the same incremental-query change set as the
   manager-owned noncanonical path. Callback failure remains a logged
   `incremental_queries_notified: false` result, never a committed-write error.
3. HTTP traversal is centrally gated by `data:read`, then calls the unscoped
   `GraphIndexManager::bfs` with a handler depth cap of 50. It does not call
   `boundedBfs`: when cached topology is unavailable, the fallback scans the
   full `graph:out:` prefix for each expanded vertex, without explicit vertex,
   edge, byte or time budgets.
4. `boundedBfs` is a separate API with snapshot, integrity and work-meter
   checks. Those guarantees do not transfer to the HTTP traversal route.

## Sequenz (kritischer Ablauf)

The HTTP traversal sequence shows the actual handler path; the API-level
`boundedBfs` contract is not part of this dispatch.

```mermaid
sequenceDiagram
    actor Client
    participant HTTP as HttpServer
    participant Policy as Route policy
    participant Handler as GraphApiHandler
    participant Index as GraphIndexManager
    participant DB as RocksDBWrapper
    Client->>HTTP: POST /graph/traverse
    HTTP->>Policy: requireRegisteredAccess(data:read)
    Policy-->>HTTP: allow
    HTTP->>Handler: handleTraverse (api_handlers_mutex_ held)
    Handler->>Index: bfs(start_vertex, max_depth)
    alt cached topology available
        Index->>Index: traverse cached adjacency
    else fallback scan
        loop each expanded vertex
            Index->>DB: scanPrefix("graph:out:")
        end
    end
    Index-->>Handler: status and visited vertices
    Handler-->>HTTP: JSON response
    HTTP-->>Client: traversal result
```

**Kurzinterpretation:** Route-Scope-Prüfung precedes dispatch, but the
handler mutex spans the synchronous BFS. If cached topology is unavailable,
the HTTP path performs a full outgoing-key scan per expanded vertex; the
separate `boundedBfs` limits do not apply.

## Fehlerpfade und Resilienz

- Failure reporting and fallback depend on the concrete graph operation and
  selected backend; a historical taxonomy or a header does not prove that
  every caller enforces it.
- Bounds, GPU/distributed fallback parity and concurrency remain subject to
  the [roadmap](ROADMAP.md); do not infer module-wide deterministic recovery.

## Sourcecode Verification (Module: graph/architecture)

> The dated verification notes in this section record an earlier review. They are not a current
> source audit or proof of the listed integration guarantees.

- Verified files:
  - src/graph/graph_query_optimizer.cpp
  - src/graph/path_constraints.cpp
  - src/graph/parallel_traversal.cpp
  - src/graph/distributed_graph.cpp
  - src/graph/gpu_traversal.cpp
  - src/graph/graph_query_rewriter.cpp
  - src/graph/explain_plan.cpp
  - src/graph/knowledge_graph_reasoner.cpp
  - src/graph/tensor_fingerprint_graph.cpp
- Verified architecture claims:
  - explicit planning/traversal/semantic/tensor planes
  - deterministic failure and fallback behavior boundaries
  - module-local ownership of graph orchestration surfaces
- Note:
  - Wave B tracking issue: `https://github.com/makr-code/ThemisDB/issues/5039`
  - dependent Wave A issue: `https://github.com/makr-code/ThemisDB/issues/5038`
  - follow-on Wave C issue: `https://github.com/makr-code/ThemisDB/issues/5040`

## Module Dependencies

> The tables below are an older integration inventory. They are not a complete or current
> dependency graph; validate an edge against the named interface and its current owner.

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| storage | `include/storage/` | Persists and retrieves graph vertices, edges, and property data |
| index | `include/index/` (spatial_index.h and related) | Spatial and attribute indexing for efficient graph traversal lookups |
| query | `include/query/` (graph_functions, path-query planning) | Receives path-query plans; exposes graph sub-expression cost estimates |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| server | `server/graph_api_handler.h` | Exposes traversal, shortest-path, and ontology query APIs over HTTP/wire |
| query | `include/graph/` (graph_functions) | Query planner issues graph sub-queries and receives plan/cost estimates |
| llm | `include/graph/knowledge_graph_reasoner.h` | LLM reasoning layer uses graph ontology paths for context grounding |
| rag | `include/graph/` | RAG module uses graph retrieval for graph-RAG context assembly |

## Integration Points

### Critical Integration: Storage Graph Persistence
**Files:** `src/graph/graph_query_optimizer.cpp`, `src/graph/distributed_graph.cpp` ↔ `storage/`
**Contract:** All vertex/edge persistence and reads go through storage interfaces; graph module does not own raw block or WAL surfaces.
**Thread Safety:** Do not infer read transactions or global mutation serialization
from this historical inventory. The paths above have different snapshot and
wrapper-local fencing behavior; raw and external writers require separate analysis.

### Critical Integration: Query Graph Functions
**Files:** `src/graph/graph_query_rewriter.cpp` ↔ `query/graph_functions`
**Contract:** Query engine calls graph sub-expression resolvers; graph module returns typed result sets compatible with the query columnar row format.
**Thread Safety:** Plan objects are immutable after handoff; graph executor owns its traversal state independently.

### Critical Integration: LLM Knowledge Graph Reasoner
**Files:** `src/graph/knowledge_graph_reasoner.cpp` ↔ `llm/`
**Contract:** LLM requests ontology path expansions; graph module returns ranked entity / relation lists; callers must not mutate returned lists.
**Thread Safety:** Reasoner caches under an internal read-write lock; concurrent reads proceed in parallel.

## Nicht-Ziele

- This source review does not establish tenant isolation, cross-process graph
  write fencing, runtime correctness, benchmark performance, or release
  readiness.
- The HTTP traversal route is not evidence that the separate bounded,
  distributed, or GPU traversal contracts are active or equivalent.
- The graph module does not own HTTP transport or the underlying RocksDB
  recovery/WAL contract.

## Verweise

- [Graph API](API.md)
- [Graph roadmap](ROADMAP.md)
- [Graph index implementation](../index/graph_index.cpp)
- [Property graph implementation](../index/property_graph.cpp)
- [HTTP graph handler](../server/graph_api_handler.cpp)
- [HTTP route authorization registry](../../include/server/route_auth_policy.inc)
- [RocksDB wrapper](../storage/rocksdb_wrapper.cpp)
- [Focused graph tests](../../tests/graph/)
