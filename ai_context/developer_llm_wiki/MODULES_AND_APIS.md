---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Modules and APIs

Datum: 2026-11-30
Status: Active

Inventory hashes below are historical snapshot values, not verified hashes of
the merged worktree. See [WIKI_DELTA_REPORT.md](WIKI_DELTA_REPORT.md).

## Curated module contexts

- [Analytics module context](../../src/analytics/ARCHITECTURE.md) — OLAP, streaming/CEP, process mining, forecasting, anomaly detection and model serving as typed provider/consumer planes. The [API contract](../../src/analytics/API.md) distinguishes aggregate status, partial distributed results, optional backend capability and bounded execution. Source-verified gaps remain in AQL process-mining registration/completeness, ML-serving queue/cancellation semantics and forecast model identity/persistence; the [analytics roadmap](../../src/analytics/ROADMAP.md) makes these acceptance cases explicit. This entry is source-backed module context, not evidence that benchmarks or representative hardware gates have passed.
- The Excerpt [build and ownership inventory](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot) records a tracked-file versus documented private-submodule mismatch and source-level core/plugin test coupling. Ownership, supported plugin placement and actual configured build evidence remain open; the inventory does not relocate sources or refresh this wiki snapshot.
- [Proposed Excerpt knowledge entities](../../docs/architecture/ADR-excerpt-knowledge-entities.md) and [separate base/profile/evidence/skill data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md) — a dedicated `KnowledgeBaseEntity` is distinct from storage `BaseEntity`, accounts, tenants, workspaces and page/chunk/claim records. The ADR records separate `excerpt` and `agent_skills` module boundaries with host-coordinated integration; bindings may reference admitted skill revisions but do not grant access or create a direct module dependency. Target topology, operation boundaries, cutover/rollback and gate evidence remain proposals, not runtime guarantees. Naming, data mapping, authorization and implementation remain open in the [Excerpt module migration backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal) and [Agent Skills extraction plan](../../src/llm/ROADMAP.md#agent-skills-module-extraction); this curated entry does not refresh the historical inventory snapshot.
- [Provider/consumer documentation standard](../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md#provider-and-consumer-boundaries) and [modular server rollout plan](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md) — proposed migration. Core, trust/host, query/data and distributed/execution infrastructure modules have representative source-backed boundary sections; human review, implementation/security evidence, plugin admission, native isolation and transport migration remain open. The [cache roadmap](../../src/cache/ROADMAP.md) tracks an auth-initialization gap in the current cache-admin handler; the [RAG roadmap](../../src/rag/ROADMAP.md) tracks trusted context across published retrieval paths. The [maintenance roadmap](../../src/maintenance/ROADMAP.md) tracks in-flight callback lifetime and the [scheduler roadmap](../../src/scheduler/ROADMAP.md) tracks sandbox-launch failure behavior.
- AI and model integration architecture pages also have representative boundary sections; the [LLM streaming roadmap](../../src/llm_streaming/ROADMAP.md) tracks direct-route and publication gaps and the [llama.cpp roadmap](../../src/llama_cpp/ROADMAP.md) tracks loading and concurrent lifetime gaps. These pages distinguish documentation-only paths, simulation and fixtures from real model and host evidence.
- The ingestion, operations and remaining module architecture pages now also contain representative boundaries. The [ingestion roadmap](../../src/ingestion/ROADMAP.md) tracks native step lifetime and admission; the [exporters roadmap](../../src/exporters/ROADMAP.md) tracks cursor policy and trusted identity. Human review and implementation evidence remain open.
- The [HTTP/MCP stats candidate inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#stats-candidate-inventory) records different data providers, result shapes and access boundaries; a shared vertical slice has not been selected. The [metadata roadmap](../../src/metadata/ROADMAP.md) tracks a source-based stale-cache read race risk.
- [Schema candidate inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-candidate-inventory) — HTTP and MCP call the same metadata operation through separate caches; their authorization and response contracts differ. Snapshot consistency, cache concurrency and real-ingress policy evidence remain open.
- [RPC/wire schema inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-across-rpc-and-wire) — the inspected built-in contracts have no full-schema operation; host-provided RPC services and indirect queries need separate verification. The [themis roadmap](../../src/themis/ROADMAP.md) tracks Protobuf-wire authentication before backend dispatch.
- [Entity-read inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#entity-read-inventory) — current transports use different keyspaces and error shapes; a registered MCP graph tool also calls the raw entity helper despite named-tool removal. Authorization and data-migration evidence remain open.
- [Entity-write inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#entity-write-inventory) — transport writes have different key, index and transaction semantics. HTTP protected fields can flow in original request form into CDC/logical WAL, while gRPC conditional/version behavior needs remediation; deployment exposure and runtime evidence remain open.
- The [transaction roadmap](../../src/transaction/ROADMAP.md) tracks mixed named/unnamed savepoint stack consistency, rollback bookkeeping, SAGA effects and a dedicated CTest registration gap; these are source-derived risks awaiting runtime verification.
- Transaction finalization and move assignment have additional source-derived ownership, cleanup and outcome-accounting risks; the [transaction](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) roadmaps track their contracts and real-ingress tests.
- The [local recovery task](../../src/transaction/ROADMAP.md) distinguishes RocksDB WAL from the optional transaction helper log, records missing production operation-log callers and fail-closed/restart gaps, and requires real process-crash evidence. The [storage roadmap](../../src/storage/ROADMAP.md) tracks effective WAL/sync configuration.
- [Cross-path mutation and batch risks](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#cross-path-mutation-and-batch-risks) — source paths can expose stale representations and commit parts of failed HTTP batch operations; staged uniqueness, batch encryption and geo effects require real-ingress evidence.
- [Transaction roadmap](../../src/transaction/ROADMAP.md) — bulk/OCC mutation bookkeeping, read-only transition and cross-writer OCC version consistency need real-RocksDB verification. Transaction index uniqueness scans exclude staged entries; sparse/partial unique checks lack the regular/composite sentinel.
- The [index roadmap](../../src/index/ROADMAP.md) also tracks fail-closed index-metadata validation, TTL overflow and explicit chunked-bulk progress; source inspection is not execution evidence.
- The [index lifecycle](../../src/index/ARCHITECTURE.md#secondary-index-lifecycle-boundary) and [query roadmap](../../src/query/ROADMAP.md) track backfill, rebuild publication and query availability across concurrent writers; these remain source-derived risks.
- The [index read boundary](../../src/index/ARCHITECTURE.md#index-read-error-boundary) and [query roadmap](../../src/query/ROADMAP.md) track checked scan outcomes and hybrid prefilter error propagation; successful empty/partial candidate sets are not evidence of complete reads.
- The [search secondary-index consumer boundary](../../src/search/ARCHITECTURE.md#secondary-index-consumer-boundary) tracks facet completeness, primary-key entity reads, and error-carrying adapter/autocomplete contracts; the [search API contract](../../src/search/API.md#secondary-index-backed-facets-and-autocomplete) records current behavior, not runtime verification.
- HTTP search ingress currently has separate request-budget and degraded-empty-result gaps; see the [search API contract](../../src/search/API.md#http-search-ingress-notes) and [search roadmap](../../src/search/ROADMAP.md). Native plugin instance lifetime, `void*` capability access and the distinct typed factory registry are tracked in the [plugin roadmap](../../src/plugins/ROADMAP.md).
- The [graph mutation-to-traversal boundary](../../src/graph/ARCHITECTURE.md#edge-mutation-to-traversal-boundary) distinguishes unscoped and graph-scoped keys, manager commit from HTTP's redundant write, rejected refresh/transaction consumers and precommit topology publication. [GR-EDGE-01–04](../../src/graph/ROADMAP.md#edge-mutation-and-traversal-contract) track the resulting ownership, replacement and actual-consumer budget contracts; no runtime reproduction is claimed.
- The [content architecture](../../src/content/ARCHITECTURE.md) and [content roadmap](../../src/content/ROADMAP.md) track content/chunk/index publication, replacement/deletion cleanup, ingest/query model-generation binding and stream representation/failure differences. The [functional contract inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#graph-and-content-functional-contracts) connects these providers and consumers without assuming a shared batch or embedding backend.
- [CDC architecture and roadmap](../../src/cdc/ARCHITECTURE.md) — source capture,
  sequence/replay and consumer-offset boundaries; contract conformance remains
  open and declarations are not execution evidence. Optional buffer ordering,
  failure handoff, memory bounds and callback locking need real-DB validation.
- The [CDC-to-incremental-view](../../src/cdc/ROADMAP.md) and [analytics](../../src/analytics/ROADMAP.md) tasks track snapshot formats, replay identity, in-memory aggregate correctness and typed grouping; no automatic production wiring was found in the inspected source.
- The [analytics diff](../../src/analytics/ROADMAP.md), [transaction merge](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) tasks track incomplete history, branch lineage and merge outcomes; the current merge apply path appends CDC events rather than primary/index mutations.
- The [storage PITR](../../src/storage/ROADMAP.md), [snapshot-tag](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) tasks distinguish feed replay from RocksDB WAL, metadata tags from backups, and actual data recovery from success-shaped results.
- The [storage backup](../../src/storage/ROADMAP.md) and [sharding backup](../../src/sharding/ROADMAP.md) tasks distinguish real checkpoints from verified recoverable chains, configurable protection and remote delivery, safe cutover, and independently captured/restored shards.
- The [server roadmap](../../src/server/ROADMAP.md) treats MCP backup tools and their confirmation guard as planned, not built-in; dynamic host registration is a separate capability.
- [API transport architecture](../../src/api/ARCHITECTURE.md) — CDC and
  GraphQL WebSocket component boundaries, wiring and callback-lifetime gaps.
- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts.
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- The [Excerpt migration contract gate EXC-02](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal) tracks multi-source publication fencing, retry outcomes and in-flight disclosure boundaries. These remain design prerequisites, not implemented Excerpt guarantees.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries.
- [Tensor module architecture](../../src/tensor/ARCHITECTURE.md), [API contract](../../src/tensor/API.md), and [roadmap](../../src/tensor/ROADMAP.md) — index persistence/deletion, adapter-to-graph consistency, and local-versus-remote retrieval boundaries; source docs are canonical and the current wiki snapshot is historical.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence.
- [Timeseries functional contracts](../../src/timeseries/ARCHITECTURE.md) distinguish direct HTTP storage from separately activated buffering, raw/chunk sample identity, derived-data watermarks and retention coverage. [TS-PUB-01, TS-DATA-01, TS-AGG-01 and TS-RET-01](../../src/timeseries/ROADMAP.md) track acknowledgement, representation, aggregate-progress and cleanup gaps; no runtime or benchmark result is implied.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits. The [temporal architecture](../../src/temporal/ARCHITECTURE.md) and [TEMP-B01–04 backlog](../../src/temporal/ROADMAP.md) distinguish optional persisted HLC events from in-memory validity intervals, tenant-scoped history lookup, index/cache freshness and retention/snapshot consistency. The [cross-module inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#time-series-and-historical-read-contracts) connects these time domains without assuming interchangeable providers or durable in-memory snapshots.
- [Storage module context](STORAGE.md) — component boundaries, contract-vs-evidence gaps, and focused test/benchmark limits.
- [Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md) — runtime architecture, configuration, build/test boundaries, and scanner/Doxygen evidence limits.
- [Maintenance module context](MAINTENANCE.md) — runtime API boundaries, schedule CRUD churn enforcement, persistence behavior, and benchmark evidence status.
- [ai_working module context](AI_WORKING.md) — no runtime API; artifact lifecycle, structural checks, compactor failure behavior, test limits, and workflow evidence.
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.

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
- `EntityApiHandler` uses the canonical entity representation and index path,
  but its current access check enforces scopes rather than collection policy
  and does not propagate tenant identity. Switching the MCP raw entity tools
  to this handler alone would not satisfy trusted tenant authorization.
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
- `HttpServer` selects encrypted audit payloads only when the build enables
  field encryption. Builds without that feature explicitly use plaintext
  payload mode with hash chaining and optional PKI signing; encryption failures in editions
  with that feature still reject events without plaintext fallback. Encryption
  failure diagnostics go to stderr rather than the unencrypted, unchained audit
  log path. Audit chain state advances after a serialized primary append, but
  the log and chain-state files are not an atomic crash transaction. The server
  currently hardcodes these settings instead of loading `config/audit.yaml`.
- Modular builds register the audit integrity suite as separate focused and
  `soak` CTests. The latter runs concurrent and high-volume cases.


## include/acceleration/ai_hardware_dispatcher.h
- Kategorie: modules_and_api
- Hash: `8bc387f785588675`
- Titel: (binary or unreadable)

## include/acceleration/batch_validator.h
- Kategorie: modules_and_api
- Hash: `55efab38ef468cf7`
- Titel: (binary or unreadable)

## include/acceleration/break_even_validator.h
- Kategorie: modules_and_api
- Hash: `50fb6d0e555a21cf`
- Titel: (binary or unreadable)

## include/acceleration/compute_backend.h
- Kategorie: modules_and_api
- Hash: `5ff2ba20ae8a3aed`
- Titel: (binary or unreadable)

## include/acceleration/compute_future.h
- Kategorie: modules_and_api
- Hash: `eafdc8fd81b007c6`
- Titel: (binary or unreadable)

## include/acceleration/compute_graph.h
- Kategorie: modules_and_api
- Hash: `e97a1a68c4a61ee8`
- Titel: (binary or unreadable)

## include/acceleration/cpu_backend.h
- Kategorie: modules_and_api
- Hash: `989b540fc9d84f03`
- Titel: (binary or unreadable)

## include/acceleration/cuda_backend.h
- Kategorie: modules_and_api
- Hash: `e17c1f5159d5f551`
- Titel: (binary or unreadable)

## include/acceleration/device_manager.h
- Kategorie: modules_and_api
- Hash: `cf1580b0e35c0489`
- Titel: (binary or unreadable)

## include/acceleration/error_codes.h
- Kategorie: modules_and_api
- Hash: `ca96dc5e6789dd4d`
- Titel: (binary or unreadable)

## include/acceleration/error_context.h
- Kategorie: modules_and_api
- Hash: `c81193b4ff3bbfb4`
- Titel: (binary or unreadable)

## include/acceleration/faiss_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `aa540c54d4b05d73`
- Titel: (binary or unreadable)

## include/acceleration/fp16_vector_kernels.h
- Kategorie: modules_and_api
- Hash: `ea6049fe6eed8ea6`
- Titel: (binary or unreadable)

## include/acceleration/geo_acceleration_bridge.h
- Kategorie: modules_and_api
- Hash: `3fa350950dde91c3`
- Titel: (binary or unreadable)

## include/acceleration/graph_kernel_classification.h
- Kategorie: modules_and_api
- Hash: `feda34dbfecf9d8b`
- Titel: (binary or unreadable)

## include/acceleration/graphics_backends.h
- Kategorie: modules_and_api
- Hash: `7e70645e9125c044`
- Titel: (binary or unreadable)

## include/acceleration/hip_backend.h
- Kategorie: modules_and_api
- Hash: `077e8bbae5119e50`
- Titel: (binary or unreadable)

## include/acceleration/kernel_fallback_dispatcher.h
- Kategorie: modules_and_api
- Hash: `9eb8d9563271b956`
- Titel: (binary or unreadable)

## include/acceleration/kernel_invocation.h
- Kategorie: modules_and_api
- Hash: `a0a2fbd3c390290b`
- Titel: (binary or unreadable)

## include/acceleration/kernel_registry.h
- Kategorie: modules_and_api
- Hash: `addaf447abf1581b`
- Titel: (binary or unreadable)

## include/acceleration/metrics/backend_metrics.h
- Kategorie: modules_and_api
- Hash: `dc88679841bcaec1`
- Titel: (binary or unreadable)

## include/acceleration/metrics/metrics_collector.h
- Kategorie: modules_and_api
- Hash: `1087181861acc594`
- Titel: (binary or unreadable)

## include/acceleration/multi_gpu_backend.h
- Kategorie: modules_and_api
- Hash: `85b547a905748ccb`
- Titel: (binary or unreadable)

## include/acceleration/nccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `072faea9d9c9b871`
- Titel: (binary or unreadable)

## include/acceleration/opencl_backend.h
- Kategorie: modules_and_api
- Hash: `1e9c5ab8e79b440a`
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
- Hash: `9c965a8cfb3f82f6`
- Titel: (binary or unreadable)

## include/acceleration/raii/cuda_raii.h
- Kategorie: modules_and_api
- Hash: `20d9c2af7b431376`
- Titel: (binary or unreadable)

## include/acceleration/raii/hip_raii.h
- Kategorie: modules_and_api
- Hash: `4c314569215de785`
- Titel: (binary or unreadable)

## include/acceleration/raii/opencl_raii.h
- Kategorie: modules_and_api
- Hash: `6135da1115dd7ec5`
- Titel: (binary or unreadable)

## include/acceleration/raii/vulkan_raii.h
- Kategorie: modules_and_api
- Hash: `1d2433f6fd5c4c5a`
- Titel: (binary or unreadable)

## include/acceleration/rccl_vector_backend.h
- Kategorie: modules_and_api
- Hash: `2bf57c8792690e8b`
- Titel: (binary or unreadable)

## include/acceleration/shader_integrity.h
- Kategorie: modules_and_api
- Hash: `3af1ff3d9ee801a8`
- Titel: (binary or unreadable)

## include/acceleration/tensor_core_matmul.h
- Kategorie: modules_and_api
- Hash: `c30446d271b0d574`
- Titel: (binary or unreadable)

## include/acceleration/vec_knn.h
- Kategorie: modules_and_api
- Hash: `b3d25d6e233f95b4`
- Titel: (binary or unreadable)

## include/acceleration/vllm_resource_manager.h
- Kategorie: modules_and_api
- Hash: `4ba45e95cf2fba44`
- Titel: (binary or unreadable)

## include/acceleration/vulkan_backend.h
- Kategorie: modules_and_api
- Hash: `2781ec30c3c6f292`
- Titel: (binary or unreadable)

## include/acceleration/zluda_backend.h
- Kategorie: modules_and_api
- Hash: `8e1f7364c1de4788`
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
- Hash: `b2e467444085e683`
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
- Hash: `71a4e1b6b3187a41`
- Titel: (binary or unreadable)

## include/analytics/anomaly_detection.h
- Kategorie: modules_and_api
- Hash: `3595a3c7c52fc182`
- Titel: (binary or unreadable)

## include/analytics/arrow_export.h
- Kategorie: modules_and_api
- Hash: `b0849764e05947a7`
- Titel: (binary or unreadable)

## include/analytics/arrow_flight.h
- Kategorie: modules_and_api
- Hash: `67caf72c8c3c872e`
- Titel: (binary or unreadable)

## include/analytics/automl.h
- Kategorie: modules_and_api
- Hash: `b25ca554c4fc9a8e`
- Titel: (binary or unreadable)

## include/analytics/cep_engine.h
- Kategorie: modules_and_api
- Hash: `de9fac3c60e491c0`
- Titel: (binary or unreadable)

## include/analytics/columnar_execution.h
- Kategorie: modules_and_api
- Hash: `36a4f45cfe2a6c81`
- Titel: (binary or unreadable)

## include/analytics/connection_guard.h
- Kategorie: modules_and_api
- Hash: `08cec65cc24f0d3f`
- Titel: (binary or unreadable)

## include/analytics/detail/lru_cache.h
- Kategorie: modules_and_api
- Hash: `cd53dc43990ac809`
- Titel: (binary or unreadable)

## include/analytics/detail/memory_pool.h
- Kategorie: modules_and_api
- Hash: `a337162b10884d52`
- Titel: (binary or unreadable)

## include/analytics/detail/ring_buffer.h
- Kategorie: modules_and_api
- Hash: `e6b43e78f0d2c504`
- Titel: (binary or unreadable)

## include/analytics/detail/stats.h
- Kategorie: modules_and_api
- Hash: `e747288d4e30b7be`
- Titel: (binary or unreadable)

## include/analytics/diff_engine.h
- Kategorie: modules_and_api
- Hash: `f3cfb745250625af`
- Titel: (binary or unreadable)

## include/analytics/distributed_analytics.h
- Kategorie: modules_and_api
- Hash: `55dd7a3067ba7a7b`
- Titel: (binary or unreadable)

## include/analytics/expert_system_engine.h
- Kategorie: modules_and_api
- Hash: `24abe1f6a0038d12`
- Titel: (binary or unreadable)

## include/analytics/forecasting.h
- Kategorie: modules_and_api
- Hash: `fc922e99bdee835a`
- Titel: (binary or unreadable)

## include/analytics/incremental_view.h
- Kategorie: modules_and_api
- Hash: `65cce7e6e2821602`
- Titel: (binary or unreadable)

## include/analytics/jit_aggregation.h
- Kategorie: modules_and_api
- Hash: `654de7eca31b74b2`
- Titel: (binary or unreadable)

## include/analytics/knowledge_base.h
- Kategorie: modules_and_api
- Hash: `69ebd1b4ad5d1749`
- Titel: (binary or unreadable)

## include/analytics/llm_process_analyzer.h
- Kategorie: modules_and_api
- Hash: `ef291e9bb46be66f`
- Titel: (binary or unreadable)

## include/analytics/lora_pattern_classifier.h
- Kategorie: modules_and_api
- Hash: `7338f63565917698`
- Titel: (binary or unreadable)

## include/analytics/ml_serving.h
- Kategorie: modules_and_api
- Hash: `17a3cd230258673f`
- Titel: (binary or unreadable)

## include/analytics/model_serving.h
- Kategorie: modules_and_api
- Hash: `424d84e921e18e3b`
- Titel: (binary or unreadable)

## include/analytics/nlp_text_analyzer.h
- Kategorie: modules_and_api
- Hash: `8fc404cddd329061`
- Titel: (binary or unreadable)

## include/analytics/olap.h
- Kategorie: modules_and_api
- Hash: `b8827cbf54e486cf`
- Titel: (binary or unreadable)

## include/analytics/process_mining.h
- Kategorie: modules_and_api
- Hash: `d96c1880492d7a8a`
- Titel: (binary or unreadable)

## include/analytics/process_pattern_matcher.h
- Kategorie: modules_and_api
- Hash: `2c6f18783b3a0ac5`
- Titel: (binary or unreadable)

## include/analytics/result_aggregator.h
- Kategorie: modules_and_api
- Hash: `8bd94b35c43aaafb`
- Titel: (binary or unreadable)

## include/analytics/streaming_join.h
- Kategorie: modules_and_api
- Hash: `3a6d3f94c8a1c9f6`
- Titel: (binary or unreadable)
