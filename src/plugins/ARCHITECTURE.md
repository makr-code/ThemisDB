---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Plugins module architecture

The module contains several related but distinct extension surfaces. Its
primary native path is the manifest-backed `PluginManager`; the typed
`PluginRegistry`, signed catalog, OCI client, health monitor, hot-plug monitor,
RPC registry, and optional WASM loader are separate components. Public
declarations are in [`../../include/plugins/`](../../include/plugins/).

## Provider / consumer boundary

**Current:** [`PluginManager`](../../include/plugins/plugin_manager.h)
provides discovery and lifecycle operations; plugin instances provide
their own domain interfaces. The manager consumes the acceleration binary
verifier and edition/license services. As concrete examples,
[`ToolRegistry`](../llm/ai_orchestrator.cpp) loads tool plugins and
[`ExportApiHandler`](../server/export_api_handler.cpp) requests an exporter
from the manager. The HTTP handler is composed for
`POST /api/v1/export/jsonl_llm`, but `PluginManager::loadPlugin` only resolves
an entry already populated by `scanPluginDirectory`. The inspected server
bootstrap does not perform that discovery, and the JSONL manifest declares
`auto_load: false`; successful route-time availability is therefore not
established. Track this host boundary in
[SVR-EXT-02](../server/ROADMAP.md#in-progress). Instances returned by the
manager are manager-owned. Capability snapshots and escalation checks are
not per-invocation sandboxing.

The separate [`rpc_grpc` plugin](../rpc_grpc/ARCHITECTURE.md) is loadable
through its exported `createPlugin` factory, but generic plugin loading does
not create or publish its `GRPCServer`. Semantic references to
`IRPCPlugin::createServer()` resolve to the interface, implementation and test
callers only; no in-tree production caller was found. The built-in gRPC
service in `main_server.cpp` belongs to `src/api` and is not a consumer of
this plugin. Track explicit RPC publication and service ownership in
[`RPC-FLOW-04`](../rpc_grpc/ROADMAP.md#in-progress).

The SAGA audit HTTP surface uses the prospective external
[`ISagaAuditProvider`](../../include/plugins/saga_audit_provider.h) boundary.
`HttpServer` admits one version-matched provider before publication and retains
only the provider identity. It owns authentication and route dispatch, not
SAGA persistence, integrity semantics, producer wiring or plugin lifecycle.
No external implementation is currently provisioned in this checkout, so the
server returns HTTP 503 rather than constructing an in-tree fallback. The public
C++ contract is the only in-tree SAGA HTTP provider surface until an approved
external repository supplies and operates the plugin.

**Target:** Plugin-provided operations follow the same provider/consumer
contract as statically linked operations and server modules. Artifact admission
does not publish an operation or authenticate its caller. The host explicitly
composes and authorizes capabilities at each transport, coordinates in-flight
work and destroys instances before unloading their libraries. Untrusted native
code needs an enforced process boundary; a C++ interface or valid signature
does not confine it. See the [cross-module design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#extension-and-trust-boundaries-proposed)
and [ROADMAP.md](ROADMAP.md).

## Native manifest load dataflow

```mermaid
flowchart LR
  A["plugin.json"] --> B["scanPluginDirectory / manifest parser"]
  B --> C["manager entry + dependency declarations"]
  C --> D["loadPlugin(name): dependency and edition/license checks"]
  D --> E["manifest and binary validation"]
  E --> F["platform loader: dlopen / LoadLibrary"]
  F --> G["createPlugin()"]
  G --> H["initialize(config)"]
  H --> I["loaded entry + frozen capability snapshot"]
  I --> J["manager-owned instance returned to caller"]
```

`PluginManager::loadPlugin(name)` is the manifest-backed route. It validates
the manifest name/schema and applicable policy before activation; dependencies
are loaded before the requested plugin. The plugin exports `createPlugin` and
`destroyPlugin` (normally via `THEMIS_PLUGIN_IMPL`). Initialization failure
rolls back the new instance; successful initialization captures the reported
capabilities. Capability negotiation and explicit escalation checks are
separate operations, not implicit per-call checks.

## Other surfaces and trust distinctions

```mermaid
flowchart LR
  O["OCI reference"] --> P["registry manifest and binary layer"]
  P --> Q["layer media type + SHA-256 digest"]
  Q --> R["cache path"]
  R --> S["loadPluginFromPath"]
  S --> T["binary verifier + native library loading"]
```

- `loadPluginFromPath(path, config)` does not parse `plugin.json`; it therefore
  does not apply manifest edition/license rules.
- `loadPluginFromOci(...)` retrieves and digest-checks an OCI plugin layer, then
  uses the explicit-path loader. A digest check does not authenticate a
  publisher.
- `SignedPluginRepository` verifies catalog entries with pinned Ed25519 keys.
  This separate API is not automatically used by each manager load path.
- `PluginRegistry` stores typed factories; it is not the manager's
  manifest-backed loaded-instance map.
- `PluginHotPlugMonitor` maps filesystem events to manager operations.
  Monitoring is disabled by default; enabling it can cause automatic operations
  according to its configuration.
- `PluginHealthMonitor` tracks registered `ISelfHealingPlugin` pointers and may
  invoke recovery. The caller owns the pointer lifetime.
- `PluginMetricsCollector` takes and publishes a snapshot to an `IMetrics`
  sink; its caller controls collection cadence.
- `loadWasmPlugin()` checks its expected hash and runtime license gate. The
  loader supports a registered `WasmPluginLoadFn`; built-in Wasmtime/WasmEdge
  paths require their compile-time runtime support. These source facts do not
  establish a general sandbox or isolation guarantee.

For threat and signature semantics, see [`TRUST.md`](./TRUST.md); for function
signatures and return behavior, see [`API.md`](./API.md).

## Visible implementation dependencies

`plugin_manager.cpp` uses plugin-local interfaces, the acceleration
`PluginSecurityVerifier`, edition/runtime-license gates, utility logging and
tracing, JSON, OpenSSL, and platform shared-library APIs. OCI retrieval uses
libcurl, JSON, and OpenSSL. This is a source-visible dependency summary, not a
complete link graph.

The examples above and [`bindSagaOrchestratorFromPlugin`](../transaction/saga_plugin_bridge.cpp)
show specific consumers, not an exhaustive production-wiring inventory.
Verify host construction, build gates and invocation before claiming any of
these paths is active in a deployment.

## Build, test, and benchmark boundaries

- `tests/plugins/CMakeLists.txt` discovers `test_*.cpp` and registers focused
  unit-test targets when `THEMIS_BUILD_TESTS` and the test dependencies are
  enabled. See [`../../tests/plugins/README.md`](../../tests/plugins/README.md).
- `benchmarks/plugins/CMakeLists.txt` registers
  `bench_plugins_release_gates` when `THEMIS_BUILD_BENCHMARKS` is enabled. Its
  current cases measure error-code casts/dispatch and registration-descriptor
  allocation, not end-to-end plugin load latency. See
  [`PERFORMANCE_EXPECTATIONS.md`](./PERFORMANCE_EXPECTATIONS.md).
- Source presence or target registration does not establish a successful
  build, test run, benchmark result, or production-readiness status.
