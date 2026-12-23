---
Author: ThemisDB Contributors
Created: 2026-05-31
Last Updated: 2026-12-19
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References:
  - AUDIT.md
  - README.md
  - ../../include/replication/replication_manager.h
  - ../../include/replication/raft_v2.h
  - ../../include/replication/logical_replication.h
  - ../../include/replication/replication_slot.h
  - ../../include/replication/async_wal_shipper.h
  - ../../src/sharding/ARCHITECTURE.md
  - ../../docs/en/sharding/RAID_SHARD_REFERENCING_ARCHITECTURE.md
  - ../../src/main_server.cpp
  - ../../src/sharding/entity_wal_outbox.cpp
  - ../../src/sharding/mtls_client.cpp
  - ../../src/sharding/wal_applier.cpp
  - ../../src/sharding/wal_manager.cpp
  - ../../src/sharding/wal_shipper.cpp
  - ../../src/server/wal_api_handler.cpp
  - ../../src/server/wal_grpc_service.cpp
  - ../../src/replication/
  - ../../tests/replication/
  - ../../tests/wal/test_entity_wal_outbox.cpp
  - ../../tests/wal/test_wal_http_transport.cpp
  - ../../tests/wal/test_wal_manager.cpp
  - ../../tests/wal/test_wal_replica_apply.cpp
  - ../../tests/CMakeLists.txt

  - ../../tests/test_replication_ha.cpp
  - ../../benchmarks/replication/
  - ../../research/stand_der_technik/2026_q1_landscape.md
  - ../../research/implementation_influence/by_module.md
Related_Issue: "#7446"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Replication Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->

## Current Status

The repository contains replication APIs and implementation components, but the reviewed
inventory does not establish a fully integrated, end-to-end production replication
topology. The audit counts 18 public headers and 13 implementation `.cpp` files and
records unresolved wiring/configuration questions. `AsyncWalShipper` has no
default transport handler and never counts an unhandled dequeue as shipped; lag
evaluation requires caller action and does not establish automatic failover.
Current tests and benchmarks include mocks, in-process stubs, or simulated
paths, so they are not by themselves evidence of durable network transport, production
multi-writer correctness, or release performance.

The plan therefore treats **v2.5.0** as integration, durability, and release-evidence
closure, and **v3.0.0** as a separate strategic consistency, scale, and operations
program. Neither release is declared production-ready by this roadmap. Peer
authentication/TLS, RPO/RTO, supported topology, and runtime integration remain open
assumptions requiring explicit decisions and evidence.

### Cross-layer transaction and replication boundary

Per-shard Raft, a cross-shard 2PC/3PC coordinator, and WAL/segment shipping are
separate component contracts. This roadmap does not claim that a coordinator
decision is itself Raft-replicated or automatically replayed after a leader
change. Nor does current evidence establish the end-to-end ordering
“file block durably stored on two replicas → 2PC/3PC decision committed →
client ACK.” A durable local WAL append, a shard-level quorum, a participant
ACK, or a batch enqueue is not by itself proof of that combined sequence.
Production support requires an integrated multi-process transport/recovery
test that checks persisted block contents and coordinator decision recovery at
the relevant crash and leader-change boundaries. Until then, treat the RAID-1
coordination flow as an architecture target and consult the
[sharding architecture evidence boundary](../sharding/ARCHITECTURE.md) and
[RAID coordination guide](../../docs/en/sharding/RAID_SHARD_REFERENCING_ARCHITECTURE.md).

## Planned Features

- [ ] Align replication entries, terms, CDC and consumer retention with the
  [unified Themis WAL program](../../ROADMAP.md#unified-themis-wal-program-planned-2026-12-01)
  (Target: v3.0.0). Preserve durable sequence and term semantics and test
  lagging-consumer recovery before changing journal ownership.

### RocksDB-to-replica integration boundary (source review 2026-11-30)

- [ ] **RPL-01 — Bind entity concern to verified follower outcome** (P0,
  Target: v2.5.0). Owners: replication and server/sharding maintainers;
  [`entity_api_handler.cpp`](../server/entity_api_handler.cpp),
  [`wal_shipper.cpp`](../sharding/wal_shipper.cpp),
  [`replication_coordinator.cpp`](../sharding/replication_coordinator.cpp),
  [`wal_api_handler.cpp`](../server/wal_api_handler.cpp). Replace the current
  disconnected response/wait contract with a concrete authenticated follower
  identity, source epoch/LSN and explicitly selected persisted/applied ACK.
  Never silently downgrade a requested non-ONE concern; define timeout as
  potentially committed locally and specify safe retry/idempotency. Validate
  transport configuration and supported compressed wire encodings end to end.
  - Acceptance also proves stream membership is one-to-one with eligible
    replicas: reject duplicate identities, reconcile add/remove and leadership
    transitions deterministically, and ensure removed replicas never
    contribute ACKs or retention progress. Repeated start/stop must not spawn
    duplicate workers or terminate; shutdown waits for owned workers and
    exposes a defined result. Honor the stop timeout or remove the misleading
    timeout parameter, and document whether restart after stop is supported.
  - Acceptance: real multi-process tests cover absent/disabled transport,
    duplicate, unknown, early and late ACKs, out-of-order batches, unavailable
    replicas, authentication/codec failure, timeout and restart at append,
    follower persistence and client response. One replica counts once per
    eligible write; no local append, queue acceptance or HTTP acceptance alone
    satisfies a durable quorum. Configurable timeout and pending/ACK/timeout
    metrics are observable. Coordinate the
    [sharding write-concern gate](../sharding/ROADMAP.md); no shared WAL is assumed.
  - **Local implementation progress (2026-12-16):** concern waiting now accepts
    only structured ACK evidence naming the configured follower, source
    primary, nonzero source epoch, applied outcome and applied LSN. HTTP apply
    echoes the configured local shard identity and rejects missing/mismatched
    identity; stale epochs, generic acceptance and malformed responses do not
    count. Duplicate identities are rejected and Zstd/LZ4 wire responses are
    decoded through the selected codec. Focused duplicate/concurrent/stale
    evidence tests are registered. Freshly registered replicas remain
    unhealthy until a positive mTLS health response is observed. When
    `replication.shipper_enabled=true`, startup fails if no valid replica is
    ready or the shipper cannot enter its running state. Multi-process mTLS
    identity and restart coverage remains open before this item can be closed.
  - Readiness hardening (2026-12-19): the mTLS client is ready only after SSL
    context initialization succeeds and certificate, key and CA paths are
    present. A configured production replica then becomes healthy only after
    the protected `/api/v1/wal/capabilities` request succeeds with the exact
    replica ID, expected primary/source ID, the configured positive source
    epoch and advertised `entity-v1` plus `graph-v1` support. The sender requires and sends the
    configured `Authorization` header on both capabilities and apply requests.
  - Partial implementation (2026-12-14): the separate sharding
    `ReplicationCoordinator` now consumes the sender's post-persistence
    replica ID and exact ACK LSN. It deduplicates replica identities, lets a
    durable batch tail satisfy all covered pending LSNs, seeds persisted
    eligible cursors to close registration races, and never downgrades a
    disabled/missing or capacity-insufficient stronger concern. The entity
    HTTP path returns 503 for an unavailable stronger concern. Observer
    invocation is outside `replicas_mutex_` and the coordinator clears it
    during destruction.
  - Local integration evidence (2026-12-14, Windows Debug): the real
    `WALShipper`/`MTLSClient` completed a peer-certificate-authenticated loopback
    HTTPS exchange with a Boost.Asio TLS server and routed both requests through
    the production WAL HTTP handler, applier and RocksDB. A one-time second-entry
    failure produced a 500 after the prefix; the automatic shipping-loop retry
    received the exact 200 ACK, persisted the tail cursor, and produced one
    confirmed batch with no duplicate user mutation. The focused write-concern
    extension additionally requires the coordinator to complete two pending
    LSN waits from that one exact durable batch-tail ACK. This closes only the
    local callback/mTLS retry proof; multi-process transport/recovery,
    topology transitions, unknown/removed identity reconciliation, and
    distinct-replica quorum acceptance remain open.
- [~] **RPL-02 — Preserve entity representation through follower apply**
  (P0, Target: v2.5.0). Owners: server, index and replication maintainers;
  [`main_server.cpp`](../main_server.cpp),
  [`entity_api_handler.cpp`](../server/entity_api_handler.cpp),
  [`wal_applier.cpp`](../sharding/wal_applier.cpp). Select a versioned,
  canonical post-encryption entity operation and direct apply owner; preserve
  primary key, entity bytes and indexes rather than treating raw `table:pk`
  and JSON-dumped original blob as the primary storage representation. Bind
  source identity and apply progress atomically to the data or provide an
  equivalent crash-safe protocol; never mark failed data application successful.
  - Partial implementation: the current HTTP and gRPC receivers require and bind a
    non-empty `primary_id`; its raw data mutation, versioned exact-identity
    marker and versioned source cursor commit in one synchronous-WAL RocksDB
    transaction. Startup recovers this singleton source/cursor and fails on
    corrupt, ambiguous, multi-source, incomplete or old marker state. This does
    establish versioned `entity-v1` equivalence: the receiver runs
    `SecondaryIndexManager::put` in the same durable RocksDB transaction as
    data, exact marker and cursor, and a unique-index failure rolls all three
    back. The keyed HTTP DELETE path emits the same representation without an
    entity body. Every executable entity PUT, DELETE and canonical batch
    operation stages a versioned pending record in the same RocksDB transaction
    as the local entity/index/OCC write when the production relay is active,
    including `ONE`. The exact mutation/outbox match binds operation type,
    collection, primary key, OCC version and body; savepoint rollback restores
    the coverage state. A serialized relay publishes in operation order,
    transitions pending state to published in one synchronous-WAL RocksDB
    transaction and exposes only the final tail to the concern coordinator.
    `ONE` is local durable external-WAL publish; it requires no remote
    coordinator. Stronger concerns require ready replicas and exact applied
    ACKs. Stable operation IDs let startup reuse the exact external WAL LSN after a
    crash between append and published-state transition. A successful receiver
    tail ACK therefore confirms
    the sequential prefix, while a prefix append leaves an explicit 503
    indeterminate outcome. Validation-only batches do not append or wait. A stronger-concern unavailability,
    append failure or wait failure returns 503 with the primary batch already
    committed. The receiver stages its local CDC outbox record in the same
    durable transaction as entity/index/OCC/marker/cursor state; exact replay
    is recognized before that transaction, so it does not duplicate the CDC
    record. A bounded GraphIndex profile now uses the same source-aware
    authority: exact `graph-v1` node/edge data, adjacency, local CDC outbox,
    marker and cursor commit in one RocksDB transaction; optional complete
    graph batches are all-or-none. Primary graph edge POST/DELETE uses one
    transaction-owned graph capability and the shared logical-WAL outbox.
    Exact replay and source epoch are checked before mutation. This is bounded
    sender/receiver evidence for canonical entity+configured-secondary-index
    and GraphIndex+adjacency+CDC profiles; it is not PropertyGraph,
    vector/geo, graph-process-crash or multi-process network E2E equivalence. Receiver
    ingress no longer appends to a separate replica `WALManager`: the
    entity/index/OCC/CDC-outbox/marker/cursor RocksDB transaction is the sole
    authority, while RocksDB's own WAL remains enabled. The process-local `WALManager` stays
    available to the endpoint and leader-side sender; receiver replay from it
    is explicitly unsupported.
  - Ingress hardening (2026-12-15): HTTP and gRPC generic Apply require a
    non-empty source, canonical `segment/offset` LSN text at or after `1/1`,
    known WAL type values and an exact versioned representation. Only
    INSERT/UPDATE/DELETE with `entity-v1`, `graph-v1` or `raw-kv-v1` continue to semantic
    apply; controls, unknown values, malformed graph payloads, malformed
    fields and empty collection/key/source identities fail before callback
    invocation. The previous unrepresented raw `key,value` transport is
    intentionally rejected without a legacy fallback.
  - Acceptance: compare primary and follower entity/index reads for inserts,
    updates, deletes, encrypted fields and multiple source identities. Inject
    WAL, data and marker failures, duplicate delivery, partial batches and
    crashes at every apply/marker boundary; restart yields one correct
    effect and cannot acknowledge an unapplied record. No new compatibility
    path or global wrapper is implied.
- [~] **RPL-03 — Make sequence and logical-consumer progress exact** (P1,
  Target: v2.5.0). Owners: replication maintainers;
  [`replication_manager.cpp`](replication_manager.cpp) and
  [`logical_replication.cpp`](logical_replication.cpp). Deliver the exact
  durable assigned sequence/term and record to listeners, specify listener
  registration, snapshot handoff, bounded buffering, acknowledgement and
  restart replay without using a sampled concurrent tail. Distinguish a local
  append, notification, consumer ACK and any remote ACK. Establish actual
  production ingress/bootstrap or explicitly keep this surface unsupported.
  - Completed scope (2026-12-15): `ReplicationManager` publishes the exact
    durable assigned record (sequence, term, payload and checksum), rather
    than the caller's pre-assignment entry. Listener registration and removal
    are synchronized; callbacks run from an owned `shared_ptr` snapshot.
    Additions after snapshot do not receive the in-flight event, while removals
    do not cancel a callback already included in that snapshot.
    `LogicalReplicationManager` rejects unassigned sequence-zero listener
    records and carries the assigned term into `LogicalChange`.
    Focused local tests cover caller-supplied identity override and the
    add/remove notification boundary. Production publication ordering is
    serialized through the local manager.
  - Remaining scope: durable/bounded logical-consumer acknowledgement and
    replay after `readChanges()`, restart handoff, retention progress and
    supported production ingress.
  - Acceptance also proves concurrent listener registration/removal and
    notification are race-free, callbacks remain alive for their invocation,
    and notifications use a defined listener snapshot boundary. Exercise the
    path under ThreadSanitizer.
  - Acceptance: concurrent appends and delayed callbacks retain one-to-one
    sequence/payload identity, including caller-supplied sequence; crash before
    and after read/advance, slot restart, overflow and snapshot overlap have
    explicit tested no-silent-gap/duplicate behavior. Buffer and retry limits
    are configurable and observable.
- [ ] **RPL-04 — Close retained-range and shipping recovery gaps** (P1,
  Target: v2.5.0). Owners: replication and storage/sharding maintainers;
  [`replication_manager.cpp`](replication_manager.cpp),
  [`async_wal_shipper.cpp`](async_wal_shipper.cpp),
  [`wal_manager.cpp`](../sharding/wal_manager.cpp),
  [`wal_shipper.cpp`](../sharding/wal_shipper.cpp), and
  [`wal_applier.cpp`](../sharding/wal_applier.cpp). Connect consumer/replica
  progress to a declared retention policy, detect missing ranges and recover
  from durable history or an explicit snapshot; do not silently jump to a
  cache tail. Define persisted per-peer progress, duplicate/partial-batch
  replay, bounded retry and queue ownership; gate a no-op handler from any
  supported delivery claim.
  - Acceptance: force in-memory eviction while offline, disk retention
    exhaustion, strict-applier bootstrap of the first `1/1` source LSN from
    `0/0`, queue saturation, handler failure, blocked callbacks, partial
    apply, duplicate redelivery, restart and replica reconnection. Recovery
    either restores contiguous correct state or reports an actionable gap
    without advancing durable ACK; limits, retained-range head, lag, retries
    and rejected/dropped work are configurable or observable as appropriate.
    Run real process/transport fault tests with captured artifacts; no
    benchmark or current runtime pass is claimed.
  - Partial implementation (2026-12-14): the sharding `WALShipper` now
    persists and recovers its exact confirmed ACK cursor per
    `(primary_id, replica_id)` and halts on corrupt or mismatched state. It
    publishes each exact batch tail atomically before updating the RAM cursor
    or success statistics; persistence failure leaves the prior cursor so the
    idempotent receiver redelivers the batch. This is sender-state recovery,
    not a transport, topology, retention, mTLS, quorum, or process-crash
    completion claim. A direct HTTP/RocksDB test also proves partial-batch
    retry: after the first entry and its marker commit, a one-shot failure of
    the second entry returns 500; redelivery of the same full batch rechecks
    the exact first marker, commits only the missing suffix, advances the
    receiver cursor to the batch tail and returns the exact ACK. This does not
    prove network retry scheduling or multi-process crash points.
  - Entity-batch update (2026-12-15): identified `entity-v1` operations from
    one primary transaction are transported as a complete group. If the
    group exceeds the configured entry or byte limit, the shipper stalls
    without acknowledging a prefix. Complete groups use an atomic
    source-aware receiver transaction, so a failure in a later operation
    leaves no entity/index/OCC/CDC-outbox/marker/cursor prefix. Raw and mixed legacy batches
    remain sequential; the direct raw partial-retry evidence above is retained
    as compatibility coverage.
  - Recovery update (2026-12-16): real Windows child termination now covers the
    entity outbox before external WAL append and after durable idempotent
    append but before published-state marking. Reopen preserves the primary
    entity/index/OCC state, recovers pending work, reuses the exact operation
    ID/LSN, and produces exactly one external WAL entry. At relay startup,
    published RocksDB outbox records are reconciled against the exact recovered
    WAL transaction ID, semantic fingerprint and LSN; absent or mismatched WAL
    state throws and blocks serving. The ordered local
    outbox and process-crash CTests passed 2/2. The real local mTLS reopen
    test also passed while proving receiver entity/index/OCC/marker/cursor and
    durable sender ACK recovery. A real child mTLS receiver test additionally
    terminates the process after durable entity/index/OCC/marker/cursor commit
    but before ACK response transmission. The replacement receiver proves
    source/cursor recovery, unchanged idempotent state after exact retry, and
    one confirmed durable sender ACK/MAJORITY concern result. This still does
    not establish power-loss durability, snapshot catch-up, source epochs or
    topology failover. On 2026-12-17 the sender-side window was covered as
    well: a child process is terminated after exact receiver ACK validation
    but before shipping-state persistence. On restart the binding cursor
    remains `0/0`, the same record is redelivered as an idempotent receiver
    duplicate, and the durable tail ACK/MAJORITY result is published only
    after that retry. On 2026-12-17, Windows `WALStorage` segment activation
    gained `FlushFileBuffers()` ancestry sync for newly created directory
    entries, fail-closed open/rotation behavior and retry evidence matching
    the existing POSIX `fsync()` contract. This is an operating-system flush
    guarantee, not proof of controller-cache or physical-media behavior.
  - Retention update (2026-12-17): dedicated `WALManager` shipping can now
    serve an evicted prefix from checksum-verified physical WAL segments
    through a record/byte-bounded contiguous range. Lagging replicas therefore
    no longer depend on the RAM serving cache, while shared WAL, missing
    physical history and ambiguous gaps still halt. Snapshot transfer remains
    unsupported because no matching receiver snapshot/cursor protocol exists.
  - Source-membership update (2026-12-17): canonical entity WAL transport
    requires `source_epoch` for HTTP/gRPC and binds it with `primary_id` in
    production receiver state, idempotency markers, persisted sender ACK state
    and local configured receiver membership. Stale/future/foreign epoch
    requests and old state formats fail closed. This does not implement
    replicated membership, election, dynamic source handoff or external STONITH;
    those boundaries remain ownership/topology work.
  - Fail-closed transport/member update (2026-12-16): shared-WAL managers are
    rejected by `WALShipper` before replica registration because the network
    envelope lacks logical stream identity and stream-local sequence.
    `sendSnapshot()` returns unsupported without sending bytes. Replication
    membership remains metadata-only: duplicate identities and endpoint
    replacement are rejected, writes with registered replicas fail instead of
    claiming follower delivery, and remote promotion, failover, demotion and
    cascading topology transitions return failure. These gates close false
    success paths; they do not implement catch-up or source handoff.
  - Host admission/decision update (2026-12-19): production startup now treats
    `replication.shipper_enabled=true` as a hard requested capability. It
    requires at least one valid replica, rejects an unhealthy persisted sender
    binding, obtains positive mTLS health and requires a running shipper. The
    production entity relay composes the MVCC exact-identity fence even for a
    local single-node host without a remote coordinator. The receiver commits
    entity data, configured secondary indexes, OCC state, marker/cursor and a
    local CDC outbox record together; exact replay does not duplicate any of
    them. The admitted GraphIndex primary path and graph receiver use the same
    local relay/source authority for node/edge data, adjacency and CDC. `ONE`
    is local durable relay publication, while stronger concerns
    require ready replicas. The server no longer reports local-only ONE
    semantics after a requested shipper failed to compose. Direct RocksDB
    writes/batches and PropertyGraph/vector/geo producers fail closed in
    canonical mode. This closes false-start and alternate-producer success
    paths for bounded entity+CDC+secondary-index and GraphIndex profiles; 2PC,
    Raft, Paxos, metadata, snapshots, dynamic membership, PropertyGraph and
    vector/geo WAL protocols remain separate/open.
  - Final local admission fixes (2026-12-19): a dedicated WAL append preflights
    the next serialized record against `max_recovery_records` and
    `max_recovery_bytes` before I/O and before invalidating its tail/flush
    state. Rejected over-capacity appends therefore leave the instance
    reopenable with the prior complete tail. The outbox relay's
    `publishThrough()` iterates bounded scans until the requested operation is
    reached, so the default 10,000-record scan budget is not a cumulative
    failure after 10,000 records. Transport-configured PUT and batch paths
    preflight exact logical entry and byte totals before primary commit; after
    commit, publication or acknowledgement failure returns an indeterminate
    locally-committed HTTP result rather than a rollback claim. The generated
    WAL gRPC service is registered only with a non-empty receiver identity and
    non-empty authorization value; `ApplyWalBatch` requires the exact request
    `replica_id` match.
- [ ] **P1: Establish transport-backed baselines** (Target: v3.0.0). Measure
  replication lag, throughput, p50/p95/p99 acknowledgement and recovery time
  using the selected real transport and durable follower, on documented
  topology and hardware. Set owner-approved budgets before comparison; mock
  and no-op shipper results cannot satisfy these gates.

Planning estimates below are rough engineering effort in person-weeks, not approved
commitments. No new absolute numeric performance targets are introduced; existing targets
remain provisional until reproduced against a documented baseline and approved by an
owner. Each wave is a gate proposal, not a claim that its tasks are complete.

### v2.5.0 — integration and release-evidence closure

#### Wave 2.5-A — runtime integration and configuration contract

- **Priority:** P0 — release prerequisite.
- **Goal:** Establish which replication surfaces are supported, wired, configurable, and
  reachable through an active build/runtime path.
- **Tasks:**
  - [ ] Trace `kafka_change_stream.h` and `multi_master_replication.h` to implementation,
    build registration, and runtime call sites; document supported, unsupported, or
    blocked status for each (Target: source/build/runtime integration map).
  - [ ] Define and verify the supported C++ configuration mapping for
    `ReplicationConfig`, `WalShippingConfig`, and `SLOThresholds`; distinguish it from
    the separate server-side sharding WAL shipper config (Target: tested configuration
    contract and user-facing examples).
  - [ ] Confirm active CMake configure paths include intended replication tests and
    benchmark registrations; document the exact configure/test commands (Target:
    reproducible build/test registration evidence).
- **Dependencies:** Repository/build-owner access; decisions on supported interfaces and
  configuration ownership.
- **Risks:** Header declarations may lack an implementation/runtime consumer; similarly
  named sharding configuration may be mistaken for replication-module wiring.
- **Effort:** 2–4 person-weeks.
- **Success metrics:** Both flagged headers have an explicit disposition; every supported
  C++ config field has a traced parser/default path and a passing mapping test; active
  configure paths and registered test targets are recorded without unresolved inclusion
  ambiguity.
- **Validation strategy:** Trace declarations through `.cpp`, CMake, and runtime
  consumers; add/execute focused contract and config tests in the implementation task;
  verify the configured target list. Documentation-only inventory is not runtime proof.

#### Wave 2.5-B — durable CDC/WAL replay, backpressure, and fault closure

- **Priority:** P0 — release prerequisite.
- **Goal:** Demonstrate end-to-end delivery and recovery behavior at real storage and
  transport boundaries, including bounded queues and CDC/slot progress.
- **Tasks:**
  - [ ] Connect a production handler explicitly; the shipper has no default
    handler and must not report unhandled dequeues as shipped. Define durable
    acknowledgement, retry/replay, ordering, and duplicate handling contracts
    (Target: documented contract and integrated transport path).
  - [ ] Exercise queue saturation, ship failure/restart, WAL replay, and CDC/slot
    checkpoint recovery with production-path collaborators rather than only mocks
    (Target: repeatable fault/recovery evidence).
  - [ ] Establish whether lag alert handling is connected to an operator action or
    failover controller; document the caller-owned boundary and fail-closed behavior
    until automatic behavior is actually wired (Target: explicit and tested behavior).
- **Dependencies:** Wave 2.5-A config/runtime map; selected durable storage and transport
  implementation; agreed acknowledgement and recovery semantics.
- **Risks:** Mock and in-process results may not represent durable transport; uncertain
  failover coupling could cause unsafe assumptions about data loss or promotion.
- **Effort:** 4–8 person-weeks, excluding external transport/storage implementation work.
- **Success metrics:** Recovery tests demonstrate the declared acknowledgement and replay
  contract across injected transport/process faults, with zero acknowledged events lost;
  queue bounds and lag/checkpoint behavior are asserted on the integrated path; no
  supported path silently treats a no-op handler as successful remote delivery.
- **Validation strategy:** Extend and run
  `test_replication_async_wal_lag_alerts.cpp`,
  `test_replication_geo_placement_wal_shipping_focused.cpp`,
  `test_replication_chaos_failover_focused.cpp`, and
  `test_replication_fail_closed_behavior.cpp` against wired collaborators; select the
  relevant slot/CDC tests after tracing their current coverage. Retain mock-only tests
  as unit tests, not integration evidence. Record test configuration and fault histories.

#### Wave 2.5-C — baseline, security, and release gates

- **Priority:** P1 — required release acceptance.
- **Goal:** Produce trustworthy performance and security acceptance evidence for the
  v2.5.0 supported topology.
- **Tasks:**
  - [ ] Define the topology, peer trust/authentication and TLS expectations, threat
    boundaries, and operational owners (Target: approved scope; no implicit defaults).
  - [ ] Capture repeatable end-to-end throughput, latency, lag, recovery, and resource
    baselines on documented hardware/topology; compare regressions baseline-relatively
    and obtain owner approval before setting numeric gates (Target: reproducible
    baseline report).
  - [ ] Promote only tests exercising the agreed runtime path into release gates and
    document exclusions (Target: traceable release-criteria matrix).
- **Dependencies:** Waves 2.5-A and 2.5-B; security, release, and operations owners;
  representative test environment.
- **Risks:** Unspecified TLS/auth and topology scope; simulated benchmarks could be
  misread as transport performance. The header's 80 MB/s GbE WAL target is provisional:
  the reviewed benchmark is queue/no-op or simulated and the audit says it was not
  executed.
- **Effort:** 3–6 person-weeks, plus environment and review availability.
- **Success metrics:** Every accepted release gate maps to a supported topology and
  reproducible test; security assumptions have named decisions; end-to-end performance
  results report throughput, p95/p99 latency, lag, recovery time, and resource use with
  baseline, environment, and measurement method. Measure the existing ≥80 MB/s GbE WAL
  criterion as provisional until an end-to-end transport run and owner approval confirm
  whether it is an appropriate release threshold.
- **Validation strategy:** Run gated tests and end-to-end benchmarks on the declared
  setup; review peer-auth/TLS configuration and fault behavior; preserve reports and
  CI results as auditable release evidence.

### v3.0.0 — consistency, scale, and operational maturity

#### Wave 3.0-A — consistency model and API compatibility

- **Priority:** P0 — prerequisite for strategic behavior changes.
- **Goal:** Make replication consistency, conflict, membership, and migration guarantees
  explicit before expanding multi-writer support.
- **Tasks:**
  - [ ] Specify supported consistency modes, ordering/visibility guarantees, conflict
    semantics, and failure behavior for `ReplicationManager`, Raft-v2, logical
    replication, and any multi-master surface (Target: reviewed behavioral contract).
  - [ ] Define compatibility policy for public API/config changes and migration behavior
    between v2.5.0 and v3.0.0 (Target: versioned compatibility and migration plan).
  - [ ] Map CRDT use cases to declared merge invariants and identify cases requiring
    coordination; do not infer product guarantees from the CRDT literature (Target:
    per-mode invariant matrix).
- **Dependencies:** v2.5.0 interface/config inventory; product decisions on consistency
  modes and supported API changes.
- **Risks:** Ambiguous semantics can make convergence claims misleading; compatibility
  changes can affect persisted state and clients.
- **Effort:** 3–5 person-weeks.
- **Success metrics:** Every supported mode has explicit invariants, failure semantics,
  and compatibility status; each public breaking change has a migration decision and
  testable acceptance criteria.
- **Validation strategy:** Contract review plus deterministic histories/model-based
  tests for ordering, convergence, membership changes, and restart/replay; compare
  observed histories to the declared invariants.

#### Wave 3.0-B — scalable multi-region/multi-writer with demonstrated invariants

- **Priority:** P1 — contingent on 3.0-A contracts.
- **Goal:** Establish evidence-based scale and correctness boundaries for supported
  multi-region and multi-writer workloads.
- **Tasks:**
  - [ ] Define candidate topologies, failure domains, placement constraints, and
    workload envelopes; identify explicitly unsupported arrangements (Target: reviewed
    topology matrix).
  - [ ] Replace simulated-only multi-DC benchmark evidence with an integrated path using
    real transport and durable WAL/CDC endpoints (Target: reproducible end-to-end
    workload).
  - [ ] Run partition, delay, duplicate/reorder, node-loss, and recovery histories and
    check them against Wave 3.0-A invariants (Target: published correctness and
    baseline-relative scale report).
- **Dependencies:** Waves 2.5-B/2.5-C and 3.0-A; real transport/storage path; test
  environment representative of selected topology.
- **Risks:** Network and failure-domain effects can invalidate in-process results;
  broader multi-writer support may require coordination and trade-offs not yet selected.
- **Effort:** 6–12 person-weeks, excluding infrastructure provisioning.
- **Success metrics:** Each claimed topology has a reproducible workload and fault
  history; all designated histories pass with zero violations of the declared invariants;
  performance and resource results are reported relative to a documented baseline, with
  no unsupported numeric commitment.
- **Validation strategy:** Integrated load/fault tests, Jepsen-style history checking,
  recovery/replay verification, and repeated benchmark runs on documented environments.
  Simulated/no-op runs remain labeled as simulations.

#### Wave 3.0-C — security, operations, and governance

- **Priority:** P1 — required before claiming operational maturity.
- **Goal:** Make supported replication deployable and operable with explicit security,
  recovery, ownership, and lifecycle guarantees.
- **Tasks:**
  - [ ] Decide and test peer authentication/TLS, credential rotation, authorization, and
    failure behavior for every supported transport (Target: reviewed threat model and
    security acceptance tests).
  - [ ] Set topology-specific RPO/RTO objectives with owners and verify them under
    measured failure/recovery conditions (Target: approved objectives and evidence;
    no values assumed in this roadmap).
  - [ ] Define monitoring/alert ownership, runbooks, upgrade/rollback, backup/reseed,
    and deprecation/migration governance (Target: operational acceptance package).
- **Dependencies:** Wave 3.0-B supported topology and measured recovery evidence;
  security and operations owner decisions.
- **Risks:** Unapproved objectives or incomplete credential lifecycle can leave gaps
  despite passing functional tests; objectives may differ by topology.
- **Effort:** 4–8 person-weeks, plus security and operations review.
- **Success metrics:** Every supported topology has approved RPO/RTO and security
  criteria, tested runbooks, monitored failure signals, and a named operational owner;
  all release-blocking checks have recorded outcomes.
- **Validation strategy:** Security review and negative tests; execute recovery,
  rotation, upgrade/rollback, and runbook exercises in a representative environment;
  retain evidence and close or explicitly accept each risk.

## Implementation Phases

These phases are a delivery sequence for the release waves above, not assertions of
completed implementation.

### Phase 1: Design / API Contract
- [ ] Complete Wave 2.5-A interface, configuration, and topology inventory.
- [ ] Specify the behavioral and compatibility contracts required by Wave 3.0-A.

### Phase 2: Core Implementation
- [ ] Wire supported config, transport, WAL/CDC, and runtime paths; preserve explicit
  unsupported status for unimplemented surfaces.
- The source rejects invalid persisted replication WAL payloads; a separate
  Windows runner reported `WALChecksumTest.InvalidSerializedEntryAbortsRecovery`
  passing on 2026-11-03. This historical result is not a pass for this merge.

### Phase 3: Error Handling and Edge Cases
- [ ] Define and verify replay, retry, backpressure, lag, slot, promotion, and
  fail-closed behavior at the supported runtime boundary.

### Phase 4: Tests
- [ ] Separate unit/mock evidence from integrated durability, chaos, and history-check
  evidence; run the latter against declared topologies.

### Phase 5: Performance and Hardening
- [ ] Establish reproducible baseline-relative performance and security/reliability
  gates; approve any absolute target with its owner.

### Phase 6: Documentation and Acceptance
- [ ] Publish versioned compatibility, configuration, security, operations, and
  topology acceptance evidence; obtain explicit release-owner review.

## Production Readiness Checklist

No end-to-end production readiness is established by this roadmap update. The following
remain release gates:

- [ ] Supported runtime topology and active build/config integration are demonstrated.
- [ ] Durable transport, replay, backpressure, CDC/slot recovery, and failover boundaries
  are validated using production-path collaborators.
- [ ] Peer authentication/TLS, threat boundary, and credential lifecycle are decided and
  tested.
- [ ] Topology-specific RPO/RTO and operational ownership are approved and exercised.
- [ ] Release gates use reproducible end-to-end evidence; mock, stub, and no-op results
  are labeled and excluded from product-performance claims.
- [ ] Compatibility/migration review and release-owner acceptance are recorded.

### Historical completion claims — unverified

The prior roadmap recorded checked completion claims for geographic placement, async
WAL shipping/lag alerts, focused contract and chaos tests, benchmark gates, Doxygen/API
work, Wave A closure, and a Batch 4 gap-closure session. These are retained only as
historical claims: this update did not revalidate their dates, implementation, CI
registration, or results. In particular, mock-based RCH tests, in-process stress stubs,
and simulated/no-op benchmarks are not end-to-end evidence. The reported 80 MB/s GbE
WAL target remains provisional pending a real transport benchmark and owner approval.

## Known Issues & Limitations

- `AUDIT.md` inventories 18 public headers and 13 implementation `.cpp` files; it leaves
  wiring/integration of `kafka_change_stream.h` and `multi_master_replication.h`
  unresolved.
- Mapping of the replication C++ configuration types to YAML is not established.
- `AsyncWalShipper` has a bounded queue and injected ship handler, but no
  default transport. An unhandled dequeue is dropped and counted as such;
  `LagAlertManager` requires caller update/check; automatic failover is not
  established.
- `ReplicationManager` replica membership is not a data stream. Any registered
  replica makes `replicate()` fail closed because this manager has no verified
  receiver-acknowledged transport. Remote leader/source handoff and cascading
  transport are unsupported.
- `test_replication_contract_hardening_focused.cpp` (RCH) uses mock CRDT/WAL/change
  stream helpers; `test_replication_highcardinality_stress.cpp` uses in-process stubs.
- `bench_replication_multi_dc_multi_writer.cpp` exercises in-memory/no-op or simulated
  writes; `bench_replication_release_gates.cpp` uses local helpers/mocks for CRDT,
  serialization, WAL apply, offsets, and lag checks. Neither establishes end-to-end
  transport performance. The audit reports benchmarks were not executed.
- The extent to which module-local test CMake registration is included in every active
  configure path remains uncertain; root test registrations exist.
- Peer authentication/TLS, RPO/RTO, supported topology, runtime integration, and
  operational ownership remain decisions/evidence gaps, not assumed capabilities.
- The 2026-07-19 inventory reported 17 focused conflict tests (RCS-01–06) in
  `tests/replication/test_replication_conflict_focused.cpp` and Doxygen updates.
  These historical claims were not revalidated for this merge.

## Breaking Changes

No v2.5.0 or v3.0.0 breaking contract is approved by this roadmap. The v3.0.0 plan
requires an explicit compatibility decision; any breaking API, configuration, persisted
state, or wire-contract change must have migration/rollback notes and release/change
documentation before acceptance.

## Research-informed status and references

These sources inform the gap analysis and validation approach; none establishes ThemisDB
behavior, product performance, or release readiness.

| Research finding | Current code/evidence comparison | Roadmap implication |
|---|---|---|
| Raft requires log-safety and safe membership-transition invariants (Ongaro & Ousterhout, 2014). | `raft_v2.h` declares joint consensus; the API/source inventory does not by itself prove end-to-end crash/partition safety. | Test reconfiguration and leader-loss histories against the declared invariants (Waves 2.5-B, 3.0-A/B). |
| Geo-replication trades coordination/latency against availability and consistency (Corbett et al., OSDI 2012; DeCandia et al., SOSP 2007). | The manager declares sync, semi-sync, and async modes; supported topology and acknowledgement behavior remain to be verified at the integrated runtime boundary. | State per-mode guarantees and measure client latency under region RTT and failure conditions (Waves 2.5-A/C, 3.0-A/B). |
| CRDT convergence relies on datatype-specific algebraic conditions (Shapiro et al., SSS 2011). | The contract lists CRDT properties, but RCH focused tests use mock helpers rather than the production resolver path. | Validate each supported type under reordered, duplicated, and delayed updates; do not generalize merge safety to arbitrary documents (Wave 3.0-A/B). |
| Logical replication requires explicit slot, apply-order, replay, and retention behavior (PostgreSQL logical-replication documentation). | ThemisDB exposes logical changes and slot progress; restart/replay and WAL-retention behavior are not established by the module inventory. | Fault-test consumer restart, slot recovery, gaps/duplicates, and retained-WAL growth (Wave 2.5-B). |
| Serving-system comparisons need representative workloads and tail-latency measurement (Cooper et al., YCSB, SoCC 2010; Dean & Barroso, “The Tail at Scale,” 2013). | Existing benchmarks include no-op/simulated paths; they do not show end-to-end multi-region throughput or tail latency. | Record workload, topology, hardware, throughput, p95/p99, lag, and resource use against reproducible baselines (Wave 2.5-C, 3.0-B). |
| Fault injection plus operation-history checking can reveal safety violations that throughput tests miss (Jepsen methodology). | Focused chaos tests exist, but no history-checking result is claimed here. | Check recorded operations against the versioned consistency contract across faults and recovery (Wave 3.0-B). |
| Identity-centered authorization is a security control independent of network location (NIST SP 800-207). | TLS-related config fields and an injected transport exist, but enforcement and authorization of administrative operations are not established. | Decide, implement, and negatively test peer identity, transport protection, credential lifecycle, and role authorization (Wave 2.5-C, 3.0-C). |

### References

- Ongaro & Ousterhout, 2014, [In Search of an Understandable Consensus Algorithm
  (Raft)](https://raft.github.io/raft.pdf).
- Corbett et al., OSDI 2012, [Spanner: Google’s Globally-Distributed Database](https://research.google.com/archive/spanner.html).
- DeCandia et al., SOSP 2007, [Dynamo: Amazon’s Highly Available Key-value Store](https://web.stanford.edu/class/cs345d-01/rl/dynamo.pdf).
- Shapiro et al., SSS 2011, [Conflict-Free Replicated Data Types](https://link.springer.com/content/pdf/10.1007/978-3-642-24550-3_29); also catalogued in
  [`research/stand_der_technik/2026_q1_landscape.md`](../../research/stand_der_technik/2026_q1_landscape.md)
  and [`research/implementation_influence/by_module.md`](../../research/implementation_influence/by_module.md).
- PostgreSQL, [current logical replication documentation](https://www.postgresql.org/docs/current/logical-replication.html).
- Cooper et al., SoCC 2010, [Benchmarking Cloud Serving Systems with YCSB](https://doi.org/10.1145/1807128.1807152).
- Dean & Barroso, 2013, [The Tail at Scale](https://doi.org/10.1145/2408776.2408794).
- [Jepsen distributed-systems testing methodology](https://github.com/jepsen-io/jepsen).
- NIST, [SP 800-207: Zero Trust Architecture](https://csrc.nist.gov/pubs/sp/800/207/final).

**Source review basis:** [`AUDIT.md`](AUDIT.md), [`README.md`](README.md), the public
headers and runtime sources listed in the metadata, and the named replication tests and
benchmarks. This is a plan/status documentation update; no tests, builds, or benchmarks
were run.
