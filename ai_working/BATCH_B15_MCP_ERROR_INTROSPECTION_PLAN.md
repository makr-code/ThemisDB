---
Author: "ThemisDB Contributors"
Created: "2026-12-27"
Last Updated: "2026-12-27"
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
  - "../include/utils/error_registry.h"
---

Exact model backend not verifiable from final document text alone.

# Batch B15: canonical MCP error introspection

## Acceptance criteria

- `get_error_info` and `search_errors` become explicit introspection-owned MCP
  endpoint contributions and leave `McpServer`.
- The operation receives one host-owned, immutable error-registry provider;
  it does not call the process singleton during request execution.
- Preserve public tool names, basic schemas and current successful/not-found
  JSON shapes.
- Strict input validation: `get_error_info.query` and `search_errors.query`
  must be non-empty strings; category, when supplied, is an exact case-insensitive
  registry category or a typed invalid-category outcome.
- Numeric parsing is exact and bounded. A partially numeric or overflowed value
  is not reinterpreted as a text search.
- Search result and serialized response counts are server-bounded. No silent
  truncation; exceeding the bound is explicit.
- Public `MCP network` publication remains off by default for these standalone
  tool registrations unless an explicit `introspection:error:read` host policy
  and operation scope are composed. Standalone MCP retains existing availability.
- No broad exception catch; registry/provider exceptions become typed backend
  failures without leaking internal detail.

## Introspection stop gate

`introspect_database` remains transport-local in B15 because it combines schema,
prompt-manager, version and heuristic natural-language capability routing, plus
success-shaped fallbacks. Migrate it only after distinct capability providers,
trusted scope, deterministic question classification and missing-provider
failures are defined.

## Verification

- Real registry numeric, exact category, text search, absent and invalid inputs.
- Query/result/output limits, provider unavailable and backend failure.
- Registry contribution/discovery collision, no singleton lookup in endpoint.
- Standalone MCP E2E and explicit network-not-published behavior.
- Production `themis_server`, focused utils/server tests and MCP network CTest.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No process singleton lookup from endpoint/operation.
- No broad `catch (...)`, numeric parse fallback, synthetic catalog or empty
  success on missing provider.
- No publication of `introspect_database` through the error-registry operation.
- No unbounded result materialization or silent truncation.
