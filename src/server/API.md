---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-11-27"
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
Canonical references: `include/server/api_gateway.h`, `include/server/distributed_gateway.h`, `include/server/auth_middleware.h`, `include/server/vector_api_handler.h`, `src/server/api_gateway.cpp`, `src/server/distributed_gateway.cpp`, `src/server/auth_middleware.cpp`, `src/server/http_server.cpp`, `src/server/entity_api_handler.cpp`, `src/server/vector_api_handler.cpp`, `tests/server/test_api_gateway.cpp`, `tests/server/test_api_integration.cpp`, `tests/test_distributed_gateway.cpp`
Related issues: #7093, #7167

# Server API contract

## Public surfaces

- `DistributedGateway::proposeConfig()` applies a configuration locally only after its Raft proposal commits. Multi-node proposals fail closed until a real peer transport and healthy local Raft journal are configured; an in-process callback is not counted as replication.

- `APIGateway::handleRequest()` receives an HTTP request and a local-handler callback and returns an HTTP response.
- `APIGateway::Config` controls optional routing/admission features, request limits/timeouts, metrics, and API version checks. Runtime behavior depends on these settings and the dependencies supplied at construction.
- `AuthMiddleware` exposes configuration for JWT, Kerberos, mTLS, API-key, and token paths. Authorization returns `AuthResult`, including `authorized`, user/tenant context, and a reason.
- `POST /entities/batch` accepts an `operations` array of 1–10,000 entity `put` or `delete` operations. Processed entity/index writes are submitted in one storage batch; invalid or failed operations can be excluded, and geo-index and CDC hooks are best effort. HTTP 200 and `success: true` may still include failed operations. Callers must inspect `total`, `succeeded`, `failed`, and any `errors`. This endpoint does not by itself establish RAID replication or a particular durability mode.
- `GET /vector/index/config` reports `fallbackPersistenceSupported` alongside
  `hnswEnabled`. The fallback flag describes build/backend availability, not
  guaranteed success: encryption settings, vector fields, storage consistency
  and filesystem errors are checked by each persistence operation. Older
  servers may omit the field; clients must treat its absence as unsupported.
  See `src/index/IMPLEMENTATION.md` for fallback snapshot restrictions.
- `POST /vector/search` and `POST /vector/batch_insert` cannot verify model
  identities. They return HTTP 400 if `model_id` is present at the request
  level, or on any batch item or its `fields`, regardless of its value. A
  rejected batch has no vector-index side effects. Requests without that field
  still have **no model-identity protection**; other routes are not covered by
  this guard. Do not mix embedding models. Protected generations require
  authoritative-data reindexing and are not implemented yet.
- `POST /vector/batch_insert` validates items and uses a manager-owned batch:
  invalid items are counted, while accepted items commit together. Malformed
  or unreadable metadata-encryption policy, unavailable keys, or encryption
  failures return HTTP 500 before the batch write. A policy cannot specify the
  vector field as metadata. A vector encryption or SQ8 preparation error also
  fails the entire accepted batch before its write. Other batch failures return
  HTTP 500; a post-commit publication failure may leave storage committed and the manager
  invalidated. Pending earlier encrypted writes may already have committed.
  The manager does not fence other managers or raw writers.
- `BufferAPIHandler::handleVectorAddBuffered` requires a non-empty `pk` and a
  finite `embedding` array matching the initialized vector-index dimension.
  It rejects explicit `model_id` in the request or metadata. A success means
  enqueue, not durable commit, ANN visibility, or verified model identity; an
  size-triggered flush error may follow enqueue or commit and must not be
  retried by resubmitting the operation. An error stating "not enqueued"
  rejects the new operation before enqueue, although a capacity flush may
  already have committed earlier operations. This describes the handler, not a
  claim that a public HTTP route is registered.
- Vector buffer flush errors return HTTP 500 with reported partial progress.
  Queued operations can already have committed; clients must not re-enqueue
  them. A successful flush does not establish ANN consistency.
- The separate `BufferBinaryProtocolHandler` rejects vector add and update
  with `STATUS_PROCESSING_ERROR` without enqueueing. These operations remain
  unavailable until input validation and actual update semantics are implemented.
  A vector flush failure returns `STATUS_PROCESSING_ERROR`; a successful flush
  count alone does not establish ANN consistency.
- `POST /api/v1/llm/embed` requires the existing `llm` access gate and accepts
  a non-empty `text` of at most 1 MiB and optionally `model: "default"`.
  The response contains `embedding`, `dimensions`, and a `model_id` combining
  the model SHA-256 with the extraction algorithm. Invalid input returns 400;
  bodies over 2 MiB return 413 if they reach the handler, although the HTTP
  parser may reject a body earlier. An unavailable model returns 503, admission
  saturation returns 429, and backend failures return 500. Only identifiable
  llama.cpp backends are supported; model files must remain immutable while
  loaded. Rebuild an index when identity or dimension changes; never mix them.
- `HttpServer` enables JWT validation when `THEMIS_JWT_JWKS_URL` is set. Both `THEMIS_JWT_EXPECTED_ISSUER` and `THEMIS_JWT_EXPECTED_AUDIENCE` are required; incomplete configuration fails server construction. `THEMIS_JWT_TENANT_CLAIM` optionally selects the signed claim mapped to `AuthResult.tenant_id` (default `tenant_id`). Without the JWKS URL, JWT validation is not enabled by this bootstrap.
- `THEMIS_TOKEN_RAG` configures a static `rag_reader` identity with only `llm` and `data:read` scopes for deployments that need a dedicated RAG caller. Its value must differ from configured admin, readonly, and analyst tokens; a collision fails server construction.
- `THEMIS_TOKEN_RAG_TENANT` optionally binds that static RAG identity to one configured tenant. It is trusted server configuration, not a request-header value; it has no effect unless `THEMIS_TOKEN_RAG` is set. Without it, the RAG token has no tenant scope.
- Query masking processes serialized JSON object/array result rows as structured
  values before re-serializing them. Masked rows remain valid JSON strings and
  field-based masking applies within them; scalar rows retain their existing form.
- JWT authentication establishes a verified identity and optional tenant claim, not a collection grant. HTTP RAG requires an explicit matching policy for authenticated non-admin callers; an empty policy set denies this route. Configure policies using `THEMIS_POLICIES_PATH` or `config/policies.yaml|yml|json`; native collection grants match the validated user ID (or an explicitly configured subject wildcard), action `data.read`, and the exact collection resource (or an explicitly configured resource wildcard). The existing LLM route gate also requires an `llm` policy for `/api/v1/llm/` when policies are configured. The existing default-allow behavior remains for other policy callers. Other PolicyEngine callers retain prefix matching, and policies remain first-match-wins. OPA results are honored as configured, so external policy rules must enforce exact collection matching themselves.
- HTTP RAG's collection-policy requirement applies only when authentication is enabled. Existing auth-disabled mode treats policy checks as advisory, and authenticated `admin` bypasses policy checks by design. Tenant filtering remains independent of collection authorization.
- The HTTP RAG route carries user and tenant identity from its successful `requireAccess()` decision into retrieval; it does not revalidate the bearer token to construct retrieval context.
- `POST /api/v1/llm/aql/rag` invokes `LLMAQLHandler::executeRAG()` over a request-local `QueryEngine` composed from the server's live RocksDB and index managers. It accepts `query` (required string), `collection` (default `default`), `top_k` (default 5, range 1–1000), `max_tokens` (default 512, range 1–4096), and optional `similarity_threshold` (finite number), `vector_field` (1–256 bytes), `temperature` (finite 0–2), and `top_p` (finite 0–1). It does not accept caller-selected tenant or LoRA identity. The authenticated context and tenant come from the same successful access decision; the collection predicate and required `data:read` policy bind retrieval to that exact collection. A valid W3C `traceparent` is propagated to inference; malformed or absent trace context is ignored.
- The AQL-backed RAG endpoint returns `{text, retrieval_attempted, collection, top_k}` on success. Invalid JSON/options return 400, denied scope or collection policy returns 403, missing retrieval dependencies return 503, cooperative deadline expiry returns 504, and other retrieval/inference failures return 500. QueryEngine and inference calls may not be interrupted while blocked, so the deadline is cooperative.
- `POST /vector/search` applies the server-configured `request_timeout_ms` (live value; `0` disables the timeout and leaves the search unbounded) as a cooperative deadline starting at handler dispatch, via `VectorApiHandler::handleSearch(req, RequestContext)` and `VectorIndexManager::searchKnn(..., context, &stop_reason)`. A stop returns 504 with no results; partial output is discarded, and result slicing/serialization is polled. Caller-supplied timeout headers or body fields are never trusted. Existing validation/auth/policy statuses are unchanged. The deadline and session peer-disconnect probe are cooperative: cache/storage scans poll, but synchronous ANN backend calls are checkpoint-only. When the peer closure is observed, the server suppresses the response write.
- `POST /api/v1/vector-index/{name}/rope/search` applies the live server-configured `request_timeout_ms` (`0` means unbounded) and connection peer-disconnect context to positional RoPE search. Request bodies over 2,000,000 bytes return HTTP 413; JSON decoding is checkpoint-only within that bound. Query-vector iteration polls while reading large arrays; the request context reaches `VectorIndexManager::searchWithRotation` and request-aware KNN. Observed cancellation/deadline returns HTTP 504 without partial results. The positional rotation and synchronous ANN calls remain checkpoint-only, while cooperative KNN scans poll; an observed peer closure suppresses the response write.
- `POST /search/fulltext` applies the same server-configured `request_timeout_ms` (live value; `0` disables the timeout) as a cooperative deadline beginning at handler dispatch. The request context reaches BM25 prefix scans and candidate/ranking loops; an observed stop returns HTTP 504 with no partial results. A valid search with no matching tokens/results remains HTTP 200 with `count: 0`; a missing full-text index remains HTTP 400 and is not reported as an empty result. Synchronous RocksDB reads and sorting are checkpoint-only. The session peer-disconnect probe reaches these poll sites; an observed disconnect suppresses response writing.
- `POST /search/fusion` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to its text and vector stages and the fusion/materialization loops. BM25 and request-aware KNN stop outcomes become HTTP 504 with no partial fusion response; valid no-match input remains HTTP 200 with `count: 0`. Synchronous RocksDB reads, ANN calls, and sorting are checkpoint-only. The session peer-disconnect probe is observed only at cooperative poll sites; an observed disconnect suppresses response writing.
- `POST /search/hybrid` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to base vector retrieval, graph expansion, result filtering, and response construction. An observed deadline/cancellation returns HTTP 504 without partial results; a valid no-match result remains HTTP 200 with `count: 0`. The legacy `ContentManager` behavior also maps an unavailable/uninitialized vector index, a missing text processor, or a base KNN status error to an empty result (HTTP 200); this degraded fallback is not evidence of a successful indexed search. The built-in `TextProcessor` fallback polls during tokenization/embedding; injected callbacks, vector ANN calls, graph neighbor/Dijkstra reads, whitelist scans, and sorting are checkpoint-only. The session peer-disconnect probe is observed at cooperative poll sites, and the response write is suppressed after disconnect.
- `POST /query/aql` applies the live server-configured `request_timeout_ms` (`0` means unbounded) to AQL full-text scans, structural key-list intersection, score lookups, full-text result hydration, non-full-text `allow_full_scan` fallback collection/filtering, range-aware key processing/entity hydration, optimized equality plan checkpoints/key intersection/entity hydration. The request-aware full-scan fallback and optimized equality path process rows sequentially, poll cooperatively, and discard partial results on stop. Equality-plan selection checks cancellation before and after each index estimate, statistics access, sorting, cost-advice stage, and metrics emission; each individual estimate, sorting operation, statistics/cost operation, and metrics call remains synchronous. `allow_full_scan` does not bypass the indexed `FULLTEXT()` predicate. Structural equality/range index reads and sorting are checked at stage boundaries; the synchronous index operations themselves remain non-interruptible. An observed server deadline/cancellation returns HTTP 504 and discards partial results; the existing body `timeout_ms` remains an additional limit and continues to return HTTP 408 when it expires first. Caller-provided limits cannot extend the server deadline. AQL parsing, non-optimized indexed execution, result sorting, serialization, and synchronous storage/index calls remain checkpoint-only; the session peer-disconnect probe is observed at cooperative poll sites, and response writing is suppressed after disconnect.
- On the standard single-FOR, non-full-text `allow_full_scan` path, a checked
  prefix-iterator storage failure returns HTTP 500 with no result rows; its
  internal RocksDB details are logged, not sent in the response. Observed
  cancellation and deadlines retain their timeout responses. Other AQL paths and
  subsequent entity point reads do not gain this iterator-error guarantee.
- `server.aql_full_scan_entry_limit` in the `themis_server` startup JSON or
  YAML config sets an immutable per-scan entry budget; e.g.
  `server: { aql_full_scan_entry_limit: 10000 }`. It must be a non-negative
  integer representable by `size_t`; invalid values abort startup. The default
  is `0` (unlimited). YAML scalar conversion currently accepts integers only
  through the loader's signed 64-bit conversion. The effective value is logged at startup; changing it
  requires a restart, not `POST /config`. Embedded servers can set
  `HttpServer::Config::aql_full_scan_entry_limit` directly.
  The shared `QueryApiHandler` takes the stricter nonzero value from its
  startup configuration and any server-owned `RequestContext`; HTTP bodies,
  headers and WebSocket messages cannot raise it. HTTP/1, HTTP/2 and HTTP/3
  route `/query/aql` and `/api/aql` through that handler; WebSocket AQL,
  enhanced AQL, SSE and async jobs also invoke it. SSE reports AQL errors
  in an SSE error event; the async executor currently returns the error body
  as a job result rather than translating HTTP failure into job failure. Async jobs
  currently synthesize a request without `allow_full_scan`, as do enhanced
  AQL and SSE, so this does not add a way to enable fallback there.
  The standard non-full-text single-FOR fallback returns HTTP 400 with a
  resource error and no result rows when the cap is exceeded. `/query`'s
  separate structured-query full scans, multi-FOR/joins and subquery paths,
  indexed/FULLTEXT execution, AQL-backed RAG and ethics handlers, the wire
  protocol and independent gRPC/RPC/MCP/GraphQL query paths, and other work
  are not protected by this cap. It is not a global work or
  memory guarantee and does not authorize general MCP AQL queries.
- `server.aql_max_rows` and `server.aql_max_memory_bytes` set startup-only
  server-owned caps for AQL response rows and serialized body bytes. HTTP
  request fields can only reduce these caps. Zero means unlimited. Invalid
  negative, fractional, string, boolean or platform-overflow values abort
  startup before storage or manager initialization. These are response
  boundaries, not measured peak heap limits and do not bound query, join,
  subquery, hydration or masking allocation.
- On the standard single-FOR projection path, top-level string arrays
  and empty arrays in JSON-format entities are returned as arrays. Missing
  fields remain `null`; JSON-looking string values are not interpreted as
  arrays. Binary entities and numeric or mixed arrays retain their existing
  behavior. The JSON source is parsed at most once per projected row when
  needed; malformed JSON fails rather than falling back to guessed values.
  This does not add array-filter support or establish query, import, or GitHub
  completeness. Cursor items on this path use the evaluated `RETURN` values
  and are truncated to the page size before masking; cursor tokens still use
  the underlying entity. Joins and other execution paths are not covered by
  this projection change. When configured, `max_rows` is checked against rows
  to be returned before JSON projection; cursor lookahead rows are not
  projected. This check does not bound the scan or the source-entity vector,
  which may already be fully materialized by QueryEngine. Both full-entity and
  expression projection poll the request context and body timeout before each
  returned row, returning the existing 504 or 408 without partial results when
  a stop is observed. A single row's JSON parse and expression evaluation
  remain non-interruptible. Cursor and non-cursor response JSON is materialized
  before serialization, but serialization stops before adding bytes beyond
  `max_memory_bytes` and returns HTTP 400 without partial results. The limit
  applies to serialized body length, not allocation capacity, and does not
  bound peak query, projection, masking, or response-JSON memory. Other AQL
  execution paths are not covered by this serialization limit.
- On the standard indexed single-FOR cursor path, newly issued tokens contain
  the last row's primary key and collection, not its unprojected sort value.
  Continuation reloads that row using the relational key and extracts the sort
  field. If the row or field is missing, continuation currently returns an
  empty page. Tokens are not encrypted or bound to the query, and pagination is
  not a snapshot: changing or deleting rows between requests can change or
  interrupt results. A `LIMIT` count overrides `page_size` for each cursor
  page; cursor mode does not apply the `LIMIT` offset. Focused coverage checks
  ascending single-field range-index ordering, including ties, over three or
  more pages; it does not establish general cursor correctness.
- For the bounded HTTP search and AQL routes above, the session probe observes transport reset/error signals at cooperative polling sites. It does not interpret an orderly TCP half-close as cancellation, since a half-closed client may still be receiving the response. A reset/error detected during a non-interruptible backend call is acted on only after the next request-context poll.
- Core gRPC `ExecuteAQL` and `StreamQuery` derive a request context from `ServerContext` deadline and cancellation, and invoke the request-aware `IQueryEngine::execute` overload. Observed cancellation returns gRPC `CANCELLED`; deadline expiry returns `DEADLINE_EXCEEDED`; unary results are discarded on stop, and streaming stops when the request stops or `Write` fails. Engines using the interface's default overload remain checkpoint-only: an in-flight legacy execution is not interrupted, and any late result is discarded only after that call returns.
- The HttpServer bootstrap does not apply `THEMIS_JWT_SCOPE_CLAIM`; JWT scope authorization uses parsed `scope`/`scp` claims or configured role-to-scope mappings.

## AQL join failure contract

- The standard HTTP multi-FOR join route passes the live request context into
  both collection executions and the join loop.
- Deadline/cancellation stops discard join output and return timeout responses.
- Prefix scan errors in the shared join executor fail the join with no partial
  join rows. The HTTP route no longer treats an iterator failure as an empty or
  successful join.
- This does not add global work, row, byte or peak-memory limits to joins,
  subqueries or response hydration.

## Caller obligations and failure cases

- Configure and inject the checks required by the deployment; do not assume gateway features are active from the existence of an API alone.
- Inspect `AuthResult.authorized` before using its identity context, and preserve the denial reason where the caller reports or audits the result.
- Route/version normalization, admission rejection, and handler execution are separate branches; preserve the intended request path when changing one.
- Avoid assigning a universal HTTP status mapping unless it is defined by the changed handler or response code.

## Validation references

Use `tests/server/test_api_gateway.cpp`, `test_server_contract_hardening_focused.cpp`, and `tests/server/test_rag_collection_policy.cpp` for the HTTP RAG auth, tenant-isolation, and AQL-backed route contract.

See `IMPLEMENTATION.md` for source mapping and `MODULE_GUIDE.md` for maintainer workflow.
