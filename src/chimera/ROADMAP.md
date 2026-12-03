---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# CHIMERA benchmark roadmap

**Purpose:** CHIMERA is a database benchmark and focused-test harness, not a ThemisDB runtime/product module. Its sources must remain outside product release targets. The roadmap covers benchmark integrity, test wiring, reproducibility, and that build boundary; it does not promise backend support or product release readiness.

## Current Status

**Assessment date:** 2026-12-03. CHIMERA product maturity is not applicable: it is not a product module.

| Area | Source-backed observation | Current implication |
|---|---|---|
| Release boundary | Standard release presets keep tests and benchmarks off; `THEMIS_BUILD_CHIMERA` defaults to `OFF`. The option now supplies sources to focused tests only and does not append them to `THEMIS_CORE_SOURCES` or modular product targets. | Keep benchmark/test configuration separate from product release profiles and verify the generated target graph. |
| Benchmark registration | `benchmarks/CMakeLists.txt` registers CHIMERA benchmark executables under `THEMIS_BUILD_BENCHMARKS`; they are not included by the product targets. | Benchmark runs are explicit developer/CI actions, not product runtime features. |
| Focused-test sources | Five absent and two duplicate local paths were removed; `ChimeraSourcePaths` passes with `THEMIS_BUILD_CHIMERA=ON`. | The tested profile is modular, so `tests/CMakeLists.txt` intentionally skips its legacy standalone adapter-target block. Module-owned tests are generated, but do not compile the full canonical external-adapter inventory. CTest enumeration also hits an unrelated missing erasure-test include. Alternative local vendor implementations need separate tests if retained. |
| Measurement validity | The adapter benchmark uses the in-process ThemisDB adapter; dedicated cases use local router/merge stubs. The Python runner and example CSV do not establish live-backend measurements. | Label these as local microbenchmarks. Do not infer database throughput, product SLOs, or release acceptance. |
| Adapter semantics | `connect()` changes local adapter state and does not open a network connection. Transaction helpers record local metadata; conditional vendor paths may return `NOT_IMPLEMENTED`. | Adapter API surfaces are harness fixtures, not a product interoperability contract. |
| Header ownership | `adapters/chimera/themisdb_adapter.hpp` declares a distinct legacy type. The Windows C++ Tools profile points to an absent compile database and recursively indexes the workspace. | IDE resolution to the legacy header is not evidence that a product target compiles it; verify with a generated focused-test compile database. |
| Development packaging | The general `include/` tree is installed to the `development` component. | Confirm separately whether CHIMERA headers should be excluded from a distributed development package; this does not change the runtime target boundary. |

This status is based on the module headers and sources, `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `cmake/ModularBuild.cmake`, `tests/CMakeLists.txt`, `tests/chimera/CMakeLists.txt`, `tests/cmake/test_chimera_source_paths.cmake`, and `benchmarks/CMakeLists.txt`. An option-on configure and the standalone source-path check passed, but no external-adapter executable build, live database run, or benchmark result is claimed here.

## Planned Features

### Wave 1 — Product-build isolation

- [x] Keep CHIMERA sources out of `THEMIS_CORE_SOURCES` and modular product source lists; reserve `THEMIS_BUILD_CHIMERA` for focused-test source wiring and keep benchmarks under `THEMIS_BUILD_BENCHMARKS`.
- [ ] Resolve why the option-on configure omits the expected standalone adapter targets; inspect generated target sources and confirm no product target compiles CHIMERA code. (Target: Q1 2027)
- [ ] Decide whether `include/chimera/` belongs in the distributable development component; align the install rule and package evidence with that decision. (Target: Q1 2027)

### Wave 2 — Source and test registration

- [x] Remove nonexistent and duplicate local adapter paths from the focused-test source list; retain `ChimeraSourcePaths` validation of the canonical source inventory.
- [ ] Add module-owned focused targets for the canonical external-adapter inventory, then build/run them and retain the exact target/test inventory; modular mode currently skips the legacy targets and CTest enumeration is blocked by a missing generated erasure-test include. (Target: Q1 2027)
- [ ] Generate a focused-test compile database, verify C++ Tools resolves `ThemisDBAdapter` to `include/chimera/themisdb_adapter.hpp`, and inventory downstream consumers before any legacy-header retirement. (Target: Q1 2027)

### Wave 3 — Benchmark integrity and reproducibility

- [ ] Separate in-process/stub microbenchmarks from live database workloads in target names, output metadata, and result artifacts. (Target: Q1 2027)
- [ ] Define representative read/write workloads, data sizes, concurrency, warm-up, repetition count, and environment metadata for each live backend benchmark. (Target: Q2 2027)
- [ ] Align the benchmark schema, runner workload definitions, and emitted result format; retain raw results alongside summaries. (Target: Q2 2027)
- [ ] Set numerical performance targets only after reproducible live-backend baselines exist; do not make those targets product release gates by implication. (Target: Q2 2027)

### Wave 4 — Harness reliability

- [ ] For any live-backend workload, test unavailable services, timeout/failure reporting, cleanup, and retry exhaustion without converting errors into successful measurements. (Target: Q2 2027)
- [ ] Document driver revisions, optional dependencies, connection settings, and safe credential handling for each benchmark configuration. (Target: Q2 2027)

## Implementation Phases

These phases are harness delivery checkpoints, not product release gates.

### Phase 1 — Design / benchmark contract
- [x] Record CHIMERA's benchmark-only scope and the requirement that product release targets remain independent.
- [ ] Specify workload inputs, result fields, environment metadata, and the distinction between local fixtures and live database measurements. (Target: Q1 2027)

### Phase 2 — Core implementation
- [x] Separate the CHIMERA source list from product core and modular source lists.
- [ ] Reconcile the focused-test source inventory and verify the generated CMake targets. (Target: Q1 2027)

### Phase 3 — Error handling and edge cases
- [ ] Verify missing-driver, unavailable-service, timeout, retry-exhaustion, and cleanup outcomes for each explicitly configured live workload. (Target: Q2 2027)
- [ ] Ensure benchmark output identifies failed or partial operations instead of recording them as successful samples. (Target: Q2 2027)

### Phase 4 — Tests
- [x] Keep the source-path test aligned with the canonical list now consumed by focused tests.
- [ ] Run the focused correctness suite and any disposable-backend integration tests; record exact commands, targets, and results. (Target: Q1 2027)

### Phase 5 — Performance and hardening
- [ ] Establish repeatable live-backend baselines with workload and environment metadata before defining performance thresholds. (Target: Q2 2027)
- [ ] Review benchmark credential redaction, resource/time bounds, and test-data cleanup for each live backend. (Target: Q2 2027)

### Phase 6 — Documentation and acceptance
- [x] State benchmark-only scope and remove unsupported release-gate claims from the benchmark documentation and source comments.
- [ ] Publish benchmark methodology and retained results without presenting them as product release evidence. (Target: Q2 2027)

## Risks and trade-offs

| Risk | Impact | Mitigation / decision rule |
|---|---|---|
| A benchmark or test option leaks CHIMERA code into product targets. | Unwanted code/dependencies in release binaries and blurred product API boundaries. | Keep benchmark targets separately registered; inspect generated product target sources for a CHIMERA-enabled test configuration. |
| Stub or in-process timings are presented as database performance. | Invalid comparisons and misleading optimization decisions. | Label fixture-backed cases and exclude them from live-backend baselines. |
| Workload, hardware, driver, or data-size drift changes results. | Results cannot be reproduced or compared. | Version workload definitions and retain complete environment/configuration metadata and raw output. |
| External driver credentials or test data leak into output or persist after a run. | Security exposure and contaminated subsequent measurements. | Use disposable, least-privilege credentials/data; redact logs and verify cleanup. |
| Public-looking headers imply product support. | Consumers may depend on interfaces that are only maintained for the harness. | Keep documentation explicit; decide whether the development package should exclude `include/chimera/`. |

## Success KPIs

- **Build boundary:** zero CHIMERA sources in `themis_core` and other product target source lists for both default and focused-test configurations.
- **Test registration:** every declared focused-test source exists and appears in the generated test inventory for the selected profile.
- **Measurement validity:** every result identifies whether it uses a local fixture or a live backend; no stub timing is labeled as database performance.
- **Reproducibility:** live runs retain workload version, backend/driver revision, hardware/configuration, repetitions, raw output, and latency/throughput/error summaries.
- **Security hygiene:** live benchmark output contains no credentials, and disposable data is cleaned up after success and failure.

## Production Readiness Checklist

CHIMERA is not a production module, so product production readiness is **not applicable**. This checklist tracks the release boundary only:

- [x] Declare CHIMERA a database benchmark/focused-test harness, not a runtime/product integration.
- [x] Remove CHIMERA adapter and exporter sources from product target source lists.
- [ ] Verify a clean release configuration has no CHIMERA source or benchmark target in its product build graph. (Target: Q1 2027)
- [ ] Decide and document whether CHIMERA headers are excluded from the distributed development component. (Target: Q1 2027)

## Known Issues & Limitations

- No full CHIMERA-enabled configure/build, focused-test run, live database integration, or benchmark was run for this update.
- Existing adapter measurements use an in-process adapter; dedicated routing/merge cases use local stubs. No live-backend throughput or latency baseline exists.
- The focused-test source list has been narrowed to the canonical inventory and the source-path check covers that list, but the complete target graph still needs configure-time verification. Alternative local MongoDB/Neo4j/Qdrant implementations are not exercised by these targets.
- The current Windows C++ Tools profile references an absent `build-msvc-windows-release/compile_commands.json` and has a recursive workspace include fallback; a generated focused-test database and downstream-consumer inventory remain outstanding.
- The development install rule copies the general `include/` tree. Whether `include/chimera/` should ship in a development package remains undecided.
- Historical references to CHIMERA adapter features in older milestones describe harness code, not product release support.

## Breaking Changes

`THEMIS_BUILD_CHIMERA=ON` no longer adds adapter or exporter sources to product targets. Use `THEMIS_BUILD_BENCHMARKS=ON` for benchmark executables and combine `THEMIS_BUILD_TESTS=ON` with `THEMIS_BUILD_CHIMERA=ON` for focused tests. This is an intentional build-boundary correction; no production compatibility shim is planned.

## References

- Source and interfaces: `include/chimera/*.hpp`, `src/chimera/*.cpp`, `external/chimera/`.
- Build and tests: `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `cmake/ModularBuild.cmake`, `tests/CMakeLists.txt`, `tests/cmake/test_chimera_source_paths.cmake`.
- Benchmarks: `benchmarks/CMakeLists.txt`, `benchmarks/chimera/*.cpp`, `benchmarks/chimera/benchmark_config_schema.yaml`, `external/chimera/run_ci_benchmarks.py`.
- Related docs: [`README.md`](README.md), [`ARCHITECTURE.md`](ARCHITECTURE.md), [`MODULE_GAPS.md`](MODULE_GAPS.md), [`FEATURES.md`](FEATURES.md), [`MODULE_EVIDENCE.md`](MODULE_EVIDENCE.md), [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md), [`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md), [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md), [`SECURITY.md`](SECURITY.md).
- Governance: [`../../ROADMAP.md`](../../ROADMAP.md), [`../../RELEASE_STRATEGY.md`](../../RELEASE_STRATEGY.md), [`../../DOCUMENTATION_GOVERNANCE.md`](../../DOCUMENTATION_GOVERNANCE.md).

Issue/milestone: #7336 and #7409 are historical tracking references; their former v2.5.0/v3.0.0 framing is superseded by this benchmark-only roadmap.
