---
Author: "ThemisDB Team"
Created: "2026-11-28"
Last Updated: "2026-12-05"
Status: "working plan"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# MCP Tenant and Collection Authorization — Implementation Plan

## Status and scope

This is an `ai_working/` execution plan, not a source-of-truth contract and not
authorization to enable MCP entity or index tools. The server roadmap and
`src/server/FUTURE_ENHANCEMENTS.md` remain authoritative. Network MCP must
remain fail-closed until every acceptance criterion below is met.

Scope: trusted tenant and collection context for MCP data operations, including
delayed approvals. Index DDL and all other database-backed MCP tools remain
unavailable to tenant-scoped callers until their own isolation contracts pass.

The current verified production blockers and acceptance gates are consolidated
in [`MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`](MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md).

## Verified baseline

- `HttpServer::authorizeMcpRequest()` requires authenticated `admin` access and
  rejects tenant-scoped identities. Network startup removes raw entity CRUD and
  index DDL and unscoped index listing tools from the shared MCP registry.
- `McpServer::toolPutEntity()`, `toolGetEntity()`, and
  `toolDeleteEntity()` access RocksDB using caller-provided keys. The index DDL
  tools use the unscoped `SecondaryIndexManager`.
- `TransactionManager` has tenant-aware transactions and typed entity
  operations. The active transaction CRUD, OCC, and bulk paths now use the
  secondary-index manager's MVCC relational row; the typed API accepts a table
  plus a `BaseEntity` or primary key and is not a drop-in raw JSON key/value
  replacement.
- `EntityApiHandler` converts request JSON through `BaseEntity::fromJson()` and
  performs secondary-index, encryption, CDC, replication and optional geo
  work. The transactional entity path updates secondary indexes atomically,
  but adopting it directly must account for the other handler side effects.
- `IndexManager` exposes separate tenant-scoped index methods. The MCP tools
  currently hold `SecondaryIndexManager`, so those methods are not wired into
  MCP.
- `HttpServer` owns a `TransactionManager`, but server-owned MCP startup creates
  an `McpServer` that attaches only the database; it creates its own
  `SecondaryIndexManager`. MCP has no transaction-manager injection point.
- HTTP and custom WebSocket dispatch carry the authenticated principal, tenant
  ID and groups into MCP tool dispatch; MCP arguments cannot supply that
  identity. This is context propagation, not per-tool collection authorization.
- Pending MCP approvals retain the verified request context, tool, arguments,
  handler and, for static bearer tokens and API keys, an opaque credential
  revision. Authenticated or tenant-scoped approvals still fail closed and are
  consumed because the revision alone is not full authorization revalidation.
- Existing transaction tests exercise cross-tenant namespace separation.
  Existing index tests exercise tenant-prefix naming, validation and list
  behavior; they do not prove persisted cross-tenant index isolation. Neither
  set proves end-to-end MCP authorization or delayed approval revalidation.

## Storage-path changes and remaining findings

- `Transaction::putEntity()`, erase, read, OCC, and bulk entity operations now
  use the MVCC-aware `SecondaryIndexManager` relational row as the sole live
  entity representation. Writes/deletes remove any former `entity:` live-key
  copy; reads do not fall back to that legacy key. History and Explain retain
  the logical `entity:` identifier.
- Tenant table components now use `tenant_<lowercase-hex-tenant-id>_<table>`,
  which obeys `KeySchema`'s `:` separator contract. Unscoped transactions
  reject table names matching that encoded form, preventing a global table
  from aliasing a tenant's physical relational row.
- The HTTP entity GET/PUT/DELETE and batch routes now use the same reserved-name
  check as unscoped transactions. The batch route reports a matching operation
  as invalid and retains existing partial-valid-operation behavior. This is a
  compatibility change for pre-existing global tables matching the reserved
  format. The admin/auth-disabled raw-key NDJSON route now also rejects keys
  starting with `tenant:` or containing a reserved tenant table component;
  other raw keys remain writable and comprehensive isolation is not established.
- A focused regression covers the canonical row, legacy alias removal,
  tenant/global table-name collision rejection, and invalid `:` components.
  The active CMakeTools context is bound to another worktree's
  Bench/Release build, not this session's Windows Debug worktree. Direct
  `cmake --build` and executable runs from this worktree now provide the
  transaction-manager evidence; CTest discovery remains blocked by the
  mismatched CMake Tools context.
- The MVCC secondary-index path now uses checked transaction-visible scans
  for regular, composite, sparse and partial unique constraints. Per-operation
  savepoints prevent a rejected duplicate or checked read/scan/index mutation
  from leaving the entity or index writes staged; focused tests cover
  snapshot transaction duplicate rejection, rollback after an earlier index
  mutation, and value reuse after updates and deletes. This does not resolve
  direct-writer or index-DDL fencing and does not enable network MCP
  entity/index tools.
- `EntityApiHandler` persists via `SecondaryIndexManager`'s canonical
  relational-key path and owns additional encryption, CDC, Geo, RAID and
  replication/write-concern behavior. Single and batch delete Geo hooks now
  read the pre-delete blob through the canonical relational key; a focused
  integration regression checks that both paths remove their spatial entries.
- `EntityApiHandler::requireAccess()` now rejects a non-empty authenticated
  tenant ID with HTTP 403 before storage access. Authenticated unscoped
  non-admin requests now also require exact table-resource policies: `read`
  for GET, `write` for PUT and `delete` for DELETE. Missing policy engines,
  empty policies and non-matching resources fail closed; the existing
  auth-disabled development behavior and admin bypass are unchanged. Batch
  preflights every valid action/table pair before its write phase, so a policy
  denial rejects the request before entity, index, geo or CDC side effects.
  Authenticated non-admin NDJSON bulk is denied because its raw-key format has
  no reliable collection binding. The focused Windows Debug target now passes
  all 11 tests. This remains containment, not tenant-aware HTTP entity storage.
- Evidence reviewed: `src/transaction/transaction_manager.cpp`,
  `include/transaction/transaction_manager.h`,
  `src/index/secondary_index.cpp`, `include/storage/key_schema.h`, and
  `src/server/entity_api_handler.cpp`.

## Acceptance criteria

1. **Trusted identity:** Network MCP derives user, tenant and groups only from
   the same successful authentication decision that authorizes the request.
   MCP arguments, headers and resource names cannot set or override identity.
   Missing, disabled, malformed or conflicting tenant context is denied.
2. **Least privilege:** Tenant callers receive only an explicit allowlist of
   tenant-safe MCP tools. Every database-backed call is checked for its
   operation scope and exact collection policy; an absent policy denies.
   Admin-only and globally scoped tools are not exposed to tenant callers.
   Reuse the entity API scope/action pairs (`data:read`/`read` for get and
   `data:write`/`write` or `delete` for mutation) and the existing exact
   collection-resource policy pattern; do not invent a `data:delete` scope.
3. **Canonical entity path:** Entity reads, writes and deletes use one
   tenant-aware canonical entity operation path, not direct RocksDB access.
   The contract defines collection and primary-key validation, entity
   serialization, transaction completion/failure behavior, index updates and
   the existing encryption, CDC, replication and optional geo side effects.
4. **No unscoped fallback:** Do not add a fallback to global keys or global
   indexes when tenant context or tenant-aware dependencies are unavailable.
   Any MCP tool-schema change must be documented as a compatibility change
   before implementation.
5. **Delayed approvals:** A pending approval binds the verified requester,
   tenant, operation, collection resource and a non-secret authorization
   revision/revocation handle. Before execution, revalidate tenant state,
   credential validity, operation scope and collection policy. Do not retain a
   bearer token. Revoked or changed authorization invalidates the approval;
   replay remains impossible.
6. **Fail-closed exposure:** Keep raw entity and index DDL tools removed from
   network MCP until criteria 1–5 and the tests below pass. Keep index DDL
   disabled until its manager, policy mapping and tenant isolation are
   independently verified. Do not expose query, graph, search, RAG, LLM or
   operational tools to tenant callers without equivalent per-tool isolation.
7. **Evidence:** Focused unit, transport, integration and approval tests pass
   on the active worktree and build profile; source and API documentation
   accurately state the remaining production limitations.

## Implementation progress

- HTTP and custom WebSocket dispatch now carry the authenticated principal,
  tenant ID and groups into MCP tool dispatch. Pending approvals retain that
  request-time context; network-originated approvals are currently denied
  before execution. MCP arguments remain unable to provide identity.
- Focused regression coverage verifies tenant/group retention in a pending
  approval and principal retention through the WebSocket approval flow.
- Tenant-scoped pending approvals now fail closed with
  `AUTHORIZATION_REVALIDATION_REQUIRED` and are consumed instead of executing
  with stale request-time claims. This protects the still-disabled tenant path;
  it does not implement live credential, tenant, scope, or policy revalidation.
- A revoked network requester's token previously still allowed a different
  valid admin token to approve and execute the mutation. Authenticated
  requester approvals now also fail closed and are consumed with
  `AUTHORIZATION_REVALIDATION_REQUIRED` (HTTP 503), regardless of whether the
  requester's credential remains valid. Direct/stdio approvals retain their
  existing behavior. This is an availability-breaking security measure, not
  live revalidation.
- Windows Debug verification on 2026-11-29: before the fix, the HTTP
  regression returned 200 and deleted the record after the requester token
  was revoked; after the fix it returned 503, retained the record, and rejected
  replay. A real WebSocket request followed by HTTP approval with a separate
  principal also returned 503 after requester revocation and rejected replay.
  The unscoped authenticated and tenant-scoped approval tests both fail closed.
  `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_http_approval_focused module_server_test_mcp_network_focused module_server_test_mcp_graph_query_focused themis_server --config Debug --parallel 6`
  passed. The HTTP approval executable passed 2 tests, the selected network
  approval tests passed 5 tests, and `McpApprovalTest.*` passed 24 local tests.
- Server-process approval evidence on 2026-11-29: the minimal-profile server
  queued a critical AQL query through the real MCP SDK over HTTP/HTTPS and
  separately over WebSocket/WSS. In both paths an authenticated HTTP approval
  returned 503 `AUTHORIZATION_REVALIDATION_REQUIRED`, replay returned 404, and
  the seeded entity remained unchanged. This tests the currently valid
  requester case, not live token revocation or production-profile behavior.
  - `& 'C:\Users\mkrueger\.copilot\session-state\2fb558cd-0e9b-4562-9753-b6eb69e2fc57\files\mcp-approval-process-20261129\Scripts\python.exe' tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe` — passed.
  - `& 'C:\Users\mkrueger\.copilot\session-state\2fb558cd-0e9b-4562-9753-b6eb69e2fc57\files\mcp-approval-process-20261129\Scripts\python.exe' tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe --tls` — passed, including missing-key rejection.
- Approval-gate regressions on 2026-11-29: replacing an existing static token
  with reduced scope, removing and re-adding the same token and scope, and
  changing the requester's MCP policy to deny all leave the pending operation
  unexecuted; approval returns 503 and replay returns 404. The first two cases
  use a real RocksDB deletion handler via routed HTTP; the policy-change case
  uses a test-registered handler and a real HTTP approval connection.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_http_approval_focused --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_http_approval_focused.exe --gtest_brief=1` — 2 passed.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_network_focused --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe --gtest_filter='McpNetworkTest.HttpApprovalRetainsVerifiedRequestContext:McpNetworkTest.CustomWebSocketUsesAuthenticatedPrincipalForApproval:McpNetworkTest.UnscopedAuthenticatedApprovalFailsClosedWithoutRevalidation:McpNetworkTest.TenantApprovalExecutionFailsClosedWithoutRevalidation' --gtest_brief=1` — 4 passed.
- Database dependency change: a queued local deletion previously executed
  against a replacement database because the retained handler resolved the
  current server database at execution time. Each database attachment now
  invalidates unclaimed approvals, emits configured audit events, and rejects
  attachment if an approval is already claimed. Reattaching the same database
  also invalidates because its managers are rebuilt. Callers must serialize
  attachment with dispatch and approval execution; the claim check does not
  establish a general concurrent-reconfiguration guarantee.
  - Before the fix, `McpApprovalTest.DatabaseReattachmentInvalidatesPendingApprovals`
    reported execution and confirmed deletion from the replacement database.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_graph_query_focused module_server_test_mcp_http_approval_focused module_server_test_mcp_network_focused themis_server --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_graph_query_focused.exe --gtest_filter='McpApprovalTest.*:McpGraphQueryTest.AttachedQueryEngineRetainsGraphBackend' --gtest_brief=1` — 27 passed, including reattachment, claimed-approval and audit regressions.
  - The HTTP approval executable passed 2 tests; the selected network approval
    tests passed 5; the documentation metadata gate passed 13.
- This is context plumbing only: it does not revalidate live policy, tenant
  status or credential revocation at approval time. Tenant-scoped network
  requests remain rejected, and raw entity/index tools remain disabled pending
  the canonical operation and authorization work below.
- Active-worktree evidence (Windows Debug): the network target and HTTP
  approval target built successfully; the full MCP network fixture passed 36
  tests (2 disabled), the HTTP approval fixture passed 2 tests, and the
  documentation metadata gate passed 13 tests. The direct focused regression
  run passed all 4 selected network tests.
- Re-run on 2026-11-28 20:00 CET from this worktree: the network executable
  passed all 36 tests and the HTTP approval executable passed both tests. The
  CMake cache's `CMAKE_HOME_DIRECTORY` resolves to this worktree, and both
  executables are newer than their corresponding test sources. These were
  direct executable runs, not CTest runs; they do not validate the separate
  transaction-manager or Geo-delete regressions.
- Re-run on 2026-11-29: the direct transaction-manager target built
  successfully and passed all 34 GTests after removing GMock linkage from the
  pure-GTest target. The server Entity API RAID integration target built and
  passed all 7 GTests after correcting invalid replication/quorum fixture
  values. These direct executable runs verify the canonical entity and
  geo-delete/RAID paths in the active Debug build.
- Re-run on 2026-11-29: the MCP network fixture and server process were rebuilt
  in the active Windows Debug worktree. With an isolated Python 3.13 venv
  containing the pinned `mcp==2.3.0` and `websockets==15.0.1`, SDK
  interoperability and process-startup probes passed over both HTTP and TLS.
  The process probes exercised SDK discovery, tool/resource/prompt listing,
  tool calls, subscriptions, cancellation, custom WebSocket startup, and
  missing-TLS-key rejection. This closes the local SDK-version validation gap,
  but is not production-profile or VS Code UI evidence.
- Final E2E rerun on 2026-11-29 after the latest guard and regression changes:
  the current server and network-test binaries were rebuilt, then SDK
  interoperability passed over HTTP and TLS and real-process startup probes
  passed over HTTP and TLS. The startup probe also rejected missing TLS key
  material. These probes still use the minimal profile and development HSM
  override; they do not establish production-profile interoperability.
- Commands:
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_network_focused themis_server --config Debug --parallel 6` — passed.
  - `py -3.13 -m venv "$env:TEMP\themis-mcp-sdk-validation-20261129"` — passed.
  - `& "$env:TEMP\themis-mcp-sdk-validation-20261129\Scripts\python.exe" -m pip install --disable-pip-version-check -r tests\server\requirements-mcp-sdk.txt` — passed (`mcp==2.3.0`, `websockets==15.0.1`).
  - `& "$env:TEMP\themis-mcp-sdk-validation-20261129\Scripts\python.exe" tests\server\test_mcp_sdk_interop.py --binary build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe` — passed.
  - `& "$env:TEMP\themis-mcp-sdk-validation-20261129\Scripts\python.exe" tests\server\test_mcp_sdk_interop.py --binary build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe --tls` — passed.
  - `& "$env:TEMP\themis-mcp-sdk-validation-20261129\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe` — passed.
  - `& "$env:TEMP\themis-mcp-sdk-validation-20261129\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe --tls` — passed.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_network_focused --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe` — 36 passed, 2 disabled.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_http_approval_focused --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_http_approval_focused.exe` — 2 passed.
  - `python -m pytest tests\test_doc_metadata_gate.py -q -p no:cacheprovider` — 13 passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe --gtest_filter=McpNetworkTest.TenantApprovalExecutionFailsClosedWithoutRevalidation:McpNetworkTest.PendingApprovalRetainsAuthenticatedTenantContext` — 2 passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe --gtest_brief=1` — 36 passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_http_approval_focused.exe --gtest_brief=1` — 2 passed.
- Re-run on 2026-11-29: the tenant-scoped Entity API regression now also covers
  NDJSON bulk writes; the full RAID/Geo target passed 7/7 at that point. The
  expanded exact-collection-policy suite now passes 11/11. The HTTP approval
  context regression sends a client-supplied `X-Tenant-ID` with an unscoped
  authenticated identity and confirms the header does not set the trusted
  tenant; the full MCP network target passed 36/36.
- Exact-collection-policy revalidation on 2026-11-29:
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_entity_api_raid_integration_focused themis_server --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_entity_api_raid_integration_focused.exe --gtest_brief=1` — 11 passed.
  - `python -m pytest tests\test_doc_metadata_gate.py -q -p no:cacheprovider` — 13 passed.
  - `git diff --check` and `git diff --cached --check` on the changed implementation, test and documentation files — passed.
- Server-process policy and exposure validation on 2026-11-29: the minimal
  profile loads a temporary exact `read` policy, seeds two tables as admin,
  and checks allowed reads, denial for a similarly named table and an ungranted
  principal, admin bypass, and tenant-scoped denial. Both transports also
  verify the five disabled entity/index tools are not listed and direct calls
  return tool-not-found. With pinned MCP SDK and WebSocket dependencies:
  - `& "$env:TEMP\themis-mcp-process-policy-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe` — passed.
  - `& "$env:TEMP\themis-mcp-process-policy-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe --tls` — passed, including missing-key rejection.
  - This is local minimal-profile process evidence, not production-profile
    interoperability, tenant-aware storage, or approval-revalidation evidence.
- Tenant physical-table alias regression on 2026-11-29: a real tenant
  transaction seeds `users:shared` for tenant `a`. Before the fix, the
  unscoped HTTP handler read, overwrote, and deleted its physical row and the
  focused regression failed. Shared reserved-name validation now denies
  direct entity routes and rejects the reserved batch operations while
  processing an unrelated valid operation. At that point the admin/auth-disabled
  raw-key bulk route was not covered; the subsequent NDJSON change adds a
  separate reserved-key check, not a comprehensive storage isolation guarantee.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_entity_api_raid_integration_focused test_transaction_manager_focused themis_server --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_entity_api_raid_integration_focused.exe --gtest_brief=1` — 12 passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\transaction\Debug\test_transaction_manager_focused.exe --gtest_brief=1` — 34 passed.
  - `& "$env:TEMP\themis-mcp-alias-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe` — passed.
  - `& "$env:TEMP\themis-mcp-alias-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe --tls` — passed, including missing-key rejection.
- NDJSON raw-key regression on 2026-11-29: before the fix, admin and
  auth-disabled bulk requests overwrote an actual tenant relational row and
  tenant-namespaced index/vector keys. Requests now reject `tenant:`-prefixed
  keys and any colon-delimited tenant-mapped table component before writing;
  other valid lines are still processed and per-line failures reported. The
  `total` count includes each parsed or malformed line once even when a parsed
  document is rejected. This is a conservative compatibility change for
  existing raw document keys and does not protect unrelated internal key forms.
  - `cmake --build .\build-msvc-windows-debug --target module_server_test_entity_api_raid_integration_focused themis_server --config Debug --parallel 6` — passed.
  - `.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_entity_api_raid_integration_focused.exe --gtest_brief=1` — 13 passed.
  - `& "$env:TEMP\themis-mcp-ndjson-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe` — passed.
  - `& "$env:TEMP\themis-mcp-ndjson-2fb558cd\Scripts\python.exe" tests\server\test_mcp_server_startup.py --binary build-msvc-windows-debug\bin\themis_server.exe --tls` — passed, including missing-key rejection.
- Unscoped transaction entity operations reject reserved tenant-encoded table
  names, and HTTP entity GET/PUT/DELETE/batch key parsers reject extra `:`
  delimiters. The focused transaction and Geo-delete regressions are included
  in the passing active-build suites recorded above.
- P0 implementation slice (2026-12-05): `PolicyEngine` now exposes canonical
  tenant-plus-collection resources (`tenant-collection:v1:` followed by
  lowercase hex tenant and collection bytes), explicit exact grant evaluation,
  a live policy generation, and a shared commit lease. Wildcard subjects and
  resources, empty policies, and external evaluators without a participating
  generation fail closed. Tenant Entity API requests consult this interface
  but remain denied before storage because the handler still uses an unscoped
  entity path. `Transaction::commitWithFence()` holds an optional RAII lease
  through commit and rolls back when revalidation fails.
- MCP approval remains fail-closed and is not connected to the new fence:
  server-owned MCP currently has no shared tenant entity transaction service
  or typed pre-commit authorization callback, and `AuthMiddleware` credential
  revision validation does not hold revocation through commit. Network handler
  exposure and REST approval remain unchanged. Focused new tests are pending a
  Windows build/run; this slice is not P0 closure evidence.

## Delivery phases

### Parallel agent execution blueprint

This execution split is a coordination plan, not permission to enable network
CRUD. All agents work from the canonical sources named below, return exact
commands and evidence, and stop at their stated boundary. One integrator owns
shared-file merges and the final exposure gate.

#### Wave 0 — Parallel contract preparation (A, B, C)

- **Agent A — Entity contract:** define collection/primary-key rules, tenant
  table mapping, `BaseEntity` serialization, transaction/commit behavior,
  legacy `entity:` migration, and the required encryption, CDC, index, Geo,
  RAID, replication and write-concern side effects. Deliver an interface
  proposal, failure matrix and migration decision; do not edit the MCP registry
  or implement a TransactionManager shortcut. Primary evidence:
  `src/server/entity_api_handler.cpp`,
  `src/transaction/transaction_manager.cpp`,
  `include/transaction/transaction_manager.h`,
  `include/storage/base_entity.h`, and this plan's verified baseline.
- **Agent B — Credential and approval contract:** specify provider-by-provider
  revalidation, non-reusable credential revisions, requester scope/tenant
  policy checks, provider failure behavior, and the revocation/execution race
  boundary. Bearer credentials must never be persisted. Deliver an auth result
  contract and test matrix; do not remove the current network fail-closed gate.
  Primary evidence: `include/server/auth_middleware.h`,
  `src/server/auth_middleware.cpp`, `include/auth/jwt_validator.h`,
  `include/auth/api_key_authenticator.h`, and `PendingApproval`.
- **Agent C — E2E and compatibility contract:** inventory HTTP/HTTPS,
  WebSocket/WSS, VS Code configuration, SDK process probes, tool-list/direct
  call behavior, and CTest registration. Produce a transport-by-operation
  matrix and regression checklist, including CRUD, replay, side effects,
  malformed input, and rollback expectations. Do not edit the network fixture
  or register tools while A/B contracts are unresolved.
- **Wave 0 merge gate:** an integrator reconciles A/B/C into one reviewed API,
  migration, identity, concurrency and compatibility contract. Resolve
  encryption failure semantics, legacy-row cutover, credential generation,
  policy consistency and revocation linearization before implementation. If
  any decision lacks evidence, keep the affected capability closed.

#### Wave 1 — Parallel implementation after contract approval (D, E, F)

- **Agent D — Canonical entity service:** implement only the agreed shared
  tenant-aware read/put/delete service and its unit/integration tests. Preserve
  or explicitly replace every required HTTP side effect and prove commit and
  partial-failure semantics. Own the agreed service files and entity-service
  tests; do not edit `McpServer` registry/wiring or approval code.
- **Agent E — Legacy data migration:** implement the approved idempotent
  migration/backfill or diagnostics/cutover separately from the service API.
  Verify retry, integrity, mixed old/new state, failure recovery and rollback.
  Do not introduce read fallback to global `entity:` keys and do not edit
  `McpServer` or AuthMiddleware.
- **Agent F — Auth and delayed approval:** implement only after Agent B's
  provider contract is approved. Own AuthMiddleware/provider revision changes,
  approval validation and isolated auth/approval tests. Bind the verified
  requester, tenant, scope, policy resource and credential generation without
  storing bearer credentials. Preserve fail-closed behavior for unsupported
  providers; do not enable CRUD tools.
- **Wave 1 merge gate:** D/E/F must merge and pass targeted tests before MCP
  integration. D and E share the entity storage contract and require the
  Wave 0 interface; F must use the same tenant/collection contract and can
  proceed in parallel only after both A and B have been reconciled.

#### Wave 2 — Serialized MCP integration and exposure (G, integrator)

- **Agent G — Network wiring:** after D/E/F are merged, inject the shared
  service and authorization decision into HTTP and WebSocket tool dispatch.
  Expose only tenant-safe CRUD with per-tool allowlisting, exact collection
  policy and trusted identity. Own the MCP registry/dispatch files and
  transport tests; do not enable index DDL or listing.
- **Integrator — Final E2E gate:** serialize edits to
  `src/server/mcp_server.cpp`, `src/server/http_server.cpp`,
  `tests/server/test_mcp_network.cpp` and
  `tests/server/test_mcp_server_startup.py`. Verify HTTP/HTTPS and
  WebSocket/WSS write-read-delete, cross-tenant/cross-collection denial,
  no-side-effect failures, credential/scope/policy revocation, replacement,
  replay, concurrent claims, audit redaction, SDK interoperability and VS Code
  configuration. Require focused unit tests, process probes and CTest
  registration/results from the active build profile.
- **Release gate:** only the CRUD tools whose complete acceptance matrix
  passes may be re-enabled. Index `create`, `drop` and `list` remain a separate
  workstream until persisted tenant isolation and exact index-policy behavior
  have independent evidence. Production readiness still requires human review.

#### Shared-file and parallelism rules

- Never run two implementation agents on the same file set. `mcp_server.cpp`,
  `http_server.cpp`, the MCP network fixture and CMake test registration are
  integrator-owned during Wave 2.
- Entity storage and migration agents coordinate through the Wave 0 service and
  key-format contract; they must not invent separate canonical formats.
- Auth/approval tests may be added independently only when they do not edit
  the shared MCP transport fixture; otherwise the integrator applies them after
  implementation.
- Each implementation agent returns changed paths, exact build/test commands,
  outcomes, unverified risks and explicit confirmation that no tool exposure
  was enabled outside its assigned scope.

#### Wave 0 synthesis — evidence collected, contract gate still open

The parallel read-only analyses are complete. They establish the following
constraints, but do not approve implementation or network exposure:

- The HTTP entity handler and tenant transaction API are not interchangeable.
  The handler owns encryption, CDC, index, Geo, RAID and replication/write-
  concern behavior; the transaction path owns tenant mapping and MVCC/index
  atomicity. A shared service must reconcile both contracts rather than route
  MCP directly to either implementation.
- Existing live `entity:` rows have no verified read fallback or completed
  backfill path. The current proposed policy is explicit inventory and
  migration/cutover evidence, never a silent global-key fallback. Whether an
  idempotent migration is required depends on that inventory and remains an
  approval gate.
- Static bearer tokens and API-key IDs can be removed and re-added or replaced
  without changing their visible identity. Principal, raw-token hash, or key
  ID alone therefore does not prove credential continuity. Provider revision
  handles must change on replacement and must come from the authentication
  decision; providers without an established revalidation contract stay
  fail-closed. JWT JTI/blacklist support is optional in the current wiring and
  does not establish a general solution for JWT, Kerberos or mTLS.
- Approval claiming is at-most-once, but a separate live authorization check
  followed by mutation has a revocation race. The contract must state a
  linearization/fencing boundary and how credential, tenant and policy
  changes interact with transaction commit. Until that is implementable,
  network approvals remain unavailable.
- HTTP and WebSocket already carry a verified principal into tool dispatch,
  but the network gate rejects tenant identities and the shared registry does
  not implement per-caller tool profiles. A future tenant-safe path must use
  the same allowlist, trusted context and exact collection policy on both
  transports; hiding a tool in `tools/list` is not sufficient without denying
  direct calls.
- `list_indexes` enumerates global index metadata and `vector_index_list`
  delegates to it. Both are now removed from network MCP alongside index DDL,
  including for unscoped admins, pending a separately defined and tested
  authorization/isolation contract. Direct/stdio dispatch is unchanged.
  The focused network registry and local dispatcher cases passed; pinned SDK
  process probes verified discovery and direct-call denial over HTTP/HTTPS and
  custom WebSocket/WSS. This restriction does not classify other schema or
  metadata tools.

**Current gate state:** the A/B design candidates and C's transport/test
inventory have been delivered, but the implementation contracts are not yet
approved. The integrator must reconcile them into one compatible API,
side-effect/error contract, legacy-data decision, provider matrix, and
revocation/commit boundary with transport acceptance evidence before Agents
D/E/F integrate these capabilities. Credential revision plumbing is an
implemented prerequisite, not approval of the remaining contracts. No CRUD
tool is to be re-enabled as part of this synthesis.

The legacy inventory investigation made no storage changes. An operator
contract must first define tenant ownership, malformed keys, collisions,
snapshot consistency, iterator errors, and sensitive output for both global
and tenant-prefixed legacy keys. A snapshot-bound iterator can report errors;
`scanPrefix` alone cannot establish inventory completeness.

The Windows Debug auth-middleware and API-key CTests previously reported success
without running test cases because their binaries used separate GoogleTest
registries. Their focused targets now avoid that linkage and reject empty test
registries. Prior CTest success for these two targets is not test evidence;
the corrected binaries ran 75 auth-middleware and 36 API-key tests. Other
targets using the shared GoogleTest/GMock link set require separate review.
The MCP network, graph and HTTP approval binaries register their test cases;
three selected MCP network approval cases were rebuilt and executed successfully.
USB validation previously deadlocked when a stale cache triggered nested
acquisition of its non-recursive mutex; it also skipped an initial refresh before
`initialize()`. Both paths now refresh under the existing lock, with focused
tests for stale missing USB, removed license and pre-initialization validation.
Cached USB status is still not an immediate-revocation or commit-fencing
guarantee and must not be used to enable delayed network approvals.

#### Wave 0 candidate contracts — review required

The following options synthesize the read-only agent proposals. They are
implementation-ready design candidates, not approved API changes.

**Entity service candidate (Agent A):**

- Introduce one shared service used by HTTP and MCP adapters. Its logical
  request contains verified identity (principal, tenant and groups), action,
  validated logical collection, primary key, optional typed `BaseEntity`, and
  operation options. It must not accept a physical tenant table or arbitrary
  raw storage key from a caller.
- The service owns tenant-to-physical-table mapping and invokes typed
  `TransactionManager` operations. HTTP retains request parsing/status mapping;
  MCP maps a strict tool schema to the same service request. Authorization
  must be enforced at a non-bypassable shared boundary: verify exact
  collection/action policy and tenant status before storage access, without
  treating request-time groups as approval-time authority.
- Results must distinguish `not_found`, `invalid`, `denied`, `conflict`,
  `failed`, and `indeterminate`, and report whether the primary mutation
  committed. This is required because the current HTTP handler can report an
  error after the primary write has committed.
- Current behavior to reconcile before coding:
  - Primary entity and secondary-index updates must commit consistently via
    the transaction path.
  - Encryption/decryption errors are caught and logged by the HTTP handler;
    whether missing encryption capability or failed encryption is a hard
    write failure is unresolved. The safe proposed default for schema-required
    encryption is fail closed, with no plaintext fallback.
  - CDC and Geo hooks currently behave best-effort; specify whether the shared
    service preserves this or introduces durable retry/outbox semantics.
  - RAID and replication/write-concern failures may occur after primary
    commit. The result and HTTP/MCP response must state committed/indeterminate
    accurately and must not imply rollback.
- The proposed data cutover never falls back to global `entity:` live keys and
  never migrates silently on first access. First inventory legacy rows and
  collisions; if migration is required, define a separately authorized,
  audited, idempotent backfill with verification and rollback before enabling
  tenant CRUD.
- Proposed acceptance tests: same-tenant CRUD and index consistency;
  cross-tenant/wrong-collection denial before all side effects; no caller
  tenant override; transaction abort preserves entity/index state; unchanged
  HTTP response compatibility; encryption failure with no plaintext
  persistence; CDC/Geo fault behavior; post-commit RAID/write-concern failure
  reports committed state; and no legacy-key fallback.

**Approval contract candidate (Agent B):**

- A pending operation may retain the verified requester, tenant, tool,
  operation, canonical collection resource and opaque, non-reusable
  credential/authorization generations. It must not retain bearer tokens,
  API-key secrets, tickets or other reusable credentials. Request-time groups
  are audit context only, not current authorization.
- Before execution, consume the claim once, verify the original credential
  remains active and unchanged, re-check current principal/tenant/scope and
  exact resource policy, and deny on identity mismatch, revision change,
  expiry, provider/policy error or missing tenant state.
- Static tokens and API keys are candidates only if authoritative stores
  provide a generation that changes on revoke, replacement and any
  authorization-affecting update. Principal, raw-token hash and public key ID
  alone are insufficient due to replacement/ABA.
- JWT support requires fresh signature/issuer/audience/expiry/scope validation
  plus an authoritative revocation/generation source; optional JTI/blacklist
  wiring is not evidence that every JWT can be revoked. Kerberos and mTLS
  remain unsupported until their providers expose a fresh identity and
  revocation check. Every unsupported provider stays fail closed.
- A revalidation check followed by a mutation is not atomic. The contract
  must define the serialization/fencing point and couple current credential,
  tenant and policy revisions to the entity transaction commit. If revisions
  cannot be checked within that commit boundary, describe the residual race
  explicitly and keep network approvals disabled rather than claim immediate
  revocation.
- Proposed tests: revoke, replace, expire and outage for each enabled provider;
  scope/tenant/policy changes and exact-resource mismatch; no secret in pending
  state or audit; races between revocation and commit; no side effects on
  denial; replay and concurrent approvals remain at-most-once.

**Integrator merge gate:** confirm the service authorization boundary,
encryption fail-closed behavior, CDC/Geo retry contract, legacy inventory and
cutover policy, supported credential providers, and commit-fencing guarantee.
Any unimplemented or unverifiable capability remains excluded from the tool
allowlist.

### Phase 1 — Contract and call-path design

- Define the authenticated MCP request-context type and its lifetime across
  HTTP and custom WebSocket dispatch.
- Define the MCP access model: transport authentication, tenant-safe tool
  allowlist, per-operation scopes, exact collection resource format and
  admin behavior. Match the entity API's scopes/actions and use the exact
  collection name as policy resource, consistent with the HTTP RAG collection
  policy; explicitly require policy for tenant operations.
- Select the shared canonical entity operation path after reconciling
  `EntityApiHandler`, `TransactionManager`, `BaseEntity`, and existing index
  update behavior. Prefer a shared path that can use tenant transactions while
  preserving encryption, CDC, replication and optional geo effects. Do not
  call the transaction manager directly if that bypasses these effects, and
  do not adapt raw JSON by assumption.
- Define how pending approvals detect token revocation and policy/tenant
  changes without storing credentials.
- Document any MCP schema or local-stdio compatibility change before coding.

### Phase 2 — Trusted context and authorization

- Propagate the verified context through HTTP and WebSocket tool dispatch and
  approval creation.
- Authorize each tenant tool against the authenticated tenant, operation scope
  and exact collection resource; reject missing context and default-allow
  policy outcomes.
- Filter `tools/list` for the caller's safe allowlist and deny direct calls to
  tools that are hidden from that caller.

### Phase 3 — Canonical data operations and approvals

- Route the approved entity CRUD set through the selected canonical,
  tenant-aware operation path.
- Revalidate saved requester authorization, tenant state and collection policy
  immediately before delayed execution; preserve single-use approval claims.
- Keep index DDL and all not-yet-scoped data tools disabled for tenant callers.

### Phase 4 — Regression and integration tests

- Verify same-tenant/same-collection access and cross-tenant and
  cross-collection denial for read, write and delete.
- Verify client-supplied tenant overrides, malformed collection/key components,
  missing policies, disabled tenants and direct calls to hidden tools are
  denied.
- Verify HTTP and WebSocket paths use the same verified context and cannot
  disagree about identity.
- Verify policy, tenant and credential revocation between approval request
  and execution denies execution; verify approval replay and concurrent claims
  still execute at most once.
- Verify existing admin-only behavior and non-MCP entity behavior remain
  unchanged except for any explicitly documented MCP schema change.

### Phase 5 — Hardening and controlled exposure

- Run focused tests under the supported MCP build configuration and inspect
  audit output for requester/approver attribution without secrets.
- Confirm every network-visible database-backed tool is either tenant-scoped
  and tested or unavailable to tenant callers.
- Re-enable only the entity tools covered by passing acceptance evidence.
  Treat index DDL as a separate gate; no blanket registry restoration.

### Phase 6 — Documentation and sign-off

- Update `src/server/API.md`, `src/server/ROADMAP.md`, and the relevant
  developer-wiki entry from verified implementation and test results.
- Record compatibility changes, supported transport/tool matrix, limitations,
  and exact validation commands. Do not regenerate wiki manifests/status files
  while their current worktree changes are unresolved.
- Require human review before closing the roadmap item or describing MCP as
  production-ready.

## Current blockers and risk

- The canonical entity contract is unresolved: tenant transaction methods use
  typed entities and table/primary-key addressing, while the MCP handlers
  accept arbitrary JSON and raw storage keys. The HTTP entity handler also
  owns encryption, CDC, replication and optional geo behavior that a direct
  transaction-manager call would otherwise bypass.
- The HTTP entity access guard rejects tenant-scoped identities before storage
  access. Exact table-resource policy is now enforced for authenticated,
  unscoped non-admin HTTP entity operations, but this does not provide
  tenant-aware storage or tenant-bound collection mapping. The transaction
  entity path now uses the canonical
  relational row and a
  KeySchema-safe tenant table mapping, but it is still not a drop-in replacement
  for `EntityApiHandler`: it does not provide that handler's encryption, CDC,
  replication, RAID, and Geo side effects. Existing legacy live `entity:` rows
  are not read as fallback or bulk-migrated. The HTTP handler's single and
  batch delete Geo hooks now use the canonical relational key, but this does
  not establish a shared tenant-aware operation path or MCP-specific
  collection-policy mapping. Do not route network MCP CRUD through the
  transaction manager until the shared operation path, migration, remaining
  side effects, tenant isolation, and delayed-approval revalidation contracts
  are selected and tested.
- `HttpServer` does not currently inject its `TransactionManager` into
  `McpServer`; MCP constructs a separate `SecondaryIndexManager` from storage.
- Verified request context and supported credential revisions are retained in
  pending approvals, but authenticated and tenant-scoped claims are consumed
  without execution: live tenant, credential and policy revalidation is not
  performed at approval time.
- Static tokens can be removed or replaced under the same token value, and API
  key credentials can be replaced under the same public key ID. A principal,
  token digest, or key ID alone cannot distinguish the old authorization from
  a newly installed credential. Installed static tokens and API keys now use
  non-reusable opaque revisions from the successful authentication decision.
  USB-protected static-token and API-key scopes fail closed in scope-aware
  revision checks; empty-scope checks only establish credential activity. This
  is not a full authorization decision or a commit fence.
  `JWTValidator` supports optional JTI and blacklist checks, but
  `AuthMiddleware::enableJWT` does not configure a blacklist or require JTI;
  JWT execution cannot be enabled on the assumption that per-token revocation
  is available. Other providers also need explicit live-validation contracts.
- The revalidation design must define the authorization decision's
  linearization point and the behavior of revocation or policy changes racing
  with execution. JWT key revocation already allows validations past its
  revocation check to complete; a check followed by an uncoordinated mutation
  does not by itself guarantee stronger semantics.
- Network MCP's admin-only gate and shared tool registry do not provide a
  tenant-specific tool profile.
- The active worktree has pre-existing staged and unstaged changes in the MCP
  sources, tests, module docs and generated wiki files. Review those diffs
  before implementation; do not overwrite or regenerate them blindly.

Until these blockers are resolved and the acceptance evidence is passing, the
existing tool removal and tenant rejection are the correct fail-closed behavior.

## Latest integration evidence

- USB-protected scopes now pass the same post-provider gate for static tokens,
  API keys, JWT, Kerberos and mTLS. API-key behavior changes when USB protection
  is configured. The placeholder verifier key and lack of Kerberos/mTLS
  end-to-end evidence remain open; the cached decision is not a commit fence.
- Incomplete approval contexts containing groups or a credential revision also
  fail closed and cannot be replayed. Full live revalidation is not implemented.
- HTTP entity batches discard prepared writes on index/preparation failure,
  reject repeated valid keys before mutation, and run Geo/CDC hooks only after
  commit. Single and batch PUTs attempt to remove supported previous JSON
  geometries after commit. These hooks remain best-effort: binary/encrypted
  preimages, hook failures, older stale entries, concurrent writes, unique
  conflicts across batch entries, and legacy cutover remain open. Geo PUT
  hooks consume the original JSON, while encryption can change the stored
  representation. These changes do not make MCP CRUD tenant-safe.
- The new entity batch test initially linked no GTest cases on Windows because
  of separate GMock/GTest registries. Its target now omits unused GMock and
  fails if no tests are linked; all five cases ran and passed. The focused
  auth binary ran 80 tests successfully.
- `ctest --test-dir build-msvc-windows-debug -C Debug -R
  '^test_auth_middleware_auth_FocusedTests$' --no-tests=error --output-on-failure`
  passed. The graph/approval focused CTest passed. Network, entity RAID and
  transaction CTests passed before the final repeated-key batch change.
- Developer-wiki dry runs now validate existing artifacts; generated files use
  LF on Windows so their manifest hash survives Git normalization. Wiki sync
  reported no findings and a subsequent dry run reported no source delta.
  `python -m pytest tests\test_ai_dev_llm_wiki_sync.py
  tests\test_doc_metadata_gate.py -q` passed 22 tests.
- Kerberos now requires an exact server-side role-to-scope grant for any
  nonempty scope; mTLS denies nonempty scopes until trusted role grants exist.
  The mTLS regression exercises the PEM provider with chain verification
  disabled, not a trusted TLS handshake. Kerberos ticket integration remains
  unverified. These restrictions do not replace authorization revalidation.
- Entity Geo deletion now handles JSON `location` and `geom` GeoJSON aliases
  in both single and batch deletion. Four parameterized regressions verify
  object/string variants and persisted index cleanup through a fresh index
  manager. Binary/encrypted preimages, post-commit hook failure and concurrent
  mutation remain open.
- Cold non-batch spatial mutations now load persisted entries before updating
  the in-memory tree; iterator and malformed-sidecar errors reject mutation and
  leave the tree unbuilt for retry. Spatial queries now throw on those cold-load
  errors rather than return partial results. A focused server executable ran
  50 tests, including injected WAL and SST failures; its CTest passed. The
  isolated build had MCP, WebSocket and Content disabled. Checked non-batch
  config and bucket reads now reject corrupt data and read failures before
  mutation, preserving additional bucket fields. The focused executable and
  CTest passed 63 tests. Spatial batch rollback, unchecked search and
  `hasSpatialIndex` config reads, and writer races remain unresolved.
- Single entity deletion now defers Geo cleanup until the storage/index delete
  succeeds. A real RocksDB WAL-append failure regression reproduced loss of the
  in-memory Geo entry while the entity remained; cleanup is still best-effort,
  non-transactional and not fenced against concurrent writes.
- A correct unique-index batch fix needs batch-visible indexed preimages and
  tombstones plus error-reporting metadata access. Existing metadata helpers
  cannot safely enumerate all unique index types on lookup failure, and a
  blanket one-operation-per-table restriction would disable ordinary batches.
  Concurrent writes and index-lifecycle changes also require a separate fence.
- Persisted metadata can be ambiguous: a regular column `a+b` and composite
  columns `a`, `b` use the same metadata key, while a non-unique partial
  predicate ending `|unique` can equal a different unique predicate's value.
  Existing records cannot be classified safely without external information.
  New DDL rejects `+` in regular column names, `:` in composite table names,
  and every `|` in partial predicates, including string literals; it does not
  migrate existing rows. Five real-RocksDB DDL tests passed twice and 20
  isolation tests passed using a manually linked consumer and an updated
  modular storage DLL. A versioned encoding, explicit migration policy and
  error-reporting metadata loader remain prerequisites.
- `metadata://database` now lists the named built-in entity and index
  operations only when registered; registration is not a backend-readiness
  or authorization guarantee. The SDK regression reproduced the incorrect
  advertisement against the old server. A full MSVC rebuild of the server
  and both focused MCP targets succeeded; the graph/dispatch executable
  passed 59 tests with one skipped and the network executable passed 37 with
  two disabled. The SDK process probe passed over HTTP/WebSocket and, on
  isolated retry, HTTPS/WSS. The first HTTPS probe timed out at
  `server/discover`, before reading metadata; its cause remains unconfirmed
  and the retry does not establish TLS reliability under load.

### Remaining unique-index work

The following are source-review findings, not a passing end-to-end guarantee:

- A temporary, isolated regular-unique-index reproduction against the
  existing storage DLL accepted two different primary keys with the same
  unique value in one caller-owned batch, committed it, and returned both
  keys from an equality scan. This confirms the defect for that index type
  only; it is not evidence for the other unique index types or races.
- A real RocksDB caller-owned-batch reproduction previously confirmed that
  two primary keys with the same regular unique value could both be staged and
  committed. The current fail-closed guard now rejects caller-owned ordinary
  `WriteBatchWrapper` writes and `putBatch` before mutation when checked
  metadata identifies a unique regular, composite, sparse or partial index;
  metadata iterator errors and unknown encodings also reject. This deliberately
  blocks unique-index updates and delete/release-and-reuse within those batch
  APIs. The focused Windows Debug Ninja target linked successfully after CMake
  regeneration, and its real-RocksDB executable passed all seven tests. Two
  added `putBatch` regressions prove that duplicate primary keys in one chunk
  cannot leave stale index entries and an empty key in a later chunk cannot
  allow an earlier chunk to commit:
  `.\build-msvc-windows-debug\bin\tests_by_module\index\Debug\module_index_test_secondary_index_unique_batch_guard_focused.exe --gtest_fail_if_no_test_linked`.
  `python -m pytest -q -p no:cacheprovider tests\test_ai_dev_llm_wiki_sync.py
  tests\test_doc_metadata_gate.py` passed all 22 tests; `git diff --check` and
  `git diff --cached --check` passed.
- This guard prevents the ordinary-batch paths from claiming batch-visible
  unique ownership; it does not implement that ownership. The checked
  `WriteBatchWithIndexWrapper` still needs integration for all four index
  kinds, same-PK updates, preimages, tombstones, order-sensitive release,
  rollback, and iterator/read failures before those operations can be enabled.
  `putBatch` chunks remain independently committed. The MVCC index helpers
  also scan persisted index keys while holding transaction sentinel locks for
  only some index types; repeated unique writes within one transaction have
  not been shown to see all earlier staged index mutations. Do not treat the
  MVCC overload as a safe substitute for multi-row unique batch writes.
- Secondary-index metadata cache entries now use an open-database lifetime
  identity in addition to the table name. Invalidation rejects publication
  by an in-flight metadata load. A modular CMake build of the storage DLL and
  a manually linked consumer ran 20 real-RocksDB tests twice, exercising
  cross-database unique flags for all four index types, DDL invalidation,
  reopen, move assignment, wrapper-address reuse, and the shared singleton
  across the DLL boundary. This does not resolve metadata read failures, batch
  visibility, or concurrent writer/DDL fencing.
- Indexed-write-batch construction now passes `overwrite_key` to the correct
  RocksDB argument, and commit uses `GetWriteBatch()`. Eight tests passed twice
  in an independently linked real-RocksDB executable, not the CMake target.
  The wrapper now also exposes checked DB-plus-batch point reads and prefix
  scans, and blocks checked reads and commit after a failed batch mutation
  until rollback. Twenty-two real-RocksDB tests passed twice in a manually
  linked executable against the current modular storage DLL, including a
  mixed-mutation reference-model test and the close-during-scan guard.
  Existing optional reads still conflate errors with absence.
  Secondary-index and HTTP batch paths still use the ordinary write batch:
  they do not consume the checked view and the confirmed conflict remains.
  Integrate preimages, scans, tombstones, rollback, and commit lifecycle before
  claiming intra-batch uniqueness. `putBatch` commits each chunk separately;
  tests and documentation must not imply all-chunk atomicity.
- An intra-batch overlay alone does not serialize concurrent writers or index
  DDL. Establish and test a shared, commit-spanning fence for every relevant
  mutation and lifecycle path before asserting system-wide uniqueness.
  Existing data and index backfill must be validated before enabling the gate.
- Preserve existing key encoding until its collisions, empty-value behavior,
  and migration implications have an explicit contract. Report unique
  conflicts with a typed result, distinct from storage and metadata errors;
  do not infer error categories from message strings.
- Include read/iterator/metadata failure injection, commit failure, rollback,
  chunk boundaries, competing writers, DDL races and index backfill in the
  acceptance tests. HTTP Geo/CDC preimages and their side effects remain a
  separate constraint on permitting repeated primary keys.

### Windows index-test build investigation

The focused index target's object path is 270 characters in this worktree.
Running its exact generated compiler command from the original build directory
reproduced MSVC C1083; running the same command from a short junction to that
directory compiled the object successfully. This isolates a path-length
workaround, not a verified full target build. The Visual Studio environment
setup also reported errors, and the full target and unique-index regression
have not yet been run through CTest. A separately linked index-test executable
did register and run ten tests against an isolated patched storage DLL built
from the changed index object and existing build objects. This reproduced and
fixed a v1 range scan returning partial results after a transient cancellation
probe and a reversed existing-range scan losing its stop reason; it does not
replace a complete target build. The focused CTest now
excludes unused GMock and fails when no tests are linked. A complete build from
a short workspace/build path remains required.
Clearing the inherited `VSINSTALLDIR` in the build process before invoking
`vcvars64.bat` initialized the Visual Studio environment successfully; the
environment change was process-local.
