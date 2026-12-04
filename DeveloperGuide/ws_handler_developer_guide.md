---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-12-04"
Status: "deprecated"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: level2
SOT domain: module-behavior
Canonical references: `src/server/API.md`, `src/server/ARCHITECTURE.md`, `src/server/ROADMAP.md`, `include/server/websocket_session.h`, `src/server/websocket_session.cpp`, `src/api/ws_handler.cpp`, `src/network/ROADMAP.md`
Related milestone: DOC-WEEKLY-2026-W49

# WebSocket Handler Developer Guide (Deprecated)

This guide is retained as a historical landing page only. Its former
`ws_handler` API, event names, exceptions, payload descriptions, and retry
examples were not supported by the current implementation and must not be used
as integration guidance.

Use the source-backed [server API contract](../src/server/API.md#http-websocket-ingress-authorization-and-delivery-boundaries)
for current HTTP WebSocket ingress, authorization, message-size, queue, and
delivery boundaries; see the [server architecture](../src/server/ARCHITECTURE.md)
and [server roadmap](../src/server/ROADMAP.md) for ownership and open work.
The separate wire-protocol WebSocket ingress is documented in the
[network roadmap](../src/network/ROADMAP.md#in-progress). Consult the
corresponding headers and implementation before relying on behavior. No
runtime tests were run for this documentation alignment.
