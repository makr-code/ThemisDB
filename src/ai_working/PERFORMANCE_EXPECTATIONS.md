# PERFORMANCE_EXPECTATIONS — ai_working Module

<!-- Status: current | validated: 2026-11-18 -->
<!-- Links: README.md · ROADMAP.md -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot | Human_Review: false | Human_Author: unknown -->
<!-- Exact model backend not verifiable from final document text alone. -->

## Scope

- Module: `src/ai_working`
- This module contains no C++ runtime code and has no production performance-critical paths.

## Performance Requirements

The `ai_working` module is a documentation-only artifact container, with no product-runtime latency, throughput, or memory target. The compactor comparison below is a tooling regression threshold, not a runtime service-level objective.

## Benchmark Scope

The [script-only benchmark](../../benchmarks/ai_working/README.md) measures the existing compactor on fixed 1,000- and 10,000-artifact synthetic corpora. It records file sizes and total bytes, runner, 20 repeated runs, p50/p95 wall time, and peak process RSS. A reviewed baseline on a controlled runner is still required before adopting an absolute latency budget or claiming a regression pass. Governance checking and future artifact search are not measured by this benchmark.

| Target | Expectation | Benchmark Case |
|---|---|---|
| Compaction | With a supplied compatible baseline, p95 elapsed time must be no more than 15% above it | Fixed 1,000- and 10,000-artifact corpora; retain environment and raw results |

## Module Hard Gates

The benchmark's optional baseline comparison fails on regression or incompatible evidence. No automated module-wide CI gate or reviewed baseline exists.

## Validation

Use the commands and measurement limitations in the [benchmark README](../../benchmarks/ai_working/README.md). A successful first run is not a same-runner regression comparison. See `ROADMAP.md` for remaining baseline and discovery work.
