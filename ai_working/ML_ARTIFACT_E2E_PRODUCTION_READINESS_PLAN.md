---
Author: "ThemisDB Team"
Created: "2026-12-13"
Last Updated: "2026-12-14"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# ML Artifact E2E Production Readiness Plan

## Scope

This plan covers the production lifecycle from authorized training input through
immutable model artifact publication, pinned serving, tombstone, purge, restart
recovery and operator evidence.

MCP integration remains outside the current Analytics lifecycle scope. Skills
must remain caller-side guidance and must not grant authorization. AQL remains
bounded and read-only.

## Acceptance Criteria

- A run is created only in an authenticated tenant and remains tenant-scoped.
- `dataset_revision_verified=true` is emitted only after the server captures
  the exact tenant-scoped collection snapshot and persists its sequence,
  cardinality, encoded bytes and SHA-256. It proves snapshot binding, not
  independent semantics of the caller's opaque revision string.
- Training transitions are durable and compare-and-swap guarded:
  `QUEUED -> RUNNING|CANCELLED`,
  `RUNNING -> COMPLETED|FAILED|CANCELLED`.
- Completed runs reference an exact immutable artifact version and verified
  payload digest.
- Artifact publish validates serializer/schema compatibility before the
  artifact is considered ready or activated.
- Alias promotion is an exact-version CAS and never silently activates stale,
  corrupt or incompatible bytes.
- Tombstone blocks new reads, promotions and leases while established in-flight
  inference drains.
- Purge requires server-configured retention, a dedicated authorization scope,
  audit context and a cross-process reference/lease drain guarantee.
- Repeated requests and crash/restart windows produce no duplicate, partial or
  phantom-ready lifecycle state.
- Registered CTest suites pass in an isolated F:-drive build and are not inferred
  from source registration or direct binary execution alone.

## Implementation Phases

### Phase 0: Reproducible E2E Build

- [x] Keep all build, dependency and test artifacts under
  `F:/CopilotSessionBuilds/ThemisDB`.
- [x] Use `automl-lifecycle-windows-debug` for configure/build/test; do not share the
  active build tree with another task.
- [x] Reconfigure with WebSockets and LLM inference disabled as required by the
  preset; record the effective cache options.
- [x] Build `module_server_test_api_integration_focused`.
- [x] Run the label-scoped `test_api_integration_automl_lifecycle_server_FocusedTests`
  and `test_model_artifact_api_handler_server_FocusedTests` through CMake Tools
  CTest.

### Phase 1: Lifecycle API Contract and Authorization

- [x] Add a dedicated retention/purge scope instead of reusing normal artifact
  mutation authorization.
- [x] Remove caller-controlled retention shortening from the HTTP contract or
  enforce the policy against a server-side maximum/minimum.
- [ ] Define distinct states and outcomes for stored, schema-verified,
  ready-to-serve and serving-active artifacts.
- [x] Add correlation IDs and lifecycle audit events for create, transition,
  promote, tombstone and purge. Best-effort audit events cover the implemented
  HTTP run transition endpoint and all existing artifact mutation paths.
- [ ] Bound payload, page size, request duration, tenant cardinality and purge
  work.

### Phase 2: Authoritative Dataset Snapshot and Training Executor

- [~] Provide or connect a collection snapshot/revision provider with tenant,
  collection, revision, authorization and restart durability. Tenant-scoped
  RocksDB point-in-time fingerprint capture and atomic row materialization are
  implemented and production-wired. A trusted executor remains open.
- [ ] Replace opaque HTTP lineage references only after the provider contract is
  implemented.
- [x] Connect a trusted internal executor to the existing training and run-state
  APIs. `executeAutoMLTrainingRun()` claims `QUEUED`, resumes `RUNNING`,
  executes the snapshot, atomically publishes the exact model+completion state,
  and persists failures.
- [x] Persist executor errors, timestamps and exact output artifact identity.
- [x] Add bounded one-page worker dispatch with trusted per-run policy and
  tenant isolation.
- [ ] Reconcile `QUEUED`/`RUNNING` run state after process restart.

### Phase 3: Artifact Validation and Serving Activation

- [ ] Validate supported serializer/schema versions before `READY`.
- [ ] Load and deserialize into `ModelServingEngine` only after digest, feature
  schema and task compatibility validation.
- [ ] Promote aliases only to exact verified versions.
- [ ] Recheck alias and artifact state after restart.
- [ ] Make in-flight inference and cache retirement part of tombstone/purge
  coordination.

### Phase 4: Purge and Cross-Process Recovery

- [ ] Define one authoritative lease/reference owner for the deployment topology.
- [ ] Fence stale/expired leases and reject renewal after tombstone.
- [ ] Implement crash/recovery tests across payload, metadata, alias, tombstone,
  lease and purge boundaries.
- [ ] Either keep the first production implementation on the bounded RocksDB
  BaseEntity slice or compose it with `BlobStorageManager` plus staged reconciliation.
- [ ] Reconcile missing payloads, corrupt payloads, orphan blobs and partial
  purge work without reporting incomplete artifacts as ready.

### Phase 5: Evidence and Documentation

- [ ] Run unit, live HTTP, restart, recovery and failure-injection suites.
- [ ] Add benchmark evidence for payload/list/load/purge/recovery costs.
- [ ] Record p95/p99, memory and throughput thresholds before release SLO claims.
- [ ] Synchronize analytics roadmap, API, architecture and future-enhancement
  documents with source behavior.
- [ ] Promote status only after registered CTest and recovery evidence is present.

## Current Blockers

1. The authoritative snapshot provider materializes tenant-scoped rows, but no
   trusted executor consumes the snapshot yet.
2. The captured fingerprint proves a collection binding, not independently
   verified caller lineage.
3. Local RocksDB serving leases do not prove cross-process or cross-node draining.
4. Blob and staged recovery are not implemented.
5. Both focused lifecycle CTests pass in the isolated F:-drive build after the
   audit expansion. The VS Code test controller initially hung, so the evidence
   was recovered against the explicitly verified F: CMake cache rather than
   inferred from source registration or stale test status.
6. The broader API integration suite remains independently scoped and its
   unrelated runtime cases are not part of the focused evidence.
7. The module documentation has stale or contradictory claims about run creation
   and purge status.

## Latest Focused Evidence

- Build: `F:/CopilotSessionBuilds/ThemisDB/automl-lifecycle/build-classic`
- CMake: LLM inference OFF, WebSockets OFF, GPU OFF, gRPC OFF, manifest mode OFF.
- Rebuild: `module_server_test_api_integration_focused` and
  `module_server_test_model_artifact_api_handler_focused` were rebuilt from the
  verified F: cache after the publication, promotion and tombstone audit edits.
- Tests after durable training-run transition wiring:
  `test_api_integration_automl_lifecycle_server_FocusedTests` passed in 5.37 s
  and `test_model_artifact_api_handler_server_FocusedTests` passed in 2.89 s
  (2/2, 0 failed).
- Tests after authoritative snapshot metadata wiring:
  `test_model_artifact_store_AnalyticsFocusedTests` passed 31/31 cases in
  19.74 s; the HTTP lifecycle target passed in 5.20 s and the handler target
  passed in 3.63 s (combined 3/3 registered targets, 0 failures).
- Executor evidence: the focused materialized-snapshot AutoML test passed
  after SHA-256, schema, training and serialization validation; the complete
  store/executor target passed 32/32 cases in 50.10 s.
- Durable worker evidence: `executeAutoMLTrainingRun()` passed claim, restart-safe
  retry, atomic exact-version artifact publication, completion binding and
  persistent failure validation. The terminal transition and worker tests passed
  2/2; handler/audit passed 1/1 in 50.52 s.
- Dispatcher evidence: bounded tenant dispatch passed 1/1, executing both
  selected runs and skipping foreign-tenant work.
- Tests after atomic snapshot materialization:
  store target passed 31/31 cases in 243.52 s, HTTP lifecycle passed in 117.21 s,
  and handler/audit passed in 74.28 s (3/3 registered targets, 0 failures).
- Purge retention is server-owned through
  `THEMIS_ANALYTICS_ARTIFACT_PURGE_MIN_RETENTION_MS` (default 30 days);
  client retention override requests are rejected.
- The handler target initially linked in no test cases because it loaded a
  second GTest/GMock registry. The dedicated server-target exclusion removes
  GMock for this test binary, and the registered CTest now executes real cases.
- Successful HTTP run creation, artifact publication and alias promotion emit
  best-effort `DATA_WRITE`; tombstone and physical purge emit `DATA_DELETE`.
  Events carry actor, tenant, resource identity, outcome and correlation context,
  with audit failure isolated from the artifact operation.
- This evidence closes only the focused HTTP/auth/purge execution gate. It does
  not close authoritative dataset lineage, cross-process serving drains, blob
  recovery or release SLO gates. Server-controlled purge retention is covered
  by the focused handler and HTTP contract evidence.

## Test Matrix

- Store: payload identity, corruption, restart, tenant isolation, idempotency,
  transition CAS, alias CAS, lease and retention.
- HTTP: authentication, scopes, tenant isolation, invalid input, conflicts,
  list cursors, aliases, tombstone, purge and post-purge `NotFound`.
- Training: snapshot binding, run restart reconciliation, transition failures,
  exact artifact output, cancellation and failed training.
- Serving: supported schema, digest mismatch, incompatible snapshot, restart
  load, pinned AQL inference and retired active inference.
- Recovery: crash at every publish/delete/purge boundary and orphan/missing/
  corrupt payload handling.

