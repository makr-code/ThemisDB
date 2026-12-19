---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-13"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "IMPLEMENTATION.md"
  - "../../include/ingestion/ingestion_manager.h"
  - "../../include/ingestion/ingestion_coordinator.h"
  - "../../include/ingestion/workflow_engine.h"
Related_Milestone: "DOC-WEEKLY-2026-W46"
---

# Architecture - Ingestion Module

<!-- Status: current | validated: 2026-10-31 | RAG integration source review: 2026-11-13 -->
<!-- Links: README.md · API.md · IMPLEMENTATION.md · ROADMAP.md -->

> Exact model backend not verifiable from final document text alone.

## Kontext

This document describes module boundaries and verified runtime paths for
maintainers and integrators. Public declarations live in `include/ingestion/`;
implementations live in `src/ingestion/`. Connector-specific limits,
persistence, and security properties must be checked at the concrete call site.

## Provider / consumer boundary

**Provides.** [`IngestionManager`](../../include/ingestion/ingestion_manager.h)
returns source statistics/reports; the
[coordinator](ingestion_coordinator.cpp) constructs a local manager for
assigned sources. [`WorkflowEngine`](../../include/ingestion/workflow_engine.h)
returns an entity set; the [RAG bridge](../rag/rag_ingestion_bridge.cpp)
calls it when available and separately writes configured vector/graph sinks.
Fallback and partial results are not equivalent to a committed transaction.

**Consumes.** Manager dispatch selects concrete connectors and may hold an
injected `shared_ptr` workflow engine. Sink interfaces in
[`ingestion_sinks.h`](../../include/ingestion/ingestion_sinks.h) are typed
dependencies; in-memory writers are explicitly test/dry-run implementations.
The filesystem workflow path counts processed results without delivering them
to a sink. `StepRegistry` can load a native library by path; optional path
prefix and sidecar MIME checks are artifact filters, not signer verification,
execution isolation or operation authorization. A load API or test fixture
does not establish that a plugin is loaded in a deployment.

**Contract.** Sink writers declare thread-safe write methods, but that does not
make every manager, callback or workflow operation concurrently safe.
`writeAll()` attempts each configured sink once in graph/vector/document order,
returns an aggregate per-sink failure outcome, and does not retry or roll back.
It returns failure when no sink is applicable rather than reporting a
successful no-op.
Default coordinator checkpoint/leader state is in-process. Pause is not proof
of cancellation of active connector I/O, and shutdown/rollback guarantees
depend on the concrete path. Caller/service owns trusted tenant context, authorization, source
allowlisting and resource limits; in-process admin methods are not an auth
boundary. Dynamic-step lifetime is unsafe to assume: the
[registry implementation](workflow_engine.cpp) closes library handles during
unload/destruction while `getStep()` returns shared references, and the
destructor also explicitly calls the destroy function despite the shared
pointer's custom deleter. See the [roadmap](ROADMAP.md) before relying on
unload. [Focused CMake registration](../../tests/ingestion/CMakeLists.txt)
skips the error-contract suite; mock transports and in-memory sinks do not
establish external I/O or durability.

**Target (proposed).** Maintain the flat separation between intake, workflow
and typed sinks; do not add a universal base wrapper. The
[roadmap](ROADMAP.md) tracks plugin admission/lifetime plus existing sink
handoff, tenant, cancellation and reproducible performance evidence.

## Komponenten

1. Source selection and connector intake
- `IngestionManager` stores `SourceConfig` and selects a connector by
  `SourceType`; connectors report their own availability and errors.
- Current types cover filesystem, API, database, Kafka, object storage,
  HuggingFace, web crawler, CDC, and plugin sources. Do not infer a protocol
  variant or shared option support from the enum alone.

2. Manager and coordination
- Manager APIs support per-source execution, aggregate `ingestAll()`, optional
  retry/rate-limit/checkpoint/quarantine configuration, and in-process control.
- `IngestionCoordinator` partitions configured sources across worker nodes and
  aggregates returned reports. Its default shared checkpoint/leader-election
  components are in-memory.

3. Validation and quality
- Schema and semantic validation plus optional quality-judge evaluation are
  distinct operations; their behavior depends on configuration and backend
  availability.

4. Workflow and output adapters
- `WorkflowEngine` executes an ordered step list over `ExtractionContext` and
  returns assembled entities.
- Graph/vector/document/tensor sink interfaces are separate adapters. The
  filesystem workflow branch currently increments processed counters without
  handing the returned entity set to a sink.

### RAG bridge integration (path-specific source evidence; 2026-11-16)

The [RAGIngestionBridge](../rag/rag_ingestion_bridge.cpp) now assigns its
collection-scoped SHA-256 document ID to `ctx.manifest.file_id` before workflow
execution. The [chunk embedding step](steps/chunk_embed_step.cpp) forms chunk
IDs from that manifest field and the chunk sequence. The bridge's fallback
path continues to use `doc_id + "#0"`; it is distinct from workflow-generated
chunk IDs. The previous truncated `std::hash` document IDs are not preserved
and require an explicit reindex/cleanup decision.

The bridge now returns an explicit `IndexStatus`, marks fallback as
`DEGRADED`, reports sink failures as `PARTIAL` or `FAILED`, and includes
confirmed vector and graph write counts. Graph relations are withheld when
graph entities fail to write. The returned status does not establish atomicity:
`IngestionSinkBundle::writeAll()` is ordered and attempts all configured sinks,
but a failure does not roll back earlier successful writes. It returns a
bounded per-sink outcome summary and the first failure's error code without
internal retries. These observations apply to the inspected call paths, not to
every ingestion workflow.

## Schnittstellen

| Contract | Behavior |
|---|---|
| connector contract | source-specific intake and structured outcomes; capability varies |
| control contract | configurable retry/rate/checkpoint/quarantine behavior; defaults and durability vary |
| quality contract | configured validation/judge outcomes; unavailable inference may leave a score unevaluated |
| workflow contract | ordered step execution returning extraction/entity data; sink delivery is not implied |

## Datenfluss

- `IngestionManager` selects and invokes a configured source connector; reports
  retain per-source outcomes and may represent partial success.
- When enabled, the workflow engine executes its ordered steps and returns
  extraction/entity data. Sink delivery is a separate adapter boundary.
- The filesystem workflow branch currently increments processed counters
  without handing the returned entity set to a sink.
- `IngestionCoordinator` partitions configured sources across workers and
  aggregates returned reports; its default shared checkpoint/leader-election
  components are in-memory.

### Functional data paths and acknowledgement boundaries

Source inspection, 2026-11-30; no runtime, durability, throughput or deployment
claim. The incremental developer-wiki snapshot is not verified against this
dirty worktree. A registered configuration is not proof of a running job:
[`registerSource`](ingestion_manager.cpp) copies it by `source_id`; each
`ingestSource` snapshots it and constructs a connector. The
[in-process worker](ingestion_coordinator.cpp) creates a fresh manager per
call, sets collection and parallelism and registers its assigned sources; it
does not inject a workflow, sink or manager checkpoint store there. Inspected
`src/` callers establish this coordinator path, not a server startup or a
deployed connector. The [modular source list](../../cmake/ModularBuild.cmake)
contains these implementations, subject to module/build configuration; real
Kafka code additionally requires `THEMIS_ENABLE_KAFKA` and librdkafka in the
[core build](../../cmake/CMakeLists.txt).

1. **Registered filesystem → optional workflow or filesystem connector.**
   In [`ingestion_manager.cpp`](ingestion_manager.cpp) a non-dry run with an
   eligible source and injected engine branches before connector creation,
   schema injection, rate limiting, quarantine and manager checkpointing.
   The workflow walks all regular files, collects paths first, sets manifest
   `file_id` to the path, MIME/format from extension, and executes the selected
   or matched profile. [`WorkflowEngine`](workflow_engine.cpp) returns an
   entity set; skipped steps and a missed quality gate can be warnings in the
   context. The manager discards the result and those warnings and counts
   success, not persisted entities. No target collection or tenant is supplied
   to that workflow.
   The ordinary [`FileSystemIngester`](filesystem_ingester.cpp) filters files,
   extracts text, validates raw JSON for JSON field rules (otherwise extracted
   text), counts nonempty extraction and bytes, and ignores target collection:
   its insert is a comment, not a storage call. Empty extraction is not a
   failed document; validation rejection increments failures, and warning-only
   violations can proceed. Progress counts visited files, not committed rows.
   Whole-directory path vectors and full text/JSON copies grow with workload;
   byte quota is checked only after connector completion. Pause changes enabled
   state for future snapshots, not active I/O. Both paths need the
   [Wave 1 refinement ING-FLOW-01](ROADMAP.md#functional-pipeline-contracts-proposed-refinements).

2. **Registered Kafka → payload extraction → checkpoint/close.**
   The [manager](ingestion_manager.cpp) creates a Kafka connector and injects
   a file checkpoint store only in incremental mode. The
   [connector](kafka_connector.cpp) ignores collection, polls broker messages,
   extracts configured JSON text (or non-object payload; Avro strips a
   five-byte prefix without schema decoding), counts nonempty text and bytes,
   and never hands the message, partition, offset or extracted record to a
   sink. Empty text is skipped rather than counted as a failure. It disables
   auto-commit, writes a source-level processed count and calls consumer close;
   it does not explicitly commit an acknowledged per-partition prefix or check
   checkpoint/close results. Checkpoint write is attempted even after caught
   exceptions; broker close/offset effects require runtime verification. The
   [`CheckpointStore`](ingestion_manager.cpp) truncates a local file and
   returns a boolean, without shown fsync/atomic replacement; manager and
   Kafka ignore that result. Manager reads the generic count informationally,
   replaces stats with the connector result, then may overwrite the checkpoint
   when `documents_failed == 0`, even when errors were reported. No durable
   sink acknowledgement, replay deduplication or at-least-once sink delivery
   follows from these steps. See [ING-FLOW-02](ROADMAP.md#functional-pipeline-contracts-proposed-refinements).

3. **Direct RAG caller → workflow → optional typed sinks.**
   This is a separate caller path, not a manager-wired Kafka/filesystem sink:
   [`RAGIngestionBridge::indexDocument`](../rag/rag_ingestion_bridge.cpp)
   accepts text and collection, derives `collection/SHA-256(text)` as document
   and manifest ID, and executes the injected toolbox engine. Workflow
   [chunk embedding](steps/chunk_embed_step.cpp) makes
   `file_id:sequence` records; fallback makes `doc_id#0` with no embedding.
   [Entity normalization](entity_assembler.cpp) also uses type-specific IDs:
   e.g. person/organization hashes depend on text, not collection. Bridge
   adds collection and source/content metadata and writes optional vector and
   graph adapters independently; it has no document-sink write. A successful
   result can have no configured writers or no chunks; fallback is `DEGRADED`
   with `ok=true`. Sink failures are partial/failure outcomes, not rollback.
   No production construction of this bridge or adapters was established by
   the inspected `src/` calls; tests exercise direct use. RAG bridge compilation
   is conditional on content in the modular build.

   For an explicitly injected [`VectorIndexSinkAdapter`](ingestion_sinks.cpp),
   the vector entity is persisted first through `VectorIndexManager`, then its
   source row is upserted through `SecondaryIndexManager::put` to
   `ingestion_sources`, keyed by exact chunk ID. If the source write fails, the
   vector remains committed and is visible in the adapter's local cache; the
   two writes are not atomic. RAG checks source identity during materialization,
   but a stale row with the same source identity may pass; other consumers do
   not inherit that check. Dimensions and nonempty source/text are required. The
   graph adapter writes
   node key `node_key_prefix + node.id` via `RocksDBWrapper`, then relations
   via `GraphIndexManager`; collection is not an argument. An independently
   injected `DocumentStoreSinkAdapter` calls `IDocumentStore::put` and on
   already-exists `update`, using collection and `ingested-` plus
   `source_file_id` (or a clock-derived ID if empty). Its serialized JSON carries
   source, quality, node/provenance, edge and chunk data; actual durability is
   that of the injected store, not inherent in the adapter. The header's
   `source_doc_id`/UUID description differs from this implementation. The
   bundle writes graph → vector → document, attempts every configured sink once,
   and reports partial outcomes without rollback.

   The filesystem manager's explicit workflow-publication option can publish
   through that adapter into a `VectorIndexManager` that the host has already
   initialized with `initScoped()` and a complete `VectorGenerationContract`.
   This is an explicit configuration boundary, not connector-level scope
   discovery: the host supplies the persistent adapter and matching trusted
   tenant/collection context, and chunk IDs remain logical primary keys only.
   Focused integration coverage proves the scoped v2 key, absence of the legacy
   `vec:` key, exact ownership, and search after manager destruction, database
   reopen and rebuild. It does not add `main_server` construction, route other
   connectors, or make source-row/vector publication atomic.
   Identity, version, scope and required-writer assumptions are tracked in
   [ING-FLOW-03](ROADMAP.md#functional-pipeline-contracts-proposed-refinements);
   underlying content publication is tracked by the
   [content roadmap](../content/ROADMAP.md).

**Retry and ownership.** The manager quarantines only fatal errors, creating
in-memory entries from error details without populating raw payload. The
[admin retry](ingestion_manager.cpp) assumes success when a payload exists but
no injected test write function exists; without payload it removes the entry,
reruns the source and returns true without inspecting the result. Neither is
evidence of sink commit. Parallel `ingestAll` submits source waves and shares
the callback, which must tolerate concurrent calls; source configuration is
copied per run and pause does not stop that run. Quarantine, callback and
per-run coordinator manager lifetime and configurable backpressure/cancellation
are the separate [ING-FLOW-04](ROADMAP.md#functional-pipeline-contracts-proposed-refinements)
follow-up. No global provider base, data bus or universal result envelope is
required by these proposed fixes.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Caller
    participant Manager as IngestionManager
    participant Connector as Selected connector
    Caller->>Manager: ingestSource(source)
    Manager->>Connector: execute configured source
    Connector-->>Manager: source outcome
    Manager-->>Caller: ingestion report
```

**Kurzinterpretation:** This sequence shows the per-source dispatch boundary.
Workflow execution, sink writes, and coordinator behavior are optional or
separate paths; a returned report alone does not establish persistence.

## Fehlerpfade und Resilienz

- invalid input/schema/connectors fail with explicit structured outcomes.
- reports can contain partial success and must be checked per source.
- admin control is in-process; caller owns network exposure and authorization.
- the default coordinator stores are not durable or shared across processes.

## Evidence

Verified against `include/ingestion/ingestion_manager.h`,
`include/ingestion/ingestion_coordinator.h`,
`include/ingestion/workflow_engine.h`, `include/ingestion/ingestion_sinks.h`,
`src/ingestion/ingestion_manager.cpp`, and
`src/ingestion/ingestion_coordinator.cpp`, plus the RAG bridge and chunk
embedding call paths described above. Focused behavior tests are registered
through `tests/ingestion/CMakeLists.txt`; see [`MODULE_GUIDE.md`](./MODULE_GUIDE.md).

## Nicht-Ziele

- This architecture page does not certify durability, end-to-end atomicity,
  production capacity, or shared multi-host checkpoint behavior.
- It does not claim that every successful report resulted in persisted data.
- It does not generalize the source-backed RAG call path to every server or
  ingestion integration.

## Verweise

- [Module README](README.md) · [API contract](API.md) ·
  [Implementation notes](IMPLEMENTATION.md) · [Module guide](MODULE_GUIDE.md)
- [`ingestion_manager.h`](../../include/ingestion/ingestion_manager.h) ·
  [`ingestion_coordinator.h`](../../include/ingestion/ingestion_coordinator.h) ·
  [`workflow_engine.h`](../../include/ingestion/workflow_engine.h) ·
  [`ingestion_sinks.h`](../../include/ingestion/ingestion_sinks.h)
- Focused behavior tests are registered through
  [`tests/ingestion/CMakeLists.txt`](../../tests/ingestion/CMakeLists.txt).