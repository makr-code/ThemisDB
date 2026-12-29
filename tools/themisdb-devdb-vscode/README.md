<!--
Author: "ThemisDB Team"
Created: "2026-11-27"
Last Updated: "2026-12-29"
Status: "stable"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"

Exact model backend for this documentation update: MAI Code 2 (`mai-code-2`).
-->

# ThemisDB DevDB + Copilot MCP for VS Code

This VS Code extension connects the local development stack end to end:
**VS Code installs and operates the extension, ThemisDB stores the developer
traceability data, an MCP server exposes a bounded read-only bridge, and
GitHub Copilot consumes those tools from Chat.**

**Guided setup provisions one isolated developer database and backend context for
the current repository, while reusing one verified native runtime installation
for repositories that select the same package.** It initializes indexes, imports
a privacy-minimized GitHub metadata snapshot, and proves readiness before MCP
can be enabled. It requires VS Code 1.148 or later. There is no global endpoint
default or fallback; an unconfigured workspace remains explicitly not ready.

## How VS Code, the extension, ThemisDB, MCP, the plugin and Copilot fit together

1. **VS Code** provides the extension host, command UI, local process/storage
   boundary, SecretStorage and the MCP client used by compatible Copilot Chat
   sessions.
2. **The DevDB VSIX** is the installable control layer. It records repository
   registrations in its profile-owned global storage (never workspace-shared
   state), downloads or resumes one approved native runtime, creates one
   repository-specific data directory and endpoint, persists sanitized evidence
   and decides when that repository's database is ready.
3. **ThemisDB** is the data layer. It stores issue/PR metadata, optional
   changed-file and commit snapshots, indexes and the completed-bootstrap
   manifest in its own isolated local data directory.
4. **The MCP subprocess supplied by the VSIX** is the access bridge. It talks
   only to the current repository's registered numeric loopback DevDB origin and exposes eleven
   bounded, read-only traceability tools to the VS Code MCP client.
5. **GitHub Copilot Chat** is the consumer. It may call those tools during an
   explicitly enabled Copilot session and uses the returned stored evidence in
   its response; it does not directly own or initialize the database.
6. **The optional Copilot plugin bundled in the VSIX** is a policy/usage layer,
   not the database or transport. Its hook blocks a small explicit set of
   mutation tool names and its skills/instructions steer evidence handling.
   Making the plugin available does not enable MCP, start ThemisDB, create
   credentials or grant database access.

In short: `VS Code -> DevDB VSIX -> local ThemisDB`; then, after separate
approval, `Copilot Chat -> VS Code MCP client -> read-only MCP bridge -> ThemisDB`.

Stored metadata includes issue/PR numbers, titles, state, labels, links,
timestamps, base/merge metadata, and explicitly parsed closing references.
The import does **not** store issue or PR bodies, comments, authors, changed-file
patches, commit messages, chat transcripts, or embeddings. Optional operator
tools can add bounded changed-file and commit-SHA snapshots.

Copilot access is a separate, explicit opt-in. Results always describe stored
snapshots rather than live GitHub state, and are not an exhaustive audit.
MCP is unauthenticated on the numeric loopback endpoint, so its results may be
sent to the selected Copilot model; review the privacy and security boundaries
before enabling it.

The Marketplace icon was generated with AI for this release; exact model
backend is not verifiable from final document text alone.

DevDB health and traceability operations are **read-only**. Separately
confirmed setup can download/install/start native code and create a database;
model commands write to a selected directory or the Ollama store.
This release is not
production-ready, a production-readiness assessment, a complete E2E plan, or a
source of truth. The local DevDB and GitHub remain authoritative only within
their documented scopes.

Graph traversal and repository-file contents are available only through the
bounded read-only MCP tools above. They do not grant graph mutation, arbitrary
file enumeration, arbitrary AQL, live workspace access or cross-collection
reads.

## Repository isolation and future federation boundary

The registry is authoritative per canonical workspace path. Each registration
has one deterministic numeric-loopback port, one data directory, one setup
state, one runtime identity, and one window-scoped lifecycle owner. Commands do
not scan, enumerate, retry, or fall through to another registration. Collections,
tenant context, bearer tokens, and repository snapshots are never shared.

Cross-repository federation is deliberately not implemented. Any future design
must be a separate, explicitly named opt-in capability with per-repository
consent, bounded query planning, credential isolation, and an auditable result
provenance model. Federation must not add an implicit global collection,
namespace, tenant, scan, fallback, or shared database.

## Current capabilities

- **Regular DevDB routing** is packaged as `themisdb-default-routing` plus
  `themisdb-devdb-readiness`, `themisdb-change-impact`,
  `themisdb-consistency-audit`, and `themisdb-sync-operator`. For explicit
  issue, PR, commit, file-snapshot, impact or consistency questions, Copilot is
  instructed to prefer an already-enabled read-only DevDB MCP source before
  checking current repository or GitHub state. This is routing guidance, not an
  automatic MCP start or permission grant; unrelated coding tasks do not use
  DevDB merely because the extension is installed.
- **Bounded read surfaces** expose four additional read-only MCP tools:
  `themis_graph_traverse` (default graph, maximum depth four),
  `themis_get_repo_file` (exact stored path by SHA-256 key),
  `themis_read_query` (allowlisted count/numeric-page operations, never
  arbitrary AQL; numeric pages are unordered), and `themis_hybrid_readiness` (capability/config diagnosis
  only). Large repository content is hash-verified and may be returned as
  metadata with `content_omitted=true` to preserve the MCP output bound.
  Hybrid and vector search execution remains disabled until model,
  dimensions, chunking/index generation and backend compatibility are
  verified by the host.
- **Runtime skill synergy** keeps the VSIX and ThemisDB-hosted Agent Skill
  catalogs conceptually aligned through matching evidence and change-impact
  workflows. They remain separate package roots and independent host
  activations. Loading a VSIX skill does not load a ThemisDB runtime skill,
  expose a runtime tool, enable graph/vector access, or authorize execution.
  Conversely, ThemisDB runtime skill discovery does not register the VSIX MCP
  server or select its loopback endpoint.
- **Set Up Local Backend and Model** provides the guided setup below. It runs
  only on explicit invocation, never on extension activation or workspace open.
- **Planned: authenticated local inference control** is documented in
  `../../ai_working/DEVDB_VSIX_LOCAL_INFERENCE_CRUD_ARCHITECTURE_PLAN.md`. The
  future capability is a separate opt-in MCP provider for exact model,
  placement, runtime-slot, LoRA, job, and session CRUD. It is not part of the
  current read-only provider, is not available through existing DevDB tools,
  and does not grant local execution, model loading, GPU access, mutation, or
  endpoint discovery. Its design requires authenticated per-repository
  capabilities, explicit destructive consent, productive planner output,
  exact runtime lease verification, idempotency, and local audit records.
- **Download a Hugging Face GGUF File** is an explicit Command Palette action;
  no download happens automatically. Enter a public `https://huggingface.co/`
  repository `resolve` URL ending in `.gguf`, a local directory, a new simple
  filename, an independently trusted SHA-256 and a maximum size (up to
  32768 MiB, i.e. 32 GiB). Review and confirm the source, destination, digest and risks
  before any request. Private repositories, tokens and URL queries are not
  supported. Redirects require HTTPS and a fixed Hugging Face CDN host
  allowlist; other hosts fail closed. The exact CDN hosts include the current
  US/EU LFS and US AWS/GCP CDN names documented in [Hugging Face's download
  documentation](https://huggingface.co/docs/hub/models-downloading#downloading-behind-a-proxy-or-firewall),
  plus the previously used `cdn-lfs.huggingface.co` and
  `cas-bridge.xethub.hf.co`. This direct-file client does not implement the
  Xet reconstruction protocol, and future or unlisted hosts may fail.
  Downloads stream into an exclusive temporary file in the selected directory;
  only GGUF magic bytes (`GGUF`) and a matching SHA-256 allow a file to be
  published, without overwriting existing files. Cancel or failure removes
  the partial file where possible. The destination filesystem must support
  hard links; select a directory not writable by untrusted processes.
  Cancellation racing with final publication may leave the verified final file.
  Check free disk space, provenance, license and model safety;
  the checksum only proves equality to the digest you supplied, and the magic
  bytes do not validate the rest of the format or compatibility.
- **Pull a Model into the Local Ollama Store** asks for a strictly validated
  lowercase model name and a port, then shows the numeric loopback endpoint,
  model, existing Ollama-managed store (its path is unknown), and risks in a
  confirmation dialog. Only after approval does it send `POST /api/pull` to
  `127.0.0.1`; it does not send credentials or follow redirects. Trust the
  local listener: Ollama itself may use external networks and change existing
  model tags or store contents. This extension cannot enforce a download size
  limit or independently verify the model's SHA-256. A server `success` status
  is reported as Ollama's report, not independent integrity verification.
  Cancellation closes the request but server-side work or partial store
  changes may continue; errors do not imply rollback.
- Neither command installs or loads a model in ThemisDB or a container;
  neither establishes compatibility, full format validity or inference readiness.
  Choose a suitable `models` directory yourself only after checking your
  deployment's path, mounts and configuration. An Ollama `/api/pull` stores
  data in Ollama, not a directly usable ThemisDB GGUF. A separate verified
  export or copy, mount and ThemisDB configuration are required; these may
  cross container or host boundaries; this extension performs none of them.
  This limitation applies to the two standalone model commands above; the
  guided native setup separately configures its pinned optional model.

## Guided local setup (release 0.1.23)

**Known release blocker (verified 2026-11-30):** the published Windows
`v2.4.0-alpha` package includes Windows OS DLLs. A real network-disabled
Windows Sandbox startup failed with `0xC0E90002`; Code Integrity event 3077
identified the bundled `bin/bcrypt.dll`, with event 3004 reporting that its
image integrity could not be verified. **VSIX 0.1.19 rejects these packages
before native start or GGUF download.** Use a corrected official package.
Do not remove DLLs, disable application
control, or interpret a matching download checksum as runtime compatibility.

Open the extension's **Get started** walkthrough or run
**ThemisDB DevDB: Set Up Local Backend and Model** from the Command
Palette. It is also available from **Open Security and Capabilities**.

1. Setup identifies the single current workspace repository and one explicit
   `OWNER/REPO`. Multi-root workspaces and missing registrations fail closed;
   another repository's endpoint is never guessed.
2. Choose **Install/reuse a local backend runtime** in a trusted, local
   desktop window. Remote SSH, WSL and development-container windows cannot
   provision or start backends. GitHub lookup requires approval. Select the
   GitHub latest release or one of ten recent published releases explicitly;
   alpha/nightly tags remain marked preview even if GitHub's prerelease flag
   is false. No silently selected older release or platform fallback is used.
3. Select **Backend only** or the optional **TinyLlama smoke-test model (CPU)**.
   The VSIX derives a deterministic port for this repository, skips registered
   or occupied ports without touching their listeners, and stores the result
   with that repository's identity. The binary is shared only when its package
   identity matches; the data/config directory and managed process remain
   repository-specific.
   Review the exact release URL, size, GitHub asset SHA-256, destination,
   optional pinned Hugging Face URL/digest and license before installation.
4. Approve **Start and verify** separately if you want to run the installed
   executable. The window waits up to 120 seconds for health/version.
   With the optional model it additionally sends one fixed, non-sensitive
   eight-token inference request, with a 120-second request timeout.
   A failed start/check stops that window's process and retains installed
   files/data for diagnosis. MCP compatibility must also succeed before the
   setup is recorded as healthy.
5. Optionally provide a GitHub metadata-read token for
   the full import, and approve the exact privacy scope. The token is held only
   in extension memory for the active import; it is never persisted, logged or
   forwarded to ThemisDB. Setup creates the issue/PR title and lookup indexes,
   imports issue and PR metadata page by page, persists a backend checkpoint
   after each confirmed batch and verifies final collection counts before the
   state advances to `READY`. No global URL setting is changed. MCP still
   requires a separate explicit enablement.
6. To bring the metadata forward after development activity, run **Sync GitHub
   Issue and PR Metadata**. This explicit opt-in sync starts from the durable
   `updated_at` watermark, resumes interrupted pages, updates existing issue/PR
   upserts and does not run in the background.

The setup state is persisted in explicit, independently recorded phases:
`NOT_INSTALLED`, `REVIEWED`, `INSTALLED`, `HEALTHY`, `READY`, and `MCP_ENABLED`.
A setup cannot skip a phase. The manifest records the reviewed origin and
available package, release, source, package digest, executable/configuration
digests, exact healthy server and DevDB MCP compatibility evidence, plus the
completed repository, schema version and issue/PR counts. MCP enablement is accepted only for the recorded ready origin while the live
compatibility and bootstrap manifests and their stored counts still match.
Disabling MCP returns the state to `READY`; changing the origin invalidates
the state and fails closed to `NOT_INSTALLED`. Setup state is stored inside this
workspace repository's registration, not in one profile-wide single-backend
record.

Use **Show Sanitized Setup State** or the matching button in **Open Security
and Capabilities** to write the allowlisted state manifest to the extension
output channel. The manifest intentionally omits bearer tokens, secret storage,
GitHub tokens and credentials.

## Out-of-box GitHub bootstrap

The guided bootstrap is self-contained in the VSIX and does not require Python,
`gh`, a workspace clone or inherited GitHub credentials. It uses only
`https://api.github.com/repos/...` and the loopback DevDB origin. A token is
recommended for large repositories because unauthenticated GitHub access has
low hourly request limits.

For each approved repository, DevDB stores:

- issues: number, title, state, labels, GitHub URL and creation/update timestamps;
- pull requests: the same core metadata, base branch, merge status/commit,
  and same-repository closing references parsed from the in-memory body;
- a `devdb_bootstrap:v1` manifest with repository, schema/checkpoint state,
  progress phase, and final issue/PR counts.

The bootstrap does **not** store issue/PR bodies, comments, authors, changed
file paths, commit messages, chat transcripts, patches or embeddings. Existing
PR file/commit hydration remains a separately documented pilot capability.
`READY` means the current bounded metadata tools have a complete persisted
metadata snapshot for the selected repository; it does not claim GitHub
freshness, complete code/change history or semantic-search quality.

Writes use atomic entity batches and an idempotent upsert key. After each
successful page, the backend manifest advances its next-page checkpoint.
Cancellation, GitHub rate limiting, network failure and DevDB write failure
leave confirmed pages and the checkpoint in place. Restart **Set Up Local
Backend and Model**, select the same instance and same repository, and provide
a token again if needed. A completed manifest can be checked and reused without
re-fetching. A different repository is rejected instead of mixing data. Setup in
the other workspace creates only its own isolated DevDB registration and data
directory; it may reuse the same verified runtime binary.

## Incremental GitHub synchronization

After bootstrap, **Sync GitHub Issue and PR Metadata** performs a bounded
incremental refresh without re-importing the full history. It:

- fetches issues and pull requests sorted by `updated_at` descending;
- stops at the previous durable watermark;
- writes only newer records with stable `issues:<number>` and `prs:<number>`
  keys;
- refreshes changed PRs' `pr_file_sets` and `pr_commit_sets` from verified
  before/after GitHub identities, so the snapshot metadata matches the refreshed
  `head_sha` and `base_sha`;
- records `files_complete: false` or `commits_complete: false` explicitly for
  GitHub's 3,000-file and 250-commit limits instead of claiming completeness;
- persists `devdb_sync:v1` after every successful page, including phase, page,
  counts, watermark and completion timestamp;
- resumes an interrupted sync from that phase/page instead of restarting;
- keeps the optional token only in memory for the active command.

The first sync deliberately uses the bootstrap start timestamp as its
watermark, so records changed while the full bootstrap was in progress are
refreshed rather than lost. Later syncs use the prior successful sync start
time. The flow updates issue/PR metadata and bounded PR path/SHA snapshots, but
does not add repository file contents, chat transcripts, authors, bodies,
comments, embeddings or graph edges.
It is manually invoked; the extension does not silently contact GitHub in the
background.

## Explicit repository snapshot ingest

Run **Snapshot Selected Repository Files** after the backend is `READY`.
Choose the trusted root registered for the current workspace and confirm the
exact write. Other roots are rejected. The VSIX scans the registered root
without following symlinks and writes privacy-bounded
`repo_files:<path-hash>` snapshots into the local DevDB. It stores relative
paths, SHA-256 content hashes, UTF-8 text and byte sizes. Stable keys make
reruns idempotent; changed files are replaced and removed files become
tombstones without retaining the prior content.

The scanner excludes VCS/dependency/build/cache directories and common
credential/private-key files, skips binary and known high-confidence secret
material, and enforces 10,000 files, 256 KiB per file and 50 MiB total.
`devdb_repo_sync:v1` records the source-root fingerprint, exact scan identity,
completed batch checkpoint and per-path hashes. A resumed scan is accepted only
when the same root and scan identity are still present; a different root is
rejected.

Repository contents stay in the local DevDB. Copilot can request only one
explicit path through the read-only SHA-256-key `themis_get_repo_file` tool;
the operation is bounded, hash-verified and may omit content above the MCP
output limit while retaining verified metadata. There is no collection listing
or arbitrary `repo_files` query through this tool. This is a snapshot ingest
workflow, not live file watching and not proof of Git provenance or GitHub
freshness.

## Explicit reviewed chat summary ingest

Run **Import Reviewed Chat Summary** for either one explicitly selected VS Code
`Chat: Export Chat...` JSON export or a separately prepared cloud-chat reviewed
summary JSON. The VS Code path inspects request/response text locally to suggest
at most 32 explicit same-repository GitHub issue/PR URLs, but does not return or
persist the transcript. The cloud path accepts exactly `reviewed_id`, `summary`,
`created_at` and `refs`; it never contacts a cloud provider or reads a cloud
session history. The operator must review and attest both paths before writing.

A separate confirmation attests that no raw transcript, secret or personal data
is included. ThemisDB receives only the stable `chats:<sha256(id)>` key plus
`summary`, `created_at` and `refs`; replay is idempotent. The published
read-only MCP does not expose chats. The extension does not discover VS Code or
cloud sessions, authenticate to cloud chat providers, or automatically upload
conversations.

See the [operator bootstrap runbook](BOOTSTRAP_RUNBOOK.md) for prerequisites,
readiness diagnostics, retry, rollback, backup/restore and uninstall.

### Installation, model and lifecycle boundaries

- The installer selects exactly one digest-bearing portable Community ZIP
  (`win32/x64`) or tar.gz (`linux/x64`, `linux/arm64`, `darwin/x64`,
  `darwin/arm64`) matching the selected host. Availability depends on release
  assets; unsupported platforms, missing digests and ambiguous matches fail
  explicitly. This is not a promise that all release/platform pairs work.
  Current live metadata inspection found a Windows-only package in GitHub's
  latest `v2.4.0-alpha`; a recent nightly also has Linux x64/arm64 tarballs.
- Packages are limited to 2 GiB and stream through HTTPS allowlisted GitHub
  asset hosts with a SHA-256 check. The digest is obtained from the same
  official GitHub release channel, **not an independent signature**.
  No GitHub/Hugging Face token, proxy credentials or workspace secrets are
  sent. Downloads do not invoke a system installer or install dependencies.
- Each attempt uses a new `backends/instance-*` directory in the extension's
  VS Code global storage, outside the workspace: `backend/`, `models/`,
  `server.json`, `receipt.json`, and runtime `data/`. The parent path is shown
  before approval; the exact installation path is written to the output
  channel. Existing services, containers, installations and datasets are not
  replaced. A pre-install free-space check reserves the package size plus
  6 GiB extraction budget plus the optional 700 MiB model download budget.
- Extraction accepts regular files/directories only, with bounded expanded
  size (6 GiB) and count (50,000 entries). Traversal, Windows streams/device
  names, case-insensitive duplicate entries and links are rejected. A release
  requiring symlinks or extra platform libraries can therefore fail rather
  than being silently modified or installed system-wide. Archive dependencies
  are bundled in the VSIX with third-party license notices.
- Since 0.1.19 the archive bundle consumes the canonical
  `cmake/packaging/WindowsRuntimePolicy.cmake` OS-DLL list at build time.
  Windows ZIP admission and existing-installation discovery reject those
  names case-insensitively, including copies nested below `bin/`, while
  preserving legitimate VC and third-party runtimes. No independent broad
  DLL denylist or runtime policy fallback is maintained. An affected new
  attempt is cleaned up before the optional model download; an old completed
  installation is left intact but cannot be resumed through setup.
  A native exit of `0xC0E90002` also reports an actionable application-control
  error rather than only a decimal exit number.
- The optional model is the repository's CI-pinned TinyLlama 1.1B Chat Q4_K_M
  at Hugging Face revision `c1d7cb837a660d93ba28f936efb148591bfba3e9`,
  SHA-256 `9fecc3b3cd76bba89d504f29b616eedf7da85b96540e490ca5824d3f7d2776a0`.
  The preset requires at least 4 GiB total and 2 GiB currently free RAM,
  uses CPU only and a 2048-token context, and disables backend auto-downloads.
  These are conservative admission checks, not a performance or memory-use
  guarantee. Review the linked model card/upstream license terms.
  TinyLlama is a basic smoke-test choice, **not** a coding-quality, Gemma,
  GPU/VRAM auto-selection or useful embedding recommendation.
- The config binds HTTP to `127.0.0.1`; the child environment excludes
  workspace credentials and `THEMIS_*` overrides, sets the gRPC host to
  loopback, and does not permit insecure gRPC. The managed process receives
  exactly the local single-tenant entity-write mode needed by guided bootstrap;
  no parent `THEMIS_*` value is forwarded. No degraded-build or insecure
  HSM override is added. A release missing required runtime features may
  refuse startup; setup reports this instead of weakening those checks.
  Native code runs as the user, **not in a sandbox**. Loopback HTTP is
  unauthenticated and reachable by other local users/processes. The backend
  may perform its own external I/O; no OS-level egress isolation is claimed.
- **Stop Backend Started by This Window** signals only that window's owned
  child process, never an existing listener or a process recovered by PID.
  Process cleanup atomically clears only the exact extension owner and child
  PID; an owner acquired by another window after the stop is left unchanged.
  Normal deactivation sends a stop signal; host crashes or forced termination
  may leave a process behind. There is no system service or auto-start task.
  **Start the last setup installation** explicitly rechecks the executable,
  config and optional model hashes, reuses that instance's data, and asks for
  start approval again. No automatic update/migration is performed.
- Cancel/failure before installation completes removes only the newly
  allocated attempt directory; cleanup failures are surfaced. After a
  completed installation, files/data remain on start failure or cancellation.
  If the host crashes after the canonical receipt is complete but before its
  runtime identity reaches the registry, a later setup revalidates that exact
  repository/release/package, executable, config and optional model, then
  publishes the installation identity without downloading or replacing files.
  Incomplete or mismatched contexts are refused explicitly and never adopted
  or deleted. Unfinished directories are not otherwise treated as installed
  backends or removed on the next launch.
  To remove them, stop the owned backend, review the exact output path and
  delete only that specific instance directory manually. No uninstall action
  silently deletes user data. The installer does not manage Docker or Ollama.

**Evidence boundary:** focused tests exercise the real archive readers,
download integrity/redirect/cancellation rules, configuration, receipt
verification, occupied-port refusal, spawn failure and wizard approval gates.
An additional 2026-11-30 probe used the compiled release lookup, downloader and
archive reader against the actual official
`ThemisDB-COMMUNITY-2.4.0-alpha-windows-x64.zip` (109,992,129 bytes),
verified GitHub's SHA-256
`dea91ea4b4956f1bb8583e4d92abeb80dc184393ce6398f79c2b684f7e7af3d0`,
and found exactly one `bin/themis_server.exe`. The temporary extraction was
removed without launching the executable or touching any existing DevDB.
Two subsequent fresh, network-disabled Windows Sandbox attempts did launch
that unmodified official package using the compiled 0.1.18 runtime, new
guest-only data/config and loopback ports. Both terminated before health
became reachable with `0xC0E90002`; guest Code Integrity events 3077/3004
identified the packaged `bcrypt.dll`. The owned process was no longer
running and only each probe's own Sandbox session was stopped. No protection
was disabled and no existing host backend/data was changed.
The compiled 0.1.19 admission check was then exercised against the actual
affected package and rejected its OS DLLs without starting native code.
No full GGUF was downloaded or loaded because the backend prerequisite failed.
Health/version and a successful token-generating inference, if obtained
by the user, still do not establish complete traceability API compatibility,
model identity attestation, semantic-retrieval quality or Copilot Chat E2E.
The packaged-host and live-pilot evidence below predates this setup feature.

## Additional traceability and Copilot capabilities

- **Open Security and Capabilities** opens a VS Code webview with the current
  release's safety limits and buttons for existing commands. Opening the panel
  sends no requests; each button invokes the existing command and its approval
  prompts. This webview is not a Copilot SDK canvas or an agent-facing tool.
- The VSIX contributes the `themisdb-traceability`,
  `themisdb-codeql-snapshot`, and `themisdb-vsix-skill-authoring` skills, a
  task-relevant evidence instruction, and the `/themisdb-review-pr` prompt to
  compatible Copilot Chat sessions. The authoring skill is specifically for
  this VSIX's Copilot Chat skills; it does not create repository or runtime
  SkillRegistry packages.
  Customizations guide the model; they are not access controls and do not
  enable MCP servers, grant permissions, or guarantee that the model uses them.
  Availability depends on the VS Code version, harness and user settings.
  For a scan warning that must be visible independently of model output, use
  **Scan PRs for an Issue (Partial Snapshot)** from the Command Palette.
  The skill directs the agent to this UI path but cannot invoke or attest to it.
  An isolated VS Code 1.148 Chat test of preview 0.1.8 found both skills and
  the instruction in the customization catalog. Explicit slash invocations
  passed the prompt, skill and instruction text to a local synthetic model.
  This does not verify automatic skill selection or model compliance; the
  test's local proxy was not an OS-level network sandbox.
- **Make Optional Copilot Plugin Available** asks for confirmation before
  exposing the bundled plugin in this window. Review it before confirming:
  VS Code may enable it in Copilot immediately, without a second approval.
  Check its status in Copilot and start a new session. It contributes an experimental
  `themisdb-traceability-evidence` SDK canvas and a `preToolUse` hook. The
  canvas holds only explicitly supplied issue/PR numbers and categorical
  observations in memory. It does not access DevDB or verify evidence; its
  browser view is separate, and displays observations only after the user
  manually pastes an action result. No board data is persisted.
- The optional hook runs on Copilot tool calls and requires `node` on the
  runtime host's PATH. It denies exactly `themis_put_entity`,
  `themis_put_entities`, `themis_create_edge`, `themis_vector_insert`, and
  `themis_vector_persist`, either unqualified or prefixed `themisdb-devdb-`;
  this also blocks vector save. It does not examine tool arguments. Other
  namespaces, shell, direct HTTP and other clients are not protected; hook
  timeouts may also fall through. It is not a security or conflict-protection
  boundary. The extension's read-only MCP restrictions remain independent.
- Plugin and canvas availability depend on the Copilot harness, policy and
  VS Code support. In an isolated SDK host, the runtime bundled with VS Code
  1.148 discovered the canvas and successfully opened it, ran its actions and
  reopened it with its in-memory state. The same isolated runtime ran the
  hook, denied a synthetic `themisdb-devdb-themis_put_entity` MCP call, and
  allowed a synthetic read tool. In a separate isolated VS Code Chat UI test
  of preview 0.1.7 using a local synthetic model, canvas actions, reopening
  and manually displaying pasted data worked. The mutation hook was not
  tested through the Chat UI. Copilot CLI 1.0.61 did not discover the canvas.
- **Withdraw Optional Copilot Plugin** removes the extension's plugin
  contribution from this window. A previously started session may retain
  hooks; start a new Copilot session to stop them. No plugin or hook is
  enabled automatically when the extension is installed. Once exposed after
  confirmation, VS Code may enable the plugin automatically.
- **Check Local DevDB Health** makes explicit `GET /health` and `GET /version`
  requests. The output distinguishes both endpoints reachable, partial response,
  and unavailable; reachability does not imply readiness.
- **Trace a PR (Read Only)** makes `GET /entities/prs:<number>`,
  `GET /entities/pr_file_sets:<number>`, and
  `GET /entities/pr_commit_sets:<number>`, using the document contract read by
  the adapter's `themis_trace_pr` MCP tool. It supports a caller-selected
  offset and page size (1–100).
- **Scan PRs for an Issue (Partial Snapshot)** asks for explicit confirmation,
  then makes one credential-free read-only scan of a caller-selected page. It
  prints the caveat in the extension output channel and shows it directly in
  VS Code, independently of any Copilot/model summary. The page limit does not
  bound server-side PR reads; GitHub freshness and global completeness are not
  established.
- Missing PR metadata is shown as `not_imported`, not as an empty or nonexistent
  GitHub PR. Missing file/commit snapshots remain separately `not_imported`.
  Invalid or incomplete stored snapshots fail closed.
- The result labels `fixes` as parsed closing references only, compares file
  and commit snapshot head/base SHAs when both are present, and always states
  that freshness against GitHub is not checked. File paths are PR-level, not
  commit-level.
- Imported `prs.fixes`, `pr_file_sets.files`, and `pr_commit_sets.commits`
  may be native arrays or JSON-encoded array strings. The client decodes
  these specific fields with strict JSON validation; malformed encodings,
  duplicate keys, and non-array values are rejected. The fixed AQL scan
  similarly validates `fixes` and marks invalid rows unverifiable.
- `themis_analyze_pr_path_scope` accepts only one explicitly selected PR number
  and makes one bounded `GET /entities/pr_file_sets:<number>`. It counts unique
  `file.path` values and `previous_path` rename endpoints in that stored
  snapshot: exact `src/` prefix, exact `tests/` prefix, and exact `docs/` prefix
  plus `.md` or `.markdown` suffix (all case-sensitive). It returns counts and
  these rules, not paths. Missing, invalid, oversized, internally inconsistent
  (including count-detectable truncation), or not-marked-complete snapshots
  return `unverifiable` without counts.
  Repeated current-path entries are valid only as one `added` and one
  `removed` entry.
  Counts are mechanical observations only—not evidence of missing tests/docs
  or a defect—and establish neither GitHub freshness nor completeness beyond
  the stored snapshot.
- An optional bearer token can be entered through a password prompt and stored
  in VS Code `SecretStorage` under the exact normalized origin and a namespace
  generated in the VS Code profile's global state. For every operation with a
  stored token, a modal prompt names that origin and requires an explicit
  choice to send the token or proceed without it; cancelling sends nothing.
  Tokens are not stored in workspace settings or printed to the output channel.
  Verify that the intended service is listening before approving token use:
  a different local process can reuse a port.
- **Enable Unauthenticated Read-Only MCP** explicitly offers an extension-provided
  stdio MCP server to compatible VS Code Copilot sessions. It exposes only
  `themis_health`, `themis_get_entity`, `themis_trace_pr`, `themis_analyze_pr_path_scope`,
  `themis_trace_issue`, `themis_scan_issue_prs`, `themis_suggest_issue_prs`,
  and `themis_get_entities`,
  implemented with the bounded read-only client. `themis_get_entity` reads one
  exact numeric key from the allowlisted issue, PR, PR file-set, and PR commit-set
  collections; its response is capped at 60,000 bytes, and it does not list
  records or accept query text. It never reads the extension's SecretStorage or
  sends a bearer token; authenticated DevDBs are not supported over MCP.
  `themis_get_entities` reads 1–8 selected numeric keys from one allowlisted
  collection using sequential fixed GETs under one overall request timeout.
  Each response and the complete MCP result are capped at 60,000 bytes; any
  failed read fails the whole call. It does not list collections or execute
  caller-supplied query text. The definition is bound to the exact workspace
  repository and is withdrawn immediately when workspace folders are added,
  removed, or replaced, or when routing-relevant configuration changes.
  Enabling or resolving the provider never falls through to another
  repository. A running MCP subprocess already retained by the host cannot
  be forcibly terminated by this extension; withdrawal removes its definition
  and availability, but the host's MCP controls must be used to stop a process
  it continues to retain.
- Removed global `themisdbDevdb.baseUrl` settings are diagnosed once and
  ignored. The old value is never used as an endpoint, migrated, or routed;
  users must explicitly run setup for the current repository.
- **Enable CodeQL Snapshot Read-Only MCP** separately selects one SARIF file
  and a trusted Python 3.10+ executable, then requires modal approval. Its
  `themis_codeql_findings` tool exposes at most five findings per page from the
  selected snapshot. `themis_codeql_match_paths` counts exact, case-sensitive
  matches for 1–20 explicitly supplied repository-relative paths, such as
  paths from a stored PR trace. It considers primary locations only, reports
  unresolved locations separately, and does not check repository identity,
  revision equality or snapshot completeness. A zero count is not evidence that
  a file is safe or has no findings. `themis_codeql_path_graph` returns a
  transient graph of selected file paths and matching primary findings, with
  at most five edges per page and snapshot-scoped IDs. It does not create PR
  edges or persist data to the graph database. These tools do not access DevDB
  or GitHub and omit SARIF messages and code flows. Rule IDs, paths and other returned metadata may be sensitive,
  untrusted, or sent to the selected Copilot model. The selected file and
  executable must be trusted; rejecting UNC paths does not establish that a
  mapped drive or symbolic link is local. The snapshot is read at server startup,
  and is not checked against GitHub or verified as a defect. Do not rely on a
  separate approval prompt for each call: Copilot runtimes may automatically
  allow tools declaring `readOnlyHint`, subject to their own policy.
  Use **Disable CodeQL Snapshot Read-Only MCP** to withdraw the definition;
  after a window restart it must be enabled and approved again. Existing host
  processes and model data handling are outside this extension's control.
  Withdrawal does not guarantee process termination or revoke access or
  credentials; check and stop running or forwarded servers in the host's MCP
  controls.
- `themis_trace_issue` checks only 1–20 distinct caller-selected PR numbers
  for exact stored `fixes` references to the requested issue. Missing records,
  invalid records, read errors and candidates not checked after a read error
  are explicit; `selected_scan_complete` is false unless every candidate was
  valid and checked. Reads are sequential, not an atomic snapshot. Coverage is
  `caller_selected_only` and GitHub freshness is never checked.
- `themis_suggest_issue_prs` searches the existing `prs.title` BM25 fulltext
  index using the imported issue title and checks exact stored `fixes`
  references on at most 20 returned PRs. It never creates an index, runs AQL,
  falls back to the collection scan, or sends credentials. The index may omit
  documents written before it was created; title candidates are only a
  non-exhaustive suggestion set. Exact checks cover only returned candidates,
  reads are not an atomic snapshot, and GitHub freshness is not checked. A
  missing index is an error, and an empty result does not prove that no PR
  references the issue. The result limit bounds returned candidates, not the
  server's posting-list traversal, scoring cost, or total request work.
- `themis_scan_issue_prs` takes a positive safe issue number, an offset from
  0–10,000 (default 0), and a limit from 1–50 (default 20). It sends exactly
  one fixed, generated read-only AQL `POST /query/aql` per call. Each page
  can read **all PRs server-side** before applying the limit, so use it only
  when that load is acceptable. No caller-supplied query or path is accepted.
  Results cover one unordered page with no stable snapshot, global
  completeness, issue-existence or GitHub-freshness guarantee. Empty pages and
  pages with unverifiable rows return MCP `isError`; missing/null `fixes`
  can indicate an old runtime or invalid stored record. Never infer that a
  link is absent from a page, an error, or sequential pagination. Every result
  includes `user_notice`, a concise warning to preserve in any user-facing
  summary; the tool description explicitly asks the model to repeat it, and
  the MCP returns it again as a separate text block. This makes the limitation
  more visible to clients, but cannot guarantee that every model follows the
  instruction in its final answer. MCP clients must tolerate multiple text
  blocks; SDKs may concatenate them, so parse the JSON block rather than the
  entire normalized text as JSON.

This release does **not** create or traverse graph edges, unlock graph writes,
read or write vectors, run arbitrary AQL, import data, start/stop Docker, or contact
GitHub. The direct commands issue only documented GET requests; the DevDB MCP uses
exact-entity GETs, the fixed read-only AQL scan, and the fixed indexed fulltext title search POSTs.
The separate CodeQL MCP reads only its selected snapshot. Redirects are rejected. Only `localhost`,
`127.0.0.0/8`, and `[::1]` HTTP(S) base URLs are accepted.
Responses are read incrementally and rejected above 2,000,000 bytes (60,000
bytes per direct `themis_get_entity` or `themis_get_entities` item response;
the complete multi-entity MCP result is also capped at 60,000 bytes; 262,144 bytes per issue-trace
entity, PR path-scope snapshot, scan response, or indexed title-search response).
Issue tracing, PR path-scope analysis, scanning, and
title candidate search additionally reject invalid
UTF-8, duplicate JSON keys, and JSON nesting deeper than 256 levels; path-scope
analysis validates the stored file-snapshot contract, while issue tracing and
scanning validate closing-reference metadata.
HTTP error
responses report the status code but never log server-supplied error text.

## Run and test locally

From a repository checkout, use VS Code 1.148+ and Node.js 24 to build, test
and package. The test scripts are not included in the VSIX.

```powershell
cd tools\themisdb-devdb-vscode
npm ci
npm test
```

For the focused provider-to-process integration test, using installed local
dependencies and no live pilot:

```powershell
node .\node_modules\typescript\bin\tsc -p .
node --test .\dist\test\providerProcess.test.js
```

The test activates the extension with a synthetic VS Code API and simulated
approval, launches the actual MCP subprocess using the published definition,
and exchanges stdio MCP messages with a synthetic numeric-loopback HTTP
fixture. It verifies read-only tool discovery, a rejected write, selected reads,
batch failure without partial output, absence of authorization headers, and
definition withdrawal. It also checks that a process already launched by the
test remains usable after withdrawal: withdrawal alone is not process
termination or access revocation. The definition uses this test's Node
executable, not the VS Code Electron executable. The child gets a minimal
environment with synthetic inherited token and Node-option values overridden by
the definition.
On 2026-11-30 both commands passed (one test). This is not an OS-level network
sandbox, VS Code Extension Host, packaged-VSIX, real ThemisDB, or Copilot Chat
evidence; no natural-language or CRUD E2E is established.

For an **optional offline plugin integration smoke test**, use Node.js 24 and
provide absolute paths to a mutually compatible Copilot SDK entry point,
runtime executable and extension bootstrap from an existing installation:

```powershell
node scripts\offline-plugin-smoke.cjs --sdk "<absolute path to SDK index.js>" --runtime "<absolute path to runtime executable>" --bootstrap "<absolute path to extension bootstrap.mjs>"
```

This does not run as part of `npm test` and installs nothing. It starts the
supplied runtime with an isolated disposable profile under this extension
directory, disables config discovery, authentication and telemetry, uses only
synthetic data and a local stdio MCP server, and stops its sessions and runtime.
It checks Canvas discovery, opening, actions, reopening with state, closing,
and synthetic MCP mutation denial versus a plugin-free control and an allowed
read. On Windows the hook is loaded from a temporary path longer than 260
characters to exercise the short working-directory configuration. Permission
approval is restricted to the two synthetic MCP tools.
The test configures offline mode and loopback-only proxy endpoints; these are
not an OS-level network sandbox. It never requests model inference or connects
to DevDB. It tests the SDK/runtime integration, not the VS Code Chat UI or a
packaged VSIX. SDK internals and compatible entry-point locations vary by
installation, and abrupt forced termination can prevent cleanup.

For an opt-in, read-only MCP protocol test against the existing traceability
pilot, start the pilot separately and run:

```powershell
$env:THEMIS_DEVDB_LIVE_PILOT = "1"
npm test
Remove-Item Env:THEMIS_DEVDB_LIVE_PILOT
```

The test defaults to `127.0.0.1:28091`; set `THEMIS_DEVDB_LIVE_URL` to
choose another numeric-loopback origin. The selected unauthenticated instance
must contain the imported Issue 66 and PR 67 snapshots (17 files, 6 commits).
The test fails when that fixture is unavailable or changed; it never creates
data. The test starts
the compiled MCP server and checks its live read-only protocol, not the VS Code
extension host or an actual Copilot conversation. Without the opt-in variable,
the live test is skipped.

On the restored local checkpoint at `127.0.0.1:28092`, this opt-in MCP test
passed for Issue 66 and PR 67, including the 17-file and 6-commit snapshots
and matching head/base SHAs. This observation does not establish GitHub
freshness, complete import coverage, or Copilot extension-host E2E behavior.

On 2026-11-29, the opt-in suite passed against the pilot on
`127.0.0.1:28091` (76 tests passed, none skipped). It also exercised
`themis_get_entities` for Issue 66. PR 67 returned the stored 17-file and
6-commit snapshots with matching head/base IDs. This is a selected live MCP
protocol check, not a VS Code extension-host or Copilot conversation E2E test.

Open this directory as a VS Code workspace and press **F5** to launch the
Extension Development Host. The extension activates on command use; it does not
make startup network requests.

To package an internal VSIX locally without publishing it, run:

```powershell
npm run package -- --out .\themisdb-devdb-preview.vsix
```

The pinned `@vscode/vsce` tool compiles via `vscode:prepublish` and excludes
dependencies. The `.vscodeignore` allowlist includes the manifest, README,
repository license, compiled runtime JavaScript, and the three CodeQL Python
runtime files; the focused tests check this file list and the license bytes.
The bundled CodeQL server is also exercised with a synthetic SARIF snapshot
over stdio. An isolated VS Code extension-host test invokes the CodeQL tool
through VS Code's MCP client using synthetic data; file selection and approval
are simulated. A separate SDK test in a Docker container with networking
disabled invoked the packaged server against synthetic SARIF; explicit tool
and server deny rules worked. A local synthetic model also requested the
CodeQL tool, received its synthetic result and completed a response; a deny
rule blocked the call. In that runtime, `readOnlyHint` skipped the per-call
permission callback. This is not a VS Code Chat UI or consent test.
An actual Copilot conversation is not yet verified. Isolate
both the VS Code profile and `COPILOT_HOME` when running host tests: a separate
VS Code profile alone does not isolate Copilot's own configuration.
The package is not installed or published by this command.

Repository CI uses a separate VSIX-only pipeline,
`.github/workflows/release-devdb-vscode.yml`. A successful `develop` build
that touches the extension runs `npm ci`, `npm run build`, all focused tests,
packages the VSIX, verifies its identity/digest and automatically publishes
the exact artifact as a stable Marketplace release through OIDC. Automatic
publication runs nightly at 03:00 UTC; ordinary pushes do not publish. Each runner
derives a unique version from the checked-in extension version plus the
GitHub run number and attempt; that CI-only change is not committed. A build,
test, artifact or Marketplace authentication failure stops the release. This
pipeline does not depend on the ThemisDB CMake/CTest or Docker release
matrices, and no API token is stored in the repository.

## License

The extension uses the repository's **MIT License with Government Clause**,
not the standard MIT license. The package manifest identifies it as
`LicenseRef-ThemisDB-Government-Clause`, and the accompanying `LICENSE` is
an unchanged copy of the repository root license. This identifier is a local
LicenseRef, not a standardized SPDX-listed license.

## Configuration and commands

| Setting / command | Purpose |
| --- | --- |
| `themisdbDevdb.requestTimeoutMs` | Per-request timeout, default 15 seconds, range 1–60 seconds. |
| `ThemisDB DevDB: Download a Hugging Face GGUF File` | Confirm a public source, local destination, trusted SHA-256 and size limit before downloading; does not load ThemisDB. |
| `ThemisDB DevDB: Pull a Model into the Local Ollama Store` | Confirm model and loopback endpoint before invoking Ollama; no GGUF export or ThemisDB load. |
| `ThemisDB DevDB: Enable Unauthenticated Read-Only MCP` | Explicitly approve the current numeric loopback origin and offer the MCP server to compatible connected Copilot sessions. |
| `ThemisDB DevDB: Disable Read-Only MCP` | Withdraw this window's server definition; check running and forwarded servers in the host's MCP controls. Withdrawal is not termination or revocation. |
| `ThemisDB DevDB: Enable CodeQL Snapshot Read-Only MCP` | Select one SARIF file and trusted Python executable, then explicitly approve the read-only server. |
| `ThemisDB DevDB: Disable CodeQL Snapshot Read-Only MCP` | Withdraw this window's CodeQL server definition; check running and forwarded servers in the host's MCP controls. Withdrawal is not termination or revocation. |
| `ThemisDB DevDB: Check Local DevDB Health` | Explicit GET health and version check. |
| `ThemisDB DevDB: Trace a PR (Read Only)` | Prompt for PR number, offset, and page size; issue GETs only. |
| `ThemisDB DevDB: Scan PRs for an Issue (Partial Snapshot)` | Confirm one credential-free page scan, then show its partiality caveat directly in VS Code and the output channel. |
| `ThemisDB DevDB: Store DevDB Bearer Token` | Store an optional token for the current origin and profile namespace in VS Code SecretStorage. |
| `ThemisDB DevDB: Clear Stored DevDB Bearer Token` | Remove the token for the current origin and the unused legacy unscoped token. |

The previous unscoped token is not automatically used or migrated. Re-enter it
for the current repository registration if needed. Clearing a token removes
only that registration's origin-scoped token (and the old unscoped token); no
other repository's credentials are read or cleared.

For the direct REST commands, use the adapter's documented `THEMIS_DEVDB_BEARER_TOKEN` policy: the token is
sent only to the explicitly approved loopback origin and redirects are refused. Configure the
intended database explicitly; each repository registration has a separate data
directory and may contain different records. Profile isolation uses VS Code's profile-scoped `globalState`; profiles
that intentionally share extension state may share this namespace, but token
transmission still requires an explicit choice on every operation.

## MCP usage and limitations

1. Run setup in the current repository. MCP resolves only that repository's
   registered `127.0.0.1` origin. MCP rejects `localhost` and an absent
   registration; it never falls back to a global endpoint or another repository.
2. Run **Enable Unauthenticated Read-Only MCP** and confirm the exact origin.
   The extension neither contacts DevDB nor starts the server at enable time.
   Approval lasts only in the current window/extension-host session. Timeout
   changes withdraw the definition; repository switching is an explicit
   workspace change and never retargets the active definition.
   A later disable or configuration change also cancels an enable request that
   is still waiting for its initial withdrawal or approval.
3. In a connected VS Code Copilot session, open the MCP server/tool controls,
   enable or select **ThemisDB DevDB Read Only**, and ask to use
   `themis_health`, `themis_trace_pr` with a PR number, or
   `themis_analyze_pr_path_scope` with one PR number,
   `themis_trace_issue` with an issue number and `pr_numbers` candidate array,
   `themis_scan_issue_prs` with an issue number and optional page parameters,
   or `themis_suggest_issue_prs` with an issue number and optional top-N limit.
   Confirm tool use when the host requests it. Forwarding, tool availability and approvals depend on
   the Copilot harness and its policy; a standalone Copilot CLI does not load
   this extension.

The extension publishes a complete stdio definition using the stable
`vscode.lm.registerMcpServerDefinitionProvider` API and the VS Code executable
in Node mode. The packaged dependency-free server enforces its eight-tool
allowlist, validates inputs, rejects arbitrary paths and non-loopback origins,
and issues only fixed GETs and the fixed read-only scan/search POSTs described
above. It does not expose general AQL, general entity access,
mutation, graph, vector, inference or import tools. It has no dependency on a
workspace checkout or the Python adapter. The Python adapter has additional
tools and is **not** launched by this integration.

The MCP launch explicitly clears `THEMIS_DEVDB_BEARER_TOKEN`; it does not
read or pass stored extension credentials. Like other VS Code process launches,
it otherwise inherits the host environment; it is not an environment sandbox.
The MCP server does not read other credentials. Use only a local service you
trust; loopback ports can be reused by other processes. DevDB responses and
tool results may be shared with the selected Copilot model according to its
session settings. Do not select sensitive records.

Fatal MCP startup or transport failures write a fixed, non-data-bearing
message to stderr and exit unsuccessfully; input and error details are not
included in that message.

Disabling or changing settings withdraws the editor definition, but does not
guarantee that an existing or forwarded process terminates, revoke access, or
revoke credentials. Check and stop any running or forwarded servers in the
host's MCP controls; the extension does not verify their termination. Clearing
the extension's stored token is a separate command and is not server-side
credential revocation. The host may start the enabled server automatically
for discovery; no DevDB requests occur until a tool is called. Restarting the
window requires new approval. The returned data has the same documented
limitations as the adapter's tracing tools: closing-keyword references are
not exhaustive, snapshots may be partial or stale, and freshness is not checked.

The adapter contract and usage conventions may be consulted in a source
checkout that contains `tools/themisdb-devdb-mcp/README.md` and
`.github/skills/themisdb-devdb/SKILL.md`. These documents are not included in
the VSIX; their availability in any published repository is not assumed.

## Verification record

On 2026-11-28, a Copilot session invoked the extension's read-only MCP health
and issue-trace tools against the pilot on `127.0.0.1:28091`. The stored
reference for Issue 66 matched PR 67. This verifies that selected live read
path, not GitHub freshness, other installations, or server lifecycle management.

The requester reported a live read-only check of the compiled client against
the pilot on port 28091: health was reachable and PR 351 file and commit
snapshots were present with matching head/base IDs. This is not a freshness
check against GitHub or an installed-extension test. A subsequent credential-free
MCP scan of one pilot row returned `isError: true`, `unverifiable`, and
`missing_or_null_fixes_may_indicate_old_runtime_or_invalid_record`; this is not
evidence of an absent link or a complete scan.

On 2026-11-27, both MCP implementations read the existing pilot's PR 351
snapshot and reported 0 `src/`, 0 `tests/`, and 3 `docs/` Markdown paths.
For PR 120, both reported `snapshot_not_imported` with `isError: true` and
no counts. These observations describe only the stored snapshots, not GitHub
freshness or whether tests or documentation are sufficient.

On 2026-11-27, a disposable Docker probe rebuilt the AQL handler from the
worktree against the older `llm-embed-test-build` image and used only synthetic
records in temporary storage. Both Python and VS Code MCP scans distinguished
matching, nonmatching, and empty `fixes` arrays; the VS Code MCP scan rejected
a missing `fixes` field. The mixed-source probe is not a release image and did
not modify or validate the running pilot's data. It does not establish stable
pagination, global completeness, or Copilot-session integration.

The internal VSIX is built locally with pinned `@vscode/vsce`; its archive is
inspected for the expected VSIX metadata, manifest, README, repository license,
and runtime JavaScript files. The focused tests check the package file list,
license, MCP provider gating, and real stdio exchanges against a fake loopback
service, including the bounded PR path-scope analysis. An isolated VS Code 1.148.0 Extension Development Host test registered
the provider, simulated approval, discovered and invoked health, selected
issue tracing, the fixed issue scan, and bounded PR path-scope analysis through VS Code's MCP client against a fake
loopback service. This does not test
real consent interaction, Copilot forwarding or a Copilot-session tool call.
A secret scan
is not proof that no secrets are present. The
VSIX is not installed or published by packaging. This evidence does not
establish compatibility with every deployed DevDB image, correctness of
imported history, security certification, production readiness, or end-to-end
rollout safety.

On 2026-11-28, `src/test/vscodeHost.ts` was extended to assert that VS Code
discovers and invokes `themis_suggest_issue_prs` through its MCP client. The
fake loopback service returns a synthetic BM25 hit (`pk: "42"`, score `1.25`)
and a stored PR whose `fixes` array is exactly `["issue:7"]`; assertions check
the tool result and request sequence. `npm test` compiles this source and
passes the Node test suite, but does not execute this Extension Host scenario.
The package has no `@vscode/test-electron`/`vscode-test` dependency or host-test
script. A `code --extensionTestsPath=...` launch with isolated user-data,
extension, and workspace directories returned exit code 0 but did not provide
evidence that the exported host test ran. The VS Code host also attempted to
start ambient GitHub/Playwright MCP providers; no calls to those providers were
made, so this launch is not counted as host-test evidence. The candidate-search
Extension Host invocation remains unverified; this is not a Copilot-session
end-to-end test.

A second attempt on 2026-11-28 used the direct `Code.exe` with fresh
user-data and extensions directories. It reached only the provider-registration
`HOST PASS`; before candidate-tool discovery or invocation, logs showed ambient
GitHub, MarkItDown, and Playwright providers entering `starting`, so the run
was aborted. No candidate-search `HOST PASS` or Extension Host exit code was
recorded. This does not establish Copilot-session end-to-end behavior.

A later attempt on 2026-11-28 used the installed VS Code executable with
dedicated user-data and extensions directories and an empty temporary workspace.
The host exited with code 0 and logged all seven `HOST PASS` markers, including
BM25 candidate discovery and invocation against the synthetic loopback service.
The Copilot Agent host still automatically moved its ambient GitHub and
Playwright MCP servers to `starting`; MarkItDown failed during startup. The
captured test log contains no invocation of those ambient tools, but this run
was not fully isolated and should not be repeated until their automatic startup
can be suppressed. This verifies the VS Code MCP client test only—not a
natural-language Copilot-session tool call, real DevDB access, or Docker
end-to-end behavior.

On 2026-12-15, the host scenario was updated for the persisted setup-state gate
and was rerun with isolated user data and an isolated extension/workspace.
The host recorded real provider registration, setup health, the compatibility
manifest, `MCP_ENABLED`, and the enable-MCP command. The 2026-12-16 source
adds a `READY` gate backed by live bootstrap-manifest and count checks; this
new host path has not been exercised in that 2026-12-15 run. When VS Code entered the
real MCP discovery/start boundary, the test window terminated its extension
host before tool discovery; isolated reruns with trust disabled in either the
launch arguments or user settings did not execute the remaining test body.
The process exit code alone is therefore not accepted as host evidence.
Provider registration and stdio MCP behavior are covered by automated tests,
but a clean-host tool invocation and natural-language Copilot tool selection
remain release gates.

For the installed VS Code 1.148.0 build inspected on 2026-11-30,
`--disable-extensions` disables user extensions, not built-in extensions.
The bundled `GitHub.copilot-chat` extension contributes a GitHub MCP provider,
and MCP autostart defaults to `newAndOutdated`. Empty user-data and extension
directories alone therefore do not establish that ambient providers cannot
start. Before another host test, prevent their startup before launching VS Code
and verify that prevention in an isolated environment with OS-enforced
loopback-only networking, access only to its own synthetic service, and no
personal profiles or credentials. Proxy settings alone are not a network
sandbox. These prerequisites were not verified for the 2026-11-28 attempts
above.

The current Extension Host test source additionally checks discovery of
`themis_get_entities`, ordered selected reads and failure without partial
success against its synthetic service. The customization host test expects all
three packaged skills. Compiling these tests is not evidence that the host
scenarios ran.

On 2026-11-30, packaged VSIX 0.1.17 (31 files) was extracted and
run in VS Code 1.148.0's Extension Development Host inside Windows Sandbox.
Networking was disabled, the profile and extension directory were fresh, and
`chat.mcp.autostart` was set to `never`. All nine `HOST PASS` assertions passed
against the test's synthetic loopback service, with zero ambient MCP provider
start states in the host logs. This verifies the packaged runtime and VS Code
MCP client against synthetic data, not a Copilot conversation or real DevDB
access from the host.

Separately, `npm test` with `THEMIS_DEVDB_LIVE_PILOT=1` against
`http://127.0.0.1:28091` passed 77/77 tests, including the read-only Issue 66
and PR 67 snapshot checks. Together, these runs validate the host/tool path and
the live MCP protocol separately; a single natural-language Copilot Chat to
real DevDB end-to-end conversation remains unverified.
