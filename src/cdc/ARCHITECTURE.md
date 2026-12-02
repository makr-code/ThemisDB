---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "module-behavior"
Canonical source references: "include/cdc/changefeed.h; include/cdc/consumer_group.h; include/cdc/outbox.h; include/cdc/cdc_delivery_contract.h; src/cdc/changefeed.cpp; src/cdc/consumer_group.cpp; src/cdc/outbox.cpp"
Related milestone: "DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# CDC module architecture

The CDC module records change events in a RocksDB-backed feed and provides
separate interfaces for subscriptions, replay, consumer-group delivery,
transport adapters, buffering, and administration. The source does not establish
a universal storage commit hook or a deployment-specific server topology; host
applications decide when to record events and how to expose administrative or
transport operations.

## Provider / consumer boundary

**Current:** [`Changefeed`](../../include/cdc/changefeed.h) provides event
recording, reading and subscriptions to consumers including server handlers
and CDC group/transport components, while consuming a RocksDB database and
optional column family. Host callers initiate capture; the feed is not a
universal transaction hook. Callback copies may outlive unsubscribe, so the
subscriber must synchronize teardown; sequencing and partial replay limits
are detailed below. [`tests/cdc`](../../tests/cdc/) contains focused test
sources, not proof of a current pass.

**Target:** Keep capture, replay and delivery as distinct contracts and require
the [CDC roadmap](ROADMAP.md) and
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md)
before exposing stronger transaction or delivery guarantees.

## Data flow and state

1. A host calls `themis::Changefeed::recordEvent`. The feed assigns a sequence,
   supplies a timestamp when needed, serializes the event, persists it in
   RocksDB, and notifies registered push subscribers. `listEvents` reads events
   using sequence bounds and optional filters. See
   [`changefeed.h`](../../include/cdc/changefeed.h) and
   [`changefeed.cpp`](./changefeed.cpp).
2. Replay controllers and consumer groups read from the feed. A
   `ConsumerGroupManager` persists group configuration and committed offsets in
   RocksDB; its per-consumer in-flight delivery records are process-local and
   are not restored after restart. See
   [`consumer_group.h`](../../include/cdc/consumer_group.h) and
   [`consumer_group.cpp`](./consumer_group.cpp).
3. Transport adapters publish or poll feed events independently of capture.
   Kafka support is guarded by `THEMIS_ENABLE_KAFKA`; `WsTransport` is guarded
   by `THEMIS_ENABLE_WEBSOCKET`. Their presence in the public headers does not
   prove that a particular build enables the backend.
4. `OutboxWriter` writes an outbox record through the caller-provided RocksDB
   transaction. `OutboxRelay` later forwards pending records to the changefeed
   and updates their state in separate operations. The relay therefore does not
   make the feed append and outbox state update one atomic operation. See
   [`outbox.h`](../../include/cdc/outbox.h) and [`outbox.cpp`](./outbox.cpp).

## Source-to-consumer boundary and target

The HTTP entity PUT/DELETE path commits the primary/index change first and
then calls `recordEvent` best-effort; an event-record error is logged and the
request can still succeed. The batch path emits events after commit for every
validated operation, including operations whose index staging returned an
error. These handlers read before images through `RocksDBWrapper::get()`,
which collapses a confirmed missing key and a backend read failure to
`nullopt`; the batch reads occur outside the `WriteBatch`. Consumers therefore
cannot treat an absent snapshot as proof of absence at mutation time. This is
not an atomic commit-to-CDC contract. The target is to define one supported
capture boundary per ingress, with status-aware and mutation-consistent
before-image semantics, a durable event intent tied to the actual committed
operation set, and an explicit failure/retry contract; the existing outbox API
is a candidate, not proof of runtime wiring.

On the inspected HTTP PUT path, event value and after-snapshot are the original
request blob even if configured field encryption succeeds on the primary
entity. `recordEvent` serializes and persists those event fields, then notifies
subscribers; separate feed storage encryption or access controls depend on
deployment. The [server roadmap](../server/ROADMAP.md) tracks a protected-field
contract across capture, logical WAL, consumers and existing retained copies.

`recordEvent` assigns/persists a counter separately from the event write.
Concurrent calls can therefore publish a higher sequence while a lower one
is still in progress; failure can consume a sequence. `listEvents` uses an
exclusive cursor, logs and skips malformed records, and does not check the
iterator status before returning. A caller that advances past a later event
cannot assume it saw every earlier event. These behaviors do not substantiate
the gap-free, monotonic resume guarantee declared by
[`cdc_delivery_contract.h`](../../include/cdc/cdc_delivery_contract.h).
They also do not establish a safe high watermark or failure-free replay.

Consumer-group acknowledgements update one persisted group offset even though
events are partition-filtered per consumer. They do not prove that earlier
events belonging to other partitions were acknowledged. Outbox relay
deduplication scans retained feed events for an outbox sequence before
publishing; the feed append and outbox status update remain separate, and
status-update failures are logged. This mechanism does not establish
concurrent-relay uniqueness or deduplication after feed retention.

`ChangefeedBuffer` is an optional in-memory producer for the feed; the tenant
manager also constructs it. Its type-separated queues can reorder accepted
events, and a zero sequence denotes buffered rather than persisted work.
Failure or decompression paths can clear entries without a successful feed or
DLQ write; DLQ replay is a separate operation and does not undo that volatile
capture gap. The configured memory/count limits are not proven hard admission
bounds. Feed callbacks and retry waits occur while a buffer lock is held, and
some statistics are read outside the lock protecting their updates. Actual
host wiring, workload impact and runtime reproduction remain unverified; see
the [buffer roadmap tasks](ROADMAP.md).

`CDCMaterializedViewMaintainer` converts explicitly supplied events to
analytics deltas, but no production caller or subscription was found in the
inspected `src` tree. It has no sequence checkpoint or duplicate suppression;
it treats a PUT without a before snapshot as an insert and malformed JSON as
an empty row. Event producers do not all populate equivalent snapshots, so
the [CDC](ROADMAP.md) and [analytics](../analytics/ROADMAP.md) roadmaps require
an explicit input, recovery and handoff contract before automatic maintenance
is claimed.

For group subscriptions, `CdcWebSocketHandler::pollEvents` logs partition
lookup exceptions and proceeds to deliver the event; its mutex also covers
feed reads and partition checks. Kafka manual `publish` reports queue
acceptance, while the polling path advances its in-memory cursor on a
successful delivery callback. Neither is by itself a persisted restart
checkpoint or a stronger broker-durability guarantee than the configured
Kafka acknowledgement policy.

The HTTP/SSE surface has separate replay and subscription ownership.
`SseConnectionManager` polls `Changefeed::listEvents` by `from_sequence` and
buffers at most 100 events per poll behind a configurable queue, while
`AsyncSSEStream` additionally registers a future-only callback subscription.
The async path does not first replay the requested `from_seq` backlog; the
backlog is returned only through the separate buffered/SSE polling path.
Queue overflow may drop oldest events or reject a new event, and acknowledged
delivery tracking may remain consumer-local. HTTP query parameters are parsed
without a demonstrated shared limit for `limit` or `long_poll_ms`, and there
is no source-level check tying a client-selected `consumer_id` to an authorized
tenant or consumer ownership. A SSE/WebSocket session must therefore not be
described as tenant-isolated or gap-free replay until identity propagation,
cursor ownership and overflow outcomes are specified and tested.

Capture coverage is ingress-specific, not storage-wide. Entity HTTP PUT/DELETE
and batch handlers call `Changefeed::recordEvent` after their mutation path;
the inspected RPC and NDJSON paths do not establish a matching CDC hook.
Optional Kafka/WebSocket, GraphQL and HTTP/2 surfaces may exist in source or
builds but are not evidence of an activated, end-to-end route to a
production changefeed. Build matrices and deployment wiring must distinguish
transport availability from live capture and delivery.

`notifySubscribers` copies callbacks before invoking them; `unsubscribe`
removes the registered callback but does not wait for copies already in flight.
Subscribers therefore need their own lifetime synchronization. An atomic
closed flag alone does not prevent an already-started callback from touching
destroyed state; the GraphQL and fallback SSE callback owners need explicit
teardown coverage.

The target is a committed, replay-safe cursor and explicit scoped delivery
semantics across source writes, group partitions and transport checkpoints.
Keep source capture, cursor ownership and transport delivery separate where
they have distinct failure domains; do not introduce pass-through wrappers.
Concrete prerequisites and tests are in [ROADMAP.md](ROADMAP.md).

## Main implementation areas

| Area | Source |
|---|---|
| Feed persistence, sequence assignment, subscriptions, retention | [`changefeed.cpp`](./changefeed.cpp) |
| Buffering and tenant-scoped buffers | [`changefeed_buffer.cpp`](./changefeed_buffer.cpp), [`tenant_buffer_manager.cpp`](./tenant_buffer_manager.cpp) |
| Replay, delivery tracking, and consumer groups | [`delivery_tracker.cpp`](./delivery_tracker.cpp), [`consumer_group.cpp`](./consumer_group.cpp) |
| WebSocket and optional Kafka adapters | [`ws_transport.cpp`](./ws_transport.cpp), [`kafka_cdc_producer.cpp`](./kafka_cdc_producer.cpp) |
| Outbox and dead-letter handling | [`outbox.cpp`](./outbox.cpp), [`dead_letter_queue.cpp`](./dead_letter_queue.cpp) |
| Admin, cross-collection streams, and materialized views | [`cdc_admin.cpp`](./cdc_admin.cpp), [`cross_collection_stream.cpp`](./cross_collection_stream.cpp), [`cdc_materialized_view.cpp`](./cdc_materialized_view.cpp) |

`Changefeed` is declared in namespace `themis`; most other public CDC types
are in `themis::cdc`. The public headers and
[`cdc_delivery_contract.h`](../../include/cdc/cdc_delivery_contract.h) define
the interface and delivery invariants. Consult those sources before inferring
behavior from a transport or host integration.

## Focused tests

CDC tests are under [`tests/cdc/`](../../tests/cdc/). Its CMake file discovers
each `test_*.cpp` and registers a `module_cdc_<test-name>_focused` target with
CTest. The target links `themis_core` and the shared test libraries; runtime
execution still depends on the configured build and its dependencies.

**Exact model backend not verifiable from final document text alone.**
