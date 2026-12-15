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

# LLM Streaming Documentation and Source Audit

Provenance: level1 module documentation; SOT domain `module-behavior`.
Canonical sources: `include/llm/streaming_handler.h`,
`src/llm/streaming_handler.cpp`, `src/llm/embedded_llm.cpp`,
`src/server/llm_api_handler.cpp`. Root release posture remains governed by
[`../../ROADMAP.md`](../../ROADMAP.md).

## Scope and method

`src/llm_streaming/` contains only `.gitkeep` and Markdown; it is not a runtime
module. This audit compares the module documents with the runtime files that
own streaming behavior. It is a documentation/source inspection, not a security
certification or maintainer sign-off.

## Verified source surfaces

| Surface | Verified behavior |
|---|---|
| `StreamingHandler` (`include/llm/streaming_handler.h`, `src/llm/streaming_handler.cpp`) | Static helpers: `formatSseEvent` (JSON `id`/`token`/`index`/`done` in a `data:` frame), `formatDoneEvent` (fixed `data: [DONE]`), `formatChunkedData` (hex length + CRLF framing), `makeStreamCallback` (throws `std::invalid_argument` on empty sink; relaxed atomic index) |
| `EmbeddedLLM::generateStreamingSSE` (`src/llm/embedded_llm.cpp`) | Rejects an empty callback; formats tokens with `LlamaWrapper::formatStreamTokenAsSSE`; does not use `StreamingHandler` |
| `GET /api/v1/llm/stream` (`src/server/llm_api_handler.cpp`, `handleStreamInference`) | Accumulates SSE text in a `std::string`, bounded by `kMaxBufferedStreamBytes` (1 MiB); `max_tokens` 1..4096; failure/overflow returns HTTP 502; response is `text/event-stream` `string_body` |
| `POST /api/v1/llm/aql/explain/stream` (`handleStreamExplainAql`) | Same buffered/bounded contract |
| `POST /v1/chat/completions` with `stream: true` | Adapter-built chunks buffered under the same 1 MiB bound; returned as a complete body |

## Audit findings

| Finding | Evidence | Disposition |
|---|---|---|
| Directory is documentation-only; the helper and routes live outside it | Directory listing; source paths above | Docs state this explicitly; see [`README.md`](README.md) |
| All streaming routes buffer the full response; no incremental network delivery | `sse_body` accumulation then `string_body` response | Recorded as gap `LLMS-GAP-01` |
| `StreamingHandler` is not on the GET route's call path | Route calls `generateStreamingSSE`, which uses `LlamaWrapper` | Recorded as gap `LLMS-GAP-02` |
| No cancellation, disconnect propagation, backpressure, or streaming latency metrics found | No such code in the sources above | Recorded as gaps `LLMS-GAP-03`, `LLMS-GAP-06` |
| Module stress/soak/benchmark use in-process stubs | `tests/llm_streaming/`, `tests/integration/test_llm_streaming_soak.cpp`, `benchmarks/llm_streaming/` | Not accepted as runtime or performance evidence |
| Authenticated successful GET delivery has no test | `tests/llm/test_llm_aql_explain_stream_api.cpp` covers unauthenticated/missing-prompt only | Recorded as gap `LLMS-GAP-04` |

## Validation results

- 2026-12-15: the module-local governance inventory was rechecked. The seven
  required files `AUDIT.md`, `CHANGELOG.md`, `FUTURE_ENHANCEMENTS.md`,
  `MODULE_GAPS.md`, `PERFORMANCE_EXPECTATIONS.md`,
  `PRODUCTION_REQUIREMENTS.md`, and `SECURITY.md` are present. The stale
  compliance-table state must therefore be regenerated rather than treated as
  current evidence.
- 2026-12-07: documentation was reviewed against the four runtime files above;
  no existing claim in `README.md`, `ARCHITECTURE.md`, `ROADMAP.md`,
  `SECURITY.md`, or `PRODUCTION_REQUIREMENTS.md` was found to contradict them.
- `python scripts/check_module_direct_doxygen.py --module llm_streaming` could
  not run to completion in this checkout: no module Doxygen XML exists under
  `build/module-doxygen`. This is a missing-artifact result, not a pass.
  Because the directory contains no C++ sources, a module-local Doxygen gate is
  of limited meaning; the helper's Doxygen coverage belongs to the `llm` module.
  A local regeneration attempt also could not run because `doxygen` is not
  installed in the checkout environment.
- `ctest --preset windows-release -R 'llm_streaming' --output-on-failure`
  completed without discovering tests because no configured Windows build is
  present in this Linux checkout. This is not a passing CTest run.
- The dedicated benchmark was not run for this documentation update.

## Handoff

A maintainer must approve closure. Open items are tracked in
[`MODULE_GAPS.md`](MODULE_GAPS.md) and [`ROADMAP.md`](ROADMAP.md).

> Exact model backend not verifiable from final document text alone.
