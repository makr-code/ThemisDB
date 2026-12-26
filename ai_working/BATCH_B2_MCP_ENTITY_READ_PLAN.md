---
Author: "ThemisDB Contributors"
Created: "2026-12-24"
Last Updated: "2026-12-24"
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

# Batch B2: canonical MCP tenant entity read

## Acceptance criteria

- `get_entity` is contributed explicitly by the entity module and is no longer
  registered as an MCP transport-local default tool.
- `main_server.cpp` composes the one host-owned
  `TenantEntityOperationService`; `HttpServer` only injects and publishes it.
- MCP still exposes the existing `get_entity` schema and success/error JSON
  contract, but obtains principal, tenant and credential revision only from the
  authenticated MCP transport context.
- Missing providers fail explicitly. Denied, stale, invalid, not-found and
  oversized outcomes never use raw RocksDB fallback paths.
- Raw entity mutations remain unpublished.

## Affected surfaces

- `include/server`, `src/server`, and `src/main_server.cpp`
- entity read endpoint contribution under `src/server/endpoints`
- focused MCP operation, discovery and real network tests
- server/API/metadata roadmap and wiki verification evidence

## Focused validation

1. Existing MCP entity-operation authorization tests.
2. MCP registry discovery and dispatch tests.
3. Real MCP HTTP/WebSocket success, denial and missing-provider E2E.
4. Production `themis_server` target.
5. Documentation metadata and `git diff --check`.

## Stop conditions

- Do not publish `put_entity` or `delete_entity`.
- Do not add a compatibility registration, service locator, adapter alias,
  simulated provider or direct raw-key fallback.
- Stop rather than infer a second entity authorization contract when the
  existing `TenantEntityOperationService` does not provide the required exact
  policy, tenant and credential fences.
