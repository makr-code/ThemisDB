---
Author: "ThemisDB Contributors"
Created: "2026-06-01"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "ThemisDB documentation orchestration assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "CMakeLists.txt"
  - "../../benchmarks/retrieval/README.md"
  - "../../benchmarks/retrieval/bench_retrieval_dedicated_gates.cpp"
---

Exact model backend not verifiable from final document text alone.

# Retrieval performance evidence

## Current evidence

No production retrieval latency, throughput, memory, CPU, GPU, p95, or p99
baseline is established by the current module.

The dual-read helper now has deterministic safety gates, not performance gates:
`top_k <= 1000`, batch size `<= 10000`, retained current/baseline results
`<= 200000`, one adapter call per side, zero retries, and no automatic fallback.
Focused tests reproduce complete, invalid, and degraded states. These limits are
resource-safety bounds; their timing and memory cost on a production adapter
remain unmeasured.

The legacy retrieval benchmark measures synthetic key-to-shard hashing and
in-process vector-summing functions. The function named as a GPU path performs
no GPU work. A new `bench_dual_read_validator` target measures validator
overhead and deterministic quality arithmetic with five repeats, latency
percentiles, dispersion, and a reproducible manifest wrapper. Its
evidence class is explicitly synthetic-adapter overhead and is not retrieval-
engine performance or a release gate.

The tests under `tests/retrieval/` also include local mocks and routing/shard
stubs; their timings and stress-loop completion do not establish production
performance.

## Configuration and interpretation

The retrieval target has no runtime performance/configuration controls. Its
module-specific CMake option is `THEMIS_BUILD_RETRIEVAL` (default `ON`); this
only enables or disables building the artifact library.

Until a real retrieval execution path and representative benchmark workload
are identified, do not publish numerical performance expectations or infer
hardware break-even, scaling, or operational capacity from the synthetic
gates. The required workload and owner for future production measurements are
not established by the current code.

## Release evidence gates

A production-quality claim requires all of the following reproducible evidence:

1. an owner-approved adapter with immutable current/baseline/judgment identities;
2. normal, unavailable, timeout, cancellation, denied, malformed, missing-judgment,
   and judged-empty cases with `ValidationState` asserted;
3. Recall@K, nDCG@10, MRR@10, p50/p95/p99 latency, throughput, peak retained
   results, and resource use from the same corpus and query set;
4. at least five repeated runs with raw dispersion, revision, corpus/query hashes,
   judgment version, hardware, configuration, and warm/cold state; and
5. owner-ratified quality and latency thresholds before release sign-off.
