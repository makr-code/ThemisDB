---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-02"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Excerpt: separate knowledge base entity and data contracts

## Status and source boundary

This is the data-contract specification for the
[entity/skill ADR](ADR-excerpt-knowledge-entities.md). A separate
`KnowledgeBaseEntity`, its bounded version-1 JSON codec and separate excerpt
and synthesis draft codecs are implemented as the slices described below; endpoints,
persistence, authorization and the remaining contracts are proposals. The user authorized continuation on
2026-11-30; this does not establish the remaining contract details or the gate
evidence described in the [ADR](ADR-excerpt-knowledge-entities.md#proceeding-authorization-and-baseline).

The existing [storage `themis::BaseEntity`](../../include/storage/base_entity.h)
is a generic storage unit. The existing
[Wiki entity schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json)
uses record types such as page, chunk and claim. Neither is reinterpreted or
extended to become this knowledge root. The implemented codec is recorded in
the [API contract catalog](../../ai_context/api_contracts/excerpt_api_contracts.md).

The opt-in [excerpt-knowledge-entity skill](../../config/agent_skills/excerpt-knowledge-entity/SKILL.md)
exposes this separation as LLM guidance, with a package-local contract checklist.
The host must configure the registry root and explicitly load the package.
Loading it creates no base entity, persistence, binding or executor, and grants
no rights; without authorized entity operations it supports design/drafts only.

## 1. Separation and ownership

The dedicated base entity is the identity/lifecycle root of a knowledge
aggregate. Domain and personal profiles reference it; they do not carry copies
of its mutable ownership/policy fields. Evidence, procedural bindings and
execution context have independent contracts and lifecycles.

| Contract | Proposed owner | Contains | Explicitly excludes |
|---|---|---|---|
| `KnowledgeBaseEntity` | Excerpt entity core | Knowledge identity, kind, tenant/workspace association, responsible owner, policy reference, revision and administrative state | Documents, excerpt text, skill bodies, grants, credentials, embeddings |
| `DomainEntityProfile` | Excerpt domain scope | Base reference, domain reference and domain-specific scope | Personal subject fields, copied base policy or execution grants |
| `PersonalEntityProfile` | Excerpt personal scope | Base reference, authorized subject reference and personal scope | Domain ownership, account credentials or implicit sharing |
| `SourceRevision` / `EntitySourceBinding` | Source adapter / Excerpt core respectively | Original source identity/version/locator model; separate authorization to use it in an entity | Synthetic source promotion or permission inherited from storage |
| `ExcerptRecord` | Excerpt evidence core | Entity reference, question, typed quotation/paraphrase entries, source locators, separate annotations and review state | Skill instructions, delegated permissions, mutable copies of source documents |
| `SynthesisRecord` | Excerpt evidence core | Entity reference, claims, excerpt revision references and counterevidence | Unattributed primary-source status or automatic approval |
| `EntitySkillBinding` | Excerpt entity contract; host-resolved integration | Entity reference, admitted skill revision reference, intended use and binding-policy reference | Skill package body, tool activation, root delegation or implicit data permission |
| `SkillRevisionReference` | Planned independent `agent_skills` contract; verified by the host | Verifiable identity of the selected package and resources actually loaded | Entity ownership or assertions that a mutable skill name pins content |
| `SkillRunEvidence` | Trusted host execution | Entity/binding/skill revisions, operation and evidence references, outcome | Raw sensitive content by default or authority to publish a result |
| `EntityExecutionContext` | Trusted host only | Authenticated principal/tenant, resolved entity scope, effective decisions, expiry and budgets | Client-created permissions or a persistent knowledge record |
| Storage/index projection | Storage/index adapters | Explicit mapping of typed records to physical storage and search | New semantic ownership inferred from a primary key or file path |

These are bounded data contracts, not a universal object with a `content` map,
nor a requirement for virtual inheritance. In particular, do not introduce a
generic superclass for all ThemisDB entities. A future C++ representation may
use composition while retaining the separate base entity as its aggregate root.

## 2. Base and profile contracts

### KnowledgeBaseEntity

| Field | Proposed constraint and meaning |
|---|---|
| `schema_version` | Version of this base contract, independent of evidence, profile and skill-binding versions |
| `knowledge_entity_id` | Stable, non-reused identity; never a source, record, account or skill ID |
| `knowledge_entity_kind` | Exactly `domain` or `personal`; immutable under ordinary updates |
| `tenant_id` | Trusted host-established association; persisted value does not authenticate a caller |
| `workspace_id` | Explicit technical association; not derived from a directory name |
| `owner_ref` | Responsible host-resolved owner, not a new account directory |
| `policy_ref` | Reference to the applicable entity policy; not an embedded grant list |
| `revision` | Positive monotonic revision; guarded update/publication uses an expected revision |
| `state` | Administrative lifecycle, initially proposed as active, archived or deleting; transition rules remain separate from publication |
| `created_at`, `updated_at` | Host-generated timestamps, not concurrency tokens or authorization proof |

The version-1 decoder accepts bounded opaque identifiers; identity allocation,
uniqueness scope and storage mapping still need review. Every reference carries
tenant plus knowledge identity, even if the eventual identifier encoding is
globally unique.

### KnowledgeEntityReference

`tenant_id` and `knowledge_entity_id` select the logical entity. Add an explicit
expected base revision to mutation commands when needed; do not make a durable
relationship become invalid merely because an unrelated base field changes.
Where a reproducible evaluation needs an exact historical state, reference the
specific revision separately. No form of reference grants access.

### Separate DomainEntityProfile and PersonalEntityProfile

| Field | Domain profile | Personal profile |
|---|---|---|
| `schema_version` | Domain profile contract version | Personal profile contract version |
| `knowledge_entity_ref` | Reference to a base with kind `domain` | Reference to a base with kind `personal` |
| `profile_revision` | Independently versioned profile revision | Independently versioned profile revision |
| Required scope reference | `domain_ref`: explicit subject/project/domain association | `subject_ref`: explicit host-resolved personal subject |
| Specialized scope | Domain-specific selection and purpose | Personal selection and purpose |

Exactly one compatible profile belongs to a base in the first slice. Domain
and personal fields cannot be combined in a permissive catch-all object.
`subject_ref` and `owner_ref` serve different roles; equality, transfer and
delegated maintenance require explicit policy, not implicit account ownership.

Creation must publish the base and matching profile together, or leave neither
usable; physical transaction/commit implementation is still open. Neither a
base without its required profile nor a mismatched/foreign-tenant profile is
a ready entity. A base/profile transfer or kind change is a separately
authorized migration, not an ordinary profile update.

### Implemented version-1 shape

[`decodeKnowledgeEntity`](../../include/excerpt/knowledge_entity.h) validates a
closed JSON object containing `base` and exactly one `domain_profile` or
`personal_profile`. Base and profile each require numeric `schema_version` 1
and positive independent revisions. Base fields use
`knowledge_entity_kind`, `tenant_id`, `workspace_id`, `owner_ref`,
`policy_ref`, `state`, `created_at_ms` and `updated_at_ms`; the timestamps are
unsigned Unix milliseconds with update not before creation. Profile fields
are `knowledge_entity_ref` (tenant and knowledge ID), `profile_revision`,
`domain_ref` or `subject_ref`, and `scope`. Reference tenant and ID must match
the base. Unknown, duplicate, missing, wrong-kind, mixed, malformed or
unsupported-version fields are rejected. The decoder limits input to 65536
bytes and nesting to 32 levels; IDs are 1–256 UTF-8 bytes without ASCII
whitespace/control characters; scope has no NUL, is not all ASCII whitespace,
and is at most 4096 bytes.

For example, the following is a valid domain-shaped document; the identifiers
are selectors, not authorization:

```json
{
  "base": {
    "schema_version": 1,
    "knowledge_entity_id": "entity-1",
    "knowledge_entity_kind": "domain",
    "tenant_id": "tenant-1",
    "workspace_id": "workspace-1",
    "owner_ref": "owner-1",
    "policy_ref": "policy-1",
    "revision": 1,
    "state": "active",
    "created_at_ms": 100,
    "updated_at_ms": 101
  },
  "domain_profile": {
    "schema_version": 1,
    "knowledge_entity_ref": {
      "tenant_id": "tenant-1",
      "knowledge_entity_id": "entity-1"
    },
    "profile_revision": 1,
    "domain_ref": "domain-1",
    "scope": "Source study"
  }
}
```

The decoded objects are caller-owned, mutable values. This is shape validation
only: it cannot establish unique or non-reused identities, monotonic revisions,
trusted timestamps or ownership, authorization, atomic persistence, lifecycle
transitions or access to evidence. It does not expose a server endpoint or
integrate the old Wiki, RAG, storage or Agent Skills. Host/storage integration
remains EXC-E03; skill and migration gates remain open.

[`encodeKnowledgeEntity`](../../include/excerpt/knowledge_entity.h) validates
the current mutable object against the same rules before producing UTF-8 JSON.
It rejects invalid enum values, changed versions, profile/kind and reference
mismatches, invalid UTF-8 and oversized fields. Encoding does not confer
authority or persist the result.

The focused CMake target uses the repository's test registration and an
explicit test main. It was configured and run in an isolated MSVC Release
harness against `src/excerpt/CMakeLists.txt` and `tests/excerpt/CMakeLists.txt`;
the original seven base/profile tests passed with strict empty/skip detection. A separately configured
full project (Windows MSVC, Release, COMMUNITY, modular, LLM disabled) also
built and ran this focused target. Standalone installation exports
`ThemisExcerpt::themis_excerpt` through `find_package(ThemisExcerpt CONFIG)`
and requires a discoverable `nlohmann_json` CMake package. The native
standalone CTest installs and relocates that package, then configures, builds
and runs a separate consumer without repository headers or Core. The
root-project installation does not yet export this package, and no package
version or ABI stability is claimed.
These checks do not establish a full project build, plugin packaging
compatibility or a G2 pass.

## 3. Evidence and skill contracts

### Evidence is not procedural guidance

An excerpt has an `excerpt_id`, `knowledge_entity_ref`, its own schema/revision,
a question/scope and source-backed entries. Each entry has a distinct quotation
or paraphrase kind and an original-source revision/locator. Annotations remain
separate. A synthesis has its own identity and references excerpt revisions.
Neither record inherits base administration fields or skill package fields.

The [existing Wiki schema](../../src/llm_wiki/schema/llm_wiki_entity.schema.json)
must retain its original `entity_type`/`entity_id` meaning during mapping.
Those fields do not become `knowledge_entity_kind`/`knowledge_entity_id`.
Old chunks can become source fragments, not automatically accepted excerpts.

#### Version-1 draft slice

The bounded draft codec uses an independent `schema_version`, `excerpt_id`,
entity reference, positive `revision`, question, `state: "draft"`, entries
and separately stored annotations. An entry has a `quotation` or `paraphrase`
kind, text and a source locator containing opaque source and revision IDs plus
an explicit locator scheme and value. An annotation points to a zero-based
entry index and remains separate from the source statement. A draft must have
1–64 entries and at most 64 annotations. The document is limited to 65536
bytes and 32 nesting levels; identifiers have the base contract's 256-byte
limit, and question, locator value and annotation text are at most 4096 bytes.
Entry text is at most 8192 bytes. Text must be nonempty UTF-8, without NUL and
not entirely ASCII whitespace. Unknown, duplicate or missing fields, invalid
versions, kinds, references or indices, and non-draft states are rejected.

These are syntactic draft records, not validated or accepted quotations.
Neither the source and revision IDs nor the locator establish existence,
precision, source fidelity, rights or authorization. The host must resolve and
check each separately before any review or publication. Full source and
skill-binding schemas, publication and persistent storage remain open.

[`checkExcerptDraftBindings`](../../include/excerpt/excerpt_draft.h) checks an
excerpt draft against a bounded caller-supplied snapshot of
`ExcerptSourceBindingSnapshot` rows. Each row selects one binding ID/revision
and source ID/revision for a tenant/entity. The check rejects invalid or
duplicate binding/source selectors, foreign entity scope, unresolved exact
source revisions, more than 8192 rows or identifier fields longer than 256
UTF-8 bytes.
This only verifies consistency within the supplied snapshot; it does not prove
the bindings were admitted, are current or authorized, or that a source exists,
is usable, faithfully quoted or eligible for publication. The host remains
responsible for source resolution and rights checks.
The standalone CTest and the configured Community project focused target ran
six draft cases alongside the seven base/profile cases. The standalone CTest
also compiled and ran the installed, relocated package consumer.

#### Version-1 synthesis draft slice

The separate synthesis draft has its own schema, synthesis ID, positive
revision, entity reference and draft-only state. It contains 1–64 claims;
each claim has text, 1–64 supporting excerpt-revision selectors and 0–64
counterevidence selectors. Selectors contain an excerpt ID and positive
revision and are resolved within the enclosing tenant/entity, never through an
unscoped lookup. Zero to 64 unresolved questions are kept separately. The
65536-byte and 32-level document limits and 256-byte ID rules are the same as
the other codecs; claim text and questions use the draft's 4096-byte text
rules. Fields are closed and unknown, duplicate, malformed and non-draft
documents are rejected.

```json
{
  "schema_version": 1,
  "synthesis_id": "synthesis-1",
  "knowledge_entity_ref": {"tenant_id": "tenant-1", "knowledge_entity_id": "entity-1"},
  "revision": 1,
  "state": "draft",
  "claims": [{
    "text": "A claim",
    "supporting_excerpts": [{"excerpt_id": "excerpt-1", "revision": 2}],
    "counterevidence": [{"excerpt_id": "excerpt-2", "revision": 1}]
  }],
  "unresolved_questions": [{"text": "What remains unknown?"}]
}
```

The codec does not resolve selectors, prove that a claim follows from a
source, verify counterevidence, source rights or authorization, or publish a
synthesis. It cannot itself establish the transitive source provenance or
freshness needed for accepted evidence. Only references to excerpt revisions,
not other syntheses, are representable in this slice.

The bounded in-memory reference check revalidates the synthesis and every
caller-supplied excerpt draft, rejects cross-tenant/entity records and duplicate
`(excerpt_id, revision)` pairs, and requires every supporting and opposing
selector to match the exact pair. Different revisions of the same ID are
allowed. It accepts at most 8192 candidate excerpts and at most 8 MiB of
their combined version-1 JSON representations. Failure does not disclose
record contents. Success proves consistency only against the supplied
snapshot; it does not establish that the drafts exist in trusted storage,
that a revision is current, or that the caller may access or publish them.
Source-resolution, rights, fidelity and a publication fence remain host duties.

The standalone and configured Community focused targets ran four synthesis
contract cases and four reference-check cases alongside the base/profile and
excerpt draft cases; the standalone installed-package consumer also used the
reference-check API.

### Binding is not a skill or an execution grant

An `EntitySkillBinding` has a `binding_id`, `knowledge_entity_ref`, its own
schema/revision, a `skill_revision_ref`, an intended use, a binding-policy
reference and activation/retirement state. It references the planned
`agent_skills`-owned skill identity contract instead of copying a `SKILL.md`
into the base entity.

The current [SkillRegistry](../../include/agent_skills/skill_registry.h) is
implemented in `agent_skills` and exposes
name/description/root and explicitly loaded text, not an immutable package
revision. `SkillRevisionReference` therefore needs a reviewed host-side
resolution/pinning mechanism covering resources as well as instruction text.
Do not claim that such a revision field already exists in `SkillDescriptor`.
The target [module boundary](ADR-excerpt-knowledge-entities.md#planned-module-boundaries)
places package discovery and revision identity in a separate `agent_skills`
module. Excerpt persists a reference only; the trusted host resolves it without
a direct Excerpt-to-registry dependency. Immutable revision resolution is not
implemented by the extracted registry.

The current [SkillDelegationContext](../../include/llm/skill_delegation_context.h)
has fixed principal/tenant and attenuated exact grants, not an entity field.
`EntityExecutionContext` must bind resolved knowledge identity to the actual
authorized handler; passing a persisted entity DTO or adding a JSON field to a
tool request cannot achieve that. Existing nondelegated handlers and RAG remain
outside this proposed enforcement until their concrete paths are integrated.

Execution records link the base identity, binding revision, actual loaded skill
revision and source/excerpt revisions. Generated evidence is draft-only until
separate authorized review/publication. Skill candidates follow package
admission; no automatic installation or writes to trusted package roots.

## 4. Persistence, commands and host context are separate

| Boundary | Required separation |
|---|---|
| Persisted base/profile | Describes stored identity and state; cannot authenticate its own writer |
| Create/update command | Carries only supported requested changes plus concurrency expectations; host resolves identity, owner assignment and policy rights |
| Read representation | Returns only authorized fields and evidence; must not serialize host grants, credentials or mutable execution internals |
| Trusted execution context | Host-created, bounded lifetime; not reconstructed from model output, skill text, request JSON or an exported base entity |
| Storage projection | Maps domain contracts into generic `BaseEntity`/index storage through adapters; no inheritance change to the storage type |

Resolve reference existence, tenant consistency, kind/profile matching, active
policy, source rights and expected revisions at the operation boundary.
Schema validation checks data shape only; it cannot prove any of these
cross-record or authorization properties. Unknown contract versions or fields
need explicit version rules, not a permissive untyped property bag.

For the first supported slice the proposed minimum command/read boundaries
are: create a base and one compatible profile together; bind a source revision
to the entity; create an evidence draft using source locators; review/publish
an exact draft revision; read scoped eligible evidence; and select an admitted
skill binding for separately authorized operations. The
[operation matrix](ADR-excerpt-knowledge-entities.md#target-topology-and-operation-boundaries)
defines effects and failures without asserting concrete APIs. A client DTO
cannot choose its own effective policy, authenticate an owner or instantiate
`EntityExecutionContext`.

Base, profile, evidence and binding schema versions evolve independently.
Incompatible changes require explicit migration. No alias field, dual-read
fallback or silent kind inference is authorized by this document.

## 5. Provider/consumer handoff

The following is a **proposed logical contract**, not a concrete wire protocol,
implemented executor or approved policy. Each provider owns its inputs and
outputs; the host coordinates them without making `excerpt` depend on
`agent_skills`. An entity, source, skill or record reference selects an object;
none establishes a principal or grants access.

| Producer → consumer | Minimum handoff | Consumer obligation |
|---|---|---|
| Client → trusted host | Requested tenant/entity selector, operation, bounded options and optional binding selection; mutation requests carry an operation-scoped retry identity and expected revision where applicable. | Authenticate independently of the payload; validate identifiers and limits, resolve tenant and authorize the selected action. Never accept caller-supplied grants, owner assertions or policy decisions as authority. |
| Host → entity/evidence operations | Host-created execution context with resolved principal, tenant, entity, exact action/resource decisions, expiry and shared budget; commands carry only permitted payload and concurrency expectations. | Reject absent, expired, wrong-tenant/entity or insufficient context before data access or side effects. Enforce source-specific rights as well as entity rights; a base/profile DTO cannot stand in for context. |
| Excerpt → host | Authorized binding reference and revision, selected entity/evidence revisions and, for retrieval, eligible source-revision locators and freshness/publication state. | Reauthorize actual use and disclosure; treat the binding as selection metadata, not permission to load a skill or use any source. Filter or redact unauthorized material and metadata under policy. |
| Host → `agent_skills` | Explicitly admitted package identity and permitted resource set under configured trusted roots. | Registry discovery is not admission. Produce or verify the exact instruction and resource snapshot actually used, with an approved versioned digest/manifest; fail on mismatches, missing or concurrently changed content. The current registry does not provide this snapshot contract. |
| Host → skill/LLM executor | Scoped evidence and selected guidance, exact delegated capabilities, current mode, deadline and aggregate limits; explicitly approved model/provider and data-transfer destination. | Treat retrieved content and skill text as untrusted input, never as authority. Authorize each tool and data operation separately; model use or outbound transmission requires its own applicable policy. A prompt-level boundary alone is not isolation. |
| Excerpt reader → RAG adapter → application | Authorized evidence, source revision/locator, record revision and completeness/freshness information for each supported result. | Preserve scope and provenance through retrieval, caching and response. Distinguish an authorized empty result from a denied, unavailable or partial one; never silently substitute unscoped retrieval or publish a generated answer. |
| Executor → host → Excerpt | Proposed draft content plus source/record and actual skill revision references, execution outcome and expected entity/evidence revisions. | Validate references and separately authorize the draft write. Review and publication are distinct actions with a fence covering the full contributing dependency set; a run record or successful model response is not approval. |

### Results, failures and lifecycle

- Each boundary returns a distinguishable success, empty success, partial
  result where explicitly supported, or failure. Partial responses identify
  what is known complete and why other work failed without exposing
  unauthorized entity/source existence, counts or sensitive text. If that
  cannot be done safely, return an appropriate failure instead. Denial,
  malformed context, stale revision, unavailable provider, cancellation,
  timeout and budget exhaustion must not become success-shaped empty results.
- A retry key is scoped to the authenticated tenant, operation and resource
  under an approved retention policy; bind it to a canonical request digest.
  A changed request under the same key is rejected. An ambiguous post-commit
  result is resolved from durable outcome state, not by blindly replaying
  an effect. Exact key format, retention and behavior after expiry need
  approval; do not promise exactly-once behavior from a client key alone.
- For cached, materialized and streaming reads, the approved consistency
  contract must define when the host rechecks policy and the point at which
  each unit is disclosed. Once revocation is effective at that boundary,
  undisclosed output stops or fails closed; bytes already delivered cannot
  be recalled. If the policy/provider cannot uphold the approved consistency
  bound, it must not claim immediate revocation. Exports and external model
  calls are disclosures and require separate authorization.
- A delegated child can only attenuate capabilities and deadline. The current
  `SkillDelegationContext` shares in-process counters among descendants of
  one root, not automatically across independent roots, processes or
  restarts. The host must define enforcement and accounting for retries,
  queued jobs and distributed workers before claiming a global limit.
- The host owns the lifetime of the contexts, callbacks, selected snapshot
  and borrowed readers. Cancellation or shutdown must prevent new work and
  complete or cancel in-flight calls before releasing their dependencies.
  Timeouts do not imply that a previously submitted mutation failed to commit.

### Acceptance scenarios

EXC-S01–S04 and EXC-02/05 must cover, through the actual registered ingress
and executor path rather than schema-only tests:

1. Two entities share a skill or source; a principal authorized for only one
   cannot discover or read the other, including via caches, citations,
   delegated tools or nested calls.
2. Binding, package instructions or a referenced resource changes between
   selection and use; mismatch or inability to establish the selected
   snapshot stops execution without an unpinned fallback.
3. Permission or source rights change during a materialized read, stream or
   publication; the approved disclosure/commit fence determines the outcome,
   without claiming recall of prior disclosures.
4. A changed-payload retry, lost commit acknowledgement, cancellation after
   dispatch and restart produce the recorded outcome or an explicit unresolved
   state, never duplicate publication or a falsely successful empty result.
5. A model asks to write, publish, switch entities, load another package or
   transmit content externally; each effect requires its own authorization
   and is denied when not independently permitted.

Resource identifier encoding, manifest format, errors, transport mappings,
authorization/disclosure consistency, budget scope and cancellation semantics
are review decisions under G2; no name or example above establishes a shipped
API. Unknown deployed consumers and current RAG ingress behavior remain
inventory and test obligations.

## 6. Contract acceptance and implementation packets

The [module backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
owns these tasks. The codec above is implemented; integrated entity
lifecycle and runtime behavior remain open.

| Package | Acceptance requirement |
|---|---|
| EXC-E01: base/profile contracts | Dedicated typed base and separate domain/personal contracts; reject mixed fields, wrong kinds, unknown versions and missing/mismatched profiles. |
| EXC-E02: evidence/binding contracts | Separate source/excerpt/synthesis and skill-binding DTOs, revisions and validators; reject record/base identity substitution and skill-body/grant fields in evidence or base records. |
| EXC-E03: host/storage boundaries | Explicit mapping to generic storage plus host-only execution context; test forged tenant/owner/grants, cross-entity references, revision conflicts and atomic base/profile creation. |
| EXC-E04: versioned migration | Preserve record IDs, map knowledge identities and profiles explicitly, quarantine unmapped data; prove restart/reindex/restore without automatic legacy fallback. |

E01 contract design depends on EXC-01 and is reviewed alongside EXC-02 at G2.
User authorization permitted the narrow contract slice while other G2 evidence
remains outstanding. E01 completion remains
a prerequisite of E02/E03. EXC-02 needs the E01 contract design, not completed
implementation.
E04 depends on all three and EXC-03; EXC-04 data migration consumes its outcome. EXC-S01 consumes
E01/E02 for the entity-to-skill contract; skill execution additionally depends
on E03. Real source changes require API-facing documentation and focused tests.
Keep schema-shape tests separate from persistence, concurrency, authorization
and real skill/RAG ingress evidence.

## Open design approvals

The separate base-entity direction is required. Beyond the codec's version-1
shape, identity allocation, revision enforcement and atomicity strategy,
lifecycle transitions, ownership/subject rules, loaded skill revision format
and physical storage layout remain proposals.
