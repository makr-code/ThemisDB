---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-12"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/sharding/shard_router.h"
  - "../../include/sharding/distributed_coordinator.h"
  - "../../include/sharding/consensus_factory.h"
  - "../../include/sharding/shard_rpc_client.h"
  - "../../include/sharding/shard_rpc_server.h"
  - "../../include/sharding/shard_artifact_fragment_store.h"
  - "../../proto/sharding/shard_rpc.proto"
  - "../../include/distributed_tensor/shard_rpc_fragment_fetcher.h"
  - "../../include/sharding/cross_shard_transaction.h"
  - "../../include/sharding/wal_manager.h"
  - "../../include/sharding/auto_rebalancer.h"
  - "../../include/sharding/shard_transfer_executor.h"
  - "../../include/sharding/shard_transfer_store.h"
  - "../../include/sharding/data_migrator.h"
  - "../../include/sharding/shard_rpc_server.h"
  - "../../include/sharding/consistent_hash.h"
  - "../../include/sharding/raft_consensus.h"
  - "../../include/sharding/raft_shard_manager.h"
  - "../../include/sharding/raft_state.h"
  - "../../include/sharding/README.md"
  - "../../include/sharding/ROADMAP.md"
  - "../llm/ARCHITECTURE.md"
  - "../../include/sharding/raft_storage_ownership.h"
  - "../../src/sharding/raft_storage_ownership.cpp"
  - "../../tests/sharding/test_peer_identity_config.cpp"
  - "../../include/sharding/raft_db_state_machine.h"
  - "../../include/sharding/metadata_shard.h"
  - "../../src/sharding/metadata_shard.cpp"
  - "../../include/metadata/distributed_catalog.h"
  - "../../src/metadata/distributed_catalog.cpp"
  - "../../tests/metadata/test_distributed_catalog.cpp"
  - "../../include/sharding/raft_two_phase_commit_decision_store.h"
  - "../../include/storage/mvcc_store.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../src/sharding/consistent_hash.cpp"
  - "../../src/sharding/raft_shard_manager.cpp"
  - "../../src/sharding/raft_consensus.cpp"
  - "../../src/sharding/raft_state.cpp"
  - "../../src/sharding/raft_db_state_machine.cpp"
  - "../../include/sharding/shard_repair_engine.h"
  - "../../src/sharding/shard_repair_engine.cpp"
  - "../../include/utils/thread_join_utils.h"
  - "../../src/sharding/raft_two_phase_commit_decision_store.cpp"
  - "../../src/sharding/shard_artifact_fragment_store.cpp"
  - "../../src/main_server.cpp"
  - "../../src/sharding/admin_operations.cpp"
  - "../../src/sharding/auto_rebalancer.cpp"
  - "../../src/sharding/data_migrator.cpp"
  - "../../src/sharding/shard_rpc_client.cpp"
  - "../../src/sharding/shard_rpc_server.cpp"
  - "../../src/sharding/shard_transfer_store.cpp"
  - "../../src/storage/mvcc_store.cpp"
  - "../../tests/sharding/test_dis03_routing_contract_focused.cpp"
  - "../../tests/storage/test_mvcc_range_export.cpp"
  - "../../docker/hyperscaler/docker-compose.hyperscaler-sharding.yml"
  - "../../deployment/kubernetes/crds/themisdb.vcc.io_themisdbs.yaml"
  - "shard_router.cpp"
  - "cross_shard_transaction.cpp"
  - "wal_manager.cpp"
  - "../../include/sharding/detail/two_phase_commit_contract.h"
  - "../../include/sharding/two_phase_commit_coordinator.h"
  - "../../include/sharding/distributed_transaction.h"
  - "../../tests/test_two_phase_commit.cpp"
  - "../../ROADMAP.md"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W48"
---

Exact model backend not verifiable from final document text alone.

# Sharding Module Architecture

## Kontext

`src/sharding/` owns partition topology, shard routing, distributed coordination/consensus adapters, cross-shard transaction orchestration, shard WAL integration, and migration/rebalance/repair operations. It does not own the underlying storage engine or the separate replication module's replica lifecycle.

## Provider / consumer boundary

**Current:** [`ShardRouter`](../../include/sharding/shard_router.h) provides
routing to consumers such as query federation; shard WAL coordination consumes
storage WAL facilities. The entity server's write-concern path uses the
sharding coordinator, not `replication::ReplicationManager`. Coordinator,
transport and store lifetimes and ACK identity must be established on each
wired path; the current ACK limitations below preclude inferring replica
durability. [`tests/sharding`](../../tests/sharding/) provides focused test
sources, not a current pass.

**Target:** Domain operations exposed through the
[server plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md) must retain
the explicit shard/ACK and recovery contracts in [ROADMAP.md](ROADMAP.md).

### TransactionWAL shared-consumer boundary (source inspection 2026-12-10)

`TransactionWALConfig` can explicitly bind a `TransactionWAL` consumer to a
caller-owned `WALManagerSharedOwner`, registered stream, and shard identity.
The snapshot directory remains required in both modes, the sync policy must
match the owner, and shared mode rejects a second physical WAL directory;
dedicated mode remains unchanged. The `themis.transaction/v1` codec validates
transaction lifecycle payload fields before append and strict owner recovery,
while global physical LSN gaps remain valid for a stream. It does not impose
2PC terminal-decision transitions, replace the canonical coordinator WAL, or
wire a replica-wide owner into production startup. The tests exercise an
isolated real `WALStorage` file, not CrossShard production composition,
coordinator recovery authority, or RocksDB's internal WAL.

### Metadata shard router boundary (source inspection 2026-12-04)

[`MetadataShardRouter`](../../include/sharding/metadata_shard.h) is an
in-process registry, not a network transport. It maps
`std::hash(key) % num_shards` to a local `shard_N` object; the partition does
not participate in the hash. No production constructor/caller was found for
this router or [`DistributedMetadataCatalog`](../../include/metadata/distributed_catalog.h);
the [metadata test fixture](../../tests/metadata/test_distributed_catalog.cpp)
creates three in-memory shards with persistence disabled. `MetadataShard`
persistence is opt-in, persistent strong-consistency initialization currently
fails closed, and snapshot creation is disabled. These sources therefore do
not establish a durable cross-process catalog.

`MetadataWAL::initialize()` treats reinitialization as replacement of the
single owned `WALManager`: it closes the previous manager before opening the
candidate and publishes the candidate only after complete physical replay and
durable-tail confirmation. Any failure leaves the wrapper closed rather than
retaining the former writer. The synchronous replay callback runs while the
wrapper mutex is held; it is intentionally non-reentrant and must not call
back into the same `MetadataWAL` instance or acquire locks that lead to such a
call. Callback-built recovery state remains caller-staged until initialization
reports success.

Metadata may opt into an externally supplied `WALManagerSharedOwner`; this
does not move owner construction into `MetadataShard` or establish a replica-wide
service. Shared mode derives no `data_dir/wal`: `data_dir` continues to own
snapshots while the caller-owned owner retains the physical WAL directory.
The complete registration manifest maps
`themis.metadata/v1` only to `WALTypeDomain::METADATA` and binds the registered
stream to `MetadataShardConfig::shard_id`. Dedicated WAL files are unchanged
and are never migrated or dual-read. Replay uses the filtered stream callback
before cache eviction, so another stream's globally assigned LSN values are
allowed gaps rather than missing metadata history.
Before a Shared metadata append reaches physical I/O, and again during strict
Owner reopen, the same `MetadataWALEntry::fromWALEntry()` decoder used by the
facade validates required JSON fields, types and the defined partition range.
Additional fields remain compatible. `MetadataWAL::initialize()` performs
this validation even when no caller replay callback was supplied, and
`MetadataWAL::writeEntry()` performs the same codec round-trip before every
dedicated or shared physical append.

Owner poisoning is physical-directory global for append/flush and recovery
progress. A consumer-callback failure or append with a possible I/O outcome
blocks every registered stream until strict reopen. Admission rejection before
I/O does not count as a durable ACK and does not by itself poison the owner.
Metadata raw-history reads use an inclusive LSN start and fail if that exact
record was evicted; they must not silently return only the retained suffix.
`TransactionWAL::readEntries()` has the same fail-closed principle for
shared-owner health and payload/replay failures: exceptions propagate to the
coordinator recovery path instead of appearing as successful empty history.
Installed metadata and cached WAL reads are not atomically revoked by this
physical-owner transition; consumers must use `hasCompleteRecoveryReplay()` or
the next mutation acknowledgement to observe the unavailable durability state.

The router also holds its global `shards_mutex_` while calling shard methods
for reads, writes, deletes, scatter-gather listing, and statistics. A write
can include the shard's consensus wait while that registry lock is held, so
unrelated shard operations and registry changes are serialized. Its
constructor accepts zero shards, while routing later divides by the configured
count. Track the registry-scope and configuration defects in
[SH-META-ROUTER-01](ROADMAP.md#metadata-shard-router-registry-safety);
do not infer production throughput or availability from the focused tests.

No runtime provider/consumer contract for LoRA artifact distribution is
established: the former in-memory distribution/receipt API has been removed,
and generic `SecureTransportClient` is not wired as a LoRA artifact provider.
The Raft manifest, verified blob pull and reconciliation path remain planned;
see the [LLM publication boundary](../llm/ARCHITECTURE.md#adalora-publication-and-consumption-boundary)
and [sharding README](../../include/sharding/README.md#adapter-distribution).

The cloud backup coordinator currently uploads one local checkpoint under
each requested shard identifier and its restore path downloads without
applying the artifacts. The [roadmap](ROADMAP.md) tracks independent shard
capture, durable catalog and verified restore; provider wiring alone does not
establish a recoverable distributed backup.

### Routing and read-result boundaries (source inspection 2026-11-30)

These are implemented **conditional call chains**, not proof of an exposed
deployment. [`APIGateway`](../server/api_gateway.cpp) needs an injected shared
router and sharding/federation enabled; its HTTP source is built only with
`THEMIS_ENABLE_HTTP_SERVER` ([CMake](../../cmake/CMakeLists.txt)). The
inspected server startup does not establish an `APIGateway` or
`QueryFederation` registration. A host must construct and inject these objects;
RPC declarations, test fixtures and the compiled source list do not establish
an active service. The router holds shared resolver/executor dependencies,
and its asynchronous work captures the router and query; the caller must keep
them alive until the call completes.

1. **Entity route:** gateway authentication runs only when an enabled
   `AuthMiddleware` is supplied; `/entities/{urn}` is parsed as
   `urn:themis:{model}:{namespace}:{collection}:{uuid}`. The gateway calls
   `ShardRouter::get`, which sends the full URN in `/api/v1/data/{urn}` and
   optionally a `snapshot_ts` query parameter. The resolver selects a ring
   owner using **only UUID** (`URN::hash`: xxHash64 seed 0 when available,
   otherwise `std::hash`) and looks up `ShardInfo` in topology. The local
   branch calls `executeLocal`, which returns fabricated `found: true` URN
   metadata rather than reading RocksDB or honoring the snapshot; the remote
   branch uses `RemoteExecutor` mTLS HTTP GET. The inspected
   [`HttpServer`](../server/http_server.cpp) does not register that exact
   `/api/v1/data/{urn}` route, so the remote storage consumer is not
   established. The gateway maps both missing entity and routing errors to
   HTTP 404. See [`urn.cpp`](urn.cpp), [`urn_resolver.cpp`](urn_resolver.cpp),
   [`shard_router.cpp`](shard_router.cpp), and
   [`remote_executor.cpp`](remote_executor.cpp).
2. **Federated predicate query:** an explicitly constructed
   [`QueryFederation`](../query/query_federation.cpp) analyzes query text with
   regex; when pushdown is enabled and no join or aggregation takes priority,
   it optionally asks an injected sharding manager, otherwise asks
   `URNResolver::getShardForKey(collection, key)` or the range variant.
   The resolver ignores collection, hashes raw `_key` using ring FNV-1a/mix64,
   and range routing hashes only the endpoints; it is not the UUID placement
   algorithm and a lexical interval is not a hash interval. Selected IDs go to
   `executeOnShards`, which skips unknown/unhealthy IDs. Local query execution
   returns an empty success; remote execution posts `{"query": query}` to
   `/api/v1/query`, whose exact registration is not established in the
   inspected HTTP server. `QueryFederation` sorts shard results by ID, skips
   failures, appends arrays or entire JSON objects, then uses a stable JSON
   comparator rather than the requested ORDER BY expression before global
   offset/limit. Its separate aggregation routine retains the first successful
   shard value without combining subsequent partials. Neither a correct
   global query result nor a storage-backed local execution follows from this.
3. **Gateway collection scatter:** enabled sharding routes a GET containing
   `/collections/` to a JSON request body containing `query`; `scatterGather`
   sends the unchanged query to each *healthy* topology entry. Its same local
   placeholder and conditional HTTP remote path return `ShardResult`s. The
   gateway appends successful `data` values to `{"results":[...]}`, logs
   failures, and returns HTTP 200 without partial/error information. In
   contrast, `ShardRouter::executeQuery` concatenates rows and includes
   per-shard errors and counts, while its generated `mergeVersion` is derived
   from observed JSON numbers and a process-local clock/counter, not a
   cluster snapshot or placement epoch. Neither path deduplicates results.

Ring and topology are separately synchronized, with no placement epoch carried
or checked by the selected request consumer. Health filtering is not proof of
complete ownership, and a topology refresh alone does not fence an old owner.
The existing typed DIS-03 descriptor/snapshot is not wired into these read
paths. `RemoteExecutor` selects the topology endpoint, optionally wraps a
signed body, and uses `MTLSClient`; the inspected client notes that it does
not bind the peer certificate to the expected shard ID. Network exceptions
can retry POST as well as GET without a read request identity or receiver-side
deduplication contract. The router's non-context overloads do not propagate
tenant authorization, cancellation or a deadline to these calls.

Fanout batches use `max_concurrent_shards`, but zero is not rejected in the
router loop. Waits are sequential per future; timeout does not cancel its
`std::async` task and future destruction can wait for completion. Query
federation applies its configured JSON size check during merge, after remote
responses have already materialized, and copies/sorts results. These are
source-based resource risks, not measured performance claims. Required
identity/ownership, complete-result and bounded-execution work is tracked in
[routing/read hardening](ROADMAP.md#routing-and-read-result-hardening);
cutover and 2PC remain separate.

### Shard repair worker and inventory boundary

When RAID is enabled, `main_server.cpp` constructs a `ShardRepairEngine`,
injects a document-list provider that scans the local `RocksDBWrapper`, and
starts its scan/repair threads. The provider scans all keys and filters each
key through the consistent-hash ring for the requested shard, so one shard
inventory is O(total database keys) and materializes matching IDs in a
`vector<string>`. Repeating this for each shard can multiply scan work and
retained key memory; no production benchmark evidence was found.

The callback returns an empty list when its weak database/ring references
cannot be locked, and catches scan exceptions while returning whatever keys
were collected. The `vector<string>` contract does not distinguish an
authoritative empty inventory from unavailable or partial enumeration. This
can make absence/error look like a complete shard inventory; the architecture
does not claim that repair will detect or resolve such a failure correctly.

`ShardRepairEngine` worker lambdas capture `this`. Its `stop()` clears the run
state, wakes the scan and repair waits, then directly joins both workers.
`main_server.cpp` now stops HTTP intake and joins the repair worker before
releasing the server, transaction manager or RocksDB. This removes the prior
bounded-return/detached-worker and host owner-ordering claims. A callback
already in progress is not cancellable, however, so `stop()` can block
indefinitely; the API does not yet expose a distinct timeout/failure outcome.
The [repair backlog](ROADMAP.md#repair-worker-lifetime-and-inventory) tracks
that remaining stop contract alongside inventory completeness and scan-cost
evidence; the [server roadmap](../server/ROADMAP.md#process-worker-and-storage-shutdown)
owns process-level teardown evidence. No runtime race or production-scale
latency is claimed from source inspection.

## Komponenten

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Topology and routing | [`ShardRouter`](../../include/sharding/shard_router.h), [`ShardTopology`](../../include/sharding/shard_topology.h), [`AdaptiveShardRouter`](../../include/sharding/adaptive_shard_router.h) | Select routing strategy and address requests against configured shard topology. |
| Coordination | [`DistributedCoordinator`](../../include/sharding/distributed_coordinator.h), [`ConsensusFactory`](../../include/sharding/consensus_factory.h), [`QuorumManager`](../../include/sharding/quorum_manager.h) | Coordinate tasks and choose among the available consensus implementations. |
| Cross-shard transactions | [`CrossShardTransactionCoordinator`](../../include/sharding/cross_shard_transaction.h), [`TwoPhaseCommitCoordinator`](../../include/sharding/two_phase_commit_coordinator.h) | Preserve both public APIs; CrossShard retains its lifecycle, SSI and multi-protocol facade while delegating 2PC participant calls, durable decisions and replay to the canonical coordinator. |
| Tensor fragment transport and storage | [`ShardRPCClient`](../../include/sharding/shard_rpc_client.h), [`ShardRPCServer`](../../include/sharding/shard_rpc_server.h), [`ShardArtifactFragmentStore`](../../include/sharding/shard_artifact_fragment_store.h), [`FetchTensorFragment`](../../proto/sharding/shard_rpc.proto) | Stream bounded immutable fragment bytes over authenticated gRPC/mTLS; the host starts the server explicitly and reads principal-scoped fragments from a versioned RocksDB keyspace, while the optional distributed-tensor adapter verifies manifest SHA-256. |
| Durability and operations | [`WALManager`](../../include/sharding/wal_manager.h), [`WALApplier`](../../include/sharding/wal_applier.h), [`AutoRebalancer`](../../include/sharding/auto_rebalancer.h), [`DataMigrator`](../../include/sharding/data_migrator.h) | Record/apply shard WAL state and manage rebalance/migration work. |

The source contains multiple consensus adapters (including Raft, Paxos, and Gossip); this architecture does not treat one adapter as the only supported implementation.

The entity HTTP write-concern path uses `sharding::WALShipper` and
`ReplicationCoordinator`, not `replication::ReplicationManager`. The shipper
tracks `last_confirmed_lsn`, while `recordAcknowledgment` increments a pending
counter for each nonempty replica ID; it does not itself deduplicate IDs or
verify membership. In the inspected `src/` implementation there is no call
to that method from the shipper. A disabled or missing shipper is treated as
local success by the coordinator. These are implementation boundaries, not
proof that a requested multi-replica concern has been met. The required wiring,
identity and durability work is tracked in [ROADMAP.md](ROADMAP.md).

## Schnittstellen

`ShardRouter` addresses shard requests. `CrossShardTransactionCoordinator` and
`TwoPhaseCommitCoordinator` retain separate public lifecycles; CrossShard is a facade over the
canonical 2PC execution and recovery path rather than a second 2PC decision authority.

Both public APIs are retained. `TwoPhaseCommitCoordinator::commit()` is the standalone 2PC
entry point. CrossShard's separate prepare/commit/abort lifecycle delegates participant dispatch,
durable decision recording, and phase-two replay to the canonical coordinator while retaining
transaction validation and non-2PC protocols. A prepare failure selects ABORT. The durable
decision must precede phase two; a phase-two acknowledgement failure leaves an in-doubt state and
never changes the selected decision. When canonical WAL persistence is enabled, BEGIN records
include endpoint mappings so startup can restore transport and re-drive the selected phase-two
decision. Unresolved legacy CrossShard 2PC WAL/snapshot records fail startup; the old recovery
path does not replay them as a second authority.

CrossShard `TransactionWAL` and snapshots remain responsible for its non-2PC protocols. This
adapter does not establish a general cross-coordinator WAL format or close the separate DIS-06
recovery boundary. `DistributedTransactionCoordinator`, declared in
`distributed_transaction.h`, is a third 2PC-capable public surface with its own transaction,
endpoint, and recovery paths; it is not part of this contract. No direct production instantiations
of the named pair were found in `src/` or `include/` during the DIS-05 source review.
The shared-contract sub-scope does not close the canonical DIS-05 audit item:
coordinator selection, caller migration, and end-to-end validation remain open
in [`audit/ROADMAP.md`](../../audit/ROADMAP.md).

For DIS-06, the canonical WAL is mandatory for 2PC writes. BEGIN is synced before
PREPARE, immutable COMMIT/ABORT before phase two, and completion only after all
acknowledgements. Phase-two failure retains the decision. Recovery resolves
persisted participant identities through trusted endpoint configuration and
retries the same decision. Missing endpoints, failed delivery or unresolved
older CrossShard-only 2PC records block readiness. Coordinator, participant and
replication WAL formats and snapshots are not interchangeable; no format
migration is included. Prepared participants retain locks across local timeouts
and restart, awaiting only the coordinator decision; an unreachable coordinator
does not cause a timeout-based local ABORT. Full DIS-06 crash/transport/release
acceptance remains open. CrossShard constructs an internal canonical coordinator;
no broader external-caller migration or API removal is claimed.

### Bounded caller-owned shared-WAL pilot

`WALManagerSharedOwner` is the sole owner of one shared directory's
`WALStorage`; participant, metadata and coordinator consumers do not open
additional physical files. Shared mode is opt-in and only accepts the closed
codec/domain matrix for `PARTICIPANT_2PC`, `METADATA` and `COORDINATOR_2PC`.
The owner is constructed from the complete stream/codec
registration set, strictly replays and validates every physical record, then
allows consumers to project only their registered stream from the recovered
cache. Physical sequence 1 is a single, bounded, checksummed manifest that
persists the complete stream/codec/shard binding even when a stream has no
records, preventing later empty-stream reuse. The manifest is
explicitly flushed before owner publication independently of append fsync
policy.
Every data envelope repeats that shard identity and is checked at append and
recovery before `TwoPhaseCommitParticipant` state is mutated. Global physical
sequence values are the cursor authority, so interleaved
streams naturally have gaps. The owner assigns that sequence and serializes the
participant payload under the same mutex as physical append, so the embedded
LSN is authoritative. Live cache limits are checked before I/O with the same
record/byte bounds used by recovery. Append serialization and fail-closed
state live in the owner, while each participant keeps its existing domain/state
validation.

`TwoPhaseCommitCoordinator::Config` can opt into a registered
`themis.2pc-coordinator/v1` stream; the manifest shard binding must match the
coordinator ID, and a shared owner cannot be combined with a dedicated WAL
directory. Coordinator decision state is validated before append and during
strict full-owner replay, so immutable decisions and timestamp constraints are
preserved while physical records from other streams are interleaved. This is
dependency injection by the caller, not production replica startup wiring.
`CrossShardTransactionConfig` now forwards its explicit owner and stream to
that canonical coordinator and suppresses the derived dedicated coordinator
directory in shared mode. When `enable_persistence` is true, the same owner
also needs `shared_transaction_wal_stream_id` for a separate
`themis.transaction/v1` stream; the facade uses that stream without creating
`data_dir/wal` and keeps snapshots at `data_dir/snapshots`. Global physical
sequence gaps are valid across the two streams and are not used as evidence of
lost transaction history. Snapshot anchors use the transaction stream's current
physical tail without merging or replaying canonical 2PC records. `TransactionWAL`
read failures propagate instead of being converted to empty recovery history.
The existing coordinator recovery adapter and participant/metadata facades remain
separate consumers with their own protocol contracts. This facade wiring remains
caller opt-in, not production replica startup integration.
`composeCrossShardWAL()` adds a narrow provider bundle for caller startup code:
it validates and strictly opens the two-stream owner, but deliberately does not
construct Raft, fencing, consensus, RPC, or HTTP components and does not claim
quorum or DB apply. The caller remains responsible for provider lifetime and
startup readiness; `/dtxn` migration remains a separate API decision.
Its existing-manager overload obtains a decision store from
`RaftShardManager::createTwoPhaseCommitDecisionStore()` and retains the caller's
manager/snapshot lifetime. It neither initializes nor starts Raft.
Windows Release evidence from 2026-12-06 is limited to the passing
`TwoPhaseCommitFocusedTests` CTest (35.92 s): the coordinator cases used real
files for strict close/reopen, proved isolated opposite decisions for the same
transaction ID, and rejected duplicate consumers plus contradictory or
wrong-identity records before physical append.

An incomplete identity, unknown stream, codec mismatch, old unmarked
WAL-record payload, callback/application recovery failure, uncertain
append/flush, or post-append cache-publication failure blocks publication or
further append. Consumer recovery failure poisons the whole owner; another
stream may not acknowledge around the invalid consumer. Shared retention,
checkpointing and truncation are not exposed. No dual-write, compatibility
reader or automatic migration exists. This does not merge the coordinator,
Raft, replication, RocksDB or database-apply durability boundaries, and it
does not turn a local append acknowledgement into quorum or DB-apply evidence.

## Datenfluss

1. A query/request is classified and routed using the current topology and routing policy.
2. Remote execution and shard-local operations return results/status to the routing/coordinator path.
3. Cross-shard transactions coordinate participant work; the CrossShard 2PC lifecycle delegates prepare, decision, and phase two to `TwoPhaseCommitCoordinator`. Its canonical WAL records participant endpoints for restart replay; CrossShard WAL/snapshots remain for other protocols.
4. Rebalance, migration, and repair components act on topology/health information and report operation state to their callers.
5. Tensor fragment reads authenticate the remote peer, resolve its explicit storage principal, and stream opaque artifact bytes from `ShardArtifactFragmentStore`. The canonical key is `(principal_id, shard_id, artifact_id)` in a dedicated versioned RocksDB namespace; it is not derived from tensor-field keys. The optional distributed-tensor adapter checks the response against the manifest digest.

## Tensor fragment storage and startup

`src/main_server.cpp` starts the fragment listener only when
`sharding.tensor_fragment_rpc.enabled` is true. Enabling it requires an
explicit local `sharding.shard_id` (or non-empty `SHARD_ID`), a listener
address, server certificate/key, client CA, and explicit X.509 identity to
storage-principal bindings. The listener always requires verified mTLS and
fails server startup rather than falling back to an insecure endpoint. It is
stopped before the shared RocksDB instance is closed.

The fragment store atomically writes versioned metadata and payload keys,
rejects conflicting replacement bytes, allows identical replay, checks the
stored size before fetching payload bytes, and verifies SHA-256 on read.
Producers must choose a principal bound to the tenant authorization policy and
persist each `(principal_id, shard_id, artifact_id)` payload before advertising
that placement in a manifest. This does not automatically publish from
`ManifestStore`, map to `TensorNetworkStorageEngine` fields, replicate manifests,
or project opaque bytes into graph summaries. The source regression is
registered but has not been built or run.

Evidence includes [`shard_router.cpp`](shard_router.cpp), [`cross_shard_transaction.cpp`](cross_shard_transaction.cpp), [`wal_manager.cpp`](wal_manager.cpp), and [`auto_rebalancer.cpp`](auto_rebalancer.cpp).

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant C as Coordinator
    participant S as Shards
    C->>S: PREPARE
    S-->>C: Votes
    C->>C: Persist selected COMMIT or ABORT
    C->>S: Apply selected decision
    S-->>C: Acknowledgements
```

Kurzinterpretation: Phase two follows only after the configured decision record
succeeds; missing acknowledgements leave that decision unresolved.

## Fehlerpfade und Resilienz

- Invalid or empty topology and unavailable target shards prevent normal routing; remote execution errors are distinct from local planning errors.
- Quorum/consensus outcomes can prevent a coordination decision. An in-doubt transaction is a separate recovery state, not a confirmed commit.
- WAL persistence/replay errors affect shard state recovery; migration/rebalance conflicts can leave an operation incomplete and require the operation-specific recovery path.
- Timeouts, circuit breakers, and health monitors are component-specific; no universal automatic failover behavior is assumed.

## Accepted target: dynamically formed authenticated Raft groups (implementation open)

**Status:** The identity/genesis/storage-ownership architecture was accepted by
`@makr-code` on 2026-12-12. Phase A/I1's pure ownership-record contract and
optional fail-closed `RaftShardManager` binding are now implemented. A bounded
I2 increment adds the local six-root RAII OS fence and an injected external
authority proof contract, but
architectural acceptance is not recovery, server-wiring, or production
approval. Cross-process local contention is covered; durable cross-host
authority implementation/evidence and all later production gates remain open.
“No permanent groups” means no fixed, operator-maintained group
roster, not ephemeral consensus identity. A group may be created,
reconfigured, or dissolved dynamically. While active, each group must retain a
stable `raft_group_id`, durable configuration epoch, and quorum-committed
membership state. That identity/configuration must outlive every log entry,
snapshot, and unresolved transaction that refers to it.

Keep four identities distinct:

| Identity | Proposed meaning |
|---|---|
| `data_shard_id` | Logical data/placement partition |
| `raft_group_id` | Stable identity of one consensus log and its committed configuration |
| `node_id` | Authenticated process/member identity, bound to its mTLS certificate identity |
| `raid_group_id` | Redundancy/placement group, independent of consensus membership |

The Phase A/I1 record in
[`raft_storage_ownership.h`](../../include/sharding/raft_storage_ownership.h)
gives these four names distinct C++ types and also binds the database
generation, local storage instance, complete six-role root set, trust-policy
identity/version, and exactly one authorized-genesis or committed-configuration
epoch. Its strict canonical encoding is a pure operation. It must not be
described as authenticated provisioning, a filesystem lease, anti-rollback
proof, or a production readiness check. When configured, manager startup
validates the record and binds the local group, node, durable journal and
supported DB state-machine group/database generation before Raft construction
or genesis-permission consumption. It does not infer voter membership or an
epoch mapping from I1 authority fields. I2 now requires a concrete injected
`IRaftStorageOwnershipAuthority` proof whenever the resolver is configured,
and acquires all six root locks with stable local storage identity before
consumer resolution or Raft construction. Windows rejects reparse points and
non-fixed/unsupported volumes; POSIX rejects symlink paths and unsupported or
network filesystems. The proof is exact and time-bounded. These local locks
fence cooperating local processes only; they do not prove remote volume
exclusivity or stale-host fencing. The deployment-owned external authority,
lease/renewal protocol, cross-host evidence, recovery and server composition
remain required.

Do not silently reinterpret existing `SHARD_ID`, `RAID_GROUP`, or
`RAID_MEMBER_INDEX` as any of these new durable mappings. The hyperscaler
compose example assigns those three variables per container/group but does
not define a Raft-group mapping. The Kubernetes CRD exposes `shards`,
`replicationFactor`, and gossip discovery separately, without a DB-ownership
mapping.

### Discovery, trust, and admission boundary

Bootstrap seed hints, rendezvous, gossip, and optional DHT may find candidate
endpoints only. Their results are not authoritative for membership, data
ownership, quorum, or request routing. Bootstrap trust needs an explicit root,
such as an admin-controlled CA/signing key and seed hints; a DHT result is
never trusted as permissionless identity bootstrapping. A candidate sends an
authenticated registration/admission request to the currently elected group
leader. mTLS identity policy validates the process identity, but the leader's
response alone does not admit a voter: the existing group quorum must commit
the membership change.

The proposed admission sequence is: verify a signed, versioned, unexpired
candidate descriptor and its certificate identity; admit as a non-voting
learner; transfer and verify a snapshot plus log catch-up; then use joint
consensus to commit the new configuration before the learner can vote. Removal
and revocation likewise require a committed membership transition and
appropriate fencing. A timeout, unavailable seed, gossip omission, or DHT
expiry cannot change quorum or remove a member.

Tor and BitTorrent are protocol-boundary inspirations, not protocols ThemisDB
is adopting. The [Tor Directory Protocol](https://spec.torproject.org/dir-spec/index.html)
uses trusted directory authorities and signed network-status/consensus
documents; it is an example of authenticated directory/descriptor handling,
not “fully decentralized” trust. [BitTorrent BEP 5](https://bittorrent.org/beps/bep_0005.html)
uses its DHT to find peer contact information and an IP-bound announce token;
that is discovery/routing inspiration only, not node authentication or Raft
membership. The [Raft paper](https://raft.github.io/raft.pdf) informs the
consensus and membership-transition boundary, not a claim that the proposed
end-to-end system is implemented. Do not route quorum traffic over an
anonymous/onion path by default: consensus needs bounded latency and
authenticated members. Any optional onion/relay transport is a separate,
later transport proposal requiring measured latency and failure behavior.

### Storage, recovery, and transaction invariants

#### Shared-nothing storage invariant

The proposed cluster is shared-nothing across server processes: every active
`(raft_group_id, node_id)` replica owns a distinct local DB/index instance in
its own non-overlapping data root. Raft peers must not open the same database,
shared writable filesystem, network block volume, or remote database as their
authoritative state. Each replica applies committed commands and verified
snapshots to its own storage; a returning member catches up before serving.
Even when one process hosts multiple groups, each group has its own local
database generation and index manager. MIRROR means independently stored
full copies coordinated by consensus, not shared storage.

Persist and validate the group ID, configuration epoch, and database
generation. Never bind a global DB resolver across groups. Server/storage
composition owns DB lifetimes and injects explicit handles; sharding consumes
those dependencies and does not take ownership of the storage engine or the
separate replication module's replica lifecycle.
Gate readiness until identity, committed configuration, coordinated DB/Raft/2PC
restore, and committed-prefix replay agree. Route CRUD and index writes through
the Raft state machine; a direct write bypass is not an acceptable release path.

Current source is not at that target: `src/main_server.cpp` opens one global
RocksDB and index managers per server process and does not wire the Raft DB
resolver; the Entity API writes through its global `SecondaryIndexManager`
before the current RAID branch, and entity/index keys have no shard prefix.
The Compose example assigns distinct named data volumes per container, but
does not establish the per-group DB ownership or Raft wiring contract.
`RaftShardManager::initializeShard(group_id, replica_ids)`
uses a logical group and replica IDs supplied by its caller and seeds the
initial `cluster_members` from that list. `RaftConsensusAdapter` rejects
add/remove requests without mutation: its former local-only configuration
updates were unsafe and no shared durable committed-config application path for
followers was identified. `RaftState::setClusterMembers()` also throws instead
of directly replacing voters. `RaftState` validates initial voter-list shape
before journal opening, but does not check it against durable membership. These
guards do not protect all lower-level APIs or repair previously written entries.
Dynamic membership is incomplete and must not be described as production-safe.

Every distributed transaction must pin participant group/configuration
epochs and keep unresolved `PREPARED`/`IN_DOUBT` work recoverable through
reconfiguration. A quorum-backed durable decision must precede phase two.
The DB state machine's `themisdb.2pc.decision.v1` entry is a DB no-op that
advances its watermark; that does not apply the separate
`RaftTwoPhaseCommitDecisionStore` projection. Coordinated snapshot/replay and
both recovery views must be validated together.

The first E2E release slice is full-copy **MIRROR** only. Parity/striping stays
fail-closed until deterministic parity commands and recovery semantics are
specified and separately tested. Keep `enable_raft_consensus` fail-closed
until every implementation and acceptance gate in the module roadmap passes.

## DIS-03: Routing- und Snapshot-Grundlagen

**Status: Implementierung der Grundlagen freigegeben und begonnen; Produktions-
Export und Ownership-Cutover bleiben gesperrt.** `RoutingKeyDescriptor`,
`RingOwnershipSnapshot` und der MVCC-Snapshotreader sind implementiert und
fokussiert getestet. Bestehende Routingverfahren und Platzierung bleiben
unverändert. Die APIs verknüpfen jedoch keine durable Assignment-Autorität mit
dem laufenden Routing und stellen weder Range-Quieszenz noch einen
autoritativen Fencing-Cutover bereit. Sie erweitern deshalb nicht die
Produktionsfreigabe der bestehenden [Transfer-APIs](API.md#shard-transfer-dis-03).

### Typisierte Routing-Identität ohne impliziten Hashwechsel

`RoutingKeyDescriptor` trägt Schlüsseltyp, exakte Schlüsselbytes,
Algorithmus-ID und nichtnull Topologie-Epoche. `resolveRoutingToken()` und
`ownsKeyInSnapshot()` verweigern unbekannte oder unpassende Kombinationen.
Die Descriptor-Epoche muss der explizit aufgenommenen Ring-Snapshot-Epoche
entsprechen. Persistente Placement-Konfiguration, Assignment-Autorisierung
und bestehende Routingpfade sind nicht daran angebunden; kein automatischer
Wechsel bei fehlender Bibliothek, unbekannter Version oder Schlüsseltyp.

| Schlüsseltyp | Bestehende Abbildung | Implementierter expliziter Tokenvertrag |
|---|---|---|
| Partition-Key | `ConsistentHashRing::getNode()` / `hashKey()`: FNV-1a und 64-Bit-Mix über die gelieferten Bytes | `partition-key/fnv1a-mix64-v1`; keine neue Namespace-Präfixierung, Unicode-Normalisierung oder andere Byteänderung |
| URN-UUID | `getShardForURN()` delegiert an `URN::hash()`: UUID-String, xxHash64 mit Seed 0 wenn verfügbar | `urn-uuid/xxh64-seed0-v1` wird nur mit xxHash-Unterstützung auf den bestehenden UUID-Stringbytes aufgelöst, nicht auf die gesamte URN oder binär dekodierte UUID |
| URN-UUID ohne xxHash | bestehende Produktionsroute nutzt `std::hash<std::string>` | `resolveRoutingToken()` lehnt den portablen Vertrag ab; bestehende Route bleibt unverändert, aber kein Transfer-Token wird erzeugt |

Quelle: [`consistent_hash.cpp`](consistent_hash.cpp) und [`urn.cpp`](urn.cpp).
`URNResolver::getShardForKey()` ignoriert derzeit das Collection-Argument;
der Entwurf fügt es nicht heimlich zum Hashinput hinzu. Er vereinheitlicht den
Vertrag, nicht ungeprüft die bestehenden Tokenwerte. Eine Änderung des
Algorithmus oder der Schlüsselbytes braucht Inventarisierung der Bestände,
Vergleich alter/neuer Placement-Ergebnisse, explizite Umzugsentscheidung und
einen getrennten, gefenceten Rollout. Vor Cutover ist ein Abbruch möglich;
nach Cutover gilt die persistierte Authority-Entscheidung, kein automatischer
Rollback auf die alte Abbildung.

#### Exakte Ownership statt Min/Max-Hülle

`RingOwnershipSnapshot` bindet die tatsächlich eingefügten Ringtokens und ihre
Besitzer an eine Aufrufer-Epoche und einen SHA-256-Ring-Fingerprint. Für
Ringtoken `t` mit Vorgänger `p` besitzt der bei `t`
eingetragene Shard das Segment **(p, t]** im Uhrzeigersinn; dies folgt aus
`getShardForHash()` mit `lower_bound`. Ein Token am Endpunkt gehört zum
Endpunktbesitzer, nicht zum nächsten Segment.

- Segmente eines Shards werden einzeln exportiert, niemals als Hülle aus
  `getShardRange()`; virtuelle Knoten können durch fremde Segmente getrennt sein.
- Wrap-around wird in zwei lineare Intervalle zerlegt. Für eine normalisierte
  halb-offene Darstellung wird `2^64` als eigener oberer Endmarker modelliert,
  nicht als überlaufender `uint64_t`. Das letzte Token bleibt darstellbar.
- Ein Ringtoken bedeutet Vollringbesitz; ein leerer Ring bedeutet keine
  autorisierte Ownership. Gleiche Grenzen bedeuten nicht implizit Vollring.
  Kollisionen richten sich nach den tatsächlich eingefügten Tokens, nicht
  nach einer nachträglich neu berechneten VNode-Liste.
- `ownsKeyInSnapshot()` löst typisierte Schlüssel erneut auf und prüft
  Tokenbesitz samt Epochengleichheit. Dies ist eine lokale Geometrieprüfung,
  keine durable Autorisierung und sperrt nicht selbst Admission, Resume oder
  Finalisierung.

Die heutige Transfer-Manifest-Range ist auf aufsteigende `uint64_t`-Grenzen
beschränkt. Mehrsegment-, Vollring- und oberste Token-Abbildung erfordern einen
explizit versionierten Manifestvertrag; das aktuelle Format wird nicht
stillschweigend umgedeutet.

#### Storage-eigener atomarer Snapshot

`MVCCStore::SnapshotReader` hält über `RocksDBWrapper::SnapshotHandle` genau
einen echten RocksDB-Snapshot, dessen **eigene** Sequenznummer und einen
MVCC-HLC-Grenzwert. Schlüsselermittlung und Versionsauswahl nutzen denselben
Snapshot; ein separater neuester DB-Sequenzwert oder unabhängige
`getAtTimestamp()`-Reads ersetzen diese Sicht nicht. Der Reader ist
prozesslokal und baut keinen durable Export für Source-Restart-Resume.

Für die erste Freigabe zuerst alle Schreibpfade der Range wirksam sperren,
bereits laufende Transaktionen bis Commit/Abort drainen und den Fence bis zur
Ownership-Entscheidung halten. Erst danach werden Snapshot und Watermarks
aufgenommen. HLC allein beweist keine Commit-Sichtbarkeit:
`putInTxn()` vergibt Zeitstempel vor Commit. Ein vor dem Watermark
zeitgestempelter, erst nach Snapshotaufnahme committeter Datensatz darf
deshalb nicht nachträglich in den Export gelangen.

Die Assignment bindet Operation-ID und Migration-ID, beide Shards, Rollen,
Epoch und den Manifest-Fingerprint dauerhaft. X.509-Identität wird auf einen
Cluster-Principal abgebildet; nur dessen zugewiesene Rolle darf PREPARE,
Stream, Resume oder Abort ausführen. Cutover benötigt eine eigene Berechtigung.
Nach Source-Restart muss der Fence wiederhergestellt und die Assignment
revalidiert werden, bevor normale Range-Schreibzugriffe zugelassen werden;
eine Prozesssperre allein ist keine crashfeste Quieszenz.

Die implementierte Storage-Schnittstelle selektiert pro logischem Schlüssel
die bei der Snapshot-Sequenz committete neueste Version mit HLC kleiner/gleich
dem Grenzwert. Sie liefert explizite `Put`/`Delete`-Datensätze, prüft
Iteratorstatus und Storage-I/O, unterstützt Cancellation und begrenzt Anzahl
und Bytes. Die bestehende MVCC-Repräsentation kann ein leeres PUT nicht von
einem Tombstone unterscheiden; leere Werte werden daher als `Delete`
exportiert. Callback-/I/O-Fehler sind keine leere Range.

Der Snapshotreader materialisiert keinen kanonischen Transfer-Export und
schreibt weder Manifest noch Resume-Checkpoint durable. Nach Verlust des
Handles ist daher eine neue Migration-Sicht nötig; es gibt keine
Source-Restart-Resume-Garantie. Die Storage- und Routingbausteine sind noch
nicht mit dem gRPC-Transferadapter, einem dauerhaften Assignment oder einem
Fencing-/Quieszenzmechanismus verbunden.

<a id="sh-transfer-cutover-path-2026-12-01"></a>
#### Tatsächlicher Transfer-/Cutover-Pfad (Quellprüfung 2026-12-01)

1. **Planung und Status:** [`AutoRebalancer`](../../include/sharding/auto_rebalancer.h)
   verlangt einen synchronen `MigrationExecutor`, erzeugt den
   `MigrationRequest`, führt über [`RebalanceOperation`](rebalance_operation.cpp)
   nur die formale Nichtleer-Admission aus und markiert `COMPLETED` ausschließlich
   bei `OWNERSHIP_COMMITTED`; alle anderen Executor-Ergebnisse einschließlich
   `TRANSFER_VERIFIED`, Exceptions und verlorener Antworten werden `FAILED`.
   Laufzeitfortschritt des Transfers wird dabei nicht in `RebalanceProgress`
   eingespeist. Die parametrisierten Lifecycle-Tests decken diese Statusabbildung
   ab ([`test_adaptive_shard_rebalancer.cpp`](../../tests/test_adaptive_shard_rebalancer.cpp)).
2. **Quelle und Transport:** [`makeShardTransferExecutor()`](../../include/sharding/shard_transfer_executor.h)
   verlangt einen externen, vertrauenswürdigen Exportadapter. Er prüft den
   Manifest-Rahmen gegen den freigegebenen Move, ruft
   [`ShardRPCClient::transferShard()`](shard_rpc_client.cpp) auf und kann
   höchstens `TRANSFER_VERIFIED` liefern. `materializeShardRangeSnapshot()`
   materialisiert einen unveränderlichen Export bis 64 MiB, öffnet und pinnt aber
   keinen RocksDB-Snapshot und besitzt kein Source-Restart-Resume. Im Baum wird
   dieser Executor nur in
   [`test_shard_transfer_grpc.cpp`](../../tests/sharding/test_shard_transfer_grpc.cpp)
   komponiert; ein Produktionsadapter für Scanner, Assignment, `ShardRPCClient`
   und AutoRebalancer ist in `src/`/`include/` nicht verdrahtet.
3. **Zielstaging:** Der gRPC-Server verlangt für Transfer-RPCs einen
   [`ShardTransferStore`](shard_transfer_store.cpp), verifizierte mTLS sowie
   explizite X.509-zu-Quelle-Bindungen. PREPARE, geordnete Chunks, Resume und
   SHA-256-Verifikation werden synchron in einer dedizierten RocksDB persistiert
   und nach Prozessneustart wieder aufgenommen; das Store-Prädikat bindet jede
   Operation an die aktuell zugewiesene Identität. Verification kann
   `readVerified()` freigeben, publiziert aber weder sichtbare Daten noch
   Topologie. Der Linux-Prozesstest belegt Staging-Resume, identisches Replay,
   Principal-/Epoch-Ablehnung und Reopen; das ist Testquellen- beziehungsweise
   bei Ausführung Staging-Evidenz, kein Cutover-Beleg
   ([`test_shard_transfer_grpc.cpp`](../../tests/sharding/test_shard_transfer_grpc.cpp)).
4. **Writer-Fencing und Authority:** Der vorhandene
   [`EpochFencingManager`](epoch_fencing.cpp) sperrt tokengeprüfte
   2PC-Write-Callbacks pro Prozess und vor Epochwechseln. Er ist in diesem
   Transferpfad weder als Range-Quieszenz noch als clusterweite
   Ownership-Authority verbunden. `ShardTopology::addShard()` ist ein einzelner
   mutexgeschützter Map-Upsert, keine durable oder atomare Zwei-Schard-Entscheidung.
5. **Legacy-`liveMigrate`:** [`DataMigrator::liveMigrate()`](data_migrator.cpp)
   kopiert über HTTP, wartet optional auf `WALShipper`-Lag und mutiert anschließend
   Source- und Target-Eintrag mit zwei separaten `addShard()`-Aufrufen. Fehlende
   Topologieeinträge werden trotzdem als Erfolg zurückgegeben; es gibt weder
   Writer-Drain/Fence noch durable Authority-Transaktion, Lost-ACK-Reconciliation
   oder Restart-Recovery dieses Cutovers. Im analysierten Produktivbaum existiert
   kein Aufrufer dieser Methode; sie ist nicht der Executor von `AutoRebalancer`.
6. **Server-/Admin-Pfad:** `main_server.cpp` startet `ShardRPCServer` für
   Tensor-Fragmente und konfiguriert dabei weder `transfer_store` noch
   Transfer-Identitäten, Snapshotexport oder AutoRebalancer.
   [`AdminOperations`](admin_operations.cpp) wird ebenfalls nicht vom
   produktiven HTTP-Server geroutet. Sein `/admin/rebalance`-Handler erzeugt
   lediglich eine prozesslokale ID und zeitbasierte Scheinprogression; er ruft
   weder `AutoRebalancer` noch Planung, Executor, Transfer oder Cutover auf und
   kann deshalb keinen echten Rebalance-Status behaupten.

Damit existiert ein implementierter und durch fokussierte Testquellen
beschriebener **Staging-Vertrag**, aber kein verdrahteter
End-to-End-Ownership-Cutover und kein in diesem Audit ausgeführter Nachweis.
Der gRPC-„verified“-Status,
`AutoRebalancer::TRANSFER_VERIFIED` und die Legacy-Topologiemutation dürfen
nicht als kommittierte neue Ownership interpretiert werden.

#### Explizite Löschsemantik und isolierter Import

Ein vorgeschlagenes `LogicalSnapshotRecord` trägt einen expliziten Typ
`PUT` oder `DELETE`, Schlüsselbytes und Versionsmetadaten; ein leeres PUT
bleibt von DELETE unterscheidbar. Die heutige MVCC-Repräsentation verwendet
leere Werte als Tombstones. Der Adapter darf daraus keine nachträglich
erfundenen leeren Live-Werte rekonstruieren; Storage-Maintainer müssen
Bestandssemantik und gegebenenfalls Formatmigration festlegen.

Kanonische Reihenfolge ist byteweise nach logischem Schlüssel, ohne doppelte
Schlüssel, mit versionierter längenbasierter Kodierung einschließlich Typ und
Watermarks. Tombstones werden im abgeschlossenen logischen Snapshot bewahrt;
Import erfolgt in ein leeres, migrationseigenes Staging-Namespace, nicht als
Merge in bestehende sichtbare Daten. Sekundärindizes und weitere abgeleitete
Strukturen benötigen einen ausdrücklich abgenommenen Rebuild-/Importvertrag.
Der heutige Key/Value-Materializer kodiert keinen Record-Typ und darf nicht
als Implementierung dieses neuen Formats ausgegeben werden.

#### Freigabereihenfolge und Human-Abnahme

1. **Routing-Kompatibilität:** Schlüsseltyp/Algorithmus/Bytes pro Placement
   inventarisieren; feste Tokenvektoren und plattformübergreifende Ergebnisse
   abnehmen. Kein Hash-/Placementwechsel ohne genehmigten Datenumzug.
2. **Ownership:** für jeden Grenztoken Gleichheit zur tatsächlichen Ringroute,
   VNode-Lücken, Token 0/Maximum, Wrap-around, Vollring und leeren Ring beweisen.
3. **Snapshot:** reale Storage-Tests für atomare Enumeration, konkurrierende
   Commits, GC, Tombstones, Restart und fehlerhaftes/abgebrochenes I/O.
4. **Transport:** Zwei-Prozess-mTLS mit nichtleerer Range, persistierten
   Zielrecords nach Restart, Resume, identischem/konfligierendem Replay,
   falscher Identität/Epoche, Checksumfehler und durablem Abort.
5. **Cutover:** gesondertes HA-Gate für wirksame Quieszenz, dauerhaft atomare
   Authority-Entscheidung, Publikation nur nach dieser Entscheidung und
   Reconciliation nach verlorener Bestätigung. Ein Transport-PASS ist kein
   HA-PASS; alle Pre-Cutover-Fehler lassen die Quelle autoritativ.

Abnahme ausstehend: Sharding-Maintainer (typisierte Placement-Identität,
Segmente, Manifestversion), Storage-Maintainer (Snapshot, Tombstones,
durabler Export, abgeleitete Strukturen) und Cluster/Operations-Maintainer
(Assignments, Quieszenz, Authority und Restart-Recovery). Diese Rollen sind
Review-Zuständigkeiten, keine behaupteten Unterschriften.

## Nicht-Ziele

- Owning record persistence, RocksDB internals, or general backup/PITR.
- Owning replication-manager membership and WAL-to-replica delivery.
- Query-language parsing or client transport protocol handling.
- Assuming every configured consensus backend, cloud adapter, or optional hardware path is enabled.

## Verweise

| Boundary | Evidence and link |
|---|---|
| Query federation | `query_federation.cpp` requires a `sharding::ShardRouter`; see [query architecture](../query/ARCHITECTURE.md). |
| Storage WAL | `wal_manager.cpp` includes `storage/wal_storage.h`; see [storage architecture](../storage/ARCHITECTURE.md). |
| Replication separation | Replication and sharding have separate public contracts; see [replication architecture](../replication/ARCHITECTURE.md). |

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`sharding_api_contract.h`](../../include/sharding/sharding_api_contract.h) · [`shard_router.h`](../../include/sharding/shard_router.h) · [`cross_shard_transaction.h`](../../include/sharding/cross_shard_transaction.h)
- Proposed protocol references: [Raft paper](https://raft.github.io/raft.pdf) · [Tor Directory Protocol](https://spec.torproject.org/dir-spec/index.html) · [BitTorrent BEP 5](https://bittorrent.org/beps/bep_0005.html)
