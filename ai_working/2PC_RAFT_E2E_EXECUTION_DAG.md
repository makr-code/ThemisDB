---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: true
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# 2PC/Raft/Shard E2E execution DAG

## Scope and approval boundary

This plan combines five read-only planning workstreams for the next
`2PC/Raft/Shard` E2E implementation sequence. It does not claim production
readiness or activate Raft-backed redundancy.

The user's explicit approval covers the earlier `SKILL-HOST-01` host activation
gate. The user also accepted `ADR-sharding-peer-identity-genesis.md` as the
architectural contract on 2026-12-12, closing G1 but not approving an
implementation or production activation. Production sharding remains gated by:

1. implementation evidence for the accepted peer identity and ownership contract;
2. human approval of the concrete coordinated recovery-set format and participant-WAL
   boundary;
3. approval of supported filesystem/device guarantees and the repair runbook;
4. passing Phase D/E/F evidence on the exact release revision.

Canonical authority remains `C:\Projects\ThemisDB\src\sharding\ROADMAP.md`,
`C:\Projects\ThemisDB\ai_working\2PC_RAFT_REMAINING_GATES.md`, and
`C:\Projects\ThemisDB\docs\architecture\ADR-sharding-peer-identity-genesis.md`.

## Readiness verdict

**Not Ready.**

Existing evidence proves local state-machine behavior and three Linux
participant process-crash recovery cases. It does not prove cluster-wide
ownership, dynamic membership, coordinated DB/Raft/2PC activation, production
server composition, power-loss durability, or full MIRROR E2E behavior.

## Dependency graph

```text
Phase 0: baseline and evidence inventory
   |
   +--> G1: identity/ownership ADR decision (ACCEPTED 2026-12-12)
   |      |
   |      +--> I1: pure ownership contract and validation
   |      |      |
   |      |      +--> I2: durable cross-process/host fencing
   |      |             |
   |      +--> I3: authenticated admission descriptors
   |                    |
   +--------------------+--> GC: membership protocol v1 (ACCEPTED 2026-12-12)
                                      |
                                      +--> I4: durable committed membership
                                             |
                                             +--> G2: recovery-set contract (ACCEPTED 2026-12-12)
                                      |
                                      +--> R1: capture manifest and exact-boundary staging
                                      +--> R2: activation durability and installer
                                      +--> R3: crash matrix and supported-storage evidence
                                             |
                                             +--> G3: recovery/repair sign-off (HUMAN)
                                                    |
                                                    +--> S1: production per-group server composition
                                                           |
                                                           +--> E1: epoch-pinned dynamic-group 2PC
                                                                  |
                                                                  +--> F1: 3-process multi-group MIRROR E2E
                                                                  +--> F2: DIS-03 authoritative cutover
                                                                  |
                                                                  +--> G4: release readiness
```

G1 is closed. Phase 0, identity/ownership contract implementation, admission
design and membership design may proceed under the accepted boundaries. G2 and
G3 remain mandatory before production recovery and server composition. No gate
may be replaced by a mocked or success-shaped fallback.

## Phase 0: immediately executable baseline

### Acceptance

- The current Linux gRPC preset configures and all selected focused targets
  build.
- Static three-process mTLS/Raft, transfer staging, ownership-local,
  activation-journal, and participant crash suites pass.
- Every run records source SHA, CMake options, process exit codes, timing, OS,
  CPU, filesystem and dependency versions.
- Failures stop the sequence; no orphan test process remains.

### Commands

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --parallel 16 --target test_raft_db_state_machine test_recovery_set_activation_journal
ctest --preset windows-release --output-on-failure -R "^(RaftDbStateMachineTests|RecoverySetActivationJournalTests)$"
```

```bash
cmake --preset community-debug-grpc-tests
cmake --build --preset community-debug-grpc-tests --parallel 8 \
  --target test_dis03_routing_contract_focused \
           test_shard_transfer_store \
           test_shard_transfer_grpc \
           test_raft_db_state_machine \
           test_recovery_set_activation_journal \
           test_sharding_operational_metrics_focused \
           test_adaptive_shard_rebalancer_focused \
           test_transaction_process_crash_recovery \
           test_dis10_real_transport_process_recovery
ctest --preset community-debug-grpc-tests --output-on-failure --no-tests=error \
  -R '^(DIS03RoutingContractFocusedTests|ShardTransferStoreTests|ShardTransferGrpcTests|RaftDbPeerGrpcTests|RaftDbPeerCrashApplyRecoveryTests|RaftLeaderCrashRecoveryTests|RaftDbStateMachineTests|RecoverySetActivationJournalTests|ShardingOperationalMetricsFocusedTests|AdaptiveShardRebalancerFocusedTests|TransactionProcessCrashRecoveryTests|DIS10RealTransportProcessRecoveryTests|TwoPhaseCommitParticipantRaftDbCrashRecoveryTests)$' \
  --output-junit phase0-results.xml
```

### Evidence artifacts

- configure/build logs and `phase0-results.xml`;
- source SHA, clean/dirty status, binary hashes and dependency versions;
- OS, CPU, memory, storage filesystem/mount and runner-class inventory;
- per-test duration, exit code and surviving-process check.

Phase 0 is regression and baseline evidence only. It does not close any Phase
A-F roadmap gate.

## G1: peer identity and ownership approval — accepted

The architectural contract was accepted by `@makr-code` on 2026-12-12. The
requirements below remain binding for implementation; they are no longer
waiting for approval of the ADR itself.

Accepted implementation boundaries:

- typed namespace relationships for `data_shard_id`, `raft_group_id`,
  `node_id`, and `raid_group_id`;
- versioned, authenticated ownership-record authority and anti-rollback;
- group database generation versus local storage-instance identity;
- complete root inventory and alias/mount/clone semantics;
- external lease/fence model, stale-owner fencing and authority outage behavior;
- mTLS SAN canonicalization, revocation freshness, key rotation and trust-root
  replacement;
- non-empty/foreign database policy: reject without automatic adoption;
- incompatibility, downgrade and operator repair behavior.

The implementation requires review from sharding architecture,
storage/operations, security/PKI, 2PC recovery, and release ownership, but work
on I1 may begin under the accepted contract.

Stop if authority, fencing, alias exclusion, revocation, or downgrade behavior
is undefined.

## I1-I4: identity, fencing and membership implementation

### I1: ownership contract and pure validation

Proposed files:

- `C:\Projects\ThemisDB\include\sharding\raft_storage_ownership.h`
- `C:\Projects\ThemisDB\src\sharding\raft_storage_ownership.cpp`
- focused `PeerIdentityConfigTests`

Acceptance:

- canonical encode/decode is versioned;
- wrong/duplicate/aliased group, member, generation, root, storage instance or
  trust binding fails before side effects;
- concurrent/replayed genesis and non-empty foreign storage are rejected;
- unknown record versions fail closed.

### I2: durable ownership and fencing

**Bounded increment status (2026-12-12): in progress, not accepted/complete.**
Implemented local six-root RAII OS file locks, stable inspected local storage
identity, native nesting/alias checks, no-reparse/`O_NOFOLLOW` guards, known
filesystem rejection, a mandatory abstract external authority contract, exact
time-bounded proof validation, and manager startup integration when ownership
resolution is configured. Focused Windows process contention and authority
failure/exception/stale cases are present.

This increment intentionally does not provide or wire the deployment concrete
cross-host authority. Local locks cannot fence stale hosts and must not be
described as cluster authority. Lease renewal, supported clone/bind/mount
matrix, recovery activation, continuous mutation lease consumption, and
cross-host implementation/evidence remain open.

Acceptance:

- reservation is enforced across processes and hosts, not only in-process
  (local process enforcement incremented; host enforcement remains open);
- every mutation consumes a valid fenced proof;
- nested roots, symlink/junction, hard-link, bind/mount/device/volume aliases,
  cloned/shared volumes, stale owners and lost fences fail closed;
- a process-local path check or RocksDB lock is never represented as cluster
  ownership.

Required targets:

- `RaftGroupDatabaseIsolationTests`
- `RaftDbIndexWatermarkTests`
- authority-outage and lost-fence crash matrix

### I3: authenticated admission

Acceptance:

- signed, versioned descriptors bind endpoint and mTLS identity to one
  `node_id`;
- replay, expiry, SAN mismatch, malformed version and duplicate node identity
  fail before effects;
- registration creates an admission request only and cannot create a voter.

Required target: `PeerAdmissionDescriptorTests`.

## GC: Raft membership protocol approval

The proposed decision is tracked in
`C:\Projects\ThemisDB\docs\architecture\ADR-raft-membership-configuration-v1.md`.
It consolidates the canonical configuration record, learner catch-up proof,
joint transition, snapshot/replay state, and configuration/revocation fence.

GC was accepted by `@makr-code` on 2026-12-12. Phase C protocol implementation
may begin. Acceptance does not enable dynamic membership or production Raft.

## I4: durable committed membership

Acceptance:

- learner catch-up precedes joint-consensus voter admission;
- every member persists and replays the same configuration epoch;
- leader/partition crashes cannot leave two voter configurations;
- removal and revocation are fenced by committed membership change;
- a removed peer cannot vote, append, transfer or commit.

Required target: `RaftMembershipCommittedConfigTests`.

## G2: coordinated recovery contract approval

The proposed decision is tracked in
`C:\Projects\ThemisDB\docs\architecture\ADR-raft-coordinated-recovery-v1.md`.
It consolidates the exact recovery manifest, quiesced capture, durable
activation, private restore, filesystem qualification, and repair policy.

G2 was accepted by `@makr-code` on 2026-12-12. Recovery implementation may begin
only after the membership protocol, cross-host authority, quorum read-index,
staging-only snapshot serializer, and approved durability/repair evidence are
available.

Approve a versioned recovery-set contract containing:

- set ID and monotonic activation epoch;
- ownership authority digest and provenance;
- `(raft_group_id,node_id)`, storage instance and database generation;
- committed configuration epoch and trust-policy version;
- Raft index/term and DB watermark/command digest;
- 2PC decision epoch/digest;
- participant-WAL generation and LSN bounds;
- immutable DB/index checkpoint, Raft anchor, 2PC decision and participant-WAL
  artifacts;
- artifact hashes, entry counts and durability-domain identity.

Also approve:

- exact quiesced capture boundary;
- file and parent-directory durability barriers;
- cross-device behavior, initially unsupported unless separately approved;
- post-publication compaction;
- old/new/blocked crash semantics;
- retention, anti-rollback and repair.

## R1-R3: coordinated recovery implementation

### R1: capture and staging

Proposed files:

- `C:\Projects\ThemisDB\include\sharding\recovery_set_manifest.h`
- `C:\Projects\ThemisDB\src\sharding\recovery_set_manifest.cpp`
- `C:\Projects\ThemisDB\include\sharding\recovery_set_coordinator.h`
- `C:\Projects\ThemisDB\src\sharding\recovery_set_coordinator.cpp`

Capture order:

1. acquire ownership recovery fence;
2. block mutation, serving, election, append and replay;
3. select committed Raft boundary `K/T`;
4. prove exact DB index/term/generation/digest agreement;
5. capture DB/index checkpoint;
6. capture Raft snapshot without compacting live Raft;
7. capture separate 2PC decision state;
8. copy one complete participant-WAL generation without truncation;
9. validate and serialize the complete manifest.

### R2: activation and restore

Extend `RecoverySetActivationJournal` rather than replacing it:

- persist the complete versioned manifest;
- require successful file and directory durability barriers from staging;
- retain immutable selected artifacts;
- use strict recovery and reject incomplete/ambiguous tails;
- allow only a strictly newer activation epoch and boundary;
- activate one complete set or remain blocked;
- never fall back when the selected set is damaged.

Restore order must validate ownership, trust and configuration; select the
activation strictly; stage DB, Raft, participant-WAL and decision state; replay
the committed suffix; reconcile `PREPARED`/`IN_DOUBT`; catch up to trusted
authority; and publish runtime handles before readiness.

### R3: crash and durability evidence

Inject crashes:

- at each artifact write, close and file sync;
- at every parent-directory sync;
- before and after manifest validation;
- at partial and uncertain activation append;
- after durable activation before install;
- after each component restore;
- during replay, 2PC reconciliation and readiness publication.

Before publication, only complete old state or blocked is acceptable. After
publication, only complete new state or blocked is acceptable. Mixed state,
write acknowledgement, stale-owner mutation or inferred 2PC decisions fail.

Required targets:

- `RecoverySetCaptureManifestTests`
- `RecoverySetStagedDurabilityTests`
- `RecoverySetActivationCrashTests`
- `RecoverySetRestoreRollbackTests`
- `RecoverySetReadinessOrderingTests`

Process crashes on WSL ext4 and 9p are diagnostic evidence only. Production
durability requires native ext4 and NTFS on documented physical storage, plus
separate page-cache/host-reset and device-power-loss evidence. Network or
cross-volume storage requires another design gate.

## G3: recovery and repair sign-off

Human approval must cover:

- supported filesystem/device matrix and cache assumptions;
- no-fallback behavior for damaged selected sets;
- stale-old-set rejection after durable new activation;
- operator repair, backup/restore, retention and rollback procedures;
- safe behavior for unresolved `PREPARED`/`IN_DOUBT` work;
- release evidence limitations and ownership of waivers.

No manual bypass is a valid repair procedure.

## S1: production server composition

Only after G1, G2 and G3:

- create one `GroupRuntime` per `(raft_group_id,node_id)` with distinct DB/index,
  state machine, manager, snapshot, decision store, participant and RPC server;
- validate all group configuration before opening writable storage;
- recover all groups and complete committed replay before readiness;
- fail startup before HTTP/gRPC publication on ownership, resolver, recovery,
  snapshot, participant or RPC bind failure;
- inject a read/write provider into `HttpServer` without changing existing
  standalone constructor behavior;
- reject any unmigrated mutating route instead of falling back to global DB;
- disable the separate `/dtxn` coordinator in group mode;
- shut down intake before Raft, recovery consumers and DB handles.

Required targets:

- `RaftGroupServerCompositionStartupTests`
- `RaftGroupReadinessTests`
- `RaftGroupNoBypassTests`
- `RaftGroupParticipantCompositionTests`
- `RaftGroupCoordinatedRestartTests`

`C:\Projects\ThemisDB\src\main_server.cpp` continues to use the global DB for
standalone mode only. In group mode, an absent resolver is a hard failure.

## E1: epoch-pinned dynamic-group 2PC

Acceptance:

- each participant pins group and committed configuration epoch;
- unresolved work survives supported reconfiguration;
- authoritative quorum decision is durable before phase two;
- DB watermark and separate decision projection are restored together;
- retry and replay do not duplicate COMMIT, DB apply, receipt or terminal WAL;
- no timeout creates an uncommitted decision.

Required target: `DynamicGroup2PCCrashRecoveryTests`.

Inject crashes at PREPARE, `PREPARED`, `IN_DOUBT`, durable decision,
participant DB apply, terminal WAL/ACK, coordinator restart, membership
reconfiguration and stale-group responses.

## F1: 3-process MIRROR E2E

Use exactly three independent processes with:

- one unique root per `(node,group)`;
- separate DB, Raft, 2PC and staging paths;
- one test CA and unambiguous SAN per process;
- private key fingerprints recorded without key publication;
- static membership only for early convergence baselines;
- dynamic learner/catch-up/joint/stable membership for final acceptance;
- multiple groups and multi-group 2PC;
- committed membership replay and revocation fencing.

Required fault matrix:

- leader SIGKILL and election;
- symmetric/asymmetric partition;
- quorum loss;
- follower death before DB apply;
- publication interruption;
- coordinator crash;
- removed/revoked peer attempts;
- source/target partition and cutover lost ACK.

Pass conditions:

- no acknowledged write loss or quorumless success;
- no split brain or stale-owner acceptance;
- identical entity, index, MVCC, receipt, Raft and DB watermark state;
- bounded, fully replayable recovery;
- repeated runs produce retained machine-readable evidence.

Required target: `DynamicRaftMirrorE2ETests`.

## F2: DIS-03 authoritative cutover

The existing `TRANSFER_VERIFIED` result remains staging evidence only.
Auto-rebalance completion must occur only for `OWNERSHIP_COMMITTED`.

Required cutover sequence:

1. persist the assignment epoch;
2. fence the source range;
3. drain in-flight commit/abort work;
4. capture the durable source checkpoint;
5. transfer and verify destination staging;
6. prepare and commit the authoritative fenced ownership decision;
7. publish target data;
8. return `OWNERSHIP_COMMITTED`;
9. reconcile a lost cutover ACK after restart;
10. reject all stale-source writes.

Required target: `DIS03TransferCutoverE2ETests`.

## G4: final release gate

Pass only with:

- Wave 7 PASS reconfirmed and `release_critical` passing on `develop`;
- production-path benchmark targets, never represented by mock/stub targets;
- 3/5-process real gRPC/mTLS E2E and 72-hour chaos evidence;
- ASan/UBSan/TSan on the same source revision;
- approved process-crash, host-reset and physical-power-loss matrix;
- raw p50/p95/p99/throughput/fault artifacts on representative hardware;
- transaction, sharding, storage, security, operations and release sign-off.

Suggested minimum performance gates:

- 2PC with five participants: p99 at most 5,000 microseconds;
- sustained three-participant 2PC: at least 5,000 commits/s and p99 at most
  50 ms;
- leader recovery at most 5 s without acknowledged-write loss;
- 72-hour chaos: zero correctness failures and no more than 10% p99
  regression.

Final claims must bind every artifact to one source SHA and exact CMake/build
configuration.

## Parallel agent batches

### Batch 0 — no additional human gate

- Agent A: run and repair Phase 0 Windows focused targets.
- Agent B: run and repair Phase 0 Linux gRPC/3-process targets.
- Agent C: create the evidence schema and artifact collector.

These agents must not edit production server wiring or enable Raft.

### Batch 1 — after G1

- Agent A: ownership-record/pure-validation contract.
- Agent B: durable fencing and storage isolation.
- Agent C: admission and membership-focused tests/contracts.
- Agent D: ADR/roadmap/API/wiki synchronization.

### Batch 2 — after G2

- Agent A: recovery manifest and staging coordinator.
- Agent B: activation journal extension and restore installer.
- Agent C: crash/fault test matrix.
- Agent D: filesystem/operations evidence harness.

### Batch 3 — after G3

- Agent A: production group runtime and server composition.
- Agent B: 2PC epoch binding and no-bypass route migration.
- Agent C: three-process multi-group E2E harness.
- Agent D: DIS-03 cutover and operational metrics.

### Batch 4 — release evidence

- Agent A: real-process benchmarks and manifests.
- Agent B: ASan/UBSan/TSan and race review.
- Agent C: 72-hour chaos, power-loss and runbooks.
- Agent D: final roadmap/API/release documentation and gap verification.

Agent output is accepted only when it includes focused tests, explicit commands,
machine-readable evidence, absolute paths and a statement of remaining risks.
