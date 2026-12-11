---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Agent Skills bounded discovery plan

## Scope

Complete the count and aggregate-manifest-byte bounds in
`src/agent_skills/ROADMAP.md` under SKILL-FUNC-02. Do not add deadlines,
race-safe path opening, or host activation.

## Implementation

- Add configurable `max_entries_scanned` and `max_total_manifest_bytes`
  defaults to `SkillRegistryOptions`; append fields to preserve existing
  aggregate initialization.
- Count immediate directory entries across all roots and aggregate bytes
  returned from manifest reads. Fail closed with a typed scan-limit error;
  failed refreshes must preserve the prior snapshot.
- Read each manifest once so the aggregate byte budget also bounds manifest
  read work; retain the per-file frontmatter/instruction limits.
- Add exact-limit, limit-plus-one, zero-configuration, and 1,000-package
  regression coverage.
- Synchronize the module roadmap, architecture, LLM contract/future notes,
  and Developer LLM Wiki from the public header and implementation.

## Acceptance and validation

- Defaults are 4,096 immediate entries and 64 MiB total manifest bytes per
  refresh, shared across configured roots.
- Exact budget succeeds; limit-plus-one returns the scan-limit error and does
  not replace a previously published snapshot.
- Existing 1,000-package discovery, per-file boundary, install-consumer, and
  focused LLM behavior remain compatible.
- Run the standalone focused registry and installed-package consumer CTests;
  run the LLM focused target only if its separate build directory is idle.
- Keep performance timing and instrumented physical-read accounting as
  unverified follow-up evidence, not acceptance thresholds.

## Execution evidence

- The Windows/MSVC Debug `module_agent_skills_registry_focused` target built.
- CMake Tools exposed only an unrelated test because the active e2e test preset
  filtered for that test name. The Registry test remained registered in the
  generated CTest file.
- Direct CTest execution in
  `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-e2e` passed
  `registry_AgentSkillsFocusedTests` in 12.89 seconds on 2026-12-11.
- The standalone WSL2/GCC build
  `F:\ThemisDB\build-agent-skills-standalone` passed both
  `agent_skills_installed_package_consumer` (35.92 seconds) and
  `registry_AgentSkillsFocusedTests` (0.38 seconds) on 2026-12-11.
  The standalone consumer remains separate from Windows consumer evidence.
- The 2026-12-11 Windows LLM focused-target build stopped with C1083
  (Permission denied) for `vec_knn.cpp.obj` in the shared e2e build directory.
  CMake reported no source diagnostic; the failure is not claimed as a test or
  code regression and must be rerun while the build directory is idle.
- The LLM focused target compiled the updated error-registry object but
  stopped at link in the earlier Windows attempt because `bin/themis_base.dll`
  could not be opened. A separate Ubuntu/WSL2 modular build later passed the
  LLM and Registry focused CTests; no clean Windows LLM rerun is claimed here.
