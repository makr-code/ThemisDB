---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-06"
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
Canonical references: `include/transaction/transaction_manager.h`, `include/transaction/lock_manager.h`, `include/transaction/saga.h`, `include/transaction/distributed_transaction_manager.h`, `src/transaction/transaction_manager.cpp`, `tests/test_savepoints.cpp`, `tests/transaction/test_transaction_occ.cpp`, `tests/server/test_api_integration.cpp`
Related issues: #7093, #7167

# Transaction API contract

## Public surfaces

- `TransactionManager` coordinates local transaction lifecycle and exposes transaction state/timeout behavior.
- Session transactions created by `beginTransaction()` are manager-owned.
  Their terminal calls serialize with transaction operations; only a winning
  confirmed commit or RocksDB rollback increments its terminal counter and
  invokes the best-effort recovery-record helper.
  Recovery-record metrics count attempts, not confirmed persisted records:
  the helper warns and returns if its file cannot be opened, does not check
  subsequent stream errors, and terminal success does not report that failure.
  Exactly-once durable recovery publication is not established.
  `rollbackTransactionOutcome()` distinguishes `NotFound`, `AlreadyCompleted`,
  `CompetingDecision`, and
  `CleanupFailedOrUnknown`; the bool `rollbackTransaction()` is true only for
  confirmed rollback. `Transaction::commit()` and `rollbackOutcome()` delegate
  to the manager while it is alive. Manager destruction rejects later handle
  finalization and attempts to roll back active sessions; cleanup failure is
  not proof of rollback. If RocksDB cleanup is unconfirmed, the manager retains
  the session with its rollback decision fixed; a later rollback request retries
  storage cleanup without repeating SAGA compensation or publishing counters /
  recovery records. Only a confirmed rollback decision publishes one abort and
  completes the session. An indeterminate RocksDB commit outcome is tracked
  separately from cleanup: confirmed `Rollback()` establishes storage cleanup
  only, not that the attempted commit failed to persist. Until cleanup is
  confirmed, rollback returns `CleanupFailedOrUnknown`; after cleanup is
  confirmed, it returns `CommitOutcomeUnknown`. Neither outcome publishes an
  abort counter or ABORT recovery record, retires the session as rolled back,
  or repeats `Rollback()` after cleanup succeeds. Durable reconciliation and
  process-restart recovery for an unknown decision remain open. Repeated
  retries can therefore remain unresolved.
- `stageEntityPut()` and `stageEntityErase()` now stage a transactional CDC
  outbox record in the same MVCC transaction as entity, OCC/history and
  secondary-index writes. A commit publishes entity/index/outbox atomically;
  rollback removes all staged effects. Post-commit relay remains a separate
  at-least-once step and is not an exactly-once downstream guarantee.
- `CrashRecoveryManager::logBegin()`, `logOperation()`, `logCommit()`, and
  `logAbort()` now return checked publication status. A returned false means
  the record was neither confirmed written nor synchronized; manager terminal
  counters and completed-session publication must not proceed on that status.
  WAL paths use `FlushFileBuffers()` on Windows and `fsync()` on POSIX when
  `sync_on_write` is enabled. Recovery abort/checkpoint publication and failed
  undo remain explicit failure states rather than success-shaped cleanup.
- The direct value-returning `TransactionManager::begin()` path is not stored
  in the manager session map and still finalizes directly. It therefore does
  not share session counters or recovery-record publication; this path remains
  outside the verified single-owner contract. Manager-owned transactions cannot
  be moved. Direct transaction moves are supported only between identical
  database/index owners; move assignment first rejects a destination with an
  unknown commit outcome or pending cleanup, before rolling back or mutating
  either transaction. All finalization and compensation-attempt state follows
  the moved transaction. The added outcome fields change public structure layout
  and require dependent binaries to rebuild.
- `Transaction::getSaga()` still exposes a mutable reference. Callers must not
  access it concurrently with transaction operations or finalization; that
  reference is not covered by the transaction operation mutex.
- `LockManager::acquireLock()` and `upgradeLock()` return `LockResult` with
  `GRANTED`, `TIMEOUT`, or `DENIED`; the default lock wait is five seconds. A
  single shared-lock upgrader may wait while other holders drain; a competing
  upgrader is denied to break the cycle. `DENIED` and `TIMEOUT` leave the
  caller's existing shared lock held, so a denied transaction must abort or
  release its locks. The API also exposes release and two-phase-locking phase
  operations.
- `Transaction::trackPredicateRead()` rejects a SERIALIZABLE read when predicate-lock capacity is exhausted; callers must stop or abort that operation. Predicate tracking remains a no-op when predicate locking is explicitly disabled.
- `Transaction::addVector()`, `updateVector()`, and `removeVector()` reject
  before staging entity or index mutations until commit-aware vector
  publication is implemented. Other previously staged writes are unchanged.
- `Transaction::getEntityVersion()`, normal and bulk entity mutations, and
  `optimisticPut()` / `optimisticErase()` share the
  `occ:ver:<table>:<pk>` marker. An absent marker is version zero only when the
  entity is also absent; an existing legacy entity without a marker, unreadable
  or malformed markers, and stored-zero markers fail closed. Normal writes
  migrate an existing legacy entity by committing its first marker with the
  rewrite. Mutations lock the marker before changing it, reject version
  overflow, and advance it on successful writes; deletes keep a higher
  tombstone so recreation cannot reuse a version. Direct `POST /entities/batch`
  storage batches, raw-key `POST /v2/documents`, and gRPC document writers using
  separate `__ver/` counters do not participate in this marker contract. Do not
  use transaction OCC as a writer-independent create-if-absent or lost-update
  guard until all supported writers share the contract. A failed optimistic
  mutation can have staged writes; roll back the transaction rather than
  committing it after an error. Deterministic injection coverage for an active
  storage-read failure remains open.
- `Saga` registers compensating callbacks and exposes `compensate()` /
  `compensateWithRetry()`. `compensate()` runs callbacks once in reverse order,
  counts failed callbacks, and continues after recognized exception types;
  non-standard exceptions are counted and rethrown. `compensateWithRetry()`
  uses a configurable retry count (default: three).
- Named and anonymous `Transaction` savepoints use one ordered LIFO stack.
  `rollbackToSavePoint()` consumes the newest entry; named rollback consumes
  the named entry and every newer entry. Both restore RocksDB state, the
  transaction write-set length, and per-key base/our values used for conflict
  reporting. `releaseSavepoint()` consumes the named entry and newer entries
  while preserving writes; each storage pop is checked, and local stack entries
  are removed only after the corresponding storage operation succeeds.
  `getSavepoints()` lists named entries only. Savepoint rollback does not run or
  discard SAGA compensations: they remain registered for transaction-level
  rollback because RocksDB cannot reverse external effects. Check SAGA metrics
  after rollback; a failed compensator is not proof of compensation. A named
  rollback or release can partially remove newer savepoints before a later
  storage pop fails; the returned error is not success, and callers should
  abort the transaction rather than assume the requested target was completed.
- `DistributedTransactionManager` uses participant callbacks (`onPrepare`, `onCommit(txn_id, commit_timestamp_ns)`, `onAbort`) and the declared distributed-state enum. Remote participants require a non-empty endpoint and explicit Phase-1 PREPARE and Phase-2 decision transports before `beginDistributed()` admits the transaction; missing values fail with `std::invalid_argument`. A positive authoritative `commit_timestamp_provider` value is allocated once, persisted in the COMMIT decision WAL record, and passed unchanged to every local and remote Phase-2 callback and after restart. Missing, non-positive or throwing providers fail COMMIT closed before participant notification; because no COMMIT append began, a caller may still select durable ABORT. Once a configured-WAL COMMIT append starts, append/flush failure is ambiguous: Phase 2, ABORT, and timestamp replacement are blocked until complete WAL recovery. Restart may then select ABORT only if the complete replay proves no COMMIT was retained, or replay COMMIT with the retained exact timestamp. ABORT callbacks carry no COMMIT timestamp. A transaction admitted through the static RPC hooks retains those hook snapshots until the decision is completed, so clearing a hook affects only later admissions. No production `DistributedTransactionManager` construction currently supplies `commit_timestamp_provider`; deployments must wire an authoritative allocator before claiming positive DTM COMMIT E2E coverage. The generic core gRPC Phase-2 adapter cannot transport this timestamp and therefore rejects COMMIT.
- A prepare vote can fail; commit/abort operations are not interchangeable.
- `GlobalTransactionManager` and `DistributedTransactionManager` recovery use
  an atomic, bounded WAL-cache snapshot, not an on-disk replay. A missing
  prefix, sequence gap, cache eviction, in-process truncation or ambiguous WAL
  append makes recovery throw; failure to confirm the WAL flush also throws
  before replayed Phase-2. The aggregate recovery report blocks readiness.
  Their WAL opens reject an incomplete physical tail without discarding it.
  Serialize recovery, its readiness report, and transaction admission/lifecycle
  operations; the report itself is not a gate. With default settings recovery
  is unavailable after more than 10,000 retained entries, including completed
  transactions, until an independently verified reconciliation and safe WAL
  replacement procedure is established. Do not delete the WAL to restore
  availability. A prior permissive open that already discarded a torn tail,
  external deletion/replacement of all WAL files, and missing acknowledged
  writes cannot be detected from the remaining WAL; exclusive directory
  ownership and intact storage/provisioning are prerequisites, not proven by
  this check. Existing WALs with unknown provenance require reconciliation.
  The entry-count limit does not bound individual payload sizes or scan time.
  Sharding WAL `max_segments` is not enforced by this backend; `truncate`
  can delete whole old segments irrespective of its LSN argument. It is not
  an independently safe transaction-retention protocol. WAL-disabled recovery
  retains its existing volatile-only semantics and is not evidence of durable
  recovery; deployments requiring durable readiness must configure a WAL.

## Caller obligations and failure cases

- Check lock status before proceeding with protected work; handle timeout and denial separately.
- Treat negative/non-positive transaction timeouts according to `Transaction::setTimeout()` (normalized to no timeout in the header).
- Compensation callbacks may fail; do not claim that a saga is fully compensated without checking its state/metrics.
- Use only the states declared in the specific distributed interface. This enum does not declare `IN_DOUBT`; recovery APIs have their own contract.

## Validation references

Use the closest focused suites: `tests/transaction/test_transaction_finalization.cpp`,
`test_adaptive_deadlock_prevention.cpp`, `test_saga_orchestration_hardening.cpp`,
and `test_transaction_distributed_2pc.cpp`. The live HTTP cases are in
`tests/server/test_api_integration.cpp`; targets are registered by the module
CMake files.

Verification on 2026-12-06: `TransactionFinalizationFocusedTests` passed
(14 tests), and `test_api_integration_server_FocusedTests` passed (4 selected
live HTTP tests). The WAL-fault ingress case verifies an indeterminate commit
followed by unconfirmed cleanup, including retained manager state and no abort
counter or record. It does not exercise confirmed cleanup after an indeterminate
commit (`CommitOutcomeUnknown`) or deterministically fail RocksDB's
`Rollback()` operation; those cases remain unverified.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source and workflow guidance.
