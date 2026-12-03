---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/server/api_gateway.h`, `include/server/distributed_gateway.h`, `include/server/auth_middleware.h`, `include/server/mcp_server.h`, `include/server/vector_api_handler.h`, `include/utils/logger.h`, `src/server/api_gateway.cpp`, `src/server/distributed_gateway.cpp`, `src/server/auth_middleware.cpp`, `src/server/http_server.cpp`, `src/server/mcp_server.cpp`, `src/server/entity_api_handler.cpp`, `src/server/vector_api_handler.cpp`, `src/server/buffer_api_handler.cpp`, `src/utils/logger.cpp`, `src/gpu/gpu_error.cpp`, `tests/server/test_api_gateway.cpp`, `tests/server/test_api_integration.cpp`, `tests/server/test_mcp_graph_query.cpp`, `tests/test_distributed_gateway.cpp`
Related issues: #7093, #7167

# Server API contract

## Public surfaces

- `POST /transaction/rollback` returns 200 `rolled_back` only after the
  manager confirms RocksDB rollback. An unknown ID returns 404 `not_found`;
  an already-completed or competing decision returns 409; unconfirmed cleanup
  returns 500 `rollback_unknown`. `POST /transaction` routes operation and
  caught-exception cleanup through manager finalization. Focused handler tests
  cover the source mapping and aggregate-operation error, but live HTTP ingress,
  authorization, and injected RocksDB cleanup failures remain unverified.

- All dispatcher routes and early module routers now have explicit ingress
  scope registrations; unknown authorization policies fail closed. HTTP/1.1,
  HTTP/2/3, SSE and both WebSocket handshake adapters share these boundaries.
  Authenticated maintenance requires an explicit policy even for admin; JWKS
  outages return 503 with a separate security event/counter, while invalid
  credentials remain 401. See the [authorization matrix](AUTHORIZATION_MATRIX.md)
  for public exceptions, provisioning changes and the native-proto inventory's
  static-only evidence boundary.
- Dedicated CDC WebSocket upgrades now require `cdc:read` at ingress; generic
  WebSocket frame subscriptions still require separate CDC-specific review.
  Changefeed GET/SSE/ACK
  also do not establish tenant-scoped delivery or consumer ownership.
  The fallback keep-alive SSE handler buffers its response and does not replay
  `from_seq` before subscribing to live events. These are current limitations,
  not intended guarantees; see [architecture](ARCHITECTURE.md) and
  [roadmap](ROADMAP.md).
- Legacy 19/19 evidence, where encountered, is a prior diagnostic snapshot
  only. It does not validate this branch or establish MCP/TLS production
  readiness.
- Native `McpServer::handleRequest()` preserves string/integer request IDs in
  JSON-RPC responses and returns JSON null for notifications; transport
  callers must not send that value. The stateless protocol dispatcher also
  returns null for JSON-RPC notifications with invalid or unsupported MCP
  metadata, logging the rejection rather than emitting a response. HTTP and
  custom WebSocket parse and invalid-request errors include a null ID when
  no valid request ID is available. JSON numbers outside the parser's supported
  range are reported as parse errors on HTTP and custom WebSocket, and do not
  prevent a subsequent valid request. Stdio reports malformed JSON lines as
  parse errors and does not append them to the next message. Remaining stdio
  I/O, output-isolation, and interoperability limitations remain. Concurrent
  StdioTransport responses are serialized with each other. When StdioTransport
  is enabled, ThemisDB's Logger and GPU diagnostic
  console sinks use stderr, and stdout sinks on the active default spdlog
  logger are replaced with stderr sinks while non-console sinks are preserved.
  This does not redirect unrelated `std::cout`/`printf` writers or custom
  logger instances already held by callers; stdout must otherwise remain
  exclusive to MCP frames.
  On Windows, a closed stdin pipe or missing stdin handle stops the transport.
  Windows pipe input is assembled incrementally, capped at 1 MiB per line, and
  oversized lines receive JSON-RPC `-32600` after their newline; subsequent
  lines remain usable. Stopping during a handler prevents dispatch of further
  lines already buffered in that pipe read. Pipe polling uses bounded reads and
  an Asio timer when idle; a strand serializes successive generations on the
  same transport. On Windows `StdioTransport` must be shared-owned, its
  `io_context` must outlive it, and its handler must be installed before
  starting and not changed while callbacks may run. Only one transport may
  claim a stdin pipe per process; a conflicting start leaves it stopped.
  The borrowed stdin handle must remain open and be a synchronous byte-stream
  pipe with no other readers or competing I/O until stop or EOF: otherwise `ReadFile`
  following `PeekNamedPipe` can block. Stop does not drain a handler already
  selected for dispatch; that handler may run or finish after stop returns,
  but its response and remaining bytes already read by that generation are
  discarded. On Windows, response frames are queued to a bounded process-wide
  stdout broker instead of holding the stdin/lifecycle mutex during `WriteFile`.
  Frames are capped at 16 MiB and the queue at 64 MiB; queue or frame overflow
  throws synchronously and permanently poisons broker output. `send()` reports
  queue acceptance, not delivery; a later asynchronous write failure is
  reported through the Windows debugger channel and makes subsequent sends fail.
  `stop()` invalidates only this transport's queued generation and attempts
  cancellation of its active synchronous write for at most 250 ms, retrying
  the cancellation request to cover the race before `WriteFile` begins. Any
  active write permanently poisons broker output, preventing a new frame from
  following a possibly partial old frame. A stopped transport's `send()`
  remains a no-op. The broker does not isolate unrelated stdout writers, and
  cancellation may not complete before the wait limit; in that case the
  process-wide worker may remain blocked until the output handle is writable
  or closed.
  `tests/server/test_mcp_stdio_backpressure.py` verifies bounded stop behavior
  using a subprocess with a full pipe and a timeout.
  `tests/server/test_mcp_stdio_failed_frame.py` exercises normal pipe output,
  EOF, and a real partial frame followed by a broken pipe and restart. On
  Windows, these cases are registered with CTest when the MCP server tests
  and a Python 3 interpreter are available. On 2026-11-28, all four frame
  cases and the backpressure CTest passed in the Windows Debug modular build.
  Restart schedules a new generation
  after any prior pipe callback on that transport. A partial line at stop/EOF
  is discarded. Other stdout writers are not isolated. Console/file fallback
  and POSIX input remain blocking and are outside this pipe contract.
  Starting with any transport enabled requires `McpServer` to be owned by a
  `std::shared_ptr`; an otherwise valid stack-owned server can still be started
  with all transports disabled. Transport dispatch holds the server alive for
  each in-flight handler. `stop()` does not drain those handlers. On Windows it
  invalidates the output generation and bounds cancellation of an active stdout
  write as described above.
  When `features.mcp` is enabled, `HttpServer::start()` creates and starts the
  MCP dispatcher and exposes `POST /mcp` plus the custom JSON-RPC WebSocket
  endpoint `/mcp/ws`; stdio and the MCP-owned SSE/WebSocket transports remain
  disabled in this server-owned configuration. Network exposure is opt-in,
  requires authenticated `admin` access, accepts only configured Origins when
  an Origin header is present, and requires TLS unless the listener is bound to
  loopback. Configured policies also apply to action `mcp.request` on `/mcp`;
  a non-admin user ID needs a matching allow policy when policies are present.
  MCP IP policy evaluates the accepted socket peer, not `X-Forwarded-For`,
  `X-Real-IP`, or a client-supplied internal peer header. Behind a reverse proxy
  this is the proxy's address, not the original client's. Requests without a
  verified peer fail closed, including HTTP/2 and HTTP/3 until their peer
  context is propagated. SSE and WebSocket reauthorization retain the verified
  peer from the original connection.
  Tenant-scoped identities are rejected because MCP tool execution does not
  yet propagate tenant policy.
  MCP network authorization uses the normal `AuthMiddleware::authorize()`
  decision and security-event audit. It skips the separate diagnostic
  `token_validation` audit record to avoid duplicate validation and an extra
  synchronous audit write on the listener path; normal security-event auditing
  remains conditional on an audit logger being configured. This does not bypass
  token, scope, or policy checks.
  Operational authentication diagnostics redact credential values, raw scope
  values, and provider exception details. HTTP authorization audit events use
  generic resource labels and sanitized outcomes; they do not retain raw
  credential or scope values. Session-management authorization events record
  the endpoint and decision without including the required scope, and audit
  write failures are logged without exception details.
  The built-in `HttpServer` audit logger enables encrypted payloads only when
  the build enables field encryption. Builds without that feature explicitly
  store plaintext payloads (with the configured hash chain and PKI signature,
  when available); this is not a fallback from a failed encryption attempt.
  In editions with field encryption, missing providers, keys, or encryption
  failures reject the event without writing plaintext. The initializer
  currently hardcodes these settings and does not load `config/audit.yaml`;
  operators must protect the audit-log directory, especially in Community
  deployments.
  The network-owned MCP registry removes the built-in `put_entity`,
  `get_entity`, `delete_entity`, `create_index`, and `drop_index` tools at
  startup: those handlers bypass trusted tenant/collection authorization for
  entity and index operations. They remain unavailable over network MCP until
  that contract is implemented and tested; other tools remain subject to the
  MCP admin gate.
  `/mcp/ws` accepts text JSON-RPC frames only. A binary frame receives
  WebSocket close code 1003 using an asynchronous close handshake; the
  connection read loop is not restarted while that handshake is in progress,
  so a client that does not answer cannot synchronously block an HTTP worker.
  MCP WebSocket accept and close handshakes have a five-second timeout; a peer
  that does not answer the close frame is forcibly disconnected when that
  deadline expires. `websocket_max_message_size` limits assembled message
  payloads (default 1 MiB); oversized messages are closed with code 1009 and
  do not disable the listener or affect other sessions.
  The server process reads HTTPS settings from `server.enable_tls`,
  `tls_cert_path`, `tls_key_path`, `tls_ca_cert_path`,
  `tls_require_client_cert`, `tls_min_version`, and `tls_cipher_list`. TLS
  setup fails closed for invalid versions, cipher lists, certificates or keys.
  `TLSv1.2` sets a minimum and also permits TLS 1.3. The custom cipher list
  applies to TLS 1.2; TLS 1.3 uses OpenSSL defaults. Requiring client
  certificates also requires TLS and a configured CA.
  `POST /mcp` implements the stateless 2026-07-28 request contract; ordinary
  successes return finite request-scoped SSE events. The `Accept` headers must
  permit both `application/json` and `text/event-stream` with nonzero quality.
  HTTP/1.1
  `subscriptions/listen` keeps the response open, acknowledges supported
  list-change filters first, and sends coalesced tool, resource-list and prompt
  changes with the request ID. It does not honor resource-update subscriptions.
  Up to 64 subscriptions are accepted per server; disconnect releases capacity,
  and shutdown attempts a completion event and TLS close-notify with a
  bounded wait, after which the socket is closed. If shutdown races stream
  startup, any completion follows the header and acknowledgment; if the
  deadline expires before startup, the connection closes without a response.
  A focused TCP test verifies completion delivery and server stop with all 64
  slots active within the five-second test bound; this is not a production-load
  SLA. A separate fixture admits 64 simultaneous TCP clients, validates each
  acknowledgment, and rejects client 65; this likewise is not production-
  profile or sustained-load evidence.
  The original request is authorized before stream establishment, and the
  acknowledgment uses that admission decision. Each data-bearing notification
  is reauthorized asynchronously against current token and policy state; denial
  closes the stream without the notification. Shutdown completion carries only
  protocol lifecycle metadata and does not trigger another authorization lookup.
  A TLS peer that sends close-notify while a subscription is idle receives a
  bounded close-notify response; abrupt disconnects close immediately. A
  complete final HTTP chunk remains the response boundary if the bounded TLS
  shutdown deadline expires.
  Idle streams recheck current token and policy state every five seconds on a
  bounded pool of eight authorization workers, keeping checks off socket I/O
  threads and preventing one slow audit/policy callback from serializing every
  session. Authorizer dependencies must support concurrent calls. A denied
  idle stream closes after its check completes; callback execution time is not
  preemptible, so five seconds is the polling interval, not a strict
  end-to-end revocation deadline.
  `/mcp/ws` is a ThemisDB custom transport, not a standardized MCP transport,
  and does not support `subscriptions/listen`. Each JSON-RPC message is
  reauthorized using the handshake token and current MCP access policy;
  denied requests with valid IDs receive JSON-RPC error `-32001`, while
  notifications are dropped. These network paths are not yet a complete MCP
  interoperability or production-readiness claim.
  Stateless discovery and list responses use private, immediately stale cache
  metadata; prompt JSON-schema properties are exposed as MCP prompt arguments.
  Isolated HTTP and TLS probes with Python MCP SDK 2.3.0 exercised discovery, list,
  ping, one tool call, one prompt, one resource read, and a subscription
  acknowledgment, change notification and cancellation. The optional
  `mcp_sdk_interop` and `mcp_sdk_tls_interop` CTests run these probes using
  `mcp==2.3.0` from `tests/server/requirements-mcp-sdk.txt`; the TLS probe
  verifies the certificate and hostname and rejects an untrusted certificate
  and a hostname mismatch.   `mcp_sdk_server_startup` exercises discovery, a tool call and subscription
  cancellation against the actual server process with the minimal profile and
  development HSM override. The startup probes also use `websockets==15.0.1`
  to test JSON-RPC discovery, tool listing and calls on the custom WebSocket
  transport, verify notification response suppression, reject missing
  authorization and an untrusted Origin, and, for WSS, reject an untrusted
  certificate and a hostname mismatch. Configure
  `THEMIS_MCP_SDK_PYTHON` to select that environment; a missing or different SDK
  version or WebSocket dependency is reported as skipped, not passed. Focused
  C++ network tests cover subscription streams over TCP and TLS.   The pinned SDK probes do not cover the production release preset or other
  SDKs;
  the separate WebSocket client is not an MCP SDK transport.
  On the develop-based Windows diagnostic build, the 19 focused MCP and
  operation-guard CTests passed, including HTTP/TLS SDK and process probes;
  this used diagnostic and missing-RocksDB allowances, not a production profile.
  A subsequent incremental Windows Release build enabled MCP and used
  `THEMIS_RELEASE_BUILD=ON`, `THEMIS_DIAGNOSTIC_MODE=OFF` and
  `THEMIS_ALLOW_MISSING_ROCKSDB=OFF`; the server, focused network tests and
  four SDK/startup CTests passed. This build enabled tests and disabled Office
  and the encrypted user-storage plugin, so it was not an unmodified clean
  `windows-release` preset or production sign-off.
  A separate build directory configured from `windows-release` also built
  `themis_server` with MCP and Office enabled, release checks enabled, and
  diagnostic mode and missing-RocksDB allowances disabled. It reused local
  dependencies and compiler caches; manifest installation and network fetches
  were disabled, tests were disabled, and the encrypted user-storage plugin was
  effectively disabled. The pinned SDK process probe passed over HTTP and TLS
  against that binary, including rejection of a missing TLS key. These probes
  still used the minimal profile, development HSM override and
  `--allow-degraded-build`, not production startup; this configuration is not
  an unmodified preset or sign-off.
  On 2026-11-27, the same Release build was started with the `standard` server
  profile and without `--allow-stub-hsm` or `--allow-degraded-build`; `/health`
  returned 200 and an authenticated HTTP `server/discover` request succeeded.
  This one-shot smoke used a temporary database and test admin token. It is not
  a `windows-release-production` preset run, a standard-profile TLS/SDK matrix,
  sustained-load evidence, or release sign-off.
  On 2026-11-28, the Windows Debug modular build passed all four pinned SDK
  interoperability and server-startup CTests over HTTP and TLS using the
  configured `mcp==2.3.0` and `websockets==15.0.1` virtual environment. The
  probes cover the SDK HTTP flow and process-level HTTP/WebSocket checks,
  including TLS verification and rejection of missing TLS credentials. They
  use the minimal profile, development HSM override and
  `--allow-degraded-build`; this is not production-profile evidence.
  Switching the diagnostic build from Office-enabled to Office-disabled
  required regeneration of the stale content-library export file. This is
  not clean-build evidence for a production configuration.
  The dispatcher answers `ping` and rejects malformed IDs or non-object request
  parameters and tool arguments.
  The read-only AQL validator normalizes whitespace before its mutation-keyword
  scan while retaining the original byte offsets in violation reports.
  The KG neighbours, shortest-path, and node-properties tools report backend
  failures and unsupported query-result formats rather than treating them as
  empty results. Their existing data access and authorization paths are not
  yet production-ready. Graph string literals are escaped, and graph IDs
  reject control characters and values over 1024 bytes; this is not a
  substitute for parameter binding or authorization. Zero-hop shortest paths return an error until graph
  node existence can be verified; they are not reported as found by default.
  Approval claims are at-most-once and bind the original handler and arguments,
  including dry-run and read-only flags. When automatic snapshots are enabled,
  a failed pre-operation snapshot prevents execution and consumes the claim.
  Concurrent tool, resource, and prompt registration or removal does not
  replace an already dispatched handler or the handler retained by its
  approval. Resource URIs and prompt names must be strings, and prompt
  arguments must be objects.
  At most 1024 pending or claimed approvals are retained; arguments larger
  than 65536 serialized bytes are rejected rather than queued. Full queues
  reject new approvals until a claim finishes, is denied, or expires.
  `put_entity` and `create_index` also pass through the configured operation
  guard before mutation, including collection blocks and approval thresholds.
  Guarded operations fail when the guard is unavailable; an explicitly
  disabled guard remains a configuration choice, not an authorization policy.
  Their current raw storage access and caller-supplied collection information
  are not a substitute for canonical storage and trusted authorization.
  The HTTP approval, denial, pending-list and rollback routes require enabled
  authentication, the admin scope, and a non-empty verified principal.
  MCP HTTP and WebSocket tool dispatch carry the principal from the same
  successful authorization decision into operation approvals. The pending
  list, approval/denial responses and configured audit events distinguish
  `requested_by` from the authenticated `approved_by`/`denied_by`; MCP arguments
  cannot set the trusted requester. Direct or stdio dispatch has no network
  principal and leaves `requested_by` empty. A token identity alone does not
  prove a human performed the action. When an audit logger is attached, rejected
  approve/deny attempts, snapshot or execution failures and approved dry runs
  emit decision outcomes without tool arguments or execution results. Audit
  events use distinct `AI_*` event types. Audit logging remains optional and
  does not guarantee durable persistence.
  Missing operations return HTTP 404, claimed
  operations 409, snapshot failures 503, and execution failures 500.
  Expired unclaimed operations cannot be approved or denied and return 404.
  Expiration audit callbacks run after releasing the approval queue lock.
  Initialization bookkeeping is synchronized but remains server-wide; it is
  not a substitute for MCP per-client session isolation.
  HTTP rollback returns 503 `ROLLBACK_UNAVAILABLE`: the current checkpoint
  restore can delete the live database before the copy succeeds and is not
  coordinated with concurrent users. A safe transactional restore is required
  before enabling this route.
  MCP `ai_cleanup_snapshots` returns `CLEANUP_UNAVAILABLE` with `isError` and
  does not delete snapshots. It must not be re-enabled until trusted caller
  authorization, snapshot ownership, cleanup error reporting and coordination
  with snapshot creation and restore are established.
  Approval previews and the pending list report the same UTC creation and
  expiry times. The preview conservatively reports `reversible: false` even
  when automatic snapshots are configured; snapshots do not prove that a safe
  restore is available.
  SQL and Cypher query calls apply the same guard and optional read-only
  validator to their transpiled AQL; approval binds the transpiled AQL. The
  guard recognizes whitespace-separated mutation keywords, but its string
  classification is not a parser-based security boundary. The caller-supplied
  read-only flag is not an authenticated policy.
  `schema_validate` reports missing or unavailable schemas as errors. Its
  `valid` result only covers required, non-null fields
  (`validation_scope: required_fields`), not field types or other constraints.
  `database_query_with_llm` propagates query failures and approval decisions
  without attempting LLM analysis.
  MCP `query` rejects nonempty or malformed `bind_vars` rather than silently
  ignoring them. Semantic, hybrid and RAG searches propagate unavailable
  backend and binding errors; semantic search no longer substitutes a
  fabricated text-search score. These search paths remain unavailable until
  safe parameter binding and real backend integration are implemented.
  `vector_index_list` propagates index backend errors.
  `tools/call` marks handler errors and exceptions with `isError`; malformed
  requests remain JSON-RPC errors. The LLM bridge converts both kinds of
  failure to the orchestrator's string-valued `error` convention while
  retaining the original MCP error or result. A `requires_approval` tool
  response is likewise reported as `APPROVAL_REQUIRED`, with the original
  MCP result retained, rather than as an executed operation.
  Stdio and the internal WebSocket transport distinguish JSON parse errors
  from handler exceptions; the latter return a generic internal error with
  the valid request ID and do not produce responses to notifications.
  Exceptions escaping tool, resource, prompt, or request dispatch handlers
  receive generic client-facing messages; diagnostic details are logged.
  Exceptions during approved execution likewise return a generic failure;
  the approval claim is consumed and the failure is audited when configured.
  Tool-provided error payloads are passed through and are not sanitized.

- `DistributedGateway::proposeConfig()` applies a configuration locally only after its Raft proposal commits. Multi-node proposals fail closed until a real peer transport and healthy local Raft journal are configured; an in-process callback is not counted as replication.

- `APIGateway::handleRequest()` receives an HTTP request and a local-handler callback and returns an HTTP response.
- `APIGateway::Config` controls optional routing/admission features, request limits/timeouts, metrics, and API version checks. Runtime behavior depends on these settings and the dependencies supplied at construction.
- `AuthMiddleware` exposes configuration for JWT, Kerberos, mTLS, API-key, and token paths. Authorization returns `AuthResult`, including `authorized`, user/tenant context, and a reason.
- `PUT /entities/{key}` takes its canonical entity key from the URL. An
  optional JSON body `key` must be a string exactly matching that URL key;
  mismatch or a non-string value returns HTTP 400 before mutation. `POST
  /entities` requires a string body key and routes through the same canonical
  entity write path.
- `POST /entities/batch` accepts an `operations` array of 1–10,000 entity `put` or `delete` operations. Processed entity/index writes are submitted in one storage batch; invalid or failed operations can be excluded, and geo-index and CDC hooks are best effort. HTTP 200 and `success: true` may still include failed operations. Callers must inspect `total`, `succeeded`, `failed`, and any `errors`. This endpoint does not by itself establish RAID replication or a particular durability mode.
- **Entity CRUD authorization contract:** Authenticated entity GET/POST/PUT/
  DELETE and batch operations require the appropriate `data:read` or
  `data:write` scope, a verified principal tenant matching the database's
  configured sole tenant, and an explicit exact `PolicyEngine` grant for
  `collection:<table>` and action `read`, `write`, or `delete`. Empty local
  policy sets fail closed unless the configured OPA evaluator returns an
  explicit allow; if OPA is unavailable, native evaluation denies by default.
  An explicit `*` resource is permitted. Admin identity does not bypass tenant
  or collection checks. Configure the database
  owner with `HttpServer::Config::entity_tenant_id` or
  `THEMIS_ENTITY_TENANT_ID`; static role tokens must carry a server-configured
  tenant through `THEMIS_TOKEN_ADMIN_TENANT`,
  `THEMIS_TOKEN_READONLY_TENANT`, `THEMIS_TOKEN_ANALYST_TENANT`, or
  the existing `THEMIS_TOKEN_RAG_TENANT`.
  This is a single-tenant-per-database model, not per-record multi-tenant
  storage isolation. Existing rows are treated as belonging to the configured
  database tenant; do not share that database with other tenants. Other access
  paths require separate authorization review before claiming database-wide
  isolation.
- Unauthenticated entity CRUD is denied unless
  `HttpServer::Config::trusted_single_tenant_entity_crud` or
  `THEMIS_ENTITY_TRUSTED_SINGLE_TENANT=true` explicitly enables trusted
  single-tenant mode. This mode provides no tenant or collection isolation and
  is intended only for an isolated local developer database; the supplied
  `docker-compose.devdb.yml` binds published ports to `127.0.0.1`.
- Authenticated `POST /v2/documents` is denied until import keys can be mapped
  to canonical collections and receive the same tenant and policy checks. The
  unauthenticated trusted-local path remains a raw-key import and must not be
  exposed as a multi-tenant boundary.
- `GET /vector/index/config` reports `fallbackPersistenceSupported` alongside
  `hnswEnabled`. The fallback flag describes build/backend availability, not
  guaranteed success: encryption settings, vector fields, storage consistency
  and filesystem errors are checked by each persistence operation. Older
  servers may omit the field; clients must treat its absence as unsupported.
  See `src/index/IMPLEMENTATION.md` for fallback snapshot restrictions.
- `POST /vector/search` and `POST /vector/batch_insert` cannot verify model
  identities. They return HTTP 400 if `model_id` is present at the request
  level, or on any batch item or its `fields`, regardless of its value. A
  rejected batch has no vector-index side effects. Requests without that field
  still have **no model-identity protection**; other routes are not covered by
  this guard. Do not mix embedding models. Protected generations require
  authoritative-data reindexing and are not implemented yet.
- `POST /vector/batch_insert` validates items and uses a manager-owned batch:
  invalid items are counted, while accepted items commit together. Malformed
  or unreadable metadata-encryption policy, unavailable keys, or encryption
  failures return HTTP 500 before the batch write. A policy cannot specify the
  vector field as metadata. A vector encryption or SQ8 preparation error also
  fails the entire accepted batch before its write. Other batch failures return
  HTTP 500; a post-commit publication failure may leave storage committed and the manager
  invalidated. Pending earlier encrypted writes may already have committed.
  The manager does not fence other managers or raw writers.
- `BufferAPIHandler::handleVectorAddBuffered` requires a non-empty `pk` and a
  finite `embedding` array matching the initialized vector-index dimension.
  It rejects explicit `model_id` in the request or metadata. A success means
  enqueue, not durable commit, ANN visibility, or verified model identity; an
  size-triggered flush error may follow enqueue or commit and must not be
  retried by resubmitting the operation. An error stating "not enqueued"
  rejects the new operation before enqueue, although a capacity flush may
  already have committed earlier operations. This describes the handler, not a
  claim that a public HTTP route is registered.
- Vector buffer flush errors return HTTP 500 with reported partial progress.
  Queued operations can already have committed; clients must not re-enqueue
  them. A successful flush does not establish ANN consistency.
- The separate `BufferBinaryProtocolHandler` rejects vector add and update
  with `STATUS_PROCESSING_ERROR` without enqueueing. These operations remain
  unavailable until input validation and actual update semantics are implemented.
  A vector flush failure returns `STATUS_PROCESSING_ERROR`; a successful flush
  count alone does not establish ANN consistency.
- `POST /api/v1/llm/embed` requires the existing `llm` access gate and accepts
  a non-empty `text` of at most 1 MiB and optionally `model: "default"`.
  The response contains `embedding`, `dimensions`, and a `model_id` combining
  the model SHA-256 with the extraction algorithm. Invalid input returns 400;
  bodies over 2 MiB return 413 if they reach the handler, although the HTTP
  parser may reject a body earlier. An unavailable model returns 503, admission
  saturation returns 429, and backend failures return 500. Only identifiable
  llama.cpp backends are supported; model files must remain immutable while
  loaded. Rebuild an index when identity or dimension changes; never mix them.
- `HttpServer` enables JWT validation when `THEMIS_JWT_JWKS_URL` is set. Both `THEMIS_JWT_EXPECTED_ISSUER` and `THEMIS_JWT_EXPECTED_AUDIENCE` are required; incomplete configuration fails server construction. `THEMIS_JWT_TENANT_CLAIM` optionally selects the signed claim mapped to `AuthResult.tenant_id` (default `tenant_id`). Without the JWKS URL, JWT validation is not enabled by this bootstrap.
- `THEMIS_TOKEN_RAG` configures a static `rag_reader` identity with only `llm` and `data:read` scopes for deployments that need a dedicated RAG caller. Its value must differ from configured admin, readonly, and analyst tokens; a collision fails server construction.
- `THEMIS_TOKEN_RAG_TENANT` optionally binds that static RAG identity to one configured tenant. It is trusted server configuration, not a request-header value; it has no effect unless `THEMIS_TOKEN_RAG` is set. Without it, the RAG token has no tenant scope.
- The Analytics artifact HTTP adapter exposes `GET /api/v1/ml/artifacts`,
  `GET|PUT|DELETE /api/v1/ml/artifacts/{kind}/{model_id}/{version}`. It
  requires `analytics:artifacts:read` for GET and
  `analytics:artifacts:write` for PUT/DELETE, derives tenant scope from the
  authorized token result, and ignores `X-Tenant-ID`. Static admin, readonly
  and analyst role tokens receive the matching artifact scopes; optional
  `THEMIS_TOKEN_ADMIN_TENANT`, `THEMIS_TOKEN_READONLY_TENANT` and
  `THEMIS_TOKEN_ANALYST_TENANT` bind those configured tokens to a tenant.
  JWT callers use the verified tenant claim. Payloads are buffered under
  `THEMIS_MAX_BODY_BYTES`; the list cap is
  `THEMIS_ANALYTICS_ARTIFACT_MAX_PAGE_SIZE` (default 100). Responses are
  `no-store`. List cursors can be reused as URL-encoded query values; malformed
  escapes, duplicate decoded parameters and cross-tenant cursors return 400.
  PUT reports a corrupt existing active artifact as 500 and an existing active
  artifact above the current payload limit as 413 without integrity validation;
  a different verified payload or a tombstoned identity returns 409.
  This API stores opaque bytes only and does not validate model
  formats or enforce per-tenant storage quotas; it does not make artifacts
  available for inference.
- Query masking processes serialized JSON object/array result rows as structured
  values before re-serializing them. Masked rows remain valid JSON strings and
  field-based masking applies within them; scalar rows retain their existing form.
- JWT authentication establishes a verified identity and optional tenant claim, not a collection grant. HTTP RAG requires an explicit matching policy for authenticated non-admin callers; an empty policy set denies this route. Configure policies using `THEMIS_POLICIES_PATH` or `config/policies.yaml|yml|json`; native collection grants match the validated user ID (or an explicitly configured subject wildcard), action `data.read`, and the exact collection resource (or an explicitly configured resource wildcard). The existing LLM route gate also requires an `llm` policy for `/api/v1/llm/` when policies are configured. The existing default-allow behavior remains for other policy callers. Other PolicyEngine callers retain prefix matching, and policies remain first-match-wins. OPA results are honored as configured, so external policy rules must enforce exact collection matching themselves.
- HTTP RAG's collection-policy requirement applies only when authentication is enabled. Existing auth-disabled mode treats policy checks as advisory, and authenticated `admin` bypasses policy checks by design. Tenant filtering remains independent of collection authorization.
- The HTTP RAG route carries user and tenant identity from its successful `requireAccess()` decision into retrieval; it does not revalidate the bearer token to construct retrieval context.
- `POST /api/v1/llm/aql/rag` invokes `LLMAQLHandler::executeRAG()` over a request-local `QueryEngine` composed from the server's live RocksDB and index managers. It accepts `query` (required string), `collection` (default `default`), `top_k` (default 5, range 1–1000), `max_tokens` (default 512, range 1–4096), and optional `similarity_threshold` (finite number), `vector_field` (1–256 bytes), `temperature` (finite 0–2), and `top_p` (finite 0–1). It does not accept caller-selected tenant or LoRA identity. The authenticated context and tenant come from the same successful access decision; the collection predicate and required `data:read` policy bind retrieval to that exact collection. A valid W3C `traceparent` is propagated to inference; malformed or absent trace context is ignored.
- The AQL-backed RAG endpoint returns `{text, retrieval_attempted, collection, top_k}` on success. Invalid JSON/options return 400, denied scope or collection policy returns 403, missing retrieval dependencies return 503, cooperative deadline expiry returns 504, and other retrieval/inference failures return 500. QueryEngine and inference calls may not be interrupted while blocked, so the deadline is cooperative.
- `POST /vector/search` applies the server-configured `request_timeout_ms` (live value; `0` disables the timeout and leaves the search unbounded) as a cooperative deadline starting at handler dispatch, via `VectorApiHandler::handleSearch(req, RequestContext)` and `VectorIndexManager::searchKnn(..., context, &stop_reason)`. A stop returns 504 with no results; partial output is discarded, and result slicing/serialization is polled. Caller-supplied timeout headers or body fields are never trusted. Existing validation/auth/policy statuses are unchanged. The deadline and session peer-disconnect probe are cooperative: cache/storage scans poll, but synchronous ANN backend calls are checkpoint-only. When the peer closure is observed, the server suppresses the response write.
- `POST /api/v1/vector-index/{name}/rope/search` applies the live server-configured `request_timeout_ms` (`0` means unbounded) and connection peer-disconnect context to positional RoPE search. Request bodies over 2,000,000 bytes return HTTP 413; JSON decoding is checkpoint-only within that bound. Query-vector iteration polls while reading large arrays; the request context reaches `VectorIndexManager::searchWithRotation` and request-aware KNN. Observed cancellation/deadline returns HTTP 504 without partial results. The positional rotation and synchronous ANN calls remain checkpoint-only, while cooperative KNN scans poll; an observed peer closure suppresses the response write.
- `POST /search/fulltext` applies the same server-configured `request_timeout_ms` (live value; `0` disables the timeout) as a cooperative deadline beginning at handler dispatch. The request context reaches BM25 prefix scans and candidate/ranking loops; an observed stop returns HTTP 504 with no partial results. A valid search with no matching tokens/results remains HTTP 200 with `count: 0`; a missing full-text index remains HTTP 400 and is not reported as an empty result. Synchronous RocksDB reads and sorting are checkpoint-only. The session peer-disconnect probe reaches these poll sites; an observed disconnect suppresses response writing.
- `POST /search/fusion` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to its text and vector stages and the fusion/materialization loops. BM25 and request-aware KNN stop outcomes become HTTP 504 with no partial fusion response; valid no-match input remains HTTP 200 with `count: 0`. Synchronous RocksDB reads, ANN calls, and sorting are checkpoint-only. The session peer-disconnect probe is observed only at cooperative poll sites; an observed disconnect suppresses response writing.
- `POST /search/hybrid` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to base vector retrieval, graph expansion, result filtering, and response construction. An observed deadline/cancellation returns HTTP 504 without partial results; a valid no-match result remains HTTP 200 with `count: 0`. The legacy `ContentManager` behavior also maps an unavailable/uninitialized vector index, a missing text processor, or a base KNN status error to an empty result (HTTP 200); this degraded fallback is not evidence of a successful indexed search. The built-in `TextProcessor` fallback polls during tokenization/embedding; injected callbacks, vector ANN calls, graph neighbor/Dijkstra reads, whitelist scans, and sorting are checkpoint-only. The session peer-disconnect probe is observed at cooperative poll sites, and the response write is suppressed after disconnect.
- `POST /query` receives the live server-configured `request_timeout_ms` (`0` means unbounded) and the connection peer-disconnect probe. An observed server deadline/cancellation returns HTTP 504 and discards results; the existing body `timeout_ms` is a stricter per-query bound and retains HTTP 408 when it expires first. The explicitly enabled `allow_full_scan` path polls the storage scan and discards partial results. Indexed execution and synchronous storage/index operations are checked at stage boundaries and can overrun until they return; they are not described as interruptible.
- `POST /query/aql` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to AQL full-text scans, structural key-list intersection, score lookups, full-text result hydration, non-full-text `allow_full_scan` fallback collection/filtering, range-aware key processing/entity hydration, optimized equality plan checkpoints/key intersection/entity hydration. The request-aware full-scan fallback and optimized equality path process rows sequentially, poll cooperatively, and discard partial results on stop. Equality-plan selection checks cancellation before and after each index estimate, statistics access, sorting, cost-advice stage, and metrics emission; each individual estimate, sorting operation, statistics/cost operation, and metrics call remains synchronous. `allow_full_scan` does not bypass the indexed `FULLTEXT()` predicate. Structural equality/range index reads and sorting are checked at stage boundaries; the synchronous index operations themselves remain non-interruptible. An observed server deadline/cancellation returns HTTP 504 and discards partial results; the existing body `timeout_ms` remains an additional limit and continues to return HTTP 408 when it expires first. Caller-provided limits cannot extend the server deadline. AQL parsing, non-optimized indexed execution, result sorting, serialization, and synchronous storage/index calls remain checkpoint-only; the session peer-disconnect probe is observed at cooperative poll sites, and response writing is suppressed after disconnect.
- On the standard single-FOR, non-full-text `allow_full_scan` path, a checked
  prefix-iterator storage failure returns HTTP 500 with no result rows; its
  internal RocksDB details are logged, not sent in the response. Observed
  cancellation and deadlines retain their timeout responses. Other AQL paths and
  subsequent entity point reads do not gain this iterator-error guarantee.
- `server.aql_full_scan_entry_limit` in the `themis_server` startup JSON or
  YAML config sets an immutable per-scan entry budget; e.g.
  `server: { aql_full_scan_entry_limit: 10000 }`. It must be a non-negative
  integer representable by `size_t`; invalid values abort startup. The default
  is `0` (unlimited). YAML scalar conversion currently accepts integers only
  through the loader's signed 64-bit conversion. The effective value is logged at startup; changing it
  requires a restart, not `POST /config`. Embedded servers can set
  `HttpServer::Config::aql_full_scan_entry_limit` directly.
  The shared `QueryApiHandler` takes the stricter nonzero value from its
  startup configuration and any server-owned `RequestContext`; HTTP bodies,
  headers and WebSocket messages cannot raise it. HTTP/1, HTTP/2 and HTTP/3
  route `/query/aql` and `/api/aql` through that handler; WebSocket AQL,
  enhanced AQL, SSE and async jobs also invoke it. SSE reports AQL errors
  in an SSE error event; the async executor currently returns the error body
  as a job result rather than translating HTTP failure into job failure. Async jobs
  currently synthesize a request without `allow_full_scan`, as do enhanced
  AQL and SSE, so this does not add a way to enable fallback there.
  The standard non-full-text single-FOR fallback returns HTTP 400 with a
  resource error and no result rows when the cap is exceeded. `/query`'s
  separate structured-query full scans, multi-FOR/joins and subquery paths,
  indexed/FULLTEXT execution, AQL-backed RAG and ethics handlers, the wire
  protocol and independent gRPC/RPC/MCP/GraphQL query paths, and other work
  are not protected by this cap. It is not a global work or
  memory guarantee and does not authorize general MCP AQL queries.
- `server.aql_max_rows` and `server.aql_max_memory_bytes` set startup-only
  server-owned caps for AQL response rows and serialized body bytes. HTTP
  request fields can only reduce these caps. Zero disables a server cap; a
  zero or omitted request memory limit still selects the 256 MiB default.
  Invalid negative, fractional, string, boolean or platform-overflow values abort
  startup before storage or manager initialization. These are response
  boundaries, not measured peak heap limits and do not bound query, join,
  subquery, hydration or masking allocation.
- On the standard single-FOR projection path, top-level string arrays
  and empty arrays in JSON-format entities are returned as arrays. Missing
  fields remain `null`; JSON-looking string values are not interpreted as
  arrays. Binary entities and numeric or mixed arrays retain their existing
  behavior. The JSON source is parsed at most once per projected row when
  needed; malformed JSON fails rather than falling back to guessed values.
  This does not add array-filter support or establish query, import, or GitHub
  completeness. Cursor items on this path use the evaluated `RETURN` values
  and are truncated to the page size before masking; cursor tokens still use
  the underlying entity. Joins and other execution paths are not covered by
  this projection change. When configured, `max_rows` is checked against rows
  to be returned before JSON projection; cursor lookahead rows are not
  projected. This check does not bound the scan or the source-entity vector,
  which may already be fully materialized by QueryEngine. Both full-entity and
  expression projection poll the request context and body timeout before each
  returned row, returning the existing 504 or 408 without partial results when
  a stop is observed. A single row's JSON parse and expression evaluation
  remain non-interruptible. Cursor and non-cursor response JSON is materialized
  before serialization, but serialization stops before adding bytes beyond
  `max_memory_bytes` and returns HTTP 400 without partial results. The limit
  applies to serialized body length, not allocation capacity, and does not
  bound peak query, projection, masking, or response-JSON memory. Other AQL
  execution paths are not covered by this serialization limit except the
  early equality JOIN path. That path checks the resulting row count
  after `LIMIT`, and serializes the complete masked response (including
  `explain` metadata) under the byte limit. It does not bound JOIN work or
  materialization. Its fallback scans and hash build/probe/fanout loops poll
  the request context and body timeout; an observed request stop returns 504,
  while body timeout expiry returns 408, without partial rows. Synchronous
  indexed execution, individual storage calls and response construction remain
  checkpoint-only.
- On the standard indexed single-FOR cursor path, newly issued tokens contain
  the last row's primary key and collection, not its unprojected sort value.
  Continuation reloads that row using the relational key and extracts the sort
  field. If the row or field is missing, continuation currently returns an
  empty page. Tokens are not encrypted or bound to the query, and pagination is
  not a snapshot: changing or deleting rows between requests can change or
  interrupt results. A `LIMIT` count overrides `page_size` for each cursor
  page; cursor mode does not apply the `LIMIT` offset. Focused coverage checks
  ascending single-field range-index ordering, including ties, over three or
  more pages; it does not establish general cursor correctness.
- For the bounded HTTP search and AQL routes above, the session probe observes transport reset/error signals at cooperative polling sites. It does not interpret an orderly TCP half-close as cancellation, since a half-closed client may still be receiving the response. A reset/error detected during a non-interruptible backend call is acted on only after the next request-context poll.
- Core gRPC `ExecuteAQL` and `StreamQuery` derive a request context from `ServerContext` deadline and cancellation, and invoke the request-aware `IQueryEngine::execute` overload. Observed cancellation returns gRPC `CANCELLED`; deadline expiry returns `DEADLINE_EXCEEDED`; unary results are discarded on stop, and streaming stops when the request stops or `Write` fails. Engines using the interface's default overload remain checkpoint-only: an in-flight legacy execution is not interrupted, and any late result is discarded only after that call returns.
- The HttpServer bootstrap does not apply `THEMIS_JWT_SCOPE_CLAIM`; JWT scope authorization uses parsed `scope`/`scp` claims or configured role-to-scope mappings.

## AQL join failure contract

- The standard HTTP multi-FOR join route passes the live request context into
  both collection executions and the join loop.
- Deadline/cancellation stops discard join output and return timeout responses.
- Prefix scan errors in the shared join executor fail the join with no partial
  join rows. The HTTP route no longer treats an iterator failure as an empty or
  successful join.
- This does not add global work, row, byte or peak-memory limits to joins,
  subqueries or response hydration.

## Caller obligations and failure cases

- Configure and inject the checks required by the deployment; do not assume gateway features are active from the existence of an API alone.
- Inspect `AuthResult.authorized` before using its identity context, and preserve the denial reason where the caller reports or audits the result.
- Route/version normalization, admission rejection, and handler execution are separate branches; preserve the intended request path when changing one.
- Avoid assigning a universal HTTP status mapping unless it is defined by the changed handler or response code.

## Validation references

Use `tests/server/test_api_gateway.cpp`, `test_server_contract_hardening_focused.cpp`, and `tests/server/test_rag_collection_policy.cpp` for the HTTP RAG auth, tenant-isolation, and AQL-backed route contract.

See `IMPLEMENTATION.md` for source mapping and `MODULE_GUIDE.md` for maintainer workflow.
