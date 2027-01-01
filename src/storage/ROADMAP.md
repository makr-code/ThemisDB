---
Author: "ThemisDB Contributors"
Created: "2026-07-19"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../ROADMAP.md"
  - "../../include/storage/storage_engine.h"
  - "../../include/storage/tiered_storage.h"
  - "../../include/storage/wal_storage.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/storage/mvcc_store.h"
  - "../../include/storage/hlc.h"
  - "../../src/storage/hlc.cpp"
  - "../../src/server/mvcc_api_handler.cpp"
  - "../../tests/storage/test_mvcc_range_export.cpp"
  - "../../tests/test_mvcc_store.cpp"
  - "../../include/storage/streaming_ingest_manager.h"
  - "../main_server.cpp"
  - "../../tests/storage/test_streaming_ingest_rocksdb_failure.cpp"
  - "../../tests/storage/CMakeLists.txt"
  - "../../benchmarks/storage/CMakeLists.txt"
  - "../../benchmarks/storage/bench_storage_release_gates.cpp"
  - "../../benchmarks/storage/bench_storage_dedicated_gates.cpp"
  - "../../tests/storage/test_wal_process_crash.cpp"
  - "../../tests/integration/CMakeLists.txt"
  - "../../tests/integration/test_storage_engine_soak.cpp"
  - "../../research/implementation_influence/by_module.md"
  - "RESEARCH.md"
  - "wal_storage.cpp"
  - "rocksdb_wrapper.cpp"
  - "mvcc_store.cpp"
  - "streaming_ingest_manager.cpp"
  - "tiered_storage.cpp"
  - "backup_manager.cpp"
  - "storage_engine.cpp"
Related_Issue: "#7456"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Storage Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: current | source inventory checked: 2026-10-31; execution status not revalidated -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

## Current Status

### PITR complete, isolated and reversible (2027-01-01)

- [~] **P0 source implementation:** `PITRManager` now rejects incomplete
  identity/before-image history, prohibits partial replay, fences wrapper and
  changefeed publication, and stages primary, secondary-index, history and OCC
  effects in one synchronous-WAL transaction. Auto-backup creates a real
  reopenable RocksDB checkpoint rather than only a snapshot tag.
- **Bounded implementation limit:** the focused in-process and subprocess crash
  tests are added, but this entry remains open until their current-build CTest
  evidence is recorded. Product acceptance still excludes power-loss,
  filesystem-cache writeback and deployment-level qualification.

### P0 direct/batch write completion contract (2026-12-19)

- [~] `RocksDBWrapper` now exposes explicit completion outcomes for direct
  put/delete, atomic `putBatch`, transactions, `WriteBatch`, and
  `WriteBatchWithIndex`. Checked staging methods reject partial batch admission.
  Synchronous backend errors are classified as `DurabilityUnconfirmed`;
  unsupported synchronous durability is `UnsupportedDurability`. There is no
  asynchronous fallback or automatic retry.
- **Critical caller inventory:** synchronous/schema state transitions in
  `metadata/schema_manager.cpp`, durable snapshot-pin publication/release in
  `storage/mvcc_snapshot_pins.cpp`, Raft database watermark/application paths
  in `sharding/raft_db_state_machine.cpp`, and adapter-manifest application in
  `sharding/adapter_manifest_state_machine.cpp` now acknowledge only
  `CommitOutcome::Committed`. Server/index/cache ingestion still commonly uses
  the boolean compatibility surface, which also fails closed and maps only
  `Committed` to `true`; those callers have no durability downgrade path.
- **Focused source coverage:** `test_rocksdb_typed_read_lifecycle.cpp` covers
  transaction, direct-write, `WriteBatch`, and `WriteBatchWithIndex`
  synchronous-sync fault classification, plus all-or-nothing rejection after
  failed checked staging. `tests/storage/test_rocksdb_wrapper_process_crash.py`
  and `rocksdb_wrapper_process_crash_worker.cpp` add real subprocess
  termination coverage through the production wrapper APIs. The worker requests
  `SynchronousWal`, accepts only `CommitOutcome::Committed`, is killed after the
  acknowledged commit while holding the RocksDB directory, and is followed by
  a fresh-process exact-value/absence check for every acknowledged prefix. The
  exact focused target is `RocksDBWrapperProcessCrashTests`.
- **Process/filesystem evidence limit:** the harness is designed to exercise
  process-crash recovery, outcome classification, and acknowledged-value
  visibility on one local filesystem. Fresh restore/process-crash protocol
  execution passed 3/3 on 2026-12-28, and the final reviewer reported no
  findings. This does not establish power loss, storage/cache writeback,
  corruption, network/FUSE filesystems, emulated storage, kill-inside-an-active
  fsync/syscall, representative-hardware release behavior, 24/72-hour soak,
  sanitizer, cross-process/deployment qualification, or other platforms.

The source tree contains the storage, MVCC, WAL, backup/PITR, blob/tiering, and integrity components listed below. Their presence does not establish a combined transaction path, deployment configuration, or blanket production-readiness claim. `StorageEngine` production-mode dependency checks are implemented in `storage_engine.cpp`; other status claims require matching current execution evidence.

Storage-side provider/consumer gaps are tracked by
[WR-05](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog),
[WR-06](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog), and
[WR-08](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog). The relevant
owner, injection and failure contracts remain in this module's provider/consumer
roadmap until executed host evidence exists.

### STO-01 / STO-07 / STO-10 follow-up (2026-11-02)

- [~] **STO-01 — partially implemented:** `WALStorage::open()` exposes structured recovery status, strict-by-default recovery, configurable timeout (zero unlimited; negative rejected), final-tail handling, explicit corrupt-segment quarantine, and failure propagation for callback/I/O errors. Replication deserialization failure now aborts recovery. Process-crash, focused test-execution, and ≤5% replay-regression evidence remain open.
- [~] **STO-01 versioned framing (2026-11-30):** The approved v2 writer adds a header CRC checked before lengths and a separately checksummed commit boundary. Legacy v1 frames remain readable without rewrite; ambiguous full-header v1 tails fail closed without modifying bytes. New v2 records may follow v1 records, but a v1 binary cannot read them; rollback requires restoring the pre-upgrade WAL/data backup. Focused all-64 length-bit, v1/v2 replay, and incomplete-v2-tail regressions are added but have not yet been executed; no closure or performance claim is made.
- [~] **STO-07 — partial source coverage, not executed:** `tests/storage/test_wal_process_crash.cpp` starts a POSIX WAL worker with `fsync_on_write=true`, blocks it between operations, sends `SIGKILL` after acknowledged appends at rotation and checkpoint boundaries, then checks that recovery replays exactly the acknowledged PUTs. It does not kill inside an active write/fsync/rotation/checkpoint call and does not cover backup/restore or RocksDB index consistency. Test execution and all required run artifacts remain open.
- [~] **STO-10 — implementation and focused Linux regressions verified; cross-platform/release evidence remains open:** batch admission is all-or-nothing; WriteBatch chunks are atomic and failed chunks plus suffix are retained in order. The real RocksDB WAL-append fault regression checks the reported offset, committed prefix, suffix ordering ahead of a newer concurrent PUT, retry result, and close/reopen persistence. On Ubuntu 24.04.5 LTS with CMake 3.31.6 and GCC 13.3.0, the focused targets built and both registered CTests passed (2/2) on 2026-12-01:
  - Build: `cmake --build /tmp/themis-sto10-min-build --target module_storage_test_streaming_ingest_rocksdb_failure_focused module_storage_test_streaming_ingest_retry_queue_focused -j4`
  - Test: `ctest --test-dir /tmp/themis-sto10-min-build -R 'test_streaming_ingest_(rocksdb_failure|retry_queue)_StorageFocusedTests' --output-on-failure`
  The WAL-append fault test sets `sync_wal=false` and reopens RocksDB before retrying. This does not verify same-writer in-process recovery, fsync/crash durability, other platforms, or release workflows; those gates remain open.
- **Evidence gates:** The sanitizer workflow is configured for storage-changing PRs and scheduled/manual runs; each requests 1,000 iterations per WAL crash scenario and declares JSON/failure artifacts. Scheduled run `46341243007` failed during configure because `SPIRV-Headers` was unavailable; this change adds that package to both Linux sanitizer setups, but validation and secondary WAL-report upload still require a successful rerun. The bounded `RocksDBWrapperProcessCrashTests` restore/process-crash protocols now have fresh 3/3 execution evidence, while POSIX checkpoint-boundary, in-syscall, backup/index coverage, the ≤5% replay benchmark against a recorded baseline, power-loss and 24/72-hour release evidence remain open. The historical RocksDB primary-store evidence is separate from this 2026-12-28 bounded run. A local Linux configure attempt on 2026-11-30 also stopped because RocksDB was unavailable; no Linux CTest result is claimed.

## In Progress

- [ ] **Storage index rebuild gate (Target: 2026-Q4):** Remove the old
  untagged scalar-index format by rebuilding every regular, composite, sparse,
  and partial index. Upgrades must fail operational readiness checks until the
  rebuild completes; no dual-read fallback is planned.

- [ ] Provide the storage primitives required by the
  [unified Themis WAL program](../../ROADMAP.md#unified-themis-wal-program-planned-2026-12-01)
  (Target: v3.0.0). Stream isolation, durable cutover and retention must be
  specified and verified before independent consumers share physical segments;
  RocksDB retains its own WAL.
  - **WAL-U1 ownership preparation (2026-12-05, source complete; execution open):**
    `WALStorage::open()` now establishes a non-blocking exclusive OS lock on
    the stable `.themis-wal.lock` file before it enumerates or mutates WAL
    segments. The lock is retained for the complete `WALStorage` object
    lifetime and released by RAII after normal close, unwind, or process death.
    Same-process and cross-process conflicts, lock-path I/O errors and
    lock-system errors fail closed without replay or segment creation. The file
    is never truncated, renamed or unlinked.
  - **RocksDB directory ownership (2026-12-07):** `RocksDBWrapper::open()`
    now acquires a permanent `.themis-rocksdb.lock` lease before RocksDB column
    family enumeration or `TransactionDB::Open()`. The lease is retained by RAII
    for the wrapper lifetime and released on close or failed open. A same-process
    second wrapper and cross-process child/probe pairs for the same directory
    failed closed in direct Windows Debug regressions. The Python process
    harness also proved lock release after graceful close and hard process
    termination, with `.themis-rocksdb.lock` retained. Network mount and
    filesystem-alias behavior, cluster-wide ownership and migration remain open.
  - **Ownership boundary:** this is cooperative writer fencing for one
    configured directory, not a defense against writers that bypass
    `WALStorage`. It carries no persistent logical stream identity, does not
    supply a migration generation anchor, and does not make separate WAL
    directories or their payload/recovery contracts interchangeable. `WAL-U1`
    stream identity, manifest/migration, retention, cutover, and shared-service
    work remain open. Filesystems without the required native lock semantics
    are unsupported for this ownership contract.
  - **Bounded consumer pilot:** the sharding
    `WALManagerSharedOwner` now permits explicitly registered 2PC participant,
    metadata and canonical coordinator streams to lease one physical
    `WALStorage` object. This does
    not weaken the lock: a second physical owner for the directory is still
    rejected. The pilot rejects unmarked/unknown-stream records and disables
    retention/checkpoint/truncation; it is source coverage, not WAL-U1 closure
    or cross-module migration evidence. On 2026-12-06 the Windows Release
    `TwoPhaseCommitFocusedTests` CTest passed (35.92 s), including real-file
    coordinator close/reopen, stream isolation and pre-I/O rejection of
    contradictory decisions and bound-identity mismatches. The same day's
    `TwoPhaseCommitParticipantWalTests` passed 1/1 in 3.17 seconds, and its
    mixed-domain process case passed five direct repetitions. A Windows child
    used one owner for all three registered domains: metadata sequence 2,
    participant 4/6/7 (PREPARE/COMMIT_INTENT/COMMIT), and coordinator 3/5/8
    (BEGIN/decision/completion). The production metadata facade and a real
    `TwoPhaseCommitParticipant` ran under the actual coordinator. After the
    synchronous completion ACK, the live child held the exclusive lock and
    was hard-terminated without unwind; strict parent reopen recovered the
    exact record and semantic states, including participant `COMMITTED` and
    coordinator `COMPLETED` with timestamp 424242. The mixed-domain child and
    parent assert recovery across at least two segments using a 512-byte
    rotation threshold. This is not evidence for process interruption inside
    append/flush or during rotation, quorum, production startup, DB apply, or
    power loss. Separate Windows test-hook cases inject a
    post-header write failure and a data-record flush error; strict reopen
    verifies rollback of the incomplete frame and recovery of a complete but
    unconfirmed frame, respectively. These do not simulate process termination
    during a syscall or power loss.
  - The ownership lock protects only cooperative writers that contain this
    contract. Older binaries do not know or observe `.themis-wal.lock`; mixed
    old/new operation therefore requires external writer fencing and an
    operator-controlled offline cutover. It is not a supported safe
    rolling-upgrade claim. Operators and maintenance code must not delete,
    rename, replace, or recreate the lock file or its containing directory
    while a `WALStorage` instance owns it.
  - Focused source coverage adds same-process conflict, lock-file stability,
    lock I/O failure, cross-process conflict, graceful close/reopen, and
    crash/restart cases. The cross-platform test is registered as
    `WALProcessOwnershipTests`; platform-specific results are recorded
    separately below.
  - Windows symlink creation is privilege/Developer-Mode dependent and is not
    used as a reason to skip the storage test. The in-process test uses a
    non-regular lock path without privilege assumptions; the process harness
    additionally creates a real NTFS junction with `mklink /J` and verifies that
    `WALStorage` rejects the reparse-point lock without creating a segment.
    A junction is a directory reparse point, and `CreateFileW` may reject that
    fixture through directory-open semantics before the explicit
    `FILE_ATTRIBUTE_REPARSE_POINT` inspection. This proves the observed junction
    fail-closed path, but it does **not** prove traversal of a file symlink or
    file reparse point. That Windows file-reparse evidence remains unexecuted
    until a CI/operator account has the required symlink privilege or Windows
    Developer Mode.
  - The cross-process conflict assertion accepts only a result whose error
    explicitly reports `cannot exclusively lock WAL directory`; generic
    `OPEN_FAILED` outcomes cannot satisfy the second-writer conflict case.
    Reparse/non-regular-path rejection is asserted separately and is never
    counted as ownership-lock contention evidence.
  - On 2026-12-05, the ownership process harness required a bounded
    asynchronous marker reader because linked modules emit startup logs before
    the `OWNED`/`CLOSED` protocol markers. The repaired
    `WALProcessOwnershipTests` passed in 1.32 seconds on the existing Windows
    Release binary without rebuilding.
  - Windows Release verification is now complete for the narrow ownership
    block: `WALStorageFocusedTests` passed under strict evidence,
    `WALProcessOwnershipTests` passed, and both
    `WALProcessCrashRecoveryTests` and `WALProcessUnobservedAppendTests`
    passed with 50 crash cases each. This is not full WAL-U1 acceptance:
    Windows file-symlink evidence and POSIX execution remain open, and the
    lock still does not fence legacy binaries that bypass the new contract.
  - `MetadataWALRecoveryFocusedTests` is not lock-contention dominated: its
    existing Release binary completed the 10,002-write
    `BoundedReadsRejectEvictionWhileShardReplaysFullWAL` case in 206.622
    seconds and the remaining 29 cases in 83.238 seconds (289.860 seconds
    aggregate, direct per-group runs). Lock acquisition occurs only when a
    WALStorage owner is opened; this test spends its time in synchronous writes,
    replay, and repeated full-suite fixtures. The 300-second CTest timeout is
    therefore a workload/budget-margin issue rather than evidence of a lock
    deadlock. A subsequent isolated rerun of the unchanged registered CTest
    passed in 136.40 seconds, confirming substantial filesystem/cache
    variability and no reproducible ownership-lock hang.
  Windows local evidence on 2026-12-01: the registered
  `WALProcessCrashRecoveryTests` and `WALProcessUnobservedAppendTests` each
  passed 50 process-kill iterations against `WALStorage` with synchronous
  writes and repeated reopen checks. Commands:
  `cmake --build C:\Projects\ThemisDB\build-wal-compat --target test_wal_process_crash_worker --parallel 2`
  and `ctest --test-dir C:\Projects\ThemisDB\build-wal-compat -C Release -R "^WALProcess(CrashRecovery|UnobservedAppend)Tests$" --output-on-failure --no-tests=error -j 1`.
  The reports under that build's `test-results` contain the iteration
  outcomes and binary/harness hashes. This is not the separate POSIX
  checkpoint-boundary test above, a power-loss test, or evidence of
  2PC/Raft/replica application; the STO-07 and release gates remain open.
  Windows Release rerun on 2026-12-07: the worker target rebuilt successfully;
  both registered CTests passed (1/1 each; 50 iterations each), with 46 ACK-boundary
  and 42 unobserved-append iterations crossing segment rotation. The reports
  are in `build-msvc-windows-release/test-results/`. This still does not test
  interruption inside an append/fsync syscall or the POSIX checkpoint case.
  The registered `WALStorageFocusedTests` timeout is 600 seconds because
  the suite includes two 10,000-case file-backed corruption campaigns.
  On Windows the registered CTest passed in 80.83 seconds after two earlier
  180-second CTest timeouts; a prior direct run passed all 41 cases in
  218 seconds. These timings are local evidence, not a performance guarantee.

### Core-to-client contract hardening (source review 2026-11-30)

- [~] **STO-KEY-01: Remove silent legacy key parsing and enforce the canonical grammar** (Target: v2.5.0 beta).
  - **Scope / owners:** storage owns `include/storage/key_schema.h` and
    `src/storage/key_schema.cpp`; update direct readers in
    `src/index/vector_index.cpp`, `src/index/secondary_index.cpp`,
    `src/query/query_engine.cpp`, and `src/server/query_api_handler.cpp`.
    Query owns removal of its unprefixed reads under `QRY-KEY-01`
    ([query roadmap](../query/ROADMAP.md)); coordinate entity-schema discovery
    with [`META-CONTRACT-01`](../metadata/ROADMAP.md#meta-contract-01-keyspace-bound-discovery).
  - **Source evidence (pre-cutover):** `KeySchema::parseKeyType()` classified every
    unrecognized key as `DOCUMENT`; `extractPrimaryKey()` returns an
    unseparated key unchanged. The public header documented pre-1.5 bare keys,
    the implementation comments retained the fallback, and
    `tests/test_key_schema.cpp` asserts that behavior. The HTTP entity writer
    instead persists `rel:<table>:<pk>` through `SecondaryIndexManager::put`.
    `tests/metadata/test_schema_manager.cpp` seeded bare `<table>:<pk>`
    keys, so its discovery tests did not exercise that production format.
    `makeDocumentKey()` has no production caller in `src/`; query code reads
    `doc:` prefixes, while `VectorIndexManager` uses `vec:` keys. Query also
    retains direct legacy reads in `src/query/query_engine.cpp`: the hybrid
    blob helper falls back from `rel:<table>:<pk>` to `<table>:<pk>`; the hybrid
    scan helper scans both `rel:<table>:` and `<table>:`; graph-spatial
    hydration constructs only `<table>:<vertex>` keys; traversal hydration
    tries a bare `<table>:<vertex>` key after graph-node and relational keys.
    These consumers are separately tracked as `QRY-KEY-01`.
  - **Completed change:** define an explicit invalid-key outcome and use the
    canonical prefixed grammar at readers; remove the default-to-DOCUMENT and
    separatorless extraction fallbacks, their source comments, and tests that
    preserve them. Inventory persisted bare keys and establish their ownership
    before any one-time migration; ambiguous records must fail closed for
    operator resolution. Current HTTP single-entity PUT/DELETE use
    `TransactionManager`, which stages an `entity:` OCC record and calls the
    transaction overload of `SecondaryIndexManager` to write the canonical
    `rel:` entity and indexes. HTTP multi-operation batch still uses the
    index `WriteBatch` path; NDJSON import writes raw caller/generated keys
    through `RocksDBWrapper::put` and does not maintain relational indexes or
    OCC markers. Do not treat these as one keyspace contract. Do not add
    dual-read, auto-migration-on-open, or another compatibility wrapper.
    Decide whether the unused document-key
    formatter is supported or should be removed; a formatter alone is not
    evidence of a production document writer. Version and document the public
    API break and update all affected callers and module docs.
  - **Validation / acceptance:** cover each supported canonical key kind,
    malformed/unknown/incomplete keys, reserved separators, and primary-key
    round trips. Use actual relational writes for two logical tables with
    disjoint properties/indexes and verify reads after cold discovery, refresh,
    and reopen; update metadata fixtures to use `KeySchema` rather than raw
    legacy keys. Exercise vector keys through their production writer. Claim
    document-key support only if a production writer is identified. Coordinate
    QueryEngine and hybrid-query changes with
    [`QRY-KEY-01`](../query/ROADMAP.md); verify end-to-end migration tests show
    that query readers never dual-read unmigrated legacy keys.
    If migration is required, test deterministic conversion, collision
    reporting, restart, and backup/rollback behavior without retaining a
    runtime fallback. Measure key parsing and representative query/vector
    scans against a recorded pre-change p50/p95 baseline; report any regression
    rather than claiming an unmeasured speedup.
  - **Implementation evidence (2026-12-31):** `KeySchema::parseKey()` is the
    single strict parser for its documented non-graph-v2 delimiter domain; the
    length-prefixed `graph:v2:` domain remains owned by the graph codec and
    PropertyGraph scoped keys remain owned by `PropertyGraphManager`. The removed `parseKeyType()` /
    `extractPrimaryKey()` fallbacks have no remaining C++ call sites. Formatters
    reject reserved separators with `std::invalid_argument`; malformed,
    unprefixed, and incomplete keys return `std::nullopt`. Vector, query,
    relational SQL, spatial rebuild, and the vector-encryption tool consumers
    use the canonical result directly. QueryEngine no longer performs bare
    point reads or scans and hydrates graph vertices through the selected
    `GraphIndexManager` exact read mode, including graph-v2 separator IDs.
    Metadata and hybrid fixtures now use canonical
    relational writers/formatters. Added the exact
    `KeySchemaCanonicalTests` CTest with all key kinds, primary-key round
    trips, invalid grammar, prefix-only, and reserved-separator cases. Local
    Windows Release evidence: focused target
    `test_key_schema_focused` built and the registered CTest passed 1/1 in
    0.07 seconds. Focused graph test sources cover actual PropertyGraph scoped
    keys, FreshV2 encoded keys with separator-bearing IDs, and QueryEngine
    hydration through those exact owners. The changed production consumers
    and those focused test objects compiled with their generated MSVC
    commands; linked graph-test execution was not completed in this review
    because the registered target expands through 1,383 unrelated module
    objects in the shared worktree build. The independent full
    secondary-index target was not used as completion evidence because it
    expands to the unrelated monolithic dependency graph. No timing speedup
    claim is made. The item remains `[~]` until persisted-key inventory,
    deterministic migration and collision reporting, reopen/rollback evidence,
    and representative vector/query pre-change p50/p95 measurements are
    executed; source-level ownership and focused cutover tests alone do not
    complete those acceptance gates.

- [ ] **P1: Re-evaluate graph-lock serialization for non-graph batch commits**
  (Target: v2.5.0). `WriteBatchWrapper::commit` and
  `WriteBatchWithIndexWrapper::commit` acquire `graph_write_mutex_` for their
  RocksDB writes even though both batch APIs reject graph-prefixed keys. This
  serializes their commit sections with each other and with graph
  preflight/commit. The lock does not cover index reads or staging, so it is
  not a substitute for transaction isolation. Define the graph ordering
  invariant, then remove the graph-only mutex from independent non-graph
  commits unless a concrete shared-state invariant requires it. Acceptance: a
  real-RocksDB contention benchmark reports throughput, p50/p95 commit latency
  and graph-lock wait for 1/2/4/8 independent non-graph writers, both with and
  without graph writes; unrelated non-graph commits show no graph-lock wait,
  and mixed graph/non-graph correctness tests preserve the graph
  preflight-to-commit invariant.
- [~] **P0: Make checkpoint restore staged and failure-safe**
  (Target: v2.5.0). `BackupManager` creates an actual RocksDB checkpoint,
  unlike `SnapshotManager` tags. However, `RocksDBWrapper::restoreFromCheckpoint`
  closes the database and removes its configured directory before copying
  and reopening the checkpoint; copy or open failure can leave the prior
  database unavailable. `BackupManager::performPITR` restores its base
  checkpoint before checking for an injected WAL replay function, so even
  its explicit unsupported failure can follow a destructive state change.
  The `Result` restore overload checks the configured backup root, while the
  bool/error-code overload does not perform that same check; some manifest
  or verification failures also return false without setting `ec`.
  Define preflight, path and lifecycle policy, isolated staging, writer
  fencing, validation, atomic cutover or documented recoverable rollback,
  and restart behavior across all restore entry points. Check required PITR
  capabilities and source/target relationships before mutation. Test both
  overloads, overlapping paths, missing replay support, copy/open failure,
  concurrent users and process termination at each cutover boundary, asserting
  both old and restored primary/index data after reopen. Do not equate an
  error return with preservation of the old database.
  Progress (2026-12-28): the fresh restore crash-protocol CTest set passed 3/3
  and the final review found no findings for that bounded slice. Keep the item
  `[~]`: full cutover-window fault injection, power loss, sanitizer,
  cross-process/deployment, 24/72-hour, representative-hardware and reversible
  production-operation gates remain open.
- [~] **P0: Establish backup-chain and integrity guarantees**
  (Target: v2.5.0). The manager's manifest sequence is a wall-clock count,
  not the RocksDB sequence; `copyWALFiles` logs but does not apply its minimum
  sequence and copies currently visible `.log`/`.sst` files. Its incremental
  path can create a full backup when no readable predecessor exists;
  `listBackups` sorts prefixed names lexicographically rather than by a common
  timestamp. Both restore overloads reject non-full types. `verifyBackup`
  checks a parseable manifest and, for full backups, a nonempty checkpoint
  directory; it does not verify each file's checksum. Separate decompression
  verification accepts missing or empty integrity manifests without checks.
  The wrapper's optional RocksDB BackupEngine is a distinct implementation,
  not evidence that these manager chains are restorable.
  Specify real checkpoint boundary/sequence, chain identity and coverage,
  retention dependencies, verification levels and explicit fallback behavior.
  Use configurable resource limits without silent truncation. Test full and
  incremental/differential restore into isolated real databases, data added
  and deleted across boundaries, missing/corrupt files and manifests,
  concurrent writes, multiple backup types and retention of referenced bases.
  The registered `tests/integration/storage/backup_recovery_integration_test.cpp`
  can skip on backup/restore errors; its incremental case checks the original
  database rather than restoring the chain. Source registration is not a pass.
  - **Progress (2026-12-16):** newly created full, incremental, differential,
    archive-WAL, and per-file compressed artifacts are sealed with a mandatory
    `INTEGRITY_MANIFEST.json` inventory. Verification now fails closed for a
    missing/empty/malformed inventory, missing or extra payload files, symlinks,
    unsafe paths, duplicate entries, size mismatches and SHA-256 mismatches
    before either restore overload can publish a checkpoint. Focused
    real-RocksDB coverage adds valid full-backup restore plus corrupted and
    missing-inventory preservation faults. Sequence boundaries, predecessor
    identity/coverage, non-full chain restore, and retention of referenced bases
    remain open; this does not close the P0 item.
- [~] **P0: Honor backup protection and remote-delivery options**
  (Target: v2.5.0). The full-backup bool overload delegates to the local
  checkpoint path without applying `BackupOptions::encrypt` or `compression`;
  it only logs remote upload failure before returning success. In the
  differential compression path, unsupported codecs can be copied raw when
  some compression support is compiled in. Define explicit local and remote
  completion, encryption and codec guarantees; reject unsupported or failed
  requested protection and transport rather than reporting success.
  Test actual artifact confidentiality and codec round trips, unavailable
  backends, wrong keys and upload failure. Do not treat option presence or a
  successful local checkpoint as proof of encryption or remote durability.
  - **Progress (2026-12-15):** the bool options-based full/differential
    paths now validate requested compression before mutation, reject
    directory encryption until a restorable encrypted-container format
    exists, apply supported full/differential per-file compression, retain a
    readable canonical `MANIFEST.json`, materialize compressed payloads for
    verification and full restore, and return failure for finalization,
    requested remote-delivery or retention errors. Codec helpers fail closed
    instead of raw-copying an unsupported selection. Focused real-RocksDB
    tests cover pre-mutation rejection, transport failure, available ZSTD/LZ4
    full and differential round trips, and injected differential move/remove
    finalization failures. Encrypted restore, confidentiality evidence,
    wrong-key handling, and successful remote durability remain open; this
    does not close the P0 item.
- [ ] **P0: Make PITR recovery complete, isolated and reversible**
  (Target: v2.5.0). `PITRManager` consumes changefeed events, not RocksDB's
  WAL. Its auto-backup creates a `SnapshotManager` tag, which records metadata
  rather than a database backup. Reverse replay deletes a key for every PUT,
  even an update with a before image; DELETE requires a value or before
  image. It writes directly through `RocksDBWrapper` per event, without a
  transaction or index repair: a later failure can leave earlier writes
  applied, despite the header's atomicity/rollback claims. The manager
  declares itself not thread-safe and requires external locking; the inspected
  HTTP dispatch does not establish a restore-wide writer fence.
  Without `max_events_to_replay`, the implementation checks event count
  against the sequence difference, but the query has no explicit upper bound
  and count alone does not establish coverage. With a nonzero cap, that
  completeness check is bypassed and the earliest events after the target
  are reversed, yet completion can be reported. Timestamp lookup calls the
  feed's default list operation, which returns at most 100 events. These are
  source-derived risks, not evidence that a deployment ran a restore.
  `previewRestore()` counts and estimates the entire event range before its
  table filter and does not apply `max_events_to_replay`, so the preview can
  overstate selected work and cannot describe capped replay. During replay, a
  nonempty table filter skips keys only when they contain `:`; nonconforming
  keys are still applied, while preview omits them from its affected-table/key
  sample. Preserve this distinction in the acceptance cases rather than
  treating preview fields as a validated execution plan.
  Define a supported set of captured mutations, exact before-images and key
  encoding, consistent backup/checkpoint, feed retention and fencing,
  transactional or recoverable replay including indexes, interruption and
  restart. Distinguish restore, selective restore and preview outcomes; a
  configurable resource cap must never masquerade as a complete restore.
  Correct public safety claims and coordinate with [transaction](../transaction/ROADMAP.md),
  [CDC](../cdc/ROADMAP.md) and [server](../server/ROADMAP.md).
  Test real primary/index state and CDC across updates, deletes, inserts,
  missing/redacted history, retention gaps, out-of-order timestamps, more
  than 100 events, bounded replay, failure after an earlier write, concurrent
  writers and process interruption/reopen. Verify an actual recoverable
  backup, not merely a tag. Existing `tests/test_pitr_manager*.cpp` use
  fixed recursively removed temporary directories and include event-only
  fixtures. They are root-level aggregate tests, which modular builds skip;
  the dedicated comprehensive-test CMake block points to the absent
  `tests/pitr/test_pitr_manager_comprehensive.cpp` path. Establish isolated
  paths and profile-appropriate registration before execution; manager tests
  do not prove the HTTP request/authorization boundary.
- [~] **P0: Preserve RocksDB failure identity across the storage boundary — implementation complete; host verification pending**
  (Target: v2.5.0). The original gap was that `RocksDBWrapper::get` returned
  no value for both NotFound and backend errors; `StorageEngine::get` turned
  either into not-found, and
  boolean writes lose their underlying failure reason. `MVCCStore::getLatest`
  and `getAtTimestamp` also return `nullopt` for storage-read failures;
  `getAtTimestamp` does not inspect iterator status after seeking, and
  `MvccApiHandler` maps the result to HTTP   404. `HistoryManager` has the same
  ambiguity: `getAtTimestamp()` returns `nullopt` on iterator-creation failure
  and does not check status after seeking; `listVersions()` ignores the
  log-only `scanPrefix()` outcome and silently drops records that fail
  deserialization. `ConflictManager` similarly returns generated IDs without
  checking conflict-artifact write results, and its reads/list scans do not
  distinguish missing records from backend or deserialization failures.
  The public mapping is now checked across wrapper, MVCC, history, conflict,
  transaction, query, HTTP/MVCC, RPC and wire consumers. There is no legacy
  boolean/optional read fallback. Binary consumers must rebuild. Real host
  fault/lifecycle execution remains the closure gate.
  - Scope/evidence: `include/storage/rocksdb_wrapper.h`,
    `src/storage/rocksdb_wrapper.cpp`, `src/storage/storage_engine.cpp`,
    `include/storage/mvcc_store.h`, `src/storage/mvcc_store.cpp`,
    `include/storage/history_manager.h`, `src/storage/history_manager.cpp`,
    `include/transaction/transaction_manager.h`,
    `src/transaction/transaction_manager.cpp`,
    `src/server/mvcc_api_handler.cpp`,
    `tests/storage/test_storage_engine_prod.cpp`,
    `tests/test_mvcc_store.cpp`, `tests/test_time_travel_queries.cpp`,
    `tests/test_mvcc_history.cpp`;
    coordinate client handling with
    [query](../query/ROADMAP.md) and [server](../server/ROADMAP.md).
  - Acceptance: real missing keys remain distinguishable from closed DB,
    injected read I/O failure and corruption across wrapper, StorageEngine,
    MVCC latest/timestamp reads, HistoryManager timestamp/list reads,
    ConflictManager point/list reads and artifact writes, and the MVCC HTTP
    response; malformed history/conflict records must not silently disappear,
    and generated conflict IDs must not imply persistence. Write/commit
    failures are not reported as disk-full without evidence. Test real RocksDB
    and injected failures, plus close/reopen and relevant concurrent-close
    behavior.
  - Validation: build the focused storage targets and run
    `ctest --test-dir <build-dir> -R "test_storage_engine_prod_StorageFocusedTests|test_storage_engine_di_StorageFocusedTests" --output-on-failure`;
    extend the focused suite for fault injection and retain results. Existing
    source or registration alone is not execution evidence.
- [~] **P0: Serialize RocksDB lifecycle and scoped-vector invalidation fences — source complete; execution pending.**
  `open()`, `close()`, checkpoint restore, and backup restore now share one
  serialized transition. Guarded reads, writes, write batches, snapshots, and
  transactions participate in close quiescence. Active scoped-vector leases
  reject close and backup/restore/checkpoint operations that would invalidate
  ownership. Focused real-RocksDB tests cover a blocked table read, close
  races, transaction/WriteBatch close,   restore draining, and lease rejection. Lease acquisition and close/restore
  now share the exact lock order, and close is a checked Result so refusal can
  be observed and retried.
  Execution on supported Windows and Linux hosts, plus sanitizer/concurrent
  stress, remains open.
- [ ] **P1: Define MVCC key and clock identity for shared RocksDB** (Target:
  v3.0.0). `MVCCStore` encodes `<base_key>\0<8-byte-HLC>` without a dedicated
  namespace. `scanBaseKeys()` and snapshot export classify full-keyspace
  entries by the NUL-at-`size - 9` shape; `gcAllBefore()` uses that discovery
  before deleting candidate versions. An unrelated RocksDB record with that
  shape can be exported or selected for deletion, and `put()` accepts an empty
  key although snapshot export rejects it. Separately, each store creates an
  independent HLC when none is injected; HLC monotonicity is per instance, so
  separate stores sharing a wrapper can produce the same version key and
  overwrite history. Define a reserved key namespace, empty-key behavior,
  database-scoped timestamp uniqueness, and a persisted-data migration before
  changing the format or constructor contract.
  - Acceptance: an unrelated raw record matching the suffix pattern survives
    global GC and is excluded from MVCC export; valid MVCC versions still
    round-trip and remain visible to GC; empty keys are either rejected at
    write time or supported consistently by every snapshot API. Multiple
    stores sharing a wrapper cannot overwrite a version through independent
    timestamp allocation (or incompatible clock construction fails closed).
    Test concurrent writers and migration/rollback against existing encoded
    records; do not add an unapproved dual-format fallback.
  - Incremental implementation: an additive, isolated MVCC-v2 primitive now
    converts positive signed nanoseconds exactly to HLC and stages an
    identity-bearing version in a separately reserved namespace. Its
    transaction locks both the key/timestamp collision slot and the
    logical-key/stable-identity slot; identical retries are no-ops, while
    identity, timestamp, or payload collisions fail closed. Legacy full-key
    discovery, prefix discovery, and snapshot selection explicitly exclude
    this namespace so short identity fields cannot match the legacy
    NUL-at-`size - 9` heuristic. This does not migrate, dual-read, or alter
    legacy keys and does not close this roadmap item: current readers, GC,
    snapshot export, legacy writers, and
    secondary-index history do not consume the v2 namespace. The implementing
    agent reported five direct real-RocksDB cases passing before the legacy
    scan regression was added; this session could not independently rerun that
    executable because it was unavailable at the expected temporary path.
    CMake Tools focused build/test attempts also returned failure without
    diagnostics, so the current six-case target remains unverified. The Raft
    DB 2PC batch now stages identity-bearing primary MVCC-v2 versions and
    tombstones in the same transaction as its current entity/index projection,
    receipt, and watermark. This is a partial apply slice, not a production
    Participant bridge: versioned secondary-index membership, timestamp-bounded
    primary/index reads, a shared PREPARE schema, and end-to-end crash evidence
    remain open. The new state-machine regressions are source-only until the
    focused C++ target is successfully built and run.
- [ ] **P1: Define the minimal owned backend boundary** (Target: v3.0.0).
  Inventory direct wrapper and raw-handle consumers, guarded lifetimes,
  transaction/batch and cache-publication invariants; decide which accesses
  must remain direct and which need a shared contract. The source also exposes
  a separate `StorageEngine : IStorageEngine` facade while server/index/query
  paths directly retain `RocksDBWrapper`; `StorageEngine` bundles storage I/O
  with expression evaluation, encryption/key-provider and index-manager
  dependencies, plus overlapping builder and `createDefault()` construction
  paths. The two default-construction entry points use the same static
  factories and constructor, so they are overlapping APIs rather than
  duplicate default implementations. These are candidate
  responsibility/boundary duplications, not evidence that every layer is
  removable. Document migration and ABI impact
  before implementation. Do not introduce a forwarding-only layer or an
  unapproved compatibility path. Acceptance additionally requires one
  effective production backend identity per
  composed storage graph and prevents builders from retaining independently
  supplied storage providers that resolve to different backends; interface
  and concrete-wrapper construction must derive from the same owner, or
  incompatible combinations must fail validation. Add focused query/index
  tests proving operations use that backend identity and reject mismatched
  builder providers. Each supported write path
  specifies owner, error, commit, concurrency and durability semantics and
  has focused tests; raw writes are either fenced or explicitly excluded.
  The current source uses `evaluator_` only in `apply_filter()` and
  `encryption_` only in the explicit `encrypt_field()` /
  `decrypt_field()` helpers. `put/get/del` call the wrapper directly;
  `scanPredicate()` uses its caller-supplied predicate. `key_provider_` and
  `index_manager_` are retained and checked at construction but are not used
  by storage operations. Make the intended contract explicit: either wire
  each dependency into an evidenced operation or move it to its owning
  security/index composition. Until then, API docs must not imply automatic
  encryption, filtering, or index maintenance on CRUD/scans.
  Acceptance tests must prove the selected CRUD and scan contract, including
  whether values are transformed and whether index operations are invoked.
  Add focused tests proving `createDefault()` and
  `StorageEngineBuilder::standard().build()` enforce equivalent dependency
  and production-mode semantics. Before moving or removing the public
  `apply_filter`, `encrypt_field`, `decrypt_field`, `rawDB()`, constructor, or
  builder DI APIs, inventory repository and downstream consumers and document
  the source/ABI migration; no in-tree production call is not proof of no
  external consumer.
  Compare matching backend configurations before making performance claims.
- [ ] **P1: Measure real core-path overhead** (Target: v3.0.0). Compare
  wrapper and `StorageEngine` reads/writes against the same RocksDB dataset,
  durability options and concurrency, including failure-free direct and batch
  operations. Publish p50/p95/p99, throughput, hardware, cache and WAL settings
  and repeat counts; agree a regression budget before evaluating results.
  Existing mock-only storage gates are not production-I/O evidence. Follow
  the shared-worktree safety rules in
  [`BENCHMARK_RUNBOOK.md`](../../docs/performance/BENCHMARK_RUNBOOK.md).
- [~] **P0: Define transaction lifetime and close ordering** (Target: v2.5.0).
  `TransactionWrapper` borrows its `RocksDBWrapper`; an admitted handle keeps
  a close guard while its native transaction and owner-dependent cleanup are
  alive. The wrapper must outlive every handle.
  Selected contract: close rejects new admissions and waits for admitted
  handles to commit, roll back, or be destroyed; it does not cancel them. The
  normal commit, rollback, destruction, and concurrent admission cases now
  have focused source coverage. Failure injection and sanitizer-enabled
  coverage on supported platforms remain open.
  The local manager now rejects terminal handle delegation after manager
  shutdown, waits for in-flight delegated terminal calls, and attempts to
  finalize remaining registered sessions before its lock manager is destroyed.
  This does not establish RocksDBWrapper close ordering for arbitrary
  TransactionWrapper users. No passing real-RocksDB fixture currently injects
  a WAL append failure during prepared rollback. Manager-owned sessions now
  retain unresolved rollback cleanup and allow another request to retry it, but
  cleanup following an indeterminate commit does not resolve its decision or
  authorize an ABORT record. The focused WAL-error retry remains unconfirmed;
  Partial implementation verified on 2026-12-06: after a confirmed terminal
  storage outcome the manager releases its RocksDB transaction handle, while
  unresolved active sessions retain it for retry; `HttpServer::stop()` defers
  query-resource/RocksDB shutdown when such sessions remain. The focused
  finalization and live-HTTP CTest targets passed (14 transaction tests and
  seven selected HTTP tests in the latest run). This does not define close ordering for arbitrary
  `TransactionWrapper` users or verify concurrent close/new-transaction,
  sanitizer, prepared-rollback fault, or process-crash scenarios; keep this
  P0 item open.
  Updated verification on 2026-12-08: the Windows Debug
  `TransactionFinalizationFocusedTests` CTest passed 1/1 in 5.48 seconds. It
  proves real-RocksDB rollback cleanup, concurrent terminal decisions,
  unknown/already-finished IDs, WAL-append commit faults, recovery-record
  retry, persisted data, manager state and exactly-once terminal records. It
  does not add prepared-rollback or close/new-transaction fault evidence,
  and the P0 close-order item remains open.
  Implementation update on 2026-12-16: transaction admission now returns
  `nullptr` while the wrapper is closed or closing. Admitted transaction
  handles retain their close guard through commit, rollback, and owner lock
  cleanup; successful terminal operations release the guard only after all
  wrapper-owned state has been touched. Destruction attempts rollback while
  retaining the guard. Deterministic focused coverage was added for a close
  blocked by an admitted transaction, rejection of a new transaction after
  close starts, explicit rollback, and destruction-triggered rollback. The
  existing isolated target and CTest command remain to be run by the parent
  validation pass, so this item remains open pending that evidence.
  The process host now releases its HTTP server and manager before its explicit
  `db->close()`, retaining the indexes through manager cleanup. An isolated
  live-HTTP test passed for a normal active session, including an ABORT record
  and absent data after reopen. The opt-in Windows process check
  `benchmarks/core_http_restart.py --active-transaction-at-first-stop`
  staged an entity through HTTP, verified its absence before shutdown and after
  graceful restart, and read separately committed entities after reopening the
  same database. It is not a registered process test and does not inspect
  recovery records or failed cleanup.
  Manager destruction alone cannot guarantee release of external or direct
  transaction handles, and unconfirmed cleanup remains unresolved. Establish bounded,
  observable failure and ownership-safe cleanup before claiming process
  shutdown safety; see [SVR-LIFE-01](../server/ROADMAP.md#process-worker-and-storage-shutdown).
  Progress on 2026-12-05: `test_api_grpc_batch_transaction_api_FocusedTests`
  passed real RocksDB commit, explicit rollback and close/reopen with entity
  plus secondary-index state. The same transaction now stages a CDC outbox
  record in the MVCC transaction. This verifies atomic staging and reopen, not
  active-transaction close ordering, fsync/power-loss recovery or prepared-
  rollback WAL retry; those remain open.
  isolated lifecycle and
  sanitizer evidence remain open.
- [~] **P0: Make local commit durability explicit** (Target: v2.5.0).
  Map `beginTransaction`, `beginDurableTransaction`, batch and direct-write
  options to configured WAL/sync behavior and to their actual callers. Document
  process-crash versus power-loss guarantees and reject any unsupported
  durability claim. Verify selected critical paths with fault/reopen tests and
  separately document platform/filesystem limits; benchmark synchronous and
  asynchronous profiles only against configuration-matched baselines.
  Progress 2026-12-18: wrapper-managed ordinary writes now derive one
  effective durability mode from `enable_wal`,
  `disable_wal_for_benchmark`, and `force_sync_on_write`.
  `wal_enabled` remains available to source consumers but is diagnostic-only;
  it no longer claims to override the effective write options. Open rejects
  synchronous durability with a disabled WAL, and durable transaction creation
  is unavailable in that mode. `commitWithOutcome()` distinguishes confirmed
  commit from retryable conflict, ordinary failure, unsupported sync, and
  durability-unconfirmed synchronous failure without fallback. Focused
  effective-option and sync-failure/reopen cases are represented in source.
  Batch completion APIs, caller inventory, platform/filesystem limits, and the
  wrapper process-kill harness are source-complete; build, execution, benchmark
  baselines, and release-platform evidence remain open.
  `TransactionManager::Transaction` uses the ordinary constructor;
  `beginDurableTransaction` is used by inspected sharding paths. The current
  wrapper now reads `Config::enable_wal` and `disable_wal_for_benchmark` when
  deriving effective write options. Focused direct-write and batch completion
  source coverage now accompanies the ordinary/durable transaction cases.
  Verify process-crash recovery separately from power-loss durability,
  and make the diagnostics distinguish configured intent from effective
  behavior.
  Windows WAL directory-entry durability is now explicit on 2026-12-17:
  `WALStorage` records the first pre-existing directory ancestor, flushes each
  newly created WAL namespace directory through that anchor with
  `FlushFileBuffers()`, and fails open/rotation before append if any flush,
  close or path operation fails. POSIX retains the equivalent `fsync()`
  ancestry barrier. The two directory-failure/retry cases passed on Windows,
  as did the focused WAL storage matrix including both 10,000-case corruption
  campaigns. This closes the operating-system namespace-flush gap. It is not
  evidence of physical media, controller-cache or filesystem vendor behavior
  during host power loss; deployments must still provide the corresponding
  storage-system durability assurance.
  Dedicated `WALStorage` readers can now serve a bounded, checksum-verified
  contiguous disk suffix after the in-memory shipping cache evicts old
  entries. Record and byte bounds are enforced, physical replay validates
  every requested frame, gaps/corruption return errors, and `WALManager`
  keeps shared-WAL or zero-bound serving fail-closed. This closes bounded
  retention catch-up for the dedicated canonical entity WAL; no snapshot
  installation, segment deletion or retention policy authority is implied.
  Windows process-termination evidence was added for the canonical entity WAL
  outbox on 2026-12-16. One child is terminated after the RocksDB transaction
  containing entity, secondary index, OCC marker and pending outbox commits;
  recovery publishes the pending operation without reconstructing it from
  entity state. A second child is terminated after `appendIdempotent()` and
  confirmed durable flush but before RocksDB publication; reopen reuses the
  same operation ID/LSN, contains exactly one WAL record and atomically marks
  the operation published. The registered ordinary outbox and process-crash
  CTests passed 2/2. This evidence covers process death, not machine power loss
  or filesystem durability after an unacknowledged write.
  Include HTTP single-entity PUT and DELETE, which use
  `TransactionManager::beginTransaction()` and `TransactionWrapper`, and the
  separate multi-operation entity batch, which uses
  `SecondaryIndexManager` with `WriteBatchWrapper`. NDJSON import is a third,
  raw-key `RocksDBWrapper::put` path and is not evidence for relational,
  indexed or OCC-backed writes. `updates::ManifestDatabase` is another direct
  writer: its raw-handle `Put` calls supply fresh `rocksdb::WriteOptions()`
  instead of the wrapper's configured options. Its publication outcome is
  separately tracked by
  [`ULF-1`](../updates/ROADMAP.md#update-lifecycle-contract-follow-up). The
  `THEMIS_ROCKSDB_SYNC=1` setting is suggested by a source comment
  and warning, but no in-repository reader was found; verify it or remove the
  claim. `StorageEngine::open()` sets only `db_path` and `enable_wal` on a
  fresh wrapper config. The inspected `themis_server` bootstrap in
  `src/main_server.cpp` constructs `RocksDBWrapper` directly and maps only a
  subset of `storage` settings (memory-table/cache sizes, BlobDB,
  parallel-tuning controls and compression); it does not map
  `force_sync_on_write` or `wal_bytes_per_sync`. The edition YAMLs declare
  `wal_bytes_per_sync: 1048576`, but this value does not reach that wrapper
  through the inspected bootstrap. Its defaults leave per-write sync false and
  periodic WAL sync disabled. The config path can be explicit through
  `--config`/`THEMIS_CONFIG`; the default search paths do not enumerate
  `config/editions/*.yaml`. Test the selected-file path and effective wrapper
  options rather than treating config-file presence as evidence of application.
  Distinguish per-write `force_sync_on_write` from periodic
  `wal_bytes_per_sync`, and correct any wording that treats periodic syncing as
  a guarantee for every acknowledged write. Do not infer per-commit power-loss
  durability from process-crash/reopen tests. Correct the same stale
  `wal_bytes_per_sync: 0` claim in `config/ingestion-optimized.yaml` and
  `docs/de/performance/INGESTION_OPTIMIZATION_IDEAS.md`, and keep their examples
  aligned with the actual configuration loader. Coordinate server-side config
  parsing and startup validation with the [server roadmap](../server/ROADMAP.md).

- [ ] **P1: Bound raw RocksDB handle lifetime and policy escape** (Target:
  v2.5.0). `getRawDB()` and `getDB()` return the owned pointer without an
  `OperationGuard`; `close()` waits only for operations using that guard, so
  direct callers are outside the wrapper's shutdown barrier. Inventory and
  classify production raw-handle consumers, document the borrowed lifetime
  and required close ordering, and route ordinary key-value operations through
  existing wrapper/transaction APIs where they provide the needed contract.
  Retain direct RocksDB access only for operations that require it, with a
  narrow owner-managed capability or an explicit caller-side lifecycle
  invariant; do not add a pass-through layer solely for uniformity. Acceptance:
  lifecycle tests prove each retained consumer stops before close, direct
  writes use an explicit durability policy and report failures, and any
  wrapper API added for a concrete RocksDB operation preserves the existing
  performance path under a matching benchmark.

- [x] Fail closed when `RocksDBWrapper::open()` is requested read-only; verify no path creation or existing database mutation, and document that true read-only TransactionDB access is unsupported (Target: Q4 2026)
- [ ] Design a separately owned read-only storage interface without weakening TransactionDB ownership or raw-handle contracts (Target: v3.0.0)
- [~] Provide a process-local MVCC export reader using one RocksDB snapshot sequence and HLC watermark, bounded output, cancellation, and explicit tombstones; durable restart/resume and range authorization remain outside this primitive (Target: M2 · 2027-03-31)
- [~] hardening failure-path behavior under sustained write/load and maintenance overlap (Target: Q3 2026)
- [~] improving diagnostics consistency across storage, replay, and recovery stages (Target: Q3 2026)
- [~] stabilizing benchmark-backed release guardrails for storage hot paths (Target: Q3 2026)
- [x] remove implicit `SecuritySignatureManager(nullptr)` memory-store fallback from production paths; null-backend construction now fails closed unless the caller explicitly enables the test-only fallback option (Target: Q3 2026)
- [x] enforce `StorageEngine` production fail-closed dependency prerequisites: default/no-op encryption, key-provider, index-manager, and null index-manager construction are rejected in production mode (Target: Q4 2026)
- [x] BLOCK 3: Storage Module Integration with AccessCoordinator (Target: Q4 2026) ✅ COMPLETE
  - [x] Added PromotionListener support to TieredStorageManager
  - [x] Added `setPromotionListener()` method in header and implementation
  - [x] Emit onStorageAccess() signals when detecting hot tiers
    - [x] emitPromotionEvent() helper method
    - [x] Hot pattern detection in get() for WARM/COLD tiers
    - [x] Hot pattern detection in runMigrationCycle()
  - [x] Implement predictive promotion callbacks with access window tracking

## Issue #7456 — Versioned Storage Roadmap

This is forward planning, not a status promotion: all work below remains open. The root roadmap currently identifies v2.4.0-alpha as the current release; v2.5.0 and v3.0.0 are planning targets, not release dates or commitments.

### Current maturity and evidence boundary

- **Qualitative maturity:** implementation maturity is **partial** (source surfaces and some registered tests exist); evidence maturity is **early/insufficient** (execution records and production-backed measurements are not established here). Workload/application fit is not yet demonstrated across representative use cases or mixed workloads. Security, compliance, and operability evidence also remains incomplete: provider/restore failure tests, an explicit control/support matrix, and validated operator recovery procedures are still planned.
- **Implementation:** WAL recovery, RocksDB integration, streamed ingest, tiering, backup/PITR, and production-mode dependency checks have source surfaces in `src/storage/wal_storage.cpp`, `src/storage/rocksdb_wrapper.cpp`, `src/storage/streaming_ingest_manager.cpp`, `src/storage/tiered_storage.cpp`, `src/storage/backup_manager.cpp`, and `src/storage/storage_engine.cpp`. In particular, the current roadmap records STO-01 and STO-10 as partially implemented and STO-07 as source-covered but not executed; production-mode checks are not proof that every module path or configuration is secure.
- **Test source and registration:** `tests/storage/CMakeLists.txt` globs `test_*.cpp` into focused targets and includes explicit WAL crash-test setup; the sources `test_wal_process_crash.cpp` and `test_streaming_ingest_rocksdb_failure.cpp` exercise acknowledged-write recovery boundaries and a later RocksDB WAL append failure with retry/reopen checks. `tests/integration/CMakeLists.txt` lists `test_storage_engine_soak`; its CMake notes identify the soak as using in-process stubs. These registrations and sources do not show that tests were built or run. The crash source does not cover kills within an active write/fsync call, backup/restore, or index consistency.
- **Benchmark boundary:** `benchmarks/storage/CMakeLists.txt` registers local benchmark targets only when benchmarks and Google Benchmark are available, and excludes `bench_crud.cpp`, `bench_mvcc.cpp`, and `bench_wal_stress.cpp` from its local loop to preserve top-level names. `bench_storage_release_gates.cpp` and `bench_storage_dedicated_gates.cpp` explicitly use in-memory mocks/stubs, with no real RocksDB or disk I/O. Their thresholds and registration are harness definitions, not measured repository results. Representative-hardware baselines, execution artifacts, and the STO-01 replay-regression comparison remain open.

### Research basis and interpretation

The `src/storage/RESEARCH.md` file records component and evidence boundaries; `research/implementation_influence/by_module.md` lists the LSM/RocksDB work as storage foundations and ARIES under transaction processing. These sources inform what to measure and validate; the literature does **not** establish ThemisDB results:

- Patrick O'Neil, Edward Cheng, Dieter Gawlick, and Elizabeth O'Neil, “The Log-Structured Merge-Tree (LSM-Tree)” (1996), DOI: [10.1007/BF00221852](https://doi.org/10.1007/BF00221852). Motivates measuring write/read/space-amplification trade-offs rather than treating compaction as a free optimization.
- Siying Dong et al., “Optimizing Space Amplification in RocksDB” (2017), USENIX FAST: [stable paper page](https://www.usenix.org/conference/fast17/technical-sessions/presentation/dong). Motivates recording workload, configuration, and space/compaction costs alongside throughput.
- Siying Dong et al., “Evolution of Development Priorities in Key-value Stores Serving Large-scale Applications: The RocksDB Experience” (FAST'21): [USENIX paper page](https://www.usenix.org/conference/fast21/presentation/dong). Its application-driven evolution motivates reassessing workload fit and priorities as use cases change; it is research guidance, not evidence that these workloads fit ThemisDB.
- Brian F. Cooper et al., “Benchmarking Cloud Serving Systems with YCSB” (SoCC'10), [DOI: 10.1145/1807128.1807152](https://doi.org/10.1145/1807128.1807152). Motivates workload-defined, comparable benchmarks; it does not supply ThemisDB measurements or validate its application fit.
- C. Mohan et al., “ARIES: A Transaction Recovery Method Supporting Fine-Granularity Locking and Partial Rollbacks Using Write-Ahead Logging” (1992), DOI: [10.1145/128765.128770](https://doi.org/10.1145/128765.128770). Informs recovery/failure-boundary validation.
- NIST SP 800-209, “Security Guidelines for Storage Infrastructure” ([DOI: 10.6028/NIST.SP.800-209](https://doi.org/10.6028/NIST.SP.800-209)). Provides security and operational-control guidance for the planned support matrix and recovery validation; it is not a local compliance assessment or evidence of implemented controls.
- RocksDB, “Basic Operations — Atomic Updates” (living documentation): [WriteBatch section](https://github.com/facebook/rocksdb/wiki/Basic-Operations#atomic-updates). Informs the atomic-batch contract to verify against the deployed integration.

These publications are research/standards guidance only. Local evidence remains limited to the source, test, and benchmark boundaries described above; targets and KPIs below are proposed repository acceptance gates, not claims from those publications or current benchmark readings.

### v2.5.0 priorities — P0: durability proof; P1: secure restore and cloud hardening

#### Wave 1 — v2.5.0 durability, replay, and ingest evidence (Priority P0)

- **Goal:** close the gap between implemented failure-path behavior and repeatable, auditable evidence for WAL recovery and streaming-ingest retries.
- **Tasks:**
  - [ ] Execute the registered WAL subprocess test; extend fault points to active write/fsync/rotation/checkpoint boundaries and assert acknowledged versus unacknowledged records after restart (Target: v2.5.0)
  - [ ] Add and execute recovery cases for backup/restore and index consistency, including malformed/truncated WAL and callback/I/O failures (Target: v2.5.0)
  - [ ] Run focused ingest retry/reopen coverage and publish per-run CI artifacts for the required PR/nightly iteration gates (Target: v2.5.0)
  - [ ] Record a production-backed replay baseline and evaluate the existing ≤5% replay-regression gate (Target: v2.5.0)
- **Dependencies:** `WALStorage` recovery behavior; RocksDB and backup/PITR integration; POSIX subprocess CI plus platform-specific alternatives; stable baseline hardware and artifact retention.
- **Risks/trade-offs:** process-kill tests can be filesystem/platform-sensitive; expanded fault injection increases CI time. A fast mock replay number cannot substitute for durable-media results.
- **Acceptance/KPI:** exact acknowledged-record recovery and no acknowledged-record loss in every defined crash case; test artifacts from ≥50 PR runs and ≥1,000 nightly runs; production-backed replay regression ≤5% against a recorded, configuration-matched baseline. These are gates to achieve, not current results.
- **Validation strategy:** execute the focused registered tests on supported POSIX and non-POSIX paths as applicable; retain logs, configuration, and recovery assertions; run benchmark comparisons only on the same recorded production-backed profile. No validation is implied by source registration alone.
- **Effort estimate:** 4–6 engineer-weeks.
- **Assumptions/open knowledge gaps:** estimate assumes WAL and integration APIs remain stable. The subprocess source has not been executed in this update; exact filesystem matrix, artifact-retention implementation, backup/index fixture design, and the representative baseline host remain to be confirmed.

#### Wave 2 — v2.5.0 secure restore and cloud-backend hardening (Priority P1)

- **Goal:** make restore and remote-archive behavior explicit, integrity-checked, and fail-closed across supported providers and optional crypto/compression builds.
- **Tasks:**
  - [ ] Add restore tests proving unsupported compression/encryption, corrupt manifests, and checksum mismatch fail closed without modifying restored state (Target: v2.5.0)
  - [ ] Verify retry/backoff, checksums, and multipart boundaries for S3/GCS/Azure using provider-backed integration fixtures; retain provider/configuration evidence (Target: v2.5.0)
  - [ ] Test restore/key-rotation and authorization failure paths; document supported provider, crypto, and recovery combinations (Target: v2.5.0)
- **Dependencies:** `backup_manager.cpp`, blob backend adapters, manifest/checksum contract, test credentials or provider-compatible test environments, and security review.
- **Risks/trade-offs:** strict validation may reject legacy or incomplete archives; real cloud tests incur cost and can be flaky. Provider emulators do not prove provider-side durability.
- **Acceptance/KPI:** 100% of declared unsupported/corrupt restore cases fail closed; all declared supported restore combinations pass with integrity checks; complete the existing proposed 72-hour, 1,000-object-writes/s cloud soak with zero integrity errors and multipart coverage for a 1 GB object. No such result is claimed here.
- **Validation strategy:** focused failure-injection tests plus provider-backed restore/soak runs; compare restored manifest and payload checksums; review security logs and resulting filesystem state.
- **Effort estimate:** 5–8 engineer-weeks.
- **Assumptions/open knowledge gaps:** provider quotas, credential handling, archive compatibility policy, checksum algorithms, and whether CI can run a 72-hour provider-backed soak need owner confirmation.

### v3.0.0 priorities — P0: measured production envelopes; P1: explicit compatibility and operations contract

#### Wave 3 — v3.0.0 production-backed performance and mixed-load validation (Priority P0)

- **Goal:** replace mock-only gate readings with reproducible measurements of the real storage path under representative durability, compaction, and concurrent workload settings.
- **Tasks:**
  - [ ] Add production-backed WAL/RocksDB read, write, replay, checkpoint, and compaction benchmarks with documented fsync, cache, dataset, and concurrency settings (Target: v3.0.0)
  - [ ] Capture p50/p95/p99 latency, throughput, and space/write-amplification data on agreed representative storage profiles; publish raw results and environment metadata (Target: v3.0.0)
  - [ ] Add mixed foreground I/O plus maintenance/tiering soak coverage and compare results to the approved release envelope (Target: v3.0.0)
- **Dependencies:** Wave 1 correctness gates; production-backed benchmark fixtures; representative hardware/storage; approved workload definitions and performance budgets.
- **Risks/trade-offs:** real devices and cache state increase variance; durability settings affect throughput. Tighter p99 gates may trade throughput or resource cost for predictable tails.
- **Acceptance/KPI:** at least two agreed hardware/storage profiles have reproducible baselines and raw artifacts; no profile exceeds the approved latency/throughput regression budget, and WAL replay remains within the ≤5% comparison gate. Budgets must be set before results are evaluated; no performance value is asserted in this roadmap.
- **Validation strategy:** repeated benchmark runs with fixed configuration and warm/cold-cache labeling; compare same-profile distributions rather than mock thresholds; verify correctness and integrity checks during the mixed-load soak.
- **Effort estimate:** 6–10 engineer-weeks.
- **Assumptions/open knowledge gaps:** hardware profiles, dataset scale, release envelopes, confidence/repetition policy, and whether space/write amplification can be measured consistently across configurations are unresolved.

#### Wave 4 — v3.0.0 compatibility, security, and operability contract (Priority P1)

- **Goal:** define the supported storage deployment and recovery contract for a major release, with operator-visible failure diagnosis and tested compatibility boundaries.
- **Tasks:**
  - [ ] Publish a support matrix for RocksDB/backend versions, operating systems, filesystem/durability settings, optional crypto/compression features, and cloud providers (Target: v3.0.0)
  - [ ] Define and test backup/WAL compatibility, upgrade/rollback, and restore procedures for supported version transitions (Target: v3.0.0)
  - [ ] Link each operator-critical failure mode to structured diagnostics, alert/action guidance, and a validated recovery procedure (Target: v3.0.0)
- **Dependencies:** Wave 1–3 evidence, release/version policy, storage error diagnostics, provider/backend owners, and security/operations review.
- **Risks/trade-offs:** a narrower support matrix may constrain deployments; compatibility promises increase long-term test and maintenance burden.
- **Acceptance/KPI:** every declared supported matrix entry has a linked validation artifact; unsupported combinations are explicitly rejected or documented; 100% of operator-critical recovery scenarios have a reviewed runbook and corresponding test/evidence reference.
- **Validation strategy:** automated matrix/compatibility checks where feasible, upgrade-and-restore rehearsal for each declared transition, and operator review of runbook scenarios against emitted diagnostics.
- **Effort estimate:** 4–6 engineer-weeks.
- **Assumptions/open knowledge gaps:** final support owners, backward-compatibility duration, rollback guarantees, and required release artifact retention are not yet specified.

## Existing source surfaces and remaining validation

### Short-term (3-6 months)
- [x] `TieredStorageManager` declares `setPromotionListener()` and migration-cycle APIs; this records source presence, not verified application bootstrap wiring or cache-placement behavior.
- [x] make `BackupManager::decompressPath()` fail closed or perform real decompression when zstd/lz4 are unavailable; unsupported restore builds now reject the operation instead of copying raw bytes verbatim (Target: Q4 2026)
- [x] make `BackupManager::decryptFile()` fail closed or perform real decryption when OpenSSL is unavailable; unsupported restore builds now reject the operation instead of copying ciphertext verbatim (Target: Q4 2026)
- [x] close `ggml_tensor_bridge.cpp` production backend selection and startup registration gaps (Target: Q4 2026)
  - [x] CMake owns the bridge in `themis_storage` only when `THEMIS_HAS_GGML=ON` and links the imported `ggml::ggml` target; a missing package or target is a configuration error, not a no-op fallback
  - [x] `map(ctx, ...)` forwards the live context plus the decompressed float32 values to injected allocators; the linked `THEMIS_HAS_GGML` path allocates and copies into a real tensor without requiring bootstrap injection
  - [x] EmbeddedLLM startup now calls `registerGgmlTypeTT()` once under `THEMIS_ENABLE_GGML_BRIDGE`, closing the uninitialized TT-type registration path for ggml-backed inference startup
  - [x] unconfigured backends fail closed: `map()` returns an invalid handle, and `prefetch()`/`registerGgmlTypeTT()` throw when neither injection nor their compiled backend is available
  - [x] configure-time requests for unavailable ggml or liburing dependencies fail instead of retaining no-op allocator/prefetch gates; no production startup wiring is required for the linked default backends
- [x] tighten deterministic behavior under heavy WAL replay and compaction pressure (Target: Q4 2026)
  - Addressed by ST-SOAK-02 (WALReplayStability) and ST-STRESS-02 (ConcurrentCompactionStress)
- [x] expand stress coverage for blob/tiering and PITR edge scenarios (Target: Q4 2026)
  - Addressed by ST-STRESS-03 (BlobTieringEdgeCases) in tests/storage/test_storage_highcardinality_stress.cpp
- [x] improve operator-facing diagnostics for recovery and maintenance incidents (Target: Q4 2026)
  - Addressed by docs/operability/RUNBOOK_STORAGE_ENGINE.md (5 scenarios with structured log patterns)
- [x] finish remote cloud backup transport wiring in `backup_manager.cpp` for S3/GCS/Azure so cloud restore now reconstructs backups from a manifest plus payload blobs instead of depending on local-mirror-only behavior (Target: Q4 2026)

### Mid-term (6-12 months)
- [~] re-baseline p95/p99 envelopes for write/replay/recovery-sensitive paths (Target: Q1 2027)
- [~] broaden benchmark depth for mount-latency and storage allocator edge paths (Target: Q1 2027)
- [~] harden long-run reliability under sustained mixed read/write pressure (Target: Q1 2027)

### Distributed Maturity Phase 3 — Track 2 Items (Q3–Q4 2026)

These items are part of the next-phase **Track 2: Distributed Systems Maturity — 3.4 Storage** plan
(see `ROADMAP.md §Track 2`). Hard gate per item: deterministic under-load benchmark + `release_critical` CI green.

- [~] **Tiered storage validation:** `include/storage/tiered_storage.h` declares hot/warm/cold paths, age/access policies, a background worker, and migration statistics. The Q4 latency, non-blocking, and metric acceptance claims below require implementation-level tests and recorded results; do not treat them as established guarantees.
  - TODO: verify policy behavior and concurrent foreground I/O against current tests.
  - TODO: verify whether `storage_tier_migration_total` is exported; the header exposes an in-process `Stats` structure, not that named metric.
- [ ] **Cloud-native S3/GCS/Azure backend hardening**: harden the existing cloud backend adapter
  for sustained production use: retry with exponential backoff, integrity checksums (MD5/CRC32C),
  multipart upload for objects > 100 MB, SDK version pinning (Target: Q4 2026)
  - Acceptance: 72-hour soak at 1 000 object writes/s with zero data-integrity errors;
    multipart upload tested for 1 GB object; SDK versions pinned in vcpkg manifest

## Implementation Phases

### Phase 1: Design / API Contract
- [x] Freeze storage module API contract — WAL durability, MVCC snapshot isolation, crash-recovery, backup/PITR, tiering transparency, error taxonomy (include/storage/storage_api_contract.h) (Target: Q3 2026)
- [x] Define explicit StorageErrorCode taxonomy (WAL_WRITE_FAILED, CHECKPOINT_FAILED, RECOVERY_INCOMPLETE, PITR_INVALID_TIMESTAMP, COMPACTION_ABORTED, STORAGE_EXHAUSTED, …) (Target: Q3 2026)

### Phase 2: Core Implementation
- [~] complete hardening for WAL/MVCC and backup/PITR internals (Target: Q4 2026)
  - [x] Make the WAL replay timeout configurable across all segments through `WALStorage::Config::recovery_timeout` in milliseconds; zero retains unbounded recovery. The earlier 29-case Windows WAL run is historical evidence, not execution evidence for this merge.
  - [x] Fail closed when a persisted replication WAL payload cannot be deserialized; `WALManager` construction now aborts recovery rather than skipping the entry. `WALChecksumTest.InvalidSerializedEntryAbortsRecovery` passed in the separately linked replication runner; the standard CMake target remains blocked by the generated-gRPC compiler error (STO-01).
  - [x] Expose structured `WALStorage::RecoveryResult`, synchronous per-record progress snapshots, non-complete status audit events through `storage.audit`, and cumulative replay/terminal metrics through the process-wide `MetricsCollector`; the full 29-case WAL runtime suite passed (STO-01).
  - [x] Add a deterministic file-backed corruption regression with 10,000 seeded single-bit mutations; all cases failed closed in the standalone WAL runner.
  - [x] Add 1,024 seeded two-bit mutation cases within one WAL frame and verify corruption in segment 3 fails closed after reporting the two-entry valid prefix.
  - [x] Reject incomplete records in non-final WAL segments without truncating their data; add a deterministic regression for this boundary, 256 seeded single-bit cases, and 384 seeded two-bit cases across 12 segments containing payload lengths from 0 to 2048 bytes. The full 29-case Windows WAL runtime suite passes.
  - [~] Validate the existing explicit strict/skip-corrupted mode with quarantine against recovery and durability requirements (STO-01).
  - [x] `SecuritySignatureManager` now rejects null-backend production use instead of silently downgrading integrity persistence to an in-memory map
  - [x] remote cloud backup archive transport now uses provider blob backends plus a manifest-driven restore contract for S3/GCS/Azure
- [~] align tiered/blob/redundancy behavior to bounded runtime contracts (Target: Q4 2026)

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for replay faults, storage pressure, and recovery errors (Target: Q4 2026) ✅ COMPLETE (2026-08-03)
  - [x] Created storage_error_diagnostics.h/cpp with unified error classification
  - [x] Implemented storage_recovery_fault_handler.h/cpp for recovery fault handling
  - [x] Implemented storage_pressure_manager.h/cpp for capacity management
  - [x] Created comprehensive Phase 3 focused tests (24 test cases)
- [x] unify diagnostics across persistence, maintenance, and recovery incident classes (Target: Q4 2026) ✅ COMPLETE (2026-08-03)
  - [x] StorageErrorContext struct for detailed error information
  - [x] emitDiagnosticEvent() for structured event emission
  - [x] Incident type classification (RECOVERY_FAULT, STORAGE_PRESSURE, etc.)
  - [x] Error severity levels (INFO, LOW, MEDIUM, HIGH, CRITICAL)

### Phase 4: Tests
- [x] Contract-hardening focused tests STR-01..STR-16 covering declared WAL durability, MVCC isolation, recovery, and PITR scenarios with mock fixtures (tests/storage/test_storage_contract_hardening_focused.cpp) (Target: Q4 2026). These cases do not prove real process-crash recovery.
- [x] Expand focused regressions for replay, PITR, and tiered/blob edge scenarios (Target: Q4 2026)
- [x] Extend deterministic stress fixtures for mixed write + maintenance workloads (Target: Q4 2026)
- The local Windows results below are historical reports, not execution evidence
  for the current merge or proof of the required CI gates.
- [~] Add real process-termination evidence for `WALStorage`: `WALProcessCrashRecoveryTests` passed 50/50 CTest iterations, verifying exact replay of parent-observed fsynced ACKs; 44 iterations crossed segment rotation. This does not yet test interruption during an append/fsync, RocksDB/index consistency, checkpoint, or backup/restore (STO-07).
  - [x] Run 1,000 local ACK-boundary crashes with a structured JSON report: 1,000/1,000 passed, including 783 rotations in 272.695 seconds. CTest now produces `test-results/wal-process-crash.json`; report schema/replacement, failed-worker reporting, and report I/O failure have focused regressions.
  - [~] PR preflight checks registration and report contracts; the path-filtered PR and scheduled/manual sanitizer workflow requests 1,000 iterations per WAL crash scenario and declares secondary artifacts. Successful Linux/GitHub execution and artifact upload are still required (STO-07).
  - [~] Add `WALProcessUnobservedAppendTests`: release one append beyond the observed ACK prefix, then kill after a seeded delay without awaiting its ACK. Recovery must preserve the prefix and may contain exactly one additional fully validated PUT. The sanitizer caller requests 1,000 iterations per scenario and separate JSON reports. This does not prove a kill inside fsync/rotation or transaction rollback semantics.
    - [x] Local Windows run passed 1,000/1,000 iterations (764 rotations); 762 recovered the additional PUT and 238 only the acknowledged prefix. Both valid outcomes were observed, with no acknowledged entry lost.
  - [x] Verify repeat-recovery stability in both crash scenarios: two fresh verifier processes must validate the same replay prefix, and the second must preserve segment names/sizes/exact byte contents. Both 50-iteration CTests passed (100 crashes, 200 validated reopens); the initial implementation used SHA-256 checks. This proves repeated WAL replay stability, not idempotent application to a primary store.
  - [x] Enforce the first-recovery mutation boundary (2026-11-04): only a strictly shorter identical prefix of the numerically newest segment is permitted in the unobserved-append scenario; all older segments and the segment set remain unchanged. ACK-boundary recovery permits no byte changes. Both 50-iteration crash suites passed with the stronger check.
  - [x] Retain failed-iteration evidence when `--report` is supplied: unique report-adjacent directories preserve the pre-recovery WAL, current WAL, reproduction parameters and error; JSON links the artifact. Successful iterations still clean up. The nightly caller declares failure directories for secondary upload; actual GitHub publication remains unverified.
    - [x] Preserve combined writer stdout/stderr as UTF-8 `writer.log` after shutdown and reader join, including consumed ACKs and unconsumed diagnostic lines. Transcript I/O failure remains fatal and preserves the original writer error in the report. Both 50-iteration crash suites and 40 focused tests plus 14 subtests passed; a real failed iteration retained all 12 ordered ACKs.
    - [x] Prevent evidence loss on retention I/O failure: workspaces are created directly in the evidence root, so failed WALs need no post-failure copy. A failed `failure.txt` write preserves the workspace and reports both the original failure and `retention_error`. Both 50-iteration CTests and 37 focused tests plus 14 subtests passed; a real worker with a diagnostic filesystem failure retained both WAL states.

### Phase 5: Performance and Hardening
- [x] Initial header-bit campaign covered the low bit at each of 156 magic/sequence/type bytes; its report `wal-all-frame-header-corruption.json` passed 502 cases (80 successful reopens, 924 closed failures, 1,005 verifier processes, 120.286 s). The subsequent all-bit campaign below supersedes that mutation breadth for non-length fields. Length fields (13..20) remain a separate confirmed gap: all 64 bit flips across the eight bytes in the ACKed final frame yielded 61 `TruncatedTail` recoveries (11/12 entries and 117-to-78-byte truncation) plus three fail-closed CRC errors; see the blocked design item.
- [x] Expand all non-length protected bytes to all eight bit positions (2026-11-04): 2,832 single-bit faults across magic/sequence/type, payload, and CRC bytes of all 12 fixture frames failed closed twice without WAL mutation. `wal-all-protected-bits.json`: 2,980 total cases (40 tail prefixes, 108 older-segment tails, 2,832 bit faults), 80 successful reopens, 5,880 failed opens, 5,961 verifier processes, 826.929 s. Exact byte/bit sets per segment, three fingerprints, report status, and successful cleanup verified independently. 67 tests plus 40 subtests passed. The separate 64-bit length-field diagnostic still finds 61 destructive tail truncations; this campaign does not claim length-field safety.
- [~] Validate STO-01's approved v2 length-integrity design (Target: M1 · 2026-12-15): new writes use a distinct frame magic, header CRC before lengths, payload CRC, and independently checked commit boundary. Existing v1 records are read without rewrite; an ambiguous full-header v1 tail now fails closed and remains unchanged. V2 tails with a valid header and incomplete body/boundary remain truncatable only at the newest segment. In-place downgrade is unsupported after v2 writes; rollback requires restoring a pre-upgrade WAL/data backup. Added focused regression source covers all 64 length bits, mixed v1/v2 replay, ambiguous v1 preservation, and interrupted v2 tails; execution, platform, crash, and ≤5% replay-regression evidence remain open.
- [x] Cover payload/CRC corruption in all twelve fixture frames, not only the final frame: flip the low bit once at each of 198 byte positions, and reject each fault twice without WAL mutation. Reports and reproduction metadata include absolute `segment_byte_offset`; older-segment fixture lengths are explicitly guarded. Local `wal-all-frame-corruption.json` passed 346 cases (80 successful reopens, 612 closed failures, 693 verifier processes, 83.410 s); exact per-frame offset sets, fingerprints and cleanup verified independently. 67 focused tests plus 39 subtests and Python syntax checks passed (2026-11-04). Historical reports unchanged; this is not all-bit/header corruption or targeted syscall evidence.
- [x] Preserve the injected fault state in `before-recovery/` before any boundary-campaign verifier; retain it alongside current `wal/` on failure. Snapshot I/O failure stops before recovery and retains the original WAL. Regression tests reproduced missing evidence on both positive and negative recovery paths. All 166 real-worker cases passed again (`wal-tail-forensic-retention.json`, 80 successful reopens, 252 closed failures, 333 processes, 40.822 s); 66 focused tests plus 37 subtests passed (2026-11-04). A diagnostic real-worker count mismatch retained the original 79-byte tail and repaired 78-byte tail with explicit failed status; it is retention evidence, not a production recovery defect.
- [x] Extend the checked-in tail campaign to all three older segments: 36 incomplete-frame cuts per segment, with `affected_segment` in results and reproduction metadata. Local report `build-msvc-windows-debug/test-results/wal-tail-all-segments.json` passed 166 cases (80 successful reopens, 252 closed failures, 333 verifier processes, 43.566 s). Every older-segment failure preserved WAL bytes on both opens; 38 partial latest tails were repaired. Exact fault sets and existing contracts passed 64 focused tests plus 35 subtests (2026-11-04). The sanitizer caller runs the expanded script; GitHub execution and syscall/primary-store evidence remain open.
- [x] Check in `tests/storage/test_wal_tail_boundaries.py`; the sanitizer caller requests JSON and failure-directory uploads. Historical local execution passed 94 cases (80 successful reopens, 108 closed failures, 189 verifier processes, 21.146 s); 64 focused tests plus 35 subtests, actionlint and Bash syntax checks passed (2026-11-04). Actual GitHub execution remains open.
- [x] Exhaustive local disk-fault campaign after a real writer kill (2026-11-04): all 40 byte-prefix lengths of the final 39-byte frame passed exact prefix/repeat-replay checks; all 18 payload/CRC byte bit-flips and 36 incomplete older-segment tails failed closed without mutation on two attempts. Evidence: `build-msvc-windows-debug/test-results/wal-tail-boundaries-20261104.json` (94 cases, 80 successful reopens, 108 failed opens, 189 verifier processes including one count probe, 31.203 s). This ad-hoc campaign is not CI-registered or a syscall-kill test; the fixture ACKed 12 writes before deliberate disk mutation, which tests preservation of entries 1..11 rather than ACK durability under process kill alone.
- [x] Checkpoint the JSON report after every validated iteration, retaining `running` until final checks pass. A forced parent termination preserves the last checkpoint; progress-write errors stop subsequent iterations. Both 50-iteration crash suites and 60 focused tests plus 33 subtests passed (2026-11-04). The parent-termination regression uses test-only iteration results to verify reporting, not additional WAL durability.
- [x] Preserve verifier stdout/stderr on 30-second subprocess timeouts in both replay attempts, with explicit expected count and chained timeout cause. Timeout never triggers N+1 tolerance. Both 50-iteration crash suites and 57 focused tests plus 33 subtests passed (2026-11-04); a real subprocess timeout preserved both flushed output channels.
- [x] Reject recognized sanitizer diagnostics independently of exit status in the writer and both verifier attempts, including writer output after the final ACK. Both 50-iteration crash suites and 53 focused tests plus 30 subtests passed (2026-11-04). Tests verify diagnostic text detection, not execution of instrumented sanitizer binaries; scheduled sanitizer evidence remains open.
- [x] Bind new crash reports to worker and harness file SHA-256 fingerprints; fail on fingerprint I/O errors or differences at run end. Both 50-iteration crash suites and 46 focused tests plus 16 subtests passed (2026-11-04). This does not identify loaded dependency DLLs or detect changes reverted between checks; older scale reports remain historical, without retroactive fingerprints.
- [x] Revalidate the fully hardened harness at nightly-sized local scale (2026-11-04): both scenarios passed 1,000 crashes each with two verified reopens and first/repeat byte checks (4,000 reopens total). ACK-boundary: 783 rotations, no byte changes, 378.079 s. Unobserved append: 758 rotations, 635 additional PUTs, 365 prefix-only recoveries, 174 permitted first tail repairs, 560.185 s. Separate `*-hardened-1000.json` reports preserve this evidence without replacing older reports; both evidence roots are empty after successful cleanup. This is Windows local evidence, not sanitizer/GitHub execution.
- [x] Propagate writer pipe/read decoding failures through the ACK channel and check unconsumed errors after reader join. Errors after the last ACK must fail before recovery, with the partial writer transcript retained. Both 50-iteration crash suites and 42 focused tests plus 16 subtests passed (2026-11-04).
- [~] Sanitizer-nightly now disables recoverable sanitizer errors with `-fno-sanitize-recover=all` for both C/C++ and both modes. Contract tests and executed Bash flag selection pass; sanitizer runtime execution remains unverified. The latest inspected develop run (41760710588) failed compiling sharding before validation.
- [x] Add SGRG-01..SGRG-06 benchmark harnesses in `benchmarks/storage/bench_storage_release_gates.cpp`. The harness uses in-memory mocks and contains target labels; it is not evidence that production storage met these thresholds.
- [!] Representative-hardware p95/p99 and throughput comparison against a release baseline is not evidenced by the benchmark source or CMake registration; TODO: link executed results before marking validated.

### Phase 6: Documentation and Acceptance
- [x] core storage module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries
- [x] Contract header frozen: include/storage/storage_api_contract.h
- [x] Contract-hardening tests delivered: tests/storage/test_storage_contract_hardening_focused.cpp (STR-01..STR-16)
- [x] Release-gate benchmarks delivered: benchmarks/storage/bench_storage_release_gates.cpp (SGRG-01..SGRG-06)

## Production Readiness Checklist

- [x] core storage surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] Contract header frozen: include/storage/storage_api_contract.h (Phase 1)
- [x] Contract-hardening tests: tests/storage/test_storage_contract_hardening_focused.cpp (Phase 4, STR-01..STR-16)
- [x] Release-gate benchmarks: benchmarks/storage/bench_storage_release_gates.cpp (Phase 5, SGRG-01..SGRG-06)
- [x] Benchmark CMakeLists registered: benchmarks/storage/CMakeLists.txt
- [x] Error diagnostics system: include/storage/storage_error_diagnostics.h (Phase 3)
- [x] Recovery fault handler: include/storage/storage_recovery_fault_handler.h (Phase 3)
- [x] Storage pressure manager: include/storage/storage_pressure_manager.h (Phase 3)
- [x] Phase 3 focused tests: tests/storage/test_storage_phase3_error_handling_focused.cpp (24 test cases)
- [~] remaining hardening tasks closed for durability/recovery edge paths
- [x] benchmark gate harness sources and CMake registration exist; measured release-baseline stabilization is not established by this checklist
  - Wave D dedicated gates ST-BM-01..04 delivered in `benchmarks/storage/bench_storage_dedicated_gates.cpp`

## Known Issues and Limitations

- runtime behavior depends on storage configuration, backend profile, and workload shape.
- selected replay/recovery/tiering edge scenarios need continued hardening.
- benchmark depth should continue expanding for advanced storage workloads.
- provider-native remote transport now depends on the linked blob backend plus credentials/runtime environment; multipart/retry soak hardening remains follow-up work.

## Breaking Changes

No breaking storage contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `storage`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027)
  - Delivered: `tests/storage/test_storage_highcardinality_stress.cpp` (ST-STRESS-01..03: 100k-key write, concurrent compaction, blob tiering edge cases)
  - Delivered: `benchmarks/storage/bench_storage_dedicated_gates.cpp` (ST-BM-01..04: write p95, read p95, WAL-replay throughput, compaction trigger p95)
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027)
  - Delivered: `tests/integration/test_storage_engine_soak.cpp` (ST-SOAK-01..03: write throughput ≥10k w/s, WAL replay stability, compaction reliability)
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_STORAGE_ENGINE.md` (5 scenarios: WAL corruption, compaction stall, blob tier mount failure, PITR restore failure, write stall)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [~] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [~] Benchmark harness sources exist; benchmark-backed p95/p99 baselines on representative hardware are not evidenced (Target: Q1 2027)
  - `benchmarks/storage/bench_storage_dedicated_gates.cpp` ST-BM-01..04 is a harness, not a result artifact. The STO-01 ≤5% replay-regression comparison against a recorded baseline remains open.
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_STORAGE_ENGINE.md`
