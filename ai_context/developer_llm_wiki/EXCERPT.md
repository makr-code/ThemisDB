---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Excerpt module context

## Scope and source priority

This page is operational context for contributors, not a product runtime
contract. The module-local [README](../../src/excerpt/README.md),
[architecture](../../src/excerpt/ARCHITECTURE.md), and
[roadmap](../../src/excerpt/ROADMAP.md), together with the
[data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md) and
[proposed boundary ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md),
are authoritative. Root [`ROADMAP.md`](../../ROADMAP.md) governs project
release status.

## Product Excerpt versus Developer Wiki

| Concern | Themis Excerpt | Developer Wiki |
|---|---|---|
| Purpose | Product-side, source-backed knowledge for Domain and Personal Entities, including excerpts and synthesis drafts. | Repository-derived operational context for coding agents and contributors. |
| Location | `include/excerpt/`, `src/excerpt/`, `tests/excerpt/`. | `ai_context/developer_llm_wiki/`, synchronized by `scripts/ai-dev-llm-wiki-sync.py`. |
| Runtime role | A standalone `themis_excerpt` contract library; trusted host integration is not yet implemented. | Documentation only; it is not a runtime data provider, entity store, or authorization source. |
| Authority | Module contracts define supported Excerpt data shapes and bounded checks. | Root/module source-of-truth documents outrank this generated/curated summary. |

The pre-existing [`llm_wiki`](../../src/llm_wiki/README.md) module and related
plugin/SDK contracts are not silently renamed or treated as equivalent to
Excerpt. Their inventory and any migration remain governed by the ADR and
module roadmap.

## Verified implementation boundary

`themis_excerpt` provides versioned JSON codecs for a knowledge-entity base,
domain/personal profiles, excerpt drafts and synthesis drafts. The bounded
`checkExcerptDraftBindings` check compares an excerpt's source selectors with
an entity-scoped snapshot supplied by its caller. These checks establish
structural and exact-reference consistency only; they do not prove source
provenance, current rights, admission, authorization, freshness, or publication
readiness.

The module does not currently provide durable entity storage, authoritative
source-revision admission, rights enforcement, a trusted identity/policy
provider, publication fencing, source ingestion, or a completed migration from
`llm_wiki`. Do not describe a caller-supplied entity or binding snapshot as
trusted host context.

## Provider and consumer boundary

- **Provides:** versioned Excerpt data contracts, draft codecs, and bounded
  reference checks to a future trusted host.
- **Consumes:** explicit JSON inputs and caller-supplied reference snapshots;
  the module does not resolve them from authoritative storage.
- **Trusted host:** must resolve identity and current source state, enforce
  rights and authorization, coordinate persistence and revisions, and control
  publication. These responsibilities are planned, not implemented.
- **Agent Skills:** a separate module. Excerpt may eventually hold an admitted
  skill identity/revision reference, but it must not discover, load, or execute
  skills. A trusted host coordinates and authorizes both modules.

## References

- [Excerpt API contract](../api_contracts/excerpt_api_contracts.md)
- [Excerpt data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md)
- [Module architecture](../../src/excerpt/ARCHITECTURE.md)
- [Module roadmap](../../src/excerpt/ROADMAP.md)
- [Proposed module-boundary ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md)
- [Agent Skills boundary](LLM_SKILLS.md)
- [Legacy LLM Wiki status](../../src/llm_wiki/ROADMAP.md)
