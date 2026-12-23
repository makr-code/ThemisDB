---
Author: "ThemisDB Team"
Created: "2026-12-20"
Last Updated: "2026-12-20"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# WAL-U1 Raft shared owner plan

## Acceptance criteria

- One `WALManagerSharedOwner` directory physically owns Raft stream records.
- `RaftLog` rejects simultaneous dedicated journal path and shared owner.
- The Raft codec accepts only exact versioned journal payload records.
- Log entry, hard-state, commit, truncation and snapshot compaction state recover
  after strict close/reopen.
- Shared compaction appends an authoritative logical checkpoint; it does not
  rewrite the physical shared WAL.
- Existing dedicated `RaftLog` construction remains unchanged until an explicit
  migration config selects the shared stream.
- No second Raft journal is appended when shared mode is active.

## Affected surfaces

- `include/sharding/wal_manager.h`, `src/sharding/wal_manager.cpp`
- `include/sharding/raft_log.h`, `src/sharding/raft_log.cpp`
- `include/sharding/raft_state.h`, `src/sharding/raft_state.cpp`
- focused WAL and Raft persistence/restart tests
- sharding and root roadmap/architecture evidence

## Verification

- focused `test_wal_type_domains` and Raft persistence targets
- direct GTest runs with `--gtest_fail_if_no_test_linked`
- `git diff --check`
