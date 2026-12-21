---
Author: "ThemisDB Contributors"
Created: "2026-08-11"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# ThemisDB CI/CD Architecture

The former 17-workflow architecture snapshot is retired. It described workflow
filenames and branch targets that are no longer present and is not a source of
truth for the current topology.

## Canonical Sources

1. [`.github/WORKFLOW_REGISTRY.md`](../../.github/WORKFLOW_REGISTRY.md)
   — complete local inventory and category ownership.
2. [`.github/WORKFLOW_GUIDELINES.md`](../../.github/WORKFLOW_GUIDELINES.md)
   — trigger, permissions, concurrency, timeout, and security policy.
3. [`docs/CI_CD_WORKFLOWS.md`](../CI_CD_WORKFLOWS.md)
   — measured current topology, artifact/cache reuse model, and known risks.
4. [`.github/docs/WORKFLOW_OPTIMIZATION.md`](../../.github/docs/WORKFLOW_OPTIMIZATION.md)
   — staged simplification and resource-efficiency backlog.

## Current Architecture

The local source contains **105 workflows**:

```text
path-scoped PR policy and task gates
        |
        v
canonical Mainline release matrix
        +--> Linux/Windows CTest and benchmark evidence
        +--> commit-linked platform package artifacts
        |
        v
Packaging/Nightly consumers
        |
        v
human-authorized publication router
```

Rules:

- Build logic is reused through `reusable-cmake-build.yml` where the lane
  contract is compatible.
- Release and nightly consumers prefer validated Mainline artifacts before
  performing a scoped fallback build.
- `security-codeql.yml` is the only local CodeQL workflow; the deprecated
  `codeql.yml` stub was retired.
- Every direct `runs-on` job has a classified `timeout-minutes` budget.
- Scheduled workflows use unique exact cron slots.
- Release publication remains separate from packaging and requires an
  explicit human authorization route.
