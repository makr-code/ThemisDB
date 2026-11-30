---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-11-30
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant, GitHub Copilot
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# Chimera implementation architecture

**Purpose / audience:** source-grounded implementation map for Chimera maintainers. This is not a deployment or production-readiness guarantee.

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

- **Provides:** [`ThemisDBAdapter`](../../include/chimera/themisdb_adapter.hpp) offers typed query, vector, async, snapshot-stream and prepared-statement operations to in-process callers; its translation unit registers a factory only when linked. [`tests/chimera/test_themisdb_adapter.cpp`](../../tests/chimera/test_themisdb_adapter.cpp) and the stream/prepared tests are concrete consumers, not proof of a server publication.
- **Consumes:** optional, non-owning query/vector/graph engine pointers; engine dispatch requires `THEMISDB_ENGINE_AVAILABLE`. The default adapter uses instance-local stores. `THEMIS_BUILD_CHIMERA` is off by default; the enabled [source list](../../cmake/ChimeraAdapters.cmake) uses external adapters and does not establish that local vendor drivers are loaded or connected.
- **Contract:** caller keeps injected engines and adapter alive; prepared statements retain a non-owning adapter pointer, and async lambdas capture `this`, so outstanding operations and asynchronous statement execution must finish before their objects are destroyed. No destructor drain is established. Cancellation checks occur before synchronous work and between progress-callback batch chunks, not inside a running backend call; earlier chunks can remain after an error. Streams materialize a full result before iteration, not bounded backend streaming. Retry requires caller-asserted idempotency. Local connection state does not authenticate a principal or isolate tenants; the embedding caller and enabled backend own authorization, credentials and TLS. Do not infer persistence or backend transaction guarantees from local stores.
- **Target (proposed):** preserve direct typed adapter dependencies while addressing lifetime and cancellation evidence in the [roadmap](ROADMAP.md#planned-features). [Focused CMake](../../tests/chimera/CMakeLists.txt) normally selects the real local adapter when present; its fallback is a fixture, and test registration is not an executed live-backend test.

## Build boundary

`THEMIS_BUILD_CHIMERA` defaults to `OFF` in root CMake. When enabled, `cmake/ChimeraAdapters.cmake` adds the external `external/chimera` adapter sources plus local `themisdb_adapter.cpp`; this is not equivalent to compiling every implementation in `src/chimera/`. In particular, that source list does not list the local retry, batch, transaction, MongoDB, Neo4j, or Qdrant `.cpp` files. The enabled path also depends on the external checkout. Tests and benchmarks have their own conditional wiring.

## Canonical evidence

- Headers: `include/chimera/{database_adapter,themisdb_adapter,retry_executor,batch_executor,transaction,mongodb_adapter,neo4j_adapter,qdrant_adapter}.hpp`
- Implementations: matching `src/chimera/*.cpp`
- Build/test/benchmark wiring: `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `tests/CMakeLists.txt`, `tests/chimera/CMakeLists.txt`, `benchmarks/CMakeLists.txt`
- Related: [`README.md`](README.md), [`ROADMAP.md`](ROADMAP.md), [`SECURITY.md`](SECURITY.md)

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
