---
Author: "ThemisDB Team"
Created: "2026-02-10"
Last Updated: "2026-12-11"
Status: "current"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Index Module - Future Enhancements

<!-- Status: current | validated: 2026-09-24 -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md -->

## Scope

- hardening and refinement of index runtime behavior across core and accelerated paths
- expansion of deterministic reliability under mixed backend and lifecycle operations
- stronger benchmark-backed guardrails for index hot paths

## Design Constraints

- index contracts remain backward compatible within major release line.
- core lookup/mutation behavior remains deterministic under bounded constraints.
- backend degradation paths remain explicit and observable.
- lifecycle operations remain auditable and operationally controllable.

## Required Interfaces

| Interface | Requirement |
|---|---|
| core index interfaces | deterministic mutation/search semantics |
| acceleration interfaces | explicit backend-aware execution with bounded fallback |
| lifecycle interfaces | stable rebuild/tiering/distribution behavior |
| optimization interfaces | bounded adaptive/replay-driven tuning behavior |

## Implementation Notes (v1.4.0)

### GPU Vector Index Backend - CUDA (In Progress)
- Implemented CUDA kernels for vector similarity operations:
  - L2 (squared Euclidean) distance computation
  - Cosine distance with normalization
  - Inner product (max-IP search)
- Batch vector search with Thrust library for efficient sorting/reduction
- Device memory management with GPU memory manager
- Stream-based async kernel execution
- FAISS/RAFT integration for advanced search algorithms

### GPU Vector Index Backend - HIP (In Progress)
- HIP equivalent kernels for AMD GPU support
- Rocm Thrust for AMD device operations
- hipBLAS for matrix operations (dot product, GEMM)
- HIP stream management and device memory allocation
- Feature-parity with CUDA backend

### Broader Hardening (v1.4.0+)
- tighten parity across CPU/GPU/vector backends and fallback pathways.
- standardize diagnostics for rebuild/tiering/distribution incidents.
- expand resilience tests for prolonged retrieval/update workloads.
- broaden benchmark depth for advanced quantization and distributed scenarios.

## Test Strategy

- unit and integration suites for vector/secondary/spatial/graph index flows.
- regressions for unsupported backend and lifecycle-degradation scenarios.
- deterministic stress runs for high-concurrency index operations.
- release-profile benchmark runs for mapped index targets.

## Performance Targets

- core lookup/mutation and control-plane operations remain inside regression budgets.
- index hot paths remain stable at p95/p99 envelopes.
- mapped benchmark manifests reach no-missing-case status for release gating.

## Security / Reliability

- Do not enable collection-scoped gRPC ANN by parsing existing vector keys,
  treating index names as collections, or filtering global ANN results after
  candidate generation. The schema prerequisite is now defined by
  `src/index/detail/vector_ownership_schema.h`: version 1 encodes the exact
  `(tenant_id, collection, logical_pk)` tuple in a strict `TVOWN` binary value;
  its decoder rejects absent/legacy values and unknown versions. This codec is
  now persisted in the same vector entity by the normal ingestion
  `VectorIndexSinkAdapter`, using required explicit tenant/target-collection
  context and the entity's actual primary key. This bounded writer path has
  RocksDB-backed ingestion tests. Direct and manager-owned batch vector
  add/update operations now reject same-key replacement if either entity has
  ownership metadata unless both decode as strict TVOWN v1 values with the
  exact same `(tenant_id, collection, logical_pk)` tuple. Malformed metadata,
  adopting an unowned/legacy entity, and removing ownership are rejected
  before the attempted entity commits or reaches cache/ANN publication;
  unowned-to-unowned replacement remains unchanged. Pending encrypted writes
  are checked too. The focused
  `VectorBatchEncryption.PersistedOwnershipGuardRejectsCrossOwnerOverwriteAfterReopen`
  test closes and reopens RocksDB, constructs a new manager, and verifies that a
  different owner is rejected without changing the stored entity while a
  same-owner overwrite remains accepted. This proves persisted metadata comparison
  only; it does not restore cache/ANN state or establish a storage generation,
  complete recovery, or namespace isolation. The guard is local to one manager
  instance; it does not
  fence another manager or raw storage writer, authenticate arbitrary callers'
  metadata, or make ownership a system-wide durable contract. Restore, rebuild,
  delete, raw storage writes, readers and ANN candidate generation remain
  outside it, and it does not migrate existing data. The bounded filesystem workflow route now
  wires a configured vector sink and explicit host-supplied tenant/collection
  context through `IngestionManager`; connector-only use remains extraction-
  only, and other connectors and raw adapter invocations do not inherit that
  guarantee. A focused filesystem-workflow test supplies a matching
  `initScoped()` manager to the sink, then verifies scoped retrieval after
  reopen. This proves that bounded sink/manager path, not automatic routing
  from every production host or connector. The adapter writes the vector before
  its source row; this prevents
  a rejected owner change from replacing the source, but the two stores are not
  transactional and a source-write failure does not roll back the committed
  vector. Do not treat either bounded writer path as system-wide ownership or
  candidate-generation isolation. A separate `VectorIndexManager::initScoped()`
  slice now provides tenant/collection-local v2 storage keys, strict TVOWN
  checks, manager-local candidate generation, and fail-closed exact-prefix
  startup/rebuild for the built-in plaintext HNSW/brute-force backends. A
  versioned namespace descriptor now binds scope, logical index, dimension and
  metric and is atomically created with a versioned generation sidecar. Each
  successful scoped write advances that commit counter in the same transaction
  or batch, and startup/rebuild validate the descriptor, counter and exact
  vector-prefix snapshot together. Missing, malformed or orphaned generation
  state fails closed; descriptors created before this sidecar are not silently
  adopted. The namespace manifest now uses schema version 2 and atomically
  persists entry count plus a deterministic SHA-256 content digest with direct
  and owned-batch mutations. Startup/rebuild validate these fields against the
  exact-prefix snapshot. The counter plus manifest closes count/digest
  consistency, but model identity, chunk profile, ANN snapshot identity and
  backup/restore remain open guarantees. The scoped slice
  rejects encrypted persistence and encrypted, SQ8, or lossless-compressed
  entity representations, as well as alternative ANN backends and snapshot
  save/restore; unscoped v1 keys remain invisible, and no global post-filter or
  dual-read path is used. A scoped writer lease now rejects overlapping generic
  writes and a second manager through the same `RocksDBWrapper`, including
  pre-staged writes at commit; manager-owned scoped writes use a private
  capability. Separately, the existing RocksDB directory ownership lock
  rejects a second wrapper/process opening the same database directory.
  Direct access outside the wrapper contract, path aliases, network/cluster
  filesystem semantics, source-row transactions, and legacy migration remain
  uncovered; `incrementalReindex()` is unsupported. Built-in gRPC
  `VectorSearch` now resolves an explicit host-configured scoped provider
  after authorization, but is not production-ready until the remaining
  writer-boundary guarantees, complete generation/manifest, migration,
  backup/restore, and backend eligibility gates close. `FilteredVectorSearch`
  and dense-hybrid gRPC handlers must remain `UNIMPLEMENTED`.
- `themis-vector-legacy-assessment` provides a read-only, deterministic
  inventory of exact `vec:` keys from the default column family. It hashes
  candidate keys and values and classifies TVOWN claims without treating them
  as authorization; all records remain unresolved. It does not fence live
  writers or identify authoritative owners, so use a closed database or
  isolated checkpoint and keep gRPC vector handlers disabled.
- The bounded CLI now validates exact snapshot-bound authority mappings and
  stages scoped `v2:vec:` records in a separate destination database. Mapping
  mismatch, duplicates, stale hashes and incomplete coverage fail closed.
  Staging is not cutover: no runtime routing, legacy fallback, writer fence,
  rollback/recovery rehearsal or authoritative-owner approval is established.
- Graph key-schema cutover requires namespace ownership and old-binary fencing,
  synchronized mutations across instances, all-reader/writer/delete conversion,
  and deterministic offline assessment and migration. Ambiguous inventories
  must fail closed; overwritten data requires an authoritative recovery source.
- maintain strict validation before index mutation/rebuild operations.
- preserve explicit fallback signaling for backend capability failures.
- enforce bounded lifecycle behavior under degraded runtime conditions.
- keep diagnostics actionable for production index incidents.
## RAG-Readiness Audit Backlog (2026-09-23)

- [ ] Representative-Hardware Parity Gates fuer ANN/GPU aktivieren (Target: Q4 2026)
  - Rationale: RAG-Produktivfaehigkeit haengt an reproduzierbarer ANN/GPU-Paritaet unter Realhardware.
  - Umsetzungsschritte: (1) CUDA/HIP/Vulkan Paritaetsmatrix definieren, (2) p95/p99 + recall-Paritaet je Backend messen, (3) fail-closed bei nicht erreichter Paritaet.
  - Abhaengigkeiten: `src/index`, `src/gpu`, `benchmarks/index`, `tests/index`.
  - Messbares DoD: Recall-Differenz CPU vs GPU <=1 Prozentpunkt bei Top-10; p95-Latenzbudget pro Backend dokumentiert und gate-gebunden.

- [~] Embedding-/Index-Schema-Versionvertrag erzwingen (Target: Q1 2027)
  - Rationale: Ohne strikt versionierte Lifecycle-Regeln drohen stille Retrieval-Regressions bei Modellwechseln.
  - Umsetzungsschritte: (1) `embedding_model_id`, `embedding_dim`, `chunking_profile`, `index_schema_version` verpflichtend persistieren, (2) Reindex-Trigger-Regeln implementieren, (3) offline bewerteten, expliziten Einweg-Cutover aus einer autoritativen Zuordnung oder Neu-Ingestion implementieren; kein Dual-Read- oder Key-Heuristik-Fallback.
  - Abhaengigkeiten: `src/llm/wiki_index_store.cpp`, `src/ingestion`, `src/storage`.
  - Messbares DoD: 100% neu geschriebener Vektor-Entitaeten tragen vollständige Version-Metadaten; Reindex-Entscheid deterministisch nachvollziehbar.
  - Bounded scoped slice: `VectorGenerationContract` now persists model ID/hash,
    embedding dimension, chunk profile ID/hash and index/ANN identifiers in the
    namespace manifest. Reopen mismatch fails closed and focused CTests passed;
    production writers and automatic reindex/orchestration still require separate
    integration and migration gates.
  - Current manager input validation is not a persisted model/dimension
    contract: no generation, cross-manager coordination or authoritative
    migration exists. Do not silently adopt or relabel unknown vectors.
