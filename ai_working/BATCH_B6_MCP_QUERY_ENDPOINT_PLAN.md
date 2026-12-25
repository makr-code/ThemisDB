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

# Batch B6: canonical MCP query endpoint

## Acceptance criteria

- `query` is registered as an explicit query-owned MCP endpoint and is no
  longer registered or implemented by `McpServer`.
- A production `QueryOperation` owns language normalization, SQL/Cypher
  transpilation, exact collection extraction, exact tenant/collection policy,
  read-only safety, bounded execution and typed outcomes.
- The operation reuses the one host-owned `QueryEngine`, policy engine and
  database tenant identity. It does not construct or discover providers.
- Principal, tenant and credential revision come only from authenticated MCP
  context. Every explicit collection is authorized before query-engine access.
- Missing/stale providers, invalid syntax/language, tenant mismatch, denied
  collections, read-only violation, cancellation, deadline, row and serialized
  result limits are explicit failures. No empty-success fallback.
- Existing public tool schema and successful response shape remain compatible.
- `McpServer` special-cases neither `query` authorization nor execution.

## Out of scope

- `explain_query` remains separate until its planner result contract is migrated.
- `kg_neighbours`, `kg_shortest_path`, semantic/vector/hybrid and RAG stay
  transport-local until they have independent bounded provider operations.
- DML remains blocked; this operation enforces read-only AQL semantics.

## Verification

- Operation tests for AQL/SQL/Cypher, invalid language/query, bind variables,
  tenant mismatch, collection denial, stale/deadline/cancel, read-only,
  unavailable provider and resource limits.
- MCP registry and real HTTP/WebSocket success/denial/no-provider E2E.
- `themis_server` plus focused query, graph and full MCP network CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Implementation evidence

- `QueryReadOperation` and `query::registerQueryReadMcpEndpoint()` own the
  production path. `HttpServer` composes the exact host engine, policy and
  tenant identities.
- The isolated F: Debug production `themis_server` target linked.
- `QueryReadOperationFocusedTests`,
  `test_mcp_query_read_endpoint_server_FocusedTests`,
  `QueryEngineFocusedTests`, `test_mcp_graph_query_server_FocusedTests`,
  `McpBatchB6E2EFocusedTests`, and the complete
  `test_mcp_network_server_FocusedTests` passed.
- The implementation remains uncommitted.

## Stop conditions

- Do not add a generic query service locator or duplicate query provider.
- Do not retain the transport-local `query` handler as compatibility fallback.
- Do not silently drop limits or use post-execution-only bounds as evidence of
  bounded work; unsupported cancellation/bounds must be an explicit contract.
