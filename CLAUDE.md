---
Author: "ThemisDB Team"
Last Updated: "2027-01-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# CLAUDE.md

Project: ThemisDB

This file defines the working contract for Claude Code in this repository.

## Core Workflow (Explore -> Plan -> Execute -> Commit)

1. Explore
- Read relevant headers, architecture docs, and roadmap entries before changing code.
- Use semantic symbol navigation for C/C++ impact checks.
- Identify call sites, overloads, and ABI-sensitive touch points before edits.

2. Plan
- Write a short implementation plan in ai_working/ before non-trivial changes.
- Include affected files, acceptance criteria, and test scope.
- Do not start implementation until the plan is coherent.

3. Execute
- Implement the smallest safe change set.
- Follow RAII and modern C++ practices; avoid raw pointers in public APIs.
- Update public API documentation when behavior or signatures change.

4. Commit / PR
- Summarize what changed, why this approach was selected, and what was tested.
- Open AI-driven pull requests as Draft by default.
- Require human review before merge.

## Build, Test, Docs

For milestone/release builds, use the Windows preset flow below; focused tests require a configured test-enabled build:
- Configure: cmake --preset windows-release
- Build: cmake --build --preset windows-release --parallel 16
- Test: `pwsh -NoProfile -File scripts/run-changed-scope.ps1 -BuildDir <test-build-dir> -PlanOnly`; review the plan, then rerun without `-PlanOnly`.
- Docs: doxygen Doxyfile.audit

## C++ Rules

- Use RAII and ownership-safe interfaces.
- Prefer const-correctness and clear, boring code over clever abstractions.
- Keep functions focused; avoid hidden side effects.
- Never introduce production stubs, mocks, simulations, shims, wrappers,
  compatibility aliases, dual APIs, or fallback paths.
- Remove obsolete and legacy source directly and migrate call sites, tests,
  build targets, and documentation to the canonical implementation.
- Do not preserve old behavior behind a flag, namespace, adapter, or
  "temporary" layer. A wrapper is not an approved migration strategy.
- Test doubles stay under `tests/**` and must not be reachable from production
  targets.
- If a direct removal is externally blocked, stop the narrow change and
  document the exact dependency and human decision required; do not add an
  intermediate path.

## Documentation Rules

- Every new or modified public C++ API requires Doxygen comments.
- Doxygen must cover purpose, parameters, return behavior, and failure/edge cases.
- Keep docs aligned with implementation changes in the same PR.

## Symbol-First Refactoring Rule

For C/C++ refactoring, always use semantic symbol tools (references/call hierarchy) instead of text-only search.
This is mandatory for signature changes, renames, and cross-module edits.

## Simplicity Contract

- Reject unnecessary architecture expansion.
- Prefer explicit, readable control flow.
- Only optimize after evidence or profiling.

---
Zuletzt geprueft (Root-Sync): 2026-12-20

