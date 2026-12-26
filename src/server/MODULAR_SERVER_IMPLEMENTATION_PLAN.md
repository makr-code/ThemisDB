---
Author: "ThemisDB Contributors"
Created: "2026-11-30"
Last Updated: "2026-12-25"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "ROADMAP.md"
  - "ARCHITECTURE.md"
  - "../api/ROADMAP.md"
  - "../../ROADMAP.md"
  - "../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md"
---

Exact model backend not verifiable from final document text alone.

# Modular server and provider/consumer implementation plan

**Status:** proposal; no server modularization or performance improvement is
claimed by this document. The [server roadmap](ROADMAP.md) owns the server
task and the [API roadmap](../api/ROADMAP.md) owns transport work. Release
status remains governed by the [root roadmap](../../ROADMAP.md). Proposed
implementation target: v3.0.0, contingent on the gates below, not a release
commitment.

## Scope and principles

Modules provide domain operations or events and consume the contracts they
need. The same module or object may be both provider and consumer. HTTP, MCP,
RPC/gRPC and wire servers are modules with the same roles: each consumes
explicitly selected domain operations and provides its own protocol and
connection services to clients. A server is not a privileged superclass of
domain modules. Each transport owns protocol parsing, serialization,
registration and edge policy, not the domain implementation. Compose
dependencies directly at startup; do not make modules inherit a server, call
another transport internally, or add an adapter for every method. Use a small
interface only where an actual ownership, testing or substitution boundary
justifies it.

Do not introduce a universal provider base class, result envelope, service
locator, data bus, manager/factory cascade, dynamic plugin requirement or
automatic exposure of public C++ methods. Existing public URLs, tool names,
protocol results and access policies are compatibility constraints, not proof
that different protocols currently have the same permissions or response shape.
The [module documentation contract](../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md#provider-and-consumer-boundaries)
defines the reusable documentation standard.

## Extension and trust boundaries — proposed

The rules apply to statically linked modules, dynamically loaded plugins and
transport servers. Dynamic loading is optional: signing is an artifact-admission
control, not a requirement to turn every module into a DLL. A statically linked
module is governed through its build/release provenance and host configuration;
do not claim a per-module runtime signature check.

```text
operator/build -> artifact provenance, edition and activation policy
                         |
              approved module/plugin -> typed domain operation
                                           ^
client -> HTTP / MCP / RPC / wire server --+
          authenticates caller, authorizes operation/resource,
          propagates trusted context and maps protocol response
```

The host composes providers and consumers, owns dependencies and controls
their lifecycle. A plugin may provide an operation, consume other contracts,
or host a protocol. Its admission, initialization or capability declaration
never automatically publishes a route, tool or RPC method. Explicit
per-transport approval and the corresponding security checks are independent
of artifact admission. The host applies edition/license and operational policy
to **every supported activation path**, including name/manifest, direct path,
OCI, bundle, WASM callbacks, the separate core concern-adapter loader and
ingestion workflow-step loading; the actual current paths do not yet implement
one uniform policy. Do not bypass these gates by using a different loader.

Artifact admission must bind approved publisher identity and provenance to
the exact binary and relevant manifest, validate integrity, ABI/version and
dependencies, and check approved trust anchors and revocation according to an
owner-approved policy. Verify platform-specific loader and transitive shared
library behavior and protect artifact directories/cache against replacement
between verification and loading. A hash, a self-declared issuer, a signed
manifest without binary binding, or a successful registry download alone is
not publisher authorization. Define pin provisioning, rotation, revocation,
invalid configuration and failure evidence before deployment; absent required
trust evidence must deny activation. This is a target, not a claim that every
current loader enforces it.

After admission, the host enforces which operations are published and checks
the authenticated caller, tenant, resource, action and current policy at each
invocation, including delayed approvals and reauthorization after revocation.
Client input cannot nominate its own trusted principal or capabilities.
Protocol-specific authentication and error mapping remain at each edge; no
transport may grant access merely because another one does. Audit events must
identify artifact/activation and operation decisions without secrets; durable
sink ownership, retention and behavior on sink failure require an approved
operational contract.

**Isolation:** A native in-process DLL executes with host-process privileges.
Signatures, frozen capability metadata, host interfaces and per-call checks do
not confine malicious native code that bypasses those interfaces. Restrict
in-process native modules to explicitly trusted deployment policy; execute
less-trusted native plugins in a separately isolated process with authenticated,
bounded IPC and OS-enforced permissions, or use an appropriately configured,
verified capability-limited WASM runtime. The actual isolation mechanism,
resource ceilings and migration policy require human architecture/security
approval; existing optional sandboxes do not establish this boundary.
Specify ownership, cancellation, timeout, bounded queues and shutdown before
unload; stop admission, drain or cancel in-flight calls and callbacks, then
destroy instances before releasing their library. Failure or timeout must be
observable, and unload must not be presented as containment of already
compromised native code.

The current path distinctions and concrete implementation gates belong to
[plugin architecture](../plugins/ARCHITECTURE.md),
[plugin roadmap](../plugins/ROADMAP.md) and
[module-loader roadmap](../themis/ROADMAP.md). No private implementation or
credential belongs in Community/Minimal packaging or documentation.

### Current HTTP module-admin binding

`main_server.cpp` creates a `HotReloadManager` and registers modules loaded
from the startup directory, but only injects `ModuleLoader` into `HttpServer`.
That injection occurs in HTTP-enabled builds regardless of `modules.directory`:
the setting gates startup directory scanning, not the manual load-route
dispatch. The load route accepts a caller-supplied path and calls
`ModuleLoader::loadModule` subject to its admin check and verifier policy. The
host log that says dynamic plugin loading is disabled without a directory
therefore does not describe route availability; a successful load is not
established by that dispatch. The HTTP admin routes call
`ModuleLoader::loadModule` and `ModuleLoader::unloadModule` directly; they
expose no reload operation, and modules loaded by those routes are not
registered with the startup manager. The host comment describes this as
zero-downtime swapping, but the current
`HotReloadManager::reloadModule` unloads the old and temporary modules before
the final canonical load and only attempts best-effort restoration if that
load fails. This is a source-derived host-wiring and availability-contract
gap, not evidence that the route is exposed in a deployed service. Track the
explicit enablement decision, lifecycle contract and configured-ingress tests in
[SVR-EXT-01](ROADMAP.md#in-progress); see the [base architecture](../base/ARCHITECTURE.md)
for the manager's implementation boundary.

### Current HTTP JSONL exporter binding

The HTTP route is wired to `ExportApiHandler`, which calls
`plugins::PluginManager::instance().loadPlugin("jsonl_llm_exporter")`. The
plugin manager looks up an existing manifest entry; its separate discovery
operation is `scanPluginDirectory`. No scan or auto-load of this manager was
found in the `main_server.cpp` composition, while
`plugins/exporters/jsonl_llm/plugin.json` declares `auto_load: false`.
Consequently, the route's presence does not establish that the manager can
resolve the exporter at request time. Separately, `HttpServer` constructs the
handler with storage/index dependencies and installs the audit logger, but
does not install an export policy engine: the server owns
`themis::PolicyEngine`, while the handler expects
`themis::governance::PolicyEngine`. The handler takes `requesting_user` from
the request body, and its optional exporter guard runs only after it has
materialized records from `scanAll`; the admin-token check does not establish
per-collection authorization before that scan. This native plugin path is
distinct from the `themis::modules::ModuleLoader` admin endpoints and the
export-format factory registry. The source-derived bootstrap and
configured-ingress tests are tracked in [SVR-EXT-02](ROADMAP.md#in-progress);
trusted identity, policy-provider binding and pre-scan authorization belong
to the [exporter follow-up](../exporters/ROADMAP.md#provider-consumer-follow-up-proposed),
while exporter completion and publication errors remain tracked separately
by [EX-PUBLISH-2](../exporters/ROADMAP.md).

### Current MCP plugin/model management publication

When enabled, `HttpServer` creates `McpServer`, attaches the database and
starts it; `McpServer::start` registers the default tool set. The inspected
default registrations do not include plugin list/load/unload or LLM model
list/status tools. `McpServer::attachOrchestrator` is optional and registers
only `llm_orchestrate` and `llm_list_modes`; no in-tree host call site was
found. The roadmap's stated `LLMPluginManager` backend is not part of this MCP
composition, and its cited test file is absent. Before publishing these
operations, define whether they manage native plugins, server modules or LLM
models, then bind each to its actual provider and authorization contract.
Track the required implementation and configured-ingress tests in
[SVR-MCP-EXT-01](ROADMAP.md#mid-term-6-12-months).

### Current MCP operations and monitoring publication

The inspected `McpServer::registerDefaultTools()` does not register
`health_check`, `metrics_snapshot`, `shard_status`, `compaction_trigger` or
`connection_pool_status`. `MonitoringApiHandler`, `HealthErrorService` and
`ShardRepairApiHandler` are separate server surfaces; when HTTP auth is
enabled, the shard-repair handler is dispatched through HTTP admin routes and
applies `admin:sharding:read` to health and `admin:sharding:write` to
mutations.
These components do not establish an MCP provider, generic scope mapping,
or a compaction/connection-pool capability. The cited operations test file
is absent. Record the owner, trusted identity, authorization, error and
timeout contracts before adding registrations, and test them through the
configured MCP ingress. Track this work in
[SVR-MCP-OPS-01](ROADMAP.md#mid-term-6-12-months) and the
[MCP extension plan](../../docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md).

### Current MCP update and backup publication

The default MCP tool set contains none of the proposed update or backup
operations. `UpdateApiHandler` serves HTTP status/check/configuration routes
through `utils::UpdateChecker`; it does not implement pending-migration
listing, migration apply or rollback. The `themis::updates` module has
lifecycle APIs, but its roadmap identifies missing universal operator and
deployment-wide authorization contracts. Keep those operations separate
from backup lifecycle and bind each to an explicit module-owned capability.

Storage `BackupManager` and sharding `CloudBackupCoordinator` are real source
surfaces, not proof of safe MCP restore: storage still tracks non-atomic
restore cutover and incomplete chain/integrity guarantees, and cloud restore
can report success without applying restored state. Require the storage and
sharding recovery gates before publication. A confirmation token must be
bound to trusted principal, backup and operation, and does not replace
authorization. The cited MCP update test file is absent. Track these separate
gaps in [SVR-MCP-UPD-01 and SVR-MCP-BKP-01](ROADMAP.md#mid-term-6-12-months) and the
[MCP extension plan](../../docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md).

### Current MCP security and audit publication

The default MCP set contains none of the proposed audit/security tools.
[`AuditApiHandler`](audit_api_handler.cpp) reads and filters audit logs, but
receives no caller identity. The
[`handleAuditQuery` HTTP route](http_server.cpp) requires `audit:read` when
auth is enabled and passes
through a request-supplied `user` filter; the handler returns old/new values,
IP, session and error fields. It reads and sorts the full log before paging,
returns empty data when the log file is absent and skips malformed records.
It therefore does not establish current-caller RBAC filtering, a minimized
response, bounded paging or an explicit completeness outcome. [`AuthMiddleware`](../../include/server/auth_middleware.h) validation and
scope APIs are not automatically available inside MCP tool handlers, whose
arguments are JSON only. Define trusted principal
propagation, per-operation authorization, audit-field allowlisting and safe
token-validation semantics before publication. `security_scan_status` has no
identified provider, and the cited MCP audit test file is absent. Track this work in
[SVR-MCP-SEC-01](ROADMAP.md#mid-term-6-12-months) and the
[MCP extension plan](../../docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md).

### Current MCP graph-tool behavior

The default set registers `kg_neighbours` and `kg_shortest_path`; the graph
module explicitly contributes `kg_node_properties`, and the planned
`kg_subgraph` has no registration or handler. The traversal handlers compose
AQL strings and execute them through the attached host engine directly.
`kg_neighbours` truncates while mapping that returned result, not before query
execution. The
`kg_shortest_path` query is unbounded; `max_hops` is checked only for negative
input and later affects `found`, without suppressing an over-limit path.
Neither setting establishes a backend work or memory bound. They remain
transport-local traversal paths rather than typed graph operation providers
and are intentionally outside the canonical read-query endpoint migration.

`test_mcp_kg_tools.cpp` has three missing-argument/no-database cases.
`AttachedQueryEngineRetainsGraphBackend` in
[`test_mcp_graph_query.cpp`](../../tests/server/test_mcp_graph_query.cpp)
covers host-engine retention, absence of a local public `query` handler,
invalid graph-tool inputs and negative `max_hops`; it does not assert a
successful graph-tool result mapping or positive execution limits.
`kg_node_properties` is covered separately in the
[entity-read inventory](#entity-read-inventory) and calls only the canonical
tenant entity service.
Track graph-provider, actual work-bound and ingress acceptance in
[SVR-MCP-GRAPH-01](ROADMAP.md#short-term-3-6-months).

### Current MCP vector and RAG behavior

The four Group 2 tools are registered, but the default handlers do not provide
a successful retrieval path. `toolSemanticSearch` embeds the query but its bind-variable-dependent AQL path
returns the explicit `BIND_VARIABLES_UNSUPPORTED` outcome. Without
`THEMIS_ENABLE_LLM`, semantic search fails earlier
because no embedding backend is available. `toolHybridSearch` and
`toolRagRetrieve` call semantic search first and propagate that failure.
Batch B5 replaces this local ownership: `main_server` creates the host
`QueryEngine` and `HttpServer::Config` passes the exact identity into MCP.
Batch B6 publishes only the canonical `query` tool through the query-owned
`QueryReadOperation` and endpoint; `McpServer` retains no public `toolQuery`
registration or generic query authorizer. The operation, not transport state,
owns parsing, exact collection policy, read-only/bound checks and execution.
The remaining traversal/vector/RAG handlers stay outside that migration and
retain their separate, explicitly incomplete contracts.
The semantic AQL path still does not call an ANN provider. It also ignores `filter`, interpolates the
caller-supplied collection into AQL, reports returned rows after `LIMIT` as
`total_candidates_scanned`, and labels the embedding model `"default"`.

The hybrid lexical leg is substring `CONTAINS` with a fixed `bm25_score` of
`0.5`; it is not BM25, and the handler has no upper `top_k` clamp. RAG's
`rerank` option sorts by the same existing score, source output includes only
ID and collection, and the purported token limit uses a characters/4
estimate without validating `max_chunk_tokens`. `vector_index_list` delegates
to generic index metadata and emits `"ready"` without checking the actual
vector backend state.

The 19 Group 2 cases in `test_mcp_search_tools.cpp` exercise local argument
calculations and constructed JSON shapes, not MCP handlers. The direct search
test in `test_mcp_graph_query.cpp` checks errors when the database is
unavailable; it does not prove a successful search. See
[SVR-MCP-VECTOR-01](ROADMAP.md#short-term-3-6-months) for provider,
authorization, bounds and real-ingress acceptance.

### Current MCP schema-tool behavior

The Group 7 schema tools are split between explicit metadata contributions and
the remaining transport-local explain path. `schema_diff` is registered by
metadata over the exact host-owned `SchemaVersionManager`; the version manager
is internally synchronized for the shared HTTP/MCP ownership model. The
adapter preserves optional string version inputs, strictly parses positive
decimal values, resolves omissions to current and publishes the real manager
diff. Exact collection `READ_SCHEMA` and credential currentness are checked
before manager access. `SchemaDiffEngine` remains a separate schema-structure
comparison utility and is not a second history provider.
Batch B4 moved `schema_validate` into a metadata-owned operation and explicit
endpoint contribution. It reads the exact active table through the host-owned
canonical schema operation, requires collection-specific `READ_SCHEMA`, checks
required/nullability and supported declared JSON types, and returns an
explicit unsupported-type error for unknown declarations. Batch B10 replaces
the transport-local `explain_query` placeholder with a query-owned operation
and explicit endpoint over the exact host engine, policy, credential and tenant
providers. It shares strict query preparation with `QueryReadOperation`,
authorizes all collections before the sole AQL planner call, bounds input/plan
bytes, and exposes only pre/post stop checks around the non-interruptible
synchronous planner. The old schema/explain fixtures in
`test_mcp_search_tools.cpp` do not establish provider behavior; focused Batch
B4/B9/B10 operation, endpoint and real HTTP/WebSocket tests cover validation and
diff publication. Track the remaining explain provider wiring in
[SVR-MCP-SCHEMA-01](ROADMAP.md#short-term-3-6-months) and the
[MCP extension plan](../../docs/de/apis/MCP_TOOL_EXTENSION_PLAN.md).

### Current MCP tool-input validation

`registerTool` stores `input_schema`, and `handleToolsList` advertises it as
`inputSchema`; `handleToolsCall` retrieves only the handler and checks that
`arguments` is an object before invoking it. Omitted arguments become `{}`.
The advertised required fields, types, enums and bounds are not checked at
this shared boundary, so each handler's local checks determine behavior.
`McpRequestDispatchTest.ValidatesToolArgumentsBeforeInvokingHandler` only
proves that an array is rejected with an empty schema; the network test only
asserts that listed schemas have `"type": "object"`. The server roadmap tracks
schema/handler snapshotting, supported-dialect validation, consistent
invalid-params errors and handler-not-invoked tests in
[SVR-MCP-TOOL-01](ROADMAP.md#short-term-3-6-months).

### Current MCP query execution and output behavior

The explicit query-owned endpoint delegates to `QueryReadOperation` and
`McpServer` retains neither a public registration nor a generic `toolQuery`
handler. `HttpServer` composes the operation from the exact host engine and
policy owners plus the configured database tenant. The operation normalizes
language, transpiles SQL/Cypher, extracts every explicit collection, acquires
the exact read-policy fence, and calls the request-aware `executeAql()` with
one deadline and stop probe plus a fallback full-scan entry cap. AQL shapes
without a complete supported cooperative path are rejected before execution.
The operation validates row count and serialized result size before
publication and returns explicit failures rather than truncating success.
This result/output ceiling is not a peak-memory claim; the underlying
request-aware scan budget and the post-materialization publication limits have
separate contracts. Focused operation and real HTTP/WebSocket tests cover
those typed outcomes. See
[SVR-MCP-B6-01](ROADMAP.md#batch-b6-canonical-mcp-query-endpoint).

### Current MCP prompt argument behavior

Prompt argument schemas are registered as JSON-Schema objects.
`handlePromptsList` returns that object unchanged, but
`handleProtocolRequest` converts its properties to MCP prompt argument
descriptors. `McpServer::start` uses `handleRequest` for its stdio, SSE and
standalone WebSocket callbacks, whereas HTTP and HTTP-hosted WebSocket ingress
use `handleProtocolRequest`; prompt-list shape therefore varies by transport.
`handlePromptsGet` only checks object shape and does not validate required
arguments or declared types.

The default `simple_query` declares `limit` as an integer, but the protocol
argument descriptor exposes no type and prompt arguments are supplied as
strings. `promptSimpleQuery` reads `limit` as an integer, so a string value
fails instead of being parsed or rejected as a clear invalid argument.
`complex_query` and `entity_operation` handlers ignore all declared arguments.
The HTTP conversion test registers a custom prompt and does not check parity
with stdio or execution of the default prompt arguments. See
[SVR-MCP-PROMPT-01](ROADMAP.md#short-term-3-6-months) for the canonical
argument contract and ingress tests.

### Current MCP handshake and capability behavior

The `McpServer::start` transport callback dispatches through `handleRequest`.
That path's legacy `initialize` hardcodes protocol version `2024-11-05` and
sets tools/resources/prompts `listChanged` to false; its
`server/discover` capabilities are empty objects. The stateless
`handleProtocolRequest` path rejects `initialize`. HTTP `server/discover`
then adds all three `listChanged=true` flags after dispatch, while the
underlying standalone `server/discover` does not. These shapes are different
contracts, not evidence that every adapter supports the same handshake or
notification delivery. `test_mcp_network.cpp` verifies the HTTP flags, whereas
`MCPIntegrationTest.ServerInitialization` checks only that a capabilities
field exists. `MCPProtocolTest.ServerCapabilities` constructs a sample JSON
object and does not exercise server behavior.

The API specification's stdio/WebSocket initialize example does not explain
the stateless HTTP/hosted-WebSocket contract or adapter-specific capabilities.
See [SVR-MCP-CAP-01](ROADMAP.md#short-term-3-6-months): establish a supported
handshake/capability matrix, align protocol-version sources and claims with
actual notification delivery, add behavior tests for each ingress, and update
the API spec with provenance metadata.

### Current MCP registry-list behavior

`handleToolsList`, `handleResourcesList` and `handlePromptsList` ignore their
params and serialize every entry from the corresponding `unordered_map` under
`registry_mutex_`. None returns `nextCursor`, and the public registration APIs
have no configured registry-size limit. The current default resource and
prompt sets are small, but tools and all registry types can be extended at
runtime; large registries therefore increase response allocation and block
registration/unregistration for the duration of list construction. The
official MCP contract supports optional cursor pagination for these methods,
recommends stable cursors and advises `-32602` for invalid cursors. See
[SVR-MCP-PAGE-01](ROADMAP.md#short-term-3-6-months) for bounded pages,
concurrent-mutation semantics and scale tests.

### Current MCP resource behavior

The resource registry contains explicitly contributed schema/statistics
resources plus metadata and example resources. `resourceMetadata` publishes a hardcoded operation list including
raw entity/index operations that network MCP removes; the resource does not
reflect the effective public tool set. The API specification's example schema
and stats URIs (`themisdb://...`) also differ from the actual registered
`schema://database` and `stats://database` URIs.

Batch A removed `McpServer::resourceSchema`; metadata now contributes
`schema://database` through the canonical authorized operation. Unavailable
provider and denied outcomes are explicit error JSON. The generic
`handleResourcesRead` wrapper still carries handler JSON as successful MCP
resource content, so the inner status remains significant; existing tests may
not prove the new provider outcomes. See
[SVR-MCP-RES-01](ROADMAP.md#short-term-3-6-months) and the schema-authorization
entry in the server roadmap.

The HTTP `subscriptions/listen` path validates
`notifications.resourceSubscriptions` as a string array but drops it from the
accepted filter. Its stream emits `notifications/resources/list_changed` when
the registry revision changes; it does not publish per-resource content
updates, and `resources/subscribe` is not dispatched. Until that capability is
implemented, nonempty resource-subscription requests should fail explicitly
rather than appear accepted. A resource-only request currently receives an
empty-filter acknowledgment, reserves a stream slot and continues the 250 ms
revision poll without producing events. Reject unsupported and empty effective
filters before reserving capacity. Existing network coverage confirms the field
is omitted from the acknowledgment but does not verify a documented
unsupported-request response or that no slot is consumed.

## Source-backed starting point

- [`HttpServer`](http_server.cpp) constructs collaborators and uses a central
  route enum/dispatch. The entity handler also accesses storage and indexes
  directly; see [server architecture](ARCHITECTURE.md).
- [`McpServer`](mcp_server.cpp) retains centrally defaulted tools for unrelated
  slices. Batch B5 removes MCP-local graph/query construction; the exact
  host-owned query engine is injected, and database attachment constructs
  no longer constructs a `SecondaryIndexManager`; the host injects the shared
  manager. Batch B6 removes the local `query` registration/handler and moves
  its normalization, authorization, safety and bounded execution into the
  query-owned operation. Its current
  [`ToolHandler`](../../include/server/mcp_server.h) receives JSON arguments,
  not a verified principal or tenant. Its `stop()` does not join in-flight
  handlers.
- HTTP-hosted network MCP explicitly removes `put_entity`, `delete_entity`,
  `create_index`, `drop_index`, and `vector_index_list`. Canonical
  `get_entity` is an explicit host-service contribution instead of a
  transport-local default.
  Do not re-enable the mutation candidates
  while canonical operation and trusted tenant/collection authorization are
  absent. Standalone MCP is a separate exposure and must be inventoried too.
- [`IHttpHandler`](../../include/api/http_handler.h),
  [`APIGateway::registerHandler`](../../include/server/api_gateway.h), and
  [`RouteRegistry`](../../include/server/openapi_route_registry.h) are
  existing candidates for reuse. Their declarations or OpenAPI metadata do
  not prove they are installed in the production dispatch. Check actual
  wiring, semantics and ownership before choosing one. `RouteRegistry`
  currently replaces duplicate metadata entries; this is not a suitable
  unstated duplicate-dispatch policy.
- [`AdapterRegistry`](../core/concerns/adapter_registry.cpp) is another
  native loading path: it defaults to `kTrustAll`, and its optional adjacent
  `.sig` check is a digest comparison, not publisher authentication. It is
  not automatically covered by `PluginManager` signer pins. See
  [core trust](../core/TRUST.md) and [core roadmap](../core/ROADMAP.md).
- The ingestion [`StepRegistry`](../ingestion/workflow_engine.cpp) is another
  native loading path. Its optional path/MIME filters do not authenticate a
  publisher, and retained step references can outlive a closed library; its
  destruction path also needs exactly-once lifetime verification. See the
  [ingestion roadmap](../ingestion/ROADMAP.md). Separately, export cursor
  policy enforcement and trusted caller propagation need the
  [exporters roadmap](../exporters/ROADMAP.md); a handler's admin check alone
  does not establish a trusted tenant identity for every export path.
- Local transaction commit, replication WAL and follower ACK are distinct;
  CDC capture and replay also have open correctness gaps. See the
  [transaction](../transaction/ROADMAP.md), [replication](../replication/ROADMAP.md),
  [sharding](../sharding/ROADMAP.md) and [CDC](../cdc/ROADMAP.md) roadmaps.

## Delivery phases and acceptance gates

Each phase is open until its named evidence exists. Security and existing P0
correctness work are prerequisites, not postponed merely to simplify migration.

### Phase 1 — inventory and compatibility contract

- [ ] Inventory actual HTTP routes and MCP tools, resources and prompts,
  including standalone/network modes, disabled operations, build/edition and
  configuration gates. Record domain owner, call path, request/response and
  errors, authn/authz, tenant/collection scope, AI guard/approval, cancellation,
  and lifecycle per capability. Include RPC/gRPC and wire operations, plugin
  activation paths, and the five removed network MCP tools.
- [ ] Compare the inventory with public API/OpenAPI and protocol discovery;
  establish golden tests for existing enabled names, schemas, statuses and
  permission differences. Record discrepancies as gaps, not promises. Choose
  one read-only operation with a demonstrable domain-owned implementation and
  compatible exposure on both transports. MCP `get_stats` and HTTP `/stats`
  are candidates for investigation, **not** assumed to have identical
  implementations or output; if their contracts differ, select another slice
  or document an explicit approved contract before implementation.
- **Exit:** each selected exposure has an owner, real source call chain and
  tests; disabled capabilities remain disabled. No transport is enabled solely
  because a header or registry entry exists.

#### Stats candidate inventory

This is a narrow source inventory, not completion of Phase 1 or a selection of
the first shared operation. No test below is claimed to have been run here.

| Property | HTTP `GET /stats` | MCP `get_stats` |
|---|---|---|
| Current provider / path | [`HttpServer` route and dispatch](http_server.cpp) call [`MonitoringApiHandler::handleStats`](monitoring_api_handler.cpp), which combines host counters with [`RocksDBWrapper::getStats`](../storage/rocksdb_wrapper.cpp). | `main_server` composes the metadata-owned `MetadataStatsReadOperation`; `HttpServer` explicitly contributes `get_stats` and `stats://database` before MCP start. The operation calls the shared `SchemaManager`; no MCP-local stats or secondary-index provider is constructed. |
| Publication and access | The route matches the exact target `/stats` with GET; its dispatch has no local `requireAccess`. A [server auth test](../../tests/server/test_server_integration_complete.cpp) expects it without authentication. Deployment-level restrictions remain unverified. | Both explicit registrations use the existing external schemas/names. HTTP-hosted network MCP requires the build/runtime gates, WebSocket support, authentication, accepted peer and exact `READ_STATISTICS`; the operation repeats the permission check. Standalone transport exposure and protection remain separate inventory work. |
| Result | HTTP 200 contains `server` counters and parsed `storage`; optional continuous-learning status may be present. A RocksDB parse failure is embedded in `storage` with HTTP 200; an outer exception returns HTTP 500, and a missing handler returns 503. | `tools/call` and `resources/read` retain their protocol envelopes. Success uses `SchemaManager::getDatabaseMetadata()` fields. The operation has typed unavailable, denied, deadline, cancellation and backend outcomes; adapters preserve explicit error/disconnected JSON rather than substituting a fallback. |
| Semantics and gaps | [`docs/openapi.yaml`](../../docs/openapi.yaml) describes top-level fields, not the handler's nested shape. `/api/openapi.json` instead builds from `RouteRegistry`; its [monitoring registration](monitoring_api_routes.cpp) describes a 200 response without a body schema. The inspected [HTTP integration tests](../../tests/server/test_api_integration.cpp) check the two sections, not full compatibility. | `total_rows` sums schema estimates, not an exact transactional count. [`getDatabaseMetadata`](../metadata/schema_manager.cpp) has a stale-cache lock-scope race risk tracked by the [metadata roadmap](../metadata/ROADMAP.md). [MCP integration tests](../../tests/test_mcp_integration.cpp) check connected and disconnected status; [network SDK tests](../../tests/server/test_mcp_sdk_interop.py) check successful content, not field parity. |
| Guard and lifecycle | No operation-specific AI approval call appears in the inspected stats handler. The server owns the handler and its counter/storage dependencies. Request cancellation and shutdown behavior for this call remain to be verified. | The inspected tool itself does not call the AI operation guard. The handler captures the MCP server; `stop()` does not drain in-flight calls. Cancellation, database reattachment and teardown synchronization remain to be verified. |

**Batch B1 update (focused E2E passed):** metadata now owns a
typed `MetadataStatsReadOperation` and explicitly contributes MCP `get_stats`
and `stats://database`. The host provides one database, `SchemaManager`, and
security provider. Exact `READ_STATISTICS`, typed unavailable/denied/backend
outcomes, synchronous execution, and network credential revalidation are
preserved. The old MCP-local/default stats implementation is absent; there is
no fallback or dual route. This does not make MCP statistics equivalent to the
HTTP aggregate.

Index also now owns a typed `IndexListReadOperation` and explicit
`list_indexes` contribution over the host-owned database, `SchemaManager`, and
`SecondaryIndexManager`. It requires exact `READ_SCHEMA`; `attachDatabase()`
does not construct a local secondary-index manager. Graph/query manager
ownership is outside this batch. On 2026-12-24, the clean isolated B1 run
passed `MetadataStatsReadOperationBatchB1FocusedTests`,
`IndexListReadOperationBatchB1FocusedTests`, and
`McpBatchB1E2EFocusedTests`, including effective network discovery/call.

These are different aggregates and disclosure boundaries, even though both
are called statistics. Do not equate fields or route either transport through
the other. Before selecting a vertical slice, identify an actually shared,
domain-owned operation with compatible data semantics and retain distinct
transport response and authorization contracts. If no such slice exists,
select another candidate or obtain an explicit approved contract. Full
inventory, golden tests, lifecycle and security evidence remain open.

#### Schema candidate inventory

The full-schema read is the completed Batch A shared vertical slice. Its source
implementation and focused end-to-end acceptance are present.

| Property | HTTP `GET /api/v1/schema` | MCP `get_schema` |
|---|---|---|
| Current path / owner | `main_server` constructs one host-owned `SchemaManager` and `metadata::SchemaReadOperation`. `registerSchemaReadHttpEndpoint()` contributes exactly `GET /api/v1/schema` to the frozen explicit HTTP registry. | `HttpServer::start()` explicitly contributes `get_schema` and `schema://database`; MCP defaults no longer construct or contribute this schema path. `attachDatabase()` retains no manager construction; `HttpServer::Config` passes the exact host-owned query engine. |
| Policy | The adapter derives identity from authenticated bearer state, enforces the configured database tenant, and passes trusted principal/tenant/revision plus an HTTP deadline to the canonical operation. The operation requires exact `READ_SCHEMA` on `*` and both providers before source access. | The adapter receives only MCP trusted invocation identity; JSON arguments cannot supply it. Network admission/currentness remains at the MCP edge before the operation. The same canonical operation performs the exact metadata grant. |
| Result / errors | Success returns the canonical value-owned schema JSON. Missing provider/source is 503; denied grant or tenant mismatch is 403; deadline expiry is 408; invalid auth is 401. Credential and deadline post-checks suppress late publication. | Success preserves the existing `get_schema` connection fields and the resource's JSON content. Missing provider or denied operation is explicit MCP error content, never local construction or an empty-schema success. |
| Consistency / lifetime | Both transports share one `SchemaManager` and operation identity. `toJSON()` returns one manager-cache generation, not a RocksDB-wide snapshot. The synchronous call cannot be interrupted; deadline/cancellation are checked before and after it. HTTP owns the external request deadline and post-operation credential check. | MCP uses the same manager and operation. This adapter supplies no deadline or stop token. Registration occurs before MCP start, with collisions/late registration rejected. `stop()` does not generally drain in-flight MCP handlers. |
| Current evidence | 2026-12-24 `SchemaReadOperationBatchAFocusedTests` passed 2/2 and the real HTTP/MCP `SchemaReadBatchAE2EFocusedTests` passed 7/7. The production `themis_server` target also linked. | The same E2E target exercised both transports, provider unavailability, revocation/denial and discovery; `test_mcp_network_server_FocusedTests` passed. |

Batch A adds no shim, fallback, duplicate route, or alternate manager. The
accepted slice retains each protocol's external names and success/error shape;
it exercises allowed, denied, missing-provider, unavailable-source, tenant,
credential-revocation and deadline/publication cases through configured
ingress, and verifies shared provider ownership through the composed host. The
focused tests do not claim sustained-load, p99, remote/TLS, restart or
deployment qualification.

#### Schema across RPC and wire

These are source-level boundaries, not an exhaustive discovery or an assertion
that any listener is enabled. Query interfaces may indirectly expose metadata
and require their own authorization review.

| Surface | Observed boundary and evidence |
|---|---|
| Built-in gRPC | The inspected [`ThemisDBService`](../../proto/themisdb.proto) and [`ThemisCoreService`](../../proto/themis_core.proto) declare CRUD, query, health and other operations but no full-schema RPC. Declaration or compiled service does not establish host registration. |
| Plugin gRPC | [`GRPCServer`](../rpc_grpc/grpc_plugin.cpp) accepts host-provided service pointers. Neither a plugin being loadable nor the generic registration interface establishes which methods a host publishes, or application-level metadata authorization. |
| JSON RPC service | [`ThemisRPCService`](rpc/rpc_service_impl.cpp) dispatches `get_collection_metadata` as `rpc:read`, then requires enabled verified bearer authentication, the configured tenant and an exact tenant/collection `read` grant before scanning one collection and its index metadata; absent/disabled auth and unavailable providers fail closed with typed outcomes. This is not `SchemaManager::toJSON()`. Direct helpers and runtime host registration have separate trust boundaries, and direct dispatch is not live-ingress evidence. See the [server roadmap](ROADMAP.md). |
| JSON wire | [`themis::network::WireProtocolServer`](../network/wire_protocol_server.cpp) dispatches the listed binary opcodes with JSON payloads; its switch has no dedicated full-schema opcode. Its shared-token session and direct GET path do not establish trusted per-collection authorization. |
| Protobuf wire | [`themis::wire::WireProtocolServer`](../themis/wire_protocol_server.cpp) has a distinct Protobuf dispatch and no dedicated full-schema opcode in the inspected switch. Its session currently accepts a nonempty supplied username as authentication and can call injected AQL. See the [themis P0](../themis/ROADMAP.md). Compilation and configured callbacks do not prove listener exposure. |

Any future RPC/wire schema publication needs its own explicit registration,
versioned response and error mapping, trusted identity/resource policy,
compatibility decision and real-ingress tests. Do not silently add an opcode,
RPC method or more permissive metadata access as part of the HTTP/MCP slice.

#### Entity-read inventory

These are different current access paths, not a proven cross-transport CRUD
contract. The same client identifiers need not address the same stored value;
deployed data formats and enabled ingress remain to be verified.

| Surface | Addressing and result | Current boundary |
|---|---|---|
| HTTP `GET /entities/{key}` | Requires `table:pk`, maps it via `KeySchema` to `rel:table:pk` and returns `key`/`blob`; optional decryption returns an entity-shaped response and logs some field/schema failures without failing the request. The optional storage read maps backend errors as well as misses to 404. | [`EntityApiHandler`](entity_api_handler.cpp) calls `requireAccess` for `data:read` when auth is enabled. Per-resource policy and deployment settings need separate evidence. |
| MCP `get_entity` | The explicit [entity endpoint](endpoints/mcp_entity_read.cpp) preserves the `get_entity` schema and result/error JSON while calling the host-owned `TenantEntityOperationService::read()`. Principal, tenant and credential revision come only from authenticated MCP context. | `McpServer` no longer registers or implements a local read. Missing providers fail explicitly; raw mutations/index tools remain network-suppressed. Focused HTTP/WebSocket and endpoint evidence is recorded in [ROADMAP.md](ROADMAP.md). |
| MCP `kg_node_properties` | The explicit graph endpoint preserves the tool schema and response/error JSON while calling the same host-owned `TenantEntityOperationService::read()` as `get_entity`. Principal, tenant and credential revision come only from trusted MCP context. | Graph owns the registration and response adapter; `McpServer` has no local registration or implementation. Network publication is explicit. There is no service construction, raw/global-key, graph-manager, AQL, compatibility or fallback path. `kg_neighbours` and `kg_shortest_path` remain transport-local. |
| JSON wire `GET` | [`Session::handleGet`](../network/wire_protocol_server.cpp) reads `collection:key` directly; a missing optional becomes `found=false`, and non-JSON data is returned as a string. | Shared-token session check does not establish trusted per-collection authorization. See the [network roadmap](../network/ROADMAP.md). |
| Protobuf wire `GET` | [`handle_get`](../themis/wire_protocol_server.cpp) validates collection/UUID but returns 503 for disconnected storage instead of reading an entity. | The separate session authentication gap is tracked in the [themis roadmap](../themis/ROADMAP.md); this row does not imply a running listener. |
| JSON RPC `get` | [`handleGetInternal`](rpc/rpc_service_impl.cpp) forms `collection:model:uuid`, parses JSON and returns `found=false` for an unsuccessful boolean read. | `dispatch` assigns `rpc:read`; absent or disabled auth middleware permits access on its local path. Direct handler and host publication must be considered separately. |
| Built-in gRPC `GetDocument` | [`GetDocument`](../api/themisdb_grpc_service.cpp) uses namespaced `entity:collection:key` inside a transaction. Outside a transaction it first tries `collection/key`, then `entity:collection:key`; the former wins if both exist. | `ServerContext` is unused in the inspected handler; host-level authentication/authorization must be verified separately. Returned errors and gRPC status are not equivalent to HTTP status. |

Existing source tests are not universal cross-ingress evidence: focused MCP
network coverage verifies canonical `get_entity` and `kg_node_properties`
publication plus raw mutation/index suppression. The
[gRPC direct-service tests](../../tests/legacy/themisdb/test_themisdb_grpc_service.cpp)
exercise transaction behavior but are not proof of live listener policy.
Test fixture/data generation and actual registered build targets must be
verified before relying on them.

Agree model/key ownership, conflict handling and migration against real data
before unification. Preserve supported response shapes and separate trust
decisions; do not introduce a new dual-read compatibility path or enable
disabled tools. The [API roadmap](../api/ROADMAP.md) and
[storage roadmap](../storage/ROADMAP.md) own outcome and failure work.

#### Entity-write inventory

The read inventory is not evidence that these writes are interchangeable.
The following describes the inspected methods, not all possible module hooks,
active listeners, tenant configurations or durability guarantees.

| Surface | Write provider and representation | Outcome and limits |
|---|---|---|
| HTTP entity PUT | [`EntityApiHandler::handlePut`](entity_api_handler.cpp) calls [`SecondaryIndexManager::put`](../index/secondary_index.cpp), which stages the `rel:table:pk` entity and index updates in a write batch. Optional schema-driven field encryption runs before this call. | Required crypto components and field failures can be logged without rejecting the write. CDC and logical replication WAL can receive the original request body rather than the encrypted entity; primary commit precedes CDC/replication outcomes. See the [server roadmap](ROADMAP.md). |
| MCP `put_entity` | [`toolPutEntity`](mcp_server.cpp) applies its operation guard and writes JSON to the client-supplied raw key. | Returns an error when the storage boolean is false. The HTTP-owned network registry removes this tool; do not infer standalone admission or policy from that removal. |
| JSON wire PUT | [`Session::handlePut`](../network/wire_protocol_server.cpp) writes `collection:key` directly: JSON strings are stored as their contents, other values as serialized JSON. | A session auth check precedes the write; the response carries the storage boolean. This method does not call the inspected index/CDC orchestration. Resource policy and other host hooks require separate evidence. |
| Protobuf wire PUT | [`handle_put`](../themis/wire_protocol_server.cpp) checks its session flag and required fields, then returns 503; it does not persist the entity. | The separate authentication gap and deployment caveat are tracked in the [themis roadmap](../themis/ROADMAP.md). |
| JSON RPC `put` | [`handlePutInternal`](rpc/rpc_service_impl.cpp) writes `collection:model:uuid`, directly or through its own active transaction, with client-derived version metadata. | A false storage result returns an error. The inspected method does not demonstrate a stored-version comparison, domain index updates or CDC; `dispatch` and host policy remain distinct boundaries. |
| Built-in gRPC create/update | [`CreateDocument` and `UpdateDocument`](../api/themisdb_grpc_service.cpp) write `collection/key` directly outside a transaction. With a transaction they call `Transaction::putEntity`, which stages a namespaced `entity:` key and also calls the secondary-index transaction path for a relational key. | Direct body and version writes are separate; transactional update bypasses the `create_if_missing` check and reports version 0. Failed staged operations and conditional/version behavior are tracked in the [transaction](../transaction/ROADMAP.md) and [API](../api/ROADMAP.md) roadmaps. |

`DeleteDocument` additionally ignores the proto's `expected_version` and its
direct path only deletes `collection/key`; where both representations exist,
the next non-transactional GET may resolve the remaining entity-key value.
This is a source-derived possibility, not a demonstrated production incident.
The direct-service [transaction tests](../../tests/legacy/themisdb/test_themisdb_grpc_service.cpp)
exercise staging and fallback, while the HTTP
[integration tests](../../tests/server/test_api_integration.cpp) exercise
basic entity operations; neither establishes cross-transport policy,
concurrent version behavior or protected-field handling.

Before sharing any mutation capability, agree the model/key owner, protected
representations, transactional and conditional outcomes, CDC/index effects,
durability and rollback. Preserve existing published contracts until an
approved migration and do not add another fallback or enable removed tools.
Profile actual hot paths after correctness and compare only against a
configuration-matched baseline; this inventory provides no performance result.

#### Cross-path mutation and batch risks

The following are source-derived execution sequences, not reproduced
incidents or a declaration that all deployments publish the same logical
model through both transports:

1. With one database, an empty tenant namespace and no `collection/key`
   record, a successful transactional gRPC create stages both
   `entity:collection:key` and `rel:collection:key`. After commit, HTTP PUT
   updates only the relational representation; HTTP DELETE removes it.
   The unchanged entity representation can still be returned by a later
   non-transactional gRPC GET. A direct `collection/key` record would instead
   take precedence. Check serialization, authorization, tenant scope and
   actual host wiring before asserting cross-transport compatibility.
2. HTTP `handleBatch` shares one `WriteBatchWrapper` across operations. The
   index put overload stages the primary key before checking all indexes;
   the handler continues after an error and commits that batch. A failed
   operation can thus contribute staged mutations. Its database-only old
   reads and unique scans also do not observe prior operations in the batch:
   repeated keys can leave stale index entries, and two different keys with
   the same initially absent unique value can both pass the scan.
3. Batch PUT bypasses the single PUT schema-encryption branch. Geo-enabled
   batch PUT invokes a separate spatial hook before commit, and HTTP DELETE
   looks up `entity:` for geo cleanup while the primary erase targets `rel:`.
   The resulting storage and side effects depend on configured schema, geo
   support and actual hook outcomes.

The existing HTTP [batch test](../../tests/server/test_api_integration.cpp)
uses distinct keys and checks successful reads and deletes; it does not prove
the above error, repeated-key, unique-index, crypto or geo cases. Assign fixes
to the existing [API](../api/ROADMAP.md), [server](ROADMAP.md) and
[index](../index/ROADMAP.md) P0 tasks. Validate actual ingress against isolated
RocksDB, deterministic interleavings, persisted primary/index/CDC/spatial
state, transaction outcomes and reopen. A byte-level index fix or another
transport wrapper alone does not establish a shared domain contract.

For transaction-based consumers, the index overload reads previous entities
through the transaction but runs unique-prefix scans against `db_`. Regular
and composite unique checks acquire transaction sentinels; sparse and partial
checks do not. None of those database scans proves visibility of earlier
uncommitted index writes in the same transaction. The focused
[secondary-index tests](../../tests/secondary/test_secondary_index.cpp) cover
sequential regular/composite conflicts and a concurrent regular transaction
case, but not the complete same-transaction, sparse/partial and mixed-writer
matrix. Test declarations are not a current pass.

[`TransactionApiHandler::handleTransaction`](transaction_api_handler.cpp)
rolls back its whole transaction when it accumulates operation errors.
Built-in gRPC [`BatchWrite`](../api/themisdb_grpc_service.cpp), by contrast,
returns partial counts for a caller-owned transaction and does not resolve
that transaction. A later commit must be evaluated against the
[failed-operation policy](../transaction/ROADMAP.md), not interpreted from
the batch response alone. Bulk and OCC methods have additional read-only,
version and history/bookkeeping gaps recorded in that roadmap.

#### Graph and content functional contracts

The following extends the inventory from transport names to actual data
ownership. These are source-derived boundaries, not runtime reproductions or
an approved common schema. Module-local architecture pages own the detailed
traces and their roadmaps own remediation.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP edge mutation -> graph index -> RocksDB | `GraphIndexManager` owns `edge:<id>` and its unscoped outgoing/incoming adjacency in one manager-owned batch. The HTTP handler consumes that mutation result, then attempts a separate generic write to the same protected edge key. | The second create write is rejected after the manager commit, so the handler can report failure before notifying its incremental optimizer. Scheduled refresh and transaction consumers also call graph batch overloads that currently reject external batches. Resolve ownership and commit-after-error behavior under [GR-EDGE-01/02](../graph/ROADMAP.md#edge-mutation-and-traversal-contract), not by bypassing the graph-writer guard. |
| Persisted adjacency -> traversal and optimizer | `PropertyGraphManager` instead scopes edge/adjacency keys by graph; `boundedBfs` consumes that encoding. HTTP consumes unscoped `bfs`, while optimizer expansion uses `outNeighbors`. These are distinct contracts, not interchangeable implementations of one traversal. | Same-ID replacement can retain old adjacency/type keys, and loaded topology changes before commit. HTTP/optimizer budgets differ from the bounded snapshot traversal; its incoming preflight includes unrelated components in the graph. [GR-EDGE-03/04](../graph/ROADMAP.md#edge-mutation-and-traversal-contract) own replacement, cache publication and actual-consumer budget work. |
| Structured/raw ingestion -> content/chunks -> retrieval | `ContentManager` owns `content:<id>`, `chunk:<id>` and `content_chunks:<id>`, with separate blob/hash records. Optional vector publication uses `chunks:<chunk-id>` with source key `chunk:<chunk-id>`; retrieval follows the stored chunk list and materializes individual chunks. | Record and index effects are separate; an import failure need not undo earlier writes, and unreadable chunks can become partial materialization. Replacement/deletion can leave old chunks, hash mappings and the representative `emb:<content-id>` record. The [content architecture](../content/ARCHITECTURE.md) and [roadmap](../content/ROADMAP.md) own publication, identity and cleanup contracts. |
| Ingest/query embedding providers -> vector index; stream intake -> content | Ingestion can use an attached embedding pipeline, whereas query embedding uses the registered text processor. Direct line-oriented streaming is another publication path; unlike raw ingestion it does not retain the original blob. | Equal dimensions do not establish model-generation compatibility; the inspected default setup does not establish a shared semantic backend. Stream failures and cleanup also differ from raw ingestion. The [content roadmap](../content/ROADMAP.md) owns model/version binding, stream representation and failure/resource acceptance cases, coordinated with existing index-generation work. |

The target is direct composition of the existing domain owners, not another
generic graph/content service or a transport-to-transport call. Do not equate
a successful RocksDB batch with publication of caches, embeddings or every
derived record. Coordinate graph fixes with the existing
[index storage-integrity task](../index/ROADMAP.md); a generic external batch
is not an accepted workaround for graph or vector ownership guards.

These paths demonstrate substantial implemented functionality but incomplete
cross-module contract closure. Before selecting them for shared transport
publication, establish exact commit/degraded/error outcomes, identity and
revision ownership, restart behavior and bounded execution at the actual
consumer. No production failure rate, performance regression or project-wide
completion percentage is inferred from this inventory.

#### Time-series and historical-read contracts

Measurement timestamps, transaction history order and temporal validity
intervals describe different data contracts. They must not be presented as
one historical-read capability merely because each accepts a time argument.
The following inventory is source-derived; runtime, recovery and performance
evidence remains open in the owning module roadmaps.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP measurements -> `TSStore` -> raw/compressed records -> query | Feature-gated HTTP handlers call `TSStore` directly. Raw identity is `(metric, entity, timestamp_ms)` at `ts:{metric}:{entity}:{timestamp_ms}` with a width-20 timestamp; compressed records use `tsc:{metric}:{entity}:{first_ts}:{last_ts}`. Queries append both representations. | Unescaped series components do not establish injective identity; overlapping raw/chunk records are not deduplicated and compressed chunks retain only their first sample's tags/metadata. A separate buffer's queue acceptance is not the direct store's acknowledgement, nor was its production host registration established. [TS-DATA-01/TS-PUB-01](../timeseries/ROADMAP.md) own identity, representation and acknowledged-publication semantics. |
| Raw measurements -> aggregate/downsampling jobs -> derived samples and watermark | Continuous aggregates write `{metric}__agg_{window_ms}ms` and a decimal-millisecond watermark at `sys:wm:cagg:{agg_id}`; downsampling has instance-local progress. The HTTP aggregate operation instead reads `TSStore` directly, not a registered continuous aggregate. | Aggregate progress can advance despite source/write failures. Retention removes raw `ts:` records but not compressed `tsc:` chunks; surviving derived records and progress need an explicit rebuild/retention contract. [TS-AGG-01/TS-RET-01](../timeseries/ROADMAP.md) own failure-visible progress, bounded execution and representation-complete cleanup. |
| Transactional entity mutation -> optional `HistoryManager` -> time-travel read | The transaction path can stage live data, indexes and optional history together. History is an event record at `hist:<base_key>` followed by a NUL separator and an eight-byte big-endian HLC, with a JSON payload; it is not a validity-interval table. | History injection is optional, and tenant-prefixed write keys do not match the inspected unprefixed time-travel lookup. [TEMP-B01](../temporal/ROADMAP.md) owns scoped identity and write/read publication tests; neither a transaction API nor a history declaration proves capture for every writer. |
| `SystemVersionedTable` -> temporal index/cache -> as-of/range/snapshot consumers | This table owns an in-memory revision map with half-open Unix-millisecond intervals, distinct from persisted HLC events. Temporal query consumers can use a separate index and a cache keyed by table name/time with explicit invalidation. Retention selects, archives in memory and purges in separate steps. | Revision transitions can leave empty/reversed intervals or lose the current revision on exception. Incomplete indexes and stale/same-named cache entries can affect reads; retention/archive and multi-read snapshots lack an established common publication boundary. [TEMP-B02–04](../temporal/ROADMAP.md) own interval/backfill correctness, derived-read freshness and cleanup consistency. |

The [timeseries architecture](../timeseries/ARCHITECTURE.md) and
[temporal architecture](../temporal/ARCHITECTURE.md) retain the concrete
source traces. The minimal target is explicit ownership of each time domain,
representation and progress marker, with restart and partial-outcome behavior
defined at its actual consumer. Do not merge the providers behind a generic
time wrapper, assume in-memory snapshots survive restart, or claim retention
completeness from successful deletion of only one record representation.

#### Document and spatial-query contracts

The document module's local store is not the generic RocksDB entity path,
and a spatial index candidate is not an exact geometry match. The following
boundaries prevent those similar names from implying shared persistence,
validation or query guarantees.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Document manager -> local store -> document reads | The inspected manager owns a private in-memory store addressed by `collection + ":" + id`; update replaces the full JSON body. Schema validation is a separate operation. An optional ingestion adapter consumes `IDocumentStore`; its inspected consumer wiring uses an in-memory test store, not established production RocksDB integration. | Delimiter collisions and prefix-based collection counting violate scoped identity. Calling document writes does not establish schema validation or atomic ingestion publication. [DOC-CONTRACT-01/02](../document/ROADMAP.md) own identity, validation and sequential-sink outcomes; generic entity CRUD must not be presented as this store's durable backend. |
| Document merge / optional RAG relay -> round-trip editor -> store | Merge consumes JSON field states; the optional relay writes instruction/document snapshots under `<relay_id>:<zero-padded index>`. These are separate consumers of the document store, not a transactional revision log. | Merge can conflate field absence/deletion with JSON null. Process-local relay IDs can repeat after restart if reused with retained storage; returned write failures permit partial histories, and malformed snapshot types can throw. [DOC-CONTRACT-03/04](../document/ROADMAP.md) own field-state semantics, snapshot identity, validation and explicit partial outcomes. |
| HTTP entity mutation -> geo hook -> spatial sidecars / in-memory R-tree | Primary writes use `rel:<table>:<pk>`, whereas the inspected delete/exact-recheck paths read `entity:<table>:<pk>`. Single PUT invokes its best-effort geo hook after the primary commit; batch PUT invokes it before primary batch commit. Geometry input representation varies by field. | Primary geometry, persisted sidecars and cached tree have no demonstrated common publication boundary. Replacement can retain old sidecars and batch helpers update the cache before commit. [GEO-PC-01/02](../geo/ROADMAP.md) own geometry validation/SRID/encoding and coordinated publication/cleanup, without inventing a second primary-key interpretation. |
| Spatial candidates -> exact predicate / proximity / AQL join | The index stores centroid-Morton and per-PK bounding-box sidecars; nearby/KNN rank bounding-box centers. Exact recheck handles a JSON `geometry` object, while other ingress paths accept EWKB. AQL spatial join materializes GeoJSON vectors and uses its own tree and centroid-distance check. | Missing/erroring exact reads can accept candidates; RPC `within` invokes intersects. Radius/KNN stopping and fixed-degree join expansion are not generally conservative, particularly at high latitude or the antimeridian; join pair truncation lacks a completeness flag. [GEO-PC-03/04](../geo/ROADMAP.md) own exact predicate semantics, candidate completeness, distance/units and bounded, explicit query outcomes. |

The [document architecture](../document/ARCHITECTURE.md) and
[geo architecture](../geo/ARCHITECTURE.md) preserve source references and
activation caveats. The minimal target is explicit store/schema ownership,
distinct missing/null/delete states, one geometry/key contract and a
conservative candidate stage followed by an authoritative exact decision.
Reuse the actual domain owners; neither a generic document wrapper nor
transport-to-transport forwarding repairs these mismatches. Durable document
integration, geometry correctness and failure/performance evidence remain
open; this inventory is not proof of deployed exposure or observed incidents.

#### Cache freshness and execution-result contracts

Cache implementations and execution APIs have different callers and
activation paths. Neither a constructed scheduler nor a cache declaration
establishes participation in the HTTP query path. The following records
functional contracts, not measured performance or passing runtime tests.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Explicit semantic-cache HTTP operations -> `SemanticCache` -> RocksDB | The host supplies the primary default column family. Callers explicitly provide prompt, parameters and response; the key hashes `prompt + params.dump()` without automatically adding tenant, model or revision. This is not automatic query/inference caching. | TTL is not mutation invalidation. Cleanup scans the shared column family and can race replacement; isolation from unrelated data and write-failure visibility are not established. [CACHE-FUNC-01/02](../cache/ROADMAP.md) own namespace/storage isolation, scoped identity, freshness and complete-outcome admission. |
| Enhanced inference -> prefix cache -> optional embedding similarity cache | With context caching enabled, lookup precedes actual model selection. Prefix reuse omits effective tenant/settings/revision binding; similarity reuse can cross keys. A hit reconstructs only part of the inference response and leaves `success` false. | A text/similarity match is not proof of request/model-generation equivalence or a complete result. Embedding lookup also mutates entries/statistics under a shared lock. [CACHE-FUNC-03/04](../cache/ROADMAP.md) own generation-bound reuse, fill fencing, response shape and concurrency. The separate async-job cache is not established restart authority: status reads its in-memory registry and cache-write outcomes are ignored. |
| HTTP AQL -> scalar `QueryEngine` -> index PKs -> blobs -> owning entities -> JSON | The inspected HTTP path materializes entities before LIMIT and response-size checks. The module-gated scheduler/pool is constructed but not used by this request path. Missing/corrupt blobs can be skipped and a key cap can truncate with a warning. | A successful scalar response does not itself establish full cardinality or bounded upstream work. Existing entity/index tasks own missing-row/completeness behavior; the [execution architecture](../execution/ARCHITECTURE.md) records this actual path without attributing scheduler guarantees to it. |
| Direct vectorized / row-plan APIs -> batches or callback rows -> consumer | Vectorized input is caller-owned JSON or a synchronous offset/count callback; batch columns have shared ownership and the cancellation token is borrowed. The row-plan API consumes already-materialized typed maps and lends a temporary row to its callback. No production caller was found for either in the inspected source scope. | Ordinary sort/aggregation is batch-local; only final SORT+LIMIT has a cross-batch top-K merge. Type/null conversion depends on batch inference. Row streaming can return partial counts for timeout, abort, build failure, limits or callback stop without an unambiguous completion outcome. [EX-CONTRACT-1–3](../execution/ROADMAP.md) own global operator semantics, batch-independent values and explicit stream completion. |

The [cache architecture](../cache/ARCHITECTURE.md) and
[execution architecture](../execution/ARCHITECTURE.md) retain detailed traces
and wiring limits. The minimal target is request/data-generation-bound cache
reuse and execution results whose schema, cardinality and completion meaning
do not silently change with batching or cache hits. Keep ownership and
invalidation explicit between actual providers; do not add another cache
facade, route requests through a different transport, or claim a scheduler
controls work merely because the host constructs one.

#### Import and export acknowledgement contracts

Parsing, callback acceptance, durable storage, output serialization and
consumer acknowledgement are different progress boundaries. The inspected
import/export APIs do not establish an interchangeable database round-trip
format or a backup/recovery contract.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Flat-file / SQLite reader -> mapping -> caller-supplied JSON callback | Flat-file counts imported records even without a callback or during dry-run. CSV fields are strings; SQLite mapping also represents null and empty string as `""` and retains numeric/blob literals as text. No persisting consumer was established for these inspected chains. | Parsed/emitted counts are not committed-row counts. Callback stop does not undo earlier effects; SQL transaction/index statements do not establish target transaction/index publication. [IMP-PC-01/02](../importers/ROADMAP.md) own sink acknowledgement, key/tenant mapping, type/null fidelity and explicit partial outcomes. Do not equate server route declaration with an injected database writer. |
| Wikipedia XML -> in-memory snapshot / callbacks -> page-count checkpoint | Identity comes from page/revision IDs; resume uses a path and page count. Snapshot state is process-local, while callback and checkpoint effects are separate. | Callback rejection and checkpoint-save errors are ignored; dry-run changes snapshot/checkpoint state. A reopened process can skip pages without restoring the snapshot. [IMP-PC-03/04](../importers/ROADMAP.md) own version-bound resume, stop/preview behavior, validated batch settings and bounded callback execution; external callbacks currently run under the pipeline mutex. |
| Conditional HTTP exporter plugin -> raw RocksDB scan -> JSONL training projection -> temporary file -> HTTP body | The actual endpoint projects records to training JSONL and subsequently buffers file contents for its response. This is distinct from a generic, lossless entity export or the direct cursor APIs. | Raw-value JSON decoding and scan errors/omissions need an explicit source-format/completeness contract. Unchecked stream state can permit partial output with HTTP 200. [EX-SOURCE-1/EX-PUBLISH-2](../exporters/ROADMAP.md) own authoritative decoding, error-versus-EOF and output finalization. |
| Caller-owned cursor / sequence-tagged vector -> JSONL -> checkpoint or watermark | Streaming uses copied cursor pages and an ordinal checkpoint; incremental export filters a caller-owned vector by sequence. Neither production RocksDB cursor ownership nor automatic CDC wiring was established in the inspected paths. | Checkpoint progress can precede output acknowledgement, resume truncates output, and continued row errors can be overtaken by a later watermark. [EX-CURSOR-3/EX-WATERMARK-4](../exporters/ROADMAP.md) own snapshot identity, acknowledged-prefix progress and restart-safe output without silently skipping failed records. |

The [importer architecture](../importers/ARCHITECTURE.md) and
[exporter architecture](../exporters/ARCHITECTURE.md) retain source traces
and activation limits. Keep parsing/mapping with the connector, persistence
with the actual storage consumer and output acknowledgement with the sink.
Define retry identity and durable progress at those boundaries rather than
adding a generic transfer wrapper or inferring persistence from a counter.
These are source-derived risks; runtime failures, throughput and recovery
guarantees remain unverified.

#### Replication and shard-read contracts

The entity path's sharding WAL and the separate `ReplicationManager` are
different providers; neither is RocksDB's own WAL. Local entity commit, log
append, HTTP delivery, follower apply and distinct-replica acknowledgement
must remain separate outcomes. Likewise, a shard resolver or compiled router
does not prove an active listener or an authoritative data read.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP entity commit -> optional sharding WAL -> shipper -> follower apply | The entity/index commit precedes the separate WAL append. Shipper progress follows HTTP success; the inspected path does not call the coordinator's `recordAcknowledgment`. The primary stores `rel:table:pk`, while the shipped operation carries `table:pk` and the original blob string. | Follower apply writes the shipped key and JSON-dumped value directly, not the primary entity/index representation. Its marker can follow a failed data write and is scoped only by source LSN. Duplicate ACK counting, local-only downgrade and initial apply position also need explicit semantics. [RPL-01/02](../replication/ROADMAP.md) own end-to-end write concern, exact apply identity and failure/restart tests. |
| Separate replication manager -> durable sequence/term -> listeners / logical slots / stream | Durable append assigns sequence and term, but listener notification passes the original entry; a logical consumer can instead sample the current tail. No production manager construction or `replicate()` caller was found in the inspected source scope, and its stream has no network transport. | Concurrent publication can associate payload and progress with different identities. Bounded in-memory tails, logical slots disconnected from compaction and an async helper that removes work before dispatch do not establish durable replay or delivery. [RPL-03/04](../replication/ROADMAP.md) own immutable publication identity, retained-range recovery and acknowledged delivery. |
| Conditional gateway / federation -> resolver -> local or remote shard read | Entity routing hashes a UUID; federation can use a separate raw-key FNV resolver that ignores collection. Inspected local router branches return placeholder data rather than reading RocksDB or honoring the requested snapshot. Production startup registration for these routing chains was not established. | Resolver agreement, scoped identity and a real local data consumer are prerequisites, not consequences of a routing API. Hashing lexical range endpoints does not establish conservative shard pruning. [SH-READ-01/02](../sharding/ROADMAP.md) own actual data binding, authoritative ownership/version checks and explicit complete/partial outcomes. |
| Healthy-shard scatter -> remote/local responses -> federation/gateway merge | The inspected scatter selects healthy shards; failed responses can be logged/skipped while the gateway returns HTTP 200. Federation has its own sorting and aggregation paths rather than one demonstrated global operator contract. | JSON ordering and retaining the first successful aggregate do not establish global query semantics. Sequential future waits do not cancel work, and zero concurrency can stall batch progress. [SH-READ-02/03](../sharding/ROADMAP.md) own completeness, global sort/aggregate/limit meaning, validated configuration and request-wide budgets. |

The [replication architecture](../replication/ARCHITECTURE.md) and
[sharding architecture](../sharding/ARCHITECTURE.md) retain source traces
and wiring caveats. The minimal target is an acknowledged operation whose
identity, representation, committed state and progress remain the same across
each real producer/consumer boundary. Reuse the actual data owners rather
than layering a generic distributed facade over disconnected paths.
DIS-03 cutover and DIS-06/2PC remain separately owned work; this inventory
neither changes them nor establishes distributed durability, live exposure
of placeholder paths or measured cluster performance.

#### RAG evidence and scheduled-work contracts

Evidence selected by retrieval is not necessarily evidence used by a model,
and callback return is not necessarily successful domain work. The following
chains distinguish those producer/consumer acknowledgements without assuming
that every optional model, retriever or scheduler is active in production.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP vector/AQL RAG -> provider candidates -> hydrated records -> generation | Candidates carry namespace/ID, content, score and optional source reference; hydration checks exact storage keys and applicable provenance/version. Conversion to generation context drops exact source reference/revision, while HTTP reports retrieved evidence rather than the subset actually used. | Neither traced HTTP result provides validated citations. Optional cache reuse does not separately bind source revision. [RAG-FUNC-01](../rag/ROADMAP.md) owns identity/version preservation and retrieved-versus-used evidence, coordinated with existing freshness work rather than treating candidate count as grounding evidence. |
| Direct orchestrator / streaming retriever -> context packing -> model or callback | The orchestrator places documents in both prompt and `RAGContext`; llama preparation can pack them again. Provider score `1 - distance` is thresholded by consumers despite differing indexed metrics or brute-force L2. The streaming helper caps candidates before sorting. | Duplicate context consumes the effective evidence budget; scores are not automatically comparable probabilities. Streaming resets cancellation at start and clears state only on normal return. [RAG-FUNC-02–04](../rag/ROADMAP.md) own single assembly, metric-aware score contracts and exception/cancellation-safe lifecycle. Real backend/model configuration remains unverified. |
| HTTP task definition -> local scheduler tick/manual call -> AQL/function callback | The host's task scheduler defaults to no definition persistence or result storage. Its task ID names a registry entry, not a versioned execution occurrence. Cron matches the current local minute without an occurrence claim; manual execution is synchronous under a per-ID lock and does not check enabled/running state. | Fast completion can repeat a cron occurrence; deletion/disable need not stop selected work. Non-throwing failed/skipped maintenance JSON can count as scheduler success. [SCHED-LIFE-1/2](../scheduler/ROADMAP.md) own occurrence/mutation policy and domain outcome acknowledgement; the separate query scheduler and async-job facility are not this owner. |
| CDC trigger / maintenance dispatch -> worker -> effects -> optional result store | CDC progress advances before callback, which acknowledges dispatch rather than completion. Maintenance schedule, job and task IDs are separate; job progress is in memory. Optional result writes follow effects and use task ID plus millisecond timestamp. | CDC bypasses tick admission, and worker cleanup can erase its own still-joinable thread entry. Failed optional state/result writes are not a durable effect acknowledgement; timestamp identity can collide. [SCHED-LIFE-3/4](../scheduler/ROADMAP.md) own worker lifetime/admission and explicit definition/effect/result recovery boundaries. |

The [RAG architecture](../rag/ARCHITECTURE.md) and
[scheduler architecture](../scheduler/ARCHITECTURE.md) retain source traces
and activation limits. The minimal target is preserving evidence identity
through the actual answer, and execution identity through actual domain
completion, with bounded cancellation/shutdown and explicit partial/failure
outcomes. Reuse typed provider results and existing owners; do not infer
grounding from retrieved records, durable job completion from returned JSON
or exactly-once work from a task registry. No runtime or performance evidence
is supplied by this inventory.

#### Ingestion progress and process-model contracts

The ingestion manager, direct RAG bridge, process model manager, deployed
process graph and mining output have separate state owners. A source counter,
model ID or successful callback does not establish a common committed
representation across those providers.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Filesystem/Kafka source -> ingestion manager/workflow -> progress/checkpoint | The inspected filesystem/workflow paths count extraction without sink writes, and workflow discards warnings. Kafka extracts records without persisting them; its checkpoint records counts rather than partition offsets. | Checkpoint/close failures are unchecked and manager progress can overwrite an error state. [ING-FLOW-01/02](../ingestion/ROADMAP.md) own extracted-versus-persisted outcomes and source-position acknowledgement tied to the actual storage consumer, not importer callback counts. |
| Direct RAG ingestion bridge / quarantine retry -> optional writers and adapters | The RAG bridge is separate from manager wiring; collection/text-hash document IDs, chunk IDs and sink keys have different scope. Writers are optional and deployed RAG construction was not established. Pause affects future source snapshots, not active I/O. | A retry can report success without a write or discard a quarantine item before an unchecked rerun. [ING-FLOW-03/04](../ingestion/ROADMAP.md) own explicit sink availability/identity, confirmed retry removal and active-operation cancellation; existing content/index tasks retain their publication ownership. |
| Process model import -> manager JSON/revisions -> deployed graph -> instance/retrieval | Manager definitions use `proc:def:<id>`; deployed graph, instances and tokens use separate `process:*` `BaseEntity` records. An instance records model ID, not revision. GLOBAL retrieval instead reads JSON at `proc:inst:`; imported `type` differs from KG `node_type`/`edge_type`. | Replacement/archive/undeploy can leave deployed state inconsistent; the full GraphRAG composition is established by fixtures, not a discovered production host registration. [PROC-FLOW-01/02](../process/ROADMAP.md) own model/revision authority, instance mutation and compatible retrieval/community state, not another parallel graph schema. |
| Process requirements/attachments -> compliance; collection events -> mining -> model handoff | Evidence matching uses node and `metadata.doc_type`. Mining groups string case/activity fields, stable-sorts integer millisecond timestamps and saves definitions under `_process_*`, distinct from manager/deployed forms. | Missing/malformed evidence can appear empty while compliance passes. Mining node/edge writes are unchecked and its saved output is not an established deployed model. [PROC-FLOW-03/04](../process/ROADMAP.md) own unknown/error-versus-compliant outcomes and a checked model handoff; analytics retains registration/extraction-completeness work. |

The [ingestion architecture](../ingestion/ARCHITECTURE.md) and
[process architecture](../process/ARCHITECTURE.md) retain source traces
and wiring limits. The minimal target is an explicit acknowledged handoff
between existing owners: source position to committed records, and model
revision to deployed graph, instance and analysis. Keep missing evidence
distinct from compliance and unconfigured sinks distinct from successful
ingestion. These are source-derived risks, not demonstrated restart,
concurrency or performance outcomes.

#### Effective configuration and schema-authority contracts

Parsed configuration is not necessarily the active configuration, and a
schema descriptor is not necessarily a writer-enforced contract. The
following inventory separates those authorities from the earlier
HTTP/MCP schema response and cache-consistency comparison.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Configuration input -> validation/resolution -> CDC, policy or ingestion consumer | Resolver precedence, file validation, live CDC state, policy reload and ingestion settings have distinct application paths. The ingestion loader had only test callers in the inspected source scope; registration alone does not establish deployed activation. | Validated-file/application identity, unused policy fields and mtime-based reload need explicit contracts. CDC startup/API updates and ingestion application can have partial effects; YAML numeric representation also differs from consumer expectations. [CFG-EFF-01–04](../config/ROADMAP.md) own validated-content binding, effective settings, failure/restart behavior and checked application, not a promise of universal live reload. |
| Canonical entity keys -> schema discovery -> HTTP/MCP metadata | Entity PUT writes `rel:users:42`, but discovery takes the prefix before the first colon and samples/counts `rel:*`. Other `doc:`/`vec:` families similarly collapse at their storage-kind prefix. | Logical tables can be merged into storage-kind metadata and index lookup can target `rel` rather than `users`. Successful-deserialization sampling does not bound visited entries, and counts scan the prefix. [META-CONTRACT-01](../metadata/ROADMAP.md) owns keyspace-aware discovery and observable work bounds. |
| Explicit schema PUT/PATCH/DELETE -> override state -> persistence/restart | Overrides use `config:schema:<table>` JSON; constraints and explicit schema-version snapshots have separate keys. PUT/PATCH are not automatically versioned writer generations. | Persistence logs failures without returning status; PATCH mutates live state before validation and DELETE can acknowledge before durable removal. Restart can restore an override whose deletion was reported successful. [META-CONTRACT-02](../metadata/ROADMAP.md) owns validated, checked publication and relationship/reload consistency. |
| Descriptors / constraints -> entity writers, indexes and validation endpoints | Custom descriptors can replace discovered records, including declared index/count fields. Actual index authority remains `idxmeta:<table>:<column>` and its own cache; HTTP entity writes do not consult `SchemaManager`/`SchemaConstraints`. MCP `schema_validate` checks active-descriptor required/nullability and supported declared JSON types only. | Schema publication does not install indexes, apply defaults or enforce UNIQUE/FK constraints. The optional learning-loop call is not a schema-bound reindex acknowledgement. [META-CONTRACT-03](../metadata/ROADMAP.md) owns descriptor authority and actual write enforcement, preserving explicit differences between descriptive and enforced schema. |

The [configuration architecture](../config/ARCHITECTURE.md) and
[metadata architecture](../metadata/ARCHITECTURE.md) retain detailed traces
and activation limits. The minimal target is an observable validated
configuration generation and an explicit schema authority for each writer
and reader. Keep rejected changes from becoming active, distinguish durable
publication from in-memory mutation, and report which declared constraints
are enforced. Reuse existing owners rather than adding a universal settings
or schema wrapper. Runtime, restart and performance evidence remains open.

#### Maintenance effects and installed-update contracts

Maintenance completion and update status must describe confirmed provider
effects, not only handler return or journal transitions. Default registries,
optional callbacks and direct delta tests are not proof that the corresponding
operation is installed and active in a deployed host.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Registered compaction/MVCC handler -> storage provider -> job summary | Compaction calls `compactAll`, but the wrapper supplies non-null empty range bounds and discards RocksDB status. Conditional MVCC cleanup shares its store/pin registry and computes an HLC cutoff before scanning versions. | Compaction success proves neither whole-range coverage nor provider success. MVCC GC counts attempted deletions while scan/delete outcomes are unchecked. [MTN-EFFECT-1/2](../maintenance/ROADMAP.md) own checked effect scope, pin-preserving partial outcomes and configurable cancellation/work budgets. |
| Index-maintenance token / delegated backup verification -> optional provider | Index task names can only notify a policy check; the shown HTTP composition does not inject that manager. Backup verification needs an explicit backup directory and has no handler in the shown server registration. | Tokens and delegated status are not evidence of rebuild/verification. Temporary sub-job summaries do not retain all task evidence in the parent result, and backup checks do not prove restoration. [MTN-EFFECT-3/4](../maintenance/ROADMAP.md) own actual provider binding, correlated operation identity and retained effect evidence, preserving existing index/backup recovery tasks. |
| Release manifest -> manifest/file records -> downloaded/cache bytes -> staging | Manifest identity includes schema version and per-file platform/architecture, but not typed component/edition identity. Publication writes the manifest before reacquiring the same non-recursive mutex for per-file records. Full apply iterates all files. | Nonempty publication can block after its first write. A valid cache hit elsewhere is not copied into staging, and missing staged files are verification warnings. [ULF-1/2](../updates/ROADMAP.md) own checked manifest publication, target selection and exact staged-byte completeness. |
| Full-file apply / separate journal / direct delta API -> installed files -> rollback/status | Full apply backs up and renames files individually; the journal is separate and detects rather than reconciles in-flight work. Delta can return success with `files_fallback`, leaving completion to the caller. | Rollback results can be ignored, absent backup files skipped and timestamp types mismatched; coordinated status can report rollback without restoration. [ULF-3/4](../updates/ROADMAP.md) own installed-state reconciliation, explicit partial/fallback completion and crash-safe rollback. Live host activation/restart and production delta callers were not established. |

The [maintenance architecture](../maintenance/ARCHITECTURE.md) and
[updates architecture](../updates/ARCHITECTURE.md) retain detailed traces
and build/registration caveats. The minimal target is a typed, scoped provider
effect whose result is correlated with the job or installed artifact set.
Do not treat callback return as successful maintenance, journal progress as
installed bytes, or a rollback label as recovered files. Reuse existing
storage/update owners rather than adding a generic operations wrapper;
runtime, recovery and performance evidence remains open.

#### Compute-backend and inference-result contracts

Backend names, requested precision and accepted generation parameters are
not proof of the operation actually performed. These chains distinguish
input/output semantics, selected device/model and terminal outcome at the
real consumer, without claiming representative-hardware or model evidence.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Multi-device vector index -> direct CUDA/HIP or CPU -> neighbor merge | Per-device indexes are constructed without forwarding the device ID later attached to results. Direct index backends bypass the registry; CUDA/HIP produce squared L2 while index CPU search produces L2. Single-query fallback does not follow the configured policy in the same way as batch search. | Device labels and merged distances need actual-execution parity. Outer result row count alone does not prove complete KNN rows; initialization-time shard descriptors can outlive runtime CPU retry. [ACC-DISPATCH-01/02](../acceleration/ROADMAP.md) own device/corpus identity, metric equivalence, partial-result shape and observable bounded dispatch. |
| Geo bridge / safe-future API -> compute buffers -> values/status | Geo bridge CPU work can retain CUDA attribution and uses FP32 Haversine kilometres or planar degrees. Default ready-future computation uses squared L2 even for cosine and reports requested precision despite FP32 work. | Missing mask entries become false rather than an incomplete-result error, and cancelled partial rows lack an explicit outcome; delegated shape validation and nonempty-null input handling are incomplete. A CUDA wait timeout does not establish device cancellation. [ACC-DISPATCH-03/04](../acceleration/ROADMAP.md) own actual capability/units/precision reporting, checked buffers and completion/lifetime semantics. |
| Built-in HTTP inference -> singleton manager/plugin -> tokenizer/sampler -> response | The regular wrapper tokenizes prompt without the separate system prompt and does not apply all accepted settings; first-candidate selection does not establish requested stochastic sampling. The separate OpenAI handler's publication through that server remains unverified. | A bridge overwrites non-throwing wrapper failure with success, and HTTP consumers can ignore provider success. Stop versus length completion is not reliably distinguished. [INF-C1/2](../llm/ROADMAP.md) own effective prompt/settings and preserved failure/finish reasons, coordinated with server/plugin owners rather than a new transport facade. |
| Async inference -> optional dedup -> selected plugin -> callback/future | Optional lookup precedes policy/plugin selection and keys only prompt, model ID and adapter ID, not tenant/system/settings/model generation. Raw-plugin constructors are non-owning. | A timed-out future can leave backend work running; dropping callback tokens does not propagate cancellation/deadline into the copied request. [INF-C3/4](../llm/ROADMAP.md) own request/model-generation identity, in-flight lifetime and acknowledged cancellation, distinct from enhanced-engine cache work. |

The [acceleration architecture](../acceleration/ARCHITECTURE.md) and
[LLM architecture](../llm/ARCHITECTURE.md) retain source traces, build/plugin
ownership and registration caveats. The minimal target is a result whose
metric, precision, model/device generation, completeness and terminal status
match the actual provider execution. Do not equate fallback with semantic
parity, a ready future with successful completion or accepted JSON settings
with effective generation parameters. Reuse typed domain contracts and
existing backend ownership; runtime/model and performance evidence stays open.

#### Training artifacts and project-state contracts

Training sample selection, optimizer completion, artifact registration and
runtime activation are separate handoffs. Project definitions, lifecycle,
document snapshots and collaboration notifications likewise have distinct
state owners; they are not one demonstrated transactional workspace.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Training pipeline -> selected dataset keys -> trainer/provider samples -> objective | The incremental trainer rereads selected `_key`/`input`/`output` rows in a separate query and loses sample identity/revision. Its character-hash-seeded feature MSE is distinct from native AdaLoRA target-token cross-entropy; quality/drift placeholders do not validate data. | Selection and consumed data can diverge. Native providers also omit part of source identity, and supplied sample weights cancel under the inspected single-sample normalization. [TRN-DATA-01/TRN-OBJECTIVE-02](../training/ROADMAP.md) own immutable dataset identity, exact objective/weight semantics and honest measured-versus-placeholder reporting. |
| Trainer/checkpoint/export -> version registration -> RAG/model consumer | Incremental registration is process-local and checkpoint loading is a warm start, not established exact resume. Native export/checkpoint metadata omits training identity and later failures can leave files. RAG `runLoRARetraining` selects samples without handing them to a trainer, yet can increment its counter and deploy an existing adapter ID. | A retraining event, version entry or checkpoint file is not proof of new trained weights or activated artifact identity. [TRN-RECOVERY-03](../training/ROADMAP.md) coordinates checked artifact publication, resume and actual consumer acknowledgement, preserving the separate native AdaLoRA publication work. |
| Project template -> definition objects -> lifecycle state/audit | `project:<id>` and `template_obj:<id>:<type>:<name>` are JSON definitions, not demonstrated collection/index creation. Lifecycle initialization is separate; state at `lifecycle:<id>` precedes its `lifecycle_log:<id>:<ns>` record. Deletion is logical, not a cascade. | Template rollback uses the failed object's type for earlier objects and ignores delete failures. Audit failure is not reported; locking only covers one manager instance. [PRJ-CONTRACT-01/02](../projects/ROADMAP.md) own definition/effect separation, checked compensation and atomic/versioned lifecycle evidence. |
| Project document keys -> snapshot/restore/diff; collaboration -> grants/feed/callbacks | Snapshots read `doc_proj:<project>:<doc>` into `snap:<uuid>`/`snap_data:<uuid>` without a common storage snapshot. Restore is a per-record overlay. A regular document-manager producer of those source keys was not found. Collaboration grants, notification persistence and manager-local feed are separate effects. | Missing/invalid snapshot content can appear empty; restored state need not equal the snapshot. Grant/revoke/notification failures and restart-local feed require explicit outcomes. [PRJ-CONTRACT-03/04](../projects/ROADMAP.md) own document handoff, consistent snapshot/restore semantics and scoped collaboration publication. |

The [training architecture](../training/ARCHITECTURE.md) and
[projects architecture](../projects/ARCHITECTURE.md) retain source traces
and wiring limits. The minimal target is preserving source/revision identity
through each confirmed effect: sample to artifact to consumer, or project
command to definition/data/lifecycle. Do not equate synthetic/offline training
paths with production language-model training, registered versions with
activation, or persisted project metadata with provisioned domain objects.
Actual host deployment, recovery and performance evidence remains open.

#### Authenticated-context and observability contracts

Validated token claims, a session record and a deferred requester ID are
different identity/lifetime contracts. Similarly, a recorded WAL frame,
completed domain effect and published metric are different observations.
These distinctions matter at the actual consuming operation, not just at
the middleware or collector interface.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP token validation -> middleware identity -> artifact/session consumer | JWT validation has issuer/audience/tenant/roles/scopes/expiry, while the inspected middleware returns user/tenant/groups. Sessions receive user ID without the token's tenant/issuer/expiry context and live in a separate in-memory manager. | Mapping and dotted-token dispatch differ across methods; session idle/absolute expiry is not token expiry and session termination does not itself revoke a JWT. [AUTH-FUNC-01/02](../auth/ROADMAP.md) own scoped subject mapping and explicit session/token lifecycle semantics, without assuming all providers return one equivalent principal. |
| Separate federation cache / network MCP dispatch -> deferred consumer | Federation token-cache hits precede realm lookup and persist until token expiry; realm removal does not clear them. Production federation-manager composition was not established. Enabled network MCP currently rejects tenant-scoped identities; synchronous dispatch borrows thread-local principal state. | Deferred approval copies requester ID/arguments/handler, not expiry or authority generation. [AUTH-FUNC-03/04](../auth/ROADMAP.md) own generation-bound cache invalidation and requester-versus-approver lifetime at execution, preserving existing transport restrictions rather than expanding exposure. |
| WAL replay measurement -> metrics collector -> HTTP scrape | WAL metrics count replay frames/bytes, attempt status and elapsed milliseconds through separate best-effort updates; they do not prove downstream apply/commit. Summary quantiles cover a rolling 1,000-value sample and sort during scrape. | Collector locking, signed counter deltas, unannotated resets, default-disabled cardinality limits and fixed build-info version need a coherent exported contract. [OBS-CONTRACT-01](../observability/ROADMAP.md) owns units, scope, attempt-versus-success meaning, reset/snapshot semantics and configurable work/cardinality bounds. |
| HTTP request span / separate OTLP exporter / query profiler -> diagnostic consumer | HTTP uses `utils::Tracer`; server wiring to `OpenTelemetryTracer` was not found. The separate OTLP path queues spans, retries/evicts and drains on stop. Query profiles are returned as mutable shared pointers; no production query-execution producer or handler registration was established. | Tracer flush does not flush the exporter queue and late spans can enqueue after shutdown. Profile access does not establish immutable concurrent snapshots. [OBS-CONTRACT-02/03](../observability/ROADMAP.md) own actual tracing/exporter binding, loss/flush/shutdown outcomes and producer-backed profile snapshots, not synthetic timing evidence. |

The [auth architecture](../auth/ARCHITECTURE.md) and
[observability architecture](../observability/ARCHITECTURE.md) retain source
traces and activation limits. The minimal target is preserving explicit
identity/expiry and observation semantics through the real consumer, with
observable invalidation/loss and bounded shutdown. Reuse existing middleware,
providers and collectors; do not infer a shared principal, complete trace or
successful data application from similarly named interfaces or counters.
Runtime, concurrency and performance evidence remains open.

#### Failover activation and governance-effect contracts

Observed health, selected candidates and completed role labels are different
contracts from an authoritative serving writer. Policy decisions, requested
transformations and lineage events likewise do not establish completed data
effects. The following chains retain their source/build and wiring limits.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Replica health -> automatic failover decision -> candidate | Readiness/heartbeat age is keyed by node ID, not durable applied term/LSN. Candidate selection combines separate health/replica snapshots; heartbeat initialization and the local loop do not establish received peer progress. | Automatic decisions can reuse stale counters, queue duplicates and ignore configured target/automatic-enable behavior. [FO-OBS-01](../failover/ROADMAP.md) owns observation identity/freshness and revalidation; existing replication tasks retain delivery/apply authority. |
| Promotion/recovery/DR -> role/fencing/callback effects -> serving consumer | The inspected promotion helper campaigns locally only for the local target; demotion can return true without changing role. Local fencing bumps are not propagated as writer credentials. DR adapters return proofs but lack complete cluster/shard/node/epoch and durable-versus-applied scope. | Completion checks and recovery callbacks do not prove the selected writer, catch-up or routing read-back; later DR failure does not compensate earlier effects. [FO-ACTIVATE-02, FO-LIFECYCLE-03 and FO-DR-04](../failover/ROADMAP.md) own authoritative activation, bounded lifecycle/rejoin and scoped effect proof. Production construction/source inclusion of the inspected managers was not established; focused tests compile them separately. |
| Policy load/edit -> evaluation snapshot -> decision/masking-policy consumer | Direct loads mutate the management map before conversion completes; staged reload differs. Evaluation uses an immutable snapshot while edits/reports use the management map. Generation hashing covers IDs rather than changed effects/versions, and decision/masking policy are copied separately. | Publication can expose different policy states. Priority ordering does not select one winning rule: effects aggregate, no-match permits and aggregation leaves `allowed` unchanged; classification ordering also differs across implementations. [GOV-DATA-01/02](../governance/ROADMAP.md) own coherent generation/publication and explicit precedence/default semantics. |
| Masking/retention metadata or permitted model request -> actual transform/lineage consumer | Mask rules match string leaf names at every depth, without full resource/path/type identity; non-string values pass through. Production masker calls were not established. Model requests record lineage before export/training completes and then retrieve the last event for the job. | Returned policy is not proof of transformed/deleted data. Failed or concurrent lineage append can associate a different event, and downstream traversal lacks visited/cancellation bounds. [GOV-DATA-03/04](../governance/ROADMAP.md) own field-accurate application and exact event/effect correlation; distinct server/export engine types are not interchangeable injection evidence. |

The [failover architecture](../failover/ARCHITECTURE.md) and
[runtime governance architecture](../governance/ARCHITECTURE.md) retain
source traces and activation caveats. The minimal target is preserving a
scoped decision generation through confirmed effects and independent
read-back, without adding a universal failover/policy facade. Do not equate
healthy with caught-up, a promotion result with the serving writer, or
permitted requests with applied transformations. Runtime, rejoin/recovery
and performance evidence remains open.

#### GPU residency and cache/storage-placement contracts

`access_model` means access/age-based cache and storage placement, not
authorization, roles or permissions; its historical rollout-batch placement
does not change that responsibility. GPU quota accounting and physical
residency are also different providers, even when both report byte counts.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Shared GPU ledger -> vector-index admission -> host/device allocations | The ledger records bytes, tag and optional tenant, not allocation/device/location identity. Vector indexes use per-index tags in the tenant-quota slot and charge estimated float bytes; host vectors and backend allocations have separate ownership. | Release by byte count need not identify the original reservation, and estimates are not physical residency. Partial batch/load effects can survive failure. [GPU-RES-01/02](../gpu/ROADMAP.md) own owner-bound reservation/release identity, actual tenant scope and distinct logical/physical statistics. |
| Active LLM allocator / LoRA pool -> spill/restore/use -> release/shutdown | LLM allocators resolve devices and can allocate CUDA or host memory; pinned-host requests can fall back to ordinary host allocation. Active handles lack per-call device identity. LoRA reserves before alignment but releases aligned block sizes, while freed blocks can remain physically cached. | Transfer status is not returned through spill/restore; failed CUDA copy attempts host `memcpy` and processing can continue. Device reset, borrowed allocator pointers and external stream completion need explicit lifetime contracts. [GPU-RES-03/04](../gpu/ROADMAP.md) own transfer/device outcomes and alignment/pool residency accounting, not acceleration metric parity. |
| Cache eviction event -> optional access coordinator -> queued demotion | The cache emits key/tier/size/count/age/reason before erasure, without a completion result. Coordinator `RETAIN` is a label, not a veto; queued work later fetches the value. No production coordinator composition was established in the inspected source scope. | The evicted value or a newer replacement can differ from what the queued consumer reads. [ACM-FUNC-01/02](../access_model/ROADMAP.md) own actual opt-in wiring/listener lifetime and version-preserving eviction handoff, or explicitly retain an unintegrated library. |
| Tiered-storage observation / explicit plan -> policy -> cross-tier copy/move | Observations mix pre-/post-read counts, classify warm storage as `L2_EPISODIC` and provide elapsed read age. Coordinator evaluation ignores supplied/configured windows; queued work has no policy generation. Explicit promotion bypasses event policy; process-local demotion plans are consumed before I/O. | Decisions and source-tier/count semantics can diverge; plan grace is not enforced and adapter calls lack a key version or cross-tier transaction. [ACM-FUNC-03/04](../access_model/ROADMAP.md) own observation units/tier identity, policy/plan freshness and explicit partial/conflict outcomes. |

The [GPU architecture](../gpu/ARCHITECTURE.md) and
[access-model architecture](../access_model/ARCHITECTURE.md) retain source
traces, build gates and wiring limits. The minimal target is preserving owner,
location, value/version and acknowledged completion through admission,
movement and release. Keep estimated quotas separate from allocated memory,
policy decisions separate from actual placement and logical free separate
from physical release. Reuse existing allocators/adapters rather than adding
a universal resource wrapper; runtime, hardware and performance evidence stays
open.

#### Network delivery and gRPC completion contracts

Receiving or acknowledging a request does not establish backend completion,
and returning bytes does not establish a complete, decodable response.
Transport publication, backend composition and in-flight ownership remain
separate responsibilities in these source-traced paths.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| TCP frame -> session worker -> RocksDB GET/BATCH_GET -> TCP/WS response | TCP consumes a `TMDB` frame but emits bare JSON without response framing/request ID. Workers read a mutable session payload after asynchronous dispatch while reads resume. WS text correlates by ID; binary success/error payload codecs differ. | A later request can replace queued input; concurrent replies need explicit correlation/ordering and client-decodable boundaries. Oversized TCP input resumes header parsing without consuming the declared body. [NET-FLOW-01/02](../network/ROADMAP.md) own immutable admitted input and explicit per-transport codec/completion contracts, not another storage wrapper. |
| Listener/session admission or UDP packet -> queued work -> send/callback/shutdown | TCP's timer is armed from accept, worker/send queues lack count/byte admission bounds and one-per-IP tracking does not represent every socket. UDP sends OK before callback/enqueue, deduplicates by IP/sequence and has no built-in storage consumer; callback failure does not revise the ACK. | In-flight session work needs completion before the raw server owner disappears. Producer/worker quiescence, failed sends, bounded UDP batches and accepted-versus-delivered counters are separate contracts. [NET-FLOW-03/04](../network/ROADMAP.md) own session identity/deadlines, bounded drain and explicit UDP delivery semantics. |
| ExecuteAQL / StreamAQL protobuf -> injected query engine -> rows/status | Both methods pass empty bind parameters, omit requested options and validate but do not pass the transaction. Provider output is fully materialized as string/JSON before stream writes; cancellation propagation exists but depends on provider cooperation. | Ignored inputs, unset unary statistics, successful raw non-JSON fallback and default-false `has_more` do not establish query/completeness parity. Checked stream-write failure cannot retract delivered rows; clients need final RPC status. [RPC-FLOW-01/02](../rpc_grpc/ROADMAP.md) own effective inputs and result/completion semantics, including actual backend rather than socket-only backpressure. |
| Host/plugin service publication or bidi queue -> gRPC write -> lifetime/completion | The built-in host directly registers a storage/transaction-only API service, without a query provider; the plugin publishes host-supplied services separately. Bidi adapter flush ignores failed writes, permits overlap and excludes popped in-flight messages from queue bounds. Its `finish()` does not itself cancel I/O or complete an RPC. | Listener readiness is not application-method availability or successful delivery. [RPC-FLOW-03/04](../rpc_grpc/ROADMAP.md) own serialized acknowledged writes, bounded in-flight accounting and explicit borrowed-service/provider lifetimes. Query cancellation loopback fixtures use test engines; profile-specific target availability and the adapter test-registration gap remain open. |

The [network architecture](../network/ARCHITECTURE.md) and
[gRPC architecture](../rpc_grpc/ARCHITECTURE.md) retain source/header,
composition and build/test evidence. Network listener construction was not
established in the inspected host scope; UDP source inclusion was found in
its focused test rather than the inspected production lists. Generated gRPC
service code and host-supplied callbacks are distinct publication paths, not
proof that AQL is available through the built-in host.

The minimal target is direct typed provider injection, transport-owned codecs
and sessions, immutable admitted inputs, explicit result/final-status
semantics and bounded completion before owner destruction. Do not add a
universal transport facade or treat an ACK, queued write or open listener as
a durable data effect. Real-ingress, concurrency, configured-profile and
performance evidence remains open; the wiki inventory snapshot does not
attest the current shared worktree.

#### Dual-read evidence and effective-prompt contracts

The `retrieval` module's dual-read helper is not the producer of general
search hits or RAG context. Its separate signed-artifact library was not
re-audited in this pass. Prompt-template publication, effective model input
and execution feedback likewise have distinct owners and identities.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Current/previous path strings and query-keyed judgments -> dual-read helper -> comparison consumer | The executor returns empty lists, not live index results; validation returns current metrics and both lists, but no returned baseline/delta or executed generation identity. The focused test compiles this source explicitly, whereas the artifact library excludes it. | Empty output is not evidence that two real indexes were compared. [RET-FUNC-01](../retrieval/ROADMAP.md) refines the existing approved-query-owner work with pinned identities, side-specific completion and unavailable-versus-successfully-empty outcomes. No production query consumer was found by the indexed symbol lookup. |
| Supplied IDs / mutable judgments -> fixed-cutoff metrics -> batch/regression decision | Helpers count duplicate relevant results, use vector position rather than rank/score and accept unvalidated public metric/tolerance values. Missing and judged-empty queries collapse to empty judgments. Batches independently read an unsynchronized map, retain both result lists and macro-average all queries while leaving aggregate counts zero. | Duplicate inputs can inflate normalized helper metrics above 1 once real inputs exist; missing evidence and mixed judgment generations must not become rollout approval. [RET-FUNC-02/03](../retrieval/ROADMAP.md) own valid inputs/cutoffs, signed delta direction, pinned batch evidence and bounded results/cancellation. These are source-level helper contracts, not measured live-ranking failures. |
| HTTP or optimizer template publication -> manager RAM / RocksDB / version head -> effective execution input | Duplicate creation can retain old RAM content but persist/return supplied content; DB-first reads do not hydrate RAM-dependent updates after restart. Hooks reread templates, ignore `active`, render manager content and retain a previous head ID rather than the newly committed snapshot ID. | HTTP creation can report 201 after invalid creation; template identity is not one coherent executable revision. Sequential substitution can reinterpret inserted cross-key placeholders. [PRM-FUNC-01/02](../prompt_engineering/ROADMAP.md) own checked publication and one immutable template/context/revision snapshot, preserving explicit roles and source identity where needed. |
| Context chunks / budget reservation -> caller-owned model handoff -> completion/feedback | Standalone formatting admits an oversized first chunk and omits framing overhead. Reservation callbacks capture a raw manager; reset leaves old callbacks able to debit new allocations. Completion accepts duplicate/unknown IDs, lacks partial/cancel/abandonment semantics and cannot return reflected output. | [PRM-FUNC-03/04](../prompt_engineering/ROADMAP.md) own full-input bounds, reservation generation/lifetime and exactly correlated host outcomes. Actual LLM RAG preparation uses separate budgeting and bypasses the facade hook pair; bounded source inspection did not establish a production hook-pair caller. |

The [retrieval architecture](../retrieval/ARCHITECTURE.md) and
[prompt-engineering architecture](../prompt_engineering/ARCHITECTURE.md)
retain source links, test-registration limits and existing-work ownership.
The minimal target is preserving explicit evidence validity and immutable
identity through the existing query owner, manager/version/compiler/budget
components and actual model host. Do not invent a retrieval engine or add a
generic prompt/provider wrapper. An empty comparison, stored template,
committed snapshot or completion counter is not proof of the corresponding
real query or model execution. Live-index, model-backed, concurrency and
performance evidence remains open.

#### Skill packages and extraction-effect contracts

Agent Skills supplies explicitly loaded guidance, not an execution engine.
Toolbox means ingestion/extraction composition, not the LLM ToolRegistry.
Neither package selection nor extracted entities establish authorized,
completed effects in a model, graph, vector index or other store.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Configured skill roots -> validated manifest metadata -> published snapshot -> selected load | Refresh builds a replacement privately and preserves previous metadata on failure; readers retain shared snapshots. Load rereads current filesystem content and compares name/description, not a pinned body revision. | Stable metadata is not immutable instructions: body-only edits can change loaded guidance without changing the selected descriptor. Failed refresh preserves metadata, not previous files. [SKILL-FUNC-01/03](../agent_skills/ROADMAP.md) own selected content identity, multi-call snapshot lifetime and trusted-root replacement contracts. |
| Selected skill/resource -> bounded file read -> optional LLM adapter -> host | Resource reads return current bytes without loading/revalidating the manifest. Per-file limits do not bound aggregate discovery, concurrency or memory; buffered read-ahead is not a physical read cap. Adapter output omits package-root provenance and resource output echoes the requested path. | [SKILL-FUNC-02/04](../agent_skills/ROADMAP.md) own measured discovery/read budgets and explicit host handoff. Existing mode checks and delegated execution are separate paths; loaded package text grants no execution authority. No production activation caller was established in bounded `src`/`include`/`examples` searches. |
| Toolbox builder/profile/backend -> workflow context -> nodes/edges/chunks | Defaults register NER/LLM with the then-null backend; later member replacement need not change those steps. Engine replacement also changes its registry. Minimal extraction context omits source identity; the content bridge forwards original MIME, ignores collection and does not preserve all content/chunk/edge mappings. | Effective configuration is not proved by an accessor, and vector/node ID schemes are not an established join. [TBX-FUNC-01/02](../toolbox/ROADMAP.md) own actual registered-step execution, explicit source/document/chunk identity, detected-MIME/collection semantics and relation/provider readback. |
| Stored/assembled content -> enrichment -> independent writers or synchronous streaming callback | Bridge success includes missing/empty assembly or failed optional writes; `sinks_written` means any success. Graph and vector writes are independent, with no cross-provider rollback or bridge retry. Streaming materializes chunks and emits borrowed nodes, without final status/cancellation. | AQL payload enrichment can ignore graph-write failure; repeated enrichment can repeat effects. A shared engine per extraction does not protect escaped registry references or freeze a whole stream. [TBX-FUNC-03/04](../toolbox/ROADMAP.md) own partial/persisted outcomes, reconciliation and operation/callback lifetime with bounded work. |

The [Agent Skills architecture](../agent_skills/ARCHITECTURE.md) and
[toolbox architecture](../toolbox/ARCHITECTURE.md) retain source traces,
build gates and fixture limits. The registry core is a separate static target;
optional adapter linkage is not runtime activation. The inspected toolbox
host initializes a tensor-backed global instance only in its configured
`tensor_index` branch, without loading profiles or composing content/AQL
bridges there. Tensor storage does not prove graph/vector sink integration.

The minimal target is direct existing registry/host and
toolbox/engine/content/writer composition, preserving selected bytes,
effective dependencies, source identity and acknowledged per-provider effects.
Do not add another guidance executor, tool registry or universal wrapper.
Real host activation, filesystem/replacement concurrency, provider durability,
retry reconciliation and measured resource/performance evidence remain open.

#### Voice media and image-result contracts

Accepted media bytes, initialized components and successful response labels
do not establish decoded input, executed inference or caller-correlated
output. Assistant, browser audio, OCR and object detection are distinct
source-traced paths, not one end-to-end media pipeline.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| HTTP audio/text -> assistant STT/LLM/TTS -> JSON/audio response | STT conversion is passthrough; WAV channel averaging does not resample to the assumed 16 kHz. Assistant initialization provisions a different LLM object from command dispatch. HTTP can label empty output successful/WAV; a batch-fallback transcript does not enter the collected segment callbacks. | Media format, sample rate, active provider and returned transcript/audio need one explicit outcome contract. A generation timeout checked after completion is not backend cancellation. [VOICE-FUNC-01/02](../voice/ROADMAP.md) own effective dependencies, conversion and truthful partial/error/response semantics. |
| Browser frame -> validated accumulation -> partial/final callback -> utterance/session completion | Injected transcription handles partials, but finalization fabricates final text/confidence and TTS emits transcript bytes. Repeated partial requests resubmit accumulated audio; pending entries survive utterance flush. Pressure is a flag, and manager callbacks execute under its mutex. | Partial provider success is not a real final transcript or synthesized audio. [VOICE-FUNC-03/04](../voice/ROADMAP.md) own consistent provider-backed finalization, utterance identity, bounded accumulated work, cancellation and callback/session lifetime; no live WebSocket or model execution is established by these interfaces. |
| Image bytes/configuration -> OCR geometry or YOLO tensor -> text/boxes/classes | OCR ignores metadata, infers square raw dimensions without decoding and compares documented percentage thresholds with normalized confidence. YOLO stretches decoded input into RGB float32 CHW, but configurable dimensions/labels feed a fixed 8400-anchor parser with minimum-size-only output checks and unchecked dimension products. | Input geometry, confidence units, model tensor shape and complete coordinate/class output need explicit validation. [IMG-FUNC-01/02](../image_analysis/ROADMAP.md) own known-image geometry/threshold fixtures and shape/size/result-completeness acceptance; synthetic fixtures cannot prove native-model correctness. |
| Requested image backend/options -> initialization/inference -> cached result/shutdown | Reported backend can retain a requested provider that was not actually configured; initialization need not establish inference availability. Base/concrete omitted thresholds differ. YOLO shutdown resets the session in retained in-flight implementation snapshots; OCR cached text can outlive not-ready calls/shutdown. | [IMG-FUNC-03/04](../image_analysis/ROADMAP.md) own effective capabilities/defaults, caller-correlated results and draining before resource reset. An implementation snapshot is not independent native-session lifetime, and a prior OCR transcript is not evidence for the current image. |

The [voice architecture](../voice/ARCHITECTURE.md) and
[image-analysis architecture](../image_analysis/ARCHITECTURE.md) retain source
locations, schema/build distinctions and test limits. Voice source and API
handler gates differ; inspected host construction does not establish handler
or browser publication. Image plugins have optional native dependencies and
local build targets, while production manager/caller wiring remains
unestablished. Focused no-model tests, scripted partial callbacks and simulated
journeys do not qualify these serving paths.

The minimal target is direct existing host/assistant/callback and typed image
backend composition, preserving actual media format, source/utterance identity,
effective provider/model settings and explicit completion. Do not add a
universal media wrapper or count fabricated output as inference. Native-model,
real-ingress, lifecycle/concurrency and measured resource/performance evidence
remain open.

#### Embedding-space and generated-image contracts

The current ONNX-CLIP implementation generates deterministic reference
vectors, not learned CLIP embeddings. Stable Diffusion has a separate
generator strategy and optional native path. Model labels, linked runtime
libraries and output bytes do not themselves establish the requested
provider, model generation or effective processing settings.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Image/text input -> captured CLIP configuration -> vector/result | Image/text vectors ignore model artifact bytes and backend; changing the model name can relabel unchanged output. The lowercase single-token text path cancels its own hash seed, yielding the same vector for `dog` and `cat` at equal dimension. Results lack artifact/snapshot/embedding-space identity. | Nonpositive dimensions silently become 512; positive dimensions are uncapped, metadata arithmetic is unchecked and zero/non-finite normalization outcomes lack explicit rejection. The [CLIP-FUNC-01–04 backlog](../onnx_clip/ROADMAP.md) owns actual model/space identity, input/shape validity and explicit failure before any model-backed serving claim. Reference fixtures cannot prove semantic quality. |
| Image batch or reload -> CLIP snapshot -> ordered outcomes/counters/drain | Batch preserves order/individual failure but omits metadata, retains all outputs and holds one mutex. Item timings repeat whole-batch integral milliseconds; attempted-item counters and request-duration numerators mix units. Management access/reinitialization and copied reload counters do not share one coherent state boundary. | Chunking does not bound total `O(N*D*sizeof(float))` output memory. A false drain result can follow successful publication; old-work completion and copied counters need distinct outcomes. The [same functional backlog](../onnx_clip/ROADMAP.md) owns aggregate bounds, metric units and publication/drain semantics without inventing another snapshot wrapper. |
| SD initialization/request or img2img source -> generator -> PNG/result metadata | Initialization JSON does not become later request defaults. Unknown samplers execute as Euler A while results echo the supplied name; LoRA scale causes context recreation without a corresponding native operation. Img2img strength is unchecked, masks ignored and output copied with native channels before packed-RGB interpretation. | [SD-FUNC-01/02](../stable_diffusion/ROADMAP.md) own requested-versus-effective settings, supported source/mask/strength behavior and exact channel/PNG output acceptance. The typed result has no selectable format/MIME field; do not infer alternate encodings or applied options from echoed metadata. |
| SD batch/result/statistics -> native reinitialization / adapter shutdown -> consumer lifetime | Batch serializes and materializes every result without aggregate work/output bounds. Results lack request/model-generation/source-image identity; statistics read unsynchronized counters. Failed native reinitialization loses the previous live context; adapter shutdown invalidates borrowed pointers. | [SD-FUNC-03/04](../stable_diffusion/ROADMAP.md) own explicit completion/provenance, bounded batch work and safe lifecycle/borrowed ownership. Static module output and conditional image-generation exports differ from PluginManager's `createPlugin` ABI; registrar helpers alone do not prove admitted native serving integration. |

The [ONNX-CLIP architecture](../onnx_clip/ARCHITECTURE.md) and
[Stable Diffusion architecture](../stable_diffusion/ARCHITECTURE.md) retain
source/header evidence, build gates and test limitations. Bounded CLIP
searches did not establish an active manager/export consumer; runtime linkage
and generated-byte fixtures are not inference evidence. Stable Diffusion's
native acceptance is opt-in and its configured build/ABI/model execution
remains unverified.

The minimal target is direct existing typed backend/generator composition
with explicit effective configuration, immutable model/space identity,
caller-correlated output and acknowledged publication/drain outcomes. Do not
add a universal multimodal wrapper or introduce another reference-serving
fallback. Actual host activation, learned/native inference, lifecycle
concurrency and measured resource/performance evidence remain open.

#### Transcription identity and token-event contracts

Whisper file/PCM transcription and LLM token delivery have separate owners.
The `llm_streaming` directory owns documentation, not a runtime module:
formatters/callback bridges belong to `llm` and response publication to
`server`. A successful callback or terminal marker is not proof of complete,
correctly timed transcription or successful inference.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| WAV/FFmpeg file -> decoded samples/rate -> native transcription | WAV retains the declared rate, clips truncated data and discards incomplete frames. Native transcription uses that rate for duration rather than normalization/admission. FFmpeg reads discard unaligned tails and can accept nonzero exit after receiving samples; Windows pipe mode and command assumptions differ. | [WHISPER-FUNC-01/04](../whisper/ROADMAP.md) own exact admitted PCM/rate/frame semantics, decode completeness and explicit process outcomes. WAV materialization is unbounded by configuration; the FFmpeg output cap does not bound process completion or total memory. Decode deadlines/cancellation must be separate from sample limits. |
| Model/options initialization or PCM/VAD -> language/segments -> synchronous callback/final result | Reinitialization can return success before checking new model/digest/options. Language detection reads prior context state without processing supplied PCM. VAD concatenation drops source offsets and trusts injected ranges; native streaming inherits completed-text callbacks with zero-default timestamps. | [WHISPER-FUNC-02/03](../whisper/ROADMAP.md) own effective model/configuration and source-timed segment outcomes. Callbacks run under the request mutex; re-entry, exceptions, silence and partial delivery need explicit handling. Adapter replacement also requires host-owned drain; no cross-call utterance/final-flush or durable source association is established. |
| Provider deltas/final result -> intended GET or OpenAI SSE adapter -> buffered response | Provider status can be discarded into successful done/`stop`. Bridges can emit deltas and later the complete text again; OpenAI finalization hardcodes stop and omits usage. GET exception handling retains buffered partials while OpenAI handling discards them. | [STREAM-FUNC-01/02](../llm_streaming/ROADMAP.md) refine truthful failure/finish/usage and exactly-once text reconstruction at the consumer, not a second inference engine. The existing GET target-dispatch mismatch and buffered `string_body` delivery remain prerequisites, not resolved streaming transport. |
| Native token pieces -> UTF-8/SSE formatting -> sink / borrowed callback lifetime | Fixed token-piece buffers and split UTF-8 can lose events despite generation success. Callback bridge retries can repeat accepted events; native callbacks swallow standard exceptions. EmbeddedLLM invokes callbacks under its mutex, and server callbacks borrow stack-owned state. | [STREAM-FUNC-03/04](../llm_streaming/ROADMAP.md) own incremental decoding, explicit sink acceptance/failure, ordering and bounded completion before borrowed state expires. Atomic event indices alone do not serialize delivery, and terminal formatting is not cancellation/disconnect propagation. |

The [Whisper architecture](../whisper/ARCHITECTURE.md) and
[LLM-streaming architecture](../llm_streaming/ARCHITECTURE.md) retain source
locations, build-source ownership and test limitations. Static plugin and
focused fixture registration do not establish native model execution or
host activation. LLM source sets differ by build profile; helper/adapter
tests and local stress simulations do not prove successful parsed SSE
reconstruction or delivery over an actual connection.

The minimal target is direct existing reader/transcriber/plugin composition
and server/LLM callback/result handling, preserving actual input rate,
source offsets, effective model identity, text bytes and one truthful terminal
outcome. Do not introduce a universal stream wrapper or treat successful
empty/stub output as inference. Native-provider, real-ingress, partial-error,
lifecycle/concurrency and measured resource/performance evidence remain open.

#### Native llama.cpp and LLM-Wiki data contracts

The llama.cpp plugin and the LLM-Wiki module are independent providers.
Static build inclusion, a wrapper pointer or a successful in-memory result
does not establish real model inference, durable wiki publication or
production host registration.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Configured model path/options -> wrapper load -> generate/embed/LoRA | Load records effective path/context and forwards selected wrapper options. A non-empty path rejects unavailable wrapper in non-stub builds; stub/empty paths can set loaded readiness without a real runtime. The registrar creates/forwards a plugin and ignores configured-path load failure. | The [LLAMACPP-FUNC-01/04 backlog](../llama_cpp/ROADMAP.md) owns ready-state truth, registrar propagation and real embedding/LoRA residency. Static capability names, FNV-64 checks and injected/stub callbacks are not cryptographic, model or backend evidence. |
| Generate request/policy/deadline -> wrapper pointer -> generation result | Policy is an optional callback, not authentication or authorization. The plugin snapshots a raw wrapper pointer, releases the lifecycle mutex and dispatches after unlocking; unload/reload can change wrapper lifetime. `generateBatch()` is sequential. | [LLAMACPP-FUNC-02](../llama_cpp/ROADMAP.md) owns in-flight pinning, unload/reload/shutdown and truthful generation status. RAG assembly and provider exceptions need separate result semantics rather than a universal wrapper or synthetic fallback. |
| RAG documents/chunks -> assembler budget -> augmented request -> generate | RAG converts supplied documents to chunks, fits selected context and dispatches through `generate()`. tensor_hybrid/tensor_prefix affect prompt assembly only; retriever identity and used-source evidence are not returned as an atomic generation contract. | [LLAMACPP-FUNC-03](../llama_cpp/ROADMAP.md) owns partial/failure and resource outcomes for prompt assembly and generation. Empty, unavailable or malformed assembly must not become successful model text or an inferred retrieval-quality result. |
| SDK ingest/glob -> placeholder chunk -> raw/page/state/index/log -> memory append | Ingest creates fixed text and keys raw files by basename and pages/state by title slug. Copy/page/state/index/log writes are separate operations; copy failures can be warnings and counts need not prove writes. Re-ingest appends memory entries after attempted workspace work. | [LLMWIKI-FUNC-01](../llm_wiki/ROADMAP.md) owns source/revision identity, collision handling, bounded ingest and one explicit per-artifact acknowledgement/restart contract. Fixed chunk text is not source-derived content. |
| Core query or direct orchestrator reader -> chunks/index/page/log | Core `query()` scans locked in-memory chunks and ignores public top-k/min-score/workspace/save options. A separate reader overload can honor some options and save a page/log, but it is not called by core plugin `query()` and can hold locks across I/O. | [LLMWIKI-FUNC-02/03](../llm_wiki/ROADMAP.md) own one named provider contract, option-aware result/status, source/revision attribution, cancellation and lock/lifetime behavior. Replay, save-only success and backend-empty outcomes need separate definitions. |
| Process policy/edition/workspace/optional RocksDB -> ingest/query/shutdown | Policy reload validates and retains prior policy on failure. Edition and pattern screening are compile/content controls, not tenant authorization. RocksDB and index providers are separate optional implementations; neither CMake presence nor wrapper construction establishes activation or caller scope. | [LLMWIKI-FUNC-04](../llm_wiki/ROADMAP.md) owns caller/tenant/workspace authority, fail-open/fail-closed policy outcomes and provider activation. Host binding, private-plugin composition and recovery remain unverified. |

The [llama_cpp architecture](../llama_cpp/ARCHITECTURE.md) and
[LLM-Wiki architecture](../llm_wiki/ARCHITECTURE.md) retain source,
build-gate and test evidence. llama.cpp's static target and registrar helpers
do not prove server startup or native DLL admission. LLM-Wiki's focused tests
mix core/private sources or use fake/in-process readers; no configured CTest
or benchmark result closes ingestion, retrieval or durability gates.

The minimal target is direct existing wrapper/plugin/assembler and
workspace/index/store composition, preserving model identity, in-flight
ownership, source/revision identity and acknowledged per-artifact effects.
Do not add a universal model/wiki facade or infer real inference/durability
from capability declarations. Real backend, host wiring, concurrency,
recovery and measured resource/performance evidence remain open.

#### AQL authoring, protocol adaptation and request effects

AQL assistance, direct query execution and protocol adaptation are distinct
flows. A valid translation or GraphQL response is not evidence that a query
passed host policy, committed a mutation or produced a durable effect.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Natural-language request -> AQL translation -> parser/schema checks -> caller | Translation accepts string inputs and returns a string plus diagnostics. The parser service reports parse success/errors, not a typed AST or execution result; optional schema checks are lexical. No source-backed connection was found from `translateNLToAQL()` to the direct HTTP query route. | [AQL-FUNC-01/02](../aql/ROADMAP.md) own consistent normal/streaming validation and a typed intent/result contract. Parser acceptance must remain distinct from authorization, semantic checks and execution; do not silently compose a translation into a write path. |
| Streaming translation -> validator/retry -> partial and final chunks | The streaming path uses `AQLQueryValidator` even when a parser service is configured, and retries can forward partial chunks. Its validation and output contract therefore differs from ordinary translation. | [AQL-FUNC-01](../aql/ROADMAP.md) owns explicit validation parity/versioning, retry and partial-output behavior; caller cancellation and output bounds remain acceptance requirements. |
| `POST /query/aql` -> AQL parser -> request limits/context -> QueryEngine -> storage/indexes | The host route parses the supplied query with `AQLParser`, applies request context and resource limits, maps parse/timeout/cancellation outcomes to HTTP status codes, and constructs `QueryEngine` from the host storage and secondary-index providers. This is a separate execution path from LLM-assisted translation; the reviewed route does not show NL translation or bind-variable extraction/binding. | [AQL-FUNC-03](../aql/ROADMAP.md) owns the assistance-versus-host-execution boundary and admission decision. Keep authorization, resource enforcement and commit outcomes host-owned; parser acceptance is not execution or durability evidence. |
| Authenticated RAG HTTP request -> collection-restricted QueryEngine -> retrieval/generation response | The route checks access, applies request context and calls `executeRAG()`. This is retrieval and response generation, not NL-to-AQL translation followed by query execution. | Keep route authorization and retrieval outcomes host-owned; test route behavior separately from parser/translation. Existing focused test source is not evidence of a configured or passing runtime test. |
| GraphQL `aql`/`aqlMutation` -> resolver -> host QueryEngine -> GraphQL body | The HTTP host conditionally creates the engine; without it, the resolver returns `null` without an error. Query errors can be represented in a GraphQL response body with HTTP 200. Although the schema declares `aqlMutation` as DML, it delegates to the query resolver and does not dispatch the transaction-block DML runner. | [API-FUNC-01](../api/ROADMAP.md) owns the schema/runtime mismatch, missing-provider behavior and effect/error semantics at this adapter boundary. Preserve host-owned engine composition; do not infer DML execution or committed effects from the GraphQL field name or payload. |
| gRPC CRUD/batch -> ServerContext -> transaction/storage | The service builds cancellation/deadline context, but document CRUD and batch handlers currently receive an unused context parameter; context propagation exists in search/query paths. The cited cancellation tests cover search, not transactional CRUD. | Refine the existing API transport-context roadmap task and its acceptance tests to include CRUD/batch cancellation and deadlines through the storage operation. Keep this within the existing task rather than creating a duplicate; transaction outcome semantics remain a separate concern. |
| GraphQL WebSocket -> API host -> session lifecycle | `GraphQLWsHandler` has reset/subscription behavior and focused unit coverage, but no production construction/dispatch was found under `src/`; the dedicated CDC WebSocket path is separate. Unit reset coverage does not establish host wiring or concurrent teardown safety. | Keep GraphQL WebSocket publication and lifetime claims explicitly planned until host wiring and lifecycle tests exist; align with the existing API roadmap tasks for host wiring and lifetime. |
| Tracing middleware / GraphQL tracing -> OTLP exporter -> collector | The HTTP tracing middleware and configured `OpenTelemetryTracer` exporter are separate paths. The API exporter treats HTTP 2xx as exported without interpreting OTLP partial-success details. | The API roadmap's existing Wave 3 exporter work owns acknowledgement/partial-success semantics. Separate middleware observations from collector acceptance; no live collector or delivery evidence was established. |

The [AQL architecture](../aql/ARCHITECTURE.md) and [API architecture](../api/ARCHITECTURE.md)
retain source locations, host boundaries and test limitations. The [AQL
roadmap](../aql/ROADMAP.md) tracks translation/streaming consistency, typed
contracts and the assistance-versus-host-execution admission boundary; the
[API roadmap](../api/ROADMAP.md) tracks resolver-provider, transport-context,
GraphQL lifecycle and exporter acknowledgement semantics. Source registration
and focused test files do not establish configured test results, runtime
mutation persistence or representative latency/resource behavior.

The minimal target is direct composition of the existing parser, query engine,
resolver and exporter at their owning hosts, with typed outcomes and explicit
provider-unavailable, partial, cancellation and commit semantics. Do not add a
universal query/transport facade or infer execution/persistence from parsing
or HTTP status. Host-policy, runtime, commit, collector and performance
evidence remain open.

#### Process composition, worker lifetime and storage shutdown

The `themis_server` target compiles `src/main_server.cpp`; its `main()` directly
constructs the database-facing modules, `HttpServer`, and optional
process-owned workers. HTTP request draining and process-worker shutdown are
separate lifetime boundaries.

| Functional path | Provider/consumer data contract | Current mismatch and owning work |
|---|---|---|
| Main host -> HTTP request/RAG drain -> vector index and RocksDB close | `HttpServer::stop(DeferToHost)` drains HTTP intake without closing the host-shared database. `main_server.cpp` then stops and joins process-owned workers before releasing the server and transaction manager and explicitly closing RocksDB. | The order protects host-owned workers and manager cleanup, but retained external/direct transaction handles and failed cleanup remain risks; deferred server shutdown is not automatically retried. [SVR-LIFE-01](../server/ROADMAP.md#process-worker-and-storage-shutdown) tracks bounded close and remaining process-level evidence. |
| Retention timer -> entity enumeration/purge -> RocksDB | The optional worker captures database/index dependencies and waits until a `steady_clock` deadline through an interruptible condition-variable helper. The host requests stop and joins it before storage teardown; non-positive intervals are rejected when enabled. | The worker can still block while an active callback is running. Test active retention work and process-level teardown; this is part of [SVR-LIFE-01](../server/ROADMAP.md#process-worker-and-storage-shutdown), not a claim that retention is enabled in every deployment. |
| Shard-repair worker -> document-list provider -> RocksDB and hash ring | The host starts background scan/repair workers. `stop()` wakes waits and directly joins both workers before the host releases their database dependencies. The list provider scans all RocksDB keys and filters by ring ownership for one shard. | The provider is O(total keys) per shard and materializes IDs. Missing dependencies can still produce an empty vector and caught failures may return partial results. Direct join can block indefinitely in an active callback; [SH-REPAIR-01/02](../sharding/ROADMAP.md#repair-worker-lifetime-and-inventory) track truthful stop outcomes, complete/error results and measured scan cost. |

These are source-derived lifecycle and complexity risks, not reproduced
failures or benchmark results. The direct-composition target keeps workers
owned by their actual host/domain, propagates stop and failure outcomes, and
closes RocksDB only after every consumer has quiesced. Do not treat a bounded
join, HTTP drain or empty key vector as proof of that invariant.

### Phase 2 — composition and operation contracts

- [ ] Define the selected domain operation's typed input, result/error,
  ownership, resource scope and cancellation semantics in its owning module.
  Compose existing providers at the host; verify reuse of existing gateway,
  handler and registry facilities before adding infrastructure. Specify
  dependency startup, teardown, thread-safety, bounded drain, in-flight
  callback safety and missing-dependency behavior.
- [ ] Define explicit per-transport registrations with names, versions,
  schemas, auth requirements, build/edition gates and discovery behavior.
  Require duplicate startup registrations in the new composition to fail
  deterministically. Separately preserve the current MCP API's intentional
  synchronized handler replacement and in-flight behavior, or obtain approval
  for an explicitly versioned contract change. Unavailable required
  dependencies must fail closed, while an optional capability must be absent
  or report unavailability explicitly. Do not treat OpenAPI metadata
  replacement as runtime registration.
- **Exit:** each operation has one domain owner, explicit lifetimes and error
  contract, no implicit publication, and tests for duplicates and unavailable
  dependencies. No universal base class or passthrough wrapper is required.

### Phase 3 — trusted context and policy

- [ ] Specify and propagate authenticated principal, tenant and resource
  authorization, deadline/cancellation and trace correlation from the
  transport's trusted verification point to the operation. Never obtain a
  trusted identity or tenant merely from MCP JSON or client headers.
  Preserve protocol-specific permissions and existing audit/redaction behavior.
- [ ] Preserve the MCP AI-operation guard and approval workflow, including
  reauthorization and current policy on delayed execution, identity binding,
  revocation, expired/cancelled requests and cross-tenant/resource denial.
  Define behavior when authentication is disabled or context is unavailable;
  no privileged operation may silently bypass policy.
- **Exit:** negative and positive tests demonstrate the same intended domain
  restrictions at each enabled ingress without broadening permissions or
  losing trace/deadline state.

### Phase 4 — one real read-only vertical slice

- [ ] Replace only the selected HTTP and MCP call paths with the same
  domain-owned operation through explicit registrations. Preserve each
  protocol's existing successful and error response shape and disclosure
  policy; no request may loop through another transport. Verify one provider
  instance and its lifetime where sharing is intended; measure rather than
  assume reduced allocations or contention.
- [ ] Exercise real HTTP and MCP client dispatch with present/absent data,
  backend failure, untrusted or revoked identity, forbidden resource, timeout,
  cancellation and concurrent shutdown. Include TCP and TLS where enabled,
  real discovery, disabled build/configuration, duplicate registration and
  missing dependencies. Test existing HTTP and MCP compatibility separately.
- **Exit:** both real transports reach the selected provider without changing
  permissions or the established contract; retain test evidence and the
  rollback procedure. No disabled tool is enabled by this phase.

### Phase 5 — gated expansion and writes

- [ ] Move further operations in cohesive provider-owned batches, keeping a
  capability-to-owner/status matrix and protocol-specific contract tests.
  Streaming operations additionally require bounded queues, backpressure,
  teardown, reconnect, replay, revocation and callback-lifetime tests.
- [ ] Extend the proven operation and trusted-context contract to actual wire
  and built-in/plugin RPC ingress separately; compare each protocol's existing
  authentication, errors, optional builds and client compatibility. Test
  actual sessions and service registration, and do not infer RPC plugin
  application authorization from TLS/mTLS alone. Follow the
  [network](../network/ROADMAP.md) and [RPC plugin](../rpc_grpc/ROADMAP.md)
  gates.
- [ ] After the approved plugin trust policy and runtime boundary exist, prove
  a real plugin-provided operation through explicitly approved host and
  transport registrations. Test denied signer, altered binary/manifest,
  edition/license denial, dependency/ABI mismatch, no implicit publication,
  cross-tenant invocation, revocation, unload with in-flight work and failure
  recovery for each supported path and profile. Untrusted native isolation must
  be tested at the process boundary, not inferred from a C++ interface.
- [ ] Migrate writes only after the operation's transaction, partial failure,
  durability, retry/idempotency and CDC capture contracts are demonstrated
  end to end. Specifically resolve or gate the affected
  [transaction](../transaction/ROADMAP.md), [CDC](../cdc/ROADMAP.md),
  [sharding](../sharding/ROADMAP.md) and server P0 tasks first.
  Enable the five disabled network MCP entity/index tools only in a separately
  reviewed change after canonical domain operations, trusted per-resource
  authorization and delayed-approval reauthorization pass real tests.
- **Exit:** no reported success for an uncommitted/unauthorized operation;
  partial or indeterminate commit is explicit, and existing transport and
  edition contracts remain intact.

### Phase 6 — measurement, hardening and release

- [ ] Compare old and candidate builds on the same isolated representative
  hardware, dataset, security settings and build profile, using identical
  read-only workloads and concurrency. Record throughput, p95/p99, error
  rate, peak memory and allocation/copy/lock profiles for direct provider,
  HTTP and MCP paths, with at least five independent runs per build and raw
  artifacts. Baseline/candidate order and environment must be recorded.
- [ ] Proposed acceptance budget: median throughput no worse than 5% below
  baseline, median p95 and p99 no more than 5% above it, and median peak
  memory no more than 5% above it. Owners must approve the workload, noise
  methodology and budgets **before** running; inconclusive/noisy or missing
  data is not a pass. Diagnose any regression, rerun and obtain explicit
  approval before accepting a revised budget. This is a proposed gate, not a
  claim that the current system meets it.
- [ ] Run focused protocol, authorization, duplicate-registration, fault,
  concurrency and shutdown tests plus supported edition/build profiles and
  sanitizer/recovery checks appropriate to migrated paths. Update public API,
  operation owner, module architecture, roadmaps and operational runbooks.
  Record exact commands, results, hardware and remaining gaps. Obtain human
  security/compatibility sign-off; rollback by reverting the deployment or
  disabling the new exposure before use. Do not add an unapproved legacy shim.
- **Exit:** measured gate, integration and failure evidence, documented
  rollback and human sign-off exist; missing evidence keeps the item open.

## Documentation rollout across source modules

This is a documentation rollout, not a mandate to refactor all modules or
invent shared interfaces. On 2026-11-30 the immediate `src/` inventory has 73
directories; re-inventory before later batches. The existing
[RAG-oriented role map](../../docs/architecture/CORE_PROVIDER_CONSUMER_IMPLEMENTATION_TASK.md)
is a historical starting point, not evidence that every described edge is
currently wired or that its RAG-specific scope applies to the whole project.

- **Batch 0 — first source-backed boundaries:** `storage`, `index`, `query`,
  `transaction`, `cdc`, `replication`, `sharding`, `server`, `api`. The
  architecture pages now describe representative roles and link their existing
  open correctness work; this is not an exhaustive audit of every operation.
- [~] **Batch 1 — trust and host:** `access_model`, `auth`, `base`, `config`,
  `core`, `governance`, `metadata`, `network`, `observability`, `plugins`,
  `rpc_grpc`, `security`, `themis` (Target: after batch 0). Representative
  source-backed boundary sections are documented in all 13 architecture
  pages; batch acceptance and the linked implementation/security gaps remain
  open pending review and evidence.
- [~] **Batch 2 — query and data domains:** `analytics`, `aql`, `cache`,
  `content`, `document`, `execution`, `geo`, `graph`, `rag`, `retrieval`,
  `search`, `temporal`, `timeseries` (Target: after batch 1). Representative
  source-backed boundary sections are documented in all 13 architecture
  pages; batch acceptance, human review and linked implementation/security
  evidence remain open.
- [~] **Batch 3 — distributed and execution infrastructure:** `acceleration`,
  `chaos`, `distributed_knowledge`, `distributed_tensor`, `failover`, `gpu`,
  `maintenance`, `scheduler`, `tensor` (Target: after batch 1). Representative
  source-backed boundary sections are documented in all nine architecture
  pages. Batch acceptance, human review and the linked lifecycle, security,
  correctness and performance evidence remain open.
- [~] **Batch 4 — AI and model integrations:** `ai`, `ethics_ai`, `evaluation`,
  `image_analysis`, `llama_cpp`, `llm`, `llm_l_wiki`, `llm_streaming`,
  `llm_wiki`, `onnx_clip`, `prompt_engineering`, `stable_diffusion`, `training`,
  `voice`, `whisper` (Target: after batches 1 and 2). All 15 architecture
  pages now contain representative source-backed boundaries, including
  documentation-only paths. Batch acceptance, human review and the linked
  model, lifetime, security and performance evidence remain open.
- [~] **Batch 5 — ingestion, operations and other paths:** `ai_working`,
  `chimera`, `exporters`, `importers`, `ingestion`, `performance`, `process`,
  `projects`, `scraper`, `toolbox`, `updates`,
  `user_storage_encrypted`, `utils`, `vector_search` (Target: after batch 1).
  All 14 architecture pages now contain representative source-backed
  boundaries, including documentation-only paths. Batch acceptance, human
  review and linked correctness, security and performance evidence remain open.

For **each** later directory, inspect current source/header and actual callers,
then document representative provides/consumes edges, ownership, failure,
security and tests under the module contract. Distinguish runtime wiring,
optional build gates, fixtures and target state. If only documentation or no
runtime implementation exists, say so after verifying it; do not manufacture a
provider or consumer. Add concrete gaps to that module's roadmap and update
wiki navigation where applicable. A batch closes only when each listed path is
accounted for, links and AI provenance are checked, and a reviewer can trace
each substantive claim to current source; unresolved claims remain open.

## Related validation sources

[`tests/server/CMakeLists.txt`](../../tests/server/CMakeLists.txt) registers
focused server tests subject to feature and target gates, including MCP
default-on/off checks. [`tests/api`](../../tests/api/) and the domain module
test directories contain additional focused tests. Registration or existing
fixture coverage is not evidence that the planned network, policy, shutdown or
performance gates passed. Use the existing
[benchmark runbook](../../docs/performance/BENCHMARK_RUNBOOK.md) only after
checking that its paths are isolated and safe for the shared environment.
