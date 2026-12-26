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
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B3: canonical MCP graph-node property read

## Acceptance criteria

- `kg_node_properties` is an explicit graph endpoint contribution and is no
  longer registered or implemented as a transport-local MCP tool.
- The endpoint preserves the public tool schema and found/missing/error JSON.
- Node properties use the same host-owned
  `TenantEntityOperationService::read` path as canonical `get_entity`.
- Principal, tenant and credential revision come only from authenticated MCP
  context; `collection` and `node_id` remain untrusted arguments.
- Network publication is explicit. Denied, stale, missing-provider, invalid,
  oversized and storage outcomes fail before any raw key or query fallback.

## Scope

- Graph endpoint contract and adapter under `include/graph` or `include/index`,
  chosen according to the repository's existing graph module ownership.
- `HttpServer` composition and MCP registry wiring.
- Focused graph operation/registry and real HTTP/WebSocket E2E tests.
- Roadmap, API and wiki status updates.

## Verification

- Focused endpoint tests for found, missing, denial, stale identity and
  oversized values.
- MCP discovery plus real HTTP and WebSocket calls.
- Production `themis_server` target.
- Documentation gates and `git diff --check`.

## Stop conditions

- Do not migrate `kg_neighbours` or `kg_shortest_path` in this batch because
  their bounded graph-provider, traversal-limit and cancellation contracts are
  not yet established.
- Do not add raw RocksDB/AQL fallback, compatibility registration or a second
  entity operation service.
