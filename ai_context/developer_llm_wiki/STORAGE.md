---
Author: "ThemisDB Contributors"
Created: "2026-11-01"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "include/storage/base_entity.h"
  - "src/storage/base_entity.cpp"
  - "tests/base/test_base_entity_focused.cpp"
  - "tests/test_base_entity.cpp"
  - "include/storage/storage_api_contract.h"
  - "include/storage/storage_engine.h"
  - "include/core/storage_initialization.h"
  - "include/storage/key_schema.h"
  - "include/themis/base/interfaces/storage_interface.h"
  - "include/storage/wal_storage.h"
  - "include/sharding/wal_manager.h"
  - "include/sharding/transaction_wal.h"
  - "include/sharding/two_phase_commit_coordinator.h"
  - "include/storage/rocksdb_wrapper.h"
  - "include/storage/pitr_manager.h"
  - "include/storage/mvcc_store.h"
  - "include/storage/history_manager.h"
  - "include/storage/hlc.h"
  - "include/transaction/transaction_manager.h"
  - "src/storage/storage_engine.cpp"
  - "src/storage/key_schema.cpp"
  - "src/storage/wal_storage.cpp"
  - "src/sharding/wal_manager.cpp"
  - "src/sharding/transaction_wal.cpp"
  - "src/sharding/two_phase_commit_coordinator.cpp"
  - "src/sharding/API.md"
  - "src/sharding/ARCHITECTURE.md"
  - "tests/test_two_phase_commit.cpp"
  - "tests/sharding/test_two_phase_commit_participant_wal.cpp"
  - "tests/sharding/test_wal_type_domains.cpp"
  - "src/storage/streaming_ingest_manager.cpp"
  - "src/storage/ARCHITECTURE.md"
  - "src/storage/ROADMAP.md"
  - "src/updates/manifest_database.cpp"
  - "src/storage/detail/streaming_ingest_retry.h"
  - "src/storage/pitr_manager.cpp"
  - "src/storage/mvcc_store.cpp"
  - "src/storage/history_manager.cpp"
  - "src/storage/hlc.cpp"
  - "src/transaction/transaction_manager.cpp"
  - "src/transaction/ARCHITECTURE.md"
  - "src/transaction/ROADMAP.md"
  - "src/server/http_server.cpp"
  - "src/server/mvcc_api_handler.cpp"
  - "tests/storage/test_mvcc_range_export.cpp"
  - "tests/test_time_travel_queries.cpp"
  - "tests/test_mvcc_history.cpp"
  - "tests/test_savepoints.cpp"
  - "tests/test_mvcc_store.cpp"
  - "src/storage/README.md"
  - "src/storage/IMPLEMENTATION.md"
  - "ai_context/api_contracts/storage.md"
  - "tests/storage/test_storage_contract_hardening_focused.cpp"
  - "tests/test_key_schema.cpp"
  - "tests/metadata/test_schema_manager.cpp"
  - "tests/storage/test_storage_engine_prod.cpp"
  - "tests/test_pitr_manager.cpp"
  - "tests/CMakeLists.txt"
  - "tests/storage/test_wal_process_crash.cpp"
  - "tests/storage/wal_crash_worker.cpp"
  - "tests/storage/test_rocksdb_ownership.py"
  - "tests/storage/test_streaming_ingest_retry_queue.cpp"
  - "tests/storage/test_streaming_ingest_rocksdb_failure.cpp"
  - "tests/storage/CMakeLists.txt"
  - "tests/test_mvcc_wal_integration.cpp"
  - "benchmarks/storage/bench_storage_release_gates.cpp"
  - "benchmarks/storage/CMakeLists.txt"
  - "src/storage/DOXYGEN.md"
  - "src/query/ARCHITECTURE.md"
  - "src/query/ROADMAP.md"
  - "src/query/query_engine.cpp"
  - "src/index/secondary_index.cpp"
  - "src/transaction/transaction_manager.cpp"
  - "src/server/ARCHITECTURE.md"
  - "src/server/ROADMAP.md"
  - "src/server/mvcc_api_handler.cpp"
  - "src/server/pitr_api_handler.cpp"
  - "include/server/pitr_api_handler.h"
  - "include/server/route_auth_policy.inc"
  - "src/server/entity_api_handler.cpp"
  - "src/server/query_api_handler.cpp"
  - "src/server/http_server.cpp"
  - "src/main_server.cpp"
  - "tests/test_hybrid_queries.cpp"
source: "include/storage/storage_api_contract.h; include/storage/storage_engine.h; include/storage/wal_storage.h; include/sharding/wal_manager.h; include/sharding/two_phase_commit_coordinator.h; include/storage/rocksdb_wrapper.h; include/storage/pitr_manager.h; include/storage/mvcc_store.h; include/storage/hlc.h; src/storage/storage_engine.cpp; src/storage/streaming_ingest_manager.cpp; src/storage/detail/streaming_ingest_retry.h; src/storage/wal_storage.cpp; src/sharding/wal_manager.cpp; src/sharding/two_phase_commit_coordinator.cpp; src/sharding/API.md; src/sharding/ARCHITECTURE.md; tests/test_two_phase_commit.cpp; tests/sharding/test_two_phase_commit_participant_wal.cpp; tests/sharding/test_wal_type_domains.cpp; src/storage/pitr_manager.cpp; src/storage/mvcc_store.cpp; src/storage/hlc.cpp; src/server/ARCHITECTURE.md; src/server/ROADMAP.md; src/server/mvcc_api_handler.cpp; src/server/pitr_api_handler.cpp; include/server/pitr_api_handler.h; include/server/route_auth_policy.inc; tests/storage/test_storage_contract_hardening_focused.cpp; tests/storage/test_storage_engine_prod.cpp; tests/test_pitr_manager.cpp; tests/CMakeLists.txt; tests/storage/test_streaming_ingest_retry_queue.cpp; tests/storage/test_streaming_ingest_rocksdb_failure.cpp; tests/storage/test_wal_process_crash.cpp; tests/storage/wal_crash_worker.cpp; tests/test_mvcc_store.cpp; tests/test_mvcc_wal_integration.cpp; tests/storage/CMakeLists.txt; benchmarks/storage/bench_storage_release_gates.cpp; benchmarks/storage/CMakeLists.txt; src/storage/DOXYGEN.md; src/query/ARCHITECTURE.md; src/query/ROADMAP.md; src/query/query_engine.cpp; src/index/secondary_index.cpp; src/transaction/transaction_manager.cpp; src/server/entity_api_handler.cpp; src/server/query_api_handler.cpp; src/server/http_server.cpp; src/main_server.cpp; tests/test_hybrid_queries.cpp"
source: "include/storage/storage_api_contract.h; include/storage/storage_engine.h; include/storage/wal_storage.h; include/sharding/wal_manager.h; include/sharding/two_phase_commit_coordinator.h; include/storage/rocksdb_wrapper.h; include/storage/pitr_manager.h; include/storage/mvcc_store.h; include/storage/hlc.h; src/storage/storage_engine.cpp; src/storage/streaming_ingest_manager.cpp; src/storage/detail/streaming_ingest_retry.h; src/storage/wal_storage.cpp; src/sharding/wal_manager.cpp; src/sharding/two_phase_commit_coordinator.cpp; src/sharding/API.md; src/sharding/ARCHITECTURE.md; tests/test_two_phase_commit.cpp; tests/sharding/test_two_phase_commit_participant_wal.cpp; tests/sharding/test_wal_type_domains.cpp; src/storage/pitr_manager.cpp; src/storage/mvcc_store.cpp; src/storage/hlc.cpp; src/server/ARCHITECTURE.md; src/server/ROADMAP.md; src/server/mvcc_api_handler.cpp; src/server/pitr_api_handler.cpp; include/server/pitr_api_handler.h; include/server/route_auth_policy.inc; tests/storage/test_storage_contract_hardening_focused.cpp; tests/storage/test_storage_engine_prod.cpp; tests/test_pitr_manager.cpp; tests/CMakeLists.txt; tests/storage/test_streaming_ingest_retry_queue.cpp; tests/storage/test_streaming_ingest_rocksdb_failure.cpp; tests/storage/test_wal_process_crash.cpp; tests/storage/test_rocksdb_ownership.py; tests/storage/wal_crash_worker.cpp; tests/test_mvcc_store.cpp; tests/test_mvcc_wal_integration.cpp; tests/storage/CMakeLists.txt; benchmarks/storage/bench_storage_release_gates.cpp; benchmarks/storage/CMakeLists.txt; src/storage/DOXYGEN.md; src/query/ARCHITECTURE.md; src/query/ROADMAP.md; src/query/query_engine.cpp; src/index/secondary_index.cpp; src/transaction/transaction_manager.cpp; src/server/entity_api_handler.cpp; src/server/query_api_handler.cpp; src/server/http_server.cpp; src/main_server.cpp; tests/test_hybrid_queries.cpp"
source_class: "secondary"
source_weight: 60
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

> Exact model backend not verifiable from final document text alone.

# Storage — Developer LLM Wiki

> Historical compiled wiki and inventory snapshots may be stale. Consult the
> resolved public header and implementation for current WAL behavior; older
> test results are not execution evidence for this merge or release status.

Curated orientation for storage implementation and review. This is a secondary
summary, not a public API contract or release-status source. Follow the exact
public header and implementation for a component; use focused tests for the
behavior they actually exercise. A declaration, registration, or mock test is
not proof of system-wide behavior.

## Component boundaries

The storage tree contains several distinct APIs; do not assume they form one
transaction or durability path:

- The [unified Themis WAL program](../../ROADMAP.md#unified-themis-wal-program-planned-2026-12-01)
  is planned, not implemented. Shared `WALStorage` use does not make
  independent streams interchangeable; RocksDB retains its internal WAL.
- `BaseEntity` lazily decodes field maps from binary or JSON blobs. An empty
  blob and valid empty object are valid empty entities; malformed non-empty
  blobs cause cache-backed operations to throw `std::runtime_error`. After a
  parse failure, operations keep reporting the failure until `setBlob()` or
  `clear()` invalidates it. The focused cases live in
  [`tests/test_base_entity.cpp`](../../tests/test_base_entity.cpp); source or
  registration is not execution evidence.
- [`StorageEngine`](../../include/storage/storage_engine.h) implements
  `IStorageEngine` and exposes `open`/`close`, `put`, `get`, `del`, and callback
  scans. The methods use `Result`; a missing key is an error result, not an
  `optional` value.
- Its current CRUD methods forward key/value bytes to `RocksDBWrapper`;
  caller-supplied predicates drive `scanPredicate()`. The injected evaluator
  and encryption provider are used only by the standalone `apply_filter()`,
  `encrypt_field()`, and `decrypt_field()` helpers, not automatically by CRUD
  or scans. `key_provider_` and `index_manager_` are validated/stored but not
  used in storage operations. `createDefault()` and
  `StorageEngineBuilder::standard()` share the same default factories; the
  default encryption, key-provider, and index-manager implementations reject
  production mode. See the [API contract](../../src/storage/API.md) and
  [architecture](../../src/storage/ARCHITECTURE.md).
- [`KeySchema`](../../include/storage/key_schema.h) is the shared storage-key
  formatter/parser, not another storage wrapper. Relational writes use
  `rel:<table>:<pk>` and vector-index paths use `vec:<object>:<pk>`.
  `makeDocumentKey()` exists but has no production caller found under `src/`;
  query-side `doc:` reads alone do not prove a document writer. Current
  `parseKeyType()` and `extractPrimaryKey()` still preserve legacy fallbacks
  (unknown keys become `DOCUMENT`; separatorless keys are returned unchanged).
  [`STO-KEY-01`](../../src/storage/ROADMAP.md) tracks their removal and the
  required persisted-data inventory; no runtime dual-read fallback should be
  added. Query consumers have separate removal work in
  [`QRY-KEY-01`](../../src/query/ROADMAP.md): hybrid point reads retry bare
  keys serially for misses, hybrid scans traverse a second bare prefix, and
  graph-spatial hydration/traversal still construct or retry unprefixed keys.
  These are direct query-consumer paths, not a shared wrapper; see the
  [query architecture](../../src/query/ARCHITECTURE.md#query-side-storage-key-paths).
  The root hybrid-query fixture writes through the canonical relational writer
  but has a bare-key debug assertion
  ([source](../../tests/test_hybrid_queries.cpp)); that mismatch is not test-pass
  evidence.
- [`WALStorage`](../../include/storage/wal_storage.h) is a separate
  append/replay/checkpoint/flush facility. Its `fsync_on_write` option defaults
  to true but is configurable. Do not infer that every `StorageEngine` write
  passes through this WAL. `Config::recovery_timeout` (milliseconds) bounds replay
  across all segments when nonzero; `0` means recovery is unbounded, and
  blocking file I/O and callbacks cannot be interrupted.
  The bounded sharding pilot adds a `WALManagerSharedOwner` that
  owns one such object for a complete, explicit registration set stored in one
  checksummed manifest at physical sequence 1. The manifest is explicitly
  flushed before publication even when per-append sync is disabled. A consumer
  receives only its stream from the already validated physical replay; global
  sequences may contain stream gaps. Shared mode rejects old unmarked records
  and unknown/missing stream/codec/shard identities, keeps assignments for
  empty streams in that same manifest, enforces manifest plus data limits
  before live admission, and globally
  poisons the owner after uncertain append, flush, recovery-consumer, or local
  publication exceptions. It does not migrate, retain/truncate, or imply
  quorum/DB apply. Its exact codec/domain matrix includes participant 2PC,
  metadata, canonical coordinator 2PC, and transaction lifecycle streams. A
  `TwoPhaseCommitCoordinator::Config` may opt into its registered
  `themis.2pc-coordinator/v1` stream; the manifest shard binding must match
  the coordinator ID. Coordinator records keep immutable decision and commit
  timestamp validation during append and strict owner replay. This caller-owned
  dependency injection does not create production replica startup wiring.
  Metadata remains opt-in through an externally supplied owner;
  `MetadataShard::data_dir` stays responsible for snapshots and shared mode
  does not create a dedicated `/wal`. The manifest binds
  `MetadataShardConfig::shard_id`, replay callbacks run before bounded cache
  eviction, and global stream gaps are valid. The canonical metadata payload
  decoder validates required field types and partition values before Shared
  physical append and during strict Owner reopen; `MetadataWAL` invokes it even
  without a caller callback. Unknown JSON fields remain tolerated. Shared
  participant records receive the same canonical stateful transition validation
  as dedicated consumer recovery, both before append acknowledgement and
  during owner reopen. This covers orphan/conflicting `COMMIT_INTENT`,
  terminal conflicts, historical terminals without PREPARE, and the legacy
  duplicate-PREPARE rule. Candidate state is published only after physical
  append; pre-I/O rejection does not poison the owner, while uncertain I/O
  still poisons it globally. Per-stream semantic state is bounded by the
  owner's existing recovery limits and does not copy complete WAL history; see
  the [sharding API](../../src/sharding/API.md). `TransactionWAL` can opt in
  with an explicit caller-owned owner, stream and shard identity. Its
  `themis.transaction/v1` codec validates lifecycle payload shape on append
  and strict reopen, but does not enforce canonical 2PC decision transitions
  or add production replica startup wiring; dedicated WAL behavior remains
  separate.
  On 2026-12-06 in the Windows Release worktree,
  `TwoPhaseCommitFocusedTests` passed 1/1 (12.50 s), and the direct
  `TwoPhaseCommitCoordinatorSharedWalTest.*` filter passed 2/2 (118 ms).
  `MetadataWALRecoveryFocusedTests` and
  `ShardingWALTypeDomainsFocusedTests` passed 2/2 (8.50 s total). These cover
  coordinator decision/reopen, interleaved stream isolation, strict rejection
  and adjacent metadata/domain regressions.
  `TwoPhaseCommitParticipantWalTests` passed 1/1 (3.17 s), and the mixed-domain
  direct case passed 5/5. One Windows child used the same owner for
  `MetadataWAL`, a real `TwoPhaseCommitParticipant`, and the actual
  `TwoPhaseCommitCoordinator::commit()` path. The global sequence interleaving
  was metadata 2, coordinator 3/5/8, and participant 4/6/7. After the fully
  synchronous coordinator completion ACK, the child held the exclusive lock
  until hard termination without unwind. Strict parent reopen recovered the
  exact metadata payload, participant `COMMITTED`, and coordinator `COMPLETED`
  with immutable COMMIT timestamp 424242. The mixed-domain child and strict
  parent assert recovery across at least two segments using a 512-byte
  rotation threshold. The Windows Release participant
  WAL executable later passed all 44 tests, including injected post-header
  write failure (rollback to the manifest prefix) and data-record `_commit`
  failure (owner blocks writes; strict reopen recovers the complete uncertain
  record). These are deterministic fault hooks, not process interruption
  inside a syscall. Process-death evidence remains limited to the acknowledged
  boundary and does not cover in-flight append/flush or mid-rotation crashes,
  production startup, quorum, DB apply or power loss.
  Shared
  raw-history reads reject an evicted exact start instead of returning a
  suffix. Shared metadata acknowledgements
  remain synchronous. Shared `WALManager::read()`/`readRange()` now check
  owner health before returning cached history; reads that start after owner
  poison fail until strict reopen. This guard does not revoke higher-level
  consumer caches. Focused participant Windows
  tests pass, including termination after acknowledged synchronous appends in
  two streams and strict reopen. In-flight append/flush or mid-rotation
  crashes and power loss remain unverified.
  The cross-consumer poison/reopen regression and the related publication-
  exception test passed in the rebuilt Windows Release
  `TwoPhaseCommitParticipantWalTests` CTest (1/1, 18.27 seconds) on
  2026-12-07. The same suite includes mixed-stream process recovery across
  multiple segments. The Windows Debug CMake Tools runner had returned a build
  error without a test result; direct Release CTest now supplies runtime
  evidence for this slice. This guard does not revoke state already installed
  in higher-level consumer caches.
  Optional `RecoveryResult` output reports status, the valid replay prefix,
  byte/segment progress, elapsed time, and failure detail. The process-wide
  `MetricsCollector` records `storage_wal_recovery_entries_total`,
  `storage_wal_recovery_bytes_total`, terminal
  `storage_wal_recovery_attempts_total{status}`, and
  `storage_wal_recovery_duration_ms{status}`; an optional per-record observer can also
  adapt snapshots to caller-specific metrics. Non-complete outcomes are
  emitted on the existing `storage.audit` channel. The observer is synchronous,
  must be fast, and must not throw.
- [`MVCCStore`](../../include/storage/mvcc_store.h) stores HLC-versioned values
  in a supplied, already-open `RocksDBWrapper`, with latest and
  timestamp-relative reads, version history, and a move-only snapshot reader.
  The snapshot reader selects visible versions from one RocksDB sequence under
  an HLC watermark and emits explicit `Put`/`Delete` records with bounded
  output and cancellation. It is process-local, not a durable transfer export,
  and does not provide range authorization or write quiescence. It is not, by
  itself, the transaction manager described by the broader contract header.
  Legacy versions use `<base_key>\0<8-byte-HLC>` without a dedicated namespace.
  Legacy full-keyspace discovery/export still classify records by that suffix
  shape, so a matching unrelated RocksDB record can be exposed as MVCC data or
  selected for deletion by global GC. The additive `putVersionInTxn()` and
  `getVersionInTxn()` APIs use a reserved identity-bearing v2 namespace;
  legacy reads, discovery, GC discovery, and snapshot export explicitly ignore
  those records, including when short identity fields match the legacy suffix
  heuristic. V2 writes are visible only after caller commit, but HLC advancement
  survives rollback; conflicting identity/timestamp/payload retries fail
  closed. This isolated primitive has no v2 snapshot reader, GC, secondary
  index history, migration, or production 2PC/Raft apply wiring. The
  [2PC-to-MVCC commit-version ADR](../../audit/ADR_2PC_MVCC_COMMIT_VERSION.md)
  is in implementation, not production-ratified. `put()` accepts an empty key
  although snapshot export rejects it. A store creates an independent HLC when
  none is injected; separate stores sharing a wrapper can assign the same
  timestamp and overwrite the same legacy version key. These remaining
  identity and migration gaps are tracked in the [storage
  roadmap](../../src/storage/ROADMAP.md).
  `getLatest()` and
  `getAtTimestamp()` also collapse storage-read failures into `nullopt`;
  `getAtTimestamp()` does not check iterator status after seeking, and the
  MVCC HTTP handler maps `nullopt` to 404. `getVersionAtTimestamp()` is the
  checked alternative.
- [`HistoryManager`](../../include/storage/history_manager.h) writes immutable
  `hist:<base_key>\0<8-byte-HLC>` entries through a caller-owned transaction.
  It is distinct from `MVCCStore`'s `<base_key>\0<8-byte-HLC>` records; neither
  store mirrors the other. `TransactionManager` stages history only when its
  optional borrowed pointer is configured. The setter is present in tests but
  no production source binding was found, so production TransactionManager
  writes do not establish this history and its time-travel methods return
  absence/empty results when unconfigured. The separate HTTP `MVCCStore` does
  not bridge that gap. Production ownership, timestamp alignment and explicit
  unavailable behavior are tracked in the
  [transaction roadmap](../../src/transaction/ROADMAP.md).
  Even when configured, `HistoryManager::getAtTimestamp()` conflates iterator
  creation failure with no version and skips iterator-status checks;
  `listVersions()` ignores log-only scan errors and omits malformed records.
  These failure-identity gaps are tracked with the wrapper/MVCC read contracts
  in the [storage roadmap](../../src/storage/ROADMAP.md).
- [`ConflictManager`](../../include/storage/history_manager.h) persists
  `conflict:` records and `conflictset:` groupings separately from version
  history. Its write methods ignore `RocksDBWrapper::put()` failure and return
  IDs unconditionally; point reads collapse storage errors and list reads
  ignore log-only scan errors while omitting malformed records. Transaction
  commit can therefore report diagnostics as recorded without durable
  evidence. Production binding, checked writes and partial-set semantics are
  tracked in the [transaction roadmap](../../src/transaction/ROADMAP.md) and
  the [storage roadmap](../../src/storage/ROADMAP.md). `listConflicts()` and
  `listConflictSets()` also perform full O(N) prefix scans without pagination.
- Backup, PITR, tiering, blob, and maintenance components have their own
  interfaces and configuration. Their presence does not establish a combined
  backup/recovery or transparent-tiering guarantee.

`PITRManager` preview and replay are not aligned: preview counts and estimates
the full event range before table filtering and ignores the replay cap, while
filtered replay still applies keys without the expected `:` separator that
preview omits from its affected-table sample. A nonzero cap can bypass the
completeness check and report success after partial replay. At the HTTP
boundary, restore reads options from `body.options` but preview reads them from
the top-level body; invalid or non-array table selections can resolve to an
empty selection, which means all tables. The routes declare `admin` scope but
do not establish table-level authorization. Existing manager tests do not
exercise HTTP ingress; root-level tests are skipped in modular builds, and the
dedicated comprehensive CTest path is absent. See the [storage roadmap](../../src/storage/ROADMAP.md),
[server roadmap](../../src/server/ROADMAP.md), and
[server architecture](../../src/server/ARCHITECTURE.md). These are source and
registration findings, not evidence of executed HTTP E2E tests.

Use the [storage module README](../../src/storage/README.md),
[implementation guide](../../src/storage/IMPLEMENTATION.md), and
[header index](../../include/storage/README.md) to navigate component
ownership. For the declared API surface and conformance gaps, see the
[storage API contract summary](../api_contracts/storage.md).

`RocksDBWrapper` owns a `TransactionDB`; `open()` rejects `read_only=true`
before closing an existing DB or accessing its paths. It does not offer
read-only access, and the flag does not protect mutating maintenance methods
such as restore. Optional NVMe capability detection during construction can
also create a temporary probe file. Callers must use a separate appropriate
read-only interface.

`open()` also holds `.themis-rocksdb.lock` for the wrapper lifetime before
column-family enumeration or database open. The Windows Debug
`RocksDBProcessOwnershipTests` process test verifies that another process
cannot open the same directory, including through a local NTFS directory
junction alias, and checks lease release after graceful close or hard
termination. Other filesystem aliases, network/cluster filesystem semantics,
and writers that bypass `RocksDBWrapper` remain outside this evidence.

The `themis_server` composition root shares one `RocksDBWrapper` with
`SecondaryIndexManager` and `TransactionManager`; `HttpServer` injects them
into the entity and query handlers. Single HTTP entity PUT/DELETE use a
manager-owned RocksDB transaction: `TransactionManager` stages the OCC
`entity:<table>:<pk>` record and delegates the `rel:<table>:<pk>` record plus
index mutations to the transaction overload of `SecondaryIndexManager`.
Both record sets commit together, but TransactionManager reads `entity:` while
GET/query hydration reads `rel:`. The HTTP multi-operation batch instead uses
`WriteBatchWrapper` and updates only `rel:` plus index state, so it can leave
the transaction-owned record and OCC marker stale when interleaved with
transaction writes. NDJSON import writes raw keys directly through
`RocksDBWrapper::put`; it does not provide canonical relational, index, or OCC
visibility. See the source-backed
[server](../../src/server/ARCHITECTURE.md),
[transaction](../../src/transaction/ARCHITECTURE.md), and
[index](../../src/index/ARCHITECTURE.md) traces.

`RocksDBWrapper::restoreFromCheckpoint` currently closes the database and
removes its configured directory before checkpoint copy/reopen succeeds.
Copy/open failure can leave the prior database unavailable; restore is not a
failure-safe production recovery workflow. See the [storage roadmap](../../src/storage/ROADMAP.md#in-progress)
and do not treat the in-tree CLI or a `BackupManager` API as an operator-ready
restore procedure.

The ordinary wrapper `get` overloads collapse missing keys and RocksDB read
errors; `getWithStatus` distinguishes them. `StorageEngine::get` currently
uses the boolean overload and reports not-found on false. The entity HTTP GET
and query primary-key paths also use the optional overload, so neither should
be treated as proof of end-to-end error distinction. The source-grounded
target and validation tasks are in the
[storage](../../src/storage/ROADMAP.md), [query](../../src/query/ROADMAP.md)
and [server](../../src/server/ROADMAP.md) roadmaps. This does not change the
existing runtime contract or imply execution evidence.

Local `TransactionManager` uses ordinary `beginTransaction`, not
`beginDurableTransaction`; the default RocksDB write option is not synchronous.
Transactional `get` also collapses read errors and missing keys, while
`getChecked` returns a status. Successful local commit, the separate replication
WAL and a follower acknowledgement are distinct boundaries. See the
[transaction](../../src/transaction/ROADMAP.md),
[replication](../../src/replication/ROADMAP.md) and
[sharding](../../src/sharding/ROADMAP.md) tasks for the unresolved end-to-end
contract; no new execution or power-loss evidence is implied.

When explicitly enabled, `CrashRecoveryManager` writes terminal records to a
helper log separate from the RocksDB WAL. A pre-output log-open failure leaves
the manager's terminal decision and confirmed RocksDB outcome in memory as
`RecoveryRecordPending`; retrying the same intent republishes only the record,
without repeating RocksDB finalization or SAGA compensation. Failures after
output begins or during flush, close, or optional sync are
`RecoveryRecordUnknown` and are not blindly re-appended. This retry state is
not process-restart recovery or a durability guarantee, and the production
server composition does not enable this helper. At the explicit helper-enabled
HTTP ingress, `/transaction/commit` reports pending or ambiguous terminal-record
publication with HTTP 500, `finalization_outcome`, and
`cleanup_status: storage_finalization_confirmed`; this confirms RocksDB
finalization only, not helper-record publication. The live TCP/HTTP regression
for pending COMMIT publication verifies record-only retry and exactly-once
COMMIT publication. See the server
[API contract](../../src/server/API.md), the
[transaction architecture](../../src/transaction/ARCHITECTURE.md), and the
[finalization roadmap](../../src/transaction/ROADMAP.md) for evidence and
remaining recovery gaps.

`WriteBatchWrapper::commit` and `WriteBatchWithIndexWrapper::commit` both
reject graph-prefixed writes but acquire `graph_write_mutex_` before RocksDB
`Write`. Thus their non-graph commit sections serialize with one another and
with graph preflight/commit. The lock does not cover prior index scans or
staging and is not transaction isolation. This is source evidence of a
contention boundary, not a measured performance regression; see the
[storage architecture](../../src/storage/ARCHITECTURE.md) and
[roadmap](../../src/storage/ROADMAP.md).

Both batch commit paths use the wrapper's shared `write_options_`; the ordinary
HTTP entity PUT reaches this path through `SecondaryIndexManager::put()`.
`force_sync_on_write` controls per-write sync, while `wal_bytes_per_sync` is a
periodic WAL-sync policy, not a promise that every acknowledged write is
power-loss durable. The source warning suggests `THEMIS_ROCKSDB_SYNC=1`, but
no in-repository reader for that setting was found. The storage durability
task tracks the configuration and diagnostic contract; no crash or power-loss
test result is implied.

The `themis_server` bootstrap in `src/main_server.cpp` loads an explicit
`--config`/`THEMIS_CONFIG` file or searches its configured default locations,
then constructs `RocksDBWrapper` directly. Its `storage` mapping applies
memory-table/cache, BlobDB, parallel-tuning and compression fields, but not
`force_sync_on_write` or `wal_bytes_per_sync`; the wrapper defaults therefore
leave per-write sync false and periodic WAL syncing disabled, even when an
explicitly selected edition YAML declares a 1 MiB threshold. The default search
paths do not enumerate `config/editions/*.yaml`.

`StorageEngine::open()` is a separate route that initializes a fresh wrapper
config with only `db_path` and `enable_wal`, also leaving both sync fields at
their defaults. These are source-backed findings for the inspected entry
points, not a claim about every external caller. The configuration gap and
durability contract are tracked in the [storage roadmap](../../src/storage/ROADMAP.md)
and coordinated with the [server roadmap](../../src/server/ROADMAP.md).

`RocksDBWrapper::Config::enable_wal` and `wal_enabled` are not read when the
wrapper builds its write options: `disableWAL` comes from
`disable_wal_for_benchmark`. `getConfig()` and the server discovery response
report the configured flag, not the effective write option. The raw
`getRawDB()`/`getDB()` accessors return the database pointer without an
`OperationGuard`; `close()` drains only guarded wrapper operations, so callers
must serialize raw-handle use with close and wrapper destruction. For example,
`updates::ManifestDatabase` writes through the raw pointer with fresh
`rocksdb::WriteOptions()`, bypassing the wrapper's configured write policy.
The [storage roadmap](../../src/storage/ROADMAP.md) tracks the effective
configuration and raw-handle lifecycle contracts.

## Contract declaration versus evidence

[`storage_api_contract.h`](../../include/storage/storage_api_contract.h)
declares a binding v1.x contract for WAL durability, MVCC, recovery, backup/PITR,
tiering, and error codes. Treat these statements as normative design
declarations, not as evidence that each component currently enforces the full
contract.

The DIS-03 storage primitive is documented in the
[`storage API contract summary`](../api_contracts/storage.md) and
[`src/storage/API.md`](../../src/storage/API.md). Its focused source
[`test_mvcc_range_export.cpp`](../../tests/storage/test_mvcc_range_export.cpp)
covers snapshot visibility, tombstone mapping, cancellation, bounds, and
callback failure; source presence and registration are not execution evidence.

The contract-hardening suite
([`test_storage_contract_hardening_focused.cpp`](../../tests/storage/test_storage_contract_hardening_focused.cpp))
defines in-process `MockWal`, `MockKvStore`, `MockMvccTx`, and
`MockPitrManager` fixtures. Its STR-01–STR-16 cases exercise those fixtures and
the header's classification helpers; they do not call the real WAL, MVCC,
backup, or PITR implementations. In particular, its recovery behavior is a
mock replay function, not a real crash/restart test.

Separately,
[`test_storage_engine_prod.cpp`](../../tests/storage/test_storage_engine_prod.cpp)
uses RocksDB to check `StorageEngine` lifecycle, CRUD, and callback scans. It
does not join `StorageEngine` writes to `WALStorage` or establish the full
cross-component contract.

[`tests/test_mvcc_wal_integration.cpp`](../../tests/test_mvcc_wal_integration.cpp)
uses a real `RocksDBWrapper` with its internal WAL enabled and tests MVCC
timestamp reads, version scans, garbage collection, and database close/reopen
persistence in its source. It does not call the separate `WALStorage` API, prove
WAL ACK ordering or PITR, or establish transaction-manager guarantees. Test
source or CTest registration is not evidence that it ran or passed; no execution
result for it is claimed here.

[`test_wal_process_crash.cpp`](../../tests/storage/test_wal_process_crash.cpp)
and its [`wal_crash_worker.cpp`](../../tests/storage/wal_crash_worker.cpp)
helper add source-level POSIX process coverage for separate `WALStorage`: the
worker fsyncs each PUT, waits for a parent permit between operations, and is
SIGKILLed after acknowledged writes at rotation or checkpoint boundaries. The
test checks exact PUT replay after reopen. It does not kill inside an active
write/fsync/rotation/checkpoint syscall and does not cover backup/restore or
RocksDB index consistency; it has not been executed, so it is not run evidence.

[`test_streaming_ingest_retry_queue.cpp`](../../tests/storage/test_streaming_ingest_retry_queue.cpp)
checks that the internal requeue helper excludes a committed prefix and places
the failed suffix before newer queued PUTs for a supplied later-chunk offset.
[`test_streaming_ingest_rocksdb_failure.cpp`](../../tests/storage/test_streaming_ingest_rocksdb_failure.cpp)
now injects an error into a real later RocksDB WAL-file append and checks the
failed offset, committed prefix, retry ordering with a concurrently queued PUT,
and close/reopen values. This test source has not been built or run; it is not
execution evidence. `RocksDBWrapper::Config::env` is a borrowed pointer and
must outlive its wrapper and RocksDB handles.

Focused suites under `tests/storage/` are registered by
[`tests/storage/CMakeLists.txt`](../../tests/storage/CMakeLists.txt); that
registration does not establish that a target was built or passed.

The file-backed WAL suite in [`tests/test_wal_storage.cpp`](../../tests/test_wal_storage.cpp)
was executed through a separately linked Windows runner: all 29 tests passed,
including 10,000 seeded single-bit cases, 1,024 seeded two-bit cases, 256
seeded single-bit and 384 seeded two-bit cases across 12 segments with varied
payload lengths, rejection
of incomplete records in earlier segments without truncation, and fail-closed
handling of corruption in a later segment. Tail truncation is limited to the
latest segment. The regular CMake
focused target remains blocked by an unrelated generated-gRPC compiler error;
the standalone suite alone does not establish process-crash recovery or
quarantine behavior. Separately, [`WALProcessCrashRecoveryTests`](../../tests/storage/test_wal_process_crash.py)
passed 50 CTest iterations with real child-process termination after
parent-observed fsynced ACKs and exact replay verification, including
segment-rotation coverage. It does not kill during an in-flight append/fsync
and does not cover RocksDB primary/index consistency, checkpoint, or backup
restore. The separate replication regression
`WALChecksumTest.InvalidSerializedEntryAbortsRecovery` also passes in a
standalone Windows runner; the full replication suite has not been run. The
Developer LLM Wiki currently has no dedicated replication module page, so the
replication finding was checked against its API, roadmap, source, and test.

The ACK-boundary harness also passed a local Windows 1,000-iteration run:
783 iterations crossed segment rotation, with 1,000 result records in
`build-msvc-windows-debug/test-results/wal-process-crash-1000.json`.
Its optional `--report` output identifies the scenario and seed, per-iteration
ACK/segment counts, elapsed time, and running/passed/failed status. The standard
50-iteration CTest writes `test-results/wal-process-crash.json` below the build
directory. These are local results, not evidence of scheduled nightly execution
or uploaded CI artifacts. The first iteration now deliberately reaches rotation
so even a one-iteration smoke run exercises that boundary.

On 2026-12-07, the Windows Release `test_wal_process_crash_worker` rebuilt
successfully. `WALProcessCrashRecoveryTests` and
`WALProcessUnobservedAppendTests` both passed CTest (1/1 each, 50 iterations
each); 46 ACK-boundary and 42 unobserved-append iterations crossed segment
rotation. Reports are in
`build-msvc-windows-release/test-results/`. These runs do not prove a kill
inside an append/fsync syscall or execute the separate POSIX checkpoint test.

The current PR preflight checks report and registration contracts; the
scheduled/manual sanitizer caller requests 1,000 iterations with secondary
JSON uploads. Workflow contracts and historical local Windows runs do not
establish that Linux/sanitizer jobs or GitHub uploads succeeded.

`WALProcessUnobservedAppendTests` adds a second scenario: after N observed ACKs,
release one more append, then kill without awaiting its ACK. Recovery must
contain N or N+1 exact entries. Only the worker's explicit count-mismatch
result with exactly one extra entry permits a second content-verification run;
corruption and missing acknowledged entries fail immediately. The JSON reports
record recovered count and requested kill delay. The sanitizer caller requests
1,000 iterations per scenario. This is a timing race, not a proof of
interruption inside a particular write/fsync syscall; a missing ACK does not
establish that a write was not committed.
The local Windows run passed 1,000/1,000 iterations, with 764 rotations:
762 recovered the extra PUT and 238 recovered only the acknowledged prefix.
The evidence is in `build-msvc-windows-debug/test-results/wal-unobserved-append-1000.json`;
Linux/sanitizer execution is still unverified.

Both scenarios now validate recovery in two fresh processes per crash. The
second uses the exact count accepted by the first, with no uncertain append
allowance, and must preserve every segment name, size and exact byte contents.
Both local 50-iteration CTests passed with this check (100 crashes and 200
validated reopens). Report fields `verified_reopens`,
`wal_bytes_before_recovery` and `wal_bytes_after_recovery` distinguish replay
stability from possible first-recovery truncation. No actual torn-tail
occurrence is claimed merely because this measurement exists. This does not
prove idempotent application to RocksDB or secondary indexes.

First recovery now has a separate exact-byte check (2026-11-04): no segment
may be added or removed, all older segments must stay identical, and only the
numerically newest segment may shrink to an identical prefix when an append
was released without observing its ACK. ACK-boundary recovery allows no
mutation. Both local 50-iteration crash suites passed with these checks.
These byte snapshots are small test-fixture data, not a production backup
or a replacement for the worker's full entry validation.
An ad-hoc local campaign on 2026-11-04 also passed all 40 byte prefixes of a
final 39-byte frame after a real writer kill, with exact expected replay and
repeat byte stability. All 18 payload/CRC byte bit-flips and 36 partial
older-segment tails failed closed twice without mutation. The report
`build-msvc-windows-debug/test-results/wal-tail-boundaries-20261104.json`
contains 94 cases, 80 successful reopens and 108 failed opens (189 verifier
processes including one count probe), in 31.203 s. The fixture ACKed 12 writes
before deliberate disk faults; partial tails test preservation of entries
1..11, not loss of an ACK caused by termination alone. This is not CI-registered
or targeted syscall/primary-store evidence.
The campaign is now checked in as
[`test_wal_tail_boundaries.py`](../../tests/storage/test_wal_tail_boundaries.py)
and called by the scheduled/manual sanitizer lane, with `wal-tail-boundaries.json`
and failure-directory uploads. Local execution passed all 94 cases again
(80 successful reopens, 108 closed failures, 189 verifier processes, 21.146 s).
64 focused tests plus 35 subtests, actionlint and caller Bash syntax passed.
The new report fingerprints the worker, campaign and shared crash harness;
fixture layout changes fail explicitly. Historical ad-hoc evidence is unchanged,
and configured GitHub invocation is not a successful execution/publication claim.
The checked-in campaign subsequently expanded to all three older segments,
36 incomplete-frame cuts per segment. `affected_segment` distinguishes the
repeated offsets in results and retained reproduction metadata. Local report
`build-msvc-windows-debug/test-results/wal-tail-all-segments.json` passed
166 cases: 80 successful reopens, 252 closed failures, 333 verifier processes
(43.566 s). Older segments stayed byte-identical on both failed opens; all
38 nonempty partial latest tails were repaired exactly. The exact per-segment
fault sets and existing contracts passed 64 tests plus 35 subtests.
Historical 94-case evidence is unchanged; GitHub/sanitizer execution and
targeted syscall/primary-store evidence remain open.
Boundary cases now also copy their injected WAL into `before-recovery/`
before any verifier. Snapshot I/O failure stops recovery; failing cases retain
the original injected bytes alongside current `wal/`. A real-worker diagnostic
count mismatch after tail repair preserved exact 79-byte input and 78-byte
output, with a failed report (`wal-tail-forensic-diagnostic.json`).
The full campaign passed again (`wal-tail-forensic-retention.json`, 166 cases,
80 successful reopens, 252 closed failures, 333 processes, 40.822 s).
66 focused tests plus 37 subtests passed, including both recovery paths and
snapshot failure. This demonstrates test evidence retention, not a production
defect or backup/power-loss guarantee; historical reports remain unchanged.
The campaign now flips the low bit at each of the 198 payload/CRC byte
positions in all twelve fixture frames, including earlier frames in the newest
segment. Each corruption fails closed twice without WAL changes.
Results and retained reproduction metadata carry absolute `segment_byte_offset`;
unexpected older-segment lengths fail the fixture contract explicitly.
Local `build-msvc-windows-debug/test-results/wal-all-frame-corruption.json`
passed 346 cases: 80 successful reopens, 612 closed failures, 693 verifier
processes (83.410 s). Exact per-frame byte sets, fingerprints and cleanup
were independently verified; 67 tests plus 39 subtests and syntax checks passed.
Historical reports remain unchanged. This is one bit per payload/CRC byte,
not every bit/header field or targeted syscall/primary-store/sanitizer evidence.
The subsequent header campaign flips the low bit at each magic, sequence and
entry-type byte (frame offsets 0..12), covering 156 positions in all twelve
frames. Every fault fails closed twice without mutation; absolute offsets are
included in results and retained reproduction metadata.
`build-msvc-windows-debug/test-results/wal-all-frame-header-corruption.json`
passed 502 cases: 80 successful reopens, 924 closed failures, 1,005 verifier
processes (120.286 s). Exact header/payload/CRC sets, fingerprints and cleanup
were independently checked; 67 tests plus 40 subtests passed.
Length fields (13..20) remain separate because corrupted lengths may resemble
an incomplete newest tail. No blanket length-corruption rejection, all-bit,
targeted syscall, primary-store or successful sanitizer coverage is claimed;
historical reports remain unchanged.
An explicit probe of all 64 individual bits across the eight tail-frame
key/value length bytes (absolute offsets 91..98) exposed a remaining data-loss
gap. On a fixture with 12 fsynced ACKed PUTs, 61 mutations made recovery report
`TruncatedTail`, replay only 11 entries, and truncate the latest segment from
117 to 78 bytes; three smaller declared lengths reached CRC validation and
failed closed. The worker exited 6 on its 61 post-recovery count assertions.
This was the confirmed pre-remediation gap; per-bit outcomes are in
`build-msvc-windows-debug/test-results/wal-tail-length-all-bits.json`.
Following maintainer approval, new WAL appends now use v2 framing: distinct
magic, a header CRC validated before lengths, payload CRC, and an independent
checksummed commit boundary. Legacy v1 frames remain readable without rewrite;
ambiguous full-header v1 tails fail closed without modifying bytes. V2 records
may follow v1 records in a segment. A v1 binary cannot read v2 frames, so
rollback after the first v2 append requires restoring a pre-upgrade WAL/data
backup; in-place downgrade is unsupported.
Focused source regressions cover all 64 length bits, mixed-format replay,
legacy-tail preservation, and an interrupted v2 body. These additions have not
yet been executed on the current merge and do not close STO-01.
All eight bit positions at every non-length header, payload and CRC byte were
also tested across the fixture: 2,832 faults, each rejected twice without
mutation. The independent report
`build-msvc-windows-debug/test-results/wal-all-protected-bits.json` passed
2,980 cases (80 successful reopens, 5,880 failed opens, 5,961 verifier
processes, 826.929 s); per-segment byte/bit sets, fingerprints and cleanup
were checked, and 67 tests plus 40 subtests passed. The eight length fields
remain excluded because of the data-loss result above.

With `--report`, failed iterations retain report-adjacent `*-failures/iteration-*`
directories with pre-recovery and failure-time WAL, reproduction parameters
and error. The report's `failure_artifact` field identifies the unique directory.
Early writer failures may have no WAL or pre-recovery snapshot. Successful
iterations still clean up, and retention I/O failures propagate. The nightly caller
declares these directories for secondary upload; GitHub publication is still
unverified. This test evidence retention is not production backup/quarantine.
Workspaces are now created directly in the evidence root to avoid losing
original WALs on post-failure copy errors. A diagnostic `failure.txt` write error
preserves the workspace and appears as `retention_error` alongside the original
failure. An unwritable evidence root fails before the writer starts; successful
cleanup may leave an empty root. Both local 50-iteration CTests and 37 focused
tests plus 14 subtests passed. A real worker retained both WAL states after a
deliberate recovery failure and an actual diagnostic filesystem write error.
Failed iterations now also retain combined writer stdout/stderr as UTF-8
`writer.log`, saved after process shutdown and reader join. Consumed ACKs
and remaining diagnostic lines are included, not unflushed child buffers.
Transcript I/O failure fails the run and preserves any original writer error
in the report. Both 50-iteration crash suites and 40 focused tests plus 14
subtests passed; a real failed iteration retained all 12 ordered ACKs.
Writer pipe/read decoding errors now propagate through the ACK queue.
Unconsumed errors are checked after reader join, so an error after the last
ACK still fails before recovery and retains the partial transcript. Both
50-iteration crash suites and 42 focused tests plus 16 subtests passed.

The fully hardened harness was revalidated locally at 1,000 crashes per
scenario on 2026-11-04 (4,000 verified reopens). ACK-boundary: 783 rotations,
no byte changes, 378.079 s. Unobserved append: 758 rotations, 635 additional
PUTs, 365 prefix-only recoveries, 174 permitted first tail repairs, 560.185 s.
Reports `wal-process-crash-hardened-1000.json` and
`wal-unobserved-append-hardened-1000.json` under the Windows build's
`test-results/` are distinct from older scale evidence. Both successful
evidence roots were empty; 42 focused tests plus 16 subtests passed.
This is not sanitizer/GitHub execution or targeted syscall/primary-store proof.
New reports now include `worker_sha256` and `harness_sha256` from files read
before iterations, with start/end equality required for `passed`. Both local
50-iteration crash suites and 46 focused tests plus 16 subtests passed.
Fingerprint I/O errors fail explicitly. This is file identification, not
dependency-DLL/compiler/build attestation; changes reverted between checks are
not detected. Earlier scale reports are not retroactively fingerprinted.
Reports are now atomically checkpointed after each validated iteration, with
elapsed time and status `running` until final checks pass. Hard parent
termination leaves the last completed prefix, not proof of the next iteration
or successful completion. Progress-write errors stop further iterations.
Both 50-iteration crash suites and 60 focused tests plus 33 subtests passed.
The forced-parent regression validates reporting with test-only iteration
results, not WAL recovery; atomic replacement is not power-loss durability.

The sanitizer-nightly caller now uses `-fno-sanitize-recover=all` for C/C++
in both modes, preventing recoverable UBSan errors from returning success.
The harness also rejects recognized ASan/LSan/UBSan/TSan/MSan diagnostic
headers and source-location-prefixed UBSan errors independently of exit status.
It checks the writer before ACK acceptance and after reader join, and both
verifier stdout/stderr including N+1 retries. Both 50-iteration crash suites
and 53 focused tests plus 30 subtests passed. These diagnostic-text tests do
not execute instrumented sanitizer binaries; signature detection is not
exhaustive and cannot inspect unflushed output.
Verifier timeout errors now preserve captured stdout/stderr with byte-safe
`repr`, expected replay count and the chained original timeout. The existing
30-second deadline applies to each process, including N+1 retries; a timeout
never grants another retry. Failed reports and retained `failure.txt` include
the diagnostics. Both 50-iteration crash suites and 57 focused tests plus 33
subtests passed, including a real subprocess timeout with flushed output.
This is harness diagnostics, not measured production recovery latency.
Local contract tests and executed Bash flag selection pass, not sanitizer
runtime execution. The inspected develop run
[41760710588](https://github.com/makr-code/ThemisDB/actions/runs/41760710588)
failed compiling `src/sharding/raft_state.cpp` (`spdlog` undeclared) before
validation. The build/CI wiki index inspected at the time was a 2026-11-02
snapshot; this historical note does not establish a current inventory or
successful CI run.
Revision comparison on 2026-11-04 shows the failing run built
`d66b7a7f4f50e08c3bebeb8b5ef57d28745b2da5`. Its new Raft error paths use
`spdlog::error` without a direct include; those paths are not present in this
follow-up workspace. The local configured Raft object build passes, but it
does not fix or validate the different develop revision. See the
[sharding roadmap](../../src/sharding/ROADMAP.md) for the exact compilation
scope. Neither a linked sharding build nor sanitizer runtime success is claimed.

The current gap-by-gap assessment and follow-up test requirements are in the
[API contract summary](../api_contracts/storage.md). Do not silently promote
the mock test cases to implementation conformance evidence.

## Performance and examples

[`bench_storage_release_gates.cpp`](../../benchmarks/storage/bench_storage_release_gates.cpp)
uses in-memory mocks and explicitly performs no real RocksDB or disk I/O. Its
thresholds and conditional CMake registration are not measured production
performance or proof of a release gate. The target is enabled only when
`THEMIS_BUILD_BENCHMARKS` is on and Google Benchmark is available.

The
[schema/layout example guide](../../include/storage/examples/README.md)
labels `schema_layout_advisor_example.cpp` as specification/planned API. Its
advisor calls are commented out and its output is simulated; do not treat it as
a current implementation or verified recommendation.

## Generated reference artifact

The separately generated
[storage Doxygen page](../../src/storage/DOXYGEN.md) reports a successful
Doxygen 1.9.8 run covering 164 C/C++ files and 547 compounds; its warning log
contains 656 untriaged warnings. This documents Doxygen generation only, not
runtime conformance or test execution. The generated artifact was not edited as
part of this documentation update.

## Source priority and freshness

For behavior, use the public header and matching implementation first, then
focused tests and module documentation. The storage contract header defines
normative intent; implementation and test evidence determine what is currently
demonstrated. Root governance remains authoritative for release status.

This page was manually curated and linked; the generated wiki source inventory
was not regenerated as part of this merge resolution. `WIKI_STATUS.json`
records an incremental snapshot generated 2026-11-30 with 1,462 removed and
1,057 changed sources; it is not evidence of a fresh full-source scan or of
validated behavior in this unmerged worktree.
