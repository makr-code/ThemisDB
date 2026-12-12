---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Source Implementation Audit Operations

## Purpose and boundaries

The weekly source implementation audit inventories C/C++ files under the selected
`src/<module>/` directories and creates a review task only when its deterministic
manifest reports a material delta (or a maintainer forces a refresh). The audit
is implementation evidence only; it is not a formal security audit, certification,
benchmark result, production acceptance, or release approval.

The canonical report is [`audit/AUDIT.md`](../../audit/AUDIT.md), with dated
evidence under [`audit/source/`](../../audit/source/). Root
[`AUDIT.md`](../../AUDIT.md) remains a navigation pointer.

## Schedule and manual operation

The workflow `.github/workflows/maintenance-source-audit.yml` runs weekly on
Monday at 09:00 UTC and supports `workflow_dispatch` from `develop`. The
`target_branch` input selects the source checkout; it does not select the
workflow or task-tooling revision.

| Input | Default | Effect |
|---|---|---|
| `target_branch` | `develop` | Branch checked out at an exact commit SHA and recorded in the evidence |
| `dry_run` | `true` for manual runs | Upload evidence and preview the task without creating/updating issues, labels, or assignments |
| `force_refresh` | `false` | Refresh the tracker task even when no material source delta is found |
| `copilot_dispatch_enabled` | `false` | On explicit manual opt-in, assign the task issue to Copilot using the authoritative issue-assignment trigger |

Scheduled runs are not dry runs and never opt in to Copilot assignment. To preview
a manual run, retain `dry_run=true`. To delegate a manual run, set
`copilot_dispatch_enabled=true`; a bot comment or the `queue/copilot` label is not
used by this workflow. The general Copilot dispatcher is currently absent; the
manual input is therefore deliberately false by default.

## Permissions and human review

- Evidence collection has job-level `contents: read` only.
- Tracker synchronization has `contents: read` and `issues: write`; no job has
  `pull-requests: write`, merge, approval, or release permissions.
- Dry-run handling returns before GitHub API calls that create or modify labels,
  tracker issues, or assignees.
- Copilot assignment is attempted only when the explicit manual opt-in is true.
  An API failure fails the job; the workflow does not pretend the task was
  assigned or fall back to a mention.
- A human maintainer reviews the generated report PR and performs any merge.

## Evidence, retention, and deduplication

The Python scanner uses only the standard library. It fails closed for a missing
or malformed checkout SHA, unreadable/absent `src/`, unreadable source files,
malformed previous manifests, and invalid report dates. It emits schema-versioned
JSON and Markdown. Module fingerprints detect source content changes even when
line counts and marker counts remain unchanged.

The scanner executes from the workflow commit on `develop`; the selected source
branch is checked out separately and treated only as data. Credential persistence
is disabled for both checkouts, and symlinked audit output paths fail closed.

The workflow retains its JSON and Markdown evidence artifact for 30 days. The
manifest committed through the resulting draft PR is the durable report
snapshot. A stable HTML marker in the tracker issue is used to find and update
the single open tracker task. With no material delta and no force refresh, the
workflow writes only the Actions run summary and creates no task.

The report keeps implementation, CMake/test/benchmark registration, execution,
acceptance, and human sign-off independent. Marker hits and empty-body matches
are candidates requiring review. Private plugin paths are excluded from source
inventory and report evidence. Source registration or presence never implies
execution success.

## Recovery

1. Inspect the failed job and its run summary; do not infer missing evidence as a
   pass.
2. For checkout, source-read, schema, or scanner errors, correct the source
   condition or choose a valid branch and rerun manually with `dry_run=true`.
3. If tracker synchronization failed after issue creation, rerun with the
   evidence-producing commit and the same marker; synchronization is idempotent.
4. If Copilot assignment failed, confirm repository Copilot availability and
   permissions before rerunning with `copilot_dispatch_enabled=true`. The tracker
   may already exist; the rerun updates/reuses it.
5. If generated report content is wrong, correct the scanner or review process
   through a draft PR. Never merge, certify, or release automatically.

## Reproduction

Use the exact checkout SHA printed in the run summary:

From the trusted `develop` tooling checkout, check out the recorded source
branch/SHA into `source-checkout/` beside it, then run:

```sh
python3 tools/ci/source_implementation_audit.py \
  --repo-root source-checkout \
  --source-sha "<40-64-hex-commit-sha>" \
  --source-branch "<source-branch-from-run-summary>" \
  --report-date "YYYY-MM-DD" \
  --json-output source-checkout/audit/source/IMPLEMENTATION_AUDIT_YYYY-MM-DD.json \
  --markdown-output source-checkout/audit/source/IMPLEMENTATION_AUDIT_YYYY-MM-DD.md
```

For comparison against a prior generated manifest, add
`--previous-manifest source-checkout/audit/source/IMPLEMENTATION_AUDIT_<prior-date>.json`.
