---
Author: "ThemisDB Contributors"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "draft"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "./BATCH_B11_MCP_GRAPH_TRAVERSAL_PLAN.md"
  - "../src/graph/ROADMAP.md"
  - "../src/index/ROADMAP.md"
  - "../include/index/graph_index.h"
---

Exact model backend not verifiable from final document text alone.

# Batch B12: bounded graph traversal provider

## Acceptance criteria

- Extend `GraphIndexManager::boundedBfs` so a result exposes exact traversed
  parent/edge records in addition to the existing node/depth values.
- Add a direct `boundedShortestPath` provider that executes under the same
  snapshot, work-meter, timeout, max-hop, vertex and edge limits.
- Preserve exact edge IDs, from/to IDs and graph scope from decoded edge
  documents. Missing reverse adjacency, malformed documents and iterator
  failures remain explicit errors.
- Stop shortest-path work as soon as the target is found. Zero-hop validates
  the exact start/target node and returns a zero-edge path.
- Missing start and target nodes have typed status categories, not ambiguous
  string-only outcomes.
- Limits/cancellation are checked during work, before edge-document decode and
  before publication; no full result is produced then truncated.
- Keep existing unbounded methods unchanged; no wrapper/compatibility alias.
- The new API is ready for a subsequent graph-owned MCP B11 operation.

## Provider errors

Add a structured result/error classification alongside the existing
`Status.message`, without changing old callers: input, missing_start,
missing_target, work_limit, deadline, cancelled, malformed_graph,
storage_failure.

## Verification

- Real RocksDB Legacy/FreshV2 tests for neighbors, exact edges, shortest path,
  zero-hop, missing endpoints, cycles, max depth, max vertices, max edges,
  work-meter cancellation, timeout and malformed records.
- Existing bounded-BFS tests remain compatible.
- Focused graph/index CTests and production consumers compile.
- Doxygen, docs metadata/structure and `git diff --check`.

## Stop conditions

- Do not infer edge truth from adjacency alone when the edge document is absent.
- Do not add an MCP fallback or a transport-specific authorization path.
- Do not weaken FreshV2/Lagacy storage mode boundaries.
