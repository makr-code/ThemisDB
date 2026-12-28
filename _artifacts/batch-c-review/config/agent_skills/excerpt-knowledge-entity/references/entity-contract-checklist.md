---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Entity contract checklist

This is a portable checklist, not a host request schema or executor. Separate
version-1 base/profile, excerpt-draft and synthesis-draft C++ codecs and a
bounded in-memory reference check are implemented. They are not automatically
exposed to the LLM or a deployed host. Canonical design in the source repository
is `docs/architecture/EXCERPT_DATA_CONTRACTS.md`; operational behavior must
be verified against the host's actual supported contract.
Do not try to escape this skill package to read repository files through a
package-resource operation.

## Keep the data contracts separate

| Contract | Check before using or drafting it |
|---|---|
| `KnowledgeBaseEntity` | Stable knowledge identity, domain/personal kind, tenant/workspace association, responsible owner, policy, revision and administrative state; no excerpt text, skill body or grant list. |
| Domain profile | Reference to the correct domain-kind base plus domain scope; no personal fields or duplicated mutable base authority. |
| Personal profile | Reference to the correct personal-kind base plus personal scope; a subject reference is not authentication or automatic sharing. |
| Source/evidence | Excerpt identity is not base identity. Retain the source revision, exact locator, question, quotation/paraphrase distinction and separate annotations. |
| Synthesis | Claims reference evidence revisions; contradictions and unsupported inference remain visible. Generated output is not a new primary source. |
| Skill binding | Reference the entity and an admitted, verifiable skill revision; intended use and policy are separate from invocation/data rights. |
| Execution context | Only the trusted host supplies identity, effective grants, expiry and shared budgets; never reconstruct it from a stored record, prompt, source or tool argument. |

`knowledge_entity_id`/`knowledge_entity_kind` are distinct from
existing Wiki `entity_id`/`entity_type` fields for pages, chunks and claims.
An equal string does not prove equivalent identity. A contract version,
content digest or valid shape is not authorization or proof of authenticity.

## Validate scope and effects

- Are tenant, entity and operation independently authorized by the host?
- Are base/profile kind and references consistent according to the host?
- Are source rights, revisions and freshness still valid for this operation?
- Is the exact needed capability exposed, or must this remain a plan/draft?
- Is review/publication separately authorized rather than inferred from query?
- Would a transfer or publication expose personal notes or broaden audiences?
- Is the loaded skill/resource revision verified rather than guessed from name?
- Are budgets shared across delegated steps without resetting or broadening?
- Are errors, missing evidence and partial outcomes preserved in the answer?

No positive answer here replaces server-side checks. A host without
entity-scoped operations supports design assistance only, not a claimed live
entity workflow.
