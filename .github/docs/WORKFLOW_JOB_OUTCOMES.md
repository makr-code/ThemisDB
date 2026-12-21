---
Author: "ThemisDB Team"
Created: "2026-12-20"
Last Updated: "2026-12-20"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Workflow Job Outcome Classification

Every job in `.github/workflows/*.yml` has one reviewed outcome class in
`.github/workflow-job-outcomes.json`. The current inventory covers 106 workflows
and 420 jobs. `tools/ci/workflow_job_outcomes.py` checks the complete job set and
a source signature for every entry.

## Classes

| Class | Severity | Blocks workflow | Feedback |
|---|---|---:|---|
| `error-issue` | Error | Yes | Issue eligible only with actionable evidence |
| `error-summary` | Error | Yes | Run summary and existing status tracker |
| `warning-summary` | Warning | No | Run summary only |
| `info-summary` | Info | No | Run summary only |

`error-issue` is eligibility, not a command to create a ticket. The centralized
feedback router still requires a failing workflow/job, verbatim evidence,
fingerprint, actionability, occurrence policy, and an allowed category. Infra-only
failures, rate limits, timeouts, missing credentials, and unclear findings remain
summary-only.

`warning-summary` is reserved for an explicit non-blocking job result. A
`continue-on-error` step inside a job does not reclassify the whole job; the
remaining job outcome stays authoritative.

`info-summary` covers summaries, notifications, label/status feedback, and
tracker routing. These jobs report the classified outcome of other jobs; they
must not become an independent source of failure issues.

Manifest-classified `info-summary` and `warning-summary` jobs may use
job-level `continue-on-error`. The fail-open policy validates the manifest
class before accepting that exception and does not accept the same mechanism
for a build, test, security, or package step.

## Current distribution

Generated from `.github/workflow-job-outcomes.json`:

- `error-issue`: 93
- `error-summary`: 230
- `warning-summary`: 0
- `info-summary`: 97

The manifest, not this count, is the source of truth for individual jobs.

## Required review when a workflow changes

1. Update the workflow.
2. Run:
   `python3 tools/ci/workflow_job_outcomes.py --write --apply-nonblocking`
3. Review every added or changed class and source signature.
4. Run:
   `python3 tools/ci/workflow_job_outcomes.py`
5. Keep issue creation behind the centralized router and the evidence contract
   in `.github/AUTOMATED_ISSUES_AND_PRS.md`.

A new, removed, renamed, or changed job that is not regenerated fails the
`gate-pr-core.yml` policy job. Manual class edits are preserved by regeneration;
the signature always changes when the job definition changes.
