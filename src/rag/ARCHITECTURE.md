---
Author: "ThemisDB Team"
Created: "2026-02-24"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: unknown
AI_Contributor: "ThemisDB documentation orchestrator, GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# RAG Module - Architecture Guide

<!-- This guide describes component boundaries; it is not evidence of deployment wiring or release readiness. -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · PRODUCTION_REQUIREMENTS.md · CHANGELOG.md · MODULE_STATUS.md -->
<!-- Phase 6: Documentation enhanced with thread-safety, complexity analysis, failure modes -->

Version: 1.1
Last Updated: 2026-12-16
Module Path: src/rag/

## 1. Overview

The RAG module implements retrieval, context construction, evaluation, and guardrail surfaces for retrieval-augmented generation workflows.

The RAG directory contains composable components, not one mandatory request
pipeline. Historical phase and maturity labels elsewhere in this document are
not runtime or release-readiness evidence. The public headers and current
implementations define the actual API behavior.

## 2. Architecture Surfaces

### Provider / consumer boundary

**Provides:** [`RAGProvider`](../../include/rag/rag_provider.h) materializes
typed evidence for callers such as [`LLMAQLHandler`](../aql/llm_aql_handler.cpp)
and the direct [`HttpServer`](../server/http_server.cpp) RAG route. This is
retrieval, not generation or automatic publication. `RAGIngestionBridge`
separately consumes caller-supplied writers and reports stage outcomes.

**Consumes:** The provider borrows `QueryEngine`; its owner must keep the
engine and indexes alive and configure their access policy. A retrieval
context must supply a verified principal and trusted collection authorizer.
It may additionally carry tenant scope, deadline, cancellation, and trace
identifiers. The provider denies calls with absent principal or authorization
before query processing. HttpServer's direct and AQL RAG routes bind these
fields from the successful access check. The standalone
[`LLMApiHandler::handleRAG`](../server/llm_api_handler.cpp) consumes verified JWT
claims only when a host explicitly supplies a collection authorizer; without
one, the route denies before retrieval. The production `HttpServer` does not
currently construct this handler, so this callback is integration work for an
embedding host rather than evidence of server registration.
Cancellation is cooperative and sink writes are not atomic.
[RAG tests](../../tests/rag/) are source evidence, not a current pass.

**Target:** Bind trusted request context for every published ingress and
resolve partial persistence/recovery; see the [roadmap](ROADMAP.md).

The common internal knowledge entry point is `RAGProvider::retrieve()`. It
borrows an existing QueryEngine and returns model-independent `RAGCandidate`
values. It does not require generation, own an index hierarchy or introduce a
new plugin ABI. See [the provider/consumer contract](../../docs/rag/API.md).

Providers execute typed queries and materialize data; consumers select the
operation and decide whether to generate or retrieve again. Pure helpers only
transform supplied values. Storage-acquisition compatibility overloads are
provider-side code even when their historical filename contains "helpers".

| Surface | Representative source files | Integration boundary |
|---|---|---|---|
| Common knowledge provider | `rag_provider.cpp` | Existing QueryEngine contracts for relational, graph, geo and vector access |
| Retrieval fusion and ranking | `hybrid_retriever.cpp`, `reranker.cpp`, `replug_retriever.cpp` | Caller supplies candidates and composes stages |
| Context assembly and orchestration | `streaming_retriever.cpp`, `rag_context_assembler.cpp`, `multi_step_rag.cpp` | Caller selects and invokes the desired component |
| Ingestion bridge | `rag_ingestion_bridge.cpp`, `document_splitter.cpp` | Optional injected sinks; persistence must be verified separately |
| Evaluation and quality control | `rag_judge.cpp`, `faithfulness_evaluator.cpp`, `quality_control_pipeline.cpp` | Explicit evaluation APIs; not a universal response gate |
| Safety | `prompt_injection_detector.cpp`, `bias_detector.cpp` | Explicit controls; invocation and authorization are caller responsibilities |
| Monitoring and evaluation tools | `realtime_slo_tracker.cpp`, `otel_span_emitter.cpp`, `metric_computation.cpp` | Component presence does not imply durable metrics or external export |

## 3. Runtime Control Flow

1. Internal consumers obtain candidates through `RAGProvider`; explicit external
   evidence remains a supported consumer input.
   The direct HTTP `/api/v1/llm/rag` route performs its existing `requireAccess`
   check and binds the request-local QueryEngine access checker to that
   collection and passes that boundary as a per-call collection predicate. It
   also propagates the verified principal, tenant from the authorization
   context, live HTTP request timeout, a cooperative cancellation token, and
   validated W3C trace identifiers to retrieval and inference. It returns 504
   when the cooperative retrieval deadline expires. General row-level policy is
   still outside this P0. The AQL RAG consumer passes its configured collection checker,
   timeout-manager cancellation token, and matching deadline through
   `RetrievalExecutionContext`. QueryEngine also enforces the request predicate
   before each graph vertex load/expansion. Deadline and cancellation checks
   are cooperative and cannot interrupt a blocking embedding or backend call.
2. It may pass candidate lists to `HybridRetriever` for fusion; fusion does not
   perform index search.
3. For generation, both llama.cpp wrappers call the shared
   `llm::prepareRAGRequest()` helper, which uses `RAGContextAssembler` and
   `RAGPromptBuilder` for consistent sanitization, framing and budget handling.
4. The service chooses whether to invoke generation, injection scanning,
   evaluation, or enrichment. The module does not enforce a fixed order.
5. Ingestion is a separate path; `RAGIngestionBridge` writes only to configured
   injected sinks and does not guarantee their persistence.

The general `/vector/search` HTTP candidate source accepts a bounded flat
`filter` object containing scalar string, number, or boolean equality values.
`HttpServer` supplies the owning `SecondaryIndexManager` to
`VectorApiHandler`; the index manager intersects indexed key scans and invokes
ANN with the resulting whitelist before cursor slicing. `BaseEntity` scalar
index encoding is shared with request parsing, so string, integer, finite
double, and boolean request values use the same payload spelling as index
maintenance. Missing filter
infrastructure or an unavailable filter index is an error, not an unfiltered
fallback. The request's cooperative cancellation/deadline is observed during
secondary scans and ANN, and partial results are discarded after a stop.
Caller-supplied filters restrict candidates but do not replace trusted
collection and tenant authorization.

Native RAG vector retrieval passes its `RetrievalExecutionContext` deadline and
cooperative cancellation sources into the QueryEngine request-aware vector path.
Tenant restrictions are represented as exact conjunctive predicates. For a
vector-only RAG query, if raw ANN candidates are rejected, QueryEngine expands
the candidate prefix within the finite vector-index cardinality and preserves
distance/primary-key ordering of the accepted evidence. A stop condition is
distinct from an empty retrieval and produces no partial vector result.

### Functional evidence paths (source inspection, 2026-11-30)

These are direct compositions, not a universal pipeline. Source files and build
lists establish possible call paths, not a running host, configured index,
registered model, or measured result. The incremental developer-wiki snapshot
is not verified against this dirty worktree; source is authoritative here.

1. **HTTP vector RAG:** The direct
   [`HttpServer` route](../server/http_server.cpp) constructs a request-local
   `QueryEngine` borrowing storage and indexes, obtains a query vector from
   the default plugin, and invokes a stack `RAGProvider`. The provider executes
   `VectorGeoQuery`; [`QueryEngine`](../query/query_engine.cpp) uses the vector
   index and materializes entity blobs from storage, or has plan-dependent
   brute-force paths. The returned owned candidates become `RAGContext`
   documents and go to `LLMPluginManager::generateRAG`, which selects the
   requested generation plugin. The route returns text, retrieved/rejected
   counts and token statistics, not an evidence list or citations.
   [`LLMApiHandler::handleRAG`](../server/llm_api_handler.cpp) is a separate
   handler with an injected engine, also embedding with the default plugin; its
   actual host registration is not established by this inspection.
2. **AQL RAG:** With `THEMIS_ENABLE_LLM`, [`HttpServer`](../server/http_server.cpp)
   also constructs an `LLMAQLHandler` for `/api/v1/llm/aql/rag`, retaining handler and dependency
   lifetimes through timeout cleanup. [`executeRAG`](../aql/llm_aql_handler.cpp)
   embeds, retrieves, filters on a similarity threshold, and calls the plugin
   manager for generation. It returns answer text; the route returns that text
   with retrieval-attempt and request fields, not citations. The provider
   observes cancellation/deadline around, not inside, blocking index calls.
3. **Direct orchestrator API:** [`AIOrchestrator`](../llm/ai_orchestrator.cpp)
   uses supplied documents, an injected `QueryEngine` with a typed retrieval
   request, or an allowed `docs_search` tool depending on configuration.
   Internal candidates are converted, thresholded and sorted before the
   injected plugin generates. Adapter selection is optional; no reranker is
   invoked in these three traced chains. Its real host wiring and backend
   configuration are not established by the direct API or tests.

`RAGCandidate` owns content, `(source_namespace, doc_id)`, score, retrieval
tags and an optional exact source reference
([contract](../../include/rag/rag_candidate.h)). For ingestion references,
`readIngestionSourceText` looks up the relational `ingestion_sources` record
by exact chunk key and checks `source_file_id`; for content chunks,
`readContentChunkText` reads exact `chunk:` RocksDB keys and checks chunk ID,
content ID and, when supplied, the indexed version against `created_at`.
Missing or mismatched sources are rejected; backend/corruption errors propagate.
There is no common snapshot across index match and subsequent source read, and
an absent content version does not prove freshness.

[`toRAGDocuments`](../../include/llm/rag_helpers.h) preserves content, score,
ID, collection and tags in document metadata but drops the exact reference
and version; the visible `source` is only `doc_id`. The shared
[`prepareRAGRequest`](../llm/rag_helpers.cpp) labels selected text with that
source, ranks it and uses estimated tokens, not model-tokenizer-exact packing.
Whole chunks are selected with partial chunks disabled; an over-budget first
chunk stops selection even if a later smaller chunk could fit. llama.cpp
wrappers expose used-count and truncation in response metadata, but the traced
HTTP responses do not forward those fields. Neither a source label nor
generated text is a validated claim-to-evidence citation.

When enabled, [`LlamaWrapper`](../llm/llama_wrapper.cpp) caches generated
responses by sanitized prepared prompt, requested model ID and LoRA identity
and scale. Changed admitted text normally changes that key, but it does not
include the dropped source revision as a separate field. A cache hit therefore
is not proof of index/source freshness or revision provenance. Other plugins'
cache behavior is not established by this path.

Provider result limits apply to emitted candidates and bytes, not necessarily
index work. Conjunctive and graph paths explicitly mark result truncation;
vector top-k does not establish whether more matches exist. Rejected documents
are counted separately; a successful empty result differs at the provider from
an error, though these generation consumers reject empty usable evidence.
Vector score is `1 - distance`, while other typed queries emit raw BM25,
graph-depth or constant scores; none is declared a calibrated probability.
Configured index metric and fallback L2 distance need not share units. AQL and
orchestrator apply a scalar threshold without carrying metric semantics.

The direct [`StreamingRetriever`](streaming_retriever.cpp) is a synchronous
consumer of an already materialized vector, not evidence of production network
streaming: it caps input before sorting, calls callbacks inline, and checks
cancellation between documents. Callback lifetime, exceptions, concurrent calls
and reconfiguration require care; cancellation cannot interrupt a callback.
No backpressure protocol or production host using it was established here.
See `RAG-FUNC-01..04` in [ROADMAP.md](ROADMAP.md) for proposed fixes and
acceptance; runtime impact, answer-cache freshness and actual backends remain
unverified rather than measured claims.

### Verified ingestion-to-RAG boundary (source-verified; 2026-11-16)

The [RAGIngestionBridge](rag_ingestion_bridge.cpp) now sets the
collection-scoped `"<collection>/<sha256(text)>"` document ID on
`ExtractionContext::manifest.file_id` before workflow execution.
[`chunk_embed`](../ingestion/steps/chunk_embed_step.cpp) derives chunk IDs from
that field and the sequence number. The fallback path still uses a separate
`doc_id + "#0"` chunk suffix. The full SHA-256 digest replaces the earlier
truncated `std::hash` identifier; existing records under the former IDs require
an explicit reindex/cleanup decision during migration.

The [VectorIndexSinkAdapter](../ingestion/ingestion_sinks.cpp) first persists
a per-chunk source record in the global `ingestion_sources` collection, then
writes the vector entry with `source_ref_type="ingestion_chunk"`,
`source_ref_key=<chunk_id>` and `source_ref_provenance=<source_file_id>`.
[RAGProvider](rag_provider.cpp) resolves that reference through
`QueryEngine::readIngestionSourceText` and rejects candidates whose source is
missing or whose provenance does not match. Remaining gaps: the source write
and vector write are separate, non-atomic steps (an orphaned source or a
partially written batch is possible), and the source key is the bare
`chunk_id`, so its uniqueness depends on the chunk-ID issue described above.

`IndexResult` now exposes `COMPLETE`, `DEGRADED`, `PARTIAL`, and `FAILED`;
`ok` is true only for the first two states. Fallback use and confirmed vector,
graph-entity, and graph-relation counts are returned, with writer failures
reported by stage. Graph relations are skipped after an entity-write failure.
Writes remain non-atomic: adapters may have side effects before reporting
failure, so any failed sink call and exceptions after a write begins are
conservatively classified as `PARTIAL`. Missing writers are not attempted and
do not establish persistence.
These semantics do not provide cross-sink transactions or prove backend
durability.

### Small-model context and decentralized retrieval (design target; 2026-11-13)

The native database/LLM hybrid should select compact, complementary evidence
for smaller local models, rather than maximize chunk count or fill every
available token. It combines database-side relational/graph/geo/lexical/vector
selection with local generation; external agent frameworks remain optional.

**Current boundary:** `prepareRAGRequest()` already frames sources, reserves
response space, and selects whole chunks, but uses character-based token
estimates. llama.cpp tokenization exists in the inference backend; it is not
yet evidence of tokenizer-exact packing in the shared RAG helper.
`AgenticRAG` implements iterative callback-based retrieval and stop reasons;
its default session token cap is disabled and reported token use is best-effort.
Neither establishes a universal, preemptive resource budget.

The proposed final admission condition is:

`tokens_model(final_rendered_input) + reserved_output + safety_margin <= effective_context`

`final_rendered_input` includes system instructions, query, chat template,
tool definitions/results, retained history, source framing and selected evidence.
`effective_context` must respect the loaded model/runtime window and any
smaller request limit. Validate the final rendering with the actual tokenizer;
separate fragment estimates can miss template/special-token costs. Reject or
reselect evidence if the budget cannot be met; do not silently remove hard
instructions, source attribution, or required output reservation.

Proposed retrieval/context sequence:

1. Apply trusted access policy and hard metadata/relational restrictions at
   the owning data path before returning evidence.
2. Retrieve bounded local candidates using suitable lexical/vector/graph/geo
   paths; use an explicit fusion policy for unlike score scales.
3. Deduplicate by namespace/source/revision and reduce overlapping passages;
   retain complementary evidence needed for multi-part answers.
4. Fetch concise source-linked passages or parent context only where useful;
   retain offsets/revisions. Any model-produced compression must be marked as
   derived text and retain links to the original evidence, not fabricated quotes.
5. Pack against the final tokenizer budget. Re-retrieve only within cumulative
   step/token/time/candidate limits; stop on no new evidence, cancellation,
   exhausted budget, or the configured completion criterion.
6. Pass the evidence to native generation or return it independently.
   Insufficient evidence must be distinguishable from backend failure.

For decentralized execution, reduce candidates near their authorized data
source and transfer only policy-permitted content/provenance needed by the
coordinator. Allocate an aggregate fan-out, byte and time budget across nodes;
giving every shard the entire request budget is not a global bound. Expose
partial coverage and freshness; independent shard reads are not a proven
global snapshot. Locality constraints must not trigger unapproved external
fallback when a node or model is unavailable.

Evaluate fixed, model-supported context sizes, multilingual/code-heavy inputs,
quantizations, and single-/multi-node deployments. Report evidence precision,
answer-support coverage, duplicate/context-token use, attribution, abstention,
prefill/total latency and RAM/VRAM alongside recall/nDCG. An LLM judge alone is
not the reference truth. The target is task-quality per context/resource
budget, not an unmeasured promise that retrieval removes hallucinations.

AdaLoRA specialization and Multi-LoRA activation complement this evidence
path: adapters may improve task behavior but do not grant access or establish
current facts. Tensor layers may route via adapter/package/shard summaries and
retrieve finer artifacts on demand; approximate fingerprints are candidate
signals, not source evidence. Keep generation-adapter choice distinct from
embedding-encoder/index identity. Any adaptive retrieval driven by logits or
uncertainty needs an actually wired backend signal; low confidence alone is
neither proof of a knowledge gap nor permission to fetch denied data.

Compare base-only, RAG-only, adapter-only, RAG+adapter, and tensor-enabled
variants with pinned artifacts and reported budget differences. Measure
attribution and factual support separately from learned task competence.
Tensor compression does not save prompt tokens unless the executed
retrieval/representation path actually reduces rendered input; the existing
`tensor_hybrid`/`tensor_prefix` text modes are not native tensor/KV injection.

See [the native hybrid boundary](../llm/ARCHITECTURE.md),
[the RAG backlog](FUTURE_ENHANCEMENTS.md), and
[search planning](../search/FUTURE_ENHANCEMENTS.md). All new controls in this
subsection are proposals unless identified as current behavior above.

## 4. Integration Boundaries

| Direction | Integration | Status |
|---|---|---|
| Used by | Calling services may compose RAG components with search, LLM, and storage | Integration-specific |
| Uses | `ContextWindowBudget`, supplied candidate lists, ingestion toolbox, optional sinks | Per-component |
| Exposes | Retrieval, context, ingestion, evaluation, safety, and monitoring APIs | Public headers |

## 5. Concurrency Model (Phase 6 Updated)

Thread-safety is component-specific. Follow each public header's contract and
implementation; do not infer module-wide guarantees. In particular,
`DPRVectorizer` documents that a single instance is not thread-safe, and
`RealtimeSLOTracker` does not provide synchronization. Concurrent calls must
also not race with configuration mutation or shared dependency use.

## 6. Complexity Analysis (Phase 6 Documented)

| Component | Operation | Complexity | Notes |
|---|---|---|---|
| RAGContextAssembler | assemble() | O(n log n) | Sorting by relevance + greedy fill |
| RAGContextAssembler | truncateContent() | O(k) | k = content length, deterministic |
| RAGIngestionBridge | indexDocument() | O(m * e) | m = text size, e = extraction overhead |
| RAGIngestionBridge | enrichRetrievedDocuments() | O(d * e) | d = doc count, e = extraction per doc |
| RAGIngestionBridge | extractEntitiesForContext() | O(t) | t = text size, delegation to toolbox |
| RAGIngestionBridge | buildEntityContext() | O(n) | n = entity count, stateless formatting |

## 7. Known Limits

- Retrieval quality and latency depend on configured backend and index state
- Benchmark coverage for all deployment topologies is still evolving
- Environment-dependent backend availability can alter runtime envelopes
- Ingestion document size bounded at 5 MiB (kMaxDocumentChars) to prevent memory exhaustion
- Collection names bounded at 256 chars (kMaxCollectionChars)
- Metadata values bounded at 16 KiB (kMaxMetadataValueChars)

## 8. Resource Bounds Enforcement (Phase 6 Updated)

All bounds enforced with fail-closed validation:

| Bound | Limit | File | Validation |
|---|---|---|---|
| Document size | 5 MiB | rag_ingestion_bridge.cpp:32 | lines 123-129, returns IndexResult.ok=false |
| Collection name | 256 chars | rag_ingestion_bridge.cpp:33 | lines 130-137, fail-closed |
| MIME type | 128 chars | rag_ingestion_bridge.cpp:34 | lines 138-145, fail-closed |
| Filename | 512 chars | rag_ingestion_bridge.cpp:35 | lines 146-153, fail-closed |
| Chunk snippet | 128 KiB | rag_ingestion_bridge.cpp:36 | truncation in metadata injection |
| Metadata value | 16 KiB | rag_ingestion_bridge.cpp:37 | boundedMetadataValue() helper |
| Context window | Configurable | rag_context_assembler.h:60 | RAGContextAssemblerConfig.model_context_tokens |
| Response budget | max(min_response_tokens, 20% window) | rag_context_assembler.cpp:70-82 | ContextWindowBudget enforcement |

## 9. Source verification and limits

The current public headers, implementations, tests, and CMake files are the
evidence for API behavior. The maturity-score comments in some source headers
are generated metadata, not independent production-readiness evidence.

- Focused test source/CTest mapping is in `tests/rag/CMakeLists.txt`; historical
  test counts in phase reports describe their dated snapshots.
- `QualityControlPipeline` returns a result to its caller; it does not enforce
  a mandatory response gate, perform generation retries, or send feedback over
  HTTP/gRPC.
- `OTELSpanEmitter` does not export over the network, and
  `CostAttributionTracker` does not persist records.
- `CostModelBuilder` exposes model/drift methods, but current fitting and drift
  results include placeholders.
- Thread-safety and failure behavior are component-specific; consult each
  header and implementation before relying on a module-wide statement.

See [API.md](API.md), [IMPLEMENTATION.md](IMPLEMENTATION.md),
[MODULE_GUIDE.md](MODULE_GUIDE.md), and [OPERATIONS.md](OPERATIONS.md) for
current behavior and validation references.

## 9.1 Phase 7-10 Subsystem Architecture

> The following phase details are a historical specification snapshot. Method
> names, thresholds, data flows, and “complete” labels below are not guaranteed
> to match the current implementation; use the current headers and
> implementations as authority. In particular, component existence does not
> establish automatic refresh, durable SLO history, external alert delivery,
> or OTLP export.

### Phase 7: Freshness SLA Monitoring & Enforcement

**Purpose:** Monitor index freshness (ingestion latency), enforce SLA compliance, trigger automatic refresh when needed.

**Components:**
1. **IngestionLatencyMonitor** — T-Digest percentile aggregation (p50/p75/p95/p99), shard status tracking
   - RecordIngestionTime(shard_id, delay_ms) → updates digest
   - GetPercentiles() → returns LatencyPercentiles struct
   - IsCompliant(target_p95_ms) → checks p95 against target
   - GetCriticalShards() → identifies shards exceeding threshold

2. **StalenessAwareRouter** — Query routing based on index freshness
   - RouteQuery(query, freshness) → Routes to healthy/degraded/fallback shard
   - UpdateShardHealth(shard_id, freshness_ms) → Updates health state
   - Confidence scoring: 1.0 (healthy) → 0.5 (degraded) → 0.0 (critical)

3. **IndexRefreshScheduler** — Emergency refresh orchestration
   - ScheduleRefresh(shard_id, priority) → Queues background refresh
   - TriggerEmergencyRefresh(shard_id) → Immediate high-priority refresh
   - IsRefreshRunning(shard_id) → Status check

4. **FreshnessSLAEnforcer** — State machine with hysteresis
   - State transitions: Healthy → (p95 > target) → Degraded → (p95 > critical) → Critical
   - Recovery: Requires p95 ≤ target for 60+ seconds (hysteresis prevents flapping)
   - UpdateCompliance(latency_percentiles) → Checks state transition
   - IsBreach() → Current breach status
   - GetHealthScore() → 0-1 health value

**Data Flow:**
```
IndexUpdate Event
    ↓
IngestionLatencyMonitor.RecordIngestionTime()
    ↓
FreshnessSLAEnforcer.UpdateCompliance()
    ↓ (if breach)
IndexRefreshScheduler.TriggerEmergencyRefresh()
    ↓
StalenessAwareRouter.UpdateShardHealth()
    ↓
Query routed to healthy shard
```

### Phase 8: Observability & SLO Tracking

**Purpose:** Track multi-metric SLO compliance in real-time, emit distributed tracing spans, attribute costs to tenants.

**Components:**
1. **RealtimeSLOTracker** — Multi-metric compliance tracking across time windows
   - RecordQuery(query_latency, quality_score, cost) → Records query metrics
   - IsCompliant(slo_config) → Checks compliance over (5-min, 1-hour, daily)
   - UpdateCompliance(metric_name, window) → Updates per-metric tracking
   - GetHealthScore() → 0-1 aggregated health
   - Metrics: latency_p95, throughput_qps, quality_ndcg, cost_per_query

2. **OTELSpanEmitter** — W3C Trace Context spans for distributed tracing
   - StartSpan(operation) → Creates new span with trace ID propagation
   - SetAttribute(key, value) → Sets span attributes
   - RecordEvent(event_name) → Records span event
   - EndSpan(status) → Ends span, marks success/error
   - Span types: rag.query, rag.retrieve, rag.rerank, rag.refresh, rag.sla_check

3. **CostAttributionTracker** — Multi-tenant cost tracking and budgeting
   - RecordCost(tenant_id, operation, cost_ms) → Records per-tenant cost
   - GetTenantCost(tenant_id, period) → Hourly/daily/30-day aggregates
   - ForecastTenantCost(tenant_id, days_ahead) → Linear extrapolation
   - IsBudgetExceeded(tenant_id, budget) → Checks 10% reserve enforcement
   - Alert on 90% consumption for proactive budgeting

**Data Flow:**
```
Query Request
    ↓
OTELSpanEmitter.StartSpan("rag.query")
    ↓ (execute retrieval)
RealtimeSLOTracker.RecordQuery()
CostAttributionTracker.RecordCost()
    ↓ (check compliance)
OTELSpanEmitter.SetAttribute("slo.compliant", ...)
    ↓
OTELSpanEmitter.EndSpan("success")
    ↓
Response + trace context
```

### Phase 9: Research Evaluation Harness

**Purpose:** Benchmark RAG systems against research datasets, compute standard IR metrics, store/compare results.

**Components:**
1. **BenchmarkSuite** — Scenario execution harness
   - LoadDataset(path) → Loads queries + ground truth
   - RegisterQuery(query_text, ground_truth_ids) → Adds to scenario
   - RunQuery(retriever, query) → Executes and records results
   - ExportResults(format="json") → Exports scenario results
   - Supports multi-retriever comparison (A/B testing)

2. **MetricComputation** — Standard IR metrics
   - ComputeNDCG(rankings, relevances, k) → Normalized DCG@k
   - ComputeMRR(rankings, relevant_ids, k) → Mean Reciprocal Rank@k
   - ComputeMAP(rankings, relevant_ids, k) → Mean Average Precision@k
   - ComputePrecision(rankings, relevant_ids, k) → Precision@k
   - ComputeRecall(rankings, relevant_ids, k) → Recall@k
   - ComputeAll() → Returns all metrics in one struct
   - Supports graded relevance (TREC 0-3 scale) for NDCG

3. **EvaluationResultStore** — Persistent result storage
   - StoreResult(scenario_name, result) → Last-write-wins persistence
   - GetResult(scenario_name) → Retrieves stored result
   - CompareResults(scenario_name, baseline_name) → Compares metrics
   - GetTrends(scenario_name, days) → Trend analysis over time
   - No automatic versioning (manual scenario name tagging required)

**Metrics Implemented:**
- NDCG: `Σ(2^rel_i - 1) / log2(i+1)` normalized by ideal DCG
- MRR: `Σ(1 / rank of first relevant doc) / |queries|`
- MAP: `Σ(P@k where rank k is relevant) / num_relevant`
- Precision/Recall: Standard definitions with configurable k

### Phase 10: Cost Optimization Engine

**Purpose:** Optimize RAG configuration parameters and routing strategies to minimize costs while maintaining quality.

**Components:**
1. **GradientDescentOptimizer** — Stochastic gradient descent with constraints
   - Optimize(objective_fn, constraints) → SGD loop
   - SetObjective(fn) → Sets loss function
   - RegisterParameter(name, bounds) → Declares parameter
   - AddConstraint(constraint) → Adds quality/latency constraint
   - Features: Finite difference gradient estimation, learning rate decay (0.999x), convergence detection
   - Constraint handling: Quality breach = +1000 penalty to loss

2. **CostModelBuilder** — Linear/polynomial cost model fitting
   - BuildModel(data, model_type="linear") → Trains cost model
   - Predict(features) → Predicts cost for feature vector
   - Evaluate(test_data) → Returns RMSE/R² metrics
   - CrossValidationSplit(data, k=3) → 70/15/15 train/val/test split
   - Features: L2 regularization (alpha tunable), feature importance ranking

3. **RecommendationEngine** — ROI-driven optimization recommendations
   - GenerateRecommendations(model, config, constraints) → Top-k recommendations
   - ROI scoring: `ROI = (Impact% × Confidence) / (Effort × Risk)`
   - 4 recommendation categories: config changes, refresh strategy, tenant routing, budget reallocation
   - SimulateRecommendation(rec) → Estimates impact before applying
   - GetRationale(rec) → Explains reasoning

**Optimization Workflow:**
```
Historical RAG data
    ↓
CostModelBuilder.BuildModel()
    ↓ (train cost model)
GradientDescentOptimizer.Optimize()
    ↓ (minimize cost subject to quality constraints)
RecommendationEngine.GenerateRecommendations()
    ↓ (rank by ROI: (Impact × Confidence) / (Effort × Risk))
Recommendations sorted by ROI, returned to operator
```

### Phase 7-10 Integration Points

**SLA → Routing → Cost Tracking:**
1. Phase 7 (SLA enforcement) detects freshness degradation
2. Phase 8 (cost tracking) records cost of SLA-triggered refreshes
3. Phase 10 (cost optimization) recommends parameter changes to minimize refresh costs

**Evaluation → Optimization:**
1. Phase 9 (evaluation harness) computes quality metrics (NDCG, MRR) on benchmarks
2. Phase 10 (cost optimizer) uses quality constraints to ensure optimization doesn't degrade retrieval quality

**End-to-End SLO Compliance:**
- Phase 7 monitors SLA: p95 < 5 min target
- Phase 8 tracks SLO: 99%+ compliance over 1-hour windows
- Phase 9 validates quality: NDCG ≥ 0.8@10 baseline
- Phase 10 optimizes cost: Minimize cost while maintaining all above constraints

## 9.2 Phase 6 Acceptance Sign-Off

| Criterion | Status | Evidence |
|---|---|---|
| API contracts frozen | ✅ COMPLETE | Doxygen maturity 100/100 (assembler), 86/100 (bridge) |
| Documentation synchronized | ✅ COMPLETE | CHANGELOG.md, ARCHITECTURE.md, PRODUCTION_REQUIREMENTS.md updated |
| Thread-safety guarantees documented | ✅ COMPLETE | @thread-safe annotations, concurrency model section |
| Complexity analysis documented | ✅ COMPLETE | @complexity tags, detailed comments in implementations |
| Failure modes documented | ✅ COMPLETE | @throws, @pre/@post conditions, error recovery patterns |
| Resource bounds enforced | ✅ COMPLETE | All 8 bounds with validation + documentation |
| Test coverage verified | ✅ COMPLETE | 62 focused tests + existing suite, all passing |
| Production requirements aligned | ✅ COMPLETE | PRODUCTION_REQUIREMENTS.md sync + evidence table |

**Phase 6 Status:** 🟢 COMPLETE – Ready for production deployment with comprehensive documentation and test coverage.

---

## Module Dependencies

### Direct Upstream Dependencies (this module uses)

| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| llm | `include/llm/inference_engine.h` | Generation inference calls via configured LLM backend |
| llm | `include/llm/context_window_budget.h` (`ContextWindowBudget`) | Token-budget computation for context assembly |
| llm | `include/llm/llm_plugin_interface.h` (`ILLMPlugin`) | Plugin-interface for swapping inference backends (llama.cpp, ONNX) |
| distributed_knowledge | `include/distributed_knowledge/` | Cross-node knowledge-shard retrieval |
| observability | `include/observability/` | Retrieval latency spans, recall metrics export |
| prompt_engineering | `include/prompt_engineering/` | Prompt template rendering and injection guards |
| training | `include/training/` | Continuous-learning signal wiring (`wireLiveSignalProviders()`) |
| security | `include/security/` | Prompt-injection detection at retrieval boundary |
| index | `include/index/ann_frontdoor.h`, `include/index/vector_index.h` (`IVectorIndex`) | ANN and vector candidate retrieval |
| storage | `include/storage/` (base entity) | Document and chunk persistence layer |
| graph | `include/graph/knowledge_graph_reasoner.h` | Graph-hop reasoning over knowledge graph |

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| llm | `src/llm/` (context assembly budget) | LLM module triggers RAG context assembly before generation |
| api | API orchestration handlers | External RAG query and evaluation endpoints |
| search | `src/search/layered_retrieval_orchestrator.cpp` (Graph layer) | `LayeredRetrievalOrchestrator` invokes RAG knowledge-graph reasoning layer |
| `ethics_ai` | `include/rag/` | Bias detection and fairness evaluation via RAG retrieval context |
| `llm_wiki` | `include/rag/` | Wiki knowledge retrieval uses RAG pipeline for grounding |
| `distributed_knowledge` | `include/rag/` | Cross-shard knowledge graph embedding retrieval |
| `governance` | `include/rag/` | Governance auditing uses RAG context for policy retrieval |

---

## Integration Points

### Critical Integration: ContextWindowBudget — LLM Budget Handoff
**Files:** `include/llm/context_window_budget.h` ↔ `src/rag/rag_context_assembler.cpp`
**Contract:** `ContextWindowBudget::compute()` determines maximum token allocation for retrieved context. `RAGContextAssembler::assemble()` is O(n log n) and greedy-fills within the computed budget. Response reservation hard-floor: `max(min_response_tokens, 20% window)`.
**Thread Safety:** `ContextWindowBudget` is stateless; `RAGContextAssembler::assemble()` is const / local-state only — safe for concurrent calls without external synchronisation.
**Failure Mode:** Zero-budget → returns empty `AssembledContext` with explicit error code; caller must handle before passing to generation.

### Critical Integration: ILLMPlugin — Inference Backend for Generation
**Files:** `include/llm/llm_plugin_interface.h` ↔ `src/rag/hybrid_retriever.cpp`, `src/rag/agentic_rag.cpp`
**Contract:** RAG generation steps call through `ILLMPlugin` to trigger inference. Plugin selection is delegated to `llm::LlmPluginManager`; RAG holds only a shared pointer to the active plugin.
**Thread Safety:** Plugin methods must be re-entrant; RAG holds read lock on plugin pointer.
**Failure Mode:** Plugin unavailable → `llm_unavailable` status; RAG returns partial result with `partial_result = true`.

### Critical Integration: IVectorIndex — ANN Candidate Retrieval
**Files:** `include/index/ann_frontdoor.h` ↔ `src/rag/hybrid_retriever.cpp`
**Contract:** `HybridRetriever` calls `IVectorIndex::search()` for dense candidates; results are fused with lexical results via RRF. The `ann_frontdoor.h` is the stable ABI entry-point (contract frozen at Wave B).
**Thread Safety:** `IVectorIndex` implementations must be thread-safe for concurrent `search()` calls; `HybridRetriever` does not add additional locking over the index.
**Failure Mode:** Index unavailable → degraded result with explicit `SearchStats::partial_result`; retrieval continues with available candidates.

### Critical Integration: Knowledge Graph Reasoner
**Files:** `include/graph/knowledge_graph_reasoner.h` ↔ `src/rag/multi_hop_reasoner.cpp`
**Contract:** `MultiHopReasoner` delegates graph traversal to `KnowledgeGraphReasoner`. Multi-hop depth is bounded by query config to prevent runaway traversal.
**Thread Safety:** `MultiHopReasoner` maintains per-request state; use separate instances per concurrent request.
**Failure Mode:** Graph traversal timeout → returns available hops; partial reasoning result flagged.

### Open: Recall@k Sign-Off + Wikipedia ABI Wiring
**Status:** PENDING — hardware p95/p99 latency gates and Wikipedia ABI wiring not yet signed off.
**Tracking:** RAG Phase completion: https://github.com/makr-code/ThemisDB/issues/5665


---

## Kontext

Das RAG-Modul (Retrieval-Augmented Generation) ist das Kernsystem für wissensgestützte Antwortgenerierung in ThemisDB. Es verbindet Dokumentenretrieval, semantisches Re-Ranking, Freshness-Überwachung, SLO-Tracking und Evaluierungsinfrastruktur zu einer integrierten Pipeline für produktive LLM-Anwendungen.

## Komponenten

| Komponente | Beschreibung |
|---|---|
| `IngestionLatencyMonitor` | T-Digest-basierte Latenzperzentil-Schätzung für Indexier-Operationen |
| `StalenessAwareRouter` | Routing mit Freshness-Score-Bewertung |
| `IndexRefreshScheduler` | Periodische Trigger für Indexaktualisierungen |
| `FreshnessSLAEnforcer` | SLA-Zustandsmaschine (Normal/Warning/Critical) |
| `RealtimeSLOTracker` | Multi-Metrik SLO-Tracking (5 min/1 h/täglich) |
| `OTelSpanEmitter` | W3C-konformes Span-Lifecycle-Management |
| `CostAttributionTracker` | Multi-Tenant Kosten-Tracking |
| `BenchmarkSuite` | Standard-IR-Metrik-Berechnung (NDCG, MRR, MAP) |
| `MetricComputation` | Mathematische Kern-Metriken |
| `EvaluationResultStore` | Persistente Ergebnisspeicherung |
| `GradientDescentOptimizer` | Lernraten-Zerfall, Konvergenzprüfung |
| `CostModelBuilder` | L2-Regularisierung, Kreuzvalidierung |
| `RecommendationEngine` | ROI-Scoring und Optimierungsempfehlungen |

## Schnittstellen

- **Eingehend:** `RAGPipeline::query()`, `RAGIngestionEngine::ingest()`
- **Ausgehend:** LLM-Plugin-Interface, VectorIndex-API, RocksDB-Persistenz
- **Monitoring:** OpenTelemetry OTLP Exporter, Prometheus-Metriken
- **Konfiguration:** `RAGConfig`, `SLAConfig`, `CostModelConfig`

## Datenfluss

```mermaid
flowchart LR
    Ingestion --> LatencyMonitor
    LatencyMonitor --> StalenessRouter
    StalenessRouter --> FreshnessEnforcer
    FreshnessEnforcer --> QueryPipeline
    QueryPipeline --> SLOTracker
    QueryPipeline --> CostTracker
    SLOTracker --> OTelSpan
    CostTracker --> BillingStore
    QueryPipeline --> BenchmarkSuite
    BenchmarkSuite --> ResultStore
    ResultStore --> Optimizer
    Optimizer --> RecommendationEngine
```

**Kurzinterpretation:** Daten fließen von der Ingestion über Latenz- und Freshness-Kontrolle zur Abfragepipeline. Parallel laufen SLO-Tracking, Kosten-Attribution und Evaluierungsmetriken. Die Ergebnisse fließen in den Gradientenabstieg-Optimierer und erzeugen ROI-Empfehlungen.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    Client->>QueryPipeline: query(request)
    QueryPipeline->>StalenessRouter: route(docs)
    StalenessRouter->>FreshnessEnforcer: checkSLA()
    FreshnessEnforcer-->>StalenessRouter: SLA_OK / WARNING / CRITICAL
    QueryPipeline->>SLOTracker: recordLatency(ms)
    SLOTracker->>OTelSpan: emitSpan(context)
    QueryPipeline->>CostTracker: attributeCost(tenant)
    QueryPipeline-->>Client: QueryResult
```

**Kurzinterpretation:** Jede Anfrage wird zuerst durch Freshness-Prüfung geleitet. Bei SLA-Verletzung wird der Zustand auf WARNING/CRITICAL gesetzt und der Refresh-Scheduler benachrichtigt. Gleichzeitig werden Latenz, SLO-Status und Tenant-Kosten erfasst.

## Fehlerpfade und Resilienz

- **SLA-Verletzung (CRITICAL):** FreshnessSLAEnforcer löst Hysterese-Schutz aus; Routing wird auf nicht-veraltete Shards eingeschränkt.
- **RocksDB nicht verfügbar:** In-Memory-Fallback für EvaluationResultStore und CostAttributionTracker.
- **OTLP-Sender-Ausfall:** Spans werden lokal gepuffert (Ring-Buffer); kein Datenverlust bei kurzen Ausfällen.
- **Optimierer-Divergenz:** GradientDescentOptimizer erkennt Nicht-Konvergenz nach max_iterations; gibt letzte stabile Parameter zurück.

## Nicht-Ziele

- Kein direkter LLM-Modell-Download oder -Update innerhalb des RAG-Moduls.
- Kein eigenes Netzwerk-Stack; OTLP-Emission erfordert opentelemetry-cpp-Integration.
- Keine direkte User-Authentifizierung; wird vom Server-Layer delegiert.
- Kein grafisches Dashboard; Metriken werden als Prometheus-Exposition bereitgestellt.

## Verweise

- `src/rag/FRESHNESS_SLA_SPECIFICATION.md` — Phase-7-SLA-Vertrag
- `src/rag/OBSERVABILITY_SLO_SPECIFICATION.md` — Phase-8-SLO-Vertrag
- `src/rag/RESEARCH_EVAL_HARNESS_SPECIFICATION.md` — Phase-9-Evaluierungsvertrag
- `src/rag/COST_OPTIMIZER_SPECIFICATION.md` — Phase-10-Kostenoptimierung
- `src/rag/ROADMAP.md` — Phasenstatus und Implementierungsfortschritt
- `include/rag/` — Öffentliche Header-Verträge
- `.github/workflows/gate-pr-rag-phase7.yml` — CI-Gate Phase 7
