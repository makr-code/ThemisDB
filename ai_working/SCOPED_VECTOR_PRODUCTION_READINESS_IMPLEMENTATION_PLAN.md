---
Author: "ThemisDB Team"
Created: "2026-12-15"
Last Updated: "2026-12-15"
Status: "draft"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot powered by MAI Code 2"
Human_Review: false
Human_Author: "ThemisDB Team"
---

AI-assisted update. The exact backend identity outside this session is not
guaranteed by generated document text alone.

# Scoped Vector Production-Readiness Implementation Plan

## Scope and current decision

The delivered lane is a **functional single-node bounded slice with E2E
evidence**. It is not production-, multi-node-, or cluster-ready. This plan
defines the remaining work needed before a scoped-vector merge and release
claim.

The over-arching product goal is a user-installable VS Code extension that
deploys or connects a separate ThemisDB developer backend and exposes that
backend to GitHub Copilot as an MCP data provider. The scoped vector work is a
prerequisite for correct issue/PR/chat retrieval, filtering, document
resolution and hybrid search; it is not the end-user deliverable by itself.

The primary delivery artifact is
`tools/themisdb-devdb-vscode/`. The extension must remain opt-in and
security-separated from the database. The MCP adapter remains
`tools/themisdb-devdb-mcp/`, with the VSIX bundling or launching a compatible
adapter only after explicit user approval.

This document is historical working guidance. `ROADMAP.md` and the module
roadmaps remain normative.

## Implementation status (2026-12-15)

- Product wave 1 has an exact backend/extension/stdio adapter handshake.
  `/api/capabilities` is unversioned, and the contract is checked both before
  provider publication and during MCP `initialize`.
- Product wave 2 now has a persisted, fail-closed setup state machine:
  `NOT_INSTALLED -> REVIEWED -> INSTALLED -> HEALTHY -> MCP_ENABLED`.
  The VSIX records package, executable/config hash, server and data-contract
  evidence; a later phase never substitutes for a missing prior phase.
- Managed and existing-backend setup reach `HEALTHY` only after the exact MCP
  compatibility manifest succeeds. MCP enablement is limited to an exact
  healthy origin and is invalidated when the configured endpoint or live
  manifest changes.
- A sanitized setup manifest is available from the security/capabilities UI.
  No secrets or bearer tokens are included.
- Remaining product exits are external: install/run the packaged VSIX on a
  clean VS Code host, use a compatible Copilot build, and prove actual
  model-selected MCP invocation. The automated live-pilot test intentionally
  remains skipped outside that environment.

## Exit criteria

The scoped lane may be promoted only when all of the following are true:

1. Every served vector has authoritative tenant, collection, logical index,
   logical PK, model/chunk contract, and generation evidence.
2. Legacy ownership is derived only from an approved mapping or re-ingestion;
   tenantless and ambiguous data remain unavailable.
3. Source writers are durably fenced before export. Cutover returns
   `OWNERSHIP_COMMITTED` only from one authoritative assignment/epoch decision.
4. Unknown cutover outcomes are persisted and reconciled before any conflicting
   move. Rollback or explicit abort is possible for every pre-commit state.
5. A verified mTLS peer maps to one application principal and tenant; transport
   trust alone never grants collection access.
6. Process crash, restart, power-loss, network partition and stale-owner tests
   prove safe refusal/recovery at each publication boundary.
7. Real HNSW and scoped HTTP/gRPC paths meet approved recall, latency,
   throughput, memory and SLA targets on representative hardware.
8. Release evidence is retained with source SHA, branch, build flags, dataset,
   hardware, command, result and reviewer sign-off.
9. A clean supported VS Code installation can install the VSIX, provision or
   connect a separate DevDB, enable its MCP provider and make bounded read tools
   available to GitHub Copilot Chat.
10. Copilot receives exact, tenant/collection-authorized issue, PR, chat, code
    and CodeQL data; no direct HTTP/client fallback, inherited secret, caller
    supplied scope or success-shaped empty result is accepted.

## Wave 0: Baseline lock and claim hygiene

### Work

- Freeze the candidate revision in this worktree. Record source SHA, dirty-file
  ownership, build presets and package provenance.
- Keep `/vector/search`, scoped gRPC and legacy staging disabled by default on
  any deployment that has not satisfied the release policy.
- Convert current evidence into a machine-readable manifest with exact CTest,
  benchmark, config and artifact references.
- Add release-policy tests that reject claims which lack matching evidence.

### Files

- `ai_working/`, `ROADMAP.md`
- `src/index/ROADMAP.md`, `src/api/ROADMAP.md`, `src/server/ROADMAP.md`
- `tests/`, `scripts/` and release-manifest tooling

### Acceptance

- Every current claim has a test/command/artifact tuple.
- No generated wiki or issue text can promote the release status.
- `git diff --check` and documentation metadata tests pass.
- VSIX, MCP adapter and server versions are emitted in one compatibility
  manifest. Incompatible versions fail with an actionable diagnostic.

## Product wave 1: VS Code plugin and MCP provider contract

### Work

1. Freeze the user-facing contract for the VSIX:
   - separate backend setup/connect command,
   - explicit MCP enable/disable,
   - visible backend/Tenant/collection compatibility status,
   - read-only default and separate mutation approval policy.
2. Treat `mcpServerDefinitionProviders` as the supported Copilot bridge. The
   extension must register a real MCP server definition that Copilot can start,
   stop and rediscover without workspace-local credential files.
3. Package the compatible MCP adapter as a versioned extension asset. It must
   launch with explicit, least-privilege environment variables and a local
   loopback/HTTPS origin, never inherited ambient bearer tokens.
4. Add a versioned `tools/list` contract and capability negotiation. The
   extension and server reject unknown protocol versions rather than degrading
   to broader permissions.
5. Keep the product provider read-only by default. Mutations remain unavailable
   until a separate reviewed control plane exists; direct HTTP clients are not
   a replacement for MCP safety.

### Primary files

- `tools/themisdb-devdb-vscode/package.json`
- `tools/themisdb-devdb-vscode/src/extension.ts`
- `tools/themisdb-devdb-vscode/src/mcpServer.ts`
- `tools/themisdb-devdb-vscode/src/mcpSecurity.ts`
- `tools/themisdb-devdb-mcp/themisdb_devdb_mcp.py`
- `tools/themisdb-devdb-mcp/README.md`

### Tests

- Extension unit tests for install/activate without network or write side
  effects, MCP provider registration, stop/restart, protocol mismatch and
  untrusted origin/token rejection.
- Stdio MCP tests for `initialize`, `tools/list`, bounded input validation,
  timeout, cancellation, output-size limits and exact allowed tool inventory.
- VS Code host test proves one discovered MCP tool can be invoked from the
  language-model tool registry and the exact bounded result is returned.

### Exit

- A clean VS Code host discovers the provider, starts it, lists compatible
  tools and can invoke a health/trace tool without a source checkout or manual
  `.vscode/mcp.json`.

## Product wave 2: Backend setup and runtime isolation

### Work

1. Keep the backend separate from VS Code and the shared developer worktree:
   Docker or approved native package, dedicated data/model volumes, loopback
   binding by default.
2. Add a setup state machine:
   `NOT_INSTALLED -> REVIEWED -> INSTALLED -> HEALTHY -> MCP_ENABLED`.
   A prior step must not imply the next one.
3. Record image/package digest, server version, database migration version and
   model/embedding generation before MCP enablement.
4. Reject incompatible or unhealthy backend versions, missing schema, invalid
   vector-generation contract and missing tenant policy.
5. Preserve user-owned data on extension uninstall/upgrade. Native downloads
   require explicit approval, checksum validation, confined extraction and a
   rollback path.

### Primary files

- `tools/themisdb-devdb-vscode/src/backendSetup.ts`
- `tools/themisdb-devdb-vscode/src/securityDashboard.ts`
- `docker/docker-compose.devdb*.yml`
- packaging/release workflow and setup tests

### Tests

- Fresh install, upgrade with retained data, unavailable port, failed migration,
  image/package digest mismatch, network-disabled setup and rollback.
- MCP remains disabled when health succeeds but capability/version compatibility
  fails.

### Exit

- The extension can establish a healthy, version-compatible, isolated backend
  without activating Copilot access as a side effect.

## Product wave 3: Copilot data-provider E2E

### Work

1. Publish bounded read tools for:
   issue/PR/chat trace, code/path scope, full-text, filtered vector and hybrid
   search, and optional CodeQL snapshot lookup.
2. Every tool request passes through the same exact tenant/collection policy and
   bounded result contract as HTTP/gRPC. Copilot prompts/skills provide guidance
   only and are never authorization.
3. Add user-visible provenance to tool results:
   server version, scope, snapshot ID, source commit/SHAs, generation IDs and
   user notices for stale/incomplete data.
4. Add an end-to-end VS Code Chat harness:
   extension activation -> MCP discovery -> model selects/invokes exact tool ->
   ThemisDB response -> rendered bounded result.
5. Prove cancellation, timeout, output truncation and partial-provider failure do
   not surface success-shaped responses.

### Tests

- Clean VS Code host plus compatible Copilot build.
- Actual model/tool invocation, not only slash-invocation or synthetic prompt
  delivery.
- At least one issue trace, one scoped vector/hybrid query, one denied tenant,
  one stale snapshot, one cancelled request and one provider failure.
- Confirm the extension does not leak bearer tokens into child processes, logs,
  telemetry, settings sync or webviews.

### Exit

- A user can ask Copilot Chat a traceability question and Copilot obtains an
  exact, provenance-bearing DevDB result through MCP.

## Backend wave 1: Authoritative tenant and certificate identity

### Work

1. Add a versioned certificate identity mapping registry:
   certificate fingerprint -> principal, tenant, roles/scopes, validity state.
2. Extract the verified TLS peer identity from gRPC/HTTP listener context.
   Never accept a caller header as certificate identity.
3. Require exact equality between:
   verified bearer principal, mapped certificate principal, mapped tenant,
   `PolicyEngine` grant and server-configured tenant.
4. Fail closed for missing, expired, revoked, ambiguous or duplicate mappings.
5. Add revocation and certificate-rotation tests before accepting the new
   identity.

### Primary code surfaces

- `include/server/auth_middleware.h`,
  `src/server/auth_middleware.cpp`
- `src/api/grpc_server.cpp`, `src/main_server.cpp`
- HTTP TLS/mTLS server composition and `PolicyEngine` integration
- Certificate config schema and identity-binding policy storage

### Tests

- Real listener with trusted root, valid client cert, no cert, wrong CA,
  expired/revoked cert, mismatched principal, mismatched tenant, duplicate map.
- Denials perform zero collection lookup, document read, transaction staging,
  vector resolver call, CDC event or cache mutation.
- Rotation test: old cert denied and new cert accepted without cross-identity
  reuse.

### Exit

- Zero certificate-only application access.
- mTLS E2E proves the mapped principal/tenant reaches the exact policy grant.

## Backend wave 2: Tenantless-data migration gate

### Work

1. Extend the legacy assessment report to separate documents, ingestion source
   rows and vector records into resolvable, ambiguous and invalid classes.
2. Require a reviewed operator mapping for each tenantless source/document/vector
   record. TVOWN remains a claim, not authority.
3. Produce schema-v2 staging databases through explicit plans only.
4. Add a migration validation report that checks every source, vector and source
   row by exact hashes and logical identity.
5. Keep unmapped and ambiguous data unserved. Do not add a legacy fallback.

### Primary code surfaces

- `tools/vector_legacy_assessment/`
- Ingestion and document migration tooling
- `include/index/vector_index.h`, `src/index/vector_index.cpp`
- Migration report schema and operator review format

### Tests

- Incomplete/duplicate/stale mapping, unknown snapshot, tenant mismatch,
  missing source row, stale value hash, corrupt entity, encoded vector,
  wrong dimension, and cleanup after staging failure.
- Positive test: source -> v2 staging -> reopen -> rebuild -> exact search and
  tenant-bound document hydration.

### Exit

- 100% of candidate records are either approved-mapped, re-ingested, or
  explicitly excluded.
- Existing tenantless records cannot become visible through vector, full-text
  or hybrid routes.

## Backend wave 3: Authoritative single-group cutover

### Work

1. Define a durable cutover state machine:
   `PLANNED -> SOURCE_FENCED -> EXPORTED -> STAGED -> VERIFIED ->
   OWNERSHIP_COMMITTED -> READERS_ENABLED`; abort/failure states remain explicit.
2. Implement one durable assignment/epoch authority. `AutoRebalancer` must not
   infer commitment from copied data or topology upserts.
3. Source barrier:
   - stop new writer admission,
   - drain in-flight writes,
   - persist a fenced epoch,
   - reject direct/raw/stale-epoch writes.
4. Immutable export and target staging:
   - exact snapshot sequence/HLC boundary,
   - ordered resume and digest validation,
   - destination remains unpublished during transfer.
5. Authority commit:
   - atomically publish the new owner and epoch,
   - only then permit target readers/writers,
   - source remains fenced.
6. Reconciliation:
   persist unknown outcomes and block conflicting moves until resolved.

### Primary code surfaces

- `include/sharding/auto_rebalancer.h`,
  `src/sharding/auto_rebalancer.cpp`
- `include/sharding/shard_transfer_store.h`,
  `src/sharding/shard_transfer_store.cpp`
- `src/sharding/shard_transfer_executor.cpp`
- Server `/admin/rebalance` composition
- Scoped namespace lifecycle and writer/reader registry

### Tests

- In-flight commit/abort, direct/raw writer, stale epoch, source restart,
  receiver restart, resume, corrupt staging, conflicting replay, cancellation,
  lost ACK, timeout, partition and unknown authority outcome.
- Assert `OWNERSHIP_COMMITTED` is possible only after durable authority evidence.
- Assert `TRANSFER_VERIFIED` never enables readers or writers.

### Exit

- One real server-to-storage single-group path completes cutover and rollback
  without a compatibility fallback or dual-write ambiguity.

## Backend wave 4: Multi-node/network fencing

### Work

1. Reuse the single-group state machine across a real two/three-node mTLS
   topology.
2. Add quorum-checked writer fencing:
   - stale leader/owner cannot commit,
   - fenced epoch survives process restart,
   - partitioned source refuses writes and uncertain reads.
3. Integrate transfer, scoped vector ownership and ANN publication behind the
   same fenced epoch.
4. Define target/source read policy for every state. No silent read union.
5. Exercise server startup, peer recovery, quorum loss and stale channel reuse.

### Primary code surfaces

- `tests/sharding/test_shard_transfer_grpc.cpp`
- `src/sharding/shard_rpc_server.cpp`,
  `src/sharding/shard_rpc_client.cpp`
- Raft assignment/epoch authority and AutoRebalancer executor
- Main-server topology/startup composition

### Tests

- Three-process mTLS election/quorum, partition heal, leader and follower
  crash, lost ACK, stale peer, duplicate proposal, source quiescence, target
  publication and coordinated rollback.
- Run repeated (`--repeat until-fail`) crash/restart scenarios to catch timing
  races.

### Exit

- Every stale writer is rejected by an authoritative fenced epoch across
  process and node boundaries.

## Backend wave 5: Durability and recovery matrix

### Work

- Define the exact crash boundaries for:
  source fence, export, target append, verification, ownership decision,
  cache publication, ANN rebuild, document hydration and reader enablement.
- Add process-crash and host/power-loss evidence for RocksDB WAL, manifest,
  generation pointer and snapshot publication.
- Require directory fsync or prove the atomic publication mechanism meets the
  declared durability contract.
- Add coordinated backup/restore recovery for RocksDB, scope manifest,
  snapshot descriptor and source-side migration state.

### Tests

- Kill before/after each durable boundary.
- Verify restart observes old complete state, new complete state, or an
  explicitly unreconciled state; never an incomplete success-shaped state.
- Run fault-injection plus sanitizer-focused suites.

### Exit

- Recovery behavior is specified and proven at every acknowledged boundary.
- Directory/power-loss semantics have retained evidence.

## Backend wave 6: Recall, performance, capacity and SLA

### Work

1. Freeze representative datasets and query mixes:
   - one exact baseline,
   - one update/churn workload,
   - one filtered workload,
   - one hybrid workload,
   - one tenant-isolation workload.
2. Measure recall@10/@k, p50/p95/p99, QPS, concurrency, build/rebuild time,
   memory, WAL amplification and restart time.
3. Capture baselines on the approved representative hardware matrix.
4. Add bounded concurrency and soak tests for HTTP and gRPC.
5. Set thresholds only after repeated measurements; compare like-for-like build
   flags, backend, corpus and parameters.

### Primary code surfaces

- `benchmarks/ann/bench_vector_search.cpp`
- New scoped API/HTTP/gRPC end-to-end load harness
- Recall fixtures and manifest generator
- `src/index/PERFORMANCE_EXPECTATIONS.md`

### Acceptance

- HNSW and exact CPU baseline meet an approved recall budget.
- p95/p99 regression stays inside the approved baseline envelope.
- No correctness or ownership breach during churn, migration or restore.
- 99.99% target requires sustained fault-injection and soak evidence; local
  benchmark medians alone are insufficient.

### Exit

- Hardware-specific results are retained and a human approver signs the SLO.

## Backend/product wave 7: Release, VSIX and merge gate

### Work

- Rebase the isolated branch on current `develop` only after all code ownership
  is reconciled and dependencies are complete.
- Run the exact release-critical build/test/benchmark matrix.
- Refresh root/module docs and wiki from the candidate SHA.
- Produce a migration/runbook package:
  operator mapping, staging, cutover, rollback, monitoring and incident steps.
- Open a Draft PR with:
  changed files, ownership evidence, test matrix, benchmark artifact,
  residual risks, and required human sign-offs.
- Build, sign, install and run the VSIX on each supported VS Code/Copilot
  release line. Retain package hashes and Marketplace/extension-host evidence.
- Execute the clean-host Copilot MCP scenario against the exact candidate
  backend build before Marketplace approval.

### Required sign-offs

- Index/vector: correctness, ANN/recovery, performance.
- Server/security: auth, mTLS mapping, route and startup readiness.
- Sharding: cutover authority, fencing, restart/partition behavior.
- Operations: backup/restore, migration, runbooks, SLA.
- Release owner: documentation/governance and residual-risk acceptance.
- VS Code/Copilot owner: extension-host compatibility, tool discovery,
  cancellation, UX, permissions and Marketplace readiness.

## Parallel agent plan

### Parallel lane A: Identity and documents

- Certificate registry and listener peer propagation.
- Tenant-bound CRUD/fulltext/hybrid migration.
- Do not touch sharding or ANN algorithms.

### Parallel lane B: Staging and cutover

- Transfer authority, epoch state machine, writer fence and AutoRebalancer
  executor.
- Do not enable server routing until Wave 3 unit and two-process tests pass.

### Parallel lane C: Recovery and durability

- Crash matrix, snapshot/manifest integrity, backup restore and fsync evidence.
- Reuse the Wave 3 state model but work independently on fault injection.

### Parallel lane D: Performance and evidence

- Recall/capacity benchmarks, concurrency/soak harness, artifact manifest.
- Must consume a stable scoped build only; no performance claims during API or
  state-machine churn.

### Parallel lane E: VS Code plugin and Copilot MCP

- VSIX packaging, MCP provider registration, backend setup/compatibility,
  clean-host Copilot invocation, cancellation and release UX.
- May proceed against stable read-only backend capabilities; it must not invent
  mutations or bypass the server policy contract.

## Dependency order

1. Wave 0 -> Product wave 1 and Backend waves 1/3 may start in parallel.
2. Product wave 2 consumes the stable backend readiness/version contract.
3. Product wave 3 consumes Backend wave 1 plus the scoped search slice. It may
   ship only the read-only tool surface proven against the candidate backend.
4. Backend wave 2 must finish before any live cutover uses existing data.
5. Backend wave 3 single-group cutover must pass before Backend wave 4
   multi-node expansion.
6. Backend wave 5 can begin in parallel with Backend wave 3, but acceptance
   requires the final state machine.
7. Backend wave 6 uses stable Backend waves 3/4 code and the exact release
   profile.
8. Backend/product wave 7 is gated on all prior backend and VS Code/MCP
   acceptance.

## Stop conditions

- Do not continue if any step requires inferring ownership from keys, TVOWN
  claims alone, or a stale mapping.
- Do not enable live cutover after an uncertain outcome.
- Do not accept a benchmark from a stub, incompatible build or unretained
  artifact.
- Do not claim mTLS identity mapping until the verified peer and bearer identity
  are bound to the same principal/tenant decision.
- Do not merge with open High release blockers or undocumented compatibility
  changes.
- Do not claim the plugin/MCP goal complete from extension tests alone:
  Marketplace packaging, actual Copilot tool invocation and backend E2E must all
  pass in a clean host against the same versioned artifacts.
