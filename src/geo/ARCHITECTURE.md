---
Author: "ThemisDB Team"
Created: "2026-02-24"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Architecture — Geo Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · API.md · IMPLEMENTATION.md · ROADMAP.md -->

## Scope and ownership

The public declarations live under `include/geo/`
(with shared geometry representations under
`include/utils/geo/`). Implementations and
build selection live under `src/geo/`.
The module contains geometry parsing and operations, CPU/GPU compute paths,
in-memory spatial indexing, joins, clustering, raster and temporal-spatial
queries, tile helpers, and a point-only k-NN bridge.

This is a map of component ownership, not a claim that every operation passes
through one common query pipeline or has identical limits and fallback behavior.
Use the individual header and implementation for operation-specific guarantees.

## Runtime components

| Component | Representative public surface | Role |
|---|---|---|
| Geometry and contract | `include/geo/geo_api_contract.h`, `include/geo/geo_json_geometry.h`, `include/utils/geo/ewkb.h` | Error vocabulary, typed GeoJSON objects, and parsed geometry representation |
| Compute backends | `spatial_backend.h`, `geo_backend_dispatch.h`, `gpu_kernel_dispatcher.h` | CPU backend registry and separate batched kernel dispatch surfaces |
| Index and joins | `geo_rtree.h`, `rtree_cursor.h`, `spatial_join.h`, `spatial_join_filter.h` | In-memory MBR index, cursor API, joins, and predicates |
| Additional workflows | `geo_clustering.h`, `raster_query_interface.h`, `temporal_spatial_query.h`, `tile_server.h`, `geo_faiss_knn.h` | Clustering, raster queries, versioned-geometry queries, tile conversion/encoding, and point k-NN |

These are API groupings; the headers do not imply shared storage ownership.
`GeoRTree` owns its in-memory index, while persistent document access and
request authorization belong to the owning integration.

## Build and dispatch flow

The default integrated build uses the geo implementation under
`src/geo/`. The parent CMake also supports
`THEMIS_EXTERNALIZE_GEO_PLUGIN=ON`: when `THEMIS_PLUGIN_GEO` is enabled and the
configured plugin submodule has a `CMakeLists.txt`, the external plugin replaces
the integrated geo sources. If those conditions are not met, CMake retains the
integrated implementation. The API/implementation descriptions in this module
refer to the integrated source unless explicitly stated; external-plugin
behavior was not audited here.

In the integrated build, `src/geo/CMakeLists.txt`
adds the core geo sources to the parent build. It selects the CUDA source when
`THEMIS_GEO_CUDA` is enabled, otherwise the HIP source when `THEMIS_GEO_HIP`
is enabled, and otherwise the CPU dispatcher source. The stub and production
backend wrappers are also listed. The repository CMake configuration makes
CUDA take precedence over HIP. A compiled GPU path does not establish that a
device is available, nor that every geo API uses that path.

When Boost.Geometry is available, Linux uses the same Boost R-tree as other
platforms. Builds without Boost use an explicitly degraded linear-scan
implementation with identical validation and result contracts; those builds
must not be used as evidence for R-tree latency claims.

The public `GeoBackendDispatcher::computeVincentyBatch()` currently computes
on the CPU; its implementation documents the missing GPU dispatch integration.
Do not describe the separate CUDA kernel or `GpuKernelDispatcher` formula
parameter as evidence that this method executes Vincenty on a GPU.

## Integration and failure boundaries

### Observed geometry-to-query chains (2026-11-30 source inspection)

These are separate compositions, not a universal geo pipeline. The geo module
owns geometry calculations and `GeoRTree`; the index module owns
`SpatialIndexManager` and borrows the RocksDB wrapper. The server owns the
manager and chooses a borrowed backend; the entity and query integrations
own their respective request and result handling.

1. **Entity write/delete to sidecars.** The HTTP server constructs the
   [manager and selects a backend](../server/http_server.cpp#L523-L555).
   After `SecondaryIndexManager::put`, the feature-gated
   [entity PUT](../server/entity_api_handler.cpp#L633-L654) passes the original
   `blob` string to [`GeoIndexHooks`](../api/geo_index_hooks.cpp#L111-L285) only
   when a spatial index exists. `geometry` object is GeoJSON, `geometry`
   string is interpreted as EWKB hex, `geom_blob` is a byte array, and
   `location`/`geom` may be GeoJSON object or string. The hook computes an
   MBR and centroid sidecar; it does not persist the generated EWKB. A
   successful primary write can coexist with a failed or skipped hook.
   The [HTTP batch path](../server/entity_api_handler.cpp#L1133-L1185)
   also invokes the non-atomic hook before committing its primary batch.
   The [delete](../server/entity_api_handler.cpp#L912-L927) attempts the hook
   before primary erase, reading `entity:<table>:<pk>`; the
   [hook](../api/geo_index_hooks.cpp#L538-L605) accepts only `geometry` and
   `geom_blob` and parses JSON. Primary entities in this path instead use
   [`rel:<table>:<pk>` and serialized `BaseEntity`](../index/secondary_index.cpp#L1879-L1890),
   via [`KeySchema`](../storage/key_schema.cpp#L23-L31). Thus this delete
   lookup is not the primary key just written; no tenant field is separately
   encoded in these keys, so tenant isolation depends on the table/PK supplied
   by the integration, not on this index key format.
   The put hook calls `insert`, not `update`, so replacing a geometry does not
   remove the old sidecar first. The separate atomic hook variants are found
   in [hook source](../api/geo_index_hooks.cpp#L301-L408) and test callers,
   not in the traced HTTP path; even `insertBatch` and `removeBatch` mutate
   the tree before the caller commits ([source](../index/spatial_index.cpp#L786-L931)).

2. **Persistent MBR to indexed predicate and proximity.** Index config is
   persisted as `spatial_config:<table>`; `geometry_column` is accepted but
   [not retained](../index/spatial_index.cpp#L391-L488). Insert writes a
   centroid-Morton bucket plus `spatial:<table>:pk:<16-hex-morton>:<pk>`
   with MBR and optional nonzero Z bounds, and maintains an in-memory tree and
   MBR cache ([source](../index/spatial_index.cpp#L698-L780)). The per-PK
   write is best effort. The query snapshots candidate PK/MBRs under a shared
   lock then releases it before entity I/O. Lazy
   [tree population](../index/spatial_index.cpp#L305-L384) reads persisted
   per-PK sidecars, not full geometries. `searchIntersects` optionally reads
   `entity:<table>:<pk>` and only rechecks a JSON `geometry` object; missing
   data, parse errors and unavailable backend leave the candidate accepted
   ([source](../index/spatial_index.cpp#L1067-L1239)). The Boost backend
   also falls back to MBR for unsupported types or exceptions
   ([source](../geo/boost_cpu_exact_backend.cpp#L119-L194)).
   `searchWithin` filters MBRs, `searchContains` is MBR containment, and
   [`searchNearby`/`searchKNN`](../index/spatial_index.cpp#L1284-L1511)
   rank Haversine distance to the MBR center, not distance to the full
   geometry. Optional Z is not used by nearby/KNN. The RPC `geo_query`
   [dispatch](../server/rpc/rpc_service_impl.cpp#L3653-L3655) requires an
   index: both `within` and `intersects` call `searchIntersects`; `near`
   builds a latitude-adjusted bbox then filters by MBR-center distance
   ([source](../server/rpc/rpc_service_impl.cpp#L1591-L1758)). Deadline
   checks shown there occur while serializing results, after index search.
   [`GeoRTree::intersects`](../geo/geo_rtree.cpp#L114-L125) reserves
   capacity for the whole tree even for a selective query; candidate snapshots
   and repeated KNN windows can therefore incur substantial transient work
   and memory without a demonstrated bound on this path.

   The in-memory `GeoRTree` publication boundary now validates keys and WGS84
   geometry before mutation, rejects capacity overflow, returns canonical
   statuses for mutation failures, and uses an explicit bounded query result.
   Its in-memory replacement is atomic on failure. This does not close the
   broader primary-write/per-PK-sidecar transaction gap documented above:
   that publication boundary remains owned by the entity/index/storage
   integration.

3. **AQL spatial join without the persistent index.** The AQL runner reads
   each collection through `QueryEngine`, parses the selected field as
   GeoJSON string/object, skips missing or unparseable fields, and retains
   PK/geometry vectors ([source](../query/aql_runner.cpp#L65-L128)).
   [`SpatialJoinIterator`](../geo/spatial_join.cpp#L135-L275) borrows both
   vectors for its lifetime, builds an inner in-memory R-tree, expands each
   outer MBR, then checks Haversine centroid distance in meters. The main
   [runner path](../query/aql_runner.cpp#L408-L452) supplies request stop
   checks and materializes returned pairs; `max_pairs` stops iteration with a
   warning, not a completeness flag in that JSON result. Other statement
   branches call the same iterator without that request argument.

**Geometry boundary.** [`EWKBParser`](../utils/geo/ewkb.cpp#L448-L545)
defaults absent SRID to 4326 and retains an explicit SRID but performs no CRS
transform in the shown path. GeoJSON coordinates are x=longitude,
y=latitude in degrees, with optional Z; range checks can be disabled by
`THEMIS_GEO_COMPAT_LAX` and are not an explicit finiteness test
([parser](../utils/geo/ewkb.cpp#L619-L811)). Parsing is not equivalent to
the separate typed validator: for example a polygon with an empty first ring
can reach [`computeMBR`](../utils/geo/ewkb.cpp#L137-L167), which indexes
its first coordinate. EWKB parsing checks the initial five-byte minimum but
the shown pointer reader is not passed an end pointer. MBRs are ordinary
min/max rectangles; the fixed-degree distance expansion does not wrap at the
antimeridian or adjust longitude for latitude
([source](../utils/geo/ewkb.cpp#L126-L134)). Do not infer globally conservative
distance candidates or an exact geodesic geometry predicate from these paths.

The [geo test registration](../../tests/geo/CMakeLists.txt) and
[integration test source](../../tests/geo/test_geo_index_integration.cpp)
are evidence of fixtures and build registration, not a current run or
end-to-end production proof. The 2026-11-30 incremental developer-wiki
snapshot is not proof of current-worktree synchronization. See the
[targeted roadmap actions](ROADMAP.md#geometry-publication-and-query-contract-follow-up)
for proposed invariants; none are claimed as implemented here.

### Provider / consumer boundary

**Provides:** The integrated geo module provides geometry types and spatial
backends through [`spatial_backend.h`](../../include/geo/spatial_backend.h).
[`HttpServer`](../server/http_server.cpp) selects an available exact backend
for its spatial index; it can retain MBR-only behavior when none is available.
This is one integration, not proof of GPU execution for every geo operation.

**Consumes:** The spatial index and host provide storage and request
integration; the [`SpatialApiHandler`](../server/spatial_api_handler.cpp)
receives storage, spatial index and auth dependencies. The
[`SpatialQueryPolicy`](../../include/geo/geo_policy.h) collection check is
advisory, not an authorization boundary. Result and lifetime contracts are
operation-specific; an externalized plugin build is a separate implementation.
[Geo tests](../../tests/geo/) are test sources, not a current execution claim.

**Target:** Establish backend/geometry parity and ingress authorization before
additional publication; GPU dispatch and fallback evidence remain open in
the [roadmap](ROADMAP.md).

- `src/server/spatial_api_handler.cpp` is a
  server integration point. Authentication and authorization remain at that
  service boundary; `SpatialQueryPolicy::allowed_collections` is advisory.
- `GeoErrorCode` is declared in
  `include/geo/geo_api_contract.h`; concrete
  methods may also use result/status types or empty results. Consult the method
  declaration rather than assuming all failures use one return shape.
- `NoOpRasterQueryImpl` reports `RasterStatus::NOT_SUPPORTED`. The raster
  interface names `THEMIS_ENABLE_RASTER`, but a corresponding repository CMake
  option was not found in the geo feature configuration; see
  `include/geo/README.md` (TODO).
- Contract constants and helper validation are not proof that every request
  path enforces every limit. Trace the concrete call path before treating a
  declared limit as a deployment-wide resource boundary.

## Source references

- Build selection: `src/geo/CMakeLists.txt`,
  `cmake/features/GeoFeatures.cmake`, and `cmake/CMakeLists.txt`.
- Public interfaces: `include/geo/`.
- Focused test registration: `tests/geo/CMakeLists.txt`.

---

**AI_Used:** true · **AI_Models:** unknown · **AI_Contributor:** GitHub Copilot coding agent · **Human_Review:** false · **Human_Author:** ThemisDB Contributors
Exact model backend not verifiable from final document text alone.