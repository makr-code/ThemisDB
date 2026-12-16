---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> AI-assisted implementation plan; exact runtime evidence is recorded with
> the final validation.

# DevDB Out-of-Box Bootstrap Plan

## Acceptance criteria

- Guided setup can initialize one approved `OWNER/REPO` after backend health
  succeeds.
- The managed backend is writable only through its loopback trusted
  single-tenant configuration; inherited secrets and proxy environment values
  remain excluded.
- Required issue/PR title and lookup indexes are created before entity writes.
- GitHub issue and PR metadata import is self-contained in the VSIX, does not
  require Python or `gh`, minimizes stored fields, and never persists the
  GitHub token.
- Imports are idempotent, cancellable, page-checkpointed, and resume without
  losing confirmed writes.
- A backend manifest records source repository, progress/completion, schema
  version, and final issue/PR counts. MCP readiness requires matching setup
  and live backend evidence.
- Setup state cannot advance directly from `HEALTHY` to `MCP_ENABLED`.
- Focused tests cover validation, privacy minimization, pagination, resume,
  partial write failure, cancellation, and readiness gating.
- The VSIX README and an operator runbook document setup, privacy, recovery,
  diagnostics, retry, rollback, and uninstall.

## Affected files

- `tools/themisdb-devdb-vscode/src/devdbClient.ts`
- `tools/themisdb-devdb-vscode/src/devdbBootstrap.ts`
- `tools/themisdb-devdb-vscode/src/setupState.ts`
- `tools/themisdb-devdb-vscode/src/setupWizard.ts`
- `tools/themisdb-devdb-vscode/src/extension.ts`
- `tools/themisdb-devdb-vscode/src/backendSetup.ts`
- focused VSIX unit tests
- VSIX package metadata and developer/operator documentation

## Test scope

- Node TypeScript unit tests for bootstrap validation and state transitions.
- Existing VSIX test suite and package compilation.
- Focused MCP provider tests proving pre-readiness enablement fails closed.
