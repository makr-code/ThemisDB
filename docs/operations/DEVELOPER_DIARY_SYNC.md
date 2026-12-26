---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-25"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Developer Diary and Issue Synchronization

This runbook describes `.github/workflows/maintenance-developer-diaries.yml`,
`scripts/developer_diary_sync.py`, and the generated backlogs
`src/ROADMAP.md`, `src/FUTURE_ENHANCEMENTS.md`, and
`src/DEVELOPER_DIARIES.md`. These source-backed aggregates do not replace
module-owned documentation.

## Existing mechanisms and chosen boundary

- `src/ROADMAP.md` consolidates explicit state from `src/*/ROADMAP.md`.
- `src/FUTURE_ENHANCEMENTS.md` consolidates explicit state from
  `src/*/FUTURE_ENHANCEMENTS.md`.
- `src/DEVELOPER_DIARIES.md` is the cross-document, deduplicated task index.
  The scanner prefers the module-local copy and retains all source locations
  when an identical task appears more than once.
- `scripts/sync_soll_ist_gaps.py` and
  `.github/workflows/maintenance-soll-ist-gap-issues.yml` consume documentation
  compliance reports and verified gap-scanner JSON. They are different
  contracts, so this workflow does not duplicate or silently replace them.
- `.github/workflows/maintenance-issues.yml` handles GS3 and security triage
  through the status/issue action; it does not scan module Markdown tasks.
- `.github/workflows/maintenance-ai-working.yml` compacts and archives working
  artifacts and refreshes the developer LLM wiki. Per
  `DOCUMENTATION_GOVERNANCE.md`, `ai_working/` is historical evidence unless
  promoted; neither it nor the wiki is treated as a module-task source.

The workflow therefore scans module-owned Markdown and creates three reviewable
derived aggregates. It does not rewrite module documents, infer implementation
completion, or modify the existing documentation-compliance and security
triage workflows. Historical reports and specialized cross-module analyses
outside these three managed outputs are not overwritten.

Open source tasks are converted into compact work packages before issue
synchronization. A Copilot-ready source checkbox becomes its own issue with one
acceptance criterion, so the coding agent never receives a multi-wave bundle.
Tasks requiring human scoping are grouped deterministically by module, source
document, and the first two section headings; a human-scoped package contains at
most 20 checkbox tasks and is never admitted to the Copilot queue. Larger human
sections are split into stable numbered parts. Existing issues referenced
directly by a source remain individual links and are not merged into packages.
The issue body lists every source path/line and turns each task into a reviewable
acceptance item, while omitting unrelated tasks from the same module.
Checkboxes are reserved for these source-task acceptance items. Validation and
explanatory text uses ordinary bullets; Markdown task markers embedded in source
text are escaped so GitHub and Copilot count only real deliverable tasks.

## Inventory and supported source format

`developer_diary_sync.py` recursively inventories `src/` module directories,
then parses Markdown checkbox items outside code fences, HTML comments, tables,
blockquotes, and example/template sections. Supported task-source filenames
are:

- `ROADMAP.md`, `FUTURE_ENHANCEMENTS.md`, `MODULE_GAPS.md`
- `MODULE_GAPS_*.md`, `TODO_*.md`, `TASKS_*.md`
- `TASKS.md`, `DEVELOPMENT_LOG.md`

Checkbox states `[ ]`, `[~]`, `[!]`, `[?]`, `[I]`, `[P]`, and `[x]` are
recognized. Only open tasks are issue candidates; completed, uncertain,
blocked, and already-linked entries are not converted into new issues.
Priority is taken only from explicit `Priority:` / `Severity:` text or a
matching priority/risk heading. Unspecified tasks remain unranked. Every
extracted task includes its source path and line, normalized stable source key,
status, priority, and any explicit issue references. Identical root/module
entries are merged while retaining both source locations.

Files outside the allowlist are inventoried as Markdown but not interpreted.
HTML, YAML, JSON, source code, issue comments, historical
`DEVELOPMENT_STATUS*` / `STATUS.md` reports, and Markdown not matching the
filename allowlist are not task sources. The parser does not claim that a
checkbox is current merely because it is syntactically valid; maintainers
should resolve stale or ambiguous source entries in the owning module roadmap.

The first local preview on 2026-12-01 found 75 module directories, 1,678
Markdown files, 234 supported task-source files, and 3,549 extracted entries:
2,871 open, 576 in progress, 97 uncertain/blocked, and 11 issue/PR-linked.
These are a dated scan result, not a health or completion claim. The generated
index shows up to three explicit open/in-progress entries per module; the full
JSON artifact retains the bounded complete scan. After the read-only issue
preview, the generated region includes issue match/status evidence only for
candidates actually checked; omitted candidates are labelled as unevaluated
rather than being assigned an issue state.

## Copilot issue proposals

Copilot is optional and is invoked through the documented Copilot CLI in
GitHub Actions, not through a self-hosted model or the separate GitHub Agentic
Workflows (`gh aw`) framework. The deterministic scanner embeds at most 20
source-keyed task records plus bounded source snippets and existing relative
file paths into the prompt. The Copilot CLI has no available tools and cannot
use shell, edit, network, MCP, custom instructions, or repository execution.
Repository text remains untrusted data
and cannot grant tools or alter workflow permissions.

Copilot returns bounded JSON containing module summaries and one proposal per
selected source key. A proposal has a title, observable outcome, exact affected
files, non-goals, acceptance criteria, validation, external blockers and split
recommendations. The parser rejects malformed, omitted, duplicated, invented,
unreferenced or non-existent-path proposals as a unit. Invalid output is never
used to create or update an issue.

To enable the integration, set repository variable
`DEVELOPER_DIARY_COPILOT_ENABLED` to `true` and ensure the organization allows
Copilot CLI requests billed to the organization. The job uses the built-in
workflow token and needs the `copilot-requests: write` permission; no Copilot
secret is required. If the variable is absent/false, policy denies use, the
CLI fails, or the response is invalid, the run and generated report state
`not_configured`, `failed`, or `invalid_output` rather than claiming successful
AI analysis. The deterministic preview remains available in all cases.

The current job uses the pinned npm package `@github/copilot@1.0.117`. Updating
that version requires checking the package advisory database and verifying the
CLI’s read-only tool restriction and output contract again.

## Issue preview and synchronization

Manual dispatch defaults to no issue writes and no documentation PR. Issue
preview reads managed issues bearing `queue/roadmap-copilot`,
`status:needs-review`, or `status:needs-info`, then reports only the first 50
candidates in explicit
priority/source order plus the omitted-candidate count. It
checks explicit source issue references first, then matches the stable
synchronizer marker locally, and performs a targeted exact-title search only
before creating a new issue. Ambiguous or
unmanaged matches are reported as conflicts, not rewritten or duplicated. All
later candidates and new-issue-limit omissions appear in the result artifact
and step summary.

To enable writes:

1. Review at least one `issue-preview` artifact and its conflicts.
2. Set repository variable `DEVELOPER_DIARY_ISSUE_SYNC_ENABLED` to `true`.
3. For scheduled writes, set `DEVELOPER_DIARY_MAX_NEW_ISSUES` to a value from
   `0` through `10`. The workflow can create a bounded batch of up to ten new
   issues per run; the default when the variable is absent is `0` so scheduled
   writes remain explicitly opt-in.
4. For a manual run, explicitly check `sync_issues`; select a new-issue limit
   from 0 through 10. The manual checkbox remains false by default.

GitHub issue inspection found the earlier source/documentation audit (#2623)
already closed by merged PR #3451, and the roadmap-status-drift issue (#7793)
closed by merged PR #8024. Historical development-status issues #5654 and
#5617 are also closed. This recurring scanner does not recreate those audits.
Existing `documentation`, `quality`, module, priority, and status labels are
left untouched; exact references, managed markers, and exact-title conflicts
are checked per source point, and unrelated issues are never rewritten.

New issues include a stable source-key marker and generated managed block.
Every new issue receives the repository labels `type:enhancement`,
`status:open`, and `automation`. A valid Copilot proposal that is ready for
implementation is created with `status:needs-review`, not the coding-queue
label. A maintainer must review the affected files, acceptance criteria,
validation and external-blocker statements, then explicitly replace
`status:needs-review` with `queue/roadmap-copilot`. Existing human-approved
queue labels are preserved by later synchronization. Split-required or
externally blocked proposals receive `status:needs-info`.

Packets without an accepted proposal receive the previous deterministic
classification only when Copilot issue refinement is not configured. If
Copilot refinement is enabled but output is failed, invalid, empty, or omitted
for a candidate, the candidate fails closed to human scoping rather than
entering the coding queue. Packets with explicit historical, research,
gap-analysis, investigation, decision, approval, or representative-hardware
and named-topology/release-policy blockers receive `status:needs-info` and are
not admitted to the coding queue. Specification and evidence verbs such as
`publish`, `record`, `establish`, `specify`, and `define` are also treated as
human-scoping work; a Copilot coding issue must request a concrete production
change with a code/test deliverable. The checkbox text itself must contain an
implementation verb such as `add`, `implement`, `fix`, `verify`, `test`, or
`harden`; section titles and noun-only roadmap labels are not executable tasks.
Other deterministic packets receive `queue/roadmap-copilot` only in the
non-refined mode. The synchronizer adds the matching `area:<module>` and explicit
`priority:<level>` labels when those labels exist in the repository. A task
with exactly one active milestone named in its text is assigned to that
milestone; all other tasks use the `Backlog` milestone. Missing required labels
or the required fallback milestone fail the run visibly rather than creating an
incomplete issue.

When a managed issue is updated, only that generated block and missing managed
metadata are reconciled. Human-authored labels and an existing milestone are
preserved; titles, comments, and all body text outside the managed markers are
not changed. Assignees, Projects, and parent/child relationships are not set by
this source scan because there is no trustworthy source-backed owner or
relationship in the roadmap checkbox. Copilot assignment remains a separate
queue operation. Existing issues explicitly referenced by a source are linked
only; closed issues are not reopened. The workflow never closes or reopens
issues. A complete source scan and successful GitHub API access are required
before synchronization.

## Serialized Copilot delivery queue

`.github/workflows/maintenance-copilot-roadmap-queue.yml` consumes issues marked
with `queue/roadmap-copilot`. It reconciles twice daily and reacts immediately
when a Copilot coding PR reaches ready-for-review or closes. PR-event runs are
restricted to the coding-agent suffix and a `Fixes #` issue reference. The
queue can have at most one active issue:
the highest-priority waiting issue is submitted to the native Copilot coding
task endpoint
(`critical`, `high`, `medium`, `low`, then unprioritized; oldest first on ties),
and the workflow waits for its Draft PR.
Before delegation, every candidate must be authored by the repository owner or
by `github-actions[bot]` (reported by current `gh` as `app/github-actions`). A
foreign author carrying the queue label and a copied
source marker is treated as an untrusted queue issue and fails the
reconciliation visibly; it is never assigned to Copilot.
Dispatch passes the full source issue, base branch `develop`, and an explicit
`Fixes #<issue>` link to `gh agent-task create`, using the repository custom
agent `themisdb-roadmap-implementer`. The custom agent is restricted to the
read, search, edit, and execute tools and treats plan-only or zero-file tasks as
incomplete. Broad `harden` roadmap items require human scoping before queue
admission. The queue adds active-state
labels only after the agent command succeeds and returns task evidence. The
previous slot is released when its PR becomes ready for review; the completed
issue then carries both `status/ready-to-merge` and `status:needs-review` while
the PR remains unmerged and human-gated. A closed, unmerged PR instead enters
the `needs-info` human intervention state.

Issue creation and PR concurrency are intentionally independent: a scheduled
scan may create several backlog items, while this queue still admits exactly one
active Copilot coding task at a time. Additional `queue/roadmap-copilot` issues
remain waiting until the active Draft PR reaches ready-for-review. At that
point the agent slot is released, the issue leaves the active queue label, gets
the explicit merge-ready and human-review labels, and the next priority
candidate is assigned in the same queue run. The PR remains human-gated through
review and merge; the queue never invokes a merge operation.

Every Copilot-ready issue and Copilot PR uses the same compact task packet contract:
`Objective`, `Research`, `Plan`, `TODOs`, `Execution`, `Scope`, `Acceptance`,
`Validation`, and `Risks`. The issue keeps the detailed source/checklist
evidence; the PR preserves the repository PR template and adds a
`## Copilot Task Summary` block with those fields. The
queue does not mark a Draft PR ready until that block is present. If the agent
records the same required fields in a Copilot-authored PR comment because its
editing interface is unavailable, the queue materializes that comment into the
PR body. If neither location contains the contract, the queue posts one
SHA-keyed `DERIVED WORK ORDER` to the existing PR; it reuses the branch and
never creates a second PR or asks the agent to re-plan completed work. The
steering comment is posted through the maintainer OAuth identity, because
GitHub Copilot responds only to `@copilot` comments authored by users with
repository write access; the workflow token's `github-actions[bot]` comment is
not a reliable steering surface. Truncated initial prompts remain linkable
through the canonical `PRIMARY TASK — COMPLETE ISSUE #<n>` and source issue
URL markers.
Completion is derived from the PR, never from the Coding Agent task status.
The queue additionally requires a non-empty changed-file set, completed TODO
checkboxes, actionable Research/Plan/Execution fields, and every configured
workflow family before a non-Draft PR can release the slot. This prevents an
agent from reporting a completed task while the implementation or checks remain
incomplete. If a Copilot task marks a PR Ready for review before that contract
is complete, the queue returns it to Draft and posts one SHA-keyed `@copilot`
completion-recovery comment with the exact missing fields. The next Coding
Agent session continues the same branch; it does not wait for a human to reopen
the task or create another PR.
Human-scoped issues instead carry a `## Human Scoping Gate`: they must not be
assigned to Copilot and must be split into single-checkbox implementation
issues before entering `queue/roadmap-copilot`.

The queue promotes a Draft PR to ready-for-review only when every required
check reports `pass` or an explicitly expected `skip`, the PR exposes evidence
from the applicable Core, File-Size, Docs-Metadata, Workflow-Guidelines, and
CodeQL workflow families, and no merge conflict is present. Applicability is
derived from the complete PR changed-file inventory: File Size is universal;
Core, Docs Metadata, Workflow Guidelines and CodeQL are required only for
matching path classes. A path-scoped workflow that did not start is therefore
not a missing gate. This explicit workflow contract is used because GitHub
reports no classic required checks for `develop`. Check suites are evaluated
by the latest run for each workflow/name; an older failed attempt does not
override a later successful rerun. It never approves or merges a PR. Multiple
delegated queue issues,
missing required checks, ambiguous linked PRs, or closed-unmerged PRs fail
closed or route to human intervention. A timeline cross-reference is accepted
only when the PR also has a closing keyword, the Copilot branch contains the
canonical primary-task marker, or its prompt retains the source issue URL.

Scheduled and PR-event queue mutation requires
`COPILOT_ROADMAP_QUEUE_ENABLED=true`. Manual runs remain dry-run by default.
An hourly scheduled reconciliation is the fail-safe path; PR, comment, and
push lifecycle events accelerate the same transition when available.
Completion of the Core, File-Size, Docs-Metadata, Workflow-Guidelines, and
CodeQL workflow families also triggers an immediate trusted `workflow_run`
reconciliation on `develop`. Failed checks and merge conflicts are returned to
the same Copilot PR through one SHA-keyed maintainer-authored `@copilot`
comment, so the agent iterates on the existing branch instead of opening a
duplicate PR. The monitor must not depend on Copilot-branch workflow approval
to advance the queue.
Because GitHub may require explicit approval for workflows started from a
Copilot PR branch, a trusted `push` to `develop` is also an apply reconciliation
point. A merged Copilot PR therefore releases its slot and admits the next queue
task from the trusted default-branch workflow, without depending on approval of
the Copilot branch event.
Copilot task creation requires the repository secret `THEMIS_TOKEN` to provide
OAuth-backed `gh agent-task create` access. The Actions `github.token` can read
and update issues but cannot create Copilot coding-agent sessions. Queue
monitoring therefore uses `github.token` for all state reads and PR/issue
updates. The dispatch first writes `THEMIS_TOKEN` into an isolated temporary
`GH_CONFIG_DIR` with `gh auth login --with-token`; the `agent-task create`
subprocess uses that OAuth host configuration and does not receive the Actions
`GH_TOKEN`. This distinction is required because `gh agent-task` rejects a
token supplied only through `GH_TOKEN`. The same OAuth identity posts
`@copilot` continuation comments so GitHub recognizes them as maintainer
steering comments; ordinary queue state remains on `github.token`.
If the OAuth token is unavailable, monitoring still reports the exact state and
the dispatch fails visibly without poisoning later reconciliation runs. Before
creating a new task, the queue also recovers an already-open linked Copilot PR
and restores its delegated labels.
The dispatch prompt places an exact mandatory PR-body template before the issue
content and requires the agent to record the five task-summary fields and exact
validation outcomes before completion. The queue still verifies that text; it
does not fabricate a completion contract for the agent.
For Copilot-ready issues, the same prompt grants explicit decision authority:
the agent selects the smallest repository-consistent best-practice approach
without requesting approval for ordinary technical choices. Human input is
reserved for genuinely external authorization, hardware, credential, or
contradictory-requirement blockers.

Copilot-generated workflow runs are controlled separately in **Repository
Settings → Copilot → Cloud agent → Policies → Require approval for workflow
runs**. Disabling that policy allows validation workflows to start without the
`Approve and run workflows` click, but GitHub warns that unreviewed Copilot code
could then reach privileged workflows or secrets. This repository therefore
keeps human review and merge policy as independent gates even if workflow-start
approval is automated.
This is separate from issue creation: `DEVELOPER_DIARY_ISSUE_SYNC_ENABLED`
controls source backlog issue writes, while the Copilot queue variable controls
assignment and PR readiness.

## GitHub-native Cloud Agent execution

`.github/workflows/copilot-setup-steps.yml` is the canonical GitHub Cloud Agent
setup contract. It is recognized only at that exact path and must remain on the
default branch. Its single `copilot-setup-steps` job prepares Python validation
tools, bootstraps the pinned vcpkg submodule, publishes vcpkg environment
variables, and restores dependency/download caches before Copilot begins work.
It also initializes the pinned `llama.cpp`, `whisper.cpp`,
`stable-diffusion.cpp`, `ffmpeg`, and `external/GIUF` submodules so modular and
monolithic validation can run without treating missing repository content as an
external blocker.
The setup workflow is intentionally limited to shared prerequisites; source
changes still use the smallest module-specific build and CTest targets.

The custom agent profile and setup workflow provide the repository-owned parts
of the GitHub best-practice sequence. GitHub's **Agent Merge / Watch and fix**
policy may additionally watch failed Actions, merge conflicts, review feedback,
and code scanning alerts. It remains a GitHub-side setting and never replaces
the queue's evidence gate or the human merge decision.

The `Require approval for workflow runs` setting is also GitHub-side. Keeping
it enabled is the safer default because GitHub warns that unreviewed Copilot
code could reach privileged workflows or secrets. Disabling it removes the
manual `Approve and run workflows` prompt and permits the complete unattended
path through check execution; that administrator trust decision is deliberately
not encoded in repository YAML.

The hard code limit is ten new issues per run, and the candidate scan is limited
to 50. GitHub reads are paginated; a roadmap-queue inventory above 1,000
entries or an API failure fails visibly instead of permitting an incomplete
match. The workflow serializes runs with one concurrency group. The first run
cannot write issues unless both the workflow opt-in and the repository
variable are explicitly enabled.

## Scheduled/manual execution and PR publication

- Schedule: issue synchronization runs every day at 03:15 UTC. The scheduled
  documentation PR remains Tuesday-only at the same time. GitHub schedules run
  only from the default branch, so the workflow file must be present on that
  branch. Each job explicitly checks out `develop` for source data; any
  generated PR targets `develop`.
- Manual preview: run the workflow with the default inputs. It produces the
  scan, diary, and issue-preview artifacts without creating an issue or PR.
- Manual documentation PR: explicitly enable `create_docs_pr`. Scheduled runs
  also prepare a Draft PR. The three managed source aggregates are included,
  and the PR is opened/updated on the stable `automation/developer-diaries`
  branch.
  Concurrency prevents two workflow runs from publishing simultaneously.
- Review: a maintainer checks the generated region against each linked module
  source, verifies that no current-status claim was inferred, reviews issue
  conflicts/artifacts, and then merges the PR through the repository's normal
  protected-branch process. The workflow never merges, closes, or directly
  writes to `develop`.
- Existing open PRs on the stable automation branch are updated rather than
  creating parallel PRs. The workflow does not close unrelated or previously
  closed PRs; a maintainer must inspect those before another publication run.

PR creation uses a narrowly scoped GitHub App token so repository PR
workflows can run on the generated PR. Repository administrators must install
the App on `makr-code/ThemisDB` with only **Contents: read/write** and
**Pull requests: read/write**, then configure variable
`DEVELOPER_DIARY_APP_ID` and secret `DEVELOPER_DIARY_APP_PRIVATE_KEY`. The
token action is scoped to this repository. No token/private key belongs in
the repository. The built-in `GITHUB_TOKEN` is read-only in the PR job; the
setting that permits `GITHUB_TOKEN` to create PRs is not used as a fallback.
Branch rules must permit the installed App to push the automation branch and
open a PR against `develop`.

## Permissions, failure handling, and interruption

Workflow permissions are job-scoped:

| Job | Permissions |
|---|---|
| Scan | `contents: read` |
| Optional Copilot | `actions: read`, `copilot-requests: write` |
| Render | `actions: read`, `contents: read` |
| Issue preview | `actions: read`, `contents: read`, `issues: read` |
| Issue synchronization | `actions: read`, `contents: read`, `issues: write` |
| Documentation PR | `actions: read`, `contents: read`; narrowly scoped App token for PR writes |

Scan/parser errors, invalid/incomplete reports, unavailable Copilot, denied
GitHub access, malformed managed markers, and issue conflicts are surfaced in
job output, run summary, or retained artifacts. A failed/partial scan cannot
apply issues. Failures do not mark source tasks complete or close issues.

To pause Copilot, set `DEVELOPER_DIARY_COPILOT_ENABLED` to `false` or unset it.
To stop issue writes immediately, unset or set
`DEVELOPER_DIARY_ISSUE_SYNC_ENABLED` to anything other than `true`; for
scheduled issue creation, also set the maximum to `0`. To pause PR creation,
disable the workflow or remove the configured App installation/credentials.
Artifacts are temporary review aids and are retained for 7 or 14 days as
configured in the workflow.

## Local verification and review path

Run the read-only preview from the repository root:

```bash
mkdir -p /tmp/developer-backlog-preview/src
cp src/ROADMAP.md src/FUTURE_ENHANCEMENTS.md /tmp/developer-backlog-preview/src/
python3 scripts/developer_diary_sync.py \
  --repo-root . \
  --report /tmp/developer-diary-report.json \
  --prompt /tmp/developer-diary-copilot-prompt.txt \
  --output-doc /tmp/developer-backlog-preview/src/DEVELOPER_DIARIES.md \
  --output-root /tmp/developer-backlog-preview \
  --render-backlogs
```

Run focused tests:

```bash
python3 -m unittest tests.test_developer_diary_sync -v
python3 -m unittest tests.test_workflow_dry_run_contract -v
```

For a GitHub-authenticated, read-only issue preview after scanning:

```bash
GH_TOKEN="$(gh auth token)" python3 scripts/developer_diary_sync.py \
  --repo-root . \
  --render-report /tmp/developer-diary-report.json \
  --sync-issues \
  --issue-result /tmp/developer-diary-issues.json \
  --max-new-issues 3
```

Attach that result to a staged diary render with `--issue-preview
/tmp/developer-diary-issues.json`; omit `--apply-issues` for all preview-only
checks. The GitHub Actions workflow runs the preview and final render as
separate jobs before creating the documentation PR.

GitHub write operations are mocked in tests; no production issue synchronization
or live PR end-to-end run is part of local verification. Review the
`developer-diary-input`, `developer-diary-rendered`, and
`developer-diary-issue-preview` artifacts before enabling writes.
