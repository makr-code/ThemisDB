---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Vector Search Future Enhancements

## Scope

- Improve and validate vector-search behavior in the shared `index` subsystem.
- Keep this module as a documentation and evidence boundary; do not duplicate
  runtime code under `src/vector_search/`.
- Separate existing in-process implementations from supported deployment
  guarantees.

## Design Constraints

- Preserve the `VectorIndexManager` and `MultiVectorSearch` contracts unless a
  separately reviewed API change is made.
- Keep storage, optional ANN backends, encryption, and audit hooks within their
  existing shared-index boundaries.
- Do not advertise performance targets as achieved until they are measured on
  the production runtime and the measurement method is documented.
- Do not describe in-process shard routing as durable replication or a
  multi-node service.

## Required Interfaces

- Use the existing `VectorIndexManager` lifecycle and `Status` result model.
- Use the existing multi-vector query and fusion APIs where applicable.
- Any production distributed-index work must define persistence, replica
  consistency, failure recovery, and operational configuration before adding a
  public deployment contract.

## Implementation Notes

- Build a runtime-backed benchmark harness for insert and query measurements;
  report actual samples and percentiles rather than fixed threshold counters.
- Implement and test field-specific routing for `searchMultiField()` (or narrow
  its contract), and define behavior for currently unused `index_name` and
  `ef_search` fields before advertising them as functional configuration.
- Retain focused regression coverage for direct and manager-owned batch
  validation across mutation overloads, mismatched dimensions, and NaN/Inf
  values, and add backend-output numerical checks.
- Validate the current distributed-index behavior, including the hash-based
  `RANGE` alias, shard balancing, and behavior after a shard failure.
- Define a migration and recovery plan before changing persisted index formats
  or encryption metadata.

## Test Strategy

- Run the repository-supported focused CTest selection after configuring and
  building the test targets.
- Treat a CTest invocation that reports `No tests were found!` as missing
  evidence, not a pass; use and retain a test-enabled preset.
- Keep the flat-index stress/soak fixtures labeled as fixture-level evidence.
- Add or identify integration coverage that exercises `VectorIndexManager`
  against RocksDB for lifecycle, search, persistence, and recovery.
- Add RocksDB-backed ownership tests for same-PK vectors in different
  collections, same-collection authorization, provider-not-called on denials,
  candidate/score/document non-interference, legacy/unowned rejection, and
  authoritative migration. `VectorBatchEncryption.PersistedOwnershipGuardRejectsCrossOwnerOverwriteAfterReopen`
  now verifies that the metadata overwrite guard survives a RocksDB and manager
  reopen, but it does not establish cache/ANN recovery or migration. The codec
  unit test covers only tuple identity and binary encoding; neither test proves
  candidate-generation isolation.
- Add or identify tests that distinguish manager-owned direct/batch validation
  from rejected external `WriteBatchWrapper` and MVCC writes, and exercise
  field-specific routing if implemented.
- Validate distributed work with partition, empty-shard, removal, and failure
  cases before asserting deployment readiness.

## Performance Targets

- Treat VS-BM-01 through VS-BM-04 as documented thresholds only: insert
  throughput at least 1,000 ops/sec, k=10 query latency at most 10 ms for
  128-dimensional vectors, a hardware-specific 1,000-vector build baseline,
  and four-thread search throughput at least 500 ops/sec.
- Establish new measured baselines on the production runtime before using those
  thresholds as release acceptance criteria.
- Record backend, hardware, workload, sample count, and percentile calculation
  with each measurement; do not infer a baseline from synthetic benchmark
  counters.

## Security / Reliability

- Collection-scoped callers must not use a global ANN result followed by
  key/document post-filtering as an authorization boundary. The strict
  version-1 ownership value contract is defined in
  `src/index/detail/vector_ownership_schema.h` as the exact
  `(tenant_id, collection, logical_pk)` tuple. Its standalone codec rejects
  unowned/legacy metadata and unknown versions. The normal ingestion
  `VectorIndexSinkAdapter` requires explicit tenant/target-collection context
  and stores the value with the vector entity using its actual primary key.
  `VectorIndexManager` direct and manager-owned batch add/update paths now
  reject a same-key overwrite if either side has ownership metadata unless
  both decode as strict TVOWN v1 values with the exact same tuple. Malformed
  metadata, adoption of an existing unowned/legacy record, and ownership
  downgrade are rejected before the attempted entity commits or reaches
  cache/ANN publication; unowned-to-unowned replacement remains supported.
  Pending encrypted writes participate. This checks metadata equality only; it
  is local to one manager instance, does not fence another manager or raw
  storage writer, and does not authenticate arbitrary caller context or
  establish system-wide ownership. Reads, deletes, rebuild/restore and ANN
  candidate generation remain outside this guard, and no legacy records are
  migrated. The bounded filesystem workflow route now
  wires a configured vector sink and explicit host-supplied tenant/collection
  context through `IngestionManager`; connector-only use remains
  extraction-only, and other connectors and raw adapter invocations do not
  inherit this guarantee. The adapter writes the vector before its source row,
  so rejected ownership changes do not replace the source row. These writes
  are not cross-store transactional: a source write failure is reported but
  cannot roll back an already committed vector. Do not treat these bounded
  writer paths as a completed migration. Enforce the authorized namespace
  before candidate generation; migrate/rebuild only from authoritative records
  and reject legacy vectors whose owner cannot be proved. No dual-read,
  key-name parsing, or global ANN post-filter is allowed. The built-in gRPC
  vector, filtered-vector, and dense-hybrid methods remain fail-closed as
  `UNIMPLEMENTED`; this guard does not prove scoped candidate generation.
- Preserve input-dimension and backend-configuration failure reporting through
  the public status contract.
- Keep encryption key material outside module documentation and logs; document
  only key identifiers and configured trust boundaries.
- Define integrity validation and recovery behavior before introducing new
  persistent or replicated index formats.
- Treat shard loss, storage failure, and resource exhaustion as explicit
  failures; do not silently claim successful degraded operation.
