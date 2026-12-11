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

# Agent Skills revision-pinning implementation plan

## Scope

Advance SKILL-FUNC-01 with additive revision-pinned load/resource overloads.
Keep existing overloads source- and ABI-compatible for recompiled callers;
do not pin resources across calls or add eager resource hydration.

## Acceptance criteria

- Existing `load(name)` and `readResourceWithRevision(name, path)` remain
  unchanged.
- `load(name, revision_sha256)` accepts an exact matching selected revision.
- A missing, malformed, stale or mismatched revision fails with
  `ERR_LLM_SKILL_INVALID_METADATA`.
- The resource overload accepts the exact manifest revision and rejects
  mismatches before returning success content.
- Resource digests remain per-read identities; no atomic package/resource
  revision is implied.

## Execution evidence

- Standalone WSL2/GCC: 35/35 Registry tests passed after exact/malformed/
  mismatched/stale revision cases were added.
- Windows/MSVC Debug: rebuilt `module_agent_skills_registry_focused`;
  `registry_AgentSkillsFocusedTests` passed 1/1.
- Standalone WSL2/GCC: the Registry suite and installed package consumer
  passed 2/2.
- A separate WSL LLM focused run remains blocked by an external CMake/Ninja
  process in repeated regeneration; no post-change pass is claimed.

## Files

- `C:\Projects\ThemisDB\include\agent_skills\skill_registry.h`
- `C:\Projects\ThemisDB\src\agent_skills\skill_registry.cpp`
- `C:\Projects\ThemisDB\tests\agent_skills\test_skill_registry.cpp`
- `C:\Projects\ThemisDB\src\agent_skills\ROADMAP.md`
