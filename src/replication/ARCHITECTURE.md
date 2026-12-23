---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-19"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/replication/replication_manager.h"
  - "../../include/replication/raft_v2.h"
  - "../../include/replication/logical_replication.h"
  - "../../include/replication/replication_slot.h"
  - "../../include/replication/async_wal_shipper.h"
  - "../../include/replication/conflict_resolution.h"
  - "replication_manager.cpp"
  - "logical_replication.cpp"
  - "async_wal_shipper.cpp"
  - "../main_server.cpp"
  - "../sharding/entity_wal_outbox.cpp"
  - "../sharding/mtls_client.cpp"
  - "../sharding/wal_applier.cpp"
  - "../sharding/wal_manager.cpp"
  - "../sharding/wal_shipper.cpp"
  - "../server/wal_api_handler.cpp"
  - "../server/wal_grpc_service.cpp"
  - "../../tests/wal/test_entity_wal_outbox.cpp"
  - "../../tests/wal/test_wal_http_transport.cpp"
  - "../../tests/wal/test_wal_manager.cpp"
  - "../../tests/wal/test_wal_replica_apply.cpp"
Related_Issue: "#7373"
Related_Milestone: "DOC-WEEKLY-2026-W44"
---

Exact model backend not verifiable from final document text alone.

# Replication Module Architecture

## Kontext

`src/replication/` owns replica coordination and promotion paths, logical replication slots/streams, asynchronous WAL shipping, conflict-resolution helpers, and replication status/lag reporting. It consumes storage log data and exposes replication events to its subscribers. Shard placement belongs to sharding; the underlying storage engine and network transport implementation are not owned here.

## Provider / consumer boundary

**Current:** [`ReplicationManager`](../../include/replication/replication_manager.h)
provides replication and listener surfaces; it consumes
[`WALStorage`](../../include/storage/wal_storage.h). The async shipper invokes
a configured handler rather than owning its transport. Local WAL durability,
remote delivery and follower acknowledgements are separate contracts; the
stream transport and shutdown ownership must be established by the host.
Replica registration is metadata-only: duplicate identities and endpoint
replacement are rejected, and writes fail while any replica is registered
because no manager-owned receiver acknowledgement exists. Remote promotion,
failover, demotion and cascading source handoff fail closed rather than
mutating source authority.
[`tests/replication`](../../tests/replication/) contains test sources, not
proof of a current pass.

**Target:** Do not advertise a transport-facing replicated write until its
actual coordinator, remote ACK and recovery evidence are established; see
[ROADMAP.md](ROADMAP.md) and the
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Komponenten

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Manager and consensus | [`ReplicationManager`](../../include/replication/replication_manager.h), [`RaftV2`](../../include/replication/raft_v2.h) | Replication configuration, member/leader state, and Raft-v2 cluster configuration paths. |
| Logical stream and slots | [`LogicalReplicationManager`](../../include/replication/logical_replication.h), [`ReplicationSlotManager`](../../include/replication/replication_slot.h), [`ReplicationEventStream`](../../include/replication/event_stream.h) | Filterable logical changes, subscriber/slot lifecycle, and stream events. |
| WAL shipping | [`AsyncWalShipper`](../../include/replication/async_wal_shipper.h) | Bounded asynchronous segment queue, worker dispatch, lag accounting, and configured callbacks. |
| Conflict and status | [`ConflictResolution`](../../include/replication/conflict_resolution.h), [`LagAlertManager`](../../include/replication/lag_alert_manager.h), [`Observability`](../../include/replication/observability.h) | Conflict resolver choices, lag alerts, and replication health snapshots. |

`observability.h` declares `ReplicationObserver`; the table's `Observability` label is
the component, not a public class name. `kafka_change_stream.h` and
`multi_master_replication.h` have no same-named `.cpp` in this module directory. This
inventory does not establish whether their behavior is implemented elsewhere or wired
into the current runtime.

## Schnittstellen

- `ReplicationManager` and `RaftV2` manage the local replication and consensus state.
- `LogicalReplicationManager`, `ReplicationSlotManager`, and
  `ReplicationEventStream` expose logical change consumption and subscriber state.
- `AsyncWalShipper` accepts WAL segments and dispatches them through a configured
  handler; it does not own the transport implementation.
- Conflict-resolution and observability interfaces expose caller-invoked resolution,
  lag alerts, and health snapshots.

These interfaces are separate from shard placement and the underlying storage
recovery contract.

## Datenfluss

1. Replication configuration and membership are managed through the manager/consensus surfaces.
2. `ReplicationManager::replicate()` durably appends its WAL entry before exposing it
   to replication readers or returning a local acknowledgement.
3. Logical subscribers consume changes through slots/streams; the async shipper queues WAL segments and dispatches them through its configured handler.
4. Conflict resolver APIs can resolve competing writes when invoked by their caller; lag and health components expose state through separate APIs.

`ReplicationManager` no longer exposes a success-shaped synthetic stream.
Canonical data delivery is owned by `WALShipper` and exact receiver
acknowledgements are consumed by `ReplicationCoordinator`; non-ASYNC modes
fail until that real path is available.

This manager's durable `WALStorage` log is separate from the RocksDB transaction
WAL and from `sharding::WALShipper`/`ReplicationCoordinator` used by the
entity server path. A successful local transaction, local replication-WAL
append, shipper position, and verified follower persistence are different
events; none implies the others without an explicitly wired contract. See
the [transaction](../transaction/ARCHITECTURE.md) and
[sharding](../sharding/ARCHITECTURE.md) boundaries.

The manager includes `storage/wal_storage.h`; see [`replication_manager.cpp`](replication_manager.cpp), [`logical_replication.cpp`](logical_replication.cpp), and [`async_wal_shipper.cpp`](async_wal_shipper.cpp).

## Source trace: write, delivery and progress contracts (2026-12-19)

This is a scoped static review of the current, potentially dirty worktree, not
runtime evidence. The incremental developer wiki snapshot predates verification
against that worktree. Replication sources are listed in
[`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt#L2654) and
[`ModularBuild.cmake`](../../cmake/ModularBuild.cmake#L1102); listing a source
does not prove an active configuration or runtime connection.

1. **Entity PUT/DELETE → sharding WAL → HTTP apply (bounded implemented
   profile).** With the HTTP server built and configured,
   [`main_server.cpp`](../main_server.cpp#L2023) creates a sharding WAL manager
   and applier; a shipper requires `shipper_enabled` and nonempty replicas,
   and its mTLS client requires certificate configuration. The server injects
   these collaborators into the
   [entity handler](../server/http_server.cpp#L1406). For a PUT, the
   [handler](../server/entity_api_handler.cpp#L460) parses `table:pk` and a
   JSON blob, optionally encrypts fields, then calls the transaction-owned
   entity/index/OCC staging path. The transaction overload of
   [`SecondaryIndexManager`](../index/secondary_index.cpp) writes the
   relational and configured secondary-index state into the same RocksDB
   transaction. The primary RocksDB commit's physical durability depends on
   the configured RocksDB policy; `ONE` additionally confirms the relay's
   external-WAL publication.
   With the production relay active, including a host with no remote coordinator,
   the handler stages a versioned
   `entity-v1` pending outbox record in that same RocksDB transaction before
   commit. Batch operations use consecutive transaction-owned operation IDs in
   request order. After commit, the process-local
   `EntityWALOutboxRelay` appends the stable-ID records to the separate
   sharding WAL in order, explicitly confirms `flushDurable()`, and atomically
   moves each RocksDB key from pending to published. A crash after append but
   before that state transition is reconciled by WALManager's stable-ID
   recovery index, which returns the original LSN. At relay startup, a
   published RocksDB record is verified against the recovered WAL transaction
   ID, semantic fingerprint and exact LSN; absent or mismatched WAL state
   fails startup. The handler waits only at the final tail. PUT carries the
   collection, primary key and post-encryption
   entity JSON; DELETE carries only `representation`, `collection` and
   `primary_key`. The exact outbox identity also binds operation type and
   canonical OCC version to the staged entity mutation. Invalid-only batches
   do not stage or append. `ONE` waits for the synchronous local durable
   publish and skips only the remote-ACK wait.
   A missing relay, append/flush/state-transition failure or unmet stronger
   concern returns 503 without rolling back the committed primary result.
   Production startup drains pending records before HTTP serving. Fresh replica
   registrations remain unhealthy until a positive mTLS health response. When
   shipping is configured, readiness failure, unhealthy persisted state or a
   failed shipper start terminates startup.
   Readiness is conjunctive: the mTLS client must report a successfully
   initialized SSL context and complete credential paths; the protected
   capabilities request must succeed; and its body must name the exact replica,
   expected source ID and positive configured source epoch while advertising
   `entity-v1`. Production `replication.authorization_header` is required and
   is sent on both capabilities and apply HTTP requests.
   The conditional RAID
   path between these steps is separate and uses the post-encryption entity;
   it is not evidence that the WAL path uses the same payload.

   The [sharding WAL](../sharding/wal_manager.cpp#L186) stores binary entry
   payloads in `WALStorage` under `wal_entry`; the binary fields are type,
   timestamp, segment/offset, length-prefixed transaction ID and JSON data.
   Neither this payload nor the inspected wire envelope includes a schema
   version or leader term. Its returned `segment/offset`
   LSN is derived from the storage sequence (`1/sequence`), not the
   replication manager's term/sequence. `sync_on_write` controls append fsync;
   the entity relay additionally checks `flushDurable()` before publishing
   RocksDB state. Dedicated append admission now checks both
   `max_recovery_records` and the exact post-serialization
   `max_recovery_bytes` total before any storage I/O or tail/flush-state change.
   A capacity rejection therefore leaves the previous complete WAL state
   reopenable rather than requiring ambiguous recovery. The
   [shipper](../sharding/wal_shipper.cpp#L216) reads the in-memory range,
   sends JSON fields `lsn`, `type`, `timestamp`, `transaction_id`, `data`,
   `primary_id`, `source_epoch` and the configured `replica_id` to
   `/api/v1/wal/apply`; the
   [routes](../server/http_server.cpp) require admin access, and the production
   sender supplies the configured `Authorization` header. The same protected
   header is required for `/api/v1/wal/capabilities` readiness.
   The sender accepts only mTLS-backed responses that echo the configured
   follower and source identity, a nonzero source epoch, outcome `applied`, and
   an applied LSN at or beyond the batch boundary. The coordinator rejects
   duplicate, unknown, stale-epoch and non-applied evidence. Zstd and LZ4 are
   decoded according to the request's codec metadata. Multi-process transport
   identity and restart testing remain required before RPL-01 is closed.
   Wire compatibility/authentication and actual network connectivity are not
   established merely by these calls. In particular, the sender can select
   LZ4 or Zstd only when the matching codec is compiled into both peers. The
   wire stores compressed bytes as a JSON byte array, not `json::binary`; an
   unavailable codec fails closed before transmission or decoding.

   The HTTP and gRPC receivers require a non-empty string `primary_id` and call the
   source-aware [`WALApplier::applyBatch`](../sharding/wal_applier.cpp); a
   changed identity is rejected by one applier instance. The production
   callback now writes directly to RocksDB and does not append incoming entries
   to a follower `WALManager`. It commits the received key and `value.dump()`
   in one synchronous-WAL RocksDB transaction together with:
   (a) a versioned marker bound to the exact source, LSN, entry type and JSON
   data, using a safely hex-encoded source component, and (b) a versioned
   singleton receiver cursor containing that source and LSN
   ([bootstrap callback](../main_server.cpp#L2450)). Exact source/type/data
   redelivery is accepted without repeating the user mutation; conflicting
   identity/data and any second source are rejected. A
   failed marker/cursor/data transaction returns apply failure, so RocksDB
   recovery cannot expose one of these writes without the others. For an
   `entity-v1` entry, the receiver calls the existing
   `SecondaryIndexManager` with that same RocksDB transaction: PUT-like entries
   use `put`, while an identity-only DELETE uses `erase`, so the canonical
   relational entity row, OCC marker, configured secondary indexes, replica
   marker, cursor and local CDC outbox record commit together. Exact replay is
   classified before the mutation, so it does not stage a duplicate CDC record.
   A unique-index, CDC-outbox or deletion mutation failure rolls the whole
   transaction back. This proves the bounded entity+configured-secondary-index+
   CDC profile, not graph/vector/geo equivalence. RocksDB data, indexes,
   CDC outbox, marker and cursor are the receiver's
   sole authority, with RocksDB's own WAL enabled for physical durability.
   The process-local `WALManager` remains available for endpoint construction
   and leader-side shipping, but incoming receiver replay into or from the
   former `wal_replica` journal is unsupported. This deliberately removes the
   orphan-replay risk of committing two independent durability domains.
   Incoming operations targeting the reserved current or obsolete marker
   namespaces are rejected before any receiver mutation. Old
   `replica_applied/<lsn>` records are not migrated: their presence, like
   corrupt, incomplete, unknown, multi-source, cursor/marker mismatch or scan
   failure, blocks server startup. With valid state, startup installs the
   recovered source epoch and cursor into the applier before the HTTP server
   starts; absent state is exactly an unbound `0/0`. This receiver hardening
   binds local source membership but does not establish replicated membership,
   graph/vector/geo equivalence or a full network/process E2E topology.
   No receiver-local WAL LSN is assigned; the persisted receiver cursor retains
   the incoming source LSN.
   The sender refuses to ship from an incomplete bounded serving cache and
   marks the replica unhealthy without advancing its confirmation. Dedicated
   canonical WALs now re-read an evicted requested suffix directly from the
   checksummed physical WAL under record/byte bounds; incomplete, corrupt or
   discontinuous ranges still halt. An empty,
   non-evicted WAL is a valid empty state. Shared mode compares the manager's
   cached logical stream against one owner-locked sequence set and tail, so
   physical gaps from other streams do not imply local loss while a missing
   same-stream record fails closed. Health and recovery checks precede the
   empty-window result. Historical cache eviction no longer blocks a provable
   dedicated-WAL suffix. Shared WALs, absent retained physical history,
   zero-bound caches
   and unverified continuity still block. This does not authorize segment
   deletion or substitute for a snapshot/cursor installation protocol.
   The sender now persists the exact confirmed cursor and positive committed
   source epoch per
   `   `(primary_id, source_epoch, replica_id)` in a versioned `shipping_state` JSON file below
   the WAL directory. Registration recovers and identity-checks that record;
   malformed, mismatched-epoch, mismatched-identity or source-ahead state remains explicitly unhealthy
   and halted. An exact batch ACK is atomically persisted before the in-memory
   cursor or shipped-success statistics move; state version 3 includes the
   committed positive source epoch. A persistence failure leaves the
   previous cursor so retry redelivers the receiver-idempotent batch. This
   sender-side recovery does not by itself establish a complete production
   topology, retention-based recovery, or a multi-replica quorum.
   A successful HTTP body reports `last_applied_lsn`, but the shipper uses
   the body only after transport success. It requires a JSON object with
   `success: true`, `entries_applied` equal to the exact batch size and
   `last_applied_lsn` equal to the batch tail. Invalid, partial or missing
   acknowledgements leave the in-memory cursor and shipped-entry statistics
   unchanged. It does not call
   [`recordAcknowledgment`](../sharding/replication_coordinator.cpp#L163).
   The sender passes the WAL request JSON object, not a doubled-serialized
   JSON string, directly to `MTLSClient::post`;
   compression-configured payloads above the 1 KiB threshold use a JSON byte
   array plus the original decoded size. The HTTP receiver requires an exact
   raw-or-compressed representation, supports Zstd and LZ4, bounds decoded
   bytes, verifies the declared size, and rejects malformed or ambiguous
   payloads before `WALApplier`.
   No production call to that method was found in the scoped `src` search.
   Partial-batch failure is not acknowledged: if the receiver applies a prefix
   and rejects a later entry, HTTP returns 500 without an apply-success body.
   Redelivering the complete batch validates the persisted exact markers for
   the prefix and applies only the missing suffix; the receiver ACK names the
   original batch size and tail.

   The outbox relay's `publishThrough()` advances across successive
   `max_scan_records`/`max_scan_bytes` bounded scans until it reaches the
   requested operation; these are per-scan materialization bounds, not a
   cumulative 10,000-record failure threshold. When a replication coordinator
   is present, HTTP PUT and executable batch candidates use the exact
   transport-sized `entity-v1` entries to preflight the configured logical
   entry and byte limits before the primary transaction commits. A failure in
   relay publication or acknowledgement after that commit returns an
   indeterminate locally-committed response with retry marked unsafe.

   The gRPC host registers `WalGrpcService` only when both the receiver
   identity and `authorization_header` are non-empty. The service compares the
   request metadata authorization exactly, requires the exact configured
   `replica_id`, and then dispatches to source-aware apply. A gRPC-enabled build
   with missing protection therefore has no WAL gRPC registration fallback.

   On 2026-12-14, the Windows Debug focused test
   `WalHttpTransportTest.WalShipperAutomaticallyRetriesPartialBatchOverLocalMutualTls`
   passed a real loopback mTLS path using the production `WALShipper` and
   `MTLSClient`, a Boost.Asio TLS server that requires a peer certificate, the
   production HTTP receiver/applier and RocksDB. The first request applied the
   prefix and returned 500 when the second entry failed once; the shipping loop
   automatically sent the identical batch again, received the exact 200 ACK and
   persisted one sender confirmation at the batch tail. The test verified both
   peer certificates, exactly two requests, complete data/marker/cursor state,
   matching durable and in-memory sender cursors, one confirmed batch, and no
   duplicate user mutation. This is local single-process mTLS integration
   evidence, not multi-process, topology, crash-recovery, graph/vector/geo,
   retention-recovery or quorum evidence. The HTTP response is not an
   acknowledgement until the exact body is validated and the sender cursor is
   durably published; the coordinator counts only registered replica IDs once.
   Repeated calls for the same nonempty replica
   ID, and only while a matching LSN is pending. A disabled/missing shipper
   in the coordinator no longer returns local-only success for stronger
   concerns; the entity handler preflights replication/WAL/outbox availability
   before mutation. A timeout or later publication error
   occurs after the primary batch and does not roll it back: outcome on retry
   is indeterminate, not an abort. `ONE` is a local durable external-WAL
   publication outcome; stronger concerns additionally require the configured
   healthy-replica capacity and exact ACK.

   In canonical mode the storage boundary rejects ordinary direct RocksDB
   put/delete and write-batch commits. Graph, vector and geo direct mutation
   paths are blocked independently and have no supported WAL protocol.
   This entity profile is not a unified production WAL for 2PC, Raft, Paxos,
   metadata, snapshots or dynamic membership; those domains remain separate
   and open.

2. **Replication manager → stream → optional logical listener (not proven
   production ingress).** No production construction or `replicate()` call
   was found in the scoped `src` search; tests/declarations are not bootstrap
   evidence. An initialized leader's
   [`replicate`](replication_manager.cpp#L1505) nevertheless appends before
   its mode check: the manager's WAL serializes big-endian sequence, term,
   millisecond timestamp and length-prefixed operation, collection, document
   ID, data and SHA-256 checksum; `WALStorage` receives the bytes under
   `replication_entry` ([serializer](replication_manager.cpp#L262),
   [append](replication_manager.cpp#L578)). The checksum covers the
   concatenated operation/collection/document/data, not term or timestamp.
   Append/required flush failure latches the WAL unavailable until reopen;
   ASYNC success is local-only, while SYNC/SEMI_SYNC wait for stream ACKs and
   reject zero or insufficient streams. The
   [manager](replication_manager.cpp) no longer owns a synthetic follower
   stream. Data shipping and exact acknowledgements belong to the canonical
   sharding path; without it, non-ASYNC modes fail closed. Failure after append
   does not undo the record, and listeners are only notified after the mode
   condition succeeds.

   A caller may register a `LogicalReplicationManager` listener; this is
   direct composition, not an automatic server subscription. The manager now
   publishes the exact WAL-assigned record, including durable sequence, term,
   payload and checksum, instead of the caller's original identity. Local
   publication is serialized so concurrent appends cannot invert listener
   notification order. Listener callbacks use an owned `shared_ptr` snapshot:
   registration/removal is race-safe, additions affect future snapshots, and
   removal cannot revoke a callback already owned by the current snapshot.
   The [logical consumer](logical_replication.cpp) rejects a sequence-zero
   listener record instead of sampling the moving WAL tail and copies the
   assigned term into `LogicalChange`.
   Slot creation snapshots the current tail;
   [`readChanges`](logical_replication.cpp#L353) destructively drains an
   in-memory buffer, and [`advanceSlot`](logical_replication.cpp#L293)
   persists a caller-supplied monotonic position separately. These are not a
   transactional consumer ACK or evidence of replay after process failure.

3. **Async segment helper is a separate callback contract.** The
   [`AsyncWalShipper`](async_wal_shipper.cpp#L99) starts its worker with a
   missing default handler. A dequeue without a configured transport handler
   is counted as dropped, not shipped.
   Queue admission is bounded and returns false when full; dispatch removes a
   segment before invoking the handler, increments shipped counters only for a
   true result, and has no built-in retry or durable queue
   ([worker](async_wal_shipper.cpp#L345),
   [dispatch](async_wal_shipper.cpp#L439)). Enqueue/dispatch and its lag
   histogram are not follower persistence or ACK. Stop joins the worker and
   does not itself bound a blocked external callback.

**Recovery and resource boundary.** Manager startup replays ordered physical
WAL records and checks decoded sequence/checksum, including a separate durable
`raft_term` WAL; corrupt/timeout failures prevent initialization, while a
reported truncated tail is accepted
([recovery](replication_manager.cpp#L784)). This is WAL reconstruction, not
application to a follower. Both manager and sharding read APIs serve bounded
in-memory tails: manager retains 10,000 entries, sharding defaults to 10,000
([manager](replication_manager.cpp#L177),
[sharding](../sharding/wal_manager.cpp#L238)). A lagging stream can receive
the first retained entry without an explicit missing-range indication; disk
presence alone does not make old records available through those APIs.
Manager compaction uses stream ACKs, not logical slot positions
([source](replication_manager.cpp#L2076)). `WALShipper` persists its exact
confirmed sender cursor per `(primary_id, replica_id)` and recovers it while
registering the replica; a previously unseen pair starts at `0/0`. The
HTTP receiver path is different: it accepts the source-aware first `1/1`
position from an unbound `0/0`, then atomically persists an exact source
identity, marker, data mutation and receiver cursor in RocksDB. Startup
restores or rejects that singleton state before serving traffic, and exact
partial-batch redelivery is accepted by the source-aware handler.
`WALShippingStateStore` binds `primary_id`, `replica_id` and endpoint. Shared
WAL network shipping is rejected because its physical LSN gaps and logical
stream identity are not represented by the HTTP envelope. The snapshot helper
is unsupported and sends zero bytes because no receiver route binds a recovery
image to a source epoch, cursor and apply transaction. The generic
`WALApplier::applyBatch(entries)` path retains its existing in-memory contract;
The gRPC `ApplyWalBatchRequest` carries the same required `primary_id`,
positive source epoch and exact destination replica identity and reaches the
source-aware handler, but entity/index equivalence and full
transport/topology guarantees do not follow from that ingress contract.
These claims do not extend to every replication manager path
([applier](../sharding/wal_applier.cpp#L520),
[recovery](../sharding/wal_applier.cpp#L340)).
Loss/duplication across restart and retention are risks to verify, not
measured outcomes. Range materialization and serialization, serial peer I/O
under the replica mutex, and callback retries under the applier mutex are
source-based latency/memory risks; no performance measurement is claimed.
The minimal contract repairs and fault matrices are tracked as RPL-01–04 in
the [roadmap](ROADMAP.md#rocksdb-to-replica-integration-boundary-source-review-2026-11-30).

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    actor Client
    participant Manager as ReplicationManager
    participant WAL as Durable WAL
    participant Followers as Replica streams
    participant Listeners as Replication listeners

    Client->>Manager: replicate(entry)
    Manager->>WAL: appendDurably(entry)
    alt WAL append or durability failure
        WAL-->>Manager: error
        Manager-->>Client: false
    else local WAL durable
        WAL-->>Manager: sequence number
        alt ASYNC mode
            Note over Manager,Followers: no follower acknowledgement is awaited
            Manager->>Listeners: notify after local durability
            Manager-->>Client: true
        else mode requires follower acknowledgements
            Manager->>Followers: wait for sequence acknowledgement
            alt acknowledgement condition met
                Followers-->>Manager: acknowledgement
                Manager->>Listeners: notify after acknowledgement condition
                Manager-->>Client: true
            else timeout or insufficient acknowledgements
                Followers-->>Manager: timeout
                Manager-->>Client: false
            end
        end
    end
```

**Kurzinterpretation:** Local durability is required before replication readers and
listeners observe an entry. Modes requiring follower acknowledgements return success
only after their configured acknowledgement condition; the current stream has no
network transport to provide those acknowledgements.

## Fehlerpfade und Resilienz

- Replica heartbeat/election/ack timeouts and quorum requirements affect promotion or synchronous write acknowledgement according to configuration.
- A local durable WAL append is distinct from follower delivery. Compression and a successful local serialization are not follower acknowledgements.
- Replication startup uses the canonical `WALStorage` recovery result, validates the serialized entry checksum and sequence, and remains unready on corruption, timeout, or I/O failure; a truncated physical tail is reported distinctly after repair.
- A full async shipping queue returns `false` from `enqueueSegment()`; callers must handle this backpressure result and the shipper statistics.
- A slot can retain a stored progress position, but the reviewed manager
  compaction loop does not consult logical slot positions; retention protection
  and restart replay must not be inferred from that position.
- Ship-handler, schema-event, or conflict-resolver errors are separate component concerns. Exact propagation/retry semantics are not uniform; consult each public interface and implementation.

**TODO:** Verify whether the module-local test CMake file is included by the active top-level
configure path, and identify any out-of-module implementation/wiring for the two
header-only declarations noted above.

## Nicht-Ziele

- Owning the canonical durable-record framing, RocksDB lifecycle, or physical storage recovery; replication validates its application-level WAL payload and sequence on top of `WALStorage`.
- Choosing shard partitions, coordinating cross-shard transactions, or implementing client-facing admin endpoints.
- Guaranteeing a single consistency level independent of the configured mode, acknowledgement policy, and available peers.

## Verweise

| Boundary | Evidence and link |
|---|---|
| Storage WAL | `replication_manager.cpp` includes `storage/wal_storage.h`; see [storage architecture](../storage/ARCHITECTURE.md). |
| CDC/schema | `schema_cdc` is a replication-owned bridge; its public contract is [`schema_cdc.h`](../../include/replication/schema_cdc.h). |
| Shard ownership | Partitioning and routing are outside this module; see [sharding architecture](../sharding/ARCHITECTURE.md) for the separate owner. |

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`replication_api_contract.h`](../../include/replication/replication_api_contract.h) · [`replication_manager.h`](../../include/replication/replication_manager.h) · [`async_wal_shipper.h`](../../include/replication/async_wal_shipper.h)
