---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Tensor Module Context

## Runtime contract

- TT decomposition validates mode count, zero dimensions, shape overflow,
  input-size equality, finite input values and epsilon range. `eps == 0` is
  the supported exact setting.
- Butterfly application validates mode metadata, rank continuity, terminal
  ranks, overflow-safe core sizes, data lengths and finite core values before
  executing a native or injected transform. Callback fiber-length changes are
  rejected.
- Accelerator checked APIs distinguish successful empty output, invalid
  arguments, backend arithmetic failure and CUDA-to-CPU degraded execution.
  Legacy vector APIs throw for invalid arguments.
- Compression guards do not report unexecuted work as healthy and do not
  synthesize success from a ratio. Compression success requires a payload.
- Ingestion decomposition admission is bounded to 16 active operations.
  Saturation returns an empty train with an explicit `tt_failure` marker.
- Fallback compression is capped at eight non-null configured attempts. The
  cap bounds attempt count, not arbitrary custom-strategy wall time.

## Tensor index HTTP boundary

`main_server.cpp` attaches the host-owned `TensorIndexManager` when tensor
indexes are configured. HTTP currently exposes only add and search on
predeclared tenant/collection/field scopes; it does not create, list, or drop
indexes. The routes derive tenant identity from validated authentication or the
server's configured `entity_tenant_id`, enforce data scopes and collection
policy, and validate vector dimension and finite float32 values. Configured
dimensions survive empty snapshot restores; Flat statistics report the logical
vector dimension. Populated snapshots incompatible with the configured
dimension are rejected, but empty snapshots do not independently record it.

Writes update the live in-memory index and are persisted by the host's
`flushAll()` during clean shutdown. This is not per-write or power-loss
durability. `tests/server/test_api_integration.cpp` contains write/search
coverage across storage reopen and authenticated tenant/policy cases. Isolated
Flat/HNSW smoke and public-factory ABI probes passed; focused GTests and HTTP
E2E have not been executed for the current changes. The HNSW smoke did not
enable hnswlib.

## Evidence and remaining gates

Focused coverage is registered in `tests/tensor/` for malformed TT state,
invalid/degraded accelerator outcomes, bounded ingestion admission, payload
semantics and fallback attempt limits. Release sign-off still requires linked
focused CTest results, sanitizer evidence, GPU fault injection where claims
are made, and reproducible release benchmark manifests.

## Canonical sources

- `src/server/API.md`
- `src/tensor/API.md`
- `src/tensor/ROADMAP.md`
- `src/tensor/OPERATIONS.md`
- `src/tensor/ROADMAP.md`
- `src/tensor/PERFORMANCE_EXPECTATIONS.md`
- `include/tensor/tensor_compression_routing_accelerator.h`
- `include/tensor/tensor_butterfly_operator.h`
- `include/tensor/tensor_error_handling.h`
- `include/tensor/tensor_ingestion_bridge.h`
