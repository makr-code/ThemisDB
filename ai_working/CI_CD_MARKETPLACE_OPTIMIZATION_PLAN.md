---
Author: "ThemisDB Team"
Created: "2026-12-25"
Last Updated: "2026-12-25"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2; exact model backend not verifiable outside the final response"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# CI/CD Marketplace Optimization Plan

## Scope

- Repair the Mainline push-start regression without combining push cancellation
  with the optional unbounded concurrency queue.
- Debounce Copilot Roadmap reconciliation while retaining schedule, trusted
  `develop` push, and completed-check recovery paths.
- Publish the DevDB VSIX only when relevant source changed since the latest
  successful scheduled publication.
- Install the Marketplace publisher from the committed npm lockfile.
- Add Dependabot coverage for GitHub Actions and the two maintained npm tools.

## Acceptance Criteria

- Mainline concurrency separates push and protected runs and contains no
  `queue: max` directive.
- Copilot queue automation retains one apply path per serialized queue while
  preserving every terminal PR transition and non-cancelling side-effecting runs.
- Queue checks are derived from changed-file paths; obsolete failed reruns cannot
  block a newer passing result.
- A scheduled DevDB run reports `publish=false` and does not package or
  publish when no relevant extension, workflow, or release-validator source
  changed; manual dispatch still validates in dry-run mode.
- DevDB publication executes no unlocked `npm install` command.
- Focused workflow tests and actionlint pass.

## Validation

- `python -m unittest tests.test_devdb_vscode_release`
- focused pytest selectors from
  `tests/test_workflow_dry_run_contract.py` and
  `tests/test_project_mainline_job_status.py`
- local `actionlint` over `.github/workflows`
- targeted Python validation for the DevDB release script
