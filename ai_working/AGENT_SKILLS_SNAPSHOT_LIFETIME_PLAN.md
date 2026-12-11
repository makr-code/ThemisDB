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

# Agent Skills snapshot lifetime implementation plan

## Scope

Advance SKILL-FUNC-03 without introducing an atomic filesystem/open strategy
or relaxing the trusted-root rule. Preserve complete snapshot publication,
failure-retained metadata and host-owned refresh ordering.

## Acceptance criteria

- Removing a selected package directory makes load and resource operations
  fail with a typed not-found error instead of stale success content.
- Recreating the package and refreshing publishes a complete recovered
  snapshot and allows load again.
- Existing concurrent snapshot, missing-manifest, retained-snapshot,
  symlink-package and symlink-manifest tests remain passing.
- No public API, legacy fallback or stub/mock path is added.

## Files

- `C:\Projects\ThemisDB\tests\agent_skills\test_skill_registry.cpp`
- `C:\Projects\ThemisDB\src\agent_skills\ROADMAP.md`
- `C:\Projects\ThemisDB\src\agent_skills\ARCHITECTURE.md`
- `C:\Projects\ThemisDB\ai_context\developer_llm_wiki\LLM_SKILLS.md`

## Execution evidence

- Standalone WSL2/GCC target rebuilt
  `module_agent_skills_registry_focused`.
- `registry_AgentSkillsFocusedTests` passed 1/1 in 0.28 seconds on
  2026-12-11.
- The new package-removal/recovery case verified NOT_FOUND for load and
  resource reads, retained snapshot metadata while removed, and successful
  recovery after recreate plus refresh.
