---
Author: "ThemisDB Team"
Created: "2025-02-21"
Last Updated: "2026-12-26"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM Module - Future Enhancements

<!-- Status: current | validated: 2026-09-24 -->
<!-- Links: README.md · ROADMAP.md · ARCHITECTURE.md -->

## Scope

This document covers forward-looking hardening and capability expansion for the LLM module beyond currently shipped behavior in core runtime paths.

### Synchronization Evidence (2026-07-19)

- Canonical content pass completed against module source code
- All priorities extracted and cross-validated with ROADMAP.md
- Doxygen documentation extended to 100% of .cpp source files
- Build/test evidence collected from module_llm_test_active_vram_allocator_focused

## Design Constraints

- Preserve stable inference and streaming interfaces for existing callers.
- Avoid implicit policy bypass paths when introducing new routing/execution shortcuts.
- Keep model/adapter lifecycle ownership explicit across manager and plugin layers.
- Keep optional backend features degradable with clear fallback behavior.

## Required Interfaces

| Interface | Consumer | Notes |
|---|---|---|
| Engine submit and streaming APIs | server handlers, adapters, orchestration layers | Must stay backward-compatible across minor releases |
| Router and shard-load update interfaces | scheduler, route selection, distributed execution | Must provide deterministic fallback when telemetry is missing |
| Plugin and adapter lifecycle APIs | plugin manager, deployment/orchestration paths | Must expose explicit load/unload/error states |
| Policy and prompt guard interfaces | API handlers and inference submit paths | Must execute before backend inference calls |
| Versioned model/provider capability contract | native and optional remote provider adapters | Must report actual support for streaming, tools, structured output, deadlines, cancellation, and errors |

## Implementation Notes

- Complete remaining distributed speculative-routing and fan-out hardening.
- Consolidate runtime metrics and error-surface semantics across async/enhanced engines.
- Expand adapter and cache isolation behavior for high-concurrency tenant scenarios.
- Align operator observability surfaces with real runtime controls and failure states.
- Define provider interoperability by inventorying existing plugins and router behavior first; do not treat the OpenAI-compatible response adapter as an outbound provider client.
- Specify optional, version-pinned provider adapters with explicit authentication, timeout, cancellation, tool-call, streaming, and unsupported-capability behavior.
- Keep third-party framework dependencies outside core inference; distinguish
  bounded native intelligence control from optional long-lived orchestration.

## Architecture-Aware Inference Efficiency (Proposed)

### Scope

- Evaluate model/backend-specific multi-token prediction, speculative draft
  reuse, MoE expert residency, attention variants and looped-layer execution
  without adding universal production fallbacks.
- Extend the existing prompt n-gram lookup decoder to bounded RAM/SSD-resident
  tables only if integrity, compatibility and target-model verification remain
  explicit.

### Design Constraints

- Treat `ILLMPlugin`, `ModelInfo`, `InferenceRequest` and the llama.cpp adapter
  as the capability boundary. A model-catalog entry or upstream backend flag
  is not proof that ThemisDB can execute a feature.
- Keep exact draft/verify semantics for speculative proposals. Native
  multi-token prediction, sparse/linear attention, layer looping and MoE expert
  offload require backend/model support reported in a versioned manifest.
- Never implement sparse/linear attention or looped layers by silently
  approximating the model in host code. Unsupported or incompatible requests
  fail closed with an explicit capability result.
- Lookup tables must bind tokenizer and model identity, verify table format and
  content digest, enforce entry/byte/tenant admission and distinguish RAM
  residency from asynchronous SSD I/O. Table hits propose tokens only;
  accepted output remains subject to target-model verification/policy.
- Preserve ordinary database availability when advanced inference is disabled,
  unsupported, out of memory or under I/O pressure.

### Required Interfaces

- Capability metadata for draft/verify, native multi-token prediction,
  full/flash/sparse/linear attention, MoE expert topology/residency/offload,
  layer-loop count and lookup-table formats.
- Typed performance/resource telemetry for proposal count, acceptance and
  rejection, active experts, expert-cache hit/eviction/offload bytes, attention
  mode, lookup hit rate/I/O, TTFT/TPOT, tokens/s, RAM/VRAM and KV bytes.
- A versioned lookup-table store API with model/tokenizer identity, format,
  digest, maximum bytes/entries, residency and invalidation; no unversioned
  production file path.
- A versioned `ModelSelectionProfile` for task/quality/latency/locality/license
  constraints and a typed `PlacementPlan` for exact GPU/CPU/KV/expert/offload
  residency, including reason codes for hard-limit, unsupported and explicit
  degraded placement.

Phase 1 (2026-12-26) supplies strict versioned
`ModelCapabilityManifest`, `ModelSelectionProfile` and
`InferencePlacementPlan` contracts plus deterministic model selection. It uses
the unchanged `ILLMPlugin` vtable and a separately versioned
`ILLMPluginCapabilityExtensionV1` source boundary. Phase 1 plans are selection
records, not load authorization; the exact residency planner, lease and
runtime-placement verification remain Phase 2.

### Implementation Notes

- Keep current speculative decoding and `LookupDecoder` as separate paths.
  Multi-token prediction is a backend capability, not a rename of existing
  draft/verify.
- Use open leaderboards as candidate-discovery feeds, not as runtime routing
  authority. Snapshot the source URL, retrieval date, benchmark/version and
  ranking inputs; production admission still requires a pinned ThemisDB
  artifact and same-profile execution evidence.
- Create three target paths:
  1. **Local primary (27B–35B):** one verified general/document model per
     supported small-hardware profile.
  2. **Local specialist:** narrowly qualified coding/reasoning/multilingual
     or RAG models selected only when their task profile and placement fit.
  3. **Large/cluster provider:** models that exceed local residency, reached
     through an explicit provider/cluster contract with locality, cost and
     egress policy; never an implicit fallback from path 1 or 2.
- Bootstrap qualification from the existing 27B/31B/32B catalog artifacts.
  Treat additional leaderboard models as discovery-only and do not copy rank,
  score or parameter labels into runtime metadata. Promotion requires an
  immutable model entry, supported GGUF artifact, verified license, digest,
  capability/conformance evidence and pinned performance/quality run.
- Make a placement planner the one authority for GPU-layer count, CPU/mmap
  residency, KV precision/context, expert residency, offload tier and
  concurrency. The current per-plugin `n_gpu_layers` and rough full-model
  memory checks are configuration inputs, not a complete placement contract.
- Keep task-model selection deterministic for identical request requirements,
  policy, host inventory and pinned artifacts. Record the reason, model digest,
  placement, quality tier and any approved fallback in response metadata and
  audit data without recording prompt content.
- Keep benchmark, capability and catalog state versioned but separate:
  leaderboard ingestion proposes candidates; the catalog names distributable
  artifacts; the capability manifest authorizes runtime features; the release
  evidence bundle qualifies one artifact/backend/hardware combination.
- Define a 27B–35B "small hardware" matrix rather than a single parameter
  threshold:
  1. 48 GB unified-memory laptop, 4-bit weights, mmap and supported long
     context, with resident model plus KV/compute headroom measured.
  2. 24 GB discrete GPU plus 48–64 GB RAM, primarily GPU-resident
     weights/layers with CPU overflow and explicit layer placement.
  3. 8–16 GB discrete GPU plus 32–64 GB RAM, partial GPU offload and
     CPU/mmap-backed remainder; classify expected lower token throughput and
     higher PCIe/memory-bandwidth pressure instead of labeling it equivalent.
- Preflight model size, GPU layer placement, KV cache, working buffers and MoE
  resident/offload expert bytes separately. The current 19–20 GB Q4_K_M entries
  for several 31B/32B models are artifact-size observations, not complete
  memory-fit or 256K-context guarantees.
- For MoE, account for total parameters, active parameters, expert count,
  experts activated per token, resident tensors, eviction and
  CPU/accelerator/SSD offload bandwidth. Model metadata alone cannot replace
  measured residency.
- Qualify sparse/linear attention only against a full-attention model/backend
  baseline with fixed prompts, seeds, tokenizer and generation settings.
- Looping must be declared by the model artifact/backend; ThemisDB must not
  repeat arbitrary transformer layers as an ad hoc mode.
- Lookup-table candidates may start as an external, immutable test artifact.
  Production admission requires bounded synchronous/deadline-aware access,
  corruption detection, atomic replacement and tenant/model cache isolation.

### Test Strategy

- Add capability-negative tests for unsupported model/backend combinations,
  malformed manifests, incompatible tokenizer hashes and invalid lookup-table
  formats; no silent downgrade.
- Add deterministic draft/verify tests covering proposal limits, all-rejected,
  partially accepted and fully accepted multi-token steps, cancellation and
  deadline boundaries.
- Add MoE fault tests for expert-cache eviction, unavailable offload tiers,
  missing experts, restart, OOM and mixed CPU/accelerator placement.
- Run the 27B–35B hardware matrix with 8K, 32K and 256K contexts where the
  model/backend supports them. Exercise cold load, warm reopen, mmap page
  faults, mlock on/off, partial GPU-layer placement, KV quantization,
  concurrent requests and fixed 30-minute mixed prompt/output workloads.
- Compare full/flash/sparse/linear attention at 8K/32K/128K supported context,
  including Unicode, code, RAG-heavy prompts, max-context rejection and output
  quality drift.
- Validate looped models against declared loop counts and reject undeclared or
  incompatible layer configuration.
- Verify RAM/SSD lookup corruption, stale model identity, eviction, concurrent
  replacement, p99 latency and cross-tenant/content isolation; target-model
  verification must reject invalid proposals.
- Verify deterministic portfolio selection, stale leaderboard metadata,
  missing artifact hashes, unsupported licenses/architectures, unavailable
  preferred placement, denied locality/egress and explicit fallback visibility.
  Leaderboard changes alone must not alter a deployed model selection.

### Performance Targets

- Proposed portfolio gate: at least 20% aggregate output-token throughput
  improvement at matched concurrency, with p99 TTFT/TPOT within the approved
  Wave 1 SLO and no more than 0.5 percentage-point degradation on the
  human-reviewed quality set.
- For every 27B–35B profile, publish Q4 weight bytes, resident RAM/VRAM,
  KV-cache bytes per context, peak RSS/private bytes, page-in bytes, GPU-layer
  count, output tokens/s, TTFT, TPOT and OOM/rejection rate. A successful model
  load is insufficient; the configured context and mixed workload must complete.
- For 48 GB unified-memory profiles, retain at least the measured peak runtime
  headroom plus a safety reserve; do not consume the full capacity with a model
  selected only from its nominal parameter count.
- Selection gates must compare task-specific quality, not only an aggregate
  rank: code, factual recall, instruction following, RAG grounding, STEM
  reasoning, multilingual support and context retention have separate
  thresholds where the target workload requires them.
- Report exact output equivalence where the execution path is intended to be
  distribution-preserving; otherwise establish an approved quality bound
  before enabling it.
- For RAM/SSD lookup, publish hit rate, accepted proposal yield, rejected
  proposal work, p50/p95/p99 lookup latency and bytes per request. A cache hit
  that adds latency or lowers accepted-token yield is not a success.
- For MoE, report active versus total parameters, expert residency, offload
  bytes, misses, and peak RAM/VRAM/SSD I/O alongside latency; do not compare
  total-parameter labels as if they were active compute.

### Security / Reliability

- Bind capability and lookup artifacts to model/tokenizer/content digests.
  Reject changed, corrupt, expired or untrusted tables and manifests.
- Keep tenant and prompt-derived lookup state isolated; no cross-request table
  mutation or prompt-content logging.
- Bound proposal, expert-cache, attention/KV, lookup I/O and offload resources
  under the existing non-queueing admission policy.
- Fail closed on unsupported attention/MoE/looping capabilities, unavailable
  offload storage, read corruption and deadline exhaustion. Do not silently
  substitute full attention, dense execution, an unverified draft, or RAM-only
  behavior.
- Fail closed on missing/stale capability evidence, unapproved artifacts,
  license/locality violations, placement mismatch and unavailable explicit
  fallback. Leaderboard rank may prioritize evaluation but must never grant
  deployment authority.
- Record target: v3.0.0 research / Q2 2027 proposal; no release commitment
  until Wave 1 baselines and backend capability evidence exist.

### Wave B B3: Multi-Task LoRA Fine-Tuning
**Priority:** High
**Target:** Q1–Q2 2027

- design shared LoRA base with task-specific projection heads
- add domain-gating to route requests to task-specialized adapters
- add joint multi-task loss with configurable weighting
- add ablation workflow to compare shared vs separate adapters
- run three-task benchmark evaluation for transfer and robustness

## Test Strategy

- Add focused tests for distributed execution fallback and partial-failure merge behavior.
- Add stress tests for queue saturation, cancellation storms, and adapter churn.
- Add regression suites for policy enforcement and prompt safety checks under load.
- Keep benchmark-to-target mappings source-verifiable and release-repeatable.

## Performance Targets

- Maintain stable token throughput and prompt latency against current release baselines.
- Keep routing and orchestration overhead bounded under concurrent multi-shard requests.
- Keep cache and adapter operations within bounded latency envelopes under contention.

## Security / Reliability

- Preserve deny-by-default behavior for invalid or unauthorized inference requests.
- Ensure adapter/model path handling remains trust-bound and canonicalized.
- Ensure audit and diagnostics contain enough context for incident triage.
- Require explicit fallback signaling on partial distributed failures.

## Wave B Acceptance Gates (B3)

- average task performance ≥ +8% vs single-task baseline
- training-time increase ≤ 15%
- robust behavior across task configurations

## Related Documents

- AI wave tracker: `../ai/ROADMAP.md`
- bibliography: `../../docs/research/ml_enhancements_bibliography.md`
- issue scope: `https://github.com/makr-code/ThemisDB/issues/5039`

## Risk Backlog

- Distributed optimization regressions under heterogeneous backend availability.
- Cache consistency edge cases during rapid model/adapter lifecycle operations.
- Operational drift between documented and deployed backend feature combinations.

## Native Hybrid Execution and Framework Interoperability (Proposal)

### Scope

Prioritize smaller local models, embedded llama.cpp inference and decentralized
execution near authorized data. Define a bounded native retrieval/inference/tool
path that optional frameworks can also use without a core framework dependency.
See [the hybrid architecture](ARCHITECTURE.md). This is planning, not a new
runtime guarantee, approved provider matrix, or release commitment.

### Design Constraints

- Treat `include/llm/llm_plugin_interface.h` and `ModelRouter` as existing
  extension points; inventory actual implementations before describing support.
- Keep `OpenAICompatAdapter`'s current API direction distinct from a remote
  provider client.
- Permit bounded native re-retrieval, prompt planning, allowlisted tool
  selection, and approved local model/LoRA switching. Models propose;
  trusted database executors authorize, validate and execute.
- Do not infer native-loop safety from a configured iteration count alone.
  Require cumulative token/time/tool/candidate and CPU/RAM/VRAM admission
  budgets, including retries, prefill and distributed fan-out.
- Preserve ordinary database operation when inference is unavailable; a
  shared-process llama.cpp engine does not provide crash isolation.
- Make unsupported tools, streaming, cancellation, structured output, and
  context limits explicit; never silently downgrade a request.
- Keep credentials in the owning server/client secret boundary and never put
  prompts, completions, or credentials in traces or routine logs.

### Required Interfaces

- A versioned provider/model capability description compatible with the
  existing plugin lifecycle and routing surfaces.
- Normalized request, response, tool-call, streaming, deadline/cancellation,
  and error semantics, with provider-specific details retained only as
  explicit metadata.
- A documented capability matrix for each implemented provider and model
  family.
- A model/tokenizer/quantization/LoRA identity and effective-context contract
  shared with RAG; final rendered input plus output/safety reservation must fit.
- A trusted tool-execution boundary with argument/schema validation,
  caller-scoped authorization, cancellation and explicit effect/commit policy.
- An explicit locality and egress policy for node/model routing. No implicit
  remote-provider escalation on local failure.

### Implementation Notes

- Inventory plugin implementations, router inputs, API adapters, and runtime
  tests before choosing an interface or claiming external-provider support.
- Add contract-conformance tests for local and optional remote adapters before
  exposing a shared public abstraction.
- Prioritize native model capabilities and resource admission over a broad
  remote-provider catalog; external packages require approved dependency,
  credential, edition and network boundaries.
- Wire the existing backend tokenizer into final RAG admission without claiming
  that current character-estimated assembly is exact.
- Bind caches to the applicable tenant, data/policy revision, model/LoRA,
  tokenizer and prompt version. Keep embedding-index model identity separate:
  changing only the generator need not rebuild unchanged embeddings.
- Keep generation outside long-held transactions; validate proposed writes
  separately and recheck authorization/version on any delayed approval.
- Qualify the AdaLoRA-to-Multi-LoRA handoff with training/tensor owners;
  training completion, artifact validation, promotion, residency, per-request
  activation and weighted composition are separate states/capabilities.
- Pin adapter revision/composition for each request and its caches. Qualify
  apply/remove concurrency, in-flight unload and KV/prefix invalidation or
  re-prefill on change; reject required-adapter failure rather than silently
  execute the base model. Existing paths require verification against this target.
- Validate tensor-layer artifact selection and actual backend application;
  neither TT storage nor a text-memory compatibility mode proves tensor/KV
  injection into the generator. The training module's
  [method-family proposal](../training/FUTURE_ENHANCEMENTS.md#unified-tensorized-peft-and-gradient-projection-training-proposal-target-q3-2027)
  treats LoRETTA-adp, SuperLoRA and TRAC as runtime-qualified adapter
  candidates, while LoRETTA-rep and GaLore require model-generation semantics
  unless exact adapter compatibility is proven.
- Target: v3.0.0 planning / Q2 2027; timing is provisional and not a release
  commitment.

### Test Strategy

- Verify capability negotiation, unsupported operations, malformed responses,
  timeout, cancellation, partial streams, tool-call round trips, and provider
  failure mapping using deterministic contract fixtures.
- Require the same conformance suite for every provider declared supported;
  test registration alone is not acceptance evidence.
- Compare deterministic local-provider adapter outputs with direct calls.
- Test repeated/no-new-evidence tool loops, all aggregate budget boundaries,
  disallowed tools, stale evidence, revoked permissions and local-node loss.
- Check final token admission for multilingual/code inputs, template/tool
  overhead, model/tokenizer changes and boundary-sized response reservations.
- Run ordinary DB reads/writes concurrently with local prefill/decode and
  background jobs; test inference unavailable, queue/VRAM exhaustion, and
  explicit rejection rather than unapproved cloud fallback.
- Test incompatible base/target shapes, stale/revoked adapters, non-finite
  composition weights, required-adapter apply failure, concurrent tenant
  requests, unload/rollback and cache reuse across adapter changes.
- Compare base-only, RAG-only, adapter-only, RAG+adapter and tensor-enabled
  runs with pinned models/corpora; hold context and compute budgets constant
  where comparable and report any extra tensor/gating/training work.

### Performance Targets

- Measure fixed-context task quality, TTFT/prefill/decode, database p95/p99,
  queue pressure, RAM/VRAM, and cross-node bytes on matched local-model
  workloads. Include model/tokenizer/quantization, corpus, topology and raw data.
- Measure adapter overhead separately from inference. The earlier 5% p95
  normalization figure was a proposal, not evidence; ratify workload-specific
  thresholds only after representative mixed-workload baselines.

### Security / Reliability

- Fail closed on missing credentials, invalid capability metadata, policy
  denial, and unsupported request features.
- Bound retries, request/response sizes, and stream buffering; do not retry
  non-idempotent tool effects without an explicit idempotency contract.
- Redact or exclude prompt, completion, retrieved content, and secrets from
  telemetry and error messages.
- Fail closed on denied locality, missing model/tokenizer identity, or unsafe
  tools; never treat model confidence or schema-valid JSON as authorization.
- Separate optional persistent workflow/approval state from transient KV-cache
  state and from committed database effects; no exactly-once external-effect
  guarantee follows from inference or checkpoint persistence.

## Skill-accessible data toolbox

### Scope

Enable separately authorized ThemisDB data operations for skills in stages.
The inventory and implementation packets are tracked as TOOLBOX-01 through
TOOLBOX-06 in [ROADMAP.md](ROADMAP.md#skill-accessible-data-toolbox-proposed-owner-llm-and-server).
This section is a proposed contract, not evidence that a tool is wired,
authorized or production-ready. The existing skill registry supplies inert
guidance; loading a package does not register or grant a data operation.
The opt-in `themisdb-data-tool-guidelines` package supplies reusable guidance,
but hosts must explicitly load it and it does not enforce these contracts.

### Current source-backed inventory

This is an admission inventory, not a catalog of granted tools. None of the
operations below is currently wired into `SelectedSkillExecution`.

| Family and implementation | Existing behavior and skill-host status |
|---|---|
| MCP `query` in [`mcp_server.cpp`](../server/mcp_server.cpp) | Accepts query text; read-only validation is conditional. Ordinary MCP dispatch is not a tenant-bound delegated provider, so arbitrary query execution is unavailable to skills. |
| MCP entities and schema in [`mcp_server.cpp`](../server/mcp_server.cpp) | `get_entity` remains fail-closed and is not connected to the internal fenced [`TenantEntityOperationService::read`](../server/tenant_entity_operation_service.cpp). That read rejects oversized values before their result copy but has no deadline and does not fence later response publication. `put_entity` and `delete_entity` are approval-bound mutations. Schema and statistics handlers are not proven tenant-scoped for skills. |
| Bounded delegated entity reads | [`registerTenantEntityReadSkillTool`](../server/tenant_entity_skill_tool_adapter.cpp) fixes authenticated identity and limits, admits no tenant argument, requires delegated exact resource grants plus budgets, and rechecks host policy before and after the read. Its shape-only companion emits field names and JSON type names without values or ciphertext. `createTenantEntitySelectedSkillExecution` composes both providers with a pinned-skill one-shot executor. The opt-in `POST /api/v1/llm/skills/execute` route registers these entity-scoped providers only. Successful runs commit a closed-schema, encrypted `__agent_skill_runs` governance record before response publication; MCP and other data families remain unavailable, synchronous storage is not cancellable, and client delivery is not exactly-once. |
| Time-series skill admission | `TSStore` currently addresses series by global `(metric, entity)` keys and the HTTP ingress writes caller-supplied entities without a tenant namespace. A delegated wrapper would therefore cross tenant boundaries even with an authorized entity collection. Time-series tools remain fail-closed until writes and reads carry one injective tenant/metric/entity identity and migration, query, and revocation tests exist. |
| Schema skill admission | `SchemaManager::discoverTableNames()` scans the whole database and derives table names from the first key delimiter; `getTable()` is a global cache API with no authenticated tenant input. This cannot prove collection isolation for multi-tenant keys. Schema tools remain fail-closed until a tenant-scoped metadata provider reads only an explicitly authorized physical namespace, exposes bounded field/type descriptors, and rejects global cache fallback. |
| MCP graph, vector and retrieval in [`mcp_server.cpp`](../server/mcp_server.cpp) | Graph and search registrations exist, but registration alone does not establish tenant-scoped candidate generation or delegated grants. The ordinary [`McpToolBridge`](mcp_tool_bridge.cpp) uses `registerTool`, not delegated dispatch. |
| Window comparison in [`timeseries_analysis_tool.h`](../../include/llm/timeseries_analysis_tool.h) | The ordinary handler binds collection and metric at registration but uses direct storage and ordinary dispatch. It is not a verified tenant-bound skill provider. |
| Asset impact in [`asset_impact_analysis_tool.h`](../../include/llm/asset_impact_analysis_tool.h) | A delegated variant requires graph and time-series grants and charges shared budgets. Its graph and time-series sources still need a proven tenant/provider boundary before skill-host admission. |
| Ingestion, index and administration | MCP also registers index changes and other administrative operations. Ingestion and effects are not exposed by the selected-skill adapter and need separate provider, authorization, approval and audit contracts. |

### Design Constraints

- The host, not skill text, model output, tool arguments or retrieved data,
  authenticates the principal and tenant, admits the selected skill revision,
  and derives permissions. The model may propose an operation, never approve
  its own access or change the trusted execution context.
- Intersect the active mode's allow/deny rules with an exact delegated
  `tool.invoke` grant and independently checked action/resource grants.
  Reject absent policy, stale selection, unsupported providers or ambiguous
  scope before accessing the provider. A caller-supplied filter or a tool
  labeled read-only is not an authorization boundary.
- A future HTTP host must not rely on `HttpServer::requireAccess()` alone for
  this explicit-policy guarantee: its non-maintenance `admin` path bypasses
  policy evaluation. Enforce an explicit per-resource decision for every
  principal, including admin, and recheck the authenticated credential state.
- Keep current ordinary handlers and the MCP bridge on their existing
  contracts; `McpToolBridge::bridgeTools` uses ordinary `registerTool`, not
  delegated dispatch. Do not expose it wholesale as a skill toolbox.
- Preserve the one-shot host and existing APIs by default. Multi-step
  execution and each tool family are opt-in and independently qualified.
  Mutation, index/administration and ingestion effects are separate gates,
  not implied by read access or by the presence of a skill package.

### Required Interfaces

Use the existing `ToolRegistry`, `ModeSpec` and host-issued
`SkillDelegationContext` where their contracts apply. For each admitted tool,
document its input schema, exact action and resource scope, provider identity,
output/provenance, failure and cancellation behavior, and whether it can
return partial results. The handler must enforce resource-specific grants and
charge shared call, candidate and content-byte budgets. The selected skill
name and revision must stay bound to the authenticated host request, not
be reconstructed from model-supplied JSON.

### Implementation Notes

1. Inventory source-backed MCP registrations, native tools and data providers,
   including operations absent from the model-facing registry. Record
   authorization and exposure separately; classify query tools by actual
   executable semantics, not their names.
2. Introduce delegated adapters per operation family only when the underlying
   provider enforces the same tenant/resource scope before reading. Start
   with one qualified read operation; no global query or vector fallback.
3. Add a bounded, opt-in orchestration path only after the read path is
   qualified. Specify configured limits rather than silently treating zero or
   missing values as unlimited. Tool results and skill instructions are
   untrusted data and cannot modify policy or subsequent grants.
4. Define mutation approval, transaction outcome, retry/idempotency and audit
   semantics per operation before exposing effects. Never hold a database
   transaction open across inference or human approval.
5. Operator and skill-author guidelines must identify available capabilities,
   scope, limits, source attribution and failure handling without promising
   tools that the running host has not admitted.

### Test Strategy

For each admitted family, test allowed and denied principals, tenants and
resources, including proof that denial precedes provider access. Cover stale
skill selection, mode denial, malformed inputs, untrusted prompt/tool output,
budget exhaustion, deadline/cancellation and concurrent calls. Exercise the
authenticated host path through the real adapter and provider; assert errors
and partial outcomes are not rendered as success. Test disabled and legacy
one-shot behavior unchanged. For effects, additionally test approval denial,
replay, transaction failure and ambiguous outcomes.

### Performance Targets

Capture a reproducible baseline for each admitted provider and bounded
multi-step workload, including call count, result bytes, concurrency, p95/p99
and hardware/storage profile. Establish numerical release thresholds with the
owners after baseline measurement; no unmeasured latency target is claimed.

### Security / Reliability

Fail closed on authorization, policy and provider failures; never infer rights
from the skill package or reuse another tenant's context. Apply limits before
expensive provider work where supported and report non-interruptible backend
behavior honestly. Audit admitted operations without logging sensitive prompt,
resource or result content by default.

## Portable Agent Skill Packages (MVP; Remaining Work Proposed)

### Scope

The initial filesystem-backed `SkillRegistry` implementation provides
metadata-only discovery, explicit instruction/resource loading, and opt-in
`ToolRegistry` integration. Remaining work includes representative performance
evidence and any future persistence, embedding-based selection, package
signing, or script-execution designs. Skills complement `ModePack`/`ModeSpec`
and do not replace mode selection, tool authorization, or database execution.
Opt-in guidance packages are under `config/agent_skills/`; they remain inert.
The `asset-impact-analysis` package can be paired with a separately registered,
host-authorized graph and time-series executor. This plan is not a release
commitment.

### Module boundary

The registry core resides in the independent `agent_skills` module
(`themis_agent_skills`), owning portable package discovery, validation and
explicit loading. `llm` retains the
optional dispatch adapter; the host retains authorization and execution
coordination. The future `excerpt` module owns entity/evidence records and may
reference an admitted skill revision, but neither module directly depends on
the other. The C++ namespace remains `themis::llm`, while registry and adapter
headers have moved; revision identity, integration evidence and release
qualification remain open.

### Read-only Skill-to-RAG host slice (implemented; qualification open)

#### Scope

The authenticated `HttpServer` RAG route may attach one explicitly selected
Agent Skill as untrusted guidance. This is a retrieval-and-generation flow,
not tool execution, delegation, Excerpt access, federation, or a release
qualification claim.

#### Design Constraints

- Require the existing `llm` route gate and `llm.skill.read` on the exact skill
  resource, plus `data.read` on the exact RAG collection. Non-admin
  authorization results must identify the same non-empty verified principal
  and non-empty tenant; request fields never select identity. The existing
  authenticated admin bypass is a trusted-server exception, not a
  skill-granted capability. Configured OPA rules must enforce exact resource
  equality; the native policy path uses exact matching.
  Authentication-disabled requests cannot establish the principal binding and
  therefore cannot select a skill.
- Require the exact `SKILL.md` manifest SHA-256. Never resolve a mutable
  “latest” revision. Do not retain selection or authorization as a capability
  for later requests.
- Allow one selected skill per request and cap its instruction body at 16 KiB
  by default (`agent_skills_max_instruction_bytes`). Existing RAG context,
  model-token and 1 MiB conservative input-byte limits also apply.
- Treat retrieved evidence and skill text as untrusted reference data. Do not
  allow either to select or authorize tools, scripts, writes, or publication.
- Recheck authorization on every new request. Revocation applies to later
  requests after the active policy engine accepts the update; an admitted
  in-flight request may complete. Static policy-file changes require the host's
  supported reload or restart. Changed/removed package content fails its next
  pinned load; new packages require restart to enter the snapshot.
- Selection is scoped to the current request and is discarded when handling
  ends; no caller-selected TTL or persistent grant is created. The existing
  retrieval deadline is cooperative and does not cancel synchronous inference,
  so it is not a hard end-to-end expiry guarantee.

#### Required Interfaces

- Optional paired request fields `skill_name` and `skill_revision_sha256` on
  `POST /api/v1/llm/rag`; malformed, partial, or invalid pins fail before
  retrieval or inference.
- Response provenance limited to the selected skill name and manifest digest;
  never return instruction content from the RAG route.
- No new public delegation or tool-execution interface in this slice.

#### Implementation Notes

- Keep the existing no-skill RAG behavior unchanged.
- Load the pinned skill only after collection authorization and exact skill
  authorization; ensure both access decisions share identity and tenant.
- Mark skill guidance as untrusted context and state that this endpoint cannot
  authorize or perform tools, scripts, or mutations.
- Do not describe the route as constrained by `SkillDelegationContext`; that
  primitive is not used here.

#### Test Strategy

- Exercise a successful authorized pinned handoff through the registered HTTP
  route, including collection isolation, response provenance and absence of
  tool dispatch.
- Verify denied skill policy, absent catalog, incomplete/invalid pins and
  changed package revisions fail before embedding or inference.
- Verify ordinary no-skill RAG remains unchanged. Record the exact focused
  target, configured build, platform and CTest result; source registration is
  not execution evidence.
- Qualify policy reload/revocation timing, request shutdown, and supported
  platform behavior before describing this as production-ready.

#### Performance Targets

- Keep the selected instruction cap at 16 KiB by default and the request to one
  skill. Existing context-window, response-token and 1 MiB conservative input
  limits remain authoritative.
- Establish latency and resource measurements for the complete HTTP handoff
  before setting a separate performance target; do not infer one from registry
  microbenchmarks.

#### Security / Reliability

- The route grants no execution authority. Tool, script, database mutation,
  Excerpt, and publication paths remain unavailable regardless of skill text.
- Authorization is request-scoped and repeated for each request. Do not claim
  immediate cancellation of in-flight inference or automatic static-policy
  reload.
- Keep operator control of the catalog root and fail closed on invalid roots,
  unavailable files, stale pins, denied grants, or identity/tenant mismatch.

### Design Constraints

- Follow the open Agent Skills directory convention: one package directory
  contains a `SKILL.md` with YAML frontmatter and Markdown instructions;
  `name` and `description` are required for discovery. Keep any Themis-specific
  fields namespaced and optional so packages remain portable.
- Apply progressive disclosure: startup/refresh exposes only package metadata;
  instruction bodies, references, and other resources are returned only after
  an explicit load request. Discovery reads the bounded whole manifest to
  compute its SHA-256; zero body-byte I/O is a proposal, not current behavior.
- Treat all skill metadata, instructions, and resources as untrusted input.
  Text can guide the model but cannot grant tool permissions, bypass policy,
  authorize database access, or commit effects.
- Keep authorization in the active `ModeSpec` and trusted executor. A skill's
  suggested tool list is descriptive only; `tools_allowed` and `tools_denied`
  remain authoritative.
- The first implementation is read-only and filesystem-backed. Do not execute
  bundled scripts, persist skill packages in the database, add automatic
  vector/embedding selection, or introduce a general agent graph runtime.
- Discovery roots are explicit configuration. Reject ambiguous package names
  and paths that escape a canonical package root; bound metadata and resource
  sizes before reading them. The registry also bounds each refresh to 4,096
  immediate entries and 64 MiB of aggregate manifest bytes by default, across
  all configured roots; hosts may explicitly choose different limits.
- Keep the planned `agent_skills` core independent of LLM, ToolRegistry and
  Excerpt headers/libraries. Put tool registration in the one-way LLM adapter;
  entity bindings and execution grants remain host concerns.

### Required Interfaces

The initial internal contract is implemented as follows:

| Type / operation | Contract |
|---|---|
| `SkillDescriptor` | Package name, short description, canonical package root and selected manifest SHA-256; contains no instruction body. |
| `SkillDocument` | A validated `SkillDescriptor` plus the `SKILL.md` instruction body returned only by explicit load. |
| `SkillRegistry::refresh()` | Scan configured roots and atomically replace the in-memory metadata snapshot; return the number of packages or a typed error for malformed packages and duplicate names. |
| `SkillRegistry::list()` | Return the current metadata snapshot without opening instruction bodies or reference files; fail until a successful refresh. |
| `SkillRegistry::load(name)` | Load and validate the selected package's `SKILL.md`, rejecting a manifest changed since discovery. |
| `SkillRegistry::readResource(name, relative_path)` | Check the selected manifest digest and read a package-relative resource after path and size validation. |
| `SkillRegistry::readResourceWithRevision(name, relative_path)` | Return the resource and the manifest and resource SHA-256 values for the bytes read; resources are not pinned across calls. |

Use the repository's `Result<T>` error convention with distinct not-found,
invalid-metadata, duplicate-name, size-limit, path-escape, I/O, uninitialized,
and invalid-content errors. Registry refresh publishes one complete snapshot;
readers observe either the previous or new snapshot, never a partial scan.
Integrate these operations as opt-in built-in tools (for example
`list_skills`, `load_skill`, and `read_skill_resource`) only when registered by
the caller. Each tool must remain subject to the active mode allowlist.

The additive `SkillDelegationContext` primitive carries an exact
action/resource allowlist, fixed principal and tenant, monotonic expiry, and
shared aggregate tool-call/candidate/content-byte limits. Child contexts may
remove permissions and shorten expiry but cannot change identity, extend
expiry, add grants, or reset the shared budget. Root creation must remain in a
trusted host and require a host-supplied authorizer to approve each exact grant
for the authenticated principal and tenant; missing callbacks and policy
denials fail closed. `ToolRegistry::registerDelegatedTool()` and delegated
`invokeTool()` enforce mode allowlisting, the exact `tool.invoke` grant, and
the shared tool-call ceiling before dispatch; ordinary handlers cannot be
called through this path and delegated handlers cannot use ordinary dispatch.
The opt-in `registerDelegatedAssetImpactAnalysisTool()` additionally requires
`graph.read` on the bound graph ID and `timeseries.read` on the bound metric.
It meters adjacency entries, node documents, stored time-series records/chunks,
and decoded samples against the shared candidate/content-byte budget. Graph
traversal charges candidates before examining them; graph and time-series
payload bytes are charged before decoding. Compressed TSStore chunks use a
bounded decoder and fail rather than returning an unverified partial result
when the per-query or shared budget is exhausted. The existing
`registerAssetImpactAnalysisTool()` remains the mode-only opt-in path.

Other handlers must enforce their own resource grants and charge
candidate/content budgets. Skill content, model output, and tool arguments
are not authority sources. RAG and other native executors are not automatically
constrained by this primitive; do not describe it as end-to-end authorization.

### Implementation Notes

The additive `OrchestratorContext::skill_delegation_context` is host-only
request state used by agentic tool dispatch; never derive it from `extra` or
model output. Existing `ToolHandler` registrations remain source-compatible
and retain their mode-only behavior. Tools requiring delegated authorization
must register a `DelegatedToolHandler`; a context-aware call rejects legacy
handlers, and a legacy call rejects delegated handlers.

- The implemented initial metadata contract requires scalar `name` and
  `description`; top-level metadata keys must be unique, and names are lowercase
  package slugs matching the directory.
  Other frontmatter is ignored rather than interpreted as policy.
- Refresh scans configured roots atomically and returns an explicit count.
  Listing returns sorted metadata; frontmatter, instructions, and resources
  enforce UTF-8 and configured byte limits.
- Discovery parses frontmatter and reads the whole manifest under the combined
  frontmatter/instruction limit and remaining aggregate manifest-byte budget
  to compute its digest; it separately rejects an instruction body exceeding
  `max_instruction_bytes` before publication. It counts every immediate root
  entry toward `max_entries_scanned`, including non-directories. Exceeding an
  entry or aggregate-byte budget returns `ERR_LLM_SKILL_SCAN_LIMIT` and retains
  the last successful snapshot. A manifest is read once, but its instruction
  body is included in that read; do not claim zero instruction-body I/O.
- Resource path arguments must be UTF-8 package-relative strings without NUL
  bytes; invalid encoding, absolute paths, and traversal are rejected before
  filesystem resolution.
- Validate the frontmatter and package directory name consistently; do not
  infer authorization from a field in the package.
- Initially let the caller expose the catalog to the selected mode and let the
  model request a matching skill through the loading tool. Do not claim
  automatic intent routing or embedding search.
- Support Markdown references as inert text resources. Scripts may be shipped
  by an upstream package but ThemisDB must not execute them in this scope.
- Keep discovery and reads outside database transactions and avoid logging
  skill bodies or resource contents.
- Preserve compatibility: existing mode packs, tool plugins, MCP bridging,
  and inference call signatures require no changes to use the registry.
- Build and test the extracted package core without linking `themis_llm`; test
  the LLM adapter separately for mode allowlists, delegated dispatch and error
  propagation.

### Test Strategy

- Verify discovery returns metadata without instruction bodies or reference
  contents. Measure manifest and resource I/O separately; a future zero-body
  I/O design requires an explicit revision-identity decision.
- Cover valid/invalid frontmatter, missing required fields, unsupported format,
  duplicate names, missing files, non-UTF-8 input, and each size limit.
- Exercise exact and cap+1 entry/aggregate budgets across multiple roots;
  assert a failed refresh reports `ERR_LLM_SKILL_SCAN_LIMIT` and preserves the
  previous snapshot.
- Test `..` traversal, absolute paths, invalid-UTF-8/NUL paths, symlink escapes,
  root replacement and concurrent symlink/reparse replacement. File validation
  and reads must use the same no-follow native handle.
- Verify mode allow/deny controls still gate every skill tool and a skill cannot
  enable a tool denied by the mode.
- Verify delegation rejects added capabilities and later expiry, preserves
  principal/tenant identity, and shares atomic budget charges across descendants.
- Verify delegated tool dispatch requires both the mode allowlist and exact
  `tool.invoke` grant, charges the shared tool-call budget once before handler
  entry, and rejects legacy/context-free dispatch in either direction.
- Verify delegated asset-impact dispatch rejects missing graph/metric grants,
  meters graph, TSStore, and decoded-chunk work, stops on candidate/content
  exhaustion, and never returns partial analysis results.
- Exercise concurrent list/load/refresh to prove readers never see partial
  registry state.
- Confirm compatibility by loading existing mode packs and running existing
  tool/inference contract tests unchanged.

### Performance Targets

- Benchmark metadata-only discovery with 1,000 package directories on a
  documented release-CI storage profile; proposed p95 target is <= 100 ms.
- Report scan time, package count, manifest and resource bytes, and
  hardware/storage profile. Zero instruction-body I/O is a proposed target,
  not an assertion satisfied by the current digest-based implementation.
- Do not make the latency target a release gate until a reproducible baseline
  exists and maintainers approve the tested storage profile.

### Security / Reliability

- Treat package content as untrusted prompt input; it may contain prompt
  injection or misleading instructions. The model's interpretation cannot
  override system policy or tool authorization.
- Resolve configured roots and requested resources canonically. Reject
  invalid-UTF-8/NUL paths, traversal, absolute paths, all symlinked package
  entries/resources, and files exceeding configured limits; never fall back to
  another package on failure.
- Selected-file validation and reads use no-follow native handles on POSIX and
  Windows. Configured roots remain trusted admission sources because separate
  files do not form one atomic package revision and refresh may admit new valid
  package content.
- Do not run shell commands, binaries, or scripts from a skill package.
- Fail closed on invalid or ambiguous metadata and expose a diagnostic error
  without returning success-shaped empty instructions.
- Keep content out of routine logs, traces, and metrics; record package identity
  and outcome only if existing privacy policy permits.

### References

- [Agent Skills open format](https://github.com/agentskills/agentskills)
- [Anthropic: Equipping agents with Agent Skills](https://www.anthropic.com/research/equipping-agents-for-the-real-world-with-agent-skills)
- [Separate Agent Skills and Excerpt module boundaries](../../docs/architecture/ADR-excerpt-knowledge-entities.md#planned-module-boundaries)
- [Agent Skills extraction roadmap](ROADMAP.md#agent-skills-module-extraction)
- ThemisDB mode and tool contracts: `include/llm/ai_orchestrator.h`
- ThemisDB LLM trust and authority boundaries: `ARCHITECTURE.md`

## Native Asset Impact Analysis (Opt-in)

### Scope

Provide a read-only executor that follows one host-bound outgoing property
graph relation from a start asset and compares a trusted TSStore metric over
two time windows for every reached asset. It is domain-neutral: asset IDs may
represent engineering equipment, financial entities, or other time-series
sources. Optional GeoJSON Point filtering is independent of the metric domain.

### Design Constraints

- The host binds and authorizes one graph ID, edge type, metric, RocksDB
  wrapper, graph manager, and TSStore before registration.
- Package loading does not register or allow the tool. `ModeSpec` remains the
  tool authorization boundary, and the executor accepts no query text.
- Traverse only outgoing edges matching the bound type and graph ID. Return
  errors rather than incomplete traversal results when any hard limit or
  integrity check fails.
- Treat graph and time-series reads as synchronous, non-atomic observations;
  never claim snapshot consistency or causal proof.

### Required Interfaces

- `GraphIndexManager::boundedBfs()` scans a graph-scoped adjacency prefix,
  verifies edge documents, and bounds depth, vertices, examined edges, and
  cooperative traversal time.
- `registerAssetImpactAnalysisTool()` registers `analyze_asset_impact` only
  when the host opts in; the active mode must separately allow it.
- The tool accepts a start asset, depth, two non-overlapping windows, duration,
  and optional geo radius. Graph ID, edge type, metric, and collection scope
  are not user-selectable.

### Implementation Notes

The current executor enforces depth <= 3, 64 vertices, 256 examined adjacency
entries, a cooperative 500 ms graph-traversal deadline, 64 KiB node documents,
and 4,096 samples per window per asset. The start asset is returned at depth
zero. Means are unweighted sample means; empty windows have null means and
delta. Geo filtering accepts a radius up to 1,000 km, skips and counts missing
locations, and fails on malformed locations. The graph timeout cannot interrupt
an individual synchronous RocksDB call.

### Test Strategy

`tests/graph/test_graph_bounded_bfs.cpp` covers graph/type scope, depth, and
fail-closed work limits. `tests/llm/test_skill_registry.cpp` covers the native
tool, mode allowlisting, time-window comparison, optional geo filtering, and
strict failure on malformed matching time-series records against RocksDB and
TSStore. The focused CTest must be built and executed before marking this item
validated.

### Performance Targets

The executor is capped at 64 assets, 256 examined adjacency entries, and
4,096 samples in each window per asset. The graph traversal has a cooperative
500 ms deadline. These caps bound logical work; they do not establish a hard
wall-clock bound for individual storage operations or an aggregate end-to-end
latency SLO.

### Security / Reliability

Bind the graph and TSStore to the same caller scope; do not reuse a registry
across principals. Missing/malformed node or edge data, iterator failures,
invalid samples, invalid locations, and work-limit exhaustion return errors,
not empty or partial success. Host authorization and mode allowlists remain
mandatory; graph traversal itself is not authorization.

## RAG-Readiness Audit Backlog (2026-09-23)

- [ ] Embedding- und Query-Cache Version Governance vereinheitlichen (Target: Q4 2026)
  - Rationale: Persistente Embedding-Caches sind vorhanden, aber Lifecycle-Vertraege ueber Modellwechsel muessen fail-safe sein.
  - Umsetzungsschritte: (1) Cache-Key um Modell-/Tokenizer-Fingerprint erweitern, (2) invalidate-on-model-change als Standard, (3) Migrationspfad fuer Legacy-Caches.
  - Abhaengigkeiten: `src/llm/wiki_index_store.cpp`, `src/rag`, `src/index`.
  - Messbares DoD: 0 stale-cache Treffer nach bewusstem Modellwechsel in Regressionstests; hit-rate Berichte bleiben reproduzierbar.

- [ ] Optionalen Cross-Encoder Re-Ranker als budget-aware Stage integrieren (Target: Q1 2027)
  - Rationale: Hybrid Retrieval braucht qualitaetsgetriebene, aber kostenkontrollierte zweite Ranking-Stufe.
  - Umsetzungsschritte: (1) Re-Ranker API in inference path, (2) Aktivierung ueber query intent + budget guard, (3) telemetry fuer gain/cost ratio.
  - Abhaengigkeiten: `src/rag`, `src/query`, `src/observability`.
  - Messbares DoD: mindestens 80% der Re-Ranking-Aufrufe liefern messbaren Qualitätsgewinn; Kostenbudget pro Query nicht verletzt.
