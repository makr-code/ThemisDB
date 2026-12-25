---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-24"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Agent Skills roadmap

## Current Status

The registry core and LLM adapter have separate source and CMake ownership.
The existing namespace is preserved; the public header path changes. The
standalone target and focused tests do not establish deployment or release
qualification.

Source level: **level1**, SOT: **module-behavior / build-test**;
documentation milestone: **DOC-WEEKLY-2026-W51**. Canonical call/data evidence is
indexed in the [architecture](ARCHITECTURE.md#three-call-and-data-flows).

On 2026-12-01, the standalone Windows/MSVC registry target passed 16 cases;
5 symlink cases were skipped because symlink creation was not permitted.
On 2026-12-02, the focused registry suite passed 17 cases with the same five
symlink skips, including changed/deleted manifests and exact resource digests.
The subsequent boundary suite passed 22 cases with five symlink skips; it
exercised byte-limit boundaries, overflow rejection and 1,000-package
discovery. This functional fixture is not performance evidence.
The snapshot suite then passed 23 cases with five symlink skips, including
failed second-root refresh, retained metadata, unavailable files and recovery.
The subsequent Windows/MSVC suite passed 24 cases with five symlink skips.
Its non-ASCII directory case verifies a metadata error and retained snapshot;
before the fix, Windows threw during narrow-code-page conversion.
On 2026-12-02, a standalone Ubuntu 24.04.3 WSL2/GCC 13.3 Release build passed
all 29 focused cases, including all five symlink cases, using Linux temporary
fixtures. The build directory was on the Windows-mounted filesystem and Make
reported clock-skew warnings; GCC also reported an existing `u8path`
deprecation warning. This is not a clean product build or Windows symlink
coverage.
An isolated CPU-only LLM integration executable passed all 14 selected
SkillRegistry and SkillDelegationContext cases, including the corrected native
Asset Impact scenario and adapter digest output. The relevant registry,
storage, graph, time-series, adapter and test components were freshly built;
other unchanged dependencies were reused from an earlier build. This focused
link is not a clean full LLM or monolithic product build.
On 2026-12-02, the isolated LLM focused executable passed 17 selected cases,
including invalid adapter arguments, registry lifetime, null registration,
and loading without invoking another tool. The test source was rebuilt and
the executable relinked against existing snapshot dependencies.
After the limit-validation fix, the isolated LLM target passed 18 cases,
including rejection of stale tool outputs, refresh recovery and independent
resource digest changes; unchanged snapshot dependencies were reused.
On 2026-12-02, a fresh isolated Windows/MSVC standalone build and install
passed an independent consumer smoke test using the installed header and
library, required dependencies and host-supplied error registry. It exercised
discovery, loading, resource reads and manifest/resource SHA-256 values.
At that time the install did not provide a CMake package config; the consumer
linked the installed library directly.
On 2026-12-02, a separate Ubuntu 24.04.3 WSL2/GCC 13.3 consumer also passed
against the installed standalone archive and headers. Its own compilation
used only the installed include directory, while a separately compiled
host-provided error registry used repository headers. It checked discovery,
load, resource reads, both SHA-256 identities, and error-message linkage.
System dependencies were reused and Make reported clock-skew warnings on the
Windows-mounted build directory. This is not a clean product build or broader
Linux/platform qualification.

On 2026-12-11, a fresh Ubuntu/WSL2 Debug modular build under
`/mnt/f/ThemisDB/build-agent-skills-llm-integration` completed the
`module_llm_test_skill_registry_focused` target with pinned `llama.cpp`
commit `5795cac5b0002c70e177dab685a0c979b82074c9`. The registered
`test_skill_registry_LlmFocusedTests` CTest passed, as did the separate
`registry_AgentSkillsFocusedTests`; the combined focused run passed 2/2
tests. This closes the earlier post-correction rerun gap, but it is not
evidence for a clean full-product build, production host activation, or
release qualification. In the same build, the separate
`test_ai_orchestrator_LlmFocusedTests` and
`test_graph_bounded_bfs_GraphFocusedTests` suites also passed (2/2). Before
that rerun, two test fixtures were aligned with current fail-closed behavior:
the echo LLM reports successful generation explicitly, and the graph fixture
injects an ambiguous legacy adjacency key directly instead of admitting it
through the now-validating write API.

On 2026-12-11, the per-refresh entry and aggregate manifest-byte limits and
their boundary regressions were added. In the fresh Ubuntu/WSL2 Debug modular
build under `/mnt/f/ThemisDB/build-agent-skills-llm-integration`,
`module_agent_skills_registry_focused` built successfully and
`registry_AgentSkillsFocusedTests` passed. The focused executable includes the
entry/aggregate limit boundaries, failed-refresh snapshot retention and the
1,000-package discovery fixture. This is current functional coverage, not
calibrated performance or release evidence. The LLM adapter and
installed-package consumer paths remain subject to their separate evidence
boundaries.
On the active Windows/MSVC Debug build
`F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-e2e`, the direct CTest
`registry_AgentSkillsFocusedTests` passed in 12.89 seconds on 2026-12-11.
This closes the Windows Registry test-rerun gap for the bounded-discovery
change; it does not qualify the LLM target or installed-package consumer.
On the standalone WSL2/GCC build
`F:\ThemisDB\build-agent-skills-standalone`, the 2026-12-11 rerun passed both
`agent_skills_installed_package_consumer` (35.92 seconds) and
`registry_AgentSkillsFocusedTests` (0.38 seconds). The combined 2/2 CTest
result verifies the standalone install/consumer path and Registry suite for
this revision; it is not Windows consumer evidence or clean release/build
qualification.
On 2026-12-24, an Ubuntu 24.04/GCC 13.3 standalone Debug build passed the
registry, host-bootstrap and relocated installed-package consumer CTests
(3/3). The consumer check also verifies that deleting the installed public
header makes a fresh consumer build fail, rather than finding the source-tree
header. Commands:

```sh
cmake -S src/agent_skills -B /tmp/themis-9333-standalone -G Ninja -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/themis-9333-standalone --target module_agent_skills_registry_focused agent_skills_host_bootstrap_focused --parallel 2
ctest --test-dir /tmp/themis-9333-standalone -R '^(registry_AgentSkillsFocusedTests|agent_skills_installed_package_consumer|agent_skills_host_bootstrap_focused)$' --output-on-failure --no-tests=error
ctest --test-dir /tmp/themis-9333-standalone -R '^agent_skills_installed_package_consumer$' --output-on-failure --no-tests=error
```

The final command passed after adding the missing-header check. Both root
configuration commands below stopped at the missing pinned `llama.cpp`
submodule before generating build targets:

```sh
cmake -S . -B /tmp/themis-9333-modular -G Ninja -DTHEMIS_BUILD_MODULAR=ON -DTHEMIS_ENABLE_LLM=ON -DTHEMIS_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=
cmake -S . -B /tmp/themis-9333-monolithic -G Ninja -DTHEMIS_BUILD_MODULAR=OFF -DTHEMIS_ENABLE_LLM=ON -DTHEMIS_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=
```

Neither root link path nor root installed headers was validated by this run;
the checklist item remains open pending those builds and supported-matrix
evidence.
The repeat standalone run after the host-handoff change passed both CTests
again: `agent_skills_installed_package_consumer` in 169.17 seconds and
`registry_AgentSkillsFocusedTests` in 0.53 seconds, combined 2/2. The repeat
Windows/MSVC Registry CTest passed in 27.74 seconds. These timings are
repeat-evidence for the current worktree; they are not calibrated latency
targets or release benchmarks.
The separate 2026-12-11 Windows LLM focused-target build did not complete:
the shared `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-e2e` build
reported C1083/Permission denied for
`cmake/CMakeFiles/themis_base.dir/__/src/acceleration/vec_knn.cpp.obj`; Ninja
stopped while the build directory was also receiving shared activity.
CMake reported no source diagnostic for this attempt. This is not claimed as
a source compilation failure or test result; rerun after the shared build
directory is idle.

The standalone development install now exports a relocatable
`ThemisAgentSkills::themis_agent_skills` CMake target with dependency
discovery. The host still supplies the error-registry implementation, and
root-build packaging remains unchanged. On 2026-12-02, the standalone
`agent_skills_installed_package_consumer` CTest passed on Windows/MSVC and
Ubuntu/WSL2/GCC: it moved the install, built and ran a separate consumer, and
verified that disabling required OpenSSL discovery fails configuration.
The existing focused registry CTest passed on both as well; the Windows
symlink skips and WSL build-environment limits above still apply.
On 2026-12-11, a fresh standalone Ubuntu/WSL2 Debug build under
`/mnt/f/ThemisDB/build-agent-skills-standalone` rebuilt the current library
and registry fixture, then passed both CTests (2/2): the relocatable
`ThemisAgentSkills::themis_agent_skills` installed-package consumer and
`registry_AgentSkillsFocusedTests`. This verifies the current direct public
composition and host-supplied error-registry linkage, including the new scan
limits; it does not establish a production activation caller or the complete
supported build matrix.
On 2026-12-11, a fresh Windows/MSVC Debug standalone build under
`F:\CopilotSessionBuilds\ThemisDB\agent-skills-standalone-msvc` passed the
same two CTests (2/2). The rerun exposed and fixed the package test harness:
the consumer now receives the transitive `fmt` package directory required by
spdlog and a scoped vcpkg runtime DLL directory for its nested CTest. The
existing Ubuntu/WSL2 standalone pair still passed after that harness change.
This closes current Windows/MSVC and WSL standalone consumer evidence, but not
production host activation or an exhaustive supported-platform matrix.

On 2026-12-02, a local exploratory MSVC 19.44 Release probe on Windows 11,
Core i9-10900K and a fixed NTFS volume created 1,000 manifests totaling
312,890 bytes (257 instruction bytes each). Across 20 sequential samples
after fixture creation, nearest-rank p95 was 1,568.09 ms for refresh,
2.7084 ms for list and 2.5372 ms for one load; whole-process peak working set
was 10,821,632 bytes including fixture creation. This shared-host, potentially
warm-cache run is not release-CI evidence or an isolated registry memory
measurement. Actual filesystem read bytes, resource I/O and backing disk
identity were not measured; the <=100 ms proposed target is not qualified.

On 2026-12-11, a dedicated Google Benchmark target and CTest smoke were added.
In a fresh Release build on WSL2 using the Windows-mounted F: filesystem,
1,000 manifests totaling 85,780 bytes were created outside the measured
window. Across 20 one-iteration repetitions, nearest-rank p95 was 51.377 ms
for refresh, 1.107 ms for list and 88.318 us for one selected load. After the
handle-bound no-follow implementation, the same benchmark profile measured
69.085 ms refresh p95, 1.190 ms list p95 and 88.586 us load p95. The
benchmark reports package and manifest-byte counters plus mean, median and p95.
The run is reproducible local evidence, not a release-CI baseline or approval
of the proposed <=100 ms gate: storage identity, representative hardware and
physical read accounting remain open.

## Planned Features

The four packets below refine the existing revision, performance, path-race
and extraction/integration work; they do not add a competing delegation
project. Target: v3.0.0; architecture choices remain unapproved.

## Priority action packets

### SKILL-FUNC-01 — Selected metadata versus content identity

- [~] **Status / owner / scope:** partial implementation; Agent Skills core maintainer, host
  consumer review. Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [load/resource](skill_registry.cpp) compares
  the current whole-manifest SHA-256 against discovery; a mismatch fails.
  Discovery reparses the bounded manifest used for the digest before publishing
  metadata, avoiding mismatched metadata and digest from separate reads.
  An isolated, test-only instrumented probe deterministically replaced the
  manifest between reads: the previous implementation failed its consistency
  check and the revised implementation passed. Additive pinned overloads now
  accept `load(name, revision_sha256)` and
  `readResourceWithRevision(name, path, revision_sha256)`; malformed or stale
  pins fail with `ERR_LLM_SKILL_INVALID_METADATA`.
  The optional LLM tools now accept the same revision as an optional input and
  forward it to those pinned overloads; malformed or stale tool pins return no
  success content.
  Resource reads return a digest of current bytes but do not pin resource
  contents across calls or establish an atomic package revision.
- **Target / decision:** Refine the existing immutable revision task beyond
  the current changed-manifest rejection and per-read resource digest. Specify
  which manifest/body/resource bytes and canonical root/relative path identify
  a package selection, and ownership of identity verification at the host.
  A name is not a digest. Do not silently promise immutable resources, hash
  all resources during discovery, or change result shapes without contract
  approval.
- **Validation / acceptance:** Extend the existing core fixture with same-name
  body edits, description edits, resource edits and manifest removal after
  refresh; assert revision/mismatch behavior with exact selected bytes/path
  and no stale success payload on
  error. Include missing/invalid UTF-8 and size-limit cases. Run
  `ctest --test-dir <configured-core-build> -R registry_AgentSkillsFocusedTests --output-on-failure`.
  Success requires explicit header/implementation agreement and no unbounded
  eager resource hydration. The focused Windows suite now checks body and
  description changes, manifest removal, refreshed selection and exact SHA-256
  values. The adapter fixture also checks stale errors without success fields
  and digest association after refresh. The 2026-12-11
  `test_skill_registry_LlmFocusedTests` CTest passed after adding exact pin,
  stale pin and malformed/non-string pin coverage for both load and resource
  tools. Broader immutable multi-file package revision and host association
  remain open.

### SKILL-FUNC-02 — Bounded discovery and read cost

- [~] **Status / owner / scope:** partial; Agent Skills core/performance maintainer.
  Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [read helpers](skill_registry.cpp) lines
  162–208, [refresh/list](skill_registry.cpp) lines 436–612. Defaults are
  16 KiB/1 MiB/1 MiB frontmatter/body/resource; discovery reads the whole
  manifest under the combined limit and now also enforces the separate
  instruction-body limit before publishing a descriptor. Refresh now also
  defaults to 4,096 immediate entries and 64 MiB of aggregate manifest bytes
  across all roots; both limits are configurable. Every immediate child entry,
  including non-directories, consumes the entry budget. Each whole manifest is
  read once, under both the per-manifest combined limit and remaining aggregate
  allowance, and the same bytes provide metadata and the revision digest.
  Exceeding either scan budget fails the refresh without replacing the prior
  snapshot. Whole-file reads use chunks up to 4,096 bytes and cap each request
  at the remaining allowance plus a one-byte overflow sentinel. Thus a file
  that grows after its size preflight can add at most one consumed byte per
  manifest read; instrumented read accounting is still needed to verify
  physical bytes. There is no deadline or configured-root-count limit; list
  copies and sorts every descriptor, and old/candidate snapshots coexist.
- **Target / decision:** Refine the existing 1,000-package performance task:
  distinguish accepted-content, logical-read and physical-read budgets.
  The entry and aggregate manifest defaults are now explicit starting
  ceilings, not calibrated timing or release guarantees. Choose any
  simultaneous-read/refresh bound with host ownership before promising
  bounded total work. Zero instruction-body I/O is a proposal, not current
  behavior; use direct helpers, not an I/O facade.
- **Validation / acceptance:** The focused suite exercises limit−1, limit and
  limit+1 for frontmatter, combined manifest, instructions and resources,
  overflow rejection during refresh even with an empty root, exactly-at-limit
  and cap+1 entry/aggregate budgets across roots, failed-refresh snapshot
  retention, and 1,000 generated packages. Cap+1 returns
  `ERR_LLM_SKILL_SCAN_LIMIT`; results are never silently truncated. Use the
  same focused CTest command as SKILL-FUNC-01.
  Separately record discovery/list/load time, bytes and peak memory with
  environment and fixture sizes; no latency threshold or result is invented.
  Instrumented read accounting must distinguish read-ahead from returned
  bytes; timing alone cannot prove zero body I/O. The 1,000-package fixture
  remains below both defaults; this is functional coverage, not performance
  evidence.

### SKILL-FUNC-03 — Snapshot lifetime and trusted-root replacement

- [x] **Status / owner / scope:** implemented; Agent Skills core maintainer, filesystem
  contract reviewer. Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [publication](skill_registry.cpp) retains
  the previous snapshot on failure; readers hold shared
  snapshots outside the lock. Concurrent refreshes publish on completion,
  not invocation order. POSIX walks the absolute package path with
  `openat`/`O_NOFOLLOW`; Windows rejects reparse components and compares each
  opened handle's resolved path with the selected path before reading. The existing
  [concurrency fixture](../../tests/agent_skills/test_skill_registry.cpp)
  lines 163–209 does not mutate selected file bytes.
- **Target / decision:** The refresh scheduling contract is now explicit:
  concurrent calls publish complete snapshots in completion order; hosts that
  require invocation order or latest-started-wins semantics must serialize
  calls externally. Selected manifest/resource paths now use handle-bound
  reads: POSIX walks from `/` through `openat`/`O_NOFOLLOW`, and Windows opens
  each component with `FILE_FLAG_OPEN_REPARSE_POINT`, validates the handle type
  and compares its final resolved path with the expected path. Configured roots
  remain trusted admission sources; the prior TOCTOU writer restriction is no
  longer the reason for that trust. Keep metadata publication distinct from
  file availability and revision work in SKILL-FUNC-01.
- **Validation / acceptance:** With bounded fixture iterations and barriers,
  prove complete old/new list outputs, failure-retained metadata after a bad
  second root/duplicate name, and errors rather than content when selected
  files disappear. The focused suite now covers second-root errors, retained
  descriptors, missing manifests and recovery. The concurrent fixture uses
  barriers to observe old and new snapshots before and after the first refresh,
  then checks complete names during repeated refreshes. It does not force a
  read at an internal publication point or mutate package bytes.
  Preserve existing symlink-replacement regressions; the standalone WSL2 run
  executed all five cases, while Windows skipped them. Add deterministic
  replacement-window coverage for the approved strategy before relaxing the
  writer restriction. Run the core focused CTest under its existing
  120-second timeout; no crash or partial publication is acceptable.
  On 2026-12-11, the standalone WSL2/GCC and Windows/MSVC suites passed a
  deterministic package-directory removal/recovery fixture. Removing the
  package returned NOT_FOUND for load and resource reads while preserving the
  existing list snapshot; recreating the package and refreshing recovered load
  and resource operations. This closes package disappearance/recovery coverage,
  not multi-file package transaction identity.
  The 2026-12-11 full registry suites passed on Windows/MSVC and WSL2/GCC
  after the handle-bound implementation, and both installed-package consumer
  CTests passed with the resulting library. A dedicated resource replacement
  stress test alternated a regular file with an external symlink for 400
  replacements and 4,000 reads; the WSL2 run passed 10/10 repetitions without
  returning external content.

### SKILL-FUNC-04 — Direct composition and explicit host handoff

- [~] **Status / owner / scope:** partial; Agent Skills build owner with LLM
  adapter/host maintainers. Known files: `src/agent_skills/CMakeLists.txt`,
  `tests/agent_skills/CMakeLists.txt`, `cmake/CMakeLists.txt`,
  `cmake/ModularBuild.cmake`, `include/llm/skill_tool_adapter.h`,
  `src/llm/skill_tool_adapter.cpp`, `tests/llm/test_skill_registry.cpp`,
  `tests/llm/CMakeLists.txt`, `tests/CMakeLists.txt`. These are future packet
  ownership references, not edit authorization for this review.
- **Source evidence / observed:** [adapter](../llm/skill_tool_adapter.cpp)
  retains the registry but projects away the descriptor root; resource output
  echoes the request path and includes manifest and resource digests, not an
  immutable opened-file identity.
  [ordinary dispatch](../llm/ai_orchestrator.cpp) lines 450–550 applies mode
  checks separately from delegated execution. Build inclusion and fixture
  calls exist, and `main_server` now owns the process runtime; there is still
  no production transport caller of trusted selection activation.
- **Target / blocking decision:** Qualify existing direct typed
  registry/adapter composition, standalone installed consumers and modular/
  monolithic linkage (including shared error-registry implementation).
  Host owner must identify and approve an authenticated transport-to-selection
  caller before claiming production serving integration.
  Specify a host-owned association of selected name/root/path/current bytes
  with each later authorized operation, reconciling revision decisions from
  SKILL-FUNC-01. Preserve existing delegation; do not reimplement it, equate
  package loading with execution admission, or add a universal facade.
- **Validation / acceptance:** In a configured LLM build run
  `ctest --test-dir <configured-llm-build> -R LlmSkillRegistryFocusedTests --output-on-failure`
  (confirm alias with `ctest -N` first). Extend the existing optional-tool
  fixtures for required string inputs, absent success fields on errors,
  deny-before-allow, callback lifetime after host shared-pointer release and
  selected identity association. The focused tests cover the first four and
  loading without invoking another registered tool; host identity association
  remains open. Define handling for extra JSON fields
  rather than treating schemas as enforced. Retain null/conflict checks and
  document that registration must be host-serialized unless atomicity is
  separately provided. Extend the Windows installed-consumer evidence to the
  supported build matrix and record clean build-matrix evidence before closure. A host test
  must show load success does not itself invoke a tool/database action.
  Runtime validation now rejects extra JSON fields for `list_skills`,
  `load_skill`, and `read_skill_resource` with `ERR_TOOL_INVALID_INPUT`;
  valid calls and no-success-fields-on-error behavior remain unchanged.
  On 2026-12-11, the WSL LLM focused rebuild completed after a shared
  `HttpServer` lambda capture was corrected. The adapter fixtures use explicit
  `json::object()` values for `list_skills`, matching its object schema;
  all 18 GTest cases passed as `test_skill_registry_LlmFocusedTests` (1/1
  CTest). Callback lifetime and loading without effect-tool invocation are
  covered by that suite; production host identity association remains open.

## Implementation Phases

### Phase 1: Design / API Contract
- [~] Review versioning, revision pinning and downstream header migration
  (SKILL-FUNC-01/04).
### Phase 2: Core Implementation
- [~] Qualify standalone and root-build integration across supported editions.
### Phase 3: Error Handling & Edge Cases
- [~] Specify immutable-revision mismatch and trusted-root replacement behavior
  (SKILL-FUNC-01/03).
### Phase 4: Tests
- [~] Run independent core tests and LLM adapter policy/failure integration tests.
### Phase 5: Performance / Hardening
- [~] Measure 1,000-package discovery and loading; retain roots as trusted
  admission sources until package identity/source authorization is approved
  (SKILL-FUNC-02/01/04).
### Phase 6: Documentation & Acceptance
- [~] Record build, integration and benchmark evidence before closing extraction.

## Production Readiness Checklist

- [ ] Validate modular and monolithic build/link paths and installed headers.
- [x] Confirm mode authorization and error propagation through the LLM adapter.
- [ ] Review package revision and host authorization contracts.

## Human Approval Gates

- [x] **SKILL-OPEN-01 — approved atomic-open strategy and owner.** Selected
  one reviewed, cross-platform strategy that binds path validation to the file
  handle, rejects symlink/reparse replacement, and supplies deterministic
  replacement fixtures. Owner: Agent Skills core maintainer. Windows/MSVC and WSL2/GCC registry suites and the WSL
  replacement stress test pass. The trusted-root rule remains only as a
  source-admission invariant and can be replaced independently by a reviewed
  package-admission/identity policy under `SKILL-HOST-01`.
- [~] **SKILL-HOST-01 — production host activation.** Approval to proceed was
  accepted by `makr-code` on 2026-12-14. The implementation target is the
  authenticated LLM/RAG ingress owned by `HttpServer` (including
  `POST /api/v1/llm/aql/rag`); the owning module is `server`, while an
  individual maintainer is not recorded. This approval authorizes
  implementation against that seam; it does not mean activation is complete.
  `HttpServer` owns a read-only `SkillRegistry` when the operator supplies
  absolute `THEMIS_AGENT_SKILLS_ROOT`; startup scans once and aborts if the
  configured root is invalid. The catalog endpoints use `llm.skill.list` and
  exact-name `llm.skill.read`; exact manifest SHA-256 is required and loaded
  instructions are marked untrusted. The additional opt-in
  `POST /api/v1/llm/rag` handoff accepts one selected skill only when both
  `llm.skill.read` for that exact package and `data.read` for the requested
  collection succeed for the same non-empty verified principal and non-empty
  tenant; missing either value denies a selected-skill request. Its default
  instruction budget is 16 KiB, selection is request-scoped, each incoming
  request rechecks authorization, and no reusable delegation capability is
  created. The skill is untrusted RAG context only; tools, scripts, mutations,
  and publication remain disabled.
  **Revocation and expiry decision:** selection ends with the request and is
  never carried into later requests; there is no user-selected TTL or persistent
  grant. Revoking a grant affects subsequent requests after the active policy
  engine accepts the update; an in-flight request cannot be recalled. Static
  policy-file changes require the host's supported reload or restart. A changed
  or removed pinned package fails its next load; new package discovery requires
  restart. The current retrieval deadline is cooperative and does not bound
  synchronous inference. Thus the host flow is source-wired, not production
  qualified. Test execution, request lifetime/timeout, operational root
  protection and supported-platform qualification remain open. No tool
  handlers are registered and no Excerpt bridge is added; MCP network handler
  dispatch remains disabled pending resource authorization. Keep Excerpt data
  and operations unavailable until their admission, rights and ingress gates
  pass.
  Separately, a process host and authenticated HTTP transport are implemented;
  production gates remain open.
  `AgentSkillsHostRuntime` in `src/llm/` is owned by `main_server`; it uses an
  explicit configured root, synchronous startup refresh, validated mode spec,
  required/optional readiness policy and a retained selection issuer. The
  approved serving transport is `GET/POST /api/v1/agent/skills` in `HttpServer`,
  attached before listener readiness and registered under the `llm` route
  scope. It requires a verified principal and tenant, exact policy grants for
  non-admin callers, and rejects a supplied tenant header that differs from
  the authenticated tenant. GET returns metadata only. POST accepts exactly
  `name`, `revision_sha256` and `prompt`, checks the pinned revision before
  inference, creates a fresh per-request orchestrator, disables retrieval,
  supplies selected instructions as untrusted guidance, and exposes only the
  three read-only selection-bound tools with a 512-token maximum. Tool JSON
  cannot supply caller identity or replace the selected package identity.
  The modular LLM inventory previously included `domain_follower.cpp` to
  address missing `DomainFollower` link definitions. Review fix `3760d019`
  removed that incomplete integration and deleted the file; the current
  [modular inventory](../../cmake/ModularBuild.cmake) no longer includes it.
  The Windows Debug `themis_server` target built successfully on 2026-12-12,
  before the rollback; it does not validate the current LoRA RPC startup path.
  `test_route_authorization_ingress_server_FocusedTests` passed 1/1 and
  exercises the actual loopback TCP listener for metadata-only listing,
  missing authentication, missing exact policy grant, tenant mismatch, stale
  revision rejection before inference, successful fake-provider inference,
  and draining two concurrent in-flight inferences before shutdown returns.
  On 2026-12-13, the rebuilt listener target passed
  `test_route_authorization_ingress_server_FocusedTests` (1/1, 109.54 s);
  the direct `AgentSkillsInferenceDrainsBeforeServerStopReturns` GoogleTest
  also passed (1/1, 8.198 s) and then passed three consecutive repetitions
  (3/3). Both provider calls entered before shutdown;
  stop remained blocked until both were released and completed with HTTP 200.
  This is bounded two-request drain evidence, not sustained-load or bounded
  shutdown evidence.
  `test_agent_skills_host_bootstrap_LlmFocusedTests` also passed 1/1, covering
  the host startup/runtime contract.
  The endpoint is one-shot and is not a multi-step agent loop. It grants no
  database, retrieval or effect operation. The launched
  `agent_skills_server_process_e2e` passed 1/1, verifying authenticated
  metadata-only listing, unauthenticated denial, tenant binding, and denial of
  POST for a principal with only the list grant. The listener and process tests
  passed together 2/2 on the final rerun. Broader drain-under-load evidence,
  WIX installer/release-package deployment, delegated action authorization,
  the full product and platform build matrix remain open.
  Human transport and E2E acceptance for this Agent Skills scope was granted
  on 2026-12-13. This approval does not mark registered MSI
  install/upgrade/uninstall, delegated-effect authorization, sustained-load
  qualification, or overall production/GA readiness complete.
  A fresh Windows Debug run also staged the `runtime` install
  component with `cmake --install ... --component runtime` and passed the same
  process E2E against the staged `bin\themis_server.exe`; this is install-tree
  evidence, not an archive/installer test. The two Skills-specific listener
  GTests passed directly together (2/2, 12.4 seconds). A later combined CTest
  rerun passed the process E2E but timed out the full listener suite at its
  120-second limit during concurrent builds; it is not a combined pass.
  A component-scoped CPack ZIP was then generated with
  `CPACK_ARCHIVE_COMPONENT_INSTALL=ON` and
  `CPACK_COMPONENTS_ALL=runtime`. After extraction, the process E2E passed
  against the archive's `bin\themis_server.exe`, verifying authenticated
  listing, tenant binding and exact list-only policy. A subsequent full
  monolithic Windows Debug CPack ZIP was generated after building the missing
  Geo shader and `themis-vector-legacy-assessment` tool. Extraction confirmed
  `themis_server.exe`, `haversine_distance.comp.spv`, and the assessment tool
  were present; the process E2E passed against that archive's server binary.
  CPack emitted developer warnings for CMP0207 path normalization. WIX
  generation initially lacked `candle.exe`; a repository-signature-verified
  WiX 3.14.1 NuGet package was then staged temporarily. WiX Light failed under
  the long temp path with LGHT0103 for staged files whose path length was 283
  characters, even though those files existed. Repeating with the short
  output prefix `C:\wxs-agent\packages` generated the 151,114,552-byte MSI.
  Windows Installer administrative extraction succeeded and the Skills
  process E2E passed against the extracted `themis_server.exe`. This validates
  MSI payload extraction, not a registered install/upgrade/uninstall. The MSI
  component allow-list is `runtime;tools;models;documentation`, so it omits
  the `shaders` component; the extracted MSI contained no SPIR-V files, unlike
  the ZIP. Shader availability is not covered by this Skills E2E. The main
  configuration schema advertises `llm.orchestrator` at the `llm` level and
  rejects invalid/unknown orchestrator fields.

## Known Issues & Limitations

There is no immutable multi-file package revision or automatic authorization
from skill text. Individual selected-file reads are handle-bound and reject
symlink/reparse redirection.
The corrected Asset Impact scenario passed a focused mixed-artifact integration
run; clean full-build and broader platform qualification remain open.
Module-local supplementary docs and generated module evidence are missing;
see [context limits](ARCHITECTURE.md#target-missing-context-and-non-goals).
The developer-wiki inventory timestamp/source count is not current worktree
validation.

## Breaking Changes

Replace `llm/skill_registry.h` with `agent_skills/skill_registry.h` for the
registry and `llm/skill_tool_adapter.h` for the adapter. Link the new target.
The `themis::llm` namespace is unchanged; binary consumers should rebuild.
