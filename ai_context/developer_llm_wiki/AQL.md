---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/aql/llm_aql_handler.h; include/aql/aql_query_validator.h; src/aql/ARCHITECTURE.md; src/aql/API.md; src/aql/AQL_ASSISTANCE_CONTRACT.md; src/server/API.md; tests/server/test_rag_collection_policy.cpp; tests/aql/CMakeLists.txt; benchmarks/aql/CMakeLists.txt; include/query/query_engine.h; include/query/request_context.h; include/query/query_resource_limits.h; include/core/query_engine_builder.h; include/index/secondary_index.h; include/storage/rocksdb_wrapper.h; src/query/aql_translator.cpp; src/query/query_engine.cpp; src/query/ARCHITECTURE.md; src/query/ROADMAP.md; src/index/secondary_index.cpp; src/index/ROADMAP.md; src/storage/rocksdb_wrapper.cpp; tests/test_hybrid_queries.cpp; tests/query/test_query_engine_di.cpp"
source: "include/aql/llm_aql_handler.h; src/aql/llm_aql_handler.cpp; src/aql/aql_query_validator.cpp; src/server/http_server.cpp; tests/server/test_rag_collection_policy.cpp; tests/aql/CMakeLists.txt; benchmarks/aql/CMakeLists.txt; include/query/query_engine.h; include/query/request_context.h; include/query/query_resource_limits.h; include/core/query_engine_builder.h; include/index/secondary_index.h; include/storage/rocksdb_wrapper.h; src/query/aql_translator.cpp; src/query/query_engine.cpp; src/index/secondary_index.cpp; src/storage/rocksdb_wrapper.cpp; tests/test_hybrid_queries.cpp; tests/query/test_query_engine_di.cpp"
source_class: "secondary"
source_weight: 60
---

> Exact model backend not verifiable from final document text alone.

# AQL — Developer LLM Wiki

Curated orientation for coding and review work in the AQL assistance module.
This is secondary context, not a public API contract or release-status source.
Prefer the public headers for signatures, implementation and focused tests for
runtime behavior, and module documentation for evidence and navigation.

## Module shape and boundaries

The `aql` module contains query-authoring helpers and LLM-assisted workflows:
translation, validation, conversation context, few-shot examples, confidence
scoring, syntax highlighting, agent/tool composition, and selected adapters.
Public declarations are under [`include/aql/`](../../include/aql/);
implementation is under [`src/aql/`](../../src/aql/). The core AQL parser and
query execution are owned by `query`, not by this assistance module. A generated
query is not executed or authorized by `LLMAQLHandler`.
The `QueryEngineBuilder` and interface constructor currently store injected
providers without routing DB/index-backed execution through them; its DI tests
prove construction, not executable query behavior. See the
[query architecture](../../src/query/ARCHITECTURE.md) and
[query roadmap](../../src/query/ROADMAP.md); builder success is not execution
evidence.

Start with the module
[`README.md`](../../src/aql/README.md), implementation
[`ARCHITECTURE.md`](../../src/aql/ARCHITECTURE.md), public header map
[`include/aql/ARCHITECTURE.md`](../../include/aql/ARCHITECTURE.md), and the
[`API.md`](../../src/aql/API.md) integration notes.
The active v2.5.0/v3.0.0 research and wave plan is
[`src/aql/ROADMAP.md`](../../src/aql/ROADMAP.md); its targets are proposals and
do not override root release status.

## Translation behavior to preserve

- `LLMAQLHandler` sanitizes and bounds prompt inputs, obtains a candidate from
  the configured generation path, validates it, and applies collection access
  and scope checks before returning it.
- Handler construction creates a parser service if one is not injected. An
  explicit `setParserService(nullptr)` disables parser-backed checking and
  selects the weaker string-level `AQLQueryValidator` fallback.
- Translation validation defaults to `WARN_ONLY`. On validation failure, this
  mode logs a warning and can return the candidate; use `REJECT_ON_ERROR` or
  `RETRY_ON_ERROR` when the caller requires rejection/retry behavior.
- Empty natural-language input has no special-case return contract. Empty
  generated AQL fails the internal validator, but the result still depends on
  validation mode.
- Parsing is not execution, semantic correctness against live data, or
  authorization. Apply host policy at every query execution or tool boundary.
- Core AQL `LET` function execution belongs to `query`: Process Mining functions
  receive a query-local engine and collection-access callback from
  `QueryEngine::executeJoin()`. Collection-read denial and mining failures are
  function errors, not empty-result fallbacks. Linux and Windows use the same
  native Process Mining implementation; no platform-stub fallback is available.
- `ConjunctiveQuery` range predicates with required indexes use an exact
  collection scan; `ORDER BY` also scans and sorts exact values rather than
  trusting the legacy range-key ordering. Numeric-looking strings and typed
  numbers use exact decimal comparison; ordinary text sorts afterward. Direct
  range-index scans still use legacy keys; see the
  [query API boundary](../../src/query/API.md#range-predicate-execution-boundary)
  and [index migration roadmap](../../src/index/ROADMAP.md).
- Query-side equality planning treats secondary-index metadata as availability:
  `hasIndex()` checks for a metadata key, while regular index creation does not
  backfill existing rows. A present but incomplete generation can therefore
  bypass the query full-scan fallback. `scanKeysEqual()` also calls the void
  `RocksDBWrapper::scanPrefix()` path, which logs but discards the checked
  scan's storage error; query callers can receive partial keys with success.
  Require both an index lifecycle/readiness contract and checked scan outcomes,
  rather than treating metadata presence or a partial scan as proof of
  completeness; see the [query architecture](../../src/query/ARCHITECTURE.md)
  and [index roadmap](../../src/index/ROADMAP.md).
- Full-scan fallback also has a resource-path split: with `RequestContext`,
  `fullScanAndFilter_()` filters rows while scanning and can enforce an
  optional scanned-entry limit; without it, the engine buffers every key and
  serialized row before filtering and reserves output capacity for the scan
  count. `QueryResourceGuard::max_memory_bytes` tracks caller-reported row
  estimates, not peak heap. Do not treat either the entry limit or that byte
  counter as a bound on full-scan working memory; see the
  [query architecture](../../src/query/ARCHITECTURE.md) and
  [query roadmap](../../src/query/ROADMAP.md).
- Vector+Geo translation moves non-spatial predicates into
  `VectorGeoQuery::extra_filters`, whose public contract requires conjunctive
  evaluation. The query engine's spatial-index/vector-first paths do not
  consistently enforce all those predicates; optional index prefilters are
  not a substitute for exact predicate checks. See the
  [query architecture](../../src/query/ARCHITECTURE.md)
  and [query roadmap](../../src/query/ROADMAP.md). The root hybrid fixture
  covers a spatial filter but does not set `extra_filters`; it is not evidence
  of filter-plan parity.
- `POST /api/v1/llm/aql/rag` is the current authenticated HTTP composition of
  `LLMAQLHandler::executeRAG()`: it uses the live server storage/index managers,
  exact collection policy, and tenant context from the successful access check.
  The normal `/query/aql` endpoint is not changed. Its regression source checks
policy denial, hostile JSON tenant input, tenant isolation, trace propagation,
deadline mapping, and that deadline expiry does not repeat embedding; it has
not been built or run.
- Timeout cleanup can outlive an AQL RAG call; the worker captures request
inputs by value, uses shared result accounting, and the route retains the
handler plus its non-owning QueryEngine dependencies through copied request
context leases until the worker completes. Shutdown rejects new resource
leases and closes the vector index/RocksDB only after all HTTP-request and
background RAG-worker leases drain. Deadline timeout errors are not retried.
- `validateAQLWithParser()` is a private source helper, not a public handler
  method. The former frozen prose and unsupported-provider trigger claims are
  reconciled in [`AQL_ASSISTANCE_CONTRACT.md`](../../src/aql/AQL_ASSISTANCE_CONTRACT.md).

## Tests and benchmarks

Focused AQL tests are discovered by
[`tests/aql/CMakeLists.txt`](../../tests/aql/CMakeLists.txt) from
`test_aql_*.cpp`; registration, optional local implementation sources, and
target names are conditional on the configured build. Configure a test-enabled
build before using CTest. The root
[`CMAKE.md`](../../CMAKE.md) documents the repository's test-build policy.

Benchmarks are registered only when `THEMIS_BUILD_BENCHMARKS` is enabled; see
[`benchmarks/aql/CMakeLists.txt`](../../benchmarks/aql/CMakeLists.txt).
Benchmark source thresholds and case listings are not evidence of a current
run or representative-hardware performance.

The generated [AQL Doxygen snapshot](../../src/aql/DOXYGEN.md) is derived
reference material. Use it only with its generation date and current headers;
it does not replace source contracts.

## Source priority and freshness

For behavior, prefer the implementation and focused test for the exact path,
then public header contracts and the module API/architecture documents, then
this summary. Root governance overrides module synthesis. The inventory timestamp and hash in `WIKI_STATUS.json` describe the last full
sync and can predate manual curated-page changes; check freshness before relying
on the inventory as current.
