---
Author: "ThemisDB Team"
Created: "2026-10-18"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Architecture — Document Module

<!-- Status: current | source review: 2026-11-19 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The module is header-first. Its public contracts are in `include/document/`; the only module-local `.cpp` implementation is `src/document/round_trip_editor.cpp`. Reference implementations use in-memory state. `IDocumentStore` is an abstraction that callers may implement; this module does not bind it to a particular durable storage engine.

## Komponenten

| Plane | Implementation evidence | Behavior |
|---|---|---|
| Store and manager | `document_store.h`, `document_manager.h` | Collection/ID operations; in-memory reference store is mutex-protected; manager dispatches lifecycle hooks |
| Lifecycle and schema | `document_lifecycle.h`, `document_schema_evolution.h` | Synchronous hook callbacks; schema registration, sealing, and validation against field descriptors |
| Diff and merge | `document_diff_merge.h` | Loads documents through `IDocumentStore`; reports field changes and supports `OURS_WINS`, `THEIRS_WINS`, and `FAIL` |
| Exchange | `xdomea_connector.h` | XDOMEA import/export and repository operations; in-memory XML handling is not XSD validation |
| Round-trip snapshots | `round_trip_editor.h`, `round_trip_editor.cpp` | Stores relay/index records through `IDocumentStore`; propagates store errors |
| Diagnostics and entity helpers | `document_diagnostics.h`, `encrypted_entities.h`, `document_manager.h` | Classifies/formats error codes; in-memory re-encryption records a key ID but does not transform stored bytes |

## Schnittstellen

### Provider / consumer boundary

**Provides:** [`IDocumentStore`](../../include/document/document_store.h)
defines a caller-implemented document persistence interface; the in-memory
implementation is a reference implementation, not a durable backend.
[`StoreBackedRoundTripEditor`](round_trip_editor.cpp) and
[`InMemoryDocumentDiffMerge`](../../include/document/document_diff_merge.h)
consume a borrowed store reference. Ingestion's optional
[`DocumentStoreSinkAdapter`](../ingestion/ingestion_sinks.cpp) holds a shared
store; RAG's relay simulator can consume a borrowed round-trip editor. The
inspected source does not establish a server composition of either consumer
with a durable document store.

**Consumes:** The supplying owner keeps the store alive and determines its
thread safety and durability. Round-trip propagates store errors as `Result`;
diff/merge maps even store read errors to `ERR_DOC_DIFF_NOT_FOUND`;
in-memory schema checks are explicit and are not automatically attached to
writes. Authorization, encryption and recovery are integration obligations.
[Focused tests](../../tests/document/) are definitions, not proof of a
deployed durable backend.

**Target:** Agree on durable integration, validation, identity and security
ownership before changing contracts; see
[document contract follow-up](ROADMAP.md#document-contract-follow-up).

`IDocumentStore` is the persistence boundary used by store-backed diff/merge and round-trip code. `IDocumentSchemaEvolution::validate()` checks a document against one registered schema version. Lifecycle hooks are synchronous, and their methods are declared `noexcept`. Shared utility/error and encryption types are dependencies, not document-owned integrations.

## Datenfluss

A caller selects the registry key and explicitly submits a document to schema validation. The registry does not infer migrations or run as part of storage writes. For object bodies, validation returns a report containing any required-field or declared-type violations; an invalid structure or unregistered version returns an error.

### Implemented document chains and storage boundary

1. **Manager → reference store → read.** `InMemoryDocumentManager::create`
   sends before/after hooks around its private `InMemoryDocumentStore::put`;
   `get` returns the stored body, `update` replaces the whole JSON body (not a
   patch), and `remove` erases it. A record is `(id, collection_id, body,
   created_at, updated_at)`: the store uses `collection + ":" + id` as an
   in-memory map key, rejects empty IDs and duplicate inserts, timestamps a
   successful put, and overwrites `updated_at` on update. Missing get is a
   successful empty optional, missing update is an error, and absent removal
   succeeds. It accepts arbitrary JSON including null and scalar values. No
   schema version, table or tenant is stored in this record or interface;
   collection is caller-provided, not an authorization boundary. Neither
   manager nor store invokes validation, serializes to RocksDB, or publishes
   secondary indexes. A supplied implementation may behave differently: the
   interface does not specify those atomicity or durability properties.
   [`document_manager.h`](../../include/document/document_manager.h) and
   [`document_store.h`](../../include/document/document_store.h) own this path.

2. **Ingestion → optional document sink → store read.**
   `IngestionSinkBundle::writeAll` calls graph, vector, then document sinks
   sequentially. `DocumentStoreSinkAdapter` converts an ingestion
   `BaseEntitySet` into JSON with `source_file_id`, `quality_score`, and
   `nodes`, `edges`, `chunks` arrays; node/edge enum values are integers and
   embeddings/properties/provenance are embedded in the body. It puts
   `ingested-<source_file_id>` in the caller's collection, or a steady-clock
   derived ID if source ID is empty; on already-exists it separately updates
   the full body. Its count is successful calls, not distinct stored documents.
   The concrete consumer in
   [`test_ingestion_legal_domain.cpp`](../../tests/ingestion/test_ingestion_legal_domain.cpp)
   explicitly injects an in-memory store and reads it back; inspected production
   source defines the adapter/bundle but did not show their composition or a
   RocksDB `IDocumentStore` implementation. A graph/vector write can already
   have succeeded when a later document write fails; no shared commit is
   provided by `writeAll`. Re-ingestion/retry is not atomic across the sinks.

3. **Optional RAG relay → editor → store → snapshot read.**
   An explicitly configured `AgenticRAG` relay guard invokes
   `RoundTripSimulator::run`; the simulator uses an optionally supplied editor.
   [`round_trip_editor.cpp`](round_trip_editor.cpp) puts a record under
   default collection `delegate_round_trip` with ID
   `<relay_id>:<interaction_index padded to at least 10 digits>`. Its JSON body
   has `relay_id`, `interaction_index`, `instruction`, `document` (a string,
   not parsed JSON) and `created_at_ms`; `loadInteraction` gets that key and
   reads the first four fields, using defaults for missing fields. Wrong-typed
   JSON fields may throw rather than returning a `Result` error.
   `countSnapshots` lists the whole collection and counts IDs with prefix
   `<relay_id>:`. A test supplies an in-memory store/editor; an enabled guard
   is not evidence that production config wires persistence. The simulator
   continues after returned write errors and counts them in
   `persistence_write_failures`; earlier writes are not rolled back.

The RocksDB-facing, indexed generic entity path belongs to storage/index and
its HTTP/query integrations, not this `IDocumentStore` reference layer.
`BaseEntity` has its own JSON/binary representation and
`SecondaryIndexManager` owns its indexed mutation path; no mapping from a
`DocumentRecord` or ingestion document body to that path is established here.
Separately, query's registered `DOCUMENT(collection,key)` delegates to a
`FunctionContext` loader, not to `IDocumentStore`. The inspected
[`LetEvaluator`](../query/let_evaluator.cpp) constructs a context without
setting that loader; this path reports “Document loader not configured”.
Registration alone does not establish a production document-query integration.

### Validation, concurrency and failure semantics

`InMemoryDocumentSchemaEvolution` is a separately owned mutex-protected,
in-memory map keyed only by an explicitly supplied `uint32_t` version; `0` is
valid, seal prevents further registration, and restart loses this registry.
It checks only top-level declared required/type rules: absent required fields
violate; a present null passes `ANY` but mismatches other declared types;
unknown fields pass and defaults are not applied. JSON object/array contents
are not recursively validated. Records do not carry the version, and neither
write nor read chooses or migrates one. A successful `Result<ValidationReport>`
can still contain violations.

The reference store serializes each individual operation with its own mutex,
not a multi-operation read/modify/write or a transaction across validation,
hooks, document and indexes. Hooks are borrowed pointers invoked under a shared
hook lock; owner lifetime and callback reentrancy matter. `afterDelete` is
called even after a storage error and is not a commit notification. Diff/merge
reads records separately and does not persist its result or ensure one snapshot.
In its three-way object merge, an absent field is represented by JSON null for
value comparison: deletion versus setting null can be treated as equal; a
winning deletion in a conflict writes null rather than erasing. A non-object
diff is empty and non-object merge returns ours. For concrete remediation and
fault/restart cases, see [DOC-CONTRACT-01–04](ROADMAP.md#document-contract-follow-up).

List/count scan the entire reference-store map under its mutex, and relay count
materializes the collection's IDs before prefix filtering. JSON copies and
embedding arrays in the ingestion document add size-dependent work. These are
source-based scaling risks, not measured performance claims; configurable,
observable limits belong to any selected integration.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    actor Caller
    participant Registry as InMemoryDocumentSchemaEvolution
    Caller->>Registry: validate(document_id, body, version)
    Registry->>Registry: Find registered version
    alt Version is not registered
        Registry-->>Caller: ERR_DOC_SCHEMA_VERSION_NOT_FOUND
    else Version is registered
        Registry->>Registry: Check body is a JSON object
        alt Body is not an object
            Registry-->>Caller: ERR_DOC_VALIDATION_ABORTED
        else Body is an object
            Registry->>Registry: Check required fields and declared types
            Registry-->>Caller: ValidationReport (may contain violations)
        end
    end
```

**Kurzinterpretation:** Version lookup precedes body validation; successful object validation returns a report, while missing versions and non-object bodies fail with explicit errors.

## Fehlerpfade und Resilienz

- Store/manager, schema, diff/merge, and round-trip APIs expose `Result` return values; absent reads are represented as `std::optional`.
- The in-memory store and schema registry protect their own state with mutexes. The interface does not prescribe thread-safety for third-party `IDocumentStore` implementations.
- Lifecycle hooks are invoked synchronously in registration order. Hook methods are declared `noexcept`; `afterDelete` is dispatched even when store removal reports failure.
- `InMemoryDocumentDiffMerge` reports missing documents and merge conflicts through errors. Non-object JSON payloads do not receive field-level diff/merge processing.
- Schema validation rejects non-object JSON with `ERR_DOC_VALIDATION_ABORTED`; schema versions are independently registered keys, with no implicit migration, ordering, retry, fallback, or recovery behavior.
- `ERR_DOC_SCHEMA_TRANSITION_INVALID` is defined in the shared taxonomy, but no transition API or transition check is implemented by this module.
- The module has no degraded-mode contract. Store failures are surfaced through `Result`; an adapter or caller must define observable, bounded recovery behavior rather than assuming it is provided here.

## Nicht-Ziele

- Schema versions are registry keys, not migration steps; the module does not transform documents between versions.
- CRUD and round-trip persistence do not automatically validate schemas.
- In-memory store, manager, and XDOMEA implementations do not provide durable storage or XSD validation.
- Encrypted-entity helpers do not establish encryption of stored document bytes or key rotation.
- The module does not define a retry, fallback, degraded-mode, or recovery policy for callers or adapters.
- The reviewed module sources do not establish a direct metadata-module schema registry, a specific server consumer, or a stable-ABI guarantee.

## Verweise

- [Module README](README.md), [roadmap](ROADMAP.md), [future enhancements](FUTURE_ENHANCEMENTS.md), and [security boundaries](SECURITY.md)
- [Schema contract](../../include/document/document_schema_evolution.h), [round-trip implementation](round_trip_editor.cpp), and [focused tests](../../tests/document/test_document_schema_hardening_focused.cpp)
- [Benchmark release gates](../../benchmarks/document/RELEASE_GATES.md)

## Verification basis

Reviewed the public headers, ingestion and RAG callers, query loader, round-trip
implementation, focused test sources, and CMake definitions. The incremental
developer wiki snapshot dated 2026-11-30 is not verified against the dirty
worktree. This is source-level evidence, not a claim that builds, tests,
benchmarks, a durable adapter or external integrations were executed.