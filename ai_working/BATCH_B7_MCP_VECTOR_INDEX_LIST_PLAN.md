---
Author: "ThemisDB Contributors"
Created: "2026-12-25"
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
- Omitted collection uses the exact host-owned `ScopedVectorWriterRegistry`
  tenant snapshot and publishes only bindings with exact tenant/collection
  read authorization. This is multi-index tenant listing, not global
  enumeration.
- Principal, tenant and credential revision come only from authenticated MCP
  context. Missing/stale/denied/provider/backend outcomes are typed.
- Preserve tool name and basic input schema/output `indexes` array.

## Out of scope

- Semantic search, hybrid search and RAG provider wiring.
- Global or administrative cross-tenant inventory. That is a separate B8
  capability requiring `vector:index:inventory`, a real completeness provider
  and a source-generation contract.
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

## Scope amendment (2026-12-26)

The original single-manager inventory assumption was superseded after confirming
that the host already owns `ScopedVectorWriterRegistry` with exact configured
scoped managers. Batch B7 therefore reads that registry, supports real
multi-index listing only within the authenticated tenant, and never uses the
legacy/global manager as fallback. Administrative system-wide inventory is
planned separately in `BATCH_B8_GLOBAL_VECTOR_INDEX_INVENTORY_PLAN.md`.

ANN fallback remains a retrieval-execution concern. The list endpoint does not
probe an ANN backend, claim readiness, or describe completeness; any future
fallback requires its own backend/partial-result/failure contract.
