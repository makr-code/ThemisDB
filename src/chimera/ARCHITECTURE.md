---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant, GitHub Copilot
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# CHIMERA benchmark-harness architecture

**Purpose / audience:** source-grounded implementation map for the CHIMERA database benchmark and focused-test harness. CHIMERA is not a runtime/product module and its sources must not enter product release targets.

## Components and boundaries

- Public contracts and adapter declarations are under [`include/chimera/`](../../include/chimera/); implementation is split across this directory. The shared `database_adapter.hpp` prefers the external CHIMERA header when present and otherwise supplies a deliberately minimal compatibility shim.
- `ThemisDBAdapter` implements the unified database adapter and async, streaming, and prepared-statement interfaces. It has a default in-process path and accepts optional query, vector-index, and graph-index pointers. Engine-specific dispatch is conditional on `THEMISDB_ENGINE_AVAILABLE`; the default CMake configuration does not enable the Chimera suite.
- `RetryExecutor` classifies the result's concrete error code. A non-empty code allowlist is exclusive; otherwise only explicitly enabled connection, resource-exhaustion, and internal-error categories qualify (all default off). Retries require `operation_is_idempotent=true`, reject invalid backoff configuration, and are bounded by `max_retries` and the jittered `max_backoff_ms`. The callable itself has no deadline/cancellation contract.
- `batch_executor.cpp` is an anchor translation unit for the `IBatchAdapter` contract; it does not implement a general `BatchExecutor` or shared flush queue. Batching is adapter-specific.
- `TransactionContext` and `TransactionHandle` record local operation/state/savepoint metadata. Their presence does not establish distributed two-phase commit or backend ACID guarantees.
- Local MongoDB, Neo4j, and Qdrant adapter implementations are separate, partial integration paths. Driver operations are guarded by compile definitions (`THEMIS_CHIMERA_MONGO`, `THEMIS_CHIMERA_NEO4J`, `THEMIS_CHIMERA_QDRANT`); unavailable paths can return `NOT_IMPLEMENTED`. Do not infer that these drivers are enabled in the main build.

## Data flow and failure boundaries

1. A caller uses the adapter contract or factory; the ThemisDB translation unit registers `ThemisDBAdapter` when linked.
2. The adapter checks inputs and connection state, then executes its in-process behavior or attempts a supported injected-engine path.
3. Results and unsupported-path errors are returned through `Result<T>`. Capability reporting excludes unsupported features and capability names that only alias another token in the selected external contract. Vendor adapter paths additionally depend on their compile-time driver guard and external library.
4. Retry, batch, and transaction helpers are separate surfaces, not an implicit guarantee that every operation is retried, batched, or coordinated transactionally.

Connection and runtime state is held in adapter instances; persistence, complete backend parity, and production security configuration are not established by this module documentation.

## Provider / consumer boundary

- **Provides:** [`ThemisDBAdapter`](../../include/chimera/themisdb_adapter.hpp) offers typed query, vector, async, snapshot-stream and prepared-statement operations to benchmark/test callers; its translation unit registers a factory only when linked. [`tests/chimera/test_themisdb_adapter.cpp`](../../tests/chimera/test_themisdb_adapter.cpp) and the stream/prepared tests are harness consumers, not product/server integrations.
- **Consumes:** optional, non-owning query/vector/graph engine pointers; engine dispatch requires `THEMISDB_ENGINE_AVAILABLE`. The default adapter uses instance-local stores. `THEMIS_BUILD_CHIMERA` is off by default; the enabled [source list](../../cmake/ChimeraAdapters.cmake) uses external adapters and does not establish that local vendor drivers are loaded or connected.
- **Contract:** caller keeps injected engines and adapter alive; prepared statements retain a non-owning adapter pointer, and async lambdas capture `this`, so outstanding operations and asynchronous statement execution must finish before their objects are destroyed. No destructor drain is established. Cancellation checks occur before synchronous work and between progress-callback batch chunks, not inside a running backend call; earlier chunks can remain after an error. Streams materialize a full result before iteration, not bounded backend streaming. Retry requires caller-asserted idempotency. Local connection state does not authenticate a principal or isolate tenants; the embedding caller and enabled backend own authorization, credentials and TLS. Do not infer persistence or backend transaction guarantees from local stores.
- **Target (proposed):** preserve direct typed adapter dependencies while addressing lifetime and cancellation evidence in the [roadmap](ROADMAP.md#planned-features). [Focused CMake](../../tests/chimera/CMakeLists.txt) normally selects the real local adapter when present; its fallback is a fixture, and test registration is not an executed live-backend test.

## Build boundary

`THEMIS_BUILD_CHIMERA` defaults to `OFF`. `cmake/ChimeraAdapters.cmake` defines the canonical source list for standalone focused tests; it is not appended to `THEMIS_CORE_SOURCES` or modular product targets. The list includes selected external `external/chimera` sources and local `themisdb_adapter.cpp`, not every implementation in `src/chimera/`. The alternative local MongoDB, Neo4j, and Qdrant implementations are not part of this list. In modular test configurations, `tests/CMakeLists.txt` skips the legacy standalone-test registration block that consumes this list; module-owned CHIMERA tests are generated separately and do not compile the full canonical adapter inventory. Benchmark executables are registered independently under `THEMIS_BUILD_BENCHMARKS`; they are not part of product targets. The standard release presets keep both options disabled.

The non-modular standalone targets in `tests/CMakeLists.txt` consume the canonical adapter list. Five nonexistent local source paths and duplicate local Qdrant/Neo4j implementations were removed. `ChimeraSourcePaths` validates the canonical list from the `cmake` and `tests` directories, preventing missing source paths from reaching `add_executable()`. The modular test path still needs module-owned targets if it is intended to compile and exercise all external adapters.

The separately tracked `adapters/chimera/themisdb_adapter.hpp` declares a different type in `chimera::adapters`; it is not in the enabled source list, and the core target's include roots are `include/` and `src/`. The Windows (MSVC) C++ Tools configuration points to `build-msvc-windows-release/compile_commands.json`, which is absent in this checkout, while its fallback `includePath` recursively indexes `${workspaceFolder}/**`. C++ Tools therefore resolves `ThemisDBAdapter` to the legacy header, but this is not evidence that the enabled binary uses it. Generate a CHIMERA-enabled compile database, verify IDE resolution to the public header, and inventory downstream consumers before retiring or renaming the legacy header.

## Canonical evidence

- Headers: `include/chimera/{database_adapter,themisdb_adapter,retry_executor,batch_executor,transaction,mongodb_adapter,neo4j_adapter,qdrant_adapter}.hpp`
- Implementations: matching `src/chimera/*.cpp`
- Build/test/benchmark wiring: `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `tests/CMakeLists.txt`, `tests/chimera/CMakeLists.txt`, `benchmarks/CMakeLists.txt`
- Related: [`README.md`](README.md), [`ROADMAP.md`](ROADMAP.md), [`SECURITY.md`](SECURITY.md)

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
