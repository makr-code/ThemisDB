---
Author: "ThemisDB Team"
Created: "2026-12-15"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# WAL-U1 entity primary outbox plan

## Acceptance criteria

- Every replication-enabled entity PUT, DELETE, batch and NDJSON mutation stages a versioned
  internal outbox record under
  `__themis_internal/entity_wal_outbox/...` in the same RocksDB transaction as
  entity, index, OCC and history updates.
- Monotonic operation IDs are allocated inside that transaction, so rollback
  leaves neither a consumed sequence nor an orphan WAL publication.
- After the primary commit, one serialized relay publishes pending records in
  operation order through an idempotent `WALManager` append keyed by the
  operation ID.
- External WAL append followed by an atomic RocksDB pending-to-published state
  transition occurs before write-concern acknowledgement is awaited.
- Restart drains all pending records immediately. A crash after WAL append but
  before the state transition reuses the original LSN instead of duplicating
  the external WAL record.
- ONE waits for synchronous local WAL publication but does not wait for a
  remote acknowledgement. Replication-disabled ONE and validation-only batches
  retain no-WAL behavior.

## Affected production files

- `include/storage/entity_wal_outbox_schema.h`
- `include/transaction/transaction_manager.h`
- `src/transaction/transaction_manager.cpp`
- `include/sharding/entity_wal_outbox.h`
- `src/sharding/entity_wal_outbox.cpp`
- `include/sharding/wal_manager.h`
- `src/sharding/wal_manager.cpp`
- `include/server/entity_api_handler.h`
- `src/server/entity_api_handler.cpp`
- `include/server/http_server.h`
- `src/server/http_server.cpp`
- `src/main_server.cpp`
- CMake source lists

## Focused tests

- Transaction rollback and commit atomicity for the internal sequence and
  outbox record.
- WAL idempotent append reuse before and after manager reopen.
- Relay restart reconciliation and ordered stronger-concern publication.
- Existing entity API stronger-concern, ONE and failure-path regressions.

## Verification boundary

- Configure, build and test only through
  `F:\CopilotSessionBuilds\ThemisDB\wal-u1-worktree\build`.
- This closes the local primary RocksDB-to-logical-WAL crash gap. It does not
  claim a cross-machine atomic commit, a durable quorum acknowledgement, or
  network E2E recovery beyond the existing shipper and receiver contracts.
