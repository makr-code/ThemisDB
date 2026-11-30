---
Author: "ThemisDB Contributors"
Created: "2026-11-30"
Last Updated: "2026-11-30"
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

## Source-backed starting point

- [`HttpServer`](http_server.cpp) constructs collaborators and uses a central
  route enum/dispatch. The entity handler also accesses storage and indexes
  directly; see [server architecture](ARCHITECTURE.md).
- [`McpServer`](mcp_server.cpp) registers default tools centrally and
  `attachDatabase` constructs its own managers. Its current
  [`ToolHandler`](../../include/server/mcp_server.h) receives JSON arguments,
  not a verified principal or tenant. Its `stop()` does not join in-flight
  handlers.
- HTTP-hosted network MCP explicitly removes `put_entity`, `get_entity`,
  `delete_entity`, `create_index`, and `drop_index`. Do not re-enable them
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
| Current provider / path | [`HttpServer` route and dispatch](http_server.cpp) call [`MonitoringApiHandler::handleStats`](monitoring_api_handler.cpp), which combines host counters with [`RocksDBWrapper::getStats`](../storage/rocksdb_wrapper.cpp). | [`McpServer::start`, default tool registration and handler](mcp_server.cpp) call its own `SchemaManager::getDatabaseMetadata`; `attachDatabase` constructs the schema manager and index manager when the database is open. The provider is [metadata](../metadata/schema_manager.cpp), not the HTTP handler. |
| Publication and access | The route matches the exact target `/stats` with GET; its dispatch has no local `requireAccess`. A [server auth test](../../tests/server/test_server_integration_complete.cpp) expects it without authentication. Deployment-level restrictions remain unverified. | The default tool registers an object schema with empty properties. HTTP-hosted network MCP requires the build/runtime gates, WebSocket support, authentication, admin access and an accepted peer; tenant-scoped identities are rejected. Standalone transport exposure and its protection must be inventoried separately. |
| Result | HTTP 200 contains `server` counters and parsed `storage`; optional continuous-learning status may be present. A RocksDB parse failure is embedded in `storage` with HTTP 200; an outer exception returns HTTP 500, and a missing handler returns 503. | `tools/call` returns a text content item containing serialized JSON and `isError`. With an open DB and schema manager, fields include `status`, `database_connected`, `integration_level`, `version`, `table_count`, `total_rows` and `capabilities`. A closed/missing DB returns an error result with zero fields; without a schema manager the open-DB branch returns minimal connection information. Metadata exceptions become an error result. |
| Semantics and gaps | [`docs/openapi.yaml`](../../docs/openapi.yaml) describes top-level fields, not the handler's nested shape. `/api/openapi.json` instead builds from `RouteRegistry`; its [monitoring registration](monitoring_api_routes.cpp) describes a 200 response without a body schema. The inspected [HTTP integration tests](../../tests/server/test_api_integration.cpp) check the two sections, not full compatibility. | `total_rows` sums schema estimates, not an exact transactional count. [`getDatabaseMetadata`](../metadata/schema_manager.cpp) has a stale-cache lock-scope race risk tracked by the [metadata roadmap](../metadata/ROADMAP.md). [MCP integration tests](../../tests/test_mcp_integration.cpp) check connected and disconnected status; [network SDK tests](../../tests/server/test_mcp_sdk_interop.py) check successful content, not field parity. |
| Guard and lifecycle | No operation-specific AI approval call appears in the inspected stats handler. The server owns the handler and its counter/storage dependencies. Request cancellation and shutdown behavior for this call remain to be verified. | The inspected tool itself does not call the AI operation guard. The handler captures the MCP server; `stop()` does not drain in-flight calls. Cancellation, database reattachment and teardown synchronization remain to be verified. |

These are different aggregates and disclosure boundaries, even though both
are called statistics. Do not equate fields or route either transport through
the other. Before selecting a vertical slice, identify an actually shared,
domain-owned operation with compatible data semantics and retain distinct
transport response and authorization contracts. If no such slice exists,
select another candidate or obtain an explicit approved contract. Full
inventory, golden tests, lifecycle and security evidence remain open.

#### Schema candidate inventory

The full-schema read is a stronger **candidate**, not an accepted migration
slice or a claim that the two exposures have equivalent permissions.

| Property | HTTP `GET /api/v1/schema` | MCP `get_schema` |
|---|---|---|
| Current path / owner | [`HttpServer`](http_server.cpp) classifies and dispatches to `SchemaApiHandler::handleGetSchema`, which calls [`SchemaManager::toJSON`](../metadata/schema_manager.cpp). The server creates the manager and handler only when storage is open at initialization. | [`McpServer`](mcp_server.cpp) registers the empty-object tool schema and calls the same domain method. `attachDatabase` creates a **separate** manager and index manager for an open DB. Independent caches can differ in refresh timing. |
| Policy | [`SchemaApiHandler`](schema_api_handler.cpp) uses the configured metadata security provider, when present, for `READ_SCHEMA` on `*`, after bearer-token validation; missing or disabled auth is denied in that case. With no provider the local metadata check allows the request. Effective deployment-level protection is not established here. | HTTP-hosted network MCP has its own admin, peer and origin gates and rejects tenant-scoped identities; see the stats inventory. `toolGetSchema` itself does not invoke the HTTP metadata security provider or an operation-specific AI guard. Standalone MCP exposure and protection need separate inventory. |
| Result / errors | Success returns domain JSON (`status`, `metadata`, `tables`, `relationships`); missing handler/manager is HTTP 503 and exceptions return HTTP 500. The HTTP handler does not add MCP connection fields. | Success wraps domain JSON as MCP text content with `isError` and adds `integration_level` and `database_connected`. Missing/closed DB, missing manager and caught exceptions return tool error content rather than HTTP handler statuses. Preserve these distinctions, including JSON-RPC validation errors and disclosure policy. |
| Consistency / lifetime | `toJSON()` obtains its three views separately; it does not establish a single generation under concurrent change. The metadata [roadmap](../metadata/ROADMAP.md) tracks cache-lock and snapshot risks. Host owns the manager and handler. | Same operation and race/snapshot limits; separately cached instances need not give identical results at the same instant. Handler captures its server; stop does not drain in-flight calls. Database reattachment and teardown synchronization remain to be verified. |
| Existing test sources | [`test_schema_api_metadata_security.cpp`](../../tests/metadata/test_schema_api_metadata_security.cpp) exercises direct-handler authorization with a null schema manager. The [HTTP breadth test](../../tests/server/test_server_integration_complete.cpp) accepts any live HTTP status; neither proves authorized real-schema response parity through the listener. | [`test_mcp_integration.cpp`](../../tests/test_mcp_integration.cpp) checks connection fields and closed-DB error, not full cross-transport schema parity or metadata-provider denial. These source references are not passing-run evidence. |

Investigate this candidate with a real, stable fixture and explicit permission
decisions before Phase 2: preserve each protocol's existing successful and error
shape; define absent-provider and tenant behavior without silently weakening
either edge; test cache refresh, mutation, disabled/unavailable dependencies,
cancellation, reattachment and shutdown. Choose whether a shared manager is
necessary based on the ownership and consistency contract, not simply because
both methods have the same name. Address the metadata P0 and obtain required
security/compatibility decisions before implementation; do not enable any
currently disabled MCP tool as a side effect.

#### Schema across RPC and wire

These are source-level boundaries, not an exhaustive discovery or an assertion
that any listener is enabled. Query interfaces may indirectly expose metadata
and require their own authorization review.

| Surface | Observed boundary and evidence |
|---|---|
| Built-in gRPC | The inspected [`ThemisDBService`](../../proto/themisdb.proto) and [`ThemisCoreService`](../../proto/themis_core.proto) declare CRUD, query, health and other operations but no full-schema RPC. Declaration or compiled service does not establish host registration. |
| Plugin gRPC | [`GRPCServer`](../rpc_grpc/grpc_plugin.cpp) accepts host-provided service pointers. Neither a plugin being loadable nor the generic registration interface establishes which methods a host publishes, or application-level metadata authorization. |
| JSON RPC service | [`ThemisRPCService`](rpc/rpc_service_impl.cpp) dispatches `get_collection_metadata` as `rpc:read`, scanning one collection and its index metadata; this is not `SchemaManager::toJSON()`. Its local auth helper permits requests when middleware is missing or disabled. Direct helpers and runtime host registration have separate trust boundaries. See the [server roadmap](ROADMAP.md). |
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
| MCP `get_entity` | [`toolGetEntity`](mcp_server.cpp) reads the supplied key directly, parses a found value as JSON, and returns success with null value on a miss. Network MCP removes this tool, but standalone registration and protections differ. | Network MCP's existing admin/peer gate is not tenant/collection authorization. Removal by tool name does not remove other calls to the helper. |
| MCP `kg_node_properties` | The default graph tool remains registered after the five named network removals and first passes `node_id` to `toolGetEntity` as a raw key; identifiers are limited to 1024 bytes without control characters, but the optional `collection` does not scope that read. It tries AQL only after a null result and returns a helper error without fallback. | Follow the [server P0](ROADMAP.md) for per-resource authorization and real-ingress tests. Do not claim unprotected external reachability. |
| JSON wire `GET` | [`Session::handleGet`](../network/wire_protocol_server.cpp) reads `collection:key` directly; a missing optional becomes `found=false`, and non-JSON data is returned as a string. | Shared-token session check does not establish trusted per-collection authorization. See the [network roadmap](../network/ROADMAP.md). |
| Protobuf wire `GET` | [`handle_get`](../themis/wire_protocol_server.cpp) validates collection/UUID but returns 503 for disconnected storage instead of reading an entity. | The separate session authentication gap is tracked in the [themis roadmap](../themis/ROADMAP.md); this row does not imply a running listener. |
| JSON RPC `get` | [`handleGetInternal`](rpc/rpc_service_impl.cpp) forms `collection:model:uuid`, parses JSON and returns `found=false` for an unsuccessful boolean read. | `dispatch` assigns `rpc:read`; absent or disabled auth middleware permits access on its local path. Direct handler and host publication must be considered separately. |
| Built-in gRPC `GetDocument` | [`GetDocument`](../api/themisdb_grpc_service.cpp) uses namespaced `entity:collection:key` inside a transaction. Outside a transaction it first tries `collection/key`, then `entity:collection:key`; the former wins if both exist. | `ServerContext` is unused in the inspected handler; host-level authentication/authorization must be verified separately. Returned errors and gRPC status are not equivalent to HTTP status. |

Existing source tests are not cross-ingress evidence: the MCP
[`EntityDelete` test](../../tests/test_mcp_integration.cpp) expects an error
after a delete even though the current missing-key helper returns success/null;
the network [tool-removal test](../../tests/server/test_mcp_network.cpp)
checks the five removed names, not indirect graph reads. The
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
