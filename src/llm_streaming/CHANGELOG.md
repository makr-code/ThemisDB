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

# LLM Streaming Changelog

Provenance: level1 module documentation; SOT domain `module-behavior`
(milestone `DOC-WEEKLY-2026-49`). Only changes supported by repository
evidence are recorded. The root [`CHANGELOG.md`](../../CHANGELOG.md) remains the
project release record; this directory has no runtime code of its own.

## [Unreleased]

### Added

- [`AUDIT.md`](AUDIT.md), [`MODULE_GAPS.md`](MODULE_GAPS.md), and
  [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) to complete the
  module documentation set required by
  `.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md`.

### Changed

- Reconciled the governance inventory and module README/architecture/roadmap
  with the buffered, fail-safe GET, AQL-explain, and OpenAI streaming behavior.
- Archived the stale `docs/de/llm_streaming` and
  `docs/en/llm_streaming` landing/inventory pages by removing the unreferenced
  claims from active documentation.
- Cross-linked the governance documents from `FUTURE_ENHANCEMENTS.md`.
- Documentation-only; no C++ or test changes. Runtime ownership remains in
  `include/llm/streaming_handler.h`, `src/llm/streaming_handler.cpp`,
  `src/llm/embedded_llm.cpp`, and `src/server/llm_api_handler.cpp`.

### Documented current behavior (already in source)

- Streaming routes buffer at most 1 MiB and return a complete `string_body`;
  provider failure or overflow returns HTTP 502 without partial output.
- `GET /api/v1/llm/stream` accepts `max_tokens` 1..4096 and emits no `retry:`
  directive.

### Verification

- See [`AUDIT.md`](AUDIT.md). The requested CTest command found no configured
  tests, the direct Doxygen check lacked an XML artifact, and the benchmark was
  not run.

> Exact model backend not verifiable from final document text alone.
