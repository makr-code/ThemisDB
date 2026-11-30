---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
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

**PROPOSED: design and migration approval pending.** The domain/personal
interpretation is the requested direction. The names, fields, cardinalities,
operation contracts and rollout below are proposals, not implemented APIs or
authorization guarantees. This ADR does not authorize an ABI break, a data
conversion, private repository changes or a production rollout.

**Module-boundary decision for planning:** Agent Skills and Excerpt are
separate modules. This boundary is accepted for planning; public contracts,
data migration, implementation and release gates remain subject to the
approvals below.

The proposed product name is **Themis Excerpt**, with technical module name
`excerpt`. A persistent **knowledge entity**, either **Domain Entity** or
**Personal Entity**, is the functional center. Excerpting, synthesis, retrieval
and review are its capabilities; an LLM is an optional implementation dependency,
not the entity's identity.

The [root roadmap](../../ROADMAP.md) remains authoritative for release status.
The [module roadmap](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
owns delivery tasks. The existing module and SDK keep their current names until
the coordinated cutover is approved.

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
| [Skill registry](../../include/llm/skill_registry.h) and [delegation context](../../include/llm/skill_delegation_context.h) | Explicit package loading and attenuating host-issued grants exist. Neither establishes entity bindings, immutable skill revisions or automatic enforcement by all RAG handlers. |
| [Module gaps](../../src/llm_wiki/MODULE_GAPS.md) and [test registration](../../tests/llm/CMakeLists.txt) | Existing gaps and core/private test ownership must remain visible during migration. |

Karpathy's [LLM Wiki pattern](https://gist.github.com/karpathy/442a6bf555914893e9891c11519de94f)
provides the persistent source/synthesis/rules and ingest/query/lint inspiration.
The scientific excerpt method adds an explicit question, precise source
location, and separation of quotation, paraphrase and interpretation. This is a
methodological choice, not a claim of compliance with a single German standard.

## Planned module boundaries

The target is two independently buildable C++ modules with a host-owned
integration seam. Current implementation placement is transitional: the skill
registry and its ToolRegistry adapter are both compiled from `src/llm/`, while
the current `llm_wiki` module is not the proposed Excerpt module.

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
documentation. The skill registry core moves out of `llm`; the
`ToolRegistry` adapter remains in `llm`. `SkillDelegationContext` remains with
the current host/orchestrator boundary unless independent non-LLM consumers
justify a separately reviewed shared execution-context module. The exact
public namespace, versioning and source/data cutover are design-gate items;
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
| LLM/embedding capability | Excerpt compiler/indexer | Explicit model selection, budget, cancellation and timeout; no unsolicited external transmission. Pattern screening is not prompt-injection isolation; hash features are not semantic-model evidence. |
| Storage/index modules | Excerpt core/retrieval | Documented lifetime, commit and recovery boundaries; scope-aware keys and projections, idempotency and rebuild. Optional RocksDB linkage alone proves no integration. |
| Excerpt core/plugin | CLI, integrating applications | Entity lifecycle, source binding, excerpt drafts, review, publication, invalidation and retrieval. These are proposed capabilities, not additions to the current SDK. |
| Excerpt reader | RAG adapter | Authorized candidates with source revision, locator, freshness and publication status; empty results distinguishable from denied/failed retrieval. |
| RAG adapter | Existing modular RAG pipeline | Direct `retrieve_fn` injection; borrowed reader outlives calls, in-flight work finishes/cancels before teardown. Production host wiring remains to be demonstrated. |
| `agent_skills` module and admitted packages | Trusted host / LLM orchestration | Explicitly selected procedural guidance; package identity/revision validation is proposed. Registry loading neither invokes tools nor grants entity access. |
| `excerpt` module | Trusted host / authorized RAG adapter | Entity-scoped evidence and citations; handlers enforce resource rights and current policy. Existing RAG does not inherit this enforcement automatically. |
| Host workflow adapter | Both modules | Resolves an entity's skill reference, checks current grants and shared budgets, and coordinates calls without creating a direct module dependency. |
| Developer Wiki generator | Coding agents and architecture tooling | Repository-derived operational context, independent of the runtime plugin and runtime user data. |

Request contracts should distinguish invalid context, denied access, conflict,
unavailable dependency, cancellation, timeout, invalid/stale source, and partial
ingest from successful empty retrieval. Use existing repository error conventions
per boundary, not a universal result wrapper. Document concurrency, ownership,
shutdown and Doxygen requirements before implementing public C++ changes.

Edition/license checks, plugin artifact admission, execution isolation and
operation authorization are separate gates. HTTP/MCP/RPC consumers are planned,
not established by this ADR; each requires registration, a canonical operation
entry point, trusted identity propagation and real ingress evidence.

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
[Excerpt roadmap](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
tracks entity-bound integration as EXC-S01 through EXC-S04: contract and
resource mapping; revision-bound loading; delegated operation enforcement; and
end-to-end isolation/provenance/revocation evidence. These are coordinated
host-integration gates, not a shared module or a claim that the current registry
already enforces Excerpt operations.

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

Rename architecture-model metadata `llm_wiki` to `developer_wiki` through an
explicit model-schema/consumer migration. Keep the physical Developer Wiki
directory, generator and GitHub publishing paths unchanged in the first product
cutover; independent cleanup can follow. This avoids conflating Wikipedia
import, repository wiki publication and the excerpt product.

## Naming and migration packages

### Initial classified cutover inventory

This is a source-backed starting inventory, not proof that all in-tree,
external, deployed or private consumers have been found. The C++ semantic
reference service was still parsing during this pass; symbol-level completeness
must be established before EXC-01 closes. Names in the target column remain
subject to the contract/ABI decisions.

| Existing surface and evidence | Classification / intended treatment | Outstanding evidence |
|---|---|---|
| [`ILLMWikiPlugin`, request/result types, IDs and factory constants](../../include/llm_wiki/llm_wiki_plugin_interface.h) and [factory definition](../../src/llm_wiki/wikipedia/llm_wiki_plugin_factory.cpp) | Public SDK/ABI and plugin identity; coordinate client recompilation and factory/plugin ID cutover, not a filename-only change. | Actual external consumers, binary exports, supported version pairs and private implementation ownership. Header examples and declared guarantees are not proof of deployed wiring. |
| [`themis_llm_wiki`](../../src/llm_wiki/CMakeLists.txt), [focused test links](../../tests/llm/CMakeLists.txt) and [top-level target check](../../cmake/CMakeLists.txt) | Build and test ownership; establish independent `themis_excerpt` and migrate only classified consumers. Current target is static. | Core/private test source separation, edition matrix and exact installed targets. |
| [Edition gate](../../src/llm_wiki/edition_gate.cpp), [`WITH_PRIVATE_LLM_WIKI` registration](../../cmake/PrivatePlugins.cmake) and [option](../../cmake/features/PrivatePluginFeatures.cmake) | Compile-time feature and private plugin build boundaries; no automatic change to entitlements. | Runtime license behavior, actual submodule/gitlink and provisioned private destination. No private implementation is moved into Community/Minimal. |
| [Skill registry and optional adapter](../../src/llm/skill_registry.cpp) and [focused target source list](../../tests/llm/CMakeLists.txt) | Current `llm`-owned source mixes registry core with tool registration; target extracts core to independent `agent_skills`, with adapter in `llm`. | Enumerate current call sites, public namespace/ABI and standalone dependency/test matrix before extraction. No existing independent target is implied. |
| [Wiki record schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json), [workspace code](../../src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp) and [data contracts](EXCERPT_DATA_CONTRACTS.md) | Persisted record identity, files and proposed entity contracts are different migration surfaces. Preserve IDs or explicit mappings; quarantine unknown ownership/locators. | Inventory real deployments, formats, readers, backups and restoration; do not infer owner/kind from filenames. |
| [Generator](../../tools/architecture-generator/generate_architecture.py) and [validator](../../tools/architecture-generator/validate_architecture.py) | Model schema `1.0.0` uses `llm_wiki` for Developer Wiki metadata and validator requires it; separately classify module graph relationships and wiki links. | Find all generated-model consumers and schema-version policy; no blanket replacement of runtime module or Wikipedia terms. |

This inventory contributes to G1 but does not approve names, complete
consumer discovery, change the public API or satisfy a build/test gate.

### Build, plugin and test ownership: observed snapshot

The following observations were made from this worktree on 2026-11-30.
They classify source/build declarations, not the contents of deployed
artifacts or the legal ownership of any repository. No build was run as part
of this inventory.

| Surface | Observed boundary and migration decision needed |
|---|---|
| Core library | [Core CMake](../../src/llm_wiki/CMakeLists.txt) puts the core factory, implementation and workspace code in static `themis_llm_wiki`; [root CMake](../../cmake/CMakeLists.txt) adds it when present. Its build alone is not evidence that a shared plugin is published. |
| Plugin build | [Plugin CMake](../../plugins/themisdb_llm_wiki/CMakeLists.txt) defines a separate static implementation target and a shared plugin target with its own factory and install rules. It is not the core target. Decide source and artifact ownership, edition admission and ABI migration independently; do not treat one target's test result as evidence for the other. |
| Git boundary | [Private-plugin registration](../../cmake/PrivatePlugins.cmake) describes `plugins/themisdb_llm_wiki` as an optional private submodule, but [`.gitmodules`](../../.gitmodules) declares no such entry and `git ls-files --stage` lists files in that path with mode `100644`, not a `160000` gitlink. This observation does not establish provenance or authorization to relocate code. A maintainer must determine ownership, approved private destination and Community/Minimal packaging boundaries before cutover. |
| Plugin location probe | At the current `plugins/themisdb_llm_wiki` location, the plugin's `../../../include/llm/wiki_chunk_splitter.h` probe resolves outside this repository's root and was absent; the root header exists. Its optional test switch also points to a `tests` subdirectory without a `CMakeLists.txt` in the current worktree. These are configuration observations, not proof of a configured-build failure or behavior in a provisioned private checkout. Verify supported placement and build modes separately. |
| Wiki focused tests | [LLM test registration](../../tests/llm/CMakeLists.txt) can link the core target or compile fallback core sources and, in selected cases, link the plugin target or add the plugin workspace source. Record the exact source list per test/configuration and resolve overlapping definitions before comparing outcomes; presence of a target is not a pass. |
| Skill focused tests | [Modular LLM test registration](../../tests/llm/CMakeLists.txt) compiles the skill registry with the orchestrator; the [root test registration](../../tests/CMakeLists.txt) also has a conditional direct-source path and may alias a canonical target. [Root build sources](../../cmake/CMakeLists.txt) include the registry in the LLM build. Inventory each selected configuration before moving registry tests to `agent_skills` and retaining separate LLM adapter tests. |

Before G1/G2 approval, retain an evidence matrix with configuration, selected
target, actual translation units, linked libraries, package/edition and test
result; test independently built core, plugin and skill-module paths. This
does not authorize a compatibility fallback, an ownership move or a source
change. External SDK consumers and deployed plugin installations remain
unverified; semantic C++ reference discovery is still blocked by parsing.

| Package | Proposed action and acceptance |
|---|---|
| EXC-01: design inventory | Approve names, entity/workspace cardinality, ownership and API/data boundaries; classify active SDK, CLI, build, schema, package and external consumers. |
| EXC-02: contract/baseline | Reconcile supported operations and errors; isolate core/private test wiring; record real behavior and existing failures without promoting fixtures to product evidence. |
| EXC-03: coordinated rename | `src/include/tests/benchmarks` module scope -> `excerpt`, core target -> `themis_excerpt`, plugin namespace -> `themis::plugins::excerpt`, SDK -> `IExcerptPlugin`; migrate all proven consumers together. Do not blanket-rename unrelated RAG classes, Wikipedia or Developer Wiki. |
| EXC-04: offline conversion | Inspect actual formats, back up/restore, map records and knowledge entities explicitly, convert separately, validate and rebuild derived indexes before switching. |
| EXC-05: functional slice | Real source -> entity-bound excerpt draft -> review/publication -> authorized retrieval -> RAG, including restart, invalidation and failure handling. |
| EXC-06: release evidence | Actual configured test results, representative benchmarks, recovery/rights matrix, operator instructions and maintainer sign-off. |

EXC-02 depends on EXC-01 and EXC-E01; EXC-03 on EXC-02;
EXC-04 on EXC-02/03 and EXC-E04;
the skill-enabled EXC-05 on EXC-04, EXC-S02 and EXC-S03; EXC-06 on EXC-05
and EXC-S04. EXC-S04 validates the registered paths delivered by EXC-05;
it is a prerequisite for acceptance, not for starting EXC-05. These packages do not declare existing
`LW-GAP-*` or `LWP-*` requirements closed. Keep an explicit traceability map.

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

Roles below are proposed accountabilities, not named approvals. A gate closes
only when its owner records an actual decision and links reproducible evidence;
documentation and an empty checklist alone are not runtime evidence.

| Gate | Decision owner roles | Required input / exit evidence |
|---|---|---|
| G1 / EXC-01 | Product, module and security maintainers | Approved glossary, names, edition boundary, entity cardinality and classified consumer/data inventory; unresolved external/private consumers tracked. |
| G2 / EXC-02 and EXC-E01 | Entity, LLM, security and storage owners | Versioned operation and base/profile contracts, proposed boundaries for evidence and host context, access/review policy, source and skill revision rules, consistency/fencing choice, baseline failures and focused acceptance cases. Implementation of E02/E03 remains separately tracked. |
| G3 / EXC-03 | SDK/build, deployment and affected consumer owners | Approved breaking-change and packaging plan, coordinated consumer/ABI evidence, Developer Wiki metadata schema/version and independently verified consumer migration. |
| G4 / EXC-04 and E04 | Data migration and operations owners | Isolated dry-run, mapping/quarantine reconciliation, validated destination, tested backup/restore and a signed cutover/rollback procedure. |
| G5 / EXC-05, S02 and S03 | Entity, LLM/RAG, security and test owners | Real entity-scoped source-to-evidence-to-RAG path, admitted revision-bound skill loading and enforced execution, plus restart, denial, revocation and failure results. |
| G6 / EXC-06 and S04 | Release, operations and human acceptance owners | Configured end-to-end isolation/provenance/budget tests, measured corpus/performance evidence, runbook, known risks and explicit sign-off. |

Gates may require different artifacts at design review and actual release:
G2 specifies the guarantees and test cases; runtime gates later prove them.
No date or named approver is assumed. The maintainer must resolve the open
decisions below before the affected contract is implemented or cut over.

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
