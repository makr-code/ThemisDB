---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

> **Architektur-Hinweis:** Klassen/Typen/Namespaces mit aktuellem Sourcecode abgleichen. Symbole, die nicht im Source gefunden werden, mit `<!-- TODO: verify symbol -->` markieren.

# Network Module - Architecture Guide

<!-- Status: review | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

**Version:** 1.3
**Last Updated:** 2026-11-30
**Module Path:** `src/network/`

**Review provenance:** level1; SOT: module-behavior (build-test for registration);
milestone `DOC-WEEKLY-2026-49`. Bounded source inspection on 2026-11-30, not
runtime validation. Canonical references are the linked headers, implementations
and test registrations below; no production code was changed.

## 1. Overview

The network module provides the wire-protocol server runtime, transport adapters, connection lifecycle helpers, and network-side reliability/security guards.

## Provider / consumer boundary

**Current:** [`WireProtocolServer`](../../include/network/wire_protocol_server.h)
provides wire sessions and framed operations to native clients while consuming
storage, index, transaction and optional query dependencies. Its constructor
retains shared ownership of these collaborators; individual opcode, auth and
shutdown behavior is not established by that ownership alone. Tests under
[`tests/network`](../../tests/network/) and helper benchmarks do not prove
live-network or all-opcode policy parity.

This JSON wire server is distinct from the Protobuf-aware
[`themis::wire` server](../themis/wire_protocol_server.cpp), even though both
are listed in the [build](../../cmake/ModularBuild.cmake). The JSON path checks
a configured shared token when authentication is required, but takes the
displayed username from client input. Its inspected GET path reads RocksDB
after the session check without a per-collection authorization call. The other
server accepts a nonempty username as its session authentication; see
[themis security](../themis/SECURITY.md). Build inclusion does not prove that
either listener is active or externally reachable.

**Target:** Wire is a peer provider/consumer module to HTTP, MCP and RPC, not
a subclass of a generic server. It consumes explicitly selected domain
operations and carries authenticated session context, while retaining wire
framing, errors and compatibility at its edge. See [ROADMAP.md](ROADMAP.md)
and the [server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## 2. Architecture Surfaces

| Surface | Source files |
|---|---|
| Core wire protocol server/session handling | `wire_protocol_server.cpp`, `wire_protocol_helpers.cpp` |
| Connection reuse and pooling | `wire_protocol_connection_pool.cpp` |
| Protocol variants and transport adapters | `wire_protocol_v2.cpp`, `wire_protocol_server_ws.cpp`, `udp_fast_path.cpp`, `udp_server.cpp`, `quic_transport.cpp`, `grpc_transport.cpp` |
| Timeout, backpressure, and failure control | `socket_timeout_manager.cpp`, `adaptive_circuit_breaker.cpp` |
| Throughput/serialization optimizations | `wire_protocol_batch.cpp`, `wire_protocol_zero_copy.cpp`, `connection_compression.cpp` |
| Routing/topology/load balancing | `geo_topology_router.cpp`, `raft_load_balancer.cpp` |
| Mesh/audit/runtime-adaptive helpers | `service_mesh.cpp`, `envoy_xds.cpp`, `network_audit_log.cpp`, `adaptive_io_scaler.h` |

## 3. Runtime Control Flow

1. Accept connection and parse frames in wire session context.
2. Apply handler-specific session checks; the WS handoff does not establish equivalent authenticated context.
3. Dispatch supported opcodes inline or to the worker pool; dependency-specific errors vary by handler.
4. Queue responses; TCP currently writes bare JSON bytes, while WebSocket binary replies build a wire header.
5. Distinguish accept-time limits, the accept-relative timer and helper definitions from actual per-request admission/completion (see below).

### Source-traced functional contracts — 2026-11-30

These are three real implementation paths, not proof of deployed listeners.
Storage's [`get`](../../include/storage/rocksdb_wrapper.h#L338) returns
`optional<vector<uint8_t>>`; [`multiGet`](../../include/storage/rocksdb_wrapper.h#L409)
returns a vector of those optionals. This review follows their consumers and
does not reopen entity keyspace or conditional-write work owned elsewhere.

| Flow | Producer → consumer and representation | Ownership, outcome and gap |
|---|---|---|
| TCP GET / worker BATCH_GET | [`handleAccept/start`](wire_protocol_server.cpp#L968) → [`asyncReadHeader`](wire_protocol_server.cpp#L1137) → payload/optional CRC → [`handleMessage`](wire_protocol_server.cpp#L1499). Header is 12 bytes: `TMDB`, version byte, opcode byte, BE flags/u32 payload length; bit `0x0004` skips CRC. [`GET`](wire_protocol_server.cpp#L1886) checks session auth then calls injected storage inline; [`BATCH_GET`](wire_protocol_server.cpp#L2105) uses `multiGet` after worker dispatch. Values become parsed JSON or strings; batch replies carry keys and found/not-found counts. | Receive buffers belong to Session. [`dispatchToWorkerPool`](wire_protocol_server.cpp#L1445) overwrites the single `dispatch_payload_`, posts a lambda capturing Session, then returns; [`read completion`](wire_protocol_server.cpp#L1361) immediately re-arms reads. The next frame can overwrite a pending job's input; concurrent jobs are not serialized. [`asyncWriteResponse/doWrite`](wire_protocol_server.cpp#L1681) copy bytes and retain a shared active buffer through completion, but send only JSON, with no wire length/opcode/request ID. Concurrent responses can complete out of request order. **NET-FLOW-01/02**. |
| TCP → WebSocket GET (text and binary) | With compile/runtime upgrade gates, [`asyncUpgradeToWebSocket`](wire_protocol_server.cpp#L1285) moves the accepted socket into a new WS Session. [`text dispatch`](wire_protocol_server_ws.cpp#L286) consumes JSON `id/type/payload`; GET returns correlated `get_response` with a string value. [`binary dispatch`](wire_protocol_server_ws.cpp#L596) consumes a parsed `TMDB` frame with JSON GET input; [`binary GET`](wire_protocol_server_ws.cpp#L489) returns Protobuf status/bytes in a `0x90` frame. Errors instead contain JSON in a `0x80` frame. | Binary payload pointers borrow the copied input vector only for synchronous dispatch. [`response builder`](wire_protocol_server_ws.cpp#L435) adds a header, unlike TCP; the public header's “same encoding” claim is not demonstrated. Upgrade transfers IP/audit/socket state, not TCP authenticated/tenant state; the inspected WS dispatch has no auth handshake/guard. [`send/onWrite`](wire_protocol_server_ws.cpp#L636) retain queued strings until completion, without a queue cap; write error marks inactive but does not itself close/remove tracking. **NET-FLOW-02/03**, plus the existing identity task. |
| UDP ingestion → injected callback → ACK | [`doReceive`](udp_server.cpp#L213) copies bytes and sender before re-arming. [`handleDatagram`](udp_server.cpp#L260) consumes `TM`, version/opcode, BE u32 sequence, flags and BE u16 length (11-byte header), builds owning [`UdpPacket`](../../include/network/udp_server.h#L130), then optionally sends an 8-byte `TA/status/sequence` ACK. [`dispatchPacket`](udp_server.cpp#L452) invokes `PacketHandler = function<void(const UdpPacket&)>` directly or copies into the timed batch; no storage consumer is wired here. | `OK` means receipt/acceptance, not durable effect: ACK precedes queue insertion/callback; absent handlers discard and exceptions only log. Counters called `*_ingested` advance before handler success. Callback references are borrowed for the invocation; retaining bytes requires a copy. Dedup keys use IP+sequence, not source port, despite recording the port; unrelated same-IP senders can collide. Batch storage has no count/byte cap. **NET-FLOW-04**. |

#### Framing, deadline, pressure and shutdown edges

- Both TCP header paths resume at the next header after an oversized declared
  payload without consuming that body
  ([native](wire_protocol_server.cpp#L1175),
  [upgrade-detection path](wire_protocol_server.cpp#L1270)); stream alignment is
  then unknown. Version/flag compatibility and response delimiting require an
  explicit client contract, not an inferred match to
  [`network_api_contract.h`](../../include/network/network_api_contract.h#L79),
  whose `0xDB/0x01` constants differ from this server's `TMDB`.
- [`Session::start`](wire_protocol_server.cpp#L1068) arms
  `request_timeout_sec` once from accept; [`startTimeout`](wire_protocol_server.cpp#L1656)
  closes on expiry without per-request renewal or worker cancellation.
  `auth_timeout_sec`/`connection_timeout_sec` are declared configuration, not
  active timers in this traced path. Accept checks rate/connection limits;
  response completion records QoS bytes, but does not consult quota admission.
  No count/byte bound is enforced on worker submissions or the TCP/WS send queues.
- [`active_sessions_`](../../include/network/wire_protocol_server.h#L541)
  is keyed by IP; [`try_emplace`](wire_protocol_server.cpp#L1025) retains only
  one binary session per IP and [`close`](wire_protocol_server.cpp#L1084)
  erases by IP. Multiple accepted sockets therefore do not correspond to all
  registry entries/counts. [`stop`](wire_protocol_server.cpp#L707) stops I/O
  before stopping/waiting workers, without an explicit session drain/close pass.
  `worker_pool_->wait()` has no deadline; the I/O
  [`timedJoin`](wire_protocol_server.cpp#L105) leaves a detached join watcher
  on timeout. Session captures keep Session alive, not its raw `server_`.
  This does not establish safe server destruction while work is in flight.
- UDP [`stop`](udp_server.cpp#L160) signals/drains the batch before stopping
  receive I/O, so a late receive can enqueue after the final swap. Its timed
  joins likewise do not prove callback termination or owner lifetime.
  These are source-derived risks; no timing, throughput or race was measured.

#### Composition, build and test evidence

[`WireProtocolServer`'s constructor](wire_protocol_server.cpp#L382) retains typed
shared storage/index/transaction/query dependencies; Session retains a raw server
pointer. The inspected `src/main_server.cpp`, `src/main.cpp` and
`src/server/*.cpp` contain no `WireProtocolServer`/`UDPServer` construction
reference. Production composition remains **unresolved**, not proven absent
repository-wide. The production lists in
[`cmake/ModularBuild.cmake`](../../cmake/ModularBuild.cmake#L2061) and
[`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt#L3082) include JSON TCP
and separately the Protobuf wire server; WS source/parser require
`THEMIS_ENABLE_WEBSOCKET`, and upgrade also requires
`Config::enable_websocket_upgrade` (default false). Those lists do not include
`udp_server.cpp`; the focused test explicitly adds it.

[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt#L15782) registers
`WireProtocolV1HandlersFocusedTests`, `WireProtocolBackpressureFocusedTests`,
[`UDPServerFocusedTests`/`WireProtocolDataflowFocusedTests`](../../tests/CMakeLists.txt#L15945)
and, behind WS enablement,
[`WireProtocolWebSocketFocusedTests`](../../tests/CMakeLists.txt#L16077).
The helper reuses module targets when present, otherwise links `themis_core`;
registration is not evidence that a configured target ran.
The inspected [dataflow](../../tests/network/test_wire_protocol_dataflow.cpp#L1),
[backpressure](../../tests/network/test_wire_protocol_backpressure.cpp#L1),
[UDP](../../tests/network/test_udp_server.cpp#L1) and
[WS](../../tests/network/test_wire_protocol_websocket.cpp#L1) tests exercise API
shapes, helper/mirrored logic or construction, not these full listener flows.

**Direct-composition target:** retain typed constructor injection and transport
ownership of codecs/session/queues. Give each admitted job immutable owning input
and an explicit session-context snapshot; serialize session transitions and
socket operations, and make bounded completion/cancellation precede owner
destruction. Connect only selected domain operations after their existing
contracts are established; do not introduce a universal provider/result/service
locator or per-operation pass-through wrapper. Acceptance is in
[NET-FLOW-01–04](ROADMAP.md#bounded-functional-contract-review).

**Context limitations:** `WIKI_STATUS.json` records generation
`2026-11-30T19:03:26+00:00`, 8126 sources, incremental delta 1 (`STORAGE.md`);
it is not evidence of this dirty shared worktree. The expected
`ai_context/developer_llm_wiki/modules/network/` artifact set is missing.
Existing compiled `.tmp_issue_*network.md` summaries repeat historical QoS
findings and claim no failing tests without current execution evidence; they
were not used as current behavior truth. No semantic C++ tool/search interface
was exposed in this session; symbol relationships above use bounded source,
header and build searches. No code/build/runtime tests were run.

## 4. Integration Boundaries

| Direction | Integration |
|---|---|
| Delegates to | storage/query/index/process/time-series integration pointers configured in `WireProtocolServer` |
| Intended callers | native clients; actual listener construction and node-to-node consumers are not established by this bounded review |
| Complements | HTTP/REST and higher-level gRPC service layers outside this module |

## 5. Concurrency Model

- Each session uses asynchronous socket operations on the server's shared Asio I/O context; it does not own a dedicated connection thread.
- Heavy handlers are posted to the server worker pool, but the single shared dispatch payload does not establish per-job isolation under pipelining (NET-FLOW-01).
- Shared counters/registries and connection maps use explicit synchronization and atomic state in hot paths.
- Timeout/breaker helper existence does not establish per-operation wiring; the traced timer, admission and completion limitations are recorded above.

## 6. Known Limits (Source-Visible)

- Feature-rich transport surfaces exist, but availability can depend on build/runtime wiring.
- Query/geospatial execution over wire protocol is integration-dependent (`query_engine_`, spatial index/bridge callback).
- Network-specific release/routing benchmark gates are in `benchmarks/network/`; they exercise in-process helper paths. The protocol-path cases are stubs, and no live-transport hardware baseline is established (see `RESEARCH.md`).
- `WireProtocolServer` owns a `NetworkAuditLog`, records connection lifecycle, authentication outcomes, and rate-limit rejections, and exposes it through `getAuditLog()`. The event buffer is bounded and in-memory; external persistence/export requires a callback sink.

## 7. Sourcecode Verification (Module: network/architecture)

The inventory below is inherited documentation coverage, not a claim that this
bounded review revalidated every transport. Current inspection evidence and
limitations are confined to the three flows in §3.

- Verified files:
  - `src/network/wire_protocol_server.cpp`
  - `src/network/wire_protocol_helpers.cpp`
  - `src/network/wire_protocol_connection_pool.cpp`
  - `src/network/wire_protocol_v2.cpp`
  - `src/network/wire_protocol_server_ws.cpp`
  - `src/network/udp_fast_path.cpp`
  - `src/network/udp_server.cpp`
  - `src/network/quic_transport.cpp`
  - `src/network/grpc_transport.cpp`
  - `src/network/socket_timeout_manager.cpp`
  - `src/network/adaptive_circuit_breaker.cpp`
  - `src/network/wire_protocol_batch.cpp`
  - `src/network/wire_protocol_zero_copy.cpp`
  - `src/network/connection_compression.cpp`
  - `src/network/geo_topology_router.cpp`
  - `src/network/raft_load_balancer.cpp`
  - `src/network/network_audit_log.cpp`
- Verified interfaces/behaviors:
  - session/auth/frame validation and opcode dispatch
  - transport and routing surfaces
  - timeout/backpressure/circuit-breaker behavior
  - batching/zero-copy/compression optimization paths

## 8. EnvoyXdsClient — xDS REST polling

`EnvoyXdsClient` in `include/network/envoy_xds.h` is compiled with
`THEMIS_ENABLE_SERVICE_MESH`. It polls an xDS v3 control plane using separate
HTTP/1.1 JSON POST requests; it does not maintain a gRPC streaming connection.
The current implementation uses a plain TCP stream, so the control-plane
connection is not TLS-protected by this client.

`start()` launches one polling thread. In each pass it requests enabled LDS,
CDS, EDS, and RDS resources, parses changed responses, updates per-resource
versions, and invokes the corresponding configured callback. `stop()` signals
the polling thread and joins it. The defaults are a 15-second poll interval,
a 5-second wait after a pass with no updates or errors, a 10-second per-request
timeout, and control-plane port 15010; see `EnvoyXdsClient::Config` for the
runtime switches and values.

Callbacks run on the polling thread while `callbacks_mutex_` is held. Keep
callbacks short and do not call callback-registration methods from them, since
those methods acquire the same mutex. Do not call `stop()` from a callback;
it would attempt to join the current polling thread. Consumers must apply
received configuration themselves: `ServiceMeshIntegration` provides health
probes and does not automatically connect the xDS client to the topology
router or load balancer.

Request or parse failures are counted in the per-resource statistics; the
client waits for the configured reconnect interval before the next polling
pass. The implementation does not perform exponential backoff or send a
stream-level ACK/NACK.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| utils | `include/utils/` | Logging, audit, and thread-pool helpers for connection and session management |
| storage | `RocksDBWrapper::get/multiGet` | Constructor-injected byte-value provider consumed by GET/BATCH_GET and WS GET |
| index / transaction / query | `WireProtocolServer` constructor parameters | Explicit typed shared collaborators; individual opcode wiring must be verified, not inferred from retained pointers |

### Potential Downstream Consumers (production wiring unresolved)
| Module | Via | Notes |
|--------|-----|-------|
| server / native clients | `include/network/wire_protocol_server.h` (`WireProtocolServer`) | Typed serving surface exists; inspected host sites do not establish listener construction |
| (node-to-node) | internal transport APIs | Outside the three traced flows; no additional production-consumer claim is established here |

## Integration Points

### Critical Integration: Wire Protocol Server ↔ Server Layer
**Files:** `src/network/wire_protocol_server.cpp` ↔ `server/`
**Contract:** `WireProtocolServer` retains constructor-injected storage/query/index collaborators and exposes optional integration setters. Actual host construction is unresolved in the inspected sites; do not infer startup wiring. Session's raw server pointer requires the server to outlive every callback/job.
**Thread Safety:** Sessions use the server's shared Asio I/O context and may dispatch heavy handlers to its worker pool. Shared application dependencies must remain valid and synchronized for concurrent handler access.

### Envoy xDS / Service Mesh
**Files:** `src/network/envoy_xds.cpp`, `src/network/service_mesh.cpp`
**Contract:** `EnvoyXdsClient` exposes parsed xDS responses through callbacks. The service-mesh probe server is a separate component; applying xDS updates to routing remains the callback consumer's responsibility.
**Thread Safety:** xDS callbacks execute on the polling thread with `callbacks_mutex_` held. Keep them short and avoid reentering callback-registration or lifecycle methods (see §8).
