---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Changelog — Vector Search Module

This changelog records module-documentation changes. Runtime releases and
implementation changes are recorded by the shared `index` subsystem and the
repository release changelog.

## [Unreleased] — 2026-12-01

### Changed

- Restored and source-aligned the complete vector-search governance document
  set.
- Reconciled write validation with `detail::validateVectorWrite`: manager-owned
  writes require the `embedding` field, configured dimension, and finite values;
  external batch/MVCC writes remain rejected until publication is coordinated.
- Clarified that `src/vector_search/` is a documentation boundary and that the
  shared `index` subsystem owns runtime, public contracts, tests, and benchmarks.
- Corrected roadmap and operational claims for fail-closed rebuild/reindex
  behavior and test-enabled CTest evidence.

## [Unreleased] — 2026-10-31

### Changed

- Reconciled API and behavior descriptions with the current shared-index
  implementation, including multi-field routing, configuration usage, and
  insertion-validation differences.
- Corrected the soak-test source path and documented open validation gaps.
- Reconciled module ownership and runtime references with `include/index/` and
  `src/index/`.
- Replaced unsupported error-code, performance-baseline, and production-ready
  claims with source-supported contracts and evidence limits.
- Clarified that the dedicated gate benchmark and module stress/soak fixtures
  use in-process flat-index implementations.

### Removed

- Removed redundant modeling, research, module-guide, operations, and trust
  narratives that duplicated the active architecture, roadmap, runbook, and
  security documents.

## [Unreleased] — 2026-11-11

### Changed

- Replaced unsupported vector-search operations guidance and multi-vector API
  claims with source-backed references and documented limitations.
- Corrected implementation notes that treated flat-index fixtures as evidence
  for production behavior or performance.
- Recorded that the requested CTest invocation found no tests and that the
  direct-Doxygen checker reported non-zero documentation counters.
