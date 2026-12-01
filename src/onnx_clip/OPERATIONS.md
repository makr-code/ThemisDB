---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# ONNX CLIP Operations

Exact model backend not verifiable from final document text alone.

## Operational role

The plugin offers deterministic, normalized reference vectors through the
ThemisDB image-analysis interface. It does not decode images, execute an ONNX
model, or establish semantic compatibility between image and text vectors.
Operators must not enable user-facing similarity/search behavior on the
assumption that a model was loaded merely because initialization succeeded.

## Lifecycle and capacity

- Initialize before routing requests; `healthCheck()` reports only ready state
  plus positive embedding dimension.
- The only accepted backend is CPU (`AUTO` resolves to CPU). Other provider
  labels reject initialization/reload.
- The default output dimension is 512 (valid range 1–16384). The default
  sequential chunk size is 16 (valid range 1–4096).
- Image inputs above 64 MiB and text inputs above 1 MiB fail per item. Hosts
  may lower these bounds through `limits.*`; a batch above
  `limits.max_batch_items` returns an empty result and records a batch error.
  The plugin's default total-batch hard bound is 65536 items.
- Calls on a plugin instance are serialized by its implementation mutex.
  Concurrency at the service layer can therefore queue on a single instance.
- Shutdown marks the current instance not ready and releases mmap resources.

## Signals and interpretation

`getStatistics()` is the only module-local operational snapshot. It includes
readiness, backend and model labels, dimension, configured chunk size, totals,
error count, average latency, and three counters named
`clip_embeddings_total`, `clip_text_embeddings_total`, and
`clip_batch_embeddings_total`. These values are protected by the plugin mutex
and returned as JSON. They are not exported automatically to Prometheus.
The snapshot also reports `runtime_mode=reference`, `degraded=true`,
`degradation_reason`, integrity/mmap activation, `last_error`, reload
generation, and drain-timeout counters.
`total_inferences`, `total_successes`, and `total_errors` provide separate
attempt, success, and error counts; invalid whole-batch admission is counted as
one batch error.

The latency fields are integer milliseconds recorded per method call. Very fast
reference calls can report `0 ms`; `avg_latency_ms` divides accumulated call
latency by `total_timed_requests`, so a batch counts once as a request while its
items still count separately in `total_inferences`. This is a request-level
reference mean, not a percentile or provider-only measure.
The batch counter named `clip_batch_embeddings_total` increases by image item
count, while `total_batches` increases once per batch API request.

## Routine checks

1. At startup, verify `initialize()` returns true, `isReady()` is true, and
   `healthCheck()` passes, then apply an explicit policy before consuming any
   output where `degraded=true`.
2. Verify configured dimension and `max_batch_size` match caller/index
   expectations.
3. During operation, sample statistics and compare errors/counts with the
   caller's request telemetry; plugin counters do not identify callers.
4. Before reload, retain the previous configuration and collect a statistics
   snapshot. A false reload result can occur after new-state publication.
   Inspect `last_error` and `last_reload_drain_timeout` before retrying.
5. Before enabling real inference in a future implementation, require a
   model-backed validation set, provider-level health checks, and revised
   memory/latency limits.

## Recovery boundaries

The module cannot restart an external inference service, recover a corrupted
model session, emit its own metrics, or undo vector writes in a database. For
these actions use the host application/database's procedures. If semantic
quality is unexpected, this source implementation has no learned model to
recover; escalate as a capability/rollout mismatch rather than retrying the
same input. There is no automatic retry or fallback loop. Requested mmap or
integrity enforcement fails once with a diagnostic in `last_error`.

See [`RUNBOOK.md`](./RUNBOOK.md) for symptom-specific triage and reload
rollback conditions.
