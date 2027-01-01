---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-07"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "api-contract"
Canonical_References:
  - "include/storage/storage_api_contract.h"
  - "include/storage/storage_engine.h"
  - "include/themis/base/interfaces/storage_interface.h"
  - "include/storage/wal_storage.h"
  - "include/storage/rocksdb_wrapper.h"
  - "include/storage/tensor_network_storage_engine.h"
  - "include/storage/mvcc_store.h"
  - "src/storage/storage_engine.cpp"
  - "src/storage/wal_storage.cpp"
  - "src/storage/tensor_network_storage_engine.cpp"
  - "src/storage/mvcc_store.cpp"
  - "src/tensor/adapter_repository.cpp"
  - "tests/tensor/test_adapter_repository_snapshot.cpp"
  - "tests/storage/test_storage_contract_hardening_focused.cpp"
  - "tests/storage/test_storage_engine_prod.cpp"
  - "tests/storage/test_streaming_ingest_rocksdb_failure.cpp"
  - "tests/test_mvcc_wal_integration.cpp"
  - "tests/storage/CMakeLists.txt"
  - "benchmarks/storage/bench_storage_release_gates.cpp"
  - "benchmarks/storage/CMakeLists.txt"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

> Exact model backend not verifiable from final document text alone.

# Storage API contract and conformance evidence

## Scope and authority

[`include/storage/storage_api_contract.h`](../../include/storage/storage_api_contract.h)
declares a normative, binding v1.x contract for WAL durability, MVCC,
recovery, backup/PITR, tiering, and storage error codes. Its wording expresses
the intended contract; declaration, constants, and contract-focused tests do
not by themselves show that all storage components enforce it end to end.

Use the public API and matching implementation for concrete runtime behavior.
Where this document identifies a gap, retain the header as the contract
declaration and treat conformance as unverified until implementation-linked
tests and execution evidence close the gap. This document does not modify or
weaken the C++ contract.

## Current public surfaces

- `RocksDBWrapper::TransactionWrapper::rollbackWithStatus()` returns true
  only when RocksDB confirms rollback for an active transaction. Inactive or
  uninitialized state, RocksDB status failures and exceptions return false.
  The existing void `rollback()` remains available but discards the outcome;
  callers that expose rollback success must use the status-bearing method.
  Deterministic rollback-failure injection is not currently available.

- [`StorageEngine`](../../include/storage/storage_engine.h) implements
  `IStorageEngine` in namespace `themis`. Its declared operations include
  `open`, `close`, `put`, `get`, `del`, and callback-based `scanRange`,
  `scanPrefix`, and `scanPredicate`. The CRUD methods return `Result` values;
  `get` returns `Result<std::string>`, not `std::optional<std::string>`.
- [`WALStorage`](../../include/storage/wal_storage.h) is a separate append,
  replay, checkpoint, and flush API. `Config::fsync_on_write` defaults to
  `true` but is configurable. Its existence does not establish that every
  `StorageEngine` write passes through this WAL.
  In the implementation, `flush()` fails with
  `ERR_STORAGE_TRANSACTION_FAILED` if there is no active writable segment.
  If `fsync` fails, it returns
  `ERR_STORAGE_DISK_FULL`; when that failed call has elapsed more than the
  existing 30-second threshold, the error message specifically says durability
  was not confirmed. The elapsed threshold is checked after `fsync` returns; it
  does not establish that a hung call is interrupted at 30 seconds. This is
  implementation behavior from
  [`wal_storage.cpp`](../../src/storage/wal_storage.cpp), not new test evidence.
  `Config::recovery_timeout` is a millisecond deadline across segments; zero
  is unbounded, negative values are rejected, and blocking I/O and callbacks
  cannot be interrupted. `open()` can report `RecoveryResult` and synchronous
  progress snapshots. Recovery metrics use `MetricsCollector`, and non-complete
  outcomes emit through `storage.audit`; observers should be fast and must not
  throw. Public structure layout changes require binary consumers to rebuild.
- [`MVCCStore`](../../include/storage/mvcc_store.h) is a separate
  HLC-versioned store backed by a supplied, already-open `RocksDBWrapper`. It
  exposes version writes and timestamp-relative reads; this surface is not
  itself a general transaction manager. The additive
  `putVersionInTxn()`/`getVersionInTxn()` pair uses a reserved identity-bearing
  v2 namespace, requires an active caller transaction, treats empty values as
  tombstones, and fails closed on identity/timestamp/payload conflicts. Clock
  advancement is not rolled back with storage. These records are excluded from
  legacy MVCC reads and discovery/export and do not yet provide v2 snapshot
  reads, GC, secondary-index history, or migration. The Raft DB 2PC batch
  stages identity-bearing primary versions/tombstones in its shared apply
  transaction, but Participant COMMIT wiring and timestamp-bounded index
  parity remain open.
- `ITensorStorageBackend::readPrefixSnapshot()` returns all matching key/value
  pairs from one point-in-time view. The RocksDB implementation reads through
  a RocksDB snapshot, while the in-memory implementation copies under its
  mutex; unsupported backends fail closed rather than composing `listKeys()`
  and `get()` calls. The default method preserves source compatibility for
  backends that do not override it, but the new virtual slot changes the
  interface ABI, so binary consumers and custom backends must be rebuilt
  together. `AdapterRepository::loadAdaptersSnapshot()` uses this operation to
  validate and decode a tenant's complete adapter set without returning partial
  results.
- [`RocksDBWrapper::Config`](../../include/storage/rocksdb_wrapper.h) accepts an
  optional borrowed `rocksdb::Env*` for file I/O. Null selects RocksDB's default
  environment; a supplied environment must outlive the wrapper and its RocksDB
  handles. The field is appended to preserve existing aggregate-initializer
  ordering, but consumers that depend on binary layout must rebuild.
- `RocksDBWrapper::localWriteDurability()` reports the effective ordinary-write
  options (`WalDisabled`, `AsyncWal`, or `SynchronousWal`).
  `Config::enable_wal` is the canonical WAL switch and
  `disable_wal_for_benchmark` is an explicit measurement-only override. The
  retained `wal_enabled` field is diagnostic-only and does not override those
  effective options. `force_sync_on_write=true` is rejected during `open()`
  whenever the effective configuration has disabled the WAL.
- `TransactionWrapper::commitWithOutcome()` returns an explicit
  `CommitOutcome`; `commit()` remains the boolean convenience view and reports
  true only for `Committed`. A failed synchronous commit is
  `DurabilityUnconfirmed`, and a backend not-supported result is
  `UnsupportedDurability`; neither is retried or converted into an asynchronous
  fallback. `beginDurableTransaction()` is rejected when the wrapper WAL is
  disabled. A successful asynchronous-WAL commit establishes process-restart
  recovery evidence only, not per-commit power-loss durability.
- `RocksDBWrapper::open()` rejects `Config::read_only=true` before closing an
  existing DB or accessing its paths. It does not provide read-only access; the
  flag is not a guard for mutating maintenance operations such as restore.
- `StorageErrorCode` and the inline classification helpers are declared in
  `themis::storage` by `storage_api_contract.h`. They are not the `Result`
  error codes returned by `StorageEngine`'s `IStorageEngine` methods.

The former API table included operations, options, and limits not declared by
the current `IStorageEngine` public interface; those unsupported entries have
been removed from this API summary.

## Declaration versus demonstrated behavior

| Contract area | Normative declaration | Current test/implementation evidence | Conformance status |
|---|---|---|---|
| WAL durability and sequencing | Write-before-ack, idempotent replay, monotonic sequence numbers, checkpoint ordering, and bounded replay when a timeout is configured. | `WALStorage` has a file-backed append/replay/checkpoint API and a millisecond `Config::recovery_timeout`. Earlier Windows reports record 29 WAL tests and 50 ACK-boundary process crashes; those are historical results, not execution evidence for this merge. STR-01–04 and STR-09–11 use mocks; `tests/test_mvcc_wal_integration.cpp` uses RocksDB's internal WAL, not `WALStorage`. | Current-merge execution, in-flight append/fsync, the RocksDB primary-store path, and checkpoint ordering under process kill remain unverified. |
| MVCC isolation | Read-your-writes, snapshot isolation, dirty-read prevention, and transaction/version limits. | The contract-hardening test's STR-05–08 use a minimal `MockMvccTx`. The source for `tests/test_mvcc_wal_integration.cpp` uses RocksDB-backed `MVCCStore` and includes timestamp reads, version scans, GC, and close/reopen persistence cases. Those cases do not establish transaction-level read-your-writes, dirty-read prevention, or conflict semantics. | Some concrete MVCC read/version/GC behaviors have implementation-backed test source; full declared transaction semantics remain unverified. No test execution or pass is claimed here. |
| Recovery | Checkpoint-based replay, torn-tail handling, structured recovery status/progress, and recovery limits/diagnostics. | `WALStorage::open()` exposes `RecoveryResult` and progress snapshots; `MetricsCollector` records replay progress and terminal attempt/duration; non-complete outcomes emit through `storage.audit`. Earlier Windows reports record 29 file-backed WAL cases, a separately linked replication regression, and 50 ACK-gated process-kill iterations. The contract-hardening replay helper uses mocks; the MVCC test exercises normal RocksDB close/reopen, not `WALStorage` crash recovery. | Historical runs are not current-merge execution evidence. In-flight crash, RocksDB/index recovery, checkpoint/backup coverage, and validation of the implemented quarantine override remain open. |
| Backup and PITR | Consistent snapshots, timestamp restore rules, retention, and concurrency limits. | `PITRManager` now uses identity-complete reverse events and one durable primary/index/history/OCC transaction, and requested auto-backup is a real RocksDB checkpoint. Focused real-RocksDB failure, reopen and process-crash tests are added. | Current-build execution remains required before end-to-end closure; filesystem power-loss and deployment qualification remain separate gates. |
| Tiering | Hot/warm/cold migration is transparent to readers and obeys the declared failure/timeout behavior. | The contract-hardening suite has no tiering conformance case. Separate tiering APIs and tests do not by themselves prove the complete declaration across concurrent reads and migration. | Requires implementation-linked concurrent migration/read tests and recorded results. |
| Error taxonomy | Storage operation failures map to the declared codes; helper functions classify selected errors. | STR-12 and STR-16 check classification helpers. The phase-3 focused suite checks diagnostic/fault-handler behavior, but neither establishes that all real operation errors map to the declared taxonomy. | Helpers are source-declared and selectively tested; end-to-end mapping remains open. |

### Recovery conformance gap: corrupted length fields

The historical 12-PUT diagnostic tested all 64 individual bit flips across
the final frame's eight key/value length bytes: 61 caused `TruncatedTail`,
replayed only 11 entries, and truncated `wal_000004.log` from 117 to 78 bytes;
three smaller lengths failed closed. Report `wal-tail-length-all-bits.json`
records the outcomes. This was the confirmed pre-remediation data-loss defect.

New writes use the explicitly versioned v2 frame in
[`wal_storage.h`](../../include/storage/wal_storage.h): a header CRC is checked
before either length is trusted, and a separately checksummed commit boundary
is required before replay. A valid v2 header with a physically incomplete tail
can be truncated only in the newest segment after checking for a later complete
record. Existing v1 records are read without rewriting; if a full v1 header
declares more bytes than remain, recovery now fails closed and leaves the WAL
unchanged because v1 has no independent way to distinguish damaged lengths
from an interrupted append. New v2 records may follow v1 records in the same
segment. A v1 binary cannot read v2 frames, so rollback after the first v2
append requires restoring a pre-upgrade WAL/data backup; in-place downgrade is
unsupported.

The focused WAL test source now includes all 64 v2 length-bit mutations with
byte-preservation checks, valid mixed-version replay, and incomplete v2-tail
recovery. Source/test registration is not execution evidence; those tests
remain pending execution on this merge. Historical non-length corruption
campaigns do not establish the new format's test or release readiness.

The test registration in
[`tests/storage/CMakeLists.txt`](../../tests/storage/CMakeLists.txt) is source
registration, not evidence that a target was built or passed. Separately,
[`test_storage_engine_prod.cpp`](../../tests/storage/test_storage_engine_prod.cpp)
exercises basic `StorageEngine` CRUD and callback scans against RocksDB; it does
not establish cross-component WAL or broader contract conformance. The source
for [`tests/test_mvcc_wal_integration.cpp`](../../tests/test_mvcc_wal_integration.cpp)
covers RocksDB-backed MVCC timestamp reads, version enumeration, GC, and
close/reopen persistence. Its RocksDB internal WAL is not the separate
`WALStorage` API, and the source does not prove WAL ACK ordering or PITR.
Source or registration presence is not execution evidence. The focused
`test_streaming_ingest_rocksdb_failure.cpp` source injects an error into a real
later RocksDB WAL append, but it has not yet been executed; no pass is claimed.

## Performance and limits

The size, timeout, concurrency, and retention values in
`storage_api_contract.h` are normative declarations, not proof that each value
is enforced by every implementation. The prior latency table had no matching
current benchmark sources or recorded performance evidence, so its numerical
claims have been removed.

The existing
[`bench_storage_release_gates.cpp`](../../benchmarks/storage/bench_storage_release_gates.cpp)
is an in-memory/mock harness with no real RocksDB or disk I/O. Its source
thresholds and CMake registration do not establish measured production
performance or a passing release gate. The benchmark target is conditional on
`THEMIS_BUILD_BENCHMARKS` and Google Benchmark availability, as shown in
[`benchmarks/storage/CMakeLists.txt`](../../benchmarks/storage/CMakeLists.txt).

## Conformance follow-up

The `unobserved-append` crash scenario releases one more append after N observed
ACKs, then kills without observing its ACK. Its valid replay range is exactly
N..N+1 fully checked PUT entries; corrupt/missing-prefix/extra-entry outcomes
are failures. This explicitly separates an unobserved ACK from an uncommitted
transaction. Timing-based kills do not prove interruption inside a syscall.
Its local Windows 1,000-iteration run passed, observing both valid outcomes:
762 recovered the extra entry, 238 only the ACK prefix, with 764 rotations.
This is not evidence for primary-store/index or transaction recovery.

Both crash scenarios now verify a second fresh recovery with the exact first
replay count and unchanged segment names, sizes and exact byte contents. The two
50-iteration CTests passed locally (100 crashes, 200 validated reopens).
This demonstrates repeated WAL replay stability only, not idempotent
application to a primary store. JSON reports record the verified reopen count
and pre-/post-first-recovery WAL sizes without claiming torn-tail coverage
when no truncation was observed.

First recovery is also checked byte-for-byte: no segment-set change, no older
segment mutation, and only prefix-preserving truncation of the numerically
newest segment in the unobserved-append scenario. ACK-boundary recovery must
leave every byte unchanged. Both 50-iteration crash suites passed with this
additional check on 2026-11-04; primary-store conformance remains open.

When `--report` is supplied, failed iterations preserve test evidence in
unique report-adjacent `<report-stem>-failures/iteration-*` directories.
`failure_artifact` identifies the retained original pre-recovery WAL, current
WAL, requested reproduction parameters and error. Early writer failures may
have no WAL or pre-recovery snapshot. This is test diagnostics, not a production
backup or quarantine API; actual CI artifact publication remains unverified.
The writer workspace is created directly in the evidence root; failure retention
does not copy the original. If `failure.txt` cannot be written, the workspace
remains and the failed report records `retention_error` alongside the original
failure. An unwritable evidence root stops the run before the writer starts.

The separate ACK-boundary process harness passed an additional local Windows
run of 1,000/1,000 iterations (783 with rotation). Its `--report` option emits
a JSON scenario/seed/status summary plus ACK and segment counts for each
completed iteration. CTest produces a report under
`test-results/wal-process-crash.json` in the build directory. This extends
local evidence volume only: it does not demonstrate in-flight fsync/crash
semantics or scheduled CI execution/artifact publication.

Before describing the whole header contract as implemented, add and run
implementation-linked tests for:

1. Extend process-crash coverage from ACK-gated `WALStorage` writes to the
   RocksDB primary-store/index path, in-flight torn/failed writes, replay
   idempotency, and checkpoint ordering.
2. Record execution evidence for the existing RocksDB-backed MVCC test source;
   separately test the transaction boundary intended to provide
   read-your-writes, isolation, and conflict behavior.
3. Actual backup/PITR artifact consistency and restore, including concurrent
   writes and invalid timestamps.
4. Tier migration with concurrent foreground reads, plus end-to-end error-code
   mapping and enforcement of any declared limits.
5. Any claimed performance threshold using a stated build/hardware setup and
   recorded benchmark output; do not substitute the mock harness for storage
   I/O measurements.

Until that evidence exists, keep the header's normative declarations distinct
from demonstrated runtime behavior. For detailed component boundaries see the
[storage implementation guide](../../src/storage/IMPLEMENTATION.md), and for
test/benchmark registration see the linked CMake files above.
