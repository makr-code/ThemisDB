---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Agent Skills host activation implementation plan

## Acceptance criteria

- Agent Skills remain disabled by default.
- Explicit `llm.agent_skills` configuration is required; no package-based implicit activation.
- Canonical packaged roots are selected by platform, with no automatic compatibility fallback.
- A configured host either completes initial refresh before readiness or fails startup.
- Guidance discovery/load/resource tools are registered on the existing `AIOrchestrator`.
- Principal/tenant and selected package identity remain host-owned and cannot come from tool arguments.
- Loading guidance performs no effect-tool, database, publication, or MCP operation.
- Later actions require separate delegated authorization and exact grants.
- Runtime refresh is explicit and serialized; no hidden watcher or timer.
- Shutdown prevents new skill calls and drains host-owned work.

## Implementation blocks

1. `agent_skills_host_bootstrap`: config parsing, canonical root resolution, startup refresh, registration and lifecycle.
2. `agent_skills_selection`: host-owned opaque selection association for root, manifest/resource revisions and authenticated identity.
3. `agent_skills_server_wiring`: create/own the orchestrator in `main_server`, configure it before listener readiness, and keep network MCP exposure disabled.
4. `agent_skills_host_tests`: startup failure, disabled/default, no side effects, spoof resistance, stale selection and shutdown tests.
5. `agent_skills_docs`: update module/API/packaging/config/roadmap and wiki evidence.

## Non-goals

- No automatic intent routing.
- No production network-MCP skill exposure.
- No scripts from packages.
- No atomic multi-file package revision.
- No implicit legacy root fallback.

## Validation

- Focused Agent Skills core and LLM adapter tests.
- New host/bootstrap focused tests.
- Windows/MSVC and WSL/GCC builds for the focused targets.
- Metadata gate and `git diff --check`.
