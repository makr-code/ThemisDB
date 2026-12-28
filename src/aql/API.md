---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-11-13"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# AQL Assistance API

## Audience and source of truth

This page is an integration map for developers calling the AQL assistance
interfaces. The declarations in [`include/aql/`](../../include/aql/) are the
source of truth for signatures. [`AQL_ASSISTANCE_CONTRACT.md`](AQL_ASSISTANCE_CONTRACT.md)
records intended frozen semantics, but source review found unresolved
implementation drift; it does not establish that the current implementation
meets every stated behavior.

## Main interfaces

| Interface | Use | Important boundary |
|---|---|---|
| `aql::LLMAQLHandler` | Inference commands, NL-to-AQL translation, streaming, batch requests, confidence, formatting, and validation configuration | Provider-dependent; a generated query is not executed or authorized by translation alone |
| `aql::AQLQueryValidator` | Structural checks on a query string or query builder, optionally against supplied collection metadata | Reports issues; does not submit a query to the database |
| `aql::AQLConversationContext` | Start/refine a bounded assistance conversation | Holds a non-owning handler relationship; configure bounds and preserve the handler lifetime |
| `aql::AQLFewShotExampleLibrary` | Register, filter, and rank query examples; optionally inject `IEmbeddingProvider` | The provider pointer is non-owning; unavailable embeddings fall back to lexical ranking |
| `aql::LLMAQLEmbeddingBridge` | Adapt `LLMAQLHandler::executeEmbed()` to `IEmbeddingProvider` | Holds a non-owning reference to the handler |
| `llm::AIOrchestrator` / `registerDelegatedAqlTool` | Bounded agent continuation with one host-authorized read-only AQL operation | Trusted identity, credential and collection are immutable host inputs; no unbound fallback |

Public headers include
[`llm_aql_handler.h`](../../include/aql/llm_aql_handler.h),
[`aql_query_validator.h`](../../include/aql/aql_query_validator.h),
[`aql_conversation_context.h`](../../include/aql/aql_conversation_context.h),
[`aql_fewshot_example_library.h`](../../include/aql/aql_fewshot_example_library.h),
and the canonical agent interfaces
[`ai_orchestrator.h`](../../include/llm/ai_orchestrator.h) and
[`delegated_aql_tool.h`](../../include/llm/delegated_aql_tool.h).
For the complete public header grouping, see
[`include/aql/ARCHITECTURE.md`](../../include/aql/ARCHITECTURE.md).

## Translation and validation semantics

The public handler exposes `translateNLToAQL()`,
`translateNLToAQLWithConfidence()`, `translateNLToAQLStreaming()`, and parser
service configuration through `setParserService()`. The
`validateAQLWithParser()` function is an internal helper in
`llm_aql_handler.cpp`, not a public `LLMAQLHandler` method.

- The current `translateNLToAQL()` implementation does not special-case empty
  natural-language input; it proceeds through sanitization and the generation
  path.
- Prompt-size and detected-injection failures are explicit errors.
- Provider failures and invalid generated responses propagate according to
  the configured retry/validation policy.
- Streaming callbacks may receive partial explanation/output; callers must
  not execute partial streamed content. Only the final return value follows
  the translation contract.
- With a parser service configured, the internal helper checks the generated
  candidate through `query::AQLParserService`. Without one, it falls back to
  string-level `AQLQueryValidator` checks; this fallback is not equivalent to
  AST parsing. Empty generated AQL is rejected by the helper.
- Parsing is not live execution and does not by itself establish
  authorization. Translation also applies collection access and scope checks
  before returning generated AQL.
- Confidence is a review signal in `[0.0, 1.0]`; an unscored value is not a
  successful safety check.

## RAG request context

`LLMAQLHandler::executeRAG()` has a typed overload accepting
`rag::RetrievalExecutionContext`. Callers must provide a trusted per-request
`authorize_collection` callback; a missing callback or denied collection returns
`ACCESS_DENIED`. Tenant scope, deadline, cancellation, and trace identifiers are
forwarded through the shared `RAGProvider` path. Tuning values in the string
`options` map, including tenant-like keys, are never authorization inputs.

The legacy overload remains source-compatible but now fails closed because it
cannot receive trusted request authorization. `HttpServer`'s
`POST /api/v1/llm/aql/rag` route now supplies the context from successful HTTP
authorization and composes the handler with live server storage/index managers.
This is an AQL-backed RAG endpoint, not a change to generic `/query/aql`
execution. Host authorization must be created from a trusted request boundary;
do not populate it from AQL, YAML, or MCP input. Deadline checks remain
cooperative and cannot interrupt blocking backend calls. Timeout cleanup can
outlive the request thread; the worker owns its copied inputs, and the HTTP route
retains the handler and the non-owning QueryEngine dependencies through its
copied request context until cleanup completes. Shutdown drains these workers;
if a worker remains blocked past the drain window, vector-index shutdown and
RocksDB close are deferred until its retained resource owners are released.
RAG timeout errors are not retried, avoiding repeated embedding after the
request deadline has expired.
Valid W3C `traceparent` fields are propagated; malformed or absent trace context
is ignored. Focused policy/tenant/trace/deadline test source exists, but build
and execution evidence is pending.

## Contract and implementation review

[`AQL_ASSISTANCE_CONTRACT.md`](AQL_ASSISTANCE_CONTRACT.md) now distinguishes
the former frozen intended semantics from the behavior observed in source,
including empty input, validation modes, parser-service fallback, and the
unverified provider/capability error codes. Use it with this API map and the
public headers; do not infer guarantees beyond the implementation evidence.

For error-code declarations, retry conditions, thread-safety, and compatibility
limits, consult the contract review and relevant implementation path. Public
error categories are defined in
[`include/aql/aql_error_types.h`](../../include/aql/aql_error_types.h) and
[`include/aql/llm_error_codes.h`](../../include/aql/llm_error_codes.h).

## Validation expectations for callers

1. Supply only the schema context needed for the request; do not treat it as
   an access-control grant.
2. Handle explicit errors and empty results rather than assuming every call
   returns executable AQL.
3. Apply the application's authorization and query-safety policy at the
   execution boundary.
4. Add contract tests for changed behavior; the API stability tests are in
   [`test_aql_api_stability.cpp`](../../tests/aql/test_aql_api_stability.cpp).

## Related documentation

- [`IMPLEMENTATION.md`](IMPLEMENTATION.md)
- [`MODULE_GUIDE.md`](MODULE_GUIDE.md)
- [`src/query/AQL_LLM_INTEGRATION_CONTRACT.md`](../query/AQL_LLM_INTEGRATION_CONTRACT.md)
- [`docs/aql/README.md`](../../docs/aql/README.md)
