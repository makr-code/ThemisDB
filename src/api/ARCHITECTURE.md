---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-24"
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
  - "../../include/server/route_auth_policy.inc"
  - "../../include/api/graphql.h"
  - "../../include/api/graphql_aql_resolver.h"
  - "../../include/query/query_resource_limits.h"
  - "../../include/query/aql_runner.h"
  - "../../include/api/grpc_server.h"
  - "../../include/api/themisdb_grpc_service.h"
  - "../../include/api/ws_handler.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/transaction/transaction_manager.h"
  - "../../include/api/api_transport_policy.h"
  - "../../include/api/tracing_middleware.h"
  - "../../include/api/otlp_exporter.h"
  - "../../proto/themisdb.proto"
  - "../server/http_server.cpp"
  - "../main_server.cpp"
  - "../server/graphql_api_handler.cpp"
  - "../storage/rocksdb_wrapper.cpp"
  - "../transaction/transaction_manager.cpp"
  - "../query/aql_runner.cpp"
  - "graphql.cpp"
  - "graphql_aql_resolver.cpp"
  - "grpc_server.cpp"
  - "themisdb_grpc_service.cpp"
  - "ws_handler.cpp"
  - "tracing_middleware.cpp"
  - "otlp_exporter.cpp"
  - "../observability/opentelemetry_tracer.cpp"
  - "../../include/api/http_endpoint_registration.h"
  - "../../include/api/mcp_endpoint_registration.h"
  - "../metadata/endpoints/http_schema_read.cpp"
  - "../metadata/endpoints/mcp_schema_read.cpp"
  - "../../tests/aql/test_aql_graphql_integration.cpp"
  - "../../tests/integration/test_graphql_e2e.cpp"
  - "../../tests/server/test_route_authorization_ingress.cpp"
  - "../../tests/aql/CMakeLists.txt"
  - "../../tests/api/CMakeLists.txt"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# API Module Architecture

## Kontext

`src/api/` owns protocol-adaptation components implemented here: GraphQL parsing/resolution and subscription handling, gRPC lifecycle/service adapters, WebSocket change-stream handling, shared transport policy, and request tracing/export helpers. The primary HTTP server and general request routing are owned by `src/server/`; API adapters delegate query/data behavior to other modules.

## Provider / consumer boundary

**Current:** API components provide protocol parsing, mapping and policy
surfaces to hosts; `GraphQLAQLResolver` consumes query execution and
`ThemisDBGrpcService` consumes transaction operations, a query-engine adapter,
and an optional vector-index adapter. `main_server` wraps its configured
`VectorIndexManager` with the internal `VectorIndexAdapter` only after
successful index initialization. Without a configured, initialized vector
index, vector-only RPCs remain unavailable; hybrid search uses its sparse query
path only when an AQL engine is wired. WebSocket handlers consume
changefeed/auth dependencies.
Each host owns registration and dependency lifetime; a component or test
fixture is not proof of a live route. Errors, authorization and callback
shutdown remain transport-specific as described below and in
[ROADMAP.md](ROADMAP.md).

With `THEMIS_HAS_PROMETHEUS`, `main_server` passes its process registry to
`ThemisDBGrpcService`. The service registers `grpc_requests_total` and its
`withRpcMetrics()` wrappers increment method/status series. The same registry
is serialized by `ConfigMetricsExporter::collect()` for the HTTP `/metrics`
response; this is not a separate gRPC scrape endpoint. The API roadmap tracks
focused coverage of the service-to-scrape path. Sources:
[host composition](../main_server.cpp),
[gRPC service](themisdb_grpc_service.cpp), and
[config exporter](../config/config_metrics_exporter.cpp).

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
`ThemisCoreService` declares transaction lifecycle methods and has a
`ThemisCoreServiceImpl`, but the inspected `main_server` registers only the WAL
and `ThemisDBService` instances; no production registration of the core
service was found. The transaction request fields in that proto therefore
describe a component contract, not an available endpoint. Its transaction-ID
handling and the outbound distributed bridge are tracked in the
[transaction roadmap](../transaction/ROADMAP.md).

## Komponenten

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| GraphQL and AQL bridge | [`graphql.h`](../../include/api/graphql.h), [`graphql_aql_resolver.h`](../../include/api/graphql_aql_resolver.h) | Parse GraphQL operations and resolve supported fields through the AQL runner. |
| GraphQL subscriptions | [`graphql_ws_handler.h`](../../include/api/graphql_ws_handler.h), [`ws_handler.h`](../../include/api/ws_handler.h) | Process GraphQL WebSocket messages and validate CDC WebSocket upgrades. |
| gRPC | [`GrpcApiServer`](../../include/api/grpc_server.h), [`ThemisDB gRPC service`](../../include/api/themisdb_grpc_service.h) | Configure/start/stop the optional gRPC server and bind service methods. |
| Admission and errors | [`api_transport_policy.h`](../../include/api/api_transport_policy.h), [`api_transport_contracts.h`](../../include/api/api_transport_contracts.h), [`api_error_taxonomy.h`](../../include/api/api_error_taxonomy.h) | Apply shared transport-level validation and map protocol failures. |
| Correlation/export | [`TracingMiddleware`](../../include/api/tracing_middleware.h), [`OtlpExporter`](../../include/api/otlp_exporter.h) | Maintain request correlation/span context and provide an OTLP export path. |
| Explicit endpoint contributions | [`HttpEndpointRegistry`](../../include/api/http_endpoint_registration.h), [`MCP endpoint registrations`](../../include/api/mcp_endpoint_registration.h) | Validate and retain narrow module-owned HTTP/MCP route, scope and resource metadata plus callbacks. The contracts do not discover providers or authorize requests. |

## Schnittstellen

Registration interfaces carry immutable endpoint metadata and a callback, not
provider ownership. HTTP resolves an exact method/path pair only after the
registry is frozen. MCP accepts explicit tool/resource contributions before
start and exposes trusted invocation identity separately from JSON arguments.
Domain authorization and provider lifetime remain owned by the composed
operation and its host.

## Datenfluss

1. A transport adapter parses protocol input and applies its protocol/resource checks.
2. GraphQL resolution validates limits and translates supported operations to AQL; gRPC service methods delegate through configured core interfaces.
3. CDC WebSocket upgrades are validated by `WsChangeHandler` and dispatched
   by the server's `WebSocketSession`; `GraphQLWsHandler` is a separate frame
   processor. No construction or dispatch of that GraphQL handler was found
   in the inspected `src/` server paths.
4. API `TracingMiddleware` may enqueue spans only when an exporter is attached; the HTTP host's default construction and separate `OpenTelemetryTracer` path are distinguished below.
5. A module may contribute an exact endpoint registration before host start.
   For Batch A, metadata contributes `GET /api/v1/schema`, `get_schema`, and
   `schema://database` over the same host-owned operation. HTTP freezes its
   exact method/path registry before listener readiness; MCP rejects duplicate
   or incomplete contributions and late registration. Registration publication
   is not evidence that provider authorization or execution tests passed.
   Batch B1 follows the same mechanism for metadata-owned `get_stats` and
   `stats://database` plus index-owned `list_indexes`, without adding a
   registry fallback. The operations carry the exact `READ_STATISTICS` or
   `READ_SCHEMA` decision and retain typed unavailable/denied outcomes.
   Current E2E state remains pending; source compilation alone is not endpoint
   acceptance.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Host as Composition root
    participant Domain as SchemaReadOperation
    participant Registry as HTTP/MCP registry
    participant Client
    Host->>Registry: explicit registration
    Registry->>Registry: duplicate and readiness validation
    Client->>Registry: exact path/tool/resource dispatch
    Registry->>Domain: trusted context plus request
    Domain-->>Registry: success or typed outcome
    Registry-->>Client: protocol-specific result
```

Kurzinterpretation: the host registers one immutable contribution before
readiness; domain authorization and synchronous provider work occur only
after exact transport dispatch, and late publication can still be suppressed
by the operation and adapter fences.

## Fehlerpfade und Resilienz

Incomplete or duplicate registrations fail before readiness; late additions
fail on the frozen or running registry. Missing providers, denied
authorization, expired deadlines, cancellation, and backend exceptions remain
explicit outcomes rather than registry fallback. A synchronous provider can
continue after a deadline, but its late result is not published.

## Nicht-Ziele

The registration contracts are not service locators, domain authorization
engines, provider factories, compatibility shims, or evidence that E2E tests
passed. They do not make every protocol equivalent or imply automatic
publication.

## Verweise

Use the canonical headers and the host/module implementations linked in the
front matter and the sections below. Tests establish only the evidence stated
with their retained result provenance.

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
request variables, injects AQL resolvers and executes the operation. The schema
declares `Mutation.aqlMutation` as DML, but
`makeAqlMutationResolver()` delegates to `makeAqlQueryResolver()`. That resolver
calls `executeAqlWithLimits()` and the query runner's `AQLParser::parse()` path;
it does not dispatch the transaction-block parser or
`executeMultiStatementAql()`. Consequently, this field currently does not
execute transaction-block DML or persist mutation writes: the schema and runtime
contract disagree. Both field names can reach the same query executor.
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
The separately named
[`tests/integration/test_graphql_e2e.cpp`](../../tests/integration/test_graphql_e2e.cpp)
uses a `MockGraphQLExecutor` with hard-coded user/product data; it does not
exercise `GraphQLApiHandler`, the host route, or persisted database state.

**Authorization boundary:** The host's static route policy assigns
`GraphQLPost` the `data:read` scope, and `GraphQLApiHandler` does not pass a
verified authorization context to the resolver. `aqlMutation` is currently
query-only despite its schema declaration, so this field is not a demonstrated
DML write path. The route still lacks operation/resource/tenant-aware checks;
any GraphQL field that performs writes must require verified write and resource
authorization before side effects. The route authorization integration test
covers `/graphql/schema`, not a read-only principal attempting a field-level
operation. See the [API Wave 2 authorization task](ROADMAP.md).

**Query-budget boundary:** `handlePost()` calls `Parser::parse(query)` with
the default `QueryLimits` profile; it does not select `QueryLimits::production()`,
so the parser's default introspection setting remains enabled. The separate
complexity score counts GraphQL fields/arguments and gives each AQL field a
fixed surcharge; it does not score the AQL text itself. A single `aql` field
with its query argument scores 52, below the low-complexity threshold where
`max_rows` and `max_memory_bytes` are unlimited. The GraphQL resolver then
calls `executeAqlWithLimits()`, which runs `executeAql()` before checking its
timeout, row count, or serialized result size. The memory check serializes the
already materialized result, so these checks do not bound peak execution
work or memory and the timeout is not cancellation. The API Wave 2 task tracks
production profile selection and preventive AQL resource enforcement.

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
work. Transactional `BatchWrite` now stops at the first failed item and requests
whole-transaction rollback; confirmed rollback returns zero operation counts,
while an unknown rollback outcome is surfaced explicitly. Successful
transactional counts mean staged operations, not committed writes. The
autocommit path now owns and commits one atomic transaction.
The gRPC proto has no transaction lifecycle RPCs, so begin/commit/rollback
remain embedding-host responsibilities. The transaction and protocol error
contracts are tracked in [transaction ROADMAP](../transaction/ROADMAP.md) and
[API ROADMAP](ROADMAP.md).

The built-in host passes the HTTP server's shared `AuthMiddleware` to
`ThemisDBGrpcService`. Document CRUD and batch validate one bearer credential,
enforce read/write scopes and bind transactions to the verified tenant.
Absent middleware or self-asserted identity metadata cannot grant access.
Full-host TLS/mTLS qualification and resource/principal ownership remain open.
Host TLS/mTLS configuration protects the transport
but does not itself authorize a collection, tenant, or operation. The proto
document request carries collection, key, body and optional transaction ID,
not a trusted tenant/principal. Do not infer application authorization from an
encrypted channel or a client-supplied metadata value.

The batch handlers cap item/key counts at 10,000, and the host permits gRPC
messages up to 100 MiB in each direction. These independent ceilings do not
provide an application-level aggregate byte/work budget below the transport
message ceiling. `BatchRead` builds the complete response before serialization;
`BatchWrite` runs its item loops without polling cancellation or deadline. A
client stop can therefore be followed by an autocommit batch completing,
while an explicit transactional batch may continue staging until it finishes or
hits an item error. The Windows Debug focused CTest passes gRPC query/search
cancellation and authorization cases. These loopback tests use
injected test providers and storage fixtures, not the production listener. No
CRUD or batch cancellation tests were found. Bound bytes/work and define
cancellation/finalization semantics before treating these methods as
cancellation-aware. The separate process-level gRPC smoke test does not cover
batch methods or cancellation through the production listener.

`ThemisDBGrpcServiceFactory` can inject `IQueryEngine` and the exact-scope
`ScopedVectorReaderResolver`.
`main_server` constructs a host-owned `QueryEngine` adapter and injects it into
the registered service. The host also passes the HTTP server's
`AuthMiddleware`, borrowed `PolicyEngine`, and configured entity tenant; an
absent HTTP server leaves query/search calls fail-closed. All six query/search
RPCs preserve bearer `data:read` checks and then require an exact
tenant/collection read grant for the verified principal and configured tenant.
The verified token tenant must match that configured tenant; caller metadata
does not select it.

`ExecuteAQL` and `StreamAQL` currently admit only one statically enumerable
`FOR var IN collection RETURN var` read. Nested/subquery, graph, CTE, mutation,
dynamic-collection and unsupported forms are rejected before engine
execution. `FullTextSearch` and sparse-only `HybridSearch` authorize their
requested collection. `VectorSearch` then resolves only the exact configured
tenant/collection through `ScopedVectorWriterRegistry`; the registry retains
the configured scoped managers and provides no global fallback. `k=0` defaults
to 10, `k` is capped at 1000, `ef_search` overrides and document fetches are
rejected, and provider errors become `UNAVAILABLE` without hits.
`FilteredVectorSearch` applies the same checks and resolves the same exact
provider, then supplies a narrow JSON-context comparator evaluator to the
manager's evaluator-aware search. It supports only conjunctive exact top-level
scalar comparisons and `in`; malformed or unsupported filters fail before
resolution. Candidate filtering is manager/provider-internal, not a global
post-filter. Dense hybrid remains `UNIMPLEMENTED`; no collection isolation is
inferred from document retrieval.
The manager's TVOWN write guard only compares ownership for the same key within
that manager; it is not caller authentication, cross-manager coordination or
read/candidate isolation. Generic vector writes can still create an unowned
first record.
The direct-service suite covers explicit grants/denials, pre-provider denial,
AQL isolation, tenant mismatch and concurrent independent grants. The
process-level test verifies anonymous denial for all six query/search RPCs, an
exact-grant authenticated AQL read, denial for an ungranted resource, and a
real scoped-vector listener hit. Full authorized listener coverage,
tenant data-plane isolation and TLS/mTLS remain open gates; transport
encryption does not grant application scope or collection access. See the
[server roadmap](../server/ROADMAP.md#in-progress) for remaining boundaries.

All gRPC document mutations now use the transaction entity/index/OCC path;
autocommit owns its transaction and explicit transactions only stage changes.
The former direct `collection/key` mutation and separate counter writes are
removed, but old direct records are not migrated and reads retain their
existing precedence. Until host policy,
index publication, CDC capture and cross-transport key identity are qualified,
gRPC document success establishes only the selected storage operation—not
HTTP-equivalent authorization, indexed visibility or changefeed delivery.

For non-transactional reads, `GetDocument` and `BatchRead` first probe
`collection/key` and then `entity:collection:key` only if absent; the transactional path reads the latter
through the transaction's namespace. The HTTP entity handler instead uses
`KeySchema::makeRelationalKey`, producing `rel:table:pk`. A direct key can
therefore shadow the entity-key result when both exist. Status-aware reads
return gRPC `INTERNAL` on storage or entity decoding errors rather than
treating them as absence, and a failed batch returns no partial results. These source-level
differences do not establish which keys exist in a deployment; see the
[API roadmap](ROADMAP.md) for compatibility and failure-evidence work.

The built-in gRPC mutations now check update `create_if_missing`, enforce
positive conditional update/delete versions, and report shared post-mutation
versions. Real insecure loopback tests verify stale rejection and committed
index removal after reopen. Read-version reporting, existing direct-key
migration, concurrent writers and injected-fault qualification remain open;
see the [conditional mutation task](ROADMAP.md).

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
