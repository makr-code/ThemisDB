# Vector ownership: bounded ingestion write block

## Plan

- Carry a required typed `{tenant_id, collection}` operation context through
  `RAGIngestionBridge`, `IngestionSinkBundle`, and `IVectorWriter` to
  `VectorIndexSinkAdapter`. Do not derive either value from record metadata,
  chunk IDs, or index names.
- In the production adapter, encode the existing TVOWN v1 tuple with the
  entity's actual primary key and add it to the same `BaseEntity` before
  `VectorIndexManager::addEntity` persists the entity blob. Reject invalid or
  absent context before source/vector writes.
- Add RocksDB-backed ingestion tests for no-write rejection, stored-value
  decode/round-trip, and distinct collection encodings for the same PK. Keep
  all gRPC vector/filtered-vector/dense-hybrid RPCs fail-closed.
- Update ingestion/index/API docs and regenerate the Developer Wiki with its
  repository script. Record raw RocksDB, external batch/MVCC, rotation,
  restore, rebuild, and ANN paths as remaining blockers.

## Source boundary and acceptance

- `IngestionManager::target_collection_` currently reaches connectors but is
  not wired to `VectorIndexSinkAdapter`; ingestion has no typed tenant context.
  The sink APIs therefore require an explicit operation context and do not
  invent a default. Host code must provide the authoritative tenant and target
  collection.
- Acceptance: production vector writes persist TVOWN in the same entity value;
  missing/invalid owner causes no source or vector write; same PK under distinct
  collection contexts has distinct encoded ownership; focused C++ and ingestion
  tests pass; docs and generated wiki remain aligned.

## Files and validation

- Expected code: ingestion sink API/implementation and RAG ingestion bridge API/
  implementation; focused ingestion/RAG tests; no ANN RPC implementation.
- Expected docs: ingestion API/roadmap, index/vector-search/API roadmaps, and
  generated Developer Wiki artifacts.
- Build and CTest outputs must stay under
  `F:\\CopilotSessionBuilds\\ThemisDB`; check active builds before configuring.
- Use C++ semantic symbol tools for changed symbols/signatures. If unavailable
  or still parsing, report that limitation rather than claiming full impact
  verification.
