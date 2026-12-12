---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: true
Human_Author: "@makr-code"
---

Exact model backend not verifiable from final document text alone.

<!-- agentic-developer-doc-refresh:weekly -->

# Agentic Task: Recurring Source- and Evidence-Grounded Developer Documentation Refresh

## Objective

Implement a recurring, review-only workflow that opens a draft pull request when
the last approved audit or developer-documentation baseline drifts materially
from the current C/C++ source or retained execution evidence. The report must
be grounded primarily in the checked-out implementation under `src/`;
`include/`, `CMakeLists.txt`, `tests/`, `benchmarks/`, Doxygen output, and
retained test/benchmark/coverage artifacts may qualify source observations.

The canonical audit deliverable remains `audit/AUDIT.md`, with detailed dated
evidence under `audit/source/` and root `AUDIT.md` retained as a navigation
pointer. Generated developer documentation belongs under
`ai_context/developer_llm_wiki/` and is downstream context, not audit SOT.

The target topology is:

```text
raw sources (source, tests/benchmarks/coverage, ai_working, issues/PRs)
    -> normalized evidence and drift
        -> (1) Development status
              audit, governance/runbooks, developer diaries, changelog,
              issues and PRs
        -> (2) Documentation
              Doxygen/API reference, docs, and compendium
        -> (3) Research outputs
              experiments, drafts, ADR proposals, influence maps
```

This is the appropriate AI-development design only with deterministic
collection, exact-revision binding, one shared drift bundle, explicit output
routing, and a human review boundary. The AI agent must not treat raw
statements or generated downstream text as new authority.

## Mandatory Temporal/SOT Contract

Time scope is part of the source-of-truth decision:

| Artifact | Contract |
|---|---|
| `FUTURE_ENHANCEMENTS.md` | Desired/future target state; ideas and constraints, never current availability |
| `ROADMAP.md` | Desired/future planning state; checkboxes, targets, and milestones are intent, not implementation proof |
| `README.md` | Current/actual availability for the checked-out branch, bounded by exact source and applicable retained execution evidence |
| `CHANGELOG.md` | Historical release record; an entry requires an actual release boundary, or an explicitly reviewed `Unreleased` candidate |
| Audit/evidence results | Exact-revision observations that determine whether a lifecycle transition is justified |

README and CHANGELOG remain distinct. README answers what is currently
available in a branch. CHANGELOG answers which reviewed user-visible change
belonged to which release. A historical changelog entry does not prove current
availability; a current README capability does not retroactively create a
release record.

Required transition:

```text
planned
  -> implemented-in-source
  -> verified-by-execution
  -> accepted
  -> released/documented
```

Required transition evidence:

- `planned`: roadmap/future item, issue, or accepted design intent;
- `implemented-in-source`: exact source SHA plus path/symbol and relevant
  registration evidence;
- `verified-by-execution`: retained exact-SHA test, benchmark, and/or coverage
  result supporting the stated scope and recording platform/profile/workload
  limits;
- `accepted`: named human owner records that acceptance criteria, citations,
  contradictions, and evidence limits are satisfied;
- `released/documented`: authorized release/version boundary plus human
  release/documentation approval.

The agent must never copy a roadmap checkbox or target into README or CHANGELOG
as implemented. Source presence alone may update an audit observation to
`implemented-in-source` but cannot admit behavioral current availability.
README claims require source plus the applicable exact-SHA execution evidence.
CHANGELOG requires acceptance and an explicit release boundary. A reviewed
`Unreleased` item must remain explicitly pending release and cannot be treated
as shipped. Audit evidence may propose a transition; it cannot perform the
human acceptance or release/documentation step.

## Agentic Operating Model

```mermaid
flowchart LR
    A[Weekly/manual trigger] --> B[Deterministic source scanner]
    B --> C[Machine-readable evidence manifest]
    C --> D[Idempotent task issue]
    D --> E[Copilot Coding Agent]
    E --> F[Draft audit PR]
    F --> G[Deterministic validation]
    G --> H[Human review and merge]
```

The deterministic layer owns source collection and drift facts. The coding agent owns synthesis
and documentation updates, but must not invent facts, replace failed execution
with assumed success, or promote source presence to release readiness.

## Technical Pipeline Plan — Combined Evidence

1. `tools/ci/source_implementation_audit.py` remains the deterministic source
   scanner and emits the schema-versioned combined manifest.
2. `tools/ci/developer_documentation_evidence.py` queries completed `develop`
   runs for `build-mainline.yml` and `coverage-report-nightly.yml`.
3. The evidence collector selects the latest completed run and records exact
   run, attempt, SHA, branch, conclusion, artifact ID/name/expiry, file paths,
   and file SHA-256 values.
4. Test evidence is accepted only from exact-SHA
   `ctest-evidence-linux-${SHA}-${RUN_ID}` and
   `ctest-evidence-windows-${SHA}-${RUN_ID}` artifacts, whose summary must
   match platform, run attempt, target scope, CMake profile, and JUnit outcomes.
5. Benchmark evidence is accepted only from the exact-SHA Mainline run's
   `benchmark-results-${RUN_ID}-${RUN_ATTEMPT}` manifest and listed Google
   Benchmark JSON files. The manifest binds repository, branch, runner,
   configure profile, filter, format, binaries, and case names; results support
   execution claims only, not cross-platform performance claims.
6. Coverage evidence is accepted only from the exact-SHA
   `coverage-report-${RUN_ID}` artifact and its run manifest, coverage JSON,
   LCOV, delta, and test-quality inventory. The manifest records runner,
   CMake profile, target scope, and executed test lanes.
7. Each domain has one explicit state: `pass`, `fail`, `unavailable`, or
   `stale`. `stale` and `unavailable` evidence is never eligible for a
   positive documentation claim.
8. Malformed API responses, provenance, JSON, JUnit, benchmark rows, LCOV, ZIP
   paths, SHA values, or artifact contracts fail closed. A genuinely absent or
   expired artifact, or a retained artifact predating the required execution
   manifest, is represented as `unavailable`; a failed exact-SHA producer is
   `fail`; mismatched-SHA evidence is `stale`.
9. A missing `audit/source/IMPLEMENTATION_AUDIT.json` selects `bootstrap`,
   not approved-baseline-free success. Bootstrap creates a full exact-SHA
   `audit/source/IMPLEMENTATION_AUDIT_CANDIDATE.json` and matching `.md`
   with `human_review.state: pending` in a Draft PR. The canonical
   `audit/source/IMPLEMENTATION_AUDIT.json` is not created or updated by the
   generated pending step. A maintainer adds approval metadata and the PR
   reference before canonical creation/update; only the merged target-branch
   file is the approved baseline.
10. Material drift is the union of source, CTest, benchmark, coverage,
    SOT-document, and material research-domain evidence drift. A stable
    semantic/provenance fingerprint prevents duplicate tasks. SOT drift must
    trigger review independently of source changes; research evidence is
    material when it changes a retained result, reproducibility condition,
    evidence limit, implementation-influence mapping, or contradiction record.
11. Source and Actions-artifact collection use `contents: read` and
    `actions: read`; read-only issue/PR metadata collection additionally uses
    `issues: read` and `pull-requests: read`. The dispatch job alone receives
    `issues: write`; no job receives `contents: write` or
    `pull-requests: write`.
12. The task issue contains verbatim status and provenance, changed domains,
    suppression reasons, reproduction commands, acceptance criteria, and stop
    conditions. Copilot is assigned through the authoritative assignee path
    and is required to open a draft PR against `develop`. A report-fingerprint
    marker makes evidence comments idempotent and suppresses task/PR
    self-feedback; missing assignment is retried on a later live run.
13. The workflow never approves, merges, promotes, or updates a protected
    branch. Manual dispatch defaults to dry-run and still uploads evidence.

Focused verification is split between scanner/manifest tests, retained-evidence
normalizer tests, and workflow regression tests. The developer wiki remains
operational context; root governance and audit SOT retain precedence.

### Evidence Topology

```mermaid
flowchart LR
    R1[Current C/C++ source] --> E[Deterministic evidence layer]
    R2[Retained test benchmark coverage results] --> E
    R3[ai_working read-only inventory] --> E
    R4[Issue and PR metadata] --> E
    S[Canonical SOT snapshots] --> E
    E --> D1[Development status\n audit governance runbook diaries changelog issues PRs]
    E --> D2[Documentation\n Doxygen docs compendium aggregate]
    E --> D3[Research\n research/]
    E --> M[Schema manifest and delta]
    M --> I[Idempotent task issue]
    I --> P[Copilot draft PR]
    P --> H[Human review]
```

- Raw inputs are read-only in the workflow. The implementation never rewrites
  source, retained Actions artifacts, `ai_working/`, issues, or PRs as part of
  collection.
- `ai_working/` is hashed as historical raw evidence and is explicitly not
  treated as canonical SOT.
- Issue and PR normalization keeps public metadata, state, labels, milestone,
  timestamps, URL, and PR head/base SHA/ref; it is separate from Actions
  execution evidence and is limited to the 100 most recently updated records
  of each type.
- The deterministic layer inventories canonical SOT targets and compares
  current file hashes to the approved baseline. It emits additions, removals,
  and changed paths; semantic contradictions remain reportable review items
  and are never silently resolved.
- The downstream delta routes raw changes into three bounded domains:
  development status, documentation, and research. Doxygen, `docs/`, and the
  compendium are aggregate downstream documentation surfaces, not independent
  implementation evidence.
- Every proposed update remains in the combined JSON/Markdown task packet and
  draft PR handoff until a maintainer reviews and merges it.
- The temporal contract is mandatory and ordered: `planned` ->
  `implemented-in-source` -> `verified-by-execution` -> `accepted` ->
  `released/documented`.
- `FUTURE_ENHANCEMENTS.md` and `ROADMAP.md` are planned/target inputs only.
  Their claims are expectations and produce target deltas, never an
  implementation or release classification.
- `README.md` represents branch-current actual availability; `CHANGELOG.md`
  represents historical release trace. README updates require exact-SHA
  source and applicable retained execution evidence. CHANGELOG updates
  additionally require acceptance and an explicit release boundary. Otherwise
  the delta remains planned, evidence-limited, or blocked.
- README/CHANGELOG contradictions are routed separately: README conflicts ask
  whether the checked-out branch currently exposes a capability and use
  source/header plus applicable execution evidence; CHANGELOG conflicts ask
  whether a reviewed user-visible change belongs to a historical release or
  approved `Unreleased` boundary and use release/accepted-PR evidence. Neither
  artifact can validate the other.
- The issue/Copilot handoff repeats this temporal contract and forbids
  roadmap-derived "implemented", "production ready", "accepted", or "released"
  wording.

## Required Architecture

1. Scanner and report model
   - Add a dependency-light tool under `tools/ci/`.
   - Check out `develop` at an exact commit and pin the report to that SHA.
   - Inventory all top-level `src/<module>/` directories and C/C++ files.
   - Use a tracked-only inventory: tracked `src/**` implementation and tracked
     public `include/**` headers are in scope. Exclude untracked, ignored,
     generated, build-tree, vendored, and private paths unless separately
     admitted by a reviewed contract. Public headers establish API declaration
     shape, not runtime wiring or execution.
   - Record deterministic per-module metrics:
     - source file count, implementation line count, and header/source ratios;
     - marker locations for `TODO`, `FIXME`, `STUB`, `MOCK`, `NOT_IMPLEMENTED`,
       and equivalent explicit non-production markers;
     - obvious empty or unimplemented function bodies as `candidate` findings;
     - CMake source registration and target presence where statically verifiable;
     - mapped focused test and benchmark source registration;
     - provider/consumer wiring anchors that can be followed in source;
     - content-hash differences from the previous machine-readable audit snapshot.
   - Emit a schema-versioned JSON manifest and a Markdown evidence bundle.
   - Every assertion in generated Markdown must link to at least one path and line
     range, symbol, scanner rule, or retained test/build artifact.
   - Match retained test, benchmark, and coverage artifacts to the exact
     audited SHA, branch, target, profile, platform, and workload. Missing or
     mismatched execution evidence is unavailable/stale, never a pass.
   - Record `lifecycle_before`, `lifecycle_after`, attempted/skipped
     transitions, transition evidence, README eligibility, and CHANGELOG
     release eligibility for each material claim.
   - Detect roadmap/future-to-current temporal contradictions. Retain the
     planning citation and current-state/release citation; never promote text
     merely because wording matches.
   - Classify `ai_working/**`, issues, and PRs as evidence/history or
     intent/decision context, not implementation proof. Open work is proposed;
     merged code is still checked against the exact source; review comments do
     not override SOT.
   - If the approved baseline is absent, emit `baseline_mode: bootstrap`,
     `previous_fingerprint: null`, a complete tracked current inventory, and
     `human_review.state: pending` in
     `IMPLEMENTATION_AUDIT_CANDIDATE.json/md`; never synthesize a previous
     baseline or write the canonical JSON while pending.
   - Treat canonical SOT-document changes and material retained research
     evidence as independent task triggers.

2. Evidence states
   - Classify each capability separately as:
     - `implemented-in-source`;
     - `candidate_partial` — partial/incomplete tracked evidence with a named
       unresolved boundary;
     - `source_present_unverified` — tracked source/header presence without
       sufficient verification to classify bounded behavior;
     - `not-found`;
     - `executed-pass`;
     - `executed-fail`;
     - `execution-unavailable`.
   - Never collapse these states into a single "production ready" label.
   - Do not convert roadmap checkboxes, marker absence, or source presence into
     release, security, performance, or GA claims.
   - Keep `implementation`, `build registration`, `execution`, `coverage`,
     `acceptance`, and `human sign-off` as independent dimensions.

3. Canonical documentation output
   - Update only the current-status sections and links in `audit/AUDIT.md`.
   - Add one dated machine-readable and human-readable detail report under
     `audit/source/`.
   - Include per-module detail with:
     - scope and source revision;
     - implemented runtime paths and integration boundaries;
     - source gaps and marker candidates;
     - CMake/test/benchmark mapping;
     - contradicting or stale documentation claims;
     - evidence limits and confidence;
     - follow-up actions with stable IDs.
   - Update `audit/README.md` only to point to the latest generated snapshot.
   - Preserve `AUDIT.md` as an SOT navigation file; do not duplicate the report.
   - For affected modules, propose:
     `ai_context/developer_llm_wiki/modules/<module>/module_summary.md`,
     `module_evidence.json`, `module_gap_report.md`, and
     `doxygen_evidence.json`.
   - Refresh the wiki aggregates only from those module records:
     `INDEX.md`, `MODULES_AND_APIS.md`, `BUILD_TEST_CI_AND_OPERATIONS.md`,
     `SOURCE_MANIFEST.json`, `WIKI_STATUS.json`, and `WIKI_DELTA_REPORT.md`.
   - Every module record includes exact branch/SHA, baseline/delta identity,
     provenance, evidence states, confidence, evidence limits, contradictions,
     output routes, and pending human review. The exact contract is
     `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`.
   - Route the same evidence bundle into three explicit consumers:
     development status, documentation, and research.
   - Development-status routing includes audit/runbooks and diary, changelog,
     issue, and PR proposals. Reuse existing synchronizers; do not create a
     parallel diary or generic issue scanner.
   - Documentation routing includes Doxygen/API references, docs, the existing
     compendium mapping/sync process, and the developer wiki. It may not make
     generated pages mutually authoritative.
   - Research routing may create experiment traceability, influence mappings,
     active drafts, or ADR proposals. It may not promote drafts, infer causal
     or statistical conclusions, or change publication/acceptance state.

4. Scheduled orchestration
   - Add `.github/workflows/maintenance-source-audit.yml`.
   - Triggers: weekly schedule and `workflow_dispatch`.
   - Inputs: `target_branch`, `dry_run`, `force_refresh`, and
     `copilot_dispatch_enabled`.
   - Default branch is `develop`.
   - Use job-level least-privilege permissions.
   - Artifact generation uses read-only `contents`, `actions`, `issues`, and
     `pull-requests` permissions; issue delegation alone receives
     `issues: write`.
   - Use a stable concurrency group and a marker-based idempotent tracker issue.
   - A dry run must upload the evidence and preview the task body without
     changing labels, assignments, issues, or pull requests.
   - If no material source, SOT-document, retained-evidence, or research-domain
     delta exists and `force_refresh=false`, update only the run summary and
     do not create another agent task.

5. Copilot handoff
   - The tracker issue must contain verbatim evidence, source SHA, branch, run
     URL, report paths, scanner version, delta summary, reproduction command,
     retained evidence locators, explicit exclusions, confidence/evidence
     limits, source-vs-doc contradictions, owned output files, and acceptance
     checkboxes.
   - Label the task `queue/copilot`, the repository's real Copilot dispatch
     label. Assignment remains authoritative and the workflow retries a
     missing assignment on a later live run.
   - Delegate through the repository-supported authoritative assignment
     mechanism; a bot `@copilot` comment alone is not sufficient.
   - The agent must open a **draft** PR against `develop`.
   - The PR must use the repository PR template, link the tracker issue, and
     identify generated versus human-reviewed content.
   - Generated wiki content starts with `Human_Review: false` or
     `human-review-pending`; baseline fields remain proposals until merge.
   - Bootstrap PRs remain draft while generated review metadata is pending. A
     maintainer must record approval state, reviewer, timestamp, scope/notes,
     and PR reference before the canonical JSON may be created or updated from
     the candidate. The merged canonical file, not the unmerged candidate,
     becomes the approved baseline.
   - The issue/PR packet identifies whether proposed text changes planning,
     current availability, or release history and names the human authority for
     every `accepted` or `released/documented` transition.
   - No workflow may merge, approve, promote, or release the PR automatically.

6. Verification and guardrails
   - Add focused Python tests for scanner inventory, marker line extraction,
     CMake mapping, manifest determinism, delta suppression, and malformed/missing
     source handling.
   - Add workflow regression tests for schedule/manual inputs, dry-run isolation,
     permissions, idempotency, branch pinning, and absence of auto-merge.
   - Fail closed on missing checkout SHA, unreadable source roots, schema failure,
     or unavailable required evidence. Never emit a success-shaped fallback.
   - Validate generated Markdown with the metadata gate and link checker.
   - Keep confidential/private plugin paths out of Community-facing reports.
   - State that source-derived reports are implementation evidence, not formal
     security audit, certification, or release approval.
   - Fail closed on private unpublished research, sensitive issue/PR data, or
     external content without provenance/licensing review.
   - Changelog proposals must be exact and user-visible and remain subject to
     release-maintainer review; they must not close a release gate.
   - README and CHANGELOG updates are separate routes and must not share a
     single inferred temporal state.

## Evidence Rules

Priority for each claim:

1. checked-out C++ code and public headers;
2. CMake and statically mapped test/benchmark registration;
3. retained build/test/benchmark artifacts and workflow evidence;
4. module-local `src/<module>/{README,ARCHITECTURE,ROADMAP}.md`;
5. root governance and release SOT for context, not implementation proof.

Developer documentation is evaluated only after source evidence and is treated
as a downstream contradiction indicator, never as implementation proof.
Conflicts must be reported explicitly. The agent must not silently reconcile
documentation with code by choosing the more positive claim.

Apply authority by claim domain: source for bounded implementation behavior,
retained artifacts for bounded execution, root governance for release
posture, and `audit/**` for accepted audit status. If ownership is ambiguous,
create a blocking docs issue instead of guessing.

## Acceptance Criteria

- [ ] A weekly/manual source-audit scanner produces deterministic JSON plus
  Markdown for an exact `develop` SHA.
- [ ] Every module result is derived from `src/` and clearly distinguishes
  implementation, registration, execution, acceptance, and sign-off.
- [ ] `audit/AUDIT.md` is refreshed as the canonical summary; dated details are
  stored under `audit/source/`; root `AUDIT.md` remains a pointer.
- [ ] Affected developer-wiki module and aggregate artifacts are refreshed
  only from source plus retained evidence and explicitly identify pending
  human review.
- [ ] `SOURCE_MANIFEST.json` and `WIKI_STATUS.json` remain inventory/health
  artifacts and are not treated as implementation or execution proof.
- [ ] Marker hits and empty-body candidates are verified at symbol/line level and
  exposed as candidates rather than automatically labeled defects.
- [ ] Scheduled runs deduplicate tasks and support a non-writing dry run.
- [ ] The workflow creates one idempotent Copilot task with verbatim evidence and
  the exact reproduction command.
- [ ] Copilot opens a draft PR against `develop`; no code path auto-merges or
  updates a protected branch directly.
- [ ] Unit/workflow tests pass for determinism, parsing, delta detection,
  idempotency, permissions, and dry-run behavior.
- [ ] Metadata, links, and documentation SOT consistency checks pass.
- [ ] Generated reports carry AI provenance and explicitly record human review
  as pending until a maintainer completes it.
- [ ] Every module result includes provenance, confidence, evidence limits,
  baseline/delta identity, and separate source/registration/execution/coverage
  states.
- [ ] Source-vs-doc contradictions are reported with domain authority; no
  canonical document is silently rewritten.
- [ ] The checked-in developer-doc and source-audit baselines advance only
  after the reviewed draft PR is merged.
- [ ] Bootstrap produces a complete pending-review Draft PR when the audit
  baseline is absent using `IMPLEMENTATION_AUDIT_CANDIDATE.json/md`;
  maintainer approval metadata and PR reference are present before canonical
  `IMPLEMENTATION_AUDIT.json` is created/updated; only the merged canonical
  file becomes the approved baseline.
- [ ] `ai_working/`, SOT, `docs/`, and `research/` inventories are tracked-only,
  ignore local/untracked/submodule files, and include public `include/**`
  headers in the source module map without treating declarations as
  runtime/execution proof.
- [ ] Claim-scoped candidates distinguish README current availability from
  CHANGELOG historical release; roadmap/future content remains planned target
  state and never advances implementation state.
- [ ] `candidate_partial` and `source_present_unverified` are distinct from
  `implemented-in-source` and from each other.
- [ ] SOT-document drift and material research-domain evidence independently
  satisfy the material-trigger condition.
- [ ] One evidence/drift bundle routes explicitly to development status,
  documentation, and research outputs without creating parallel SOTs.
- [ ] ROADMAP/FUTURE targets cannot be copied into current-state docs as
  implemented.
- [ ] Every material claim records
  `planned -> implemented-in-source -> verified-by-execution -> accepted ->
  released/documented`, with evidence for each transition.
- [ ] README current availability and CHANGELOG historical release trace are
  evaluated and approved independently.
- [ ] Issue/PR state and `ai_working/**` history are not mistaken for
  implementation or current release status.
- [ ] Compendium and developer-diary updates use their existing ownership and
  synchronization contracts.
- [ ] Research output remains draft/reproducibility material until separate
  human acceptance; no publication or ADR status is automated.
- [ ] Operational setup, permissions, retention, failure modes, and recovery are
  documented in `docs/operations/`.

## Suggested File Scope

- `tools/ci/source_implementation_audit.py`
- `tools/tests/test_source_implementation_audit.py`
- `.github/workflows/maintenance-source-audit.yml`
- `tests/test_source_audit_workflow.py` or repository-standard equivalent
- `audit/AUDIT.md`
- `audit/README.md`
- `audit/source/IMPLEMENTATION_AUDIT_YYYY-MM-DD.md`
- `audit/source/IMPLEMENTATION_AUDIT_YYYY-MM-DD.json`
- `docs/operations/SOURCE_IMPLEMENTATION_AUDIT.md`
- `docs/operations/DEVELOPER_DOC_REFRESH.md`
- `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`
- `ai_context/developer_llm_wiki/modules/<module>/{module_summary.md,module_evidence.json,module_gap_report.md,doxygen_evidence.json}`

## Required Reading

Before implementation, read:

- `AI_WIKI_INTEGRATION_PLAYBOOK.md`
- `DOCUMENTATION_GOVERNANCE.md`
- `audit/AUDIT.md`
- `audit/README.md`
- `ai_context/developer_llm_wiki/INDEX.md`
- `ai_context/developer_llm_wiki/MODULES_AND_APIS.md`
- `ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md`
- `docs/operations/DEVELOPER_DOC_REFRESH.md`
- `ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md`
- `.github/AUTOMATED_ISSUES_AND_PRS.md`
- `.github/copilot-dispatcher.md`
- existing `maintenance-*` workflows and their regression tests.

## Stop Conditions

Stop and ask for maintainer guidance when:

- Copilot Coding Agent assignment is unavailable and no approved fallback is
  documented;
- canonical report ownership conflicts with `DOCUMENTATION_GOVERNANCE.md`;
- the scanner cannot distinguish a marker or empty body from intentional
  behavior without source evidence;
- a report would expose private implementation or credentials;
- a release/security claim lacks retained execution evidence.

## Validation Commands for the Implementing Agent

The implementing agent must discover the exact repository-standard commands and
then report each command with its result. At minimum, run:

- focused scanner unit tests;
- workflow regression tests for the new workflow;
- `scripts/link-check.py` on changed audit/operation documents;
- `tests/test_doc_metadata_gate.py` or its canonical equivalent;
- the workflow YAML guardrail/lint command used by this repository.

## Out of Scope

- Fully automated merge or release approval.
- LLM-generated claims without deterministic evidence.
- Reclassification of historical audit findings.
- Editing module roadmaps merely to make the generated report look more positive.
- Editing root/module canonical documents merely to make the generated wiki
  agree.
- Treating source scans as penetration testing, certification, benchmark
  execution, or production acceptance.
