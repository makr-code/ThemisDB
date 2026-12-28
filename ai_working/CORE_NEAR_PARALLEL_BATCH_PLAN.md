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

# Core-Near Parallel Batch Plan

## Dependency order

1. Transaction-integrated canonical CDC outbox coverage.
2. Storage restore publication and rollback safety.
3. Secondary-index staged write/conflict visibility.
4. CDC host lifecycle consumers, then benchmark and documentation evidence.

## Isolation

- Transaction agent owns transaction/outbox integration only.
- Storage agent owns restore/checkpoint staging only.
- Index agent owns secondary-index transaction visibility only.
- Existing CDC agents do not edit transaction/storage/index core files.

## Shared gates

- No production wrappers, mocks, stubs, simulations, or fallbacks.
- Focused real RocksDB/filesystem tests only.
- Build on F: with warm cache and exact targets.
- Update module roadmap/diary only after implementation and CTest evidence.

## Acceptance summaries

- Transaction: every supported staged entity/graph mutation has one canonical
  outbox record in the same RocksDB transaction; rollback leaves none.
- Storage: failed restore never replaces published storage; only fully validated
  staging state is promoted.
- Index: staged writes/conflicts are visible to index validation without
  weakening committed-path error identity.
