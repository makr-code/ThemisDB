---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/observability/metrics_collector.h"
  - "../../include/observability/tracer.h"
  - "../../include/observability/opentelemetry_tracer.h"
  - "../../include/observability/alerting_engine.h"
  - "../../include/observability/query_profiler.h"
  - "metrics_collector.cpp"
  - "tracer.cpp"
  - "opentelemetry_tracer.cpp"
  - "../api/otlp_exporter.cpp"
  - "../server/http_server.cpp"
  - "../storage/wal_storage.cpp"
  - "../utils/tracing.cpp"
  - "alerting_engine.cpp"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W44"
---

Exact model backend not verifiable from final document text alone.

# Observability Module Architecture

## Scope, boundaries, and ownership

`src/observability/` owns in-process telemetry collection and observability processing: metrics, spans/trace propagation, query/storage profiling, aggregation, alert rules, log analysis, and diagnostics. External telemetry backends and notification services remain integrations; this module does not own application request semantics.

## Provider / consumer boundary

**Current:** `MetricsCollector` is a process-wide singleton consumed by
directly instrumented code; the verified storage example below is WAL replay,
not RocksDB engine statistics. The live HTTP `/metrics` handler combines that
collector's text with other provider snapshots. There are distinct tracing
implementations: the HTTP server calls the utility `Tracer`, while
`OpenTelemetryTracer` owns a separate configurable API `OtlpExporter` path.
Source inspection does not establish that the HTTP server is wired to that
class. `DistributedTraceSpan::flushInternal()` is a third, currently no-op
path. See the [source-traced chains](#source-traced-runtime-chains) and
[ROADMAP.md](ROADMAP.md).

**Target:** Make each producer, build/runtime gate, output contract, and
loss/lifecycle boundary explicit before claiming end-to-end coverage. Metrics
and traces remain operational telemetry, not a durable audit record.
[`tests/observability`](../../tests/observability/) contains test sources;
source presence alone does not establish configured test execution.

## Components and public interfaces

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Metrics | [`MetricsCollector`](../../include/observability/metrics_collector.h), [`AdvancedMetrics`](../../include/observability/advanced_metrics.h), [`TenantMetricsNamespace`](../../include/observability/tenant_metrics_namespace.h) | Store typed counter/gauge maps and bounded rolling histogram samples; validate labels, apply optional cardinality control, and render Prometheus text. |
| Tracing | [`ObservabilityTracer`](../../include/observability/tracer.h), [`OpenTelemetryTracer`](../../include/observability/opentelemetry_tracer.h), [`DistributedTracingSDK`](../../include/observability/distributed_tracing_sdk.h) | Separate span/propagation implementations with different local-retention, export, and shutdown behavior; see source-traced chains. |
| Profiling and diagnostics | [`QueryProfiler`](../../include/observability/query_profiler.h), [`StorageProfiler`](../../include/observability/storage_profiler.h), [`PerformanceAnalyzer`](../../include/observability/performance_analyzer.h) | Store in-process profiles and derive diagnostics; the query profiler's production producer is not established by the inspected sources. |
| Alerts and analysis | [`AlertingEngine`](../../include/observability/alerting_engine.h), [`Alertmanager`](../../include/observability/alertmanager.h), [`RootCauseAnalyzer`](../../include/observability/root_cause_analyzer.h) | Evaluate configured rules, route notifications, and analyze incidents. |
| Provenance | [`ProvenanceStore`](../../include/observability/provenance_store.h) | Persist and query retrieval-step provenance records through the implementation's RocksDB-backed store. |

## Source-traced runtime chains

The following chains describe inspected source, not a claim that every optional
feature is enabled in a particular deployment.

### 1. WAL recovery events to the Prometheus scrape

`WALStorage::recover()` invokes its replay callback for a verified entry, then
increments `storage_wal_recovery_entries_total` by one and
`storage_wal_recovery_bytes_total` by the encoded frame size in bytes. These
are accepted/replayed WAL frames and bytes, not attempted appends. They do not
carry a separate measurement of downstream RocksDB apply/commit outcome or
successful user requests. Each result passed to `emitRecoveryAuditEvent()`
increments `storage_wal_recovery_attempts_total{status=...}` once and observes
`storage_wal_recovery_duration_ms` from `elapsed_ms` (integer milliseconds
measured from a steady clock). Status values distinguish `COMPLETE`,
`TRUNCATED_TAIL`, `CORRUPTED`, `TIMED_OUT`, and `FAILED`.

The storage helpers call the singleton directly. Metric-write exceptions are
caught and logged, so recovery continues; the entries and bytes increments
are separate updates and do not form an atomic pair. The server routes
`GET /metrics` to `MonitoringApiHandler::handleMetrics()`, which appends
`MetricsCollector::getPrometheusMetrics()` to its Prometheus text response.
Collector histograms are emitted as `summary` quantiles (`0.5`, `0.95`,
`0.99`), not classic Prometheus bucket histograms. They retain only the most
recent 1,000 observations per series; `_count`, `_sum`, and quantiles therefore
describe that retained sample, not the lifetime observation total.

Sources: [`WALStorage` recovery metrics](../storage/wal_storage.cpp#L338),
the [verified replay callback](../storage/wal_storage.cpp#L1060),
the [collector exporter](metrics_collector.cpp#L328), and the
[`/metrics` host route](../server/http_server.cpp#L3942) /
[handler](../server/monitoring_api_handler.cpp#L667).

### 2. HTTP request spans and the separate OTLP exporter path

The HTTP request handler calls
[`Tracer::startSpanFromHeaders("http_request", ...)`](../server/http_server.cpp#L5685).
That utility extracts a valid W3C `traceparent` when present; malformed input
is ignored for parent selection. This implementation is compiled with the
`THEMIS_ENABLE_TRACING` and `THEMIS_HAS_OPENTELEMETRY` conditions. CMake gates
the feature on `THEMIS_ENABLE_TRACING` and the OpenTelemetry dependencies;
the default and edition-specific settings differ, so an inspected source call
does not prove a running exporter.

Separately, a caller that constructs `OpenTelemetryTracer` with an enabled OTLP
configuration creates `api::OtlpExporter` when `otlp` is selected and the
endpoint is non-empty. A completed span becomes a `SpanRecord`, then
`api::SpanData`, and is enqueued on the exporter's background worker. The
exporter defaults to an 8,192-span queue, batches up to 64, wakes every 5,000
ms, retries transient transport/429/503 failures up to three times, and drops
the oldest queued span on overflow while incrementing its own dropped count.
Successful 2xx HTTP POST batches increment the exported count; batches that
exhaust retries increment the drop count. `stop()` joins the worker after
draining its queue. By contrast,
`OpenTelemetryTracer::flush()` only republishes local counters; it does not
flush that queue. Its own `themis_otel_dropped_spans_total` gauge represents
sampling drops, not the exporter's queue/export drops. The callback holds a
weak exporter reference, so a span ending after tracer destruction cannot
enqueue. If a span ends after `OpenTelemetryTracer::shutdown()` but before
tracer destruction, the weak reference can still lock the stopped exporter;
`enqueue()` has no stopped-state check, so the item can remain queued without a
worker. The configured Jaeger/Zipkin delegate vector is not called by that
OTLP callback.

These are separate paths: the HTTP call uses `utils::Tracer`, and source
inspection found no server construction/wiring of `OpenTelemetryTracer`.
Also, [`DistributedTraceSpan::flushInternal()`](distributed_trace_span.cpp#L276)
is explicitly a no-op. Do not treat the standalone OTLP exporter implementation
as evidence that every server request or distributed span is exported.

Sources: [`utils::Tracer` gates and implementation](../utils/tracing.cpp#L734),
[`OpenTelemetryTracer` setup and callback](opentelemetry_tracer.cpp#L258),
[`OtlpExporter` queue and stop](../api/otlp_exporter.cpp#L269), and its
[background flush loop](../api/otlp_exporter.cpp#L363).

### 3. Query profiling to diagnostics: producer wiring is not established

`observability::QueryProfiler::start_query(query_id, query_text)` stores a
mutable `QueryProfile` in an in-process map; phases/operators and result
metadata are added through separate calls. `ScopedQueryProfile` ends the
profile on destruction. `ProfilingApiHandler` accepts a shared profiler and
reads/exports its profiles, but the inspected `src/` sources contain no
production construction/registration of that handler and no query-execution
caller of this profiler (apart from the RAII helper's internal call). Unit
tests explicitly seed the profiles. Thus the handler is a consumer interface,
not evidence that executed database queries populate its output. Query-profile
records also retain the supplied query text; retention and diagnostic output
must be considered separately from aggregate metrics.

Sources: [`QueryProfiler::start_query`](query_profiler.cpp#L210),
[`ScopedQueryProfile` lifecycle](query_profiler.cpp#L562), and
[`ProfilingApiHandler` injection](../server/profiling_api_handler.cpp#L25).
Profiler updates take the map mutex, while `get_profile()` and
`get_all_profiles()` return shared pointers after releasing it
([lookup methods](query_profiler.cpp#L378)). Those pointers reference mutable
profiles, not immutable point-in-time snapshots; the map lock alone does not
establish safe concurrent reads while a producer updates a retained profile.
The diagnostic boundary therefore needs an explicit snapshot/lifetime contract
before concurrent producer and handler access is treated as safe.

### Collector and publication semantics

- Counter, gauge, and histogram updates take the collector's exclusive
  `shared_mutex`; scrape serialization holds its shared lock for the complete
  snapshot. This provides a mutually consistent map snapshot, but blocks
  updates while all series are serialized and histogram percentiles are
  calculated.
- Labels are validated and PII-redacted before they are incorporated into
  metric keys. The label-count/key/value checks are active; the collector's
  cardinality limit defaults to zero (disabled) unless a caller configures it.
  `ConcernsContext` sets that limit from its configuration. The declared
  `kMaxMetricCardinality` and `kMaxScrapeMetrics` constants are not enforced
  by this collector/export path.
- `addCounter()` accepts a signed delta. `reset()` clears counters and
  cardinality state without emitting the `counter_reset` annotation required
  by the frozen contract. For example, `recordChunkCreation()` writes
  `chunks_created_total` with `setGauge()`, and
  `recordEmbeddingGeneration()` writes `embeddings_generated_total` the same
  way. Names alone are not proof of monotonic counters.
- The collector emits a hard-coded
  `themis_build_info{version="0.1.0"} 1`; this is a placeholder, not a
  worktree-derived build version. The default OTLP endpoint is likewise
  configuration, not evidence of a reachable collector.
- `Histogram::observe()` drops oldest values after the 1,000-sample buffer
  fills. Each scrape copies and sorts the retained values separately for each
  requested quantile. Combined with string-key construction/redaction and the
  exclusive update lock, this identifies a source-based performance risk; no
  new latency or throughput claim is made here.
- `MetricsStreamServer` is a callback fan-out component: `start()` records
  address/port and marks it running, but does not open a socket. No
  `MetricsCollector` producer-to-stream wiring was established by this
  inspection.

Build evidence is limited to source registration: `metrics_collector.cpp` is
listed in [`ModularBuild.cmake`](../../cmake/ModularBuild.cmake#L289).
`profiling_api_handler.cpp` appears both in an
`THEMIS_ENABLE_HTTP_SERVER` generator-expression entry and again as an
unconditional entry in that source list, so the list does not prove a hard
HTTP-server compile gate. Tracing dependency setup is conditional on
`THEMIS_ENABLE_TRACING`; its
[feature default](../../cmake/features/SecurityFeatures.cmake#L5) is `OFF`.
Community and Minimal force it off, while Hyperscaler forces it on
([Community](../../cmake/editions/COMMUNITY.cmake#L25),
[Minimal](../../cmake/editions/MINIMAL.cmake#L16),
[Hyperscaler](../../cmake/editions/HYPERSCALER.cmake#L38)); Enterprise and
Military leave it optional. No build/configuration was run, so the active
edition, feature values, and linked runtime path remain unverified.

## Failure domains and edge cases

- Invalid metric labels are rejected and diagnosed; cardinality overflow can
  drop a series only when the runtime limit is configured. Neither a missing
  sample nor a telemetry update attempt is proof of application success.
- Exporter queue overflow/retry exhaustion, missing exporter ownership at span
  completion, and feature-disabled tracing are distinct from request outcome.
- Query profile absence can mean no producer wired the profiler, retention
  expiry, disabled profiling, or a request that was never captured; it is not
  query success/failure evidence.
- Provenance persistence has its own RocksDB/open/write failure domain,
  separate from in-memory metric or tracing work.

## Explicit non-goals

- Owning the external Prometheus, OTLP, Jaeger, Zipkin, or notification backend.
- Owning query/storage/LLM behavior merely because it is instrumented.
- Guaranteeing every telemetry event is exported or that telemetry is a transactionally complete audit record.

## Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| API exporter | `opentelemetry_tracer.cpp` includes `api/otlp_exporter.h`; see [API architecture](../api/ARCHITECTURE.md). |
| Query profiling | Query module exposes a query-profiler path; see [query architecture](../query/ARCHITECTURE.md). |
| Security/redaction | `metrics_collector.cpp` includes the PII redaction policy; see [security architecture](../security/ARCHITECTURE.md). |
| Retrieval provenance | The provenance record names retrieval steps; this is a telemetry contract, not evidence that every retrieval path writes a record. |

## References

- [Module README](README.md) · [API contract](API.md) · [module roadmap](ROADMAP.md)
- [`observability_api_contract.h`](../../include/observability/observability_api_contract.h) · [`metrics_collector.h`](../../include/observability/metrics_collector.h) · [`opentelemetry_tracer.h`](../../include/observability/opentelemetry_tracer.h)
