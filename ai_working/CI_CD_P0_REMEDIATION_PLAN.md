---
Author: "ThemisDB Team"
Created: "2026-12-19"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# CI/CD P0/P1 Remediation Plan

## Affected Files

- Governance workflow and the canonical Tier 0 validator.
- Mainline reusable validation, release packaging, and workflow contract tests.
- PR file-size wrapper, reusable gate, canonical policy, and policy tests.
- CI/CD registry, optimization contract, and Developer LLM Wiki summary.

## Acceptance Criteria

1. Governance workflows call existing, tested canonical scripts only.
2. Stable release staging is reachable only through an explicit controlled
   event; publication remains separate and human-approved.
3. Gate workflows do not suppress required validation failures.
4. One reusable all-PR file-size policy replaces duplicate checks and
   incompatible allowlists.
5. Focused tests, fail-open policy, actionlint, and documentation metadata pass.

## Completed P1 Extension

- Disabled ten confirmed remote-only stale workflow entries after local-source,
  Ruleset, branch-content, and run-history verification.
- Consolidated four downstream approval wrappers into
  `release-publication-approval.yml` with target-specific jobs over the canonical
  reusable approval policy.
- Documented the remote Environment protection gap as a separate SOC action.
- Removed the post-matrix Mainline fast-compile and duplicate Linux runtime
  builds; CTest and benchmark profiles remain distinct validation producers.
- Staggered exact cron collisions across 40 scheduled workflows and removed
  the redundant Wiki PR Gate schedule in favor of its `workflow_run` path.

## Test Scope

- Governance validator unit tests and workflow reference checks.
- Release Mainline trigger and dry-run regression tests.
- File-size policy tests, including new and enlarged files.
- Workflow boundary/fail-open checks and full workflow `actionlint`.
