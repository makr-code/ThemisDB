---
Author: "ThemisDB Contributors"
Created: "2026-02-10"
Last Updated: "2026-12-03"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# ThemisDB Observability Module

<!-- Status: implementation-rich; production integration and evidence incomplete | source review: 2026-12-03 -->
<!-- Links: ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Zweck

The observability module provides monitoring, metrics, tracing, profiling, alerting, and operational diagnostics infrastructure for ThemisDB.

## Quickstart (Build/Run)

### Installation

Observability is built and packaged with ThemisDB; this module has no
independent installer or server executable. Component availability depends on
the configured edition and feature profile.

### Usage

Run the configured ThemisDB server and scrape `/metrics` for its production
metrics endpoint. Configure tracing components separately where the build
profile supports them.

Configure a supported repository build, then use its normal build and CTest
commands:

```powershell
cmake --build <configured-build-directory>
ctest --test-dir <configured-build-directory> --output-on-failure
```

The configured profile determines which optional tracing components and tests
are built. `CTEST.md` now marks the former focused-alerting entry as
unregistered; its test source is in the monolithic test source list, which does
not by itself prove execution in a configured build. Confirm source linkage and
runtime composition in the [alerting integration task](ROADMAP.md#in-progress).

## API/CLI Einstieg

| Interface / File | Role |
|---|---|
| metrics_collector.cpp | metrics capture and export surfaces |
| alertmanager.cpp | alertmanager integration and routing |
| alerting_engine.cpp | rule-based alert evaluation and notifications |
| tracer.cpp | trace/span lifecycle and propagation support |
| opentelemetry_tracer.cpp | OpenTelemetry integration surfaces |
| continuous_profiler.cpp | continuous profiling behavior |
| query_profiler.cpp | query profiling instrumentation |
| storage_profiler.cpp | storage profiling instrumentation |
| performance_analyzer.cpp | performance diagnostics and recommendations |
| metrics_stream_server.cpp | live metric streaming behavior |
| metric_aggregator.cpp | metric aggregation/rollup semantics |
| advanced_metrics.cpp | advanced metric primitive support |
| metric_anomaly_detector.cpp | anomaly detection integration |
| ml_anomaly_detector.cpp | model-driven anomaly detection support |
| distributed_flame_graph.cpp | distributed flame graph processing |
| root_cause_analyzer.cpp | root-cause analysis logic |
| log_aggregator.cpp | structured log aggregation |
| log_search_engine.cpp | structured log search/filter behavior |
| tenant_metrics_namespace.cpp | tenant-scoped metrics namespacing |
| ebpf_tracer.cpp | eBPF-based observability probes |
| slo_reporter.cpp | SLO/SLA burn-rate reporting |

## Scope

In scope:
- metrics/tracing/profiling/alerting runtime behavior
- observability diagnostics and analysis surfaces
- metrics export and stream/aggregation behavior

Out of scope:
- external dashboard/alert backend ownership outside integration boundaries
- non-observability business-domain logic
- long-term storage ownership of external observability backends

## Integrationsueberblick

The production host constructs `DefaultAlertmanager` for monitoring,
cache-SLO, and scheduler consumers. The rule-based `AlertingEngine` and its
generic notification channels have no production constructor or periodic
evaluation path established by the current source review.

```mermaid
flowchart LR
  Host["HttpServer"] --> DA["DefaultAlertmanager"]
  DA --> Monitoring["MonitoringApiHandler"]
  DA --> CacheSLO["Cache SLO monitor"]
  DA --> Scheduler["TaskScheduler"]
  Engine["AlertingEngine / rule evaluation"] --> Channels["Generic notification channels"]
  Tests["Focused component tests"] --> Engine
  Host -.->|no production construction/evaluation found| Engine
```

Kurzinterpretation: The production alert path uses `DefaultAlertmanager`
directly; the rule engine and generic channels remain component-level paths.

## Known Limitations

- behavior depends on enabled observability components and runtime configuration.
- `AlertingEngine` is not constructed or periodically evaluated by the
  production host. Production consumers use `DefaultAlertmanager` directly.
- A disabled `DefaultAlertmanager` logs an alert and returns success; this is
  not evidence of delivery to an external backend.
- `AlertingEngine` records local active state before channel delivery and may
  return partial failure. Rule-manager state can then retry while engine state
  already shows the alert as active.
- Resolution can clear engine-local state despite delivery failure; the rule
  manager can remain active and retry. The cache-SLO monitor advances or clears
  local state despite delivery failure and does not retry.
- Rule evaluation silently skips absent metrics, including for active rules.
- Generic webhook/Slack channels are not wired into the production host.
- profiling/tracing/metrics behavior remains bounded by module-local controls.
- metrics collector input now fail-closes malformed label sets and emits explicit rejection
  diagnostics instead of creating unbounded or invalid series.
- tracing propagation is verified against real `OpenTelemetryTracer` behavior for
  upstream `traceparent`, outbound baggage injection, and exception-to-span
  failure diagnostics.
- exporter incidents are surfaced through failure/recovery counters plus
  `exporter_health_status{exporter=...}` for operator-facing status checks.

## Verweise

- Verified files:
  - src/observability/metrics_collector.cpp
  - src/observability/alertmanager.cpp
  - src/observability/alerting_engine.cpp
  - src/observability/tracer.cpp
  - src/observability/opentelemetry_tracer.cpp
  - src/observability/continuous_profiler.cpp
  - src/observability/query_profiler.cpp
  - src/observability/storage_profiler.cpp
  - src/observability/performance_analyzer.cpp
  - src/observability/metrics_stream_server.cpp
  - src/observability/metric_aggregator.cpp
  - src/observability/advanced_metrics.cpp
  - src/observability/metric_anomaly_detector.cpp
  - src/observability/ml_anomaly_detector.cpp
  - src/observability/distributed_flame_graph.cpp
  - src/observability/root_cause_analyzer.cpp
  - src/observability/log_aggregator.cpp
  - src/observability/log_search_engine.cpp
  - src/observability/tenant_metrics_namespace.cpp
  - src/observability/ebpf_tracer.cpp
  - src/observability/slo_reporter.cpp
- Verified behavior surfaces:
  - component-level metrics, tracing, profiling, alerting, and diagnostics;
    production alert-rule wiring is not established
- Note:
  - forward planning is tracked in ROADMAP.md and FUTURE_ENHANCEMENTS.md
  - historical entries remain in CHANGELOG.md