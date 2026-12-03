---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# CHIMERA benchmark-harness future enhancements

**Purpose / audience:** evidence-led improvements to the database benchmark and focused-test harness. CHIMERA is not a ThemisDB product/runtime module; candidates below do not promise backend support or product release readiness.

## Scope

Keep CHIMERA sources out of product targets. Use the harness to exercise checked-in and explicitly selected external database paths; do not treat test doubles or in-process adapter behavior as database measurements.

## Design Constraints

Do not claim backend parity, transaction atomicity, production support, or performance from source presence. Missing drivers and unsupported operations must remain explicit. Keep credentials and user data out of benchmark output.

## Required Interfaces

Benchmark executables are registered through `THEMIS_BUILD_BENCHMARKS`; focused correctness tests use `THEMIS_BUILD_TESTS` and `THEMIS_BUILD_CHIMERA`. Do not add a CHIMERA dependency to `themis_core` or other product targets.

## Implementation Notes

Reconcile source inventories with the selected external CHIMERA revision. Keep in-process/stub microbenchmarks separate from live database workloads and label results with the exact source, backend, and configuration.

## Test Strategy

Validate CMake source paths and target ownership; run focused tests for the harness adapter contract. For each live backend workload, record the configured driver and use a disposable service with explicit cleanup and failure tests.

## Performance Targets

Set numeric targets only after a reproducible live-backend baseline exists. Report throughput, latency distributions, errors, retries, workload shape, hardware, and run repetitions; do not treat stub timings as acceptance data.

## Security / Reliability

For any live-backend benchmark, review credential injection/redaction, TLS/auth settings, resource limits, timeouts, and cleanup of test data. These checks protect the benchmark environment and do not constitute product security sign-off.

## References

`include/chimera/retry_executor.hpp`, `src/chimera/retry_executor.cpp`, `include/chimera/transaction.hpp`, `cmake/ChimeraAdapters.cmake`, `tests/CMakeLists.txt`, `benchmarks/chimera/*.cpp`.

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
