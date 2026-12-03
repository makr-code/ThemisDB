---
Author: unknown (original author not verified)
Created: 2026-10-31
Last Updated: 2026-12-03
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: AI documentation assistant
Human_Review: false
Human_Author: unknown
---

Exact model backend not verifiable from final document text alone.

# CHIMERA database benchmark and focused-test harness

**Purpose / audience:** developer entry point for the checked-in database benchmark and focused-test harness. CHIMERA is not a ThemisDB runtime/product module and must not be linked into product release targets.

## Scope and adapter interfaces

Headers used by the harness are in [`../../include/chimera/`](../../include/chimera/). `ThemisDBAdapter` implements CHIMERA's database, async, streaming, and prepared-statement surfaces. It also accepts optional ThemisDB query/vector/graph engine pointers; engine dispatch is conditional. Supporting headers define retry, batch, and transaction-context APIs. These interfaces are benchmark/test infrastructure, not a supported product API.

Local `MongoDBAdapter`, `Neo4jAdapter`, and `QdrantAdapter` declarations and implementations also exist. Their backend paths are conditional on compile definitions and external dependencies. The main CMake adapter list references external `external/chimera` implementations in addition to the local ThemisDB adapter; do not infer every local class is enabled in a normal build.

## Build and tests

The standard release presets keep tests and benchmarks off, and `THEMIS_BUILD_CHIMERA` defaults to `OFF`. Enabling it makes the canonical CHIMERA source list available to focused tests only; it does not add CHIMERA sources to product targets. Benchmark executables are registered separately under `THEMIS_BUILD_BENCHMARKS` and require the external CHIMERA checkout referenced by their source list. See [`../../tests/chimera/README.md`](../../tests/chimera/README.md).

### Quickstart

For benchmark targets, use a development/benchmark configuration with `-DTHEMIS_BUILD_BENCHMARKS=ON`; `THEMIS_BUILD_CHIMERA` is not required for those targets. For focused adapter tests, configure with `-DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_CHIMERA=ON`. Do not enable either option in a product release profile.

## Limitations

`connect()` requires a non-empty `themisdb://` authority and empty options, then marks the adapter's local execution state connected; it does not establish a network connection. Non-empty options return `UNSUPPORTED` instead of being silently ignored. Without injected engine components, data operations use instance-local in-memory stores. An injected engine path without the required compile-time dispatch returns `NOT_IMPLEMENTED`.

The retry helper classifies concrete error codes; category flags default off, explicit error-code allowlists are exclusive, and retrying requires the caller to declare an operation idempotent. It bounds retry count and backoff delay, but does not impose an operation deadline. Transactions record local metadata and do not provide rollback of stored operations or distributed atomicity; MongoDB transaction handles and Neo4j transaction placeholders are not advertised as database transactions. Vendor capabilities are withheld when their driver is not compiled in. Qdrant's generated gRPC operation stubs are absent, so vector and batch capabilities are not advertised and writes/search/index creation return `NOT_IMPLEMENTED`. Legacy enum aliases that collide with unrelated tokens are not advertised.

The checked-in C++ adapter benchmark uses the in-process adapter; dedicated router/merge benchmarks use stubs. Neither measures live database performance or qualifies a product release. See [`ARCHITECTURE.md`](ARCHITECTURE.md), [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md), and [`SECURITY.md`](SECURITY.md).

## Canonical references

`include/chimera/*.hpp`, `src/chimera/*.cpp`, `CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `tests/CMakeLists.txt`, `benchmarks/CMakeLists.txt`.

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
