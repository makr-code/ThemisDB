---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Streaming Context

## Runtime boundary

`src/llm_streaming/` is documentation only. Runtime ownership is split between
`include/llm/streaming_handler.h`, `src/llm/embedded_llm.cpp`, and
`src/server/llm_api_handler.cpp`. The HTTP routes buffer complete
`http::string_body` responses; they do not provide incremental network
delivery.

## Bounded and failure semantics

- GET streaming recognizes query-bearing targets and rejects duplicate,
  malformed, or out-of-range `max_tokens` values instead of silently defaulting.
- GET, AQL-explain, and OpenAI-compatible streaming buffer at most 1 MiB. Overflow returns
  HTTP 502 and never publishes the accumulated partial output.
- Provider failure is fail-safe: `EmbeddedLLM::generateStreaming` throws when
  the typed response has `success=false`, and the OpenAI route inspects the
  plugin response before adding success framing.
- Successful OpenAI output has one final status chunk and one `[DONE]`.
- No automatic retry, replay, reconnect directive, disconnect cancellation, or
  network backpressure is implemented.

## Evidence and remaining gates

Focused tests cover provider-declared failure, exactly-once callback delivery,
OpenAI successful terminal framing, failure suppression, and the 1 MiB bound.
The module stress/soak/benchmark fixtures remain local stubs and are not
production performance evidence. TTFT/inter-token tail latency, representative
hardware baselines, authenticated GET transport coverage, concurrency order,
and disconnect cancellation remain release gaps.

The required module governance set is restored under `src/llm_streaming/`.
That inventory closes documentation-presence drift only. It does not establish
test execution, transport publication, security approval, or release readiness.

Canonical details: `src/llm_streaming/README.md`,
`src/llm_streaming/ARCHITECTURE.md`,
`src/llm_streaming/PRODUCTION_REQUIREMENTS.md`, and
`src/llm_streaming/ROADMAP.md`.
