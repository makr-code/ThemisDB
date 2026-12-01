# Fail-Closed 2PC over Per-Shard Raft: Current Evidence and Remaining Production Gaps

**Author:** ThemisDB Contributors  
**Created:** 2026-11-30  
**Last Updated:** 2026-11-30  
**Status:** draft  
**AI_Used:** true  
**AI_Models:** unknown  
**AI_Contributor:** GitHub Copilot  
**Human_Review:** false  
**Human_Author:** ThemisDB Contributors

> Exact model backend not verifiable from final document text alone.

**Version:** 0.1  
**Target Venue:** arXiv cs.DB/cs.DC; follow-up venue candidate: ICDCS/VLDB 2027  
**Evidence context:** diagnostic source snapshots based on `b543fd59e3`, with additional uncommitted changes; this commit alone does not reproduce all results.  
**Scope:** 2PC decisions, per-shard Raft transport, participant recovery, shared-nothing replicas, and RAID-like redundancy boundaries.

---

## Abstract

Per-shard Raft can provide durable leader replacement for distributed database decisions, but it does not by itself establish an end-to-end 2PC/RAFT/CRUD guarantee. This paper examines ThemisDB's current implementation and distinguishes source-backed safety properties from remaining production gaps. The current implementation provides persistent Raft journals, bounded AppendEntries prefixes, mTLS peer identity binding, snapshot transport, local DB-state replay, multi-voter decision-store fail-closed behavior, timestamp validation, and process-level CRUD tests. It does not yet demonstrate durable membership, coordinated crash-atomic DB/Raft/2PC snapshots, product-grade worker lifetime, a canonical gRPC commit timestamp, or stable multi-process Raft election.

We report the strongest verified evidence separately from diagnostic observations. Focused 2PC, participant-WAL, global transaction and DB-state-machine CTests passed in a diagnostic build. A distributed-WAL regression passed in a separately linked binary; the corresponding registered HTTP target did not link. Three-process Raft tests expose intermittent election, readiness and RPC deadline failures; a planned repeated run stopped at iteration 2. A broader lifecycle patch was not retained because worker quiescence was unproven; both patched and baseline runs had the same 26 CrossShard failures, so a regression from that patch was not established. The central conclusion is that fail-closed availability is currently preferable to claiming production linearizability: unsupported authority paths must refuse work, and in-doubt decisions must remain explicit.

---

## I. Introduction

Cross-shard atomicity combines two independent failure domains: Raft replica loss inside a shard and coordinator/participant failure across shards. Two-Phase Commit (2PC) controls the transaction decision, while Raft controls replication of state and in-doubt decisions. RAID-like redundancy can improve storage and replica availability, but it neither replaces consensus nor proves transaction atomicity.

ThemisDB aims to use a Home/Raft shard as the coordinator and separate participant shards for entity and index changes. The implementation has progressed beyond a design-only prototype, but the evidence currently supports only a narrower claim:

> A committed Raft prefix can be replayed through a shared-nothing local state machine when identity, membership, lifecycle and snapshot prerequisites are satisfied.

This claim is not equivalent to a production-ready end-to-end CRUD transaction spanning HTTP, 2PC, Raft, independent RocksDB replicas and coordinated restart.

### Contributions

1. A repository-grounded evidence model separating Raft log safety, DB apply, 2PC authority and HTTP CRUD behavior.
2. A traceable account of concrete hardening: voter-only quorum accounting, sent-prefix ACK bounds, timestamp validation, and fail-closed multi-voter decision lookup.
3. A fault matrix for marker races, split votes, mTLS readiness, RPC deadlines, snapshot boundaries and worker lifetime.
4. A strict production-readiness boundary that rejects unsupported authority and in-doubt behavior instead of silently resolving it.

---

## II. System Model

### A. Components

- **RaftConsensus:** persistent term, vote, log and commit state.
- **RaftShardManager:** shard membership, peer callbacks and Raft DB/decision-store wiring.
- **RaftDbStateMachine:** local entity/index/watermark application.
- **TwoPhaseCommitCoordinator:** canonical 2PC decision and phase-two lifecycle.
- **RaftTwoPhaseCommitDecisionStore:** single-voter decision authority and snapshot extension.
- **TwoPhaseCommitParticipant:** prepare/commit/abort behavior and participant WAL.
- **ShardRPCServer/Client:** authenticated gRPC transport for Raft and shard operations.
- **RocksDBWrapper/SecondaryIndexManager:** separate local storage/index state per replica.

### B. Failure Model

The evaluated model includes process SIGKILL, leader restart, follower restart, quorum loss, peer disconnection, non-voter health noise, stale voter state, malformed WAL or snapshot timestamps, shutdown callbacks blocked at join boundaries, and mTLS readiness races.

The model assumes independent local RocksDB roots and journals. Shared storage remains an invalid substitution for replication.

### C. Safety Boundary

A successful proposal is not sufficient evidence that:

1. all configured voters durably acknowledged the sent prefix;
2. the DB apply completed;
3. participant decisions use the same commit timestamp;
4. snapshots activate atomically with Raft and application state; or
5. a worker remains alive and drainable until object destruction.

Unsupported multi-voter decision authority is fail-closed. Other missing
invariants are release blockers and are not all enforced by a runtime gate.

---

## III. Related and Comparative Work

2PC provides atomic decision semantics but is vulnerable to coordinator blocking. Raft improves commit-record durability and leader replacement but cannot repair a missing timestamp contract or a crash-atomic application snapshot. CockroachDB's parallel commits and TiKV/TiDB's async commit reduce commit latency, but both require a precise authoritative decision state and transport semantics. This work does not claim those optimizations are implemented in ThemisDB.

RAID and erasure coding improve media redundancy. They do not provide database consensus or participant decision authority. MIRROR is the proposed first 2PC/Raft CRUD scope, not an admitted production mode; Raft integration, PARITY and STRIPE remain fail-closed.

---

## IV. Implementation Findings

### A. Voter Quorum Accounting

Configured voter membership is used to estimate unreachable/healthy voter state. Tracked non-voters no longer make the quorum estimate appear healthy. The result remains an estimate, not a proof of actual votes or durable acknowledgements.

### B. AppendEntries ACK Prefix

Successful AppendEntries acknowledgements are bounded to the prefix actually sent in one RPC. This prevents an oversized proposal from counting entries that were not delivered merely because the follower ACKed a lower index.

### C. Raft DB State Machine

The DB state machine can atomically apply entity PUT/DELETE, secondary-index changes and a `(database_generation,index,term)` watermark in a synchronous WAL transaction. It rejects foreign wrappers, generation mismatches, log gaps, term regressions and conflicting replay.

This is verified at primitive and process-test level. It does not establish coordinated DB/Raft/snapshot activation or HTTP write routing through the Raft commit path.

### D. 2PC Authority

Multi-voter 2PC decision lookup, writer paths and snapshot creation throw until a quorum-bound read barrier exists. Single-voter authority remains available; follower snapshot restoration remains separate.

The repository also rejects malformed Raft and WAL timestamp values:

- valid: positive signed integer in `[1, INT64_MAX]`;
- invalid: null when present, negative, zero, boolean, string, float, unsigned overflow;
- timestamp-free decisions remain allowed in legacy or explicitly optional formats.

These checks cover Raft decision records/snapshots, canonical/distributed coordinator replay and participant WAL replay. Global transaction replay also throws fail-closed instead of allowing an invalid ready report.

### E. gRPC Commit Timestamp

The current `CommitRequest` protobuf omits the canonical commit timestamp. The endpoint adapter therefore rejects timestamp-bearing real-gRPC commits before RPC dispatch. Timestamp-free decisions retain their existing route, while timestamped in-process tests continue to deliver a test timestamp.

This prevents silent timestamp loss, but it does not establish a common timestamp across participants. Directly registered handlers, direct clients and older protocol versions remain outside the guard.

### F. Worker and Shutdown Lifetime

The repository has a `joinThreadWithin()` helper that returns after a timeout through a detached watcher. Raft and CrossShard workers use raw `this` or callback handles and can remain runnable after the join deadline.

A bounded join alone cannot prove object lifetime. Safe shutdown requires coordinated cancellation, cooperative waits, a complete worker drain, and destruction only after no worker may access the object.

### G. WAL Recovery and Cache Retention

The serving cache retains at most 10,000 WAL entries. In the 2026-11-30
diagnostic snapshot, callback-based sharding coordinators reconstructed
physically scanned entries independently of that cache and rejected detected
incomplete replay, uncertain writes and incomplete tails. Tests exercised an
older transaction beyond the cache boundary. Cache-dependent global and
distributed transaction managers instead rejected incomplete cached history;
this avoids silent omission but can block recovery even when the older records
are present. These are distinct recovery paths, not a single consolidated WAL.

The checks cannot distinguish a wholly deleted WAL directory from a legitimate
first start without an external expected-generation or progress anchor. Neither
the diagnostic tests nor a successful flush demonstrate power-loss durability,
transaction-aware retention, or coordinated multi-process recovery.

---

## V. Experimental Evidence

| Evidence ID | Artifact | Repeated Evidence | Claim Boundary |
|---|---|---:|---|
| E1 | Voter health and prefix ACK focused tests | diagnostic tests passed | exercises local accounting and ACK bounds |
| E2 | Raft DB state-machine tests | diagnostic tests passed | exercises local WAL/watermark apply |
| E3 | 2PC focused CTest | diagnostic runs passed; case count depends on snapshot | exercises coordinator/decision behavior, not full E2E |
| E4 | Participant-WAL CTest | diagnostic CTest and three repeats passed | exercises participant WAL replay; no general crash-recovery claim |
| E5 | Three-process CRUD CTest | diagnostic runs passed | exercises test composition, not production HTTP/2PC wiring |
| E6 | Marker helper tests | repeated diagnostic runs passed | exercises marker polling, not leader election |
| E7 | Raft gRPC transport | diagnostic passes and intermittent failures | transport stability unresolved |
| E8 | Raft repeated direct run | stopped on failure at iteration 2 | deadline/root cause unresolved; not a 20-run result |
| E9 | Global transaction CTest | passed | proves malformed timestamp fail-closed behavior |
| E10 | Unified report tests | isolated header-level GoogleTest suite passed 8/8 | exercises exception reporting and incomplete-count flags, not a system readiness gate |
| E11 | Lifecycle gate attempt | 26 CrossShard baseline failures; gate not retained | no broad lifecycle fix accepted |
| E12 | Sharding 2PC focused executable | 109/109 passed in a Windows isolated build | includes callback replay past cache eviction and rejection of detected WAL gaps/tails; not a clean build or crash-durability proof |
| E13 | Distributed transaction suite | 85 passed, 2 performance tests skipped in an isolated WSL-linked build | includes real WAL eviction and incomplete-tail fail-closed cases; not a configured CTest or full system test |

### A. Marker Observation

The test previously waited on each follower marker sequentially. A leader that became ready while waiting for the second node was therefore invisible to the first wait. Both markers are now polled within one shared deadline. This is a test-observation fix; it does not fix election instability.

### B. Split-Vote and Storage

Instrumented failures showed two candidates retaining self-votes. The
underlying cause remains unproven; a safe timeout change cannot be inferred
from the available evidence.

### C. gRPC Deadline

A fresh isolated 20-repeat run failed in iteration 2 in `ThreeProcessQuorumLossAndFollowerRestartPreserveDurablePrefix` with `Deadline Exceeded`. The method and peer phase were not distinguished in the resulting trace. No timeout increase or quorum change was made.

### D. Lifecycle Rejection

An attempted shared lifecycle gate was not retained because it did not provide a proven worker-quiescence model. The patched and baseline tests each had 26 failures; those failures alone do not establish that the patch caused a regression. The established active-transaction and stop probes remain warning evidence, not a completed fix.

---

## VI. Production-Readiness Gap Matrix

| Gap | Required invariant | Current result | Readiness state |
|---|---|---|---|
| Durable membership/genesis | identical authenticated voter set | proposed, not production-bound | blocked |
| Raft election stability | repeatable leader election under mTLS/SIGKILL | intermittent deadline/split vote | blocked |
| 2PC read barrier | fresh quorum authority before decision lookup | fail-closed for multi-voter | blocked |
| gRPC commit timestamp | same timestamp reaches every participant | field absent | blocked |
| participant apply | durable, crash-atomic, idempotent apply | not fully wired | blocked |
| DB/Raft snapshot boundary | application state pinned to journal anchor | not coordinated | blocked |
| worker lifetime | no callback access after destruction | unsafe detached join behavior | blocked |
| HTTP CRUD over Raft | entity/index writes commit through consensus | direct HTTP writes remain outside | blocked |
| RAID/PARITY scope | start with MIRROR after prerequisites | MIRROR is planned, not admitted; Raft, parity and striping remain gated | blocked |

---

## VII. Negative Results

1. **Longer or shorter election timeouts did not establish stability.**
2. **Marker polling fixes improved test observability but did not improve election liveness.**
3. **mTLS readiness passes can occur before subsequent quorum or proposal failures.**
4. **Timestamp presence is insufficient until it has a wire and participant apply contract.**
5. **The lifecycle gate was removed without a demonstrated quiescence contract; its observed failures also occurred in the baseline.**
6. **A successful isolated process run does not establish a clean production dependency build or crash-atomic restore.**

These negative results are treated as blockers, not noise.

---

## VIII. Recommended Next Protocol

### Phase 1: Raft and Shutdown

1. Complete worker lifetime using owner-shared state or a join-before-destruction contract.
2. Replace detached timeout joins with observable quiescence or cancellation.
3. Instrument vote RPC, append RPC, server entry, mutex wait and fsync separately.
4. Repeat with a stable persistent Linux build and no timing-only modifications.

### Phase 2: Membership and Timestamp

1. Define durable authenticated membership and genesis identity.
2. Add a versioned capability negotiation for commit timestamp.
3. Extend `CommitRequest` only after rollback and mixed-version behavior are defined.
4. Reject missing timestamp for timestamp-required MVCC transactions.

### Phase 3: Coordinated Recovery

1. Pin Raft journal, DB state and 2PC decision extension to one snapshot boundary.
2. Validate generation, term and commit index before activation.
3. Add crash injection between commit, participant apply and snapshot activation.
4. Re-drive participant apply idempotently from the persisted decision.

### Phase 4: HTTP and RAID

1. Route entity CRUD through committed Raft commands.
2. Replicate independent DB/index state by group and node.
3. Prove leader read or read barrier semantics.
4. Evaluate MIRROR as the first 2PC/Raft redundancy scope after its admission gates pass; do not admit parity or striping without their own evidence.

---

## IX. Reproducibility

Representative commands were:

```bash
ctest --test-dir <diagnostic-build> -R "TwoPhaseCommitFocusedTests" -j 1 --output-on-failure
ctest --test-dir <diagnostic-build> -R "TwoPhaseCommitParticipantWalTests" -j 1 --output-on-failure
ctest --test-dir <diagnostic-build> -R "GlobalTransactionManagerTests" -j 1 --output-on-failure
ctest --test-dir <diagnostic-build> -R "^(ShardTransferGrpcTests|RaftDbPeerGrpcTests)$" -j 1 --output-on-failure
```

Tests must be marked strict evidence, and diagnostic dependency mode must not be reported as a production dependency build.

---

## X. Threats to Validity

- Process timing and WSL2 storage differ from bare-metal NVMe or production Kubernetes.
- Marker files are test-only IPC, not transactional read API.
- In-process Raft objects are not equivalent to process-crash and mixed-host recoveries.
- Strict CTest success is not evidence of a clean full repository build.
- A timeout or WAL pass may hide tail behavior; repeated runs are evidence, not proof.
- E12 and E13 used additional uncommitted changes on `2e3ce182ab`; that commit
  alone cannot reproduce those results, and subsequent changes require retesting.
- Private/enterprise plugin boundaries and deployment-specific storage are outside this repository evidence.

---

## XI. Limitations and Ethics

This report does not certify availability, data durability or performance under production load. It also does not provide a migration path for legacy 2PC timestamp or membership formats. Enabling Raft for HTTP CRUD before lifecycle and snapshot prerequisites would risk silent dual writes or false commit success.

---

## XII. Conclusion

ThemisDB has crossed from a design-only 2PC/RAFT description into inspectable primitives and focused process tests. It has not crossed the production boundary. Durable state, ACK-prefix safety, timestamp replay, participant and DB state validation are real advances. However, Raft election and RPC stability, 2PC authority, gRPC timestamp transport, worker lifetime, coordinated snapshots and HTTP/CRUD commit routing remain open.

The correct current posture is fail-closed: preserve immutable decisions, reject unsupported authority, keep multi-voter 2PC unavailable, and continue Raft transport hardening before enabling it for product-facing CRUD.

---

## References

- Ongaro and Ousterhout, "In Search of an Understandable Consensus Algorithm (Raft)," 2014.
- Gray and Reuter, "Transaction Processing: Concepts and Techniques," 1993.
- ThemisDB module sources:
  - `src/sharding/ROADMAP.md`
  - `src/sharding/API.md`
  - `src/sharding/FUTURE_ENHANCEMENTS.md`
  - `src/sharding/raft_consensus.cpp`
  - `src/sharding/raft_db_state_machine.cpp`
  - `src/sharding/raft_two_phase_commit_decision_store.cpp`
  - `src/sharding/two_phase_commit_coordinator.cpp`
  - `src/sharding/two_phase_commit_participant.cpp`
  - `proto/sharding/shard_rpc.proto`
  - `tests/sharding/test_shard_transfer_grpc.cpp`
  - `tests/test_two_phase_commit.cpp`
  - `tests/test_global_transaction_manager.cpp`

