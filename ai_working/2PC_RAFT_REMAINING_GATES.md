---
Author: "ThemisDB Team"
Created: "2026-12-08"
Last Updated: "2026-12-11"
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
On 2026-12-10, the three participant DB/receipt crash cases were rerun directly
from the existing Linux executable with their fixture working directories on
WSL `/mnt/f` (9p mount) and WSL `/tmp` (ext4). All three passed on both paths:
81.689 s on `/mnt/f` and 11.027 s on `/tmp`. Command in each directory:
`bin/tests_by_module/sharding/Debug/test_dis10_real_transport_process_recovery --gtest_filter=DIS10RealTransportProcessRecovery.ParticipantCrashAfterRaftDbReceiptApplyRecoversExactlyOnce:DIS10RealTransportProcessRecovery.ParticipantCrashAfterCommitWalBeforeAckRecoversWithoutDbReapply:DIS10RealTransportProcessRecovery.ParticipantCrashDuringRocksDbPublicationRecoversAtomically`.
This is process-crash evidence on those WSL paths, not power-loss durability.
The CMake Tools CTest attempt did not reach test execution: the active Windows
profile's build failed on the unrelated `src/tensor/adapter_repository.cpp:561`
`std::string_view`-to-`std::string` conversion error. The prior focused Linux
CTest pass remains separate evidence.

## Remaining gates and sequencing

1. Revalidate storage-level DB-apply/receipt interruption under supported
   filesystems and process-crash configurations. The current test interrupts
   before RocksDB's database-WAL sync delegates to its underlying file; it
   verifies process-crash transaction atomicity only. The three crash cases now
   pass on WSL `/tmp` (ext4) and `/mnt/f` (9p mount), but host reset, power loss,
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

`docs/architecture/ADR-sharding-peer-identity-genesis.md` was accepted as the
architectural contract by `@makr-code` on 2026-12-12. Its identity, fencing and
fail-closed boundaries are now approved for implementation. Do not bind the
resolver to the global server DB or claim ownership, coordinated snapshot,
production-wiring, or RAID completion before the implementation and evidence
gates below are satisfied.

## Snapshot gate implementation slice

Implement a local DB-checkpoint capture primitive before attempting activation:

- Require a healthy durable Raft journal, a positive committed index/term
  matching the retained entry or installed anchor, and a DB applied watermark
  with the same index, term, and configured database generation.
- The caller must bind the journal to this shard and supply a verified installed
  anchor; the helper cannot prove group ownership or complete DB/history consistency.
- Create a RocksDB checkpoint only at that exact watermark into a new,
  separate staging directory. A mismatch or precondition failure must not
  create a checkpoint or compact the Raft log.
- Restore the checkpoint into a separate test DB and verify the persisted
  watermark, entity/MVCC data, and 2PC receipt. A later live mutation must not
  appear in the staged checkpoint.
- Do not call this a coordinated recovery set or activate it: this slice does
  not capture the Raft snapshot file/anchor, decision-store extension, or
  participant recovery state, and it provides no cross-file activation decision.

The Developer LLM Wiki has no dedicated sharding module page; the source-backed
contracts remain in `src/sharding/API.md`, `ROADMAP.md`, and
`FUTURE_ENHANCEMENTS.md`. The required incremental Wiki sync on 2026-12-11
updated 18 changed sources, followed by two one-source refreshes; all three runs
reported zero validation findings.
The checkpoint implementation and expanded test source compiled using the
existing F:-drive Linux compile database. CMake regeneration on the source's
C: mount exceeded 16 minutes, and the complete GoogleTest binary could not be
linked because the existing build tree lacks four module libraries. A
temporary F:-drive runtime smoke test passed capture, restore, entity and
watermark checks, plus rejection of a volatile Raft log. This was the status
before the subsequent Windows Debug validation below; it no longer describes
the current execution evidence.

On 2026-12-11, the Windows Debug target was built at
`F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-isolated` and the
registered `RaftDbStateMachineTests` CTest passed (1/1, 49.23 seconds). This
executes the full 105-case GoogleTest binary, including
`CheckpointCapturesExactCommittedBoundaryAndRestoresTwoPhaseCommitState` and
`CheckpointRejectsInvalidBoundaryAndDoesNotReplaceExistingDestination`. The
first full run exposed a stale expectation that a committed PUT repairs a
structurally malformed preimage. The test now verifies the existing
fail-closed index contract: apply is rejected, the original corrupt bytes are
preserved, and the DB watermark stays at index/term zero. The rebuilt target
and complete registered suite then passed. This is local checkpoint/apply
evidence only; it does not establish coordinated recovery, cross-process
activation, power-loss durability, or RAID readiness.

The registered Windows Debug `RecoverySetActivationJournalTests` CTest then
passed on 2026-12-11 (1/1, 1.40 seconds; 7 GoogleTest cases). A prior direct
run of the current executable also passed 7/7. This is local selector evidence
only, not coordinated activation or recovery evidence.

## Non-Windows state-machine suite revalidation attempt (2026-12-11)

The strict-batch suite was retried in WSL2 using the F:-drive build tree:

`wsl.exe bash -lc "cmake --build /mnt/f/ThemisDB/build-community-debug-grpc-tests --target test_raft_db_state_machine --parallel 8"`

The build triggered CMake regeneration against the source tree on C:. It had
not completed after 17 minutes and was stopped; the state-machine target did
not build and no Linux tests ran. No non-Windows pass is claimed. The build tree
is on F:, but the configure still scans the C:-drive source; a future attempt
needs a way to avoid or resolve that regeneration bottleneck before it can
provide Linux validation.

After CMake regeneration completed, a separate target build was attempted in
the same F:-drive WSL tree. It reached 808/1038 Ninja actions, but the
`test_shard_transfer_grpc` binary was not produced and no CTest ran. A separate
`module_llm_test_skill_registry_focused` Ninja job was concurrently using this
tree and archiving `libthemis_llm.a` over the WSL 9p mount. The peer-target
attempt was stopped to avoid further interference. No result from this run is
counted; the F:-drive tree must be treated as shared until the other job exits.
The host's Ubuntu WSL2 distribution stores its `ext4.vhdx` under C:, while
`/mnt/f` is the 9p mount. Building under the current distro's `/home` would
therefore not satisfy the F:-only artifact requirement. A 9p-avoiding Linux
build would require a separate WSL distribution whose VHDX is stored on F:, or
another verified F:-backed native Linux filesystem. No distribution or mount
was created or modified while the shared Linux job was active.
On 2026-12-11, the Windows Debug `CrossShardTransactionFocusedTests` CTest
passed (1/1, 9.57 seconds). The W2-S04 unit suite uses a `FakeConsensusModule`
and in-process RPC responses; it covers coordinator preconditions and local
recovery snapshots, not real transport, Raft quorum, DB apply, or multi-process
recovery.

## Coordinated snapshot source trace (2026-12-11)

The next recovery-set gate is not safe to implement as a sequence of the
existing component calls:

- `RaftSnapshotManager::createAndInstallImpl()` durably publishes the Raft
  snapshot file before compacting the journal. If compaction fails, the file
  can remain present but unactivated; the journal boundary is authoritative.
- `RaftDbStateMachine::createCheckpointAtRaftBoundary()` creates a separate
  local RocksDB checkpoint and explicitly leaves coordination with DB writers,
  Raft compaction, and destination reservation to its caller.
- `ShardRpcServer::InstallRaftSnapshot()` installs the transferred snapshot
  file before invoking the configured application installer. If the callback
  fails or throws, the server checks that Raft index/term metadata did not
  change; it cannot detect or roll back database or participant mutations made
  by that callback.
- `RaftConsensus::restoreCommittedEntryConsumerSnapshot()` restores consumer
  extensions sequentially. If a later consumer fails, earlier consumer side
  effects are not rolled back. `RaftShardManager::restoreActiveTwoPhaseCommitDecisionStores()`
  is another separate post-install operation that can fail.

These call paths establish component-level persistence, not a transaction over
DB/index contents, Raft anchor, decision state, and participant recovery state.
The accepted peer-identity/genesis ADR intentionally leaves the concrete
snapshot format, capture boundary, activation protocol, anti-rollback witness,
and repair procedure as implementation gates requiring separate evidence and
sign-off before production use. Do not add a success-shaped installer or infer
rollback safety from unchanged Raft metadata.

Implementation prerequisite: review and approve the activation contract,
including the durable single-decision format, storage durability barriers,
staging/retention rules, participant WAL boundary, and startup selection rules.
After that decision, implement a recovery-set manifest and installer that
validates every component before publication; failure injection must prove that
crashes before publication select the complete old set or remain blocked, and
crashes after publication select the complete new set or remain blocked.
Until the contract is approved, keep this gate open and the production Raft
feature fail-closed.

## Activation-journal feasibility notes (2026-12-11)

`themis::WALStorage` is a possible durability primitive, not an already
approved activation protocol. It provides sequenced CRC-protected records,
exclusive directory ownership, strict recovery, and configurable per-append
fsync. However, incomplete-tail rejection defaults off, and its own contract
does not claim power-loss durability for a newly created segment's directory
entry on Windows. Any activation design using it must select strict recovery,
reject ambiguous tails, establish the staged-set durability before publishing
the decision, and state the supported filesystem/platform guarantee precisely.

The participant WAL also cannot currently be truncated at a checkpoint:
`WALManager::truncate()` rejects destructive truncation without a verified
durable snapshot manifest. Recovery callbacks receive each `WALEntry` with its
LSN, but the participant records do not bind PREPARE/COMMIT lifecycle state to
a Raft apply index. A recovery set therefore needs either a full participant
WAL generation or a reviewed boundary protocol that can safely pair participant
state with the DB/Raft boundary; copying only the in-memory transaction map is
not sufficient.

These constraints narrow the design work but do not select a durability
protocol. In particular, process-crash atomicity, host/power-loss durability,
Windows directory-entry durability, and cross-volume ordering must remain
separate claims with separate evidence.

## Bounded implementation slice: local activation journal (2026-12-11)

The next code slice is limited to a local, append-only activation selector; it
does not implement the cross-component capture/restore coordinator or close
the coordinated-recovery gate. The selector records one complete-set manifest
scoped to the configured Raft group and DB generation. Each manifest must name
the DB/index checkpoint, Raft snapshot, 2PC decision state, and participant
recovery state, bind the DB watermark index/term to the Raft boundary, and
record the watermark command digest. Artifact paths are immutable and carry
SHA-256 digests. Files and
directory trees are revalidated before publication and when the selected set
is read.

The journal must use `WALStorage` strict recovery, `reject_incomplete_tail`,
and synchronous append; it must never checkpoint/delete activation history.
Only a strictly newer activation epoch and Raft boundary may be published.
After a successful append, the latest record is authoritative. If its artifact
set is missing or differs from its recorded digests, startup/read must fail
closed rather than fall back to an older record. If append durability is
uncertain, the instance must reject further publication until strict reopen
determines the durable prefix.

Caller contract: all staged files, directory contents, and their parent
directory entries must be made durable before the activation append; staged
artifacts must remain immutable and retained while selected. This primitive
can verify bytes and persist the selector, but cannot prove that a caller
performed those barriers or that several storage devices share a durability
domain. In particular, it does not upgrade `WALStorage`'s Windows
power-loss/directory-entry guarantee. Claims remain limited to the tested
process-crash/filesystem configuration.

Focused tests must cover first activation, strict close/reopen, immutable-set
verification, monotonic boundary rejection, path/digest rejection, corrupt or
incomplete journal tails, and no fallback when the latest selected artifacts
are damaged. The public docs and roadmap must continue to label the overall
DB/Raft/2PC recovery and RAID gate open until a production coordinator, startup
selector, crash injection across all components, and approved ownership/
identity ADR exist.
