---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# LLM Streaming — Architecture and Design Boundary

## Provider / consumer boundary

- **Provides:** this directory has no runtime provider or consumer contract.
  The separately owned [`StreamingHandler`](../../include/llm/streaming_handler.h)
  provides formatting and a sink callback adapter, directly exercised by
  [helper tests](../../tests/llm/test_streaming_handler.cpp).
- **Consumes:** the helper captures the caller's sink and request ID; no
  production caller of that helper is established here. The
  [server handler](../server/llm_api_handler.cpp) independently consumes
  `EmbeddedLLM` and returns buffered SSE-shaped responses. The modular
  [build](../../cmake/ModularBuild.cmake) gates the server LLM handler on
  `THEMIS_ENABLE_LLM`; [stress fixtures](../../tests/llm_streaming/CMakeLists.txt)
  model local stubs rather than this route.
- **Contract:** callback copies share an atomic index, not serialized sink
  execution; the captured sink must remain safe for its own lifetime and
  concurrency. A missing sink throws and sink exceptions propagate from the
  helper. The bare GET path reaches the handler's JWT gate; a target with a
  query does not match that route in `handleRequest()`. OpenAI routes bypass
  that JWT gate and check API-key policy only when a `PolicyEngine` is set.
  Neither formatting nor model/plugin artifact admission supplies caller
  authorization or native execution isolation.
  Delivery, disconnect and resource bounds are not established by stub tests.
- **Target:** keep transport in the server and inference in `llm`; decide and
  test buffering versus incremental delivery, cancellation and ownership in the
  existing [roadmap](ROADMAP.md), using real-route measurements alongside
  explicitly labelled fixtures.

## Current source reality

`src/llm_streaming/` is documentation-only apart from `.gitkeep`. The
source-backed helper is `themis::llm::StreamingHandler` in
`include/llm/streaming_handler.h` and `src/llm/streaming_handler.cpp`; it
formats SSE event strings and HTTP chunk-framing strings and adapts a token
callback to a caller-provided sink. Separately, an HTTP/SSE inference route is
implemented in `src/server/llm_api_handler.cpp`. It calls
`EmbeddedLLM::generateStreamingSSE`, formats callback values through
`LlamaWrapper::formatStreamTokenAsSSE`, accumulates the events in a string, and
returns a `http::string_body` response after generation. However,
`handleRequest()` compares the full request target to the bare route before
dispatch; a query-bearing target does not match, while the stream handler
requires a `prompt` query parameter. No upstream target rewriting has been
established. The handler does not use `StreamingHandler` and does not send each
event to the network as it is generated.

The OpenAI-compatible `POST /v1/chat/completions` handler has a separate
streaming mode (`stream: true`). It installs a callback on the parsed inference
request, converts callback values into OpenAI-compatible SSE chunks, appends
the final chunk and `[DONE]`, and returns a complete `string_body` response.
This path also buffers rather than incrementally writing to the connection.

`AsyncInferenceEngine` exposes cancellation/deadline behavior for its own
requests, but neither HTTP streaming handler submits through that engine. Those
controls therefore do not establish cancellation or timeout behavior for these
routes.

`tests/llm/test_streaming_handler.cpp` directly tests the formatting helper and
callback adapter. Separately, the stress/soak files in
`tests/llm_streaming/` and `tests/integration/test_llm_streaming_soak.cpp`,
plus the benchmark in `benchmarks/llm_streaming/`, use local stubs; those
fixtures do not call the helper or a network/model backend.
`tests/llm/test_llm_aql_explain_stream_api.cpp` checks unauthenticated route
handling but not successful authenticated generation or event delivery.
`tests/llm/test_openai_compat_adapter.cpp` additionally checks parsed formatter
payloads, policy/lifecycle logs and HTTP 429 admission behavior, not successful
provider-to-consumer SSE reconstruction.

## Concrete helper and runtime flows

```text
caller token
    -> StreamingHandler::makeStreamCallback
    -> formatSseEvent(token, request_id, generated_index, false)
    -> caller-provided sink
```

The HTTP handler's intended flow (query-bearing requests do not reach it via
the current direct `handleRequest()` dispatch) is:

```text
GET /api/v1/llm/stream
    -> LLMApiHandler::handleStreamInference
    -> EmbeddedLLM::generateStreamingSSE
    -> EmbeddedLLM::generateStreaming / generateFull
    -> inference backend stream_callback
    -> SSE formatter -> in-memory response string
    -> HTTP string_body response (after generation completes)
```

With a loaded Llama backend, token callbacks can occur during generation. The
server handler nevertheless buffers their SSE events until the complete
`string_body` response is returned. The non-LLM stub implementation is not
token-by-token: it generates once and emits a terminal callback event.

The helper's atomic counter allocates increasing indices across copies of that
callback. It does not serialize sink calls, so concurrent calls are not proven
to arrive in index order. `formatSseEvent` can also be called directly with a
caller-provided index and `done` flag. `formatDoneEvent` and
`formatChunkedData` are independent formatting helpers; no orchestration
between them is implemented here.

## Source-traced event contracts (2026-11-30)

This bounded review follows three flows, not a new streaming runtime.
References below are repository line ranges at review time. C++ semantic tools
were not exposed; evidence is from bounded source reads/searches, not execution.
Source level: **level1**; SOT: **module-behavior / api-contract**, with
**build-test** ownership evidence. Sync milestone: `DOC-WEEKLY-2026-49`.

### 1. Typed callback -> helper -> caller sink

[`streaming_handler.cpp:31–138`](../llm/streaming_handler.cpp#L31-L138)
escapes JSON control bytes and emits
`data: {"id":...,"token":...,"index":...,"done":false}`. The `id` is
inside JSON, **not** an SSE `id:` field; the callback assigns indices from zero
but supplies neither status, usage nor a terminal event. It does not interpret
delta versus cumulative text. `formatDoneEvent()` independently emits `[DONE]`.
Non-control bytes pass through unchanged, so valid UTF-8 is not established by
escaping alone. A sink exception escapes after consuming an index; copies can
interleave sink execution. Capturing a sink by value retains the function,
not any objects it borrows. No production helper caller was established.
These refine the existing callback task:
[STREAM-FUNC-03](ROADMAP.md#stream-func-03--utf-8-and-parseable-event-payloads)
and [STREAM-FUNC-04](ROADMAP.md#stream-func-04--sink-failure-callback-lifetime-and-bounded-accumulation).

### 2. Intended GET -> EmbeddedLLM -> token formatter -> complete body

Dispatch/query mismatch above remains a prerequisite, not a second new issue.
In the handler body,
[`llm_api_handler.cpp:921–963`](../server/llm_api_handler.cpp#L921-L963)
adds `retry: 3000`, collects token events, then adds `event: done` on a
nonthrowing return; thrown standard exceptions instead append `event: error`
and still return HTTP 200. Already accumulated events survive that catch.
However,
[`embedded_llm.cpp:301–324,360–438`](../llm/embedded_llm.cpp#L301-L438)
reduces `InferenceResponse` to `.text`: safety/no-backend failures and caught
provider exceptions can return `success=false` without throwing. The GET
consumer then reports done, losing the failure status.

Native regular callbacks contain individual detokenized pieces, not cumulative
text ([`llama_wrapper.cpp:3339–3393`](../llm/llama_wrapper.cpp#L3339-L3393)).
The EmbeddedLLM bridge passes the callback into `generate_full_fn_`, then
callbacks with the whole nonempty response again; a bridge that already emitted
`"A"`, `"B"` and returns `"AB"` yields `"ABAB"` to a concatenating consumer.
[`formatStreamTokenAsSSE:2700–2712`](../llm/llama_wrapper.cpp#L2700-L2712)
uses JSON `dump()` for `type:"token"`, `token` and optional `request_id`,
without index, finish reason, usage or terminal status. In contrast,
[`embedded_llm_stub.cpp:254–277`](../llm/embedded_llm_stub.cpp#L254-L277)
generates once and emits only `event: done` with empty text and an unescaped
request ID; the GET handler would append another done. This is a build-specific
observation, not an approved fallback contract.
See [STREAM-FUNC-01](ROADMAP.md#stream-func-01--truthful-provider-outcome-and-terminal-contract)
and [STREAM-FUNC-02](ROADMAP.md#stream-func-02--exactly-once-text-and-correlated-completion-fields).

### 3. OpenAI POST -> plugin manager -> callback chunks -> complete body

[`llm_api_handler.cpp:2421–2489`](../server/llm_api_handler.cpp#L2421-L2489)
captures body/IDs by reference and installs a callback. The
[`plugin manager:392–418`](../llm/llm_plugin_manager.cpp#L392-L418)
validates inputs/admission and calls the selected plugin directly. The handler
discards its returned `InferenceResponse`, so a returned failure (including
partial text) still becomes HTTP 200, a final `"stop"` chunk and `[DONE]`.
Admission exceptions return 429; other exceptions return JSON 500 and discard
the buffered partial SSE. Buffered callbacks are not delivered partial output.

[`openai_compat_adapter.cpp:285–355`](../llm/openai_compat_adapter.cpp#L285-L355)
keeps completion ID, requested model and timestamp stable; `choices[0].index`
is a **choice** index, not a sequence number. Each input string becomes
`delta.content` with null finish reason. Finalization hardcodes `"stop"`;
usage and effective provider model are not taken from the result.
[`LlamaCppPlugin::generate:298–439`](../llama_cpp/llama_cpp_plugin.cpp#L298-L439)
returns failures for unloaded/deadline/cancelled requests, overwrites native
return status to success, and re-emits full bridge text after any bridge
callbacks. Its bridge callback retry can repeat an event if a sink accepted
data before throwing; native wrapper callbacks instead catch standard
exceptions and continue. Native regular null-logit/decode breaks also reach
`success=true` (wrapper range above); upstream outcome work belongs with
[`llm/INF-C2`](../llm/ROADMAP.md#inference-chain-contract-reconciliation),
not a parallel transport-core audit.

Single-token detokenization uses a fixed 256-byte buffer and drops nonpositive
or >=256 lengths
([`llama_wrapper.cpp:2458–2489`](../llm/llama_wrapper.cpp#L2458-L2489)).
It does not join incomplete UTF-8 byte sequences across callbacks. A split
multibyte character can therefore fail strict JSON serialization; the native
callback catch can log and skip that fragment while generation succeeds.
These are source-derived error cases, not a model-backed reproduction.

### Ownership, failure and direct-composition target

- **Host gap:** the inspected
  [`HttpServer` block:6107–6142,7117–7133](../server/http_server.cpp#L6107-L7133)
  implements other `/api/v1/llm/` operations directly. No construction or
  delegation to `LLMApiHandler`, or publication of these two streaming paths,
  was established in the inspected `src`/`include` C++ sources. Direct handler
  dispatch and source inclusion do not prove a deployed route.
- **Build:** [`ModularBuild.cmake:1335–1337,1557,1673–1706`](../../cmake/ModularBuild.cmake#L1673-L1706)
  lists the helper, gates the server handler on `THEMIS_ENABLE_LLM`, and removes
  real EmbeddedLLM in modular LLM builds in favor of the API stub source set.
  Active link selection/native model execution was not validated.
- **Tests:** [`tests/CMakeLists.txt:15058–15091`](../../tests/CMakeLists.txt#L15058-L15091)
  registers `LlmStreamingHandlerFocusedTests` and
  `LlmOpenAICompatAdapterFocusedTests` under `THEMIS_ENABLE_LLM`.
  [`OpenAI tests:867–958`](../../tests/llm/test_openai_compat_adapter.cpp#L867-L958)
  accept complete-or-failed lifecycle logs and separately test 429 saturation;
  they do not parse successful route output from a real provider. Stub
  stress/soak/benchmark coverage below remains separate.
- **Target, not implemented:** server owns response/terminal decisions and any
  byte budget; llm owns provider delta/outcome and callback lifetime. Compose
  the existing typed callback, provider result and protocol-specific formatter
  directly; reuse compatible helper primitives, not incompatible schemas.
  Specify synchronous completion/no callbacks after return (or explicit owned
  drain), serialize the actual consumer if required, and propagate sink failure
  without blind replay. Do not introduce an llm_streaming implementation,
  universal result/facade/locator, or a second inference scheduler.
  Reentrant bridge callbacks currently execute under EmbeddedLLM's
  `callback_mutex_`; calls back into lock-taking APIs can deadlock. Stack body
  captures require callback quiescence, not just an atomic index.
  `reserve(64 * 1024)` is capacity preparation, not a response limit; token
  limits do not bound arbitrary bridge event count/bytes. Only demonstrated
  accumulation motivates a server byte budget; no invented queue/SLO is implied.
  [STREAM-FUNC-01–04](ROADMAP.md#bounded-functional-contract-packets) refine
  the existing correctness/callback work; no readiness gate is closed.

## Design topics, not implemented guarantees

The HTTP route has no verified per-stream cancellation or disconnect
propagation, backpressure, retry, or stream registry. Its `max_tokens` query
parameter defaults to 512 and accepts values through 4096; no dedicated
streaming configuration keys or streaming metrics were found. The broader
helper lifecycle, concurrent sink ordering, and operator recovery remain
unestablished. Do not treat the state names or failure-handling guidance
elsewhere in this directory as delivered behavior.

## Validation boundary

- `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp` models
  session counters, a bounded queue, and sequence checking with in-process
  stubs. Its module CMake target links test libraries and Threads, not the `llm`
  implementation.
- `tests/integration/test_llm_streaming_soak.cpp` also uses in-process stubs;
  its implementation default is 60,000 ms, while CTest sets
  `THEMIS_SOAK_DURATION_MS=5000` for this target.
- `benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp` measures
  stub operations. Values/labels in that file are not executable gates or
  evidence that runtime performance targets have passed.

These are scaffolding/evidence for the modeled operations, not production
streaming or transport validation.

## Source references

- `include/llm/streaming_handler.h`
- `src/llm/streaming_handler.cpp`
- `include/llm/embedded_llm.h`
- `src/llm/embedded_llm.cpp`
- `src/server/llm_api_handler.cpp`
- `src/llm/embedded_llm_stub.cpp`
- `tests/llm/test_llm_aql_explain_stream_api.cpp`
- `cmake/ModularBuild.cmake`
- `tests/llm/test_streaming_handler.cpp`
- `tests/llm/test_llm_aql_explain_stream_api.cpp`
- `tests/llm_streaming/CMakeLists.txt`
- `tests/CMakeLists.txt`
- `tests/integration/CMakeLists.txt`
- `benchmarks/llm_streaming/CMakeLists.txt`

**Open work:** execute [STREAM-FUNC-01–04](ROADMAP.md#bounded-functional-contract-packets)
against parsed actual-consumer output before the existing transport decision.
Incremental writes/disconnect cancellation remain separate owner-approved work.
