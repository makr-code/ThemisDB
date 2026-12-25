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
  - "../src/metadata/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B4: canonical MCP schema validation

## Acceptance criteria

- `schema_validate` is a metadata-owned endpoint contribution and is no longer
  registered or implemented by `McpServer`.
- The operation validates a document against the exact active table schema
  from the host-owned `SchemaManager`.
- Required/nullability and declared JSON property types are validated for
  supported schema types; unsupported declared types are explicit operation
  errors, never accepted as a successful empty validation.
- Exact `READ_SCHEMA` authorization is checked on the requested collection
  before schema retrieval. Principal, tenant and credential revision come only
  from authenticated MCP context.
- Preserve tool name, input contract, and existing valid/invalid success shape,
  while returning typed explicit errors for unavailable, forbidden, missing
  table and unsupported schema types.
- Publish through MCP only after explicit network authorization and test the
  real HTTP and WebSocket ingress.

## Out of scope

- `schema_diff`: version providers and history selection remain incomplete.
- `explain_query`: real planner/provider and unsupported-language contracts
  remain incomplete.
- Semantic/vector/hybrid/RAG: embedding, ANN and lexical provider contracts
  remain incomplete.
- `kg_neighbours`/`kg_shortest_path`: bounded typed traversal contracts remain
  incomplete.

## Stop conditions

- Do not add plan-shaped, diff-shaped or validation-shaped success fallbacks.
- Do not construct a second `SchemaManager` or security provider.
- Do not permit a network call without exact schema authorization.
- Do not silently ignore unknown field types or unavailable constraints.
