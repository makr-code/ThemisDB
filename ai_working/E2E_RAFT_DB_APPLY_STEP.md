---
Author: "ThemisDB Team"
Created: "2026-11-26"
Last Updated: "2026-11-26"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Raft-backed entity apply: implementation step

## Scope

Add a production local-DB apply primitive for versioned entity PUT/DELETE Raft
commands. Each mutation, its secondary-index changes, and the persisted
`(generation, index, term)` applied watermark must commit in one synchronous-WAL
RocksDB transaction.

The configured generation is shared by every member of one shard group. Genesis
initialization is allowed only for a demonstrably empty database. Existing
non-empty databases require a coordinated application snapshot; this step does
not infer or migrate their state.

## Acceptance checks

- Reject malformed/unsupported commands, invalid identities, generation
  mismatches, log gaps, regressing terms, and conflicting replays without
  advancing the watermark.
- Apply entity and index mutations atomically with the watermark; a failed
  entity/index operation leaves both unchanged.
- Treat an exact replay of the most recently applied `(index, term, command)`
  as idempotent, and reject a conflicting replay.
- Reopen the database and recover the same watermark and entity state.
- Keep Raft leader/follower dispatch, startup replay, production server wiring,
  2PC coordination, and cross-component snapshot activation as explicit
  follow-up gates; this step alone does not enable `enable_raft_consensus`.
