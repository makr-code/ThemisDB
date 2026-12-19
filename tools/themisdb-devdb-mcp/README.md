---
Author: "ThemisDB Team"
Created: "2026-11-22"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# ThemisDB DevDB MCP Adapter

Dependency-free stdio [Model Context Protocol](https://modelcontextprotocol.io) server that
exposes the REST API of the local ThemisDB developer database
(`docker/docker-compose.devdb.yml`) as tools for GitHub Copilot in VS Code.

For a clean desktop setup, the preview VSIX now provides a self-contained,
checkpointed GitHub issue/PR metadata bootstrap in TypeScript. It does not
require this Python adapter or `gh`; see
[`themisdb-devdb-vscode/README.md`](../themisdb-devdb-vscode/README.md) and
its [operator runbook](../themisdb-devdb-vscode/BOOTSTRAP_RUNBOOK.md). The
Python import and hydration tools below remain the explicit operator path for
advanced pilots and separately selected PR file/commit snapshots.

## Setup

1. Review the target and write risks below; start the desired database only if appropriate:
   `docker compose -f docker/docker-compose.devdb.yml up -d`.
2. Opt in by configuring a local MCP client to launch
   `tools/themisdb-devdb-mcp/themisdb_devdb_mcp.py` with Python and the selected
   `THEMIS_DEVDB_URL`. No workspace MCP registration is supplied; do not enable
   the adapter merely to obtain read-only tools.
3. Requirement: Python ≥ 3.10 on `PATH`. No packages needed. Review the exposed
   tools before allowing them in Copilot Chat.

| Variable | Default | Meaning |
| --- | --- | --- |
| `THEMIS_DEVDB_URL` | `http://127.0.0.1:28080` | REST base URL |
| `THEMIS_DEVDB_TIMEOUT` | `15` | Per-request timeout (s) |
| `THEMIS_DEVDB_LLM_TIMEOUT` | `180` | Inference timeout (s), including model loading |
| `THEMIS_DEVDB_BEARER_TOKEN` | unset | Optional API bearer token; requires HTTPS or loopback HTTP |
| `THEMIS_DEVDB_ALLOW_GRAPH_WRITES` | `0` | Enable edge writes only after the deployed graph schema is fixed and verified |
| `THEMIS_DEVDB_ALLOW_TRAVERSE` | `0` | Enable `themis_graph_traverse` (see below) |

When authentication is enabled, set `THEMIS_DEVDB_BEARER_TOKEN` in the
adapter process environment rather than storing credentials in this repository
or `.vscode/mcp.json`. Authenticated requests bypass proxy settings and do not
follow redirects.

## Tools

`themis_health`, `themis_aql_query`, `themis_put_entity`, `themis_put_entities`,
`themis_get_entity`, `themis_trace_pr`, `themis_analyze_pr_path_scope`,
`themis_trace_issue`, `themis_scan_issue_prs`, `themis_suggest_issue_prs`,
`themis_create_edge`, `themis_graph_traverse`, `themis_vector_insert`,
`themis_vector_search`, `themis_vector_persist`, `themis_create_fulltext_index`,
`themis_fulltext_search`, `themis_hybrid_search`, `themis_llm_infer`, `themis_llm_embed`, `themis_api_get`
(read-only GET). Inference requires an LLM-enabled server with a configured model.
`themis_llm_embed` requires a current server build with an identifiable llama.cpp
backend and returns the model SHA-256, algorithm identity, and normalized vector.
Restart the MCP server in VS Code after changing this adapter or its environment.
The adapter rejects vector insert, vector search, hybrid search, and index load
until model identity and index-generation compatibility are enforced and
verified on the server. Index save remains available for supported backends.
This is an adapter-only precaution: direct HTTP, AQL, and other clients are not
blocked and must not be used to bypass it.

**Entity write safety:** This standalone adapter is not the read-only VS Code
preview MCP. Its `themis_put_entity` and `themis_put_entities` tools, as well as
the importers below, can overwrite existing records. Ordinary entity writes do
not reliably update the OCC version marker, and deleting and recreating an
entity can reuse a version. Do not rely on OCC to prevent lost updates across
writers; use these write paths only when the target and all writers are under
operator control and writes are explicitly coordinated. The preview MCP's
restrictions do not block this adapter, direct HTTP, or other clients.

`themis_trace_pr` reads a PR's imported closing-keyword issue references and its separate file
and commit snapshots directly, without writing or traversing graph edges.
These parsed references are not an exhaustive list of linked issues.
Pass a positive `number` and optionally `offset` and `limit` (default 20,
maximum 100). The same offset and limit apply independently to both lists.
Missing snapshots are reported as `not_imported`, not as empty lists. The
returned head/base IDs identify each snapshot, and `snapshots_match` compares
the file and commit snapshots when both exist. Freshness against GitHub is
never checked by this read-only tool; compare both IDs with GitHub before
relying on a snapshot. File paths are associated with the PR, not with an
individual commit. Missing or partial history is not proof of a defect.

`themis_analyze_pr_path_scope` accepts only one explicitly selected positive
safe PR number and performs one bounded `GET /entities/pr_file_sets:<number>`.
It counts distinct paths from that stored snapshot only: `file.path` and, when
present, `previous_path` are both considered, so rename endpoints count; exact
duplicate paths count once. Repeated current-path entries are valid only as
one `added` and one `removed` entry; other duplicates are unverifiable.
Rules are literal and case-sensitive:

- `src_paths`: repository-relative POSIX paths starting with `src/`
- `tests_paths`: paths starting with `tests/`
- `docs_markdown_paths`: paths starting with `docs/` and ending in `.md` or
  `.markdown`

No path names are returned. The tool requires the expected PR/repository IDs,
valid head/base SHAs, `files_complete: true`, `file_count == len(files)`,
valid path entries and, when present, a matching `changed_path_count`. It
rejects snapshots above 2,999 entries and applies the 256 KiB strict entity
response limit. Missing, malformed, oversized, inconsistent, or not-marked-
complete snapshots return `unverifiable` with no counts. Counts describe only
the stored snapshot marker and metadata; they do not prove missing tests,
missing documentation, a defect, GitHub freshness, or completeness beyond that
snapshot. The tool does not read arbitrary paths, run AQL, or write data.

`themis_trace_issue` checks only explicitly supplied candidates: pass a positive
safe integer `number` and a required `pr_numbers` list of 1–20 distinct
positive safe integers (maximum 9,007,199,254,740,991). It reads the issue
and each selected PR individually by entity key, never via AQL or graph
traversal. An exact `issue:<number>` in the PR's stored `fixes` array is
reported as `matched`; this is parsed closing-reference evidence, **not an
authoritative GitHub link**. `coverage: caller_selected_only` never describes
database-wide coverage, and freshness is not checked against GitHub.
Missing issues and candidates are `not_imported`; malformed candidate
metadata is `invalid`. A request failure is `read_error` and remaining
candidates are `not_checked`. `selected_scan_complete` is false for any of
these candidate statuses. An invalid or unreadable issue fails the tool.
Reads are sequential, not an atomic snapshot. Each HTTP response is limited
to 256 KiB; oversized or malformed entities are rejected without returning
raw data. No graph edges or other data are written.

`themis_scan_issue_prs` performs a **partial candidate scan** of one unordered
page of imported PRs. Supply a positive safe integer `number`, optional
`offset` from 0 to 10,000 (default 0), and `limit` from 1 to 50 (default 20).
It sends only `FOR p IN prs LIMIT <offset>, <limit> RETURN
{number:p.number,fixes:p.fixes}` to the read-only AQL endpoint. Integral
floating-point PR numbers are accepted because the standard projection emits
numbers as doubles; unsafe, non-integral and missing numbers are uncheckable.
Only a valid `fixes` string array containing exactly `issue:<number>` is a
match. Missing, null, malformed or duplicate references, invalid PR numbers,
and duplicate projected PR numbers are `unverifiable`, never `not_matched`.
The MCP response is an error when any row is uncheckable or the page is empty
(the latter cannot establish that the runtime projects arrays correctly).
An old runtime that returns `fixes: null` therefore fails closed. HTTP errors,
invalid response envelopes and responses over 256 KiB also fail closed.
No issue or PR existence check is made: an absent row or empty page is not
proof that a PR or issue is missing.

Even a fully checkable page is explicitly `partial`: it is parsed
closing-reference evidence, not an authoritative GitHub link. No result
establishes global completeness, a stable snapshot or stable ordering across
pages, or GitHub freshness. Concurrent changes may duplicate or omit rows.
`suggested_next_offset` is only a continuation hint for a full page within
the offset bound, not proof that another page exists; a short page does not
prove exhaustion. The adapter limits page size and response bytes; the
configured HTTP timeout is a socket timeout, not a total request deadline. The deployed AQL
request schema rejects server timeout and resource-limit parameters. The
current server fetches before applying `LIMIT`, so neither the page limit nor
the client timeout bounds server work or transient memory; server work may
continue after the client times out. Use only against a trusted local database
where that cost is acceptable. No graph edges or other data are written.

Prefer `themis_suggest_issue_prs` for candidate discovery. It uses only the
stored issue title to request top-N results from the existing `prs.title` BM25
fulltext index, then
reads each returned PR by entity key and checks its stored `fixes` array for
an exact `issue:<number>` reference. `limit` is 1–20 (default 10). The tool
does not create or rebuild indexes, does not execute AQL, and does not fall
back to the collection scan above. A missing index or invalid response is an
error. Fulltext indexes contain documents written after index creation, so a
valid index can still omit older records; title matches and the top-N limit
are suggestions only, not exhaustive issue→PR discovery. Exact reference
checks cover only the returned candidates. Reads are not an atomic snapshot,
and GitHub freshness is not checked. An empty candidate list does not prove
that no PR references the issue. The result limit and 64 KiB response cap do
not bound the server's fulltext posting-list traversal, scoring, or total
request work; the configured timeout is not proof of server-side cancellation.
No database or graph mutation is performed.

MCP-enabled root Docker builds also package the adapter at
`/opt/themis/bin/themisdb-devdb-mcp.py` (unified builds use `/app/bin/`).
Once the DevDB container runs such an image, a stdio client can start it with:

```powershell
docker exec -i -e THEMIS_DEVDB_URL=http://127.0.0.1:8080 themisdb-devdb `
  python3 /opt/themis/bin/themisdb-devdb-mcp.py
```

This is the stdio adapter, not a native MCP network endpoint. It is not present
when `ENABLE_MCP=OFF` or in the Minimal edition. A local MCP configuration may
instead launch the host adapter for the desired loopback port. The separately
provisioned LLM-enabled instance has its own data volume; it is not
automatically registered or populated from the standard DevDB.

Usage conventions (data model, edge labels, workflows): `.github/skills/themisdb-devdb/SKILL.md`.

## Reviewed chat summaries

For an explicitly selected VS Code **Chat: Export Chat...** JSON export,
`prepare_vscode_chat.py` provides an offline preparation step:

```powershell
python tools\themisdb-devdb-mcp\prepare_vscode_chat.py --input .\selected-chat.json
python tools\themisdb-devdb-mcp\prepare_vscode_chat.py --input .\selected-chat.json `
  --output .\reviewed-chat.json --reviewed-id "review-001" `
  --created-at "2026-11-27T09:00:00Z"
```

The timestamp and stable non-sensitive ID must be chosen by the operator. The
tool reads at most 10 MB and 10,000 requests, never scans other sessions or
contacts a server, and never prints or copies the transcript. It suggests at
most 32 distinct explicit ThemisDB GitHub issue/PR URLs from request text and
response Markdown; it ignores tool-output structures and is not exhaustive.
Suggestions are unverified, may disclose reference numbers, and are not added
to the draft. The newly created draft has an empty summary and reference list,
so it cannot be imported until a person fills in and reviews both. Existing
output files are not replaced; an interrupted write may leave a partial draft.
The source export and completed draft can contain sensitive information and
must be protected and reviewed. This is a command-line preparation tool, not
an extension command or automatic transcript import.

`import_reviewed_chat.py` imports one explicitly selected JSON file; it never
discovers chat sessions or imports transcripts automatically. An operator must
redact and review the summary and references before use. Validation cannot
verify that the contents are safe or the references correct.

```json
{
  "reviewed_id": "review-001",
  "summary": "Reviewed, redacted summary",
  "created_at": "2026-11-27T09:00:00Z",
  "refs": ["issue:12", "pr:7", "file:src/example.cpp"]
}
```

```powershell
python tools\themisdb-devdb-mcp\import_reviewed_chat.py --input reviewed.json
python tools\themisdb-devdb-mcp\import_reviewed_chat.py --input reviewed.json `
  --target http://127.0.0.1:28091 --apply --confirm-reviewed-redacted
```

The first command is a dry run and sends no request. The second explicitly
attests human review and writes to the selected trusted database. A stable
`reviewed_id` yields the same key on replay, replacing the prior summary.
No graph edges or embeddings are created. A failed write may have persisted;
inspect the target before retrying.

## Offline CodeQL SARIF inspection

Inspect one explicitly selected CodeQL SARIF 2.1.0 file without writing to
DevDB or contacting a network service from the inspector:

```powershell
python tools\themisdb-devdb-mcp\inspect_codeql_sarif.py --input .\codeql.sarif
```

Alternatively, an authenticated operator can explicitly pipe a selected
GitHub code-scanning analysis to `--input -`:

```powershell
gh api -H "Accept: application/sarif+json" `
  repos/makr-code/ThemisDB/code-scanning/analyses/2268441422 |
  python tools\themisdb-devdb-mcp\inspect_codeql_sarif.py --input -
```

The JSON output contains one entry per result, its source run/result index,
rule, reported level, primary relative URI and line when resolvable, and a
SHA-256 of the primary line fingerprint when present. It also records the
hash of the exact input bytes and any 40-hex source revisions reported by
SARIF; unsupported revision formats are rejected. Revisions and paths are
unverified; the input-byte hash is not
necessarily the original HTTP artifact hash after shell piping. Missing or
unsafe paths are explicitly unresolved. Output includes repository paths and
rule IDs and should be treated as potentially sensitive; messages, code flows
and other locations are not copied. The inspector accepts at most 25 MB and
10,000 results, rejects unsupported or malformed input, and is not a full
SARIF validator or evidence of finding validity, completeness, or freshness.

The inspector is **not a database importer**. Ordinary entity writes can bypass
the optimistic version marker, so safe conflict protection across writers is
not established. Do not treat this inspection as permission to write findings
to an existing DevDB.

### Optional read-only Copilot MCP server

`codeql_sarif_mcp.py` exposes `themis_codeql_findings` for **one explicitly
selected file**. It reads and validates the snapshot once when started; restart
it to select a different snapshot or see file changes. It never writes to the
database, scans directories, fetches GitHub data, or opens paths supplied in
tool calls. It returns pages of at most five findings; `next_offset` identifies
the next page. The source hash identifies the exact file bytes read, not a
verified GitHub artifact, and revision lists over 20 entries are explicitly
marked truncated.

`themis_codeql_match_paths` compares 1–20 distinct caller-selected,
repository-relative paths with the snapshot's decoded primary-location paths
using exact, case-sensitive equality. It reports per-path counts and unresolved
primary locations without opening any of the supplied paths. Paths may come
from a PR trace, but this tool does not read DevDB or verify the PR's
repository, revision, completeness or freshness. Other SARIF locations and code
flows are omitted. A zero count is not proof of a clean file or absent findings.

`themis_codeql_path_graph` takes the same selected paths and returns a bounded,
transient graph containing matched file and finding nodes joined by primary
location edges. IDs include the input snapshot hash; finding IDs also include
the SARIF run and result indices. Each page contains at most five edges and
its endpoint nodes. Pagination follows matching results in SARIF order and
reports unresolved locations separately. This does not read or write the graph
database, create PR edges, verify matching revisions or prove finding validity.

To opt in for a local Copilot session, select **Chat: Open Customizations** →
**MCP Servers** → **Add Server** → **Global** → **Copilot Global**. Configure
the following server, replacing both absolute paths with your own trusted
script and selected local SARIF file. The JSON below is a complete example for
the Copilot user configuration; merge the server entry instead of overwriting
any existing configuration.

```json
{
  "mcpServers": {
    "themisdb-codeql-snapshot": {
      "type": "stdio",
      "command": "python",
      "args": [
        "C:\\Projects\\ThemisDB-devdb-worktree\\tools\\themisdb-devdb-mcp\\codeql_sarif_mcp.py",
        "--input",
        "C:\\path\\to\\selected-codeql.sarif"
      ],
      "tools": ["themis_codeql_findings", "themis_codeql_match_paths", "themis_codeql_path_graph"]
    }
  }
}
```

Only select a file and Python executable you trust. Findings and paths are
untrusted input and may be sent to the chosen Copilot model; review the data
and model's handling before enabling the tool. A tool's read-only annotation
is not an authorization boundary. The standalone server is also bundled in
the VS Code preview VSIX; neither form reads or writes ThemisDB. Restart or
disable it through the Copilot MCP controls when finished.

## GitHub metadata import

`import_github.py` uses the authenticated GitHub CLI to fetch a bounded sample
(100 issues and 100 PRs by default). It is dry-run by default:

```powershell
python tools/themisdb-devdb-mcp/import_github.py --limit-per-kind 100
python tools/themisdb-devdb-mcp/import_github.py --limit-per-kind 100 --apply
```

After validating the sample, `--all --apply` imports the full issue and PR
metadata set through the entity upsert endpoint. Writes are individually
confirmed and idempotent; if a later record fails, earlier writes may remain
durable, so inspect the target before retrying. The importer creates title full-text
indexes and lookup indexes for issue/PR numbers and state/merge queries before
writing, checks each entity response, and requires a reachable DevDB at
`THEMIS_DEVDB_URL` (default `http://127.0.0.1:28080`). It stores
allowlisted metadata only; PR bodies are read transiently to extract explicit
same-repository closing-issue numbers and are not stored. Authors, comments,
issue/PR bodies, commit records, and changed-file paths are not imported.
HTTP 429 entity-write failures are retried up to three times using the
server-provided delay, capped at 30 seconds; other write failures stop the
import and report that earlier records may already be durable.
The PR's `merge_commit_sha` is retained as metadata, but commit details are
not fetched. Full imports reject closing references that do not resolve to an
imported issue or PR; references targeting PRs are excluded from `fixes`,
which is reserved for issue targets.
`prs.files_complete` is false so an absent file list cannot be mistaken for
evidence that a PR touched no files. The metadata import does not enable
graph writes. `themis_put_entity` and `themis_put_entities` perform idempotent
upserts through the server's `PUT /entities/{table:pk}` route, with the same
key repeated in the request body, and reject responses that do not confirm
the key. The
adapter stores known array fields as compact JSON text because the current
entity field projection cannot expose arbitrary JSON arrays; AQL and trace
results decode those fields back into arrays for tool callers.
The isolated live pilot contains 3,971 issue and 5,173 PR metadata records
(verified 2026-12-16). It also contains 5,165 complete file snapshots and
5,169 complete commit snapshots; the known over-limit exclusions below remain.
This import does not contain chat transcripts or embeddings.

### PR changed-file metadata

`hydrate_pr_files.py` retrieves file paths and statuses for explicitly selected
PRs in `makr-code/ThemisDB`. It is dry-run by default; set the target explicitly
before applying:

```powershell
$env:THEMIS_DEVDB_URL = "http://127.0.0.1:28091"
python tools/themisdb-devdb-mcp/hydrate_pr_files.py --pr 351
python tools/themisdb-devdb-mcp/hydrate_pr_files.py --pr 351 --apply
python tools/themisdb-devdb-mcp/hydrate_pr_files.py --from-db --skip-stored --skip-oversized --max-prs 100 --graphql-batch --apply
```

Repeat `--pr` for additional PRs. Each verified result is stored separately as
`pr_file_sets:<number>`, with `pr: "pr:<number>"`, head/base commit IDs,
`file_count`, `changed_path_count`, `files`, and `files_complete: true`.
Earlier file sets may omit `changed_path_count`; it can be computed from their
distinct paths. A type change can produce separate removed and added entries
for one path, so `file_count` may exceed `changed_path_count`. Rename records include the
previous path; patches and other GitHub fields are not stored. The importer
requires an existing PR record in the selected database and checks repository
identity, every page, the reported total, and head/base IDs before and after
fetching. It rejects lists at or above GitHub's 3,000-entry limit, where
completeness cannot be established, or any incomplete
or changing result. `files_complete` applies only to the recorded head/base
snapshot; compare those IDs with GitHub before treating it as current.

Non-batched selections are written one at a time. `--graphql-batch` writes
confirmed groups of at most 20 through the atomic entity-batch endpoint. If a
GraphQL batch fails, the same group is retried through the bounded REST path
before any snapshot is reported; individual limit and validation failures still
stop by default. With `--skip-oversized`, PRs hitting
the GitHub limit are reported and processing continues; the command still exits
nonzero if any PR was skipped. Rerunning the same selection replaces
only the separate file-set records. It does not update `prs.files` or enable
graph writes. The pilot contains imported file snapshots, but not the full PR
history; stored markers alone do not prove currentness against GitHub.
Both importers retry individual DevDB HTTP 429 responses at most four times;
other errors stop the import.

Use the read-only completeness report to inspect the current database:

```powershell
$env:THEMIS_DEVDB_URL = "http://127.0.0.1:28091"
python tools\themisdb-devdb-mcp\report_import_completeness.py
```

The report exits nonzero for known incomplete or unavailable coverage. It
compares projected metadata in sequential collection reads; it does not
revalidate snapshot payloads, verify GitHub freshness, or provide an atomic
database snapshot. On 2026-12-16 it counted 5,165 file sets and 5,169 commit
sets, with eight and four PRs respectively missing eligible snapshots.
Read-only GitHub checks found that all eight missing file
snapshots (#120, #4442, #4813, #5547, #5548, #5899, #6250, and #8017)
exceeded the importer's file-list threshold. The four missing commit snapshots
(#4442, #4813, #5547, and #5548) exceeded its 250-commit threshold.
These limits prevent a completeness claim; the checks did not import data.
For #4813, a GitHub GraphQL check reported 858 total commits but ended its
connection at commit 250, so pagination alone did not recover the remainder.
The `issue_pr_traceability` section compares closed issue records currently in
the database with valid `fixes: ["issue:<number>"]` references stored on PRs.
Missing or malformed state/reference metadata makes that section unavailable.
An issue without a matching imported closing-keyword reference is only a
review candidate: it does not establish that no fixing PR exists, because
non-closing GitHub links and current GitHub state are not checked.

`--from-db` selects PR numbers from the existing DevDB metadata, in numeric
order, up to `--max-prs` (default 100). `--skip-stored` makes bounded runs
resumable by excluding only snapshot records marked complete and matching the
expected snapshot ID, repository, and PR number. Incomplete or mismatched
records are selected again. This check does not validate snapshot payloads or
GitHub freshness; compare head/base SHAs with GitHub before using a stored
snapshot as current. Oversized PRs count toward the selection limit and will be
reported again on later runs. A completed batch does not imply that all
repository PRs were imported.
`--graphql-batch` fetches up to 20 PR file lists per request and checks them
twice. PRs with more than 100 entries, renamed files, or other change types
use the paginated REST path instead, because GraphQL does not provide the
previous path required by the stored rename contract. A null GraphQL file
connection also uses REST; it is not interpreted as an empty list. Both importers verify
each existing PR before using a batched write. A partial batch is reported as
an error; inspect persisted records before retrying.

For PR #120, GitHub reports 4,652 changed paths. Its first 3,000 API
entries match a local default Git diff, but increasing Git's rename limit
changes 330 entries within that API-visible prefix. The remaining entries
cannot be independently compared with the capped API, so neither local diff
is imported as a verified complete GitHub file set. GitHub GraphQL also reports
a maximum of 3,000 file entries for this PR, not the full 4,652 paths.

### PR commit links

`hydrate_pr_commits.py` imports only commit SHAs, in GitHub's returned order,
into separate `pr_commit_sets:<number>` documents. It neither stores commit
messages, author data, or patches nor writes graph edges. It checks the
existing PR's repository, page contents, commit count, head/base snapshot
before and after fetching, and write confirmation. GitHub's PR-commit endpoint
is capped at 250 commits; larger PRs are rejected rather than marked complete.

```powershell
$env:THEMIS_DEVDB_URL = "http://127.0.0.1:28091"
python tools/themisdb-devdb-mcp/hydrate_pr_commits.py --pr 120 --pr 351
python tools/themisdb-devdb-mcp/hydrate_pr_commits.py --pr 120 --pr 351 --apply
python tools/themisdb-devdb-mcp/hydrate_pr_commits.py --from-db --skip-stored --skip-oversized --max-prs 100 --graphql-batch --apply
```

Completeness applies only to the recorded snapshot; compare its head/base
SHAs with GitHub before using it as current. A failure stops the batch after
the already confirmed writes. This pilot does not import the full commit
history or individual commit details.
The `--from-db`, `--skip-stored`, `--skip-oversized`, and `--max-prs` options
have the same bounded-resume, freshness, and nonzero-exit semantics as the PR
file importer; `--skip-stored` checks commit-set numbers, not file-set numbers.
`--graphql-batch` fetches up to 20 PRs per request, checks each returned
snapshot twice, and uses the paginated REST path for PRs with more than 100
commits.

## Known limitations of the current runtime image

- `/graph/traverse` deadlocks the whole HTTP server: `AuditLogger::logErrorContext` locked
  `file_mu_` and then called `appendJsonLine`, which locks it again. Fixed in `develop`
  (`src/utils/audit_logger.cpp`). A newer root-built image no longer blocked the server
  but returned HTTP 500 for a colon-qualified start vertex. The adapter blocks traversal
  until the replacement image passes both deadlock and qualified-ID tests.
- Graph adjacency keys are ambiguous: `(vertex=a, edge=b:c)` and
  `(vertex=a:b, edge=c)` produce the same key. Edge writes are disabled by default
  to avoid overwriting adjacency data. Keep links in entity documents until a
  collision-safe schema and migration have been verified.
- A disposable empty-DevDB probe used colon-free SHA-256-derived vertex and
  edge IDs and traversed a two-edge graph before and after restart. This is
  not a migration or a proof that existing data is safe: other graph writers,
  hash-to-source mappings, conflicts, deletion, concurrency, and recovery
  remain unverified. It does not lift the graph write or traversal guards.
- `src/index/detail/graph_key_codec.h` contains a candidate versioned,
  length-prefixed binary graph-key codec, with explicit family/kind separation
  and component-bounded prefixes. It is not connected to any reader, writer,
  or migration and does not reserve the namespace in an existing database.
  Graph writes and traversal remain disabled until all consumers, existing
  data, namespace conflicts, backup, recovery, and cutover are verified.
- `GET /entities/<table>:<pk>` returns `invalid path segment` (fixed by commit `2416cb2ac6`).
- Fulltext indexes only cover documents written after index creation.
- The LLM image uses the non-HNSW fallback and advertises persistence support.
  An isolated container passed MCP save/restart/load/search and rejected stale
  and corrupt snapshots. Persistence must be explicitly loaded after restart.
  Older fallback images do not save restorable indexes; the adapter rejects
  servers that report neither active HNSW nor explicit fallback support.
  Fallback snapshots are plaintext, support only uncompressed `embedding` fields,
  require matching RocksDB contents and no concurrent direct database writes by
  other managers, and are not backups. Legacy delimiter-based keys can alias
  across namespaces; matching bytes and digests do not prove ownership, model
  identity, or database generation. Old fallback metadata without vectors
  cannot be restored; choose a new snapshot directory.
- An earlier isolated Gemma 4 text DevDB probe on port 28084 exposed
  `POST /api/v1/llm/embed`. Its 2,560-dimensional normalized embeddings were
  reproducible and distinct for different texts. A small manual retrieval
  check against nine actual PR titles scored 0/6 at top-1 and 1/6 at top-3;
  this is not a representative benchmark, but does not support using this
  generative model's final-token embeddings as a semantic search index.
  No such vectors were added to the traceability pilot. This historical probe
  does not verify a new merged build or inference.
  Vector insertion and search require vectors from one consistent model identity;
  `themis_llm_infer` generates text, not embeddings.
- A separate offline Docker probe of `nomic-embed-text` (Ollama digest
  `0a109f422b47e3a30ba2b10eca18548e944e8a23073ee3f3e947efcf3c45e59f`)
  returned normalized, repeatable 768-dimensional vectors. With the model's
  `search_document:` and `search_query:` prefixes, 12 manually prepared
  queries each ranked their intended PR first among 22 selected titles.
  This small, curated test is not a representative retrieval benchmark. No
  Nomic vectors have been inserted into the pilot index; model identity,
  dimensions, persistence, and mixed-model rejection still need enforcement.
  A separate disposable DevDB probe inserted six Nomic PR-title vectors and
  ranked the intended PR first for four queries. Its top-three rankings
  survived an explicit index save, container restart, and load. This is a
  smoke test of that isolated fallback index, not a backup or mixed-model
  safety guarantee. In a negative control the server rejected a wrong
  dimension, but accepted a different supplied `model_id` for both insert
  and search. The same test vector was deliberately relabeled; this does not
  test retrieval across two models. Direct vector endpoints are not protected
  by an enforced model-identity guard. The adapter blocks insert, search,
  hybrid search, and load but cannot protect other clients.

## Smoke test

```powershell
'{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}',
'{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"themis_health","arguments":{}}}' |
  python tools/themisdb-devdb-mcp/themisdb_devdb_mcp.py
```

## Next step

The server also contains a native MCP implementation (`src/server/mcp_server.cpp`,
`THEMIS_ENABLE_MCP`) that is not yet wired into `main_server.cpp`. Both Docker build
entrypoints enable MCP compilation by default (except the Minimal edition), but this
does not expose a native endpoint. The stdio adapter remains necessary.
