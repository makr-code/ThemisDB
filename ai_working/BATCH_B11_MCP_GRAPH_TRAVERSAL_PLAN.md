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
  - "../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md"
  - "../src/graph/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B11: bounded canonical MCP graph traversal

## Acceptance criteria

- `kg_neighbours` and `kg_shortest_path` become explicit graph-owned MCP
  endpoint contributions and are no longer registered or implemented by
  `McpServer`.
- One graph-owned operation uses the exact host-owned `GraphIndexManager` or
  `QueryEngine` only through a typed provider contract. It never calls MCP
  `toolQuery` or depends on transport result envelopes.
- Exact principal, tenant and collection policy are enforced before provider
  access. Identifier validation rejects controls, separators and overflow.
- Neighbor traversal caps backend work at `max_nodes`; it never truncates only
  an already-materialized full result.
- Shortest path enforces `max_hops` at provider execution, including zero-hop,
  missing node and cycle behavior.
- Cancellation and deadlines use request-aware graph/query execution where
  supported; unsupported paths fail explicitly before execution.
- Successful response shapes and tool names remain compatible.
- Typed failures distinguish invalid input, denied, stale authorization/provider,
  unavailable, limit, cancellation, deadline and backend errors.

## Stop conditions

- No Tool→Tool response coupling or AQL-string fallback hidden behind the
  graph endpoint.
- No post-execution-only limit presented as bounded traversal.
- No local `GraphIndexManager` or `QueryEngine` construction.
- Do not publish if the selected provider cannot enforce traversal limits at
  execution time.

## Verification

- Positive neighbors and shortest path against real graph backend.
- Missing nodes, zero-hop, cycles, depth/fan-out limits, denial-before-provider,
  stale credential, cancellation and backend failures.
- Explicit endpoint discovery and real HTTP/WebSocket calls.
- Production `themis_server`, focused graph/query and full MCP network CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.
