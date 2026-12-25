---
Author: "ThemisDB Team"
Created: "2026-12-24"
Last Updated: "2026-12-24"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# CDC SSE Single-Owner Plan

Scope: `include/server/changefeed_api_handler.h`,
`src/server/changefeed_api_handler.cpp`, `include/server/http_server.h`,
`src/server/http_server.cpp`, CMake registration, focused SSE tests, and
`src/cdc/ROADMAP.md`.

Acceptance:

1. One polling owner delivers bounded backlog and live events from one cursor.
2. `from_seq` and `Last-Event-ID` resume in the same strict replay contract.
3. No callback queue competes with a parallel `SseConnectionManager` poller.
4. Output bytes and tracked delivery events have explicit hard limits.
5. ACK tracking occurs only for actually emitted events.
6. Obsolete SSE manager production code and registrations are removed.

Validation:

- Build exact async-SSE and real HTTP SSE targets.
- Run focused async, callback-lifetime, authorization and two network CTests.
- Update CDC roadmap only after executed evidence.
