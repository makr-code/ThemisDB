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

# CHIMERA benchmark coverage and performance expectations

**Purpose / audience:** describe the database benchmark harness and distinguish its measurements from product performance criteria. CHIMERA is not part of product release targets; no benchmark was run for issue #7336.

## Checked-in benchmark cases

| Source | Coverage | Important limitation |
|---|---|---|
| `benchmarks/chimera/bench_chimera_adapter.cpp` | CHM-01..06: connect, query, disconnect, 100 sequential query calls, transaction commit, error handling | Fixture default-constructs `ThemisDBAdapter`; it does not establish live-engine or connection-pool performance. Any numeric values in source comments are not enforced thresholds. |
| `benchmarks/chimera/bench_chimera_dedicated_gates.cpp` | CH-BM-01..04: routing counter, fallback counter, route decision, 100-value average | Uses local `RouterStub` and `stubMerge`; these are helper microbenchmarks, not database or product measurements. |

`benchmarks/CMakeLists.txt` declares standard benchmark targets for both sources. `benchmarks/chimera/CMakeLists.txt` also registers globbed `bench_*.cpp` files when benchmark support is enabled. Actual inclusion depends on the enclosing benchmark configuration.

## Expectations

There is no source-backed basis here for numerical release thresholds, p95/p99 guarantees, or a claim that a benchmark run passed. A benchmark run is an opt-in developer activity and does not put CHIMERA into a product release build. Set thresholds only after connecting a live database workload to a separately defined CI check and recording the environment, baseline, and executed results.

## References

`benchmarks/chimera/bench_chimera_adapter.cpp`, `benchmarks/chimera/bench_chimera_dedicated_gates.cpp`, `benchmarks/CMakeLists.txt`, `benchmarks/chimera/CMakeLists.txt`.

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
