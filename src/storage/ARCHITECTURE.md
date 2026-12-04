---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/storage/storage_engine.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/storage/key_schema.h"
  - "../../include/storage/mvcc_store.h"
  - "../main_server.cpp"
  - "../../include/storage/wal_storage.h"
  - "storage_engine.cpp"
  - "mvcc_store.cpp"
  - "wal_storage.cpp"
  - "pitr_manager.cpp"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W44"
---

Exact model backend not verifiable from final document text alone.

# Storage Module Architecture

## Scope, boundaries, and ownership

`src/storage/` owns durable data access and storage lifecycle, the RocksDB wrapper, versioned record storage, storage WAL facilities, blob backends, storage maintenance/recovery components, and the canonical storage-key grammar. Callers supply domain operations and may inject dependencies; query planning, client transport, and domain-level identity are not storage responsibilities.

## Provider / consumer boundary

**Current:** [`RocksDBWrapper`](../../include/storage/rocksdb_wrapper.h)
provides storage/transaction operations to index, query and server consumers;
`StorageEngine` is another frontend, not their universal dependency. Storage
also consumes RocksDB and, for PITR, changefeed and snapshot-manager
collaborators. The database must outlive borrowed transactions; outcome and
durability differences are detailed below. Focused test sources are under
[`tests/storage`](../../tests/storage/), not evidence of a current test pass.

**Target:** Preserve meaningful lifetime and error contracts without inserting
pass-through layers; see [ROADMAP.md](ROADMAP.md) and the
[cross-module migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Components and public interfaces

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Engine and backend | [`StorageEngine`](../../include/storage/storage_engine.h), [`RocksDBWrapper`](../../include/storage/rocksdb_wrapper.h) | Storage orchestration and the RocksDB-facing operations used by consumers. |
| Key encoding | [`KeySchema`](../../include/storage/key_schema.h), [`key_schema.cpp`](key_schema.cpp) | Constructs storage keys and extracts key components; this is a direct format helper, not a RocksDB or index-manager wrapper. |
| Versions and history | [`MVCCStore`](../../include/storage/mvcc_store.h), [`HistoryManager`](../../include/storage/history_manager.h) | Versioned keys, timestamp-based reads, version history, and cleanup surfaces. |
| Log and recovery | [`WALStorage`](../../include/storage/wal_storage.h), [`BackupManager`](../../include/storage/backup_manager.h), [`PITRManager`](../../include/storage/pitr_manager.h) | Append/replay, backup, and point-in-time recovery operations. |
| Blob and maintenance | [`BlobStorageManager`](../../include/storage/blob_storage_manager.h), [`TieredStorage`](../../include/storage/tiered_storage.h), [`CompactionManager`](../../include/storage/compaction_manager.h) | Optional blob backends, tier placement, and compaction/maintenance controls. |
| Contract and diagnostics | [`storage_api_contract.h`](../../include/storage/storage_api_contract.h), [`StorageErrorDiagnostics`](../../include/storage/storage_error_diagnostics.h) | Storage error taxonomy and diagnostic surfaces. |

`WALStorage` is a storage log interface; it should not be conflated with RocksDB's internal write-ahead logging.

`PITRManager` attempts reverse replay of changefeed events through direct
storage writes; it does not currently establish an atomic primary/index
restore or a real backup through its metadata tag. Its external-lock
requirement, incomplete-history and safety gaps are tracked in the
[storage roadmap](ROADMAP.md), with
[snapshot-tag semantics](../transaction/ROADMAP.md) owned separately.

`BackupManager` also creates real RocksDB checkpoints; this is separate from
both metadata tags and the optional RocksDB `BackupEngine` integration.
Its current restore replaces the database directory before copy/reopen,
while manager-level chain verification and configured protection do not yet
establish all guarantees advertised by the API. See the
[backup roadmap](ROADMAP.md) for staging, chain, integrity and option gates.

## Data flow

1. A caller uses `StorageEngine` or `RocksDBWrapper` to address storage operations.
2. Versioned writes/read paths can use `MVCCStore`, whose version key includes the HLC timestamp; the implementation rejects a null database dependency.
3. `WALStorage` provides its append-only log and replay surface. Acknowledgement and recovery behavior depend on its configured backend and I/O results.
4. Backup/PITR, blob placement, tiering, and compaction are separate storage operations. `PITRManager` is constructed with RocksDB, changefeed, and transaction snapshot-manager dependencies.

See [`storage_engine.cpp`](storage_engine.cpp), [`mvcc_store.cpp`](mvcc_store.cpp), [`wal_storage.cpp`](wal_storage.cpp), and [`pitr_manager.cpp`](pitr_manager.cpp).

### Core-to-client boundary: current and target

The following is a representative path, not a universal write pipeline:
`TransactionDB` -> `RocksDBWrapper` -> direct consumers including
`VectorIndexManager`, `QueryEngine`, and `EntityApiHandler`. `StorageEngine`
is another frontend to the wrapper, not a mandatory intermediary for these
consumers. The entity HTTP route is dispatched by `HttpServer` to
`EntityApiHandler`; see the [server architecture](../server/ARCHITECTURE.md).
The separate `WALStorage` API is not implied by this path.

`KeySchema` owns the shared key-format helper without adding another storage
wrapper. Current relational writes use `rel:<table>:<pk>`, and vector-index
paths use `vec:<object>:<pk>`. The public helper also formats `doc:` keys, but
no production document writer was found in `src/`; `QueryEngine::listCollections()`
reading a `doc:` prefix is not proof of a writer. `parseKeyType()` currently
classifies every unrecognized key as `DOCUMENT`, and `extractPrimaryKey()`
returns a separatorless key unchanged; the header, implementation and test
preserve these legacy behaviors. They are tracked for removal, without a
runtime dual-read fallback, in
[`STO-KEY-01`](ROADMAP.md).
The single-entity HTTP transaction path additionally stages an OCC record at
`entity:<table>:<pk>` and writes the query-facing `rel:<table>:<pk>` value plus
secondary indexes in the same RocksDB transaction. TransactionManager reads
the former; entity GET and QueryEngine hydration read the latter. This
dual-record behavior is specific to the transaction path and is not implied
for direct, batch or raw-key import writers.
Metadata discovery currently treats the first segment of `rel:<table>:<pk>`
as a table name and its fixtures use bare `<table>:<pk>` keys; the correction
is owned by [`META-CONTRACT-01`](../metadata/ROADMAP.md#meta-contract-01-keyspace-bound-discovery).

The wrapper owns lifecycle, transactions and backend configuration, so its
existence alone is not redundant. Its ordinary `get` overloads collapse a
closed database, missing key and RocksDB read failure into `false` or
`nullopt`; `getWithStatus` distinguishes an absent key from an error and
holds an operation guard. `StorageEngine::get` currently uses the boolean
overload and maps every false result to not-found. Raw `getRawDB()`/`getDB()`
access also allows consumers to bypass wrapper-level hooks. These are current
boundaries, not guarantees that all consumers share a single contract.

The target is one explicit outcome contract for each supported read and write
path, with clear owner/lifetime, synchronization, durability and raw-handle
rules. Preserve a layer only where it enforces a real boundary; do not add a
pass-through adapter merely to make the diagram uniform. Migration and
compatibility decisions must precede public-interface changes. The actionable
work and validation are tracked in [ROADMAP.md](ROADMAP.md).

Local `TransactionManager` transactions use `beginTransaction`, which copies
the configured RocksDB write options; it does not select
`beginDurableTransaction`. The wrapper defaults `force_sync_on_write` to false,
so successful commit alone does not establish power-loss durability. The
explicit durable constructor enables synchronous WAL for its own transaction;
the separate replication WAL does not automatically make a RocksDB commit
durable or replicated.

The `themis_server` bootstrap in [`main_server.cpp`](../main_server.cpp) is a
separate production path: it loads an explicit `--config`/`THEMIS_CONFIG` file
or searches its configured default locations, then constructs
`RocksDBWrapper` directly. Its `storage` mapping applies memory-table, block
cache, BlobDB, parallel-tuning, and compression settings, but does not apply
`force_sync_on_write` or `wal_bytes_per_sync`. Thus the edition YAML values for
periodic WAL syncing do not reach this wrapper through the inspected bootstrap;
the wrapper defaults leave per-write sync false and periodic WAL syncing
disabled. The environment variable `THEMIS_ROCKSDB_SYNC=1` is mentioned by a
wrapper warning, but no in-repository reader was found.

`StorageEngine::open(db_path)` is another route: it constructs a fresh
`RocksDBWrapper::Config` and sets only `db_path` and `enable_wal`, also leaving
both sync fields at their defaults. These are source-backed findings for the
inspected entry points, not a claim about every possible external caller.
Configuration wiring and the durability contract are tracked in the
[storage roadmap](ROADMAP.md).

`WriteBatchWrapper::commit` delegates to `commitBatch`, and
`WriteBatchWithIndexWrapper::commit` calls `DB::Write` directly; both use the
wrapper's shared `write_options_`. They remain in use for direct
`SecondaryIndexManager::put/erase` callers and the HTTP multi-operation batch.
Single HTTP entity PUT/DELETE now use `TransactionManager` and
`TransactionWrapper`; their OCC/entity record, relational record and index
updates are staged in one transaction. `POST /v2/documents` bypasses both
paths and calls `RocksDBWrapper::put` with its raw import key. The HTTP
multi-operation batch updates the relational record and indexes through
`WriteBatchWrapper`, but does not advance the transaction-owned entity record
or OCC marker; interleaving those writers can leave version reads stale.
Per-write sync is controlled by `force_sync_on_write`; `wal_bytes_per_sync`
configures periodic WAL syncing and is not equivalent to syncing every
acknowledged write. A successful batch or transaction return therefore
establishes RocksDB write success under the selected options, not by itself
power-loss durability.

`TransactionWrapper::get` similarly collapses NotFound and read errors;
`getChecked` distinguishes them. The transaction wrapper also borrows its
database: its destructor intentionally releases the underlying transaction
without destroying it if the database is already closed. Correct shutdown
ordering and wrapper lifetime remain important; this is not evidence that
closing a database with live transactions is safe.

The transaction wrapper now exposes `rollbackWithStatus()` so callers can
distinguish a confirmed RocksDB rollback from inactive state or cleanup error;
the compatibility `rollback()` method intentionally discards that outcome.
Local manager sessions publish rollback as successful only after that status is
confirmed. A non-OK RocksDB rollback status leaves the wrapper in
`RollbackPending`: ordinary operations are disabled and callers may retry
rollback. A prepared-transaction WAL fault fixture is not currently established
in this build, so the low-level retry remains source-confirmed but not runtime
verified. Manager-owned sessions retain the rollback decision and permit a
later retry. For an indeterminate commit, confirmed storage cleanup alone does
not establish a rollback decision or authorize an ABORT record. Rollback
retries now ask RocksDB to resume writes first; this
change has not yet been rerun against the injected WAL error. Direct-value
transactions from `TransactionManager::begin()` remain outside manager
counter/recovery publication; see the [transaction roadmap](../transaction/ROADMAP.md).

`WriteBatchWrapper::commit` and `WriteBatchWithIndexWrapper::commit` acquire
`graph_write_mutex_` before the RocksDB write, including for non-graph keys;
both batch APIs reject graph-prefixed writes. Consequently these wrapper
commits serialize with one another and with the graph preflight/commit guard.
The lock covers commit, not callers' earlier reads or index staging, so it does
not provide transaction isolation or close uniqueness-check races. This is a
source-level contention boundary; its throughput impact has not been measured.
See the [storage roadmap](ROADMAP.md).

## Failure domains and edge cases

- Missing required dependencies, invalid storage configuration, or unavailable RocksDB/backend operations can prevent initialization or a read/write from completing.
- WAL I/O, malformed/corrupt log data, or replay errors affect recovery; restore is not a substitute for a successful integrity check.
- PITR requires its configured database, changefeed, and snapshot-manager dependencies; restore behavior depends on the available log/snapshot state.
- Optional blob provider, tiering, and maintenance failures are distinct from the core key/value path and must be diagnosed at their own interfaces.

## Explicit non-goals

- Query parsing, logical planning, and query result shaping.
- Client/network replication transport or shard ownership decisions.
- Authentication, authorization policy, or key-provider lifecycle.
- Claims of zero data loss, exact PITR accuracy, or universal ACID guarantees beyond the specific configured contract.

## Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| Query consumer | `query_engine.cpp` includes storage engine/wrapper APIs; see [query architecture](../query/ARCHITECTURE.md). |
| Replication | `replication_manager.cpp` includes `storage/wal_storage.h`; see [replication architecture](../replication/ARCHITECTURE.md). |
| Sharding | `sharding/wal_manager.cpp` uses `storage/wal_storage.h`; see [sharding architecture](../sharding/ARCHITECTURE.md). |
| Redundancy placement | Storage includes `sharding/redundancy_strategy.h` for blob redundancy placement. |
| Recovery collaborators | `pitr_manager.cpp` includes CDC changefeed and transaction snapshot-manager APIs; these are explicit constructor dependencies. |

## References

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`storage_engine.h`](../../include/storage/storage_engine.h) · [`mvcc_store.h`](../../include/storage/mvcc_store.h) · [`wal_storage.h`](../../include/storage/wal_storage.h)
