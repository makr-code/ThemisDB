---
Author: "ThemisDB Team"
Created: "2026-08-02"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/importers/importer_interface.h; include/importers/importers_api_contract.h; src/importers/*.cpp; src/server/import_api_handler.cpp; tools/import_cli.cpp"
Related_Reference: "makr-code/ThemisDB#7353"
---

> Creation-date note: Original creation date is not recorded in the available checkout; the front-matter `Created` date is a metadata placeholder, not independently verified.

> Exact model backend not verifiable from final document text alone.

# Architecture - Importers Module

<!-- Historical validation marker (2026-08-02); not a current audit result. -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · BUILD_STATUS.md -->

## Kontext

The importers module contains connector implementations and shared schema,
conflict, quality, audit, MDM, and specialized ingestion components. Availability
and exact behavior are connector- and build-dependent; the shared interface does
not imply that every connector implements every option.

## Komponenten

- Connectors own source-specific parsing and I/O; destination publication is
  owned by the caller-provided callback or host.
- `ImportApiHandler` and the CLI are separate consumers with different wiring;
  neither establishes production storage publication for every connector.
- Wizard and Debezium paths currently report callback/count activity without
  proving durable storage writes.

## Schnittstellen

**Provides.** [`IImporter`](../../include/importers/importer_interface.h)
exposes synchronous and asynchronous import, stats/errors and cancellation.
[`ImportApiHandler`](../server/import_api_handler.cpp) holds injected
`shared_ptr` importers and calls `importDataAsync`; its MySQL route instead
resolves a registry plugin, and its S3 route uses the injected S3 importer.
These are implemented route paths, not proof of host integration: a search of
`src/` found no construction of `ImportApiHandler`, so route registration and
production availability remain unverified. The PostgreSQL route dereferences
its injected importer without a null guard.
The [`WikipediaIngestionPlugin`](wikipedia_plugin.cpp) owns the Wikipedia pipeline.
The [Wikipedia LLM plugin](../llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp)
does not currently call it: `ingestWikipediaDump()` ignores its inputs and
returns fixed counts. Its reported counts are not ingestion evidence.

**Consumes.** Connectors own their source-specific parsing and I/O; for
example [`FlatFileImporter`](flatfile_importer.cpp) reads local files and
checks the optional permission callback. Parquet depends on `ARROW_ENABLED`
([build configuration](../../cmake/CMakeLists.txt)). Plugin declarations
and registry lookup do not establish that an artifact is installed or loaded.

**Contract.** Callers must supply authorization and tenant-scoped source,
destination and artifact access: omitting `permission_check` is not a denial.
Stats may contain failed or skipped rows; cancellation does not prove rollback.
The server cancellation handler signals its default importer even for a
registered job, and its comment warns that jobs sharing that importer share
cancellation; do not assume per-job or S3/MySQL cancellation isolation.
Flat-file asynchronous work captures `this` in a detached thread while its
destructor only calls `cancel()`; the caller must keep the importer alive until
the future completes. Cancellation alone is not a join. Flat-file capabilities
declare it not thread-safe. The versioned visibility/replay rules remain a
separate declared contract tested with mocks, not live coordinator evidence
([BUILD_STATUS.md](BUILD_STATUS.md),
[test registration](../../tests/importers/CMakeLists.txt)).

**Target (proposed).** Preserve connector-specific typed composition rather
than imposing a common wrapper. The [roadmap](ROADMAP.md) tracks async lifetime
and job-specific cancellation alongside existing capability, security, replay
and representative performance work; no throughput or durability is inferred
from a fixture.

## Datenfluss

The following are implementation observations, not the stronger replay and
visibility rules declared in `importers_api_contract.h`. They cover three
representative paths, not all formats or deployment wiring.

### Flat-file CSV/TSV and JSONL

[`FlatFileImporter::importData`](flatfile_importer.cpp#L264) selects a format,
then takes the configured table name or filename stem and applies
`table_mappings` **before** table filtering. CSV/TSV is read one physical line
at a time: header names are mapped, or `col_0`, ... are generated without a
header; fields are strings and each data row must have exactly the header width.
The parser handles doubled quotes within a line, not quoted multiline records.
Missing or excess fields, duplicate mapped column names, and JSONL mapped-key
collisions produce structured errors instead of silently losing values.
Optional sampled schema detection emits warnings, not typed conversion;
optional UTF-8 checking applies to data lines.
See [CSV parsing and mapping](flatfile_importer.cpp#L717).
JSONL instead parses one JSON **object** per nonempty line and preserves JSON
null, boolean, numeric, string, array and object values; mapped key collisions
are rejected ([JSONL path](flatfile_importer.cpp#L1157)).
The callback receives `(mapped_table, JSON object)`, not a storage key or
tenant. Neither path derives a primary key or persisted version; a host sink
must choose those and tenant isolation explicitly.

The [row callback contract](../../include/importers/importer_interface.h#L279)
is a synchronous boolean continuation, not a commit acknowledgement. A
non-dry-run flat-file import requires that callback; absence is an
`INVALID_CONFIGURATION` failure. Dry-run counts validated rows without calling
a sink. A `false` callback returns before incrementing that row and records
`IMPORT_CANCELLED`; earlier callback side effects remain. Progress is based on
count and an unknown total, not a durable checkpoint; these paths do not
consume `checkpoint_file` or provide source identity/replay coordination. The
loops synchronously wait for a slow callback, but there is no queue budget or
cancellation while a callback blocks.
The [server handler](../server/import_api_handler.cpp#L243) creates options from
JSON and launches an injected importer, but installs no row-writing callback.
This only implies the above behavior **if** that importer is a flat-file
implementation; deployment injection is not established by this inspection.

### SQLite SQL dump

[`SQLiteImporter`](sqlite_importer.cpp#L475) reads a textual dump, stores parsed
`CREATE TABLE` column lists in importer state, and parses `INSERT ... VALUES`
tuples. Explicit insert columns override the remembered list. The callback
receives the original table name and a JSON object with `_type` equal to that
name; column values are strings. SQL `NULL` and an empty string both become
`""`, numerics remain textual, and `X'...'` becomes its hex text rather than
binary ([value parser](sqlite_importer.cpp#L1150)). Table and column mappings,
tenant, destination key and version are not applied by this path. Unrecognized
or absent schema can produce only `_type`; count mismatch is a failed tuple.

The outer reader counts INSERT **statements**, while `imported_records` counts
processed tuples even when no callback is installed; dry-run skips
`parseInsert` entirely. It ignores
`parseInsert`'s return and SQL `BEGIN`, `COMMIT`, and `CREATE INDEX`; a failed
tuple or statement therefore does not imply rollback or prevent later
statements, even with `continue_on_error=false`. Callback `false` sets the
importer's cancellation flag after prior tuples may have been emitted; no
checkpoint or idempotency key is used here
([reader](sqlite_importer.cpp#L643), [tuple loop](sqlite_importer.cpp#L1010)).
No destination transaction or secondary-index effect is established.

### Wikipedia XML pipeline

[`WikipediaIngestionPlugin`](wikipedia_plugin.cpp#L112) passes a dump path as
both source path and source ID and selects full or incremental processing.
The [line-oriented reader](wikipedia_dump_reader.cpp#L25) accumulates a page
block; the [parser](wikipedia_xml_parser.cpp#L64) extracts page ID/title,
namespace, first revision ID/text/timestamp and selected XML entities. Missing
revision ID falls back to page ID; missing SHA1 is replaced by a text checksum.
The [transform](wikipedia_transform.cpp#L292) keys its in-memory page and
revision maps by their numeric IDs, emits JSON page, revision, link, category
and redirect rows, and uses revision ID or page checksum for in-memory duplicate
checks. These IDs are not tenant-scoped destination keys or a durable version
protocol.

One page can emit multiple callbacks. Their boolean results are ignored, even
after a sink requests stop; the page and derived rows are already partly in the
in-memory snapshot. `imported_records` counts pages, not committed rows.
`dry_run` skips projection rebuilding but still mutates that snapshot, emits
callbacks and saves checkpoints. The pipeline holds its mutex across parsing
and callbacks; a slow or re-entrant callback can delay or deadlock it. Page
blocks and the snapshot grow with input, and no page-byte budget is enforced
in this reader. These are source-based risks, not measured performance.

Incremental resume skips `processed_pages` based on **path equality**, not
source ID, content/version, tenant or committed sink position. Best-effort
failure followed by a later successful page can advance past the failed page.
The checkpoint is a separately written JSON file, its save result is ignored,
and the snapshot is not restored from that file; a fresh process can skip
pages while its snapshot is empty. The checkpoint may be saved after
cancellation or partial processing
([execution](wikipedia_pipeline.cpp#L103),
[checkpoint store](wikipedia_checkpoint.cpp#L39)). None of this proves
atomicity with a callback's destination.

### Persistence ownership and wiring

For these paths the external caller owns callback behavior, authorization,
tenant/table/key/version mapping, conflict handling and any destination commit.
The scoped production-source search found no storage-writing
`streaming_row_callback` installed for them. The
[`ImportWizard`](gui_import_wizard.cpp#L318) counts accepted rows but explicitly
does not call storage, discards import stats and marks completion; its preview
uses dry-run, so flat-file and SQLite callbacks do not populate it. Its
connection JSON is passed as the source argument; whether a particular factory
accepts that is connector-specific. The observed HTTP wizard route serves
static HTML; no call into `ImportWizardManager` or `runImport()` was found in
the scoped `src/` search. Its cancel method changes wizard state without
signaling the importer. This does not establish whether another host outside
that search wires it.

[`DebeziumCDCImporter::importData`](debezium_cdc_importer.cpp#L263) increments
`imported_records` for allowed events after a comment that storage dispatch is
missing. That counter is not evidence of a storage write. The
[`llm_wiki`](../llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp) entry point is not
wired to the Wikipedia pipeline, as noted above. Separately,
[`tools/import_cli.cpp`](../../tools/import_cli.cpp) duplicates a subset of the
PostgreSQL parser and does not instantiate `PostgreSQLImporter`; this is a
distinct CLI path, not evidence that the library importer is unused or safe to
remove.

An eventual relational persistence consumer must explicitly create a storage
`BaseEntity` with a stable primary key and call an appropriate indexed write
owner, for example [`SecondaryIndexManager::put`](../index/secondary_index.cpp#L1800)
when its semantics fit; that method creates a per-call RocksDB write batch.
This is a candidate responsibility boundary, **not an observed caller** or
evidence of an import-wide transaction, durable checkpoint, vector/graph index
update, or correct tenant isolation. Raw RocksDB puts are not a substitute for
the selected index and transaction contract. No universal sink or result
envelope is implied; the [existing roadmap waves](ROADMAP.md) contain bounded
connector-specific acceptance refinements.

## Sequenz (kritischer Ablauf)

```mermaid
flowchart TD
    prod["Production process"] --> http["HttpServer"]
    api["ImportApiHandler"] -. "no production construction found" .-> http
    api --> injected["Injected importer"]
    injected --> connector["Connector parsing and source I/O"]
    connector --> callback["Caller-owned row callback"]
    callback --> sink["Destination commit is not established"]
    wizard["ImportWizard"] --> count["Callback/count only"]
    debezium["DebeziumCDCImporter"] --> records["Record counter only"]
    cli["Standalone import CLI"] --> local["Separate PostgreSQL parser"]
```

**Kurzinterpretation:** The diagram separates source parsing and callback
ownership from any durable destination write; compiled importer code and a
callback/count do not prove a production sink.

### Component execution planes

1. Connector and source plane
- relational/document/stream/file/object-source ingestion implementations
- connector capability checks and connector-specific unavailable/error paths

2. Schema and transformation plane
- source schema extraction/inference/validation
- mapping and normalization behavior before persistence

3. Conflict/quality/audit plane
- conflict strategies, data quality checks, and immutable audit paths
- structured error reporting for supported validation and failure paths

4. MDM and advanced helper plane
- canonicalization/entity-linking and post-import enrichment helpers
- temporal, CDC, integrity, and federation-related support flows

### Core Contracts

| Contract | Behavior |
|---|---|
| connector contract | deterministic source validation and import execution |
| schema contract | explicit validation/inference and mapping semantics |
| integrity contract | bounded conflict, quality, and auditability behavior |
| enrichment contract | explicit MDM/advanced helper post-processing semantics |

## Fehlerpfade und Resilienz

- `importer_interface.h` defines connector-facing error types; `importers_api_contract.h`
  declares a separate contract error enum and semantics.
- The two headers are distinct contracts. The versioned contract specifies
  successful, no-added-row replay for the same source and `import_id`, and
  `IMPORT_DUPLICATE_ID` for a different source under that ID. The focused mock
  models these cases; see [`BUILD_STATUS.md`](./BUILD_STATUS.md). No coordinator
  in `src/importers/` currently consumes the versioned contract enum.
- Check a concrete connector and its focused tests before asserting fallback,
  transaction, checkpoint, or option behavior.

## Nicht-Ziele

- Connector completion counters are not a storage commit acknowledgement.
- The module does not own destination authorization, tenant mapping, or
  cross-connector transaction/replay guarantees unless a concrete host contract
  supplies them.
- Build inclusion, a registered test, or a component fixture alone does not
  establish production wiring or release readiness.

## Verweise

- Verified files:
  - src/importers/postgres_importer.cpp
  - src/importers/mysql_importer.cpp
  - src/importers/mongo_importer.cpp
  - src/importers/flatfile_importer.cpp
  - src/importers/schema_validator.cpp
  - src/importers/conflict_resolver.cpp
  - src/importers/data_quality.cpp
  - src/importers/audit_trail.cpp
  - src/importers/mdm_engine.cpp
  - src/importers/postgres_cdc.cpp
- These source files illustrate connector, schema, integrity, and enrichment
  components. They do not establish parity across all connectors or production
  maturity for the full module.
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `include/importers/importer_interface.h`, `include/importers/importer_interfaces.h` | Handler invokes injected default/S3 importers or resolves MySQL through a registry; cancellation currently signals only the default importer. |
| `llm_wiki` | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp` | Dump method returns fixed counts without invoking the importer pipeline; not a wired pipeline consumer. |
