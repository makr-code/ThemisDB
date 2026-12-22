---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-22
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
  - ../../include/sharding/raft_consensus.h
  - ../../include/sharding/raft_shard_manager.h
  - ../../include/sharding/raft_state.h
  - ../../include/sharding/raft_db_state_machine.h
  - ../../include/sharding/recovery_set_activation_journal.h
  - ../../src/sharding/recovery_set_activation_journal.cpp
  - ../../src/sharding/raft_shard_manager.cpp
  - ../../src/sharding/raft_consensus.cpp
  - ../../src/sharding/raft_state.cpp
  - ../../src/sharding/raft_db_state_machine.cpp
  - ../../src/sharding/raft_two_phase_commit_decision_store.cpp
  - ../../src/main_server.cpp
  - ../../docker/hyperscaler/docker-compose.hyperscaler-sharding.yml
  - ../../deployment/kubernetes/crds/themisdb.vcc.io_themisdbs.yaml
  - ../../tests/sharding/test_raft_db_state_machine.cpp
  - ../../tests/sharding/test_recovery_set_activation_journal.cpp
  - ../../tests/sharding/CMakeLists.txt
  - ../../benchmarks/sharding/CMakeLists.txt
Related_Issue: "#7381, #7493"
Related_Milestone: DOC-WEEKLY-2026-W48
---

> Exact model backend not verifiable from final document text alone.

# Sharding Module - Future Enhancements

> **Status note (2026-10-31):** This is a planning document, not evidence that a feature or
> remediation is currently implemented or validated. Targets and implementation-status statements
> in the historical 2026-07-19 stub-remediation section require source revalidation. **TODO:**
> reconcile outstanding items with the current module roadmap and registered test/benchmark targets.

<!-- Status: current | validated: 2026-07-18 | updated: 2026-07-19 -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md -->
<!-- Issue Link: makr-code/ThemisDB#5620 (development status snapshot) -->

## Scope

- complete the GA hardening pass for routing, topology rebalancing, and GSI behavior already present in source
- verify production semantics under quorum loss, migration churn, and multi-DC latency variability
- convert current runtime logic into formal release-gate evidence on representative hardware
- keep non-production paths fail-closed and explicitly documented

## Design Constraints

- sharding contracts remain backward compatible within major release line.
- routing/transaction outcomes remain explicit and deterministic.
- degraded quorum and operations paths remain observable and non-silent.
- migration/repair behavior remains bounded and diagnosable.
- all non-production paths must be explicitly marked and documented.
- no fallback may silently route to an arbitrary shard when valid latency evidence is absent.
- Raft replicas follow a shared-nothing storage model: each member owns a
  separate local DB/index and data root; no peer shares an authoritative
  database or writable volume.

## Required Interfaces

| Interface | Requirement |
|---|---|
| routing interfaces | deterministic key-to-shard and adaptive routing semantics |
| coordination interfaces | explicit distributed decision and quorum behavior |
| Raft peer transport | Keep logical Raft group IDs distinct from member node IDs; authenticate each RPC peer against the configured member ID before durable vote or append handling |
| replica storage ownership | Server/storage composition injects one distinct local DB/index handle and durable generation per `(raft_group_id,node_id)`; storage roots must not be shared between peers |
| transaction interfaces | stable cross-shard commit/abort contracts |
| operations interfaces | bounded repair/rebalance/migration with observable states |

## Implementation Notes

- tighten parity between topology updates and routing consistency diagnostics.
- standardize incident taxonomy for transaction and repair/rebalance classes.
- expand resilience tests for prolonged migration and write contention traffic.
- broaden benchmark depth for multi-DC and topology-failure scenarios.
- keep the latency fallback semantics fail-closed when no measured RTT is valid under the timeout budget.
- GSI stale-entry invalidation must remain deterministic after shard migration or shard removal.
- Replicate committed commands and verified snapshots between independent
  local stores; never use shared writable storage as a substitute for Raft.

### Shared physical Raft journal ownership

- **Scope:** Extend the caller-owned `WALManagerSharedOwner` pilot to Raft
  journal startup, migration and retention without sharing an authoritative
  RocksDB or data root between Raft members.
- **Design constraints:** one `themis.raft/v1` stream per logical Raft group,
  exclusive dedicated/shared backend selection, strict manifest codec/shard
  identity, authoritative snapshot checkpoints, complete retained suffix,
  monotonic commit/hard state and fail-closed physical-owner poisoning.
- **Required interfaces:** `RaftConfig::shared_wal_owner`,
  `shared_wal_stream_id`, `shared_wal_shard_id`, `RaftLog` shared constructor,
  `WALManagerSharedOwner` registration and strict replay callback.
- **Implementation notes:** the shared Raft journal and CrossShard composition
  slice are implemented. Productive `main_server.cpp` startup now opens one
  `themis_wal` owner for canonical Entity/Graph, HTTP distributed-coordinator
  and LoRA Raft streams, while non-empty legacy journals fail startup. No
  automatic dual-read, rewrite or fallback exists. The remaining migration
  gates are: instantiate the full CrossShard Coordinator/Transaction/Raft
  startup bundle, provide explicit offline migration for retained dedicated
  histories, migrate the remaining Paxos/Metadata/Replication physical
  owners, and establish a cross-stream retention/snapshot fence.
- **Test strategy:** strict codec admission, dedicated/shared rejection,
  hard-state/commit/snapshot close-reopen, authoritative snapshot ahead of a
  local uncommitted suffix, suffix-loss and hard-state regression rejection,
  plus multi-process power-loss evidence after production wiring.
- **Performance targets:** no additional persistent journal owner for Raft;
  reuse one physical append/flush and preserve the existing consensus timeout.
- **Security / Reliability:** snapshot authority must be authenticated by the
  Raft transport path; replay must reject rewritten committed entries and
  rollback. Physical retention remains disabled until every registered stream
  has a durable consumer/snapshot anchor and one atomic retention fence.

### Raft peer transport delivery boundary

The shard protobuf service now defines vote and AppendEntries RPCs. The client
binds its local node ID to the request, checks the configured remote member ID
in the response, verifies the server's DNS SAN through TLS, and enforces a
positive deadline capped at five seconds. The server requires verified mTLS,
maps the authenticated certificate SAN to a configured Raft member, resolves
the requested logical group, and dispatches to the durable `RaftState`
handlers. `RaftShardManager` installs the configured vote, append, and heartbeat
callbacks; without an explicit peer-config resolver the callbacks remain absent
and multi-node consensus cannot obtain quorum.

The acceptance gate is still open. Linux-only two- and three-process test
sources now cover manager-driven election, durable follower append,
follower SIGKILL/restart from the same journal, rejection of a conflicting
persisted log entry, persisted vote rejection, volatile-journal vote/append
rejection, stale-term/partial-prefix rejection, bounded timeout failure, and
proposal failure after both remote nodes are killed, plus separate leader-process
SIGKILL/restart recovery. They have not been compiled or run in the current
Windows benchmark configuration. On 2026-11-26 the five `RaftPeerGrpc` tests
passed once in a Linux diagnostic executable built from current production
translation units without the existing core archive; the reused shard protobuf
archive matched fresh generated sources and compiled objects. See
[ROADMAP.md](ROADMAP.md#raft-proposal-and-follower-prefix-recovery-2026-11-22)
for the build and earlier failover-failure limitations. A clean registered
build, production application snapshot activation and crash-boundary tests
remain required before the gate can close. This
transport does not add conflict repair, safe membership changes, or a
quorum-backed 2PC decision state machine. `RaftSnapshotManager` now has a
`createAndInstall(RaftState&, ...)` overload that keeps local snapshot metadata
aligned with the compacted log anchor. It retains the legacy snapshot encoding
when no extensions are supplied and supports versioned, independently
checksummed extensions otherwise. Publication refuses conflicting same-index
files and reuses a verified matching local snapshot, including after a prior
compaction failure. A failed operation may still leave a published, unactivated
file; recovery must follow the journal boundary, and directory ownership and
retention require external coordination. Windows-focused tests cover these
paths; POSIX and multi-process crash recovery remain unverified.
`RaftTwoPhaseCommitDecisionStore` can capture
and restore committed decisions through that boundary, including the previous
snapshot state and checks for conflicts with the retained log.
Decision-snapshot capture and creation, lookup and all writer paths currently
throw for multi-voter groups until a quorum-bound read barrier is implemented;
multi-voter snapshot restoration remains available. Single-voter authority
remains supported. This intentionally reduces availability and changes
compatibility for multi-voter users.
An isolated Linux root-CMake Debug snapshot using system packages and
diagnostic dependency mode passed CRUD and DB-state-machine CTests but failed
transport and timed out in persistence and 2PC on its first five-CTest run.
All three previously failing CTests passed on retry; the intermittent failures
remain unexplained.
In a later three-repeat run, CRUD, 2PC, persistence and DB state-machine
CTests each passed three times; transport failed on its second repetition
when no follower election marker appeared after leader SIGKILL. A shorter
election-timeout experiment did not fix the failure and was reverted.
`createAndInstallSnapshot()` on the decision store now captures and persists
the named extension with the application snapshot before compacting Raft, then
advances the shared in-memory snapshot state. Callers still choose the snapshot
boundary and supply complete application state; `captureSnapshotState()` stays
available for custom snapshot assembly. Its snapshot-aware constructor
restores the extension from the Raft journal's installed boundary before
returning and fails if that snapshot or extension is missing. Production
CrossShard configuration exposes only a shared `raft_decision_store` and
installs its callbacks as a pair; direct writer/lookup callbacks remain only on
the lower-level `TwoPhaseCommitCoordinator::Config`. The CrossShard callback
fields are removed for v3.0.0, so consumers must migrate to the store factory
and rebuild. `RaftShardManager::createTwoPhaseCommitDecisionStore()` constructs
it for an initialized shard and restores its installed snapshot, but the
application must still call the factory and inject the shared store; no store
is created automatically at manager startup. A durable follower journal-anchor
replacement primitive now exists and preserves a matching suffix or rejects a
conflict with committed history. `RaftSnapshotManager::installTransferredSnapshot()` validates and atomically
stores a size-bounded complete snapshot file. Its chunk overload rejects
inconsistent ordering/counts, incorrect final-chunk markers, empty/oversized
chunks, and SHA-256 mismatches before file mutation. Bounded mTLS
`InstallRaftSnapshot` streaming and automatic tracked-peer catch-up are now
implemented behind explicit server restore and local snapshot-source
callbacks. The sender checks that the source snapshot term matches the Raft
journal boundary before streaming; the C++ client requires that expected term.
`RaftShardManager` tracks its factory-created active 2PC stores
weakly and exposes `restoreActiveTwoPhaseCommitDecisionStores()` to refresh each
live store from the installed snapshot extension. It fails on an anchor mismatch
or a missing extension when live stores exist. The receiver still fails closed
unless the configured installer restores application state, installs the durable
Raft boundary, invokes the 2PC refresh, and only then acknowledges. The helper
does not make application-state activation crash-atomic, and production
application wiring plus multi-process runtime proof remain acceptance blockers.
`RaftShardManager` has opt-in DB apply/replay hooks through a configured
`RaftDbStateMachine` resolver; it reports the durable DB watermark when supplied
and does not substitute the commit index. Replay requires the nonzero DB
watermark's term and command digest to match its retained Raft entry; it fails
closed if that entry is missing or compacted. A coordinated snapshot proof
and recovery mechanism is still required to reopen compacted DB boundaries.
This last-entry check does not prove complete DB/history consistency.
`RaftDbStateMachine::createCheckpointAtRaftBoundary()` now provides a local
RocksDB staging checkpoint when the healthy durable Raft boundary and persisted
DB watermark/generation agree; a retained entry's term and command digest are
also verified. The checkpoint preserves the DB projection, primary MVCC state,
indexes, and receipts at one RocksDB sequence. It is not coordinated with the
Raft snapshot file, 2PC decision extension, or participant recovery state and
does not provide crash-atomic activation.
`RecoverySetActivationJournal` is a local persistence primitive for selecting a
fully staged set: the manifest binds four required artifacts to one configured
Raft group and DB generation, and requires the DB watermark index/term to equal
the monotonically advancing snapshot boundary. The watermark's command digest
is also recorded; the selector validates these declared fields but does not
parse the DB checkpoint to prove its contents match them.
Strict WAL replay, incomplete-tail rejection, synchronous append, immutable
relative paths, and SHA-256 revalidation fail closed without selecting an
older set. The caller must durably stage all artifacts first; this journal
cannot establish that barrier, authenticate the manifest, or prove
anti-rollback, multi-device/power-loss durability, or server startup wiring.
The distributed installer, generation/ownership authority, restore ordering,
and readiness gate remain required before this primitive can close the
coordinated recovery item. The first Windows Debug execution of the registered
`RaftDbStateMachineTests` suite passed on 2026-12-11 (1/1 CTest, 105 GoogleTest
cases, 49.23 seconds), including the exact-boundary checkpoint restore and
invalid-boundary rejection tests. The checkpoint test verifies the restored
2PC receipt, primary MVCC version, secondary-index entry, and exclusion of a
later live write. This execution validates the local staging primitive only;
it does not close coordinated activation, ownership, readiness, or RAID gates.
The registered Windows Debug `RecoverySetActivationJournalTests` CTest also
passed on 2026-12-11 (1/1, 1.40 seconds; 7 GoogleTest cases), covering strict
reopen, monotonic boundaries, damaged-artifact rejection, and incomplete
WAL-tail rejection. This validates only local selector behavior.
The planned non-Windows strict-batch revalidation was attempted under WSL2 on
2026-12-11 using `F:\ThemisDB\build-community-debug-grpc-tests`; CMake
regeneration from the C:-drive source tree did not finish within 17 minutes,
so the build and test did not run. Cross-platform evidence remains open.
A later build attempt reached 808/1038 actions but was stopped before the
peer-test binary or CTest result because another Ninja target was concurrently
using the same F:-drive tree and archiving a large module through WSL's 9p
mount. No Linux pass is claimed; retry only with an isolated, idle build tree.
`themisdb.db.2pc-batch.v1` is now an available, bounded local apply foundation:
it atomically stages multiple PUT/DELETE operations, a durable coordinator/
transaction receipt, and the Raft DB watermark. Identical canonical payloads
at later committed indices skip DB/index mutation while advancing the watermark;
timestamp or payload conflicts fail closed. The positive timestamp is converted
to HLC and written as an identity-bearing primary MVCC-v2 version or tombstone
in the same transaction. This is not complete MVCC history: secondary-index
history and timestamp-bounded reads remain unimplemented, and this batch does
not establish participant wiring or an E2E 2PC result. Windows Release strict
`RaftDbStateMachineTests` passed on 2026-12-05 in 43.23 seconds with reopen,
rollback, retry and conflict coverage.
Next gates remain Participant/server command production, multi-process
Raft/RocksDB crash proof, coordinated receipt/watermark snapshot boundaries,
and cross-platform/repeated evidence.
Production server resolver wiring is
blocked specifically by the missing durable ownership mapping between each
shard group and its distinct database, including stable database-generation
lifecycle. The server opens one RocksDB at `db_path` and one
`SecondaryIndexManager` for that same DB; its sharding startup path handles
shard IDs and metrics but does not start a Raft manager or configure the DB
resolver. Do not bind that resolver to the global DB, since separate shard
groups could share application data and watermarks. Safe wiring requires a
durable per-shard DB mapping with stable generation identity, startup
committed-prefix replay, and readiness gating until recovery completes.
`SecondaryIndexMetadataCache` is now owned by the database wrapper rather than
the process. Focused in-process tests cover different schemas, shared
invalidation, stale cache publication, move, close/reopen and address reuse.
Index schema changes still require external serialization with writes and
transactions; the cache generation check alone does not provide that barrier.
An isolated Windows Release build recompiled all 174 storage-module objects and
linked a new storage DLL; 101 Raft DB, secondary-index and schema-manager cases
passed against it. Other dependent modules were reused, not fully rebuilt;
complete application rebuild and multi-process validation are still required.
A three-replica in-process test with separate
DB roots uses identical pre-provisioned schemas; it is not evidence for
different schemas, authenticated transport, or process-crashes.
Coordinated DB/Raft/2PC snapshot activation, crash-atomic recovery,
multi-process recovery evidence, and RAID/Raft writes remain open; keep
`enable_raft_consensus` fail-closed.
`RaftDbPeerGrpc.ThreeProcessDbApplyQuorumLossAndStartupReplay` exercises
three process-local DBs and journals with mTLS, quorum commit and loss, and
startup replay after a controlled rollback of a closed DB to genesis. Test-only
IPC reads the live DB watermarks and verifies both followers converge via the
leader's normal replication without a test-issued commit RPC. Five repetitions
passed in a Linux direct-source diagnostic build on 2026-11-29. An earlier
manually driven variant passed an isolated CMake adapter using the repository's
test registration and runner scripts, but not the normal target build. One restart-test failure
was reproduced when the isolated follower started an election before a manual
same-term RPC. The test now delays that election and verifies response terms
and persisted votes; the restart filter passed 10/10 and the transport filter
7/7 in the adapter before the later convergence change. A reproduced
two-process restart failure had the same election/term race while its committed
entry remained intact; test-only election delay and hard-state checks passed
15/15 direct-source runs. This does not prove a crash-atomic restore or
production startup, membership, ownership or coordinated snapshots.
An isolated strict Linux root-CMake configuration registered both transport
CTests, but the normal target build timed out after 112/1365 actions. CTest
could not execute either test without the binary. This frozen build snapshot
was later updated with the test source, but its resumed build failed on an
incomplete `McpServer` type in `http_server.cpp`. It did not link or rerun
CTest; this is not evidence that the current server source still fails.
Current `http_server.cpp` with the `c0d244ddaa` fix compiled in isolation
with MCP disabled and WebSocket enabled. The older root-CMake snapshot with
that fix subsequently built the Raft target: the DB CTest passed twice, while
the transport CTest passed once and failed once during leader election. The
failure remains under investigation; the snapshot predates CRUD test changes.
The subsequent three-process CRUD sequence checks entity, unique-index and
watermark convergence through test-only IPC; schemas remain locally
pre-provisioned. Direct-source repetitions were intermittent (8/10 and 19/20,
then 15/15). An isolated Linux root-CMake Debug build of the current test target
succeeded with system packages and diagnostic dependency mode; both registered
CTests passed twice. This is not a strict production dependency build and does
not resolve the earlier instability. Investigate follower RPC deadlines and
replay-connect timeouts without treating
these observations as proof of production reads or crash-atomic recovery.
An isolated manager-group diagnosis reproduced partition read-only state
preventing election after peer return in three controlled in-process runs.
It did not exercise mTLS or independently electing peers. Define and validate a
group-aware recovery mechanism without weakening quorum or local failure
fencing, including authenticated multi-process regression coverage.
Voter-only health accounting has been corrected: a controlled diagnosis showed
a tracked non-voter making the health-based quorum estimate true after a voter
became unreachable, although the subsequent proposal did not commit. Focused
isolated tests cover the correction; a health estimate is not proof of actual
votes, durable acknowledgements or committed membership.
Configured voters initially report healthy without contact; old success is
not fresh authority. An isolated two-term diagnosis reproduced a stale leader
returning no 2PC decision after another majority committed one. Multi-voter
authority operations are now fail-closed until a fresh quorum-bound
decision-read mechanism exists; the diagnosis used durable in-process peers,
not mTLS.
Timestamped coordinator decisions now travel in the shard gRPC COMMIT message
and the participant apply callback receives the exact durable value; zero,
negative and conflicting values fail closed. Matching coordinator/server builds
are required and mixed-version delivery is unsupported rather than inferred.
`CommitTransactionV2` is required; the original endpoint is disabled and an old
server returns `UNIMPLEMENTED` for V2. The participant synchronously records a
distinct `COMMIT_INTENT` entry containing that value
before invoking the storage apply callback; restart recovery preserves it across
failed apply and rejects changed retry timestamps. A first COMMIT without a
positive coordinator-supplied timestamp now fails before intent, apply and
lock release; timestamp-omitting calls can only retry a recovered intent or
acknowledge an already durable COMMIT. Old canonical WAL readers
cannot decode type 9 through the current `PARTICIPANT_2PC` domain boundary.
Canonical explicitly rejects it, while participant accepts lifecycle/maintenance
subset 5/6/7/8/9 to preserve valid historical participant histories. The overlap
on 5/6/7/8 is not a durable stream identity; separate WAL directories and
payload/state validation remain required, and complete physical isolation must
not be claimed. Old-binary type-9 replay remains untested. Rollback requires
external offline fencing, WAL quarantine and reconciliation before an older
process may start.
The local 2PC batch foundation maps the authoritative timestamp into primary
MVCC-v2, but no production participant apply bridge is wired. Production still
requires durable participant apply wiring and a complete timestamp-domain
contract for every write path, secondary-index history and snapshots. Decision,
coordinator, participant and global transaction WAL decoders now reject present
malformed or out-of-range timestamps.
Unified recovery reporting records exceptions from coordinator metadata,
snapshots, or recovery and reports not ready; its `*_known` flags distinguish
partial count sums from complete totals. Callers must enforce that result as a
readiness gate and serialize recovery with coordinator lifecycle operations. The
diagnostic registered GlobalTransactionManager, 2PC and participant-WAL CTests
pass; Raft transport and production release gates remain open.
Fresh isolated repetition failed once in iteration 2 with gRPC
`Deadline Exceeded` in `ThreeProcessQuorumLossAndFollowerRestartPreserveDurablePrefix`;
the RPC method, peer handshake phase and storage/transport cause remain
unresolved. No source fix or timeout increase is justified. A later build
attempt was blocked by an NTFS archive/I/O failure for `libthemis_llm.a`, so
the full CTest repetition could not complete.
Successful AppendEntries responses are bounded to the sent prefix before
proposal-quorum accounting. A focused regression reproduced a commit for an
unsent entry from an overstated ACK before this correction and verifies real
catch-up afterward.
An isolated Windows shutdown probe observed `stop()` and destruction returning
while controlled Raft callbacks remained blocked; it did not execute a
use-after-free. Cancellation, worker lifetime and manager teardown must be
resolved before enabling a shutdown-safe read barrier.
CrossShard has a separate lifecycle gap: isolated probes observed that recovery
or initialization can abort an active PREPARED transaction, and recovery can
proceed after a stop timeout while a worker still runs. Startup-only use is
currently a caller obligation, not an enforced quiescence guarantee. Design a
shared lifecycle gate and safe worker drain before supporting online recovery.
An isolated Linux root-CMake Debug build of the updated persistence, 2PC and
gRPC test targets passed four CTests: 73 persistence, 94 2PC, seven transport
and one CRUD case. System packages and diagnostic dependency mode were used;
this is not a production dependency build.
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
Older binaries cannot read
extension-bearing version-2 snapshots, so downgrade requires explicit state
reconciliation. CockroachDB Parallel Commits remain out of scope until the full
gate passes.
Installing a snapshot on a follower that has fallen behind the compacted log is
tracked separately in [#8348](https://github.com/makr-code/ThemisDB/issues/8348).

## Proposed decentralized peer network (open; not implemented)

The proposed direction is dynamic formation/reconfiguration/dissolution
without a fixed operator-maintained group roster. Active groups still require
a durable, stable `raft_group_id`, configuration epoch, and quorum-committed
membership through the lifetime of logs, snapshots, and in-doubt transactions.
Keep `data_shard_id`, `raft_group_id`, mTLS-bound `node_id`, and
`raid_group_id` separate; do not infer them from existing `SHARD_ID`,
`RAID_GROUP`, or `RAID_MEMBER_INDEX`.

Seed/rendezvous, gossip, and optional DHT discovery find candidates only.
Explicit admin-controlled bootstrap trust, certificate/identity policy, and
registration with the currently elected group leader are required. Admission
is a request, not unilateral leader authority: a learner must verify/catch up
from snapshot and log before a quorum-committed joint-consensus change can
make it a voter. Removal/revocation also needs committed configuration and
fencing; expiry and timeouts cannot alter quorum. Tor's signed directory
consensus and BitTorrent BEP 5 contact discovery inform protocol boundaries
only, not ThemisDB protocol adoption or a permissionless trust model. Onion or
anonymous quorum transport is not the default and would require separate
latency/failure measurement.

The target is shared-nothing: each `(raft_group_id,node_id)` replica owns a
distinct local DB/index instance and non-overlapping data root. Peers never
share an authoritative DB or writable volume; Raft entries and verified
snapshots replicate state between local copies. Durable group/config/database
generation, server/storage-composition ownership and injected DB dependencies,
readiness gated on coordinated DB/Raft/2PC restore and committed-prefix replay,
and epoch-pinned 2PC recovery across membership changes are required. The DB
state machine's 2PC decision no-op does not apply the separate decision-store
projection.
First E2E scope is full-copy MIRROR only; parity/striping and
`enable_raft_consensus` remain fail-closed until all proposed roadmap gates
pass.

This is not current behavior: the server opens one global RocksDB/index
manager and does not wire the Raft DB resolver; Entity API writes use the
global `SecondaryIndexManager` before the RAID branch and entity/index keys
lack a shard prefix. The Raft manager seeds initial membership from caller
replica IDs; the adapter rejects add/remove requests until a shared durable
committed-configuration apply path exists. Direct voter-list replacement through
`RaftState::setClusterMembers()` also throws; it does not validate initial
configuration against durable membership, protect all lower-level APIs, or
repair earlier entries. `RaftState` validates initial voter-list shape before
opening the journal, but that does not establish durable identity or membership.
Dynamic membership is incomplete and not production-safe.
Hyperscaler compose does
not map its `SHARD_ID`/`RAID_GROUP`/`RAID_MEMBER_INDEX` values to a Raft group;
the Kubernetes CRD exposes shard count, replication factor, and gossip
discovery without DB ownership mapping. The complete phased plan, measurable
acceptance, and protocol references are in
[the module roadmap](ROADMAP.md#proposed-decentralized-peer-network-and-dynamic-raft-groups-open-not-implemented)
and [architecture](ARCHITECTURE.md#proposed-target-dynamically-formed-authenticated-raft-groups-open).

**Wiki coverage gap:** the Developer LLM Wiki status dated 2026-11-26 reports
8,128 sources, one unrelated delta, and no curated sharding page. This is a
follow-up coverage item only; generated `WIKI_STATUS.json` is not hand-edited
and no wiki sync is claimed.

## Test Strategy

- unit and integration suites for routing, coordination, transaction, and operational paths.
- regressions for quorum loss, migration faults, and repair edge failures.
- deterministic stress runs for sustained distributed write and rebalance workloads.
- release-profile benchmark runs for mapped sharding targets.
- GA proof: 3-DC latency-routing test, topology churn rebalancing test, and GSI stale-entry test must all pass in `tests/sharding/test_sharding_core.cpp`.

## Performance Targets

- routing p95/p99 should remain stable within the release budget under degraded quorum and migration pressure.
- rebalancing under topology churn must preserve ≥80% steady-state throughput and finish within configured bounds.
- GSI equality and range queries must remain deterministic and bounded under shard churn.
- mapped benchmark manifests reach no-missing-case status for release gating.

## Security / Reliability

- maintain strict bounded behavior for topology and routing transitions.
- preserve explicit failure signaling for transaction and operational faults.
- enforce predictable degradation under shard and quorum failure conditions.
- keep diagnostics actionable for production sharding incidents.
- any route decision made without valid RTT evidence must remain fail-closed rather than silently redirecting to an arbitrary shard.

---

## Stub/Simulation Path Remediation (2026-07-19)

This section documents improvements made to stub and simulation code paths in the sharding module to ensure they are production-ready and properly documented.

### Summary of Changes

All identified stub/simulation paths have been reviewed and improved with:
1. **NON-PRODUCTION PATH markers** - replaced generic STUB/SIMULATION NOTE with explicit NON-PRODUCTION PATH comments
2. **Enhanced diagnostics** - added THEMIS_WARN/THEMIS_INFO logging to identify when stubs are used
3. **Error handling** - improved error messages and validation for edge cases
4. **Documentation** - clarified production deltas and removal plans

### Path-by-Path Improvements

#### 1. **gRPC Fallback Mode** (shard_rpc_client.cpp:127)
- **Status**: ✅ IMPROVED
- **Type**: Explicit in-process transport for test-mode builds only
- **Change**: Client construction rejects `inproc://` and `loopback://` endpoints outside `THEMIS_TEST_MODE`; production mode also rejects them. Non-Minimal release builds require the real shard-gRPC dependencies at configure time.
- **Production readiness**: Non-Minimal release artifacts require the real shard gRPC transport; explicit in-process endpoints are available only in test-mode builds.

#### 2. **In-Process RPC Handler** (shard_rpc_client.cpp:1037)
- **Status**: ✅ IMPROVED
- **Type**: Simulation with injected response handler
- **Changes**:
  - Added one-time warning log when simulation is first used
  - Rejects in-process endpoints outside test-mode builds and in production mode
  - Improved error message for unknown RPC methods
  - Added error logging with diagnostic hints
- **Production readiness**: Available only for test-mode endpoint simulations; multi-node requires gRPC

#### 3. **Shard-Transfer Stream Transport** ([DIS-03 / #8197](https://github.com/makr-code/ThemisDB/issues/8197))
- **Status**: Partial — dedicated mTLS gRPC staging, canonical snapshot
  materialization, and local verified staging reads are implemented. The
  application now also has typed routing-token descriptors, exact immutable
  ring-ownership snapshots, and a process-local MVCC snapshot reader with one
  RocksDB sequence, HLC boundary, bounded output, cancellation, and explicit
  `PUT`/`DELETE`. Focused test sources exist; build/execution evidence is
  pending. The application still needs durable assignment wiring, a restart-
  durable export, enforceable write quiescence, and authoritative fenced
  cutover.
- **Source-export blockers**: The new token and snapshot APIs are not wired to
  existing routing calls or to one another. The snapshot reader does not create
  a durable export or resume checkpoint; a source restart requires a fresh
  migration snapshot. Existing MVCC empty values are tombstones, so empty live
  values cannot be represented by this export API. No durable assignment
  authorizes the range, and snapshot capture does not quiesce concurrent
  writers.
- **Implementation record**: [Architecture and API record](ARCHITECTURE.md#dis-03-routing--und-snapshot-grundlagen)
  documents the implemented typed key/algorithm metadata, exact
  `(predecessor, token]` segments, snapshot sequence plus HLC, explicit
  `PUT`/`DELETE` and separate transport/HA gates. Implementation approval does
  not establish production authorization or cutover readiness.
- **Boundary**: The old `StreamSession` PREPARE callback remains fail-closed and
  is not the rebalance data path. See [API](API.md) and [Operations](OPERATIONS.md)
  for durable acknowledgements, resume, and explicit abort.
- **Remaining work**: Enforce range write quiescence through fenced cutover and
  reconcile lost cutover acknowledgements against the authoritative decision.

#### 4. **Connection Factory** (mtls_connection_pool.cpp:232)
- **Status**: ✅ COMPLETED (v2.0)
- **Type**: Factory pattern for connection lifecycle management
- **Changes**: 
  - Created IEndpointConnectionFactory abstract interface (include/sharding/mtls_connection_factory.h)
  - Implemented MTLSConnectionFactory concrete class (src/sharding/mtls_connection_factory.cpp)
  - Added EndpointConnectionPool constructor overload accepting factory
  - Updated createNewConnection() stub comment to mark COMPLETED
  - Added comprehensive factory-based integration tests (9 new tests)
  - Added deprecation warnings to MTLSClient methods
- **Production readiness**: COMPLETED - Factory pattern fully implemented and tested for v2.0

#### 5. **GPU VRAM Fallback** (shard_resource_manager.cpp:666)
- **Status**: ✅ VERIFIED
- **Type**: Graceful degradation (CPU-only systems)
- **Change**: Renamed marker from STUB/SIMULATION to NON-PRODUCTION PATH (Graceful Degradation)
- **Production readiness**: Acceptable; expected behavior on systems without CUDA/HIP

#### 6. **ONNX Model Predictor** (predictive_detector.cpp:45)
- **Status**: ✅ IMPROVED
- **Type**: Heuristic-based simulation (acceptable fallback)
- **Changes**:
  - Clarified that sigmoid-calibrated heuristics are conservative and acceptable
  - Added THEMIS_INFO log to loadModel() explaining heuristic-based operation
  - Improved documentation noting that this is a valid early warning system
- **Production readiness**: Acceptable for current release; upgrade to ONNX in v1.5+

### Migration Checklist

For operators deploying these modules in production:

- [ ] **Single-node deployments**: All in-process/simulation paths are acceptable
- [ ] **Multi-node deployments**: MUST enable THEMIS_HAS_SHARD_GRPC=1 and deploy real shard peers
- [ ] **Multi-node deployments**: Configure the gRPC staging store, trusted
  assignment and export adapters; keep automatic cutover disabled without an
  authoritative fenced ownership service.
- [ ] **GPU systems**: MUST enable THEMIS_ENABLE_CUDA or THEMIS_ENABLE_HIP for resource-aware scheduling
- [ ] **Failure prediction**: Current heuristic-based detector is conservative; upgrade to ONNX for improved accuracy

### Verification

`tests/sharding/test_dis03_routing_contract_focused.cpp` and
`tests/storage/test_mvcc_range_export.cpp` cover the new source-level
contracts but have not yet been executed.
`StreamSessionTransportFocusedTests` covers the old fail-closed seam.
`ShardTransferStoreTests` and `ShardTransferGrpcTests` target durable staging and
mTLS transport, not production snapshot or HA ownership transitions. DIS-03
remains open until the deployment wiring and cutover evidence are available.

### Next Steps

1. **v1.5 roadmap**: Add ONNX Runtime support and replace heuristic predictor
2. **v2.0 roadmap** (COMPLETED Phase 2):
   - ✅ IEndpointConnectionFactory interface created
   - ✅ MTLSConnectionFactory concrete implementation
   - ✅ EndpointConnectionPool factory-based constructor
   - ✅ Factory-based integration tests (9 comprehensive tests)
   - ✅ MTLSClient deprecation warnings added
   - **Phase 3 (Next)**: Wire factory injection into MTLSClient for production use
3. **Ongoing**: Monitor diagnostic logs from production deployments to validate graceful fallbacks