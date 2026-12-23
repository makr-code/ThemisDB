---
Author: "ThemisDB Contributors"
Created: "2026-10-29"
Last Updated: "2026-12-19"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Transaction Module Contract

Datum: 2026-10-29
**Status:** Active  
**Module:** transaction (Coordinator, 2PC/3PC/SAGA patterns)  
**Primary:** include/transaction/transaction_manager.h, include/transaction/crash_recovery_manager.h, src/transaction/transaction_manager.cpp, src/transaction/crash_recovery_manager.cpp, src/transaction/ROADMAP.md
**SAGA sources:** include/transaction/saga.h, include/transaction/saga_orchestrator.h, include/transaction/distributed_saga.h, src/transaction/saga.cpp, src/transaction/saga_orchestrator.cpp, src/transaction/distributed_saga.cpp, tests/test_distributed_saga.cpp, tests/transaction/test_saga_orchestration_hardening.cpp

## Public API Surface

The local session API `TransactionManager::beginTransaction()` owns the
registered lifecycle. Transaction methods guarded by its operation mutex and
terminal decisions are serialized; the mutable reference returned by
`Transaction::getSaga()` is not guarded and must not be accessed concurrently
with transaction operations or finalization. A successful manager rollback
means RocksDB confirmed `Rollback()` and, when the optional recovery helper is
enabled, the ABORT record was also confirmed published.
`Transaction::readEntityJsonChecked()` uses the transaction's tenant namespace
and distinguishes missing data from invalid input, inactive transactions,
storage failures and malformed content. It does not enforce caller authorization
or a result-byte limit; the existing `readEntityJson()` behavior is unchanged.
`rollbackTransactionOutcome()` distinguishes an unknown ID, already-completed
session, competing decision, unconfirmed cleanup, unknown commit outcome,
pending recovery-record publication and ambiguous recovery-record publication,
while the compatibility bool API is true only for a fully confirmed rollback.
Handle `commit()` and `rollbackOutcome()` delegate through a lifetime token
while the manager is alive. Manager destruction rejects later handle terminal calls and
attempts rollback of still-active registered sessions. The winning confirmed
terminal decision increments its counter and completes the session only after
the optional `CrashRecoveryManager` confirms publication of its terminal
record. `logCommitResult()` / `logAbortResult()` classify publication as
`Published`, `RetryableFailure` only when the WAL file could not be opened
before output, or `UncertainFailure` after output starts or a later write,
flush, close, or optional-sync step fails. Existing bool
`logCommit()` / `logAbort()` methods remain available and return true only for
confirmed publication. A pre-output failure reports `RecoveryRecordPending`
and retains the winning intent plus confirmed RocksDB outcome; a retry of the
same intent republishes only the record, without repeating RocksDB
finalization or SAGA compensation. The opposite terminal decision cannot win.
An ambiguous publication reports `RecoveryRecordUnknown` and is not blindly
retried. Terminal counters, helper metrics, and session retirement wait for
confirmed publication. This is an in-memory retry contract only; it does not
establish process-restart durability, replay, or exactly-once publication
across restart.

The separate value-returning `TransactionManager::begin()` remains
unregistered and its direct finalization does not publish manager terminal
counters or recovery records. The new outcome/status fields change public
structure layout and dependent binaries must be rebuilt. The transaction
recovery helper is distinct from RocksDB's internal WAL and no process-restart
replay or durability guarantee is established.

When a production host has a healthy dedicated canonical entity shipper, it
must call `TransactionManager::setEntityWALOutboxRequired(true)` before any
session starts. The manager snapshots that decision into manager-created
transactions. A transaction with unequal successful entity mutation and
`stageEntityWALOutbox()` counts is rolled back before RocksDB commit and
returns a confirmed rollback outcome (or an explicit unknown-cleanup outcome).
Savepoint rollback restores the counts. The same manager supports bounded
`graph-v1` coverage: one exact graph object/type/ID/graph and canonical
stored document must match each admitted GraphIndex mutation, and canonical
commit rolls back incomplete coverage. Vector, geo and other unsupported
domains still have no transport semantics and do not acquire graph
authority from this fence.

| API | Namespace | Input Contract | Output Contract | Errors | Thread-Safety | Ownership/Lifetime | Notes |
|---|---|---|---|---|---|---|---|
| `begin()` | `themis::transaction::ITransactionCoordinator` | Isolation level (SERIALIZABLE/REPEATABLE_READ/READ_COMMITTED), timeout_ms | TransactionHandle (TxnID, snapshot, options) | TxnTimeoutError if too many pending | ✅ Thread-safe (handle is lightweight token) | Handle owned by caller; release via commit/rollback | P0; GATE-TXN-01 ≤10µs |
| `put()` | `themis::transaction::ITransaction` | Key (≤8KB), Value (≤128MB), flags (upsert/insert_only) | Status (OK, ConflictError, ValidationError) | WriteConflictError if write-skew detected, LockTimeout | ✅ Serialized (write-lock acquired) | Key/Value copied internally | P0; GATE-TXN-02 ≤20µs |
| `get()` | `themis::transaction::ITransaction` | Key (UTF-8, ≤8KB), ConsistencyLevel (default: isolation_level) | std::optional<Value> (read view depends on isolation level) | ReadError (if underlying storage fails), KeyNotFound OK | ✅ Read-only; no locking (snapshot view) | Value owned by return; stable for txn duration | P0; GATE-TXN-03 ≤15µs |
| `commit()` | `themis::transaction::ITransaction` | N/A | CommitResult (committed=true or false + conflict details) | AbortReason (write conflict, timeout, validation failed) | 🔒 Coordinator serializes commits (2PC) | N/A (transaction closed after) | P0; GATE-TXN-04 ≤50µs (2-phase) |
| `rollback()` | `themis::transaction::ITransaction` | N/A | void (all writes discarded; snapshot released) | RollbackError (rare; already aborted) | ✅ Safe to call multiple times (idempotent) | N/A (transaction invalidated) | P0; GATE-TXN-05 ≤5µs |
| `SAGAOrchestrator::execute()` | `themis::SAGAOrchestrator` | `SAGADefinition` with caller-owned forward/compensation callbacks | `SagaOrchestratorStatus`; final report remains in memory | Validation or action failure; compensation failure is reflected in per-step state, not durable recovery | Internal locks protect selected state; callbacks may run concurrently when DAG parallelism is enabled | Callback lifetime and thread-safety are caller responsibilities | Standalone API; no unified `ISagaOrchestrator` contract |
| `DistributedSagaCoordinator::execute()` / `executeDistributed()` | `themis::DistributedSagaCoordinator` | Local callback steps or remote-step values plus injected `RemoteStepExecutor` | `DistributedSagaReport` | Step/compensation failure, timeout, or validation error; ambiguous remote outcome is not reconciled | Parallel waves use asynchronous tasks; no configured worker cap | Executor and callback lifetime are caller responsibilities | No built-in network transport |
| `savepoint()` | `themis::transaction::ITransaction` | SavepointName (string, unique per txn) | SavepointHandle | SavepointError (duplicate name) | ✅ Safe; nested savepoints allowed | Handle valid until rollback to or txn end | Internal; for complex txns |
| `rollbackToSavepoint()` | `themis::transaction::ITransaction` | SavepointHandle | void (undoes all writes after savepoint) | SavepointNotFoundError | ✅ Thread-safe | N/A (mutation only) | Internal; partial rollback |
| `isolationLevel()` | `themis::transaction::ITransaction` | N/A | IsolationLevel (SERIALIZABLE / REPEATABLE_READ / READ_COMMITTED) | None | ✅ Lock-free (immutable) | Enum value-owned | Utility; P2 |

## Transaction Isolation Levels

| Level | Dirty Read | Non-Repeatable Read | Phantom | Conflict Detection | Cost |
|---|---|---|---|---|---|
| **SERIALIZABLE** | No | No | No | Predicate locks (2PC) | High; GATE-TXN-04 ≤50µs |
| **REPEATABLE_READ** | No | No | Yes (possible) | Version visibility (MVCC) | Medium; ≤40µs |
| **READ_COMMITTED** | No | Yes | Yes | Read lock (short-lived) | Low; ≤20µs |

## 2PC (Two-Phase Commit) Protocol

| Phase | Behavior | Timeout | Test |
|---|---|---|---|
| **Prepare** | Coordinator locks all involved keys; participants vote ready/abort | 30s | test_txn_2pc_prepare.cpp |
| **Commit** | Coordinator broadcasts commit; all participants write + ack | 30s | test_txn_2pc_commit.cpp |
| Recovery | Replay immutable durable decision; without a decision only coordinator recovery may select durable ABORT; participants never timeout-abort after YES | Blocking until decision reachable | See sharding crash/recovery tests below |

The generic core-gRPC callbacks do not implement this participant protocol:
PREPARE votes ABORT and COMMIT/ABORT throw without sending an RPC. Ordinary
`BeginTransaction` does not prepare distributed writes, and the coordinator
ID is not a participant-local transaction ID. See
[`src/transaction/API.md`](../../src/transaction/API.md).
To prevent older clients from interpreting an ignored metadata request as a
successful prepare, the core service rejects the reserved Begin options
`2pc_prepare`, `2pc_txn_id`, and `2pc_coordinator` with `success=false`, error
code 400, before opening a local transaction. Ordinary Begin requests and
unrelated options remain valid. The rejection is a deliberate availability
tradeoff in favor of not creating false participant state.

### Durable DTM Recovery

`DistributedTransactionManager` persists stable participant node IDs in its
BEGIN, PREPARE, decision, and completion WAL records. It deliberately omits
transport endpoints, callback pointers, and affected keys. After restart,
`recovery_endpoint_resolver` maps each persisted node ID to its current
endpoint; if resolution or Phase-2 delivery fails, the transaction remains
in-doubt. A durable COMMIT is replayed as COMMIT; a transaction without a
durable COMMIT decision is resolved with ABORT. Completion is recorded only
after all Phase-2 deliveries succeed and the completion record is flushed.

`GlobalTwoPhaseCommitRecoveryReport::ready_for_service` is false when a
coordinator is missing, a coordinator reporting/recovery call throws, or any
transaction remains unresolved. The pass continues after a coordinator call
throws; a failed pre-recovery snapshot prevents that coordinator's replay.
The `*_known` flags identify complete counts; aggregate counts with a false
flag are only sums of observed values, not totals. A failed recovery may have
partial effects and does not provide a resolved or after count. These new
report fields change the C++ struct layout; consumers must rebuild. The report
is not itself a service-readiness gate, and callers must serialize the pass
against coordinator lifecycle operations.
`GlobalTransactionManager` snapshot reports decision transitions as `UNKNOWN`
until the decision's WAL flush is confirmed or its record is reconstructed
from WAL. `decision_recorded=false` means unconfirmed, not proof of absence;
recovery without a decision remains unresolved. The new durable-decision
field changes the C++ record layout, so consumers must rebuild.
WAL managers bound the raw serving cache by configured entry and serialized-byte
limits (defaults: 10,000 entries, 64 MiB). Startup replay is separately capped
at 100,000 records and 256 MiB of value bytes, and one logical entry is capped
at 16 MiB by default. Exceeding these limits fails startup rather than accepting
a partial history. Cache eviction alone does not invalidate callback-built
transaction replay state, but explicit truncation, incomplete or non-contiguous
physical replay, or an ambiguous write does. Strict incomplete-tail rejection
is enabled for the global and distributed transaction managers and the sharding
2PC coordinators.
An in-process GlobalTransactionManager ABORT reserves the transaction before
WAL I/O. A concurrent lifecycle owner is rejected, and an unconfirmed ABORT
blocks COMMIT while remaining UNKNOWN in the recovery report. An ABORT retry
retains whether the live transaction could have sent PREPARE; after restart,
recovery conservatively re-drives durable incomplete decisions. Participant
objects must outlive lifecycle and recovery calls that may use them, including
calls concurrent with unregister. These record additions also require a rebuild.
Global WAL replay rejects conflicting final decisions, inconsistent repeated
COMMIT timestamps, and completion records without a matching earlier
decision before delivering phase two. Decision and phase fields must match
the record type; malformed or contradictory fields fail replay. BEGIN requires
a non-empty region list of strings; COMMIT and ABORT require a preceding BEGIN,
and all transaction
records require a non-empty identifier. Duplicate BEGIN records for the same
ID are rejected. Historical conflicting or incomplete WALs require
operator-controlled reconciliation; callers must block readiness when replay
throws.
The replay limits cap accepted WAL input; they do not establish a fixed heap
budget for callback-maintained maps, whose overhead also depends on distinct
transaction and participant identifiers. Loss of the entire WAL directory or
transaction-aware retention remains outside this detection contract.
The HTTP
`/dtxn/*` runtime persists its `DistributedTransactionCoordinator` WAL below the
configured storage WAL directory (or database directory), replays it before
server construction completes, and propagates WAL/replay errors to fail startup.
`/health/ready` also reports unavailable while the runtime coordinator retains
durable recovery blockers after failed replay/incomplete phase delivery, or its
recovery snapshot fails. Ordinary in-flight transactions do not block
readiness. The HTTP runtime refreshes its endpoint map from `ShardingManager`
at startup and on topology changes, resolving exact node addresses, decimal
node IDs, and `shard<node_id>`/`shard-<node_id>` aliases; it periodically
retries unresolved recovery from readiness checks. Missing or malformed
participant IDs/endpoints do not count as successful empty replay; retries are
scoped to known recovery blockers and do not presume-abort a live transaction's
BEGIN record.
The shard-side `TwoPhaseCommitParticipant` flushes both PREPARE votes and COMMIT
records before acknowledging them, restores prepared operations and locks during
WAL recovery, and fails closed on WAL replay errors. Its operation-application
callback must be idempotent by transaction ID to tolerate redelivery after a
crash between applying operations and persisting the participant COMMIT record.
The snapshot-isolation Percolator path is rejected unless a durable coordinator
decision log is configured.
This runtime integration does not make the global recovery report a universal
gate for other coordinator implementations. For the sharding named pair,
`TwoPhaseCommitCoordinator` now owns durable 2PC decisions and CrossShard
delegates its 2PC path; this does not merge DTM, participant or replication WAL
formats. A prepared participant never selects ABORT or releases locks on local
timeout: it remains in doubt until the coordinator supplies its decision.
See `src/sharding/API.md` and `src/sharding/RUNBOOK.md` for readiness, endpoint
resolution and old-log constraints. Full combined crash-matrix, production
transport, replica-process, platform/CI evidence and maintainer acceptance
remain open under DIS-06.

For quorum-backed sharding 2PC, the `createTwoPhaseCommitDecisionStore()`
factory on `RaftShardManager` creates a store for an initialized group and
restores the snapshot extension at the durable Raft journal's installed
boundary. It fails before returning when that snapshot or extension is absent
or mismatched. Set the shared store on
`CrossShardTransactionConfig::raft_decision_store` to install both authority
callbacks and retain the store lifetime. Direct writer/lookup callbacks remain
available only in the lower-level `TwoPhaseCommitCoordinator::Config`; the
CrossShard public callback fields are removed for v3.0.0. Applications using
those fields must create and inject the shared store instead. Store creation
and configuration remain explicit application steps, not automatic manager
startup behavior. Removing the fields changes the C++ struct layout and source
API; consumers must update source and rebuild against matching headers and
libraries. Without an injected store, CrossShard retains its local-WAL-only
behavior.
For compacting a decision group's Raft log, use
`RaftTwoPhaseCommitDecisionStore::createAndInstallSnapshot()` to persist the
named decision extension alongside complete application state and advance the
in-memory decision snapshot before returning. The caller still chooses a
committed boundary and initiates the snapshot; low-level capture/restore remains
available for custom assembly and startup flows.

## SAGA (Distributed Transactions)

`Saga`, `SAGAOrchestrator`, and `DistributedSagaCoordinator` are distinct
surfaces. The transaction-owned `Saga` stores caller-registered callbacks in
memory; it is not automatically bound to entity staging or either orchestrator.
`SAGAOrchestrator` accepts `SAGADefinition` callbacks, while
`DistributedSagaCoordinator::executeDistributed()` delegates remote steps to
an injected `RemoteStepExecutor`. Neither relationship is a built-in RPC or
transaction-enlistment contract.

The orchestrator's optional journal is not read during restart. Distributed
recovery scans coarse best-effort events and creates synthetic FAILED reports;
it does not restore step definitions or resume actions. `forceCompensate()` and
`forceComplete()` only modify report state. If consensus verification is
enabled without a configured verifier, the distributed coordinator currently
records a synthetic 1/1 quorum; that is not distributed consensus evidence.

Both implementations use `std::async` and `wait_for` for timeouts. Future
destruction may wait for a non-cooperative callback, so timeout does not imply
cancellation or bounded return. Each ready step can create a separate async
task. See the [transaction roadmap](../../src/transaction/ROADMAP.md) for
durable recovery, unknown outcomes, explicit consensus, and bounded execution
acceptance criteria.

## Concurrency & Lock Management

| Scenario | Behavior | Test |
|---|---|---|
| Write conflict (key updated by another txn) | SERIALIZABLE: abort; READ_COMMITTED: wait or fail | test_txn_write_conflict.cpp |
| Deadlock between 2 txns | Deadlock detector kills one (younger preferred) + rollback | test_txn_deadlock_detection.cpp |
| Long-running txn + compaction | Txn holds snapshot; compaction waits; no data loss | test_txn_snapshot_compaction.cpp |

## Invariants & ACID Guarantees

| Guarantee | Enforcement | Notes |
|---|---|---|
| **Atomicity** | Commit writes all-or-nothing to storage | Via WAL + write batching |
| **Consistency** | Isolation + validation rules prevent inconsistent state | Schema + foreign key checks (if enabled) |
| **Isolation** | MVCC + locking per isolation level | See table above |
| **Durability** | Ordinary commits use the effective `RocksDBWrapper` policy; synchronous transactions request and expose confirmation of per-commit WAL sync | `force_sync_on_write` or `beginDurableTransaction`; async WAL commits do not claim power-loss durability |

### Authorization commit fence

`Transaction::commitWithFence` and `TransactionManager::commitTransactionWithFence`
take a synchronous callback returning an optional RAII lease, including a
move-only tuple of leases. Under the transaction operation mutex, a new terminal
attempt acquires the lease and holds it through storage finalization. Empty
results and acquisition exceptions reject and attempt rollback; only confirmed
cleanup is reported as rolled back. Managed handles use the manager's recovery
publication and counters; direct handles do not. Callbacks and lease destructors
must not reenter the transaction or manager. Callers must respect the global
lock order (operation mutex before policy, credential, tenant leases); acquisition
has no built-in deadline.

An acquisition exception is logged without exception details and reported as
an acquisition failure, including when ABORT publication is pending or unknown.
An already-decided commit skips acquisition and never repeats RocksDB commit.
A fenced retry reports an error with outcome `Committed` after confirmed storage
commit, including after successful recovery publication: this invocation did not
acquire a lease, whether the winning commit was fenced or unfenced. This does
not reclassify the committed storage decision as a rollback. RecoveryRecordPending
retries only the winning record; RecoveryRecordUnknown is not blindly
republished. For a rejected commit whose ABORT publication or cleanup remains
pending, retry the rollback operation. A rollback competitor cannot overturn a
confirmed commit; rejection cannot relabel that commit.

Entity encryption, Geo, CDC, replication and RAID behavior also require
integration; the partial service does not establish parity for those paths.
Do not treat earlier snapshot tests as validation of this target. MCP network
mutations and REST approval remain disabled.

## Error Categories

| Error | When | Recovery |
|---|---|---|
| WriteConflictError | Serializable txn finds write conflict during commit | Rollback + retry; exponential backoff recommended |
| DeadlockError | Circular lock dependency detected | Kill younger txn; retry with backoff |
| ValidationError | Schema/constraint violation | Fix data; retry |
| TimeoutError | Txn exceeds timeout_ms or 2PC phase exceeds 30s | Increase timeout or split txn |
| SavepointNotFoundError | Invalid savepoint handle | Check handle validity; use rollback instead |

## Performance Commitments (Release Gates)

| Gate | Latency | Isolation | Concurrency | Test |
|---|---|---|---|---|
| GATE-TXN-01 | begin() ≤10 µs | Any | 100 concurrent | bench_txn_release_gates.cpp |
| GATE-TXN-02 | put() ≤20 µs | SERIALIZABLE | 1 writer | bench_txn_write_gates.cpp |
| GATE-TXN-03 | get() ≤15 µs | SERIALIZABLE | 100 readers | bench_txn_read_gates.cpp |
| GATE-TXN-04 | commit() ≤50 µs | SERIALIZABLE (2PC) | Local commit | bench_txn_commit_gates.cpp |
| GATE-TXN-05 | rollback() ≤5 µs | Any | Any | (part of commit benchmark) |

## API Stability

| Item | Status | Notes |
|---|---|---|
| ITransactionCoordinator interface | Public v1.x | Frozen (breaking change = major version) |
| Isolation levels | Public v1.x | Stable; new levels require major bump |
| 2PC protocol | Internal | May evolve; external API unchanged |
| SAGA interfaces | Standalone APIs | No unified `ISagaOrchestrator` contract or production host wiring is established |
| SavepointHandle | Internal | Implementation detail |

---

**Zuletzt geprueft (Transaction contracts):** 2026-08-03
