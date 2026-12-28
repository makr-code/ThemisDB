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
  - "../src/metadata/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
  - "../ai_context/api_contracts/auth.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B16: canonical MCP database introspection

## Acceptance criteria

- `introspect_database` becomes an explicit introspection-owned MCP endpoint.
- A canonical operation composes the host-owned metadata operations and error
  catalog provider; it does not construct `PromptManager`, parse YAML, call an
  LLM, or use a process service locator.
- The public operation returns deterministic structured facts, not a generated
  prose promise. Preserve `status`, `question` and `answer` fields; `answer` is a
  bounded factual JSON-backed summary and `capability_snapshot` carries exact
  structured data.
- Deterministic topics:
  - `capabilities` / `features`
  - `schema` / `tables` / `data structure`
  - `collection:<name>` / `table:<name>` with exact collection authorization
  - `errors` with optional exact code/category, delegated to B15
  - unsupported question returns an explicit unsupported outcome.
- Natural-language aliases are exact, documented token/rule matching only.
  They do not execute prompts or infer arbitrary intent.
- Principal, tenant, credential revision, exact schema/error scopes and
  publication fences are enforced before provider invocation.
- Missing PromptManager/YAML/LLM is irrelevant: no fallback response exists.
- Preserve tool name and basic question input. Existing prose-only consumers
  receive bounded factual answer plus structured fields; intentionally remove
  `prompt_used` because no prompt is executed.
- Network publication is explicit and denied by default until the host grants
  exact `metadata:introspect` operation policy. Standalone behavior uses the
  same provider and fail-closed semantics.

## Out of scope

- Generative answers, prompt-template invocation or LLM inference.
- Dynamic capability/plugin discovery without registered host contracts.
- Unscoped global schema disclosure.
- Multi-language semantic intent classification.

## Verification

- Capability, schema, exact table, error/code/category, unsupported, missing
  provider, denied, stale and oversized outcomes.
- No PromptManager/YAML/LLM or fallback path remains in the migrated tool.
- Discovery and standalone/network authorization E2E.
- `themis_server`, focused metadata/introspection/MCP tests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No success-shaped unavailable response.
- No process singleton lookup or provider construction inside transport.
- No prompt execution, heuristic LLM claim or fallback catalog.
- Do not publish tenant data before exact policy and current credential fences.
