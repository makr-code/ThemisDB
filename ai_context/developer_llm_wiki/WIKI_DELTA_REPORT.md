---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-29"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Delta Report

Datum: 2026-11-27
Status: Active

## Merge baseline: 2026-11-28

The other upstream full-sync snapshot reported 9,580 sources and zero added,
removed or changed entries. The merge did not run a generator refresh. Its
inventory is historical and does not establish current worktree consistency.
The upstream manifest was retained as the historical baseline. Its original
checksum covered CRLF bytes; the status checksum was adjusted to the LF Git
blob without regenerating the inventory. Reconcile metadata and manually
curated pages before any lossless full refresh.

## Read-only follow-up: 2026-11-29

The sections below are the 2026-11-27 generator snapshot, not a current
clean-state assertion. An incremental source-inventory comparison against
`SOURCE_MANIFEST.json` observed 0 added, 0 removed and 14 changed paths at
approximately 11:26 UTC. An earlier comparison observed 12 changes: the
worktree can change during the scan. These are hash differences, not proof of
semantic drift or of a full wiki review. The later manual Graph correction is
not included in this pre-edit list:

- `.github/workflows/release-build-matrix.yml`
- `ai_context/api_contracts/storage.md`
- `ai_context/developer_llm_wiki/STORAGE.md`
- `include/index/graph_index.h`
- `include/index/property_graph.h`
- `include/index/vector_index.h`
- `include/query/query_engine.h`
- `include/query/query_resource_limits.h`
- `include/query/request_context.h`
- `include/server/http_server.h`
- `include/server/query_api_handler.h`
- `include/storage/rocksdb_wrapper.h`
- `src/server/ROADMAP.md`
- `src/storage/ROADMAP.md`

The incremental scan excludes most `src/**/*.cpp`, tests and non-README/
ROADMAP/FUTURE module documents; it is not a complete source or semantic
audit. The manifest, status and generated inventories remain the earlier
snapshot. A full synchronization is pending review against canonical
module/API sources, `ROADMAP.md`, and `DOCUMENTATION_GOVERNANCE.md`.
Do not run write-back over manual changes without a lossless merge: the
generator replaces its output files, and its normal read-only mode does not
run output validation. Follow-up milestone: `DOC-WEEKLY-2026-W48`.
Follow-up provenance: AI_Used: true; AI_Models: unknown; AI_Contributor:
GitHub Copilot; Human_Review: false.

## Summary

- Added: 0
- Removed: 0
- Changed: 11

## Added

- none

## Removed

- none

## Changed

- ai_context/developer_llm_wiki/GRAPH.md
- ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md
- include/content/content_manager.h
- include/index/approximate_radius_search.h
- include/index/graph_index.h
- include/index/property_graph.h
- include/index/vector_index.h
- include/ingestion/ingestion_sinks.h
- include/server/vector_api_handler.h
- scripts/ai-dev-llm-wiki-sync.py
- src/index/ROADMAP.md
