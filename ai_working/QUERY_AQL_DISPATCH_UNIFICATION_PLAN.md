---
Author: "ThemisDB Team"
Created: "2026-12-28"
Last Updated: "2026-12-28"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Query AQL Dispatch Unification Plan

## Scope

- Implement the next bounded P0 from `src/query/ROADMAP.md`: unify direct
  HTTP AQL and `AQLRunner` dispatch terminal semantics.
- Expected files are limited to query APIs/implementation, the HTTP query
  adapter, and focused query/API tests plus CMake registration.
- Do not modify the parallel LLM E2E worktree conflicts or unrelated modules.

## Acceptance criteria

1. Equivalent read-only AQL input receives the same status-bearing terminal
   outcome through HTTP and `AQLRunner`.
2. Request cancellation and deadlines reach OR, JOIN, JIT/conjunctive,
   optimized, range and fallback execution paths before result publication.
3. Storage/provider/corruption failures remain typed and never become an empty
   successful result.
4. Row and byte limits apply as explicit truncation/resource outcomes; no
   partial response is labeled complete.
5. `/query/aql` remains read-only and DML is rejected before storage mutation.
6. Focused direct-query and real HTTP tests run successfully; only exact
   targets and focused CTests are used.

## Validation

1. Run `pwsh -NoProfile -File scripts/run-changed-scope.ps1
   -BuildDir F:\CopilotSessionBuilds\ThemisDB -PlanOnly`.
2. Build only the selected focused query/API targets.
3. Run their exact registered CTests with `--output-on-failure`.
4. Update `src/query/ROADMAP.md` only after evidence passes, then regenerate
   `src/ROADMAP.md`, `src/FUTURE_ENHANCEMENTS.md`, and
   `src/DEVELOPER_DIARIES.md`.

## Non-goals

- No new production wrapper, compatibility API, fallback executor, synthetic
  runtime path, or DML route.
- No LLM model/inference implementation changes.
- No release-wide baseline or representative-hardware claim.
