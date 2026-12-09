---
Author: "ThemisDB Team"
Created: "2026-12-08"
Last Updated: "2026-12-09"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# 2PC/Raft/DB remaining-gate execution

## Gate 1: participant COMMIT/WAL crash recovery

Acceptance:

- Drive a real 2PC COMMIT through the participant's Raft-backed DB apply callback.
- SIGKILL the participant only after the DB receipt, entity, MVCC version, and
  watermark are durable, but before the callback returns and before participant
  `COMMIT_TX` is written.
- Restart the participant with the same DB, Raft journal, and participant WAL;
  recover the coordinator's durable COMMIT and redeliver the exact timestamp.
- Verify one participant COMMIT intent and terminal COMMIT, no ABORT, one
  coordinator decision/completion, and unchanged original receipt identity.
- Register a focused Linux CTest and record exact build/test evidence.

## Execution status

The Linux process-recovery test and focused CTest registration are drafted in
`tests/sharding/test_dis10_real_transport_process_recovery.cpp` and
`tests/sharding/CMakeLists.txt`. They are not accepted as complete yet. WSL2
with CMake, Ninja, and GCC is available, but no existing Linux CMake build was
found in the repository. CMake Tools indicates the current configuration is
`benchmarks`; its target listing does not include this Linux-only target. The
earlier Windows Debug analytics-test build is no longer active.
`CMakePresets.json` now provides the isolated Linux preset
`community-debug-grpc-tests`, with tests and gRPC enabled, benchmarks disabled,
and build output under `build-community-debug-grpc-tests`. Its build preset
targets `test_dis10_real_transport_process_recovery`; its test preset selects
only `TwoPhaseCommitParticipantRaftDbCrashRecoveryTests`. Run the workflow in a
dedicated Linux/WSL CMake Tools configuration, then fix any failures and record
exact build/test results before updating the module roadmap.

## Remaining gates and sequencing

1. DB-apply/receipt interruption and idempotent retry boundaries.
2. Coordinated DB/Raft/2PC snapshot activation and crash-atomic recovery.
   - Acceptance: one staged recovery set must contain application DB/index
     state, DB watermark/generation, Raft snapshot/log anchor, 2PC decision
     state, and participant recovery state.
   - Publish one durable activation decision that selects the complete old or
     complete new set; mixed sets must remain blocked.
   - Test crashes before publication, after publication, during staged restore,
     and during replay. Only complete new state or complete old state may
     become ready.
   - Verify receipt identity, MVCC/index state, unresolved PREPARED/IN_DOUBT
     decisions, follower catch-up, and readiness/replay order after restart.
   - Existing snapshot-manager and decision-store primitives are not evidence
     of this gate; an application installer and crash-atomic multi-process
     activation are mandatory.
3. Durable per-shard database ownership and generation authority.
   - Acceptance: an authenticated provisioned record must bind
     `(raft_group_id,node_id)` to exactly one database generation, local
     storage instance, complete root set, and authorized configuration epoch.
   - Generation and local storage-instance identity must remain distinct.
     Restart/catch-up preserve both; an authorized transition creates a new
     generation without silently reusing or relabeling an old one.
   - Cross-process and cross-host roots must be uniquely reserved or fenced.
     Aliases, symlinks/junctions, bind mounts, shared volumes, stale owners,
     lost fences, duplicate owners, and unknown storage identities must fail
     closed before readiness or mutation.
   - Record format, durable authority, integrity/anti-rollback behavior,
     lease/stale-owner semantics, and authority unavailability behavior require
     an approved ADR or accepted implementation contract.
   - Existing RocksDB wrapping, in-process second-holder rejection, DB-generation
     fields, and fencing primitives prove only local composition. They do not
     prove cluster-wide durable ownership.
4. Production server composition and readiness gating, only after item 3.
   - Acceptance: compose exactly one distinct local DB/index handle per
     `(raft_group_id,node_id)` and prohibit a global DB from serving multiple
     groups or direct writes around Raft.
   - Startup must validate ownership/generation, trusted peer identity,
     committed membership epoch, Raft journal/snapshot state, DB replay, and
     2PC/participant recovery before readiness.
   - RPC, Raft election/append, snapshot restore, replay, and ordinary mutations
     remain blocked until ownership and recovery agree. Failed fencing,
     replay, trust/revocation, or readiness checks expose an explicit unhealthy
     state and never acknowledge success.
   - No production resolver or callback wiring may be added before item 3 is
     demonstrated and the peer-identity/ownership ADR is approved.
5. RAID/Raft writes, only after the MIRROR/shared-nothing and membership
   contracts are approved and demonstrated.
   - Acceptance: route RAID group writes through authenticated Raft only;
     no direct or shared-writable-volume bypass may report success.
   - Run at least three independent processes with separate local roots,
     dynamic membership, multiple Raft groups, multi-group 2PC, crash/
     partition/leader-loss/revocation, recovery, and repeated evidence.
   - Demonstrate quorum loss, leader fencing, learner catch-up, durable
     ownership, snapshot/recovery, and no write success on missing quorum.

`docs/architecture/ADR-sharding-peer-identity-genesis.md` is
PROPOSED/UNAPPROVED. Do not bind the resolver to the global server DB or claim
ownership, coordinated snapshot, production-wiring, or RAID completion without
the required reviewed design and evidence.
