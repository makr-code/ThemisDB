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

- [ ] Define immutable package and resource revision identity and changed-file
  handling without treating a name as a content digest (Target: v3.0.0).
- [ ] Establish discovery/load performance evidence and evaluate buffered
  read-ahead against the zero instruction-body I/O proposal (Target: v3.0.0).

## Implementation Phases

### Phase 1: Design / API Contract
- [~] Review versioning, revision pinning and downstream header migration.
### Phase 2: Core Implementation
- [~] Qualify standalone and root-build integration across supported editions.
### Phase 3: Error Handling & Edge Cases
- [ ] Specify immutable-revision mismatch and trusted-root replacement behavior.
### Phase 4: Tests
- [~] Run independent core tests and LLM adapter policy/failure integration tests.
### Phase 5: Performance / Hardening
- [ ] Measure 1,000-package discovery and loading; retain the untrusted-writer
  restriction until an atomic filesystem strategy is implemented and tested.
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

## Breaking Changes

Replace `llm/skill_registry.h` with `agent_skills/skill_registry.h` for the
registry and `llm/skill_tool_adapter.h` for the adapter. Link the new target.
The `themis::llm` namespace is unchanged; binary consumers should rebuild.
