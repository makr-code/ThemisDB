---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "module-behavior"
Canonical source references: "include/cdc/changefeed.h; include/cdc/consumer_group.h; include/cdc/cdc_ws_handler.h; include/cdc/kafka_cdc_producer.h; include/cdc/icdc_transport.h; include/cdc/outbox.h; include/cdc/cdc_delivery_contract.h; src/cdc/changefeed.cpp; src/cdc/consumer_group.cpp; src/cdc/cdc_ws_handler.cpp; src/cdc/kafka_cdc_producer.cpp; src/cdc/outbox.cpp; src/server/http_server.cpp; src/server/websocket_session.cpp; src/api/ws_handler.cpp; cmake/CMakeLists.txt; cmake/ModularBuild.cmake; tests/cdc/test_cdc_ws_handler.cpp; tests/cdc/test_cdc_kafka_producer.cpp; tests/network/test_ws_handler.cpp"
Related milestone: "DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# CDC module architecture

## Kontext

The CDC module records change events in a RocksDB-backed feed and provides
separate interfaces for subscriptions, replay, consumer-group delivery,
transport adapters, buffering, and administration. The source does not establish
a universal storage commit hook or a deployment-specific server topology; host
applications decide when to record events and how to expose administrative or
transport operations.

## Komponenten

### Main implementation areas

| Area | Source |
|---|---|
| Feed persistence, sequence assignment, subscriptions, retention | [`changefeed.cpp`](./changefeed.cpp) |
| Buffering and tenant-scoped buffers | [`changefeed_buffer.cpp`](./changefeed_buffer.cpp), [`tenant_buffer_manager.cpp`](./tenant_buffer_manager.cpp) |
| Replay, delivery tracking, and consumer groups | [`delivery_tracker.cpp`](./delivery_tracker.cpp), [`consumer_group.cpp`](./consumer_group.cpp) |
| WebSocket and optional Kafka adapters | [`ws_transport.cpp`](./ws_transport.cpp), [`kafka_cdc_producer.cpp`](./kafka_cdc_producer.cpp) |
| Outbox and dead-letter handling | [`outbox.cpp`](./outbox.cpp), [`dead_letter_queue.cpp`](./dead_letter_queue.cpp) |
| Admin, cross-collection streams, and materialized views | [`cdc_admin.cpp`](./cdc_admin.cpp), [`cross_collection_stream.cpp`](./cross_collection_stream.cpp), [`cdc_materialized_view.cpp`](./cdc_materialized_view.cpp) |

## Schnittstellen

### Provider / consumer boundary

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

## Datenfluss

### Data flow and state

1. A host calls `themis::Changefeed::recordEvent`. The feed assigns a sequence,
   supplies a timestamp when needed, serializes the event, and persists it in
   RocksDB. It then invokes matching push-subscriber callbacks synchronously,
   serially on the calling thread, after releasing the subscription-map mutex.
   `listEvents` reads events using sequence bounds and optional filters. See
   [`changefeed.h`](../../include/cdc/changefeed.h) and
   [`changefeed.cpp`](./changefeed.cpp).
2. Replay controllers and consumer groups read from the feed. A
   `ConsumerGroupManager` persists group configuration and committed offsets in
   RocksDB; its per-consumer in-flight delivery records are process-local and
   are not restored after restart. See
   [`consumer_group.h`](../../include/cdc/consumer_group.h) and
   [`consumer_group.cpp`](./consumer_group.cpp).
3. Transport adapters publish or poll feed events independently of capture.
   `KafkaCDCProducer` polls its injected feed with `listEvents(limit=1)` and
   advances an in-memory sequence only after a successful delivery callback;
   manual `publish` reports local queue acceptance, not broker delivery. Kafka
   support is guarded by `THEMIS_ENABLE_KAFKA`; `WsTransport` is guarded by
   `THEMIS_ENABLE_WEBSOCKET`. Neither a public header nor a compiled adapter
   proves that a production host constructs and starts it.
4. `TransactionManager::Transaction::stageEntityPut/Erase` calls the
   `OutboxWriter` `TransactionWrapper` overload, staging the sequence and
   outbox record in the same MVCC transaction as the entity/index mutation.
   `OutboxRelay` later forwards pending records to the changefeed and updates
   their state in separate operations; it does not make feed append and outbox
   state update atomic. See [`outbox.h`](../../include/cdc/outbox.h),
   [`outbox.cpp`](./outbox.cpp), and the
   [transaction roadmap](../transaction/ROADMAP.md).

## Sequenz (kritischer Ablauf)

The sequence below describes the inspected HTTP entity PUT/DELETE path, not a
storage-wide capture guarantee.

```mermaid
sequenceDiagram
    participant Client
    participant Handler as EntityApiHandler
    participant Txn as TransactionManager
    participant DB as RocksDB TransactionDB
    participant Feed as Changefeed
    participant Subscriber
    Client->>Handler: PUT or DELETE
    Handler->>Txn: putEntity or eraseEntity
    Txn->>DB: Stage entity, index and outbox intent
    Handler->>Txn: Commit
    Txn-->>Handler: Commit result
    Handler->>Feed: recordEvent (best effort)
    Feed->>DB: Persist CDC event
    DB-->>Feed: Event write result
    Feed->>Subscriber: Invoke callback inline and serially
    Subscriber-->>Feed: Return or throw
    Feed-->>Handler: Return after callback fan-out
    Handler-->>Client: HTTP response
```

**Kurzinterpretation:** The transaction stages an outbox intent with the
primary/index mutation. After commit, the handler separately attempts
`recordEvent`, which persists a feed event and runs matching callbacks
synchronously; slow subscribers can therefore delay the HTTP response after
commit. This direct append is not the `OutboxRelay` publication path.

## Fehlerpfade und Resilienz

### Source-to-consumer boundary and target

The HTTP entity PUT/DELETE path commits the primary/index change first and
then calls `recordEvent` best-effort; an event-record error is logged and the
request can still succeed. Matching subscriber callbacks run inline before
`recordEvent` returns, so a slow callback can delay the HTTP response after the
primary commit; callback exceptions are logged and swallowed by the feed.
This is neither asynchronous delivery nor a bounded callback queue. Batch
validation/encryption failures are isolated before the transaction; all
executable operations share one `TransactionManager` transaction, and a
staging or commit failure aborts that executable set. Only after a successful
commit does the handler emit events for those operations. Batch preimages are
read through `Transaction::readEntityJson` before each mutation, but the
optional result carries no reason when a snapshot is unavailable. Event-write
failures remain best-effort and do not roll back the committed entity change.
This still is not an atomic commit-to-CDC contract.

Single PUT reads its before image through `RocksDBWrapper::get()` before the
transaction; a missing value and a read failure are not distinguished by the
handler. Its event value and after-snapshot come from the post-encryption
entity. Batch PUT likewise uses the post-encryption entity representation for
its value and after-snapshot. The [server roadmap](../server/ROADMAP.md) tracks
status-bearing, mutation-consistent snapshots and a protected-field contract
across capture, logical WAL, consumers and retained copies.

The outbox is now a production transaction capture path: `stageEntityPut` and
`stageEntityErase` stage records unconditionally through the caller's MVCC
transaction, including when the HTTP `feature_cdc` flag is disabled. The
`EntityApiHandler` single and batch paths also append a separate best-effort
`Changefeed::recordEvent` after commit; those events carry table/key metadata
but no `_cdc_outbox_sequence`. Other `TransactionManager` callers, including
the transaction API, stage outbox records without a direct feed append.
No production host construction/start call for `OutboxRelay` was found in
`src/`, so these records have no host-owned relay lifecycle or confirmed
downstream publication. If a relay is later enabled for the entity-handler
path, its deduplication by `_cdc_outbox_sequence` will not recognize that
handler's already-appended event, so duplicate feed events are possible.
Define one capture/publication path per ingress, feature-off behavior, relay
ownership, durable retry/checkpoint semantics, and duplicate handling before
claiming end-to-end CDC delivery. The related transaction staging contract is
tracked in the [transaction roadmap](../transaction/ROADMAP.md).

`TransactionManager` now owns a per-manager sequence block and lazily reserves
the next 1024-number range in a short, separate RocksDB transaction only when
the current block is exhausted. Concurrent application transactions no longer
retain the shared counter lock while staging different entity mutations, and
normal commits consume the in-memory block without another RocksDB counter
transaction. Each selected outbox record is still written in the application
transaction and therefore remains atomic with its entity/index mutation. An
application abort after selection can leave gaps; relay ordering and consumer
logic must not assume contiguity.
The direct `TransactionWrapper` overload retains its original in-transaction
counter semantics for callers that explicitly require it. Both writer paths reject
malformed or exhausted counters instead of resetting or wrapping them. The
raw-transaction overload reserves with a separate RocksDB transaction and
counter lock shared by raw writers using the same database and column family.
The wrapper overload rejects a configured non-default column family. Column
families have separate counters; mixing families, non-cooperating writers and
relay identity remains unresolved.
The `OutboxWriter` object layout changed; dependent C++ binaries must rebuild.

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

The HTTP/TLS upgrade path for `/v2/changes` and `/v2/cdc/stream` now registers
the exact `cdc:subscribe` scope and retains the verified principal/tenant in
the session. Named subscriptions bind one exact `collection`, reject caller
`key_prefix`, and recheck the current credential plus exact tenant/collection
policy for frames and manager delivery. ACKs above the last sent sequence are
rejected, as are unknown subscriptions and unavailable group/partition
decisions. Revocation closes/removes the session and clears CDC state. This
establishes the WebSocket identity/delivery boundary, not durable
consumer-group ownership, redelivery fsync semantics, HTTP/SSE isolation, or
universal CDC capture. Real TCP evidence is registered in
`tests/server/test_cdc_websocket_network.cpp` but was not executed by this
work item; see the [CDC WebSocket roadmap item](ROADMAP.md#http-sse-and-tenant-bound-delivery-contract).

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
inspected `src` tree. Its API accepts `applyEvent(s)` calls but has no
`Changefeed` reference or subscription lifecycle; it owns an
`IncrementalViewManager` whose view registry and aggregate state are
in-memory. `totalEventsProcessed` counts nonempty records passed to the manager,
not successful per-view applications. There is no sequence checkpoint or
duplicate suppression; a PUT without a before snapshot becomes an insert and
malformed JSON becomes an empty row. Event producers do not all populate
equivalent snapshots, so the [CDC](ROADMAP.md) and
[analytics](../analytics/ROADMAP.md) roadmaps require explicit input,
application-result, persistence, recovery and handoff contracts before
automatic or restart-safe maintenance is claimed.

`CrossCollectionStream` merges per-collection `Changefeed::listEvents` results
and sorts them by timestamp. It has no status-bearing result: a collection
query exception is logged and skipped, `listEvents` returns the remaining
events as a normal vector, and `getHighWatermark` similarly returns the
maximum of successful collection reads while ignoring failed reads. The caller
cannot distinguish complete data from a silent partial result. The merged
limit is applied after collection-level limits and timestamp sorting, but
global cursor ownership and per-collection acknowledgements are not part of
the class contract. `CrossCollectionStream` unit tests cover merge, filter,
cursor, limit and watermark happy paths, but no injected collection read
failure or partial-completion assertion was found
(`src/cdc/cross_collection_stream.cpp:133-186,220-245`;
`tests/cdc/test_cdc_cross_collection_stream.cpp:174-393`).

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
backlog is available only through the separate buffered/SSE polling path when
a writer consumes that buffer; the default async path does not.
Queue overflow may drop oldest events or reject a new event, and acknowledged
delivery tracking may remain consumer-local. HTTP query parameters are parsed
without a demonstrated shared limit for `limit` or `long_poll_ms`, and there
is no source-level check tying a client-selected `consumer_id` to an authorized
tenant or consumer ownership. A SSE/WebSocket session must therefore not be
described as tenant-isolated or gap-free replay until identity propagation,
cursor ownership and overflow outcomes are specified and tested.

The dedicated `/v2/cdc/stream` upgrade is gated by the registered
`cdc:subscribe` policy. Plain and TLS paths pass its verified principal/tenant
and authorization credential into `WebSocketSession`; each named
subscription, ACK, unsubscribe, poll and event enqueue is rechecked against the
current credential and exact collection grant. Unknown subscriptions,
unavailable groups, failed partition decisions and ACKs beyond delivered
sequence return errors. A denial clears CDC state and removes/closes the
session. This closes the host-to-module WebSocket identity gap while leaving
durable cross-process consumer ownership and generic HTTP/SSE isolation as
separate roadmap work
(`include/server/route_auth_policy.h`;
`src/api/ws_handler.cpp`;
`src/server/http_server.cpp`;
`src/server/websocket_session.cpp`;
`include/cdc/cdc_ws_handler.h`).

With `THEMIS_ENABLE_SSE`, `keep_alive=true`, and an available manager,
`handleStreamSse` registers a connection with `SseConnectionManager` before
checking the optional `SseStreamWriterFn`. No writer registration call was
found in the repository's `src/` host code, so the default path also starts
`AsyncSSEStream`, which subscribes directly to `Changefeed` and does not drain
the manager's buffer. The manager continues polling into its bounded buffer
(dropping oldest entries under the default policy) until the connection is
unregistered, when that unused buffer is discarded. This is redundant feed
read work and per-connection memory, not duplicate client delivery; it is
source-derived and has no measured workload impact. An embedding host that
registers a writer can select the callback path, but its `std::ostream&`
interface and the absence of an in-tree registration do not establish a
socket-bound response lifecycle.

The in-tree default path is buffered at the HTTP boundary as well:
`handleStreamSse` returns `http::response<http::string_body>` and writes into a
local `std::ostringstream`; the HTTP dispatcher receives that complete response
only after the handler returns. `AsyncSSEStream` flushing this stream does not
flush bytes to the client. With the default `max_seconds=30` (clamped to
1..60), events and heartbeats are therefore not observable over HTTP until the
handler finishes; this is a bounded-duration response, not live network SSE.
`max_buffered_events=1000` limits only queued, undrained events.
`delivered_events_` and the serialized response body accumulate through the
whole interval without a total event or byte limit, so memory scales with event
rate, payload size and concurrent requests. This is source-derived and
unbenchmarked. Live SSE requires a writer bound to the network response
lifecycle, transport backpressure and disconnect cancellation, plus explicit
per-response and aggregate memory limits; otherwise the endpoint contract must
describe batch delivery. Source: `src/server/changefeed_api_handler.cpp:497,
519-520,573-590,717,774-781,880`;
`include/server/changefeed_api_handler.h:43,122,147-153,179`;
`src/server/http_server.cpp:8439-8444`.

Capture coverage is ingress-specific, not storage-wide. Entity HTTP PUT/DELETE
and batch handlers call `Changefeed::recordEvent` after their mutation path;
the inspected RPC and NDJSON paths do not establish a matching CDC hook.
Optional Kafka/WebSocket, GraphQL and HTTP/2 surfaces may exist in source or
builds but are not evidence of an activated, end-to-end route to a
production changefeed. Build matrices and deployment wiring must distinguish
transport availability from live capture and delivery.

No production construction/start/stop caller for `KafkaCDCProducer` was found
under `src/`; the adapter is not wired into the inspected server lifecycle.
Its poll cursor starts at zero and is not persisted, so restart can replay the
retained feed from its beginning and cannot recover events already removed by
retention. The Kafka option defaults off, and a missing librdkafka dependency
leaves the no-op header implementation active. The focused producer tests
exercise configuration, stub behavior and formatting, not a live broker.
Until a host owns the adapter lifecycle and broker-backed recovery is tested,
Kafka delivery is an available embedding capability, not a verified product
E2E path. See the [Kafka roadmap item](ROADMAP.md#in-progress).

`notifySubscribers` copies callbacks before invoking them; `unsubscribe`
removes the registered callback but does not wait for copies already in flight.
Subscribers therefore need their own lifetime synchronization. An atomic
closed flag alone does not prevent an already-started callback from touching
destroyed state. The GraphQL and fallback SSE owners now give copied callbacks
only independently owned queue state plus a shared lifetime flag, so teardown
does not dereference handler or stream state. The focused real-Changefeed
lifetime test covers concurrent publication, close, reset and destruction;
sanitizer and transport-level teardown evidence remain separate gates.

The target is a committed, replay-safe cursor and explicit scoped delivery
semantics across source writes, group partitions and transport checkpoints.
Keep source capture, cursor ownership and transport delivery separate where
they have distinct failure domains; do not introduce pass-through wrappers.
Concrete prerequisites and tests are in [ROADMAP.md](ROADMAP.md).

## Nicht-Ziele

- The feed is not a universal hook for every RocksDB-backed mutation.
- The inspected HTTP path does not provide an atomic primary-commit/CDC-append
  contract or prove gap-free delivery.
- Push callbacks are not an asynchronous queue and have no source-level
  timeout or bounded backpressure contract.
- Registered test sources and benchmark targets do not establish that the
  runtime behavior passed tests or production performance thresholds.

## Verweise

`Changefeed` is declared in namespace `themis`; most other public CDC types
are in `themis::cdc`. The public headers and
[`cdc_delivery_contract.h`](../../include/cdc/cdc_delivery_contract.h) define
the interface and delivery invariants. Consult those sources before inferring
behavior from a transport or host integration.

Detailed capture and delivery gaps are tracked in the [CDC roadmap](ROADMAP.md).
The [performance expectations](PERFORMANCE_EXPECTATIONS.md) distinguish the
no-subscriber record-event benchmark from callback fan-out measurements.
The HTTP source path is implemented in
[`entity_api_handler.cpp`](../server/entity_api_handler.cpp) and constructed in
[`http_server.cpp`](../server/http_server.cpp).

### Focused tests

CDC tests are under [`tests/cdc/`](../../tests/cdc/). Its CMake file discovers
each `test_*.cpp` and registers a `module_cdc_<test-name>_focused` target with
CTest. The target links `themis_core` and the shared test libraries; runtime
execution still depends on the configured build and its dependencies.

**Exact model backend not verifiable from final document text alone.**
