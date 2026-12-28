---
Author: "ThemisDB Team"
Created: "2026-12-27"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Outer-Layer P0 Batch Plan

## Streams

1. Server partial-startup resource unwind.
2. Query terminal outcome and storage failure truth.
3. Index scan/get failure identity propagation.

## Dependencies

- Transaction batch remains the authority for commit/outbox behavior.
- Storage batch remains the authority for restore/lifecycle behavior.
- Index staged-write batch remains the authority for transaction visibility.
- Outer-layer agents consume only stable core contracts and must not duplicate
  or replace them.

## Gates

- Reverse-order resource cleanup with idempotent shutdown.
- No success-shaped query/index result after cancellation, storage failure or
  truncation that the contract does not explicitly permit.
- No stale or fallback scan path.
- Focused real fault-injection tests and exact target CTest evidence on F:.
- No roadmap/diary changes inside subagents.
