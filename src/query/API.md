---
Author: "ThemisDB Contributors"
Created: "2026-10-21"
Last Updated: "2026-12-20"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/query/aql_parser.h`, `include/query/query_engine.h`, `include/query/query_read_operation.h`, `include/query/query_read_endpoints.h`, `include/query/query_explain_operation.h`, `include/query/query_explain_endpoints.h`, `include/query/mutation_execution_plan.h`, `include/query/mutation_executor.h`, `include/query/mutation_transaction.h`, `src/query/aql_parser.cpp`, `src/query/query_read_operation.cpp`, `src/query/query_explain_operation.cpp`, `src/query/endpoints/mcp_query_read.cpp`, `src/query/endpoints/mcp_query_explain.cpp`, `src/query/aql_mutation_translator.cpp`, `src/query/mutation_executor.cpp`, `src/query/aql_runner.cpp`, `tests/query/test_aql_parser_service.cpp`
Additional relational-SQL references: `include/query/sql_parser.h`,
`src/query/sql_parser.cpp`, `include/query/relational_sql_executor.h`,
`src/query/relational_sql_executor.cpp`
Related issues: #7093, #7167

# Query API contract

## Scope

This page is for callers and maintainers integrating the AQL parser and query execution APIs. Public declarations in `include/query/` take precedence over this summary.

## Public surfaces

### Bounded relational SQL

- `SQLParser::parse()` is the canonical SELECT/DML/DDL AST authority. The
  admitted AST is bounded to BenchBase-relevant inner joins, equality/range
  expressions, prepared `$n` parameters, DISTINCT, ORDER BY, aggregates,
  LIMIT/OFFSET, CREATE TABLE/INDEX and INSERT/UPDATE/DELETE. `COUNT(column)`
  excludes SQL NULL while `COUNT(*)` counts every admitted row.
- `RelationalSqlExecutor` is a host-owned provider for ThemisDB's opt-in
  PostgreSQL compatibility transport, not a replacement for AQL. It retains
  shared `RocksDBWrapper`, `SecondaryIndexManager` and `TransactionManager`
  ownership, persists schema metadata, executes statement-atomic DML and
  returns complete bounded PostgreSQL-style column/row/value results.
- `beginTransaction()`/`commitTransaction()`/`rollbackTransaction()` bridge
  explicit compatibility sessions to manager-owned transaction IDs. The
  explicit session level is `SERIALIZABLE`; `READ_COMMITTED` is internal
  autocommit only. The execute overload with a transaction ID reads committed,
  snapshot and staged values from the same manager session. Transaction reads
  see staged INSERT/UPDATE/DELETE state, while other sessions cannot observe
  it before commit. The canonical predicate provider is not complete SSI, so
  the executor admits only one explicit `SERIALIZABLE` transaction at a time
  and fails a second overlapping `beginTransaction()` closed. While that
  transaction is active, no-transaction INSERT/UPDATE/DELETE admission also
  fails closed with a retryable concurrency conflict before an autocommit
  transaction is created; SELECT and transaction-ID DML are unchanged. This
  is a bounded compatibility policy, not full SERIALIZABLE semantics.
- `prepare()` validates one statement and PostgreSQL parameter OIDs, including
  omitted/zero declarations that can be inferred, and rejects safely detectable
  unknown tables/columns. `bind()` applies column/operator-context inference
  before converting raw optional text values, while `describeParameterTypes()`
  reports the same inferred OIDs for PostgreSQL Describe(S). Supported
  values are text/varchar, integer/smallint, bigint, numeric/floating, boolean,
  strict ISO date/timestamp text and SQL NULL. DATE accepts `YYYY-MM-DD`;
  TIMESTAMP accepts `YYYY-MM-DD[ T]HH:MM:SS[.fraction]`. Binary wire
  encoding is transport-owned by `PostgresSession` and is converted to this
  same typed text boundary before `bind()`. Unsupported binary OIDs/codes,
  malformed typed values and unsupported provider OIDs fail closed.
- Table schemas are persisted only after all UNIQUE/composite physical indexes
  for CREATE TABLE succeed. CREATE INDEX publishes SQL metadata only after
  physical index creation, with same-statement retry as the recovery path if
  publication is interrupted; this is not a crash-atomic DDL contract.
  Foreign-key DDL is persisted only after local/referenced columns, arity,
  type shape and exact PRIMARY/UNIQUE target matching are validated. Multi-row
  updates validate outgoing/self references against the assembled final row
  set while still rejecting incoming-parent orphaning before commit.
  CREATE INDEX cannot replace an existing physical index's UNIQUE semantics.
- BIGINT `+` and `-` use checked signed-64-bit operations and retain integer
  type. Mixed aggregate/non-aggregate SELECT and all GROUP BY shapes fail
  closed.
- Every public operation is serialized internally. The executor bounds scans
  at 100,000 rows and results at 64 MiB and reports unsupported shapes as
  errors. DDL is allowed only outside an explicit transaction and fails closed
  inside BEGIN. A statement failure leaves transaction disposition to the
  transport; the transport must ignore later statements until rollback.

- `AQLParser::parse(const std::string&)` returns `Result<std::shared_ptr<Query>>`. The header also declares transaction-block, DDL, mutation, and schema-DDL parse methods with typed results.
- Successful query compiler results carry `QueryResult::terminal_outcome` and
  `QueryResult::truncated`; transport adapters must preserve these fields rather
  than inferring success from the presence or count of rows. This is a public
  C++ result-layout addition for query compiler consumers.
- `QueryReadOperation` is the canonical bounded MCP read-query operation. It
  retains the exact host-owned `QueryEngine`, `PolicyEngine` and database tenant;
  normalizes `aql`/`sql`/`cypher`/`auto`; transpiles SQL and Cypher to AQL;
  extracts every explicit collection; holds the matching policy fence through
  execution; and uses the request-aware `executeAql` overload. Bind variables,
  caller-selected identity, DML, traversal/vector/content-disjunctive shapes and
  incomplete limits fail explicitly. The operation publishes no partial result
  on cancellation, deadline, row-cap or serialized-result-cap failure.
- `registerQueryReadMcpEndpoint()` preserves the public `query` input schema and
  successful response envelope. Principal, tenant and credential revision are
  copied only from `McpServer::currentMcpTrustedContext()`. The endpoint owns no
  provider lookup, policy check, parser or engine fallback.
- `QueryExplainOperation` is the canonical MCP `explain_query` owner. It shares
  the exact language normalization/transpilation and explicit-collection
  extraction path used by `QueryReadOperation`, retains the one host-owned
  `QueryEngine`, `PolicyEngine`, credential provider and database tenant, and
  authorizes/fences every exact collection before its sole planner call:
  `explainAql(effective_aql, engine, false)`. The synchronous planner is checked
  for cancellation and deadline only immediately before and after the call and
  is explicitly not claimed as interruptible. Query input and serialized plan
  bytes are server-bounded. The endpoint preserves `query` plus optional
  `language`; success publishes the exact planner JSON with normalized language
  and SQL/Cypher `transpiled_aql`. No `EXPLAIN ANALYZE` path exists.
- `AQLParser::parse()` is query-only; mutation AST parsing and transaction-block parsing are separate paths. Parser acceptance does not imply executable or production-ready DML.
- `ParserScopeContext` registers collections, tracks scopes, and exposes `validateCollectionAccess()` as `Result<bool>`.
- `QueryEngine` exposes typed `Result<T>` execution methods for query forms including traversal, conjunction/disjunction, joins, grouping, and vector/geospatial operations. Consult the declaration for the exact method and result type.
- An engine constructed through `IStorageEngine` / `IIndexManager` executes
  collection discovery, primary-key reads and equality-index key/entity queries
  through those providers. `setStorage(nullptr)` makes the provider explicitly
  unavailable; no concrete RocksDB/index fallback is attempted. Unsupported
  query shapes return `ERR_QUERY_EXECUTION_FAILED`.
- `listCollectionsChecked()` returns sorted collection names or the provider's
  checked scan error. `listCollections()` throws on that outcome. Missing
  primary keys are successful empty results, while closed/corrupt backends,
  unavailable indexes, malformed indexed entities, cancellation and deadline
  expiry return distinct errors.
- `IIndexManager::lookupSecondaryIndex()` is required for secondary-index
  equality execution. Implementations must preserve backend/index failures in
  `Result`; an empty key vector is reserved for a confirmed no-match result.
- Request-aware `executeAndKeysWithFallback` / `executeAndEntitiesWithFallback`,
  optimized sequential, range-aware, join and AQL/HTTP paths preserve
  `ERR_QUERY_CANCELLED`, `ERR_QUERY_TIMEOUT` and
  `ERR_QUERY_RESOURCE_EXHAUSTED`. None of these outcomes carries accumulated
  partial keys or entities. A cancellation remains an error even if a borrowed
  probe clears later or `stop_reason` is omitted. Polling is cooperative and
  does not interrupt an in-flight backend call. The one-million entity result
  cap is terminal (`ERR_QUERY_RESOURCE_EXHAUSTED`), never silent truncation.
  Parallel scan, join and aggregate tasks are successful only when every
  morsel completes; skipped tasks return `ERR_QUERY_TIMEOUT` without merging
  partial buckets. HTTP `/query` maps resource exhaustion to 413, storage
  unavailability to 503, cancellation to 499, and deadlines to timeout status.
- Both request-aware and non-request `executeAndKeysWithFallback` and
  `executeAndEntitiesWithFallback` full scans return
  the checked `ERR_STORAGE_*` outcome without partial results on a checked
  prefix-iterator failure. For request-aware scans, an observed stop retains its
  cancellation or deadline reason; a scan error alone leaves the reason `None`.
  Checked point reads and entity deserialization in direct AND/OR, optimized,
  range-aware and fallback materialization paths propagate their terminal error
  and discard any accumulated entities.
- Non-request fallback full scans reject incomplete parallel morsel execution
  with `ERR_QUERY_TIMEOUT` and no partial results, including when a
  watchdog or an inherited task-group cancellation skips work. Empty completed
  morsels remain valid no-match results; already-running work is not interrupted.
- `RequestContext::withFullScanEntryLimit(n)` opts into a per-full-scan limit:
  zero adds no limit; child/derived contexts cannot relax a nonzero limit.
  Request-aware `QueryEngine` fallback full scans count every matching-prefix
  entry before deserialization and filtering, including rejected or malformed
  entries. Exactly `n` processed entries are permitted; a further entry produces
  `ERR_QUERY_RESOURCE_EXHAUSTED` without keys or entities. Cancellation returns
  `ERR_QUERY_CANCELLED`, deadline expiry returns `ERR_QUERY_TIMEOUT`, and both
  retain the matching stop reason. Iterator errors remain storage errors.
  Checking for another entry can perform I/O; index planning, indexed and
  non-request paths, entity hydration, elapsed time, memory, and other query
  work are not bounded.
  `RequestContext` layout changed; rebuild dependent binaries together.
- `QueryResourceGuard` counts attempted rows and caller-reported row-byte estimates. Its counters saturate on `size_t` overflow; timeout takes precedence over row-count and byte-limit violations. The byte limit is not a measurement of actual or peak heap usage, and the guard only bounds work when callers check it before materializing each row.
- Process-mining functions are evaluated in AQL `LET` expressions with a query-local `ProcessMining` engine when the `QueryEngine` has a RocksDB backend. Collection-reading functions use the query's collection-access policy; an unavailable engine, denied collection, or mining failure returns an explicit function error rather than a placeholder result.
- `AUTOML_PREDICT(model_id, immutable_version, numeric_features_object)` is a
  read-only function for authenticated HTTP AQL single-`FOR` `LET` expressions. The query
  layer only dispatches through a request-scoped provider; without one the
  function fails closed. In HTTP AQL, `model_id` and `immutable_version` must
  be string literals, and one query may pin only one artifact identity. The
  function is accepted only in `LET` expressions; any failed inference
  evaluation discards the query's result set rather than silently skipping a
  row. The HTTP provider requires
  `analytics:artifacts:read`, derives tenant solely from the verified token,
  acquires a bounded serving lease, and reads artifact kind `automl` at the exact
  supplied immutable version through `ModelArtifactStore::get()`, deserializing
  only its SHA-256-verified bytes. Tombstoning rejects a new lease, while an
  existing request keeps its pinned bytes from physical purge until completion
  and the lease is released.
  The feature argument must match exactly the raw feature names in the
  deserialized pinned model, with finite integer or floating values (no bool,
  null or string; unsigned integers must fit int64). Polynomial square columns
  are generated internally by position; a raw name may coincide with a generated
  label and is still required as a raw input. Empty or duplicate raw names,
  inconsistent polynomial names, non-finite expanded/scaled inputs and
  non-finite regression predictions fail closed.
  Duplicate keys in any LET object literal in an inference query are rejected
  before JSON object construction collapses them, including in intermediate
  LET bindings. For already materialized JSON objects, only their surviving
  keys are observable. Feature meaning and provenance still require independent
  verification. Its output is `AutoMLModel::predictOne()`'s string format.
  Other AutoML prediction APIs retain their existing permissive behavior.
  There is no tenant argument,
  latest-version lookup, upload, deletion, training, alias mutation, or MCP
  integration. The verified model is request-scoped; artifact bytes are capped
  at 10 MiB, and HTTP query input remains bounded by the server's configured
  request-body limit. HTTP inference is unavailable unless
  `server.aql_full_scan_entry_limit` is configured above zero; the AQL scan
  stops with a resource-exhausted error when that entry budget is exceeded.

## Mutation execution status

The separate transaction-block runner currently uses a mutation plan/executor
prototype. Plans do not carry the parsed document values, keys, or executable
predicates; the executor uses placeholder values/keys and no-op serialization,
validation, lock, and index steps. The undo-log context writes through
immediately and does not provide storage-native atomic commit or guaranteed
rollback. No in-tree RocksDB-backed `StorageContext` was found, and current
mutation tests use mocks. Do not rely on this path for production writes. The
HTTP `POST /query/aql` route remains query-only; see
[`AQL_MUTATIONS_ROADMAP.md`](AQL_MUTATIONS_ROADMAP.md) for the production gate.

## Caller obligations and failure handling

- Check `Result` before consuming a parsed query or execution result; preserve its error details when forwarding failures.
- Treat parsing, scope validation, and execution as distinct calls. The headers do not promise that every caller automatically invokes every validation helper.
- Use the matching parse/execution method for the requested query form; do not infer support from a similarly named AST node alone.
- Add regression coverage for malformed input and error propagation on the changed method.
- Do not interpret a Process Mining function error as an empty event log, empty variant list, or valid empty BPMN document.

## Range predicate execution boundary

For `ConjunctiveQuery` range predicates, `QueryEngine` uses an exact collection
scan when the required equality and range indexes exist. Queries with
`ORDER BY` also scan and sort matching entities rather than trusting legacy
range-key ordering; the fallback applies the requested direction, cursor, and
limit. Finite decimal values compare exactly (including exponent notation and
integers larger than 2^53); numeric-looking strings use numeric comparison,
while ordinary text sorts after numbers and is ordered lexicographically.
Typed floating-point fields are converted with `max_digits10` before
comparison. Missing and null sort fields are omitted. Decimal exponents outside
the signed 64-bit range are treated as text. These correctness paths trade
index efficiency for a collection scan until the versioned range-key codec and migration in
[`src/index/ROADMAP.md`](../index/ROADMAP.md) are delivered. Direct
`SecondaryIndexManager::scanKeysRange()` calls still use persisted key order.
The RLS wrapper continues to reject range predicates rather than relying on
these paths.

## Validation references

Use `tests/query/test_aql_parser_service.cpp` and the focused test closest to
the changed executor. WITH/CTE parser coverage is registered by
`tests/aql/CMakeLists.txt` as `test_aql_with_clause_AqlFocusedTests`; the PR
build-components gate runs it with strict CTest evidence, so an empty or
skipped executable is a CI failure rather than placeholder success.

See `IMPLEMENTATION.md` for source locations and `MODULE_GUIDE.md` for maintainer workflow.

## Join execution contract

- `QueryEngine::executeJoin(...)` has a request-aware overload accepting
  `RequestContext` and an optional `StopReason` output.
- Hash-build, hash-probe and nested-loop joins poll the request context and
  discard all accumulated join rows on cancellation or deadline expiry.
- Build/probe prefix scans use checked iterator APIs. Iterator or database
  failures return storage errors and cannot become a successful partial join.
- CTE joins and expression/sort phases remain subject to their existing
  implementation limits; this does not establish a global join-row, join-byte,
  hydration or peak-memory bound.

## Subquery request contract

- `SubqueryEvaluator` accepts an optional `RequestContext` and `StopReason`
  output for scalar, array/correlated, `IN`, and `EXISTS` subqueries.
- Deadline/cancellation stops return subquery-specific errors and preserve the
  observed stop reason; they do not return a successful empty or partial array.
- Subqueries use request-aware entity fallback and join execution when available.
  This does not establish a global subquery row, byte or peak-memory limit.
