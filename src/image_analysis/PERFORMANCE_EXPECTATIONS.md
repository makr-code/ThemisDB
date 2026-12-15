# PERFORMANCE_EXPECTATIONS - image_analysis

**Author:** ThemisDB Contributors
**Created:** 2026-10-31
**Last Updated:** 2026-12-15
**Status:** active
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot
**Human_Review:** false
**Human_Author:** ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

<!-- Status: source review: 2026-12-15; native benchmarks not run -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->
<!-- Source level: level 1 | SOT domain: module-behavior -->

## Scope

- Module: `src/image_analysis`
- The source tree does not establish an accepted numeric production performance target for real OCR or object detection. Values previously listed below are retained as unverified proposals only; they are not release gates.

## Previously Listed Latencies (Unverified Proposals)

| ID | Former expectation | Status |
|---|---|---|
| IAP-1 | OCR text extraction P99 ≤ 100 ms per image | Unverified; not a gate |
| IAP-2 | Object detection P99 ≤ 200 ms per image | Unverified; not a gate |
| IAP-3 | Feature extraction P99 ≤ 50 ms per image | No corresponding feature implementation in these two plugins; not a gate |
| IAP-4 | Cache lookup ≤ 1 ms | No module cache path found; not applicable |
| IAP-5 | End-to-end (cache miss) P99 ≤ 300 ms | No measured end-to-end path or cache evidence; not a gate |

## Previously Listed Throughput (Unverified Proposals)

| ID | Former expectation | Status |
|---|---|---|
| IAT-1 | OCR batch processing ≥ 5 images/sec | Plugins report batch processing unsupported; not a gate |
| IAT-2 | Object detection ≥ 5 images/sec | Unverified; not a gate |
| IAT-3 | Cache hit rate > 80% | No module cache path found; not applicable |

## Previously Listed Resource Budgets (Unverified Proposals)

| ID | Former expectation | Status |
|---|---|---|
| IAR-1 | Memory per image < 50 MB | Unverified; not a gate |
| IAR-2 | Model cache overhead ≤ 200 MB | No model cache implementation found; not applicable |
| IAR-3 | Cache entry overhead ≤ 100 KB | No result cache implementation found; not applicable |

## Evidence Status

- Available benchmark source files:
  - `benchmarks/image_analysis/bench_image_analysis.cpp`
  - `benchmarks/image_analysis/bench_image_analysis_latency.cpp`
  - `benchmarks/image_analysis/benchmark_image_analysis.cpp`
- These sources instantiate synthetic/mock plugins and exercise embedding/captioning or simulated workloads; they do not measure the Tesseract or YOLOv8 plugin implementations.
- When targets exist, [`benchmarks/CMakeLists.txt`](../../benchmarks/CMakeLists.txt) registers `bench_image_analysis` and `bench_image_analysis_latency` under benchmark module `image_analysis`; `benchmark_image_analysis` is registered under `benchmark_image`. All three sources use mock/synthetic plugins.
- Target creation is gated by `THEMIS_BUILD_BENCHMARKS=ON`, an available Google Benchmark package, and source-file presence; CTest registration is conditional on target existence. The root project defaults the option to `OFF`.
- No baseline, regression percentage, cache performance, OCR/detection latency, or release-profile result is established by these files or by this documentation review.
- The requested 2026-12-15 CTest run found no configured matching tests. No
  new native performance or correctness result was produced.

## v3.0 Release Gates

These are measurable acceptance criteria, not completed claims.

| ID | Gate | Evidence required |
|---|---|---|
| IMG-CORRECT-01 | 100% of missing-runtime, wrong-type, out-of-range, empty/oversized-input, and decoder-unavailable fixtures return `success=false` with a non-empty error | Focused CTest output and fixture revision |
| IMG-READY-01 | Failed runtime/model/configuration activation reports false from `initialize`, `isReady`, and `healthCheck` | Focused CTest output for each build profile |
| IMG-MODEL-01 | 100% of incompatible ONNX rank/dtype/channel/anchor fixtures are rejected before post-processing | Native ONNX fixture test and shape log |
| IMG-LAT-01 | Record cold-start and warm p50/p95/p99; after approval, regress no more than 10% from the checked-in runner baseline | Runner hardware, dependency/model hashes, benchmark output, baseline artifact |
| IMG-RESOURCE-01 | Peak RSS and tensor allocation remain bounded by the documented encoded-input budget and configured model dimensions | Resource trace and build configuration |

No numeric OCR/detection latency or throughput target is promoted until
`IMG-LAT-01` has a reproducible native-backend run. Synthetic/stub benchmark
programs cannot satisfy these gates.

## Requirements Before Setting Numeric Gates

- Measure real plugin paths with declared model/runtime versions, image fixtures, build options, and target hardware.
- Define latency, throughput, and memory thresholds from those measurements and identify the owning CI gate.
- Do not claim a target is met until a reproducible run records the configured optional dependencies and results.
