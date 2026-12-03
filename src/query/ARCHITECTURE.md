---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-02"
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
  - "../../include/query/mutation_execution_plan.h"
  - "../../include/query/mutation_executor.h"
  - "../../include/query/mutation_transaction.h"
  - "../index/ROADMAP.md"
  - "../storage/ROADMAP.md"
  - "../index/secondary_index.cpp"
  - "../storage/rocksdb_wrapper.cpp"
  - "../server/query_api_handler.cpp"
  - "aql_runner.cpp"
  - "aql_parser.cpp"
  - "aql_translator.cpp"
  - "aql_mutation_translator.cpp"
  - "mutation_executor.cpp"
  - "query_engine.cpp"
  - "query_federation.cpp"
  - "continuous_query_engine.cpp"
  - "parallel_executor.cpp"
  - "query_canceller.cpp"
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

## Provider / consumer boundary

**Current:** [`executeAql`](../../include/query/aql_runner.h) and
[`QueryEngine`](../../include/query/query_engine.h) provide query operations;
the GraphQL AQL resolver is one consumer. The engine consumes storage and
indexes via concrete references or injected interfaces, depending on its
constructor and execution path. Callers must respect collaborator lifetimes;
the cancellation, partial-result and backend-error limitations below are not
equivalent to successful empty results. [`tests/query`](../../tests/query/)
contains focused registrations, not proof they passed in this worktree.

**Target:** A transport may consume an explicitly approved query capability
without calling another transport or bypassing resource/access controls.
See [ROADMAP.md](ROADMAP.md) and the
[server migration plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Components and public interfaces

| Component | Public interface | Source-backed responsibility |
|---|---|---|
| Parser and AST | [`AQLParser`](../../include/query/aql_parser.h), [`AQLParserService`](../../include/query/aql_parser_service.h) | Parse AQL into query/AST structures and report syntax or scope errors. |
| Dispatch and translation | [`executeAql`](../../include/query/aql_runner.h), [`AQLTranslator`](../../include/query/aql_translator.h) | Translate a parsed request and dispatch supported query or mutation work to an engine. |
| Planner and execution | [`QueryOptimizer`](../../include/query/query_optimizer.h), [`QueryEngine`](../../include/query/query_engine.h) | Estimate/reorder predicates and execute query operations using injected interfaces or concrete backend dependencies, depending on construction and path. |
| Runtime/result controls | [`QueryCancellationToken`](../../include/query/query_canceller.h), [`ResultIterator`](../../include/query/result_stream.h), [`QueryResourceLimits`](../../include/query/query_resource_limits.h) | Expose cancellation, result iteration, and caller-configured resource bounds. |
| Caches and federation | [`QueryCache`](../../include/query/query_cache.h), [`QueryFederation`](../../include/query/query_federation.h) | Cache eligible query work and route federated work through the shard-router interface. |

These are representative interfaces, not an exhaustive listing of query functions and specialized operators.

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

The `executeAndKeys` primary-key fast path requires the concrete `db_` and uses
the wrapper's optional-returning `get`; it currently treats backend read
failure like a missing key. The interface-injected constructor alone does not
establish that this path can execute. The target and required outcome parity
are tracked in [ROADMAP.md](ROADMAP.md); see also the
[storage architecture](../storage/ARCHITECTURE.md).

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

- Parse, translation, or scope-validation errors prevent a valid executable request from being produced.
- A missing/invalid backend, denied access callback, resource limit, timeout, or cancellation can fail execution; these outcomes are not equivalent to an empty successful result.
- Federated requests depend on a usable shard router and remote execution path; remote failures are handled by federation-specific logic.
- Cache lookup, invalidation, and cache resource limits affect only the cache path; they do not make persistence part of query ownership.

### Graph AQL ingress parity

The canonical `executeAql` runner dispatches `SHORTEST_PATH` through
`QueryEngine`, while the HTTP AQL handler contains a separate breadth-first
search branch. The HTTP branch does not honor the parsed shortest-path target
and returns a different result envelope; its existing test does not assert the
expected path. In addition, the parser retains `TYPE` on the traversal AST,
but `TraversalQuery` has no edge-type field and the translator drops it.
`QueryEngine` graph traversal can also receive adjacency with an empty graph
identifier, which bypasses graph/type filtering; results may therefore vary
with whether adjacency is loaded from cache or RocksDB. These are ingress and
execution-contract gaps, not graph persistence ownership. Keep graph index
read/write status and mutation notifications with the [graph module](../graph/ARCHITECTURE.md);
the [query roadmap](ROADMAP.md) tracks AQL entrypoint parity and its end-to-end
acceptance cases.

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
successful. Hydration uses `RocksDBWrapper::get`, which collapses NotFound and
other backend failures into `nullopt`; `QueryEngine` skips those rows and
deserialization failures before returning `Ok`. `getWithStatus` can distinguish
NotFound from backend failure but is not used by this path. The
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
| LLM | Query exposes LLM-related functions and LoRA integration headers; see [LLM architecture](../llm/ARCHITECTURE.md). |

## References

- [Module README](README.md) · [API notes](API.md) · [module roadmap](ROADMAP.md)
- [`aql_runner.cpp`](aql_runner.cpp) · [`query_engine.cpp`](query_engine.cpp) · [`query_optimizer.cpp`](query_optimizer.cpp)
