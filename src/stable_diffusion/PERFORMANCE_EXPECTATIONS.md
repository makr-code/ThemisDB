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

# PERFORMANCE_EXPECTATIONS — src/stable_diffusion

## Scope

- Module: `src/stable_diffusion`
- This file defines release-gate performance expectations for the Stable Diffusion plugin.
- Primary benchmark target: `bench_stable_diffusion_release_gates`.

## Benchmark Coverage

Current benchmark cases in `benchmarks/stable_diffusion/bench_stable_diffusion_release_gates.cpp`:

- `BM_SD_TimeToPng_Stub512`
- `BM_SD_TimeToPng_InMemoryProxy512`
- `BM_SD_ParallelGenerate_Stability`

## Release Gate Targets

| Gate ID | Expectation | Measurement |
|---|---|---|
| SD-BENCH-01 | Stub 512x512 time-to-PNG p95 <= 200 ms | `BM_SD_TimeToPng_Stub512` (`UseRealTime`) |
| SD-BENCH-02 | In-memory proxy 512x512 time-to-PNG p95 <= 250 ms | `BM_SD_TimeToPng_InMemoryProxy512` (`UseRealTime`) |
| SD-BENCH-03 | Parallel stability: 0 benchmark-time errors for threads {1,4} | `BM_SD_ParallelGenerate_Stability` |
| SD-BENCH-04 | Regression <= 10% against last published baseline | `(current - baseline) / baseline` |

The stub and in-memory cases are degraded reference gates only. They establish
PNG/serialization performance, not Stable Diffusion inference latency, throughput,
quality, compatibility, or acceleration behavior.

## Baseline Publication

- Baseline artifact path: `benchmarks/stable_diffusion/BASELINE.md`
- Mandatory publication includes:
  - stub path metrics
  - in-memory proxy metrics
  - real-backend metrics (when `THEMIS_ENABLE_STABLE_DIFFUSION=ON` and model fixture available)

## Validation

- Run benchmarks in release profile.
- Capture output in machine-readable form, for example:
  `bench_stable_diffusion_release_gates --benchmark_repetitions=5 --benchmark_report_aggregates_only=false --benchmark_out=sd.json --benchmark_out_format=json`.
- Derive p50/p95/p99 from at least five independent runs; do not label a benchmark
  mean/median as p95 without the repetition samples.
- Use at least 5 repetitions for p95/p99 comparisons when publishing baseline updates.
- Publish CPU/GPU model, OS, compiler, backend/header revision, model identifier and
  SHA-256, resolution, sampler, steps, seed policy, warm/cold state, command and failure count.
- If real-backend fixture is unavailable in CI, keep the gate status at `[~]` in module
  roadmap and production requirements until evidence is published. A degraded pass must
  never be promoted as native performance evidence.
