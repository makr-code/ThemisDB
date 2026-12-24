---
Author: "ThemisDB Contributors"
Created: "unknown (pre-existing document; creation date not recorded)"
Last Updated: "2026-12-24"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Network Performance Evidence

## Current benchmark sources

The network benchmark targets are in `benchmarks/network/`:

| Source | Cases | What they establish |
|---|---|---|
| `bench_network_release_gates.cpp` | NRG-01..NRG-06 | In-process frame dispatch, auth/rate-limit helpers, WebSocket dispatch, mock accept, serialization gates |
| `bench_network_routing_gates.cpp` | NRG-07..NRG-12 | In-memory topology, load-balancer, circuit-breaker, queue, and session-guard paths |
| `bench_network_protocol_path.cpp` | NRG-P1..NRG-P4 | Explicit stub/model cases for WebSocket parsing, zero-copy overhead, QUIC 0-RTT, and gRPC metadata |
| `bench_resp3_gates.cpp` | RESP3-B01..B04 | Production RESP parser, immutable registry, response encoder and real loopback `RespServer` PING path |

The release and routing targets define regression thresholds; they do not
measure production listener capacity or prove live transport latency. The
protocol-path cases are stubs, and representative hardware baselines remain
pending. Do not report these thresholds as achieved measurements.

No current network benchmark directly compares `ProtobufParser`/
`ProtobufSerializer` with libprotobuf or measures live TCP/TLS/QUIC/gRPC
throughput.

## Specific Expectations

| Target ID | Expectation | Benchmark case |
|---|---|---|
| RESP3-B01 | RESP command parsing stays <= 50 µs | `benchmarkParser/iterations:10000` |
| RESP3-B02 | Immutable command lookup stays <= 1 µs | `benchmarkRegistryLookup/iterations:100000` |
| RESP3-B03 | 64-byte bulk response encoding stays <= 10 µs | `benchmarkResponseEncoding/64/iterations:10000` |
| RESP3-B03-4096 | 4096-byte bulk response encoding stays <= 10 µs | `benchmarkResponseEncoding/4096/iterations:10000` |
| RESP3-B04 | Loopback PING through the production listener stays <= 2 ms | `benchmarkPingRoundTrip/iterations:1000/real_time` |

The 2026-12-24 Windows Release benchmark CTest is the initial focused RESP3
baseline. It is valid for the recorded host/build profile and is not a remote,
TLS, Redis-compatibility, sustained-load, allocation or p99 claim.

### RESP3 baseline (2026-12-24)

| Gate | Mean result | Budget | Result |
|---|---:|---:|---|
| RESP3-B01 | 400 ns | <= 50 µs | PASS |
| RESP3-B02 | 36.6 ns | <= 1 µs | PASS |
| RESP3-B03 / 64 B | 191 ns | <= 10 µs | PASS |
| RESP3-B03-4096 / 4096 B | 265 ns | <= 10 µs | PASS |
| RESP3-B04 loopback PING | 88.150 µs real time | <= 2 ms | PASS |

The result was produced by
`test_resp3_server_network_FocusedTests`' sibling benchmark target
`bench_network_bench_resp3_gates` on Windows Release, 20 logical CPUs at
3.696 GHz. The registered CTest and `compare_expectations.py` postprocessor
reported 5 PASS, 0 FAIL, 0 WARN. This baseline does not claim percentile,
multi-client, remote-network, TLS, sustained-load or peak-memory behavior.

## Build and run

The `linux-release` preset disables benchmarks by default. Configure and build
with:

```sh
cmake --preset linux-release -DTHEMIS_BUILD_BENCHMARKS=ON
cmake --build build-gcc-linux-release --target \
  bench_network_bench_network_release_gates \
  bench_network_bench_network_routing_gates \
  bench_network_bench_network_protocol_path
```

For the opt-in RESP3 profile, build with `THEMIS_ENABLE_RESP3=ON` and add:

```sh
cmake --build <build-dir> --target bench_network_bench_resp3_gates
ctest --test-dir <build-dir> -R '^bench_network_bench_resp3_gates$' \
  --output-on-failure
```

Run the relevant executable for its Google Benchmark output. Record compiler,
build flags, hardware, exact case, and whether the path is modeled or stubbed
before comparing results. See [`RESEARCH.md`](RESEARCH.md) for measurement
controls and limits.
