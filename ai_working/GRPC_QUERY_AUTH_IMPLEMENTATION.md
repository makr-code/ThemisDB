---
Author: "ThemisDB Team"
Created: "2026-12-10"
Last Updated: "2026-12-10"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# gRPC Query Authorization and Listener E2E Plan

## Scope

Require the existing verified bearer `data:read` decision before built-in
gRPC query/search methods can call query, vector, or storage providers. Add a
process-level loopback check against the actual `themis_server` gRPC listener,
not only a test-constructed service.

## Acceptance

- Missing, invalid, and read-scope-denied credentials fail closed before any
  query/vector provider invocation.
- Existing loopback behavior tests use explicit test reader credentials.
- Authorized read-scope calls preserve existing query/search semantics.
- The production process test verifies anonymous denial for all six
  query/search RPCs, authenticated real-RocksDB `ExecuteAQL` and `StreamAQL`,
  listener-backed `FullTextSearch` and sparse-only `HybridSearch`, exact-grant
  denials, and the configured fail-closed vector statuses.
- API and server roadmaps continue to distinguish scope checks from
  collection/resource authorization and production-listener E2E.

## Non-goals

This block does not implement collection/resource policy, per-request identity
propagation into `QueryEngine`, TLS/mTLS principal mapping, or complete
provider-present search coverage.

## Result

The six query/search RPCs first require the existing `data:read` bearer scope,
then require exact tenant/collection read grants before query providers.
Vector/filtered-vector and dense hybrid remain `UNIMPLEMENTED` before the
global ANN provider: persisted vector ownership is not collection-trusted.
`VectorIndexManager` stores index-name plus caller PK, and ingestion uses
`chunk_id` without a trusted collection binding. The bounded process E2E
prepares a real RocksDB full-text index and verifies authorized
`ExecuteAQL`, `StreamAQL`, `FullTextSearch`, sparse-only `HybridSearch`, and
exact-grant denials through the live listener. The focused service and process
CTest pass 2/2 in `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-isolated`.
This E2E does not establish tenant-isolated storage or TLS/mTLS coverage. A
safe vector implementation requires versioned persisted ownership,
authoritative migration/rebuild across all ingestion and index paths, and
same-key/cross-collection candidate tests.
