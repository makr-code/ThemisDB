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

# CHIMERA benchmark-harness gaps and evidence limits

**Purpose / audience:** current documentation-level gaps visible from headers, implementations, tests, and CMake. This is not a code-scanner report.

## Verified documentation gaps

- **Build boundary:** the standard release presets disable tests and benchmarks, and the feature defaults off. `THEMIS_BUILD_CHIMERA` now supplies sources only to focused tests; benchmark targets are separately gated by `THEMIS_BUILD_BENCHMARKS`. Neither source list is part of product targets.
- **Header ownership / IDE symbol resolution:** `adapters/chimera/themisdb_adapter.hpp` declares the distinct legacy type `chimera::adapters::ThemisDBAdapter`; the current public type is `chimera::ThemisDBAdapter` in `include/chimera/themisdb_adapter.hpp`. No in-repository production source/build reference to the old header was found. The Windows (MSVC) C++ Tools configuration points to `build-msvc-windows-release/compile_commands.json`, which is absent from this checkout, and its fallback `includePath` contains `${workspaceFolder}/**`, making the legacy header indexable. C++ Tools resolves `ThemisDBAdapter` to that file and reports only references within it. This is consistent with an editor-index/ownership ambiguity, not evidence that the built target consumes the old contract.
- **Modular test wiring:** `tests/CMakeLists.txt` places standalone CHIMERA adapter targets in its legacy `else()` branch, which is intentionally skipped when `THEMIS_BUILD_MODULAR=ON`. The modular `tests/chimera/CMakeLists.txt` generates module-owned tests, but compiles local ThemisDB/factory and selected local implementations rather than the full canonical `THEMIS_CHIMERA_SOURCES` inventory. The source-path check therefore validates paths without proving that the external adapter sources compile. Add module-owned external-adapter targets or document a deliberate scope boundary.
- **CMake source reconciliation:** five absent local paths and duplicate local Qdrant/Neo4j implementations have been removed; `ChimeraSourcePaths` passes with `THEMIS_BUILD_CHIMERA=ON`. The option-on configure succeeded and GTest was found. CTest enumeration still fails on an unrelated missing generated erasure-test include, so executable validation remains open. Alternative local vendor implementations remain outside the canonical focused-test inventory and need separate tests if retained.
- **Vendor support boundary:** MongoDB, Neo4j, and Qdrant code is conditional and partial. MongoDB batch and Neo4j graph capabilities are withheld when their drivers are not compiled in; MongoDB transaction handles and Neo4j transaction placeholders are not advertised as transaction support. Qdrant's generated gRPC operation stubs are absent, so it reports no vector or batch capabilities and returns `NOT_IMPLEMENTED` for insert, search, collection creation, and non-empty batch insert. The build configuration inspected does not establish that all three compile definitions or libraries are enabled.
- **Retry policy:** concrete error-code classification, exclusive explicit allowlists, default-off category retries, invalid-backoff rejection, and idempotency opt-in are implemented. The operation callable still has no enforced timeout/deadline or cancellation mechanism, so wall-clock duration is not bounded by the retry helper.
- **Capability contract:** the current external header lacks unique tokens for prepared statements and connection pooling. Their compile-time aliases are not emitted as supported capabilities. The local adapter also omits unsupported distributed/full-text/geospatial/time-series/secondary-index and ACID transaction capabilities.
- **Connection setup:** URI authority is validated and non-empty options return `UNSUPPORTED`, but a successful `connect()` still means only local execution state. Callers must not use it as remote reachability or TLS/authentication evidence.
- **Batch/transaction claims:** `batch_executor.cpp` is an anchor, while concrete queues are adapter-specific. Transaction context/state recording is not proof of distributed transaction coordination.
- **Evidence quality:** old maturity scores, LOC totals, broad gap counts, and "ready/validated" statements are not corroborated by the source inspected for this update and have been removed from the current status record.
- **Tests and performance:** source presence and CMake declarations are not test execution evidence. Retry and capability regression tests require a configured GTest build. The checked-in adapter benchmark is in-process and dedicated benchmark cases use stubs; neither measures live database performance.

## Follow-up needed

Decide and implement module-owned external-adapter test wiring (or record why modular builds intentionally omit it), resolve the generated CTest include failure, then run focused tests and inspect generated targets to prove that no product target compiles CHIMERA sources. Record the selected external source revision. Generate a compile database, verify C++ Tools resolves the public adapter header, and inventory downstream consumers before deciding whether the legacy header can be retired. Validate retry behavior with controlled failures. Treat live-backend measurements as benchmark evidence only; CHIMERA itself is not a product release component.

The Developer LLM Wiki has no dedicated curated Chimera page; its shared `MODULES_AND_APIS.md` now carries a concise header-ownership note, while the source-near module documents remain the canonical context.

## References

`src/chimera/*.cpp`, `include/chimera/*.hpp`, `adapters/chimera/themisdb_adapter.hpp`, `adapters/chimera/CMakeLists.txt`, `cmake/ChimeraAdapters.cmake`, `tests/CMakeLists.txt`, `tests/chimera/CMakeLists.txt`, `benchmarks/chimera/*.cpp`.

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
