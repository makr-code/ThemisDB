---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-22"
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
Canonical references: `include/transaction/transaction_manager.h`, `include/transaction/crash_recovery_manager.h`, `include/transaction/lock_manager.h`, `include/transaction/saga.h`, `include/transaction/distributed_transaction_manager.h`, `include/storage/rocksdb_wrapper.h`, `src/transaction/transaction_manager.cpp`, `src/transaction/crash_recovery_manager.cpp`, `src/storage/rocksdb_wrapper.cpp`, `src/main_server.cpp`, `src/sharding/entity_wal_outbox.cpp`, `tests/test_savepoints.cpp`, `tests/transaction/test_transaction_occ.cpp`, `tests/transaction/test_transaction_finalization.cpp`, `tests/wal/test_entity_wal_outbox.cpp`, `tests/server/test_api_integration.cpp`, `src/server/transaction_api_handler.cpp`
Related issues: #7093, #7167

# Transaction API contract

## Public surfaces

- `TransactionManager` coordinates local transaction lifecycle and exposes transaction state/timeout behavior.
- Session transactions created by `beginTransaction()` are manager-owned.
  Their terminal calls serialize with transaction operations; only a winning
  confirmed commit or RocksDB rollback may finalize the manager session.
  When the optional `CrashRecoveryManager` is enabled, terminal counters and
  session retirement wait until its COMMIT/ABORT record is confirmed published.
  `logCommitResult()` and `logAbortResult()` classify publication as
  `Published`, `RetryableFailure`, or `UncertainFailure`: only a WAL file-open
  failure before output is retryable; failures after output begins, during
  flush/close, or during optional sync are uncertain. A conflicting previously
  published terminal decision is also rejected as non-retryable
  `UncertainFailure`. The existing bool
  `logCommit()` / `logAbort()` APIs remain compatibility wrappers and return
  true only for confirmed publication.
  A pre-write failure returns `RecoveryRecordPending` while preserving the
  winning terminal intent and confirmed RocksDB outcome. Retrying that same
  intent republishes only the recovery record; it does not repeat the RocksDB
  commit/rollback or SAGA compensation. The opposite terminal decision cannot
  win. An ambiguous publication returns `RecoveryRecordUnknown`, is not
  blindly retried, and likewise blocks terminal counters and session retirement.
  Recovery-record metrics count confirmed publications, not attempts. This is
  an in-memory retry contract only; it does not establish process-restart
  durability, replay, or exactly-once publication across restart.
  `rollbackTransactionOutcome()` distinguishes `NotFound`, `AlreadyCompleted`,
  `CompetingDecision`, `CleanupFailedOrUnknown`, `CommitOutcomeUnknown`,
  `RecoveryRecordPending`, and `RecoveryRecordUnknown`; the bool
  `rollbackTransaction()` is true only for a confirmed rollback.
  `Transaction::commit()` and `rollbackOutcome()` delegate to the manager while
  it is alive. Manager destruction stops new calls, attempts rollback for
  every outstanding active session, and publishes the corresponding ABORT
  recovery record when storage cleanup is confirmed. A transaction whose
  rollback or record publication remains unresolved is detached from storage,
  logged, and cannot be finalized later through the destroyed manager.
  If RocksDB cleanup is unconfirmed during normal operation, the manager retains
  the session with its rollback decision fixed; a later rollback request retries
  storage cleanup without repeating SAGA compensation or publishing counters /
  recovery records. An indeterminate RocksDB commit outcome is tracked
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
- Transaction-owned entity and supported graph mutations require transaction
  CDC capture. A manager configured with `setCDCOutboxEnabled(false)` rejects
  those mutations before staging rather than committing a primary mutation with
  no CDC intent. The commit fence additionally requires exactly one pending CDC
  record for each committed entity/graph mutation; absent deletes are no-op
  mutations and do not acquire coverage. This policy is snapshotted per
  transaction and cannot change while managed sessions are active.
- Hosts that compose the production entity relay configure
  `TransactionManager::setEntityWALOutboxRequired(true)` even when no remote
  coordinator or replica is configured. The policy is snapshotted by new
  managed and direct manager-created transactions and cannot change while a
  session is active. Every successful entity mutation must have exactly one
  uncovered outbox match by operation type, collection, primary key, canonical
  OCC version and entity body. Duplicate, missing or mismatched coverage fails
  with an explicit error and rolls back before RocksDB commit. Savepoint
  rollback restores counts and exact mutation/coverage state; direct transaction
  moves preserve the immutable policy and current coverage state. This is a
  fail-closed bypass fence, not an automatic producer for consumers that do
  not stage an outbox record.
- Replication-enabled entity HTTP writes, including `ONE`, call
  `Transaction::stageEntityWALOutbox()` before commit. That public contract
  validates one versioned `entity-v1` operation, reads the matching OCC
  marker from the same active RocksDB transaction, injects its canonical
  unsigned `entity_version`, locks and advances the reserved internal
  sequence, and stages the pending record under
  `__themis_internal/entity_wal_outbox/` in the same RocksDB transaction.
  PUT versions are positive. DELETE carries the positive tombstone version for
  an existing marker, or zero when neither entity nor marker exists. The
  receiver requires this field exactly; missing or signed versions are
  rejected rather than inferred. `ONE` is satisfied by the synchronous local
  relay publication; it does not require or imply a remote replica.
  Sequence reservation is not a separate commit, so rollback cannot leave an
  orphan operation ID. This method does not publish external WAL; the server
  relay owns that post-commit step and reconciles stable operation IDs.
  Production entity PUT/DELETE and executable batch operations include
  `batch_id`, zero-based `batch_index` and `batch_size` in the payload. The
  batch ID is the owning primary transaction ID. Partial identity is rejected
  by staging, while records without identity remain readable for bounded
  pre-contract compatibility. The shipper sends a complete identified group in
  one request; a group larger than the configured entry/byte bound is not
  split or acknowledged. On the receiver, a complete `entity-v1` group commits
  all data, secondary-index, canonical OCC marker, identity-marker and cursor
  changes in one synchronous-WAL RocksDB transaction. A DELETE carrying
  version zero removes the OCC marker; positive versions are stored in the
  same little-endian eight-byte encoding used by `TransactionManager`.
  Mixed/raw ingress retains its existing exact per-entry path and is unaffected.
  The relay's `publishThrough()` contract drains successive bounded scans, so
  a configured 10,000-record scan limit is per scan, not a cumulative
  publication ceiling. Production HTTP PUT and batch producers preflight the
  exact logical transport entry count and serialized byte total before the
  primary transaction is opened when a replication coordinator is present.
- Entity put and erase check the relational preimage for structural parsing errors
  before staging; a precheck failure preserves earlier writes. The index update
  checks again, so a later failure aborts the transaction. This is not a
  checksum or an integrity guarantee against concurrent external writers.
- `Transaction::putNode()`, `addEdge()`, `deleteNode()` and `deleteEdge()`
  stage through a private `GraphIndexManager` capability. The capability
  lazily owns the wrapper graph mutex through commit/rollback, and graph
  staging uses graph-private transaction methods; generic transaction or batch
  graph-key writes remain rejected. Loaded topology is invalidated before
  transaction commit and is never speculatively published. Canonical mode
  additionally requires one exact `stageGraphWALOutbox()` match per successful
  graph mutation and stages the CDC record in the same transaction. `DELETE`
  graph coverage is identity-only; node deletion is intentionally limited to
  orphan nodes without indexed incident edges. Ordinary direct RocksDB
  put/delete and batch commit, PropertyGraph, graph auto-buffer, ingestion and
  vector/geo direct mutation paths remain fail-closed.
- Each transaction captures the `idxddl:generation` fence when constructed.
  Entity PUT checks that fence before staging, entity erase checks it again
  before erase staging, and commit rechecks the current generation immediately
  before persistence. A changed or malformed fence causes confirmed rollback
  when cleanup succeeds; a cleanup failure remains an indeterminate outcome.
- Entity transaction methods reject empty table or primary-key components and
  any tenant, table or primary-key component containing `:` before accessing
  storage. Empty batches remain no-ops. The existing optional-returning
  read/version methods return `nullopt` on invalid components. Existing data
  using such components requires an explicit migration before it can be
  accessed through these methods.
- `Transaction::readEntityJsonChecked()` returns an empty optional only for an
  absent entity. Invalid keys, an inactive transaction, storage read failures,
  and malformed entity content are errors. It uses the transaction's tenant
  namespace and serializes with finalization, but does not authorize the
  caller, impose a byte limit, or establish a skill data provider. The existing
  `readEntityJson()` contract is unchanged.
- `Transaction::scanPrefix()` enumerates the transaction-visible prefix view.
  Snapshot levels use the transaction's RocksDB snapshot and manager-staged
  entity writes are merged after removing superseded committed values.
  SERIALIZABLE scans acquire the full prefix range through
  `trackPredicateRead()` before iteration and fail closed if predicate-lock
  capacity cannot be admitted. The callback must not retain returned
  `string_view` values. This is a storage/query provider primitive, not an
  authorization or result-limit policy; callers enforce those boundaries.
  Predicate ranges are conflict checks, not complete serializable snapshot
  isolation: the current manager can admit a delayed write after an earlier
  predicate transaction commits. Consumers requiring a bounded fail-closed
  outcome must add admission policy; the PostgreSQL compatibility executor does
  so by admitting only one explicit SERIALIZABLE transaction.
- `CrashRecoveryManager::logBegin()` and `logOperation()` return checked bool
  status; `logCommit()` and `logAbort()` retain bool compatibility APIs and
  have result-returning counterparts with retryable-versus-uncertain
  classification. When `sync_on_write` is enabled, successful publication
  includes `FlushFileBuffers()` on Windows or `fsync()` on POSIX. Recovery
  abort/checkpoint publication and failed undo remain explicit failure states
  rather than success-shaped cleanup.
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
  `compensateWithRetry()` with `CompensationOutcome::Complete` or
  `RecoverableFailure`. `compensate()` runs callbacks once in reverse order,
  counts failures, and continues after every exception type.
  `compensateWithRetry()` defaults to three retries, clamps the range to zero
  through eight additional attempts, and caps exponential backoff. Destruction
  never executes callbacks. A transaction rollback with confirmed RocksDB
  cleanup but incomplete callbacks returns `RolledBackCompensationPending`;
  a later explicit rollback retries only the incomplete SAGA work and preserves
  the single storage decision, counter, and ABORT publication.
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
- `DistributedTransactionManager` uses participant callbacks (`onPrepare`, `onCommit(txn_id, commit_timestamp_ns)`, `onAbort`) and the declared distributed-state enum. Remote participants require a non-empty endpoint and explicit Phase-1 PREPARE and Phase-2 decision transports before `beginDistributed()` admits the transaction; missing values fail with `std::invalid_argument`. A positive authoritative `commit_timestamp_provider` value is allocated once, persisted in the COMMIT decision WAL record, and passed unchanged to every local and remote Phase-2 callback and after restart. Missing, non-positive or throwing providers fail COMMIT closed before participant notification; because no COMMIT append began, a caller may still select durable ABORT. Once a configured-WAL COMMIT append starts, append/flush failure is ambiguous: Phase 2, ABORT, and timestamp replacement are blocked until complete WAL recovery. Restart may then select ABORT only if the complete replay proves no COMMIT was retained, or replay COMMIT with the retained exact timestamp. ABORT callbacks carry no COMMIT timestamp. A transaction admitted through the static RPC hooks retains those hook snapshots until the decision is completed, so clearing a hook affects only later admissions. No production `DistributedTransactionManager` construction currently supplies `commit_timestamp_provider`; deployments must wire an authoritative allocator before claiming positive DTM COMMIT E2E coverage.
- A failed external-WAL or acknowledgement step after the primary entity
  transaction committed is not a transaction rollback. The HTTP POST/PUT,
  DELETE and batch contracts return
  `outcome:"locally_committed_indeterminate"` with
  `primary_committed:true` and `retry_safe:false`; callers must reconcile
  idempotently before retrying.
- `GrpcRpcPhase1Adapter` is currently fail-closed and never reports a YES vote.
  `ThemisCoreService::BeginTransaction` opens a fresh participant-local
  transaction and does not consume the distributed coordinator identity or
  prepare supplied writes. `GrpcRpcPhase2Adapter` rejects both COMMIT and ABORT
  before opening a channel: COMMIT lacks authoritative timestamp transport,
  while ABORT cannot safely address a prepared transaction because the
  coordinator ID is not a participant-local transaction ID. These callbacks
  preserve the public signatures but are not a functional 2PC gRPC transport.
  The regular adapter test target verifies those callback rejection contracts;
  it is not network-transport or generated-core-proto evidence.
  For fail-closed compatibility with older clients, the core service rejects a
  `BeginTransactionRequest` containing any of the reserved options
  `2pc_prepare`, `2pc_txn_id`, or `2pc_coordinator` before calling the local
  `TransactionManager`. The response has `success=false` and application error
  code 400, and no local transaction is allocated. Other options remain
  forward-compatible and an ordinary local begin is unchanged. This is
  intentional: accepting those names while ignoring their distributed
  semantics could misrepresent an ordinary local begin as participant PREPARE.
  Upgrading only clients or only servers does not make old-client/old-server
  pairs safe. Fence those pairs during rollout and do not infer PREPARE from
  historical Begin responses; unresolved transactions require recovery using
  an actually supported participant protocol.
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

Verification on 2026-12-06: the registered
`TransactionFinalizationFocusedTests` CTest passed, including record-open
failure classification and same-intent record-only retry for commit and
rollback. The registered `test_api_integration_server_FocusedTests` CTest also
passed after adding
`RollbackRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress`; its live TCP/HTTP
case observes HTTP 500 while the ABORT record is pending, then HTTP 200 after
restoring the log and retrying the same rollback, with absent data and exactly
one ABORT publication. This is in-process HTTP ingress evidence, not a process
crash/restart test. The earlier WAL-fault ingress case verifies an indeterminate
commit followed by unconfirmed cleanup, including retained manager state and no
abort counter or record. Ambiguous recovery-record write/flush/close/sync
failure, confirmed cleanup after an indeterminate commit
(`CommitOutcomeUnknown`), and deterministic RocksDB `Rollback()` failure
remain unverified.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source and workflow guidance.
