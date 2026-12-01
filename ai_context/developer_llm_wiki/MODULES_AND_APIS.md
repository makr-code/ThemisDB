---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Modules and APIs

Datum: 2026-12-01
Status: Active

## Curated module contexts

- The [sharding operations contract](../../src/sharding/OPERATIONS.md#stream-transfer-retry-behavior-dis-14) records DIS-14's timer-scheduled `StreamTransferTask` retries on a four-worker process-wide pool, bounded retry/deadline settings, terminal abort (including before `start()`), and immediate final-chunk completion. Current implementation and regression tests exercise local staging only, not remote shard transport; the registered focused suite could not be configured in this environment because `fmt` is unavailable.
- The [llama_cpp architecture](../../src/llama_cpp/ARCHITECTURE.md) and [LLAMACPP-FUNC-01–04 backlog](../../src/llama_cpp/ROADMAP.md) distinguish static plugin/build capability from real wrapper readiness, optional injected/stub paths from native inference and RAG prompt assembly from retrieval/quality. Registrar load failure, raw-wrapper lifetime, structured RAG outcomes and embedding/LoRA residency remain open.
- The [LLM-Wiki architecture](../../src/llm_wiki/ARCHITECTURE.md) and [LLMWIKI-FUNC-01–04 backlog](../../src/llm_wiki/ROADMAP.md) distinguish fixed placeholder ingest, separate workspace writes and in-memory/core query from an option-aware index provider. Source/slug revision identity, acknowledged commit effects, reload/lock lifetime and caller/tenant/policy/provider boundaries remain open. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#native-llamacpp-and-llm-wiki-data-contracts) contains no claim of production host binding or configured test closure.
- The [Whisper architecture](../../src/whisper/ARCHITECTURE.md) and [WHISPER-FUNC-01–04 backlog](../../src/whisper/ROADMAP.md) trace decoded rate/frame admission, effective model/options and language state, source-timed VAD/stream outcomes and decoder process completion. Declared rates, successful reinitialization and completed-text callbacks do not establish normalized input, applied settings or incremental timestamped transcription.
- The [LLM-streaming architecture](../../src/llm_streaming/ARCHITECTURE.md) and [STREAM-FUNC-01–04 backlog](../../src/llm_streaming/ROADMAP.md) track truthful terminal status/usage, exactly-once text, UTF-8 token-piece assembly and sink/borrowed lifetime. This documentation-only directory does not own a runtime provider. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#transcription-identity-and-token-event-contracts) connects actual `llm`/`server` paths without claiming the existing dispatch/buffering gaps are fixed or fixtures prove native/network delivery.
- The [ONNX-CLIP architecture](../../src/onnx_clip/ARCHITECTURE.md) and [CLIP-FUNC-01–04 backlog](../../src/onnx_clip/ROADMAP.md) distinguish deterministic reference vectors from learned embeddings, model labels from embedding-space identity and batch chunking from total memory bounds. Source inspection also finds single-token seed cancellation, mixed timing/counter units and non-atomic management/publication/drain semantics; fixtures establish no semantic/provider quality.
- The [Stable Diffusion architecture](../../src/stable_diffusion/ARCHITECTURE.md) and [SD-FUNC-01–04 backlog](../../src/stable_diffusion/ROADMAP.md) track effective sampler/default/LoRA settings, img2img mask/strength/channel behavior, correlated provenance and native-context/adapter lifetime. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#embedding-space-and-generated-image-contracts) connects these model/output contracts without equating requested settings, conditional exports or opt-in test registration with actual native inference.
- The [voice architecture](../../src/voice/ARCHITECTURE.md) and [VOICE-FUNC-01–04 backlog](../../src/voice/ROADMAP.md) distinguish effective STT/LLM/TTS provisioning, actual audio conversion and truthful HTTP completion from browser partial/final processing. The browser final path fabricates text/confidence and TTS bytes despite separate partial-backend injection; accumulated work, utterance reset and callback/drain semantics remain open. No model-backed or deployed-transport acceptance is inferred.
- The [image-analysis architecture](../../src/image_analysis/ARCHITECTURE.md) and [IMG-FUNC-01–04 backlog](../../src/image_analysis/ROADMAP.md) track OCR geometry/confidence units, YOLO tensor/result shape, effective backend/defaults and in-flight/cached-result identity. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#voice-media-and-image-result-contracts) connects these media contracts without treating initialization, requested device labels or no-model fixtures as successful inference or production wiring.
- The [Agent Skills architecture](../../src/agent_skills/ARCHITECTURE.md) and [SKILL-FUNC-01–04 backlog](../../src/agent_skills/ROADMAP.md) distinguish atomically published metadata from current instruction/resource bytes, bounded individual reads from aggregate discovery cost and optional adapter linkage from host activation. Existing guidance packages grant no execution authority; selected revision/provenance and multi-call lifetime remain explicit host contracts.
- The [toolbox architecture](../../src/toolbox/ARCHITECTURE.md) and [TBX-FUNC-01–04 backlog](../../src/toolbox/ROADMAP.md) trace ingestion/extraction composition, not LLM function-tool dispatch. Effective step/backend configuration, source/chunk/edge mappings, partial writer effects and borrowed callback lifetime remain open. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#skill-packages-and-extraction-effect-contracts) connects these package/extraction boundaries without inferring durable effects or production activation from metadata, result flags or build inclusion.
- The [retrieval architecture](../../src/retrieval/ARCHITECTURE.md) and [RET-FUNC-01–03 backlog](../../src/retrieval/ROADMAP.md) distinguish the unconnected dual-read helper from live search/RAG and the separate signed-artifact library. Existing empty-result tests do not establish index comparison; valid distinct-ID metrics, missing-evidence status, judgment snapshots and bounded batch results remain open.
- The [prompt-engineering architecture](../../src/prompt_engineering/ARCHITECTURE.md), [PRM-FUNC-01–04 backlog](../../src/prompt_engineering/ROADMAP.md) and [curated context](PROMPT_ENGINEERING.md) distinguish RAM/DB/version publication, effective input identity, full prompt bounds and host completion. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#dual-read-evidence-and-effective-prompt-contracts) records actual RAG preparation separately from the facade hooks; source inspection does not establish a production hook-pair caller or model-backed acceptance.
- The [network architecture](../../src/network/ARCHITECTURE.md) and [NET-FLOW-01–04 backlog](../../src/network/ROADMAP.md) trace framed TCP input through shared session/worker state, differing TCP/WS response codecs and UDP callback delivery. Immutable job input, explicit response correlation, bounded session/queue shutdown and ACK-versus-delivery semantics remain open; listener construction was not established in the inspected host scope.
- The [gRPC architecture](../../src/rpc_grpc/ARCHITECTURE.md) and [RPC-FLOW-01–04 backlog](../../src/rpc_grpc/ROADMAP.md) distinguish effective AQL inputs, fully materialized provider output, stream final status, bidi write completion and host-owned service publication. Existing cancellation/write checks do not imply backend streaming or an available production query provider. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#network-delivery-and-grpc-completion-contracts) connects these transport boundaries without inferring application readiness from listener or fixture tests.
- The [GPU architecture](../../src/gpu/ARCHITECTURE.md) and [GPU-RES-01–04 backlog](../../src/gpu/ROADMAP.md) distinguish shared quota reservations, vector-index estimates, LLM device/host transfers and LoRA cached pool residency. Logical byte accounting does not establish physical allocation, successful transfer or stream-safe release.
- The [access-model architecture](../../src/access_model/ARCHITECTURE.md) describes **cache/storage placement, not authorization**. [ACM-FUNC-01–04](../../src/access_model/ROADMAP.md) track actual coordinator composition, eviction value/version handoff, observation tier/window semantics and policy/plan freshness. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#gpu-residency-and-cachestorage-placement-contracts) connects these resource/value lifecycles without claiming production wiring or hardware evidence.
- The [failover architecture](../../src/failover/ARCHITECTURE.md), [API contract](../../src/failover/API.md), and [DIS-15 status](../../audit/ROADMAP.md#dis-15) now record the quorum/token-aware promotion gate: missing quorum, fencing, quorum log, or `FencedPromotionHook` blocks automatic promotion; the same scoped epoch is passed to the promotion and required spare adapters and guards local log appends. This is a fail-closed integration contract, not distributed consensus or a production adapter; multi-process proof and maintainer closure remain open. The focused DIS-15 regressions are registered, but source registration alone is not a test pass.
- The [FO-OBS-01, FO-ACTIVATE-02, FO-LIFECYCLE-03 and FO-DR-04 backlog](../../src/failover/ROADMAP.md) continues to distinguish node health from durable applied progress, candidate selection from writer activation, and DR labels from scoped independent proof. Production composition/source inclusion of the inspected managers is not established; focused test builds do not prove a serving failover path.
- The [runtime governance architecture](../../src/governance/ARCHITECTURE.md) and [GOV-DATA-01–04 backlog](../../src/governance/ROADMAP.md) track policy generations, decision defaults/aggregation, field-accurate masking and exact lineage/effect correlation. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#failover-activation-and-governance-effect-contracts) distinguishes policy metadata from applied transformations and role labels from authoritative serving state.
- The [auth architecture](../../src/auth/ARCHITECTURE.md) and [AUTH-FUNC-01–04 backlog](../../src/auth/ROADMAP.md) trace token-claim mapping, independent session identity/expiry, conditional federation cache freshness and deferred MCP requester context. These data contracts do not establish one shared principal or change existing network MCP restrictions; unsupported compiled API summary claims remain a documentation gap.
- The [observability architecture](../../src/observability/ARCHITECTURE.md) and [OBS-CONTRACT-01–03 backlog](../../src/observability/ROADMAP.md) distinguish WAL attempts from applied effects, exported metric units/reset/snapshot semantics, actual trace/exporter wiring and producer-backed query profiles. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#authenticated-context-and-observability-contracts) connects these identity/observation boundaries without claiming complete traces, immutable profiles or runtime evidence.
- The [tensor contract](../../src/tensor/API.md#compression-strategies) validates dense TT-SVD inputs, returns a deserializable TTTrain payload, counts serialized bytes in its size/ratio, and reports measured relative error; unsupported TTTrain rounding fails explicitly. `CompressionFactory` synchronizes registration and lookup and returns uniquely owned forwarding handles that retain the shared implementation across replacement; calls are not serialized. Rank-based freshness parses UTC timestamps instead of host-local time and treats malformed/future values as stale. `AdaptiveRouting` snapshots and updates metrics under a mutex, filters invalid outcomes, uses deterministic tie-breaking, and propagates allocation/lock failures; runtime validation remains pending.
- The audit evidence path uses `AuditLogger::generateComplianceReportWithEntries`
  to return a compliance report and matching records from one locked log scan;
  `SecurityEvidenceCollector` preserves the full-log chain check and half-open
  time window. The audit benchmark's compact JSON export preserves its schema.
  See [`utils/API.md`](../../src/utils/API.md) and
  [`security/API.md`](../../src/security/API.md).
- The [training functional backlog](../../src/training/ROADMAP.md) (`TRN-DATA-01`, `TRN-OBJECTIVE-02`, `TRN-RECOVERY-03`) and [training architecture](../../src/training/ARCHITECTURE.md) distinguish dataset reselection, incremental feature-MSE versus native token objectives, checkpoint warm starts and artifact activation. A RAG retraining counter or existing adapter deployment is not evidence that selected samples reached a trainer.
- The [projects architecture](../../src/projects/ARCHITECTURE.md) and [PRJ-CONTRACT-01–04 backlog](../../src/projects/ROADMAP.md) track template definitions versus provisioned effects, lifecycle/audit publication, document-key snapshot integration and collaboration outcome/restart state. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#training-artifacts-and-project-state-contracts) connects these identity/effect boundaries without claiming transactional workspace or production training guarantees.
- The [acceleration architecture](../../src/acceleration/ARCHITECTURE.md) and [ACC-DISPATCH-01–04 backlog](../../src/acceleration/ROADMAP.md) track actual device attribution, CPU/GPU metric and result-shape parity, geo units/precision and safe/future buffer completion. Registry availability or requested precision does not establish the executed backend or full results.
- The [LLM architecture](../../src/llm/ARCHITECTURE.md) and [INF-C1–4 backlog](../../src/llm/ROADMAP.md) track effective prompt/sampling settings, preserved provider failure/finish reasons, async lifetime and request/model-generation deduplication. Source changes route in-tree manager, direct engine/orchestrator/subagent, speculative draft, target-logit, generation, RAG and embedding dispatches through shared 8-process-wide/4-per-model non-queueing admission. GPU work requires explicit configured per-device transient VRAM bounds; missing/exhausted estimates reject. A focused regression source exists, but configuration/build, real-model, TSan and hardware evidence remain unverified; raw primitive plugin calls from external consumers can bypass the managed wrappers.
- [Analytics module context](../../src/analytics/ARCHITECTURE.md) — OLAP, streaming/CEP, process mining, forecasting, anomaly detection and model serving as typed provider/consumer planes. The [API contract](../../src/analytics/API.md) distinguishes aggregate status, partial distributed results, optional backend capability and bounded execution. The bounded internal RocksDB store persists each immutable tenant/kind/model/version artifact as one canonical `BaseEntity` with a binary payload field, digest-verified reads and tombstones. An authenticated HTTP list/read/immutable-put/tombstone adapter now derives tenant identity from token context and enforces artifact scopes; it stores opaque bytes only, does not validate model formats, and has no per-tenant storage quota. AutoML serialization omits trained weights and preprocessing state; the serving registry rejects these metadata-only snapshots and untrained instances. Lineage, aliases, blob recovery, MCP/AQL/Skill integration and serving activation remain open. Source-verified gaps also remain in AQL process-mining registration/completeness and ML-serving queue/cancellation semantics; the [analytics roadmap](../../src/analytics/ROADMAP.md) makes these acceptance cases explicit. Focused store and HTTP adapter tests are added, but their configured build/CTest results are unverified. This entry is not evidence that benchmarks or representative hardware gates have passed.
- Analytics serving uses exact `(name, version)` pairs for its in-memory registry; the colon-joined display helper is not a unique identity key. This does not add tenant-scoped serving authorization.
- The Excerpt [build and ownership inventory](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot) records a tracked-file versus documented private-submodule mismatch and source-level core/plugin test coupling. Ownership, supported plugin placement and actual configured build evidence remain open; the inventory does not relocate sources or refresh this wiki snapshot.
- The standalone [`themis_excerpt` contract slice](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#implemented-version-1-shape) encodes, decodes and validates a version-1 base with one matching domain/personal profile. Separate draft codecs distinguish [source-located quotations and paraphrases](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#version-1-draft-slice) and [synthesis claims with support, counterevidence and questions](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#version-1-synthesis-draft-slice). A bounded check matches synthesis selectors to same-entity caller-supplied drafts, not authoritative storage or rights. Its standalone development installation exports a relocatable `ThemisExcerpt::themis_excerpt` CMake target; it requires `nlohmann_json` and makes no package-version or ABI stability claim. It does not provide authorization, persistence, lifecycle, migration, skill execution or RAG integration.
- The [Excerpt migration discovery contract](../../docs/architecture/ADR-excerpt-knowledge-entities.md#data-migration-discovery-and-reconciliation-contract) distinguishes candidate workspace and store formats, a mislabeled non-SHA-256 legacy checksum and status-less RocksDB scans. Actual deployments, complete snapshots and migration results remain unverified.
- The [Excerpt gap/gate crosswalk](../../docs/architecture/ADR-excerpt-knowledge-entities.md#existing-gap-and-acceptance-traceability) maps existing `LW-GAP-*` and root LWP groups to proposed work without closing them; the root-referenced individual plugin roadmap is absent from this worktree and mock tests are not live-RocksDB evidence.
- The [Excerpt design-review decision packet](../../docs/architecture/ADR-excerpt-knowledge-entities.md#decision-packet-for-design-review) records open ownership, policy, fencing, skill, cutover and resource details. The user authorized the first contract slice on 2026-11-30, but the [baseline](../../docs/architecture/ADR-excerpt-knowledge-entities.md#proceeding-authorization-and-baseline) does not establish gate closure: three pre-existing Wiki executables exited successfully while running zero tests; an ad-hoc source build ran 22 workspace/edition tests successfully, not the configured targets.
- The [current LLM Wiki functional paths](../../src/llm_wiki/ARCHITECTURE.md#source-traced-functional-paths) distinguish core ingestion and in-memory query from the direct workspace reader: workspace writes can be reported successful despite failures, and the direct query logs text even without page saving. These are source observations, not production-wiring or execution evidence.
- The separate [LLM Wiki index-to-RAG path](../../src/llm/ARCHITECTURE.md#wiki-index-to-rag-source-traced-boundary) has source-observed readiness, content-hydration and model-unbound embedding-cache gaps; actual deployments, restart behavior and model-backed measurements remain unverified.
- The proposed [Excerpt provider/consumer handoff](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#5-providerconsumer-handoff) separates entity, source, tool and external-model authorization and specifies failure and disclosure acceptance cases. It is not a shipped API or evidence of current RAG enforcement.
- [Proposed Excerpt knowledge entities](../../docs/architecture/ADR-excerpt-knowledge-entities.md) and [separate base/profile/evidence/skill data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md) — a dedicated `KnowledgeBaseEntity` is distinct from storage `BaseEntity`, accounts, tenants, workspaces and page/chunk/claim records. Registry core and LLM adapter now have separate source/target ownership; Excerpt's proposed bindings do not grant access or create a direct module dependency. Revision pinning, integration, cutover/rollback and gate evidence remain open in the [Excerpt module migration backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal) and [Agent Skills roadmap](../../src/agent_skills/ROADMAP.md); this curated entry does not refresh the historical inventory snapshot.
- [Provider/consumer documentation standard](../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md#provider-and-consumer-boundaries) and [modular server rollout plan](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md) — proposed migration. Core, trust/host, query/data and distributed/execution infrastructure modules have representative source-backed boundary sections; human review, implementation/security evidence, plugin admission, native isolation and transport migration remain open. The [cache roadmap](../../src/cache/ROADMAP.md) tracks an auth-initialization gap in the current cache-admin handler; the [RAG roadmap](../../src/rag/ROADMAP.md) tracks trusted context across published retrieval paths. The [maintenance roadmap](../../src/maintenance/ROADMAP.md) tracks in-flight callback lifetime and the [scheduler roadmap](../../src/scheduler/ROADMAP.md) tracks sandbox-launch failure behavior.
- AI and model integration architecture pages also have representative boundary sections; the [LLM streaming roadmap](../../src/llm_streaming/ROADMAP.md) tracks direct-route and publication gaps and the [llama.cpp roadmap](../../src/llama_cpp/ROADMAP.md) tracks loading and concurrent lifetime gaps. These pages distinguish documentation-only paths, simulation and fixtures from real model and host evidence.
- The [training AdaLoRA flows](../../src/training/ARCHITECTURE.md#adalora-end-to-end-boundaries-source-inspection-2026-11-30) and [LLM publication boundary](../../src/llm/ARCHITECTURE.md#adalora-publication-and-consumption-boundary) distinguish native source-to-GGUF, separately injected snapshot jobs, local runtime binding and proposed Raft distribution. Checked scans propagate storage failures; a focused corruption test intermittently observed an unreleased pin. Tenant/owner fencing, immutable request identity and multi-node recovery remain open. This entry is not an E2E test or wiki inventory refresh.
- The ingestion, operations and remaining module architecture pages now also contain representative boundaries. The [ingestion roadmap](../../src/ingestion/ROADMAP.md) tracks native step lifetime and admission; the [exporters roadmap](../../src/exporters/ROADMAP.md) tracks cursor policy and trusted identity. Human review and implementation evidence remain open.
- The [ingestion architecture](../../src/ingestion/ARCHITECTURE.md) and [ING-FLOW-01–04 backlog](../../src/ingestion/ROADMAP.md) distinguish filesystem/workflow extraction counts, Kafka checkpoint counts, direct RAG sink identities and quarantine retry outcomes from confirmed persistence. Sink availability, source-position acknowledgement and active-operation cancellation remain open functional contracts, separate from native-step admission.
- The [HTTP/MCP stats candidate inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#stats-candidate-inventory) records different data providers, result shapes and access boundaries; a shared vertical slice has not been selected. The [metadata roadmap](../../src/metadata/ROADMAP.md) tracks a source-based stale-cache read race risk.
- [Schema candidate inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-candidate-inventory) — HTTP and MCP call the same metadata operation through separate caches; their authorization and response contracts differ. Snapshot consistency, cache concurrency and real-ingress policy evidence remain open.
- The [configuration architecture](../../src/config/ARCHITECTURE.md) and [CFG-EFF-01–04 backlog](../../src/config/ROADMAP.md) track validated-content identity, effective policy/reload behavior, partial CDC application and ingestion settings/type side effects. These are concrete consumer contracts, not evidence that every configuration field is active or universally reloadable.
- The [metadata architecture](../../src/metadata/ARCHITECTURE.md) and [META-CONTRACT-01–03 backlog](../../src/metadata/ROADMAP.md) track storage-prefix versus logical-table discovery, checked override publication/restart and descriptive versus writer-enforced schema. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#effective-configuration-and-schema-authority-contracts) distinguishes active settings, schema descriptors and live index metadata without treating schema publication as data validation or reindex completion.
- [RPC/wire schema inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#schema-across-rpc-and-wire) — the inspected built-in contracts have no full-schema operation; host-provided RPC services and indirect queries need separate verification. The [themis roadmap](../../src/themis/ROADMAP.md) tracks Protobuf-wire authentication before backend dispatch.
- [Entity-read inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#entity-read-inventory) — current transports use different keyspaces and error shapes; a registered MCP graph tool also calls the raw entity helper despite named-tool removal. Authorization and data-migration evidence remain open.
- [Entity-write inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#entity-write-inventory) — transport writes have different key, index and transaction semantics. HTTP protected fields can flow in original request form into CDC/logical WAL, while gRPC conditional/version behavior needs remediation; deployment exposure and runtime evidence remain open.
- The [transaction roadmap](../../src/transaction/ROADMAP.md) tracks mixed named/unnamed savepoint stack consistency, rollback bookkeeping, SAGA effects and a dedicated CTest registration gap; these are source-derived risks awaiting runtime verification.
- Transaction finalization and move assignment have additional source-derived ownership, cleanup and outcome-accounting risks; the [transaction](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) roadmaps track their contracts and real-ingress tests.
- The [local recovery task](../../src/transaction/ROADMAP.md) distinguishes RocksDB WAL from the optional transaction helper log, records missing production operation-log callers and fail-closed/restart gaps, and requires real process-crash evidence. The [storage roadmap](../../src/storage/ROADMAP.md) tracks effective WAL/sync configuration.
- [Cross-path mutation and batch risks](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#cross-path-mutation-and-batch-risks) — source paths can expose stale representations and commit parts of failed HTTP batch operations; staged uniqueness, batch encryption and geo effects require real-ingress evidence.
- [Transaction roadmap](../../src/transaction/ROADMAP.md) — OCC marker reads now reject corrupt/unreadable values and optimistic mutations lock the marker; cross-writer version ownership/migration, delete/recreate ABA, read-error injection and bulk/read-only bookkeeping remain open. Transaction index uniqueness scans exclude staged entries; sparse/partial unique checks lack the regular/composite sentinel.
- The [index roadmap](../../src/index/ROADMAP.md) also tracks fail-closed index-metadata validation, TTL overflow and explicit chunked-bulk progress; source inspection is not execution evidence.
- The [index lifecycle](../../src/index/ARCHITECTURE.md#secondary-index-lifecycle-boundary) and [query roadmap](../../src/query/ROADMAP.md) track backfill, rebuild publication and query availability across concurrent writers; these remain source-derived risks.
- The [index read boundary](../../src/index/ARCHITECTURE.md#index-read-error-boundary) and [query roadmap](../../src/query/ROADMAP.md) track checked scan outcomes and hybrid prefilter error propagation; successful empty/partial candidate sets are not evidence of complete reads.
- The [search secondary-index consumer boundary](../../src/search/ARCHITECTURE.md#secondary-index-consumer-boundary) tracks facet completeness, primary-key entity reads, and error-carrying adapter/autocomplete contracts; the [search API contract](../../src/search/API.md#secondary-index-backed-facets-and-autocomplete) records current behavior, not runtime verification.
- HTTP search ingress currently has separate request-budget and degraded-empty-result gaps; see the [search API contract](../../src/search/API.md#http-search-ingress-notes) and [search roadmap](../../src/search/ROADMAP.md). Native plugin instance lifetime, `void*` capability access and the distinct typed factory registry are tracked in the [plugin roadmap](../../src/plugins/ROADMAP.md).
- The [graph mutation-to-traversal boundary](../../src/graph/ARCHITECTURE.md#edge-mutation-to-traversal-boundary) distinguishes unscoped and graph-scoped keys, manager commit from HTTP's redundant write, rejected refresh/transaction consumers and precommit topology publication. [GR-EDGE-01–04](../../src/graph/ROADMAP.md#edge-mutation-and-traversal-contract) track the resulting ownership, replacement and actual-consumer budget contracts; no runtime reproduction is claimed.
- The [content architecture](../../src/content/ARCHITECTURE.md) and [content roadmap](../../src/content/ROADMAP.md) track content/chunk/index publication, replacement/deletion cleanup, ingest/query model-generation binding and stream representation/failure differences. The [functional contract inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#graph-and-content-functional-contracts) connects these providers and consumers without assuming a shared batch or embedding backend.
- The [document architecture](../../src/document/ARCHITECTURE.md) distinguishes its local in-memory store, optional ingestion and RAG snapshot consumers from generic RocksDB entity CRUD. [DOC-CONTRACT-01–04](../../src/document/ROADMAP.md) track scoped identity, separate validation/sequential publication, missing/null/delete semantics and snapshot failure/restart identity; durable production integration is not established by these declarations.
- The [geo architecture](../../src/geo/ARCHITECTURE.md) traces entity-to-sidecar publication, geometry/key mismatches, candidate/exact decisions and AQL spatial joins. [GEO-PC-01–04](../../src/geo/ROADMAP.md) track validation, mutation/cache consistency and conservative query semantics. The [cross-module inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#document-and-spatial-query-contracts) records these provider/consumer gaps without treating bounding-box candidates as exact matches or source inspection as runtime evidence.
- The [cache architecture](../../src/cache/ARCHITECTURE.md) distinguishes explicit semantic-cache HTTP operations, enhanced-inference reuse, async-job snapshots and conditional query-cache wiring. [CACHE-FUNC-01–04](../../src/cache/ROADMAP.md) track shared-keyspace cleanup, scoped freshness, effective model/request-generation binding and embedding-cache concurrency; TTL or a similarity hit does not establish invalidation or response equivalence.
- The [execution architecture](../../src/execution/ARCHITECTURE.md) separates actual scalar HTTP AQL from direct vectorized/row-plan APIs and a constructed scheduler that is not in that request path. [EX-CONTRACT-1–3](../../src/execution/ROADMAP.md) track global sort/aggregate semantics, batch-independent type/null conversion and explicit streaming completion. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#cache-freshness-and-execution-result-contracts) connects these consumer assumptions without claiming production wiring or performance evidence for direct APIs.
- The [RAG architecture](../../src/rag/ARCHITECTURE.md) and [RAG-FUNC-01–04 backlog](../../src/rag/ROADMAP.md) track source identity/revision loss during context conversion, retrieved-versus-used evidence, duplicate context assembly, metric-dependent scores and streaming lifecycle. Retrieved records are not validated citations, and optional backend wiring remains unverified.
- The [scheduler architecture](../../src/scheduler/ARCHITECTURE.md) and [SCHED-LIFE-1–4 backlog](../../src/scheduler/ROADMAP.md) track occurrence identity, callback/domain outcome differences, CDC worker ownership/admission and optional definition/result persistence. The [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#rag-evidence-and-scheduled-work-contracts) distinguishes these actual providers from query scheduling and async jobs without implying durable or exactly-once completion.
- [CDC architecture and roadmap](../../src/cdc/ARCHITECTURE.md) — source capture,
  sequence/replay and consumer-offset boundaries; contract conformance remains
  open and declarations are not execution evidence. Optional buffer ordering,
  failure handoff, memory bounds and callback locking need real-DB validation.
- The [CDC-to-incremental-view](../../src/cdc/ROADMAP.md) and [analytics](../../src/analytics/ROADMAP.md) tasks track snapshot formats, replay identity, in-memory aggregate correctness and typed grouping; no automatic production wiring was found in the inspected source.
- The [analytics diff](../../src/analytics/ROADMAP.md), [transaction merge](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) tasks track incomplete history, branch lineage and merge outcomes; the current merge apply path appends CDC events rather than primary/index mutations.
- The [storage PITR](../../src/storage/ROADMAP.md), [snapshot-tag](../../src/transaction/ROADMAP.md) and [server](../../src/server/ROADMAP.md) tasks distinguish feed replay from RocksDB WAL, metadata tags from backups, and actual data recovery from success-shaped results.
- The [storage backup](../../src/storage/ROADMAP.md) and [sharding backup](../../src/sharding/ROADMAP.md) tasks distinguish real checkpoints from verified recoverable chains, configurable protection and remote delivery, safe cutover, and independently captured/restored shards.
- The [replication architecture](../../src/replication/ARCHITECTURE.md) distinguishes local entity commit, the separate sharding WAL/delivery/apply path and `ReplicationManager` listeners/streams. [RPL-01–04](../../src/replication/ROADMAP.md) track disconnected ACKs, primary/follower representation and apply-marker mismatches, publication identity and retained-range recovery; local append or HTTP success is not follower durability evidence.
- The [sharding architecture](../../src/sharding/ARCHITECTURE.md) and [SH-READ-01–03 backlog](../../src/sharding/ROADMAP.md) track scoped routing identity, real local reads, ownership/completeness and global merge/budget semantics. The [distributed functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#replication-and-shard-read-contracts) records conditional routing paths without asserting startup registration; DIS-03 and DIS-06/2PC remain separate.
- The [server roadmap](../../src/server/ROADMAP.md) treats MCP backup tools and their confirmation guard as planned, not built-in; dynamic host registration is a separate capability.
- [API transport architecture](../../src/api/ARCHITECTURE.md) — GraphQL resolver/provider availability, query-versus-mutation effect semantics, CDC/WebSocket callback lifetime and OTLP export acknowledgement; see the [AQL/API functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#aql-authoring-protocol-adaptation-and-request-effects). API-FUNC-01 and the existing Wave 3 exporter item own the remaining contracts; source/test registration is not runtime or collector evidence.
- [AQL module context](AQL.md) — assistance API boundaries, parser-versus-policy/execution semantics, differing streaming validation/retry behavior, and test/benchmark registration. AQL-FUNC-01–04 track the remaining contracts; the [functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#aql-authoring-protocol-adaptation-and-request-effects) distinguishes translation, direct query execution and RAG rather than implying automatic composition.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts.
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits.
- The [Excerpt migration contract gate EXC-02](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal) tracks multi-source publication fencing, retry outcomes and in-flight disclosure boundaries. These remain design prerequisites, not implemented Excerpt guarantees.
- [Importer module context](IMPORTERS.md) — shared contracts, connector boundaries, focused test evidence, and operational limits. The [importer architecture](../../src/importers/ARCHITECTURE.md) and [IMP-PC-01–04 backlog](../../src/importers/ROADMAP.md) distinguish parsing/callback counts from durable writes, SQLite type/null mapping and Wikipedia snapshot/checkpoint identity; a production persisting sink was not established for the inspected chains.
- The [exporter architecture](../../src/exporters/ARCHITECTURE.md) and [EX-SOURCE-1, EX-PUBLISH-2, EX-CURSOR-3 and EX-WATERMARK-4 backlog](../../src/exporters/ROADMAP.md) distinguish the HTTP training projection from direct cursor/incremental APIs and track source decoding, finalized output and acknowledged-prefix progress. The [cross-module inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#import-and-export-acknowledgement-contracts) connects import/export outcomes without claiming a lossless round-trip, CDC wiring or recovery evidence.
- [Updates module context](UPDATES.md) — update lifecycle, rollout and patch contracts, diagnostic evidence, and operator boundaries. The [updates architecture](../../src/updates/ARCHITECTURE.md) and [ULF-1–4 backlog](../../src/updates/ROADMAP.md) track manifest/file publication, selected staged-byte completeness, installed-state/journal reconciliation and partial delta/fallback outcomes; live host activation and successful rollback are not established by status labels.
- [Tensor module architecture](../../src/tensor/ARCHITECTURE.md), [API contract](../../src/tensor/API.md), and [roadmap](../../src/tensor/ROADMAP.md) — index persistence/deletion, adapter-to-graph consistency, and local-versus-remote retrieval boundaries; source docs are canonical and the current wiki snapshot is historical.
- [Distributed tensor module context](DISTRIBUTED_TENSOR.md) — tensor artifact contracts, planning boundaries, C++ requirements, and verified test/benchmark evidence.
- [Tensor Dream-Mode context](TENSOR_DREAM_MODE.md) — candidate provenance and backend persistence, atomic duplicate rejection, logical isolation, and evidence limits.
- [Process module context](PROCESS.md) — process model lifecycle, retrieval boundaries, test registration, and benchmark evidence. The [process architecture](../../src/process/ARCHITECTURE.md) and [PROC-FLOW-01–04 backlog](../../src/process/ROADMAP.md) track manager/deployed/mined model representations, revision-bound instances/retrieval and missing-evidence compliance outcomes. The [cross-module inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#ingestion-progress-and-process-model-contracts) connects these actual state owners without inferring production GraphRAG wiring or durability from fixtures.
- [Timeseries functional contracts](../../src/timeseries/ARCHITECTURE.md) distinguish direct HTTP storage from separately activated buffering, raw/chunk sample identity, derived-data watermarks and retention coverage. [TS-PUB-01, TS-DATA-01, TS-AGG-01 and TS-RET-01](../../src/timeseries/ROADMAP.md) track acknowledgement, representation, aggregate-progress and cleanup gaps; no runtime or benchmark result is implied.
- [Temporal module context](TEMPORAL.md) — runtime/API separation, persistence boundaries, test and benchmark evidence limits. The [temporal architecture](../../src/temporal/ARCHITECTURE.md) and [TEMP-B01–04 backlog](../../src/temporal/ROADMAP.md) distinguish optional persisted HLC events from in-memory validity intervals, tenant-scoped history lookup, index/cache freshness and retention/snapshot consistency. The [cross-module inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#time-series-and-historical-read-contracts) connects these time domains without assuming interchangeable providers or durable in-memory snapshots.
- [Storage module context](STORAGE.md) — component boundaries, contract-vs-evidence gaps, and focused test/benchmark limits.
- [Encrypted user storage module context](USER_STORAGE_ENCRYPTED.md) — runtime architecture, configuration, build/test boundaries, and scanner/Doxygen evidence limits.
- [Maintenance module context](MAINTENANCE.md) — runtime API boundaries, schedule CRUD churn enforcement, persistence behavior, and benchmark evidence status. The [maintenance architecture](../../src/maintenance/ARCHITECTURE.md) and [MTN-EFFECT-1–4 backlog](../../src/maintenance/ROADMAP.md) track checked compaction/MVCC effects, actual index-provider binding and backup identity/evidence. The [operational functional inventory](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#maintenance-effects-and-installed-update-contracts) separates handler/journal progress from confirmed storage effects and installed files.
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
