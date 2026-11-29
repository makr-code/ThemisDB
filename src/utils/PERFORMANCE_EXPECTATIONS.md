---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-29"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Utils Performance Expectations

## Current registered benchmarks

`benchmarks/utils/CMakeLists.txt` registers only
[`bench_utils_release_gates.cpp`](../../benchmarks/utils/bench_utils_release_gates.cpp)
as `bench_utils_release_gates`. Its cases measure `BloomFilterConfig`
construction/batch construction, `RetryPolicy` copy/batch construction, and
small `UtilsError` cast/switch operations. These are narrow microbenchmarks;
they do not establish end-to-end or production-path latency for utility
subsystems.

The root benchmark CMake also registers
[`benchmark_runner.cpp`](../../benchmarks/utils/benchmark_runner.cpp) as
`bench_utils_benchmark_runner`. It now uses the types from
`include/utils/utils_api_contract.h` and Google Benchmark's canonical JSON
output. Its construction, copy, cast, and switch cases are likewise narrow
value-type microbenchmarks, not measurements of the production utility
services. Do not treat either target as service-level performance evidence.

Other sources in `benchmarks/utils/` are not registered by those CMake files.
In particular, `phase_a3_benchmark_runner.cpp` uses simulated work rather than
the production privacy, compression, rate-limiting, thread-pool, HKDF, or key
rotation implementations.

## Interpretation and gap

- Audit-chain verification uses the shared lowercase hexadecimal encoder for
  SHA-256 digests; hashing and chain checks are unchanged. In a five-sample
  local diagnostic on Windows, verification of 1,000 records averaged 28.45 ms
  before and 16.60 ms after the change. These single diagnostic runs are not a
  stable baseline. Existing-chain and modified-payload checks passed; see
  `src/security/PERFORMANCE_EXPECTATIONS.md` for the export-gate limits.
- The historical numbers in
  [`benchmarks/utils/BENCHMARK_BASELINE.md`](../../benchmarks/utils/BENCHMARK_BASELINE.md)
  are not a current release baseline and must not be used to claim production
  performance or regression compliance.
- No current registered utils benchmark in this directory measures p95/p99
  for privacy scanning, compression, cryptographic operations, or concurrent
  runtime services.
- TODO: add representative production-path benchmarks, define the workload
  and hardware/compiler environment, and establish reproducible thresholds
  before describing these subsystems as release-gated.

## Validation

Configure a preset with `THEMIS_BUILD_BENCHMARKS=ON`, build
`bench_utils_release_gates` or `bench_utils_benchmark_runner`, and record the
compiler, build type, host, benchmark arguments, and raw Google Benchmark JSON
with any reported result. A microbenchmark result does not replace
subsystem-specific tests or measurements.
