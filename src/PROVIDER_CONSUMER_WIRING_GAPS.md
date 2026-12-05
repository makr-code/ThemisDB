---
Author: "ThemisDB Contributors"
Created: "2026-12-05"
Last Updated: "2026-12-05"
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

| Gap ID | Module / chain | Provider implemented | Consumer / host evidence | Wiring state | Source evidence | Required closure |
|---|---|---|---|---|---|---|
| `WR-01` | PostgreSQL wire | `PostgresSession` and SQL translation/session types exist | Feature compiles; no host acceptor or `PostgresSession` construction found | **isolated** | `src/server/postgres_session.cpp`, `src/server/ARCHITECTURE.md` | Add a bounded listener/host owner or remove/disable the endpoint contract; execute authentication and real SELECT/mutation E2E tests |
| `WR-02` | gRPC AQL | `ThemisDBGrpcService` declares/implements AQL RPC shapes | `main_server` now constructs a host-owned `QueryEngine` adapter and passes it to the gRPC service; principal/collection authorization remains open | **partial** | `src/api/themisdb_grpc_service.cpp`, `src/main_server.cpp`, `src/api/ROADMAP.md`, `tests/api/test_api_grpc_search_cancellation.cpp` | Preserve the host-owned provider; add gRPC principal/tenant/collection authorization and real host E2E evidence |
| `WR-03` | Standalone gateway | `APIGateway`/`DistributedGateway` are implemented | No production `src/` construction or production ingress found; active ingress is `HttpServer` | **isolated** | `src/server/api_gateway.cpp`, `src/server/distributed_gateway.cpp`, `src/server/ROADMAP.md` | API-impact check, then remove or designate as the supported production ingress without compatibility fallback |
| `WR-04` | SAGA audit | `SAGALogger`, `SAGAApiHandler`, batch routes exist | `HttpServer` constructs both, but no production `SAGALogger::logStep()` producer found | **broken** | `src/utils/saga_logger.cpp`, `src/server/saga_api_handler.cpp`, `src/server/http_server.cpp` | Define one producer boundary and persisted contract; align compactor/replayer and HTTP status/error semantics |
| `WR-05` | History/conflict | `HistoryManager`, `ConflictManager` and transaction hooks exist | `TransactionManager` only stages history when an optional borrowed pointer is configured; no production setter binding found | **partial** | `src/storage/history_manager.cpp`, `src/storage/ARCHITECTURE.md`, `src/transaction/ARCHITECTURE.md` | Establish owned production binding, checked writes, timestamp/sequence identity and unavailable/error behavior |
| `WR-06` | CDC Kafka/materialized views | Kafka producer and materialized-view maintainer APIs exist | No host lifecycle/start/stop caller or production `Changefeed` subscription found | **isolated** | `src/cdc/ARCHITECTURE.md`, `src/cdc/ROADMAP.md` | Add host-owned start/stop and broker/feed subscription; persist cursors/checkpoints and test replay/recovery |
| `WR-07` | Query execution primitives | Scheduler and thread pool are implemented | `HttpServer` constructs/tears down both when enabled; request/subscriber submission path was not found | **partial** | `src/execution/ARCHITECTURE.md`, `src/execution/README.md` | Inject one concrete query owner, define enqueue/dequeue/error/cancel semantics and test in-flight drain |
| `WR-08` | Metadata distributed catalog | `DistributedMetadataCatalog`, `SchemaConstraints`, AQL bridge exist | Catalog/router are test/in-memory compositions; constraints/AQL bridge have no source-established production caller | **isolated** | `src/metadata/ARCHITECTURE.md`, `src/metadata/ROADMAP.md` | Bind actual RocksDB/router owners, make bulk sync atomic or explicitly partial, and wire only supported consumers |
| `WR-09` | AQL host execution/admission | SQL/Cypher/LLM translation candidates exist | Translation result has no source-established `QueryApiHandler` production handoff | **isolated** | `src/aql/ROADMAP.md`, `src/aql/ARCHITECTURE.md` | Bind canonical parser/engine/admission path and add host-level authorization/resource tests |
| `WR-10` | Observability profiling | `QueryProfiler`, profiling handler and OTLP classes exist | No production query-profiler producer or server-to-OpenTelemetry wiring found | **partial** | `src/observability/ARCHITECTURE.md`, `src/observability/ROADMAP.md` | Define active tracing/diagnostics host, producer lifecycle, export loss and shutdown semantics |
| `WR-11` | Observability alerting | `DefaultAlertmanager` and `AlertingEngine` are implemented | Production uses `DefaultAlertmanager` directly; rule engine has no host feed/evaluation lifecycle | **isolated** | `src/observability/ARCHITECTURE.md`, `src/observability/ROADMAP.md` | Choose an active notification design or document library-only status; test delivery/retry/resolve/missing-metric behavior |
| `WR-12` | Distributed knowledge | Injected merger, feedback, federation and distillation dependencies exist | No production setters/constructors/routes were found | **isolated** | `src/distributed_knowledge/ARCHITECTURE.md`, `src/distributed_knowledge/ROADMAP.md` | Add host-owned lifetime/injection and an explicit transport/API/authorization contract |
| `WR-13` | Ethics AI | Selection/router/LDM helpers and plugin interfaces exist | Plugin/discourse flow does not call several helpers and lacks real LLM/retrieval injection | **partial** | `src/ethics_ai/ARCHITECTURE.md`, `src/ethics_ai/FUTURE_ENHANCEMENTS.md` | Either wire approved helpers and providers or mark them non-production; remove deterministic fallback claims from runtime |
| `WR-14` | Scraper | Plugin, writer, evaluator, renderer and API dependencies exist | Host route/plugin load and durable writer/cancellation path are not source-established | **isolated** | `src/scraper/ARCHITECTURE.md`, `src/scraper/ROADMAP.md` | Establish host admission, durable writer, cancellation, egress/auth and real network/test lifecycle |
| `WR-15` | Plugin/base lifecycle | `ModuleLoader`, `HotReloadManager`, `PluginManager`, registry and sandbox exist | HTTP injects loader but not hot-reload manager; explicit/manifest/OCI/catalog/WASM paths have distinct policy | **partial** | `src/base/ARCHITECTURE.md`, `src/plugins/ARCHITECTURE.md`, `src/server/ROADMAP.md` | One approved load-path/publisher matrix, bounded in-flight unload and process isolation decision |
| `WR-16` | Kubernetes operator | CRD, StatefulSet, Service, ConfigMap and PDB reconciliation exist | No runtime consumer for `THEMISDB_*` or the ConfigMap; operator ports/data differ from Docker contract | **broken** | `operator/cmd/ARCHITECTURE.md`, `operator/cmd/ROADMAP.md`, `docker/README.md` | Align image/runtime ports, readiness, data mount and env/config/Secret precedence; verify topology with real API evidence |

## Provider / consumer result types

The matrix must classify an implementation only after checking four edges:

- **Host construction**: provider and consumer are instantiated or registered.
- **Injection**: one owner passes the exact typed dependency and lifetime.
- **Activation**: route/build/profile enables the exposed capability.
- **Operation**: a real request, workflow or worker invokes the provider through
  the consumer and handles success, deny, timeout and partial outcome.

If only one or two edges are present, the result is `partial` or `isolated`,
not `wired`.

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
- `WR-03`, `WR-07`, `WR-09`, `WR-10`, `WR-11`: API or runtime composition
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
| `WR-08` | Establish distributed metadata catalog and constraint consumers | v2.5.0 |
| `WR-09` | Connect SQL/Cypher/LLM translation to canonical AQL execution | v2.5.0 |
| `WR-10` | Activate query profiling and one trace/export host contract | v2.5.0 |
| `WR-11` | Wire or explicitly retire the production alert-rule engine path | v2.5.0 |
| `WR-12` | Inject distributed-knowledge merger, feedback and federation dependencies | v2.5.0 |
| `WR-13` | Wire or retire Ethics AI layered planning and provider dependencies | v2.5.0 |
| `WR-14` | Establish scraper host, durable writer and cancellation lifecycle | v2.5.0 |
| `WR-15` | Approve plugin load paths and bounded hot-reload/unload ownership | v2.5.0 |
| `WR-16` | Align Kubernetes operator CRD fields with the real server image | v2.5.0 |

## Non-goals

This matrix does not require every declared API to become a network endpoint.
It does not force a universal service registry or pass-through wrapper. A
component may remain library-only if activation and consumer ownership are
explicit. For HTTP/MCP/RPC/Wire, artifact admission and caller authorization
remain separate decisions.
