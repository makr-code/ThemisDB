---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-06"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1; SOT domain: module-behavior. Canonical references: `include/transaction/transaction_manager.h`, `include/transaction/distributed_transaction_manager.h`, `include/transaction/lock_manager.h`, `include/transaction/saga.h`, `include/transaction/saga_orchestrator.h`, `include/transaction/distributed_saga.h`, `include/transaction/saga_plugin_bridge.h`, `include/server/saga_api_handler.h`, `include/storage/history_manager.h`, `src/transaction/transaction_manager.cpp`, `src/transaction/distributed_transaction_manager.cpp`, `src/transaction/saga.cpp`, `src/transaction/saga_orchestrator.cpp`, `src/transaction/distributed_saga.cpp`, `src/transaction/saga_plugin_bridge.cpp`, `src/storage/history_manager.cpp`, `src/server/http_server.cpp`, `src/server/saga_api_handler.cpp`, `tests/test_time_travel_queries.cpp`, `tests/test_savepoints.cpp`, `tests/test_mvcc_history.cpp`, `tests/test_distributed_saga.cpp`, `tests/transaction/test_saga_orchestration_hardening.cpp`, and `tests/transaction/test_transaction_finalization.cpp`. Related issue: #7390.

> **Architecture note:** Verify classes/types/namespaces against current source. Mark unresolved implementation-level claims with `TODO` rather than inferring them.

# Transaction Module - Architecture Guide

**Version:** 1.2
**Last Updated:** 2026-12-04
**Module Path:** `src/transaction/`

## 1. Overview

The transaction module provides ACID-oriented lifecycle handling, isolation semantics, distributed coordination, SAGA orchestration, and operational helpers for batching/auditing.

## Provider / consumer boundary

**Current:** [`TransactionManager`](../../include/transaction/transaction_manager.h)
provides begin/commit/rollback and entity operations to consumers including
the gRPC service and single-entity HTTP PUT/DELETE in
[`EntityApiHandler`](../server/entity_api_handler.cpp). It consumes borrowed
storage and index collaborators that share the same RocksDB instance. The
database and collaborators must remain valid for the transaction's lifetime.
The HTTP handler checks its configured single-tenant boundary, then calls the
no-tenant `beginTransaction()` overload; this does not add the manager's
optional tenant key prefix. A local commit, a staged operation failure and
replica durability are separate outcomes, as explained below.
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
Even with the manager configured, `HistoryManager::getAtTimestamp()` can
return `nullopt` for iterator-creation failure and does not check status after
seeking. `listVersions()` ignores the log-only `scanPrefix()` outcome and
silently skips records that fail deserialization. Thus a missing version or
empty list does not prove that the historical read completed successfully;
the checked error contract is tracked in the
[storage roadmap](../storage/ROADMAP.md).

Conflict diagnostics are also optional and borrowed: `conflict_mgr_` defaults
to null, and repository source uses `setConflictManager()` only in tests.
When present, a failed commit writes individual `ConflictRecord`s and then a
separate `ConflictSet`. `ConflictManager::storeConflict()` and
`storeConflictSet()` ignore the boolean result from `RocksDBWrapper::put()`
and return the generated ID regardless; `Transaction::commit()` treats a
non-empty set ID as proof that diagnostics were recorded. A persistence
failure can therefore produce a conflict status that overstates the durable
diagnostic outcome. Production binding, checked persistence, and partial-set
semantics are tracked in the [transaction roadmap](ROADMAP.md).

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
increments the matching terminal counter and invokes the best-effort
recovery-record helper. The bool rollback API remains
source-compatible but is true only for confirmed cleanup. HTTP aggregate
operation errors use manager finalization, and the standalone rollback route
maps unknown, completed, competing, and unconfirmed-cleanup outcomes
separately. An indeterminate commit remains distinct from cleanup: even a
confirmed RocksDB rollback cannot establish that the commit did not persist, so
the manager does not publish an abort or retire that session as rolled back.
Focused live HTTP tests verify confirmed rollback, unknown/repeated IDs,
aggregate rollback, and a WAL-append fault whose cleanup remains unconfirmed.
They do not cover the confirmed-cleanup-after-unknown-commit outcome or
deterministic RocksDB rollback-operation failure.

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

Compensation outcomes are not reliably reflected by this API. `Saga::compensate()`
sets its global compensated flag after the pass even when callbacks throw
standard exceptions; `compensateWithRetry()` then returns early, preventing a
later retry. Several `SagaOperation` callbacks ignore failed storage writes or
only log failed index/graph/vector status, so they return normally and are
marked compensated. `Transaction::rollbackOutcome()` reports RocksDB cleanup
success without incorporating `Saga::isFullyCompensated()`. Additionally,
the `Saga` destructor calls `compensate()`, which can rethrow a non-standard
callback exception from an implicitly non-throwing destructor;
`Transaction::~Transaction()` also invokes the same rethrow-capable method
during implicit rollback. The compensation and finalization contract remains
open in the [transaction roadmap](ROADMAP.md).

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
The server's `SAGAApiHandler` exposes `SAGALogger` batch listing, verification,
and flush operations; it is a logging API, not an execution adapter for either
orchestrator. `HttpServer` passes `audit:read` to `requireAccess` for
reads/verification and `admin` for flush; effective enforcement depends on
server auth/policy configuration. The repository has no production
`SAGALogger::logStep()` producer, so the endpoints do not establish an active
transaction-SAGA audit feed; see the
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

## 3. Component Architecture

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

### 3.2 Data Flow (Simplified)

```
Caller
  -> TransactionManager::beginTransaction(...)
  -> Transaction operations declared by `TransactionManager::Transaction`
  -> commit/rollback

Distributed path
  -> DistributedTransactionManager::beginDistributed(...)
  -> prepareDistributed(...)
  -> commitDistributed(...) / abortDistributed(...)
  -> separately declared recovery helpers (specific recovery guarantees depend on the coordinator)

Compensation path
  -> Saga/SagaOrchestrator executes steps
  -> on failure: compensation in reverse-safe order
```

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
| `sharding` | `include/sharding/wal_manager.h` | TODO: establish the specific transaction-to-sharding call path before asserting dependency direction |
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
the ID. Its `BeginTransaction` handler also ignores the `2pc_prepare` options
sent by the outbound phase-1 adapter. Do not treat those fields or a successful
begin response as proof that remote writes are staged or prepared; the
transaction roadmap tracks the required same-transaction and publication
contract.

Isolation mapping is exact but narrower than SQL naming may imply:
`Snapshot`, `REPEATABLE_READ` and `SERIALIZABLE` all select a RocksDB snapshot;
the other local levels select RocksDB read-committed behavior. Serializable
predicate conflicts are an additional manager/`LockManager` check, not a
storage-wide claim that every read path is predicate-locked.
The optional `CrashRecoveryManager` writes a separate helper log, not the
RocksDB WAL. Its lifecycle methods now return checked publication status;
BEGIN/OPERATION/COMMIT/ABORT failure leaves metrics and in-memory terminal
state unadvanced. Synchronized writes use `FlushFileBuffers()` on Windows and
`fsync()` on POSIX. Recovery undo failures and ABORT/CHECKPOINT publication
failures remain explicit rather than success-shaped. Session lifecycle methods
write begin/terminal entries but the inspected `src` tree has no caller of its
`logOperation` method; direct `begin()` is legacy, unregistered, and does not
write those session records or managed counters. The in-flight scan also cannot
yet distinguish reused manager IDs within a checkpoint epoch. These source
observations do not establish that a particular deployment enables the helper
or eliminates crash-loss; the [roadmap](ROADMAP.md) tracks safe recovery
ownership and validation.
`putEntity` stages an entity before invoking secondary-index maintenance;
if that maintenance fails, the method returns an error without explicitly
rolling back the staged work or marking the transaction finished. Callers must
not assume operation-level rollback on that result. `readEntityJson` uses the
optional-returning transactional `get`, conflating absence and read failure.
See [`transaction_manager.cpp`](transaction_manager.cpp) and the
[storage architecture](../storage/ARCHITECTURE.md); the required contract and
regressions are tracked in [ROADMAP.md](ROADMAP.md).

### Critical Integration: Transaction ↔ Sharding (2PC Circular)
**Files:** `src/transaction/distributed_transaction_manager.cpp` ↔ `include/sharding/truetime.h`; `src/sharding/cross_shard_transaction.cpp` ↔ `include/transaction/recoverable_two_phase_coordinator.h`
**Contract:** A recoverable 2PC interface is declared in the transaction headers and the distributed manager has participant callbacks and RPC injection points. TODO: document concrete sharding callers and recovery behavior from those source paths; this guide does not assert TrueTime timestamps or a managed circular dependency.

### Critical Integration: Transaction → Index (Co-ordinated Updates)
**Files:** `src/transaction/transaction_manager.cpp` ↔ `include/index/secondary/`, `include/index/graph/`, `include/index/vector/`
**Contract:** TODO: verify the current index mutation path for each operation before claiming atomic enlistment, rollback behavior, or startup reconciliation.

---

## 7. Threading and Concurrency Model

- The manager implementation uses synchronization for shared manager state; no blanket thread-safety guarantee is stated for every public operation.
- Individual transaction handles should be treated as single-owner unless a specific API comment states otherwise.
- Distributed coordinator paths use internal synchronization for shared state.
- Lock and deadlock helper paths are used to bound contention behavior.

## 8. Security and Reliability Considerations

- Invalid transaction transitions are rejected via status/error paths.
- Distributed coordination uses durability hooks and recovery paths to limit in-doubt exposure.
- Compensation flows are expected to be idempotent and replay-safe.
- Timeout and liveness checks are part of runtime guardrails for distributed coordination.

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
