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

# Production Requirements — Vector Search

## Purpose and boundary

These requirements describe evidence needed to approve a vector-search
deployment. The runtime is owned by `VectorIndexManager` under the shared
`index` subsystem. This document and the module directory do not grant
production approval.

## Runtime contract

- Initialize the manager with a non-empty namespace and positive vector
  dimension; operation status must be checked by the caller.
- Use a query dimension consistent with the initialized index. Dimension
  mismatch is returned as a failed `Status`.
- Manager-owned direct and batch writes require the `embedding` field, the
  configured dimension, and finite values. Check the returned `Status`.
- External `WriteBatchWrapper` and MVCC mutation overloads are rejected until
  commit-aware publication exists; they must not be treated as supported
  transactional vector writes.
- Treat entity field, RocksDB, persistence, and optional encryption failures as
  operation failures; do not report success when the manager returns an error.
- Determine optional HNSW/advanced backend availability from the build and
  runtime configuration. A requested but unavailable or failed advanced backend
  must be treated as an initialization failure, not as implicit HNSW fallback.
- Use the explicit save/load and rebuild/reindex operations where the
  deployment requires those lifecycle behaviors.

The public API uses `VectorIndexManager::Status`; the former E5400-series error
codes in this module's older documentation are not part of the verified API
contract.

Direct/owned-batch writes and KNN/filtered/radius query entry points reject
NaN/Inf values. Backend result values and release-scale numerical quality still
require runtime-backed evidence. Do not claim executed regression coverage
until overload-level test results are retained.

## Test and release evidence

- Run the focused vector-search CTest selection from a configured,
  repository-supported preset.
- A run that reports `No tests were found!` is not validation evidence. Use a
  test-enabled preset and retain the focused CTest result.
- Include runtime-backed tests for the deployment's chosen backend and
  persistence configuration.
- Keep the flat-index high-cardinality and soak fixtures distinct from
  production runtime evidence.
- Validate actual performance measurements against
  [documented thresholds](PERFORMANCE_EXPECTATIONS.md); static benchmark
  counters do not satisfy this requirement.
- Obtain maintainer sign-off before making release-readiness claims.

## Operational and recovery requirements

- Document the namespace, dimension, metric, backend, and persistence settings
  used in deployment.
- Monitor operation failures and storage/persistence errors through the
  caller's operational instrumentation.
- Test save/load and rebuild recovery using the deployed configuration before
  relying on persisted index state.
- Do not treat the in-process `DistributedVectorIndex` as durable, replicated,
  or high-availability infrastructure.

## Status

The repository artifacts cited by this module do not provide sufficient
runtime-backed benchmark and deployment evidence to assert that all
production requirements have been met.
