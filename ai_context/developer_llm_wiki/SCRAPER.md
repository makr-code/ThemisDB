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

# Scraper evidence context

Primary sources: `include/scraper/`, `src/scraper/`, focused tests in
`tests/scraper/`, and `benchmarks/scraper/`. This page is operational context;
module docs and source retain source-of-truth precedence.

## Runtime contract

- `ScraperPlugin::initialize()` fails closed for missing evaluator/writer
  capabilities, missing/invalid sources, invalid limits, invalid explicit or
  catalog URLs, unknown catalog IDs, and catalog-load failures. `reset()`
  returns to the uninitialized state.
- The synchronous plugin bounds HTML fetch/render work with
  `CrawlOptions::max_pages`, caps response/output bodies with
  `kMaxPageContentBytes`, and uses finite API pagination plus repeated
  cursor/URL detection. It has no general retry queue.
- Evaluator scores must be finite values in `[0, 1]`. Malformed model output and
  invalid injected scores are discarded without a write. LLM unavailability
  or inference exceptions may use the heuristic only as an explicitly marked
  degraded result.
- Write and flush failures are counted and emitted. A false or throwing flush
  is not treated as success.
- POSIX subprocess rendering enforces `js_timeout_ms` on every read cycle and
  terminates the renderer process group; the Windows subprocess path does not
  yet provide the same independently enforced wall-clock kill contract.

## Observability

`ScraperRunStats` exposes fetch, evaluation, write, flush, and degraded
counters. Supply `IScraperDiagnosticSink` through `setDiagnosticSink()` for
structured operator events; the default sink is intentionally silent.
Fallback and failure events must remain redacted/retained under the embedding
service's operational policy.

## Validation gates

- Focused tests must compile the canonical `src/scraper/` implementation.
- Deterministic cases cover invalid configuration, page/output bounds,
  script/style extraction, malformed/non-object API data, repeated pagination,
  invalid scores, degraded evaluation, write failure, and flush failure.
- Performance evidence requires a canonical end-to-end fetch/extract/evaluate/
  write workload with recorded environment, p50/p95/p99, documents/s, peak RSS,
  and error rate. Helper microbenchmark labels are not release evidence.

## Remaining release gaps

Redirect/destination revalidation, `robots`/depth/same-domain controls,
cancellation, durable-writer soak, real network/error-class validation,
cross-platform renderer termination, and measured end-to-end performance are
not established by this change. These remain explicit v2.5.0/v3.0.0 gates in
`src/scraper/ROADMAP.md`.
