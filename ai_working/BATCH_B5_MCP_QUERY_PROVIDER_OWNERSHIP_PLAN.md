---
Author: "ThemisDB Contributors"
Created: "2026-12-25"
Last Updated: "2026-12-25"
Status: "completed"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md"
  - "../src/query/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B5: host-owned MCP query provider

## Acceptance criteria

- `McpServer::attachDatabase()` no longer constructs a `GraphIndexManager` or
  `QueryEngine`.
- The process composition root creates the single `QueryEngine` needed by MCP
  from the host database, secondary index, graph index and vector index owners.
- `HttpServer::Config` carries that exact shared query-engine identity and
  injects it into `McpServer` before transports start.
- `McpServer::attachSecondaryIndexManager()` no longer rebuilds a local query
  engine and only retains the index dependency required by still-unmigrated
  mutation handlers.
- Missing host query provider produces explicit unavailable behavior; no
  default, raw AQL, mock or local-engine fallback is created.
- Existing direct HTTP, gRPC, MCP and standalone tests keep their intended
  provider identity and authorization behavior.
- Remove the obsolete two-argument `attachDatabase(db, fresh_graph_storage)`
  overload and migrate all in-tree call sites to explicit provider injection.

## Out of scope

- Moving the public `query` tool's parsing/execution code into a query-owned
  endpoint is the follow-up cutover, not this ownership batch.
- Do not publish graph traversal, semantic/vector/RAG, schema diff or explain
  placeholders.
- Do not change query authorization, cancellation or serialized result bounds.

## Verification

- Focused MCP query, graph and network provider identity/reattachment tests.
- Production `themis_server` target.
- Full focused MCP network CTest.
- Docs metadata/structure, Doxygen governance and `git diff --check`.

## Implementation evidence

- The production `themis_server` target linked in the isolated
  `vscode-windows-debug-isolated` F: build.
- Focused `QueryEngineFocusedTests`,
  `test_graph_type_filtering_GraphFocusedTests`, and the full
  `test_mcp_graph_query_server_FocusedTests` passed.
- The complete `test_mcp_network_server_FocusedTests` passed (full HTTP/TLS,
  WebSocket and MCP network coverage registered by that target).
- Doxygen, changed-header Doxygen policy scanning, B5 doc metadata/structure
  gates, release/changelog/LLM claim tests, and `git diff --check` passed.

The implementation remains uncommitted.

## Stop conditions

- Stop if the single host-owned query engine cannot preserve graph and vector
  ownership for every production consumer.
- Do not retain a local constructor behind a flag or compatibility overload.
- Do not migrate a tool whose behavior depends on unavailable operation or
  authorization contracts.
