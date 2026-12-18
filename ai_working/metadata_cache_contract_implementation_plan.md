---
Author: "ThemisDB Team"
Created: "2026-12-15"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Metadata cache contract implementation plan

Exact model backend not verifiable from final document text alone.

## Selected roadmap item

Implement the single open P1 production gap **“Define schema snapshot, TTL and
empty-cache semantics”** in `src/metadata/ROADMAP.md`. Keep the change inside the
metadata module and avoid server/index production hot paths.

## Acceptance checks

1. A successful empty cache remains valid until TTL expiry or explicit refresh.
2. Fixed/adaptive TTL reads and reconfiguration synchronize through one mutex
   and expose a concurrent-use contract.
3. `SchemaManager::toJSON()` serializes tables, relationships and database
   metadata from one cache generation.
4. Focused real-RocksDB tests cover empty-cache retention, concurrent TTL
   operations, and snapshot coherence during schema mutation.
5. Metadata ROADMAP, architecture, README and API documentation are aligned.

## Smallest compile/test target

- Build: `test_schema_manager_focused`
- Test: `SchemaManagerFocusedTests`
