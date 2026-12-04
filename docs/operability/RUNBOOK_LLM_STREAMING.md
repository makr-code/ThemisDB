---
Author: "ThemisDB Contributors"
Created: "2026-09-16"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../src/server/API.md"
  - "../../src/server/ARCHITECTURE.md"
  - "../../src/server/ROADMAP.md"
  - "../../src/server/http_server.cpp"
  - "../../src/server/llm_api_handler.cpp"
  - "../../src/server/query_api_handler.cpp"
  - "../../src/server/continuous_query_api_handler.cpp"
  - "../../src/server/changefeed_api_handler.cpp"
  - "../../src/server/http2_session.cpp"
  - "../../src/server/http3_session.cpp"
  - "../../src/llm_streaming/README.md"
  - "../../tests/CMakeLists.txt"
  - "../../tests/legacy/chunked/test_chunked_response_writer.cpp"
Related_Milestone: "DOC-MONTHLY-2026-12"
---

Exact model backend not verifiable from final document text alone.

# Runbook: HTTP LLM/SSE Response Buffering

## Purpose and current boundary

This runbook covers diagnosis of delayed or incomplete HTTP responses from
LLM, query-SSE, continuous-query and changefeed-SSE endpoints. “SSE” and
“stream” describe response formats or handler-side event production; they do
not currently imply incremental socket delivery.

The HTTP/1 plain and TLS sessions receive a complete `response<string_body>`,
perform one `async_write`, and read the next request only after that write
completes. The HTTP/2 path also buffers a complete route response before
transport callback slicing. HTTP/3 receives a complete response; its response
payload owner/lifetime is not established by the visible submission path.
These are source findings, not proof of transport behavior in a running
deployment. See the [server response contract](../../src/server/API.md#http-response-delivery-and-stream-shaped-endpoints).

LLM SSE handlers buffer generated output, with a 1 MiB response limit, and
return only after generation completes. Query and continuous-query SSE also
build the full body before return. The changefeed fallback may have a bounded
event queue with drop-oldest overflow, but it writes to an `ostringstream`
and returns a complete body. Queue tracking is not a network acknowledgement
and does not establish at-least-once delivery. The `src/llm_streaming/`
directory is documentation-only, not an HTTP endpoint streaming runtime.

## Symptoms and source-backed diagnosis

### Delayed first byte or slow completion

- Current handler paths produce a complete body before the HTTP session starts
  writing it. A client therefore cannot use first-byte delay as evidence of
  token-generation rate or server-side socket backpressure.
- HTTP handler logs may contain request-level start/completion or failure
  details (for example request ID and buffered byte count on selected LLM
  routes). They do not establish bytes received by the client, token drain
  rate, first-byte time, or a transport ACK.
- No HTTP endpoint token-buffer drain, slow-reader/backpressure, disconnect
  cancellation, or token-ordering telemetry/configuration was established by
  this source trace. Do not query or change the old `llm_streaming.*` settings
  or expect the former `[LLM_STREAM:*]` log patterns as active endpoint
  controls/signals.

### LLM response limit or generation failure

The LLM streaming handlers cap the assembled response at 1 MiB. An exceeded
limit or generation exception is mapped to an error response before the
successful SSE body is returned; the current trace did not execute this
behavior against a live client. Compare handler-level error/completion logs
where available with the HTTP request/write outcome. A successful handler
completion log is not proof that the client received the response.

### Disconnect, timeout, or partial delivery

The HTTP route has a disconnect checkpoint, but no producer-cancellation
contract; generation may have completed before transport writing begins.
Session timeout closes the connection and is not a generation-size or
generation-duration bound. A transport write error is not evidence that
upstream token work was cancelled. For changefeed, queue overflow may discard
oldest events before body assembly; it is not equivalent to a client delivery
or acknowledgement result.

## Operator actions

1. Record endpoint, protocol/build configuration, request ID when available,
   server-side handler outcome, HTTP status, and client-observed completion or
   disconnect. Keep handler completion separate from transport delivery.
2. For LLM error responses, inspect the endpoint's existing handler error log
   and confirm whether its response-size limit or generation failure was
   reported. Do not increase undocumented `llm_streaming.*` settings.
3. For changefeed gaps, record the configured endpoint mode and available
   queue/drop counters or logs. Do not promise replay or at-least-once delivery
   from queue tracking alone; preserve any sequence/consumer evidence for
   follow-up.
4. If diagnosis requires proof of first-byte timing, slow-reader behavior,
   disconnect cancellation, HTTP/2 ordering or HTTP/3 payload lifetime, treat
   it as an engineering validation gap. Do not infer it from unit-test
   registration or a completed-response log.
5. Escalate reproducible delivery gaps with protocol, endpoint, request ID,
   client disconnect timing, available handler/server logs and whether the
   protocol was enabled and permitted by the edition. Avoid throughput or
   latency-regression claims without a measurement.

## Validation and open work

SSE/LLM handler and HTTP/3 readiness test targets are registered, and chunked
writer unit tests exercise encoding. Those tests do not establish first-byte
delivery, slow-reader backpressure, producer cancellation, response bounds
under transport load, HTTP/2 overlapping-write ordering, or HTTP/3 body
ownership/framing. None was executed as part of this read-only trace.

The existing [P1 incremental response task](../../src/server/ROADMAP.md#in-progress)
owns the implementation and acceptance work: a producer-owned cancellable
incremental body; transport-coupled backpressure; HTTP/3 payload ownership and
framing; disconnect cancellation; and executed first-byte/slow-reader tests
for enabled protocol configurations. It also requires query, LLM and
changefeed tests that define overflow/drop and delivery semantics. Do not
create a parallel streaming task.

## Canonical evidence

- Server HTTP response behavior: `src/server/http_server.cpp:15921-15989,16402-16458`.
- HTTP/2 full-body copy and callback slicing:
  `src/server/http2_session.cpp:677-759,497-535`; write scheduling
  `src/server/http2_session.cpp:239-287` is an unverified runtime ordering risk.
- HTTP/3 response submission and reader:
  `src/server/http3_session.cpp:881-966,931-956,1320-1450`; owner-chain
  lifetime and transfer-encoding framing remain unverified.
- Handler buffering: `src/server/llm_api_handler.cpp:963-1022,1051-1134,2530-2610`,
  `src/server/query_api_handler.cpp:4580-4645`,
  `src/server/continuous_query_api_handler.cpp:320-374`, and
  `src/server/changefeed_api_handler.cpp:136-205,763-885`.
- Registered tests and encoder-only evidence:
  `tests/CMakeLists.txt:15068-15088,16221-16253` and
  `tests/legacy/chunked/test_chunked_response_writer.cpp:63-361`.
