---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# API Contract: LLM Streaming

This page records the source-backed formatting-helper API in
`include/llm/streaming_handler.h` and identifies the separate inference/HTTP
streaming interfaces. `src/llm_streaming/` contains no runtime implementation;
the helper is not the implementation used by the server route.

## Public helper surface

Namespace: `themis::llm`; class: `StreamingHandler`.

### `formatSseEvent(token, request_id, index, done = false)`

Returns an SSE `data:` block containing a JSON object with the `id`, `token`,
`index`, and `done` fields, followed by two newline characters. String values
are escaped for JSON, including control characters. The caller supplies the
index; this function does not maintain sequence state.

### `formatDoneEvent(request_id)`

Returns `data: [DONE]\n\n`. The request ID is used for a debug log message and
is not included in the returned wire string.

### `formatChunkedData(data)`

Returns one HTTP/1.1 chunk-framing string: hexadecimal byte length, CRLF, data,
then CRLF. An empty input formats a zero-length chunk. The helper does not own
an HTTP connection or manage a complete response.

### `makeStreamCallback(sink, request_id)`

Returns a callback that assigns a zero-based index using a shared
`std::atomic<size_t>` counter with `std::memory_order_relaxed`, then calls
`sink` with an SSE event having `done=false`. An empty `sink` causes
`std::invalid_argument`. Copies of the returned callback share the counter.
This helper does not emit a final `[DONE]` event automatically. Atomic index
allocation does not serialize sink calls or guarantee concurrent calls reach
the sink in index order; sink thread safety and transport behavior are caller
responsibilities.

## Explicitly not established by this API

No public API is present here for opening/closing sessions, cancellation,
backpressure, stream registries, gRPC, error codes, or lifecycle state
transitions. The separate `EmbeddedLLM` API declares
`generateStreaming(prompt, callback, max_tokens=512)` and
`generateStreamingSSE(prompt, callback, request_id="", max_tokens=512)` in
`include/llm/embedded_llm.h`. They synchronously return generated text and
accept callbacks; the SSE method formats callback values, but does not manage a
network transport.

`GET /api/v1/llm/stream` is implemented in
`LLMApiHandler::handleStreamInference`. It accepts `prompt`, optional
`request_id`, and optional `max_tokens` query parameters (default 512, maximum
4096). Query-bearing targets are dispatched to this route. Duplicate recognized
parameters, malformed percent encoding, a missing/empty `max_tokens`, a
non-numeric value, and values outside `1..4096` return HTTP 400 rather than
silently selecting the default. `prompt` remains required.

The handler buffers at most 1 MiB of SSE-formatted output before returning an
HTTP `string_body`, so this endpoint does not provide incremental network
delivery. Exceeding the buffer bound, provider-declared failure, or provider
exceptions discard the buffered-but-not-delivered partial response and return
an HTTP 502 JSON error. A completed success returns one
`event: done\ndata: {"done":true}` outcome. The endpoint does not emit an SSE
`retry:` directive because it implements neither reconnect nor replay. Nothing
is retried automatically; the caller must decide whether a request is
idempotent before issuing a new request.

Disconnect cancellation and network backpressure are not available while the
synchronous handler is generating and buffering. The route smoke test checks
query dispatch and authentication failure. Successful authenticated transport
coverage and real-model TTFT/inter-token measurements remain open evidence
gaps. The module stress/soak tests are stubs and do not test this route.

The OpenAI-compatible `POST /v1/chat/completions` handler also supports
`"stream": true`. It sets `InferenceRequest::stream_callback`, gathers formatted
SSE chunks in the same 1 MiB bound, and returns a complete `string_body`
response only after the plugin reports `success=true`. A successful response has
one final status chunk and one `[DONE]` sentinel. Provider failure, admission
rejection, or a buffer-limit failure cannot publish that success framing:
provider failure is HTTP 502, admission is HTTP 429, and the output limit is
HTTP 502. It does not expose stream cancellation or network backpressure.

`POST /api/v1/llm/aql/explain/stream` uses the same buffered contract: at most
1 MiB, exactly one done event after success, and HTTP 502 JSON without partial
SSE on provider or buffer failure. It does not advertise automatic retry.

`AsyncInferenceEngine` has separate cancellation/deadline support, but these
HTTP handlers do not submit their streaming requests through it; those controls
are not part of either route's contract.

## Source references

- `include/llm/streaming_handler.h`
- `src/llm/streaming_handler.cpp`
- `include/llm/embedded_llm.h`
- `src/llm/embedded_llm.cpp`
- `src/server/llm_api_handler.cpp`
- Direct helper unit tests: `tests/llm/test_streaming_handler.cpp`
- Validation stubs: `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp`
  and `tests/integration/test_llm_streaming_soak.cpp`
