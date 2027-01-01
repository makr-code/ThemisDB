---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-12-30"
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
Additional canonical references for HTTP listener TLS and certificate identity: `include/server/http_server.h`, `include/auth/mtls_authenticator.h`, `src/main_server.cpp`, `src/auth/mtls_authenticator.cpp`, `config/config.yaml`, `config/core/security.yaml`, `config/editions/military.yaml`, `cmake/features/NetworkFeatures.cmake`, `tests/network/test_http_server_network.cpp`, `tests/server/test_mcp_network.cpp`, `tests/server/test_mcp_server_startup.py`, `tests/auth/test_auth_middleware.cpp`, `tests/auth/CMakeLists.txt`, `tests/security/test_mtls_authenticator.cpp`, `tests/CMakeLists.txt`, `tests/server/CMakeLists.txt`
Additional canonical references for PostgreSQL wire listener and framing: `include/server/postgres_wire_listener.h`, `include/server/postgres_session.h`, `include/server/server_listen_settings.h`, `src/server/postgres_wire_listener.cpp`, `src/server/postgres_session.cpp`, `src/main_server.cpp`, `tests/network/test_postgres_wire_listener.cpp`, `tests/network/CMakeLists.txt`, `config/config.yaml`
Additional canonical references for the bounded RESP3 pilot: `include/api/resp_endpoint.h`, `include/api/resp_endpoint_registry.h`, `include/network/resp_protocol.h`, `include/network/resp_server.h`, `src/api/resp_endpoint_registry.cpp`, `src/network/resp_server.cpp`, `src/server/endpoints/resp_entity_read.cpp`, `src/main_server.cpp`, `tests/network/test_resp3_server.cpp`
Additional canonical references for Batch A schema reads: `include/metadata/schema_read_operation.h`, `include/metadata/schema_read_endpoints.h`, `include/api/http_endpoint_registration.h`, `include/api/mcp_endpoint_registration.h`, `src/metadata/schema_read_operation.cpp`, `src/metadata/endpoints/http_schema_read.cpp`, `src/metadata/endpoints/mcp_schema_read.cpp`
Additional canonical references for Batch B1 MCP reads: `include/metadata/metadata_stats_read_operation.h`, `include/metadata/metadata_stats_read_endpoints.h`, `src/metadata/metadata_stats_read_operation.cpp`, `src/metadata/endpoints/mcp_metadata_stats_read.cpp`, `include/index/index_list_read_operation.h`, `include/index/index_list_read_endpoints.h`, `src/index/index_list_read_operation.cpp`, `src/index/endpoints/mcp_index_list_read.cpp`
Additional canonical references for Batch B2 MCP entity reads: `include/server/mcp_entity_read_endpoint.h`, `include/server/tenant_entity_operation_service.h`, `src/server/endpoints/mcp_entity_read.cpp`, `src/main_server.cpp`, `tests/server/test_mcp_entity_read_endpoint.cpp`, `tests/server/test_mcp_network.cpp`
Additional canonical references for Batch B3 MCP graph-node reads: `include/graph/mcp_graph_node_read_endpoint.h`, `src/graph/endpoints/mcp_graph_node_read.cpp`, `src/server/http_server.cpp`, `tests/server/test_mcp_kg_tools.cpp`, `tests/server/test_mcp_network.cpp`
Additional canonical references for Batch B4 MCP schema validation: `include/metadata/schema_validation_operation.h`, `include/metadata/schema_validation_endpoints.h`, `src/metadata/schema_validation_operation.cpp`, `src/metadata/endpoints/mcp_schema_validation.cpp`, `tests/server/test_mcp_network.cpp`
Additional canonical references for Batch B6 MCP query reads: `include/query/query_read_operation.h`, `include/query/query_read_endpoints.h`, `src/query/query_read_operation.cpp`, `src/query/endpoints/mcp_query_read.cpp`, `tests/query/test_query_read_operation.cpp`, `tests/server/test_mcp_query_read_endpoint.cpp`, `tests/server/test_mcp_network.cpp`
Additional canonical references for provider-backed relational SQL:
`include/query/sql_parser.h`, `src/query/sql_parser.cpp`,
`include/query/relational_sql_executor.h`,
`src/query/relational_sql_executor.cpp`
Additional canonical references for PolicyEngine composition: `include/server/policy_engine.h`, `include/server/opa_adapter.h`, `src/server/policy_engine.cpp`, `src/server/opa_adapter.cpp`, `src/server/policy_api_handler.cpp`, `src/governance/policy_file_watcher.cpp`, `include/server/route_auth_policy.inc`, `tests/server/test_rag_collection_policy.cpp`, `tests/server/CMakeLists.txt`, `tests/CMakeLists.txt`
Additional canonical references for client-address provenance and proxy trust: `src/server/http2_session.cpp`, `src/server/http3_session.cpp`, `config/gateway/nginx-gateway.conf`, `docker/nginx/nginx.conf`, `docs/api/AUTHENTICATION_AND_RATE_LIMITING.md`
Additional canonical references for HTTP rate limiting: `include/server/rate_limiting_middleware.h`, `include/server/rate_limiter.h`, `include/server/rate_limiter_v2.h`, `src/server/rate_limiting_middleware.cpp`, `src/server/rate_limiter_v2.cpp`, `tests/test_rate_limiting_middleware.cpp`, `tests/CMakeLists.txt`, `config/config.yaml`
Additional canonical references for HTTP request-body intake and limits: `include/server/http_server.h`, `include/server/http2_session.h`, `include/server/http3_session.h`, `src/server/http_server.cpp`, `src/server/http2_session.cpp`, `src/server/http3_session.cpp`, `src/main_server.cpp`, `config/config.yaml`, `tests/chaos/test_chaos_network.cpp`, `tests/network/test_http2_protocol.cpp`, `tests/network/test_http3_protocol.cpp`, `cmake/features/NetworkFeatures.cmake`, `cmake/EditionMatrix.cmake`, `vcpkg_installed/x64-windows/include/boost/beast/http/basic_parser.hpp`
Additional canonical references for standalone-gateway removal trace: `src/server/http_server.cpp`, `include/server/http_server.h`, `cmake/CMakeLists.txt`, `cmake/ModularBuild.cmake`, `examples/api_gateway_example.cpp`, `tests/server/test_api_gateway.cpp`, `tests/server/test_api_integration.cpp`, `tests/test_distributed_gateway.cpp`
Additional canonical references for outgoing HTTP responses and SSE buffering: `include/server/http2_session.h`, `include/server/http3_session.h`, `src/server/http_server.cpp`, `src/server/http2_session.cpp`, `src/server/http3_session.cpp`, `src/server/chunked_response_writer.cpp`, `src/server/llm_api_handler.cpp`, `src/server/query_api_handler.cpp`, `src/server/continuous_query_api_handler.cpp`, `src/server/changefeed_api_handler.cpp`, `tests/CMakeLists.txt`, `tests/legacy/chunked/test_chunked_response_writer.cpp`
Additional canonical references for HTTP and wire-protocol WebSocket boundaries: `include/server/route_auth_policy.h`, `include/server/http_server.h`, `include/server/websocket_session.h`, `src/server/http_server.cpp`, `src/api/ws_handler.cpp`, `src/server/websocket_session.cpp`, `src/network/wire_protocol_server_ws.cpp`, `include/network/wire_protocol_websocket.h`, `cmake/CMakeLists.txt`, `cmake/EditionMatrix.cmake`, `src/network/ROADMAP.md`, `tests/CMakeLists.txt`, `tests/network/test_ws_handler.cpp`, `tests/network/test_wire_protocol_websocket.cpp`
Additional canonical references for HTTP index DDL: `include/server/route_auth_policy.inc`, `include/server/index_api_handler.h`, `src/server/index_api_handler.cpp`, `src/server/http_server.cpp`, `src/server/request_validation_middleware.cpp`, `src/utils/input_validator.cpp`, `include/index/secondary_index.h`, `src/index/secondary_index.cpp`, `tests/network/test_http_range_index.cpp`
Additional canonical references for index query consumers: `src/server/query_api_handler.cpp`, `src/server/mcp_server.cpp`, `src/server/rpc/rpc_service_impl.cpp`, `src/query/query_engine.cpp`, `include/storage/rocksdb_wrapper.h`, `src/storage/rocksdb_wrapper.cpp`
Additional canonical references for SAGA audit batch routes:
`include/plugins/saga_audit_provider.h`, `include/server/http_server.h`,
`src/server/http_server.cpp`, `tests/server/test_saga_audit_http.cpp`, and
`tests/server/CMakeLists.txt`
Related issues: #7093, #7167
Related milestone: DOC-WEEKLY-2026-W49
Additional canonical references for transaction rollback outcomes: `include/server/transaction_api_handler.h`, `src/server/transaction_api_handler.cpp`, `include/transaction/transaction_manager.h`, `include/transaction/crash_recovery_manager.h`, `src/transaction/transaction_manager.cpp`, `src/transaction/crash_recovery_manager.cpp`, `tests/transaction/test_transaction_finalization.cpp`, `tests/server/test_api_integration.cpp`
Additional canonical references for internal tenant entity reads: `include/server/tenant_entity_operation_service.h`, `src/server/tenant_entity_operation_service.cpp`, `include/transaction/transaction_manager.h`, `src/transaction/transaction_manager.cpp`, `tests/server/test_excerpt_entity_repository.cpp`
Additional canonical references for the entity WAL profile: `include/storage/rocksdb_wrapper.h`, `include/sharding/mtls_client.h`, `include/sharding/wal_shipper.h`, `include/server/wal_grpc_service.h`, `src/storage/rocksdb_wrapper.cpp`, `src/main_server.cpp`, `src/server/entity_api_handler.cpp`, `src/server/wal_api_handler.cpp`, `src/server/wal_grpc_service.cpp`, `src/sharding/entity_wal_outbox.cpp`, `src/sharding/mtls_client.cpp`, `src/sharding/wal_applier.cpp`, `src/sharding/wal_manager.cpp`, `src/sharding/wal_shipper.cpp`, `tests/transaction/test_transaction_finalization.cpp`, `tests/wal/test_entity_wal_outbox.cpp`, `tests/wal/test_wal_http_transport.cpp`, `tests/wal/test_wal_manager.cpp`, `tests/wal/test_wal_replica_apply.cpp`

# Server API contract

## RESP3 pilot contract

`THEMIS_ENABLE_RESP3` compiles a separate TCP listener but does not expose it.
Runtime activation requires `protocols.resp3.enabled: true`; omitted or false
configuration is reported explicitly as disabled in host readiness. Enabling a
runtime listener in a binary without the capability is a startup error.

This is a narrow ThemisDB protocol pilot, not a Redis database-compatible mode.
The explicit immutable command registry contains exactly `HELLO`, `AUTH`,
`PING`, `GET`, and `QUIT`. Duplicate or missing registrations prevent listener
startup. The listener does not create domain providers and has no HTTP or other
transport fallback.

`HELLO` accepts only protocol version `3`. `AUTH [username] bearer-credential`
uses the host `AuthMiddleware` `data:read` decision; if supplied, the username
must be the literal `default` and never selects principal or tenant. The
resulting opaque
`credential_revision_handle` remains in session context and is revalidated by
the entity operation. `GET <collection> <primary-key>` invokes exactly the
host-owned `TenantEntityOperationService::read()` path with middleware-derived
principal, tenant and revision. Clients cannot supply those identity fields.
Present JSON is returned as a RESP bulk string, confirmed absence as RESP null,
and denial, invalid input, limit or provider failure as an error without a
result payload.

Framing is binary-safe and handles fragmented, coalesced and pipelined array
commands. Frame, argument, pipeline, result and response-queue limits plus idle,
read and operation deadlines are configured under `protocols.resp3`. Pipeline
handlers are ordered per session so AUTH becomes visible before a later GET.
Runtime enablement currently accepts only the loopback addresses `127.0.0.1`
and `::1`; remote plaintext activation is rejected until a TLS contract exists.
An operation timeout prevents stale publication but does not cancel a
non-preemptible synchronous provider call; shutdown joins active workers before
releasing host provider ownership. Focused source tests cover parser, registry,
authorization and real listener/service paths. The registered network CTest
`test_resp3_server_network_FocusedTests` passed 1/1 on 2026-12-24, and the
RESP3-enabled `themis_server` target linked in the same profile. This is
focused execution evidence, not production deployment or Redis-compatibility
evidence.

## PostgreSQL wire listener contract

`THEMIS_ENABLE_POSTGRES_WIRE` makes the implementation available but does not
expose a port. Runtime startup requires
`protocols.postgres_wire.enabled: true` (or
`THEMIS_POSTGRES_WIRE_ENABLED=true`). `host` and `port` resolve from
`THEMIS_POSTGRES_WIRE_HOST` / `THEMIS_POSTGRES_WIRE_PORT` before the matching
config fields; the secure fallback is `127.0.0.1:5432` and the default runtime
state is disabled. Because authentication is still development trust mode,
runtime activation additionally requires
`allow_insecure_trust: true` (or
`THEMIS_POSTGRES_WIRE_ALLOW_INSECURE_TRUST=true`). Invalid booleans/ports,
missing explicit trust acknowledgement, invalid addresses, bind failures and
runtime requests for a binary without the compile-time capability are startup
errors. The server never substitutes the old protocol-only session path.

`PostgresWireListener` is the process-owned acceptor. It receives one
host-owned `query::RelationalSqlExecutor`, which retains the same RocksDB,
secondary-index and `TransactionManager` providers composed by `main_server`;
it owns accepted sessions and worker threads and removes sessions when their
sockets close.
Shutdown is ordered after HTTP intake and before gRPC/provider teardown: intake
is canceled, active sessions are closed, and workers are joined.

Frontend framing is incremental. Startup and regular frames may be fragmented
or coalesced. Startup packets are capped at 64 KiB and regular frontend
lengths at 16 MiB; malformed lengths, unterminated strings, invalid extended
fields, unsupported message types and trailing bytes receive a PostgreSQL error
frame and close the connection rather than producing command success. SSL
negotiation requests receive `N` and continue on plaintext. Extended-protocol
errors suppress subsequent command responses until `Sync`. Parameter and result
format code `0` remains text. Format `1` is admitted for bool, int2/int4/int8,
float4/float8, numeric, text/varchar, date and timestamp. Invalid byte lengths,
numeric/date/time encodings and unsupported codes/OIDs receive an explicit
PostgreSQL error; NULL remains length `-1`. GSSENCRequest is also answered `N`.

Simple Query and extended Parse/Bind/Describe/Execute use the same provider. The
canonical `SQLParser` AST admits bounded `CREATE TABLE`/`CREATE INDEX`,
prepared INSERT/UPDATE/DELETE, and SELECT with equality/range predicates, inner
joins, DISTINCT, ordering, COUNT/numeric aggregates, LIMIT and OFFSET. Schemas preserve
column types, nullability and primary/unique/foreign-key/index metadata under
RocksDB keys owned by the relational provider; rows and index changes are
published atomically through `SecondaryIndexManager` transactions. Text
parameters are accepted for PostgreSQL text/varchar, int2/int4/int8,
numeric/float4/float8, boolean, DATE and TIMESTAMP OIDs. The wire listener
decodes binary parameters to those same provider values and encodes admitted
binary result columns according to Bind's result formats. Malformed values and
unsupported OIDs/codes fail closed. Zero or omitted OIDs are inferred from
column/operator context before raw text conversion, and Describe(S) returns
those inferred OIDs. Bind conversion, result-format validation and provider-level semantic
validation complete before BindComplete; failed extended messages are
ignored until Sync. Persisted `NUMERIC(p,s)` values are rounded to their
declared scale before each atomic write. Simple SELECT emits a schema-derived text RowDescription. In the extended
protocol, Describe(S/P) emits ParameterDescription and/or RowDescription or
NoData; Portal Execute emits a RowDescription only when that portal has not
already been described, followed by DataRows and one exact command row count.
PortalSuspended honors Execute `maxRows`. Provider, scan and result limits are bounded at
100,000 rows and 64 MiB per statement.

Explicit `BEGIN` / `START TRANSACTION` binds a manager-owned `SERIALIZABLE`
transaction to the PostgreSQL session. Simple and extended DML/SELECT execute
against that ID: own writes are visible, other sessions retain precommit
isolation, and table-prefix predicate reads use the canonical serializable
provider. The canonical predicate mechanism is not complete SSI. To keep the
compatibility path bounded, the provider rejects a second explicit
SERIALIZABLE transaction until the first finalizes and rejects another
session's no-transaction INSERT/UPDATE/DELETE with retryable SQLSTATE `40001`
before mutation. Reads may continue, and the write may retry after the first
transaction finalizes; this is not an SSI claim.
Session transaction ID and failed-state transitions are mutex-protected so
BEGIN, COMMIT, ROLLBACK and stop/close cleanup cannot race, including with
more than one listener worker. `COMMIT` returns success only for a confirmed manager commit.
`ROLLBACK`/`ABORT` discard staged writes. Any statement error enters PostgreSQL
failed-transaction state; later statements are ignored until rollback. Session
disconnect and listener shutdown attempt rollback before socket teardown.

Only SERIALIZABLE syntax is admitted for explicit sessions. Other isolation
syntax and DDL inside BEGIN fail closed. DDL remains an outside-transaction,
ordered-publication operation; transactional DDL is not simulated. Catalog
SQL, COPY and unadmitted SQL fail with an explicit error rather than a
synthetic result. Authentication still preserves the explicitly acknowledged
development trust behavior.
The focused Java/PostgreSQL-JDBC smoke establishes the bounded connection,
prepared DDL/DML/SELECT and admitted type surface; synthetic tests alone do
not. The bounded
transaction behavior is provider/socket evidence for the compatibility
adapter, not a replacement for AQL and not complete PostgreSQL compatibility.
It does not set BenchBase's `transaction_semantics` capability true.

## Public surfaces

### Host readiness

`GET /health/ready` returns HTTP 200 only when the runtime checks and the
process-host startup aggregate are ready. The response's `checks.host` object
contains `status`, `ready`, and a `components` inventory. Each component reports
`enabled` and one of `disabled`, `pending`, `ready`, or `failed`; failed
outcomes include `detail`. An unavailable aggregate, an enabled pending/failed
component, or storage/runtime recovery blocker returns HTTP 503. Endpoint
registration and HTTP listener availability alone do not produce a ready
response.

### Internal tenant entity read

`TenantEntityOperationService::read` requires a trusted principal, tenant and
credential revision, an exact local collection read grant and a live
`data:read` credential. Policy, credential and tenant-directory fences are
acquired before the tenant transaction and retained through checked reading
and confirmed rollback. Missing rows are distinct from invalid input,
authorization, storage, corrupt-data and oversized-result failures. The oversized stored value is rejected before copying it into a returned byte
allocation, although RocksDB may inspect the backing value to determine its
size. JSON conversion may allocate up to the admitted limit. There is no
timeout or cancellation and no fence covering subsequent response publication.
The operation itself is transport-neutral; MCP, RESP and skill adapters provide
their own explicit identity and response contracts.

`registerTenantEntityReadSkillTool` is a separate internal adapter over that
service. It fixes principal, tenant, credential revision and result limit at
registration, accepts only collection/key tool arguments, requires delegated
`tool.invoke` and exact canonical `entity.read` grants, and charges shared
candidate/content budgets. The current host policy for tool and collection is
checked before and after the provider read, and it discards results that become
stale with respect to the delegation expiry. The synchronous storage operation
itself cannot be interrupted. `createTenantEntitySelectedSkillExecution`
composes this adapter with the pinned-skill one-shot executor and explicitly
admitted mode tools.
`registerTenantEntityDescriptionSkillTool` is a shape-only companion:
it applies the same exact tenant/collection policy and credential snapshot, but
returns sorted field names and JSON type names only. It never returns scalar,
array, object, ciphertext, or metadata values.

When `llm.agent_skills.http_execution_enabled` is true, server startup accepts
`POST /api/v1/llm/skills/execute` only with a ready catalog and validated mode
spec. It performs an explicit, no-admin-bypass bearer check for
`llm.skills.execute`, `data:read`, and `llm.skills.audit.write`, requires an
exact `skills.execute` route policy, an exact tenant/collection `read` grant,
and an exact `write` grant for `__agent_skill_runs`. Unsupported
credential revisions, including providers that cannot be fenced, fail closed.
The bounded JSON body supplies `skill`, `collection`, and `prompt`; the model
cannot select another tenant or collection outside the exact grants. The route
uses a one-shot delegated execution, a lifetime-pinned plugin handle, and a
configured per-result ceiling. It exposes only entity-read and shape-description
providers; schema, graph, search, time-series, mutations and administration remain
unadmitted. The original exact policy, credential and tenant-directory snapshot
is reacquired as a move-only publication lease before the response is built;
revocation between provider completion and response construction fails closed.
Before acquiring that lease, the route encrypts the full pinned `SKILL.md` and
final response and atomically commits a closed-schema tenant record containing
revision and content hashes, identity, mode/model, tool, token and latency
metadata. `http_governance_key_id` must name an available key at startup;
missing or invalid key material and any failed governance commit return 503
without publishing an answer. Database commit precedes HTTP publication, while
network delivery remains outside the transaction and is not exactly-once.
Governance writes are append-only by execution ID: OCC at version zero rejects
duplicates rather than overwriting an existing record, and committed records
remain discoverable after storage restart. Record v1 requires canonical UUIDv4
identity, bounded printable metadata, non-negative counters, matching
tenant/key/mode bindings, and AES-GCM-shaped ciphertext, IV and tag fields.
Responses carry `Cache-Control: no-store` and `Pragma: no-cache`. Audit events
record only principal, tenant, skill, collection, outcome and byte count, never
prompt text, credentials, entity keys or content. Synchronous provider work is
not interruptible, and external policy evaluators are not publication fences.
Malformed bodies and untrusted extra fields return 400, unauthenticated or
revoked ingress returns 401, missing scopes or exact policy grants return 403,
unknown skills return 404, stale revisions return 409, configured rate limits
return 429, missing execution/model dependencies return 503, and admitted
inference/tool failures return a content-redacted 502.
### Optional Agent Skills HTTP host

The LLM-enabled `main_server` can bootstrap an opt-in filesystem catalog before
the HTTP listener becomes ready. `llm.agent_skills.enabled` defaults to
`false`; an enabled catalog requires an explicit trusted `root` and completes
its initial refresh synchronously. With
`startup_failure_policy: required`, an invalid root or failed refresh blocks
startup. Packaged roots are selected only when
`use_platform_packaged_root: true`; no automatic search or legacy fallback is
performed.

`GET /api/v1/agent/skills` returns only `name`, `description`, and
`revision_sha256` for each discovered skill. `POST /api/v1/agent/skills`
accepts exactly:

```json
{
  "name": "aql-read-query",
  "revision_sha256": "<64 lowercase hexadecimal characters>",
  "prompt": "..."
}
```

The POST body is capped at 64 KiB, the prompt at 32 KiB, and output tokens at
512. A name/revision mismatch is rejected with `409 Conflict` before inference.
Successful responses contain the selected skill name/revision and generated
text. Both routes require the `llm` scope, a non-empty authenticated principal
and tenant. Non-admin principals also require an exact policy grant:
`llm.agent.skills.list` on `/agent_skills`, or `llm.agent.skills.use` on
`/agent_skills/<name>`; the `admin` identity retains the existing `HttpServer`
policy bypass but still requires `llm` scope and tenant identity. If supplied,
`X-Tenant-ID` must match the authenticated tenant and cannot select it. Missing
catalog readiness returns `503`; inference failures do not return success-shaped
answers.

The POST path runs a one-shot Agentic-mode orchestration request with exactly
three read-only tools bound to the host-selected skill: `list_skills` returns
only that skill's metadata, `load_skill` accepts no identity arguments, and
`read_skill_resource` accepts only a package-relative path. The manifest and
resource are revalidated before content is returned. Skill text remains
untrusted; this host exposes no database, retrieval, MCP, or effect operation.
This is not a multi-step agent loop. Separately authorized delegated actions
remain open host work, and enabling a package never grants an operation.

### DevDB MCP compatibility discovery

`GET /api/capabilities` remains unversioned and unauthenticated because the
VS Code read-only adapter must inspect the backend before MCP activation. Its
`devdb_mcp` object is a versioned compatibility manifest, currently containing
contract version `1`, read-tool version `1`, provider
`themisdb-devdb-readonly`, database schema version `1`, and the explicit
embedding generation marker
`not-used-for-read-only-snapshot-tools`. The final marker means the current
read-only snapshot tools do not claim vector recall or an embedding pipeline;
it is not permission to enable graph, vector, mutation, or semantic-search
access. Clients must require the complete compatible manifest before
publishing MCP tools and must repeat the check at adapter initialization.

### Built-in gRPC query/search resource authorization

The host passes the server-owned `PolicyEngine` and configured
`entity_tenant_id` into `ThemisDBGrpcService`; the policy pointer is borrowed
and remains owned by `HttpServer`. All six gRPC query/search RPCs first verify
one bearer credential and `data:read`, then enforce an exact `read` grant for
the verified principal, configured tenant, and collection. The credential
tenant must exactly match the configured tenant. Caller metadata never selects
the tenant. Missing policy/tenant, tenant mismatch, invalid collection, and
missing exact grants fail before query or search provider work.

`ExecuteAQL` and `StreamAQL` currently admit only the simple read form
`FOR <var> IN <collection> RETURN <var>`. Nested/subquery, graph, CTE,
mutation, dynamic collection, and other forms fail before execution. This is a
deliberately restricted gRPC surface, not complete QueryEngine authorization.
`FullTextSearch` and sparse-only `HybridSearch` apply the exact grant to their
requested collection. `VectorSearch`, `FilteredVectorSearch`, and dense
`HybridSearch` fail with `UNIMPLEMENTED` after authorization but before the
global vector index because the `IVectorIndex` provider injected by
`main_server` remains unscoped. The separate manager-bound
`VectorIndexManager::initScoped()` core now supplies namespace-local keys and
candidate generation, but the host does not resolve or route RPC requests to
it. When `vector_index.scoped_collections` is non-empty, startup requires every
entry to carry the complete model/chunk/schema/ANN generation contract and
initializes it through the contract-bearing overload. Missing fields,
dimension mismatch, unsupported schema, or an ANN backend that differs from
the current build fail before RocksDB is opened. The managers remain host-owned
but are not exposed as gRPC providers; raw-writer, migration, generation and
backup/restore gates remain open. Unconfigured or explicitly empty scoped
collections leave the existing global `vector_index` behavior unchanged.
A policy check or post-filter is not a substitute for collection-bounded
candidate generation. TLS/mTLS and certificate-to-principal mapping are
separate and do not grant application scopes or collection access.

Host startup treats the combined gRPC listener as required whenever either the
WAL or ThemisDB generated service is present. Invalid gRPC listen settings,
requested TLS/mTLS credential failures, bind failure, and gRPC
`BuildAndStart()` failure terminate startup before the process-ready marker.
If neither generated service is present, gRPC startup is an intentional
successful skip. `--allow-degraded-build` does not bypass listener or
credential failures. `THEMIS_WAL_GRPC_ALLOW_INSECURE=true` is a development
plaintext opt-in only when TLS is disabled; it is never a fallback for a
failed TLS/mTLS request. Malformed gRPC boolean settings fail closed rather
than defaulting into plaintext or changing client-certificate policy.
The WAL gRPC service itself is registered only when production composition
has both a non-empty receiver identity and a non-empty configured
authorization value. `ApplyWalBatch` requires exact authorization metadata and
an exact request `replica_id`; mismatches fail before apply. There is no
service-pointer or unauthenticated fallback.

### Standalone `APIGateway` / `DistributedGateway`: removal target

The standalone gateway is not the production HTTP ingress. The bounded source
trace found no construction of `APIGateway` or `DistributedGateway` under
`src/`; the active ingress is `HttpServer`, which owns its own route dispatch,
authentication and admission path (`http_server.cpp:5922-5928,6033,2199-2300`).
Concrete `APIGateway` construction is in the example and tests
(`examples/api_gateway_example.cpp:65,299`); `DistributedGateway` delegates to
the gateway supplied by its caller (`distributed_gateway.cpp:215-224,334-359`).
The gateway sources are compiled when the HTTP server is enabled
(`cmake/CMakeLists.txt:2425`, `cmake/ModularBuild.cmake:1987-1988`); that build
gate does not establish host wiring. The architecture warning that route
registration alone does not establish production dispatch remains applicable.

The standalone implementation is not a supported compatibility path to
preserve. Before deleting the public `include/server/api_gateway.h` surface,
perform one bounded API-impact check for external embedder contracts and
consumers. If no such contract or consumer is found, remove the implementation
and consolidate only where required into the existing `HttpServer` path; do
not add a second compatibility implementation. This accepted removal, including
example/test/documentation cleanup, is owned by
[`SVR-APIGATEWAY-REMOVE-01`](ROADMAP.md#in-progress).

Current source behavior is not a contract for production controls:

- Authentication runs only when middleware is injected and validates a token;
  the gateway does not enforce route-scope authorization. The subsequent
  optional admission, substring route matching, local/shard/scatter/federation
  branches are standalone implementation paths
  (`api_gateway.cpp:140-239,502-537`). The shard path does not use
  `executeRemote`, and no caller of that circuit-breaker path was found
  (`api_gateway.cpp:193-211,675-707`).
- `trusted_proxies` is not applied. When proxy extraction is enabled, the
  gateway selects `X-Real-IP`/`X-Forwarded-For` without validating the peer
  (`api_gateway.cpp:1091-1126`). With the default disabled and no socket peer,
  requests share the `anonymous` limiter key; endpoint-specific rate fields
  are unused and `rate_limit_per_minute` is process-global
  (`api_gateway.cpp:1075-1128,1412-1433`).
- `max_body_size` is not enforced, and the gateway's response cache is
  separate from the active `HttpCache` middleware
  (`api_gateway.cpp:541-557,933-954`; `http_server.cpp:5922-5928,6041-6048`).
- Configuration loading does not read the documented YAML path; a load failure
  silently installs permissive defaults. Although authentication defaults to
  enabled, an empty middleware allows requests to proceed, and the limiter
  defaults to disabled (`api_gateway.cpp:1188-1242,1309-1332`).

The gateway's backing is a single-process global string registry, not a
distributed service. Do not document gateway tiers, distributed-service
behavior, policy authorization, tenant isolation/quotas, enforceable body-size
or cache contracts, JWT role/permission enforcement, API-key tiers or granular
controls, per-endpoint or per-client fail-closed limiting, cache
TTL/LRU/invalidation, or gateway-independent cross-node scaling as
implemented. Any surviving capability claim must be re-established against
the active `HttpServer` contract and its owning source.

### Tenant quota admission

For generic HTTP ingress, registered route-scope authorization completes
before rate-limit or tenant quota state is touched. When authentication is
enabled, the quota tenant comes from the verified `AuthResult` returned by the
same route authorization decision. `X-Tenant-ID` is only an optional exact
consistency assertion: malformed, empty, duplicate, or foreign values are
denied and never select a tenant. A headerless request may use the tenant bound
to the verified principal.

An invalid/expired identity or route-scope denial therefore takes precedence
over 429 rate limiting and 503 tenant connection/query quota responses. Tenant
request, connection, and query admission is skipped for those denials.
Authentication-disabled operation is an explicit trusted-mode exception:
loopback/development construction that allows unauthenticated requests retains
the existing tenant header/domain/path/default routing for quotas. This is not
a fallback for authenticated ingress.

### HTTP request-body buffering and size checks

The HTTP/1 Beast session reads into a complete `request<string_body>` before
`routeRequest()` checks the configured header and body caps. The application
defaults are 10 MiB per request (`HttpServer::Config::max_request_size_mb`) and
8192 header bytes; `THEMIS_MAX_BODY_BYTES` overrides the body cap, and zero
disables only the application body check. The HTTP/1 Beast parser has its own
lower default body limit (about 1 MiB) and an 8192-byte header limit, and this
read path does not set parser limits explicitly. Consequently, an HTTP/1 body
that exceeds the parser default may fail before the application can return its
JSON 413; parser read failures are logged and the connection is closed without
a mapped HTTP status. Chunked HTTP/1 bodies are de-chunked into the complete
request body before the application check.

HTTP/2 appends DATA to a per-stream string and HTTP/3 does the same for received
stream data. Each dispatch then copies the complete body into a Beast request.
The application size check is therefore post-buffering, with no intake-time
per-request or aggregate body budget established by this trace. HTTP/2's
16-KiB socket read buffer and 100-stream setting are not aggregate body-memory
limits; QUIC transport flow credit is likewise not application admission.
HTTP/2 CDC has a direct dispatch path, so generic route checks should not be
assumed for that path.
nghttp2 automatic window updates are disabled and no corresponding consume or
window-update call was found; whether this stalls request streams is unverified.

For generic requests, header/body checks follow complete request intake and
precede path/version handling and subsequent admission/authorization/dispatch.
The HTTP/1 request timer defaults to 30 seconds and its timeout path sends 408
and closes the connection; the inspected HTTP/2 read timeout closes the
connection, while HTTP/3 expiry behavior remains library-dependent and
unverified. No Content-Encoding decompression path was found; this is a source
trace, not proof about external intermediaries.

Existing evidence is not end-to-end transport validation: the chaos body/header
cases are arithmetic/default checks, and HTTP/2/3 protocol tests exercise
constants or stubs. No live parser, slow-client, oversized transport, or
concurrent-stream memory test was run. See
[`SVR-HTTP-BODY-LIMITS-01`](ROADMAP.md#in-progress) for the acceptance work.
Source trace: `http_server.cpp:2564-2602,5745-5849,15643-15681,16121-16159`,
`http2_session.cpp:189-219,318-340,447-484,589-657`,
`http3_session.cpp:804-884,1323-1339,1431-1443`, and
`basic_parser.hpp:73-82,115-121`. Test evidence: `test_chaos_network.cpp:82-162`,
`test_http2_protocol.cpp:46-146`, and `test_http3_protocol.cpp:350-389`.
HTTP/2/3 options default OFF; HTTP/3 is forbidden in Minimal and Military
editions, so protocol tests require an enabled, permitted build.

### HTTP response delivery and stream-shaped endpoints

The HTTP/1 plain and TLS route paths return complete
`http::response<string_body>` values. The session performs one Beast
`async_write`; it starts reading the next request only after that write
completes successfully. A connection timeout closes the connection; it is not
a response-size or generation-time bound. The route's disconnect observation
is a checkpoint, not a producer-cancellation contract. Therefore a
stream-shaped response does not imply incremental production, socket
backpressure to the producer, or cancellation of generation on disconnect
(`http_server.cpp:15921-15989,16402-16458,15936-15978,16405-16412`).

`ChunkedResponseWriter` frames fragments and assembles them into one encoded
string before returning a `string_body`; the collection-query `stream` option
also materializes query/results before encoding
(`chunked_response_writer.cpp:40-66,79-101,109-180`). HTTP/2 receives the
complete route response; chunked bodies are decoded into another complete
string, copied into a per-stream `ResponseBuffer`, and only then sliced by the
nghttp2 data callback (`http2_session.cpp:677-759,497-535`). The callback's
slicing is transport framing, not producer streaming. The observed
`write_buffer_`/write scheduling path warrants protocol-ordering tests; this
trace did not reproduce lost or overlapping output and does not establish a
bug (`http2_session.cpp:239-287`).

HTTP/3 likewise receives a complete `string_body`. Its response submission
forwards response headers, including `Transfer-Encoding`, unlike the HTTP/2
hop-by-hop-header filtering. The DATA reader expects a `std::string*` through
`stream_user_data`, while the visible submission call does not establish that
payload's owner or lifetime. This is a blocking ownership uncertainty, not a
reproduced null/dangling-pointer failure; review the full owner chain and run
protocol tests. Framing correctness when used with `ChunkedResponseWriter`,
and UDP send/congestion behavior, were not verified or measured
(`http3_session.cpp:881-966,931-956,1320-1450`,
`http3_session.h:260-280`).

LLM token/SSE routes collect output before returning a complete response; the
LLM streaming handlers enforce a 1 MiB response-buffer limit. Query and
continuous-query SSE also build complete response bodies before return.
Collection-query and changefeed buffering/queue details are described below;
in particular, changefeed queue delivery/tracking does not provide network
acknowledgement or establish at-least-once delivery.
No token-level transport backpressure, first-byte, disconnect-cancellation,
or ordering telemetry was established by this trace
(`llm_api_handler.cpp:963-1022,1051-1134,2530-2610`,
`query_api_handler.cpp:4580-4645`,
`continuous_query_api_handler.cpp:320-374`,
`changefeed_api_handler.cpp:136-205,763-885`).

The registered SSE/LLM and HTTP/3 readiness tests, and chunk-encoding unit
tests, do not establish first-byte delivery, slow-reader behavior, producer
cancellation, body bounds, HTTP/2/3 response ownership or wire framing.
Registration is not execution evidence; no tests were run for this trace.
Required cross-protocol acceptance is tracked in the existing P1
[incremental collection-response task](ROADMAP.md#in-progress).

### HTTP WebSocket ingress, authorization, and delivery boundaries

The HTTP/1 plain and TLS sessions intercept WebSocket upgrades before the
ordinary route pipeline. They invoke `requireRegisteredAccess(request, true)`
for exact registered paths, but do not run the normal HTTP rate-limit or
request-body checks. The current handshake policy table is `/v1/ws` and
`/v2/ws` (`data:read`), `/v2/changes` and `/v2/cdc/stream` (`cdc:subscribe`), and
`/mcp/ws` (`admin`). Generic upgrades additionally validate a bearer token when
auth is enabled. These are source-level path boundaries, not claims about
deployed exposure (`http_server.cpp:15704-15855,16176-16326`;
`route_auth_policy.h:24-34,71-79`).

The dedicated CDC paths now use the exact registered scope `cdc:subscribe`.
`WsChangeHandler::validate` requires an enabled provider, a verified nonempty
principal and tenant, and an exact tenant/collection `read` grant. The
`/v2/changes` upgrade requires `collection=<name>`; caller-selected
`key_prefix` values are rejected. Generic `/v1/ws` and `/v2/ws` upgrades retain
their `data:read` boundary, but any CDC subscription frame must independently
pass the current `cdc:subscribe` and exact collection checks. The session keeps
the verified upgrade principal/tenant and authorization header, and
re-authorizes each subscribe/ACK/unsubscribe frame and each queued CDC poll
result. Revocation, credential replacement, tenant/principal drift, or policy
removal closes the session before further event publication. `/v2/cdc/stream`
does not accept a global prefix or fall back from an unavailable consumer group
or partition decision (`ws_handler.cpp`, `websocket_session.cpp`,
`cdc_ws_handler.cpp`).

Generic WebSocket query dispatch constructs a synthetic request and calls
`QueryApiHandler` directly rather than re-entering the HTTP route pipeline.
The validated upgrade token is not automatically forwarded to that handler;
the dispatcher only copies an authorization value supplied with the message.
By contrast, `/mcp/ws` validates Origin separately and reauthorizes each
message against the original request identity. These are distinct dispatch
contracts (`websocket_session.cpp:355-436`; `http_server.cpp:15722-15750,
16194-16222`; `websocket_session.cpp:252-281`).

`websocket_max_message_size` is applied to `/mcp/ws` only. Generic HTTP
WebSocket sessions do not set an explicit assembled-message limit and rely on
Beast defaults; no message-count or message-rate limit was found. The HTTP
`max_connections` counter is released when the original HTTP session is
destroyed after socket transfer, so it does not provide an independent cap for
upgraded WebSocket sessions; no separate HTTP WebSocket admission cap was
found (`websocket_session.cpp:78-91`; `http_server.h:326-333`;
`http_server.cpp:3346-3372,15555-15567,15994-16005`).

The HTTP session's outbound queue is bounded by 1000 entries, not bytes, and
closes on overflow; a slow reader can retain queued entries until writes
progress or fail. The separate wire-protocol WebSocket queue has no observed
bound. For the HTTP CDC poll path, progress is advanced after enqueueing to the
session send path, not after a network acknowledgement or confirmed peer
delivery. These observations establish neither reliable nor at-least-once
delivery. On disconnect or I/O error a session becomes inactive but remains
owned by the manager map until `closeAll()`; no production caller of
`removeSession()` was found. Shutdown dispatches a Beast close on the session
executor, but close latency is unmeasured
(`websocket_session.cpp:507-686,714-755,874-967,984-1080`;
`websocket_session.h:66-70,153-166`; `wire_protocol_server_ws.cpp:633-707`).

The wire-protocol WebSocket listener is a separate network ingress. Its
dispatch does not use HTTP route scopes or the HTTP upgrade authorization
contract; it requires an explicit network-side identity and authorization
contract tracked by the [network P0 task](../network/ROADMAP.md#in-progress).
Do not treat it as equivalent to `/v1/ws`, `/v2/ws`, or `/mcp/ws`
(`wire_protocol_server_ws.cpp:286-408,489-625`).

The focused WebSocket tests are registered when `THEMIS_ENABLE_WEBSOCKET` is
enabled, but their fixtures do not establish live upgrade authorization,
slow-reader behavior, generic message-size enforcement, or upgraded-session
admission bounds. No runtime tests were run for this trace. The feature option
defaults OFF and WebSocket is disabled in Minimal, while its source files are
integrated behind the option. A stale placeholder comment remains in
`cmake/CMakeLists.txt:5232-5237`; this documentation change does not edit CMake
or assign that unrelated cleanup to an authorization task
(`tests/CMakeLists.txt:16073-16139`;
`tests/network/test_ws_handler.cpp:12-255`;
`tests/network/test_wire_protocol_websocket.cpp:38-111,154-226`;
`cmake/CMakeLists.txt:811-814,930-934,2475-2478,5232-5237`).

### HTTP request rate-limit contract

The HTTP host constructs both `RateLimiter` and `RateLimitingMiddleware`, but
`checkRateLimit()` selects the middleware first whenever it exists; the legacy
limiter is only a fallback and is effectively unreachable in normal
construction. The active key is the extracted JWT user ID when available,
otherwise the extracted client IP. These are alternative keys, not a combined
user-and-IP quota. The middleware whitelist compares the final key by exact
string equality; an IP whitelist therefore does not exempt an authenticated
request keyed by user ID. Client-IP provenance inherits the proxy caveat below.

The active middleware defaults to capacity 100 and a configured refill rate of
100/60 tokens per second. Its limiter converts refill rates to whole tokens per
second with truncation and a minimum of one: the effective default is 1 token
per second (about 60/minute), not 100/minute. The `/v2/documents` and
`/api/bulk` overrides also become 1 token/second (capacity 50); `/index`
becomes 166 tokens/second (capacity 10,000, about 9,960/minute). These are
source-derived bucket settings, not measured throughput. A server-level mutex
serializes the middleware check path; no performance benchmark was run.

`HttpServer::Config` exposes `audit_rate_limit_per_minute` for the separate
audit-route limiter, not the general HTTP middleware controls. Startup reads
`THEMIS_RATE_LIMIT_PER_MINUTE` and `THEMIS_RATE_LIMIT_WHITELIST` for the
general limiter, and `THEMIS_AUDIT_RATE_LIMIT` for the audit limiter.
Although `config/config.yaml` contains a `rate_limiting:` block, the
`main_server.cpp` parser does not load that block into the HTTP server. Do not
treat its YAML v1/v2 entries, CIDR notation, custom keys, or the commonly
documented `HttpServer::Config` rate-limit fields as active host controls.

For generic HTTP requests, the rate check runs after request reading, body-size
and path checks, and version redirect, but before authentication, route-scope
checks and handler JSON parsing. It is not an ingress byte-rate or body-read
protection. HTTP/1 generic routes pass through the check; generic HTTP/2 and
HTTP/3 requests use `routeRequest()` as well. WebSocket upgrades are handled
before that route path, HTTP/2 CDC subscription dispatch has a direct path
around `routeRequest()`, and native MCP dispatch does not pass through this
HTTP limiter. HTTP `POST /mcp` does use the regular HTTP route path. These are
source coverage boundaries, not claims about deployed exposure.

An active middleware rejection returns 429 with `Retry-After`,
`X-RateLimit-Limit`, `X-RateLimit-Remaining`, and a JSON retry-seconds field.
Success responses do not receive the middleware's generated quota headers.
The retry value is an estimate based on configured refill rate, not an exact
token-refill schedule. Audit routes use a separate fixed-window limiter with
their own counter/key, fixed `Retry-After: 60`, and fail-open exception
handling; they are not evidence of the general middleware behavior.

`tests/test_rate_limiting_middleware.cpp` contains unit cases, but the bounded
CMake registration search did not find this file registered as a test target.
This trace did not execute it. Existing unrelated rate-limit tests do not
establish its registration or execution.

- `POST /transaction/rollback` now includes `rollback_outcome` alongside
  `status`: confirmed cleanup returns 200 with `rolled_back`; an unknown ID
  returns 404 with `not_found`; an already-completed or competing decision
  returns 409 with the corresponding outcome; and unconfirmed cleanup returns
  500 with `rollback_unknown` and `cleanup_failed_or_unknown`. If cleanup is
  confirmed after an earlier indeterminate commit, the response instead returns
  500 with `commit_outcome_unknown`; this does not assert whether that commit
  persisted. `POST /transaction/commit` returns HTTP 200 with
  `status: committed` only when RocksDB finalization and terminal-record
  publication are confirmed. Failure responses preserve `status: failed` and
  `error`, and include `finalization_outcome` plus `cleanup_status`.
  `NotAttempted` (unknown ID) maps to 404 with `cleanup_status:
  not_attempted`; `LostDecision` maps to 409 with `decision_not_owned`.
  Confirmed rollback outcomes map to `rollback_confirmed`, unresolved storage
  outcomes to `failed_or_unknown`, and pending or ambiguous terminal-record
  publication to HTTP 500 with `storage_finalization_confirmed`. The latter
  means RocksDB finalized, not that the recovery record was published.
  `CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress` verifies a
  pending COMMIT record over live TCP/HTTP, then retries the same decision and
  checks persisted data plus exactly one COMMIT record/counter. The updated
  `IndeterminateCommitCleanupFailureStaysUnknownAtRollbackHttpIngress` checks
  the explicit failure outcome fields after a real RocksDB WAL-append fault.
  These tests explicitly enable the optional helper; production composition
  does not. Confirmed aggregate `POST /transaction` rollback responses also
  include `rollback_outcome: rolled_back`; aggregate non-confirmed manager
  outcomes distinguish `not_found`, `already_completed`,
  `competing_decision`, `cleanup_failed_or_unknown`,
  `recovery_record_pending`, and `recovery_record_unknown`. The latter two
  return HTTP 500 and preserve their outcome strings rather than appearing as a
  competing decision. Aggregate `POST /transaction` commit failures include
  `finalization_outcome`; a pending or ambiguous helper record returns HTTP 500
  with `cleanup_status: storage_finalization_confirmed`, separating confirmed
  storage finalization from unconfirmed record publication. There is no
  dedicated fault-injected aggregate HTTP test for these aggregate mappings.
  Operation and
  caught-exception cleanup continue to use manager finalization. An unknown
  commit outcome must not be relabeled as a confirmed rollback merely because
  storage cleanup was subsequently attempted. When the optional recovery helper
  is enabled, a confirmed rollback whose ABORT record failed before output
  returns HTTP 500 with `status` and `rollback_outcome` both
  `recovery_record_pending`; an ambiguous ABORT publication returns HTTP 500
  with both fields `recovery_record_unknown`. Neither response is success:
  storage rollback is confirmed, but the ABORT record is not confirmed
  published. The registered integration
  target selects isolated transaction cases plus an authenticated HTTP smoke
  case via
  `--gtest_filter=IsolatedTransactionApiIntegrationTest.*:AuthenticatedApiIntegrationTest.ModelArtifactTrainingRunListingUsesAuthenticatedHttpIngress`.
  The 2026-12-06 registered server CTest passed after adding the
  `RollbackRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress` case. It uses
  live TCP/HTTP with isolated RocksDB and an explicitly enabled recovery helper:
  a pre-output ABORT-record open failure returns HTTP 500 with
  `recovery_record_pending`; after restoring the log, the same rollback returns
  HTTP 200 and leaves exactly one ABORT record/counter with no persisted entity.
  This is in-process ingress coverage, not a process crash/restart test. Other
  cases included
  HTTP begin/rollback, unknown and repeated IDs, aggregate rollback mapping,
  and a real WAL-append fault at live HTTP ingress. The fault case confirms the
  conservative `rollback_unknown` / `cleanup_failed_or_unknown` response,
  active manager session, and no abort counter or recovery record; it does not
  force RocksDB `Rollback()` to fail deterministically or cover confirmed
  cleanup after an indeterminate commit (`commit_outcome_unknown`). Production
  server composition does not enable `CrashRecoveryManager`, so
  these helper-publication outcomes are not enabled on the default production
  HTTP path.
- `POST /transaction/begin` accepts optional `operations`, an array of
  `{ "type": "put"|"delete", "table": "...", "key": "...", "data": {...} }`
  entries. Only `put` and `delete` are accepted; `data` is an object for `put`.
  Operations are staged on the returned active managed transaction and are not
  committed by begin. Invalid input is rejected before a transaction starts.
  A staging/storage failure triggers manager rollback and returns an explicit
  error/outcome rather than an active success. Omitting `operations` preserves
  the existing empty-begin response.

`HttpServer::stop()` defers query-resource and RocksDB shutdown while the
`TransactionManager` still reports active sessions. In that case the server
logs a warning and leaves final resource closure to the external storage owner
after those sessions have been cleaned up or destroyed. The server does not
automatically retry deferred shutdown when sessions later finish. This prevents
`stop()` itself from closing storage beneath those sessions, but does not make
the process shutdown bounded. For a deferred close, `main_server.cpp` now
releases the HTTP server and transaction manager before its explicit
`db->close()`, keeping the index owners alive during manager cleanup. Retained
external handles, direct storage transactions and unconfirmed cleanup still
require explicit ownership and failure handling; see the
[shutdown roadmap](ROADMAP.md#process-worker-and-storage-shutdown).
The explicit `stop(StorageShutdownPolicy::DeferToHost)` overload leaves
server-owned query/storage teardown to the composition root even when there
are no active manager sessions; the no-argument overload retains
`CloseWhenIdle`. The host must quiesce other storage consumers before closing
the database.
The isolated Windows Debug HTTP target subsequently passed six selected tests,
including stop with an active session, confirmed rollback, and a host-like
server/manager destruction sequence with storage reopen. The opt-in Windows
process check in `benchmarks/core_http_restart.py` also passed with an empty
entity mutation staged in the active session at shutdown; the key remained
absent after graceful restart, while separately committed entities read back
exactly. It did not inspect recovery records, inject cleanup failures, or
exercise other process workers; it is not a registered regression test.
The opt-in `--enable-retention-worker` mode now generates a private
positive-interval configuration plus an empty private policy list and requires
the actual worker-start marker from both launched generations. Its Python
contract is tested. A 2026-12-06 combined run used both
`--enable-retention-worker` and `--active-transaction-at-first-stop`; both
worker markers and clean normal stops passed, and the staged transaction
remained absent after reopen. It is empty-policy worker plus managed-transaction
evidence, and does not close active retention/repair callback or bounded-stop
acceptance.

- All dispatcher routes and early module routers now have explicit ingress
  scope registrations; unknown authorization policies fail closed. HTTP/1.1,
  HTTP/2/3, SSE and both WebSocket handshake adapters share these boundaries.
  Authenticated maintenance requires an explicit policy even for admin; JWKS
  outages return 503 with a separate security event/counter, while invalid
  credentials remain 401. See the [authorization matrix](AUTHORIZATION_MATRIX.md)
  for public exceptions, provisioning changes and the native-proto inventory's
  static-only evidence boundary.
- **PolicyEngine is a separate, caller-dependent authorization layer.**
  `HttpServer` constructs it at startup and loads `THEMIS_POLICIES_PATH` when
  set, otherwise trying `config/policies.yaml`, `.yml`, then `.json` relative
  to the process working directory. Startup load errors warn and retain the
  newly constructed empty engine; malformed entries can be skipped, and JSON
  scalar/object input without a `policies` member can successfully publish an
  empty set. A failed `loadFromFile()` reload does not replace an already
  populated set. The legacy `authorize()` allows when the set is empty, while
  `authorizeWithEmptyPolicyDefault(..., false)` denies; a nonempty no-match
  denies and the first matching policy decides. Consequently, empty-policy
  behavior is not a global fail-closed guarantee.
  `requireRegisteredAccess()` enforces the compile-time route-to-scope
  inventory only; it does not call `PolicyEngine`. Route-specific
  `requireAccess()` adds policy evaluation where the handler invokes it, so
  coverage remains handler-specific. With authentication disabled, policy
  decisions are advisory; authenticated user ID `admin` bypasses ordinary
  policy checks, while maintenance requires an explicit policy. OPA is
  installed only when `THEMIS_OPA_ENDPOINT_URL` is set. Timeout, transport,
  non-2xx, malformed, or undefined OPA results are unavailable and fall back
  to native evaluation using that caller's empty-policy default, not an
  unconditional deny. The OPA input and ordinary `requireAccess()` native
  evaluation do not receive tenant identity. For HTTP/1, the session removes
  any request-supplied `X-Themis-Peer-Addr` and stamps the socket peer before
  handling. MCP validates that internal value and supplies the accepted
  transport peer directly to policy evaluation. HTTP/2 and HTTP/3 reconstruct
  requests by copying headers but do not stamp or clear
  `X-Themis-Peer-Addr`; HTTP/3 retains its QUIC endpoint separately but does
  not inject it into policy context. No runtime HTTP/2 or HTTP/3 verification
  was performed for this trace.
  The ordinary HTTP client-address extractor selects the first
  `X-Forwarded-For` value, then `X-Real-IP`, then the stamped socket peer, with
  no central trusted-proxy gate or IP parsing/normalization. Policy extraction
  separately selects forwarded values. These inputs affect IP-based policy,
  rate-limit, logging, loopback and task-context decisions; untrusted
  provenance can corrupt those outcomes, and lexical IP-prefix comparisons
  are not address validation.
  `APIGateway::Config` declares `enable_trusted_proxy_headers` (default
  `false`) and `trusted_proxies`, but its extractor does not consult the
  allowlist. When enabled, it selects `X-Real-IP` first, then
  `X-Forwarded-For`, without validating the connecting peer; the empty-list
  comment does not represent enforced behavior. No production gateway
  construction or configuration-loading path was established, and existing
  gateway test fixtures do not assert allowlist enforcement. The Nginx
  examples set `X-Real-IP` and append
  `X-Forwarded-For`; these headers are reliable provenance only when deployment
  topology isolates the backend from untrusted clients and trusted ingress
  sanitizes/rebuilds forwarded metadata. The server application does not
  enforce that isolation or proxy allowlist.
  `PolicyEngine::reloadIfChanged()`
  has no caller in the traced `HttpServer` source; the governance file watcher
  uses a separate `themis::governance::PolicyEngine`, and Ranger import is an
  explicit handler action rather than a watch lifecycle. Treat live server
  policy reload as unestablished. Focused policy tests are registered and
  fixtures cover empty-policy defaults and OPA fallback, but no tests were run
  for this trace; registration is not execution evidence. See
  [server architecture](ARCHITECTURE.md) and the existing
  [security composition task](../security/ROADMAP.md#in-progress).
  **Removal target (open, not current behavior):** remove the legacy
  `authorize()` default-allow contract with no compatibility alias/fallback,
  and audit/migrate every production caller and protected route to strict
  fail-closed authorization. Missing, invalid, malformed or empty required
  policy configuration must fail startup or deny protected production access;
  it must not create authorization success. OPA outage fallback must retain
  strict native behavior: only an explicit matching policy may allow, and
  empty/no-match policy must deny. Update and run regressions for empty and
  malformed policy, unavailable OPA, and all production call sites/routes.
  Any non-security/test-only exception requires source evidence and explicit
  separation. The implementation and test evidence remain open in the
  [security roadmap](../security/ROADMAP.md).
- Dedicated CDC WebSocket upgrades, frames and deliveries now apply current
  `cdc:subscribe` plus exact tenant/collection authorization. Generic
  `/v1/ws` and `/v2/ws` CDC frames use the same delayed checks and cannot
  inherit generic upgrade access. See the source-backed WebSocket contract
  above and the existing [CDC authorization task](ROADMAP.md#in-progress).
  Changefeed GET/SSE/ACK
  also do not establish tenant-scoped delivery or consumer ownership.
  The `THEMIS_ENABLE_SSE` keep-alive path buffers `handleStreamSse` output in a
  local `std::ostringstream` and returns a complete `string_body`; the default
  in-tree path sends neither events nor heartbeats to the client until its
  bounded `max_seconds` window completes (30 seconds by default, clamped to
  1..60). Its 1,000-event queue bound covers pending callbacks only, not the
  delivered-event vector or total serialized response bytes. It also does not
  replay `from_seq` before subscribing to future events. These are current
  limitations, not intended guarantees; see the CDC
  [architecture](../cdc/ARCHITECTURE.md) and [roadmap](../cdc/ROADMAP.md).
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
  Network MCP propagates only the middleware-verified principal, tenant,
  groups, and credential-revision handle. Arguments cannot replace those
  identities. The network registry admits only the reviewed `query` and
  `get_schema` read tools plus the `schema://database` resource; replacing a
  reviewed registration after startup clears its network admission. The
  remaining reviewed-tool and all custom/prompt registrations remain
  unavailable over the network transports.

  HTTP `GET /api/v1/schema` and the MCP `get_schema` tool plus
  `schema://database` resource are explicit metadata-module contributions over
  one host-owned `metadata::SchemaReadOperation`. Their external names and
  protocol-specific response shapes are preserved; no alternate route, shim,
  or locally constructed MCP schema provider is added.

  The operation accepts only transport-trusted non-empty principal and tenant,
  checks exact `MetadataOperation::READ_SCHEMA` on `*`, and requires the source
  and security providers. HTTP derives identity and credential revision from
  bearer authentication, requires a configured-tenant match, checks the
  current credential before invocation, supplies the configured request
  timeout, and checks the credential again before publication. MCP identity
  comes from `McpServer`'s trusted network context, never tool arguments.
  Its network dispatcher performs currentness and admission checks before the
  explicitly registered handler.

  Missing providers produce explicit unavailable outcomes; denied grants and
  tenant mismatches produce no source read. HTTP maps unavailable to 503,
  missing/invalid credentials to 401, and denied or tenant-mismatched access to
  403. MCP publishes explicit schema error content, not a successful empty
  schema. Table reads can return a distinct not-found outcome, while source
  exceptions are backend failures.

  `SchemaManager` is synchronous and cannot be interrupted after dispatch.
  Optional cancellation and deadline values are checked immediately before and
  after source work; therefore they are publication fences, not cancellation
  of an in-flight read. HTTP supplies a deadline, and a late/deadline-expired
  result is suppressed with 408. This MCP adapter currently supplies no
  deadline or stop token. A stale credential or failed post-check likewise
  suppresses publication; there is no fallback to a cached authorization,
  principal, tenant, or policy result. Direct non-network MCP dispatch retains
  its existing explicit local transport contract.

  **Batch A evidence (2026-12-24):** `themis_server` linked; the canonical
  operation tests passed 2/2, real HTTP/MCP schema E2E passed 7/7, the complete
  metadata security target passed 11/11, and the MCP network target passed.
  This is focused composition and security evidence, not sustained-load or
  production-deployment qualification.

  The network `query` tool parses or transpiles the complete request before
  execution, derives every explicit AQL `FOR` collection (including nested
  serialized subqueries), and requires an exact `read` grant from
  `PolicyEngine::authorizeTenantCollection()` for the verified principal and
  tenant. Missing identity, provider, collection scope, exact grant, or a
  caller-supplied identity field stops dispatch before `QueryEngine` or
  storage. This is a request-bound authorization gate; it is not an
  engine-global collection checker. An ingress allow for `mcp.request` is
  therefore not evidence that the caller may read a collection. Standalone
  MCP transport dispatch fails closed for these reviewed operations as well;
  direct in-process handler calls used by embedded integrations remain
  separate from transport authorization.
  The ordinary HTTP query routes have a separate, route-level boundary:
  `POST /query`, `POST /query/aql`, and `GET /v2/query/stream` are registered
  for `data:read`. The dispatcher checks that scope, but does not derive a
  collection resource from the query body. `QueryApiHandler` constructs its
  query engines without `setCollectionAccessChecker()`; its local
  `requireAccess()` ignores the permission/resource arguments and only
  validates the token. The SSE route delegates to the AQL handler. These
  controls do not establish per-collection authorization. The HTTP RAG
  retrieval paths are different: they authorize the requested collection
  explicitly and install a matching query-engine checker. See
  [`SVR-QUERY-AUTH-01`](ROADMAP.md#in-progress).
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
  For `GET /entities/...?...decrypt=true` and decrypted `POST /query` results,
  group-context encryption additionally requires an exact persisted
  `<field>_group` match in both the verified principal groups and the schema's
  non-empty `allowed_groups` array. The handlers preflight all protected
  result fields before any group-DEK read. Missing/wrong membership or a
  schema-disallowed group returns 403; absent/malformed persisted group
  context or confirmed absent key state returns 404; group-key backend errors
  return 503. Authorized reads retain existing decrypted output.
  The Batch B1 registry additions are explicit module-owned contributions:
  metadata owns `get_stats` and `stats://database`, and index owns
  `list_indexes`. The host supplies the one shared `SchemaManager` and
  `SecondaryIndexManager`; `attachDatabase()` no longer constructs a local
  secondary-index manager. The statistics operation asserts exact
  `READ_STATISTICS`; the index-list operation asserts exact `READ_SCHEMA`.
  Both have typed unavailable/denied/backend outcomes, synchronous calls,
  operation authorization plus network credential revalidation, and no
  fallback or dual registration.
  Batch B2 moves MCP `get_entity` into
  `registerMcpEntityReadEndpoint()` over the one process-host-owned
  `TenantEntityOperationService`. `main_server` composes the shared service;
  `HttpServer` only injects and publishes that exact identity into MCP.
  `McpServer::registerDefaultTools()` no longer registers or implements
  `get_entity`, and startup no longer unregisters the canonical read. The
  network registry still suppresses raw `put_entity`, `delete_entity`,
  `create_index`, `drop_index`, and `vector_index_list`.
  Batch B3 moves `kg_node_properties` into
  `graph::registerMcpGraphNodeReadEndpoint()` and registers it with that same
  shared service identity. The graph endpoint is network-authorized
  explicitly; `McpServer::registerDefaultTools()` no longer registers or
  implements the tool.
  `get_entity` and `kg_node_properties` use only
  `TenantEntityOperationService::read` with a middleware-issued principal,
  tenant and credential revision plus the exact client-selected collection and
  unqualified key. Collection is mandatory and an omitted/empty value fails
  before provider access. The service applies the exact tenant collection grant
  and live `data:read` credential fence before opening a tenant transaction.
  There is no raw RocksDB-key read, global graph-node lookup, AQL
  `DOCUMENT()` fallback, or alternate collection path. Standalone calls without
  a verified identity or attached provider are typed errors. Confirmed absence
  returns `outcome=NOT_FOUND` and `found=false`; found values return the
  collection and properties/value. Authorization, authentication, tenant,
  result-limit, deserialization and storage failures remain distinct MCP error
  codes. Network MCP admits the explicitly network-authorized `get_entity` and
  `kg_node_properties` contributions and independently rejects the remaining
  raw mutation/index tools; this is not a second local handler or compatibility
  route.
  Focused Batch B2/B3 evidence on 2026-12-25 passed endpoint registry/dispatch,
  exact-collection operation, real HTTP/WebSocket success and denial, stale,
  oversized and explicit missing-provider E2E. The focused `themis_server`
  target also linked. This is not sustained-load or production-deployment
  qualification.
  Batch B4 moves `schema_validate` into
  `registerSchemaValidationMcpEndpoint()` over the metadata-owned
  `SchemaValidationOperation`. The operation reuses the host-owned canonical
  schema read and metadata security identities, requires exact collection
  `READ_SCHEMA` before schema access, and validates required/nullability plus
  supported declared JSON property types. Unknown declared types are
  `SCHEMA_UNSUPPORTED_TYPE`, while invalid input, denied, stale, unavailable
  provider and missing-table outcomes remain explicit. The external input
  schema and normal `{valid,errors,validation_scope}` payload are preserved.
  `McpServer` no longer registers or implements this tool.
  Batch B9 similarly moves `schema_diff` to
  `registerSchemaDiffMcpEndpoint()` over `SchemaDiffReadOperation` and the
  one shared `SchemaVersionManager`. Optional version inputs remain strings;
  strict positive parsing, omitted-current resolution, exact `READ_SCHEMA`
  and current-credential fencing happen before history access. The real
  manager diff is published with `collection` and `diff_available=true`,
  including an honest empty same-version result.
  Batch B5 makes the MCP query provider host-owned. `main_server` creates at
  most one `QueryEngine` when gRPC or MCP requires it, using the shared
  database, secondary-index, graph-index and vector-index owners. The exact
  shared identity travels through `HttpServer::Config::query_engine` and
  `McpServer::attachQueryEngine()`. `attachDatabase()` retains only database
  and prompt attachment and invalidates the provider on reattachment;
  `attachSecondaryIndexManager()` retains its mutation dependency without
  constructing or replacing a query engine. No local graph manager, fallback,
  raw-AQL alternate provider, or compatibility overload exists. A missing
  provider returns `QUERY_PROVIDER_UNAVAILABLE`.
  Batch B6 publishes `query` through
  `query::registerQueryReadMcpEndpoint()` over `QueryReadOperation`.
  `HttpServer` composes that operation from the exact host query engine,
  policy-engine identity and configured database tenant, with non-zero MCP
  timeout, fallback scan, row and serialized-result limits. The operation owns
  language normalization, SQL/Cypher transpilation, exact collection
  extraction, read-only validation, per-collection exact policy checks and
  request-aware `executeAql`. Its typed failures cover invalid language/query,
  bind variables, tenant mismatch, denial, unavailable providers, DML, stop,
  result limits and unsupported bounded query shapes. `McpServer` no longer
  registers, authorizes or implements `query`; the endpoint alone reads trusted
  principal, tenant and credential revision from
  `currentMcpTrustedContext()`. The discovery schema and successful AQL and
  SQL/Cypher response JSON remain compatible. Batch B10 separately publishes
  `explain_query` through `registerQueryExplainMcpEndpoint()` over
  `QueryExplainOperation`. It reuses the exact host engine, policy, credential
  and tenant identities and the query-read language/transpilation path. Every
  explicit collection is authorized before the sole
  `explainAql(..., false)` planner call; input and serialized-plan bytes are
  bounded. Cancellation/deadline are pre/post publication checks only because
  the planner is synchronous and not interruptible. The existing
  `query`/optional `language` input schema is preserved and no analyze path is
  published. Graph traversal execution, semantic/vector/hybrid and RAG remain
  outside these cutovers.
  The additional `cross_domain_read` tool is a single all-or-error read
  contribution. Its accepted resource fields are `collection`, `primary_key`,
  bounded `depth`, and bounded `max_nodes`; principal, tenant, credential
  revision and owner are not accepted from arguments. `HttpServer` composes it
  from the exact entity operation service, scoped-vector registry and graph
  traversal operation. Missing or inconsistent exact bindings, missing rows,
  graph/storage corruption, or any provider failure suppress the entire
  response. There is no global-vector fallback or inferred graph owner.
  A vector provider awaiting a transaction decision returns
  `CROSS_DOMAIN_PROVIDER_TEMPORARILY_UNAVAILABLE`; it is distinct from
  `CROSS_DOMAIN_STORAGE_CORRUPTION` for malformed persisted records.
  Relational lookup, vector point read, graph traversal and node hydration all
  use one committed RocksDB snapshot. Snapshot-establishment failure is
  all-or-error; authorization revalidation is not a data-generation fence.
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
  Bootstrap reads these HTTP-listener values only from the selected `server`
  object: `enable_tls` defaults to `false`; certificate, key, CA and cipher
  paths default empty; `tls_require_client_cert` defaults to `false`; and
  `tls_min_version` defaults to `TLSv1.3`. The sample `config/config.yaml`
  matches this shape. The distinct `tls.*` fields in
  `config/core/security.yaml` and `security.*` fields in
  `config/editions/military.yaml` are not translated into `HttpServer::Config`
  by this parser. No HTTP-listener TLS environment override was found;
  `THEMIS_WAL_GRPC_*` variables configure separate shard/WAL RPC TLS.
  The built-in HTTP server build option defaults to ON; HTTP/2 is separately
  gated and defaults to OFF. Listener TLS is controlled by runtime
  `server.enable_tls`, not a separate edition-specific TLS compile option.
  Accepted minimum-version strings are exactly `TLSv1.2` and `TLSv1.3`.
  Requiring client certificates while TLS is disabled, or invalid TLS setup
  (including missing credentials/CA), fails initialization. TLS-disabled
  ordinary HTTP remains plaintext.
  When mTLS is enabled, OpenSSL verifies the peer and requires a certificate
  signed by the configured CA; otherwise client-certificate verification is
  disabled. Successful mTLS handshake code logs the certificate subject but
  does not pass certificate identity into `AuthMiddleware`, `PolicyEngine` or
  tenant context. HTTP application identity and tenant remain bearer-derived:
  transport mTLS is not application-principal or tenant authentication in the
  current path. Source and fixture presence do not establish deployed TLS
  settings, deployment-specific TLS 1.3 cipher negotiation, certificate
  revocation behavior or current-release runtime verification.
  No production composition calls `AuthMiddleware::enableMTLS()`, and the
  listener does not forward the verified peer certificate to request
  authorization. Protected HTTP route authorization extracts a Bearer
  credential; enabling the middleware API manually is a separate, dormant
  path, not listener certificate authentication. In that path the certificate
  PEM/DER is accepted as a token fallback only after earlier configured
  authenticators fail; the result currently supplies the certificate principal
  with an empty tenant, does not enforce the requested scope in
  `authorizeViaMTLS()`, and has no populated certificate-role mapping. Bearer
  credentials are not bound to the TLS peer certificate.
  The middleware test named `mTLSCertificateValidation` uses a certificate-
  looking static token, while authenticator tests exercise parsing and
  certificate validation directly. These tests do not establish a
  listener-to-request-to-`AuthMiddleware`-to-`PolicyEngine` mTLS integration;
  no tests were run for this trace.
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
  `schema_validate` reports invalid input, missing or unavailable providers,
  denied/stale access, missing tables and unsupported declared types as
  errors. A completed valid/invalid result retains
  `validation_scope: required_fields` for compatibility while now checking
  required/nullability and supported declared `string`, `integer`, `double`,
  `boolean`, `vector`, `binary`, and `null` JSON types.
  `schema_diff` distinguishes invalid positive-integer input, denied access,
  unavailable provider, missing history/version, stale credential,
  cancellation, deadline and backend failure. Its successful payload contains
  the manager's `table_name`, resolved `version_a`/`version_b`, and the real
  `added`, `removed`, and `modified` arrays.
  `database_query_with_llm` propagates query failures and approval decisions
  without attempting LLM analysis.
  Batch B8 contributes the distinct administrative
  `vector_index_inventory` tool from the index module. MCP HTTP/WebSocket
  network admission still requires `admin`; the operation additionally fences
  `vector:index:inventory` before accessing the host-owned
  `ScopedVectorWriterRegistry`. Responses are paged, generation-bound and
  explicitly `complete`, `partial` or `failed`. The only pagination state is
  one opaque operation-owned cursor; offsets and caller-selected continuation
  limits are rejected.

  MCP `query` rejects nonempty or malformed `bind_vars` rather than silently
  ignoring them. Semantic, hybrid and RAG searches propagate unavailable
  backend and binding errors; semantic search no longer substitutes a
  fabricated text-search score. These search paths remain unavailable until
  safe parameter binding and real backend integration are implemented.
  `vector_index_list` propagates index backend errors. It remains tenant-scoped;
  the separate `vector_index_inventory` never changes or broadens that tool.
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

- `APIGateway::handleRequest()` is a standalone API receiving an HTTP request
  and local-handler callback; it is not the production `HttpServer` ingress.
- `APIGateway::Config` declares optional routing/admission features, but
  declaration or compile availability does not establish effective controls
  or production wiring. See the [standalone-gateway removal target](#standalone-apigateway-distributedgateway-removal-target).
- `AuthMiddleware` exposes configuration for JWT, Kerberos, mTLS, API-key, and token paths. Authorization returns `AuthResult`, including `authorized`, user/tenant context, and a reason.
- `GET /entities/{key}` returns HTTP 200 with the existing `{key, blob}` body
  for a confirmed value and HTTP 404 only for a confirmed missing key.
  Checked storage failures never become a not-found or success-shaped
  response: closed, closing, cancelled, I/O, backend and transaction-read
  failures return HTTP 503; storage timeouts return HTTP 504; other checked
  read failures return HTTP 500. Client responses use the generic
  `Entity storage read failed` message while typed backend diagnostics remain
  server-side. Direct entity tests cover present, absent, null/closed,
  I/O, timeout and corruption outcomes; dedicated live-HTTP entity tests cover
  closed storage, backend-unavailable and typed-timeout responses without
  exposing backend diagnostics.
- `PUT /entities/{key}` takes its canonical entity key from the URL. An
  optional JSON body `key` must be a string exactly matching that URL key;
  mismatch or a non-string value returns HTTP 400 before mutation. `POST
  /entities` requires a string body key and routes through the same canonical
  entity write path. The handlers split the key at its first `:`; subsequent
  colons remain part of the primary-key text. `TransactionManager` rejects
  colon-containing primary keys for transactional writes and deletes, so a
  second-colon value is not a supported mutable entity key. These
  single-entity POST/PUT/DELETE handlers commit via
  `TransactionManager::Transaction::putEntity()` / `eraseEntity()`, so
  successful writes advance the shared `occ:ver:<table>:<pk>` marker and
  deletes retain a monotone tombstone. HTTP writes do not accept an expected
  version or `If-Match` precondition; this is not a conditional-write API.
  Commit-time MVCC conflicts return 409; a failed write whose rollback cannot
  be confirmed returns 503. The optional `write_concern` query parameter accepts
  `ONE`, `MAJORITY`, `ALL` or `QUORUM`; unknown values return 400. With the
  production entity relay active, `ONE` waits for the synchronous local
  durable WAL/outbox publication and does not require a remote coordinator.
  Stronger concerns preflight an enabled replication coordinator,
  authenticated source identity, positive-health configured replicas and a
  durable WAL before the primary mutation. They do not fall back to `ONE`;
  a disabled coordinator therefore fails before mutation and cannot be treated
  as a primary-only success. For `ALL`, the HTTP request remains pending and
  cannot return 201 until every configured replica has supplied a valid
  `applied` ACK for the expected primary identity, epoch and LSN.
  Replica-ack wait failure returns 504 on timeout or 503 for other replication
  failures and reports a
  `locally_committed_indeterminate` outcome with `primary_committed: true` and
  `retry_safe: false` because the transaction may already have committed.
  Callers must apply their own idempotency contract before retrying. Configured
  RAID dependencies and acknowledgements use the same fail-closed rule rather
  than degrading to a primary-only success. Registered HTTP integration
  source covers disabled-coordinator rejection and the intermediate state
  where one of two required `ALL` ACKs has arrived, but no retained result is
  claimed here. The focused HTTP integration source verifies POST
  and PUT versions 1->2, a stale optimistic transaction write being rejected,
  DELETE tombstone version 3, and recreation version 4.
- `POST /entities/batch` accepts 1–10,000 entity `put` or `delete`
  operations. Malformed or unencryptable operations are reported per item and
  excluded before execution; the remaining valid operations may still commit.
  Executable writes use one `TransactionManager` transaction to update entity
  records, relational records, secondary indexes and OCC markers together.
  Any transactional write or commit failure aborts the whole executable set:
  confirmed conflicts return 409, other confirmed failures return 500, and an
  unconfirmed transaction outcome returns 503. HTTP 200 with `success: true`
  can still contain preparation failures; callers must inspect `total`,
  `succeeded`, `failed` and `errors`. Geo and CDC hooks run best-effort only
  after commit and receive the post-encryption entity representation; an
  encrypted geometry/location field is not available to the spatial hook.
  PUT captures the previous entity through the transaction and attempts to
  remove its sidecar before inserting the new representation; missing or
  unreadable preimages and hook failures can leave the index stale.
  DELETE likewise uses the transaction JSON preimage and removes the sidecar
  only after commit; this best-effort cleanup does not participate in the
  entity transaction.
  When a replication coordinator is present, PUT constructs the exact
  worst-case-identity `entity-v1` transport candidate and checks it against the
  configured entry and serialized-byte limits; batch sums the exact candidate
  sizes and checks both the total entry count and bytes. These checks occur
  before the primary mutation/commit and return HTTP 413 on rejection. The
  API-level 1–10,000 request bound is separate: `WALShipper`'s logical
  `batch_size` and `max_batch_bytes` can be lower.
  The transaction snapshots the DDL generation before mutation, rechecks it
  during erase staging and immediately before commit; changed or malformed
  index metadata fences the mutation.
  Entity POST/PUT/DELETE and batch requests parse `write_concern` strictly:
  only one exact query parameter with a supported `ONE`, `MAJORITY`, `ALL`,
  or `QUORUM` token is accepted. Unknown tokens, a missing value, and
  duplicate parameters return HTTP 400 before mutation. When the production
  entity relay is composed, every executable
  POST/PUT/DELETE and batch write preflights the WAL manager and entity-WAL
  outbox relay before mutation, and stages one exact `entity-v1` match in the
  primary RocksDB transaction. The match binds operation type, collection,
  primary key, canonical OCC version and body; savepoint rollback preserves
  that coverage policy. The relay synchronously appends, flushes and marks it
  published before returning. This applies to `ONE`, which is a local durable
  publish. Stronger concerns additionally preflight the
  replication coordinator and eligible replica capacity, then wait for remote
  acknowledgement at the published tail. Missing required components return
  HTTP 503 before mutation. `ONE` without a composed production relay is a
  different local-only test/embedding mode and is not the production-host contract.
  `publishThrough()` can traverse multiple bounded relay scans; a 10,000-record
  scan setting is not a cumulative publication limit. If publication,
  flush/state-transition, or acknowledgement processing fails after primary
  commit, POST/PUT, DELETE and batch return
  `outcome:"locally_committed_indeterminate"` with
  `primary_committed:true` and `retry_safe:false`.
  This endpoint does not by itself establish RAID replication or a particular
  durability mode.
  Single PUT logical WAL values and CDC/geo after-images also use
  the post-encryption entity representation. This does not prove remote replica
  delivery, and existing WAL records or sidecars for untouched entities are
  not retroactively sanitized when an encryption policy changes.
- **Entity GET storage-result contract:** `GET /entities/{table}:{pk}` returns
  404 only when the typed storage read confirms that the key is absent. Closed
  or null storage, I/O failures, and other transient unavailable outcomes
  return 503; typed storage timeouts return 504; other checked internal storage
  failures return 500. These error responses contain a stable public message
  and do not expose RocksDB status text. The same checked treatment applies to
  the optional decryption-schema read; no read failure is reported with a
  success-shaped entity response.
  The canonical entity replication sender is `WALShipper`: it requires exact
  receiver acknowledgements before advancing sender cursors. HTTP and gRPC
  Apply requests additionally require a positive unsigned `source_epoch`;
  the production receiver binds configured `receiver_source_id` and
  `receiver_source_epoch` to the persisted cursor and idempotency markers.
  Foreign, stale, future or changed epochs fail before storage mutation. Sender
  ACK state is versioned by primary, replica, endpoint and epoch; old records
  are rejected rather than migrated. This is a configured single-source
  membership fence, not replicated membership or election authority. The generated
  WAL gRPC service is registered only under the identity-plus-authorization
  gate described above; there is no injected service-pointer fallback. The obsolete `ReplicationStream::sendBatch()`
  false/ retry path has been removed rather than being mistaken for delivery;
  `ReplicationManager` membership state is not an acknowledgement authority.
  The legacy compression helper exposes `encodeBatch()` explicitly and never
  claims network delivery. Snappy remains codec-only because the WAL receiver
  does not support it as a transport codec. When `THEMIS_ENABLE_GRPC=OFF`, the
  WAL gRPC translation unit is intentionally not part of the build; this is a
  compile-time feature absence, not a runtime stub. Snapshot transfer likewise
  has no test-only success branch and fails without a ready real mTLS client.
  Production startup with `replication.shipper_enabled=true` requires at
  least one valid replica, a healthy persisted sender binding, a successfully
  initialized mTLS SSL context, complete credential paths, a protected
  capabilities response and a running shipper. The capabilities response must
  carry the exact replica ID, expected source ID, configured positive source
  epoch and both `entity-v1` and `graph-v1`.
  `replication.authorization_header` is required and is
  sent to both capabilities and apply. Fresh registrations are unhealthy until
  that health succeeds. Startup aborts instead of silently presenting
  replication as disabled. Independently of a remote coordinator, composing the production
  relay enables `TransactionManager`'s exact entity-mutation/outbox commit
  fence, so single-node entity writes also require exact coverage. Therefore
  alternate transaction/HTTP/gRPC entity producers cannot commit an entity
  without staging the canonical outbox: the transaction reports an explicit
  rollback-confirmed failure. The entity HTTP producer is the only supported
  automatic staging path in this block. At relay startup, every published
  RocksDB state must match the exact recovered WAL transaction ID,
  fingerprint and LSN; absent or mismatched WAL state fails startup.
  While canonical mode is active, direct RocksDB put/delete and batch paths
  are rejected at the storage boundary. The bounded GraphIndex edge
  POST/DELETE path instead enters `TransactionManager`, whose graph capability
  retains the graph mutex to terminal cleanup and stages graph document,
  outgoing/incoming adjacency, CDC and exact `graph-v1` logical-WAL outbox
  coverage in one RocksDB transaction. A successful primary commit is followed
  by synchronous outbox publication; publication failure returns 503 as a
  locally committed/indeterminate outcome. The response explicitly reports
  that incremental graph-query notification was not performed on this branch.
  Raw graph writes, PropertyGraph, graph auto-buffer, ingestion graph sinks and
  node HTTP CRUD remain unsupported under canonical mode. Vector and spatial
  create/rebuild/lifecycle operations return 503, and writes to collections
  with a spatial index are rejected before entity commit. The production
  `entity-v1` receiver atomically commits the entity,
  configured secondary indexes, OCC state, identity marker/cursor and its
  separate local CDC outbox record. An exact replay does not duplicate the CDC
  record. The `graph-v1` receiver likewise commits node/edge document,
  mode-selected graph keys/adjacency, CDC, exact marker and cursor atomically;
  complete optional graph batches are all-or-none. CDC itself is not an
  independent network-WAL mutation protocol. Vector and geo remain unsupported
  for their own WAL domains. These bounded entity and GraphIndex profiles are
  not repository-wide GA and do not unify 2PC, Raft, Paxos, metadata,
  PropertyGraph migration, snapshots or dynamic membership.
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
- `POST /v2/documents` maps each valid NDJSON line into one PUT for canonical
  collection `documents`. `_key` or `key` is the primary-key suffix; otherwise
  the handler generates `doc_<position>`. Import delegates to
  `POST /entities/batch`, so tenant policy, field encryption, secondary
  indexes, OCC, transaction rollback, and replication-enabled entity-WAL
  outbox publication use the same production path as entity CRUD. The request
  accepts the same strict `write_concern` query parameter. `inserted` counts
  only committed canonical writes. Per-line parse and item-validation errors
  produce HTTP 207; canonical authorization, availability, transaction and
  post-commit WAL-publication failures retain the underlying batch status.
  `total` counts parsed documents plus parse errors. Generated keys use the
  parsed-document position, so a failed write does not cause a later generated
  key to be reused.
- `GET /vector/index/config` reports `fallbackPersistenceSupported` alongside
  `hnswEnabled`, `searchBackend`, and `advancedSearchEnabled`. The fallback flag
  describes build/backend availability, not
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
- `POST /vector/search` accepts an optional bounded flat `filter` object whose
  string, integer, finite-double, and boolean values are conjunctive equality
  predicates. The handler and `BaseEntity` share one scalar-index encoder, so
  indexed numeric and boolean keys match request JSON spelling. Each field
  must have an available secondary index; malformed filters, unavailable
  filter wiring, and missing indexes fail instead of running an unfiltered
  search. Secondary indexes populated by an older encoder with
  `std::to_string(double)` spelling must be rebuilt before numeric equality is
  used after upgrade. Caller filters are not authorization.
  Successful search bodies include `complete`, `backend`, and `fallback`.
  A configured ANN backend that is used for candidate selection is named
  directly; a filtered exact scan is reported as `brute-force` with
  `fallback:true`, rather than being presented as an ANN result. When an ANN
  backend cannot produce the requested available top-k, or an evaluator cannot
  inspect enough candidates to establish completion, the response is HTTP 206
  with `complete:false`, `incomplete_reason`, and only the candidates actually
  produced. An empty-cache brute-force record/decryption failure or terminal
  RocksDB scan failure is HTTP 500 with no `results`; it is not represented as
  an empty successful fallback. An unavailable requested FAISS/DiskANN build or
  runtime, pending FAISS IVF training, and backend execution failure likewise
  return an HTTP error with no result set. The server does not invent a backend
  or silently switch an explicitly selected FAISS/DiskANN request to
  HNSW/brute-force. Vulkan remains the primary GPU route; the vector manager's
  FAISS path is CPU-backed.
- `POST /vector/batch_insert` validates items and uses a manager-owned batch:
- `POST /vector/batch_insert` and `DELETE /vector/by-filter` require a
  `collection` and optionally an exact `logical_index_name`. Scope is derived
  only from the authenticated tenant and an exact tenant/collection policy
  grant; the host then resolves that scope in the configured scoped-writer
  registry. Missing, cross-tenant, unknown, duplicate, or index-name-mismatched
  scopes fail closed. There is no global-index fallback or key-suffix inference.
  Authentication and policy authorization complete before registry or storage
  lookup, and revocation fences remain held through the synchronous commit.
- `POST /vector/batch_insert` validates items and uses a scoped manager-owned batch:
  invalid items are counted, while accepted items commit together. Malformed
  or unreadable metadata-encryption policy, unavailable keys, or encryption
  failures return HTTP 500 before the batch write. A policy cannot specify the
  vector field as metadata. A vector encryption or SQ8 preparation error also
  fails the entire accepted batch before its write. Other batch failures return
  HTTP 500; a post-commit publication failure may leave storage committed and the manager
  invalidated. Pending earlier encrypted writes may already have committed.
  The manager does not fence other managers or raw writers. Every accepted
  entity receives TVOWN-v1 ownership from the authorized scope and may be
  written only by the matching scoped manager.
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
  `GET|POST /api/v1/ml/artifacts/training-runs`,
  `PATCH /api/v1/ml/artifacts/training-runs/{run_id}`,
  `GET|PUT|DELETE /api/v1/ml/artifacts/{kind}/{model_id}/{version}`. It
  requires `analytics:artifacts:read` for GET and
  `analytics:artifacts:write` for PUT/DELETE and run creation. Physical purge
  requires `analytics:artifacts:purge`, a separate scope granted to the static
  admin token; other callers must be authorized for that scope. The adapter
  derives tenant scope from the authorized token and ignores `X-Tenant-ID`.
  Static admin, readonly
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
  The read-only training-run list accepts the same bounded `page_size` and
  tenant-bound opaque `cursor` parameters and returns `runs` plus `next_cursor`.
  Each run entry contains `run_id`, `dataset_collection`,
  `dataset_revision_ref`, `status` (`QUEUED`, `RUNNING`, `COMPLETED`, `FAILED`
  or `CANCELLED`), `created_at_unix_ms`, and `updated_at_unix_ms`;
  `dataset_revision_verified` is always false because no authoritative revision
  provider is wired. Pages use separate RocksDB snapshots, so cursor traversal
  is not a point-in-time listing. Invalid cursors return 400, corrupt records
  return 500, and storage failures return 503 without partial results.
  return 500, and storage failures return 503 without partial results. Run
  `POST /api/v1/ml/artifacts/training-runs` accepts `run_id`,
  `dataset_collection`, and `dataset_revision_ref`, derives tenant scope from
  the authenticated principal, and creates idempotent metadata in the
  `QUEUED` state. The response and stored listing always mark
  `dataset_revision_verified=false` only when the internal adapter is built
  without snapshot verification. The production `HttpServer` requires
  verification: it captures the authenticated tenant's
  `tenant:<tenant>:entity:<collection>:` records in one RocksDB snapshot and
  persists its exact sequence, record count, bounded encoded bytes and SHA-256.
  Missing, corrupt or over-limit collections fail closed. The fingerprint and
  captured rows are committed atomically as a restart-durable snapshot blob. A
  transition to `RUNNING` revalidates that blob and fails closed if it is
  missing or corrupt. Run creation does not schedule or execute training.
  `PATCH /api/v1/ml/artifacts/training-runs/{run_id}` accepts exactly
  `expected_status` and `status` and performs a durable compare-and-swap
  transition. It permits `QUEUED -> RUNNING|CANCELLED` and
  `RUNNING -> COMPLETED|FAILED|CANCELLED`; stale expectations and disallowed
  edges return 409, and successful changes are auditable.
  `POST /api/v1/ml/artifacts/{kind}/{model_id}/{version}/purge` requires a
  JSON `{}` body. `THEMIS_ANALYTICS_ARTIFACT_PURGE_MIN_RETENTION_MS` sets the
  positive server-owned retention (default 30 days); invalid configured values
  fail server construction. Caller attempts to supply or shorten
  `minimum_retention_ms` return 400. The route does not establish blob
  recovery or cross-process serving-drain authority.
  Successful HTTP run creation and transition, immutable artifact publication
  and alias promotion emit `DATA_WRITE`; tombstone and physical purge emit
  `DATA_DELETE`.
  Audit records contain tenant, actor, immutable   operation identity, outcome and
  request correlation ID when tracing is available. Unchanged and failed
  operations are not duplicated into lifecycle audit events. Audit availability
  does not make lifecycle deletion more durable.
  `GET /api/v1/ml/artifacts/{kind}/{model_id}/aliases/{alias}` resolves the
  alias to verified binary bytes and returns the immutable target version in
  `X-Themis-Artifact-Version`. `PUT` on that route requires JSON
  `{ "version": "...", "expected_version": "..." | null }`; `null` creates an
  absent alias, while a string performs compare-and-swap against the current
  version. A stale expectation returns 409; a missing target returns 404 and
  a tombstoned target returns 410. Alias records are tenant-scoped BaseEntities,
  and resolution does not fall back to another version. Publication accepts
  only trained `automl` and fitted `forecast` snapshots; unsupported kinds,
  malformed snapshots and untrained/metadata-only payloads return 422.
  Promotion and resolution reject incompatible stored legacy targets with 422.
  The API does not automatically activate the in-memory serving cache or
  enforce per-tenant storage quotas.
- Query masking processes serialized JSON object/array result rows as structured
  values before re-serializing them. Masked rows remain valid JSON strings and
  field-based masking applies within them; scalar rows retain their existing form.
- JWT authentication establishes a verified identity and optional tenant claim, not a collection grant. HTTP RAG requires an explicit matching policy for authenticated non-admin callers; an empty policy set denies this route. Configure policies using `THEMIS_POLICIES_PATH` or `config/policies.yaml|yml|json`; native collection grants match the validated user ID (or an explicitly configured subject wildcard), action `data.read`, and the exact collection resource (or an explicitly configured resource wildcard). The existing LLM route gate also requires an `llm` policy for `/api/v1/llm/` when policies are configured. The existing default-allow behavior remains for other policy callers. Other PolicyEngine callers retain prefix matching, and policies remain first-match-wins. OPA results are honored as configured, so external policy rules must enforce exact collection matching themselves.
- HTTP RAG's collection-policy requirement applies only when authentication is enabled. Existing auth-disabled mode treats policy checks as advisory, and authenticated `admin` bypasses policy checks by design. Tenant filtering remains independent of collection authorization.
- The HTTP RAG route carries user and tenant identity from its successful `requireAccess()` decision into retrieval; it does not revalidate the bearer token to construct retrieval context.
- `POST /api/v1/llm/aql/rag` invokes `LLMAQLHandler::executeRAG()` over a request-local `QueryEngine` composed from the server's live RocksDB and index managers. It accepts `query` (required string), `collection` (default `default`), `top_k` (default 5, range 1–1000), `max_tokens` (default 512, range 1–4096), and optional `similarity_threshold` (finite number), `vector_field` (1–256 bytes), `temperature` (finite 0–2), and `top_p` (finite 0–1). It does not accept caller-selected tenant or LoRA identity. The authenticated context and tenant come from the same successful access decision; the collection predicate and required `data:read` policy bind retrieval to that exact collection. A valid W3C `traceparent` is propagated to inference; malformed or absent trace context is ignored.
- The AQL-backed RAG endpoint returns `{text, retrieval_attempted, collection, top_k}` on success. Invalid JSON/options return 400, denied scope or collection policy returns 403, missing retrieval dependencies return 503, cooperative deadline expiry returns 504, and other retrieval/inference failures return 500. QueryEngine and inference calls may not be interrupted while blocked, so the deadline is cooperative.
- The optional Agent Skills host catalog is enabled only when the server starts with an absolute `THEMIS_AGENT_SKILLS_ROOT` path. `HttpServer` scans that operator-managed root once during construction; a configured non-absolute, invalid, or unreadable root aborts server startup, while an unset/empty value leaves the API unavailable. `GET /api/v1/llm/skills` returns authorized metadata only (`name`, `description`, `revision_sha256`). `POST /api/v1/llm/skills/load` accepts exactly `{ "name": "...", "revision_sha256": "<64 lowercase hex characters>" }` and returns the selected manifest instructions as untrusted text; there is no mutable “latest” selection, tool dispatch, script execution, retrieval or publication. Both requests require the existing `llm` access gate and an explicit policy grant: `llm.skill.list` on `/api/v1/llm/skills`, or `llm.skill.read` on `/api/v1/llm/skills/load/{name}`. The principal and optional tenant come only from the verified authorization result; request payloads cannot select identity. Invalid input returns 400, missing skill returns 404, stale/changed revision returns 409, denied policy returns 403, and unavailable catalog/files return 503. Root contents are trusted admission input and must be operator-controlled; new entries require restart to appear. The separate opt-in RAG handoff is described below; neither surface executes tools, scripts, or mutations.
- `POST /api/v1/llm/rag` optionally accepts the paired fields `skill_name` and `skill_revision_sha256`; both must be supplied as strings, the name must be a lowercase package slug, and the revision must be 64 lowercase hexadecimal characters. There is no “latest” lookup. A selected skill requires the existing `llm` gate, `llm.skill.read` on `/api/v1/llm/skills/load/{name}`, and `data.read` on the exact requested collection; non-admin callers need explicit grants. Native policy rules must match the exact skill resource; configured OPA rules must enforce the same exactness. The two authorization decisions must resolve to the same non-empty verified principal and non-empty tenant; skill guidance is disabled when either identity value is absent. The default `agent_skills_max_instruction_bytes` is 16 KiB; only one skill may be selected per request, and the existing RAG context/inference limits still apply. The verified skill body is appended as untrusted reference context and the response includes its name and pinned revision, not its contents. This route performs retrieval and generation only: it does not dispatch tools, run scripts, or mutate data. Invalid or unpaired fields return 400, denied policy or identity mismatch returns 403, missing skills return 404, stale/changed revisions return 409, and unavailable catalog files return 503. Authorization is evaluated for each request against the current policy-engine state; an already admitted in-flight request is not recalled. Static policy-file changes require the host's supported policy reload or restart to take effect; package additions likewise require restart, while a changed or removed pinned package fails its next load. The existing RAG deadline is cooperative and does not guarantee cancellation of synchronous inference.
- `POST /vector/search` applies the server-configured `request_timeout_ms` (live value; `0` disables the timeout and leaves the search unbounded) as a cooperative deadline starting at handler dispatch, via `VectorApiHandler::handleSearch(req, RequestContext)` and `VectorIndexManager::searchKnn(..., context, &stop_reason)`. A stop returns 504 with no results; partial output is discarded, and result slicing/serialization is polled. Caller-supplied timeout headers or body fields are never trusted. Existing validation/auth/policy statuses are unchanged. The deadline and session peer-disconnect probe are cooperative: cache/storage scans poll, but synchronous ANN backend calls are checkpoint-only. When the peer closure is observed, the server suppresses the response write.
- `POST /vector/index/save` rejects scoped indexes with HTTP 500 (`scoped snapshots are unsupported`); `/vector/index/load` rejects with HTTP 500 (`scoped snapshot restore is unsupported`). Neither claims persistence success. `POST /vector/index/incremental-reindex` rejects scoped indexes with HTTP 500 (`scoped incremental reindex is not supported; use rebuildFromStorage for verified recovery`) without mutation. Generation-bound ANN snapshots and incremental scoped recovery remain unsupported and are not production-readiness evidence.
- `POST /api/v1/vector-index/{name}/rope/search` applies the live server-configured `request_timeout_ms` (`0` means unbounded) and connection peer-disconnect context to positional RoPE search. Request bodies over 2,000,000 bytes return HTTP 413; JSON decoding is checkpoint-only within that bound. Query-vector iteration polls while reading large arrays; the request context reaches `VectorIndexManager::searchWithRotation` and request-aware KNN. Observed cancellation/deadline returns HTTP 504 without partial results. The positional rotation and synchronous ANN calls remain checkpoint-only, while cooperative KNN scans poll; an observed peer closure suppresses the response write.
- RoPE add, relational-add and batch-add handlers use the shared global
  `VectorIndexManager` after their scope checks. They do not resolve a
  tenant/collection-scoped manager or establish a collection authorization
  boundary; a route-level scope check alone does not provide tenant isolation.
- `POST /api/v1/tensor/index/add` and `POST /api/v1/tensor/index/search` operate on indexes declared under `tensor_index.indexes` at server startup. Both require `collection`, `field` and a `vector` of exactly the configured dimension with finite float32 values; add also requires an int64 `id`, while search accepts `top_k` from 1 to 1000 (default 10). The tenant is taken from the authenticated identity, or from the server's configured `entity_tenant_id` when the identity has no tenant; caller-supplied `tenant_id` is rejected. Authenticated non-admin requests require `data:write`/`data:read` plus an explicit collection policy for `data.write`/`data.read`. Add returns 201 on success and 409 when the index rejects an insertion; search returns `{results:[{id,distance,tt_norm}],count}`. Invalid input returns 400, tenant mismatch or missing tenant scope returns 403, an undeclared scope returns 404, and an unattached manager returns 503. Index mutations remain in memory until the host's clean-shutdown `flushAll()` writes the route-specific snapshot; this is not per-write or power-loss durability.
- `POST /search/fulltext` applies the same server-configured `request_timeout_ms` (live value; `0` disables the timeout) as a cooperative deadline beginning at handler dispatch. Before checking index metadata or scanning postings, the content handler requires either explicit trusted single-tenant mode with authentication disabled, or a provider-verified `data:read` principal whose nonempty tenant exactly matches the configured database tenant plus an exact `PolicyEngine` allow for action `read` and resource `collection:<table>`. Missing auth is HTTP 401; missing/invalid scope, tenant mismatch, missing policy provider, and collection denial are fail-closed non-success outcomes. Request headers and JSON cannot select or replace the verified tenant, and admin has no implicit collection bypass. The request context reaches BM25 prefix scans and candidate/ranking loops; an observed stop returns HTTP 504 with no partial results. A valid search with no matching tokens/results remains HTTP 200 with `count: 0`; a missing full-text index remains HTTP 400 and is not reported as an empty result. The response still contains matching primary keys and scores only. Synchronous RocksDB reads and sorting are checkpoint-only. The session peer-disconnect probe reaches these poll sites; an observed disconnect suppresses response writing.
- `POST /search/fusion` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to its text and vector stages and the fusion/materialization loops. BM25 and request-aware KNN stop outcomes become HTTP 504 with no partial fusion response; valid no-match input remains HTTP 200 with `count: 0`. Synchronous RocksDB reads, ANN calls, and sorting are checkpoint-only. The session peer-disconnect probe is observed only at cooperative poll sites; an observed disconnect suppresses response writing.
- `POST /search/hybrid` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to base vector retrieval, graph expansion, result filtering, and response construction. An observed deadline/cancellation returns HTTP 504 without partial results; a valid no-match result remains HTTP 200 with `count: 0`. The legacy `ContentManager` behavior also maps an unavailable/uninitialized vector index, a missing text processor, or a base KNN status error to an empty result (HTTP 200); this degraded fallback is not evidence of a successful indexed search. The built-in `TextProcessor` fallback polls during tokenization/embedding; injected callbacks, vector ANN calls, graph neighbor/Dijkstra reads, whitelist scans, and sorting are checkpoint-only. The session peer-disconnect probe is observed at cooperative poll sites, and the response write is suppressed after disconnect.
- `POST /query` is a structured collection query with required string `table`.
  It accepts string equality `predicates`, optional string `range` bounds,
  `order_by` with `column`, `desc` and `limit`, and
  `return=entities|keys|count`. `optimize=true` is the default. Optimized
  execution copies the complete `ConjunctiveQuery` and changes only the
  equality-predicate order, so equality-plus-range, range-only, ordering,
  direction and limit are identical across all three return shapes. Invalid
  combinations and unavailable indexes return explicit errors; optimized paths
  do not silently fall back to an equality-only result set.
- `POST /query` receives the live server-configured `request_timeout_ms` (`0` means unbounded) and the connection peer-disconnect probe. An observed server deadline/cancellation returns HTTP 504 and discards results; the existing body `timeout_ms` is a stricter per-query bound and retains HTTP 408 when it expires first. The explicitly enabled `allow_full_scan` path polls the storage scan and discards partial results. Indexed execution and synchronous storage/index operations are checked at stage boundaries and can overrun until they return; they are not described as interruptible.
- `POST /query/aql` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to AQL full-text scans, structural key-list intersection, score lookups, full-text result hydration, non-full-text `allow_full_scan` fallback collection/filtering, range-aware key processing/entity hydration, optimized equality plan checkpoints/key intersection/entity hydration. The request-aware full-scan fallback and optimized equality path process rows sequentially, poll cooperatively, and discard partial results on stop. Equality-plan selection checks cancellation before and after each index estimate, statistics access, sorting, cost-advice stage, and metrics emission; each individual estimate, sorting operation, statistics/cost operation, and metrics call remains synchronous. `allow_full_scan` does not bypass the indexed `FULLTEXT()` predicate. Structural equality/range index reads and sorting are checked at stage boundaries; the synchronous index operations themselves remain non-interruptible. An observed server deadline/cancellation returns HTTP 504 and discards partial results; the existing body `timeout_ms` remains an additional limit and continues to return HTTP 408 when it expires first. Caller-provided limits cannot extend the server deadline. AQL parsing, non-optimized indexed execution, result sorting, serialization, and synchronous storage/index calls remain checkpoint-only; the session peer-disconnect probe is observed at cooperative poll sites, and response writing is suppressed after disconnect.
- Authenticated HTTP single-`FOR` AQL supports read-only
  `AUTOML_PREDICT(model_id, immutable_version, numeric_features_object)` in a
  `LET` expression. Before execution, the handler requires
  `analytics:artifacts:read` and verifies that the token tenant matches the
  configured database tenant and the AQL collection authorization context.
  `model_id` and `immutable_version` must be string literals, with one
  immutable identity per query; tenant is never accepted from query text.
  Calls outside `LET` expressions are rejected. The handler reads only the exact
  `{tenant, "automl", model_id, immutable_version}` identity from the canonical
  BaseEntity-backed `ModelArtifactStore`; the store verifies payload size and
  SHA-256 before `AutoMLModel::deserialize()` and `predictOneStrict()`. The
  input object must exactly match the deserialized version's raw feature names;
  finite numeric values only, no extra or missing keys. Polynomial columns are
  computed internally by position, even when their labels coincide with raw
  names. Duplicate or empty raw names, inconsistent polynomial names, duplicate
  LET object literal keys, non-finite expanded/scaled values and non-finite
  regression predictions fail closed. Already materialized objects expose only
  surviving keys; semantic feature compatibility remains
  the caller's responsibility. One verified
  model is held for the request only. Artifact bytes are capped at 10 MiB, and
  HTTP query input remains bounded by the configured request-body limit. There
  is no latest-version fallback, alias mutation,
  training, upload, deletion, or MCP exposure. The per-request provider is
  passed to `executeJoin()` for this HTTP request; direct engine consumers get no
  implicit authentication or artifact authorization.
  HTTP inference is unavailable unless `server.aql_full_scan_entry_limit` is
  configured above zero; `executeJoin()` enforces that configured entry budget
  on the single-FOR scan before evaluating any per-row inference.
  An absent exact version returns 404, a tombstone returns 410, and corrupt or
  unavailable storage returns 500. Invalid per-row features fail the entire
  inference query and discard all results; the handler never returns a
  success-shaped partial result after a failed prediction.
- On the standard single-FOR, non-full-text `allow_full_scan` path, a checked
  prefix-iterator storage failure returns HTTP 500 with no result rows; its
  internal RocksDB details are logged, not sent in the response. Observed
  cancellation and deadlines retain their timeout responses. Entity point
  reads and MVCC/transaction reads return storage failure responses (503/5xx,
  as applicable) rather than 404; 404 remains reserved for confirmed absence.
- MVCC `GET /api/v1/mvcc/keys/{key}`, timestamped reads, and
  `GET /api/v1/mvcc/keys/{key}/versions` preserve typed storage failures.
  Point reads return 404 only for confirmed missing versions. Storage timeout
  returns 504; unavailable, closed, cancelled or I/O failure returns 503; and
  corruption or other internal storage failure returns 500. Error bodies contain
  no backend status text, and version-list scans return an empty list only for a
  successful scan with no versions and never publish partial success.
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

### HTTP `POST /index/create` contract

The route is guarded by the `index:write` scope and uses one canonical payload:
`table`, `column` or `columns`, and `type`. `field` and undeclared properties
are rejected; there is no compatibility alias. A missing `type` defaults to
`regular` for `column` requests and `composite` for `columns` requests.
`regular`, `hash`, `range`, `sparse`, `geo`, `ttl`, `fulltext` and `partial`
use `column`; `composite` requires at least two `columns`. The handler rejects
type/shape and type/option mismatches before calling the manager:

- `unique`: regular, hash, sparse, partial and composite only;
- `ttl_seconds`: required for TTL only;
- `predicate`: required for partial only;
- `config`: full-text only.

The schema and handler both reject unknown types before mutation. Full-text
configuration is carried in `config`. Registered live-ingress tests cover the
canonical schema, exact specialized dispatch, unknown types, incompatible
options and backend create failures.

The handler calls `SecondaryIndexManager` directly rather than the separate
`IndexManager` facade/adapter path. Successful publication is HTTP 200.
Manager `InProgress`, `Unsupported` and `Failure` outcomes are HTTP 409, 501
and 503 respectively; malformed requests are HTTP 400. The route scope still
does not authorize the caller-selected table/tenant resource. Resource
authorization remains a separate requirement before any table scan or index
mutation; see the [server roadmap](ROADMAP.md) and
[index lifecycle contract](../index/ARCHITECTURE.md#secondary-index-lifecycle-boundary).

### HTTP index drop and rebuild outcomes

`POST /index/drop` dispatches to the manager method matching the exact
requested type. Regular and hash use the regular index, while range, sparse,
geo, TTL, full-text, partial and composite use their type-specific drop
operations. It uses the same `table` plus `column`/`columns` shape as create.
Unknown types, shape mismatches and the `field` alias are rejected before
mutation. Manager outcomes use the same 409/501/503 mapping as create rather
than being mislabeled as request validation errors. Focused live-ingress
coverage verifies create/drop visibility for every supported HTTP type and a
closed-storage drop failure.

`POST /index/rebuild` dispatches to `IndexApiHandler::handleRebuild()`. It
always uses `SecondaryIndexManager::rebuildIndexOnline()`; accepting the
legacy `online` input does not select the older, non-atomic
`rebuildIndex()` path. The request requires `table` and `column`, and
`throttle_us` remains an optional build throttle.

The response always carries an explicit `outcome`:

| Manager outcome | HTTP | JSON `outcome` |
| --- | --- | --- |
| completed | 200 | `success` |
| writer/rebuild gate busy | 409 | `in_progress` |
| no matching index | 501 | `unsupported` |
| metadata, scan, write, cancellation or publication failure | 500 | `failure` |

Only `success` is success-shaped (`"success": true` with post-build counts).
All other outcomes use `"success": false` and a message. Atomic shadow
publication retains the live generation until commit. HTTP does not expose the
C++ progress callback; its real-ingress test source covers all four outcomes. The
route-level `index:write` scope is not a resource authorization decision for
rebuild. The four outcomes and their real-ingress test source are
implemented; execution and restart/concurrent-writer acceptance remain
roadmap gates.

### Index DDL provider boundary across transports

The HTTP and RPC routes do not implement the same index operation. HTTP
`IndexApiHandler` calls `SecondaryIndexManager` directly. `McpServer`'s local
`create_index`/`drop_index` handlers also call a `SecondaryIndexManager` and
dispatch specialized types, but `HttpServer` unregisters those two tools
before exposing the network MCP registry; handler registration alone is not
network capability evidence. RPC `create_index` stores JSON under
`_idx_meta:<collection>:<index_name>`, `drop_index` deletes that metadata, and
`get_index_operations` scans the same prefix. Those handlers do not call
`SecondaryIndexManager`, so an RPC success means the descriptor was stored,
not that a queryable index was created or dropped. The generic `IndexManager`
facade is another separate path; see the
[index adapter boundary](../index/ARCHITECTURE.md#generic-indexmanager-adapter-boundary).

The HTTP `IndexApiHandler` and `QueryApiHandler` receive the same
`HttpServer::secondary_index_`; AQL equality predicates can use that manager's
`scanKeysEqual()` path. When network MCP is enabled, `HttpServer` attaches its
same `RocksDBWrapper` to `McpServer`, which constructs a separate
`SecondaryIndexManager` and `QueryEngine`. The managers therefore share
persisted index state and the wrapper-owned metadata cache, but are not the
same manager instance. DDL invalidates that cache. The MCP AQL tool uses its
own engine; the network registry removes the MCP DDL tools, so their local
registration is not evidence that network clients can create or drop indexes.

The `ThemisRPCService` JSON-RPC helper does not use that index path:
`handleQueryInternal()` scans the collection prefix with `newSafeIterator()`
and applies JSON equality filters; `search` and `paginated_query` also iterate
storage directly. These are collection scans, not indexed `QueryEngine`
execution. Its AQL-only request currently returns success with an empty result
and an explanatory note instead of executing AQL. These statements describe
the helper implementation only: no production host registration/call site was
found. They must not be treated as evidence of a live network query consumer
or index visibility.

The host gRPC path is separate. `main_server` registers
`ThemisDBGrpcService` when gRPC is enabled, but constructs it with only the
database and transaction manager. It does not supply an `IQueryEngine`;
`ExecuteAQL` and `StreamAQL` return `UNIMPLEMENTED` when that engine is absent.
The listener's TLS/mTLS credentials are transport controls, not collection
authorization. Direct service tests do not establish host-level resource policy
or real-RocksDB cross-route query behavior.

The server roadmap tracks the required transport contract and real-RocksDB
parity evidence. Until that work is complete, do not treat successful
create/list/drop responses from different transports as equivalent lifecycle
state.

### JSON RPC collection metadata authorization

The `get_collection_metadata` dispatch path retains the `rpc:read` route gate
and additionally resolves the exact `collection` before creating a storage
iterator. It requires an enabled `AuthMiddleware`, one bearer credential, a
verified identity with a nonempty tenant, a configured tenant policy provider,
and an exact `PolicyEngine` tenant/collection `read` grant. An optional request
`tenant_id` must equal the provider-verified configured database tenant;
caller-supplied identity is never substituted for the credential tenant.
Wildcard or broad administrator metadata grants do not satisfy this decision.

Absent or disabled authentication, an unavailable tenant policy provider, and
an unavailable collection metadata provider are reported as
`SERVICE_UNAVAILABLE`. Missing or invalid credentials are
`AUTHENTICATION_FAILED`; missing `rpc:read`, verified-tenant mismatch, and a
missing exact collection grant are `AUTHORIZATION_FAILED`. Missing or invalid
collection input remains `INVALID_PARAMETERS`. Every denial/unavailability
branch occurs before the collection document and index-metadata scans.

This contract describes `ThemisRPCService::dispatch`; no production JSON RPC
listener binding is established by the service source or direct tests.

## Auth-disabled startup and query authorization

An HTTP listener with no configured authentication provider fails closed when
bound to a non-loopback address. Loopback listeners may use unauthenticated
development mode. An explicit `THEMIS_ALLOW_UNAUTHENTICATED=true` opt-in also
permits unauthenticated operation for development; it is not a safe
multi-tenant or public-listener mode.

Authenticated non-loopback HTTP listeners require TLS or
`THEMIS_TRUSTED_PROXY=true` with a verified trusted-proxy topology. These
checks do not replace application authorization.

`POST /query` and `POST /query/aql` resolve collection/table names before
query execution. For authenticated requests, the resolved tenant must match
the configured database tenant and the exact `collection:<table>` policy must
allow `read`. AQL joins are checked for each resolved `FOR` collection before
the query path executes. Authentication-disabled direct construction remains
available only through the explicit trusted-single-tenant mode; it provides no
multi-tenant or collection isolation.

## SAGA audit batch API

SAGA audit HTTP behavior is a plugin boundary. The public
`plugins::ISagaAuditProvider` contract is versioned in
`include/plugins/saga_audit_provider.h`; a host registers one implementation in
`HttpServer::Config::saga_audit_provider` before listener publication. The
provider owns its logger, persisted format, integrity checks, signing, handler,
producer semantics, synchronization and lifecycle. `HttpServer` does not
construct, load, emulate, or fall back to an in-tree SAGA implementation.
No external SAGA plugin repository or implementation is provisioned in this
workspace. Production composition therefore leaves the provider absent and the
routes fail explicitly with HTTP 503 until the external dependency is supplied.

| Method and path | Handler | Access gate | Current response behavior |
|---|---|---|---|
| `GET /api/saga/batches` | `ISagaAuditProvider::listBatches()` | `audit:read` | Exact provider status/body |
| `GET /api/saga/batches/{id}` | `ISagaAuditProvider::getBatchDetail()` | `audit:read` | Exact provider status/body |
| `POST /api/saga/batches/{id}/verify` | `ISagaAuditProvider::verifyBatch()` | `audit:read` | Exact provider status/body |
| `POST /api/saga/flush` | `ISagaAuditProvider::flushCurrentBatch()` | `admin` | Exact provider status/body |

The host rejects absent or unsupported-contract providers, informational or
redirect statuses, 204/205, invalid or empty/non-object JSON bodies, 4xx/5xx
responses without an `error`, and error-shaped 2xx responses. Provider exceptions
(including non-standard exceptions) and contract violations deterministically
return 502; absent or unsupported providers return 503. The external
plugin contract requires distinct JSON/status outcomes for empty history,
unavailable history/data, missing batches, malformed metadata, hash/signature
integrity failure, and persistence/flush failure. These persistence semantics
cannot be implemented or claimed in this repository until the external plugin is
provisioned. `audit:read` and `admin` remain enforced by `requireAccess()` before
provider admission. The focused live route test exercises only the host boundary
with a test-local provider; it is not evidence for an external implementation.
See [`SVR-SAGA-AUDIT-01`](ROADMAP.md#in-progress).
On 2026-12-31, the isolated Windows Debug target
`module_server_test_saga_audit_http_focused` built with
`THEMIS_PLUGIN_SCRAPER=OFF`, and
`test_saga_audit_http_server_FocusedTests` passed 5/5 live HTTP boundary cases,
including rejected 1xx/204/304/status-body mismatches and deterministic
provider-exception mapping to 502.
This validates host admission, authorization and status publication only; it
does not qualify an external SAGA plugin.

## Time-series query HTTP contract

`POST /ts/query` and `POST /ts/aggregate` inherit the live
`request_timeout_ms` setting and the HTTP connection's cooperative
cancellation probe. A stopped request discards partial data and maps
cancellation to HTTP 499 and deadline expiry to HTTP 408. The handlers use
`TSStore::queryStrict()` and `TSStore::aggregateStrict()`; malformed matching
raw JSON or Gorilla chunks therefore return HTTP 500 instead of a partial
success. Storage availability/transaction failures return 503, storage
timeouts return 504, and query resource exhaustion returns 413. Error bodies
include the numeric `error_code`. Strict aggregation scans raw source records
because the legacy aggregate optimizer's existence probe cannot carry
`RequestContext`; request-aware optimizer use is explicitly rejected rather
than falling back to an unbounded alternative. Cancellation and deadline
checks are cooperative around synchronous RocksDB and decode work.

## Validation references

Use `tests/server/test_api_gateway.cpp`, `test_server_contract_hardening_focused.cpp`, and `tests/server/test_rag_collection_policy.cpp` for the HTTP RAG auth, tenant-isolation, and AQL-backed route contract.

See `IMPLEMENTATION.md` for source mapping and `MODULE_GUIDE.md` for maintainer workflow.
