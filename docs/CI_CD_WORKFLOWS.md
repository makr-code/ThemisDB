---
Author: "ThemisDB Contributors"
Created: "2026-04-06"
Last Updated: "2027-01-02"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2; current update model unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend for the current update is not verifiable from final document text alone.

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

Repository inventory generated on 2026-12-30:

| Metric | Current state |
|---|---:|
| YAML workflow files in `.github/workflows/` | 114 |
| Workflow-call entry points | 28 |
| Top-level job declarations | 427 |
| Lines across workflow YAML | 44,364 |
| `pull_request` workflows | 30 |
| `push` workflows | 15 |
| Scheduled workflows | 45 |
| Manual workflows | 81 |
| `workflow_run` consumers | 9 |
| Files containing direct CMake/CTest text | 48 |
| Local reusable-workflow call sites | 70 |

The most recent 100 GitHub runs queried on 2026-12-19 contained 43 successes,
27 failures, 10 cancellations, 4 skips, and 16 runs without a final
conclusion. This is a bounded operational sample, not a release-readiness
decision: it includes PR branches, releases, maintenance runs, and expected
event chains.

The generated source inventory is authoritative for the checked-out revision:
114 workflows and 427 jobs. The previous GitHub API inventory is historical
cutover evidence and is not treated as proof of the current remote registry.

## Runtime Audit 2027-01-01

The latest bounded sample covers 120 GitHub runs: 58 succeeded, 27 were
skipped, 16 required action/approval, 9 failed, 7 were cancelled, and 3 had no
final conclusion at observation time. These counts are operational signals,
not release-readiness evidence.

The latest fixes address four concrete failure classes:

- missing oneTBB, Protobuf, and GTest development dependencies in specialized
  lanes;
- stale or unmigrated test call sites in Mainline and coverage;
- Windows package paths being compared as if they were POSIX paths in Nightly;
- Wave B compiler-cache writes racing under one exact cache key. Configuration
  now restores only; compiler-producing jobs use distinct source-fingerprinted
  save keys and share a runner/architecture restore prefix.

Scheduled Mainline remains intentionally broad and therefore long: the current
scheduled run exceeded five hours and the preceding completed run took 543.9
minutes. The optimized push/manual profile remains scoped to release-critical
tests and Wave A benchmarks. Skipped Mainline status projectors are expected
event-chain results, not successful build evidence; actual package publication
continues to require exact-run package identity and runtime evidence.

The live job count includes five `status-mainline-*` projectors and their
reusable job. The checked-in outcome manifest covers the same 114 workflows and
427 top-level jobs and is drift-gated by the PR policy.

The 2027-01-02 failure batch exposed seven concrete contract gaps:

- Linux Mainline lacked the canonical scraper URL-policy implementation in the
  network module, while Windows Mainline exceeded MSVC's 65,535-entry
  import-library limit for the shared storage module.
- Wave B executed the Phase 4 benchmark from an obsolete path instead of the
  configured global `bin/` output directory.
- Docker OCI label generation passed shell-escaped quotes into `jq` and
  malformed the multi-line GitHub output delimiter.
- The SOC 2 Docker context omitted the pinned public `llama.cpp` submodule.
- The SBOM checker treated a first-party Rust crate without a purl as a C++
  dependency because it did not inspect Syft language/type metadata.
- The Windows Microsoft C++ analysis job enabled LLM but did not install oneTBB.
- Release matrix summaries considered an all-missing package matrix a runtime
  success; Nightly is now dispatched only when at least one package and one
  packaged-runtime evidence artifact exist.

Four orphan root benchmark copies with registered canonical module copies were
removed rather than registered a second time. CMake/CTest benchmark coverage
must remain 100% for canonical sources.

The first rerun then exposed two fixture-bound failures: route authorization
tests relied on HttpServer's operator-provisioned production audit anchor, and a
header-only distributed-knowledge benchmark linked the entire runtime graph.
The tests now inject a scoped non-chained audit logger, while the DK benchmark
links only Google Benchmark and retains production code as a header-only
contract input. These failures remain test/fixture evidence rather than
fail-open runtime exceptions.

Post-merge gates found two further fixture migrations required by fail-closed
production contracts: utility audit tests still constructed `AuditLogger`
without its PKI signer, and TinyLlama inference tests did not supply the exact
digest-pinned placement request required by `ILLMPlugin::loadModel()`. The
fixtures now provide those host-owned dependencies; `EmbeddedLLM::Config`
forwards the supplied placement request unchanged instead of synthesizing or
weakening admission.

The RAG embedding-version and tenant-isolation reusable CMake gates now install
oneTBB explicitly because their diagnostic CMake profiles enable LLM by
default. Specialized lanes must declare every strict dependency; enabling a
module through profile defaults is not an implicit system-package contract.
Their Ubuntu yaml-cpp CONFIG package may export the historical `yaml-cpp`
target, so CMake normalizes it to the canonical `yaml-cpp::yaml-cpp` target
before Agent Skills is admitted.

Downstream publication workflows target named protected Environments and the
reusable approval policy is designed to query the selected Environment before
dispatch and fail closed on missing or weakened protection. The required
reviewer, deployment-branch and wait-timer settings are GitHub-side state and
must be verified remotely; repository YAML alone does not prove them.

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
    BM --> N["Release: Nightly (scheduled package-gate dispatch)"]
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
downstream consumers. Its concurrency group allows up to 100 pending runs
instead of replacing an earlier pending run; additional runs can still be
cancelled if the queue fills, and manual cancellation remains possible.

Five read-only `workflow_run` projectors consume completed Mainline job
results: Linux AMD64, Linux ARM64, Windows AMD64, Linux+Windows CTest, and
benchmarks. They require exactly one match for every configured job regex and
fail on missing or unsuccessful jobs. They do not rebuild, do not cover the
macOS kqueue gate, and are badge/status projections rather than retained
execution evidence.

Privileged `workflow_run` consumers restore caches for reuse but set
`cache_write_enabled=false`, so they cannot save new cache entries. Scheduled
Nightly publication is no longer a `workflow_run` consumer: the package matrix
explicitly dispatches it after runtime evidence exists. Push/manual producers
remain the trusted cache writers. CMake and dependency caches restore
from one daily immutable lane generation and compatible older prefixes. A
content-changed rebuild is saved under an incremental write key, preserving
completed work from a failed build without duplicating an unchanged exact
restore.
Final release packages receive GitHub build-provenance attestations and are
verified with `gh attestation verify` before publication.

Current retained cache measurement (2026-12-21): 97 entries and 8.86 GiB.
BuildKit accounts for 5.94 GiB across 63 entries and Windows vcpkg for 1.32
GiB; this leaves the CMake compiler caches exposed to quota eviction.
Use `tools/ci/report_ci_cache_metrics.py` to refresh this measurement.

Linux and Windows CTest are scoped by event: push/manual Mainline builds
`themis_release_critical_tests` and runs the `release_critical` label; the
scheduled Mainline retains the full inventories. All scopes disable
on-demand CTest builds and publish commit-linked artifacts.

The CTest evidence retention monitor validates the newest successful
`develop` Mainline run instead of requiring the mutable current branch tip to
have completed first. It reports a lagging branch SHA explicitly while still
testing the retained Linux and Windows evidence for expiry.

Mainline benchmark pushes build only the Wave A benchmark aggregates for
server/LLM, query/storage/transaction, and sharding/transaction. Scheduled
Mainline retains the complete eligible benchmark inventory. The benchmark
runner uses the GitHub-backed sccache transport, so cache entries remain
package-sharp at compiler-input granularity instead of archiving CMake object
directories.

Benchmark registration is source-derived and static: migrated root copies are
removed, and module CMake files use explicit source registration so the coverage
audit sees the same target graph as CMake. Google Benchmark parameter cases
consume one `State` iterator path per binary; they do not restart an exhausted
benchmark state for multiple data sizes.

Windows compiler caching now persists across the split dependency-preparation
and compile lanes. The prepare job restores the newest lane-compatible daily
snapshot; the consume/build job may save a changed post-compile snapshot under
an incremental `-compile-<generation>` identity. Exact unchanged restores do
not create another snapshot. Run summaries report cache backend, compiler
requests/hits/misses/rate, dependency-cache state, and restored vcpkg archive
count.

### Packaging and nightly consumers

`release-nightly.yml` is dispatched by a scheduled Mainline only after its
canonical package matrix has successful packaged-runtime evidence. It receives
the exact upstream run ID, run number and source SHA, then downloads and
revalidates the matching package and runtime-evidence artifacts. The long
full-suite CTest, benchmark and macOS evidence jobs remain visible in Mainline,
but do not delay or invalidate a Nightly whose produced packages passed the
runtime gate. Push and manual Mainline runs never create skipped-only Nightly
workflow runs.

The package set is immutable after publication: a retry or later validation does
not replace package, checksum, SBOM or provenance assets. Once CTest and
benchmark jobs finish, Mainline appends a build-numbered
`release-evidence-<tag>.json` asset and a managed release-body section recording
`passed`, `failed`, or `incomplete` per-gate results. A failed full suite
therefore remains visible on the corresponding unstable Nightly instead of
being hidden by the earlier package-admission success.

`release-mainline.yml` still represents the manual, governance-gated regular
release path. Manual Nightly dispatch without a source run performs the
documented fallback build and remains dry-run by default.

`release-mainline.yml` is the canonical packaging orchestrator. Docker, WinGet,
Linux, and Windows workflows are downstream consumers and must not create a
competing artifact identity. Their maintainer commands are routed by one
`release-publication-approval.yml` event workflow and the shared
`reusable-release-approval-comment-gate.yml`. Final external publication is
separately stopped by `reusable-release-publication-gate.yml` at a protected
Environment; the publication job requires `approved=true`.

All externally publishing workflows now use owner-only protected Environments.
The repository owner is the single required reviewer and administrator bypass
is disabled for GitHub Release, Nightly, Docker, WinGet, Linux, Windows, DevDB,
private-edition and Wiki publication. Final publication jobs verify that policy
again before the external write. Wiki publication is direct:
`publish-wiki.yml` builds an artifact, waits in `wiki-production`, and pushes
the approved artifact without an issue or pull request.

`packaging/PUBLISHING_METADATA.json` is the one-source catalog for GitHub
release titles/overview, Docker Hub descriptions/categories/policy, and WinGet
identities/tags. `scripts/release/validate_publishing_metadata.py` validates the
schema and required assets. The release-mainline caller must provide a resolved
version from its identity output; the current caller reference must be verified
because publication must fail rather than silently validate an empty version.

### Security, maintenance, and governance

Security and governance jobs use scheduled, manual, or narrow PR triggers.
Heavy scans, fuzzing, penetration-test cadence, coverage, documentation
generation, issue synchronization, and CI-health reporting should not run on
every PR synchronization unless changed paths make that check necessary.

Dependabot requires every tracked npm `package-lock.json` to have a sibling
`package.json`. Orphan lockfiles must be removed rather than reconstructed
without an active manifest; `tests/test_dependabot_submodules.py` enforces this
boundary. Private plugin submodule credentials remain a separate GitHub
Dependabot repository-access concern.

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

1. **Scale:** 114 YAML files and 427 jobs exceed the size at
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
   Five status-projector wrappers delegate their timeout to the reusable job;
   this must remain covered by the timeout policy.
7. **Registry ambiguity:** the inventory contains historical redesign prose
   and duplicate explanatory rows; workflow counts must be generated, not
   maintained by hand.
8. **Dynamic transitivity:** nine `workflow_run` consumers make outcome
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
python tools/ci/workflow_job_outcomes.py
```

The outcome-manifest command validates all 427 jobs, including every
status-projector job, against `.github/workflow-job-outcomes.json`.

Remote event behavior, branch protection, OIDC, environments, secrets,
runner capacity, and registry publication cannot be proven by local lint
alone. Remote GitHub settings and retained run/artifact evidence remain
separate validation surfaces.
