---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-15"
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
  - "../../include/core/storage_initialization.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/storage/key_schema.h"
  - "../../include/storage/mvcc_store.h"
  - "../../include/storage/history_manager.h"
  - "../../include/storage/hlc.h"
  - "../../include/transaction/transaction_manager.h"
  - "../main_server.cpp"
  - "../../include/storage/wal_storage.h"
  - "storage_engine.cpp"
  - "mvcc_store.cpp"
  - "history_manager.cpp"
  - "hlc.cpp"
  - "../transaction/transaction_manager.cpp"
  - "../transaction/ARCHITECTURE.md"
  - "../transaction/ROADMAP.md"
  - "../../tests/test_mvcc_history.cpp"
  - "../server/http_server.cpp"
  - "../server/mvcc_api_handler.cpp"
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

**Tensor adapter snapshots:** `ITensorStorageBackend` is a specialized
key/value provider for tensor artifacts, separate from `StorageEngine`.
`visitPrefixSnapshot()` streams matching records from one consistent view with
record, byte, elapsed-time and cancellation limits; the RocksDB implementation
uses a native snapshot and the in-memory implementation holds its mutex while
invoking the callback. `AdapterRepository::forEachAdapterSnapshot()` validates
one decoded train at a time using aggregate and per-record logical byte budgets
checked before vector allocation, and decodes the borrowed backend value view
without an intermediate serialized-vector copy; allocator overhead and derived
graph memory are excluded. The opt-in publisher streams those records into its
graph. The older `readPrefixSnapshot()` still returns a materialized vector
for direct callers and is not the path used by startup publication. Neither contract
exposes a RocksDB sequence as a source-revision identity; see the
[tensor roadmap](../tensor/ROADMAP.md).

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

`StorageEngine` provides generic key/value CRUD and callback-based scans.
`put`, `get`, and `del` forward to `RocksDBWrapper`; `scanPredicate` invokes
the caller-supplied predicate. The injected evaluator is used only by the
explicit `apply_filter()` helper, and encryption only by explicit
`encrypt_field()` / `decrypt_field()` calls. None of these helpers is wired
into CRUD or scans. `key_provider_` and `index_manager_` are stored and checked
at construction, but the current implementation does not call either
collaborator during a storage operation. In particular, CRUD does not
automatically encrypt values, update indexes, or apply filters.

`StorageEngine::createDefault()` and
`StorageEngineBuilder::standard()` (declared in
[`storage_initialization.h`](../../include/core/storage_initialization.h))
use the same four default factories and the same `StorageEngine` constructor.
They are overlapping construction entry points, not duplicate default
implementations. Their default encryption, key-provider, and index-manager
implementations reject production mode; the default evaluator also rejects
non-empty expressions rather than silently accepting them. These defaults
are therefore not a production composition.

`PITRManager` performs reverse replay only from identity-complete changefeed
events. It rejects redacted events, missing before-images, key/metadata
identity mismatches, pending outbox publication and partial or capped replay.
The affected primary rows, secondary indexes, entity OCC markers and history
records are staged in one durable RocksDB transaction. A wrapper-wide
PITR ownership lease drains ordinary wrapper operations, while a Changefeed
replay lease prevents event append/retention overlap. A real sibling
RocksDB checkpoint is retained when auto-backup is requested; it is not a
snapshot metadata tag. Non-durable/uncertain commit outcomes trigger the
wrapper's checkpoint rollback path rather than reporting a partial restore.

`BackupManager` also creates real RocksDB checkpoints; this is separate from
both metadata tags and the optional RocksDB `BackupEngine` integration.
Its current restore replaces the database directory before copy/reopen,
while manager-level chain verification and configured protection do not yet
establish all guarantees advertised by the API. See the
[backup roadmap](ROADMAP.md) for staging, chain, integrity and option gates.
The options-based creation APIs fail closed for unsupported encryption or
compression and propagate requested remote-delivery and retention failures;
directory encryption and protected restore are not yet implemented. Supported
compression uses a per-file layout under the normal backup directory while
leaving `MANIFEST.json` readable; verification and full restore materialize that
payload first. Backup replacement finalization is transactional with respect to
its checked rename/remove sequence and reports every filesystem failure.
New artifacts also contain `INTEGRITY_MANIFEST.json`: verification requires an
exact inventory of regular payload files and checks each recorded length and
SHA-256 digest before restore. Canonical manifests are parsed separately. The
integrity inventory detects accidental omission or corruption; it is not an
authenticity signature and does not establish predecessor-chain identity.

`GgmlTensorBridge` resolves its production backend without a simulated tensor:
`THEMIS_HAS_GGML` supplies allocation and type registration, while a custom
allocator path is linked through the explicit `ggml::ggml` CMake target. The
bridge source belongs to `themis_storage` only in that enabled configuration;
missing package or target declarations fail configuration rather than yielding
a silent no-op production path. A custom allocator receives the live context
and the decompressed float32 values and
must return a populated tensor. `THEMIS_HAS_IO_URING` or an injected prefetch
function supplies the readahead backend. Missing map backends produce invalid
handles, and prefetch/type-registration calls with no available backend throw.
CMake fails configuration when an explicitly requested ggml or io_uring
dependency is absent. `EmbeddedLLM` performs the optional type-registration
startup call.

## Data flow

1. A caller uses `StorageEngine` or `RocksDBWrapper` to address storage operations.
2. Versioned writes/read paths can use `MVCCStore`, whose version key includes the HLC timestamp; the implementation rejects a null database dependency.
3. `WALStorage` provides its append-only log and replay surface. Acknowledgement and recovery behavior depend on its configured backend and I/O results.
4. Backup/PITR, blob placement, tiering, and compaction are separate storage operations. `PITRManager` is constructed with RocksDB, changefeed, and transaction snapshot-manager dependencies.

See [`storage_engine.cpp`](storage_engine.cpp), [`mvcc_store.cpp`](mvcc_store.cpp), [`wal_storage.cpp`](wal_storage.cpp), and [`pitr_manager.cpp`](pitr_manager.cpp).

`MVCCStore` encodes versions as `<base_key>\0<8-byte-HLC>` without a
dedicated keyspace prefix. Full-keyspace discovery in `scanBaseKeys()`,
`gcAllBefore()`, and snapshot export recognizes a candidate version by the
NUL byte at offset `size - 9`; an unrelated RocksDB key with that shape can
therefore be exposed as MVCC data or selected for deletion by GC. `put()`
also accepts an empty base key, while snapshot export rejects one.

The optional clock passed to `MVCCStore` is created independently when omitted.
`HybridLogicalClock` guarantees monotonicity per instance, not uniqueness
across instances; separate stores sharing a wrapper can assign the same
timestamp to the same logical key, which maps to the same RocksDB key and can
overwrite a version. The inspected HTTP composition shares one clock with its
MVCC store, but that does not establish a wrapper-wide invariant for other
constructors or consumers. Namespace, clock ownership, and migration
requirements are tracked in the storage roadmap.

`HistoryManager` is a separate transaction-enlisted history path. It writes
`hist:<base_key>\0<8-byte-HLC>` records through the caller's RocksDB
transaction, while `MVCCStore` writes `<base_key>\0<8-byte-HLC>` versions;
neither path mirrors or reads the other's records. `TransactionManager` only
stages these history records when its optional `HistoryManager*` is set.
Repository production sources do not call `setHistoryManager()`; the setter
appears in tests, while the HTTP MVCC composition uses its separate
`MVCCStore`. Consequently, the HTTP MVCC path does not establish history for
transaction-managed entity writes. The transaction roadmap tracks the
production ownership, timestamp, and availability decision.
Configured history reads return checked results. Absence is a successful empty
optional/list, while iterator, scan, and record-integrity failures remain
errors; list reads do not return a partial set after failure.
`ConflictManager` stores `conflict:` and `conflictset:` artifacts separately
from version history. Writes, point reads, and list reads now use checked
outcomes; a generated ID is returned only after persistence succeeds and a
malformed record fails the list instead of producing an incomplete success.
The transaction commit path treats a returned set ID as persisted evidence.

### Core-to-client boundary: current and target

The following is a representative path, not a universal write pipeline:
`TransactionDB` -> `RocksDBWrapper` -> direct consumers including
`VectorIndexManager`, `QueryEngine`, and `EntityApiHandler`. `StorageEngine`
is another frontend to the wrapper, not a mandatory intermediary for these
consumers. The entity HTTP route is dispatched by `HttpServer` to
`EntityApiHandler`; see the [server architecture](../server/ARCHITECTURE.md).
The separate `WALStorage` API is not implied by this path.

`KeySchema` owns the shared key-format helper without adding another storage
wrapper. Relational writes use `rel:<table>:<pk>`, and vector-index paths use
`vec:<object>:<pk>`. `parseKey()` validates the exact component count for every
supported namespace and returns `std::nullopt` for malformed, unknown,
unprefixed, or incomplete keys. Formatter components reject reserved `':'`
separators explicitly. The trailing-empty output used by callers to create
scan prefixes is not accepted as a complete persisted key. There is no
runtime dual-read fallback. Graph-v2 is a separately owned binary domain:
[`graph_key_codec.h`](../index/detail/graph_key_codec.h) length-prefixes each
component and supports separator-bearing IDs without delimiter ambiguity.
PropertyGraph's scoped legacy keys remain validated by `PropertyGraphManager`.
`KeySchema` intentionally rejects both domains. Query hydration calls the
selected `GraphIndexManager::readNodeDocument()` API rather than parsing or
reconstructing graph keys. The public helper also formats `doc:` keys, but no
production document writer was found in `src/`; `QueryEngine::listCollections()`
reading a `doc:` prefix is not proof of a writer. See
[`STO-KEY-01`](ROADMAP.md).
The single-entity HTTP transaction path additionally stages an OCC record at
`entity:<table>:<pk>` and writes the query-facing `rel:<table>:<pk>` value plus
secondary indexes in the same RocksDB transaction. TransactionManager reads
the former; entity GET and QueryEngine hydration read the latter. This
dual-record behavior is specific to the transaction path and is not implied
for direct, batch or raw-key import writers.
Metadata discovery treats the second component of
`rel:<table>:<pk>` as the table name; its fixtures now construct relational
keys with `KeySchema`. The remaining keyspace-bound discovery contract is
tracked by [`META-CONTRACT-01`](../metadata/ROADMAP.md#meta-contract-01-keyspace-bound-discovery).

The wrapper owns lifecycle, transactions and backend configuration, so its
existence alone is not redundant. `get()` returns a checked optional: Found
is engaged, NotFound is a successful empty optional, and closed, backend I/O,
corruption, invalid-state, timeout, cancellation, and other backend failures
remain errors. `multiGet()` uses an outer result plus one result per input,
preserving order, duplicates and mixed outcomes. StorageEngine and public
consumers propagate those errors rather than reporting not-found. Raw
`getRawDB()`/`getDB()`
access also allows consumers to bypass wrapper-level hooks. These accessors
return `db_.get()` without an `OperationGuard`; `close()` drains only guarded
wrapper operations, so callers using the raw pointer must serialize its use
with close and wrapper destruction. For example,
`updates::ManifestDatabase` performs direct RocksDB reads and writes with
fresh `rocksdb::WriteOptions`, bypassing the wrapper's configured write
options. `HttpServer` also passes the raw handle to cache, CDC and LLM
components. These are distinct lifetime and write-policy boundaries, not
proof that every consumer has the same contract or shutdown ordering.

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

The wrapper exposes `Config::enable_wal` and the `wal_enabled` compatibility
field, but its write-option setup does not read either value:
`WriteOptions::disableWAL` is assigned from `disable_wal_for_benchmark`.
Consequently, setting `enable_wal=false` does not disable RocksDB's internal
WAL through this wrapper, while setting the benchmark flag can disable it even
when `enable_wal` remains true. `RocksDBWrapper::getConfig()` returns the
configured struct, and the server discovery response reports that configured
`enable_wal` value rather than the effective write option. Treat this field and
discovery value as requested configuration, not evidence of effective WAL
behavior.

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

`WriteBatchWrapper::commit` and `WriteBatchWithIndexWrapper::commit` delegate
to `commitBatch`; both use the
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

`TransactionWrapper::get` returns the same checked optional contract. The
transaction wrapper also borrows its
database: its destructor intentionally releases the underlying transaction
without destroying it if the database is already closed. Manager-owned
transactions release the wrapper after a confirmed terminal storage outcome;
unresolved sessions retain it for cleanup retry. `HttpServer::stop()` defers
query-resource/RocksDB shutdown while those sessions remain active. This
protects that manager/server path, not arbitrary `TransactionWrapper` users;
general close ordering with live transactions remains unestablished.
The wrapper-level transaction guard is itself a close-quiescence participant:
close waits for active transactions to reach a terminal state. Open, close and
restore are serialized lifecycle transitions. Scoped-vector lease acquisition
locks `db_lifecycle_mutex_` before `scoped_vector_write_mutex_`, verifies that
the handle is open and not closing, and registers the lease under the same
lock order. Close and maintenance use the same order, so an active lease either
precedes the transition and is rejected without publishing `closing_`, or a
lease started by a later caller observes the transition and fails. Close is a
checked `Result<void>`; rejected callers can retry after releasing the lease
instead of observing a void success-shaped refusal. Checkpoint/backup creation
holds the lifecycle lock through the operation so a new lease cannot begin
after its rejection check.

Databases that configure external `db_paths` or `wal_dir` use the live-file
storage snapshot API for checkpoint and incremental-backup creation. This is
required because the native RocksDB checkpoint/backup engines in this build
explicitly reject multiple external paths. The snapshot is copied to an
openable isolated directory and restored with staged validation and rollback.

The transaction wrapper now exposes `rollbackWithStatus()` so callers can
distinguish a confirmed RocksDB rollback from inactive state or cleanup error;
the compatibility `rollback()` method intentionally discards that outcome.
Local manager sessions publish rollback as successful only after that status is
confirmed. A non-OK RocksDB rollback status leaves the wrapper in
`RollbackPending`: ordinary operations are disabled and callers may retry
rollback. A prepared-transaction WAL fault fixture and a confirmed retry after
that fault are not established. The live HTTP WAL-append fault case confirms
that unconfirmed cleanup remains unknown with no abort publication; it does not
prove that a later `Resume()`/`Rollback()` retry succeeds. Manager-owned
sessions retain the unresolved decision and permit another cleanup attempt.
For an indeterminate commit, confirmed storage cleanup alone does not establish
a rollback decision or authorize an ABORT record. Rollback retries now ask
RocksDB to resume writes first. Direct-value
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
