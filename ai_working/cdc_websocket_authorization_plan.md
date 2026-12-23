# CDC WebSocket authorization hardening plan

## Scope

Close the server P0 gap for dedicated and generic CDC WebSocket admission,
subscription, and delivery authorization.

## Acceptance

- Dedicated CDC upgrades require the current `cdc:subscribe` scope and a
  verified nonempty principal/tenant.
- `/v2/changes` upgrades name one exact collection and require its exact
  tenant/collection read grant; global or caller-selected prefixes are denied.
- Every CDC subscribe/ACK/unsubscribe frame and every event poll/delivery
  revalidates the current credential plus exact collection policy.
- Revocation or credential/policy change stops registration and event delivery.
- Session destruction, read/write failure, and server close remove or close
  manager-owned sessions deterministically.
- Real TCP/HTTP WebSocket tests cover missing scope, insufficient scope,
  revocation, cross-tenant collection denial, zero event delivery, and lifecycle.

## Files

- `include/api/ws_handler.h`, `src/api/ws_handler.cpp`
- `include/server/websocket_session.h`, `src/server/websocket_session.cpp`
- `include/cdc/cdc_ws_handler.h`, `src/cdc/cdc_ws_handler.cpp`
- `include/server/route_auth_policy.h`, `src/server/http_server.cpp`
- focused network and protocol tests
- server/CDC API, architecture, roadmap, and trust evidence

## Verification

Do not build or run tests in this work item, per explicit user instruction.
Record the exact focused targets and CTest names for later execution.
