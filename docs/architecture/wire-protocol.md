---
Author: "ThemisDB Contributors"
Created: "2026-12-04"
Last Updated: "2026-12-16"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../src/network/ARCHITECTURE.md"
  - "../../src/network/ROADMAP.md"
  - "../../src/network/API.md"
  - "../../include/network/wire_protocol_server.h"
  - "../../include/themis/network/wire_protocol_server.hpp"
  - "../../src/network/wire_protocol_server.cpp"
  - "../../src/themis/wire_protocol_server.cpp"
  - "../../src/main_server.cpp"
  - "../../cmake/CMakeLists.txt"
  - "../../tests/themis/test_themis_wire_protocol_server.cpp"
  - "../../tests/themis/CMakeLists.txt"
Related_Milestone: "DOC-MONTHLY-2026-12"
---

Exact model backend not verifiable from final document text alone.

# Wire Protocol: Source Implementations and Product Status

> **Status warning:** This page describes source-level implementations, not a
> production protocol contract. Do not rely on the former “Production Ready”
> status, server setup examples, authentication examples, or claimed opcode,
> framing, TLS/mTLS, multiplexing, and streaming guarantees. They were not
> established by the host trace and are superseded by this distinction.

## Current status

The source tree contains two different wire-server components:

- The legacy `themis::network::WireProtocolServer` is a JSON/TCP implementation
  with injected storage and other application dependencies. Its source config
  defaults include port 8766 and a wildcard IPv4 endpoint; this is a component
  default, **not evidence that a listener is deployed or externally exposed**.
- The newer `themis::wire::WireProtocolServer` is Protobuf-oriented and has
  request-context, authentication/authorization, and listener-TLS mechanisms
  in source. It has no storage ownership; its GET path returns an error
  directing callers to the legacy JSON port or HTTP rather than forwarding
  internally.

The inspected production startup constructs and starts `HttpServer`. No
production constructor for either wire-server class was found in the inspected
startup sources. Both implementation files appear in CMake source lists, but
build inclusion does not establish host composition, runtime configuration, or
a supported product feature. Focused component tests, including TLS/authz
coverage for the newer implementation
([test source](../../tests/themis/test_themis_wire_protocol_server.cpp#L860),
[test registration](../../tests/themis/CMakeLists.txt#L29)), likewise do not
prove a production listener. No test or deployment runtime was exercised for
this trace.

## Source-level distinctions and limits

The legacy implementation accepts a TLS-related configuration that can pass
startup validation, but the inspected accepted-session path uses a plain
`tcp::socket`, without TLS wrapping. Treat this as a source/configuration
mismatch—not as evidence of deployed cleartext exposure. Its shared
pre-shared-token check and client-supplied username do not provide
provider-based principal, tenant, or resource authorization; storage handlers
access the RocksDB wrapper directly. Its rate limiter is applied per accepted
TCP connection rather than to each operation. Worker and response queues have
no observed bounds, and shutdown waits for the worker pool without an explicit
tracked-session close/drain before owner teardown.

The newer component's source-level request context, authorization callbacks,
and TLS transport do not by themselves establish storage authorization or
effective production TLS: there is no production host caller, and its GET path
does not internally forward storage work. Component tests
are evidence only for the behavior they exercise, not for startup wiring,
end-to-end storage policy, or deployment safety.

The bounded `startSecure()` slice is limited to Protobuf `QUERY_AQL`: it
requires listener-owned TLS, a credential authentication provider, an explicit
authorization provider, and a context-aware AQL backend. AQL authorization
uses the provider-derived principal and tenant, the exact
`query_aql`/tenant resource tuple, and effective post-handshake transport
trust. Provider revalidation rejects transport revoke/re-trust transitions
during authentication or authorization. Policy denial or loss of transport
trust prevents backend invocation, and cursor continuation is bound to the
verified principal and expiry. No legacy callback is used as a fallback, and
non-AQL domain operations are
rejected before policy/backend invocation. This slice does not cover CRUD,
reconnect, external credential revocation, production host composition, or
deployment readiness; the parent P0 item therefore remains open.

See the module-local [architecture](../../src/network/ARCHITECTURE.md) for
source boundaries and the [network roadmap](../../src/network/ROADMAP.md) for
the current P0/P1 acceptance criteria. The declarations in the
[network API guide](../../src/network/API.md) describe component APIs and do
not add a product compatibility promise.

## Conditional target

The supported product requirement for wire protocol remains unproven. The
roadmap therefore keeps two mutually exclusive outcomes:

1. **If wire protocol is required:** move the required storage-dispatch boundary
   into one canonical `themis::wire` implementation; prove host composition,
   trusted identity/resource authorization, effective TLS, and bounded worker,
   response, and shutdown behavior; then remove the legacy JSON server and its
   dependent tests, examples, and documentation.
2. **If no supported requirement exists:** remove both wire integrations and
   their documentation.

Do not retain a compatibility façade or a duplicate old fallback. This
publication is downstream of the module sources and roadmap; it is not an
independent protocol specification.
