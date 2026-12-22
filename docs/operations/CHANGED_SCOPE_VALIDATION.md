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

[Docs](../README.md) > [Operations](README.md) > [Changed-scope validation](CHANGED_SCOPE_VALIDATION.md)

# Changed-Scope Validation

The default development loop validates only the CMake targets and focused
CTest cases affected by the current Git change set. It is designed for large
roadmap batches and avoids rebuilding or running the entire repository after
each source edit.

Primary implementation:

- `tools/ci/plan_changed_scope.py`
- `scripts/run-changed-scope.ps1`
- `tests/test_plan_changed_scope.py`

Canonical build and test behavior remains owned by the configured CMake
tree, its `compile_commands.json`, and CTest inventory. The planner is read-only
scope selection; it does not define a parallel build or test model.

## Standard development loop

Plan without executing:

```powershell
pwsh -NoProfile -File scripts/run-changed-scope.ps1 `
  -BuildDir F:\CopilotSessionBuilds\ThemisDB `
  -PlanOnly
```

Build and test the affected scope:

```powershell
pwsh -NoProfile -File scripts/run-changed-scope.ps1 `
  -BuildDir F:\CopilotSessionBuilds\ThemisDB `
  -Jobs 16
```

The command performs:

1. `git diff --check`;
2. exact CMake target builds derived from changed C/C++ sources;
3. CTest cases tied to changed test targets, or focused tests for changed
   production modules;
4. documentation metadata and primary-structure gates for Markdown changes;
5. Python syntax checks for changed scripts and tools;
6. read-only Developer Wiki synchronization validation for governance changes.

The planner fails instead of silently omitting tests when more than 20 focused
tests are selected. Split the work into coherent module batches or explicitly
raise `-MaxTests` after review.

## Batch policy

- Keep one coherent module or cross-module migration in a feature branch.
- Migrate call sites, tests, CMake registration, and documentation in the same
  batch; do not add compatibility wrappers.
- Reuse the existing F:-side Ninja build tree and compiler cache.
- Run the changed-scope command after each coherent edit batch, not after each
  line-level change.
- Run the full `windows-release` build and broader CTest suite only as a
  milestone, integration, or release gate.

## Scope and failure semantics

- `requires_configure=true` means CMake configuration changed. Reconfigure the
  existing build tree before executing the focused loop.
- `release_gate_required=true` means the scoped result is not the final release
  evidence. Run the canonical Windows Release gate separately.
- A warning or unresolved exact target is fail-closed; the planner does not
  fall back to a guessed broad target.
- A changed module without a direct test-target mapping selects only
  `kind:focused` CTests labeled for that module.

## Validation

```powershell
python -m pytest -q tests/test_plan_changed_scope.py
pwsh -NoProfile -File scripts/run-changed-scope.ps1 `
  -BuildDir F:\CopilotSessionBuilds\ThemisDB `
  -PlanOnly
```
