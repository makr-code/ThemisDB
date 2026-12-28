---
Author: "ThemisDB Contributors"
Created: "2026-12-28"
Last Updated: "2026-12-28"
Status: "blocked"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "../include/security/ai_snapshot_cleanup.h"
  - "../src/server/ROADMAP.md"
  - "../src/storage/ROADMAP.md"
  - "../src/transaction/ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B17: MCP snapshot-cleanup publication gate

## Decision

Stop. `ai_cleanup_snapshots` must not be published as a production mutation.
`AiSnapshotCleanupJob` implements retention deletion, but the host has no
single trusted snapshot-owner identity, exact authorization scope, active
snapshot-pin fence, restore/create coordination, durable idempotency record or
typed cleanup-error propagation suitable for an MCP approval action.

## Required production provider contract before resuming

- One host-owned `SnapshotCleanupOperation` owns the configured snapshot root.
- Exact principal, tenant and `snapshot:cleanup` policy grant with a current
  credential and delayed-approval binding.
- Immutable ownership manifest binding every deletable path to snapshot IDs and
  the creating operation; reject symlinks, cross-root paths and unknown files.
- Coordination fence with snapshot create/install/restore and active snapshot
  pins; no delete while a snapshot is staged, pinned, restored or referenced.
- Idempotent request ID and durable terminal result.
- Typed per-entry errors, partial completion, retry status and audit evidence.
- Abort with no partial deletion when preflight cannot prove the candidate set.
- Bounded candidate count/bytes and cooperative timeout/cancellation before
  each filesystem deletion.

## Prohibited paths

- Calling `AiSnapshotCleanupJob::runCleanup()` directly from MCP.
- Inferring authorization from the MCP `admin` token.
- Treating retention policy as operation authorization.
- Reporting success after best-effort partial deletion.
- Preserving the current unavailable tool behind a compatibility or mock path.

## Current disposition

Keep the local unavailable mutation out of network MCP and retain the explicit
roadmap gap until the provider contract above is implemented and reviewed.
