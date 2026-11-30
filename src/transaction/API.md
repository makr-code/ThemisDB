---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-11-28"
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
  use a separate OCC version marker. They do **not** provide conflict protection
  against ordinary entity writes or other writers that do not update that
  marker. Missing, malformed, and unsuccessfully read markers can be treated
  as version zero, and deleting and recreating an entity can reuse a version.
  Do not use this API as a writer-independent create-if-absent or lost-update
  guard. A failed optimistic mutation can have staged writes; roll back the
  transaction rather than committing it after an error.
- `Saga` registers compensating callbacks and exposes `compensate()` / `compensateWithRetry()`; retry count defaults to three.
- `DistributedTransactionManager` uses participant callbacks (`onPrepare`, `onCommit`, `onAbort`) and the declared distributed-state enum. Remote participants require a non-empty endpoint and explicit Phase-1 PREPARE and Phase-2 decision transports before `beginDistributed()` admits the transaction; missing values fail with `std::invalid_argument`. A transaction admitted through the static RPC hooks retains those hook snapshots until the decision is completed, so clearing a hook affects only later admissions.
- A prepare vote can fail; commit/abort operations are not interchangeable.

## Caller obligations and failure cases

- Check lock status before proceeding with protected work; handle timeout and denial separately.
- Treat negative/non-positive transaction timeouts according to `Transaction::setTimeout()` (normalized to no timeout in the header).
- Compensation callbacks may fail; do not claim that a saga is fully compensated without checking its state/metrics.
- Use only the states declared in the specific distributed interface. This enum does not declare `IN_DOUBT`; recovery APIs have their own contract.

## Validation references

Use the closest focused suite: `tests/transaction/test_adaptive_deadlock_prevention.cpp`, `test_saga_orchestration_hardening.cpp`, and `test_transaction_distributed_2pc.cpp`. Targets are registered by `tests/transaction/CMakeLists.txt`.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source and workflow guidance.
