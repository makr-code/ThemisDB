---
Author: "ThemisDB Contributors"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "draft"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "architecture-governance"
Canonical_References:
  - "../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md"
  - "../src/search/ROADMAP.md"
  - "../src/index/ROADMAP.md"
  - "../src/llm/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B13: canonical MCP semantic and hybrid retrieval

## Acceptance criteria

- `semantic_search` and `hybrid_search` become explicit search-owned MCP
  endpoint contributions and leave `McpServer`.
- Inject an identified embedding provider as a host-owned production
  dependency. The operation does not call the LLM plugin singleton during
  request execution.
- Resolve the scoped vector provider through the exact host registry after
  collection policy authorization. Global/unscoped manager fallback is denied.
- Verify the identified embedding model identity and dimension against the
  scoped vector generation contract before KNN.
- Use request-aware KNN. Preserve truthful ANN backend, fallback and completeness
  metadata; incomplete ANN output fails unless an explicit caller contract says
  partial results are acceptable.
- Resolve content only through the tenant entity operation service for exact
  primary keys; no raw `db`/storage lookup and no inferred source mapping.
- `hybrid_search` combines exact scoped KNN with real `SecondaryIndexManager`
  BM25 on an explicitly configured fulltext field, then RRF; no fixed `0.5`
  BM25 and no AQL bind-variable route.
- Bounds cover query bytes, top_k/candidate count, embedding timeout, vector and
  lexical scan work, response materialization and cancellation.
- Typed failures distinguish missing model, contract mismatch, provider absent,
  unsupported/invalid request, denied, stale credential/policy, timeout,
  cancellation, incomplete backend, missing fulltext index and backend failure.
- Preserve public tool names and basic success shapes.

## Host composition

`main_server.cpp` owns an LLM embedding-provider adapter, scoped vector registry,
secondary index manager, policy/credential providers and tenant entity service.
They are passed into one search operation; endpoint registration never discovers
providers.

## Out of scope

- `rag_retrieve` until real tokenizer, chunking/source identity and RAG
  response budgets are contracted.
- Embedding-model bootstrap or model selection; unavailable model stays a typed
  failure.
- ANN fallback policy changes, optional direct vector input, reranking models,
  and multi-collection/global search.

## Verification

- Identified embedding-to-index contract matches and dimension mismatch.
- Real scoped KNN and entity hydration, empty results, incomplete ANN, denied
  scope, stale revocation, timeout/cancellation, result byte limits.
- Real BM25 hybrid merge; missing fulltext index and backend errors.
- Exact HTTP/WebSocket discovery, success, missing providers and denial.
- Production `themis_server`, focused search/index/query and full MCP network.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No global or legacy manager fallback.
- No hardcoded embedding/model label or BM25 score.
- No AQL/tool-to-tool route, raw storage read or synthetic success.
- Do not invent tokenizer/chunk/source semantics for RAG in this batch.
