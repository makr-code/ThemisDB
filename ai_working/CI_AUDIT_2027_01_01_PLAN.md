---
Author: "ThemisDB Team"
Created: "2027-01-01"
Last Updated: "2027-01-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# CI Audit 2027-01-01

## Scope

- Fix current GitHub Actions dependency and CMake-generation failures.
- Repair stale C++ test call sites blocking Mainline and coverage builds.
- Normalize cross-platform runtime evidence before Nightly package reuse.
- Reuse the Wave B compiler cache across independent jobs.

## Acceptance Criteria

- Mainline benchmark dependencies include Protobuf development headers/tools.
- Wave A and Wave B benchmark CMake contracts find TBB, GTest, and GMock.
- Coverage and Mainline compile the canonical sharding, encryption, and entity tests.
- Windows runtime evidence names match downloaded package basenames on Linux.
- Workflow contract tests and focused C++ build targets pass locally.

## Non-Goals

- Do not weaken release, CTest, benchmark, or runtime evidence gates.
- Do not mask product test failures as skipped or passed.
- Do not retain migrated root test copies behind compatibility paths.
