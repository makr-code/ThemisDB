---
Author: "ThemisDB Team"
Created: "2026-12-01"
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

Exact model backend not verifiable from final document text alone.

# Geo performance benchmark map

## Scope

This page maps benchmark sources for the integrated geo implementation; it does
not report measured performance or declare that a target has passed. Benchmark
sources are under `benchmarks/geo/`. The
optional external Geo plugin build was not benchmark-audited here.

## Registered benchmark sources

| Source | Cases / scope | Important interpretation |
|---|---|---|
| `bench_geo_cpu_gpu.cpp` | CPU exact/approximate and GPU backend `batchIntersects`, `exactIntersects`, geodesic distance, and buffer cases | GPU cases skip if the backend is unavailable. Run output alone must be checked to determine whether GPU execution occurred. |
| `bench_geo_cuda_kernel_gating.cpp` | CUDA-gated Haversine, point-in-polygon, and Vincenty batch calls, plus CPU baseline cases | GPU cases skip when CUDA is unavailable. The current `computeVincentyBatch()` implementation reports CPU fallback, so its benchmark is not evidence of GPU Vincenty execution. The source labels are targets, not a result comparison. |
| `bench_geo_release_gates.cpp` | `BM_GRG01_PointInPolygon`, `BM_GRG02_BboxQuery`, `BM_GRG03_GeoJsonParse`, `BM_GRG04_HaversineDistance`, `BM_GRG05_SpatialJoin`, `BM_GRG06_BackendSelection` | These are deterministic, CPU-only mock implementations, not production geo-path measurements. Their source labels describe p99 target values; they do not prove a target passed. |
| `bench_spatial_index.cpp` | `BM_RTree_BulkLoad`, `BM_RTree_Intersects`, `BM_RTree_Contains`, `BM_RTree_IncrementalInsert`, plus a linear-scan comparison | Uses `GeoRTree`; input sizes and complexity settings are declared in the benchmark source. |
| `bench_spatial_join.cpp` | `BM_SpatialJoin_First1000`, `BM_SpatialJoin_AllPairs`, `BM_SpatialJoin_IndexBuild` | Uses the production join API; benchmark comments describe fixture sizes and caps. The fixture/threshold is not a universal service-level objective. |
| `bench_geo_dbscan.cpp` | `BM_GeoDBSCAN_CPU`, `BM_GeoDBSCAN_GPU` | The GPU configuration requests GPU use, but the result must be inspected to distinguish GPU execution from fallback. |
| `bench_geojson_parse.cpp` | `BM_GeoJSONParse_MultiPolygon_100k` | Builds and validates typed geometry from generated GeoJSON; it is not the same workload as the minimal parser mock in the release-gate file. |

`benchmarks/geo/CMakeLists.txt` globs `bench_*.cpp` when
`THEMIS_BUILD_BENCHMARKS` is enabled and Google Benchmark is available. The
spatial-index and spatial-join sources are excluded there because they retain
their existing top-level benchmark target registration. Registration is not
evidence that a benchmark was built or run.

## Runtime cost caveats (source-backed, not measured)

The spatial index may use a linear scan when Boost is unavailable; that
degraded path is not evidence of R-tree latency. Indexed candidates can still
incur serial entity reads and geometry rechecks in `searchIntersects`
([`spatial_index.cpp`](../index/spatial_index.cpp#L1200-L1242),
[#L1280-L1324](../index/spatial_index.cpp#L1280-L1324)). Spatial joins have
typical `O(n log m + candidates)` work after building the inner index, but
overlapping bounding boxes can produce a worst case of `O(nm)`
([`spatial_join.cpp`](./spatial_join.cpp#L31-L119),
[#L201-L275](./spatial_join.cpp#L201-L275)). These are source-derived
complexity/cost caveats, not measured latency or p99 claims. The CPU-mock
GRG benchmarks and benchmark registration do not establish production
candidate I/O cost or runtime performance.

## Release correctness and latency gates

Before geo index release sign-off, run the same revision with a CPU-only
configuration and, separately, the intended CUDA/HIP configuration:

```sh
cmake --build <build-dir> --target module_geo_test_geo_rtree_focused
ctest --test-dir <build-dir> \
  -R '^test_geo_rtree_GeoFocusedTests$' --output-on-failure
cmake --build <build-dir> --target module_geo_test_rtree_cursor_focused
ctest --test-dir <build-dir> \
  -R '^test_rtree_cursor_GeoFocusedTests$' --output-on-failure
```

The focused gates require:

1. invalid/non-finite/out-of-range/non-4326 geometry is rejected without
   changing the previous index;
2. invalid query state returns an explicit failure and no hits;
3. cursor mutation is reported as `STALE`;
4. the 100,000-result cap reports `QUERY_RESULT_TRUNCATED`, never a complete
   result;
5. Boost-enabled builds actually report and exercise the R-tree path, while
   linear fallback output is labeled degraded and cannot satisfy R-tree
   speedup claims.

Latency measurement requires a stored manifest containing revision, compiler,
build type, geo flags, CPU/GPU model, dataset seed, warm-up/iteration count,
full benchmark output, and pass/fail evaluation. Current microbenchmark
numeric targets remain proposals until that manifest is reviewed; no checked
in file in this directory claims a fresh pass.

## Interpreting results

For comparisons, record the repository revision, build profile/compiler,
hardware, relevant geo build flags, benchmark arguments, selected backend, and
the complete run output/manifest. Compare the same case and setup against its
baseline. A configured target, benchmark label, or CPU fallback is not a
measurement of GPU performance.

There is no current benchmark source in this directory for `GeoFaissKnn`.
`src/geo/EMBEDDING.md` describes a candidate
accuracy/latency test plan; treat it as a proposal, not measured evidence.

## Source references

- Benchmark definitions and target registration:
  `benchmarks/geo/`.
- Geo benchmark CMake:
  `benchmarks/geo/CMakeLists.txt`.
- Build and runtime configuration:
  `cmake/features/GeoFeatures.cmake` and `src/geo/CMakeLists.txt`.

---

**AI_Used:** true · **AI_Models:** unknown · **AI_Contributor:** GitHub Copilot coding agent · **Human_Review:** false · **Human_Author:** ThemisDB Contributors
Exact model backend not verifiable from final document text alone.
