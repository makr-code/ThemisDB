---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-15"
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
- **Contract — concurrency:** Core lifecycle, ingest, query, lint, and stats
  operations take the same exclusive plugin lock; callers do not need a second
  lifecycle lock. The [provenance test](../../tests/llm/test_llm_wiki_provenance_focused.cpp)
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

### Source identity and lifecycle contracts

The v0.2.0 public result layout carries explicit status and degradation fields.
The core and embedded plugin implementations must be built against the same
SDK version; mixed beta binaries are unsupported.

1. **SDK ingest/glob:** core ingestion validates lifecycle, policy, path and
   splitter bounds, enumerates matching regular files, enforces request/file
   limits, reads source bytes, and applies `WikiChunkSplitter`. A configured
   workspace persists source/page/state/provenance data. Per-file failures and
   partial batches are represented through `status`, `errors`,
   `failed_files`, and `degraded`.
2. **Identity/reload/shutdown:** raw copies still use the source basename and
   page/state still use title slugs, so collision and revision identity remain
   open. Accepted source chunks remain process-local; shutdown clears them.
   Process-policy hot reload is validated before replacement and retains the
   previous in-memory policy on failure.
3. **Plugin query:** core query rejects invalid lifecycle/input and flagged
   queries by default, then ranks process-local chunks with lexical overlap
   while honoring `top_k` and `min_score`. `save_as_page=true` delegates to the
   workspace reader path. The embedded plugin additionally selects configured
   RocksDB/JSON/in-memory readers, but backend fallback must be explicit and
   observable.

**Four source-supported findings**

| Finding | Observed contract | Target direction |
|---|---|---|
| Identity collision | Raw key is source basename and page/state key is title slug; no tenant, source revision or chunk identity authorizes or distinguishes records. | Add explicit source/revision and scope keys; collision detection must occur before partial writes. |
| Partial commit and memory | Copy/page/state/index/log remain separate operations; core memory is added only after the configured workspace reports no error, but no durable multi-artifact transaction exists. | Define a durable per-source commit acknowledgement and restart idempotency. |
| Query shape and lifetime | Core ranking and degradation are explicit, but retrieval is process-local. Reader-backed paths can still lose backend distinction inside a vector-only reader result. | Preserve status/cause across reader boundaries and define scoped lifetime/cancellation. |
| Authority bounds | Edition/policy are not caller authorization or artifact admission. Explicit `fail_open` and backend fallback are degraded modes, not evidence of authorization or integrity. | Name the trusted host and policy/identity seam; keep policy authority distinct from screening/provider wiring. |

### Core plugin ingestion to workspace

An SDK caller supplies a path and `WikiIngestOptions` to
[`LLMWikiPluginImpl::ingest`](wikipedia/llm_wiki_plugin_impl.cpp#L271-L318);
The known provenance test calls the
[orchestrator directly](../../tests/llm/test_llm_wiki_provenance_focused.cpp#L50-L68).
The new runtime-hardening test exercises the core plugin. These are
complementary source tests; neither replaces configured release evidence.
For matching files the plugin reads source text and supplies heading-aware
chunks to the owned workspace orchestrator.
The orchestrator uses the source basename for `raw_sources/`, a slug derived
from the title for the page and state key, and the `wiki-cpp-1` JSON state
shape. Neither request nor these keys supplies a tenant/entity scope. A
configured directory and file permissions are not themselves caller
authorization.

The [workspace write path](wikipedia/wiki_workspace_orchestrator.cpp)
copies a source if the basename is absent, writes a page, updates state and
provenance, and rebuilds the Markdown index/log. Copy and page-open failures
now fail the operation. State/index/log still do not share one durable commit,
and basename/slug collisions remain. The optional
[RocksDB wrapper](rocksdb_wiki_store.cpp) is not called on this core path.
Before any per-source workspace publication, the plugin now sums the split
file's chunk text and rejects the entire file when the configured aggregate process-local
`max_corpus_bytes` capacity would be exceeded. The default is 64 MiB and the
configuration hard maximum is 256 MiB. This bounds accepted chunk text only; it
is not a bound on total heap, workspace disk use, or restart-durable state.

### Core plugin query from process memory

The same SDK's `query`/`wikiQuery` reaches
[`LLMWikiPluginImpl::query`](wikipedia/llm_wiki_plugin_impl.cpp), which
serializes plugin operations, validates options, screens query/chunk text,
computes lexical overlap scores, and applies `min_score` and `top_k`.
Initialization, policy, invalid input, and guardrail failures have distinct
non-`Ok` status. Explicit fail-open and backend fallback set `degraded`.

Core retrieval still scans only accepted process-memory chunks; it does not
survive restart or use RocksDB/WikiIndexStore. There is no request-bound
tenant, cancellation, or deadline in the declared call. Serialization and
linear materialization are source-level performance risks, not measured
release evidence.

### Direct workspace reader query

[`WikiWorkspaceOrchestrator::query`](wikipedia/wiki_workspace_orchestrator.cpp#L593-L700)
is a different operation: a caller supplies a borrowed
[`IWikiIndexReader`](../../include/llm/wiki_index_store.h#L136-L151), query
text and options. The focused provenance test supplies a fake reader; this
does not establish a production host or RocksDB-to-plugin binding. The
orchestrator now checks `isReady()` and holds its mutex while calling
`reader.query(top_k, min_score)`, materializing results, and doing filesystem
I/O. The reader's vector-only result still cannot distinguish a backend's
silent empty/partial result from no matches. Exceptions are not translated
by this method.

With `save_as_page`, it rejects a page-open failure instead of returning a
fabricated `saved_page_path`; these files still have no shared commit. It
appends a truncated query to `wiki/log.md` even when `save_as_page` is false.
Thus this direct query is not read-only and can persist query text. The
borrowed reader must remain alive through the synchronous call; the interface
has no tenant, deadline or cancellation contract. Concurrent calls through
the same orchestrator serialize while the reader is executing.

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
    Ingest --> Parse[heading-aware file chunks]
    Parse --> Memory[process-local chunk vector]
    Parse --> Workspace[optional workspace persistence]
    Caller --> Query[LLMWikiPluginImpl query]
    Query --> Screen[plugin-local pattern screen]
    Screen --> Rank[bounded lexical overlap ranking]
    Rank --> Results[status, candidates, degradation]
    Caller --> Dump[ingestWikipediaDump]
    Dump --> Unsupported[explicit unsupported error]
```

**Kurzinterpretation:** The diagram traces current initialization, content chunking, process-local lexical retrieval, and the explicitly unsupported dump operation.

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
    P->>P: read source and split content chunks
    P->>W: persist optional workspace page/state/provenance
    W-->>P: workspace operation result
    C->>P: query(text, options)
    P->>P: rank by lexical overlap; apply top-k/min-score
    P-->>C: status, candidates, and degradation
```

**Interpretation:** This sequence shows the plugin's current calls and explicitly distinguishes its in-memory query path from workspace index retrieval.

## Fehlerpfade und Resilienz

- Edition denial returns `PermissionDenied` during initialization.
- Invalid JSON or invalid configured policy produces a non-`Ok` initialization status. A failed hot reload retains the prior in-memory policy.
- Ingest and query failures carry an explicit non-`Ok` status. Per-file ingest
  failures populate `errors` and `failed_files`; successful partial batches
  set `degraded=true`.
- The default rejects unsafe queries. `fail_open=true` is an explicit degraded
  mode and sets `degraded=true`; policy reload and invalid lifecycle/input
  states return status without being mistaken for an empty successful result.
- The workspace manager's checksum is non-cryptographic, and recovery behavior differs by parse/checksum failure; see [`RUNBOOK.md`](RUNBOOK.md).
- Plugin operations serialize through the plugin mutex; `WorkspaceStateManager`
  callers must still serialize access separately.

### Synchronization and thread-safety contract

The public interface header says all methods are thread-safe after initialization
and operations may serialize through the plugin mutex. The implementation
follows that contract:

- `initialize()`, `shutdown()`, `ingest()`, `query()`, and `wikiInit()` take an
  exclusive plugin `unique_lock`; `wikiIngest()` and `wikiQuery()` delegate to
  the locked methods. In particular, queries serialize.
- `wikiLint()` and `stats()` acquire the same plugin mutex before accessing
  `workspace_` or `workspace_root_`. Their calls into the workspace
  orchestrator take its separate mutex as well.

Configured concurrency evidence remains required before this contract can be
treated as a release-ready guarantee.

### Initialization

`LLMWikiPluginImpl::initialize(config_json)` checks the compile-time edition gate, requires a JSON object, validates embedding/splitter bounds, and loads a process policy only when `process_policy_path` is supplied. Optional hot reload checks the file timestamp and keeps the previous in-memory policy if a candidate fails validation. Invalid or empty configuration leaves the plugin uninitialized.

The policy manager validates policy structure and selected invariants. Although the YAML describes process stages, schedules, telemetry, and rollout, the current plugin does not implement that complete orchestration/ML control plane in its request paths.

### Ingestion

`ingest()` takes the plugin's exclusive mutex, enumerates matching regular
files, reads their contents, and uses `WikiChunkSplitter`. A configured
workspace persists source copies, pages, revisions, and provenance. File errors
are reported individually; no chunk is added for a file whose required
workspace write fails. The request is bounded to 10,000 regular files and each
file to 16 MiB. Accepted chunk text is additionally bounded across the process
by `max_corpus_bytes` (64 MiB default; 256 MiB hard maximum). The accepted
chunk index is still process-local, and total heap/disk resource limits remain
open.

### Query

`query()` takes the exclusive plugin mutex, screens the query, computes bounded
lexical overlap scores over the process-local chunks, applies `min_score` and
`top_k`, and filters unsafe chunk content. `save_as_page=true` uses the
workspace orchestrator and requires an initialized workspace. Dense/vector,
cache, and RocksDB retrieval are not wired into this path.

### Wikipedia operation

`ingestWikipediaDump()` validates initialization, edition, configuration, and
path, then returns an explicit unsupported-operation error. The public
declaration and feature checks are not evidence of an operational dump path.

## Persistence and policy boundaries

The workspace orchestrator stores human-readable pages and JSON workspace metadata beneath its configured root. `WorkspaceStateManager` is a distinct state representation; its checksum routine uses 64-bit FNV-1a despite the `sha256:` label, and its methods require caller-side synchronization. Neither mechanism provides cryptographic integrity or authenticated provenance.

`RocksDbWikiStore` is optional at configure/build time. CMake adds its compile definitions and linkage when it finds a supported RocksDB target, an explicit `THEMIS_ROCKSDB_TARGET`, or a recognized RocksDB package/library result. Do not infer end-to-end plugin persistence from the presence of the wrapper or a build definition alone.

## Nicht-Ziele

The current source does not establish semantic embeddings, production indexed
retrieval, multi-backend federation, a cache, background scheduling, adaptive
ML updates, production audit telemetry, a knowledge-sphere
registry/migration runtime, or a release performance guarantee. Heading-aware
content parsing and bounded process-local lexical ranking are implemented, but
their persistence and relevance evidence remain incomplete. Future designs in
[`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md) remain planned work until
code and configured tests demonstrate them.

## Verweise

- [`README.md`](README.md) — module scope and limitations
- [`ROADMAP.md`](ROADMAP.md) — implementation status and acceptance gates
- [`SECURITY.md`](SECURITY.md) and [`TRUST.md`](TRUST.md) — security boundaries
- [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md) — release-readiness requirements
- [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) — performance evidence requirements

> Exact model backend not verifiable from final document text alone.
