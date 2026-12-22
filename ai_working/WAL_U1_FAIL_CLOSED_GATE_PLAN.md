---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# WAL-U1 fail-closed transport gate plan

## Acceptance criteria

- Dedicated WAL shipping rejects shared-WAL managers before any replica is
  registered or a network request can be sent.
- Snapshot transfer cannot report delivery success without a verified receiver
  apply protocol; unsupported calls return failure without sending bytes.
- Replication membership registration is not mistaken for data transport.
  Duplicate identities and endpoint replacement are rejected, and operations
  requiring unsupported source handoff or topology transition return failure.
- Existing entity/raw-key receiver validation remains the only supported apply
  representations; graph, vector, geo and CDC representations stay rejected.
- Focused regression tests and the affected F-drive CMake build pass.

## Affected surfaces

- `include/sharding/wal_manager.h`, `include/sharding/wal_shipper.h`
- `src/sharding/wal_shipper.cpp`
- `include/replication/replication_manager.h`,
  `src/replication/replication_manager.cpp`
- focused WAL and replication tests
- replication/sharding roadmap and architecture documentation

## Validation

- Build only the affected focused targets in the existing F-drive build tree.
- Run the focused WAL and replication CTests.
- Inspect `git diff --check`.
