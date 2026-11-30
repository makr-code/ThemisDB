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

# LLM Wiki Architecture

## Kontext

The LLM Wiki module is a C++ plugin/core library, not a standalone user, ACL, or multi-backend wiki service. The public contract is `themis::plugins::llm_wiki::ILLMWikiPlugin` in [`include/llm_wiki/llm_wiki_plugin_interface.h`](../../include/llm_wiki/llm_wiki_plugin_interface.h). The module implementation and CMake target live under `src/llm_wiki/`.

The root [`ROADMAP.md`](../../ROADMAP.md) owns project-level release status. This architecture page documents current source behavior and must not be used as evidence that release or production gates have passed.

## Komponenten

| Component | Source | Current responsibility |
|---|---|---|
| Plugin contract | `include/llm_wiki/llm_wiki_plugin_interface.h`, `llm_wiki_status.h` | Typed request/result structures, plugin lifecycle and operation declarations |
| Plugin implementation | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp` | Edition check, configuration parsing, current ingest/query behavior, optional policy load/reload |
| Workspace orchestrator | `src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp` | Workspace files, page/state/log updates, basic lint and statistics |
| Edition gate | `src/llm_wiki/edition_gate.cpp` | Compile-time Enterprise/Community decision and feature checks |
| Guardrail utilities | `src/llm_wiki/guardrail_patterns.h` and a separate local matcher in the plugin implementation | Pattern screening; the plugin path uses only its local fixed-string list |
| Workspace state manager | `src/llm_wiki/workspace_state_manager.cpp`, public declaration in `include/llm_wiki/workspace_state_manager.h` | Separate JSON state persistence, checksum comparison, and attempted log recovery |
| Process policy manager | `src/llm_wiki/process_policy_manager.cpp` | YAML parsing, schema validation, and semantic invariant checks |
| Knowledge-sphere design artifacts | `src/llm_wiki/schema/knowledge_spheres.schema.json`, `process/knowledge_spheres_policy.yaml`, `runtime/knowledge_spheres.runtime.json` | Static schema/configuration examples; no current plugin loader, registry, or migration path consumes them |
| Optional RocksDB wrapper | `src/llm_wiki/rocksdb_wiki_store.cpp`, public declaration in `include/llm_wiki/rocksdb_wiki_store.h` | Low-level key/value operations when a RocksDB target is available |

There is no `WikiContextManager`, result-cache component, runtime identity provider, or plugin router in this module's current source tree.

## Provider / consumer boundary

- **Provides:** [`ILLMWikiPlugin`](../../include/llm_wiki/llm_wiki_plugin_interface.h)
  declares typed lifecycle, ingest, query and workspace operations; the
  [core implementation](wikipedia/llm_wiki_plugin_impl.cpp) implements only
  the behavior described below. The static
  [`themis_llm_wiki` target](CMakeLists.txt) includes this implementation.
  [Focused tests](../../tests/llm/CMakeLists.txt) are known consumers; a
  production host binding to this core implementation is not established by
  these references. The [factory](wikipedia/llm_wiki_plugin_factory.cpp)
  exports create/destroy only with `THEMIS_PLUGIN_EXPORTS` and without
  `THEMIS_TEST_BUILD`; a static target is not evidence of remote publication.
- **Consumes:** The implementation owns a workspace orchestrator and optionally
  loads process policy; the orchestrator's separate
  [query interface](../../include/wikipedia/wiki_workspace_orchestrator.h)
  borrows an `IWikiIndexReader`, but plugin `query()` does not call it.
  [CMake](CMakeLists.txt) links `themis_core` and spdlog and conditionally
  enables the RocksDB wrapper; that is not plugin retrieval wiring. The
  [private-plugin build gate](../../cmake/PrivatePlugins.cmake) and its
  implementation are separate from this core target.
- **Contract — ownership:** The core plugin owns its workspace via `unique_ptr`;
  `shutdown()` clears workspace and chunks. The public interface requires
  shutdown before release/unload. A conditional factory pairs `new` with
  destroy; host ownership and shutdown ordering in production are unverified.
- **Contract — security and failure:** The edition macro is not caller
  authorization or artifact admission/isolation. Workspace/tenant
  authorization remains an integration responsibility. Missing initialization
  or failed policy reload yields ingest errors or an empty query; filesystem
  copy failures may be logged without aborting. Screening is heuristic and
  `fail_open` permits flagged queries; see [security](SECURITY.md).
- **Contract — concurrency:** Core queries take an exclusive lock; `wikiLint()`
  and `stats()` do not protect plugin members with that lock. Serialize all
  plugin calls externally pending reconciliation; see the synchronization
  section below. The [provenance test](../../tests/llm/test_llm_wiki_provenance_focused.cpp)
  supplies a fake reader, while the
  [Phase B test](../../tests/llm/test_llm_wiki_phase_b_integration.cpp) uses an
  inline mock: neither establishes core plugin retrieval or thread safety.
  Configured test execution and production-path performance remain unverified;
  the [dedicated benchmark](../../benchmarks/llm_wiki/bench_llm_wiki_dedicated_gates.cpp)
  uses stubs.
- **Target:** Prefer direct typed dependencies and composition over a universal
  base class or per-operation pass-through. The [roadmap](ROADMAP.md) tracks
  ingestion, retrieval, isolation, concurrency and representative measurements,
  plus separation of core and private-plugin test wiring. These are proposed,
  not current guarantees.

## Proposed entity-oriented successor

The [proposed Excerpt ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md)
separates this runtime product from the Developer Wiki and models its intended
successor around Domain Entities and Personal Entities. Source excerpts,
synthesis and retrieval are entity capabilities; accounts, tenants, workspaces
and existing page/chunk/claim record identities remain distinct. This is a
design proposal, not current runtime behavior, an approved rename or an
authorization guarantee. The [migration backlog](ROADMAP.md#excerpt-migration-proposal)
tracks contract, consumer, data-mapping and implementation gates.
The [proposed data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md)
require a dedicated `KnowledgeBaseEntity` with separate domain/personal
profiles, evidence and skill-binding contracts. This does not change the
existing storage `BaseEntity` or repurpose the current Wiki record schema.
The [module-boundary decision](../../docs/architecture/ADR-excerpt-knowledge-entities.md#planned-module-boundaries)
places the future `excerpt` entity/evidence model and `agent_skills` package
registry in separate modules. This `llm_wiki` module is the current predecessor,
not either target module. A trusted host may coordinate Excerpt bindings with
explicitly loaded skill guidance, but Excerpt must not call the registry and
skills neither confer entity access nor automatically publish generated
knowledge or new packages. Registry/delegation availability is not evidence
that these paths are wired.

## Source-traced functional paths

The paths below are a source snapshot, not configured execution evidence.
The C++ reference service was still parsing; external consumers and production
registration have not been established. The Developer Wiki inventory is a
historical snapshot rather than verification of this worktree.

### Core plugin ingestion to workspace

An SDK caller supplies a path and `WikiIngestOptions` to
[`LLMWikiPluginImpl::ingest`](wikipedia/llm_wiki_plugin_impl.cpp#L271-L318);
the known provenance test instead calls the
[orchestrator directly](../../tests/llm/test_llm_wiki_provenance_focused.cpp#L50-L68).
Its [test wiring](../../tests/llm/CMakeLists.txt#L484-L512) can select private
orchestrator sources or a plugin target, so that test alone does not establish
which implementation was executed in a given configuration.
For a matching glob the plugin constructs a fixed-text `WikiChunk`, not a
source-derived chunk, and passes it to the owned workspace orchestrator.
The orchestrator uses the source basename for `raw_sources/`, a slug derived
from the title for the page and state key, and the `wiki-cpp-1` JSON state
shape. Neither request nor these keys supplies a tenant/entity scope. A
configured directory and file permissions are not themselves caller
authorization.

The [workspace write path](wikipedia/wiki_workspace_orchestrator.cpp#L472-L590)
copies a source if the basename is absent, truncates page excerpts to 300
bytes, updates state and rebuilds the Markdown index and log. Copy failure is
logged; page, state, index and log writes are not one commit, and the result
sets `files_processed` and `chunks_written` without proving those writes
succeeded. The plugin appends the supplied chunks to memory after the
orchestrator returns even if it reports an error. Re-ingest can therefore
duplicate memory entries or revisions; basename/slug collisions can conflate
artifacts. A reported count is not evidence of durable or source-faithful
ingestion. The optional [RocksDB wrapper](rocksdb_wiki_store.cpp) is not
called on this core ingest path.

### Core plugin query from process memory

The same SDK's `query`/`wikiQuery` reaches
[`LLMWikiPluginImpl::query`](wikipedia/llm_wiki_plugin_impl.cpp#L321-L361),
which holds the plugin's exclusive lock, screens the query and each in-memory
chunk, and copies surviving chunks into the result. Apart from screening, it
does not select by query text or apply the requested `top_k`, `min_score`,
workspace or save-page options. Empty output conflates initialization,
policy, screening and no-data outcomes. It is not a query against RocksDB,
the workspace state or `IWikiIndexReader`. Shutdown clears this vector; the
shown initialization does not restore it. A restart is therefore not a
retrieval round trip. There is no request-bound tenant, cancellation or
deadline in the declared call.

This path scans and materializes all retained chunks under an exclusive lock;
growth from repeated ingests and reader serialization are source-level
performance risks, not benchmark measurements. `wikiLint` and `stats` access
the owned workspace outside that lock, so the lifecycle mismatch documented
below also applies.

### Direct workspace reader query

[`WikiWorkspaceOrchestrator::query`](wikipedia/wiki_workspace_orchestrator.cpp#L593-L700)
is a different operation: a caller supplies a borrowed
[`IWikiIndexReader`](../../include/llm/wiki_index_store.h#L136-L151), query
text and options. The focused provenance test supplies a fake reader; this
does not establish a production host or RocksDB-to-plugin binding. The
orchestrator holds its mutex while calling `reader.query(top_k, min_score)`,
materializing results and doing filesystem I/O. It does not check `isReady()`;
the reader's vector-only result cannot distinguish a backend's silent empty
result from no matches. Exceptions are not translated by this method.

With `save_as_page`, it writes a slug-based page and state/index metadata,
but sets `saved_page_path` even if opening the page failed; these files have
no shared commit or status-bearing completion. It appends a truncated query
to `wiki/log.md` even when `save_as_page` is false. Thus this direct query is
not read-only and can persist query text. The borrowed reader must remain
alive through the synchronous call; the interface has no tenant, deadline or
cancellation contract. Concurrent calls through the same orchestrator
serialize even while the reader is executing.

The separate [`WikiRagSource`](../../src/llm/wiki_rag_source.cpp#L63-L121)
checks reader readiness and maps exceptions to error or explicitly configured
skip, but a reader that returns an empty vector on backend failure still
appears successful. For example, the separate `llm`-owned
[`WikiIndexStore` query](../llm/wiki_index_store.cpp#L368-L444) logs failed
BM25 or vector lookups and continues to fusion without returning their status;
even a ready reader can therefore yield empty or partial candidates as
success. Its [batch writer](../llm/wiki_index_store.cpp#L272-L349) can commit
earlier secondary-index writes before a later failure and only logs vector
index write failures. This index uses `BaseEntity` and index managers, but is
not wired to the core plugin path above. The RAG adapter maps chunk ID, text,
score and path/section tags into candidates, not an entity grant or an
original-source revision contract. It is a separate `llm` consumer, not a call
made by the core plugin.

## Schnittstellen

The public interface declares lifecycle, ingestion, query, workspace, statistics, and Wikipedia dump operations. The current implementation does not fulfill every declared behavior; see [`API.md`](API.md). `WikiContextManager`, an access-control service, a result cache, and a plugin router are not interfaces in this module.

## Datenfluss

```mermaid
flowchart TD
    Init[initialize config] --> Gate[compile-time edition gate]
    Gate --> Policy[optional policy parse and validation]
    Caller[Plugin caller] --> Ingest[LLMWikiPluginImpl ingest]
    Ingest --> Placeholder[placeholder chunk]
    Placeholder --> Workspace[workspace file/state updates]
    Caller --> Query[LLMWikiPluginImpl query]
    Query --> Screen[plugin-local pattern screen]
    Screen --> Memory[filtered in-memory chunks]
    Caller --> Dump[ingestWikipediaDump]
    Dump --> Fixed[fixed result counts; no dump processing]
```

**Kurzinterpretation:** The diagram traces current initialization, placeholder ingestion, in-memory query filtering, and the unimplemented dump operation.

The diagram describes actual source behavior and intentionally calls out incomplete operations.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant C as Caller
    participant P as LLMWikiPluginImpl
    participant E as EditionGate
    participant W as WorkspaceOrchestrator
    C->>P: initialize(config_json)
    P->>E: check compile-time edition
    E-->>P: allow or deny
    opt process_policy_path is configured
        P->>P: parse, schema-validate, check invariants
    end
    C->>P: ingest(source_path, options)
    P->>W: write source reference and supplied placeholder chunk
    W-->>P: workspace operation result
    C->>P: query(text, options)
    P->>P: filter in-memory chunks; options unused
    P-->>C: filtered in-memory results
```

**Interpretation:** This sequence shows the plugin's current calls and explicitly distinguishes its in-memory query path from workspace index retrieval.

## Fehlerpfade und Resilienz

- Edition denial returns `PermissionDenied` during initialization.
- Invalid JSON or invalid configured policy produces a non-`Ok` initialization status. A failed hot reload retains the prior in-memory policy.
- Ingest before initialization and policy reload errors produce an ingestion error result; other filesystem failures can be logged while the workspace operation continues.
- Query before initialization or after policy reload failure returns an empty result. An unsafe query is empty unless `fail_open` is true.
- The workspace manager's checksum is non-cryptographic, and recovery behavior differs by parse/checksum failure; see [`RUNBOOK.md`](RUNBOOK.md).
- Plugin synchronization does not match the public thread-safety contract; details follow. `WorkspaceStateManager` callers must serialize access separately.

### Synchronization and thread-safety contract

The public interface header says all methods are thread-safe after initialization
and concurrent `query()` calls are lock-free. The implementation does not
support treating those statements as verified guarantees:

- `initialize()`, `shutdown()`, `ingest()`, `query()`, and `wikiInit()` take an
  exclusive plugin `unique_lock`; `wikiIngest()` and `wikiQuery()` delegate to
  the locked methods. In particular, queries serialize rather than run
  lock-free.
- `wikiLint()` and `stats()` access plugin members without the plugin mutex.
  Their calls into the workspace orchestrator take its separate mutex, but
  that does not protect the plugin's `workspace_` pointer or `workspace_root_`
  from concurrent lifecycle or other plugin calls.

The API/source contract remains unresolved because this task is
documentation-only. Callers should serialize all plugin calls, including
`wikiLint()` and `stats()`, until the contract and implementation are aligned.

### Initialization

`LLMWikiPluginImpl::initialize(config_json)` checks the compile-time edition gate, parses JSON settings, and loads a process policy only when `process_policy_path` is supplied. Optional hot reload checks the file timestamp and keeps the previous in-memory policy if a candidate fails validation. An empty JSON string returns `Ok` before setting `initialized_`; callers should provide the expected non-empty configuration and check the returned status.

The policy manager validates policy structure and selected invariants. Although the YAML describes process stages, schedules, telemetry, and rollout, the current plugin does not implement that complete orchestration/ML control plane in its request paths.

### Ingestion

`ingest()` takes the plugin's exclusive mutex, rejects use before initialization or after policy reload failure, and creates a generic placeholder chunk when the configured glob matches. The workspace orchestrator copies the source file when possible and writes a Markdown page containing the supplied chunks, updates workspace metadata/state, rebuilds the index file, and appends a log entry. The current plugin does not read and split the source file into content chunks; filesystem copy failure is logged but does not itself prevent page creation.

### Query

`query()` also takes the exclusive plugin mutex. It runs the plugin-local fixed-string check against the query; a flagged query returns no candidates unless `fail_open` is enabled. If a workspace exists, it filters the in-memory chunk vector and returns the remaining chunks. The implementation does not use `top_k`, `min_score`, `save_as_page`, or `workspace_root`, and it does not invoke an index reader for retrieval.

The workspace orchestrator has a separate query method that accepts an `IWikiIndexReader`, applies top-k/min-score, and can save query results. That method is not the path used by `LLMWikiPluginImpl::query()` in this checkout.

### Wikipedia operation

`ingestWikipediaDump()` currently ignores its arguments and returns a result with fixed counts. The public declaration and availability checks must not be mistaken for an operational dump-import path.

## Persistence and policy boundaries

The workspace orchestrator stores human-readable pages and JSON workspace metadata beneath its configured root. `WorkspaceStateManager` is a distinct state representation; its checksum routine uses 64-bit FNV-1a despite the `sha256:` label, and its methods require caller-side synchronization. Neither mechanism provides cryptographic integrity or authenticated provenance.

`RocksDbWikiStore` is optional at configure/build time. CMake adds its compile definitions and linkage when it finds a supported RocksDB target, an explicit `THEMIS_ROCKSDB_TARGET`, or a recognized RocksDB package/library result. Do not infer end-to-end plugin persistence from the presence of the wrapper or a build definition alone.

## Nicht-Ziele

The current source does not establish semantic embeddings, content parsing, production query ranking, multi-backend federation, a cache, background scheduling, adaptive ML updates, production audit telemetry, a knowledge-sphere registry/migration runtime, or a release performance guarantee. Future designs in [`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md) remain planned work until code and tests demonstrate them.

## Verweise

- [`README.md`](README.md) — module scope and limitations
- [`ROADMAP.md`](ROADMAP.md) — implementation status and acceptance gates
- [`SECURITY.md`](SECURITY.md) and [`TRUST.md`](TRUST.md) — security boundaries
- [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md) — release-readiness requirements
- [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) — performance evidence requirements

> Exact model backend not verifiable from final document text alone.
