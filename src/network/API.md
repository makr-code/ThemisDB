---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-16"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Network Module API Guide

## Scope and canonical interfaces

This page indexes the public network-facing contracts. The declarations in
[`include/network/`](../../include/network/) are authoritative; this guide
does not add a protocol compatibility promise beyond those declarations.
Application API endpoints and query language semantics are outside
`src/network/`.

**Review provenance:** level1; SOT: module-behavior / api-contract; milestone
`DOC-WEEKLY-2026-49`. Source trace updated 2026-12-04. This page describes
component APIs, not production startup or deployment support.

## Principal interfaces

| Interface | Contract and caller responsibility |
|---|---|
| `themis::network::WireProtocolServer` — [`wire_protocol_server.h`](../../include/network/wire_protocol_server.h) | Legacy JSON/TCP component API. Source defaults include port 8766, frame limits, per-IP connection limits, timeouts, and authentication configuration. Its constructor retains injected application dependencies. Worker-backed operations are single-flight per session: the next read is deferred until completion is posted to the I/O context. This implementation has no production host caller in the inspected startup sources; the configured TLS check does not wrap its accepted plain TCP socket. Do not treat this API as a deployed or production-safe listener. |
| `themis::wire::WireProtocolServer` — [`wire_protocol_server.hpp`](../../include/themis/network/wire_protocol_server.hpp) | Separate Protobuf-oriented component with request-context, authentication/authorization, and listener-TLS hooks. The bounded `startSecure()` contract requires listener-owned TLS, authentication/authorization providers, and a context-aware AQL adapter; it rejects other configured domains before policy/backend invocation. Protected AQL requests revalidate effective transport trust and the verified principal/tenant binding, then invoke the backend only after explicit action/resource authorization. No legacy AQL callback is selected as a fallback. The component does not own storage; GET still returns an error directing callers to the legacy JSON port or HTTP. No production host construction was found, so this component slice does not establish product availability. |
| `NetworkErrorCode` — [`network_api_contract.h`](../../include/network/network_api_contract.h) | Declared canonical categories for protocol/frame, auth/session, transport, rate/backpressure, routing, connection-limit, and internal failures. This header is a normative contract; it does not imply every current server handler maps its numeric `sendError()` responses to the enum. |
| `PacketParser` / `PacketBuilder` — [`wire_protocol.h`](../../include/network/wire_protocol.h) | Standalone stateless packet parser/builder for the `0xDB 0x01` framing format: two magic bytes, one type byte, a four-byte big-endian payload length, then payload. Parsing raises `ParseError` for malformed, truncated, or oversized input. Do not assume this helper’s frame layout is interchangeable with every `WireProtocolServer` session/opcode format. |
| `UDPServer` — [`udp_server.h`](../../include/network/udp_server.h) | Fire-and-forget ingestion for METRIC, LOG, EVENT, BATCH, and PING. Handler invocation is on an internal dispatch thread. ACKs are optional; UDP delivery and ordering are not guaranteed. |
| `QuicTransport` — [`quic_transport.h`](../../include/network/quic_transport.h) | Optional QUIC wire-protocol transport, compiled with `THEMIS_ENABLE_HTTP3`; uses TLS 1.3 and configured certificate/key material. Do not call start/stop concurrently. |
| `WireProtocolConnectionPool` — [`wire_protocol_connection_pool.h`](../../include/network/wire_protocol_connection_pool.h) | Client-side per-target TCP connection reuse. `acquireConnection()` returns a move-only RAII handle or throws on acquisition failure/timeout. The legacy `socket()` accessor is unavailable for SSL connections; use `socketWrapper()`. |
| `GeoTopologyRouter` — [`geo_topology_router.h`](../../include/network/geo_topology_router.h) | Chooses among healthy shard endpoints using configured locality, latency hints, or round-robin policy. Returns an empty string when no endpoint is eligible; callers own connection establishment. |
| `NetworkObservabilityRegistry` — [`network_observability.h`](../../include/network/network_observability.h) | Optional process-wide event sink and counters. Register a thread-safe sink before starting I/O; registration is non-owning, and the default null sink discards events. |

## Validation and error handling

The legacy wire GET and WebSocket GET/BINARY_GET handlers preserve checked
storage outcomes: a confirmed missing key is `not_found`, while backend,
closed, corruption, or timeout failures are protocol errors rather than
not-found. `BATCH_GET` emits one item per input and includes `error_count`;
per-key backend errors carry an item error and are not counted as missing keys.

Accepted legacy wire sessions now carry the peer address resolved during
accept; endpoint unavailability is a connection rejection rather than a
`"unknown"` address value. `Session::getRemoteIP()` returns that retained
address and no longer performs a second socket lookup.

Frame validation and authentication behavior are implementation-specific and
must be checked per handler. A session check does not establish trusted
principal, tenant, or resource authorization; the legacy JSON path currently
has no provider-based resource-policy call. Consult each class's header and
implementation before making claims about a handler, default, or error mapping.
For `themis::wire`, `setCredentialTransportTrusted(false)` is a revocation:
it clears the authenticated principal and cursor state. A later protected
operation fails closed until authentication succeeds again. Authorization
providers must explicitly allow the exact action/resource pair; an absent or
throwing provider denies without backend invocation.

The two `WireProtocolServer` classes are not interchangeable. Build inclusion
and registered component tests do not establish a product listener. For the
source-backed host-composition status and the conditional remove/consolidate
acceptance, see [`ARCHITECTURE.md`](ARCHITECTURE.md) and
[`ROADMAP.md`](ROADMAP.md).

`PacketParser::parse()` is a separate API contract: it validates its own
seven-byte minimum framing header, magic, payload size, and available bytes.
Do not treat that helper as a complete substitute for session authentication,
opcode dispatch, or transport lifecycle.

## Compatibility guidance

`network_api_contract.h` states that its contracts are stable within the v1.x
major line; that declaration does not establish a supported product listener
or require retaining the legacy JSON implementation. Resolve the product
requirement and canonical implementation through [`ROADMAP.md`](ROADMAP.md)
before making a wire compatibility promise. If wire remains supported, document
and review any migration; do not retain a compatibility façade or duplicate
fallback solely to preserve the legacy implementation.

See [`IMPLEMENTATION.md`](IMPLEMENTATION.md) for lifecycle and
[`MODULE_GUIDE.md`](MODULE_GUIDE.md) for focused test commands.

**Wire compatibility retained:** opcode `0x03` is the `AUTH_REQUEST` value used
by current native SDKs, and `0x04` remains the documented `AUTH_RESPONSE` value.
Both are accepted until an approved versioned migration changes the client
contract. `writeToWithSendfile()` likewise keeps its platform/threshold/kernel
copy-based fallbacks because they are required when zero-copy transfer is not
available; inability to write still returns a syscall error.
