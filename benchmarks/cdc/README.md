---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "module-behavior"
Canonical source references: "benchmarks/CMakeLists.txt; benchmarks/cdc/bench_cdc_pipeline.cpp; benchmarks/cdc/bench_cdc_delivery_gates.cpp; benchmarks/cdc/bench_changefeed_throughput.cpp"
Related milestone: "DOC-WEEKLY-2026-44"
---

# CDC benchmarks

The CDC benchmark sources cover consumer-group pipeline operations, delivery
gates, and changefeed throughput:

| Source | CMake target | Coverage |
|---|---|---|
| `bench_cdc_pipeline.cpp` | `bench_cdc_pipeline` | Group lifecycle, fetching, acknowledgement, concurrent fetch |
| `bench_cdc_delivery_gates.cpp` | `bench_cdc_delivery_gates` | Delivery tracking, acknowledgements, group operations, replay gates CDG-01..06 |
| `bench_changefeed_throughput.cpp` | `bench_changefeed_throughput` | Event-type mix, burst writes, replication lag, event record/list latency |

All three targets are registered in [`../CMakeLists.txt`](../CMakeLists.txt)
when `THEMIS_BUILD_BENCHMARKS=ON` and Google Benchmark is available. The
`bench_cdc_pipeline` and `bench_cdc_delivery_gates` targets are added when their
source files exist; `bench_changefeed_throughput` uses the standard benchmark
registration helper.
Configure a supported repository preset with `THEMIS_BUILD_BENCHMARKS=ON`,
then build the desired target from that preset's binary directory. Presets
that set the option to `OFF` must be overridden at configure time.

Benchmark results depend on the build profile, RocksDB configuration, host
hardware, and run conditions. A source file or declared threshold alone does
not establish a measured baseline or release-gate pass. See
[`../../src/cdc/PERFORMANCE_EXPECTATIONS.md`](../../src/cdc/PERFORMANCE_EXPECTATIONS.md)
for the source-to-expectation mapping.

## Measured real-RocksDB cases

The `RealRocksDB_*` families isolate production storage and CDC calls instead of
using delivery-tracker-only or simulated-WAN proxy data:

| Benchmark family | Real operation | Workload parameters |
|---|---|---|
| `BM_RealRocksDB_RecordEventWriters` | `Changefeed::recordEvent` | 1, 8, or 32 concurrent writers; 8 events/writer/iteration |
| `BM_RealRocksDB_ListBatch` | `Changefeed::listEvents` | 4096 preloaded events; 128-event requests |
| `CdcPipelineBenchFixture/RealRocksDB_OutboxRelay` | `OutboxRelay::relayOnce` relay-only latency; outbox staging is outside the timer | 1, 8, or 32 staged writers per bounded relay batch |
| `CdcPipelineBenchFixture/RealRocksDB_ConsumerTransportFanout` | RocksDB list plus bounded `ICDCTransport` hand-off | 256 events; 1, 8, or 32 consumers |
| `CdcDeliveryGateFixture/RealRocksDB_ReplayDrain` | `InMemoryReplayController` over a real Changefeed | 512 events; full drain |

Each case reports nearest-rank p50/p95/p99 operation latency, measured
throughput, returned/replayed scan work, and RocksDB block-cache, memtable, and
estimated live-data counters. The transport fan-out sink is intentionally
in-process: it measures the consumer/transport hand-off boundary, not Kafka,
WebSocket, NIC, or remote service latency.

The CTest registrations select only `RealRocksDB_*` cases so smoke validation
does not present synthetic tracker or simulated network benchmarks as measured
CDC storage evidence. The older cases remain available by direct executable
invocation for regression diagnostics.

## Verified real-RocksDB smoke batch (2026-12-27)

An isolated `F:\ThemisDB-build-cdc-bench-verify` Release build configured
with `THEMIS_BUILD_BENCHMARKS=ON`, tests disabled, the benchmark auto-enable
profiles disabled, and LLM, modular LLM, GPU, and Vulkan disabled. The three
exact targets built from the scoped benchmark sources:

```text
cmake --build F:\ThemisDB-build-cdc-bench-verify --target bench_changefeed_throughput bench_cdc_pipeline bench_cdc_delivery_gates --parallel 8
```

The exact CTest registrations passed with their
`--benchmark_min_time=0.05s` arguments. The real cases use five repetitions
and let the minimum time control iteration calibration:

```text
ctest --test-dir F:\ThemisDB-build-cdc-bench-verify -R "^bench_(changefeed_throughput|cdc_pipeline|cdc_delivery_gates)$" --output-on-failure -V
```

Google Benchmark JSON was produced under
`F:\ThemisDB-build-cdc-bench-verify\bench_results\current` as:

- `bench_changefeed_throughput.json`
- `bench_cdc_pipeline.json`
- `bench_cdc_delivery_gates.json`

The JSON contains aggregate and per-repetition rows, native host/build-tool
context, and no benchmark error rows. Every iteration row reports latency
percentiles, measured throughput, and RocksDB memory counters. Results remain
machine- and run-dependent; this smoke verification is not a promoted
performance baseline.

**Exact model backend not verifiable from final document text alone.**
