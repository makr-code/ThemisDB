---
Author: "ThemisDB Team"
Created: "2026-05-31"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/timeseries/; src/timeseries/; include/storage/rocksdb_wrapper.h; src/storage/rocksdb_wrapper.cpp; src/storage/ROADMAP.md; tests/timeseries/CMakeLists.txt; benchmarks/timeseries/CMakeLists.txt"
---

> Exact model backend not verifiable from final document text alone.

# Timeseries Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Planning record checked for source paths: 2026-10-31 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

> **Status note:** Checkbox states and completion dates below are the recorded
> planning history, not evidence that a build, test, benchmark, or production
> acceptance run passed in this review. A source file's presence alone does not
> verify its behavior.

## Current Status

Implementation sources and public headers are present for ingest, compression,
adaptive flush, query/downsampling, retention, remote-write parsing, and
encrypted chunk handling. This source inventory does not establish production
readiness or end-to-end integration.

## In Progress

- [~] hardening adaptive flush and high-ingest behavior under sustained concurrency pressure (Target: Q3 2026)
- [~] improving diagnostics consistency across ingest, query, and retention stages (Target: Q3 2026)
- [~] stabilizing benchmark-backed release guardrails for timeseries hot paths (Target: Q3 2026)

## Planned Features

- [ ] **[TS-PUB-01]** Define one acknowledged-write contract for direct and
  buffered ingestion (Owner: `timeseries` TSStore/TSAutoBuffer and the `server`
  ingress; Target: v2.5.0, proposed). Reconcile `TimeSeriesApiHandler`'s
  success response with `TSAutoBuffer::push`/`add` queue acceptance:
  document whether a response means queued or durable, propagate or expose
  later flush failure, and order buffer stop/destruction before its borrowed
  TSStore. The current server constructs a separate BufferAPIHandler buffer
  only if a host instantiates that handler; no `TSStore::setAutoBuffer` call
  or production buffer-handler registration was found in `src/`. Do not
  describe this as a wired production path until a real owner is identified.
  On its standard unbuffered path, TSStore writes through the borrowed raw
  `TransactionDB` with fresh `rocksdb::WriteOptions`; it does not inherit the
  wrapper's shared per-write options or `force_sync_on_write`. Coordinate
  effective WAL/sync settings with the [storage durability task](../storage/ROADMAP.md).
  Acceptance must distinguish successful `DB::Write`, explicit sync policy,
  queue acceptance and post-restart persistence; an HTTP 201 or successful
  `Result<void>` alone is not power-loss-durability evidence.
  Add registered tests for direct write failure, batch-flush failure,
  concurrent producers during stop, final-flush failure, and restart both
  with and without explicit WAL persistence; verify caller-visible outcomes,
  retained/replayed points, the approved caller/tenant gate, effective
  configured write options, and configured/observable memory and time bounds.
  Verify a failed storage write cannot move an enabled late-arrival watermark
  past data that was not committed.
  Preserve existing HTTP responses unless compatibility is explicitly
  approved.

- [ ] **[TS-DATA-01]** Make series identity and representation semantics
  unambiguous (Owner: `timeseries` TSStore and Gorilla codec; Target: v2.5.0,
  proposed). Specify the canonical identity `(metric, entity, timestamp_ms)`,
  timestamp units/boundaries, the numeric value type (`double`), unit/sample
  kind semantics, and whether tags/metadata are per-sample. Ensure accepted
  names cannot alias through the current colon-joined raw, buffer, and
  compressed keys or `metric:entity` batch grouping. Define raw-versus-chunk
  authority and same-identity upsert/read behavior; compressed round trips
  must not silently apply the first point's tags/metadata to heterogeneous
  samples. Add tests for delimiter-bearing metric/entity pairs, two distinct
  series in one Gorilla batch, repeated timestamps, mixed raw/chunk copies,
  heterogeneous labels/metadata, zero/negative and boundary timestamps, and
  query results by entity and time range.

- [~] **[TS-SVR-01]** Propagate request cancellation/deadlines through
  strict query and raw aggregation (Target: v2.5.0). `QueryOptions` now carries
  an optional `RequestContext`; scans and Gorilla decoding poll cancellation
  and deadlines and strict query failures preserve malformed raw/chunk
  corruption. `aggregateStrict()` deliberately uses raw scans because the
  legacy aggregate optimizer probes TSStore without request context; requesting
  that optimizer path with a context returns an explicit error. Focused server
  handler tests cover cancellation, deadline expiry, and malformed raw/chunk
  records. Target/CTest execution remains required before closure.

- [ ] **[TS-AGG-01]** Make aggregate publication and progress fail-visible
  (Owner: `timeseries` continuous aggregates/downsampling and their query
  consumers; Target: v2.5.0, proposed). Specify whether raw samples or
  materialized metrics are authoritative, the source-series/entity scope,
  millisecond window boundaries, output metric identity, value/unit meaning,
  and reader behavior for stale or incomplete materialization. Make query,
  derived-point write, and watermark outcomes observable; a progress boundary
  must not advance when output is missing or its persistence fails. Persist
  and restore downsampling policy/progress or explicitly require a full
  rebuild after restart; do not report estimated windows as verified writes.
  Add restart/fault tests for source-query failure, a failed derived write,
  failure between output and watermark, repeated refresh, and retention
  before/after refresh. Enforce configurable work/window budgets and
  cancellation across query, decode, and materialization without claiming
  unmeasured latency targets.

- [ ] **[TS-RET-01]** Align retention with both storage encodings and derived
  readers (Owner: `timeseries` TSStore/RetentionManager and aggregate
  consumers; Target: v2.5.0, proposed). `deleteOldDataForMetric` currently
  scans raw `ts:` keys, so define and implement correct expiration behavior
  for `tsc:` chunks (including chunks crossing the cutoff) and separately
  configured derived metrics. Specify whether deleted raw ranges remain
  readable from aggregates, may be rebuilt, or invalidate a watermark; avoid
  presenting expired/incomplete rollups as authoritative. Add tests for raw
  and Gorilla expiration, cutoff equality, chunk split/retention failure,
  aggregate rebuild after source deletion, restart, and reader results during
  cleanup. Bound deletion batches and expose partial progress/errors so large
  metric histories do not require one unobservable unbounded batch.

### Short-term (3-6 months)
- [x] tighten deterministic behavior for remote-write and encrypted chunk edge scenarios (Completed 2026-09-16 — test_timeseries_highcardinality_stress.cpp, RemoteWriteEdgeCases)
- [x] expand stress coverage for mixed ingest/query/downsampling workloads (Completed 2026-09-16 — test_timeseries_highcardinality_stress.cpp, HighCardinalitySeriesIngest/ConcurrentDownsamplingStress)
- [x] improve operator-facing diagnostics for retention and flush incidents (Completed 2026-09-16 — RUNBOOK_TIMESERIES_STORE.md)

### Mid-term (6-12 months)
- [~] re-baseline p95/p99 envelopes for ingest, range-query, and flush-sensitive paths (Target: Q1 2027 — bench_timeseries_dedicated_gates.cpp TS-BM-01..TS-BM-04 in place; hardware run required)
- [~] broaden benchmark depth for remote-write and lifecycle workload diversity (Target: Q1 2027 — bench_timeseries_dedicated_gates.cpp TS-BM-01..TS-BM-04 in place)
- [x] harden long-run reliability under sustained timeseries load (Completed 2026-09-16 — tests/integration/test_timeseries_store_soak.cpp)

## Implementation Phases

### Phase 1: Design / API Contract
- [x] freeze timeseries ingest/query/lifecycle contracts for current major line (Completed 2026-07-29)
- [x] define explicit error taxonomy for flush, query, and retention incidents (Completed 2026-07-29)

### Phase 2: Core Implementation
- [x] complete hardening for TSStore, flush controller, and query internals (Completed 2026-09-16 — stress/soak coverage validates runtime contracts)
- [x] align encrypted chunk and remote-write behavior to bounded runtime contracts (Completed 2026-09-16 — RemoteWriteEdgeCases stress test)

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for buffer pressure, retention faults, and remote-write validation errors (Completed 2026-09-16 — RemoteWriteEdgeCases / FlushReliability soak)
- [x] unify diagnostics across ingest, lifecycle, and integration incident classes (Completed 2026-09-16 — RUNBOOK_TIMESERIES_STORE.md)

### Phase 4: Tests
- [x] expand focused regressions for adaptive flush, range-query, and encryption edge scenarios (Completed 2026-07-29 — test_timeseries_contract_hardening_focused.cpp, TSCH-01..TSCH-16)
- [x] extend deterministic stress fixtures for concurrent ingest/query workloads (Completed 2026-07-29)
- [~] **STO-08 temporal correctness evidence:** production-backed ordering,
  delimiter validation, large-window aggregation, concurrent acknowledged
  ingestion, restart, compressed retention boundary, and compaction failure
  recovery are registered in
  `tests/timeseries/test_sto08_temporal_correctness.cpp`; focused CTest and
  coverage artifacts remain required before closure (Target: v3.0.0)

### Phase 5: Performance and Hardening
- [x] lock benchmark-backed release gates for timeseries hot paths (Completed 2026-07-29 — bench_timeseries_release_gates.cpp, TSRG-01..TSRG-06)
- [x] validate p95/p99 and throughput behavior against release baselines (Completed 2026-08-07)

### Phase 6: Documentation and Acceptance
- [x] core timeseries module docs aligned to source-verifiable behavior (Completed 2026-08-07)
- [x] roadmap/future planning separated from historical changelog entries (Completed 2026-08-07)
- [x] timeseries_api_contract.h frozen contract header published (Completed 2026-07-29)
- [x] PHASE_6_ACCEPTANCE_CHECKLIST.md created with all acceptance criteria (Completed 2026-08-07)
- [x] operator documentation complete including tuning guide and troubleshooting (Completed 2026-08-07)
- [x] performance characteristics documented in PERFORMANCE_EXPECTATIONS.md (Completed 2026-08-07)

## Production Readiness Checklist

- [x] core timeseries surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] timeseries_api_contract.h frozen contract header (Phase 1 closure, 2026-07-29)
- [x] test_timeseries_contract_hardening_focused.cpp — TSCH-01..TSCH-16 (Phase 4 closure, 2026-07-29)
- [x] bench_timeseries_release_gates.cpp — TSRG-01..TSRG-06 gate benchmarks (Phase 5 closure, 2026-07-29)
- [x] remaining hardening tasks closed for ingest/flush/lifecycle edge paths (Completed 2026-09-16 — Wave D soak/stress/runbook pass)
- [x] release benchmark stabilization complete (Completed 2026-09-16 — bench_timeseries_dedicated_gates.cpp TS-BM-01..TS-BM-04)

## Known Issues and Limitations

- runtime behavior depends on workload shape, flush configuration, and storage profile.
- selected flush, retention, and encrypted chunk edge scenarios need continued hardening.
- benchmark depth should continue expanding for broader timeseries workloads.
- STO-08 focused execution and measured benchmark artifacts remain release
  evidence gates; source registration alone is not acceptance evidence.

## Breaking Changes

No breaking timeseries contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `timeseries`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Completed 2026-09-16 — test_timeseries_highcardinality_stress.cpp, bench_timeseries_dedicated_gates.cpp, RUNBOOK_TIMESERIES_STORE.md)
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Completed 2026-09-16 — tests/integration/test_timeseries_store_soak.cpp)
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Completed 2026-09-16 — docs/operability/RUNBOOK_TIMESERIES_STORE.md)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [x] This module's distributed/acceleration paths fail closed (Completed 2026-09-16 — flush/remote-write fail-safe validated in soak/stress)
- [~] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027 — bench_timeseries_dedicated_gates.cpp TS-BM-01..TS-BM-04; hardware run required)
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Completed 2026-09-16 — RUNBOOK_TIMESERIES_STORE.md)
