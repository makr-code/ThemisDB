---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "OpenAI API assistant"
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
  - "../../include/server/http2_session.h"
  - "../../include/server/http3_session.h"
  - "../../include/server/route_auth_policy.inc"
  - "../../src/server/diff_api_handler.cpp"
  - "../../src/server/merge_api_handler.cpp"
  - "../../src/server/branch_api_handler.cpp"
  - "../../src/server/cache_admin_api_handler.cpp"
  - "../../src/analytics/diff_engine.cpp"
  - "../../src/transaction/merge_engine.cpp"
  - "../../src/transaction/branch_manager.cpp"
  - "../../tests/test_diff_engine.cpp"
  - "../../tests/test_merge_engine.cpp"
  - "../../tests/test_branch_manager.cpp"
  - "../../tests/cache/test_cache_admin_api_handler.cpp"
  - "../../tests/server/test_route_authorization_ingress.cpp"
  - "../../tests/server/test_route_authorization_matrix.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../include/server/chunked_response_writer.h"
  - "../../include/query/aql_parser.h"
  - "../../include/query/aql_runner.h"
  - "../../include/server/mcp_server.h"
  - "../../include/server/postgres_session.h"
  - "../../include/server/vector_api_handler.h"
  - "../../include/server/mvcc_api_handler.h"
  - "../../include/plugins/saga_audit_provider.h"
  - "../../tests/server/test_saga_audit_http.cpp"
  - "../../include/themis/base/hot_reload_manager.h"
  - "../../src/main_server.cpp"
  - "../../src/server/entity_api_handler.cpp"
  - "../../src/server/mvcc_api_handler.cpp"
  - "../../src/server/chunked_response_writer.cpp"
  - "../../src/server/mcp_server.cpp"
  - "../../src/server/postgres_session.cpp"
  - "../../include/query/relational_sql_executor.h"
  - "../../src/query/relational_sql_executor.cpp"
  - "../../tests/network/test_postgres_wire_listener.cpp"
  - "../../src/server/auth_middleware.cpp"
  - "../../include/server/policy_engine.h"
  - "../../src/server/policy_engine.cpp"
  - "../../src/server/api_gateway.cpp"
  - "../../src/server/distributed_gateway.cpp"
  - "../../include/server/distributed_gateway.h"
  - "../../cmake/CMakeLists.txt"
  - "../../cmake/ModularBuild.cmake"
  - "../../examples/api_gateway_example.cpp"
  - "../../tests/server/test_api_gateway.cpp"
  - "../../tests/server/test_api_integration.cpp"
  - "../../tests/test_distributed_gateway.cpp"
  - "../../src/server/http2_session.cpp"
  - "../../src/server/http3_session.cpp"
  - "../../src/server/rate_limiting_middleware.cpp"
  - "../../src/server/http_server.cpp"
  - "../../src/server/chunked_response_writer.cpp"
  - "../../src/server/llm_api_handler.cpp"
  - "../../src/server/query_api_handler.cpp"
  - "../../src/server/continuous_query_api_handler.cpp"
  - "../../src/server/changefeed_api_handler.cpp"
  - "../../tests/chaos/test_chaos_network.cpp"
  - "../../tests/network/test_http2_protocol.cpp"
  - "../../tests/network/test_http3_protocol.cpp"
  - "../../tests/legacy/chunked/test_chunked_response_writer.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../cmake/features/NetworkFeatures.cmake"
  - "../../cmake/EditionMatrix.cmake"
  - "../../vcpkg_installed/x64-windows/include/boost/beast/http/basic_parser.hpp"
  - "../../include/server/rate_limiting_middleware.h"
  - "../../include/server/rate_limiter.h"
  - "../../include/server/rate_limiter_v2.h"
  - "../../include/server/http_server.h"
  - "../../src/server/rate_limiter_v2.cpp"
  - "../../src/main_server.cpp"
  - "../../config/config.yaml"
  - "../../tests/test_rate_limiting_middleware.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../src/server/opa_adapter.cpp"
  - "../../src/server/policy_api_handler.cpp"
  - "../../src/governance/policy_file_watcher.cpp"
  - "../../include/auth/mtls_authenticator.h"
  - "../../src/auth/mtls_authenticator.cpp"
  - "../../config/config.yaml"
  - "../../config/core/security.yaml"
  - "../../config/editions/military.yaml"
  - "../../config/gateway/nginx-gateway.conf"
  - "../../docker/nginx/nginx.conf"
  - "../../docs/api/AUTHENTICATION_AND_RATE_LIMITING.md"
  - "../../tests/server/test_mcp_server_startup.py"
  - "../../tests/server/CMakeLists.txt"
  - "../../tests/network/test_http_server_network.cpp"
  - "../../tests/server/test_mcp_network.cpp"
  - "../../tests/server/test_api_gateway.cpp"
  - "../../tests/auth/test_auth_middleware.cpp"
  - "../../tests/auth/CMakeLists.txt"
  - "../../tests/security/test_mtls_authenticator.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../cmake/features/NetworkFeatures.cmake"
  - "../../src/server/query_api_handler.cpp"
  - "../../src/query/aql_parser.cpp"
  - "../../src/query/aql_runner.cpp"
  - "../../src/server/vector_api_handler.cpp"
  - "../../tests/test_postgres_wire.cpp"
  - "../../include/index/vector_index.h"
  - "../../src/index/vector_index.cpp"
  - "../base/hot_reload_manager.cpp"
  - "../../src/sharding/shard_repair_engine.cpp"
  - "../../include/server/route_auth_policy.h"
  - "../../include/server/websocket_session.h"
  - "../../src/api/ws_handler.cpp"
  - "../../src/server/websocket_session.cpp"
  - "../../src/network/wire_protocol_server_ws.cpp"
  - "../../include/network/wire_protocol_websocket.h"
  - "../../src/network/ROADMAP.md"
  - "../../tests/network/test_ws_handler.cpp"
  - "../../tests/network/test_wire_protocol_websocket.cpp"
  - "../../tests/CMakeLists.txt"
  - "../../include/server/index_api_handler.h"
  - "../../src/server/index_api_handler.cpp"
  - "../../src/server/request_validation_middleware.cpp"
  - "../../src/utils/input_validator.cpp"
  - "../../include/index/secondary_index.h"
  - "../../src/index/secondary_index.cpp"
  - "../../tests/network/test_http_range_index.cpp"
  - "../../src/server/excerpt_entity_repository.h"
  - "../../src/server/excerpt_entity_repository.cpp"
  - "../../include/server/tenant_entity_operation_service.h"
  - "../../docs/architecture/EXCERPT_DATA_CONTRACTS.md"
Related_Milestone: "DOC-WEEKLY-2026-W51"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Server Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Kontext

The server module's active client-facing runtime boundary is `HttpServer`:
it composes its own route dispatch, middleware enforcement, endpoint dispatch,
stream/session handling, and operational surfaces. The standalone
`APIGateway`/`DistributedGateway` implementation is compiled with the HTTP
server but is not wired as production ingress.

SAGA audit batch handling is externalized at the provider boundary.
`ISagaAuditProvider` is a versioned public plugin contract; the server registers
one host-supplied identity, applies the existing route authorization gates, and
publishes its exact HTTP outcome. The server owns no concrete SAGA logger,
handler, persisted format, producer or plugin lifecycle. No external provider is
present in this checkout, so the registered routes return 503 instead of using
an alternate implementation.

## Provider / consumer boundary

**Current:** `HttpServer` provides listener, dispatch and session services
to clients, while consuming storage, index, transaction and CDC collaborators.
`McpServer` provides registered tools/resources/prompts to its transports;
[`attachDatabase`](mcp_server.cpp) attaches only the database and prompt state
and does not construct index, graph or query providers. The host injects the
single secondary mutation dependency and exact shared query-provider identity
through `attachSecondaryIndexManager()` and `attachQueryEngine()`. The
`ToolHandler` signature accepts JSON arguments only.
HTTP-hosted MCP passes the authenticated user ID into
`handleProtocolRequest()`, which scopes it to tool dispatch and guard/approval
handling; this does not bind it to a per-collection query policy.
The host-created `QueryEngine` does not install the optional collection access
checker, so MCP AQL, including SQL/Cypher translated to AQL, has no
source-established collection-level authorization. The HTTP route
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

Batch B1 registers statistics and index-list reads as explicit domain-owned MCP
contributions. Metadata contributes `get_stats` and `stats://database`; index
contributes `list_indexes`. `main_server` composes the typed operations from
the host-owned database, `SchemaManager`, `SecondaryIndexManager`, and security
provider. The operations require exact `READ_STATISTICS` or `READ_SCHEMA`;
MCP edge authorization and credential revalidation occur before synchronous
dispatch. Unavailable and denied outcomes stay distinct. No fallback, local
secondary-index manager, or dual handler is present. The B1 units compiled,
but E2E is pending. Effective MCP availability is therefore not claimed from
registration or compilation alone. Graph/query manager
migration is outside B1.

The optional Agent Skills HTTP host is a separate `HttpServer` path. When
`llm.agent_skills.enabled` is explicitly true, `main_server` completes the
synchronous catalog refresh and passes the host into `HttpServer` before
listener readiness. The GET route exposes metadata only; the POST route
requires an explicit skill name, manifest revision, prompt, `llm` scope, and
authenticated principal/tenant; non-admin principals also need an exact policy
grant, while `admin` retains the existing `HttpServer` policy bypass. A supplied
tenant header must match the credential and cannot select identity. It invokes
one-shot Agentic-mode inference with the selected instructions as untrusted
guidance and three read-only tools bound to that selection: metadata listing,
instruction loading, and package-relative resource reads. Tool arguments cannot
replace the selected skill identity, and the registry revalidates pinned
revisions before returning content. This path does not attach an orchestrator
to MCP and grants no database, retrieval, or effect operation; multi-step
orchestration and separately authorized delegated actions remain open host work.

The HTTP `QueryApiHandler` is another direct `QueryEngine` consumer.
`POST /query`, `POST /query/aql`, and the SSE query route receive the
route-level `data:read` scope, while the handler creates local engines without
installing the optional collection checker. Its local `requireAccess()` does
not apply its permission/resource arguments; it validates the token after the
central route-scope check. Structured `/query` separately authorizes its
requested table, and `/query/aql` authorizes each parsed `FOR` collection
through `requireTenantAndCollectionAccess()` before engine execution; these
checks belong to [`QueryApiHandler`](query_api_handler.cpp), not to
`QueryEngine`. The SSE route parses its `q` parameter, forwards the
Authorization header in a synthetic request to `handleQueryAql()`, and
therefore inherits that handler's collection check. Direct `QueryEngine`
consumers do not inherit the handler checks. The HTTP RAG retrieval paths instead call
`HttpServer::requireAccess()` with the requested collection and install an
equality checker on the engine, demonstrating a separate resource-bound path.

The HTTP index and query handlers receive `HttpServer`'s shared secondary
index manager. MCP AQL uses the same host manager through the exact injected
query-engine identity; MCP does not create a local manager. RPC collection queries, search
and pagination are direct scans only in the `ThemisRPCService` JSON-RPC
helper; no production host registration/call site was found. The gRPC service
is registered by `main_server` when enabled. The host injects an AQL engine
adapter and, when the configured vector manager initializes, a global
`IVectorIndex` adapter. Vector and filtered-vector RPCs remain
`UNIMPLEMENTED` before provider execution because that adapter is unscoped.
The separate manager-bound `VectorIndexManager::initScoped()` core provides
namespace-local candidate generation but is not resolved or injected for RPC
requests; hybrid search therefore has only its sparse AQL path. Document CRUD
and batch methods use the injected bearer-auth middleware. Query/search RPCs
use their own bearer and exact tenant/collection policy gates rather than the
document authorization helper; those gates do not route vector searches to the
scoped core. Focused service tests do not prove the full host composition. See
the [API contract](../api/ARCHITECTURE.md) for transport and authorization
limits.

### Excerpt trusted-server persistence

`TenantEntityOperationService::read` is a separate internal single-entity
building block. It acquires exact local tenant/collection policy, current
static-credential and tenant-directory fences before opening a tenant
transaction and holds them through the checked read and confirmed rollback.
The result limit is enforced before an oversized storage value is copied into
the result allocation, while RocksDB may still inspect the backing value to
determine its size. Locks and synchronous storage calls have no deadline;
the direct service read's fences do not themselves cover later response
publication. The Agent Skills route adds a separate publication lease. This
method is not attached to MCP, HTTP, or ordinary entity routes.

`registerTenantEntityReadSkillTool()` binds an internal `ToolRegistry` to one
fixed middleware identity and that identity's credential revision. The model
may provide only collection and primary key. Delegated dispatch additionally
requires exact `tool.invoke` and canonical `entity.read` grants, charges
candidate/content budgets, and discards a result if the delegation expires
during the synchronous read. The exact collection and tool policy callback is
rechecked before and after the provider read, and admitted tool policy is
rechecked by the one-shot executor before returning the result. The helper is
registered by `HttpServer` only for the explicitly enabled Agent Skills HTTP
route; it remains unavailable to MCP and ordinary route dispatch. The route
combines exact route policy, credential scope/revision, tenant directory and
canonical collection grants before one-shot composition. Service-side storage
calls remain non-cancellable. Before publication, the original policy
generation, credential revision and tenant generation are reacquired together;
the returned RAII lease is held through response construction, and any change
discards the result. External route-policy evaluators remain snapshot-based.
The companion shape tool reads through the same service and emits only sorted
field descriptors. The route requires `llm.skills.audit.write`, an exact write
grant for reserved collection `__agent_skill_runs`, and a configured available
governance key. Before HTTP 200, the full pinned `SKILL.md` and final response
are encrypted and committed with hashes, identity, revision, mode, model, tool,
token, and timing metadata in one tenant transaction. The committed record is
closed-schema and is rejected when unknown fields, plaintext payload fields,
key-ID mismatches, hash mismatches or invalid encrypted blobs are present.
Persistence uses version-zero optimistic create, so duplicate execution IDs
cannot replace prior audit evidence and committed records survive reopen.
Database commit is intentionally prior to response construction; network
delivery is not part of the transaction and is not exactly-once. Field
values, ciphertext and nested content are discarded from shape results
before budgeting and return.

Time-series providers remain outside the skill host. `TSStore` keys are global
`metric/entity` series, while transaction entity keys can be tenant-qualified.
An exact collection grant therefore does not authorize the corresponding
series namespace. No delegated time-series adapter is registered until storage
identity, ingress and migration provide an injective tenant boundary.

Schema providers are also outside the skill host. `SchemaManager` discovers
table names and properties by scanning database-wide keys and caching the
result without tenant input. The trusted host therefore cannot turn an exact
collection grant into a proof that a `getTable()` result is tenant-local.
Future skill metadata admission requires a separate provider over a physical
tenant-qualified prefix, not an MCP bridge or global schema cache export.

`TrustedExcerptEntityRepository` is an internal server-side consumer of
`TenantEntityOperationService` and `TransactionManager`. It stores one
version-1 base/profile aggregate row and durable idempotency outcomes, using
OCC for create and expected-revision replacement. It reuses exact
tenant/collection grants and credential, tenant-directory, and policy commit
fences. This is a bounded RocksDB-backed persistence slice, not a
backend-neutral repository API. `HttpServer` recognizes the Excerpt entity
routes but returns `503` before invoking the adapter: both reads and mutation
outcomes require revocation-safe network disclosure. The internal adapter
remains usable only by trusted callers that enforce their own disclosure
boundary. Prior local TLS testing predates this gate. Source-binding
persistence, source rights/currentness, lifecycle operations, and broader
recovery guarantees remain outside this adapter. See the
[Excerpt data contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#proposed-entity-repository-contract)
and [module architecture](../excerpt/ARCHITECTURE.md).

<!-- Historical description retained for audit; the handler claim is incorrect
for this checkout.
The dedicated `ExcerptEntityApiHandler` provides the in-process
create/read/replace/resolve operations. It requires bearer identity, exact
tenant binding and the existing live credential/policy/tenant fences. It does not use
generic `/entities` CRUD or infer source rights, evidence authorization,
publication or legacy Wiki migration. Restoring network ingress requires a
bounded transport disclosure fence and revocation, cancellation and shutdown
evidence; no unsafe enable switch is provided.
-->

No dedicated `ExcerptEntityApiHandler` is implemented in this checkout.
The internal [`TrustedExcerptEntityRepository`](excerpt_entity_repository.h)
provides in-process create/read/replace/resolve operations for trusted callers,
not a bearer-authenticated transport handler. The
[`HttpServer` route dispatch](http_server.cpp) returns `503` for these routes.
Restoring network ingress requires a bounded transport disclosure fence and
revocation, cancellation and shutdown evidence; no unsafe enable switch is
provided.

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

The SAGA audit batch routes are separate from saga execution and are
externalized through `ISagaAuditProvider`. Batch list/detail/verify retain the
`audit:read` gate and flush retains `admin`. The host publishes the provider's
exact status/body, rejects error-shaped 2xx responses, and returns 503 when the
external provider is not registered. This checkout does not contain the
prospective external implementation, so persisted format, producer wiring and
flush durability remain external dependencies rather than host-owned behavior.
The utility format/producer gap remains tracked by
[UTL-SAGA-LOG-01](../utils/ROADMAP.md#short-term-3-6-months); host admission and
ingress evidence are tracked by
[SVR-SAGA-AUDIT-01](ROADMAP.md#in-progress). See the
[SAGA audit API contract](API.md#saga-audit-batch-api).

The Group 7 schema tools are now split by ownership. Metadata explicitly
contributes `schema_validate` over the canonical schema read and
`schema_diff` over the exact host-owned `SchemaVersionManager`. Both require
collection-specific `READ_SCHEMA`; schema diff also retains an MCP
administrative credential fence through synchronous history access. Its string
versions are strictly positive decimal integers, omitted versions resolve to
current, and same-version output is a real empty manager diff.
Batch B10 now contributes `explain_query` from the query module through
`QueryExplainOperation`. It retains the exact host `QueryEngine`, `PolicyEngine`,
credential and tenant identities, shares strict AQL/SQL/Cypher preparation with
`QueryReadOperation`, authorizes every exact collection before the sole
`explainAql(..., false)` call, and bounds input and serialized-plan bytes.
Cancellation/deadline are checked immediately before and after synchronous
planning; the planner is not claimed interruptible, and `EXPLAIN ANALYZE` is
not exposed.

The Group 1 graph tools are also incomplete: the default set registers
`kg_neighbours` and `kg_shortest_path`, while the graph module explicitly
contributes `kg_node_properties`; the planned `kg_subgraph` remains absent.
The two traversal handlers build AQL and call the MCP
`toolQuery` handler; `kg_neighbours` caps mapped output only after the full
query result is returned, while `kg_shortest_path` does not apply its
`max_hops` value to traversal. This couples one tool handler to another
handler's response envelope and does not bound backend work. The explicit
node-property endpoint uses the canonical tenant entity read service and does
not read raw graph keys or query AQL. See
[SVR-MCP-GRAPH-01](ROADMAP.md#short-term-3-6-months).

The Group 2 vector/search tools are registered but have no successful
end-to-end path in the inspected default handlers: semantic search passes
nonempty `bind_vars` that `toolQuery` rejects, while builds without LLM support
fail before query execution. Hybrid and RAG depend on that same failing path;
the hybrid lexical leg is `CONTAINS` with a constant score, and the RAG
`rerank` option only re-sorts existing scores. The host query engine retains
the configured vector-index owner, but these handlers do not invoke an ANN
provider. Batch B8's separate `vector_index_inventory` is an administrative
index-owned operation over the exact host registry: MCP network `admin`
admission and an operation `vector:index:inventory` credential fence are
required before registry access. Its generation-bound snapshots publish
complete/partial state and retain no caller-visible offset; at most one
principal/credential-bound opaque continuation cursor is active. Tenant-scoped
`vector_index_list` is unchanged. The search unit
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
index tools removed from network MCP. For the Batch A schema path,
`schema://database` is no longer a default transport-local `resourceSchema`:
metadata explicitly contributes it over the canonical host-owned operation.
The remaining generic `handleResourcesRead` wrapper still represents handler
JSON as resource content, so newly contributed errors must not be confused
with the absence of a JSON-RPC-level read result. See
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
MCP reads metadata through the host-injected `SchemaManager`. Their response shapes and
edge policies differ. The [plan's candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#stats-candidate-inventory)
records the evidence and leaves the shared-slice selection open.
By contrast, HTTP `GET /api/v1/schema`, MCP `get_schema`, and MCP
`schema://database` now invoke one host-owned
`metadata::SchemaReadOperation`. `main_server` creates the one `SchemaManager`
and operation; HTTP and MCP receive explicit registrations rather than
discovering or constructing providers. The same operation checks the trusted
principal/tenant, exact `READ_SCHEMA` grant, and provider availability before
the synchronous manager call. Missing providers and denied grants are terminal
outcomes (HTTP 503/403; explicit MCP error content), not instructions to scan
through another manager or return an empty schema. HTTP deadline and post-call
credential checks suppress stale publication; cancellation and deadline are
post-checks because `SchemaManager` cannot be interrupted after dispatch. MCP
preserves its protocol-specific result envelope and currently supplies no
deadline or stop token to this operation. The
[schema candidate inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-candidate-inventory)
records the implemented source shape and the remaining E2E evidence gate.
The [RPC/wire inventory](MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-across-rpc-and-wire)
distinguishes per-collection RPC metadata from full-schema reads and the two
different wire implementations; it does not assert optional listeners are live.

For the entity HTTP path, `HttpServer` dispatches to `EntityApiHandler`; the
main-server composition root supplies the same RocksDB-backed storage,
secondary-index and transaction managers. This is not a universal
`StorageEngine` intermediary. `handleGet` reads the canonical
`rel:<table>:<pk>` key through the statusless storage API and maps an empty
optional to HTTP 404, including backend read failures. GET splits the entity
key at its first colon and requires non-empty table and primary-key parts; all
remaining colons stay in the primary-key text. This parsing does not provide
guaranteed namespace protection or reject a second colon.
POST, PUT and DELETE also split at the first colon and rely on
`TransactionManager` validation, which rejects colon-containing primary keys
for transactional mutations. The HTTP handlers do not provide a uniform
second-colon rejection or HTTP 400 contract, including for batch operations, so
this path does not impose a key-migration requirement. Query collection
authorization rejects colon-containing names before execution. Other access
paths require independent validation.

The separate `MvccApiHandler` uses `MVCCStore::getLatest()` or
`getAtTimestamp()` for reads and also maps `nullopt` to HTTP 404. Those
optional-returning methods can collapse iterator creation/read errors into
`nullopt`, so an MVCC backend failure can be reported as a missing version.
The checked `getVersionAtTimestamp()` is not used by this handler. Preserve
the storage error distinction when mapping MVCC responses; see the linked
storage and server roadmap items.

Single PUT/DELETE currently begin a `TransactionManager` session and call
`Transaction::putEntity`/`eraseEntity`. The transaction stages its OCC marker
and `entity:<table>:<pk>` record, then invokes the transaction overload of
`SecondaryIndexManager`, which writes the separate `rel:<table>:<pk>` record
and index entries in the same RocksDB transaction. Transaction reads use the
`entity:` record; GET and query hydration use `rel:`. These are two
source-backed primary representations, not one shared read contract. The
handler calls the no-tenant `beginTransaction()` overload after checking the
verified tenant against the configured entity tenant; this does not establish
per-tenant key-prefix isolation.

`handleBatch` prepares each operation before opening a transaction, then stages
all executable PUT/DELETE operations through `Transaction::putEntity` /
`eraseEntity` in one transaction. Entity records, relational records, indexes
and OCC markers therefore share the transaction outcome. Malformed or
unencryptable operations remain per-item preparation failures; a later
transactional failure aborts every executable operation. By contrast,
`handleBulkNdjson` writes caller-supplied or generated raw keys through
`RocksDBWrapper::put`, without transaction/OCC or secondary-index maintenance.
Authenticated NDJSON import is currently rejected until canonical collection
mapping is defined. The handler checks the boolean storage-write result and
reports per-document failures; this does not make imported records queryable
or transactional. See the [storage architecture](../storage/ARCHITECTURE.md),
[index write boundary](../index/ARCHITECTURE.md#secondary-index-write-boundary)
and [transaction architecture](../transaction/ARCHITECTURE.md).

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

Single `handlePut` enforces write concern after the primary transaction commits.
The wait is skipped when the replication coordinator is absent or the feature
is disabled; unrecognized concern text is parsed as ONE. A failed wait can
therefore return an error after the primary entity, relational record and
secondary indexes have committed. PUT's geo hook and CDC publication are also
post-commit best-effort steps; DELETE's geo cleanup instead runs before its
transaction commits. The RAID strategy has separate outcome rules. Do not
infer replica acknowledgement, sidecar consistency or power-loss durability
from local transaction success. See [`entity_api_handler.cpp`](entity_api_handler.cpp),
[sharding architecture](../sharding/ARCHITECTURE.md) and the local
[storage durability contract](../storage/ARCHITECTURE.md).

The batch transaction aborts the complete executable set after a staging or
commit failure; it does not provide independent per-operation rollback.
Preparation failures are excluded before the transaction, so valid operations
can commit alongside malformed or unencryptable entries. Its index uniqueness
boundary remains that of the transaction overload documented by the
[index module](../index/ARCHITECTURE.md#secondary-index-write-boundary).
The batch's transactional outcome and remaining same-key/index edge cases are
tracked in the [server roadmap](ROADMAP.md).

The `themis_server` bootstrap resolves `RocksDBWrapper::Config` through
[`rocksdb_startup_config.h`](../../include/server/rocksdb_startup_config.h)
before opening storage in [`main_server.cpp`](../main_server.cpp). The selected
`storage` object maps memory/cache, BlobDB, parallel tuning, compression,
`force_sync_on_write` and `wal_bytes_per_sync`. The WAL threshold is expressed
in bytes and accepts non-negative integer JSON/YAML values. `THEMIS_ROCKSDB_SYNC`
overrides the per-write sync config when set; malformed durability values or a
non-object storage section abort startup. The resolver reports each durability
setting's effective source, and focused tests assert default, config, environment
override and invalid-value behavior. This is a configuration-to-wrapper contract,
not evidence of power-loss durability or recovery; those guarantees remain
owned by the [storage roadmap](../storage/ROADMAP.md).

Entity PUT/DELETE handlers append a direct CDC feed event after the primary
change and log recording failures without failing the request. Batch CDC now iterates only executable
operations after their shared transaction commits; failed transaction staging
does not publish events. Batch before-image capture uses
`Transaction::readEntityJson` before each mutation, but that API returns
`nullopt` for both an absent entity and a failed read, so an absent snapshot
does not prove absence at mutation time. The direct
`Changefeed::recordEvent` append remains a best-effort post-commit effect, not
atomic with the entity write. Separately,
`TransactionManager::stageEntityPut/Erase` stages an outbox intent in the same
MVCC transaction as supported entity mutations; the host does not start
`OutboxRelay`, so that intent does not establish downstream feed delivery.
Batch PUT CDC values and after-snapshots use the post-encryption entity
representation. Single and batch
PUT geo hooks now receive the same post-encryption representation, and the
single PUT non-ONE logical WAL value uses it as well. A protected geometry or
location field is consequently unavailable for new spatial-index updates.
Before PUT, the transaction captures the prior entity JSON; after commit the
handler best-effort removes the prior sidecar before inserting from the new
representation. Batch PUT uses each operation's transaction preimage in the
same post-commit sequence. An update from unprotected to protected geometry
therefore attempts to remove the old sidecar when its preimage is available
and parseable. `readEntityJson()` returns `nullopt` for both absence and read
failure, so cleanup is not guaranteed. These sidecar effects remain
non-transactional; untouched entities and previously written WAL records are
not retroactively sanitized when a collection's encryption policy changes.
Single DELETE also captures its JSON preimage through the transaction and
removes the sidecar only after commit; its optional snapshot has the same
absence/read-failure ambiguity.

Single PUT and batch PUT share the fail-closed schema-encryption helper.
Single and batch PUT CDC after-images, geo-hook input, and single PUT's
non-ONE logical WAL value use the post-encryption entity representation. This
does not establish remote replica delivery or sanitize records written before
the change. These are configuration-dependent source paths, not evidence about
any deployment's exposure or storage encryption. Remaining capture and copy
boundaries are tracked in the [protected-field task](ROADMAP.md).

For group-context reads, `EntityApiHandler::handleGet` and
`QueryApiHandler::handleQuery` preflight every encrypted field before reading
group key material. The verified principal groups must contain the exact
persisted `<field>_group`; that group must also occur in the collection
schema's non-empty `allowed_groups` string array. Missing or wrong verified
membership and schema-disallowed membership return 403, while missing or
malformed persisted group context and confirmed missing group key state return
404. Provider/backend failures return 503. The handlers use
`PKIKeyProvider::getExistingGroupDEK()` and do not fall back to the user DEK.
This closes the current group authorization gap but does not claim that
arbitrary ciphertext or provider corruption is a successful decryption. See
the [server read-decryption task](ROADMAP.md) and the
[security provider contract](../security/ARCHITECTURE.md).

`HttpServer` passes a request `RequestContext` to `QueryApiHandler::handleQuery`,
but ordinary optimized and non-optimized execution branches use requestless
query methods, with handler timeout checks only immediately before and after
the synchronous operation. The explicit full-scan fallback is the branch that
forwards the context. The same handler parses range and ordering constraints,
but its default optimized path passes only ordered equality predicates to
execution. Both behaviors are tracked in the [server](ROADMAP.md) and
[query](../query/ROADMAP.md) roadmaps.

The HTTP/1 plain/TLS session sends each returned `response<string_body>` with
one `async_write` and reads the next request only after successful completion.
Timeout closes the connection; disconnect observation is a checkpoint, not
producer cancellation. The HTTP/2 route also receives a complete response;
chunked HTTP/1 body framing is decoded into a complete copy, then copied into
the per-stream response buffer before the nghttp2 callback slices it for
transport. This is not producer-coupled streaming. The HTTP/2 write-buffer
scheduling path is a protocol-ordering test risk only: no lost/overlapping
output was reproduced.

HTTP/3 submits the complete route body and forwards headers without HTTP/2's
hop-by-hop filtering, including `Transfer-Encoding`. Its DATA reader expects a
body pointer in `stream_user_data`, but the visible submission path does not
establish that payload's owner/lifetime. Treat that as a blocking source
uncertainty, not a confirmed dangling-pointer defect; owner-chain review,
HTTP/3 chunked-framing compliance tests and protocol runtime tests are required.
UDP send and congestion behavior were not measured.

The collection-query `stream` option materializes query results and JSON
before the chunked writer constructs fragments and a complete encoded
`string_body`. LLM SSE handlers buffer generated events (up to the 1 MiB
response limit); query and continuous-query SSE handlers also build complete
bodies before returning. SSE or `Transfer-Encoding: chunked` therefore does not
mean incremental network delivery, transport-coupled backpressure, or
disconnect cancellation. The following changefeed paragraph records its
queue/drop and delivery evidence. The source paths and evidence limits are
summarized in the [server API contract](API.md#http-response-delivery-and-stream-shaped-endpoints);
the existing [incremental response task](ROADMAP.md#in-progress) owns the
cross-protocol acceptance work.

`ChangefeedApiHandler`'s fallback event-driven SSE queue can drop oldest
events at capacity and tracks delivered events only after the stream run;
the code does not establish end-to-end at-least-once delivery for this path.
When the injected writer is absent, `AsyncSSEStream::run` subscribes to live
events rather than replaying `from_seq`, sleeps in the handler, and appends
to an in-memory response body returned only after the run ends. This path
does not establish incremental network streaming or cursor-based catch-up.
See the [CDC architecture](../cdc/ARCHITECTURE.md) and
[`changefeed_api_handler.cpp`](changefeed_api_handler.cpp).

HTTP/1 plain and TLS WebSocket upgrades are intercepted before the ordinary
route pipeline and invoke the exact-path registered access check. The dedicated
CDC routes require `cdc:subscribe` at that boundary and retain the
provider-verified principal/tenant in the session. CDC subscription frames and
delivery bind one exact collection to the tenant and current credential; raw
`key_prefix`, identity drift, missing policy providers and unavailable
group/partition decisions fail closed. Manager polling rechecks authorization
and revocation closes/removes the session before another delivery. Generic
query messages call `QueryApiHandler`
directly rather than re-entering the HTTP route pipeline; the validated upgrade
token is not automatically forwarded. `/mcp/ws` has separate Origin checks and
per-message authorization against the original request identity. See the
[API contract](API.md#http-websocket-ingress-authorization-and-delivery-boundaries)
for source detail and test limits. The existing
[CDC WebSocket authorization task](ROADMAP.md#in-progress) owns remediation
and per-message identity/scope tests.
The HTTP changefeed GET/SSE/ACK handlers also use caller-supplied prefixes or
consumer IDs without the tenant-resolving helper; these paths do not establish
tenant/collection isolation or revocation handling.

The HTTP session queue is count-bounded, not byte-bounded; the separate wire
WebSocket queue has no observed bound. HTTP CDC progress after enqueue is not a
network acknowledgement or proof of peer delivery. Handshake/read/write
failure, normal close and delayed CDC authorization denial now remove the
session from the manager. This addresses stale ownership, not byte limits. The HTTP
connection counter is released with the original session after socket
transfer, not by an independent upgraded-WebSocket admission cap. Shutdown
dispatches Beast close on the session executor, but latency has not been
measured. The existing [session lifecycle task](ROADMAP.md#in-progress) owns
byte bounds, admission, removal/reaping, delivery semantics and asynchronous
close tests. These are source observations, not measured resource or delivery
guarantees. The CDC poll still scans the active manager map, and queued writes
remain an entry-count rather than a byte-bound contract.

The wire-protocol WebSocket server is a separate network ingress and does not
inherit HTTP auth or route scopes. Its explicit identity/resource
authorization work is tracked by the [network P0 task](../network/ROADMAP.md#in-progress);
do not infer equivalence from the shared WebSocket transport library.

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

On shutdown, `HttpServer::stop()` closes intake and attempts a bounded drain,
then force-closes remaining sessions; it can proceed while request or RAG work
is still reported active. In the default `CloseWhenIdle` mode, its
resource-lifetime state shuts down the vector index and closes RocksDB only
when RAG leases are idle and the `TransactionManager` has no active sessions.
If manager sessions remain, the server logs a warning and defers
query-resource/RocksDB shutdown; the external storage owner must close them
after transaction cleanup or destruction. With `DeferToHost`, which the process
composition root uses, server-owned query/storage teardown is left to the host
even when those resources are idle. This avoids closing RocksDB beneath a
retained transaction handle during `stop()`, but deferred resource shutdown is
not automatically retried after sessions finish. The host now destroys
`g_server` and releases its `TransactionManager` before its explicit
`db->close()`, keeping index owners alive through manager cleanup. An isolated HTTP fixture verified this sequence for a normal
active manager session. The opt-in Windows process check stages an entity through
`POST /transaction/begin` and verifies it remains absent after the manager's
graceful-shutdown rollback and database reopen. It does not inspect recovery
records or inject storage failures; separately committed entities were read
back after restart. A separate empty-session HTTP rollback check observed
unknown-ID 404, rollback 200, repeated rollback 409 and one abort counter
increment; a concurrent commit/rollback submission produced one winner. Neither
the concurrency probe nor shutdown check forces every interleaving. Retained external transaction handles or direct storage
transactions can outlive manager destruction, and unconfirmed cleanup remains
unresolved; none of these establishes bounded close or safe ordering for
arbitrary `TransactionWrapper` users.
The host shutdown order now keeps database ownership explicit:
`main_server.cpp` calls `stop(DeferToHost)` to drain HTTP intake without asking
`HttpServer` to close the shared RocksDB instance, requests retention-worker
stop, stops and joins the shard-repair worker, then joins retention before
releasing the server and transaction manager and explicitly closing RocksDB.
Indexes remain alive while transaction-manager cleanup runs. The retention
worker waits against a `steady_clock` deadline through an interruptible
condition-variable helper, and a non-positive configured interval is rejected
when retention is enabled. `ShardRepairEngine::stop()` wakes its worker and
directly joins it rather than detaching a timed-out worker.

Partial startup follows the same dependency boundary. The composition root
uses `ProcessStartupLifecycle` as local RAII state, registering cleanup
immediately after RocksDB, HSM, outbox, shipping, handler/HTTP, repair and gRPC
resources are acquired. Destruction runs those actions once in reverse order:
listeners and workers stop before handlers, HSM or storage are released. Local
RESP3, PostgreSQL and retention owners remain responsible for their own joined
transport/worker teardown. Cleanup continues after one owner reports an error,
and repeated rollback is a no-op. Startup fault checkpoints report failures
through the same `HostReadiness` inventory, so no ready banner or partial-ready
state is possible after a phase failure. This is process-local composition
infrastructure, not a global service registry or compatibility wrapper.

This is the preferred composition pattern for shared resources: the composition
root owns the database lifetime, servers stop intake and drain their own work,
and process-owned workers are quiesced before their borrowed providers are
closed. `DeferToHost` is an explicit ownership choice, not a second storage
wrapper. The direct join can still wait indefinitely for an active repair or
retention callback, and the stop surface has no cancellation/deadline outcome.
Retained external transaction handles or failed cleanup remain separate open
risks. A combined 2026-12-06 process E2E observed the real retention marker on
two generations, clean normal exits, and an HTTP transaction active at the
first stop. The transaction disappeared on reopen without publishing its
staged entity. This establishes the combined empty-policy/idle-worker and
active-managed-transaction path, not an active retention or repair callback.
Recorded isolated
HTTP and host-like shutdown tests and the earlier process
check do not prove process-wide worker quiescence or bounded shutdown;
see the [server roadmap](ROADMAP.md#process-worker-and-storage-shutdown)
and [sharding roadmap](../sharding/ROADMAP.md#repair-worker-lifetime-and-inventory).

The composition root owns a process-level `HostReadiness` inventory. Every
enabled transport, provider, or worker enters `pending` and must report its
actual startup outcome. Failed entries retain an explicit error detail; disabled
capabilities are inventory-only and do not participate in the gate. HTTP,
enabled Health/Error and HTTP/3, gRPC, retention, shard repair, modules, and
ConcernsContext feed the same inventory. The host does not print a ready banner
or enter steady state while an enabled entry is pending or failed.
`/health/ready` combines this aggregate with storage and runtime recovery
checks. A missing aggregate or a successful listener alone is not readiness.
The remaining live fault-injection and partial-teardown matrix is tracked in
[the server roadmap](ROADMAP.md#host-readiness-and-transport-startup).
The composition root also owns independent transport readiness domains.
`HttpServer::start()` logs a ready message after HTTP listener startup even if
the optional Health/Error service or enabled HTTP/3 handler failed
non-fatally. `main_server.cpp` starts HTTP and optional gRPC separately. Its
initial gRPC startup is fail-closed when either WAL or ThemisDB service stubs
are present: listener, credential/TLS/mTLS, selected-bind-port and
`BuildAndStart()` failures return nonzero before the process-ready banners.
The intentionally absent-stub case is a successful skip. The SIGHUP TLS reload
path checks the result and leaves gRPC stopped on failure. Explicit plaintext
development opt-in and degraded-build profile policy do not bypass requested
secure credentials.
Repair-engine and `ConcernsContext` construction failures are warning-only,
while startup may still expose HTTP as operational. Required HSM/provider
failures can abort startup, but the host has no common readiness report that
aggregates actual HTTP listener, gRPC listener/service, process worker and
provider outcomes. The [server roadmap](ROADMAP.md#host-readiness-and-transport-startup)
tracks a unified, edition-aware readiness contract. The current banners must
not be interpreted as proof that every advertised transport or optional
capability is running.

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
  Bootstrap defaults are `enable_tls=false`, empty credential/CA/cipher paths
  and `tls_min_version=TLSv1.3`. The `tls.*` schema in
  `config/core/security.yaml` and the `security.*` fields in
  `config/editions/military.yaml` are not translated by this listener parser;
  `THEMIS_WAL_GRPC_*` controls a separate RPC TLS path. With listener TLS
  disabled, ordinary HTTP is plaintext. TLS initialization errors are fatal;
  the HTTP server build option defaults ON, while HTTP/2 is separately gated
  (default OFF); listener TLS is a runtime `server` setting, not a separate
  edition-specific compile option.
  Accepted sockets use either an SSL or plain session according to listener
  configuration, with no fallback when the SSL context is unavailable and
  handshake failures closing the session. In mTLS mode OpenSSL verifies a
  client certificate against the configured CA and requires its presentation.
  Successful handshake code logs the subject but does not propagate peer
  identity to `AuthMiddleware`, `PolicyEngine` or tenant context; no production
  composition calls `AuthMiddleware::enableMTLS()`. HTTP application identity
  remains bearer-derived, so transport mTLS is not application-principal or
  tenant authentication in the current path. The separately callable
  middleware mTLS API is dormant and does not currently enforce scope or map
  certificate roles/tenant; details and test limits are in [`API.md`](API.md).
  See the existing [HTTP identity propagation task](ROADMAP.md#in-progress).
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

### HTTP admission: rate limiting

The `HttpServer` admission boundary owns both the legacy limiter and the
per-client `RateLimitingMiddleware`; the middleware is selected first, leaving
the legacy limiter as a dormant fallback in normal host construction. The
middleware chooses one bucket key (JWT user ID when extracted, otherwise
client IP) and applies configured path-prefix overrides. Its refill rate is
converted to an integer token rate, so fractional rates are truncated with a
one-token/second floor. A server-level mutex serializes middleware checks;
this is a source-derived concurrency property, not a measured performance
result. The active 429/header contract, runtime configuration boundary and
protocol admission exceptions are documented in the [server API contract](API.md#http-request-rate-limit-contract).

Rate admission occurs only after the HTTP request has been read and basic
body/path/version checks have completed; it does not protect ingress bandwidth
or body-read cost. Generic HTTP routing receives the check, but upgrades,
HTTP/2 CDC's direct subscription path and native MCP dispatch do not uniformly
share it. Explicitly define intended coverage and test each supported protocol
before describing this as a universal server control. The open consolidation,
configuration and test-registration work is tracked in the
[server roadmap](ROADMAP.md#in-progress).

### HTTP request-body intake and resource boundary

HTTP/1 sessions use Beast `async_read` into a complete `request<string_body>`.
`routeRequest()` applies the application body cap (default 10 MiB, overridable
by `THEMIS_MAX_BODY_BYTES`) and header cap (default 8192 bytes) only after that
read. The route-level body check returns 413 when reached; zero disables that
application check. The Beast parser's own default body limit is lower (about
1 MiB), with an 8192-byte parser header limit, and the session does not set
either parser limit explicitly. Parser errors are logged and close the
connection without a mapped HTTP response, so neither the application 413 nor
the route-level 431 is guaranteed for input rejected earlier by the parser.
HTTP/1 chunked transfer is fully parsed into the body before route dispatch.

HTTP/2 and HTTP/3 callbacks append received DATA to per-stream strings; stream
completion then copies the full body into a Beast request before generic route
checks. No early application body cap or aggregate body-memory budget is
established in those paths. HTTP/2's socket read buffer and concurrent-stream
setting, and QUIC transport flow credit, do not constitute an aggregate
application memory limit. The HTTP/2 CDC direct subscription branch does not
use generic `routeRequest()` checks. No request-body decompression path was
found in the inspected server code.
nghttp2 automatic window updates are disabled and no consume/window-update call
was found; whether a request stream stalls is not established by source
inspection alone.

The HTTP/1 read timeout defaults to 30 seconds and sends 408 before closing
the connection. HTTP/2 read timeout closes its connection rather than
returning a stream-local 408; HTTP/3 transport-expiry outcome was not verified.
Current tests do not establish live parser rejection, slow-client behavior, or
bounded memory under multiplexed uploads. The open parser/route alignment,
aggregate-budget, and end-to-end test work is tracked in
[`SVR-HTTP-BODY-LIMITS-01`](ROADMAP.md#in-progress).
Source evidence is in `http_server.cpp:2564-2602,5745-5849,15643-15681`,
`http2_session.cpp:447-484,589-657`, and
`http3_session.cpp:804-884,1323-1339,1431-1443`; current test scope is
`tests/chaos/test_chaos_network.cpp:82-162` and the HTTP/2/3 protocol tests.
HTTP/2 and HTTP/3 options default OFF; HTTP/3 is forbidden for Minimal and
Military editions, so existing protocol test presence does not establish
runtime qualification.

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
**Files:** `src/server/http_server.cpp`, `include/server/http_server.h`, and the registered route handlers. The separate API implementation is in `include/server/api_gateway.h` and `src/server/api_gateway.cpp`.
**Contract:** Production HTTP dispatch and its route/auth/admission decisions belong to `HttpServer`. No production construction of standalone `APIGateway` or `DistributedGateway` was found under `src/`; concrete gateway construction is limited to the example/tests in the bounded trace. Build inclusion when HTTP is enabled is not host wiring. The standalone `APIGateway::handleRequest()` implements optional injected token authentication, admission, route selection and local/shard paths, but does not establish route-scope authorization or production dispatch.
**Failure Mode:** Standalone gateway configuration/loading has permissive fallback and incomplete controls; details and exact evidence are in the [server API contract](API.md#standalone-apigateway-distributedgateway-removal-target). Treat the public gateway header as a removal target, not a compatibility implementation. A bounded external embedder/API-impact check is required before deletion; if it establishes no contract or consumer, remove it and clean up its examples, tests and docs under [SVR-APIGATEWAY-REMOVE-01](ROADMAP.md#in-progress).

### Critical Integration: Auth Middleware → Security / Auth
**Files:** `include/server/auth_middleware.h` ↔ `include/auth/` + `include/security/`
**Contract:** `AuthMiddleware::authorize(token, required_scope)` returns an `AuthResult`; callers must check `authorized` before using its identity context. The standalone gateway and individual HTTP routes invoke auth according to their configuration and route logic; there is no module-wide `AuthMiddleware::process()` stage. The standalone gateway does not establish route-scope authorization.
**Failure Mode:** The caller determines the response mapping for a denied result. Do not assume one status code for every route or that auth is enabled globally.

`HttpServer::requireRegisteredAccess()` consults the compile-time route/scope
inventory and performs scope authorization only. It does not invoke
`PolicyEngine`; policy evaluation is an additive, handler-specific
`requireAccess()` call, so inventory completeness is not evidence that every
handler enforces a resource policy. The API contract documents the separate
empty-policy defaults, OPA fallback, forwarded-IP provenance, and policy-load
lifecycle. In particular, `reloadIfChanged()` is not called by the traced
HTTP host, and the governance watcher owns a different engine; do not infer
live HTTP policy reload from either API's existence. **Current behavior is not
the target:** the legacy `PolicyEngine::authorize()` allows when its policy set
is empty. The accepted target is to remove that default-allow API contract
without a compatibility alias/fallback, and migrate/audit every production
caller and protected route to strict fail-closed authorization. Required
missing, malformed, invalid or empty policy input must fail startup or deny
protected production access; OPA unavailability must fall back to strict native
evaluation, where only an explicit matching policy may allow. This migration
and its empty/malformed/unavailable-policy regression evidence remain open in
the [security roadmap](../security/ROADMAP.md). Any
non-security/test-only exception needs traced evidence and explicit separation.

### Client-address provenance and trusted ingress

The HTTP/1 session path removes any request-supplied `X-Themis-Peer-Addr` and
stamps the socket peer before request handling. MCP validates this internal
peer value and supplies the accepted transport peer directly to policy
evaluation. This provenance is not shared by the reconstructed HTTP/2 and
HTTP/3 requests: those paths copy request headers without stamping or clearing
`X-Themis-Peer-Addr`; HTTP/3 retains its QUIC endpoint separately but does not
pass it into the policy context. No runtime HTTP/2 or HTTP/3 verification was
performed for this trace.

The HTTP server's client-address extractor prefers the first
`X-Forwarded-For` value, then `X-Real-IP`, and only then the stamped socket
peer. It does not centrally gate forwarded headers on a trusted-proxy policy
or parse/normalize the selected value as an IP address. This address feeds
multiple IP-based decisions and records, including rate limiting, logging,
loopback classification, task context and policy evaluation; untrusted
provenance can therefore affect those outcomes. Native IP-prefix comparisons
are lexical, not a substitute for address validation.

`APIGateway::Config` declares a trusted-proxy switch (default off) and
allowlist, but the standalone extractor does not consult the allowlist;
enabling the switch selects `X-Real-IP` first, then `X-Forwarded-For`, without
peer validation. Its empty-list comment therefore does not establish enforced
trust semantics. No production gateway construction or configuration-loading
path was established in this trace, and gateway test fixtures do not establish
allowlist enforcement. Existing
Nginx examples set `X-Real-IP` and append `X-Forwarded-For`; those values are
trustworthy only when deployment topology isolates the backend from untrusted
clients and the trusted ingress sanitizes/rebuilds forwarded metadata. The
application path does not provide that isolation or enforce an allowlist.

The remediation target is one verified trusted-proxy policy shared across
HTTP/1, HTTP/2 and HTTP/3, with actual allowlist enforcement, normalized
address extraction and execution tests per protocol. This remains open in the
existing [security composition task](../security/ROADMAP.md#in-progress);
do not infer a deployed exposure or completed runtime remediation from this
source trace.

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
`AdaptiveQueryCache` for `CacheAdminApiHandler`. `QueryCacheManager` can
construct a separate result cache, but no production owner or query-execution
call site was found; the admin instance is not a shared live query-result
cache. The source comment proposing a shared accessor records follow-up intent,
not a current construction or injection path. The host constructs the handler
before assigning `auth_`, so its handler-local auth pointer remains null and
`checkAuth()` allows direct handler calls. The HTTP dispatcher has a separate
pre-dispatch gate: `routeRequest()` invokes `requireRegisteredAccess()`, and
all twelve cache-admin routes have `admin:cache:read` or `admin:cache:write`
policies in the route registry; a compile-time inventory check rejects a
dispatcher route without a policy. With authentication enabled, this gate
uses the initialized server middleware, so constructor ordering alone is not
evidence of an HTTP authorization bypass.

The built-in `THEMIS_TOKEN_ADMIN` static-token configuration does not include
the cache-specific scopes, and `AuthMiddleware::authorize()` requires an
exact scope match; that token therefore cannot use these routes unless another
configured credential source grants the required scopes. The cache-handler
unit fixture passes a null middleware, while the route-policy matrix checks
scope decisions without exercising cache route dispatch. No cache-specific
live HTTP authorization test was found. Keep the actual ingress and
credential-scope contract open until those cases are verified. The
`AdaptiveQueryCache` L3 key path also needs cross-tenant review; tenant
isolation in L1/L2 does not by itself establish tenant isolation at the RocksDB
cold tier. Track these boundaries in
[`src/cache/ROADMAP.md`](../cache/ROADMAP.md) and
[`src/server/ROADMAP.md`](ROADMAP.md).

`QueryAqlPost` has a static `data:read` route scope, and `HttpServer` passes a
cooperative `RequestContext` into `handleQueryAql`. That context carries
deadline/cancellation, not the verified principal's resource grants. The
handler takes table names from AQL and constructs `QueryEngine` with concrete
storage/index references. Before execution, it resolves every parsed `FOR`
collection through `requireTenantAndCollectionAccess()`; the route-level
`data:read` scope alone is not per-table isolation. `QueryEngine`'s optional
collection checker is not installed on this handler path, so callers that
bypass `QueryApiHandler` do not inherit this authorization. This handler calls
the query-only `AQLParser::parse`;
DML parsing/execution is implemented by the separate transaction-block runner
and is not dispatched by this route. The `data:read` policy is therefore
insufficient for table isolation, but this path is not itself an HTTP mutation
endpoint.

The AQL `AUTOML_PREDICT(model_id, immutable_version, numeric_features_object)`
slice is narrower than general table authorization: it runs only through the
authenticated single-`FOR` `QueryApiHandler` `LET`/`executeJoin()` route. That route first
authorizes each parsed collection, then independently requires
`analytics:artifacts:read` before installing the request-scoped inference
provider. The verified token tenant must match the configured database tenant
and collection authorization context. The provider performs exact pinned
`automl` artifact reads via the canonical BaseEntity-backed store; this is
read-only and is not exposed to MCP. No provider or ambient auth is attached
to the shared engine or global function registry.
The provider checks the exact raw feature set and finite preprocessing against
the deserialized model; duplicate or empty raw feature names and inconsistent
polynomial name structure fail closed. Generated labels may overlap raw names.
Duplicate LET object literal keys are rejected before object materialization.
The query layer discards all results if an inference `LET` fails; it does not
silently omit the affected row.

The artifact HTTP adapter also handles tenant-scoped
`GET|PUT /api/v1/ml/artifacts/{kind}/{model_id}/aliases/{alias}` routes.
GET requires `analytics:artifacts:read` and resolves the BaseEntity alias and
its exact immutable artifact in one RocksDB snapshot; it returns verified bytes
and identifies the version in `X-Themis-Artifact-Version`. PUT requires
`analytics:artifacts:write` and compare-and-swaps the alias using an explicit
`expected_version`; stale expectations fail with 409. Tombstoned targets cannot
be resolved, and no older-version fallback is performed. This route does not
load the shared in-memory serving registry.

The same authenticated adapter exposes
`GET /api/v1/ml/artifacts/training-runs` for bounded, tenant-scoped listing of
run metadata written by trusted internal callers. It shares the existing
artifact-read route scope and reports dataset revision references as
unverified; it cannot create, schedule, or start training.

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

### Critical Integration: Graph HTTP Dispatch

**Files:** `src/server/http_server.cpp`,
`src/server/graph_api_handler.cpp`, and
`include/server/route_auth_policy.inc`.
**Contract:** The route gate requires `data:read` for traversal and
`data:write` for edge mutations, but does not bind a verified tenant to the
unscoped graph keys. The dispatcher holds `api_handlers_mutex_` while the
complete graph handler call runs; a synchronous BFS therefore serializes
other graph requests and any other guarded handler call until it returns.
This is a source-derived contention risk, not measured latency evidence; the
graph roadmap tracks tenant isolation, lock lifetime and concurrency
acceptance.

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
same unfiltered query. A nonempty flat object accepts string, integer, finite
double, and boolean equality predicates. The handler uses `BaseEntity`'s
canonical scalar-index encoding, then intersects secondary-index candidate
keys and invokes ANN with the resulting whitelist. Invalid shapes, missing
index wiring, and unavailable fields fail visibly rather than degrading to an
unfiltered search.

The manager selects HNSW, ScaNN/DiskANN, or its cache/storage brute-force path
according to its initialized state. HNSW, ScaNN and brute-force responses are
sorted by ascending distance before return; DiskANN ordering is delegated to
its backend. The HTTP route serializes the manager-returned order without
independent validation, resorting or merging, and labels the value
`distance` even when the configured/backend metric differs. An observed
deadline/cancellation discards partial output and returns HTTP 504. Manager
errors for unfiltered searches return HTTP 500; filter dependency and scan
errors use the handler's explicit client or service error response. Cursor
mode is an offset cursor: each page reruns the KNN search with `k + offset +
1`, then slices the in-memory result into the requested page. This is not a
backend cursor or snapshot across pages.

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

### Critical Integration: HTTP secondary-index DDL

`POST /index/create` is dispatched to `IndexApiHandler::handleCreate()` and
requires the route-level `index:write` scope. The request schema registered by
`HttpServer` instead requires `field` and declares `field`, `type` and
`options`; the handler consumes `table` and `column` or `columns`, not `field`.
Full-text configuration is read from `config`, which the registered schema
does not declare. Because request validation precedes dispatch, these
contracts disagree.
`tests/network/test_http_range_index.cpp` uses table/column bodies without
`field`; this is source-level test intent, not executed integration evidence.

The handler calls `SecondaryIndexManager` directly, bypassing the separate
`IndexManager` facade/adapter creation path. It maps all failed create statuses
to HTTP 400, including storage, scan and commit failures. The table comes from
the request, but this handler path has no verified collection/tenant resource
context; `index:write` alone is not table authorization.

`POST /index/drop` reaches `IndexApiHandler::handleDrop()`: only
`type: "range"` dispatches to `dropRangeIndex()`, while all other requests call the
regular `dropIndex()`. Specialized drop methods for composite, sparse, geo,
partial and full-text indexes are not selected by this route, so the handler
can report success without removing the requested specialized index.
`POST /index/rebuild` calls the void `rebuildIndex()`/`rebuildIndexOnline()`
methods, then returns `success: true` and statusless statistics. Early return,
no matching index, scan/write failure or failed promotion are not represented
as a typed HTTP failure. The handler supplies no request context or
progress/cancellation callback. The separate private
`HttpServer::handleDropIndex()` and `handleIndexRebuild()` definitions duplicate
parts of these handlers, but the inspected route switch dispatches to
`IndexApiHandler`; no call sites for those private methods were found.

Resolve the payload, typed outcomes and resource-policy gaps in the
[server roadmap](ROADMAP.md) before treating these endpoints as a reliable DDL
contract.

The underlying create operation synchronously scans and backfills existing
entities for regular, composite, sparse and range indexes, then stages entries
and active metadata in a RocksDB `WriteBatch`. This is O(N) work and retained
batch memory; unique builds add an O(N) value set. There is no explicit route
budget or cancellation parameter, and no writer fence spans the build scan
through publication. The batch commit is atomic but not an isolated generation.
See the [index lifecycle boundary](../index/ARCHITECTURE.md#secondary-index-lifecycle-boundary)
and [query availability boundary](../query/ARCHITECTURE.md#secondary-index-availability).

### Cross-transport index DDL ownership

The local MCP index-tool handlers also call `SecondaryIndexManager`, but the
production `HttpServer` composition unregisters `create_index` and `drop_index`
from network MCP before exposure. RPC index handlers do not use that manager:
they persist/delete `_idx_meta:` descriptors, and their list operation reads
those descriptors. This is catalog metadata, not evidence that the underlying
index was installed or removed. The generic `IndexManager` facade is separate
again and is not the provider used by the inspected HTTP/MCP handlers. Keep
transport publication, manager ownership and query-visible index state
distinct; acceptance is tracked in the [server roadmap](ROADMAP.md) and
[index roadmap](../index/ROADMAP.md).

### Critical Integration: Full-text HTTP search

`HttpServer` dispatches `POST /search/fulltext` to
`ContentApiHandler::handleFulltextSearch()` with a server-derived cooperative
deadline, and the handler calls the injected `SecondaryIndexManager` directly.
The result contains primary keys and scores; this route does not use
`src/search/HybridSearch` or hydrate documents. After validating the table name
and before calling `hasFulltextIndex()` or scanning the index, the handler
requires a provider-verified principal with `data:read`, a nonempty tenant
matching the content handler's configured sole tenant, and an exact
`PolicyEngine` grant for `collection:<table>` plus `read`. Disabled or absent
authentication is allowed only by the same explicit trusted single-tenant
switch; it never takes identity from request headers or JSON. A missing policy
provider denies, and denied requests do not inspect index metadata or touch
storage. The host composition must supply the tenant and policy provider;
otherwise the route remains fail closed. The JSON `limit` caps returned rows
only: BM25 currently materializes and scores all candidates before sorting and
slicing. Synchronous RocksDB gets and sorting remain checkpoint-only. Keep
route/resource authorization separate from index availability and request
budget work; see the [server roadmap](ROADMAP.md),
[search budget task](../search/ROADMAP.md#in-progress) and
[index architecture](../index/ARCHITECTURE.md#full-text-lifecycle-and-consumer-boundary).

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

### PITR HTTP recovery boundary

`HttpServer` constructs `PITRManager` from its RocksDB, changefeed and
snapshot-manager dependencies when available, then dispatches restore, preview
and progress through `PITRApiHandler` ([host wiring](http_server.cpp),
[handler](pitr_api_handler.cpp)). The route policy declares all three
operations `admin` ([route policy](../../include/server/route_auth_policy.inc));
this does not establish per-table authorization, and effective enforcement
depends on the active authentication/policy configuration. The host uses direct
handler dispatch, not the separate `registerRoutes()` helper. The handler
currently reads restore options from `body.options` but preview options from the
top-level body, so preview is not a guaranteed representation of the subsequent
operation. Manager replay, preview, backup and recovery limitations are tracked
in the [server](ROADMAP.md) and [storage](../storage/ROADMAP.md) roadmaps. The
inspected PITR gRPC bridge returns no service instance, so this boundary is
HTTP-only in the current host source.

### HTTP diff and merge boundary

When CDC dependencies are available, `HttpServer` constructs the
`DiffEngine`/diff handler and then the `MergeEngine`/merge handler; it creates
`BranchManager` first and injects the merge engine only if that initialization
succeeds ([host wiring](http_server.cpp), [handlers](diff_api_handler.cpp),
[merge](merge_api_handler.cpp), [branch merge](branch_api_handler.cpp)).
Consequently, a reachable branch manager does not prove that the merge engine
is present. Its no-engine path is a separate success-reporting fallback, not an
equivalent consumer of the merge engine.

The route policies grant `data:read` to diff and merge preview, and `data:write`
to merge and branch merge ([route policy](../../include/server/route_auth_policy.inc)).
These are route-level scopes; they do not establish table-level or
resource-level authorization. The current merge engine reads changefeed diffs
and appends individual changefeed events; it does not apply the resulting
changes to primary records or indexes, and a failed append may follow earlier
published events. The branch manager's default fast-forward decision relies on
creation sequences and writes a merge-status marker without advancing the
target branch record. Merge/preview JSON responses can carry `success: false`
with HTTP 200, while the branch-merge route maps failure to 409. Preview uses
default merge options rather than the commit request's strategy options.

`src/server/API.md` does not currently define these versioned diff/merge route
contracts. Detailed source-derived gaps, required behavior and HTTP acceptance
tests are tracked in the [server](ROADMAP.md), [analytics](../analytics/ROADMAP.md)
and [transaction](../transaction/ROADMAP.md) roadmaps; this wiring is not
evidence of a committed data merge or an executed end-to-end test.

### Protocol and session ownership
**Files:** `src/server/websocket_session.cpp`, `src/server/mqtt_session.cpp`, `src/server/postgres_session.cpp`, and `src/server/themis_core_grpc_service.cpp`
**Contract:** These components implement server-owned protocol/session behavior. Their I/O, synchronization, and teardown details are protocol-specific; consult the corresponding implementation and tests before relying on a shared lifecycle or thread-safety guarantee.

**PostgreSQL wire status:** `THEMIS_ENABLE_POSTGRES_WIRE` conditionally compiles
the production `PostgresWireListener`, `PostgresSession` and framing lifecycle.
Runtime exposure remains off by default. `main_server.cpp` creates one
host-owned `query::RelationalSqlExecutor` from its RocksDB and
`SecondaryIndexManager` collaborators plus the existing host
`TransactionManager`, rather than letting a transport create providers. The
listener owns its
acceptor, workers and accepted sessions; explicit stop drains no socket work,
closes every retained session and joins workers in reverse transport shutdown
order. Fragmented/coalesced startup and regular frames share one bounded
incremental receive buffer. Invalid bind/configuration and malformed/oversized
frames fail closed. Enabling the listener requires an explicit insecure-trust
acknowledgement because principal authentication is not yet wired; binary
parameter/result formats are rejected and extended protocol errors are drained
until `Sync` before further command responses.

The separately acknowledged development mode still accepts any non-empty
username and sends `AuthenticationOk` without credential verification. It is
the only active PostgreSQL authentication path and is not broadened here.
Simple Query and extended Parse/Bind/Describe/Execute both route to the canonical SQL
parser and the persistent relational provider. The bounded admitted surface
covers table/index DDL, primary/unique/foreign-key metadata, prepared
INSERT/UPDATE/DELETE with row counts, typed text/numeric/bool/date/timestamp
values, and SELECT predicates, joins, DISTINCT, ordering, aggregates,
LIMIT/OFFSET and schema-complete rows. Bind validates declared typed values
or infers zero/omitted OIDs from provider column/operator context before
conversion, and Describe(S) reports the inferred OIDs. Validation completes
before BindComplete. Extended Execute does not emit RowDescription; portal
metadata is supplied by Describe and simple Query emits its own metadata.
Portals cache only completed provider rows and honor `maxRows`. Explicit
transactions are manager-owned SERIALIZABLE sessions. All DML and SELECT in
the session use that ID, so own staged INSERT/UPDATE/DELETE values are visible
while other sessions remain on the precommit view. A statement error changes
ReadyForQuery to `E` and suppresses later statements until rollback. COMMIT
requires a confirmed manager commit; disconnect, terminate and listener stop
roll back live sessions before teardown. DDL is rejected inside BEGIN and
remains an outside-transaction operation. Only the existing SERIALIZABLE
provider level is admitted; other isolation syntax is explicit fail-closed.
Because the canonical predicate locks are not complete SSI, the compatibility
provider allows one explicit SERIALIZABLE transaction and rejects overlap.
Autocommit INSERT/UPDATE/DELETE from another session are atomically rejected
with retryable serialization failure before an autocommit transaction begins;
reads remain available. Admission and transaction lifecycle are serialized by
the executor mutex.
Per-session transaction state is protected by a recursive mutex through
statement execution and cleanup, so multiple configured listener workers do
not race BEGIN installation, COMMIT/ROLLBACK state transitions or close.
Catalog SQL, COPY and all unsupported forms return explicit errors; there is
no transport-local translator, transaction engine or synthetic `SELECT 0`
fallback. PostgreSQL remains an opt-in compatibility transport beside AQL.

Focused synthetic socket evidence now covers real RocksDB schema/row/index
publication, extended prepared writes, Describe framing, readback across
reconnect and database reopen, RowDescription/DataRows, joins, aggregates,
bounded multi-statement commit/rollback, own-write visibility, secondary-index
state for non-unique/unique/composite indexes, failed-state gating,
cross-session precommit invisibility, conservative SERIALIZABLE overlap
rejection, no-mutation autocommit DML admission failure and retry, and
disconnect/listener-stop rollback. It does not prove real JDBC
interoperability. PostgreSQL principal authentication, binary formats and the
full catalog remain open; do not claim benchmark-complete support until
[SVR-PG-01](ROADMAP.md#in-progress) passes its remaining gates.

## Datenfluss

The production HTTP request path enters `HttpServer` and follows its own
listener, route, auth/admission and handler dispatch. Separately, the
standalone (non-production-wired) gateway implementation enters
`APIGateway::handleRequest()`, applies only its configured middleware and
routing steps, and dispatches to a local handler or configured shard path.
Query parsing/execution belong downstream. Protocol sessions follow their
own implementation-specific paths; see the API contract for the gateway
behavior gaps and removal target.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Client
    participant Gateway as standalone APIGateway (not production ingress)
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

**Kurzinterpretation:** This sequence describes only the standalone gateway
implementation, not production HTTP ingress. Middleware is
configuration-dependent; handler-specific query behavior and response mapping
are owned downstream. Active HTTP ingress is dispatched by `HttpServer`.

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
  - include/plugins/saga_audit_provider.h
  - tests/server/test_saga_audit_http.cpp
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