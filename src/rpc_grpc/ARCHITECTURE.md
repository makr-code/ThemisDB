---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-06"
Status: "review"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Documentation_Milestone: "DOC-WEEKLY-2026-W49"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# RPC gRPC Module Architecture

## Boundary and build flow

`src/rpc_grpc` is the runtime-loadable gRPC RPC plugin. It implements
`IRPCPlugin` and `IRPCServer` from
[`include/plugins/rpc_plugin_interface.h`](../../include/plugins/rpc_plugin_interface.h).
It is separate from the built-in API gRPC server in `src/api`.

## Provider / consumer boundary

**Current:** `GRPCPlugin` provides a `GRPCServer` to an embedding host; the
server consumes externally owned service pointers and provides a gRPC listener
to clients. The generic `PluginManager` can load the plugin artifact through
its manifest/factory path, but it returns an `IThemisPlugin`; it does not
create the RPC server or publish services. Semantic references to
`IRPCPlugin::createServer()` resolve to its declaration, implementation and
tests only; no in-tree production caller was found. A loadable artifact
therefore does not establish an active RPC listener or published operation.
The host serializes lifecycle calls and keeps services alive.
`auth_required` is a client-certificate requirement, not application-level
authorization. The optional admin listener reuses the main TLS/mTLS credential
object; plaintext is limited to development loopback binds and fails closed in
production. Build, host wiring, error and streaming limits remain distinct
from built-in gRPC.
Registration of a `grpc::Service` pointer does not by itself establish which
schema or metadata operations the host publishes.
[`tests/rpc_grpc`](../../tests/rpc_grpc/) contains test sources, not a current
release-profile pass.

**Target:** This plugin server is a peer of HTTP/MCP/wire and built-in RPC;
artifact admission alone neither publishes a service nor authorizes callers.
Require explicit registration, policy/context and safe lifetime before
exposure. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

When `THEMIS_PLUGIN_RPC_GRPC` is enabled and CMake finds gRPC, the module builds
the `themis_rpc_grpc` shared library and plugin manifest. Protobuf is required
after gRPC is found; reflection is linked only if its imported target exists.
The plugin runtime itself is implemented in `grpc_plugin.cpp` and declared in
`grpc_plugin.h`. `bidi_stream_adapter.h` is a source-local stream helper.

## Runtime flow

1. The host creates `GRPCPlugin` and obtains a `GRPCServer` through
   `createServer()`. `GRPCPlugin::initialize()` currently ignores its JSON
   argument; server settings are passed separately through `RPCServerConfig`.
2. `GRPCServer::initialize()` validates the host and, when TLS is enabled, the
   certificate, key, and CA file paths. It stores `host:port`; port zero is
   permitted for an OS-assigned port.
3. Before `start()`, the host registers externally owned `grpc::Service`
   pointers. The server rejects null/late registrations and treats duplicate
   pointers as a no-op; it imposes no count limit.
4. `start()` builds the listener, applies supported keepalive arguments and
   100 MiB send/receive limits, registers services, and marks the server running
   only after `BuildAndStart()` succeeds. With no services, it adds an idle
   completion queue.
5. `stop()` marks tracked health entries not-serving, invokes gRPC shutdown,
   drains the idle completion queue when present, and clears the running flag.

Lifecycle methods and registration are not synchronized as a group; serialize
them at the host boundary.

## Source-traced functional contracts (API trace 2026-11-30; host reverified 2026-12-06)

This bounded review follows two protobuf AQL operations at the adjacent API
boundary, not network internals or document-key/version mutation semantics.
The plugin has **no built-in query/storage service**: its shared target compiles
only `grpc_plugin.cpp` ([CMakeLists.txt:5–44](CMakeLists.txt)).
Registering a host's `grpc::Service*` publishes that object's implementation,
not an inferred RocksDB contract. The two flows below belong to
[`src/api/themisdb_grpc_service.cpp`](../api/themisdb_grpc_service.cpp), not
`GRPCServer` or `BidiStreamAdapter`.

### Unary ExecuteAQL

1. [`proto/themisdb.proto:236–279`](../../proto/themisdb.proto) declares
   `query`, JSON-encoded `bind_vars` values, `transaction_id`, and options:
   `max_results`, `batch_size`, `timeout_ms` (milliseconds), `full_count`.
   Output is `success`, repeated JSON-byte rows, statistics and error detail.
2. [`ExecuteAQL:990–1045`](../api/themisdb_grpc_service.cpp) validates a
   transaction ID but does not pass its transaction to the query provider.
   Empty query returns transport OK with `success=false`/error 400; absent
   engine returns `UNIMPLEMENTED`. The call is directly to the injected
   `IQueryEngine::execute(query, "{}", request_context, stop_reason)`:
   bind variables and all protobuf options are not forwarded.
3. [`makeRequestContext:234–265`](../api/themisdb_grpc_service.cpp) converts
   the gRPC wall-clock deadline to a steady-clock deadline and borrows the
   synchronous `ServerContext` cancellation probe. Engine errors map to
   transport statuses. A stop discards rows and reports `CANCELLED` or
   `DEADLINE_EXCEEDED`; this is already implemented, not a missing feature.
   [`IQueryEngine:113–158`](../../include/themis/base/interfaces/query_interface.h)
   supplies only before/after checkpoints by default; cooperative providers
   must override and poll, and must not retain this borrowed context.
4. [`ExecuteAQL:1047–1090`](../api/themisdb_grpc_service.cpp) decomposes a
   JSON array into rows; a non-array becomes one row. A catch-all fallback
   returns the entire raw result as a successful row, even if not valid JSON.
   Statistics are not populated. `Result<std::string>` supplies no typed
   completeness/statistics envelope: this adapter cannot establish backend
   completeness merely from successful serialization.

### Server-streaming StreamAQL

1. [`proto/themisdb.proto:80–85,258–262`](../../proto/themisdb.proto)
   specifies `stream AQLRow`, with JSON bytes and `has_more`.
   [`StreamAQL:1096–1143`](../api/themisdb_grpc_service.cpp) uses the same
   injected engine, transaction validation, ignored binds/options and
   context-aware synchronous execution as unary AQL.
2. [`StreamAQL:1145–1197`](../api/themisdb_grpc_service.cpp) materializes
   the **entire** engine string and parsed JSON before writing rows. A slow
   reader backpressures synchronous `Write`, not backend production; this is
   not a storage cursor or bounded-memory query stream. Parse failure emits
   one raw row. Every row leaves `has_more` at protobuf's default `false`,
   including non-final rows. No terminal application-completion message or
   populated statistics accompanies the stream; an empty result has no rows.
3. Each failed `Write` returns `CANCELLED`, or the observed cancellation/
   deadline status; stop checks occur around execution, parsing and row
   emission. Already delivered rows cannot be retracted. Consumers must read
   through EOF and inspect the client's final `Finish()` status; a row's
   `has_more=false` is not present evidence of successful completion.
   Polling does not itself interrupt a blocked legacy engine call or write.

Neither flow establishes a read-only query restriction, request deduplication
or retry/rollback guarantee. A retry re-invokes the provider; cancellation after
execution or partial delivery does not prove that provider side effects were
undone. Do not retry arbitrary AQL as though it were an idempotent storage read.
These are source-derived boundaries, not observed production failures.

### Host composition, ownership and helper completion

- **Actual built-in host:** [`main_server.cpp`](../main_server.cpp) builds a
  `QueryEngine` and injects it through `MainServerQueryEngineAdapter`; it also
  passes an empty `IVectorIndex` and conditionally injects the HTTP server's
  `AuthMiddleware`. The returned API service is registered by the built-in
  gRPC builder alongside WAL. Thus AQL has a provider in this composition,
  vector-index operations do not, and query/search RPC authorization remains
  distinct from document-operation bearer-scope checks. The host does not use
  `GRPCPlugin`. The existing
  [typed factory](../../include/api/themisdb_grpc_service_factory.h) is an
  alternate construction API, not evidence that the plugin server is wired.
- **Plugin admission versus publication:** [`PluginManager`](../plugins/plugin_manager.cpp)
  loads a manifest-backed plugin object through its factory path. No production
  in-tree consumer calls `IRPCPlugin::createServer()` or registers an RPC
  service through this plugin; the integration test starts an empty listener.
  An embedding host must explicitly create the server, register service
  instances and retain their owners through shutdown.
- **Generated versus callback implementation:**
  [`themisdb_grpc_service.cpp:25–42,2147–2207,2245–2251`](../api/themisdb_grpc_service.cpp)
  selects the built-in implementation by generated-header availability. Only
  the no-proto branch invokes `setServiceFn`'s process-wide accessor and stores
  its opaque returned pointer. The callback service's schema, backend,
  ownership and operation completion are host-supplied/unknown; the built-in
  AQL claims above must not be attributed to it.
- **Lifetime:** built-in service members retain shared typed providers
  ([service source:2108–2126](../api/themisdb_grpc_service.cpp)); plugin
  registration retains only raw service pointers
  ([plugin:342–371](grpc_plugin.cpp)). Keep the service, providers, borrowed
  RPC context and stream alive until handler/backend completion. The built-in
  host shuts down/resets its listener before destroying service owners
  ([host:3624–3631](../main_server.cpp)); the plugin's
  [`stop():296–332`](grpc_plugin.cpp) has no explicit drain deadline.
- **Unwired helper:** [`BidiStreamAdapter:65–111,143–166`](bidi_stream_adapter.h)
  reads into a moved request and calls a host handler; no production `src/`
  instantiation was found in the bounded search. `write()` returns true after
  `flush()` ignores `Stream::Write`'s boolean result. Concurrent producers can
  enter `Write` outside the queue lock simultaneously; queued count excludes
  popped in-flight messages and is not a byte bound. Zero capacity waits for
  finish; `finish()` overwrites a stored status and wakes queue waiters, but
  does not send final RPC status, cancel I/O, join handlers or drain ownership.
  A handler retaining the moved request by reference would outlive the reused
  local message; retained work must own its data.

**Flat target / separation of concerns:** retain direct typed
`IQueryEngine`/`IVectorIndex` injection and service-owned provider lifetimes;
the host owns publication and stop/join order, the service maps protobuf and
completion, and the provider owns actual execution/side effects. Clarify the
existing contracts rather than adding a universal facade/result wrapper,
service locator or per-operation pass-through layer. Open work is
`RPC-FLOW-01`–`04` in [ROADMAP.md](ROADMAP.md); API/host changes require their
owners' coordination, not edits authorized by this documentation review.

## Credentials and service plane

TLS mode loads the configured PEM files and creates server credentials.
`auth_required` controls whether a client certificate is required; it does not
provide application-level authorization. With TLS disabled, the implementation
uses insecure credentials and emits a warning. A valid `admin_port` reuses the
main credential object; plaintext is restricted to development loopback binds
and is rejected in production or on non-loopback hosts.

`reloadTls()` validates replacement credentials before stopping the listener,
then drains and restarts it. This causes downtime. If the replacement listener
fails to start, the prior configuration and credentials are used for a rollback
attempt; if that also fails, the server remains stopped.

## Streaming and observability

`BidiStreamAdapter` wraps a non-owning stream pointer. Its `run()` loop reads
messages and invokes an optional handler; `write()` synchronously drains a
bounded response queue. `finish()` releases queue waiters but does not interrupt
an already-blocked gRPC read/write. Callers remain responsible for cancellation
and stream lifetime.

`recordRPC()` updates method counters and aggregate server totals and invokes
the optional access-log sink. The module does not attach an automatic request
interceptor or expose an HTTP metrics endpoint. Health state is an in-memory
map, not a remote gRPC health service.

The public `CircuitBreaker` helper is separate from `GRPCServer` and must be
called explicitly. `RpcServiceDescriptor` is descriptive metadata not consumed
by `registerService()`.

## Tests and benchmarks

Focused tests under `tests/rpc_grpc` cover contract types, the circuit breaker,
plugin/server lifecycle, and a test-local stress simulation.
[`test_rpc_grpc_integration_focused.cpp:139–235`](../../tests/rpc_grpc/test_rpc_grpc_integration_focused.cpp)
starts/stops an empty listener and exercises reload; despite its introductory
wording, it contains no generated-stub request/response call.
[`tests/rpc_grpc/CMakeLists.txt:66–97`](../../tests/rpc_grpc/CMakeLists.txt)
registers it conditionally linking gRPC, while its source includes gRPC
unconditionally; disabled-profile viability is not established.

The real loopback transport fixtures in
[`test_api_grpc_search_cancellation.cpp:150–180,547–746`](../../tests/api/test_api_grpc_search_cancellation.cpp)
exercise AQL cancellation/deadlines, late legacy results and partial streaming
with **test** engines, not RocksDB-backed production providers.
[`tests/api/CMakeLists.txt:13–41`](../../tests/api/CMakeLists.txt) requires
`THEMIS_ENABLE_GRPC`, `themis_api_proto` and `gRPC::grpc++` for that target;
its CTest name is `test_api_grpc_search_cancellation_api_FocusedTests`.
The older `BidiStreamAdapterTests` registration checks the absent
`tests/bidi/test_bidi_stream_adapter.cpp`
([tests CMake:18744–18779](../../tests/CMakeLists.txt)), whereas
[`tests/test_bidi_stream_adapter.cpp`](../../tests/test_bidi_stream_adapter.cpp)
and a legacy copy exist; those mock-stream tests do not prove live I/O failure
or concurrent-writer behavior. The root aggregate also excludes that basename
([tests CMake:855](../../tests/CMakeLists.txt)); file existence is therefore
not registration evidence. Configured registration/execution remains unverified.

API sources are gated by `THEMIS_ENABLE_GRPC`
([monolithic source list:3171–3172](../../cmake/CMakeLists.txt),
[modular source list:2058–2059](../../cmake/ModularBuild.cmake)).
Proto generation is declared in
[`cmake/CMakeLists.txt:3902–3941,4045–4058,5167–5215`](../../cmake/CMakeLists.txt):
the modular path adds generated sources directly to `themis_network` when
available, whereas the monolithic path creates `themis_api_proto` and links it
to `themis_core`. Thus the API test's separate `themis_api_proto` target check
can skip it in a modular profile even when the service sources are included.
No configured build or generated-header availability was validated here.
The module benchmarks are listed in
[`../../benchmarks/rpc_grpc/README.md`](../../benchmarks/rpc_grpc/README.md);
their source definitions are not evidence of measured production performance.

### Review evidence limits

The developer wiki's `WIKI_STATUS.json` records generation at
`2026-11-30T19:03:26+00:00`, 8126 sources and one changed source (`STORAGE.md`);
it does not attest this shared dirty worktree. Curated `MODULES_AND_APIS.md`
has schema/entity inventories but no dedicated current RPC-flow context;
`ai_context/api_contracts/api.md` was last updated 2026-11-18 and does not
describe these AQL field/completion details. Module `API.md` covers the plugin,
not the generated AQL schema; Doxygen is already tracked as an older snapshot
in the roadmap. Semantic-tool discovery (`tool_search`) was unavailable;
evidence is bounded file/search inspection. No runtime, benchmark or security
qualification was performed and no readiness gate is closed.

See the [API reference](API.md), [implementation notes](IMPLEMENTATION.md),
[module guide](MODULE_GUIDE.md), and [trust boundary](TRUST.md).
