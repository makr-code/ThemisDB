---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-26"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/graph/; src/graph/; tests/graph/CMakeLists.txt; benchmarks/graph/README.md; ROADMAP.md"
source: "include/graph/; src/graph/; tests/graph/CMakeLists.txt; benchmarks/graph/"
source_class: "secondary"
source_weight: 60
---

> Exact model backend not verifiable from final document text alone.

> 2026-11-29 archive-link review: AI_Used: true; AI_Models: unknown;
> AI_Contributor: GitHub Copilot; Human_Review: false.

# Graph — Developer LLM Wiki

This page is an orientation aid, not an API contract, release decision, or
independent test report. Prefer current public headers for signatures,
implementations and focused tests for behavior, and root governance for
project-level status.

## Module shape and boundaries

The graph module groups query planning and rewriting, path constraints,
traversal, explain output, ontology and knowledge-graph reasoning, distributed
execution, GPU-assisted traversal, and tensor-fingerprint graph utilities.
Public declarations are under [`include/graph/`](../../include/graph/);
implementations are under [`src/graph/`](../../src/graph/). The module does not
by itself establish ownership of graph storage or client visualization.

The bounded MCP `kg_node_properties` read is an exception to pure algorithmic
ownership: the graph module explicitly owns the endpoint adapter in
`mcp_graph_node_read_endpoint.h` / `mcp_graph_node_read.cpp`. `HttpServer`
supplies the same host-owned `TenantEntityOperationService` used by
`get_entity`; the endpoint derives identity only from MCP trusted context and
does not create a provider or add a raw/AQL fallback. `kg_neighbours` and
`kg_shortest_path` are separate graph-owned MCP contributions. Their operation
retains the host-owned `GraphIndexManager`, `PolicyEngine`, `AuthMiddleware`
and configured database tenant, calls `boundedBfs()` /
`boundedShortestPath()` directly, and never calls another MCP tool or QueryEngine.

Useful entry points:

- Planning and explanation: [`graph_query_optimizer.h`](../../include/graph/graph_query_optimizer.h),
  [`graph_query_rewriter.h`](../../include/graph/graph_query_rewriter.h),
  [`explain_plan.h`](../../include/graph/explain_plan.h).
- [`GraphIndexManager::boundedBfs`](../../include/index/graph_index.h) supports
  exact parent vertex/edge fields and exact decoded edge records in addition to
  its existing vertex/depth fields. `boundedShortestPath()` directly performs a
  hop-, vertex-, edge-, timeout- and work-meter-bounded search without calling
  an unbounded traversal. It validates exact node documents, preserves edge IDs,
  endpoints and graph scope, and stops immediately on target discovery.
  `Status::boundedTraversalError()` exposes stable typed input, missing endpoint,
  work-limit, deadline, cancellation, malformed-graph and storage-failure
  categories without changing the existing Status fields. Both providers use an
  optional synchronous work meter for adjacency candidates and serialized
  document bytes. Examined adjacency and documents share a RocksDB snapshot.
  For BFS at nonzero depth, a bounded graph-wide
  incoming preflight checks corresponding outgoing entries, even outside the
  reachable subgraph; both scans consume the same candidate budget. Missing or
  inconsistent incoming entries for examined outgoing edges fail even when
  filtered. An edge missing both indices remains undetectable. This does not resolve existing key
  collisions or prove ownership or completeness. Meter denial and execution
  limits return an error without partial traversal; they do not enforce caller
  authorization. Legacy and FreshV2 remain mode-exact with no fallback.
- [`GraphTraversalOperation`](../../include/graph/graph_traversal_operation.h)
  owns authorization and request-aware control for the two traversal tools.
  Requested node and hop ceilings enter the bounded provider directly; denial,
  stale authorization, missing endpoint, cancellation, deadline, malformed
  graph and storage outcomes remain typed, and no post-result truncation,
  transport provider construction or AQL fallback exists.
- GraphIndex's default legacy direct, batch and transaction edge writes reject
  colon-bearing IDs/endpoints, and deletes reject ambiguous or missing endpoints without
  enqueuing their removal. This is a narrow interim guard, not protection from
  other writers, old binaries, pre-existing corruption or a graph E2E cutover.
  Adds also reject overwriting a committed same-ID document when its identity
  or endpoints are missing, ambiguous, marked encrypted, or cannot be verified.
  For a verified existing edge, same-ID add atomically removes its old
  outgoing/incoming keys and replaces the document and adjacency in the
  manager-owned batch. Loaded topology publication occurs only after commit;
  an injected commit failure leaves the prior persisted and cached topology
  unchanged. The HTTP handler uses this typed owner directly and no longer
  performs a second generic graph-key write.   Direct repeated add/delete are
  idempotent. Mutation outcomes return the exact fenced predecessor for
  post-commit incremental-query notification; HTTP mutation plus notification
  is serialized, optimizer registry/re-execution state is synchronized, and a
  notification exception does not turn a committed write into an HTTP error.
  This wrapper-local path does not inspect caller-staged writes or
  fence concurrent/raw writers, other wrappers, old binaries or processes.
- The bounded canonical `graph-v1` path is separate from those legacy direct
  writer constraints. `TransactionManager` can grant GraphIndex a private,
  lazy graph writer capability retained through transaction cleanup. Canonical
  primary graph edge POST/DELETE stages document, outgoing/incoming adjacency,
  CDC and exact outbox coverage atomically; the receiver applies node/edge data,
  adjacency, CDC, exact marker and cursor in one RocksDB transaction. Optional
  complete graph batches are contiguous and all-or-none. Raw graph keys,
  PropertyGraph, graph auto-buffer, ingestion graph sinks and graph node HTTP
  CRUD remain outside the capability and fail closed.
- A separately selected `fresh-v2` GraphIndex mode is limited to an empty
  Developer DB. First activation writes an ownership marker; marked restarts
  reject legacy graph keys. Edge documents and outgoing/incoming adjacency use
  the length-prefixed v2 index-family codec, separator-bearing IDs are safe,
  and graph reads do not fall back to legacy keys. Query/HTTP/MCP edge-document
  consumers use the manager-owned mode-aware reader. PropertyGraph is disabled
  on a marked v2 database, and the wrapper's process-local owner fence
  invalidates PropertyGraph objects constructed before activation. This is
  not a migration or the general production cutover.
- PropertyGraph direct and batch edge writes reject empty required IDs/endpoints
  and colon-bearing graph, edge, endpoint, or type components. Edge deletion
  checks stored identity/endpoints; node cascade rejects separator-bearing
  caller IDs and ambiguous adjacency suffixes. These are narrow guards and do
  not migrate legacy keys or fence concurrent, raw-storage, or old binaries.
- PropertyGraph node deletion checks node and edge identities, both adjacency
  directions, and iterator errors against one RocksDB snapshot before committing
  the cascade. Inconsistent or orphaned scanned adjacency fails without a
  commit. It cannot prove legacy key ownership or exclude concurrent writers;
  callers must prevent concurrent graph mutation during deletion.
- Constraints and execution: [`path_constraints.h`](../../include/graph/path_constraints.h),
  [`parallel_traversal.h`](../../include/graph/parallel_traversal.h),
  [`distributed_graph.h`](../../include/graph/distributed_graph.h),
  [`gpu_traversal.h`](../../include/graph/gpu_traversal.h).
- Semantic paths: [`ontology_manager.h`](../../include/graph/ontology_manager.h),
  [`knowledge_graph_reasoner.h`](../../include/graph/knowledge_graph_reasoner.h),
  [`rotate_completion.h`](../../include/graph/rotate_completion.h).
- Tensor utilities: [`tensor_fingerprint_graph.h`](../../include/graph/tensor_fingerprint_graph.h),
  [`tensor_deduplication_manager.h`](../../include/graph/tensor_deduplication_manager.h).

Use the module [`README.md`](../../src/graph/README.md),
[`ARCHITECTURE.md`](../../src/graph/ARCHITECTURE.md), and
[`API.md`](../../src/graph/API.md) for additional navigation, while resolving
behavior against source and tests.

## Behavior and evidence boundaries

- Planning, constraint validation, traversal, reasoning, and tensor utility
  paths are separate surfaces; a declaration or source file is not proof of
  production readiness or test success.
- HTTP graph routes receive central `data:read`/`data:write` scope checks, but
  the inspected `GraphApiHandler` path has no verified tenant context and uses
  unscoped graph keys; route scopes alone do not prove tenant/resource
  isolation. The server holds `api_handlers_mutex_` throughout graph handler
  calls, so synchronous BFS serializes guarded handler work. This is a
  source-derived contention risk, not a measured latency result; see the
  [graph architecture](../../src/graph/ARCHITECTURE.md) and
  [roadmap](../../src/graph/ROADMAP.md).
- GPU/distributed execution and fallback behavior must be checked in the
  specific implementation and tests. Do not infer universal parity or
  performance from the presence of these interfaces.
- RotatE is implemented in `rotate_completion.cpp`. The acceptance fixture in
  [`test_rotate_completion_acceptance.cpp`](../../tests/graph/test_rotate_completion_acceptance.cpp)
  asserts MRR ≥ 0.10, Hits@10 ≥ 0.40, relative-to-TransE bounds, and top-20
  p99 latency < 50 ms. Those are test thresholds, not captured evaluation
  results. The root [`ROADMAP.md`](../../ROADMAP.md) separately retains higher
  MRR ≥ 0.35 and Hits@10 ≥ 0.55 targets as unverified pending an evaluation
  result; the implemented-test sign-off does not establish those values.
- [`graph_embedding.h`](../../include/graph/graph_embedding.h) declares
  embedding interfaces, but the inspected graph source inventory does not
  contain a provider implementation. Do not treat the declarations as evidence
  that each listed algorithm is implemented.

## Tests and benchmarks

[`tests/graph/CMakeLists.txt`](../../tests/graph/CMakeLists.txt) discovers
`test_*.cpp` files and registers focused targets. For example, the RotatE
acceptance source maps to target
`module_graph_test_rotate_completion_acceptance_focused` and CTest name
`test_rotate_completion_acceptance_GraphFocusedTests`. Configure with
`THEMIS_BUILD_TESTS=ON`; standard presets may disable tests unless explicitly
overridden. Build a target and run its registered CTest by name to keep
validation focused. Test registration is not evidence that a test has run.

Graph benchmarks are gated by `THEMIS_BUILD_BENCHMARKS` and the benchmark
dependency; consult the current
[`benchmarks/graph/README.md`](../../benchmarks/graph/README.md) and
[`CMakeLists.txt`](../../benchmarks/graph/CMakeLists.txt) for registration and
commands. A benchmark source, configured target, or threshold does not prove a
run or representative-hardware result.

## Version roadmap proposal

The module roadmap now contains a research-backed proposal separating compatible v2.5.0 hardening
from strategic v3.0.0 evaluation:
[`src/graph/ROADMAP.md`](../../src/graph/ROADMAP.md#proposed-release-roadmap-v250-and-v300-issue-7424).
These waves are not release commitments or evidence of completed work. In particular, the
four-shard throughput and distributed betweenness criteria remain proposed acceptance targets;
benchmark outputs, representative hardware, and a v3.0.0 release commitment were not verified.
Use the module roadmap and root `ROADMAP.md` for current status; do not infer performance from
registered test/benchmark targets or research sources.

## Historical evidence

The previously linked standalone `gap_scanner_verified_graph.json` was not
found at the archived path on 2026-11-29. A section bearing that name exists
in the [compacted archive](../../docs/ARCHIVED/ai-working-history/compact/GAP_CLOSURE.md);
it is not a verified replacement for the missing standalone file. The
[Hybrid Retrieval Rollout Plan](../../docs/ARCHIVED/ai-working-history/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md)
is also historical, not current readiness evidence. The raw
`gap_scan_results_verified_L0.5_enhanced.json` was not found in the worktree or
archive; the related archived verifier report is a different artifact and is
not a replacement for that JSON. Do not reconstruct missing evidence from
summary text.

## Source priority

For code behavior, prefer the implementation and focused test for the exact
path, then public headers and module API/architecture documents, then this
summary. Root `ROADMAP.md` and active governance remain authoritative for
project status. The wiki is secondary context and must not silently resolve
conflicting source claims.
