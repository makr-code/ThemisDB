---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Agent Skills HTTP host implementation plan

## Scope and transport decision

Implement the existing authenticated HTTP contract in `src/server/API.md`.
Do not add network MCP exposure. Keep the catalog opt-in and all skill content
untrusted.

## Acceptance criteria

- GET lists only skill name, description, and manifest revision.
- POST requires `llm` scope, authenticated principal and tenant, exact policy
  authorization, tenant-header equality, exact JSON fields, a 64 KiB body cap,
  a 32 KiB prompt cap, and a valid lowercase SHA-256 revision.
- A stale or mismatched selection returns 409 before inference.
- Each POST gets a fresh Agentic orchestrator restricted to the three
  selection-bound, read-only skill tools; retrieval and other configured tools
  are disabled, and output is capped at 512 tokens.
- Missing host/model and inference/tool failures return explicit non-success
  responses; no success-shaped fallback is allowed.
- Focused tests cover route authorization, exact tool exposure, selected
  identity, stale revision, and successful one-shot inference.

## Files and validation

- Runtime factory: `include/llm/agent_skills_host_runtime.h`,
  `src/llm/agent_skills_host_runtime.cpp`.
- HTTP integration: `include/server/http_server.h`,
  `src/server/http_server.cpp`, `src/main_server.cpp`,
  `include/server/route_auth_policy.inc`.
- Tests: `tests/server/test_route_authorization_ingress.cpp`.
- Synchronize `src/server/API.md`, `src/server/ARCHITECTURE.md`,
  `src/agent_skills/ROADMAP.md`, `src/llm/ROADMAP.md`, and the Agent Skills
  developer-wiki page after implementation.
- Build and run the focused server authorization and Agent Skills host tests;
  run `git diff --check`.

## Validation evidence (2026-12-12)

- The focused loopback HTTP authorization CTest passed 1/1; host bootstrap
  passed 1/1; registry and selection suites passed 2/2.
- Added `domain_follower.cpp` to the modular LLM source inventory after the
  first server link exposed its missing `DomainFollower` definitions. The
  Windows Debug `themis_server` target then built successfully from the
  current sources.
- The final listener and launched-process CTest selection passed 2/2:
  `test_route_authorization_ingress_server_FocusedTests` covered the actual
  loopback routes, stale revisions, fake-provider inference, and draining one
  in-flight inference during shutdown; `agent_skills_server_process_e2e`
  verified metadata-only listing, unauthenticated denial, tenant binding, and
  denial of POST when the principal has only the list grant.
- One combined rerun hit the route suite's 120-second CTest limit while other
  builds were active. The full route executable then passed 10/10 directly,
  and both registered CTests passed together on the final rerun.
- The full product build matrix, delegated-effect authorization, and human
  acceptance remain open; these focused results do not mark the production
  gate complete.
