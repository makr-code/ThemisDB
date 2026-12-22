---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# WAL-U1 canonical entity end-to-end reopen test plan

## Scope

Add one focused case to the existing local mTLS WAL HTTP transport suite.
Reuse the production primary transaction, outbox relay, WAL manager, shipper,
receiver API, atomic RocksDB replica apply callback, and write-concern
coordinator.

## Acceptance checks

- Primary transaction atomically commits entity, secondary index, canonical OCC
  marker, and pending entity WAL outbox state.
- Primary RocksDB and WALManager close and recover before relay publication.
- Relay reuses the durable stable operation ID/LSN after WAL reopen.
- Real local mTLS ships the canonical entity entry to the receiver.
- Receiver entity, index, OCC marker, idempotency marker, and cursor are present.
- Sender ACK state and its runtime cursor recover after shipper reopen.
- MAJORITY WriteConcern reports the expected two participants acknowledged.

## Verification

- Build only the existing focused HTTP transport target through CMake Tools in
  `F:\CopilotSessionBuilds\ThemisDB\wal-u1-worktree\build`.
- Run only the new GoogleTest case, then its focused CTest registration.
