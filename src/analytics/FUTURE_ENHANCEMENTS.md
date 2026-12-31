---
Author: "ThemisDB Team"
Created: "2026-02-10"
Last Updated: "2026-12-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Analytics Module - Future Enhancements

<!-- Status: current | validated: 2026-12-07 -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md -->

## Scope

- hardening and completion of analytics runtime reliability under high-load conditions
- extension of benchmark-backed release gating across all critical analytics surfaces
- strengthening of distributed/federated and optional-integration safety controls

## Design Constraints

- public analytics-facing contracts remain backward compatible within major release line.
- fail-closed behavior is required for unsupported capabilities and invalid runtime input.
- high-load paths must remain bounded by explicit memory and latency envelopes.
- optional integration paths must degrade safely and observably.

## Required Interfaces

| Interface | Requirement |
|---|---|
| streaming/CEP interfaces | bounded runtime state and deterministic degraded-mode behavior |
| distributed analytics interfaces | explicit partial-result and failure contracts |
| serving/export interfaces | capability-gated behavior with structured errors |
| benchmark integration | direct mapping for all critical analytics paths |

## Implementation Notes

- keep representative-hardware execution evidence current for the direct analytics benchmark set declared in `src/analytics/PERFORMANCE_EXPECTATIONS.md`.
- standardize error taxonomies across analytics, serving, and export components.
- enforce consistent observability for rate, latency, and failure-class signals.
- align runtime guardrails (timeouts, limits, queue bounds) across execution planes.

## Test Strategy

- focused unit and integration suites for high-load and degraded-state scenarios.
- deterministic fixture tests for optional dependency on/off matrices.
- regression tests for distributed partial-merge and timeout paths.
- release-profile benchmark verification for mapped targets.

## Performance Targets

- sustained-load streaming and CEP p99 remains within release threshold envelopes.
- distributed analytics overhead remains bounded versus release baselines.
- benchmark completeness stays aligned with the direct analytics benchmark manifest and representative-hardware artifact contract.

## Security / Reliability

- enforce explicit authn/authz expectations on remote/federated integration boundaries.
- maintain fail-closed behavior for malformed data and unsupported capability paths.
- keep bounded resource policies for memory and queue-driven ingestion pressure.
- ensure diagnostics are actionable for operational incident triage.
- evolve from hash-based model integrity checks to signature/key-based trust-chain verification for model artifacts.
- add production policy checks that reject non-TLS serving endpoints outside explicitly approved environments.

## ML Artifact Lifecycle

### Scope
- Add durable lifecycle management for immutable AutoML and forecast model versions, dataset snapshot references, training-run metadata, and serving aliases.
- Keep raw dataset CRUD, training scheduling, LLM/LoRA packages, and external model bytes outside this Analytics-owned artifact scope; reference external serving models by approved backend and exact model version.

### Design Constraints
- Derive tenant scope from authenticated principal context; never trust a tenant identifier supplied in a request.
- Published payload versions are immutable. Updating a model creates a new version; promotion changes only an alias pointer.
- Keep one durable source of truth for metadata and lifecycle. The existing in-memory serving registry is an execution/cache layer, not a durable registry.
- Keep `BaseEntity` as the canonical persisted model record. The current RocksDB slice stores metadata and binary payload together in one entity; future external-blob composition must not introduce parallel raw RocksDB payload values and must make the entity-to-blob reference and recovery state explicit.
- Do not claim atomicity across RocksDB and blob backends. Use a staged state machine and restart reconciliation.
- Preserve not-found, authorization, conflict, backend-unavailable, integrity, schema-compatibility and unsupported-capability distinctions.

### Required Interfaces
- Analytics-owned create/import, get/list, new-version, promote, tombstone, purge, lineage and health operations with typed results and tenant-scoped idempotency.
- A metadata transaction in RocksDB plus an explicitly verified blob provider contract for immutable payloads; include payload digest, schema/serialization version, dataset revision, provenance and retention metadata.
- HTTP management and bounded payload transfer. MCP adapters are outside this roadmap scope. Streaming depends on provider capability; otherwise enforce a configured size limit and bounded buffering. Skills orchestrate transports only. AQL remains read-only for pinned-version inference and cannot upload or mutate artifacts.

### Implementation Notes
- Model identity: `(authenticated tenant, artifact kind, opaque ID, immutable version)`; dataset identity includes collection and authoritative snapshot/revision.
- State transitions: staged payload -> verified/published; training-run states change only through permitted transitions; deletion tombstones first and purges only after retention and references drain. The current internal run-record slice uses `training::JobStatus` and CAS transitions (`Queued -> Running|Cancelled`, `Running -> Completed|Failed|Cancelled`); terminal states do not transition.
- Trusted execution boundary: `executeAutoMLTraining()` consumes only a
  restart-durable verified snapshot, validates one finite numeric feature schema,
  verifies snapshot SHA-256, executes an allowed classification/regression
  algorithm and returns a serializable model. `executeAutoMLTrainingRun()`
  idempotently claims queued runs, resumes running jobs and atomically publishes
  immutable model bytes plus completion metadata; terminal failures persist a
  bounded error.
- Dispatcher boundary: `dispatchAutoMLTrainingRuns()` provides bounded one-page
  tenant dispatch through a trusted request policy factory. Queue ownership,
  concurrency, cron/service scheduling and cross-node fencing remain deployment
  concerns.
- The internal retention gate defaults to indefinite retention; finite positive durations assess the first recorded tombstone time only. Missing timestamps and clocks behind that time fail closed. Elapsed retention is not a purge authorization, including because clock trust, other aliases, and serving leases are not established. Conditional alias removal is available internally, not as an HTTP management operation.
- HTTP purge requires the dedicated `analytics:artifacts:purge` scope at
  `/api/v1/ml/artifacts/{kind}/{model_id}/{version}/purge`. The request body is
  `{}`; callers cannot shorten retention. The server applies
  `THEMIS_ANALYTICS_ARTIFACT_PURGE_MIN_RETENTION_MS` (default 30 days) and
  requires a tombstoned, retention-elapsed, alias-free, lease-free artifact.
  It deletes only the local RocksDB BaseEntity payload;
  staged blob-provider recovery and cross-process reference coordination remain open.
- The approved first-slice lifecycle provider is the existing internal
  `ModelArtifactStore`, backed by canonical RocksDB BaseEntities. Publication
  is kind-aware: only inference-ready AutoML and fitted forecast snapshots are
  admitted. Alias promotion and resolution repeat that validation, so legacy
  incompatible records cannot become pinned serving targets. Immutable
  identities never overwrite published payloads; identical retries are
  idempotent and changed bytes conflict.
- Successful HTTP run creation and transition, artifact publication and alias
  promotion emit correlated DATA_WRITE records; tombstone and physical purge emit
  DATA_DELETE.
  Unchanged and failed operations do not add duplicate lifecycle audit records.
  Audit emission remains best-effort; it is not an artifact-transaction
  durability or recovery guarantee.
- Physical purge is implemented only for tombstoned, retention-elapsed,
  alias-free and live-lease-free BaseEntity artifacts in the local RocksDB
  store. Durable serving leases have positive TTLs and expired records are
  deleted atomically with the artifact. The in-process serving registry exposes
  retirement and active-inference counts. Staged blob recovery and external
  serving-lease coordination remain open.
- HTTP run creation now captures tenant-scoped entity records from one
  RocksDB snapshot, persists exact sequence/count/bytes/SHA-256, and sets
  `dataset_revision_verified=true` only on successful capture. The captured
  rows are atomically materialized as a restart-durable snapshot blob; entry to
  `RUNNING` revalidates blob integrity and fails closed. This is a point-in-time
  collection binding, not independently verified caller lineage. The additive
  MVCC-v2 identity primitive is not a provider: it records per-key versions,
  while training snapshot reads still use the legacy namespace and ordinary
  write paths do not establish complete collection history. The 2PC
  commit-version ADR is confirmed, but its implementation and
  history-completeness gates are not complete. A caller-supplied opaque
  revision remains an application reference alongside the authoritative
  captured fingerprint. See the
  [storage roadmap](../storage/ROADMAP.md#in-progress) and
  [commit-version ADR](../../audit/ADR_2PC_MVCC_COMMIT_VERSION.md).
- Create retries with the same idempotency key and canonical request digest return the original result; the same key with changed content conflicts.
- Verify tenant namespace, encryption, production wiring, backend availability and cleanup before reusing `BlobStorageManager`; never use client-controlled filesystem paths as storage IDs.
- Recovery must reconcile staged metadata, orphan blobs, missing payloads and failed purge work without reporting incomplete artifacts as ready.

### Test Strategy
- Unit tests for key isolation, schema validation, immutable versions, state transitions, idempotency, status/error mapping and pagination. The internal training-run slice has source tests for allowed/denied transitions, stale-status CAS, tenant isolation, BaseEntity representation, restart and bounded listing; CTest execution remains pending.
- On 2026-12-09, direct isolated execution passed 28/28 model-artifact-store GTests and 1/1 each for authenticated HTTP alias ingress and authenticated training-run listing. This does not establish CTest-wrapper coverage, HTTP run creation, dataset revision authority, serving lease drain or physical purge.
- Persistence tests must deserialize each stored artifact through `BaseEntity` and verify identity, schema, binary-payload round-trip and corruption rejection; this does not replace restart/recovery tests.
- Integration tests with real RocksDB restart and configured blob backend, including crashes before/after blob write and metadata publish, corrupt/missing payloads, retry, tombstone and purge.
- HTTP ingress tests for authorization, tenant isolation, payload limits, promotion and deletion; AQL tests for read-only pinned inference, collection access and model-schema mismatch.
- Keep in-memory registry tests distinct from persistence/recovery evidence and external-provider fixtures distinct from production backend evidence.

### Performance Targets
- Define nonzero configurable limits for payload size, request/upload duration, metadata page size, concurrent model loads, training-record cardinality and retention.
- Select defaults from representative artifact sizes and serving workloads; test each limit and limit-plus-one.
- Record cold/warm model-load latency, peak memory, blob I/O, list latency and purge/reconciliation cost before setting any release SLO.

### Security / Reliability
- Authorize before metadata or payload disclosure; do not allow cross-tenant existence leaks through get, list, conflicts or timing-sensitive error variants.
- Verify SHA-256 before deserialization; treat a digest as integrity, not signer provenance. Signed provenance and key lifecycle remain a separate trust-policy gate.
- Do not activate stale or unverified payloads after load failure. Keep in-flight serving references alive through tombstone, and block new loads after tombstone.
- Fail closed on missing backend, invalid schema, unauthorized tenant, corrupted payload and incomplete recovery; expose actionable operation/correlation identifiers.