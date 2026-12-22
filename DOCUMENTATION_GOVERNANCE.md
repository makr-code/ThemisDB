# ThemisDB Documentation Governance

> Author: ThemisDB Contributors
> Created: 2026-09-09
> Status: Active
> Last Updated: 2026-12-20
> AI_Used: true
> AI_Models: unknown
> AI_Contributor: GitHub Copilot
> Human_Review: false
> Human_Author: ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

This file defines source-of-truth precedence and synchronization expectations for root and module documentation.

## Source Of Truth (SOT) Precedence

When documentation sources conflict, use this order:

1. Root governance and release documents:
   - `ROADMAP.md`
   - `CHANGELOG.md`
   - `RELEASE_STRATEGY.md`
   - `VERSIONING.md`
   - `BRANCHING_STRATEGY.md`
2. Canonical audit domain:
   - `audit/AUDIT.md`
   - `audit/README.md`
3. Module-local documentation near code:
   - `src/<module>/ROADMAP.md`
   - `src/<module>/README.md`
   - `include/<module>/*.h` API comments
4. Historical and archived material:
   - `docs/ARCHIVED/**`
   - `docs/archive/**`

Archived or ai_working artifacts are evidence/history by default and are not normative unless explicitly promoted.

## AI-assisted production source policy

AI-authored or AI-edited production source must remain canonical and directly
executable. It must not introduce or preserve shims, wrappers, stubs, mocks,
simulations, compatibility aliases, dual APIs, migration fallbacks, or
flag-gated replicas of obsolete behavior.

- Remove obsolete declarations, implementations, build entries, and call sites
  in one coherent change; do not wrap them.
- Test doubles stay under `tests/**` and must not be linked or exposed by
  production CMake targets.
- Documentation must describe one canonical production path. Retired names may
  appear only in migration history or removal notes, not as supported aliases.
- If direct removal is externally blocked, record the exact blocker and required
  human decision. Do not create an interim compatibility layer.
- `.github/copilot-instructions.md` and
  `ai_context/COPILOT_INSTRUCTIONS.md` are normative mirrors for this policy;
  changes to this rule must keep both synchronized.

### Active vs historical status artifacts

- Active status artifacts: root governance and release docs, module-local `src/<module>/ROADMAP.md`, current audit/release evidence documents, and live `ai_context/` operational summaries.
- Historical artifacts: `ai_working/` execution snapshots, planning decks, launch summaries, and older status bundles. These are evidence-only records and must never be treated as the current release/GA source of truth.
- When a derivative artifact conflicts with `ROADMAP.md`, the canonical roadmap and active governance docs override the historical text.

## Wiki Source Classes And Weighting

For GitHub wiki generation, every source is assigned a class and weight.
The class controls ordering, conflict resolution, and reader-facing trust level.

### Source Classes

1. Primary sources (weight 100)
   - Sourcecode-near and contract-near evidence
   - Examples:
     - `include/**` API headers and public interface comments
     - `src/<module>/{ROADMAP,ARCHITECTURE,CHANGELOG,FUTURE_ENHANCEMENTS}.md`
     - generated `ai_context/developer_llm_wiki/API_REFERENCE_*.md` from Doxygen XML
     - canonical API references in `docs/api/**` and `docs/aql/**`

2. Secondary sources (weight 60)
   - Explanatory and operational synthesis
   - Examples:
     - guides, tutorials, runbooks, integration docs
     - root-level explanatory docs that summarize behavior

3. Metadata sources (weight 20)
   - Navigation and generated overview artifacts
   - Examples:
     - generated `Home`, `Module-Index`, `Wiki-Index`, `_Sidebar`, `_Footer`
     - audit snapshots and index-like summaries

### Processing Rules

1. Conflict rule
   - Primary overrides secondary and metadata.
   - Secondary may explain, but must not contradict primary.
   - Metadata must never be treated as normative behavior evidence.

2. Ordering rule for wiki build
   - Sort by source class weight first, then freshness/currency.
   - Reader outcome: high-trust technical evidence appears before explanatory pages.

3. Traceability rule
   - Generated wiki pages must carry provenance (`source`, `source_class`, `source_weight`).
   - Publish pipeline must emit a machine-readable manifest artifact.

4. Guardrail rule
   - Private-content boundary remains fail-closed for Community scope.
   - If configured, private-content blocks are release-blocking for wiki publication.

5. Branch-link rule
   - Absolute source links in generated wiki content must target the triggering branch
     (for example `develop` vs `community`) instead of a hardcoded branch.

## Automated Developer Documentation Refresh

The source/evidence-driven developer-doc refresh is governed by the
[Developer Documentation Refresh Contract](ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md)
and [Developer Documentation Refresh runbook](docs/operations/DEVELOPER_DOC_REFRESH.md).
It may refresh `ai_context/developer_llm_wiki/` as a derivative, reviewable
developer summary. It may not redefine root governance, audit, module, release,
security, or API authority.

### Ownership and output

- Checked-out `src/**` and public `include/**` are authoritative for bounded
  implementation behavior.
- CMake and statically mapped test/benchmark sources establish registration
  only.
- Retained test, benchmark, and coverage artifacts establish execution only
  for the exact source SHA, branch, target, profile, platform, and workload
  recorded in their provenance.
- `audit/AUDIT.md`, `audit/README.md`, and approved `audit/source/**` remain
  the audit SOT. `ai_context/` cannot become the audit baseline.
- `SOURCE_MANIFEST.json` inventories paths and hashes; `WIKI_STATUS.json`
  reports run freshness and delta. Neither proves implementation or execution.
- Raw inputs may include `ai_working/**`, issues, and PRs, but these provide
  history, intent, ownership, or review context only. Open work is not
  completion and merged discussion is not a substitute for exact-revision
  source or retained execution evidence.

The shared evidence/drift bundle routes to three consumers:

1. **Development status:** audit, governance/runbooks, developer diaries,
   release-scoped changelog proposals, and idempotent issues/draft PRs.
2. **Documentation:** Doxygen/API references, canonical docs, compendium
   chapters, and the operational developer wiki.
3. **Research outputs:** reproducible experiment records, active drafts, ADR
   proposals, and implementation-influence maps.

Automated target files are the owned files listed in the refresh contract for
each route. Existing synchronization contracts take precedence: the developer
diary, compendium, and research systems are not replaced by a parallel scanner.
Canonical root and module documents may be proposed as an explicit
contradiction fix only when the PR declares that authority and scope; they are
never changed implicitly to make generated documentation agree.

Research and downstream publication files never become implementation,
release, or security SOT through generation. A generated issue, diary entry,
changelog proposal, compendium chapter, or research draft cannot feed back as
independent evidence for itself in the same refresh.

### Baseline and delta

The pipeline uses separate source, developer-doc, and execution-evidence
baselines. A baseline advances only through a merged, reviewed PR. A generated
report, newer timestamp, source presence, workflow wiring, or `force_refresh`
does not advance a baseline.

At minimum, each module record identifies source SHA, target branch, generator
version, baseline fingerprint, documentation/source/evidence/contradiction
deltas, retained-evidence locators, confidence, evidence limits, and pending
human review.

### Evidence dimensions

Implementation, CMake registration, test/benchmark presence, execution,
coverage, acceptance, and human sign-off are independent states. The pipeline
must not collapse them into "complete", "tested", "secure", "production-ready",
or "GA". A missing retained result is recorded as unavailable or stale, not as
a pass or defect.

### Contradictions and promotion

- Resolve by SOT domain first, then by level and source class.
- Source code wins only for implementation/API behavior; retained artifacts
  win for bounded execution; root governance wins for release posture; audit SOT
  wins for accepted audit status.
- Report contradictions with both citations. Do not silently overwrite the
  conflicting canonical source or choose a more positive claim.
- If canonical ownership is unclear, retain the conflict and create a blocking
  documentation issue.
- Automated output is review-only until a human verifies its provenance and
  evidence limits. The agent opens a draft PR; no workflow approves, merges,
  certifies, releases, or updates a protected branch automatically.
- Development-status, documentation, and research outputs keep distinct
  acceptance: implementation/release review, documentation publication review,
  and research/ADR review. One reviewer or PR must not claim authority outside
  its assigned domain.

## Mandatory Sync Rules

1. Code behavior changes must update affected docs in the same change.
2. Public API and contract changes must update API-facing docs and related runbooks.
3. Root onboarding links (`README.md`, `QUICKSTART.md`, `SETUP.md`, `INDEX.md`) must remain valid.
4. Broken local links in root docs are treated as documentation defects.
5. Branch and release naming must stay consistent with `BRANCHING_STRATEGY.md`.
6. Module architecture documentation must describe source-backed provider and
   consumer boundaries using the [module documentation contract](.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md#provider-and-consumer-boundaries).
   Roll out existing gaps in tracked, source-verified batches; do not infer
   runtime wiring or implementation completion from a documented target.
   Apply the same role model to transport servers and plugins, distinguishing
   artifact admission, execution isolation and per-operation authorization.

## Naming And Scope

- Keep root docs concise and navigational.
- Keep module implementation detail in module-local docs.
- Use one canonical file per topic in a scope; avoid semantic duplicates.

## Markdown Metadata Minimum Gate

Changed Markdown files covered by `.github/workflows/gate-pr-doc-metadata.yml` must declare a minimum metadata block near the top of the document. The gate accepts either YAML front matter or a short header section and requires these fields:

- `Author` or `Urheber`
- `Created` / `Erstelldatum` in `YYYY-MM-DD`
- `Last Updated` / `Letzte Änderung` in `YYYY-MM-DD`
- `Status` in `draft | review | active | approved | stable | deprecated | archived`
- `AI_Used` when AI generation or AI-assisted editing was used
- `AI_Models` when AI was used; if the exact backend cannot be verified, use `unknown` and add the explicit text: `Exact model backend not verifiable from final document text alone.`
- `AI_Contributor` naming the responsible AI/agent or `unknown`
- `Human_Review` for final human verification status
- `Human_Author` naming the human maintainer or author

Example header section:

```markdown
**Author:** ThemisDB Contributors
**Created:** 2026-09-09
**Last Updated:** 2026-09-09
**Status:** active
**AI_Used:** true
**AI_Models:** GitHub Copilot, Ollama/qwen2.5-coder:14b
**AI_Contributor:** GitHub Copilot
**Human_Review:** true
**Human_Author:** ThemisDB Contributors
```

Example front matter:

```yaml
---
Author: ThemisDB Contributors
Created: 2026-09-09
Last Updated: 2026-09-09
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: unknown
Human_Review: true
Human_Author: ThemisDB Contributors
---
```

When the exact model backend cannot be determined with certainty, the document must state:

- `Exact model backend not verifiable from final document text alone.`

This is the repository-standard AI provenance convention for generated or AI-assisted documentation and must be used for Copilot, Claude, Ollama, and any other AI agent involved in creating or materially editing documentation.

The gate intentionally excludes backlog/history/template paths that already follow dedicated governance formats, including `CHANGELOG.md`, `ROADMAP.md`, `**/FUTURE_ENHANCEMENTS.md`, archived documentation trees, issue templates, `docs/_standards/**`, `ai_working/**`, `ai_context/**`, and generated developer wiki artifacts. The canonical scope and exclude list live in `.github/doc-metadata-gate.json`.
