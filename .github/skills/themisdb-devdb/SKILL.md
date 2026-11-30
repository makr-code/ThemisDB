---
name: "ThemisDB DevDB Traceability"
description: "Store, link and search ThemisDB issues, PRs, chats and code references in the local ThemisDB developer database via the themisdb-devdb MCP tools."
Author: "ThemisDB Team"
Created: "2026-11-22"
Last Updated: "2026-11-29"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
argument-hint: "Describe what to ingest, link or find (e.g. 'issues mentioning sharding without merged PR')"
disable-model-invocation: false
---

Exact model backend not verifiable from final document text alone.

If explicitly configured locally, use the `themisdb-devdb` MCP tools to work
with the local developer database from `docker/docker-compose.devdb.yml`. The
repository does not supply an automatic workspace MCP registration. Goal: a traceability network
Issue → PR → Commit → File/Symbol → Test → Doc that exposes unfinished code or
inconsistent documentation across the issue/PR history.

An optional locally configured `themisdb-devdb-llm` MCP entry can address the separately provisioned
`docker/docker-compose.devdb-llm.yml` instance. It has its own data volume:
no records are automatically copied between the two databases. Select the
intended server explicitly and do not combine results as if they shared state.

An optional locally configured `themisdb-traceability-pilot` entry can address the separately provisioned
container on `127.0.0.1:28091`, using its own volume. Its `pilotissues` and
`pilotprs` collections contain a manually reviewed metadata-only sample;
`pilotprs.fixes` contains explicit GitHub closing-issue references and
`pilotprs.files` contains changed paths. `pilotchats` contains a manually
reviewed session summary with file references, not a chat transcript. Issue
bodies, comments, commits and vectors have not been imported. Do not treat
this sample as a complete corpus.

The separate `issues` and `prs` collections in the pilot database contain
3,616 issue and 4,765 PR metadata records as of 2026-11-24. Imported PRs keep
`files: []` with `files_complete: false`; this full metadata import does not
include commit details, chat transcripts, or embeddings. A separate
`pr_file_sets` and `pr_commit_sets` contain separately imported snapshots.
As of 2026-11-27, a read-only metadata report counted 4,757 file sets and
4,761 commit sets; eight and four PRs respectively lacked eligible complete
snapshots. These counts do not validate the stored arrays or GitHub freshness,
and sequential reads are not an atomic snapshot. Neither collection covers
the full PR history.

## Preconditions

1. Explicitly configure and review the standalone adapter only if needed. Its
   entity writes and index creation can mutate data; ordinary writes do not
   reliably update OCC versions, and delete/recreate can reuse a version.
   Coordinate all writers and do not rely on OCC to prevent lost updates.
   See `tools/themisdb-devdb-mcp/README.md`.
2. Call `themis_health` on the selected server. If unreachable, start the
   corresponding Compose service (`docker-compose.devdb.yml` for
   `themisdb-devdb`, or `docker-compose.devdb-llm.yml` for `themisdb-devdb-llm`).
   The pilot container is separate and is not managed by those Compose files.
3. Never commit credentials or put them in MCP configuration; do not store
   secrets, tokens or personal data beyond GitHub logins in the database.
4. This is a developer database, not a source of truth: GitHub and the repository stay
   authoritative.

For an authenticated server, supply `THEMIS_DEVDB_BEARER_TOKEN` in the adapter
process environment, never in the repository or chat. Authenticated requests
require HTTPS or loopback HTTP, bypass proxies and do not follow redirects.

## Data Model (tables)

| Table | pk | Required fields |
| --- | --- | --- |
| `issues` | issue number | `id`, `number`, `title`, `state`, `labels`, `url`, `updated_at` |
| `prs` | PR number | `id`, `number`, `title`, `state`, `merged`, `base`, `url`, `files` |
| `pr_file_sets` | PR number | `id`, `repository`, `pr`, `head_sha`, `base_sha`, `file_count`, `files`, `files_complete` |
| `pr_commit_sets` | PR number | `id`, `repository`, `pr`, `head_sha`, `base_sha`, `commit_count`, `commits`, `commits_complete` |
| `commits` | short sha | `id`, `sha`, `message`, `pr`, `files` |
| `files` | path with `/` replaced by `__` | `id`, `path`, `module` |
| `chats` | session id | `id`, `summary`, `created_at`, `refs` |
| `findings` | generated id | `id`, `kind`, `subject`, `evidence`, `status` |

Rules:

- Always repeat the primary key inside the document as `id` (AQL results do not return the key).
- Keep link targets inside the document as well (`fixes: ["issue:123"]`), so analysis
  works via AQL even when graph traversal is unavailable.
- Create fulltext indexes (`themis_create_fulltext_index`, e.g. `issues.title`, `prs.title`)
  **before** ingesting; documents written earlier are not indexed.

## Edges

Graph writes are disabled by default: colon-delimited adjacency keys can collide
and overwrite existing links. Until a collision-safe schema and migration are
verified, keep these links in the entity documents instead of creating edges.
The intended edge IDs are `<label>:<from>-><to>` and vertices use `<table>:<pk>`.

| label | from → to | source |
| --- | --- | --- |
| `fixes` | `pr:N` → `issue:M` | explicit (closing keywords, linked issues) |
| `contains` | `pr:N` → `commit:SHA` | explicit |
| `touches` | `commit:SHA` → `file:PATH` | explicit |
| `documents` | `file:DOC` → `file:SRC` | explicit (links) |
| `similar_to` | any → any | inferred; set `properties.confidence` and `properties.source="vector"` |

Keep explicit and inferred edges distinguishable via `properties.source`.

## Workflows

### Ingest (pilot first)

1. Fetch a small batch (≤100) with `gh issue list/pr list --json ...` or the GitHub MCP tools.
2. Write with `themis_put_entities` (batches ≤200), including document links.
   Add graph edges only after the deployed schema has been fixed and verified.
3. Report counts and failures; scale only after the pilot is consistent.

The host-side `tools/themisdb-devdb-mcp/import_github.py` importer follows the
same bounded workflow. It defaults to a dry-run of at most 100 issues and 100
PRs; use `--apply` only after reviewing the target database, and `--all --apply`
only after the bounded sample is consistent. It creates title full-text
indexes and lookup indexes for issue/PR numbers and state/merge queries before
writing, verifies each batch result, and can be safely rerun because entity
keys are stable. It stores allowlisted issue/PR metadata and explicit
closing-issue references only. PR bodies are inspected transiently for
closing references, never persisted; issue/PR bodies, authors, comments,
commit records, and changed-file paths are not imported. The PR
`merge_commit_sha` is metadata only; commit details are not fetched. Full
imports reject dangling closing references; references targeting PRs are
excluded from `fixes`, which is reserved for issue targets.
`prs.files_complete` remains false because the metadata importer does not
hydrate that field. The separate `hydrate_pr_files.py` importer records
complete file snapshots in `pr_file_sets` without changing `prs`; it accepts
repeated explicit `--pr` selections or bounded `--from-db` selection and is
dry-run unless `--apply` is passed.
It rejects incomplete lists and PRs at or above the GitHub 3,000-entry limit.
`hydrate_pr_commits.py` stores only SHA links in `pr_commit_sets`, without
authors, messages or graph writes, and rejects lists over the REST endpoint's
250-commit limit. With `--skip-stored`, both importers skip only stored
snapshots marked complete and matching the expected ID, repository, and PR;
incomplete or mismatched records are selected again. This resume check does not
validate snapshot payloads or freshness; compare stored head/base IDs to GitHub
before treating any snapshot as current. Report oversized PRs as incomplete
rather than absent.

### Find gaps

- `themis_suggest_issue_prs` can return a bounded top-N BM25 candidate set from
  the existing `prs.title` index using the stored issue title, then check exact
  stored closing references on those PRs. This is a title-based suggestion
  only: an index can omit records written before its creation, the candidates
  are not exhaustive or current against GitHub, and an empty result never
  proves that no PR references the issue. The tool does not create an index,
  run AQL, or fall back to a collection scan.
- `themis_trace_pr` reads imported closing-keyword issue references (not all
  linked issues) and paginated file/commit
  snapshots without graph traversal. `not_imported` means unknown, not empty.
  `snapshots_match` compares the stored head/base IDs, but does not check
  freshness against GitHub. File paths belong to the PR snapshot, not an
  individual commit.
- `themis_analyze_pr_path_scope` counts only literal, case-sensitive `src/`,
  `tests/`, and `docs/` paths ending in `.md` or `.markdown` in one explicitly
  selected PR's validated stored file snapshot. Rename old/new paths are both
  considered and duplicate paths count once. These mechanical counts are not
  findings: never infer missing tests, missing documentation, or a defect from them.
  The result says nothing about GitHub freshness or completeness outside that
  snapshot.
- Closed issues without `fixes` link: AQL on `issues` with `state == "closed"`, compare with `prs.fixes`.
- Any manually recorded finding must remain a separately reviewed claim with
  concrete source evidence; do not generate gap findings from path-scope counts.

### Semantic search

- The MCP adapter blocks vector insertion, search, hybrid search, and index
  load until server-side model identity and index-generation compatibility are
  enforced and verified. Direct HTTP, AQL, and other clients are not protected;
  do not bypass the guard.
- On images containing the identified embedding endpoint, `themis_llm_embed`
  returns a `model_id` and `dimensions`. An earlier isolated
  Gemma 4 text probe exposed this endpoint, but its final-token embeddings
  scored 0/6 top-1 in a small manual PR-title retrieval check. Do not treat
  valid or distinct vectors as evidence of useful semantic retrieval. A new
  merged build and inference have not been verified.
- The adapter permits saving only when the server reports active HNSW or
  explicitly advertises fallback support; loading remains blocked. Fallback snapshots are
  plaintext, require uncompressed `embedding` fields and matching RocksDB
  contents, and are not backups; avoid concurrent direct writes by other managers.
  Old fallback metadata without vectors is not recoverable; use a new directory.
- Use `themis_fulltext_search` for keyword lookup and verify results in code.

## Known Limitations (current runtime image)

- `themis_graph_traverse` is disabled: `/graph/traverse` deadlocks the HTTP server in images
  built before the AuditLogger lock fix. A newer root-built image returned HTTP 500
  for a colon-qualified start vertex. Enable `THEMIS_DEVDB_ALLOW_TRAVERSE=1` only
  after verifying both deadlock-free traversal and colon-qualified IDs in the deployed image.
- `themis_get_entity` fails with `invalid path segment` (fixed by commit `2416cb2ac6`); use AQL.
- In the current pilot image, `themis_get_entity` works, but AQL masking can
  corrupt serialized JSON rows. Use direct entity lookups for known pilot keys;
  do not rely on AQL row content until a corrected image is deployed.
- AQL `FILTER` needs literal right-hand values; bind variables in filters are rejected.
- `/search/hybrid` returns no results without configured vector and fulltext sources.

## Output

Report: what was ingested or queried, counts, concrete gaps found (with numbers/paths),
and which findings still require manual verification in the repository.
