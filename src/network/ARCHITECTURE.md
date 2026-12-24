---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-24"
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

<!-- Status: review | source trace: 2026-12-04 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

**Version:** 1.4
**Last Updated:** 2026-12-15
**Module Path:** `src/network/`

**Review provenance:** level1; SOT: module-behavior (build-test for registration);
milestone `DOC-WEEKLY-2026-49`. Source trace updated 2026-12-04; not runtime
validation. Canonical references are the linked headers, implementations,
startup composition and test registrations below; the 2026-12-15 update
adds single-flight admission for legacy wire worker dispatch but does not
establish a production host caller.

## Kontext

### 1. Overview

The network module contains wire-protocol server implementations, transport
adapters, connection-lifecycle helpers, and network-side reliability/security
guards. Source inclusion and component tests do not establish a product listener:
the inspected [production startup](../../src/main_server.cpp#L1977) constructs
and starts `HttpServer`, and no production constructor for either wire-server
implementation was found.

## Schnittstellen

### RESP3 architecture pilot

The opt-in `themis::network::RespServer` is a separate listener for a bounded
RESP3 command surface, not a Redis-compatible keyspace. It owns TCP accept,
incremental framing, timers, backpressure, response ordering, metrics and
shutdown only. `main_server.cpp` is the composition root: after the HTTP host's
shared authentication and policy providers exist, it creates one
`TenantEntityOperationService`, freezes an explicit command snapshot and passes
that snapshot to the listener.

The exact command inventory is `HELLO`, `AUTH`, `PING`, `GET`, and `QUIT`.
Provider contributions contain owner/module identity, arity, argument schema,
required scope and handler. Duplicate registration is rejected before start and
the published snapshot is immutable. Only `GET collection primary-key` crosses
into the domain; trusted principal, tenant and credential revision come from
`AuthMiddleware`, never command arguments. Unknown commands and absent identity
fail in the protocol layer without invoking a provider.

Pipelined handlers are ordered per session. Operation deadlines suppress stale
replies but cannot preempt a synchronous provider call, so stop closes sessions
and joins workers before releasing provider lifetimes. This is source-backed
pilot implementation status. The focused network CTest passed against a real
RocksDB-backed listener path and the RESP3-enabled `themis_server` linked.
Runtime activation is restricted to loopback until a RESP3 TLS contract is
implemented. It is not production-readiness, Redis-compatibility or deployment
evidence.

### Provider / consumer boundary

**Current:** Two distinct implementations exist in source: the JSON/TCP
[`themis::network::WireProtocolServer`](../../include/network/wire_protocol_server.h)
and the Protobuf-oriented
[`themis::wire::WireProtocolServer`](../themis/wire_protocol_server.cpp). Neither
has a production host caller in the inspected startup sources. Their component
APIs, compiled objects, and focused tests must not be described as a product
listener or production-safe transport.

The [legacy JSON constructor](wire_protocol_server.cpp#L382) retains injected
storage/query/index dependencies, but source inspection finds no provider-based
principal, tenant, or resource authorization. Its [shared-token check and
client-supplied username](wire_protocol_server.cpp#L1777) do not establish
identity; [storage handlers](wire_protocol_server.cpp#L1886) call the RocksDB
wrapper directly. Its [TLS configuration validation](wire_protocol_server.cpp#L423)
can pass while the [accepted session path](wire_protocol_server.cpp#L945) uses
plain `tcp::socket`; this is a source-level configuration/transport mismatch,
not evidence of a deployed or externally exposed listener. The
[rate limiter](wire_protocol_server.cpp#L968) is applied at accepted-connection
handling rather than per operation, [worker and response queues](wire_protocol_server.cpp#L1445)
have no observed bounds, and [shutdown](wire_protocol_server.cpp#L707) waits
for workers without an explicit tracked-session close/drain before owner teardown.

The newer [`themis::wire` source](../themis/wire_protocol_server.cpp#L2285)
has request-context, authentication/authorization, and listener-owned TLS
mechanisms, but no production constructor was found and it does not own a
storage reference. Its storage GET path does not internally forward: it returns
an error directing the caller to the legacy JSON port or HTTP
([source](../themis/wire_protocol_server.cpp#L1689)). Those component
mechanisms therefore do not establish storage authorization or deployed TLS.
For the bounded AQL slice, `startSecure()` cannot accept a listener until
listener-owned TLS, authentication, authorization, and the context-aware AQL
adapter are installed. Other domain adapters are not prerequisites and no
legacy AQL callback is selected by this secure path. A protected operation
rechecks effective encrypted transport and the provider-derived
principal/tenant binding, then passes an immutable request context to the AQL
backend only after policy explicitly allows the exact action/resource.
Authentication and authorization reject a transport revoke/re-trust transition
that occurs during provider execution. Revoking transport trust clears identity
and cursor state; cursor continuation is owner- and expiry-bound. This is
component-level proof for AQL, not proof of a production host. The server
rejects non-AQL operations on this secure path before their authorization or
backend callbacks, even if a non-AQL adapter was configured.
See the exact source findings and acceptance tasks in [ROADMAP.md](ROADMAP.md).

**Target:** Establish whether wire protocol is a supported product requirement.
If required, move the required storage-dispatch boundary into one canonical
`themis::wire` implementation, verify identity/resource authorization and
effective TLS at the host, bound worker/response handling and shutdown, then
remove the legacy JSON server and its dependent tests/examples/docs. If no
supported requirement exists, remove both wire integrations and their
documentation. Do not retain a compatibility façade or duplicate fallback.
The decision and acceptance criteria are tracked in [ROADMAP.md](ROADMAP.md).

### Wire listener host composition (2026-12-04)

[`src/main_server.cpp`](../../src/main_server.cpp#L1977) constructs and starts
the HTTP server; searches of
`src/main_server.cpp`, `src/main.cpp`, and production `src/server/*.cpp` found
no construction of either wire-server class. Both implementation files appear
in [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt#L3082), which proves build
inclusion only. Focused wire TLS/authz and handler tests exercise component
behavior; registration or test-source existence does not prove production
startup. The newer component's focused test source includes TLS startup and
handshake cases ([test source](../../tests/themis/test_themis_wire_protocol_server.cpp#L860))
and authorization cases ([test source](../../tests/themis/test_themis_wire_protocol_server.cpp#L1386));
registration is in [`tests/themis/CMakeLists.txt`](../../tests/themis/CMakeLists.txt#L29).
No test was run for this trace.

This distinction also limits all later references in this document to
“wire sessions,” “native clients,” and supported operations: they describe
source-level component behavior or a target, not a deployed product contract.

## Komponenten

### 2. Architecture Surfaces

| Surface | Source files |
|---|---|
| Core wire protocol server/session handling | `wire_protocol_server.cpp`, `wire_protocol_helpers.cpp` |
| Connection reuse and pooling | `wire_protocol_connection_pool.cpp` |
| Protocol variants and transport adapters | `wire_protocol_v2.cpp`, `wire_protocol_server_ws.cpp`, `udp_fast_path.cpp`, `udp_server.cpp`, `quic_transport.cpp`, `grpc_transport.cpp` |
| Timeout, backpressure, and failure control | `socket_timeout_manager.cpp`, `adaptive_circuit_breaker.cpp` |
| Throughput/serialization optimizations | `wire_protocol_batch.cpp`, `wire_protocol_zero_copy.cpp`, `connection_compression.cpp` |
| Routing/topology/load balancing | `geo_topology_router.cpp`, `raft_load_balancer.cpp` |
| Mesh/audit/runtime-adaptive helpers | `service_mesh.cpp`, `envoy_xds.cpp`, `network_audit_log.cpp`, `adaptive_io_scaler.h` |

## Datenfluss

## Sequenz (kritischer Ablauf)

```mermaid
flowchart LR
  subgraph host["Inspected production host path"]
    main["src/main_server.cpp"] --> http["HttpServer<br/>constructed and started"]
  end
  subgraph wire["Wire source components<br/>no production host caller found"]
    json["themis::network::WireProtocolServer<br/>legacy JSON/TCP"]
    proto["themis::wire::WireProtocolServer<br/>Protobuf-oriented"]
  end
  cmake["cmake/CMakeLists.txt<br/>source inclusion only"]
  cmake -. "build inclusion only" .-> json
  cmake -. "build inclusion only" .-> proto
```

**Interpretation:** The diagram shows the inspected `HttpServer` host path and
separately compiled wire components. It intentionally shows no runtime
connection from the host to either wire implementation.

### 3. Runtime Control Flow

1. Accept connection and parse frames in wire session context.
   The accept path resolves and retains one numeric peer address. Endpoint
   resolution failure closes the accepted socket, increments rejection
   statistics, and does not invent a `client_ip=unknown` value.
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
| TCP GET / worker BATCH_GET | [`handleAccept/start`](wire_protocol_server.cpp#L968) → [`asyncReadHeader`](wire_protocol_server.cpp#L1137) → payload/optional CRC → [`handleMessage`](wire_protocol_server.cpp#L1510). Header is 12 bytes: `TMDB`, version byte, opcode byte, BE flags/u32 payload length; bit `0x0004` skips CRC. [`GET`](wire_protocol_server.cpp#L1886) checks session auth then calls injected storage inline; [`BATCH_GET`](wire_protocol_server.cpp#L2105) uses `multiGet` after worker dispatch. Values become parsed JSON or strings; batch replies carry keys and found/not-found counts. | Receive buffers belong to Session. [`dispatchToWorkerPool`](wire_protocol_server.cpp#L1448) now copies the admitted payload and uses an atomic single-flight gate; worker-backed opcodes defer the next socket read until completion is posted to the I/O context, so another frame cannot overwrite the active worker input. Worker exceptions become protocol errors before read re-arm. Actual listener barriers, reversed completion and race-build evidence remain open. [`asyncWriteResponse/doWrite`](wire_protocol_server.cpp#L1694) copy bytes and retain a shared active buffer through completion, but send only JSON, with no wire length/opcode/request ID. Concurrent response ordering remains **NET-FLOW-02**. |

The protocol compatibility paths were audited separately from the worker
admission change. `AUTH_REQUEST` `0x03` is still emitted by the Go, Java, Rust
and TypeScript SDKs, while Python and protocol documentation also use the
`0x04` response form; retaining both opcodes is therefore intentional. The
zero-copy send API retains fallback for Windows, unsupported file/socket
combinations, sub-threshold payloads and kernels without `sendfile`; these are
live portability paths rather than obsolete duplicate wiring.
| TCP → WebSocket GET (text and binary) | With compile/runtime upgrade gates, [`asyncUpgradeToWebSocket`](wire_protocol_server.cpp#L1285) moves the accepted socket into a new WS Session. [`text dispatch`](wire_protocol_server_ws.cpp#L286) consumes JSON `id/type/payload`; GET returns correlated `get_response` with a string value. [`binary dispatch`](wire_protocol_server_ws.cpp#L596) consumes a parsed `TMDB` frame with JSON GET input; [`binary GET`](wire_protocol_server_ws.cpp#L489) returns Protobuf status/bytes in a `0x90` frame. Errors instead contain JSON in a `0x80` frame. | Binary payload pointers borrow the copied input vector only for synchronous dispatch. [`response builder`](wire_protocol_server_ws.cpp#L435) adds a header, unlike TCP; the public header's “same encoding” claim is not demonstrated. Upgrade transfers IP/audit/socket state, not TCP authenticated/tenant state; the inspected WS dispatch has no auth handshake/guard. [`send/onWrite`](wire_protocol_server_ws.cpp#L636) retain queued strings until completion, without a queue cap; write error marks inactive but does not itself close/remove tracking. **NET-FLOW-02/03**, plus the existing identity task. |
| UDP ingestion → injected callback → ACK | [`doReceive`](udp_server.cpp#L213) copies bytes and sender before re-arming. [`handleDatagram`](udp_server.cpp#L260) consumes `TM`, version/opcode, BE u32 sequence, flags and BE u16 length (11-byte header), builds owning [`UdpPacket`](../../include/network/udp_server.h#L130), then optionally sends an 8-byte `TA/status/sequence` ACK. [`dispatchPacket`](udp_server.cpp#L452) invokes `PacketHandler = function<void(const UdpPacket&)>` directly or copies into the timed batch; no storage consumer is wired here. | `OK` means receipt/acceptance, not durable effect: ACK precedes queue insertion/callback; absent handlers discard and exceptions only log. Counters called `*_ingested` advance before handler success. Callback references are borrowed for the invocation; retaining bytes requires a copy. Dedup keys use IP+sequence, not source port, despite recording the port; unrelated same-IP senders can collide. Batch storage has no count/byte cap. **NET-FLOW-04**. |

## Fehlerpfade und Resilienz

### Framing, deadline, pressure and shutdown edges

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

### Composition, build and test evidence

[`WireProtocolServer`'s constructor](wire_protocol_server.cpp#L382) retains typed
shared storage/index/transaction/query dependencies; Session retains a raw server
pointer. The inspected `src/main_server.cpp`, `src/main.cpp` and production
`src/server/*.cpp` contain no wire-server construction reference; the running
host path is HTTP. This is bounded source evidence, not proof about external
consumers or deployed binaries. The production lists in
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
ownership of codecs/session/queues. Session dispatch now enforces one admitted
worker input by deferring reads; listener proofs, an explicit session-context
snapshot, and broader session/socket serialization remain required. Make
bounded completion/cancellation precede owner destruction. Connect only
selected domain operations after their existing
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
header and build searches. Focused WPD-11/WPD-12 tests were added; execution
was blocked by a concurrent vcpkg lock, so no fresh test result is claimed.

## Nicht-Ziele

- This architecture does not claim that either wire implementation is
  constructed, configured, or exposed by the production host.
- Build inclusion, declarations, and component tests are not a production
  protocol contract or evidence that either implementation is production-safe.
- The legacy JSON server is a removal/consolidation target, not a compatibility
  façade. The product requirement and conditional keep-or-remove path remain
  tracked in [`ROADMAP.md`](ROADMAP.md).

## 4. Integration Boundaries

| Direction | Integration |
|---|---|
| Component dependencies | The legacy JSON server retains injected storage/query/index/process/time-series collaborators; the newer Protobuf server exposes callback/context hooks but does not own storage. These are source APIs, not evidence of a product caller. |
| Production callers | None found for either wire-server constructor in inspected startup sources; HTTP server startup is separate. External consumers and deployment configuration were not established by this trace. |
| Complements | HTTP/REST and higher-level gRPC service layers outside this module |

## 5. Concurrency Model

- Each session uses asynchronous socket operations on the server's shared Asio I/O context; it does not own a dedicated connection thread.
- Heavy handlers use a single-flight session gate and worker completion re-arms the next read on the I/O context, preventing a pipelined frame from overwriting active worker input (NET-FLOW-01 source closure; listener/race proof remains open).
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

## Verweise

- [Network API guide](API.md)
- [Network roadmap and wire acceptance](ROADMAP.md)
- [Server composition plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md)
- [Production startup](../../src/main_server.cpp#L1977)
- [Build source inclusion](../../cmake/CMakeLists.txt#L3082)
- [Focused `themis::wire` test source](../../tests/themis/test_themis_wire_protocol_server.cpp)
