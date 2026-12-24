---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-24"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Network Benchmarks

`CMakeLists.txt` discovers `bench_*.cpp` files when
`THEMIS_BUILD_BENCHMARKS=ON` and Google Benchmark is available. It registers
each executable as a CTest benchmark target and installs it under
`bin/benchmarks`.

The Linux release preset disables benchmarks by default. Configure and build
the current gate executables with:

```sh
cmake --preset linux-release -DTHEMIS_BUILD_BENCHMARKS=ON
cmake --build build-gcc-linux-release \
  --target bench_network_bench_network_release_gates \
           bench_network_bench_network_routing_gates \
           bench_network_bench_network_protocol_path
```

The release and routing gates exercise in-process helper paths; the protocol
path cases are explicitly stubs. These targets do not establish live transport
capacity or production latency. See [`../../src/network/RESEARCH.md`](../../src/network/RESEARCH.md)
for measurement limits and interpretation.

When `THEMIS_ENABLE_RESP3=ON`, the `bench_network_bench_resp3_gates` target
adds production RESP3 measurements. It covers incremental command parsing,
immutable registry lookup, bulk-response encoding, and a real loopback TCP
`PING` roundtrip through `RespServer`. The network case is intentionally
loopback-only and is not a Redis compatibility or remote/TLS benchmark.
On 2026-12-24, the registered benchmark CTest and expectation postprocessor
passed 3/3 with all five mapped targets within budget; the retained baseline is
documented in `src/network/PERFORMANCE_EXPECTATIONS.md`.
