---
Author: "ThemisDB Contributors"
Created: "2026-05-31"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Model_Attribution: "Exact model backend not verifiable from final document text alone."
AI_Contributor: "themisdb-doc-orchestrator"
Human_Review: false
Human_Author: "unknown"
---

# PERFORMANCE_EXPECTATIONS - src/themis

## Scope

- Module: src/themis
- This file defines measurable themis core module performance expectations for release gating.

## Benchmark Reference

- Relevant benchmark files:
  - benchmarks/themis/bench_themis_core.cpp
  - benchmarks/themis/bench_themis_dedicated_gates.cpp
  - benchmarks/themis/bench_themis_release_gates.cpp

## Specific Expectations

| Target ID | Expectation | Benchmark case |
|---|---|---|
| THMP-1 | secure module admission denial path remains bounded before native open | BM_ModuleLoader_DenialBeforeNativeOpen |
| THMP-1A | direct hash + OS library-open diagnostic remains measurable but non-gating | BM_ModuleLoad_WithHashVerify |
| THMP-2 | build configuration cold/warm access paths remain bounded | BM_GetBuildConfiguration_Cold, BM_GetBuildConfiguration_Warm |
| THMP-3 | license and edition gate hot-path behavior remains bounded | BM_LicenseValidation_Ed25519, BM_EditionManager_IsFeatureEnabled_HotPath |
| THMP-4 | wire server concurrent-session path remains bounded | BM_WireServer_ConcurrentSessions_10k |
| THMP-4A | canonical listener TLS handshake plus framed ping remains measurable | BM_WireServer_TLSHandshakePing |

## Module Hard Gates (v1.0 docs baseline)

| Gate ID | Expectation | Measurement |
|---|---|---|
| THMG-1 | Regression <= 10 percent vs release baseline | (current - baseline) / baseline |
| THMG-2 | themis core hot-path p99 <= release threshold | p99 from mapped themis benchmark cases |
| THMG-3 | No mapped benchmark case missing in release run | benchmark run manifest completeness |

## Safety and degraded-state gates

These gates are release blockers even when performance is within budget:

| Gate ID | Observable requirement | Reproducible check |
|---|---|---|
| THSF-1 | A legacy username-only or unsupported-version assertion never sets a principal or reaches a backend callback | focused loopback wire test for `OP_AUTH_RESPONSE`; expected authentication error and `is_authenticated() == false` |
| THSF-2 | A valid credential yields only the provider-derived principal; tenant mismatch and authorization denial execute zero backend callbacks | real-frame loopback tests with configured authentication/authorization providers |
| THSF-2A | An allowed authenticated request passes the exact principal, action, resource, and session identity to a context-aware backend; legacy callbacks cannot be used | real-frame loopback test plus provider-context assertions |
| THSF-3 | A missing AQL, geo, time-series, or graph backend returns `503` and does not terminate the async dispatch path | focused handler test with no injected backend; assert bounded response and subsequent server liveness |
| THSF-4 | Runtime configuration cannot disable module signature checks or permit unsigned modules | focused policy test; both weakening setters must throw |
| THSF-5 | Missing, malformed, untrusted, revoked, or tampered module trust evidence activates zero modules and executes zero native constructors | signed fixture and pre-open constructor-marker matrix |
| THSF-6 | A configured hash manifest is nonempty, schema-valid, and complete for every admitted module | strict atomic load tests plus positive and missing-entry loader tests |
| THSF-7 | Pipelined or slow-reader wire responses remain bounded and preserve frame order | queue-limit/slow-reader focused test; max queued bytes fixed at 4 MiB |

Substitute-based stress and dedicated-gate benchmarks are not accepted as
evidence for THSF or THMP production readiness. A release run must identify the
commit, build mode, OS/CPU, trust configuration, workload, raw latency samples,
errors, and saturation behavior. Numeric latency thresholds remain unapplied
until a representative baseline has been retained.
`BM_ModuleLoad_WithHashVerify` is a direct filesystem/OS diagnostic and must not
be reported as the canonical `ModuleLoader` path.
`BM_WireServer_TLSHandshakePing` executes the canonical `themis::wire` listener
over loopback TCP/TLS with a real Protobuf-server ping. It requires
`THEMIS_BENCH_WIRE_TLS_CERT` and `THEMIS_BENCH_WIRE_TLS_KEY`; without them it
skips rather than measuring a fallback. It is non-gating until repeated
representative runs retain commit/build/OS/CPU/certificate configuration plus
p50/p95/p99, errors, and saturation evidence.

### Diagnostic execution evidence (2026-12-02)

- Build: `CMAKE_BUILD_TYPE=Release`, with
  `THEMIS_DIAGNOSTIC_MODE=ON`, `THEMIS_RELEASE_BUILD=OFF`,
  benchmark runtime auto-enablement disabled, and LLM/GPU/gRPC/HTTP disabled.
- Host: 4 CPUs at 3,695 MHz; L1D/L1I 32 KiB, L2 1 MiB, shared L3 32 MiB.
- Command: `bench_themis_core
  --benchmark_filter=BM_WireServer_TLSHandshakePing/iterations:20
  --benchmark_repetitions=3`, using a one-day locally generated RSA-2048
  certificate.
- Results: 1.321 ms, 1.283 ms, and 1.253 ms real time per TLS handshake plus
  framed ping; median 1.283 ms, mean 1.286 ms, 2.65% CV, and approximately
  1,347 items/s median.
- No errors occurred in the 60 measured operations. Google Benchmark reported
  the library build type as `debug` despite the configured build type, so this
  result is diagnostic only and is not release-profile, p50/p95/p99, saturation,
  cross-platform, or representative-hardware evidence.

## Validation

- Expectations are met when mapped benchmarks run reproducibly in release profile and remain inside configured thresholds.
- Mapping should be expanded as additional themis core benchmark scenarios are introduced.
- The CMake file currently registers three benchmark targets when
  `THEMIS_BUILD_BENCHMARKS` is enabled. Registration and benchmark case
  definitions do not prove a benchmark was built or run. The TLS handshake case
  now has one diagnostic Linux run above; the numeric release baseline and
  threshold values and representative repeated execution artifacts remain
  unavailable. The 10% comparison remains a stated expectation, not a verified
  gate result.

## Sourcecode Verification (Module: themis/performance)

- Verified benchmark sources:
  - benchmarks/themis/bench_themis_core.cpp
- Verified mapping surfaces:
  - module load/verify, build-info, license/edition gating, and wire-session behavior
- Result:
  - Referenced benchmark cases exist in current benchmark sources.
  - Release gates remain tied to reproducible benchmark runs and baseline comparisons.