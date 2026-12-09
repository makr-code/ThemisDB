---
Author: "ThemisDB Team"
Created: "2026-12-08"
Last Updated: "2026-12-09"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# 2PC/Raft/DB remaining-gate execution

## Gate 1: participant COMMIT/WAL crash recovery

Acceptance:

- Drive a real 2PC COMMIT through the participant's Raft-backed DB apply callback.
- SIGKILL the participant only after the DB receipt, entity, MVCC version, and
  watermark are durable, but before the callback returns and before participant
  `COMMIT_TX` is written.
- Restart the participant with the same DB, Raft journal, and participant WAL;
  recover the coordinator's durable COMMIT and redeliver the exact timestamp.
- Verify one participant COMMIT intent and terminal COMMIT, no ABORT, one
  coordinator decision/completion, and unchanged original receipt identity.
- Register a focused Linux CTest and record exact build/test evidence.

## Execution status

The Linux process-recovery test and focused CTest registration are drafted in
`tests/sharding/test_dis10_real_transport_process_recovery.cpp` and
`tests/sharding/CMakeLists.txt`. They are not accepted as complete yet. WSL2
with CMake, Ninja, and GCC is available, but no existing Linux CMake build was
found in the repository. CMake Tools indicates the current configuration is
`benchmarks`; its target listing does not include this Linux-only target. The
earlier Windows Debug analytics-test build is no longer active. Run the test
from a dedicated Linux/WSL CMake Tools configuration, then fix any failures
and record exact build/test results before updating the module roadmap.

## Remaining gates and sequencing

1. DB-apply/receipt interruption and idempotent retry boundaries.
2. Coordinated DB/Raft/2PC snapshot activation and crash-atomic recovery.
3. Durable per-shard database ownership and generation authority.
4. Production server composition and readiness gating, only after item 3.
5. RAID/Raft writes, only after the MIRROR/shared-nothing and membership
   contracts are approved and demonstrated.

`docs/architecture/ADR-sharding-peer-identity-genesis.md` is
PROPOSED/UNAPPROVED. Do not bind the resolver to the global server DB or claim
ownership, coordinated snapshot, production-wiring, or RAID completion without
the required reviewed design and evidence.
