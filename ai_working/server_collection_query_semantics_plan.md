---
Author: "ThemisDB Team"
Created: "2026-12-21"
Last Updated: "2026-12-21"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Server collection query semantics plan

## Affected files

- `src/query/query_optimizer.cpp`
- `include/query/query_optimizer.h`
- `src/server/query_api_handler.cpp`
- `src/server/http_server.cpp`
- `tests/server/test_api_integration.cpp`
- `tests/server/CMakeLists.txt`
- `src/server/API.md`
- `src/server/ROADMAP.md`

## Acceptance criteria

- Optimized structured queries retain equality predicates, range predicates,
  ordering, direction and limit for `entities`, `keys`, and `count`.
- Range-only and order-only requests use the canonical complete-query engine
  path instead of the equality-only sequential executor.
- The `/query` route schema matches the production handler contract.
- Focused live HTTP tests cover equality plus range, range-only, ordering,
  descending direction, and limits.
- Cancellation and deadline stop reasons remain explicit.
- Public optimizer API changes include Doxygen contracts and module docs are
  synchronized.

## Validation

1. `pwsh -NoProfile -File scripts/run-changed-scope.ps1 -BuildDir F:\CopilotSessionBuilds\ThemisDB -PlanOnly`
2. Build only the target selected by the changed-scope plan.
3. Run the dedicated collection-query-semantics focused CTest.
4. Run `git diff --check`.
