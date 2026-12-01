# Scraper Source Review

<!-- Source review refreshed: 2026-12-01. The module target and deterministic runtime smoke checks were run; full focused CTest remains environment-gated. -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

**Author:** ThemisDB Contributors<br>
**Created:** 2026-10-31<br>
**Last Updated:** 2026-12-01<br>
**Status:** review

**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot; themisdb-doc-orchestrator
**Human_Review:** false
**Human_Author:** unknown
Exact model backend not verifiable from final document text alone.

## Review Scope

Reviewed scraper implementation and public headers, focused test/benchmark
sources, and the module CMake files. The canonical module target and a
deterministic runtime smoke harness were run. No live-source, durable-writer,
or benchmark release run was performed.

## Source and Registration Evidence

- `src/scraper/CMakeLists.txt` declares the C++17 static `scraper_plugin` target and optional YAML, pugixml, curl, JSON-header, and LLM integration.
- `tests/scraper/CMakeLists.txt` globs `test_scraper_*.cpp` and registers a focused target and CTest entry per source.
- `benchmarks/scraper/CMakeLists.txt` registers `bench_scraper_release_gates` and `bench_scraper_pipeline_depth` only when `THEMIS_BUILD_BENCHMARKS` is enabled.
- Focused test and benchmark source presence was inspected; execution status is unknown.

## Open Source-Level Limitations

1. `respect_robots`, `same_domain_only`, and `max_depth` remain unapplied.
   `max_pages` now bounds HTML work/caps API pagination and parsed
   `api_options` configure non-catalog endpoints. `request_delay_ms` is used
   only in the HTML search path.
2. The plugin emits diagnostic events to an injected sink; the run-summary
   collector remains a separate opt-in consumer and the default sink is no-op.
3. `scraper_render_contract.h` remains standalone. On POSIX the subprocess
   adapter independently enforces the request timeout/output ceiling; the
   Windows path remains renderer-dependent.
4. Module benchmark cases cover helper/type paths, not end-to-end fetch, parsing, evaluation, or persistence. Source-declared thresholds are not measurements.
5. `tests/integration/test_scraper_ingestion_soak.cpp` uses in-process stubs and does not exercise `ScraperPlugin` or durable storage.
6. URL allow/deny patterns are simple strings; redirects are followed by libcurl without a second `UrlPolicy` check. External egress controls remain necessary.

## Follow-up

- TODO: add redirect-aware egress and robots/domain/depth policy integration,
  with real-network coverage.
- TODO: add end-to-end benchmark and soak workloads before asserting scraper throughput or reliability baselines.
- TODO: maintain the deployment-side controls described in [PRODUCTION_REQUIREMENTS.md](./PRODUCTION_REQUIREMENTS.md) and [TRUST.md](./TRUST.md).
