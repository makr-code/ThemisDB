---
Author: "ThemisDB Contributors"
Created: "2026-12-25"
Last Updated: "2026-12-25"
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
  - "../src/index/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B7: canonical MCP vector-index list

## Acceptance criteria

- `vector_index_list` becomes an index-owned MCP endpoint contribution and is
  no longer registered or implemented by `McpServer`.
- The operation reads the exact host-owned `VectorIndexManager`, not generic
  secondary-index metadata or a fabricated readiness label.
- Return at most the initialized manager identity: name/object namespace,
  exact scoped collection, dimension, metric, vector count and truthful state.
- An uninitialized/unavailable manager is explicit, not an empty success.
- `collection` filter is exact and validated. Every non-empty filter requires
  exact tenant collection read authorization before vector provider access.
- Missing filter semantics preserve the existing list behavior only when the
  manager has a known namespace and the caller is authorized for that exact
  collection; global unscoped enumeration is not allowed.
- Principal, tenant and credential revision come only from authenticated MCP
  context. Missing/stale/denied/provider/backend outcomes are typed.
- Preserve tool name and basic input schema/output `indexes` array.

## Out of scope

- Semantic search, hybrid search and RAG provider wiring.
- Enumerating multiple dynamically created vector indexes; the current host
  owns one `VectorIndexManager` identity and no truthful registry exists.
- Index mutation, readiness probes for unavailable ANN backends, or fallback
  labels.

## Verification

- Operation and endpoint tests for initialized, uninitialized, inconsistent,
  filtering, forbidden and stale cases.
- Real MCP HTTP/WebSocket discovery and exact-provider results.
- Production `themis_server`, focused index/vector/MCP network CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- Do not synthesize `ready` or infer vector metadata from secondary index
  statistics.
- Do not enumerate global manager state without tenant/collection authorization.
- Do not create another vector manager or a compatibility adapter.
