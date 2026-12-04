---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "api-contract"
Canonical_References: "include/importers/importer_interface.h; include/importers/importers_api_contract.h; include/importers/importer_interfaces.h; include/importers/importer_plugin.h; include/importers/importer_plugin_api.h; src/importers/README.md; src/importers/debezium_cdc_importer.cpp"
Related_Reference: "makr-code/ThemisDB#7353"
---

> Exact model backend not verifiable from final document text alone.

# Importers API Reference

This page is an entry point for developers integrating importer implementations.
The declarations in `include/importers/` are authoritative; this page
summarizes the shared contract and points to connector-specific headers.

## Core interfaces

[`importer_interface.h`](../../include/importers/importer_interface.h) defines
`IImporter`, `ImportOptions`, `ImportStats`, `ImportError`, and `ImportErrorCode`.
The base workflow exposes initialization, source validation, synchronous and
asynchronous import, cancellation, and source-schema inspection. Streaming
imports deliver converted rows to a callback; returning `false` requests early
termination. Check each concrete class for the supported source types and
whether an option is implemented.

`ImportOptions` groups:

- batch and error behavior (`batch_size`, `continue_on_error`, `dry_run`);
- table/schema filtering and mapping (`include_tables`, `exclude_tables`,
  `column_mappings`, `table_mappings`, `type_overrides`);
- conflict and relationship handling;
- row-size, statement-size, UTF-8, and schema-validation controls;
- checkpoints, delta hashes, quarantine output, streaming callbacks;
- optional metrics, tracing, and a `permission_check` callback.

The shared interface defaults `batch_size` to 1,000, `validate_schema` to
`false`, `schema_sample_rows` to 100, and `import_timeout_ms` to 0 (disabled).
Row and statement size limits also default to 0 (unlimited). These are header
defaults, not a production-safe deployment profile; connector implementations
may apply additional configuration.

`FlatFileImporter` enforces additional fail-safe preconditions. Initialization
rejects unknown formats and ambiguous delimiter/quote configuration without
replacing the previous usable configuration. `batch_size` must be positive.
CSV/TSV rows must match the header width, and mapped column-name collisions are
rejected rather than truncating fields or overwriting values. JSONL mapping
collisions are also rejected. Non-dry-run use requires a
`streaming_row_callback` to acknowledge rows; without one, the call returns
`INVALID_CONFIGURATION` and does not report imported rows. Callback stops and
cancellation are observable as `IMPORT_CANCELLED` with partial-progress
warning text.

The permission callback, when supplied, is called at import start with
`("import", "write")`; a denial is reported as `PERMISSION_DENIED`. An unset
callback is not an authorization policy.

`ImportStats` reports total, imported, failed, skipped, and quarantined records;
conflict counters; warnings; string errors; and machine-readable
`structured_errors`. Check these fields rather than treating a returned stats
object as success by itself. `imported_records` is not a shared durable-commit
acknowledgement: for example, `DebeziumCDCImporter` increments it for accepted
events while its storage-dispatch comment marks that write as missing.

`ImportHandle::getStatus()` returns `COMPLETED` when its future is ready without
inspecting the resulting `ImportStats`; this means the async task finished, not
that it succeeded or committed rows. Read the future result and connector
errors to determine the outcome.

## Contract header

[`importers_api_contract.h`](../../include/importers/importers_api_contract.h)
defines a second, versioned contract surface: `SchemaChangeKind`,
`BadRowDisposition`, and `ImporterErrorCode`, plus sizing constants and
retry classification. It specifies preserved row order, import-ID
idempotency, schema evolution, bad-row handling, and commit visibility. Do not
confuse its `ImporterErrorCode` with the connector-facing `ImportErrorCode`
enum in `importer_interface.h`; they are distinct declarations.

## Connector and plugin headers

| Header | Entry point |
|---|---|
| `flatfile_importer.h` | `FlatFileImporter`; CSV, TSV, JSONL/NDJSON, and optionally Parquet |
| `postgres_importer.h`, `mysql_importer.h`, `sqlite_importer.h`, `oracle_importer.h` | Relational/database importers |
| `mongo_importer.h` | MongoDB document import |
| `kafka_importer.h`, `s3_importer.h` | Stream and object-source paths |
| `importer_interfaces.h` | Extended importer, plugin, async, and registry interfaces |
| `importer_plugin.h`, `importer_plugin_api.h` | V1 C ABI, loading, adapters, and sandbox configuration |
| `wikipedia_plugin.hpp`, `wikipedia_pipeline.hpp` | Wikipedia dump lifecycle, import/update, projection, validation, and export |
| `huggingface_ingest_plugin.h` | Caller-supplied legal dataset rows, validation, and AdaLoRA JSONL export |

Plugin ABI behavior and examples are also covered by the
[third-party plugin guide](../../docs/importers/plugin_guide.md). That guide
is secondary to the current public headers.

## Error handling and compatibility

`ImportErrorCode` distinguishes file I/O, parse, schema, conversion,
permission/policy, timeout, conflict, and generic failures. Errors carry a
severity, message, and location. The separate contract helper
`isRetryableImportError()` identifies timeout and unavailable-connector
conditions for that contract enum; callers must not automatically retry every
failed `ImportStats` result.

## Flat-file capability and lifecycle

Call `initialize()`, then `validateSource()`, then import with explicit bounds.
Initialization may retain the prior configuration after a rejected update, so
callers must handle a `false` result and must not assume the attempted settings
became active. Format validation is build-sensitive: Parquet is rejected unless
`ARROW_ENABLED` is present even when the header begins with `PAR1`.

An accepted streaming callback is a row handoff, not durable commit evidence.
The importer preserves parser order and reports rows handed to the callback,
but the host remains responsible for idempotent application, transaction
visibility, rollback, replay, and tenant/source identity. Cancellation does
not rewind callback side effects.

`importers_api_contract.h` declares stability within v1.x and says breaking
changes require a v2.0 change. This is the contract's stated policy, not proof
that every connector currently conforms. Under that contract, replaying the
same source with the same `import_id` succeeds without adding rows; reusing the
ID for a different source is rejected as `IMPORT_DUPLICATE_ID`. The focused
mock models these two cases, but does not establish live connector behavior or
connector-wide conformance; see [`BUILD_STATUS.md`](./BUILD_STATUS.md). Review
[`ROADMAP.md`](./ROADMAP.md) and [`CHANGELOG.md`](./CHANGELOG.md) for active
module planning and recorded history.
