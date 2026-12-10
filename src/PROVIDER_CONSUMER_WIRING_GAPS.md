---
Author: "ThemisDB Contributors"
Created: "2026-12-05"
Last Updated: "2026-12-10"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Provider / Consumer Wiring Gaps

## Purpose

This document separates three states that must not be conflated:

1. **Provider implemented**: a typed class, interface or handler exists.
2. **Consumer implemented**: a caller or transport route exists in source.
3. **Production wiring verified**: the host constructs, injects, activates,
   authorizes and tears down both sides in the supported build/profile.

A declared interface or a passing unit test is provider/consumer evidence,
not by itself proof of production wiring.

## Scope and evidence rule

The matrix is source-backed by the listed implementation and architecture
files. It does not claim runtime execution, benchmark, sustained-load or
release-readiness results. Items marked `partial` require a host, route,
injection point or lifecycle owner. Items marked `isolated` have a real API
but no source-established production consumer.

## Repository-wide module coverage

The complete source-path inventory contains 72 top-level `src/` paths: 69
code-bearing paths, three documentation-only paths, and 392 direct
include-derived module edges. The counts below are a static dependency
classification from the [cross-module integration inventory](../docs/architecture/MODULE_INTEGRATION_CONTRACTS.md#direct-dependency-inventory),
not proof that a provider is constructed or a consumer executes it:

- **50 paths have both incoming and outgoing include edges:** `acceleration`,
  `access_model`, `analytics`, `api`, `aql`, `auth`, `cache`, `cdc`, `config`,
  `content`, `core`, `distributed_knowledge`, `document`, `ethics_ai`,
  `exporters`, `geo`, `governance`, `gpu`, `graph`, `importers`, `index`,
  `ingestion`, `llama_cpp`, `llm`, `maintenance`, `metadata`, `network`,
  `observability`, `performance`, `plugins`, `projects`, `prompt_engineering`,
  `query`, `rag`, `replication`, `scheduler`, `security`, `server`, `sharding`,
  `storage`, `temporal`, `tensor`, `themis`, `timeseries`, `toolbox`, `training`,
  `transaction`, `updates`, `utils`, `voice`.
- **15 paths have outgoing but no direct incoming include edges:** `ai`,
  `base`, `chimera`, `distributed_tensor`, `failover`, `image_analysis`,
  `llm_wiki`, `onnx_clip`, `process`, `rpc_grpc`, `scraper`, `search`,
  `stable_diffusion`, `user_storage_encrypted`, `whisper`.
- **7 paths have no direct include edges:** `ai_working`, `chaos`, `evaluation`,
  `execution`, `llm_streaming`, `retrieval`, `vector_search`. `ai_working`,
  `llm_streaming` and `vector_search` are documented as non-runtime paths;
  the other four are code-bearing and need their intended standalone,
  test-only or host-owned role stated before treating the lack of include
  edges as a production wiring defect.

**E2E conclusion: not proven for all modules.** The 17 `WR-*` rows below are
targeted, source-traced gaps, not a complete set of 69 code-bearing
module-by-module runtime tests. Include edges show compile-time coupling only;
they do not prove typed calls, host construction, injection, activation,
authorization, operation outcomes or shutdown. The repository-wide symbol
usage map is explicitly best-effort and was generated on 2026-04-20, so it is
a discovery aid rather than current runtime evidence. A module may
intentionally be a leaf provider or consumer; its role and host owner must be
explicit rather than forcing every module into a bidirectional dependency.

## Sequential module review: storage to host

The current review layer follows the production dependency path
`storage -> transaction -> index -> query -> server`. The module roadmaps
contain source-backed acceptance tasks; their presence does not mean the gates
or all-module E2E tests have passed. Keep the implementation direct and typed:
make ownership, errors, activation and operation outcomes explicit without
adding pass-through wrappers or a universal service registry.

| Module | Best-practice closure target | Canonical implementation/evidence plan |
|---|---|---|
| Storage | Preserve RocksDB failure identity through wrapper, `StorageEngine`, MVCC and history; define shared-database MVCC key/clock identity and transaction/close ordering. | [Storage roadmap](storage/ROADMAP.md): `P0: Preserve RocksDB failure identity`, `P1: Define MVCC key and clock identity`, and `P0: Define transaction lifetime and close ordering`. |
| Transaction | Keep one terminal decision owner and explicit success/failure/unknown cleanup outcomes; bind history and required operations through the production manager rather than optional or hidden fallbacks. | [Transaction roadmap](transaction/ROADMAP.md): transaction finalization, production history composition, and operation enlistment acceptance. |
| Index | Use one checked uniqueness/concurrency protocol across direct, batch and transaction writes; publish rebuilt indexes only after complete construction and preserve backend failures. | [Index roadmap](index/ROADMAP.md): staged-write/conflict visibility, unique-index scan errors, read failure propagation and complete publication/rebuild tasks. |
| Query | Make the declared injected providers execute on every supported DI path; preserve backend, cancellation, deadline, truncation and partial-result outcomes instead of returning empty/success-shaped results; establish whether query-result caching is production-wired. | [Query roadmap](query/ROADMAP.md): executable `QueryEngine` DI, terminal outcomes/resource budgets, collection authorization, and query-result cache ownership/injection. |
| Server | Keep `main_server.cpp` as the composition root; stop ingress and process-owned workers before releasing borrowed providers, then close shared storage once. Aggregate actual transport/provider readiness and enforce authorization at the host boundary. | [Server roadmap](server/ROADMAP.md): process-worker/storage shutdown, partial-startup unwind, host readiness and transport authorization. The current [server architecture](server/ARCHITECTURE.md) and [sharding architecture](sharding/ARCHITECTURE.md) now reflect the source shutdown order; bounded close and complete process E2E remain open. |

These are module-specific closure targets, not a declaration that the five
modules are runtime-verified end to end. Continue outward from this layer only
after each provider/consumer/host edge has source evidence and a test at the
real activation boundary; keep the remaining module paths individually
tracked rather than inferring their status from include counts.

### Storage-to-tensor projection branch

The `ITensorStorageBackend::visitPrefixSnapshot()` provider is consumed by
`AdapterRepository::forEachAdapterSnapshot()`, which the opt-in
`sharding.tensor_projection_publisher` path in `main_server.cpp` streams into a
tenant-scoped fingerprint graph for `LocalProjectionPublisher`. Activation requires the
distributed-tensor RPC adapter build capability, explicit publisher
configuration and an enabled fragment RPC server. This is source evidence for
the provider/consumer/host path, not proof of successful production startup or
publication. The adapter test covers atomic multi-record reads and reopen;
the distributed-tensor roadmap records its isolated Windows CTest pass, but
not that host path. The visitor enforces configurable record, serialized-byte,
elapsed-time, cancellation, aggregate decoded-train and per-record
decoded-train limits. Decoded limits are checked before vector allocations but
exclude allocator overhead and graph-derived state. Its exact-boundary and
cancellation regressions are not yet runtime-validated.
The [tensor roadmap](tensor/ROADMAP.md) tracks those validation gates and
unmeasured peak-memory behavior; the [distributed-tensor roadmap](distributed_tensor/ROADMAP.md)
tracks source-revision identity and host-publication evidence.

| Gap ID | Module / chain | Provider implemented | Consumer / host evidence | Wiring state | Source evidence | Required closure |
|---|---|---|---|---|---|---|
| `WR-01` | PostgreSQL wire | `PostgresSession` and SQL translation/session types exist | Feature compiles; no host acceptor or `PostgresSession` construction found | **isolated** | `src/server/postgres_session.cpp`, `src/server/ARCHITECTURE.md` | Add a bounded listener/host owner or remove/disable the endpoint contract; execute authentication and real SELECT/mutation E2E tests |
| `WR-02` | Built-in gRPC query/search | `ThemisDBGrpcService` implements AQL, vector and full-text RPCs | `main_server` injects a host-owned AQL adapter and conditionally injects `AuthMiddleware`, but passes an empty `IVectorIndex`; document calls enforce bearer scopes, query/search calls do not invoke that authorizer | **partial** | `src/api/themisdb_grpc_service.cpp`, `src/main_server.cpp`, `src/api/ARCHITECTURE.md`, `tests/api/test_api_grpc_search_cancellation.cpp` (source cases; current Windows Debug target links no tests) | Keep AQL host-owned; either wire a vector provider or report vector methods unavailable; add principal/tenant/collection authorization for query/search, repair and execute the search test target, and add real host E2E evidence |
| `WR-03` | Standalone gateway | `APIGateway`/`DistributedGateway` are implemented | Source scan found definitions but no production construction/call site under `src/`; concrete construction is limited to examples/tests, while active HTTP ingress is `HttpServer` | **isolated** | `src/server/api_gateway.cpp`, `src/server/distributed_gateway.cpp`, `src/server/ARCHITECTURE.md`, `src/server/ROADMAP.md` | Follow `SVR-APIGATEWAY-REMOVE-01`: complete the bounded external API-impact check, then remove if no contract/consumer exists or explicitly designate and wire the supported ingress; do not infer production availability from build inclusion or tests |
| `WR-04` | SAGA audit | `SAGALogger`, `SAGAApiHandler`, batch routes exist | `HttpServer` constructs both, but no production `SAGALogger::logStep()` producer found | **broken** | `src/utils/saga_logger.cpp`, `src/server/saga_api_handler.cpp`, `src/server/http_server.cpp` | Define one producer boundary and persisted contract; align compactor/replayer and HTTP status/error semantics |
| `WR-05` | History/conflict | `HistoryManager`, `ConflictManager` and transaction hooks exist | `TransactionManager` only stages history when an optional borrowed pointer is configured; no production setter binding found | **partial** | `src/storage/history_manager.cpp`, `src/storage/ARCHITECTURE.md`, `src/transaction/ARCHITECTURE.md` | Establish owned production binding, checked writes, timestamp/sequence identity and unavailable/error behavior |
| `WR-06` | CDC outbox, Kafka and materialized views | `TransactionManager::stageEntityPut/Erase` stages outbox records with entity/index mutations; Kafka and materialized-view APIs exist | Entity handlers also append best-effort feed events after commit; no production `OutboxRelay`/Kafka producer lifecycle or materialized-view subscription was found. Outbox staging is not gated by HTTP `feature_cdc`; handler events lack the relay's `_cdc_outbox_sequence`, so enabling the relay can duplicate them | **partial** | `src/transaction/transaction_manager.cpp`, `src/server/entity_api_handler.cpp`, `src/cdc/outbox.cpp`, `src/cdc/ARCHITECTURE.md`, `src/cdc/ROADMAP.md` | Choose one capture/publication path per ingress, define feature-off semantics, own relay lifecycle and durable retry/checkpoint behavior, test duplicate handling/recovery and measure shared-sequence contention |
| `WR-07` | Query execution primitives | Scheduler and bounded worker pool are implemented | `HttpServer` constructs and tears them down, but no production request/subscriber submits work or connects scheduler dequeue to pool dispatch; semantic references to `QueryScheduler::enqueue/dequeue/reportCompletion` are absent, and `WorkStealingThreadPool::submit` references are limited to its forwarding overload and tests. AQL dispatch remains direct through `QueryApiHandler` | **partial** | `src/server/http_server.cpp`, `src/execution/ARCHITECTURE.md`, `src/execution/ROADMAP.md`, `tests/integration/test_resource_pooling.cpp` | Follow the execution roadmap: keep the primitives component-only until a host-owned scheduler-to-pool contract is approved; then verify request admission, rejection, cancellation, completion and shutdown through real ingress, or remove unused host construction |
| `WR-08` | Metadata catalog, constraints and AQL adapter | `DistributedMetadataCatalog`, `SchemaConstraints`, and `aql::fromTableSchema` exist | Catalog/router are test-only in-memory compositions. `HttpServer` loads and injects `SchemaConstraints` into `SchemaApiHandler` and the consistency checker; the batch-validation route calls `enforce()` on supplied rows but does not persist them. The entity-write path does not call `enforce()`. `fromTableSchema` has no production call site | **partial** | `src/metadata/ARCHITECTURE.md`, `src/metadata/ROADMAP.md`, `src/server/http_server.cpp`, `src/server/schema_api_handler.cpp`, `src/server/entity_api_handler.cpp` | Keep the three contracts distinct: decide whether the distributed catalog gets a production owner or is retired; keep or connect the AQL adapter; and distinguish explicit validation from DML enforcement. If constraints must govern writes, integrate typed validation at the authoritative writer with the revision/commit contract in `META-CONTRACT-03`. Preserve partial/non-atomic catalog-sync semantics unless atomic publication is implemented |
| `WR-09` | AQL host execution/admission | `LLMAQLHandler` generates NL-to-AQL candidates; query-owned SQL/Cypher transpilers also exist | `QueryApiHandler` parses caller-supplied AQL but does not consume LLM output. MCP `toolQuery` does execute SQL/Cypher-transpiled AQL directly through `executeAql()`; no production caller of `LLMAQLHandler::translateNLToAQL()` was found, and MCP lacks collection-level query policy | **partial** | `src/aql/ROADMAP.md`, `src/aql/ARCHITECTURE.md`, `src/server/mcp_server.cpp`, `src/server/ARCHITECTURE.md`, `src/server/ROADMAP.md` | Keep the paths distinct: track any approved LLM-output host handoff under `AQL-FUNC-03`; preserve MCP SQL/Cypher execution but close its collection-policy/admission gap under `SVR-QUERY-AUTH-01`; test each registered ingress. Query-module AST translation is not a consumer of the LLM NL-to-AQL API |
| `WR-10` | Observability profiling | `QueryProfiler`, profiling handler and OTLP classes exist | No production query-profiler producer or server-to-OpenTelemetry wiring found | **partial** | `src/observability/ARCHITECTURE.md`, `src/observability/ROADMAP.md` | Define active tracing/diagnostics host, producer lifecycle, export loss and shutdown semantics |
| `WR-11` | Observability alerting | `DefaultAlertmanager` and `AlertingEngine` are implemented | Production uses `DefaultAlertmanager` directly; rule engine has no host feed/evaluation lifecycle | **isolated** | `src/observability/ARCHITECTURE.md`, `src/observability/ROADMAP.md` | Choose an active notification design or document library-only status; test delivery/retry/resolve/missing-metric behavior |
| `WR-12` | Distributed knowledge | Injected merger, feedback, federation and distillation dependencies exist | No production setters/constructors/routes were found | **isolated** | `src/distributed_knowledge/ARCHITECTURE.md`, `src/distributed_knowledge/ROADMAP.md` | Add host-owned lifetime/injection and an explicit transport/API/authorization contract |
| `WR-13` | Ethics AI | Selection/router/LDM helpers and plugin interfaces exist | Plugin/discourse flow does not call several helpers and lacks real LLM/retrieval injection | **partial** | `src/ethics_ai/ARCHITECTURE.md`, `src/ethics_ai/FUTURE_ENHANCEMENTS.md` | Either wire approved helpers and providers or mark them non-production; remove deterministic fallback claims from runtime |
| `WR-14` | Scraper | Canonical `src/scraper` provider, writer, evaluator, renderer and API dependencies exist; `plugins/scraper` separately declares the same static target from a divergent source tree | Root CMake adds `src/scraper` first and skips the guarded plugin copy; the HTTP handler is compiled/dispatched conditionally but initialization is skipped without a durable writer. No loaded scraper-plugin path or active route is established | **isolated** | `src/scraper/ARCHITECTURE.md`, `src/scraper/ROADMAP.md`, `src/scraper/CMakeLists.txt`, `plugins/scraper/CMakeLists.txt`, `plugins/CMakeLists.txt`, `cmake/CMakeLists.txt`, `src/server/http_server.cpp`, `tests/scraper/CMakeLists.txt` | Resolve duplicate source/target ownership after a bounded external-consumer check; keep one canonical target, then establish host admission, durable writer, cancellation, egress/auth and real network/test lifecycle |
| `WR-15` | Plugin/base lifecycle, including RPC plugin publication | `ModuleLoader`, `HotReloadManager`, `PluginManager`, registry, sandbox and `rpc_grpc` factory exist | HTTP injects loader but not hot-reload manager; `PluginManager` can load the RPC plugin artifact, but no production caller invokes `IRPCPlugin::createServer()` or publishes its services; explicit/manifest/OCI/catalog/WASM paths have distinct policy | **partial** | `src/base/ARCHITECTURE.md`, `src/plugins/ARCHITECTURE.md`, `src/rpc_grpc/ARCHITECTURE.md`, `src/rpc_grpc/ROADMAP.md`, `src/server/ROADMAP.md` | One approved load-path/publisher matrix, an explicit RPC-server/service publication consumer, bounded in-flight unload and process isolation decision |
| `WR-16` | Kubernetes operator | CRD, StatefulSet, Service, ConfigMap and PDB reconciliation exist | `go test ./internal/controller` passed (2026-12-06, 0.211s), but reconciler integration uses controller-runtime `fake.Client` and does not start a Kubernetes Pod or ThemisDB process. No runtime consumer for `THEMISDB_*` or the ConfigMap was found; the StatefulSet mounts only the data PVC despite a controller comment claiming ConfigMap mounting. Operator ports/data differ from the Docker contract | **broken** | `operator/internal/controller/themisdb_controller.go`, `operator/internal/controller/reconciler_integration_test.go`, `operator/cmd/ARCHITECTURE.md`, `operator/cmd/ROADMAP.md`, `docker/README.md` | Align image/runtime ports, readiness, data mount and env/config/Secret precedence; resolve the stale ConfigMap source comment; verify topology with real API evidence and a deployed runtime smoke |
| `WR-17` | Query-result cache and admin control | `QueryCacheManager` composes basic/adaptive cache implementations; `AdaptiveQueryCache` exposes the admin API surface | `HttpServer` owns a separate adaptive cache for admin routes; no production `QueryCacheManager` owner or query-execution call site was found, so admin operations do not control query results | **partial** | `src/query/query_cache_manager.cpp`, `src/query/ARCHITECTURE.md`, `src/cache/ARCHITECTURE.md`, `src/server/http_server.cpp`, `tests/query/test_query_cache_manager.cpp`, `tests/query/CMakeLists.txt` | Decide library-only versus production query-result caching; if wired, directly share one production-owned instance with query execution and admin routes, then verify miss/hit, tenant separation, write invalidation and admin clear/eviction through real ingress; otherwise label the admin cache isolated and avoid active-query-cache claims |

### Training-to-Tensor adapter capability

`AdaLoraTTBridge` provides AdaLoRA-to-TT conversion and consumes the injected
`TensorNetworkStorageEngine` for serialized adapter metadata. Semantic
call-hierarchy evidence locates `exportToTT()` callers in tests only; there is
no source-established production job or serving consumer. The focused bridge
hardening CTest passes 1/1 and covers the configured storage API through its
test backend, but does not prove host activation or RocksDB restart behavior.
Treat this as a library-only capability, not a production-wired path. The
[training architecture](training/ARCHITECTURE.md) and
[training roadmap](training/ROADMAP.md) track the consumer, authorization,
provenance, resource and host-E2E gates.

## Provider / consumer result types

The matrix must classify an implementation only after checking four edges:

- **Host construction**: provider and consumer are instantiated or registered.
- **Injection**: one owner passes the exact typed dependency and lifetime.
- **Activation**: route/build/profile enables the exposed capability.
- **Operation**: a real request, workflow or worker invokes the provider through
  the consumer and handles success, deny, timeout and partial outcome.

If only one or two edges are present, the result is `partial` or `isolated`,
not `wired`.

## Cross-cutting E2E readiness dimensions

The `WR-*` rows classify source-backed provider/consumer wiring; they do not
by themselves establish release readiness. For each supported production path,
assess the following dimensions at its real activation boundary. Mark a
dimension not applicable only with an explicit scope rationale; do not infer
coverage from include edges, test registration, or a component-only fixture.

| Priority | Dimension | Minimum E2E evidence |
|---|---|---|
| P0 | Host activation and configuration | Build/profile and feature gates are recorded; the real host constructs and injects the intended provider; effective configuration and readiness report match the enabled capability. |
| P0 | Functional behavior and data integrity | A real request/workflow crosses the supported ingress and verifies primary data, indexes, derived state and externally visible outcomes together, including commit/rollback and close/reopen where persistence is involved. |
| P0 | Authentication, authorization and tenant isolation | Every enabled ingress is tested independently for allowed and denied operations, verified caller context, tenant/resource boundaries and fail-closed behavior; policy from one handler is not assumed to protect direct consumers or another transport. |
| P0 | Errors, partial outcomes and cancellation | Inject provider/storage failures and invalid input; exercise timeout, cancellation, retry and ambiguous terminal outcomes; verify no partial effect is reported as success and retries do not duplicate effects. |
| P0 | Lifecycle, shutdown and recovery | Exercise partial-startup unwind, readiness loss, request drain, worker quiescence, lease release, storage close, process interruption and restart; bound shutdown or explicitly document unbounded waits. |
| P0 | Evidence quality and provenance | Record exact build profile, flags, test/CTest name and result, backend and host boundary. Distinguish source evidence, registration, component fixture, real-ingress test and production-profile evidence; mocks do not establish production behavior. |
| P1 | Distributed behavior and compatibility | For supported multi-node paths, test coordination, replication, failover, shard movement and recovery across restart; test storage/schema upgrades, rolling compatibility and rollback against the declared compatibility contract. |
| P1 | Performance and resource bounds | Under representative sustained and concurrent workloads, measure throughput, p95/p99 latency, memory, queue/backpressure behavior and cancellation; verify explicit workload/resource limits rather than relying on microbenchmarks alone. |
| P1 | Operations and observability | Verify health/readiness, metrics, traces, audit events, actionable errors and alerts during both success and failure; exercise the documented operator/runbook recovery path. |
| P1 | Deployment and platform matrix | Verify effective configuration, secrets/TLS, data paths, ports, readiness probes and shutdown behavior across supported editions, packaging modes, operating systems and deployment manifests. |

This checklist is a common verification lens, not a second source of module
acceptance criteria. Detailed contracts and unresolved gates remain owned by
the [transaction](transaction/ROADMAP.md), [index](index/ROADMAP.md),
[query](query/ROADMAP.md), [server](server/ROADMAP.md),
[sharding](sharding/ROADMAP.md) and other affected module roadmaps. Overall
readiness must be reported as evidence-backed per path and profile; partial
coverage in one transport must not be generalized to the whole database.

## Issue packets

Each closure item shall use:

1. Scope
2. Source evidence
3. Provider and consumer files
4. Host/build/profile gate
5. Authorization and lifetime contract
6. Error/timeout/partial-outcome behavior
7. Unit/integration/real-host tests
8. Acceptance evidence and out-of-scope notes

## Priority treatment

- `WR-02`, `WR-04`, `WR-16`: fail startup/readiness or transport truthfulness
  where required production paths are silently unavailable.
- `WR-05`, `WR-06`, `WR-08`: data durability/recovery and no-loss contracts.
- `WR-12`, `WR-13`, `WR-14`, `WR-15`: authorization, trust and isolation.
- `WR-03`, `WR-07`, `WR-09`, `WR-10`, `WR-11`, `WR-17`: API or runtime composition
  decisions that should not remain parallel to the canonical host.

## Issue backlog

| Gap ID | Suggested issue title | Target milestone |
|---|---|---|
| `WR-01` | Reconcile PostgreSQL wire host listener and real database execution | v2.5.0 |
| `WR-02` | Inject a canonical query engine into gRPC AQL RPC methods | v2.5.0 |
| `WR-03` | Remove or designate the standalone gateway as production ingress | v2.5.0 |
| `WR-04` | Wire SAGA audit event production and truthful HTTP outcomes | v2.5.0 |
| `WR-05` | Bind HistoryManager and ConflictManager to production transactions | v2.5.0 |
| `WR-06` | Own CDC Kafka/materialized-view lifecycle and durable cursors | v2.5.0 |
| `WR-07` | Bind query execution scheduler/primitives to real request submission | v2.5.0 |
| `WR-08` | Close distributed catalog, metadata write-enforcement and AQL-adapter gaps | v2.5.0 |
| `WR-09` | Complete authorization-aware admission for generated and transpiled AQL | v2.5.0 |
| `WR-10` | Activate query profiling and one trace/export host contract | v2.5.0 |
| `WR-11` | Wire or explicitly retire the production alert-rule engine path | v2.5.0 |
| `WR-12` | Inject distributed-knowledge merger, feedback and federation dependencies | v2.5.0 |
| `WR-13` | Wire or retire Ethics AI layered planning and provider dependencies | v2.5.0 |
| `WR-14` | Establish scraper host, durable writer and cancellation lifecycle | v2.5.0 |
| `WR-15` | Approve plugin load paths and bounded hot-reload/unload ownership | v2.5.0 |
| `WR-16` | Align Kubernetes operator CRD fields with the real server image | v2.5.0 |
| `WR-17` | Decide and verify production query-result cache ownership and admin target | v2.5.0 |

## Non-goals

This matrix does not require every declared API to become a network endpoint.
It does not force a universal service registry or pass-through wrapper. A
component may remain library-only if activation and consumer ownership are
explicit. For HTTP/MCP/RPC/Wire, artifact admission and caller authorization
remain separate decisions.
