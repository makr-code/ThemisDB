---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# ThemisDB Analytics Module

## Zweck

The analytics module provides analytical runtime capabilities for OLAP execution, streaming analytics, CEP, forecasting, anomaly detection, process mining, ML serving, and analytics export paths.

## Verweise

- [Module guide](./MODULE_GUIDE.md): onboarding, component selection, and focused validation.
- [API map](./API.md): public interfaces and integration rules.
- [Architecture](./ARCHITECTURE.md): runtime areas, data flow, and module boundaries.
- [Implementation guide](./IMPLEMENTATION.md): invariants and test mapping.
- [Operations](./OPERATIONS.md) and [incident runbook](./RUNBOOK.md): deployment and failure handling.

## Quickstart (Build/Run)

Analytics is built as part of ThemisDB; this module does not document a
standalone installation procedure. Use the repository CMake configuration for
the desired platform and optional dependencies. Repository setup and build
entry points are documented in the [root README](../../README.md).

## Usage

Select the component that matches the workload; analytics is not a single
pipeline. For entry-point and request details, see the API/CLI section below.

## API/CLI Einstieg

Start with the [module guide](./MODULE_GUIDE.md), then use the
[API map](./API.md) and the owning public header for exact request types and
behavior.

## Komponenten

| Interface / File | Role |
|---|---|
| olap.cpp | OLAP query execution and aggregation paths |
| cep_engine.cpp | event pattern processing and rule execution |
| streaming_window.cpp | tumbling, sliding, session, and hopping windows |
| streaming_join.cpp | stream join execution paths |
| forecasting.cpp | time-series fit/predict/evaluate flows |
| anomaly_detection.cpp | statistical and model-based anomaly scoring |
| model_serving.cpp | in-process model registry and inference |
| ml_serving.cpp | external model serving integration |
| analytics_export.cpp | analytics export orchestration |
| arrow_export.cpp | columnar export conversion paths |
| distributed_analytics.cpp | shard fan-out and aggregation coordination |

## Integrationsueberblick

```mermaid
flowchart LR
    Caller["Selected API, query, or host caller"] --> Component["Component-specific analytics API"]
    Component --> Result["Component-specific result and failure status"]
    Component -. "when configured" .-> Backend["Optional backend or injected executor"]
```

**Kurzinterpretation:** Analytics components are independently selected and
composed. The diagram does not imply that every component is linked into a
production request path; consult the source-backed provider/consumer
boundaries in [ARCHITECTURE.md](./ARCHITECTURE.md).

## Scope

In scope:
- OLAP and analytics runtime execution surfaces
- streaming and CEP processing paths
- forecasting, anomaly detection, and model serving integration
- analytics export and distributed analytics coordination

Out of scope:
- raw query language parsing
- model lifecycle ownership outside analytics integration boundaries
- storage engine internals beyond consumed interfaces

## Known Limitations

- runtime behavior depends on feature flags and available optional dependencies.
- analytics execution paths include both local and distributed orchestration surfaces.
- export and serving integrations can return structured not-supported or dependency errors when optional backends are unavailable.
- export, serving, and distributed result types expose `operation_id`, `correlation_id`, `failure_class`, and operator-facing hints for incident triage.
- No production caller of the public `IStreamingJoin`, `HashJoin`, or
  `IntervalJoin` classes was found under `src/` or `include/`; focused tests
  exercise the components directly. Their build/output bounds and event-time
  semantics remain open. See the [API contract](API.md), [architecture](ARCHITECTURE.md),
  and [roadmap](ROADMAP.md); external consumer status and deployed behavior
  were not verified.

## Security Hardening (2026-08-19)

- Model artifact loading now supports SHA-256 integrity verification via `ModelServingEngine::loadModel(..., expected_sha256_hex)` and fail-closed enforcement through `ModelServingConfig::require_model_integrity`.
- TensorFlow Serving transport is secure-by-default (`https://` + `verify_ssl=true`); plaintext HTTP now requires explicit `allow_insecure_transport=true`.
- LLM process response validation now enforces bounded schema constraints for fraud, 5R, and prediction payloads (type checks, range checks, and bounded list/string sizes).

**Historical production-readiness snapshot (Batch 3, 2026-08-14; not current release evidence):**
- **Ready for production:** OLAP execution, tumbling/sliding/hopping/session windows, CEP rule matching, basic forecasting, anomaly detection
- **Production-ready with limits:** Streaming join (backpressure), model serving (circuit breaker), distributed analytics (fault tolerance)
- **Not yet production-ready:** Cross-cluster federated analytics (Wave B target Q4 2026), high-volume export with SLA guarantees (Wave B target Q4 2026)

---

## Sourcecode Verification (Module: analytics/readme; 2026-08-19 snapshot)

- Verified files:
  - src/analytics/olap.cpp
  - src/analytics/cep_engine.cpp
  - src/analytics/streaming_window.cpp
  - src/analytics/streaming_join.cpp
  - src/analytics/forecasting.cpp
  - src/analytics/anomaly_detection.cpp
  - src/analytics/model_serving.cpp
  - src/analytics/ml_serving.cpp
  - src/analytics/analytics_export.cpp
  - src/analytics/arrow_export.cpp
  - src/analytics/distributed_analytics.cpp
- Verified behavior surfaces:
  - analytical execution and streaming paths
  - forecasting/anomaly/model-serving integration paths
  - export and distributed orchestration surfaces
- Note:
  - forward planning is tracked in ROADMAP.md and FUTURE_ENHANCEMENTS.md
  - historical completion remains in CHANGELOG.md