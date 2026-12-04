---
Author: "ThemisDB Team"
Created: "2026-02-24"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "L1"
SOT_Domain: "module-behavior"
---

# Architecture — Geo Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · API.md · IMPLEMENTATION.md · ROADMAP.md -->

## Kontext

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

## Komponenten

| Component | Representative public surface | Role |
|---|---|---|
| Geometry and contract | `include/geo/geo_api_contract.h`, `include/geo/geo_json_geometry.h`, `include/utils/geo/ewkb.h` | Error vocabulary, typed GeoJSON objects, and parsed geometry representation |
| Compute backends | `spatial_backend.h`, `geo_backend_dispatch.h`, `gpu_kernel_dispatcher.h` | CPU backend registry and separate batched kernel dispatch surfaces |
| Index and joins | `geo_rtree.h`, `rtree_cursor.h`, `spatial_join.h`, `spatial_join_filter.h` | In-memory MBR index, cursor API, joins, and predicates |
| Additional workflows | `geo_clustering.h`, `raster_query_interface.h`, `temporal_spatial_query.h`, `tile_server.h`, `geo_faiss_knn.h` | Clustering, raster queries, versioned-geometry queries, tile conversion/encoding, and point k-NN |

These are API groupings; the headers do not imply shared storage ownership.
`GeoRTree` owns its in-memory index, while persistent document access and
request authorization belong to the owning integration.

## Datenfluss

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

CPU and GPU backend instances are process-global statics in
[`cpu_backend.cpp`](./cpu_backend.cpp#L1288-L1325) and
[`gpu_backend_stub.cpp`](./gpu_backend_stub.cpp#L1368-L1384). CMake source
selection and `THEMIS_GEO`/CUDA flags establish build inclusion, not that a
particular request uses a GPU backend; routing is caller- and operation-
specific.

## Schnittstellen

The integrated module provides typed geometry, backend, index, and join
surfaces listed above. Production consumers are separate and do not share one
universal geo pipeline: entity writes/deletes invoke `GeoIndexHooks`, AQL
bounding-box operations reach `SpatialIndexManager::searchIntersects`, AQL
join branches use `SpatialJoinIterator`, and RPC `geo_query` has its own
near/intersects/within path. Their differing semantics are detailed under
[failure boundaries](#fehlerpfade-und-resilienz).

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Client
    participant EntityAPI as Entity API
    participant Hook as GeoIndexHooks
    participant Sidecar as Spatial index sidecar
    Client->>EntityAPI: PUT or DELETE entity
    alt PUT
        EntityAPI->>EntityAPI: Primary entity write
        EntityAPI->>Hook: Best-effort sidecar hook
    else DELETE
        EntityAPI->>Hook: Best-effort sidecar hook
    end
    Hook->>Sidecar: Update or remove spatial sidecar
    Hook-->>EntityAPI: Success or caught hook error
    EntityAPI->>EntityAPI: Complete DELETE when applicable
    EntityAPI-->>Client: Hook error does not fail request
```

Interpretation: a successful entity request does not prove that the spatial
sidecar was updated; publication remains an open cross-module contract.

## Fehlerpfade und Resilienz

### Observed geometry-to-query chains (2026-11-30 source inspection)

These are separate compositions, not a universal geo pipeline. The geo module
owns geometry calculations and `GeoRTree`; the index module owns
`SpatialIndexManager` and borrows the RocksDB wrapper. The server owns the
manager and chooses a borrowed backend; the entity and query integrations
own their respective request and result handling.

1. **Entity write/delete to sidecars.** The HTTP server constructs the
   [manager and selects a backend](../server/http_server.cpp). Feature-gated
   entity PUT captures the prior entity JSON through its transaction, commits
   the entity change, then best-effort removes the old sidecar and inserts from
   the post-encryption representation. The batch path captures a preimage per
   operation in its shared transaction and runs the same cleanup/insert
   sequence only after commit. `geometry` objects are GeoJSON, `geometry`
   strings are EWKB hex, `geom_blob` is a byte array, and `location`/`geom`
   accept GeoJSON objects or strings. The hook persists an MBR/centroid
   sidecar, not the generated EWKB. A missing or unreadable preimage is
   indistinguishable from an absent entity through `readEntityJson()`, and
   sidecar writes/removals remain best-effort rather than atomic with the
   primary entity. A successful entity write can coexist with a stale or
   missing spatial entry. Protected geometry fields are unavailable to new
   inserts; updating an existing entity attempts to remove its old sidecar
   when the preimage can be parsed.
   HTTP DELETE captures its JSON preimage through the transaction and invokes
   the delete hook only after commit. The delete hook accepts `geometry`,
   `geom_blob`, `location`, and `geom`; because the optional preimage does not
   distinguish absence from read failure, cleanup is not guaranteed. The
   separate atomic hook variants are not used by the traced HTTP path; even
   `insertBatch` and `removeBatch` mutate the tree before the caller commits
   ([source](../index/spatial_index.cpp)).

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
   ([source](../index/spatial_index.cpp#L1200-L1242),
   [#L1280-L1324](../index/spatial_index.cpp#L1280-L1324)). The Boost backend
   also falls back to MBR for unsupported types or exceptions
   ([source](../geo/boost_cpu_exact_backend.cpp#L108-L239)).
   `searchWithin` filters MBRs, `searchContains` is MBR containment, and
   [`searchNearby`/`searchKNN`](../index/spatial_index.cpp#L1480-L1515)
   rank Haversine distance to the MBR center, not distance to the full
   geometry. Their radius/KNN candidate windows use equal degree expansion
   and do not wrap at the antimeridian. Optional Z is not used by nearby/KNN.
   The RPC `geo_query`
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
   outer MBR using metres-as-degrees, then checks Haversine centroid distance
   in meters. The main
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

### Distinct caller and validation paths (2026-12-04)

- Entity PUT/DELETE invoke the
  [PUT hook](../server/entity_api_handler.cpp#L736-L744) and
  [DELETE hook](../server/entity_api_handler.cpp#L1000-L1011); a hook error does not
  fail the entity request. `GeoIndexHooks`
  ([write paths](../api/geo_index_hooks.cpp#L111-L285);
  [delete paths](../api/geo_index_hooks.cpp#L538-L605)) accept differing
  geometry fields/encodings and do not enforce one configured
  `geometry_column`. Branches in the hook do not guarantee consistent support
  for every encoding at every production caller.
- AQL bounding-box operations call
  [`searchIntersects`](../query/query_engine.cpp#L705-L791); AQL join paths use
  [`SpatialJoinIterator`](../query/aql_runner.cpp#L425-L433),
  [#L896-L905](../query/aql_runner.cpp#L896-L905), and
  [#L1150-L1159](../query/aql_runner.cpp#L1150-L1159). RPC
  [`geo_query`](../server/rpc/rpc_service_impl.cpp#L1600-L1758) has a separate
  near/intersects/within implementation.
- The typed GeoJSON validator checks finite WGS84 coordinates and polygon
  ring closure/winding
  ([source](./geo_json_geometry.cpp#L45-L51),
  [#L75-L92](./geo_json_geometry.cpp#L75-L92),
  [#L188-L217](./geo_json_geometry.cpp#L188-L217)), but is not universal.
  AQL `ST_GeomFromGeoJSON` checks type/coordinates
  ([source](../query/let_evaluator.cpp#L793-L824)); EWKB has a separate parser
  ([source](../utils/geo/ewkb.cpp#L641-L811)). QueryEngine `ST_Within` and
  `ST_Contains` use MBR semantics
  ([source](../query/query_engine.cpp#L2615-L2719)); the let evaluator uses a
  separate ray-cast path whose invalid-geometry errors fail open
  ([source](../query/let_evaluator.cpp#L659-L790)). Its distance heuristic
  uses a fixed 59 km/degree approximation for deltas above five degrees
  ([source](../query/let_evaluator.cpp#L560-L615)); this is not a universal
  geodesic or metres contract.
- `SpatialJoinIterator` warns and truncates when `max_pairs` is reached; its
  centroid/Haversine result is not a complete full-geometry predicate. The
  Boost exact backend falls back to MBR behavior for unsupported operations
  or errors, and buffer units are approximate
  ([source](./boost_cpu_exact_backend.cpp#L108-L239)).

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

## Nicht-Ziele

This architecture does not claim uniform geometry-validation enforcement,
exact predicates on every caller, complete join results after a pair cap,
geodesic/metres distance semantics across APIs, GPU execution for every
operation, or measured runtime performance. The open gaps remain tracked in
the [module roadmap](ROADMAP.md).

## Verweise

- Build selection: `src/geo/CMakeLists.txt`,
  `cmake/features/GeoFeatures.cmake`, and `cmake/CMakeLists.txt`.
- Public interfaces: `include/geo/`.
- Focused test registration: `tests/geo/CMakeLists.txt`.

---

**AI_Used:** true · **AI_Models:** unknown · **AI_Contributor:** GitHub Copilot coding agent · **Human_Review:** false · **Human_Author:** ThemisDB Contributors
Exact model backend not verifiable from final document text alone.