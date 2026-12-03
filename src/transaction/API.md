---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-02"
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
Canonical references: `include/transaction/transaction_manager.h`, `include/transaction/lock_manager.h`, `include/transaction/saga.h`, `include/transaction/distributed_transaction_manager.h`
Related issues: #7093, #7167

# Transaction API contract

## Public surfaces

- `TransactionManager` coordinates local transaction lifecycle and exposes transaction state/timeout behavior.
- Session transactions created by `beginTransaction()` are manager-owned.
  Their terminal calls serialize with transaction operations; only a winning
  confirmed commit or RocksDB rollback increments its terminal counter and
  invokes the best-effort recovery-record helper.
  `rollbackTransactionOutcome()` distinguishes `NotFound`, `AlreadyCompleted`,
  `CompetingDecision`, and
  `CleanupFailedOrUnknown`; the bool `rollbackTransaction()` is true only for
  confirmed rollback. `Transaction::commit()` and `rollbackOutcome()` delegate
  to the manager while it is alive. Manager destruction rejects later handle
  finalization and attempts to roll back active sessions; cleanup failure is
  not proof of rollback.
- The direct value-returning `TransactionManager::begin()` path is not stored
  in the manager session map and still finalizes directly. It therefore does
  not share session counters or recovery-record publication; this path remains
  outside the verified single-owner contract. The added outcome fields change
  public structure layout and require dependent binaries to rebuild.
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
- `Transaction::getEntityVersion()`, `optimisticPut()`, and `optimisticErase()`
  use an OCC version marker. A missing marker reads as version zero;
  unreadable, malformed, and stored-zero markers fail closed rather than
  becoming version zero. Optimistic mutations lock the marker before checking
  it and reject version-counter overflow before staging writes.
  They still do **not** protect against ordinary or bulk entity writes, or
  gRPC document writers using separate `__ver/` counters. Optimistic erase
  removes its marker, so deletion and recreation can reuse a version. Do not
  use this API as a writer-independent create-if-absent or lost-update guard.
  A failed optimistic mutation can have staged writes; roll back the
  transaction rather than committing it after an error. Deterministic
  injection coverage for an active storage-read failure remains open.
- `Saga` registers compensating callbacks and exposes `compensate()` / `compensateWithRetry()`; retry count defaults to three.
- `DistributedTransactionManager` uses participant callbacks (`onPrepare`, `onCommit`, `onAbort`) and the declared distributed-state enum. Remote participants require a non-empty endpoint and explicit Phase-1 PREPARE and Phase-2 decision transports before `beginDistributed()` admits the transaction; missing values fail with `std::invalid_argument`. A transaction admitted through the static RPC hooks retains those hook snapshots until the decision is completed, so clearing a hook affects only later admissions.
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

Use the closest focused suite: `tests/transaction/test_adaptive_deadlock_prevention.cpp`, `test_saga_orchestration_hardening.cpp`, and `test_transaction_distributed_2pc.cpp`. Targets are registered by `tests/transaction/CMakeLists.txt`.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source and workflow guidance.
