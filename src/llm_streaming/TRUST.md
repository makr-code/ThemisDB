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

# Trust Notes: LLM Streaming

## What the sources establish

The public `StreamingHandler` helper accepts string data and a caller-supplied
sink. Its implementation formats SSE/chunked strings, assigns atomic indexes
in the callback adapter, rejects an empty sink, and logs a request ID when
formatting the fixed `[DONE]` sentinel. This is a limited local API surface,
not itself the server's streaming path.

The server implements `GET /api/v1/llm/stream` through
`LLMApiHandler::handleStreamInference` and `EmbeddedLLM::generateStreamingSSE`.
Bearer-token validation occurs before route dispatch. SSE events are buffered
into one response body capped at 1 MiB and returned after generation. Invalid
recognized query fields and provider-declared failures are rejected rather than
silently completed. The source does not prove incremental network delivery or
client-disconnect cancellation.

The OpenAI-compatible `POST /v1/chat/completions` streaming mode uses a
separate API-key validation path through `PolicyEngine`, and likewise uses the
1 MiB buffer. A failed provider result or output overflow cannot publish
success completion framing.

## What remains unverified

- Association of supplied request IDs with authenticated users and model output.
- Identity validation and authorization behavior beyond the route's initial
  authentication checks.
- Sink ownership, concurrency, and whether event order is preserved.
- Cancellation, timeout, queue/backpressure, and cleanup behavior.
- Production diagnostics, deployment controls, and security testing.

The direct helper unit test covers selected formatting/callback cases. The
server API smoke test checks unauthenticated route handling but does not cover
successful authenticated generation or delivery. The in-process stress/soak
tests and benchmark use local stand-ins. None validates the unverified
production boundaries above. The module's lifecycle, ordering, and failure
requirements remain proposed until implemented and tested in the owning
runtime.

## Trust conclusion

Trust should be limited to the exact helper behavior documented in `API.md`.
No wider production trust or security posture can be inferred from this
directory's design documentation or stub-based validation.

**TODO:** add route-level security/integration tests and verify request-ID
handling and disconnect behavior before claiming a wider
production trust boundary.
