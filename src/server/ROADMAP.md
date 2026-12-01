---
Author: "ThemisDB Contributors"
Created: "2026-08-17"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

> **Roadmap-Hinweis:** Vage Bullets ohne Akzeptanzkriterien in Checkbox-Tasks ueberfuehren. Format: `- [ ] <Task> (Target: <Q/Jahr>)`.

<!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->

# Server Module Roadmap

## Current Status
The server stack includes HTTP/1.1, HTTP/2, HTTP/3, WebSocket, MQTT, PostgreSQL wire protocol, gRPC, and GraphQL components. Native MCP networking is opt-in and wired into `HttpServer` startup, but MCP is not production-ready and remains disabled by default until its security, cancellation, transport, and interoperability gates pass.

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave A (Q3–Q4 2026):** HTTP timeout patterns, graceful-shutdown drain semantics, wire-protocol retry
- **Wave A Exit Criteria:** Deterministic chaos evidence (timeout/shutdown) + fail-closed verification + release-critical CI GREEN
- **Wave B (Q3–Q4 2026):** Cluster-wide distributed rate-limit state, GraphQL federation hardening
- **Tier 1 Criticality:** Runtime-critical path; thread-safety and fail-closed guarantees are mandatory

## In Progress
- [~] **SEC-13 / #7543: Complete authorization boundary evidence**
  (Target: v2.5.0). Explicit dispatcher/upgrade policy inventories, unregistered
  rejection, maintenance ownership, typed validator-outage decisions and
  mandatory focused-test/70%-line/60%-branch publication gates are wired.
  See [AUTHORIZATION_MATRIX.md](AUTHORIZATION_MATRIX.md). Native proto methods
  have a complete static inventory, not runtime transport qualification.
  Measured coverage and full enabled-transport CI evidence remain acceptance
  requirements; do not infer them from registration or workflow changes.
- [ ] **P0: Align PITR HTTP preview, selection and restore outcomes**
  (Target: v2.5.0). When CDC dependencies initialize, HTTP dispatches to
  `PITRApiHandler`. Restore reads options from `body.options`, but preview
  parses options from the top-level body; the same nested table selection can
  thus preview a different scope. The option parser skips invalid table names;
  if all supplied names are invalid, the resulting empty list means all
  tables to the manager. The manager also applies events whose keys have no
  colon despite a nonempty table filter. Its restore/backup safety limitations
  are tracked in [storage](../storage/ROADMAP.md); snapshot-tag semantics
  are tracked in [transaction](../transaction/ROADMAP.md). Restrict destructive
  restore exposure until a verified domain and authorization contract exists;
  do not infer missing upstream controls from the handler alone.
  Define one validated request shape and fail closed on invalid or ambiguous
  selections; ensure preview and execution agree on target, scope, limits,
  feasibility and failures. Test actual configured HTTP ingress with nested
  options, invalid/mixed/empty selections, nonstandard keys, incomplete feed,
  capped replay and injected write failures, asserting primary/index state
  and the returned outcome. The inspected PITR gRPC bridge returns a null
  service instance; do not claim a live gRPC endpoint from its source alone.
- [ ] **P0: Align HTTP diff and merge outcomes with domain guarantees**
  (Target: v2.5.0). With CDC dependencies present, `HttpServer` constructs
  diff, merge and branch components and dispatches their HTTP handlers.
  `MergeApiHandler` serializes the engine result directly, while the current
  engine's apply step only appends feed events, not primary/index mutations;
  branch merge also has a success-shaped fast-forward path based on creation
  sequences. Treat this as a source-derived risk, not evidence of deployment
  or a bypass of upstream access controls. With [transaction](../transaction/ROADMAP.md)
  and [analytics](../analytics/ROADMAP.md), define preview versus committed
  outcomes, incomplete history and conflict/error responses; restrict unsafe
  mutation claims until the domain contract is implemented. Test through the
  actual configured HTTP ingress with authorization, feature disabled,
  conflicts, invalid ranges, over-limit histories, injected failures and
  restart; verify persisted data, indexes, branch state and CDC, not only
  HTTP status or `success`.
- [ ] **P0: Report actual HTTP transaction rollback outcomes**
  (Target: v2.5.0). `TransactionApiHandler::handleRollback` ignores the
  boolean from `TransactionManager::rollbackTransaction` and returns
  `rolled_back` even for an unknown or already-completed ID. A true return
  also does not currently prove that this call won a concurrent terminal
  decision or that RocksDB rollback succeeded. Coordinate the transport
  mapping with the [transaction finalization task](../transaction/ROADMAP.md)
  and explicitly define missing, already committed/aborted, competing
  decision and storage-cleanup failure responses without falsely claiming
  success. Preserve or explicitly migrate the published response contract.
  Test live HTTP ingress for each outcome and assert the stored data and
  final manager state, not only the status code.
- [ ] **P0: Correct cache-admin authentication before exposing routes**
  (Target: v2.5.0). The constructor passes `auth_` to `CacheAdminApiHandler`
  before creating the middleware; the handler retains the null pointer and
  treats it as authentication disabled. The inspected route cases dispatch
  without a local `requireAccess` check. Do not rely on unverified upstream
  controls: restrict these routes at a trusted ingress until the
  [cache roadmap](../cache/ROADMAP.md) fix and real-ingress authorization
  regressions demonstrate correct read/write scope and policy enforcement.
- [ ] **P1: Design and migrate a composition-based HTTP/MCP server core**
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
  identifies a common domain operation but leaves acceptance open. Coordinate
  cache safety and snapshot semantics with the [metadata roadmap](../metadata/ROADMAP.md).
- [ ] **P0: Preserve metadata authorization across schema transports**
  (Target: v2.5.0). HTTP full-schema authorization consults an optional
  metadata provider for `READ_SCHEMA` on `*`; without a provider that local
  check permits the request. MCP `get_schema` calls the schema manager without
  that provider check, even though network MCP has its own admin gate.
  Specify a trusted identity and tenant/resource policy for each enabled
  ingress, including absent/NoOp provider, disabled authentication and
  standalone MCP. Do not equate protocol admin access with metadata grants or
  broaden disclosure during migration. Test allowed, denied, revoked and
  missing-identity/provider cases through real configured ingress and compare
  actual returned schema, not just status. Existing direct-handler tests are
  not proof of end-to-end policy; external exposure remains deployment-dependent.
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
- [ ] **P0: Bind RPC metadata reads to resource authorization**
  (Target: v2.5.0). `ThemisRPCService::dispatch` applies `rpc:read` to
  `get_collection_metadata` when authentication is configured and enabled;
  its helper permits requests when middleware is absent or disabled. The
  handler scans the requested collection without an observed metadata-provider
  or tenant/collection permission check. Establish actual host wiring and a
  trusted resource decision before publication, and define explicit behavior
  for absent/disabled auth without broadening access. Exercise real configured
  RPC ingress with missing, invalid, scoped, revoked and cross-tenant
  credentials, denied collections and unavailable dependencies. Direct
  handler calls and source presence do not prove a live RPC endpoint.
- [ ] **P0: Close CDC WebSocket authorization and rejection gaps**
  (Target: v2.5.0). Dedicated TCP/TLS CDC-upgrade denial branches prepare a
  response without invoking `doWrite`; generic WebSocket upgrades validate a
  token but accept CDC subscribe frames without a `cdc:subscribe` check.
  Schedule the denial response and enforce the action at subscription time
  on every ingress. Preserve authenticated principal/tenant context from
  the decision, authorize each requested collection and define revocation,
  disabled-auth and reconnect behavior. Verify both TCP and TLS on dedicated
  and generic routes with no token, a valid token without scope, scoped and
  revoked tokens, and cross-tenant requests; require an actual denial response
  and zero unauthorized event frames.
- [ ] **P0: Bind changefeed reads and ACKs to trusted identity**
  (Target: v2.5.0). `handleGet`, `handleStreamSse` and `handleStreamAck`
  perform `cdc:read` scope checks but do not call
  `checkAuthAndResolveTenant`; prefixes and `consumer_id` are caller-supplied,
  and the delivery tracker is keyed by the latter. Define tenant/collection
  visibility and principal-scoped consumer ownership before wiring shared
  authorization into these paths; do not infer isolation from a prefix.
  Verify two principals/tenants, conflicting IDs, no prefix, replay, ACK,
  revocation and disabled-auth policy through real HTTP dispatch and real
  persisted events. Unauthorized reads/ACKs must not reveal or mutate another
  principal's state.
- [ ] **P0: Synchronize fallback SSE callback teardown**
  (Target: v2.5.0). `AsyncSSEStream` registers a callback capturing `this`;
  Changefeed may have already copied it when stream destruction unsubscribes.
  Prevent callbacks from accessing destroyed stream/output state and drain or
  cancel in-flight callbacks without deadlock. Test deterministic callback
  versus disconnect, timeout, exception and shutdown interleavings with real
  Changefeed and sanitizers; keep bounded backpressure and replay semantics
  aligned with the SSE task below.
- [ ] **P0: Bound WebSocket session lifecycle and synchronize subscription state**
  (Target: v2.5.0). `WebSocketManager` stores owning session pointers;
  inspected `src/` has no caller of `removeSession` on close/error, and
  `getCDCSubscribedSessions` scans retained sessions. `isSubscribedToCDC`
  reads `cdc_subscribed_` without the writer's mutex in a multi-worker server.
  Remove sessions safely on handshake failure, disconnect, I/O error and
  backpressure; synchronize state and define shutdown/iterator ownership.
  Test repeated real TCP/TLS connects/disconnects, concurrent subscription
  churn and shutdown under a thread sanitizer; assert retained sessions and
  memory return to a bounded baseline and active sessions keep receiving.
- [ ] **P0: Bind CDC events to actual entity mutation outcomes**
  (Target: v2.5.0). PUT/DELETE record CDC after the primary write and continue
  after recording failure. Batch records events for all validated operations
  after commit, even if an operation's index staging returned an error.
  Correct batch outcome selection and make capture failure visible with a
  documented locally-committed/indeterminate response and retry contract.
  Coordinate the v3.0.0 atomic committed-intent design with
  [CDC](../cdc/ROADMAP.md) and [transaction](../transaction/ROADMAP.md);
  define actual per-operation success and CDC-disabled behavior. Test direct and HTTP-dispatched PUT, DELETE
  and mixed-success batches with real RocksDB, event-write failure, failed
  index staging, rollback and process restart. No event may assert a failed
  mutation; post-commit capture failures must be observable until atomic
  capture is implemented.
- [ ] **P0: Make batch failure outcomes match committed mutations**
  (Target: v2.5.0). `handleBatch` continues after a
  `SecondaryIndexManager::put` or `erase` error and commits the common batch.
  The index overload can stage the primary change and some index changes
  before returning an error; a reported failed operation can therefore still
  be committed. Define either fail-closed whole-batch semantics or genuinely
  isolated per-operation partial success, preserving a documented response
  contract. Coordinate staged-write visibility and unique constraints with
  [index](../index/ROADMAP.md), and event selection with the CDC task above.
  Acceptance: a unique-index conflict or injected index failure followed by
  other valid operations cannot commit any part of the failed operation;
  response counts, stored entities, indexes and emitted events agree after
  reopen. Cover duplicate keys, same-batch unique collisions, commit failure
  and prior/later valid operations through real HTTP dispatch and RocksDB.
- [ ] **P0: Enforce protected-field policy across entity writes and copies**
  (Target: v2.5.0). In `EntityApiHandler::handlePut`, an enabled collection
  encryption schema can encounter missing crypto dependencies, schema/key
  errors or a field-encryption exception; these paths log and continue to the
  index write, potentially retaining the original field. `handleBatch` passes
  its input directly to `SecondaryIndexManager::put` without that schema-
  encryption branch, so the single-write policy is not inherited by batch.
  Even after successful field encryption, enabled CDC receives the original request `blob_str` as
  event value and after-snapshot; the non-ONE replication branch also puts it
  in the logical WAL payload. Specify authoritative encryption requirements,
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
- [ ] **P0: Bind HTTP spatial side effects to the committed entity**
  (Target: v2.5.0). With geo enabled, single PUT performs a best-effort
  spatial hook after primary commit, whereas batch PUT invokes it before
  the batch commits. Both single and batch DELETE look for the old geometry
  at `entity:table:pk` while the HTTP entity index path deletes
  `rel:table:pk`. Define the authoritative old/new representation,
  transactional or recoverable spatial update and failure outcome with
  [index](../index/ROADMAP.md) and [geo](../geo/ROADMAP.md); existing batch
  hook helpers do not by themselves prove runtime atomicity.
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
- [ ] **P0: Reject unsatisfied entity write concerns before success**
  (Target: v2.5.0). In `handlePut`, parsing/enforcement follows the primary
  index write, and the wait is skipped when replication is unavailable;
  unrecognized concern text defaults to ONE. Validate concern and dependency
  availability before mutation, then apply the authenticated durable ACK
  contract from [sharding](../sharding/ROADMAP.md). If an error occurs after
  primary commit, report an explicit indeterminate/locally-committed outcome
  and specify safe retry/idempotency behavior rather than claiming rollback.
  Verify real HTTP dispatch for ONE/MAJORITY/ALL, invalid values, absent or
  disabled coordinator, timeout, primary commit and actual replica ACKs.
- [ ] **P0: Correct entity storage-error responses** (Target: v2.5.0).
  `src/server/entity_api_handler.cpp::handleGet` currently maps an empty
  wrapper result to 404 even when the underlying read fails. Consume the
  status-aware storage contract and return 404 only for a confirmed missing
  key; return an explicit server error for closed DB or read failure without
  exposing sensitive backend details. Verify direct handler and real HTTP
  dispatch using present, absent and injected-error cases; preserve access
  checks and existing successful response shape.
- [ ] **P0: Prevent indirect raw entity access through MCP graph tools**
  (Target: v2.5.0). The default `kg_node_properties` registration remains
  after network MCP removes `get_entity`; it calls `toolGetEntity` using the
  client-supplied node ID as a raw RocksDB key before its AQL fallback. The
  optional `collection` does not scope that initial lookup. Network MCP
  requires its existing admin/peer policy, but that is not a per-resource
  decision; standalone deployment protections are not established. Until a
  trusted resource-authorized graph/entity path exists, prevent the indirect
  raw read at each exposed ingress without re-enabling removed tools. Test
  real network and configured standalone dispatch with allowed/denied
  principals and collections, raw internal keys, missing data and fallback
  behavior; verify denied calls do not access storage and preserve protocol
  error contracts. Audit other registered tools for similar indirect calls.
  Reconcile `tests/test_mcp_integration.cpp`'s post-delete error expectation
  with the helper's current success/null result as part of the approved
  missing-entity contract; the source mismatch is not an executed test result.
- [ ] **P0: Do not acknowledge failed NDJSON writes** (Target: v2.5.0).
  `handleBulkNdjson` ignores `RocksDBWrapper::put`'s boolean result and
  increments `inserted`; a null storage pointer also yields no write error.
  Define per-document failure and partial-success semantics, count only
  successful writes, and ensure the aggregate status and counts reflect
  parse and storage failures. Exercise `POST /v2/documents` through actual
  dispatch and `tests/test_versioned_api_routing.cpp` with successful writes,
  failed writes, null/closed storage and mixed valid/invalid input. Also
  determine whether its raw keys must use the canonical entity/index path;
  do not assert index visibility or atomic batching without implementing and
  testing those guarantees.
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
  - HTTP `subscriptions/listen` streams filtered registry list changes over TCP and TLS with bounded capacity and disconnect cancellation; resource-update subscriptions remain open. Optional CTests pin Python MCP SDK 2.3.0, exercise calls and subscriptions against the network fixture, and check startup and SDK calls against the server process with the minimal profile and development HSM override. A separate pinned WebSocket client tests custom WS/WSS discovery, tool calls, notification response suppression, unauthorized and Origin rejection, and WSS certificate and hostname verification against the server process. Broader SDK coverage and production-preset interoperability remain open; this is a custom transport, not standard MCP WebSocket interoperability.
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
  - Network MCP removes the built-in raw `put_entity`, `get_entity`, `delete_entity`, `create_index`, and `drop_index` tools because they lack trusted tenant/collection authorization. Re-enable them only after canonical operations and delayed approval execution enforce trusted caller context, with tenant and collection isolation tests.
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
- [x] GA Sign-off evidence bundling for delivered Phase-5 hardening (Target: Q3 2026 → delivered 2026-08-04)
  - [x] Residual-risk register for retry/timeout/shutdown release-critical paths documented in `docs/governance/GA_PROMOTION_SIGN_OFF.md`
  - [x] `release_critical` regression proof on `develop` confirmed via `.github/workflows/09-pr-gates_release-critical-tests.yml`
  - [x] Failure/recovery sign-off evidence linked into root gate board docs and `FINAL_GA_READINESS_CHECKLIST.md`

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
- [x] `missing_audit_log` (`import_api_handler.cpp`): same pattern (Target: Q4 2026 → Completed 2026-08-26)
- [x] `missing_audit_log` (~3 small handlers): `bpmn_api_handler.cpp`, `cache_admin_api_handler.cpp`, `entity_api_handler.cpp` — `[AUDIT] authorize result={} scope={}` injected on ALLOW and DENY branches (Target: Q4 2026 → Completed 2026-08-26)
- [x] `mcp_server.cpp:2814`: 4-field `// STUB/SIMULATION NOTE` for non-Linux Unix socket path / abstract namespace gap with removal plan Q2 2027 (Target: Q4 2026 → Completed 2026-08-26)
- **Regression tests:** `tests/server/test_wave4a_server_hardening.cpp` (8 tests) + `tests/server/test_wave4a_server_hardening2.cpp` (14 tests, labels: wave_a release_critical)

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
- [~] Residual runtime gap: make aggregate and retention providers first-class production dependencies for the time-series metadata endpoints in `timeseries_api_handler.cpp`; explicit `source`/`degraded_mode` signaling is now delivered, but full DI wiring remains open (Target: Q4 2026)
- [x] Residual runtime gap: `DELETE /api/v1/vector-index/{index}/rope/config` now disables rotary embeddings at runtime, and the stats path already uses real rotation metrics from `VectorIndexManager` (Target: Q4 2026 → Completed 2026-08-31)
- [x] Residual request-validation gap: replace `validateJsonStub()` in `http_server.cpp` for content-import, PKI-sign, and PKI-verify routes with explicit schema validation entrypoints (Target: Q4 2026)
- [~] Residual SQL-wire safety gap: tighten prepared-statement parameter handling in `postgres_session.cpp` with typed validation and placeholder-safe binding while deeper protocol-level bind execution remains open (Target: Q4 2026)
- [x] Residual deployment gap: unsupported non-Linux MCP stdio transport in `mcp_server.cpp` is now explicitly self-disabled and documented unless a `StdioReadFn` is injected; native platform implementation still remains future work (Target: Q4 2026 → Completed 2026-08-31)
- [ ] Plugin-based server adapter loading with signature validation and rollback guardrails (Target: Q4 2026)
- [ ] Cluster-wide distributed rate-limit state hardening for mixed-node latency profiles (Target: Q4 2026)
- [ ] GraphQL federation and schema governance hardening for multi-service deployments (Target: Q4 2026)
- [ ] HTTP/3 congestion-control and connection migration tuning under production-like packet loss (Target: Q4 2026)
- [~] MCP Knowledge Graph tools (Target: Q1 2027)
  - Implement safe parameter binding, real graph-result mapping and node-existence checks, including zero-hop paths, and connect authorized canonical data access.
  - Verify found/missing nodes, cycles, shortest paths, limits and backend errors against real data. Target p99 ≤ 200ms at depth 3, fan-out ≤ 50, subject to benchmark evidence.
- [~] MCP Vector/Hybrid/RAG tools (Target: Q1 2027)
  - Validate embeddings, collection and filters through real backends and authenticated policy; verify returned results rather than synthetic JSON. Target p99 ≤ 500ms at top_k=10 and 100k documents, subject to benchmark evidence.
- [~] MCP schema tools (Target: Q1 2027)
  - Extend `schema_validate` beyond required non-null fields and verify schema diff and explain-query behavior against actual schema/query backends.

### Mid-term (6-12 months)
- [~] Passwordless WebAuthn/FIDO2 auth integration for admin and API scopes (Target: Q1 2027)
- [~] CPU- and memory-governed WASM execution hardening with stricter runtime policy envelopes (Target: Q1 2027)
- [~] Service-mesh policy sync hardening and failover behavior validation under partition scenarios (Target: Q1 2027)
- [~] MCP Tool Extension — Group 3: Plugin & LLM management (plugin_list/load/unload, llm_model_list, llm_model_status) (Target: Q1 2027)
  - plugin_load/unload require admin scope and synchronous signature validation
  - Backend: LLMPluginManager (already available via attachAIOrchestrator)
  - Tests: 12 GTest cases in tests/server/test_mcp_plugin_tools.cpp
- [~] MCP Tool Extension — Group 4: Operations & Monitoring (health_check, metrics_snapshot, shard_status, compaction_trigger, connection_pool_status) (Target: Q1 2027)
  - compaction_trigger requires admin scope; all others require read scope
  - Backend: health_error_service, monitoring_api_handler, shard_repair_api_handler
  - Tests: 12 GTest cases in tests/server/test_mcp_ops_tools.cpp
- [~] MCP Tool Extension — Group 5: Updates & Backup (update_list_pending/apply/rollback, backup_create/list/restore) (Target: Q1 2027)
  - **Backup tools are planned, not built-in:** no `backup_create`,
    `backup_list` or `backup_restore` registration was found in the inspected
    MCP defaults or production source; host-provided registrations remain
    possible. The extension plan proposes Q2 2027 for `backup_restore`.
    `tests/server/test_mcp_update_tools.cpp` is not present.
  - Proposed `backup_restore` confirmation is not an implemented guard:
    bind a single-use, expiring approval to the trusted principal, target
    backup and exact destructive operation; authorize independently at the
    real ingress. Define replay, concurrent consumption, cancellation and
    outcome semantics. `ToolHandler` accepts JSON only, so trusted context
    propagation is a prerequisite, not a client-supplied argument.
  - Consume a domain-owned backup capability directly rather than forwarding
    through `update_api_handler`. Do not publish restore before the
    [storage backup](../storage/ROADMAP.md) and
    [sharding backup](../sharding/ROADMAP.md) contracts establish safe,
    truthful outcomes. Updates remain a separate domain; planned update
    error codes follow [7400-7499].
  - Add isolated MCP integration tests covering registration, trusted
    authorization, approval binding/reuse/expiry, preview, backend failure,
    cancellation and persisted primary/index state. Existing source or
    proposed test counts are not execution evidence.
- [~] MCP Tool Extension — Group 6: Security & Audit (audit_log_query, permission_check, token_validate, security_scan_status) (Target: Q1-Q2 2027)
  - audit_log_query RBAC-filtered to caller scope; token_validate never returns token value
  - Backend: audit_api_handler, auth_middleware
  - Tests: 12 GTest cases in tests/server/test_mcp_audit_tools.cpp
- [ ] Complete implementation spec: docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md (Target: Q4 2026 — done)

## Implementation Phases

### Phase 1: Security and Access Hardening
- [x] Complete route-by-route auth gate audit for privileged server endpoints — frozen API contract: `include/server/server_api_contract.h` (§2 Auth Gate Contract, §6 Error Taxonomy, §8 Threading Guarantees) (Target: Q2 2026)
- [x] Close remaining scanner-confirmed high-severity auth/logging findings with regression tests — `include/server/server_api_contract.h` documents all 12+ error classes and fail-closed semantics; SCH-01..SCH-20 regression tests in `tests/server/test_server_contract_hardening_focused.cpp` (Target: Q2 2026)

### Phase 2: Protocol and Gateway Hardening
- [~] Improve HTTP/3 production behavior under migration/retransmit stress (Target: Q4 2026)
  — SH3-01..SH3-12 in `tests/server/test_server_http3_stress_focused.cpp`; benchmarks SVR-H3-01..SVR-H3-02 in `benchmarks/server/bench_server_http3_gates.cpp`
- [~] Extend gateway resilience tests for quorum loss and split-brain protection paths (Target: Q4 2026)
  — SGR-01..SGR-12 in `tests/server/test_server_gateway_resilience_focused.cpp`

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
- [x] P5-S02: HTTP timeout patterns + graceful shutdown drain semantics — Completed Q3 2026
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
- [x] GA evidence bundling and sign-off complete (Batch C) — retry/timeout/shutdown release-critical paths documented in `docs/governance/GA_PROMOTION_SIGN_OFF.md`
- [x] Phase 6 documentation aligned — `include/server/server_api_contract.h` freezes all handler registration, auth gate, retry/timeout/backpressure, error taxonomy, lifecycle/ownership, and threading contracts
- [x] noexcept build-blocker cleanup complete (2026-08-17) — A-5 ThreadSanitizer cleanup pass resolved all remaining noexcept-related build blockers

## Known Issues and Limitations
- Plugin-based adapter loading still requires roadmap delivery.
- Some advanced protocol features require additional soak/fault-injection validation before hard SLA commitments.
- Cross-node consistency for globally distributed rate limits needs further hardening evidence.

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
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027)
  - Delivered: `tests/integration/test_server_lifecycle_soak.cpp` (SRV-SOAK-01..03: request throughput ≥5k req/s, rate-limit stability, plugin-adapter reliability)
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_SERVER_CORE.md` (5 scenarios: plugin load failure, rate-limit bypass, WASM OOM, auth unavailability, GraphQL schema conflict)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [~] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [x] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027)
  - Delivered: `benchmarks/server/bench_server_dedicated_gates.cpp` SRV-BM-01..04
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
  - Delivered: `docs/operability/RUNBOOK_SERVER_CORE.md`
