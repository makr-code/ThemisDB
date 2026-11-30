---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Toolbox module architecture

**Scope:** Source-backed overview of `src/toolbox` implementation paths. Public declarations in [`include/toolbox/README.md`](../../include/toolbox/README.md) and their header comments remain the contract.

## Main paths

1. **Workflow orchestration:** `IngestionToolbox` builds an `ExtractionContext` and invokes the configured `ingestion::WorkflowEngine`. `extractEntities()` returns nodes; `extractEntitySet()` returns nodes, edges, and chunks. Empty results can represent empty input, no match, or a failure; consult the applicable metrics/logs and workflow configuration.
2. **Construction and bridges:** `ToolboxBuilder` configures the engine, profiles, text backend, format extractors, tensor adapters, and optional writers. `buildWithBridges()` may construct AQL/RAG bridge objects depending on configured sinks. `ContentToolboxBridge` sends raw bytes through `ContentManager`, retrieves assembled text, then optionally enriches and writes graph/vector results. A sink write can fail while the overall bridge result remains successful.
3. **Process-global access and routing:** `ToolboxRegistry` stores an `IngestionToolbox` instance. It is not a tool-function registry: access before initialization throws, and reinitialization replaces the instance. `ToolboxComposite` routes by MIME-prefix in insertion order, followed by its optional fallback.
4. **Text helpers:** `TextChunker` delegates to `rag::DocumentSplitter`; the normalizer, quality scorer, language detector, and fingerprinter provide their respective helper contracts. Fingerprinting is SHA-256 over non-empty input bytes.
5. **Streaming:** `extractEntitiesStream` is a free function. It chunks text and calls the supplied callback for each extracted entity; it is not a `ToolboxStreaming` class or mode.

## Dependencies and limits

- Toolbox orchestration depends on ingestion interfaces and workflow configuration. Header comments document the intended direction (toolbox uses ingestion); current evidence is comments/review, not an automated build check preventing reverse dependencies.
- `DefaultLanguageDetector` uses English/German stopword ratios; it is a heuristic, not general language identification.
- Bridge result records do not prove durable persistence to every optional writer.
- The module exports object-level metric text; it does not create an HTTP metrics endpoint. The host service owns endpoint exposure and scrape configuration.

## Provider / consumer boundary

- **Provides:** [`IngestionToolbox`](../../include/toolbox/ingestion_toolbox.h) exposes entity and entity-set extraction, and [`toolbox_streaming.cpp`](toolbox_streaming.cpp) invokes a caller callback synchronously. [`AQLIngestionBridge`](../aql/aql_ingestion_bridge.cpp) and [`RAGIngestionBridge`](../rag/rag_ingestion_bridge.cpp) consume an injected toolbox; [`toolbox_builder.cpp`](toolbox_builder.cpp) constructs bridges conditionally. Construction is not proof of route publication. [`main_server.cpp`](../main_server.cpp) initializes the global toolbox in the configured `tensor_index` branch, not unconditionally.
- **Consumes:** `IngestionToolbox` shares its workflow engine and text backend; the content bridge shares `ContentManager` and optional graph/vector writers. `createDefault()` registers NER/LLM steps using the then-current null backend. The shown `setTextBackend()` replaces the member but does not update those registered steps despite the header's propagation claim. `stepRegistry()` returns an engine-owned reference; concurrent engine replacement and use of that reference lack an established lifetime contract. Content bridge and builder sources have `THEMIS_ENABLE_CONTENT` gates in the [modular build](../../cmake/ModularBuild.cmake).
- **Contract:** global registry access returns a shared instance, but replacement/reset is process-wide, not tenant isolation. Caller/host must authorize input, collection and sinks; a `user_context` string alone is not verified identity. Empty extraction can mean failure or no matches; bridge success can coexist with a failed optional writer and `sinks_written` means at least one successful write, not all. Streaming materializes chunks and uses synchronous callbacks without a cancellation/backpressure contract. Keep callbacks, referenced instances and dependencies alive during calls; independent writer durability is not guaranteed.
- **Target (proposed):** preserve composable typed dependencies and resolve backend propagation and engine/registry lifetime with real-step and concurrent tests in the [roadmap](ROADMAP.md#planned-features). [Toolbox tests](../../tests/toolbox/CMakeLists.txt) include fixtures and stress simulations; registration alone is not a run or performance evidence.

## Source references

- Public header map: [`../../include/toolbox/ARCHITECTURE.md`](../../include/toolbox/ARCHITECTURE.md).
- Implementation files: `ingestion_toolbox.cpp`, `toolbox_builder.cpp`, `content_toolbox_bridge.cpp`, `toolbox_registry.cpp`, `toolbox_composite.cpp`, `toolbox_streaming.cpp`, and the helper `.cpp` files in this directory.
- Tests and benchmarks: [`../../tests/toolbox/README.md`](../../tests/toolbox/README.md), [`../../benchmarks/toolbox/README.md`](../../benchmarks/toolbox/README.md).

> Exact model backend not verifiable from final document text alone.
