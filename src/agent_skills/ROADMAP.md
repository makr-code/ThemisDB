---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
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
documentation milestone: **DOC-WEEKLY-2026-49**. Canonical call/data evidence is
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

The standalone development install now exports a relocatable
`ThemisAgentSkills::themis_agent_skills` CMake target with dependency
discovery. The host still supplies the error-registry implementation, and
root-build packaging remains unchanged. On 2026-12-02, the standalone
`agent_skills_installed_package_consumer` CTest passed on Windows/MSVC and
Ubuntu/WSL2/GCC: it moved the install, built and ran a separate consumer, and
verified that disabling required OpenSSL discovery fails configuration.
The existing focused registry CTest passed on both as well; the Windows
symlink skips and WSL build-environment limits above still apply.

On 2026-12-02, a local exploratory MSVC 19.44 Release probe on Windows 11,
Core i9-10900K and a fixed NTFS volume created 1,000 manifests totaling
312,890 bytes (257 instruction bytes each). Across 20 sequential samples
after fixture creation, nearest-rank p95 was 1,568.09 ms for refresh,
2.7084 ms for list and 2.5372 ms for one load; whole-process peak working set
was 10,821,632 bytes including fixture creation. This shared-host, potentially
warm-cache run is not release-CI evidence or an isolated registry memory
measurement. Actual filesystem read bytes, resource I/O and backing disk
identity were not measured; the <=100 ms proposed target is not qualified.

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
  check and the revised implementation passed. The repository's focused suite
  does not yet include deterministic replacement-window coverage.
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
  and digest association after refresh; broader package-revision and
  host-association acceptance remains open.

### SKILL-FUNC-02 — Bounded discovery and read cost

- [ ] **Status / owner / scope:** open; Agent Skills core/performance maintainer.
  Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [read helpers](skill_registry.cpp) lines
  131–240, [refresh/list](skill_registry.cpp) lines 468–597. Defaults are
  16 KiB/1 MiB/1 MiB frontmatter/body/resource; discovery reads the whole
  manifest under the combined limit and can accept a body that load rejects
  under its separate limit. Whole-file reads use
  4,096-byte chunks, checking before append, not before physical consumption.
  `{roots:[R]}` has no entry-count/aggregate-byte/deadline bound; list copies
  and sorts every descriptor. Old/candidate snapshots and read copies coexist.
- **Target / decision:** Refine the existing 1,000-package performance task:
  distinguish accepted-content, logical-read and physical-read budgets.
  Choose count/aggregate scan and simultaneous-read/refresh bounds with host
  ownership before promising bounded total work. Zero instruction-body I/O
  is a proposal, not current behavior; use direct helpers, not an I/O facade.
- **Validation / acceptance:** The focused suite exercises limit−1, limit and
  limit+1 for frontmatter, combined manifest, instructions and resources,
  overflow rejection during refresh even with an empty root, and 1,000
  generated packages. If caps are approved,
  cap+1 must return the documented error and preserve old metadata, not
  truncate silently. Use the same focused CTest command as SKILL-FUNC-01.
  Separately record discovery/list/load time, bytes and peak memory with
  environment and fixture sizes; no latency threshold or result is invented.
  Instrumented read accounting must distinguish read-ahead from returned
  bytes; timing alone cannot prove zero body I/O.

### SKILL-FUNC-03 — Snapshot lifetime and trusted-root replacement

- [ ] **Status / owner / scope:** open; Agent Skills core maintainer, filesystem
  contract reviewer. Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [publication](skill_registry.cpp) lines
  463–575 retains the previous snapshot on failure; readers hold shared
  snapshots outside the lock. Concurrent refreshes publish on completion,
  not invocation order. [Path checks](skill_registry.cpp) lines 379–446
  precede open; root/package/parent replacement is not atomic. The existing
  [concurrency fixture](../../tests/agent_skills/test_skill_registry.cpp)
  lines 163–209 does not mutate selected file bytes.
- **Target / decision:** Refine the existing path-race and trusted-root task,
  retaining the prohibition on untrusted writers until an approved
  handle-relative/atomic-open strategy is implemented and tested. Define
  refresh scheduling/order and host lifetime responsibility, not an invented
  package transaction. Keep metadata publication distinct from file
  availability and revision work in SKILL-FUNC-01.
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

### SKILL-FUNC-04 — Direct composition and explicit host handoff

- [ ] **Status / owner / scope:** open; Agent Skills build owner with LLM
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
  calls exist; no production activation caller was found in the bounded
  `src/`, `include/`, `examples/` search.
- **Target / blocking decision:** Qualify existing direct typed
  registry/adapter composition, standalone installed consumers and modular/
  monolithic linkage (including shared error-registry implementation).
  Host owner must identify and approve an actual activation site before
  claiming production integration; its exact file is not established.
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

## Implementation Phases

### Phase 1: Design / API Contract
- [~] Review versioning, revision pinning and downstream header migration
  (SKILL-FUNC-01/04).
### Phase 2: Core Implementation
- [~] Qualify standalone and root-build integration across supported editions.
### Phase 3: Error Handling & Edge Cases
- [ ] Specify immutable-revision mismatch and trusted-root replacement behavior
  (SKILL-FUNC-01/03).
### Phase 4: Tests
- [~] Run independent core tests and LLM adapter policy/failure integration tests.
### Phase 5: Performance / Hardening
- [ ] Measure 1,000-package discovery and loading; retain the untrusted-writer
  restriction until an atomic filesystem strategy is implemented and tested
  (SKILL-FUNC-02/03).
### Phase 6: Documentation & Acceptance
- [ ] Record build, integration and benchmark evidence before closing extraction.

## Production Readiness Checklist

- [ ] Validate modular and monolithic build/link paths and installed headers.
- [ ] Confirm mode authorization and error propagation through the LLM adapter.
- [ ] Review package revision and host authorization contracts.

## Known Issues & Limitations

There is no immutable package revision, atomic path-open protection against
concurrent untrusted writers, or automatic authorization from skill text.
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
