---
Author: "ThemisDB Team"
Created: "2026-12-08"
Last Updated: "2026-12-10"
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
- Also crash after the participant's durable `COMMIT_TX` but before the RPC
  response. Recovery must complete the coordinator decision without appending
  another participant COMMIT or changing the DB watermark, receipt, entity, or
  MVCC version.
- Pause the test-injected RocksDB database-WAL `Sync`/`Fsync` at the transaction
  publication boundary, before forwarding to the underlying file, then SIGKILL
  the participant. On reopen, receipt, entity, MVCC version and watermark must
  all be the complete old state or the complete new state; redriving the
  coordinator COMMIT must finish recovery. This proves process-crash atomicity
  only, not host/power-loss durability.
- Register a focused Linux CTest and record exact build/test evidence.

## Execution status

The Linux process-recovery tests and focused CTest registration are implemented
in `tests/sharding/test_dis10_real_transport_process_recovery.cpp` and
`tests/sharding/CMakeLists.txt`. They cover three boundaries: interruption
before the participant's terminal `COMMIT_TX` after a complete DB apply,
interruption after participant `COMMIT_TX` but before the RPC response, and
SIGKILL while RocksDB is at the DB-WAL synchronous publication call. The first
and third recoveries may replay the committed Raft DB command and advance the
watermark; the post-WAL lost-response case reuses the durable participant
decision without another participant COMMIT or DB apply.

`CMakePresets.json` provides the portable Linux preset
`community-debug-grpc-tests`. The ignored, workstation-local
`CMakeUserPresets.json` adds `community-debug-grpc-tests-fdrive`, routing the
build tree to `/mnt/f/ThemisDB/build-community-debug-grpc-tests` under WSL;
existing C:-drive build trees were left untouched. On 2026-12-10, CMake
regeneration took 712.4 seconds and the target build completed (845/845
actions) with
`cmake --build --preset community-debug-grpc-tests-fdrive --target test_dis10_real_transport_process_recovery --parallel 8`.
After adding the storage-publication case, CMake regeneration completed but the
full target build stopped in unrelated `llama.cpp` Unity translation units
(`qwen3-5.cpp`/`qwen3-5moe.cpp`). The changed test source was compiled using its
generated `compile_commands.json` entry and linked using the generated Ninja
link command against the existing F:-drive libraries. The registered command
`ctest --preset community-debug-grpc-tests-fdrive --output-on-failure` passed
(1/1 CTest, all three GTest cases, 32.46 seconds). The two pre-existing crash
cases also passed together directly (2/2, 51.19 seconds); the new publication
case passed directly and in three consecutive GTest repetitions. A prior full
CTest attempt failed during participant startup and exposed an incorrect
watermark expectation; after correcting the test to allow only complete old or
new transactional states, the registered CTest and repeat run passed. The
coordinator marker is observed through synchronized in-process state, avoiding
a competing exclusive WAL lock. These are controlled process-crash results,
not power-loss or overall production-readiness evidence.

The source review also resolved a documentation conflict: the batch apply code
converts the authoritative timestamp to HLC for primary MVCC-v2 versions and
tombstones, while secondary-index history, timestamp-bounded reads and
production participant apply wiring remain incomplete. The module
`FUTURE_ENHANCEMENTS.md` now states that partial boundary explicitly.

## Remaining gates and sequencing

1. Revalidate storage-level DB-apply/receipt interruption under supported
   filesystems and process-crash configurations. The current test interrupts
   before RocksDB's database-WAL sync delegates to its underlying file; it
   verifies process-crash transaction atomicity only. Host reset, power loss,
   OS page-cache loss and filesystem/device durability remain unproven.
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
