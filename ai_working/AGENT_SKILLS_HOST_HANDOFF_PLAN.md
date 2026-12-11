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

# Agent Skills host handoff implementation plan

## Scope

Advance SKILL-FUNC-04 without creating a production activation site or a
universal skill execution facade. Preserve deny-before-allow dispatch and
keep package loading separate from tool/database authorization.

## Acceptance criteria

- `list_skills` rejects non-object arguments and extra fields.
- `load_skill` rejects extra fields and missing/non-string `name`.
- `read_skill_resource` rejects extra fields and missing/non-string
  `name`/`path`.
- Existing no-success-fields-on-error behavior remains unchanged.
- Valid calls, name conflicts, null registry callbacks, and callback lifetime
  behavior remain compatible.
- No public result shape or host authorization contract changes.

## Files

- `C:\Projects\ThemisDB\src\llm\skill_tool_adapter.cpp`
- `C:\Projects\ThemisDB\include\llm\skill_tool_adapter.h`
- `C:\Projects\ThemisDB\tests\llm\test_skill_registry.cpp`
- `C:\Projects\ThemisDB\src\agent_skills\ROADMAP.md`

## Execution evidence

- Runtime validation was added to reject extra JSON fields with
  `ERR_TOOL_INVALID_INPUT`.
- A 2026-12-11 WSL focused rebuild was started, but CMake remained in repeated
  regeneration/configuration and did not reach the target compiler/link step;
  the single shell process was stopped. No pass is claimed for this adapter
  revision.
- A direct Ninja retry repeated the CMake regeneration without starting a
  target compiler/link step while the shared benchmark CMake and F:-drive WSL
  build were active; that shell was stopped too. No post-change LLM CTest pass
  is claimed.
- After the shared build became idle, Ninja reported no work to do and
  `test_skill_registry_LlmFocusedTests` passed 1/1 in 6.11 seconds on
  2026-12-11.
- Existing callback-lifetime and load-without-effect-tool tests remain source
  coverage; host identity association and production activation remain open.
