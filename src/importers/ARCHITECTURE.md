---
Author: "ThemisDB Team"
Created: "2026-08-02"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/importers/importer_interface.h; include/importers/importers_api_contract.h; src/importers/*.cpp"
Related_Reference: "makr-code/ThemisDB#7353"
---

> Creation-date note: Original creation date is not recorded in the available checkout; the front-matter `Created` date is a metadata placeholder, not independently verified.

> Exact model backend not verifiable from final document text alone.

# Architecture - Importers Module

<!-- Historical validation marker (2026-08-02); not a current audit result. -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · BUILD_STATUS.md -->

## Overview

The importers module contains connector implementations and shared schema,
conflict, quality, audit, MDM, and specialized ingestion components. Availability
and exact behavior are connector- and build-dependent; the shared interface does
not imply that every connector implements every option.

## Provider / consumer boundary

**Provides.** [`IImporter`](../../include/importers/importer_interface.h)
exposes synchronous and asynchronous import, stats/errors and cancellation.
[`ImportApiHandler`](../server/import_api_handler.cpp) holds injected
`shared_ptr` importers and calls `importDataAsync`; its MySQL route instead
resolves a registry plugin, and its S3 route uses the injected S3 importer.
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

## Main Execution Planes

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

## Core Contracts

| Contract | Behavior |
|---|---|
| connector contract | deterministic source validation and import execution |
| schema contract | explicit validation/inference and mapping semantics |
| integrity contract | bounded conflict, quality, and auditability behavior |
| enrichment contract | explicit MDM/advanced helper post-processing semantics |

## Failure Semantics

- `importer_interface.h` defines connector-facing error types; `importers_api_contract.h`
  declares a separate contract error enum and semantics.
- The two headers are distinct contracts. The versioned contract specifies
  successful, no-added-row replay for the same source and `import_id`, and
  `IMPORT_DUPLICATE_ID` for a different source under that ID. The focused mock
  models these cases; see [`BUILD_STATUS.md`](./BUILD_STATUS.md). No coordinator
  in `src/importers/` currently consumes the versioned contract enum.
- Check a concrete connector and its focused tests before asserting fallback,
  transaction, checkpoint, or option behavior.

## Source References (selected, not a full implementation audit)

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
