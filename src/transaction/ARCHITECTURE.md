---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1; SOT domain: module-behavior. Canonical references: `include/transaction/transaction_manager.h`, `include/transaction/crash_recovery_manager.h`, `include/transaction/distributed_transaction_manager.h`, `include/transaction/lock_manager.h`, `include/transaction/saga.h`, `include/transaction/saga_orchestrator.h`, `include/transaction/distributed_saga.h`, `include/transaction/saga_plugin_bridge.h`, `include/plugins/saga_audit_provider.h`, `include/storage/history_manager.h`, `include/storage/rocksdb_wrapper.h`, `src/transaction/transaction_manager.cpp`, `src/transaction/crash_recovery_manager.cpp`, `src/transaction/distributed_transaction_manager.cpp`, `src/transaction/saga.cpp`, `src/transaction/saga_orchestrator.cpp`, `src/transaction/distributed_saga.cpp`, `src/transaction/saga_plugin_bridge.cpp`, `src/storage/history_manager.cpp`, `src/storage/rocksdb_wrapper.cpp`, `src/main_server.cpp`, `src/sharding/entity_wal_outbox.cpp`, `src/server/http_server.cpp`, `src/server/transaction_api_handler.cpp`, `tests/test_time_travel_queries.cpp`, `tests/test_savepoints.cpp`, `tests/test_mvcc_history.cpp`, `tests/test_distributed_saga.cpp`, `tests/transaction/test_saga_orchestration_hardening.cpp`, `tests/transaction/test_transaction_finalization.cpp`, `tests/wal/test_entity_wal_outbox.cpp`, `tests/server/test_saga_audit_http.cpp`, and `tests/server/test_api_integration.cpp`. Related issue: #7390.

> **Architecture note:** Verify classes/types/namespaces against current source. Mark unresolved implementation-level claims with `TODO` rather than inferring them.

# Transaction Module - Architecture Guide

**Version:** 1.2
**Last Updated:** 2026-12-20
**Module Path:** `src/transaction/`

## Kontext

The transaction module provides ACID-oriented lifecycle handling, isolation semantics, distributed coordination, SAGA orchestration, and operational helpers for batching/auditing.

## Schnittstellen

**Current:** [`TransactionManager`](../../include/transaction/transaction_manager.h)
provides begin/commit/rollback and entity operations to consumers including
the gRPC service, single-entity HTTP PUT/DELETE in
[`EntityApiHandler`](../server/entity_api_handler.cpp), and the registered
HTTP lifecycle routes in [`TransactionApiHandler`](../server/transaction_api_handler.cpp).
`HttpServer` constructs that handler with its shared manager and dispatches
`/transaction/begin`, `/transaction/commit`, and `/transaction/rollback` to it.
The begin route can stage optional initial put/delete operations in the same
manager session before returning its ID; staging failures attempt rollback and
include the rollback outcome. Commit failures still collapse to HTTP 500 while
rollback maps typed outcomes, as tracked by the [server roadmap](../server/ROADMAP.md).
The manager consumes borrowed storage and index collaborators that share the
same RocksDB instance. The database and collaborators must remain valid for the
transaction's lifetime. The single-entity HTTP handler checks its configured
single-tenant boundary, then calls the no-tenant `beginTransaction()` overload;
this does not add the manager's optional tenant key prefix. A local commit, a
staged operation failure and replica durability are separate outcomes, as
explained below.
[`tests/transaction`](../../tests/transaction/) contains test sources; their
presence does not establish an execution pass.

**Target:** Publish mutations through a domain-owned transaction and outcome
contract only after the [transaction roadmap](ROADMAP.md) and
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md)
establish failed-operation, CDC and authorization semantics.

The local session path is
`TransactionManager::beginTransaction -> Transaction` construction
`-> RocksDBWrapper::beginTransaction -> TransactionWrapper ->
rocksdb::Transaction`. The manager allocates a numeric session ID, stores a
shared handle in `active_transactions_` and returns the ID. The
`Transaction` wrapper and the `rocksdb::Transaction` are different ownership
layers: the ID identifies the manager session, while the storage wrapper owns
the native RocksDB transaction. `getTransaction(id)` returns a shared manager
handle; it does not create a new storage transaction.

Replication-enabled HTTP entity writes, including `WriteConcern::ONE`, invoke
`stageEntityWALOutbox()` on that same managed transaction. The method owns the
reserved sequence lock and stages a versioned pending record together with the
entity mutation; it does not reserve its ID through a second RocksDB commit.
External logical-WAL publication remains a distinct relay step only after the
local transaction commits. `ONE` waits for that synchronous local publication
and does not claim a replica acknowledgement. New entity-v1 records carry the session transaction
ID as `batch_id`, a zero-based operation index and the complete operation
count. This identity is transport metadata, not a second local transaction
authority: the shipper keeps the group intact, and the replica receiver chooses
one atomic RocksDB apply for the complete group while retaining sequential
handling for raw/mixed compatibility traffic.
`EntityWALOutboxRelay::publishThrough()` keeps scanning and publishing while
the requested operation is beyond the current bounded scan window. The
configured record and byte limits bound one materialization, not the cumulative
number of records the synchronous request may publish.

The MVCC path has one application-level logical WAL authority:
`sharding::WALManager` at the primary. The outbox is a set of reserved
publication-intent/state keys inside the same RocksDB transaction; it is not
a journal, is not replayed by a second consumer, and cannot independently
commit or order mutations. RocksDB's native transaction WAL remains its
physical storage durability mechanism, not a second Themis application WAL.
The replica receiver likewise does not append incoming entries to a local
`WALManager`; its sole apply authority is one RocksDB transaction containing
data, indexes, idempotency marker and source cursor.

Normal, bulk and optimistic entity mutations converge on
`stageEntityPut`/`stageEntityErase`, which stage the OCC marker, an
`entity:<table>:<pk>` record, history (when configured), secondary indexes and
write/conflict bookkeeping before reporting success. For entity PUT, the
transaction overload of `SecondaryIndexManager` also writes the separate
`rel:<table>:<pk>` record consumed by HTTP GET and QueryEngine, plus its index
entries, within the same RocksDB transaction. DELETE stages removal of both
entity representations and the index entries. A storage/history/index failure
at that stage calls the transaction-level rollback. The two primary records
have different consumers; direct, batch and raw-key transport writes are not
guaranteed to maintain both or advance the same OCC marker. In particular,
the HTTP multi-operation batch updates `rel:` and secondary indexes through
`WriteBatchWrapper` but does not update the transaction-owned `entity:` record
or `occ:ver:` marker. Interleaving that batch with transaction-version reads
can therefore expose stale state; this is tracked in the
[transaction roadmap](ROADMAP.md). Earlier non-entity operations are covered
only by the transaction's own rollback state.

History recording is an optional dependency, not an automatic consequence of
using `TransactionManager`: `history_mgr_` defaults to null and
`setHistoryManager()` stores a borrowed raw pointer. A source search found the
setter used by tests but not by production code. Without it, entity staging
skips `HistoryManager::recordPut/recordDel`; `readEntityAtTimestamp()` returns
no record and `listEntityVersions()` returns an empty list. The HTTP server's
separate `MVCCStore` uses a different key layout and is not a fallback or
bridge. Any production binding must define the manager lifetime and timestamp
authority used by snapshot-tag reads. This production-composition gap is
tracked in the [transaction roadmap](ROADMAP.md).
With the manager configured, `getAtTimestamp()`, `listVersions()`, and the
manager's time-travel reads use checked results. Successful absence remains
distinct from iterator, I/O, corruption, and incomplete-list errors.

Conflict diagnostics are also optional and borrowed: `conflict_mgr_` defaults
to null, and repository source uses `setConflictManager()` only in tests.
When present, a failed commit writes individual `ConflictRecord`s and then a
separate `ConflictSet`. Both store methods return errors instead of generated
IDs on persistence failure, and `Transaction::commit()` publishes a set ID only
when the set write succeeds. Production binding and partial-set availability
remain tracked in the [transaction roadmap](ROADMAP.md).

Named and unnamed savepoint methods operate on one ordered RocksDB stack.
Rollback restores the transaction write set and per-key conflict bookkeeping
when the storage rollback succeeds. It does not execute or discard SAGA
callbacks: they remain for transaction-level rollback, so external effects are
not reversed by savepoint rollback. Mixed-stack, failure, and callback
semantics are tracked in the [roadmap](ROADMAP.md).
The [roadmap](ROADMAP.md) owns stack, failure, bookkeeping and compensation
acceptance criteria, including the dedicated test registration gap.

For sessions created by `beginTransaction()`, manager-owned `Transaction`
handles serialize operations with terminal decisions. Handle-level `commit()`
and `rollbackOutcome()` delegate to the manager while its lifetime token is
active; manager destruction waits for delegated calls and attempts cleanup of
remaining sessions. Only a winning confirmed commit or RocksDB rollback
can finalize the manager session. When the optional helper is enabled, its
confirmed COMMIT/ABORT publication gates terminal counters and session
retirement. `CrashRecoveryManager` distinguishes a file-open failure before
output (`RetryableFailure`) from failures after output begins or during
flush/close/optional sync (`UncertainFailure`); a conflicting terminal record
is also rejected as non-retryable `UncertainFailure`. On a retryable failure, the
manager retains the winning intent and confirmed RocksDB outcome; retrying the
same intent republishes only the recovery record, without repeating storage
finalization or SAGA compensation. The opposite decision cannot win. An
uncertain publication is not blindly retried and leaves manager terminal
counters and session completion unpublished. The bool rollback API
remains source-compatible but is true only for confirmed cleanup and
publication when the helper is enabled. This in-memory retry path does not
establish restart durability or replay. HTTP aggregate operation errors use
manager finalization, and the standalone rollback route
maps unknown, completed, competing, and unconfirmed-cleanup outcomes
separately. An indeterminate commit remains distinct from cleanup: even a
confirmed RocksDB rollback cannot establish that the commit did not persist, so
the manager does not publish an abort or retire that session as rolled back.
Focused live HTTP tests verify confirmed rollback, unknown/repeated IDs,
aggregate rollback, a WAL-append fault whose cleanup remains unconfirmed, and a
recovery-log open failure after confirmed rollback. The latter returns HTTP 500
with `recovery_record_pending`; after restoring the log, retrying the same
rollback returns 200 and publishes exactly one ABORT record. This is in-process
TCP/HTTP evidence, not process-crash/restart evidence. The tests do not cover
the confirmed-cleanup-after-unknown-commit outcome or deterministic RocksDB
rollback-operation failure.

The value-returning `TransactionManager::begin()` path remains unregistered:
it does not publish manager terminal counters or recovery records and is not
covered by this session contract. Managed transactions cannot be moved out of
their registry; direct transactions can still be moved when storage/index
owners match. Commit/prepare failure cleanup, rollback-failure injection,
the complete live-HTTP outcome matrix, and general active-handle shutdown
evidence remain open in the [roadmap](ROADMAP.md).
The public mutable `getSaga()` reference remains outside the operation mutex;
callers must not access it concurrently with transaction operations or
finalization.

The transaction-owned `Saga` stores compensation callbacks as in-memory
`std::function` values; it is not a durable journal and is not automatically
connected to `SagaOrchestrator` or `DistributedSagaCoordinator`. Entity
staging does not register compensation steps itself, and the repository has
no production `getSaga()` call site; the accessor and operation helpers are
used by tests. This is distinct from durable workflow recovery.

The transaction-owned `Saga` is an in-memory, caller-registered rollback
capability, not a durable workflow journal. `Saga` and `Transaction`
destruction are side-effect free with respect to compensation callbacks.
Explicit rollback invokes compensation and returns `RolledBack` only after
RocksDB cleanup and all callbacks are complete; otherwise the recoverable
outcome is `RolledBackCompensationPending`. A later explicit rollback retries
only incomplete callbacks and does not repeat RocksDB finalization or ABORT
publication. `compensateWithRetry()` has a hard eight-retry cap and bounded
backoff. Callback exceptions are contained and `RecoverableFailure` remains
observable through `Saga::CompensationOutcome`. `SagaOperation` callbacks now
treat failed storage/index/graph/vector effects as compensation failures.
Manager destruction does not attempt transaction rollback or compensation; it
marks retained active handles as finished/lost. An indeterminate commit is
never compensated, including cleanup retries and direct transaction
move/destruction paths, until a separate reconciliation contract proves the
commit outcome. Close/reopen replay is not provided by this SAGA implementation.

### SAGA orchestration boundary

The local `Saga`, `SAGAOrchestrator`, and `DistributedSagaCoordinator` are
separate execution paths; none is automatically enlisted by
`TransactionManager`. `SAGAOrchestrator::execute()` accepts caller-owned
`std::function` actions, keeps reports in memory, and writes optional event
lines but has no journal reader or restart recovery. Its compensation metrics
count a failed SAGA as compensated even if one or more compensation callbacks
failed.

These APIs also use separate step and report types, status models, and journal
formats; no shared orchestration contract or production consumer is established.
This is an integration and separation-of-concerns gap, not a reason to add a
generic pass-through wrapper. Specify outcome, durability, and ownership
semantics before considering a shared abstraction.

`DistributedSagaCoordinator::executeDistributed()` maps remote step data to
callbacks supplied through `RemoteStepExecutor`; it does not implement a
network transport. Its optional journal is best-effort: write/open failures do
not fail execution, the journal has no writer mutex, and `recoverInProgressSAGAs()`
only creates synthetic FAILED reports for a last `STARTED` or `COMPENSATING`
event. It does not restore step definitions or resume forward actions or
compensations. `forceCompensate()` and `forceComplete()` only change an
in-memory report and append an event; they do not execute external actions.
When consensus verification is enabled without an injected verifier, the
implementation reports a synthetic local 1/1 quorum. None of these behaviors
establishes durable distributed recovery or replica consensus.

Both orchestrators use `std::async` with `wait_for` for step timeouts. The
future destructor can wait for an outstanding asynchronous action, so this is
not cancellation and does not guarantee a bounded return time. Parallel DAG
waves create one asynchronous task per ready step without a configured
concurrency cap. A timed-out side effect may therefore complete without a
recorded success and will not necessarily be included in compensation. These
are source-backed limits, not verified production incidents.

The source inventory found no runtime caller of either orchestrator outside
their implementation and the plugin bridge. The plugin and bridge establish
loadable components, not host startup, operation admission, or a production
consumer. Durable recovery, side-effect outcome, timeout, concurrency, and
host-wiring requirements are tracked in the [transaction roadmap](ROADMAP.md).
The server no longer contains a concrete SAGA audit HTTP handler. Its batch
listing, verification and flush routes consume only the external
`plugins::ISagaAuditProvider` boundary. `HttpServer` retains the `audit:read`
gate for reads/verification and `admin` for flush, but owns no logger,
execution adapter, producer, persisted format or lifecycle. No external provider
is provisioned in this repository, so the endpoints return 503 and do not
establish an active transaction-SAGA audit feed; see the
[server API contract](../server/API.md#saga-audit-batch-api) and
[server roadmap](../server/ROADMAP.md#in-progress).

`MergeEngine` consumes `DiffEngine` and `Changefeed`, and `BranchManager`
can call it. Its apply step appends changefeed events individually; it does
not update primary data or indexes. The branch manager uses creation
sequences and an ancestor heuristic rather than independently identified
branch histories. The [roadmap](ROADMAP.md) tracks atomic application,
lineage, configurable ancestor selection and complete-history requirements.
Successful source-level outcomes
must not be interpreted as proof of a persisted data merge.

`SnapshotManager` tags record a feed sequence and metadata, not a persistent
RocksDB snapshot. Its `restoreToTag` reports a metadata/audit outcome without
restoring database records. It is not the same operation as
`PITRManager::restoreToTag`; their contracts are tracked in the
[transaction](ROADMAP.md) and [storage](../storage/ROADMAP.md) roadmaps.

## 2. Design Principles

- Correctness first for state transitions (`begin -> prepare -> commit/abort`).
- Isolation-level behavior is explicit in transaction manager APIs.
- Distributed coordination paths are durability-aware and recovery-aware.
- Compensation-based orchestration is a target; current SAGA journal and recovery behavior does not establish replay safety.

## Komponenten

### 3.1 Key Components

| File | Role |
|---|---|
| `transaction_manager.cpp` | Transaction lifecycle and isolation behavior |
| `lock_manager.cpp` | Locking and contention/deadlock support |
| `distributed_transaction_manager.cpp` | Distributed prepare/commit/abort coordination |
| `saga.cpp` / `saga_orchestrator.cpp` | SAGA step and compensation orchestration |
| `distributed_saga.cpp` | Multi-node/distributed SAGA paths |
| `transaction_batcher.cpp` | Batching and throughput smoothing for commit units |
| `transaction_auditor.cpp` | Transaction audit recording/query surface |
| `deadlock_predictor.cpp` | Deadlock risk estimation helpers |

## Datenfluss

```mermaid
flowchart TD
    HTTP["HttpServer / TransactionApiHandler"] --> TM["TransactionManager"]
    ENTITY["EntityApiHandler"] --> TM
    WIRE["WireProtocolServer"] --> TM
    GRPC["ThemisDBGrpcService"] -. "optional existing transaction ID" .-> TM
    TM --> TX["Transaction"]
    TX --> ROCKS["RocksDB transaction"]
    TX --> INDEX["SecondaryIndexManager"]
    TX -. "when configured" .-> HISTORY["HistoryManager"]
    DIST["DistributedTransactionManager"] --> PARTICIPANTS["Participant callbacks / RPC"]
    SAGA["SagaOrchestrator"] --> STEPS["Steps and compensations"]
```

Kurzinterpretation: local manager sessions stage storage and index mutations
through one RocksDB transaction; history is optional. The distributed
coordinator and SAGA path have separate contracts and do not imply that every
transport call is enlisted in the same local transaction.

## Sequenz (kritischer Ablauf)

1. The HTTP handler creates a manager-owned session and returns its numeric ID.
   Optional initial PUT/DELETE operations are validated before begin and staged
   in that same session before the response reports it as active.
2. If a staged operation fails after begin, the handler attempts rollback and
   reports the typed rollback outcome; malformed initial input is rejected
   before a session is opened.
3. The caller submits commit or rollback using the session ID. Rollback maps
   typed outcomes to distinct HTTP statuses; commit failures still map to HTTP
   500 and lose the manager's failure distinction, tracked in the
   [server roadmap](../server/ROADMAP.md).
4. The host stops ingress and quiesces borrowed-provider users before closing
   RocksDB; see the [server shutdown contract](../server/ROADMAP.md#process-worker-and-storage-shutdown).

## 4. Integration Points

| Direction | Module | Interface |
|---|---|---|
| Uses | `src/storage/` | underlying storage and transactional persistence surfaces |
| Uses | `src/index/` | index update participation in transaction flows |
| Used by | `src/query/` | query-driven mutation transactions |
| Used by | `src/server/` | API-driven transaction endpoints |
| Used by | `src/sharding/` | distributed coordination and WAL-related integration |

## 5. Module Dependencies

### Direct Upstream Dependencies (this module uses)

| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| `storage` | `include/storage/rocksdb_wrapper.h`, `include/storage/history_manager.h` | RocksDB-backed operations and history integration; exact durability options are configured elsewhere |
| `index` | `include/index/` | TODO: verify which index mutations are enlisted atomically for each transaction operation |
| `sharding` | canonical entity outbox policy composed by `main_server` | The production relay enables the transaction mutation/outbox decision fence for local single-node and configured-shipping hosts. Remote coordinator readiness is a separate concern; canonical external-WAL publication remains owned by the outbox relay. |
| `plugins` | — | TODO: no transaction-manager plugin hook was established by the inspected manager header/source |
| `utils` | `include/utils/` | Utility helpers (error codes, logging) |

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `src/server/transaction_api_handler.cpp`, `src/server/themis_core_grpc_service.cpp` | HTTP transaction routes call the manager lifecycle. `ThemisCoreServiceImpl` contains lifecycle RPC handlers but is not constructed/registered by `main_server`; source and direct tests do not establish a live endpoint. |
| `query` | `include/transaction/transaction_manager.h` | Mutation transactions for DML statements |
| `sharding` | `include/transaction/recoverable_two_phase_coordinator.h`, `include/transaction/distributed_transaction_manager.h` | Cross-shard 2PC coordination and distributed transaction management (managed circular dep) |
| `storage` | `include/transaction/snapshot_manager.h` | Storage calls back to snapshot manager for MVCC snapshots |
| `analytics` | `include/transaction/snapshot_manager.h` | `diff_engine` uses snapshot reads for consistent analytical diff computation (`include/analytics/diff_engine.h:16`) |
| `api` | `include/transaction/transaction_manager.h`, `src/api/themisdb_grpc_service.cpp` | The registered `ThemisDBGrpcService` resolves optional existing transaction IDs but exposes no begin/commit/rollback RPCs; those sessions must be created/finalized by another API or host. |
| `network` | `include/transaction/transaction_manager.h` | Wire-protocol server drives transaction lifecycle (begin, commit, rollback) for native client connections (`src/network/wire_protocol_server.cpp:53,324,2216`) |

---

## 6. Integration Points (Detailed)

### Transaction → Storage
`Transaction::commit()` delegates to its underlying RocksDB transaction;
this alone does not establish atomicity across external-service effects.

`Transaction` uses the ordinary RocksDB `beginTransaction` path, which copies
configured write options; it does not use `beginDurableTransaction`.
`beginDurableTransaction` is the three-argument `TransactionWrapper`
constructor with `sync=true` and `disableWAL=false` for that transaction only.
The default ordinary path uses `force_sync_on_write` to set shared
`WriteOptions::sync` and `disable_wal_for_benchmark` to set `disableWAL`.
With the default `force_sync_on_write=false`, a successful local commit must
not be described as a power-loss-durable or replica-acknowledged commit.
Process-crash recovery depends on the configured RocksDB WAL; no in-module
transport retry loop is implemented.

When composed for canonical replication, the manager snapshots a startup-only
logical-WAL requirement into each transaction. Successful entity PUT/DELETE
side effects record operation type, collection, primary key, canonical OCC
version and body. `stageEntityWALOutbox()` consumes exactly one matching
mutation and increments the outbox count. Commit rejects missing, duplicate or
mismatched coverage and performs confirmed rollback before the RocksDB
commit. Savepoints restore counts and exact mutation/coverage state together
with storage bookkeeping, and direct transaction moves preserve the immutable
policy and current exact state. GraphIndex node/edge methods acquire the
manager-owned graph transaction capability, invalidate speculative topology,
and record exact object/type/ID/graph/canonical-document mutations; optional
`stageGraphWALOutbox()` coverage is checked by the same commit fence. The
transaction module does not publish network WAL itself. Vector, geo and the
PropertyGraph encoding remain unsupported and fail closed.
Ordinary direct RocksDB put/delete and write-batch commit entry points are
separately blocked by the storage canonical-mode fence.
The transaction snapshots `idxddl:generation` at construction. PUT and erase
staging both compare the current generation with that snapshot, and `commit()`
rechecks it after acquiring the terminal decision but before RocksDB
persistence. A changed or malformed generation rolls back the active
transaction when cleanup succeeds; it cannot be treated as a successful
mutation against stale index metadata.

After a confirmed entity transaction commit, external WAL publication and
replica acknowledgement are later outcome phases. Failures there must not be
rendered as rollback: the HTTP POST/PUT, DELETE and batch surfaces return a
locally committed, indeterminate result and require caller-side reconciliation
before retry.

The HTTP transaction handler calls the manager's begin/commit/rollback methods
and maps numeric IDs through its HTTP contract. `ThemisCoreServiceImpl` also
contains gRPC lifecycle handlers, but `main_server` registers only the WAL and
`ThemisDBGrpcService`; no production construction/registration of
`ThemisCoreServiceImpl` was found. `src/main.cpp` installs outbound
`GrpcRpcPhase1Adapter`/`GrpcRpcPhase2Adapter` callbacks, but its node-address
map is empty, so this composition does not establish a reachable remote
participant. Treat the core-service RPC methods and adapter tests as component
evidence, not a live transaction endpoint.

The separately registered document `ThemisDBGrpcService` accepts an optional
manager transaction ID and resolves an existing active handle, but its proto
has no lifecycle RPCs; the HTTP or embedding host must create and finalize that
session. The wire protocol also parses decimal manager IDs and delegates
terminal operations to the manager. These IDs are not distributed transaction
IDs and are not durable across process restart. The local manager does not
retry `Busy`, `TimedOut`, `TryAgain` or prepare/commit errors; it classifies
them in the returned status/conflict identity and leaves retry to the caller.

The `ThemisCoreServiceImpl` proto advertises transaction IDs on CRUD and batch
requests, but its handlers are not consistently enlisted in the manager
transaction: `Create` commits a separate `RocksDBWrapper` transaction after
only checking that the manager ID exists, while parse/lookup failure falls
back to a direct write; `Read`, `Update`, `Delete`, and batch handlers ignore
the ID. Older outbound phase-1 adapters sent `2pc_prepare` options to the
ordinary `BeginTransaction` handler. The service now fail-closes any of
the reserved keys `2pc_prepare`, `2pc_txn_id`, and `2pc_coordinator` before
opening a local manager transaction. Ordinary local Begin requests remain
supported. Do not treat historical successful begin responses from older
servers as proof that remote writes were staged or prepared; the transaction
roadmap tracks the required same-transaction and publication contract.

Isolation mapping is exact but narrower than SQL naming may imply:
`Snapshot`, `REPEATABLE_READ` and `SERIALIZABLE` all select a RocksDB snapshot;
the other local levels select RocksDB read-committed behavior. Serializable
predicate conflicts are an additional manager/`LockManager` check, not a
storage-wide claim that every read path is predicate-locked.
`Transaction::scanPrefix()` is the transaction-visible range primitive used by
the opt-in PostgreSQL compatibility SQL provider. It combines a snapshot-aware
RocksDB iterator with this manager transaction's staged relational values and
tracks the complete prefix as one predicate range for SERIALIZABLE. Every
admitted relational SELECT/FK scan therefore acquires a conservative range
lock; later entity/index writes check that range through the canonical
manager. This is not complete SSI: a delayed write in a newly overlapping
transaction can miss an earlier predicate transaction after that transaction
commits. The PostgreSQL compatibility executor compensates only for its own
bounded scope by rejecting a second explicit SERIALIZABLE admission. The
adapter is not ThemisDB's canonical language and does not replace AQL or
introduce a second transaction engine.
The optional `CrashRecoveryManager` writes a separate helper log, not the
RocksDB WAL. Its BEGIN/OPERATION methods return checked bool status; COMMIT and
ABORT also have result APIs that distinguish pre-output open failure from
uncertain write/flush/close/optional-sync failure. Successful terminal
publication gates manager terminal counters and session retirement, and helper
metrics increment only after confirmed publication. Synchronized writes use
`FlushFileBuffers()` on Windows and `fsync()` on POSIX. Recovery undo failures
and ABORT/CHECKPOINT publication failures remain explicit rather than
success-shaped. Session lifecycle methods write begin/terminal entries but the
inspected `src` tree has no caller of `logOperation`; direct `begin()` is
legacy, unregistered, and does not write those session records or managed
counters. The in-flight scan also cannot yet distinguish reused manager IDs
within a checkpoint epoch. This optional, in-memory retry behavior does not
establish helper-log process-restart durability or replay, nor that a
deployment enables the helper; the [roadmap](ROADMAP.md) tracks safe recovery
ownership and validation.
When an error occurs after staging begins, `stageEntityPut` and
`stageEntityErase` attempt manager-level rollback for storage, history, index,
and outbox failures and attach a finalization outcome distinguishing confirmed
rollback from uncertain cleanup. This aborts the whole transaction session,
not only the current operation; callers must not continue and commit earlier
staged work after such an error. The required failure-injection and reopen
coverage is tracked in [ROADMAP.md](ROADMAP.md). `readEntityJson` returns a
checked optional and preserves closed/backend read failures. See
[`transaction_manager.cpp`](transaction_manager.cpp) and the
[storage architecture](../storage/ARCHITECTURE.md).

### Critical Integration: Transaction ↔ Sharding (2PC Circular)
**Files:** `src/transaction/distributed_transaction_manager.cpp` ↔ `include/sharding/truetime.h`; `src/sharding/cross_shard_transaction.cpp` ↔ `include/transaction/recoverable_two_phase_coordinator.h`
**Contract:** A recoverable 2PC interface is declared in the transaction headers and the distributed manager has participant callbacks and RPC injection points. TODO: document concrete sharding callers and recovery behavior from those source paths; this guide does not assert TrueTime timestamps or a managed circular dependency.
The 2PC, Raft, Paxos, metadata, snapshot and dynamic-membership paths are
separate/open ownership domains; none is unified with the canonical `entity-v1`
production profile.

### Critical Integration: Transaction → Index (Co-ordinated Updates)
**Files:** `src/transaction/transaction_manager.cpp` ↔ `include/index/secondary/`, `include/index/graph/`, `include/index/vector/`
**Contract:** TODO: verify the current index mutation path for each operation before claiming atomic enlistment, rollback behavior, or startup reconciliation.

---

## 7. Threading and Concurrency Model

- The manager implementation uses synchronization for shared manager state; no blanket thread-safety guarantee is stated for every public operation.
- Individual transaction handles should be treated as single-owner unless a specific API comment states otherwise.
- Distributed coordinator paths use internal synchronization for shared state.
- Lock and deadlock helper paths are used to bound contention behavior.

## Fehlerpfade und Resilienz

- Invalid transaction transitions are rejected via status/error paths.
- Distributed coordination uses durability hooks and recovery paths to limit in-doubt exposure.
- Compensation flows are expected to be idempotent and replay-safe.
- Timeout and liveness checks are part of runtime guardrails for distributed coordination.
- Post-staging storage, history, index, or outbox failures trigger an attempt
  to roll back the entire manager session, with confirmed versus uncertain
  cleanup reflected in the finalization outcome. This is not a per-operation
  savepoint; the transaction failure path still requires fault-injection and
  reopen evidence.
- A local manager commit is not evidence of replica acknowledgment, and a
  failed HTTP commit response does not distinguish confirmed rollback from an
  unknown terminal outcome. See the transaction and server roadmaps.

### Security boundary

- A manager transaction ID identifies a session; it is not an authorization
  proof. Authentication and operation authorization remain ingress contracts,
  not guarantees supplied by the transaction manager.

## Nicht-Ziele

- A manager transaction ID is a process-local session handle, not a durable or
  distributed transaction identifier.
- A successful local commit does not establish replica durability, and a
  SAGA compensation flow is not equivalent to an atomic distributed commit.
- The presence of lifecycle methods in an API or test does not prove that the
  corresponding remote service is constructed and registered by the host.

## 8.1 Memory Management & RAII Patterns

### Core Principles
- **Prefer `std::unique_ptr` and `std::make_unique`** for exclusive ownership.
- **Use `std::shared_ptr` only when shared ownership is semantically required** (e.g., TrueTime in distributed paths).
- **Avoid raw `new`/`delete` pairs** except in C plugin interfaces (where documented).
- **All resource cleanup must be exception-safe** via RAII destructors.

### Ownership patterns
| Component | Pattern | Example |
|-----------|---------|---------|
| TransactionManager | TODO: verify current member ownership before documenting a detector thread pointer |
| DistributedTransactionManager | TODO: verify the current WAL member type/configuration |
| GlobalTransactionManager | TODO: verify distributed-state ownership before documenting TrueTime sharing |
| Saga plugin | TODO: verify current plugin source path and guard class before documenting |
| Saga/SAGA steps | Lambda capture (stack-based lifetime) | Compensation actions captured by value |

### Plugin boundary
TODO: verify the current saga plugin implementation and public C ABI before documenting allocation, exception, or deletion guarantees.

### Validation & Testing
- Unit tests verify resource cleanup on exception paths.
- Saga orchestrator tests validate plugin creation/destruction cycles.
- No manual cleanup code in application paths (all RAII-based).

## 9. Known Limitations and Future Work

- Additional benchmark evidence is needed for some high-contention distributed envelopes.
- Some long-tail distributed fault combinations remain under ongoing hardening.
- Documentation and guardrails continue to be aligned with active source changes.
- C plugin interface pattern in saga_orchestrator_plugin.cpp may be refactored to use a factory in future versions.

## 10. Sourcecode Verification (Module: transaction/architecture)

- Verified files:
  - `src/transaction/transaction_manager.cpp`
  - `include/transaction/transaction_manager.h`
  - `include/storage/rocksdb_wrapper.h`
  - `src/storage/rocksdb_wrapper.cpp`
  - `src/server/transaction_api_handler.cpp`
  - `src/server/themis_core_grpc_service.cpp`
  - `src/network/wire_protocol_server.cpp`
  - `src/transaction/lock_manager.cpp`
  - `src/transaction/distributed_transaction_manager.cpp`
  - `src/transaction/saga.cpp`
  - `src/transaction/saga_orchestrator.cpp`
  - `src/transaction/distributed_saga.cpp`
  - `src/transaction/transaction_batcher.cpp`
  - `src/transaction/transaction_auditor.cpp`
- Verified interfaces/behaviors:
  - lifecycle and isolation entry points
  - distributed prepare/commit/abort and recovery paths
  - compensation/orchestration and operational utility surfaces

## Verweise

- [Transaction roadmap](ROADMAP.md)
- [Server architecture](../server/ARCHITECTURE.md) and
  [server roadmap](../server/ROADMAP.md)
- [Transaction public headers](../../include/transaction/)
- [Transaction tests](../../tests/transaction/)
