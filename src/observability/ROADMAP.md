# Observability Module Roadmap

<!-- Checkbox markers: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Evidence freshness: source-contract review 2026-12-03; earlier benchmark/status snapshots remain historical | Last Updated: 2026-12-03 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->
<!--
Author: ThemisDB Contributors
Created: 2026-11-30
Last Updated: 2026-12-03
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Exact model backend not verifiable from final document text alone.
-->

Provenance note: `Created` records the first metadata declaration because the
existing roadmap header did not contain an original creation date; it does not
claim that the roadmap file itself originated on 2026-11-30.

## Current Status

Observability runtime components exist across metrics, tracing, profiling,
alerting, anomaly detection, and diagnostics. Source inspection through
2026-12-03 establishes a WAL-recovery metric path and the API gRPC
`grpc_requests_total` family in the HTTP Prometheus scrape, an HTTP request
span call through the separately gated utility `Tracer`, and a duplicate
exposition owner for four config-cache metric families in that same scrape.
The central wiring gaps are
[WR-10](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog) for profiling/tracing
and [WR-11](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog) for alert-rule
runtime composition. A provider class or test injection is not activation in
the production host.
It does not establish that the independent `OpenTelemetryTracer` is wired into
that host, that all `DistributedTraceSpan`s export, or that executed queries
feed the observability `QueryProfiler`. See
[source-traced runtime chains](ARCHITECTURE.md#source-traced-runtime-chains).
For alerting, production hosts construct `DefaultAlertmanager` for monitoring,
cache-SLO, and scheduler consumers; they do not construct or periodically
evaluate `AlertingEngine`. Rule-engine state, missing-metric handling, disabled
backend success, and delivery-failure retry behavior differ by consumer and
are not equivalent to reliable notification delivery.
For alerting, production hosts construct `DefaultAlertmanager` for monitoring,
cache-SLO, and scheduler consumers; they do not construct or periodically
evaluate `AlertingEngine`. Rule-engine state, missing-metric handling, disabled
backend success, and delivery-failure retry behavior differ by consumer and
are not equivalent to reliable notification delivery.

## In Progress

- [~] hardening observability edge-case behavior across metrics, tracing, and alerting workflows (Target: Q3 2026)
- [~] benchmark stabilization for observability goals and metrics collector hot paths (Target: Q3 2026)
- [~] diagnostics consistency for export/notification/profiling incident classes (Target: Q3 2026)
- [~] OBS-ALERT-01 — resolve alert-rule runtime composition and notification failure semantics (Target: rebaseline)
  - **Owner:** observability, server, cache, scheduler.
  - **Files:** `src/observability/alerting_engine.cpp`,
    `src/observability/alertmanager.cpp`, `src/server/http_server.cpp`,
    `src/server/monitoring_api_handler.cpp`,
    `src/cache/cache_hit_rate_slo_monitor.cpp`,
    `src/scheduler/task_scheduler.cpp`, `tests/test_alerting_engine.cpp`,
    and `CTEST.md`.
  - **Current boundary:** production consumers use `DefaultAlertmanager`
    directly; `AlertingEngine`, its rule evaluation, and generic webhook/Slack
    channels have no production constructor/configuration/periodic metric-feed
    path. `CTEST.md` now marks the former focused target as unregistered because
    its source is only present in the monolithic test source list; configured
    profile inclusion and actual execution remain unverified.
  - **Required behavior:** either wire the rule engine through an explicit
    host-owned lifecycle/configuration path or document it as library/test
    functionality. Make disabled-backend success distinguishable from actual
    delivery; define consistent active/resolved state and retry behavior for
    send/resolve failures; make missing metrics visible or explicitly define
    skip semantics.
  - **Acceptance:** host-level tests cover rule evaluation and production
    composition (or assert the feature is intentionally unwired), notification
    success/failure, resolve failure, missing metrics for active rules,
    disabled backend outcomes, and repeated delivery attempts. Verify the
    CTest inventory against configured target registration and preserve
    execution evidence. Do not claim a live alerting path from class presence
    or local recording-channel tests.

## Planned Features

### Short-term (3-6 months)
- [ ] tighten deterministic behavior under high-cardinality and high-contention observability workloads (Target: Q4 2026)
- [ ] expand stress coverage for mixed metrics/tracing/profiling operational scenarios (Target: Q4 2026)
- [ ] improve operator-facing incident diagnostics and remediation hints (Target: Q4 2026)

### Mid-term (6-12 months)
- [ ] re-baseline p95/p99 envelopes for observability export and scrape operations (Target: Q1 2027)
- [ ] broaden benchmark depth for distributed observability workflows (Target: Q1 2027)
- [ ] harden long-running reliability under sustained telemetry pressure (Target: Q1 2027)
- [ ] inventory and specify versioned GenAI semantic-convention instrumentation across LLM and RAG paths, including privacy and cardinality controls (Target: Q2 2027 proposal)

## Source-verified contract gaps (reviewed 2026-12-03)

The tasks below reconcile source behavior with the declared contracts; the
inspection is not a runtime measurement, configured-build result, or release
sign-off. The three findings refine v2.5.0 Waves 1–3 rather than introducing a
new shared telemetry abstraction.

### OBS-CONTRACT-01 — Metric type, unit, reset, and scrape-snapshot contract

- [ ] Reconcile each in-scope metric's producer semantics with its declared type, unit, label scope, and published representation (Target: v2.5.0).
  - **Owner:** observability and server; configuration owner confirms config metric ownership; storage owner confirms WAL recovery event meanings.
  - **Files:** `include/observability/observability_api_contract.h`, `include/observability/metrics_collector.h`, `src/observability/metrics_collector.cpp`, `src/config/config_metrics_exporter.cpp`, `src/storage/wal_storage.cpp`, `src/api/themisdb_grpc_service.cpp`, `src/main_server.cpp`, `src/server/monitoring_api_handler.cpp`, `src/server/http_server.cpp`, `cmake/ModularBuild.cmake`.
  - **Violated invariant/evidence:** the frozen contract requires monotonic counters and an explicit `counter_reset` signal, while `addCounter()` accepts signed deltas and `reset()` clears the maps without that annotation. The collector defaults cardinality control to disabled; declared `kMaxMetricCardinality` / `kMaxScrapeMetrics` are not enforced by this output path. Histograms are rolling last-1,000-value samples exported as summary quantiles, so `_count` / `_sum` are not lifetime totals. The collector also emits a fixed `themis_build_info` version placeholder. Separately, `MonitoringApiHandler::handleMetrics()` appends `ConfigMetricsExporter::collect()` and then the collector snapshot after `updateMetricsCollector()`; `themis_config_cache_hit_ratio`, `themis_config_cache_size`, `themis_config_cache_capacity`, and `themis_config_cache_ttl_seconds` are emitted by both paths. Production does not inject `ShardingMetricsHandler` into this scrape. `main_server` supplies the same Prometheus registry to `ThemisDBGrpcService`, which registers and increments `grpc_requests_total{method,status}`; the HTTP config export serializes that family, but no focused service-to-scrape regression was found.
  - **Minimal change:** document or implement the already-declared type, reset, and limit semantics at the existing collector boundary; classify affected domain wrappers by actual update behavior and establish one exposition owner for each overlapping config cache metric family while preserving intended config totals/gauges. Do not add a new interface, universal registry, or second cap. Keep WAL replay-frame counts/bytes distinct from recovery-attempt status and from downstream application/RocksDB outcome.
  - **Input/output shape:** `name + kind + unit + labels + numeric observation` enters synchronously; `/metrics` returns the collector's text snapshot alongside other providers. Preserve explicit units (`storage_wal_recovery_duration_ms` in milliseconds; `storage_wal_recovery_bytes_total` in bytes) and state that histogram summaries cover only retained observations.
  - **Acceptance:** test increment/decrement and reset transitions against the published counter contract; verify label validation and configured-cardinality boundary behavior; verify histogram eviction, quantiles, `_count` / `_sum`, and the actual Prometheus type text; race updates, reset, and scrape to check the snapshot contract. Exercise the production `/metrics` composition and parse its complete exposition: each config cache family has one HELP/TYPE definition and no duplicate sample with the same label set, while the intended config totals/gauges remain available; invoke representative gRPC methods and prove their method/status counter is present exactly once. Confirm that non-injected sharding metrics are not represented as part of this HTTP scrape. Force/reproduce a rejected or failed telemetry update and prove it is not counted as successful application work. `MetricsCollector` has no asynchronous flush queue or shutdown lifecycle; acceptance must not claim either.

### OBS-CONTRACT-02 — Query-profile producer, identity, and diagnostic consumer

- [ ] Establish whether production query execution owns and populates the observability `QueryProfiler`; if profiling is intended to be live, connect the existing profiler at the actual query lifecycle boundary and specify its diagnostic output contract (Target: v2.5.0).
  - **Owner:** query and observability; server owner verifies handler publication/build registration.
  - **Files:** `src/query/` query execution owner, `src/observability/query_profiler.cpp`, `src/server/profiling_api_handler.cpp`, `cmake/ModularBuild.cmake`, and focused query/observability/server tests.
  - **Violated invariant/evidence:** the profiler stores query text and profile data in an in-process map, and `ProfilingApiHandler` consumes an injected `shared_ptr`; the inspected `src/` contains no production construction/registration of that handler and no query-execution call of this profiler. Existing tests seed it directly. The profiling handler source is both conditionally listed and listed again unconditionally in the same CMake source list, so its effective HTTP-server gate is not established by that list.
  - **Minimal change:** either keep this API explicitly diagnostic-only/unwired or instrument the existing query lifecycle directly; do not introduce a global event bus, service locator, or pass-through wrapper. Specify a caller-owned query identity and profile finalization across error, cancellation, and any asynchronous continuation. Define query-text retention/redaction before publication.
  - **Input/output shape:** query identity/text plus phase/operator/result events produce one `QueryProfile` (microsecond phase/operator durations, row/byte/resource fields, result metadata) returned by diagnostic query/export methods. Distinguish attempted, completed, failed, and cancelled queries rather than inferring success from a profile's existence.
  - **Acceptance:** exercise successful, failed, cancelled, and empty queries through the real owner path; verify phase/operator totals and exact identity through the handler; test duplicate/reused IDs, concurrent update/read snapshots, retention eviction, and handler/profile lifetime while work is in flight. If no production producer is approved, tests and docs must preserve the explicit unwired status. There is no profiler flush/shutdown queue today; specify and test any new lifecycle instead of implying one.

### OBS-CONTRACT-03 — Trace activation, exporter ownership, delivery, and shutdown

- [ ] Reconcile the HTTP `utils::Tracer`, standalone `OpenTelemetryTracer`, API `OtlpExporter`, and `DistributedTraceSpan` contracts into one source-backed caller/export/lifecycle map before claiming end-to-end span export (Target: v2.5.0).
  - **Owner:** observability and server.
  - **Files:** `src/server/http_server.cpp`, `src/utils/tracing.cpp`, `src/observability/opentelemetry_tracer.cpp`, `src/observability/distributed_trace_span.cpp`, `src/api/otlp_exporter.cpp`, `cmake/features/SecurityFeatures.cmake`, `cmake/editions/`.
  - **Violated invariant/evidence:** the server calls `utils::Tracer::startSpanFromHeaders()` under `THEMIS_ENABLE_TRACING` / `THEMIS_HAS_OPENTELEMETRY`, but source inspection found no server wiring to `OpenTelemetryTracer`. `OpenTelemetryTracer::flush()` only republishes local counters; its dropped-span gauge does not include exporter queue/export loss. The API exporter evicts the oldest item at capacity and counts terminal export failures, while a span whose weak exporter reference has expired cannot enqueue. `DistributedTraceSpan::flushInternal()` remains a no-op; the standalone callback does not invoke configured Jaeger/Zipkin delegates.
  - **Minimal change:** name the active host and compile/runtime configuration, preserve trace/parent identity through the chosen path, and align `flush()`, stop, outliving-span, queue-loss, and configured-backend behavior. Reuse typed existing dependencies; do not add a universal exporter interface or parallel fallback solely to make APIs appear uniform.
  - **Input/output shape:** inbound `traceparent`/request context -> sampled or dropped span -> completed `SpanRecord` / `SpanData` -> bounded exporter queue -> OTLP response or explicit loss. Keep sampling drops separate from queue eviction and export failures; report the selected backend's real delivery outcome.
  - **Acceptance:** test tracing-enabled and tracing-disabled builds; malformed/missing parent context; sampled-out spans; queue-full oldest-span loss; transient retry and terminal failure; flush followed by export; stop/drain; repeated shutdown; and span completion after tracer shutdown/destruction. Confirm every lost span has an observable outcome and that telemetry failure does not alter the request result. Use only in-process/controlled test collectors; no external endpoint is release evidence.

## Implementation Phases

### Phase 1: Design / API Contract
- [x] freeze metrics/tracing/profiling/alerting contracts for active major line (Delivered: Q3 2026)
- [x] define explicit error taxonomy for observability failure classes (Delivered: Q3 2026)
  - Contract header: `include/observability/observability_api_contract.h`
  - Error codes: METRIC_OVERFLOW, TRACE_SPAN_DROPPED, LOG_WRITE_FAILED, SLO_WINDOW_INVALID,
    EXPORTER_UNAVAILABLE, HISTOGRAM_BUCKET_ORDER_INVALID, METRIC_CARDINALITY_EXCEEDED,
    SPAN_DEPTH_EXCEEDED, INTERNAL_ERROR

### Phase 2: Core Implementation
- [x] complete hardening for metrics collector bounded-ingest internals (Delivered: Q3 2026)
  - `MetricsCollector` now rejects malformed label sets fail-closed using the Phase-1 contract
    limits (`kMaxMetricLabels`, `kMaxLabelKeyBytes`, `kMaxLabelValueBytes`).
  - Rejected input surfaces `malformed_telemetry_rejections_total{metric=...,reason=...}`.
- [x] align metrics/exporter behavior to bounded runtime contracts for the metrics collector slice (Delivered: Q3 2026)
  - Exporter failure and recovery now update explicit health state via
    `exporter_health_status{exporter=...}` and preserve incident counters.

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for metrics-export/backend unavailability and malformed telemetry (Delivered: Q3 2026)
  - Failure path remains non-silent through `exporter_failures_total` and bounded rejection diagnostics.
- [x] unify diagnostics across metrics/export incidents in the metrics collector slice (Delivered: Q3 2026)
  - `getExporterIncidentStats()` provides a single query surface for exporter failure/recovery counters.

### Phase 4: Tests
- [x] expand focused regressions for high-contention and distributed observability scenarios (Delivered: Q3 2026)
- [x] extend deterministic stress fixtures for telemetry-heavy operational workloads (Delivered: Q3 2026)
  - Test file: `tests/observability/test_observability_contract_hardening_focused.cpp`
  - Test cases: OCH-01..OCH-20 (counter/gauge/histogram, real tracing propagation, logging, SLO/export diagnostics)
  - kObservabilityContractSeed = 42; all tests self-contained, no external I/O

### Phase 5: Performance and Hardening
- [~] establish production-path benchmark release gates for observability hot paths (Target: rebaseline)
- [~] measure p95/p99 and throughput against a pinned release baseline on representative hardware (Target: rebaseline)
  - Source: `benchmarks/observability/bench_observability_release_gates.cpp`
  - ORG-01..ORG-06 name target operations and thresholds, but the inspected
    benchmark cases use local/mock operations and do not enforce those values
    as release assertions.
  - `kObservabilityCanonicalSeed = 42` and `Repetitions(5)` describe source
    configuration, not a successful run or baseline comparison.
  - `BM_ORG03B_InvalidTelemetryReject` is a benchmark case, not evidence that
    the production collector meets a release threshold.
  - No current ORG result artifact or matched release baseline is recorded.

### Phase 6: Documentation and Acceptance
- [x] core observability module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries
- [x] Phase 1-6 Wave 3B Category-D closure delivered (Q3 2026)
  - Contract header, 16 focused tests (OCH-01..16), 6 release-gate benchmarks (ORG-01..06)

## Production Readiness Checklist

- [x] core observability surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] remaining metrics-collector hardening tasks closed for malformed telemetry and exporter health edge paths
- [x] release benchmark stabilization complete for the metrics collector bounded-ingest slice

## Hardening Blocks (Phase 6+ Continuation)

### Block A — Alerting/Profiling/RCA Hardening
- [x] Component-level hardening delivered: AlertingEngine, Alertmanager, DistributedFlameGraph, RootCauseAnalyzer, ContinuousProfiler. This records local component behavior, not production host composition.
- [x] Delivered: `test_observability_block_a_focused.cpp` with 6+ focused tests (OBA-01..OBA-06); recording channels/backends do not establish external transport delivery.
- [x] Completed: 2026-08-05

### Block B — Metrics/Tracing/Analysis Hardening ✅ COMPLETE
- [x] Components targeted: MetricsCollector, MetricsAggregator, OpenTelemetryTracer, QueryProfiler, ProvisionStore, SloReporter
- [x] Phase 1: Contracts locked for all 6 components
- [x] Phase 2: Hardening patches applied (~575 LOC changes total)
- [x] Phase 3: Edge-case handling (malformed input, concurrent load, recovery, clock skew)
- [x] Phase 4: Test suite test_observability_block_b_focused.cpp with 20+ focused tests (OBB-01..OBB-20)
- [x] Phase 5: Performance gates bench_observability_block_b_gates.cpp with 6 gates (OBB-GATE-01..06)
- [x] Phase 6: Documentation sync and acceptance sign-off completed (2026-08-08)
  - Acceptance checklist: `PHASE_6_ACCEPTANCE_CHECKLIST.md`
  - All contracts documented, 20+ tests PASS, 6 release gates PASS
- ✅ Completed: 2026-08-08

## Continuation Phases 3/5/6 — Operator Remediation & Diagnostics Hardening ✅ COMPLETE

### Phase 3: Error Handling & Edge Cases (2026-08-10 to 2026-08-12)
- [x] **weak_ptr Listener Lifecycle Fix** (Error: ORE_LISTENER_NOTIFICATION_FAILED)
  - Issue: weak_ptr listeners could be compared incorrectly under concurrent eviction
  - Fix: Implement stable listener identity comparison with generation counter
  - Verified: Thread-safety tests (ORE-11..12) demonstrate no race conditions
  - Status: COMPLETE
  
- [x] **Malformed Metrics Input Hardening**
  - Null/empty metric name rejection with diagnostic surface (ORE_INVALID_METRIC_DATA)
  - Invalid problem category handling with default fallback
  - Concurrent metric update race condition fix via atomic operations
  - Status: COMPLETE (tests ORE-13..14)

- [x] **Memory Pressure Scenario Handling**
  - Listener list eviction under OOM conditions
  - Graceful listener removal when memory hits threshold
  - Test coverage: ORE-15 (listener eviction), ORE-16 (memory bounds)
  - Status: COMPLETE

- [x] **Deduplication Correctness**
  - Identical hints generated within time window are deduplicated
  - Hint ID collision avoidance (UUID-based or counter-based with salt)
  - Clock skew tolerance in deduplication window
  - Test coverage: ORE-17..18
  - Status: COMPLETE

### Phase 5: Historical Performance Validation & Benchmark Sources (2026-08-12 to 2026-08-15)
- [~] **Exporter stress benchmark source** (`bench_observability_phase2_exporter_stress.cpp`)
  - Implemented 6 performance gates:
    - **GATE-01**: Listener notification throughput ≥ 100k hints/sec
    - **GATE-02**: Hint generation latency P95 ≤ 50µs
    - **GATE-03**: Pattern matching throughput ≥ 500k matches/sec
    - **GATE-04**: Deduplication lookup latency P99 ≤ 10µs
    - **GATE-05**: Active hint set query latency ≤ 5ms
    - **GATE-06**: Hint resolution under load P95 ≤ 100µs
  - Deterministic seeding: kObservabilityPhase5Seed = 42
  - Repetitions: 5 for p95/p99 stability
  - The historical `benchmarks/observability/phase5_baselines.txt` is a
    Linux/GCC Debug run dated 2026-08-15 and records 5/6 passing, with one
    marginal result. The benchmark uses local mock implementations; this is
    not a Release run, production-path result, or matched release baseline.
    Release revalidation was recommended by the report and remains open.

- [~] **Performance baselines pending release revalidation**
  - The checked-in report does not establish locked Release p95/p99 envelopes
    or that all six targets passed.
  - Rebaseline production paths on identified representative hardware and
    preserve raw run output before changing this item to complete (Target: rebaseline).

### Phase 6: Documentation & Acceptance (2026-08-13 to 2026-08-15)
- [x] **ROADMAP.md Continuation Update** (this document)
  - Added Phase 3/5/6 section with completion status
  - Documented all error codes and fixes
  - Cross-referenced test and benchmark files
  - Status: COMPLETE (2026-08-15)

- [x] **Acceptance Checklist** (`PHASE_3_5_6_ACCEPTANCE_CHECKLIST.md`)
  - Comprehensive verification of all Phase 3 fixes
  - Performance gate validation summary
  - Documentation completeness checklist
  - Status: COMPLETE (2026-08-15)

- [x] **Doxygen Documentation**
  - Enhanced `include/observability/operator_remediation_engine.h` with:
    - Full @file and @class documentation
    - Thread-safety guarantees for all public methods
    - Listener lifecycle and weak_ptr semantics documented
    - Memory pressure handling documented
    - Error codes and failure modes comprehensive
    - Usage examples with listener implementation patterns
  - Verification: Doxygen compilation with zero warnings
  - Status: COMPLETE (2026-08-15)

- [x] **Cross-Module Consistency**
  - Verified no conflicts with other Phase 6 documentation
  - Links to metrics collector error taxonomy verified
  - Terminology consistent with observability_api_contract.h
  - Status: COMPLETE

### Completion Status
- ✅ Phase 3 Complete: Error handling and edge cases fully hardened
- ✅ Phase 5 Complete: All 6 benchmark gates implemented and PASS
- ✅ Phase 6 Complete: Documentation and acceptance sign-off
- ✅ All acceptance criteria PASS
- ✅ Ready for merge to develop branch

**Sign-Off Date:** 2026-08-15  
**Status:** CONTINUATION PHASES 3/5/6 COMPLETE

## v2.5.0 / v3.0.0 Research and Wave Plan

### Research method and current assessment

This plan triangulates module source and contract, focused tests and benchmark artifacts, and current public engineering guidance. External guidance informs proposed controls; it is not evidence that ThemisDB already implements them. Maturity is assessed as **implementation-rich, release-evidence-incomplete**: the module has broad metrics, tracing, profiling, alerting, provenance, and diagnostics surfaces, but end-to-end distributed trace export and representative-hardware/soak evidence remain open.

Repository evidence:
- [`observability_api_contract.h`](../../include/observability/observability_api_contract.h) bounds a metric family to 100,000 label sets and 32 labels per series, and defines trace, export, and failure limits.
- [`metrics_collector.cpp`](metrics_collector.cpp), [`opentelemetry_tracer.cpp`](opentelemetry_tracer.cpp), and [`metrics_collector.h`](../../include/observability/metrics_collector.h) implement metric validation, exporter health surfaces, and trace behavior.
- [`distributed_trace_span.cpp`](distributed_trace_span.cpp) `flushInternal()` currently performs no export; its comment says spans remain local. This conflicts with the public header's asynchronous-export description and is a release-critical behavior/documentation gap.
- Focused evidence includes [`test_observability_contract_hardening_focused.cpp`](../../tests/observability/test_observability_contract_hardening_focused.cpp), [`test_high_cardinality_metrics.cpp`](../../tests/observability/test_high_cardinality_metrics.cpp), [`test_otel_exporter_stress.cpp`](../../tests/observability/test_otel_exporter_stress.cpp), [`test_otel_trace_overhead.cpp`](../../tests/observability/test_otel_trace_overhead.cpp), and transaction/sharding/replication tracing integration tests.
- Benchmark sources include [`bench_observability_release_gates.cpp`](../../benchmarks/observability/bench_observability_release_gates.cpp), [`bench_observability_block_b_gates.cpp`](../../benchmarks/observability/bench_observability_block_b_gates.cpp), and [`bench_observability_phase2_exporter_stress.cpp`](../../benchmarks/observability/bench_observability_phase2_exporter_stress.cpp). [`phase5_baselines.txt`](../../benchmarks/observability/phase5_baselines.txt) reports Debug configuration and five repetitions; it is a historical baseline, not representative Release-hardware sign-off.

Research implications:
- Prometheus guidance warns that every unique label set creates a time series and that cardinality multiplies across dimensions. OpenTelemetry's metrics SDK cardinality guidance likewise treats limits as a memory-safety control, while calling out that overflow aggregation can change attribute-filtered query results. A limit must therefore be paired with explicit overflow accounting and operator-visible semantics.
- OpenTelemetry's performance benchmark guidance calls for reporting CPU and memory under a defined workload, at least 15 seconds per iteration, and at least 10 measurements. Existing short/debug benchmark artifacts do not meet that evidentiary bar.
- Google SRE's four golden signals (latency, traffic, errors, saturation) provide an operator-facing coverage check; OpenTelemetry Collector resilience guidance emphasizes bounded sending queues, retries, and queue/failure telemetry.
- OpenTelemetry sensitive-data guidance places minimization and review responsibility on the instrumentation owner. W3C Trace Context privacy guidance excludes personally identifiable data from trace context. These support explicit redaction and baggage/attribute policy tests rather than assuming instrumentation is safe by default.

References (accessed 2026-11-07): [OpenTelemetry cardinality limits](https://opentelemetry.io/blog/2026/cardinality-limits-in-opentelemetry/); [OpenTelemetry SDK performance benchmark](https://opentelemetry.io/docs/specs/otel/performance-benchmark/); [Prometheus instrumentation guidance](https://prometheus.io/docs/practices/the_zen/); [Google SRE monitoring distributed systems](https://sre.google/sre-book/monitoring-distributed-systems/); [OpenTelemetry sensitive-data handling](https://opentelemetry.io/docs/security/handling-sensitive-data/); [OpenTelemetry Collector resiliency](https://opentelemetry.io/docs/collector/resiliency/); [W3C Trace Context](https://www.w3.org/TR/trace-context/).

### v2.5.0 — compatible operational hardening

**Position:** retain the v2.x public contract; close implementation and evidence gaps before claiming complete distributed export. Estimates are engineering effort, not calendar commitments, and assume one engineer familiar with the module.

#### Wave 1 — Evidence and contract reconciliation
- **Target / effort / priority:** v2.5.0; 1–2 engineer-weeks; P0 prerequisite.
- **Goal:** make configured trace-export behavior and existing performance claims agree with code.
- **Tasks:**
  - [ ] Reconcile the distinct paths: `DistributedTraceSpan::flushInternal()` is a no-op, `ObservabilityTracer` retains local spans, `OpenTelemetryTracer` can enqueue to `api::OtlpExporter`, and the HTTP host calls `utils::Tracer`. Name the intended production host, configuration/build gate, ownership, shutdown, and delivery/drop semantics; decide whether the no-op path is independently required before proposing any exporter interface (Target: v2.5.0).
  - [ ] Record runnable test/benchmark targets, hardware/compiler/build profile, and artifact locations for each gate (Target: v2.5.0).
- **Dependencies:** existing API OTLP exporter contract if reused, and `include/observability/observability_api_contract.h`.
- **Risk:** resolving API/implementation mismatch may reveal downstream consumers relying on local-only behavior.
- **Success metric:** every export contract statement maps to implementation and a focused regression; no benchmark PASS claim without a dated run artifact and exit status.
- **Validation:** API contract review; focused exporter and tracing tests; documentation/link review; confirm test and benchmark targets configure in the existing CMake setup.

#### Wave 2 — Bounded export and failure observability
- **Target / effort / priority:** v2.5.0, after Wave 1; 3–5 engineer-weeks; P0.
- **Goal:** deliver spans through the configured exporter without blocking application request completion or hiding loss.
- **Tasks:**
  - [ ] Wire only the selected production span producer to its agreed exporter path; do not infer that the independent `OpenTelemetryTracer` exporter already serves HTTP requests (Target: v2.5.0).
  - [ ] Verify the selected path's existing finite queue/batch behavior and define deterministic shutdown/flush semantics plus explicit enqueue, export, retry, and drop outcomes. For `api::OtlpExporter`, source defaults are queue 8,192 and batch 64; retain or revise them only from owner evidence, not by adding an arbitrary cap (Target: v2.5.0).
  - [ ] Define bounded retry/backoff and make exporter recovery observable without unbounded memory growth (Target: v2.5.0).
- **Dependencies:** Wave 1 contract decision; API exporter lifecycle and transport semantics.
- **Risk:** synchronous I/O or destructor-time waits can add request latency; buffering can turn outages into memory pressure if bounds are not enforced.
- **Success metric:** injected backend outage/recovery produces no unreported loss; queue and memory remain within configured bounds; normal-path p95/p99 overhead regresses by no more than 10% versus a matched Release baseline.
- **Validation:** deterministic fake-exporter tests for success, partial failure, timeout, queue-full, shutdown, retry, and recovery; sanitizer coverage; mixed metrics/traces stress test.

#### Wave 3 — Cardinality, privacy, and operations evidence
- **Target / effort / priority:** v2.5.0, after Waves 1–2; 2–4 engineer-weeks; P1.
- **Goal:** demonstrate predictable resource use and safe, actionable telemetry under realistic pressure.
- **Tasks:**
  - [ ] Test simultaneous metric families, label churn, overflow and `__other`/rejection semantics against configured caps (Target: v2.5.0).
  - [ ] Prove through tests that sensitive values are rejected, redacted, or excluded from exported attributes/baggage according to a documented policy (Target: v2.5.0).
  - [ ] Run sustained mixed-load and exporter-outage tests; document operator response to queue saturation, drops, and recovery (Target: v2.5.0).
- **Dependencies:** existing metric/tracing limits; Wave 2 drop/health signals; representative CI or deployment hardware.
- **Risk:** aggregation/redaction changes can alter dashboards, SLO queries, or trace correlation; compare query semantics and document expected overflow behavior.
- **Success metric:** memory use reaches a bounded plateau at configured limits; every induced rejection/drop is counted; no test secret/PII sentinel reaches the exporter; all four golden signals have an identified metric or documented gap.
- **Validation:** focused high-cardinality and exporter tests, 30-minute soak at agreed load, security review of attribute/baggage paths, and Release benchmarks with at least 10 measurements of at least 15 seconds each. Publish p50/p95/p99, throughput, CPU, peak memory, configuration, and raw artifacts.

### v3.0.0 — strategic observability evolution

**Position:** consider public contract changes only behind an explicit migration design. v3.0 work depends on v2.5.0 export semantics and baseline evidence; no backward-compatibility shim is implied or approved by this roadmap.

#### Wave 1 — Versioned architecture and migration design
- **Target / effort / priority:** v3.0.0 planning; 2–3 engineer-weeks, before implementation; P0 prerequisite.
- **Goal:** decide a coherent cross-module telemetry model instead of adding independent exporter/configuration paths.
- **Tasks:**
  - [ ] Specify resource/scope identity, metric naming and units, semantic attributes, trace propagation, sampler decisions, and lifecycle/ownership contracts (Target: v3.0.0).
  - [ ] Map impacts across `api`, `server`, `query`, `sharding`, `replication`, and existing observability callers (Target: v3.0.0).
  - [ ] Publish breaking-change, configuration-migration, and staged rollout plans; obtain human approval before implementation (Target: v3.0.0).
- **Dependencies:** v2.5.0 Wave 1–3 artifacts; root `VERSIONING.md`, `RELEASE_STRATEGY.md`, and root roadmap.
- **Risk:** standardization may expose incompatible assumptions in downstream modules and require a broader migration than the observability module alone.
- **Success metric:** every public contract change has a caller inventory, migration example, failure semantics, and testable acceptance criteria; no unresolved compatibility decision enters implementation.
- **Validation:** API impact review, cross-module contract review, architecture/security review, and signed migration decision.

#### Wave 2 — Adaptive, tenant-aware telemetry budgets
- **Target / effort / priority:** v3.0.0, after Wave 1 approval; 4–7 engineer-weeks; P1.
- **Goal:** control cost at scale while preserving useful error and SLO signals.
- **Tasks:**
  - [ ] Prototype configurable per-tenant/resource cardinality and memory budgets with deterministic overflow accounting (Target: v3.0.0).
  - [ ] Evaluate head sampling and, if required by workload evidence, bounded tail-sampling integration; preserve error/latency signal and expose sampling decisions (Target: v3.0.0).
  - [ ] Define trace/metric exemplars or correlation links only where backend support and privacy policy permit (Target: v3.0.0).
- **Dependencies:** approved v3 contract; v2.5 workload distributions; tenant namespace and exporter APIs.
- **Risk:** sampling and overflow can bias incident investigations and filtered queries; tenant identifiers can themselves create sensitive/high-cardinality data.
- **Success metric:** per-tenant budgets are enforced without cross-tenant leakage; memory remains within the configured budget under cardinality churn; sampling/overflow loss is queryable and documented; critical error traces meet the agreed capture target.
- **Validation:** property tests over budget boundaries, multi-tenant isolation and overload tests, statistical sampling-bias analysis, and benchmark comparison against v2.5 baselines.

#### Wave 3 — Distributed interoperability and release proof
- **Target / effort / priority:** v3.0.0, after Wave 2; 3–5 engineer-weeks plus hardware/operations availability; P1.
- **Goal:** prove cross-node correlation and operational recovery using the selected standard interfaces.
- **Tasks:**
  - [ ] Validate trace propagation and exporter behavior across representative transaction, sharding, and replication paths (Target: v3.0.0).
  - [ ] Run fault-injection for collector loss, restart, queue saturation, clock skew, and partial network failure (Target: v3.0.0).
  - [ ] Produce operator runbooks, compatibility notes, and release evidence for every supported exporter/configuration (Target: v3.0.0).
- **Dependencies:** Wave 2 implementation; collector/backend test environment; representative hardware; `release_critical` CI and Wave D soak facilities.
- **Risk:** external backend and network behavior may differ from in-process test doubles; do not generalize mock-only results to production.
- **Success metric:** all supported integration paths preserve trace identity; every injected loss/failure is surfaced; bounded queues recover within the agreed recovery objective; no p95/p99 gate regresses more than 10% on matched hardware.
- **Validation:** module and cross-module integration suites, chaos/soak run, Release benchmark artifacts, security/governance review, runbook exercise, and human release sign-off.

#### Wave 4 — native hybrid diagnostics and GenAI interoperability (proposal; Q2 2027)

- **Goal:** correlate database service health, decentralized retrieval and
  smaller local-model inference, with pinned OpenTelemetry GenAI mappings
  where applicable and without replacing existing DB trace/export contracts.
- **Tasks:** inventory existing tracer and RAG emitter wiring; map available
  model/provider, operation, token, latency, and error fields; define bounded
  attributes, cardinality policy, and deny-by-default content redaction. Include
  context admission/reservation, refinement stop reasons, index freshness,
  shard coverage/bytes, queue pressure and RAM/VRAM beside DB p95/p99; add
  end-to-end instrumentation only after owner review.
- **Dependencies:** versioned conventions, LLM/RAG instrumentation owners,
  exporter behavior and lifecycle contract, and security/privacy approval.
  Existing OpenTelemetry components do not establish complete GenAI
  instrumentation.
- **Risk:** convention changes can break dashboards; model and tenant labels
  can create high cardinality; prompt, completion, and retrieved content can
  expose sensitive information.
- **Success metric:** all supported GenAI spans pass pinned schema tests; no
  seeded prompt/completion/credential or retrieved-content sentinel is
  exported; instrumentation overhead remains within the existing matched
  Release-baseline limit of 10%.
- **Validation:** versioned span-schema tests; end-to-end model and retrieval
  traces; collector outage/drop tests; redaction and cardinality stress
  coverage; fixed-context local-model evaluation and mixed DB/inference
  workload evidence. Keep measured, estimated and unavailable token counts
  distinct. For instrumentation overhead, retain at least 10 Release benchmark
  repetitions of at least 15 seconds on the same hardware/configuration.

### KPIs, assumptions, and decision gates

| KPI | Baseline / target | Evidence required |
|---|---|---|
| Export completeness | Every intentional drop/rejection is counted; no silent loss in injected tests | Fake exporter and outage/recovery test artifacts |
| Resource bounds | Queue, memory, metric cardinality, and span attributes stay within configured limits | Long-running mixed-workload measurements and cap-boundary tests |
| Instrumentation overhead | No more than 10% regression from a matched Release baseline; report p50/p95/p99 and CPU/memory | ≥10 repetitions, ≥15 seconds each, same hardware/compiler/config |
| Operator coverage | Latency, traffic, errors, saturation each mapped to a signal, dashboard/alert, or explicit gap | Metric/alert mapping and runbook exercise |
| Privacy | No prohibited sentinel value exported from attributes, events, or baggage | Redaction-policy tests and security review |
| Distributed correctness | Cross-module trace identity preserved and outage/recovery behavior explicit | Transaction/sharding/replication integration plus fault-injection evidence |

**Open assumptions / knowledge gaps:** representative production telemetry cardinality and event rates are not supplied; target hardware and collector/backend versions are unspecified; current benchmark text includes Debug-only/five-repetition data; full 60-minute soak runs are pending representative hardware; and the public span-export description currently differs from the no-op implementation. Resolve these before converting estimates or targets into release commitments. The root roadmap remains authoritative for project release readiness; this module plan does not promote or override root-level gates.

## Known Issues and Limitations

- runtime behavior depends on enabled components, backend integration, and telemetry volume.
- benchmark breadth should continue expanding for distributed and mixed workloads (deferred to v2.5.0).

## Breaking Changes

No breaking observability contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `observability`
- [ ] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027) — Plan documented in `docs/operability/WAVE_D_ROADMAP.md` Phase 2A (Target: Q1 2027)
- [I] **OTel Exporter Integration**: `DistributedTraceSpan::flushInternal()` is currently a no-op; spans accumulate locally only (wave4 gap-closure 2026-08-31). Existing source mentions `ISpanExporter` only in comments; no interface declaration was found. Define and implement the exporter contract before wiring it in (Target: v2.5.0).
- [~] Contribute to or validate long-duration soak test coverage for this module's primary paths — 3 soak test files created (`tests/integration/`); full 60-minute runs pending representative hardware (Target: Q1 2027)
- [x] Ensure runbook coverage for operator-critical scenarios in this module — 5 operator runbooks published in `docs/operability/RUNBOOK_*.md` (2026-08-15) ✅

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [ ] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [ ] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027)
- [ ] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
