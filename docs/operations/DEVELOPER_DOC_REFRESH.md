---
Author: "ThemisDB Contributors"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

> Source level: 4; SOT domain: build-test
> Canonical references: `DOCUMENTATION_GOVERNANCE.md`,
> `AI_WIKI_INTEGRATION_PLAYBOOK.md`,
> `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`,
> `docs/operations/SOURCE_IMPLEMENTATION_AUDIT.md`
> Related milestone: `DOC-MONTHLY-2026-12`

# Automated Developer Documentation Refresh

## Purpose

This runbook governs the review-only CI/CD pipeline with this topology:

```text
raw sources
  ├─ source and public headers
  ├─ tests, benchmarks and coverage artifacts
  ├─ ai_working
  └─ issues and PRs
          ↓
normalized evidence + drift
  ├─ Development status: audit, governance/runbooks, diaries, changelog,
  │  issues and PRs
  ├─ Documentation: Doxygen/API reference, docs and compendium
  └─ Research outputs: experiments, drafts, ADR proposals and influence maps
```

The pipeline produces one machine-readable evidence bundle, opens or updates
one idempotent task issue, and asks the coding agent to open a draft PR.

The pipeline does not create release approval, security approval, benchmark
compliance, certification, or protected-branch writes.

Issue and pull-request context is limited to the 100 most recently updated
records of each type. It is routing context, not a complete historical archive.

## Canonical inputs and precedence

The refresh reads, but does not redefine, these authorities:

1. Root release and governance documents for release/version status.
2. `audit/**` for the canonical audit domain.
3. `src/**`, `include/**`, CMake, and module-local docs for source/API behavior.
4. Retained, SHA-pinned test, benchmark, and coverage artifacts for bounded
   execution evidence.
5. `ai_context/developer_llm_wiki/**` as generated downstream context.
6. `ai_working/**` only as historical or incident evidence.

The exact claim-domain precedence is in
[`DEVELOPER_DOC_REFRESH_CONTRACT.md`](../../ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md).

The scan job uses `contents: read` and `actions: read` for source and retained
Actions evidence, plus `issues: read` and `pull-requests: read` to collect
read-only collaboration metadata. The dispatch job alone receives
`issues: write`; no job receives `contents: write` or
`pull-requests: write`.

## Best-practice assessment

This architecture is best practice for AI-assisted development because it
separates immutable raw observations, deterministic evidence/drift, and
human-reviewed outputs. It reduces duplicate scanners and gives audit,
documentation, and research consumers the same revision-pinned evidence.

It remains safe only when synthesis is not treated as authority: issues and
working plans express intent, open PRs propose change, registrations prove
wiring, retained artifacts prove bounded execution, and AI-generated text
remains review-only.

## Mandatory temporal and current-state contract

Documentation time scope is part of SOT authority. Similar wording in a
desired-state and current-state file does not make the claims equivalent.

| Artifact class | Temporal role | What may be stated | What must not be stated |
|---|---|---|---|
| `FUTURE_ENHANCEMENTS.md` | Desired/future target state | ideas, target behavior, design constraints, proposed interfaces, and future validation needs | current availability or completion inferred from a checked item or target |
| `ROADMAP.md` | Desired/future target state and planning posture | planned work, milestone targets, dependencies, blockers, and intended transition criteria | proof that a checkbox, milestone, or wording means the feature is implemented or verified |
| Root or module `README.md` | Current/actual availability presentation for the checked-out branch | source-backed, currently available interfaces and behavior, with exact execution limits where operational claims require tests/benchmarks | future roadmap items copied as available, historical release claims, or stronger readiness than the retained evidence |
| `CHANGELOG.md` | Historical release trace | accepted user-visible changes attributed to an actual release; `Unreleased` only for explicitly reviewed release candidates | desired targets, roadmap completion, implementation presence without acceptance, or unreleased work presented as shipped |
| `audit/**` and retained evidence | Evidence at an exact revision/run | implementation observations, bounded execution results, gaps, confidence, acceptance status, and release-evidence limits | planned intent or automatic release/README/CHANGELOG promotion |

`README` and `CHANGELOG` are both actual-state artifacts, but they answer
different questions:

- **README:** "What is available in this branch now, and within what limits?"
- **CHANGELOG:** "Which reviewed user-visible change was associated with which
  release or explicitly reviewed `Unreleased` bucket?"

A README may change before a release when the current branch actually exposes a
verified capability. A CHANGELOG entry is historical release traceability and
must not be used as a discovery index for future work. Removing a capability
from a README does not remove its historical CHANGELOG entry; a changelog entry
does not prove the capability remains available on the current branch.

### Required lifecycle transitions

Every candidate change has an explicit lifecycle state:

```text
planned
  -> implemented-in-source
  -> verified-by-execution
  -> accepted
  -> released/documented
```

| State | Minimum entry evidence | Permitted downstream effect |
|---|---|---|
| `planned` | Roadmap/future item, issue, ADR proposal, or accepted design intent | Planning documents only; contradiction/drift tracking |
| `implemented-in-source` | Exact source SHA plus source paths/symbols; CMake/registration evidence where applicable | Audit/evidence and bounded source-backed implementation notes |
| `verified-by-execution` | Exact-SHA retained test, benchmark, and/or coverage result supporting the stated scope, with profile/platform/workload limits | Draft current-state README/API wording and evidence-backed documentation proposals |
| `accepted` | Named human owner verifies acceptance criteria, citations, contradictions, and evidence limits; review decision is recorded | Eligible for reviewed `Unreleased` changelog wording and final draft documentation |
| `released/documented` | Authorized release/version or publication boundary, release identity, and human documentation/release approval | Released CHANGELOG record and branch/version-appropriate README current availability |

Transitions are monotonic only when the matching evidence exists. A later
source SHA, failed rerun, missing artifact, changed API, or reversed release
decision can invalidate an earlier presentation claim and requires a
regression, qualification, or removal proposal. Missing a transition is not a
reason to skip to the final label.

### README and CHANGELOG admission rules

1. A roadmap checkbox or `FUTURE_ENHANCEMENTS` target is never copied into a
   README or CHANGELOG as implemented.
2. A source diff alone may establish `implemented-in-source`; it does not admit
   a behavioral, operational, benchmark, security, or readiness claim to
   README current availability.
3. README availability wording requires the exact-revision source citation and
   the retained test/benchmark/coverage evidence appropriate to the claim. A
   current API-surface observation may be qualified at source-only confidence
   as long as it is not described as verified or ready.
4. CHANGELOG content requires `accepted` state plus an explicitly identified
   release boundary. A release-scoped `Unreleased` entry must say so and retain
   pending release qualification; a released section requires
   `released/documented`.
5. Audit/evidence artifacts decide which transition is justified; they do not
   rewrite ROADMAP or FUTURE files to match the conclusion.
6. When roadmap intent and current evidence disagree, emit a temporal
   contradiction containing the roadmap/future reference, exact source and
   retained execution locators, current README/CHANGELOG state, proposed
   lifecycle transition, owner, and release-scope flag.
7. No generated page may infer that planned equals available, source-present
   equals verified, verified equals accepted, or accepted equals released.

## Owned outputs and routing

The draft PR may update:

- module evidence and summaries under
  `ai_context/developer_llm_wiki/modules/<module>/`;
- `MODULES_AND_APIS.md`, `BUILD_TEST_CI_AND_OPERATIONS.md`, and `INDEX.md`;
- `SOURCE_MANIFEST.json`, `WIKI_STATUS.json`, and `WIKI_DELTA_REPORT.md`;
- source-audit detail under `audit/source/**` plus audit navigation, only where
  the approved audit contract requires it.
- governance/runbook changes under `docs/operations/**` that state evidence
  limits and operating behavior;
- Doxygen gap/reference proposals and `docs/**` publication proposals;
- `docs/compendium/**` chapter proposals routed through
  `CHAPTER_ROADMAP_MAPPING.yml` and `COMPENDIUM_SYNC_PROCESS.md`;
- `src/DEVELOPER_DIARIES.md` only through the existing developer-diary
  synchronizer, not a parallel task scanner;
- `CHANGELOG.md` only as an explicitly scoped, user-visible, human-reviewed
  change or as a proposed entry in the issue/PR;
- research draft, experiment-traceability, implementation-influence, or ADR
  proposals when a retained evidence bundle identifies a supported research
  question.

The PR must identify generated versus human-authored changes. The pipeline must
not directly edit `ROADMAP.md`, root security/version files, module-local
canonical docs, or workflows merely to make a generated summary look more
favorable. `CHANGELOG.md` is allowed only for an explicitly scoped, release-
reviewed user-visible change; otherwise the PR carries a proposed entry for a
maintainer.

## Route-specific guardrails

### Development status

- Reuse the audit and developer-diary baselines instead of reparsing their
  owned sources in an incompatible way.
- Treat open issues/PRs as proposed or in-progress intent. Treat a merged PR as
  repository history, not by itself as execution evidence.
- Never close, reopen, relabel, or bulk-edit unrelated issues.
- Keep changelog edits user-visible, exact, version-neutral, and release-
  reviewed unless a release task explicitly grants authority.
- The workflow issue, draft PR, diary, runbook, audit, and changelog must refer
  to the same evidence fingerprint while retaining their own SOT roles.

### Documentation

- Doxygen documents symbols extracted from the exact source revision; missing
  symbols are drift candidates, not fabricated runtime behavior.
- Module docs and canonical `docs/**` remain downstream from source and audit
  authority.
- Compendium updates preserve the existing chapter structure/mapping and are
  routed through the compendium review process.
- The wiki/compendium must not validate each other as independent truth.

### Research

- Research output is a proposal, experiment record, influence link, or active
  draft unless a separate research owner accepts it.
- Require a research question, method/protocol, exact artifact/source
  provenance, limitations, and reproducibility information.
- Do not infer causality, statistical significance, superiority, novelty,
  production fitness, or publication readiness.
- Do not overwrite accepted ADRs or mark drafts submitted/published through the
  automated pipeline.
- External references, unpublished data, licenses, personal data, and
  pre-publication material require explicit approval.

## Baseline and delta procedure

1. Resolve the exact target branch and source SHA.
2. Load the checked-in source audit baseline from
   `audit/source/IMPLEMENTATION_AUDIT.json`.
   - If it is absent, enter `bootstrap` mode rather than treating absence as a
     successful approved baseline.
   - If it exists, malformed JSON fails closed. An unapproved or pending-review
     file remains a draft candidate and is not used as the comparison baseline.
3. Load the checked-in wiki manifest/status as the developer-doc baseline.
4. Collect deterministic source, CMake, test-source, benchmark-source, Doxygen,
   and module-doc observations.
5. Match retained test, benchmark, and coverage artifacts by source SHA, branch,
   workflow run, artifact member, and relevant module/test target.
6. Calculate source, documentation, evidence, and contradiction deltas.
7. If no material delta exists, upload the report and write a run summary only.
8. If a material delta exists, open or update the tracker issue and deliver the
   evidence to the coding agent.
9. The proposed output becomes baseline only after the draft PR passes review
   and is merged.

`generated_at`, file mtime, and a newer filename do not by themselves establish
a newer baseline.

Source inventories are tracked-file inventories from the audited checkout:

- include tracked `src/**` implementation and tracked public `include/**`
  headers;
- use Git tracking membership as the inventory boundary so untracked, ignored,
  generated, build-tree, vendored, and private paths are not presented as
  repository-owned current implementation;
- record exclusions explicitly and retain tracked-only path hashes;
- public `include/**` declarations are authoritative for the public API shape,
  but their declaration alone does not prove runtime wiring or execution.

The privacy boundary is fail-closed: tracked paths with an exact component
named private, personal, unpublished, confidential, credential(s), or
secret(s) stop report generation. Marker evidence records location and marker
type without copying source-line text; credential-like marker lines stop the
scan. Issue/PR titles and bodies are not retained, and external source content
is not ingested.

### Initial bootstrap

Bootstrap is used only when `audit/source/IMPLEMENTATION_AUDIT.json` does not
exist. It creates a complete exact-branch/SHA snapshot and a full initial delta;
it does not manufacture a previous fingerprint or label all findings as
unchanged.

1. The scanner emits bootstrap evidence and opens or updates the tracker issue.
2. Generated bootstrap evidence is written only as
   `audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.json` and
   `audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.md`. The files are included in
   a **draft PR**; the canonical
   `audit/source/IMPLEMENTATION_AUDIT.json` is not generated during the
   pending bootstrap step.
3. The candidate pair records `human_review.state: pending`, the source SHA,
   generator version, report fingerprint, baseline mode `bootstrap`, and no
   claimed approval.
4. Before the PR stops being draft, a maintainer verifies the evidence and adds
   approval metadata to the reviewed candidate: `human_review.state: approved`,
   named reviewer, approval timestamp, approval scope/notes, and the PR
   reference. Only after these fields are present may the approved
   `audit/source/IMPLEMENTATION_AUDIT.json` be created or updated from that
   candidate in the same reviewed PR. Human-readable canonical Markdown, when
   used, follows the same approval rule.
5. The canonical file becomes the accepted comparison baseline only after that
   reviewed PR is merged into the target branch. The workflow never grants this
   state automatically.

An unmerged bootstrap candidate, including one with approval metadata prepared
on the PR, must not suppress a later audit or become the comparison baseline on
another branch. A broken or malformed existing file is not treated as a missing
file and must not enter bootstrap mode.

### Material trigger union

A task is material when at least one of these claim-impact domains changes:

- source, CMake, Doxygen, or static registration;
- retained test, benchmark, or coverage state/artifact identity;
- SOT-document drift affecting root/module governance, roadmap/future context,
  README/CHANGELOG current-state wording, audit navigation, API/architecture
  contracts, or operations/release authority;
- research-domain evidence, including exact-revision experiment protocols or
  results, retained benchmark-derived findings, research-to-module influence
  mappings, accepted evidence appendices, or ADR/research contradiction
  records.

SOT-document drift is a material trigger even when source hashes did not
change. Research-domain evidence is material when it changes a bounded claim,
reproducibility condition, evidence limit, or downstream implementation/advisory
link; a prose-only speculative draft may remain a review item without proving
implementation or execution.

## Required evidence bundle

The run artifact must contain:

- branch, exact source SHA, scanner/generator version, run URL, and baseline
  fingerprint;
- deterministic source file inventory and content hashes;
- per-module implementation and registration states;
- implementation classifications for `candidate_partial` and
  `source_present_unverified`, with candidate reason, public-header/source
  locator, and explicit missing execution evidence;
- source/test/benchmark CMake mappings;
- lifecycle state before and after the proposal, with exact evidence for every
  transition attempted;
- README current-availability decision and CHANGELOG release-history decision
  as separate routed findings;
- retained test outcomes and artifact locators, including CTest summary
  status, platform, run attempt, CMake profile, and exact JUnit test names;
- retained benchmark JSON plus the run manifest's repository, branch, SHA,
  attempt, runner, configure profile, filter, format, binary list, and case
  names; benchmark evidence is execution-only and does not establish a
  cross-platform performance claim;
- retained coverage JSON/LCOV, run manifest, runner/profile, target scope,
  executed lanes, and line/branch coverage workload;
- Doxygen and module-doc drift candidates;
- output route assignments for development-status, documentation, and
  research consumers;
- issue/PR state classification (`open`, `merged`, `accepted`, `rejected`,
  `closed`), with matching locators;
- source-vs-doc contradiction records;
- confidence rationale and evidence limits;
- reproduction command and exact exclusions.

Missing retained execution evidence remains `execution-unavailable` or
`coverage-unavailable`. It is never converted into a pass by source presence.

`candidate_partial` means tracked evidence supports part of the requested
bounded implementation but identifies an unresolved implementation boundary.
`source_present_unverified` means tracked source or a public header is present,
but the scanner has not verified enough wiring/behavior to classify the
requested implementation. Neither state is `implemented-in-source`.

## Issue lifecycle

One open tracker issue is permitted for a pipeline fingerprint or an
explicitly configured refresh window.

The issue body must contain:

- marker/fingerprint for deduplication;
- branch, source SHA, run URL, baseline, and delta counts;
- verbatim changed-module and contradiction evidence;
- output ownership and allowed file scope;
- exact reproduction command;
- stop conditions;
- acceptance checkboxes;
- requirement to use a draft PR and preserve human review.

When a tracker issue already exists, update it with the new run evidence or
record why the recurrence was not actionable; do not create duplicates. Close
the issue only intentionally by a maintainer or after the linked PR is merged.
The stable `agentic-developer-doc-refresh:weekly` marker identifies the task
and generated PR, so the collector excludes its own handoff from issue/PR
evidence. Each report fingerprint receives at most one issue comment. Copilot
assignment is retried on a later live run if the existing task is not assigned.
New issues include `queue/copilot`; when Copilot dispatch is enabled, the
workflow reapplies the label to a reused issue before assignment. The label
alone does not dispatch Copilot while the repository dispatcher workflow is
absent; the issue-assignee API is the operative trigger.

## Draft PR lifecycle

The coding agent:

1. checks out the exact audited revision;
2. limits edits to the owned output set and explicitly approved canonical docs;
3. links the issue and records generated versus manual content;
4. keeps all generated module evidence in review status with
   `human-review-pending`;
5. records unresolved contradictions instead of resolving by guesswork;
6. opens the PR as a **draft** against the audited target branch;
7. reports deterministic validation and unavailable validation separately.

The agent must not approve, merge, release, certify, or change the baseline on
its own.

## Human review checklist

Before the PR leaves draft:

- [ ] Source paths, symbols, and line ranges match the exact source SHA.
- [ ] Retained test, benchmark, and coverage results match the same SHA and
  stated scope.
- [ ] Registration is not described as execution.
- [ ] Each strong claim includes provenance, confidence, and evidence limits.
- [ ] Source-vs-doc contradictions follow domain authority and are not silently
  reconciled.
- [ ] Root release/security governance remains authoritative.
- [ ] Private paths and credentials are absent.
- [ ] Generated aggregate text agrees with module evidence.
- [ ] Baseline fields identify the checked-in predecessor, or explicitly record
  bootstrap with a null predecessor when no baseline exists.
- [ ] Canonical documentation corrections are explicitly reviewed.

## Manual operation

Use the repository maintenance workflow UI or the documented command for the
specific implementing tool. A manual run defaults to dry-run. Disable dry-run
only after reviewing the retained evidence and issue preview.

`force_refresh` is for baseline repair or an explicitly requested review pass.
It does not permit an unreviewed merge.

## Failure and recovery

Fail closed when:

- the branch or source SHA cannot be resolved;
- `src/`, required CMake metadata, or required retained evidence cannot be read;
- an existing baseline JSON or generated evidence schema is malformed;
- an unapproved candidate is supplied as though it were the merged approved
  baseline;
- artifact identity cannot be tied to the audited source revision;
- private content would be copied into a Community-facing report;
- links, metadata, or output schemas fail required validation.

Keep the workflow run and issue actionable. Do not emit a success-shaped
fallback. Repair the artifact, rerun with a new fingerprint, and retain the
failed run for triage.

The source-audit collection job has `contents: read`, `actions: read`,
`issues: read`, and `pull-requests: read` only. The separate dispatch job has
`issues: write` for the tracker handoff; no job receives `contents: write` or
`pull-requests: write`.

## Acceptance criteria

- [ ] One deterministic report is pinned to an exact branch and SHA.
- [ ] Source, registration, execution, coverage, acceptance, and human review
  remain separate states.
- [ ] A material delta produces at most one open tracker issue.
- [ ] The coding agent opens a draft PR; no automated approval or merge path
  exists.
- [ ] Each affected module artifact carries provenance, confidence, evidence
  limits, baseline/delta identity, and pending human review.
- [ ] Aggregate/index artifacts are derived from the module evidence rather
  than becoming parallel truth.
- [ ] Raw source, issue/PR intent, deterministic evidence, generated output,
  and human acceptance remain distinct.
- [ ] Development-status, documentation, and research routes have explicit
  owners and do not create parallel SOTs.
- [ ] Compendium, developer diary, changelog, and research updates comply with
  their existing synchronization contracts.
- [ ] Source-vs-doc contradictions are reported with domain authority and
  explicit follow-up.
- [ ] Baseline files advance only after a reviewed PR is merged.
- [ ] A missing baseline uses `bootstrap`, produces a Draft PR with
  `IMPLEMENTATION_AUDIT_CANDIDATE.json/md` in `human_review.state: pending`;
  maintainer approval metadata and the PR reference are added before canonical
  `IMPLEMENTATION_AUDIT.json` is created or updated, and it becomes the
  approved baseline only after merge.
- [ ] SOT-document drift and material research-domain evidence trigger the
  issue/draft-PR path independently of source execution drift.
- [ ] The source inventory contains tracked `src/**` and public `include/**`
  files only, records exclusions, and does not promote declarations to
  runtime/execution proof.
- [ ] `candidate_partial` and `source_present_unverified` remain distinct
  implementation states and never become README current availability or
  CHANGELOG release history without later evidence.
- [ ] Source, metadata, schema, and local-link checks pass.
- [ ] ROADMAP and `FUTURE_ENHANCEMENTS` remain desired/future state and are not
  copied into README or CHANGELOG as implemented.
- [ ] README states only branch-current availability supported by the exact
  source and applicable retained execution evidence.
- [ ] CHANGELOG entries preserve historical release trace and carry an explicit
  release or reviewed `Unreleased` boundary.
- [ ] The candidate lifecycle is recorded as
  `planned -> implemented-in-source -> verified-by-execution -> accepted ->
  released/documented`; every skipped or failed transition is visible.
