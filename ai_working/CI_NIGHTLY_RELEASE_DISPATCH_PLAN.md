---
Author: "ThemisDB Team"
Created: "2026-12-30"
Last Updated: "2026-12-30"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# CI Nightly Release Dispatch Plan

## Acceptance criteria

- Push and manual Mainline runs do not create skipped-only Nightly runs.
- A scheduled Mainline dispatches Nightly only after the canonical package
  matrix has produced runtime-validated package evidence.
- Nightly reuses exact source-run packages and does not require unrelated
  full-suite CTest or benchmark completion.
- Runtime-validated Nightly packages are published under a source-build-numbered
  immutable identity; later CTest/benchmark evidence is appended rather than
  replacing package assets.
- Source run, branch, event, package, runtime-evidence, checksum and tag
  identity remain fail-closed.
- Focused workflow tests, actionlint and documentation checks pass.

## Affected files

- `.github/workflows/build-mainline.yml`
- `.github/workflows/release-nightly.yml`
- `.github/workflows/reusable-mainline-validation-gates.yml` (scope evidence only if needed)
- `tests/test_workflow_dry_run_contract.py`
- `tests/test_nightly_release_identity.py`
- `docs/CI_CD_WORKFLOWS.md`
- `.github/docs/WORKFLOW_OPTIMIZATION.md`
- `RELEASE_STRATEGY.md`
- `ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md`

## Verification

1. Focused Python workflow regression tests.
2. `actionlint` for changed workflow files.
3. Workflow metadata and documentation gates.
4. `git diff --check`.
