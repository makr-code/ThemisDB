---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-31
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References:
  - ../../include/sharding/sharding_api_contract.h
  - ../../include/sharding/consistent_hash.h
  - ../../include/storage/mvcc_store.h
  - ../../include/storage/rocksdb_wrapper.h
  - ../../include/sharding/epoch_fencing.h
  - ../../include/sharding/raft_consensus.h
  - ../../include/sharding/raft_shard_manager.h
  - ../../include/sharding/raft_state.h
  - ../../include/sharding/raft_db_state_machine.h
  - ../../include/sharding/recovery_set_activation_journal.h
  - ../../src/sharding/recovery_set_activation_journal.cpp
  - ../../include/sharding/raft_two_phase_commit_decision_store.h

  - ../../include/sharding/two_phase_commit_coordinator.h
  - ../../audit/ADR_DIS-05_CANONICAL_2PC_COORDINATOR.md
  - ../../include/sharding/two_phase_commit_participant.h
  - ../../include/sharding/shard_rpc_client.h
  - ../../include/sharding/shard_rpc_client_adapter.h
  - ../../include/sharding/auto_rebalancer.h
  - ../../include/sharding/shard_transfer_executor.h
  - ../../include/sharding/shard_transfer_store.h
  - ../../include/sharding/data_migrator.h
  - ../../include/sharding/distributed_transaction.h
  - ../../include/sharding/cross_shard_transaction.h
  - ../../src/sharding/epoch_fencing.cpp
  - ../../src/sharding/raft_consensus.cpp
  - ../../src/sharding/raft_shard_manager.cpp
  - ../../src/sharding/raft_state.cpp
  - ../../src/sharding/raft_db_state_machine.cpp
  - ../../src/main_server.cpp
  - ../../src/sharding/admin_operations.cpp
  - ../../src/sharding/auto_rebalancer.cpp
  - ../../src/sharding/data_migrator.cpp
  - ../../src/sharding/shard_transfer_store.cpp
  - ../../src/sharding/shard_rpc_server.cpp
  - ../../src/sharding/consistent_hash.cpp
  - ../../src/storage/mvcc_store.cpp
  - ../../src/sharding/two_phase_commit_coordinator.cpp
  - ../../src/sharding/raft_two_phase_commit_decision_store.cpp
  - ../../src/sharding/two_phase_commit_participant.cpp
  - ../../src/sharding/shard_rpc_client.cpp
  - ../../src/sharding/distributed_transaction.cpp
  - ../../src/sharding/cross_shard_transaction.cpp
  - ../../tests/test_epoch_fencing.cpp
  - ../../tests/test_two_phase_commit.cpp
  - ../../tests/sharding/test_dis03_routing_contract_focused.cpp
  - ../../tests/sharding/test_raft_db_state_machine.cpp
  - ../../tests/sharding/test_recovery_set_activation_journal.cpp
  - ../../tests/storage/test_mvcc_range_export.cpp
  - ../../tests/sharding/CMakeLists.txt
  - ../../benchmarks/sharding/CMakeLists.txt
  - ../../docker/hyperscaler/docker-compose.hyperscaler-sharding.yml
  - ../../deployment/kubernetes/crds/themisdb.vcc.io_themisdbs.yaml
  - https://raft.github.io/raft.pdf
  - https://spec.torproject.org/dir-spec/index.html
  - https://bittorrent.org/beps/bep_0005.html
Related_Issue: "#7381"
Related_Milestone: DOC-WEEKLY-2026-W48
---

> Exact model backend not verifiable from final document text alone.

# Sharding Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->
<!-- Rollout Plan: ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §4 (Phase C), §7 (risk) -->
<!-- Issue Link: makr-code/ThemisDB#5620 (development status snapshot) -->

## Current Status

On 2026-12-08, tenant-bound LoRA training HTTP admission is not itself a shard
distribution capability. The process host now captures only MVCC snapshots and
signs admitted artifacts; no `RaftShardManager` LoRA publish/activate API, Blob
transfer authorization or cross-node runtime reconciler is production-wired.
The existing `AdapterManifestStateMachine` and manifest RPC remain local,
tested components. `TransferBlob`/`VerifyBlob` and cross-shard owner fencing
remain blocked until independently committed membership and source/target
authority are available.

On 2026-12-08, election, proposal-acknowledgement, and replica-health quorum
checks now evaluate distinct voter-ID sets through `RaftConfiguration` rather
than scalar counts. Runtime evaluation is still constructed from the
caller-supplied stable voter list; joint rules are not activated by committed
Raft entries. Direct replacement remains disabled, and durable configuration
replay, learner catch-up, and replica-state reconciliation are open.

On 2026-12-08, `RaftShardManager` gained a manifest publish apply proof that
requires local leadership/quorum, proposes the strict manifest codec, and waits
for the registered adapter-manifest consumer cursor to match the committed
index/term. This proves local commit/apply plumbing only; it does not grant
publisher authority, transfer CAS bytes or activate replicas.
The focused Windows snapshot-before-suffix startup test now also exercises
`proposeAndVerifyAdapterManifest()` after leader election and passed.
Manifest-consumer resolution is validated before Raft construction/start and
before one-shot genesis permission consumption. The manager generates the
apply/snapshot consumer from the exact resolved state machine; callers must
provide its delegated prefix and must not register a second manifest consumer.
Null/throwing resolvers, missing prefix, and conflicting explicit registration
fail without a partially registered shard. This closes the local resolver /
consumer identity gap only; it does not provide authorization or membership.
The resolver's state machine must also report the exact requested shard ID;
mismatches fail before Raft startup or replay.
The Windows `test_raft_db_state_machine` startup/manifest filter passes 22/22,
including resolver-created apply/snapshot binding and rejection of duplicate
consumer configuration. A wrong-shard resolver rejection is covered alongside
the other focused startup cases.

### Raft proposal and follower-prefix recovery (2026-11-22)

An uncommitted tail is preserved on quorum failure without blocking all later
proposal attempts. Each proposal invocation appends a distinct current-term
entry after the retained prefix, including repeated identical command bytes;
the API has no request-ID/idempotency contract, so retries have at-least-once
semantics. A new current-term entry can commit the retained prefix after quorum
durably acknowledges through it. Proposal replication and production
AppendEntries heartbeats use tracked follower `next_index` and bounded batches
(256 entries, 1 MiB per command, 3 MiB aggregate); rejection backs up progress
for a later retry. The leader still commits only after verified durable
acknowledgements, and does not truncate its uncommitted entries. Followers that
fall behind compaction can now receive a bounded, mTLS-authenticated
`InstallRaftSnapshot` stream. `RaftShardManager` can trigger installation at the
tracked peer boundary and then resume AppendEntries. Snapshot transport checks
the source term against the sender's journal boundary before opening the stream;
the changed C++ client signature requires callers to pass that term and rebuild.
On 2026-11-28, an isolated Windows MSVC build of the changed RPC client, shard
manager and persistence test source, linked against existing Release archives,
passed 62 persistence cases. The registered source-term rejection and Windows
mTLS loopback cases each passed five repetitions: a mismatched term did not
install a file or change the follower, and a matching snapshot installed
successfully. They used the real gRPC transport and a test-only journal
installer, not a production DB/2PC snapshot restore. The isolated test was
compiled with the new gRPC test definition explicitly. The subsequent modular
Windows MSVC Release build and strict CTest verified CMake registration and
passed 62 persistence, 28 adapter, 12 DB state-machine, and 94 two-phase
commit cases, including both registered snapshot-transport tests.
On 2026-12-07, the Windows Debug preset configured successfully and the
`test_raft_db_state_machine` target built successfully. The direct executable
run passed all 88 tests from 3 suites, including the snapshot-before-suffix
startup replay, MVCC identity-conflict rollback, and shared-RocksDB-wrapper
ownership rejection regressions. The CMake Tools CTest wrapper could not set
or retain an active configure preset and reported a generic build error; this
94/94 result is direct GTest evidence, not CTest evidence or a distributed
process-crash result.
An earlier concurrent run failed one existing follower-ACK timing
case; it passed five isolated repetitions and the subsequent full isolated
run. That Windows run did not cover Linux mTLS integration or multi-process
recovery.
Focused Linux gRPC coverage now also includes a manager-driven lagging-follower
path (`RaftPeerGrpc.LaggingFollowerInstallsBoundedSnapshotAndResumesAppendEntries`)
that wires bounded snapshot streaming (`max_raft_snapshot_bytes`) through
`RaftShardManager` and verifies resume of authenticated AppendEntries after the
snapshot boundary is installed. After a restart, a failed transport call only
affects peer health; an actual AppendEntries rejection can move `next_index`
behind compaction. Concurrent heartbeat and proposal paths share one in-flight
snapshot install per peer and recheck progress before starting another stream.
On 2026-12-06, the Linux Debug regression passed 5/5 isolated runs, and strict
`ShardTransferGrpcTests` passed 1/1 (10/10 GoogleTest cases). The fixture
verifies the durable Raft anchor and resumed quorum writes over mTLS, not
production DB/2PC snapshot activation or its crash recovery.
Snapshot transfer validation now also rejects decoded payloads above
`RaftSnapshotManager::Config::max_uncompressed_snapshot_bytes` before accepting
the snapshot for activation. The install RPC additionally treats a failing
application installer that mutates Raft boundary/term as data loss rather than
an ordinary precondition failure.
The manager now tracks
factory-created live 2PC stores weakly and provides
`restoreActiveTwoPhaseCommitDecisionStores()` to refresh them from the installed
snapshot extension after the journal anchor changes. A server-side application
installer must invoke this after durable journal installation and coordinate it
with application-state activation; absent or incomplete callbacks fail closed.
The helper does not provide crash-atomic application-state activation.
`ShardRaftInfo::last_applied` remains unavailable unless the manager is given an
initialized or snapshot-restored DB state machine; only then does it report the
durable database watermark, and it must equal the committed index before the
replica is healthy. This opt-in manager wiring does not establish a coordinated
application snapshot boundary by itself.
Production also requires a shard state-machine apply path that binds the DB
generation to its Raft index and term before snapshot creation or activation.
An isolated `RaftDbStateMachine` primitive now atomically applies versioned
entity PUT/DELETE commands, secondary-index changes, and the `(generation,
index, term)` watermark in a synchronous-WAL transaction. It validates
`themisdb.2pc.decision.v1` entries against the configured group and treats a
valid decision as a DB no-op while advancing the DB watermark across that shared
Raft index; malformed, foreign-group, and unsupported commands fail closed. It
initializes only an empty database and rejects generation mismatches, log gaps,
regressing terms, and conflicting replays. Its committed-prefix drain applies
only through the Raft log's current commit index and resumes from the persisted
DB watermark if an entry fails. This command validation does not apply the
separate 2PC decision-store projection. An optional
`RaftShardManager::Config::raft_db_state_machine_resolver` now connects this
drain to manager-created Raft groups: initialization validates the persisted
watermark and replays the committed prefix before startup, leaders apply after
durable quorum commit, and followers apply before a successful AppendEntries
acknowledgement. Apply failure withholds the follower ACK; leader apply failure
sets the node read-only because the entry may already be committed. The manager
reports the database watermark as `last_applied` and marks a lagging or unreadable
DB state machine unhealthy. Replay checks the nonzero watermark's term and
command digest against the retained log entry even when caught up. Missing or
compacted boundaries fail closed until coordinated snapshot proof is implemented;
matching the last entry alone does not establish full DB/history consistency.
Implemented local batch-apply foundation: `themisdb.db.2pc-batch.v1` records a
coordinator/transaction receipt with positive commit timestamp and canonical
full payload, atomically with ordered PUT/DELETE index mutations and the DB
watermark. An identical receipt at a later committed Raft index advances the
watermark without repeating mutations; conflicting timestamp or payload fails
closed. The batch is capped at 1,024 operations and the existing 1 MiB Raft
command limit, rejects duplicate JSON fields and duplicate targets, and rejects
table/key components containing the `:` key-schema separator. The timestamp is
receipt/identity data and is converted exactly to HLC for an identity-bearing
primary MVCC-v2 version or tombstone in the same transaction. This is only
primary history:
there are no v2 snapshot reads or versioned secondary-index mutations, and it
does not prove global MVCC or end-to-end 2PC.
This manager-level DB apply/replay capability is
implemented and opt-in, but production resolver wiring is blocked by the
missing durable ownership mapping between each shard group and its distinct
database, including a stable generation lifecycle. The server opens one
RocksDB at `db_path` and one `SecondaryIndexManager` for that same DB; its
sharding startup path handles shard IDs and metrics but does not start a Raft
manager or configure a DB resolver. Do not bind a resolver to the global DB,
which could mix independent shard groups and their watermarks. Safe wiring
requires durable per-shard DB mapping with stable generation identity,
committed-prefix startup replay, and readiness gating until recovery completes.
Secondary-index metadata is now owned by each `RocksDBWrapper`, with shared
invalidation among its managers and cache clearing on close. A generation check
prevents invalidated scans from repopulating the cache. Index schema changes
must still be externally serialized with writes and transactions; this change
does not make concurrent schema changes safe. Focused in-process tests cover
different same-table unique schemas, direct and transactional writes, schema
discovery, move and reopen. A three-replica in-process test uses separate DB roots
and identical manually provisioned indexes, and covers quorum loss, catch-up,
and reopening one replica; it does not prove schema isolation, authenticated
transport, or process-crash recovery.
The Raft DB state-machine constructor rejects an index manager bound to a
different wrapper before any DB operation. Secondary-index batch and transaction
PUT/DELETE reject foreign handles before staging mutations. This object-identity
check does not establish durable shard ownership or a database-generation mapping.
`RaftShardManager` now also rejects the exact `RocksDBWrapper` object when it is
already retained for another active group in that manager, before constructing
the new Raft instance, watermark validation, or replay.
`ManagerRejectsSharedRocksDbWrapperAcrossGroups` seeds a valid second-group
watermark to verify that this rejection is the ownership guard, not a
missing-watermark failure. The manager also rejects separate wrapper objects
with the same normalized DB path and reuse of one database generation across
different active Raft groups. These process-local composition guards do not
detect cross-process reuse or volume aliases outside their manager; they do
not satisfy Phase D ownership acceptance.
The manager also resolves and reserves normalized Raft journal paths per group.
It rejects a shared file-backed journal before constructing the second group
and keeps a group's path assignment for the manager lifetime, including after
removal. This prevents accidental same-manager log sharing but is not a durable
cluster-wide mapping or protection against another process/host reusing the
path. Production DB ownership and readiness gates remain open.
On 2026-12-08, Windows Debug
`SeparateGroupsPreserveDatabaseAndJournalIdentityAcrossManagerRestart` passed.
It closes and reopens two distinct RocksDB roots, reconstructs the manager from
the same per-group journal assignments, and verifies both groups' entity data,
2PC receipts, generations and applied watermarks after startup replay. This
remains single-process recovery evidence; it does not simulate process death,
test distributed peers, or close the durable ownership-authority gate.
`RocksDBWrapper::open()` now acquires a permanent,
`.themis-rocksdb.lock` file lease before listing or opening RocksDB column
families. The RAII lease is retained for the complete wrapper lifetime and
released on close, failed open or process death. On 2026-12-07 Windows Debug,
the direct ownership regressions passed 4/4, including same-process second
wrapper rejection. A separate Windows process harness proved cross-process
second-holder rejection and lease release after both graceful close and
hard termination. The complete `test_raft_db_state_machine` executable passed
94/94 tests. This does not establish volume aliases, network mounts or
cluster-wide assignment authority.
Coordinated DB/Raft/2PC snapshot activation, crash-atomic recovery,
multi-process recovery evidence, and RAID/Raft writes remain open; the
`enable_raft_consensus` gate stays fail-closed.
A source scan found no production `RaftDbStateMachine` construction or
`TwoPhaseCommitParticipant` Apply-Callback wiring in `src/main_server.cpp`
or normal server modules. The Raft DB resolver and Participant callback remain
opt-in composition seams; they do not become a production bridge by source
presence alone.
On 2026-12-11, the Windows Debug `CrossShardTransactionFocusedTests` CTest
passed (1/1, 9.57 seconds). This W2-S04 unit suite uses `FakeConsensusModule`
and in-process RPC responses to exercise coordinator preconditions and local
recovery snapshots; it is not evidence of real transport, Raft quorum, DB
apply, multi-process recovery, or RAID writes.
The batch contract's additional open gates are:

- [ ] Wire Participant/server COMMIT data to the batch command without changing
  the authoritative Participant/WAL decision contract.
- [x] Prove follower restart replay after SIGKILL following durable Raft commit
  index persistence and before the committed batch reaches RocksDB.
- [ ] Complete the process-crash matrix for DB batch/receipt persistence and
  Participant COMMIT WAL integration. It must cover both crash windows around
  terminal participant `COMMIT_TX`: after durable DB apply/receipt but before
  the participant record, and after the participant record but before the RPC
  response. Recovery must preserve the receipt and MVCC state; the first retry
  may advance the DB watermark through an identical Raft apply, while the
  already-committed participant retry must not append another apply. The
  focused Linux test also interrupts the RocksDB transaction before its WAL
  `Sync`/`Fsync` call delegates to the underlying file, then verifies that
  recovery observes either the complete old batch state or the complete new
  batch state. This is process-crash evidence, not host/power-loss evidence;
  the broader crash matrix remains open.
- [~] Define and test a coordinated snapshot boundary containing receipt state,
  application DB state, and the matching Raft watermark; a Raft index/term pair
  alone is insufficient.
  - The local DB checkpoint primitive is a staging component only; the Raft
    snapshot, decision extension, participant recovery state, and one durable
    activation decision are still required.
- [ ] Revalidate the strict batch suite on supported non-Windows platforms.

For the Linux Participant-Crash gate, portable
`CMakePresets.json` provides `community-debug-grpc-tests`; the ignored local
`CMakeUserPresets.json` adds `community-debug-grpc-tests-fdrive`, writing the
WSL build under `/mnt/f/ThemisDB/build-community-debug-grpc-tests`. Configure
completed, and the focused target built (1213/1213 actions); after correcting
the test harness's coordinator-WAL lock race, the incremental rebuild passed
(2/2 actions). `ctest --preset community-debug-grpc-tests-fdrive` passed
`TwoPhaseCommitParticipantRaftDbCrashRecoveryTests` (1/1, 19.33 seconds) on
2026-12-10. This is evidence for this crash boundary only; the wider process
crash matrix and other production-readiness gates remain open.

On 2026-12-10, the focused process test was extended to crash after durable
participant `COMMIT_TX` but before the RPC response. The first combined run
exposed missing genesis initialization in the new test mode; the harness now
initializes its fresh DB before starting Raft. The F:-drive rebuild completed
(845/845 actions; then 2/2 for the harness correction). The expanded
`TwoPhaseCommitParticipantRaftDbCrashRecoveryTests` passed once (1/1, 31.16
seconds) and in three consecutive repeats (3/3, 98.31 seconds). The pre-WAL
crash case verifies idempotent Raft DB replay with watermark advancement; the
post-WAL lost-response case verifies the participant retry adds neither a
second COMMIT record nor another DB apply, preserving receipt, watermark,
entity, and MVCC version. The broader process-crash matrix remains open.

On 2026-12-10, the same Linux process harness added an interruption at the
RocksDB transaction publication boundary. A test-only `Env`/`WritableFile`
wrapper pauses on the database WAL's first synchronous `Sync`/`Fsync` after
the 2PC apply callback starts, before forwarding that call to RocksDB's
underlying file. The participant is SIGKILLed there; after reopen, receipt,
entity, primary MVCC version and DB watermark must describe either the whole
pre-apply state or the whole committed batch, never a partial combination.
Coordinator COMMIT redrive then completes the participant decision and the
database watermark advances. The focused CTest passed all three registered
crash cases once (1/1 CTest, 32.46 seconds); the new storage-publication case
also passed three direct GTest repetitions. This controlled process interruption
does not simulate loss of the host or OS page cache, so it does not establish
power-failure durability.
On 2026-12-10, all three Participant DB/receipt crash cases were rerun from the
same F:-drive Linux executable with fixture directories on both WSL `/mnt/f`
(9p-mounted) and `/tmp` (ext4): 3/3 passed on each path (81.689 s and
11.027 s, respectively). These direct GoogleTest runs compare process-crash
recovery on the two mounted filesystems only; they do not establish device,
host-reset, or page-cache-loss durability. The CMake Tools CTest attempt used
the active Windows profile and failed before test execution on the unrelated
`src/tensor/adapter_repository.cpp:561` `string_view`-to-`string` compile
error, so these reruns are not new CTest evidence.

On 2026-12-11, `RaftDbStateMachine::createCheckpointAtRaftBoundary()` was added
to capture a local RocksDB checkpoint only when a healthy durable journal's
committed entry (or
installed anchor) matches the requested term and the persisted DB watermark
matches the same index, term, and configured generation. Retained entries must
also match the watermark command digest. The added focused test asserts the
watermark, 2PC receipt, primary MVCC version, secondary-index entry, and
exclusion of a later live write. This is only DB staging; coordinated Raft
snapshot/decision/participant state capture, activation, and crash-atomic
recovery remain open. The caller must bind the log to this group and provide a
verified installed anchor; the helper does not establish ownership or
complete DB/history consistency. On 2026-12-11, both changed C++ translation
units compiled in the F:-drive Linux build context. The expanded GoogleTest
binary could not be linked because this build tree lacks
`libthemis_network.a`, `libthemis_content.so`, `libthemis_ingestion.so`, and
`libthemis_training.a`; CMake regeneration on the source's C: mount exceeded
16 minutes. A narrow F:-drive runtime smoke binary passed checkpoint capture,
restore, watermark/entity validation, and volatile-journal rejection. The
initial Linux build attempt did not execute the receipt/MVCC/index assertions.
This was superseded by the Windows Debug validation on 2026-12-11: the target
rebuilt at `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-isolated` and
the registered `RaftDbStateMachineTests` CTest passed (1/1, 49.23 seconds;
105 GoogleTest cases). That run executed the checkpoint receipt, primary MVCC,
secondary-index, exact-watermark, and post-checkpoint-write-exclusion checks.
The suite also verifies that a malformed entity preimage is rejected without
changing the corrupt bytes or advancing the watermark. This is local Windows
Debug evidence only; it does not establish coordinated recovery, process-crash
activation, or host/power-loss durability.
The planned non-Windows strict-batch revalidation was retried on 2026-12-11
using the F:-drive WSL2 build tree
`F:\ThemisDB\build-community-debug-grpc-tests`. The command
`cmake --build /mnt/f/ThemisDB/build-community-debug-grpc-tests --target test_raft_db_state_machine --parallel 8`
entered CMake regeneration against the C:-drive source tree and had not
completed after 17 minutes; the build was stopped. The target did not build and
no Linux tests ran, so non-Windows validation remains open.
After that reconfigure completed, a subsequent target-build attempt reached
808/1038 Ninja actions but did not produce the peer-test binary or run CTest.
The same F:-drive WSL tree was also being used by a separate
`module_llm_test_skill_registry_focused` Ninja job, which was archiving
`libthemis_llm.a` through the 9p mount. The peer-target attempt was stopped to
avoid further shared-build-tree interference; no result from that run is
counted. Linux validation remains open.

The local `RecoverySetActivationJournal` adds a strict, append-only selector
for a fully staged set, with path-bound SHA-256 validation, monotonic activation
epochs/Raft boundaries, declared DB watermark-to-Raft-boundary matching, and no
fallback when the selected artifacts are damaged. It does not parse the
checkpoint to prove the watermark matches its contents. It is not wired to
snapshot capture/installation, participant or DB startup selection, or
readiness. The coordinated recovery boundary and crash-atomic activation item
above remain open; process-crash tests of this
local primitive do not establish host/power-loss or cross-device durability.
On 2026-12-11, the registered Windows Debug `RecoverySetActivationJournalTests`
CTest passed (1/1, 1.40 seconds; 7 GoogleTest cases), including strict
reopen/hash validation, non-monotonic activation rejection, Windows path-alias
rejection, damaged-set fail-closed behavior, and incomplete-tail rejection.
This validates only the local selector.

On 2026-12-05, Windows Release strict `RaftDbStateMachineTests` passed in
43.23 seconds. The focused result covers local real-RocksDB apply, reopen,
rollback, canonical retry and receipt conflicts, not the open gates above.
The current source adds exact primary-version/tombstone persistence, replay,
rollback and same-timestamp identity-conflict assertions. On 2026-12-07 the
Windows Debug target built successfully and the direct executable passed 94/94
tests across 3 suites, including these MVCC assertions and the ownership guards.
This is direct GTest evidence, not CTest or distributed process-crash evidence.
The CMake Tools CTest wrapper still could not retain an active configure preset
and did not provide CTest evidence.
The Linux three-process `RaftDbPeerGrpc.ThreeProcessDbApplyQuorumLossAndStartupReplay`
source now also applies one timestamped 2PC batch and checks its primary v2
version after replica reopen and committed-prefix replay. On 2026-12-08, an
isolated WSL2 Linux Debug diagnostic/system-package build of the registered
`test_shard_transfer_grpc` target succeeded. Strict CTest
`RaftDbPeerGrpcTests` passed 1/1 (8.42 seconds), executing this exact
three-process case. It covers mTLS, separate process-local DBs and journals,
quorum loss, startup replay and primary v2 version verification after reopen.
Replay starts from a deliberately restored closed genesis DB, not a proven
crash-atomic restore. This does not cover Participant COMMIT or a crash between
quorum commit and RocksDB apply; production wiring and durable ownership remain
open.
On 2026-12-08, the new registered Linux CTest
`RaftDbPeerCrashApplyRecoveryTests` passed (1/1, 4.72 seconds). Its three-process
case SIGKILLs a follower after its journal commit index is durable but before
the DB-apply callback proceeds. Before restart, it verifies the genesis
watermark, absent entity/version and absent 2PC receipt; after restart, the
same journal replays the batch and the test verifies entity, receipt, MVCC-v2
version and watermark. The combined strict CTest selection
`RaftDbPeerGrpcTests|RaftDbPeerCrashApplyRecoveryTests` passed 2/2 (10.85
seconds). The crash CTest also passed three consecutive
`--repeat until-fail:3` executions (3/3, 13.80 seconds). This closes only the
follower pre-apply replay case: it is not
Participant COMMIT/WAL crash recovery, a DB-apply interruption test,
coordinated snapshot activation, production server wiring, durable ownership,
or RAID evidence.
The opt-in `RaftShardManager` 2PC apply proof and
`TwoPhaseCommitParticipant` apply callback adapter are now source-implemented.
They return success only after quorum commit, matching DB watermark and
persistent receipt. Normal server composition, external callback lifetime,
multi-process crash recovery and the Linux 2PC/Raft E2E gate remain open.
The contract is confirmed in
[`2PC-to-MVCC commit-version contract`](../../audit/ADR_2PC_MVCC_COMMIT_VERSION.md).
The batch now stages primary MVCC-v2 versions, but versioned secondary-index
membership and timestamp-bounded primary/index reads remain unimplemented.
The proposal now also requires a durable history-completeness boundary: current
entity commands are not versioned and existing databases may have no v2
history, so bounded reads cannot fall back to current projections. Non-2PC
mutation timestamps, index-schema transitions, and approved bootstrap/cutover
and rollback behavior must be ratified before that read path is implemented.
One canonical operations schema must also be accepted by Participant PREPARE
producers before callback wiring.
It must also prove callback lifetime and stale-registration fencing across
`removeShard()`/reinitialization, and require independent quorum-commit plus a
durable matching receipt/application proof rather than Raft proposal success.
No always-false stub or E2E release gate is added.
Normal coordinator COMMIT is preflighted before BEGIN/PREPARE: without a
configured timestamp provider it fails without creating participant PREPARED
state. `prepare()` remains intentionally timestamp-independent so a separately
authoritative COMMIT can be supplied later. Once PREPARE exists, provider failure
or a nonpositive returned value leaves the transaction prepared/in-doubt and does
not issue an automatic ABORT.
The separate `DistributedTransactionManager` callback surface now carries the
durable optional COMMIT timestamp through local and remote Phase-2 dispatch and
recovery. Its combined process-crash regression verifies that the exact
persisted value reaches the participant after restart; missing, nonpositive, or
conflicting COMMIT timestamp history remains in-doubt. Once COMMIT WAL
persistence starts, append/flush uncertainty blocks ABORT and timestamp
replacement until complete restart recovery. ABORT never carries a timestamp.
No production `DistributedTransactionManager` configuration currently installs
the provider, and the generic core gRPC COMMIT bridge is deliberately
fail-closed until its request schema can transport the authoritative value;
positive deployable DTM COMMIT E2E is therefore not claimed.
No existing shared-domain mapping was established on 2026-12-05. Although a
nanosecond remainder fits numerically in the 20-bit HLC logical field, using it
there is not architecturally safe: local HLC counters and low Raft-index values
already occupy the same packed range without a source/domain discriminator.
For example, coordinator remainder 7, local HLC logical counter 7 and a
Raft-derived logical counter 7 in the same physical millisecond produce the
same packed `HLCTimestamp`. Legacy transactional MVCC APIs allocate their own
timestamps. The additive v2 API now stages an explicit timestamp and detects
same-key/timestamp identity conflicts in the caller transaction, and the 2PC
batch uses it for primary history; however, the secondary indexes have no
timestamped version contract yet. The confirmed contract is recorded in
[`../../audit/ADR_2PC_MVCC_COMMIT_VERSION.md`](../../audit/ADR_2PC_MVCC_COMMIT_VERSION.md).
This partial implementation does not yet enable production Participant wiring
or authorize a cutover. Before activation, implementation must complete source
identity, collision resolution, exact HLC conversion, transaction staging and
rollback, local-clock advancement, primary/index timestamp parity, snapshot
semantics and persisted-format migration. Tests must include cross-domain equal
timestamps, logical overflow, duplicate version staging, rollback, reopen, and
primary/index snapshot visibility.
The CrossShard coordinator persists its configured commit timestamp, the shard
gRPC `CommitRequest` carries it, and `TwoPhaseCommitParticipant` passes that
exact value to its apply callback. Missing, nonpositive or conflicting
timestamps fail closed at the relevant endpoint. Recovery reuses the durable
decision timestamp. `CommitTransactionV2` is now the only accepted timestamped
COMMIT method: the old endpoint is explicitly `UNIMPLEMENTED`, and an old
server cannot implement V2, so it also returns `UNIMPLEMENTED`. No negotiation
or fallback permits field-3 loss. The decision store still represents historical
timestamp-free records, but a first participant COMMIT no longer creates a local
timestamp and fails before COMMIT_INTENT, apply or lock release. Timestamp-omitting
participant calls are restricted to an existing persisted intent or terminal
COMMIT replay. Source inspection found
no production participant apply wiring in this repository, but cannot rule out
external consumers. Focused tests cover real mTLS, a single-voter durable
decision and coordinator/Raft/store reconstruction. Participant WAL recovery
also binds the exact timestamp before DB apply and rejects conflicting retries
after reconstruction, including failed-apply crash windows. The focused mTLS
test performs coordinator, Raft and participant object/WAL reconstruction in
one process; it does not establish multi-process production crash proof or a
production participant apply adapter.
The Windows Debug
`TwoPhaseCommitCoordinatorParticipantRaftApplyAndWalRecovery` regression now
also drives a real `TwoPhaseCommitCoordinator` and `TwoPhaseCommitParticipant`
through the opt-in Raft DB callback, verifies the receipt/watermark before
COMMITTED, and reopens the participant and coordinator WALs. This remains
in-process test composition: production server wiring, multi-process apply/crash
recovery, versioned secondary-index history and RAID/Raft integration remain
open.
Participant commit binding is persisted as shared-enum `COMMIT_INTENT` WAL
type 9 from an authoritative positive timestamp, and new participant
instances read and write under the exclusive `PARTICIPANT_2PC` domain.
Canonical rejects type 9, while Participant accepts only 5/6/7/8/9 so valid
historical participant PREPARE/COMMIT/ABORT records remain readable. The
historical overlap on 5/6/7/8 is not a persistent physical stream identity:
operators must still provide distinct WAL directories, and semantically foreign
history with only overlapping types cannot be inferred from type bytes alone.
Real close/reopen tests cover accepted participant history, canonical versus
participant exclusive types, and misconfigured directories. Executable
downgrade compatibility for old binaries remains **untested**; rollback requires
external offline fencing and reconciliation. No compatibility bypass is
provided.
Decision-log and snapshot decoding and coordinator WAL replay now reject
non-integer, nonpositive and out-of-range non-null timestamps before signed
conversion. Timestamp-free decisions remain permitted where already supported;
historical malformed records require operator reconciliation. Linux diagnostic
tests exercised persisted log, snapshot and WAL cases. A direct 2PC suite
passed 103 cases but exceeded the registered CTest's 90-second limit; a
subsequent registered run passed without changing that limit. The
distributed test target failed to link due to missing unrelated RAG symbols;
its timestamp WAL regression passed in a separately linked executable using
the real transaction and WAL implementations, not the registered target.
Participant COMMIT WAL replay also rejects a present invalid timestamp, while
retaining the existing unspecified value `0` for an absent field. Its
registered strict CTest passes with real WAL restart and Linux child-process
cases. Global transaction COMMIT replay now also rejects present malformed,
null or out-of-range timestamps and throws instead of reporting readiness;
a missing field retains the legacy `0` value.
Unified recovery reporting now catches coordinator exceptions and sets
`recovery_failed` and `ready_for_service=false`; a thrown recovery cannot be
silently converted into a ready startup report.
CrossShard recovery is documented for startup before admitting transactions.
An isolated probe showed that invoking it with an active PREPARED transaction
can send ABORT, and lifecycle recovery can classify an active 2PC transaction
as legacy. An isolated probe also showed that invoking `initialize()` with a
live PREPARED transaction can send ABORT before initialization fails. Neither
entry point enforces a shared admission and quiescence gate. A safe gate must
cover initialization, recovery, transaction admission, protocol drivers and
workers, preserve legacy-WAL and snapshot provenance, and not infer quiescence
solely from `running_`. A controlled probe observed a CrossShard worker still
running after the stop join timeout while recovery proceeded. The detached
joiner does not establish worker completion before destruction; the probe did
not demonstrate a use-after-free. Safe worker lifetime and drain remain
prerequisites. Online recovery is not supported by this evidence.
The Linux `RaftDbPeerGrpc.ThreeProcessDbApplyQuorumLossAndStartupReplay`
test combines mTLS, separate process-local DBs and journals, a quorum-committed
PUT, quorum loss and startup replay. A bounded test-only IPC reports each live
follower's DB watermark; the leader's normal replication reaches both without
a test-issued commit RPC. A closed DB is restored to genesis to exercise replay.
The automatic convergence variant passed five direct-source diagnostic runs
on 2026-11-29. An earlier manually driven variant passed an isolated CMake
adapter using the repository's registration and test-runner scripts. The adapter did
not validate the repository's normal target build. One restart-test failure was
reproduced when the isolated follower started a new election before a
same-term manual RPC. The test now delays that election, checks response terms
and verifies the persisted vote before and after restart; the restart filter
passed 10/10 and the transport filter 7/7 in the adapter before the later
convergence change. The two-process restart test exhibited the same race:
the follower persisted a higher term after its own election, while the
committed entry remained intact. The same test-only election delay and explicit
term/hard-state checks passed 15/15 direct-source runs. This is not evidence of a
crash between journal commit and DB apply, crash-atomic restore or production
startup and ownership.
An isolated strict Linux root-CMake configuration registered both CTests.
The normal target build timed out after 112/1365 actions on 2026-11-29; its
CTest attempts did not run test code because the binary was absent. That
frozen snapshot predates the later convergence and two-process test updates.
After copying the updated test source into that snapshot, the resumed build
failed in `http_server.cpp` on an incomplete `McpServer` type; it did not link
or rerun CTest. This failure is evidence for that older snapshot, not the
current server source.
The current `http_server.cpp` includes the fix from `c0d244ddaa` and compiled
in isolation with MCP disabled and WebSocket enabled. This does not establish a
successful Raft target link or CTest execution.
The older isolated root-CMake snapshot, with the server fix applied, later
built the Raft test target. Its registered DB CTest passed twice; the transport
CTest passed once and failed once when a leader election did not complete
within five seconds. The failure is under investigation. This snapshot does
not include the subsequent CRUD test changes.
The current three-process test adds create, update, delete and recreate with
follower entity, unique-index and watermark checks. Direct-source runs remained
intermittent (8/10 and 19/20, followed by 15/15). An isolated Linux root-CMake
Debug build of the current test target succeeded with system packages and
diagnostic dependency mode; both registered CTests passed twice. This is not a
strict production dependency build and does not resolve the earlier instability.
Test-only observations and local schema provisioning do not establish
production read consistency or replicated schema management.
An isolated manager-group diagnosis reproduced partition read-only state
blocking election after peer return three times using controlled in-process
callbacks. It did not exercise mTLS or independently electing peers. Resolve
this separately without weakening quorum or local-failure fencing, and verify
the recovery path with authenticated multi-process tests.
Another controlled diagnosis showed that a separately tracked non-voter could
make the health-based quorum estimate true after a voter became unreachable;
the subsequent proposal did not commit. Quorum and partition estimates now
count only configured voters and treat missing voter records as unreachable.
Focused isolated tests cover the correction; an estimate still does not prove
actual votes, durable acknowledgements or committed membership.
Configured voters initially report healthy without contact, and old success
does not establish current authority. An isolated two-term diagnosis
reproduced a stale leader's 2PC lookup reporting no decision after another
majority committed one. The diagnosis is not an mTLS E2E result. Multi-voter
decision lookup, writes and decision-snapshot capture/creation now throw until
a fresh quorum-bound authority mechanism is available; snapshot restore remains
available. This is an intentional availability and compatibility restriction.
An overstated AppendEntries ACK previously allowed a proposal beyond a
payload-limited batch to be counted as replicated. Consensus now bounds
successful ACKs to the sent prefix; focused tests reproduce the former
failure and cover genuine catch-up, empty heartbeats and conflict hints.
With the ACK and 2PC safety changes, an isolated root-CMake Debug build in
diagnostic dependency mode passed all five registered persistence, 2PC, DB,
transport and CRUD CTests once (78, 95, 30, 7 and 1 GTests respectively).
Earlier intermittent failures remain unresolved.
In a subsequent three-repeat run, the CRUD, 2PC, persistence and DB
state-machine CTests each passed three times. The transport CTest failed on
its second repetition because no follower election marker appeared after the
leader was killed; its remaining repetition was not run. Investigation found
one test-observation race: a follower could write its marker after its
individual wait ended while the test waited only on the other follower. The
test now polls both markers over the original combined 20-second budget.
Separate instrumented failures showed both survivors remaining candidates with
only self-votes, so the marker correction does not establish election
stability. A separate controlled durable-vote probe showed that a blocked
first peer delays the serial vote RPC to a reachable peer and the next
election attempt; whether this caused the observed split votes is not yet
established. A later instrumented mTLS failure instead showed both self-votes
finishing persistence after approximately 13.8 seconds and within four
microseconds of one another, before both peers rejected the other candidate;
RPCs to the killed peer took approximately three milliseconds. A successful
comparison had journal fsyncs up to 1.89 seconds and recovered after two split
votes. These observations identify correlated storage delays in that
environment, not their cause or a general production timing bound. A subsequent
syscall trace observed correlated 0.63-0.73 second journal-file fsyncs and a
1.30 second fsync on a separate file on the same WSL2 ext4 device. This does
not isolate ext4, virtual-device or host storage. The election timeout is
reset after self-vote persistence, but the state mutex remains held during
that persistence, delaying incoming vote handling.
In an uninstrumented diagnostic build the corrected crash test
passed 19 of 20 repetitions; the failure occurred before SIGKILL while waiting
for the initial elect-and-commit marker, with its cause undetermined. The
transport CTest passed three repetitions. The CRUD CTest failed once at node2
mTLS readiness before passing three retry repetitions; that failure also
remains undiagnosed. A subsequent uninstrumented direct CRUD run passed 20
repetitions; the test now includes peer endpoints and process exit status in
initial mTLS readiness failure messages to aid diagnosis. These results are
not a production release gate. A shorter election-timeout experiment did not
fix the failure and was reverted.
On 2026-11-30, the same diagnostic root-CMake build passed the registered 2PC
and CRUD CTests, but transport failed in
`ThreeProcessQuorumLossAndFollowerRestartPreserveDurablePrefix` with an
unhandled Raft RPC deadline. The test makes both vote and append RPCs with
the same deadline error, so the failing method and cause are unknown.
Thirty isolated focused repeats and three traced repeats passed; they do not
identify the cause or establish transport stability.
In a fresh isolated 20-repeat run, iteration 2 failed with gRPC
`Deadline Exceeded` in `ThreeProcessQuorumLossAndFollowerRestartPreserveDurablePrefix`
for the persisted proposal/replication phase. The direct source passed iteration
1 and no source change is justified by this result. The root cause may be RPC,
storage latency, peer readiness or election state; no phase-specific causal
trace is available. A later isolated build attempt hit an NTFS archive/I/O
failure for `libthemis_llm.a`, so a full CTest repetition was not completed.
An isolated Windows shutdown probe observed `stop()` and destruction returning
while controlled Raft callbacks remained blocked past the join deadline.
The probe did not execute a use-after-free. Safe worker lifetime, cancellation
and manager teardown remain open prerequisites for a read barrier.
An isolated Linux root-CMake Debug build of the updated persistence, 2PC and
gRPC test targets passed four CTests: 73 persistence, 94 2PC, seven transport
and one CRUD case. It used system packages and diagnostic dependency mode, not
the production dependency configuration.
The integrated Linux multi-process runtime gate remains open in
[#8348](https://github.com/makr-code/ThemisDB/issues/8348).
Multi-node commands above the transport's 1 MiB per-command limit are rejected
before the leader durably appends them.

`RaftDbStateMachine::getShardId()` is a documented const accessor for the
configured logical group ID; it does not prove database ownership or generation
identity. `RaftShardManager::initializeShard()` now rejects a resolver result
whose group ID differs from the requested shard ID, logs the explicit mismatch,
and does so before watermark validation or committed-prefix replay.
`ManagerRejectsStateMachineForDifferentGroupBeforeReplay` asserts that no Raft
instance is installed, no entity is mutated, and the watermark is unchanged.
The Windows Debug
build passed with
`cmake --build build-msvc-windows-debug --target test_raft_db_state_machine --parallel 2`;
`ctest --test-dir build-msvc-windows-debug -R '^RaftDbStateMachineTests$' --output-on-failure`
passed (1/1; `LastTest.log` records 11.78 seconds at 2026-11-27 10:09).
Separately, the CMake Tools build adapter returned code -1 with no output in
the benchmark configuration; CMake diagnostics reported no problems. This
adapter result is not a build success. These focused tests do not provide
multi-process recovery evidence, which remains open.

Focused source regressions cover quorum restoration with repeated identical
commands producing distinct entries, pre-append rejection of an oversized
multi-node command, advancing a retained prefix with a new term's command, and
durable follower catch-up. On 2026-11-26, the complete focused Raft persistence
and proposal-recovery suites passed three Linux diagnostic runs (42 tests per
run). Their test and required Raft translation units were freshly compiled and
linked without the existing core archive, using flags and dependencies from the
existing build configuration. This is not a fresh full CMake/CTest build or
multi-process recovery evidence; those gates remain open.

On the same date, all five `RaftPeerGrpc` tests passed once in a Linux
diagnostic executable, including the mTLS snapshot transfer and two- and
three-process restart/failover scenarios. The test and sixteen required
production translation units were freshly compiled without the existing core
archive. The linked shard protobuf archive was reused, but its generated files
matched the current schema and both archive objects matched fresh recompiles.
This is not a clean, registered CMake/CTest build or complete DB/2PC snapshot
activation evidence. Two earlier failover failures in a mixed-archive build
remain unexplained despite subsequent successful runs.

### Raft election transport seam (2026-11-20)

`RaftConsensus` now issues peer `VoteRequest`s through an optional callback,
retries elections after a candidate timeout, validates response identity/term,
and steps down on a higher-term response. Multi-node candidates and voters
require healthy durable journals; `RaftState::handleVoteRequest` also rejects
non-members and stale candidate logs before granting a durable vote. This is
enforced for direct `RaftState` multi-node election entry points as well.
`receiveVote` validates the originating election term and configured remote
voter while holding the state mutex through leader promotion; callers remain
responsible for peer authentication and response-term validation. Its new
required election-term argument is a C++ source/ABI incompatibility.
Follower transitions now ignore stale terms; heartbeat admission and higher
peer-term transitions validate configured remote membership atomically with
term/state updates and persist higher terms first. The caller must bind the
authenticated transport identity. A delayed vote response can still advance
the current term; multi-node response processing cannot advance it without a
healthy durable journal. An isolated Windows MSVC Release binary compiled the
current state, consensus and test sources against existing archives on
2026-11-28: 48 persistence, 28 adapter, 12 DB state-machine, 93 two-phase
commit, and 4 proposal-recovery cases passed. These are not clean CTest builds
or distributed evidence. Leader-side committed-apply and local persistence
failures now latch read-only for the consensus instance lifetime, independently
of transient partition status. Follower apply also blocks voting and elections
while pending, and failure latches later acknowledgements, votes, elections,
and `RaftState` snapshot installs. Follower AppendEntries apply/ACK is serialized; its
callback has no built-in deadline. The latches survive stop/start but are not
durable across instance reconstruction. A consensus-side failure also fences
Raft-state election, vote, AppendEntries acknowledgement, and snapshot-install
entry points. `RaftState::getLog()` is now read-only; removing its mutable
overload is a C++ source/ABI break and callers must migrate mutations to
state-owned operations and rebuild. Direct snapshot metadata updates and
compaction reject pending follower apply or a latched local failure, though
snapshot file creation can precede a rejected compaction. Snapshot publication
does not replace existing same-index files; matching valid local content is
reusable and conflicts fail. Directory ownership and retention across managers
still need external coordination. Recovery must use the journal boundary, and
coordinated crash-atomic activation remains open. In-flight proposals cannot
commit or report success after the leader latch is set, although previously appended or committed entries
remain indeterminate. A durable failure and recovery protocol remains open
before production activation. The changed `RaftState` and `RaftConsensus`
object layouts require C++ consumers to rebuild. On 2026-11-28,
the Windows MSVC modular Release build and strict CTest passed 53 persistence,
28 adapter, 12 DB state-machine, and 93 two-phase commit cases. The new
regressions cover heartbeat and partition updates after apply failure,
stop/start, partition-only recovery, and in-flight fencing, not restart recovery.
After follower fencing, the same Release targets and strict CTest passed 56
persistence, 28 adapter, 12 DB state-machine, and 93 two-phase commit cases.
The DB regression checks reconstruction and replay through the configured
manager, not process-crash or distributed recovery.
After extending the latch to Raft-state entry points, the same Release targets
and strict CTest passed 57 persistence, 28 adapter, 12 DB state-machine, and 93
two-phase commit cases, including concurrent leader-failure/follower-ACK fencing.
The read-only log and snapshot-mutation guards were validated with the same
four Release targets and strict CTest counts; two failure/pending-apply
regressions also passed ten repetitions each. Separate direct MSVC test runs
covered 24 Raft state, 18 shard-manager, and 4 WAL integration cases; the
legacy WAL fixture was syntax-checked, not run as a registered CTest target.
After no-replace snapshot publication and retry handling, the same Release
targets and strict CTest passed 60 persistence, 28 adapter, 12 DB state-machine,
and 93 two-phase commit cases. Five snapshot conflict, retry, and transfer tests
passed ten repetitions each on Windows. The POSIX no-replace path and
multi-process crash recovery were not validated by these runs.
This is
now wired to shard gRPC vote/append handlers with verified mTLS identity
bindings, five-second maximum deadlines, and explicit group resolution.
`RaftShardManager` installs peer callbacks only when a strict per-peer client
resolver is configured. Without it, multi-node elections remain unable to elect
a leader. At that checkpoint, focused source files compiled directly, but the
gRPC integration and multi-process behavior had not yet been runtime-validated;
see the newer diagnostic evidence above. See [API.md](API.md)
and the open integration boundary in
[`src/replication/ROADMAP.md`](../replication/ROADMAP.md#cross-layer-transaction-and-replication-boundary).

`RaftShardManager` now treats the manager key as the logical Raft group ID and
uses the nested `RaftConfig::node_id` field in `Config::raft_config` as the
local voting member. Existing configurations must set that ID; there is no
fallback from group ID to member identity.
Initialization rejects empty/duplicate memberships and groups that omit the
configured local node. This separates the RPC group-routing key from the mTLS
identity/member ID; the per-peer resolver now configures network callbacks.
`RaftConsensusAdapter::initialize()` now also rejects an empty local ID,
empty/duplicate membership vectors, blank member IDs, and lists missing the
local member. `RaftConfiguration` validates non-empty initial/joint/final sets
and rejects duplicate additions, absent removals, and removal of the final
voter without mutating its current state. `RaftState` also validates the
initial voter IDs before opening the journal, including when constructed via
`RaftConsensus`; invalid initial configuration throws `std::invalid_argument`.
These local input guards do not
implement authenticated admission or replicated, durable membership apply;
those remain open in the proposed decentralized membership phases below.
The adapter now rejects and logs every add/remove request without changing its
configuration or appending entries, even on the leader. This intentionally
removes the previous unsafe success path until durable replicated membership
is implemented. Its generic `propose()` also rejects the exact `CONFIG_JOINT`
and `CONFIG_NEW` operation names before append, while leaving ordinary proposals
available. These adapter guards do not protect lower-level APIs or repair and
validate entries left by earlier versions; affected deployments need an explicit
recovery assessment.
`RaftState::setClusterMembers()` also now always throws without modifying the
local voter list or log, rather than trusting a caller's assertion that a
configuration committed. This is a behavioral incompatibility; callers must
handle the error. Neither guard verifies initial `RaftConfig` against durable
membership or existing entries, and neither provides durable membership or
protects other raw APIs.
Windows MSVC modular Release validation on 2026-11-28 passed
`RaftPersistenceFocusedTests` (43 cases),
`RaftConfigurationFocusedTests` (21 cases) and
`RaftConsensusAdapterFocusedTests` (28 cases), with strict CTest evidence,
including leader-side rejection without log or membership mutation followed by
a successful ordinary single-node proposal, direct voter-list replacement
rejection without reducing the election quorum, and invalid initial membership
rejection before journal opening. Election tests also reject non-members, old
terms, and volatile multi-node elections. This covers local validation and unit
behavior, not distributed membership, Shared-Nothing isolation, or E2E recovery.

### DIS-06 / #8200 recovery contract (2026-11-19)

The named coordinator pair uses `TwoPhaseCommitCoordinator` as its durable
2PC authority; CrossShard keeps its lifecycle and other protocols. Coordinator
BEGIN/decision/completion and participant votes/terminal acknowledgements are
synced at their protocol boundaries. Missing WAL configuration rejects writes.
Prepared participants retain locks across timeout and restart; unresolved
recovery blocks readiness while terminal RPCs remain available.

No WAL encoding consolidation, API removal or automatic migration of unresolved
older CrossShard records is included. See [API.md](API.md),
[RUNBOOK.md](RUNBOOK.md) and [../../audit/ROADMAP.md](../../audit/ROADMAP.md).
Participants now reject new PREPAREs and report unhealthy when any storage or
lock callback is absent; recovery of prepared WAL records also fails closed
without lock acquisition and release callbacks. Existing deployments must supply
all three callbacks. This closes a false-success path; the optional DB
state-machine callback described above is separate and does not provide
crash-atomic snapshot activation.
`ShardRaftInfo::last_applied` is optional and is populated only when a durable
DB state machine is configured. Consumers must rebuild and handle an empty
value; it never substitutes the commit index for a database applied watermark.
The RAID `enable_raft_consensus` setting previously did not route writes through
Raft. Configuration validation now rejects the setting instead of silently
accepting non-consensus writes; production Raft-backed RAID writes remain open.
The separate `DistributedTransactionCoordinator` rejects operations for
nonparticipants and blocks on failed operation-WAL sync. Its 2PC and Percolator
paths now retain an uncertain COMMIT as in-doubt rather than issuing ABORT;
recovery reaffirms the reconstructed decision durably before phase two.
Recovery reconstructs the complete startup WAL stream instead of the bounded
serving cache and rejects conflicting or invalid decisions at startup. Historical
WALs containing such records require operator-controlled migration; completed
transaction history remains in memory and needs safe compaction. Its RPC clients
still do not receive per-peer mTLS configuration. These limitations and the lack
of clean-build and real-participant evidence remain production-safety blockers,
not E2E evidence.
Shard gRPC terminal RPCs reject unauthenticated, unmapped, and ambiguous
coordinator identities. COMMIT/ABORT must carry the same coordinator ID that
the authenticated certificate resolves to; the participant then matches it
against the identity persisted at PREPARE, including after WAL recovery.
Handlers that do not implement this authorization contract fail closed, and
older clients omitting the ID are rejected. This binds the caller to the
prepared transaction but does not independently verify the coordinator's
durable decision; authoritative decision verification remains open.

### DIS-10 multi-process evidence boundary

The `TransactionProcessCrashRecoveryTests` target exercises process
crash/recovery with real coordinator and participant objects, persistent WAL
state, lock state and RocksDB apply callbacks. Its POSIX `fork`/`exec` harness
has historical Linux evidence. On 2026-12-02 the Windows MSVC modular Release
target passed all seven cases once and in three repeated strict CTest runs. A
later matrix run timed out at 90 seconds; a focused retry passed. The `DIS-10`
registration is not real-network, Windows/macOS CI, or 3–5-node execution
evidence.

The Linux-only focused integration target
`DIS10RealTransportProcessRecoveryTests` now adds real gRPC/mTLS participant
`ShardRPCServer` processes and a coordinator process that drives shard endpoints
through `ShardRPCClient` transport, including SIGKILL crash/restart and
durable coordinator/participant WAL healing paths for success, coordinator
crash, and participant unavailability/restart.

As of 2026-11-21, a direct diagnostic build of the target source and the
required production translation units passed all 3 Linux process cases:
successful commit, coordinator SIGKILL recovery, and participant crash/restart
healing (3/3). This was direct-executable evidence, not yet a registered
CMake/CTest or release-platform gate at that checkpoint. The registered-target
build was then blocked by unrelated training dependencies; the subsequent
2026-11-22 focused build below supersedes that local limitation.
On 2026-11-22, the same direct executable passed a 3-run repeat check:
9/9 individual test executions passed (3 iterations × 3 cases).
The initial 3-case registered Linux CMake/CTest target also passed on 2026-11-22
after narrowing its link graph to the sharding module and test libraries. One
registered CTest run passed in 2.33 s, and 3 repeated registered runs passed
(3/3; 2.79-3.05 s).
The build was a diagnostic Linux Debug build with system dependencies and the
LLM/GPU modules disabled; this is CMake/CTest evidence for the Linux environment,
not evidence for Windows/macOS, release artifacts, or CI platform gates.
On 2026-11-22, a fourth regression added deterministic bidirectional TCP
blackholing through a transparent test proxy after the durable COMMIT decision.
The participant's PREPARE is durable, the coordinator remains in-doubt while
traffic is partitioned, and WAL recovery completes after the proxy heals and the
coordinator/participant restart. The registered target rebuilt and passed once
and in 3 repeated CTest runs (four tests per run).
The fifth regression drops participant-to-coordinator TLS response bytes while
forwarding requests: the participant durably commits, the coordinator remains
in-doubt after losing the ACK, and a fresh coordinator recovers from its WAL;
the participant's duplicate COMMIT remains a single WAL record. The registered
5-test target passed once and in 3 repeated CTest runs in a Linux Debug build
with strict core dependency checks.
The sixth regression is reverse-direction: after the coordinator COMMIT decision,
the transparent proxy drops coordinator-to-participant TLS request bytes. It
verifies `FAILURE`, no coordinator complete record, and that participant B remains
PREPARED with no COMMIT record. Healing and fresh coordinator recovery deliver
COMMIT again; participant B has exactly one COMMIT record and the coordinator
has exactly one complete record. The 6-test target is Linux/real-gRPC/mTLS
bounded evidence only and is not DIS-10 closure or a release/CI/platform gate.

Additional regressions extend the harness: bounded coordinator request latency,
three-, four-, and five-participant crash/recovery matrices, and application-level
duplicate COMMIT followed by reordered ABORT injection. The crash cases restart
the failed participant and check the final coordinator/participant WAL history
for one COMMIT decision, one completion, one COMMIT per participant, and no
contradictory ABORT. The duplicate/reordered terminal test verifies that COMMIT
remains authoritative and that duplicate delivery creates neither duplicate WAL
records nor contradictory ABORT records. These are transaction-outcome and
terminal-order consistency checks, not a general serializability/linearizability
checker. The 11-case registered target passed once and in 3 repeated CTest runs
on 2026-11-22 in an Ubuntu 24.04 Linux Debug environment with strict core
dependency checks.
A Wave B CI job builds this Linux-only integration target and records three
CTest repeats; an actual workflow artifact is still required before counting
CI evidence.

#### DIS-11 network-fault regression mapping

The existing multi-process real-transport suite supplies DIS-11's bounded
network-fault coverage without adding a separate injector or dependency. Its
registered CTest case is selected by the `DIS-11` label and includes
bidirectional TCP blackholing, loss in each direction, coordinator-request
latency beyond the RPC deadline, and semantic duplicate/reordered terminal
RPCs. Failure-state and WAL assertions verify that completion does not occur
before recovery and that healing/replay produces one durable COMMIT outcome.
The proxy forwards real gRPC/mTLS TCP traffic; it does not reorder or duplicate
encrypted TLS bytes.

On 2026-11-23, the target built and
`ctest --test-dir /tmp/themis-dis11-network -L '^DIS-11$' --repeat until-fail:3
--output-on-failure` passed all three runs in Ubuntu 24.04/Linux Debug. This is
bounded local source/test evidence only. The Wave B workflow selects the same
`DIS-11` label and repeats it three times, but its run artifact, other platform
lanes, and maintainer sign-off remain required and are not inferred from
workflow wiring.

The Wave B workflow now executes the label in three independent CTest invocations,
requires at least one test with `--no-tests=error`, writes one JUnit XML per run,
and validates them through `tools/ci/validate_dis11_evidence.py`. The artifact
collector rejects missing, failed, skipped, wrong-test, or commit-mismatched
DIS-11 evidence. This closes silent-zero-test and machine-readable artifact gaps;
it does not add platform coverage or 72-hour chaos evidence.

The portable `DIS10ConcurrentSerializabilityTests` target overlaps four
transactions across two durable participant objects, records per-shard reads
and writes, rejects a synthetic opposing-conflict cycle, and searches the
precedence graph for a serial replay that reproduces every observed read.
The test emits a JSON history with commit/run and runner metadata when enabled
by CI. Wave B now repeats the test and checks that its uploaded artifact
contains a passing, commit-linked history. The release build matrix also runs
this focused test on Linux AMD64/ARM64, Windows AMD64, and macOS ARM64 and
uploads lane-specific evidence. These are test-coverage and workflow changes,
not evidence that those platform lanes have passed.
The portable target passed three repeated local CTest runs on 2026-11-22 in
Ubuntu 24.04/Linux Debug. This validates the in-process history checker only;
it does not add Windows/macOS or real-transport evidence.

The proxy preserves TCP's byte order. Reordering TCP stream bytes would corrupt
TLS rather than model an application-visible reordered RPC; raw duplication of
encrypted TLS bytes is likewise invalid. The existing lost-ACK and recovery
cases exercise repeated semantic COMMIT delivery and verify participant WAL
deduplication. No claim is made for independent RPC reordering or a general
serializability checker.

Remaining DIS-10/TST-03 work is explicitly open: additional fault timings and
application-level RPC ordering beyond the bounded terminal COMMIT/ABORT case,
coordinator/participant/leader crash matrices beyond the tested cases, a true
concurrent-history checker beyond the bounded write-conflict/read-replay test,
72-hour nightly evidence, macOS process-transport coverage, Windows CI
execution evidence, and
successful release-platform/CI artifact runs. A recent Wave B PR run
[45059649533](https://github.com/makr-code/ThemisDB/actions/runs/45059649533)
ended `action_required` with zero jobs and no artifact; the workflow wiring
must not be counted as execution evidence until a completed run and artifact
are verified.
`TransactionProcessCrashRecoveryTests` still uses pipes for process control and
must not be represented as RPC or network-partition coverage; the new DIS-10
test's transaction traffic uses real gRPC/mTLS through the TCP proxy.

Current registered reproduction commands (Linux Debug, system dependencies):

```sh
cmake -S /home/runner/work/ThemisDB/ThemisDB -B /tmp/themis-dis11-network -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE= -DTHEMIS_DIAGNOSTIC_MODE=OFF -DTHEMIS_ALLOW_MISSING_ROCKSDB=OFF -DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_BENCHMARKS=OFF -DTHEMIS_BUILD_TOOLS=OFF -DTHEMIS_BUILD_MODULAR=ON -DTHEMIS_MODULE_LLM=OFF -DTHEMIS_ENABLE_LLM=OFF -DTHEMIS_ENABLE_GPU=OFF -DTHEMIS_MODULE_GEO=OFF -DTHEMIS_MODULE_GRAPH=OFF -DTHEMIS_MODULE_CONTENT=OFF -DTHEMIS_MODULE_TIMESERIES=OFF -DTHEMIS_MODULE_INGESTION=OFF -DTHEMIS_ENABLE_GRPC=ON -DTHEMIS_REQUIRE_SHARD_GRPC=ON
ninja -C /tmp/themis-dis11-network test_dis10_real_transport_process_recovery -j4
ctest --test-dir /tmp/themis-dis11-network -L '^DIS-11$' --output-on-failure

cmake -S /home/runner/work/ThemisDB/ThemisDB -B /tmp/themis-dis06-build -G Ninja -DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_BENCHMARKS=OFF -DTHEMIS_ENABLE_COMPILER_CACHE=OFF -DTHEMIS_DIAGNOSTIC_MODE=ON -DTHEMIS_ALLOW_MISSING_ROCKSDB=ON -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE= -DTHEMIS_ENABLE_LLM=OFF -DTHEMIS_ENABLE_GPU=OFF -DTHEMIS_ENABLE_GRPC=OFF -DTHEMIS_ENABLE_HTTP_SERVER=OFF
cmake --build /tmp/themis-dis06-build --target test_two_phase_commit_focused -j4
ctest --test-dir /tmp/themis-dis06-build -R '^TwoPhaseCommitFocusedTests$' --output-on-failure
cmake --build /tmp/themis-dis06-build --target test_cross_shard_transaction_focused -j4
ctest --test-dir /tmp/themis-dis06-build -R '^CrossShardTransactionFocusedTests$' --output-on-failure
cmake --build /tmp/themis-dis06-build --target test_transaction_process_crash_recovery -j4
ctest --test-dir /tmp/themis-dis06-build -R '^TransactionProcessCrashRecoveryTests$' --output-on-failure
```

The DIS-10 registered build succeeded after installing the required system build
dependencies and narrowing the test target from `themis_core` to `themis_sharding`.
The initial broad build found missing `pugixml.hpp` and `ggml.h`; the DIS-10 target
was narrowed so unrelated training and network dependencies are no longer required.
The initial-implementation
[Wave B transaction run 44608779109](https://github.com/makr-code/ThemisDB/actions/runs/44608779109)
reported `action_required` with zero jobs, not passing CI evidence.
The local CodeQL tool invocation timed out before all languages finished.
Subsequent GitHub CodeQL workflow run
[44612742587](https://github.com/makr-code/ThemisDB/actions/runs/44612742587)
completed successfully for the PR head (`16361cb4f39397fb237926300cce26159e2d3cb1`);
its C/C++ job `135873324720` completed successfully and uploaded SARIF. The
workflow log states C/C++ used `build-mode: none` (all source files), not a
compiled build. The alert-list API was inaccessible to this run, so no
zero-alert claim is made. Local tool timeout remains recorded, but C++ CodeQL
execution itself is no longer an unverified gate.

Direct-source diagnostic execution (not registered-target/CI evidence):

| Existing test source | Result |
|---|---|
| `tests/test_two_phase_commit.cpp` | 77/77 passed, including the final empty-identifier guard |
| `tests/test_cross_shard_transaction_focused.cpp` | 29/29 passed; five critical concurrency/fsync/timestamp/history regressions repeated ten times: 50/50 passed |
| `tests/transaction/test_transaction_process_crash_recovery.cpp` | 7/7 passed; two canonical crash tests repeated ten times: 20/20 passed (before the final empty-identifier guard, which is covered by the unit suite) |

These binaries were manually linked from the actual production translation
units and existing tests, with unchanged dependency objects reused. Per-TU
compiler flags were `g++ -std=c++20 -O0 -g0 -ffunction-sections -fdata-sections
-DTHEMIS_TEST_BUILD=1 -DTHEMIS_TEST_MODE=1 -Iinclude -pthread -c`; linking used
`g++ -pthread -Wl,--gc-sections` and system GoogleTest, RocksDB, spdlog, fmt,
OpenSSL, zlib, zstd, lz4 and bzip2. No replacement production stubs were linked.
The exact diagnostic executable invocations were:

```sh
/home/runner/work/ThemisDB/ThemisDB/.build-dis06-coordinator/test_two_phase_commit --gtest_brief=1
/home/runner/work/ThemisDB/ThemisDB/.build-dis06-coordinator/test_cross_shard_transaction_focused --gtest_brief=1
/home/runner/work/ThemisDB/ThemisDB/.build-dis06-coordinator/test_cross_shard_transaction_focused --gtest_filter='*PrepareSerializesWithTerminalDecisions:*DecisionFsyncFailureBlocksRpcAndRequiresRescan:*RecoveredCommitReusesSharedMvccTimestamp:*RecoveryOnlyEndpointReusesRecordedTimestamp:*LegacyWalHistoryGapCannotDiscardOldInDoubt' --gtest_repeat=10 --gtest_brief=1
/home/runner/work/ThemisDB/ThemisDB/.build-dis06-direct/test_transaction_process_crash_recovery
/home/runner/work/ThemisDB/ThemisDB/.build-dis06-direct/test_transaction_process_crash_recovery --gtest_filter='TransactionProcessCrashRecovery.Canonical*' --gtest_repeat=10
```

Scratch binaries/logs at those historical paths were removed; no diagnostic
artifact is retained as a release gate. An earlier CTest invocation used a
manually placed diagnostic executable and is explicitly excluded from the
registered-target evidence.

New crash regressions
exercise actual coordinator/participant objects in separate POSIX processes
over test pipe IPC; older direct-WAL replica helpers are not production
`ReplicationManager` transport evidence. Productive gRPC/mTLS, replica recovery,
power-loss/storage fault injection, sanitizer, Windows/macOS and release-gate
evidence remain unverified. DIS-06 remains open pending evidence and maintainer
acceptance; historical notes below describe their original runs.
> **DIS-05 decision (2026-11-19):** `TwoPhaseCommitCoordinator` is selected as the canonical
> direct 2PC coordinator. `CrossShardTransactionCoordinator` remains the multi-protocol facade,
> and now delegates 2PC participant calls, durable decisions, and replay to it. Canonical BEGIN
> records retain endpoint mappings; unresolved legacy CrossShard-only 2PC records fail startup
> without fallback. Focused validation and remaining recovery-edge tests are still open. See the accepted
> [`DIS-05 ADR`](../../audit/ADR_DIS-05_CANONICAL_2PC_COORDINATOR.md) and root
> [`ROADMAP.md`](../../ROADMAP.md) for current status. This decision is not a release-readiness
> or recovery sign-off.

> **Status evidence note (2026-11-01):** Historical completion checkboxes below are not current
> release evidence. The follow-up ran only the standalone SH-BM-01..04 stub harness; a configured
> CMake benchmark build failed because RocksDB is unavailable. No sharding tests, CI result, live
> deployment, runtime telemetry, cloud-provider path, or production/GA readiness was verified.
> See [`AUDIT.md`](AUDIT.md), [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md), and
> [`../../ROADMAP.md`](../../ROADMAP.md) before making a release decision.

> **Write-fencing synchronization (2026-11-02):** source now enforces exact
> current-epoch tokens with shard/issuer checks, holds an epoch-transition shared
> guard through `applyWithToken()` storage callbacks, and serializes fencing
> credentials through the 2PC PREPARE/WAL/COMMIT path. Distributed and
> cross-shard PREPARE/SAGA write paths fail closed without structurally valid
> target-scoped tokens; a missing 2PC provider returns `ERROR`. Phase 2
> acknowledgement failure leaves the decision unresolved, and remote abort
> adapters return actual acknowledgement status. These source-level changes and
> added source-based check coverage were not executed as tests. A diagnostic
> CMake configure was attempted but could not complete because `fmt` is
> unavailable; installing it with apt was denied. This is not M2 readiness
> evidence or a readiness sign-off.
>
> Remote gRPC PREPARE now resolves the authenticated X.509 auth-context
> property/value through an explicit server-configured identity-to-shard binding
> before participant fencing checks. Unconfigured, ambiguous, or mismatched
> identities fail closed; CN and SAN values are not implicitly normalized to
> shard IDs. Standalone token signatures are not implemented, and direct
> in-process calls remain within the trusted process boundary. The mTLS binding
> integration tests are source-level coverage until executed. Shared durable
> metadata for DR and genuine multi-process failover/recovery E2E evidence remain
> blockers; do not treat shard write fencing as completion of those items or of
> M2 readiness.
>
> **Optional Raft journal (2026-11-02):** a configured per-node journal now
> records log entries, commit/truncate/snapshot boundaries, and term/vote hard
> state with checksummed records, sync-before-ack writes, restart replay, and an
> exclusive process lock. `ConsensusConfig` wires its persistence directory to
> this local journal; disabled persistence remains volatile. This source change
> has not passed a build or focused test because CMake configuration is blocked
> by the unavailable required `fmt` dependency. Snapshot payload files are synced
> before their journal compaction boundary is recorded, but filesystem and
> power-loss guarantees remain untested and uncertified. A local journal is not
> replicated consensus-backed DR metadata and does not close the multi-process
> failover/recovery E2E blocker.

> The root aggregate [`../../ROADMAP.md`](../../ROADMAP.md) currently reports Wave A at
> approximately 70%, with sharding materially advanced but transaction/GPU blockers and other
> evidence still open. The local Wave A closure claims below are historical module evidence and do
> not imply project-wide Wave A completion. **TODO:** reconcile module-specific remaining work with
> the root roadmap's current distributed-maturity entry before marking this roadmap complete.
> The root roadmap also lists Sharding 3.2 work (automatic rebalancing, cross-datacenter
> latency-aware routing, and global secondary indexes) as open/planned. This conflicts with older
> local closure wording; treat those local checkboxes as historical until the two roadmaps and
> current acceptance evidence are reconciled.

The source tree contains routing, coordination/consensus, transaction, WAL, migration/rebalance,
repair, and operational components. The v1.x API contract is described in
`../../include/sharding/sharding_api_contract.h`. Current tests are conditionally registered in
`../../tests/sharding/CMakeLists.txt`; benchmark availability depends on
`THEMIS_BUILD_BENCHMARKS` and the selected CMake configuration.

**TODO:** current CI results, production readiness, provider SDK behavior, representative benchmark
measurements, and operator validation require fresh build/runtime evidence. The standalone stub
benchmark is not production evidence; deployment validation remains blocked until a deployment and
its configuration/telemetry are available.

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave A (Q3–Q4 2026):** Multi-shard exact-path gate (Phase C), topology-change auto-rebalance, latency-aware routing, distributed write stress
- **Wave A Exit Criteria:** Deterministic chaos evidence (network partition, coordinator failure, cascade) + thread-safety sign-off + release-critical CI GREEN + p95/p99 baselines
- **Tier 1 Criticality:** Runtime-critical for distributed databases; thread-safety and fail-closed guarantees mandatory
- **Rollout Readiness:** TODO — this static review does not establish a current readiness percentage.

**Hybrid Retrieval Rollout Readiness**: TODO — current integration/rollout state is not established here (issue #5468).
- Phase A (single-shard exact): ✅ Ready — single-shard path is stable.
- Phase B (multi-shard exact): ✅ Implemented — source-valid runtime exists; release-grade hardening and CI validation still in progress.
- Phase C (distributed summary-first): 🟡 In hardening — runtime semantics exist, but full load/chaos validation pending.
- **Critical**: Multi-shard remains gated on release-critical validation and benchmark evidence; no silent fallback is allowed in production paths.
- Rollout risk detail: `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §7`

## Historical Completion Record (unrevalidated)

The dated `[x]` entries in this section and later phase checklists are preserved from prior roadmap
snapshots; they are not current delivery tasks or evidence of present CI/runtime status. **TODO:**
move durable completion history to `CHANGELOG.md` in a separately reviewed cleanup; retain only
open/in-progress work here.

- [x] **P6-01** (2026-07-20): 32 GTest cases for 2PC/3PC consistency verification delivered in
  `tests/sharding/test_sharding_phase6_hardening.cpp` (TXC-01..TXC-32). All cases pass with
  deterministic seed-42 simulation; commit/abort/WAL/replay guarantees validated in-process.
- [x] **P6-02** (2026-07-20): 20 GTest cases for failover logic and recovery-path hardening delivered in
  `tests/sharding/test_sharding_phase6_hardening.cpp` (FLR-01..FLR-20). Coordinator crash +
  WAL re-drive + idempotent recovery scenarios all verified.
- [x] **P6-03** (2026-07-22): 40 Wave-8 fault injection GTest cases delivered in
  `tests/sharding/test_sharding_p6_fault_injection.cpp` (FI-01..FI-40). Covers: network
  partition (FI-01..FI-15), coordinator failure (FI-16..FI-25), cascade/multi-failure
  (FI-26..FI-40). All 40 tests registered as `release_critical` in `tests/sharding/CMakeLists.txt`.
- [x] **P6 Sign-off** (2026-07-22): sign-off artefacts at `docs/sharding/SHARDING_P6_SIGN_OFF.md`.
  - [x] P6-01 sign-off: commit/abort/WAL/replay guarantees documented and validated (TXC-01..TXC-32 all green)
  - [x] P6-02 sign-off: failover/recovery deterministic evidence bundle completed (FLR-01..FLR-20 all green)
  - [x] P6-03 sign-off: Wave-8 fault-injection chain integrated into GA gate board (FI-01..FI-40 registered `release_critical`)

## In Progress

- [ ] Align 2PC, Raft, metadata, Paxos and fencing journals with the
  [unified Themis WAL program](../../ROADMAP.md#unified-themis-wal-program-planned-2026-12-01)
  (Target: v3.0.0). Preserve each protocol's decision, truncation, replay and
  failure semantics; a shared storage backend alone is not a shared journal.
- [~] **Bounded participant/metadata/coordinator/transaction shared-WAL pilot (2026-12-06):**
  `WALManagerSharedOwner` is the single `WALStorage` owner for an explicitly
  registered directory and can feed the exact `PARTICIPANT_2PC`,
  `METADATA`, `COORDINATOR_2PC` and `TRANSACTION` codec/domain matrix. One durable versioned
  manifest binds stream/codec/shard, including empty streams;
  data records persist the same versioned identity. Recovery validates every physical
  record and the complete registration before consumer construction. Stream
  cursors use global physical sequence values and preserve legitimate gaps.
  Unknown/missing identities, old unmarked WALs, codec mismatch and uncertain
  append/flush outcomes fail closed. Participant records use the shared
  state-transition validator; coordinator records preserve stream identity,
  immutable decisions and timestamp validation on append and strict reopen.
  Coordinator configuration is opt-in through its caller-owned owner and
  stream fields, with a matching persisted coordinator ID. The
  `CrossShardTransactionConfig` facade forwards that pair and does not derive
  a second `2pc-coordinator-wal` directory in shared mode; its separate
  transaction WAL/snapshot behavior remains controlled by `enable_persistence`.
  On 2026-12-10, the focused CrossShard facade cases passed directly (4/4),
  covering shared-owner commit and strict close/reopen, operation with the
  separate persistence flag disabled, incomplete binding rejection, and the
  existing dedicated-WAL path. The registered
  `CrossShardTransactionFocusedTests` CTest ran 43 cases with 42 passing;
  `CanonicalPrepareResumesWithoutSecondPrepare` failed at its commit assertion
  and remains unresolved. The Developer Wiki still has no sharding-specific
  page for this facade wiring; `STORAGE.md` documents the lower-level shared
  owner only.
  The unused `RaftWALIntegration` bridge and its legacy test were removed on
  2026-12-20 because they explicitly wrote one entry to both `WALManager` and
  `RaftLog`; no supported path may dual-author a mutation. Active tests now use
  one primary WAL with apply-only replicas, and duplicate root/legacy copies
  that modeled a second replica WAL were removed. On 2026-12-22 production
  startup completes the bounded cutover for one
  `data_dir/themis_wal` owner: canonical Entity/Graph, HTTP distributed
  coordinator and LoRA Raft use registered logical streams. Non-empty legacy
  entity/distributed/Raft journals and retired LoRA journal configuration
  fail startup instead of fallback. Entity PUT/DELETE, batch and Graph
  mutations reserve exact WAL capacity before commit, bind that lease to
  immutable outbox operation IDs, and publish through the same owner. Raft
  semantic journal validation now runs before physical append and during
  strict reopen. This is a supported bounded startup slice, not completion of
  WAL-U1. The full CrossShard startup bundle, offline migration of existing
  dedicated histories, migration of Paxos/Metadata/Replication physical
  owners, and cross-stream retention/truncation remain open. On 2026-12-06 the Windows Release
  `TwoPhaseCommitFocusedTests` CTest passed (35.92 s); its two new shared
  coordinator cases also passed directly (245 ms total) and cover real-file
  decision close/reopen, opposite decisions under the same transaction ID in
  isolated streams, duplicate-consumer rejection, and pre-I/O rejection of
  contradictory decisions and coordinator-identity mismatches. Focused Windows
  tests cover consumer isolation,
  concurrent append serialization, close/reopen, capacity and strict faults.
  A Windows child-process test terminates a writer after three acknowledged
  synchronous appends across two streams, then strictly reopens both streams;
  that test, concurrent append and reopen-capacity tests each passed five
  repeated iterations. The Windows Release
  `TwoPhaseCommitParticipantWalTests` CTest passed 1/1 in 3.17 seconds. One
  On 2026-12-20 quorum-backed coordinator decisions stopped copying terminal
  COMMIT/ABORT/completion state into the coordinator WAL: Raft is the sole
  terminal authority while the WAL keeps BEGIN/PREPARE protocol state.
  `RaftShardManager` returns an authority-tagged apply callback, so Raft-backed
  participants automatically retain only COMMIT_INTENT for exact redrive after
  the atomic Raft DB receipt, without
  appending a duplicate participant COMMIT record. This closes same-command
  dual authority; production startup wiring and shared retention remain open.
  On 2026-12-21 `RaftLog` can use an exclusive `themis.raft/v1` stream in a
  caller-owned `WALManagerSharedOwner`; dedicated and shared storage cannot be
  configured together. Strict replay covers log entries, hard state, commit,
  truncation and logical checkpoint state, with focused shared close/reopen
  evidence. The physical owner still has no cross-stream retention anchor, so
  Raft adoption does not authorize segment deletion.
  Windows child used the same owner for all three explicit domains:
  `MetadataWAL::initialize/logPut/flush`, a real shared-WAL
  `TwoPhaseCommitParticipant` registered with the actual coordinator, and
  `TwoPhaseCommitCoordinator::commit()`. The strict parent reopen verified
  metadata at physical sequence 2, coordinator BEGIN/decision/completion at
  3/5/8, participant PREPARE/COMMIT_INTENT/COMMIT at 4/6/7, exact metadata
  contents, participant `COMMITTED`, and coordinator `COMPLETED` with immutable
  timestamp 424242. The child retained the exclusive lock until hard
  termination without unwind, and five direct repetitions passed. This is
  process-death evidence at the acknowledged completion boundary. The child
  and strict-reopen parent both assert at least two segments with a 512-byte
  rotation threshold, so recovery across rotation is covered for this
  boundary. It does not cover interruption within a write/flush or during
  rotation, production startup, quorum or DB apply. Truncated
  initial-manifest and data frames are rejected on repeated reopen without
  modifying the damaged segment. Crashes during write/flush and rotation
  remain open.
  Shared `WALManager::read()`/`readRange()` now check owner health before
  returning cached history, and a cross-consumer poison/reopen regression is
  registered. The Windows Debug CMake Tools runner returned a build error
  without a test result, but the focused Windows Release target was rebuilt
  and `TwoPhaseCommitParticipantWalTests` passed 1/1 CTest in 18.27 seconds
  on 2026-12-07. This includes the poisoned-owner read regression and the
  mixed-stream process recovery across multiple segments. This guard does not
  revoke state already installed in higher-level consumers.
  `TransactionWAL::readEntries()` now propagates owner-health, replay, and
  payload decoding exceptions instead of returning an empty vector. A focused
  real-file test poisons shared-owner publication and requires reads to throw.
  The `windows-debug-isolated` F-drive build completed and both focused targets
  passed on 2026-12-11:
  `ShardingWALTypeDomainsFocusedTests` 1/1 in 3.98 seconds and
  `ShardingTransactionWALFocusedTests` 1/1 in 0.33 seconds. The tracked
  `plugins/saga/plugin.json.in` manifest template is present; no substitute
  or compatibility fallback was introduced.
  The earlier TransactionWAL CTest success did not establish that cases ran:
  the isolated Windows build registered zero cases while linking GMock. After
  removing GMock from that target and correcting two stale position assertions,
  all 17 cases ran and passed on 2026-12-13. The empty dedicated-manager
  cursor now reports `1/1`, matching its next append position; focused tests
  cover empty and populated reopen as well as shared-owner physical positions.
  This does not resolve the replica applier's separate bootstrap mismatch.
  `CrossShardTransactionConfig` now also accepts
  `shared_transaction_wal_stream_id` for non-2PC lifecycle records. In shared
  persistence mode CrossShard wires `themis.transaction/v1` to that stream,
  keeps snapshots at `data_dir/snapshots`, and creates neither
  `data_dir/wal` nor `data_dir/2pc-coordinator-wal`. Shared global LSN gaps
  do not block replay; owner/replay/payload failures remain fail-closed.
  `CrossShardTransactionFocusedTests` passed 47/47 on 2026-12-11:
  the suite passed in 8.23 seconds, including two-stream close/reopen,
  missing transaction binding, direct provider composition, and an existing
  `RaftShardManager`/`RaftSnapshotManager` overload. The manager/snapshot
  composition test passed directly in 24.60 seconds.
  Replica production startup composition remains open. Source trace found no
  production `WALManagerSharedOwner::open()` or CrossShard startup construction
  in `main_server.cpp`/`HttpServer`; `/dtxn` remains concrete-bound to
  `DistributedTransactionCoordinator`. No production Raft decision-store,
  fencing provider, trusted participant endpoint resolver, mTLS apply transport,
  or CrossShard admission/quiescence provider is wired. Do not add an owner
  or HTTP switch merely as dead composition; this would imply no missing
  quorum/DB-apply authority.
  The single-manifest, live-capacity, shard-binding, concurrent-append,
  post-I/O exception, cache-publication exception and Reopen tests are
  platform-independent source cases. The 2026-12-05 Windows test-enabled
  compile database reports `THEMIS_TEST_BUILD`/`THEMIS_TEST_MODE` in the
  linked build, and the two post-I/O/publication exception cases executed and
  passed in that run. This does not change or authorize the global production
  library compile-definition contract.
  Windows test-enabled fault injection also covers a data append failure after
  the frame header and a data-record `_commit` failure. Strict reopen after the
  header failure recovers only the manifest prefix and accepts a subsequent
  append; strict reopen after the `_commit` error recovers the complete
  uncertain record while the original append and later writes remain
  unacknowledged. The Windows Release test executable passed all 44 cases
  directly after these additions. These hooks do not terminate a process
  inside an OS syscall; interruption during append/flush or rotation and power
  loss remain unverified. The POSIX fresh-process test remains Linux-only.
  Metadata wiring is explicit DI only: `MetadataShardConfig::shard_id` must
  match the manifest binding, `data_dir` remains the snapshot base, and no
  separate shared-mode `/wal` directory is created. Callback recovery runs
  before serving-cache eviction; raw cache history remains fail-closed after
  eviction. Shared metadata payloads are decoded with the facade's canonical
  decoder before physical append and during strict Owner reopen, including
  empty replay callbacks; additional JSON fields remain compatible. Inclusive
  raw-history reads reject an exact evicted start instead of returning a
  suffix. Windows Release `MetadataWALRecoveryFocusedTests` and
  `ShardingWALTypeDomainsFocusedTests` passed on 2026-12-06. This increment
  does not create a production replica-wide owner.
  `TransactionWALConfig` now also accepts an explicit caller-owned owner,
  stream, and shard binding using `themis.transaction/v1`; shared mode rejects
  a competing dedicated directory and preserves the existing dedicated path.
  The codec validates transaction ID, protocol enum range, participant field
  shapes, and PREPARED vote on append and strict reopen. It does not enforce
  2PC terminal-decision transitions; those remain the canonical coordinator
  stream's responsibility. The focused real-file tests cover lifecycle entry
  types, interleaved stream LSN gaps, close/reopen, binding failures, malformed
  append/reopen rejection, and idempotent initialization. In the completed
  `windows-debug-isolated` F-drive build, both focused targets linked and
  CTest passed 2/2 on 2026-12-10:
  `ShardingWALTypeDomainsFocusedTests` 1/1 in 2.48 seconds and
  `ShardingTransactionWALFocusedTests` 1/1 in 0.07 seconds. This remains an
  opt-in consumer pilot, not production startup wiring; WAL-U1 is not complete.
- [~] Restore domain-specific WAL replay without weakening fail-closed
  recovery (Target: WAL-U1 / v3.0.0). `PaxosWAL`, `MetadataWAL` and
  `TransactionWAL` write type values outside the generic
  `WALEntry::deserialize` range, which previously prevented reopening those
  logs. `WALManager` now validates the selected journal's types on append
  and replay while preserving the default canonical boundary. The focused
  domain suite exercises file close/reopen and foreign-type rejection;
  broader migration and deployment evidence remains open.
  **2026-12-01 bounded update:** enabled persistence no longer falls back to
  volatile operation. Configuration, WAL-domain, snapshot and replay failures
  now fail `initialize()`, `start()` and metadata mutations; explicit
  `enable_persistence=false` remains volatile by contract. Existing WAL files
  are retained on failure. `MetadataWALRecoveryFocusedTests` registers real
  close/reopen plus path, corruption and foreign-domain failure coverage.
  Recovery now blocks when any recognized metadata snapshot exists: its
  checksum and LSN do not prove a durable binding to the WAL prefix. This
  includes snapshots created by older versions, so an otherwise healthy shard
  with such files cannot restart. Automatic snapshot creation is disabled and
  explicit `createPeriodicSnapshot()` requests return false until a durable
  WAL anchor is available. Preserve existing WAL and snapshots for operator
  investigation; do not delete them to bypass the check. Startup now stages
  state from the physical WAL replay before serving-cache eviction, subject to
  the manager's 100,000-record and 256 MiB recovery limits; the separate
  `recoverFromWAL()` method still fails if the cached prefix was evicted.
  Windows MSVC Release `MetadataWALRecoveryFocusedTests` passed on 2026-12-06,
  including streaming replay and bounded-cache eviction with small configured
  limits; the default-size cache is not exercised by those shortened cases.
  - Persistent metadata configured for strong consistency now fails
   initialization before opening its WAL, including when no consensus module
   is supplied. The previous order appended to the metadata WAL before a
   consensus proposal;
   a rejected PUT was reproduced as present after a real WAL reopen using a
   non-leader Raft adapter. Existing WALs do not identify accepted decisions.
   Do not disable consensus to bypass this restriction: historical records
   require reconciliation against authoritative committed state.
  - Recovery correctness is not closed: live writes do not advance
   `last_applied_lsn_`; the disabled snapshot path previously ran before the
   corresponding local mutation. Snapshot durability and binding to its WAL
   boundary are unproven. A durable metadata-to-consensus decision protocol
   and reconciliation of historical rejected or timed-out proposals remain
   necessary before the persistent consensus mode can be enabled.
   Do not use these snapshots as evidence for safe WAL retention or compaction.

### Repair worker lifetime and inventory

- [x] **SH-REPAIR-01 — Keep repair workers and dependencies alive until quiescent**
  (Owner: sharding with server; Target: v2.5.0). `ShardRepairEngine::start()`
  uses an explicit lifecycle state and a serialized admission gate. A call to
  `stop()` closes admission, wakes workers, drains every already-admitted job,
  waits for any active scan band and callback, and joins both workers before
  returning. Accepted work cannot be abandoned by the stopping transition,
  and request handlers receive a service-unavailable response instead of a
  false queued result when admission is closed. The repair queue consumer is
  started for manual requests even when automatic repair enqueue is disabled.
  Job completion is published under the job mutex after callback execution,
  avoiding concurrent map-record mutation through a borrowed reference.
  The wait is intentionally unbounded and truthful: the engine and its
  borrowed ring/topology/storage dependencies must remain alive until `stop()`
  or destruction completes; no worker or scan-band future is detached.
  `main_server.cpp` stops HTTP intake and the engine before releasing the
  server, transaction manager, or RocksDB. Repeated start while running,
  repeated stop, restart after a completed stop, and destruction follow the
  same joined/quiescent lifecycle. The focused Windows Debug CMake target now
  links `themis_sharding` in modular builds. `RSRepairParallelisationFocusedTests`
  passed, and direct lifecycle tests passed blocked repair and periodic-scan
  callbacks, rejection during stop, queued-job drain, stop/restart idempotence,
  and blocked-callback destruction. The production
  `ShardRepairApiHandler` was exercised with a POST `/v1/admin/repair` Beast
  HTTP request while a callback-held `stop()` was in `Stopping`; the response
  was 503 with the `stopping or stopped` outcome. This focused Windows Debug
  handler transition test and the exact `RSRepairParallelisationFocusedTests`
  CTest both passed. Coordinate host ordering with
  [SVR-LIFE-01](../server/ROADMAP.md#process-worker-and-storage-shutdown).
- [ ] **SH-REPAIR-02 — Make anti-entropy inventory complete, bounded and measurable**
  (Target: Q1 2027). The `main_server.cpp` document-list provider performs a
  full `scanAll()` and filters every key for each shard, materializing
  `vector<string>` results; source comments identify O(total keys) work per
  shard cycle. Missing weak providers return an empty list and caught scan
  exceptions return partial keys through the same vector contract. Replace
  ambiguous empty/partial success with an explicit inventory outcome and
  bounded or incremental enumeration. Preserve key ownership correctness
  across writes and ring changes. Add production-path benchmarks over declared
  key counts and shard counts, recording scan duration, peak retained bytes,
  completeness and failure behavior; choose numeric latency/memory gates from
  an isolated baseline. Existing SH-BM-04 measures a CPU loop, not this path.
- [ ] **P0: Make cloud backup and shard restore truthful**
  (Target: v2.5.0). `CloudBackupCoordinator::createBackup` creates one local
  `BackupManager` full backup and uploads that same snapshot path under each
  requested shard ID; this does not establish independent shard capture or a
  coordinated recovery point. Its `restoreBackup` checks the in-memory
  catalog and downloads artifacts, but does not invoke a restore before
  returning success. The catalog is held in the coordinator instance.
  Define shard ownership, consistent cross-shard capture, durable catalog,
  artifact identity/integrity, per-shard restore and partial-failure outcomes
  with [storage](../storage/ROADMAP.md). Require actual applied state before
  reporting restore success; reject unsupported coordination rather than
  relabeling a local checkpoint. Test distinct shard datasets, missing or
  corrupt artifacts, provider failure, partial restore and coordinator
  restart with real storage and configured provider callbacks. Existing
  `tests/test_cloud_backup.cpp` includes callback-based tests and skips its
  fixture on Windows; it is not current recovery evidence.
- [~] **P0: Enforce real, distinct replica write-concern ACKs**
  (Target: v2.5.0). Resolve topology membership changes and prove the remaining
  authenticated, multi-process distinct-replica quorum paths. Preserve monotonic
  positions, bounded waits and explicit timeout/unknown-outcome behavior.
  - Scope: `src/sharding/replication_coordinator.cpp`,
    `src/sharding/wal_shipper.cpp`, `include/sharding/write_concern.h`,
    `src/server/entity_api_handler.cpp` and relevant transport/startup paths.
  - Partial implementation (2026-12-15): missing/disabled replication now fails
    stronger entity PUT and DELETE concerns, including after the already
    committed primary result; ONE does not append this replication WAL.
    Stronger DELETE concerns persist an identity-only `entity-v1` entry and use
    the existing coordinator wait. `WALShipper` publishes
    a replica ID plus exact durable batch-tail LSN only after sender-state
    persistence; the coordinator registers that observer, deduplicates by
    replica ID, covers every pending LSN at or below a batch tail, and seeds
    pending state from healthy persisted cursors to close early-ACK races.
    The HTTP acknowledgement is also parsed as structured source evidence:
    configured replica identity, primary ID, positive epoch, `applied`
    outcome and exact tail must all match. Unknown, duplicate, stale and
    malformed evidence cannot count; a bounded pre-registration cache is
    retained only for verified structured acknowledgements.
    Insufficient eligible registered replicas fail without downgrading. The
    loopback mTLS HTTP/RocksDB test now proves two pending concerns complete
    after a real failed partial batch, retry and exact sender ACK.
  - Fail-closed gate (2026-12-16): a shipper rejects a shared-WAL
    `WALManager` during construction because the HTTP request lacks
    `stream_id` and stream-local sequence identity. It cannot partially ship
    that logical stream. Snapshot transfer also returns an explicit
    unsupported error with zero sent bytes because no receiver route binds a
    source epoch, cursor anchor and database/2PC apply transaction. The
    persisted sender record now binds `primary_id`, `replica_id` and exact
    endpoint; endpoint replacement is unhealthy rather than inheriting an ACK
    cursor. Entity-v1 and raw-kv-v1 remain the only accepted receiver
    representations; graph, vector, geo and CDC records do not have a
    production apply contract and are rejected before mutation.
  - Remaining acceptance: unknown/removed identity, topology transition and
    concurrent-writer membership must be reconciled fail-closed; a genuine
    two-follower durable path must meet the selected policy. Test
    multi-process timeout, retry/restart and primary-committed-but-unconfirmed
    outcomes. `tests/test_wal_replication_integration.cpp` still contains
    permissive timeout-or-success coverage and is not a quorum proof.
  - Sender cursor update (2026-12-14): `WALShipper` now recovers a versioned
    `(primary_id, replica_id)` ACK file from `shipping_state` below the WAL
    directory and atomically replaces it after each exact receiver ACK. RAM
    cursor and success statistics change only after the durable publication;
    malformed or identity-mismatched state is an unhealthy, halted
    registration, while a write failure retries from the prior exact batch.
    This closes sender-cursor restart loss only. It does not establish
    end-to-end mTLS operation, a whole production topology, receiver/source
    equivalence, retention-by-consumer, or real distinct-replica quorum.
  - Define behavior for malformed/unsupported write concerns; the current
    parser rejects unknown text as `INVALID`. Coordinate HTTP admission and responses
    with [server ROADMAP](../server/ROADMAP.md).
- [~] Deliver authenticated Raft peer RPCs for vote requests and AppendEntries over the supported shard transport; bind the verified mTLS peer identity to configured membership, enforce bounded RPC deadlines, and wire requests to the durable `RaftState` handlers. Acceptance: mismatched/non-member identities, stale terms/logs, unavailable journals, partial prefixes, and timeouts cannot count toward quorum; two- and three-process crash/restart tests prove durable ACK and election behavior. No membership change or Parallel Commit optimization is in scope until this gate passes (Target: M2 · 2027-06-30)
  - Implementation update (2026-11-21): protobuf RPCs, SAN-bound mTLS server identity checks, client-side server-SAN verification, bounded five-second deadlines, durable-handler dispatch, and `RaftShardManager` vote/append/heartbeat callback wiring are present. AppendEntries also rejects empty/non-member leaders before changing term. Linux-only test cases now cover volatile-follower vote/append rejection, manager-driven election, durable follower append, follower SIGKILL/restart from the same journal, persisted log-conflict/vote rejection, stale terms, missing log prefixes, RPC timeout, three-node quorum loss, separate leader SIGKILL/restart, and follower re-election after leader loss. These test sources have not been compiled or run in the current Windows benchmark configuration. Linux runtime evidence and the full 2PC state-machine gate remain open.
- [~] Verify the CrossShard 2PC adapter to canonical `TwoPhaseCommitCoordinator`: payload/fencing parity, durable decision ordering, endpoint restoration, legacy-record fail-closed behavior, and both public-path regression coverage (DIS-05; Target: M2)
  - Safety restriction (2026-11-29): multi-voter decision-store lookup, write
    and snapshot capture/creation fail closed pending a quorum-bound read
    barrier. Single-voter authority and multi-voter snapshot restoration remain
    supported. Earlier multi-voter results below are historical, not current
    availability or production-readiness evidence.
  - Validation update: in an isolated Linux root-CMake Debug snapshot using
    system packages and diagnostic dependency mode, the first five-CTest run
    passed CRUD and DB state machine but failed transport and timed out in
    persistence and 2PC. A retry passed the three previously failing CTests;
    their intermittent failures remain unexplained.
  - Implementation update (2026-11-24): `RaftTwoPhaseCommitDecisionStore` supplies the canonical writer/lookup callbacks from a durable Raft instance. It requires leader/quorum/journal health, serializes writes for stores sharing the same instance, rejects conflicting committed or retained-uncommitted entries, and fails closed on compacted history. The coordinator gates local decision WAL and phase two; recovery reconciles only committed authority decisions, including the MVCC timestamp. Focused source tests use the production adapter through both the canonical coordinator and CrossShard facade, and cover the local-WAL crash window, idempotency, conflicting retained tails, unavailable authority, decision visibility before participant apply, and compaction recovery. Raft snapshots now support named, checksummed extensions in a versioned format while retaining legacy-format reads and writes when no extensions are supplied. The decision store can capture committed decisions through a snapshot boundary and restore them against the installed boundary, including retained-log conflict checks. Its snapshot-aware constructor loads the snapshot at the journal's installed boundary and restores the decision extension before returning; a missing snapshot or extension fails startup. `RaftShardManager::createTwoPhaseCommitDecisionStore()` now creates that snapshot-aware adapter for an initialized group, and CrossShard configuration accepts the shared store and installs its callbacks as one unit. The public CrossShard configuration removes the direct writer/lookup fields for v3.0.0; the lower-level `TwoPhaseCommitCoordinator::Config` callback seam remains available. Snapshot creation remains explicit; the factory and callback injection must still be called by the application, and follower installation remains unwired. A Windows test-registration issue caused by linking the unused GMock DLL was fixed using the same GTest-only link set as the Raft persistence focused target. DIS-05 remains open: leader routing is external, and multi-node crash/failover plus runtime test evidence remain required.
  - Snapshot operation update (2026-11-24): `RaftTwoPhaseCommitDecisionStore::createAndInstallSnapshot()` captures the decision extension, persists it with the application snapshot, compacts the matching Raft state, and advances shared in-memory snapshot state in one serialized call. Callers still choose the committed boundary and supply complete application state. `RaftState::installSnapshotFromLeader()` atomically replaces the receiver's durable journal boundary and hard state, preserving a matching suffix and rejecting conflicts with committed history. `RaftSnapshotManager::installTransferredSnapshot()` validates and atomically installs the complete snapshot file; its chunk overload checks ordered framing, aggregate size and per-chunk SHA-256. `InstallRaftSnapshot` now streams those chunks over mTLS, validates peer/group/deadline/limits, and only acknowledges after an explicitly configured installer restores application/2PC state and the durable Raft boundary matches. `RaftShardManager` can trigger this transfer when follower progress is behind compaction, then resume AppendEntries. The production application must still wire a crash-recoverable installer and refresh any active decision-store instance; default configuration remains fail-closed. Multi-process snapshot/crash-recovery runtime evidence and leader routing remain open; the gate is tracked in [#8348](https://github.com/makr-code/ThemisDB/issues/8348).
- [~] hardening distributed failure-path behavior under shard outage and quorum stress (Target: Q3 2026); routing/read sub-scope: [SH-READ-01–03](#routing-and-read-result-hardening)
- [~] improving diagnostics consistency across routing/transaction/repair stages (Target: Q3 2026)
- [~] stabilizing benchmark-backed release guardrails for sharding hot paths (Target: Q3 2026)
- [x] Real AWS S3, Azure Storage, and Google Cloud Storage SDK integrations for cloud backup (Target: Q4 2026)
  - Source revalidation 2026-08-31 + implementation update: `cloud_backup.cpp` now bootstraps provider callbacks via `cloud_sdk_integration.cpp` from `CloudBackupConfig`; providers still fail closed when SDKs/config are unavailable, but no longer depend on a synthetic placeholder path

### Routing and read-result hardening

These refine the existing distributed failure-path item, not DIS-03 cutover,
DIS-06/2PC or replica lifecycle work. The inherited Q3 2026 target is a
roadmap target, not evidence of completion. Actual conditional chains and
their wiring limits are in [architecture](ARCHITECTURE.md#routing-and-read-result-boundaries-source-inspection-2026-11-30).
No build, network or deployment evidence was obtained for this analysis.

- [ ] **SH-READ-01 — Bind route identity to the actual data consumer**
  (Owner: sharding, with query/server/storage; Target: Q3 2026).
  `src/sharding/urn_resolver.cpp`, `src/sharding/urn.cpp`,
  `src/sharding/shard_router.cpp`, `src/query/query_federation.cpp`,
  `src/server/api_gateway.cpp`, and the actual server/query/storage admission
  paths must agree on trusted tenant, collection, key representation and hash
  algorithm. UUID-only routing differs from raw-key FNV routing, and hashing
  lexical range endpoints cannot establish all owners of that range.
  Remove unsupported pruning or broadcast to the complete authoritative owner
  set until equivalence is proven; replace the local fabricated read/query
  success with direct composition of actual storage/query services, or fail
  closed. Establish the exact remote endpoint, authorization and receiver
  binding rather than assuming an RPC declaration is wired. Input: authorized
  principal plus collection/key or query and snapshot request; output: the
  matching stored entity/query rows or an explicit error. Accept only with
  real-storage tests for same UUID/key across tenants and collections, point
  and interior range keys, hash/build differences, unauthorized identity,
  absent consumer, requested snapshot, concurrent topology change and restart.
  Coordinate read placement with the existing DIS-03 work, without changing its
  migration cutover task.
- [ ] **SH-READ-02 — Preserve ownership and complete-result semantics**
  (Owner: sharding, with query/server; Target: Q3 2026).
  In `src/sharding/shard_router.cpp`, `src/sharding/remote_executor.cpp`,
  `src/sharding/mtls_client.cpp`, `src/query/query_federation.cpp` and
  `src/server/api_gateway.cpp`, bind selected owners and responses to a
  coherent authoritative placement version and authenticated target; health
  is not ownership. Input: query plus required owners/version and explicit
  consistency/partial policy; output: complete rows or an explicit typed
  failure/partial outcome with missing shard identities. Do not silently drop
  unavailable, unknown or failed owners, map transport errors to not-found,
  or advertise the process-generated merge token as a storage snapshot.
  Specify retry-safe read identity and duplicate handling, including ambiguous
  delivery and topology changes; do not assume POST is retry-safe merely
  because it contains a query. Acceptance: empty topology, stale epoch,
  wrong owner/peer, unhealthy or removed shard, timeout after dispatch,
  duplicate delivery, concurrent ownership change and restart all preserve
  explicit completeness and never fabricate success; test actual wired
  local/remote consumers and errors, not simulation responses.
- [ ] **SH-READ-03 — Execute global query semantics within request budgets**
  (Owner: query with sharding/server; Target: Q3 2026).
  In `src/query/query_federation.cpp`, `src/sharding/shard_router.cpp`,
  `include/sharding/shard_router.h` and actual request/transport adapters,
  either implement or explicitly reject unsupported global ORDER BY, LIMIT,
  OFFSET, joins and aggregate reduction; shard-local LIMIT must not truncate
  candidates needed by the global result. Input: parsed query, request
  cancellation/deadline and configured resource budget; output: correctly
  ordered/reduced rows or explicit unsupported, budget, cancellation or
  timeout outcome. Validate concurrency settings, bound in-flight work and
  buffered bytes before full materialization, propagate cancellation to local
  and remote consumers and join tasks without claiming that `wait_for` cancels
  them. Acceptance: unequal per-shard top-k, ties, offset, weighted AVG,
  duplicates, partial failures, zero concurrency, slow and nonresponsive
  shards, cancellation at dispatch/merge, concurrent requests and restart;
  compare with a single authoritative dataset. Set limits from the existing
  request/configuration contract, not arbitrary new caps. Measure representative
  latency and peak memory separately; no performance result is asserted here.

### Metadata shard router registry safety

- [ ] **SH-META-ROUTER-01 — Validate router configuration and narrow registry locking**
  (Owner: sharding with metadata; Target: v2.5.0 beta). In
  `include/sharding/metadata_shard.h` and `src/sharding/metadata_shard.cpp`,
  reject or explicitly define zero `num_shards` before `routeToShard()` can
  evaluate modulo zero. Snapshot the selected `shared_ptr<MetadataShard>` (or
  the shard set for `listKeys()`/statistics) while holding `shards_mutex_`,
  then invoke shard operations after releasing the registry lock; define what
  `removeShard()` means for in-flight calls and retain the shard lifetime
  accordingly. The current lock spans shard calls, including a consensus
  commit wait on writes, so independent keys/shards are globally serialized.
  Before any cross-process use, define a stable key/partition placement
  contract rather than relying on unspecified cross-implementation
  `std::hash` placement. Acceptance: zero-shard construction fails explicitly;
  concurrent operations to distinct shards make progress independently;
  add/remove races preserve documented in-flight behavior; missing shard
  mappings and uninitialized shards are distinguishable from a missing key;
  scatter-gather reports incomplete expected-shard coverage; and a multi-
  process test verifies placement only if the router is promoted beyond its
  current process-local role. No performance gain is claimed until measured.

## Planned Features

### Hybrid Retrieval Rollout Gates (issue #5468)
- [x] Phase C pre-requisite: fix 70% of cross-shard thread-safety gaps (340+ → ~102) (delivered 2026-08-10, verified 2026-08-17)
  - Fixes: `dual_consensus_orchestrator.cpp` deadlock in `updateConsistencyState`, `getMetrics`
    lock-ordering violation (`metrics_mutex_` → `state_mutex_`), unprotected callback fields,
    unprotected `background_sync_interval_`, data race on `conflict_callback_` in
    `replica_consistency.cpp`, and detached-thread shared-state hazards.
  - Verification: All fixes verified in source code; std::scoped_lock for atomic dual acquisition at line 829;
    getMetrics() no longer holds metrics_mutex_ while accessing state_mutex_ protected paths
  - Test evidence: TSO-01..TSO-08 in `tests/sharding/test_sharding_thread_safety_lock_order_focused.cpp`
- [x] Phase C pre-requisite: consistent lock ordering enforcement — lock ordering violations (95 → 0) (delivered 2026-08-10, verified 2026-08-17)
  - Canonical order documented in headers: `state_mutex_` (1) < `audit_mutex_` (2) < `metrics_mutex_` (3)
    for `DualConsensusOrchestrator`; `state_mutex_` (1) < `callbacks_mutex_` (2) < `cluster_mutex_` (3) <
    `snapshot_mutex_` (4) for `RaftConsensusAdapter`.  `logGroundingOperation` now uses `std::scoped_lock`
    for atomic dual acquisition; `getMetrics` no longer holds `metrics_mutex_` while calling into
    `state_mutex_`-protected paths.
  - Verification: All lock hierarchies verified in place; scoped_lock patterns confirmed; deadlock-free
  - Test evidence: LKO-01..LKO-06 in `tests/sharding/test_sharding_thread_safety_lock_order_focused.cpp`
- [x] Phase C pre-requisite: consensus coordination robustness (170 gaps → 51) (delivered 2026-08-10, verified 2026-08-17)
  - Fixes: `backgroundSyncThread` now detects quorum loss (null consensus layers) and backs off;
    retry logic added for transient `STORAGE_AHEAD`/`CACHE_AHEAD` sync failures; atomic interval read
    prevents torn reads of `background_sync_interval_ms_`.
  - Verification: Exception safety audit complete; all resource cleanup in exception paths verified
  - Test evidence: CCR-01..CCR-06 in `tests/sharding/test_sharding_thread_safety_lock_order_focused.cpp`
- [~] Phase C ctest gate: `test_sharding_multishard_exact` under shard failure injection (explicitly registered as `ShardingMultiShardExactPhaseCGate`; code audit and test infrastructure verified 2026-08-17; full environment validation pending — repo-wide build blockers resolved 2026-08-17) (Target: Q4 2026 validation)
- [~] Phase C benchmark gate: `bench_multishard_exact` (deterministic benchmark hygiene tightened; code audit verified 2026-08-17; full environment validation pending — repo-wide build blockers resolved 2026-08-17) (Target: Q4 2026 validation)
- [x] Phase C observability: `sharding_cross_shard_requests_total` Prometheus metric wired (Target: Q4 2026)

### Short-term (3-6 months)
- [x] DIS-03 routing/snapshot architecture and API design approved for implementation; no existing placement or production routing path is changed ([design](ARCHITECTURE.md#dis-03-routing--und-snapshot-grundlagen)) (Target: M2 · 2027-03-31)
- [~] Implemented typed key/algorithm descriptors, exact ring ownership segments and focused compatibility/boundary test sources; build and execution evidence remain pending (Target: M2 · 2027-03-31)
- [~] Implemented process-local MVCC snapshot export using one RocksDB sequence and HLC boundary, bounded output, cancellation, and explicit tombstones; durable export, resume, and assignment composition remain open (Target: M2 · 2027-03-31)
- [ ] Gate production transfer separately from HA cutover: real mTLS restart/resume/content evidence first; enforceable write quiescence, fenced authority commit and lost-ACK reconciliation before ownership activation (Target: M2 · 2027-03-31)
  - WAL replica apply hardening (2026-12-13): the HTTP production receiver now
    requires `primary_id`, uses a source-aware applier, and atomically persists
    raw user data, an exact source/LSN/type/data identity marker and the
    singleton source cursor in RocksDB. Startup recovers or rejects that state
    before serving and has no migration for the old LSN-only marker. Focused
    RocksDB and direct-handler contracts cover duplicate/conflict/restart and
    invalid-source cases; this is not evidence for full entity/index,
    mTLS/process-crash or multi-primary end-to-end equivalence.
  - Single-authority receiver update (2026-12-15): the production callback no
    longer appends incoming entries to the local replica `WALManager`.
    Data/index, exact identity marker and source cursor commit only in the
    synchronous RocksDB transaction; RocksDB's own WAL remains enabled.
    `WALManager` is retained for endpoint and leader-side shipping roles, and
    no receiver replay authority is exposed for its `wal_replica` directory.
  - WAL ingress hardening (2026-12-15): HTTP and gRPC Apply now accept only
    canonical source LSN text at or after `1/1`, known WAL types and exact
    semantic payload representations. Generic replica apply supports only
    INSERT/UPDATE/DELETE with explicit `raw-kv-v1`, `entity-v1` or exact
    `graph-v1` data;
    controls, unknown values, malformed/unknown fields, empty identity fields
    and unsupported representations fail before callback invocation. Receiver
    marker/cursor recovery also rejects records without a supported semantic
    apply. This intentionally replaces the prior unrepresented raw
    `key,value` acceptance; no legacy fallback or inference is installed.
  - Graph receiver profile (2026-12-19): `graph-v1` binds graph ID, object
    type, object ID and canonical node/edge entity. The production receiver
    stages GraphIndex data plus both adjacency directions, local CDC, exact
    source marker and source cursor in one synchronous-WAL RocksDB
    transaction. Complete optional graph batches are contiguous and atomic;
    exact replay does not duplicate data/index or CDC. The production handler
    requires `GraphIndexManager` bound to the same `RocksDBWrapper`. Raw graph
    keys, PropertyGraph, graph auto-buffer and ingestion graph paths remain
    fail-closed.
  - Entity receiver batch atomicity (2026-12-15): stronger-than-ONE entity
    outbox payloads carry the primary transaction `batch_id`, zero-based
    `batch_index` and `batch_size`. The shipper isolates and sends each complete
    identity group without splitting it; an oversized logical group stalls
    without an acknowledged prefix. WALApplier uses a source-aware vector
    callback for complete entity groups, and production applies every entity,
    secondary-index, exact marker and final cursor update in one durable
    RocksDB transaction. A later-operation failure and an incomplete request
    expose no first-operation prefix. Raw and mixed legacy ingress retains the
    existing sequential path. Focused direct HTTP, real mTLS sender/receiver
    and RocksDB rollback/replay tests cover this bounded receiver contract.
  - [ ] **SH-TRANSFER-01 — Wire one authoritative end-to-end transfer/cutover path.**
    The 2026-12-01 source trace in
    [ARCHITECTURE.md](ARCHITECTURE.md#sh-transfer-cutover-path-2026-12-01)
    verifies only destination staging: `ShardTransferStore` is durable and
    restart/resume-capable, while `makeShardTransferExecutor()` is test-composed
    and stops at `TRANSFER_VERIFIED`. Production currently has neither the
    storage-owned source snapshot/assignment adapter nor server composition.
    The `/admin/rebalance` wrapper maintains a separate synthetic registry and
    never reaches `AutoRebalancer`; `DataMigrator::liveMigrate()` is an
    unwired legacy path whose two `ShardTopology::addShard()` upserts are not a
    fenced durable ownership commit.
  - [ ] **Acceptance — source/writer barrier:** define and execute a durable
    operation/migration assignment; fence the exact owned range before export;
    drain admitted writes; recover and re-establish the fence after source
    restart; reject direct/raw writers and stale epochs. Prove with concurrent
    writes, in-flight commit/abort, crash/restart and stale-token cases.
  - [ ] **Acceptance — staging/publication:** preserve immutable source export
    semantics, ordered resume, and digest verification; import into isolated
    target staging and publish visible data only after the authoritative
    ownership decision. Prove receiver restart, conflicting replay, corrupted
    persisted staging, cancellation and target publication failure.
  - [ ] **Acceptance — authority and reconciliation:** replace process-local
    or two-upsert topology changes with one durable assignment/epoch decision;
    allow `OWNERSHIP_COMMITTED` only from that authority. Persist and reconcile
    unknown cutover outcomes before any conflicting move; define the read/write
    behavior on source and target for every epoch. Prove lost ACK, timeout,
    coordinator restart, partition and stale-owner rejection.
  - [ ] **Acceptance — admin/server composition:** route the actual server
    `/admin/rebalance` operation to the shared `AutoRebalancer` and real
    statuses/results; configure transfer staging, identity bindings and source
    export composition only through explicit startup gates. Reject fake
    time-based completion/status and duplicate operation IDs; add an
    HTTP-to-storage end-to-end test.
  - [ ] **Acceptance — evidence boundary:** register and execute focused unit,
    two-process gRPC/mTLS, crash/reopen and server-to-storage tests. Add a
    representative migration benchmark before claiming throughput or latency;
    performance remains unmeasured by this task.
- [x] replace placeholder S3/Azure/GCS provider bodies in `cloud_backup.cpp` with real SDK-backed upload/download/delete/exists behavior, keeping the callback seam for tests only (Target: Q4 2026)
- [x] replace the synthetic `shard://<id>` fallback in `distributed_transaction.cpp` with explicit endpoint-contract validation before 2PC starts (Target: Q4 2026)
- [x] keep `shard_rpc_client.cpp` simulation fallback out of production paths by making the runtime contract explicit and fail-closed when no real RPC transport is available (Target: Q4 2026)
- [x] tighten deterministic behavior under sustained shard migration and skewed load (Target: Q4 2026)
- [x] expand stress coverage for cross-shard transaction and anti-entropy edge scenarios (Target: Q4 2026)
- [x] improve operator-facing diagnostics for rebalance/repair incident triage (Target: Q4 2026)

### Mid-term (6-12 months)
- [~] re-baseline p95/p99 envelopes for routing, commit, and migration-sensitive paths (Target: Q1 2027)
- [~] broaden benchmark depth for advanced multi-DC and topology-failure scenarios (Target: Q1 2027)
- [~] harden long-run reliability under sustained distributed write pressure (Target: Q1 2027)

### Distributed Maturity Phase 3 — Track 2 Items (Q3–Q4 2026)

These items are part of the next-phase **Track 2: Distributed Systems Maturity** plan
(see `ROADMAP.md §Track 2`). Hard gate per item: deterministic under-load benchmark + `release_critical` CI green.

#### 3.2 Sharding

- [~] **Automatic shard rebalancing on topology change**: when a node joins or leaves the cluster,
  automatically redistribute shards to maintain target balance; rebalancing must complete within a
  configurable time bound without halting query throughput (Target: Q3 2026) — real topology-change logic exists in `src/sharding/rebalance_operation.cpp`, but the end-to-end GA path still requires representative-load validation and bounded rollback evidence
  - Inputs: topology change event, rebalance policy (min-movement / round-robin), target shard count
  - Acceptance: rebalance completes at ≥ 80% throughput of steady-state; no data loss; CTest `release_critical` green
- [~] **Cross-datacenter latency-aware routing**: route cross-shard reads to the replica with lowest
  measured RTT in the requesting DC; fall back to nearest-replica on timeout (Target: Q3 2026)
  - Source status: runtime implementation exists in `src/sharding/locality_aware_router.cpp`; GA status remains pending 3-DC benchmark proof and timeout/fail-closed validation.
  - Acceptance: routing selects correct replica in 3-DC topology benchmark; p99 read latency
    improves vs. random routing; deterministic under-load benchmark result
- [~] **Global secondary indexes (GSI)**: maintain a distributed index over all shards for a user-specified
  field; GSI updates are asynchronous and eventually consistent; index-backed range scan available in AQL (Target: Q4 2026)
  - Source status: functional core exists in `src/sharding/global_secondary_index.cpp`; GA status remains pending full cross-shard invalidation, consistency, and AQL planner proof.
  - Inputs: `CREATE INDEX … GLOBAL` DDL (via AQL DDL extension); field, type, consistency level
  - Acceptance: GSI scan returns correct results for 100K documents across 4 shards;
    AQL `FILTER doc.field == @val USE INDEX gsi_name` selects GSI plan

## Implementation Phases

### Proposed decentralized peer network and dynamic Raft groups (open; not implemented)

This is a proposed target, subordinate to the root `ROADMAP.md` maturity
aggregate and consistent with the module's current fail-closed boundaries.
“No permanent groups” means no fixed operator-maintained roster: active groups
still require a stable `raft_group_id`, durable configuration epoch, and
quorum-committed membership state that survives log, snapshot, and in-doubt
transaction lifetimes. Keep `data_shard_id`, `raft_group_id`, authenticated
`node_id` (bound to mTLS certificate identity), and `raid_group_id` distinct.
Do not implicitly reinterpret `SHARD_ID`, `RAID_GROUP`, or
`RAID_MEMBER_INDEX`.

Discovery (seed/rendezvous, gossip, optional DHT) supplies candidates only,
never authoritative membership, ownership, quorum, or routing. Require an
explicit trust root (for example admin-controlled CA/signing key and seed
hints). Registration authenticates to the currently elected group leader and
is an admission request, not voter admission: quorum commits membership,
new nodes first join as non-voting learners and must verify/catch up from a
snapshot and log before a joint-consensus transition can make them voters.
Removal/revocation also requires committed membership change/fencing; timeouts
and DHT expiry cannot change quorum.

The protocol references below inform boundaries only; ThemisDB does not claim
to adopt their protocols. Tor directory authorities' signed consensus is an
authenticated-directory example, not a fully decentralized trust model.
BitTorrent BEP 5 contact discovery and IP-bound announce token are discovery
inspiration, not node authentication or Raft membership. Do not send quorum
traffic over onion/anonymous routes by default; optional onion/relay transport
is a separately measured later proposal. See
[Raft paper](https://raft.github.io/raft.pdf),
[Tor Directory Protocol](https://spec.torproject.org/dir-spec/index.html),
and [BitTorrent BEP 5](https://bittorrent.org/beps/bep_0005.html).

**Current implementation boundary (not target-state evidence):** the server
opens one global RocksDB/index manager and does not wire the Raft DB resolver;
Entity API writes use the global `SecondaryIndexManager` before the current
RAID branch, and entity/index keys have no shard prefix. The Raft manager
accepts a group ID plus caller-provided replica IDs as initial members.
`RaftConsensusAdapter` now rejects add/remove requests: its former local-only
`CONFIG_JOINT`/`CONFIG_NEW` path was unsafe and no shared durable committed-
configuration apply path for followers was identified. Dynamic membership is
incomplete, not production-safe. Hyperscaler compose
sets `SHARD_ID`, `RAID_GROUP`, and `RAID_MEMBER_INDEX` but does not map a Raft
group; the Kubernetes CRD exposes `shards`, `replicationFactor`, and gossip
discovery separately without mapping DB ownership.

The shared-nothing target requires one isolated local DB/index instance and
non-overlapping data root for each active `(raft_group_id,node_id)` replica.
Raft peers must not share a database, writable volume, or remote DB as
authoritative state; committed commands and verified snapshots converge
independent local copies. Server/storage composition owns these local DB
lifetimes and injects explicit handles into sharding. Persist and validate
group/config epoch/database generation; never bind the global DB resolver
across groups. Gate readiness on identity, committed configuration,
coordinated DB/Raft/2PC restore, and committed-prefix replay. Each distributed
transaction pins participant group/config epochs and keeps unresolved
`PREPARED`/`IN_DOUBT` work recoverable through reconfiguration. A quorum-backed
durable decision precedes phase two; the DB state machine's 2PC decision
no-op advances its DB watermark but does not itself apply the separate
decision-store projection. First E2E release slice: full-copy MIRROR only;
each MIRROR member keeps its own full copy. Parity/striping remains fail-closed
pending deterministic parity commands and separately specified recovery. Keep
`enable_raft_consensus` fail-closed until all gates below pass.

#### Proposed delivery phases and measurable acceptance

- [ ] **Phase A — ADR, identity, genesis, and bootstrap trust contract.**
  Specify group creation/dissolution, the four identity fields and durable
  configuration epoch/database generation, root trust and seed provisioning,
  node authentication, failure/revocation/key rotation, non-empty DB adoption
  or rejection, data/key/index path, and compatibility/migration behavior.
  The [draft ADR](../../docs/architecture/ADR-sharding-peer-identity-genesis.md)
  proposes fail-closed boundaries; it is unapproved and its open gates remain.
  **Accept when** every accepted identity maps unambiguously to one group,
  member, database generation, and trust root; invalid or ambiguous identity,
  duplicate/missing mappings, unsupported key rotation, and non-empty DB
  ambiguity fail before readiness or serving. Add
  `PeerIdentityConfigTests` for missing/aliased IDs, generation mismatch,
  trust-root mismatch, key rotation, and non-empty database behavior.
  The opt-in manager check verifies a versioned group and canonical
  initial-voter manifest with an independently provisioned key before Raft
  construction, then pins that signed identity in the group's first journal
  record. It requires a per-group journal resolver and a callback that
  atomically consumes durable external bootstrap permission per
  `(group_id, node_id)` only when that member's journal is absent. The former
  `bootstrap_groups` field is removed; callers must implement the durable
  one-shot callback, with no static-list fallback.
  Consumption occurs before the remaining manager startup steps and is not
  refunded if a later resolver or Raft initialization fails before a journal is
  created. Recovery requires operator review and a new authorization from the
  external authority; automatic retry or permission recreation is forbidden.
  Existing unbound or mismatched journals fail without migration, and loss of
  a journal does not recreate permission in the manager. This local consistency
  pin is not an authenticated
  journal or anti-rollback mechanism and does not establish committed
  membership, ownership, or cross-shard authorization.
  Phase A and AdaLoRA blob-transfer authorization remain open.
- [ ] **Phase B — authenticated discovery and registration.** Add signed,
  versioned candidate descriptors with bounded validity, identity, and
  endpoint data; seeds, gossip, and optional DHT remain hints. Registration
  reaches the current elected leader over authenticated transport and creates
  only an admission request. **Accept when**
  `PeerAdmissionDescriptorTests` reject invalid certificate/SAN bindings,
  spoofed, replayed, expired, malformed-version descriptors and duplicate
  `node_id`; unavailable seeds do not bypass trust or alter membership, and
  registration cannot independently create a voter.
- [ ] **Phase C — replicated, durable membership application.** Implement
  committed configuration persistence/application identically on every member,
  learner snapshot/log catch-up, joint-consensus add/remove, and revocation
  fencing. **Accept when** `RaftMembershipCommittedConfigTests` compare
  persisted epoch/configuration and member set on every node after restart;
  inject leader crashes before/after each joint/new-config append, commit, and
  apply boundary; verify partitions/quorum loss never create two voter
  configurations; and prove a new node cannot vote before verified catch-up
  and committed configuration.
  `RaftConfiguration::applyConfiguration()` now provides a local transition
  guard: it accepts only a joint entry based on current stable members, then a
  stable entry matching that joint target; exact replay is idempotent and
  conflicting transitions leave state unchanged. This helper is not wired to
  Raft commit/apply, election quorums, durable snapshots, or membership
  authorization, so Phase C remains open.
- [ ] **Phase D — per-group/member shared-nothing DB and index ownership.**
  - [~] In-process ownership guards now reject the same `RocksDBWrapper`
    instance, the same normalized database path, and reuse of one database
    generation across different active Raft groups. The manager also reserves
    normalized per-group Raft journal paths for its lifetime and rejects path
    collisions or reassignment. Direct Windows Debug
    `test_raft_db_state_machine` evidence passed 3/3 focused ownership cases
    and 94/94 tests overall on 2026-12-07. On 2026-12-08, the focused journal
    and DB-isolation/restart filter passed 7/7. The full executable then ran 99
    tests: 98 passed and the test `CommittedPutReplacesMalformedEntityValue`
    failed because it expected a committed PUT to replace a structurally
    malformed preimage. This expectation contradicted the documented
    fail-closed `SecondaryIndexManager::put(..., txn)` contract. On 2026-12-11,
    the test was changed to assert rejection, preservation of the corrupt
    bytes, and an unchanged index/term watermark; rebuilding the F:-drive
    Windows Debug target and running the registered `RaftDbStateMachineTests`
    CTest passed (1/1, 49.23 s; the executable contains 105 GTests). No
    production index-repair behavior was introduced.
    These guards do not reserve roots across processes or hosts, bind a
    cluster-wide topology owner, or establish coordinated
    snapshot/readiness/2PC activation.
  Compose distinct local DB/index handles and non-overlapping data roots with
  durable generation and coordinated snapshot/replay/readiness; route CRUD and
  index mutations through Raft without direct bypasses or shared writable
  storage. **Accept when**
  `RaftGroupDatabaseIsolationTests` show disjoint groups cannot read or mutate
  one another's keys, every peer uses a distinct local data root, shared DB or
  volume configurations fail before readiness, mismatched generations are
  rejected, and readiness waits for DB/Raft/2PC boundaries and committed replay
  to agree; `RaftDbIndexWatermarkTests` verify identical DB contents,
  secondary-index contents, and applied watermark across independent local
  replicas after writes, replay, and restore.
- [ ] **Phase E — epoch-pinned dynamic-group 2PC.** Bind each participant to
  its group/config epoch and preserve unresolved work across membership
  reconfiguration; persist the authoritative quorum-backed decision before
  phase two and restore both the DB watermark and separate decision-store
  projection. **Accept when**
  `DynamicGroup2PCCrashRecoveryTests` crash/restart or reconfigure at
  `PREPARED`, `IN_DOUBT`, durable-decision, and phase-two boundaries, recover
  the same decision and participant set, and never time out into an
  uncommitted decision.
- [ ] **Phase F — first MIRROR E2E release slice.** Run at least three
  independent processes with separate local data roots and no shared writable
  storage, dynamic registration/removal, multiple groups and multi-group 2PC,
  crash/partition/leader-loss/revocation scenarios, chaos and performance
  measurements. **Accept when**
  `DynamicRaftMirrorE2ETests` prove convergence after restart and no write
  success without quorum; multi-group transactions recover the same durable
  decision; and a recorded performance run measures discovery, learner
  catch-up, reconfiguration, and transaction latency under injected faults.
  Parity/striping is not part of this acceptance and remains fail-closed.

**Documentation/work-note gap:** The 2026-12-07 full-sync
`WIKI_STATUS.json` reports 9,634 sources and four changed sources, including
this roadmap; there is still no curated sharding page. Treat the absent page as
missing coverage only: do not hand-edit generated `WIKI_STATUS.json` or claim
curated wiki synchronization. A sharding page remains future work after source
docs stabilize.

### Phase 1: Design / API Contract
- [x] freeze routing/coordination/transaction contracts for current major line — `include/sharding/sharding_api_contract.h` (§1 Routing, §2 2PC Transaction, §3 WAL Durability, §4 Migration/Rebalance, §6 Threading) (Target: Q3 2026)
- [x] define explicit error taxonomy for sharding failure classes — `include/sharding/sharding_api_contract.h` §5 Error Taxonomy: 12+ codes (QUORUM_LOST, COORDINATOR_FAILURE, SHARD_UNAVAILABLE, MIGRATION_CONFLICT, WAL_CORRUPTION, CONSENSUS_TIMEOUT, etc.) (Target: Q3 2026)

### Phase 2: Core Implementation
- [x] complete hardening for routing/coordinator and transaction internals (Target: Q4 2026)
- [x] align repair/rebalance/migration behavior to bounded runtime contracts (Target: Q4 2026)

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for quorum loss, migration faults, and repair failures (Target: Q4 2026)
- [x] unify diagnostics across routing/transaction/operations incident classes (Target: Q4 2026)

### Phase 4: Tests
- [x] expand focused regressions for shard failure, transaction contention, and migration edge scenarios (P6-01: TXC-01..TXC-32 2PC/3PC consistency; P6-02: FLR-01..FLR-20 failover/recovery — in test_sharding_phase6_hardening.cpp; P6-03: FI-01..FI-40 Wave-8 fault injection — in test_sharding_p6_fault_injection.cpp; SCR-01..SCR-16 contract hardening — in `tests/sharding/test_sharding_contract_hardening_focused.cpp`) (Target: Q4 2026 → delivered 2026-07-29)
- [x] extend deterministic stress fixtures for distributed load and topology churn (P6-01/P6-02/P6-03 seed-42 deterministic suites delivered; SCR-01..SCR-16 kShardContractSeed=42) (Target: Q4 2026 → delivered 2026-07-29)

### Phase 5: Performance and Hardening
- [x] define SRG-01..SRG-06 source-level benchmark cases and thresholds in `benchmarks/sharding/bench_sharding_release_gates.cpp` (Target: Q4 2026)
- [?] refresh SRG-01..SRG-06 p95/p99 and throughput evidence from the configured benchmark target; the 2026-08-17 snapshot is historical and SH-BM stub output is not a substitute (Target: Q4 2026 validation)

### Phase 6: Documentation and Acceptance
- [x] core sharding module docs aligned to source-verifiable behavior — `include/sharding/sharding_api_contract.h` freezes all routing/2PC/WAL/migration contracts for v1.x
- [x] roadmap/future planning separated from historical changelog entries

## Production Readiness Checklist

- [x] core sharding surfaces documented and source-verified
- [~] module-level security and failure behavior documented as source/contract surfaces; deployed-path enforcement is unverified
- [x] benchmark mapping documented in performance expectations — `benchmarks/sharding/bench_sharding_release_gates.cpp` (SRG-01..SRG-06)
- [?] remaining hardening tasks closed for failure/transaction/repair edge paths — current tests and deployed behavior were not validated in this follow-up
- [?] release benchmark stabilization complete — historical SRG baseline has not been refreshed

## Known Issues and Limitations

- [ ] Add the authenticated owner-publish RPC and consumer-local follow path (Target: Q1 2027):
  - Extend `proto/sharding/shard_rpc.proto`, `ShardRPCServer`, `ShardRPCClient`, and the
    consumer `DomainFollower`; use `raft_peer_config_resolver` only for Raft AppendEntries/vote
    callbacks, not as an implicit publisher route.
  - Bind `publish` to the exact principal, tenant, domain, base-model digest, and owner shard.
    Reject network `follow`; only the consumer-group leader's `DomainFollower` may verify the
    owner projection's ACTIVE version, exact payload and cursor, then call
    `RaftShardManager::proposeAndVerifyAdapterManifest()` locally.
  - The read RPC currently returns a full shard projection and binds readers only to a shard,
    not a tenant/domain. Limit it to dedicated service identities authorized for that full
    projection; add tenant/domain filtering before granting narrower read access.
  - The state machine checks configured consumer ownership and monotonic owner version/index but
    does not verify the referenced owner publication. The version record has no stable
    per-version publish index; set `owner_committed_index` to the verified owner projection's
    `cursor_index` and validate the exact version/payload there. Caller-supplied owner fields
    are not proof; keep the remote read outside deterministic apply.
  - Tests: reject mTLS identity/tenant/domain/shard mismatches and network `follow`; reject
    inactive or mismatched owner versions; validate owner cursor/version/payload before a
    consumer-local proposal; verify owner leader routing, retry idempotency, and commit/apply
    proof.
- runtime behavior depends on topology size, quorum profile, and migration pressure.
- selected failure and topology-churn edge scenarios need continued hardening.
- benchmark depth should continue expanding for advanced distributed workloads.
- Shared-WAL shipping, source-epoch handoff and snapshot catch-up remain
  explicitly unsupported network capabilities. Current sender state only
  authorizes the immutable configured `primary_id`, replica identity and exact
  endpoint; it is not proof of election membership or retention coverage.
- The WAL HTTP apply route accepts `raw-kv-v1`, supported `entity-v1` batches
  and the bounded `graph-v1` GraphIndex profile. Vector, geo, CDC network and
  PropertyGraph representation/apply paths remain unavailable rather than
  being treated as generic entity mutations.
- Canonical entity-outbox recovery evidence (2026-12-16): a registered Windows
  process-crash test terminates children after the atomic primary
  entity/index/OCC/outbox commit and after durable idempotent WAL append but
  before published-state marking. Reopen proves pending recovery, stable
  operation-ID/LSN reuse, exactly one WAL record and final published state.
  A separate real local mTLS case verifies primary/WAL reopen, receiver
  entity/index/OCC/identity/cursor state and sender ACK reopen. A child mTLS
  receiver test now terminates the process after successful atomic
  entity/index/OCC/marker/cursor apply but before HTTP response transmission;
  the replacement receiver recovers the exact cursor, re-applies as an
  idempotent duplicate, and exposes one durable sender ACK only after retry.
  The symmetric sender boundary is also verified: termination after exact ACK
  validation and before shipping-state publication leaves the binding cursor
  at `0/0`; restart redelivers the same entry, receiver state remains
  byte-identical, and only then is the durable tail ACK/MAJORITY concern
  published. Retention catch-up, source handoff and power-loss durability
  remain open. `WALStorage` now establishes a fail-closed operating-system
  directory-entry flush on Windows as well as POSIX; this closes the
  acknowledged-segment namespace gap but does not prove physical media or
  controller behavior during host power loss.
  Dedicated WAL shipping now reads a bounded checksum-verified disk suffix
  when the in-memory cache no longer contains a replica's requested prefix.
  Physical record/byte bounds and continuity are checked before sending, so
  lagging replicas can catch up without manufacturing a prefix ACK. Shared
  WALs, absent retained segments and zero-capacity caches still halt. Network
  snapshot transfer remains unsupported because there is no receiver-authorized
  snapshot plus exact cursor installation protocol.
  Source membership fencing is explicit for the canonical entity WAL on
  2026-12-17. HTTP/gRPC carry a positive `source_epoch`; receiver
  configuration binds `receiver_source_id` and `receiver_source_epoch`;
  RocksDB cursor/identity markers use epoch-bearing record version 2 and
  reject stale, future or foreign epochs; sender shipping state version 3 binds
  primary, replica, endpoint and epoch. Old records fail closed without
  migration. This is local configured-membership fencing, not replicated
  membership, dynamic election, STONITH or topology authority.
  WAL domain boundary evidence (2026-12-17): canonical dedicated
  `entity-v1`/`raw-kv-v1` is the only domain with the bounded HTTP/gRPC
  producer → receiver RocksDB → marker/cursor → sender ACK path. Typed
  restart tests also pass for dedicated canonical records, shared Transaction
  streams, Metadata, Paxos and TransactionWAL, but those tests establish
  local serialization/replay/domain rejection only. Coordinator/participant
  2PC, Raft journals, Paxos, metadata and cross-shard transaction journals
  retain separate ownership, codecs, retention and recovery. They are not
  silently adapted into the entity transport. Shared-WAL network shipping,
  snapshot install, cross-domain truncation and unified retention remain
  fail-closed.

## Breaking Changes

No breaking sharding contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is scoped to **Wave A — Runtime Reliability First** in the program-level wave model.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full Wave A → B → C → D gate model and exit criteria.

### Wave A Scope for `sharding`
- [~] Sharding source and test/benchmark infrastructure are materially advanced; current execution evidence and project-wide Wave A closure remain open per the root roadmap (Target: Q3–Q4 2026)

### Wave A Exit Criteria (this module's contribution)
- [?] Current deterministic chaos/failover execution evidence revalidated (historical TXC/FLR/FI/SCR suite records do not establish current CI results)
- [?] Fail-closed behavior verified across all distributed paths, including deployed configurations
- [?] Current `release_critical` CI status on `develop`
- [?] Representative-hardware p95/p99 baselines refreshed; 2026-08-17 SRG figures remain historical

### Release-Critical Closure Evidence
- [x] Focused regression closure: TXC-01..32, FLR-01..20, FI-01..40, and SCR-01..16 suites are delivered and referenced in this roadmap.
- [x] Chaos/fault-injection evidence: Wave-8 fault-injection coverage is delivered in `tests/sharding/test_sharding_p6_fault_injection.cpp` and integrated into the gate board.
- [x] Fail-closed verification: thread-safety and lock-order hardening plus multi-shard exact gate validation are complete (`MULTISHARD_GATE_VALIDATION_REPORT.md`).
- [x] Representative-hardware p95/p99 baselines: Wave A baseline refresh completed with SRG-01..06 gates (`benchmarks/sharding/WAVE_A_BASELINE_REPORT.md`).
- [x] `release_critical` coverage: Wave A gate integration and blocker remediation complete for sharding closure (`src/sharding/WAVE_A_CLOSURE_EVIDENCE_BUNDLE.md`).
- [x] Next closure batch: completed 2026-08-17; technical closure evidence consolidated in `src/sharding/WAVE_A_CLOSURE_EVIDENCE_BUNDLE.md`.

### Dependencies on Later Waves
- Wave B performance consolidation depends on Wave A gate closure.
- Wave C security validation depends on stable Wave A runtime behavior.
- Wave D operability hardening depends on all prior waves being gate-complete.
