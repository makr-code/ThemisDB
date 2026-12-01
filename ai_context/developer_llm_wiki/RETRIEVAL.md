---
Author: "ThemisDB Contributors"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Retrieval module context

## Source-backed boundary

`themis_retrieval` combines the LoRA artifact registry and
`DualReadValidator`; neither is a general ANN, hybrid-search, RAG, or production
index runtime. The public validator accepts an owner-supplied `QueryExecutor`.
No repository composition supplies a production live-index adapter.

Canonical sources are
[`src/retrieval/README.md`](../../src/retrieval/README.md),
[`src/retrieval/API.md`](../../src/retrieval/API.md),
[`src/retrieval/ARCHITECTURE.md`](../../src/retrieval/ARCHITECTURE.md), and
[`include/retrieval/dual_read_validator.h`](../../include/retrieval/dual_read_validator.h).

## Failure and degraded-state contract

The adapter is called once for the current and baseline paths. Context-aware
adapters receive `RequestContext`; cancellation/deadline is checked before and
after calls, and late output is discarded. There are no automatic retries and
no serving fallback. `ValidationState::kDegraded` covers identity mismatch,
missing/judged-empty evidence and unavailable, timeout, cancellation, denied,
malformed-provider-state, or unconfigured outcomes. `kInvalid` covers invalid
requests and malformed result IDs, ranks, scores, or metric values.

Only `kComplete` publishes current metrics, baseline metrics, and signed
baseline-minus-current deltas. Batches pin one synchronized judgment snapshot,
stop at the first non-complete query, enforce count/result retention bounds, and
never publish a partial aggregate. Expected index generation/corpus/model and
judgment version/digest identity are carried through complete evidence.

## Evidence and release gates

Focused tests cover complete, malformed, unavailable, timeout, judged-empty,
invalid metric, bounded `top_k`, and no-retry/batch-stop behavior. They use
deterministic injected adapters and are not live retrieval evidence.

Production performance claims require an owner-approved adapter, representative
corpus/query/judgment identities, Recall@K/nDCG/MRR, p50/p95/p99, throughput,
memory, at least five repeat runs with dispersion, and pre-ratified quality and
latency thresholds. `bench_dual_read_validator` now records synthetic deterministic
validator overhead with five repeats, but it is not a service baseline. Open
owner, production live-adapter, tenant
authorization, workload, and hardware gates remain in the
[module roadmap](../../src/retrieval/ROADMAP.md).
