# CDC WebSocket Fail-Closed Plan

Scope: `src/cdc/cdc_ws_handler.cpp`, `include/cdc/cdc_ws_handler.h`,
`src/cdc/consumer_group.cpp`, focused CDC APIs/tests, and
`src/cdc/ROADMAP.md`.

Acceptance:
- Partition lookup and offset-read failures reject/stop the affected
  subscription without delivery or silent cursor reset.
- ACKs cannot exceed delivered sequence; pending state and cursor advance only
  after successful durable group-offset persistence.
- Consumer-group offset writes explicitly use WAL with synchronous sync.
- Cover missing/deleted groups, non-owned partitions, read/write failures,
  out-of-range ACK, backpressure, reconnect/restart, and transport registration.

Plan:
1. Make offset parsing/write durability and WebSocket state transitions
   exception-safe and fail-closed.
2. Extend focused CDC tests with deterministic RocksDB fault injection.
3. Build the exact focused CDC targets in
   `F:\CopilotSessionBuilds\ThemisDB`; run affected CTests.
4. Update the CDC roadmap only with commands and executed evidence.

The plan preserves unrelated dirty worktree content and does not add
compatibility wrappers.
