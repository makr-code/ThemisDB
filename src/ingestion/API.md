---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Ingestion API Contract

## Purpose and scope

This page is for C++ clients and module developers integrating the public
ingestion interfaces. The declarations in
[`include/ingestion/`](../../include/ingestion/) define the API; internal
implementation details in `src/ingestion/` may change independently.

## Main entry points

| Interface | Header | Contract |
|---|---|---|
| `IngestionBuilder` | [`ingestion_manager.h`](../../include/ingestion/ingestion_manager.h) | Configure sources and manager options, then call `build()`. |
| `IngestionManager` | same | Register/reconfigure sources, run `ingestSource()` or `ingestAll()`, configure validation, retries, rate limits, dry-run, checkpoints, and filesystem workflow publication. |
| `ISourceConnector` | same | Initialize, report availability/count, ingest to a collection, and optionally accept a document validator. |
| `IngestionAdminApi` | same | In-process source status/control and quarantine management; it does not itself provide an HTTP server or authorization layer. |
| `WorkflowEngine` | [`workflow_engine.h`](../../include/ingestion/workflow_engine.h) | Load profiles and execute ordered steps against `ExtractionContext`. |
| `IngestionCoordinator` | [`ingestion_coordinator.h`](../../include/ingestion/ingestion_coordinator.h) | Assign source work to worker nodes and aggregate partial reports. |
| Sink interfaces | [`ingestion_sinks.h`](../../include/ingestion/ingestion_sinks.h) | Write graph entities/relations, vectors, or documents through injected adapters. |

### Cross-sink publication

`IngestionSinkBundle::writeAll()` attempts each configured graph, vector, and
document sink at most once, in that order. A null sink is skipped; an empty
chunk list skips the vector sink. It never retries inside the call.

The operation is not a cross-sink transaction. A sink failure is returned, but
later configured sinks are still attempted and earlier successful writes are
not rolled back. The error retains the first failing sink's error code and
reports the graph/vector/document outcome for every configured or skipped sink.
Backend error text is truncated to 256 bytes per sink so the aggregate remains
bounded before being returned.
If no sink is applicable—for example, every sink is null—the call fails
instead of reporting a successful no-op.
Callers must treat a failure as potentially partial and reconcile using the
backend-specific source, chunk, and document identities.

### Persistent vector sink source rows

`VectorIndexSinkAdapter` requires both a `VectorIndexManager` and a
`SecondaryIndexManager` backed by the same RocksDB database used by retrieval.
Every write requires a `VectorWriteContext` carrying the operation's
authoritative tenant and explicit target collection. RAG, content-toolbox, and
`IngestionSinkBundle` paths pass this context separately from record metadata;
the persistent adapter rejects missing or invalid context before source or
vector writes. It encodes the existing TVOWN v1 tuple with the actual
`BaseEntity` primary key and stores it in the `vector_ownership` field of the
same entity blob as the embedding. This guarantees atomic value-level persistence for this adapter path, not by
itself collection-bounded ANN search. When supplied a `VectorIndexManager`
initialized with `initScoped()` for the same tenant and collection, the
manager writes to its versioned namespace and validates the TVOWN tuple during
startup/rebuild. The adapter does not choose or authenticate that scope; the
host must select the matching manager and supply trusted context. With an
unscoped manager, the adapter continues to use its configured vector-index
object name plus `VectorRecord::chunk_id`; TVOWN does not namespace that key,
so reusing it across owner contexts can replace the existing vector entity and
source row.

For each record, the adapter writes the vector entity first and then upserts
its non-empty chunk text and source-file SHA-256 under the exact
`VectorRecord::chunk_id` in `ingestion_sources`. This ordering lets the vector
manager's persisted ownership guard reject a cross-owner update before it can
replace the existing source row. If the vector write fails, the source row is
unchanged. If the subsequent source write fails, the vector is already
committed and the adapter returns an error; these writes are not atomic.
`RAGProvider` rejects vector chunks whose exact source row is missing or whose
`source_file_id` does not match the vector's source reference. Other vector
consumers do not inherit that check, so callers must treat the error as partial
publication and reconcile it. The adapter's `vectorCount()` and
`findByChunkId()` reflect the vector already committed in this partial case;
they do not imply that source text was materialized. This requires the adapter
to use the shared secondary index manager and pass the operation context on
every vector write.

For filesystem sources, the manager can be explicitly configured with
`configureFilesystemWorkflowPublication(engine, sinks, context)`. It passes
the connector's extracted text and raw-file SHA-256 identity into the workflow,
then publishes the resulting non-empty vector records through the configured
`IngestionSinkBundle`. A configured vector route requires an
`IPersistentVectorWriter`; non-persistent writers such as
`InMemoryVectorWriter` are rejected. Dry-run mode scans and extracts without
invoking the workflow publication callback or writing to configured sinks.
The route also requires
a structurally valid host-supplied tenant and collection, and an exact match
between `context.collection` and the manager target collection. Missing/invalid
configuration fails closed; it is not reconstructed from `SourceConfig`,
source IDs, file paths, chunk IDs, vector index names, or defaults. Empty
extraction, workflow output without vectors, and sink failure do not increment
the processed count. Sink failure can still leave partial writes from other
configured sinks because the bundle is not transactional.

The generic connector-only filesystem route remains extraction/counting only;
it must not be interpreted as persisted data. Other connector types are not
wired to this publication API in this bounded slice. The vector adapter itself
does not read owner values from `VectorRecord::metadata`, `chunk_id`, or the
vector index name.
`test_ingestion_filesystem_workflow_publication` verifies that the bounded
filesystem workflow can use a `VectorIndexSinkAdapter` backed by a matching
`initScoped()` manager, then recover and search its vector after reopening the
manager. This does not establish automatic `main_server` routing or scoped
publication for other connectors.

## Inputs, outputs, and defaults

`SourceConfig` identifies a source with `source_id`, `SourceType`, `location`,
priority, enabled state, and connector-specific string options. The builder's
target collection defaults to `legal_documents`; the manager can change it with
`setTargetCollection()`. Retry defaults are three attempts, 500 ms initial
delay, 2x backoff, 30 s maximum delay and request timeout, and five quarantine
retries. `RateLimitConfig` is disabled by default; zero request/byte limits mean
unlimited. These defaults are API defaults, not a production capacity profile.

`ingestSource()` returns `IngestionStats`; `ingestAll()` returns
`IngestionReport`. Check per-source processed/failed counts, structured errors,
correlation ID, timing, and quarantine contents. A report can represent partial
success and should not be treated as an all-or-nothing transaction across
sources.

For schema validation, `SchemaConfig` may enforce content length, a content
pattern, and JSON field constraints. Non-JSON content skips field-level checks.
With `reject_invalid=true`, invalid items count as failures and are eligible for
quarantine. Dry-run mode suppresses writes. `previewSource()` returns up to 100
sample documents and does not write them; protect preview results as source
content.

## Durability, errors, and compatibility

[`ingestion_api_contract.h`](../../include/ingestion/ingestion_api_contract.h)
declares the frozen v1.x write-path requirements: validate before
acknowledgement, report buffer-full explicitly, and make batch commits atomic.
Concrete caller paths must be checked against the selected persistence backend;
do not infer a quorum or WAL guarantee solely from the API declaration.

`ingestion_manager.h`, `ingestion_api_contract.h`, and
`ingestion_error_contract.h` each declare `themis::ingestion::IngestionErrorCode`.
The declarations differ and cannot coexist in one translation unit without a
redeclaration conflict. This is a source-contract inconsistency, not three
interchangeable error-code sets; inspect the include graph and use only the
header required by the current interface until the declarations are reconciled.
Preserve the error context and source ID when translating errors.

## Integration constraints

- Authenticate and authorize callers before exposing admin methods. The
  in-process `IngestionAdminApi` is a control wrapper, not an HTTP auth system.
- Keep secrets out of source option dumps; use `sanitizeOptions()` when logging
  options (see [`TRUST.md`](./TRUST.md)).
- Verify that the chosen path actually invokes a sink before treating a
  successful report as persisted data. The generic connector-only filesystem
  route reports extraction/counting only; sink publication requires explicit
  `configureFilesystemWorkflowPublication()` configuration.
- Set finite connector limits where the relevant connector uses `0` as unlimited
  (`max_pages`, `max_messages`, or `max_keys`).
- For shared or multi-host resume behavior, inject durable shared checkpoint and
  leader-election implementations; the in-process defaults do not coordinate
  separate processes.

## Minimal usage

```cpp
using namespace themis::ingestion;

auto manager = IngestionBuilder("rocksdb://./data")
    .withFilesystemSource("manuals", "/srv/manuals",
                          {{"extensions", ".txt,.md"}, {"recursive", "true"}})
    .withRetryConfig({.max_attempts = 3, .initial_delay_ms = 500.0,
                      .backoff_factor = 2.0})
    .withTargetCollection("manual_documents")
    .build();

const auto report = manager->ingestAll();
```

The example follows the builder interface in `ingestion_manager.h`; deployment
configuration, authorization, checkpoint policy, and sink wiring remain the
caller's responsibility.

> Exact model backend not verifiable from final document text alone.
