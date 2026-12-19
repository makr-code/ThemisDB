---
Author: "ThemisDB Contributors"
Created: "2026-04-06"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# CI/CD Documentation

## Current Sources

Use the following documents in source-of-truth order:

1. [`.github/WORKFLOW_REGISTRY.md`](../../.github/WORKFLOW_REGISTRY.md):
   complete current 108-file workflow inventory.
2. [`.github/WORKFLOW_GUIDELINES.md`](../../.github/WORKFLOW_GUIDELINES.md):
   trigger, permission, security, concurrency, and validation policy.
3. [`docs/CI_CD_WORKFLOWS.md`](../CI_CD_WORKFLOWS.md): operator-facing
   topology, measured complexity, resource-reuse model, and known risks.
4. [`.github/docs/WORKFLOW_OPTIMIZATION.md`](../../.github/docs/WORKFLOW_OPTIMIZATION.md):
   prioritized consolidation contract for later workflow changes.
5. [`workflows-inventory.md`](workflows-inventory.md): generated local
   inventory with triggers, jobs, runners, timeouts, actions, permissions, and
   concurrency. Regenerate with `python tools/ci/analyze_workflows.py`.

Repository workflow YAML remains authoritative for actual trigger and job
definitions. GitHub branch protection, required checks, environments,
reviewers, secrets, and hosted-runner state require separate remote evidence.

## Current Architecture

The system uses these producer and consumer layers:

```text
affected-path policy gates
        ↓
canonical Mainline/build matrix and task-specific reusable build lanes
        ↓
commit-linked CTest/package/benchmark evidence
        ↓
nightly or release packaging consumers
        ↓
separate approval and publication consumers
```

Optimization follows this order:

1. exact affected task selection;
2. compatible build-artifact reuse;
3. dependency and compiler cache reuse;
4. smallest required fallback rebuild;
5. full rebuild only for incompatible identity or explicit trust requirements.

## Supporting Documents

- [`CI_TEST_REPORTING.md`](CI_TEST_REPORTING.md)
- [`GIT_FLOW_QUICK_REFERENCE.md`](GIT_FLOW_QUICK_REFERENCE.md)
- [`COMPLETE_CICD_STRATEGY.md`](COMPLETE_CICD_STRATEGY.md)
- [`OPERATIONS.md`](../OPERATIONS.md)
- [`.github/WORKFLOW_GUIDELINES.md`](../../.github/WORKFLOW_GUIDELINES.md)

Older workflow counts, `main`-based release descriptions, and static inventory
snapshots elsewhere are historical unless they explicitly defer to the
current canonical sources above.

## Validation

```powershell
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode lint
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode dryrun
python tools/ci/check_workflow_boundaries.py --all
python tools/ci/check_workflow_fail_open.py
```

Local checks do not prove hosted-runner behavior, branch-protection settings,
OIDC policy, external registries, Marketplace publication, or remote workflow
enablement.
