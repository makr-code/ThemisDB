---
Author: "ThemisDB Team"
Created: "2026-02-10"
Last Updated: "2026-12-14"
Status: "active"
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
  guarantee. The adapter writes the vector before its source row; this prevents
  a rejected owner change from replacing the source, but the two stores are not
  transactional and a source-write failure does not roll back the committed
  vector. Do not treat either bounded writer path as system-wide ownership or
  candidate-generation isolation. A separate `VectorIndexManager::initScoped()`
  slice now provides tenant/collection-local v2 storage keys, strict TVOWN
  checks, manager-local candidate generation, and fail-closed exact-prefix
  startup/rebuild for the built-in plaintext HNSW/brute-force backends. A
  versioned namespace descriptor now binds scope, logical index, dimension and
  metric, and is atomically created with a `:generation` commit counter.
  Its schema-v2 manifest also carries `entry_count`, `content_sha256`, and the
  model/chunk/index/ANN generation contract. Successful scoped mutations update
  records, counter and manifest in the same transaction or batch; missing,
  malformed, orphaned, v1, count-mismatched or digest-mismatched state fails
  closed. The explicit contract overload requires complete identity; the
  legacy overload remains coherently unbound/default. This does not establish
  ANN snapshot identity or backup/restore. The scoped slice
  rejects encrypted persistence and encrypted, SQ8, or lossless-compressed
  entity representations, as well as alternative ANN backends and snapshot
  save/restore; unscoped v1 keys remain invisible, and no global post-filter or
  dual-read path is used. A wrapper-local lease fences overlapping generic
  writes, previously staged mutations and same-namespace managers; close,
  reopen and checkpoint/backup replacement are refused while it is active.
  The existing database-directory lock separately fences another cooperating
  wrapper/process for the same directory. Wrapper bypasses, path aliases,
  network/cluster filesystems, source-row atomicity and legacy migration remain
  uncovered, and `incrementalReindex()` is unsupported. gRPC `VectorSearch`
  is enabled only through the exact configured scoped-manager resolver; ANN
  snapshot identity, migration, filtered search and dense-hybrid gates remain
  open. `FilteredVectorSearch` and dense `HybridSearch` must remain
  `UNIMPLEMENTED`.
- `themis-vector-legacy-assessment` provides the offline inventory and explicit
  authority-mapping validation prerequisite. It hashes exact legacy `vec:` keys
  and values in the default column family and leaves every TVOWN claim
  unresolved; it never derives ownership from key spelling. Reports protect no
  secret by themselves and contain sensitive identifiers, but no vector
  payloads. Native read-only snapshot access does not fence live writers.
  `validate-mapping` requires complete one-to-one coverage bound to the exact
  snapshot and hashes. No authoritative ownership is inferred.
- The tool now has a staging-only `stage` path for a new, non-existing
  destination. It requires the validated mapping plus an explicit namespace plan
  and complete schema-v2 generation contract, writes only through scoped manager
  operations, and proves same-contract close/reopen/rebuild/search before
  success. It never replaces, adopts or serves source data. Remaining gates are
  ownership approval and policy integration, live-writer fencing, source
  replacement, reader/writer conversion, dual-read parity, cutover/rollback,
  higher-level migration recovery, ANN snapshot identity and gRPC serving
  authorization. Assessment and staging are not evidence of runtime readiness.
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

- [ ] Embedding-/Index-Schema-Versionvertrag erzwingen (Target: Q1 2027)
  - Rationale: Ohne strikt versionierte Lifecycle-Regeln drohen stille Retrieval-Regressions bei Modellwechseln.
  - Umsetzungsschritte: (1) `embedding_model_id`, `embedding_dim`, `chunking_profile`, `index_schema_version` verpflichtend persistieren, (2) Reindex-Trigger-Regeln implementieren, (3) dual-read migration path fuer Releases.
  - Abhaengigkeiten: `src/llm/wiki_index_store.cpp`, `src/ingestion`, `src/storage`.
  - Messbares DoD: 100% neu geschriebener Vektor-Entitaeten tragen vollständige Version-Metadaten; Reindex-Entscheid deterministisch nachvollziehbar.
  - Current manager input validation is not a persisted model/dimension
    contract: no generation, cross-manager coordination or authoritative
    migration exists. Do not silently adopt or relabel unknown vectors.
