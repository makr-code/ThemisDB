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

# Toolbox module architecture

**Scope:** Source-backed overview of `src/toolbox` implementation paths. Public declarations in [`include/toolbox/README.md`](../../include/toolbox/README.md) and their header comments remain the contract.

**Review provenance:** level1; SOT domains module-behavior and api-contract;
`DOC-WEEKLY-2026-49`. Live source inspection on 2026-11-30, not runtime
verification. The wiki manifest (`generated_at: 2026-11-30T19:03:26+00:00`,
8126 sources, one changed source: `STORAGE.md`) is navigation/snapshot context,
not evidence of this worktree. C++ semantic tools (`GetSymbolInfo_CppTools`,
`GetSymbolReferences_CppTools`, `GetSymbolCallHierarchy_CppTools`) were not
exposed in this review session; bounded text searches/reads were used.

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
- **Consumes:** `IngestionToolbox` shares its workflow engine and text backend; the content bridge shares `ContentManager` and optional graph/vector writers. `createDefault()` registers NER/LLM steps with the null backend. `setTextBackend()` and workflow-engine replacement propagate the effective backend to registered backend-aware NER/LLM steps; configure dependencies before serving requests. `stepRegistry()` returns an engine-owned reference; concurrent engine replacement and use of that reference lack an established lifetime contract. Content bridge and builder sources have `THEMIS_ENABLE_CONTENT` gates in the [modular build](../../cmake/ModularBuild.cmake).
- **Contract:** global registry access returns a shared instance, but replacement/reset is process-wide, not tenant isolation. Caller/host must authorize input, collection and sinks; a `user_context` string alone is not verified identity. `extractEntitySetResult()` preserves workflow failure; legacy wrappers still return empty output. Bridge results retain extraction and per-sink states, while `sinks_written` remains the compatibility OR-of-success flag. Streaming materializes chunks and uses synchronous callbacks without a cancellation/backpressure contract. Keep callbacks, referenced instances and dependencies alive during calls; independent writer durability is not guaranteed.
- **Target (proposed):** preserve composable typed dependencies and resolve backend propagation and engine/registry lifetime with real-step and concurrent tests in the [roadmap](ROADMAP.md#planned-features). [Toolbox tests](../../tests/toolbox/CMakeLists.txt) include fixtures and stress simulations; registration alone is not a run or performance evidence.

## Source-traced functional cases

### 1. Configured text extraction and callback delivery

[`ToolboxBuilder::build()`](toolbox_builder.cpp) (lines 193–310) is single-use,
including after a build failure. It creates defaults, then replaces the entire
engine if supplied: the replacement keeps its own registry, not the default
NER/LLM registry. Tensor dependencies are explicitly registered into a custom
engine and duplicate registration throws; format-step registration failures
are discarded, and the first supported MIME determines the registration name.
Profile-load errors only warn and continue. Backend assignment occurs after
step creation; the effective step dependency is therefore not necessarily the
backend returned by `textBackend()`. See
[`ingestion_toolbox.cpp`](ingestion_toolbox.cpp), lines 84–160, and
[`ingestion_toolbox.h`](../../include/toolbox/ingestion_toolbox.h), lines 130–139.

`extractEntitySet(text, mime, filename)` retains a shared engine for the call.
Its minimal context contains raw text, the supplied MIME, the entire filename
as `filename_stem`, and an empty extension; it does **not** fill `file_id`,
original path, size, content ID or collection. The
[`WorkflowEngine`](../ingestion/workflow_engine.cpp) (lines 659–733, 851–906)
selects the first matching non-default profile, then the named default.
It runs configured steps sequentially, skips capability mismatches and
configured soft failures, or returns an error on hard failure/quarantine.
It copies context entities, relations and embeddings into nodes, edges and
chunks; the minimum-entity quality gate is a warning, not rejection.
Default toolbox construction registers steps but loads **no profiles**.

The convenience layer discards workflow error/warning detail and returns an
empty set on `Result` failure; exceptions are not caught here. Empty input
bypasses execution. For input of at least eight bytes, node-only extraction
counts no nodes as failure, whereas entity-set extraction accepts chunks too;
an edge-only set still counts as failure. These counters classify output shape,
not confirmed workflow or storage success
([`ingestion_toolbox.cpp`](ingestion_toolbox.cpp), lines 180–265).
Extraction does not itself call graph/vector writers; configured steps may
have their own effects, so failure is not proof that nothing happened.

[`extractEntitiesStream`](toolbox_streaming.cpp) (lines 30–72) first
materializes all chunk strings through
[`TextChunker`](text_chunker.cpp) (lines 62–75), losing splitter chunk IDs and
offsets at this boundary. Each chunk starts a fresh extraction context using
the same MIME/filename; only nodes reach the synchronous `const BaseEntity&`
callback, not edges, vectors or a final status. Repeated entities are not
deduplicated across chunks. Callback exceptions escape after any earlier
deliveries; retained data must be copied, not stored as a borrowed reference.
The injected toolbox must outlive the call; the global overload pins one shared
toolbox despite registry reset, but does not freeze its engine across all
chunks. There is no operation-level byte/chunk/work limit, cancellation token
or callback stop signal. Slow callbacks block progress; this is not bounded
incremental input streaming. Follow-ups:
[`TBX-FUNC-01`](ROADMAP.md#functional-contract-follow-up-2026-11-30)
and `TBX-FUNC-04`.

### 2. Raw content, assembled text and independent sink effects

[`ContentToolboxBridge::ingest()`](content_toolbox_bridge.cpp) (lines 148–265)
rejects zero bytes, copies the full span into a string, and calls
`ContentManager::ingestRawBlob(blob, filename, mime, user_context)` under the
bridge-instance mutex. **`collection` is unused**, and no per-call content
configuration is forwarded. The content provider can detect MIME, persist
content/chunks or return an existing content ID for an exact duplicate
([`content_manager.cpp`](../content/content_manager.cpp), lines 2443–2477,
2720–2747, 3040–3097). Its storage-stage retry belongs to ContentManager, not a
transaction spanning toolbox sinks.

`assembleContent` concatenates stored chunk text, without inserted separators
(same source, lines 1660–1693). Missing assembly and empty assembled text both
become `ok=true` with the content ID and no enrichment. Only the primary ID is
assembled; returned child IDs are not independently enriched here. With text,
the bridge forwards the **original MIME argument** (possibly empty, despite
ContentManager detection), not returned metadata. It forwards neither the
content ID nor its hash into the extraction context. `enrichExisting` instead
reads stored MIME/filename but has the same missing identity/collection handoff
([`content_toolbox_bridge.cpp`](content_toolbox_bridge.cpp), lines 280–368).

Do not equate ContentManager UUID/hash/chunk identity with workflow identity:
[`FileManifest`](../../include/ingestion/file_manifest.h) expects a byte-source
ID, but this convenience path leaves it empty. If configured,
[`chunk_embed_step.cpp`](../ingestion/steps/chunk_embed_step.cpp) (lines 86–98)
forms vector IDs as `file_id:seq`, whereas
[`EntityNormalizer`](../ingestion/entity_assembler.cpp) (lines 173–205) forms
new CHUNK node IDs as `chunk:file_id:seq`. These are distinct mappings, not an
established join; normalizer execution is profile-dependent, not automatic.
[`BaseEntitySet`](../../include/ingestion/base_entity.h) declares edges and
vector-to-node references, but the bridge copies only nodes/chunks and calls
`writeEntities`/`writeVectors`: it neither returns nor writes relations, despite
[`IGraphWriter::writeRelations`](../../include/ingestion/ingestion_sinks.h)
being available.

| Observed outcome | What the consumer can conclude |
|---|---|
| Empty bytes or ContentManager failure | `ok=false`; no blanket rollback/no-effects guarantee follows. |
| Content stored/reused, assembly missing/empty | `ok=true`, enrichment skipped; not proof of successful text extraction. |
| Workflow failure/no profile/no match or skipped steps | Empty or partial extraction can still yield bridge `ok=true`; workflow diagnostics are not retained. |
| One/both optional writes fail | Warnings/counters increase; `ok=true` still. `sinks_written` is OR-of-successful attempted calls, not completeness. |
| All configured writes succeed | Returned calls succeeded; durable all-store commit is not established by the bridge. |

Graph writes precede vector writes, with no cross-provider rollback or bridge
retry. A duplicate raw ingest or `enrichExisting` can run enrichment/writers
again even when ContentManager deduplicates storage. Writer interfaces specify
upsert semantics, but stable keys, effect reconciliation and provider durability
must be tested; source-ID gaps prevent an exactly-once claim. Content operations
are serialized only within this bridge instance; extraction and writer calls
run outside that mutex. Full blob/text/chunk/vector materialization is visible;
no measured memory or latency envelope is established. Follow-ups:
`TBX-FUNC-02` and `TBX-FUNC-03` in the
[module action packets](ROADMAP.md#functional-contract-follow-up-2026-11-30).

### 3. Builder-to-AQL consumer and actual host composition

[`buildWithBridges()`](toolbox_builder.cpp) (lines 343–399) returns an AQL bridge
only with a graph writer, and a RAG bridge with either writer; it does not
construct a ContentToolboxBridge or publish a route. The directly injected
[`AQLIngestionBridge::enrichInsertPayload`](../aql/aql_ingestion_bridge.cpp)
(lines 53–94) ignores non-object/missing/non-string/empty text, extracts nodes,
overwrites `_entities` with ID/type/text, optionally writes graph nodes while
discarding the writer result, and returns a context string even if that write
failed. It neither persists the payload nor provides edge/vector completion.
The inspected [`LLMAQLHandler`](../aql/llm_aql_handler.cpp) stores/returns the
optional bridge (lines 630–631, 860–865); those references alone establish no
enrichment invocation in query execution.

The inspected [`main_server.cpp`](../main_server.cpp) (lines 1535–1582) creates
the tensor manager and a RocksDB-backed tensor core bridge only with
`tensor_index` configuration, then calls `createDefault(tensor_backend,
tensor_sink)` and initializes the process-global toolbox. This branch does not
load workflow profiles, inject a real text backend, construct the content/AQL
bridges or connect them to a serving route. The tensor sink is not evidence of
graph/vector persistence for these flows. This is a bounded host finding, not
a claim that no other composition exists.

## Direct-composition target and evidence limits

Keep the existing typed toolbox, engine, ContentManager and writer dependencies.
At composition, establish the effective profile/step/backend set and one
operation's ownership; carry explicit source/document/chunk/edge mappings into
existing contracts and distinguish extraction, callback delivery and each
persisted effect. No universal facade/result wrapper, service locator or new
per-operation layer is proposed. Resolve header drift explicitly:
[`toolbox_api_contract.h`](../../include/toolbox/toolbox_api_contract.h),
lines 23–35, describes an aborting `process()` processor chain/shared mutex,
not the implemented `ingest`/`enrichExisting` API. It is not evidence of
fail-fast behavior (`TBX-FUNC-03`).

- Build inclusion: [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt),
  lines 2634–2638, includes toolbox/registry/builder and gates the content bridge
  with `THEMIS_ENABLE_CONTENT`. In the
  [modular build](../../cmake/ModularBuild.cmake), lines 1773–1776 gate
  AQL/RAG/content bridges and builder; lines 1879–1880 include toolbox/registry.
  Inclusion does not establish a configured build or production call.
- [`tests/toolbox/CMakeLists.txt`](../../tests/toolbox/CMakeLists.txt) globs
  six sources into `module_toolbox_<stem>_focused`, registered as
  `<stem>_toolbox_FocusedTests` (120-second test timeout, not an operation bound).
  Phase5 adds the content bridge and `ToolboxPhase5Tests` alias.
  [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt), lines 24209–24220,
  additionally registers `ContentToolboxBridgeTests` through the content module.
- [`test_toolbox_ingestion.cpp`](../../tests/toolbox/test_toolbox_ingestion.cpp)
  includes accessor/no-crash cases, not backend-step propagation proof;
  [`test_toolbox_contract_hardening_focused.cpp`](../../tests/toolbox/test_toolbox_contract_hardening_focused.cpp),
  lines 216–219, skips real empty-extraction bridge wiring.
  [`test_content_toolbox_bridge.cpp`](../../tests/content/test_content_toolbox_bridge.cpp),
  lines 332–359, skips selected database-backed bridge fixtures on Windows.
  Existing stress simulations and enum/size checks do not prove host wiring,
  durable effects or performance. No runtime builds/tests/benchmarks were run
  in this documentation review; readiness phases remain open.

## Source references

- Public header map: [`../../include/toolbox/ARCHITECTURE.md`](../../include/toolbox/ARCHITECTURE.md).
- Implementation files: `ingestion_toolbox.cpp`, `toolbox_builder.cpp`, `content_toolbox_bridge.cpp`, `toolbox_registry.cpp`, `toolbox_composite.cpp`, `toolbox_streaming.cpp`, and the helper `.cpp` files in this directory.
- Tests and benchmarks: [`../../tests/toolbox/README.md`](../../tests/toolbox/README.md), [`../../benchmarks/toolbox/README.md`](../../benchmarks/toolbox/README.md).

> Exact model backend not verifiable from final document text alone.
