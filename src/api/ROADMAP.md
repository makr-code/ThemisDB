---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-24"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# API Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: review | validated: 2026-11-18 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

## Current Status

Production API adapter surfaces exist for GraphQL, gRPC, WebSocket, tracing middleware, and OTLP export integration.

### Evidence boundary (reviewed 2026-11-18)

- `TransportPolicyMiddleware` is an opt-in HTTP-handler decorator, not a global listener filter. It rejects the request conditions listed in `API.md`; route installation, authentication, and authorization remain host responsibilities.
- `ITransportContract` defaults `capabilities()` to `None` and `classifyFailure()` to `None`; the latter is not a request validator. Consumers must use `TransportContractValidator` or an enforcing adapter policy.
- `test_api_phase4_concurrency.cpp` exercises the shared validator and policy; `test_api_degraded_mode.cpp` uses fixture adapters, and `test_api_wave_d_stress.cpp` simulates exporter/soak behavior. Those latter tests are not production transport or live-collector integration evidence.
- The OTLP exporter now rejects unsafe queue/batch/timing/retry configuration at construction and caps retries/back-off. Endpoint reachability and production deployment wiring remain operator/integration checks.
- No dated, representative benchmark result has been established by this review. Benchmark source budgets and synthetic test results are not release-performance passes.

## In Progress

- [~] **P0: Verify Batch B1 module-owned MCP registrations**
  (Target: DOC-WEEKLY-2026-W52). Metadata and index now contribute typed
  operations through the explicit MCP registration contracts. `get_stats` and
  `stats://database` require exact `READ_STATISTICS`; `list_indexes` requires
  exact `READ_SCHEMA`. Implementation compilation is recorded, with no fallback
  or dual path. Focused E2E plus retained revocation/denial/unavailable
  evidence are pending from the test agent; effective publication is
  therefore not yet accepted.
  Graph/query manager ownership is not part of this slice.

- [ ] **P1: Align transport adapters with the modular server migration**
  (Target: v3.0.0). Coordinate with the
  [server implementation plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md):
  inventory transport-specific exposure and errors, propagate trusted
  principal/tenant, deadline and cancellation context across the selected
  operation. For built-in gRPC, document CRUD and batch handlers use
  `ServerContext` to validate bearer credentials and read/write scopes, but
  do not poll cancellation or deadline while doing CRUD or item-loop work. The
  batch item cap (10,000) and host
  message caps (100 MiB each direction) do not provide an application-level
  aggregate byte/work budget below the transport ceiling or prevent full
  response materialization. Add byte/work limits and define whether
  cancellation stops before mutation, permits a partial non-transactional
  result, or triggers confirmed rollback for transactional work. Enabled-
  transport tests must assert both RPC response and resulting storage/
  transaction outcome, including a stop during multi-item work and an
  indeterminate rollback. The source declares cancellation cases for
  query/search. The Windows Debug focused CTest target passes its current
  query/search cases. No CRUD or batch cancellation tests were found. Verify policy
  parity and protocol-specific behavior on real enabled transports, including
  built-in gRPC and its distinct plugin-hosted RPC counterpart. Existing
  optional or unwired adapters must remain explicitly unavailable until their
  own gates pass. For built-in gRPC, `main_server` constructs a host-owned
  `QueryEngine` adapter and injects it into `ThemisDBGrpcService`. It injects
  the exact configured scoped-manager registry as `ScopedVectorReaderResolver`.
  `ThemisDBGrpcService` receives the HTTP server's
  borrowed `PolicyEngine` and configured entity tenant. All six query/search
  RPCs first preserve the verified bearer `data:read` gate, then require an
  exact read grant for verified principal, configured tenant, and collection;
  token tenant mismatch, absent policy/tenant, and ungranted resources fail
  closed. `ExecuteAQL`/`StreamAQL` currently admit only the single static
  `FOR var IN collection RETURN var` form, rejecting nested, graph, CTE,
  mutation, dynamic and unenumerable forms before engine execution.
  `FullTextSearch` and sparse-only `HybridSearch` authorize their exact
  collection. `VectorSearch` resolves the exact `VectorIndexManager::initScoped()`
  binding and uses manager-local candidate generation. `FilteredVectorSearch`
  resolves that same exact binding and passes a narrow validated JSON-context
  comparator evaluator into manager-local evaluator-aware search; unsupported
  forms fail before resolution and no global fallback exists. Dense `HybridSearch`
  now supports bounded deterministic rank fusion with optional
  exact-collection AQL; dense hydration and multi-collection search remain
  closed. Raw-writer, migration, durability, cluster and operational gates
  remain open for the broader vector lifecycle.
  The legacy unscoped path can persist caller primary keys without a trusted
  tenant/collection owner; index namespaces and key spelling therefore cannot
  establish a requested collection. `src/index/detail/vector_ownership_schema.h` defines
  and tests a strict version-1 binary ownership value for
  `(tenant_id, collection, logical_pk)`. The normal ingestion vector sink now
  requires explicit typed operation context and stores that value in the same
  entity as the vector; focused RocksDB ingestion tests verify stored decode.
  Separately, `VectorIndexManager` add/update and manager-owned batch writes
  compare incoming TVOWN with stored or pending ownership for the same key and
  reject malformed metadata, ownership changes/removal and adoption of an
  existing unowned record. The guard is per-manager and does not authenticate
  an owner, require TVOWN on an unowned first insert, coordinate concurrent
  managers/raw writers, or scope readers, rebuild/restore, deletes, caches or
  ANN candidates. The configured filesystem workflow can wire the vector sink
  with host-supplied `VectorWriteContext`; this bounded, non-transactional path
  does not establish ownership for other connectors or external writes.
  External transactional writes still cannot publish cache/ANN state
  commit-safely. Require authoritative migration/rebuild and namespace-bounded
  candidate generation across every writer and reader before broadening provider
  access. Never dual-read, infer owners from keys, or post-filter global ANN
  candidates.
  Focused direct-service tests cover explicit grants/denials, zero provider
  calls on denial, unsupported AQL isolation, tenant mismatch, and concurrent
  principals with different grants. The process CTest now starts
  `themis_server`, checks anonymous denial for all six methods, performs an
  authenticated exact-grant AQL read after a real write, and rejects
  ungranted collection reads. The current additive process-test extension also
  exercises authorized `StreamAQL`, `FullTextSearch`, and sparse-only
  `HybridSearch` through the listener, with exact-grant denial checks. The
  process fixture prepares real full-text and generation-contract-bound scoped
  vector data, then verifies listener results; it does not establish
  tenant-isolated storage.
  The process fixture now seeds a generation-contract-bound scoped vector and
  verifies one real gRPC hit. The full-host process CTest also generates an
  isolated CA/server/client credential set and proves that a trusted-root-only
  TLS client is rejected before an application RPC, while the mTLS client
  reaches the existing bearer and exact tenant/collection authorization tests
  with no insecure fallback. mTLS peer identity secures the transport only:
  the certificate is not mapped to an application principal or tenant, and
  bearer verification plus exact policy remain authoritative. Broader listener
  deadline/cancellation coverage remains open. Coordinate broader AQL execution
  authorization with [server roadmap](../server/ROADMAP.md#in-progress);
  this gRPC narrow parser does not close QueryEngine's general authorization
  contract.
- [ ] **P1: Make GraphQL AQL provider, schema/runtime contract, and result semantics explicit (API-FUNC-01)**
  (Target: DOC-WEEKLY-2026-W49; proposed release impact: v2.5.0).
  - **Scope / files:** `src/server/http_server.cpp`,
    `src/server/graphql_api_handler.cpp`,
    `include/server/graphql_api_handler.h`,
    `src/api/graphql_aql_resolver.cpp`, `src/api/graphql.cpp`,
    `tests/aql/test_aql_graphql_integration.cpp`, and focused server tests.
  - **Source evidence:** the host creates a `QueryEngine` only when storage
    and the secondary index exist; otherwise it creates a default handler
    with a null engine. The AQL resolver returns `Value::null()` without an
    error when that provider is absent. Although the schema declares
    `aqlMutation` as DML, its resolver delegates to the same query resolver as
    `aql`, which enters the query-only `AQLParser::parse()` runner rather than
    the transaction-block DML runner. Executor errors are represented in the
    GraphQL body, while the handler's normal executor response uses HTTP 200.
    The existing no-engine test asserts the null result, not a live endpoint
    contract or mutation persistence.
    `tests/integration/test_graphql_e2e.cpp` uses a mock executor and fixed
    data, so it is not evidence of HTTP-to-RocksDB execution.
  - **Observed vs target:** today an unavailable AQL provider can appear as
    successful `data: null`, and `aqlMutation` is a schema/runtime mismatch
    rather than a DML write path. Define an explicit unavailable-provider
    response and make the field's advertised contract match its execution; if
    it is intended to perform DML, wire the production transaction-block path
    with authorization and a verifiable commit outcome. Keep `QueryEngine`
    host-owned and its borrowed lifetime explicit; do not add a generic
    transport facade.
  - **Validation:** run the focused AQL integration target and a real
    `GraphQLApiHandler`/HTTP route test with absent and configured engines;
    exercise query variables, resolver failure, and prove that the current
    query-only `aqlMutation` path does not persist DML. If a real DML path is
    implemented, assert its authorization and persisted state separately.
  - **Acceptance criteria:**
    - [ ] An absent engine cannot silently satisfy `aql` or `aqlMutation`
      with a successful null result; preserve unrelated static version fields.
    - [ ] A configured engine's `aql` and `aqlMutation` results, resolver
      errors, HTTP status, and resulting stored state are asserted separately;
      the field is not described as committed DML unless the transaction
      runner and persisted outcome are verified.
    - [ ] Tests cover host-owned engine lifetime through request completion;
      no result is described as committed unless storage evidence establishes it.
- [~] **P0: Make GraphQL subscription callbacks lifetime-safe**
  (Target: v2.5.0). `GraphQLWsHandler` captures a raw `this`; a callback may
  pass `alive_` before `reset()` destroys the handler. `Changefeed` snapshots
  callbacks and unsubscribe does not join them. Use shared callback-owned
  state or a proven teardown barrier without blocking under a lock needed by
  the callback. Progress (2026-12-22): CDC callbacks now retain only the
  shared lifetime flag and delivery queue state, never the handler. The focused
  `test_changefeed_callback_lifetime_server_FocusedTests` passed concurrent
  publication versus `reset()` and destruction with real Changefeed/RocksDB.
  Keep in progress for sanitizer-enabled interleavings and full transport
  teardown evidence.
- [ ] **P0: Make GraphQL subscription binding and output explicit**
  (Target: v2.5.0). `extractOnChangeCollection` accepts a literal string only:
  a valid `$collection` variable or a null feed can register without a CDC
  callback. Resolve validated variables or return an explicit unsupported/
  unavailable error; never register a silent nonfunctional subscription.
  Bound queued frames by bytes and count, define overflow/close/replay, and
  wake the transport for outbound events without requiring a client frame.
  Test literal and variable collections, absent feed, idle client, slow
  consumer, `complete`, disconnect and subscription reuse with real feed
  events. Include GraphQL transport protocol close/error semantics.
- [ ] **P1: Establish GraphQL WebSocket host wiring**
  (Target: v2.5.0). The inspected `src/` server paths do not instantiate or
  dispatch `GraphQLWsHandler`; its compile-time inclusion and direct unit
  tests are not a live endpoint. Decide and document the supported route and
  capability profile; if enabled, wire a single owned handler per connection,
  authentication/tenant authorization, outbound wakeup, bounded teardown and
  protocol negotiation. Prove with actual HTTP/TLS WebSocket clients and
  enabled/disabled build profiles; otherwise report unavailable explicitly.
- [~] **P0: Enforce CDC authorization for every WebSocket route**
  (Target: v2.5.0). Source now enforces `cdc:subscribe`, verified
  principal/tenant and exact collection permission for dedicated upgrades,
  generic CDC frames and manager delivery. Revocation and policy change close
  the session; missing identity or global prefixes fail closed. Real TCP
  coverage is registered, but build/test execution was explicitly not
  performed in this work item. Coordinate with [server ROADMAP](../server/ROADMAP.md)
  to complete TLS/reconnect, credential replacement and queued-write race
  execution evidence.
- [ ] **P0: Propagate transactional document outcomes over gRPC**
  (Target: v2.5.0). `src/api/themisdb_grpc_service.cpp` maps an empty
  `readEntityJson` result to 404 and returns mutation errors without deciding
  the later transaction outcome. Adopt the status and failed-operation policy
  specified by [transaction ROADMAP](../transaction/ROADMAP.md).
  Acceptance: real gRPC tests distinguish missing entity, inactive transaction
  and injected storage failure, and verify a failed entity/index mutation
  followed by commit cannot persist partial changes. Preserve defined response
  compatibility and do not claim readiness from mock-only tests.
- [~] **P0: Reconcile gRPC transactional batch outcomes**
  (Target: v2.5.0). Transactional `BatchWrite` now stops on the first failed
  item and requests whole-transaction rollback; confirmed rollback reports
  zero counts, and successful counts mean staged rather than committed
  operations. Non-transactional writes retain independent per-item semantics.
  `tests/api/test_api_grpc_batch_transaction.cpp` adds enabled-gRPC coverage
  for explicit commit, explicit rollback, and a unique-index conflict between
  valid items, including entity/index checks after reopen. The proto exposes no
  transaction lifecycle RPC, so those decisions are currently exercised
  through the transaction manager. Keep this item open until that test is
  built and run in an enabled-gRPC profile and any rollback-unknown response
  path is verified. Coordinate the [transaction failed-operation
  contract](../transaction/ROADMAP.md) and [index uniqueness
  contract](../index/ROADMAP.md).
- [ ] **P0: Reconcile gRPC document keyspaces and read failures**
  (Target: v2.5.0). Non-transactional `GetDocument` probes `collection/key`
  before `entity:collection:key`, while transactional reads use the
  transaction's namespaced `entity:` key and HTTP entity GET uses
  `rel:table:pk`. Two existing values can therefore yield different answers;
  status-aware non-transactional reads stop on storage failures and report
  corrupt entity payloads, but cross-surface reconciliation remains open.
  Inventory actual producers, stored
  data and supported model/tenant semantics; agree canonical operation,
  conflict and migration behavior before changing paths. Do not introduce
  another compatibility fallback. Test real gRPC and HTTP paths with direct-
  only, entity-only and relational-only records, conflicting values, active
  transactions, missing keys, corrupt payloads, injected read errors and
  restart. Include committed transactional create followed by HTTP update
  or delete, then non-transactional gRPC GET, plus the reverse path and a
  conflicting direct gRPC key. Explicitly classify whether each surface
  promises the same logical document before deciding expected compatibility;
  prevent stale/deleted values from reappearing wherever that promise applies.
  Verify response, index and access-policy compatibility with the
  [storage](../storage/ROADMAP.md), [transaction](../transaction/ROADMAP.md)
  and [server](../server/ROADMAP.md) owners.
  Include the direct `collection/key` create/update/delete path's lack of
  `SecondaryIndexManager` and CDC capture in the supported-path matrix.
  Any path advertised as CDC-captured must prove that only committed successful
  mutations publish events and that failed/rolled-back work publishes none;
  otherwise report CDC capture as unsupported for that operation.
- [~] **P0: Propagate gRPC search document resolution failures**
  (Target: v2.5.0). Supported search paths must distinguish a missing document
  from a failed storage read or corrupt serialized entity. Preserve NotFound
  behavior where applicable; on storage or deserialization failure, return
  non-OK `INTERNAL`, `success=false`, and no partial hits. The built-in
  `VectorSearch` now resolves the exact manager-bound scoped provider and
  rejects `fetch_docs=true`, so document resolution is not entered.
  `FilteredVectorSearch` now supports the bounded proto comparator subset
  through exact scoped provider evaluation. Dense `HybridSearch` now performs
  bounded deterministic rank fusion from the exact provider and optional
  exact-collection AQL. Dense hydration and multi-collection search remain
  unsupported, and the scoped ANN production/benchmark gate is still open.
  Provider errors are explicit and return `UNAVAILABLE` with no hits. Tests
  must continue to verify exact scope isolation, denial before resolution and
  no global fallback.
  Sparse-only `HybridSearch` and `FullTextSearch` now tenant-bind document
  attachments: AQL keys are resolved through storage, stored direct JSON or
  BaseEntity data must carry the exact configured `tenant_id`, and no AQL body
  is attached directly. Sparse missing documents are omitted; tenant mismatch
  is `FAILED_PRECONDITION`, storage/deserialization failure is `INTERNAL`, and
  failures clear partial hits. Dense/vector/filtered-vector hydration remains
  unsupported. Focused real-RocksDB tests cover direct and BaseEntity records,
  valid/missing/mismatched tenants, and all-hit clearing. A migration remains
  required for pre-existing tenantless records; no legacy tenantless fallback
  is permitted. This is separate from owner-agreement keyspace reconciliation;
  do not change document identity or fallback behavior here.
- [~] **P0: Bind built-in gRPC document calls to verified application identity**
  (Target: v2.5.0). Document CRUD and batch now verify bearer static-token/JWT
  identity with injected `AuthMiddleware`, enforce `data:read`/`data:write`,
  reject duplicate credentials, and bind explicit transactions to the verified
  tenant. Missing middleware fails closed. Client identity/tenant metadata and
  TLS/mTLS alone never grant access. `main_server` passes the HTTP middleware.
  The full-host process E2E now qualifies mTLS composition with bearer and
  tenant/resource policy, but does not map the certificate peer to an
  application identity.
  Real insecure loopback tests in `test_api_grpc_batch_transaction.cpp` passed
  strict Windows Debug CTest for anonymous/spoofed/scope/tenant denials and
  authorized indexed writes, rollback and tenant-isolated autocommit.
  Remaining: certificate-to-principal/tenant mapping, broader
  collection/resource authorization and transaction principal ownership;
  tenant reads without explicit transactions currently return
  `FAILED_PRECONDITION`. No certificate-to-principal mapping is implemented or
  implied by the transport E2E.
  Acceptance: real enabled gRPC tests cover anonymous/insecure mode, TLS
  without client cert, verified mTLS peer with and without a mapped principal,
  tenant mismatch, read/write/delete scope mismatch and admin policy. Denials
  perform no RocksDB read/write, transaction staging, index mutation or CDC
  publication. Verify same-resource cross-transport behavior and status
  mapping after storage reopen; report the actual listen profile.
- [~] **P0: Honor gRPC conditional mutation and version contracts**
  (Target: v2.5.0). CRUD/batch mutations now use shared entity OCC transactions,
  including adapter-owned autocommit. Update checks `create_if_missing` and
  positive document versions; delete checks positive `expected_version`.
  Stale CRUD versions return `ABORTED`; create rejects existing documents.
  Mutation responses return shared versions instead of 0; separate direct
  document/counter writes are removed. Real loopback stale update/delete and
  authorized index persistence/removal after reopen passed focused Debug CTest.
  Remaining: read-version reporting, old direct-key migration/conflicts,
  concurrent writers, fault injection and delete/recreate qualification.
  Define atomic conditional mutation, version ownership, missing-key and
  transaction semantics with a migration for existing conflicting records.
  Fail explicit conditions on mismatch; do not claim atomicity from a
  successful document write alone. Test live gRPC with matching/stale versions,
  concurrent writers, existing/missing records, both transaction modes,
  counter write/read failures, delete/recreate, both key representations and
  restart; preserve protocol-compatible error and retry semantics.
- [x] protocol hardening and consistency pass for advanced API transport behaviors (Target: Q3 2026)
  - Evidence: test_api_transport_hardening.cpp (13 tests validating fail-closed behavior, version negotiation, bounded resources)
- [x] benchmark and release-gate consolidation for API transport paths (Target: Q3 2026)
  - Evidence: bench_api_transport.cpp (13 benchmarks covering parsing, serialization, validation, tracing overhead)
- [x] observability and transport reliability alignment under sustained concurrency (Target: Q3 2026)
  - Evidence: test_api_observability.cpp (12 tests validating metrics, bounded queues, thread safety)

## Planned Features

### Short-term (3-6 months)
- [x] complete remaining API surface specification and contract consistency tasks (Target: Q4 2026)
  - Evidence: api_transport_contracts.h, api_error_taxonomy.h, api_transport_policy.h/cpp
- [~] strengthen degraded-mode handling for optional transport features (Target: Q4 2026)
  - Evidence: `tests/api/test_api_degraded_mode.cpp` covers fixture capability unavailability, transient errors, policy composition, and mixed traffic. Production optional-transport availability/recovery remains an integration gap; no generic fallback is claimed.
- [x] extend integration diagnostics for protocol-level failure classes (Target: Q4 2026)
  - Evidence: `DegradedModeDiagnosticsTest/AllFailureClassesHaveActionableMessages` validates that every failure class produces an ERR_-prefixed actionable message for operator triage

### Mid-term (6-12 months)
- [x] expand direct benchmark coverage for currently proxy-like API goals (Target: Q1 2027)
  - Evidence: `benchmarks/api/bench_api_transport.cpp` + `benchmarks/api/bench_api_release_gates.cpp` + `benchmarks/server/bench_api_endpoints.cpp` cover mock transport helpers, policy gates, and server endpoint loops.
- [!] re-baseline API latency and throughput envelopes for representative load profiles (Target: Q1 2027)
  - Evidence: gate cases GATE-API-01..06 and sustained/mixed loops exist in `benchmarks/api/bench_api_release_gates.cpp`; no dated result establishes a baseline, and target-label mapping remains mismatched. See `PERFORMANCE_EXPECTATIONS.md`.
- [x] harden multi-transport operational controls across deployment topologies (Target: Q1 2027)
  - Evidence: fail-closed transport policy middleware, bounded gRPC startup lock reacquisition timeout, and explicit GraphQL WS protocol error responses for malformed/pre-init/unknown message types.

## Implementation Phases

### Phase 1: Design / API Contract
- [x] lock transport-surface contracts for active major line (Target: Q3 2026)
  - Evidence: include/api/api_transport_contracts.h — `ITransportContract`, `TransportContractValidator`, `TransportCapability`, `kSupportedApiVersions`, `kMaxPayloadBytes`, `kMaxPathBytes`
- [x] define explicit failure contracts across GraphQL/gRPC/WebSocket adaptation paths (Target: Q3 2026)
  - Evidence: include/api/api_transport_contracts.h — `TransportFailureClass` enum with 9 canonical failure classes and Doxygen-documented HTTP status mapping

### Phase 2: Core Implementation
- [x] close remaining hardening deltas in protocol-adapter and middleware surfaces (Target: Q4 2026)
  - Evidence: include/api/api_transport_policy.h + src/api/api_transport_policy.cpp — `TransportPolicyMiddleware` enforces 5 policy rules (malformed request, path length, payload limit, version check, Content-Type for mutating methods)
- [x] align gRPC and WebSocket edge behavior with shared API policy contracts (Target: Q4 2026)
  - Evidence: `ITransportContract` interface implemented by `TransportPolicyMiddleware`; `TransportCapability` flags enable per-deployment capability advertising for gRPC and WebSocket adapters

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-closed behavior for malformed payload and unsupported capability states (Target: Q4 2026)
  - Evidence: `TransportPolicyMiddleware::handle()` returns immediately on any policy violation without calling inner handler; validated in test_api_phase4_concurrency.cpp and test_api_degraded_mode.cpp
- [x] unify error taxonomy across transport adapters and middleware paths (Target: Q4 2026)
  - Evidence: include/api/api_error_taxonomy.h — `ApiErrorTaxonomy` with `toErrorCode()`, `toHttpStatus()`, `toMessage()`, `isClientError()` covering all 9 `TransportFailureClass` values

### Phase 4: Tests
- [x] expand focused regressions for high-concurrency and transport-edge scenarios (Target: Q4 2026)
  - Evidence: tests/api/test_api_phase4_concurrency.cpp — 14 tests covering 32×50 concurrency matrix, payload boundary, path length boundary, method×version×payload combination matrix, taxonomy correctness
- [x] extend deterministic integration matrix coverage for protocol combinations (Target: Q4 2026)
  - Evidence: `Phase4MatrixTest/ValidProtocolCombinationsSucceed` — 6 methods × 3 version states × 2 content-type variants = 36 deterministic combinations validated

### Phase 5: Performance and Hardening
- [x] lock benchmark-backed release gates for API parsing/execution/serialization hot paths (Target: Q4 2026)
  - Evidence: `benchmarks/api/bench_api_release_gates.cpp` — GATE-API-01..06 with documented target budgets; see `PERFORMANCE_EXPECTATIONS.md` for mapping caveat and baseline-validation limits.
- [!] validate p95/p99 envelopes under representative concurrency profiles (Target: Q4 2026)
  - Evidence: `BM_PolicySustainedGetThroughput`, `BM_PolicySustainedPostThroughput`, and `BM_PolicyMixedRequestTypes` provide benchmark cases, but no measured p95/p99 result is recorded.

### Phase 6: Documentation and Acceptance
- [x] core API docs aligned to source-verifiable behavior
- [x] roadmap/future vs changelog role separation synchronized

## Production Readiness Checklist

- [x] core transport adapter surfaces documented and source-verified
- [x] security and failure handling documented at module level
- [~] benchmark inventory and mapping caveat documented in `PERFORMANCE_EXPECTATIONS.md`; target-label reconciliation remains open
- [!] shared protocol hardening and concurrency regressions are complete, but production route/auth, rate-limiter, allow-list, and exporter lifecycle evidence remains open; see Wave 2/3.
- [!] benchmark cases and commented target budgets exist; a passing release-baseline result and semantic target-map reconciliation are not established by this documentation review
- [x] Phase 1: transport-surface contracts locked (api_transport_contracts.h)
- [x] Phase 2: hardening deltas closed — TransportPolicyMiddleware enforces 5 canonical rules
- [x] Phase 3: error taxonomy unified — ApiErrorTaxonomy covers all 9 failure classes
- [x] Phase 4: concurrency/edge regressions expanded (14 tests in test_api_phase4_concurrency.cpp)
- [~] Phase 5: benchmark cases and candidate budgets are defined; target-map reconciliation and a passing baseline remain open.
- [~] Q4 2026 fixture-level degraded-mode cases exist in `tests/api/test_api_degraded_mode.cpp`; production optional-transport availability/recovery remains an integration gap.

## Known Issues and Limitations

- transport surfaces remain configuration/capability dependent by deployment profile.
- some API surfaces may require feature flags for optional protocol support (WebSocket, gRPC reflection).
- `benchmarks/benchmark_target_mapping.json` currently assigns several API target labels to unrelated cases; do not use those entries as direct release evidence until reconciled.
- remaining transport and integration blockers are tracked in the open P0 tasks
  above; medium-severity cleanup remains in MODULE_GAPS.md Wave A/B/C.

## Research Assessment and v2.5.0 / v3.0.0 Wave Plan

**Assessment date:** 2026-11-18. This is a module-level proposal, not a release commitment; root `ROADMAP.md` and release governance remain authoritative.

### Current maturity and evidence-based gaps

**Overall maturity: 3/5 — integrated adapter layer with focused contract tests and bounded exporter configuration; not yet release-qualified by reproducible, representative API performance, production route-wiring, and security evidence.** The scale is an engineering assessment: 1=concept, 2=partial implementation, 3=integrated and focused-tested, 4=measured and security-validated, 5=operationally qualified.

| Area | Assessment | Repository evidence and gap |
|---|---|---|
| Performance and scale | Partial | `benchmarks/api/bench_api_transport.cpp` and `bench_api_release_gates.cpp` cover helper/policy paths; `benchmarks/server/bench_api_endpoints.cpp` covers in-process endpoint cases. The six GATE-API budgets are source comments, not measured passes. `PERFORMANCE_EXPECTATIONS.md` documents both the unrelated target mappings and lack of an archived baseline result. These do not establish end-to-end capacity or tail latency under offered load. |
| Application scenarios and usability | Integrated, with compatibility gaps | GraphQL, gRPC, WebSocket, and tracing/export surfaces exist. The GraphQL parser documents unsupported inline fragments and directives; `IGRPCBridge` has no concrete implementation. The API boundary does not own HTTP routing, authentication, query execution, or storage, so end-to-end behavior depends on `server`, `auth`, `query`, and CDC integration. |
| Security and resilience | Strong request-validation foundation; controls need verification | Shared transport policy and protocol handlers reject malformed/unsupported input where installed; gRPC TLS startup fails closed, WebSocket CDC checks authorization, and the OTLP queue is bounded. `src/api/SECURITY.md` says production HTTP route installation is unverified; `include/api/SECURITY.md` records uncapped active rate-limiter keys and an unverified `QueryAllowList` call site. Production GraphQL limit/introspection configuration also needs call-site verification. OWASP API4/API5 make resource consumption and function-level authorization explicit API risks; control coverage must be verified at the integrated entry point, not inferred from helper tests. |
| Governance and maintainability | Contracts and focused tests exist; evidence traceability is incomplete | `api_transport_contracts.h` and `api_error_taxonomy.h` define shared contracts, and `tests/api/CMakeLists.txt` registers focused tests. The default `ITransportContract::classifyFailure()` returns `None` without validation; the helper is not safe as a validity decision. Benchmark labels need reconciliation and the generated Doxygen snapshot is stale (`IMPLEMENTATION_SUMMARY.md`). Optional protocol build flags and the API/server ownership split need to remain visible in validation. |
| Architecture and operations | Clear boundary; deployment-dependent | `ARCHITECTURE.md` keeps transport adaptation separate from server routing and query/storage behavior. Optional gRPC/WebSocket support and telemetry integration vary by build/deployment. OpenTelemetry's HTTP conventions recommend duration and active-request signals; instrumentation must avoid sensitive or unbounded-cardinality attributes. |

The existing roadmap's Wave D section says p95/p99 baselines exist, while the source-oriented `PERFORMANCE_EXPECTATIONS.md` says benchmark runs and target mappings do not establish a passing release baseline. Until a dated, reproducible result artifact is linked, treat the baseline and release-gate status as **[!] unverified**, not as a measured pass.

### Research findings and design implications

- **Tail latency and scalability:** Dean and Barroso, *The Tail at Scale* (Communications of the ACM 56(2), 2013, [doi:10.1145/2408776.2408794](https://doi.org/10.1145/2408776.2408794)), show why latency variability becomes important at service scale. Use offered-load tests and report percentile distributions, throughput, errors, and saturation; sequential microbenchmarks alone cannot support capacity claims. Constant-throughput tools such as [wrk2](https://github.com/giltene/wrk2) account for coordinated omission in latency reporting.
- **Security and resource governance:** [OWASP API Security Top 10 2023, API4](https://api-security.owasp.org/editions/2023/en/0xa4-unrestricted-resource-consumption/) recommends explicit request/data bounds and rate limits; [API5](https://api-security.owasp.org/editions/2023/en/0xa5-broken-function-level-authorization/) emphasizes authorization checks at every function boundary. Therefore test the composed production handler path and bound state growth, not just individual policy helpers.
- **Protocol and operations interoperability:** [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110) is the HTTP semantics baseline for status and response behavior. [OpenTelemetry HTTP metric conventions](https://opentelemetry.io/docs/specs/semconv/http/http-metrics/) define request-duration and active-request signals; follow their semantic conventions while excluding raw query strings, identifiers, and other sensitive/high-cardinality values.

These are engineering standards and systems research, not a claim that the module has completed standards conformance or workload validation. Performance targets below are proposed acceptance gates; capture a representative baseline before using them as release evidence.

### v2.5.0 — compatible hardening and evidence closure

#### Wave 1 — Benchmark integrity and runtime baseline

- **Priority / effort:** P0; 2–3 engineering weeks, excluding dedicated hardware provisioning.
- **Goal:** Make API performance claims reproducible and representative without changing public contracts.
- **Tasks:**
  - [ ] Reconcile API entries in `benchmarks/benchmark_target_mapping.json` with the actual benchmark cases and record the owning test/benchmark source (Target: v2.5.0).
  - [ ] Capture a dated baseline for GATE-API-01..06 and representative GraphQL/HTTP endpoint workloads; report p50/p95/p99, throughput, errors, offered load, and host/build configuration (Target: v2.5.0).
  - [ ] Add or configure a constant-offered-load endpoint test with at least three load levels up to measured saturation; retain raw results and link them from this roadmap (Target: v2.5.0).
- **Dependencies:** `benchmarks/server/bench_api_endpoints.cpp`, benchmark CI, and representative hardware; coordinate endpoint setup with `src/server/`.
- **Risk / trade-off:** Shared or frequency-variable runners can make small deltas noisy; microbenchmark budgets must not be misrepresented as end-to-end SLOs.
- **Success metrics:** Zero API target labels mapped to unrelated cases; all six documented gate budgets have recorded measured outcomes; each load profile records percentile latency, throughput, and error rate. After establishing a stable baseline, flag regressions exceeding 5% in p95 or p99 for the same workload and environment.
- **Validation:** Run API focused tests and benchmark targets; repeat each fixed-load profile at least five times on pinned representative hardware; verify the generator sustains its configured arrival rate and publish the configuration and results.

#### Wave 2 — Bounded admission and authorization assurance

- **Priority / effort:** P0; 3–5 engineering weeks.
- **Goal:** Verify and close high-impact resource-consumption and authorization gaps across the composed API entry paths.
- **Tasks:**
  - [ ] Inventory production HTTP routes and verify where `TransportPolicyMiddleware` and authentication middleware are installed; document any intentional exceptions with their compensating controls (Target: v2.5.0).
  - [ ] Trace `QueryAllowList::enabled_` to production request enforcement; either connect the configured allow-list to the GraphQL execution path with fail-closed tests or remove/rename the misleading state through the compatible API process (Target: v2.5.0).
  - [ ] Trace production GraphQL entry points and verify they use the intended `QueryLimits` profile, including introspection policy; the current HTTP handler calls `Parser::parse(query)` defaults. Document development-only `defaults()` use and test the actual route profile (Target: v2.5.0).
  - [ ] Enforce GraphQL operation-aware authorization: `GraphQLPost` currently requires only `data:read` and the handler does not pass verified principal/tenant context to resolvers. The schema declares `Mutation.aqlMutation` as DML, but its resolver uses the query-only AQL runner and does not currently perform DML. Make the schema/runtime contract truthful; any GraphQL write path must require write plus resource authorization before side effects, and a `data:read` principal must be denied (Target: v2.5.0).
  - [ ] Make GraphQL AQL resource limits preventive: the fixed complexity surcharge does not inspect embedded AQL, low-complexity AQL receives unlimited row/memory limits, and `executeAqlWithLimits()` checks limits after execution. Enforce cancellation/deadlines and row/memory budgets during work, with tests proving no storage side effects or unbounded materialization occur after rejection (Target: v2.5.0).
  - [ ] Add a configurable upper bound and deterministic full-capacity behavior for distinct rate-limiter keys; prove idle-key cleanup does not permit unbounded growth (Target: v2.5.0).
  - [ ] Add negative authorization and resource-limit integration tests for each enabled transport, coordinating HTTP/auth-owned checks with `src/server/` and `src/auth/` (Target: v2.5.0).
- **Dependencies:** Confirmed production call sites, deployment defaults, and agreement from the owners of server/auth integration.
- **Risk / trade-off:** A stricter quota or default deny can affect existing clients; define configuration and migration behavior before enabling enforcement by default.
- **Success metrics:** Every production route has a documented policy/auth disposition; the GraphQL schema does not advertise `aqlMutation` as executable DML until a real authorized write path exists; unsupported or disallowed writes are rejected before resolver/storage side effects; production GraphQL routes use the approved introspection/limit profile and enforce AQL execution budgets before materialization; every unauthorized test case is denied and auditable; rate-limiter key state never exceeds its configured capacity under a test with at least 10× that many distinct keys.
- **Validation:** Route-wiring review plus integration tests for middleware bypasses, GraphQL production/default limit profiles, query-only `aqlMutation` behavior and absence of DML persistence, any explicitly enabled write path's authorization and persisted outcome, denied-side-effect guarantees, cancellation and result bounds, disabled/enabled allow-list behavior, concurrency at capacity, eviction/denial semantics, and authorization failures; run sanitizer-enabled focused tests and a bounded-cardinality stress test.

#### Wave 3 — Operational signals and deployment consistency

- **Priority / effort:** P1; 2–4 engineering weeks.
- **Goal:** Make overload, protocol degradation, and telemetry loss observable without coupling telemetry delivery to database-operation success.
- **Tasks:**
  - [ ] Define ownership and emit/test request-duration and active-request signals for API-owned adapters, using OpenTelemetry HTTP semantic conventions where applicable (Target: v2.5.0).
  - [ ] Add focused regression coverage for the existing gRPC `grpc_requests_total{method,status}` path: verify method/status increments in a `THEMIS_HAS_PROMETHEUS` build, confirm the shared registry reaches HTTP `/metrics` exactly once through `ConfigMetricsExporter::collect()`, and verify no metric is emitted when the registry is absent or the feature is disabled (Target: v2.5.0).
  - [ ] Ensure exporter queue depth, retries, and dropped-span counts are observable and documented with operator actions; define `exportedSpanCount()` as transport-level HTTP 2xx unless OTLP response-body/partial-success accounting is implemented, validate the trace/span identifier contract at the `TracingMiddleware`→exporter boundary, and keep metric attributes low-cardinality without payloads, query strings, or client identifiers. Coordinate cross-tracer wiring with the observability owner rather than introducing a duplicate facade (Target: v2.5.0).
  - [ ] Validate protocol capability and configuration reporting for enabled/disabled gRPC, WebSocket, and OTLP builds (Target: v2.5.0).
  - [ ] Bound stop-time exporter draining by the configured batch size and verify producer shutdown, enqueue races, and retry exhaustion with lifecycle tests (Target: v2.5.0).
- **Dependencies:** Wave 1 baseline; coordination with `src/server/` and `src/observability/` for listener-owned metrics and existing telemetry conventions.
- **Risk / trade-off:** Added signals consume CPU and storage; avoid raw labels and establish sampling/aggregation rules before broad rollout.
- **Success metrics:** Integration tests observe the documented signals for every enabled transport; no sensitive or per-request identifier is used as a metric attribute; tracing/metrics add no more than 5% p95 latency over the Wave 1 baseline under the same profile.
- **Validation:** Focused observability and degraded-mode tests, mixed-load exporter saturation test, and benchmark comparison with instrumentation disabled/enabled.

### v3.0.0 — explicit cross-transport contract evolution

Any public breaking change below requires consumer inventory, an approved migration path, and synchronized API/changelog documentation. The v3.0.0 target is strategic; it does not authorize an API break by itself.

#### Wave 4 — Versioned contract and GraphQL capability definition

- **Priority / effort:** P1; 4–6 engineering weeks, including consumer migration design.
- **Goal:** Publish an explicit, testable API contract for supported protocol and GraphQL behavior.
- **Tasks:**
  - [ ] Specify version negotiation, capability discovery, canonical error fields, and transport-specific status mapping for HTTP/gRPC/WebSocket (Target: v3.0.0).
  - [ ] Decide the supported GraphQL specification subset; specify inline-fragment and directive semantics before implementation, or keep those constructs explicitly rejected (Target: v3.0.0).
  - [ ] Inventory external uses of deprecated `Parser::error()` and gateway-hook methods and document removal or replacement steps (Target: v3.0.0).
- **Dependencies:** Wave 1 evidence, consumer/call-site inventory, and API design approval.
- **Risk / trade-off:** Expanding syntax or changing error shapes can alter resolver behavior and break generated/client code; defer unsupported semantics rather than ship ambiguous partial support.
- **Success metrics:** Every declared capability and failure class has a contract test across each applicable transport; every deprecated symbol has a verified use inventory and migration disposition; unsupported syntax remains deterministically rejected.
- **Validation:** Contract conformance matrix, parser fixtures for accepted/rejected grammar, compatibility tests against v2 behavior, and reviewed migration notes before removing or changing any public symbol.

#### Wave 5 — Shared policy and lifecycle cleanup

- **Priority / effort:** P1; 3–5 engineering weeks.
- **Goal:** Reduce duplicate transport behavior and retire abstractions that have no verified production use.
- **Tasks:**
  - [ ] Define one transport-neutral admission/error policy contract and map its bounded-input, quota, capability, and failure semantics onto each supported adapter (Target: v3.0.0).
  - [ ] Based on a documented consumer need, either provide a tested concrete `IGRPCBridge` implementation or retire the unused interface through the approved major-version migration (Target: v3.0.0).
  - [ ] Remove deprecated gateway-hook and parser error paths only after Wave 4 call-site review and compatibility approval (Target: v3.0.0).
- **Dependencies:** Wave 2 security behavior and Wave 4 contract approval; gRPC build/runtime availability.
- **Risk / trade-off:** Consolidation can obscure protocol-specific behavior or introduce lock/latency regressions; preserve explicit adapter boundaries and avoid a universal abstraction without consumer evidence.
- **Success metrics:** Shared contract tests pass for 100% of enabled adapters; no removed symbol remains in in-repository call sites; policy and error behavior match across transports for equivalent failure classes.
- **Validation:** Cross-transport integration matrix in gRPC/WebSocket enabled and disabled build profiles; API ABI/API compatibility check; concurrency and performance regression tests against Wave 1 baselines.

#### Wave 6 — Release and compliance qualification

- **Priority / effort:** P1; 3–5 engineering weeks, plus external security and representative-hardware review.
- **Goal:** Qualify the API boundary for the v3 contract with auditable security, performance, and operations evidence.
- **Tasks:**
  - [ ] Maintain a versioned inventory of API-owned public capabilities and link server-owned HTTP routes to their owning contracts and authorization checks (Target: v3.0.0).
  - [ ] Run malformed-input fuzz/property tests and sustained mixed-transport load with overload, cancellation, exporter failure, and recovery cases (Target: v3.0.0).
  - [ ] Publish a release evidence bundle containing test, benchmark, security review, configuration matrix, and runbook results; mark any unrun scenario as an explicit limitation (Target: v3.0.0).
- **Dependencies:** Waves 1–5, release-critical CI on `develop`, representative hardware, and security/operations reviewers.
- **Risk / trade-off:** Cross-module routes, authentication, and release gates are not owned by `api`; sign-off can be blocked by missing server/auth evidence outside this module.
- **Success metrics:** 100% of inventoried public API capabilities have an owner, version, auth boundary, and failure contract; zero unresolved critical/high API-boundary findings at sign-off; all supported build profiles pass focused tests; benchmark results meet the approved v3 budgets with no unexplained regression.
- **Validation:** `release_critical` CI, focused API and cross-module integration suites, sanitizers/fuzz corpus, representative fixed-load benchmark, security review, and operator runbook walkthrough.

### Assumptions, open questions, and residual risks

- No production traffic mix, representative hardware configuration, or dated raw API benchmark result was found in the scoped source/test/benchmark review; Wave 1 must establish these before committing absolute latency or capacity SLOs.
- The degraded-mode and Wave D tests use local fixture/simulation adapters; they establish deterministic modeled behavior, not recovery of a production transport or a live OTLP collector.
- Transport validation does not enforce the declared 8192-byte header-value constant or validate Content-Type values. The shared policy is opt-in and does not provide authentication/authorization. Production-route coverage remains a server/auth integration gate.
- `ITransportContract::classifyFailure()` has a default `None` result for any input. Until a compatibility-reviewed contract change, callers must not treat that default as validation; use `TransportContractValidator::validate()` or the configured middleware.
- OTLP endpoint/TLS/auth configuration is not fully validated at construction. A bad collector endpoint causes telemetry loss, reported by dropped counts/logs, without failing database requests; deployment health must monitor this separately.
- `TracingMiddleware` copies the correlation ID into `SpanData::trace_id`; the exporter strips dashes and normalizes length/case but does not validate hexadecimal characters, and derives an absent `span_id` from the trace ID. The exporter counts HTTP 2xx without interpreting OTLP partial-success response details. This is component behavior, not proof the HTTP host exports these spans; reconcile identity and delivery semantics with the open observability tracing contract task.
- The OTLP worker's final stop-time drain can exceed `batch_size`; `stop()` joins after synchronous retry work, and concurrent enqueue during shutdown is not covered by a production lifecycle test. Callers must stop producers first; bounded shutdown remains a Wave 3 release gate.
- The roadmap's prior statement that representative p95/p99 baselines exist is not supported by the benchmark source and performance-expectations document reviewed here; a linked result artifact is required to resolve the discrepancy.
- HTTP routing and general authentication are owned outside `api`; production route installation of transport/auth middleware, GraphQL safe-limit configuration, and allow-list enforcement remain to be verified with `server` and `auth`. Optional gRPC/WebSocket support also means build-profile coverage is required.
- The required OpenAPI/API inventory scope and whether `IGRPCBridge` has external consumers are not established by this review. Resolve both with the owning teams before Wave 4/5 contract decisions.
- External references were reviewed on 2026-11-06; standards evolve. Recheck the linked RFC, OWASP, and OpenTelemetry sources at each major contract review.

## Breaking Changes

No public API signature change is planned for v2.5.0. Invalid OTLP exporter settings that could cause unsafe queue behavior or non-bounded waits now fail construction; deployments must use the documented configuration ranges. The v3.0.0 waves may propose public contract changes only after consumer inventory, API design approval, and migration notes; any approved change must be recorded in the changelog before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `api`
- [~] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027) — Evidence: `tests/api/test_api_wave_d_stress.cpp` contains bounded simulations and `src/api/otlp_exporter.cpp` emits ERR_OTLP_-prefixed diagnostics; live-collector integration remains unverified.
- [!] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027) — Evidence: `SoakSimulation_100kRequests_NoBoundedResourceLeak` and `SoakSimulation_ConcurrentMixedLoad_NoLeak` exercise test fixtures, not production API handlers.
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027) — Evidence: docs/API_TRANSPORT_RUNBOOK.md (GraphQL, gRPC, WebSocket, OTLP, ERR_ codes, alerting thresholds, escalation path)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [~] Exporter failure paths expose drops and queue overflow, but stop-time drain/lifecycle behavior and live-collector recovery remain unverified (Target: Q1 2027) — Evidence: `OtlpExporter::flushBatch()` counts/logs failed spans and `enqueue()` warns on queue overflow; see Known Issues and Wave 3.
- [!] Representative-hardware p95/p99 baseline evidence is not verified (Target: Q1 2027) — API benchmark sources and soak tests exist, but no dated, reproducible result artifact was found in the reviewed scope; see `PERFORMANCE_EXPECTATIONS.md` and Wave 1.
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027) — Evidence: docs/API_TRANSPORT_RUNBOOK.md provides diagnosis commands, ERR_-prefixed remediation steps, Prometheus alert rules, and escalation path.
