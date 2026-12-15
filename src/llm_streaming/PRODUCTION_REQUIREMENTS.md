---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Streaming — Production Requirements (Proposed)

## Current status

`src/llm_streaming/` is docs-only. The helper is in
`src/llm/streaming_handler.cpp` and `include/llm/streaming_handler.h`. A separate
HTTP/SSE inference route exists at `GET /api/v1/llm/stream` and an
OpenAI-compatible streaming mode at `POST /v1/chat/completions`; both buffer the
complete response body before returning it, rather than delivering events
incrementally over the network.
Neither route has verified disconnect cancellation or backpressure, and the
stub-based module tests/benchmark do not validate them. Requirements below
distinguish this current behavior from proposed acceptance work.

## Proposed ownership and behavior requirements

- Treat `LLMApiHandler` as the owner of the current HTTP route and
  `EmbeddedLLM` as its inference callback boundary; assign any new transport
  lifecycle behavior to the relevant owner.
- Define and test stream identity, completion, cancellation, disconnect, and
  cleanup behavior in that owner.
- Specify ordering semantics under concurrent callback invocations; the
  helper's atomic index does not serialize sink delivery.
- Keep buffered `string_body` output bounded at the server boundary. The
  implemented limit is 1 MiB; crossing it is HTTP 502 and buffered partial
  output is not published.
- Decide whether buffered `string_body` delivery is acceptable; if not, define
  incremental writes and their backpressure, disconnect, cancellation, and
  cleanup behavior before implementing them.
- Treat retry as caller-owned. The current SSE routes do not emit `retry:`,
  replay events, or reconnect automatically. Any future retry must have an
  explicit finite attempt/deadline budget and observable metrics.
- Add diagnostics and operator procedures that correspond to observable
  source behavior.

## Acceptance evidence (not yet demonstrated)

- [x] current HTTP routes, callers, and buffered response behavior are mapped
      to source
- [x] the required governance-document inventory is restored and the active
      Soll-Ist record can be synchronized to it
- [x] direct helper unit tests exist for escaping, indexes, sink behavior, and
      empty-sink exception semantics
- [x] a server API smoke test checks unauthenticated route/auth behavior
- [~] add authenticated route integration tests for generated events and
      terminal/error response behavior
- [~] execute/maintain those tests and extend coverage for callback copies and
      concurrency semantics
- [~] route integration tests exercise actual inference callbacks, response
      buffering, terminal/error events, and the selected transport behavior
      (provider failure, successful OpenAI terminal framing, and 1 MiB bounds
      are covered; real authenticated GET transport remains open)
- [ ] cancellation, disconnect, and backpressure are implemented and tested if
      incremental network delivery is required
- [ ] performance criteria are confirmed, measured, and reported on a stated
      hardware profile; stub benchmark labels are not baselines
- [ ] streaming-specific configuration is either implemented/documented or
      explicitly excluded; current route parameters are documented
- [ ] diagnostics and operational procedures are verified
- [ ] release claims are traceable to the owning implementation and evidence

## Existing validation and build references

- Direct helper unit test:
  `tests/llm/test_streaming_handler.cpp`
- Focused stub test source:
  `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp`
- Integration soak stub source:
  `tests/integration/test_llm_streaming_soak.cpp`
- Stub benchmark:
  `benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp`
- CMake registration: `tests/llm_streaming/CMakeLists.txt`,
  `tests/integration/CMakeLists.txt`, and
  `benchmarks/llm_streaming/CMakeLists.txt`

The unit test is evidence for its individual helper cases. The stub stress,
soak, and benchmark sources are not acceptance evidence for a production
runtime.

**TODO / assumption:** product owner, deployment profile, incremental-delivery
requirement, and release milestone are not established by the sources reviewed.

Current evidence and remaining work are summarized in
[`AUDIT.md`](AUDIT.md), [`MODULE_GAPS.md`](MODULE_GAPS.md), and
[`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md). Closing this
documentation issue does not mark the unchecked runtime, performance, or
security acceptance items above as met.
