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
[Excerpt cutover ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md),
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
Excerpt. The user directed a hard breaking cutover to Excerpt on 2026-12-02;
this confirms the target, not implementation or completion of the migration.
The ADR includes a source-backed operation crosswalk; no legacy method is
considered migrated by symbol renaming alone. Their inventory and remaining
gates are governed by the ADR and module roadmap.

The current checkout has two separately built Wiki implementations: the root
static `themis_llm_wiki` target and a shared plugin built from the tracked
`plugins/themisdb_llm_wiki/` tree. Their implementation, workspace-orchestrator
and factory sources differ. Root installation copies `include/llm_wiki/`, but
the root modular install-target list excludes `themis_llm_wiki`; the separate
plugin CMake file has install rules for its library, plugin and headers.
Excerpt installs a separate static CMake package with contracts/codecs, not a
replacement runtime. `scripts/archive-version.sh` and root CPack exclude this
tracked plugin tree from Community and Minimal source archives. Runtime install
and ZIP staging also copy runtime directories from the source tree, so the
central `RuntimeLayout.cmake` policy excludes the Wiki source tree from those
editions while preserving other editions' behavior. Temporary-repository and
build-free CMake probes verified these local package rules, not published
releases. These are repository build declarations, not evidence of deployed
package contents or source ownership; see the ADR's
[build, plugin and test ownership inventory](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot).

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
- [Excerpt cutover ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md)
- [Agent Skills boundary](LLM_SKILLS.md)
- [Legacy LLM Wiki status](../../src/llm_wiki/ROADMAP.md)
