---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Metadata module context

## Authority and boundaries

- Public contracts live in [`include/metadata`](../../include/metadata/);
  implementations live in [`src/metadata`](../../src/metadata/). The server
  owns HTTP route response mapping, while `SchemaManager` owns schema
  discovery, cache publication, and persisted custom overrides.
- This page is compiled developer context, not a release-status source. Use the
  [module roadmap](../../src/metadata/ROADMAP.md) and current module documents
  for canonical status and behavior.
- AQL DDL currently owns a separate in-memory `SchemaRegistry`; it does not
  persist through `SchemaManager` or install indexes, and the metadata-to-AQL
  snapshot adapter has no production call site. See the canonical
  [AQL DDL roadmap](../../src/query/AQL_DDL_ROADMAP.md) for the production
  integration task; `META-CONTRACT-03` remains the descriptor/enforcement
  contract.
- `DistributedMetadataCatalog` also has no production caller. Its focused
  tests construct three process-local `MetadataShard` objects with persistence
  disabled; the router is not a network transport or durable multi-node
  provider. The catalog sync is per-table and non-atomic, and backend
  availability exceptions can escape its optional-return API. See
  [`META-CONTRACT-04`](../../src/metadata/ROADMAP.md#meta-contract-04-distributed-catalog-consumer-and-failure-contract)
  and [`SH-META-ROUTER-01`](../../src/sharding/ROADMAP.md#metadata-shard-router-registry-safety).
- `HttpServer` loads `SchemaConstraints` and injects it into
  `SchemaApiHandler` and `SchemaConsistencyChecker`. The batch-validation
  endpoint calls `enforce()` on submitted rows but does not persist them;
  `EntityApiHandler`'s write path does not call `enforce()`. Keep this explicit
  validation API distinct from DML enforcement, which remains tracked by
  [`META-CONTRACT-03`](../../src/metadata/ROADMAP.md#meta-contract-03-descriptor-authority-and-write-enforcement).
- The `SchemaConstraints::applyDefaults` helper has no production caller in
  the inspected `src/` tree; its existence does not imply defaults are applied
  by the entity writer.

## Keyspace discovery

- The HTTP entity writer persists relational records as
  `rel:<table>:<pk>` through `SecondaryIndexManager::put()`. Current
  `SchemaManager::discoverTableNames()` takes the first segment before `:`,
  so it reports `rel` rather than the logical tables; property, row-count and
  index discovery then use that incorrect name. Many schema-manager tests seed
  bare `<table>:<pk>` keys and therefore do not cover the production writer
  format. Use
  [`META-CONTRACT-01`](../../src/metadata/ROADMAP.md#meta-contract-01-keyspace-bound-discovery)
  for metadata-owned discovery work.
- Key format parsing belongs to storage's `KeySchema`, not a duplicate
  metadata parser. Its unknown-key-to-`DOCUMENT` and separatorless-key
  fallbacks are legacy behavior explicitly preserved by current code/tests;
  removal and any required one-time data migration are tracked under
  [`STO-KEY-01`](../../src/storage/ROADMAP.md).
  `makeDocumentKey()` currently has no production caller in `src/`; query-side
  `doc:` reads alone do not establish an implemented document writer.

## Schema override lifecycle

- `SchemaManager` loads `config:schema:<table>` records during construction.
  An override is accepted only when its JSON field shape and parsed schema
  validate and the descriptor `name` exactly matches the key suffix. Invalid
  records are warning-logged and excluded; existing data can still yield an
  inferred schema through normal discovery. The loader does not repair or
  delete rejected records.
- `setTableSchema()` retains the boolean contract; the detailed
  `setTableSchemaWithResult()` reports invalid input versus persistence
  failure. Both require table-key/name identity and commit through a
  synchronous-WAL RocksDB transaction before publishing to the in-memory maps.
- `patchTableSchemaWithResult()` additionally distinguishes a missing table.
  PATCH uses the current cache/custom override and does not discover an
  uncached table. Failed validation or storage leaves the previously published
  schema unchanged. Successful set/patch publication updates the table and
  relationship caches together: `graph_edge` adds or replaces a `node -> node`
  relationship and a non-edge type removes the prior relationship.
- HTTP PUT/PATCH map invalid or missing-target requests to 400 and persistence
  failures to 500. Client disconnect is not cancellation; a client cannot
  infer that an in-progress write failed.
- Schema write/delete acknowledgment follows synchronous WAL commit. A process
  stop between that commit and local cache publication is still possible, but
  a POSIX SIGKILL test verifies construction reloads the committed table and
  relationship before local publication occurred. PUT/PATCH/DELETE lock the authoritative
  storage key while mutating, and refresh reloads the complete validated
  override snapshot, so separate managers converge at TTL expiry or explicit
  refresh. This is bounded eventual read coherence, not push notification. It
  does not prove that declared indexes were installed/backfilled. The
  same-manager concurrent set/patch/refresh test and sequential two-manager
  convergence test passed under ThreadSanitizer without a race report; this
  does not establish simultaneous cross-manager coordination. A real
  1,000-table RocksDB stress test passed, and cache benchmarks
  now cover 1,000/10,000 tables; representative hardware and approved
  p95/p99/SLO evidence remain open. The release manifest and runner now
  classify helper-only sources, execute five independent processes per mapped
  case, and record p50/p95/p99, peak RSS, commands, seed, and host context
  without claiming a pass.
- The stale-cache lock-scope issue is closed in the current source:
  `getAllTables`, `getTable`, `getAllRelationships` and
  `getDatabaseMetadata` retain a shared lock on warm reads, or hold the unique
  lock through stale-cache revalidation, rebuild and copy. The registered
  same-manager concurrency tests exercise those paths with real RocksDB.
- Fixed/adaptive TTL state is synchronized through the mutation/TTL mutex.
  `toJSON()` copies tables, relationships and database metadata while holding
  one cache lock, so its result is consistent with one manager-cache generation;
  it is not a database-wide RocksDB snapshot. A successful empty discovery is
  explicitly initialized and remains cached under the same TTL/refresh rules as
  a non-empty cache. Focused real-RocksDB tests cover empty-cache retention,
  concurrent TTL operations and snapshot coherence during override mutation.

## Consistency outcomes

- `scan_failed` is an unavailable/incomplete scan, and `scan_truncated` marks
  the bounded 5,000-key orphan scan as partial. Neither is a healthy complete
  reconciliation.
- Optional collaborators are not checked when omitted; an empty report cannot
  be interpreted as evidence that those check surfaces are healthy.

## Validation entry points

- Batch B4 makes MCP `schema_validate` a metadata-owned operation and endpoint
  contribution over the canonical host `SchemaReadOperation`. Exact
  collection `READ_SCHEMA` precedes source access; identity comes only from MCP
  trusted context. Required/nullability and supported declared JSON types are
  validated, while unknown declared types are explicit operation errors.
  `McpServer` no longer owns a local registration or helper.
- Schema mutation and reload regressions are registered in
  [`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt) under
  `SchemaManagerFocusedTests`. Coverage includes close/reopen recovery,
  invalid persisted-override fallback, relationship-cache retyping, and
  concurrent set/patch/refresh reads.
- HTTP metadata handler tests are registered there under
  `SchemaApiMetadataSecurityFocusedTests`.
- Batch B4 operation tests use
  `SchemaValidationOperationBatchB4FocusedTests`; MCP endpoint/real network
  coverage is registered under the server module.
- Consult the [API contract](../../src/metadata/API.md),
  [architecture evidence](../../src/metadata/ARCHITECTURE.md), and
  [operations guidance](../../src/metadata/OPERATIONS.md) before changing
  lifecycle or failure behavior.

## Remaining release evidence

- `ProcessStopAfterDurableCommitRecoversOverride` covers the commit-to-cache
  publication window with POSIX `SIGKILL`; it is compiled only on Unix/Apple
  and does not establish power-loss durability or Windows process-stop behavior.
- Simultaneous mutations and refreshes across real manager instances need
  dedicated evidence. `ExistingManagerConvergesOnOtherManagerMutations`
  exercises sequential convergence only; per-instance cache mutexes do not
  provide cross-manager coordination.
- Restart checks should verify identity and storage state; invalid persisted
  overrides are ignored rather than migrated or repaired automatically.
