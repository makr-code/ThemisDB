---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-17"
Status: "in-progress"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Developer DB graph-key v2 cutover plan

## Approved scope

Human-selected pragmatic scope: **fresh, empty Developer DB only**, explicit
v2-only selection, no legacy fallback, and fail-closed startup for unmarked
non-empty or legacy graph databases.

## Implementation checklist

- [x] Add immutable `GraphIndexManager::StorageMode::{Legacy,FreshV2}`.
- [x] Mark an activated fresh database under the graph-writer fence, reject
      unmarked non-empty storage and revalidate ownership before mutations.
- [x] Use the existing length-prefixed graph codec for v2 edge/out/in keys.
- [x] Route graph mutation, direct query consumers, traversal, temporal reads
      and topology rebuild through mode-aware exact keys.
- [x] Disable `PropertyGraphManager` when the v2 storage marker is present,
      including objects constructed before v2 activation.
- [x] Add real-RocksDB focused collision, mutation, replacement, traversal,
      rebuild, delete, ownership-change, pre-existing-property-manager and
      restart coverage.
- [x] Build and run the focused target after CMake Tools remained bound to an
      unrelated cache. The adapter was bypassed for this cache-specific
      validation only: the `module_graph_test_graph_v2_fresh_cutover_focused`
      target rebuilt successfully, the registered
      `test_graph_v2_fresh_cutover_GraphFocusedTests` CTest passed, and the
      executable reported 7/7 `GraphV2FreshCutoverTest` cases.
- [x] Update Doxygen, module/API/wiki/roadmap documentation.

## Constraints

Default construction remains legacy. `FreshV2` does not interpret legacy keys
as v2, does not dual-read, and does not migrate existing data. Host selection is
`storage.graph_storage_mode: "fresh-v2"` or `THEMIS_GRAPH_STORAGE_MODE=fresh-v2`.
