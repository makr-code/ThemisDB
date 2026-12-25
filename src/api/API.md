---
Author: "ThemisDB Contributors"
Created: "2026-10-21"
Last Updated: "2026-12-24"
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
Canonical references: `include/api/api_transport_contracts.h`, `include/api/api_transport_policy.h`, `include/api/http_endpoint_registration.h`, `include/api/mcp_endpoint_registration.h`, `include/api/grpc_server.h`, `include/api/ws_handler.h`, `include/api/api_error_taxonomy.h`
Related issues: #7093, #7167

# API transport contract

## Shared transport contract

`ITransportContract` exposes adapter capabilities, supported versions, failure classification, and an adapter name. The shared constants declare API versions v1/v2, a 10 MiB maximum payload, a 4096-byte path limit, and an 8192-byte header-value limit. The policy middleware may lower the payload/path limits, but normalization caps them at the shared maxima.

`TransportFailureClass` distinguishes malformed requests, oversized payloads, unsupported versions, content-type issues, unauthorized requests, rate limiting, unavailable capabilities, and internal errors. Keep these classes distinct when mapping responses.

## Explicit endpoint registration contracts

`HttpEndpointRegistration` records the owner module, capability, version,
exact method/path, required scope/resource rule, and callback.
`HttpEndpointRegistry` rejects incomplete/colliding contributions and accepts
only exact method/path resolution. The host freezes it before listener
readiness; a frozen registry rejects additions.

`McpToolEndpointRegistration` and `McpResourceEndpointRegistration` provide
the analogous owner, capability, external name/URI, scope/resource rule,
network publication decision, and callback. `McpServer` rejects duplicate or
incomplete entries and registration after start. These registries do not
discover, own, construct, or authorize domain providers.

Batch A uses these contracts to preserve `GET /api/v1/schema`, MCP
`get_schema`, and MCP `schema://database` as one metadata-owned operation path.
The callbacks receive provider identity from the composition root and trusted
MCP identity from transport state. No caller-supplied identity, fallback
registration, or dual route is admitted.

Batch B1 adds separate module-owned MCP contributions: metadata supplies
`get_stats` plus `stats://database`, and index supplies `list_indexes`. Each
callback receives a pre-composed typed operation. The registry does not
construct providers or translate a denial into empty success. Network
authorization maps `get_stats`/`stats://database` to exact `READ_STATISTICS`
and `list_indexes` to exact `READ_SCHEMA`; operation-level authorization
repeats the grant before synchronous provider access. Registration is
source-visible, but effective end-to-end availability remains execution-gated
until the focused test agent records results.

## Adapter surfaces

- `TransportPolicyMiddleware` wraps an `IHttpHandler`; its `handle()` returns `Result<HttpResponse>`.
- `GrpcApiServer` exposes `initialize`, service registration, `start`, `stop`, and `isRunning`; initialization/start report success as `bool`.
- `WsChangeHandler::validate()` returns an `UpgradeDecision`; it now requires an
  enabled `cdc:subscribe` credential, a verified nonempty principal/tenant and
  an exact collection grant for `/v2/changes`. The decision carries the exact
  `collection` and authorization header needed by the session's delayed
  revalidation; `key_prefix` is rejected rather than converted to a global
  scope. The constructor accepts the server policy engine when collection
  validation is required.
- `GraphQLWsHandler` is a frame processor, not proof of a server route. Its
  literal-only CDC binding, callback lifetime and queued-frame delivery limits
  are described in [architecture](ARCHITECTURE.md) and [roadmap](ROADMAP.md).
- GraphQL and other protocol APIs are defined in their matching `include/api/` headers; confirm the declaration before relying on behavior not listed here.

### RESP3 command registry

`RespEndpointRegistry` is a narrow transport registration contract for the
RESP3 pilot, not a universal service locator. A contribution records owner,
case-insensitive command identity, total arity bounds, argument schema,
required scope, authentication requirement and one typed callback. Duplicate
registration fails before freeze; the snapshot is immutable and rejects any
later addition. Freeze requires exactly `HELLO`, `AUTH`, `PING`, `GET`, and
`QUIT`. Handler arguments are parser-owned binary-safe views and may not be
retained; endpoint handlers captured by the snapshot own only their explicitly
supplied provider lifetime. No registry method discovers, constructs or
authorizes a provider.

## gRPC query/search authorization and cancellation

- `main_server` injects its query-engine adapter and passes the server-owned
  `PolicyEngine` plus configured entity tenant into the gRPC service. The
  borrowed policy engine remains owned by `HttpServer` and must outlive the
  service.
- `FullTextSearch`, `VectorSearch`, `FilteredVectorSearch`, `HybridSearch`,
  `ExecuteAQL`, and `StreamAQL` require exactly one verified bearer credential
  with `data:read`. Missing middleware or missing, duplicate, or invalid
  credentials fail with `UNAUTHENTICATED`; insufficient scope fails with
  `PERMISSION_DENIED`; validator outages fail closed with `UNAVAILABLE`. After
  scope verification, each collection-bearing operation requires an exact
  `PolicyEngine::authorizeTenantCollection(principal, configured_tenant,
  collection, "read")` grant. The verified token tenant must equal the
  server-configured entity tenant; caller-supplied tenant metadata is ignored.
  Missing policy/tenant configuration and tenant mismatch fail closed before
  provider execution.
- `ExecuteAQL` and `StreamAQL` currently accept only one static
  `FOR <var> IN <collection> RETURN <var>` read form. Nested/subquery, graph,
  CTE, mutation, dynamic/bind collection, and other query forms are rejected
  before engine execution; this narrow gRPC parser is not a general AQL
  authorization solution. `FullTextSearch` and sparse-only `HybridSearch`
  authorize their server-built query's exact requested collection.
- `VectorSearch` requires the exact grant and then resolves a provider through
  the host-owned `ScopedVectorReaderResolver`. The resolver accepts only the
  verified server tenant and authorized collection; no client index name or
  global provider fallback exists. `main_server` supplies the existing
  `ScopedVectorWriterRegistry`, whose exact bindings retain the configured
  `VectorIndexManager::initScoped()` instances. Unknown scope is
  `FAILED_PRECONDITION`; an explicit provider failure is `UNAVAILABLE` and
  returns no hits. `k=0` defaults to 10, negative or >1000 `k` values are
  invalid, and client `ef_search` overrides and `fetch_docs=true` are rejected.
  `FilteredVectorSearch` uses the same exact scoped resolver. It accepts a
  non-empty conjunction of exact top-level `AttributeFilter` predicates and
  passes a `themis_json_context_v1` evaluator into the provider's
  evaluator-aware search. Supported operators are `eq`, `ne`, `gt`, `gte`,
  `lt`, `lte`, and `in`; values are JSON scalars (or arrays of scalars for
  `in`). Unsupported operators, nested fields, malformed values, client
  `ef_search` overrides, and `fetch_docs=true` fail before provider resolution.
  Filtering is provider-internal; no global candidate generation or
  post-filter fallback exists. Bounded dense `HybridSearch` uses that exact
  provider, while its optional sparse component executes generated
  collection-bound AQL. Results are deduplicated by exact key and rank-fused
  deterministically. Dense-only requests do not require AQL; sparse-only
  requests still require it. Dense `fetch_docs=true`, client index selection,
  multi-collection search, and ANN production/benchmark gates remain
  unsupported. Sparse-only `fetch_docs=true` resolves every keyed hit from
  storage and only hydrates documents whose `tenant_id` is a non-empty exact
  match to the server-configured entity tenant; missing documents are omitted.
  `FullTextSearch fetch_docs=true` uses the same storage resolver and requires
  the AQL result's key and `tenant_id` to match the exact authorized identity.
  Missing/mismatched tenant metadata is `FAILED_PRECONDITION`; storage and
  decoding failures are `INTERNAL`; either clears all partial hits. Direct AQL
  JSON is never used as the full-text document attachment. Malformed AQL
  result shapes fail closed instead of fabricating score-shaped hits.
- `ThemisDBGrpcServiceFactory::withVectorIndex()` has intentionally been
  replaced by `withScopedVectorReaderResolver()`. Integrators must migrate to
  an exact host-owned resolver; retaining a global `IVectorIndex` would bypass
  the collection-bound candidate guarantee.
- The process-level test starts `themis_server`, verifies anonymous denial for
  all six RPCs, performs authenticated `ExecuteAQL` and `StreamAQL` reads with
  an exact grant, exercises listener-backed `FullTextSearch` and sparse-only
  `HybridSearch`, verifies ungranted collection reads are denied, seeds a valid
  generation-contract-bound scoped vector, and asserts dense-only and combined
  sparse+dense real gRPC hits.
  TLS/mTLS, certificate mapping, tenant-isolated storage, and listener
  deadline/cancellation coverage are not established by this test.
- `FullTextSearch` and the sparse AQL stage of `HybridSearch` call
  `IQueryEngine::execute(query, bind_vars_json, RequestContext, StopReason&)`.
  The default implementation is checkpoint-only (check before/after the legacy
  call, result discarded at the caller when a stop is observed); AQL engines that
  do not override it cannot be interrupted mid-call. Cooperative in-flight
  cancellation requires an override that polls `RequestContext::shouldStop()`.
  Any observed stop returns `CANCELLED`/`DEADLINE_EXCEEDED`, `success=false`
  and no hits. This cancellation behavior applies to sparse-only
  `HybridSearch`; `VectorSearch` and `FilteredVectorSearch` poll through their
  exact scoped provider, while dense hybrid remains disabled.
- Unary `ExecuteAQL` and server-streaming `StreamAQL` build a request context
  from the gRPC `ServerContext` (polled synchronously, no worker thread) and call
  the same context-aware `IQueryEngine::execute`. Order: transaction/empty-query/
  engine-wired checks (unchanged), stop check before dispatch, execute, stop
  check, then polling after JSON parsing and between rows. Cancellation maps to
  `CANCELLED` and deadline to `DEADLINE_EXCEEDED`; `ExecuteAQL` additionally
  returns `success=false`, an error code 499/408 and no rows (rows cleared on any
  stop), `StreamAQL` stops emitting rows and returns the status. A failed
  `writer->Write` returns the observed cancellation/deadline status, or
  `CANCELLED` if no stop reason is observed. Legacy synchronous engines remain
  checkpoint-only: a running call is not interrupted, only its result is
  discarded when a stop is observed afterwards. Bind variables are still not
  forwarded (`"{}"`), as before.
- HTTP search routes do not yet bind this gRPC request context; see the QRY-07
  status in `src/search/ROADMAP.md`.

## gRPC collection-bounded search availability

`VectorSearch`, `FilteredVectorSearch` and bounded dense `HybridSearch` now run
only through the exact host-configured scoped provider. Their document-fetch
paths remain fail-closed. Full-text and sparse-only hybrid document hydration
is available only for query results or stored records carrying the exact
server-configured `tenant_id`; tenantless and mismatched records fail without
partial hits and require explicit data migration. The remaining provider gates
cover complete writer/reader lifecycle, authoritative migration, generation
recovery and backend candidate isolation; see
[`SVR-GRPC-AQL-01`](../server/ROADMAP.md#in-progress).

The index now contains a strict version-1 ownership value codec at
`src/index/detail/vector_ownership_schema.h`. It encodes the exact
`(tenant_id, collection, logical_pk)` tuple as `TVOWN`, a big-endian schema
version, and length-prefixed components; missing, malformed, and unsupported
versions are rejected by the codec. The production `VectorIndexSinkAdapter`
now stores this value in `vector_ownership` with the vector entity using an
explicit operation context; focused RocksDB ingestion tests exercise storage
decode. Separately, `VectorIndexManager` add/update and manager-owned batch
writes compare incoming ownership with stored or pending ownership for the
same key, rejecting malformed metadata, owner changes, ownership removal and
adoption of a previously unowned record. This is a per-manager write guard:
it does not authenticate a first owner, coordinate concurrent managers or raw
writers, require ownership on an unowned first insert, or scope reads, restore,
rebuild, delete, cache or ANN candidate generation. Existing records are not
classified or migrated. Plain `VectorSearch` now uses the exact configured
scoped manager, while filtered-vector and dense hybrid search remain
unavailable. The scoped index core provides an exact-prefix snapshot-rebuild
path, but does not satisfy the broader full lifecycle gates.

## Transactional gRPC `BatchWrite`

- With a non-empty `transaction_id`, the batch is all-or-nothing: the service
  stops on the first invalid or failed item and rolls back the transaction.
  A confirmed rollback returns `success=false` and zero upsert/delete counts;
  an unconfirmed rollback is reported as an unknown storage outcome and must
  not be treated as safe to commit.
- On a successful transactional request, the counts report operations staged
  in the caller-owned transaction, not committed writes. They become durable
  only after the transaction manager confirms commit.
- Without a `transaction_id`, the adapter owns one tenant-bound transaction;
  successful counts are returned only after commit. Item failures roll back
  the batch instead of persisting partial direct-key writes.
- The current gRPC service has no transaction begin/commit/rollback RPCs.
  Transaction lifecycle remains owned by the embedding host/client integration;
  do not infer commit from a successful response carrying a caller transaction.

## Verified gRPC document identity and conditional mutations

Document CRUD, `BatchRead` and `BatchWrite` require exactly one
`authorization: Bearer <credential>` metadata entry. The adapter first verifies
static-token/JWT identity through `AuthMiddleware::authenticateCredential`,
then enforces `data:read` or `data:write` through `authorize`. Missing/invalid
credentials or an absent validator return `UNAUTHENTICATED`; missing scope and
transaction tenant mismatch return `PERMISSION_DENIED`. Validator exceptions
fail closed. Client principal/tenant/scope metadata is ignored; TLS/mTLS alone
never authorizes an operation.

`main_server` shares the HTTP server's configured middleware via
`getAuthMiddleware()`; an absent HTTP server leaves document access denied.
This host wiring compiled-source change is not a verified full-host TLS test.
The factory's default construction still denies document calls.

Create/update/delete and batch mutations use the shared transaction entity,
index and OCC path; no new writes use `collection/key` or separate `__ver/`
counters. Create rejects existing documents. Update honors `create_if_missing`;
positive document versions and delete `expected_version` must match or return
`ABORTED`. Negative versions are invalid. CRUD mutation responses carry the
shared post-mutation version (delete has no version response field).
Autocommit owns and finalizes a transaction; explicit transactions only stage.
Tenant-bearing reads without an explicit tenant transaction currently fail
closed with `FAILED_PRECONDITION`, rather than reading the global namespace.

Verified by real insecure TCP loopback (`127.0.0.1:0`) tests in
`test_api_grpc_batch_transaction.cpp`: anonymous/spoofed/duplicate credentials,
read-only writes, tenant mismatch, missing validator, authorized indexed
commit/rollback, tenant-isolated autocommit and stale update/delete followed by
reopen. Strict focused CTest passed in the existing Windows Debug build.
Full-host TLS/mTLS, resource policy/transaction principal ownership, CDC and
cross-transport reconciliation remain unverified; the roadmap stays open.

## Non-transactional gRPC document reads

`GetDocument` and `BatchRead` check `collection/key` first and only check
`entity:collection:key` when the direct key is absent. A direct value wins
even when both exist. When neither exists, `GetDocument` returns an application
404 and `BatchRead` includes the key in `missing_keys`. Storage read failures
and entity deserialization failures return gRPC `INTERNAL`, not a miss;
`BatchRead` does not return partial results on failure. Transactional reads
use a different path, and these rules do not reconcile HTTP's relational keys.

## Integration obligations and edge cases

- Check payload/path bounds and API-version/content-type requirements before dispatch where the shared policy applies.
- Treat unsupported version, malformed input, missing credentials, and unavailable adapter capability as explicit failures.
- `ITransportContract::capabilities()` defaults to `None`, and its default `classifyFailure()` returns `None` without validating input. Callers must inspect a concrete adapter and use `TransportContractValidator` or an enforcing policy; the default classification is not evidence that a request is valid.
- `TransportPolicyMiddleware` is opt-in. It checks request method/path presence and bounds, body size, a present API-version header, and Content-Type presence for non-empty POST/PUT/PATCH bodies. It does not validate the Content-Type value, header-value length, authentication, or authorization. Missing API-version headers are accepted.
- Test boundary values against the shared implementation using `tests/api/test_api_phase4_concurrency.cpp` and the nearest protocol test; use `test_api_otlp_exporter_config.cpp` for exporter bounds. `test_api_transport_hardening.cpp` exercises a fixture adapter, not `TransportPolicyMiddleware`.

## OTLP exporter configuration and recovery

`OtlpExporter` is disabled by default; `enqueue()` is a no-op while disabled. When enabled and
started, it uses a bounded queue and background flush thread. A full queue drops the oldest span
and increments the dropped-span count. A running `stop()` drains queued spans and joins the worker; when the exporter was never started, no export
is attempted. The current final drain can exceed `batch_size`, and `stop()` waits for its export
and retry work. Coordinate producers before shutdown: concurrent `enqueue()` calls after stopping
begins are not covered by a production lifecycle test and must not be assumed to be exported.
At maximum configuration, one batch can occupy the worker for up to 16 minutes (11 × 60-second
requests plus ten 30-second retry waits); shutdown can take longer when it drains queued data.

Construction rejects a zero queue or batch size, non-positive flush interval, timeout outside
1–60000 ms, retry count outside 0–10, and initial back-off outside 1–30000 ms. Per batch there
are at most 11 send attempts, with exponential back-off capped at 30000 ms. Invalid endpoint or
collector failures are reported through dropped counts/logs and do not fail the database
operation. Monitor `droppedSpanCount()`; exporter delivery is not an audit or database durability
signal.

See `IMPLEMENTATION.md` and `MODULE_GUIDE.md` for source navigation.
