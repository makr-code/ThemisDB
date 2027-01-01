---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-30
Status: review
Source_Level: level 1
SOT_Domain: architecture-governance
Canonical_Sources: include/process/*.h; src/process/*.cpp; tests/process/CMakeLists.txt; benchmarks/process/CMakeLists.txt; src/process/API.md; src/process/IMPLEMENTATION.md
Related_Issue: "#7368"
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
---

# Process Module Architecture

**Purpose:** Source-checked orientation to the module's current components. This is a summary, not an exhaustive component inventory or a deployment-readiness statement.

**AI provenance:** Exact model backend not verifiable from final document text alone.

## Kontext

The process module owns model import/storage, process graph context retrieval,
linking, and integration contracts. It does not own general workflow execution
or claim deployment readiness from source presence alone.

## Komponenten

The process module includes process-model storage/import/export, runtime graph-context retrieval, process-object linking, format-specific serializers/importers, analytics helpers, and integration contracts. `ProcessModelManager::deployToEngine()` bridges stored models to `ProcessGraphManager`; this is an integration surface, not a claim that this module owns a general workflow orchestration service.

The public declarations in [`include/process/`](../../include/process/) and their implementations under this directory define the supported surfaces. The files below are examples of current components, not a finite inventory:

| Concern | Source evidence |
|---|---|
| Model lifecycle and optional search integrations | [`process_model_manager.h`](../../include/process/process_model_manager.h), `process_model_manager.cpp` |
| Graph and iterative retrieval | [`process_graph_rag.h`](../../include/process/process_graph_rag.h), [`process_agentic_rag.h`](../../include/process/process_agentic_rag.h), [`process_light_retriever.h`](../../include/process/process_light_retriever.h) |
| External orchestration profiles | [`process_orchestration_registry.h`](../../include/process/process_orchestration_registry.h), `process_orchestration_registry.cpp` |
| Diagnostics and audit/telemetry contracts | [`process_diagnostics.h`](../../include/process/process_diagnostics.h), [`process_diagnostics_api.h`](../../include/process/process_diagnostics_api.h), [`process_audit_logger.h`](../../include/process/process_audit_logger.h), [`process_telemetry_contract.h`](../../include/process/process_telemetry_contract.h) |
| Federation and conflict-resolution surfaces | `federation_consensus_manager.cpp`, `federation_replica_manager.cpp`, `process_conflict_resolver.cpp`; corresponding declarations under `include/process/` |

## Schnittstellen

- [`ProcessModelManager`](../../include/process/process_model_manager.h) manages model records and optional caller-wired search integrations.
- [`ProcessGraphRag`](../../include/process/process_graph_rag.h) builds context from an instance, model, and available linked data.
- [`ProcessLightRetriever`](../../include/process/process_light_retriever.h) routes LOCAL/GLOBAL/AUTO requests and returns bounded context.
- [`ProcessOrchestrationRegistry`](../../include/process/process_orchestration_registry.h) persists external orchestration profiles separately from model lifecycle.

## Provider / consumer boundary

- **Provides:** [`ProcessModelManager`](../../include/process/process_model_manager.h) exposes model lifecycle and is constructed by [`process_community_detector.cpp`](process_community_detector.cpp); [`ProcessLightRetriever`](../../include/process/process_light_retriever.h) returns context, effective mode and degradation information to callers including focused tests. Separately, [`process_agentic_rag.cpp`](process_agentic_rag.cpp) consumes `ProcessGraphRag`, not the light retriever. These are not evidence of a published server endpoint.
- **Consumes:** the manager borrows RocksDB and may use caller-wired search integrations; the light retriever borrows RocksDB, `ProcessGraphRag` and `ProcessCommunityDetector`, which must outlive it. Graph deployment connects to `ProcessGraphManager` in [`process_model_manager.cpp`](process_model_manager.cpp). Output limits do not bound all work performed by dependencies; configure limits before concurrent retrieval.
- **Contract:** fallback from GLOBAL to LOCAL, truncated output and soft timeout are observable, but synchronous calls are not cancelled. Profile activation comprises separate writes and may leave partial state. Process identifiers and retrieved attachments are not authenticated tenant context: the calling integration must authorize model, instance and attachment access before exposing results. Audit/telemetry implementations do not establish durable audit or external collector delivery. [`conflict_resolution_plugin.h`](../../include/process/conflict_resolution_plugin.h) declares a registry; declaration alone does not establish dynamic plugin loading, artifact trust, isolation or per-operation authorization.
- **Target (proposed):** keep direct typed dependencies; verify the conflict callback timeout and lifetime separately from retrieval budgets in the [roadmap](ROADMAP.md#planned-features). [`test_process_light_retriever.cpp`](../../tests/process/test_process_light_retriever.cpp) exercises the real class; [`test_process_retriever_edge_focused.cpp`](../../tests/process/test_process_retriever_edge_focused.cpp) contains simulated timeout paths. [Test registration](../../tests/process/CMakeLists.txt) is not execution evidence.

## Datenfluss

1. Import or caller-provided records are validated and stored by `ProcessModelManager`; format importers construct normalized graphs. Optional embedder and index integrations are caller-wired.
2. Runtime graph retrieval combines instance/model data and, where requested and available, link and similarity evidence.
3. `ProcessLightRetriever` selects LOCAL/GLOBAL/AUTO; GLOBAL can fall back to LOCAL when community reports are unavailable. It caps output bytes, GLOBAL report count, LOCAL prompt lines, and LOCAL traversal depth, and reports elapsed time and returned bytes. Timeout detection follows synchronous calls and does not provide cancellation; see [`IMPLEMENTATION.md`](IMPLEMENTATION.md).
4. `ProcessOrchestrationRegistry` stores profile revisions and an active-domain pointer separately. Activation/rollback comprise multiple writes, with no transactional guarantee stated by the API.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Caller
    participant Retriever as ProcessLightRetriever
    participant Graph as ProcessGraphRag
    participant Store as RocksDB
    Caller->>Retriever: retrieve(query, instance, mode)
    Retriever->>Store: resolve model and communities
    alt usable community reports
        Retriever-->>Caller: bounded GLOBAL context
    else no reports or LOCAL mode
        Retriever->>Graph: retrieve with clamped depth
        Graph-->>Retriever: process prompt
        Retriever-->>Caller: bounded LOCAL context
    end
```

Kurzinterpretation: the façade selects persisted reports or graph retrieval,
then applies output limits; synchronous dependencies are not preempted by the
soft timeout check.

## Source-traced model, instance and mining boundaries

The following are three bounded source paths, not an assertion that all are
wired together in a deployment. The process module owns model import,
retrieval and linking; the separate index-owned `ProcessGraphManager` has
instance/token mutation operations. It is not evidence that the process module
is a general workflow orchestration service.

1. **Import → model → deployed graph.** In
   [`process_model_manager.cpp`](process_model_manager.cpp), BPMN/EPK/ARIS
   imports parse into `ProcessNodeInfo` and `ProcessEdgeInfo` then save a
   `ProcessModelRecord`. The JSON document at `proc:def:<model-id>` contains
   `id`, semantic `version`, integer `revision`, state, raw payload and
   `normalized` (`process_id`, name, domain, notation, `nodes[]` and
   `edges[]`). Nodes use `id`, `name`, `type`, `notation` and optional
   metadata/timeout; edges use `id`, `from`, `to`, `type`, `condition`.
   Times are system-clock milliseconds. On replacement, save writes the
   previous document at `proc:def:<id>:rev:<revision>` before the new current
   JSON; the previous write is unchecked. Model validation checks nonempty
   unique node IDs and edge endpoints when nodes exist, but does not establish
   unique edge IDs. The identifier delimiters are concatenated without an
   escaping contract.    Search integrations are separate, best-effort writes. When an
   `InvertedIndex` is supplied, `setInvertedIndex()` creates metadata if it is
   absent but does not backfill existing process models. `save()` persists the
   process record before indexing derived text; an index error is logged while
   model save still returns success. `search()` ignores the index `Status` and
   can present a failed or incomplete search as an ordinary result, including
   an empty result. `remove()` deindexes and then calls `save()` on the ARCHIVED
   record, whose save path indexes its text again. No production host call to
   the optional setter was established
   in this source trace. `InvertedIndex` shares key families with
   `SecondaryIndexManager` but uses separate metadata, reverse-key and
   non-transactional mutation behavior; do not assume the implementations can
   safely share one logical namespace.
   `remove()` deindexes then calls `save()` on an ARCHIVED record, which may
   reindex it; `list()` scans revision documents as well as current records.
   Save is read-then-write, not a transaction or cross-manager revision CAS.
   These results are source observations, not restart or concurrency tests.

   Explicit `deployToEngine()` separately registers `process:def:<id>` and
   writes `BaseEntity` node/edge records at `process:node:<id>:<node>` and
   `process:edge:<id>:<edge>`, through
   [`process_graph.cpp`](../index/process_graph.cpp). It copies a subset of
   normalized attributes; it neither clears old nodes/edges on redeployment nor
   atomically publishes the graph. `undeployFromEngine()` currently logs and
   returns success without removing anything. An existing instance stores a
   process ID, not a model revision; GraphRAG loads the latest model record,
   while token advancement reads the separately deployed graph. Thus changed
   or archived model data can differ from the graph used by an existing
   instance. See [PROC-FLOW-01](ROADMAP.md#process-functional-contract-follow-ups)
   and existing [graph mutation work](../graph/ROADMAP.md#edge-mutation-and-traversal-contract);
   these process keys are not the generic graph edge index.

2. **Start/mutate instance → retrieval and compliance.**
   [`HttpServer`](../server/http_server.cpp) constructs a shared
   `ProcessGraphManager` and supplies it to `BpmnApiHandler`; that handler's
   start, task-complete and instance-read routes call the index-owned manager.
   The handler's access check uses scopes, not the action/resource parameters;
   this is not evidence of tenant/resource authorization.
   `startProcess()` picks the first scanned START_EVENT or EPK EVENT and writes
   `process:instance:<instance-id>` as a `BaseEntity` with `process_id`,
   state, start milliseconds and JSON-string variables, then independently
   writes `process:token:<instance-id>:<token-id>` with current node, state,
   visited-node JSON and per-node last-visit timestamps. A token write failure
   can leave the instance record. `completeTask()` merges output into a loaded
   token, but `advanceToken()` reloads the instance before advancing; token
   variables are not restored by that read, and the final token write is
   unchecked. A visit map retains only the latest time per node, not an ordered
   event log. Instance reads scan tokens and return a
   status plus an owned `ProcessInstance`; GraphRAG then loads model JSON,
   does undirected subgraph BFS or PPR, reads linker attachments/required
   documents and returns an owned `ProcessRagContext` and prompt; its generated
   knowledge graph is a returned in-memory node/edge value, not a persisted
   graph publication. Visited
   nodes in the context are sorted/deduplicated, not a trace. The manager,
   linker and GraphRAG borrow the DB/dependencies, which must outlive them.
   Caller-constructed fixtures demonstrate the composition
   ([`test_process_module.cpp`](../../tests/process/test_process_module.cpp));
   no production host registration of this full GraphRAG composition is
   established by these sources.

   GLOBAL light retrieval and variable-Jaccard similar-case fallback instead
   read JSON `proc:inst:<instance-id>` with `model_id` or
   `process_definition_id`, not the manager's `process:instance:` BaseEntity.
   The light-retriever fixture explicitly writes this separate record
   ([test](../../tests/process/test_process_light_retriever.cpp)); a manager
   start alone does not write it. Optional completion embeddings use
   `proc:inst_emb:<instance-id>`. Communities are persisted by model ID, not
   revision, and persistence does not remove older community keys. Also,
   `buildKnowledgeGraph()` reads `node_type`/`edge_type` whereas import writes
   `type`, so imported node types are empty and edge relation defaults may
   replace imported semantics. See [PROC-FLOW-02](ROADMAP.md#process-functional-contract-follow-ups).

   [`ProcessLinker`](process_linker.cpp) stores required-document JSON at
   `proc:req_doc:<model>:<node>:<type>` and attachment JSON at
   `proc:attach:<instance>:<object>`; matching uses node ID and attachment
   `metadata.doc_type`, not validation of the object or its schema. Missing
   or malformed model/requirement data can become empty input, yet
   [`checkCompliance`](process_graph_rag.cpp) treats absent model SLA and
   empty missing-document lists as passing checks. Its boolean/score therefore
   is not proof of complete evidence or legal conformance. See
   [PROC-FLOW-03](ROADMAP.md#process-functional-contract-follow-ups).

3. **Collection events → analytics mining → saved model.**
   [`ProcessMining`](../../include/analytics/process_mining.h) borrows the DB.
   Its native [`extractEventLog`](../analytics/process_mining.cpp) scans
   canonical `rel:<collection>:` `BaseEntity` values and needs string case ID and activity
   plus integer timestamp milliseconds selected by `EventLogConfig`; resource
   and lifecycle are optional strings. It groups by case, stable-sorts by
   timestamp (ties retain scan order), and derives activity-sequence variants.
   An event has no event ID or model revision; missing fields and malformed
   documents are skipped and reported as aggregate completeness counts. Its
   discovery and
   conformance APIs consume owned `EventLog`/`DiscoveredProcess` values;
   conformance maps node IDs to names and compares event activities to names.
   `saveAsProcessDefinition` writes BaseEntity records under
   `_process_definitions:`, `_process_nodes:` and `_process_edges:`, not
   `proc:def:` JSON or the deployed `process:*` keys. Node/edge writes are
   unchecked and no cleanup is performed on replacement. Consequently this
   successful save alone does not supply the process manager or deployed
   graph. Linux and Windows use the same native mining implementation;
   configured AQL execution and authorization evidence are tracked by
   [analytics](../analytics/ROADMAP.md#in-progress). The specific cross-owner
   model handoff is [PROC-FLOW-04](ROADMAP.md#process-functional-contract-follow-ups).

**Resource and lifecycle caveat:** Output and depth limits in light retrieval
do not bound adjacency construction, full community/instance scans,
per-node attachment scans, or all similar-case work; timeout is checked only
after synchronous calls and no cancellation is propagated. Configuration
mutation must not race retrieval. No latency, release, cancellation, crash,
or performance result is implied by source or test registration.

The audit and federation components have source implementations, but source presence does not establish production readiness. In particular, audit storage/patch operations and telemetry export contain simplified behavior, and federation sources identify themselves as alpha/core implementation. Consult the current code and tests before relying on advertised design targets.

## Fehlerpfade und Resilienz

- Invalid or malformed process data is handled through operation results and diagnostics; exact failure behavior is operation-specific.
- GLOBAL light retrieval may fall back to LOCAL when community reports are unavailable. Callers should inspect the effective mode.
- Profile activation and rollback span separate persistence writes. A failed operation may require inspection of the stored profile and active-domain pointer; there is no transaction guarantee.
- `ProcessLightRetriever` can mark retrieval degraded when a cap is reached. A timeout is reported after synchronous dependencies return and does not preempt them.

## Nicht-Ziele

- The process module does not own a general workflow execution service.
- Source or contract presence does not establish production maturity, external service configuration, or successful release evidence.

## Build and validation ownership

- Tests are discovered/registered by [`tests/process/CMakeLists.txt`](../../tests/process/CMakeLists.txt), which globs `test_*.cpp`; there is no `src/process/CMakeLists.txt`.
- Process benchmarks are conditionally registered by [`benchmarks/process/CMakeLists.txt`](../../benchmarks/process/CMakeLists.txt) when `THEMIS_BUILD_BENCHMARKS` is enabled. The registered set is not identical to every `bench_*.cpp` file in the directory.
- Neither registration is evidence that a target was built or passed. See the [API guide](API.md), [implementation notes](IMPLEMENTATION.md), and current registration files for validation scope.

## Verweise

[Module overview](README.md) · [API guide](API.md) · [Implementation notes](IMPLEMENTATION.md) · [Governance](../../DOCUMENTATION_GOVERNANCE.md)
