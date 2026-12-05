---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-05"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

> **Architektur-Hinweis:** Klassen/Typen/Namespaces mit aktuellem Sourcecode abgleichen. Symbole, die nicht im Source gefunden werden, mit `<!-- TODO: verify symbol -->` markieren.

# Core Module — Architecture Guide

**Version:** 1.1
**Last Updated:** 2026-11-30
**Module Path:** `src/core/`

---

## 1. Overview

The Core module provides ThemisDB's cross-cutting concerns infrastructure through a
Dependency Injection (DI) framework. It defines abstract interfaces for logging, distributed
tracing, metrics collection, and caching, and supplies production-ready adapters (spdlog,
OpenTelemetry) as well as no-op implementations for testing.

Some hosts and modules use `ConcernsContext` for logging, tracing or metrics;
other source paths use spdlog or OpenTelemetry directly. The context permits
injected adapters where it is actually wired; it is not a universal dependency.

## Provider / consumer boundary

**Current:** [`ConcernsContext`](../../include/core/concerns/concerns_context.h)
provides selected concern interfaces and consumes configured adapters.
[`main_server.cpp`](../main_server.cpp) creates and injects it into the HTTP
host when construction succeeds; that source also permits startup to continue
if construction fails. Context and adapter lifetime, replacement and failure
semantics are host-specific. The separate `AdapterRegistry::loadFromPlugin`
defaults to `kTrustAll`; its optional `.sig` hash check does not authenticate
the publisher. See [TRUST.md](TRUST.md). [`tests/core`](../../tests/core/)
provides test sources, not evidence of a current pass.

The factory validates explicit adapter/config combinations and production mode
rejects disabled tracing or metrics where they are required. The HTTP host
currently wraps `ConcernsContext::create()` in a warning-and-continue block,
so construction failure can leave HTTP operational without the requested
concern context. This is an integration classification problem, not proof that
the concern implementation itself failed in a runtime test. Production profiles
must separate required versus explicitly optional concerns and expose one
startup/readiness outcome. The host composition gate is tracked by
[SVR-HOST-READY-01](../server/ROADMAP.md#host-readiness-and-transport-startup);
Core behavior and adapter evidence are tracked in [ROADMAP.md](ROADMAP.md).

**Target:** Compose only the cross-cutting dependencies needed by each
provider/consumer; do not make this context a universal service locator or
an implicit authorization boundary. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

---

## 2. Design Principles

- **Interface → Adapter Pattern** – each concern (`ILogger`, `ITracer`, `IMetrics`,
  `ICache`) has a pure-virtual interface and one or more concrete adapters.
- **No-Op Defaults (non-production)** – no-op adapters are valid in test/dev mode;
  production mode rejects `createNoOp()` and no-op tracing/metrics.
- **Thread-Safe Runtime Replacement** – `ConcernsContext` supports runtime replacement
  for logger/tracer/metrics/cache/secrets/feature flags/audit sink with guarded swap semantics.
- **Environment Detection** – production-mode checks use environment variables to
  enforce production constraints; adapter selection is controlled by `Config`.
- **Scoped Composition** – the context coordinates its configured adapters
  for callers that use it; direct logging/tracing paths also exist.

---

## 3. Component Architecture

### 3.1 Key Components

| File | Role |
|---|---|
| `concerns/concerns_context.cpp` | Central DI hub: holds logger, tracer, metrics, cache, secrets, feature flags, and audit references |
| `concerns/spdlog_logger_adapter.h` | Production logger adapter |
| `concerns/context_propagation.cpp` | Distributed trace context propagation (W3C TraceContext) |
| `security_initialization.cpp` | OpenSSL and security library initialization at startup |

### 3.2 Component Diagram

```
┌─────────────────────────────────────────────────────────────────┐
│                    Wired module consumers                       │
│   context->logger()->info(...)                                  │
│   context->tracer()->startSpan(...)                             │
│   context->metrics()->incrementCounter(...)                     │
│   context->cache()->set(...)                                    │
└──────────────────────────┬──────────────────────────────────────┘
                           │
┌──────────────────────────▼──────────────────────────────────────┐
│                    ConcernsContext (service container)            │
│                                                                  │
│  logger()  → ILogger*  → SpdlogLoggerAdapter | NoopLogger       │
│  tracer()  → ITracer*  → OpenTelemetry/Jaeger/Zipkin | NoopTracer │
│  metrics() → IMetrics* → PrometheusMetricsAdapter    | NoopMetrics│
│  cache()   → ICache*   → RedisCache | InMemoryCacheImpl | NoOpCache│
│  secrets() → ISecrets* → InMemory/Env/NoOp                      │
│  featureFlags() → IFeatureFlags* → InMemory/NoOp                │
│  auditLog() → IAuditLog* → NoOp/adapter                         │
│                                                                  │
│  create(config)  : factory for production                        │
│  createNoOp()    : factory with all Noop adapters               │
│  createCustom(logger, tracer, ...) : full custom injection      │
│  replace*()      : runtime adapter replacement                   │
└──────────────────────────────────────────────────────────────────┘
```

---

## 4. Data Flow

### 4.1 Module Logging Example

The following is illustrative, not evidence that `QueryEngine` uses this path.

```
QueryEngine::execute(query)
    │
    ▼
context->logger()->info("Executing query: {}", query.id)
    │
    ▼
SpdlogLoggerAdapter → spdlog::info(...)  [production]
       or
NoopLogger → (nothing)                   [test mode]
```

### 4.2 Distributed Tracing Example

The following is illustrative; actual handler/exporter wiring is host-specific.

```
ApiHandler::handle(request)
    │
    ▼
context->tracer()->startSpan("api_request")  → Span
    │
    ▼
  (calls query engine...)
    │
    ▼
span.end()  → configured tracer adapter → configured exporter/backend
```

### 4.3 Context Propagation

```
Inbound gRPC/HTTP request with W3C traceparent header
    │
    ▼
context_propagation.cpp: extract trace ID, span ID, flags
    │
    ▼
ConcernsContext: set active trace context for this request thread
    │
    ▼
All logger/tracer calls on this thread include the trace ID automatically
```

---

## 5. Integration Points

| Direction | Module | Interface |
|---|---|---|
| **Provides to** | All modules | `ConcernsContext` for logging, tracing, metrics, cache |
| **Uses** | spdlog library | Logging adapter |
| **Uses** | OpenTelemetry | Tracing adapter |
| **Uses** | Prometheus client | Metrics adapter |
| **Initializes** | OpenSSL | `security_initialization.cpp` at server startup |

---

## 6. Threading & Concurrency Model

- `ConcernsContext` owns its adapters and supports runtime replacement. `resolve<T>()`
  takes a shared lock and returns an owning handle; replacement takes an exclusive lock
  for the pointer swap. Accessor references are not lifetime handles across replacement.
- Adapters are responsible for their own thread safety (spdlog and OTel are thread-safe).
- `context_propagation.cpp` uses thread-local storage for the active trace context.
- `security_initialization.cpp` must be called once on the main thread before any TLS/crypto
  operations.

---

## 7. Performance Architecture

| Technique | Detail |
|---|---|
| No-op defaults | No-op adapters are available for development/tests; no measured zero-overhead claim is made here |
| Thread-local context | Trace context propagation uses TLS — no shared state |
| Adapter selection | Factory construction selects adapters from `ConcernsContext::Config` |

---

## 8. Security Considerations

- `security_initialization.cpp` enforces fail-closed bootstrap behavior in production mode
  (invalid provider/JWT configuration raises `std::runtime_error`).
- `ConcernsContext::create(config)` rejects invalid adapter/config combinations and
  enforces production constraints for tracing/metrics (no noop adapters in production).
- Runtime adapter replacement APIs reject `nullptr` and fail fast via
  `std::invalid_argument`.

---

## 9. Configuration

| Parameter | Default | Description |
|---|---|---|
| `core.log_level` | "info" | spdlog log level (trace/debug/info/warn/error/critical) |
| `core.tracing.enabled` | false | Enable OpenTelemetry tracing |
| `core.tracing.exporter` | "otlp" | OTel exporter (otlp/jaeger/zipkin) |
| `core.tracing.endpoint` | "" | OTel collector endpoint |
| `core.metrics.enabled` | true | Enable Prometheus metrics |

---

## 10. Error Handling

| Error Type | Strategy |
|---|---|
| Invalid runtime configuration | Fail closed during `create(config)` with `std::runtime_error` |
| Production policy violation (noop tracing/metrics) | Fail closed with `std::runtime_error` |
| Runtime `replace*` with null adapter | Reject immediately with `std::invalid_argument` |

---

## 11. Known Limitations & Future Work

- Redis cache adapter (`RedisCache`) is implemented in `include/core/concerns/redis_cache.h` / `src/core/concerns/redis_cache.cpp` with consistent hashing, TTL, and pub/sub invalidation.
- OTel baggage propagation is partial; full W3C Baggage support is planned.
- Log sampling (high-frequency event suppression) is not yet implemented.
- Plugin-based adapter loading without recompilation is implemented (`AdapterRegistry::loadFromPlugin`, `plugin_api.h`) with optional SHA-256 file-integrity checking via `AdapterTrustPolicy::kRequireSignature`; this does not authenticate a publisher. Remaining work includes stronger trust-policy controls and key-management lifecycle hardening; see [`TRUST.md`](TRUST.md).

---

## 12. References

- `src/core/README.md` — module overview
- `docs/architecture/CONCERNS_ARCHITECTURE_DIAGRAM.md` — visual architecture diagram
- `docs/architecture/CONCERNS_IMPLEMENTATION_SUMMARY.md` — implementation history
- `docs/architecture/MIGRATION_GUIDE_CONCERNS.md` — migration guide
- `ARCHITECTURE.md` (root) — full system architecture

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| utils | `include/utils/` | spdlog adapter wires to utils logging infra; thread-pool and tracing helpers consumed for no-op and production adapters |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| server | `include/core/concerns/concerns_context.h` | Server obtains logger, tracer, metrics, and cache from `ConcernsContext` at startup |
| llm | `include/core/` | LLM module uses `ConcernsContext` for cross-cutting concern injection |
| ALL modules | `include/core/concerns/` | Every production module logs, traces, and records metrics through core DI interfaces |

## Integration Points

### Critical Integration: ConcernsContext DI Hub (expanded)
**Files:** `src/core/concerns/concerns_context.cpp`
**Contract:** `ConcernsContext::create(config)` is the canonical factory for all cross-cutting adapters; no module may call spdlog or OTel APIs directly in domain code. Runtime replacement via `replace*()` APIs is serialised under internal mutex; `nullptr` replacements are rejected.
**Thread Safety:** `ConcernsContext` supports concurrent reads of registered adapters; `replace*()` calls acquire an exclusive write lock. Callbacks on replaced adapters must tolerate concurrent in-flight reads during the handoff window.

### Critical Integration: Security Initialisation
**Files:** `src/core/security_initialization.cpp` ↔ server startup
**Contract:** Must be called once before any TLS/JWT operation; fails closed (`std::runtime_error`) on invalid provider configuration.
**Thread Safety:** Single-call initialisation; must complete before any concurrent thread accesses TLS state.
