---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> **Build:** `cmake --preset release && cmake --build build/release`

# Toolbox Module Headers

Public API for the ThemisDB `toolbox` module (`themis::toolbox` namespace).

## Module Purpose

`toolbox` provides reusable ingestion-facing primitives and bridge components for:

- extraction/enrichment orchestration (`IngestionToolbox`, `ToolboxBuilder`)
- content + enrichment integration (`ContentToolboxBridge`)
- global process wiring (`ToolboxRegistry` + free functions)
- text-processing helpers (chunking, normalization, language/quality signals, fingerprinting)
- MIME-routed and streaming extraction entry points

## Header Surface (Public API)

| Header | Main API | Purpose |
|---|---|---|
| `ingestion_toolbox.h` | `IngestionToolbox` | Thread-safe extraction facade (`extractEntities`, `extractEntitySet`, metrics export). |
| `toolbox_builder.h` | `ToolboxBuilder`, `BuiltToolbox` | Fluent configuration of workflows/backends/sinks and optional auto-wired AQL/RAG bridges. |
| `content_toolbox_bridge.h` | `ContentToolboxBridge` | Unified ingest path combining `ContentManager` storage/security with toolbox enrichment. |
| `toolbox_registry.h` | `ToolboxRegistry`, `initializeToolbox`, `globalToolbox`, `extractEntities`, `extractEntitySet`, `getMetricsText` | Controlled process-global toolbox access. |
| `text_chunker.h` | `TextChunker`, `chunkText` | Token-based chunking facade over `rag::DocumentSplitter`. |
| `text_normalizer.h` | `TextNormalizer`, `normalizeText` | Unicode/umlaut normalization helper facade. |
| `content_fingerprinter.h` | `ContentFingerprinter`, `ContentFingerprint`, `fingerprint` | SHA-256 fingerprint helper; does not perform deduplication itself. |
| `text_quality_scorer.h` | `TextQualityScorer`, `TextQualityScore`, `scoreText` | Heuristic text-quality signals; callers decide whether to use them as a gate. |
| `language_detector.h` | `ILanguageDetector`, `DefaultLanguageDetector`, `detectLanguage` | ISO-639-1 language detection interface + default stopword heuristic. |
| `toolbox_api_contract.h` | `ToolboxError`, `Fingerprint` | Compatibility identifiers plus the documented v2/v3 failure and evidence boundary. Concrete public headers remain authoritative. |
| `toolbox_composite.h` | `ToolboxComposite`, `ToolboxCompositeBuilder` | MIME-prefix routing across multiple `IngestionToolbox` instances. |
| `toolbox_streaming.h` | `extractEntitiesStream` | Callback-based, chunk-wise streaming extraction API. |

## Configuration Options (Public API)

Primary public configuration knobs:

| API | Key Options |
|---|---|
| `ToolboxBuilder` | `withWorkflowProfile`, `withWorkflowEngine`, `withTextBackend`, `withGraphWriter`, `withVectorWriter`, `withFormatExtractor`, `withFormatExtractorFactory`, `withTensorDecompositionBackend`, `withTensorCoreSink` |
| `TextChunker` | `DocumentSplitterConfig`: `chunk_size`, `overlap`, `strategy` |
| `DefaultLanguageDetector` | constructor threshold `min_ratio` (stopword confidence floor) |
| `extractEntitiesStream` | callback contract + per-call MIME/filename hints |

## Runtime Behavior, Failure Cases, Limits

- `IngestionToolbox::extractEntities*` wrappers return empty outputs for empty text and legacy workflow failures; `extractEntitySetResult()` preserves the workflow error for callers that need explicit failure semantics.
- `ToolboxBuilder::build()` / `buildWithBridges()` are single-use per builder instance (`std::logic_error` on repeated build calls).
- Explicitly configured invalid workflow profiles or duplicate format steps abort `build()`; builder callers must treat construction as a validation boundary.
- `ContentToolboxBridge` constructor is fail-fast (`std::invalid_argument`) for null required dependencies.
- `ContentToolboxBridge` exposes independent extraction, graph, and vector states. Missing extracted text or a failed optional sink is observable through `degraded` and per-stage state even when legacy `ok` remains true.
- `ToolboxRegistry::instance()` and global free functions throw `std::logic_error` until initialization has happened.
- `ToolboxComposite` route matching is prefix-based in insertion order; if no route and no fallback exist, extraction returns empty output.
- `DefaultLanguageDetector` currently targets English/German stopword heuristics and may return `"und"` for short or mixed text.

## Usage Snippets

```cpp
#include "toolbox/toolbox_builder.h"
#include "toolbox/toolbox_registry.h"

auto built = themis::toolbox::ToolboxBuilder()
    .withWorkflowProfile("/etc/themis/workflows/default.yaml")
    .withTextBackend(llm_backend)
    .withGraphWriter(graph_sink)
    .buildWithBridges();

themis::toolbox::initializeToolbox(built.toolbox);
auto entities = themis::toolbox::extractEntities("Hello world", "text/plain", "sample.txt");
```

```cpp
#include "toolbox/toolbox_streaming.h"

themis::toolbox::extractEntitiesStream(
    "Long text ...",
    "text/plain",
    "doc.txt",
    [](const themis::ingestion::BaseEntity& entity) {
        // consume partial results
    });
```

## Troubleshooting

| Symptom | Likely Cause | Recommended Check |
|---|---|---|
| `ToolboxRegistry::instance` throws | Global toolbox not initialized | Ensure `initializeToolbox(...)` is called during bootstrap before consumers run |
| Builder throws `build() called more than once` | Reusing a consumed builder | Create a fresh `ToolboxBuilder` per build cycle |
| `ContentToolboxBridge` returns `ok=true, degraded=true` | Content was stored/reused but enrichment or an optional sink was incomplete | Inspect `error`, `extraction`, `graph_write`, and `vector_write`; reconcile persisted IDs before retry |
| `extractEntitiesStream` emits no callbacks | Empty input text or callback not set | Validate non-empty source text and callback wiring |
| Language detection returns `"und"` | Input too short, mixed, or outside EN/DE heuristics | Provide longer plain-language text or custom `ILanguageDetector` implementation |

## Related Documentation

- [Implementation Overview (`src/toolbox/README.md`)](../../src/toolbox/README.md)
- [Architecture (`src/toolbox/ARCHITECTURE.md`)](../../src/toolbox/ARCHITECTURE.md)
- [Roadmap (`src/toolbox/ROADMAP.md`)](../../src/toolbox/ROADMAP.md)
- [Future Enhancements (`src/toolbox/FUTURE_ENHANCEMENTS.md`)](../../src/toolbox/FUTURE_ENHANCEMENTS.md)
- [Security Notes (`src/toolbox/SECURITY.md`)](../../src/toolbox/SECURITY.md)
- [Secondary Docs EN (`docs/en/toolbox/index.md`)](../../docs/en/toolbox/index.md)
- [Secondary Docs DE (`docs/de/toolbox/index.md`)](../../docs/de/toolbox/index.md)

## Implementation

See `../../src/toolbox/` for the implementation code and module-internal architecture notes.

## Installation

This module is included as part of ThemisDB. Add the module headers to your include path:

```cmake
target_include_directories(your_target PRIVATE ${THEMISDB_INCLUDE_DIR})
```

> Exact model backend not verifiable from final document text alone.
