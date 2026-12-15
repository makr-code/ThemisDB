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

# LLM Streaming Module Gaps

Provenance: level1 module documentation; SOT domain `module-behavior`.
Canonical sources: `include/llm/streaming_handler.h`,
`src/llm/streaming_handler.cpp`, `src/llm/embedded_llm.cpp`,
`src/server/llm_api_handler.cpp`. This page tracks verified gaps; release
decisions belong to the root [`ROADMAP.md`](../../ROADMAP.md).

## Implementation gaps

| ID | Gap | Current evidence | Required closure evidence |
|---|---|---|---|
| LLMS-GAP-01 | No incremental network delivery | `handleStreamInference`, `handleStreamExplainAql`, and the OpenAI streaming path accumulate SSE text and return a `string_body` | Product decision on buffered vs incremental; if incremental, transport tests |
| LLMS-GAP-02 | `StreamingHandler` is not on the production route path | GET route uses `EmbeddedLLM::generateStreamingSSE` + `LlamaWrapper::formatStreamTokenAsSSE` | Either route adoption or documented removal/ownership decision |
| LLMS-GAP-03 | No cancellation or client-disconnect propagation | None found in the four runtime files | Implemented and tested cancellation at the owning handler |
| LLMS-GAP-04 | No authenticated successful GET delivery test | `tests/llm/test_llm_aql_explain_stream_api.cpp` covers unauthenticated/missing-prompt cases only | Authenticated route test for events and terminal/error behavior |
| LLMS-GAP-05 | Callback index not ordered under concurrency | `makeStreamCallback` uses a relaxed atomic counter; sink calls are not serialized | Documented sink contract and concurrency tests |
| LLMS-GAP-06 | No streaming-specific metrics or backpressure | No source evidence | Metrics and backpressure behavior or explicit exclusion |
| LLMS-GAP-07 | Module stress/soak/benchmark are stub-based | They do not call `StreamingHandler`, routes, or model backends | Production-path tests/benchmarks on stated hardware |
| LLMS-GAP-08 | Request ID is not validated | No route-level validation found; `formatDoneEvent` logs it at debug level | Validation/constraint and log-handling tests |

## Priorities

- [x] Restore the required governance-document inventory and remove stale
  active publication pages that described incremental delivery.
- [ ] Decide buffered vs incremental delivery (LLMS-GAP-01).
- [ ] Add authenticated route integration tests (LLMS-GAP-04).
- [ ] Define cancellation, backpressure, and metrics behavior if incremental
  delivery is required (LLMS-GAP-03, LLMS-GAP-06).

No target dates or owners are established by the reviewed sources.

See [`AUDIT.md`](AUDIT.md), [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md), and [`ROADMAP.md`](ROADMAP.md).

> Exact model backend not verifiable from final document text alone.
