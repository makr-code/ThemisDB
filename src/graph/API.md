> Author: ThemisDB Team
> Created: 2026-10-30
> Last Updated: 2026-12-26
> Status: active
> AI_Used: true
> AI_Models: unknown
> AI_Contributor: GitHub Copilot
> Human_Review: false
> Human_Author: ThemisDB Team
> Source level: level1
> SOT domain: api-contract
> Canonical source references: [public graph headers](../../include/graph/), [graph-index interface](../../include/index/graph_index.h), [API contract notes](GRAPH_API_CONTRACTS_PHASE1.md)
> Related issue: #7122
>
> Exact model backend not verifiable from final document text alone.

# Graph C++ API guide

This page is a navigational summary. The declarations in `include/graph/` and `include/index/` are authoritative for exact signatures and types; this is not an HTTP, gRPC, or authentication contract.

## Main public surfaces

| Surface | Header | Purpose and contract notes |
|---|---|---|
| `GraphIndexManager::boundedBfs` | [graph_index.h](../../include/index/graph_index.h) | Graph-scoped outgoing traversal with explicit depth, vertex, edge-examination, cooperative timeout, and optional candidate/content-meter bounds; errors do not return partial results. |
| `GraphIndexManager::boundedShortestPath` | [graph_index.h](../../include/index/graph_index.h) | Direct hop-bounded shortest path in one graph snapshot, with exact node/edge records and typed missing, limit, stop, malformed and storage outcomes. |
| `GraphTraversalOperation` | [graph_traversal_operation.h](../../include/graph/graph_traversal_operation.h) | Typed graph-owned neighbor/path operation over exact host graph, policy and authentication providers. It applies tenant/collection policy and credential fencing before bounded provider execution. |
| `GraphIndexManager::addEdge` / `deleteEdge` | [graph_index.h](../../include/index/graph_index.h) | Authoritative unscoped manager-owned edge document and bidirectional adjacency mutation. Same-ID add validates existing identity and atomically replaces endpoints and `_type`; loaded topology is published only after commit. Delete is idempotent; invalid or legacy-ambiguous identity fails closed. |
| `GraphQueryOptimizer` | [graph_query_optimizer.h](../../include/graph/graph_query_optimizer.h) | Optimizes shortest-path, k-hop, pattern-match, and reachability plans; executes BFS/DFS/Dijkstra and supports streams and incremental BFS. Query constraints include bounds, filters, timeouts, and optional execution hints. |
| `PathConstraints` | [path_constraints.h](../../include/graph/path_constraints.h) | Builds and checks path constraints, including required/forbidden vertices and edges, length, weight, uniqueness, custom predicates, and ontology rules. |
| `ParallelTraversal` | [parallel_traversal.h](../../include/graph/parallel_traversal.h) | Multi-source BFS/DFS; `Config` carries depth/result caps, thread count, timeout, forbidden vertices, and fan-out threshold. |
| `GPUGraphTraversal` | [gpu_traversal.h](../../include/graph/gpu_traversal.h) | Loads graph data into an internal CSR representation and offers BFS/DFS results with an explicit `used_cpu_fallback` and `truncated` indicator. |
| `DistributedGraphManager` | [distributed_graph.h](../../include/graph/distributed_graph.h) | Registers `ShardGraphExecutor`s and exposes shortest path, k-hop neighbors, plan optimization, and shard mapping. |
| `OntologyManager` / `KnowledgeGraphReasoner` | [ontology_manager.h](../../include/graph/ontology_manager.h), [knowledge_graph_reasoner.h](../../include/graph/knowledge_graph_reasoner.h) | Loads/builds ontology concepts and axioms; stores facts/rules and exposes inference/explanation. |
| `RotatEModel` / `KGCompletionEngine` | [rotate_completion.h](../../include/graph/rotate_completion.h) | Trains triple embeddings, scores triples, and ranks head/tail candidates. See [EMBEDDING.md](EMBEDDING.md) for evidence and limitations. |
| `registerMcpGraphNodeReadEndpoint` | [mcp_graph_node_read_endpoint.h](../../include/graph/mcp_graph_node_read_endpoint.h) | Registers the graph-owned `kg_node_properties` MCP contribution with the existing host-owned tenant entity read service. The external schema/JSON contract is preserved, network publication is explicit, and principal/tenant/credential revision come only from `McpServer::currentMcpTrustedContext()`. |
| Tensor graph/dedup | [tensor_fingerprint_graph.h](../../include/graph/tensor_fingerprint_graph.h), [tensor_deduplication_manager.h](../../include/graph/tensor_deduplication_manager.h) | Similarity graph, external persistence hooks, tensor store/retrieve, and snapshot/restore surfaces. |
| Plan rewrite/explain | [graph_query_rewriter.h](../../include/graph/graph_query_rewriter.h), [explain_plan.h](../../include/graph/explain_plan.h) | Rewrites JSON plans and provides plan explanation/inspection surfaces. |

## Result and error behavior

Types vary by interface: for example, optimizer methods return `themis::Result<T>`, while graph-index methods return status/result pairs. Check the declaration being called rather than assuming a single module-wide result wrapper.

`PropertyGraphManager` rejects duplicate entity keys and collisions between
generated index keys within a single node or edge batch before committing it.
This input-local check does **not** detect collisions with existing records,
other batches, other managers, raw writers, or old binaries. The legacy graph
keyspace remains ambiguous; this check is not a V2 cutover, migration, fencing
mechanism, or a graph-integrity guarantee.

The HTTP graph mutation handler delegates to
`GraphIndexManager::addEdgeWithOutcome()` and `deleteEdgeWithOutcome()` outside
canonical replication. In canonical replication it uses the
`TransactionManager` graph overloads that return the same predecessor captured
while the transaction-owned graph writer capability is held. It does not
perform a second generic graph-key write or delete. A successful HTTP response
therefore follows the authoritative RocksDB transaction commit and synchronous
logical-WAL publication; incremental-query notification is emitted afterward
from the exact fenced predecessor returned by either mutation path.
A notification callback failure is logged and exposed as
`incremental_queries_notified: false` on an otherwise successful committed
response; it never converts that committed operation into an HTTP error.
A commit failure reports an error and does not publish the staged in-memory
topology. Caller-owned graph batches remain
unsupported and fail closed rather than becoming a raw-key compatibility path.

PropertyGraph type and typed-outgoing queries use the complete edge-ID suffix
and a single snapshot. Matching ID/type documents with missing endpoints, and
matching ID/source documents with an absent or inconsistent outgoing target,
return an error without partial results. Unattributable prefix aliases may be
skipped; matching fields do not prove ownership or completeness.

For nonzero depth, `GraphIndexManager::boundedBfs()` first scans the selected
graph's persisted incoming adjacency and checks each entry's outgoing
counterpart. It then scans reachable `graph:out:<graph_id>:<from>:<edge_id>`
prefixes and verifies each edge entity against
its index entry and matching incoming entry, and checks RocksDB iterator status.
Missing or mismatched incoming entries fail even when the edge type is filtered
out. Missing or inconsistent outgoing entries visible via incoming entries also
fail, including outside the reachable subgraph. It rejects invalid limits, missing/malformed edge records, iterator failures,
and work-limit exhaustion.
The result is a breadth-first list including the start vertex at depth zero;
an error has no partial result. Both adjacency directions and edge documents are read from the
same RocksDB snapshot; this does not repair ambiguous or colliding keys already
in that snapshot or prove completeness or ownership. In particular, if both
adjacency entries are missing while an edge document remains, neither scan
detects that edge. Its timeout is cooperative between synchronous storage
operations. An optional work
meter can deny an adjacency candidate before examination and account serialized
edge-document bytes before decoding. Incoming preflight and outgoing traversal
both count towards `maxEdges`, the meter and `edgesExamined`; a single edge may
therefore be counted twice, and a large unrelated subgraph may exhaust the
budget. Depth zero does not scan. Meter denial returns an error with no
partial traversal; the callback does not replace graph authorization.
The added meter parameter changes the C++ symbol; binary consumers should
rebuild for the planned v3.0.0 release. See the
[migration guide](../../docs/migration/v2.4-to-v3.0.md).

The frozen graph taxonomy in [graph_error_taxonomy.h](../../include/graph/graph_error_taxonomy.h) categorizes errors as:

- `DENIAL`: input, constraint, or resource precondition prevents the operation.
- `FALLBACK`: an accelerated/distributed route is unavailable; the caller may use the documented fallback.
- `REASONING_CONFLICT`: a constraint or inferred fact conflict needs semantic/operator review.

Important edge cases include untrained RotatE scoring (throws), unknown registered entity/relation IDs (throws), empty embedding access before training (empty vector), empty/invalid ontology input, traversal depth/result truncation, timeouts, and unavailable/failed shards or devices. See [RUNBOOK.md](RUNBOOK.md) for diagnosis.

`KnowledgeGraphReasoner::infer(subject, depth, request, stop_reason)` is the
bounded overload. It polls during fact snapshotting, recursive rule matching,
forward chaining, and result filtering; on an observed stop it returns an empty
chain and reports `Cancelled` or `DeadlineExceeded`. Explain-store publication
polls between entries after forward chaining completes; one synchronous store
operation can overrun a stop, and completed sound derivations may remain
cached. The legacy `infer(subject, depth)` overload remains unbounded.

## Contract ownership and change policy

- Public C++ declarations live in `include/graph/`; graph-index and storage-specific contracts live in their owning modules.
- The graph module does not own HTTP/wire serialization, API authentication/authorization, or canonical graph persistence. The server API handler is [include/server/graph_api_handler.h](../../include/server/graph_api_handler.h); the graph module provides behavior consumed by that layer.
- `GRAPH_API_CONTRACTS_PHASE1.md` is a historical Phase 1 document and is stale relative to present declarations in some areas. Do not copy its signatures or behavioral claims as current API facts; verify against current headers, implementations, and tests.
- For compatibility changes, consult current project versioning/governance requirements and coordinate with API consumers. Do not infer a current freeze policy solely from the historical Phase 1 document.

## Server integration and metrics

The server's [GraphApiHandler](../../include/server/graph_api_handler.h) receives and stores an `AuthMiddleware` dependency. No handler method call to `auth_` appears in [graph_api_handler.cpp](../../src/server/graph_api_handler.cpp), so this wiring does not establish endpoint enforcement or a graph-module authorization policy. Verify effective authentication/authorization at the server/router boundary before exposing graph operations or metrics.

The server routes `GET /api/v1/graph/metrics` and `GET /api/v1/graph/metrics/prometheus`; see [http_server.cpp](../../src/server/http_server.cpp) and [graph_api_handler.cpp](../../src/server/graph_api_handler.cpp). These are server endpoints, not graph-module C++ APIs.

The MCP graph-node read is narrower and explicit:
`registerMcpGraphNodeReadEndpoint()` owns `kg_node_properties` registration and
response mapping. It calls only the host-owned
`TenantEntityOperationService::read()` with a one-MiB result cap. The graph
module does not create that service and does not read raw graph/entity keys or
issue AQL. `McpServer` supplies the trusted principal, tenant and credential
revision after network authentication/currentness admission. Missing provider,
invalid identifier, denial, stale credential, absence, oversized value,
deserialization and storage failures remain distinct outcomes.

`registerMcpGraphTraversalEndpoints()` preserves the external schemas and
successful envelopes of `kg_neighbours` and `kg_shortest_path`.
`GraphTraversalOperation` checks the configured database tenant, exact
tenant/collection policy and credential revision before touching the host-owned
`GraphIndexManager`. It calls `boundedBfs()` / `boundedShortestPath()` with the
requested provider limits and a cooperative work meter. No `toolQuery`, AQL,
QueryEngine construction, fallback or post-result truncation is present.

## Canonical references

[Public graph headers](../../include/graph/) · [Graph index API](../../include/index/graph_index.h) · [Graph architecture](ARCHITECTURE.md) · [Implementation workflow](IMPLEMENTATION.md) · [Trust boundaries](TRUST.md)

## Graph developer pages

[RESEARCH](RESEARCH.md) · [MODELING](MODELING.md) · [EMBEDDING](EMBEDDING.md) · [IMPLEMENTATION](IMPLEMENTATION.md) · [API](API.md) · [MODULE_GUIDE](MODULE_GUIDE.md) · [RUNBOOK](RUNBOOK.md) · [OPERATIONS](OPERATIONS.md) · [TRUST](TRUST.md)
