---
Author: "ThemisDB Team"
Created: "2026-10-09"
Last Updated: "2026-12-30"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# Workflow Optimization Contract

## Scope

This document converts the 2026-12-19 CI/CD audit into a staged optimization
contract. It describes the target state for later workflow edits; it does not
disable, delete, or simplify a production workflow by itself.

Canonical references:

- [`.github/WORKFLOW_REGISTRY.md`](../WORKFLOW_REGISTRY.md) — complete inventory;
- [`.github/WORKFLOW_GUIDELINES.md`](../WORKFLOW_GUIDELINES.md) — normative
  trigger, concurrency, permissions, and validation policy;
- [`docs/CI_CD_WORKFLOWS.md`](../../docs/CI_CD_WORKFLOWS.md) — operator
  overview and current topology;
- [`RELEASE_STRATEGY.md`](../../RELEASE_STRATEGY.md) and
  [`BRANCHING_STRATEGY.md`](../../BRANCHING_STRATEGY.md) — release and branch
  authority.

## Measured Baseline

The local source tree contains 114 workflow YAML files with 427 jobs and
44,364 lines. The trigger graph includes 30 PR workflows, 15 push workflows,
45 scheduled workflows, 81 dispatch workflows, 28 reusable entry points, and
9 `workflow_run` consumers. No workflow accepts both `push` and
`pull_request`; validation and post-merge paths are now separated.

The checked-in job-outcome manifest covers all 114 workflows and 427 jobs.

The initial GitHub API inventory returned 124 active entries on 2026-12-19.
Ten confirmed stale paths were then disabled. That remote inventory is retained
as historical cutover evidence; the checked-out source inventory is now
114 workflows and must be rechecked remotely before publication-state claims.

## Optimization Objective

Automate as much release, validation, and operational work as possible while
minimizing runner time and duplicate builds.

Required ordering:

1. affected task and path selection;
2. exact compatible artifact reuse;
3. dependency/compiler cache reuse;
4. partial rebuild of missing or incompatible work;
5. full rebuild only when identity, trust, or correctness requires it.

Artifact reuse is preferred over build-cache reuse because it avoids the
configure/compile step entirely. Cache reuse remains essential for legitimate
rebuilds.

## Compatibility Fingerprint

Every reusable build artifact must be linked to:

```text
source_sha
+ branch_or_ref
+ edition
+ platform
+ architecture
+ compiler/toolchain
+ triplet
+ preset/configuration_digest
+ build_type
+ dependency_lock
+ package/distribution_scope
```

The producer must provide a manifest and SHA-256 digest. Consumers must fail
closed when the requested identity is ambiguous. A documented fallback build
must be scoped to the missing platform, architecture, target, or test set.

## Target Topology

### Layer 0: fast policy and routing

- Detect changed files and affected modules.
- Run deterministic metadata, file-boundary, license, and workflow-policy
  checks.
- Emit one explicit lane plan: required jobs, reusable artifact candidates,
  cache identities, and intentionally skipped work.

### Layer 1: canonical build producer

- `build-mainline.yml` remains the default `develop` producer.
- `release-build-matrix.yml` and `reusable-cmake-build.yml` remain the
  parameterized build mechanisms unless a reviewed hardware exception applies.
- Identical platform/edition/build-profile work is built once.
- Push revisions cancel only superseded Mainline push evidence; protected
  scheduled evidence uses a separate concurrency group and is not cancelled.
- Serialized maintenance queues may cancel stale queued reconciliations when
  the worker recomputes complete state idempotently.

### Layer 2: task-specific validation

- PR validation builds only affected CMake targets and runs registered,
  label-scoped CTest selections.
- Specialized GPU, LLM, sanitizer, and benchmark lanes remain isolated and
  scheduled/manual unless their narrow PR smoke contract is justified.
- A workflow cannot independently reconstruct a task-specific lane if a
  canonical reusable input or artifact contract can express it.

### Layer 3: packaging and publication

- Nightly and packaging consumers first use compatible producer artifacts.
- Independent Marketplace producers remain change-aware: a scheduled run may
  validate source identity but must skip package/publication work after an
  unchanged successful source revision.
- Publisher CLIs and transitive tooling are installed from the committed
  lockfile in the minimum-permission publication job.
- The reusable build contract separates Build, Validation and Package phases.
  A failed validation cannot suppress packaging or the upload of an already
  successful platform package; consumers still require package identity and
  runtime evidence before publication.
- Releases have one canonical manifest and package identity.
- Docker, WinGet, Linux, and Windows delivery consume rather than rebuild the
  canonical package set.
- Release documentation stays version-aligned: Windows packages retain the
  canonical root docs, WinGet embeds release notes or a matching
  `CHANGELOG.md` section, Docker images carry the same root docs, and the
  Docker Hub README updates only after signed image publication.
- Approval gates authorize publication; they do not duplicate build logic.

### Layer 4: security, maintenance, and observability

- Security and maintenance remain separate from release runtime performance.
- Schedules are staggered and consolidated after duration analysis.
- Health reporting is read-only by default and issue/label mutation remains
  job-scoped and idempotent.

### CI feedback and mutation routing

- CI checks and `$GITHUB_STEP_SUMMARY` remain the primary signal. PR comments
  contain only actionable failures attributable to the change.
- `status-flags-and-issues` is the canonical mutation router for Issue, comment,
  label, recovery, and Draft-PR operations. It provides fingerprinting,
  occurrence thresholds, idempotent marker updates, and dry-run behavior.
- `develop` Issues are created only after the configured number of matching
  failures. A recovery closes an Issue only after three consecutive successes
  unless the caller supplies a stricter threshold.
- Automated PRs are Draft-only and use one stable branch and marker per domain,
  so a newer run updates the same PR instead of accumulating open PRs.
- Existing direct mutations are temporary, owned exceptions in
  `tools/ci/ci_feedback_legacy_allowlist.json`; CI rejects new or stale
  exceptions and enforces removal targets for the remaining legacy surface.

### Build telemetry adapter

- Every direct `cmake`, `ctest`, `ninja`, or `cpack` build path enables the
  transparent `.github/actions/build-telemetry` adapter. The canonical
  reusable CMake pipeline enables it as well, in addition to its native cache
  and phase-duration accounting.
- The adapter records per-command duration, working directory, exit status,
  arguments, and sccache request/hit/miss metrics in the job summary and a
  bounded JSONL file under `RUNNER_TEMP`.
- `check_build_telemetry_policy.py` fails when a direct build job lacks the
  adapter, so new build lanes cannot silently omit telemetry.
- Release binaries compile the in-process low-overhead cycle/metrics adapters by
  default through `THEMIS_ENABLE_CYCLE_METRICS=ON` and
  `THEMIS_ENABLE_METRICS_EXPORT=ON`. This is local runtime instrumentation and
  does not enable outbound OpenTelemetry tracing; detailed, GPU, and PMU
  instrumentation remain explicit opt-ins.

## Acceptance Criteria for Later Changes

Each optimization change must prove:

1. **Scope:** only the affected lane or consumer behavior changed.
2. **Identity:** artifact/cache compatibility is explicit and fails closed.
3. **No duplicate work:** retained metrics show lower or equal job count,
   compile count, or runtime for the same source/configuration.
4. **Fallback:** a miss or incompatibility rebuilds only required work and is
   visible in `$GITHUB_STEP_SUMMARY`.
5. **Evidence:** manifest, checksum, CTest, or package evidence remains linked
   to the exact source SHA.
6. **Security:** permissions and approval boundaries are unchanged or reduced.
7. **Rollback:** a changed consumer can be returned to the prior producer
   without changing artifact identity or publication semantics.

## Prioritized Backlog

| Priority | Candidate | Gate before change |
|---|---|---|
| P0 | Generate registry and workflow-call graph from source | Compare generated output with 114-file inventory |
| P1 | Normalize Mainline, Nightly, and Packaging artifact reuse and fallback reporting | Producer/consumer contract tests |
| P1 | Route remaining eligible direct CMake/CTest jobs through the reusable build engine | Hardware/tooling exception review |
| P2 | Split oversized mixed-responsibility workflows into reusable policy/build/report stages | No increase in top-level entry points without owner approval |
| P3 | Retire deprecated or unused lanes | At least two reviewed comparable green runs plus branch-protection audit |

## Completed P0/P1 Remediation (2026-12-19)

- Governance phase and merge checks now call the canonical
  `tier0_gate_validator.py`.
- Release packaging has one explicit dispatch staging contract; publication
  remains behind `release-mainline-approval.yml`.
- Mainline cache cleanup no longer uses an unclassified `|| true`.
- The two incompatible file-size gates and allowlists were replaced by
  `gate-pr-file-size.yml` plus `reusable-pr-file-size.yml` and the canonical
  `repo_artifact_policy.py`.
- Seven validation workflows no longer execute the same lane on both push and
  pull request. Housekeeping no longer has an inert regular `pull_request`
  trigger; its safe PR reads remain on `pull_request_target`, while post-merge
  label and milestone writes retain the `push` path.
- Ten confirmed stale remote workflows were disabled on 2026-12-19 after
  verifying they are absent from `develop`, have no Ruleset required-check
  dependency, and last ran as failures.
- Four downstream approval wrappers were replaced by one event router,
  `release-publication-approval.yml`, while target-specific labels, commands,
  environment selectors, dispatch inputs, and the shared reusable policy remain intact.
- Every directly executing workflow job now has a `timeout-minutes` budget.
  `tools/ci/check_workflow_timeouts.py` classifies light status/summary jobs,
  normal gates/maintenance, release operations, and heavy build/security
  lanes, while preserving existing budgets.
- The deprecated `codeql.yml` no-op stub was removed; `security-codeql.yml`
  remains the sole local CodeQL workflow.
- `tools/ci/analyze_workflows.py` now generates the complete 114-workflow
  inventory, including timeout budgets, and three unreferenced composite
  actions (`setup-python-script`, `capture-build-errors`,
  `manage-governance-issue`) were retired in favor of canonical tools/actions.
- All 114 workflows now have an explicit concurrency contract. The Mainline
  validation and status-projector reusables use source-run/ref-stable grouping
  with cancellation disabled to preserve running evidence.
- Mainline push and protected/scheduled runs use separate concurrency groups;
  push runs cancel superseded work while protected evidence remains queued with
  supported concurrency semantics.
- Documentation maintenance uses one reusable Python toolchain action. Daily
  schedule runs execute only lightweight context/hygiene checks; full scans,
  mutation preparation and Doxygen extraction are weekly or explicitly
  dispatched.
- DevDB build and publication share `setup-devdb-vsix`, but remain separate jobs.
  Publication is limited to a changed VSIX payload and reuses the committed
  npm lockfile in the minimum-permission OIDC job.
- All manually dispatchable workflows with repository/external side effects
  now default to `dry_run: true`: governance, supply-chain, developer diary
  publication, and DevDB Marketplace joins the existing side-effect entry
  points. Manual validation-only workflows remain read-only and do not need a
  redundant dry-run switch.
- Housekeeping's three Monday schedules were collapsed into one run; one
  schedule now executes labels, milestones, and closure recommendations once
  instead of repeating all three jobs three times.
- Scheduled Nightly publication is explicitly dispatched by the Mainline
  package gate after packaged-runtime evidence succeeds. It reuses the exact
  package and evidence artifacts by source run identity, while unrelated
  long-running full-suite CTest and benchmark evidence remains independent.
  Push Mainline events no longer create skipped-only Nightly workflow runs.
- Nightly package, checksum, SBOM and provenance assets are immutable admission
  artifacts. Mainline later appends a build-numbered evidence JSON and managed
  release-body status for CTest/benchmark outcomes, so failed or incomplete
  evidence is explicit without replacing the shipped binary identity.
- Privileged `workflow_run` release consumers other than Nightly restore
  existing caches but set `cache_write_enabled=false`; reusable cache saves are
  therefore read-only for the untrusted downstream event while trusted
  producers remain cache writers.
- Every external publication boundary uses an owner-only Environment with
  administrator bypass disabled. The final job verifies the exact owner
  reviewer policy before publishing. Wiki staging is uploaded first and the
  protected `wiki-production` job pushes that immutable artifact directly,
  removing the prior issue-comment and tracking-issue workflows.
- Canonical release packages receive SLSA build-provenance attestations and
  `gh attestation verify` succeeds before publication.
- Release lanes emit source/binary identities for Windows PE, Linux ELF, and
  macOS Mach-O outputs. Packaging signs the consolidated provenance and
  checksum files with GitHub OIDC Sigstore and verifies them before
  publication, independent of platform-native signing credentials.
- All 49 scheduled entries now use non-zero start minutes in addition to
  unique cron expressions, avoiding GitHub's documented top-of-hour load.
- Workflow-level permissions are read-only repository-wide; publish, scan,
  attestation and tracker writes are scoped to the mutating job. A security
  policy checker enforces this plus privileged-cache and release-attestation
  rules.
- Live cache metrics on 2026-12-21 exposed 57 caches totaling 12.58 GB. Three
  dependency snapshots alone occupied about 9.7 GB: one ARM64 snapshot and two
  Windows vcpkg snapshots. The 194-byte `sccache-gpu` entry confirmed that a
  local-cache archive is the wrong transport when the active sccache backend
  is remote.
- CMake dependency/compiler snapshots use one daily immutable restore identity
  per lane and restore older compatible snapshots by prefix. A changed content
  fingerprint is saved to an incremental timestamped write key. Exact unchanged
  restores create no snapshot, while completed work from a failed build remains
  reusable. Dependency identities still exclude source SHA and `github.run_id`.
  Mainline Linux AMD64, Linux ARM64, and the Windows compile consumer use
  sccache's GitHub Actions cache backend directly through
  `SCCACHE_GHA_ENABLED` and `mozilla-actions/sccache-action`. Windows dependency
  preparation remains local because it builds vcpkg prerequisites separately;
  the package archives are still transported by the verified Windows
  dependency snapshot. The installed vcpkg version does not expose an `x-gha`
  binary source, so inventing that provider would fail the workflow rather than
  improve hits.
- Five read-only `status-mainline-*` projectors convert exact job outcomes from
  completed Mainline runs into distinct badges for three platform lanes, CTest
  and benchmarks. Their reusable API reader is fail-closed on missing or
  non-success job conclusions, but does not rerun builds or cover macOS kqueue.
- Docker release platform builds still read legacy per-ref lane scopes but
  write only the architecture/model shared scope. This removes duplicate
  full-scope BuildKit exports that were the dominant cache-quota consumer.
- Manual `release-mainline.yml` dispatches expose a single `scope_profile`
  choice for standard, Linux-only, Windows-only, ARM64-only, or custom scope.
  Custom exposes the existing matrix selectors; presets avoid contradictory
  OS/architecture combinations in routine operator use.
- Nightly Docker no longer forces a base-image pull on a digest-pinned
  Dockerfile. BuildKit can use the shared cache directly while the existing
  runtime no-cache filter still refreshes the production layer.
- Docker release platform and nightly producers already use BuildKit's native
  `type=gha` backend. The three DAST jobs now share one Community AMD64 scope,
  avoiding repeated cold image builds without sharing cache across incompatible
  targets.
- Security scanner and governance multi-schedule workflows are now routed by
  `github.event.schedule`: weekly scanners and daily/weekly/quarterly
  governance jobs no longer execute on every cron of the same workflow.
- Mainline's post-matrix fast-compile and duplicate Linux runtime jobs were
  removed. The release matrix is the sole package/runtime producer; test and
  benchmark jobs remain because their build configurations and evidence are
  distinct.
- `gate-pr-rag-security.yml` and `gate-pr-rag-version.yml` now call
  `reusable-cmake-build.yml`; their target-help and CTest-registration checks
  remain fail-closed. `tools/ci/generate_cmake_reuse_audit.py` and the
  checked-in CSV cover all 114 workflows.
- Mainline Linux and Windows CTest are event-scoped: `release_critical` for
  push/manual runs and the full inventory for scheduled evidence. Push Mainline
  benchmarks build only canonical Wave A aggregate targets; scheduled Mainline
  retains every eligible benchmark. The benchmark runner uses sccache's
  GitHub-backed compiler cache rather than persisting CMake object trees. The
  Windows consume job
  uses the GHA-backed compiler cache so post-compile results do not depend on a
  3 GB dependency-prepare snapshot. Reusable build summaries expose dependency
  state and compiler/vcpkg cache metrics.
- Exact cron collisions were removed across the 40 scheduled workflows.
  Coverage, GPU, DevDB, Security, Docs, and Governance jobs now use distinct
  windows; the redundant Wiki-PR-Gate schedule was removed because it already
  follows upstream `workflow_run` events. A contract test prevents exact cron
  reuse.
- Docker, WinGet, Linux, and Windows workflows now target a shared protected
  publication Environment gate. The reusable approval policy is designed to
  verify required-reviewer protection and fail closed on drift; the actual
  reviewer, branch and wait-timer settings remain remote evidence.
- `packaging/PUBLISHING_METADATA.json` centralizes GitHub, Docker Hub and
  WinGet publishing fields. The validator is invoked by the PR policy and
  release preflight path; a release caller must render the exact version and
  the actual external publication remains behind the Environment gate.

## Anti-Patterns

- A cache hit reported as a successful release-artifact validation.
- Rebuilding the complete release matrix for one missing platform.
- Running heavy benchmark, GPU, or sanitizer work on every PR event.
- Two workflows producing package sets with the same logical identity.
- Manual dispatch defaults that can publish without an explicit dry-run exit.
- Disabling a gate before proving that an equivalent required check exists.
- Workflow consolidation that reduces file count but increases jobs, runtime,
  or authorization scope.

## Measurement

For each candidate change, compare the same revision and compatible runner
class:

- workflow count and trigger executions;
- queue time, compile time, test time, packaging time, and total duration;
- configured versus built CMake target count;
- cache restore/save size and hit rate;
- artifact-download bytes and reuse rate;
- fallback rebuild count and affected scope;
- cancellation count for superseded PRs;
- failure rate and time-to-signal;
- permission scopes and publication decisions.

Do not report speedup from different toolchains, dependency revisions, or
partial workloads. Missing retained evidence is `execution-unavailable` or
`execution-stale`, not `pass`.

## Local and Remote Verification

```powershell
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode lint
pwsh -NoProfile -File ./scripts/test-github-actions-local.ps1 -Mode dryrun
python tools/ci/check_workflow_boundaries.py --all
python tools/ci/check_workflow_fail_open.py
```

After local validation, use a manual dispatch or a controlled PR to verify
event routing and artifact reuse. Branch protection, required checks,
environments, OIDC, hosted runner behavior, external registry publication, and
GitHub-managed dynamic workflows require remote evidence.
