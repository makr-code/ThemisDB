---
Author: "ThemisDB Contributors"
Created: "2026-12-28"
Last Updated: "2026-12-28"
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
  - "../src/llm/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
  - "../include/llm/ai_orchestrator.h"
---

Exact model backend not verifiable from final document text alone.

# Batch B18: canonical MCP LLM mode catalog

## Acceptance criteria

- `llm_list_modes` is an explicit LLM-owned endpoint contribution and no longer
  registered or implemented by `McpServer::attachOrchestrator()`.
- A `LlmModeCatalogOperation` reads one host-owned `ModePack` snapshot.
  It does not construct, reload, parse or discover a mode pack during dispatch.
- Preserve tool name, empty-object input and existing mode JSON, including
  description, retrieval, tool permissions, budgets and default marker.
- Missing mode pack/provider is typed fail-closed; no minimal/empty success.
- Validate the immutable pack snapshot at registration/composition using the
  real mode-spec validator. Registration fails for invalid packs.
- Operation access is read-only, output-bounded and cancellation/deadline-aware
  around snapshot serialization.
- Standalone MCP endpoint is published only when the exact host-owned pack is
  attached. Network remains disabled unless an explicit `llm:mode:read` host
  policy is composed in a later batch.
- `llm_orchestrate` remains transport/host execution wiring unchanged and outside
  this read slice.
- Do not expose secrets, model paths, raw YAML or provider-private prompt fields.

## Out of scope

- Executing `llm_orchestrate`.
- Model/plugin inventory or model status.
- Editing/reloading ModePack at runtime.
- Automatic network publication.

## Verification

- Valid pack, default mode, permissions/budgets, invalid pack, missing provider,
  output cap, cancellation/deadline, secret-field filtering.
- Endpoint discovery, no duplicate registration during `attachOrchestrator`,
  standalone publication and network absence.
- Production LLM/server target compile and focused MCP/LLM CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No ModePack reload/parsing from a route or endpoint.
- No execution-side Orchestrator dependency needed for catalog-only reads.
- No raw YAML/path/secret exposure.
- No dual registration or fallback catalog.
