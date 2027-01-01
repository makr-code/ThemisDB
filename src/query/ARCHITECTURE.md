---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-18"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent; OpenAI assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "README.md"
  - "API.md"
  - "../../include/query/aql_parser.h"
  - "../../include/query/aql_runner.h"
  - "../../include/query/query_engine.h"
  - "../../include/query/query_optimizer.h"
  - "../../include/query/query_cache_manager.h"
  - "../../include/query/request_context.h"
  - "../../include/query/query_resource_limits.h"
  - "../../include/query/mutation_execution_plan.h"
  - "../../include/query/mutation_executor.h"
  - "../../include/query/mutation_transaction.h"
  - "../../include/query/sql_parser.h"
  - "../../include/query/relational_sql_executor.h"
  - "../../src/query/sql_parser.cpp"
  - "../../src/query/relational_sql_executor.cpp"
  - "../../include/core/query_engine_builder.h"
  - "../index/ROADMAP.md"
  - "../storage/ROADMAP.md"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/index/secondary_index.h"
  - "../index/secondary_index.cpp"
  - "../storage/rocksdb_wrapper.cpp"
  - "../server/query_api_handler.cpp"
  - "../server/mcp_server.cpp"
  - "../server/rpc/rpc_service_impl.cpp"
  - "aql_runner.cpp"
  - "aql_parser.cpp"
  - "aql_translator.cpp"
  - "aql_mutation_translator.cpp"
  - "mutation_executor.cpp"
  - "query_engine.cpp"
  - "query_cache_manager.cpp"
  - "../cache/ARCHITECTURE.md"
  - "../server/http_server.cpp"
  - "../../tests/query/CMakeLists.txt"
  - "../../tests/query/test_query_cache_manager.cpp"
  - "query_federation.cpp"
  - "continuous_query_engine.cpp"
  - "parallel_executor.cpp"
  - "query_canceller.cpp"
  - "../../tests/test_hybrid_queries.cpp"
  - "../../tests/query/test_query_engine_di.cpp"
  - "../server/query_api_handler.cpp"
  - "../index/graph_index.cpp"
  - "../../tests/query/CMakeLists.txt"
Related_Issue: "#7167 (closes #7091)"
Related_Milestone: "DOC-WEEKLY-2026-W47"
---

Exact model backend not verifiable from final document text alone.

# Query Module Architecture

## Scope, boundaries, and ownership

`src/query/` owns AQL parsing, translation, planning/optimization, execution coordination, query functions, result handling, caching, and query-side federation. `QueryEngine` exposes both interface-injected and concrete RocksDB/index constructors; not every execution path is implemented solely through the injected interfaces. It does not own their persistence or index implementations. Network request admission is outside this module.

The relational-SQL boundary is an opt-in PostgreSQL compatibility adapter,
independent of the AQL mutation prototype and not a replacement for AQL.
`SQLParser` owns the bounded SQL AST and `RelationalSqlExecutor` persists
PostgreSQL-style schema metadata and executes provider-backed DDL/DML/SELECT.
It retains host-owned storage, secondary-index and canonical
`TransactionManager` providers. Autocommit DML and explicit multi-statement
sessions use manager-owned RocksDB transactions plus `SecondaryIndexManager`;
transaction-visible scans merge the transaction's snapshot with staged writes
and track conservative table-prefix predicate ranges for `SERIALIZABLE`.
Because those predicate ranges do not implement complete SSI, the compatibility
executor serializes explicit SERIALIZABLE admission: only one such transaction
may be active, and an overlapping BEGIN is rejected. This does not change the
canonical manager's isolation implementation or AQL's ownership of the
non-PostgreSQL query surface.
The PostgreSQL listener owns only protocol/session state; no transport-local
translator or transaction engine is retained. DDL uses ordered publication
rather than a combined schema/index transaction and is rejected inside an
explicit transaction. CREATE TABLE schema metadata is last, after all
constraint indexes; CREATE INDEX schema metadata follows physical creation.
An interrupted CREATE INDEX can be retried through the same DDL, but callers
must not infer crash-atomicity from successful synchronous cleanup.

The provider owns PostgreSQL parameter typing for this bounded slice. Zero or
omitted OIDs are inferred from INSERT targets, UPDATE targets and expression
column/operator context before raw text conversion. PostgreSQL Describe(S)
therefore consumes the same provider inference as Bind. Multi-row UPDATE
foreign-key validation is performed against an assembled final table row set;
incoming child checks remain part of the pre-commit gate.
The listener converts protocol binary values for the admitted JDBC OIDs to
the provider's canonical typed text boundary and applies portal result formats
only while serializing `DataRow`; no SQL translation or persistence state is
introduced in the transport. AQL remains the canonical query architecture.

## Provider / consumer boundary

**Current:** [`executeAql`](../../include/query/aql_runner.h) and
[`QueryEngine`](../../include/query/query_engine.h) provide query operations;
the GraphQL AQL resolver and HTTP `QueryApiHandler` are consumers. The HTTP
handler builds a concrete `QueryEngine` from its `RocksDBWrapper` and
`SecondaryIndexManager`; the engine's relational execution then uses its
concrete RocksDB/index dependencies rather than a universal injected storage
interface. The engine consumes storage and indexes via concrete references or
injected interfaces, depending on its constructor and execution path. Callers
must respect collaborator lifetimes; the cancellation, partial-result and
backend-error limitations below are not equivalent to successful empty
results. [`tests/query`](../../tests/query/) contains focused registrations,
not proof they passed in this worktree.

The local MCP AQL tool is another direct consumer: `McpServer::attachDatabase()`
creates a `QueryEngine` with its own `SecondaryIndexManager` over the attached
`RocksDBWrapper`, and the tool calls `executeAql()` on that engine. The HTTP
and MCP manager objects are separate; their wrapper-owned index metadata cache
and persisted index state are shared. HTTP equality predicates can reach
`SecondaryIndexManager::scanKeysEqual()`. RPC `query`, `search` and
`paginated_query` in `ThemisRPCService` are not `QueryEngine` consumers: they
iterate collection keys and apply filters directly. An AQL-only helper request
currently returns a success-shaped empty result with a note. No production
host registration/call site was found for this helper. The separate gRPC
`ThemisDBGrpcService` is registered by `main_server`, but the default host
construction supplies no `IQueryEngine`, so AQL methods return `UNIMPLEMENTED`.
See the [server API contract](../server/API.md#index-ddl-provider-boundary-across-transports).

HTTP `QueryApiHandler` creates local `QueryEngine` instances for structured
and AQL queries without installing `setCollectionAccessChecker()`. The
handler separately calls `requireTenantAndCollectionAccess()` for the
structured table or each parsed AQL `FOR` collection before execution; the
route's `data:read` scope alone is not the resource authorization. Direct
`QueryEngine` consumers do not inherit that handler check. HTTP RAG retrieval
uses a separate resource-bound path and installs a matching checker.

The authenticated HTTP AQL single-`FOR` `LET` path can additionally receive an
`AUTOML_PREDICT(model_id, immutable_version, numeric_features_object)` provider
as an argument to that request's `executeJoin()` call. The provider is copied
into the per-evaluation `FunctionContext`; it is not stored on `QueryEngine` or
in the global function registry. The server authorizes
`analytics:artifacts:read` and resolves the tenant from the verified token
before enabling the provider. It reads only the exact `automl` artifact
identity through `ModelArtifactStore`, then deserializes the store-verified
bytes and calls `AutoMLModel::predictOneStrict()`, checking the exact raw
feature set and finite preprocessing of that model. Duplicate LET object
literal keys are rejected in this HTTP path. HTTP queries must use literal
model/version strings and can pin only one identity; the verified model is
retained only for that request. The query function has no ambient auth, tenant
argument, latest-version fallback, or write operation. This capability is
specific to the authenticated HTTP route; MCP is explicitly not wired to it.
The HTTP route requires a nonzero configured full-scan entry budget, and the
single-FOR join scan enforces that budget before evaluating per-row LETs.
Inference LET failures discard the query's full result set instead of
silently skipping the affected row.

The HTTP-hosted MCP dispatcher carries the authenticated principal for
operation-guard and approval handling, but `McpServer::attachDatabase()` does
not install `QueryEngine::setCollectionAccessChecker()`. The checker is
optional in the engine's execution paths; therefore MCP's global ingress
authorization does not establish per-collection authorization for AQL or
transpiled SQL/Cypher. See the [server API contract](../server/API.md#public-surfaces).

The separately registered `cross_domain_read` MCP operation is not a QueryEngine
fallback. `CrossDomainReadOperation` accepts middleware-issued principal,
tenant and credential identity, one collection, and one primary key. It retains
one canonical RocksDB committed snapshot for the exact relational row, the host
registry's exact scoped-vector binding, and the authorized bounded graph
traversal with hydrated node documents. The same snapshot sequence is therefore
visible to every domain. Authorization is revalidated before publication; it
is not used as a substitute for snapshot consistency. If snapshot creation or
any provider read fails, no value is published. No client owner or tenant,
global vector manager, alternate graph scope, or partial-domain result is
admitted.

**Target:** A transport may consume an explicitly approved query capability
without calling another transport or bypassing resource/access controls.
See [ROADMAP.md](ROADMAP.md) and the
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

For AQL `FULLTEXT()`, `AQLTranslator` produces a `PredicateFulltext` and
`QueryEngine` calls the concrete `SecondaryIndexManager` scoring API. The
request-aware AQL execution path passes its request context to the bounded
overload; this is a direct index dependency, not a call through
`src/search/HybridSearch`. Index lifecycle, ranking and scalar-read limits are
owned by the [index module](../index/ARCHITECTURE.md#full-text-lifecycle-and-consumer-boundary);
the HTTP AQL ingress and its table-resource authorization remain server-owned.

## Components and public interfaces

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Parser and AST | [`AQLParser`](../../include/query/aql_parser.h), [`AQLParserService`](../../include/query/aql_parser_service.h) | Parse AQL into query/AST structures and report syntax or scope errors. |
| Dispatch and translation | [`executeAql`](../../include/query/aql_runner.h), [`AQLTranslator`](../../include/query/aql_translator.h) | Translate a parsed request and dispatch supported query or mutation work to an engine. |
| Planner and execution | [`QueryOptimizer`](../../include/query/query_optimizer.h), [`QueryEngine`](../../include/query/query_engine.h) | Estimate/reorder predicates and execute query operations using injected interfaces or concrete backend dependencies, depending on construction and path. |
| Runtime/result controls | [`QueryCancellationToken`](../../include/query/query_canceller.h), [`ResultIterator`](../../include/query/result_stream.h), [`QueryResourceLimits`](../../include/query/query_resource_limits.h) | Expose cancellation, result iteration, and caller-configured resource bounds. |
| Caches and federation | [`QueryCache`](../../include/query/query_cache.h), [`QueryFederation`](../../include/query/query_federation.h) | Cache eligible query work and route federated work through the shard-router interface. |

These are representative interfaces, not an exhaustive listing of query functions and specialized operators.

### Query-result cache provider / consumer boundary

`QueryCacheManager` composes `QueryCache` or `AdaptiveQueryCache` when its
configuration enables caching, but no production construction or query
execution call site for the manager was found in the inspected source. The
query-local manager test is discovered by the `test_query_*.cpp` auto-focused
registration in `tests/query/CMakeLists.txt`; registration and unit behavior
do not establish production wiring. The `HttpServer` cache-admin handler owns
a separate adaptive instance, so its routes cannot be treated as controls for
query results. Query plan-cache work is a distinct path and is not evidence
that result caching is active. The query and cache roadmaps track the ownership,
injection, tenant and invalidation decision.

The internal RAG materialization bridge resolves only typed ContentManager
`content_chunk` references: it reads the exact `chunk:<id>` RocksDB key and
verifies both stored chunk ID and owning `content_id`. It does not scan source
keys, infer locators, or provide general access to arbitrary storage keys.
`RAGProvider` also rejects a source-version mismatch when the vector record
supplies a version.

## Data flow

1. AQL input is parsed into query structures; SQL/SPARQL/Cypher/Gremlin compatibility parsers are separate frontends where enabled.
2. The runner translates and compiles the request, applies planning/optimization, and passes executable work to `QueryEngine`.
3. Execution consults storage/index dependencies and registered functions; runner/runtime paths also carry access-control, limits, and cancellation hooks.
4. Results are returned as JSON or through result-stream abstractions. Cache and federation paths are optional parts of this flow, not mandatory stages for every query.

The flow is visible in [`aql_runner.cpp`](aql_runner.cpp), [`query_engine.cpp`](query_engine.cpp), and [`query_federation.cpp`](query_federation.cpp).

### Construction and provider wiring

An interface-constructed `QueryEngine` records an `interface_mode_` execution
contract. In that mode collection scans, primary-key reads, equality index
lookups and entity hydration use only `IStorageEngine` / `IIndexManager`.
`setStorage()` replaces the provider used by later reads; a null provider,
checked backend error, unavailable index or malformed entity is returned as an
error rather than invoking concrete `db_` / `secIdx_` members. Unsupported
query shapes also return an explicit error and do not fall back.

`IIndexManager::lookupSecondaryIndex()` is the status-bearing secondary-index
boundary. The production `IndexManager` forwards it to
`SecondaryIndexManager::scanKeysEqual()` and propagates scan failure or index
unavailability. `listCollectionsChecked()` is the checked discovery API;
`listCollections()` is a convenience view that throws on provider failure.
The `createDefault()` factory remains as a source-compatible, initially closed
interface-backed convenience for non-query construction. It is not a production
execution provider; production callers must inject initialized storage and index
implementations. Unsupported provider capabilities still fail explicitly.

The concrete constructors remain a separate migration surface for specialized
query shapes that currently require RocksDB/index-manager-specific APIs. They
are not fallback targets for interface-constructed engines. Production call
site migration and expansion to specialized interface capabilities remain
tracked in [ROADMAP.md](ROADMAP.md). Focused RocksDB-backed execution is
registered as `QueryEngineDependencyInjectionFocusedTests` from
[`tests/query/CMakeLists.txt`](../../tests/query/CMakeLists.txt).

### Secondary-index availability

The equality path uses the manager's metadata-and-active-state availability
check; that check does not distinguish missing metadata from backend read
failure.
`SecondaryIndexManager::hasIndex()` requires both metadata and active-state
markers, but its underlying optional `get()` calls do not distinguish a
backend read error from a missing key. Regular, composite, sparse and range
creation backfill existing relational entities and stage entries plus
metadata/active state in one RocksDB `WriteBatch`; geo, partial and full-text
creation reject populated tables. A batch commit is atomic but does not fence
concurrent mutations across the preceding scan, so an active marker alone is
not proof that a concurrent build observed every write.

Equality, composite/partial equality, range and geo result scans now use
`scanPrefixChecked()` and return errors without partial keys. QueryEngine
propagates equality-scan errors; it chooses a full-scan fallback when index
availability is false, not after a checked scan fails. Do not describe these
result paths as statusless or as silently falling back after an iterator
error. Remaining gaps include statusless availability and entity-hydration
reads, and unchecked scans in some uniqueness, statistics, rebuild and cleanup
paths. Index lifecycle/recovery work belongs to the
[index module](../index/ROADMAP.md); this module still must require a complete
generation or return an explicit error/exact fallback, as tracked in
[ROADMAP.md](ROADMAP.md).

The `executeAndKeys` primary-key fast path requires the concrete `db_` and uses
the wrapper's optional-returning `get`; it currently treats backend read
failure like a missing key. The interface-injected constructor alone does not
establish that this path can execute. The target and required outcome parity
are tracked in [ROADMAP.md](ROADMAP.md); see also the
[storage architecture](../storage/ARCHITECTURE.md).

### Query-side storage-key paths

The hybrid and graph-spatial readers do not yet follow one canonical key
contract. The anonymous-namespace `readHybridEntityBlobs()` helper
([source, around line 6485](query_engine.cpp)) batch-reads
`rel:<table>:<pk>`, then issues a point read of the legacy `<table>:<pk>` key
for each miss. It tries `vec:<object>:<pk>` only afterward and only when the
supplied vector index object name matches the table. `scanHybridEntities()`
([source, around line 6505](query_engine.cpp)) scans both `rel:<table>:` and
`<table>:`, deduplicating primary keys; a continuing scan therefore performs
a second prefix traversal even if the canonical scan found every row.

The Graph+Geo spatial-filter paths construct only `<table>:<vertex>` keys
before `multiGet()` (the [path result](query_engine.cpp), around line 5746,
and [reachable-node result](query_engine.cpp), around line 5840); they do not
try the canonical `rel:` or graph-node format. Graph traversal hydration
instead tries a `node:` key, two canonical relational forms, and finally the
bare `<table>:<vertex>` fallback (the [authorized path](query_engine.cpp),
around line 6145, and [result hydration](query_engine.cpp), around line 6191).
This is embedded compatibility policy in direct query consumers, not a
pass-through wrapper; its extra point reads and second full prefix scan are a
source-level performance cost, not a measured latency claim. Removal and any
required offline migration are coordinated by
[`QRY-KEY-01`](ROADMAP.md) and storage's
[`STO-KEY-01`](../storage/ROADMAP.md).

The root
[`HybridQueriesTest`](../../tests/test_hybrid_queries.cpp) setup writes through
`SecondaryIndexManager::put()`, which stages `KeySchema::makeRelationalKey()`
([writer](../index/secondary_index.cpp), around line 1879), but its debug
assertion reads `images:img1` directly (root test source, around line 223).
Update that assertion to use the canonical key; the duplicate source under
`tests/legacy/` is excluded from the root test-source glob. Test source and
registration do not establish that this case has passed.

### Hybrid vector/geo filter semantics

`VectorGeoQuery::extra_filters` is documented as conjunctive in the public
query structure, and both AQL translation branches place non-spatial
predicates into that field. `executeVectorGeoQuery()` treats recognized
equality, composite, and range indexes as optional candidate pruning. A failed
prefilter scan now returns an explicit query execution error rather than
silently dropping that source of candidates. Exact evaluation remains the
authority: vector-first results are checked against the spatial predicate and
every extra predicate; `searchWithin()` candidates likewise must satisfy the
exact spatial expression and all extra predicates before entering the HNSW
whitelist. Full-scan and spatial-first brute-force paths retain the same
conjunctive checks.

For a vector-only query, `extra_filters` are no longer applied only to the
first raw `k` ANN entries. The engine grows the candidate prefix from `4*k`,
doubling it until the filtered top-k is full or the finite vector-index
candidate cardinality is reached. Every returned entity is checked against all
original predicates, and the accepted prefix is ordered by distance then
primary key. This bounds selective-filter work by the owning vector index
instead of allowing an unbounded storage scan. The request-aware overload also
passes the deadline/cancellation context into ANN and discards results after a
stop.

The hybrid test fixture now has real-RocksDB plan-shaped regressions for
spatial-index and vector-first extra-filter enforcement. Fault injection for
equality, composite, range, and iterator failures, plus AQL ingress and exact
top-k oracle coverage, remains tracked in the [query roadmap](ROADMAP.md).

## Concurrency and lock ownership

- **Continuous queries:** In [`continuous_query_engine.cpp`](continuous_query_engine.cpp),
  `injectTuple()` owns only `inject_mutex_`; `tickOnce()` drains into a local deque
  under that mutex, releases it, then acquires `registry_mutex_` for registry
  processing, plan evaluation, and result fan-out. These two mutexes are not
  nested. Subscriber `ResultQueue` objects have their own mutex; `pop()` waits
  on the queue condition variable, not the registry mutex. Evaluation still
  holds `registry_mutex_`, so registry operations can block behind a tick.
- **Parallel execution:** In [`parallel_executor.cpp`](parallel_executor.cpp),
  `parallelScan()` owns a per-call task group and per-morsel result buckets,
  merged after the task-group wait. Its non-TBB fallback protects the pending
  task list with `tasks_mutex_`, swaps work into a local list, and invokes tasks
  outside that lock. This avoids holding the queue lock during filter execution;
  it does not bound the filter's runtime.
- **Cancellation registry:** [`query_canceller.cpp`](query_canceller.cpp) uses
  a timed mutex with a 200 ms acquisition budget. Registration on contention
  returns a usable token that is not registered for request-ID cancellation;
  `cancel()` returns false and `unregisterQuery()` returns without removal if
  acquisition times out. These are registry-access limits, not execution deadlines.

### Timeout and shutdown limits

The watchdogs in `query_engine.cpp::tbbWaitWithTimeout()` and
`parallel_executor.cpp::waitWithTimeout()` request task-group cancellation, but
still call `tg.wait()`: active work must return. The query-engine watchdog is
always joined, including when waiting throws, before the borrowed task group
can leave scope; joining can also wait for an in-flight cancellation call.
The separate parallel-executor watchdog retains its 1 s join budget.
Neither mechanism interrupts a blocking filter/backend call, and
`parallelScan()` can return partial results after timeout-driven cancellation.

For continuous queries, `stopLoop()` waits up to 5 s for loop completion before
detaching its join watcher. The destructor uses `loop_stop_complete_`, rather
than thread joinability, to decide whether to acquire the registry mutex and
cancel subscriber queues. Skipping that cleanup avoids reacquiring the registry
on an incomplete shutdown; detachment is not proof of worker termination or
lifetime safety. These protections do not eliminate all blocking.

Source-level regression evidence and focused registrations are listed in the
[query test inventory](../../tests/query/README.md#focused-concurrency-regressions);
their existence is not a test-pass claim.

## Failure domains and edge cases

### Full-scan materialization and memory limits

`QueryEngine::fullScanAndFilter_()` has different working-set behavior
depending on whether it receives a `RequestContext`. The request-aware branch
uses `scanPrefixChecked()` and deserializes/filters each row in the scan
callback; its optional `fullScanEntryLimit()` counts scanned entries before
predicate filtering. The requestless branch first stores every primary key and
serialized blob in a `RawEntry` vector, then reserves output capacity for the
entire scanned row count before filtering. Its peak input memory therefore
scales with the total serialized collection plus per-row vector/output
capacity, even for a selective predicate, and it has no request-scoped scan
entry budget. The request-aware result-key vector can also grow with the number
of matches, so an entry limit alone is not a peak-memory bound.

`QueryResourceGuard::max_memory_bytes` accounts caller-reported row-byte
estimates; it does not measure or cap actual peak heap use. Treat this as a
resource-boundary gap, not a measured latency or RSS result. The
[query roadmap](ROADMAP.md) requires bounded scan/materialization work and an
explicit resource-exhausted outcome rather than silent truncation.

For the direct-engine, request-aware full-scan fallback slice, termination is
status-bearing at the `Result<T>` boundary: checked RocksDB errors retain their
`ERR_STORAGE_*` code, crossing the `RequestContext` entry cap returns
`ERR_QUERY_RESOURCE_EXHAUSTED`, cancellation returns `ERR_QUERY_CANCELLED`, and
deadline expiry returns `ERR_QUERY_TIMEOUT`. The corresponding `StopReason` is
retained for the latter two outcomes. The engine discards accumulated
keys/entities before returning any of these errors. This is a cooperative
engine boundary, not a global query-memory bound or an HTTP-wide terminal
contract; those acceptance gaps remain in the [roadmap](ROADMAP.md).

- Parse, translation, or scope-validation errors prevent a valid executable request from being produced.
- A missing/invalid backend, denied access callback, resource limit, timeout, or cancellation can fail execution; these outcomes are not equivalent to an empty successful result.
- Federated requests depend on a usable shard router and remote execution path; remote failures are handled by federation-specific logic.
- Cache lookup, invalidation, and cache resource limits affect only the cache path; they do not make persistence part of query ownership.

### Graph AQL ingress parity

The canonical `executeAql` runner carries traversal graph scope and `TYPE`
through translation and every runner branch into `QueryEngine`. Recursive path
expansion preserves the selected graph for BFS and Dijkstra reconstruction.
General traversal compares the exact adjacency graph identity, reads edge
metadata through the owning `GraphIndexManager`, and hydrates node documents
through the manager's mode-aware reader. FreshV2 therefore retains
separator-bearing identifiers and never probes legacy keys; Legacy traversal
uses its exact scoped PropertyGraph document keys and does not reinterpret
`graph:v2:` binary keys. FreshV2 scoped edge reads deserialize the edge only
within the manager-owned reader, verify `_graph` equals the requested scope,
and return absence without document bytes on scope mismatch. This is a
query-to-index boundary fix, not graph persistence ownership.

### HTTP AQL resource and cancellation boundaries

The HTTP AQL handler is a separate consumer from `AQLRunner`. Its relational
path receives entity vectors from `QueryEngine` before checking the configured
`max_rows`; its early two-`FOR` JOIN path assembles both inputs and the joined
output before that check. `max_memory_bytes` bounds JSON serialization through
`BoundedResponseBuffer`, after entity vectors and the response JSON have
already been built. These checks cap returned output, not candidate work or
peak query working memory. In the early JOIN path, both source queries use
requestless `executeAndEntities()` unless full-scan fallback is enabled, so
deadline/cancellation is observed only after a source query returns. The
[query roadmap](ROADMAP.md) tracks aligning those limits and stop semantics
with the canonical runner and resource-guard contract.

The HTTP handler calls `AQLParser::parse`, whose query grammar requires a
`FOR` clause; it does not call `parseMutation` or
`executeMultiStatementAql`. DML parsing and execution exist in the separate
transaction-block runner path, so `POST /query/aql` is read-only today. Keep
that boundary explicit: GraphQL's `aqlMutation` is declared as DML in its
schema but currently aliases the query-only resolver, so it is not evidence
that either API path accepts transaction-block DML.

For the default optimized equality path, the handler plans predicates through
`QueryOptimizer`, then `QueryEngine::executeAndEntitiesSequential` obtains and
intersects primary-key lists with `SecondaryIndexManager::scanKeysEqual`.
Entity hydration performs relational-key `RocksDBWrapper::get` calls followed
by `BaseEntity::deserialize`. The equality index scan uses the void
`RocksDBWrapper::scanPrefix` facade, which logs a checked-iterator error but
does not return it to `scanKeysEqual`; a partial key list can therefore appear
successful. Hydration uses checked `RocksDBWrapper::get`/MultiGet results.
Confirmed NotFound can skip a row, but closed, I/O, corruption, invalid-state,
timeout, cancellation, and backend failures propagate as query errors rather
than empty success. The
[index roadmap](../index/ROADMAP.md) tracks checked scan outcomes, while the
[query roadmap](ROADMAP.md) tracks terminal-result semantics and checked
hydration.

### AQL mutation execution boundary

Mutation parsing and transaction-block execution are separate from the
read-only `AQLParser::parse` path used by `POST /query/aql`. The current
mutation translator creates plans containing the mutation type, collection,
and steps, but does not carry the parsed document values or executable key and
predicate data into the plan. `MutationExecutor` therefore writes the literal
`"{}"` for puts, uses `"_current"` as a delete key, and treats serialization,
predicate validation, lock handling, and index updates as no-ops.

The runner accepts an injected `MutationExecutor::StorageContext`; no
RocksDB-backed implementation was found in the in-tree query path. Its
`MutationTransactionContext` writes through immediately and records a
best-effort undo log. Rollback ignores failures from the underlying storage
calls, and the success path has no native WriteBatch/transaction commit. This
does not provide crash-atomic transactions or consistent data/WAL/index
publication. Existing mutation executor and transaction tests use mock storage
and do not establish persisted DML correctness.

Treat AQL DML as a prototype, not a production feature. The [query
roadmap](ROADMAP.md) tracks the P0 storage, atomicity, and end-to-end acceptance
gate. Keep the HTTP AQL endpoint read-only unless a separately authorized
write API is designed.

## Explicit non-goals

- Durable key/value or blob storage and recovery (storage module).
- Index structure ownership and index maintenance (index module).
- HTTP/gRPC/WebSocket protocol handling or authentication at ingress.
- Owning the shard topology or distributed transaction coordinator.

## Verified cross-module references

| Boundary | Evidence and link |
|---|---|
| Storage and indexes | `query_engine.cpp` includes storage and index interfaces; see [storage architecture](../storage/ARCHITECTURE.md) and `../../include/storage/storage_engine.h`. |
| Security | `aql_runner.cpp` includes row-level security/access-control interfaces; see [security architecture](../security/ARCHITECTURE.md). |
| Sharding | `query_federation.cpp` requires `sharding::ShardRouter`; see [sharding architecture](../sharding/ARCHITECTURE.md). |
| Observability | `query_optimizer.cpp` uses the metrics collector and query has profiler sources; see [observability architecture](../observability/ARCHITECTURE.md). |
| LLM | `functions/lora_functions.cpp` resolves its `ILoRAOrchestrator` via the lightweight LLM factory and returns an explicit unavailable-provider result if none is registered. `themis_server` initializes the full LLM provider before serving requests; query/API-only builds do not construct a local fallback. See [LLM architecture](../llm/ARCHITECTURE.md) and [`llm_factory.h`](../../include/themis/llm/llm_factory.h). |

## References

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`aql_runner.cpp`](aql_runner.cpp) · [`query_engine.cpp`](query_engine.cpp) · [`query_optimizer.cpp`](query_optimizer.cpp)
