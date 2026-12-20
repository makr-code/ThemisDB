---
Author: "ThemisDB Team"
Created: "2026-12-03"
Last Updated: "2026-12-20"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Automated Issues and PRs — Standard for Humans and Copilot

Goal: every automatically created issue, PR or PR comment contains enough **verbatim evidence** that a maintainer or the Copilot Coding Agent can act on it without opening the run. If there is no evidence, automation writes to the run summary instead of creating a ticket.

The exact outcome class of every workflow job is declared in
`.github/workflow-job-outcomes.json` and governed by
`.github/docs/WORKFLOW_JOB_OUTCOMES.md`.

## Required content (the "evidence contract")

| Section | Requirement |
|---|---|
| Summary | Category + failing workflow/job + first error line |
| Error Evidence | Verbatim log lines (compiler `file:line`, linker undefined symbol, CMake error, failing test name, CPack/Docker/Helm error). Never "see logs". |
| Reproduction | Exact command to reproduce the failing step |
| Acceptance Criteria | Checkboxes; the originally failing job is green |
| Context | Run URL, SHA, branch, affected files |
| Agent Instructions | Scope limit, files to read first, verification, stop conditions |
| Human Triage | How a maintainer delegates, pauses or closes |

Templates: `.github/ISSUE_TEMPLATE/ci_failure.md`, `.github/PULL_REQUEST_TEMPLATE/ci-fix.md`.
Generator (same structure): `.github/scripts/ci-failure-report.js` (tests: `node --test .github/scripts/ci-failure-report.test.js`).

Categories: `compile`, `link`, `cmake`, `test`, `package`, `container`, `deploy`, `infra`.

## Rules for workflows that create issues or PRs

1. **Gate on evidence.** No finding from `ci-failure-report.js` (`actionable=false`) means no issue/PR. Summarize in `$GITHUB_STEP_SUMMARY` only.
2. **One issue per fingerprint.** The marker `<!-- ci-failure:fingerprint:<id> -->` is the dedupe key; recurrences update/comment, never create a second issue. Line numbers and addresses are not part of the fingerprint.
3. **No threshold for existence.** A single new link, packaging or container failure is reported. Occurrence counts (chronic) only raise severity.
4. **Infra is not a code task.** `infra_only` failures (timeouts, rate limits, DNS, disk) create no issue; re-run first.
5. **Do not parse only `src/`.** `aggregate-build-errors.js` keeps only `src/` compiler diagnostics and GAP markers; use `ci-failure-report.js` for everything else. GAP/SIMULATION/MOCKUP markers belong in a separate digest, not in failure issues.
6. **Reusable workflows pass context, not prose.** Inputs should be `category`, `fingerprint`, `log_excerpt`, `repro_cmd`, `acceptance`, `run_url`. Fail the call when `log_excerpt` is empty.
7. **Do not swallow failures.** `continue-on-error: true` on build, package or deploy steps hides the evidence; give such steps an explicit result output.
8. **Idempotent and capped.** At most one new failure issue per run; use `concurrency` groups; keep `dry_run` default `true` for manual dispatch.
9. **Respect job outcome class.** Only `error-issue` jobs are issue-eligible.
   `error-summary`, `warning-summary`, and `info-summary` never create a new
   failure issue. A changed or unclassified job fails the policy gate until the
   manifest is reviewed and regenerated. This restricts failure escalation;
   purpose-built documentation, audit and maintenance issue jobs continue under
   their own governed evidence contract.

## Human-in-the-loop vs. full automation

| Action | Mode |
|---|---|
| Triage, labels, dedupe, evidence comments, PR diagnosis | Fully automatic |
| Issue creation with evidence (`copilot_ready=true`) | Automatic; label `status/needs-attention` |
| Issue without code location/test, or unclear | Automatic, label `status/needs-approval`; a human decides |
| Delegation to Copilot | CI-failure delegation remains limited to `copilot_ready` compile/link/cmake/test issues; one attempt per fingerprint, then escalate to a human. Source-audit tasks may be assigned only when a maintainer explicitly enables `copilot_dispatch_enabled` on manual dispatch. The source-audit workflow uses authoritative issue assignment, not `queue/copilot`; `blocked` pauses dispatcher delegation. |
| Copilot PR | Always **draft**, uses `ci-fix.md`, must show verification output |
| Documentation frontpage updates | Issue + draft PR, human review |
| Merge, release, deployment, workflow/secret/build-config changes, major dependency updates | **Human approval required** (CODEOWNERS, protected environments, `release-*-approval` workflows) |

Low-risk auto-merge (docs-only, patch updates with green required checks) is allowed only after the above is stable; never for workflow files.

## Notes on the Copilot dispatcher

`.github/copilot-dispatcher.md` describes `auto-queue-issues.yml` and `copilot-dispatcher.yml`. These files are not present in `.github/workflows/` at the time of writing, so `queue/copilot` currently only takes effect if the delegation is triggered another way (for example, assigning Copilot to the issue). The source-audit workflow is a separate, explicit opt-in: it assigns Copilot only when a maintainer sets `copilot_dispatch_enabled=true` on manual dispatch. It does not rely on `queue/copilot` or a bot mention. Restore the dispatcher or update that document before relying on general automatic queue delegation. Templates that promise automatic queuing (for example, bug.md) should be adjusted accordingly.
