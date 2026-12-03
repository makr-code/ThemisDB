---
name: CI Failure (Build / Link / Test / Package / Deploy)
about: A concrete CI failure with verbatim error evidence. Used by automation and humans; readable by the Copilot Coding Agent.
title: "[CI][<category>] <failing job>: <first error line>"
labels: ["ci/failure", "type:bug"]
assignees: []
---

<!--
  Rules for this template (automation fills the same sections via .github/scripts/ci-failure-report.js):
  - "Error Evidence" must contain VERBATIM log lines. No paraphrase, no "see logs".
  - No error evidence -> do not open this issue.
  - Category is one of: compile | link | cmake | test | package | container | deploy | infra
-->

## Summary

<!-- One sentence: category, failing workflow/job, first error. -->

## Error Evidence

<!-- Paste the first 30-50 relevant log lines. Compiler: file:line:col + message. Linker: undefined symbol + referencing object. -->

```text

```

## Reproduction

```text
# exact command(s) that reproduce the failing step
```

## Acceptance Criteria

<!-- Checkboxes are treated as work items by the Copilot dispatcher. Keep only applicable ones. -->

- [ ] Root cause identified from the evidence above
- [ ] Fix is the smallest change that makes the failing step pass
- [ ] The originally failing job passes on the fix PR
- [ ] Regression test or CI check added where practical

## Context

- Workflow:
- Run URL:
- Commit:
- Branch:
- Toolchain / OS:
- Affected files:

## Agent Instructions

- Scope: fix only the errors under "Error Evidence". Do not touch unrelated code or workflows.
- Read `.github/copilot-instructions.md` and the relevant `src/<module>/` docs first.
- Verify using the reproduction command and include its output in the PR description.
- If the cause is infrastructure, credentials or missing external access, stop and comment instead of guessing.
- Open a **draft** PR using `.github/PULL_REQUEST_TEMPLATE/ci-fix.md` with `Fixes #<this issue>`.

## Human Triage

<!-- Maintainer: add `queue/copilot` to delegate to the Copilot Coding Agent, `blocked` to pause, or close as `not planned` for a known flake. -->
