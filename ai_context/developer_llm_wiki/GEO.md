---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-04"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Geo module context

## Source authority

This operational synthesis is subordinate to `ROADMAP.md`, `src/geo/ROADMAP.md`,
`include/geo/geo_api_contract.h`, and the current implementation in
`include/geo/` and `src/geo/`.

## Spatial-index contract

- `GeoRTree::insert()` and `bulkLoad()` reject invalid, non-finite,
  out-of-range, empty, unsupported-SRID, and over-capacity WGS84 geometry
  with `GeoErrorCode`; failed bulk replacement preserves the prior in-memory
  index.
- `intersects()` and `contains()` return `GeoRTreeQueryResult`. More than
  100,000 matching keys is reported as `QUERY_RESULT_TRUNCATED`; it is not a
  complete result.
- Invalid query MBRs and points fail with an empty result and an error status.
- `GeoRTree` uses serialized writers and shared readers. Cursor snapshots use
  atomic versioning and report `STALE` after mutation.
- Linux selects Boost.Geometry when `THEMIS_GEO_BOOST_BACKEND` and the required
  headers are available. Linear scan is a degraded availability path and is
  not evidence of R-tree latency.

## Boundaries and open risks

The in-memory validation boundary does not establish atomic publication
between primary entity state, persisted sidecars, and query-visible caches.
HTTP PUT and batch PUT attempt to remove the transaction preimage's sidecar
after commit before processing the post-encryption representation. This is
best-effort; unavailable preimages and hook failures can leave stale entries,
and protected geometry is not inserted into a new sidecar.
HTTP DELETE likewise passes its transaction JSON preimage to the hook after
commit; cleanup remains best-effort and outside the entity transaction.
Exact geometry predicate fidelity, cross-module recovery, and fresh
production p95/p99 evidence remain release gates in `src/geo/ROADMAP.md`.
CPU fallback must be labeled by the owning API and monitored separately from
GPU availability.

## Validation

Focused evidence targets are:

- `module_geo_test_geo_rtree_focused`
- `module_geo_test_rtree_cursor_focused`
- `test_geo_rtree_GeoFocusedTests`
- `test_rtree_cursor_GeoFocusedTests`

Benchmark sign-off additionally requires revision, build flags, compiler,
hardware, backend selection, seed, warm-up/repetitions, full output, and a
correctness comparison to a trusted linear reference.
