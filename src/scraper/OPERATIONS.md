---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-10-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; themisdb-doc-orchestrator"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Scraper Operations

**Purpose and audience:** Deployment and routine-operation notes for the team embedding the scraper library in a service or job runner.

## Runtime and dependencies

`src/scraper/CMakeLists.txt` builds a C++17 static library named `scraper_plugin`. Optional dependencies change behavior, not just performance:

| Dependency/flag | Operational consequence when absent |
|---|---|
| yaml-cpp / `THEMIS_ENABLE_YAML` | YAML configuration loaders throw instead of parsing. |
| libcurl / `THEMIS_ENABLE_CURL` | Built-in HTTP/API fetch cannot provide content; attempts are reported as degraded/failed rather than success. |
| pugixml / `THEMIS_ENABLE_PUGIXML` | Limited fallback parsing is used for direct HTML and search helpers; validate extraction fixtures for the deployment build. |
| `THEMIS_ENABLE_LLM` plus an available LLM plugin | Otherwise the evaluator uses its keyword/length heuristic and marks the result as degraded. |
| Configured renderer executable | JS mode can produce no HTML if the renderer is unavailable or fails. |

The default metadata writer is in-memory; persistent service deployments must inject a writer backed by the intended storage layers. See [IMPLEMENTATION.md](./IMPLEMENTATION.md).

The `scraper_render_contract.h` timeout classifier remains a standalone helper.
On POSIX, the plugin's subprocess renderer independently enforces
`js_timeout_ms` and the page-output ceiling. `ScraperPlugin` emits structured
diagnostics through an injected `IScraperDiagnosticSink`; the default is a
no-op.

## Safe operating envelope

- Start with a small, approved seed list and narrowly scoped allowlist; increase source coverage only after checking output, discard decisions, write results, and source policy.
- Configure HTML search delay and HTML/API pagination limits for the source
  contract. `crawl_options.max_pages` bounds HTML requests and caps the API
  pagination budget. `request_delay_ms` is still not applied to API
  pagination. Respect upstream terms, rate limits, and access controls; apply
  API throttling in the integration if required.
- Keep credentials in the environment variable referenced by a catalog source's `api_key_env`; the adapter reads it into an Authorization bearer header. Do not store credentials in source control or result metadata.
- Enable JS rendering only when an approved renderer executable is deployed and its subprocess behavior is understood.
- Retain the run statistics and the config/build revision with each job. The module does not export a built-in Prometheus endpoint or durable run history.

## Observability and recovery boundaries

The synchronous `scrape()` result is the module's built-in aggregate view. It
includes fetch, evaluation, write, flush, fallback/degraded, and activity
counters. Supply an `IScraperDiagnosticSink` with `setDiagnosticSink()` to
export the structured events to logging or metrics. Events are redaction and
retention concerns for the integration.

There is no module-level source pause, cancellation, retry queue, or
record-retraction API. Fetch pagination and JS rendering remain bounded
without retries. Stop new runs in the caller, update the next-run
configuration, and recover failed writes through the storage owner. The final
`flush()` outcome is exposed as `flush_errors`; verify persisted records
independently because the default writer is in-memory.

## Configuration limitations to verify

The parser accepts `respect_robots`, `same_domain_only`, and `max_depth`, but
the main `ScraperPlugin` path does not yet apply those as independent crawler
controls. `search_options.results_per_page`, `llm_options.model_path`, and
`llm_options.temperature` also remain unused; the evaluator selects the
default LLM plugin with a fixed temperature. Parsed API endpoint options are
now consumed for non-catalog endpoints. `scraper_robots.*` and
`scraper_sitemap.*` remain independent helpers, not automatic crawl policies.
Catalog seed URLs are checked by `UrlPolicy`; redirect destinations still are
not. Continue to enforce egress, source identity, API pacing, and credential
policy in the caller/network boundary.

For incident symptoms and safe recovery steps see [RUNBOOK.md](./RUNBOOK.md). For trust boundaries and security risks see [TRUST.md](./TRUST.md).

**AI-assisted documentation:** Exact model backend not verifiable from final document text alone.
