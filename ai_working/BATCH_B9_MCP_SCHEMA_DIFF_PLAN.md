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
  - "../src/metadata/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
  - "../include/metadata/schema_version_manager.h"
---

Exact model backend not verifiable from final document text alone.

# Batch B9: canonical MCP schema diff

## Acceptance criteria

- `schema_diff` becomes an explicit metadata-owned MCP endpoint contribution
  and is no longer registered or implemented by `McpServer`.
- The operation reuses the exact host-owned `SchemaVersionManager`,
  `SchemaManager`, metadata security provider and credential state.
- Every request asserts exact `READ_SCHEMA` for the requested collection before
  version history or schema snapshots are read.
- Preserve the public tool name and string `version_a`/`version_b` input shape.
- Parse positive integer version strings strictly. Omitted `version_a` and/or
  `version_b` resolve to the current version. A same-version diff is a truthful
  empty diff, not an unavailable/fake result.
- Successful output preserves the real manager diff plus `collection` and
  `diff_available=true`. Errors explicitly distinguish invalid input, denied,
  unavailable, no history, version not found, stale credential, cancellation,
  deadline and backend failure.
- Make `SchemaVersionManager` safe for its actual concurrent HTTP/MCP consumers,
  rather than creating a transport-only mutex or a second version manager.
- Network HTTP/WebSocket publication uses the normal MCP admin admission plus
  exact metadata authorization and credential currentness.

## Out of scope

- `explain_query`, traversal, semantic/vector/RAG and schema mutation.
- Version rollback or migration execution.
- A new schema-history store or version-admission policy.

## Verification

- Operation tests for real added/removed/modified properties, same version,
  missing history/version, invalid numeric strings, denial and stale state.
- Endpoint discovery, missing-provider and explicit-error tests.
- HTTP/WebSocket real ingress for successful and denied diffs.
- `SchemaVersionManager` concurrency regression.
- Production `themis_server`, metadata/schema-version and MCP network CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No synthetic current schema returned with `diff_available=false`.
- No second version manager, raw RocksDB history parser or transport fallback.
- No access to version history before exact authorization.
- Do not claim concurrency safety unless the shared manager contract is fixed
  and exercised.
