---
Author: "ThemisDB Team"
Created: "2026-09-21"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Production Requirements — Execution Module

## Purpose and Scope

This document defines the minimum deployment-time and operational requirements for the current execution module implementation.
The two execution sources are compiled into `themis_core`; the
`THEMIS_EXECUTION_MODULE` option controls conditional `HttpServer` lifecycle
initialization.

It applies to:
- `themis::execution::QueryScheduler`
- `themis::resource::WorkStealingThreadPool`
- server-side integrations that instantiate these primitives under `THEMIS_EXECUTION_MODULE`

## Mandatory Production Requirements

- **MUST:** configure finite queue limits (`max_queue_depth`, `shed_threshold`) appropriate for the deployment workload; the scheduler is intentionally bounded.
- **MUST:** configure finite caller timeouts for scheduler admission and thread-pool submission paths; overload signaling is timeout-based.
- **MUST:** treat `enqueue() == 0` and `submit() == false` as fail-closed invalid-input, overload, timeout, or shutdown signals and handle them explicitly upstream; the return value does not identify the cause.
- **MUST:** invoke `shutdown()` during controlled teardown so blocked waiters are released and workers are joined.
- **MUST:** provide a positive `idle_timeout_ms`; pool construction rejects zero or negative values.
- **MUST:** submit non-empty callables, use a defined `SLAPriority`, and provide non-negative scheduler SLA durations.
- **MUST:** call `reportCompletion()` for dequeued queries if SLA-compliance metrics are used for operational decisions.
- **MUST NOT:** assume the pool grows beyond `min_threads` at runtime in the current implementation.
- **MUST NOT:** assume queued scheduler entries are auto-expired or auto-cancelled after their SLA window elapses.
- **MUST NOT:** assume `HttpServer` routes request work through these primitives; its current integration is construction and teardown only.
- **MUST NOT:** treat disabling `THEMIS_EXECUTION_MODULE` as removal of the
  public headers or implementation from `themis_core`; it disables only the
  server-owned initialization path.

## Configuration Constraints

| Surface | Current production meaning |
|---|---|
| `QueryScheduler::Config::max_queue_depth` | hard capacity gate for scheduler admission waits |
| `QueryScheduler::Config::shed_threshold` | low-priority rejection threshold |
| `QueryScheduler::Config::urgent_window_ms` | reserved compatibility field; not active in the current runtime |
| `QueryScheduler::Config::default_sla_ms` | reserved compatibility field; not active in the current runtime |
| `WorkStealingThreadPool::Config::min_threads` | number of workers started at construction and kept until shutdown |
| `WorkStealingThreadPool::Config::max_threads` | allocation/clamping bound; not an active runtime growth target today |
| `WorkStealingThreadPool::Config::max_queue_depth` | hard capacity gate for task submission waits |
| `WorkStealingThreadPool::Config::idle_timeout_ms` | positive worker wait interval before re-checking the queue; not a retirement timer |

## Operational Requirements

- Expose overload outcomes (`enqueue()==0`, `submit()==false`, shed counts) to the surrounding service diagnostics.
- Configure `shed_threshold` no higher than an actionable queue depth. Its
  default (`5000`) is above the default scheduler capacity (`1000`), so the
  current default configuration can fill before LOW-priority shedding occurs.
- Keep queue limits aligned with upstream retry behavior; repeated blind retries can turn bounded rejection into external overload amplification.
- Ensure task bodies are exception-safe even though the pool catches exceptions; repeated task failure still indicates an application-level production defect.
- Re-run focused scheduler/thread-pool validation after any change to server wiring, queue limits, or thread counts.

## Minimal Production Checklist

- [ ] queue capacities explicitly configured for the target deployment
- [ ] caller timeout strategy documented and bounded
- [ ] shutdown path invokes both execution primitive teardowns where integrated
- [ ] SLA metrics consumers call `reportCompletion()` consistently
- [ ] overload and task-failure counters routed into operational diagnostics
