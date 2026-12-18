---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Endpoint Provider Self-Registration — Implementation Plan

## Status and authority

This `ai_working/` document is an execution plan, not an API contract or
release-status statement. The canonical authority remains:

- `ROADMAP.md`
- `FUTURE_ENHANCEMENTS.md`
- `src/PROVIDER_CONSUMER_WIRING_GAPS.md`
- `src/server/ROADMAP.md`
- `src/server/FUTURE_ENHANCEMENTS.md`
- `src/server/ARCHITECTURE.md`
- `include/server/server_api_contract.h`

The plan applies to the normal implementation target, `develop`. It does not
authorize public API changes, endpoint enablement, security-policy changes, a
legacy compatibility path, or a static-initialization registry.

## Objective

Replace endpoint duplication across HTTP, MCP, gRPC, and Wire with a typed
provider-contribution model:

- Each module owns the domain operation and the transport-specific adapters
  that expose that operation.
- A module contributes endpoint definitions; it does not mutate a process-global
  registry during static initialization.
- `src/main_server.cpp` remains the composition root. It owns creation,
  dependency injection, registration order, activation, authorization
  dependencies, shutdown, and provider lifetime.
- Runtime dispatch, OpenAPI metadata, capability discovery, and endpoint
  inventory consume the same registered descriptor where applicable.
- HTTP, MCP, gRPC, and Wire adapters invoke the same canonical application
  service and carry the same trusted request/authorization context.
- Artifact or descriptor admission is not permission to execute an operation.
  Authentication, tenant/collection policy, rate limits, deadlines, and audit
  remain separate host-enforced gates.

## Non-goals

- Do not create one universal `void*` service locator or a process-global
  self-registration macro.
- Do not turn every library-only module into a network-facing module.
- Do not move storage, query, index, transaction, or transport internals behind
  generic pass-through wrappers.
- Do not add compatibility aliases, shadow routes, hidden fallbacks, or
  dual-registration paths.
- Do not silently enable HTTP, MCP, gRPC, or Wire endpoints that are currently
  disabled by feature or security policy.
- Do not make OpenAPI registration activate production dispatch.
- Do not migrate PostgreSQL, MQTT, HTTP/2, HTTP/3, WebSocket, or GraphQL by
  assumption; include them only after their host boundary is source-verified.

## Verified baseline

1. HTTP production routing is centrally duplicated across:
   - the `Route` enum in `src/server/http_server.cpp`;
   - `classifyRoute()`;
   - the dispatch `switch`;
   - the `route_auth_policy.inc` authorization inventory;
   - the independent `HttpServer::getRegisteredEndpoints()` list.
2. The OpenAPI `RouteRegistry` stores metadata only. A route registered there
   is not installed in the runtime dispatcher.
3. MCP already has mutable tool/resource/prompt registries, but all default
   registrations and handlers are centralized in `src/server/mcp_server.cpp`.
4. Network-hosted MCP constructs separate storage/index/query collaborators
   instead of consistently reusing the host-owned provider identities.
5. `GrpcApiServer::registerService()` is available, but the production host
   currently builds and registers the WAL and ThemisDB gRPC services directly
   with `grpc::ServerBuilder`.
6. `src/network/wire_protocol_server.cpp` dispatches opcodes through a hard-coded
   switch. `src/themis/wire_protocol_server.cpp` has a `MessageDispatcher`
   registry, but no production registration call site was found.
7. `plugins::rpc::RPCServiceRegistry` is a global name-to-`void*` map and is
   currently not a suitable typed endpoint contract.
8. `src/server/ARCHITECTURE.md` currently identifies `HttpServer` as the active
   client boundary and `src/main_server.cpp` as the production composition root.

## Target architecture

### Registration contract

Introduce small, typed transport contribution contracts instead of one global
universal registry:

- `HttpEndpointContribution`
  - immutable method/path descriptor;
  - handler binding;
  - authorization policy identifier;
  - request/response schema metadata;
  - feature/edition activation predicate;
  - capability/discovery metadata.
- `McpEndpointContribution`
  - tool, resource, or prompt descriptor;
  - typed wrapper to a canonical operation service;
  - trusted request-context adapter;
  - approval/admission classification;
  - network-availability policy.
- `GrpcEndpointContribution`
  - fully typed generated-service object or owner/factory;
  - service identity and lifecycle owner;
  - transport admission metadata.
- `WireEndpointContribution`
  - typed opcode range or exact opcode;
  - decoder and operation handler;
  - connection/authentication requirements;
  - worker-pool/direct-dispatch policy.

### Provider API

Each participating module exports an explicit contributor method, conceptually:

```cpp
void registerEndpoints(EndpointRegistrationContext& context);
```

The method accepts only host-owned registries and injected providers. It does
not access a global server, construct the listener, or start worker threads.
The exact overload or per-transport interface must be decided during the
API-contract phase to preserve build gates and avoid server-module dependency
cycles.

### Ownership model

- `main_server.cpp` creates canonical application providers.
- `main_server.cpp` constructs module contributors and passes dependencies.
- Contributors register descriptors into per-transport registries.
- Registries validate collisions and freeze registration before listener start.
- Servers retain stable owners or non-owning references with a lifetime bounded
  by the composition root.
- Startup fails closed for invalid, colliding, incomplete, or unavailable
  required contributions.
- Shutdown stops ingress and dispatch work before releasing contributor
  handlers and canonical providers.

## Implementation phases

### Phase 1 — Inventory and API contract

**Goal:** Define the smallest contracts that can migrate a pilot module without
exposing transport internals to domain services.

Tasks:

- [ ] Build a machine-readable endpoint inventory for runtime routes, OpenAPI
      metadata, MCP tools/resources/prompts, gRPC services, and Wire opcodes.
- [ ] Mark each endpoint with owner module, canonical operation service,
      provider identity, authorization policy, feature gate, edition gate,
      readiness requirement, and lifecycle owner.
- [ ] Compare `Route`, classifier paths, dispatcher cases, auth policies,
      OpenAPI routes, and `getRegisteredEndpoints()`; record all mismatches.
- [ ] Select one low-risk pilot module with an existing handler and stable
      tests. Preferred candidates are monitoring/health or a narrow graph/read
      operation; avoid vector, mutation, AI approval, and distributed state for
      the first slice.
- [ ] Define the registration interfaces and result/error types in public
      headers, including Doxygen ownership, thread-safety, failure, duplicate,
      and pre/post-freeze behavior.
- [ ] Decide whether endpoint contributions live in each module's source or in
      thin module-owned adapter files. Keep domain headers transport-neutral.
- [ ] Add an ADR-style architecture decision in the server/module documentation
      before changing runtime code.

Acceptance:

- Every inventoried production endpoint has one named owner.
- No proposed contributor owns a listener, authentication subsystem, or
  process-global state.
- Registration contracts are typed and reject duplicates rather than
  silently replacing entries.
- The pilot has equivalent public behavior and a clear canonical provider.

### Phase 2 — Registry infrastructure and HTTP parity

**Goal:** Introduce a single HTTP descriptor path without exposing routes from
the new infrastructure until parity is proven.

Tasks:

- [ ] Implement typed descriptor storage and collision detection.
- [ ] Add a freeze operation that makes mutation after listener activation
      impossible.
- [ ] Add path/method normalization and reject conflicting static/parameter
      routes.
- [ ] Bind runtime handler dispatch, authorization lookup, OpenAPI metadata,
      and endpoint discovery to the registered HTTP descriptor.
- [ ] Convert the `RouteRegistry` from metadata-only registration to a shared
      descriptor source or explicitly compose it with the runtime registry;
      remove neither behavior nor source-of-truth duplication until parity
      tests pass.
- [ ] Migrate the pilot module to contribute HTTP endpoints explicitly from
      `main_server.cpp`.
- [ ] Add fail-closed startup errors for missing required handlers, duplicate
      method/path pairs, missing authorization policy, missing request schema,
      and unresolved feature gates.
- [ ] Keep removed/disabled endpoints absent from runtime and discovery.

Acceptance:

- Pilot HTTP route behavior is byte-compatible at the public response-contract
  level, including status and required headers.
- Runtime dispatch, `getRegisteredEndpoints()`, route policy lookup, and OpenAPI
  contain the same pilot route set.
- A duplicate endpoint aborts registration/startup deterministically.
- Registration is safe before freeze and rejected after freeze.

### Phase 3 — Canonical application services and MCP migration

**Goal:** Remove transport-owned duplicates by binding MCP contributions to the
same canonical provider identities used by HTTP.

Tasks:

- [ ] Inventory MCP tool/resource/prompt handlers that duplicate HTTP/gRPC
      behavior.
- [ ] Extract transport-neutral application operations for the pilot and a
      read-only MCP operation before addressing mutations.
- [ ] Inject canonical storage, index, query, schema, and audit providers from
      the host into `McpServer`; remove per-transport provider duplication only
      after behavior tests establish parity.
- [ ] Move default MCP contribution declarations into their owning modules.
- [ ] Preserve the current network-denied tool allowlist until tenant,
      collection, identity, delayed-approval, and revocation gates pass.
- [ ] Attach trusted authenticated context to MCP operation execution; never
      derive identity from tool JSON arguments.
- [ ] Move tool schemas, resources, and prompts into the same contribution
      objects as their handlers so names and schemas cannot drift.
- [ ] Verify module-contributed MCP tools survive `start()` deterministically and
      do not overwrite built-in or other module entries.

Acceptance:

- MCP and HTTP call the same canonical application operation for the migrated
  read path.
- No migrated tool receives a separate unscoped manager or silent local
  fallback.
- Unsafe tools remain absent from network registries.
- Tenant/collection authorization and approval behavior are unchanged or more
  restrictive.
- Tool registration, listing, dispatch, schema, and documentation all use one
  contribution definition.

### Phase 4 — gRPC and Wire migration

**Goal:** Use the contribution model for typed service and opcode registration
without unifying unlike transport semantics.

Tasks:

- [ ] Route `ThemisDBGrpcService` and WAL service registration through the typed
      gRPC contribution registry.
- [ ] Decide the production server implementation: either complete
      `GrpcApiServer` and use it, or remove the unused duplicate server path
      before adding service contributors. Do not maintain two parallel host
      builders.
- [ ] Preserve gRPC TLS/mTLS setup, message limits, build flags, service
      lifetime, and startup failure behavior.
- [ ] Bind gRPC resource authorization and provider identities to the same host
      composition used by HTTP.
- [ ] Replace the network Wire opcode switch in bounded slices with registry
      lookup.
- [ ] Treat opcode registration as a compile-time-visible or startup-validated
      complete inventory; reject gaps for mandatory opcodes and all duplicates.
- [ ] Preserve worker-pool scheduling choices per Wire contribution.
- [ ] Reconcile or retire the separate `src/themis` Wire dispatcher only after
      source tracing proves which implementation is used by each build/profile.
- [ ] Migrate read operations before mutation, transaction, cursor, and stream
      operations.

Acceptance:

- Exactly one gRPC host builds and starts production services.
- Every registered gRPC service has explicit ownership and teardown.
- Every supported Wire opcode has exactly one registered handler.
- Unknown Wire opcodes retain the existing protocol error behavior.
- Direct and worker-pool handlers preserve authorization, payload bounds,
  cancellation, and response framing.

### Phase 5 — Remove duplicate inventories

**Goal:** Delete redundant route definitions only after all relevant
equivalence tests pass.

Tasks:

- [ ] Generate OpenAPI and endpoint capabilities from frozen descriptors.
- [ ] Remove migrated enum/classifier/switch branches and independent endpoint
      list entries.
- [ ] Replace the old `RPCServiceRegistry` only for endpoint use after consumers
      are inventoried; retain no `void*` endpoint path.
- [ ] Remove the duplicated gRPC service-builder path after the selected host
      passes production-process tests.
- [ ] Re-run endpoint inventory comparison after every module migration batch.
- [ ] Keep a module-specific migration manifest with old/new owner and public
      compatibility status.
- [ ] Update `src/server/ARCHITECTURE.md`, module architecture pages, API
      contracts, roadmaps, and provider/consumer gap records with measured scope.

Acceptance:

- No migrated endpoint appears in multiple manually maintained inventories.
- OpenAPI, runtime discovery, handler dispatch, and authorization derive from
  the same descriptor.
- No endpoint is removed or added solely by the refactor.
- Documentation names the actual provider, consumer, host, and lifecycle owner.

### Phase 6 — Hardening, performance, and release evidence

Tasks:

- [ ] Add startup collision, malformed descriptor, missing policy, missing
      provider, freeze, disabled-feature, and shutdown tests.
- [ ] Add process-level tests for HTTP, MCP, gRPC, and Wire through production
      listener composition.
- [ ] Add concurrency tests for registration freeze, dispatch while draining,
      provider teardown, and per-request authorization context.
- [ ] Add OpenAPI/discovery drift checks bound to the source descriptors.
- [ ] Measure hot-path impact against the pre-refactor baseline.
- [ ] Add fault injection for contributor initialization failure and partial
      transport startup; verify rollback and storage lifetime ordering.
- [ ] Retain exact build/profile/platform/provenance for executed evidence.

Performance targets:

- No more than 5% p95 regression for HTTP route dispatch and Wire opcode
  dispatch in the existing representative benchmark workloads.
- Startup registration must be bounded by descriptor count and complete within
  the existing server startup SLO after collision validation.
- No additional allocation on the steady-state hot dispatch path unless a
  retained benchmark proves the alternative is acceptable.
- No increase in per-request memory retention or result lifetime.

## Affected files — expected, not exhaustive

### New or changed public contracts

- `include/server/*endpoint*.h`
- `include/server/server_api_contract.h`
- selected `include/<module>/*.h` provider/operation interfaces
- selected `include/api/*.h` gRPC host contracts
- selected `include/network/*.h` and `include/themis/network/*.h` Wire contracts

### Composition and transport hosts

- `src/main_server.cpp`
- `src/server/http_server.cpp`
- `src/server/monitoring_api_routes.cpp`
- `src/server/mcp_server.cpp`
- `src/api/grpc_server.cpp`
- `src/api/themisdb_grpc_service.cpp`
- `src/network/wire_protocol_server.cpp`
- `src/themis/wire_protocol_server.cpp`

### Module-owned adapters

- `src/<module>/*endpoint*.cpp`
- `src/<module>/*api_handler*.cpp`
- module CMake source registration

### Tests and benchmarks

- `tests/server/`
- `tests/api/`
- `tests/network/`
- `tests/themis/`
- focused module tests for each migrated provider
- server/network benchmarks covering route and opcode dispatch

### Documentation

- `src/server/ARCHITECTURE.md`
- `src/server/ROADMAP.md`
- `src/server/FUTURE_ENHANCEMENTS.md`
- `src/server/API.md`
- affected `src/<module>/ARCHITECTURE.md`, `API.md`, and `ROADMAP.md`
- `src/PROVIDER_CONSUMER_WIRING_GAPS.md`
- `ai_context/developer_llm_wiki/MODULES_AND_APIS.md` through the governed
  refresh workflow, not as an independent hand-written source of truth

## Validation matrix

| Area | Focused validation |
|---|---|
| Descriptor contract | duplicate method/path, duplicate tool/resource, duplicate RPC/opcode, invalid provider, freeze behavior |
| HTTP | route authorization, path parameters, method mismatch, feature/edition gate, OpenAPI/discovery parity |
| MCP | tool schema/list/dispatch parity, trusted identity, tenant/collection denial, approval replay/revocation |
| gRPC | service visibility, bearer/policy denial, mTLS mode, message limits, listener startup and shutdown |
| Wire | opcode coverage, unknown opcode, malformed frame, worker dispatch, backpressure, connection drain |
| Cross-transport | one canonical provider identity, identical domain result/error mapping, no local fallback |
| Lifecycle | partial startup rollback, listener stop before provider release, storage close order, restart |
| Compatibility | public paths/names/statuses unchanged, feature-disabled behavior unchanged, no new fallback |
| Performance | pre/post p50/p95/p99, throughput, allocations, endpoint-count scaling |

## Rollout and compatibility

1. Land descriptor infrastructure and tests behind no new runtime exposure.
2. Migrate and validate one read-only pilot route.
3. Migrate HTTP metadata/discovery with route-level parity.
4. Migrate read-only MCP, gRPC, and Wire contributions before mutations.
5. Remove each old duplicate inventory only in the same change that proves the
   replacement's complete parity for that endpoint.
6. Keep destructive, index-DDL, transaction, AI approval, backup/restore, and
   shard-control paths disabled unless their existing security/lifecycle gates
   already pass independently.
7. Roll back by reverting the migration batch before publication; do not retain
   runtime fallback registration for the old and new path simultaneously.

## Risks and mitigations

| Risk | Mitigation |
|---|---|
| Static initialization order and hidden global state | No static self-registration; host calls explicit contributor methods |
| Universal registry erases type and ownership | Per-transport typed contribution contracts with explicit lifetimes |
| OpenAPI and runtime drift | One descriptor feeds metadata and dispatch after parity validation |
| Circular module dependencies | Domain service remains transport-neutral; adapters depend one-way on host contracts |
| Last-registration-wins masks collisions | Startup fails on every duplicate or ambiguous match |
| Security bypass during migration | Authorization is required descriptor data and is evaluated before dispatch |
| Split provider identities reintroduce policy drift | Host injects one canonical provider per operation and tests provider identity |
| Hot-path regression from generic lookup | Freeze to compiled/optimized indexes; benchmark before deleting old path |
| Partial-startup resource leaks | Register/freeze before binding; deterministic rollback and shutdown ownership |
| Multiple Wire or gRPC host implementations diverge | Select one production host per protocol and retire the other before broad migration |

## Definition of done

- A typed provider-contribution path exists for HTTP, MCP, gRPC, and Wire.
- Modules own their endpoint contributions, while `main_server.cpp` controls
  construction and activation.
- Canonical application providers are shared across transports.
- Runtime, authorization, OpenAPI, and discovery no longer maintain parallel
  migrated endpoint lists.
- Every migrated contribution has collision, authorization, lifecycle, and
  transport process tests.
- Existing public endpoint behavior remains unchanged unless a separately
  approved migration explicitly declares a breaking change.
- No global endpoint locator, static auto-registration, silent duplicate
  replacement, or compatibility fallback remains in the migrated paths.
- Source, API, module architecture, roadmap, and developer-wiki refreshes
  report the actual migrated scope and retained gaps.
