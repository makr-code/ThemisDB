---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Security Notes: LLM Streaming

## Verified implementation behavior

`src/llm/streaming_handler.cpp` escapes backslash, double quote, common JSON
control characters, and other bytes below `0x20` when building the `token`
and `id` JSON string values in `formatSseEvent`. It emits a structured SSE
`data:` line. `formatDoneEvent` logs the request ID at debug level and returns
the fixed `data: [DONE]\n\n` string. `makeStreamCallback` rejects an empty sink
by throwing `std::invalid_argument`.

These are narrow formatting/input checks. The route is protected by the LLM
handler's bearer-token validation and accepts prompt/request data in URL query
parameters; this does not establish request-ID validation, payload size limits,
rate limits, transport encryption, client isolation, or a complete defense
against application-level injection. The handler accepts `max_tokens` only in
the range 1..4096, rejects malformed or duplicate recognized query fields, and
buffers at most 1 MiB. Provider failure or overflow returns HTTP 502 without
publishing buffered partial output. The caller/HTTP server owns transport
behavior; disconnect cancellation and network backpressure remain unavailable.

The separate OpenAI-compatible `POST /v1/chat/completions` path uses API-key
validation via `PolicyEngine`, not the JWT bearer-token gate. It uses the same
1 MiB bound and only publishes success framing after a successful provider
result. No route-level evidence was found for request-ID validation or
disconnect cancellation.

## Unverified trust boundaries

The helper interface receives a token, request ID, and callback sink, but the
server's HTTP/SSE path uses `EmbeddedLLM` and `LlamaWrapper` directly rather than
this helper. The route validates bearer authentication before dispatch; no
route-level evidence was found for request-ID validation, cancellation,
backpressure controls, or diagnostic redaction.

## Security review requirements for future integration

- Validate or constrain request identifiers and sensitive text before logging.
- Retain the 1 MiB route bound and validate it after formatter or adapter
  changes.
- Do not turn SSE reconnect into an unbounded retry loop; the current routes do
  not emit `retry:` or replay events.
- Review prompt and request-ID exposure through the query string and logs.
- Verify that the actual transport applies the intended authentication and
  authorization policies.
- Exercise JSON escaping and error behavior through direct tests and any real
  transport integration.
- Document concurrency and sink ownership before concurrent use.

`tests/llm/test_streaming_handler.cpp` checks selected escaping and helper
behavior. `tests/llm/test_llm_aql_explain_stream_api.cpp` checks unauthenticated
route behavior but not successful authenticated delivery or transport security.
The stress/soak fixtures and benchmark use local stubs and provide no production
security validation.

The current source audit and unresolved security-adjacent gaps are tracked in
[`AUDIT.md`](AUDIT.md) and [`MODULE_GAPS.md`](MODULE_GAPS.md). File presence
or a documentation-only update does not constitute security sign-off. The
2026-12-15 closeout restores documentation evidence only and leaves
authenticated route security, request-ID exposure, disconnect behavior, and
production diagnostics as explicit follow-up work.

## Sources

- `include/llm/streaming_handler.h`
- `src/llm/streaming_handler.cpp`
- `src/server/llm_api_handler.cpp`
- `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp`
- `tests/integration/test_llm_streaming_soak.cpp`
