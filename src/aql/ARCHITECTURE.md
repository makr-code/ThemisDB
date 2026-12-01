---
Author: "ThemisDB Team"
Created: "2026-05-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Architecture - AQL Module

<!-- Links: README.md · API.md · IMPLEMENTATION.md -->

## Overview

`src/aql/` implements AQL authoring assistance and related helper surfaces. It
does not own the core parser or query execution engine; public declarations are
in [`include/aql/`](../../include/aql/) and parser/execution services are owned
by [`src/query/`](../query/). The assistance APIs do not replace execution-time
authorization.

## Component groups

1. **Translation and validation:** `LLMAQLHandler` coordinates prompt input,
   LLM-backed candidate generation, candidate validation, and configured
   validation/retry behavior. `AQLQueryValidator` separately provides
   string/builder checks, optionally using supplied collection metadata.
2. **Context and quality helpers:** conversation history, few-shot example
   selection, confidence scoring, syntax highlighting, and query-building
   helpers support authoring workflows.
3. **Adapters and orchestration:** embedding, classification, ingestion, and
   agent helpers connect selected AQL assistance paths to other interfaces.

These are component responsibilities, not guarantees that every deployment
enables every provider or helper.

## Translation dataflow

For `LLMAQLHandler::translateNLToAQL()` the implementation currently:

1. Accepts two strings (`nl_query`, `schema_context`), sanitizes and bounds
   each, then builds chat messages for the configured LLM client. The
   implementation selects its default LLM client at runtime; the exact model
   backend is deployment-dependent and is not established by this source
   review.
2. Removes Markdown fences from the generated text. A private helper returns
   `(success, diagnostic)`; it invokes `query::AQLParserService::parse()` when
   the service is non-null and otherwise uses `AQLQueryValidator` string-level
   checks. Construction creates a parser service unless one is injected, but
   an explicit `setParserService(nullptr)` selects the weaker fallback.
3. Applies `WARN_ONLY` (the default), `REJECT_ON_ERROR`, or
   `RETRY_ON_ERROR`. Warning mode may return a parse-invalid candidate;
   rejection reports `INVALID_RESPONSE`; retry feeds sanitized validation
   diagnostics back to generation up to the configured attempt count.
4. Checks extracted collection names using an optional collection-access
   callback, then checks `FOR ... IN` collection names against the supplied
   schema-context string. The callback is not mandatory, and an empty schema
   context skips that scope check. The latter is a lexical heuristic, not a
   trusted schema snapshot or policy decision.
5. Returns a query string (or, for the confidence variant, a query plus an
   advisory score). It does not submit the query to `QueryEngine`.

The parser service returns a success flag and diagnostics, not an AST; parser
acceptance establishes syntax acceptance only. It does not establish semantic
intent, live-schema validity, authorization, or execution effects. The normal
and streaming translation methods also differ today: the normal method uses
the parser-service helper, while streaming validates with
`AQLQueryValidator` even when a parser service is configured and forwards
partial chunks from every attempt to its callback. Consumers must not execute
partial chunks. See [`API.md`](API.md) and
[`AQL_ASSISTANCE_CONTRACT.md`](AQL_ASSISTANCE_CONTRACT.md) for detailed
observations and unresolved contract drift.

## Optional few-shot embedding path

`AQLFewShotExampleLibrary` filters examples and ranks them using lexical
Jaccard relevance by default. When an `IEmbeddingProvider` is supplied, it can
rank using cosine similarity and falls back to lexical relevance when an
embedding is unavailable. `LLMAQLEmbeddingBridge` adapts
`LLMAQLHandler::executeEmbed()` and returns an empty vector for empty input or
handler exceptions.

## Integration boundary

### Provider / consumer boundary

**Provides:** The public handler declares synchronous and streaming
NL-to-AQL, confidence, examples, batch translation, and RAG operations. The
translation inputs are strings and the ordinary return is a string; the
confidence result adds a score but does not add policy or execution status.
No production caller of `translateNLToAQL()` was found in the reviewed `src/`
call sites. In particular, do not infer a hosted translation endpoint from
the existence of the public C++ method.

**Consumes:** `LLMAQLHandler` owns a shared parser-service reference and uses
the query-owned parser contract; `src/aql` depends on `src/query`, not vice
versa. It also consumes the selected LLM client. The exact model backend is
deployment-dependent and remains unverified. A parser can be injected for
testing/customization, and setting it to null deliberately selects the
string-validator fallback. The query service's `ParseResult` carries a
boolean and diagnostics; it does not expose an AST through this boundary.

**Observed host flows (distinct responsibilities):**

- **AQL RAG HTTP route:** [`HttpServer`](../server/http_server.cpp)'s
  `POST /api/v1/llm/aql/rag` parses a retrieval request, performs authenticated
  `data:read` access checks, derives tenant and trace context, creates a
  collection-restricted `QueryEngine`, and calls `LLMAQLHandler::executeRAG()`.
  This is retrieval plus response generation, not NL-to-AQL translation and
  not execution of generated AQL. Deadline errors map to gateway timeout; a
  worker resource lease preserves handler/query dependencies during timeout
  cleanup. Focused
  [server-test source](../../tests/server/test_rag_collection_policy.cpp)
  exists but has not been built or run in this review.
- **AQL HTTP query route:** [`QueryApiHandler`](../server/query_api_handler.cpp)
  accepts AQL in
  the request body, parses with `query::AQLParser`, and then performs query
  execution through query-module operations. This is a separate direct-query
  consumer; no source-backed call connects its input to
  `LLMAQLHandler::translateNLToAQL()`. Route-level authentication and
  authorization are host responsibilities and are not inferred from parser
  acceptance or from this AQL-module review.
- **Explanation caller:** [`LLMApiHandler`](../server/llm_api_handler.cpp)
  constructs a handler for streamed
  query explanation. This is another assistance consumer, not a query
  executor.

**Contract and limits:** The host owns authentication, per-request policy,
query execution, and the lifetime of injected query dependencies. Generated
text, a parser-success flag, collection-name heuristics, and confidence scores
are not execution authorization. Translation has no request-scoped deadline
or cancellation argument in its current signature. `AQLConversationSession`
stores turns in a vector without a configured bound and is distinct from
`AQLConversationContext`, which has token-budget eviction. Parser validation
timing is recorded after conversion to whole milliseconds, so sub-millisecond
duration is not retained by that metric. Focused tests and benchmark
registrations are source evidence only, not current build, test, or
representative-performance results.

**Target:** Keep AQL authoring, query parsing/execution, and host authorization
as separate typed collaborators. Any future host composition must explicitly
pass a translation result to the query API only after independently applying
the caller's policy; do not auto-execute generated text, treat schema context
as an access grant, or add a universal pass-through wrapper/service locator.
The [roadmap](ROADMAP.md) tracks translation parity, explicit diagnostic and
policy states, host-boundary evidence, bounded lifecycle behavior, and
performance measurement as open work.

- Public types and configuration: [`include/aql/`](../../include/aql/).
- Parser service contract and execution: [`include/query/`](../../include/query/)
  and [`src/query/`](../query/).
- Focused module tests: [`tests/aql/`](../../tests/aql/).
- Benchmark sources and target registration:
  [`benchmarks/aql/`](../../benchmarks/aql/).

The exact composition of optional implementations depends on build targets and
feature configuration; inspect `cmake/ModularBuild.cmake` and the relevant
module CMake files for a particular build.
