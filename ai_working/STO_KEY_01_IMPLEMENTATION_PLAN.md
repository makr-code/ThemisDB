---
Author: "ThemisDB Team"
Created: "2026-12-31"
Last Updated: "2026-12-31"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "ThemisDB coding agent"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# STO-KEY-01 implementation plan

## Scope

- Replace `KeySchema`'s silent parser fallbacks with one strict canonical
  parser result and explicit invalid/missing outcomes.
- Reject reserved separators in formatter components.
- Migrate the production vector/query consumers found through clangd symbol
  references, remove unprefixed QueryEngine reads/scans, and update focused
  key/index tests.
- Update storage API/architecture/roadmap evidence. Do not add an alias,
  wrapper, dual read, or runtime migration fallback.

## Acceptance

- Every accepted key matches its exact canonical grammar and all malformed,
  unknown, incomplete, or colon-bearing forms are rejected.
- Supported canonical formatting remains byte-for-byte stable.
- No production parser call silently accepts an unprefixed key.
- Query and vector tests compile and pass through their smallest existing
  targets.
- `graph:v2:` and PropertyGraph scoped keys stay outside `KeySchema`; QueryEngine
  reads them only through `GraphIndexManager`'s selected exact mode.

## Follow-up boundary (2026-12-31)

- Keep `KeySchema` as the entity/index delimiter grammar.
- Keep length-prefixed graph-v2 and PropertyGraph scoped keys in their graph
  subsystem-owned domains, with no reconstruction or lossy parser fallback.
- Reassess completion conservatively as in progress until migration,
  collision, rollback, reopen, and benchmark evidence is executed.

## Validation

1. Use the existing focused storage-key / secondary-index build scope.
2. Build the exact focused target and run its registered CTest.
3. Build the smallest query/vector target if source changes require it.
4. Record commands and outcomes in `src/storage/ROADMAP.md`.
