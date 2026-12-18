---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-23"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# RAG API Reference

AI provenance note: Exact model backend not verifiable from final document text alone.

## Purpose and scope

This is a source-level reference for maintainers integrating the public C++
surfaces under `include/rag/`. The HTTP request contract is recorded in
[`src/server/API.md`](../server/API.md); this document is not a promise of binary
compatibility. The included headers define parameter and result types;
implementation details and tests define observed edge behavior.

The HTTP candidate endpoint's scalar `filter` values are transport input rather
than RAG public C++ types. `/vector/search` applies string, integer, finite
double, and boolean equality values using the same scalar-index encoding as
stored `BaseEntity` fields; this does not make caller filters an authorization
mechanism.

## Retrieval and ranking

### Typed retrieval source materialization

`RAGSourceReference` is an exact locator, not a key-generation recipe.
ContentManager references are resolved from their stored chunk record. Newly
written normal-ingestion vectors reference the `ingestion_sources` collection by
their exact `VectorRecord::chunk_id`; the RAG provider verifies the stored
`source_file_id` against the vector's SHA-256 provenance and uses the stored
`content`, not `text_snippet`. Missing, mismatched, or empty source records are
rejected. Existing vectors marked `ingestion_vector` retain their previous
snippet materialization behavior for on-disk compatibility.

The ingestion sink's source row and vector entity must use the same RocksDB
database as the retrieval `QueryEngine`. The source collection is an internal
materialization target; authorization is inherited from the authorized vector
collection request and is not caller-selectable.

### Request execution context

`rag::RetrievalExecutionContext` carries the verified `principal_id`, trusted
collection authorizer, tenant scope, cooperative deadline, one or more observed
cancellation signals, and optional validated trace/span identifiers. Missing
`principal_id` or `authorize_collection` returns `ERR_QUERY_ACCESS_DENIED`
before query validation or backend access. The provider checks cancellation
before and between materialization operations; a blocking QueryEngine call
itself is not interruptible. Published HttpServer RAG routes derive identity,
tenant and collection policy from the successful authentication/authorization
result. YAML or tool arguments must not supply identity, authorization, tenant
identity, or ACLs.

The AQL RAG consumer accepts this context per call and denies requests that omit
the verified principal or authorizer. `POST /api/v1/llm/aql/rag` is now an authenticated HTTP consumer
that composes a request-local QueryEngine from the server's live storage/index
managers and supplies tenant/collection authorization only from its successful
HTTP access checks. Its deadline errors map to HTTP 504. Timeout cleanup can
outlive the request thread; the AQL worker owns copied inputs and its request
context keeps the handler alive until cleanup finishes. `POST /api/v1/llm/rag` now also propagates the verified
principal, tenant, deadline, cooperative cancellation token, and valid W3C trace
identifiers to retrieval and generation. The standalone `LLMApiHandler` route
cannot synthesize a collection policy from request data and therefore requires
an explicit host policy callback as described below. Focused tenant/policy,
trace and deadline test sources exist. The orchestrator's
internal retrieval path also requires the authorizer and forwards tenant,
cancellation, and trace identifiers to inference. MCP retrieval remains
fail-closed because its current request boundary does not provide trusted caller
context. Cross-consumer evidence parity and generic `/query/aql` integration
remain open.

The standalone `LLMApiHandler` keeps the validated JWT `sub` and configured
tenant claim for this context. Hosts embedding that handler must call
`setRAGCollectionAuthorizer()` with a trusted, exact-collection policy callback
that receives the verified `JWTClaims` and requested collection. The endpoint
returns 403 without that callback and also treats callback exceptions as denial;
it does not infer policy from the body, JWT roles, or an arbitrary default.
A non-empty verified tenant is forwarded to retrieval; a body-supplied tenant is
ignored. Successful retrieval binds the captured collection decision into the
provider context, so later collection access in that retrieval is denied unless
it is the authorized collection. The production `HttpServer` does **not**
construct or register `LLMApiHandler`; its direct RAG route has separate host
wiring. Adding this callback therefore supplies no automatic policy or fallback
for either host. An integrator must wire its own trusted policy source and
QueryEngine before publishing this handler.

The context struct, `LLMApiHandler::RAGCollectionAuthorizer`, and
`InferenceRequest::cancellation_token` public types changed in this update;
binary consumers should rebuild.

### Tensor RAG context

`TensorRAGPipelineConfig` separates correlation `session_id` from
`tensor_tenant_id` and `tensor_scope_id`. Attaching a tensor mid-layer requires
both tensor fields; a missing field throws `std::invalid_argument`. The host
must obtain and authorize them from a trusted request context. No HTTP route
currently wires this pipeline or authenticates these fields on its behalf.
Existing mid-layer callers must supply the fields and rebuild.

### `themis::rag::HybridRetriever`

Header: `include/rag/hybrid_retriever.h`

- `fuse(bm25_candidates, vector_candidates)` accepts two lists of
  `judge::RetrievedDocument` and returns `HybridFusionResult`. Results are sorted
  by descending fused score; each returned document's `similarity_score` is
  replaced by that fused score. Either list may be empty.
- Default configuration uses weighted Reciprocal Rank Fusion (`rrf_k = 60`,
  equal weights, `top_k = 10`). `top_k == 0` returns all fused candidates.
- Set `use_rrf = false` for weighted linear score combination. Weights must be
  non-negative; `rrf_k` must be positive. Invalid constructor or setter
  configuration throws `std::invalid_argument`.
- `retrieveWithVectorizer(query, bm25_candidates)` throws
  `std::invalid_argument` for an empty query and `std::runtime_error` if the
  vectorizer is absent or uninitialized. It dense-scores only the supplied BM25
  candidates; it does not search a vector index.

Use the ranking test `tests/rag/test_rag_hybrid_retriever.cpp` when changing
fusion behavior.

### `themis::rag::CrossEncoderReranker`

Header: `include/rag/reranker.h`

`rerank(query, candidates, top_k)` returns sorted documents and per-document
scores. It can filter by `min_score_threshold`; empty inputs, oversized inputs,
or excessive candidate counts fail closed with an empty result. An empty
`model_path` uses the built-in heuristic scorer. In the current implementation,
`computeScore()` uses that heuristic even when `loadModel()` has set the
`model_loaded` flag; the ONNX forward pass remains a comment. Consequently,
`RerankResult::used_model` reports the flag, not proof that model inference
occurred. `loadModel()` validates a file and marks it loaded but does not create
an inference session. Do not treat this surface as learned cross-encoder
scoring until an actual model inference path is implemented and tested.

The loader checks a `.sha256` sidecar when present, rejects a mismatch, and
warns but proceeds when the sidecar is absent. `require_model_checksum` and
`expected_model_checksum` are not enforced by the current implementation;
callers requiring artifact integrity must verify it independently.

## Embeddings and context

### `themis::rag::DPRVectorizer`

Header: `include/rag/dpr_vectorizer.h`

Call `initialize()` before `encodeQuery()` or `encodePassage()`. Empty
single-text inputs are invalid; an empty `encodePassageBatch()` is valid and
returns an empty result. Query and passage models must emit compatible
dimensions and use compatible preprocessing. A vectorizer instance is not
thread-safe; synchronize concurrent access or use separate instances. This
class-specific contract conflicts with the general thread-safety statement in
`include/rag/vectorizer_interface.h`; follow the stricter DPR restriction until
the interface discrepancy is resolved. See [embedding details](./EMBEDDING.md)
for model evaluation and fallback limits.

### `themis::rag::RAGContextAssembler`

Header: `include/rag/rag_context_assembler.h`

`assemble(chunks, system_prompt, query)` returns `AssembledContext` with
selected chunks, estimated `tokens_used`, response tokens remaining, and a
`was_truncated` flag. Empty input and no available context are valid outcomes,
not exceptions. The configured response reservation is
`max(min_response_tokens, 20% of the model context window)`. Callers should
derive the generation maximum with `computeMaxTokens()` and their provider's
context-window budget rather than independently assuming all remaining tokens
are available.

## Ingestion and safety

### `themis::rag::RAGIngestionBridge`

Header: `include/rag/rag_ingestion_bridge.h`

Construct with a non-null `IngestionToolbox`; vector and graph writers are
optional. `indexDocument()` returns an `IndexResult` rather than throwing for
ordinary validation or sink failures. `status` is `COMPLETE` when the workflow
and attempted configured sinks succeed, `DEGRADED` when workflow fallback and
its attempted sink writes succeed, `PARTIAL` when a sink call fails and its
applied outcome is unknown (including after another sink succeeded), and
`FAILED` when validation or an exception fails before any sink call begins.
`ok` is true only for
`COMPLETE` and `DEGRADED`; fallback use and confirmed vector, graph-entity,
and graph-relation counts are returned explicitly. An absent writer is not an
attempted write: zero counts do not prove persistence.

An unavailable workflow or returned workflow error selects fallback. An
exception before sink writes instead returns `FAILED`; an exception after a
sink write starts returns `PARTIAL` because side effects may be unknown. The
bridge performs no automatic retries; fallback is a single bounded attempt.

The bridge sets `ExtractionContext::manifest.file_id` before workflow
execution, so `chunk_embed` IDs are scoped to the deterministic document ID.
Document IDs are `"<collection>/<sha256(text)>"` with a full 64-character
lowercase SHA-256 digest. This replaces the earlier truncated `std::hash`
format; reindex or clean old records when migrating, and rebuild binary
consumers because `IndexResult`'s public layout changed.

Sink operations are not atomic. A successful adapter call confirms only the
adapter's reported success; it cannot prove that a batch had no internal
partial side effects. Any failed sink call is conservatively `PARTIAL`, because
the adapter may have applied part of a batch before reporting failure. If a
call throws after writes begin, the bridge also returns `PARTIAL`. Graph
relations are skipped when graph-entity writing fails. Input limits and
validation are detailed in
[implementation guidance](./IMPLEMENTATION.md).

### `themis::rag::security::PromptInjectionDetector` and
`PromptInjectionSanitizer`

Header: `include/rag/prompt_injection_detector.h`

`scan(text)` returns severity and findings; `is_suspicious()` means at least
MEDIUM and `is_blocked()` means HIGH or CRITICAL. Sanitization replaces
matched fragments at or above its configured threshold and can strip Unicode
direction overrides. These are pattern-based controls, not proof that arbitrary
input is safe. The caller chooses where to scan, block, or sanitize.

## Evaluation and monitoring

### `themis::rag::judge::QualityControlPipeline`

Header: `include/rag/quality_control_pipeline.h`

`runQualityControl(query, answer, documents)` produces stage scores, timings,
failure reasons, citation coverage, and one of `PASSED`, `FAILED`,
`RETRY_NEEDED`, or `ESCALATE`. Stages and thresholds are configurable. The
caller must treat non-passing results according to its response policy; this
class does not itself enforce every server response path.

### Freshness, SLO, and telemetry surfaces

- `IngestionLatencyMonitor` and `FreshnessSLAEnforcer` expose percentile,
  compliance, refresh, event, and fallback-shard methods in
  `include/rag/ingestion_latency_monitor.h` and
  `include/rag/freshness_sla_enforcer.h`.
- `RealtimeSLOTracker` accepts query metrics and returns compliance and health
  data; it is an in-memory component in `include/rag/realtime_slo_tracker.h`.
- `RagQualityMonitor` accepts layer metrics, emits gauge-formatted log lines,
  and checks selected rolling anomalies in
  `include/rag/rag_quality_monitor.h`.
- `OTELSpanEmitter` provides span attributes, events, and flush/stat methods in
  `include/rag/otel_span_emitter.h`. The current implementation does not perform
  an OTLP network export; see [operations](./OPERATIONS.md).

These APIs are separate components and are not implied to be wired into every
RAG request by their presence in the module.

## Source of truth and tests

The headers above are the contract for types and method signatures. Consult
their `.cpp` files for actual behavior and `tests/rag/CMakeLists.txt` for
registered focused tests. The RAG evaluation contract defines evaluation
acceptance criteria; it does not assert that a particular deployment has
achieved those metrics.

## References

- [Implementation guide](./IMPLEMENTATION.md)
- [Module guide](./MODULE_GUIDE.md)
- [Trust boundaries](./TRUST.md)
- [Operations](./OPERATIONS.md)
- `tests/rag/test_rag_hybrid_retriever.cpp`
- `tests/rag/test_rag_context_assembler.cpp`
- `tests/rag/test_rag_ingestion_bridge_hardening_focused.cpp`
- `tests/rag/test_rag_prompt_injection.cpp`
- `tests/rag/test_rag_judge.cpp`
