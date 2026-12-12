---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

> Source level: 2; SOT domain: module-behavior
> Canonical references: `DOCUMENTATION_GOVERNANCE.md`,
> `AI_WIKI_INTEGRATION_PLAYBOOK.md`, `audit/AUDIT.md`, `audit/README.md`,
> `docs/operations/SOURCE_IMPLEMENTATION_AUDIT.md`
> Related milestone: `DOC-WEEKLY-2026-W50`

# Developer Documentation Refresh Contract

## Purpose

This contract defines what an automated refresh may own in
`ai_context/developer_llm_wiki/`, how source and retained execution evidence
are combined, and when generated text may become a reviewed baseline.

The wiki is an operational developer summary. It is not a release, security,
certification, benchmark-compliance, or production-readiness source of truth.
The deterministic pipeline proposes documentation in a draft PR; it never
approves a claim or updates a protected branch directly.

## Why this is an AI-development best practice

This is a sound AI-development pattern when it is implemented as an
evidence-routing system rather than as a self-authorizing documentation
generator. Its strengths are:

- raw observations are retained separately from interpretation;
- one exact-revision evidence bundle can feed several consumers without
  duplicating scanning;
- source, execution, planning, documentation, and research claims remain
  distinguishable;
- a shared drift model can detect stale status and documentation without
  treating AI output as new truth;
- issues and draft PRs make generated changes reviewable and auditable.

It is not safe if the AI layer is allowed to convert an issue statement, diary
entry, test registration, Doxygen warning, or one benchmark run into a
repository-wide status claim. The required guardrail is deterministic evidence
collection followed by claim-specific routing, explicit confidence/evidence
limits, and human acceptance.

## Target pipeline

```mermaid
flowchart LR
    R1[Checked-out source and public headers]
    R2[Test, benchmark and coverage artifacts]
    R3[ai_working evidence and historical plans]
    R4[Issues, PRs and review decisions]
    R1 --> E[Normalized evidence and drift]
    R2 --> E
    R3 --> E
    R4 --> E
    E --> D[Development status]
    E --> O[Documentation]
    E --> S[Research outputs]
    D --> D1[Audit and governance runbooks]
    D --> D2[Developer diaries]
    D --> D3[Changelog proposals]
    D --> D4[Issues and draft PRs]
    O --> O1[Doxygen / API references]
    O --> O2[Module and docs pages]
    O --> O3[Compendium proposals]
    S --> S1[Experiment evidence]
    S --> S2[ADR / research drafts]
    S --> S3[Implementation-influence maps]
```

`Evidence and drift` is the only automated intermediate contract. Raw sources
remain immutable observations; generated outputs never feed back as independent
evidence in the same run.

## Ownership and authority

| Artifact or claim domain | Owner / canonical authority | Automated refresh role |
|---|---|---|
| Release, GA, blocker, and version posture | Root `ROADMAP.md`, `CHANGELOG.md`, `VERSIONING.md`, `RELEASE_STRATEGY.md`, and release governance | Read and summarize only |
| Audit status and accepted implementation evidence | `audit/AUDIT.md`, `audit/README.md`, and approved `audit/source/**` snapshots | Consume the approved baseline; propose audit-wiki links |
| Public API and implementation behavior | Checked-out `src/**`, `include/**`, CMake registration, module-local docs, and focused test/benchmark sources | Derive candidates and contradictions |
| Test, benchmark, and coverage execution | Retained machine-readable artifacts tied to an exact source revision and run | Cite the retained result; never substitute registration for execution |
| Developer-status evidence | Audit/governance runbooks, developer diaries, reviewed changelog history, issues, and PRs | Route bounded status proposals; distinguish open intent, merged change, and accepted/rejected state |
| Documentation publication | Doxygen, canonical `docs/**`, and `docs/compendium/**` publication contracts | Propose source-linked updates; never promote generated text to runtime truth |
| Research outputs | `research/**`, research experiment protocols/results, manuscripts, and implementation-influence indices | Generate traceability proposals and draft/review artifacts, never implementation or publication acceptance |
| Developer wiki module/index pages | `ai_context/developer_llm_wiki/` | Generate or update as a reviewable derivative |
| Historical execution context | `ai_working/**` and archived snapshots | Evidence/history only; never current release or security authority |

Human maintainers own canonical module documentation and root governance.
Generated wiki content must not silently rewrite those canonical sources.

## Target output set

The refresh proposal may update:

- `ai_context/developer_llm_wiki/modules/<module>/module_summary.md`
- `ai_context/developer_llm_wiki/modules/<module>/module_evidence.json`
- `ai_context/developer_llm_wiki/modules/<module>/module_gap_report.md`
- `ai_context/developer_llm_wiki/modules/<module>/doxygen_evidence.json`
- `ai_context/developer_llm_wiki/MODULES_AND_APIS.md`
- `ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md`
- `ai_context/developer_llm_wiki/INDEX.md`
- `ai_context/developer_llm_wiki/SOURCE_MANIFEST.json`
- `ai_context/developer_llm_wiki/WIKI_STATUS.json`
- `ai_context/developer_llm_wiki/WIKI_DELTA_REPORT.md`

`SOURCE_MANIFEST.json` is an inventory of eligible source paths, hashes, and
classification. `WIKI_STATUS.json` is a run summary and freshness signal.
Neither file proves implementation, execution, acceptance, or readiness.

The shared evidence orchestrator may additionally route proposals to:

- development-status surfaces owned by the audit, operations, diary,
  changelog, and issue/PR contracts;
- documentation surfaces owned by Doxygen, `docs/**`, and the compendium sync
  contract;
- research surfaces owned by `research/**` and its experiment/draft/ADR
  lifecycle.

The pipeline may propose updates to `audit/AUDIT.md`, `audit/README.md`, or
dated `audit/source/**` reports only under the source-audit ownership contract.
It must not turn `ai_context/` into the audit source of truth. It must not
claim that one shared evidence bundle grants permission to edit every
downstream route.

## Raw-source classification

Raw sources are inputs, not interchangeable authorities:

| Raw source | Permitted use | Guardrail |
|---|---|---|
| `src/**`, `include/**`, CMake | Bounded implementation, public contract, and registration observations | Do not infer execution or release acceptance |
| Retained tests, benchmarks, coverage | Exact-SHA execution and bounded metric evidence | Require run/artifact identity, scope, profile, platform, workload/hardware, and result |
| `ai_working/**` | Historical intent, diagnosis, experiment notes, and contradiction candidates | Never current release/security status; never copy working assumptions as implementation facts |
| Issues | Intent, ownership, blocker status, and human decisions recorded in the issue | An open issue is not completion; an issue statement is not source proof |
| Pull requests | Proposed/merged scope, review discussions, and accepted text | Only merged code and retained evidence prove implementation; review comments alone do not override SOT |
| Existing canonical docs | Claims to compare and target for drift | They are not self-validating against themselves |
| External research references | Research context only | No automated import or publication claim without provenance, licensing, reproducibility, and reviewer acceptance |

## Output routing

The same evidence record is routed according to claim type.

### 1. Development status

Owned or proposed status surfaces are:

- `audit/**` current implementation evidence and dated snapshots;
- `docs/operations/**` governance/runbook updates;
- `src/DEVELOPER_DIARIES.md` and the existing developer-diary mechanism;
- `CHANGELOG.md` **proposals or explicitly release-scoped changes only**;
- idempotent issues and draft PRs containing verbatim evidence and follow-up
  ownership.

Issues and PRs are both inputs and delivery mechanisms. The pipeline must not
rewrite unrelated issues/PRs, close/reopen work automatically, or treat a
tracker issue as approval. It must reuse the existing diary synchronizer
instead of creating a parallel diary or task-source scanner. A changelog
proposal must be limited to the exact user-visible change and must not declare
a version, release, GA status, or security posture unless authorized by the
corresponding root SOT and human release review.

### 2. Documentation

Documentation outputs include:

- Doxygen XML/API-reference artifacts and generated API pages;
- module `README`, `API`, `ARCHITECTURE`, `ROADMAP`, `SECURITY`, and performance
  pages when their owning maintainer explicitly includes a correction;
- `docs/**` explanatory/operator documentation;
- `docs/compendium/**` chapter updates and build-ready publication material;
- `ai_context/developer_llm_wiki/**` operational summaries.

Generated Doxygen evidence can identify missing symbols or doc quality gaps,
but it cannot define runtime behavior not present in source. Compendium updates
must use the existing chapter mapping and sync process, preserve chapter
structure, and remain downstream of root/module SOT. A shared drift finding
does not authorize one PR to rewrite Doxygen, module docs, wiki, and compendium
without a declared per-file owner.

### 3. Research outputs

Permitted research outputs are:

- experiment protocols and retained result summaries under the existing
  `research/experiments/**` contract;
- research evidence appendices, citations, or implementation-influence rows;
- `ACTIVE_DRAFT` manuscripts and traceability proposals;
- ADR proposals when evidence establishes an explicit decision candidate.

Research outputs remain hypotheses, drafts, or reproducibility records until
the relevant human process accepts them. The pipeline must not:

- promote a draft to canonical or a manuscript to submission/published status;
- invent a hypothesis, causal conclusion, benchmark interpretation, or
  statistical significance;
- import external papers without reviewed provenance and licensing;
- turn a research idea into `implemented`, `validated`, or `recommended`
  implementation status;
- automatically change an accepted ADR or submit/publish externally.

## Necessary guardrails

1. **Immutable collection.** Raw-source hashes and retained artifact IDs are
   captured before synthesis.
2. **Exact revision binding.** Every execution/research result is matched to a
   source SHA, branch, run, artifact, target, profile, platform, and scope.
3. **Single claim owner.** A claim has one SOT domain and a named downstream
   consumer set; output files cannot become alternative SOTs.
4. **No feedback authority.** Generated wiki, diary, issue, changelog
   proposal, or research draft does not count as evidence for itself in the
   same run. The source-audit task and its generated PR carry a stable marker
   that the collector excludes; issue/PR update timestamps alone are not a
   semantic delta.
5. **Intent-state separation.** `open`, `proposed`, `merged`, `accepted`,
   `rejected`, `executed`, `measured`, and `reviewed` remain distinct.
6. **Sensitive-content boundary.** Private paths, credentials, issue/PR
   details, unpublished research data, and personal content fail closed.
   The source audit does not retain issue/PR titles or bodies, omits source-line
   excerpts from marker records, rejects credential-like marker lines, and
   stops on sensitive tracked path components.
7. **Bounded AI synthesis.** The model labels unknowns and never fills missing
   evidence, metrics, citations, reviewers, or human decisions.
8. **Human routing approval.** One reviewer may approve an evidence bundle but
   cannot release, certify, publish research, or approve canonical status
   outside their authority.
9. **Idempotence.** Fingerprinted evidence creates or updates one tracker
   issue, adds at most one evidence comment per report fingerprint, and uses
   one stable draft-PR branch, avoiding parallel automation streams.
   New task issues include `queue/copilot`; when dispatch is enabled, the
   workflow reapplies it to a reused issue before assignment. Because the
   repository dispatcher workflow is absent, the label alone does not dispatch
   Copilot; direct issue assignment is the operative trigger, and a missing
   assignment is retried on a later live run.
10. **Independent validation.** Deterministic checks validate links, schemas,
    metadata, hashes, scope, and stale/mismatched SHA; human review validates
    meaning and domain authority.

## Baseline model

Three baselines are distinct and must not be collapsed:

1. **Approved source baseline**
   - `audit/source/IMPLEMENTATION_AUDIT.json`
   - Contains the last human-reviewed source inventory and report fingerprint.
   - A newer scanner report is proposed evidence until its containing PR is
     merged.

2. **Developer-doc baseline**
   - The last checked-in wiki module evidence, `SOURCE_MANIFEST.json`, and
     `WIKI_STATUS.json` on the target branch.
   - The baseline advances only after a reviewed PR is merged.
   - A timestamp alone is never a semantic baseline.

3. **Execution-evidence baseline**
   - Retained test, benchmark, and coverage artifacts, each pinned to a source
     SHA, branch, run identity, artifact identity, and result.
   - A retained artifact from another source SHA is historical and must not be
     presented as current execution evidence.

## Delta model

Every generated proposal records:

- `source_delta`: added, removed, and content-changed source paths versus the
  approved source baseline;
- `documentation_delta`: affected module pages, aggregate pages, and index
  entries;
- `evidence_delta`: newly retained, stale, removed, failed, or threshold-
  changing test, benchmark, and coverage artifacts;
- `contradiction_delta`: newly found, resolved, or still-open source-vs-doc
  conflicts.

Materiality is based on claim impact, not only timestamp:

- source changes affecting an API, provider/consumer boundary, failure path, or
  documented limitation are material;
- CMake or artifact changes are material when they change registration or
  execution claims;
- a retained result is material when its SHA, status, metric, threshold, or
  artifact identity changes;
- `force_refresh` can request a new proposal but cannot suppress a conflict or
  bypass review.

## Claim and evidence states

Keep these dimensions separate.

### Implementation state

- `implemented-in-source`
- `candidate-partial`
- `source-present-unverified`
- `not-found`

### Registration state

- `registered-static`
- `registration-unverified`
- `not-registered`

### Execution state

- `executed-pass`
- `executed-fail`
- `execution-unavailable`
- `execution-stale`

### Coverage state

- `coverage-measured`
- `coverage-below-threshold`
- `coverage-unavailable`
- `coverage-stale`

### Acceptance and review state

- `acceptance-not-requested`
- `acceptance-pending`
- `accepted`
- `rejected`
- `human-review-pending`
- `human-review-complete`

Source presence, CMake registration, test presence, execution, coverage,
acceptance, and human sign-off are independent. None implies another.

## Provenance, confidence, and evidence limits

Each module summary must display, and each `module_evidence.json` must encode,
at minimum:

```json
{
  "schema_version": 1,
  "module": "<module>",
  "target_branch": "<branch>",
  "source_sha": "<40-character SHA>",
  "generated_at": "<ISO-8601 UTC>",
  "generator": {
    "name": "<tool>",
    "version": "<version>"
  },
  "baseline": {
    "source_manifest_sha256": "<hash>",
    "source_audit_fingerprint": "<hash-or-null>",
    "previous_source_sha": "<sha-or-null>"
  },
  "delta": {
    "source": [],
    "documentation": [],
    "execution_evidence": [],
    "contradictions": []
  },
  "provenance": [
    {
      "path": "<repository path or retained artifact>",
      "source_class": "primary|secondary|metadata",
      "source_weight": 100,
      "revision_or_run": "<sha-or-run>",
      "locator": "<symbol, line range, target, test, or artifact member>"
    }
  ],
  "evidence_states": {
    "implementation": "<state>",
    "registration": "<state>",
    "execution": "<state>",
    "coverage": "<state>"
  },
  "confidence": {
    "level": "high|medium|low",
    "rationale": "<why>",
    "scope": "<claim scope>"
  },
  "evidence_limits": [],
  "contradictions": [],
  "human_review": {
    "state": "pending",
    "reviewer": null
  },
  "output_routes": {
    "development_status": [],
    "documentation": [],
    "research": []
  }
}
```

Confidence is claim-local, not a readiness score:

- `high`: exact source SHA plus matching retained execution evidence for the
  stated scope, with no unresolved contradiction;
- `medium`: exact source SHA and registration/source evidence, but missing,
  partial, or stale execution evidence;
- `low`: stale SHA, conflicting sources, inferred behavior, or incomplete
  provenance.

Evidence limits must name what was not established, for example: platform,
build profile, hardware, workload scale, security boundary, recovery path,
coverage scope, retained-artifact absence, or private-content exclusion.

## Source-vs-doc contradiction rules

For each conflicting claim, emit a structured record with claim, canonical
source, contradictory document, evidence state, severity, owner, and proposed
follow-up. Do not silently choose the more favorable statement.

1. **Domain authority wins.**
   Source code proves implementation behavior; retained artifacts prove a
   bounded execution result; root governance proves release posture; audit SOT
   proves accepted audit status.
2. **Level and class apply within the same domain.**
   `primary` source evidence beats `secondary` and `metadata`. A newer timestamp
   breaks ties only within the same level and domain.
3. **Canonical docs are not auto-fixed.**
   A stale module doc becomes a contradiction/follow-up unless a maintainer
   explicitly includes the canonical correction in the draft PR.
4. **Execution cannot be inferred.**
   A present test, benchmark, workflow, or CMake target is registration
   evidence only until a retained result at the relevant SHA is available.
5. **Release/security claims cannot be inferred from code.**
   A source-backed implementation claim must not become "secure", "GA-ready",
   "certified", or "production-ready".
6. **Unclear ownership blocks promotion.**
   When authority is ambiguous, retain both claims and create a blocking docs
   issue; do not guess.

## Draft PR and human-review contract

The automation lifecycle is:

1. Deterministic scan at an exact target-branch SHA.
2. Retain or reference exact test, benchmark, and coverage artifacts.
3. Compute source/documentation/evidence deltas and contradictions.
4. Create or update one deduplicated issue containing verbatim evidence.
5. Have the coding agent open a **draft PR** against the audited branch.
6. Mark generated content with `Human_Review: false` or `state: pending`.
7. Run deterministic, link, metadata, and schema validation.
8. Require a human maintainer to verify citations, domain authority, evidence
   limits, conflicts, and canonical-doc changes.
9. Promote the generated snapshot to the new baseline only when the PR merges.

No workflow or agent may approve, merge, release, certify, or update a
protected branch automatically. If validation fails or evidence is stale,
private, or contradictory without an owner, the PR remains draft and the issue
remains blocking.
