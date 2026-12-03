---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "ROADMAP.md"
  - "FUTURE_ENHANCEMENTS.md"
  - "../../include/server/api_gateway.h"
  - "../../include/server/auth_middleware.h"
  - "../../include/server/http_server.h"
  - "../../include/server/route_auth_policy.inc"
  - "../../include/server/chunked_response_writer.h"
  - "../../include/query/aql_parser.h"
  - "../../include/query/aql_runner.h"
  - "../../include/server/mcp_server.h"
  - "../../include/server/postgres_session.h"
  - "../../include/server/vector_api_handler.h"
  - "../../include/themis/base/hot_reload_manager.h"
  - "../../src/main_server.cpp"
  - "../../src/server/entity_api_handler.cpp"
  - "../../src/server/chunked_response_writer.cpp"
  - "../../src/server/mcp_server.cpp"
  - "../../src/server/postgres_session.cpp"
  - "../../src/server/query_api_handler.cpp"
  - "../../src/query/aql_parser.cpp"
  - "../../src/query/aql_runner.cpp"
  - "../../src/server/vector_api_handler.cpp"
  - "../../tests/test_postgres_wire.cpp"
  - "../../include/index/vector_index.h"
  - "../../src/index/vector_index.cpp"
  - "../base/hot_reload_manager.cpp"
  - "../../src/sharding/shard_repair_engine.cpp"
Related_Milestone: "DOC-WEEKLY-2026-W46"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Server Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The server module composes gateway routing, middleware enforcement, endpoint dispatch, stream/session handling, and operational server surfaces into the client-facing runtime boundary of ThemisDB.

## Provider / consumer boundary

**Current:** `HttpServer` provides listener, dispatch and session services
to clients, while consuming storage, index, transaction and CDC collaborators.
`McpServer` provides registered tools/resources/prompts to its transports;
[`attachDatabase`](mcp_server.cpp) also constructs its own query and index
collaborators. Its `ToolHandler` accepts JSON arguments, not a trusted request
context; [`start` and `stop`](../../include/server/mcp_server.h) have explicit
lifetime limits and `stop` does not join in-flight handlers. The HTTP route
enum and default MCP tools are centrally maintained. OpenAPI registry metadata
or `APIGateway::registerHandler` alone does not establish production dispatch.
The current default MCP registrations contain no `plugin_list`, `plugin_load`,
`plugin_unload`, `llm_model_list` or `llm_model_status` tools. The optional
`attachOrchestrator` path registers only `llm_orchestrate` and
`llm_list_modes`; no call site for it was found in the inspected host
composition. `HttpServer` creates `McpServer` and attaches the database when
MCP is enabled, but does not attach an orchestrator. The claimed Group 3
management surface is therefore not source-backed; see
[SVR-MCP-EXT-01](ROADMAP.md#mid-term-6-12-months).

The default MCP tool set also contains none of the Group 4 operations:
`health_check`, `metrics_snapshot`, `shard_status`, `compaction_trigger` or
`connection_pool_status`. `MonitoringApiHandler`, `HealthErrorService` and
`ShardRepairApiHandler` are separate server surfaces, not MCP providers.
When HTTP auth is enabled, shard-repair health and mutation routes use
`admin:sharding:read` and
`admin:sharding:write`, respectively; the proposed generic MCP `read`/`admin`
scopes do not establish an equivalent authorization contract. No concrete
MCP provider is established for compaction or connection-pool status. See
[SVR-MCP-OPS-01](ROADMAP.md#mid-term-6-12-months).

The Group 5 update/backup operations are also absent from the default MCP
tools; custom host registrations remain possible. `UpdateApiHandler` is an
HTTP adapter to `utils::UpdateChecker` for status, manual checks and
configuration; it does not expose pending
migrations, applying them or rolling them back. `BackupManager` and
`CloudBackupCoordinator` exist, but the storage and sharding roadmaps still
record unsafe/incomplete restore outcomes, so their presence does not establish
a safe MCP backup capability. Do not use the proposed confirmation token as
authorization; bind approval to trusted identity and the exact operation.
Track separate update and backup boundaries in
[SVR-MCP-UPD-01 and SVR-MCP-BKP-01](ROADMAP.md#mid-term-6-12-months).

The Group 6 audit/security tools are also absent from the default MCP set.
[`AuditApiHandler`](audit_api_handler.cpp) is an HTTP-side log reader, not an
MCP authorization provider: [`handleAuditQuery`](http_server.cpp) requires
`audit:read` when auth is enabled, but the handler does not receive caller
identity and accepts a request-supplied `user` filter. Its result includes
old/new values and session/IP/error fields. The reader materializes and sorts
the whole log before paging; a missing file appears as an empty result and
malformed lines are skipped. Caller-scope filtering, field minimization,
bounded paging and explicit incomplete/unavailable outcomes remain
requirements, not implemented guarantees. [`AuthMiddleware`](../../include/server/auth_middleware.h)
exposes token validation and scope authorization, but `ToolHandler` receives
JSON only. Define a trusted principal path before publishing audit or
permission tools; do not turn `token_validate` into an unrestricted token
oracle. No provider was found for `security_scan_status`. Track this boundary in
[SVR-MCP-SEC-01](ROADMAP.md#mid-term-6-12-months).

The Group 7 schema tools are registered but not behavior-complete.
`schema_diff` always returns `diff_available=false` with empty deltas and
ignores its version inputs, despite separate schema-version/diff APIs.
`schema_validate` checks only required non-null fields, not the declared
property type. `explain_query` returns an empty plan with cost `0` without
calling a planner; the separate AQL explain API is not connected. Existing
shape-only tests do not close these contracts; direct MCP validation coverage
is limited to unavailable schema and required/null fields. Track provider
wiring, truthful output and real-ingress tests in
[SVR-MCP-SCHEMA-01](ROADMAP.md#short-term-3-6-months).

The Group 1 graph tools are also incomplete: the default set registers
`kg_neighbours`, `kg_shortest_path` and `kg_node_properties`, but not the
planned `kg_subgraph`. The graph handlers build AQL and call the MCP
`toolQuery` handler; `kg_neighbours` caps mapped output only after the full
query result is returned, while `kg_shortest_path` does not apply its
`max_hops` value to traversal. This couples one tool handler to another
handler's response envelope and does not bound backend work. The separate
[`kg_node_properties` raw-read issue](ROADMAP.md#in-progress) also remains:
its optional collection does not scope the initial raw-key read. See
[SVR-MCP-GRAPH-01](ROADMAP.md#short-term-3-6-months).

The Group 2 vector/search tools are registered but have no successful
end-to-end path in the inspected default handlers: semantic search passes
nonempty `bind_vars` that `toolQuery` rejects, while builds without LLM support
fail before query execution. Hybrid and RAG depend on that same failing path;
the hybrid lexical leg is `CONTAINS` with a constant score, and the RAG
`rerank` option only re-sorts existing scores. `attachDatabase` does not
construct a vector index manager, and `vector_index_list` reports generic
index metadata as `"ready"` without checking runtime state. The search unit
file's JSON/math fixtures do not invoke these handlers. See
[SVR-MCP-VECTOR-01](ROADMAP.md#short-term-3-6-months).

The base MCP `query` tool has no explicit execution or result budget:
`toolQuery` calls `executeAql()` without `RequestContext` or
`QueryResourceLimits` and returns the complete result. `handleToolsCall` then
serializes the handler JSON into text before the enclosing JSON-RPC response
is serialized, with no MCP output-byte ceiling. The query module's
`executeAqlWithLimits()` checks rows and serialized size only after execution
returns; that API alone does not bound backend work or peak result memory. See
[SVR-MCP-QUERY-01](ROADMAP.md#short-term-3-6-months).

MCP `inputSchema` is currently an advertisement, not a dispatch contract:
`registerTool` stores it and `tools/list` returns it, but `handleToolsCall`
does not validate arguments against it. The call path only requires an object
and then invokes the handler; omitted arguments become an empty object.
Consequently, required/type/range constraints depend on each handler's local
checks. Existing dispatch coverage rejects non-object arguments, while the
network test checks only the advertised schema type. Track shared validation,
invalid-params behavior and real handler-not-invoked tests in
[SVR-MCP-TOOL-01](ROADMAP.md#short-term-3-6-months).

Prompt contracts have a similar but transport-specific gap. The stdio, SSE
and standalone WebSocket callbacks installed by `McpServer::start` call
`handleRequest`, which returns prompt argument schemas as registered. HTTP and
HTTP-hosted WebSocket ingress call `handleProtocolRequest`, which converts
those JSON-Schema objects to MCP prompt argument descriptors. Prompt handlers
do not validate their registered contracts; `simple_query` expects an integer
`limit`, while `complex_query` and `entity_operation` ignore their declared
arguments. See
[SVR-MCP-PROMPT-01](ROADMAP.md#short-term-3-6-months).

The handshake/capability contract also varies by adapter. The
`McpServer::start` dispatcher uses `handleRequest`: its legacy `initialize`
response hardcodes protocol version `2024-11-05` and disables all three
`listChanged` flags, while its `server/discover` response has empty capability
objects. Stateless `handleProtocolRequest` rejects `initialize`; HTTP ingress
then mutates `server/discover` to advertise tools/resources/prompts
`listChanged=true`. Tests cover the HTTP discover flags and only the presence
of capabilities in direct initialize, not their equivalence or whether each
transport can deliver the advertised notifications. The public MCP API
specification still describes initialize on stdio and WebSocket without this
distinction. See
[SVR-MCP-CAP-01](ROADMAP.md#short-term-3-6-months).

The three MCP registry-list handlers also return complete in-memory maps:
`tools/list`, `resources/list` and `prompts/list` ignore request params and
build every response entry while holding `registry_mutex_`. Their public
registration APIs have no configured item ceiling, and responses contain no
`nextCursor`. This is currently small for the default resources/prompts, but
optional providers and runtime registration make response size and lock time
scale with registry growth. MCP defines opaque-cursor pagination for these
operations; see
[SVR-MCP-PAGE-01](ROADMAP.md#short-term-3-6-months).

Default MCP resources also need a truthful provider contract.
`resourceMetadata` hardcodes supported operations that include raw entity and
index tools removed from network MCP. `resourceSchema` returns an error object
with empty schema arrays when its manager is unavailable, but
`handleResourcesRead` still wraps that object in a successful content result.
The `schema://database` resource calls `SchemaManager::toJSON` without
consulting the optional metadata-provider authorization check used by the
HTTP schema path; the existing schema-authorization P0 must cover this
resource as well. See
[SVR-MCP-RES-01](ROADMAP.md#short-term-3-6-months).

**Target:** Compose explicit module operations into HTTP/MCP adapters; publish
only individually approved capabilities, preserve edge policies, and drain
requests before destroying their dependencies. Do not equate transport
composition with inheritance, a service locator, or a new wrapper per method.
The [implementation plan](MODULAR_SERVER_IMPLEMENTATION_PLAN.md) records
the migration, security, compatibility, testing and rollback gates.
RPC/gRPC and wire servers follow the same provider/consumer role model as HTTP
and MCP; the first HTTP/MCP slice is a rollout choice, not a server hierarchy.
Plugin admission and operation authorization are independent gates, as
specified in that plan. No signing or registry entry alone publishes an API.

The current module-admin binding is narrower than the host comments suggest:
[`main_server.cpp`](../main_server.cpp) registers startup-loaded modules with a
local `HotReloadManager`, but injects only `ModuleLoader` into `HttpServer`.
In HTTP-enabled builds, that loader is injected even when `modules.directory`
is absent: the setting gates startup directory scanning, not the manual
load-route dispatch. The load route accepts a caller-supplied path and invokes
the loader subject to its admin check and verifier policy, so the log claiming
dynamic plugin loading is disabled does not describe the route's availability.
The HTTP admin load/unload routes call `ModuleLoader` directly; there is no
HTTP reload operation, and post-start HTTP loads are not registered with that
manager. The source comment's “zero-downtime” wording is also inaccurate:
[`HotReloadManager::reloadModule`](../base/hot_reload_manager.cpp) unloads the
old and temporary modules before the final canonical load, creating an
availability gap; restoration after final-load failure is best-effort. The
host contract and acceptance tests are tracked in
[SVR-EXT-01](ROADMAP.md#in-progress) and the [base architecture](../base/ARCHITECTURE.md).

The JSONL export route is a separate extension path: `HttpServer` constructs
and dispatches `ExportApiHandler` for `POST /api/v1/export/jsonl_llm`, whose
handler calls `plugins::PluginManager::instance().loadPlugin("jsonl_llm_exporter")`.
That manager's `loadPlugin` only looks up an already-discovered manifest entry;
discovery requires `scanPluginDirectory`. The inspected `main_server.cpp` does
not scan or auto-load this manager, and the checked-in exporter manifest sets
`auto_load` to false. Thus the route's handler is composed, but successful
plugin availability is not established by the inspected host bootstrap.
Separately, the handler's optional export-policy pointer is not bound on this
HTTP path: `HttpServer` owns `themis::PolicyEngine`, while the handler expects
`themis::governance::PolicyEngine`, and the host only installs the audit
logger. The request's `requesting_user` comes from the body, and the exporter
guard is reached only after the handler has scanned storage into entities.
The handler's admin-token check is a distinct control; it does not establish
per-collection policy authorization before the scan. This path is distinct
from `ModuleLoader` and the export-format factory registry.

The POST is synchronous: after scanning and exporting, the handler reads the
entire temporary file into one `string_body` and deletes it. Although a
`GET /api/v1/export/{id}/status` route is advertised, the inspected POST never
creates an entry in `export_jobs_`, so that status handler currently has no
producer for JSONL requests.

Track plugin bootstrap in
[SVR-EXT-02](ROADMAP.md#in-progress), coordinated with
[plugin admission](../plugins/ROADMAP.md#in-progress), and track trusted
identity, pre-scan authorization and policy-provider binding in the
[exporter follow-up](../exporters/ROADMAP.md#provider-consumer-follow-up-proposed).

The HTTP `/stats` and MCP `get_stats` candidates do not currently consume the
same operation: HTTP composes server counters and RocksDB statistics, whereas
MCP reads metadata through its own `SchemaManager`. Their response shapes and
edge policies differ. The [plan's candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#stats-candidate-inventory)
records the evidence and leaves the shared-slice selection open.
By contrast, HTTP `/api/v1/schema` and MCP `get_schema` both invoke
`SchemaManager::toJSON()` on separately owned managers; they differ in
authorization, response envelope and cache state. The
[schema candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-candidate-inventory)
specifies the prerequisites before treating this as a shared vertical slice.
The [RPC/wire inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-across-rpc-and-wire)
distinguishes per-collection RPC metadata from full-schema reads and the two
different wire implementations; it does not assert optional listeners are live.

For the entity HTTP path, `HttpServer` dispatches to `EntityApiHandler`, which
holds a `RocksDBWrapper` and index/transaction collaborators directly; it does
not universally pass through `StorageEngine`. `handleGet` maps the wrapper's
empty optional to HTTP 404, including backend read failures. The
`POST /v2/documents` NDJSON handler currently ignores the boolean return from
`put` and increments its inserted count when the call returns normally. These
are current implementation limits, not desired API guarantees. See
[`entity_api_handler.cpp`](entity_api_handler.cpp) and the
[storage architecture](../storage/ARCHITECTURE.md).

HTTP, MCP, JSON wire, JSON RPC and gRPC entity reads do not currently use one
key mapping. The [entity-read inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#entity-read-inventory)
also records a graph tool that still calls the raw MCP read helper after
`get_entity` is unregistered. Network MCP's admin/peer checks remain separate;
actual deployment exposure has not been established.

The target is a thin transport boundary over explicit, shared operation and
error contracts, with authentication and HTTP response mapping remaining at
the edge. This does not require adding a pass-through wrapper or imply that
all entity, batch and query endpoints already share one write path. Tasks and
integration requirements are in [ROADMAP.md](ROADMAP.md).

`handlePut` commits the primary entity through `SecondaryIndexManager` before
parsing and enforcing the requested write concern. The wait is skipped when
the replication coordinator is absent or the feature is disabled; an
unrecognized concern is parsed as ONE. When waiting fails, the response is an
error after the primary write may already have committed. The separate RAID
strategy has its own rules. See [`entity_api_handler.cpp`](entity_api_handler.cpp)
and [sharding architecture](../sharding/ARCHITECTURE.md); do not infer a
replica-durability guarantee from a successful primary write.
The ordinary `SecondaryIndexManager::put()` call uses its `WriteBatchWrapper`
path, not `TransactionWrapper`; local sync/durability therefore depends on the
storage write options and is not guaranteed by the handler's success response.
See the [storage architecture](../storage/ARCHITECTURE.md) and its local
commit-durability task. The separate isolation and uniqueness contract for
these direct entity PUT/DELETE callers is owned by the
[index write-boundary documentation](../index/ARCHITECTURE.md#secondary-index-write-boundary)
and [index roadmap](../index/ROADMAP.md); atomic batch commit is not transaction
isolation.

The `themis_server` bootstrap constructs `RocksDBWrapper` directly in
[`main_server.cpp`](../main_server.cpp). Its selected `storage` configuration
maps memory-table/cache, BlobDB, parallel-tuning and compression fields, but
not `force_sync_on_write` or `wal_bytes_per_sync`; the wrapper defaults
therefore leave per-write sync false and periodic WAL syncing disabled. Edition
YAML values do not become effective merely by being present in a selected file.
The startup mapping and its validation are tracked in the [server roadmap](ROADMAP.md),
with durability semantics owned by the [storage roadmap](../storage/ROADMAP.md).

Entity PUT/DELETE records CDC after the primary change and logs recording
failures without failing the request. Batch CDC iterates validated operations
after commit, not only the operations whose index staging succeeded.
CDC-enabled PUT/DELETE/batch also capture before images through
`RocksDBWrapper::get()`, which collapses a missing key and a backend read
failure to `nullopt`; the batch read is outside the `WriteBatch`. An absent
snapshot therefore does not prove that the entity was absent at mutation time.
The batch handler can also commit partial writes from an operation it marked
failed, and its index overloads read committed database state rather than
earlier staged operations. The batch PUT path does not run the single PUT
schema-encryption branch. Geo hooks are best-effort and ordered differently
for single versus batch writes; DELETE probes `entity:` for geo cleanup while
its primary deletion targets `rel:`. These are source-level failure paths,
not claims of reproduced corruption.
PUT's enabled schema-encryption path logs some dependency and encryption
failures yet continues the write. When CDC is enabled, its event value and
after-snapshot use the original request body even when primary-field encryption
succeeds; the non-ONE replication branch also supplies that body to its logical
WAL entry. These are configuration-dependent source paths, not evidence about
any deployment's exposure or storage encryption. See the
[protected-field task](ROADMAP.md).

On reads, both `EntityApiHandler::handleGet` and the query-result path can use a
stored `<field>_group` value to request a group DEK without checking it against
the verified request groups. The route-level `data:read` decision is not that
field-level membership check, and `PKIKeyProvider::getGroupDEK()` both lacks
caller context and may create a key on absence or a collapsed storage-read
failure. Per-field decrypt failures are logged and swallowed while the entity
GET and query response can still report
`"decrypted": true`; the handlers also need an explicit dependency/error
contract for decryption. See the [server read-decryption task](ROADMAP.md) and
the [security key-lookup task](../security/ROADMAP.md).

`HttpServer` passes a request `RequestContext` to `QueryApiHandler::handleQuery`,
but ordinary optimized and non-optimized execution branches use requestless
query methods, with handler timeout checks only immediately before and after
the synchronous operation. The explicit full-scan fallback is the branch that
forwards the context. The same handler parses range and ordering constraints,
but its default optimized path passes only ordered equality predicates to
execution. Both behaviors are tracked in the [server](ROADMAP.md) and
[query](../query/ROADMAP.md) roadmaps.

The collection-query `stream` option is also buffered: results are materialized
as entities and JSON values, then the chunked writer builds fragments and a
complete encoded `string_body` before returning. `Transfer-Encoding: chunked`
does not establish incremental network writes or result-size-independent
buffering; see the [bounded query-response task](ROADMAP.md).

`ChangefeedApiHandler`'s fallback event-driven SSE queue can drop oldest
events at capacity and tracks delivered events only after the stream run;
the code does not establish end-to-end at-least-once delivery for this path.
When the injected writer is absent, `AsyncSSEStream::run` subscribes to live
events rather than replaying `from_seq`, sleeps in the handler, and appends
to an in-memory response body returned only after the run ends. This path
does not establish incremental network streaming or cursor-based catch-up.
See the [CDC architecture](../cdc/ARCHITECTURE.md) and
[`changefeed_api_handler.cpp`](changefeed_api_handler.cpp).

With WebSocket enabled, the server validates dedicated `/v2/changes` and
`/v2/cdc/stream` upgrades using `cdc:subscribe`. In both TCP and TLS rejection
branches it prepares an HTTP error but returns without scheduling `doWrite`.
The generic WebSocket route checks token validity at upgrade, but
`WebSocketSession::processMessage` accepts CDC subscribe frames without a
separate `cdc:subscribe` check. Dedicated upgrade identity is not passed into
that session's CDC filtering. The HTTP changefeed GET/SSE/ACK handlers use
scope checks and caller-supplied prefixes or consumer IDs; they do not call
the tenant-resolving helper. These paths do not establish tenant/collection
isolation or revocation handling. See [`http_server.cpp`](http_server.cpp),
[`websocket_session.cpp`](websocket_session.cpp), and
[`changefeed_api_handler.cpp`](changefeed_api_handler.cpp).

`WebSocketManager` owns sessions in a `shared_ptr` map. The inspected server
source has no caller of its `removeSession`; disconnect marks a session
inactive, while `closeAll` clears the map. The CDC poll scans this map, and
`isSubscribedToCDC` reads `cdc_subscribed_` without the mutex used by its
writers. This makes connection-churn bounds and multi-worker synchronization
open concerns rather than measured resource guarantees.

### Process bootstrap and dependent-worker shutdown

The `themis_server` executable is built from [`main_server.cpp`](../main_server.cpp).
Its `main()` is the composition root for RocksDB, indexes, transactions,
`HttpServer`, retention and optional shard-repair workers. This is direct
composition, but process-owned workers are not all part of the HTTP server's
request-lifetime accounting. The same entrypoint also parses configuration,
constructs providers, starts services and owns signal/shutdown sequencing.
Keeping the composition root centralized is appropriate; mixing all lifecycle
and configuration logic in one large `main()` obscures dependency ordering and
failure cleanup. Prefer named startup/shutdown phases and small owners with
explicit dependencies, not a generic service registry or pass-through facade.

On shutdown, `HttpServer::stop()` drains its tracked requests and RAG workers,
then its resource-lifetime state shuts down the vector index and closes
RocksDB when RAG leases are idle. `main_server.cpp` currently calls this before
signaling and joining the retention worker; the retention callback captures
the database and can enumerate or delete records. The repair engine is stopped
only after the database and other host pointers are reset. Its worker functions
capture `this`, while `stop()` uses a bounded join that can return with the
worker still running. These source paths create a possible teardown race and
owner-lifetime hazard; no runtime reproduction is claimed. HTTP request drain
coverage does not prove process-wide worker quiescence.

The retention loop checks its stop flag between one-minute sleeps. The current
sleep count simplifies to `max(1, retention_interval_hours)`; with the default
24-hour interval, shutdown can wait up to 24 minutes for that worker to observe
the stop request. The [server roadmap](ROADMAP.md#process-worker-and-storage-shutdown)
and [sharding roadmap](../sharding/ROADMAP.md#repair-worker-lifetime-and-inventory)
track the host ordering and repair-worker contracts separately.

## Komponenten

1. Request lifecycle plane
- HTTP server ingress, request parsing, middleware execution, and handler dispatch behavior

2. Endpoint plane
- administrative, data, governance, observability, and specialized API handler behavior

3. Session and protocol plane
- WebSocket, MQTT, PostgreSQL-wire, and gRPC service behavior owned by the server runtime
- Opt-in MCP networking is owned by `HttpServer`: `POST /mcp` uses the
  2026-07-28 stateless request contract, and `/mcp/ws` is a ThemisDB-specific
  JSON-RPC WebSocket transport. Both require admin authentication and apply
  configured `mcp.request` policies on `/mcp` using the accepted socket peer,
  never forwarded IP headers. Missing verified peer context fails closed;
  behind a proxy the policy sees the proxy address. Requests
  with an Origin header require an exact configured allowlist match, and
  non-TLS exposure is restricted to loopback. Ordinary HTTP responses use finite
  SSE; `subscriptions/listen` streams supported registry list changes, with a
  64-session bound, disconnect cancellation and bounded shutdown. Stream events
  are reauthorized against current token and policy state before sending.
  Idle streams also recheck authorization every five seconds on a bounded
  worker pool; callback runtime is not preemptible, so this is not a strict
  revocation deadline. Resource-update subscriptions are not supported:
  `subscriptions/listen` validates `notifications.resourceSubscriptions` as
  strings but omits the field from its accepted filter. The stream emits
  `notifications/resources/list_changed` for registry revisions only; it has
  no per-URI update path, and the MCP dispatcher does not handle
  `resources/subscribe`. A request containing only `resourceSubscriptions`
  is acknowledged with an empty filter and occupies a bounded stream slot
  while the 250 ms revision poll continues without producing events.
  Graceful TLS closure attempts close-notify
  within the shutdown deadline. These paths are not a production-readiness or
  standard-WebSocket interoperability claim.
  HTTP TLS configuration is loaded from the `server` configuration object.
  `tls_min_version` sets a protocol floor; the optional `tls_cipher_list`
  configures TLS 1.2 ciphers, not TLS 1.3 ciphersuites. TLS credential reload
  retains the active context when the replacement cannot be initialized.
- Windows MCP stdio pipe input uses one bounded poll per Asio handler, an idle
  timer, and a per-transport strand. A generation owns its timer and line
  buffer; pending callbacks hold weak references and stop invalidates the
  generation. A process-wide claim excludes competing StdioTransport pipe
  readers. Callers must also exclude external readers of the borrowed handle.
  An already selected handler can outlive stop; new polls on the same
  transport follow it on the strand. Windows responses use a process-wide
  stdout broker with a 16 MiB frame limit and 64 MiB queued-byte limit, so
  `send()` confirms queue acceptance rather than delivery. Stop removes queued
  frames for that transport generation and attempts to cancel an active
  synchronous write, waiting up to 250 ms; cancellation is not guaranteed to
  complete within that interval. An active-write cancellation, write failure,
  or queue/frame overflow permanently fails broker output to prevent a new
  frame from following a possibly partial frame. The broker does not isolate
  unrelated stdout writers. Console/file input and POSIX readers remain
  separate blocking paths; this is not an MCP production-readiness claim.
  Prior 19/19 evidence is retained only as a prior diagnostic snapshot and is
  not a validation of the new branch or MCP/TLS production readiness.

## Schnittstellen

| Contract | Behavior |
|---|---|
| ingress contract | explicit request acceptance, parsing, and dispatch semantics |
| middleware contract | bounded auth, rate-limit, and overload-control behavior |
| endpoint contract | handler-local API behavior behind shared server lifecycle control |
| session contract | explicit protocol/session behavior for server-owned transports |

## Fehlerpfade und Resilienz

- request rejection and overload behavior remain explicit through middleware and health signaling.
- endpoint failures remain bounded to handler and response paths rather than widening into transport control.
- protocol/session failures remain observable through server-owned runtime surfaces.

## Retry, Timeout, and Graceful-Shutdown Patterns (Phase 5, Q3 2026)

Phase 5 hardening delivered two runtime resilience patterns that are now part of the production architecture:

- **P5-S01 Wire-protocol retry** — exponential-backoff retry with configurable `max_retries`, `base_delay`, global budget cap, and optional jitter. Retry eligibility is gated at the transport layer (kTransient only; kFatal/kInvalidArg fail-fast). Per-request retry-count tracking is thread-safe with explicit reset semantics. Evidence: 16 deterministic WSR tests in `tests/server/test_server_phase5_hardening.cpp`.
- **P5-S02 HTTP timeout and graceful-shutdown drain** — per-request deadline enforcement (kTimedOut on deadline overrun); server lifecycle state machine (kRunning → kDraining → kStopped) with explicit in-flight drain before stop; idle-connection and keepalive-timeout recycling. Evidence: 12 deterministic HST tests in `tests/server/test_server_phase5_hardening.cpp`.

These patterns are covered by 8 benchmark release gates SVR-01..SVR-08 in `benchmarks/server/bench_server_hotpaths.cpp`.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)

| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| `query` | `include/query/aql_runner.h`, `include/query/aql_parser_service.h` | AQL query execution and parse dispatch |
| `transaction` | `include/transaction/transaction_manager.h`, `include/transaction/distributed_transaction_manager.h` | API-driven transaction lifecycle |
| `storage` | `include/storage/rocksdb_wrapper.h`, `include/storage/storage_engine.h` | Direct storage access for admin/data endpoints |
| `sharding` | `include/sharding/shard_router.h`, `include/sharding/adaptive_shard_router.h` | Request routing to correct shard |
| `llm` | `include/llm/lora_framework/lora_orchestrator.h` | LoRA fine-tuning API handler (`lora_api_handler.cpp`) |
| `rag` | `include/rag/` | RAG query and ingestion API endpoints |
| `search` | `include/search/` | FTS and search API dispatch |
| `index` | `include/index/` | Index management endpoints |
| `graph` | `include/graph/` | Graph traversal API endpoints |
| `security` | `include/security/` | AuthN/AuthZ enforcement via middleware |
| `auth` | `include/auth/` | Token validation and scope mapping (`auth_middleware.h`) |
| `cache` | `include/cache/` | Cache admin and data-cache API surfaces |
| `cdc` | `include/cdc/` | Change-feed and CDC streaming endpoints |
| `analytics` | `include/analytics/` | Analytics and reporting API endpoints |
| `content` | `include/content/` | Content API handler dispatch |
| `plugins` | `include/plugins/` | Plugin lifecycle and registration API |
| `maintenance` | `include/maintenance/` | Maintenance job scheduling and status API |
| `network` | `include/network/` | Underlying transport for WebSocket / MQTT / gRPC sessions |
| `timeseries` | `include/timeseries/` | Time-series query and ingestion endpoints |

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `llm` | `src/llm/mcp_tool_bridge.cpp` → `include/server/mcp_server.h` | LLM-side MCP tool integration |

---

## Integration Points

### Critical Integration: Query Dispatch
**Files:** `include/server/api_gateway.h`, `src/server/api_gateway.cpp`, and the configured local handler.
**Contract:** `APIGateway::handleRequest()` performs optional authentication, configured rate limiting and load shedding, version-path normalization, route selection, then calls the local handler or configured shard path. Query parsing and execution belong to the selected handler and query modules; the gateway does not directly invoke `AqlRunner`.
**Failure Mode:** The gateway returns explicit responses for its own auth, admission, and routing failures. Handler-specific query errors and transport responses are determined by those downstream components.

### Critical Integration: Auth Middleware → Security / Auth
**Files:** `include/server/auth_middleware.h` ↔ `include/auth/` + `include/security/`
**Contract:** `AuthMiddleware::authorize(token, required_scope)` returns an `AuthResult`; callers must check `authorized` before using its identity context. The gateway and individual HTTP routes invoke auth according to their configuration and route logic; there is no module-wide `AuthMiddleware::process()` stage.
**Failure Mode:** The caller determines the response mapping for a denied result. Do not assume one status code for every route or that auth is enabled globally.

**E2E identity boundary:** Route policy can authenticate a bearer or connection,
but it does not by itself create one immutable request context consumed by
entity, query/AQL, transaction, vector, temporal, timeseries, CDC, graph, RAG
and admin handlers. Several handlers verify the token again or read
caller-selected `X-Tenant-ID`, `X-User-ID` or collection fields. The target
is one server-created verified principal `{principal, tenant, scopes, groups,
auth_source}` with route-independent validity checks. Resource authorization
and tenant isolation must occur before the selected handler performs reads,
scans or writes. Request/body/header values may supply operation parameters,
but not replace the verified identity or scope. Authentication-disabled and
admin-bypass deployments require an explicit deployment contract; they must
not be described as tenant-isolated or as evidence of per-resource policy.

**Cache admin boundary:** `HttpServer` constructs a separate
`AdaptiveQueryCache` for `CacheAdminApiHandler`, while `QueryCacheManager`
may create another adaptive instance. The inspected cache-admin handler has
local scope checks, but the host previously supplies its auth middleware
before initialization and the cache-admin route cases do not add a
`requireAccess` bridge. The composition and real-ingress auth behavior are
therefore open P0 work. The AdaptiveQueryCache L3 key path also needs
cross-tenant review; tenant isolation in L1/L2 does not by itself establish
tenant isolation at the RocksDB cold tier. Track both boundaries in
[`src/cache/ROADMAP.md`](../cache/ROADMAP.md) and
[`src/server/ROADMAP.md`](ROADMAP.md).

`QueryAqlPost` has a static `data:read` route scope, and `HttpServer` passes a
cooperative `RequestContext` into `handleQueryAql`. That context carries
deadline/cancellation, not the verified principal's resource grants. The
handler takes table names from AQL and constructs `QueryEngine` with concrete
storage/index references. Although `QueryEngine` exposes an optional
collection-access checker, this handler path does not install one or perform a
collection/table authorization check before those reads. Do not treat route
scope as per-table isolation; the
[server authorization task](ROADMAP.md) requires resource denial before any
backend read or scan. This handler calls the query-only `AQLParser::parse`;
DML parsing/execution is implemented by the separate transaction-block runner
and is not dispatched by this route. The `data:read` policy is therefore
insufficient for table isolation, but this path is not itself an HTTP mutation
endpoint.

**GraphQL operation boundary:** `GraphQLPost` is statically authorized with
`data:read`, but the GraphQL schema declares `Mutation.aqlMutation` as DML.
Its resolver currently delegates to the query resolver, which uses the
query-only AQL runner rather than the transaction-block DML path; this field
does not currently establish a GraphQL AQL write path. The handler also does
not pass verified principal/tenant context to resolvers, so route scope alone
cannot enforce operation/resource authorization for reads or any actual write
field. Keep the schema/runtime mismatch explicit and require write plus
resource authorization before any GraphQL write side effects; track the
composed API fix in [`src/api/ROADMAP.md`](../api/ROADMAP.md).

### Critical Integration: Vector and RAG HTTP APIs
**Files:** `src/server/vector_api_handler.cpp`, `src/server/http_server.cpp`,
`include/index/vector_index.h`, `src/index/vector_index.cpp`, and
`clients/python/themis/__init__.py`.
**Contract:** `Session`/`SslSession` passes `POST /vector/search` to
`HttpServer::routeRequest`, which creates a server-derived cooperative
`RequestContext` and directly invokes
`VectorApiHandler::handleSearch(req, request)` while holding the server's
`api_handlers_mutex_`. The handler owns shared references to the storage and
vector manager, but this query path borrows the request/context and directly
calls `VectorIndexManager::searchKnn(...)`; there is no ANN-frontdoor adapter or
other query wrapper on this route. It validates body size, authorization,
classification policy, `model_id`, JSON/vector/dimension and positive `k`.
Metadata filtering is fail-closed: an absent or empty-object `filter` is the
same unfiltered query, while every nonempty or non-object value returns HTTP
400 before search.

The manager selects HNSW, ScaNN/DiskANN, or its cache/storage brute-force path
according to its initialized state. HNSW, ScaNN and brute-force responses are
sorted by ascending distance before return; DiskANN ordering is delegated to
its backend. The HTTP route serializes the manager-returned order without
independent validation, resorting or merging, and labels the value
`distance` even when the configured/backend metric differs. An observed
deadline/cancellation discards partial output and returns HTTP 504. Manager
errors return HTTP 500. Cursor mode is an offset cursor: each page reruns the
KNN search with `k + offset + 1`, then slices the in-memory result into the
requested page. This is not a backend cursor or snapshot across pages.

The HTTP session's borrowed peer-error probe and configured live timeout feed
the request context. Cooperative polling covers manager cache/storage scans
and result serialization; synchronous HNSW/ScaNN/DiskANN work and individual
storage/deserialization/distance operations remain checkpoint-only and can
overrun the deadline before their result is discarded. The default handler
overload used outside server dispatch is unbounded.

The synchronous Python SDK is a separate client-side contract: it submits the
optional `filter`, ranks successful multi-endpoint hits by a common score or
distance, preserves single-endpoint response shape, exposes partial shard
failures, and raises when all endpoints fail. It does not add server filtering
or make partial SDK output a complete server result. Current SDK behavior is
documented in `clients/python/README.md` and tested by
`clients/python/tests/test_vector_search.py`.

**Verified open risks:** top-level `k`, expanded cursor `k`, and cursor parsing
have no route-level work/memory cap or checked overflow contract; cursor parse
exceptions become offset zero, and successful `stoull` prefixes are accepted
without checking that the whole cursor string was numeric. The route-level
mutex, manager
state mutex, repeated expanded search for later pages, full response
materialization, and empty-cache storage scan/deserialization can contend or
amplify work. These are source-derived performance risks, not measured
regressions. Existing empty-cache corruption/iterator incompleteness and
the no-fallback-on-backend-error contracts remain owned by
[`src/index/ARCHITECTURE.md`](../index/ARCHITECTURE.md) and
[`src/index/ROADMAP.md`](../index/ROADMAP.md).
**RAG Boundary:** The inspected `/api/v1/llm/rag` route checks read access for the collection and returns generated text and counts, not a complete evidence bundle with source revisions and retrieval status. A route-level collection check does not establish a general row-level or tenant-policy contract for every retrieval path.
**Failure Mode:** Do not treat a client-supplied metadata filter as authorization or interpret an empty merged SDK result as proof that no matching data exists.

### LLM and MCP integration
**Files:** `src/server/lora_api_handler.cpp` → `include/llm/lora_framework/lora_orchestrator.h`; `src/llm/mcp_tool_bridge.cpp` → `include/server/mcp_server.h`
**Contract:** The LoRA handler integrates with the LLM orchestrator; the LLM-side MCP tool bridge depends on the server MCP interface. These are explicit module edges, not evidence that every call is asynchronous or retried.

The MCP server retains its `GraphIndexManager` for at least as long as its
`QueryEngine`, which borrows the graph manager reference for AQL execution.
When the database is reattached, it releases the query engine and dependent
indexes before replacing their backing database. This lifecycle guarantee does
not imply MCP RAG availability: retrieval-enabled MCP orchestration still fails
closed without trusted caller authorization.

The direct HTTP RAG route carries the configured live request timeout into the
shared retrieval provider as a cooperative deadline. An expired deadline returns
HTTP 504; a blocking QueryEngine/backend operation cannot be interrupted, and
query embedding and backend calls are only checked when they return. This does
not add caller, tenant, or row-level policy propagation.

### Protocol and session ownership
**Files:** `src/server/websocket_session.cpp`, `src/server/mqtt_session.cpp`, `src/server/postgres_session.cpp`, and `src/server/themis_core_grpc_service.cpp`
**Contract:** These components implement server-owned protocol/session behavior. Their I/O, synchronization, and teardown details are protocol-specific; consult the corresponding implementation and tests before relying on a shared lifecycle or thread-safety guarantee.

**PostgreSQL wire status:** `THEMIS_ENABLE_POSTGRES_WIRE` conditionally compiles
`postgres_session.cpp` and is off by default. The inspected host composition
contains no PostgreSQL acceptor or construction of `PostgresSession`, so this
does not establish a reachable server endpoint. The session itself is not
production-ready: startup accepts any non-empty username and sends
`AuthenticationOk` without credential verification; simple queries are mostly
translated and answered with `SELECT 0` rather than executed; extended Execute
has a direct `QueryEngine` path for SELECT only, while mutations also return
`SELECT 0`. Its BEGIN/COMMIT/ROLLBACK handling only changes protocol status and
does not use `TransactionManager`. The SELECT path materializes results through
`executeAndEntities` and does not honor `maxRows`; COPY TO returns sample rows,
and COPY FROM buffers input before processing. `queryEngine_` is a non-owning
raw pointer whose host lifetime contract is not established. The current
`tests/test_postgres_wire.cpp` checks protocol constants and expected strings,
not a socket-level server/database flow. Do not claim authenticated,
transactional, bounded, or end-to-end PostgreSQL support until
[SVR-PG-01](ROADMAP.md#in-progress) passes.

## Datenfluss

For the gateway path, a request enters `APIGateway::handleRequest()`, passes
only the configured middleware and routing steps, and is dispatched to the
local handler or configured shard path. Query parsing and execution belong to
the selected downstream handler/module, not the gateway itself. Protocol
sessions follow their own implementation-specific paths.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Client
    participant Gateway as APIGateway
    participant Middleware as Configured middleware
    participant Handler as Local handler or shard path
    Client->>Gateway: handleRequest(request)
    opt configured authentication
        Gateway->>Middleware: authorize request
        Middleware-->>Gateway: AuthResult
    end
    opt configured admission controls
        Gateway->>Middleware: rate limit / load shed
        Middleware-->>Gateway: admission result
    end
    Gateway->>Gateway: normalize version path and select route
    Gateway->>Handler: dispatch
    Handler-->>Gateway: handler response
    Gateway-->>Client: response
```

**Kurzinterpretation:** The sequence captures the documented gateway dispatch
path. Middleware is configuration-dependent; handler-specific query behavior
and response mapping are owned downstream. Authentication or admission
rejections return explicit gateway responses and are not shown on this
successful-dispatch path.

## Nicht-Ziele

- The gateway does not directly invoke `AqlRunner`; query parsing and execution
  belong to the selected handler and query modules.
- This page does not define one authentication status code or a module-wide
  session/thread-safety contract; those depend on the route and component.
- Server architecture does not claim ownership of storage, query, or index
  internals.

---

## Sourcecode Verification (Module: server/architecture)

- Verified files:
  - src/server/http_server.cpp
  - src/server/api_gateway.cpp
  - src/server/auth_middleware.cpp
  - src/server/rate_limiting_middleware.cpp
  - src/server/load_shedder.cpp
  - src/server/chunked_response_writer.cpp
  - src/server/websocket_session.cpp
  - src/server/mqtt_session.cpp
  - src/server/postgres_session.cpp
  - src/server/themis_core_grpc_service.cpp
- Verified architecture claims:
  - request lifecycle, endpoint, and session/protocol plane split
  - explicit middleware and overload boundaries
  - module-local ownership of client-facing server runtime behavior

## Verweise

- [Module README](README.md) · [Module roadmap](ROADMAP.md) ·
  [Future enhancements](FUTURE_ENHANCEMENTS.md)
- [`api_gateway.h`](../../include/server/api_gateway.h) ·
  [`auth_middleware.h`](../../include/server/auth_middleware.h) ·
  [`http_server.cpp`](http_server.cpp) · [`api_gateway.cpp`](api_gateway.cpp)
- See the integration contracts above for route-specific evidence and limits.