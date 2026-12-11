---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "working"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# gRPC vector ownership schema prerequisite plan

## Scope

- Add a strict, versioned value contract for `(tenant, collection, logical PK)`
  and a deterministic durable encoding that rejects absent, malformed, or
  unsupported ownership metadata; do not infer identity from RocksDB keys.
- Add focused C++ tests for namespace separation, round-trip persistence
  encoding, and legacy/unowned rejection.
- Preserve existing gRPC vector fail-closed behavior. Do not wire candidate
  search unless all authoritative writers, deletes, rebuilds, persistence and
  ANN candidate paths can publish/enforce the same identity.
- Update API/index/vector-search source docs and generated Developer Wiki with
  the exact remaining integration gates.

## Acceptance and verification

- Ownership equality includes schema version, tenant, collection and logical
  PK; same PK in distinct collections is unequal.
- Decode rejects unowned/legacy records and unknown schema versions.
- The standalone contract does not claim to enforce ANN candidate isolation;
  document that provider-boundary and process vector E2E tests remain gated.
- Build and run only focused tests in `F:\\CopilotSessionBuilds\\ThemisDB`;
  first recheck active builds and avoid every active build directory.

## Initial evidence

- Existing vector storage keys combine configured `objectName` and caller PK;
  ingestion's `chunk_id` does not provide authoritative tenant/collection
  identity.
- The current vector manager has multiple direct, batch, transaction,
  rebuild, snapshot and ANN paths. External and transaction writes cannot
  establish commit-safe ownership metadata in the current adapter contract.
- The shared worktree contains unrelated active changes and concurrent builds;
  only ownership-contract and related documentation changes are in scope.

## Delivered prerequisite and limits

- Added the strict `TVOWN` version-1 codec and tuple-identity tests. This is a
  schema value contract only; it is deliberately not wired as a parallel write
  path or compatibility shim.
- The authoritative tenant/collection mapping is still absent at vector
  ingestion (`chunk_id` only); `IVectorIndex::insert` accepts PK/vector only;
  ordinary manager writes do not receive trusted tenant/collection context;
  external batch/MVCC mutation paths reject because publication is not
  commit-safe; raw RocksDB writers bypass manager hooks. Search/cache/HNSW/ANN,
  delete, restore, and rebuild do not consume the codec. Existing unowned
  records are not relabeled or served through a new dual-read route.
- Therefore, no candidate-level same-collection authorization or
  cross-collection candidate/score/document non-interference is established.
  Keep `VectorSearch`, `FilteredVectorSearch`, and dense `HybridSearch`
  unavailable; do not add vector/dense-hybrid process E2E until candidate
  generation is namespace-bounded.
- Direct MSVC compile/link/run of `test_vector_ownership_schema.cpp` using the
  prebuilt GTest runtime passed 5/5. Existing
  `test_api_grpc_search_cancellation_api_FocusedTests` and
  `grpc_main_server_query_process_e2e` CTests passed 1/1 each; they preserve
  authorization/provider-denial and AQL/FullText/sparse-Hybrid behavior, not
  vector isolation. Developer Wiki generator and its 8 focused Python tests
  passed.
- The CMake focused target attempt reconfigured the separate
  `F:\\CopilotSessionBuilds\\ThemisDB\\build\\windows-debug` tree and triggered
  a broad 1,427-action dependency rebuild. It reached 77 actions in the
  600-second tool window before the command exited `-1`, without reaching the
  new CMake target. No build process for that directory remained afterward.
  This is not a CMake-target or full build pass; the isolated direct compile
  was used to validate the focused test source without waiting on unrelated
  project rebuilds.
