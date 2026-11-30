# Architecture - Scraper Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

**Author:** ThemisDB Contributors<br>
**Created:** 2026-10-31<br>
**Last Updated:** 2026-11-30<br>
**Status:** review

**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot; themisdb-doc-orchestrator
**Human_Review:** false
**Human_Author:** unknown
Exact model backend not verifiable from final document text alone.

## Overview

The scraper module composes seed-source selection, fetch/render, optional HTML search or API retrieval, evaluation, and metadata/provenance writing into a synchronous ingestion subsystem. Limits vary by path; several parsed crawl controls are not enforced by the main loop.

## Provider / consumer boundary

**Provides.** [`IScraperPlugin`](../../include/scraper/scraper_plugin.h)
provides synchronous `initialize`, `scrape`, borrowed `getResults` and `reset`.
The [server handler](../server/scraper_plugin_api_handler.cpp) is a separate
renderer/writer consumer: it directly renders and writes, not a call to
`ScraperPlugin::scrape`. Although its compilation and dispatch are gated by
`THEMIS_PLUGIN_SCRAPER`, [`HttpServer`](../server/http_server.cpp) explicitly
skips handler initialization until a durable writer is wired; no available
production route or loaded plugin follows from the dispatch code.

**Consumes.** The plugin stores injected evaluator, writer, search, renderer
and API client as `shared_ptr`s; defaults include an in-memory writer and no
JS renderer. Custom HTTP functions are injectable test seams.
[`CMakeLists.txt`](CMakeLists.txt) builds a static library: curl, pugixml,
YAML and LLM support are optional, and robots/sitemap sources are omitted.
Focused helper tests and stub soak/stress cases are not live-host evidence.

**Contract.** `scrape()` holds a mutex for its synchronous run, but setters,
`isInitialized()` and the borrowed results reference are not uniformly
synchronized; callers must serialize lifecycle, dependency replacement and
result access. The implementation's `reset()` clears results/stats but does
not clear `initialized_`, contrary to the header. There is no wired in-flight
cancellation; fetch errors can appear as empty data and writer failures are
counted while the final flush result is ignored. Default in-memory writes are
not durable. URL prefix checks, redirects and unenforced crawl controls are not
a complete network or tenant authorization boundary; the hosting service
must govern identity, egress, secrets and access to results. Declared limits
and helper tests are not measured performance or isolation guarantees.

**Target (proposed).** Retain direct composition and separate artifact
admission, execution isolation and request authorization; no universal wrapper
is required. The [roadmap](ROADMAP.md) tracks lifecycle correctness and the
existing bounded-crawl, flush, cancellation, durable-writer and runtime
evidence work.

## Main Execution Planes

1. Seed and fetch plane
- seed collection from config/catalog
- static/JS/API fetch and pagination behavior

2. Parse and evaluation plane
- form/result extraction behavior
- quality/relevance scoring and fallback behavior

3. Persistence and provenance plane
- record building for downstream stores
- provenance-safe write behavior and stats visibility

## Core Contracts

| Contract | Behavior |
|---|---|
| seed/fetch contract | explicit seed/catalog selection and mode-dependent fetch behavior |
| extraction contract | explicit form/result extraction semantics |
| evaluation contract | explicit relevance/quality outcomes with fallback behavior |
| write contract | metadata/provenance construction and write signaling |

## Failure Semantics

- fetch failures can result in empty content and are not uniformly surfaced in logs or run statistics.
- search/parser empty outcomes are not necessarily distinguishable from unsupported or unmatched page structure.
- evaluation outcomes are returned; accepted documents are passed to the writer.
- individual writer failures increment `write_errors`; `flush()` failure is not represented in returned stats.

## Sourcecode Verification (Module: scraper/architecture)

- Verified files:
  - src/scraper/scraper_plugin.cpp
  - src/scraper/scraper_api_client.cpp
  - src/scraper/scraper_search_engine.cpp
  - src/scraper/scraper_llm_evaluator.cpp
  - src/scraper/scraper_metadata_writer.cpp
  - src/scraper/gov_source_catalog.cpp
- Verified architecture claims:
  - seed/fetch + parse/evaluation + persistence/provenance plane split
  - path-specific fetch/parse/evaluate/write outcomes; failures are not uniformly surfaced as diagnostics
  - module-local ownership of scraper ingestion behavior

## Diagnostics Primitives (not wired into the plugin)

The public headers provide diagnostic event/sink types, fault-classification helpers, and a run-summary collector. These are standalone integration primitives: `ScraperPlugin` has no diagnostic-sink dependency and does not emit these events. Do not interpret the declarations or associated tests as end-to-end plugin instrumentation.

`scraper_robots.h` and `scraper_sitemap.h` also declare standalone helpers. Their implementations are omitted from the `scraper_plugin` target's CMake source list and the focused scraper test registration; the normal archive does not provide their symbols. See [IMPLEMENTATION.md](./IMPLEMENTATION.md) for the build/test TODO.

### Components

| Component | File | Responsibility |
|---|---|---|
| ScraperDiagnosticEvent | include/scraper/scraper_diagnostics.h | Structured per-fault event with mandatory message, source URL, timestamp |
| IScraperDiagnosticSink | include/scraper/scraper_diagnostics.h | Thread-safe emit interface for operator sinks |
| ListeningScraperDiagnosticSink | include/scraper/scraper_diagnostics.h | Recording sink with listener callbacks for tests and metrics |
| faultClassOf() / defaultSeverityOf() | include/scraper/scraper_diagnostics.h | Error-to-fault-class routing helpers |
| BurstCrawlController | include/scraper/scraper_burst_controller.h | Optional token-bucket gate applied once per seed |
| ScraperRunSummary / ScraperRunSummaryCollector | include/scraper/scraper_run_summary.h | Aggregate counters for events explicitly sent to a listening sink; callers must provide event and run-stat inputs |

### Fault Classes

When an integration calls `faultClassOf()`, its `ScraperError` is mapped to a `ScraperFaultClass`:
- `kFetchPath` — HTTP fetch / DNS / TLS failures
- `kRenderPath` — JS renderer timeout / crash
- `kParsePath` — HTML/DOM parse errors
- `kEvaluatorPath` — LLM evaluator failures
- `kWritePath` — Metadata / relational / graph / vector write failures
- `kCrawlControl` — Pagination limits, burst throttle, source catalog issues
- `kInternal` — Unclassified errors
---

### Server integration surface (compiled conditionally, not initialized)

The scraper module's own `CMakeLists.txt` builds `scraper_plugin`; the central
build gates the server handler with `THEMIS_PLUGIN_SCRAPER`. The server has a
guarded dispatch branch but explicitly does not initialize the handler without
a durable writer. The handler itself uses a renderer and writer, not the plugin
scrape loop; its presence does not establish plugin loading or route availability.

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `src/server/scraper_plugin_api_handler.cpp`, `src/server/http_server.cpp` | Conditional handler and dispatch exist; initialization is explicitly skipped. |
| `plugin_host` | TODO | No scraper-module CMake registration or verified plugin-host load path is established by the sources referenced above. |
| _(tests)_ | Public `include/scraper/` headers | `tests/scraper/` contains focused test consumers; the separately declared server handler has no verified runtime wiring in this review. |
