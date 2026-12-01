---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "api-contract"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/server/graphql_api_handler.h"
  - "../../include/server/http_server.h"
  - "../../include/api/graphql.h"
  - "../../include/api/graphql_aql_resolver.h"
  - "../../include/api/grpc_server.h"
  - "../../include/api/ws_handler.h"
  - "../../include/api/api_transport_policy.h"
  - "../../include/api/tracing_middleware.h"
  - "../../include/api/otlp_exporter.h"
  - "../server/http_server.cpp"
  - "../server/graphql_api_handler.cpp"
  - "graphql.cpp"
  - "graphql_aql_resolver.cpp"
  - "grpc_server.cpp"
  - "ws_handler.cpp"
  - "tracing_middleware.cpp"
  - "otlp_exporter.cpp"
  - "../observability/opentelemetry_tracer.cpp"
  - "../../tests/aql/test_aql_graphql_integration.cpp"
  - "../../tests/aql/CMakeLists.txt"
  - "../../tests/api/CMakeLists.txt"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# API Module Architecture

## Scope, boundaries, and ownership

`src/api/` owns protocol-adaptation components implemented here: GraphQL parsing/resolution and subscription handling, gRPC lifecycle/service adapters, WebSocket change-stream handling, shared transport policy, and request tracing/export helpers. The primary HTTP server and general request routing are owned by `src/server/`; API adapters delegate query/data behavior to other modules.

## Provider / consumer boundary

**Current:** API components provide protocol parsing, mapping and policy
surfaces to hosts; `GraphQLAQLResolver` consumes query execution and
`ThemisDBGrpcService` consumes transaction operations. WebSocket handlers
consume changefeed/auth dependencies. Each host owns registration and
dependency lifetime; a component or test fixture is not proof of a live
route. Errors, authorization and callback shutdown remain transport-specific
as described below and in [ROADMAP.md](ROADMAP.md).

**Target:** Keep transport serialization and policy at the edge while
consuming explicitly published domain operations and trusted context. The
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md)
does not imply automatic exposure or that optional GraphQL/gRPC paths are
already wired. Built-in gRPC, HTTP, MCP, wire and plugin-hosted RPC are peers
in the role model; each retains its own protocol and admission checks.
The inspected [`ThemisDBService`](../../proto/themisdb.proto) and
[`ThemisCoreService`](../../proto/themis_core.proto) definitions do not declare
a full-schema RPC equivalent to HTTP/MCP `SchemaManager::toJSON()`. This does
not rule out other host-registered services or indirect query paths; see the
[transport inventory](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-across-rpc-and-wire).

## Components and public interfaces

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| GraphQL and AQL bridge | [`graphql.h`](../../include/api/graphql.h), [`graphql_aql_resolver.h`](../../include/api/graphql_aql_resolver.h) | Parse GraphQL operations and resolve supported fields through the AQL runner. |
| GraphQL subscriptions | [`graphql_ws_handler.h`](../../include/api/graphql_ws_handler.h), [`ws_handler.h`](../../include/api/ws_handler.h) | Process GraphQL WebSocket messages and validate CDC WebSocket upgrades. |
| gRPC | [`GrpcApiServer`](../../include/api/grpc_server.h), [`ThemisDB gRPC service`](../../include/api/themisdb_grpc_service.h) | Configure/start/stop the optional gRPC server and bind service methods. |
| Admission and errors | [`api_transport_policy.h`](../../include/api/api_transport_policy.h), [`api_transport_contracts.h`](../../include/api/api_transport_contracts.h), [`api_error_taxonomy.h`](../../include/api/api_error_taxonomy.h) | Apply shared transport-level validation and map protocol failures. |
| Correlation/export | [`TracingMiddleware`](../../include/api/tracing_middleware.h), [`OtlpExporter`](../../include/api/otlp_exporter.h) | Maintain request correlation/span context and provide an OTLP export path. |

## Request and event flow

1. A transport adapter parses protocol input and applies its protocol/resource checks.
2. GraphQL resolution validates limits and translates supported operations to AQL; gRPC service methods delegate through configured core interfaces.
3. CDC WebSocket upgrades are validated by `WsChangeHandler` and dispatched
   by the server's `WebSocketSession`; `GraphQLWsHandler` is a separate frame
   processor. No construction or dispatch of that GraphQL handler was found
   in the inspected `src/` server paths.
4. API `TracingMiddleware` may enqueue spans only when an exporter is attached; the HTTP host's default construction and separate `OpenTelemetryTracer` path are distinguished below.

See [`graphql.cpp`](graphql.cpp), [`graphql_aql_resolver.cpp`](graphql_aql_resolver.cpp), [`grpc_server.cpp`](grpc_server.cpp), [`ws_handler.cpp`](ws_handler.cpp), and [`tracing_middleware.cpp`](tracing_middleware.cpp).

## Source-backed functional paths (reviewed 2026-12-01)

### HTTP GraphQL to AQL

The HTTP host registers `/graphql` and `/api/v1/graphql` and dispatches them
to `GraphQLApiHandler`. It constructs a `QueryEngine` only when both storage
and the secondary index are available; otherwise it constructs the handler
without an engine. The handler retains a raw, non-owning `QueryEngine*`, while
the host owns the engine and creates it before the handler; member declaration
order keeps the handler ahead of its provider during destruction
([host construction and route dispatch](../server/http_server.cpp#L1887),
[route matching](../server/http_server.cpp#L4865),
[handler pointer](../../include/server/graphql_api_handler.h#L30),
[host member ownership/order](../../include/server/http_server.h#L1863),
[handler dispatch](../server/http_server.cpp#L9502)).

For a configured engine, `handlePost()` parses the GraphQL document, converts
request variables, injects AQL resolvers and executes the operation. Both
`aql` and `aqlMutation` use the same resolver factory/runner path; this API
surface does not itself add a distinct transaction or commit result.
Resolver AQL failures become executor errors; the normal executor-error
response includes `errors` and `data` while retaining HTTP 200. In contrast,
when the engine pointer is null, the resolver returns GraphQL `null` without
an error, so a valid AQL field can look like a successful null result. The
existing resolver test explicitly expects this null behavior. These outcomes
are source behavior, not proof of storage mutation or transaction durability
([handler](../server/graphql_api_handler.cpp#L155),
[resolver](graphql_aql_resolver.cpp#L332),
[executor error mapping](graphql.cpp#L987),
[focused resolver test](../../tests/aql/test_aql_graphql_integration.cpp#L145)).
that test source is discovered and registered by the AQL focused-test CMake
file; the API focused suite separately globs `tests/api/test_*.cpp`
([AQL test registration](../../tests/aql/CMakeLists.txt#L161),
[API test discovery](../../tests/api/CMakeLists.txt#L3)).

### Correlation and OTLP export are separate compositions

`HttpServer` constructs `TracingMiddleware` with its default constructor and
uses it for request correlation context; the GraphQL handler instead starts
spans through `utils::Tracer`. Separately, configured
`OpenTelemetryTracer` constructs and owns an `api::OtlpExporter`, then
enqueues completed `SpanData` through a weak exporter reference. These paths
must not be described as one wired server-to-collector pipeline without
separate host evidence
([HTTP construction/use](../server/http_server.cpp#L2306),
[GraphQL span source](../server/graphql_api_handler.cpp#L158),
[OTLP consumer](../observability/opentelemetry_tracer.cpp#L276)).

At component level, `TracingMiddleware` copies its incoming or generated
correlation ID into `SpanData::trace_id`. The exporter removes dashes,
lowercases, pads or truncates that value, but does not validate that every
character is hexadecimal; if `span_id` is absent, it derives one from the
trace ID. `flushBatch()` counts a span as exported after a successful curl
call and HTTP 2xx; it does not parse the response body for an OTLP
`partialSuccess` rejection count. Thus the counter means transport-level
2xx, not proven acceptance of every span. Queue saturation drops the oldest
queued span and increments the drop count. The HTTP host's default middleware
construction does not attach this exporter. Keep this component contract
distinct from database-operation success and coordinate identity/delivery
semantics with the [observability roadmap](../observability/ROADMAP.md)
([middleware mapping](tracing_middleware.cpp#L40),
[ID normalization](otlp_exporter.cpp#L68),
[enqueue/drop](otlp_exporter.cpp#L303),
[export response accounting](otlp_exporter.cpp#L528)).

`ThemisDBGrpcService` delegates transactional document reads and writes to
`TransactionManager::Transaction`. Its transactional `GetDocument` currently
maps an empty `readEntityJson` result to 404, although that optional also
represents inactive/read-failure cases. Transactional `CreateDocument` returns
the mutation error to the client but does not itself resolve previously staged
work. The transaction and protocol error contracts are tracked in
[transaction ROADMAP](../transaction/ROADMAP.md) and [API ROADMAP](ROADMAP.md).

For non-transactional reads, `GetDocument` first probes `collection/key`
and then `entity:collection:key`; the transactional path reads the latter
through the transaction's namespace. The HTTP entity handler instead uses
`KeySchema::makeRelationalKey`, producing `rel:table:pk`. A direct key can
therefore shadow the entity-key result when both exist, and a failed boolean
read can be treated as absence before the second probe. These source-level
differences do not establish which keys exist in a deployment; see the
[API roadmap](ROADMAP.md) for compatibility and failure-evidence work.

The built-in gRPC mutation paths have additional contract differences:
transactional update does not check `create_if_missing` and reports version 0;
direct create/update store the body and version in separate operations and
ignore version-write failure. `DeleteDocument` does not inspect the proto's
`expected_version` and its direct path deletes only `collection/key`. These
are source observations, not live-endpoint or concurrent-test evidence; see
the [conditional mutation task](ROADMAP.md).

`GraphQLWsHandler` validates subscription variables but only registers a CDC
callback when `onChange` has a literal string collection; a variable reference
or absent feed can leave an apparently registered subscription without a
callback. Callbacks queue `next` frames in an unbounded vector; normal draining
depends on a subsequent eligible inbound frame, not an outbound wakeup.
Its atomic lifetime flag does not synchronize a callback that passed the
check before `reset()` with destruction of the handler. These are component
limits, not evidence that the inspected server exposes this GraphQL protocol.
See [`graphql_ws_handler.cpp`](graphql_ws_handler.cpp) and
[CDC architecture](../cdc/ARCHITECTURE.md).

## Failure domains and edge cases

- Malformed GraphQL, unsupported syntax, query complexity/resource-limit violations, and AQL execution errors are distinct stages.
- gRPC and WebSocket implementations are build/configuration-sensitive; invalid server configuration or an unavailable optional transport prevents that adapter from starting/serving.
- Dedicated CDC upgrades call the configured scope check, while the generic
  WebSocket subscription path lacks an equivalent check; see
  [server architecture](../server/ARCHITECTURE.md). An upgrade rejection is
  not a query result.
- OTLP export/backpressure failure concerns telemetry delivery and must not be described as a database-operation success/failure.

## Explicit non-goals

- Owning the main HTTP listener, all REST/entity handlers, or authentication implementation.
- Owning query planning/execution, data persistence, or changefeed storage.
- Guaranteeing optional gRPC/WebSocket support is enabled in all builds.

## Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| Query | `graphql_aql_resolver.cpp` calls the AQL runner and query resource-limit APIs; see [query architecture](../query/ARCHITECTURE.md). |
| Server/auth | `ws_handler.cpp` uses server `AuthMiddleware`; `src/server/http_server.cpp` includes base/runtime APIs; server remains the HTTP owner. |
| Observability | `opentelemetry_tracer.cpp` consumes `api/otlp_exporter.h`; see [observability architecture](../observability/ARCHITECTURE.md). |
| CDC | `ws_handler.cpp` accepts the CDC `Changefeed` interface; the API module does not own its storage. |

## References

- [Module README](README.md) · [API contract notes](API.md) · [module roadmap](ROADMAP.md)
- [`api_transport_contracts.h`](../../include/api/api_transport_contracts.h) · [`graphql_aql_resolver.h`](../../include/api/graphql_aql_resolver.h) · [`grpc_server.h`](../../include/api/grpc_server.h)
