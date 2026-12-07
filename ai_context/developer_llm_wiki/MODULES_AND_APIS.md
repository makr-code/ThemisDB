---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-07"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Modules and APIs

Datum: 2026-12-07
Status: Active

## Curated module contexts

- [Provider/Consumer Wiring Gaps](../../src/PROVIDER_CONSUMER_WIRING_GAPS.md) — 16 source-backed cross-module wiring gaps with issue-ready acceptance packets.
- [Analytics module context](ANALYTICS.md) — runtime capabilities, AutoML artifact boundaries, lineage limits, and test evidence.
- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts.
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [LLM-L-Wiki context](LLM_L_WIKI.md) — documentation-only path, absent runtime contract, and approval gates.
- [Excerpt module context](EXCERPT.md) — product-side knowledge entities, Developer Wiki separation, implementation limits, and host boundary.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits.
- [Storage module context](STORAGE.md) — component boundaries, contract-vs-evidence gaps, and focused test/benchmark limits.
- [Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md) — runtime architecture, configuration, build/test boundaries, and scanner/Doxygen evidence limits.
- [Maintenance module context](MAINTENANCE.md) — runtime API boundaries, schedule CRUD churn enforcement, persistence behavior, and benchmark evidence status.
- [ai_working module context](AI_WORKING.md) — no runtime API; artifact lifecycle, structural checks, compactor failure behavior, test limits, and workflow evidence.
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.
- [Metadata module context](METADATA.md) — schema override lifecycle, failure outcomes, and evidence limits.

### MCP runtime and interoperability

- HTTP and custom WebSocket reject JSON numbers outside the parser's range
  with JSON-RPC parse errors; process probes verify SDK error decoding and
  subsequent requests over HTTP/HTTPS and WS/WSS.
- The custom `/mcp/ws` transport rejects binary frames with an asynchronous
  WebSocket close code 1003 and a five-second accept/close handshake timeout.
  The configured assembled-message cap defaults to 1 MiB; the process probe
  verifies oversized messages close with code 1009. Process tests verify
  HTTP/HTTPS health remains responsive while two clients leave the close
  handshake unanswered and that stalled peers are disconnected; focused
  WebSocket authorization and shutdown tests also pass.
- In the develop-based Windows worktree, subscription shutdown before stream
  start now waits for the HTTP header and acknowledgment before writing
  completion, subject to the existing deadline. Focused TCP lifecycle tests
  and the MCP network and pinned SDK HTTP/TLS startup tests passed in an
  incremental Release build with strict dependency checks, but with settings
  differing from the full `windows-release` preset. See `src/server/API.md`.
- On 2026-11-27, the current Windows Release worktree passed all four pinned
  SDK/process CTests: HTTP/TLS interoperability and HTTP/TLS server startup.
  The process probes use the minimal profile and development HSM override;
  broader SDK coverage and production-preset interoperability remain open.
- A separate 2026-11-27 process smoke started the Release binary with the
  `standard` server profile and no development overrides; `/health` returned
  200 and authenticated HTTP `server/discover` succeeded. The build was
  test-enabled, not the `windows-release-production` preset; standard-profile
  TLS/SDK matrix, sustained load, and release sign-off remain open.
- On 2026-11-28, the Windows Debug modular build passed all four pinned SDK
  interoperability and server-startup CTests over HTTP and TLS using the
  configured `mcp==2.3.0` and `websockets==15.0.1` environment. The probes use
  the minimal profile and development HSM override; they are not production-
  profile or release-sign-off evidence.
- A separate `windows-release`-based server build and SDK process probes over
  HTTP and TLS passed with MCP and Office enabled. Process probes also exercised
  custom WebSocket discovery, tool calls, notification response suppression,
  authentication and Origin rejection over WS/WSS, and WSS certificate and
  hostname rejection using a separate WebSocket client.
  Local dependencies and
  compiler caches were reused, the encrypted user-storage plugin was disabled,
  and the probes used a minimal profile, development HSM override and
  `--allow-degraded-build`; this is not unmodified-preset or production-startup
  evidence.
- `EntityApiHandler` now requires authenticated entity CRUD to carry a
  verified tenant matching the database's configured sole tenant and an exact
  `PolicyEngine` grant for `collection:<table>` plus `read`, `write`, or
  `delete`; empty native policies fail closed unless the configured OPA
  evaluator returns an explicit allow, and admin has no implicit bypass.
  Unauthenticated CRUD requires explicit trusted single-tenant mode.
  The developer Compose service opts in while publishing only on loopback.
  Authenticated `/v2/documents` remains denied because raw import keys do not
  identify a canonical collection. This is one tenant per database, not
  per-record multi-tenant isolation; existing unscoped rows are owned by the
  configured database tenant, and other query, MCP, RPC, and direct-storage
  paths require separate review before claiming database-wide isolation.
- The `HttpServer`-owned network MCP registry removes raw
  `put_entity`/`get_entity`/`delete_entity` and `create_index`/`drop_index` at
  startup because they lack trusted tenant/collection authorization. Keep them
  disabled on network transports until canonical operations and delayed
  approval execution enforce trusted caller context; standalone MCP use is
  unchanged.
- Idle MCP SSE subscriptions recheck token and policy state every five seconds
  on a bounded eight-worker pool, off socket I/O threads. Authorizer dependencies
  must support concurrent calls. Callback execution is not preemptible, so the
  interval is not a strict revocation deadline.
- MCP network authorization retains the normal scope/policy decision and
  security-event audit while skipping `requireAccess()`'s separate diagnostic
  token-validation audit record. The 64-slot TCP capacity/disconnect-reuse test
  starts clients in batches of eight, checks capacity rejection and slot reuse,
  and verifies active-stream token revocation within ten seconds. It passed
  with eight authorization workers; the serialized-worker baseline exceeded
  the revocation bound by 4,243 ms. A separate simultaneous
  64-client admission test passed all acknowledgments and capacity rejection
  for client 65. A 64-stream TCP shutdown test passed with all completion
  events and server stop under five seconds. The complete MCP TCP/TLS network
  fixture CTest `test_mcp_network_server_FocusedTests` passed twice in the
  current Windows Release worktree (212.26 s and 141.77 s). These fixture
  results are not production-profile or sustained-load evidence. On
  2026-11-28 the Debug modular CTest passed 33 cases with strict evidence;
  its two disabled SDK probe fixtures did not run in that CTest.
- Windows stdio output cancellation now retries `CancelSynchronousIo` within
  the 250-ms stop-wait window to cover the race before `WriteFile` begins. The
  focused network target rebuilt successfully; all four stdio frame/EOF CTests
  passed, and the full-pipe stop/restart CTest passed ten consecutive runs.
  This bounds `stop()` but does not guarantee cancellation of the synchronous
  write: the process-wide worker can remain blocked until stdout is writable or
  closed. ThemisDB's Logger and GPU diagnostic console sinks use stderr; stdio
  startup also reroutes stdout sinks on the active default spdlog logger while
  retaining non-console sinks. Direct stdout writes and previously held custom
  logger instances remain outside this isolation boundary. On 2026-11-28,
  all four stdio frame cases and the backpressure CTest passed in the Windows
  Debug modular build.
- HTTP and custom WebSocket MCP dispatch pass the principal returned by the
  successful network authorization decision into delayed operation approvals.
  Pending approvals, approval/denial responses and configured audit events
  distinguish the verified requester from the operator; MCP arguments cannot
  supply that identity. This adds attribution, not tenant isolation or proof
  that requester and approver are different humans.
- Built-in operational authentication logs redact raw credential/scope values
  and provider exception details. Authorization audit records use generic
  resource labels and sanitized outcomes, not raw credential/scope values.
  On 2026-11-28 the Windows Debug modular AuthMiddleware (70 cases), auth
  audit logger (43 cases), and MCP HTTP approval (2 cases) CTests passed with
  strict evidence enabled. Direct handler logging coverage remains open.
- `HttpServer` constructs the shared `AuditLogger` and `AuditApiHandler` with
  hardcoded settings; `config/compliance/audit/audit.yaml` is not loaded by
  this production path. The file's buffer, async-forwarding, retry, and
  rate-limit settings are not effective host policy. Logger construction
  failure is warning-only, so the server can continue without an audit logger.
- Audit producers synchronously serialize, optionally encrypt, sign, extend
  the hash chain and append the primary JSONL record before optional SIEM
  forwarding. There is no queue or async batching; `max_queued_events` caps
  lifetime `entry_count`, not queue depth. `logEvent` does not return
  persistence status. PKI signing failure is not retried and the record is
  still persisted with `signature.ok=false`. Encrypted-mode signatures cover
  SHA-256 of `iv || ciphertext || tag`, not timestamp/category/chain/signature
  metadata; plaintext mode signs serialized JSON.
- `ofstream::flush()` is not stable-storage durability; production fsync is
  disabled, and the enabled sync result is ignored. Chain-state and secondary
  stream errors are not reliably propagated. Optional SIEM delivery is
  synchronous best effort without a durable retry queue. The primary append
  and chain-state update are not one atomic crash transaction.
- The HTTP audit reader reads primary JSONL directly and does not verify chain
  state or signatures; a missing file is empty success and decryption failure
  produces a placeholder. Plaintext writes use `payload.data_b64`, while the
  reader handles encrypted `ciphertext_b64` or a legacy string, so plaintext
  mode is incompatible with that reader. `audit:read` authorization is
  conditional on auth/policy configuration and is not a filesystem boundary.
- Modular builds register focused and `soak` audit CTests, including
  concurrent/high-volume cases; registration is not execution evidence. No
  runtime tests were run in this source trace. See the [utils API contract](../../src/utils/API.md),
  [utils architecture](../../src/utils/ARCHITECTURE.md),
  [security architecture](../../src/security/ARCHITECTURE.md), and
  [audit test registration](../../tests/audit/CMakeLists.txt). This remains
  curated `ai_context` content; generated wiki artifacts were not synchronized.

#### MCP tool-group implementation status (2026-12-01)

- Group 1 registers `kg_neighbours`, `kg_shortest_path` and
  `kg_node_properties`, but not the planned `kg_subgraph`. `max_nodes` is
  applied after the full query result returns; `max_hops` does not bound
  shortest-path execution. Focused graph-tool tests lack successful mapped
  results and positive work-limit coverage. See
  [SVR-MCP-GRAPH-01](../../src/server/ROADMAP.md#short-term-3-6-months);
  raw-key access in `kg_node_properties` remains a separate P0.
- Group 2 tools are registered but have no successful default retrieval path:
  semantic search passes bindings rejected by `toolQuery` (or fails without
  LLM support), so hybrid and RAG fail through their semantic dependency.
  Hybrid uses `CONTAINS` with a constant score rather than BM25; RAG does not
  call a reranker, and vector-index status is hardcoded `ready`. The 19 search
  unit cases are local calculations/JSON fixtures, not handler tests. See
  [SVR-MCP-VECTOR-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Cross-cutting dispatch currently advertises each `inputSchema` but does not
  validate tool arguments against it: only the top-level object shape is
  checked before calling the handler. Tests verify that shape and schema
  advertisement, not required/type/range constraints. See
  [SVR-MCP-TOOL-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Prompt argument schemas are transport-inconsistent: stdio/SSE/standalone
  WebSocket use `handleRequest`, while HTTP and HTTP-hosted WebSocket convert
  registered JSON-Schema objects into prompt descriptors. `prompts/get` does
  not validate declarations; `simple_query.limit` is integer-typed internally
  although prompt arguments are strings, and two other default prompts ignore
  their declared arguments. See
  [SVR-MCP-PROMPT-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Default MCP resource metadata lists raw operations removed from network MCP;
  resource reads wrap error-shaped schema output as successful content, and
  documented schema/stats URIs differ from registered URIs. The schema
  resource must share the HTTP metadata-authorization contract. See
  [SVR-MCP-RES-01](../../src/server/ROADMAP.md#short-term-3-6-months) and the
  server schema-authorization P0.
- MCP handshake capabilities differ across adapters: legacy `initialize`
  hardcodes protocol version `2024-11-05` and disables list-change flags;
  stateless dispatch rejects `initialize`; HTTP discovery advertises three
  list-change capabilities not present in the base discovery response. Tests
  do not pin cross-transport behavior, and the API specification describes
  initialize without this distinction. See
  [SVR-MCP-CAP-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- MCP `tools/list`, `resources/list` and `prompts/list` ignore cursor params,
  return whole registries without `nextCursor`, and construct responses under
  the shared registry mutex. There is no configured registration ceiling, so
  response allocation and registration blocking scale with registry growth.
  See [SVR-MCP-PAGE-01](../../src/server/ROADMAP.md#short-term-3-6-months) and
  the [MCP pagination contract](https://modelcontextprotocol.io/specification/2026-07-28/server/utilities/pagination).
- The base MCP `query` handler invokes `executeAql()` without request
  cancellation or `QueryResourceLimits`, returns full results, and the common
  tool dispatcher serializes them into text before outer JSON encoding. The
  query-limit helper checks after execution returns, so it alone does not bound
  backend work or peak result memory. See
  [SVR-MCP-QUERY-01](../../src/server/ROADMAP.md#short-term-3-6-months).
- Production MCP constructs separate storage/index/schema/query providers
  rather than using the host HTTP provider identities, supplies no
  transaction/mutation context, and does not attach its supported audit
  logger. Keep the network tool query-only with explicit DML rejection until
  canonical mutation wiring exists; audit-dependent operations must report
  provider absence rather than silently dropping events. See the MCP
  composition, DML, and audit tasks in
  [`src/server/ROADMAP.md`](../../src/server/ROADMAP.md). This manual note
  postdates the full-sync inventory in `WIKI_STATUS.json`.
- Group 3 plugin/model management tools are absent from default registration.
  `attachOrchestrator` adds only `llm_orchestrate` and `llm_list_modes`, has no
  inspected host call site, and the proposed MCP test file is absent. See
  [SVR-MCP-EXT-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 4 operations/monitoring tools are absent. HTTP monitoring, health and
  shard-repair surfaces are not MCP providers; proposed generic scopes do not
  match shard-repair scopes, and the planned test file is absent. See
  [SVR-MCP-OPS-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 5 update and backup tools are absent. `UpdateApiHandler` serves
  `UpdateChecker` status/check/configuration, not migration apply/rollback;
  storage and sharding restore-safety gates remain open. See
  [SVR-MCP-UPD-01 and SVR-MCP-BKP-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 6 audit/security tools are absent. The HTTP audit route does not bind
  request filters to caller identity, returns sensitive fields and reads the
  full log before paging; MCP handlers receive JSON, not trusted caller
  context. The proposed MCP audit test file and a `security_scan_status`
  provider are absent. See
  [SVR-MCP-SEC-01](../../src/server/ROADMAP.md#mid-term-6-12-months).
- Group 7 schema tools are registered but partial: schema diff returns empty
  deltas, validation checks required/null fields only, and explain returns an
  empty zero-cost plan. The separate schema-version/diff and AQL explain APIs
  are not connected. See
  [SVR-MCP-SCHEMA-01](../../src/server/ROADMAP.md#short-term-3-6-months).

### Index and process full-text path trace (2026-12-04)

The normal entity transaction path updates the relational row and
`SecondaryIndexManager` full-text postings, term frequencies and document
length in one RocksDB transaction. However, `createFulltextIndex()` refuses
populated tables rather than backfilling, and drop/recreate leaves scoring
keys behind. HTTP `POST /search/fulltext` and AQL `FULLTEXT()` call
`scanFulltextWithScores()` directly; neither uses `src/search/HybridSearch`.
The BM25 posting scans are checked, but metadata and per-key score reads are
statusless; all candidates are materialized and sorted before the output limit
is applied. Corpus size and average document length are query-token-union
estimates, not global statistics.

`ProcessModelManager` can optionally consume a separate `InvertedIndex`.
`setInvertedIndex()` creates metadata without backfill; save logs FTS failures
but can still succeed, search ignores the returned status, and archiving
deindexes before the save path indexes the archived model again. No production
host call to the optional setter was established in this trace. The standalone
index shares `ftidx:`/`fttf:`/`ftdlen:` keys with `SecondaryIndexManager` but
has its own `ftrev:` lifecycle and non-transactional mutations. The relevant
index lifecycle/read/rebuild work, HTTP request/resource budgets, and process
model lifecycle criteria are tracked in the linked module roadmaps above.

This is source evidence, not executed test, benchmark, host-wiring or
cross-tenant-isolation evidence. `WIKI_STATUS.json` was refreshed by the
2026-12-04 full sync; it now catalogs 9,618 sources.

### Secondary-index DDL and query availability (2026-12-04)

Regular, composite, sparse and range index creation backfills existing
relational entities with checked scans and publishes entries plus metadata and
active state in one RocksDB `WriteBatch`; unique builds check duplicates.
Geo, partial and full-text creation reject populated tables. This batch commit
does not fence concurrent writes across the preceding scan. Equality,
composite/partial, range and geo result scans return checked iterator errors
without partial keys, and QueryEngine propagates equality-scan errors; it does
not use the missing-index fallback after a scan error. Statusless metadata and
entity hydration reads, writer coordination, drop cleanup, rebuild recovery,
and O(N) build memory remain gaps.

The HTTP `POST /index/create` schema requires `field`, while
`IndexApiHandler` consumes `table` and `column`/`columns`; the route validates
before dispatch. The schema declares `options`, while full-text configuration
is read from `config`. It directly calls `SecondaryIndexManager`, maps all
create failures to HTTP 400, and has no verified table/tenant resource context
beyond the `index:write` route scope. Tests using table/column bodies are
source expectations, not evidence of a passing integration run. See
[`src/index/ARCHITECTURE.md`](../../src/index/ARCHITECTURE.md),
[`src/query/ARCHITECTURE.md`](../../src/query/ARCHITECTURE.md),
[`src/server/ARCHITECTURE.md`](../../src/server/ARCHITECTURE.md) and the
corresponding module roadmaps for acceptance criteria.

The same HTTP lifecycle is incomplete after creation: `/index/drop` exposes
only regular and range drop dispatch, while other type values call regular
drop; `/index/rebuild` calls void APIs and returns success plus statusless
stats even when the operation returns early. Manager-level drops leave some
index entries behind, and offline rebuild can leave a partial active index.
These are source findings, not executed HTTP or concurrency tests.

Index DDL is not a shared provider contract across transports. The local MCP
tool handlers call `SecondaryIndexManager`, but `HttpServer` unregisters
`create_index`/`drop_index` from network MCP. RPC create/drop only write/delete
`_idx_meta:` descriptors, which `get_index_operations` lists; no queryable
secondary index is installed by those RPC methods. The generic `IndexManager`
facade is separate and its adapter can overwrite/delete whole entities, hide
scan errors as empty results, and drop non-partial typed indexes through the
regular drop path. No production call to its secondary-index creator was found.
See the linked index and server architectures and roadmaps for the provider
map and required real-RocksDB parity evidence.

The query-consumer trace adds an important distinction: HTTP `IndexApiHandler`
and `QueryApiHandler` receive the same manager, while MCP AQL creates a
separate manager and `QueryEngine` over the same `RocksDBWrapper`; that wrapper
owns the shared secondary-index metadata cache, which DDL invalidates. RPC
`query`/`search`/`paginated_query` instead iterate collection keys and filter
directly. Its AQL-only fallback currently reports success with empty results
and a note rather than executing AQL. This is static source evidence only;
real-RocksDB cross-route DDL-to-query E2E verification remains open. See
[`src/server/API.md`](../../src/server/API.md#index-ddl-provider-boundary-across-transports)
and [`src/query/ARCHITECTURE.md`](../../src/query/ARCHITECTURE.md).

The HTTP-hosted MCP dispatcher passes a verified user ID into tool dispatch,
but the MCP `QueryEngine` is created without a collection access checker.
Network authorization for `mcp.request` therefore does not prove access to
the collection named by an AQL query (or SQL/Cypher transpiled to AQL).
Tenant-scoped identities are rejected; collection-scoped grants and denied
queries with zero backend reads remain acceptance gaps. See
[`src/server/ROADMAP.md`](../../src/server/ROADMAP.md#in-progress).

The ordinary HTTP query routes also have only route-level `data:read` gating:
`QueryApiHandler` constructs its engines without the optional collection
checker, and the query SSE endpoint delegates to the AQL handler. Its local
`requireAccess()` does not evaluate collection/resource policy. HTTP RAG
retrieval is a contrasting path that authorizes the requested collection and
installs a matching checker. The server and query roadmaps now separate
consumer wiring from core checker-coverage acceptance.


## include/acceleration/ai_hardware_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9ded277956ff475c`
- Titel: (binary or unreadable)

## include/acceleration/batch_validator.h
- Kategorie: modules_and_api
- Hash: `c5acdfb907f27ed0`
- Titel: (binary or unreadable)

## include/acceleration/break_even_validator.h
- Kategorie: modules_and_api
- Hash: `b9cfca072b47a842`
- Titel: (binary or unreadable)

## include/acceleration/compute_backend.h
- Kategorie: modules_and_api
- Hash: `3d2015eecd4b6cf6`
- Titel: (binary or unreadable)

## include/acceleration/compute_future.h
- Kategorie: modules_and_api
- Hash: `bf0a8d611a6da167`
- Titel: (binary or unreadable)

## include/acceleration/compute_graph.h
- Kategorie: modules_and_api
- Hash: `f790afc3b77f058d`
- Titel: (binary or unreadable)

## include/acceleration/cpu_backend.h
- Kategorie: modules_and_api
- Hash: `b862b4b7d05faa81`
- Titel: (binary or unreadable)

## include/acceleration/cuda_backend.h
- Kategorie: modules_and_api
- Hash: `a2e219e7f4790fc5`
- Titel: (binary or unreadable)

## include/acceleration/device_manager.h
- Kategorie: modules_and_api
- Hash: `09ff17cb8fa48e05`
- Titel: (binary or unreadable)

## include/acceleration/error_codes.h
- Kategorie: modules_and_api
- Hash: `8e9f401a9bd61216`
- Titel: (binary or unreadable)

## include/acceleration/error_context.h
- Kategorie: modules_and_api
- Hash: `b51c0f986b3c38bd`
- Titel: (binary or unreadable)

## include/acceleration/faiss_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `68b037b67ecd9946`
- Titel: (binary or unreadable)

## include/acceleration/fp16_vector_kernels.h
- Kategorie: modules_and_api
- Hash: `d967fab8304c8466`
- Titel: (binary or unreadable)

## include/acceleration/geo_acceleration_bridge.h
- Kategorie: modules_and_api
- Hash: `f9d309c844153744`
- Titel: (binary or unreadable)

## include/acceleration/graph_kernel_classification.h
- Kategorie: modules_and_api
- Hash: `004baf5766ec8eda`
- Titel: (binary or unreadable)

## include/acceleration/graphics_backends.h
- Kategorie: modules_and_api
- Hash: `dc29daf9e967a577`
- Titel: (binary or unreadable)

## include/acceleration/hip_backend.h
- Kategorie: modules_and_api
- Hash: `f450cfb7a8f77e9f`
- Titel: (binary or unreadable)

## include/acceleration/kernel_fallback_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9eb8d9563271b956`
- Titel: (binary or unreadable)

## include/acceleration/kernel_invocation.h
- Kategorie: modules_and_api
- Hash: `e6f0c563429353e5`
- Titel: (binary or unreadable)

## include/acceleration/kernel_registry.h
- Kategorie: modules_and_api
- Hash: `addaf447abf1581b`
- Titel: (binary or unreadable)

## include/acceleration/metrics/backend_metrics.h
- Kategorie: modules_and_api
- Hash: `d4cb5774193a7833`
- Titel: (binary or unreadable)

## include/acceleration/metrics/metrics_collector.h
- Kategorie: modules_and_api
- Hash: `4983ccefff0c28b8`
- Titel: (binary or unreadable)

## include/acceleration/multi_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `79bbd889ea4fc42d`
- Titel: (binary or unreadable)

## include/acceleration/nccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `b5f0a349f28550d3`
- Titel: (binary or unreadable)

## include/acceleration/opencl_backend.h
- Kategorie: modules_and_api
- Hash: `75013ffd8fb584af`
- Titel: (binary or unreadable)

## include/acceleration/plugin_loader.h
- Kategorie: modules_and_api
- Hash: `8d21c5b6d7d0baa2`
- Titel: (binary or unreadable)

## include/acceleration/plugin_security.h
- Kategorie: modules_and_api
- Hash: `4d826abe959e5ef4`
- Titel: (binary or unreadable)

## include/acceleration/quantized_backend.h
- Kategorie: modules_and_api
- Hash: `27add24a15f75b3e`
- Titel: (binary or unreadable)

## include/acceleration/raii/cuda_raii.h
- Kategorie: modules_and_api
- Hash: `aeb6eb52140c845b`
- Titel: (binary or unreadable)

## include/acceleration/raii/hip_raii.h
- Kategorie: modules_and_api
- Hash: `cf0c721b1563be9a`
- Titel: (binary or unreadable)

## include/acceleration/raii/opencl_raii.h
- Kategorie: modules_and_api
- Hash: `030f0ba838c178dc`
- Titel: (binary or unreadable)

## include/acceleration/raii/vulkan_raii.h
- Kategorie: modules_and_api
- Hash: `c69316917e378897`
- Titel: (binary or unreadable)

## include/acceleration/rccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `e26bc97cdb5c33a0`
- Titel: (binary or unreadable)

## include/acceleration/shader_integrity.h
- Kategorie: modules_and_api
- Hash: `2b551446cd8a622f`
- Titel: (binary or unreadable)

## include/acceleration/tensor_core_matmul.h
- Kategorie: modules_and_api
- Hash: `cb373064a51b6e73`
- Titel: (binary or unreadable)

## include/acceleration/vec_knn.h
- Kategorie: modules_and_api
- Hash: `f883a9f705f215f3`
- Titel: (binary or unreadable)

## include/acceleration/vllm_resource_manager.h
- Kategorie: modules_and_api
- Hash: `d263fca11564dccc`
- Titel: (binary or unreadable)

## include/acceleration/vulkan_backend.h
- Kategorie: modules_and_api
- Hash: `225aa9d1b6a1df23`
- Titel: (binary or unreadable)

## include/acceleration/zluda_backend.h
- Kategorie: modules_and_api
- Hash: `87f78bd45bceb0c8`
- Titel: (binary or unreadable)

## include/access_model/access_coordinator.h
- Kategorie: modules_and_api
- Hash: `c54a9132104d28ec`
- Titel: (binary or unreadable)

## include/access_model/access_metrics.h
- Kategorie: modules_and_api
- Hash: `1826165720ef8612`
- Titel: (binary or unreadable)

## include/access_model/access_model_logging.h
- Kategorie: modules_and_api
- Hash: `bb64851d41e1ce5e`
- Titel: (binary or unreadable)

## include/access_model/access_model_trace.h
- Kategorie: modules_and_api
- Hash: `2ea837b9839f0ba0`
- Titel: (binary or unreadable)

## include/access_model/access_tier_interface.h
- Kategorie: modules_and_api
- Hash: `b9926ccd1179b1ce`
- Titel: (binary or unreadable)

## include/access_model/age_based_policy.h
- Kategorie: modules_and_api
- Hash: `7713f39670d962ee`
- Titel: (binary or unreadable)

## include/access_model/promotion_demotion.h
- Kategorie: modules_and_api
- Hash: `8e9e412e779eac35`
- Titel: (binary or unreadable)

## include/agent_skills/skill_registry.h
- Kategorie: modules_and_api
- Hash: `b84d0565e4a1bf68`
- Titel: (binary or unreadable)

## include/ai/ai_plugin_generator.h
- Kategorie: modules_and_api
- Hash: `cd95bd6407ce8f0c`
- Titel: (binary or unreadable)

## include/ai/cai_ethics_integration.h
- Kategorie: modules_and_api
- Hash: `0230d714a1fdf7a4`
- Titel: (binary or unreadable)

## include/analytics/aggregation.h
- Kategorie: modules_and_api
- Hash: `849a2e1ad977cd5e`
- Titel: (binary or unreadable)

## include/analytics/analytics_api_contract.h
- Kategorie: modules_and_api
- Hash: `c482d11eba0cc2ac`
- Titel: (binary or unreadable)

## include/analytics/analytics_engine.h
- Kategorie: modules_and_api
- Hash: `87210f3a17291a86`
- Titel: (binary or unreadable)

## include/analytics/analytics_export.h
- Kategorie: modules_and_api
- Hash: `06195b731a43f68b`
- Titel: (binary or unreadable)

## include/analytics/anomaly_detection.h
- Kategorie: modules_and_api
- Hash: `df30ab9f72cfe3f2`
- Titel: (binary or unreadable)

## include/analytics/arrow_export.h
- Kategorie: modules_and_api
- Hash: `6388988c127d80c9`
- Titel: (binary or unreadable)

## include/analytics/arrow_flight.h
- Kategorie: modules_and_api
- Hash: `3aca4b0d04e35ce6`
- Titel: (binary or unreadable)

## include/analytics/automl.h
- Kategorie: modules_and_api
- Hash: `c00c68e9ccb1c54e`
- Titel: (binary or unreadable)

## include/analytics/cep_engine.h
- Kategorie: modules_and_api
- Hash: `f6bd2b0a2e239e4d`
- Titel: (binary or unreadable)

## include/analytics/columnar_execution.h
- Kategorie: modules_and_api
- Hash: `03fde147aeac6c39`
- Titel: (binary or unreadable)

## include/analytics/connection_guard.h
- Kategorie: modules_and_api
- Hash: `08cec65cc24f0d3f`
- Titel: (binary or unreadable)

## include/analytics/detail/lru_cache.h
- Kategorie: modules_and_api
- Hash: `fa20c9fdc1cb6a30`
- Titel: (binary or unreadable)

## include/analytics/detail/memory_pool.h
- Kategorie: modules_and_api
- Hash: `a337162b10884d52`
- Titel: (binary or unreadable)

## include/analytics/detail/ring_buffer.h
- Kategorie: modules_and_api
- Hash: `23447572ceeabdba`
- Titel: (binary or unreadable)

## include/analytics/detail/stats.h
- Kategorie: modules_and_api
- Hash: `61120425903874a6`
- Titel: (binary or unreadable)

## include/analytics/diff_engine.h
- Kategorie: modules_and_api
- Hash: `87ac07d7fb7425a6`
- Titel: (binary or unreadable)

## include/analytics/distributed_analytics.h
- Kategorie: modules_and_api
- Hash: `55dd7a3067ba7a7b`
- Titel: (binary or unreadable)

## include/analytics/expert_system_engine.h
- Kategorie: modules_and_api
- Hash: `78121c564dd71def`
- Titel: (binary or unreadable)

## include/analytics/forecasting.h
- Kategorie: modules_and_api
- Hash: `839be65d1e032360`
- Titel: (binary or unreadable)

## include/analytics/incremental_view.h
- Kategorie: modules_and_api
- Hash: `d2a9d078af8a1270`
- Titel: (binary or unreadable)

## include/analytics/jit_aggregation.h
- Kategorie: modules_and_api
- Hash: `44e0ab6c6374258a`
- Titel: (binary or unreadable)

## include/analytics/knowledge_base.h
- Kategorie: modules_and_api
- Hash: `3175752c4f7a0b6e`
- Titel: (binary or unreadable)

## include/analytics/llm_process_analyzer.h
- Kategorie: modules_and_api
- Hash: `ef291e9bb46be66f`
- Titel: (binary or unreadable)

## include/analytics/lora_pattern_classifier.h
- Kategorie: modules_and_api
- Hash: `b745144de43a1310`
- Titel: (binary or unreadable)

## include/analytics/ml_serving.h
- Kategorie: modules_and_api
- Hash: `9c3f5abc96a99b08`
- Titel: (binary or unreadable)

## include/analytics/model_serving.h
- Kategorie: modules_and_api
- Hash: `02d10ddb16ead356`
- Titel: (binary or unreadable)

## include/analytics/nlp_text_analyzer.h
- Kategorie: modules_and_api
- Hash: `7cf645626f75630c`
- Titel: (binary or unreadable)

## include/analytics/olap.h
- Kategorie: modules_and_api
- Hash: `73b84887e37722c1`
- Titel: (binary or unreadable)

## include/analytics/process_mining.h
- Kategorie: modules_and_api
- Hash: `eaa1f7ecbcb09b3e`
- Titel: (binary or unreadable)

## include/analytics/process_pattern_matcher.h
- Kategorie: modules_and_api
- Hash: `6f1474086e2a0fde`
- Titel: (binary or unreadable)

## include/analytics/result_aggregator.h
- Kategorie: modules_and_api
- Hash: `8bd94b35c43aaafb`
- Titel: (binary or unreadable)
