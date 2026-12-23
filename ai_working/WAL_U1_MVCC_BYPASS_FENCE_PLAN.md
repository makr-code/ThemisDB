---
Author: "ThemisDB Team"
Created: "2026-12-19"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# WAL-U1 MVCC bypass fence plan

## Gap

The canonical entity HTTP path stages one transaction-owned outbox record per
entity mutation, but every other `TransactionManager` consumer can commit entity
mutations without that record. On an active canonical-replication host this is a
false-success bypass. Graph/vector/geo/replica representations remain
intentionally unsupported by the canonical entity transport.

## Small production block

1. Add a startup-only `TransactionManager` requirement that each committed
   entity mutation has exactly one staged entity WAL outbox record.
2. Restore both counts across savepoint rollback and reject mismatches before
   RocksDB commit; rollback-confirmed rejection must not expose entity, index,
   OCC, CDC or outbox state.
3. Enable the requirement only after the configured WAL shipper is fully
   constructed and healthy; invalid requested replication configuration fails
   startup instead of degrading to local-only semantics.
4. Keep graph, vector, geo and CDC transport domains fail-closed/unsupported and
   document that they are separate from this entity-v1 block.

## Verification

- Real-RocksDB transaction tests for mismatch rollback, exact staged commit, and
  savepoint count restoration.
- Focused transaction and WAL builds/tests in
  `F:\CopilotSessionBuilds\ThemisDB\wal-u1-worktree\build`.
- Focused server build and `git diff --check`.
