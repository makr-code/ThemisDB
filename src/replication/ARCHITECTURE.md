---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-15"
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

`ReplicationStream` does not currently have a network transport. It must not advance
the follower acknowledgement sequence based on local compression or serialization;
SYNC and SEMI_SYNC therefore fail to acknowledge until a transport returns a real
follower acknowledgement.

This manager's durable `WALStorage` log is separate from the RocksDB transaction
WAL and from `sharding::WALShipper`/`ReplicationCoordinator` used by the
entity server path. A successful local transaction, local replication-WAL
append, shipper position, and verified follower persistence are different
events; none implies the others without an explicitly wired contract. See
the [transaction](../transaction/ARCHITECTURE.md) and
[sharding](../sharding/ARCHITECTURE.md) boundaries.

The manager includes `storage/wal_storage.h`; see [`replication_manager.cpp`](replication_manager.cpp), [`logical_replication.cpp`](logical_replication.cpp), and [`async_wal_shipper.cpp`](async_wal_shipper.cpp).

## Source trace: write, delivery and progress contracts (2026-11-30)

This is a scoped static review of the current, potentially dirty worktree, not
runtime evidence. The incremental developer wiki snapshot predates verification
against that worktree. Replication sources are listed in
[`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt#L2654) and
[`ModularBuild.cmake`](../../cmake/ModularBuild.cmake#L1102); listing a source
does not prove an active configuration or runtime connection.

1. **Entity PUT → sharding WAL → HTTP apply (conditional, incomplete
   outcome connection).** With the HTTP server built and configured,
   [`main_server.cpp`](../main_server.cpp#L2023) creates a sharding WAL manager
   and applier; a shipper requires `shipper_enabled` and nonempty replicas,
   and its mTLS client requires certificate configuration. The server injects
   these collaborators into the
   [entity handler](../server/http_server.cpp#L1406). For a PUT, the
   [handler](../server/entity_api_handler.cpp#L460) parses `table:pk` and a
   JSON blob, optionally encrypts fields, then calls
   [`SecondaryIndexManager::put`](../index/secondary_index.cpp#L1800), which
   commits an entity/index batch under `rel:table:pk`, generated by
   [`KeySchema`](../storage/key_schema.cpp#L23). This is a local commit;
   stable-storage sync depends on the underlying RocksDB options.
   Only with a coordinator, enabled feature and requested concern other than
   ONE does the handler subsequently append an INSERT with
   `{key: "table:pk", value: original_blob_string}` to the *separate* sharding
   WAL, then wait up to the configured concern timeout
   ([source](../server/entity_api_handler.cpp#L800)). The conditional RAID
   path between these steps is separate and uses the post-encryption entity;
   it is not evidence that the WAL path uses the same payload.

   The [sharding WAL](../sharding/wal_manager.cpp#L186) stores binary entry
   payloads in `WALStorage` under `wal_entry`; the binary fields are type,
   timestamp, segment/offset, length-prefixed transaction ID and JSON data.
   Neither this payload nor the inspected wire envelope includes a schema
   version or leader term. Its returned `segment/offset`
   LSN is derived from the storage sequence (`1/sequence`), not the
   replication manager's term/sequence. `sync_on_write` controls fsync; the
   entity path does not explicitly call `flushDurable()`. The
   [shipper](../sharding/wal_shipper.cpp#L216) reads the in-memory range,
   sends JSON fields `lsn`, `type`, `timestamp`, `transaction_id`, `data`,
   `primary_id`, `source_epoch` and the configured `replica_id` to
   `/api/v1/wal/apply`; the
   [route](../server/http_server.cpp#L7410) requires admin access and the
   [receiver](../server/wal_api_handler.cpp#L54) may also require WAL secrets.
   The sender accepts only mTLS-backed responses that echo the configured
   follower and source identity, a nonzero source epoch, outcome `applied`, and
   an applied LSN at or beyond the batch boundary. The coordinator rejects
   duplicate, unknown, stale-epoch and non-applied evidence. Zstd and LZ4 are
   decoded according to the request's codec metadata. Multi-process transport
   identity and restart testing remain required before RPL-01 is closed.

   The receiver calls [`WALApplier::applyBatch`](../sharding/wal_applier.cpp#L42):
   its callback appends to the follower's own WAL, then writes the received
   key and `value.dump()` directly to RocksDB and writes a
   `replica_applied/<source-LSN>` marker
   ([bootstrap callback](../main_server.cpp#L2033)). It does not call the
   primary entity/index path. The source `table:pk`, JSON-dumped original
   string, and relational entity/index encoding therefore do not establish
   equivalent follower entity reads or encrypted state. The callback also
   attempts the marker even after data write failure, so a retry may treat
   that LSN as applied; the data/marker writes are not one atomic batch.
   The marker contains only the incoming LSN, not `primary_id`, so equal
   positions from different sources are not distinguished. Its local
   appended LSN is newly assigned, not the incoming source LSN.
   A successful HTTP body reports `last_applied_lsn`, but the shipper uses
   only `response.success` and advances its in-memory `last_confirmed_lsn` to
   the batch tail; it does not inspect that body or call
   [`recordAcknowledgment`](../sharding/replication_coordinator.cpp#L163).
   No production call to that method was found in the scoped `src` search.
   Thus an HTTP response is not currently connected to the entity's concern
   waiter. The waiter also counts repeated calls for the same nonempty replica
   ID, and only while a matching LSN is pending. A disabled/missing shipper
   in the coordinator returns local-only success; when the entity handler has
   no coordinator it skips its concern gate entirely. A timeout or later error
   occurs after the primary batch and does not roll it back: outcome on retry
   is indeterminate, not an abort.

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
   [stream](replication_manager.cpp#L1323) retries with backoff but `sendBatch`
   returns false: there is no follower apply/ACK on that path. Failure after
   append does not undo the record, and listeners are only notified after the
   mode condition succeeds.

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
   default handler that counts a segment and returns success without sending.
   Queue admission is bounded and returns false when full; dispatch removes a
   segment before invoking the handler, ignores its boolean result, and has no
   built-in retry or durable queue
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
([source](replication_manager.cpp#L2076)). Shipper progress starts at `0/0`
when replicas are added and is not shown persisted in the reviewed path;
strict applier progress is in memory and rejects duplicate/stale LSNs, including
partial-batch redelivery ([applier](../sharding/wal_applier.cpp#L42)).
More specifically, the fresh default strict applier starts at `0/0`, expects
`0/1` or a next-segment offset of zero, but the normal first stored sharding
record is `1/1`; without an explicit initial-position handoff, this source
combination rejects that first record before the callback. Bootstrap does not
show such a handoff ([config](../../include/sharding/wal_applier.h#L45),
[sequence mapping](../sharding/wal_manager.cpp#L386)).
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
