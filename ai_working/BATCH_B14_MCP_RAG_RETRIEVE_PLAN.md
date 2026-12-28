---
Author: "ThemisDB Contributors"
Created: "2026-12-27"
Last Updated: "2026-12-27"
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
  - "../src/rag/ROADMAP.md"
  - "../src/llm/ROADMAP.md"
  - "../src/server/ROADMAP.md"
  - "../ROADMAP.md"
---

Exact model backend not verifiable from final document text alone.

# Batch B14: canonical MCP RAG retrieval packing

## Acceptance criteria

- `rag_retrieve` becomes an explicit search-owned MCP endpoint contribution
  and leaves `McpServer`.
- It reuses the B13 `McpRetrievalOperation::semanticSearch` result and the same
  tenant/credential/policy publication fence; it does not perform a second
  provider lookup or call another MCP tool.
- A host-composed exact tokenizer provider pins the exact default plugin and
  model tokenizer for one request. It requires
  `ILLMPluginTokenizerExtensionV1`; no character/4 or heuristic token count.
- Every retrieved `content` value must be a UTF-8 string. For oversized text,
  compute the longest valid UTF-8 source prefix whose exact token count is
  within `max_chunk_tokens`; mark truncation truthfully.
- `max_chunk_tokens` is bounded server-side and uses exact token IDs.
- `top_k`, source ordering and optional reranking are bounded. Reranking remains
  deterministic score sorting, not a separate model.
- `include_sources` emits only tenant-authorized record identity and collection;
  no raw physical key or inferred source path.
- The operation preserves the B13 publication guard through final MCP
  serialization and final envelope cap.
- Typed failures cover unavailable tokenizer/model, unavailable retrieval,
  invalid limits, non-string content, tokenization failure, cancellation,
  deadline, no-fit chunk, authorization stale and backend failure.
- Preserve tool name, basic input schema and `context_chunks`,
  `total_tokens_estimate`, `retrieval_latency_ms` output envelope.

## Out of scope

- Generation or answer synthesis.
- Reranker-model execution and cross-encoder scores.
- Multi-collection/global retrieval.
- A new detokenizer ABI, chunk ingestion migration or re-chunking persisted data.
- Persisted source-rights authorization beyond the exact collection/entity read
  fences already provided by B13.

## Verification

- Exact tokenizer token counts for ASCII and multibyte UTF-8.
- Prefix truncation stays valid UTF-8 and within exact token budget.
- No tokenizer/model/provider fallback.
- Found/empty retrieval, oversized chunk, disabled sources, ordering, cancellation,
  deadline, stale publication and envelope limit.
- Real HTTP/WebSocket discovery and call with the B13 search operation.
- Production `themis_server`, focused search/LLM/MCP/network CTests.
- Docs, Doxygen, metadata/structure gates and `git diff --check`.

## Stop conditions

- No character/4 estimate, synthetic tokenizer or text truncation without exact
  token validation.
- No second embedding/search provider or tool-to-tool `semantic_search` call.
- No publication of chunks after revocation or without the B13 guard.
- No inferred tokenizer identity or fallback tokenizer.
