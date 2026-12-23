---
name: CI Fix PR (human or Copilot)
about: Pull request that fixes a concrete CI failure tracked in an issue.
title: "fix(ci): <category> — <short summary>"
labels: ["ci/failure"]
assignees: ""
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# CI Fix Pull Request

Fixes #<!-- issue number, required -->

## Failure Being Fixed

<!-- Paste the original error line(s) from the issue's "Error Evidence". -->

```text

```

## Root Cause

<!-- 1-3 sentences. What was wrong and why. -->

## Research, Plan, and TODO

### Research

- Relevant workflow, logs, and previous fixes:
- Constraints and non-goals:
- External blockers, if any:

### Plan

1. <!-- smallest CI/CD correction -->
2. <!-- focused contract test or validation -->

### TODO

- [ ] <!-- concrete workflow/script change -->
- [ ] <!-- targeted policy/test evidence -->

## Change

<!-- What changed, per file. Keep to the scope of the issue; list anything out of scope you noticed separately. -->

## Verification (Required)

<!-- Output of the reproduction command AFTER the fix, or a link to the green job. "Should work" is not evidence. -->

```text

```

- [ ] Reproduction command from the issue now succeeds
- [ ] The originally failing workflow/job is green on this PR
- [ ] No unrelated files or workflows changed
- [ ] Target Version / milestone set (see `.github/pull_request_template.md`)
- [ ] Plan TODOs were executed without a separate approval pause

## Risk and Rollback

<!-- Blast radius, and how to revert. -->

## Out of Scope / Follow-ups

<!-- New findings that need their own issue. -->

## Reviewer Notes

<!-- Authored by Copilot Coding Agent: keep this PR in draft until verification above is filled in. Human review and merge are required. -->
