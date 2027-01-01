---
Author: "ThemisDB Team"
Created: "2026-12-29"
Last Updated: "2026-12-29"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Core Error-Contract Parallel Batch

## Streams and ownership

1. **Transaction**: savepoint storage-pop rollback failure and single-owner
   terminal finalization. Owns transaction headers/source/tests only.
2. **Index**: iterator fault identity for unique/range/geo/fulltext scans and
   conflict-poisoning behavior. Owns index headers/source/tests only.
3. **Storage**: wrapper/StorageEngine/MVCC/history/conflict typed read and write
   outcome identity. Owns storage headers/source/tests only.

## Shared invariants

- One canonical production path per operation.
- No shim, wrapper, stub, compatibility alias, simulated runtime behavior,
  silent fallback, or alternate error contract.
- Failed reads distinguish confirmed absence from backend/corruption outcomes.
- Failed staging/finalization poisons or resolves its owner explicitly.
- Test-only fault injection stays under `tests/**` or existing guarded test
  hooks and is never reachable from production presets.

## Validation

- Run changed-scope planning for the exact assigned paths.
- Build only exact focused targets on F:.
- Run exact registered CTests with `--output-on-failure`.
- Review each stream independently before any roadmap update.
- Do not touch LLM, workflow, benchmark, aggregate, or roadmap files.
