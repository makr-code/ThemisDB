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

# CHIMERA benchmark-harness capabilities (source profile)

**Purpose / audience:** concise engineering overview for developers assessing the checked-in database benchmark and focused-test surfaces. This is not a product feature or availability statement.

## Capabilities evidenced in source

- A ThemisDB adapter exposes relational, vector, graph, document, transaction, async, streaming, and prepared-statement operations through the CHIMERA benchmark interfaces.
- The ThemisDB adapter has a default in-process path and optional injected query, vector-index, and graph-index dependencies; engine-backed work is conditional.
- Separate helpers define retry-policy/backoff, batch-operation, and transaction-context surfaces. Their actual behavior and limitations are documented in [`ARCHITECTURE.md`](ARCHITECTURE.md).
- Local MongoDB, Neo4j, and Qdrant adapter classes exist. Their backend paths are conditional on compile definitions and associated libraries; source presence is not proof of enabled or production-supported integration.

## Role and example scenario

These surfaces are used by benchmark/test callers evaluating an adapter contract or exercising ThemisDB operations in an in-process setup. A comparison harness or simulation is not an external-database interoperability result.

## Limitations

`THEMIS_BUILD_CHIMERA` defaults to `OFF` and enables source wiring for focused tests only; it does not add CHIMERA to product targets. Benchmark executables use the separate `THEMIS_BUILD_BENCHMARKS` option. The standard release presets disable both. No live-database performance result is claimed.

## References

`include/chimera/*.hpp`, `src/chimera/*.cpp`, `cmake/ChimeraAdapters.cmake`, [`README.md`](README.md), [`ARCHITECTURE.md`](ARCHITECTURE.md).

Issue/milestone: #7336 / DOC-WEEKLY-2026-44.
