# Architecture — Metadata Module

**Author:** ThemisDB Contributors  
**Created:** 2026-10-31  
**Last Updated:** 2026-12-24
**Status:** review  
**AI_Used:** true  
**AI_Models:** unknown  
**AI_Contributor:** GitHub Copilot
**Human_Review:** false  
**Human_Author:** ThemisDB Contributors  
**Source level:** level1 — module-local  
**SOT domain:** architecture-governance  
**Canonical source references:** [metadata public headers](../../include/metadata/), [schema read operation](../../include/metadata/schema_read_operation.h), [schema read endpoint registrations](../../include/metadata/schema_read_endpoints.h), [statistics read operation](../../include/metadata/metadata_stats_read_operation.h), [statistics read endpoint registrations](../../include/metadata/metadata_stats_read_endpoints.h), [metadata implementations](./), [host composition](../main_server.cpp), [key schema contract](../../include/storage/key_schema.h), [key schema implementation](../storage/key_schema.cpp), [build source registration](../../cmake/CMakeLists.txt), [module tests](../../tests/metadata/CMakeLists.txt)
**Related issue / milestone:** [#7362](https://github.com/makr-code/ThemisDB/issues/7362) · DOC-WEEKLY-2026-W52

> Exact model backend not verifiable from final document text alone.

## Kontext

`include/metadata/` declares the public contracts; `src/metadata/` implements
the compiled module. The module describes and operates on schema/catalog
metadata. It does not own general entity storage, query execution, or embedding
generation.

## Provider / consumer boundary

**Current:** the composition root owns one
[`SchemaManager`](../../include/metadata/schema_manager.h) identity and one
metadata-owned [`SchemaReadOperation`](../../include/metadata/schema_read_operation.h).
HTTP `GET /api/v1/schema`, MCP `get_schema`, and MCP
`schema://database` are explicit adapter contributions over that same
operation. MCP no longer constructs a local schema manager or implements this
full-schema construction/resource path inside `McpServer`. Batch B1 similarly
adds one metadata-owned `MetadataStatsReadOperation` and explicit contributions
for `get_stats` and `stats://database` over the same host-owned `SchemaManager`;
it does not merge the HTTP `/stats` aggregate into that contract. The manager
consumes RocksDB and an optional index
collaborator; the composition root retains those dependencies and the operation.
The explicit registries neither discover nor construct providers.
Sampled schema, absent data and backend errors are not interchangeable.
`HttpServer` separately loads `SchemaConstraints` and injects it into
`SchemaApiHandler` and `SchemaConsistencyChecker`. The metadata batch-validation
route calls `enforce()` on submitted rows but does not persist them; the entity
write path does not call `enforce()`. This validation endpoint is not a DML
constraint guarantee.
[`tests/metadata`](../../tests/metadata/) contains test sources, not a pass.

**Target:** Expose only individually authorized metadata operations with
transport-specific response compatibility; `get_stats` and HTTP `/stats`
must not be assumed equivalent. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Komponenten

- `SchemaManager` discovers tables and sampled properties, maintains cached
  schema views, and exposes explicit refresh and mutation APIs. Its full JSON
  export copies tables, relationships and aggregate metadata under one cache
  lock, providing one manager-cache generation rather than a RocksDB-wide
  snapshot. Fixed and adaptive TTL reconfiguration is synchronized through the
  TTL/mutation mutex, and successful empty discoveries are cached until expiry
  or explicit refresh.
- `SchemaReadOperation` is the canonical authorized read boundary. It requires
  transport-trusted non-empty principal and tenant context, checks optional
  cancellation and deadline before provider access, requires both source and
  metadata security providers, and asserts exact `READ_SCHEMA` on the selected
  resource before reading. It returns typed unavailable, denied, not-found,
  deadline, cancellation, or backend outcomes instead of a success-shaped
  empty fallback.
- `MetadataStatsReadOperation` is the separate canonical MCP statistics-read
  boundary. It requires an attached/open database, the shared
  `SchemaManager`, and the metadata security provider, then asserts exact
  `READ_STATISTICS` before the synchronous
  `SchemaManager::getDatabaseMetadata()` call. It returns typed unavailable,
  denied, deadline, cancellation or backend outcomes. MCP retains its
  historical external response shapes; these are not equivalent to HTTP
  `/stats`. There is no fallback provider or alternate registration.
- `InformationSchema` constructs metadata rows from a `SchemaManager`; it is a
  read view, not an independent schema store.
- `StatisticsCollector` samples entities, caches results, and persists
  collected statistics. Its refresh worker is managed by its lifecycle API.
- `SchemaConsistencyChecker` reports orphan key prefixes and, when supplied
  collaborators support it, stale statistics and missing constraint
  definitions. It does not repair the store.
- `SchemaVersionManager`, `SchemaAuditLog`, and `SchemaConstraints` are
  separate history, audit, and constraint-persistence surfaces.
- `ColumnLineageTracker` is an in-memory, thread-safe tracker; JSON export does
  not itself persist lineage.
- `CatalogExporter` publishes Atlas/DataHub payloads over HTTP.
  `DistributedMetadataCatalog` delegates through a non-owning
  `MetadataShardRouter` reference. It has no production call site in the
  inspected source tree; focused tests construct it over in-memory shards.

## Schnittstellen

Public interfaces are declared under [`include/metadata/`](../../include/metadata/).
The main entry points are `SchemaManager` for schema discovery and mutation,
`InformationSchema` for read-only metadata rows, and `SchemaConsistencyChecker`
for diagnostics. `StatisticsCollector`, `SchemaVersionManager`,
`SchemaConstraints`, `SchemaAuditLog`, `CatalogExporter`, and
`DistributedMetadataCatalog` expose separate contracts; their error,
ownership, and thread-safety guarantees are per interface.

`IMetadataExportPolicy` is a separate interface and is not accepted by the
current `CatalogExporter` API. Likewise,
`InMemoryMetadataSnapshotStore` is explicitly in-memory, not durable.
`DistributedMetadataCatalog` is an available API, not an established
distributed production service. Its router selects process-local shard objects;
the test fixture disables persistence and does not exercise cross-process
routing or recovery. Router failures can propagate as exceptions, and the
catalog's bulk sync is a sequence of per-table writes rather than an atomic
snapshot. See [`META-CONTRACT-04`](ROADMAP.md#meta-contract-04-distributed-catalog-consumer-and-failure-contract)
and the [sharding router task](../sharding/ROADMAP.md#metadata-shard-router-registry-safety).

## Datenfluss

```mermaid
flowchart TD
    DB[RocksDBWrapper and stored entities] --> SM[SchemaManager]
    IX[SecondaryIndexManager, when supplied] --> SM
    HTTP[HttpServer] --> API[SchemaApiHandler]
    HTTP --> REG[explicit HTTP endpoint registry]
    HOST[main_server composition root] --> SRO[one SchemaReadOperation]
    REG --> SRO
    MCP[McpServer explicit endpoint registry] --> SRO
    SRO --> SM
    HTTP --> CN[SchemaConstraints]
    API -->|explicit batch validation| CN
    HTTP --> SC[SchemaConsistencyChecker]
    SM --> IS[InformationSchema]
    SM --> VM[SchemaVersionManager]
    DB --> VM
    DB --> SC
    CN[SchemaConstraints] --> SC
    CN <-->|explicit persist/load| DB
    SM --> CE[CatalogExporter]
    SM -.->|available API; no production caller| DC[DistributedMetadataCatalog]
    DB --> ST[StatisticsCollector]
    ST --> SC
    DB --> AL[SchemaAuditLog]
    SM --> ER[ERDiagramExporter]
    SM -.->|available adapter; no production caller| AQ[themis::aql::fromTableSchema]
    CL[ColumnLineageTracker] -. in-memory lineage .-> OUT[JSON export]
```

Kurzinterpretation: Stored entities feed schema discovery and statistics;
those results supply read views, consistency checks, exports, and adapters.
The host-owned schema read operation is the sole full-schema read path for the
preserved HTTP and MCP surfaces. Lineage remains a separate in-memory path.

## Batch A schema-read publication boundary

The transport adapters preserve the public contracts
`GET /api/v1/schema`, MCP `get_schema`, and MCP `schema://database`. They do
not add a shim, alternate route, or compatibility fallback. Identity is
supplied only by the authenticated HTTP middleware or MCP trusted invocation
context, never by caller arguments.

The operation's source is synchronous `SchemaManager` work and therefore
cannot be interrupted once dispatched. Cancellation and deadline are checked
before source access and again after it returns; deadline expiry, cancellation,
credential revocation, or an unavailable provider suppresses publication of a
late result. The deadline is a publication fence, not an interruption
mechanism. HTTP supplies the configured request timeout and rechecks the
credential commit fence before publication. MCP currently supplies neither a
deadline nor a cancellation token at this adapter boundary; its network
admission and currentness checks remain transport-owned.

Missing source or security providers and denied exact `READ_SCHEMA` grants are
terminal typed outcomes. A denied grant is not retried through storage, and an
unavailable provider is not replaced by a locally constructed manager or an
empty schema. Table reads may explicitly return not-found; full-schema
backend exceptions are typed backend failures. HTTP maps unavailable to 503,
denial to 403, and deadline expiry to 408; MCP maps the canonical failure to
its explicit JSON error content without a success payload.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    actor Caller
    participant SM as SchemaManager
    participant Store as Entity storage
    Caller->>SM: discoverProperties(table_name, sample_size)
    SM->>Store: sample stored entities
    Store-->>SM: sampled entity values
    SM->>SM: infer property metadata
    SM-->>Caller: vector<PropertyInfo>
```

Kurzinterpretation: Property inference is based on the bounded entity sample
requested by the caller. The result describes observed properties and is not a
guarantee that unsampled records contain no additional fields.

## Source-traced schema contracts

Inspection date: 2026-12-04. These are three implemented caller chains, not a
claim that every declared metadata API participates in entity/query execution.
The source trace was checked against current implementations and callers. The
mandatory developer-wiki snapshot is dated `2026-12-02` and reports changed
sources; it is secondary context, not proof of this worktree. No build, runtime
test, benchmark or release result is asserted by this source trace.

### Chain 1: entity keys to discovered schema and transport reads

The HTTP [`EntityApiHandler::handlePut`](../server/entity_api_handler.cpp#L528)
takes `{key:"users:42", blob:"<JSON object>"}`, splits the first colon into
table and primary key, constructs `BaseEntity::fromJson("42", blob)`, and calls
`SecondaryIndexManager::put("users", entity)`. Its
[`put(batch)`](../index/secondary_index.cpp#L1864) serializes the entity and
stages it at [`KeySchema::makeRelationalKey`](../storage/key_schema.cpp#L23):
`rel:users:42`, together with the actual index mutations. The owning manager
commits the batch in [`put`](../index/secondary_index.cpp#L1800). This is
different from the transport key `users:42`.

[`SchemaManager::discoverTableNames`](schema_manager.cpp#L620), however,
iterates all keys and takes the segment **before the first colon**, excluding
only its enumerated index/graph/config prefixes. Consequently `rel:users:42`
and `rel:orders:7` both discover table **`rel`**, not `users` and `orders`.
`doc:<collection>:<pk>` similarly discovers `doc`, and
`vec:<object>:<pk>` discovers `vec`. `KeySchema::makeDocumentKey()` is
implemented but has no production caller in `src/`; `QueryEngine::listCollections()`
does read `doc:` and `rel:` prefixes, while `VectorIndexManager` uses
`makeVectorKey()`. These facts do not establish an end-to-end document writer.
Bare `users:42` keys instead discover `users`; many current
`test_schema_manager.cpp` fixtures use this legacy format and therefore do not
reproduce the production HTTP writer. `KeySchema::parseKeyType()` also defaults
unknown keys to `DOCUMENT`, and `extractPrimaryKey()` returns an unseparated
key unchanged. The header, implementation comments and unit tests explicitly
preserve these legacy fallbacks; their removal and any required one-time data
migration are tracked as `STO-KEY-01` in the
[storage roadmap](../storage/ROADMAP.md).
The scanner does not distinguish an entity prefix from every other
non-excluded namespace. Table-kind classification uses
[`name heuristics`](schema_manager.cpp#L960), not `KeySchema::KeyType`;
`doc` and `vec` therefore fall through to `relational`.

[`discoverProperties`](schema_manager.cpp#L689) then scans
`<discovered-name>:` and passes the entire remaining suffix as the
deserialization primary key. For `rel`, this samples rows from multiple logical
tables. Its default sample is 100 **successfully parsed** values; parse failures
do not consume that budget, so malformed values can make it traverse the whole
prefix. [`estimateRowCount`](schema_manager.cpp#L922) counts every key under
that prefix, including unparseable values. [`discoverIndexes`](schema_manager.cpp#L806)
looks up the
same discovered name in the wrapper's index-metadata cache, so `rel` does not
bind the actual `users` index definitions.

[`buildCache`](schema_manager.cpp#L1026) publishes value-owned
`TableSchema` records through the host-owned `SchemaReadOperation` to the
explicit HTTP and MCP schema adapters. The adapters consume one manager
identity. HTTP's remaining schema-handler APIs also construct a temporary
[`InformationSchema`](../server/schema_api_handler.cpp#L870) over its manager.
There, `table_catalog="def"` and `table_schema="main"` are fixed labels, not
tenant/database resolution; columns and statistics are projections of the same
schema records. All these schema APIs use an unqualified table-name string
within the supplied RocksDB instance: there is no tenant identity field or
tenant-key decoding in this chain.

### Chain 2: explicit HTTP schema mutation to durable override and restart

[`HttpServer` initialization](../server/http_server.cpp#L1820) owns the
`SchemaManager` and metadata collaborators; the manager borrows the open
`RocksDBWrapper&` and optional `SecondaryIndexManager*`.
`SchemaApiHandler` borrows the manager. HTTP
[`PUT /schema/tables/:name`](../server/schema_api_handler.cpp#L507) checks or
supplies JSON `name` against the URL, parses it and calls `setTableSchema`;
[`PATCH`](../server/schema_api_handler.cpp#L663) calls `patchTableSchema`.
Both mutation paths reject invalid input with HTTP 400 and report persistence
failures as HTTP 500. `setTableSchema()` also validates that `schema.name`
matches its separate table-key argument, including for direct C++ callers.

[`setTableSchema`](schema_manager.cpp#L1167) stores a complete override in
first writing JSON to **`config:schema:<table_name>`**, then publishing the
override to `custom_schemas_[table_name]` and `table_cache_`. Its boolean API
remains available to existing C++ callers; `setTableSchemaWithResult()` and
`patchTableSchemaWithResult()` provide invalid-input, table-not-found, and
storage-failure categories to callers that need error mapping. PATCH merges
properties/indexes by name; it can promote a currently cached inferred table
to a permanent override. It does not first discover an uncached table, and
omitting a property/index from PATCH does not delete it. Invalid or failed
patches leave the previous cached and custom schema visible.
[`buildCache`](schema_manager.cpp#L1026) replaces the entire discovered table
with that override, including its declared indexes and estimated row count;
it does not reconcile them with existing entities or live index definitions.
Deleting an override returns to discovery, not deletion of entities/indexes.
On construction, [`loadCustomSchemas`](schema_manager.cpp#L1722) reloads JSON
under that key prefix. It rejects invalid JSON shape, schemas that fail
`validateSchema()`, empty key suffixes, and records whose key suffix does not
match `schema.name`; each rejected record is logged and omitted from
`custom_schemas_`. When table data exists, regular discovery remains available
instead of the invalid override. This does not rewrite, quarantine, or repair
the persisted record.

**Publication is not one atomic recovery transaction:** checked persistence
precedes local publication. Schema PUT/PATCH/DELETE now use
`beginDurableTransaction()`, which forces RocksDB synchronous WAL for the
override write or deletion; acknowledgement therefore survives process and
power-loss recovery according to that WAL guarantee. A process can still stop
after the durable storage commit but before local publication; startup reload
recovers the persisted descriptor. A caller disconnect does not cancel an
in-progress mutation and leaves the client outcome unknown if the write was
committed. PUT/PATCH lock the authoritative `config:schema:<table>` key through
the storage transaction before reading and writing it, so patches from separate
managers merge against the latest persisted descriptor instead of a stale
whole-record cache. DELETE checks and locks that storage key, including when the
calling manager has not previously loaded it. The per-instance cache mutex
still serializes local publication; other managers converge on the next TTL
expiry or explicit refresh, not immediately.
`setTableSchema`/`patchTableSchema` publish `rel_cache_` together with
`table_cache_` under the write lock: a `graph_edge` override adds or replaces a
`node -> node` relationship, and a non-edge override erases it. A full rebuild
produces the same result from persisted overrides. A rebuild atomically swaps
the validated persisted-override snapshot after a successful complete
iterator scan; iterator errors retain the previous published snapshot and are
logged. This establishes bounded eventual read convergence across managers, not
immediate push notification.

A POSIX process test commits the same synchronous-WAL schema record used by
`SchemaManager`, stops the writer with `SIGKILL` before any in-memory
publication, then opens a new manager and verifies table and relationship
recovery. This tests the storage/publication boundary directly; it does not
inject a production-only crash hook into the manager.

The HTTP [`PUT shim`](../server/http_server.cpp#L17738) and
[`PATCH shim`](../server/http_server.cpp#L17761) additionally trigger the
optional continuous-learning loop after a successful response. That call
supplies no table/schema/index specification and discards its `LoopResult`;
[`triggerLoop3IndexLifecycle`](../rag/continuous_learning_orchestrator.cpp#L1434)
can return a cooldown result. It is not acknowledgement that the declared
indexes were installed/backfilled, nor an atomic schema/data/reindex commit.

### Chain 3: metadata validation versus actual writer enforcement

The owned schema model and the real consumers have different contracts:

| Record / consumer | Actual semantics |
|---|---|
| [`PropertyInfo` / `TableSchema`](../../include/metadata/schema_manager.h#L92) | Property `{name,type,indexed,nullable,index_type}`; index `{name,type,columns,unique}`; table `{name,type,properties,indexes,estimated_row_count}`. No required-list, default-value, schema-version, tenant, relationship-endpoint or validation-authority field. `nullable` defaults true; `indexed` and `unique` default false. |
| [`parseTableSchema`](schema_manager.cpp#L1628) / [`validateSchema`](schema_manager.cpp#L1530) | Absent/wrong-kind table type defaults `relational`; absent/wrong-kind property type defaults `string`; absent index type defaults `regular`, absent columns default to index name. Validation checks descriptor names/type vocabulary/referenced columns, not stored values, existing duplicates, backfill or FK targets. Discovery can emit `partial` indexes, but mutation validation's index-type sets exclude `partial`. |
| [`discoverProperties`](schema_manager.cpp#L689) | Observed variants map to `boolean`, `integer`, `double`, `string`, `vector`, `binary`, otherwise `null`; conflicting non-null observations collapse to `string`, not a union or data coercion. Inference never sets `nullable=false`, even when every sample has a value. |
| MCP [`schema_validate`](endpoints/mcp_schema_validation.cpp) | Explicit metadata-owned endpoint takes `{collection,document:object}` and delegates to `SchemaValidationOperation` over the host-owned canonical schema read. Exact `READ_SCHEMA` is asserted on `collection` before source access. It validates required/nullability plus declared `string`, `integer`, `double`, `boolean`, `vector`, `binary` and `null` JSON types, preserves `{valid,errors,validation_scope}` for completed validation, and returns typed input/denied/unavailable/not-found/unsupported-type failures. It never writes the document. |
| MCP [`schema_diff`](endpoints/mcp_schema_diff.cpp) | Explicit metadata-owned endpoint delegates to `SchemaDiffReadOperation` over the exact shared `SchemaVersionManager`, metadata provider and credential state. It preserves optional string versions, parses only positive decimal integers, resolves omissions to current, and asserts exact collection `READ_SCHEMA` before manager access. The output is the real manager diff plus `collection` and `diff_available=true`; equal versions are a normal empty diff. |
| HTTP [`constraint validation`](../server/schema_api_handler.cpp#L1511) | Separate `{rows:[...]}` request converts scalars to `ColumnValue`, arrays/objects to dumped strings, and calls `SchemaConstraints::enforce`. It returns counts/violations with HTTP 200 or 422; it does not persist rows. Missing fields are NULL; NOT_NULL and recognized CHECK expressions run, UNIQUE/FK are only noted, and DEFAULT is not applied. |
| [`SchemaConstraints`](schema_constraints.cpp#L578) | Explicitly persisted separate map at `config:constraints:<table>`, JSON `{column:[constraint,...]}`. HTTP startup loads it independently of `config:schema:*`. Its `applyDefaults` fills absent **or null** values, but no production caller was found in the inspected `src` tree. It is not synthesized from `PropertyInfo.nullable` or explicit index declarations. |
| [`InformationSchema`](information_schema.cpp#L212) | Copies nullable/type/index declarations; `column_default` remains null. Unique declarations become key-usage rows. `fk_*` index names synthesize referential rows with `NO ACTION`; they are not resolved FK definitions. |

The HTTP entity writer above does **not** call either schema manager or
constraint validator. It enforces live secondary-index metadata through
[`updateIndexesForPut_`](../index/secondary_index.cpp#L2040), which loads the
`idxmeta:<table>:<column>` family and cached index configurations. Its
generation-bearing cache is separate from the schema override cache;
`config:schema:*` mutations do not install these index records. Thus declaring
`nullable:false`, an integer property, or `unique:true` in a schema does not
make that HTTP writer reject missing/wrong-type/duplicate data. Actual index
constraints remain owned by index operations; schema mutation does not alter
existing entities or prove a reindex.

MCP [`attachDatabase`](../server/mcp_server.cpp) attaches database and prompt
state only. The process host supplies the exact shared `QueryEngine` and its
database/index/graph/vector owners; `SchemaManager` is not injected into that
engine. The
[`aql::fromTableSchema`](../../include/metadata/aql_schema_bridge.h#L47)
adapter copies descriptors, but no production call site was found in `src`;
its declared/example existence is not query-execution enforcement.
Likewise, HTTP's explicit
[`createSchemaVersion`](../server/schema_api_handler.cpp#L1180) operation
records a snapshot through `SchemaVersionManager`; ordinary schema PUT/PATCH
does not call it. History lives separately at
[`config:schema_version:<table>:<10-digit-version>` and `:current`](schema_version_manager.cpp#L362).
That version number is not a schema-cache generation or a version checked by
entity writers.

**Proposed remediation, not present behavior:** the existing v2.5.0 runtime
reliability/contract inventory work is refined into
[META-CONTRACT-01–03](ROADMAP.md#schema-data-contract-action-packets).
Keep direct typed composition: metadata owns descriptors and checked
publication, index code owns actual index installation, and server/write-path
owners must explicitly choose and implement enforcement. No universal
metadata service, result envelope, or implicit DDL/reindex path is proposed.

## Fehlerpfade und Resilienz

Thread-safety is per interface, not a module-wide guarantee. `SchemaManager`
uses a shared mutex for cache access. After a stale-cache rebuild,
`getTable`, `getAllTables`, `getAllRelationships` and `getDatabaseMetadata`
copy cache data while still holding the write lock, so a concurrent refresh
cannot modify the data being read. A focused real SchemaManager/RocksDB test
exercises concurrent readers with set/patch/refresh (see
[ROADMAP.md](ROADMAP.md)); it is a regression check, not a representative
stress or sanitizer result.
`toJSON()` holds the cache lock while copying tables, relationships and
metadata, establishing one manager-cache generation per returned document.
Fixed and adaptive TTL reconfiguration shares the mutation/TTL mutex with
validity calculations and mutation-rate recording. When both locks are needed,
the cache lock precedes the mutation/TTL lock. A full export remains distinct
from a RocksDB transaction snapshot.
`StatisticsCollector` uses a shared mutex for cache reads/writes.
`SchemaVersionManager` and `SchemaConstraints` require external
synchronization. `SchemaConsistencyChecker::runCheck()` is thread-safe, but its
background start/stop calls must not race each other. Consult each owning
header for other classes' guarantees and non-owning dependencies.

Malformed input, missing records, storage errors, and external-service failures
have API-specific outcomes (`bool`, `std::optional`, typed result objects,
`PublishResult`, or exceptions). Callers must preserve these distinctions; a
failed or empty result is not a general health signal.

`SchemaConsistencyChecker::runCheck()` caps its orphan-key scan at 5,000 keys
and reports findings without repairing data. Callers must treat this as a
bounded diagnostic, not a complete reconciliation or automatic recovery.

## Nicht-Ziele

- The metadata module does not own entity persistence or query execution.
- Schema sampling does not establish a complete inventory of all possible
  properties when records are not included in the sample.
- Export-policy declarations do not imply that `CatalogExporter` enforces them.
- An in-memory lineage tracker or snapshot store does not provide durable
  persistence.
- Module-wide thread-safety must not be inferred from individual synchronized
  classes.

## Verweise

- The standard source list registers metadata implementation files in
  [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt). In the modular build,
  distributed-catalog compilation is registered with the sharding components
  in [`cmake/ModularBuild.cmake`](../../cmake/ModularBuild.cmake).
- Focused test targets are registered in
  [`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt), which
  is discovered by the test CMake module scan. The registration file is the
  authority for target names, labels, and timeouts.
- Optional benchmarks are registered by
  [`benchmarks/metadata/CMakeLists.txt`](../../benchmarks/metadata/CMakeLists.txt)
  when the benchmark build is enabled. Benchmark source presence is not evidence
  that a run or release gate passed.

For symbol-level contracts, see [`API.md`](./API.md); for code ownership and
test mapping, see [`IMPLEMENTATION.md`](./IMPLEMENTATION.md). Public contracts
are defined by the owning headers under
[`include/metadata/`](../../include/metadata/).
