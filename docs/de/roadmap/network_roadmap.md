---
Author: "ThemisDB Contributors"
Created: "2026-12-04"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../../src/network/ROADMAP.md"
  - "../../../src/network/ARCHITECTURE.md"
  - "../../../src/network/API.md"
  - "../../../src/network/wire_protocol_server.cpp"
  - "../../../src/themis/wire_protocol_server.cpp"
  - "../../../src/main_server.cpp"
  - "../../../cmake/CMakeLists.txt"
Related_Milestone: "DOC-MONTHLY-2026-12"
---

Exact model backend not verifiable from final document text alone.

# Network Roadmap Summary

> **Status warning:** This page is a downstream summary, not an independent
> readiness assessment or protocol contract. The previous “Production Ready”
> framing, “SCRAM/TLS production” closure, and claims that wire listeners are
> production-enabled are superseded. Current acceptance lives in the canonical
> [network module roadmap](../../../src/network/ROADMAP.md).

## Current wire-protocol status

Two wire-server implementations are present in source and build lists:

- The legacy `themis::network::WireProtocolServer` is the JSON/TCP component.
  Its inspected source checks shared-token configuration, accepts a
  client-supplied username, and sends accepted sessions through a plain
  `tcp::socket` path even when TLS configuration passes startup validation.
  Its storage handlers access the RocksDB wrapper directly; connection-level
  rate limiting, unbounded worker/response queues, and shutdown without an
  explicit tracked-session close/drain remain source-level gaps.
- The newer `themis::wire::WireProtocolServer` has request-context,
  authentication/authorization, and listener-TLS mechanisms in source, but it
  has no production host caller and no storage ownership. Its GET path returns
  an error directing callers to the legacy JSON port or HTTP rather than
  forwarding internally.

The inspected production startup constructs and starts `HttpServer`; no
production constructor for either wire-server implementation was found.
Compilation and focused component tests do not establish production startup,
deployment configuration, or runtime exposure. The legacy TLS/socket mismatch
is a source finding, not evidence of a deployed listener or exposure.

## Target decision

Whether wire protocol is a supported product requirement remains open. Follow
the single canonical [P1 composition decision](../../../src/network/ROADMAP.md#in-progress)
and the linked P0 identity/TLS and NET-FLOW acceptance:

1. If wire protocol is required, move required storage dispatch into one
   canonical `themis::wire` implementation; verify production host wiring,
   trusted identity/resource authorization, effective TLS, and bounded worker,
   response, and shutdown behavior; then remove the legacy JSON implementation
   and dependent tests, examples, and documentation.
2. If no supported requirement exists, remove both wire integrations and their
   documentation.

No compatibility façade or duplicate old fallback is a target. Do not select
either product outcome from this source trace alone.

## Canonical references

- [Network module architecture](../../../src/network/ARCHITECTURE.md)
- [Network module API](../../../src/network/API.md)
- [Network module roadmap and acceptance criteria](../../../src/network/ROADMAP.md)
- [Wire protocol source overview](../../architecture/wire-protocol.md)

The former April 2026 quarterly plan is superseded by the module roadmap; its
planned items and status checkmarks are not current evidence.
