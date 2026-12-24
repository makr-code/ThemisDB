# CDC transport completion hardening plan

Affected files: `include/cdc/cdc_delivery_contract.h`, `include/cdc/cdc_metrics.h`,
`include/cdc/ws_transport.h`, `src/cdc/ws_transport.cpp`,
`src/cdc/delivery_tracker.cpp`, `src/server/changefeed_api_handler.cpp`, focused CDC tests, and only after passing evidence `src/cdc/ROADMAP.md`.

Acceptance:
- Transport enqueue results distinguish accepted, provider-delivered, and failed; failure classes are retained.
- SSE/ACK completion requires tracker acceptance and durable ACK watermark verification.
- Metrics and diagnostics distinguish accepted, delivered, and acknowledged counts.
- Focused tests cover unavailable provider, send failure, ACK timeout/redelivery, and queue overflow.
- No edits to assigned WebSocket handler or changefeed/tenant buffer files.

Verification:
- Configure/build exact CDC targets in `F:\CopilotSessionBuilds\ThemisDB`.
- Run focused CTests for transport degradation, delivery tracker, metrics, diagnostics, and WebSocket CDC as applicable.
- Update module documentation only after those tests pass.
