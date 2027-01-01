---
Author: "ThemisDB Team"
Created: "2026-12-29"
Last Updated: "2026-12-29"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# CI Mainline Cache and Performance Plan

## Acceptance criteria

- Push Mainline keeps platform builds but uses task-scoped validation targets.
- Scheduled Mainline retains full CTest and benchmark evidence.
- Successful package artifacts and compiler/build-tree caches remain reusable.
- Cache keys are stable across runs of the same source/dependency/toolchain lane.
- Failed or stale restored CMake trees are discarded before configure/build.
- The historical benchmark and CTest compile regressions are fixed or migrated.

## Affected files

- `.github/workflows/build-mainline.yml`
- `.github/workflows/reusable-mainline-validation-gates.yml`
- `.github/workflows/reusable-benchmark-runner.yml`
- `.github/workflows/reusable-cmake-build.yml`
- Focused benchmark and workflow-policy tests.

## Validation

- `actionlint` on all changed workflows.
- Workflow timeout, fail-open, boundary and job-outcome policy tests.
- Focused benchmark source compilation where supported.
- Verify changed workflow inputs and artifact/cache identities with local tests.
