---
Author: "ThemisDB Team"
Created: "2026-12-06"
Last Updated: "2026-12-07"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# MCP Build and Test Evidence — 2026-12-06

## Scope and limits

Evidence-only execution in
`C:\Users\mkrueger\.copilot\session-state\2fb558cd-0e9b-4562-9753-b6eb69e2fc57\files\mcp-e2e-develop`.
The canonical context is `src\server\ROADMAP.md`, the
`ai_working\MCP_HUMAN_ACTIVATION_SIGNOFF_2026-12-06.md` gate record,
`AI_WIKI_INTEGRATION_PLAYBOOK.md`, and
`ai_context\developer_llm_wiki\BUILD_TEST_CI_AND_OPERATIONS.md`.
This record is not a release or activation approval.

Before starting, `Get-CimInstance Win32_Process | Where-Object { $_.Name -match '^(ninja|cl|ctest)(\.exe)?$' }` returned no matching processes.
Both CMake caches identify this checkout as their source and build roots.
No foreign `C:\Projects-ThemisDB` or `F:` build was used. The initial Debug
work did not need a drive mapping; the later scoped Release build used a
temporary `Z:` mapping to shorten MSVC object paths. Debug and Release CTests
overlapped in time; a separate Ninja process for
`test_transaction_finalization_focused` appeared later and was not started or
stopped by this run.

`git status --short` failed: this checkout's `.git` file points to an invalid
worktree. Consequently the branch, source revision, clean-tree state and
identity of either binary with a particular commit cannot be attested.
No activation settings were changed in the initial evidence run. The later
follow-up made the two test-only corrections listed below; production behavior
and activation gates were not changed.

## Environment and attempted setup

The existing Debug build is `build-msvc-windows-debug`; the scoped Release
build is `build-msvc-mcp-clean-nogrpc-nollm`. The latter cache has tests, MCP
and WebSocket enabled and gRPC disabled; HTTP is set on and LLM off. The
existing Release `bin\themis_server.exe` exists, is 18,170,368 bytes and has
SHA-256 `1268DEB5E988850188584E78184B181E5B076A8107EB8AC3C3726F759E0037E8`.
Existence is not a server startup or production-profile test.

The first build and Release CTest attempts used `call vcvars64.bat >nul &&`
and both **failed before executing CMake/CTest** with exit 1. Visual Studio
setup reported extension initialization errors for `cmake.bat` and
`ConnectionManagerExe.bat`. A subsequent attempt retained its partial Windows
SDK environment and added the MSVC include/library directories explicitly.
The exact successful invocations below were run from the repository root.
The first two use the literal `%INCLUDE%`/`%LIB%` form used in the run; their
results are incremental, not proof of a clean compiler environment.

## Debug build

```powershell
& $env:ComSpec /c 'set "TEMP=%CD%\mcp-test-tmp" & set "TMP=%CD%\mcp-test-tmp" & call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 & set "INCLUDE=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\include;%INCLUDE%" & set "LIB=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\lib\x64;%LIB%" & cmake --build .\build-msvc-windows-debug --config Debug --parallel 4 --target module_server_test_mcp_http_approval_focused module_server_test_mcp_network_focused module_server_test_entity_api_raid_integration_focused module_test_tenant_manager_focused module_server_test_mcp_graph_query_focused module_server_test_mcp_kg_tools_focused'
```

**PASS**, exit 0. Ninja rechecked globbed directories and relinked
`module_test_tenant_manager_focused.exe`; the other requested targets were
already up to date. This is an incremental target build, not a clean rebuild
of all source files or a production build.

## Debug CTest

```powershell
& $env:ComSpec /v:on /c 'set "TEMP=%CD%\mcp-test-tmp" & set "TMP=%CD%\mcp-test-tmp" & call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 & set "INCLUDE=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\include;!INCLUDE!" & set "LIB=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\lib\x64;!LIB!" & ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -R "^(tenant_manager_focused|test_entity_api_raid_integration_server_FocusedTests|test_mcp_(graph_query|http_approval|kg_tools|network)_server_FocusedTests|mcp_stdio_.*|mcp_feature_(default_off|explicit_on|explicit_off))$"'
```

The broad matrix was also executed on 2026-12-06. It did **not** pass as one
19/19 run: Graph, HTTP approval, and Network exceeded their individual CTest
timeouts (120 s / 120 s / 600 s) under the combined matrix. The remaining
16 selected tests passed. This timeout is not treated as a product failure,
but the 19/19 broad-matrix claim is withdrawn.

The three affected targets were rerun individually and passed:

| Target | Isolated CTest result |
|---|---|
| `test_mcp_graph_query_server_FocusedTests` | PASS, 102.08 s |
| `test_mcp_http_approval_server_FocusedTests` | PASS, 82.74 s |
| `test_mcp_network_server_FocusedTests` | PASS, 538.61 s |

Isolated or separately executed evidence for the remaining matrix:

| Selection | Result |
|---|---|
| MCP feature default-off / explicit-on / explicit-off | 3/3 pass |
| `tenant_manager_focused` | pass, 2.46 s |
| entity API RAID integration | pass, 23.54 s |
| MCP graph query | pass, 79.79 s |
| MCP HTTP approval | pass, 47.99 s |
| MCP KG tools | pass, 13.52 s |
| MCP network | pass, 460.20 s |
| `mcp_stdio_*` | 10/10 pass |

CTest details: `build-msvc-windows-debug\Testing\Temporary\LastTest.log`.
The wrapper suppresses successful GoogleTest output, so CTest totals do not
establish individual GoogleTest counts or internal skips.

## Scoped Release CTest

```powershell
& $env:ComSpec /c 'set "TEMP=%CD%\mcp-test-tmp" & set "TMP=%CD%\mcp-test-tmp" & call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 & set "INCLUDE=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\include;%INCLUDE%" & set "LIB=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Tools\MSVC\14.44.35207\lib\x64;%LIB%" & ctest --test-dir .\build-msvc-mcp-clean-nogrpc-nollm -C Release --output-on-failure --no-tests=error -R "^(mcp_feature_(default_off|explicit_on|explicit_off)|test_graph_(index|exact_traversal)_GraphFocusedTests|test_mcp_(graph_query|http_approval|kg_tools|network)_server_FocusedTests|mcp_stdio_.*)$"'
```

The broad Release matrix on 2026-12-06 produced **18 passed, 1 timeout,
0 CTest skips**: MCP graph exceeded the 120 s CTest timeout. HTTP approval,
KG, network, graph index/traversal, feature gates, and stdio passed. The MCP
graph CTest was rerun individually and passed in 36.90 s. The extra network
CTest passed in 291.58 s in the isolated broad-matrix rerun.
`build-msvc-mcp-clean-nogrpc-nollm\Testing\Temporary\LastTest.log`
contains the CTest commands and results; successful GoogleTest detail is
suppressed by the wrapper. The separate comprehensive graph CTest is disabled
and was not selected.

This reuses an existing scoped Release build, not a newly identified,
clean current-source production build. Its cache records gRPC and LLM as off,
but later generated compiler metadata contains enabled LLM and gRPC-plugin
definitions; see the follow-up below. Therefore feature exclusion is not
established by the cache alone. The earlier production-relevant clean Release
configure failed due to insufficient disk, as recorded in
`ai_working\MCP_CLEAN_RELEASE_EVIDENCE.md`. That gate remains blocked; these
results do not replace production-profile, provider, parity, or positive
transport evidence.

## SDK and documentation checks

```powershell
python -c "import importlib.metadata as m; print('mcp=' + m.version('mcp')); print('websockets=' + m.version('websockets'))"
$env:PYTHONDONTWRITEBYTECODE='1'
python -m pytest -q -p no:cacheprovider tests\test_ai_dev_llm_wiki_sync.py tests\test_doc_metadata_gate.py
python scripts\ai-dev-llm-wiki-sync.py --fail-on-findings
```

- Installed versions: `mcp=1.21.0`, `websockets=12.0`.
- **SKIP / not run:** `mcp_sdk_interop`, `mcp_sdk_tls_interop`,
  `mcp_sdk_server_startup`, `mcp_sdk_server_startup_tls`; pinned requirements
  are MCP 2.3.0 and websockets 15.0.1. No packages installed. These are
  intentional skips, not observed CTest skip results or successful interop.
- Documentation tests: **22 passed**, 0 failed, 0 skipped, exit 0.
- Read-only wiki sync: **PASS**, exit 0, 0 findings, 8,120 sources,
  incremental delta 0 added / 0 removed / 2 changed, outputs not updated.
  The existing status snapshot was generated at `2026-12-06T13:21:16+00:00`;
  freshness is not a release guarantee.

Network MCP mutations and REST approval execution remain blocked. Approval
tests of the internal path and network denial/containment tests do not
authorize activation or prove successful network tenant operations.

## Follow-up evidence, 2026-12-06 15:50–15:52 CET

The existing Debug SDK interpreter was found at
`build-msvc-windows-debug\mcp-python-venv\Scripts\python.exe`: metadata
reports `mcp=2.3.0`, `websockets=15.0.1`. An unnecessary isolated install was
started before this interpreter was discovered, cancelled, and its incomplete
project-local venv removed; the system environment was not modified.
`.\build-msvc-windows-debug\mcp-python-venv\Scripts\python.exe -m pip check`
reported inherited conflicts: FastAPI requires Starlette below 0.39 but 1.10.0
is present, and Kubernetes requires urllib3 below 2.4 but 2.7.0 is present.
The MCP fixture probes below still passed; this does not establish a clean
Python environment.

Commands were run from the repository root with `TEMP` and `TMP` set to the
absolute path of a project-local `mcp-evidence-tmp` directory and
`PYTHONDONTWRITEBYTECODE=1`. The scratch directory was removed afterwards.
The precise commands below use the same local setup:

```powershell
New-Item -ItemType Directory -Force .\mcp-evidence-tmp | Out-Null
$env:TEMP=(Resolve-Path .\mcp-evidence-tmp).Path
$env:TMP=$env:TEMP
$env:PYTHONDONTWRITEBYTECODE='1'
$py='.\build-msvc-windows-debug\mcp-python-venv\Scripts\python.exe'
$net='.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_network_focused.exe'
$server='.\build-msvc-windows-debug\bin\themis_server.exe'
& $py tests\server\test_mcp_sdk_interop.py --binary $net
& $py tests\server\test_mcp_sdk_interop.py --binary $net --tls
& $py tests\server\test_mcp_server_startup.py --binary $server --scratch-root $env:TEMP
& $py tests\server\test_mcp_server_startup.py --binary $server --scratch-root $env:TEMP --tls
```

| Probe | Actual result |
|---|---|
| SDK HTTP test-fixture interoperability | **PASS**, exit 0: discovery, denied handlers, subscription and cancellation |
| SDK HTTPS test-fixture interoperability | **PASS**, exit 0: the same plus certificate/hostname rejection |
| Actual server startup HTTP / WS | **PASS**, exit 0: HTTP/MCP and WebSocket startup, entity operations and shutdown completed |
| Actual server startup HTTPS / WSS | **PASS**, exit 0: HTTPS/MCP and TLS WebSocket startup, missing-key rejection and shutdown completed |
| WS/WSS process-level assertions | **PASS**: startup, MCP/WSS traffic and shutdown assertions completed |

Both server probes were rerun successfully after stale startup assertions were
corrected and the existing server binary was linked with the tenant entity
service. The server executable is an incremental binary, not a verified clean
current-source production build. SHA-256:
`CCD509F0FD920AA543033F6A2882E7537A08B202A0DEB33B5AB27137BACCCC0D`.
The 2026-12-06 network fixture executable SHA-256 is
`EB26E525A797D255A0E256B5359ADC18766C90AF6EB5CC8D5A13F73333908CCE`.
Neither fixture interoperability nor failed process startup demonstrates
network mutation, approved replay, or production readiness.

The following existing focused executables were run directly with the same
`TEMP`/`TMP` setup, not through CTest:

```powershell
$entity='.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_entity_api_raid_integration_focused.exe'
& $entity --gtest_filter='EntityApiRaidIntegrationTest.TenantEntityServiceRequiresExactTenantCollectionAndCredential:EntityApiRaidIntegrationTest.TenantEntityServiceRevocationRollsBackStagedMutation:EntityApiRaidIntegrationTest.TenantHttpMutationsUseTheSharedFencedService:EntityApiRaidIntegrationTest.TenantCredentialAndPolicyFencesOrderDisableAndCommit:EntityApiRaidIntegrationTest.CredentialAndPolicyFencesOrderRevocationAndCommit:EntityApiRaidIntegrationTest.TenantCommitFenceOrdersRevocationAndIsAtMostOnce:EntityApiRaidIntegrationTest.AllConcernFailsWhenReplicaEndpointIsMissing:EntityApiRaidIntegrationTest.AllConcernFailsClosedWhenStrategyConstructionThrows:EntityApiRaidIntegrationTest.GeoDeleteReadsCanonicalEntityRow'
$approval='.\build-msvc-windows-debug\bin\tests_by_module\server\Debug\module_server_test_mcp_http_approval_focused.exe'
& $approval --gtest_filter='McpHttpApprovalTest.ApprovedEntityDeleteRequiresExactApproverGrant:McpHttpApprovalTest.ApprovedEntityDeleteRejectsCrossTenantApprover:McpHttpApprovalTest.ApprovedEntityDeleteRejectsRevokedRequesterOrApprover:McpHttpApprovalTest.ConcurrentApprovalClaimExecutesOnlyOnce:McpHttpApprovalTest.ChangedArgumentsOrResourceInvalidateApprovalWithoutMutation'
```

- Entity executable: **PASS**, 9/9, exit 0. Existing internal service and
  tenant HTTP-handler tests cover a positive PUT and DELETE, isolation and
  fence ordering. The revocation test removes the credential before calling
  the service; its name alone is not proof of a failure after staging.
- Approval executable: **PASS**, 5/5, exit 0. The internal concurrent-claim
  test executes exactly one approved tenant DELETE; denied grants, revoked
  credentials and altered bindings preserve the entity. It does not execute
  REST approval or network mutation. No new positive tests were necessary for
  these already-covered, narrowly scoped internal cases.
- Geo test verifies a successful non-tenant delete against the canonical row,
  **not** Geo rollback. The two non-tenant RAID/ALL tests explicitly assert
  that the primary row remains committed after a 503 with an indeterminate
  result; this is **not** atomic replication/write-concern rollback.
- Index, Geo, CDC, replication and write-concern rollback/parity for the
  tenant path: **NOT VERIFIED**. The production handler rejects certain
  configured side effects before tenant writes/deletes. The located pipeline
  rollback tests use in-memory/mock pipeline implementations and cannot
  establish production parity; they were not used as activation evidence.

CMake Tools `RunCtest_CMakeTools` for the four SDK and two focused test names
returned `Fehler beim Buildvorgang.` with no test results. A subsequent
`Build_CMakeTools` for `module_server_test_mcp_network_focused`,
`module_server_test_mcp_http_approval_focused`,
`module_server_test_entity_api_raid_integration_focused` and `themis_server`
returned result `-1`, with empty output; `GetDiagnostics_CMakeTools` reported
no diagnostics. Thus this follow-up has **no successful CTest or build**;
the direct executable results above are not relabeled as CTest. Git metadata
still points to an invalid worktree, so source revision and binary-to-source
correspondence remain unverified. The earlier clean Release and contract,
provider, side-effect and successful network-operation gates remain blocked.

Documentation checks for this update: `python -m pytest -q -p
no:cacheprovider tests\test_ai_dev_llm_wiki_sync.py
tests\test_doc_metadata_gate.py` **PASS**, 22/22; `python
scripts\ai-dev-llm-wiki-sync.py --fail-on-findings` **PASS**, zero findings,
8,120 sources, incremental delta 0/0/2, outputs not updated. Both evidence
documents have AI provenance and state activation remains blocked.

## Follow-up evidence — scoped Release and pinned SDK probes, 2026-12-06

This follow-up supersedes the earlier statement that no successful Release
CTest/build or server startup probe in this checkout was available. It does not
supersede the missing clean full-Release build, invalid Git metadata, or
activation blockers.

The two test-only corrections used for this run were:

- `tests\server\test_entity_api_raid_integration.cpp`: the loop case expecting
  HTTP 503 now explicitly requests `?write_concern=ALL`, so it exercises the
  intended validation branch.
- `tests\server\test_mcp_server_startup.py`: under the tested minimal profile,
  entity PUTs expect the configured Geo side-effect fence's HTTP 503 and
  verify no entity was persisted; subsequent allowed reads expect 404 for
  those absent entities. This aligns the probe with the fail-closed runtime
  contract and does not enable mutation.

### Build and focused Release tests

MSVC's original object paths exceeded the Windows path limit. Builds were
therefore invoked through a temporary `Z:` mapping of this checkout; the
long-path failure was avoided without changing CMake source or production
code. The successful target builds used:

```powershell
ninja -C Z:\build-msvc-mcp-clean-nogrpc-nollm -j4 themis_server module_server_test_mcp_http_approval_focused module_server_test_mcp_network_focused module_server_test_entity_api_raid_integration_focused module_server_test_mcp_graph_query_focused module_server_test_mcp_kg_tools_focused module_storage_test_rocksdb_exact_key_read_focused_focused module_graph_test_graph_exact_traversal_focused module_graph_test_graph_index_focused
ninja -C Z:\build-msvc-mcp-clean-nogrpc-nollm -j4 module_cache_test_cache_tenant_isolation_hardening_focused
```

The first build invocation passed; the cache tenant-isolation target was built
after its initial CTest auto-build hit the long-path failure. The selected
sequential Release CTest run then passed **23/23** in 304.34 seconds:

```powershell
ctest --test-dir Z:\build-msvc-mcp-clean-nogrpc-nollm -C Release --output-on-failure --no-tests=error -R "^(mcp_feature_(default_off|explicit_on|explicit_off)|test_cache_tenant_isolation_hardening_cache_FocusedTests|test_entity_(api_raid_integration|batch_commit)_server_FocusedTests|test_graph_(exact_traversal|index)_GraphFocusedTests|test_mcp_(graph_query|http_approval|kg_tools|network)_server_FocusedTests|mcp_stdio_.*|test_rocksdb_exact_key_read_focused_StorageFocusedTests)$"
```

This is a focused selection: feature gates (3), cache tenant isolation (1),
entity RAID/batch (2), graph traversal/index (2), MCP graph/approval/KG/network
(4), stdio (10), and RocksDB exact-key read (1). The source revision remains
unattestable because the checkout `.git` pointer is invalid.

### Current-source Windows Debug stdio and storage regressions

The current Session-checkout Debug build was used to verify the latest Windows
stdout-broker terminal-start behavior and the canonical graph-node storage
error path. `module_server_test_mcp_graph_query_focused` built successfully,
then this selection passed **11/11**:

```powershell
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure -R "^(test_mcp_graph_query_server_FocusedTests|mcp_stdio_frame_(normal|partial|concurrent|generation|overflow|unsupported|console|disk)|mcp_stdio_backpressure|mcp_stdio_cancellation_timeout)$"
```

The focused graph test and all eight stdio frame probes, the full-pipe
backpressure probe, and bounded cancellation-wait probe passed. In particular,
the partial-frame subprocess confirms a later transport start is rejected
after terminal broker failure; the backpressure test allows concurrent start
to return or reject and confirms no appended/interleaved frame.

The storage exact-key target initially hit MSVC `C1083: "": Invalid argument`
with the long checkout path. Rebuilding through a temporary `P:` mapping
succeeded, and the MCP KG and RocksDB CTests passed:

```powershell
cmake --build P:\build-msvc-windows-debug --target module_storage_test_rocksdb_exact_key_read_focused_focused --parallel 2
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure -R "^test_rocksdb_exact_key_read_focused_StorageFocusedTests$"
cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_kg_tools_focused --parallel 2
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure -R "^test_mcp_kg_tools_server_FocusedTests$"
```

Results: `test_rocksdb_exact_key_read_focused_StorageFocusedTests` **1/1** and
`test_mcp_kg_tools_server_FocusedTests` **1/1**. The latter verifies injected
storage failures surface as MCP `STORAGE_ERROR`. These are incremental Debug
test results, not a clean or production-profile build; network mutations,
REST approval, provider parity, and side-effect parity remain unverified and
fail-closed. Branch/commit attribution also remains unavailable because the
checkout `.git` pointer is invalid.

### Current-source MCP network E2E containment

The current incremental Windows Debug server/test targets were rebuilt before
running network-facing protocol probes. Focused network and approval tests
passed sequentially (2/2):

```powershell
cmake --build Z:\build-msvc-windows-debug --target module_server_test_mcp_http_approval_focused module_server_test_mcp_network_focused --config Debug --parallel 2
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^test_mcp_(http_approval|network)_server_FocusedTests$"
```

The MCP network fixture exercised pinned SDK 2.3.0 interoperability over HTTP
and TLS; both passed (2/2):

```powershell
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^mcp_sdk_(tls_)?interop$"
```

The process probes use `--server-profile minimal` and development HSM overrides.
The first current-source run exposed stale harness expectations: it asserted
HTTP 201 for admin entity PUT even though the configured Geo side-effect fence
correctly returns 503 before mutation. The harness was corrected to require
that 503 and then verify the entity GET returns 404. Afterward, real-process
HTTP/WS and HTTPS/WSS probes passed 2/2, and the MCP-disabled process probe
passed 1/1:

```powershell
cmake --build Z:\build-msvc-windows-debug --target themis_server --config Debug --parallel 2
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^mcp_sdk_server_startup(_tls)?$"
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^mcp_sdk_server_startup_feature_disabled$"
```

The passing probes verify discovery, empty tool/resource/prompt lists, rejected
handler calls, subscriptions, HTTP/HTTPS health and custom WS/WSS protocol
handling, authentication/Origin and certificate checks, and MCP-disabled
routing. Entity PUT remained fail-closed (503) with no persisted row (GET 404).
No positive tenant-bound network mutation or REST approval was attempted; this
is protocol and containment evidence only. These incremental Debug binaries
cannot be tied to a source revision because the checkout `.git` pointer is
invalid, and they do not establish clean or production-profile readiness.

### Current-source entity side-effect and rollback regressions (2026-12-07)

The existing Windows Debug build passed the focused entity side-effect and
transaction rollback matrix sequentially (**3/3**, 227.90 seconds):

```powershell
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^(test_entity_api_raid_integration_server_FocusedTests|test_entity_batch_commit_server_FocusedTests|test_transaction_manager_transaction_AutoFocusedTests)$"
```

The entity integration and batch suites cover preflight denial for configured
Geo/CDC/replication/RAID effects, no primary/index/spatial/CDC/WAL side effects,
and fail-closed handling without optional effect services. The transaction
suite includes a failed erase preparation that must preserve earlier staged
writes. This establishes selected local containment and rollback behavior; it
does not establish atomic coupling or parity for successful external effects,
delayed acknowledgements, or all provider races. Network writes and REST
approval remain fail-closed.

### Current-source provider, approval, and tenant-directory fences (2026-12-07)

The current Windows Debug build passed the focused authentication,
tenant-directory, and MCP approval tests sequentially (**3/3**, 62.29 seconds):

```powershell
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^(test_auth_middleware_auth_FocusedTests|test_mcp_http_approval_server_FocusedTests|tenant_manager_focused)$"
```

The selected coverage includes static-token replacement/revocation ordering,
non-expiring API-key revision fencing and expiry/provider fail-closed behavior,
JWT JTI blacklist validation without a commit revision, internal approval
binding/replay/concurrent claim and rollback, and tenant-directory generation
revalidation/waiting. These results validate internal primitives only. JWT,
Kerberos, mTLS and external policy providers still lack commit-participating
fences, and no positive network mutation or REST approval was run. Network
activation remains blocked.

### JWT configurable scope-claim wiring change (2026-12-07)

The source change now propagates `AuthMiddleware::JWTConfig::scope_claim` to
`JWTValidatorConfig`, normalizes configured string/array claims into exact
scopes, rejects malformed configured claim types, and removes an unreachable
duplicate scope-check block. Focused regression cases were added for default
`roles`, custom string and array claims, exact non-grants, and invalid claim
types. API-contract documentation and the Developer Wiki were synchronized;
documentation tests passed 22/22 and the wiki validation reported zero
findings.

The first CMake Tools attempt targeted the separate `C:\Projects\ThemisDB`
checkout and is not counted as evidence for this change. A subsequent focused
verification explicitly used this Session checkout and its existing
`build-msvc-windows-debug` directory:

```powershell
cmake --build 'C:\Users\mkrueger\.copilot\session-state\2fb558cd-0e9b-4562-9753-b6eb69e2fc57\files\mcp-e2e-develop\build-msvc-windows-debug' --target module_auth_test_auth_middleware_focused
ctest --test-dir 'C:\Users\mkrueger\.copilot\session-state\2fb558cd-0e9b-4562-9753-b6eb69e2fc57\files\mcp-e2e-develop\build-msvc-windows-debug' --output-on-failure -R '^test_auth_middleware_auth_FocusedTests$'
```

The target build passed (exit code 0), and `test_auth_middleware_auth_FocusedTests`
passed **1/1** (exit code 0). The build directory's `CMakeCache.txt` identifies
this exact Session checkout as `CMAKE_HOME_DIRECTORY`. The Session checkout's
`.git` pointer remains invalid, so Git diff/status validation is unavailable.
This change does not provide JWT credential commit fencing and does not change
any MCP activation gate.

### Metrics route peer authorization and version routing (2026-12-07)

The route audit found that `/metrics`, `/metrics/html`, and
`/api/plugins/metrics` used `extractClientIP()` for loopback authorization.
That helper prioritizes client-supplied forwarding headers, so a remote request
could appear loopback. These routes now authorize loopback only from the
verified socket-peer context injected by the HTTP session; the configured
`THEMIS_METRICS_TOKEN` remains an alternative. Requests without verified peer
context fail closed. The exact `/api/plugins/metrics` route is also exempt from
version redirection because its registered compatibility path is unversioned.

The current Session checkout built both focused targets successfully:

```powershell
cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_network_focused module_api_test_api_version_focused --config Debug --parallel 2
$env:GTEST_FILTER = 'McpNetworkTest.MetricsAuthorizationUsesVerifiedSocketPeer'
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -R '^test_mcp_network_server_FocusedTests$'
$env:GTEST_FILTER = 'RouteVersionRouter.NoRedirect_PluginMetricsEndpoint'
ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -R '^test_api_version_api_FocusedTests$'
```

Both focused CTests passed (1/1 each). The metrics regression covers all three
routes, a remote peer with forged `X-Forwarded-For`/`X-Real-IP`, an unverified
client-supplied internal peer header, IPv6 loopback, and a valid metrics token.
This is in-process route-level verification, not a full network process probe
or a refresh of the complete privileged-route inventory. It does not change
the MCP network mutation or REST approval activation gates.

### Pinned SDK and real-process probes

The build-local Python environment reports `mcp==2.3.0` and
`websockets==15.0.1`. These direct Python probes passed:

```powershell
$py='.\build-msvc-windows-debug\mcp-python-venv\Scripts\python.exe'
$server='Z:\build-msvc-mcp-clean-nogrpc-nollm\bin\themis_server.exe'
$net='Z:\build-msvc-mcp-clean-nogrpc-nollm\bin\tests_by_module\server\Release\module_server_test_mcp_network_focused.exe'
& $py tests\server\test_mcp_server_startup.py --binary $server --scratch-root $env:TEMP
& $py tests\server\test_mcp_server_startup.py --binary $server --scratch-root $env:TEMP --tls
& $py tests\server\test_mcp_server_startup.py --binary $server --scratch-root $env:TEMP --mcp-disabled
& $py tests\server\test_mcp_sdk_interop.py --binary $net
& $py tests\server\test_mcp_sdk_interop.py --binary $net --tls
```

The process runner starts the server with `--server-profile minimal`,
`--allow-stub-hsm`, and `--allow-degraded-build`, using isolated scratch
storage. These results are process-start and protocol smoke evidence under
development overrides, not a standard-profile production startup.

| Probe | Result and limit |
|---|---|
| Scoped Release server HTTP and custom WS startup | **PASS** |
| Scoped Release server HTTPS and WSS startup | **PASS**; missing TLS key rejected as expected |
| MCP-disabled real-process startup | **PASS** |
| Pinned SDK fixture interoperability over HTTP | **PASS** |
| Pinned SDK fixture interoperability over HTTPS | **PASS** |
| Entity PUT during the startup probes | **HTTP 503 and no persistence**, as expected from the configured Geo side-effect gate; not positive mutation evidence |

SHA-256: Release `themis_server.exe`
`046A0D86ABBE04F0CB2E4956C43ED78EDF6BBB0B0D6EE313DA4B0F5E5CEE7903`;
Release MCP network test
`1996DE89CC2C81D20A521C332DC8D2A9B925D61070EF06FC0115CD7B69A171AB`;
Release entity RAID test
`278FF9FC4E6C6E8CEB614D3D4DD046CB07BF8290823F2C4F1AF24D80C7E299FC`.
Hashes identify local artifacts only; they do not bind them to a commit.

### Profile boundary and remaining gates

The build cache records `THEMIS_ENABLE_GRPC=OFF`,
`THEMIS_ENABLE_LLM=OFF` (typed `UNINITIALIZED`), and
`THEMIS_PLUGIN_RPC_GRPC=ON`. The regenerated `compile_commands.json` includes
`THEMIS_LLM_ENABLED` and `THEMIS_PLUGIN_RPC_GRPC_ENABLED` for the server and
MCP test targets. This mismatch is unresolved; the scoped run must not be
described as proving that LLM and gRPC-plugin code are excluded. It is
incremental and does not substitute for the full `windows-release` profile.
No new full-profile configure was attempted because the earlier clean attempt
failed for insufficient disk space. Clean source/revision, production-profile,
provider, side-effect parity, and positive network-operation evidence remain
blocked. Network MCP mutation and REST approval execution remain fail-closed.

Post-update documentation validation:

- `python -m pytest -q -p no:cacheprovider tests\test_ai_dev_llm_wiki_sync.py tests\test_doc_metadata_gate.py` — **PASS**, 22/22.
- `python scripts\ai-dev-llm-wiki-sync.py --apply-updates --fail-on-findings` regenerated the wiki after the 2026-12-07 source-document updates at 06:27:31 UTC with **0 findings** and source delta 0/0/2. The final read-only `--fail-on-findings` validation passed at 06:27:39 UTC with 0 findings and delta 0/0/0; no further generated outputs were changed.
