---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1; SOT domain: api-contract. Canonical references: `transaction_manager.h`, `isolation_level.h`, `lock_manager.h`, `distributed_transaction_manager.h`, `transaction_coordinator.h`, `saga.h`, `saga_orchestrator.h`, `distributed_saga.h`, `saga_plugin_bridge.h`, `src/transaction/saga_orchestrator.cpp`, and `src/transaction/distributed_saga.cpp`. Related issue: #7390.

<!-- Status: current | validated: 2026-06-01 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · ../../src/transaction/ARCHITECTURE.md -->

# Transaction Module — Public Header Architecture

**Module Path:** `include/transaction/`
**Implementation:** `../../src/transaction/`
**Canonical architecture doc:** [`../../src/transaction/ARCHITECTURE.md`](../../src/transaction/ARCHITECTURE.md)

---

## 1. Overview

`include/transaction/` defines the **public transaction management contract** for ThemisDB. Headers cover local and distributed transaction managers, MVCC snapshot isolation, deadlock detection, saga orchestration, lock management, crash recovery, and branch management.

For full protocol details — 2PC/3PC flows, Raft log integration, saga rollback chains — see:
→ [`../../src/transaction/ARCHITECTURE.md`](../../src/transaction/ARCHITECTURE.md)

---

## 2. Header Inventory

| Header | Public Type | Purpose |
|--------|------------|---------|
| `transaction_coordinator.h` | `ITransactionCoordinator` | Protocol-agnostic interface; its protocol enum names 2PC, 3PC, SAGA, Percolator, Calvin, and custom protocols |
| `transaction_manager.h` | `TransactionManager` | Concrete local transaction manager |
| `global_transaction_manager.h` | `GlobalTransactionManager` | Cross-node transaction coordinator |
| `distributed_transaction_manager.h` | `DistributedTransactionManager`, `IDistributedParticipantCallback` | Concrete participant-based distributed transaction manager and callback contract |
| `isolation_level.h` | `IsolationLevel` (enum) | Isolation level enumeration |
| `snapshot_manager.h` | `SnapshotManager` | MVCC snapshot lifecycle |
| `lock_manager.h` | `LockManager` | Row- and range-level lock management |
| `deadlock_predictor.h` | `DeadlockPredictor` | Wait-for graph cycle detection |
| `crash_recovery_manager.h` | `CrashRecoveryManager` | WAL replay and in-doubt tx resolution |
| `in_doubt_recovery_coordinator.h` | `IInDoubtRecoveryCoordinator` | In-doubt recovery interface |
| `recoverable_two_phase_coordinator.h` | `IRecoverableTwoPhaseCoordinator` | Unified cross-coordinator 2PC recovery and reporting |
| `transaction_auditor.h` | `TransactionAuditor` | Per-transaction audit trail |
| `transaction_batcher.h` | `TransactionBatcher` | Micro-batch grouping for write throughput |
| `transaction_semantic_advisor.h` | `TransactionSemanticAdvisor` | Application-level conflict advice |
| `merge_engine.h` | `MergeEngine` | MVCC merge resolution engine |
| `branch_manager.h` | `BranchManager` | Named branch lifecycle management |
| `saga.h` | `Saga` | Compensation callback collection and execution |
| `saga_orchestrator.h` | `SAGAOrchestrator` | In-process DAG execution over caller-supplied callbacks |
| `distributed_saga.h` | `DistributedSagaCoordinator` | Callback-based DAG coordination; remote steps use an injected executor |
| `saga_plugin_bridge.h` | `bindSagaOrchestratorFromPlugin()` | Plugin loader bridge returning a typed orchestrator pointer |

---

## 3. Namespace Layout

| Namespace | Scope |
|-----------|-------|
| `themis` | Local `TransactionManager`, `IsolationLevel`, `LockManager`, and `Saga` |
| `themis::transaction` | Distributed coordinator and recovery-related interfaces |
| `themis::transaction::saga` | TODO: verify namespace before documenting |

---

## 4. Isolation Levels

`isolation_level.h` defines the canonical `themis::IsolationLevel` enum:

```
READ_UNCOMMITTED → READ_COMMITTED → REPEATABLE_READ → SERIALIZABLE
```

`Snapshot` is a legacy alias for `REPEATABLE_READ`; `SerializableSnapshot` is an alias for `SERIALIZABLE`. **TODO:** identify a current configuration source before claiming a distributed default-isolation environment variable.

---

## 5. Saga Protocol

The public SAGA surfaces are separate contracts, not a single automatically wired protocol:
- `saga.h` — `Saga` compensation callbacks (`addStep()`, `compensate()`)
- `saga_orchestrator.h` — `SAGAOrchestrator` executes caller-supplied callbacks and compensates completed steps on failure; its optional journal is not read for restart recovery
- `distributed_saga.h` — `DistributedSagaCoordinator` executes local callbacks or uses an injected `RemoteStepExecutor`; the header does not provide an RPC transport
- `saga_plugin_bridge.h` — loads and casts a plugin instance; this bridge alone does not establish host startup or a production consumer

The distributed coordinator's optional event file is best-effort. Recovery
creates synthetic FAILED reports from coarse `STARTED`/`COMPENSATING` events;
it does not restore step definitions or resume work. `forceCompensate()` and
`forceComplete()` change report state without running actions. Its default
consensus path can synthesize a 1/1 quorum when no verifier is injected.
Both orchestrators use `std::async`/`wait_for`; this does not cancel callbacks
or guarantee a bounded timeout, and parallel waves are not capped. See the
[implementation architecture](../../src/transaction/ARCHITECTURE.md#saga-orchestration-boundary)
and [roadmap](../../src/transaction/ROADMAP.md).

---

## 6. Relationship to Strategic Architecture

The header/source set does not establish the strategic-layer guarantees described in earlier versions of this section. **TODO:** add concrete consumer/source references before documenting cross-layer responsibilities or ANN/LLM integration as implemented behavior.

---

## 7. Unified Coordinator Interface

`transaction_coordinator.h` declares `ITransactionCoordinator` and a `CommitProtocol`
enum naming multiple protocols. This declaration alone does not establish concrete
implementations for all those protocols. See
[`docs/ITRANSACTION_COORDINATOR.md`](../../docs/ITRANSACTION_COORDINATOR.md) for
the interface specification, ASCII-UML hierarchy, and the phased migration plan
for existing coordinators.
