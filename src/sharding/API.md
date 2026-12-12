---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-12"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/sharding/sharding_api_contract.h`, `include/sharding/shard_router.h`, `include/sharding/consistent_hash.h`, `include/sharding/epoch_fencing.h`, `include/sharding/raft_consensus.h`, `include/sharding/raft_shard_manager.h`, `include/sharding/raft_state.h`, `include/sharding/raft_log.h`, `include/sharding/raft_two_phase_commit_decision_store.h`, `include/sharding/two_phase_commit_coordinator.h`, `include/sharding/two_phase_commit_participant.h`, `include/sharding/shard_rpc_client.h`, `include/sharding/shard_rpc_server.h`, `include/sharding/shard_artifact_fragment_store.h`, `include/sharding/shard_rpc_client_adapter.h`, `proto/sharding/shard_rpc.proto`, `include/sharding/distributed_transaction.h`, `include/sharding/cross_shard_transaction.h`, `include/sharding/mtls_client.h`, `include/sharding/remote_executor.h`, `include/storage/mvcc_store.h`, `include/storage/rocksdb_wrapper.h`, `src/sharding/consistent_hash.cpp`, `src/storage/mvcc_store.cpp`, `src/sharding/mtls_client.cpp`, `src/sharding/remote_executor.cpp`, `src/sharding/raft_consensus.cpp`, `src/sharding/raft_shard_manager.cpp`, `src/sharding/raft_state.cpp`, `src/sharding/raft_log.cpp`, `src/sharding/raft_two_phase_commit_decision_store.cpp`, `tests/sharding/test_dis03_routing_contract_focused.cpp`, `tests/storage/test_mvcc_range_export.cpp`, `tests/sharding/test_mtls_client_cancellation.cpp`, `tests/test_raft_persistence_focused.cpp`, `tests/test_two_phase_commit.cpp`, `src/sharding/epoch_fencing.cpp`, `src/sharding/two_phase_commit_coordinator.cpp`, `src/sharding/two_phase_commit_participant.cpp`, `src/sharding/shard_rpc_client.cpp`, `src/sharding/shard_rpc_server.cpp`, `src/sharding/shard_artifact_fragment_store.cpp`, `src/main_server.cpp`, `src/sharding/distributed_transaction.cpp`, `src/sharding/cross_shard_transaction.cpp`, `tests/test_epoch_fencing.cpp`
Additional canonical references for DB apply: `include/sharding/raft_db_state_machine.h`, `src/sharding/raft_db_state_machine.cpp`, `tests/sharding/test_raft_db_state_machine.cpp`, `tests/sharding/CMakeLists.txt`
Additional canonical references for local recovery-set activation: `include/sharding/recovery_set_activation_journal.h`, `src/sharding/recovery_set_activation_journal.cpp`, `tests/sharding/test_recovery_set_activation_journal.cpp`
Additional canonical references for membership validation: `include/sharding/raft_configuration.h`, `src/sharding/raft_configuration.cpp`, `include/sharding/raft_consensus_adapter.h`, `src/sharding/raft_consensus_adapter.cpp`, `tests/test_raft_configuration.cpp`, `tests/test_raft_consensus_adapter.cpp`
Additional canonical references for AdaLoRA manifest RPC and consumer activation: `include/llm/lora_framework/adapter_manifest_state_machine.h`, `include/llm/lora_framework/domain_follower.h`, `include/llm/lora_framework/adapter_blob_store.h`, `src/llm/lora_framework/domain_follower.cpp`, `src/llm/lora_framework/adapter_blob_store.cpp`, `src/sharding/adapter_manifest_state_machine.cpp`, `src/main_server.cpp`, `tests/llm/test_adapter_blob_store.cpp`, `tests/sharding/test_shard_transfer_grpc.cpp`
Additional canonical references for peer storage identity: `include/sharding/raft_storage_ownership.h`, `src/sharding/raft_storage_ownership.cpp`, `tests/sharding/test_peer_identity_config.cpp`
Related issues: #7093, #7167
Related milestone: DOC-WEEKLY-2026-W45

# Sharding API contract

## Scope and versioning

The normative sharding behavior is specified in `include/sharding/sharding_api_contract.h`; that header states its contracts are stable within v1.x. Its contract and the actual declaration being changed take precedence over this summary.

## Public contract groups

- **Routing:** stable key mapping for an unchanged ring; bounded fallback to the next shard(s), then `SHARD_UNAVAILABLE` when exhausted.
- **Distributed transactions:** participants record prepare state before voting; commit/abort are idempotent; unresolved `IN_DOUBT` work blocks conflicting writes.
- **WAL:** ordered, durable append/replay contract; checksum corruption halts replay with `WAL_CORRUPTION`.
- **Migration:** explicit state transitions, conflict rejection, and rollback/fault reporting for incomplete work.
- **Router calls:** `ShardRouter` accepts resolver/executor dependencies and exposes point operations; `ShardResult.success` must be checked before consuming its data.
- **Raft storage ownership record and manager integration (Phase A/I1):**
  `RaftStorageOwnershipRecord` is a pure, typed v1 contract for the
  `(raft_group_id,node_id)` provisioning binding. It distinguishes placement,
  Raft, node, RAID, database-generation and physical-storage-instance
  namespaces; binds a complete six-role root inventory, versioned trust
  policy, and exactly one authorized-genesis or committed-configuration epoch.
  Canonical encode/decode/validation rejects missing, duplicate, malformed,
  aliased, nested, unsupported, or conflicting input. Decode accepts only the
  exact canonical encoding; unknown versions have no fallback. The digest is a
  deterministic byte identity, not authentication or anti-rollback evidence.
  `RaftShardManager::Config::raft_storage_ownership_resolver` optionally binds
  this contract during `initializeShard()`: canonical validity, requested group,
  local node, durable Raft journal path, and supported DB state-machine
  group/database generation must match before consumer resolution, Raft
  construction, snapshot use, or genesis-permission consumption. The I1 record
  does not encode a voter set or member/epoch mapping, so the manager infers
  none.

### Phase A/I1 ownership-contract boundary

The I1 API in
[`raft_storage_ownership.h`](../../include/sharding/raft_storage_ownership.h)
performs no I/O. It does not create or inspect storage, authenticate a
provisioning record, establish cross-process/host exclusive ownership, reserve
an external fence, activate recovery, or wire `main_server.cpp`.

`validateRaftStorageOwnershipRecord(record, expected)` compares the complete
candidate and independently provisioned expected binding. All fields must
match; there is no partial or legacy fallback. Equal text in different typed
identity namespaces is permitted because the type determines namespace; equal
or nested canonical root paths are rejected.

Focused `PeerIdentityConfigTests` and affected manager tests cover deterministic
round trips, manager resolver fail-closed behavior and DB/journal binding, both
authorization forms, duplicate JSON keys/roles, unknown versions, malformed
identities, incomplete/aliased roots, noncanonical encodings, and exact
expected-binding comparison. These tests are contract evidence for I1 only.
They do not close Phase A or the I2 storage-fencing, trust-authentication,
genesis-publication, recovery, or production-composition gates.

### Bounded Phase A/I2 increment

`RaftStorageLocalFence` is a concrete RAII local exclusive fence for the six
required roots. Acquisition requires existing canonical roots, rejects
duplicate/nested native paths and duplicate stable storage objects, inspects a
stable device/object identity, rejects known network/removable/unsupported
filesystems, and uses non-reparse/`O_NOFOLLOW` OS file locks with hard-link
checks. It retains the native handles for its lifetime. A current-fence
reinspection is part of proof validation.

`IRaftStorageOwnershipAuthority` is the pure public external authority contract.
Its deployment implementation must authenticate an exact, time-bounded
`RaftStorageOwnershipFenceProof` binding both the canonical record digest and
the exact local-fence descriptor. When
`raft_storage_ownership_resolver` is configured,
`raft_storage_ownership_authority` is mandatory. The manager acquires the local
fence and obtains/validates the external proof before resolving consumers or
constructing Raft. Missing authority, exceptions, denial, mismatched/stale
proof, or a changed fence fails closed. Unconfigured ownership integration
retains existing behavior.

The local OS locks are **not** cross-host authority. No external authority
implementation, server wiring, recovery activation, lease-renewal protocol, or
cross-host evidence is supplied by this increment. A deployment must
provision the concrete authority and prove stale-host fencing. This bounded
slice does not claim Phase D/I2 completion or production readiness.

### Sharding WAL type domains

`WALManager` keeps the historical constructor and `WALEntry::deserialize(bytes)`
canonical contract: only logical types 1 through 8 are accepted. Typed sharding
facades must use the additive
`WALManager(config, WALTypeDomain)` constructor with an exclusive domain:
Paxos accepts only persisted values 110..116, metadata accepts 120..122, and
the transaction facade accepts 130..137. The domain is checked before append
and before a recovery callback is invoked during startup, so foreign and
unknown bytes fail closed without reaching coordinator, participant, or
cross-shard consumers that otherwise intentionally ignore unrelated canonical
records. The historical one-byte payload format, directory names, and LSN encoding are
unchanged for dedicated stores. There is no migration fallback.

An explicitly configured exception is the bounded shared-WAL pilot:
`WALManagerSharedOwner` opens one physical `WALStorage`, and exact
`shared_stream_id`, `shared_codec_id` and `shared_shard_id` values lease
participant, metadata, canonical coordinator or transaction lifecycle domains.
The allowed matrix is
deliberately closed:
`themis.2pc-participant/v1` maps only to `PARTICIPANT_2PC`, and
`themis.metadata/v1` maps only to `METADATA`, while
`themis.2pc-coordinator/v1` maps only to `COORDINATOR_2PC` and
`themis.transaction/v1` maps only to `TRANSACTION`. Other codecs and
codec/domain crossings fail before a consumer lease is registered. Transaction
lifecycle payloads are validated on append and strict reopen, including
transaction ID, protocol range, participant fields and vote type. This codec
does not validate terminal decision transitions; canonical 2PC decisions
remain owned by the coordinator stream. `TransactionWALConfig` requires a
snapshot directory in either mode, requires `sync_on_write` to match the
shared owner, and rejects both incomplete owner/stream/shard bindings and a
second dedicated WAL directory. Physical
sequence 1 is one versioned, checksummed manifest containing the complete
canonical stream, codec and shard registration, including streams with no user records.
Every shared data record is a versioned envelope carrying stream, codec and
shard identities. Recovery validates the entire physical directory against the
owner's complete registration before returning the owner; missing or unknown
identities and old unmarked records fail closed. Logical stream cursors use the
global physical sequence, so gaps are expected rather than contiguous stream
numbers. The owner serializes append and sequence assignment together before
encoding the payload, eliminating speculative per-consumer LSN values. The
owner enforces `max_recovery_records` and `max_recovery_bytes` against live
cache growth before I/O as well as during reopen. A failed capacity admission
adds no physical record; a result failure or exception after possible I/O makes
the whole owner fail-closed. A consumer's replay callback/publication failure
also globally poisons the owner, so other registered streams cannot continue
ACKing around invalid history. Shared checkpoint/retention/truncation is
disabled. A successful local
append/flush is not a 2PC quorum acknowledgement and does not imply DB apply.
At most one `WALManager` consumer can lease a registered stream at a time;
duplicate consumer construction fails closed. Arbitrary codecs are not
interpreted.
In shared-owner mode, `WALManager::read()` and `readRange()` check owner health
before returning their bounded cached history. Calls beginning after owner
poison fail with `std::runtime_error` until strict reopen; a read that observed
the healthy owner before a concurrent poison may complete before that
invalidation takes effect. Dedicated-store reads are unchanged.
`TransactionWAL::readEntries()` propagates owner-health, replay, and payload
decoding failures instead of converting them to an empty result. Recovery
callers must treat these exceptions as fail-closed and keep the affected
service unavailable rather than replaying from an assumed-empty prefix.
Participant records are decoded and state-validated in physical stream order
before shared append acknowledgement and during strict owner reopen. The
owner and dedicated consumer use the same canonical transition evaluator:
`COMMIT_INTENT` requires matching PREPARE state, identity and immutable
timestamp; terminal coordinator/timestamp conflicts fail closed; and terminal
historical records without PREPARE remain accepted. Duplicate PREPARE retains
the historical consumer contract: after the phase discriminator is checked,
redundant fields are ignored. A shared-owner transition candidate is not
published before I/O, so a semantic rejection leaves the owner healthy;
failures after possible I/O still poison the whole owner until strict reopen.
Per-stream state is bounded by the owner's configured physical recovery limits
and stores only transaction identities/recovery fields, not another WAL-history
copy. Legacy COMMIT records may omit a timestamp and CHECKPOINT remains
payload-neutral.
The `TwoPhaseCommitCoordinator::Config` opt-in binds one coordinator to a
registered shared stream whose manifest shard identity must equal its
`coordinator_id`; configuring both the shared owner and a dedicated
`wal_directory` is rejected. Coordinator records are decision-validated in
physical order on append and strict reopen, including stream identity,
immutable COMMIT/ABORT decisions and positive COMMIT timestamps. This is
caller-owned dependency injection only; it does not create a replica-wide
owner or change dedicated coordinator WAL behavior.
The Windows Release `TwoPhaseCommitFocusedTests` registration passed on
2026-12-06 (35.92 s), including the real-file shared coordinator close/reopen,
stream-isolation, duplicate-consumer and semantic/identity rejection cases.
Changing the shard assignment of an existing or empty stream fails strict
recovery; a consumer cannot adopt another shard's committed history.
The manifest is a single frame, bounded by `max_manifest_bytes`, and counts as
one record and its exact payload size against recovery/live limits. Initial
creation and strict reopen explicitly call durable flush before owner
publication regardless of `sync_on_write`. Older segments rely on the
successful rotation fsync, while this publication barrier synchronizes the
active segment. A duplicate/missing/corrupt manifest, unexpected old
per-stream registration, or incompatible version/set fails closed without
repair, legacy interpretation, dual write or automatic migration. Windows
process-crash evidence covers termination after acknowledged synchronous
appends to two streams and strict reopen, plus a three-domain child/parent
recovery across at least two segments at the acknowledged completion boundary.
Neither test covers interruption during write/flush or during rotation, or
power loss.
The post-append owner-exception and manager-publication exception cases run in
the test-enabled Windows build and pass when guarded test hooks are active.
They use RAII environment restoration. This source result must not be
generalized into a separate production-build contract. Initial and reopened
manifest publication also fail closed under an injected Windows `_commit`
failure in the test-enabled build. Windows Release
`TwoPhaseCommitParticipantWalTests` now also exercises injected failure after
the data-frame header and injected data-record `_commit` failure. The first
case verifies rollback to the manifest prefix and successful append after
strict reopen; the second verifies that the append returns no success, blocks
the shared owner and other consumers, and that strict reopen recovers the
complete physical record whose durability was uncertain. These are
deterministic test-hook results, not process termination inside a syscall or
power-loss evidence.
`MetadataShardConfig` exposes the owner and stream as explicit opt-in fields.
`MetadataShardConfig::data_dir` remains the snapshot base; shared mode creates
no `data_dir/wal` directory and never creates a central owner or migrates a
dedicated metadata WAL. The manifest-bound `MetadataShardConfig::shard_id` is
passed as `shared_shard_id`. Metadata operation JSON keeps its dedicated
shape and does not add a redundant top-level `shard_id`; the authoritative
binding is the checked stream envelope and manifest registration. Shared
metadata payloads are validated with `MetadataWALEntry::fromWALEntry()` at
Owner append before physical I/O and during strict Owner reopen before
publication. Required fields `partition`, `key`, `value` and `version`, their
recovery-relevant types, and the defined partition range are mandatory;
additional fields remain tolerated for dedicated-history compatibility.
`MetadataWAL::initialize()` invokes that decoder even with an empty caller
callback. `MetadataWAL::writeEntry()` applies the same conversion and decoder
before dedicated or shared physical append, so invalid producer-side enum
values cannot be persisted and acknowledged. Invalid payloads therefore cannot
receive a synchronous append ACK and cannot poison the Owner merely through a
pre-I/O rejection.
metadata writes remain synchronous:
MetadataShard forces its WAL policy to `sync_on_write=true`, and an owner with a
different policy prevents initialization. A capacity admission rejection
returns failure without an asynchronous acknowledgement and does not poison
an owner that remained free of uncertain I/O.

Metadata recovery callbacks receive all records in physical order before the
bounded per-stream serving cache is evicted. Global LSN gaps assigned to other
streams are valid. `hasCompleteRecoveryReplay()` reports physical replay and
owner health; `readCompleteHistory()`/metadata raw-history reads additionally
require complete retained serving history and fail after eviction.
`MetadataWALConfig::max_in_memory_entries` and
`MetadataShardConfig::max_wal_in_memory_entries` configure only this decoded
serving cache; both default to 10,000. Zero retains no entries and does not
mean unlimited retention. Full physical startup replay remains unchanged, but
`MetadataWAL::readEntries()` fails closed when the requested prefix was evicted.
`MetadataWAL::readEntries()` uses the inclusive start contract: a request for
the oldest retained LSN succeeds, while any request preceding it fails rather
than silently returning a suffix. Physical segment rotation does not change
the current logical `LSN(1, sequence)` mapping. After
another consumer poisons the owner, existing `WALManager::read()`/metadata
`get()` objects are not atomically invalidated: they may still return already
cached or installed state. This is an acknowledged read-contract limit;
all append/flush acknowledgements and `hasCompleteRecoveryReplay()` become
fail-closed through owner health.

Coordinators, Raft, replication and other domains must retain separate
directories until their own reviewed integration exists. There is no
production-wide owner constructor or replica startup wiring in this increment.

The explicit domain overload and shared metadata configuration fields change
public C++ layouts/constructors. Rebuild WALManager, metadata shard/WAL, owner,
tests and their consumers together; the old constructor and null-owner path
remain source-compatible and retain dedicated behavior. Relinking a subset
against older binaries is unsupported.
The shared-owner pilot adds fields to `WALManagerConfig` and participant
`Config`; consumers using either public C++ header must be rebuilt together.
Because canonical type 7 is the `WALManager::checkpoint()` record, Paxos,
metadata and transaction domains reject that operation. `PARTICIPANT_2PC`
explicitly admits CHECKPOINT as a recovery-neutral legacy maintenance record;
participant instances may therefore preserve historical checkpoint-bearing
WALs. Other custom domains continue to require domain-specific maintenance.
`PaxosWAL::compact()` is currently fail-closed:
it returns false without writing a marker or deleting segments.
`WALStorage::checkpoint(true)` is segment-granular, but a logical tail LSN
alone cannot prove that an independently created snapshot is durable,
installed, valid, and selected by startup. The Paxos snapshot path currently
publishes a checksummed file, yet does not bind it to WAL cleanup through a
durable manifest; either deletion-first or marker-first ordering exposes a
crash/append-failure window. `WALManager::truncate()` therefore throws without
changing cache or files until a crash-safe snapshot-install protocol exists.
Metadata and transaction facades currently expose no logical or physical WAL
checkpoint operation; their consumers own snapshots separately.

`RaftConsensusAdapter::propose` returns the index assigned by the Raft proposal only
when the existing quorum mechanism reports commit; it no longer guesses the next
index or reports a failed proposal as successful. Except for reserved operations
rejected before append, a missing result does not prove an operation can never
commit after leadership changes. This synchronous path can block in its replication
callback and does not establish durable network replication.
`RaftState` promotes a candidate on its self-vote only when membership contains
exactly that one node. Multi-node elections now send `VoteRequest` values through
the configured `VoteRequestCallback`; only responses with the expected voter ID
and election term count, and a higher-term response steps the candidate down
after durable hard-state persistence. Candidates retry after an election timeout.
The vote handler rejects candidates outside the configured membership and
candidates with a stale log, and requires a healthy durable journal before a
multi-node vote can be granted. A multi-node candidate also refuses to start
elections without its own healthy durable journal, including through direct
`RaftState::becomeCandidate()` and `startElection()` calls; those methods throw
before changing election state if the journal is missing or unhealthy. Volatile
single-node elections remain supported.
Vote requests and AppendEntries now reject local peer IDs and zero request
terms; standalone heartbeats reject zero terms. Vote log anchors must have
index and term both zero or both positive, and AppendEntries rejects zero-term
entries and invalid previous-log anchors. These are behavioral restrictions
for malformed requests; callers must supply authenticated remote identities and
valid Raft terms. An authenticated configured remote peer's higher term is
still persisted before rejecting a malformed log anchor or entries. These
checks do not repair previously persisted malformed journal data.
On reconstruction, `RaftState` rejects journals whose retained log or snapshot
term exceeds durable hard state, a nonempty log entry or snapshot with term
zero, retained terms that regress or conflict with the snapshot anchor, or a
persisted vote in term zero. It checks the retained entries after journal
replay, not branches removed by truncation. This is a startup behavior change:
callers must repair or replace inconsistent journals through an independently
verified recovery procedure; no automatic migration or repair is provided.
This term validation does not prove that recovered membership, DB state, and
2PC projections agree. `RaftLog` used independently does not perform this
`RaftState` recovery validation.
`RaftState::receiveVote()` now requires the originating election request's
term, checks it against the current candidate term under the state mutex,
ignores unknown or local voter IDs, and promotes under that same mutex. A peer
contributes at most one vote. Callers must authenticate peers and validate the
response term before passing the original request term. The signature change is
source- and ABI-incompatible: consumers must rebuild and must not substitute a
freshly read current term for the originating request term.
`RaftState::becomeFollower()` ignores older terms. Heartbeats accepted through
`RaftConsensus::receiveHeartbeat()` must identify a configured remote member,
carry a non-stale term, and have a healthy durable journal. Membership and term
checks, follower transition, leader identification, and timeout reset occur
under the state mutex; higher terms are persisted first. The transport caller
must authenticate and bind the sender identity. AppendEntries responses from
non-members are rejected even if separately tracked as replicas; a strictly
higher peer term is checked atomically and persisted before step-down.
Delayed vote responses can likewise advance the term even if the original
election has ended. Multi-node higher-term response handling requires a healthy
durable journal. Separate from a transient partition restriction, persistence
and leader-side committed-apply failures latch `isReadOnly()` for the lifetime of the consensus
instance, including stop/start, and cannot be cleared by heartbeats, partition
updates, or callback replacement. Transient partition restrictions can still
clear after quorum recovery. Proposal append, commit, success reporting, and
local-failure latching are synchronized: a proposal cannot newly commit or
report success after the failure latch is set. An in-flight entry can already
have been appended or committed, so failure remains an indeterminate outcome.
Follower AppendEntries requests are serialized through committed-prefix apply
and acknowledgement. While follower apply is pending, elections and votes are
deferred; a higher authenticated peer term is still persisted. Failure latches
the follower read-only, prevents subsequent votes, elections, AppendEntries
acknowledgements, and `RaftState::installSnapshotFromLeader`, and is not
cleared by replacing the callback. Previously, retrying after callback replacement
could succeed on the same instance; callers must now reconstruct and recover it.
The callback must not re-enter follower `handleAppendEntries`; slow callback
execution delays other AppendEntries and has no built-in deadline. These
in-memory latches are not persisted across reconstruction. A consensus-side
failure also steps down and latches `RaftState`, blocking its election, vote,
AppendEntries acknowledgement, and snapshot-install entry points. Already
running follower apply cannot acknowledge after that latch. `RaftState::getLog()`
now returns only a borrowed `const RaftLog&`; individual reads are synchronized
but sequences of reads are not atomic. Removing its mutable overload breaks
C++ source and binary compatibility: callers must migrate mutations to the
appropriate state-owned operation and rebuild. Snapshot metadata updates and
local compaction throw before changing the journal while follower apply is
pending or a local failure is latched. Local snapshot publication never replaces
an existing file at the same index: a valid file with matching boundary, payload
checksum, size and extensions may be reused; conflicts fail. Transferred files
also use no-replace publication, and a publication race may require retry.
Directory ownership and retention still require external coordination between
managers. This does not make snapshot creation crash-atomic: a failed operation
can leave a newly published file without advancing the journal boundary.
Recovery must select the journal's installed boundary rather than the newest
file. `RaftShardManager` replays the committed prefix
before publishing a reconstructed instance when its DB
state-machine resolver is configured; other construction paths must provide
their own validated recovery before production operation. The changed
`RaftState` and `RaftConsensus` object layouts are ABI-incompatible; C++
consumers must rebuild.
The shard gRPC service now
exposes `RequestVote` and `AppendEntries`; `ShardRPCClient` requires verified
mTLS, a configured local node ID, an expected remote member ID, a verified DNS
SAN for the server certificate, and a positive timeout capped at five seconds.
AppendEntries is bounded to 256 entries, 1 MiB per command, and 3 MiB aggregate
command payload.
The server maps the authenticated client certificate SAN to a configured member,
resolves the logical group, checks membership, and only then calls the durable
`RaftState` handlers. Responses must identify the configured remote member.
`RaftShardManager` can construct those clients through
`raft_peer_config_resolver` and installs vote, append, and heartbeat callbacks.
Without that resolver, multi-node elections and proposals remain fail-closed.
The read-only `GetLoRAManifestState` RPC requires verified mTLS, an explicit
certificate-identity-to-principal-and-shard binding, a local Raft-group
resolver, and a resolver for that group's registered
`AdapterManifestStateMachine` committed-entry consumer. It serves only a READY
projection whose durable cursor matches the local committed index and boundary
term, rechecks the commit index before responding, and caps the projection at
16 MiB and the deadline at five seconds. The client verifies canonical JSON,
shard/cursor consistency, and SHA-256; this digest is transport integrity, not
membership proof or blob-transfer authorization. The opt-in `lora_manifest_rpc` main-server block supplies these resolvers from
pinned federation and mTLS identity configuration. The endpoint remains
unavailable unless that block is configured and the local shard has a matching
durable federation voter set.

`PublishLoRAManifest` is the authenticated owner-publish operation. It requires
verified mTLS and an explicit certificate binding to one owner shard, tenant,
proposer node ID and base-model digest. The server repeats those values outside
the canonical JSON and rejects mismatches; only `op=publish` is accepted, and
the local owner-publish handler must use
`RaftShardManager::proposeAndVerifyAdapterManifest()` to prove quorum commit
and consumer apply. The response returns the owner Raft index/term and canonical
applied projection only for `applied=true`; it does not transfer blob bytes,
authorize consumers or activate runtime aliases. `PublishLoRAManifest` does not
replace local consumer `follow` reconciliation. The host wiring gate remains:
`main_server.cpp` must construct the real manager, state-machine resolver and
publish bindings rather than configuring an isolated transport-only endpoint.
An explicitly enabled `lora_manifest_rpc` host block now performs that wiring
from pinned federation and mTLS identity configuration. The implementation
remains fail-closed until the block is configured and the local shard has a
matching durable federation voter set.
The optional consumer reconciliation path requires an owner RPC endpoint and
tenant/domain/base-model binding authorized by the pinned federation's exact
owner and consumer shard mapping. It verifies the owner's ACTIVE projection,
fetches missing CAS content over the authenticated owner endpoint. The owner
streams verified CAS ranges and the consumer writes them into exclusive,
store-managed staging; neither side allocates a full payload-sized memory
buffer. The consumer verifies complete-file SHA-256, size, chunk geometry and
Merkle root against each manifest artifact, then durably establishes local
retention before proposing its local Raft `follow`; runtime activation occurs
only after consumer apply proof. The current RPC is non-resumable and has a
30-second deadline cap. Missing or corrupt content, retention failure, an
unapplied follow or runtime rejection does not mark the consumer reconciled.
This is source-level host wiring, not evidence of a complete multi-process
owner/consumer E2E or production readiness.

`RaftShardManager::initializeShard()` resolves its configured adapter-manifest
state machine before Raft construction/start and before consuming one-shot
genesis bootstrap permission. It creates and registers the named apply/snapshot
consumer from that exact instance. Callers must configure the delegated command
prefix and must not separately register an adapter-manifest consumer in
`committed_entry_consumers`; conflicting configuration, resolver failure or a
missing prefix returns `false` without registering or starting the group. The
resolved state's logical shard ID must also exactly match the requested group.
This removes resolver/consumer-instance and group-identity mismatch at startup,
but grants no cross-shard authority or membership.

### AdaLoRA CAS blob transfer status

`RaftShardManager::Config::genesis_signature_check` is an explicit opt-in
startup signature check, not group authorization. The operator provisions a
raw Ed25519 public key independently from peer CA/mTLS and a group-keyed
`GenesisManifest`. Version 1 signs the domain-separated, length-prefixed bytes
specified by `GenesisManifest::signingBytes()`: group ID and the complete,
strictly sorted initial voter set. IDs are bounded ASCII tokens and duplicate
or unsorted manifest voters are invalid. Caller voter order is immaterial.
Missing manifests, keys or signatures, mismatches and invalid signatures reject
initialization before Raft construction or peer resolution. Provisioning and
private-key custody are the operator's responsibility. The opt-in also requires
`raft_journal_path_resolver` to return a non-empty, distinct durable journal path
for each group. Its first record pins a SHA-256 digest of the verification key,
signed manifest bytes and signature. An absent journal can be created only
after `consume_genesis_bootstrap_permission` atomically consumes a durable,
group-and-member-specific one-shot authorization from an external authority.
Each initial voter requires its own permission for its own journal. The callback
is invoked only when the resolved local journal path is absent; existing empty,
unbound, corrupt or mismatched journals fail closed without invoking it. A
missing callback, denied authorization or path-inspection error rejects
initialization. The external authority must retain consumption independently
of this manager and the journal file; there is no recovery fallback or
migration. Permission consumption precedes the remaining startup steps and is
not refunded if a later resolver or Raft initialization fails before creating
the journal. After reviewing the failure, an operator must obtain a new
one-shot authorization from the external authority before retrying. This
removes the `bootstrap_groups` configuration field and is a source/ABI break:
callers must provide the durable one-shot callback; no static-list compatibility
path remains.

Journal compaction and snapshot installation preserve the binding. The record
is a configuration-consistency pin protected by the journal's existing
checksum, not an authenticated journal, and it does not prove committed
membership, prevent rollback, establish storage ownership or confer a
cross-shard grant. The generic server does not configure this opt-in. The
Phase A trust and recovery gates remain open, and the blob-transfer restrictions
below are unchanged.

The generic `TransferBlob(BlobTransferRequest) -> stream BlobChunk` and
`VerifyBlob` declarations are not implemented by `ShardService`; calls currently
receive gRPC `UNIMPLEMENTED`. They are not an AdaLoRA transport contract and
must not be treated as an authorization or storage path. `BlobChunk` remains
defined because the independent local `BlobTransferHandler` consumes that
message; AdaLoRA transport must not route through that handler. Replacing the
unimplemented generic RPC declarations with an AdaLoRA-specific CAS wire
contract will be an intentional, breaking protocol change, with no legacy or
migration path.

No AdaLoRA `TransferBlob` path is enabled until source authorization can be
proven. `RaftConsensus`/`RaftState` currently accept initial membership from
caller configuration and document that it is not durable committed
membership. Election, proposal-acknowledgement, and health quorum checks now
pass distinct voter identity sets through `RaftConfiguration::hasQuorum()`
instead of accepting a scalar acknowledgement count. Runtime quorum evaluation
is still constructed from the caller-supplied stable voter list;
`RaftConfiguration`'s joint rules are not activated by committed Raft entries.
Configuration entries are not applied, snapshotted, or replayed, and learner
catch-up is absent. Direct `setClusterMembers()` still fails closed.
`RaftConfiguration` does not persist or establish committed membership. The
`AdapterManifestStateMachine` projection is committed and
cursor-checked, but its version `voters` field is validated against pinned
static federation configuration. That field therefore cannot independently
prove the source group's actual committed voter set. `GetLoRAManifestState`
authenticates a metadata reader and returns the projection; it does not grant
blob-read authority. `AdapterBlobStore::PublicationGrant` is local retention
metadata only and is never authorization.

Consequently, neither same-shard nor cross-shard transfer is currently
authorized: the same-shard path lacks an independently committed voter proof,
and cross-shard transfer additionally lacks a committed source-to-destination
grant/owner-fencing proof. There is no seed-grant protocol. Configured consumer
shards, static federation entries, and local publication grants must not be
used to fill either gap. Calls must remain unavailable rather than return blob
bytes until the authority model is represented in committed state and bound to
the authenticated mTLS node identity.

The bounded transport requirement for a future implementation is CAS-only
range streaming in exact 1 MiB Merkle chunks, at most 256 chunks per RPC stream,
and an effective request deadline no greater than five minutes. The request
must bind the source group, committed adapter/version, artifact digest, format,
size, chunk geometry and requested range to the source's fresh committed
projection. The server must reject unauthenticated or unmapped peers,
uncommitted/stale versions, metadata mismatches, invalid or overflowing ranges,
missing/corrupt source bytes, malformed proofs, cancellation, and deadlines;
the client must reject inconsistent frames and partial streams. Resume may
reuse only durable chunks already verified against the exact artifact Merkle
root. The local `AdapterBlobStore::fetchRangeToSink()` now verifies the full
file once per bounded range and provides individually verified Merkle proofs;
it has no peer authorization, RPC deadline, or stream correlation. The
transport and authority requirements above remain unimplemented.

`RaftShardManager::initializeShard()` uses its `shard_id` argument as the
logical Raft group key; the local voting member is the node ID in
the nested `RaftConfig::node_id` field of `RaftShardManager::Config::raft_config`.
Existing configurations must set this local node ID; no group-ID fallback is applied.
Membership must
contain that non-empty local ID exactly once, and all member IDs must be unique
and non-empty. The group ID is never substituted for a node identity.
`RaftConsensusAdapter::initialize()` also rejects an empty local ID, empty or
duplicate member lists, blank member IDs, and a member list that omits the local
node before constructing Raft state. `RaftConfiguration` rejects empty initial
sets, malformed stable/joint configurations, duplicate additions, absent
removals, and removal of the final voter without changing its prior state.
`applyConfiguration()` now accepts only an adjacent stable→joint→stable
transition based on the current member sets; exact replay is idempotent and
conflicting transitions leave state unchanged. This helper remains local: it
does not authenticate the node, perform leader admission, or replicate or prove
committed membership changes.
`RaftConfiguration::getQuorumSize()` now throws `std::logic_error` for a joint
or uninitialized configuration instead of returning a misleading scalar. This
is a behavioral incompatibility for callers using those states. Use
`hasQuorum()` with authenticated voter IDs to check both majorities in one
local configuration snapshot; it ignores nonmembers. Neither method proves
that configuration is committed, and separately synchronized calls can observe
different configurations. Actual election and commit paths do not yet apply
joint-consensus membership.
The lower-level `RaftState` constructor also requires a non-empty local ID and
a non-empty list of unique, non-empty voters containing that ID. It throws
`std::invalid_argument` before opening the journal when this contract is
violated; `RaftConsensus` propagates the same error. Callers that previously
supplied invalid configurations must fix them. This is structural validation,
not proof that the supplied voters match the durable configuration on restart.
`RaftConsensusAdapter::addNode()` and `removeNode()` now log and return false
without changing membership or appending configuration entries, including on
the leader. Previously the adapter could report success and change its local
voter set before the final configuration was committed. This is an intentional
behavioral restriction: callers must handle failure; no automatic reconfiguration
or migration is supplied. Its generic `propose()` also rejects the exact reserved
operation names `CONFIG_JOINT` and `CONFIG_NEW` before append; other operations
are unaffected by this check. These adapter guards do not validate or repair
membership entries left by earlier versions and do not guard lower-level APIs.
`RaftState::setClusterMembers()` now always throws `std::logic_error` without
changing state or the log, including for an unchanged list. Previously it
replaced the local voter list without durable joint-consensus application;
callers must handle this intentional behavioral incompatibility. No supported
dynamic-membership migration is supplied. This guard does not validate the
persisted membership against `RaftConfig`, inspect old entries, or protect
other lower-level APIs.
On 2026-11-28, the Windows MSVC modular Release build passed
`RaftPersistenceFocusedTests` (43 cases),
`RaftConfigurationFocusedTests` (21 cases) and
`RaftConsensusAdapterFocusedTests` (28 cases) with strict CTest evidence.
The leader regression checks rejection without changing the log indices,
cluster size, or local joint-consensus status, and verifies a subsequent ordinary
proposal still commits in the single-node test. The state regression checks that
direct replacement cannot shrink the election quorum or bypass a peer vote, and
that invalid initial membership fails before creating a journal directory.
Additional election regressions reject non-members, stale terms, and volatile
multi-node elections without counting a vote or changing the term.
These unit tests are not evidence of distributed membership or recovery.
The Raft proposal path checks the original term and leader state when advancing
the commit index; a quorum failure leaves the log entry for Raft recovery instead
of truncating the tail. A failed result can therefore become committed later.
`ReplicationCallback` is source-incompatible with the former boolean callback:
it now exchanges `AppendEntriesRequest` and `AppendEntriesResponse`; C++ consumers
must rebuild against the matching headers. A response counts toward quorum only
when its term matches the proposal and its `match_index` covers the requested
entry. The follower handler requires contiguous entries with nondecreasing terms
from the previous-log anchor (whose term must be zero at index zero), rejects
same-index/term payload conflicts, protects committed entries from truncation,
and reports only the prefix verified by that request. A transport must return
success only after the follower has durably appended the requested entries.
The local `handleAppendEntries()` handler also refuses to acknowledge requests
unless a healthy durable journal is configured; volatile follower state is not
a replication ACK. Multi-node leaders likewise require a healthy local durable
journal before appending or invoking the transport callback.
Heartbeat AppendEntries responses with a higher term cause the leader to persist
that term and step down; delayed successful responses cannot regress tracked
replica progress.

On 2026-11-28, an isolated Windows MSVC Release test binary compiled the current
Raft state, consensus, and test sources and linked existing build archives:
48 persistence, 28 adapter, 12 DB state-machine, 93 two-phase commit, and
4 proposal-recovery cases passed. The persistence cases include remote-member,
stale-term, volatile-journal, delayed-response, and term-recovery regressions.
These mixed-artifact runs are not a clean CMake/CTest build or distributed evidence.
After the read-only latch change, the Windows MSVC modular Release build and
strict CTest passed 53 persistence, 28 adapter, 12 DB state-machine, and 93
two-phase commit cases on 2026-11-28. The persistence regressions cover
heartbeat and partition updates after apply failure, stop/start, and recovery
of a partition-only restriction, plus in-flight commit and result fencing;
they do not prove restart recovery.
After follower apply fencing, the same Release targets and strict CTest passed
56 persistence, 28 adapter, 12 DB state-machine, and 93 two-phase commit cases.
The DB test verifies manager reconstruction and replay before a new follower
acknowledgement; it is not a process-crash or distributed recovery test.
After extending the latch to direct Raft-state entry points, the same Release
targets and strict CTest passed 57 persistence, 28 adapter, 12 DB state-machine,
and 93 two-phase commit cases. This includes a concurrent leader-failure and
follower-apply acknowledgement regression.
On 2026-12-07, the Windows Debug preset configured successfully and built
`test_raft_db_state_machine` successfully. The direct GTest executable passed
94/94 tests across Raft DB state-machine, MVCC, and membership/fencing suites.
This run verifies the snapshot-before-suffix startup replay, MVCC identity
conflict rollback, and rejection of shared wrapper objects, normalized DB paths,
and reused database generations across Raft groups. These ownership checks are
process-local composition guards; `RocksDBWrapper::open()` additionally acquires
a permanent `.themis-rocksdb.lock` RAII lease before RocksDB enumeration/open,
which rejects a second wrapper for the same directory in the same process.
Windows Debug process evidence proves cross-process probe rejection and release
after graceful close or hard termination. Volume-alias, network-mount and
cluster-wide fencing remain outside this claim. The run is direct GTest evidence,
not CTest, process-crash, distributed, or RAID evidence. The CMake Tools CTest wrapper remained unable
to retain an active configure preset and could not produce CTest evidence.
On 2026-12-08, the same Windows Debug target rebuilt successfully and the direct
GTest executable passed 95/95. The new
`TwoPhaseCommitCoordinatorParticipantRaftApplyAndWalRecovery` test composes the
real coordinator, participant, participant WAL, one-voter Raft manager and
RocksDB-backed state machine. It verifies the DB receipt and watermark before
the participant reaches COMMITTED, then reconstructs coordinator and participant
from their separate WALs. This is in-process recovery evidence, not normal-server
wiring, multi-process crash evidence, distributed quorum evidence or RAID proof.

`ShardRaftInfo::last_applied` is an optional database applied index and is
unavailable until a durable DB state machine supplies it. It no longer reports
the Raft commit index as an applied-index proxy. When
`RaftShardManager::Config::raft_db_state_machine_resolver` is configured, the
manager retains the resolved state machine, validates its persisted watermark,
replays the committed prefix before starting Raft, and reports the durable
watermark; lag or a watermark-read failure makes shard health false. This is a
C++ source and ABI change: consumers must rebuild and handle an empty value,
including at index zero, rather than substituting the commit index or using it
for snapshots.
The new callback setters, optional manager resolver, and per-instance MVCC-v2
clock also change C++ class and configuration layouts; consumers must rebuild
against these headers.
`RaftDbStateMachine` provides a local apply primitive for versioned entity
PUT/DELETE and owner commands and validated `themisdb.2pc.decision.v1` entries. Entity
commands mutate entity/index state; a valid decision for the configured shard
group is a DB no-op that advances the applied watermark so it remains aligned
with the shared Raft log. Malformed, foreign-group, and unsupported commands
fail closed without advancing the watermark. Entity/index updates and the
watermark use one synchronous-WAL transaction. Repeating
`initializeEmptyDatabase()` now succeeds only when the matching genesis marker
is the sole database key; other keys are rejected without mutation, including
previously accepted retries after external writes or index creation. This scan
requires exclusive startup; manager replay and direct apply do not themselves
establish that no external writer or untracked data exists. The manager-level hooks invoke
this primitive when configured; it does not apply the 2PC decision store's own
projection. Its committed-prefix
drain reads the Raft commit index, applies only available committed entries in
order, and resumes from the durable DB watermark after a partial failure. Before
reading or applying that prefix it rejects a volatile or unhealthy Raft journal,
even at genesis or when caught up. Consequently manager initialization with the
DB resolver now rejects a single-voter volatile group too; callers must configure
a healthy durable journal. This is a behavioral restriction, not a proof of
quorum, filesystem integrity, or crash-atomic snapshots. Journal health is sampled
and external journal mutation or loss remains outside this check. Direct
`applyCommittedEntry()` still relies on its caller to supply a committed entry.
An isolated Windows MSVC run compiled the changed DB applier and sharding test
source, linked them with existing archives and passed 22 selected Raft DB tests,
including volatile and failed journals, startup replay and unknown commands.
This is not a clean build or CTest, nor multi-process recovery evidence.
Before any replay or caught-up result, a nonzero watermark must match the retained
log entry's term and stored command SHA-256. A conflict is rejected; a missing
or inaccessible entry is a storage error. This behavior also blocks replay
when the watermark entry has been compacted, except during
`RaftShardManager::initializeShard()` recovery from the exact persisted snapshot
at the installed anchor. That path requires a snapshot manager and matching
snapshot index/term, restores all registered named consumer extensions before
replay, and requires a configured DB watermark to equal the anchor index and
term; replay then starts at K+1. A missing, corrupt, or mismatched snapshot,
consumer extension, or DB watermark fails initialization before the shard is
published or started. Consumer restore hooks must validate boundary-specific
payloads and be idempotent because initialization may retry the same snapshot
after a partial callback failure. The direct DB replay primitive still rejects
a compacted boundary without this manager-verified anchor. This checks only
the last applied boundary, not the entire DB contents or earlier log history. The
drain uses `RaftLog::getCommitIndexChecked()` so a lock timeout is reported as a
storage error rather than mistaken for an empty committed prefix. With the
manager resolver configured, leaders apply after durable quorum commit and
followers apply before returning a successful AppendEntries acknowledgement.
Leader apply failure makes the node read-only and returns no proposal index even
though the command may already be committed; follower apply failure withholds
the acknowledgement and latches the instance. A manager reconstruction with
the DB resolver must successfully replay from the durable watermark before
publishing the new instance; direct callback replacement is not recovery.
`RaftDbStateMachine::getShardId()` is a documented const accessor for its
configured logical group ID; this identity does not prove database ownership or
generation identity. During `initializeShard()`, a resolver result for a
different group is rejected with an explicit logged mismatch before watermark
validation or committed-prefix replay. The manager also rejects the exact same
`RocksDBWrapper` object when it is already retained for another active group,
before constructing the new Raft instance, watermark validation, or replay.
This is only an in-process identity
guard within one `RaftShardManager`: it does not detect separate wrapper objects
opened on the same path/volume, another manager or process, or establish durable
shard-to-database ownership.
For Raft journals, `raft_journal_path_resolver` supplies each group's durable
path when multiple file-backed groups are managed. The manager normalizes and
reserves each assignment for its lifetime, including after `removeShard()`;
duplicate paths across groups and path changes for an existing group reject
before Raft construction. Without the resolver, a configured base journal path
can serve only one group. This manager-local guard does not bind the path to a
durable cluster assignment, detect cross-process reuse or all volume aliases,
or replace the still-missing durable shard-to-database mapping.
On 2026-12-08, Windows Debug
`SeparateGroupsPreserveDatabaseAndJournalIdentityAcrossManagerRestart` passed:
two one-voter groups applied separate 2PC batches to different local DB and
journal roots, both RocksDB wrappers were closed and reopened, and a new manager
replayed each group before verifying its entity, receipt, generation and
watermark. This is an in-process manager reconstruction with explicit database
close/reopen, not a process crash, distributed quorum, or production ownership
proof.
This manager-level DB apply/replay wiring is implemented but opt-in. Production
server resolver wiring is blocked specifically by the absence of durable,
distinct shard-to-database ownership and a stable database-generation lifecycle.
`src/main_server.cpp` opens one RocksDB at the server `db_path` and creates one
`SecondaryIndexManager` for that same DB; its sharding startup path handles
shard IDs and metrics but does not initialize a Raft manager or DB resolver.
Do not bind the resolver to that global DB: independent shard groups could
otherwise share data and applied watermarks. Safe wiring requires a durable
per-shard DB mapping with stable generation identity, startup committed-prefix
replay, and readiness gating until recovery completes. Coordinated DB/Raft/2PC
snapshot activation and crash-atomic recovery, multi-process recovery evidence,
and RAID/Raft writes remain open; `enable_raft_consensus` stays fail-closed.
`RaftDbStateMachine::createCheckpointAtRaftBoundary()` is a local DB-capture
primitive: it requires a healthy durable journal, a positive committed boundary,
and an exact match between the configured DB watermark and the requested
index/term. For retained entries it also compares the persisted command digest.
It writes only to a new checkpoint directory that does not overlap the live DB
path. It does not create or install the Raft snapshot, capture the decision-store
extension or participant recovery state, compact the log, or publish an
activation decision. The caller must serialize compaction, out-of-band DB
writers, RocksDB close/move, and destination reservation; a failed RocksDB
checkpoint may leave an unusable partial staging directory. The coordinated
DB/Raft/2PC recovery-set and crash-atomic activation gate therefore remains open.
The caller must supply the matching shard's verified journal/anchor; this
primitive cannot establish group ownership or prove complete DB/history
consistency from one watermark and last-entry digest.

`RecoverySetActivationJournal` is a local, opt-in selector for a fully staged
recovery set. Its manifest is scoped to one configured Raft group and DB
generation, records the DB watermark index/term/command digest, and requires
that the index/term match the Raft snapshot boundary. It also requires exactly
one DB checkpoint, Raft snapshot, 2PC decision state, and participant
recovery-state artifact. Paths are canonical relative
paths under a configured artifact root; symbolic links and Windows reparse
points are rejected. Files and directory trees are SHA-256-verified before
append and whenever the selected set is read. The
journal uses strict `WALStorage` recovery, rejects incomplete tails, fsyncs
each activation append, retains all activation history, and accepts only
consecutive activation epochs with strictly advancing snapshot indices and
non-regressing terms. If the latest selected artifacts are missing or changed,
the journal fails closed and never falls back to an earlier set. An empty
journal does not authorize genesis.

The journal validates the declared DB watermark fields, but does not parse the
checkpoint to prove that they match its contents. The producer must compare the
checkpoint's persisted watermark to the Raft boundary and any retained Raft
entry digest before activation.

The caller remains responsible for syncing every staged artifact and parent
directory entry before activation and for preventing changes while capture,
validation, and publication run. SHA-256 provides content-integrity checking,
not artifact authenticity, external anti-rollback authority, cross-device
atomicity, or proof that the caller completed those barriers. In particular,
the primitive does not upgrade the documented Windows power-loss limitation
for newly created WAL segment directory entries. It is not connected to the
production snapshot installer, startup resolver, DB/participant restore, or
readiness path; coordinated DB/Raft/2PC recovery and RAID/Raft gates remain
open.
The repository source contains no normal-server construction of
`RaftDbStateMachine` and no production wiring of a
`TwoPhaseCommitParticipant` ApplyOperationsCallback to its committed Raft batch.
The resolver/callback APIs are opt-in composition seams, not an established
production server bridge.

`themisdb.db.2pc-batch.v1` adds a structured `PUT`/`DELETE` batch contract for a
single coordinator/transaction identity. A positive commit timestamp, the
canonical full operation payload and the identity are covered by a durable
receipt; entity/index mutations, first receipt, and Raft watermark commit in
one synchronous-WAL RocksDB transaction. An identical receipt at a later
committed Raft index skips mutation and only advances the watermark. A changed
timestamp or payload for the same identity fails closed. Commands are bounded
by the Raft 1 MiB command limit and 1,024 ordered operations, reject duplicate
JSON fields and duplicate mutation targets, and reject table or primary-key
components containing the `:` key-schema separator. No legacy fallback is
added. The commit timestamp remains part of receipt identity and conflict
detection and is converted exactly to HLC for an identity-bearing primary MVCC-v2
version/tombstone in the same transaction as the current entity/index
projection, receipt, and watermark. The batch still does not write versioned
secondary-index membership or provide timestamp-bounded primary/index reads.
Therefore this contract is not a global MVCC, coordinator/participant or
end-to-end 2PC proof. Participant/server wiring, multi-process Raft/RocksDB
crash evidence, coordinated receipt/watermark snapshot activation, and
cross-platform evidence remain open. On 2026-12-05, the Windows Release strict
`RaftDbStateMachineTests` run passed in 43.23 seconds, including reopen,
multi-operation rollback, duplicate retry and conflict cases.

The participant-to-storage callback now takes
`(coordinator_id, transaction_id, operations, commit_timestamp_ns)`. The
participant supplies the coordinator identity restored from the transaction's
authenticated, durable PREPARE state, not from mutable COMMIT request fields.
This binds later batch-receipt construction to the same identity that issued
the fencing token and voted YES. It is an input-contract change only: the
callback migration does not itself wire a production Raft DB applier; its
timestamp does not yet reach the 2PC batch applier through Participant COMMIT.
Consumers must
rebuild against the new C++ ABI and implement the full four-argument callback;
there is no legacy overload or fallback.

`RaftShardManager::proposeAndVerifyTwoPhaseCommitBatch()` now proposes a batch,
waits for DB apply, and requires an exact Receipt and matching
`(database_generation, index, term)` watermark before reporting success.
`makeTwoPhaseCommitParticipantApplyCallback()` exposes that proof as an opt-in
canonical JSON `ApplyOperationsCallback` adapter. Its JSON contract accepts
only `put(table,key,entity)` and `erase(table,key)` objects; unknown fields,
malformed operations, duplicate targets and stale manager references fail
closed. Each operation object must have exactly the fields shown; the factory
returns an empty callback unless the manager is owned by `std::shared_ptr`.
The callback does not release or complete Participant COMMIT by itself:
the caller must install it on the Participant and retain the existing WAL
terminal record ordering. Normal server composition remains opt-in and external
wiring/multi-process crash evidence remains open. The batch still does not
define timestamped secondary-index behavior or a complete migration/cutover
path. The Windows Debug integration test
`TwoPhaseCommitCoordinatorParticipantRaftApplyAndWalRecovery` verifies the
actual coordinator-to-participant callback path through a one-voter Raft group,
DB receipt/watermark verification, and separate coordinator/participant WAL
reopen. This does not wire the normal server or establish multi-process crash
behavior. A future server adapter must additionally prove
external quorum commit, durable local receipt/application, consistent MVCC
primary/index timestamps, and callback registration lifetime across shard
removal/reinitialization; proposal success alone is insufficient. No always-false
stub or optimistic acknowledgement substitutes for that contract.
`TwoPhaseCommitCoordinator::commit()` requires a configured authoritative
timestamp provider before BEGIN/PREPARE. `prepare()` remains valid without one.
If a provider exists but fails or returns a nonpositive value after PREPARE, the
coordinator does not infer ABORT: the participant transaction remains prepared
and recovery/in-doubt resolution is required.

The separate `DistributedTransactionManager` path now has the same failure
contract: `commit_timestamp_provider` allocates a positive COMMIT timestamp
once, the decision WAL binds it before Phase 2, and `remote_phase2_dispatch`,
`phase2_rpc_fn`, static RPC callbacks, and local participant callbacks receive
the exact persisted optional value. ABORT carries `std::nullopt`. Recovery
rejects timestamp-free or conflicting COMMIT history instead of fabricating a
local-clock value. The generic core gRPC adapter remains unsuitable for COMMIT
because its request schema cannot carry this timestamp; it fails that operation
closed while retaining timestamp-free rollback delivery.

No production `DistributedTransactionManager` configuration site currently
installs `commit_timestamp_provider`; this is a validated decision/replay and
fail-closed contract, not a deployable positive DTM COMMIT E2E claim. Once a
configured-WAL COMMIT append starts, append or flush failure blocks ABORT and
timestamp replacement until complete restart recovery proves whether the
decision was retained.

The proposed `commit_timestamp_ns / 1'000'000` plus nanosecond remainder
mapping is not an existing HLC contract. It fits numerically in the 20-bit
logical field, but the field is already a shared namespace for locally generated
HLC counters and `RaftMvccBridge` low-log-index values, not a separately tagged
nanosecond origin. For example, a coordinator remainder of `7` in physical
millisecond `M` produces the same packed key as a local or Raft-derived HLC with
physical `M` and logical `7`. Different Raft groups can therefore also use the
same packed timestamp without an externally established domain or tie-break
source. Even if coordinator timestamps are globally increasing, reinterpreting
the remainder as a logical HLC counter and then advancing the HLC clock must
define how it relates to pre-existing local and remote HLC values.

In addition to legacy `putWithTimestamp`, `putInTxn`, and `delInTxn`,
`MVCCStore::putVersionInTxn` now stages an explicit-timestamp primary version
with a stable identity and same-slot conflict detection. `RaftDbStateMachine`
uses it for each 2PC batch operation inside the transaction that stages current
entity/index mutations, receipt, and watermark. It does not yet stage
versioned secondary-index membership or provide timestamp-bounded primary/index
reads. Consequently a timestamped Participant apply cannot yet be implemented
as the complete atomic live-entity/index/MVCC/receipt/watermark contract.

The next architecture contract must define, before any API is added:

1. one unambiguous, collision-resolving encoding from canonical coordinator
   timestamp identity to `HLCTimestamp` within the shared HLC namespace,
2. a source domain and tie-break order shared by all producers,
3. transaction-local explicit-timestamp staging for PUT/tombstone, with
   same-key/version conflict detection and clock recovery semantics (primary
   MVCC-v2 staging now exists in the batch apply path),
4. the timestamped secondary-index write/delete/read contract, and
5. authoritative operation fields shared by Participant PREPARE and Raft DB
   batch validation.

Until all five are specified and tested together, direct `MVCCStore` writes or
an entity-only HLC version would violate the callback's durable MVCC guarantee.

The DB applier also recognizes `themisdb.lora.owner.v1:` commands. Their JSON
object has exactly `schema_version`, `group_id`, `tenant_id`, `domain`,
`base_model_digest`, `expected_epoch`, `expected_owner`, and `new_owner`.
Duplicate or unknown fields, wrong groups, invalid UTF-8/ASCII controls,
empty identities, identities over 256 bytes, non-lowercase SHA-256 digests,
invalid epoch/owner combinations, and epoch overflow fail closed. Tenant,
domain and digest are mandatory; strings compare as exact bytes. No training
documents or adapter weights are carried in this command.

Within one group-local DB, the length-delimited owner key includes group,
tenant, domain and digest. A transition matching the current epoch and owner
increments the epoch and replaces the owner. A byte-identical retry of the
latest successful transition records `duplicate`; another stale compare-and-swap
records `stale` without changing the owner. These recognized rejections advance
the DB watermark, so a stale committed proposal does not stall replay. Only the
latest per-key outcome is retained, not a request-ID history. Owner state,
outcome and the shared DB watermark commit in one synchronous-WAL transaction;
corruption or unknown commands stop apply. `getOwnerState()` reads the state
and watermark from the same local DB snapshot.

`getOwnerState()` remains a local snapshot read. The manager additionally
provides `readOwnerStateWithQuorum(group, key)`: it appends a recognized no-op
barrier bound to the mandatory tenant/domain/base-model digest to that group's
Raft log, waits for quorum commit and local DB apply, then returns the owner
projection only when the persisted watermark reaches the barrier index. Its
result marks `QUORUM_COMMITTED` and includes that index. The barrier consumes a
durable log entry and should be used for lifecycle decisions, not hot-path reads.
This is freshness evidence for the specified group only, not a cross-group
ownership authority, lease, or authorization. Independent groups can still
project conflicting owners. No training or publication path enforces the
epoch; no exclusivity or fencing is claimed. Selecting one authoritative group,
wiring admission and use-site fencing, and coordinating DB/Raft/2PC snapshots
and crash recovery remain required. Local startup recovery supports named
consumer extensions and the exact DB watermark boundary only; it does not make
remote application/Raft/consumer snapshot installation atomic.

An isolated Windows MSVC run compiled the changed applier and test source and
linked existing archives: 28 selected Raft DB tests passed, including owner
replay, invalid commands and an in-process three-replica leader change. The
owner compaction test first failed once with Windows `Access is denied` during
atomic journal replacement; five isolated repetitions and the later selected
suite passed. The intermittent failure's cause is unconfirmed. This is not a
clean build, CTest, multi-process test or crash-atomicity proof.
The later isolated MSVC barrier run compiled the current Raft consensus, DB
applier, shard manager and test source against existing dependencies: three
focused leader-change, missing-local-apply and malformed-barrier tests passed.
This does not qualify network transport, full E2E or a clean build.

Secondary-index metadata is scoped to the DB wrapper. Same-wrapper managers
share invalidations; close clears the cache and move transfers ownership.
Schema changes still need external serialization against writes and
transactions. Focused in-process tests cover two DBs with different schemas,
including direct and transactional writes; the three-replica test uses
identical pre-provisioned indexes and does not prove authenticated,
multi-process recovery.
The Linux `RaftDbPeerGrpc.ThreeProcessDbApplyQuorumLossAndStartupReplay`
test uses separate process-local DBs and journals with mTLS, quorum commit and
loss, and startup replay. Test-only IPC checks both live DB watermarks after
normal leader replication, without a test-issued commit RPC. Replay starts from
a deliberately restored closed genesis DB, not a proven crash-atomic restore.
Five repetitions passed in a fresh direct-source Linux diagnostic build on
2026-11-29. An earlier manually driven variant passed an isolated adapter using
the repository's CTest registration and runner scripts; the normal repository
target build was subsequently verified on 2026-12-08: an isolated WSL2 Linux
Debug diagnostic/system-package build of `test_shard_transfer_grpc` succeeded,
and strict CTest `RaftDbPeerGrpcTests` passed 1/1 in 8.42 seconds. This is the
registered repository target and CTest path, not only direct-source evidence.
On 2026-12-08, the registered Linux
`RaftDbPeerCrashApplyRecoveryTests` also passed 1/1 (4.72 seconds). A real
follower process is SIGKILLed after durable commit-index persistence and before
DB apply; the test verifies the entity and MVCC version are absent, the
watermark remains at genesis and no receipt exists, then restarts the follower
with its journal and verifies committed-batch replay.
The combined CTest selection for this case and
`RaftDbPeerGrpcTests` passed 2/2 (10.85 seconds). This is one tested crash
window, repeated three consecutive times via
`--repeat until-fail:3` (3/3, 13.80 seconds), not crash-atomic DB/receipt writes,
Participant COMMIT recovery,
coordinated snapshot restore, production server wiring or durable ownership.
An isolated follower
election caused a reproduced same-term restart-test failure; the test now
delays that election and checks response terms and persisted votes. The
restart filter passed 10/10 and the transport filter 7/7 in the adapter before
the later convergence change. A two-process restart test exhibited the same
term race without losing its committed entry; its test-only fix and explicit
hard-state checks passed 15/15 direct-source runs.
Production startup, ownership and
coordinated recovery remain open.
An isolated strict Linux root-CMake configuration registered both transport
CTests; the normal target build timed out after 112/1365 actions, and the
CTest attempts could not run without the test binary. The frozen snapshot
was subsequently updated with the test source; its resumed build failed on an
incomplete `McpServer` type in `http_server.cpp`. No link or subsequent CTest
run occurred, and the older snapshot does not establish a current server error.
The current `http_server.cpp` containing `c0d244ddaa` compiled in isolation
with MCP disabled and WebSocket enabled. The older root-CMake snapshot with
that fix later built the Raft target: its DB CTest passed twice; the transport
CTest passed once and failed once during leader election. The failure is under
investigation; this snapshot predates the CRUD test changes.
The later three-process test exercises create, update, delete and recreate,
then commits one `themisdb.db.2pc-batch.v1` command. Its source checks the
identity-bearing primary MVCC-v2 value on the leader, all three local DBs after
close/reopen, and the lagging follower after committed-prefix replay. This
extends the test source only: it is not current execution evidence and does
not exercise Participant COMMIT or a crash between quorum commit and DB apply.
The current CMake Tools Windows/MSVC configuration lists neither its
Linux-only build target nor test; the attempted target build returned `-1` with
empty output and no CMake diagnostics. These Windows/MSVC and older-snapshot
observations are historical: the current source was subsequently built in WSL2
Linux Debug and its registered `RaftDbPeerGrpcTests` passed, as recorded above.
The Windows configuration still does not expose this Linux-only target.
Entity, unique-index and watermark observations remain test-only, not a
linearizable read API or replicated schema provisioning. Direct-source
repetitions were intermittent (8/10 and
19/20, then 15/15). An isolated Linux root-CMake Debug build of the current
test target succeeded with system packages and diagnostic dependency mode; both
registered CTests passed twice. This is not a strict production dependency
build, and two passes do not resolve the earlier instability. Follower RPC
deadlines and replay-connect timeouts remain under investigation.
An isolated manager-group diagnosis reproduced an election blocked by the
transient read-only guard after peer return in three runs. A test callback
could subsequently reach a real peer voter, but was not delivered to the
candidate as a recovery mechanism. This controlled in-process diagnosis does
not cover mTLS, RPC identity, crashes or independently electing peers, and does
not explain every observed election failure. Production recovery needs
group-specific quorum evidence without weakening vote, commit or failure
fencing.
In a separate controlled diagnosis, a tracked non-voter made the
health-derived `hasQuorum()` estimate true after a real voter became
unreachable. A subsequent proposal did not commit. Quorum and partition
estimates now count only configured voters; missing voter records are
unreachable. Focused isolated tests cover non-voters, tracked self, missing
voters and minority writes. This remains a health estimate, not proof of
actual votes, durable acknowledgements or committed membership.
Configured voter records initially report healthy without contact, and
previously successful health records do not by themselves prove current
authority. An isolated two-term diagnosis reproduced a stale leader's 2PC
lookup returning no decision after another majority committed one. The
diagnosis used durable in-process peers, not mTLS. Multi-voter decision
authority operations are now disabled pending a quorum-bound read barrier;
do not rely on health-derived quorum for linearizable decision lookup.
AppendEntries success is now bounded to the prefix actually sent in that RPC
before it contributes to progress or proposal quorum. A focused regression
reproduced an unsent proposal being committed from an overstated ACK before
this correction; it now verifies rejection and later genuine catch-up.
Raft worker shutdown remains unsafe for callbacks exceeding the join deadline:
an isolated Windows probe observed `stop()` and destruction returning while a
controlled callback was still blocked. The probe did not execute a
use-after-free; cancellation, worker lifetime and manager teardown need a
coordinated fix before a shutdown-safe read barrier can be enabled.
An isolated Linux root-CMake Debug build of the updated Raft persistence, 2PC
and gRPC test targets passed their four registered CTests (73 persistence,
94 2PC, seven transport and one CRUD case). The build used system packages
and diagnostic dependency mode; it is not a production dependency build.
`ManagerRejectsStateMachineForDifferentGroupBeforeReplay` asserts that rejection
installs no Raft instance, mutates no entity, and leaves the watermark
unchanged. The Windows Debug build passed with
`cmake --build build-msvc-windows-debug --target test_raft_db_state_machine --parallel 2`;
`ctest --test-dir build-msvc-windows-debug -R '^RaftDbStateMachineTests$' --output-on-failure`
passed (1/1; `LastTest.log` records 11.78 seconds at 2026-11-27 10:09).
Separately, the CMake Tools build adapter returned code -1 with no output in
the benchmark configuration; CMake diagnostics reported no problems. This
adapter result is not a build success. Multi-process recovery evidence remains
open.
`RedundancyConfig::enable_raft_consensus=true` is rejected at strategy
construction, strategy update and collection configuration: the RAID write path
does not currently execute through a durable Raft-backed database state
machine. Collection setters reject this flag before replacing existing settings;
other invalid settings continue to be rejected when a strategy is constructed.
Existing configurations using this flag must not be deployed until that
integration is implemented; disabling the flag does not provide equivalent
consensus guarantees. When RAID is enabled, the server reads this Boolean in
both `raid.default` and `raid.collections`; true or a non-Boolean value fails
startup rather than silently accepting unprotected writes.

An uncommitted log tail is retained after quorum failure. Every proposal
invocation appends a distinct entry after that tail, including when its command
bytes are identical to an earlier proposal. Retries therefore have normal
at-least-once semantics; this API has no request ID or idempotency contract. The
leader advances commit only after a quorum has durably acknowledged the full
prefix through a current-term entry, so older retained entries become committed
only as part of that verified prefix.
Replication requests and production heartbeats resume from each follower's
tracked `next_index`; follower rejections can backtrack that index and later calls
retry the missing prefix. Transport errors affect peer health, not log progress.
Each AppendEntries request is bounded to 256 entries, 1 MiB per
command and 3 MiB aggregate command payload, with the configured transport's
bounded deadline and durable-ack contract unchanged. Multi-node proposals over
the 1 MiB command limit are rejected before durable append, so an unsupported
entry cannot block future prefix replication. `InstallRaftSnapshot` now streams
bounded chunks over the same authenticated Raft transport. The server verifies
the member identity, group, deadline, chunk sequence, checksums, and aggregate
size (at most 512 MiB and one concurrent installation), then atomically installs
the snapshot file. Concurrent streams fail with `RESOURCE_EXHAUSTED`. A success
response is sent only after a configured installer reports success and the
durable Raft boundary matches the requested index/term. `RaftShardManager` can
send that snapshot automatically when tracked peer progress falls behind
compaction, then resume AppendEntries. Heartbeats and proposals serialize
installs to the same peer and recheck its acknowledged boundary after an
in-flight install completes. The snapshot acknowledgement alone does not
count toward a proposal's quorum. `ShardRPCClient::installRaftSnapshot`
requires the sender's expected snapshot term and checks the loaded source
boundary against it before opening the stream; the manager passes its journal
anchor term. This C++ signature change requires callers to pass that term and
rebuild; the protobuf wire format is unchanged. Concurrent directory mutation
and snapshot retention still require external coordination.
Both paths remain fail-closed without their explicit snapshot-manager and
application-restorer callbacks. After the receiver has durably installed the
matching Raft journal anchor, `RaftShardManager::restoreActiveTwoPhaseCommitDecisionStores()`
refreshes all live decision-store instances for that group from the snapshot's
2PC extension; it rejects a mismatched anchor or a missing extension when active
stores exist. The application installer must call this before acknowledging and
must coordinate application-state activation with the journal/2PC restore so a
crash cannot expose a mixed state. The helper does not itself make application
state activation crash-atomic. The multi-process runtime gate remains open in
[#8348](https://github.com/makr-code/ThemisDB/issues/8348).

The `DistributedGateway` no longer installs its in-process callback; multi-node
proposals fail closed until a real peer transport is configured. The Linux gRPC
test source also includes manager-driven vote/append transport and authenticated
identity rejection, plus two- and three-process follower crash/restart cases for
durable log prefixes, persisted vote rejection, volatile journals, stale terms,
missing prefixes, bounded RPC timeout, quorum loss, and separate leader-process
SIGKILL/restart recovery. These additions have not been compiled or run in the
current Windows benchmark configuration. The separate leader-process case covers
leader SIGKILL/restart and journal recovery, and the follower processes now run
independent Raft managers for re-election after leader loss; that test waits for
a quorum follower journal to apply the leader's commit through normal heartbeats
before killing the leader. Runtime evidence for follower failover,
unavailable-journal fault injection, safe membership, and an end-to-end
quorum-backed 2PC decision store remains open.

## Tensor fragment RPC

`FetchTensorFragment` is an additive server-streaming RPC for immutable
fragment bytes. The client requires a configured expected peer identity and
verified mTLS/DNS SAN, sends a positive deadline and byte ceiling, and does not
retry. It validates shard/artifact/correlation identity on every frame,
contiguous sequence numbers, a single final frame, consistent size/digest
metadata, and the total response size. Streams are limited to 4096 frames,
4 MiB per frame, and the configured client byte ceiling (at most 1 GiB).
The server additionally applies its configured maximum response bytes,
maximum deadline (default 30 seconds), and chunk size (default 1 MiB).
The streaming reader's input boundaries do not determine the wire frame
boundaries: the server coalesces input into frames up to the configured chunk
size, with at most one chunk of additional buffering.

The server requires an explicit X.509 identity-to-storage-principal binding,
the exact locally served shard ID, and a configured `TensorFragmentReader`.
That callback receives opaque artifact IDs rather than filesystem paths and
must be thread-safe, enforce any additional tenant policy, obey the byte cap,
and return complete payload bytes with a lowercase SHA-256. Missing readers or
bindings fail closed. `ShardRPCClient` validates the stream and digest format;
it does not establish that the bytes match a manifest. The optional
`ShardRPCFragmentFetcher` performs that final SHA-256 comparison against the
trusted artifact manifest before returning success.

`ShardArtifactFragmentStore` defines a dedicated versioned RocksDB mapping:
the exact `(principal_id, shard_id, artifact_id)` tuple is hex-encoded into
`themis/shard-artifact-fragment/v1/`; metadata and payload are committed
atomically. Fragments are immutable, identical replays are synchronously
committed again, conflicting bytes are rejected, and reads check stored size metadata
before loading the payload and then verify SHA-256. The principal is the
authorization namespace resolved from the verified client certificate; host
publishers must select a tenant-bound principal and store the bytes before
publishing the matching manifest placement. Fragment transactions explicitly
enable and synchronize the RocksDB WAL independently of the database defaults;
power-loss behavior remains untested and depends on the storage stack honoring
sync operations. This mapping intentionally does
not reinterpret `TensorNetworkStorageEngine` field keys.

`src/main_server.cpp` now starts `ShardRPCServer` only when
`sharding.tensor_fragment_rpc.enabled` is explicitly true. Startup requires an
explicit `sharding.shard_id` or non-empty `SHARD_ID`, listener address, server
certificate, private key, client CA, and non-empty X.509 `identity_bindings`
mapping to storage principals and tenant IDs. A principal may have multiple
certificate identities for rotation, but every identity for that principal
must name the same tenant. The optional startup projection publisher must use
an exact configured principal/tenant pair; certificate-to-principal presence
alone does not authorize a tenant. It always requires mTLS/client-certificate
verification, fails startup on invalid or unavailable configuration, and
stops the listener before closing the shared database. The server uses the
same RocksDB-backed fragment store as its reader. No mapping to tensor-field
keys or automatic metadata/payload publisher is implied. ShardRPC transports
opaque bytes; the separate distributed-tensor
[`GraphSummaryProjectionCodec`](../distributed_tensor/README.md#graph-summary-projection)
accepts only its versioned adapter-similarity format and does not change the
transport or storage contract.

`ListTensorArtifacts` is an additive unary RPC for bounded catalog discovery.
The server derives principal and tenant from the verified mTLS certificate
binding; the requested tenant is not an authorization input. Results are
scoped to that principal, tenant, and the exact local shard. The client checks
peer identity, response correlation and ordering, tenant/shard identity, age
bounds, and exclusive cursor progression. A page scans 1–100 catalog records;
the maximum age is bounded to 365 days, and stale or durably revoked records
are omitted. Catalog timestamps are written with the first immutable
publication and are not refreshed by identical retries. Records created
without catalog metadata are not discoverable. The timestamp is local
publication age, not proof of source revision, backend snapshot consistency,
or producer authenticity.

`ShardTransferStoreTests` now includes source regressions for principal/shard
isolation, digest verification, size bounds, immutable replay/conflict
behavior, database restart persistence, and catalog paging/freshness/revocation.
The Linux-only `ShardTransferGrpcTests` composes the local publisher and RocksDB
fragment reader with the mTLS adapter, fixture summary, catalog discovery, and
manifest-bound planning. Its fresh mirrored-source modular Debug/diagnostic
CMake target built successfully and passed CTest 1/1, including the stale
`loadRemote()` rejection assertion. The focused Windows catalog tests passed
6/6. These fixture results do not establish production startup, automatic
publishing, or production-profile lifecycle behavior.

The same Linux gRPC fixture now holds an OS-assigned loopback port open, verifies
that listener startup fails after publication, then closes and reopens RocksDB
and reads the committed manifest and payload before successfully starting the
listener. The focused GoogleTest and registered `ShardTransferGrpcTests` CTest
passed 1/1 on 2026-12-07. This verifies clean-reopen retention after bind
failure, not power-loss durability or production host startup.

Fragment publication is atomic across payload, metadata, and caller-owned
auxiliary records. `RequireIdentical` rejects a byte-different existing value;
`CreateIfAbsentWithNewFragment` leaves any existing value untouched and allows
an identical fragment replay to remain idempotent. This prevents a retry from
refreshing the original catalog timestamp while preserving publisher retry
behavior. The focused store suite verifies the retained timestamp and
`ShardTransferStoreTests` passed 1/1 in the modular Linux mirror build on
2026-12-07. A WAL `Sync()` failure test under the `WriteCommitted` policy
returns `StorageError`; after clean reopen it verifies the publication is
either fully present or absent and that retry returns `Unchanged` or `Stored`
accordingly. This does not establish the default `WriteUnprepared` error path:
the same injected failure reaches a RocksDB `PreparedHeap` debug assertion.
Other write/rollback faults and power-loss durability remain unverified.

Compatibility: the protobuf additions are additive and leave existing RPCs
unchanged. The new `ShardRPCClient::Config` and `ShardRPCServer::Config`
members change C++ object layout, and `ShardArtifactFragmentStore` adds a
public C++ API, so consumers must rebuild against matching headers;
mixed-version binary ABI compatibility is not claimed. Existing opt-in
fragment-serving configurations must add `tenant_id` to each identity binding
and keep each principal mapped to only one tenant. COMMIT/ABORT clients
must send the coordinator ID recorded at PREPARE; older clients that omit it
are rejected by authenticated servers. There is no compatibility fallback.

## Durable 2PC recovery (DIS-06 / #8200)

`TwoPhaseCommitCoordinator` owns the immutable COMMIT/ABORT decision for the named
2PC coordinator pair. Its WAL is required for writes: BEGIN is synced before
PREPARE, the decision before phase two, and completion after every acknowledgement,
even when `sync_wal_writes` is false. `prepare()` permits explicit lifecycle
staging; a restart without a durable decision selects durable ABORT. `abort()`
cannot replace COMMIT. `commit()` success means completed delivery, not merely
a durable COMMIT decision; inspect `getTransactionDecision()` to distinguish them.
Concurrent drivers of the same transaction fail closed.
For CrossShard adapter staging, completed PREPARE is exposed as `PREPARED`;
failed preparation selects and durably records ABORT before phase two. If ABORT
delivery remains in-doubt, the enclosing commit returns `UNKNOWN` without
immediately sending a duplicate ABORT. Recovery may retry delivery during
startup before new transactions are accepted; online recovery is not safe for
active transactions and is not supported. The caller must also prevent
concurrent admission and protocol work during `initialize()` and recovery:
these entry points do not yet enforce a shared quiescence gate.

The separate `DistributedTransactionCoordinator::addOperation()` accepts only
shards declared at BEGIN. With recovery logging enabled, it returns success only
after the operation record is synced. A failed or ambiguous WAL write moves the
transaction to ABORTING and blocks readiness until recovery; it cannot be committed.
Both its 2PC and Percolator commit paths require a coordinator WAL before
PREPARE. A failed COMMIT decision write may already have reached the WAL: the
coordinator keeps it in-doubt, blocks readiness and excludes it from in-process
replay rather than issuing ABORT. Restart reconstructs the WAL; recovery must
durably reaffirm a found COMMIT or record a chosen ABORT before terminal RPCs.
Its `coordinator_identity` must match the fencing-token issuer and participant
X.509 binding; requests without it fail before PREPARE. The coordinator's
`ShardRPCClient` instances still lack configurable per-peer mTLS material, so
this separate coordinator is not yet a production-ready remote transport.
Replay reconstructs transaction history from the complete startup WAL scan and
confirmed subsequent records rather than the bounded serving cache. Conflicting
decisions, inconsistent COMMIT timestamps, or missing COMMIT timestamps reject
startup; affected historical WALs require operator-controlled migration. The
history currently retains completed transactions in memory, and safe retention
and compaction remain open.

`CrossShardTransactionCoordinator` delegates only its 2PC path; its lifecycle,
SSI handling and other protocols remain distinct. With persistence enabled and
no shared owner, the canonical log lives under `data_dir/2pc-coordinator-wal`,
separate from `data_dir/wal`. `CrossShardTransactionConfig` can instead supply
both `shared_wal_owner` and `shared_wal_stream_id`; the registered
`COORDINATOR_2PC` stream must be bound to `coordinator_id`. With facade
persistence enabled, it also requires `shared_transaction_wal_stream_id`,
registered for `themis.transaction/v1` and bound to `coordinator_id`. The facade
forwards the caller-owned owner to the canonical coordinator and creates
`TransactionWAL` against the separate transaction stream. It does not create
`data_dir/wal` or `data_dir/2pc-coordinator-wal` in shared mode. Snapshots
remain at `data_dir/snapshots`. Shared physical LSN gaps are valid across
streams and are not treated as lost transaction history; missing bounded cache
history and owner/codec/replay failures remain fail-closed. Strict reopen
requires destroying the facade and releasing other owner handles. Shared mode
provides local WAL durability only, not quorum acknowledgement or DB apply.
`enable_persistence` still controls the separate facade transaction WAL and
snapshots under `data_dir`; when enabled it still requires a non-empty
`data_dir`. A shared owner can supply canonical 2PC durability when that flag
is disabled, without enabling those separate persistence facilities. Invalid
owner/stream pairings fail coordinator construction. Configure
`participant_endpoint_resolver` with trusted current
transport/TLS settings for shard identities. For a new endpoint registration,
a configured resolver supplies the full RPC configuration and its endpoint must
exactly match the requested endpoint; a missing result, mismatch, or resolver
exception rejects the participant. It is called outside the transaction lock and
transaction state is rechecked afterward. Existing endpoint registrations remain
in use; without a resolver, initial registration retains the default RPC settings.
During endpoint-backed WAL replay, the resolved endpoint must exactly match the recorded endpoint;
missing resolvers or entries and mismatches fail recovery before phase-two RPCs.
Previously registered participants remain usable under their registration contract.

`composeCrossShardWAL()` is the add-only provider composition entry for a
caller-owned owner and CrossShard config. It requires persistence, absolute
paths, synchronous shared writes, distinct coordinator/transaction stream
registrations, a Raft decision store, fencing provider, consensus provider,
and trusted participant endpoint resolver. It opens the owner strictly and
returns a bundle without constructing the coordinator, switching `/dtxn`,
creating Raft/fencing/RPC providers, or claiming quorum or DB apply.
The overload taking an existing `RaftShardManager` and `RaftSnapshotManager`
obtains the Raft decision store for a named group while preserving caller-owned
manager/snapshot lifetime. It does not initialize or start Raft and does not
prove quorum or DB apply.
Missing endpoints or
unresolved older CrossShard 2PC records block recovery rather than guessing a
decision. There is no automatic WAL migration or coordinator API removal.
Configuration/record additions require rebuilding C++ consumers against matching
headers; mixed-version binary ABI compatibility is not claimed.

CrossShard recovery reporting merges canonical non-final 2PC records with
non-final facade records by transaction ID. An ACTIVE facade transaction is
reported even before canonical BEGIN; facade-only 2PC COMMITTING or ABORTING
is UNKNOWN, not evidence of a durable decision. A facade-only ACTIVE entry
does not imply a durable BEGIN or survival across restart. The canonical and facade
views are collected separately, not as a linearizable snapshot. In particular,
a non-final facade is conservatively reported even when the canonical record
has completed and is absent from the canonical non-final list. Reporting may
therefore temporarily overcount; concurrent transitions can also be missed.
Callers requiring a stable view must serialize it with lifecycle operations.
This does not make online recovery safe.

CrossShard supplies its TrueTime/snapshot-aware timestamp policy through
`commit_timestamp_provider`. A single timestamp is recorded in the existing
optional `commit_timestamp_ns` decision metadata and reused on recovery.
The shard gRPC `CommitRequest` carries that value as `commit_timestamp_ns` over
`CommitTransactionV2`. New servers reject the original `CommitTransaction` RPC
with `UNIMPLEMENTED`; an old server similarly reports `UNIMPLEMENTED` for V2
instead of silently ignoring field 3. There is no negotiation or insecure
fallback.
The authenticated server rejects zero or negative timestamps, and the
participant passes the exact value to the apply callback. The request handler
timestamped overload fails closed by default, so direct handler implementations
must explicitly accept the durable timestamp. A participant never substitutes a
local clock value for a supplied decision timestamp. Authenticated gRPC COMMIT
requires this durable timestamp; a timestamp-free network decision remains
in-doubt and blocks coordinator readiness. A first participant COMMIT also
fails closed without a positive authoritative timestamp, including direct and
in-process callers: endpoint naming is not permission to synthesize a local
timestamp. Timestamp-omitting overloads remain usable only to replay a persisted
COMMIT intent or acknowledge an already durable COMMIT. Before storage apply,
the participant synchronously appends a distinct `COMMIT_INTENT` WAL record with
the supplied timestamp. Recovery rejects a conflicting or
orphaned intent; the later `COMMIT_TX` is written only after apply succeeds.
Thus retries and restarts retain the first received timestamp even when DB
apply fails or crashes before terminal acknowledgement. Coordinators and shard services must be deployed
from matching builds: an older server cannot implement the timestamped wire
contract, and mixed-version delivery is not claimed. The timestamped
`RequestHandler` overload changes the C++ vtable, and the added protobuf method
changes generated stubs; all linked participants, coordinators and services
must be rebuilt together. In-place C++ binary/ABI mixing is unsupported.
The public `WALTypeDomain` enum gains value 4 (`PARTICIPANT_2PC`) without
renumbering values 0..3. Consumers that persist, serialize or switch over the
enum must rebuild and explicitly handle the new value; no numeric migration is
performed.
Existing PREPARE/COMMIT/
ABORT WALs retain their encoding. New participant instances open WALs with the
exclusive `PARTICIPANT_2PC` domain, which accepts PREPARE, COMMIT_INTENT,
COMMIT, ABORT and recovery-neutral CHECKPOINT. This preserves reading of valid historical participant
histories using the overlapping 5/6/7/8 values. Canonical does not accept type 9.
It is not a globally unique on-disk magic: historical Participant and
Canonical streams overlap on 5/6/7/8, and the WAL bytes have no persistent
stream-identity field. Complete physical isolation therefore requires separate
configured directories and is not inferred by the decoder. A directory
misconfigured with another canonical record, including types 1..4, is
rejected by the participant domain; semantically incompatible but
type-overlapping 5/6/7/8 history cannot be distinguished from bytes alone.
Recovery validates payload shape/state as a second fence. No actual old-binary
replay test exists for type 9; executable downgrade compatibility remains
untested and rollback to historical binaries requires an externally enforced
offline fencing/reconciliation gate. Shared coordinator recovery treats an
accepted `CHECKPOINT` record as an explicit no-op and continues to reject all
other non-2PC types. CrossShard's timestamp is in
nanoseconds, whereas `MVCCStore` uses an HLC encoding with milliseconds and a
logical counter (`include/storage/hlc.h`). The local 2PC batch now uses the
exact integer conversion and transactional identity checks for primary history,
but this does not ratify a shared timestamp domain or establish a
crash-idempotent Participant apply with versioned indexes. The values must not
be treated as interchangeable outside that explicitly bounded path.
`getTransactionRecord()` exposes a
value snapshot for lifecycle/participant status synchronization; it does not
transfer ownership of internal state.

During a live facade operation, 2PC participant `committed` and `aborted`
flags reflect the canonical coordinator's actual phase-two acknowledgements,
including partial delivery; a durable decision alone does not set them. These
flags are not a separate durable acknowledgement record or a promise to
reconstruct facade status after restart. Incomplete phase-two delivery or
completion blocks canonical readiness. Recovery must still be externally
serialized with lifecycle operations, not run online.

Non-null decision timestamps in Raft decision records and snapshots, and in
canonical or distributed coordinator decision WAL replay, must be integer
nanoseconds in `[1, INT64_MAX]`. Malformed or out-of-range values are rejected
instead of being numerically converted. Optional timestamp-free decisions
remain supported where the respective contract permits them. Historical
records with previously accepted malformed timestamps now require operator
reconciliation. Participant COMMIT WAL replay applies the same validation
when its timestamp is present; a missing field retains its existing
unspecified value `0`. Global transaction COMMIT replay requires the timestamp
and applies the same integer/range validation, including for completed
records. A missing or malformed field fails replay before phase-two delivery;
affected historical WALs require operator-controlled reconciliation.
Callers must treat the recovery exception as a readiness blocker; the manager
does not itself establish a system-wide readiness gate.

The lower-level `TwoPhaseCommitCoordinator::Config` accepts an optional
`decision_writer`/`decision_lookup` pair, which must be installed together.
`CrossShardTransactionConfig` exposes a shared `raft_decision_store` for
quorum-backed decisions; it passes that store's writer and lookup to the
canonical coordinator. This decision-authority option is separate from the
shared-WAL owner/stream binding described above. If the store is absent,
CrossShard retains its existing
local-WAL-only behavior.
`RaftShardManager::createTwoPhaseCommitDecisionStore()` creates the store for a
managed shard, restores any installed decision snapshot, and retains that
shard's Raft instance. Assigning the shared store to CrossShard configuration
installs both callbacks and retains the store's lifetime. The store requires
the current writable single-voter leader and a healthy durable journal; it serializes
writers sharing the same Raft instance,
scans committed and retained-uncommitted entries, and rejects conflicting
decisions. The lookup returns only committed decisions. A missing or corrupt
log entry, unavailable authority, term change, or conflicting history fails
closed.
For multi-voter groups, lookup, every writer path, and decision-snapshot
capture or creation throw until a safe quorum-bound read barrier is provided.
Snapshot restoration remains available. This is an intentional availability
and compatibility restriction, not a proof of multi-node 2PC recovery.
An isolated Linux root-CMake Debug build of this restriction used system
packages and diagnostic dependency mode. Its first five-CTest run passed two:
CRUD and DB state machine; transport failed and persistence and 2PC timed out.
A retry passed all three previously failing CTests. These intermittent failures
remain unexplained and the retry is not stability evidence.
In a later three-repeat run, CRUD, 2PC, persistence and DB state-machine
CTests each passed three times; transport failed on its second repetition
because no follower election marker appeared after leader SIGKILL. A shorter
election-timeout experiment did not fix the failure and was reverted.

When configured, a normal commit must pass the authority before local decision
WAL or phase two; recovery checks the authority first, rejects
local/authoritative conflicts, and reconciles a quorum decision into the local
WAL before replaying phase two. If the authority has no committed decision,
recovery can proceed with ABORT only after the writer confirms it. If these
callbacks are absent, behavior remains local-WAL-only.

`RaftSnapshotManager` writes the legacy snapshot format when no extensions are
supplied; it also reads those legacy files. Named extensions use the version-2
format, with an independent SHA-256 checksum per extension. Older binaries do
not read version-2 files. `RaftTwoPhaseCommitDecisionStore::createAndInstallSnapshot()` captures all
committed decisions through the requested boundary, persists them under
`kSnapshotExtensionName`, installs the application snapshot, compacts Raft, and
advances the shared in-memory decision state as one serialized operation.
Its overload accepting `RaftSnapshotExtensions` merges additional consumer
extensions into the same persisted snapshot and rejects a name collision with
the 2PC extension; the existing single-voter authority policy for 2PC capture
is unchanged. `RaftConsensus::captureCommittedEntryConsumerSnapshotExtensions()`
captures registered consumer extensions only after validating the exact
committed index/term. Consumer capture hooks must ensure their own state is
exactly at that boundary. Callers still choose when to snapshot and must provide
the complete application state. The lower-level `captureSnapshotState()`
remains available for custom snapshot assembly. At local startup,
`RaftShardManager` loads the exact persisted snapshot for a nonzero installed
anchor, restores each required consumer extension, checks the DB watermark
against that anchor when configured, and only then replays the suffix and
publishes/starts the shard. This startup recovery does not change the
caller-configured `ShardRPCServer::RaftSnapshotInstallHandler`: remote
application, consumer, and journal installation is not made atomic by these
hooks and remains fail-closed unless the application safely wires it. After
loading and installing a snapshot, startup can
construct the store with the `RaftSnapshotManager` overload. It loads the
snapshot at the journal's installed boundary and restores the named extension
before the store is returned; a missing snapshot, mismatched boundary, or
missing decision extension throws. The low-level constructor and
`restoreSnapshotState()` remain available for callers that manage snapshot
loading themselves. Restore rejects corrupt, wrong-group, regressing,
boundary-mismatched, or conflicting state; lookups and writes remain fail-closed
if the compacted Raft boundary has no restored decision state.

The manager also serializes compaction with Raft state transitions and keeps the
in-memory snapshot index and term aligned with the durable log anchor. Snapshot
creation remains an explicit operation. `RaftShardManager` can construct the
snapshot-aware store, but callers must invoke the factory and inject the shared
store into CrossShard configuration; no store is created automatically during
manager startup. The store does not route requests to a remote leader: the
coordinator must receive the current leader's Raft instance or provide an
external leader-routing layer.
Follower snapshot transport and automatic catch-up are now available through
explicit mTLS peer and restore callbacks, but the application must bind those
callbacks to its transactional state restore and to any live decision-store
refresh. Leader routing, crash/failover, and release-platform evidence remain
required before claiming end-to-end quorum-backed 2PC.
Adding the extension map changes the public `RaftSnapshot` C++ layout; consumers
must rebuild against matching headers and libraries. The transfer-size setting
also changes `RaftSnapshotManager::Config` layout; mixed-version binary ABI is
not guaranteed.
The snapshot-install RPC is additive on the protobuf wire, but the new snapshot
resolver, installer and timeout fields change public Raft/RPC config-struct
layouts; C++ consumers must rebuild together. An older peer that does not
implement the RPC cannot catch up across compaction and remains unacknowledged.

The receiver-side journal primitive `RaftState::installSnapshotFromLeader()`
accepts only another configured member, a non-stale term, and a snapshot
boundary with a positive index and term. It
atomically rewrites the durable Raft journal and hard state; a
matching local boundary preserves its suffix, while a conflicting committed
boundary is rejected without changing the journal. A snapshot beyond the local
commit index is also rejected before journal or hard-state replacement if its
term is older than the local committed entry or compacted anchor. The check does
not prove that a snapshot with an equal or newer term contains the same history:
authenticated provenance, committed membership, anti-rollback and coordinated
DB/Raft/2PC activation remain open. The payload may already have been stored
by the caller before this journal check. A snapshot from a leader in
the current term is accepted even if the follower voted for another member;
that prior vote remains durable and prevents a second vote in the term. If the
boundary does not match only uncommitted local history, that suffix is discarded. The caller must
validate and durably store the snapshot payload before calling this method, and
restore the application state before serving requests. This primitive does not
transfer snapshot bytes, apply the application snapshot, or provide the mTLS
RPC path; follower catch-up is therefore not yet end-to-end.
`ShardRaftInfo::last_applied` remains unavailable unless the manager has an
initialized or snapshot-restored DB state machine, in which case it reports
that machine's durable watermark. The value alone does not establish a
crash-atomic DB/Raft/2PC snapshot boundary.
The separate payload boundary `RaftSnapshotManager::installTransferredSnapshot()`
validates a complete serialized snapshot file, enforces
`Config::max_transfer_bytes`, enforces
`Config::max_uncompressed_snapshot_bytes` before accepting decoded payload
bytes, and installs the file atomically. The RPC caller must
coordinate the file with journal installation and application-state restoration.
Its chunk overload rejects inconsistent indices/counts, missing or misplaced
final markers, empty chunks, oversized aggregate input, and per-chunk SHA-256
mismatches before installing any file. This protects the snapshot-file boundary;
it does not authenticate the sender or install the Raft journal/application state.
`max_snapshots` must be positive; a zero value now throws during construction
instead of deleting the installed snapshot. Local compaction retains its installed
snapshot and newer transferred files that may still be awaiting activation.
Pending transfers or logged cleanup failures can exceed the retention target.

Roll out only after quiescing older coordinators and preserving all log domains.
Unresolved older records require explicit maintainer reconciliation. Rolling
back before the first new 2PC write is different from downgrading an activated
coordinator: older CrossShard binaries do not consume the new canonical log
directory. Do not downgrade after activation without an explicitly reviewed
state-reconciliation/migration procedure; this includes any version-2 Raft
snapshot carrying decision extensions. Older readers cannot consume that
format; merely deleting the new directory or draining its pending count is not
a safe rollback.

Participants require a WAL and explicit validation/locking, durable apply, and
lock-release callbacks for new PREPAREs. Missing callbacks leave readiness false
and reject PREPARE before acquiring locks or recording a vote; they are no longer
implicit successful no-ops. A recovered PREPARE without lock callbacks fails
startup; with lock callbacks but no apply callback, COMMIT fails and ABORT remains
available. Existing deployments must configure all three callbacks before
enabling writes. Participants sync PREPARE before voting YES and terminal
records before ACK; missing WAL configuration also leaves readiness false.
`prepare_timeout` is an uncertainty-reporting threshold: the existing
`abortTimedOutTransactions()` API returns zero, retains prepared locks and
never writes ABORT. Delayed authoritative decisions and duplicate requests
remain accepted. Application callbacks must be transaction-ID idempotent
across a crash between applying changes and recording COMMIT, and must atomically
persist business writes before returning true; participant WAL durability alone
does not make an asynchronous application write durable.

Participant `recovery_complete` means WAL replay and lock restoration finished;
it does not mean every in-doubt transaction is resolved. `ready`,
`recovery_status`, and `active_in_doubt` expose resolution blockers. Recovered,
expired or failed-apply prepares block health/new PREPARE while decision RPCs
remain available. Ordinary live prepares do not block readiness.
`WALManager` deliberately separates the bounded serving cache from physical
recovery integrity. `readCompleteHistory()` returns the former and fails after
cache eviction or explicit truncation. Callback-based `TwoPhaseCommitCoordinator`,
`DistributedTransactionCoordinator`, `TwoPhaseCommitParticipant`,
`GlobalTransactionManager`, and `DistributedTransactionManager` recovery retain
compact state built for every complete physical entry before the cache is
trimmed. They do not promise to retain or expose raw history; the serving cache
is limited by 10,000 entries and 64 MiB by default. One logical entry is
limited to 16 MiB. Startup replay fails closed after 100,000 records or 256 MiB
of physical value bytes by default. Eviction alone does not invalidate callback
state. These limits bound accepted replay input and the raw cache, not the
total heap used by callback-maintained transaction maps.
`MetadataShard` startup also stages the physical metadata WAL replay before
publishing state; evicted serving-cache entries do not alone prevent startup.
An existing unbound snapshot or incomplete replay blocks startup. Explicit
`recoverFromWAL()` still requires the complete cached prefix. Persistent
strong-consistency mode and shard snapshot creation remain disabled until
their respective durable consensus and snapshot-anchor contracts exist.
[`MetadataShardRouter`](../../include/sharding/metadata_shard.h) is currently
process-local: it selects a registered `shard_N` by
`std::hash(key) % num_shards`, holds its registry mutex through shard calls,
and does not provide a network hop. A zero shard count is accepted by the
constructor and makes routing divide by zero. Missing shard mappings return
not-found-shaped results, and scatter-gather does not report an incomplete
registry. See the tracked
[router safety task](ROADMAP.md#metadata-shard-router-registry-safety);
distributed-metadata consumers must not infer durable or cross-process
routing from this API.
`MetadataWAL::initialize` now accepts an optional synchronous replay callback;
this is a C++ ABI change, so consumers must rebuild with matching libraries.
`hasCompleteRecoveryReplay()` remains fail-closed for a missing
sequence prefix, LSN gaps, non-complete storage recovery, explicit truncation,
an append with an ambiguous failure outcome, or an unsuccessful durability
confirmation; recovery also requires a confirmed durable tail.
An unsuccessful physical checkpoint also permanently invalidates the current
instance's replay-integrity flag; a later flush cannot restore that flag.
`WALStorage::flush()` returns `ERR_STORAGE_TRANSACTION_FAILED` if rotation left
no active writable segment, rather than reporting successful durability.

The added WAL configuration fields and callback-recovery members change C++
object layouts. Rebuild WALStorage, WALManager, both transaction managers,
coordinator/participant implementations and their consumers together through
the configured CMake dependency graph. Relinking only changed objects against
older archives or loading older DLLs is unsupported, even when linking succeeds.
This binary ABI requirement is separate from the on-disk encoding contract;
it does not require deleting or rewriting existing WAL files.

Coordinator WAL startup uses strict incomplete-tail rejection: a physically
partial final record prevents construction, remains on disk as evidence, and
requires operator reconciliation. The participant preserves the canonical
WAL-storage `truncated_tail` status for its separate permissive-tail contract.
Neither path replays a partial frame. Transaction-aware retention/compaction
still requires a separately agreed retry horizon. Explicit transaction-aware WAL
deletion remains outside this contract, as does detection of loss of the entire
WAL directory. Coordinator, participant, and replication WAL encodings are
unchanged and are not interchangeable.

## `ShardRouter` public surface

The declarations in `include/sharding/shard_router.h` expose:

| Declaration | Declared behavior / result |
|---|---|
| `ShardRouter::Config` | `local_shard_id`; `scatter_timeout_ms` defaults to 30000; `max_concurrent_shards` defaults to 10; query pushdown defaults on and result caching defaults off |
| Constructor | Takes shared `URNResolver` and `RemoteExecutor`, a config reference, and optional `PrometheusMetrics` / `TrueTime` shared pointers |
| `get(URN, optional snapshot timestamp)` | Returns `optional<nlohmann::json>` |
| `put(URN, JSON)` and `del(URN)` | Return `bool` |
| `analyzeQuery(string)` | Returns `RoutingStrategy` |
| `executeQuery(string)` | Returns combined JSON; header notes scatter-gather fallback when single-shard extraction is inconclusive |
| `scatterGather(string)` | Returns one `ShardResult` record per invoked shard |
| `executeOnShards(string, shard_ids)` | Returns per-shard result records; header says unknown or unhealthy IDs are skipped with a warning |

These are declaration/header semantics. They do not establish that each transport, caching, or
query-pushdown path is enabled or conformant in every build. The implementation is
`src/sharding/shard_router.cpp`; `tests/sharding/CMakeLists.txt` conditionally registers the
contract-hardening and focused sharding tests.

## Request-context-aware transport (`MTLSClient`, `RemoteExecutor`)

Additive overloads taking `const themis::query::RequestContext&`
(`include/query/request_context.h`: deadline + cancellation token); existing
overloads are unchanged.

| Declaration | Behavior |
|---|---|
| `MTLSClient::get(endpoint, path, ctx)`, `MTLSClient::post(endpoint, path, body, ctx)` | Resolve/connect/TLS handshake/write/read run as async Boost.Asio operations on a private per-call `io_context` driven by the calling thread. A 10 ms poll timer evaluates the token, request deadline and per-stage timeout (`connect_timeout_ms` for resolve/connect/handshake, `request_timeout_ms` for write/read) and aborts the pending operation. All handlers complete before return; no thread/socket/timer outlives the call. |
| `MTLSClient::Response::cancelled` / `timed_out` / `stage_timed_out` | `cancelled`: token cancelled. `timed_out`: the supplied context deadline expired (which may be a per-shard child budget). `stage_timed_out`: a connect/request stage timeout fired while the context was live; it is exclusive with `timed_out` and never retried. A refused or failed connection sets none. Retry back-off honours the context. |
| `RemoteExecutor::get(shard, path, ctx)`, `RemoteExecutor::post(shard, path, body, ctx)` | Check the context before the circuit breaker, then propagate it into the transport. `Result::cancelled` / `timed_out` / `stage_timed_out` mirror the response. A cancel is not recorded as a circuit-breaker failure; a timeout is. |

Explicit limits (QRY-07 is not complete):

- Cancellation is observed by polling (~10 ms), not by wake-up.
- `MTLSClient::put/del`, the `authorization_header` `post` overload,
  `RemoteExecutor::put/del/executeQuery/postBinary`, the connection-pool path and
  all legacy overloads remain synchronous and non-interruptible. On the legacy
  path `tcp_stream::expires_after()` does not bound blocking Beast calls, so its
  configured timeouts are not enforced.
- In-flight abort is tested for the TLS handshake against a non-responding peer;
  write/read abort uses the same mechanism without a dedicated test, and there is
  no end-to-end test against a real shard server.

## Shard write fencing and transaction credentials

- `EpochFencingManager` accepts a token only for its configured shard and only
  when its nonzero epoch exactly equals the current epoch. Empty or mismatched
  issuer strings, wrong-shard tokens, stale epochs, and future epochs are
  rejected. `applyWithToken()` checks and applies the storage callback while
  holding the epoch-transition shared guard; `bumpEpoch()` takes the exclusive
  guard and therefore waits for an active guarded write to finish.
- The 2PC coordinator obtains a target-shard token from its configured provider,
  includes it in the serialized PREPARE payload, and rejects writes when the
  provider or token is invalid. The participant validates the token before
  invoking prepare-time validation/locking, retains it with prepared state, and
  writes it to participant WAL. Before applying COMMIT, it revalidates the token
  atomically with the storage callback through `applyWithToken()`. A duplicate
  PREPARE returns the stored vote only if its operations, issuer, shard, and
  epoch match the recorded request, including after WAL recovery.
- `ShardRPCClient::prepare(txn_id, operations)` returns false without dispatch;
  callers must use the explicit-token overload. The token is carried in the
  existing gRPC `transaction_data` payload. Distributed and cross-shard
  transaction write paths likewise fail closed when no nonzero, issuer-bearing,
  target-scoped token is supplied.
- A failed Phase 2 acknowledgement returns coordinator `ERROR`; the decision
  remains unresolved rather than being marked complete. WAL-backed coordinator
  configurations retain the recorded decision for recovery. Remote abort
  adapters report the actual acknowledgement status.
- Shard gRPC COMMIT and ABORT now require an authenticated X.509 peer that
  resolves unambiguously through `coordinator_identity_bindings`, and the
  request's coordinator ID must match that certificate binding. The resolved ID
  is forwarded to the participant; COMMIT requires a matching recorded PREPARE
  identity, including after WAL recovery. An authenticated ABORT must match an
  existing PREPARE identity; when PREPARE never reached the participant, it is
  durably recorded as a tombstone so that a late PREPARE cannot resurrect the
  transaction. Unmapped, ambiguous, spoofed, or transaction-mismatched callers
  are rejected. This binds the caller to a recorded participant transaction,
  but does not independently verify the coordinator's durable decision;
  authoritative decision resolution remains an open blocker.

The issuer is an identity string checked for emptiness/equality, not a
cryptographically signed credential or authenticated-principal binding. These
contracts do not establish shared durable DR metadata or genuine multi-process
failover/recovery E2E behavior; both remain open blockers.

## Caller and maintainer obligations

### Shard transfer (DIS-03)

`AutoRebalancer` now requires a `MigrationExecutor` instead of a `DataMigrator`.
`makeShardTransferExecutor()` connects a trusted, storage-owned immutable range
export to `ShardRPCClient::transferShard()`. The source adapter supplies the
exact assigned manifest, a verified-mTLS target client, and a bounded indexed
chunk reader. The adapter must use its durable assignment to bind the approved
operation to a migration ID, source, destination, range and topology epoch; the
migration ID is independently assigned and need not equal the operation ID.
The manifest also binds the snapshot watermark, chunk count, byte count and
ordered-payload SHA-256.

Storage adapters can use `materializeShardRangeSnapshot()` to encode a pinned,
ordered scan of live logical records for a half-open token range. The helper
validates ordering and token bounds and produces an immutable, indexed export
of up to 64 MiB. It neither derives routing tokens nor opens the backing
snapshot; those are the adapter's responsibility. The receiver's local
`readVerified()` API can inspect the persisted stream only for the exact,
still-current verified manifest. It is not a network read or cutover API.

Do not wire a production scanner by hashing MVCC base keys directly.
`RoutingKeyDescriptor` and `resolveRoutingToken()` now expose typed,
versioned token resolution; `RingOwnershipSnapshot` captures exact segments
and `ownsKeyInSnapshot()` checks token ownership against the snapshot epoch.
These helpers are not connected to the existing routing calls or to durable
assignments. `MVCCStore::SnapshotReader` now provides one-sequence enumeration,
version selection and explicit `Put`/`Delete` records, but it is process-local
and cannot resume after source restart. Production export remains disabled
until these primitives are composed with durable assignment authorization,
range quiescence, durable export/checkpoints and recoverable fenced cutover.

The destination exposes dedicated PREPARE, stream, verify and abort RPCs only
when configured with a `ShardTransferStore`, verified client certificates and
explicit transfer identity bindings. The store requires a durable assignment
and rechecks its currency on each request. PREPARE and chunk acknowledgements
reflect durable staging; successful verification does not publish the range.
This API neither uses 2PC PREPARE nor falls back to HTTP or local staging on
the sender.

The supplied executor reports at most `TRANSFER_VERIFIED`; only an executor
with an authoritative fenced cutover may return `OWNERSHIP_COMMITTED`.
Application composition must supply the export and authority adapters; the
server does not provision them automatically.

### DIS-03 routing and snapshot primitives

The [architecture record](ARCHITECTURE.md#dis-03-routing--und-snapshot-grundlagen)
describes the implemented boundaries and the remaining production gates. These
are local C++ primitives, not new RPC fields or a production transfer
composition.

| Implemented boundary | Contract |
|---|---|
| `RoutingKeyDescriptor` and `resolveRoutingToken()` | Exact key bytes, key type, supported algorithm/version and nonzero epoch resolve to a token. Partition-key FNV-1a/mix behavior has fixed vectors; UUID resolution is available only with xxHash and the explicit xxHash64 seed-0 identifier. Unsupported descriptors fail closed. Existing routing calls are unchanged. |
| `RingOwnershipSnapshot` and `snapshotOwnership()` | Copies actual ring entries into immutable, normalized half-open intervals; computes a SHA-256 fingerprint over the epoch and entries. It represents the full-ring singleton and `2^64` endpoint explicitly. The supplied epoch and fingerprint are not authority credentials. |
| `ownsKeyInSnapshot()` | Resolves a descriptor, requires its epoch to equal the snapshot epoch, and checks exact token ownership. This does not authorize an assignment or prevent topology changes. |
| `RocksDBWrapper::SnapshotHandle` and `MVCCStore::SnapshotReader` | Own one RocksDB snapshot and its sequence; select the latest committed visible version per logical key under one HLC watermark; report tombstones explicitly and propagate cancellation, limits, iterator, and callback errors. The reader is process-local, not a durable transfer export. |
| Durable transfer and ownership cutover | Not provided by these primitives. Durable assignment, export/resume, write quiescence, staging composition and authoritative fenced ownership commit remain required before rebalance completion. |

Manifest evolution must explicitly bind key type/algorithm version, actual
ownership segments, export format, snapshot sequence/HLC and logical record
count alongside the existing assignment fields and digest. The current
ascending-range manifest and key/value framing cannot silently acquire these
semantics; version negotiation and migration of callers require review.
Assignment admission and target publication remain separate authority steps.

#### Token compatibility vectors for review

`partition-key/fnv1a-mix64-v1` names the existing `hashKey()` algorithm, not a
replacement hash. Input/output are hexadecimal bytes and unsigned 64-bit
hexadecimal tokens. The focused routing test asserts these values; execution
evidence remains pending until the target is built and run.

| Input bytes | Expected token |
|---|---|
| `61` | `82a2a958a9bece5b` |
| `616263` | `33ebaf9927cbc5bd` |
| `610062` | `ab78f5eca36d0e2b` |
| `ff` | `1bbd5c813c69a8d7` |

The existing hash primitive maps an empty byte string to `efd01f60ba992926`;
that is not approval to admit an empty routing key. Empty logical keys remain
invalid for export. URN vectors must use the actual UUID string bytes with
xxHash64 seed 0 and compare against deployed placement fixtures before
as existing UUID string bytes; treating a UUID as binary or changing its
spelling is not allowed. The explicit descriptor rejects UUID token resolution
when xxHash is unavailable; `std::hash`-based placements have no portable
token and are not silently assigned the xxHash contract.

- Do not bypass the bounded fallback or reinterpret exhausted routing as success.
- Do not resolve an uncertain transaction without its coordinator/recovery path.
- Preserve canonical error codes and versioning rules in the contract header.
- Test the changed contract in `tests/sharding/test_sharding_contract_hardening_focused.cpp` or the closest focused suite registered in `tests/sharding/CMakeLists.txt`.

See `IMPLEMENTATION.md` for source mapping and `MODULE_GUIDE.md` for the change workflow.
