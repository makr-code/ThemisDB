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
| Descriptors / constraints -> entity writers, indexes and validation endpoints | Custom descriptors can replace discovered records, including declared index/count fields. Actual index authority remains `idxmeta:<table>:<column>` and its own cache; HTTP entity writes do not consult `SchemaManager`/`SchemaConstraints`. MCP `schema_validate` explicitly reports required-field-only validation. | Schema publication does not install indexes, apply defaults or enforce UNIQUE/FK constraints. The optional learning-loop call is not a schema-bound reindex acknowledgement. [META-CONTRACT-03](../metadata/ROADMAP.md) owns descriptor authority and actual write enforcement, preserving explicit differences between descriptive and enforced schema. |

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
