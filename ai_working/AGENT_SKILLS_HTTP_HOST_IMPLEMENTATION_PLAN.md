---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-13"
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
- A fresh Windows Debug rerun passed the `themis_server` build, the standalone
  `agent_skills_server_process_e2e` CTest (1/1), and the Agent Skills listener
  cases run directly with
  `module_server_test_route_authorization_ingress_focused.exe --gtest_filter=RouteAuthorizationIngress.AgentSkills*`
  (2/2). The Windows `runtime` install component was staged under a temporary
  prefix with `cmake --install ... --component runtime`; running the same
  process E2E against the staged `bin\themis_server.exe` passed. This verifies
  the installed runtime component only; the CPack archive check is recorded
  separately below.
- A later combined CTest rerun passed the process E2E but the full listener
  suite exceeded its 120-second CTest timeout while other builds were active.
  The two Skills-specific listener tests then passed together in 12.4 seconds.
  This timeout remains recorded; it is not evidence that the combined selector
  passed on this rerun.
- A component-scoped CPack ZIP was generated with
  `cpack -C Debug --config .\build-msvc-windows-debug\CPackConfig.cmake -G ZIP -D CPACK_ARCHIVE_COMPONENT_INSTALL=ON -D CPACK_COMPONENTS_ALL=runtime -B <temp>\packages`.
  The archive was extracted and the process E2E passed against its
  `bin\themis_server.exe`, verifying authenticated listing, tenant binding and
  exact list-only policy.
- A full monolithic Windows Debug archive was then generated with
  `cpack -C Debug --config .\build-msvc-windows-debug\CPackConfig.cmake -G ZIP -B <temp>\packages`.
  The first attempt exposed the missing `haversine_distance.comp.spv`; after
  building `vulkan_geo_shaders`, it exposed the unbuilt
  `themis-vector-legacy-assessment.exe`. Both targets were built, CPack
  generated `ThemisDB-2.4.0-alpha-Windows-x64.zip`, and extraction confirmed
  the server, Geo shader, and assessment tool were present. The process E2E
  passed against the extracted server:
  `python tests/server/test_agent_skills_server_process.py --binary <extracted>\ThemisDB-2.4.0-alpha-Windows-x64\bin\themis_server.exe`.
  CPack emitted CMP0207 developer warnings about Windows path normalization.
- WiX v3.14.1 was downloaded as a NuGet package into a temporary directory;
  `dotnet nuget verify --all` accepted its repository signature. The tools
  were added to `PATH` only for CPack. The first WIX build reached WiX Light
  but failed with LGHT0103: generated source paths were 283 characters and
  `light.exe` reported staged files missing even though they existed.
  Re-running with the short output prefix `C:\wxs-agent\packages` generated
  `ThemisDB-2.4.0-alpha-Windows-x64.msi` (151,114,552 bytes).
- `msiexec /a` extracted an administrative image to
  `C:\wxs-agent\admin-image`; the Skills process E2E passed against its
  `themis_server.exe`. This does not register/install the product or verify
  upgrade/uninstall behavior. The MSI's current component allow-list omits
  `shaders`, and the extracted MSI contained no SPIR-V files; shader
  availability is outside this Skills E2E.
- Remaining gates include registered MSI install/upgrade/uninstall, broader
  shutdown-under-load evidence, delegated action authorization, full
  product/platform qualification, and human acceptance.

## Concurrent inference drain check

- The loopback shutdown test now holds two Agent Skills POST inferences
  simultaneously, matching the fixture's two HTTP worker threads. Both
  provider calls entered before shutdown; `stop()` remained blocked until
  both were released, both requests returned HTTP 200, and all threads joined.
- Build passed:
  `cmake --build .\build-msvc-windows-debug --config Debug --target module_server_test_route_authorization_ingress_focused --parallel 4`.
- CTest passed 1/1 in 109.54 seconds:
  `ctest --test-dir .\build-msvc-windows-debug -R '^test_route_authorization_ingress_server_FocusedTests$' --output-on-failure`.
- Direct GoogleTest passed 1/1 in 8.198 seconds:
  `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_route_authorization_ingress_focused.exe --gtest_filter=RouteAuthorizationIngress.AgentSkillsInferenceDrainsBeforeServerStopReturns`.
- The direct test then passed three consecutive repetitions (3/3) with
  `--gtest_repeat=3 --gtest_break_on_failure`.
- This is bounded two-request evidence only; it does not establish sustained
  load, process-owned worker quiescence, or a bounded shutdown deadline.

## Human approval record

- Human transport and E2E acceptance for this Agent Skills implementation
  scope was granted on 2026-12-13.
- Scope: authenticated HTTP route, tenant/policy/revision enforcement,
  two-concurrent-inference shutdown drain, and the documented Windows
  archive/process evidence.
- The approval does not declare a registered MSI install/upgrade/uninstall,
  delegated-effect authorization, the full platform/product matrix, sustained
  load, or GA/release readiness complete.
