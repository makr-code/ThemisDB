---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/storage/base_entity.h`, `src/storage/base_entity.cpp`, `include/storage/key_schema.h`, `src/storage/key_schema.cpp`, `include/storage/storage_engine.h`, `include/core/storage_initialization.h`, `include/storage/mvcc_store.h`, `include/storage/history_manager.h`, `include/storage/hlc.h`, `include/storage/wal_storage.h`, `include/storage/streaming_ingest_manager.h`, `include/storage/rocksdb_wrapper.h`, `include/transaction/transaction_manager.h`, `src/storage/storage_engine.cpp`, `src/storage/wal_storage.cpp`, `src/storage/streaming_ingest_manager.cpp`, `src/storage/mvcc_store.cpp`, `src/storage/history_manager.cpp`, `src/storage/hlc.cpp`, `src/transaction/transaction_manager.cpp`, `src/transaction/ROADMAP.md`, `src/server/http_server.cpp`, `src/server/mvcc_api_handler.cpp`, `src/replication/replication_manager.cpp`, `tests/test_key_schema.cpp`, `tests/metadata/test_schema_manager.cpp`, `tests/storage/test_mvcc_range_export.cpp`, `tests/test_time_travel_queries.cpp`, `tests/test_mvcc_history.cpp`
Additional canonical references: `include/storage/tensor_network_storage_engine.h`, `src/storage/tensor_network_storage_engine.cpp`, `include/tensor/adapter_repository.h`, `src/tensor/adapter_repository.cpp`, `tests/tensor/test_adapter_repository_snapshot.cpp`
Related issues: #7093, #7167
Related milestone: DOC-WEEKLY-2026-W49

# Storage API contract

## Public surfaces

- `KeySchema` formats prefixed storage keys (`rel:`, `doc:`, `node:`, `edge:`,
  `vec:`, and index/graph namespaces). `parseKey()` is the single strict
  parser: it returns `std::nullopt` for unknown, incomplete, unprefixed, or
  separator-bearing keys and otherwise exposes the key type, namespace, and
  primary-key views. Formatter components reject `':'` with
  `std::invalid_argument`; trailing empty primary keys are accepted only to
  build scan prefixes and do not parse as complete keys. `parseKey()` must be
  checked before its non-owning views are used. The former default-to-document
  and separatorless extraction APIs have been removed. Its grammar does not
  include the length-prefixed `graph:v2:` domain or PropertyGraph's scoped
  delimiter keys; those are decoded and validated only by the graph subsystem.
  This is an explicit ownership boundary, not a fallback: `QueryEngine` asks
  `GraphIndexManager` for exact graph documents in its selected storage mode.
  `makeDocumentKey()` is retained as an exact canonical formatter, but no
  production document writer was found in `src/`; query-side `doc:` reads
  therefore do not establish a writer contract. See [`STO-KEY-01`](ROADMAP.md)
  and the [metadata discovery contract](../metadata/ROADMAP.md#meta-contract-01-keyspace-bound-discovery).
- `RocksDBWrapper::open()` rejects `Config::read_only=true` with an error and
  returns false before closing an existing DB or accessing DB/WAL paths. The
  TransactionDB-based wrapper does not offer read-only access. This replaces
  the previously ignored flag: callers requesting it can no longer open.
  The flag is not a general write guard; in particular, do not call mutating
  maintenance methods such as `restoreFromCheckpoint()` with this config.
  Optional NVMe capability detection during construction may create a temporary
  probe file independently of `open()`.
- Direct `put()`/`del()`, atomic `putBatch()`, transaction, `WriteBatch`, and
  `WriteBatchWithIndex` writes expose `CommitOutcome`-returning completion
  variants. Only `Committed` confirms the synchronous local outcome.
  `DurabilityUnconfirmed` describes a synchronous durability failure and
  `UnsupportedDurability` describes a rejected requested mode; neither has an
  asynchronous fallback or automatic retry. Checked batch staging rejects
  partial admission. Boolean compatibility methods return true only for
  `Committed`. Focused test source covers these paths, but execution is not
  claimed by this contract.
- `open()`, `close()`, checkpoint restore, and backup restore use one serialized
  lifecycle transition. `close()` rejects new guarded operations, waits for
  admitted reads, writes, write batches, snapshots, and transactions to drain,
  and only then releases the RocksDB handle. `close()` is checked: callers
  receive success only after release, or an error when a scoped-vector lease
  prevents it. A rejected close leaves `closing_` false and the database open;
  for databases that configure external `db_paths` or `wal_dir`, checkpoint
  and incremental-backup creation use the live-file storage snapshot API
  because this RocksDB build does not support native checkpoints/backup engines
  across multiple external paths. The snapshot is openable and is restored
  through the same staged validation and rollback contract.
  callers retry after the lease owner releases its capability. Open/close
  races therefore have a
  deterministic transition order; callers retry a failed open after resolving
  its cause. An active scoped-vector lease rejects close, checkpoint creation,
  backup creation, checkpoint restore, and backup restore. This preserves the
  lease's namespace ownership and prevents a returned success from referring
  to an invalidated handle.
- A `RocksDBWrapper` transaction handle borrows its wrapper. `beginTransaction()`
  and `beginDurableTransaction()` admit an active handle atomically before a
  close starts, or return `nullptr` once storage is closed/closing or creation
  fails. Once admitted, close waits without a timeout for commit, confirmed
  rollback, or handle destruction. Destruction attempts rollback before
  releasing the close guard. The wrapper must outlive its handles; moving a
  live wrapper remains unsupported. This defines local close ordering only and
  does not add process-crash or power-loss durability to ordinary commits.
- `RocksDBWrapper::open()` acquires a permanent
  `.themis-rocksdb.lock` lease before column-family enumeration or
  `TransactionDB::Open()`. A lease is retained for the wrapper lifetime and
  released after close or failed open. A second wrapper for the same directory
  is rejected in the same process. Windows Debug process evidence proves that
  a child holder blocks a probe and that graceful close or hard termination
  releases the lease; network/alias volume behavior and cluster-wide ownership
  remain open.
- `BaseEntity::getFieldAsVector()` returns a copy without first copying its
  variant-valued field. Allocation failure while making that copy propagates;
  malformed non-empty blobs cause lazy field access to throw
  `std::runtime_error` rather than appear as an empty entity.
- `BaseEntity::getField()` constructs its returned variant directly from the
  selected field alternative; allocation failure while copying it propagates.
- `BaseEntity` treats an empty blob or a valid empty JSON/binary object as an
  empty entity. A malformed non-empty JSON or binary blob throws
  `std::runtime_error` on cache-backed operations; subsequent cache-backed
  operations continue to throw until `setBlob()` or `clear()` invalidates the
  failed parse state.
  `fromJson()` and `deserialize()` retain input bytes and defer validation until
  the first cache-backed field read.
- `BaseEntity::serialize()` preserves the current JSON or binary bytes after
  field reads. JSON-backed `toJson()` and ordinary `setField()` operations retain
  nested values, including GeoJSON; direct `getField()` still exposes only
  supported `Value` types. Setting binary bytes converts flat JSON to binary,
  but rejects JSON containing structured fields rather than discarding them.
  JSON-backed floating-point updates reject non-finite values. Previously lost
  nested fields cannot be recovered by this change. Consumers that assumed
  `serialize()` always returned binary must accept JSON-backed bytes as well.
- `StorageEngine` implements `IStorageEngine` operations including `open`, `put`, `get`, `del`, and callback-based scans. CRUD forwards key/value bytes to `RocksDBWrapper`; it does not invoke the injected evaluator, encryption provider, key provider, or index manager. `scanPredicate()` uses its caller-supplied predicate. `apply_filter()`, `encrypt_field()`, and `decrypt_field()` are explicit standalone helpers, not an automatic CRUD or scan pipeline. The key provider is required by construction and the index manager is required in production mode, but neither currently participates in CRUD. `createDefault()` and `StorageEngineBuilder::standard()` share the same default factories; those default encryption/key/index implementations reject production mode.
- `StorageEngine::close()` publishes the closing state and detaches the shared
  wrapper under its lifecycle lock, then waits for the wrapper outside that lock.
  Operations admitted before detachment retain a strong wrapper snapshot;
  callback re-entry and other new operations receive
  `ERR_STORAGE_CLOSING` immediately instead of joining the drain wait.
- `MVCCStore` writes timestamped versions, offers transaction-aware history writes, and exposes snapshot/version-read operations. Its constructor takes an already-open `RocksDBWrapper`; a null clock causes an internal HLC to be created. The additive `putVersionInTxn()` / `getVersionInTxn()` pair stores explicit-timestamp versions with stable identities in a reserved v2 namespace. Identical retries require the same identity, timestamp, and payload; identity or payload collisions fail closed. Empty values are tombstones, HLC advancement is not rolled back with the storage transaction, and visibility requires transaction commit. The v2 records are deliberately excluded from legacy reads, key discovery, GC discovery, and snapshot export. `RaftDbStateMachine` stages primary v2 versions/tombstones for its 2PC batch in the same transaction as the current entity/index projection, receipt, and watermark. This does not provide secondary-index history, timestamp-bounded reads, or Participant COMMIT wiring.
- `ITensorStorageBackend::readPrefixSnapshot()` returns all matching key/value
  pairs from one point-in-time view in ascending key order. The RocksDB backend
  uses a RocksDB snapshot and the in-memory backend copies under its mutex;
  unsupported backends fail closed rather than emulating the operation with
  separate key and value reads. This materialized API remains unbounded for
  direct callers.
- `TTTrain::deserialize(bytes, max_decoded_bytes)` checks the logical
  `TTTrain` object and active vector-element footprint before resizing each
  vector. Its `std::span<const uint8_t>` overload accepts a snapshot record
  view directly, avoiding an intermediate serialized-vector copy. The matching
  `decodedStorageBytes()` query uses the same accounting. Allocator overhead
  and spare vector capacity are excluded, so this is not an RSS limit. The
  original vector overload remains available for existing callers; snapshot
  loading uses the bounded span overload.
- `ITensorStorageBackend::visitPrefixSnapshot()` provides the bounded streaming
  alternative used by tenant adapter startup publication. It preserves one
  atomic view, invokes a callback with views valid only during that call, and
  enforces record, aggregate key-plus-value byte, per-record byte, elapsed-time
  and cooperative cancellation limits. Custom backends must implement this
  method to use bounded adapter snapshot enumeration; it intentionally does not
  wrap the unbounded vector-returning API as a fallback. Both APIs add virtual
  slots to the backend interface; custom implementations and binary consumers
  must be rebuilt together.
- `HistoryManager` writes immutable `hist:<base_key>\0<8-byte-HLC>` records only when called with an active transaction. It is not the same version store as `MVCCStore`, whose keys omit the `hist:` prefix; configuring one does not populate the other's reads. TransactionManager history is optional. `getAtTimestamp()` and `listVersions()` return checked results: absence is a successful empty optional/list, while iterator, deserialization, and storage failures are errors and incomplete lists are never returned.
- `ConflictManager` stores `conflict:` records and `conflictset:` groupings separately from version history. Store methods return checked IDs and do not report an ID when persistence fails. Point reads and list methods return checked outcomes, including corruption and incomplete-scan errors. List methods remain O(N) full-prefix scans without pagination. Transaction commit only records a conflict-set ID after the set write succeeds.
- `MVCCStore::scanBaseKeysWithPrefix()` returns a checked result and delivers
  no callbacks if backend enumeration fails. `getVersionAtTimestamp()` returns
  `Result<optional<VersionEntry>>`, distinguishing absent versions from storage
  errors. Both are API changes requiring callers and binaries to be rebuilt;
  neither operation supplies a common RocksDB sequence across separate calls.
- `WALStorage::open()` returns a result containing the WAL instance and accepts an optional `RecoveryResult*` output. A progress overload synchronously reports each successfully replayed record and terminal status. `RecoveryResult` includes the valid replay prefix, bytes/segment counters, elapsed milliseconds, and failure detail; `segment` is a path and `segment_id` is its numeric ID. Its status is `InProgress`, `Complete`, `TruncatedTail`, `Corrupted`, `TimedOut`, or `Failed`. The default `RecoveryMode` is `Strict`; `Config::recovery_timeout` is in milliseconds, zero means unlimited, and a negative duration is rejected.
- Recovery records progress and terminal metrics through `MetricsCollector`; non-complete outcomes emit through `storage.audit`. Blocking file I/O and callbacks are not interrupted by the recovery deadline. Public structure layout changes require binary consumers to rebuild.
- `StreamingIngestManager::ingestBatch()` admits its entire input batch or none. It returns the accepted batch size, zero when DROP discards all events for insufficient capacity, or an error on rejection/timeout.
- `ObjectVersionBlockManifest` describes ordered object-version blocks up to 256 KiB each. `buildObjectVersionBlockSet()` computes SHA-256 and records caller-supplied shard assignments; `assembleObjectVersion()` validates metadata, ordinals, lengths, and hashes before returning bytes in manifest order. These helpers are local only and do not persist, place, authorize, replicate, or publish data.
- `RocksDBWrapper::SafeIterator::statusMessage()` returns an empty string for a healthy iterator or the underlying RocksDB iterator error; an uninitialized or moved-from iterator reports an explicit error.
- `RocksDBWrapper::TransactionWrapper::rollbackWithStatus()` returns true
  only when RocksDB `Rollback()` returns OK for an active transaction. It
  returns false for an inactive/uninitialized transaction, a RocksDB error, or
  an exception. The existing void `rollback()` remains available and discards
  this status; callers that must report cleanup truthfully must use the
  status-bearing method. A non-OK RocksDB status enters `RollbackPending`,
  disables other transaction operations, and permits another rollback attempt;
  callers must resolve the transaction before closing the database. Exceptions
  leave the outcome unknown. Manager-owned sessions retain an unconfirmed
  rollback for a later retry; manager counters and recovery ABORT records are
  published only after RocksDB confirms cleanup and a rollback decision is
  established. Cleanup after an indeterminate commit does not establish that
  decision. A prior focused run left
  cleanup unconfirmed after an injected WAL append error. The retry path now
  asks RocksDB to resume writes before retrying rollback; verification of that
  recovery step remains pending.
- `RocksDBWrapper::scanPrefix()`, `scanRange()`, `iterateRange()` and
  `scanAll()` report unavailable storage as
  `ERR_STORAGE_NOT_OPEN` and RocksDB iteration failures with their classified
  storage error, including the
  RocksDB status in the error context when available. Callback `false` is a normal
  successful stop; callback effects before an error are not rolled back.
- Async scan APIs return `Result<vector<...>>`. Partial rows are discarded when
  iterator creation or terminal status fails.
- Blob layout transitions are committed atomically: moving between regular and
  chunked values removes obsolete manifest/chunk keys in the same transaction.
- Checkpoint restore is a restart-aware transaction. The live store remains
  open while a disjoint sibling staging directory is copied and reopened as a
  RocksDB database. The current store is renamed only after validation; a
  publication transaction record directs restart to retain the restored state
  only after its successful reopen. Any pre-commit failure rolls back to the
  original store. `restoreFromCheckpointDetailed()` reports the explicit
  failure phase while the boolean API remains a convenience wrapper.
- Backup restore performs path, manifest, complete inventory/checksum, and
  materialized-payload verification before calling checkpoint publication.
  `restoreFromBackupDetailed()` exposes the manager-level failure phase. Both
  restore overloads share this contract and the path root policy. PITR rejects
  missing WAL-replay capability before selecting or mutating a base snapshot.
- `BackupManager` seals newly created backup payloads with
  `INTEGRITY_MANIFEST.json`. `verifyBackup()` and both
  `restoreFromBackup()` overloads require this inventory and reject missing or
  empty inventories, malformed/unsafe entries, duplicates, symlinks, extra
  files, missing files, size changes, and SHA-256 mismatches before checkpoint
  mutation. `MANIFEST.json` remains the canonical, separately parsed metadata
  document. The inventory is not a signature and does not define incremental
  chain coverage.
- `GgmlTensorBridge::map()` returns a handle with `valid() == false` and a null
  tensor when no allocator is available. An injected `GgmlAllocFn` now receives
  the live `ggml_context*`, a call-scoped float32 value pointer, and element
  count; it must allocate and populate the returned tensor before returning.
  `prefetch()` and `registerGgmlTypeTT()` use their linked or injected backend
  and throw when neither exists. A bridge constructed with null storage
  returns invalid map handles.
- The bool/error-code backup creation APIs honor requested operations
  fail-closed: unsupported compression or directory encryption is rejected
  before local mutation, compression is applied when available, and remote
  delivery, retention, or compression-finalization failure changes the return
  value to false. ZSTD/LZ4 artifacts keep canonical `MANIFEST.json` readable and
  identify `compression.type` plus `compression.layout=per-file-v1`; payload
  files use `.zst` or `.lz4` suffixes and are materialized for verification and
  full restore. A false result can still leave a valid local backup after a
  post-creation delivery failure; callers must inspect `ec`. Restorable
  encrypted-container output is not yet available.
- `newSafeIterator()`, `newIterator()`, `newAsyncIterator()` and callback scans
  create iterators through `TransactionDB` rather than its base DB. Prepared
  writes are not exposed as committed data in the tested prepared and
  unprepared write policies. Safe iterators hold a close guard until destruction;
  callers of the other iterator factories must prevent database closure
  themselves. A supplied snapshot must outlive its iterator.
  `SafeIterator` layout changed; rebuild dependent binaries together.
- `RocksDBWrapper::get()` is checked: an engaged optional means Found, a
  successful empty optional means NotFound, and lifecycle/I/O/corruption/
  invalid-state/timeout/cancellation/backend failures are outer errors. The
  operation guard makes close wait for admitted reads.
- `multiGet()` and `multiGetWithAsyncIO()` return an outer checked batch plus
  exactly one checked Result per input position. Input order, cardinality,
  duplicates, Found, NotFound, and per-key errors are preserved. A closed or
  closing database is an outer `ERR_STORAGE_NOT_OPEN`, never an empty success.
- `getBlob()` still reads its manifest, chunks and regular-key fallback using
  one snapshot; this does not repair previously inconsistent blob layouts or
  make all blob write transitions safe.
- `RocksDBWrapper::createSnapshot()` returns a move-only `SnapshotHandle` owning one RocksDB snapshot. Its `sequenceNumber()` is the snapshot's sequence, and `newSafeIterator(snapshot)` reads from that exact view. The handle must outlive its iterator but not its wrapper; wrapper operation guards prevent database close while a snapshot is active.
- `MVCCStore::beginSnapshot()` returns a move-only `SnapshotReader` with the RocksDB snapshot sequence and captured HLC watermark. `exportSnapshot()` enumerates and selects versions against that same snapshot, emitting at most the configured record and byte bounds. Records are ordered by logical key and use explicit `Put` or `Delete` kinds; the current empty-value encoding is a tombstone, so this API cannot represent an empty live `Put`.

## Contract details callers must preserve

- Inspect and propagate `Result` errors instead of treating failed reads, writes, or replay as success.
- Prefix/range scans that require completeness must check `SafeIterator::statusMessage()` after iteration; an invalid iterator position alone can also mean normal end-of-range.
- A WAL delete is represented as a delete/tombstone entry. `WALStorage::Config::fsync_on_write` defaults to true but is configurable.
- New WAL appends use v2 frames with a distinct magic, a header CRC validated before lengths, payload CRC, and an independent checksummed commit boundary. Existing v1 frames remain readable without rewrite, and v2 appends may follow them. A v1 binary cannot read v2 frames; rollback after the first v2 append requires restoring a pre-upgrade WAL/data backup.
- A failed frame write rolls the active segment back to its pre-append offset before retry. If rollback fails, the current instance rejects later appends and must be reopened for recovery.
- In Strict recovery, mid-log corruption, timeout, callback abort, and I/O errors fail `open()`. An incomplete v2 body/commit boundary is truncated only when its full header checksum validates, only in the newest segment, and only if no later complete record exists. An ambiguous full-header v1 record extending past EOF fails closed without changing the segment. `SkipCorrupted` is an explicit override that quarantines the corrupt segment under `<wal_dir>/quarantine` and can return successful open with status `Corrupted`; it does not convert callback aborts or I/O errors into success.
- Recovery progress callbacks are synchronous and should be fast and non-throwing; if a callback throws, the exception propagates and already-applied recovery callback side effects are not rolled back. `skipped_bytes` counts bytes removed from a truncated tail or quarantined with a corrupt segment. Recovery metrics count successfully replayed records and bytes and record terminal attempt/duration when the reporting path completes.
- Replication recovery returns false from its WAL callback when `WALEntry::deserialize` fails, so invalid serialized replication entries fail startup rather than being silently skipped.
- Batch admission is all-or-nothing. During flush, each RocksDB WriteBatch chunk is atomic, not the entire ingested batch: earlier successful chunks remain committed. On write failure, the failed chunk and remaining suffix are requeued before newer events; the error identifies `failed_offset` and `total`. Retry preserves order and is PUT-idempotent.
- Snapshot reads are timestamp-relative; do not substitute a latest-value read when the caller supplied a snapshot timestamp.
- MVCC per-key reads, version scans, and GC match the complete encoded-key
  length as well as the prefix; a logical key containing a NUL and extending
  another key must not be interpreted as a version of that shorter key.
- MVCC writes throw on failed RocksDB writes or failed transaction staging
  instead of returning a success timestamp. The HLC may advance on failure;
  callers must roll back any earlier writes staged in the same transaction.
- Identity-bearing MVCC v2 writes use only their reserved namespace and do not
  dual-read legacy MVCC records. Legacy full-keyspace discovery, prefix
  discovery, and snapshot selection must exclude that namespace before testing
  the legacy NUL-at-`size - 9` shape; otherwise short identity fields can make
  a v2 record resemble a legacy version key. This isolation does not provide
  v2 snapshot reads, GC, secondary-index history, migration, or cutover.
- `MVCCStore::getLatest()` and `getAtTimestamp()` return checked optionals:
  missing versions/tombstones remain successful absence where applicable, and
  backend errors are propagated. The MVCC HTTP handler maps those errors to
  service failure, not 404. `getVersionAtTimestamp()` additionally returns the
  selected version timestamp, including tombstones.
- MVCC version scans and GC throw on incomplete storage scans or failed deletes.
  An incomplete per-key scan causes no GC deletes, but earlier successful
  deletions are not rolled back if a later deletion fails. Version-scan
  callbacks can already have run before a scan error; base-key callbacks run
  only after a complete scan. GC is not atomic across keys.
- `MVCCStore` versions use `<base_key>\0<8-byte-HLC>` with no dedicated
  namespace. Full-keyspace discovery and export classify keys by this suffix
  shape, so unrelated RocksDB records can be mistaken for MVCC versions and
  may be exported or selected for deletion by `gcAllBefore()`. `put()` accepts
  an empty key although snapshot export rejects it. Resolve key isolation,
  empty-key behavior, and persisted-format migration before treating global
  GC/export as safe over mixed keyspaces.
- The default `MVCCStore` clock is per instance and only guarantees
  per-instance monotonicity. Separate stores sharing one RocksDB wrapper can
  generate the same timestamp for the same key and overwrite that version.
  Callers must currently provide a shared clock where stores share a version
  namespace; the module roadmap tracks a wrapper-wide uniqueness contract.
- `MVCCSnapshotPinRegistry` construction fails if persisted pins cannot be
  scanned completely; an empty or partial registry must not be used for GC.
  Persistent lease acquisition and release use synchronous WAL transactions,
  independently of the wrapper's default write options. `releaseIfOwnerStartsWith`
  compares a nonempty owner prefix and deletes under the same registry lock
  (durably for persistent registries); false includes mismatch, absence, and
  storage failure. Owner tags are not authentication; direct registry access,
  including unrestricted `release`, remains privileged.
- Bind the snapshot pin registry before readers or GC access any store on the
  same RocksDB wrapper. Its first binding or observation fixes that registry,
  including a null binding, for the wrapper's lifetime; replacement or
  detachment throws. Stores on that wrapper share the binding. If a previously
  bound registry expires, further access fails closed; reopen with a new
  wrapper and recover pins before enabling GC. GC paths outside these stores
  must use the same registry. A pin database wrapper permits only one live
  persistent registry, so independent registries cannot race on its records.
  `deleteVersions`
  acquires the GC guard itself; callers must not hold that guard while calling
  it. The chain pruner holds one guard across selection, archive and deletion.
  `acquireFresh` issues its timestamp under the exclusive guard before
  publishing a lease; its timestamp callback must not re-enter the registry.
- The MVCC range-export reader is a process-local snapshot, not a durable export/checkpoint. A restart loses the reader; callers need a new migration snapshot rather than assuming resume. It does not derive sharding tokens, authorize a range assignment, quiesce writes, persist target staging, or commit ownership.
- `SnapshotReader::selectVisiblePrefix` returns the first bounded live records
  at a caller-supplied HLC timestamp from the reader's fixed RocksDB sequence.
  Tombstones and keys with no eligible version do not count toward the limit.
  Separate key-enumeration and selected-record byte budgets default to 64 MiB
  each and reject an over-budget selection without returning partial records.
  Accounting includes key/record objects and payloads, not allocator or
  RocksDB internal overhead; object sizes can differ by platform. The entire
  prefix is counted for key enumeration,
  even after enough live records would be selected. The selection also limits
  discovery and version-scan work to 10 million physical entries by default;
  that limit does not bound blocking I/O time. The signature changed; rebuild
  dependent binaries.
  Later commits are excluded from that reader but may change a new reader's
  result at the same timestamp; the selection does not fence writers.
- Snapshot export propagates cancellation, callback exceptions, invalid bounds, and RocksDB iterator errors; none means an empty successful export. The RocksDB sequence excludes transactions committed after snapshot capture even if their HLC was allocated before capture.
- The `StorageEngine` constructor’s dependency requirements and production-mode behavior are implemented in `src/storage/storage_engine.cpp`; use the header and implementation rather than assuming optional dependencies are interchangeable.

## Known recovery limitation

The historical `wal-tail-length-all-bits.json` probe used a fixture with 12
fsynced, acknowledged PUTs. Of 64 individual bit flips across the final
frame's length bytes, 61 caused `TruncatedTail`, replayed only 11 entries, and
truncated the newest segment from 117 to 78 bytes; three smaller values failed
CRC without mutation. This was the confirmed pre-remediation defect.

The approved v2 writer now validates the length-bearing header before using
either length and requires an independent commit boundary. Added regression
source checks all 64 length bits fail closed without changing the mutated WAL
bytes, verifies v1-to-v2 append/replay, preserves ambiguous v1 tails, and
truncates a genuine incomplete v2 payload. These new cases have not yet been
executed on this merge and do not establish release readiness.

Legacy v1 has no independently verifiable header or commit boundary. If its
full header declares more bytes than remain, recovery cannot safely distinguish
length corruption from an interrupted append and therefore fails closed without
truncation. Existing v1 frames are not rewritten. In-place rollback after v2
records are appended is unsupported; restore a pre-upgrade WAL/data backup.

Separately, the current frame fixture has been tested with all eight bit
positions flipped individually at each non-length header, payload, and CRC
byte: 2,832 mutations across all 12 frames were rejected twice without WAL
mutation. This does not mitigate the length-field gap above; its report is
`wal-all-protected-bits.json`.

## Failure and validation

Test dependency validation with `tests/storage/test_storage_engine_di.cpp` and `tests/storage/test_storage_engine_prod.cpp`. For MVCC, WAL replay, and checkpoint changes, add or run the closest test registered in `tests/storage/CMakeLists.txt`. These test references are not execution evidence; the STO-01 crash/recovery and replay-performance gates and STO-10 focused test evidence remain open.

See `IMPLEMENTATION.md` for change boundaries and `MODULE_GUIDE.md` for maintainer steps.
