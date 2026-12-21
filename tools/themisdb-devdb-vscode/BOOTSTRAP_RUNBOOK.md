---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "preview"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> AI-assisted operational documentation. Human review and a live production
> pilot are still required.

# DevDB Out-of-Box Bootstrap Runbook

## Purpose and scope

The VS Code extension can create a separate loopback ThemisDB instance,
initialize the traceability indexes, import one approved GitHub repository's
complete issue and pull-request metadata history, and prove `READY` before the
read-only MCP provider can be enabled.

This is a metadata bootstrap. It does not import issue/PR bodies, comments,
authors, changed-file snapshots, commit records, chats or embeddings. It is not
a GitHub mirror, backup, freshness guarantee, semantic-search quality guarantee
or security boundary. PR closing references are parsed only from same-repository
keywords while the body is in memory.

## Prerequisites

- VS Code 1.148 or later in a trusted, local desktop window.
- A supported portable ThemisDB release with a verified package digest.
- A new instance port on `127.0.0.1`.
- Disk space for the package extraction budget, database and retained install.
- Network access to the official release hosts and `api.github.com`.
- Permission to read the selected repository's issue/PR metadata.
- For a large repository, a fine-grained GitHub token with metadata read access.
  Do not grant repository contents, workflow, administration or write scopes.

The GitHub token is entered in a masked setup field, held only in extension
memory for that invocation and discarded afterward. It is not stored in VS Code
SecretStorage, written to the setup manifest, logged, forwarded to ThemisDB or
inherited by the MCP process.

## First setup and how-to

1. Run **ThemisDB DevDB Preview: Set Up Local Backend and Model**.
2. Choose **Install a separate local backend**, or resume a previous setup
   installation. A connected external backend must independently permit the
   required loopback entity writes; setup does not weaken it.
3. Approve release lookup, platform package, model choice and native start
   separately. Review the exact URL, package digest, disk budget and preview
   status.
4. Wait for health, version and MCP capability compatibility checks.
5. Enter exactly one repository as `OWNER/REPO`.
6. Enter the optional metadata-read token and approve
   **Initialize and import full history**.
7. Wait for the final count verification. Cancellation is supported; confirmed
   data remains durable.
8. Confirm that the state is `READY`, then enable read-only MCP separately.

Do not close over a failure by editing the state manifest. Re-run setup so the
backend and local setup evidence are recomputed together.

## Readiness definition

The setup state can reach `READY` only after all of these are proven:

- the backend is healthy and reports the exact DevDB MCP compatibility contract;
- title and lookup indexes for `issues` and `prs` were confirmed;
- a `devdb_bootstrap:v1` entity records the selected repository and
  `status: "complete"`;
- issue and PR collection counts are read back from the backend and equal the
  completed manifest counts;
- sanitized setup evidence contains the same repository, schema version,
  completion timestamp and counts.

`HEALTHY` alone does not permit MCP. Enabling MCP rechecks the live compatibility
manifest, backend bootstrap manifest and both collection counts. A mismatch
invalidates the setup state instead of publishing an MCP definition.

## Resume after interruption

An in-progress manifest records:

- repository;
- `indexes_ready`;
- current phase (`issues` or `prs`);
- next page;
- start/update timestamps.

The entity writes are idempotent. Re-running the same setup for the same
repository resumes at `next_page`; already confirmed pages may be safely
upserted again. The GitHub token must be re-entered if required.

Do not change the repository after an interrupted import. The extension rejects
repository changes to prevent an accidental mixed corpus. Use a new backend
instance for a different repository.

## Operational diagnostics

Run **Show Sanitized Setup State** and inspect the output channel. It must show:

```text
HEALTHY -> READY -> MCP_ENABLED
```

and a bootstrap evidence object with repository, `database_schema_version`,
counts and completion timestamp. The setup output also records each page and
the selected installation directory, but never the token.

## Incremental refresh

Run **Sync GitHub Issue and PR Metadata** from the Command Palette or the
security dashboard after the backend is `READY`. Enter the optional
metadata-read token and approve the exact repository write. The command stores
`devdb_sync:v1` in the database. A failed or cancelled run leaves the previous
confirmed page checkpoint durable; rerun the same command to resume.

The sync is intentionally not scheduled. It imports only issues/PRs newer than
the previous durable watermark, so the operator controls GitHub traffic and
token exposure. Updated PRs also refresh bounded file and commit-SHA snapshots.
The extension verifies the PR number, head/base SHAs and expected counts before
and after collection reads. It writes explicit incomplete snapshots when the
GitHub 3,000-file or 250-commit boundary prevents a complete claim.

It does not infer deletions, source freshness beyond the API response,
repository file contents, chat data or vectors. If a record was
deleted or moved on GitHub, handle that separately after inspecting the
source; this sync never guesses a deletion from an absent page.

## Repository snapshot

Run **Snapshot Selected Repository Files** only in a trusted VS Code window.
Select the repository root explicitly and review the count/limit/secret
confirmation. The local command writes `repo_files:<path-hash>` documents and a
`devdb_repo_sync:v1` manifest; interrupted runs resume only when the root and
complete scan hash still match.

Treat the local DevDB as sensitive after this step because source text is now
stored. Do not expose or forward the backend. The public VSIX MCP provider does
allowlist only exact-path `themis_get_repo_file` reads, and the command does not
enable listing or arbitrary MCP queries,
webhook, watch process or remote upload. If a file may contain a credential,
remove it before rerun; binary, dependency/build and common secret-bearing
files are skipped and reported only as counts.

## Reviewed chat summary import

Run **Import Reviewed Chat Summary** and choose either:

- a VS Code export: review suggested same-repository references, enter a stable
  non-sensitive ID, a redacted summary, timestamp and explicit refs;
- a prepared cloud-chat reviewed summary JSON: provide exactly `reviewed_id`,
  `summary`, `created_at`, and `refs`, then attest that the external review is
  complete.

The cloud path does not connect to a provider, discover sessions or fetch
history. In both paths, raw transcript data never reaches DevDB or MCP.

The write is idempotent on the reviewed ID and stores only
`id`, `summary`, `created_at`, and `refs`. No automatic session discovery, cloud connector, graph edges or embeddings are
created. If the review is not adequate, cancel; the operation cannot make the
summary safe on the user's behalf.

For a locally managed, loopback-only instance, the backend manifest can be
inspected without mutating it:

```powershell
curl.exe http://127.0.0.1:28092/entities/devdb_bootstrap:v1
```

The entity response contains the manifest JSON inside its `blob` field. Treat
the manifest as diagnostic evidence, not as a mutable configuration file.

## Failure handling

### GitHub `403` / rate-limit exhaustion

Use **Stop Backend Started by This Window** if the managed process should not
remain active. Wait for the indicated GitHub reset, or rerun setup with a
metadata-read token. Existing writes and the last checkpoint are retained.

### GitHub `429` or transient `5xx`

The importer retries a bounded number of times. If retries are exhausted, rerun
setup. The same page is safe to repeat because entity writes are upserts.

### DevDB HTTP `4xx` or batch failure

Do not delete the instance data. Confirm that the selected server is the
managed loopback instance, verify that it is still healthy and rerun setup.
For an external backend, check its entity write and collection policy
configuration; the extension intentionally does not bypass tenant policy.
An incomplete page is not checkpointed.

### `READY` is rejected after restart

The live backend manifest or stored counts do not match local setup evidence.
Do not enable MCP. Start the correct instance, restore the matching database,
or rerun the same repository import. If the repository must differ, use a new
isolated instance.

### Backend was stopped or VS Code exited

Run setup, choose **Start the last setup installation**, approve the hash
verification and start, then select the same repository. The instance's data
directory is retained. There is no automatic start-on-login service.

## Backup and restore

Stop the setup-owned backend before taking or restoring a backup. Back up the
entire exact instance directory shown in the setup output, including `backend/`,
`models/`, `server.json`, `receipt.json` and `data/`. Keep the backup on trusted,
controlled storage because metadata URLs/titles and future extensions may carry
more sensitive data.

Restore by replacing only that specific stopped instance with a complete backup.
Do not merge directory contents from unrelated instances or edit receipt hashes.
Run **Start the last setup installation** and let setup verify files and
readiness again. An inconsistent restore should fail MCP readiness.

## Rollback and uninstall

For a live rollback:

1. Disable **Read-Only MCP**.
2. Stop the backend started by this VS Code window.
3. Keep or restore the exact instance directory backup.
4. Re-run setup before enabling MCP again.

There is no silent uninstall action. To remove an installation, stop it, review
the exact output path, and delete only that named `backends/instance-*`
directory manually. The extension does not delete shared containers, external
servers, system services, Ollama stores or other instances.

## Known operational limitations

- Full metadata import remains subject to GitHub API availability and rate
  limits.
- A repository can change during import; this is a snapshot assembled in
  creation order, not an atomic GitHub point-in-time view.
- Final counts verify local completeness against the import manifest, not
  against a newly enumerated GitHub count.
- PR files and commits are not hydrated by this bootstrap. Existing hydration
  tools remain separately bounded and may be incomplete under GitHub caps.
- No chat transcript or vector embedding is generated by this release.
- The managed backend is loopback-only and unauthenticated, but other local
  users/processes on the host can potentially reach it. Use host access controls
  and do not expose it through forwarding.
