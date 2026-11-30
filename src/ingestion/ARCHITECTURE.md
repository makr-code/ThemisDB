---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-11-30"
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
`writeAll()` is ordered and fail-fast without rollback; default coordinator
checkpoint/leader state is in-process. Pause is not proof of cancellation of
active connector I/O, and shutdown/rollback guarantees depend on the concrete
path. Caller/service owns trusted tenant context, authorization, source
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
`IngestionSinkBundle::writeAll()` is ordered and fail-fast, but the inspected
implementation does not roll back earlier sink writes. These observations
apply to the inspected call paths, not to every ingestion workflow.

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