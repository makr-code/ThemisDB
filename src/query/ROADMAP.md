---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Original creation date was not recorded; this provenance block was first recorded on 2026-10-31.
> Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: module-behavior
Canonical references: `../../ROADMAP.md`, `../../RELEASE_STRATEGY.md`, `ROADMAP.md`, `ARCHITECTURE.md`, `FUTURE_ENHANCEMENTS.md`, `PERFORMANCE_EXPECTATIONS.md`, `aql_runner.cpp`, `query_engine.cpp`, `../server/query_api_handler.cpp`, `../../include/query/optimizer_cost_model.h`, `../../include/query/query_resource_limits.h`, `../../include/query/query_federation.h`, `../../tests/query/CMakeLists.txt`, `../../tests/api/CMakeLists.txt`, `../../tests/api/test_api_aql_fulltext_deadline.cpp`
Related issue: #7444
Related milestone: `v2.5.0 → v3.0.0 module rollout`

> **Roadmap-Hinweis:** Vage Bullets ohne Akzeptanzkriterien in Checkbox-Tasks ueberfuehren. Format: `- [ ] <Task> (Target: <Q/Jahr>)`.

<!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Rollout Plan: ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §4 (Phase A–B), §7 (risk) -->

# Query Module Roadmap

## Current Status
Read-query parser, optimizer, execution, federation, and query plan caching are in active use. `QueryCacheManager` result caching has no source-established production owner or query-execution call site; its module test registration is not host-wiring evidence. AQL mutation parsing and executor scaffolding are not production-ready; the P0 DML storage and atomicity gate below remains open.

The MCP `query` read path is now owned by `QueryReadOperation` rather than by
the transport. The operation retains one host-composed `QueryEngine`, policy
engine and database tenant; normalizes and transpiles the accepted languages;
authorizes every explicit collection before engine access; blocks DML and
unsupported bounded query shapes; and returns typed cancellation, deadline,
row, serialized-result, policy and provider outcomes. Successful MCP JSON and
the public tool schema remain unchanged. Batch B10 now gives `explain_query`
the same canonical language and collection-preparation path through
`QueryExplainOperation`. It uses the exact host engine/policy/tenant
identities, revalidates the MCP credential, calls only
`explainAql(..., false)`, bounds query and serialized-plan bytes, and checks
stop/deadline before and after the synchronous planner without claiming
interruptibility. Traversal execution and vector/RAG tools remain outside the
query-read migration.

- [~] **QRY-CROSS-READ-01: Publish one authorized cross-domain read** (Target:
  v2.5.0). `CrossDomainReadOperation` and the `cross_domain_read` MCP endpoint
  now compose the canonical tenant entity service, exact scoped-vector registry
  binding and bounded hydrated graph operation under the same trusted identity.
  One committed RocksDB snapshot now binds relational, scoped-vector, graph
  topology and graph-node hydration reads to the same sequence. The response is
  all-or-error, with typed denial, missing-provider, absence,
  deadline, limit, malformed-storage, transient-provider and backend outcomes.
  A pending vector transaction decision is typed as temporary unavailability,
  never corruption. Real-RocksDB host
  tests cover write-then-read, reopen, cross-tenant denial, missing provider,
  owner spoofing and corruption. The isolated MCP-enabled focused target passed
  7/7, including a deterministic commit after snapshot capture with no mixed
  generation; production-ingress and sustained execution evidence remain open. This
  does not add a query-engine or global-index fallback.

The canonical `SQLParser` and the RocksDB-backed `RelationalSqlExecutor` now
provide the bounded PostgreSQL/BenchBase slice: persisted table/index
metadata, prepared statement parameters, statement-atomic DML and bounded
relational SELECT. The opt-in PostgreSQL compatibility adapter now delegates
explicit DML transactions to the host `TransactionManager`: the session sees
its own staged writes, other sessions do not see them before commit, and
SERIALIZABLE table-prefix predicate tracking is exercised by the focused
socket CTest. That mechanism is not complete SSI, so the compatibility
provider conservatively admits one explicit SERIALIZABLE transaction at a time
and rejects overlap. It also blocks other-session no-transaction
INSERT/UPDATE/DELETE while the admission gate is active, without mutation,
while leaving reads and transaction-ID DML available. DDL remains outside
explicit transactions. This path is
separate from the unfinished AQL mutation executor and does not establish AQL
write readiness or PostgreSQL/JDBC completeness. Parameter OID 0 is inferred from
schema/operator context before conversion. CREATE TABLE/index metadata
publication follows physical index success and supports ordered retry, not
crash-atomic DDL. Mixed aggregates and GROUP BY remain fail-closed; multi-row
UPDATE validates FK state against the assembled final table row set.
The PostgreSQL session's binary JDBC parameter/result codecs terminate at
this provider's typed text boundary; it adds no transport-local SQL or
transaction engine. Every admitted binary OID has focused protocol coverage,
while a real pinned JDBC run and full BenchBase transaction semantics remain
separate execution gates.

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave A (Q3–Q4 2026):** Query planning determinism, timeout behavior consistency, cancellation semantics, distributed write stress
- **Wave A Exit Criteria:** Deterministic chaos evidence (query timeout, cancellation) + release-critical CI GREEN + federated execution baselines
- **Wave B (Q3–Q4 2026):** Distributed execution baselines, hybrid planner (ANN+graph), benchmark gates, parallel optimization
- **Wave B Exit Criteria:** Hybrid planner single-shard stable + federated execution p95/p99 on representative hardware
- **Tier 2 Functional Completeness:** Query planning is foundational for all workloads

**Hybrid Retrieval Rollout Readiness**: 65% 🟢 (issue #5468).
- Phase A (single-shard exact): ✅ Ready with error-path fixes (return-value checks, exception handling).
- Phase B (thread-safety): ✅ COMPLETE 2026-08-08 — QueryOptimizer per_query_cost_model_mutex_, advisor_cost_model_mutex_, adaptive_init_flag_ added; PlanCache stats atomics + deadline propagation wired; 9 tests in test_query_optimizer_thread_safety.cpp.
- Phase B (hybrid planner): 🟡 Q3 2026 — ANN + graph hybrid planner single-shard scope in progress.
- Phase C (parallel optimization): 🟡 Q3 2026+ (thread-safety gate now passed).
- Rollout risk detail: `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §7`

## In Progress
- [~] **P0: Make the QueryEngine DI path execute through its injected providers**
  (Target: v2.5.0). The interface constructor stores `IStorageEnginePtr` and
  `IIndexManagerPtr`, but the inspected query implementation continues to use
  the legacy `db_` and `secIdx_` raw pointers. The DI constructor leaves those
  pointers null; `setStorage()` only replaces the stored interface pointer,
  and `index_manager_` has no execution call sites in `query_engine.cpp`.
  Consequently the builder tests that only construct the engine or call
  `setStorage()` do not prove an executable DI query path;
  `tests/query/test_query_engine_di.cpp` checks construction and setter
  non-throw behavior but never executes a query. `listCollections()`
  returns empty when `db_` is null, while DB-backed query methods still depend
  on the legacy pointers. `QueryEngine::createDefault()` selects this same
  interface constructor. Choose one supported construction contract and
  migrate callers deliberately; after migration, retire the unused parallel
  constructor/binding path instead of retaining it as a compatibility
  fallback. Account for any public API break; do not add another forwarding
  wrapper or silently claim the DI surface is functional.
  - Delivered (2026-12-16): interface-constructed engines execute collection
    scans, primary-key reads, equality index lookups and entity hydration
    through `IStorageEngine` / `IIndexManager`. `setStorage()` changes the
    provider used by subsequent reads. Absent keys, provider-unavailable,
    checked scan/read/index errors, malformed entity data and request
    cancellation/deadline are distinct failures. `listCollectionsChecked()`
    exposes checked collection discovery; the vector convenience method throws
    on failure. The `createDefault()` compatibility factory remains, but starts
    with an unopened provider and is not accepted as production execution wiring.
  - Remaining: move all production callers off the concrete constructor and
    cover query shapes beyond primary-key/equality execution through explicit
    provider capabilities. The DI path returns `ERR_QUERY_EXECUTION_FAILED`
    for unsupported shapes and never falls back to concrete members.
  Acceptance: with isolated RocksDB-backed implementations of the declared
  interfaces, exercise list/read/index-backed query paths through the DI
  constructor and `setStorage()`, and verify values, missing keys and backend
  errors. Test `createDefault()` behavior explicitly, or remove/retarget that
  factory if it is not a supported executable engine. Search and classify all
  legacy and DI constructor callers before migration; test that no supported
  path dereferences an absent dependency or returns empty success.

- [~] **P0: Make query terminal outcomes include storage, truncation and cancellation**
  (Target: v2.5.0). `QueryEngine`, `ParallelExecutor`, `AQLRunner` and
  `QueryApiHandler` currently have different completion/error mappings.
  Key hydration can skip read/deserialize failures and return `OK`;
  1,000,000-key/entity caps and post-fetch limits can return successful output
  without a complete-candidate flag; timeout task groups can merge completed
  buckets and report success. `QueryEngine::fullScanAndFilter_()` also has
  unbounded requestless materialization: it stores every serialized row in
  `RawEntry` and reserves result capacity for the full scan count before
  filtering. The request-aware branch streams through `scanPrefixChecked()` and
  can enforce `fullScanEntryLimit()`, but that entry count is not a peak-memory
  bound and the result-key vector still grows with matches.
  `QueryResourceGuard` counts caller-reported row bytes rather than actual heap
  use. Define and enforce a per-query working-set budget across both paths;
  do not claim the existing memory counter bounds the scan's peak heap.
  `QueryApiHandler::handleQuery` receives a
  request `RequestContext`, but its ordinary optimized and non-optimized
  branches call requestless execution methods and check the deadline only
  before and after the synchronous operation; only the full-scan fallback
  forwards the request context. Adopt one status-bearing terminal contract:
  `exhausted_complete`, `not_found`, `cancelled`, `deadline_exceeded`,
  `row_limit`, `truncated_by_cap`, `backend_error`, `corrupt/invalid_result`
  and `partial` must not be flattened into empty success or ordinary success.
  Acceptance: real HTTP/AQL and direct-engine cases cover closed/corrupt DB,
  injected read/iterator failure, one-million-key boundary, deserialize failure,
  timeout/callback stop, skipped morsels and concurrent mutation. HTTP
  `/query` cases must cover both `optimize` settings, `allow_full_scan` paths,
  all return modes and a multi-entry delayed scan; cancellation/deadline must
  be observed at documented cooperative checkpoints, while an in-flight
  backend operation may finish. No incomplete result may be reported complete.
  A response
  may contain delivered rows only as an explicitly partial result or after
  exhaustive completion accounting. Test count, `truncated`, cursor
  continuation, status code and reopen behavior, not only JSON `count`.
  For full scans, compare requestless and request-aware calls on real RocksDB;
  under a fixed scan-batch and result budget, measure allocator/RSS high-water
  as table size grows and verify the working set stays within that budget plus
  documented fixed overhead. Exceeding the budget must return an explicit
  resource error, not truncated success.
  Coordinate checked reads with [storage](../storage/ROADMAP.md), index
  lifecycle/iterator status with [index](../index/ROADMAP.md), and ingress
  resource limits with [server](../server/ROADMAP.md).
  - Delivered (2026-12-18, bounded direct-engine and HTTP slice): request-aware
    `executeAndKeysWithFallback` / `executeAndEntitiesWithFallback` full scans
    now terminate with distinct `ERR_STORAGE_*` backend outcomes,
    `ERR_QUERY_RESOURCE_EXHAUSTED` when a configured scan-entry or result cap is
    crossed, `ERR_QUERY_CANCELLED` for cooperative cancellation and
    `ERR_QUERY_TIMEOUT` for deadline expiry. No accumulated keys/entities are
    returned with these terminal errors; malformed scan/hydration rows fail
    instead of producing successful partial output. Request-aware optimized,
    range, AQL and HTTP branches preserve those codes, while parallel task-group
    scans reject skipped morsels instead of merging partial buckets. Focused
    real-RocksDB tests cover storage/corruption, the entry-cap boundary,
    cancellation and deadline for both key and entity return modes.
  - Remaining: finish specialized `QueryEngine`/`AQLRunner` branches and add
    cursor/truncated continuation semantics, post-fetch limits and the fixed
    working-set budget. Add end-to-end delayed HTTP, concurrent-mutation and
    inherited task-group cancellation coverage; the item remains incomplete
    until those production-wide acceptance checks pass.

- [x] **P0: Unify HTTP AQL and AQLRunner dispatch semantics**
  (Target: v2.5.0). `QueryApiHandler::handleQueryAql` directly parses,
  translates and dispatches while `AQLRunner` implements parallel forms with
  separate limits/cancellation/error paths. Optimizer failures can replace
  original codes, and request-aware versus optimized branches do not propagate
  stop/context consistently. The HTTP handler checks `max_rows` after query
  entities or JOIN output have been materialized; `max_memory_bytes` bounds
  only response serialization after result JSON construction, not candidate
  work or peak query memory. Its early two-`FOR` JOIN source queries call
  requestless `executeAndEntities()` unless full-scan fallback is enabled, so
  cancellation cannot reach those scans before they return.
  The HTTP handler calls query-only `AQLParser::parse` (which requires a `FOR`
  query); DML is parsed and dispatched by the separate
  `executeMultiStatementAql` transaction-block path and is not wired to this
  route. Keep `/query/aql` read-only unless a separately authorized write API is
  explicitly designed. Acceptance: one read-query fixture matrix covers
  ordinary, optimized, range/full-scan, vector/geo, JOIN/OR, cursor and graph
  traversal through both public entrypoints. DML fixtures cover the transaction
  runner with a storage context; the HTTP endpoint rejects INSERT/UPDATE/DELETE/
  REMOVE/REPLACE/UPSERT and leaves storage unchanged. For graph AQL, verify
  `SHORTEST_PATH` honors
  the target and returns the canonical path shape; `OUTBOUND`/`INBOUND`/
  `ANY` preserve parsed `GRAPH` and `TYPE` constraints through translation and
  execution regardless of adjacency-cache state. Equivalent input must
  produce equivalent completion, partial/truncated, 400/403/404/429/500/503/504
  and cancellation outcomes. Verify configured row/byte limits against both
  output and materialization costs, and ensure the early JOIN propagates the
  request context into both source scans. Compare graph responses to the
  canonical runner and persisted edge/vertex state after reopen; a parser-only
  assertion or non-negative result count is insufficient. Shared helper use is
  allowed but must not become a pass-through wrapper: preserve one
  authoritative parser/planner/executor contract and map transport errors only
  at the ingress boundary. Coordinate graph storage/read-status and incremental
  edge notification behavior with [graph](../graph/ROADMAP.md) and
  [server](../server/ROADMAP.md).
  - Delivered (2026-12-29, bounded read-only dispatch slice): the HTTP AQL
    adapter now delegates the canonical read-query path to `executeAql`;
    request identity, cooperative cancellation, deadlines and typed terminal
    outcomes propagate without flattening backend/corruption failures into
    empty success. `/query/aql` rejects DML before mutation. The full-scan
    entry budget is enforced through semantic projection, `LET`, `JOIN` and
    `COLLECT` dispatch without publishing partial rows. The final fresh
    `module_api_test_api_aql_fulltext_deadline_focused` target passed its
    exact `test_api_aql_fulltext_deadline_api_FocusedTests` CTest **1/1**;
    direct GoogleTest execution passed **34/34**, and the final reviewer
    reported no findings. This closes only the bounded item above.
  - Delivered (2026-12-31, graph-v2 query boundary slice): traversal `TYPE`
    now survives parser/translation and all AQL runner dispatch branches.
    Recursive BFS/path reconstruction keeps the exact graph scope, and general
    traversal reads mode-aware scoped edge/node documents through
    `GraphIndexManager`. FreshV2 scoped edge reads validate the stored `_graph`
    identity and do not disclose bytes for a wrong scope. Focused legacy and
    FreshV2 tests cover exact graph selection, edge type filtering, hydration
    and separator-bearing IDs. Both exact CTests passed **2/2** on 2027-01-01.
    This does not close tenant authorization, bounded QueryEngine traversal
    budgets or broader HTTP graph release gates.
- [ ] **P0: Validate broader AQL dispatch and release gates**
  (Target: v2.5.0). Keep other AQL shapes, SSE terminal metadata,
  unsorted/repeated-page behavior, heterogeneous scalar ranges, 24/72-hour
  soak, sanitizer coverage, and representative-hardware/release evidence as
  separate open gates; the bounded HTTP/AQLRunner completion does not claim
  those results.

- [x] **QRY-05: Run AQL WITH-clause parser tests in mandatory CI** (Target:
  M3) — the stale root-level disabled legacy copy was removed and the
  current module-local `test_aql_with_clause_AqlFocusedTests` target is built
  and run explicitly by the Linux PR build-components gate. Strict CTest
  evidence rejects zero-case or skipped executions, and the gate publishes
  JUnit evidence. (Delivered: 2026-12-02)
- [ ] **P0: Complete production AQL mutation execution and storage atomicity**
  (Target: v2.5.0). Mutation parsing and executor scaffolding exist, but
  `MutationExecutionPlan` carries the mutation type, collection, ordered steps,
  and planning metadata, but not parsed document values, target keys, or
  executable predicate operands. `MutationExecutor` writes `"{}"` for puts,
  uses `"_current"` for deletes, and treats serialization, predicate
  validation, locks, and index updates as no-ops. The transaction runner
  accepts an injected `StorageContext`, but no in-tree RocksDB-backed
  implementation was found.
  `MutationTransactionContext` writes through immediately and performs
  best-effort undo; rollback ignores storage failures, and success has no
  storage-native commit. Existing mutation tests use mocks and do not verify
  persisted documents or indexes.
  Acceptance: carry parsed documents, target keys, predicates, and affected-row
  semantics in the plan; execute all mutation types through a concrete
  RocksDB-backed path with checked storage results; atomically publish data,
  WAL, and index changes; propagate commit and rollback failures. Parser-to-
  runner tests against a temporary RocksDB database must verify exact stored
  values and keys for INSERT/UPDATE/REPLACE/REMOVE/UPSERT, affected counts,
  index consistency, failure rollback, and state after close/reopen. A mock
  success result or non-negative affected count is insufficient. Keep
  `POST /query/aql` read-only and verify mutation requests leave storage
  unchanged; do not expose DML through a network endpoint before operation-
  specific authorization is designed and tested. On documented representative
  hardware, measure single-insert latency (<5 ms), 1,000-document batch latency
  (<500 ms), and transaction overhead (<2x the non-transactional baseline),
  reporting latency distributions; revise these proposed targets only with
  reproducible baseline evidence.
- [ ] **P0: Respect secondary-index generation availability**
  (Target: v2.5.0). Equality query paths in `query_engine.cpp` consult
  `hasIndex` and `scanKeysEqual`. `hasIndex()` now checks metadata and active
  state; regular, composite, sparse and range creators backfill existing rows
  and publish entries plus state in one RocksDB `WriteBatch`. Geo, partial and
  full-text creation reject populated tables. However, metadata reads are
  statusless, the scan-to-commit interval has no shared writer fence, and an
  active marker does not itself prove a concurrent build is complete.
  Equality, composite/partial equality, range and geo result scans now return
  checked iterator failures with no partial keys; QueryEngine propagates the
  equality-scan error and does not run its missing-index full-scan fallback
  after a scan failure. Consume the lifecycle contract from
  [index](../index/ROADMAP.md): require a consistent complete generation,
  perform an exact safe fallback, or report a meaningful error; never return
  an incomplete candidate set as complete. Acceptance: compare query results
  with a primary-data oracle during create-after-data, interrupted rebuild,
  drop/recreate and concurrent mutation/cutover, including injected
  availability-read, iterator-creation and mid-scan failures; no partial
  candidate set may be returned as success. Verify failure propagation and
  restart on real RocksDB, coordinating checked scan outcomes with the index
  module.
- [~] **P0: Preserve hybrid extra-filter semantics and propagate index-scan errors**
  (Target: v2.5.0). `aql_translator.cpp` places non-spatial predicates in
  `VectorGeoQuery::extra_filters`, whose public contract says they are
  conjunctive. `executeVectorGeoQuery` only indexes recognized field/literal
  equality and range forms. Implemented production fixes now (1) return
  explicit execution errors for failed equality, composite and range prefilter
  scans instead of skipping them, and (2) re-evaluate the exact spatial and
  every extra predicate for vector-first and spatial-index candidates. This
  prevents optional index pruning from becoming the sole enforcement of the
  query predicate. Vector-only ANN queries now expand the raw candidate prefix
  with bounded doubling, capped by the vector-index cardinality, until eligible
  top-k is filled or all indexed candidates have been considered. Results are
  ordered by distance and primary key after exact predicate evaluation.
  Focused real-RocksDB tests cover spatial-index and vector-first plan shapes
  plus a vector-only case where the initial raw `k` is rejected and a later
  candidate qualifies.
  Treat index prefilters as optional candidate pruning, never as the sole
  enforcement of query predicates. Evaluate every original predicate on
  candidate entities, or use an exact fallback/return a checked error; do not
  report omitted or partial filtering as complete. Align checked scan
  outcomes with [index](../index/ROADMAP.md).
  Remaining acceptance: with real RocksDB and deterministic vector/geometry fixtures,
  exercise vector-first, spatial-index, and full-scan/brute-force plans with
  indexed, non-indexed, equality and range filters. Assert every returned
  entity satisfies every `extra_filter` and compare eligible top-k results
  with an exact oracle. Inject failures at each equality, composite and range
  scan; each must produce an explicit error or an exact fallback, distinct
  from cancellation, no-match and index-not-found. Cover vector-plus-filter
  and spatial-plus-filter AQL ingress; the existing root `VectorGeo` fixture
  does not set `extra_filters` and is not sufficient coverage.
- [x] **P0: Preserve storage errors in primary-key execution**
  (Target: v2.5.0). Query hydration and MultiGet paths inspect checked storage
  outcomes, preserving only confirmed NotFound as absence and propagating
  backend failures. Evidence (2026-12-28): the exact query API CTest passed
  28/28 cases with the final reviewer reporting no findings for this bounded
  primary-key error-contract slice. Broader query shapes, 24/72-hour soak,
  sanitizer, cross-process/deployment and representative-hardware release
  baselines remain open under their separate roadmap gates.
- [ ] **QRY-KEY-01: Remove unprefixed storage-key reads from query paths**
  (Target: v2.5.0 beta). Query-specific cleanup is coordinated with the
  canonical parser and one-time migration decision in
  [`STO-KEY-01`](../storage/ROADMAP.md); do not retain a query-time dual-read
  path.
  - **Scope / evidence (pre-cutover):** `readHybridEntityBlobs()` in
    `src/query/query_engine.cpp` first `multiGet`ed canonical
    `rel:<table>:<pk>` keys, then performs a serial `<table>:<pk>` read for
    every missing result; it may subsequently read the explicit `vec:` key
    when the vector index object matches the table. `scanHybridEntities()`
    scans `rel:<table>:` and then `<table>:` and deduplicates primary keys,
    so a continuing scan traverses the second prefix even when there are no
    legacy rows. Graph-spatial hydration builds only `<table>:<vertex>` keys;
    graph traversal tries `node:` and relational keys before its bare-key
    fallback. The root     `tests/test_hybrid_queries.cpp` fixture wrote entities
    through `SecondaryIndexManager::put()` but its debug read used
    `images:img1`; the canonical writer stores `rel:images:img1`. The root test
    source is in the aggregate test glob, while its `tests/legacy` duplicate
    is excluded from that glob.
  - **Completed runtime change:** after storage defined the strict parser,
    one-time migration, remove bare `<table>:<pk>` reads and scans from
    QueryEngine. Make graph-spatial hydration use the supported canonical
    graph-node or relational key contract; preserve the `vec:` lookup only
    where the query explicitly addresses vector-backed entity storage. Replace
    bare-key test fixtures and direct assertions with keys from `KeySchema`
    or the production writer. Do not add a new compatibility wrapper or
    duplicate key parser.
  - **Validation / acceptance:** with real RocksDB data written by
    `SecondaryIndexManager`, vector and graph providers, verify hybrid vector,
    spatial and graph traversal results against a canonical-key oracle before
    and after reopen. Cover legacy-only keys through the explicit migration
    test, not the query reader; confirm a query does not return unmigrated
    legacy-only rows. Assert that a continuing hybrid full scan performs one
    canonical prefix scan, not a second bare-prefix scan, and that
    canonical point reads issue no per-key legacy fallback. Record visited-key
    counts and p50/p95 before and after on the same workload; do not claim a
    speedup without measurements.
  - **Partial implementation evidence (2026-12-31):** the production
    QueryEngine bare point-read, scan, graph-spatial, and traversal fallback
    code was removed as part of `STO-KEY-01`; migrated hybrid fixtures now
    address `rel:` keys. The item remains open until its independent reopen,
    migration-oracle, visited-key, and p50/p95 acceptance evidence is recorded.
- [ ] **P1: Resolve concrete versus injected execution boundaries**
  (Target: v3.0.0). Inventory which `QueryEngine` operations require
  `RocksDBWrapper`/concrete index managers despite the interface constructor;
  define one supported construction contract per path and ownership/lifetime
  rules before migrating callers. Do not introduce another forwarding layer
  or remove public constructors without a compatibility decision. Validate
  equivalent results, errors and cancellation using
  `tests/query/test_query_engine_di.cpp` and production-backed integration
  tests; measure any hot-path change against a recorded baseline.
- [~] Query hardening wave for safety, resilience, and predictable performance (Target: Q3 2026)
  - [ ] Complete remaining performance/regression benchmark gates for vectorized and federated paths (Target: Q3 2026)
  - [ ] Continue reliability hardening for cancellation, limits, and distributed query failure behavior (Target: Q3 2026)
  - [x] Canonical retry metadata envelope integrated into federation timeout paths (`retry_count`, exhaustion reason, timeout source, correlation id) with focused coverage in `test_query_federation_hardness.cpp` (Delivered: 2026-08-09)
- [~] approved next implementation block: support Graph Phase 3 with query-planner and optimizer hardening before follow-on scheduling/load-balancing work (Target: Q3 2026)
- [~] **AQL LLM Integration Consolidation** — Phase 1-4 (2026-06-18 → ongoing)
  - Formalize dependency contract between src/query/ (Query Engine) and src/aql/ (LLM Integration)
  - Define canonical parser validation pipeline and SLA for LLM-generated AQL
  - [x] Phase 1: Define integration boundary (12 hrs) ✅ 2026-06-18
    - Created `src/query/AQL_LLM_INTEGRATION_CONTRACT.md` (canonical specification)
    - Updated `src/query/ARCHITECTURE.md` with LLM integration section
    - Updated `src/aql/ARCHITECTURE.md` with dependency documentation
  - [x] Phase 2: Wire parser validation + metrics (20 hrs) ✅ 2026-06-18
    - ✅ validateAQLWithParser() implemented in llm_aql_handler.cpp:1553
    - ✅ translateNLToAQL() calls validation with retry-on-error logic
    - ✅ Created integration test suite: test_aql_llm_integration.cpp (16 test cases)
    - ✅ Added Prometheus metrics instrumentation for validation tracking
    - ✅ Verified Prometheus counters/histograms bound to LLMMetricsCollector
    - Updated src/aql/ROADMAP.md to cross-reference consolidation work
  - [x] Phase 3: Consolidate documentation (12 hrs) ✅ 2026-08-05
    - ✅ Created AQL_LLM_INTEGRATION_PHASE3_PARSER_CHANGES.md (3h, comprehensive parser evolution doc)
    - ✅ Created AQL_LLM_INTEGRATION_PHASE3_METRICS.md (3h, metrics interpretation guide)
    - ✅ Created AQL_LLM_INTEGRATION_PHASE3_API_CONTRACT.md (2h, public API definition)
    - ✅ Created AQL_LLM_INTEGRATION_MIGRATION_GUIDE.md (2h, user adoption guide)
    - ✅ Updated AQL_CONSOLIDATION_INDEX.md with Phase 3 links (1h)
    - ✅ All cross-references verified; no broken links (1h, QA validation)
  - [x] Phase 4: Validation SLA performance tests (20 hrs) ✅ COMPLETE (2026-08-05)
    - ✅ Created test_aql_validation_performance.cpp (8 performance test cases)
    - ✅ Tests verify SLA: ≤500ms per parse, ≥100 q/s throughput, <50ms error enrichment
    - ✅ Registered in tests/query/CMakeLists.txt with performance tier/labels
    - ✅ Build verification: All dependencies resolved (fmt, boost, spdlog, etc.)
    - ✅ SLA validation: All 8 tests pass; performance targets confirmed met
    - ✅ Detailed results: PHASE_6B_SLA_VALIDATION_REPORT.md
  - Historical consolidation audit: [AQL_CONSOLIDATION_AUDIT_2026_06_18.md](../../docs/ARCHIVED/ai-working-history/reports/root_cleanup/AQL_CONSOLIDATION_AUDIT_2026_06_18.md)
- [!] **AQL Mutations Language Extension** — parser and validation phases exist; production DML and transaction guarantees remain blocked (Target: v2.5.0; see P0 acceptance above and [detailed roadmap](./AQL_MUTATIONS_ROADMAP.md))
  - [x] Phase 1: Parser and tokenizer scaffolding
  - [x] Phase 2: Safety and structural validation
  - [!] Phase 3: Translation/executor scaffolding exists; data-bearing plans and RocksDB integration are incomplete
  - [!] Phase 4: Write-through undo-log prototype exists; storage-native atomicity is not implemented
  - [!] Phase 5: Mock-based tests and documentation exist; production integration and benchmark evidence are open
  - Open: migration guide (Target: Q4 2026), security audit (Target: Q4 Week 1), production checklist final sign-off
- [~] **AQL v2.0.0 Remaining Work** — Geospatial + FTS wiring (Target: Q3–Q4 2026)
  - Full language roadmap: [AQL_V2_0_0_COMPLETE_ROADMAP.md](./AQL_V2_0_0_COMPLETE_ROADMAP.md)
  - [~] DDL (CREATE/DROP COLLECTION/INDEX/VIEW) — parser/executor and 32 in-memory registry tests delivered 2026-07-22; persisted schema/index integration and production AQL snapshot wiring remain open (see [AQL DDL roadmap](./AQL_DDL_ROADMAP.md))
  - [x] Geospatial parser Phase 1 COMPLETE 2026-07-27: ST_* already work in FILTER/SORT/RETURN via qe_evalFunction; 26 cases are recorded in `tests/aql/test_aql_st_predicates.cpp`; Phase 2 (optimizer hints) next (Target: Q3 2026)
  - [x] FTS query enhancement (phrase/proximity queries; ≤100ms on 100K documents) (Target: Q3–Q4 2026)
    - [x] SEARCH/PHRASE/NEAR/STARTS_WITH/BOOST/ANALYZER tokens added to lexer (2026-08-09)
    - [x] FtsPredType enum, FtsPredicateNode, SearchClauseNode structs added to aql_parser.h (2026-08-09)
    - [x] parseSearchClause() implemented; wired into parseQuery() (2026-08-09)
    - [x] search_clause field added to Query struct (2026-08-09)
    - [x] Executor backend wiring (FTS index lookup, scoring) (Target: Q4 2026) — delivered 2026-09-03 (Block 2)
    - [x] Phrase/proximity executor behavior is now source-covered with focused `FtsExecutor` tests (exact phrase, case-insensitive phrase, bounded proximity, boolean reuse, timeout, OOM) and production-backed matching over posting-list positions (2026-09-09)
    - [x] Benchmark harness now exercises the real `FtsExecutor` on an on-disk 10K/100K corpus in `benchmarks/rag/bench_fts_phase_b.cpp` instead of the former synthetic token simulation (2026-09-09)
    - [x] Performance gate: ≤100ms on 100K documents (Target: Q4 2026) — local benchmark evidence captured 2026-09-09 with `BM_FtsPhraseQuery/100000 p95_ms=1.3638` and `BM_FtsProximityQuery/100000 p95_ms=1.53029`
    - [~] Broad baseline refresh automation now includes the FTS benchmark artifact path on `Build: Benchmarks` run `34345454063`; representative-hardware capture remains open. (Target: Q1 2027)
  - [~] Cross-feature integration tests (1000+ tests, zero v1.x regressions) (Target: Q4 2026)

## Phase 2 — Performance & Scalability Readiness (Target: 2026-09-30)

Performance and scalability optimization with measurable, gated performance improvements validated against Wave 7 gates.

### Graph/Query Optimization Backlog

**Core Goal:** Deliver query optimization features with measurable latency/throughput improvements validated against Wave 7 gates.

#### 1. Query Plan-Cache Implementation (Target: Q3 2026)

**Scope:** src/query/optimizer/ (plan caching subsystem)

- [x] Implement query plan caching mechanism (Target: Q3 2026) ✅ COMPLETE
  - Design: LRU cache for query plans (size: tunable, default 1000 plans)
  - Key: normalized query text + parameter types
  - Value: compiled execution plan
  - Invalidation: on schema changes, statistics updates
  - **Delivery**: plan_cache.cpp (existing, verified production-ready)

- [x] Add plan reuse validation (Target: Q3 2026) ✅ COMPLETE
  - Detect plan invalidation conditions (schema DDL, index drops)
  - Implement cache invalidation with precise granularity (table-level)
  - Log cache invalidations for diagnostics

- [x] Performance gate: 10%+ latency improvement (Target: Q3 2026) ✅ COMPLETE
  - Measure: 10%+ latency improvement for repeated queries
  - Validate: Regression tests PG1, PG2 in test_query_optimizer_regression.cpp
  - Baseline: read p99≤200µs, batch p99≤5ms

- [x] Add stress tests (Target: Q3 2026) ✅ COMPLETE
  - Cache coherency under concurrent queries (CMX-style tests)
  - Cache invalidation under concurrent DDL (test STRESS1_CacheCoherencyConcurrentDDL)
  - Cache eviction under plan explosion (test PC5_CacheLRUEviction)
  - **Delivery**: test_query_optimizer_regression.cpp (33 total test cases)

#### 2. Cost-Model Refinement (Target: Q3 2026) ✅ COMPLETE

**Scope:** src/query/optimizer_cost_model_enhancements.h/.cpp

- [x] Improve cardinality estimation (Target: Q3 2026) ✅ COMPLETE
  - Implement histogram-based estimation (ColumnHistogram struct)
  - Use table statistics (row count, column selectivity)
  - Add correlation awareness (ColumnCorrelation struct)
  - **Delivery**: optimizer_cost_model_enhancements.h/.cpp

- [x] Implement cost-based join ordering (Target: Q3 2026) ✅ COMPLETE
  - Compare: nested-loop vs. hash-join vs. merge-join costs
  - Select: lowest-cost join order
  - Validate: execution stats match estimates (tests CM1-CM3)
  - **Delivery**: optimizer_cost_model.cpp (existing joint cost estimation methods)

- [x] Add estimate validation (Target: Q3 2026) ✅ COMPLETE
  - Log estimate vs. actual cardinality (EstimateValidation struct)
  - Compute estimation error metrics (computeMAPE, computeP95Error)
  - Flag systematic underestimation/overestimation (tests EV3, EV4)
  - **Delivery**: CostModelEnhancements static methods + tests

- [x] Create diagnostics (Target: Q3 2026) ✅ COMPLETE
  - Cardinality estimates logged in CostModelEnhancements::recordEstimate
  - Warning: large estimation errors (>50%, flagged as WARN level)
  - Systematic bias detection with recommendations
  - **Delivery**: optimizer_cost_model_enhancements.cpp logging integration

#### 3. Cache-Efficiency Improvements (Target: Q3 2026)

**Scope:** src/storage/buffer_pool/, src/query/ (cache-aware optimizations)

- [x] Profile and optimize buffer-pool hit rate (Target: Q3 2026)
  - Measure: cache hit rate before/after optimization
  - Implement: cache-aware prefetching (sequential access patterns)
  - Optimize: LRU eviction policy tuning

- [~] Implement cache-aware data layout (Target: Q3 2026)
  - Co-locate frequently-joined columns (reduce cache misses)
  - Minimize cache line waste (column grouping)
  - Validate: latency improvement under scan workloads

- [x] Add cache-pressure telemetry (Target: Q3 2026)
  - Track: cache miss rate, eviction rate, pressure level
  - Implement: adaptive eviction (age-based, frequency-based)
  - Alert: high pressure conditions

- [~] Gate on performance (Target: Q3 2026)
  - Validate: no regression under scan workloads
  - Document: cache efficiency metrics in ROADMAP.md

#### 4. Resource-Pooling & Load-Balancing (Target: Q3 2026)

**Scope:** src/scheduler/, src/network/ (thread pools, connection pools)

- [~] Consolidate thread-pool management (Target: Q3 2026)
  - Audit: existing thread pools across modules
  - Implement: centralized pool manager (if not present)
  - Standardize: pool sizing, queue depths, overflow handling

- [~] Implement adaptive pool sizing (Target: Q3 2026)
  - Measure: queue depth, wait times, CPU utilization
  - Adjust: pool size based on workload pressure
  - Implement: gradual scaling (avoid thrashing)

- [~] Add connection pool rebalancing (Target: Q3 2026)
  - Distribute: connections evenly across backend shards
  - Rebalance: on shard failure/recovery
  - Validate: no starvation under uneven load

- [~] Gate on throughput (Target: Q3 2026)
  - Validate: write latency stable under peak load
  - Document: pool sizing recommendations

### Performance Regression Gates (Target: 2026-09)

1. **Execute Wave-7 Full Suite:**
   - [~] bench_w7a_release_critical_signoff (RCS-01..08) (Target: 2026-09)
   - [~] bench_w7b_endurance_soak (SOK-01..08) (Target: 2026-09)
   - [~] bench_w7c_degradation_fault_recovery (DFR-01..08) (Target: 2026-09)
   - [~] bench_w7d_guardrails_variance_operability (GVO-01..08) (Target: 2026-09)

2. **Validate Gate Status:** (Target: 2026-09)
   - [~] GATE-W7-01: Read p99 ≤ 200µs ✓ (Target: 2026-09)
   - [~] GATE-W7-02: Write ≥ 80k ops/s ✓ (Target: 2026-09)
   - [~] GATE-W7-03: Range p99 ≤ 500µs ✓ (Target: 2026-09)
   - [~] GATE-W7-04: Batch p99 ≤ 5ms ✓ (Target: 2026-09)
   - [~] GATE-W7-05/06: Self-check counters ✓ (Target: 2026-09)

3. **Baseline Variance Report:** (Target: 2026-09)
   - [~] Use: benchmarks/wave7/report_variance_w7.py (Target: 2026-09)
   - [~] Measure: p50, p95, p99, max latencies (Target: 2026-09)
   - [~] Document: variance envelope and drift tolerance (Target: 2026-09)

### Repeatable Under-Load Results (Target: 2026-09)

1. **Endurance Benchmark Suite:** (Target: 2026-09)
   - [~] Duration: 8+ hour soak tests (Target: 2026-09)
   - [~] Workload: Mix of read/write/range/batch operations (Target: 2026-09)
   - [~] Load: Realistic production intensity (Target: 2026-09)

2. **Stability Measurements:** (Target: 2026-09)
   - [~] Track: p95/p99 latency over time (Target: 2026-09)
   - [~] Detect: performance drift or degradation (Target: 2026-09)
   - [~] Alert: significant variance (>10% change) (Target: 2026-09)

3. **Archive Results:** (Target: 2026-09)
   - [~] Save: benchmark data for release sign-off (Target: 2026-09)
   - [~] Document: latency/throughput envelopes (Target: 2026-09)
   - [~] Baseline: for regression detection (Target: 2026-09)

### Phase 2 Exit Criteria

- [~] Query plan-cache: implementation exists; 10%+ improvement remains gated (Target: 2026-09). Before claiming production completion, one canonical query planner must own `PlanCache`; schema/statistics mutations must invoke table invalidation synchronously or under an explicit generation fence. Add end-to-end reuse and post-mutation miss tests.
- [~] Cost-model: ✓ cardinality estimation validated, joins optimized (Target: 2026-09)
- [~] Cache-efficiency: ✓ hit rate improved, prefetching added (Target: 2026-09)
- [~] Resource pooling: ✓ consolidated, adaptive sizing functional (Target: 2026-09)
- [~] Wave 7 gates: ✓ all 6 PASS, no regressions (Target: 2026-09)
- [~] 130+ new unit/integration tests created and passing (Target: 2026-09)
- [~] Performance envelopes documented and baselined (Target: 2026-09)

### Deliverables

1. Query optimization implementations (plan-cache, cost-model, cache-efficiency, pooling)
2. 130+ focused tests (CACHE-01..20, OPT-01..30, POOL-01..20, E2E-QUERY-01..40)
3. Wave-7 baseline validation report
4. Performance envelope documentation
5. Updated src/query/ROADMAP.md with delivery status

### Notes

- Prioritize improvements with measurable Wave-7 gate validation
- No optimization without baseline measurement
- Document all performance tuning assumptions
- If gates regress, investigate and remediate before declaring phase complete

---

## Planned Features

### Wave 9 Block 3 Delivery (2026-08-26)

- [x] **W9-10**: 7 HIGH gaps closed — catch_all_swallow, memory_leak, null_dereference, todo_as_productionlogic, uncaught_exception, unchecked_result, string_concat_loop (Target: Q3 2026) ✅ COMPLETE
- [x] **W9-11**: AQL FunctionCall compat shim deprecation warning added; callers documented; **W10-C: compat shim removed** — no callers existed; canonical `SimilarityCall`/`ProximityCall` paths are sole active dispatch (Target: Q4 2026) ✅ COMPLETE
- [x] **W9-12**: Hybrid ANN+graph planner `planAnnGraphHybrid()` delivered in `tensor_aware_query_optimizer.cpp`; `AnnFrontdoor` + `IKnowledgeGraph::neighbours()` + RRF fusion; 500ms gate; 14 regression tests (Target: Q3 2026) ✅ COMPLETE

### Hybrid Retrieval Rollout Gates (issue #5468)
- [~] Phase A gate: fix 50% of return-value check gaps (340 → 170) in optimizer (Target: Q3 2026)
- [~] Phase A gate: fix 50% of exception-handling gaps (180 → 90) in optimizer (Target: Q3 2026)
- [x] Phase A ctest gate: `test_query_planner_fallback` with degraded-mode injection (tests/query/test_query_planner_fallback.cpp: degraded mode + query_planner_fallback_total check present)
- [x] Phase B gate: fix thread-safety gaps in parallel plan optimization (140 → 56) (COMPLETE 2026-08-08: QueryOptimizer per_query_cost_model_mutex_, advisor_cost_model_mutex_, adaptive_init_flag_ added; PlanCache stats atomics + deadline propagation wired; test_query_optimizer_thread_safety.cpp — 9 tests)
- [x] Phase B gate: hybrid planner (ANN + graph) enabled with single-shard scope (planAnnGraphHybrid delivered W9-12 2026-08-26)
- [x] Phase B gate: `query_planner_fallback_total` Prometheus metric wired (src/query/query_optimizer.cpp:177)
- [ ] Phase C gate: parallel optimization enabled after thread-safety gate passed (Target: Q3 2026+)

### Short-term (3-6 months)
- [x] Replace `makeNotImplemented()`/stub-backed process-mining AQL gaps with context-backed trace, pattern-match, and ideal-comparison execution in `src/query/functions/process_mining_functions.cpp` (Target: Q4 2026) — delivered 2026-08-31
- [x] Replace the three generic runtime-error paths in `src/query/functions/ethics_functions.cpp` (`ETHICS_GET_ARGUMENTS`, `ETHICS_FIND_SIMILAR_DILEMMAS`, `ETHICS_TRAVERSE_CHAIN`) with collection/graph/vector-backed execution over `FunctionContext` scanners (Target: Q4 2026) — delivered 2026-08-31
- [ ] **P1: Establish query-result cache ownership and production behavior** (Target: v2.5.0). `QueryCacheManager` constructs a basic or adaptive cache when enabled, but no production owner or `QueryEngine`/query-handler call site was found. The `HttpServer` cache-admin API owns a separate instance and does not prove query-result caching is active. Choose either an explicit library-only status or direct injection of one production-owned cache into query execution and the admin handler; keep query-plan caching distinct and do not add a pass-through accessor or service locator. Acceptance for a wired path: real host/query tests prove cold miss then hit, tenant separation, invalidation after a successful write, and admin clear/eviction changing the next query outcome; disabled/degraded and invalidation-failure behavior must remain explicit. Run the integration benchmark against the cache module's published gates and retain profile, test and benchmark evidence before claiming production readiness. See [cache architecture](../cache/ARCHITECTURE.md), [cache roadmap](../cache/ROADMAP.md), and [cache performance expectations](../cache/PERFORMANCE_EXPECTATIONS.md).
- [ ] **AQL Mutations:** complete production INSERT/UPDATE/REPLACE/REMOVE/UPSERT execution and atomic storage integration; parser and executor scaffolding alone are not production support (Target: v2.5.0; see P0 acceptance above).
- [ ] Harden optimizer decision quality under skewed statistics and changing workloads (Target: Q4 2026)
- [ ] Expand federated query failure handling with deterministic partial-result policies (Target: Q4 2026)
- [ ] Strengthen query resource-limit enforcement diagnostics and operator-facing observability (Target: Q4 2026)

### Mid-term (6-12 months)
- [ ] Advance approximate query processing from baseline implementations to production-suitable coverage (Target: Q1 2027)
- [ ] Extend ML-assisted optimization with strict fallback guarantees and reproducibility checks (Target: Q1 2027)
- [ ] Expand continuous-query backpressure and persistence hardening for long-lived subscriptions (Target: Q1 2027)

## Implementation Phases

### Phase 1: Safety and Access Hardening
- [ ] Keep parser/translation safety checks complete for edge-case query inputs (Target: Q3 2026)
- [ ] **QRY-AUTH-01: Define consistent QueryEngine collection-check semantics** (Target: Q1 2027). `setCollectionAccessChecker()` is optional, and the engine contains checks at several execution boundaries; callers that omit it receive no collection decision from QueryEngine. Inventory every public execution entry point, including structured, AQL, fallback, full-text, join, and request-aware paths, and prove that an installed checker runs before storage/index reads. Preserve trusted caller identity through nested LET/function evaluation and avoid shared mutable identity between requests. Test allow/deny behavior per execution family, zero backend reads on denial, and concurrent request isolation. The built-in gRPC adapter now applies exact server-policy grants before provider execution and restricts its AQL RPCs to a single statically enumerable `FOR var IN collection RETURN var` form; this transport-specific gate does not install a shared checker or complete the QueryEngine contract. Unsupported AQL forms fail before execution, and global-index vector/hybrid paths remain unavailable until a truly collection-bounded candidate mechanism exists. Existing RAG provider cases cover configured relational/vector/graph denials but do not establish HTTP or MCP caller wiring; coordinate those consumers with [SVR-QUERY-AUTH-01](../server/ROADMAP.md#in-progress).

### Phase 2: Optimizer and Planning Hardening
- [ ] Improve plan-selection robustness under stale or partial statistics (Target: Q4 2026)
- [ ] Add deterministic regression packs for rewrite, cost, and adaptive plan switches (Target: Q4 2026)
- [ ] sequence optimizer/cache hardening ahead of broader runtime and federation work in the current execution block (Target: Q3 2026)

### Phase 3: Federation and Distributed Query Hardening
- [ ] Expand cross-cluster/federated timeout and retry envelopes with bounded memory behavior (Target: Q4 2026)
- [ ] Validate shard routing and partial-failure semantics under fault-injection (Target: Q4 2026)

### Phase 4: Runtime and Performance Hardening
- [ ] Re-baseline vectorized execution performance and memory envelopes on representative datasets (Target: Q1 2027)
- [ ] Tighten JIT fallback and equivalence checks for hot-query compilation paths (Target: Q1 2027)

### Phase 5: Documentation and Release Readiness
- [x] Keep query docs source-aligned with explicit sourcecode verification evidence per update cycle (Target: ongoing)
- [x] Keep completed roadmap items exclusively in changelog (Target: ongoing)

## Production Readiness Checklist
- Status: Tracking in progress
- Nachweise: query focused tests, federation tests, optimizer tests, performance suites
- Hinweis: Abgeschlossene Arbeit wird ausschliesslich in CHANGELOG dokumentiert.

## Known Issues and Limitations
- Some long-horizon performance guarantees for federation/vectorized paths still require broader benchmark evidence.
- Advanced approximate/ML optimizer paths need additional production hardening and fallback verification.
- Continuous-query scale and backpressure behavior needs further validation under sustained load.

## Breaking Changes
- Query public APIs and language compatibility paths remain additive-first in active major lines.
- Any future behavioral change requiring client migration must be versioned and documented in changelog/migration notes.

## Release Roadmap — v2.5.0 Near-term and v3.0.0 Strategic (Issue #7444)

This is a planning proposal, not a release commitment. Root release/version authority remains [`../../ROADMAP.md`](../../ROADMAP.md) and [`../../RELEASE_STRATEGY.md`](../../RELEASE_STRATEGY.md); v2.5.0 is the upcoming minor line there. No release date is inferred here. Planning windows are relative to approval, and owner assignment, milestone timing, and scope approval remain open.

The P-labels below are proposed relative priorities for release readiness, not approved commitments or capacity assignments. Within each release line, P1 precedes P2; the v2.5.0 work is near-term and the v3.0.0 work is strategic.

### Maturity assessment and evidence boundary

- **Assessment:** Query has substantial implemented breadth across parsing, planning/optimization, execution coordination, limits/cancellation, and optional federation. It is not evidence that every path is production-validated: optimizer quality under changing distributions, bounded failure behavior, and representative end-to-end performance remain material gaps. This roadmap does not assign a new maturity score.
- **Ownership boundary:** [`ARCHITECTURE.md`](ARCHITECTURE.md) defines query as owning parsing/planning/execution coordination, not storage/index implementation or network ingress. The work below stays within that boundary.
- **Source evidence:** [`../../include/query/optimizer_cost_model.h`](../../include/query/optimizer_cost_model.h) exposes scan/join/selectivity estimates and table/column/index statistics, including stale-state information. [`../../include/query/query_resource_limits.h`](../../include/query/query_resource_limits.h) has row, memory, and timeout limits; [`../../include/query/query_federation.h`](../../include/query/query_federation.h) defines shard fan-out, result-byte, and timeout defaults.
- **Test evidence:** [`../../tests/query/CMakeLists.txt`](../../tests/query/CMakeLists.txt) registers focused core tests including `QueryEngine` with `release_critical` labeling and selected query test modules. Source coverage includes parser edge cases, [`../../tests/query/test_query_resource_limits.cpp`](../../tests/query/test_query_resource_limits.cpp), [`../../tests/query/test_query_cancellation.cpp`](../../tests/query/test_query_cancellation.cpp), optimizer statistics/thread-safety, [`../../tests/query/test_query_jit_equivalence.cpp`](../../tests/query/test_query_jit_equivalence.cpp), federation hardness/routing, and continuous-query hardening. Presence and registration do **not** prove the current CI/runtime result; require run artifacts before calling a gate passed.
- **Request-aware AQL slice (2026-11-17):** `executeAql(..., RequestContext, StopReason*)` routes conjunctive AQL through the request-aware `QueryEngine::executeAndEntitiesWithFallback` path; `executeAqlCancellable()` supplies its registered cancellation token. Spatial JOIN geometry collection uses request-aware full scans and polls during geometry conversion; its iterator polls during candidate traversal. Stop errors distinguish cancellation from deadline expiry and discard rows. Phrase/fuzzy queries, R-tree construction/candidate lookup, individual geometry-distance calculations, and other specialized operations remain non-interruptible. Focused source tests were added but are not yet build/run evidence.
- **Benchmark evidence and limitation:** [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) records QG-1..4 and generic NG targets, while representative-hardware p95/p99 refresh remains outstanding. [`../../benchmarks/query/bench_query_dedicated_gates.cpp`](../../benchmarks/query/bench_query_dedicated_gates.cpp) explicitly uses in-process parser/planner/executor stubs: it is harness evidence, **not real-engine performance evidence**. [`../../benchmarks/query/bench_query_limit_scaling.cpp`](../../benchmarks/query/bench_query_limit_scaling.cpp) invokes `VectorizedExecutionEngine` with a synthetic row source; it is useful for that scoped limit-scaling path, not a production storage/backend workload.

| Research dimension | Repository evidence | Remaining gap / planned response |
|---|---|---|
| Performance / scalability | [`ARCHITECTURE.md`](ARCHITECTURE.md) and [`FEATURES.md`](FEATURES.md) document multi-model query/execution paths; the [cost-model interfaces](../../include/query/optimizer_cost_model.h) cover estimates and stale statistics. The dedicated gate uses stubs; limit-scaling uses a synthetic source. | Representative-hardware refresh remains open. Wave 2.5-B adds reproducible, non-stub measurements; Wave 3.0-A evaluates adaptive plans against fixed baselines. |
| Application scenarios / usability | The same module docs describe document, graph, vector, geospatial, and timeseries paths and the query flow. | Repository documentation is not validation of representative user/application scenarios. Wave 2.5-B defines workload cases; Wave 3.0-B covers sustained and federated operation and completion semantics. |
| Security / resilience | [Resource-limit](../../include/query/query_resource_limits.h), [cancellation](../../include/query/query_canceller.h), and [federation](../../include/query/query_federation.h) interfaces expose controls; focused tests exist and are selectively registered in [`tests/query/CMakeLists.txt`](../../tests/query/CMakeLists.txt). | End-to-end bounds, input-boundary review, and deterministic failure evidence remain to be established. Wave 2.5-A closes focused safety gaps; Wave 3.0-B addresses slow, failed, and recovering peers. |
| Governance / compliance / maintainability | [`ARCHITECTURE.md`](ARCHITECTURE.md) states ownership boundaries; test registration includes selected focused suites, including `QueryEngine` labeled `release_critical`. | Registration is not a CI result or compliance finding. Wave 2.5-A records focused safety evidence and input-boundary review; Wave 3.0-B reviews module boundaries and migration compatibility. |
| Architecture / operational maturity | The documented module boundary excludes storage/index ownership and network ingress; query execution and federation are represented by module docs and interfaces. Research cited below is context only and does not validate ThemisDB. | Sustained-run behavior and representative operational evidence remain open. Wave 3.0-A retains guarded planning fallback; Wave 3.0-B covers sustained/federated behavior, metrics, and representative-duration evidence. |

### Research grounding (context, not ThemisDB validation)

- Leis et al., [“How Good Are Query Optimizers, Really?” (VLDB 2016)](https://www.vldb.org/pvldb/vol9/p204-leis.pdf), motivates measuring optimizer plan quality against execution outcomes rather than assuming cost-model estimates imply good plans. Its benchmark systems, operators, and workloads are not ThemisDB evidence.
- Mu et al., [“Systematic Evaluation of Plan-based Adaptive Query Processing” (arXiv:2511.16455)](https://arxiv.org/abs/2511.16455), is a recent reference for evaluating adaptive, plan-based query processing systematically. Its evaluated designs and experimental conditions do not establish which adaptation policy is best for ThemisDB.
- Begoli et al., [Apache Calcite (SIGMOD 2018)](https://arxiv.org/abs/1802.10233), describes an extensible query-processing framework; its modularity is useful design context, not a performance result or a requirement to adopt Calcite.
- The [official TPC-H benchmark overview](https://www.tpc.org/tpch/) is a reference for standardized decision-support workload evaluation. Any use here must state dataset, query set, scale, and execution conditions; no TPC-H compliance or result is claimed.
- The [OWASP SQL Injection Prevention Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/SQL_Injection_Prevention_Cheat_Sheet.html) provides defensive guidance for untrusted query inputs and parameterization. It is not proof of ThemisDB injection resistance, and applicability must be checked per frontend/API rather than assuming SQL semantics for AQL.
- The 2024 [reproducibility article](https://link.springer.com/article/10.1007/s10586-024-04533-0) is general context for reproducible computational evaluation. It does not validate any ThemisDB experiment; record environment, inputs, repetitions, and raw results for our own claims.

These references motivate hypotheses and evaluation discipline only. Results from other database systems, query languages, workloads, and hardware must not be presented as validated ThemisDB outcomes.

### v2.5.0 — near-term release hardening

Scope: close bounded-safety and evidence gaps without broad query-language or public-API redesign. Target is v2.5.0; schedule and accountable owners require maintainer/release-manager approval. Planning effort is an estimate, not committed capacity.

#### Wave 2.5-A — safety and deterministic behavior (P1 — highest v2.5.0 release-readiness priority)

- **Goal:** Demonstrate predictable resource, cancellation, and federated failure behavior on focused query paths before expanding performance claims.
- **Concrete tasks:**
  - [ ] Audit execute entry points against row/memory/timeout enforcement; close any uncovered paths and add boundary regressions for configured limits (Target: v2.5.0).
  - [ ] Run and, where needed, extend parser edge-case and cancellation tests; require evidence for malformed input, cancellation, and timeout outcomes (Target: v2.5.0).
  - [ ] Exercise federation fan-out/result-byte/timeout bounds and define deterministic partial-failure outcomes; document any deliberately unsupported retry/partial-result behavior (Target: v2.5.0).
  - [ ] Review external-query input boundaries against OWASP guidance, without treating that guidance as a substitute for frontend-specific tests (Target: v2.5.0).
- **Dependencies:** Existing APIs and focused tests above; CI/build availability; shard-router and executor test doubles for failure injection. Any storage or ingress change must be owned and reviewed by its canonical module.
- **Risks / trade-offs:** Enforcing limits consistently can change behavior for callers relying on effectively unbounded execution; retries/partial results can amplify load or obscure incomplete answers. Prefer explicit defaults and compatibility review over silent semantic changes.
- **Effort estimate:** 2–4 engineering-weeks, excluding cross-module changes and release sign-off.
- **Measurable success metrics:** All focused safety tests registered for the intended profile and passing in recorded CI runs; boundary cases cover below/at/above each configured limit; timeout/cancel completes within the test’s bounded deadline; federation tests assert fan-out and result-byte ceilings and explicit failure outcomes. No claim of zero security defects without a scoped review.
- **Validation strategy:** Build/run the focused registered tests on `develop`, record CI identifiers and failures, then rerun the `release_critical` profile. Use fault injection for timeout, cancellation, and peer failure; inspect results for truncation/partial-success ambiguity. Do not infer pass status from source presence.

#### Wave 2.5-B — optimizer and performance evidence (P2 — next v2.5.0 release-readiness priority)

- **Goal:** Replace proxy/stub performance assertions with repeatable, representative engine-path measurements and regression evidence.
- **Concrete tasks:**
  - [ ] Add or designate a non-stub parse/plan/execute benchmark path and clearly label mocks, synthetic sources, and real backends in reports (Target: v2.5.0).
  - [ ] Build a reproducible workload pack spanning simple filters, joins, pagination, skew/statistics drift, and vectorized limit scaling; document data generation, warm-up, repetitions, and environment (Target: v2.5.0).
  - [ ] Compare estimated versus observed cardinalities and plan outcomes under fresh, missing, stale, and skewed statistics; retain stable fallback behavior where evidence is insufficient (Target: v2.5.0).
  - [ ] Refresh QG-1..4 and p95/p99 baselines on agreed representative hardware; report variance and regressions against the prior comparable baseline (Target: v2.5.0).
- **Dependencies:** Wave 2.5-A safety gate; benchmark-capable build/runner; representative hardware and dataset; release owner approval of workload and baseline policy.
- **Risks / trade-offs:** Hardware, cache state, and workload drift can make comparisons misleading; more statistics/adaptation may increase planning latency or memory. Preserve raw runs and disclose environment rather than tuning to one score.
- **Effort estimate:** 2–5 engineering-weeks, plus runner/hardware scheduling and repeated measurement time.
- **Measurable success metrics:** 100% of reported cases identify engine/stub status, dataset, hardware, and run configuration; QG-1..4 have repeatable measured outcomes or an explicitly tracked blocked/proxy status; p95/p99 refresh is attached to representative-hardware runs; regression is reported against the existing QG-4 policy (<=8%) without silently redefining gates.
- **Validation strategy:** Run repeated benchmark trials on the same recorded environment and compare distributions, not one-off best values. Review variance and raw artifacts; separately verify `bench_query_limit_scaling.cpp` as vectorized-engine/synthetic-source evidence. TPC-H may inform workload design only if its actual inputs/protocol are identified; do not claim official benchmark compliance absent that process.

### v3.0.0 — strategic query evolution

Scope: major-line opportunities that require measured safety/quality gains and explicit compatibility review; not a promise to ship every candidate. Any public language/API change needs versioned migration documentation. Sequencing and release date remain unapproved.

#### Wave 3.0-A — adaptive planning with guarded fallback (P1 — first v3.0.0 priority)

- **Goal:** Improve plan robustness across changing and skewed workloads while preserving explainable, bounded fallback behavior.
- **Concrete tasks:**
  - [ ] Define a workload-backed evaluation matrix for cardinality-estimation error, stale-statistics detection, plan quality, and planning overhead; publish reproducible cases and thresholds (Target: v3.0.0).
  - [ ] Evaluate adaptive re-optimization triggers against fixed-plan baselines; require deterministic fallback when statistics or runtime signals are missing or unreliable (Target: v3.0.0).
  - [ ] Extend semantic-equivalence and concurrency tests for rewrites, adaptive plan switches, and JIT/interpreter execution; make any unsupported operator/path explicit (Target: v3.0.0).
  - [ ] Promote only optimizations that improve pre-agreed workload metrics without violating correctness, resource budgets, or planning-latency limits (Target: v3.0.0).
- **Dependencies:** Wave 2.5-B reproducible baselines; optimizer/runtime instrumentation; maintainers approve metric definitions and compatibility policy.
- **Risks / trade-offs:** Adaptive decisions can cause plan instability, nondeterminism, planning overhead, or regressions on workloads unlike the evaluation set. Guard with bounded retries, observable decisions, and opt-out/fallback policy where appropriate.
- **Effort estimate:** 4–8 engineering-weeks for evaluation and implementation, with additional workload-specific tuning subject to evidence.
- **Measurable success metrics:** Every accepted adaptive path has a deterministic fallback and equivalence regression; evaluation reports estimate error and planning/execution latency for each workload class; improvement threshold is agreed before tuning and no correctness/resource gate regresses.
- **Validation strategy:** Compare adaptive and fixed plans on identical data and environment, include skew/drift and missing-statistics cases, repeat trials, and retain raw traces. Independent reproduction/review is required before generalizing findings; research results are not a substitute.

#### Wave 3.0-B — sustained and federated query operability (P2 — after v3.0-A)

- **Goal:** Extend safe long-running and distributed query operation only where boundedness and user-visible completion semantics can be demonstrated.
- **Concrete tasks:**
  - [ ] Specify and test federation cancellation, deadlines, bounded result accumulation, and partial-result/error contracts under slow, failed, and recovering peers (Target: v3.0.0).
  - [ ] Validate continuous-query backpressure, queue/memory bounds, and recovery behavior under sustained and burst workloads; document persistence guarantees separately from query-module ownership (Target: v3.0.0).
  - [ ] Add representative-duration federation/continuous-query benchmarks and operational metrics, separating synthetic test sources from production-backed runs (Target: v3.0.0).
  - [ ] Review any proposed API or language changes for major-version compatibility and update canonical migration/release documents before adoption (Target: v3.0.0).
- **Dependencies:** Wave 2.5-A bounded-failure evidence; federation/router test environments; continuous-query stream and persistence owners; observability support.
- **Risks / trade-offs:** Backpressure and stricter bounds may reduce throughput or expose previously hidden partial results; retries and long retention increase resource cost. Persistence and network-ingress guarantees belong to their respective modules.
- **Effort estimate:** 4–8 engineering-weeks, excluding cross-module persistence/ingress work and sustained-run wall time.
- **Measurable success metrics:** Fault matrix covers slow/failing/recovering peers and asserts bounded fan-out/result bytes/deadline; sustained tests report memory/queue high-water marks and no unbounded growth; completion or partial-failure status is unambiguous in every tested case; release-critical tests remain green.
- **Validation strategy:** Execute focused fault-injection tests plus sustained runs with recorded configuration, artifacts, and resource samples; repeat on agreed representative hardware for performance claims. Review module boundaries and migration compatibility before release sign-off.

### Implementation-phase mapping

The phase tasks below map the existing wave work to the repository implementation phases; they do not add scope beyond those wave tasks.

#### Phase 1 — Design/API contract

- [ ] Define the workload-backed evaluation matrix, measures, and thresholds for cardinality error, plan quality, and planning overhead (Wave 3.0-A; Target: v3.0.0).
- [ ] Specify federation cancellation, deadlines, bounded result accumulation, and partial-result/error contracts, and review proposed API or language changes for major-version compatibility (Wave 3.0-B; Target: v3.0.0).

#### Phase 2 — Core implementation

- [ ] Close uncovered execute paths for row, memory, and timeout enforcement (Wave 2.5-A; Target: v2.5.0).
- [ ] Implement adaptive re-optimization only for evaluation-backed triggers, retaining the fixed-plan fallback (Wave 3.0-A; Target: v3.0.0).
- [ ] Validate continuous-query backpressure, queue/memory bounds, and recovery behavior under sustained and burst workloads (Wave 3.0-B; Target: v3.0.0).

#### Phase 3 — Error handling & edge cases

- [ ] Define deterministic federation partial-failure outcomes and exercise fan-out, result-byte, and timeout bounds (Wave 2.5-A; Target: v2.5.0).
- [ ] Add deterministic adaptive-plan fallback for missing or unreliable statistics and cover slow, failed, and recovering federation peers (Waves 3.0-A and 3.0-B; Target: v3.0.0).

#### Phase 4 — Tests

- [ ] Run and extend parser edge-case and cancellation tests for malformed input, cancellation, and timeout outcomes (Wave 2.5-A; Target: v2.5.0).
- [ ] Extend semantic-equivalence and concurrency tests for rewrites, adaptive plan switches, and JIT/interpreter execution (Wave 3.0-A; Target: v3.0.0).
- [ ] Test federation fault cases and sustained continuous-query behavior, including bounded resources and unambiguous completion/failure (Wave 3.0-B; Target: v3.0.0).

#### Phase 5 — Performance/hardening

- [ ] Add or designate a non-stub parse/plan/execute benchmark path and build the reproducible workload pack (Wave 2.5-B; Target: v2.5.0).
- [ ] Refresh QG-1..4 and p95/p99 baselines on agreed representative hardware, reporting variance and comparable regressions (Wave 2.5-B; Target: v2.5.0).
- [ ] Compare adaptive and fixed plans on identical data, including skew, drift, and missing-statistics cases (Wave 3.0-A; Target: v3.0.0).
- [ ] Add representative-duration federation/continuous-query benchmarks and operational metrics, separating synthetic sources from production-backed runs (Wave 3.0-B; Target: v3.0.0).

#### Phase 6 — Documentation & acceptance

- [ ] Document deliberately unsupported retry/partial-result behavior and record focused safety-test CI evidence against the wave success metrics (Wave 2.5-A; Target: v2.5.0).
- [ ] Record benchmark environment, run configuration, variance, and raw artifacts; assess QG-1..4 and p95/p99 outcomes against the existing policy (Wave 2.5-B; Target: v2.5.0).
- [ ] Publish reproducible adaptive-planning evaluation results and retain traces for independent review before generalizing findings (Wave 3.0-A; Target: v3.0.0).
- [ ] Update canonical migration/release documents for any adopted API or language changes, and review module boundaries before release sign-off (Wave 3.0-B; Target: v3.0.0).

### Assumptions and open gaps

- Planning targets name release lines, not dates. Maintainers must approve ownership, capacity, milestone windows, acceptance thresholds, and whether each wave belongs in the corresponding release.
- Existing source/tests are evidence of implementation and intended coverage only. No tests, benchmarks, security review, or TPC-H runs were executed for this roadmap update; runtime/CI status must be attached by the owning implementation work.
- Representative hardware, production-like datasets, baseline artifacts, and a reproducible real-engine parse/plan/execute benchmark remain open evidence needs. The dedicated stub benchmark is not an acceptable substitute.
- Public API compatibility, federation partial-result semantics, cross-module dependencies, and the precise v3.0.0 feature boundary require design/owner review before implementation commitments.
- Query receives storage/index and ingress dependencies; this plan does not assign query ownership for persistence, index maintenance, or network admission.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `query`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module — `tests/query/test_query_highcardinality_stress.cpp` (HighCardinalityQueryParsing, ConcurrentPlannerStress, ComplexJoinQueryStress) delivered; `docs/operability/RUNBOOK_QUERY_ENGINE.md` (5 scenarios: PlannerOOM, ExecutorDeadlock, PlanCacheCorruption, SlowQuery, JoinExplosion) delivered (Delivered: 2026-09-16)
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths — `tests/integration/test_query_engine_soak.cpp` (QuerySoak_ParsePlanExecuteThroughput ≥2000 q/s, QuerySoak_PlannerStability, QuerySoak_ConcurrentExecutionReliability) delivered (Delivered: 2026-09-16)
- [x] Ensure runbook coverage for operator-critical scenarios in this module — `docs/operability/RUNBOOK_QUERY_ENGINE.md` with 5 incident classes and log patterns (Delivered: 2026-09-16)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [x] This module's distributed/acceleration paths fail closed — existing error handling confirmed; `[QUERY:PlannerOOM]`, `[QUERY:ExecutorDeadlock]`, `[QUERY:JoinExplosion]` runbook paths documented (Delivered: 2026-09-16)
- [ ] Benchmark-backed p95/p99 baselines on representative hardware — open; `benchmarks/query/bench_query_dedicated_gates.cpp` (QE-BM-01..04) uses in-process stubs and is not engine-performance evidence. Refresh with a real-engine path (Target: Q1 2027)
- [x] Operator-critical paths have diagnostics, alerts, and runbooks — `docs/operability/RUNBOOK_QUERY_ENGINE.md` with 5 scenarios, log patterns, and remediation tables (Delivered: 2026-09-16)
