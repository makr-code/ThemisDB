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

# LLM Streaming Documentation Module

## Current status

`src/llm_streaming/` is a documentation-only directory (plus `.gitkeep`), not
a runtime source module. The source-backed helper is declared in
`include/llm/streaming_handler.h` and implemented in
`src/llm/streaming_handler.cpp`. It formats SSE event strings and HTTP chunk
framing and adapts a token callback to a caller-provided string sink.

An HTTP/SSE path is implemented separately from this helper:
`GET /api/v1/llm/stream` in `src/server/llm_api_handler.cpp` calls
`EmbeddedLLM::generateStreamingSSE`, which formats inference callback values
with `LlamaWrapper::formatStreamTokenAsSSE`. The handler appends events to a
`std::string` and returns an HTTP `string_body` response after generation
finishes. This is SSE-formatted output, not incremental network delivery.
`StreamingHandler` is not used by that route.

The route reads `prompt`, `request_id`, and `max_tokens` from the query string.
`max_tokens` defaults to 512; malformed, duplicate, or out-of-range values are
rejected instead of silently using the default. The complete SSE body is
bounded at 1 MiB. Provider failure or output overflow discards buffered partial
output and returns HTTP 502 JSON; no automatic retry is attempted and no
`retry:` reconnect directive is advertised. The OpenAI-compatible route applies
the same buffered-output bound and publishes terminal success framing only
after a successful provider response. The AQL explain streaming route uses the
same bounded/fail-safe terminal contract.

These routes still have no incremental delivery, cancellation/disconnect
propagation, network backpressure controller, or streaming latency metrics. The
module tests, soak, and benchmark remain local stub scenarios unless explicitly
linked to the route or helper implementation.

The OpenAI-compatible `POST /v1/chat/completions` path also supports
`"stream": true`. It installs an inference callback that appends adapter-built
SSE chunks to a string, then returns the complete `string_body` response with a
final chunk and `[DONE]`. It likewise does not flush chunks incrementally.

## Installation and build

This directory is read for architecture, source ownership, and validation
context; it has no independently buildable `llm_streaming` library or server.
For a source-backed integration, start at `include/llm/streaming_handler.h`
and `src/llm/streaming_handler.cpp`, then inspect the server-owned route in
`src/server/llm_api_handler.cpp`. Build and test the owning `llm`/`server`
targets with the repository's selected CMake preset.

## Usage

Use the module pages to choose the correct contract and evidence boundary.
Do not link the stub stress, soak, or benchmark fixtures into production code,
and do not infer incremental network delivery from SSE-formatted output.

## Evidence paths

| Path | Verified role |
|---|---|
| `include/llm/streaming_handler.h` | Public `themis::llm::StreamingHandler` declarations |
| `src/llm/streaming_handler.cpp` | String formatting and callback adapter implementation |
| `src/llm/embedded_llm.cpp` | Inference callback and SSE event formatting |
| `src/server/llm_api_handler.cpp` | Buffered HTTP/SSE route and response construction |
| `tests/llm/test_streaming_handler.cpp` | Direct helper unit tests (not runtime integration) |
| `tests/llm/test_llm_aql_explain_stream_api.cpp` | Route/auth smoke checks; no successful authenticated generation/delivery test |
| `tests/llm_streaming/test_llm_streaming_highcardinality_stress.cpp` | In-process stub stress tests |
| `tests/integration/test_llm_streaming_soak.cpp` | In-process stub soak tests |
| `benchmarks/llm_streaming/bench_llm_streaming_dedicated_gates.cpp` | In-process stub benchmark |

The required governance inventory is present in this directory:
`AUDIT.md`, `CHANGELOG.md`, `FUTURE_ENHANCEMENTS.md`, `MODULE_GAPS.md`,
`PERFORMANCE_EXPECTATIONS.md`, `PRODUCTION_REQUIREMENTS.md`, and `SECURITY.md`.
The inventory closes the documentation-presence gap only; it does not close
runtime, transport, performance, security, or release evidence gates.

The direct unit test covers helper behavior, not a server/transport path. The
route smoke test checks unauthorized/missing-prompt requests but does not
exercise successful authenticated generation or event delivery. The
stress/soak/benchmark files do not call `StreamingHandler`; their outcomes are
not runtime integration or performance evidence. Focused `EmbeddedLLM` tests
verify that a `success=false` provider result throws and that already-emitted
deltas are not repeated, while OpenAI handler tests cover success, provider
failure, and the 1 MiB buffered-output gate.

## Build and validation references

CMake registers the helper unit test (when `THEMIS_ENABLE_LLM` is enabled) as
target `test_llm_streaming_handler` and CTest name
`LlmStreamingHandlerFocusedTests`. It registers the module focused stub test as target
`module_llm_streaming_test_llm_streaming_highcardinality_stress_focused`
(CTest name
`test_llm_streaming_highcardinality_stress_LLMStreamingFocusedTests`). The
integration soak is registered as `test_llm_streaming_soak`; its CTest
environment sets `THEMIS_SOAK_DURATION_MS=5000` and a 120-second timeout,
while the test implementation defaults to 60,000 ms if unset. Stress and soak
are stub-based, distinct from the direct helper unit test. The benchmark
target is `bench_llm_streaming_dedicated_gates` and is conditional on benchmark
builds. The module test CMake globs `test_*.cpp` and registers with
`themis_register_module_focused_test`, stress tier, and a 300-second timeout;
its target links test libraries and `Threads::Threads`, not the `llm`
implementation. The benchmark CMake is opt-in via `THEMIS_BUILD_BENCHMARKS`,
globs `bench_*.cpp`, and calls `themis_add_standard_benchmark`; benchmark source
labels are not enforced thresholds or gates. The helper is included in the LLM source list in
`cmake/ModularBuild.cmake`. See the corresponding CMake files for the
repository's normal build procedure. On 2026-12-07,
`ctest --preset windows-release -R 'llm_streaming' --output-on-failure`
completed without discovering tests in this Linux checkout; it is not a
passing configured test run. The dedicated benchmark was not run.

## Reading next

- `API.md` — helper signatures and exact behavior
- `ARCHITECTURE.md` — implementation boundary and design topics
- `ROADMAP.md` — planned work and current limitations
- `PRODUCTION_REQUIREMENTS.md` — proposed acceptance evidence
- `AUDIT.md`, `MODULE_GAPS.md`, `PERFORMANCE_EXPECTATIONS.md`, `CHANGELOG.md` —
  source audit, tracked gaps, measurement status, and change record

**Remaining release gate:** add transport-level tests and establish whether true
incremental network delivery and client-disconnect cancellation are required.
The current handler deliberately buffers a bounded complete response.
