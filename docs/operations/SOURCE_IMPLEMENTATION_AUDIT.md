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

# Source-Grounded Implementation Audit Workflow

## Purpose

`.github/workflows/maintenance-source-audit.yml` runs weekly and produces a
deterministic source snapshot for the C/C++ implementation below `src/`.

The workflow compares current file-content hashes with the last approved
`audit/source/IMPLEMENTATION_AUDIT.json`. It dispatches a Copilot task only when
the combined evidence report has a material delta or `force_refresh` is enabled.
Developer documentation is not the trigger and is not used as implementation
proof.

If `audit/source/IMPLEMENTATION_AUDIT.json` is absent, the workflow enters
`bootstrap` mode. Bootstrap emits a complete exact-branch/SHA
`audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.json` and matching
`audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.md` in a Draft PR. It never
labels the missing predecessor as an approved baseline. The candidate pair
starts with `human_review.state: pending`.

An existing JSON baseline is accepted only when it identifies `develop`,
contains a full source SHA, and came from a merged reviewed PR. It must record
`human_review.state: approved`, a named reviewer, approval timestamp, approval
scope/notes, and the PR reference. Before merge, even a candidate with
maintainer-prepared approval metadata is proposal evidence; after merge into
the target branch it becomes the approved baseline.
The canonical `audit/source/IMPLEMENTATION_AUDIT.json` must not be created or
updated from generated bootstrap output until maintainer approval metadata and
the PR reference are present. Updating the candidate metadata alone does not
advance the approved baseline.

The source audit is the deterministic upstream evidence feed for the
[automated developer documentation refresh](DEVELOPER_DOC_REFRESH.md). Its
source SHA, module fingerprints, marker candidates, CMake mappings, and
test/benchmark inventory may identify affected wiki modules. The downstream
refresh must separately ingest retained test, benchmark, and coverage artifacts
before it makes an execution or coverage statement.

## Evidence Model

The scanner records:

- tracked-only source inventory from the audited checkout, including
  tracked `src/**` implementation and tracked public `include/**` headers;
- source-file content hashes and line counts;
- explicit `TODO`, `FIXME`, `STUB`, `MOCK`, and `NOT_IMPLEMENTED` candidates;
- static CMake path/basename presence;
- focused test and benchmark source inventory per module;
- changed, new, and removed source modules relative to the approved audit;
- read-only issue/PR metadata and source-of-truth inventory for downstream
  status, documentation, and research routing.

Untracked, ignored, generated, build-tree, vendored, and private paths are
excluded unless a reviewed contract explicitly admits them under a separate
scope. Public `include/**` headers establish the declaration/public-contract
shape; they do not establish runtime wiring, execution, acceptance, or
release.

Implementation state is not a single positive flag:

- `candidate_partial`: tracked source/header evidence indicates a partial or
  incomplete implementation candidate, supported by a path/symbol and the
  unresolved boundary; it is not `implemented-in-source`;
- `source_present_unverified`: tracked source/header presence is established,
  but wiring, behavior, or completeness has not been verified sufficiently for
  `implemented-in-source`;
- `implemented-in-source` requires an exact-SHA source-backed implementation
  observation that covers the stated bounded behavior.

Material drift is not limited to changed C/C++ files. It also includes
SOT-document drift in canonical root/module/audit/release/operations contracts
and research-domain evidence that changes an experiment result,
reproducibility condition, evidence limit, module influence, or ADR/research
contradiction. These triggers can create the same idempotent task path when
source execution hashes are unchanged.

Source presence, CMake registration, execution evidence, acceptance, and human
sign-off remain separate states. A missing test or marker is triaged as evidence,
not automatically declared a defect.

The collector validates CTest summary status, platform, run attempt, CMake
profile, and JUnit outcomes. Benchmark and coverage manifests bind the runner,
profile, workload, branch, SHA, and attempt to the artifact; benchmark evidence
is execution-only, not a cross-platform performance claim.

The collector excludes its own tracker issue and generated PR when their bodies
contain the stable audit marker. Issue/PR update timestamps are retained as
provenance but are omitted from semantic fingerprints, preventing comments or
assignment retries from creating false drift.

## Developer Documentation Handoff

For a material source, SOT-document, retained-evidence, or research-domain
delta, the task issue may request generated updates under:

- `ai_context/developer_llm_wiki/modules/<module>/`;
- the wiki index, module, build/test/operations, status, delta, and source
  manifest artifacts;
- dated `audit/source/**` detail and audit navigation, but never a second audit
  SOT.

Each affected module proposal carries exact branch/SHA, baseline and delta
identity, provenance, evidence states, confidence, evidence limits,
contradictions, and pending human review. A source file or registered test is
not execution evidence. Retained execution artifacts must match the audited
source SHA and documented scope.

The audit scanner may advance a finding only to `implemented-in-source`.
Retained exact-SHA test, benchmark, and coverage evidence is required for
`verified-by-execution`; a named human decision is required for `accepted`;
release/version authority and documentation publication are required for
`released/documented`.

`FUTURE_ENHANCEMENTS.md` and `ROADMAP.md` are planning inputs, not proof for
current-state presentation. A checkbox or target must never be copied into a
README as current availability or into CHANGELOG as a historical change.
Audit evidence can support a temporal contradiction and a proposed lifecycle
transition, but cannot itself promote the item to released status.

README-versus-CHANGELOG contradictions have different owners and remedies:

- A README conflict asks whether the checked-out branch currently exposes the
  capability within the cited limits. Resolve with current source, tracked
  public headers, and applicable exact-SHA execution evidence.
- A CHANGELOG conflict asks whether a reviewed user-visible change belongs to a
  historical release or approved `Unreleased` boundary. Resolve with release
  identity, merged/accepted PR state, and maintainer approval.

A historical CHANGELOG entry does not validate README availability, and a
current README statement does not repair or create release history. Report
both claims and route them to separate domain reviewers.

Source-vs-doc conflicts are recorded as downstream drift. The agent must not
silently choose the more favorable statement or rewrite a canonical module/root
document without an explicit, reviewed change.

## Agentic Delivery

When material drift exists, including bootstrap, SOT-document drift, or
research-domain evidence drift, the workflow:

1. uploads JSON, Markdown, and issue-body artifacts;
2. creates or reuses one open marker-identified task issue, adding at most one
   evidence comment per report fingerprint;
3. creates new tasks with `queue/copilot`; when Copilot dispatch is enabled, it
   reapplies that label to a reused issue and assigns Copilot through GitHub's
   issue-assignee API. The queue label is not itself a dispatch trigger while
   the repository dispatcher workflow is absent; assignment is the operative
   Copilot trigger;
4. asks Copilot to open a draft PR against `develop` and include the stable
   audit marker in the PR body.

The workflow never pushes audit changes, approves a PR, merges it, or changes a
protected branch. Existing tasks are updated rather than duplicated, and a
missing Copilot assignment is retried on a later live run.

## Human-in-the-Loop

The resulting audit is review-only until a maintainer verifies the source
citations and conflicts with module documentation. For bootstrap, the PR is
always draft with `human_review.state: pending`; the maintainer then adds the
approval state, reviewer, timestamp, scope/notes, and PR reference before
the canonical JSON may be created or updated. The merged PR makes the canonical
`audit/source/IMPLEMENTATION_AUDIT.json` the new approved baseline.

The coding agent opens a **draft PR** against the audited branch. The PR
identifies generated and human-authored content, retains `Human_Review: false`
until review, and may not merge, approve, certify, release, or update a
protected branch automatically. A merge advances both the approved source
baseline and the reviewed wiki baseline represented by that PR.

## Manual Operation

Use **Actions → Maintenance: Source Implementation Audit → Run workflow**.
Manual runs default to dry-run. Disable dry-run only after reviewing the uploaded
report. `force_refresh` creates a task even when no content delta exists and is
intended for explicit baseline repair.

## Failure and Recovery

The job fails closed if `src/` cannot be read, the Git SHA is invalid, an
existing baseline is malformed or is supplied as though it were approved, or
required evidence is malformed. A missing baseline is handled only through the
explicit bootstrap Draft-PR path.
A failed Copilot assignment leaves the issue open for manual triage and is
retried when a later live run finds the unassigned task.

The read-only scan job has `contents: read`, `actions: read`, `issues: read`,
and `pull-requests: read`. Only the issue-dispatch job has `issues: write`;
neither job receives `contents: write` or `pull-requests: write`.

## Governance Boundaries

This workflow produces implementation evidence, not formal security audit,
benchmark execution, certification, or release approval. Private source paths
and credentials must not be copied into public audit or wiki reports. Tracked
paths with an exact component named private, personal, unpublished,
confidential, credential(s), or secret(s) fail closed; source marker records
retain only file, line, and marker type, and credential-like marker lines fail
the scan. Issue/PR titles and bodies are not retained in evidence.

Canonical references:

- `DOCUMENTATION_GOVERNANCE.md`
- `AI_WIKI_INTEGRATION_PLAYBOOK.md`
- `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`
- `docs/operations/DEVELOPER_DOC_REFRESH.md`
- `audit/AUDIT.md`
- `audit/README.md`
