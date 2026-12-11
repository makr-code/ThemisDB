---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-11"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Proposed ADR: Themis Excerpt knowledge entities

## Status and scope

**Hard-cutover direction approved; execution blocked by open gates.** On
2026-12-02 the user instructed “Wiki/Legacy-`llm_wiki` hart nach excerpt
migrieren”. This confirms Excerpt as the destination and a coordinated breaking
cutover without a compatibility alias, dual-write or legacy fallback. It does
not establish operation-by-operation replacements, close any G1–G6 gate, or
provide evidence for deployed-data conversion, plugin relocation or production
rollout. The 2026-11-30 instruction “weiter, freigabe erteilt” authorized
continuation toward the proposed architecture, not evidence that gate
conditions passed. The version-1 base/profile codec is implemented; the
remaining operations below are not implemented APIs or authorization guarantees.

**Module-boundary decision for planning:** Agent Skills and Excerpt are
separate modules. This boundary is accepted for planning; public contracts,
data migration, implementation and release gates remain subject to the
approvals below.

The target product name is **Themis Excerpt**, with technical module name
`excerpt`. A persistent **knowledge entity**, either **Domain Entity** or
**Personal Entity**, is the functional center. Excerpting, synthesis, retrieval
and review are its capabilities; an LLM is an optional implementation dependency,
not the entity's identity.

The [root roadmap](../../ROADMAP.md) remains authoritative for project and
release status. The [Excerpt module roadmap](../../src/excerpt/ROADMAP.md)
owns delivery tasks for the target module. The legacy
[`llm_wiki` migration backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
owns legacy consumer inventory, replacement mapping and coordinated cutover
gates. The existing module and SDK remain unchanged until an
evidence-complete cutover can replace all classified consumers.

## Context and verified boundaries

| Existing source | Consequence for the design |
|---|---|
| [Plugin SDK](../../include/llm_wiki/llm_wiki_plugin_interface.h) | `ILLMWikiPlugin`, request types, factory identity and edition features are external contracts, not merely filenames. |
| [Core implementation](../../src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp) and [architecture](../../src/llm_wiki/ARCHITECTURE.md) | Placeholder ingestion, in-memory query filtering and fixed dump counts do not implement this entity model. |
| [Entity record schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json) | Existing `entity_type` means page/chunk/claim/edge/evidence package. It does not mean domain/personal. Existing `entity_id` must not silently acquire a new meaning. |
| [Sphere schema](../../src/llm_wiki/schema/knowledge_spheres.schema.json) | Owner, access scope and lifecycle design fields exist; these artifacts do not establish runtime enforcement or equivalence to a knowledge entity. |
| [Workspace contract](../../include/wikipedia/wiki_workspace_orchestrator.h) | Workspace state contains pages, assertions, revisions and tasks, but does not establish trusted entity ownership. |
| [LLM index contract](../../include/llm/wiki_index_store.h) and [RAG adapter](../../include/llm/wiki_rag_source.h) | Reusable reader/writer and injection seams exist; a source chunk is not automatically a scientific excerpt. |
| [Separate RAG index](../../include/rag/wiki_index_store.h) | Its class ownership and consumers must be assessed separately; no global `wiki` replacement. |
| [Architecture generator](../../tools/architecture-generator/generate_architecture.py) | `_parse_llm_wiki` reads Developer Wiki artifacts and emits `llm_wiki` metadata; this is a concrete developer/product naming collision. |
| [Skill registry](../../include/agent_skills/skill_registry.h) and [delegation context](../../include/llm/skill_delegation_context.h) | Explicit package loading and attenuating host-issued grants exist. Neither establishes entity bindings, immutable skill revisions or automatic enforcement by all RAG handlers. |
| [Module gaps](../../src/llm_wiki/MODULE_GAPS.md) and [test registration](../../tests/llm/CMakeLists.txt) | Existing gaps and core/private test ownership must remain visible during migration. |

Karpathy's [LLM Wiki pattern](https://gist.github.com/karpathy/442a6bf555914893e9891c11519de94f)
provides the persistent source/synthesis/rules and ingest/query/lint inspiration.
The scientific excerpt method adds an explicit question, precise source
location, and separation of quotation, paraphrase and interpretation. This is a
methodological choice, not a claim of compliance with a single German standard.

## Planned module boundaries

The target is two independently buildable C++ modules with a host-owned
integration seam. The registry core is in `src/agent_skills/` and its
ToolRegistry adapter remains in `src/llm/`. The current `llm_wiki` module is
not the proposed Excerpt module; its cutover remains open.

| Target module / owner | Owns | Must not own |
|---|---|---|
| `agent_skills` (`themis_agent_skills`) | Portable package metadata and layout; configured-root discovery; package validation; explicit, bounded instruction/resource loading; package/revision identity contract. | Tool dispatch, database access, Excerpt records, entity authorization, script execution, or automatic package installation. |
| `excerpt` (`themis_excerpt`) | `KnowledgeBaseEntity`, domain/personal profiles, source bindings/revisions, excerpts, synthesis, review/publication and entity-scoped evidence operations. | Skill package discovery/loading, LLM provider lifecycle, or implicit permission grants through persisted bindings. |
| `llm` and trusted host integration | Inference and orchestration; optional adapters that expose selected skill operations through `ToolRegistry`; selection, authorization, budgets and coordination across the two modules. | Owning the package catalog or Excerpt knowledge model after their module cutovers. |

`excerpt` may persist a binding to an admitted skill identity and revision, but
does not depend on or call the `agent_skills` registry. The trusted host
resolves bindings, obtains explicitly loaded guidance, and separately
authorizes each operation against Excerpt. Skills cannot grant entity access;
Excerpt cannot activate a skill. No module-to-module dependency or shared
mutable DTO is introduced for this workflow.

The planned public/internal/test layout is `include/agent_skills/`,
`src/agent_skills/`, `tests/agent_skills/` and `include/excerpt/`,
`src/excerpt/`, `tests/excerpt/`, each with its own CMake target and module
documentation. The skill registry core is outside `llm`; the
`ToolRegistry` adapter remains in `llm`. `SkillDelegationContext` remains with
the current host/orchestrator boundary unless independent non-LLM consumers
justify a separately reviewed shared execution-context module. The exact
public namespace remains `themis::llm` for the extracted core; versioning and
Excerpt source/data cutover remain design-gate items;
no compatibility alias or silent migration is assumed.

## Proposed entity contract

### Separate base entity and bounded contracts

The requested foundation is a dedicated **`KnowledgeBaseEntity`**, with
separate domain/personal profiles, evidence records, skill bindings and
host-only execution context. The
[data-contract specification](EXCERPT_DATA_CONTRACTS.md) defines these distinct
responsibilities and their version/migration boundaries. This is not a
reinterpretation of storage `themis::BaseEntity` or the existing Wiki
page/chunk/claim record schema, nor one shared mutable DTO for every consumer.
The base is a bounded knowledge aggregate root; its implementation does not
require a universal inheritance hierarchy.

### Identity and scope

| Concept | Proposed meaning |
|---|---|
| Domain Entity | Durable knowledge context for a subject domain, project or professional object, curated by explicitly authorized actors. Not a DNS domain or tenant. |
| Personal Entity | Personally assigned knowledge context with its own selections, questions, annotations and syntheses. Not an account, principal or authentication provider. |
| Tenant | Host-established isolation and administration context; neither an entity ID nor its kind supplies tenant membership. |
| Workspace | Technical working/storage context explicitly bound to a tenant; not inferred entity identity or an authorization mechanism. |
| Knowledge sphere | Optional grouping/view over knowledge entities, subject to the same access checks; not a second authority or automatic access inheritance. |

Proposed first-slice cardinality: a knowledge entity belongs to one tenant and
one workspace; a workspace may contain multiple entities of either kind.
Multiple Personal Entities per owner and multiple Domain Entities per domain
are allowed. A shared physical backend is an implementation choice, not a
cross-tenant or cross-entity permission. Cross-workspace movement is an explicit
migration, not an ordinary metadata edit.

Use distinct concepts for `knowledge_entity_id`, `knowledge_entity_kind`
(`domain` or `personal`), and the identifiers/kinds of records belonging to that
entity. Existing `entity_type`/`entity_id` record fields require an explicit
schema mapping. Equal strings do not establish equivalent identities.
The identifier encoding and its uniqueness scope remain a B2 decision; tenant
and entity context must accompany every lookup and derived artifact regardless.

Entity creation records a responsible owner and policy reference. Proposed
defaults are personal-private and domain-deny-unless-explicitly-granted; a
Domain Entity is not automatically public. Owner references come from the
trusted host identity model, not an invented parallel user directory.

The aggregate also has separately stored/referenced **skill bindings**: which admitted procedural
knowledge can be used in its context, for which purpose, and under which
policy. A binding is neither tool activation nor a permission grant.
Knowledge records describe what is supported by evidence; skills describe
how to approach a task. Their integration is central to the target, but their
authority, revision and execution lifecycles must not be collapsed.

### Knowledge records and invariants

| Record | Required semantics, not an implemented schema |
|---|---|
| Source revision | Stable source/revision identity, origin, content digest, applicable bibliographic metadata, capture time, locator scheme and usage rights. |
| Source binding | Explicit authorization to use a source revision within a knowledge entity; no permission inheritance from shared storage or another entity. |
| Source fragment | Locatable original content; may be indexed without pretending to be an excerpt. |
| Excerpt | Entity association, question/scope and entries typed as quotation or paraphrase with source-revision locators; annotations separate from source statements. |
| Synthesis | Entity association and versioned claims referencing excerpts, counterevidence and unresolved questions. |
| Derivation/review event | Source and parent revisions, actor/agent, actual model identity if known, prompt/schema versions, time and distinct review/publication decisions. |
| Skill binding | Separate contract referencing the knowledge base entity and admitted skill identity/revision, intended use and policy; no executable code, credentials or grants in the binding. |
| Skill run evidence | Entity and binding identity, skill revision actually loaded, authorized operation/correlation references, source/excerpt revisions, outcome and review disposition; no raw sensitive content by default. |

1. Accepted excerpts resolve to source revisions and locators. A content digest
   checks content identity, not author trust, permission or authenticity.
2. Quotations preserve the selected original text and applicable usage limits;
   paraphrases and comments never masquerade as original quotations.
3. Every evidential synthesis claim resolves through excerpts to primary
   sources. Synthesis does not become an independent primary source when
   queried or ingested again; derivation cycles must be rejected.
4. Contradictions remain explicit. Confidence is not truth or human approval.
5. Entity context accompanies retrieval, caches, jobs, exports and audit.
   Missing or conflicting context fails closed before mutation or disclosure.
6. Source revision changes invalidate dependent published views for the
   applicable freshness policy. Revocation/deletion prevents unauthorized
   output, including cached output; retention is not permission to disclose.
7. Query is read-only. Saving an answer is a separate authorized draft action,
   not an implicit publication. Personal-to-domain publication selects material
   explicitly and does not export private annotations by default.
8. Cross-entity links and shared sources do not grant transitive access.
   Entity transfers/kind changes require explicit rights/provenance handling,
   not a direct enum update or implicit merge.

Proposed lifecycle separates entity administration from record publication.
Entity archival does not erase retention duties; deletion and owner departure
need explicit policies. Record revisions progress through draft, validation,
review and publication. Rejected, stale, revoked and superseded outcomes remain
distinguishable. A revision and policy check must fence publication against
concurrent edits or revocation; exact storage atomicity is a B2/B5 obligation.

## Target topology and operation boundaries

The following is a logical design, not an implementation or a requirement
for separate processes. Arrows denote authorized data or control flow; no
arrow itself grants access. Actual host entry points and adapters are subject
to the EXC-01/02 inventory and contract gates.

```mermaid
flowchart LR
    U[User or application] --> H[Trusted host: identity, policy, budgets]
    H --> O[LLM/host orchestrator: selected workflow]
    O --> K[agent_skills module: admitted packages, explicit loading]
    O --> E[excerpt module: entities and evidence operations]
    E --> A[Source adapters and revision references]
    E --> P[Storage and scoped search projections]
    E --> G[Authorized RAG adapter]
    G --> C[RAG consumer]
    D[Developer Wiki pipeline] --> W[Repository-derived developer context]
    W --> V[Coding agents and maintainers]
```

The Developer Wiki is not a runtime knowledge store and the RAG consumer does
not automatically receive developer context. A future adapter is separately
scoped and approved. The host may use an LLM for compilation or synthesis
when explicitly enabled; entity identity, source evidence and authorized reads
do not depend on a particular model or external provider. The existing
Excerpt guidance package is available for explicit loading, not proof that
the target arrows exist.

| Operation | Request / trusted inputs | Intended effect and authority boundary | Required outcome |
|---|---|---|---|
| Create entity | Requested kind/profile and host-established tenant, owner and policy | Create one matching base/profile as a single usable unit; host authorizes creation and owner assignment. | Ready pair, or no usable pair; reject mismatched kind/tenant and conflicts. |
| Bind and ingest source | Entity reference, source revision/locator, rights and bounded ingest settings | Host authorizes source use for this entity; record source binding and durable, attributable ingestion outcomes. | Per-source complete/partial/failed outcome; retry does not duplicate accepted work. A fragment is not an accepted excerpt. |
| Draft excerpt or synthesis | Authorized evidence, question and optional selected skill/model | Preserve quotations, paraphrases, annotations and original locators; generated content remains a draft. | Explicit draft reference and evidence, or explicit denial, invalid input, timeout, cancellation or failure. |
| Review and publish | Draft revision plus host-resolved reviewer, entity/source rights and current policy | Separate authorized decision; publication fences concurrent changes to the draft, relevant sources and policy. | Published exact revision, or conflict/denial without exposure. A review is not an implicit grant to another entity. |
| Query / RAG | Entity scope, query/options and host context | Read only authorized, eligible evidence; carry scope through projections, caches and any RAG adapter. | Cited results, true empty result, partial result or explicit failure; no implicit save or publish. |
| Bind / use skill | Entity reference, admitted binding and loaded skill/resources | Host independently admits the package and authorizes each operation; binding is not a grant. | Verified revision and scoped execution evidence, or explicit mismatch/denial/failure; no unscoped fallback. |
| Archive, revoke or delete | Entity/source/record reference and authorized administrative intent | Apply approved policy to primary data, derivatives, indexes, caches, exports and retained evidence. | Prevent unauthorized disclosure; report completed and pending cleanup separately. Retention and irreversible external exports require explicit policy. |

These are functional contracts rather than chosen API names or serialized
shapes. Status values, idempotency keys, exact error types, consistency and
timeout bounds require EXC-02 approval. In particular, a cache purge alone is
not proof of revocation: authorization must also hold at disclosure, including
in-flight requests. If the deployed policy store cannot provide the approved
consistency/fencing guarantee, the operation must fail closed rather than
claim immediate revocation. A derived index must be rebuildable from retained,
authorized source records without becoming an independent source of truth.

### Independent record and entity state

The proposed record flow is `draft -> validated -> reviewed -> published`;
rejection returns to a new draft/review decision rather than silently
publishing, and supersession, staleness and revocation are distinct outcomes
attached to the relevant revision. Validation establishes shape and evidence
checks, not factual truth, permission or review. The eligible reviewer,
whether human approval is mandatory for each class, and exact transitions are
approval decisions, not implemented policy.

Entity administrative state is separate: an archived entity is not a
published record, and deleting an entity is not equivalent to source
revocation. Before publication the host must verify the draft revision, entity
status and policy, binding/skill revision if used, and applicable source
rights/revisions at a single documented commit boundary. Unsupported atomic
or equivalent fencing is a release blocker, not a reason to weaken the rule.
Deletion and legal retention must be reconciled by an approved policy; do not
promise erasure of already exported copies or indefinite retention of content.

## Provider and consumer integration

Roles describe direct typed dependencies, not mandatory base classes, a global
service locator, or a new message bus. Reuse existing seams where they fit.

| Provider | Consumer | Proposed contract and evidence gap |
|---|---|---|
| Trusted host context | Entity operations | Verified principal/tenant, entity authorization and policy revision; caller-supplied IDs select a resource but confer no authority. Current end-to-end binding is unverified. |
| Importers/source adapters | Excerpt ingestion | Bounded content plus revision, locators, rights and entity source binding; explicit per-source partial outcomes and retry identity. Core real-content ingestion is open. |
| [`IImporter` / `ImportOptions`](../../include/importers/importer_interface.h), [`SourceConfig` / ingestion lineage](../../include/ingestion/ingestion_manager.h) and `LegalIngestionConfig` | Future Excerpt source adapter | The shared permission callback is optional and checks only `("import", "write")`; `source_id` and in-memory run lineage do not provide immutable source revision, locator stability, current rights or revocation. `LegalIngestionConfig` runs extraction/validation steps and is not a rights contract. Importers may supply bounded content, but they are not authoritative Excerpt source-rights providers. |
| [`WikipediaDumpSource` / `WikipediaRevisionRecord`](../../include/importers/wikipedia_types.hpp) | Candidate Wikipedia-specific Excerpt provider | The records expose a source ID/path and revision ID, timestamp, SHA-1 and text, but no Excerpt SHA-256 manifest, rights-record reference or current-rights/revocation lookup. A future adapter may compute the required digest, but must resolve origin/locator and rights through the selected source authority before admission; these records alone are not an authoritative provider. |
| [`HuggingFaceIngestPlugin` license gate](../../include/importers/huggingface_ingest_plugin.h) | Candidate dataset content adapter | The gate checks a row's license label against `allowed_licenses`, but an empty set accepts any license and an optional hook replaces the configured check. Its audit records the gate result, not an immutable Excerpt revision, rights-record reference/currentness, revocation or operation-specific permission; it is not an authoritative rights provider. |
| [`IStorageEngine`](../../include/themis/base/interfaces/storage_interface.h) and [`TransactionManager`](../../include/transaction/transaction_manager.h) | Future Excerpt repository | `IStorageEngine` exposes key/value operations and scans. Managed transactions and OCC are available for `BaseEntity`, but OCC markers are not shared by every supported writer and do not prove atomic persistence of the Excerpt base/profile pair. Treat these as lower-level building blocks only; no Excerpt storage adapter or writer-independent revision contract is established. |
| LLM/embedding capability | Excerpt compiler/indexer | Explicit model selection, budget, cancellation and timeout; no unsolicited external transmission. Pattern screening is not prompt-injection isolation; hash features are not semantic-model evidence. |
| Storage/index modules | Excerpt core/retrieval | Documented lifetime, commit and recovery boundaries; scope-aware keys and projections, idempotency and rebuild. Optional RocksDB linkage alone proves no integration. |
| Excerpt core/plugin | CLI, integrating applications | Entity lifecycle, source binding, excerpt drafts, review, publication, invalidation and retrieval. These are proposed capabilities, not additions to the current SDK. |
| Excerpt reader | RAG adapter | Authorized candidates with source revision, locator, freshness and publication status; empty results distinguishable from denied/failed retrieval. |
| RAG adapter | Existing modular RAG pipeline | Direct `retrieve_fn` injection; borrowed reader outlives calls, in-flight work finishes/cancels before teardown. Production host wiring remains to be demonstrated. |
| `agent_skills` module and admitted packages | Trusted host / LLM orchestration | Explicitly selected procedural guidance; package identity/revision validation is proposed. Registry loading neither invokes tools nor grants entity access. |
| `excerpt` module | Trusted host / authorized RAG adapter | Entity-scoped evidence and citations; handlers enforce resource rights and current policy. Existing RAG does not inherit this enforcement automatically. |
| [`PolicyEngine`](../../include/server/policy_engine.h), `AuthMiddleware`, `TenantManager` and [`TransactionManager`](../../include/transaction/transaction_manager.h) | [`TenantEntityOperationService`](../../src/server/tenant_entity_operation_service.cpp), conditionally called by [`McpServer`](../../src/server/mcp_server.cpp) | Source implements exact tenant/collection grants and policy, credential and tenant-directory fences through `commitTransactionWithFence`. The service operates on logical collections, not Excerpt entity/profile/source-rights contracts. `McpServer` calls it only when injected; the attachment call is present in a test fixture but no production host attachment was found in this checkout. `get_entity` remains disabled and the HTTP entity handler is not wired. Treat this as a candidate host seam, not an active Excerpt provider or runtime authorization guarantee. |
| Host workflow adapter | Both modules | Resolves an entity's skill reference, checks current grants and shared budgets, and coordinates calls without creating a direct module dependency. |
| Developer Wiki generator | Coding agents and architecture tooling | Repository-derived operational context, independent of the runtime plugin and runtime user data. |

The proposed first-slice repository semantics and host policy mapping are
specified in the
[data-contract SOT](EXCERPT_DATA_CONTRACTS.md#proposed-entity-repository-contract).
The byte-exact `excerpt_<lowercase-hex-id>` resource key and
`read`/`write`/`approve`/`delete` action mapping are a working design, not an
approved production adapter. Source-rights resolution remains independent of
entity grants, and source-binding persistence still needs a current-rights
fence.

Request contracts should distinguish invalid context, denied access, conflict,
unavailable dependency, cancellation, timeout, invalid/stale source, and partial
ingest from successful empty retrieval. Use existing repository error conventions
per boundary, not a universal result wrapper. Document concurrency, ownership,
shutdown and Doxygen requirements before implementing public C++ changes.

Edition/license checks, plugin artifact admission, execution isolation and
operation authorization are separate gates. HTTP/MCP/RPC consumers are planned,
not established by this ADR; each requires registration, a canonical operation
entry point, trusted identity propagation and real ingress evidence.

The [provider/consumer handoff contract](EXCERPT_DATA_CONTRACTS.md#5-providerconsumer-handoff)
specifies the proposed information, authority, failure and lifecycle
boundaries for these connections; it does not add implemented interfaces.

## Skill system: independent modules, host-coordinated integration

### Existing contract versus proposed integration

The [skill architecture](../../src/llm/ARCHITECTURE.md#optional-agent-skill-packages),
[package catalog](../../config/agent_skills/README.md) and
[Developer Wiki context](../../ai_context/developer_llm_wiki/LLM_SKILLS.md)
describe a filesystem-backed, opt-in, read-only catalog. `refresh()` publishes
metadata, `load()` explicitly reads one package and `readResource()` reads a
selected package-relative resource. `registerSkillTools()` exposes optional
tools subject to mode rules. The registry does not execute package scripts,
persist skills in the database, infer dependencies or automatically select them.

`SkillDelegationContext` fixes principal and tenant, permits only exact
action/resource attenuation and shares aggregate call/candidate/content budgets
with descendants. It has no explicit knowledge-entity field, and enforcement
only applies to the delegated handler path. Existing handlers and RAG do not
become entity-authorized merely because this type exists. No current
Excerpt-to-Skill binding is claimed.

The shipped [excerpt-knowledge-entity package](../../config/agent_skills/excerpt-knowledge-entity/SKILL.md)
makes the entity workflow and separate data contracts available as opt-in LLM
guidance. Its package-local checklist supports source-backed excerpting,
synthesis and explicit draft/effect boundaries. Hosts configure discovery and
explicit loading through the existing registry; the package does not implement
the proposed base entity, bindings, persistence or native entity operations.
Without separately authorized entity capabilities, it supports design and
drafting only, not a claimed runtime integration.

### Proposed host-coordinated flow

1. The host resolves authenticated principal, tenant, knowledge entity, source
   rights, mode and finite work/model budgets from trusted request state.
2. The host resolves an explicitly selected, admitted skill binding. Discovery
   metadata, retrieved excerpts and model output cannot create a binding or
   expand privileges. Personal and domain bindings remain independent.
3. The host calls `agent_skills` to explicitly load the selected skill and
   required resources; `excerpt` is not a registry consumer.
   Record a verifiable revision/digest of the content actually used; the
   current registry API exposes no immutable package revision contract.
   A reproducible snapshot/pinning mechanism needs separate implementation,
   including package-resource coverage and change-during-load handling.
4. The host invokes separately authorized operations against the bound entity.
   Proposed canonical resource IDs bind tenant/entity/operation, with exact
   grants rather than wildcards. Tool invocation permission and data permission
   are both required. Every handler checks context and charges supported
   candidate/content work; nested skills cannot reset shared ceilings.
5. Evidence flows from Excerpt to the skill as cited data, never new system
   instructions. For example, the existing `rag-retrieval` and
   `similar-case-research` packages provide guidance, not native Excerpt
   executors or proof of registered retrieval capabilities.
6. Results return with source, skill and execution provenance. Proposed writes
   become authorized excerpt/synthesis drafts and require the separate
   review/publication contract. Loading guidance is not write authorization.
7. Reusable procedural improvements may become **skill candidates**, not
   self-installed skills. Admission, human review, package versioning and
   controlled deployment are separate from knowledge publication; never
   automatically overwrite trusted package roots with generated text.

The effective capability set is bounded by the host-issued grant, current
entity/source policy, active mode and applicable artifact admission. A new
delegated context alone does not enforce later policy revocation: the handler
must recheck the current decision before disclosure or mutation.
Principal/tenant remain fixed across delegation; no implicit entity switch or
permission union when a personal workflow consults domain evidence.

Authorization for any explicit cross-entity operation must cover all inputs
and its destination; ordinary entity-bound handlers reject a mismatched scope.
Personal annotations, intermediate results and cache entries must not leak
through shared skill packages, tool descriptions, counts or run telemetry.

### Independent ownership and integration acceptance

`agent_skills` owns package loading and package identity; `excerpt` owns
knowledge records and entity-scoped evidence operations. The trusted host owns
selection/admission, binding resolution, authorization, executor registration
and lifetime. `llm` supplies an optional orchestration adapter, not either
domain model. Shared operation tracing joins these responsibilities without
introducing a universal agent or provider superclass.

Changes to a skill binding/package invalidate applicable execution/context
caches and mark dependent derivations for policy-driven review; they do not
rewrite original sources or erase prior provenance. Skill unavailability,
revision mismatch, denied loading, exhausted budget and tool failure remain
distinct failures; none silently falls back to an unscoped handler.

The [Agent Skills roadmap](../../src/llm/ROADMAP.md#agent-skills-module-extraction)
tracks extraction and package-contract acceptance. The
[Excerpt module roadmap](../../src/excerpt/ROADMAP.md) tracks target-module
delivery. The
[`llm_wiki` migration backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
tracks coordinated entity-bound integration gates as EXC-S01 through EXC-S04:
contract and resource mapping; revision-bound loading; delegated operation
enforcement; and end-to-end isolation/provenance/revocation evidence. These
are host-integration gates, not a shared module or a claim that the current
registry already enforces Excerpt operations.

## Developer Wiki boundary

The [AI Wiki playbook](../../AI_WIKI_INTEGRATION_PLAYBOOK.md) governs developer
knowledge. The [Developer Wiki](../../ai_context/developer_llm_wiki/INDEX.md) is
derived operational context; root SOT and module sources retain precedence.
Copilot is one consumer, not the identity or exclusive owner of that wiki.

Developer Wiki generation must not require the enterprise runtime plugin.
Server startup must not require Developer Wiki artifacts. No runtime personal
or private domain content flows into repository documentation automatically.
An optional future developer adapter may use the excerpt engine, but must
preserve these boundaries and work without changing normative source priority.

The in-repository architecture-model metadata migration from `llm_wiki` to
`developer_wiki` is implemented with schema version `2.0.0`; its validator
rejects the old shape and the generator emits no `llm_wiki` alias. This is
separate from the product runtime cutover. Keep the physical Developer Wiki
directory, generator inputs and GitHub publishing paths unchanged in that
cutover; this avoids conflating Wikipedia import, repository wiki publication
and the Excerpt product.

## Naming and migration packages

### Initial classified cutover inventory

This is a source-backed starting inventory, not proof that all in-tree,
external, deployed or private consumers have been found. Earlier C++ language
service searches reported 32 `WikiIngestOptions`, 30 `WikiQueryOptions` and 12
`ILLMWikiPlugin` references; current lookups return zero for selected legacy
symbols and the `KnowledgeBaseEntity` control symbol. The contradictory
results are not complete consumer coverage. Names in the target column remain
subject to the contract/ABI decisions.

| Existing surface and evidence | Classification / intended treatment | Outstanding evidence |
|---|---|---|
| [`ILLMWikiPlugin`, request/result types, IDs and factory constants](../../include/llm_wiki/llm_wiki_plugin_interface.h) and [factory definition](../../src/llm_wiki/wikipedia/llm_wiki_plugin_factory.cpp) | Public SDK/ABI and plugin identity; coordinate client recompilation and factory/plugin ID cutover, not a filename-only change. | Actual external consumers, binary exports, supported version pairs and private implementation ownership. Header examples and declared guarantees are not proof of deployed wiring. |
| [`themis_llm_wiki`](../../src/llm_wiki/CMakeLists.txt), [private plugin build](../../plugins/themisdb_llm_wiki/CMakeLists.txt), [focused test links](../../tests/llm/CMakeLists.txt) and [top-level target check](../../cmake/CMakeLists.txt) | Build and test ownership; establish independent `themis_excerpt` and migrate only classified consumers. The root build creates a static `themis_llm_wiki`; the separately tracked plugin directory defines a static implementation library and shared plugin with its own source tree. | Both source trees are tracked and their same-named implementation, workspace-orchestrator and factory files differ. Classify each target's intended deployment role, designate authoritative source ownership, and map test translation units/link inputs per build profile before consolidating or removing either tree. Confirm edition matrix and exact installed targets. |
| [Edition gate](../../src/llm_wiki/edition_gate.cpp), [`WITH_PRIVATE_LLM_WIKI` registration](../../cmake/PrivatePlugins.cmake) and [option](../../cmake/features/PrivatePluginFeatures.cmake) | Compile-time feature and private plugin build boundaries; no automatic change to entitlements. | In this checkout `plugins/themisdb_llm_wiki/` is a normal tracked directory, not a Git submodule (no `.gitmodules` entry or gitlink), although its implementation header describes `plugins/private/themisdb_llm_wiki`; `cmake/PrivatePlugins.cmake` and the plugin table use the root `plugins/themisdb_llm_wiki/` path, while the architecture diagram places it under `plugins/private/`. `plugins/private/README.md` does not provision this plugin. Resolve repository and implementation ownership, authoritative source tree, and approved destination with the owners before moving, deleting or packaging any implementation. No private implementation is moved into Community/Minimal. |
| [Skill registry](../../src/agent_skills/skill_registry.cpp), [LLM adapter](../../src/llm/skill_tool_adapter.cpp) and [focused target source list](../../tests/llm/CMakeLists.txt) | Registry core and adapter have separate source ownership; the public namespace is retained and header paths change. | Verify configured build variants, external consumers and installed artifacts; revision identity remains open. |
| [Wiki record schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json), [workspace code](../../src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp) and [data contracts](EXCERPT_DATA_CONTRACTS.md) | Persisted record identity, files and proposed entity contracts are different migration surfaces. Preserve IDs or explicit mappings; quarantine unknown ownership/locators. | Inventory real deployments, formats, readers, backups and restoration; do not infer owner/kind from filenames. |
| [Python MVP CLI](../../scripts/llm_wiki_mvp.py), [use-case guide](../../docs/use-cases/LLM_WIKI_MVP.md), [MVP design note](../../docs/architecture/llm_wiki_mvp_adr.md), [secondary-index design](../../docs/architecture/wiki_secondary_index.md) and [tests](../../tests/test_llm_wiki_mvp.py) | A separate in-tree producer supports a `wiki-mvp-2` workspace and an `mvp-1` JSON index containing chunk text, source locations and embeddings. The design notes also describe a C++ secondary-index/RAG path; their production-status statements are documentation claims, not evidence of deployed consumer wiring. None of these artifacts establish a product entity or Developer Wiki binding. | Verify actual C++ call sites, builds and deployed consumers, and determine whether the Python CLI is Developer Wiki tooling or product data. Resolve owner and rights before retiring or migrating any data. The read-only inventory has a separate `--index-artifact` mode for derived JSON indexes; neither mode proves deployment, ownership or rights. |
| [`JsonWikiIndexReader`](../../src/llm/wiki_index_store.cpp), [`WikiRagSource`](../../src/llm/wiki_rag_source.cpp), [reader contract](../../include/llm/wiki_index_store.h) and [plugin build](../../plugins/themisdb_llm_wiki/CMakeLists.txt) | This is a source-backed retrieval consumer: `JsonWikiIndexReader` accepts a JSON object with a `chunks` array, maps text/path/line metadata into BM25 chunks and ignores stored vectors; `WikiRagSource` adapts results to RAG candidates. The `mvp-1` envelope is structurally compatible, but direct writer-to-reader execution is not established. The monorepo plugin target compiles these units; the LLM roadmap says the core plugin is not yet connected to this index. | A targeted source search found `retrieveFromWiki` invocations only in the API example and tests; C++ semantic lookup remained unavailable while parsing was underway, so this is not proof of no dynamic or external callers. Determine real `retrieve_fn`/plugin wiring and deployed consumers. The reader/RAG candidate contract carries no trusted entity owner, tenant, source revision or rights decision; it is not an Excerpt provider or publication authorization boundary. |
| [`themis::rag::WikiIndexStore`](../../include/rag/wiki_index_store.h), [implementation](../../src/rag/wiki_index_store.cpp) and [core source list](../../cmake/CMakeLists.txt) | A distinct generic ranking component from `themis::llm::WikiIndexStore`: it accepts caller-provided document IDs/text and vectors and returns ranked IDs/scores. It has no `wiki/state.json` or `mvp-1` reader and is not evidence of a legacy Wiki consumer or Excerpt provider. | Confirm any host feeding Wiki data into this generic index and map IDs/content to an authoritative entity/source contract before treating it as an Excerpt consumer. Core compilation alone does not establish runtime use, ownership, revision identity or rights. |
| [Generator](../../tools/architecture-generator/generate_architecture.py), [validator](../../tools/architecture-generator/validate_architecture.py) and [model README](../../tools/architecture-generator/README.md) | Architecture-model schema `2.0.0` uses `developer_wiki` for Developer Wiki metadata; `llm_wiki` remains only where it identifies the runtime module and dependency edges. | The in-repository generator, validator, documentation and model are migrated together. External consumers of the generated JSON remain unknown; schema version 2.0.0 is a breaking change, with no v1 alias. |
| [Developer Wiki generator](../../tools/architecture-generator/generate_architecture.py) and [maintenance workflow](../../.github/workflows/maintenance-docs.yml) | `_parse_developer_wiki` writes `developer_wiki` metadata. The `llm_wiki_*` dispatch inputs still control synchronization of `ai_context/developer_llm_wiki/`; they are not runtime-plugin configuration. | The schema `2.0.0` migration is implemented and covered by generator/validator tests. Keep workflow input names out of the product ABI cutover; external/manual dispatch callers are not inventoried, so any input rename needs a separate workflow migration. |
| [`src/llm_l_wiki/README.md`](../../src/llm_l_wiki/README.md) and [architecture](../../src/llm_l_wiki/ARCHITECTURE.md) | Documentation-only planning path; no public header, build target or direct tests are established. | Do not treat this similarly named path as the runtime successor, an Excerpt provider or a fallback. |

This inventory informed the accepted G1/G2 first-slice direction. It does not
complete external consumer or deployment discovery, prove every declared
behavior implemented, change the public API or satisfy later runtime/build
and release gates.

### Legacy API operation crosswalk (G1/G2)

The following crosswalk interprets the declared public contract in
[`llm_wiki_plugin_interface.h`](../../include/llm_wiki/llm_wiki_plugin_interface.h)
against the current Excerpt module. It is not proof that each declared behavior
is implemented or deployed. Every operation must receive an explicit
replacement or retirement disposition before the breaking SDK/build cutover;
no method is safely migrated by renaming its symbol.

| Legacy surface | Intended provider / consumer after cutover | Excerpt coverage and required disposition |
|---|---|---|
| Plugin identity, `initialize`, `shutdown`, factory symbols and edition gate | Build/package and trusted host own module loading, configuration and lifecycle. | `themis_excerpt` is currently a static contract library, not a plugin. Choose and test the host integration/package boundary; remove the old plugin ABI only with classified consumer rebuilds. |
| `ingest`, `wikiIngest` | Source adapter supplies a captured source revision; host admits the source/binding, authorizes entity use and coordinates persistence; Excerpt owns entity-scoped evidence contracts. | Draft codecs can represent attributed quotation/paraphrase, but ingestion, authoritative source revision, rights, binding admission and storage are absent. Define partial-failure and retry semantics; do not convert Wiki chunks to excerpts without source/locator validation. |
| `query`, `wikiQuery`, including `save_as_page` | Retrieval/index provider returns candidates to a host that authorizes disclosure and selects an entity; Excerpt may represent reviewed synthesis as a draft. | No Excerpt query/retrieval API exists. Candidate retrieval is not synthesis or publication. Decide the separate retrieval provider and whether saved results become draft-only synthesis; never preserve automatic page writes as implicit publication. |
| `wikiInit` and workspace file layout | Host/storage provider creates the entity and matching profile atomically and owns durable workspace association. | The base/profile codec only checks JSON shape. It provides no storage, lifecycle, transaction, path ownership or readiness operation. |
| `wikiLint` | Excerpt validation may check evidence/reference consistency; host and source providers resolve staleness, policy, review tasks and operational diagnostics. | Current bounded checkers validate only supplied snapshots. Orphan/backlink checks, source freshness, re-anchoring and contradiction-task lifecycle have no equivalent; assign each explicitly or document its retirement. |
| `ingestWikipediaDump` and `WikiDumpIngestOptions` | A source-specific Wikipedia importer/provider, with separately authorized source admission and edition packaging. | This is not a generic Excerpt operation. Decide whether the importer remains a separate provider or is retired; preserve checkpoint, article-limit, projection and failure semantics only if explicitly in scope. |
| `stats` and retrieval evaluation metrics | Host/service telemetry owns operational and quality metrics, with privacy/retention policy. | Excerpt has no statistics API. Identify required metric owners and consumers; do not add index or evaluation state to entity records by renaming fields. |

### Data migration discovery and reconciliation contract

The following source observations identify **candidate formats**, not the
formats installed in any deployment. The same workspace may contain multiple
artifacts; neither the filename nor a version string alone proves a writer,
schema, completeness or authority.

| Candidate surface | Source observation | Migration treatment proposed for G1/G4 |
|---|---|---|
| Workspace orchestrator | [Orchestrator](../../src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp) initializes `wiki/state.json` with `wiki-cpp-1`, pages, revisions, links, assertions and tasks. It writes source copies under `raw_sources/` by basename, skips an existing destination, and writes page files by slug. Source references and generated revision IDs are not necessarily verified original content revisions. | Identify the actual writer and capture state, pages, sources and logs together. Detect missing files, duplicate basenames/slugs, ambiguous revisions and changed contents; do not assume the copied source or truncated page text is a complete, verified original. |
| Workspace state manager | [Manager](../../src/llm_wiki/workspace_state_manager.cpp) uses the same relative `wiki/state.json` path but serializes a different state shape, including object-valued links/tasks and `workspace_root`; it also writes `wiki/state.log`. The [header](../../include/llm_wiki/workspace_state_manager.h) describes SHA-256, while the implementation's `computeSHA256` actually emits a `sha256:`-prefixed 64-bit FNV-1a variant. A missing checksum is accepted by its validator. | Discriminate formats by verified writer and validated shape, not path or checksum prefix. The legacy checksum is not SHA-256 and is not integrity/authenticity evidence. Preserve it as legacy metadata if needed, calculate separately labeled cryptographic digests over captured bytes, and investigate mixed/overwritten state before conversion. |
| Python MVP workspace and index | [Python writer](../../scripts/llm_wiki_mvp.py) initializes `wiki/state.json` as `wiki-mvp-2`, with source/page maps and link/assertion/task lists; it records page paths and source IDs, and copies source files into `raw_sources/`. Its separate `mvp-1` index artifact stores chunk text, source path/line ranges and embeddings. | The read-only inventory recognizes and reconciles `wiki-mvp-2` state, page files and source copies. Its `--index-artifact` mode validates the `mvp-1` shape and embedding dimensions while emitting only file hashes, counts and issue codes; it never emits chunk text, source paths or vectors. Identify deployed artifacts and rebuild or quarantine only after source, rights and owner mapping are verified. |
| RocksDB wiki store | [Store](../../src/llm_wiki/rocksdb_wiki_store.cpp) accepts string keys and JSON strings; its `scan()` returns no status, returns immediately if closed and does not check the iterator's final status. [Tests](../../tests/llm/test_wave_next_llm_wiki_rocksdb.cpp) exercise selected direct store paths, not all deployed stores. | Discover configured databases and key/value formats per deployment. A callback count or completed `scan()` alone cannot establish complete enumeration; require a status-reporting snapshot/export procedure and independently reconciled inventory. Unreadable/partial enumeration blocks cutover. |
| Wiki entity schema | The [schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json) describes page/chunk/claim/edge/evidence-package records; `entity_id` is not required, `content` is extensible and provenance is record-level. This schema is not the workspace-state format. | Validate actual payloads against their identified format and version; preserve source identifiers when present, record explicit mappings when absent or colliding, and quarantine missing ownership, provenance, source revision or locator rather than infer a knowledge entity from a record type. |

Proposed offline conversion rules, to be approved before implementation:

1. **Capture and classify:** freeze all relevant writers at a documented
   consistency boundary; inventory each workspace, database, log and binary
   configuration, including its writer/version and authority. Capture a
   restorable snapshot without modifying it. Calculate labeled cryptographic
   digests over the captured bytes and protect the manifest; a digest alone
   neither authenticates the source nor proves the snapshot is complete or
   mutually consistent. If writer identity, supported format, snapshot
   consistency or complete enumeration cannot be established, stop that
   scope instead of interpreting empty or partial output as success.
2. **Map without promotion:** use an approved, tenant-scoped mapping for
   base/profile, owner and source rights. Record each source artifact and
   record's origin, identity, version, destination and transformation
   outcome. A page, assertion or chunk is not an accepted excerpt or
   synthesis merely because it exists; create draft candidates only when
   required provenance and locator checks pass, and preserve unknown or
   unsupported material in access-controlled quarantine for review.
3. **Account and validate:** define the counted unit per source format and
   retain an immutable inventory of those units. For each unit record exactly
   one disposition: converted, quarantined, or explicitly excluded with an
   approved reason; reconcile inventory count to those dispositions even when
   a unit produces zero or multiple destination records. Separately reconcile
   generated IDs, collision resolution, references and derived indexes. Do
   not print raw personal content in reports; protect manifests and quarantine
   with the source's applicable access and retention policy.
4. **Restart and restore:** write only to an isolated destination, retain
   deterministic mapping and progress records across interruption, and reject
   conflicting reruns rather than duplicate or silently replace records.
   Rebuild indexes from validated destination records and verify a restore of
   the original snapshot. A quarantine disposition is not publication and a
   successful restore test is not evidence that content or permissions were
   valid.

Before G4, rehearse all source-backed workspace state shapes, including
`wiki-mvp-2`, and the actual deployed variants; inventory each `mvp-1` index
artifact with the tool's content-free `--index-artifact` mode. Include missing
or invalid checksums, mislabeled legacy hashes,
duplicate basenames/slugs, absent source/locators, unknown entity ownership,
truncated pages, unreadable/partial scans, interrupted conversion, rerun
conflicts and restore. Capture source and destination counts, quarantine and
exclusion reasons, digest algorithms and test outcomes without exposing
private content. The supported format set, authorization for retained copies,
collision resolution, checksum replacement, policy and rollout remain human
decisions; these are acceptance requirements, not implemented migration code.

### Build, plugin and test ownership: observed snapshot

The following observations were made from this worktree on 2026-12-02.
They classify source/build declarations, not the contents of deployed
artifacts or the legal ownership of any repository. No build was run as part
of this inventory.

| Surface | Observed boundary and migration decision needed |
|---|---|
| Core library and header SDK | [Core CMake](../../src/llm_wiki/CMakeLists.txt) defines static `themis_llm_wiki`; [root CMake](../../cmake/CMakeLists.txt) adds it whenever the source directory exists, without an edition gate. It is absent from `THEMIS_ALL_MODULES`, so it is not linked through the modular `themis_core` interface or included in modular target installation. The tracked build files show no product link declaration beyond test wiring; the root install still copies the public header tree. | Confirm actual package contents and supported SDK/CMake consumer contract. A repository search is not evidence that external or dynamically configured consumers do not exist. |
| Plugin build and implementation divergence | [Plugin CMake](../../plugins/themisdb_llm_wiki/CMakeLists.txt) defines a separate static implementation target and shared plugin with install rules. Byte-level comparison confirms that its implementation, workspace-orchestrator and factory source files differ from same-named files in `src/llm_wiki/`. It is not the core target. Decide authoritative source, artifact ownership, edition admission and ABI migration independently; do not treat one target's test result as evidence for the other. |
| Excerpt package | [Excerpt CMake](../../src/excerpt/CMakeLists.txt) builds and installs `themis_excerpt`, its public headers and a `ThemisExcerpt` CMake package from both standalone and root-project development installs. A build-free root regression installs and relocates package metadata and configures a consumer; it does not compile/link or run a C++ consumer. Separately, on 2026-12-11 the Windows Debug Community target and standalone Debug/Release targets compiled the codecs; the relocated root C++ consumer passed 1/1 CTest, and the standalone focused suite plus relocated consumer passed 2/2 CTests in each configuration. This validates the current contract/package path, not a full root Release build, plugin or replacement runtime. The packaging boundary is distinct from both legacy Wiki targets. |
| Source/runtime package boundary | [`scripts/archive-version.sh`](../../scripts/archive-version.sh) uses `git archive`; root CPack uses `CPACK_SOURCE_IGNORE_FILES`; runtime install and ZIP staging copy directories from `THEMIS_RELEASE_RUNTIME_DIRS`. Community/Minimal exclude the tracked Wiki plugin source path from source archives and runtime packages. Root private-plugin registration also rejects `WITH_PRIVATE_LLM_WIKI=ON` for those editions, preventing the plugin's explicit install rules from bypassing the directory filter; other editions retain existing behavior. Temporary-repository source ZIP probes and build-free CMake configure/install regression tests verified local packaging/admission rules, not published package contents. An ignored local Community ZIP dated 2026-08-21 contains the plugin source tree, but its provenance is unverified and it is not evidence of a current or published package. |
| Git and workflow boundary | [Private-plugin registration](../../cmake/PrivatePlugins.cmake) describes `plugins/themisdb_llm_wiki` as an optional private submodule, but [`.gitmodules`](../../.gitmodules) declares no such entry and `git ls-files --stage` lists files in that path with mode `100644`, not a `160000` gitlink. The submodule pin gate, reusable validation setup and cleanup workflow still name this plugin. These declarations do not establish provenance or authorization to relocate code. A maintainer must determine ownership, approved private destination and Community/Minimal packaging boundaries before cutover. |
| Plugin location probe | At the current `plugins/themisdb_llm_wiki` location, the plugin's `../../../include/llm/wiki_chunk_splitter.h` probe resolves outside this repository's root and was absent; the root header exists. Its optional test switch also points to a `tests` subdirectory without a `CMakeLists.txt` in the current worktree. These are configuration observations, not proof of a configured-build failure or behavior in a provisioned private checkout. Verify supported placement and build modes separately. |
| Wiki focused tests | [`tests/llm_wiki`](../../tests/llm_wiki/CMakeLists.txt) source-wires standalone targets from `src/llm_wiki`; its runtime-hardening target also compiles the root plugin implementation and workspace orchestrator. [`tests/llm`](../../tests/llm/CMakeLists.txt) links `themis_llm_wiki` or compiles root fallback sources for Wiki targets. Its provenance-focused target conditionally links `themisdb_llm_wiki_cpp` or compiles the plugin workspace source alongside the root implementation; the Phase B integration target uses a self-contained mock. The plugin CMake option requests a `tests/` subdirectory that is absent in this checkout. | These are source-registration observations, not compiled or executed evidence. Record exact sources and results per supported configuration, resolve mixed/overlapping implementations, and do not infer deployed equivalence from target presence. |
| Skill focused tests | [Modular LLM test registration](../../tests/llm/CMakeLists.txt) compiles the skill registry with the orchestrator; the [root test registration](../../tests/CMakeLists.txt) also has a conditional direct-source path and may alias a canonical target. [Root build sources](../../cmake/CMakeLists.txt) include the registry in the LLM build. Inventory each selected configuration before moving registry tests to `agent_skills` and retaining separate LLM adapter tests. |

For implementation and cutover evidence, retain a matrix with configuration,
selected target, actual translation units, linked libraries, package/edition
and test result; test independently built core, plugin and skill-module paths.
G1/G2 acceptance does not authorize a compatibility fallback, an ownership
move or an unapproved source change. External SDK consumers and deployed
plugin installations remain unverified; semantic C++ reference discovery is
still blocked by parsing.

| Package | Proposed action and acceptance |
|---|---|
| EXC-01: design inventory | Approve names, entity/workspace cardinality, ownership and API/data boundaries; classify active SDK, CLI, build, schema, package and external consumers. |
| EXC-02: contract/baseline | Reconcile supported operations and errors; isolate core/private test wiring; record real behavior and existing failures without promoting fixtures to product evidence. |
| EXC-03: coordinated rename | `src/include/tests/benchmarks` module scope -> `excerpt`, core target -> `themis_excerpt`, plugin namespace -> `themis::plugins::excerpt`, SDK -> `IExcerptPlugin`; migrate all proven consumers together. Do not blanket-rename unrelated RAG classes, Wikipedia or Developer Wiki. |
| EXC-04: offline conversion | Inspect actual formats, back up/restore, map records and knowledge entities explicitly, convert separately, validate and rebuild derived indexes before switching. |
| EXC-05: functional slice | Real source -> entity-bound excerpt draft -> review/publication -> authorized retrieval -> RAG, including restart, invalidation and failure handling. |
| EXC-06: release evidence | Actual configured test results, representative benchmarks, recovery/rights matrix, operator instructions and maintainer sign-off. |

EXC-02 depends on EXC-01 and the EXC-E01 contract design, not its completed
implementation. The user accepted G1/G2 on 2026-12-11; that acceptance
authorizes implementation against the documented first-slice direction.
EXC-E01/E02/E03 implementation and focused acceptance evidence remain tracked
work. EXC-03 depends on EXC-02 implementation and acceptance evidence, in
addition to the accepted G2 direction;
EXC-04 on EXC-02/03 and EXC-E04;
the skill-enabled EXC-05 on EXC-04, EXC-S02 and EXC-S03; EXC-06 on EXC-05
and EXC-S04. EXC-S04 validates the registered paths delivered by EXC-05;
it is a prerequisite for acceptance, not for starting EXC-05. These packages do not declare existing
`LW-GAP-*` or `LWP-*` requirements closed. Keep an explicit traceability map.

### Existing gap and acceptance traceability

This is a proposed crosswalk, not replacement of the
[module gap register](../../src/llm_wiki/MODULE_GAPS.md), the
[module waves](../../src/llm_wiki/ROADMAP.md#wave-plan) or the
[root LLM Wiki gates](../../ROADMAP.md). A listed package contributes to a
requirement; completing it does not automatically close the original gap,
change a release gate or establish that a private implementation has the same
behavior as the inspected core.

| Existing gap | Excerpt planning connection | Remaining decision or closure evidence |
|---|---|---|
| LW-GAP-01: placeholder ingestion | EXC-02/E02 specify source and evidence; EXC-05 plus module Wave 2 require real ingest. | Content-derived chunks, source locators, bounded errors and restart/partial-write results on the actual selected implementation. |
| LW-GAP-02: unindexed option-ignoring query | EXC-02/05 and Wave 3 require scoped, attributable retrieval; the [LLM index contract task](../../src/llm/ROADMAP.md#wiki-secondary-index-phase-a-2026-07-27) covers its separate reader/RAG provider. | Prove options, actual content and attribution, empty versus backend failure, isolation and restart through the selected ingress, not a mock. |
| LW-GAP-03: fixed Wikipedia counts | EXC-01/02 inventory and decide supported operations; Wave 2 requires real gated import or explicit disablement. | Owner decides whether the successor supports this separate source adapter. If supported, exercise a real dump fixture and edition/sub-feature denial; if disabled, remove the success-shaped path and update its contract. |
| LW-GAP-04: edition versus licensing | EXC-01/03 classify editions, plugin ownership and artifacts; EXC-06 retains release evidence. | Verify actual packaged builds and license-manager integration independently of entity authorization and plugin admission; changing the product name is not license approval. |
| LW-GAP-05: incomplete process-policy control plane | EXC-01/02 inventory supported policy behavior and its owner; Wave 4 covers reload/failure. | Decide for each claimed behavior whether to implement and test it or explicitly remove/disable that claim. Entity policy and the existing process YAML are not interchangeable. |
| LW-GAP-06: mislabeled non-cryptographic checksum | EXC-E04/04 require classified snapshot, conversion and restore; Wave 4 owns the integrity contract. | Approve the threat model and integrity mechanism, distinguish the legacy checksum from authenticated integrity, and test corruption/tampering as applicable. Migration digests alone do not authenticate data. |
| LW-GAP-07: distinct workspace formats and locking | EXC-E03/E04 and EXC-04 require explicit storage mapping, format classification and restore. | Identify deployed writers/formats and test concurrent access, conversion, interruption and recovery; a shared filename does not establish a shared schema. |
| LW-GAP-08: design-only knowledge spheres | EXC-01/02 and E01/E02 define the new entities and evidence; Wave 6 remains separately open. | Product and module owners decide whether spheres remain supported and how they relate to entity profiles. Do not equate sphere, workspace and knowledge identity or silently discard existing sphere requirements. |
| LW-GAP-09: thread-safety mismatch | EXC-02 fixes the host/API contract; EXC-05/06 and Wave 4 require configured execution evidence. | Align declarations and implementation; test concurrent query/ingest/lint/stats with lifecycle and shutdown, including provider lifetime and cancellation. |

| Existing root acceptance group | Proposed evidence relationship; all remain open |
|---|---|
| `LWP-01..08`: ingest/query and Recall@k >= 0.80 | EXC-05 provides the real path and EXC-06 retains the fixed-corpus, labeled relevance evidence; citation, authorization and restart checks are additional Excerpt requirements. A passing relevance fixture alone is not functional or security sign-off. |
| `LWP-09..16`: workspace lifecycle/log/page/orphan behavior | EXC-02/04/05 and E04 establish chosen effects, storage/migration and recovery; independently verify the retained legacy workspace contract or obtain an approved replacement. Read-only Excerpt query does not silently waive existing page/log tests. |
| `LWP-17..20`, `LWP-GATE-01` | EXC-02/06 cover explicit supported guardrail and edition outcomes; separately test host authorization, artifact admission and feature licensing. Pattern checks alone are not authorization or injection isolation. |
| `LWP-INT-01..04`, `LWP-WIKI-01..02` | Root requests real RocksDB integration and Wikipedia gate evidence. The similarly named [integration test](../../tests/llm/test_llm_wiki_phase_b_integration.cpp#L1-L15) declares an inline mock with no RocksDB; it cannot satisfy the live-backend gate by its name alone. Establish actual implementation, test registration and configured outcomes. |
| `LWP-PERF-01` and Phase B performance targets | EXC-06 retains corpus, source revision, hardware, configuration and measured results for each root workload/threshold; synthetic fixtures or successful build discovery do not satisfy these measurements. |

The root roadmap references `plugins/themisdb_llm_wiki/ROADMAP.md` for the
full individual LWP list, but that path is absent in this worktree. Obtain the
authorized source and owner decision before mapping individual cases or
declaring equivalence. Root checked historical implementation/metrics claims
also cannot be inferred for the core implementation: its
[`stats()`](../../src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp#L508-L512)
delegates to [workspace statistics](../../src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp#L791-L821)
without populating evaluation metrics. Verify each supported implementation
and preserve the existing root gate until its owner resolves the discrepancy.

Factory names, plugin IDs, feature/license keys, install names and persisted
formats require a coordinated cutover decision. Private implementation remains
in the provisioned private plugin-named submodule; verify actual Gitlink,
repository owner and approved private path first. Nothing here authorizes moving
private sources into the public core or changing edition entitlements.

Conversion must not infer domain/personal ownership from a directory or turn
placeholder chunks into accepted excerpts. Unknown ownership/locators go to
visible quarantine/review. Preserve original IDs or provide a complete mapping.
An existing record ID must not be reinterpreted as a knowledge-entity ID.

Pause writes for cutover and retain a tested restore point. Before new writes,
rollback can restore old binary/configuration/data together; after new writes
it requires explicit reconciliation. No silent old-format fallback, dual write
or alias API. Any temporary compatibility path requires prior human approval,
an owner and a removal target.

### Cutover and recovery sequence

1. **Inventory and approval:** classify each SDK symbol, target, plugin ID,
   factory, config/license key, persisted format and actual consumer by owner,
   edition and compatibility impact. Include external consumers and private
   submodule ownership where verifiable; unknowns block the relevant cutover.
2. **Freeze contracts:** agree target names and schema versions, supported
   version combinations, resource budgets and the no-fallback rollout. Map
   `LW-GAP-*`/`LWP-*` to the new work without declaring those gaps resolved.
   The architecture generator's `llm_wiki` metadata is a Developer Wiki
   schema change, not a product migration: inventory and version its consumers
   independently, coordinate their switch, and do not rename the runtime
   module in generator dependencies merely because the metadata key changes.
3. **Prepare offline:** stop writes at the agreed boundary, capture and test
   restore of binaries, configuration and source data, and convert into a
   separate destination. Dry-run and conversion reports include stable record
   mappings, provenance/locator checks, counts, collisions and quarantined
   entries; unknown owner, rights or source provenance never become published.
4. **Reconcile and switch:** validate destination and references, rebuild
   derived indexes, verify edition/license admission and perform a coordinated
   binary/configuration/data switch. A failed gate leaves the old deployment
   authoritative; do not serve a partially converted destination.
5. **Recover:** before the first new write, restore the tested old deployment
   and snapshot together. After a new write, stop traffic and preserve both
   datasets; reconcile or export new writes under an explicitly approved
   procedure before any rollback. If reconciliation is unavailable, rollback
   cannot claim zero data loss. Record the decision, operator and evidence.

The private plugin implementation remains inside the provisioned private
submodule; this public plan neither supplies its implementation nor approves
private artifacts in Community/Minimal packaging.

### Gate evidence and decision ownership

The user explicitly confirmed G1 and G2 acceptance on 2026-12-11. This
authorizes continued work against the documented first-slice direction; it
does not claim that external deployments or consumers were inspected, nor does
it close G3-G6. The in-tree evidence and remaining unknowns below stay in force.
Roles below are proposed accountabilities, not individually named approvals.

The user's 2026-11-30 authorization to proceed is recorded in
[Proceeding authorization and baseline](#proceeding-authorization-and-baseline).
It does not fill in undecided protocol details or replace the required
inventory, configured baseline and gate evidence.

| Gate | Decision owner roles | Required input / exit evidence |
|---|---|---|
| G1 / EXC-01 | Product, module and security maintainers | Approved glossary, names, edition boundary, entity cardinality and classified consumer/data inventory; unresolved external/private consumers tracked. |
| G2 / EXC-02 and EXC-E01 | Entity, LLM, security and storage owners | Versioned operation and base/profile contracts, proposed boundaries for evidence and host context, access/review policy, source and skill revision rules, consistency/fencing choice, baseline failures and focused acceptance cases. Implementation of E02/E03 remains separately tracked. |
| G3 / EXC-03 | SDK/build, deployment and affected consumer owners | Approved breaking-change and packaging plan, coordinated consumer/ABI evidence, Developer Wiki metadata schema/version and independently verified consumer migration. |
| G4 / EXC-04 and E04 | Data migration and operations owners | Isolated dry-run, mapping/quarantine reconciliation, validated destination, tested backup/restore and a signed cutover/rollback procedure. |
| G5 / EXC-05, S02 and S03 | Entity, LLM/RAG, security and test owners | Real entity-scoped source-to-evidence-to-RAG path, admitted revision-bound skill loading and enforced execution, plus restart, denial, revocation and failure results. |
| G6 / EXC-06 and S04 | Release, operations and human acceptance owners | Configured end-to-end isolation/provenance/budget tests, measured corpus/performance evidence, runbook, known risks and explicit sign-off. |

Gates may require different artifacts at design review and actual release:
G1/G2 acceptance authorizes implementation of the documented baseline, while
runtime gates later prove the guarantees. The specific operational parameters
and test evidence listed below still need to be supplied by implementation;
G3-G6 remain separate cutover and release gates.

### Decision packet for design review

The table records the accepted G1/G2 baseline: dedicated domain/personal
knowledge bases, a host-coordinated separate skill module, and hard migration
to Excerpt. The user's acceptance authorizes implementation of this direction;
it does not assert that every operational parameter or runtime guarantee has
already been implemented or tested. Details below remain implementation
requirements. Roles are proposed, not named or appointed approvers.

| Decision / review owners | Proposed first-slice choice | Alternatives and decision evidence |
|---|---|---|
| D1: identity and cardinality — product, entity and storage owners | One tenant and one explicitly associated workspace per entity; one matching profile; multiple entities per workspace/owner/domain. Host assigns responsible owner and personal subject independently. | Decide ID encoding/uniqueness, transfer and sphere relationship. Review creation, wrong-kind, owner departure and cross-workspace migration examples; no ID is an authorization token. |
| D2: sharing and review — product, security and privacy owners | Personal-private and domain-deny by default; source use, draft, review, publication and cross-entity transfer each require their own decisions. | Approve reviewer eligibility, human-review requirements, allowed exports and retention/deletion rules. Demonstrate denial for shared source/skill, private annotation exclusion and legal-retention conflicts; do not assume owner equals subject. |
| D3: publication and revocation — storage, policy and security owners | Publish only an exact reviewed revision fenced against all contributing entity, source, policy and skill state. Define a disclosure boundary for cached and streaming reads. | Choose one transaction covering the full dependency set, or a separately proven equivalent fencing protocol; independent prechecks are insufficient. Document policy-store consistency, revocation bound and unavailable-policy behavior; race and crash tests must validate the chosen mechanism. |
| D4: retries and recovery — storage and operations owners | Tenant/operation/resource-scoped retry identity tied to a request digest and durable outcome; ambiguous commits are resolved before replay. | Approve retention window, behavior after expiry, transaction/recovery boundary and reconciliation for post-cutover writes. Provide lost-ack, changed-payload, interruption and restore scenarios; no unsupported exactly-once claim. |
| D5: skill revision and delegated execution — skill, host and security owners | Host resolves an admitted binding and verifies the actual instruction/resource snapshot; Excerpt stores only the reference. Exact grants and finite budgets are attenuated per operation. | Approve canonical manifest/digest coverage, snapshot and concurrent-change handling, resource identity and admission. Define budget scope for retries, workers and restarts; current registry and in-process delegation do not supply these guarantees. |
| D6: SDK, provider and data cutover — SDK, build, operations and consumer owners | Hard, coordinated breaking cutover to `excerpt`; no compatibility alias, dual-write or legacy fallback. The user confirmed this destination and direction on 2026-12-02. Developer Wiki model migration is separate. | Map every existing operation to an Excerpt/host contract or explicitly retire it; inventory real consumers and deployed formats; choose exact names/version pairs and supported source adapters; and resolve private plugin ownership, placement and edition packaging. The direction does not close these gates. A temporary compatibility path needs separate human approval, owner and removal target. |
| D7: source rights and evidence — product, domain and security owners | Use the accepted versioned `SourceRevision` / `EntitySourceBinding` baseline: immutable source revisions with a SHA-256 content digest and opaque origin reference; immutable per-entity binding revisions; current rights resolved by a trusted provider; exact source locators; quotation, paraphrase and annotation kept distinct; generated output remains draft-only. See the [data-contract SOT](EXCERPT_DATA_CONTRACTS.md#accepted-source-revision-and-entity-binding-baseline). | Identify and verify each concrete source-specific provider; prove its rights/currentness resolution, locator support and revocation behavior. Exercise changed/revoked sources, unsupported formats, contradictory evidence and attribution after restart. |
| D8: limits, disclosure and evaluation — host, security, operations and test owners | No implicit external model transfer; require separate provider/destination authorization and bounded work. Keep quality, security and latency evidence distinct. | Select actual finite limits, timeouts, supported hardware/corpus and telemetry retention. Record whether limits are per request or shared across jobs; measure the existing root thresholds without treating estimates or fixtures as passing evidence. |

### Working implementation topology (2026-12-11)

At the user's request to choose pragmatic defaults when unavailable, the
implementation direction is:

- Source-specific providers own immutable source/revision identity, digest,
  origin/locator resolution and current-rights record lookup. The trusted host
  separately owns source admission and per-operation principal/entity
  authorization.
- Persistence uses a backend-neutral Excerpt repository contract. Concrete
  adapters must prove atomic base/profile creation, expected-revision writes,
  idempotent retry, explicit conflict/failure outcomes and ambiguous-commit
  recovery before being supported.

These choices define responsibility boundaries only. They do not identify
deployed source providers, establish legal rights semantics, select a host
policy implementation or prove any storage adapter. The source/data inventory
and adapter tests remain required before production use.

The user's G1/G2 acceptance applies to the documented first-slice direction;
it does not appoint the proposed D1-D8 owner roles or approve every remaining
operational parameter. For each additional decision, record the selected
option and scope, responsible human approver(s), date/reference, contract
version, affected consumers/editions, security and operational consequences,
rejected alternatives, concrete tests and evidence links, and rollback or
change procedure. Record unresolved dependencies and exceptions explicitly.

Review order: G1/G2 were accepted by the user on 2026-12-11; proceed with the
accepted baseline while implementing and testing the remaining D1–D8 contract
details. The hard cutover direction still does not authorize compatibility
aliases, dual-write or fallback paths. The standalone version-1 codec
described below remains the only implemented Excerpt contract slice.
G3–G6 separately require coordinated cutover, migration
rehearsal, runtime integration and release evidence. G2 approval does not
itself authorize migration, deployment or release. If a necessary owner or
consistency guarantee is unavailable, the affected gate remains open.

### Proceeding authorization and baseline

The user authorized continuation on 2026-11-30 and explicitly accepted G1/G2
on 2026-12-11. The standalone EXC-E01 version-1 base/profile codec was started
under the earlier authorization, with bounded local contract choices
documented in the [data contract](EXCERPT_DATA_CONTRACTS.md#implemented-version-1-shape).
The later acceptance authorizes implementation against the documented
first-slice baseline; it does not establish legal ownership, external
deployment contents, production wiring, compatibility permission, or G3-G6
cutover/release evidence.

An inspection on 2026-11-30 of the existing
`build-msvc-windows-bench` cache found Ninja, Release, COMMUNITY,
`THEMIS_BUILD_MODULAR=ON`, `THEMIS_BUILD_TESTS=ON` and
`THEMIS_ENABLE_LLM=ON`. The command below discovered four CTest registrations;
discovery does not verify their binaries:

```powershell
ctest --test-dir build-msvc-windows-bench -N -R 'test_llm_wiki_(core|edge_cases|llm_integration)_focused_LlmWikiFocusedTests|test_skill_registry_LlmFocusedTests'
```

The existing binaries were then run directly without rebuilding or invoking
the CTest auto-build wrapper. The core, edge-case and edition/LLM-integration
Wiki executables each exited zero but reported **zero tests from zero suites**;
their sources contain tests, so these results are not passes for those suites.
The existing skill-registry executable ran
`SkillRegistryTest.DiscoversAndLoadsShippedSkillsAndReference`: **1 passed**,
including explicit loading of the Excerpt guidance and reference. This is not
evidence of entity runtime or authorization. The Wiki executables were dated
2026-11-27 and the skill executable 2026-11-30; binary provenance and freshness
relative to all linked inputs were not established.

Reproduce the direct binary observations from the repository root, using the
installed runtime DLL paths appropriate for the build:

```powershell
$base = (Resolve-Path 'build-msvc-windows-bench').Path
$env:PATH = "$base\bin;$base\bin\Release;$base\lib;$base\lib\Release;$PWD\vcpkg_installed\x64-windows\bin;$env:PATH"
& "$base\bin\tests_by_module\llm_wiki\Release\module_llm_wiki_test_llm_wiki_core_focused_focused.exe" --gtest_brief=1
& "$base\bin\tests_by_module\llm_wiki\Release\module_llm_wiki_test_llm_wiki_edge_cases_focused_focused.exe" --gtest_brief=1
& "$base\bin\tests_by_module\llm_wiki\Release\module_llm_wiki_test_llm_wiki_llm_integration_focused_focused.exe" --gtest_brief=1
& "$base\bin\tests_by_module\llm\Release\module_llm_test_skill_registry_focused.exe" --gtest_filter=SkillRegistryTest.DiscoversAndLoadsShippedSkillsAndReference --gtest_brief=1
```

As an independent source check, a fresh **ad-hoc**, not CMake/CTest, MSVC
14.44.35207 x64 Release-style build used `/std:c++20 /utf-8 /MD /O2`,
the installed vcpkg Google Test, spdlog and fmt libraries, and an isolated
test main calling `InitGoogleTest` and `RUN_ALL_TESTS`. Its source pairings
were the corresponding test file plus `workspace_state_manager.cpp` for
core and edge cases, and the integration test plus `edition_gate.cpp` for
the default Community path. Results: core **7/7**, edge cases **7/7** and
edition-gate tests **8/8** passed. These tests exercise workspace and edition
helpers, not the plugin ingest/query path, Excerpt or a private edition. They
do not establish why the existing executables contain zero tests, nor do they
validate the repository's configured target/link graph.

G2 baseline evidence requires a fresh, isolated configured build, inspection
of its selected translation units and link inputs, and execution confirming a
nonzero expected test count. The current zero-test observations do not prove
the cause or imply a failure in a fresh build. Private-enabled and additional
edition configurations, deployed consumers and data remain unverified. C++
semantic reference discovery remains partial and inconsistent: the earlier
`ILLMWikiPlugin` pass returned 12 references, the latest returned zero;
`WikiIngestOptions` returned 32 and `WikiQueryOptions` returned 30.
Repository-wide, external and deployed consumer completeness is unverified.

## Acceptance scenarios and rollout gates

All implementation/runtime gates are open. Documentation is not pass evidence.

| Scenario | Required outcome |
|---|---|
| Two Personal Entities share a workspace | Unprivileged access reveals no excerpts, annotations, counts, cache entries or export data from the other entity. |
| Domain and Personal Entities share an allowed source | Independent excerpts retain their own question, annotation and review context; neither inherits access to the other's derivations. |
| Publish selected personal material to a domain | Explicit permission and a new auditable destination association; private notes and prohibited source content excluded; no automatic audience expansion on linked records. |
| Missing entity, wrong tenant or stale policy | No mutation/disclosure; distinguishable failure, not success-shaped empty data. |
| Source revision/revocation during publication or retrieval | Stale publication is fenced; derived/cached unauthorized output cannot bypass the current decision. |
| Repeat ingest, restart and partial failure | Documented idempotency and durable outcomes; no fixed success counts or placeholder content accepted. |
| Provider timeout/cancellation or shutdown | Bounded documented outcome, no hidden fallback, no access after borrowed dependencies are destroyed. |
| Same skill used in two entities | Separate evidence, bindings and context/cache scope; no access union or cross-entity leakage through results or telemetry. |
| Nested skill exceeds grant, changes entity or resets budget | Denied before the protected action; descendants retain fixed identity and shared ceilings. |
| Skill/resource changes after selection or policy is revoked | Revision mismatch or current-policy failure prevents stale execution/publication; no context-free handler fallback. |
| Skill output proposes a source write or new skill | A separately authorized draft only; no automatic knowledge publication, package installation or tool activation. |
| Migration rehearsal | Dry-run does not mutate, IDs and locators reconcile, unmapped data remains unpublished, backup restore succeeds. |

Citation resolution is required for 100% of accepted excerpts. Assess synthesis
faithfulness separately from retrieval; preserve the existing Recall@k >= 0.80
acceptance target on a versioned human-labeled corpus. Phase-B throughput and
p95 targets remain separate retrieval objectives, not LLM compilation SLAs.
Record exact builds, tests, corpus, hardware and measured resource/latency
budgets before claiming readiness.

## Alternatives, open decisions and documentation sync

- Keeping both systems called LLM Wiki leaves the observed collision unresolved.
- Calling every chunk an excerpt loses the question/evidence/interpretation
  distinction and is rejected as the target model.
- Reusing account, workspace or record identity as knowledge identity creates
  implicit ownership and migration ambiguities; use explicit mappings.
- A dedicated knowledge base entity is required; a generic superclass across
  unrelated ThemisDB entities, new vector database or microservice split is not.
  Keep the base, profiles, evidence, skill bindings and execution context in
  separate typed contracts and prefer composition with existing storage.

Open approvals: product and ABI names, precise ownership/sharing policy,
entity/workspace cardinality, identifier/schema mapping, publication fencing,
skill binding/revision/resource mapping, revocation consistency, private plugin placement, actual installed data/consumer
inventory, review ownership and resource budgets. No release date is promised.

Synchronize accepted contracts upstream-first: source/API and module docs,
module/root roadmap references as applicable, Developer Wiki, then publication.
Preserve AI provenance, links and historical evidence. This draft adds context
and open tasks only; it does not regenerate the wiki inventory or resolve its
historical snapshot/release-status discrepancies.
