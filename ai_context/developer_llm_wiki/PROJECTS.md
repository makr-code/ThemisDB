---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Projects module context

## Runtime contract

- `ProjectLifecycle` requires a non-null `RocksDBWrapper` and non-empty project
  and actor identifiers.
- Initialization and legal transitions lock the lifecycle key and commit the
  state and audit record in one RocksDB transaction. A failed lock or commit
  returns an error without an internal retry.
- Production multi-manager use selects `FENCED` coordination, acquires a
  project lease, and validates its monotonic epoch in the same transaction.
  Leases do not expire by wall clock: release or audited force-acquire changes
  the epoch, so stale tokens and clock rollback fail closed.
- `getAuditTrailChecked()` returns COMPLETE, DEGRADED, or UNAVAILABLE. The
  compatibility `getAuditTrail()` view returns valid records but cannot prove
  completeness.
- Allowed transitions and all known lifecycle gaps are canonical in
  `include/projects/project_lifecycle.h`, `src/projects/project_lifecycle.cpp`,
  and `tests/projects/`.

## Configuration and trust boundary

The module has no standalone deployment configuration object. The owning caller
must validate and supply authentication, authorization, storage ownership or
fencing, audit retention, resource limits, and production-environment settings.
Actor strings identify audit attribution but are not proof of authentication.

Lifecycle retries are not internal or unbounded: storage failure is returned
once to the caller. Any caller recovery loop must be bounded and observable.

## Degraded states and release risks

- A malformed audit record makes the checked audit result DEGRADED and reports
  its count.
- A scan/storage failure makes the result UNAVAILABLE and retains only
  explicitly partial entries.
- The legacy constructor remains explicitly single-writer and cannot bypass an
  active persisted fence. FENCED mode is the supported ownership boundary for
  managers sharing the authoritative store; unaffiliated stores still require
  an external distributed-consensus boundary.
- The in-memory project audit log and collaboration feed are bounded but not
  durable retention; bundle import/export remains interface-only.

## Validation evidence

Focused lifecycle cases are registered through
`tests/projects/CMakeLists.txt`. Correctness gates cover null storage, empty
actors, atomic write failure, and malformed audit records. Numeric performance
claims remain unestablished until five reproducible release-profile runs retain
machine, RocksDB, dataset, workload, and p50/p95/p99 metadata.

See `src/projects/ROADMAP.md`, `src/projects/PRODUCTION_REQUIREMENTS.md`, and
`src/projects/PERFORMANCE_EXPECTATIONS.md`.
