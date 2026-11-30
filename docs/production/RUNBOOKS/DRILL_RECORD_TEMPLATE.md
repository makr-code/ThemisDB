---
Author: "ThemisDB Operations"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Restore / Failover Drill Record

This is a blank evidence template, not a test result. Copy and complete it only
after an authorized drill has actually run. An unexecuted or incomplete record
does not satisfy RUN-01.

## Approval and scope

- **Record status:** NOT EXECUTED
- **Scenario:** [restore / failover / other]
- **Scheduled UTC window:** [start – end]
- **Operations approver:** [name, role, approval reference, date]
- **Architecture approver:** [name, role, approval reference, date]
- **Environment:** [provider, region, topology; confirm isolated from production]
- **ThemisDB version / target commit SHA:** [value]
- **Workload and data size:** [description]
- **Approved RTO objective:** [value, unit, approver, approval reference]
- **Approved RPO objective:** [value, unit, approver, approval reference]
- **Rollback and abort criteria:** [documented plan and thresholds]

## Execution record

Use UTC timestamps from synchronized clocks and record the clock source. Record
the exact deployment-specific commands or operator actions; do not assume
example CLI commands in older runbook text are supported.

| Event | UTC timestamp | Evidence reference |
|---|---|---|
| Drill started / failure injected | [not run] | [log or event ID] |
| Last acknowledged write before failure | [not run] | [sequence / transaction ID] |
| Recovery procedure started | [not run] | [log or event ID] |
| Service restored and read/write validation passed | [not run] | [health and smoke-test evidence] |
| Latest pre-failure acknowledged write verified after recovery | [not run] | [sequence / transaction ID] |
| Drill ended / rollback completed | [not run] | [log or event ID] |

- **Actions and exact commands used:** [not run]
- **Unexpected behavior, aborts, or deviations:** [not run]
- **Data consistency checks and results:** [not run]
- **Old-primary fencing / split-brain checks (failover only):** [not run]
- **Evidence archive URI and retention/access controls:** [not run]

## Measurements

- **RTO:** service-restoration timestamp minus drill-start timestamp = [not measured]
- **RPO:** last acknowledged pre-failure write timestamp minus latest recovered
  acknowledged pre-failure write timestamp = [not measured]
- **Acknowledged writes missing or inconsistent:** [not measured]
- **Objective comparison:** [not assessed]

If either timestamp or the write history cannot be verified, report the metric
as **not measured**; do not substitute zero. Without approved objectives, record
the observed measurements but leave objective comparison and acceptance pending.

## Review and disposition

- **Operations review:** [pending]
- **Architecture review:** [pending]
- **Security / data-handling review, if applicable:** [pending]
- **Findings and corrective actions:** [pending]
- **Authorized release acceptance:** [pending]
- **Reviewer signatures and dates:** [pending]
