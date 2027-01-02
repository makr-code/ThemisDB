---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2027-01-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Build/Test/CI/Operations

Datum: 2026-12-31
Status: Active

## CI/CD runtime audit (2027-01-01)

- A bounded sample of 120 GitHub runs from the current observation window
  contained 58 successes, 27 skips, 16 `action_required`, 9 failures, 7
  cancellations and 3 runs without a final conclusion. The skipped Mainline
  component runs are status-projector outputs created by `workflow_run`; they
  consume approximately one second and are not package or test evidence.
- The long pole is scheduled Mainline validation: the current full run exceeded
  five hours and the preceding completed run took 543.9 minutes. It retains the
  full Linux CTest and benchmark inventories as release evidence by design;
  push/manual runs remain scoped. The active GitHub cache was 7.77 GB across
  nine entries, while sccache reported a transient hosted-cache outage and
  correctly fell back to local compilation.
- Current CMake-generation failures were dependency-contract defects, not
  capacity failures: the Wave A CPU lane omitted `libtbb-dev`; benchmark
  runners omitted Protobuf/GTest development packages. Mainline and coverage
  also exposed stale root test copies and incomplete C++ call-site migrations.
- Wave B uses a shared sccache restore prefix by runner OS/architecture and
  source fingerprints for transaction code, tests, and benchmarks. Configuration
  is restore-only; compiler-producing jobs save with distinct job-specific keys
  to avoid concurrent cache writers while reusing restored compiler results.
  CTest remains fail-closed; failed transaction assertions are product
  regressions, not cache or scheduling evidence.
- Mainline produced valid Windows package runtime evidence, but Nightly
  compared Windows artifact paths with `pathlib.Path` on Linux. Backslashes were
  treated as ordinary characters, so MSI and ZIP basenames did not match.
  Runtime evidence paths are normalized to POSIX separators before basename
  comparison; publication still fails unless every package has a successful
  exact-run evidence record.
- The sanitizer run ended with runner shutdown exit 143 rather than a compiler
  or sanitizer finding. This is infrastructure evidence only and must not be
  reported as a sanitizer pass.
- On 2027-01-02, Mainline failed on two link boundaries: the modular network
  target omitted `src/scraper/scraper_config.cpp`, and the Windows shared
  storage module exceeded MSVC's 65,535-entry import-library limit. Windows
  storage is therefore static while other module-platform combinations retain
  their current linkage. Specialized workflow fixes also restored the Wave B
  benchmark `bin/` path, valid `jq` OCI labels, SOC 2 `llama.cpp` initialization,
  Syft language-aware SBOM filtering, and oneTBB for MSVC C++ analysis.
- A release matrix runtime gate cannot report success when no package and
  runtime-evidence artifacts exist. The summary checks both artifact classes
  before Mainline may dispatch Nightly, preventing empty exact-run reuse.
  Obsolete root benchmark duplicates are deleted; canonical module sources stay
  the only registered copies.
- The first PR rerun also found fixture drift: route authorization tests built
  HttpServer without host-owned audit dependencies, so AuditLogger correctly
  failed on the absent external checkpoint anchor. The fixture now injects a
  scoped non-chained logger. The distributed-knowledge gate benchmark is
  header-only and now links Google Benchmark without the unrelated server
  runtime graph, so its JSON result production no longer depends on production
  shared-library initialization.
- Post-merge gates exposed the same migration requirement in audit and LLM
  fixtures: AuditLogger construction now supplies a real PKI signer, and
  `EmbeddedLLM::Config` carries the exact digest-pinned placement request used
  by TinyLlama. Placement admission remains strict and is not reconstructed
  internally from partial convenience settings.
- The RAG embedding-version and tenant-isolation reusable CMake gates install
  oneTBB explicitly. Diagnostic LLM-enabled profiles fail configure rather than
  relying on an implicit developer dependency set.
- System yaml-cpp CONFIG packages that export `yaml-cpp` are normalized to the
  canonical `yaml-cpp::yaml-cpp` target before Agent Skills validation.

## CI/CD topology audit (2026-12-21)

- The local inventory contains 114 workflow YAML files, 427 jobs, and 44,364
  lines. It declares 28 `workflow_call` entry points, 30 `pull_request`
  triggers, 15 `push` triggers, 45 schedules, 81 dispatch triggers and 9
  `workflow_run` consumers; these are additive trigger counts.
- No workflow uses both `push` and `pull_request`; seven duplicate validation
  triggers and one inert Housekeeping PR trigger were removed. After the
  cutover audit, eleven confirmed stale workflows are disabled, five superseded
  local paths remain active until merge, and four platform/dynamic entries are
  active. The remote-path mismatch is a cutover requirement, not execution proof.
- The optimization target is task-scoped automation: exact compatible
  artifacts first, lane-specific dependency/compiler caches second, and only
  the smallest necessary fallback rebuild. Artifact reuse requires matching
  source SHA, branch/edition, platform, architecture, toolchain, dependency
  identity, CMake configuration and package digest.
- [`docs/CI_CD_WORKFLOWS.md`](../../docs/CI_CD_WORKFLOWS.md) is the operator
  overview; [`.github/WORKFLOW_REGISTRY.md`](../../.github/WORKFLOW_REGISTRY.md)
  is the local inventory; and
  [`.github/docs/WORKFLOW_OPTIMIZATION.md`](../../.github/docs/WORKFLOW_OPTIMIZATION.md)
  defines the staged consolidation contract. The audit disabled only confirmed
  stale remote entries and did not alter Rulesets or branch protection.
- P0 correctness remediation is implemented: governance callers reuse
  `tier0_gate_validator.py`, `release-mainline.yml` has no unreachable `push`
  publication branch, Mainline cache cleanup satisfies the fail-open policy,
  and the duplicate file-size lanes now use `reusable-pr-file-size.yml` with
  `repo_artifact_policy.py`. Correctness and trigger semantics preceded
  file-count reduction.
- Four downstream approval wrappers were consolidated into
  `release-publication-approval.yml`; destination-specific labels, command
  families, environments and dispatch inputs remain separate jobs over the
  canonical reusable approval policy.
- Docker, WinGet, Linux and Windows publication workflows target named
  Environments. The shared approval reusable queries the selected Environment
  and is designed to fail closed unless `required_reviewers` contains at least
  one reviewer. Actual reviewer, deployment-branch and wait-timer settings
  remain GitHub-side evidence and are not proven by repository YAML.
- Mainline uses `release-build-matrix.yml` as the sole runtime/package
  producer. The previous post-matrix fast compile and duplicate Linux build
  were removed; CTest/benchmark lanes remain as distinct evidence profiles.
- Push/manual Mainline Linux and Windows CTest are now limited to
  `themis_release_critical_tests` and the `release_critical` label; scheduled
  Mainline retains the full inventories and 90-day evidence.
- Push/manual Mainline benchmarks now build the canonical Wave A aggregate
  targets only; scheduled Mainline retains the complete eligible benchmark
  inventory. The benchmark runner uses GitHub-backed sccache without uploading
  CMake object directories.
- Mainline Linux AMD64, Linux ARM64 and Windows release compilation use
  sccache's GitHub Actions cache backend directly. Windows dependency
  preparation keeps the file-based vcpkg binary snapshot; the installed vcpkg
  revision does not provide an `x-gha` binary source. CMake summaries report
  compiler backend, requests/hits/misses/rate, dependency state and restored
  vcpkg archive count.
- CTest evidence retention validates the newest successful `develop` Mainline
  run and reports branch-tip lag instead of failing while the current SHA is
  still building. Benchmark coverage uses explicit module registration and no
  retained migrated root copies. Wave A CPU fallback execution produces a named
  result for each registered suite and fails on missing binaries/results.
- Scheduled maturity and exit-criteria jobs use `--observe-only` to retain an
  explicit `NOT READY` report without converting ordinary `develop` monitoring
  into a GA gate. Release/RC verification remains fail-closed.
- Mainline modular query no longer owns
  `src/aql/docs_assistant_functions.cpp`. The AQL registration and
  `src/llm/docs_assistant.cpp` implementation are owned by `themis_llm` core.
  Query registration calls back into LLM, so the static query and LLM targets
  declare both dependency edges and CMake repeats the archives for GNU linking.
- Mainline push and protected/scheduled runs use separate concurrency groups
  without unsupported `queue: max`. A scheduled Mainline explicitly dispatches
  Nightly only after the canonical package matrix has successful runtime
  evidence, passing the exact source run ID, run number and commit SHA. Push
  Mainline runs no longer create skipped-only Nightly workflow runs, and
  unrelated full-suite CTest/benchmark tails do not delay an otherwise
  runtime-validated prerelease. After those tails finish, Mainline appends a
  build-numbered evidence JSON and managed release-body status; package,
  checksum, SBOM and provenance assets remain immutable, while failed or
  incomplete CTest/benchmark evidence stays explicit.
- The reusable CMake producer persists compiler/dependency caches after Build
  and before Validation. Build, Validation and Package are separate phases:
  Package runs after a successful Build even if Validation fails, and each
  platform's produced package artifact is uploaded with `always()`. A consumer
  still requires package identity and runtime evidence before publication.
- Documentation maintenance is split by schedule: the daily lane runs only
  AI-context and working-tree hygiene; the weekly lane runs full wiki,
  maturity, alignment, Doxygen and reconciliation work. Repeated Python setup
  is owned by `.github/actions/setup-ci-python`.
- DevDB VSIX build and OIDC publication use the shared
  `.github/actions/setup-devdb-vsix` dependency installer while retaining
  separate build/test/package and publication jobs. The Marketplace publisher
  runs only when the extension payload differs from the last successful
  publication.
- On 2026-12-21 the GitHub cache reached 8.86 GB: 5.94 GB belonged to 63
  BuildKit entries, 1.32 GB to Windows vcpkg, and no reusable CMake compiler
  snapshot survived LRU eviction. The measured Mainline compiler hit rates
  were 14.38% AMD64 and 1.28% ARM64 despite zero non-cacheable calls; this is
  cache absence, not compiler-cache incompatibility.
- CMake dependency restore keys are daily, source-SHA independent and one per
  lane. Content-changed compiler/dependency progress is saved under an
  incremental timestamped key, preserving completed work from failed builds
  without duplicating unchanged exact restores. Local sccache is capped at
  4 GiB. Docker writes one shared architecture/model BuildKit scope and only
  reads the legacy per-ref lane scope. This removes the dominant quota churn
  while preserving older-cache fallback.
- Current CI regression coverage keeps one sccache binary per Linux release
  lane, installs `yaml-cpp` in the Wave A test lane, and resolves Wave B test
  binaries from the generated target-file manifest before building. Benchmark
  coverage accepts only canonical benchmark locations; migrated root copies and
  test-scoped benchmark sources are not retained as parallel registrations.
- Docker release and nightly producers use BuildKit's native `type=gha`
  transport; the three DAST image jobs share one compatible Community AMD64
  scope as well. This prevents repeated cold Docker builds without adding a
  second local cache layer.
- Every directly executing workflow job now has an explicit
  `timeout-minutes` budget; reusable callers remain bounded by the target
  workflow. `tools/ci/check_workflow_timeouts.py` enforces the policy and can
  insert classified 15/60/180/360-minute budgets without changing existing
  limits.
- `workflow_run` release consumers use the release build matrix in read-only
  cache mode while trusted push/manual producers remain cache writers.
- Final release packages are attested with build provenance and verified before
  publication. All 49 scheduled entries now use non-zero start minutes to
  avoid GitHub's top-of-hour queue contention.
- Release provenance is cross-platform: tracked first-party source files are
  inventoried with stable manufacturer-bound UUIDv5 IDs and raw/LF-normalized
  SHA-256; each lane records native PE/ELF/Mach-O binaries from its install
  tree; and `release-mainline.yml` aggregates and Sigstore-signs the exact
  source commit's source, binary, package, and checksum identities. The
  manufacturer GUID is public metadata, never a signing key. Validation checks
  the GitHub Actions OIDC certificate and the GitHub SLSA attestations before
  publication.
- The deprecated CodeQL no-op workflow `codeql.yml` was removed.
  `security-codeql.yml` is the sole local CodeQL producer and remains
  unchanged as the active policy.
- The workflow inventory is generated for all 114 workflows, including
  job timeout budgets, by `tools/ci/analyze_workflows.py`. The unreferenced
  `setup-python-script`, `capture-build-errors`, and
  `manage-governance-issue` actions were retired; tracker mutation remains on
  `status-flags-and-issues`.
- All 114 workflows declare concurrency. Mainline validation uses
  `mainline-validation-${{ github.ref }}` with `cancel-in-progress: false`.
- Mainline separates push and protected/scheduled concurrency groups. New push
  revisions cancel superseded push runs, while protected scheduled evidence is
  not cancelled. The producer does not combine push cancellation with
  `queue: max`, which previously caused post-merge runs to fail before jobs
  were created.
- The RAG security and embedding-version test lanes now use the canonical
  `reusable-cmake-build.yml` while preserving target-help and CTest
  registration guards. `.github/workflows/cmake-reuse-audit.csv` is generated
  across the live 114 workflows by
  `tools/ci/generate_cmake_reuse_audit.py`; the checked-in CSV covers all 114
  workflows, including the five status projectors and their reusable reader.
- Scheduled-workflow collisions were removed without changing job logic.
  The 40 scheduled workflows use unique exact cron slots; the Wiki PR gate now
  relies on its upstream `workflow_run` and manual dispatch, while heavy
  coverage/GPU/security/documentation lanes were moved out of Mainline's
  02:00 window.

## Source development backlog refresh

- `.github/workflows/maintenance-developer-diaries.yml` scans module-owned
  task documents with `scripts/developer_diary_sync.py` and proposes one
  review-only Draft PR for the managed regions of `src/ROADMAP.md`,
  `src/FUTURE_ENHANCEMENTS.md`, and `src/DEVELOPER_DIARIES.md`.
- Issue synchronization now separates concrete autonomous work from historical,
  research, analysis, decision, approval, and representative-hardware packets.
  The latter receive `status:needs-info` and never enter the Copilot coding queue
  until a human supplies implementation-ready acceptance criteria. Copilot-ready
  checkboxes are emitted as one issue with one acceptance criterion; title-only,
  specification/evidence, and multi-wave packets remain human-scoped. Preview
  output is bounded to the first 50 processed candidates and records omitted
  candidates as a count instead of serializing every skipped task. Human-scoped
  bodies carry an explicit scoping gate instead
  of a coding-PR contract and cannot retain a Copilot coding assignment.
- The serialized Copilot Roadmap queue reconciles hourly and on trusted
  `develop` pushes or completed required PR workflows. Stale queued
  reconciliations are cancelled because every run derives the full current
  queue state from GitHub and the implementation is idempotent. Bot-branch
  `pull_request` and `issue_comment` triggers are intentionally not used because
  they can remain `action_required` before any job starts.
- When enabled, Copilot refines up to 20 ROADMAP candidates into source-keyed
  issue proposals using deterministic bounded source snippets and existing
  relative file paths; the CLI receives no tools. Proposals must
  provide an outcome, exact existing affected files, non-goals, acceptance
  criteria, validation and external blockers; ambiguous or multi-PR work must
  set `split_required`. Deterministic validation rejects malformed,
  unreferenced, duplicated or invented-path output as a unit.
- Valid refined issues start with `status:needs-review` and do not enter the
  coding queue automatically. Maintainers explicitly replace that label with
  `queue/roadmap-copilot`; split-required, blocked or omitted proposals retain
  `status:needs-info`. Existing approved queue labels survive idempotent scans.
  The Coding Agent work order extracts the reviewed outcome, acceptance,
  validation, non-goals and external blockers instead of repeating the raw
  roadmap sentence.
- The serialized Copilot Roadmap queue reconciles hourly and advances
  immediately on a coding-agent PR's `ready_for_review` or `closed` event.
  A trusted push to `develop` repeats the reconciliation because Copilot-branch
  pull-request runs can remain `action_required` before any job starts.
  Production checkout is pinned to `develop`; the event is ignored unless the
  PR contains the coding-agent suffix and a `Fixes #` reference. Releasing a
  ready PR's slot and assigning the next priority issue happen in one run.
  Initial dispatch uses `gh agent-task create` with the full issue context;
  active labels are written only after the native task command returns
  evidence, so an assignment failure cannot produce a false delegated state.
  Admission is author-bound: only the repository owner or
  `github-actions[bot]` (the `gh` CLI form `app/github-actions`) may own a queued
  Developer Diary issue; a copied source
  marker plus queue label from another author is fail-closed.
  Queue reads and updates use the scoped Actions token; only the agent-task
  step writes repository secret `THEMIS_TOKEN` into an isolated temporary
  `GH_CONFIG_DIR` via `gh auth login --with-token`, because `gh agent-task`
  rejects a token supplied only as `GH_TOKEN`. Before creation, the queue
  recovers an existing linked Copilot PR and restores delegated labels, preventing
  duplicate sessions after a partial label-update failure. This split keeps
  hourly monitoring healthy when OAuth dispatch credentials fail.
  Open queue issues remain bounded at 100. Closed recovery uses bounded
  delegated-label/assignee queries, so historical closed non-agent issues
  cannot exhaust the live inventory. A closed issue with retained delegated
  state and no linked merged PR is moved to `status:needs-info` instead of
  silently freeing or redispatching the slot.
  Its prompt starts with an exact mandatory PR-body template
  so the five summary fields and exact validation outcomes must be present
  before completion; queue validation remains independent and fail-closed.
  The prompt also grants explicit decision authority to choose the smallest
  repository-consistent best practice without pausing for approval on ordinary
  technical choices; only genuinely external or contradictory blockers require
  human input.
- Roadmap queue dispatch converts issue metadata into a deterministic `DERIVED
  WORK ORDER` before the agent sees the raw issue body. For an existing Draft PR
  without the summary contract, one SHA-keyed continuation comment directs the
  agent to reuse the branch; a complete Copilot comment is materialized into the
  PR body instead of generating another task or leaving the loop waiting. The
  work order and PR contract use the same Research, Plan, TODOs, Execute/Verify,
  and Task Summary phases. Coding Agent status alone cannot release a slot:
  completion additionally requires changed files, no open TODO checkbox,
  actionable Research/Plan/Execution text, and all path-applicable check
  families, including for PRs already marked Ready for review. File Size is
  universal; Core, Docs Metadata, Workflow Guidelines and CodeQL are selected
  from the PR changed-file inventory. A verified completion
  removes active queue labels and sets both `status/ready-to-merge` and
  `status:needs-review`; the queue never merges the PR automatically.
- New queue tasks use the repository custom agent
  `.github/agents/themisdb-roadmap-implementer.agent.md`, whose explicit
  completion contract rejects plan-only and zero-file outcomes. Broad `harden`
  backlog items are routed to human scoping rather than declared autonomous.
  Continuation `@copilot` comments use the maintainer OAuth identity because
  GitHub accepts those steering comments only from users with repository write
  access; `github-actions[bot]` comments are not a dependable substitute.
- `.github/workflows/copilot-setup-steps.yml` is the canonical GitHub Cloud
  Agent setup entry point. It bootstraps vcpkg, restores shared binary/download
  caches, and pre-installs Python and focused build tooling before the agent
  starts. The inert legacy path `copilot-code-review.yml` is removed so one
  setup workflow owns this contract.
- Required workflow completions trigger immediate `workflow_run`
  reconciliation. Failures and merge conflicts receive one SHA-keyed
  `@copilot` recovery comment on the existing PR, while pending and skipped
  checks remain wait states. An incomplete PR-contract is also returned to
  Draft and resumed on the existing branch with the exact missing evidence.
  Check suites use only the latest run per workflow/name, so an older failed
  attempt cannot override a successful rerun. Hourly reconciliation remains
  the fail-safe.
- Copilot setup initializes the pinned optional-development submodules in
  addition to vcpkg. This keeps modular and monolithic validation reproducible
  instead of stopping on missing repository toolchains.
- GitHub supports unattended workflow-start approval through the repository
  Copilot Cloud agent policy **Require approval for workflow runs**. It is a
  separate privileged-workflow trust decision with a documented security
  warning; it does not make merge, review approval, or branch protection
  automatic. Agent Merge can watch failed workflows, conflicts, and review
  feedback, but GitHub documents it as preparation for human review, not as an
  automatic merge gate.
- Module-local documents remain authoritative. The generated files distinguish
  checkbox posture from implementation, execution, acceptance, release and
  security evidence.
- The refresh is deterministic and idempotent; malformed managed markers,
  incomplete scans and invalid link or metadata states fail visibly.
- Canonical operating details are in
  `docs/operations/DEVELOPER_DIARY_SYNC.md` and
  `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`.

## Independent DevDB VSIX Marketplace pipeline

- `.github/workflows/release-devdb-vscode.yml` runs at 06:00 UTC nightly for
  `develop` and supports manual dispatch on `develop`. Ordinary extension
  pushes no longer publish, avoiding Marketplace version/queue churn.
- Before packaging, the workflow locates the latest successful `publish` job
  and compares its source revision with current `HEAD` only below
  `tools/themisdb-devdb-vscode/`. Unchanged scheduled runs and unchanged live
  manual runs skip Node setup, VSIX packaging, artifact upload and Marketplace
  publication. A manual dry-run still builds, tests and validates the package.
- Every successful run executes `npm ci`, `npm run build`, `npm test`, derives a
  runner-local unique Marketplace version, packages and verifies the VSIX, and
  then starts a downstream OIDC stable publication.
- The publisher consumes the exact uploaded SHA-256 artifact and installs
  `@vscode/vsce` from the committed `package-lock.json` with
  `npm ci --ignore-scripts`; no unlocked `npm install` remains in the
  publication job. OIDC requires the
  external `devdb-marketplace-production` Trusted Publishing policy; no token is
  stored in the repository. The final publication job waits for the
  repository-owner Environment approval after build and package validation.
- On 2026-12-30 `devdb-marketplace-production` requires only the repository
  owner, disables administrator bypass and allows exactly `develop`; the
  Marketplace Trusted Publishing policy remains publisher-owned external
  configuration.
- The Marketplace identity is verified: extension
  `makr-code.themisdb-devdb-vscode-preview` exists at `0.1.0`; the generated
  CI versions are above the checked-in `0.1.20` base.
- CMake, CTest, Docker, branch promotion, and edition release workflows are not
  dependencies. Marketplace availability remains external and is not proven by
  source or local workflow lint alone.

## Linux CTest compiler-cache health

- The Linux CTest lane in `.github/workflows/reusable-mainline-validation-gates.yml`
  probes sccache with bounded `--zero-stats` before compiling. Unlike
  `--show-stats`, this connects to or starts the server instead of returning
  empty statistics successfully when no server is running.
- On probe failure, the lane stops the server and disables the GitHub cache
  backend for this and subsequent steps, retaining the local compiler cache.
  Build failures still propagate. `tests/test_workflow_dry_run_contract.py`
  exercises healthy, unavailable, and disabled cache states with successful
  and failed builds; this is not evidence of a passing full Mainline run.

## Linux packaged runtime prerequisites

- `scripts/release/runtime-dependencies-ubuntu-24.04.txt` supplies the clean
  Ubuntu packaged-runtime gate and Docker runtime images. It includes
  `libgfortran5` to resolve the shipped binaries' `libgfortran.so.5` dependency.
- `CMakeLists.txt` also declares `libgfortran5` for DEB and `libgfortran` for
  RPM packages. TGZ deployments need the system runtime prerequisites installed
  separately; archives do not install package-manager dependencies.
- `tests/test_runtime_smoke_gate.py` checks these declarations remain aligned.
  The runtime gate still rejects unresolved shared libraries; these declarations
  are not evidence of a passing release run.

## Docker runtime base-package security

- Docker's selected-source preflight requires quiet MODULE discovery for CURL,
  matching `cmake/CMakeLists.txt`, `cmake/Dependencies.cmake`, and
  `tests/test_cmake_registration_contracts.py`. CONFIG-first discovery is not
  the current contract. `tests/test_docker_runtime_package_regressions.py`
  rejects non-quiet/module-free discovery and CONFIG probes, including those
  preceding a quiet MODULE call. This check remains mandatory; it does not
  bypass source validation or authorize registry publication.
- The release runtime stage in `docker/Dockerfile.unified` upgrades inherited
  Ubuntu packages after its bounded APT index refresh and before dependency
  installation. Installing dependencies alone can leave base packages such as
  `libc-bin` at vulnerable versions from the pinned image.
- `tests/test_docker_runtime_package_regressions.py` checks refresh retry
  exhaustion, upgrade ordering, and fail-closed upgrade/install behavior in the
  selected-source preflight. The release Trivy gate remains blocking for OS
  packages; bundled upstream monitoring findings remain advisory.

## CHIMERA benchmark target boundary (2026-12-03)

- `THEMIS_BUILD_CHIMERA` is for focused-test source wiring only; it must not
  append sources to `themis_core` or modular product targets.
- `THEMIS_BUILD_BENCHMARKS` independently registers CHIMERA benchmark
  executables. Standard release presets disable tests and benchmarks.
- The focused-test source list uses the canonical CHIMERA inventory only;
  missing and duplicate local adapter paths were removed.
  With `THEMIS_BUILD_CHIMERA=ON` and `THEMIS_BUILD_MODULAR=ON`, configure and
  `ChimeraSourcePaths` pass and GTest is found. Modular mode skips the legacy
  standalone target block; module-owned tests compile selected local adapters
  but not the full external-adapter inventory. CTest enumeration also encounters
  a missing generated erasure-test include; no external-adapter executable has
  been built.
- In-process adapter and stub benchmarks are not live database measurements or
  product release evidence. See the [CHIMERA roadmap](../../src/chimera/ROADMAP.md).

## AI-10 LLM sanitizer evidence

The nightly TSan job builds
`module_llm_test_lora_adapters_focused` and selects
`test_lora_adapters_LlmFocusedTests` with the remaining transaction, sharding,
and LLM hardening suites. The suite covers same-adapter load/unload races,
snapshot/unload coordination, registry reads, and failure paths. This source
wiring is not a substitute for a green workflow run on the target commit.

## C++ test source registration evidence (TST-03)

- The 2PC/Raft participant crash gate has an isolated Linux preset
  `community-debug-grpc-tests` in `CMakePresets.json`. It builds
  `test_dis10_real_transport_process_recovery` and filters CTest to
  `TwoPhaseCommitParticipantRaftDbCrashRecoveryTests`, with tests and gRPC
  enabled and benchmarks disabled. This is an execution profile, not runtime
  pass evidence by itself. On 2026-12-10, the local ignored
  `community-debug-grpc-tests-fdrive` user preset configured and built this
  target on WSL under `/mnt/f/ThemisDB/build-community-debug-grpc-tests`
  (earlier build: 1213/1213 actions). The focused filter now covers crash after
  durable DB apply/receipt but before participant `COMMIT_TX`, crash after
  participant `COMMIT_TX` but before the RPC response, and SIGKILL while a
  RocksDB DB-WAL `Sync`/`Fsync` is paused before forwarding to the underlying
  file. The publication test asserts the complete old-or-new state across the
  receipt, entity, primary MVCC version and watermark, then redrives COMMIT.
  After the latest CMake regeneration, the full target build stopped in
  unrelated `llama.cpp` Unity compilation errors; the changed source was
  compiled from its generated compile-database command and linked with the
  generated Ninja command against existing F:-drive libraries. The exact CTest
  `ctest --preset community-debug-grpc-tests-fdrive --output-on-failure`
  passed (1/1 CTest, all three GTest cases, 32.46 seconds). The two established
  process cases passed directly together (2/2, 51.19 seconds), and the new
  publication case passed three consecutive direct GTest repetitions. The
  pre-WAL recovery re-applies the identical Raft DB command and advances the
  watermark; the post-WAL retry does not add a participant COMMIT or DB apply.
  The coordinator decision is observed through synchronized in-process state,
  avoiding a competing exclusive WAL lock. Sync-boundary interruption tests
  process-crash atomicity only; OS page-cache/host/power-loss durability and
  overall 2PC/Raft/DB production readiness remain unproven.
  On 2026-12-10, the three crash cases passed again as direct GoogleTest runs
  from fixture directories on WSL `/mnt/f` (9p mount, 81.689 s) and `/tmp`
  (ext4, 11.027 s), 3/3 on each path. The CMake Tools attempt did not reach
  test execution because the active Windows profile failed on the unrelated
  `src/tensor/adapter_repository.cpp:561` string-view conversion error. These
  reruns are process-crash evidence, not power-loss or new CTest evidence.

- The reusable Linux PR components gate explicitly builds
  `module_utils_test_utils_audit_logger_hardening_focused` and runs
  `AuditLoggerPathRedactionFocusedTests` with `--no-tests=error`. The focused
  target captures both structured/error-contract logging and `THEMIS_*` logger
  diagnostics so SEC-04 path-redaction regressions cannot pass through an
  uninitialized logging side path.
- Server authorization's two focused CTests are explicitly selected with
  `--no-tests=error` in the PR build-components gate rather than relying on its
  broad release-critical selector, which excludes focused labels. The separate
  static inventory covers dispatcher routes, upgrade/GraphQL paths and every
  tracked proto RPC. Nightly coverage enables HTTP and publishes server LCOV
  plus per-file evidence, enforcing 70% lines/60% branches on the four named
  authorization-critical implementations. Missing/uninstrumented files fail.
  See [thresholds and path exceptions](../../src/server/AUTHORIZATION_MATRIX.md).
  This is workflow wiring, not a measured coverage or runtime-CI pass.
- Root `tests/CMakeLists.txt` builds eligible root tests in `themis_tests`,
  excludes module-local sources from that aggregate, and separately registers
  focused sources; `tests/<module>/CMakeLists.txt` files are added as subdirs.
- DIS-14's `tests/sharding/test_dis14_async_retry_focused.cpp` is registered as
  `DIS14AsyncRetryFocusedTests` (unit, 60-second timeout), covering retry
  exhaustion, deadline-bounded retry, transient local staging recovery, and
  1,000 failing local staging tasks. Configuration was attempted with
  `cmake -S /home/runner/work/ThemisDB/ThemisDB -B /tmp/themis-dis14-build
  -DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_BENCHMARKS=OFF
  -DTHEMIS_ALLOW_MISSING_ROCKSDB=ON -DTHEMIS_DIAGNOSTIC_MODE=ON
  -DTHEMIS_EDITION=COMMUNITY -DCMAKE_BUILD_TYPE=Debug
  -DCMAKE_TOOLCHAIN_FILE=`; CMake stopped at `Dependencies.cmake:773` because
  `fmt` is not installed. The target has not been built or executed.
- `tests/test_auto_failover_recovery.cpp` has a separate focused target labeled
  `legacy_simulation;not_release_critical`. It exercises in-memory mocks only
  and is not evidence of real multi-node failover.
- `test_wal_storage_focused` compiles the existing root source
  `tests/test_wal_storage.cpp`. The historical `tests/wal/test_wal_storage.cpp`
  path is absent and is not the path used by the current target.
- In modular builds, the WALStorage focused target links `themis_storage` and
  the 2PC focused target links `themis_sharding`, rather than the aggregate
  `themis_core`. The distributed-manager focused target explicitly links its
  WALStorage provider, `themis_storage`. Rebuild their configured dependencies
  together after WAL C++ layout changes; manually relinked old archives/DLLs
  are not compatibility evidence. WALStorage's 600-second whole-suite budget
  includes two 10,000-case filesystem-backed corruption campaigns, not a longer
  fsync timeout. A registered Windows run passed in 80.83 seconds; two earlier
  180-second CTest runs timed out.
- `MetadataWALRecoveryFocusedTests` has a 300-second timeout for two real-WAL
  10,001-record recovery cases. Windows MSVC Release CTest passed in 68.14 s
  after the snapshot and consensus guards. Existing metadata snapshots block shard recovery
  until their WAL binding is proven; they are not retention anchors. Automatic
  and explicit shard snapshot creation are disabled pending a durable anchor.
  Persistent metadata configured for strong consistency blocks startup even
  without a consensus module until decisions have a durable replay contract;
  existing WALs require reconciliation, not a configuration bypass.
- `tools/ci/check_test_registration.py --inventory-report` inventories every
  `tests/**/test_*.cpp` for one configured build profile. `not_in_profile`
  entries receive `review_status: requires_review`; this means the profile does
  not compile the source and does not approve an exclusion. Compiled sources
  without resolvable CMake target metadata are `target_unresolved`.
- The Ubuntu PR build-components gate generates the JSON inventory from the
  `community-release` compilation database after configure. Before dependency
  setup, it also writes a source-only fallback with `profile_configured: false`
  and `profile_unverified` status; that manifest is replaced by configured
  evidence only after successful configuration. A dedicated artifact upload
  runs even after earlier step failures and errors if the manifest is absent.
  The fallback records unknown registration, not a pass or exclusion. Workflow
  wiring is not runtime evidence until a successful PR run produces the artifact.
- Inventory and compilation-database checks are profile-specific. Unreviewed
  sources outside the inspected profile union and missing Linux PR evidence
  remain open; do not infer a platform pass from static registration or local
  checks.

## Windows benchmark measurement and execution boundary

- `themis_benchmarks_all_eligible` builds benchmark executables without the
  unrelated all-tests target. The local `vscode-windows-benchmark-smokes` preset
  runs eligible CTest benchmarks serially.
- The local benchmark configure preset enables `THEMIS_TESTS_EXCLUDE_FROM_ALL`
  (default `OFF`) so a retained CMake Tools `all` target does not build every unit
  executable. Test registration and explicit targets remain available. LoRA
  builds its focused correctness executable as a dependency and requires its
  `lora_gradient_validation` CTest fixture before performance acceptance.
- Workspace `cmake.ctest.allowParallelJobs=true` plus
  `cmake.ctest.parallelJobs=1` batches the selection into one serial CTest
  invocation. CMake Tools' default `allowParallelJobs=false` instead starts one
  invocation per test and resets the result-lease directory for each case.
- LoRA initialization batches the identical MT19937 stream; MSVC 19.44+ AVX2
  conversion preserves canonical float samples. Construction measures 10000
  fresh instances per case with unchanged shapes, adapters and gates. Source
  contract and measured evidence: `src/llm/PERFORMANCE_EXPECTATIONS.md`.
- Access Coordinator, tensor compression/routing, timeseries, LDM and LoRA
  training data-path rate counters
  use wall-clock timing to avoid division by CPU samples rounded to zero.
- Lock contention uses successful single-phase WAL transactions and a common
  overlapping-key lock order. Snapshot conflicts are retried up to 64 attempts;
  rollback/retry costs remain timed and retries are counted. Exhaustion is a
  case error, not a successful sample.
- Observability Block B has a 300-second process budget for its repeated batch
  workloads; performance thresholds are unchanged. Focused CTest runs still
  require their result-lease setup/cleanup fixtures.
- W7A sign-off has a 1200-second process budget after the full Windows run
  exhausted 420 seconds before the final secondary-index family. Dataset sizes,
  warmup, repetitions and performance gates are unchanged.
- LoRA narrow matrix products keep independent AVX2 output sums in registers
  with unchanged per-element reduction order. The focused correctness fixture
  checks exact scalar results, empty dimensions and SIMD tails; other matrix
  shapes retain their existing implementation.
- The 2026-11-28 full VS Code benchmark run passed 415/420 CTests in 8849.67
  seconds. After repairs, the four failing suites passed a focused 7/7 CTest
  rerun in 317.77 seconds with 159 valid cases and no case errors.
  The full-run expectation report still has four distributed/2PC failures
  (TX-4, TX-9, TX-10, TX-11) and a TX-3 throughput warning; the focused rerun
  does not supersede those findings or establish a green full suite.
- The 2026-11-29 full VS Code run passed 418/420 in 8758.74 seconds.
  `bench_lora_framework` produced a nonfinite CPU-time rate and expectation
  postprocessing failed TX-3/4/9/10; TX-11 passed on 21 abort samples.
  Framework cases now use wall time, and their two tokenizer-dependent
  standalone training cases require explicit model configuration and reject
  failed training. A focused 3/3 CTest rerun passed with those cases skipped;
  one direct iteration of each succeeded with an explicitly configured GGUF.
  They train a standalone layer with token-derived synthetic inputs, not a base
  model. A subsequent full-suite pass remains unverified.
- A second full run on 2026-11-29 passed 416/420 in 9145.03 seconds. Audit
  file-export p99 exceeded its gate once; distributed-knowledge merge and
  vector-search concurrent throughput emitted nonfinite CPU-time rates.
  Rate-producing cases now use wall time, and audit exports use uniquely owned
  temporary directories and reject failed writes. A focused four-benchmark
  rerun passed 6/6 CTests with finite JSON; the isolated audit p99 was
  6.822 ms versus 649.074 ms in the full run. Neither that rerun nor the
  synthetic vector fixture establishes release performance compliance.
- The audit export latency and rate cases now collect and write 1,000 checked
  hash-chained records instead of estimating throughput from an empty logger.
  Two focused runs under a concurrent Debug build missed the 10,000 events/s
  rate gate (5,288 and 6,445 events/s). The fixture uses plaintext and a mock
  key provider; the recovery case does not induce a disconnect. Neither is
  evidence of encrypted production delivery or failure recovery. See
  `src/security/PERFORMANCE_EXPECTATIONS.md` for measurement details.
- Both audit-export CTest registrations now allow a 300-second process budget
  for the real 1,000-record workload; latency and rate thresholds are
  unchanged. After the audit hash-encoding change, both focused CTests
  completed but still failed their rate gate under a concurrent Debug build.
- On 2026-11-30, audit report and entry collection were combined into one
  locked scan and evidence JSON serialization was made compact without changing
  its JSON structure. One focused CTest passed at 11,277.82 events/s; its
  immediate repeat failed only the unchanged rate gate at 6,497.78 events/s.
  A further run measured 6,353.5 events/s. The result is not a reproducible
  performance pass on the shared Windows host. Local file-path recovery is
  covered; remote/network recovery is not. The focused audit unit target builds,
  but its test is absent from the active benchmark profile's CMake Tools test
  discovery; the benchmark CTest itself and its setup/postprocessing fixtures
  are discoverable and were run.
- A further Release-profile run failed only the audit rate gate at 5,940.5
  events/s. Collection p99 was 32.068 ms and rate-workload file-export p99 was
  146.067 ms, while the separate file-only p99 was 25.579 ms and local-recovery
  p99 was 26.659 ms. This confirms a variable file-export tail but does not
  isolate its host or filesystem cause; thresholds and workload are unchanged.
- The next two focused Release CTests passed all three setup, benchmark, and
  postprocessing cases. Their audit rate results were 16,693.13 and 10,983.59
  events/s; all four manifest gates passed in each run. These latest results
  meet the unchanged threshold, while earlier failures still show host/I/O
  sensitivity.
- On 2026-11-30, an isolated original-failure rerun passed Advanced Patterns
  (363.36 s), Branch Manager (43.58 s), Chaos Stress (5.86 s), and the LLM
  RAID pipeline (3.11 s), together with setup and postprocessing. Strict JSON
  validation found no non-finite values in the newest Advanced Patterns,
  Branch Manager, Chaos Stress, or RAID result files. Branch Manager reports
  38.746 us for DeleteBranch and 55.213 us for fast-forward merge in the
  current JSON. RAID's model-backed cases are explicitly skipped without a
  configured GGUF model path, so CTest completion is not a model-load result.
- The W4/W7 benchmark gate rerun completed 10/10 cases on 2026-11-30:
  setup 2.84 s, W4A 50.95 s, W4B 67.89 s, W4C 59.18 s, W4D 12.18 s,
  W7A 418.21 s, W7B 87.49 s, W7C 144.45 s, W7D 210.03 s, and postprocessing
  0.89 s. Aggregate benchmark process time was 1050.39 s and CTest wall time
  was 1058.90 s. This validates passability of the W4/W7 CTest targets; it is
  not a substitute for the target-specific production baseline evidence.
- The W8/W9 benchmark gate rerun completed 10/10 cases on 2026-11-30:
  setup 0.25 s, W8A 131.18 s, W8B 214.46 s, W8C 46.48 s, W8D 246.81 s,
  W9A 3.90 s, W9B 2.78 s, W9C 8.21 s, W9D 1.90 s, and postprocessing 2.31 s.
  Aggregate benchmark process time was 655.73 s and CTest wall time was
  659.15 s. The successful rerun followed removal of a stale benchmark
  `current.lease` after its owner PID was confirmed gone.
- A confirmation rerun passed 10/10 again with setup 0.56 s, W8A 223.97 s,
  W8B 348.66 s, W8C 103.22 s, W8D 298.72 s, W9A 2.97 s, W9B 2.40 s,
  W9C 3.08 s, W9D 1.52 s, and postprocessing 2.31 s. Aggregate benchmark
  process time was 984.52 s and CTest wall time was 988.44 s. The two passing
  W8/W9 samples document host/load variance and must not be merged into a
  single deterministic baseline.
- W8A/W8B CTest budgets were raised to 420 s and 600 s after observed Windows
  durations showed 300/420 s outer limits were too low. W8C was raised to
  180 s and had DCH-02/DCH-08 implementation fixes: no zero-time item-throughput
  counter for DCH-02; DCH-08 pre-generates and prewarms deterministic keys,
  measures 50,000 steady-state reads per iteration, and collects each repeated
  sample for at least one second. The W8 reporter excludes Google Benchmark
  aggregate rows and computes DCH-08 sample CV from iteration-level
  `real_time`; fewer than two repetitions fail closed. W8A passed in 153.25 s
  and W8B in 231.91 s. The 2026-12-02 exact W8C rerun passed benchmark and JSON
  preparation/postprocessing (3/3, 43.12 s total; W8C 41.47 s) with finite
  JSON. Its seven repeated values produced 12.568% CV against the unchanged 3%
  soft warning, so the gate remains unmet. Other CMake/Ninja jobs were active
  on this shared host during the validation window, so this is not a controlled
  dedicated-runner baseline. A subsequent isolated rerun also could not start
  while unrelated builds remained active; no clean-run result is claimed.
  Earlier 7.708-31.767% values were within-run batch CV and are not comparable
  to the corrected across-repetition gate. Llama bridge callback tracking and
  the missing inference-admission include were fixed to unblock the W8C
  rebuild.
- Focused Windows validation on 2026-11-30 passed for storage performance,
  TPC-C, YCSB, W2C recovery, vector search, CRUD, insert profiling, compression,
  WAL stress, lock contention, the three config benchmarks, timeseries adaptive
  flush, branch manager, and comprehensive benchmarks. `bench_comprehensive`
  required 144.37 seconds and now has a 300-second CTest timeout; the HNSW
  benchmark guard was removed because the production index grows past its
  initial 1,000-element capacity. Invalid-TEMP checks for WAL and the
  two-thread timeseries setup recorded JSON case errors without hanging.
- On 2026-12-02, a fresh Windows Release build compiled and linked
  `bench_config_path_resolver` with its benchmark and
  `src/config/config_path_resolver.cpp`; the focused CTest plus JSON
  preparation/postprocessing passed 3/3 in 16.58 seconds (benchmark 15.45 s).
  This verifies the target's fresh link, not the entire config module.
- The user-storage encrypted lifecycle CTest passed after removing unused
  fixed `/tmp` directory creation. Its workloads remain placeholder sleeps and
  do not measure production encryption or mount operations.
- `bench_mmdb`, `bench_metadata_cache`, `bench_security` audit append, and the
  v1.3.0/v1.3.4 optimization benchmarks now use exclusively reserved RAII
  temporary directories for their database, WAL, or audit files. Their five
  focused CTests passed on 2026-11-30 in 267.27 seconds; this is path/lifecycle
  evidence, not a performance-baseline result.
- Snapshot-manager, GNN-embedding and project-workflow benchmarks now reserve
  their own temporary directories, and the shared Wave-4 `TempDir` uses the
  same exclusive RAII helper. `VectorBenchFixture` closes its index and RocksDB
  before directory cleanup. All seven corresponding benchmark CTests passed
  individually. `bench_w4a_release_gates` now has a 300-second CTest budget and
  `bench_w4b_resilience` 180 seconds: loaded runs exceeded their former
  120-second limits, while isolated reruns passed in 42.14 and 42.00 seconds
  (W4A and the final W4B rerun).
  Workloads and performance gates are unchanged.
- Rotary-embedding, graph-optimizer, ingestion-KV, random-access-prefetch and
  simple-insert benchmarks now reserve unique RAII-owned DB directories instead
  of deleting/reusing fixed paths. Their focused benchmark CTests passed, and
  the five benchmark processes left no matching temporary directories. Other
  registered benchmark paths remain unclassified; do not treat this as full
  benchmark-suite evidence.
- Several other registered benchmarks use fixed shared paths or drive-root
  `/tmp` paths and can delete or overwrite existing data. The full suite must
  not run in a shared environment until these paths are individually isolated;
  setting `TEMP` alone does not isolate drive-root paths. See
  `docs/performance/BENCHMARK_RUNBOOK.md`.
- LoRA framework storage and checkpoint paths are isolated per benchmark
  invocation. The list cases validate their requested adapter count; the old
  shared directory contained 1,000 retained adapters and contaminated smaller
  list workloads. The old directory is not deleted by the new cleanup.
- Transaction diagnostics on 2026-11-29 reproduced TX-3 and distributed/2PC
  expectation failures. A separate local durable-file-flush probe supports,
  but does not prove, an I/O bottleneck; recovery and fencing must not be
  weakened to meet gates. The duplicate TX-3 smoke and full-target readings
  differed substantially; the comparator selects the higher-iteration result.
  Samples, commands' measurement scope and open evidence are documented in
  `src/transaction/PERFORMANCE_EXPECTATIONS.md`.
- The focused DTM benchmark now reports whole-call begin, prepare,
  commit and abort means and maxima. Three short repeated local runs still
  failed TX-9/10/11; spikes appeared in multiple phases. These counters do not
  isolate WAL I/O or prove a cause, and add clock reads to the timed window.
- A separate synchronous WAL append-and-confirm benchmark uses the real
  `WALManager` and a representative DTM BEGIN payload. Three local runs
  measured 14.0–35.0 ms mean per append, with strong shared-machine
  variability; this is not an end-to-end transaction or an isolated fsync.
  The subsequent phase-4 benchmark CTest passed, but TX-9/10/11 still failed
  expectation postprocessing.
- TX-3 additionally reports begin/lookup, ten puts and commit mean timings.
  The local diagnostic put phase dominated the mean; a separate two-pass
  entity serialization microbenchmark was small by comparison. These
  measurements add timing overhead and do not by themselves identify the
  put-path hotspot.
- The empty cached secondary-index metadata path avoids unused index-maintenance
  allocations for transactional writes. Three local TX-3 repetitions and one
  VS Code smoke passed >6 k/s; TX-4 still failed, and these short measurements
  are not a released baseline or a full-suite result.
- TX-4 invalidates the benchmark case on abort as well as coordinator failure;
  its commit-latency result must not include unsuccessful transactions.
- A separate TX-4 diagnostic build enabled existing sharding phase metrics:
  five sequential participant calls dominated prepare and phase two in three
  short local runs. Telemetry adds overhead; it does not isolate WAL I/O or
  demonstrate that parallel fan-out would meet the gate.
- Canonical operational detail:
  [benchmark runbook](../../docs/performance/BENCHMARK_RUNBOOK.md).
  Registration and workloads remain defined in `benchmarks/CMakeLists.txt` and
  the corresponding benchmark source files. These fixes do not assert a green
  full suite, LoRA performance compliance, or optional GPU/model coverage.

## llama.cpp dependency and update boundary

- Both CMake entry points use the pinned `llama.cpp` root submodule from the
  public `makr-code/llama.cpp` fork. Missing sources, an absent trainable-LoRA
  patch marker, and Git HEAD/gitlink mismatches fail configure; upstream
  download and alternate-directory fallbacks are removed.
- Docker builds consume initialized sources. Git-free snapshots verify the
  API marker, not commit identity; verify the pin before packaging.
- Fork upstream updates are tested draft PRs; parent Dependabot updates are
  weekly pin PRs to `develop`. Neither stage auto-merges.
  `build-llama-submodule.yml` provides Linux/Windows native patch checks.
  Parent schedules activate only after merge; local configuration is not
  evidence of a successful scheduled run.
- Every tracked npm `package-lock.json` must have a sibling `package.json`.
  Orphan locks are removed rather than given a reconstructed manifest.
  `tests/test_dependabot_submodules.py` checks the invariant before Dependabot
  can reach an incomplete npm dependency graph. Private plugin checkout access
  remains a separate GitHub-side Dependabot permission boundary.
- Operational source of truth: `cmake/README.md`,
  `cmake/LlamaCppSubmodule.cmake`, `.github/dependabot.yml`.
  This integration alone does not establish AdaLoRA/Raft E2E completion.
- Native patch validation covers real tiny F32/Q4_0 dense Llama models on CPU;
  `GGML_CPU_REPACK=OFF` is required and configured in both entry points.
  GPU/F16/BF16 training remains unsupported. No inference performance claim
  follows from the tiny-model tests.
- Real native GPU Attention/MLP LoRA/AdaLoRA training is a delivery target,
  Vulkan first, then CUDA, with explicit device/capability/VRAM admission, all-target
  gradient and CPU/GPU parity gates, export/resume/failure tests and actual
  device benchmarks. Canonical acceptance is in `src/training/ROADMAP.md`
  and `src/training/FUTURE_ENHANCEMENTS.md`; GPU inference or compilation
  does not establish training support.
- Fork Actions verified current-base draft-PR publication and fail-closed
  latest-upstream conflict reporting (`makr-code/llama.cpp#2`). Candidates
  merge upstream and must be promoted with normal merge commits; squash,
  rebase and auto-merge are disabled on the fork. Latest upstream has not
  been promoted; conflict resolution is in draft `makr-code/llama.cpp#4` and
  requires review and merge before the parent pin update. Direct CMake jobs
  initialize the public pin, with a focused
  checkout-coverage regression in the core PR gate.

## Docker release Trivy ownership boundary

- `.github/workflows/reusable-docker-image-platform.yml` retains a full-image
  advisory report and a blocking fixed HIGH/CRITICAL OS/library scan.
- Only upstream `/usr/local/bin/prometheus` and `/usr/share/grafana` (including
  datasource plugins and bundled libraries) are excluded from the blocking
  scan, per the source-governance boundary. Other image paths remain gated.
  Scanner/database/export errors still fail; runtime monitoring smoke tests
  remain mandatory.
- Both reports are uploaded as `docker-trivy-<platform>-<run>` artifacts for
  30 days, even on gate failure. Advisory findings are accepted scope, not
  evidence of security. See `docker/README.md` for the operational contract.

## macOS ARM64 Accelerate SDK compilation

- Actions job [127417305713](https://github.com/makr-code/ThemisDB/actions/runs/42075920970/job/127417305713)
  failed in GGML Metal, CPU, and BLAS compilation. The Metal `<memory>`
  force-include is already scoped to that target's C++ sources.
- `cmake/Dependencies.cmake` probes Homebrew Clang's
  `elaborated-enum-base` diagnostic and demotes only that Xcode 15.4 Accelerate
  header diagnostic for existing `ggml-cpu` and `ggml-blas` C++ targets.
  BLAS does not require the CPU target to be present. C sources, consumers,
  non-Apple platforms, and unrelated warning-as-error checks are unchanged.
- `tests/cmake/ggml_portability` and the backend tests in
  `tests/test_deployment_workflow_regressions.py` verify target/language scope,
  compiler probing, missing targets, and negative compilation controls.
  Local fixture success does not establish a successful macOS release run.

## PR gate scope and large campaigns (2026-11-23)

- `gate-pr-core.yml` retains one required release-critical build/test path; its
  duplicate quality build was removed. Registration and WAL-report contracts
  remain fast Python preflight checks.
- `gate-pr-merge-readiness.yml` runs the Final Runtime API gate once. It is no
  longer duplicated inside `reusable-pr-build-components-gate.yml`.
- `build-sanitizer-nightly.yml` and `build-wave-b-transaction.yml` run on their
  schedules or by manual dispatch, not on PRs. Their sanitizer, chaos, and
  recovery evidence remains separate from per-PR results.
- `build-mainline.yml` runs platform/runtime builds on `develop` pushes as well
  as by schedule/manual dispatch and calls
  `reusable-mainline-validation-gates.yml` for Linux and Windows full CTest,
  benchmarks, and macOS kqueue tests. Both CTest lanes build before running,
  disable on-demand builds, validate JUnit against the enabled test inventory,
  and upload commit-keyed artifacts with 90-day retention. The daily
  `maintenance-ctest-evidence-monitor.yml` requires a successful Mainline run
  for the current `develop` commit and checks that both artifacts exist and
  have not expired. This configured
  behavior does not prove a successful hosted run or provide cryptographic
  signing; signing remains blocked on an approved trust and key-management
  model.
- Local YAML, policy, and workflow-contract checks do not prove GitHub Actions
  runtime or runner-minute savings; compare post-change job durations after
  successful scheduled and PR runs.

## DIS-10 real-transport process recovery

- `.github/workflows/build-wave-b-transaction.yml` builds the Linux-only
  `test_dis10_real_transport_process_recovery` target and selects its
  `DIS-11`-labeled CTest registration for three repeats with the chaos/recovery
  artifact. The registration remains named
  `DIS10RealTransportProcessRecoveryTests`.
- The target covers gRPC/mTLS participant processes, WAL recovery, directional
  TCP loss, bounded request latency, and crash/recovery transactions with three,
  four, and five participants. The five-participant transaction runs across six
  processes including the coordinator. It also injects application-level
  duplicate COMMIT/reordered ABORT RPCs; encrypted TCP/TLS bytes are not altered.
  Its WAL history assertions are
  terminal-outcome consistency checks, not a general serializability checker.
- The 11-case registered target passed once and in three repeated CTest runs in
  Ubuntu 24.04/Linux Debug. This local result does not verify a GitHub Actions
  run/artifact, Windows/macOS transport, 72-hour chaos, or release-platform
  evidence.
- The same process target is the bounded DIS-11 test suite, not a second or
  simulated transport. Select it with
  `ctest --test-dir <build-dir> -L '^DIS-11$' --output-on-failure`. On
  2026-11-23, the strict target build and
  `ctest --test-dir /tmp/themis-dis11-network -L '^DIS-11$' --repeat until-fail:3
  --output-on-failure` passed all three runs in Ubuntu 24.04/Linux Debug. This
  local result is separate from workflow, platform, and maintainer evidence.
- The workflow integration is not a passing CI result until a run URL and
  uploaded artifact are verified. It provides no Windows/macOS process
  coverage or 72-hour chaos evidence.
- `build-wave-b-transaction.yml` now executes the DIS-11 CTest label three
  separate times with `--no-tests=error`, writes one JUnit file per run, and
  validates all three results with `tools/ci/validate_dis11_evidence.py`.
  Artifact collection rejects missing, failed, skipped, wrong-test, or
  commit-mismatched DIS-11 evidence.
- The portable `DIS10ConcurrentSerializabilityTests` target overlaps four
  transactions across two durable participant objects, records read/write
  events, checks a conflict-precedence graph, and requires a serial replay that
  matches the observed reads. A synthetic opposing-order fixture checks cycle
  rejection. Wave B repeats the test and validates its JSON artifact against
  the commit and workflow run ID. The release matrix runs and uploads this
  focused in-process test on Linux AMD64/ARM64, Windows AMD64, and macOS ARM64;
  those lanes do not establish cross-platform gRPC/process transport.
- The portable target passed three repeated local CTest runs on 2026-11-22.
  This is in-process Linux validation only; successful CI artifacts and
  Windows/macOS release-platform lanes remain open.
- A recent Wave B PR run
  [45059649533](https://github.com/makr-code/ThemisDB/actions/runs/45059649533)
  ended `action_required` with zero jobs. No successful workflow artifact or
  release-platform test pass has yet been verified.

## Config and package version integrity gate

- Canonical CI entry point: [`.github/workflows/test-helm-chart.yml`](../../.github/workflows/test-helm-chart.yml).
- Config and supported package metadata changes run the fail-closed checker at [`scripts/check_config_version_integrity.py`](../../scripts/check_config_version_integrity.py); its focused regressions are in [`tests/test_config_version_integrity.py`](../../tests/test_config_version_integrity.py).
- The checker lints shipped TSA, RAID, and replication examples plus production YAML profiles. It requires TSA certificate verification, TLS/mTLS for externally bound services and remote replication, and rejects external plaintext HTTP endpoints.
- The version matrix compares supported package metadata with root `VERSION`; Debian CPack is derived from `VERSION` and `RELEASE_TYPE`. Any mismatch fails the gate; no implicit package-version exception is applied.
- CI uploads `config-lint.txt` and `version-matrix.json` as the `config-version-integrity-<run-id>` artifact. Helm chart changes independently run chart lint, render tests, and the Kind smoke test.

## LLM real-model CI lane

- The scheduled/manual `.github/workflows/build-llm-inference.yml` lane prepares TinyLlama through the reusable model cache and the SHA256-pinned downloader.
- The verified model is passed to the inference, embedding, LoRA adapter, RAG, AdaLoRA, and Wiki Phase B suites. Each test invocation enforces an `llm` skip budget of zero, and the final report fails if any required suite is skipped or unsuccessful.
- Focused binaries and the RAG golden dataset are transferred under `build/bin/tests_by_module/llm/Release`; the generated LLM CTest file is restored under `build/cmake/tests/llm`. Suite jobs run CTest from that directory and emit GoogleTest output so the zero-skip checker can verify actual test execution.
- A passing run is evidence only for those executed suites; it does not establish Vision/Whisper coverage, the repository-wide `GTEST_SKIP` target, or a successful run until workflow evidence exists.

## Gate workflow failure-tolerance guard

- The Workflow Boundary Guard also inventories every active workflow for CI-04:
  `python3 tools/ci/check_workflow_boundaries.py --all` rejects PR-head
  references and untrusted dynamic checkouts in `pull_request_target` jobs.
  The existing PR gate executes this repository-wide scan in addition to its
  changed-file guard; focused positive and negative fixtures live in
  `tools/tests/test_check_workflow_boundaries.py`.
- [`tools/ci/check_workflow_fail_open.py`](../../tools/ci/check_workflow_fail_open.py) scans gate workflows and their transitively invoked local reusable workflows for `continue-on-error` and `|| true`.
- Each remaining exception is matched exactly in [`tools/ci/workflow_fail_open_allowlist.json`](../../tools/ci/workflow_fail_open_allowlist.json) and requires a rationale, owner, expiry, and occurrence count. Gate callers that enable reusable `*_continue_on_error` inputs are also inventoried.
- Focused regressions: [`tools/tests/test_workflow_fail_open.py`](../../tools/tests/test_workflow_fail_open.py). This policy check does not itself provide platform gate-run evidence or maintainer sign-off.
- The release benchmark gate executes its status decision step and final summary-check propagation in [`tools/tests/test_release_benchmark_gate_fail_closed.py`](../../tools/tests/test_release_benchmark_gate_fail_closed.py): failed audits and unknown statuses block, while report-only bypasses only a valid FAIL result. These local regressions are not a substitute for post-change Actions runs or maintainer sign-off.

## Platform-independent release artifacts

- [`release-build-matrix.yml`](../../.github/workflows/release-build-matrix.yml) validates packages per selected OS/architecture lane. If a lane fails before producing its package artifact, the runtime gate skips that lane rather than treating the missing package as a validation failure.
- Windows CPack defaults in [`CMakeLists.txt`](../../CMakeLists.txt), the [`package-msi` target](../../cmake/packaging/PackageMsi.cmake), and the release matrix WiX override include `runtime`, `tools`, `models`, and `documentation`. The `documentation` component supplies compiled `data/docs.db`; development libraries remain excluded to bound MSI cabinet size. Mainline run `48211444528`, job `148044050399`, built ZIP/MSI successfully but failed payload validation because WiX omitted this component. Focused regressions check the generated WiX arguments and both CMake component lists; a post-fix native Windows release run remains unverified.
- The final Windows runtime gate checks each extracted package tree against `cmake/packaging/WindowsRuntimePolicy.cmake` via CMake before executing `--version` or starting the server. Missing CMake/policy or a forbidden OS DLL fails the check; VC and third-party runtimes remain admissible. This source change is not evidence that an updated official release exists or starts successfully.
- Corrected-source Mainline run `46497902684` built the Windows lane but failed its packaging fixture with `Runtime sync lost the source symlink`, before producing a Windows package. Its Windows runtime gate skipped validation because no package existed; a successful job status there is not a successful Windows startup test. An isolated Windows Sandbox reproduced the failure: `file(SIZE)` reported zero for a nonempty DLL symlink. The local runtime-sync fix checks the resolved target's size, retains valid symlinks and still rejects empty or dangling targets. Fresh Windows Sandbox and WSL packaging fixtures passed with symlinks, and the local MSVC dependency fixture passed without symlink privileges. A post-fix CI run and official package startup remain unverified.
- `release-build-matrix.yml` defaults to `run_ctest: true` for existing release callers. `build-mainline.yml` sets `run_ctest: false` and runs CTest/benchmarks only through its separate reusable validation gates.
- Mainline packaging and nightly GitHub Release publication may proceed when at least one package exists and every produced package passes the runtime gate. A runtime validation failure still blocks publication, and a release with no distributable package fails closed.
- A partial platform release does not hide the failed build lane: the aggregate matrix and final release status remain failed. Nightly Docker manifest promotion still requires both validated `amd64` and `arm64` image digests.
- `release-mainline.yml` checks out the selected workflow ref before resolving a manual-dispatch `tag_name`. If the tag exists, preflight switches to it; otherwise it validates the selected ref without creating a tag or release. Dispatch dry-runs skip publication jobs and cannot create registry PRs.

## Retry-safe nightly publication

- The canonical operating contract is [Release Strategy §8](../../RELEASE_STRATEGY.md) and [`release-nightly.yml`](../../.github/workflows/release-nightly.yml). A retry may resume only a draft prerelease whose immutable tag points to the exact built source commit. It may replace expected assets, but unexpected assets, a mismatched tag/ref, a non-draft release, or a newer published-nightly baseline fails closed.
- The nightly Docker approval workflow validates the selected source semantically: the Docker context must include `RELEASE_TYPE`, the build stage must copy it into `/src`, and CMake must consume it. Unrelated historical source changes are allowed; the general source-preflight override does not bypass this contract.
- Tags and published releases are not moved or deleted automatically. Inspect and manually reconcile inconsistent GitHub state; a successful build or draft upload is not evidence that publication completed.

## Release approval and downstream publication

- The canonical operating details are in [Release Strategy §11.4](../../RELEASE_STRATEGY.md). Post a newly created standalone `/publish-release`, `/approve-release`, or `@publish-release` comment on the `release-review` issue as an admin or maintainer; extra prose or multiple commands are not approval. Edits do not trigger commands: post a new comment to retry. Hold, reject and rollback commands record a decision rather than publish.
- The GitHub release gate checks the issue version and release assets, publishes the draft and creates or reuses one open downstream issue per version and registry. Restaging preserves the review checklist and calls for fresh review. Duplicate or closed downstream matches fail reconciliation. Registry wrappers skip closed-issue comments before environment approval and report the skip; the reusable gate fails if directly called with a closed issue. Neither reopens the issue. Legacy open issues receive updated guidance in an appended comment without overwriting their bodies. The mainline gate does not close the review issue.
- On the corresponding downstream issue, use the standalone command `/publish-winget`, `/publish-docker`, `/publish-linux`, or `/publish-windows` (the `/approve-` and `@publish-` forms also work). Then approve the protected environment and monitor the separate downstream workflow. Hold, pause, reject, cancel, and rollback commands do not dispatch. An approval comment or wrapper summary confirms neither downstream success nor publication.
- Docker release images carry the canonical root README, changelog, quick-start, setup, release, versioning, license and Docker guide under `/opt/themis/share/doc`; the runtime smoke gate requires each file. Community images default to development unauthenticated mode only when the environment variable is absent, while explicit caller values remain authoritative. OCI metadata links the exact release, and Docker Hub short/full descriptions are updated from `docker/HUB_README.md` only after the signed manifest is published. Sources: `docker/Dockerfile.unified`, `docker/monitoring/entrypoint.sh`, `scripts/release/runtime_smoke_gate.py`, `scripts/release/publish_dockerhub_description.py`, `.github/workflows/release-docker-image.yml`.
- Release publishing metadata is centralized in `packaging/PUBLISHING_METADATA.json`: GitHub release title/overview, Docker Hub short/full description, immutable-tag policy, categories/logo, and WinGet publisher/identifier/tag defaults share one product SOT. Portal-only avatar/source/collaborator/visibility/automated-build settings are explicitly human-check items rather than falsely claimed as automated.
- WinGet uses the version on its issue, not the latest release. For a suffix or a GitHub Release marked prerelease, set `**WinGet prerelease opt-in:** true` on that issue; missing or false opts out, while invalid or duplicate fields fail. The downstream workflow attempts a draft PR to `microsoft/winget-pkgs`; package availability requires upstream review, merge and verification. Manual/reusable calls retain their explicit `allow_prerelease` opt-in and dry-run defaults.
- WinGet release notes come from the GitHub Release body when present, otherwise from the exact version section in `CHANGELOG.md`; an absent match fails resolution. Windows ZIP packaging also fails closed if required root documentation files are missing. Sources: `scripts/release/resolve_release_metadata.py`, `cmake/packaging/CreateZipPackage.cmake`, `tests/test_release_metadata_resolver.py`.
- The checked-in `.github/workflow-job-outcomes.json` assigns every one of its 427 job entries to a hard-error, summary-only, warning, or informational class and records a source signature. `tools/ci/workflow_job_outcomes.py` and `gate-pr-core.yml` reject future projector/lane/job drift until the manifest is regenerated and reviewed. Sources: `.github/docs/WORKFLOW_JOB_OUTCOMES.md`, `tools/ci/workflow_job_outcomes.py`, `tools/tests/test_workflow_job_outcomes.py`.
- Five read-only `workflow_run` status projectors give README badges distinct Linux AMD64, Linux ARM64, Windows AMD64, CTest and benchmark states. They inspect exact Mainline jobs and do not repeat builds; `status-mainline-*.yml` fails if the required job is missing, skipped, cancelled or failed.
- Docker, WinGet, Linux and Windows consumers use `reusable-release-publication-gate.yml` as the single final environment stop after build, scan and payload validation. GitHub Release, Nightly, DevDB, private-edition and Wiki jobs use equivalent direct owner-only Environments. Every final publication job verifies that the Environment requires only the repository owner and disables administrator bypass. The Wiki path no longer uses issue/PR approval: it uploads the validated staging artifact and pushes only after `wiki-production` approval. Sources: `.github/workflows/reusable-release-publication-gate.yml`, release consumer workflows, `publish-wiki.yml`, and `RELEASE_STRATEGY.md`.
- Reusable WinGet calls require an explicit version. Manual dispatch may omit it and resolves the exact version from the canonical `VERSION` and `RELEASE_TYPE` manager, including nightly tag construction. The exact published release must contain one non-empty Windows x64/amd64 ZIP, which WinGet downloads and validates with `--validate-runtime-asset windows-zip`; validation failures never select another release. WinGet permits a missing compiled `data/docs.db` for both stable and Preview ZIPs, but still requires TinyLlama. Opted-out prereleases skip payload downloads and submission. Sources: `.github/workflows/release-winget.yml`, `.github/scripts/version-release-type-manager.sh`, `scripts/release/validate_runtime_payload.py`, `tests/test_release_metadata_resolver.py`, `tests/test_deployment_workflow_regressions.py`.
- Issue reconciliation is idempotent, but repeated new approval comments can dispatch multiple runs. Failures are visible in workflow results and escalation issues; if GitHub publication succeeded before tracking reconciliation failed, the release remains public. Summaries report scoped job outcomes (`PASS`, `PASS WITH SKIPS`, `CANCELLED`, or `FAIL`), not the status of an asynchronously dispatched run.

## Isolated local Gemma 4 DevDB

- The VSIX's separate [guided native setup](../../tools/themisdb-devdb-vscode/README.md#guided-local-setup-preview-0118) installs only explicitly selected, platform-matched official portable packages with a GitHub asset SHA-256, confined extraction and new user-owned storage. Optional TinyLlama uses the existing CI-pinned revision/digest, not Gemma. Download, native start and user-setting changes have separate approval gates; there is no activation-time install, Docker migration, corpus import or MCP enablement. Two fresh network-disabled Windows Sandbox attempts of the unmodified published `v2.4.0-alpha` package failed before health with `0xC0E90002`; guest Code Integrity events identified the packaged `bcrypt.dll`. VSIX 0.1.19 consumes the canonical `cmake/packaging/WindowsRuntimePolicy.cmake` OS-DLL names and rejects affected Windows ZIPs/old installations without deleting DLLs or weakening Windows protections. Successful native release/model and Copilot Chat E2E remain unverified; this source-context update does not refresh the generated inventory.

- The local Gemma 4 GGUF is copied once into an isolated Docker model volume by [`scripts/start-devdb-gemma4.ps1`](../../scripts/start-devdb-gemma4.ps1), which resolves the already-installed Ollama model, validates its GGUF header and SHA-256, and never downloads it. [`docker/docker-compose.devdb-gemma4.yml`](../../docker/docker-compose.devdb-gemma4.yml) mounts that volume read-only.
- The canonical llama.cpp source is the develop-pinned `makr-code/llama.cpp` fork gitlink, which includes Gemma 4 architecture support. LLM builds require that submodule initialized at the gitlink before building. The filtered Docker context cannot verify Git identity, so verify the checkout before packaging. A new merged build and Gemma inference remain unverified. See [`cmake/LlamaCppSubmodule.cmake`](../../cmake/LlamaCppSubmodule.cmake).
- The pinned llama.cpp adapter API replaces a context's full LoRA list; `MultiLoRAManager` rebuilds that list on apply/remove to preserve other adapters attached to the same context.
- The Gemma 4 service uses its own container, loopback ports, and persistent data volume. It does not replace or share data with the standard DevDB, the existing LLM DevDB, or the traceability pilot.
- Copilot access requires an explicit local MCP configuration; no workspace registration is supplied. The standalone adapter exposes mutation tools and OCC does not reliably prevent lost updates; coordinate writers and never commit credentials. See the [adapter safety guidance](../../tools/themisdb-devdb-mcp/README.md). End-to-end Copilot inference remains unverified; health/readiness alone does not establish that the model loaded.
- TinyLlama remains the pinned model for distribution and fast CI/smoke tests; it is not the local Gemma 4 DevDB model.

## .github/workflows/codeql.yml
- Kategorie: build_test_ci
- Hash: `e578581a55abf58d`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-artifact-size.yml
- Kategorie: build_test_ci
- Hash: `4cf20be878c11a7d`
- Titel: (binary or unreadable)

## .github/workflows/release-docker-approval.yml
- Kategorie: build_test_ci
- Hash: `02a843d38264148b`
- Titel: (binary or unreadable)

## .github/workflows/release-linux-distro-approval.yml
- Kategorie: build_test_ci
- Hash: `6742891778f33a9e`
- Titel: (binary or unreadable)
## .github/workflows/benchmark-gate.yml
- Kategorie: build_test_ci
- Hash: `309853bfd5cb3404`
- Titel: (binary or unreadable)

## .github/workflows/benchmark-performance-gate.yml
- Kategorie: build_test_ci
- Hash: `d8d5b67b7db5a7e7`
- Titel: (binary or unreadable)

## .github/workflows/benchmark-thematic-suites.yml
- Kategorie: build_test_ci
- Hash: `3ab6e09c82cf28d5`
- Titel: (binary or unreadable)

## .github/workflows/build-benchmarks.yml
- Kategorie: build_test_ci
- Hash: `bab231bbf89c1fb2`
- Titel: (binary or unreadable)

## .github/workflows/build-clang-fast.yml
- Kategorie: build_test_ci
- Hash: `15b9b52665ee7c0a`
- Titel: (binary or unreadable)

## .github/workflows/build-content-regression.yml
- Kategorie: build_test_ci
- Hash: `f994e19edeb4b8c4`
- Titel: (binary or unreadable)

## .github/workflows/build-llama-submodule.yml
- Kategorie: build_test_ci
- Hash: `faeaf60b5d4092e5`
- Titel: (binary or unreadable)

## .github/workflows/build-llm-inference.yml
- Kategorie: build_test_ci
- Hash: `9de642155a11ae95`
- Titel: (binary or unreadable)

## .github/workflows/build-mainline.yml
- Kategorie: build_test_ci
- Hash: `862b1f462515f979`
- Titel: (binary or unreadable)

## .github/workflows/build-ollama-router.yml
- Kategorie: build_test_ci
- Hash: `bd8c284606516b4a`
- Titel: (binary or unreadable)

## .github/workflows/build-sanitizer-nightly.yml
- Kategorie: build_test_ci
- Hash: `f1f1d35e301ee4da`
- Titel: (binary or unreadable)

## .github/workflows/build-wave-a-gpu.yml
- Kategorie: build_test_ci
- Hash: `fc00bbc80630d16a`
- Titel: (binary or unreadable)

## .github/workflows/build-wave-b-llm-benchmarks.yml
- Kategorie: build_test_ci
- Hash: `70187c54ec2a0c62`
- Titel: (binary or unreadable)

## .github/workflows/build-wave-b-transaction.yml
- Kategorie: build_test_ci
- Hash: `11638149a4e2e90d`
- Titel: (binary or unreadable)

## .github/workflows/build-widget.yml
- Kategorie: build_test_ci
- Hash: `333dca1d67704b88`
- Titel: (binary or unreadable)

## .github/workflows/compliance-governance-gates.yml
- Kategorie: build_test_ci
- Hash: `19b2b1637baae2d0`
- Titel: (binary or unreadable)

## .github/workflows/compliance-supply-chain.yml
- Kategorie: build_test_ci
- Hash: `5dbcddb3bfffb4cf`
- Titel: (binary or unreadable)

## .github/workflows/copilot-setup-steps.yml
- Kategorie: build_test_ci
- Hash: `36b42d96f79f1154`
- Titel: (binary or unreadable)

## .github/workflows/coverage-report-nightly.yml
- Kategorie: build_test_ci
- Hash: `0995ae5e89b27657`
- Titel: (binary or unreadable)

## .github/workflows/crda.yml
- Kategorie: build_test_ci
- Hash: `509bb89c7ce7b29b`
- Titel: (binary or unreadable)

## .github/workflows/edition-hyperscaler-ci.yml
- Kategorie: build_test_ci
- Hash: `28226e12f220a5aa`
- Titel: (binary or unreadable)

## .github/workflows/ga-promotion-signoff.yml
- Kategorie: build_test_ci
- Hash: `0504f6c35f3b5483`
- Titel: (binary or unreadable)

## .github/workflows/gate-copilot-regression.yml
- Kategorie: build_test_ci
- Hash: `3e82800074d2f920`
- Titel: (binary or unreadable)

## .github/workflows/gate-distributed-knowledge.yml
- Kategorie: build_test_ci
- Hash: `c7e5532fe414c093`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-benchmark-ctest.yml
- Kategorie: build_test_ci
- Hash: `6a3006d44f825545`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-community-failclosed.yml
- Kategorie: build_test_ci
- Hash: `691a813ef1b4aeaf`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-core.yml
- Kategorie: build_test_ci
- Hash: `43a5e2e79db86c3c`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-doc-metadata.yml
- Kategorie: build_test_ci
- Hash: `f96497c58ed7ffde`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-doxygen-governance.yml
- Kategorie: build_test_ci
- Hash: `479982314e27ab84`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-edition-license.yml
- Kategorie: build_test_ci
- Hash: `fcbbcd8d3862017e`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-file-size.yml
- Kategorie: build_test_ci
- Hash: `135d950f54f82852`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-final-runtime-api.yml
- Kategorie: build_test_ci
- Hash: `bd036cb6dc617803`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-hash-sbom.yml
- Kategorie: build_test_ci
- Hash: `7fd779099ad05acf`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-merge-readiness.yml
- Kategorie: build_test_ci
- Hash: `93c8b14e778547eb`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-module-doxygen-xml.yml
- Kategorie: build_test_ci
- Hash: `c1f3ad7608a14ce0`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-plugin-boundary.yml
- Kategorie: build_test_ci
- Hash: `2c15d581ef6a54ee`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-primary-doc-structure.yml
- Kategorie: build_test_ci
- Hash: `b2a4d2b95c1e6478`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-eval.yml
- Kategorie: build_test_ci
- Hash: `47f58bc6602bde3a`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-phase10.yml
- Kategorie: build_test_ci
- Hash: `b474978a1c35168e`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-phase7.yml
- Kategorie: build_test_ci
- Hash: `23f49800d43eff71`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-phase8.yml
- Kategorie: build_test_ci
- Hash: `c3f09e5ae6aaf17d`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-phase9.yml
- Kategorie: build_test_ci
- Hash: `e37807244f969cdc`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-security.yml
- Kategorie: build_test_ci
- Hash: `10400bfd3301a959`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-rag-version.yml
- Kategorie: build_test_ci
- Hash: `0996b818299147be`
- Titel: (binary or unreadable)

## .github/workflows/gate-pr-version-targeting.yml
- Kategorie: build_test_ci
- Hash: `12c13bdd414845a6`
- Titel: (binary or unreadable)

## .github/workflows/gate-release-benchmark-validation.yml
- Kategorie: build_test_ci
- Hash: `b566fb9b506dabe2`
- Titel: (binary or unreadable)

## .github/workflows/gate-wave-closure.yml
- Kategorie: build_test_ci
- Hash: `9f54b1f2d511283b`
- Titel: (binary or unreadable)

## .github/workflows/gate-workflow-guidelines.yml
- Kategorie: build_test_ci
- Hash: `00e5a15fff768200`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-ai-working.yml
- Kategorie: build_test_ci
- Hash: `7c4ae809c5a90465`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-architecture-ci.yml
- Kategorie: build_test_ci
- Hash: `5de7dc9f02ca5b0a`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-build-issues.yml
- Kategorie: build_test_ci
- Hash: `49016090895e244c`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-ci-health.yml
- Kategorie: build_test_ci
- Hash: `669d063886d74e46`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-compendium-sync.yml
- Kategorie: build_test_ci
- Hash: `508be017b1d19c86`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-copilot-roadmap-queue.yml
- Kategorie: build_test_ci
- Hash: `64dc67aa9af934b5`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-ctest-evidence-monitor.yml
- Kategorie: build_test_ci
- Hash: `5f97cff6751cf9f2`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-developer-diaries.yml
- Kategorie: build_test_ci
- Hash: `26637f6d00d534c1`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-docs-db-build.yml
- Kategorie: build_test_ci
- Hash: `37587af533fb23e5`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-docs.yml
- Kategorie: build_test_ci
- Hash: `2d65dac9b2c8cb18`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-housekeeping.yml
- Kategorie: build_test_ci
- Hash: `742a5362664e9e90`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-issues.yml
- Kategorie: build_test_ci
- Hash: `e0e85a53d7345766`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-label-aliases.yml
- Kategorie: build_test_ci
- Hash: `d067528b2d3d7bdf`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-labels-canonical.yml
- Kategorie: build_test_ci
- Hash: `97ce335034a75e2b`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-milestones-canonical.yml
- Kategorie: build_test_ci
- Hash: `701af900599ea99f`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-pr-failure-diagnosis.yml
- Kategorie: build_test_ci
- Hash: `b79589fd7d1fe9cd`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-soll-ist-gap-issues.yml
- Kategorie: build_test_ci
- Hash: `510c48e9d9aea86c`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-source-audit.yml
- Kategorie: build_test_ci
- Hash: `ed3be1a8e71cef79`
- Titel: (binary or unreadable)

## .github/workflows/maintenance-workflow-guardrails-observe.yml
- Kategorie: build_test_ci
- Hash: `14e4ba9cb73973f3`
- Titel: (binary or unreadable)

## .github/workflows/msvc.yml
- Kategorie: build_test_ci
- Hash: `19ffd10d05209ad8`
- Titel: (binary or unreadable)

## .github/workflows/nightly-governance-audit.yml
- Kategorie: build_test_ci
- Hash: `0f7321058469063b`
- Titel: (binary or unreadable)

## .github/workflows/postgres-jdbc-benchbase-smoke.yml
- Kategorie: build_test_ci
- Hash: `258d1d0748a66e2a`
- Titel: (binary or unreadable)

## .github/workflows/publish-wiki.yml
- Kategorie: build_test_ci
- Hash: `8a8da7e0b349e7dd`
- Titel: (binary or unreadable)

## .github/workflows/release-build-matrix.yml
- Kategorie: build_test_ci
- Hash: `7521f334e2210de9`
- Titel: (binary or unreadable)

## .github/workflows/release-changelog.yml
- Kategorie: build_test_ci
- Hash: `ea55755e9ba1cf51`
- Titel: (binary or unreadable)

## .github/workflows/release-devdb-vscode.yml
- Kategorie: build_test_ci
- Hash: `77250212b10ec85a`
- Titel: (binary or unreadable)

## .github/workflows/release-docker-image.yml
- Kategorie: build_test_ci
- Hash: `616812bbc4a7b3fd`
- Titel: (binary or unreadable)

## .github/workflows/release-evidence-chain.yml
- Kategorie: build_test_ci
- Hash: `e29a6e23481252bf`
- Titel: (binary or unreadable)

## .github/workflows/release-linux-distribution.yml
- Kategorie: build_test_ci
- Hash: `51ca12aaecf9d806`
- Titel: (binary or unreadable)

## .github/workflows/release-mainline-approval.yml
- Kategorie: build_test_ci
- Hash: `0c52927fd55000ec`
- Titel: (binary or unreadable)

## .github/workflows/release-mainline.yml
- Kategorie: build_test_ci
- Hash: `369b018c0f8e5bf3`
- Titel: (binary or unreadable)

## .github/workflows/release-nightly.yml
- Kategorie: build_test_ci
- Hash: `dfb9908c3ebd5f94`
- Titel: (binary or unreadable)
