# ThemisDB Metadata Module

**Author:** ThemisDB Contributors  
**Created:** 2026-10-31  
**Last Updated:** 2026-12-24
**Status:** review  
**AI_Used:** true  
**AI_Models:** unknown  
**AI_Contributor:** GitHub Copilot coding agent / ThemisDB documentation orchestrator  
**Human_Review:** false  
**Human_Author:** ThemisDB Contributors  
**Source level:** level1 — module-local  
**SOT domain:** module-behavior  
**Canonical source references:** [public metadata headers](../../include/metadata/), [schema read operation](../../include/metadata/schema_read_operation.h), [schema endpoint contributions](../../include/metadata/schema_read_endpoints.h), [statistics read operation](../../include/metadata/metadata_stats_read_operation.h), [statistics endpoint contributions](../../include/metadata/metadata_stats_read_endpoints.h), [metadata implementations](./), [focused test registration](../../tests/metadata/CMakeLists.txt), [module build source list](../../cmake/CMakeLists.txt)
**Related issue / milestone:** [#7362](https://github.com/makr-code/ThemisDB/issues/7362) · DOC-WEEKLY-2026-W52

> Exact model backend not verifiable from final document text alone.

## Module Purpose

The metadata module provides schema discovery, metadata management, statistics surfaces, consistency tooling, and metadata export/integration behavior for ThemisDB.

## Scope

In scope:
- schema and table discovery, schema cache, and explicit schema mutations
- statistics, information-schema views, consistency diagnostics, and constraints
- schema version history, audit records, lineage, and catalog export

Out of scope:
- ownership of stored entities and the storage engine
- query execution and AQL runtime ownership
- durable lineage storage; `ColumnLineageTracker` is in-memory

## Quickstart (Build/Run)

The metadata module is linked into ThemisDB; it is not a standalone service.
From the repository root, configure and build the Linux release:

```bash
cmake --preset linux-release
cmake --build --preset linux-release
```

That preset requires vcpkg and disables tests. For focused tests, use a
tests-enabled build and the target registered in
[`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt):

```bash
cmake --build <build-dir> --target test_schema_manager_focused
ctest --test-dir <build-dir> --output-on-failure -R '^SchemaManagerFocusedTests$'
```

## API/CLI Entry Points

| Concern | Public contract | Implementation |
|---|---|---|
| Schema discovery, cache, overrides | [`SchemaManager`](../../include/metadata/schema_manager.h) | `schema_manager.cpp` |
| Authorized full/table schema reads | [`SchemaReadOperation`](../../include/metadata/schema_read_operation.h), [`endpoint contributions`](../../include/metadata/schema_read_endpoints.h) | `schema_read_operation.cpp`, `endpoints/http_schema_read.cpp`, `endpoints/mcp_schema_read.cpp` |
| Authorized active-schema document validation | [`SchemaValidationOperation`](../../include/metadata/schema_validation_operation.h), [`MCP contribution`](../../include/metadata/schema_validation_endpoints.h) | `schema_validation_operation.cpp`, `endpoints/mcp_schema_validation.cpp` |
| Statistics collection and refresh | [`StatisticsCollector`](../../include/metadata/statistics_collector.h) | `statistics_collector.cpp` |
| Read-only information-schema rows | [`InformationSchema`](../../include/metadata/information_schema.h) | `information_schema.cpp` |
| Version history and migration helpers | [`SchemaVersionManager`](../../include/metadata/schema_version_manager.h) | `schema_version_manager.cpp` |
| Durable schema audit | [`SchemaAuditLog`](../../include/metadata/schema_audit_log.h) | `schema_audit_log.cpp` |
| Consistency diagnostics and constraints | [`SchemaConsistencyChecker`](../../include/metadata/schema_consistency_checker.h), [`SchemaConstraints`](../../include/metadata/schema_constraints.h) | `schema_consistency_checker.cpp`, `schema_constraints.cpp` |
| Lineage and ER export | [`ColumnLineageTracker`](../../include/metadata/column_lineage.h), [`ERDiagramExporter`](../../include/metadata/er_diagram_exporter.h) | `column_lineage.cpp`, `er_diagram_exporter.cpp` |
| External catalog publication | [`CatalogExporter`](../../include/metadata/catalog_exporter.h) | `catalog_exporter.cpp` |
| Distributed catalog API (not production-wired) | [`DistributedMetadataCatalog`](../../include/metadata/distributed_catalog.h) | `distributed_catalog.cpp` |
| Index recommendations | [`IndexRecommender`](../../include/metadata/index_recommender.h) | `index_recommender.cpp` |

There is no metadata-specific command-line interface. Server-facing schema
routes consume the metadata-owned canonical operation through explicit HTTP
and MCP registrations. The composition root owns the one manager and operation
identity; the adapters do not construct a fallback provider. The public headers
define the exact ownership, threading, deadline and error behavior.

Batch B1 adds the metadata-owned `MetadataStatsReadOperation` for MCP
`get_stats` and `stats://database`. The host composes it from the same
host-owned database and `SchemaManager` used by the schema slice; metadata
contributes the two names explicitly. The operation requires trusted
principal/tenant context and exact `READ_STATISTICS`; unavailable providers and
denied grants are terminal typed outcomes. There is no MCP-local statistics
provider, fallback, or dual registration. Its synchronous
`SchemaManager::getDatabaseMetadata()` call is bracketed by context checks but
is not interruptible.

Batch B4 adds the metadata-owned `SchemaValidationOperation` and explicit MCP
`schema_validate` endpoint. It reuses the canonical host schema-read operation,
requires exact collection `READ_SCHEMA`, validates required/nullability and
supported declared JSON types, and reports unknown declared types as errors.
`McpServer` no longer contains the registration or implementation.

Batch B9 adds the metadata-owned `SchemaDiffReadOperation` and explicit MCP
`schema_diff` endpoint over the same host-owned `SchemaVersionManager`. The
manager's public read/write calls are internally serialized, so HTTP schema
version operations and MCP diffs share one concurrency-safe identity. Omitted
versions resolve to current, strings are parsed as strict positive integers,
and equal versions publish a real empty diff rather than a synthetic fallback.

## Integration Overview

```mermaid
flowchart LR
    DB[Stored entities and metadata] --> SM[SchemaManager]
    HOST[Composition root] --> OP[SchemaReadOperation]
    SM --> OP
    OP --> HTTP["GET /api/v1/schema"]
    OP --> MCP["get_schema + schema://database"]
    OP --> VAL[SchemaValidationOperation]
    VAL --> MCPVAL["schema_validate"]
    HOST --> DIFF[SchemaDiffReadOperation]
    DB --> DIFF
    DIFF --> MCPDIFF["schema_diff"]
    HOST --> STATSOP[MetadataStatsReadOperation]
    SM --> STATSOP
    STATSOP --> MCPSTATS["get_stats + stats://database"]
    IX[Optional SecondaryIndexManager] --> SM
    SM --> IS[InformationSchema]
    SM --> SC[SchemaConsistencyChecker]
    SM --> CE[CatalogExporter]
    SM -.->|available sync API; no production caller| DC[DistributedMetadataCatalog]
    DB --> ST[StatisticsCollector]
    ST --> SC
    SM --> ER[ERDiagramExporter]
    CL[ColumnLineageTracker] -. in-memory .-> OUT[JSON export]
```

Kurzinterpretation: `SchemaManager` ist die zentrale Sicht auf erkannte
Schemas; weitere Komponenten lesen diese Sicht oder verwalten abgegrenzte
Statistik-, Konsistenz-, Export- und Lineage-Aufgaben. Der optionale
Index-Manager ergänzt Indexinformationen, er ersetzt nicht die Schemaquelle.

## Known Limitations

- Schema discovery samples stored entities; inferred properties may omit fields
  not present in the sample. See `SchemaManager::discoverProperties()`.
- A full `SchemaManager::toJSON()` result is consistent with one manager cache
  generation. It is not a transactional snapshot of concurrent RocksDB writes.
  Empty discovery results and non-empty results use the same TTL/refresh rules.
- `SchemaConsistencyChecker` reports findings; its orphan-key scan is capped at
  5,000 scanned keys and it does not repair the store.
- `ColumnLineageTracker` is in-memory. JSON export does not imply durable
  persistence.
- `DistributedMetadataCatalog` delegates to process-local shard objects; its
  focused tests use in-memory shards and do not establish production
  multi-node routing, durable persistence, or restart behavior. Bulk sync is
  per-table and can be partial. Fetch can conflate a missing record, missing
  shard mapping, and schema parse failure; underlying shard exceptions may
  propagate, and listing does not report missing expected shards.
- Export-policy and security-provider interfaces are available as separate
  components; their existence does not prove that every caller or
  `CatalogExporter` is wired to use them. See [`TRUST.md`](./TRUST.md).
- Consult the owning public header for per-class thread-safety, ownership, and
  error contracts; the module has no single global concurrency guarantee.

## References

- Compiled metadata source files are registered in
  [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt); modular build ownership
  for `distributed_catalog.cpp` is registered with sharding in
  [`cmake/ModularBuild.cmake`](../../cmake/ModularBuild.cmake).
- Focused test targets and their labels/timeouts are declared in
  [`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt). The
  top-level test CMake configuration discovers module `CMakeLists.txt` files.
- The optional metadata benchmarks are registered in
  [`benchmarks/metadata/CMakeLists.txt`](../../benchmarks/metadata/CMakeLists.txt).
  See [`benchmarks/metadata/README.md`](../../benchmarks/metadata/README.md);
  benchmark definitions alone do not establish measured results.

For runtime flow, see [`ARCHITECTURE.md`](./ARCHITECTURE.md); for API behavior
see [`API.md`](./API.md) and the owning headers under
[`include/metadata/`](../../include/metadata/). Current work and planning gaps
are tracked in [`ROADMAP.md`](./ROADMAP.md).