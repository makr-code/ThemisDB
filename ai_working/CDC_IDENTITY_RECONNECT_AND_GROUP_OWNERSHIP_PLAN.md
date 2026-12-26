---
Author: "ThemisDB Team"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# CDC Identity Reconnect and Group Ownership Plan

## Acceptance criteria

- A tenant-scoped WebSocket group ACK persists and resumes after reconnect
  without exposing another tenant's or principal's state.
- Internal WebSocket subscription identity remains collision-safe and rejects
  mismatched ACK identity without publishing an unauthorized event.
- Consumer-group partition ownership rejects stale or overlapping owners and
  recovers complete in-flight state after restart according to a durable lease.
- Focused CDC handler, WebSocket network, and consumer-group CTests pass.

## Affected files

- `include/cdc/cdc_ws_handler.h`
- `src/cdc/cdc_ws_handler.cpp`
- `src/server/websocket_session.cpp`
- `tests/cdc/test_cdc_ws_handler.cpp`
- `tests/server/test_cdc_websocket_network.cpp`
- `include/cdc/consumer_group.h`
- `src/cdc/consumer_group.cpp`
- `tests/cdc/test_cdc_consumer_group.cpp`

## Verification

- Build exact targets on `F:\CopilotSessionBuilds\ThemisDB` with warm sccache.
- Run only the registered handler, WebSocket network, and consumer-group CTests.
- Run `git diff --check` and documentation metadata validation.
