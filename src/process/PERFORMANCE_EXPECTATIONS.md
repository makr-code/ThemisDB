---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-01
Status: review
Source_Level: level 1
SOT_Domain: module-behavior
Canonical_Sources: benchmarks/process/CMakeLists.txt; benchmarks/process/*.cpp; include/process/process_light_retriever.h; src/process/process_light_retriever.cpp; DOCUMENTATION_GOVERNANCE.md
Related_Issue: "#7368"
AI_Used: true
AI_Models: "GitHub Copilot (exact model backend not recorded)"
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
---

# Process Module Performance Expectations

**AI provenance:** Exact model backend not verifiable from final document text alone.

This page separates source registrations, source-commented targets, configured comparison expectations, and observed run evidence. These are distinct facts; none alone establishes Process performance or release readiness.

## Registered benchmark sources

[`benchmarks/process/CMakeLists.txt`](../../benchmarks/process/CMakeLists.txt) registers these standard benchmarks when `THEMIS_BUILD_BENCHMARKS` is enabled:

The current CMake file contains **11 benchmark target registrations**. Those 11 source files contain **84 Google Benchmark registration macro declarations** (83 `BENCHMARK(...)` calls and one `BENCHMARK_REGISTER_F(...)` call). This is a source-syntax count; parameterized cases and repetitions can produce a different number of runtime result rows. Neither count is a count of performance gates.

- `bench_process_import_retrieval.cpp`
- `bench_process_mining.cpp`
- `bench_process_retrieval.cpp`
- `bench_process_release_gates.cpp`
- `bench_process_concurrency_gates.cpp`
- `bench_process_determinism_gates.cpp`
- `bench_process_diagnostics_overhead.cpp`
- `bench_process_parser_gates.cpp`
- `bench_process_linker_gates.cpp`
- `bench_process_retriever_gates.cpp`
- `bench_process_advanced_workflows.cpp`

Registration does not prove that a benchmark source measures production behavior, that a named gate is enforced, or that any run passed. For example, inspect the benchmark implementation before interpreting simulated or stubbed operations as module performance.
The repository defines no canonical aggregate Process performance-gate count; keep source registrations, comment-only targets, comparator expectations, and coverage-audit mappings as separate measures.

## Interpretation and follow-up

- **Configured Process thresholds:** `benchmarks/compare_expectations.py` reads rows under a module's `## Specific Expectations` section. This file has no such section, so the comparator currently discovers **zero Process expectation targets** and applies no Process-specific numeric threshold. The weekly workflow's overall result cannot be attributed to Process in this state.
- **Withdrawn cases:** the former PM-BM spawn/terminate/signal/concurrency cases used in-process stubs and did not exercise OS process operations or Process module APIs. Their target and CTest registration have been removed; no thresholds or performance claims are active for them.
- **Synthetic retrieval cases:** `bench_process_retrieval` and `bench_process_retriever_gates` use local simulated implementations rather than Process production APIs. Their Google Benchmark JSON entries are labeled `synthetic` and are excluded by `compare_expectations.py`; replacing them with production-path retrieval workloads remains open.
- **Release coverage gate (separate from performance):** `.github/workflows/gate-release-benchmark-validation.yml` requires 100% source-to-CMake-to-CTest coverage for listed critical modules and 95% for other discovered modules. Process is not in the critical list. The report maps 14 Process benchmark targets and records 14/14 CTest registrations (100%). Run [#19](https://github.com/makr-code/ThemisDB/actions/runs/41001268780) passed overall on 2026-10-30 with Process at 14/14. Latest run [#21](https://github.com/makr-code/ThemisDB/actions/runs/41271872461), 2026-11-01, also reports Process at 14/14 but fails overall because `training/bench_lora_data_paths.cpp` is unregistered. This is registration coverage, not benchmark execution or performance.
- **Historical result artifact:** [`artifacts/nightly/bench_process_mining.json`](../../artifacts/nightly/bench_process_mining.json) contains 22 results from 2026-04-15 (Release, four CPUs, one repetition per result). It has no source revision identifier or associated threshold-comparison report, so it is historical sample data, not a current baseline or a pass record.
- **Latest visible weekly performance run:** [run 40257720669](https://github.com/makr-code/ThemisDB/actions/runs/40257720669), dated 2026-10-26, failed during CMake configure because RocksDB was not found. Build, benchmark execution, and report jobs were skipped; this run provides no Process performance result.
- **Current performance baseline and Process performance-pass status:** not established by the current source, historical artifact, or latest visible weekly performance run. A reproducible baseline requires a source SHA, build and hardware details, raw output, and an explicit threshold-to-case mapping. The coverage runs above must not be presented as performance passes.
- **v2.5 conflict-callback safety gate:** no numeric throughput/latency performance claim is made. The release gate is behavioral and reproducible: run `test_process_conflict_resolver_ProcessFocusedTests` on the configured build; verify a 20 ms configured blocked-callback wait returns LWW within the test's 500 ms scheduling bound, invalid winners/exceptions fail to LWW, and a second call does not admit another callback while the first remains blocked. Record the source revision and CTest output. This validates bounded caller behavior, not callback cancellation or a machine-independent tail-latency percentile.
- **Run command and binary location:** the root `community-debug` preset enables benchmarks; the root CMake configuration places runtime targets under `build-community-debug/bin/`. See the [benchmark README](../../benchmarks/process/README.md) for a focused command.
- **Resource limits:** `ProcessLightRetriever::retrieve()` caps returned context bytes, GLOBAL report count, LOCAL prompt lines, and LOCAL traversal depth, and reports elapsed time/returned bytes. The timeout is detected after synchronous dependencies return and does not guarantee bounded latency. These limits are exercised by production-class tests, but no configured test run or performance baseline is established by this page; see [implementation notes](IMPLEMENTATION.md).

## Related sources

- [`benchmarks/process/CMakeLists.txt`](../../benchmarks/process/CMakeLists.txt)
- [Process benchmark catalog](../../benchmarks/process/README.md)
- [Module roadmap](ROADMAP.md) · [Production requirements](PRODUCTION_REQUIREMENTS.md)
