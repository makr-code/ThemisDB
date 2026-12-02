---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Toolbox module context

## Canonical sources

- Runtime and public contracts: `include/toolbox/`, `src/toolbox/`
- Test registrations and cases: `tests/toolbox/`, `tests/content/test_content_toolbox_bridge.cpp`
- Benchmarks and evidence limits: `benchmarks/toolbox/`
- Module roadmap: `src/toolbox/ROADMAP.md`
- API summary: `src/toolbox/API.md`

## Runtime and compatibility boundaries

- `IngestionToolbox::extractEntities()` and `extractEntitySet()` retain their
  v2-compatible empty-result failure facade. `extractEntitySetResult()`
  preserves the workflow error for callers that require an explicit failure.
- Replacing a workflow engine or text backend propagates the effective backend
  to registered backend-aware `builtin.ner_de` and `builtin.llm_extract`
  steps. Configuration should complete before concurrent request execution.
- `ToolboxBuilder` is single-use. Invalid requested profiles, empty format
  extractor MIME capabilities, and duplicate format-step names fail the build;
  no silently degraded configured object is returned.
- `ContentToolboxBridge` preserves `ok` and `sinks_written` as compatibility
  summaries. Consumers must inspect `degraded`, `extraction`, `graph_write`,
  `vector_write`, and `error` before deciding an operation is complete.
- Graph nodes and relations are independent of vector persistence. A partial
  write can remain effective. The bridge has no retry loop, cross-store
  rollback, exactly-once guarantee, or verified idempotency across retries.

## Validation and evidence limits

- Focused tests cover invalid profile/registration, workflow-error
  preservation, backend propagation, null fingerprint buffers, empty bridge
  input, and explicit complete/degraded result states.
- Historical benchmark targets include simulations and a bridge proxy. They do
  not establish request-level p95/p99, durable sink performance, or release
  readiness.
- Remaining release gaps include source/chunk identity propagation, real
  ContentManager/workflow/sink fault integration, bounded streaming and
  ownership contracts, and current host/build/revision performance artifacts.

## Operations

The host owns authorization, queue limits, retry policy, durability,
idempotency, cancellation, metrics publication, and alerting. Toolbox metrics
are text payloads, not an exporter lifecycle or HTTP endpoint.
