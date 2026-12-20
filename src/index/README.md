---
Author: "ThemisDB Team"
Created: "2026-10-18"
Last Updated: "2026-12-19"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# ThemisDB Index Module

## Purpose and boundaries

`src/index/` implements index data structures and lifecycle operations used by
retrieval and query components. The directory includes vector and ANN routing,
secondary and inverted indexes, spatial and graph indexes, GPU-aware paths,
quantizers/compression, tiering, and distributed-index helpers. Build and
runtime availability vary by backend; this overview does not assert production
readiness or hardware parity.

The index module owns index behavior and its exposed lifecycle interfaces. It
does not own embedding generation, query parsing/planning, the storage engine,
or caller authorization. Integrators must enforce authorization outside index
filters and tenant-qualified names.

Secondary-index writes through a shared `RocksDBWrapper` observe their staged
preimages and unique keys before commit. Batch/transaction handles are
serialized from the first secondary mutation through terminal resolution;
failed index operations (including preimage reads or corruption) poison the
handle, reject commit, and require rollback. This protocol does not fence raw
storage writers or other database opens.

Exact regular/sparse, composite and partial equality reads report checked
metadata and iterator failures as failed `Status` results with no partial keys;
they do not map a storage failure to a successful no-match response. Other
range, geo and full-text read families retain the completion gates documented
in the roadmap.

`GPUVectorIndex` only uses its CPU search path after a GPU runtime failure when
`Config::allowCPUFallback` is enabled. With fallback disabled, single and batch
search fail closed even after a GPU backend initialized successfully.

`VectorIndexManager` reports optional FAISS and DiskANN as available only when
both their build gate and runtime initialization succeed. FAISS IVF training
gaps and unavailable or unwritable DiskANN paths fail closed; no synthetic
backend or exact-search fallback is substituted. This manager path does not
prioritize CUDA, preserving Vulkan as the primary GPU route.

Secondary-index rebuilds are status-bearing and use shadow publication rather
than a legacy non-atomic success path. Metadata and entity validation, scan,
write, uniqueness and publication failures retain the live generation. HTTP
`/index/rebuild` maps manager outcomes to explicit success, in-progress,
unsupported and failure responses. These are source-backed contracts; their
focused tests remain execution-gated by the [module roadmap](ROADMAP.md).

makr-code approved the bounded graph compatibility migrations
`INDEX-AUD-GI-01/02/03`. Direct rewrites of legacy `_sensitive=true` edges now
preserve the requested encryption while persisting the v2.1+ `encrypt_fields`
selector. The separate caller-owned transaction overload remains fail-closed.
Pre-v2.0 adjacency keys remain readable through the canonical parsers; temporal
aggregation uses those parsers rather than a duplicate fallback. This is not a
claim that stored graph data is fully migrated. Removal remains targeted for
v2.6.0 after inventory evidence confirms no legacy records remain.

## Source entry points

| Area | Primary implementation |
|---|---|
| ANN routing and candidate metadata | `ann_frontdoor.cpp` |
| Vector index lifecycle/search | `vector_index.cpp` |
| Index manager and adapters | `index_manager.cpp` |
| Secondary and full-text indexes | `secondary_index.cpp`, `inverted_index.cpp` |
| Spatial and graph indexes | `spatial_index.cpp`, `graph_index.cpp` |
| GPU vector paths | `gpu_vector_index.cpp`, `gpu_vector_index_vulkan.cpp` |
| Tiered and distributed vector paths | `tiered_index_manager.cpp`, `distributed_vector_index.cpp` |

These are navigation pointers, not a complete file inventory. Public
declarations are under `../../include/index/`; consult the
[source-checked API reference](API.md) and the declarations themselves.

## Developer references

- [Architecture and ownership](ARCHITECTURE.md)
- [Current API behavior and caveats](API.md)
- [Integration guide](MODULE_GUIDE.md)
- [Implementation notes](IMPLEMENTATION.md)
- [Operational checks](OPERATIONS.md) and [incident runbook](RUNBOOK.md)
- [Current module status and open gates](ROADMAP.md)
- [Focused tests and registration](../../tests/index/README.md)
- [Index rebuild benchmark](../../benchmarks/index/README.md)

## Build and validation

When `THEMIS_BUILD_TESTS=ON`, index tests are registered from
[`../../tests/index/CMakeLists.txt`](../../tests/index/CMakeLists.txt).
The benchmark in `benchmarks/index/` is conditional on the repository benchmark
build option; see its README for the configured preset and target. Select a
backend-specific test/build configuration before treating CPU-only test results
as evidence for GPU behavior.

## Status boundaries

The [module roadmap](ROADMAP.md) is the source for current delivery status and
open validation gates. In particular, CPU tests do not establish numerical
parity on representative GPU hardware. Historical readiness claims in older
module notes are not current status evidence.