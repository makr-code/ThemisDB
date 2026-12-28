---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Modules and APIs

Datum: 2026-12-27
Status: Active

## LLM partial-offload evidence boundary (2026-12-27)

- The retained
  [`LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md`](../../ai_working/LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md)
  establishes a measured, pinned llama.cpp/Vulkan backend result for the
  8–16 GB partial-offload profile only: a Qwen3 Coder 30B A3B Instruct Q4_K_M
  artifact, 20 GPU layers on an RTX 3060 12 GiB, successful 8K/32K smoke runs
  and a 30-minute mixed 8K run with 137/137 HTTP 200 responses and no
  OOM/error matches.
- This is backend evidence, not product-complete or release-qualified ThemisDB
  behavior. The `LLMPluginManager`/server E2E, quality, production placement
  verification remains open. On 12 GB Vulkan, 256K is operational only with
  explicitly configured host KV and is not performance-qualified; GPU-only KV
  is infeasible. Clean CMake build gates remain open.
- The 24 GB discrete-GPU and 48 GB unified-memory profiles remain open; do not
  transfer the 12 GB Vulkan measurement to either profile.

## Batch B1 MCP read composition (2026-12-24)

- Metadata now owns explicit MCP contributions for `get_stats` and
  `stats://database` through `MetadataStatsReadOperation`; index owns
  `list_indexes` through `IndexListReadOperation`.
- The composition root shares one database, `SchemaManager`, and
  `SecondaryIndexManager`. MCP attachment no longer constructs a secondary
  index manager. Graph/query manager ownership is outside B1.
- The operations are typed and synchronous, require exact
  `READ_STATISTICS` or `READ_SCHEMA`, and preserve unavailable and denied
  outcomes. Network credential revalidation still runs before dispatch; no
  fallback, alternate handler, or local index-manager path is introduced.
- On 2026-12-24, the clean isolated B1 run passed all three focused targets:
  metadata operation, index-list operation, and MCP E2E. The E2E verified
  shared host-manager identity, discovery, JSON compatibility, missing
  providers, exact grants and stale/denied zero-provider invocation. This is
  focused evidence, not sustained-load or deployment qualification.

## Batch B2 MCP entity-read composition (2026-12-25)

- `get_entity` is now an explicit server/entity endpoint contribution over the
  one `main_server`-owned `TenantEntityOperationService`. `HttpServer` injects
  and publishes the same service identity; `McpServer` no longer owns a
  transport-local implementation or default registration.
- The external tool schema and success/error JSON are preserved. The endpoint
  accepts only collection/key arguments and obtains principal, tenant and
  credential revision exclusively from authenticated MCP transport context.
  Missing providers, denied/stale credentials, invalid input, absence, storage
  failure and oversized results remain explicit; no raw RocksDB fallback,
  compatibility route or dual handler exists.
- Network MCP continues to suppress raw entity mutations and index mutations,
  but no longer unregisters canonical `get_entity`.
- On 2026-12-25, the clean isolated F: build linked `themis_server`; the new
  endpoint registry/dispatch CTest and focused entity-operation CTest passed.
  Direct real-network tests passed HTTP/WebSocket discovery, read success,
  exact-collection denial and missing-provider behavior. This is focused
  evidence, not sustained-load or deployment qualification.

## Batch B3 MCP graph-node read composition (2026-12-25)

- `kg_node_properties` is now an explicit graph-owned MCP endpoint contribution.
  `HttpServer` publishes it with the exact same host-owned
  `TenantEntityOperationService` used by Batch B2; no second service is
  constructed.
- The external tool schema and found/missing/error JSON are preserved.
  Principal, tenant and credential revision come only from
  `McpServer::currentMcpTrustedContext()`. Missing/invalid/denied/stale,
  oversized and storage outcomes are explicit before any possible raw or query
  fallback, and no fallback exists.
- `kg_neighbours` and `kg_shortest_path` remain transport-local and outside the
  batch. Network discovery and HTTP/WebSocket publication are explicitly
  covered by focused tests. On 2026-12-25, the isolated F: build linked
  `themis_server`; focused endpoint/shared-service CTests and the 72-case MCP
  network CTest passed. This is focused evidence, not sustained-load or
  deployment qualification.

## Batch B4 MCP schema-validation composition (2026-12-25)

- `schema_validate` is now an explicit metadata endpoint contribution over
  `SchemaValidationOperation`. The operation composes over the one host-owned
  canonical `SchemaReadOperation`, reusing the existing `SchemaManager` and
  `IMetadataSecurityProvider` identities; `McpServer` no longer registers or
  implements the tool.
- The external input schema and completed `{valid,errors,validation_scope}`
  result shape are preserved. Required/nullability plus declared `string`,
  `integer`, `double`, `boolean`, `vector`, `binary`, and `null` JSON types are
  checked. Unknown declarations fail as unsupported type; invalid input,
  forbidden, stale, unavailable provider and missing-table outcomes remain
  explicit.
- Network publication is explicit. Exact `READ_SCHEMA` on the collection is
  checked before schema access, and principal, tenant and credential revision
  are copied only from authenticated MCP trusted context. In the 2026-12-25
  isolated F: Debug build, production `themis_server` linked and the focused
  operation, endpoint registry, and full MCP network CTests passed, including
  real HTTP/WebSocket validation, denial/stale, missing-provider and
  unsupported-type cases. This is focused evidence only.

## Batch B5 MCP host-owned query provider (2026-12-25)

- `main_server` creates one `QueryEngine` only when gRPC or MCP requires it,
  using the exact process-owned database, secondary-index, graph-index and
  vector-index managers. gRPC and MCP consume that same shared identity.
- `HttpServer::Config::query_engine` carries the identity into
  `McpServer::attachQueryEngine()`. `attachDatabase()` now performs only
  database/prompt attachment and invalidates any prior provider;
  `attachSecondaryIndexManager()` retains the mutation dependency only.
- The obsolete graph-storage-selecting database overload and MCP-local graph
  manager/query engine are removed. A missing provider is explicitly
  `QUERY_PROVIDER_UNAVAILABLE`; there is no default, raw-AQL, compatibility
  or second-provider path. The existing `query` tool implementation is not
  migrated in this batch. The isolated F: debug production server build
  succeeded; focused query/graph ownership tests and the complete MCP network
  CTest passed.

## Batch B6 canonical MCP query endpoint (2026-12-25)

- The public `query` tool is now a query-module endpoint over
  `QueryReadOperation`; `McpServer` neither registers nor implements it.
  `HttpServer` composes the operation from the exact host `QueryEngine`,
  `PolicyEngine` and database tenant identities.
- The operation alone owns AQL/SQL/Cypher normalization and transpilation,
  exact collection extraction and exact read grants, read-only safety,
  cancellation/deadline propagation and row/serialized-result limits. Trusted
  principal, tenant and credential revision are copied only from authenticated
  MCP context. Bind variables, DML and unsupported bounded query shapes fail
  explicitly; no alternate engine or empty-success path exists.
- The public discovery schema and successful response JSON are preserved.
  Focused operation and endpoint tests plus real HTTP/WebSocket success, denial
  and missing-provider network coverage establish the cutover; sustained-load
  qualification is outside that evidence.

## Batch B10 canonical MCP query explain (2026-12-26)

- `explain_query` is now a query-owned explicit endpoint over
  `QueryExplainOperation`; `McpServer` no longer registers or implements a
  local placeholder. The operation retains the exact host `QueryEngine`,
  `PolicyEngine`, credential provider and database tenant.
- AQL, SQL and Cypher use the same strict normalization/transpilation and exact
  collection extraction as `QueryReadOperation`. Every collection is
  authorized and policy-fenced before the operation's sole
  `explainAql(..., false)` planner call. The MCP credential is revalidated at
  transport and operation boundaries.
- The endpoint preserves `query` and optional `language` and publishes the
  real plan plus normalized language and applicable `transpiled_aql`.
  Query-input and serialized-plan byte limits and typed invalid, denied,
  unavailable/stale, stop, deadline and backend failures replace the empty
  zero-cost response. The synchronous planner is checked only before and after
  dispatch and is not claimed interruptible; `EXPLAIN ANALYZE` is absent.

## Curated module contexts

- [Provider/Consumer Wiring Gaps](../../src/PROVIDER_CONSUMER_WIRING_GAPS.md) — 16 source-backed cross-module wiring gaps with issue-ready acceptance packets.
- [Analytics module context](ANALYTICS.md) — runtime capabilities, AutoML artifact boundaries, lineage limits, and test evidence.
- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts.
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [LLM-L-Wiki context](LLM_L_WIKI.md) — documentation-only path, absent runtime contract, and approval gates.
- [Excerpt module context](EXCERPT.md) — product-side knowledge entities, Developer Wiki separation, implementation limits, and host boundary.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits.
- [Storage module context](STORAGE.md) — component boundaries, contract-vs-evidence gaps, and focused test/benchmark limits.
- [Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md) — runtime architecture, configuration, build/test boundaries, and scanner/Doxygen evidence limits.
- [Maintenance module context](MAINTENANCE.md) — runtime API boundaries, schedule CRUD churn enforcement, persistence behavior, and benchmark evidence status.
- [ai_working module context](AI_WORKING.md) — no runtime API; artifact lifecycle, structural checks, compactor failure behavior, test limits, and workflow evidence.
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.
- [Metadata module context](METADATA.md) — schema override lifecycle, failure outcomes, and evidence limits.

### Built-in gRPC query/search authorization

- Structured HTTP `POST /query` now validates the handler's actual `table`
  contract and supports complete optimized query semantics. Optimized key,
  entity and count execution retain equality predicates, range predicates,
  sort direction and limit; range-only requests no longer enter the
  equality-only sequential executor. A dedicated live HTTP CTest covers these
  return shapes and fails on schema or execution drift.
- The built-in `src/api/` service preserves verified bearer `data:read` checks,
  then requires an exact tenant/collection read grant before query execution.
  Its AQL RPCs currently accept only one static collection scan.
- `ExecuteAQL` and `StreamAQL` have authorized listener tests; the additive
  process test also exercises collection-bound `FullTextSearch` and
  sparse-only, dense-only, and combined `HybridSearch`. Denied collection
  requests are covered before query-provider execution.
- Sparse-only `HybridSearch` requires a wired AQL engine. Without one it
  returns `UNIMPLEMENTED`, even when a vector provider is present.
- `VectorSearch` now resolves only the exact authorized tenant/collection
  through the host-owned scoped registry; it never accepts a client index name
  and has no global fallback. Provider failures are `UNAVAILABLE` with no hits.
  `FilteredVectorSearch` uses that same exact resolver and passes a validated
  narrow comparator evaluator into manager-local evaluator-aware search. Its
  proto subset is conjunctive exact top-level `eq`/`ne`/ordered/`in` filtering;
  malformed and unsupported filters fail before provider resolution. Dense
  `HybridSearch` is implemented only for the same exact scoped reader plus
  optional exact-collection AQL. It performs deterministic key deduplication
  and rank fusion, supports dense-only and sparse-only requests, and fails
  closed on provider/AQL errors or malformed AQL result rows. Dense requests
  reject `fetch_docs=true`; multi-collection access and ANN production
  benchmark gates remain outside this bounded RPC slice.
  The manager-bound C++ API,
  `VectorIndexManager::initScoped()`, now uses length-prefixed `v2:vec:` keys,
  strict matching TVOWN v1, and manager-local cache/candidate generation. Its
  startup and rebuild validate one exact-prefix RocksDB snapshot before
  publication. It accepts plaintext `embedding` only and rejects encrypted,
  SQ8, and lossless-compression representation fields. It does not fence raw
  writers or other managers, provide migration/generation/backup guarantees,
  or replace gRPC scope authorization. The gRPC resolver reuses the same exact
  configured managers already owned by the host.
  The normal vector ingestion sink now requires explicit typed tenant and target-
  collection context and stores TVOWN v1 in the same vector entity using its
  actual logical PK. Never post-filter global ANN candidates or infer ownership
  from a key prefix.
  `src/index/detail/vector_ownership_schema.h` now defines a strict version-1
  binary tuple `(tenant_id, collection, logical_pk)` codec; it rejects absent/
  legacy values and unknown versions. The bounded filesystem workflow route
  now wires a configured vector sink and explicit host-supplied tenant/
  collection context through `IngestionManager`; connector-only use remains
  extraction-only, and other connectors and raw adapter invocations do not
  inherit this guarantee. `VectorIndexManager` add/update and manager-owned
  batch writes also compare TVOWN for the same key, rejecting malformed
  metadata, owner changes, ownership removal and adoption of an existing
  unowned record. This guard does not require ownership on an unowned first
  insert, authenticate the supplied owner, coordinate concurrent managers or
  raw writers, or scope reads, rebuild/restore, delete, cache or ANN candidate
  generation. Existing vectors are not migrated. Publication is
  non-transactional, and the unscoped gRPC physical key remains index name plus
  primary key. Concurrent manager/raw writes and separate source-row
  publication are not a collection-isolation boundary. External batches/MVCC,
  rotation, restore,
  rebuild, delete, and ANN candidate generation remain uncovered. Enabling
  vector RPCs still requires migration/rebuild across all writers, readers,
  persistence and ANN paths, with candidate-generation isolation proven before
  provider access. External transaction writes remain unavailable until
  commit-safe publication is established.
- [Scoped-vector search design](../../ai_working/GRPC_VECTOR_SCOPED_SEARCH_DESIGN.md) — implemented index-core slice and remaining host, migration, generation and recovery gates.
- This listener test does not establish tenant-isolated storage or TLS/mTLS.
  See the source-of-truth [API contract](../../src/api/API.md) and
  [API roadmap](../../src/api/ROADMAP.md).

### RESP3 architecture pilot

- The opt-in `RespServer` is a loopback-only RESP3 TCP pilot, not a
  Redis-compatible database mode. Its exact command inventory is `HELLO`,
  `AUTH`, `PING`, `GET`, and `QUIT`; unsupported commands fail without
  fallback to another transport.
- `main_server` composes one host-owned `TenantEntityOperationService` and an
  immutable exact command registry. `GET collection key` consumes only the
  middleware-issued principal, tenant and credential revision, then calls the
  canonical tenant-bound read; client arguments cannot select identity.
- The 2026-12-24 isolated RESP3 profile built
  `module_network_test_resp3_server_focused` and linked `themis_server`.
  `test_resp3_server_network_FocusedTests` passed 1/1, covering a real
  RocksDB-backed read, missing/denied outcomes, framing, pipelining,
  backpressure and shutdown. This is focused pilot evidence, not remote
  transport, TLS, Redis compatibility or production deployment evidence.
- The registered benchmark CTest and expectation postprocessor passed 3/3 on
  2026-12-24. All five mapped thresholds passed: parser 400 ns, registry
  36.6 ns, 64/4096-byte encoding 191/265 ns and loopback `PING` 88.150 µs.
  This is a focused single-process mean-time baseline, not p99, sustained-load,
  multi-client, remote/TLS or peak-memory evidence.

### MCP runtime and interoperability

- **Batch A canonical schema read (focused E2E passed).**
  `main_server` owns one `SchemaManager` and one
  `metadata::SchemaReadOperation`. Metadata explicitly contributes the
  preserved `GET /api/v1/schema`, MCP `get_schema`, and MCP
  `schema://database` registrations. MCP no longer constructs a local schema
  manager or implements this resource in its default local handlers. Trusted
  principal/tenant and exact `READ_SCHEMA` on `*` are required; missing
  providers and denied grants return explicit outcomes without an empty-schema
  or alternate-route fallback.
  - HTTP supplies a request deadline and credential commit-fence recheck
    before publication. Deadline and cancellation are checked before and after
    the canonical call; because `SchemaManager` is synchronous, neither can
    interrupt an in-flight source read.
  - MCP takes identity only from the trusted invocation context, while the
    current adapter supplies no deadline or stop token.
  - On 2026-12-24, `themis_server` linked; canonical-operation tests passed
    2/2, real HTTP/MCP E2E passed 7/7, metadata security passed 11/11, and the
    MCP network CTest passed. No shim, fallback or dual route exists. This is
    focused evidence, not sustained-load or deployment qualification.

- HTTP and custom WebSocket reject JSON numbers outside the parser's range
  with JSON-RPC parse errors; process probes verify SDK error decoding and
  subsequent requests over HTTP/HTTPS and WS/WSS.
- The custom `/mcp/ws` transport rejects binary frames with an asynchronous
  WebSocket close code 1003 and a five-second accept/close handshake timeout.
  The configured assembled-message cap defaults to 1 MiB; the process probe
  verifies oversized messages close with code 1009. Process tests verify
  HTTP/HTTPS health remains responsive while two clients leave the close
  handshake unanswered and that stalled peers are disconnected; focused
  WebSocket authorization and shutdown tests also pass.
- In the develop-based Windows worktree, subscription shutdown before stream
  start now waits for the HTTP header and acknowledgment before writing
  completion, subject to the existing deadline. Focused TCP lifecycle tests
  and the MCP network and pinned SDK HTTP/TLS startup tests passed in an
  incremental Release build with strict dependency checks, but with settings
  differing from the full `windows-release` preset. See `src/server/API.md`.
- On 2026-11-27, the current Windows Release worktree passed all four pinned
  SDK/process CTests: HTTP/TLS interoperability and HTTP/TLS server startup.
  The process probes use the minimal profile and development HSM override;
  broader SDK coverage and production-preset interoperability remain open.
- A separate 2026-11-27 process smoke started the Release binary with the
  `standard` server profile and no development overrides; `/health` returned
  200 and authenticated HTTP `server/discover` succeeded. The build was
  test-enabled, not the `windows-release-production` preset; standard-profile
  TLS/SDK matrix, sustained load, and release sign-off remain open.
- On 2026-11-28, the Windows Debug modular build passed all four pinned SDK
  interoperability and server-startup CTests over HTTP and TLS using the
  configured `mcp==2.3.0` and `websockets==15.0.1` environment. The probes use
  the minimal profile and development HSM override; they are not production-
  profile or release-sign-off evidence.
- A separate `windows-release`-based server build and SDK process probes over
  HTTP and TLS passed with MCP and Office enabled. Process probes also exercised
  custom WebSocket discovery, tool calls, notification response suppression,
  authentication and Origin rejection over WS/WSS, and WSS certificate and
  hostname rejection using a separate WebSocket client.
  Local dependencies and
  compiler caches were reused, the encrypted user-storage plugin was disabled,
  and the probes used a minimal profile, development HSM override and
  `--allow-degraded-build`; this is not unmodified-preset or production-startup
  evidence.
- `EntityApiHandler` now requires authenticated entity CRUD to carry a
  verified tenant matching the database's configured sole tenant and an exact
  `PolicyEngine` grant for `collection:<table>` plus `read`, `write`, or
  `delete`; empty native policies fail closed unless the configured OPA
  evaluator returns an explicit allow, and admin has no implicit bypass.
  Unauthenticated CRUD requires explicit trusted single-tenant mode.
  The developer Compose service opts in while publishing only on loopback.
  Authenticated `/v2/documents` remains denied because raw import keys do not
  identify a canonical collection. This is one tenant per database, not
  per-record multi-tenant isolation; existing unscoped rows are owned by the
  configured database tenant, and other query, MCP, RPC, and direct-storage
  paths require separate review before claiming database-wide isolation.
- The `HttpServer`-owned network MCP registry removes raw
  `put_entity`/`delete_entity` and `create_index`/`drop_index` at
  startup because they lack trusted tenant/collection authorization. Keep them
  disabled on network transports until canonical operations and delayed
  approval execution enforce trusted caller context. Canonical `get_entity`
  is separately contributed and uses the host-owned fenced entity operation.
- Idle MCP SSE subscriptions recheck token and policy state every five seconds
  on a bounded eight-worker pool, off socket I/O threads. Authorizer dependencies
  must support concurrent calls. Callback execution is not preemptible, so the
  interval is not a strict revocation deadline.
- MCP network authorization retains the normal scope/policy decision and
  security-event audit while skipping `requireAccess()`'s separate diagnostic
  token-validation audit record. The 64-slot TCP capacity/disconnect-reuse test
  starts clients in batches of eight, checks capacity rejection and slot reuse,
  and verifies active-stream token revocation within ten seconds. It passed
  with eight authorization workers; the serialized-worker baseline exceeded
  the revocation bound by 4,243 ms. A separate simultaneous
  64-client admission test passed all acknowledgments and capacity rejection
  for client 65. A 64-stream TCP shutdown test passed with all completion
  events and server stop under five seconds. The complete MCP TCP/TLS network
  fixture CTest `test_mcp_network_server_FocusedTests` passed twice in the
  current Windows Release worktree (212.26 s and 141.77 s). These fixture
  results are not production-profile or sustained-load evidence. On
  2026-11-28 the Debug modular CTest passed 33 cases with strict evidence;
  its two disabled SDK probe fixtures did not run in that CTest.
- Windows stdio output cancellation now retries `CancelSynchronousIo` within
  the 250-ms stop-wait window to cover the race before `WriteFile` begins. The
  focused network target rebuilt successfully; all four stdio frame/EOF CTests
  passed, and the full-pipe stop/restart CTest passed ten consecutive runs.
  This bounds `stop()` but does not guarantee cancellation of the synchronous
  write: the process-wide worker can remain blocked until stdout is writable or
  closed. ThemisDB's Logger and GPU diagnostic console sinks use stderr; stdio
  startup also reroutes stdout sinks on the active default spdlog logger while
  retaining non-console sinks. Direct stdout writes and previously held custom
  logger instances remain outside this isolation boundary. On 2026-11-28,
  all four stdio frame cases and the backpressure CTest passed in the Windows
  Debug modular build.
- HTTP and custom WebSocket MCP dispatch pass the principal returned by the
  successful network authorization decision into delayed operation approvals.
  Pending approvals, approval/denial responses and configured audit events
  distinguish the verified requester from the operator; MCP arguments cannot
  supply that identity. This adds attribution, not tenant isolation or proof
  that requester and approver are different humans.
- Built-in operational authentication logs redact raw credential/scope values
  and provider exception details. Authorization audit records use generic
  resource labels and sanitized outcomes, not raw credential/scope values.
  On 2026-11-28 the Windows Debug modular AuthMiddleware (70 cases), auth
  audit logger (43 cases), and MCP HTTP approval (2 cases) CTests passed with
  strict evidence enabled. Direct handler logging coverage remains open.
- `HttpServer` constructs the shared `AuditLogger` and `AuditApiHandler` with
  hardcoded settings; `config/compliance/audit/audit.yaml` is not loaded by
  this production path. The file's buffer, async-forwarding, retry, and
  rate-limit settings are not effective host policy. Logger construction
  failure is warning-only, so the server can continue without an audit logger.
- Audit producers synchronously serialize, optionally encrypt, sign, extend
  the hash chain and append the primary JSONL record before optional SIEM
  forwarding. There is no queue or async batching; `max_queued_events` caps
  lifetime `entry_count`, not queue depth. `logEvent` does not return
  persistence status. PKI signing failure is not retried and the record is
  still persisted with `signature.ok=false`. Encrypted-mode signatures cover
  SHA-256 of `iv || ciphertext || tag`, not timestamp/category/chain/signature
  metadata; plaintext mode signs serialized JSON.
- `ofstream::flush()` is not stable-storage durability; production fsync is
  disabled, and the enabled sync result is ignored. Chain-state and secondary
  stream errors are not reliably propagated. Optional SIEM delivery is
  synchronous best effort without a durable retry queue. The primary append
  and chain-state update are not one atomic crash transaction.
- The HTTP audit reader reads primary JSONL directly and does not verify chain
  state or signatures; a missing file is empty success and decryption failure
  produces a placeholder. Plaintext writes use `payload.data_b64`, while the
  reader handles encrypted `ciphertext_b64` or a legacy string, so plaintext
  mode is incompatible with that reader. `audit:read` authorization is
  conditional on auth/policy configuration and is not a filesystem boundary.
- Modular builds register focused and `soak` audit CTests, including
  concurrent/high-volume cases; registration is not execution evidence. No
  runtime tests were run in this source trace. See the [utils API contract](../../src/utils/API.md),
  [utils architecture](../../src/utils/ARCHITECTURE.md),
  [security architecture](../../src/security/ARCHITECTURE.md), and
  [audit test registration](../../tests/audit/CMakeLists.txt). This remains
  curated `ai_context` content; generated wiki artifacts were not synchronized.

#### MCP tool-group implementation status (2026-12-01)

- Group 1 is graph-owned: `kg_node_properties` uses the tenant entity service,
  while `kg_neighbours` and `kg_shortest_path` use
  `GraphTraversalOperation` over the exact host-owned `GraphIndexManager`,
  policy engine, authentication middleware and database tenant. Provider calls
  are `boundedBfs()` and `boundedShortestPath()`; no MCP tool-to-tool, AQL or
  post-truncation path remains. The planned `kg_subgraph` remains absent. See
  [SVR-MCP-GRAPH-01](../../src/server/ROADMAP.md#short-term-3-6-months).
  `kg_node_properties` has a separate graph-owned canonical read path and does
  not use raw or AQL fallback.
- Group 2 tools are registered but have no successful default retrieval path:
  semantic search passes bindings rejected by `toolQuery` (or fails without
  LLM support), so hybrid and RAG fail through their semantic dependency.
  Hybrid uses `CONTAINS` with a constant score rather than BM25; RAG does not
  call a reranker, and vector-index status is hardcoded `ready`. The 19 search
  unit cases are local calculations/JSON fixtures, not handler tests. See
  [SVR-MCP-VECTOR-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Cross-cutting dispatch currently advertises each `inputSchema` but does not
  validate tool arguments against it: only the top-level object shape is
  checked before calling the handler. Tests verify that shape and schema
  advertisement, not required/type/range constraints. See
  [SVR-MCP-TOOL-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Prompt argument schemas are transport-inconsistent: stdio/SSE/standalone
  WebSocket use `handleRequest`, while HTTP and HTTP-hosted WebSocket convert
  registered JSON-Schema objects into prompt descriptors. `prompts/get` does
  not validate declarations; `simple_query.limit` is integer-typed internally
  although prompt arguments are strings, and two other default prompts ignore
  their declared arguments. See
  [SVR-MCP-PROMPT-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Default MCP resource metadata lists raw operations removed from network MCP;
  resource reads wrap error-shaped schema output as successful content, and
  documented schema/stats URIs differ from registered URIs. The schema
  resource must share the HTTP metadata-authorization contract. See
  [SVR-MCP-RES-01](../../src/server/ROADMAP.md#short-term-3-6-months) and the
  server schema-authorization P0.
- MCP handshake capabilities differ across adapters: legacy `initialize`
  hardcodes protocol version `2024-11-05` and disables list-change flags;
  stateless dispatch rejects `initialize`; HTTP discovery advertises three
  list-change capabilities not present in the base discovery response. Tests
  do not pin cross-transport behavior, and the API specification describes
  initialize without this distinction. See
  [SVR-MCP-CAP-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- MCP `tools/list`, `resources/list` and `prompts/list` ignore cursor params,
  return whole registries without `nextCursor`, and construct responses under
  the shared registry mutex. There is no configured registration ceiling, so
  response allocation and registration blocking scale with registry growth.
  See [SVR-MCP-PAGE-01](../../src/server/ROADMAP.md#short-term-3-6-months) and
  the [MCP pagination contract](https://modelcontextprotocol.io/specification/2026-07-28/server/utilities/pagination).
- The base MCP `query` handler invokes `executeAql()` without request
  cancellation or `QueryResourceLimits`, returns full results, and the common
  tool dispatcher serializes them into text before outer JSON encoding. The
  query-limit helper checks after execution returns, so it alone does not bound
  backend work or peak result memory. See
  [SVR-MCP-QUERY-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Production MCP now shares the host-owned database, schema provider and
  secondary-index manager for the Batch A/B1 schema/statistics/index read
  slices. Batch B5 also injects the one host query engine; MCP creates no local
  graph/query dependency. It still supplies no transaction/mutation context
  and does not attach its supported audit logger. Keep the network tool
  query-only with explicit DML rejection until
  canonical mutation wiring exists; audit-dependent operations must report
  provider absence rather than silently dropping events. See the MCP
  composition, DML, and audit tasks in
  [`src/server/ROADMAP.md`](../../src/server/ROADMAP.md). This manual note
  postdates the full-sync inventory in `WIKI_STATUS.json`.
- Group 3 plugin/model management tools are absent from default registration.
  `attachOrchestrator` adds only `llm_orchestrate` and `llm_list_modes`, has no
  inspected host call site, and the proposed MCP test file is absent. See
  [SVR-MCP-EXT-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 4 operations/monitoring tools are absent. HTTP monitoring, health and
  shard-repair surfaces are not MCP providers; proposed generic scopes do not
  match shard-repair scopes, and the planned test file is absent. See
  [SVR-MCP-OPS-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 5 update and backup tools are absent. `UpdateApiHandler` serves
  `UpdateChecker` status/check/configuration, not migration apply/rollback;
  storage and sharding restore-safety gates remain open. See
  [SVR-MCP-UPD-01 and SVR-MCP-BKP-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 6 audit/security tools are absent. The HTTP audit route does not bind
  request filters to caller identity, returns sensitive fields and reads the
  full log before paging; MCP handlers receive JSON, not trusted caller
  context. The proposed MCP audit test file and a `security_scan_status`
  provider are absent. See
  [SVR-MCP-SEC-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 7 schema/query-plan tools are registered but schema diff and validation
  remain bounded implementation slices: diff is persisted-history based rather
  than a universal schema-comparison engine, and validation admits the supported
  declared JSON types. MCP `explain_query` is a real query-owned AQL planner
  contribution with SQL/Cypher transpilation, exact collection authorization,
  credential revalidation and bounded publication; it is not an execution or
  EXPLAIN ANALYZE path. See
  [SVR-MCP-SCHEMA-01](../../src/server/ROADMAP.md#short-term-3-6-months).


## include/acceleration/ai_hardware_dispatcher.h
- Kategorie: modules_and_api
- Hash: `1a689a83e86cb675`
- Titel: (binary or unreadable)

## include/acceleration/batch_validator.h
- Kategorie: modules_and_api
- Hash: `55efab38ef468cf7`
- Titel: (binary or unreadable)

## include/acceleration/break_even_validator.h
- Kategorie: modules_and_api
- Hash: `50fb6d0e555a21cf`
- Titel: (binary or unreadable)

## include/acceleration/compute_backend.h
- Kategorie: modules_and_api
- Hash: `5ff2ba20ae8a3aed`
- Titel: (binary or unreadable)

## include/acceleration/compute_future.h
- Kategorie: modules_and_api
- Hash: `eafdc8fd81b007c6`
- Titel: (binary or unreadable)

## include/acceleration/compute_graph.h
- Kategorie: modules_and_api
- Hash: `e97a1a68c4a61ee8`
- Titel: (binary or unreadable)

## include/acceleration/cpu_backend.h
- Kategorie: modules_and_api
- Hash: `989b540fc9d84f03`
- Titel: (binary or unreadable)

## include/acceleration/cuda_backend.h
- Kategorie: modules_and_api
- Hash: `e17c1f5159d5f551`
- Titel: (binary or unreadable)

## include/acceleration/device_manager.h
- Kategorie: modules_and_api
- Hash: `cf1580b0e35c0489`
- Titel: (binary or unreadable)

## include/acceleration/error_codes.h
- Kategorie: modules_and_api
- Hash: `ca96dc5e6789dd4d`
- Titel: (binary or unreadable)

## include/acceleration/error_context.h
- Kategorie: modules_and_api
- Hash: `c81193b4ff3bbfb4`
- Titel: (binary or unreadable)

## include/acceleration/faiss_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `aa540c54d4b05d73`
- Titel: (binary or unreadable)

## include/acceleration/fp16_vector_kernels.h
- Kategorie: modules_and_api
- Hash: `ea6049fe6eed8ea6`
- Titel: (binary or unreadable)

## include/acceleration/geo_acceleration_bridge.h
- Kategorie: modules_and_api
- Hash: `3fa350950dde91c3`
- Titel: (binary or unreadable)

## include/acceleration/graph_kernel_classification.h
- Kategorie: modules_and_api
- Hash: `feda34dbfecf9d8b`
- Titel: (binary or unreadable)

## include/acceleration/graphics_backends.h
- Kategorie: modules_and_api
- Hash: `7e70645e9125c044`
- Titel: (binary or unreadable)

## include/acceleration/hip_backend.h
- Kategorie: modules_and_api
- Hash: `077e8bbae5119e50`
- Titel: (binary or unreadable)

## include/acceleration/kernel_fallback_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9eb8d9563271b956`
- Titel: (binary or unreadable)

## include/acceleration/kernel_invocation.h
- Kategorie: modules_and_api
- Hash: `a0a2fbd3c390290b`
- Titel: (binary or unreadable)

## include/acceleration/kernel_registry.h
- Kategorie: modules_and_api
- Hash: `addaf447abf1581b`
- Titel: (binary or unreadable)

## include/acceleration/metrics/backend_metrics.h
- Kategorie: modules_and_api
- Hash: `dc88679841bcaec1`
- Titel: (binary or unreadable)

## include/acceleration/metrics/metrics_collector.h
- Kategorie: modules_and_api
- Hash: `1087181861acc594`
- Titel: (binary or unreadable)

## include/acceleration/multi_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `85b547a905748ccb`
- Titel: (binary or unreadable)

## include/acceleration/nccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `072faea9d9c9b871`
- Titel: (binary or unreadable)

## include/acceleration/opencl_backend.h
- Kategorie: modules_and_api
- Hash: `1e9c5ab8e79b440a`
- Titel: (binary or unreadable)

## include/acceleration/plugin_loader.h
- Kategorie: modules_and_api
- Hash: `8d21c5b6d7d0baa2`
- Titel: (binary or unreadable)

## include/acceleration/plugin_security.h
- Kategorie: modules_and_api
- Hash: `4d826abe959e5ef4`
- Titel: (binary or unreadable)

## include/acceleration/quantized_backend.h
- Kategorie: modules_and_api
- Hash: `9c965a8cfb3f82f6`
- Titel: (binary or unreadable)

## include/acceleration/raii/cuda_raii.h
- Kategorie: modules_and_api
- Hash: `20d9c2af7b431376`
- Titel: (binary or unreadable)

## include/acceleration/raii/hip_raii.h
- Kategorie: modules_and_api
- Hash: `4c314569215de785`
- Titel: (binary or unreadable)

## include/acceleration/raii/opencl_raii.h
- Kategorie: modules_and_api
- Hash: `6135da1115dd7ec5`
- Titel: (binary or unreadable)

## include/acceleration/raii/vulkan_raii.h
- Kategorie: modules_and_api
- Hash: `1d2433f6fd5c4c5a`
- Titel: (binary or unreadable)

## include/acceleration/rccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `2bf57c8792690e8b`
- Titel: (binary or unreadable)

## include/acceleration/shader_integrity.h
- Kategorie: modules_and_api
- Hash: `3af1ff3d9ee801a8`
- Titel: (binary or unreadable)

## include/acceleration/tensor_core_matmul.h
- Kategorie: modules_and_api
- Hash: `c30446d271b0d574`
- Titel: (binary or unreadable)

## include/acceleration/vec_knn.h
- Kategorie: modules_and_api
- Hash: `b3d25d6e233f95b4`
- Titel: (binary or unreadable)

## include/acceleration/vllm_resource_manager.h
- Kategorie: modules_and_api
- Hash: `4ba45e95cf2fba44`
- Titel: (binary or unreadable)

## include/acceleration/vulkan_backend.h
- Kategorie: modules_and_api
- Hash: `2781ec30c3c6f292`
- Titel: (binary or unreadable)

## include/acceleration/zluda_backend.h
- Kategorie: modules_and_api
- Hash: `8e1f7364c1de4788`
- Titel: (binary or unreadable)

## include/access_model/access_coordinator.h
- Kategorie: modules_and_api
- Hash: `c54a9132104d28ec`
- Titel: (binary or unreadable)

## include/access_model/access_metrics.h
- Kategorie: modules_and_api
- Hash: `1826165720ef8612`
- Titel: (binary or unreadable)

## include/access_model/access_model_logging.h
- Kategorie: modules_and_api
- Hash: `bb64851d41e1ce5e`
- Titel: (binary or unreadable)

## include/access_model/access_model_trace.h
- Kategorie: modules_and_api
- Hash: `2ea837b9839f0ba0`
- Titel: (binary or unreadable)

## include/access_model/access_tier_interface.h
- Kategorie: modules_and_api
- Hash: `b9926ccd1179b1ce`
- Titel: (binary or unreadable)

## include/access_model/age_based_policy.h
- Kategorie: modules_and_api
- Hash: `7713f39670d962ee`
- Titel: (binary or unreadable)

## include/access_model/promotion_demotion.h
- Kategorie: modules_and_api
- Hash: `8e9e412e779eac35`
- Titel: (binary or unreadable)

## include/agent_skills/skill_registry.h
- Kategorie: modules_and_api
- Hash: `28a105c401ea55f0`
- Titel: (binary or unreadable)

## include/ai/ai_plugin_generator.h
- Kategorie: modules_and_api
- Hash: `cd95bd6407ce8f0c`
- Titel: (binary or unreadable)

## include/ai/cai_ethics_integration.h
- Kategorie: modules_and_api
- Hash: `0230d714a1fdf7a4`
- Titel: (binary or unreadable)

## include/analytics/aggregation.h
- Kategorie: modules_and_api
- Hash: `b2e467444085e683`
- Titel: (binary or unreadable)

## include/analytics/analytics_api_contract.h
- Kategorie: modules_and_api
- Hash: `c482d11eba0cc2ac`
- Titel: (binary or unreadable)

## include/analytics/analytics_engine.h
- Kategorie: modules_and_api
- Hash: `87210f3a17291a86`
- Titel: (binary or unreadable)

## include/analytics/analytics_export.h
- Kategorie: modules_and_api
- Hash: `71a4e1b6b3187a41`
- Titel: (binary or unreadable)

## include/analytics/anomaly_detection.h
- Kategorie: modules_and_api
- Hash: `3595a3c7c52fc182`
- Titel: (binary or unreadable)

## include/analytics/arrow_export.h
- Kategorie: modules_and_api
- Hash: `b0849764e05947a7`
- Titel: (binary or unreadable)

## include/analytics/arrow_flight.h
- Kategorie: modules_and_api
- Hash: `67caf72c8c3c872e`
- Titel: (binary or unreadable)

## include/analytics/automl.h
- Kategorie: modules_and_api
- Hash: `3a2f1b84c2099015`
- Titel: (binary or unreadable)

## include/analytics/cep_engine.h
- Kategorie: modules_and_api
- Hash: `de9fac3c60e491c0`
- Titel: (binary or unreadable)

## include/analytics/columnar_execution.h
- Kategorie: modules_and_api
- Hash: `36a4f45cfe2a6c81`
- Titel: (binary or unreadable)

## include/analytics/connection_guard.h
- Kategorie: modules_and_api
- Hash: `08cec65cc24f0d3f`
- Titel: (binary or unreadable)

## include/analytics/detail/lru_cache.h
- Kategorie: modules_and_api
- Hash: `cd53dc43990ac809`
- Titel: (binary or unreadable)

## include/analytics/detail/memory_pool.h
- Kategorie: modules_and_api
- Hash: `a337162b10884d52`
- Titel: (binary or unreadable)

## include/analytics/detail/ring_buffer.h
- Kategorie: modules_and_api
- Hash: `e6b43e78f0d2c504`
- Titel: (binary or unreadable)

## include/analytics/detail/stats.h
- Kategorie: modules_and_api
- Hash: `e747288d4e30b7be`
- Titel: (binary or unreadable)

## include/analytics/diff_engine.h
- Kategorie: modules_and_api
- Hash: `f3cfb745250625af`
- Titel: (binary or unreadable)

## include/analytics/distributed_analytics.h
- Kategorie: modules_and_api
- Hash: `55dd7a3067ba7a7b`
- Titel: (binary or unreadable)

## include/analytics/expert_system_engine.h
- Kategorie: modules_and_api
- Hash: `24abe1f6a0038d12`
- Titel: (binary or unreadable)

## include/analytics/forecasting.h
- Kategorie: modules_and_api
- Hash: `fc922e99bdee835a`
- Titel: (binary or unreadable)

## include/analytics/incremental_view.h
- Kategorie: modules_and_api
- Hash: `65cce7e6e2821602`
- Titel: (binary or unreadable)

## include/analytics/jit_aggregation.h
- Kategorie: modules_and_api
- Hash: `654de7eca31b74b2`
- Titel: (binary or unreadable)

## include/analytics/knowledge_base.h
- Kategorie: modules_and_api
- Hash: `69ebd1b4ad5d1749`
- Titel: (binary or unreadable)

## include/analytics/llm_process_analyzer.h
- Kategorie: modules_and_api
- Hash: `ef291e9bb46be66f`
- Titel: (binary or unreadable)

## include/analytics/lora_pattern_classifier.h
- Kategorie: modules_and_api
- Hash: `7338f63565917698`
- Titel: (binary or unreadable)

## include/analytics/ml_serving.h
- Kategorie: modules_and_api
- Hash: `80638e3a381cf7b7`
- Titel: (binary or unreadable)

## include/analytics/model_serving.h
- Kategorie: modules_and_api
- Hash: `424b2ac346a4f124`
- Titel: (binary or unreadable)

## include/analytics/nlp_text_analyzer.h
- Kategorie: modules_and_api
- Hash: `8fc404cddd329061`
- Titel: (binary or unreadable)

## include/analytics/olap.h
- Kategorie: modules_and_api
- Hash: `b8827cbf54e486cf`
- Titel: (binary or unreadable)

## include/analytics/process_mining.h
- Kategorie: modules_and_api
- Hash: `bd4ae58a2c02878d`
- Titel: (binary or unreadable)

## include/analytics/process_pattern_matcher.h
- Kategorie: modules_and_api
- Hash: `2c6f18783b3a0ac5`
- Titel: (binary or unreadable)

## include/analytics/result_aggregator.h
- Kategorie: modules_and_api
- Hash: `8bd94b35c43aaafb`
- Titel: (binary or unreadable)
