---
Author: "ThemisDB Team"
Created: "2026-12-22"
Last Updated: "2026-12-22"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Legacy Roadmap Issue Automation Removal

## Scope

- Remove the hard-coded `.github/scripts/create-roadmap-issues.py` generator.
- Remove the legacy table parser `scripts/sync-issues-from-roadmap.py` and its tests.
- Remove generated `artifacts/roadmap-issues/` outputs and obsolete workflow documentation.
- Update active script documentation and generated inventory references to the
  single canonical `scripts/developer_diary_sync.py` path.

## Acceptance criteria

- No active code or documentation invokes the removed scripts.
- Existing historical audit material may name retired files, but active source,
  tests, and generated inventories do not advertise them as usable.
- The focused developer-diary and workflow-contract tests pass.

## Verification

- Run `tests.test_developer_diary_sync`.
- Run the relevant developer-diary cases in `tests.test_workflow_dry_run_contract`.
- Verify no active references remain outside archived evidence.
