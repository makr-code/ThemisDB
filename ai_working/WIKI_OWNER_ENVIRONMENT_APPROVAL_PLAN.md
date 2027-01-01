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

# Wiki Owner Environment Approval Plan

## Acceptance criteria

- Wiki staging and validation always run before publication.
- Manual dry-runs create no external mutation.
- Non-dry scheduled/manual publication waits in the protected
  `wiki-production` Environment.
- Only the repository owner `makr-code` is the configured required reviewer.
- The final push consumes the exact staging artifact from the approved run;
  it does not rebuild or accept issue/PR comments as authorization.
- Obsolete issue-comment and tracking-issue workflows are removed.
- Workflow, documentation, registry and policy references remain consistent.

## Affected files

- `.github/workflows/publish-wiki.yml`
- obsolete wiki issue workflows and their registry/policy references
- focused workflow tests
- wiki publication governance and CI/Wiki documentation

## Verification

1. Focused wiki workflow contract tests.
2. `actionlint` and workflow policy validation.
3. Changed-scope documentation checks.
4. `git diff --check`.
