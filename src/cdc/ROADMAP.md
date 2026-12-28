---
Author: "ThemisDB Contributors"
Created: "2026-11-06"
Last Updated: "2026-12-28"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# CDC Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: current | validated: 2026-11-06 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

## Current Status

CDC is an established, feature-rich module, but its source interfaces and unit tests do not amount to an end-to-end, transaction-integrated CDC guarantee. The implementation provides a RocksDB-backed changefeed, sequence-based listing/replay, consumer groups, at-least-once delivery tracking, bounded backpressure contracts, outbox/DLQ, optional Kafka/WebSocket transports, schema interfaces, retention, redaction, and administrative diagnostics.

The cross-module lifecycle gap is
[WR-06](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog): Kafka and
materialized-view providers are implemented, but no source-established host
subscription or process-lifecycle owner was found.

The bounded canonical entity-receiver profile is now implemented and
evidence-backed at the source/test level: for a newly applied `entity-v1`
record, the production receiver stages one CDC outbox record in the same
durable RocksDB transaction as entity data, configured secondary indexes, OCC
state, identity marker and receiver cursor. Exact replay is rejected as a
duplicate before staging, so it does not add another CDC record. This supports
the entity+CDC+secondary-index profile only; it is not a universal CDC or
repository-wide GA claim, and graph/vector/geo WAL protocols remain unsupported.
Canonical references for this bounded slice are
`src/sharding/wal_applier.cpp` and `tests/wal/test_wal_replica_apply.cpp`.
The primary outbox barrier is bounded per scan, not cumulatively:
`EntityWALOutboxRelay::publishThrough()` continues through successive
`max_scan_records`/`max_scan_bytes` windows until the requested operation is
published. A 10,000-record scan configuration therefore does not become a
10,000-record cumulative failure. A relay failure after the primary entity
commit remains an indeterminate locally-committed outcome; it must not be
described as a rollback or as an exactly-once downstream guarantee.

The maturity gap is primarily consistency across process failure, source integration, multi-tenant operation, and representative workload evidence:

| Area | Source-backed baseline | Gap / consequence |
|---|---|---|
| Capture and use cases | Hosts call `Changefeed::recordEvent`; separate push, poll, replay, group, transport, and admin surfaces. See [`ARCHITECTURE.md`](./ARCHITECTURE.md), [`changefeed.h`](../../include/cdc/changefeed.h). | No universal storage commit hook is established; applications must arrange capture. Snapshot/bootstrap and live-stream handoff are not provided as a CDC contract. |
| Delivery and recovery | The contract promises at-least-once delivery, bounded pending work, explicit ack and fail-closed transport classification. | Publication ordering and a shared group offset can skip events; in-flight delivery is process-local and outbox append/state updates are separate. These source-level gaps and crash windows need remediation, not an exactly-once claim. |
| Security and governance | Redaction, retention, auth tests, failure taxonomy, and admin audit surfaces exist. | These do not prove tenant isolation across every adapter, retention/redaction propagation to downstream copies, or a complete compliance evidence trail. |
| Performance and scale | CDC-specific pipeline and delivery-gate benchmarks exist. | A declared threshold is not a measured release baseline. Full event-record/list benchmark coverage and concurrent-consumer/load-shape evidence need reconciliation and representative-hardware runs. |
| Operations and maintenance | Metrics, health checks, diagnostics and a runbook exist. | Long-duration, restart, degradation, alert/actionability, and deployment-profile evidence remain open; optional transport headers do not guarantee that a build enables the backend. |

**Maturity assessment:** strong core/API and deterministic unit-test foundation; intermediate integration/recovery maturity; release-grade performance and operational maturity are unverified. This assessment is based on the source references in this table and is not a production-readiness certification.

## In Progress

### HTTP, SSE and tenant-bound delivery contract

- [x] **P0: Reconcile SSE replay, subscription, and acknowledged cursors**
  (Target: v2.5.0). The HTTP async SSE path registers an event subscription
  but does not replay the requested `from_seq` backlog; background polling
  and async callback delivery have separate cursor and buffer ownership.
  In the server fallback path, `SseConnectionManager::registerConnection`
  starts its own polling/buffering before `AsyncSSEStream` subscribes directly
  to the feed. No `SseStreamWriterFn` registration was found under `src/`, so
  the default path does not drain that manager buffer before unregistering the
  connection. This is redundant feed I/O and discarded buffered work, not
  duplicate client delivery; it is source-derived and not benchmarked.
  The in-tree route returns `http::response<http::string_body>` after writing
  into a local `std::ostringstream`; the default keep-alive path therefore
  withholds events and heartbeats until `max_seconds` completes (30 seconds by
  default, clamped to 1..60), rather than streaming them to the client. The
  1,000-event queue cap covers only undrained callbacks: `delivered_events_`
  and the serialized response body have no total event/byte bound and grow
  across the response window. Memory use under high event rates, large payloads
  or concurrent connections has not been measured.
  Queue overflow, disconnect, redelivery and acknowledged progress must produce
  explicit gap/drop/redelivery outcomes rather than appearing as a normal
  completed stream.
  Acceptance: a request with `from_seq` receives backlog plus live events once
  and may redeliver duplicates explicitly; overflow at the configured bound
  returns fail-closed or a resumable cursor contract; disconnect/reconnect,
  ACK timeout, process restart and concurrent callbacks cannot expose an
  unverified cursor as complete. Give each connection one authoritative
  polling/delivery owner and verify cleanup leaves no unused poller or buffer.
  Add real HTTP/TCP tests proving the first event and heartbeat reach the client
  before the response window ends, or explicitly define the endpoint as batch
  delivery instead of live SSE. Enforce total per-response and aggregate byte
  budgets that include queued events, delivered-event tracking and serialized
  output; test the exact limit and limit-plus-one with large payloads and
  concurrent connections. Cover backlog, live handoff, overflow, disconnect,
  heartbeat and teardown, and retain logs or artifacts for the exact test
  profile.
  Evidence (2026-12-24, `F:\CopilotSessionBuilds\ThemisDB`): SSE is explicitly
  defined as a bounded SSE-formatted response window, not an incrementally
  flushed network stream. The obsolete `SseConnectionManager` polling/queue API,
  implementation, build registration, install surface and writer-bridge tests
  were removed. `AsyncSSEStream` now owns one strict polling cursor for backlog
  and live events; `from_seq`/`Last-Event-ID` use the same replay watermark,
  filtered scans advance only to a captured snapshot, pending retries share the
  event/byte/rate budget with fresh delivery, and an incomplete tail or a
  pending batch that cannot fit returns 503/413 before exposing a partial
  success-shaped SSE body. Delivery tracking records only actually emitted
  events. Exact focused targets passed: polling contract, delivery tracker,
  subscription authorization, callback lifetime, and real basic/extended HTTP
  SSE (including resume, ACK, overflow, sparse filtering and per-window caps).
  REST/OpenAPI docs now state the finite-response semantics and completion
  header. Remaining sustained multi-connection load evidence stays in the
  separate performance/readiness gate.

- [~] **P0: Bind CDC HTTP/SSE/WebSocket identity to tenant and consumer**
  (Target: v2.5.0). Inspect `ChangefeedApiHandler`, `CdcWebSocketHandler`,
  `SseConnectionManager` and auth middleware wiring. A caller-supplied
  `consumer_id` must not grant access to another tenant's events or ACK state;
  tenant identity must survive HTTP/WebSocket upgrade and partition lookup.
  Acceptance: cross-tenant read and ACK denial, reconnect with stale
  `consumer_id`, an ACK sequence beyond the highest sequence delivered to that
  subscription, invalid tenant context and redacted event fields fail closed
  or return an explicitly incomplete scope. Add tenant/identity permutations
  to   route authorization and CDC delivery tests. Progress (2026-12-22): the
  WebSocket path retains the upgrade principal/tenant, rejects raw
  `key_prefix` and missing collections, reauthorizes `cdc:subscribe` plus the
  exact tenant/collection `read` grant for every frame and delivery batch, and
  rejects ACKs beyond the sequence sent. Real TCP tests were added in
  `tests/server/test_cdc_websocket_network.cpp`. On 2026-12-22, all six
  focused cases passed, including token and policy revocation, rejection
  without further delivery and manager/session cleanup. HTTP changefeed reads,
  SSE delivery and ACKs now also require an exact collection, verified tenant,
  exact read policy and current credential; consumer state is scoped by tenant,
  principal and collection, and ACK beyond delivered state is rejected.
  `test_cdc_http_authorization_network_server_FocusedTests`, the delivery
  tracker/direct subscription authorization CTests, and the basic real-HTTP
  and extended SSE CTests passed on 2026-12-22. Extended evidence covers
  Last-Event-ID resume, bounded `max_events` live drains and the exported
  `vccdb_sse_dropped_events_total` counter after queue overflow. TLS,
  reconnect races, sanitizer evidence and durable consumer/group ownership
  remain open. On 2026-12-26, WebSocket consumer-group persistence switched
  to versioned, length-delimited tenant/principal scopes with exact collection
  and group/consumer boundaries, preventing delimiter-based identity
  collisions. Plain and TLS upgrades now reject a foreign credential tenant
  before the handshake even when that credential has a valid policy in its own
  tenant. Evidence: `module_cdc_test_cdc_ws_handler_focused` and
  `module_server_test_cdc_websocket_network_focused` built with 8 parallel
  jobs from the warm F:-hosted sccache; the registered handler and real
  network CTests both passed. The final handler suite additionally proves
  delimiter-colliding group/consumer pairs and explicit IDs remain independent,
  and that explicit `id` is used consistently by authorization and ACK
  mutation. The real TCP network suite now also provisions tenant-scoped
  groups, subscribes as the authenticated principal, durably ACKs an event,
  disconnects, reconnects and resumes from the committed sequence while a
  second tenant's offset remains zero. The isolated focused build passed both
  `test_cdc_ws_handler_cdc_FocusedTests` and
  `test_cdc_websocket_network_server_FocusedTests` (2/2, warm sccache hit
  rate 98.03%). Keep this item open for sustained reconnect races, sanitizer
  coverage and bounded-clock qualification of durable ownership. Final
  isolation from unrelated LLM changes used a no-LLM Windows Debug build and
  passed the handler, consumer-group and real WebSocket network CTests together
  (3/3).

- [x] **P1: Bound CDC HTTP replay and event polling**
  (Target: v2.5.0). Apply shared, documented bounds to `limit`,
  `long_poll_ms`, key/event filters and response size; reject overflow instead
  of converting it to an implementation-specific `stoull/stoul` or large
  RocksDB read. Define deadline behavior for exhausted polling and iterator
  error, and ensure partial result cannot be labeled complete.
  Acceptance: negative, overflow, missing, oversized and invalid filter values
  have stable 4xx or explicit 503/partial outcomes; bounded polling and list
  latency remain within the measured baseline without silent iterator gaps.
  Progress (2026-12-22): numeric HTTP/SSE replay parameters now use strict
  unsigned parsing with full-consumption checks; `limit` is bounded to
  1..1000, `long_poll_ms` to 0..5000, invalid/empty/unknown `event_types` and
  malformed `Last-Event-ID` return 400, and SSE batch `limit` now applies.
  `test_cdc_http_authorization_network_server_FocusedTests` passed real HTTP
  negative, overflow, empty-filter, unsupported-filter, boundary and resume
  cases plus 8 MiB GET and SSE serialized-response overflow, which now return
  413 without publishing a partial success. Live SSE tracks event, heartbeat
  and initial replay bytes against the same aggregate cap. Corrupt persisted
  event JSON and RocksDB iterator failure now throw instead of returning
  accumulated events; HTTP GET/SSE map that to 503 without partial output.
  Successful GET responses declare `completion=complete`, while bounded SSE
  responses declare `X-CDC-Completion: window-complete`.
  `test_cdc_http_authorization_network_server_FocusedTests` verifies corrupt
  replay returns 503 and excludes the previously valid event.
  On 2026-12-23, the focused real-RocksDB gate
  `module_cdc_test_cdc_changefeed_replay_gates_focused` passed 2/2 cases:
  a test-only iterator-status injection after three accepted records proved
  `listEvents` throws and leaves the caller's optional result unset; a fixed
  1,024-record profile replayed exactly 128 events in 21 measured runs and
  recorded median 9,640 us and p95 10,635 us. The profile asserts exact
  first/last sequences and uses a 10,000 ms per-replay safety ceiling, not a
  hardware-specific throughput claim. Execution:
  `ctest --test-dir F:\CopilotSessionBuilds\ThemisDB --output-on-failure -R
  '^test_cdc_changefeed_replay_gates_cdc_FocusedTests$'` passed 1/1 CTest;
  the registered binary ran both GTests in 871 ms.

- [ ] **P0: Complete source capture coverage matrix**
  (Target: v3.0.0). HTTP entity and batch capture, direct entity APIs, RPC,
  NDJSON/import, transactions and storage writes must have an explicit
  supported or unsupported capture status. Do not claim universal CDC coverage
  from `Changefeed::recordEvent` or individual server handlers.
  Acceptance: a mutation matrix identifies primary commit, index outcome,
  before/after images, CDC append, retry and response semantics; storage-wide
  integration is source/transaction coordinated, not an unverified per-handler
  convention. Production `TransactionManager::stageEntityPut()` and
  `stageEntityErase()` now call `cdc::OutboxWriter` inside the same RocksDB
  transaction as entity/index/OCC state; a rollback removes those records.
  The production replica receiver does emit one derived local CDC outbox
  record for each newly applied `entity-v1` operation by staging it in the
  same durable receiver RocksDB transaction as data, indexes, OCC, marker and
  cursor. Exact replay is recognized before staging and does not duplicate the
  CDC record. This is a supported receiver side effect, not a separate CDC WAL
  mutation domain. The external `OutboxRelay` still requires broader lifecycle,
  retention and downstream-delivery evidence. Record remaining production call
  sites and ownership rather than treating the source presence of the
  canonical entity writer as universal capture. Define whether push-subscriber callbacks execute
  inline or via a bounded dispatcher; currently `recordEvent` invokes them
  serially on its caller, so slow callbacks can delay a post-commit HTTP
  response. Acceptance must test slow and throwing subscribers and state the
  response, backpressure and latency contract without implying asynchronous
  delivery.

### RocksDB-to-stream correctness (source review 2026-11-30)

- [x] **P0: Make published sequence and replay cursor consistent**
  (Target: v2.5.0). `Changefeed::nextSequence` advances a process-local
  counter and persists it separately from `recordEvent`'s event write.
  Concurrent writers can make a later event visible before an earlier event;
  failed writes can leave gaps. `getLatestSequence` is an allocated counter,
  not a proven contiguous committed watermark. The frozen
  `cdc_delivery_contract.h` declares gap-free sequences and cursor ordering.
  - Define serialization or another durable publication protocol for supported
    writer instances, failure/recovery and overflow; do not silently weaken
    the public contract. Define how retention and existing sequence data are
    migrated before changing on-disk semantics.
  - Acceptance: a controlled N/N+1 interleaving cannot let a consumer advance
    beyond an unpublished N; injected sequence/event write failure, restart,
    concurrent writer instances and overflow cannot silently lose a committed
    event or reuse its sequence identifier. Delivery retries may duplicate
    events. Verify the supported ownership model and durable watermark.
  - Extend `tests/cdc/test_cdc_changefeed_sequence_counter.cpp` and
    `tests/cdc/test_cdc_changefeed_core.cpp` with real RocksDB and deterministic
    fault/interleaving cases; retain execution artifacts.
  Evidence (2026-12-24, `F:\CopilotSessionBuilds\ThemisDB`): event and
  sequence-counter publication now commit in one RocksDB transaction; the
  durable counter is authoritative across overlapping `Changefeed` instances.
  Candidate event/compaction-marker keys are checked before allocation, stale
  counters cannot overwrite existing events, exhaustion rejects the
  `UINT64_MAX` sentinel, and clear/retention/compaction fence appenders.
  `module_cdc_test_cdc_changefeed_sequence_counter_focused`,
  `module_cdc_test_cdc_changefeed_replay_gates_focused` and
  `module_cdc_test_cdc_changefeed_core_focused` built successfully. Their
  registered focused CTests passed; sequence coverage includes concurrent
  writer instances, reopen, corrupt/missing counters, stale-counter
  overwrite, clear-reset continuity and overflow rejection.
- [x] **P0: Fail closed on incomplete replay and recovery**
  (Target: v2.5.0). `listEvents` skips malformed events and does not check
  iterator status; `scanMaxSequence` also skips malformed events and does not
  check iterator status. `nextSequence` logs a failed fallback counter write
  but still returns a sequence. Define a status-bearing replay/recovery
  contract that cannot advance a cursor across an unverified range; propagate
  errors through group, SSE and Kafka callers. Test malformed stored event,
  corrupt counter, iterator/read failure, failed counter write, retention
  boundary and reopen, including no partial result reported as complete.
  Evidence (2026-12-24, `F:\CopilotSessionBuilds\ThemisDB`): startup never
  reconstructs a counter from event maxima. Replay uses one RocksDB snapshot,
  verifies the durable watermark, key/JSON/event sequence identity, committed
  tail completeness and iterator status before returning any result.
  Compaction and retention publish typed `compacted:`/`retention` gap markers
  atomically with deletion; only verified compaction gaps are replay-skippable,
  while a retention boundary or missing/corrupt marker fails closed. Group
  redelivery propagates `getEvent()` failures, WebSocket removes a failed
  subscription with an error, SSE marks the affected connection terminal
  without terminating healthy cursors and Kafka fails readiness on scan error.
  Focused replay, retention, consumer, WebSocket and real HTTP-SSE CTests
  passed, including the fixed Outbox-to-SSE publication wait boundary.
- [~] **P0: Scope group acknowledgement to delivered partitions**
  (Target: v2.5.0). `ConsumerGroupManager` now stores monotonic offsets and a
  durable owner per assignment generation and partition. Delivery records the
  exact in-flight event before ACK; ACK rejects non-owned, stale, duplicate,
  backward and undelivered sequences. Partition claims use RocksDB
  `GetForUpdate`; config, owner and offset commits use synchronous WAL writes.
  Existing group-wide `cdc_group:{group}:offset` values migrate atomically to
  every active partition and are deleted only after the migration commits.
  Evidence (2026-12-24, `F:\CopilotSessionBuilds\ThemisDB`): exact target
  `module_cdc_test_cdc_consumer_group_focused` built; registered CTest passed,
  and the direct binary passed 47/47 tests. Coverage includes manager-instance
  ownership collision, lock failure, malformed/legacy migration, RocksDB
  restart, strict delivery/ACK ranges, write failure, overlapping-manager
  stale ACK rejection and monotonic partition progress. ACK owner/config/offset
  validation and advancement now share one synchronous RocksDB transaction.
  On 2026-12-26 the owner record became a durable expiring lease with manager
  instance identity and fencing epoch. Durable in-flight records survive
  manager/reopen recovery; stale owners are rejected, expired leases move only
  to an explicitly claiming consumer, and ACK renews its own expired lease
  before committing. Idempotent group creation preserves the current fencing
  token, and legacy bare owner values migrate even when they are valid JSON
  primitives/arrays/objects. The isolated
  `module_cdc_test_cdc_consumer_group_focused` target and registered CTest
  passed with 56 focused cases, including expiry takeover/renewal,
  overlapping managers, restart recovery and parseable legacy ownership.
  A source-compatible injected wall-clock overload now qualifies deterministic
  forward-clock skew, no-early-takeover, stale-owner fencing and same-owner
  lease renewal without sleeps while the default production overload retains
  the real system clock. The host may instead supply the reusable
  `utils::IWallClockProvider`; the concrete `NtpClockProvider` owns NTP server
  configuration, UDP refresh, stale/max-skew health and fail-closed behavior.
  CDC consumes only the provider contract and does not own network time
  synchronization. The provider anchors output to the accepted NTP sample plus
  monotonic elapsed time, so host wall-clock steps cannot silently move leases.
  Focused provider, consumer-group and outbox CTests pass. This remains `[~]`
  until actual cross-process deployment with trusted NTP/network policy and
  sanitizer/reassignment evidence is retained; classic NTP is unauthenticated.
- [~] **P0: Make outbox identity and relay outcome durable**
  (Target: v2.5.0). The raw `rocksdb::Transaction*` overload uses
  `OutboxWriter::nextSequence`, which reserves under a RocksDB counter lock
  shared by writers in the same database and column family, separately from
  the caller transaction. Both overloads reject
  malformed or exhausted counters, and the raw overload reports read errors.
  Windows Debug tests on 2026-12-07 exercised eight raw writer instances and
  160 committed records, as well as a raw writer concurrent with a wrapped
  reservation. This is not a crash, retention, or cross-column-family proof.
  The `TransactionWrapper` overload instead
  locks and reads `cdc_outbox_sequence` and stages the increment with the record
  in the caller's MVCC transaction. A host enables entity/graph outbox staging
  only when CDC publication is enabled, so `feature_cdc=false` leaves no
  orphaned pending queue. Its shared sequence-key lock is a potential cross-collection write
  contention point; no representative overhead baseline is established.
  `OutboxRelay` now uses a bounded pending scan and a durable publication
  marker rather than scanning the retained Changefeed. The event, sequence,
  `cdc_outbox_publish:{envelope_id}` marker and `PUBLISHED` outbox record are
  committed through one synchronous RocksDB transaction. Legacy records
  without an envelope receive a deterministic sequence-derived identity and
  are synchronously migrated before relay. A crash therefore exposes either
  the complete publication unit or a pending record, not a feed/state split.
  Test multiple relays, corrupt counter, I/O failure, retention and concurrent
  process ownership; measure p50/p95/p99 latency and throughput at 1/8/32
  writers against a no-outbox baseline and set an approved regression budget
  before release. Keep external effects at-least-once: retries may duplicate a
  downstream Kafka/network/consumer side effect after an uncertain sink ACK.
  Progress: `OutboxWriter` now provides a transaction-wrapper overload that
  reserves and stages `cdc_outbox_sequence` plus the outbox record in the
  caller's MVCC transaction. `TransactionManager::stageEntityPut/Erase`
  stages outbox records together with entity, OCC/history and secondary-index
  mutations. `test_api_grpc_batch_transaction_api_FocusedTests` passed
  commit/reopen/published-outbox assertions on 2026-12-05. This proves
  atomic staging and reopen, not relay/state crash recovery or exactly-once
  external delivery; those remain open. On 2026-12-07 the focused outbox suite
  ran real registered tests in a Windows Debug build, including malformed and
  exhausted counters in both writer overloads. Read-error injection and
  cross-writer sequence uniqueness remain unverified.
  The replica-receiver path has a distinct, narrower guarantee: its exact
  `entity-v1` apply and CDC outbox staging commit together. Duplicate delivery
  returns through the persisted identity-marker check before staging, so a
  replay cannot duplicate the receiver's CDC outbox record. This does not make
  the external relay or downstream delivery exactly-once.
  A 2026-12-06 CMake Tools rebuild of
  `module_api_test_api_grpc_batch_transaction_focused` returned `-1` with empty
  output and no CMake diagnostics, so the test did not execute on this
  worktree; the 2026-12-05 pass is historical evidence only.
  The 2026-12-06 build of `module_cdc_test_cdc_outbox_focused` also returned
  `-1` with empty output; CMake Tools reported no diagnostics, so
  `test_cdc_outbox_cdc_FocusedTests` was not executed on this worktree.
  On 2026-12-05, `OutboxRelay::updateRecord()` was corrected to return checked
  RocksDB write status and `relayOnce()` no longer increments published/total
  relayed after a failed PUBLISHED-state write. Reopen/dedup remains source-
  implemented but not separately rebuilt or CTest-verified after this correction.
  On 2026-12-19, `TransactionManager` switched to lazily reserved 1024-number
  sequence blocks followed by in-transaction staging. This removes the shared
  sequence lock from the open-transaction interval and passes the
  disjoint-concurrent-writer regression test. An aborted application commit
  after reservation can leave sequence gaps; consumers and relay validation
  must explicitly tolerate non-contiguous numbers.
  On 2026-12-24 the production entity capture path was narrowed to the
  transaction-owned outbox: `EntityApiHandler` no longer records Changefeed
  events after commit, and `HttpServer` owns the one relay worker lifecycle,
  including shutdown drain. Entity envelopes now persist a stable UUID,
  INSERT/UPDATE/DELETE metadata, tenant/collection/transaction identity, and
  before/after images; the committed entity, indexes and outbox record remain
  one RocksDB transaction. Relay retries deduplicate by the persisted envelope
  identity, so an appended feed event can be reconciled after a restart when
  publication of the PENDING-to-PUBLISHED state did not complete. CDC-disabled
  hosts disable transactional outbox staging, preventing an orphaned pending
  queue. Mixed entity/graph transactions use one finalization-time reservation
  path, and replacing an existing graph edge stages canonical `UPDATE` rather
  than `INSERT`. CDC runtime enable/disable is now explicitly startup-only:
  `/config` rejects a changed CDC value before applying any other field, while
  reaffirming the startup value remains a no-op. Focused Windows execution
  passed for HTTP single-publication, transaction commit visibility,
  existing-edge replacement, startup-only config rejection and restart
  deduplication. Replica entity UPDATE/DELETE preimages are now deserialized
  from `BaseEntity` into canonical JSON; replica graph events use qualified
  collection keys and carry operation/collection/PK plus required before/after
  images. The exact WAL target `module_wal_test_wal_replica_apply_focused`
  built on `F:\CopilotSessionBuilds\ThemisDB`, and
  `test_wal_replica_apply_wal_FocusedTests` passed 33/33 cases, including
  entity JSON preimages, graph INSERT/UPDATE/DELETE envelopes and idempotent
  absent-object DELETE without a CDC publication. The exact target
  `module_cdc_test_cdc_outbox_focused` subsequently built on
  `F:\CopilotSessionBuilds\ThemisDB`; registered CTest passed and the direct
  binary passed 33/33 tests, including legacy migration, atomic publication,
  bounded pending scans, crash/reopen, retention, stale failure races and
  duplicate suppression. Transaction-owned entity and graph mutations now use
  one deferred CDC allocation/finalization path; the focused mixed
  entity+graph commit/rollback tests passed 2/2.
  On 2026-12-26 the relay publication path gained a versioned RocksDB lease
  with unique owner identity, fencing epoch, expiry and renewal. Publication
  revalidates and renews that lease in the same atomic transaction as the
  Changefeed event, publication marker and outbox outcome, so expired takeover
  fences stale publishers and crash recovery waits for the bounded lease.
  Malformed lease state is rejected. The exact focused target built with
  sccache and its registered CTest passed 38/38 cases, including concurrent
  ownership, expiry takeover, stale publication fencing and crash/restart
  recovery. `OutboxRelay` consumes the same host clock provider as consumer
  groups; unsynchronized or stale configured time fails publication instead of
  falling back to local wall time. Representative throughput/latency baselines and exactly-once
  downstream effects remain open; delivery is still at-least-once, not
  exactly-once. Configured wall-clock lease expiry requires bounded host-clock
  skew and trusted NTP endpoint/network policy.
  Progress (2026-12-28): the real focused buffer, DLQ, and outbox CTests passed
  together 3/3. The bounded direct-legacy entity publication removal also
  passed the production CMake four-profile matrix, and the final reviewer
  reported no findings. This verifies the direct transaction-owned publication
  path and the focused failure/ordering/reopen cases only. It does not close
  representative-hardware baselines, 24/72-hour soak, sanitizer, cross-process
  ownership/deployment, or exactly-once downstream-effect gates.
- [x] **P0: Preserve buffered events and their ordering on failure**
  (Target: v2.5.0). `recordEvent` now explicitly rejects pre-start/post-stop
  admission and sequence zero means volatile acceptance, not durable
  publication. Flushes are merged by admission order across event types and
  stop at the first unresolved event after preserving the exact tail. Buffer
  ownership ends only after Changefeed publication or an atomic, sync-enabled
  DLQ handoff; absent/failing DLQ enqueue and decompression failure retain the
  event, bytes and retry ownership. DLQ writes persist the counter and entry in
  one batch, compressed payloads have a binary-safe canonical representation,
  replay decodes before publication, and failed replay removal throws while
  retaining the DLQ entry. Stats reconcile accepted events with feed
  publications, DLQ handoffs and remaining queue entries. Feed/DLQ transition
  ambiguity can still publish a duplicate; callers must tolerate that risk.
  Evidence (2026-12-23, `F:\CopilotSessionBuilds\ThemisDB`): focused Windows
  build of `module_cdc_test_cdc_changefeed_buffer_focused` and
  `module_cdc_test_cdc_dead_letter_queue_focused`; registered CTests passed
  2/2, with 37 buffer and 18 DLQ tests covering same-key PUT/DELETE order,
  lifecycle admission, shutdown partial flush, decompression retention,
  feed/DLQ failure ownership, stats/bytes, compressed replay, failed removal
  and real-RocksDB restart.
- [~] **P0: Enforce CDC buffer bounds and synchronization**
  (Target: v2.5.0). Synchronous count and byte admission now protects the
  detached/pending reservation, oversize is rejected before insertion, stats
  are returned by value, callbacks/retries run outside `buffers_mutex_`, and
  stop waits for active producers. The focused buffer suite verifies exact
  bounds, concurrent saturation, snapshot stability, reentrant subscription
  and stop/producer ordering on an isolated real RocksDB. This item remains
  open for the separately assigned tenant-buffer manager synchronization and
  cross-tenant bounded-completion proof; `tenant_buffer_manager.cpp` is not
  claimed closed by the CDC buffer work. Sanitizer coverage and full
  large-snapshot/metadata characterization also remain open.
  Progress (2026-12-23): `ChangefeedBuffer` now treats `max_total_events` and
  `max_memory_bytes` as synchronous admission limits, rejects one-event
  oversize cases and retains the outstanding reservation while a flush is
  detached. Admissions return `CDCException(BUFFER_OVERFLOW)` without changing
  accepted-event accounting, and failed flushes return
  `CDCException(BUFFER_FLUSH_FAILED)` while retaining failed events and their
  exact count/byte reservations. Feed writes and retry sleeps now run outside
  the buffer lock, and `getStats()` plus `getConfig()` return synchronized
  value snapshots. The isolated fixture and focused cases cover exact count
  limit, limit+1, one oversized event, 8-thread concurrent saturation, snapshot
  stability and decompression-failure rollback. The focused Windows Debug CTest
  `test_cdc_changefeed_buffer_cdc_FocusedTests` passed on 2026-12-23 with 28
  GoogleTest cases on `F:\CopilotSessionBuilds\ThemisDB`. Follow-up
  execution on 2026-12-23 used the exact
  `module_cdc_test_cdc_changefeed_buffer_focused` target (37 GoogleTest cases)
  and the focused tenant-manager binary (20 GoogleTest cases) in
  `F:\CopilotSessionBuilds\ThemisDB`; all cases passed. The coverage now
  includes reentrant subscriber enqueue, producer/stop and producer/remove
  races, retry-sleep isolation between tenants, synchronized config/stats and
  tenant metric snapshots, partial flush accounting, decompression failure,
  DLQ enqueue failure, durable DLQ handoff, and failed-remove retention. The
  shared tenant state now outlives detached operations, and manager/buffer
  lifecycle waits fence admitted producers without holding manager or buffer
  data locks across feed I/O, callbacks or backoff sleeps. Sanitizer execution
  was not available in this verification run, so this item remains `[~]`;
  sanitizer-enabled evidence is still required before closing it.

  The tenant manager portion is now covered by 23 focused cases: synchronous
  per-tenant count/byte/rate quotas, remove/disable/stop fencing, parallel
  `flushAll()` and stop, post-remove non-recreation, reconfigure-to-enabled
  restart, synchronized config/stats/metrics and retry-sleep isolation.
  Threshold flush failure now returns an explicitly pending accepted event
  rather than masquerading as a rejected admission. The focused buffer and
  tenant-manager targets were linked against the storage-only dependency and
  their registered CTests passed with 38 and 23 cases respectively. Sanitizer
  execution remains unavailable on the current MSVC/vcpkg setup, so runtime
  ASAN/TSAN evidence remains the closure blocker for this synchronization
  slice.
- [x] **P0: Define CDC-to-incremental-view input and replay contract**
  (Target: v2.5.0). `CDCMaterializedViewMaintainer` accepts events explicitly;
  no production `src` caller or feed subscription was found. It owns an
  in-memory `IncrementalViewManager`; its `applyEvent(s)` APIs have no result
  status, and `totalEventsProcessed` counts nonempty input records rather than
  successful per-view updates. It derives the collection from the prefix
  before `:`, ignores event sequence and skips transaction markers. Missing
  `before_snapshot` makes every PUT an INSERT;
  a DELETE without a before snapshot or value has an empty before row.
  Malformed or non-object JSON becomes an empty row, and `applyEvent` returns
  no status while incrementing its processed count for a nonempty collection.
  `OutboxRelay` emits its value without before/after snapshots and currently
  has no production host caller in `src/`. Single HTTP PUT reads its before
  image with `RocksDBWrapper::get()` before the transaction; the handler does
  not distinguish a missing value from an unavailable read and still records
  the event without a snapshot. Single and batch PUT values/after-snapshots
  use the post-encryption entity. Batch validation failures remain per-item;
  executable operations share one transaction, preimages are read with
  `Transaction::readEntityJson` before each mutation, and events are emitted
  only after that transaction commits. The statusless optional preimage still
  cannot explain why a snapshot is absent, and post-commit capture remains
  best-effort. Repeated same-key operations still require an explicit ordered
  before-image contract.
  These are source format/contract risks if a host connects these components,
  not proof of active wiring or a deployed incorrect view.
  With [analytics](../analytics/ROADMAP.md), specify collection/tenant identity,
  before/after encoding and missing/invalid-image behavior; only confirmed
  NotFound may mean an absent prior row, while a read failure must be surfaced
  or represented as explicitly unknown. Define duplicate and out-of-order
  handling, bootstrap, retention gaps and the relationship between view state
  and a durable checkpoint. Do not equate processed counts or last-update time
  with a safe CDC cursor. Require visible failure or a justified rebuild when
  an event cannot be applied, without changing feed delivery promises silently.
  Coordinate source-read and mutation-outcome tests with the
  [server CDC task](../server/ROADMAP.md#in-progress). Test real HTTP and
  outbox event shapes, same-key updates/deletes, injected before-image read
  errors, binary and encrypted fields, malformed and empty rows,
  duplicate/reordered delivery, mixed-success batches and restart; compare
  each view against a source snapshot under a defined consistent handoff.
  Existing `tests/cdc/test_cdc_materialized_view.cpp` constructs synthetic
  events, mostly with sequence zero and JSON snapshots; its malformed-JSON
  case asserts no throw/count, not the queried aggregate.
  Progress (2026-12-23): `CDCMaterializedViewMaintainer` now returns a
  typed, non-discardable `CDCApplyResult`; event and atomic-batch failures
  leave both view state and the replay position unchanged. The contract requires
  persisted nonzero contiguous sequences, rejects duplicate and gapped
  delivery, accepts transaction markers only as sequence-consuming no-op
  records, strictly resolves collection identity from `collection:pk` or
  consistent HTTP/outbox metadata, and fails redacted, malformed, empty,
  non-object, missing, or inconsistent row images explicitly. HTTP producers
  may carry the after image in both `after_snapshot` and `value`; when present
  those encodings must agree. Outbox PUT events identify `INSERT` versus
  `UPDATE` through `metadata.cdc_operation`, so legacy value-only outbox events
  are visibly rejected rather than guessed. WAL replica outbox producers now
  publish that operation discriminator; UPDATE/DELETE still fail replay until
  their producer supplies a before image.
  Progress (2026-12-24): `IncrementalView` and
  `IncrementalViewManager` expose versioned, validated snapshot and restore
  APIs covering the private per-group aggregate state. The canonical
  `CDCMaterializedViewMaintainer` constructor now requires the owning
  `RocksDBWrapper` and a stable state identity; there is no production
  in-memory-only fallback. `CDCMaterializedViewStateStore` writes the
  checksummed view snapshot, tenant/scope identity and exact accepted
  Changefeed sequence as one value through one synchronous durable RocksDB
  transaction. Events are applied to a staged candidate, so confirmed storage
  failure leaves the published view and checkpoint unchanged. An unconfirmed
  synchronous commit poisons the instance until restart, and construction
  restores or rejects the complete recovery unit without silent rebuild.
  Verification (2026-12-24, central Windows Debug build at
  `F:\CopilotSessionBuilds\ThemisDB`): exact affected target
  `module_cdc_test_cdc_materialized_view_focused` built and linked
  successfully. The registered focused CTest
  `test_cdc_materialized_view_cdc_FocusedTests` passed; direct GTest evidence
  ran 22 cases with 21 passes and one skipped worker entry point (the same
  worker is executed by
  `ProcessExitReopensExactRecoveryUnit`). Coverage includes abrupt process exit
  after the synchronous checkpoint commit, reopen with exact aggregate and
  sequence recovery, duplicate and gap rejection, malformed envelope and
  checksummed-but-invalid aggregate corruption, tenant/state identity mismatch,
  all aggregate state families, and confirmed persistence failure with atomic
  batch/checkpoint rollback. This closes the durable state/checkpoint blocker.
  A production feed subscription/host lifecycle owner, including end-to-end
  Changefeed/Outbox-to-maintainer wiring and operational recovery policy,
  remains separate wiring work.
- [x] **P0: Fail closed on WebSocket partition lookup errors**
  (Target: v2.5.0). `CdcWebSocketHandler::pollEvents` now stages candidate
  batches and removes the subscription with an error if a
  partition lookup throws; no event from that failed batch is returned.
  Subscription offsets separate scanned from delivered sequences, so corrupt
  offset reads fail setup and non-owned events cannot authorize an ACK.
  Successful ACK persistence precedes pending-frame removal and offset-commit
  writes use `sync=true` with `disableWAL=false`; equal-sequence retries are
  synchronously rewritten after an uncertain failed commit. Build evidence:
  the Debug targets `module_cdc_test_cdc_consumer_group_focused`,
  `module_cdc_test_cdc_ws_handler_focused`, and
  `module_server_test_cdc_websocket_network_focused` built on
  `F:\CopilotSessionBuilds\ThemisDB`. CTest passed 2/2 focused CDC tests
  (WebSocket 39/39, plus the registered consumer-group run) and 1/1 actual
  HTTP WebSocket network test. Focused coverage includes missing/deleted group,
  malformed offset read, synchronous ACK write failure, non-owned partition,
  out-of-range ACK, backpressure, reconnect, and authorization-preserving
  transport dispatch (`tests/cdc/test_cdc_ws_handler.cpp`,
  `tests/server/test_cdc_websocket_network.cpp`, executed 2026-12-23).

- [~] **P0: Require explicit CDC transport completion evidence**
  (Target: v2.5.0). `CdcDeliveryStage` and `CdcDeliveryResult` now distinguish
  queue admission from explicit provider delivery and consumer acknowledgement.
  `WsTransport::pollAndDeliver()` does not advance subscription cursors on
  provider failure, unavailable feed, overflow or thrown send callbacks.
  SSE queue overflow and delivery-tracker rejection return 503 instead of a
  success-shaped incomplete window. Operator metrics distinguish accepted,
  delivered and acknowledged transport events. On 2026-12-23 the focused
  central CTests `test_cdc_transport_degradation_cdc_FocusedTests`,
  `test_cdc_metrics_cdc_FocusedTests`, `test_cdc_diagnostics_hardening_cdc_FocusedTests`,
  `test_cdc_delivery_tracker_cdc_FocusedTests`, and
  `test_cdc_websocket_network_server_FocusedTests` passed with no CTest
  failures. On 2026-12-26 Kafka automatic publication gained a bounded
  `delivery_timeout_ms`; an accepted broker enqueue without a callback now
  transitions to `Failed`, stops automatic polling and retains the durable
  checkpoint for restart/retry rather than waiting indefinitely. The 17-case
  Kafka focused suite passes, including accepted-with-no-callback timeout.
  Public transport consumers must rebuild for the v2.5 development ABI and
  migrate `WsTransport::SendFn`/`CloseFn` callables to receive the
  session-generation argument; `KafkaProducerConfig` aggregate initializers
  must be reviewed for the inserted `delivery_timeout_ms` field. No runtime
  compatibility callback or dual config path is retained.
  On 2026-12-27 the focused Kafka suite added late-callback-after-timeout
  followed by process-style producer restart: the stale callback cannot advance
  the durable checkpoint, and the restarted producer resumes and confirms the
  same sequence. The WebSocket degradation suite now executes 32 bounded
  remove/re-add cycles with transient send failure before successful delivery;
  each cycle preserves the explicit resume cursor, leaves no active session and
  keeps aggregate accepted/delivered accounting exact. Session generation is
  now part of send/close callbacks and state mutations, so reused IDs cannot
  let stale work advance or erase a replacement session; overflow cleanup and
  synchronous close/reconnect are covered. Kafka's deadline is measured from
  successful queue admission and rejects callbacks arriving after that
  deadline even when delivery is reported from inside a poll. Both focused
  CTests pass. A registered real-RocksDB `cdc_real_transport_soak` now
  replaces the former stub counter soak; its 60-second run uses concurrent
  producers, four live `WsTransport` subscriptions, repeated remove/re-add
  churn, transient send failures and exact per-session sequence reconstruction.
  It asserts both producer threads progressed, reconnect generations strictly
  increased, stale-generation rejection occurred, no successful delivery was
  duplicated, every session reached the complete durable high-watermark and
  no session remained active. Accelerated 5-second and default 60-second runs
  passed. Keep this item open for separate multi-process/process-kill
  execution and the release-duration 24/72-hour soak.
- [x] **P1: Return explicit completion for cross-collection aggregation**
  (Target: v2.5.0). `CrossCollectionStream` now returns typed
  `COMPLETE`/`PARTIAL`/`FAILED` outcomes and deterministic failed-collection
  metadata. Collection lists remain inspectable on partial outcomes, while
  unknown/unreadable aggregation scope is explicitly incomplete and partial
  high-watermarks expose no value. Per-collection reads are bounded by
  `limit+1` for exact `has_more` detection, and the merged result never exceeds
  the requested limit. Timestamp ties remain ordered by collection then
  sequence. Focused coverage includes injected malformed collection data,
  mixed success, wholly unreadable scope, limit lookahead, timestamp ties and
  failed-read recovery
  (`include/cdc/cross_collection_stream.h`,
  `src/cdc/cross_collection_stream.cpp`,
  `tests/cdc/test_cdc_cross_collection_stream.cpp`). No production caller
  exists under `src/`; the helper remains embedding-only and no server path
  claims success from its outcome. Build evidence: the exact target
  `module_cdc_test_cdc_cross_collection_stream_focused` compiled on
  `F:\CopilotSessionBuilds\ThemisDB` on 2026-12-23. The registered CTest
  passed 23/23 GoogleTests after isolating each RocksDB fixture under a unique
  temporary directory and retaining static GoogleTest registration on Windows.
- [~] **P1: Wire Kafka transport and define delivery/restart checkpoint**
  (Target: v2.5.0). `KafkaCDCProducer` now has one owned lifecycle and a
  bounded, single-in-flight polling path. A synchronous RocksDB consumer
  checkpoint is loaded at start and advances only after an acknowledged
  delivery callback and confirmed checkpoint write. Queue admission, failed
  callbacks, corruption, retention-expired progress and checkpoint-ahead-of-feed
  never advance it. Builds without librdkafka expose explicit `Unavailable`;
  the old callback bridge is removed. Evidence (2026-12-24,
  `F:\CopilotSessionBuilds\ThemisDB`): exact target
  `module_cdc_test_cdc_kafka_producer_focused` built; registered CTest and
  direct binary passed 16/16 backend, retry, queue, restart, retention,
  corruption and Debezium tests. Production host construction/start/stop and
  a real-broker crash/restart/failure matrix remain open; a broker
  acknowledgement is not proof of an exactly-once downstream effect.
- [~] **P1: Measure real CDC costs and bounded fan-out**
  (Target: v3.0.0). Benchmark `recordEvent`, replay, outbox relay and
  group/stream consumers on isolated real RocksDB with 1/8/32 writers,
  growing feed/retention sizes, payload and consumer counts recorded.
  Report throughput, p50/p95/p99, memory and relay scan work; agree budgets
  against repeated representative-hardware baselines before optimization.
  Preserve the selected durability, ordering and backpressure guarantees.
  Follow [`BENCHMARK_RUNBOOK.md`](../../docs/performance/BENCHMARK_RUNBOOK.md).
  Progress (2026-12-28): the exact real CDC benchmark targets built, and all
  five registered CTests passed. The retained benchmark output contained 99
  benchmark rows and 44 aggregate entries with no benchmark errors. Separate
  monolithic CDC target validation remains blocked during configure by the
  unrelated `tools/vector_legacy_assessment` target. This run does not
  establish representative-hardware, release-profile, repeated-baseline,
  variance, capacity, or 24/72-hour acceptance evidence.

- [~] validate transport/replay and outbox recovery semantics under process failure (Target: v2.5.0)
- [~] establish representative CDC benchmark baselines; do not treat source thresholds as run results (Target: v2.5.0)
- [~] specify transaction-integrated capture and consistent snapshot/live-stream handoff for the next major contract (Target: v3.0.0)

Focused validation after implementation: configure and build the named
`module_cdc_test_*_focused` targets, then run `ctest --test-dir <build-dir> -R
"test_cdc_(changefeed_sequence_counter|changefeed_core|consumer_group|outbox)_cdc_FocusedTests"
--output-on-failure`. Test registration is not execution evidence. Verify
fixture path ownership before running any test in a shared environment.

## Planned Features

### v2.5.0 — compatible reliability and evidence release

Scope: harden the current at-least-once contract without silently changing public delivery semantics. Estimates are engineering effort, not calendar commitments; total 8–12 person-weeks.

#### Wave 1 — Recovery and contract closure (P0; 3–4 person-weeks)
- **Goal:** prove bounded, non-silent recovery semantics for the current feed, consumer-group, DLQ, and outbox behavior.
- **Tasks:**
  - [ ] Specify crash windows for relay append/state update, ack persistence, retry, and DLQ promotion (Target: v2.5.0 Wave 1).
  - [ ] Make relay retries detect/reconcile an already-published record or explicitly document detectable duplicates (Target: v2.5.0 Wave 1).
  - [ ] Test restart/reopen and failed database writes; document the at-least-once and application/sink-idempotency requirements (Target: v2.5.0 Wave 1).
- **Dependencies:** `cdc_delivery_contract.h`; current outbox, delivery tracker, replay, and degradation tests.
- **Risk / trade-off:** durable deduplication can add storage and write amplification; avoid claiming exactly-once effects across independently committed systems.
- **Success metric:** every injected crash point yields no silent committed-outbox loss; any duplicate has a stable correlation identity and is observable; no ack advances before its offset is durable.
- **Validation:** deterministic fault-injection/reopen tests for `test_cdc_outbox`, `test_cdc_replay_ack_hardening`, `test_cdc_transport_degradation`, and `test_cdc_delivery_tracker`; verify all focused CDC CTest cases.

#### Wave 2 — Bounded scale, tenant isolation, and operator usability (P1; 2–3 person-weeks)
- **Goal:** demonstrate predictable resource use and tenant/consumer isolation under mixed streams and degraded transports.
- **Tasks:**
  - [ ] Add long-running mixed-tenant tests for buffer limits, pending delivery, retention/redaction, consumer churn, reconnect, and DLQ saturation (Target: v2.5.0 Wave 2).
  - [ ] Expose lag, sequence watermarks, retry count, and backlog remediation through admin/metrics/runbook surfaces (Target: v2.5.0 Wave 2).
  - [ ] Document deployment and feature-flag prerequisites (Target: v2.5.0 Wave 2).
- **Dependencies:** Wave 1 recovery invariants; existing tenant buffer, admin, metrics, auth, retention, redaction, and runbook surfaces.
- **Risk / trade-off:** more dimensions in labels/metrics can raise cardinality and memory cost; set bounded label policy and test it.
- **Success metric:** zero cross-tenant event/ack visibility in the test matrix; backlog and memory remain within configured bounds through a 24-hour soak; each injected failure maps to a documented diagnostic and operator action.
- **Validation:** seeded tenant isolation/fault tests, 24-hour soak with bounded-memory assertions, restart and degradation matrix, security review of authorization and redaction paths.

#### Wave 3 — Release-profile benchmark and acceptance gate (P1; 3–5 person-weeks)
- **Goal:** replace benchmark-presence claims with reproducible release evidence for capture, listing, delivery, replay, and fan-out.
- **Tasks:**
  - [x] Run all three registered CDC benchmark targets and record build/run success separately (Target: v2.5.0 Wave 3). Evidence (2026-12-28): exact targets built and 5/5 registered CTests passed; benchmark output contained 99 rows and 44 aggregate entries without benchmark errors. Monolithic validation is separately blocked by unrelated `tools/vector_legacy_assessment`.
  - [ ] Add missing record/list cases if needed and a true concurrent-consumer case (Target: v2.5.0 Wave 3).
  - [ ] Report workload size, payload, hardware, RocksDB configuration, build profile, repetitions, p50/p95/p99, throughput, and variance; freeze the baseline only after repeatable runs (Target: v2.5.0 Wave 3).
- **Dependencies:** Wave 1–2 semantics are stable; `THEMIS_BUILD_BENCHMARKS=ON`; representative runner and retained benchmark artifacts.
- **Risk / trade-off:** host and RocksDB variance can obscure regressions; use same-runner comparisons and do not promote absolute thresholds as universal SLOs.
- **Success metric:** all required CDC cases have artifacts; existing GATE-CDC-01..06 thresholds are met on the designated runner and repeated-run coefficient of variation is ≤5%; no >10% regression versus the accepted baseline.
- **Validation:** `bench_cdc_pipeline`, `bench_cdc_delivery_gates`, and `bench_changefeed_throughput`; compare at least five runs on the same release profile; CI artifact and manifest review. Thresholds remain expectations until this evidence exists.

### v3.0.0 — integrated capture and scalable CDC contract

Scope: strategic major-version work. Breaking API/format changes are allowed only with an approved migration plan. Estimates total 18–28 person-weeks, excluding cross-module storage/transaction integration and production qualification.

#### Wave 4 — Commit-integrated capture and snapshot/live handoff (P0; 6–9 person-weeks)
- **Goal:** provide a supported way to couple committed database mutations to CDC and bootstrap/rebuild consumers without a gap between snapshot and live events.
- **Tasks:**
  - [ ] Design a storage/transaction commit integration contract (Target: v3.0.0 Wave 4).
  - [ ] Define source position, transaction boundary, and event identity (Target: v3.0.0 Wave 4).
  - [ ] Implement bounded chunked snapshot plus log/live interleaving with explicit watermarks (Target: v3.0.0 Wave 4).
  - [ ] Specify retention-expiry and restart/resume behavior (Target: v3.0.0 Wave 4).
- **Dependencies:** transaction/storage owners approve hook and ownership boundaries; Wave 1 defines duplicate/recovery semantics.
- **Risk / trade-off:** storage engine coupling and snapshot read load; a generic hook may not cover all mutation paths. Keep app-driven recording explicit where atomic integration is unavailable.
- **Success metric:** across randomized concurrent write/snapshot/restart tests, every committed mutation is represented and no stale snapshot row overwrites a newer change; measured source write-latency impact remains within an agreed, documented budget.
- **Validation:** model-check the watermark/offset state machine (TLA+/equivalent), property-based interleaving tests, kill/restart tests, snapshot load and write-latency benchmarks.

#### Wave 5 — Versioned event/schema and transport protocol (P1; 5–8 person-weeks)
- **Goal:** make event schema, source position, partition/order scope, tenant identity, and transport capabilities explicit and evolvable.
- **Tasks:**
  - [ ] Define a versioned event envelope and compatibility rules (Target: v3.0.0 Wave 5).
  - [ ] Connect schema registry/evolution interfaces to publish/consume paths (Target: v3.0.0 Wave 5).
  - [ ] Specify partition key and ordering scope; version public contracts and transport capability negotiation (Target: v3.0.0 Wave 5).
  - [ ] Provide v2.x-to-v3.0 migration/conversion guidance (Target: v3.0.0 Wave 5).
- **Dependencies:** Wave 4 event identity and source position; Kafka/WebSocket adapter owners and schema governance.
- **Risk / trade-off:** richer envelopes increase serialized bytes and can fracture consumer compatibility; preserve a documented compatibility reader or provide a one-time migration path, not an indefinite hidden legacy fallback.
- **Success metric:** producer/consumer compatibility matrix passes for all supported schema transitions; malformed, unknown-version, and unauthorized tenant events fail closed; event-envelope overhead and p99 remain within approved Wave 3 baseline budgets.
- **Validation:** cross-version contract tests, schema evolution/rollback tests, transport parity tests with optional adapters both enabled and disabled, security/privacy review.

#### Wave 6 — Distributed operations, compliance, and production qualification (P1; 7–11 person-weeks)
- **Goal:** qualify CDC for sustained multi-tenant, multi-transport deployments with auditable recovery and operator controls.
- **Tasks:**
  - [ ] Define supported failover/partition behavior and durable consumer ownership (Target: v3.0.0 Wave 6).
  - [ ] Add end-to-end idempotent consumer/ack integration (Target: v3.0.0 Wave 6).
  - [ ] Make retention and erasure propagation boundaries explicit for source, feed, DLQ, and downstream copies (Target: v3.0.0 Wave 6).
  - [ ] Add tracing/lag SLOs, alert thresholds, remediation runbooks, and chaos/soak suites (Target: v3.0.0 Wave 6).
- **Dependencies:** Waves 4–5; deployment-level identity/authorization, telemetry, and compliance owners.
- **Risk / trade-off:** distributed coordination increases latency and operational complexity; guarantee only scoped ordering/atomicity, not global exactly-once outcomes without a transactional sink.
- **Success metric:** 72-hour mixed-load soak and fault campaign completes with zero silent event loss, zero cross-tenant access, bounded backlog/memory, and successful resume within the agreed recovery-time objective; all alerts map to runbook actions.
- **Validation:** multi-node failover/network partition and process-kill tests, sink idempotency tests, privacy/retention evidence review, 72-hour soak, representative-hardware p95/p99/throughput and capacity reports, release/security sign-off.

## Research and Gap Analysis

The following work informs design choices; it does not demonstrate that the cited capabilities are implemented in ThemisDB:

| Finding | Current CDC evidence | Roadmap implication |
|---|---|---|
| Log-based CDC lowers dual-write coupling, but initial state and ongoing log capture need a consistent handoff. DBLog uses watermarks to interleave chunked reads with log events. | ThemisDB has sequence-based feed and replay but no source-integrated snapshot/live handoff contract. | Wave 4 introduces explicit source positions, chunk/watermark handoff, restart semantics, and model-checked state transitions. |
| The outbox pattern atomically records intent with application data, while downstream publication still requires retries and idempotent handling. | `OutboxWriter` accepts the caller's RocksDB transaction; `OutboxRelay` forwards to `Changefeed` and updates the outbox record separately. | Wave 1 addresses publish/state crash windows; delivery remains at-least-once unless an end-to-end transactional sink is present. |
| Delivery guarantees are boundary-specific: Kafka idempotence/transactions do not make an arbitrary external sink exactly-once. | `cdc_delivery_contract.h` states at-least-once delivery and explicit ack; application-level side effects are outside that contract. | Keep exactly-once effect claims out of v2.5. Define scope, event identity, and sink idempotency in v3.0. |
| A CDC service is useful for downstream synchronization, caches/search/indexes, analytics and event-driven services, but deployment integration and operational controls determine usability. | Current APIs cover record/list, replay, groups, optional transports, outbox, schema interfaces, admin and redaction. Host applications currently initiate event recording. | Wave 2 improves operator and tenant usability; Waves 4–6 close source-integration, protocol, and operations gaps. |
| Performance comparisons require fixed workload and environment metadata, repeated runs, and tail-latency distributions; a benchmark source or threshold is not performance evidence. | Three CDC benchmark sources now have fresh bounded build/run evidence, but no accepted representative-hardware release baseline. | Wave 3 retains repeated same-runner, release-profile and variance acceptance before thresholds are adopted. |

### Research references

1. Andreakis & Papapanagiotou, [“DBLog: A Watermark Based Change-Data-Capture Framework”](https://arxiv.org/abs/2010.12597), 2020. Research basis for Wave 4's chunked snapshot/log watermark handoff.
2. Andreakis, [“A Theoretical Study of DBLog: Certified Virtual Cuts for a Snapshot-Equivalent Replay of Live Databases”](https://arxiv.org/abs/2605.31475), 2026 preprint. Formal treatment of snapshot/log interleaving; use as design input, not as proof of this module's correctness.
3. [Debezium Outbox Event Router documentation](https://debezium.io/documentation/reference/stable/transformations/outbox-event-router.html). Engineering reference for transactional outbox event routing and schema/payload conventions.
4. [Apache Kafka delivery semantics](https://kafka.apache.org/documentation/#semantics). Boundary-specific at-most-once, at-least-once, and transactional processing guidance; does not establish exactly-once effects in arbitrary external systems.
5. Kleppmann, *Designing Data-Intensive Applications*, 2017, chapters 11–12; already catalogued for `src/cdc/` in [`research/implementation_influence/README.md`](../../research/implementation_influence/README.md). Background on log-derived data integration and distributed processing trade-offs.

## Open Assumptions and Evidence Gaps

- Release dates and approved feature scope for v2.5.0 and v3.0.0 are not specified; the person-week estimates are planning ranges, not commitments.
- A fresh real CDC benchmark run completed without benchmark errors, but no accepted representative-hardware, production-workload, repeated-run or release-profile baseline was verified. Existing p99 thresholds remain declared gates.
- Monolithic CDC target validation remains blocked by the unrelated `tools/vector_legacy_assessment` configure dependency; exact focused targets are not evidence that the monolithic target is available.
- The scope of transaction/storage integration, available commit hooks, and host mutation coverage must be confirmed with those module owners before Wave 4 is scheduled.
- It is unknown whether deployments rely on relay duplicates, exact ordering across transports, or retention/redaction of already-exported events; migration and compliance requirements need operator input.
- Kafka and WebSocket are optional build features; CI must test both enabled and disabled configurations where supported.

## Implementation Phases

### Phase 1: Design / API Contract
- [x] freeze CDC capture/delivery/replay contracts for active major line (Target: Q3 2026)
  - Evidence: `include/cdc/cdc_delivery_contract.h` — §1 sequence constraints, §2 at-least-once delivery, §3 replay session state machine, §4 transport failure classes, §5 fail-closed policy, §6 consumer-group partition rules, §7 diagnostic observability obligations.
- [x] define explicit error taxonomy for transport, replay, and admin failure classes (Target: Q3 2026)
  - Evidence: `CdcTransportFailureClass` enum (Transient/BackendUnreachable/AuthFailure/PayloadInvalid/BackpressureRequired/DuplicateEvent/InternalError) in `cdc_delivery_contract.h`; `isCdcFailClosedClass()` predicate for uniform policy application.

### Phase 2: Core Implementation
- [~] harden capture buffer, transport, and consumer-group internals (Target: Q4 2026)
  - Fresh focused buffer, DLQ, and outbox execution passed 3/3 on 2026-12-28. Sustained multi-tenant/transport load, sanitizer, 24/72-hour soak, cross-process deployment and representative-hardware evidence remain open.
- [ ] align DLQ/outbox behavior to bounded runtime contracts across feature flags (Target: Q4 2026)

### Phase 3: Error Handling and Edge Cases
- [~] standardize fail-closed behavior for malformed events and degraded transport states (Target: Q4 2026)
  - Existing source evidence: `isCdcFailClosedClass()` in `cdc_delivery_contract.h` §5 and selected TRD-07/08 cases. `listEvents` currently skips malformed events and the buffer has unresolved failure paths described above; contract definition is not proof of end-to-end enforcement.
- [x] unify diagnostics across replay, acknowledgement, and redelivery failure classes (Target: Q4 2026)
  - Evidence: DGH-01..08 in `tests/cdc/test_cdc_diagnostics_hardening.cpp` validate `CDCAdmin::healthCheck()`, `getDiagnostics()`, `LatencyHistogram` percentile monotonicity, `CDCMetrics` atomic counters, `DeliveryTracker::getAllStats()`, and JSON serialisation for all diagnostic surfaces.

### Phase 4: Tests
- [x] expand focused regressions for stream integrity, lag, and redelivery edge scenarios (Target: Q4 2026)
  - Evidence: RAH-01..08 in `tests/cdc/test_cdc_replay_ack_hardening.cpp` cover: `InMemoryReplayController` sequence ordering, session drain, cancel state machine, `Changefeed::listEvents` from/to sequence bounds, `acknowledgeUpTo` cumulative ack, large-timeout hold semantics, `totalSessionsCreated` counter.
- [x] extend deterministic fixture coverage for transport/backend permutation matrixes (Target: Q4 2026)
  - Evidence: TRD-01..08 in `tests/cdc/test_cdc_transport_degradation.cpp` — all tests use a seeded, deterministic RocksDB fixture; partition assignments validated as stateless and gap-free across key space.

### Phase 5: Performance and Hardening
- [x] lock benchmark-backed release gates for CDC capture/delivery hot paths (Target: Q4 2026)
  - Evidence: `benchmarks/cdc/bench_cdc_delivery_gates.cpp` defines GATE-CDC-01..06 with documented p99 thresholds: CDG-01 trackDelivery ≤500 µs, CDG-02 acknowledge ≤10 µs, CDG-03 acknowledgeUpTo ≤200 µs, CDG-04 createGroup/deleteGroup ≤1 ms, CDG-05 fetchEventsAtLeastOnce ≤5 ms, CDG-06 replay drain ≤5 ms.
- [~] validate p95/p99 and throughput behavior against release baselines (Target: Q4 2026) — Fresh bounded execution passed on 2026-12-28, but representative-hardware and approved release baselines remain open.

### Phase 6: Documentation and Acceptance
- [x] core CDC module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries
- [x] release-gate benchmark thresholds documented in PERFORMANCE_EXPECTATIONS.md (2026-08-07)
- [~] production-readiness evidence checklist — bounded implementation, test and benchmark deliverables exist; representative-hardware, sustained, sanitizer, cross-process/deployment and release gates remain open.

## Production Readiness Checklist

- [x] core CDC surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] CDC delivery/transport/replay contract frozen in `include/cdc/cdc_delivery_contract.h`
- [x] Phase 1 (API contract) — complete: contract header + error taxonomy delivered
- [x] Phase 3 (Error handling) — complete: fail-closed predicate + diagnostics tests delivered
- [x] Phase 4 (Tests) — complete: TRD-01..08 + RAH-01..08 + DGH-01..08 focused tests delivered
- [~] Phase 5 (Benchmarks) — GATE-CDC-01..06 sources and fresh bounded execution delivered; representative-hardware release-baseline acceptance remains open.
- [ ] Phase 2 DLQ/outbox hardening (bounded runtime contracts) pending
- [~] Phase 5 p95/p99 release-baseline validation — historical and 2026-12-28 bounded runs exist, but the approved representative-hardware release baseline remains open.

## Module Evidence & Validation (2026-07-27)

### Implementation Deliverables (2026-07-27)

**Phase 1 — Contract:**
- `include/cdc/cdc_delivery_contract.h` — frozen v1.x CDC delivery/transport/replay contract.
  - §1 sequence constraints (kMaxEventSequence, kMaxEventKeyBytes, kMaxEventValueBytes)
  - §2 at-least-once delivery semantics (kDefaultAckTimeout, kDefaultMaxPendingPerConsumer)
  - §3 replay session state-machine contract (terminal Done/Cancelled states)
  - §4 CdcTransportFailureClass enum (7 canonical failure classes)
  - §5 fail-closed predicate `isCdcFailClosedClass()`
  - §6 consumer-group partition consistency rules (kMaxConsumerGroupSize)
  - §7 diagnostic observability obligations (kConsumerLagWarningThreshold)

**Phase 2/3 — Hardening Tests:**
- `tests/cdc/test_cdc_transport_degradation.cpp` — TRD-01..08 fault-matrix tests.
- `tests/cdc/test_cdc_replay_ack_hardening.cpp` — RAH-01..08 replay/ack permutation tests.
- `tests/cdc/test_cdc_diagnostics_hardening.cpp` — DGH-01..08 diagnostics consistency tests.

**Phase 5 — Benchmarks:**
- `benchmarks/cdc/bench_cdc_delivery_gates.cpp` — CDG-01..06 with GATE-CDC-01..06 thresholds.

### Build / Test Evidence

- Last source-verified focused evidence (from module status snapshot): `windows-release` build target `module_cdc_test_cdc_admin_focused.exe`; execution `module_cdc_test_cdc_admin_focused.exe --gtest_brief=1`; result PASS (20 tests), validated 2026-07-18.
- Current-session validation attempt: `cmake --preset community-release` on Linux host.
- Result: configure blocked by missing RocksDB dependency (`librocksdb-dev` or `vcpkg` rocksdb), so focused CDC build/test execution could not be re-run in this sandbox session.
- Justified evidence gap: module test result was not reproducible locally due environment dependency; new tests follow the same fixture pattern as `test_cdc_admin.cpp` (RocksDB TransactionDB + Changefeed) and use only interfaces verified by the existing passing test suite.

## Issue #5633 Status Transitions (2026-07-27)

- [x] Open priorities revalidated and synchronized against `src/cdc/ROADMAP.md`.
- [x] Future-enhancement focus points synchronized against `src/cdc/FUTURE_ENHANCEMENTS.md`.
- [x] Evidence refreshed with explicit build/test validation note and environment blocker.
- [~] Parent epic task check + final label transitions pending maintainer issue workflow actions.

## Known Issues and Limitations

- behavior remains capability-dependent on enabled transports and deployment topology.
- selected delivery and transport-degradation edges require continued hardening.
- benchmark depth requires continued expansion for selected CDC pathways.

## Breaking Changes

No breaking CDC-module contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `cdc`
- [ ] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027)
- [~] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027)
- [ ] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [ ] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [ ] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027)
- [ ] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
