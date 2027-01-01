---
Author: "ThemisDB Contributors"
Created: "2026-08-17"
Last Updated: "2026-12-31"
Status: "review"
Source Level: "level1"
SOT Domain: "module-behavior"
Canonical References: "src/server and include/server sources; tests/server and tests/audit/CMakeLists.txt; audit/evidence/security_release_evidence_contract_manifest.md; root ROADMAP.md"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Related: "DOC-WEEKLY-2026-W53"
---

Exact model backend not verifiable from final document text alone.

> **Roadmap-Hinweis:** Vage Bullets ohne Akzeptanzkriterien in Checkbox-Tasks ueberfuehren. Format: `- [ ] <Task> (Target: <Q/Jahr>)`.

<!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->

# Server Module Roadmap

## Current Status
The server stack includes HTTP/1.1, HTTP/2, HTTP/3, WebSocket, MQTT, PostgreSQL wire, gRPC, and GraphQL components. PostgreSQL wire now has a production-owned, opt-in listener and bounded provider-backed DDL/DML/SELECT framing, but it does not establish authenticated PostgreSQL principal context, real JDBC interoperability, or durable multi-statement transaction semantics; see [SVR-PG-01](#in-progress). Native MCP networking is opt-in and wired into `HttpServer` startup, but MCP is not production-ready and remains disabled by default until its security, cancellation, transport, and interoperability gates pass.

### Batch B1: MCP read registration migration

- [x] **SVR-MCP-B1-01: Verify module-owned statistics/index reads**
  (Target: DOC-WEEKLY-2026-W52). Implementation units compiled. Metadata now
  explicitly contributes `get_stats` and `stats://database`; index explicitly
  contributes `list_indexes`. The host owns and shares the database,
  `SchemaManager`, and `SecondaryIndexManager`, and `attachDatabase()` no
  longer constructs the secondary-index manager. Operations are typed and
  synchronous, assert exact `READ_STATISTICS`/`READ_SCHEMA`, preserve
  unavailable and denied semantics, and have no fallback or dual path. MCP edge
  admission/revalidation retains credential revocation checks. On 2026-12-24,
  the clean isolated B1 build passed the metadata and index operation targets
  plus `McpBatchB1E2EFocusedTests`; effective discovery, host-manager identity,
  JSON compatibility, missing providers, exact grants and stale/denied
  zero-provider invocation were verified.
  Graph/query manager migration is expressly out of scope.

### Batch B2: canonical MCP tenant entity read

- [x] **SVR-MCP-B2-01: Publish `get_entity` through the host-owned entity
  operation service** (Target: 2026-12-25). `main_server` composes one shared
  `TenantEntityOperationService`; `HttpServer` injects the same identity into
  `McpServer` and registers the explicit entity-module endpoint. The old
  transport-local default registration and `toolGetEntity` implementation are
  removed. Principal, tenant and credential revision come only from the
  authenticated MCP invocation context. The existing schema and success/error
  JSON are preserved. Raw entity mutations and index mutations remain
  suppressed on network MCP. There is no direct RocksDB, compatibility,
  fallback or alternate route. The clean isolated 2026-12-25 F: build linked
  `themis_server`; the endpoint CTest passed, entity-operation coverage passed,
  and focused real HTTP/WebSocket tests passed success, exact denial and
  explicit missing-provider outcomes.

### Batch B3: canonical MCP graph-node property read

- [x] **SVR-MCP-B3-01: Publish `kg_node_properties` through the graph-owned
  endpoint contribution** (Target: 2026-12-25). The graph module owns the
  endpoint registration and implementation; `HttpServer` passes the exact same
  host-owned `TenantEntityOperationService` used by Batch B2. No second service,
  local compatibility registration, wrapper, raw key, AQL or graph-manager
  fallback exists. The original discovery schema and response/error JSON are
  retained. Principal, tenant and credential revision come only from
  `McpServer::currentMcpTrustedContext()`. Network publication is explicit;
  `kg_neighbours` and `kg_shortest_path` remain transport-local and out of
  scope. The isolated F: build linked `themis_server`; the focused graph
  endpoint, shared entity-read endpoint and MCP network CTests passed, including
  72 network cases with real HTTP/WebSocket discovery, read, denial and
  missing-provider behavior. This is focused evidence only, not sustained-load
  or deployment qualification.

### Batch B4: canonical MCP schema validation

- [x] **SVR-MCP-B4-01: Publish `schema_validate` through metadata-owned
  composition** (Target: 2026-12-25). `McpServer` no longer registers or
  implements the tool. `HttpServer` explicitly publishes the metadata
  endpoint over one host-owned `SchemaValidationOperation` composed from the
  existing canonical `SchemaReadOperation`; no second manager or security
  provider is constructed. Network admission requires exact `READ_SCHEMA` on
  the request collection before source access, and trusted principal, tenant
  and credential revision come only from MCP invocation context. The external
  tool schema and normal validation envelope are preserved. Required,
  nullable and supported JSON property types are validated; unsupported
  declarations, invalid input, denied access, stale credentials, unavailable
  providers and missing tables fail explicitly. The isolated F: Debug
  production server build succeeded, and operation, registry and the complete
  MCP network CTest passed over HTTP/WebSocket.

### Batch B9: canonical MCP schema diff

- [x] **SVR-MCP-B9-01: Publish the persisted schema diff through metadata
  ownership** (Target: 2026-12-26). `McpServer` no longer registers or
  implements `schema_diff`. `HttpServer` composes the explicit metadata
  endpoint from the exact host-owned `SchemaVersionManager`, metadata
  authorization provider and `AuthMiddleware`. The public `collection`
  requirement and optional string versions are preserved. Positive decimal
  parsing, omitted-version current resolution, exact collection `READ_SCHEMA`,
  current-credential fencing and typed input/history/version/stale/backend
  outcomes are enforced before publication. Equal versions return the real
  empty manager diff. The shared manager serializes its public calls internally
  for concurrent HTTP/MCP consumers. No history parser or second provider is
  introduced.

### Batch B5: host-owned MCP query provider

- [x] **SVR-MCP-B5-01: Share the process query engine with MCP without a
  transport-local provider** (Target: 2026-12-25). `main_server` creates one
  `QueryEngine` when gRPC or MCP requires it from the exact host database,
  secondary-index, graph-index and vector-index owners. The same shared
  identity is passed through `HttpServer::Config::query_engine` to
  `McpServer::attachQueryEngine()`. `attachDatabase()` no longer constructs
  graph/query objects, and `attachSecondaryIndexManager()` retains only the
  still-unmigrated mutation dependency. The obsolete two-argument database
  overload is removed. Database reattachment invalidates the query provider
  explicitly; missing providers return `QUERY_PROVIDER_UNAVAILABLE`. No
  fallback, shim, local engine or second provider is retained. Query tool
  parsing/execution and endpoint migration remain follow-up work. The isolated
  F: debug build linked `themis_server`; focused query/graph CTests and the
  complete MCP network CTest passed.

### Batch B6: canonical MCP query endpoint

- [x] **SVR-MCP-B6-01: Publish the bounded query-owned MCP `query` read
  operation** (Target: 2026-12-25). `HttpServer` composes one
  `QueryReadOperation` from the exact host `QueryEngine`, shared policy engine
  and database tenant. The query module explicitly registers the existing
  `query` schema and successful response JSON. Principal, tenant and credential
  revision come only from `currentMcpTrustedContext()`. The operation owns
  language normalization, SQL/Cypher transpilation, exact collection
  extraction, exact grants, read-only safety, request-aware cancellation and
  deadline, output limits and typed failures. DML and unsupported traversal or
  vector/content query shapes are explicit failures. `McpServer` no longer
  registers, authorizes or implements the public query tool. Focused
  operation/endpoint tests, production linking, graph/query CTests and real
  HTTP/WebSocket success, denial and missing-provider network evidence are
  required for closure; this remains focused evidence, not sustained-load or
  deployment qualification.

- [~] **SVR-MCP-CROSS-READ-01: Publish canonical all-or-error
  relational/vector/graph reads** (Target: v2.5.0). The host owns one
  `CrossDomainReadOperation` and registers `cross_domain_read` once with MCP.
  The endpoint uses only authenticated principal/tenant/credential context and
  exact collection grants; rejects client identity/owner fields; resolves only
  the exact configured scoped vector binding; and hydrates graph topology
  through the canonical bounded graph operation. Relational, vector and graph
  values are published together or not at all. Pending vector publication maps
  to typed temporary provider unavailability rather than storage corruption.
  One committed RocksDB snapshot now spans relational, vector, graph topology
  and graph-node hydration. The isolated MCP-enabled real-RocksDB host CTest
  passed 7/7 with restart, pending-decision, storage-failure and deterministic
  concurrent-commit/no-mixed-generation coverage. Production-ingress evidence
  remains required before closure.

On 2026-12-08, `themis_server` began constructing one process-shared
`LoRAOrchestrator`, registering it with the lightweight LoRA factory and
attaching the existing `LoRAApiHandler` to `HttpServer`. `/api/v1/llm/lora/*`
routes now delegate to that handler and use server `requireAccess()` scopes.
This closes the former HTTP-local unavailable route seam; it does not add
tenant-authorized training, a production training backend, Raft publication or
multi-node serving, which remain separate roadmap work.

The same server block now also installs the real PEFT subprocess backend and
Safetensors→GGUF converter when configured trainer/converter scripts exist;
missing scripts leave the backend unavailable instead of using a fallback.
Tenant-bound snapshot training, Raft publication and multi-node serving remain
separate acceptance gates.

On 2026-12-08, the server also exposes its initialized `KeyProvider` through
`HttpServer::getKeyProvider()` and optionally wires
`AdapterProvenanceSigner`/`AdapterProvenanceVerifier` into the LoRA
orchestrator through `THEMIS_LORA_SIGN_KEY_ID`. Signed imports, hot-load and
training remain mandatory; an absent or unusable key fails closed.

The server now also resolves the authenticated tenant through
`HttpServer::extractAuthContext()` and wires `THEMIS_LORA_TRAIN_TENANT` to
the existing MVCC `TrainingSnapshotReader`. Dataset POST submission uses
`createAdapterFromSnapshot()` and rejects reader/tenant mismatch or missing
durable pins; inline samples remain unavailable. The LoRA HTTP suite passed
17/17 tests after removing the separate GMock DLL from that no-Mock target.

Cross-module provider/consumer status is tracked centrally in
[PROVIDER_CONSUMER_WIRING_GAPS.md](../PROVIDER_CONSUMER_WIRING_GAPS.md).
The server-owned entries are `WR-01` through `WR-04`, `WR-07`, `WR-09`,
`WR-10`, `WR-11`, and `WR-15`; they do not imply that a declaration or test
target proves production wiring.

On 2026-12-14, `HttpServer` gained an opt-in read-only Agent Skills catalog
from the absolute operator-configured `THEMIS_AGENT_SKILLS_ROOT` and an
optional exact-revision Skill-to-RAG handoff. Startup scans the catalog and
fails if a configured root cannot be read; the RAG route separately requires
skill-read and collection-read authorization bound to the same non-empty
verified principal and non-empty tenant. One pinned skill (16 KiB default
instruction cap) is passed as untrusted context; tools, scripts, and mutations
are not dispatched.
The RAG request checks current policy state, but cannot recall in-flight
inference; static policy-file changes require reload/restart, and the existing
retrieval deadline is cooperative. Test execution and platform qualification
remain open; see the
[Agent Skills host gate](../agent_skills/ROADMAP.md#priority-action-packets)
and [server API contract](API.md).

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave A (Q3–Q4 2026):** HTTP timeout patterns, graceful-shutdown drain semantics, wire-protocol retry
- **Wave A Exit Criteria:** Deterministic chaos evidence (timeout/shutdown) + fail-closed verification + release-critical CI GREEN
- **Wave B (Q3–Q4 2026):** Cluster-wide distributed rate-limit state, GraphQL federation hardening
- **Tier 1 Criticality:** Runtime-critical path; thread-safety and fail-closed guarantees are mandatory

## In Progress
- [x] **P0: Aggregate required audit/provider readiness before HTTP readiness**
  (Target: v2.5.0; source-complete 2026-12-30, bounded).
  `HttpServer` now owns the required audit logger/startup composition, records
  audit readiness before transport publication, and rejects unavailable signer,
  logger backend or invalid required audit state. Shutdown withdraws HTTP
  readiness; retention requires the exact host audit identity. The focused
  server CTest `test_audit_startup_fail_closed_ServerFocusedTests` passed
  **1/1**, with no scoped security findings. Canonical references are
  [startup contract](../../include/server/audit_startup.h),
  [host composition](http_server.cpp),
  [audit handler](audit_api_handler.cpp), and
  [focused startup tests](../../tests/server/test_audit_startup_fail_closed.cpp).
  This is not a full startup-matrix or production qualification: an external
  independent rerun remained limited by an unrelated existing link failure.
  Production signer provisioning, all enabled-transport matrices,
  cross-platform startup qualification, long-duration validation and release
  certification remain open.

- [ ] **SVR-VECTOR-TYPED-FILTER-MIGRATION-01:** Require a completed scalar
  secondary-index rebuild before enabling vector metadata filtering on an
  upgraded database. HTTP acceptance coverage must prove JSON string, integer,
  double, and boolean filters remain type-separated; no old-key fallback is
  planned. (Target: 2026-Q4)

- [?] **SVR-SAGA-AUDIT-01: Make SAGA audit batch HTTP outcomes truthful** (Target: v2.5.0). The direct `HttpServer`-owned `SAGALogger`/`SAGAApiHandler` path and its compatibility/fallback route are removed. `HttpServer` now consumes only the versioned public `plugins::ISagaAuditProvider` contract from `include/plugins/saga_audit_provider.h`; absence or an unsupported contract fails closed with 503, provider exceptions/invalid outcomes return 502, and valid provider statuses/bodies are published without a 200 error wrapper. Existing `audit:read` and `admin` gates remain. The external SAGA plugin repository/implementation is not provisioned in this workspace, so production has no live provider, producer, persisted-format implementation, or flush verification to claim. External dependency: provision an approved plugin implementing distinct empty, unavailable, missing, bad-metadata, tamper, and persistence/flush outcomes; bind its repository/build/lifecycle owner; then run its real provider plus the registered live host CTest. The in-tree focused live test may use only a `tests/**` double to prove host admission/auth/status publication and is not plugin execution evidence. On 2026-12-31 the isolated Windows Debug target `module_server_test_saga_audit_http_focused` built with `THEMIS_PLUGIN_SCRAPER=OFF`, and `test_saga_audit_http_server_FocusedTests` passed **5/5** live HTTP boundary cases, including rejection of 1xx/204/304/status-body mismatches and deterministic provider-exception mapping to 502. Persisted-format and producer semantics remain coordinated with [UTL-SAGA-LOG-01](../utils/ROADMAP.md#short-term-3-6-months); contract details are in [API.md](API.md#saga-audit-batch-api).
- [ ] **SVR-HTTP-BODY-LIMITS-01: Align HTTP parser and application body limits**
  (Target: DOC-WEEKLY-2026-W49). The HTTP/1 session buffers the complete Beast
  request before route-level body/header checks; the parser's lower default
  limit can reject first without a mapped HTTP status. HTTP/2 and HTTP/3 append
  DATA to per-stream strings and copy the complete body at dispatch, with no
  early application cap or aggregate body budget established. The 10 MiB
  application body cap, `THEMIS_MAX_BODY_BYTES` override/zero behavior, 8192
  route header cap, HTTP/1 parser defaults, timeout differences and ineffective
  sample YAML claims are documented in [API](API.md), [architecture](ARCHITECTURE.md)
  and [operational limits](../../docs/api/OPERATIONAL_LIMITS_AND_TIMEOUTS.md).
  Own alignment in `src/server/http_server.cpp`,
  `src/server/http2_session.cpp`, `src/server/http3_session.cpp`,
  `include/server/http_server.h`, `include/server/http2_session.h` and
  `include/server/http3_session.h`; do not duplicate `SVR-RATE-LIMIT-01`.
  Implement limits during intake, a per-request and aggregate byte budget with
  backpressure, explicit per-protocol error/timeout/cancellation semantics, and
  remove unsupported effective-default claims. Add registered live tests for
  requests at and above cap on HTTP/1 (including chunked), HTTP/2 and HTTP/3
  DATA, updating `tests/network/test_http_server_network.cpp`,
  `tests/network/test_http2_protocol.cpp`, `tests/network/test_http3_protocol.cpp`
  and their test registration in `tests/CMakeLists.txt`. Run protocol tests
  only in builds where the feature is enabled and permitted by the edition;
  HTTP/2 and HTTP/3 default OFF, and HTTP/3 is forbidden in Minimal and
  Military editions (`cmake/features/NetworkFeatures.cmake`,
  `cmake/EditionMatrix.cmake`).
  Cover slow clients, multiplexed concurrent streams and malformed framing.
  Acceptance requires explicit expected 413/application-cap and
  parser/protocol-error outcomes (including connection versus stream behavior),
  HTTP/1 timeout handling, bounded allocation before dispatch under configured
  per-request plus aggregate caps, and executed end-to-end evidence. Existing
  arithmetic/stub tests do not satisfy these criteria.

- [ ] **SVR-RATE-LIMIT-01: Align HTTP rate-limit configuration, admission coverage and tests**
  (Target: v2.5.0). `HttpServer` constructs the legacy `RateLimiter` and
  `RateLimitingMiddleware`, but middleware-first selection makes the legacy
  fallback effectively dead. The active middleware reads only
  `THEMIS_RATE_LIMIT_PER_MINUTE` and `THEMIS_RATE_LIMIT_WHITELIST`; the sample
  `rate_limiting.*` YAML block is not loaded by `main_server.cpp`. Its
  fractional refill rates are truncated to integer tokens/second with a
  one-token/second minimum. Admission currently follows HTTP body reading and
  basic request checks, while WebSocket upgrades, HTTP/2 CDC's direct path and
  native MCP dispatch do not share the generic route hook; HTTP `/mcp` does.
  Source: [`http_server.cpp`](http_server.cpp),
  [`rate_limiting_middleware.cpp`](rate_limiting_middleware.cpp),
  [`rate_limiter_v2.h`](../../include/server/rate_limiter_v2.h), and
  [`main_server.cpp`](../main_server.cpp).
  Remove the dead legacy limiter/fallback without introducing a compatibility
  alias, make the supported operator configuration accurate, and preserve
  fractional refill semantics or explicitly define a correct integral-rate
  contract. Define intended admission coverage separately for HTTP/1, HTTP/2,
  HTTP/3, WebSocket and native MCP; do not describe it as ingress byte-rate
  protection. Register and execute `tests/test_rate_limiting_middleware.cpp`
  after auditing the bounded CMake test graph, with focused coverage for keys,
  whitelist semantics, refill precision, rejection headers, and each selected
  protocol boundary. No benchmark or test execution is implied by this source
  trace. Keep the existing cluster-wide state concern below as a separate task.

- [ ] **SVR-APIGATEWAY-REMOVE-01: Remove standalone APIGateway and DistributedGateway**.
  The source trace found no production construction under
  `src/`; active HTTP ingress is `HttpServer`, while gateway construction is
  confined to an example/tests and `DistributedGateway` delegates to a
  supplied gateway. Before deleting the public `include/server/api_gateway.h`
  surface, complete a bounded external embedder/API-impact check and record
  the evidence. If no contract or consumer is found, remove the standalone
  gateway and consolidate only necessary behavior into the existing
  `HttpServer` path; its backing is a single-process global string registry,
  not a distributed service. Do not retain a compatibility path or build a
  second implementation. Own the dependent example, test/CTest, stale resource
  limits guide, federation guide, compendium and curated wiki cleanup here.
  The prior Phase 2 standalone gateway quorum/split-brain test-expansion item
  is superseded by this removal; do not extend it as a parallel
  gateway-hardening implementation.
  If the bounded API-impact check finds a real contract/consumer, block
  deletion and open a docs issue with the evidence rather than guessing.
  This task does not change `HttpServer` route/auth/admission, listener,
  TLS/proxy responsibilities or the separate HTTP rate-limit/security tasks.

- [~] **SEC-13 / #7543: Complete authorization boundary evidence**
  (Target: v2.5.0). Explicit dispatcher/upgrade policy inventories, unregistered
  rejection, maintenance ownership, typed validator-outage decisions and
  mandatory focused-test/70%-line/60%-branch publication gates are wired.
  See [AUTHORIZATION_MATRIX.md](AUTHORIZATION_MATRIX.md). Native proto methods
  have a complete static inventory, not runtime transport qualification.
  Measured coverage and full enabled-transport CI evidence remain acceptance
  requirements; do not infer them from registration or workflow changes.

- [~] **P0: Make index DDL providers consistent across transports**
  (Target: v2.5.0). The bounded HTTP create/drop slice is implemented:
  request validation and `IndexApiHandler` now share the canonical `table` plus
  `column`/`columns` shape, reject `field`, undeclared properties and
  incompatible type options, and dispatch regular/hash/range/sparse/geo/TTL/
  full-text/partial/composite create and drop to the matching
  `SecondaryIndexManager` operation. Unknown types fail before mutation.
  Manager `InProgress`, `Unsupported` and `Failure` outcomes map to HTTP 409,
  501 and 503 instead of request-error HTTP 400. Focused live-ingress tests
  are registered for all supported type lifecycles, validation failures and
  storage/manager errors; no execution result is claimed in this worktree.
  `POST /index/rebuild` now always uses the
  atomic online manager path and returns explicit `success`, `in_progress`,
  `unsupported`, or `failure` outcomes; no offline success-shaped fallback is
  available. Registered HTTP test source covers all four outcomes, but no
  retained execution result was available for this worktree. The handler still
  has no request-context cancellation. The remaining cross-transport work is
  still open. MCP's local index handlers also use
  `SecondaryIndexManager`, but `HttpServer` unregisters `create_index` and
  `drop_index` before network exposure. RPC create/drop only write/delete
  `_idx_meta:` descriptors, and `get_index_operations` lists those descriptors;
  they do not create or remove a queryable secondary index. Define whether RPC
  is a metadata-only catalog API or must call the canonical index provider, and
  make that distinction explicit in its response and docs. Treat differing
  test request shapes and handler registration as source evidence, not proof
  that any transport contract passes.
  Acceptance: retain HTTP validation and create/drop/rebuild outcomes,
  standalone MCP handler behavior and network MCP publication, and RPC
  create/list/drop against real RocksDB. Verify query-visible index contents,
  metadata across HTTP AQL and local MCP AQL, typed errors, unsupported types,
  closed storage, scan/write/commit failures, rebuild interruption and reopen
  for each supported index type. RPC `query` with a collection, `search` and
  `paginated_query` in `ThemisRPCService` scan storage directly rather than
  consume `SecondaryIndexManager`; AQL-only `query` returns success-shaped
  empty results with a note. No production host registration/call site was
  found for this helper, so this behavior is not evidence of a live network
  query consumer. The separate gRPC service is registered, but its default
  host construction supplies no `IQueryEngine`, so AQL returns `UNIMPLEMENTED`.
  Decide whether JSON-RPC/gRPC AQL is supported and wire or truthfully reject
  it. Verify that no transport response implies execution when no query ran;
  direct helper/service tests are not cross-route E2E proof.
  Assert that network MCP does not advertise removed tools and that metadata-
  only RPC behavior cannot be mistaken for an installed index. Coordinate the
  facade-specific `ISecondaryIndex` semantics with
  [`src/index/ROADMAP.md`](../index/ROADMAP.md). No failed or unsupported
  operation may be reported as a successful complete index.

- [ ] **P0: Propagate one verified principal and tenant through every HTTP handler**
  (Target: v2.5.0). Route dispatch currently authenticates or applies scope
  policy at separate locations, while handlers reparse auth headers or use
  caller-selected tenant/user identity. Build one immutable request context
  from the successful trusted ingress decision and pass it to entity/query/AQL/
  and full-text search, GraphQL, transaction, vector, temporal, timeseries,
  CDC, graph, RAG and admin paths. In particular, GraphQL `POST` currently
  gates on `data:read` while
  the schema declares `Mutation.aqlMutation` as DML; its resolver currently
  aliases the query-only AQL runner and does not dispatch transaction-block
  writes. Correct this schema/runtime mismatch, and do not let route scope alone
  authorize any actual GraphQL write path. Coordinate operation-aware
  authorization and execution limits with the [API Wave 2 tasks](../api/ROADMAP.md).
  `QueryPost` and `QueryAqlPost` are statically scoped to `data:read`; the
  current handler separately checks the structured table and each parsed AQL
  `FOR` collection through `requireTenantAndCollectionAccess()`. Preserve those
  resource checks when replacing handler-level token reparsing with the shared
  verified request context; route scope alone is insufficient. This handler
  uses the query-only AQL parser; DML is not dispatched by this endpoint.
  GraphQL's `aqlMutation` is separately named and declared as DML in the schema,
  but currently uses the query-only resolver too.
  Header/body values may affect operation parameters only; they must not replace
  verified identity, tenant, provider or scopes. The immutable operation
  context must include the tenant derived from the successful
  `AuthMiddleware` decision and be consumed directly by QueryEngine, index
  APIs and RLS without re-authentication or caller-supplied identity.
  `POST /search/fulltext` is statically scoped to `data:read`; its handler
  now validates the selected table and requires a provider-verified
  `data:read` principal, the configured sole tenant and an exact
  `PolicyEngine` `collection:<table>`/`read` grant before index metadata,
  posting scans or entity access. Authentication-disabled operation requires
  explicit trusted single-tenant mode; missing context/provider and tenant or
  collection mismatches fail closed with no index/storage access and no
  caller-selected identity fallback. Direct and real-HTTP focused coverage is
  registered for allowed and denied tenants, missing auth/provider, exact
  policy denial, disabled-auth policy and returned keys. Keep the broader
  immutable shared request-context propagation and host wiring in progress;
  this handler-local slice does not complete the other listed transports.
  `IndexCreatePost` is statically scoped to `index:write`, but the body selects
  the target table and `IndexApiHandler` receives no verified resource/tenant
  context. Authorize that table before any build scan or metadata/data write;
  route-scope authorization alone is not sufficient.
  The HTTP TLS listener's mTLS mode currently verifies the transport peer and
  logs its certificate subject only; there is no production call to
  `AuthMiddleware::enableMTLS()` and no peer-certificate forwarding into
  request authorization. The separately callable middleware API is dormant:
  if enabled manually, it currently returns a certificate principal with an
  empty tenant, does not enforce the requested scope, and has no populated
  certificate-role mapping. Certificate-based application identity remains
  the existing root [Issue #2370 item](../../ROADMAP.md), not a completed
  consequence of listener mTLS.
  Acceptance: cross-principal/tenant resource reads and writes, including
  full-text table selection and returned matching keys, revoked
  credentials, tenant mismatch, missing context, auth-disabled behavior and
  admin bypass are tested through real HTTP dispatch. Denied or invalid
  requests perform no RocksDB read/scan/write and do not alter CDC, rate-limit,
  quota or in-flight counters. Collection/table/series/vector/CDC partition
  authorization is part of the selected handler contract; route scope alone is
  not sufficient for a resource denial. The #2370 certificate-auth path must
  bind the application identity to the verified listener peer certificate
  (not accept an unbound bearer fallback), map certificate principal to tenant
  and roles/scopes, and deny unmapped or unauthorized scopes by default.
  Validate it with end-to-end listener → `AuthMiddleware` → `PolicyEngine`
  tests, including identity/tenant/role/scope mapping and denial cases. The
  existing middleware test named `mTLSCertificateValidation` uses a
  certificate-looking static token; direct authenticator tests do not provide
  this end-to-end evidence.

- [x] **SVR-TS-01: Propagate HTTP deadline/cancellation and strict status through TimeSeriesApiHandler → TSStore**
  (Target: v2.5.0 — completed 2026-12-22). Carry request deadline and cooperative cancellation into
  TSStore work metering/query execution; select strict versus tolerant
  decoding explicitly and preserve storage, corruption, resource-exhaustion
  and timeout outcomes in the HTTP response rather than returning successful
  partial results. `HttpServer` now supplies its live request timeout and
  connection cancellation probe, HTTP query/aggregate use strict TSStore
  variants, and unsupported optimizer probing fails explicitly when a request
  context is supplied. Focused handler coverage was added for cancellation,
  deadlines, and malformed raw/chunk records.
  `test_timeseries_request_context_server_FocusedTests` and
  `test_continuous_agg_materialization_TimeseriesFocusedTests` passed.
  Cancellation remains cooperative at synchronous RocksDB and decode
  boundaries. Coordinate lower-level semantics with
  [timeseries](../timeseries/ROADMAP.md).

- [x] **P0: Move tenant quota admission behind verified principal resolution**
  (Target: v2.5.0 — completed 2026-12-22). Generic HTTP ingress now completes
  registered route-scope authorization before rate-limit and tenant admission.
  Authenticated quota selection uses only the identity returned by that
  decision; `X-Tenant-ID` is an exact optional assertion rather than a tenant
  selector. Malformed or foreign values fail closed. Explicit trusted
  authentication-disabled mode preserves the former header/domain/path/default
  tenant routing. Real route-ingress coverage exercises headerless, malformed,
  foreign and unbound tenant cases, invalid/expired credentials, 2xx/429/503
  admission outcomes, and connection/query exhaustion without denied
  principal requests retaining rate-limit or tenant counters. See the
  `test_route_authorization_ingress_server_FocusedTests` target and
  [API contract](API.md#tenant-quota-admission).

- [~] **SVR-PG-01: Complete the PostgreSQL wire path from listener to storage**
  (Target: v2.5.0). On 2026-12-19, `main_server.cpp` gained a
  production-owned `PostgresWireListener` behind `protocols.postgres_wire` and
  `THEMIS_POSTGRES_WIRE_*` activation. It fails startup for malformed binds and
  for runtime enablement without `THEMIS_ENABLE_POSTGRES_WIRE`; accepted
  sessions retain the same host-owned `RelationalSqlExecutor` used by the
  production composition, and no protocol-only constructor remains. Shutdown closes
  intake, closes sessions, and joins workers before provider teardown. The
  frontend parser now retains fragmented bytes, drains coalesced messages,
  supports SSLRequest fallback, bounds startup/regular frames, validates
  Simple/Parse/Bind/Execute/Describe/Close/Sync/Copy framing, and rejects
  malformed or oversized input without reporting success; extended errors
  suppress responses until `Sync`, and unsupported binary formats are rejected.
  Runtime trust authentication requires a separate explicit opt-in. The focused
  `test_postgres_wire_listener_network_FocusedTests` exercises enable/disable
  resolution, bind failure, fragmented startup/query, coalesced startup,
  simple and extended frames, protocol rejection, restart, and stop cleanup.
  On 2026-12-20 the focused CTest passed 15/15 GTests and the full
  `themis_server` build with HTTP+PostgreSQL accepted a real StartupMessage on
  an isolated configured port and returned `ReadyForQuery`; the BenchBase
  `framed_protocol` and `postgres_listener` capabilities are therefore
  verified. The next bounded provider-backed slice now persists relational
  schemas, primary/unique/foreign-key/index metadata and rows in RocksDB and
  uses `SecondaryIndexManager` for entity and index publication. Simple Query
  and extended Parse/Bind/Describe/Execute share one `RelationalSqlExecutor`; prepared
  INSERT/UPDATE/DELETE return real row counts and typed text/integer/bigint/
  numeric/bool/date/timestamp parameters are parsed in the canonical
  `SQLParser` AST rather
  than substituted as SQL literals. SELECT supports schema-backed row
  descriptions, equality/range predicates, inner joins, DISTINCT, ordering,
  COUNT and numeric aggregates, `LIMIT`/`OFFSET`, complete DataRows and explicit
  bounded errors. Extended Execute does not duplicate the Describe
  RowDescription. Zero/omitted OIDs are inferred from column/operator context
  before conversion and returned by Describe(S); invalid inferred values fail
  before BindComplete. CREATE TABLE metadata is published after constraint
  indexes succeed and CREATE INDEX metadata after physical creation; same-DDL
  retry is the recovery behavior, not a crash-atomic DDL claim. The focused
  socket CTest exercises persisted DDL, extended DML,
  readback after reconnect/restart, joins/aggregates and unsupported SQL; the
  BenchBase `ddl_create_table`, `prepared_dml` and `relational_select` gates
  are therefore incrementally verified. Checked BIGINT arithmetic, temporal
  conversion and multi-row final-state FK checks have direct-provider evidence
  and are not claimed as extended-protocol tests. The PostgreSQL compatibility
  session now binds BEGIN/START TRANSACTION to a manager-owned SERIALIZABLE
  context shared by all statements in that session. DML INSERT/UPDATE/DELETE
  and SELECT use that same provider transaction; own writes are visible while
  another session remains on committed state until COMMIT. DDL inside BEGIN is
  rejected; transactional DDL is not simulated. COMMIT requires a confirmed
  manager outcome, ROLLBACK discards staged row/index state, and any statement
  error returns ReadyForQuery `E` and ignores subsequent statements until
  rollback. Disconnect and listener shutdown attempt deterministic rollback
  before session release. Transaction ID/failed-state transitions are
  mutex-protected for multi-worker cleanup races. The relational scans use
  conservative table-prefix predicate tracking, but canonical SSI is
  incomplete. The adapter now fails closed by rejecting an overlapping
  explicit SERIALIZABLE BEGIN and another session's autocommit
  INSERT/UPDATE/DELETE while the active transaction holds the gate, including
  the delayed write-skew interleaving. The autocommit failure is retryable
  SQLSTATE `40001`, occurs before mutation, and release on rollback/commit
  permits a successful retry.
  Database reopen verifies committed rows survive and rollback/disconnect rows
  are absent; direct secondary-index lookups verify non-unique, unique and
  composite index commit/rollback/update/delete state. The focused socket CTest
  has 31 bounded-mechanics/protocol GTests, but `transaction_semantics` remains false
  because full SERIALIZABLE behavior is not verified. Synthetic
  framing/Describe/transaction tests are still not real JDBC evidence.
  Binary PostgreSQL Bind and result formats are now implemented for bool,
  int2/int4/int8, float4/float8, numeric, text/varchar, date and timestamp;
  the focused socket CTest covers every admitted OID plus NULL. The repository
  also passed a real Java/PostgreSQL-JDBC 42.7.8 process harness with
  external JAR pinning, prepared DDL/DML/SELECT and all admitted types. The
  `jdbc_interoperability` capability is bounded smoke evidence, not full
  BenchBase or transaction semantics.
  Remaining acceptance is verification of authentication/principal context;
  reject unauthenticated startup rather than trusting a supplied username.
  Route Simple Query and extended Parse/Bind/Execute through the same validated
  auth, query and transaction services.
  Preserve this provider-backed bridge rather than adding transport-local state
  or a second transaction engine. Extend the canonical parser/provider only for
  workload evidence-backed SQL shapes; do not restore transport-local SQL
  translation or `SELECT 0` fallbacks.
  Bound message, parameter, COPY and result
  memory; honor portal `maxRows`, and propagate deadline/cancellation and
  backend errors without converting failures into empty success results.
  Acceptance: enabled-feature socket integration tests exercise startup and
  auth rejection, simple and extended reads/writes, parameter edge cases,
  transaction commit/rollback visibility, SQL/backend errors, `maxRows`,
  COPY bounds, cancellation, disconnect and shutdown; verify persisted results
  through the storage/query API after reconnect. Also test SQL translation
  parity and fragmented/coalesced protocol messages at the socket boundary.
  BenchBase acceptance additionally requires provider-backed DDL, prepared
  DML, relation-complete SELECTs and serializable rollback/restart behavior for
  the pinned TPC-C, YCSB and SmallBank profiles in
  `benchmarks/benchbase/`. Existing string-shape tests alone do not satisfy this
  gate.

- [x] **P0: Retire ImportApiHandler (SVR-IMP-01)**
  (Target: v2.5.0 — completed 2026-12-22). Semantic reference tracing found no
  construction or production owner/consumer in `src/`; the handler was not
  route-registered by `HttpServer` and had no selected destination sink,
  authorization context, shutdown owner, or external/public consumer. Its
  public header, implementation, `/api/v1/import/*` routes, `/import/wizard`
  route, wizard builder, build registrations, obsolete API specification and
  synthetic route tests were removed. `/content/import` remains independently
  owned by `ContentApiHandler`; it is not a compatibility alias. Any future
  relational/object import HTTP API must introduce an owned sink and shutdown
  contract through a new design rather than restoring this surface.

### RocksDB startup configuration

- [x] **P0: Wire storage durability settings through server bootstrap (SVR-DB-01)**
  (Target: v2.5.0 — completed 2026-12-15). `main_server.cpp` resolves
  `storage.force_sync_on_write` and `storage.wal_bytes_per_sync` through
  `resolveRocksDBStartupConfig()` before opening RocksDB. The WAL threshold is
  bytes and accepts YAML/JSON non-negative signed or unsigned integers;
  `THEMIS_ROCKSDB_SYNC` overrides `force_sync_on_write` with the supported
  boolean spellings. Malformed storage sections and durability values fail
  startup instead of silently retaining defaults, while omitted values preserve
  `force_sync_on_write=false` and `wal_bytes_per_sync=0`. The resolver logs the
  source of each effective durability value. Focused tests pass for defaults,
  positive YAML-style values, environment precedence, invalid types/values and
  the exact options returned by `RocksDBWrapper::getConfig()`. This closes the
  bootstrap configuration gap only; storage crash durability, recovery and
  commit guarantees remain governed by the
  [storage roadmap](../storage/ROADMAP.md).

### Process worker and storage shutdown

- [~] **P1: Quiesce process-owned database workers before storage teardown (SVR-LIFE-01)**
  (Target: v2.5.0). `themis_server` starts retention and optional
  `ShardRepairEngine` workers outside `HttpServer`'s active-request/RAG-lease
  accounting. `main_server.cpp` now stops HTTP intake first using the
  server's host-owned-storage mode, so `HttpServer::stop()` cannot close RocksDB
  early. It then signals retention, stops and joins the repair engine, and joins
  retention before transaction manager/index destruction or the explicit
  RocksDB close. A retention
  condition-variable wait uses the configured monotonic deadline and is
  interrupted promptly by shutdown without running an extra retention check.
  `ShardRepairEngine::stop()` wakes scan/repair waits and performs direct joins;
  timed-out workers are no longer detached. The direct join remains
  intentionally unbounded when an active callback cannot complete, preserving
  owner safety while leaving bounded shutdown and truthful timeout/failure
  reporting open. `HttpServer::stop()` also defers storage
  shutdown when manager sessions are active. The host releases the HTTP server
  and manager before its explicit `db->close()`, with indexes still alive for
  manager cleanup. Deferred server shutdown is not automatically retried after
  sessions finish, and external or direct transaction handles can outlive
  manager destruction; unconfirmed cleanup and bounded close remain open.
  The added isolated live-HTTP
  `ServerStopDefersOwnedStorageCloseUntilActiveTransactionCleanup` test covers
  the narrower server/owner sequence with a normal rollback. It passed in the
  isolated Windows Debug build on 2026-12-06; it does not exercise the process
  shutdown order or failed cleanup. The same build passed
  `HostLikeShutdownRollsBackActiveManagerSessionBeforeStorageReopen`, which
  releases the external handle before manager destruction and checks one ABORT
  record and absent data after reopen. This fixture is not a process-level
  shutdown or worker-quiescence test. The opt-in isolated Windows process
  runner `benchmarks/core_http_restart.py --active-transaction-at-first-stop`
  passed with a mutation staged through `/transaction/begin`; the entity was
  absent before shutdown and after graceful restart, while separately committed
  entities remained readable. It is not a registered regression test and does
  not check recovery records, failed cleanup, or other workers. The process
  does not enable the transaction crash-recovery manager, so its recovery-record
  publication is not exercised.
  Focused tests `ProcessWorkerStopTest.StopRequestInterruptsLongDeadlineWait`
  and `ShardRepairEngineShutdownTest.StopWaitsForActiveDatabaseCallback` were
  added with test-side synchronization. Initial Windows CTest discovery
  exposed that this test target linked GMock despite using no GMock; the
  separate GoogleTest DLL registries left the executable with zero registered
  cases. The target now links GoogleTest directly. The refreshed
  `RSRepairParallelisationFocusedTests` CTest passed with 73 registered tests,
  including the callback-join and periodic-scan-wakeup cases; a direct filter
  run passed all 3 worker-shutdown tests. These verify in-process stop behavior,
  not process-level dependency destruction. The refreshed
  `test_api_integration_server_FocusedTests` CTest passed in 21.28 seconds; a
  direct rerun of its configured filter executed 8/8 selected GoogleTests,
  including the active-session HTTP/server-owner ordering cases. It proves
  those transaction/HTTP teardown cases, not retention or process-level
  shard-repair worker stop behavior. The opt-in harness now
  supports `--enable-retention-worker`: it creates a private one-hour
  configuration and empty `policies: []` file, requires the actual
  `Retention worker started (interval: 1h)` marker for each generation, and
  retains the existing normal-exit/handler/completion deadline proof. Its
  23 focused Python tests validate the option/config/CLI contract and existing
  stop proof. A combined retention-and-transaction process E2E on 2026-12-06
  used the freshly rebuilt binary from `F:\ThemisDB-ga-tx-build`, adding both
  `--enable-retention-worker` and `--active-transaction-at-first-stop`. Both
  generations logged the actual worker-start marker; both stops produced
  handler/completion evidence plus exit 0. The staged entity remained absent
  after restart, active count moved from 1 to 0, committed-entity readback and
  private cleanup passed. This establishes the combined idle retention worker
  plus active HTTP-transaction path, not an active retention callback or an
  in-flight repair callback. Progress (2026-12-28): the exact server lifecycle
  focused CTest passed 1/1, and the production CMake four-profile matrix
  passed. This is now retained lifecycle evidence for the bounded host
  composition and test slice, not deployment or long-duration qualification.
  Remaining acceptance work is
  an active retention callback, a process shutdown during an in-flight parallel
  repair scan, concurrent HTTP requests, truthful failure/timeout reporting,
  24/72-hour soak, sanitizer/power-loss, cross-process/deployment evidence and
  a demonstrably bounded close policy. Keep
  `main_server.cpp` as the composition root; do not introduce
  a generic registry or wrapper layer. Coordinate repair-worker semantics with
  [SH-REPAIR-01](../sharding/ROADMAP.md#repair-worker-lifetime-and-inventory).
  P5-S02 remains evidence for HTTP-level draining only; it does not close this
  process-level gate.
- [ ] **P1: Unwind server resources on partial startup failure**
(Target: v2.5.0). After RocksDB/provider acquisition, later startup phases
can fail after repair, retention, HSM, gRPC or handler resources have been
started or acquired. The outer `main` failure path returns an error but does
not explicitly run the complete stop/join/finalize sequence for every
acquired resource. Keep this distinct from `SVR-LIFE-01`, which covers
normal process shutdown. Acceptance: inject failures after each startup
phase and assert that every acquired worker/provider/service is stopped,
joined, finalized and released in reverse dependency order before `main`
returns; no callback may access RocksDB, HSM or handlers after teardown,
and storage closes exactly once.

### Host readiness and transport startup

- [~] **P0: Make host readiness aggregate transport and startup outcomes (SVR-HOST-READY-01)**
  (Target: v2.5.0). `HttpServer::start()` logs a process-ready message after
  listener startup even when its optional Health/Error service or enabled
  HTTP/3 startup failed non-fatally. `main_server.cpp` also starts HTTP and
  optional gRPC separately, constructs retention/repair/module/concerns
  components, and prints a process-wide ready banner regardless of which
  optional or degraded startup domains returned errors. The initial gRPC gate
  is now fail-closed: when WAL or ThemisDB service stubs are present, listener
  resolution, secure credential setup, bind selection and `BuildAndStart()`
  failures return a nonzero process result before the ready banners.
  Intentionally absent service stubs remain a successful skip. The SIGHUP
  reload path continues to check the result and leaves gRPC stopped after a
  failed restart. Repair and ConcernsContext failures are logged while startup
  continues. `--allow-degraded-build` changes compile-feature/profile policy
  only. `THEMIS_WAL_GRPC_ALLOW_INSECURE=true` selects development-only plaintext
  only when gRPC TLS is disabled; it does not provide a fallback when
  `THEMIS_WAL_GRPC_ENABLE_MTLS=true` but credential configuration fails.
  Malformed gRPC boolean settings fail before credentials are selected.
  Define a host-owned startup/readiness state with explicit required,
  optional/degraded and unavailable classifications. Required failures must
  block ready state and return a truthful startup failure; explicitly
  permitted degraded modes must list omitted capabilities and keep
  `--allow-degraded-build`/edition/build-profile policy fail-closed. Readiness
  must not be inferred from HTTP listener success alone or from endpoint
  registration; aggregate actual listener/service/worker/provider startup
  outcomes and expose a stable operator-visible status. Acceptance:
  deterministic tests for HTTP-only, gRPC-only, both transports, intentionally
  absent gRPC services, gRPC TLS failure, bind/listen failure, HTTP/3 and
  Health/Error service startup failure, repair initialization failure,
  ConcernsContext construction failure, HSM startup failure and explicit
  degraded builds. Assert startup exit, readiness/health status, advertised
  capability inventory and no “all transports ready” claim when a required
  transport is unavailable. Coordinate normal and partial teardown with
  `SVR-LIFE-01`, `P1: Unwind server resources on partial startup failure`,
  and the HTTP/gRPC health and transport contracts.
  The process now owns a `HostReadiness` inventory and blocks final startup on
  pending or failed enabled HTTP, HTTP/3, Health/Error, gRPC, retention,
  repair, module and concerns outcomes. Disabled components remain explicit
  inventory entries. `/health/ready` includes this aggregate and cannot infer
  readiness from a missing host report. Focused tests cover combined, pending,
  failed and disabled outcomes; live fault injection and teardown evidence
  remain required before completion.

- [ ] **P0: Align PITR HTTP preview, selection and restore outcomes**
  (Target: v2.5.0). When CDC dependencies initialize, HTTP dispatches to
  `PITRApiHandler` when storage, changefeed and snapshot-manager dependencies
  are present. The route policy declares restore, preview and progress as
  `admin`; this is not table-level authorization, and effective enforcement
  depends on server authentication/policy configuration. Restore reads options
  from `body.options`, but preview parses options from the top-level body; the
  same nested table selection can thus preview a different scope. The option
  parser silently ignores a non-array `tables` value and skips invalid table
  names; an empty selection (including all-invalid input) means all tables to
  the manager. `previewRestore()` counts and estimates the full event range
  before table filtering and ignores the replay cap; replay applies a
  nonempty-table filter only to keys containing `:`, so nonconforming keys can
  be restored but omitted from preview's affected set. An explicit replay cap
  bypasses the completeness check and can report success after only a partial
  restore. The route classifier also accepts `/api/v1/pitr/preview` and
  `/api/v1/pitr/progress`, while endpoint discovery advertises only the
  `/api/v1/restore/...` paths.
  The manager's restore/backup safety limitations are tracked in
  [storage](../storage/ROADMAP.md); snapshot-tag semantics are tracked in
  [transaction](../transaction/ROADMAP.md). Restrict destructive restore
  exposure until a verified domain and authorization contract exists; do not
  infer missing upstream controls from the handler alone.
  Define one validated request shape and fail closed on invalid or ambiguous
  selections; ensure preview and execution agree on target, scope, limits,
  feasibility and failures, and make any intentionally partial capped restore
  explicit rather than success-shaped. Reconcile accepted aliases with endpoint
  discovery. `tests/test_pitr_manager.cpp` covers manager-only filter, capped
  replay and incomplete-feed cases, but no `PITRApiHandler` or real HTTP
  dispatch test was found; the trace-only PITR cases in
  `tests/test_otel_api_tracing.cpp` do not invoke the handler. Root-level
  manager tests are skipped in modular builds, and the dedicated comprehensive
  CTest path currently does not exist. Test actual configured HTTP ingress with
  nested and top-level options, invalid/wrong-type/mixed/empty selections,
  nonstandard keys, incomplete feed, capped replay, route discovery, authorized
  and denied access, and injected write failures; assert preview/execution
  scope agreement, primary/index state and the returned outcome. The inspected
  PITR gRPC bridge returns a null service instance; do not claim a live gRPC
  endpoint from its source alone.
- [ ] **P0: Align HTTP diff and merge outcomes with domain guarantees**
  (Target: v2.5.0). With CDC dependencies present, `HttpServer` constructs
  diff, merge and branch components and dispatches their HTTP handlers, but
  `BranchManager` can exist without an injected `MergeEngine`. Its no-engine
  fallback reports success without conflict detection; the default
  fast-forward path uses branch creation sequences and records a status marker
  without mutating primary records, indexes or the target branch record.
  `MergeEngine` also only appends individual changefeed events, so it does not
  publish a primary/index merge atomically and an append failure can leave a
  prefix published. `MergeApiHandler` returns HTTP 200 even when the serialized
  merge or preview result has `success: false`; `/api/v1/branches/merge`
  instead maps failure to 409. Preview uses default options and does not
  reflect the commit request's selected strategy. The diff handler requires
  `from` and `to` even when tag bounds are supplied. Route policy currently
  grants `data:read` to diff/preview and `data:write` to merge/branch merge;
  this does not prove table/resource-level authorization. These are source
  findings, not evidence of deployment, exploitable access-control bypass, or
  successful E2E behavior.

  `src/server/API.md` does not document these versioned route contracts.
  Coordinate with [transaction](../transaction/ROADMAP.md) on branch state,
  atomic publication and failure outcomes, and [analytics](../analytics/ROADMAP.md)
  on complete diff semantics. Define a single explicit preview/commit contract,
  HTTP status mapping, authorization scope and invalid/incomplete-history
  behavior before describing these routes as durable merge APIs. Add focused
  handler and live-ingress tests for missing/invalid bounds, tag and sequence
  forms, conflicts, false domain outcomes, engine-unavailable fallback,
  permission denial, limits, partial append failure and restart. Assert
  preview/commit agreement and persisted primary records, indexes, branch
  metadata and CDC; do not treat a successful HTTP status or `success` field
  alone as proof. Publish the route contract in `API.md` after the behavior is
  validated.
- [~] **P0: Report actual HTTP transaction terminal outcomes**
  (Target: v2.5.0). The initial audit found that
  `TransactionApiHandler::handleRollback` ignored the manager result. The
  current handler maps typed rollback outcomes to 200/404/409/500 and requires
  confirmed RocksDB cleanup for `rolled_back`. Coordinate the transport
  mapping with the [transaction finalization task](../transaction/ROADMAP.md).
  `handleCommit` now preserves the existing `status: failed` and `error`
  fields while exposing `finalization_outcome` and `cleanup_status`. It returns
  404 for `NotAttempted`, 409 for `LostDecision`, and 500 for other failed
  finalizations; HTTP 200 is limited to confirmed `Committed`. Pending or
  ambiguous recovery-record publication is explicitly distinguished from
  unconfirmed RocksDB cleanup. Live HTTP tests cover record-pending commit and
  same-intent retry, unknown ID, repeated commit, and a real RocksDB WAL-append
  failure. Remaining acceptance: exercise every outcome through direct handler
  and live ingress, including ambiguous record publication and confirmed
  commit-failure rollback, while asserting stored data and final manager state,
  not only status codes. The current rollback
  source maps unknown IDs to 404, already-completed/competing decisions to
  409, and unconfirmed RocksDB cleanup to 500; aggregate operation and
  caught-exception failures use manager finalization. Explicit rollback and
  confirmed aggregate rollback responses now expose `rollback_outcome`;
  aggregate non-confirmed outcomes preserve `not_found`, `already_completed`,
  `competing_decision`, and `cleanup_failed_or_unknown` instead of collapsing
  to a generic conflict. Preserve the distinction between an unknown commit
  outcome and a confirmed rollback: later storage cleanup alone must not turn
  the former into `rolled_back`. Focused tests cover direct rollback mapping
  and aggregate operation failure. The current
  `BeginRejectsInvalidInitialOperationsWithoutOpeningSession` test rejects
  malformed initial input before creating a manager session; it does not cover
  failure while applying a validated initial operation or an uncertain cleanup
  outcome from `/transaction/begin`. Add deterministic real-RocksDB failure
  cases through that route and assert no partial writes, manager terminal
  counters, and truthful `status`/`rollback_outcome`. The isolated live
  `IsolatedTransactionApiIntegrationTest.TransactionBeginRollback_RoundTrip`
  sends begin and rollback requests through the actual TCP/HTTP server, stages
  a mutation in the matching manager session, and verifies unknown-ID 404,
  confirmed rollback 200 with absent persisted data and one abort count, and
  repeated rollback 409 without a duplicate count; the source is also extended
  to assert `rollback_outcome` and recovery-record exactly-once behavior.
  The registered integration target selects isolated live HTTP transaction
  cases plus one authenticated HTTP smoke case via
  `--gtest_filter=IsolatedTransactionApiIntegrationTest.*:AuthenticatedApiIntegrationTest.ModelArtifactTrainingRunListingUsesAuthenticatedHttpIngress`.
  It passed on 2026-12-05 in 8.64 seconds and proves live TCP/HTTP begin/rollback
  and aggregate rollback mapping for these cases. An earlier direct run of the
  unfiltered 63-test executable completed with 57 passes and six failures outside
  transaction rollback. It does not prove the unrelated query/index/graph cases.
  Updated verification on 2026-12-06: `test_api_integration_server_FocusedTests`
  passed four selected tests in 9.43 seconds, including the WAL-append fault
  case. That case confirms the HTTP response remains
  `rollback_unknown`/`cleanup_failed_or_unknown`, the session remains active,
  and no abort counter or recovery record is published. It does not exercise
  confirmed cleanup after an indeterminate commit
  (`commit_outcome_unknown`) or deterministic failure of RocksDB `Rollback()`.
  The isolated Windows Debug build subsequently passed the same registered
  target with six selected tests in 20.02 seconds, including active transaction
  server-stop and host-like manager-destruction cases.
  A separate opt-in real-process run checked unknown-ID 404, rollback 200,
  repeat 409 and one abort counter increment; one concurrently submitted
  commit/rollback pair produced one rollback winner and one abort publication.
  Both transactions were empty and the run does not force overlapping decisions.
  This does not complete P0
  or test every outcome at live ingress:
  confirmed cleanup after an indeterminate commit, deterministic storage
  rollback-failure evidence, ambiguous record publication, and complete
  commit-outcome coverage remain open. See
  the transaction task for the unregistered
  `begin()` path and recovery uncertainty.
  When `CrashRecoveryManager` is explicitly enabled, confirmed RocksDB rollback
  with a pre-output ABORT-record open failure maps to HTTP 500 with
  `status: recovery_record_pending` and
  `rollback_outcome: recovery_record_pending`; an ambiguous record publication
  maps to HTTP 500 with both values `recovery_record_unknown`. These are
  non-success responses: storage rollback is confirmed, but ABORT publication
  is not. The transaction focused suite verifies the direct manager
  pre-output retry path.
  `RollbackRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress` passed through
  the registered server CTest and as a direct GTest filter. It verifies live
  TCP/HTTP 500 `recovery_record_pending`, then HTTP 200 after restoring the log
  and retrying the same decision, with no persisted entity and exactly one
  ABORT record/counter. This is in-process ingress evidence, not process
  crash/restart evidence. Default production server composition does not enable
  the helper, so these mapped outcomes are not exercised by its default
  configuration. Ambiguous write/flush/close/sync behavior also lacks
  deterministic fault-injection coverage. The aggregate `/transaction`
  operation-error path now maps pending/unknown ABORT publication to HTTP 500
  with the explicit rollback outcome; aggregate commit errors expose
  `finalization_outcome` and report `cleanup_status:
  storage_finalization_confirmed` when storage finalized but helper publication
  did not. This mapping is source/build verified but has no dedicated
  fault-injected aggregate HTTP case.
  `CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress` verifies the
  explicit `/transaction/commit` result at live TCP/HTTP: HTTP 500 with
  `finalization_outcome: recovery_record_pending` and
  `cleanup_status: storage_finalization_confirmed` after the RocksDB mutation
  persisted, then HTTP 200 after restoring the helper log and retrying the
  same decision. It checks pending manager/counter/record state and exactly one
  COMMIT record/counter after retry. The updated indeterminate-commit test also
  asserts `cleanup_failed_or_unknown` / `failed_or_unknown`; unknown ID and
  repeated commit responses are checked as 404 and 409. The registered server
  CTest passed (1/1, 38.40 seconds) after these changes. The test explicitly
  enables the helper and is in-process evidence, not production-default or
  process-restart recovery evidence.
  Updated verification on 2026-12-08: `TransactionFinalizationFocusedTests`
  passed 1/1 in 5.48 seconds and includes direct HTTP-handler rollback cases,
  real-RocksDB persisted-data checks, unknown and completed IDs, competing
  terminal decisions, cleanup faults, recovery-record retry and exactly once
  manager/counter/record publication. This verifies the local HTTP contract
  but not a production-process restart or all aggregate/storage failure paths.
  Additional verification on 2026-12-08: the filtered
  `test_api_integration_server_FocusedTests` CTest passed 1/1 in 20.51 seconds;
  its direct GTest run passed 10/10 cases in 18.29 seconds, including live
  HTTP rollback-record retry and aggregate rollback results. The first CTest
  attempt failed transiently before the direct run and successful CTest retry.
  The executable predated this run (timestamp 2026-12-07); CMake regeneration
  returned `-1`, so this is execution evidence, not a fresh server-target build.
- [ ] **P1: Verify cache-admin authorization at actual HTTP ingress**
  (Target: v2.5.0). Reclassified from P0 because source verifies the
  auth-enabled host's pre-dispatch policy gate; no HTTP bypass is established.
  `HttpServer` constructs `CacheAdminApiHandler` before assigning `auth_`, so
  its local `checkAuth()` permits direct calls. For network requests,
  `routeRequest()` invokes `requireRegisteredAccess()` before handler
  dispatch, and all twelve cache-admin routes have explicit
  `admin:cache:read`/`admin:cache:write` policies. The route-inventory
  `static_assert` fails closed if a dispatcher route lacks a policy. However,
  no cache-specific live HTTP authorization test was found. The cache-handler
  unit fixture supplies null auth; `RouteAuthorizationMatrix` verifies exact
  scope decisions at the middleware level, and the ingress-gate tests do not
  exercise cache-admin paths. In addition, the built-in `THEMIS_TOKEN_ADMIN`
  static token omits both cache scopes, and `AuthMiddleware::authorize()`
  requires exact scope matches, so that credential is denied for cache-admin
  operations unless another configured provider supplies the scopes.
  Verify missing, invalid, insufficient, explicit read/write and revoked
  credentials through actual server ingress; assert denied requests do not
  read or mutate cache state, and document the intended auth-disabled
  development boundary. Do not describe the null handler dependency as a
  proven HTTP bypass, or claim end-to-end authorization from registry/unit
  tests alone. Coordinate with [cache](../cache/ROADMAP.md), including
  `CACHE-FUNC-05`: the admin-specific cache and query cache may be separate,
  and their L3 tenant-key composition is not thereby cross-tenant-safe.
- [~] **P1: Design and migrate a composition-based HTTP/MCP server core**
  (Target: v3.0.0, subject to security and contract gates). Execute the
  phased [implementation and documentation rollout plan](MODULAR_SERVER_IMPLEMENTATION_PLAN.md):
  inventory actual exposures and policies, define ownership and trusted
  context, prove one read-only vertical slice on real transports, then migrate
  remaining capabilities only after their individual gates pass. Keep the
  network MCP entity/index tools disabled until their explicit authorization
  and canonical-operation prerequisites are met. Preserve compatibility and
  measure against an approved isolated baseline; no release readiness is
  implied by this plan. The
  [stats candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#stats-candidate-inventory)
  establishes different providers, responses and edge permissions. The
  [schema candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-candidate-inventory)
  is now implemented as Batch A: one host-owned schema manager and canonical
  operation serve explicit HTTP and MCP contributions while retaining the
  public names. MCP-local schema construction and this resource implementation
  were removed. The 2026-12-24 Batch A CTests passed for canonical-operation
  fail-closed behavior, real HTTP/MCP schema E2E, metadata security and MCP
  network discovery/dispatch. For MCP,
  require query/schema/index consumers to use the same provider identities as
  the host HTTP composition; assert equivalent provider state,
  provider-unavailable behavior, and ownership/teardown ordering.
  Coordinate
  cache safety and snapshot semantics with the [metadata roadmap](../metadata/ROADMAP.md).
- [x] **P0: Preserve metadata authorization across schema transports**
  (Target: v2.5.0). The HTTP host now injects the same configured metadata
  provider and exact tenant/collection policy engine into its MCP dispatcher.
  Network and other protocol dispatch for the reviewed `get_schema` tool and
  `schema://database` resource require middleware-issued principal and tenant
  identity plus the exact metadata `READ_SCHEMA` permission on `*`; denial
  occurs before `SchemaManager` and has no empty-schema fallback. The reviewed
  network `query` tool derives every explicit collection from parsed or
  transpiled AQL and requires exact `read` policy before `QueryEngine` or
  storage. Caller-supplied identity fields are rejected. Only these reviewed
  read bindings are network-admitted; entity/index tools, prompts, and custom
  replacements remain removed. Focused network tests cover denied metadata,
  query, and spoofed-identity cases plus the production host's allowed schema,
  resource, and AQL path. The focused `McpNetwork` schema/query production
  wiring cases and exact discovery inventory passed. HTTP schema/metadata
  routes also fail closed with 503 when the production metadata provider is
  absent; the real socket-path HTTP and MCP missing-provider case passed along
  with `SchemaApiMetadataSecurityFocusedTests`. Source now revalidates the
  ingress credential revision, principal and tenant immediately before exact
  metadata/collection policy and again before reviewed schema/query provider
  dispatch. Removed, replaced or otherwise stale revisions are typed 401
  outcomes, missing currentness providers are 503, and no cached-authorization
  fallback is permitted. Focused source regressions cover real HTTP schema
  dispatch plus MCP schema/query dispatch, missing providers and zero metadata-
  provider access after revocation; execution evidence is not claimed in this
  worktree. Batch A supersedes the former separately constructed schema path
  with the one canonical operation and explicit endpoint contributions.
  Deadline/cancellation are post-check publication fences because the source is
  synchronous. `SchemaReadOperationBatchAFocusedTests` passed 2/2,
  `SchemaReadBatchAE2EFocusedTests` passed 7/7, the metadata security target
  passed 11/11, and `test_mcp_network_server_FocusedTests` passed. Broader
  sustained-load and credential-provider
  qualification remain part of the transport qualification gates.
- [ ] **P1: Reconcile the published HTTP stats schema**
  (Target: v2.5.0). The static
  [OpenAPI document](../../docs/openapi.yaml) describes top-level
  `uptime_seconds`, `total_requests` and `db_size_bytes`; the inspected handler
  emits nested `server` and `storage` objects. `/api/openapi.json` instead
  builds from `RouteRegistry`; its monitoring registration describes the stats
  200 response without a body schema. Verify enabled versions and both
  specification consumers before changing the contract. Add
  schema-vs-real-response tests for normal and failure cases, preserve the
  existing endpoint and scope, and document any approved compatibility change.
- [ ] **P1: Apply the same module contract to wire/RPC and plugin providers**
  (Target: v3.0.0). Coordinate with [network](../network/ROADMAP.md),
  [RPC plugin](../rpc_grpc/ROADMAP.md), [plugins](../plugins/ROADMAP.md)
  and [module loader](../themis/ROADMAP.md). Separate trusted artifact
  admission from caller/resource authorization, require explicit protocol
  publication and verify real ingress, edition, revocation, lifecycle and
  isolation gates before enabling each path.
- [ ] **P1: Register and exercise the configuration-validation HTTP contract**
  (Target: v2.5.0). `themisctl config validate` posts to
  `POST /config/validate`, but the production server registers only
  `GET/POST /config`. Register the dedicated route against the authoritative
  configuration provider and validate proposed values without applying them;
  return structured diagnostics/diff and distinct invalid-input,
  unauthorized, unsupported and provider-failure outcomes. Test the actual
  CLI-to-HTTP path for valid/invalid values, dry-run non-mutation, diff output
  and error mapping. Do not mark the CLI command complete based on client-side
  parsing or a mock server.

- [ ] **P1: Reconcile HTTP module administration with hot-reload wiring (SVR-EXT-01)**
  (Target: v2.5.0). `main_server.cpp` registers startup-loaded modules with a
  local `HotReloadManager` but injects only `ModuleLoader` into `HttpServer`.
  In HTTP-enabled builds the loader is injected regardless of
  `modules.directory`; that setting controls startup scanning, not the
  caller-path HTTP load route, despite the host log saying dynamic loading is
  disabled. Decide whether manual HTTP loading requires an explicit enablement
  setting or remains supported without directory scanning, and make the
  effective configuration/logging truthful. Test both configurations through
  configured HTTP ingress, asserting route availability, admin authorization
  and verifier-policy outcomes without treating route dispatch as successful
  artifact admission.
  The HTTP load/unload routes call the loader directly, so there is no server
  reload operation and modules loaded after startup are not registered with
  that manager. The host comment claims zero-downtime swapping, while the
  current reload implementation has an availability gap and best-effort
  restoration after final-load failure. Choose and implement one explicit
  host contract: either expose a manager-backed, admin-authorized reload path
  with consistent registration and truthful result/rollback semantics, or
  remove the unused host registration and correct the zero-downtime claim.
  Preserve the existing artifact-admission policy and drain in-flight users
  before unload. Test startup- and HTTP-loaded modules through configured HTTP
  ingress, including candidate-load, final-load, rollback and concurrent-use
  failures; assert module availability/lifetime and actual loaded state, not
  only HTTP status. Coordinate lifecycle semantics with
  [base](../base/ROADMAP.md).
- [ ] **P1: Establish host bootstrap for the HTTP JSONL exporter plugin (SVR-EXT-02)**
  (Target: v2.5.0). `HttpServer` constructs and dispatches
  `ExportApiHandler` for `POST /api/v1/export/jsonl_llm`; the handler requests
  `jsonl_llm_exporter` through `plugins::PluginManager::loadPlugin`. That
  method requires an entry already discovered by `scanPluginDirectory`;
  `main_server.cpp` does not scan or auto-load this manager, and the checked-in
  manifest has `auto_load: false`. The route may therefore return
  `Plugin not found` unless another component populated the singleton first.
  Keep this path distinct from `ModuleLoader` and `ExportFormatRegistry`.
  Establish one explicit supported contract: configure and run approved
  manifest discovery before serving, use a deliberately selected built-in
  exporter path, or disable the route when no provider is available. The
  current handler also lacks a bound export policy provider: `HttpServer` owns
  `themis::PolicyEngine`, but `ExportApiHandler` expects
  `themis::governance::PolicyEngine`; its optional guard therefore is not
  established on this host path. The handler accepts `requesting_user` from
  the body and scans storage before invoking the exporter guard. Keep the
  admin-token check distinct from trusted principal/collection authorization;
  bind a compatible policy provider or fail closed before scanning. Test the
  actual configured HTTP route with undiscovered/missing, invalid and valid
  plugins, missing/unbound policy, forged body identity and denied collection;
  assert discovery/activation state, zero unauthorized scans or output,
  output bytes and truthful failure responses. Reconcile the advertised
  `GET /api/v1/export/{id}/status` contract with the current synchronous POST:
  either populate and retire job state with explicit in-progress/completed/
  failed transitions or remove the unsupported asynchronous contract. Assert
  the selected status behavior during and after a request. Handler-only
  validation tests do not establish plugin discovery or successful HTTP
  publication.
  Coordinate with the
  [plugins](../plugins/ROADMAP.md) and
  [exporters](../exporters/ROADMAP.md#provider-consumer-follow-up-proposed)
  roadmaps.
- [ ] **P0: Verify Kerberos scope enforcement at real ingress**
  (Target: v2.5.0). After successful ticket authentication, nonempty scopes
  must require an exact role or configured role-to-scope grant, including when
  no mappings exist. Preserve principal and mapped roles. Verify the decision
  with focused tests and separately exercise real tickets and HTTP ingress
  with a configured KDC; scope checks do not establish tenant isolation.
  Production Negotiate initialization is now host-wired, rejected tickets do
  not fall through to another auth scheme, and exact role/scope plus tenant
  denial cases passed through real HTTP ingress. The item remains open until
  real KDC/AD ticket exchange, SSPI/GSSAPI platform behavior and captured
  provider evidence are available.
- [ ] **P0: Bind RPC metadata reads to resource authorization**
  (Target: v2.5.0). `ThemisRPCService::dispatch` applies `rpc:read` to
  `get_collection_metadata` and the metadata authorization path now requires
  enabled authentication, a verified bearer principal and tenant, a configured
  tenant policy provider and an exact tenant/collection `read` grant before
  storage iteration. Absent or disabled authentication and unavailable policy
  or data providers return typed unavailable outcomes; missing/invalid
  credentials, scope denial, tenant mismatch and missing exact grants are
  distinct authentication/authorization failures. Keep the implementation and
  focused source tests fail-closed. Remaining work is actual production host
  wiring and configured-ingress coverage for missing, invalid, scoped, revoked
  and cross-tenant credentials, denied collections and unavailable
  dependencies. Direct dispatch tests and source presence do not prove a live
  RPC endpoint.
- [~] **P0: Close CDC WebSocket authorization and rejection gaps**
  (Target: v2.5.0). The dedicated registered routes now require
  `cdc:subscribe` directly. `WsChangeHandler`, `WebSocketSession` and
  `CdcWebSocketHandler` bind the verified principal/tenant and exact
  tenant/collection grant to upgrade, frame processing and event polling;
  global `key_prefix`, identity drift and group/partition fallbacks fail
  closed. Manager delivery rechecks current authorization and revocation
  closes/removes the session. Source evidence is in `route_auth_policy.h`,
  `api/ws_handler.cpp`, `server/websocket_session.cpp` and
  `cdc/cdc_ws_handler.cpp`. `test_cdc_websocket_network.cpp` adds real TCP
  HTTP-upgrade coverage for missing/insufficient scope, cross-tenant
  collection denial, generic-frame rejection, revocation, zero subsequent
  delivery and manager/session cleanup. The revocation path performs an
  executor-owned transport abort instead of waiting for a synchronous
  WebSocket close handshake, so an outstanding async read cannot retain the
  session. Exact target:
  `module_server_test_cdc_websocket_network_focused`; CTest:
  `test_cdc_websocket_network_server_FocusedTests`. On 2026-12-22 the focused
  target built and all six real TCP cases passed, including credential and
  policy revocation, zero subsequent delivery and manager cleanup. Keep in
  progress until TLS/reconnect, credential replacement and retained-queue
  race coverage are executed.
- [~] **P0: Bind changefeed reads and ACKs to trusted identity**
  (Target: v2.5.0). `handleGet`, `handleStreamSse` and `handleStreamAck`
  now require an exact `collection`, verified `cdc:read`, matching configured
  tenant, and an exact tenant/collection `read` grant. Raw `key_prefix` is
  rejected; credential revision and policy fences are rechecked before batch
  delivery and ACK mutation. Delivery tracker keys are namespaced by verified
  tenant, principal and collection, and ACKs above the highest delivered
  sequence are rejected. `THEMIS_ENABLE_SSE` is now propagated to the production
  `themis_network` target, so the live subscription path is actually compiled.
  Progress (2026-12-22): `test_cdc_http_authorization_network_server_FocusedTests`
  passed real HTTP missing/cross-tenant/policy/revocation cases, principal-
  scoped ACKs, future-ACK rejection, positive live delivery and termination
  after revocation. The delivery-tracker and direct subscription-auth focused
  CTests, plus basic and extended real-HTTP SSE CTests, passed. Extended
  coverage verifies Last-Event-ID resume, bounded `max_events` live drains and
  exported queue-drop metrics. Keep in progress for disabled-auth deployment
  coverage, TLS, sustained sanitizer/race testing and durable consumer/group
  ownership.
- [~] **P0: Synchronize fallback SSE callback teardown**
  (Target: v2.5.0). `AsyncSSEStream` registers a callback capturing `this`;
  Changefeed may have already copied it when stream destruction unsubscribes.
  The callback now captures only independently owned queue state and closes the
  delivery flag before cancelling the subscription; copied in-flight callbacks
  cannot dereference the stream or its output. Progress (2026-12-22):
  `test_changefeed_callback_lifetime_server_FocusedTests` passed concurrent
  publication versus close using real Changefeed/RocksDB. Keep in progress for
  sanitizer-enabled callback/disconnect/timeout/exception interleavings and
  alignment of bounded replay semantics with the SSE task below.
- [~] **P0: Bound WebSocket session lifecycle and synchronize subscription state**
  (Target: v2.5.0). `WebSocketManager` stores owning session pointers;
  Handshake/read/write failure, normal close and CDC authorization rejection
  now call `removeSession`; `isSubscribedToCDC` synchronizes legacy state.
  Authorization rejection now aborts the transport on its owning executor
  after atomically retiring the session, and the real-TCP cleanup/revocation
  cases pass. This closes the stale-manager and inspected data-race portion
  only.
  The HTTP outbound queue is bounded by entry count, not bytes, and slow
  readers can retain queued entries; the separate wire-WebSocket queue has no
  observed bound. HTTP CDC progress after enqueue is not a network ACK or
  confirmed peer delivery. The HTTP connection counter is released by the
  original session after socket transfer, with no independent upgraded-session
  admission cap. Remove/reap sessions safely on handshake failure, disconnect,
  I/O error and backpressure; synchronize state; define queue-byte bounds,
  connection admission, shutdown/iterator ownership and delivery semantics.
  Verify asynchronous graceful close without blocking executor callbacks.
  Test repeated real TCP/TLS connects/disconnects, slow readers, byte/count
  saturation, concurrent subscription churn and shutdown under a thread
  sanitizer; assert retained sessions and memory return to a bounded baseline,
  no delivery claim exceeds the observed network-ACK contract, and active
  sessions keep receiving.
- [~] **P0: Bind CDC events to actual entity mutation outcomes**
  (Target: v2.5.0). PUT/DELETE record CDC after the primary write and continue
  after recording failure. Batch now publishes only executable operations
  after the shared transaction commits; event recording remains a
  best-effort post-commit action. Single-write `RocksDBWrapper::get()` and batch
  transactional reads now distinguish confirmed absence from read failure;
  capture errors abort the request before mutation. Define how each successful
  image relates to the mutation's committed state. For CDC-enabled single PUT,
  `EntityApiHandler` reads the
  relational record for `before_snapshot`, then `SecondaryIndexManager::put`
  reads the same record again to clean old index entries. This duplicates a
  full RocksDB value read and can observe a different state under concurrent
  writers; consolidate preimage/index cleanup only through a status-bearing,
  same-mutation contract, not a pass-through adapter. Define the post-commit
  capture-failure response and retry contract, plus ordered same-key semantics
  and one authoritative preimage/read per operation as part of the batch
  outcome contract.
  Coordinate the v3.0.0 atomic committed-intent design with
  [CDC](../cdc/ROADMAP.md) and [transaction](../transaction/ROADMAP.md);
  define actual per-operation success and CDC-disabled behavior. Test direct and HTTP-dispatched PUT, DELETE
  and mixed-success batches with real RocksDB, missing versus injected read
  errors for before-image capture, event-write failure, failed index staging,
  rollback and process restart. No event may assert a failed mutation or
  classify a failed before-image read as confirmed absence; post-commit capture
  failures must be observable until atomic capture is implemented.
  Acceptance also verifies one authoritative preimage/read per mutation under
  concurrent update and repeated same-key batch operations, distinguishes
  NotFound from read failure, preserves old index cleanup and event-image
  correctness, and measures CDC-on single/batch PUT latency and bytes read
  against equivalent CDC-off baselines.
- [~] **P0: Make batch failure outcomes match committed mutations**
  (Target: v2.5.0). `handleBatch` now routes executable operations through one
  `TransactionManager` transaction, keeping `entity:`, `rel:`, secondary
  indexes and OCC markers under a shared commit/rollback outcome. Malformed or
  unencryptable operations remain per-item preparation failures; any
  transactional staging or commit failure aborts the executable set. The
  focused integration cases cover OCC advancement, validation partial success,
  and a pre-existing unique-index conflict, but the target has not yet passed
  build/test validation. Complete coverage for duplicate keys, same-batch
  unique collisions and injected commit/index failures, then coordinate event
  selection with the CDC task above and staged-write visibility with
  [index](../index/ROADMAP.md). Acceptance: a unique-index conflict or injected index failure followed by
  other valid operations cannot commit any part of the failed operation;
  response counts, stored entities, indexes and emitted events agree after
  reopen. Cover duplicate keys, same-batch unique collisions, commit failure
  and prior/later valid operations through real HTTP dispatch and RocksDB.
- [~] **P0: Enforce protected-field policy across entity writes and copies**
  (Target: v2.5.0). Single PUT and batch PUT now share a fail-closed field
  encryption helper; their CDC after-images and geo-hook input now use the
  post-encryption entity representation, as does the single PUT non-ONE
  logical WAL value. Focused regressions now cover encrypted geo input, the
  unencrypted-to-protected sidecar transition, and the persisted WAL payload;
  the CMake Tools runtime test has not passed, so these cases are not verified.
  Validate all copy/capture boundaries and their
  failure behavior; do not treat these source changes as evidence of remote
  replica delivery or retroactive cleanup of existing sidecars/WAL records.
  Specify authoritative encryption requirements,
  failure behavior and permitted representations at each capture/replica
  boundary with [security](../security/ROADMAP.md) and
  [CDC](../cdc/ROADMAP.md). Reject required-encryption failures before mutation
  and do not persist or publish protected plaintext through auxiliary paths;
  document any authorized plaintext delivery and key/tenant policy. Assess
  existing events, logical WAL and downstream copies for retention or
  remediation; do not imply they are already sanitized.
  Acceptance: HTTP-dispatched single and batch writes with encrypted and unencrypted collections,
  missing/invalid schema, unavailable keys, injected encryption failure,
  successful encryption, CDC and non-ONE replication examine primary/index
  storage, event value and snapshots, WAL payload and response; denied
  protected writes leave no partial mutation. Exercise authorized consumers,
  restart and retention/redaction; preserve explicitly approved contracts.
- [~] **P0: Authorize and fail closed for HTTP field decryption** (Target: v2.5.0).
  Group-context entity and query result reads now preflight the verified
  principal groups, persisted `<field>_group`, and schema `allowed_groups`
  before any `getExistingGroupDEK()` call. Membership/schema denial returns
  403; absent or malformed persisted context and confirmed absent keys return
  404; provider failures return 503, with no fallback to the user DEK. The
  focused entity/query source now covers allowed, missing, wrong, and
  schema-disallowed groups plus missing persisted context/key. Runtime
  execution evidence remains required. User-context decryption, corrupt-key,
  backend-read, malformed-ciphertext, unavailable-dependency, and multi-field
  partial-failure matrices also remain open; a 200 decrypted response must be
  claimed only after every requested field satisfies its contract.
- [x] **P0: Preserve filters and ordering in optimized collection queries**
  (Target: v2.5.0; completed 2026-12-21).
  `QueryOptimizer::executeOptimized*` now copies the complete
  `ConjunctiveQuery` and replaces only the equality-predicate order before
  delegating to the canonical key/entity engine paths. `count` and `keys` use
  the same request-aware helper as `entities`, so range predicates, range-only
  requests, ordering direction and limits are retained. The `/query` route
  schema now matches the handler's structured `table` contract instead of
  requiring an unused `query` string. Focused live HTTP coverage in
  `test_api_integration_collection_query_semantics_server_FocusedTests`
  passes for equality-plus-range, range-only and descending order-with-limit
  across `entities`, `keys` and `count`. Unsupported combinations continue to
  return typed engine errors rather than a partial equality-only result.
- [ ] **P1: Bound and incrementally write collection-query responses**
  (Target: v2.5.0). The `stream` branch first materializes query entities and
  JSON, then copies items for `ChunkedResponseWriter::fromJsonVector`, which
  builds fragment strings and the complete encoded `string_body` before the
  server writes it. HTTP/1 plain/TLS sends one complete response; HTTP/2
  copies the complete body before callback slicing; HTTP/3 submits a complete
  body whose DATA-reader ownership is not established by the visible path.
  LLM, query and continuous-query SSE are also buffered; changefeed's fallback
  queue writes into a complete `ostringstream` response and can drop oldest
  events. Chunked transfer encoding or SSE alone does not bound memory, deliver
  a first byte before production completes, or provide producer backpressure.
  Implement a producer-owned cancellable incremental body with bounded
  batching and transport-coupled backpressure across HTTP/1/2/3, including
  explicit HTTP/3 payload ownership and framing. Disconnect must cancel
  producer work, not merely be observed at a later checkpoint. Preserve
  ordering, error and cancellation outcomes; define changefeed overflow,
  acknowledgement and delivery/drop semantics explicitly. Acceptance requires
  executed first-byte-before-production-completes and slow-reader/backpressure
  tests for every enabled protocol configuration, disconnect-cancellation
  tests, and bounded-buffer checks. Cover query, LLM and changefeed stream
  routes; verify HTTP/2 ordering under overlapping writes and HTTP/3 body
  lifetime/framing with protocol runtime tests. A 10x result-count test must
  keep peak response buffering within the configured batch/write window rather
  than growing with total serialized result size. Unit encoding/queue tests
  and registered-but-unexecuted test targets do not satisfy these criteria.
- [~] **P0: Bind HTTP spatial side effects to the committed entity**
  (Target: v2.5.0). With geo enabled, single PUT uses the entity transaction
  and runs best-effort spatial hooks after commit. Single DELETE now captures
  its JSON preimage through the transaction and removes the sidecar only after
  commit. Batch PUT/DELETE also use the entity transaction and invoke their
  best-effort spatial hooks after commit. Single and batch PUT now supply the
  post-encryption entity representation; a protected geometry/location field
  is therefore not indexed. PUT now attempts to remove the prior sidecar from
  the transaction preimage before inserting the new representation; batch PUT
  does the same per operation. Cleanup remains best-effort and
  non-transactional, and `readEntityJson` cannot distinguish absence from a
  failed read, so removal is not guaranteed. Sidecars for untouched entities
  are not retroactively removed if a collection's encryption policy changes.
  Batch DELETE supplies the captured transaction preimage, whose statusless
  read has the same ambiguity. Define the authoritative old/new
  representation, transactional or recoverable spatial update and failure
  outcome with [index](../index/ROADMAP.md) and [geo](../geo/ROADMAP.md);
  existing batch hook helpers do not by themselves prove runtime atomicity.
  Test create, geometry update/removal, delete, absent or conflicting keys,
  hook failure, batch commit failure, restart and spatial query parity using
  enabled geo and real HTTP dispatch. No successful contract may silently
  claim spatial consistency without the corresponding evidence.
- [ ] **P0: Make SSE overflow and acknowledgement explicit**
  (Target: v2.5.0). The fallback `AsyncSSEStream` drops oldest events on queue
  overflow; its handler tracks delivered events only after the run and ignores
  the boolean `DeliveryTracker::trackDelivery` result. It subscribes only to
  live events, not `from_seq`, and builds the response body before returning.
  Define backpressure, incremental network writes, disconnect/replay and ACK
  behavior with bounded memory; do not present this path as at-least-once
  until the contract is met. Test capacity exhaustion, tracker rejection,
  events both before and during subscription, `Last-Event-ID`, first-byte
  delivery before stream termination, disconnect, restart and duplicate ACK
  via real HTTP dispatch where the path is enabled. Measure concurrent stream
  impact and p95/p99 latency against an approved isolated-server baseline.
- [~] **P0: Reject unsatisfied entity write concerns before success**
  (Target: v2.5.0). `handlePut` now rejects malformed concern values and
  preflights WAL/coordinator topology and identity before mutation for
  MAJORITY, ALL and QUORUM. ONE remains a primary-local concern. There is no
  best-effort fallback for unavailable RAID dependencies or failed configured
  RAID acknowledgements. Post-commit replication timeout, ACK/quorum or
  durability processing failures return non-success and explicitly report
  `locally_committed_indeterminate`, `primary_committed: true` and
  `retry_safe: false`; they do not claim rollback. Focused tests cover
  invalid values, missing/disabled dependencies, timeout after primary
  commit, verified durable ACKs and RAID failure. Real HTTP coverage covers
  ONE, invalid values and unavailable replication. Registered real-HTTP test
  source now drives ALL with two configured replicas, asserts that the request
  remains pending after the first ACK, and checks disabled-coordinator
  rejection, an empty WAL and no mutation. No retained 2026-12-19 execution
  result was available for either the isolated entity target or the registered
  HTTP target, so this source-complete P0 remains execution-gated.
- [ ] **P0: Correct entity storage-error responses** (Target: v2.5.0).
  `src/server/entity_api_handler.cpp::handleGet` consumes the status-aware
  storage contract and returns 404 only for a confirmed missing key. Checked
  I/O or unavailable errors map to 503, typed timeouts to 504, and other
  internal storage failures to 500; null storage is handled as unavailable.
  Responses do not expose backend status text or fall back to a success shape.
  Direct handler coverage includes present, absent, null/closed storage,
  injected I/O, timeout and corruption outcomes. A dedicated entity test target
  now also drives closed storage and injected unavailable/timeout outcomes
  through real HTTP dispatch. The checkbox remains open until that isolated
  handler target and live-HTTP target are executed and validated.
- [~] **P0: Preserve MVCC read failures through HTTP** (Target: v2.5.0).
  `MVCCStore` now distinguishes successful absence from checked iterator
  creation/read failures, and `MvccApiHandler` maps typed storage timeouts to
  504, unavailable/cancelled I/O states to 503, and corruption/internal
  failures to 500. Only a successful empty optional becomes 404. Version-list
  scans preserve the same typed identity through `StorageReadException`;
  responses never expose backend status text and no partial list is published.
  Direct handler and real-HTTP regression tests cover latest, timestamp and
  version-list reads for absence, unavailable, I/O, timeout and corruption.
  The checkbox remains execution-gated because the focused target and CTest
  have not been run in this worktree.
- [x] **P0: Prevent indirect raw entity access through MCP graph tools**
  (Target: v2.5.0). The graph-owned `kg_node_properties` endpoint is published
  explicitly alongside the canonical network `get_entity` contribution. Both
  paths require an exact non-empty collection and call the canonical
  tenant entity provider with middleware-issued principal, tenant and
  credential-revision identity. The provider enforces the exact
  tenant/collection read grant and live `data:read` credential before the
  checked transaction read. Missing collection, provider, identity, denied
  access, absence and storage failure are distinct outcomes; there is no AQL
  or raw-key fallback. `test_mcp_kg_tools.cpp` now covers exact-collection
  isolation, raw/global graph-key collisions, not-found, denied and storage
  outcomes, and `test_mcp_network.cpp` now retains only raw mutation/index
  suppression while verifying canonical entity-read publication. The focused
  endpoint, KG-tool and changed network B2 cases passed. Reconcile any legacy
  `tests/test_api_integration.cpp`
  post-delete expectation separately if that broader suite adopts the MCP
  entity-read contract; it remains outside this focused change.
- [~] **P0: Do not acknowledge failed NDJSON writes** (Target: v2.5.0).
  `handleBulkNdjson` now counts only successful `RocksDBWrapper::put` calls,
  reports a false return and unavailable storage per document, returns HTTP
  207 for parse/storage errors, and keeps `total` independent of the number of
  error records. Generated keys use parsed-document positions to avoid reuse
  after a failed write. On 2026-12-04, the modular server integration target
  built and the direct GTest filter `*NdjsonImportReports*` passed (3/3),
  covering mixed successful/rejected writes, closed storage, and null storage
  with distinct generated keys. Still determine whether raw import keys must
  use the canonical entity/index path; do not assert index visibility, OCC
  marker advancement, or atomic batching without implementing and testing those
  guarantees.
- [ ] **P1: Separate transport from entity-operation orchestration**
  (Target: v3.0.0). Map lifecycle, routing, authorization, serialization,
  storage and index ownership across `http_server.cpp` and
  `entity_api_handler.cpp`; extract only independently testable responsibilities
  with a real contract. Preserve endpoint, policy, transaction and failure
  behavior; validate direct-handler and HTTP integration parity, plus a
  configuration-matched latency baseline. Avoid a forwarding-only adapter.
- [~] Harden and wire native MCP end-to-end (Target: Q1 2027)
  - The develop-based Windows diagnostic build passed 19/19 focused MCP and
    operation-guard CTests. This used diagnostic and missing-RocksDB allowances
    and does not establish a production-profile build or release readiness.
  - Opt-in `features.mcp` startup wiring now creates the dispatcher and enables `POST /mcp` plus the ThemisDB-specific `/mcp/ws` JSON-RPC transport; network startup fails closed without authentication or safe TLS/loopback binding.
  - HTTP `subscriptions/listen` streams filtered registry list changes over TCP and TLS with bounded capacity and disconnect cancellation. The listener validates `resourceSubscriptions` as a string array but omits it from the accepted filter; per-resource update subscriptions remain unsupported. Optional CTests pin Python MCP SDK 2.3.0, exercise calls and subscriptions against the network fixture, and check startup and SDK calls against the server process with the minimal profile and development HSM override. A separate pinned WebSocket client tests custom WS/WSS discovery, tool calls, notification response suppression, unauthorized and Origin rejection, and WSS certificate and hostname verification against the server process. Broader SDK coverage and production-preset interoperability remain open; this is a custom transport, not standard MCP WebSocket interoperability.
  - On 2026-11-27, the current Windows Release worktree passed all four pinned SDK/process CTests: HTTP interop (7.69 s), TLS interop (8.84 s), HTTP startup (65.68 s), and TLS startup (66.32 s). These use the minimal profile and development HSM override; they do not establish production-profile interoperability.
  - A separate 2026-11-27 process smoke started the Release binary with the `standard` server profile and no development overrides; `/health` returned 200 and an authenticated HTTP `server/discover` request succeeded. The build was test-enabled and was not the `windows-release-production` preset; standard-profile TLS/SDK matrix, sustained load, and release sign-off remain open.
  - On 2026-11-28, the Windows Debug modular build passed the four pinned SDK interoperability and server-startup CTests over HTTP and TLS using the configured `mcp==2.3.0` and `websockets==15.0.1` environment. These use the minimal profile and development HSM override; they are not production-profile or release-sign-off evidence.
  - `/mcp/ws` rejects binary frames with close code 1003 using an asynchronous close handshake, with a five-second accept/close deadline. The configured assembled-message limit defaults to 1 MiB; the process probe verifies close code 1009 for oversized messages. It also holds two close handshakes open, verifies `/health` remains responsive over HTTP and HTTPS, and verifies stalled peers are disconnected; focused WebSocket auth and shutdown tests pass. This does not establish a production-profile load bound.
  - SSE admission and WebSocket messages use the accepted socket peer rather
    than forwarded IP headers. Notification events and idle SSE streams
    reauthorize asynchronously on a bounded eight-worker pool; the initial
    request authorizes the acknowledgment, and shutdown completion contains
    no application data. Idle checks run every five seconds; callback runtime
    is not preemptible, so this is not a strict end-to-end revocation deadline.
    MCP requests without a verified peer fail closed, including HTTP/2 and
    HTTP/3 until peer context is propagated.
  - Network MCP authorization skips the redundant diagnostic token
    validation/audit record while retaining the authoritative scope/policy
    decision and normal security-event audit. The 64-slot regression starts
    clients in batches of eight, checks capacity rejection and slot reuse, then
    tests active-stream revocation within ten seconds; it passes with eight
    authorization workers, whereas the serialized-worker
    baseline exceeded the revocation bound by 4,243 ms. A separate test starts
    all 64 clients concurrently, validates every acknowledgment and rejects
    client 65. A 64-stream TCP shutdown test verifies all completion events
    and a sub-five-second server stop. The complete
    `test_mcp_network_server_FocusedTests` CTest passed twice in the current
    Windows Release worktree (212.26 s and 141.77 s). These focused fixture
    results are not production-profile or sustained-load evidence. Separate TCP/TLS
    idle-revocation and subscription/WebSocket shutdown regressions pass.
  - Built-in operational authentication logs redact raw token/scope values
    and provider exception details; authorization audit records use generic
    resource labels and sanitized reasons rather than raw scope values. On
    2026-11-28 the Windows Debug modular AuthMiddleware (70 cases), auth
    audit logger (43 cases), and MCP HTTP approval (2 cases) CTests passed
    with strict evidence enabled. Other handler logging paths remain open.
  - The same Debug build passed 33 MCP network cases with strict evidence;
    two disabled SDK probe fixtures were not run by this CTest. This is
    fixture evidence, not a production-profile or sustained-load result.
  - The pinned SDK interop fixture also runs over TLS with certificate and hostname verification, including rejection of untrusted certificates and hostname mismatches.
  - The diagnostic minimal-profile server process also exercises verified HTTPS startup, TLS 1.2/1.3 negotiation and rejection of missing TLS credentials. A focused WSS fixture covers certificate verification and token revocation; this is not production-profile evidence.
  - TLS-related test sources exist in `tests/network/test_http_server_network.cpp`, `tests/server/test_mcp_network.cpp` and `tests/server/test_mcp_server_startup.py`; `tests/server/CMakeLists.txt` registers `mcp_sdk_server_startup_tls`. The startup fixture writes `server.enable_tls` and listener TLS credential/version settings into its JSON `server` object and checks resulting process TLS behavior. This is positive evidence for that config-file-to-listener path only; it does not establish a mapping from `config/core/security.yaml` or edition `security.*` fields. The source-to-listener details and remaining HTTP TLS review are tracked by the root [HTTP TLS configuration audit](../../ROADMAP.md). The current read-only trace ran none of these tests. Production-profile/release execution, deployed TLS settings, deployment-specific TLS 1.3 cipher negotiation and certificate revocation behavior remain unverified; certificate identity propagation remains the separate [Issue #2370 item](../../ROADMAP.md).
  - Windows byte-stream stdin pipes use bounded timer-driven polls with
    generation cancellation. On 2026-11-28, the Windows Debug modular CTest
    passed all four stdio frame cases and the backpressure case. Console/file
    and POSIX readers and end-to-end production readiness remain open.
  - [ ] Complete Windows stdio output ownership and establish a hard cancellation/lifetime contract (Target: Q1 2027).
    - Interim implementation: the process-wide Windows stdout broker decouples `stop()` from synchronous writes, caps frames at 16 MiB and queued bytes at 64 MiB, and retries `CancelSynchronousIo` within the 250-ms stop-wait window; the stop/restart subprocess regression passes with a full stdout pipe.
    - ThemisDB's standard and GPU logger console sinks use stderr. When stdio is enabled, stdout sinks on the active default spdlog logger are replaced while non-console sinks are retained; direct stdout writes and custom logger instances already held by callers remain outside this isolation boundary.
    - Stop retries `CancelSynchronousIo` to cover the race between marking a write active and entering `WriteFile`, and waits at most 250 ms. This bounds the stop wait, not the underlying write: an uncancelled worker may remain blocked until stdout is writable or closed. An active write, write failure, or overflow permanently poisons broker output to avoid appending after a possibly partial frame.
    - `send()` confirms queue acceptance, not delivery; queued stale generations are discarded. Logger routing does not isolate unrelated stdout writers or previously retained custom logger instances.
    - Required contract: never append a new JSON-RPC frame to an incomplete old frame; if an interrupted frame cannot be repaired, permanently fail the stream closed, report the failure, and make stop return even under backpressure.
    - Interim scope: fail closed process-wide for StdioTransport writes after a detected Windows stdout write failure. This does not cancel a blocked write or isolate other stdout writers.
  - Network MCP removes the built-in raw `put_entity`, `delete_entity`, `create_index`, and `drop_index` tools because they lack the required trusted tenant/collection mutation contract. Canonical `get_entity` is separately published through the host-owned fenced read service. Re-enable mutations only after canonical operations and delayed approval execution enforce trusted caller context, with tenant and collection isolation tests.
  - Default builds keep MCP disabled; existing CMake cache values are unchanged. Approval claims bind the handler and arguments, execute at most once, and fail if a required snapshot fails. Authenticated HTTP and WebSocket MCP dispatch now persist the verified requester separately from the approver; caller-supplied arguments cannot set that identity. Canonical entity/index access and tenant/collection authorization remain open.
  - Rollback is unavailable until checkpoint restoration is transactional, coordinates active database users, validates snapshot paths against symlink escapes, and is verified under copy and reopen failures.
  - MCP snapshot cleanup remains unavailable until trusted authorization, snapshot ownership, cleanup error propagation, and coordination with creation and restore are implemented and tested.
  - Complete canonical entity/index access and trusted caller authorization, eliminate client-controlled policy bypasses, and validate graph, search, RAG, schema, and LLM results against real backends.
  - Implement and test the selected MCP protocol revision, cancellation, production transports, startup wiring, authentication, and client interoperability before exposing an endpoint.
  - Require focused and end-to-end positive, negative, concurrency, and security tests; the Windows release diagnostic tests are not a full clean build or production sign-off.
- [~] DevDB Phase-1b: add an immutable startup full-scan entry budget to the shared AQL handler (Target: Q4 2026)
  - Default zero remains unlimited; request input must not increase the configured budget.
  - Verify handler and real dispatch where available; document execution paths outside the single-FOR fallback and outstanding protocol evidence.
- [~] DevDB CRUD: enforce trusted tenant and collection authorization
  for entity writes and reads (Target: Q1 2027).
  - Selected contract for the dedicated developer database: one configured
    tenant owns the whole database. Authenticated requests require a verified
    tenant equal to `THEMIS_ENTITY_TENANT_ID` and an exact `PolicyEngine`
    grant for `collection:<table>` plus `read`, `write`, or `delete`. An empty
    native policy set fails closed unless the configured OPA evaluator returns
    an explicit allow; unavailable OPA falls back to native fail-closed
    evaluation. Admin has no implicit bypass.
  - `HttpServer::Config::trusted_single_tenant_entity_crud` or
    `THEMIS_ENTITY_TRUSTED_SINGLE_TENANT=true` explicitly enables the
    unauthenticated trusted-local mode. It is not a multi-tenant boundary;
    the developer Compose service publishes only on loopback.
  - Existing unscoped rows are treated as belonging to the configured sole
    database tenant. Do not share that database with other tenants. A
    per-record tenant namespace and migration remain future work; assess other
    transports and direct storage/query paths separately before claiming
    database-wide isolation.
  - `POST /entities`, entity GET/PUT/DELETE, and every valid operation in
    `POST /entities/batch` are authorized before storage reads, side effects,
    or writes. A mixed batch is rejected as a whole if any collection/action
    is not granted. Authenticated `POST /v2/documents` fails closed because
    its caller-selected raw keys do not identify a canonical collection;
    trusted-local raw import remains unsupported as a multi-tenant boundary.
  - Focused HTTP-dispatch and direct-handler tests cover tenant mismatch,
    missing tenant, missing collection grant, mixed-batch denial, raw-import
    denial, and absence of unauthorized mutations. Full cross-transport and
    per-record migration evidence remains open.
  - On 2026-12-07, Windows Debug server-process tests over HTTP and TLS
    verified authorized single-tenant PUT/GET, tenant and collection denials,
    mixed-batch and raw-import denial, and rejection of tenant-scoped MCP
    HTTP and WebSocket requests. After terminating and restarting the server
    against the same database, the authorized entity remained readable, the
    rejected batch remained absent, and the MCP HTTP denial remained in
    effect. This is a process-restart check, not a power-loss durability test;
    it does not establish multi-tenant storage isolation, enabled MCP entity
    tools, or MCP entity side-effect parity.
  - The same Windows Debug process fixture also passed combined HTTP and TLS
    tests using a local signed-JWT issuer and the pinned MCP SDK: an unscoped
    administrator discovers MCP over SDK/HTTP and custom WebSocket, cannot
    invoke the disabled entity write, and cannot read the tenant-owned REST
    entity. A tenant-bound JWT can read the authorized REST entity but is
    rejected by MCP over both transports; a different tenant cannot read it,
    including when it spoofs the tenant header. A tampered JWT is rejected
    over both transports; discovery,
    disabled-write rejection and REST isolation repeat against the same
    database after a process restart. These are fail-closed boundary checks,
    not a successful MCP entity mutation.
- [~] Add opt-in HttpServer JWT bootstrap using the existing AuthMiddleware and verified JWT claims (Target: Q4 2026)
  - `THEMIS_JWT_JWKS_URL` enables JWT; expected issuer and audience are mandatory and incomplete configuration fails construction.
  - `THEMIS_JWT_TENANT_CLAIM` maps a verified identity claim to tenant context; this does not establish collection grants.
  - Authenticated non-admin HTTP RAG now requires a matching explicit policy; other PolicyEngine callers retain their existing empty-policy default. Admin bypass and auth-disabled advisory behavior are unchanged.
  - `THEMIS_TOKEN_RAG` configures a dedicated static `rag_reader` identity with `llm` and `data:read` scopes; optional `THEMIS_TOKEN_RAG_TENANT` binds only this identity to a trusted configured tenant.
  - Focused test source now covers tenant-bound static-token retrieval isolation through the HTTP RAG route using a test-only inference plugin, alongside JWT startup and policy checks; the C++ test has not been built or run because local CMake configuration is blocked by required `fmt`.
  - Native RAG policy matching is exact (or explicit `*`); OPA resource semantics remain operator-defined. Production inference integration and executed end-to-end validation remain open.

## Recently Completed
- [x] Propagate the configured live HTTP request timeout into direct RAG retrieval and return HTTP 504 when its cooperative deadline expires (2026-11-12)
  - Deadline starts at request dispatch, includes query embedding and provider retrieval, and is not an interrupt for blocking backend calls.
  - Existing `data:read` authorization and collection predicate remain in place; caller/tenant/row-level policy propagation and cancellation remain open.

- [x] Source-integrity remediation for BPMN API handler completed (2026-09-07)
  - Removed compile-breaking token corruption in `bpmn_api_handler.cpp` history serialization path (`push_back(event)`), restoring source-valid response assembly for instance history queries.
- [x] Wave 4-A residual server runtime contract hardening batch (Completed 2026-08-31)
  - gRPC-Web status now exposes an explicit availability/operator contract via `requests_supported`, `backend_mode`, and fail-closed reason reporting for non-gRPC builds
  - RoPE `DELETE /api/v1/vector-index/{index}/rope/config` now performs real runtime disablement via `VectorIndexManager::disableRotaryEmbedding()`
  - Unsupported exotic-platform MCP stdio transport now self-disables unless a `StdioReadFn` is injected, instead of advertising a started-but-deaf transport
  - Time-series metadata endpoints now return explicit `source` and `degraded_mode` fields so builtin/storage fallback is visible to operators and tests
- [x] Phase 5 Server Hardening — P5-S01 Wire-Protocol Retry + P5-S02 HTTP Timeout/Shutdown — Completed Q3 2026 (Validated 2026-07-20)
  - P5-S01: Exponential-backoff retry gate with configurable max_retries, base_delay, budget cap, and optional jitter
  - P5-S01: Retry eligibility gating (kTransient only; kFatal/kInvalidArg fail-fast)
  - P5-S01: Per-request retry-count tracking with thread-safe reset; concurrent sessions validated (2 threads × 8 retries)
  - P5-S01: 16 deterministic WSR test cases; all pass (test_server_phase5_hardening)
  - P5-S02: In-process server stub with per-request deadline enforcement (kTimedOut on overrun)
  - P5-S02: Graceful-shutdown drain logic (ServerState kRunning → kDraining → kStopped)
  - P5-S02: Idle-connection and keepalive-timeout recycling semantics
  - P5-S02: 12 deterministic HST test cases; all pass (test_server_phase5_hardening)
- [x] Voice API Bearer-Token JWT/OIDC Validation (#302) — Completed Q2 2026 (Validated 2026-07-19)
  - JWT signature validation using JWTValidator from JWKS
  - Token expiry (exp claim) checking
  - Issuer (iss claim) validation
  - Audience (aud claim) validation ("themis-voice-api")
  - Token revocation (JTI blacklist) support
  - Fail-closed rejection on any validation failure
  - Comprehensive test coverage for all validation scenarios
- [x] P0 security/code-quality remediation wave for server paths (Completed Q3 2026)
  - Status: 2,172 verified gaps identified and categorized (2026-06-25); 654 actionable (Critical + High severity)
  - [x] Finish remaining true-positive triage from gap scan and remove residual high-risk findings from active code paths — Phase 1 Security/Auth Hardening complete; all scanner-confirmed high-severity auth/logging findings closed with SCH-01..SCH-20 regression tests in `tests/server/test_server_contract_hardening_focused.cpp` (Target: Q2 2026 → Completed Q3 2026)
  - [x] Consolidate auth enforcement checks for all routing-layer special cases and keep regression tests green — `include/server/server_api_contract.h` §2 Auth Gate Contract frozen; all 12+ error classes with fail-closed semantics; SCH-01..SCH-20 all pass (Target: Q2 2026 → Completed Q3 2026)
- [x] Phase 5-S kickoff: wire-protocol retry/idempotency hardening batch (Target: Q3 2026 → delivered Q3 2026)
  - [x] Idempotency cache lookup now serves thread-local snapshots and `lookupSnapshot()` exposes by-value reads without exposing unlocked internal storage
  - [x] Zero-window idempotency configuration fails safe by disabling retention rather than growing unbounded state
  - [x] P5-S01: wire-protocol retry with exponential backoff (16 WSR tests PASS) and P5-S02: HTTP timeout + graceful-shutdown (12 HST tests PASS) — `tests/server/test_server_phase5_hardening.cpp`
- [~] Historical evidence bundling for delivered Phase-5 hardening is present
  (Target: Q3 2026 → bundle recorded 2026-08-04); it is not current GA
  certification or release sign-off.
  - [x] Residual-risk scope for retry/timeout/shutdown paths is documented in
    `docs/governance/GA_PROMOTION_SIGN_OFF.md`.
  - [ ] Current `release_critical` proof, full link/startup matrix, and
    authorized human acceptance are complete for the release candidate.
  - [ ] Failure/recovery, signer provisioning, cross-platform, hardware and
    long-duration evidence is accepted through the root release gate board.

## Planned Features

### Wave 4-A: Server Integrity Gate + Audit Completion (Target: Q4 2026)

> **Source:** gap-verifier subagent triage 2026-08-25 · Inflation factor ~8–10× (~158 raw CRITICAL → 15–20 real)  
> **FP closed:** `model_integrity_gap` (10 scanner hits) — SHA-256 gate is implemented in `llm_api_handler.cpp` with `ModelIntegrityVerifier::verifyModel()`; scanner fires on dispatch and post-gate `loadModel()` paths
> **FP closed:** `iterator_invalidation` in `query_api_handler.cpp` (3 hits) — container identity confusion (`parent` vs `visited`), read-only loops; no real invalidation  
> **FP closed:** `data_race` local `[&]` lambdas (~15 hits) — function-local variables, single-threaded dispatch  
> **FP closed:** `new_without_raii` / `smart_ptr_misuse` in `shard_repair_api_handler.cpp` (5 hits) — JS `new Date()`/`new Error()` inside C++ string literals  
> **FP closed:** `missing_audit_log` in `http_server.cpp` + `session_api_handler.cpp` (7 hits) — route through `requireScope()`/`requireAccess()` with centralised audit at lines 10073-10081

- [x] Model Integrity Gate: **CONFIRMED IMPLEMENTED** — `ModelIntegrityVerifier::verifyModel()` performs manifest lookup and SHA-256 verification before model loading; closed as FP (2026-08-25)
- [x] Iterator Invalidation: **CONFIRMED FP** — `parent` is read-only inside BFS loop; scanner mislabeled separate `pathVisited` container as `parent` mutation (2026-08-25)
- [x] `integrity_gate_bypass` (`llm_api_handler.cpp:978`): `if (!path.empty())` silently skips SHA-256 gate when `path` absent; replace with HTTP 400 reject (Target: Q4 2026 → Completed 2026-08-26)
  - Tests: empty-path model-load returns 400, non-empty path proceeds normally
- [x] `path_traversal` (`llm_api_handler.cpp`): validate the user-supplied model path against the model-store root before `verifyModel`/`loadModel` (Target: Q4 2026 → Completed 2026-08-26)
  - Tests: `../` path blocked, absolute path outside model root blocked
- [x] `missing_audit_log` (`lora_api_handler.cpp`): add `THEMIS_INFO("[AUDIT] authorize result={} scope={}", result, scope)` after `authorize()` on ALLOW+DENY branches (Target: Q4 2026 → Completed 2026-08-26)
- [x] `missing_audit_log` for the former import handler was retired with the
  ownerless component under SVR-IMP-01 (Target: Q4 2026 → superseded 2026-12-22)
- [x] `missing_audit_log` (~3 small handlers): `bpmn_api_handler.cpp`, `cache_admin_api_handler.cpp`, `entity_api_handler.cpp` — `[AUDIT] authorize result={} scope={}` injected on ALLOW and DENY branches (Target: Q4 2026 → Completed 2026-08-26)
- [x] `mcp_server.cpp:2814`: 4-field `// STUB/SIMULATION NOTE` for non-Linux Unix socket path / abstract namespace gap with removal plan Q2 2027 (Target: Q4 2026 → Completed 2026-08-26)
- **Regression tests:** `tests/server/test_wave4a_server_hardening.cpp` (8 tests) + `tests/server/test_wave4a_server_hardening2.cpp` (12 tests, labels: wave_a release_critical)

> **Note:** `prompt_injection` (src/llm/docs_assistant.cpp:678) and `deadlock_risk` (src/llm/ai_orchestrator.cpp:264–289) are real CRITICAL findings in the LLM module — tracked in LLM ROADMAP, not server scope.


### Wave 2-A: Security Hardening (Target: Q3 2026)

> **Source:** MODULE_GAP_ANALYSIS_WAVE2.md §Wave 2-A, gap scanner verified 2026-08-25  
> **Gap count:** ~10 `model_integrity_gap` (CRITICAL), ~3 `iterator_invalidation` (CRITICAL), ~53 `data_race`, ~12 `missing_audit_log`

- [x] Model Integrity Gate: **FP — already implemented** (see Wave 4-A above)
- [x] Iterator Invalidation Fix in `query_api_handler.cpp:1426,1959,2005`: cycle guards added in Wave 2-A; deep pagination fix tracked in Wave 4-A (Target: Q3 2026 → partial)
- [x] Data Race audit: `llm_api_handler.cpp:407`, `query_api_handler.cpp:1575,1635` — fixed 2026-08-26 (Wave-7: `call_once` OOM guard, explicit lambda captures; see `test_wave7_server_llm_hardening.cpp`)
- [~] Missing audit log: ~12 handler files — tracked in Wave 4-A (Target: Q4 2026)

### Short-term (3-6 months)
- [x] Residual runtime gap: replace the build-without-gRPC fallback in `grpc_web_proxy_handler.cpp` with an explicit feature/operator contract so non-gRPC builds advertise fail-closed availability via the status endpoint instead of a silent always-UNIMPLEMENTED path (Target: Q4 2026 → Completed 2026-08-31)
- [~] Residual runtime gap: make aggregate and retention providers first-class production dependencies for the time-series metadata endpoints in `timeseries_api_handler.cpp`; explicit `source`/`degraded_mode` signaling is now delivered, but full DI wiring remains open (Target: Q4 2026). Explicitly construct and own or remove unused `agg_engine_`/`retention_manager_` members; inject one supported provider per responsibility and test that unavailable providers are distinguished from empty results. Coordinate provider semantics with `TS-AGG-01` and `TS-RET-01` in [`src/timeseries/ROADMAP.md`](../timeseries/ROADMAP.md).
- [x] Residual runtime gap: `DELETE /api/v1/vector-index/{index}/rope/config` now disables rotary embeddings at runtime, and the stats path already uses real rotation metrics from `VectorIndexManager` (Target: Q4 2026 → Completed 2026-08-31)
- [x] Residual request-validation gap: replace `validateJsonStub()` in `http_server.cpp` for content-import, PKI-sign, and PKI-verify routes with explicit schema validation entrypoints (Target: Q4 2026)
- [ ] **SVR-VECTOR-QUERY-01: Bound direct `/vector/search` work and pagination**
  (Target: v2.5.0). The route expands cursor requests to `k + offset + 1`,
  reruns the manager search for every page, and has no checked upper bound or
  arithmetic-overflow contract for `k` or the offset. Cursor parse exceptions
  reset to offset zero, and `stoull` is not checked for a fully numeric input.
  The route's bounded flat scalar filter now performs secondary-index
  prefiltering before ANN, with shared string/integer/double/boolean index
  encoding between request JSON and stored `BaseEntity` values; missing filter
  dependencies fail visibly.
  Progress (2026-12-19): direct vector search now exposes real FAISS/DiskANN
  manager availability and runtime errors as HTTP failures with no result set,
  while complete and explicitly partial outcomes retain `backend`, `fallback`,
  `complete` and `incomplete_reason`. Real-RocksDB focused test source now
  covers malformed fallback records, encrypted-record decryption failure and
  a physically corrupted SST iterator failure at the direct `/vector/search`
  handler boundary; each verifies no result set is returned as fallback
  success. Existing focused source also covers unavailable build gates plus
  selected available/unavailable backend runtime paths. No build or execution
  evidence was produced for this update. This does not close pagination bounds
  or treat CUDA as a preferred GPU route; Vulkan stays the primary GPU path.
  Define bounded `k`, cursor and result-memory limits, reject
  malformed/overflowing cursors, and document snapshot/stability semantics
  across repeated searches. Acceptance: focused HTTP tests cover maximum and
  oversized `k`, invalid and overflowing cursors, stable page
  membership, backend/manager errors, expired deadlines and cancellation during
  search and serialization. Coordinate backend fallback and empty-cache
  completeness with [index](../index/ROADMAP.md). Measure p50/p95/p99 and peak
  response materialization before claiming a pagination performance improvement.
- [x] Residual deployment gap: unsupported non-Linux MCP stdio transport in `mcp_server.cpp` is now explicitly self-disabled and documented unless a `StdioReadFn` is injected; native platform implementation still remains future work (Target: Q4 2026 → Completed 2026-08-31)
- [ ] Plugin-based server adapter loading with signature validation and rollback guardrails (Target: Q4 2026)
- [ ] Cluster-wide distributed rate-limit state hardening for mixed-node latency profiles (Target: Q4 2026)
- [ ] GraphQL federation and schema governance hardening for multi-service deployments (Target: Q4 2026)
- [ ] HTTP/3 congestion-control and connection migration tuning under production-like packet loss (Target: Q4 2026)
- [~] **SVR-MCP-GRAPH-01: Complete graph tools with bounded provider execution**
  (Target: Q1 2027). `registerDefaultTools()` registers
  `kg_neighbours` and `kg_shortest_path`; the graph module explicitly
  contributes `kg_node_properties`. The planned `kg_subgraph` tool has no
  registration or handler. The current traversal handlers construct AQL and
  call the `toolQuery` MCP handler rather than a
  typed graph operation. Define a direct typed operation with verified
  principal and collection context, and authorize before any storage access.
  `kg_neighbours` applies `max_nodes` only while
  mapping the already-returned query result, so the complete `results` payload
  has been produced before the response cap is applied. `kg_shortest_path`
  executes an unbounded `ANY SHORTEST_PATH`; `max_hops` only rejects negative
  values and affects the later `found` flag, while the path and edges are
  still returned when that flag is false. Replace tool-to-tool response
  coupling with a typed operation boundary where needed, enforce traversal,
  result-size and cancellation budgets at execution, and return consistent
  found/missing/limit/backend outcomes. The separate P0 for
  `kg_node_properties` endpoint now uses the canonical tenant entity provider;
  graph traversal tools still lack equivalent
  per-resource authorization. Graph identifier validation and network admin
  access are not substitutes for that authorization.
  `test_mcp_kg_tools.cpp` now also contains focused collection-scoped
  `kg_node_properties` provider tests; traversal result and positive-bound
  coverage remains incomplete.
  `AttachedQueryEngineRetainsGraphBackend` in `test_mcp_graph_query.cpp`
  verifies direct AQL traversal plus graph-tool error inputs, but not a
  successful mapped graph-tool result or positive execution bounds. Add real
  backend tests for `kg_subgraph`, mapped results, missing/zero-hop nodes,
  cycles, maximum depth/fan-out, cancellation and backend failures through
  standalone and configured network dispatch; denied resource access must
  perform no storage reads. Establish p99 ≤ 200 ms at depth 3 and fan-out ≤ 50
  only after backend work is bounded and against a configuration-matched
  benchmark.
- [~] **SVR-MCP-VECTOR-01: Connect MCP retrieval tools to bounded, authorized providers**
  (Target: Q1 2027). The default set registers all four Group 2 tools, but
  their current handlers do not establish end-to-end retrieval. In
  `toolSemanticSearch`, embedding, threshold and `top_k` are sent as nonempty
  `bind_vars` to `toolQuery`, which rejects nonempty bindings. Builds without
  `THEMIS_ENABLE_LLM` fail earlier with “Embedding backend is not available”;
  in an enabled build the query still fails at binding validation. `hybrid_search`
  and `rag_retrieve` call this semantic path first, so they cannot reach a
  successful result path either. Batch B5 supplies the MCP tool with one
  host-owned `QueryEngine` retaining storage, secondary, graph and vector
  owners, but semantic search still constructs a collection scan with
  per-document `COSINE_SIMILARITY`, sort and limit, not an observed ANN
  provider. The accepted `filter` is unused, the collection is interpolated
  into AQL without identifier validation, `total_candidates_scanned` reports
  returned rows after `LIMIT`, and the embedding model label is hardcoded
  `"default"`. The registered contract accepts text only; the direct embedding
  input promised by the MCP extension plan is absent.
  The hybrid lexical leg uses `CONTAINS` and a constant `bm25_score` of `0.5`,
  not BM25; its `top_k` has no upper clamp. RAG’s `rerank` only sorts again
  using the same score, source data contains only ID/collection, and
  `max_chunk_tokens` is neither validated nor measured with a tokenizer
  (content length is estimated as characters divided by four). `vector_index_list`
  is now the truthful tenant-scoped registry operation, while the separate
  Batch B8 `vector_index_inventory` is the only administrator-wide inventory.
  It requires MCP `admin` network admission plus the exact
  `vector:index:inventory` fence, a generation-bound registry snapshot and
  complete/partial/failed publication; it does not probe retrieval readiness.
  The 19 Group 2 cases in `test_mcp_search_tools.cpp` construct argument
  calculations or JSON fixtures instead of invoking handlers.
  `SearchAndBoundQueriesDoNotReportUnavailableBackendsAsEmptyResults` in
  `test_mcp_graph_query.cpp` verifies unavailable-database errors only. Bind
  to a real embedding/vector/lexical owner; support validated collection and
  filter semantics, resolve text-versus-vector input consistently with the API
  contract, bounded work and results, truthful model/source/index state,
  cancellation and explicit provider failures. Propagate trusted
  principal and collection context before reads; network admin access alone
  is not resource authorization. Add real configured-ingress tests for
  successful and empty results, filters, unsupported/unavailable providers,
  limits, cancellation and denied reads. Establish p99 ≤ 500 ms at
  `top_k=10` and 100k documents only after correctness and bounded-work
  behavior, against a configuration-matched baseline.
- [~] **SVR-MCP-SCHEMA-01: Complete schema tools against canonical providers**
  (Target: Q1 2027). The tools are registered, but their current handlers are
  partially wired. Batch B9 closed the schema-diff provider and version-input
  slice through the metadata-owned endpoint and internally synchronized
  host version manager. Batch B4 closed the
  `schema_validate` provider, authorization and supported-type slice; its
  operation validates the exact active table schema and rejects unsupported
  declared types explicitly.
  Batch B10 closed `explain_query` with a query-owned operation and explicit
  endpoint. It shares strict AQL/SQL/Cypher preparation with the canonical
  read operation, authorizes every exact collection before the sole
  `explainAql(..., false)` call, revalidates credentials at transport and
  operation boundaries, bounds input/serialized-plan bytes, and publishes the
  real visualizer JSON. Stop/deadline are pre/post checks only because the
  synchronous planner is not interruptible; no `EXPLAIN ANALYZE` route exists.
  Existing `test_mcp_search_tools.cpp` fixtures still do not establish
  provider behavior, while focused B10 operation/endpoint and real
  HTTP/WebSocket ingress cover valid, denied, stale and unavailable cases.

- [~] **SVR-MCP-TOOL-01: Enforce registered MCP tool schemas before dispatch**
  (Target: Q1 2027). `registerTool` stores each `input_schema` and
  `tools/list` advertises it, but `handleToolsCall` retrieves only the
  handler. Missing `arguments` becomes `{}`; supplied arguments are checked
  only for object shape before invocation. Required fields, types, enums,
  ranges and other declared constraints are therefore not enforced uniformly
  at the dispatch boundary; individual handlers may apply inconsistent
  checks or fail later. `McpRequestDispatchTest.ValidatesToolArgumentsBeforeInvokingHandler`
  rejects an array using an empty schema, while the network list test only
  checks that advertised schemas have object type.
  Validate the supported JSON-Schema dialect at registration and validate
  arguments against the registered schema before calling the handler. Snapshot
  schema and handler together under the registry lock; reject unsupported
  schema features explicitly, return a documented invalid-params error, and
  guarantee invalid input never invokes the handler. Keep domain invariants in
  the handler; use one dispatch-level validator rather than per-tool wrapper
  layers. Add tests for required/type/enum/range/object constraints, missing
  arguments, invalid schemas, valid dispatch and concurrent registration
  replacement.

- [ ] **SVR-MCP-QUERY-01: Bound MCP query work and serialized tool results**
  (Target: Q1 2027). `toolQuery` invokes `executeAql()` without request
  cancellation or `QueryResourceLimits`, returns the complete result, and
  `handleToolsCall` serializes the whole tool JSON into text before the outer
  JSON-RPC response is serialized. No MCP tool-result byte budget was found.
  The query module's `executeAqlWithLimits()` checks row count and serialized
  size only after execution returns, so using it alone would not bound query
  work or peak result memory. Apply configured row/byte/deadline budgets to the
  MCP query path, provide cooperative execution cancellation where supported,
  and enforce a shared response-size ceiling before duplicate serialization.
  Over-budget calls must return a documented tool error, never a partial
  success that looks complete. Test wide and numerous rows, result-size
  exhaustion, deadline/cancellation and backend errors through actual MCP
  dispatch; measure p95 latency and peak memory at the configured bounds.

- [ ] **SVR-QUERY-AUTH-01: Verify and complete collection authorization across query transports**
  (Target: Q1 2027). Structured `QueryPost` checks the requested table and
  `QueryAqlPost` checks each parsed `FOR` collection through
  `requireTenantAndCollectionAccess()`, which validates the query scope,
  configured tenant and explicit collection policy. These checks live in
  `QueryApiHandler`; its local `QueryEngine` instances do not install
  `setCollectionAccessChecker()`, so direct engine consumers do not inherit
  them. The SSE handler forwards its query and Authorization header to
  `handleQueryAql()` and is expected to inherit that check; keep this delegation
  covered by registered-route tests. HTTP-hosted MCP now has a separate
  pre-execution gate: it propagates verified principal/tenant identity, parses
  AQL or translates SQL/Cypher, and requires every explicit collection to have
  an exact tenant policy `read` grant before `executeAql()`. Its engine remains
  directly owned rather than sharing `QueryApiHandler`'s route checker, so the
  MCP gate must remain explicit and covered independently. A route-scope or MCP
  ingress allow alone is not evidence of collection access. HTTP RAG is a
  separate resource-bound path that authorizes the requested collection and
  installs a matching checker.
  Acceptance: through configured ingress, test allowed and denied collections
  for structured HTTP, AQL, SSE, MCP AQL and translated SQL/Cypher; verify
  denied requests perform zero storage/index reads, missing policy fails
  closed, trusted single-tenant behavior is explicit, and identity does not
  leak across concurrent dispatches. Coordinate core coverage with
  [`QRY-AUTH-01`](../query/ROADMAP.md#implementation-phases).

- [ ] **SVR-GRPC-AQL-01: Reconcile declared gRPC AQL with host wiring**
  (Target: Q1 2027). `proto/themisdb.proto` declares `ExecuteAQL` and
  `StreamAQL`, and `main_server` registers `ThemisDBGrpcService` when gRPC is
  enabled. The host now injects a host-owned `MainServerQueryEngineAdapter`
  and `AuthMiddleware` when HTTP is enabled. After configured vector-index
  initialization succeeds, it publishes exact scoped-manager bindings.
  Vector, filtered-vector and bounded dense-hybrid methods resolve only those
  explicit bindings; sparse-only hybrid remains available when no scoped
  binding is selected. Dense `fetch_docs` and multi-collection hybrid remain
  unavailable. All six gRPC query/search methods preserve verified bearer `data:read`
  checks, then require an exact `PolicyEngine::authorizeTenantCollection`
  grant using the verified principal, server-configured entity tenant and
  exact collection. Missing policy/tenant and token-tenant mismatch fail
  closed; client tenant metadata is ignored. AQL RPCs currently accept only a
  single static `FOR var IN collection RETURN var` read and reject nested,
  graph, CTE, mutation, dynamic and otherwise unenumerable forms before engine
  execution. `FullTextSearch` and sparse-only `HybridSearch` enforce the exact
  collection. `VectorIndexManager::initScoped()` provides namespace-local keys
  and candidate generation. The host validates complete scoped generation
  contracts before database open and initializes host-owned scoped managers
  through the contract overload and routes exact configured bindings through
  the scoped resolver. Broader writer, migration, cluster and durability gates
  remain open.
  Do not infer scope from key naming, post-filtering or document fetch.
  Focused direct-service tests cover grant/deny, pre-provider denial, AQL
  isolation, tenant mismatch and concurrent independent grants. The process
  CTest exercises anonymous denial for all six methods, exact-grant
  `ExecuteAQL`/`StreamAQL` reads, indexed `FullTextSearch` and sparse-only
  `HybridSearch`, plus denial of ungranted resources. Authorized listener
  coverage now includes every currently supported bounded query/search path.
  Full-host process evidence on 2026-12-14 uses local OpenSSL
  credentials to reject a root-only TLS client before service authorization,
  then requires a client certificate and reruns anonymous, bearer, exact
  tenant/collection-policy and scoped-query checks. Insecure fallback is
  explicitly disabled. This proves transport mTLS and application
  authorization composition only: the peer certificate is not converted into
  a principal or tenant, and bearer verification plus exact policy remain
  mandatory and authoritative. Certificate-to-principal/tenant mapping,
  authoritative migration cutover/rollback, tenant-isolated storage, cluster
  fencing/network evidence, representative recall/concurrency/SLA, HA/ANN
  orchestration, fsync directory durability, and listener
  deadline/cancellation remain separate acceptance gates. The
  isolated Windows Debug build of the focused service target plus
  `themis_server` succeeded; the focused direct-service and process CTests
  passed for the exercised lane.
  Proto declarations and direct service tests alone do not prove
  production-listener behavior.

- [ ] **SVR-MCP-DML-01: Define transactional mutation behavior for MCP**
  (Target: v2.5.0). The production query tool supplies no mutation
  `StorageContext` or transaction provider, while raw direct-RocksDB mutation
  is not part of the production network tool registry. Keep MCP query-only
  until the canonical mutation boundary is available: remove mutation claims
  from the tool contract and reject AQL DML/transaction statements with an
  explicit unsupported outcome before any write. Any later DML enablement
  must use the canonical transaction/mutation context, not a parallel raw
  storage path. Test configured MCP ingress for unsupported DML, no writes,
  and truthful result/`affected_count`; if DML is enabled, additionally test
  commit, rollback, atomic partial failure, missing targets, backend errors,
  and cancellation.

- [ ] **SVR-MCP-AUDIT-COMP-01: Attach the host audit provider to MCP**
  (Target: v2.5.0). Production MCP construction currently does not attach its
  supported audit logger, and absent-provider logging silently discards
  selected result events. Compose the host-owned logger or return an explicit
  audit-unavailable outcome for operations that require it; do not silently
  continue as though the event was recorded. Test configured ingress for
  query, approval, denial, expiry, and provider-failure paths, asserting the
  expected audit event or the documented degraded outcome.

- [~] **SVR-MCP-PROMPT-01: Make prompt schemas and handlers transport-consistent**
  (Target: Q1 2027). `registerDefaultPrompts` stores JSON-Schema objects.
  `handlePromptsList` returns those objects unchanged, and the stdio, SSE and
  standalone WebSocket callback installed by `McpServer::start` calls
  `handleRequest` directly. HTTP and HTTP-hosted WebSocket ingress instead
  calls `handleProtocolRequest`, which converts object properties into prompt
  argument descriptors (`name`, optional `description`, `required`). Thus
  `prompts/list` has different argument shapes by transport. `prompts/get`
  checks only that arguments are an object and passes them through without
  checking the registered schema. The advertised `simple_query.limit` is an
  integer, while the protocol descriptor does not communicate that type and
  prompt arguments arrive as strings; `promptSimpleQuery` reads `limit` as an
  integer. `complex_query` and `entity_operation` also return fixed prompt
  text without using their declared arguments.
  Store a canonical prompt-argument contract and serialize it identically
  across transports. Define string-to-domain parsing and validation for
  arguments such as `limit`, then either use each declared argument or remove
  it from the advertised contract. Add cross-transport list parity tests,
  required/invalid argument tests and positive handler tests proving each
  advertised argument affects its prompt; retain generic errors without
  exposing supplied argument values.

- [~] **SVR-MCP-RES-01: Keep MCP resource metadata and read outcomes truthful**
  (Target: Q1 2027). `resourceMetadata` hardcodes `supported_operations`,
  including raw entity/index operations removed from network MCP; it does not
  derive the list from registered and authorized capabilities.
  Batch A removed the MCP-local `resourceSchema`; metadata explicitly
  contributes `schema://database` over the canonical operation and emits
  provider/denial errors as inner JSON. `handleResourcesRead` still wraps any
  handler JSON as a successful `resources/read` content result, and existing
  `MCPIntegrationTest.ResourceRead` assertions cover only the outer result.
  The published MCP API specification
  also shows `themisdb://.../schema` and `themisdb://.../stats`, while default
  registration uses `schema://database` and `stats://database`.
  HTTP `subscriptions/listen` validates `notifications.resourceSubscriptions`
  as an array of strings but omits it from the accepted filter; its stream
  emits registry-level `notifications/resources/list_changed` only. There is
  no per-URI update path or `resources/subscribe` dispatch. A request using
  only this field is acknowledged with an empty filter and keeps a bounded
  stream slot active in the 250 ms revision-poll loop without producing events.
  Reconcile the URI contract and documentation, reject unsupported or empty
  effective subscription filters before reserving a stream slot, and derive
  capability metadata from the active authorized registry or remove it.
  Distinguish provider failure from valid empty content. Reject nonempty
  resource subscriptions until per-resource updates are supported, or
  implement and advertise that capability consistently. Verify schema access
  through the existing metadata-authorization P0, and test actual contents,
  unavailable providers, denied reads, URI parity and subscription
  acknowledgments/events.

  Batch B1 likewise moved `stats://database` into metadata-owned explicit
  registration and now uses a typed statistics operation. No generic resource
  fallback remains, but E2E evidence for stats/index registration, exact
  authorization, unavailable and revocation semantics is still pending.

- [ ] **SVR-MCP-CAP-01: Align MCP handshake and capabilities across transports**
  (Target: Q1 2027). `handleInitialize` returns hardcoded protocol version
  `2024-11-05` and reports tools/resources/prompts `listChanged` as false;
  `handleRequest("server/discover")` returns empty capability objects.
  The stateless `handleProtocolRequest` contract rejects `initialize`, while
  HTTP `server/discover` post-processes the same base response to advertise all
  three `listChanged` capabilities. The published MCP API specification
  documents `initialize` for stdio and WebSocket without distinguishing these
  ingress contracts. Existing integration coverage checks only that direct
  initialize returns capabilities; the network test checks the HTTP discover
  shape, but no test pins legacy-vs-stateless behavior or cross-transport
  parity. Define and document the supported handshake and effective
  capabilities per ingress, derive protocol versions from one source, and
  make advertised list-change support match notifications each transport can
  actually deliver. Update the API specification with current behavior and
  provenance metadata; test initialize/discover, capability values and
  notifications over stdio, standalone transports, HTTP/SSE and hosted
  WebSocket without claiming unsupported interoperability.

- [ ] **SVR-MCP-PAGE-01: Bound and paginate MCP registry listings**
  (Target: Q2 2027). `tools/list`, `resources/list` and `prompts/list` ignore
  their params, return each entire `unordered_map` and provide no `nextCursor`;
  there is no configured registration ceiling on the public register methods.
  Each handler constructs all JSON entries while holding `registry_mutex_`, so
  serialization work and registration blocking grow with registry size. MCP
  defines optional opaque-cursor pagination for these list operations and
  recommends stable cursors and `-32602` for invalid cursors.
  ([specification](https://modelcontextprotocol.io/specification/2026-07-28/server/utilities/pagination)).
  Add a documented bounded page size and opaque continuation cursor, define
  snapshot behavior when registrations change between pages, and reject
  malformed/expired cursors as invalid params. Test complete traversal without
  duplicates or omissions, cursor boundaries, concurrent registration churn,
  and parity across supported transports; measure list latency and registry
  lock hold time at representative registry sizes.

### Mid-term (6-12 months)
- [~] Passwordless WebAuthn/FIDO2 auth integration for admin and API scopes (Target: Q1 2027)
- [~] CPU- and memory-governed WASM execution hardening with stricter runtime policy envelopes (Target: Q1 2027)
- [~] Service-mesh policy sync hardening and failover behavior validation under partition scenarios (Target: Q1 2027)
- [ ] **SVR-MCP-EXT-01: Publish plugin and model management through MCP**
  (Target: Q1 2027). Source review found no default registrations for
  `plugin_list`, `plugin_load`, `plugin_unload`, `llm_model_list` or
  `llm_model_status`. The optional `McpServer::attachOrchestrator` registers
  only `llm_orchestrate` and `llm_list_modes`, and has no in-tree host call
  site; `HttpServer` creates `McpServer` and attaches the database but not an
  orchestrator. The roadmap's cited
  `tests/server/test_mcp_plugin_tools.cpp` is absent. Define which manager
  each operation controls (`plugins::PluginManager`,
  `themis::modules::ModuleLoader` or `llm::LLMPluginManager`) before
  registration; enforce admin authorization and artifact-admission policy
  independently. Add tests through configured MCP ingress for tool
  advertisement, denied/allowed scopes, missing managers, unknown resources,
  load/unload failures and successful state changes; assert no operation is
  performed on denial. Coordinate plugin behavior with
  [plugins](../plugins/ROADMAP.md) and model behavior with
  [llm](../llm/ROADMAP.md).
- [ ] **SVR-MCP-OPS-01: Publish operations and monitoring through MCP**
  (Target: Q1 2027). `McpServer::registerDefaultTools()` does not register
  `health_check`, `metrics_snapshot`, `shard_status`, `compaction_trigger` or
  `connection_pool_status`. `MonitoringApiHandler`, `HealthErrorService` and
  `ShardRepairApiHandler` exist as separate server/HTTP surfaces; no MCP
  binding was found. When HTTP auth is enabled, the shard-repair API uses
  `admin:sharding:read` for health and `admin:sharding:write` for mutations,
  not the proposed generic MCP `read`/`admin` scopes. Identify the owner and
  data contract for each operation; no direct provider is established for
  compaction or connection-pool status. Propagate trusted caller identity and
  authorize at MCP ingress, then test tool advertisement, denied calls with no
  side effects, provider-unavailable/error outcomes, response schemas and
  compaction rate/timeout behavior. The cited
  `tests/server/test_mcp_ops_tools.cpp` is absent; the proposed coverage is
  not execution evidence. See the
  [MCP extension plan](../../docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md).
- [ ] **SVR-MCP-UPD-01: Define and publish update lifecycle operations through MCP**
  (Target: Q1 2027). No `update_list_pending`, `update_apply` or
  `update_rollback` tool is registered in the inspected MCP defaults.
  `UpdateApiHandler` is an HTTP adapter to `utils::UpdateChecker`: it exposes
  status, manual-check and configuration routes, not pending migrations or
  applying/rolling them back. Bind each proposed operation to a stable
  `themis::updates` owner and specify whether it means software deployment,
  schema migration or update-checker configuration. Define trusted identity,
  admin authorization, artifact verification, rollback and failure outcomes
  at MCP ingress. Add configured-ingress tests for advertisement, denied
  calls with no effects, missing providers, verification failure, apply and
  rollback outcomes. The cited
  `tests/server/test_mcp_update_tools.cpp` is absent.
- [ ] **SVR-MCP-BKP-01: Expose backup lifecycle only after recovery guarantees**
  (Target: Q1-Q2 2027). No `backup_create`, `backup_list` or `backup_restore`
  tool is registered in the inspected MCP defaults; host-provided
  registrations remain possible. `BackupManager` and
  `CloudBackupCoordinator` exist, but the [storage roadmap](../storage/ROADMAP.md)
  still records unsafe restore cutover and incomplete chain/integrity
  guarantees, while the [sharding roadmap](../sharding/ROADMAP.md) records
  that cloud restore can report success without applying restored state.
  Do not publish restore until those domain contracts provide truthful,
  recoverable outcomes. A confirmation token is not authorization: bind a
  single-use, expiring approval to trusted principal, target backup and exact
  operation; define replay, concurrent consumption, cancellation and outcome
  semantics. Test configured MCP ingress, denied calls with no side effects,
  approval binding/reuse/expiry, provider failure, cancellation and persisted
  primary/index state. The proposed MCP test file is absent.
- [ ] **SVR-MCP-SEC-01: Publish security and audit capabilities through MCP**
  (Target: Q1-Q2 2027). `McpServer::registerDefaultTools()` registers none of
  `audit_log_query`, `permission_check`, `token_validate` or
  `security_scan_status`; the cited
  `tests/server/test_mcp_audit_tools.cpp` is absent.
  [`AuditApiHandler`](audit_api_handler.cpp) is an HTTP-side log reader. The
  [`handleAuditQuery` route](http_server.cpp) requires `audit:read` when auth is enabled,
  but the handler has no caller-context parameter and accepts a
  request-supplied `user` filter; it returns old/new values, IP, session and
  error fields. It reads and sorts the entire log before applying page
  boundaries; a missing log returns an empty result and malformed records are
  skipped, so callers cannot distinguish no events from unavailable or
  incomplete audit data. This does not implement the proposed current-caller
  RBAC filtering, data minimization or bounded paging.
  [`AuthMiddleware`](../../include/server/auth_middleware.h) has validation
  and scope APIs, but MCP [`ToolHandler`](mcp_server.cpp) receives JSON only.
  Establish trusted principal propagation and operation-specific
  authorization before exposing tools; constrain audit results to authorized
  scope and an explicit field allowlist, and report missing/partial audit data
  explicitly.
  Define `token_validate` so it cannot become an unrestricted token oracle
  and never returns or logs credential values. No source provider was found
  for `security_scan_status`. Add configured-ingress tests for caller
  isolation, denied calls, data redaction, invalid credentials, token
  non-disclosure, missing/malformed audit logs, bounded pagination and
  provider-unavailable outcomes. Establish a paging/performance baseline
  before setting a numeric latency gate.
- [ ] Complete implementation spec: docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md (Target: Q4 2026 — done)

## Implementation Phases

### Phase 1: Security and Access Hardening
- [x] Complete route-by-route auth gate audit for privileged server endpoints — frozen API contract: `include/server/server_api_contract.h` (§2 Auth Gate Contract, §6 Error Taxonomy, §8 Threading Guarantees) (Target: Q2 2026)
- [x] Close remaining scanner-confirmed high-severity auth/logging findings with regression tests — `include/server/server_api_contract.h` documents all 12+ error classes and fail-closed semantics; SCH-01..SCH-20 regression tests in `tests/server/test_server_contract_hardening_focused.cpp` (Target: Q2 2026)

### Phase 2: Protocol and Gateway Hardening
- [~] Improve HTTP/3 production behavior under migration/retransmit stress (Target: Q4 2026)
  — SH3-01..SH3-12 in `tests/server/test_server_http3_stress_focused.cpp`; benchmarks SVR-H3-01..SVR-H3-02 in `benchmarks/server/bench_server_http3_gates.cpp`
- The prior standalone-gateway resilience test expansion (SGR-01..SGR-12 in
  `tests/server/test_server_gateway_resilience_focused.cpp`) is superseded by
  [SVR-APIGATEWAY-REMOVE-01](#in-progress); its existing tests are cleanup
  scope there, not a separate compatibility/hardening deliverable.

### Phase 3: Validation and Contract Governance
- [~] Strengthen OpenAPI/JSON-Schema drift detection for handler registration changes (Target: Q4 2026)
  — `captureSpecSnapshot()` + `detectDrift()` + `DriftReport` in `include/server/openapi_route_registry.h`; SOD-01..SOD-08 in `tests/server/test_server_openapi_drift_focused.cpp`
- [~] Add stricter backward-compat checks for gRPC and REST versioning contracts (Target: Q4 2026)
  — `CompatPolicy` + `CompatChecker` + `SchemaFieldDescriptor` in `include/server/api_version.h`; SCC-01..SCC-07 in `tests/server/test_server_compat_contract_focused.cpp`
### Phase 4: Tests and Reliability Gates
- [x] Expand integration and soak coverage for mixed protocol traffic (HTTP/gRPC/WebSocket/MQTT) — 20 deterministic GTest cases SCH-01..SCH-20 in `tests/server/test_server_contract_hardening_focused.cpp` covering auth, retry, timeout, rate-limit, and protocol contracts (Target: Q4 2026)
- [x] Add deterministic fault-injection tests for distributed rate-limit and fallback behavior — SCH-15 (distributed backend fail-closed), SCH-17..SCH-20 (protocol/quorum fault injection) in `tests/server/test_server_contract_hardening_focused.cpp` (Target: Q4 2026)

### Phase 5: Performance and Operational Hardening
- [x] P5-S01: Wire-protocol retry with exponential backoff (2-3 retries + budget cap + jitter) — Completed Q3 2026
- [x] P5-S02: HTTP timeout patterns + graceful shutdown drain semantics — HTTP request drain completed Q3 2026; process-owned worker/storage ordering remains open under [SVR-LIFE-01](#process-worker-and-storage-shutdown)
- [x] Re-baseline server latency/throughput gates with production-like payload mixes — 8 release-gate benchmarks SVR-01..SVR-08 delivered in `benchmarks/server/bench_server_hotpaths.cpp` (Target: Q1 2027)
- [~] Add adaptive tuning recommendations for queue/backpressure settings by deployment profile (Target: Q1 2027)

### Phase 1: Top-Risk Module Hardening (Retry/Timeout/Graceful-Shutdown/Recovery)
- [x] Implemented Consistent Retry Semantics (Target: Q3 2026)
  - SRV-01..08: Retry exhaustion & backoff scenarios (8 tests) ✓
  - SRV-01: Retry exhaustion when max_retries exceeded
  - SRV-02: Immediate success (no backoff)
  - SRV-03: Recovery on second attempt
  - SRV-04: Exponential backoff validation
  - SRV-05: Global budget timeout enforcement
  - SRV-06: Zero-latency success path
  - SRV-07: Fatal error fails fast (no retry)
  - SRV-08: Transient→Fatal mixed error codes
- [x] Implemented Graceful Shutdown & In-Flight Cleanup (Target: Q3 2026)
  - SRV-09..16: Timeout edge cases (pre/at/post deadline) (8 tests) ✓
  - SRV-17..24: Graceful shutdown ordering (drain, timeout, health checks) (8 tests) ✓
  - SRV-09: Pre-deadline completion
  - SRV-10: Exact deadline boundary
  - SRV-11: Post-deadline timeout detection
  - SRV-12: Zero-budget immediate fail
  - SRV-13: Large timeout remote future
  - SRV-14: Retry with cumulative budget
  - SRV-15: Cancellation early return
  - SRV-16: Timer-driven context deadline
  - SRV-17: Phase ordering (Idle→Draining)
  - SRV-18: Phase ordering (Draining→Complete)
  - SRV-19: Phase ordering (Complete→Done)
  - SRV-20: Clean drain (no active requests)
  - SRV-21: Drain with pending requests
  - SRV-22: Forced close on timeout
  - SRV-23: Pre-shutdown health checks
  - SRV-24: Shutdown phase transition logging
- [x] Wave-7 Regression Validation (Target: Q3 2026)
  - Verified latency gates hold (read p99≤200µs, write≥80k ops/s)
  - No performance regressions from retry/timeout logic
- [x] Created 39 Focused Tests (Target: Q3 2026)
  - SRV-01..08: Retry exhaustion & backoff (8 tests)
  - SRV-09..16: Timeout edge cases (8 tests)
  - SRV-17..24: Graceful shutdown ordering (8 tests)
  - SRV-25..31: Fault-recovery scenarios (7 tests) ✓
  - SRV-32..39: Chaos/failure injection (8 tests) ✓
  - SRV-25: Transient error recovery
  - SRV-26: Permanent error no recovery
  - SRV-27: Circuit breaker open
  - SRV-28: Circuit breaker half-open probe
  - SRV-29: Connection pool reset after recovery
  - SRV-30: Request timeout then recovery
  - SRV-31: Idempotent recovery retry
  - SRV-32: Connection failure injection
  - SRV-33: Latency injection (request slowdown)
  - SRV-34: Connection pool exhaustion
  - SRV-35: Request cancellation under chaos
  - SRV-36: Timeout under high load
  - SRV-37: Partial message loss
  - SRV-38: Quiescent shutdown under chaos
  - SRV-39: Recovery stabilization (eventual consistency)
  - All tests: Use themis_register_module_focused_test(), tier unit, timeout 120s
  - Registered with label: `release_critical;server;phase1`
- [x] Phase 1 Exit Criteria (2026-08-31)
  - 0 new CRITICAL findings in CodeQL
  - 39 focused tests created and passing
  - Wave-7 gates remain PASS (no regressions)
  - Retry/timeout exception-safety audits complete with documented contracts
  - Module-level ROADMAP.md updated with closure status

### Phase 6: Documentation and Release Readiness
- [x] Keep server developer docs aligned with source and routing behavior after each hardening wave — `include/server/server_api_contract.h` freezes all handler registration, auth gate, retry/timeout/backpressure, error taxonomy, lifecycle/ownership, and threading contracts for v1.x (Target: Q2 2026)
- [x] Ensure completed roadmap items are moved only to CHANGELOG and not retained in roadmap history blocks — server ROADMAP Phase 1, Phase 4, Phase 5 checkboxes updated with evidence references (Target: ongoing)

## Wave 9 Block 1 — gRPC Core Service Layer (2026-08-26)

- [x] **W9-1** Create RPC — `db_->put(collection:key, data)` wired; optional TxnManager session (`transaction_id` → `stoull`) for transactional writes; returns `CreateResponse.key` + timestamp
- [x] **W9-2** Read RPC — `db_->get(collection:key)` wired; `ReadResponse.document` populated; 404 on miss
- [x] **W9-3** Update / Delete / Scan RPCs — Update: `create_if_missing` guard + `db_->put()`; Delete: `db_->del()`; ScanCollection: `db_->scanPrefix(collection + ":")` streams `ScanResult` rows via `grpc::ServerWriter`
- [x] **W9-4** Batch RPCs (BatchCreate / BatchRead / BatchUpdate / BatchDelete) — iterate documents/keys, apply each, count successes; GetStatus returns version + uptime
- [x] **W9-5** Transaction RPCs — BeginTransaction/CommitTransaction/RollbackTransaction wired to `TransactionManager::beginTransaction()` / `commitTransaction()` / `rollbackTransaction()` with proto→`themis::IsolationLevel` mapping
- [x] **W9-6** AQL RPCs (ExecuteAQL + StreamQuery) — forwarded to `aql_engine_->execute(query)` with null-check returning gRPC UNIMPLEMENTED when no engine is wired; `AQLEngine` type alias resolved to `themis::IQueryEngine` in header
- [x] Tests — `tests/server/test_grpc_core_service.cpp` — 16 always-on source/API tests (GCS-01..GCS-16) + 13 full RPC tests under `THEMIS_HAS_CORE_GRPC` guard (GCS-17..GCS-29)
- [x] CMake — `THEMIS_HAS_CORE_GRPC` compile definition added to `themis_core` (PUBLIC) and `themis_server` (PRIVATE) in `cmake/CMakeLists.txt`; `test_grpc_core_service` registered in `tests/CMakeLists.txt` (W10-B, 2026-08-27)
- Resolved: `src/STUB_INVENTORY.md` entries for `server/themis_core_grpc_service.cpp` marked complete; `src/server/MODULE_GAPS.md` UNIMPLEMENTED grpc items closed

## Production Readiness Checklist
- Status: Tracking in progress (last validated 2026-08-17)
- Nachweise: Integration tests, focused protocol tests, and security regression suites
- Hinweis: Abgeschlossene Arbeit wird ausschliesslich in CHANGELOG dokumentiert.
- Validation Summary: Issue #5622 module evidence validation complete; 9 test cases (100% pass rate) in module_server_test_server_activation_profile_focused
- [x] API contracts frozen and documented for all HTTP/gRPC/WebSocket/MQTT entry points — `include/server/server_api_contract.h`
- [x] Phase 1 Security/Auth Hardening complete — frozen API contract (`include/server/server_api_contract.h` §2 Auth Gate Contract, §6 Error Taxonomy, §8 Threading Guarantees); all 12+ error classes documented with fail-closed semantics
- [x] SCH-01..SCH-20 regression test suite passing — `tests/server/test_server_contract_hardening_focused.cpp`; covers auth, retry, timeout, rate-limit, and protocol contracts
- [x] Phase 4 contract hardening test suite complete — 20 deterministic GTest cases (auth, retry, timeout, rate-limit, protocol fault injection) in `tests/server/test_server_contract_hardening_focused.cpp`
- [x] Phase 5 wire-protocol retry complete (P5-S01) — exponential-backoff retry with configurable budget/jitter; 16 WSR tests pass in `tests/server/test_server_phase5_hardening.cpp`
- [x] Phase 5 HTTP timeout and graceful-shutdown complete (P5-S02) — deadline enforcement, kRunning→kDraining→kStopped drain semantics; 12 HST tests pass in `tests/server/test_server_phase5_hardening.cpp`
- [x] 39 focused SRV-01..SRV-39 tests complete and registered as `release_critical;server;phase1`
- [x] 8 benchmark release gates SVR-01..SVR-08 delivered — `benchmarks/server/bench_server_hotpaths.cpp`; Wave-7 latency baselines (read p99≤200µs, write≥80k ops/s) hold with no regressions from retry/timeout logic
- [x] Voice API Bearer-Token JWT/OIDC validation complete — JWT signature, expiry, issuer, audience, and JTI revocation; fail-closed on any validation failure
- [ ] GA evidence bundling and release certification are accepted — the Batch C
  bundle documents retry/timeout/shutdown scope in
  `docs/governance/GA_PROMOTION_SIGN_OFF.md`, but it is historical/bounded and
  does not establish current GA status or human release sign-off.
- [~] Bounded audit evidence consumption is source-complete for strict Wave-C
  fixtures: the final focused security suite passed 15 cases and the focused
  integrity/export suite passed 18 cases on
  `F:\CopilotSessionBuilds\ThemisDB`; the final security review reports no
  findings (2026-12-31). On the final checked-out source,
  `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
  2317.10 seconds on that build path, completing the bounded focused evidence.
  The full server focused build still has 74 unrelated unresolved link symbols;
  earlier retained **1/1 readiness evidence** therefore remains precursor
  evidence, not a final-source full-server acceptance. Human release sign-off
  and the server full focused unrelated link qualification remain open; see
  [the evidence contract manifest](../../audit/evidence/security_release_evidence_contract_manifest.md).
- [x] Phase 6 documentation aligned — `include/server/server_api_contract.h` freezes all handler registration, auth gate, retry/timeout/backpressure, error taxonomy, lifecycle/ownership, and threading contracts
- [x] noexcept build-blocker cleanup complete (2026-08-17) — A-5 ThreadSanitizer cleanup pass resolved all remaining noexcept-related build blockers
- [x] Agent Skills HTTP entity-read slice is E2E gated — startup/key fail-closed, exact scope/route/tenant policy, bounded delegated read/shape, encrypted append-only governance commit, no-store response, shutdown and RocksDB reopen evidence in `tests/server/test_excerpt_entity_repository.cpp`
- [~] Agent Skills server readiness is intentionally limited to the admitted entity-read family; cancellation, atomic external-policy revocation, publication reconciliation, retained-data operations, and all other data-tool families remain follow-up gates.

## Known Issues and Limitations
- Plugin-based adapter loading still requires roadmap delivery.
- Some advanced protocol features require additional soak/fault-injection validation before hard SLA commitments.
- Cross-node consistency for globally distributed rate limits needs further hardening evidence.
- Agent Skills synchronous providers do not implement forced cancellation, and client delivery is outside the committed governance transaction; accepted readiness therefore claims no publication exactly-once guarantee.

## Breaking Changes
- REST versioning remains path-based and backward-compatible for v1 clients.
- gRPC schema evolution remains additive-only for active major lines.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `server`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027)
  - Delivered: `tests/server/test_server_highcardinality_stress.cpp` (SRV-STRESS-01..03: 10k-route routing, concurrent rate-limit, WASM sandbox load)
  - Delivered: `benchmarks/server/bench_server_dedicated_gates.cpp` (SRV-BM-01..04: route-dispatch p95, rate-limit check p95, WASM invoke p99, auth-token validate p95)
- [ ] Contribute to or validate release-profile long-duration soak coverage
  (Target: Q1 2027). `tests/integration/test_server_lifecycle_soak.cpp`
  defines SRV-SOAK-01..03, but no current long-duration release evidence closes
  this gate.
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_SERVER_CORE.md` (5 scenarios: plugin load failure, rate-limit bypass, WASM OOM, auth unavailability, GraphQL schema conflict)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [~] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [ ] Benchmark-backed p95/p99 baselines are accepted on representative
  target hardware for the release profile (Target: Q1 2027).
  `benchmarks/server/bench_server_dedicated_gates.cpp` defines SRV-BM-01..04;
  source/registration alone is not the required cross-platform hardware
  baseline.
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_SERVER_CORE.md`
