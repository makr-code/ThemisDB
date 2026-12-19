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

# GitHub CI/CD Architecture

## Purpose

This document is the operator-facing overview of the current ThemisDB CI/CD
system. The complete inventory is canonical in
[`.github/WORKFLOW_REGISTRY.md`](../.github/WORKFLOW_REGISTRY.md); authoring,
security, trigger, and permission rules are canonical in
[`.github/WORKFLOW_GUIDELINES.md`](../.github/WORKFLOW_GUIDELINES.md).

The repository does not use the historical `feature-ci.yml`,
`develop-ci.yml`, `release-ci.yml`, `hotfix-ci.yml`, or `main-ci.yml`
layout. Current branch and release work targets `develop` and the canonical
edition branches defined in
[`BRANCHING_STRATEGY.md`](../BRANCHING_STRATEGY.md).

## Audit Snapshot

Repository inventory measured on 2026-12-19:

| Metric | Current state |
|---|---:|
| YAML workflow files in `.github/workflows/` | 104 |
| Workflow-call entry points | 26 |
| Top-level job declarations | 411 |
| Lines across workflow YAML | 42,909 |
| `pull_request` workflows | 31 |
| `push` workflows | 16 |
| Scheduled workflows | 41 |
| Manual workflows | 77 |
| `workflow_run` consumers | 7 |
| Files containing direct CMake/CTest text | 38 |
| Local reusable-workflow call sites | 49 |

The most recent 100 GitHub runs queried on 2026-12-19 contained 43 successes,
27 failures, 10 cancellations, 4 skips, and 16 runs without a final
conclusion. This is a bounded operational sample, not a release-readiness
decision: it includes PR branches, releases, maintenance runs, and expected
event chains.

The initial GitHub workflow API inventory returned 124 active entries. Ten
confirmed stale paths were disabled after branch-content, Ruleset, and run
history checks. The current state is 113 active entries: 104 local workflow
paths, five superseded paths awaiting post-merge cutover, and four
platform/dynamic entries. This document does not claim that every active API
entry executes.

The publication Environments are now configured with at least one required
reviewer, custom deployment branch policy, and `develop` as the only allowed
branch. The reusable approval policy still queries the selected Environment
before dispatch and fails closed on missing or weakened protection, so
configuration drift cannot silently restore an unreviewed publication path.

## Target Operating Model

The CI/CD goal is maximum useful automation with minimum redundant compute:

1. Start only work affected by the exact change.
2. Prefer one producer and multiple consumers over parallel full builds.
3. Reuse a prior build artifact only when its identity is compatible.
4. Use compiler and dependency caches to accelerate real rebuilds, not to
   replace artifact-level reuse.
5. Rebuild only the smallest incompatible or missing lane.
6. Preserve release, security, and human-approval boundaries.
7. Expose cache misses, skipped reuse, cancellations, and fallback rebuilds in
   the run summary instead of silently hiding them.

### Artifact Identity Contract

An artifact is reusable only when the producer and consumer record compatible:

- source commit SHA;
- target branch and edition;
- operating system, architecture, and runner/toolchain;
- CMake preset and effective configuration digest;
- dependency lock or vcpkg revision/triplet;
- build type and package/distribution scope;
- package manifest and SHA-256 digest.

Compiler-cache and dependency-cache keys use the same relevant identity, with
source-content fingerprints where needed. A cache hit is not evidence that a
package artifact is reusable; a validated artifact is not evidence that a
consumer's independent runtime or policy gate passed.

## Current Layered Flow

```mermaid
flowchart TD
    PR["Pull request / affected paths"] --> G["Policy and PR gates"]
    DEV["develop push or schedule"] --> M["Build: Mainline"]
    M --> BM["Release build matrix"]
    M --> VG["Reusable validation gates"]
    M --> N["Release: Nightly"]
    M --> P["Release: Packaging"]
    P --> A["Approval and downstream consumers"]
    A --> D["Docker / WinGet / Linux / Windows"]
    S["Schedule or targeted security trigger"] --> SEC["Security and compliance"]
    O["Schedule / workflow_run"] --> MAINT["Maintenance and governance"]
```

### Pull-request gates

PR workflows provide path-scoped policy, metadata, registration, security,
size, edition, runtime, benchmark, module, and documentation checks. A shared
`gate-pr-core.yml` entry point owns the release-critical test lane and delegates
selected work to reusable workflows.

Required checks must be configured separately in GitHub branch protection.
Repository YAML proves available and intended checks, not that a specific check
is currently required.

### Mainline producer

`build-mainline.yml` is the scheduled and `develop`-push producer. It calls:

- `release-build-matrix.yml` for package-producing platform lanes;
- `reusable-mainline-validation-gates.yml` for CTest, benchmark, and macOS
  kqueue validation.

The release matrix is the sole runtime/package build producer. Mainline no
longer starts a fast-compile job and a second Linux runtime build after the
matrix completes. CTest and benchmark lanes remain separate because they use
different build profiles and produce independent validation evidence. The
producer retains manifests and commit-linked package/test evidence for
downstream consumers.

Privileged `workflow_run` consumers restore caches for reuse but cannot save
new cache entries. Push/manual producers remain the trusted cache writers.
Final release packages receive GitHub build-provenance attestations and are
verified with `gh attestation verify` before publication.

Current live cache measurement (2026-12-19): 38 entries, 7.265 GiB total,
72.6% of the default 10 GiB repository cache budget. The two largest entries
are CMake snapshots of 3.69 GiB (Linux ARM64) and 2.38 GiB (Linux AMD64); no
tracked entry has reached the seven-day unused-cache eviction risk window.
Use `tools/ci/report_ci_cache_metrics.py` to refresh this measurement.

Windows CTest is scoped by event: push/manual Mainline builds
`themis_release_critical_tests` and runs the `release_critical` label; the
scheduled Mainline retains the full Windows inventory. Both scopes disable
on-demand CTest builds and publish commit-linked artifacts.

Windows compiler caching now persists across the split dependency-preparation
and compile lanes. The prepare job restores the newest lane-compatible cache;
the consume/build job saves the post-compile cache under a new
`-compile-<run>-<attempt>` key. Run summaries report cache backend, compiler
requests/hits/misses/rate, dependency-cache state, and restored vcpkg archive
count.

### Packaging and nightly consumers

`release-mainline.yml` and `release-nightly.yml` react to successful Mainline
completion. Their first choice is validated Mainline output. When output is
absent or incompatible, they perform the explicitly documented fallback build;
that fallback must remain visible and auditable.

`release-mainline.yml` is the canonical packaging orchestrator. Docker, WinGet,
Linux, and Windows workflows are downstream consumers and must not create a
competing artifact identity. Their maintainer commands are routed by one
`release-publication-approval.yml` event workflow and the shared
`reusable-release-approval-comment-gate.yml`.

### Security, maintenance, and governance

Security and governance jobs use scheduled, manual, or narrow PR triggers.
Heavy scans, fuzzing, penetration-test cadence, coverage, documentation
generation, issue synchronization, and CI-health reporting should not run on
every PR synchronization unless changed paths make that check necessary.

## Resource-Use Rules

| Resource decision | Current rule |
|---|---|
| PR build scope | Select affected targets and modules; do not build every target by default. |
| Mainline build | Produce canonical platform/package evidence once per compatible source/configuration. |
| Release/nightly | Reuse exact Mainline artifacts first; rebuild only missing or incompatible lanes. |
| Specialized benchmark/GPU/LLM | Separate scheduled/manual lane unless a narrow PR contract requires a smoke check. |
| Compiler cache | Use lane-keyed `sccache` for C/C++ rebuild acceleration. |
| Dependency cache | Key on OS/architecture/toolchain/triplet/dependency revision/configuration. |
| Workflow concurrency | Cancel superseded PR runs; do not cancel active release, security, or dispatch jobs. |
| Approval | Artifact admission, operation authorization, and publication remain separate. |

## Known Complexity Risks

1. **Scale:** 104 YAML files, 42,909 lines, and 411 jobs exceed the size at
   which manual inspection alone is reliable.
2. **Remote cutover drift:** ten confirmed stale paths are now disabled;
   removed local approval/file-size workflows remain active remotely until the
   corresponding code reaches `develop` and the final inventory is rechecked.
3. **Remaining event boundaries:** `push`, `pull_request`, and
   `pull_request_target` still serve distinct purposes and require contract
   tests so validation, post-merge mutation, and safe PR reads do not merge.
4. **Repeated orchestration:** Mainline, release, nightly, benchmark, and
   specialized build workflows still contain independent build decisions.
5. **Large workflows:** several workflows exceed 1,000 lines and concentrate
   build, policy, reporting, and publication concerns.
6. **Schedule concentration:** exact cron collisions and top-of-hour starts
   were removed; the next optimization step is measuring overlapping runtime
   windows and queue time.
   Twenty-eight workflows still contain no `timeout-minutes`.
7. **Registry ambiguity:** the inventory contains historical redesign prose
   and duplicate explanatory rows; workflow counts must be generated, not
   maintained by hand.
8. **Dynamic transitivity:** seven `workflow_run` consumers make outcome
    changes in one producer affect packaging, diagnosis, release evidence,
    and wiki publication.

## Controlled Simplification Sequence

No workflow retirement or trigger change is implied by this documentation.
The next optimization phase should proceed in this order:

1. Establish a generated inventory of local files, GitHub workflow entries,
   required checks, event graph, job durations, and artifact producers.
2. After merge, disable the five superseded remote workflow paths removed by
   this change and rerun the live/local inventory diff.
3. Route remaining direct CMake/CTest setup through the reusable build engine
   unless a documented hardware or tooling exception applies.
4. Normalize artifact manifests and make consumer fallback decisions machine
   readable and visible in summaries.
5. Stagger or consolidate schedules after measuring runner contention and
   duration.
6. Delete only after two or more compatible green runs and owner sign-off.

## Local Validation

Run the smallest applicable checks before workflow changes:

```powershell
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode lint -Workflow .github/workflows/<workflow>.yml
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode dryrun
python tools/ci/check_workflow_boundaries.py --all
python tools/ci/check_workflow_fail_open.py
```

Remote event behavior, branch protection, OIDC, environments, secrets,
runner capacity, and registry publication cannot be proven by local lint
alone. Remote GitHub settings and retained run/artifact evidence remain
separate validation surfaces.
