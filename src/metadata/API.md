# Metadata API Reference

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
**SOT domain:** api-contract
**Canonical source references:** [metadata public headers](../../include/metadata/), [schema read operation](../../include/metadata/schema_read_operation.h), [schema endpoint contributions](../../include/metadata/schema_read_endpoints.h), [schema operation implementation](./schema_read_operation.cpp), [statistics read operation](../../include/metadata/metadata_stats_read_operation.h), [statistics endpoint contributions](../../include/metadata/metadata_stats_read_endpoints.h), [statistics operation implementation](./metadata_stats_read_operation.cpp), [catalog exporter API](../../include/metadata/catalog_exporter.h), [AQL schema adapter](../../include/metadata/aql_schema_bridge.h)
**Related issue / milestone:** [#7133](https://github.com/makr-code/ThemisDB/issues/7133), [#7530](https://github.com/makr-code/ThemisDB/issues/7530) · DOC-WEEKLY-2026-W52

> Exact model backend not verifiable from final document text alone.

## Entry points

The public C++ surface is declared under [`include/metadata`](../../include/metadata/).
Use those headers as the API authority; this page is an index, not a second
definition of signatures.

| API | Main operations | Contract notes |
|---|---|---|
| `SchemaManager` | Discover tables/relationships; read JSON; refresh cache; validate, set, patch, or delete custom schemas. | Unknown `getTable()` returns `std::nullopt`; schema parser can throw on malformed JSON; setters return explicit boolean outcomes. Full JSON export is one cache-generation snapshot, not a RocksDB-wide transaction. |
| `SchemaReadOperation` | Perform the canonical authorized full-database or table schema read. | Requires trusted principal/tenant, exact `READ_SCHEMA` on the request resource, and both source/security providers. Returns typed success or failure; synchronous source execution is not preemptible. |
| `SchemaValidationOperation` | Validate one JSON document against the exact active table schema. | Composes over the host-owned `SchemaReadOperation`; requires trusted principal/tenant/revision and exact collection `READ_SCHEMA`. Completed valid/invalid results retain the MCP validation envelope. Unknown declared property types and invalid/provider/not-found/denied states are typed failures. |
| `MetadataStatsReadOperation` | Read database metadata statistics for MCP. | Requires trusted principal/tenant, exact `READ_STATISTICS` on `*`, an open host database and the shared `SchemaManager`; synchronous source execution is not preemptible. |
| AQL schema adapter | `themis::aql::fromTableSchema()` copies a `SchemaManager::TableSchema` into `CollectionMetadata`. | The adapter accepts an empty property list; the metadata header does not declare an AQL field-resolution API. |
| `StatisticsCollector` | Collect, read, update, and clear table/index statistics; set refresh interval. | Operations return typed `StatsResult`; reads may load persisted data; refresh thread is stopped by `stopRefresh()` or destruction. |
| `InformationSchema` | Read TABLES, COLUMNS, STATISTICS, and related rows. | Derived from `SchemaManager`; no independent schema persistence. |
| `SchemaVersionManager` | Create/read history, diff versions, validate migrations, generate migration scripts, roll back. | Uses `VersionResult`; documented not thread-safe, so externally synchronize shared use. |
| `SchemaConstraints` | Register, validate, persist, and load constraints. | Missing row-map key is treated as NULL; persistence is explicit via `persistTo()` / `persistTableTo()` and `loadFrom()` / `loadTableFrom()`; the class is not thread-safe. |
| `SchemaAuditLog` | Record and retrieve schema change history. | Writes are durable via RocksDB; `record()` returns false on storage failure. |
| `ColumnLineageTracker` | Record derivations, traverse lineage, export JSON. | In-memory, append-only entries; all public methods are thread-safe. |
| `CatalogExporter` | Publish one table or a table set to Atlas or DataHub. | `PublishResult` exposes success/error; HTTP transport is replaceable in tests. Its constructor/API does not accept `IMetadataExportPolicy`. |
| `DistributedMetadataCatalog` | Publish, sync, fetch, list, and remove schema records through an injected router. | Non-owning router. `fetchSchema()` returns `std::nullopt` for absent records, missing shard mappings, and parse failures; shard errors may throw. Sync is per-table and non-atomic. No production caller was identified. |

`DistributedMetadataCatalog` must not be treated as a live multi-node or
durable integration: its registered focused tests construct process-local,
in-memory `MetadataShard` instances with persistence disabled. The router's
global registry lock remains held while shard operations execute, and
`listTableNames()` has no completeness signal for unregistered expected shards.
`removeSchema()` checks existence before a separate delete, so it is not an
atomic remove-if-present operation. See the
[metadata contract task](ROADMAP.md#meta-contract-04-distributed-catalog-consumer-and-failure-contract)
and [sharding router task](../sharding/ROADMAP.md#metadata-shard-router-registry-safety).

## Canonical schema-read contract

`makeSchemaReadOperation()` binds the one host-owned `SchemaManager` to the
host-owned metadata security provider. The operation does not discover
dependencies. A null source or security provider yields `unavailable`; an
incomplete trusted context yields `invalid_request`; an absent exact
`READ_SCHEMA` grant yields `forbidden`; a selected table that is not present
yields `not_found`; provider exceptions become typed backend failures.

Metadata owns the explicit endpoint contributions:

- HTTP registers exactly `GET /api/v1/schema`.
- MCP registers exactly `get_schema` and `schema://database`.

Caller arguments cannot select principal, tenant, credential revision, or
network identity. HTTP constructs trusted identity from `AuthMiddleware` and
MCP copies the server's trusted invocation context. The HTTP adapter adds the
configured request timeout; the operation checks it before and after the
synchronous source call, so expiry prevents publication but does not interrupt
`SchemaManager`. The cancellation token follows the same pre/post-check rule.
The MCP adapter currently supplies no deadline or cancellation token. HTTP
also rechecks the credential commit fence after the operation.

There is no alternate, shim, local MCP schema-construction, or dual-route path.
The external names are preserved and errors remain explicit rather than
falling back to a cached authorization or empty success result.

## Canonical schema-validation contract

`makeSchemaValidationOperation()` retains the host-owned canonical
`SchemaReadOperation`; it does not construct a second `SchemaManager` or
metadata security provider. The operation selects the exact active table with
`READ_SCHEMA` checked on the requested collection before source access, then
validates required/nullability and the declared JSON types `string`, `integer`,
`double`, `boolean`, `vector`, `binary`, and `null`. JSON vectors are numeric
arrays representable as finite `float` values; binary values are JSON byte
arrays or native binary JSON values. A value that violates a supported
declaration is a completed validation with `valid=false`; an unknown declared
type is an explicit unsupported-type operation error and is never treated as
an empty successful validation.

Metadata explicitly contributes the preserved MCP `schema_validate` name and
input schema. Network callbacks copy principal, tenant and credential revision
only from `currentMcpTrustedContext()`. Invalid input, forbidden access,
unavailable provider, missing table and unsupported declarations remain typed
errors. Normal valid/invalid results preserve `{valid,errors,validation_scope}`
with the existing `required_fields` compatibility label.

## Canonical schema-diff contract

`makeSchemaDiffReadOperation()` retains the one shared host-owned
`SchemaVersionManager`, metadata security provider and `AuthMiddleware`. The
manager itself owns the same `SchemaManager` used by HTTP schema APIs. No MCP
local manager, raw history reader, synthetic snapshot or second provider is
created.

The explicit `schema_diff` contribution preserves `collection` as the only
required property and accepts optional string `version_a`/`version_b`. They are
parsed as strict positive decimal integers; omission resolves to the persisted
current version. The operation asserts exact `READ_SCHEMA` on `collection` and
revalidates the MCP administrative credential fence before any history or
snapshot read. A same-version comparison publishes the real manager's empty
arrays with `collection` and `diff_available=true`.

Invalid input, denial, unavailable provider, missing history, missing version,
stale credential, cancellation, deadline and backend failure are distinct.
`SchemaVersionManager` serializes every public read/write call internally, so
HTTP and MCP share the manager without an external transport lock.

## Canonical statistics-read contract

`makeMetadataStatsReadOperation()` binds the host-owned database and
`SchemaManager` to the host-owned metadata security provider. Metadata owns and
explicitly contributes MCP `get_stats` and `stats://database`; neither adapter
constructs a provider from caller input. Both preserve their existing outer
response shapes, while the operation enforces trusted identity and exact
`READ_STATISTICS`. Missing/open-state or provider failures are `unavailable`;
an absent grant is `forbidden`; cancellation, deadline and backend failures
remain distinct.

The MCP adapters currently provide no deadline or stop token. Network ingress
authorizes the exact operation before dispatch and revalidates the credential
revision immediately before the handler. Direct operation execution performs
the same permission assertion, so revocation is not replaced by a cached
authorization decision. The manager call is synchronous and cannot be
interrupted. No fallback, local manager, or dual path is registered. E2E
acceptance remains pending from the test agent.

## Schema mutation and degraded-state contract

- `setTableSchema()` validates that the schema descriptor name matches the
  caller's table key and acknowledges success only after the RocksDB write
  succeeds. A failed write leaves the prior in-memory custom schema and cache
  entry unchanged.
- Existing boolean C++ mutation methods remain available. Callers that need to
  distinguish rejection causes can use `setTableSchemaWithResult()` and
  `patchTableSchemaWithResult()`, whose outcomes distinguish invalid input,
  missing PATCH targets, and storage failure.
- `patchTableSchema()` prepares a local candidate, rejects malformed JSON kinds,
  validates the complete candidate, and acknowledges only after persistence.
  A failed patch does not promote a discovered schema or publish the candidate.
- On startup, persisted overrides are loaded only when their JSON shape and
  schema semantics validate and the descriptor name equals the
  `config:schema:<table>` key suffix. Invalid or mismatched records are logged
  and ignored; discovery may still provide a schema for that table.
- Cache rebuild/refresh reloads the complete persisted override set. Schema
  mutations lock the authoritative table key inside the durable transaction,
  so separate managers merge PATCH data and perform DELETE against current
  storage state. Reads in another manager converge on TTL expiry or explicit
  refresh rather than immediately.
- `setCacheTTL()`, adaptive-TTL control, mutation recording, and effective-TTL
  reads are synchronized and may be invoked concurrently. Zero is a supported
  fixed TTL and causes the next cache read to revalidate. A successful empty
  discovery is valid until its TTL expires or `refreshCache()` is called.
- `toJSON()` serializes the table cache, relationship cache and database
  metadata from one locked cache generation. Concurrent entity changes in
  RocksDB are not globally snapshotted by this API.
- `deleteTableSchema()` deletes the persisted override before changing local
  state. A failed storage deletion returns `false` and retains the live schema.
  Successful schema writes and deletes use a synchronous-WAL RocksDB
  transaction, so acknowledgement follows durable WAL commit rather than the
  wrapper's default asynchronous-WAL configuration.
- A consistency check containing `scan_failed` is failed/degraded and must not
  be interpreted as healthy. A check containing `scan_truncated` is partial:
  the orphan scan stopped at its 5,000-key bound and is not a full
  reconciliation. Both conditions remain observable in the returned issues,
  the last-result snapshot, and JSON output.
- Optional collaborators remain optional. Omitting statistics or constraints
  means those checks were not performed; an empty result is not evidence of
  those omitted checks.
- HTTP schema PUT/PATCH return 400 for malformed or invalid input (and for a
  missing PATCH target), while checked persistence failures return 500. A
  disconnected client does not cancel an in-progress mutation; after commit,
  its outcome is unknown to that client.

## Stale contract artifact and integration boundaries

[`metadata_api_contract.h`](../../include/metadata/metadata_api_contract.h) is
stale relative to the implemented metadata API and must not be used as its
current contract. It declares `MetaError` and documents intended behavior, but
its prose names `CatalogExporter::exportSchema()` and
`AqlSchemaBridge::resolve()`. Those statements describe the frozen artifact,
not implemented runtime behavior: current interfaces expose
`CatalogExporter::publishSchema()` / `publishTable()` and
[`themis::aql::fromTableSchema()`](../../include/metadata/aql_schema_bridge.h).
Current API evidence is in the owning headers, implementations, and behavior
tests: [`catalog_exporter.h`](../../include/metadata/catalog_exporter.h),
[`catalog_exporter.cpp`](./catalog_exporter.cpp),
[`test_catalog_exporter.cpp`](../../tests/metadata/test_catalog_exporter.cpp),
and [`aql_schema_bridge.h`](../../include/metadata/aql_schema_bridge.h).

The metadata APIs in this tree do not return the `MetaError` values merely
because the frozen artifact declares them. Use the actual result/error types
declared by each owning header (`StatsErrorCode`, `VersionErrorCode`,
`ConstraintErrorCode`, and `PublishResult` where applicable). The focused
[`test_metadata_contract_hardening_focused.cpp`](../../tests/metadata/test_metadata_contract_hardening_focused.cpp)
checks `MetaError` enum values only; it does not prove the mismatched method
names or documented behavior are implemented.

`IMetadataExportPolicy` is a separate interface with unit tests, but
[`CatalogExporter`](../../include/metadata/catalog_exporter.h) has no policy
constructor argument or setter, and its publish API does not expose a policy
parameter. Do not assume policy checks or delays are applied to publish calls;
an integration needing filtering must explicitly enforce it at its caller.
See [`test_metadata_export_policy.cpp`](../../tests/metadata/test_metadata_export_policy.cpp)
for policy-object behavior, not exporter integration.

## Caller checklist

- Respect non-owning pointer/reference lifetimes (metrics hooks, routers,
  changefeeds, audit log, statistics collector).
- Handle false, empty, `std::nullopt`, typed error results, and documented
  exceptions as distinct outcomes.
- Do not infer thread-safety for one class from another: consult the owning
  header.
- Treat `generateMigrationScript()` as output generation, not execution.

For implementation ownership and test entry points, see
[IMPLEMENTATION.md](./IMPLEMENTATION.md).
