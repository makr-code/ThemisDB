---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-11-30"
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
The planned MCP backup tools are not in the inspected built-in registrations;
custom host registration remains possible. Their confirmation, trusted
identity and storage-recovery gates are tracked in [ROADMAP.md](ROADMAP.md).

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

Entity PUT/DELETE records CDC after the primary change and logs recording
failures without failing the request. Batch CDC iterates validated operations
after commit, not only the operations whose index staging succeeded.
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
  revocation deadline. Resource-update subscriptions are not supported.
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

### Critical Integration: Vector and RAG HTTP APIs
**Files:** `src/server/vector_api_handler.cpp`, `src/server/http_server.cpp`, and `clients/python/themis/__init__.py`.
**Contract:** The inspected `/vector/search` handler parses the vector, `k`, and cursor fields, but does not parse the Python client's `filter` request field. The multi-endpoint Python client omits non-200 responses and can return an empty result when all endpoints fail; when merging distance-only results, it sorts distances descending although lower distance represents the closer result. These are endpoint/client-path behaviors, not claims about every search API.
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