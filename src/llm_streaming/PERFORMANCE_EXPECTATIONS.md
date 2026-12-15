---
Author: "ThemisDB Team"
Created: "2026-12-07"
Last Updated: "2026-12-15"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Streaming Performance Expectations

Provenance: level1 module documentation; SOT domain `module-behavior`.
Canonical sources: `src/llm/streaming_handler.cpp`,
`src/llm/embedded_llm.cpp`, `src/server/llm_api_handler.cpp`. Root
[`ROADMAP.md`](../../ROADMAP.md) is canonical for project-level targets.

## Scope

No production streaming latency, throughput, or time-to-first-token target has
been agreed or measured. This page records what is and is not established.

## Source-backed resource bounds (not performance results)

| Property | Value | Source |
|---|---|---|
| Buffered SSE body limit | 1 MiB (`kMaxBufferedStreamBytes`); overflow → HTTP 502, no partial output | `src/server/llm_api_handler.cpp` |
| `max_tokens` range on GET route | 1..4096 (default 512) | `src/server/llm_api_handler.cpp` |
| Delivery model | Whole response returned after generation (no incremental flush), so first-byte latency equals full generation time | `src/server/llm_api_handler.cpp` |
| Helper cost | String formatting per token; `makeStreamCallback` uses one relaxed atomic increment per call | `src/llm/streaming_handler.cpp` |

## Current benchmark coverage

| Source | What it measures | Limitation |
|---|---|---|
| `benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp` | In-process stub operations | Does not call `StreamingHandler`, the HTTP routes, or a model backend; numeric labels are not enforced thresholds |
| `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp`, `tests/integration/test_llm_streaming_soak.cpp` | Stub stress/soak behavior | Not runtime performance evidence |

## Status

| Metric | Target | Current evidence | Status |
|---|---|---|---|
| Time to first token over network | Not defined | Not applicable to buffered delivery | Not established |
| Per-token formatting overhead | Not defined | No production-path measurement | Not established |
| Concurrent streams | Not defined | No measurement | Not established |
| Memory per stream | ≤ 1 MiB buffered output (bound, not measured RSS) | Source constant only | Bound only |

## Measurement requirements

Before claiming any target, record code revision, build configuration, model
and backend, hardware, prompt set, sample count, p50/p95/p99, throughput, peak
RSS, and error rates on the real route. A benchmark must fail or mark itself
invalid rather than silently substituting a stub.

The 2026-12-15 documentation closeout adds no execution claim. It only restores
the governance inventory and keeps registration, execution, and benchmark
evidence as separate states.

See [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md) and [`MODULE_GAPS.md`](MODULE_GAPS.md) (LLMS-GAP-07).

> Exact model backend not verifiable from final document text alone.
