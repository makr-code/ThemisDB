---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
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
documentation milestone: **DOC-WEEKLY-2026-49**. The following execution
history is retained from the existing roadmap, not rerun or independently
verified by this documentation-only source review. No build, test runtime or
performance evidence was obtained here. Canonical call/data evidence is
indexed in the [architecture](ARCHITECTURE.md#three-call-and-data-flows).

On Windows/MSVC, both the standalone target and the modular root focused
target built and ran: 13 registry cases passed and 5 symlink cases were
skipped because symlink creation was not permitted. The modular LLM focused
target also built with GPU and Vulkan disabled: its three adapter tests passed,
but the full 14-case suite failed one native Asset Impact test before the JSON
round-trip correction. A post-correction integration rerun is pending. The
monolithic product target remains unvalidated.
The standalone development install also staged the library and public headers;
an installed consumer build has not yet been verified.

## Planned Features

The four packets below refine the existing revision, performance, path-race
and extraction/integration work; they do not add a competing delegation
project. Target: v3.0.0; architecture choices remain unapproved.

## Priority action packets

### SKILL-FUNC-01 — Selected metadata versus content identity

- [ ] **Status / owner / scope:** open; Agent Skills core maintainer, host
  consumer review. Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [load/resource](skill_registry.cpp) lines
  599–696 compares only name/description on load; resource reads do not
  reparse the manifest. `{name:"weather", root:R/weather}` can select body B
  after discovery of body A; `{name,path}` returns current resource bytes
  without revision provenance. Header “changed since discovery” wording is
  broader than this implementation.
- **Target / decision:** Refine the existing immutable revision task: decide
  whether changes are rejected or explicitly returned as a new selected
  revision. Specify which manifest/body/resource bytes and canonical
  root/relative path identify the selection, and ownership of identity
  verification at the host. A name is not a digest. Do not silently promise
  immutable resources, hash all resources during discovery, or pick a new
  public result shape without contract approval.
- **Validation / acceptance:** Extend the existing core fixture with same-name
  body edits, description edits, resource edits and manifest removal after
  refresh; assert current outcomes first, then the approved revision/mismatch
  behavior with exact selected bytes/path and no stale success payload on
  error. Include missing/invalid UTF-8 and size-limit cases. Run
  `ctest --test-dir <configured-core-build> -R registry_AgentSkillsFocusedTests --output-on-failure`.
  Success requires explicit header/implementation agreement and no unbounded
  eager resource hydration. Runtime execution remains pending.

### SKILL-FUNC-02 — Bounded discovery and read cost

- [ ] **Status / owner / scope:** open; Agent Skills core/performance maintainer.
  Files: `include/agent_skills/skill_registry.h`,
  `src/agent_skills/skill_registry.cpp`,
  `tests/agent_skills/test_skill_registry.cpp`.
- **Source evidence / observed:** [read helpers](skill_registry.cpp) lines
  131–240, [refresh/list](skill_registry.cpp) lines 468–597. Defaults are
  16 KiB/1 MiB/1 MiB frontmatter/body/resource; discovery can buffer body
  read-ahead and accepts a body that load later rejects. Whole-file reads use
  4,096-byte chunks, checking before append, not before physical consumption.
  `{roots:[R]}` has no entry-count/aggregate-byte/deadline bound; list copies
  and sorts every descriptor. Old/candidate snapshots and read copies coexist.
- **Target / decision:** Refine the existing 1,000-package performance task:
  distinguish accepted-content, logical-read and physical-read budgets.
  Choose count/aggregate scan and simultaneous-read/refresh bounds with host
  ownership before promising bounded total work. Zero instruction-body I/O
  is a proposal, not current behavior; use direct helpers, not an I/O facade.
- **Validation / acceptance:** Add deterministic tiny-limit tests at limit−1,
  limit and limit+1, an oversized body with valid metadata, invalid limit
  addition on load, and a 1,000-package generated fixture. If caps are approved,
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
  files disappear. Preserve existing symlink-replacement regressions; record
  unsupported symlink cases as skips, not passes. Add deterministic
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
  lines 23–117 retains the registry but projects away the descriptor root;
  `{name,path,content}` echoes a request, not immutable opened-file identity.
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
  selected identity association; define handling for extra JSON fields
  rather than treating schemas as enforced. Retain null/conflict checks and
  document that registration must be host-serialized unless atomicity is
  separately provided. Record installed consumer and build-matrix evidence
  plus the pending corrected integration rerun before closure. A host test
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
The earlier LLM integration run failed its Asset Impact graph-count and
GeoJSON-location expectations; the correction still requires integration
verification.
Module-local supplementary docs and generated module evidence are missing;
see [context limits](ARCHITECTURE.md#target-missing-context-and-non-goals).
The developer-wiki inventory timestamp/source count is not current worktree
validation. No files outside the two module architecture/roadmap documents
were authorized for this review.

## Breaking Changes

Replace `llm/skill_registry.h` with `agent_skills/skill_registry.h` for the
registry and `llm/skill_tool_adapter.h` for the adapter. Link the new target.
The `themis::llm` namespace is unchanged; binary consumers should rebuild.
