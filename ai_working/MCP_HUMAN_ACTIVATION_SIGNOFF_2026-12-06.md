---
Author: "ThemisDB Team"
Created: "2026-12-06"
Last Updated: "2026-12-07"
Status: "human approval recorded — activation evidence incomplete"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "makr-code"
---

> Exact model backend not verifiable from final document text alone.

# MCP Network Mutation and REST Approval — Human Sign-off Record

The human decision below was recorded previously; the later evidence update
has not itself received human review.

## Decision

**Human decision: APPROVE.** The Project Lead explicitly confirmed this
sign-off record on 2026-12-06 at 13:40:36Z.

**Activation: BLOCKED.** Human confirmation does not replace missing technical
evidence or authorize network MCP mutations, REST approval execution, or
removal of any fail-closed gate. No mutation or REST approval was activated or
run while preparing this evidence. Keep network tool/resource/prompt discovery
empty, dispatch denied, tenant admission rejected, and authenticated REST
approval at HTTP 503 without inspecting or claiming a pending operation.

Scope, if later approved, must be limited to individually named tenant-bound
entity operations and transports. Index DDL/listing, reads, query, graph,
search, RAG, LLM, prompts, resources, and operational tools are not included.

## Gate matrix

`PASS` means only the narrowly stated evidence has passed. It does not imply
overall activation readiness. `BLOCKED` means the acceptance gate has not been
met; denial/containment tests do not substitute for positive authorization
evidence.

| Gate | Status | Evidence and command / evidence limit |
|---|---|---|
| Current provider / approval / tenant-directory recheck | **PASS — internal evidence only** | Current Windows Debug CTests passed 3/3 sequentially (62.29 s): `test_auth_middleware_auth_FocusedTests`, `tenant_manager_focused`, and `test_mcp_http_approval_server_FocusedTests`. Exact selection and scope limits: `ai_working/MCP_BUILD_TEST_EVIDENCE_2026-12-06.md`. This does not resolve missing JWT/Kerberos/mTLS/external-provider commit fences, positive network mutation, or any activation blocker. |
| Fail-closed network and REST containment | **PASS** | `ai_working/MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`; `tests/server/test_mcp_network.cpp` (`NetworkMcpDoesNotExposeUnscopedEntityOrIndexTools`, `NetworkGateStillDeniesReplacedHandlerBindings`, `RestApprovalDoesNotClaimOrExecuteLocalPendingOperation`); `src/server/API.md`. Current-source Debug network and approval targets built; focused CTests passed 2/2 sequentially. SDK HTTP/TLS interop passed 2/2; real-process HTTP/WS, HTTPS/WSS, and MCP-disabled containment probes passed after fixing stale harness assertions. Entity PUT was blocked at HTTP 503 and remained absent. These are containment/protocol results only, not activation evidence. Rerun: `ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^test_mcp_(http_approval|network)_server_FocusedTests$"`; pinned SDK: `ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^mcp_sdk_(tls_)?interop$"`; process tests: `ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure --no-tests=error -j1 -R "^mcp_sdk_server_startup(_tls)?$|^mcp_sdk_server_startup_feature_disabled$"`. |
| Canonical API contract approval (resource encoding, escaping, grants, MCP `admin` semantics) | **BLOCKED** | `ai_context/api_contracts/auth.md` and `ai_context/api_contracts/transaction.md` have metadata `Status: review` and `Human_Review: false`; `src/server/API.md` and the issue packet explicitly say no owner approval is recorded. Runtime candidate resource: `tenant-collection:v1:<tenant-bytes-hex>:<collection-bytes-hex>`. Review command: `rg -n "tenant-collection:v1|Human_Review|admin semantics|not canonical contract approval" ai_context\api_contracts\auth.md ai_context\api_contracts\transaction.md src\server\API.md ai_working\MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`. No command can substitute for the authorized human decision. |
| Provider / credential and policy-generation coverage | **BLOCKED** | `ai_context/api_contracts/auth.md`; `src/server/API.md`; `tests/auth/test_auth_middleware.cpp`; `tests/server/test_mcp_http_approval.cpp`; issue packet. Source and incremental focused test evidence cover generation-aware commit fences for static bearer and non-expiring API keys in the same `AuthMiddleware` instance, including replacement/revocation ordering, expiry/outage rejection, rollback, and replay. The standalone `JWTValidator` validates configured JTI blacklist/revoked-KID state, but `AuthMiddleware` exposes no blacklist wiring, revision handle, or commit fence. Kerberos role-to-scope grants apply per request but have no stable ticket/role fence. mTLS checks certificate expiry in `AuthMiddleware`; runtime revocation is exposed only by the standalone `MTLSAuthenticator`, while trusted role grants and commit fencing remain unsupported. These cases stay fail-closed for commit. Focused Windows Debug CTests passed via mapped short path: `test_auth_middleware_auth_FocusedTests` and `test_mcp_http_approval_server_FocusedTests`, 1/1 each; `ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md` records commands/limits. These are incremental tests, not clean-build, production-profile, or network mutation evidence. The human-approved provider scope remains unchanged and activation remains BLOCKED. Review command: `rg -n "static bearer|API keys|JWT|mTLS|Kerberos|USB|external evaluator|fail closed" ai_context\api_contracts\auth.md src\server\API.md ai_working\MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`. |
| Tenant-directory lease, internal path only | **PASS** | `src/server/tenant_entity_operation_service.cpp` acquires policy, credential, then tenant-directory leases and returns the RAII fences to `commitTransactionWithFence`; `tests/test_tenant_manager.cpp` covers generation revalidation and mutation waiting; `tests/server/test_mcp_http_approval.cpp` runs the tenant-bound internal approval path. The focused approval CTest was reported 1/1 on 2026-12-06 in incremental Windows Debug. Reported command: `cmake --build .\build-msvc-windows-debug --target module_server_test_mcp_http_approval_focused --config Debug --parallel 6`; `ctest --test-dir .\build-msvc-windows-debug -C Debug --output-on-failure -R "^test_mcp_http_approval_server_FocusedTests$"`. This does not establish network/REST integration or all-provider coverage. |
| Entity side-effect parity and rollback/no-partial-effects | **BLOCKED** | `ai_working/MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`; `ai_working/MCP_TENANT_COLLECTION_AUTH_IMPLEMENTATION_PLAN.md`; `src/server/API.md`; `ai_working/MCP_BUILD_TEST_EVIDENCE_2026-12-06.md`. Current incremental Windows Debug entity RAID/integration, batch-commit, and transaction-manager CTests passed 3/3 sequentially, including configured-effect preflight denial/no-side-effects and failed erase savepoint rollback. The process probe's configured Geo side-effect gate returned HTTP 503 and confirmed no entity was persisted. These results establish selected denial/containment and local rollback, not parity with HTTP encryption, indexes, CDC, Geo, RAID, replication, or write-concern success/failure semantics. Successful external effects, delayed acknowledgements, durable outcomes, and remaining injected failure/race cases are still required. |
| HTTP / HTTPS / WS / WSS replay and positive tenant-operation evidence | **BLOCKED** | Current-source real-process probes and SDK interop now pass HTTP/HTTPS and custom WS/WSS protocol/containment checks. Entity PUT is deliberately rejected with HTTP 503 and leaves no row (subsequent GET 404); no positive tenant-bound network mutation or REST approval was attempted. Direct/internal tenant mutation tests do not satisfy network activation. See `ai_working/MCP_BUILD_TEST_EVIDENCE_2026-12-06.md`. |
| Current-source clean production-relevant Release evidence | **BLOCKED** | `ai_working/MCP_CLEAN_RELEASE_EVIDENCE.md` records the 2026-12-06 `windows-release` configure attempt failing during gRPC build with `C1085: No space left on device` at `[853/1918]`; the full configure did not complete. A later existing scoped Release build passed the selected 23/23 CTests and the pinned SDK process probes; it is not a clean full-production preset or an identified source revision. Its cache says `THEMIS_ENABLE_GRPC=OFF` and `THEMIS_ENABLE_LLM=OFF`, but generated compiler metadata also contains `THEMIS_LLM_ENABLED` and `THEMIS_PLUGIN_RPC_GRPC_ENABLED`; feature exclusion remains unverified. The earlier configure command was: `cmake --preset windows-release -S M:\ -B M:\build-msvc-mcp-pathfix-release -DTHEMIS_BUILD_TESTS=ON -DTHEMIS_BUILD_BENCHMARKS=OFF -DTHEMIS_ENABLE_MCP=ON -DTHEMIS_ENABLE_HTTP_SERVER=ON -DTHEMIS_ENABLE_WEBSOCKET=ON -DTHEMIS_ENABLE_LLM=ON`. Re-run only after restoring disk capacity and valid repository metadata, from a clean identified source revision; then build the focused targets and capture one uninterrupted Release CTest matrix. `git status --short` currently fails because this checkout's `.git` pointer is invalid, so branch, commit, and clean-tree state cannot be attested. |
| Authorized approver identity and recorded decision | **PASS — scope limited to human sign-off** | `MAINTAINERS.md` identifies `@makr-code` as Project Lead, final authority for architecture/API and release decisions; `.github/ga-signoff-authorized-maintainers.json` authorizes `makr-code` for GA sign-off. The human approver explicitly confirmed this sign-off record on 2026-12-06 at 13:40:36Z in the active Chat session. This PASS records authority and consent to the sign-off process only; it does not override any remaining technical or evidence gate below. |

## Required human approval fields

The authorized human approver must complete every field; do not infer consent
from the issue packet, a passed test, the role mapping, or this prepared record.

```text
Decision: APPROVE — human sign-off record; activation remains HOLD
Approval date/time (UTC): 2026-12-06T13:40:36Z
Approver full name: Not separately provided
Approver GitHub account: makr-code
Approver role and authority source: Project Lead; MAINTAINERS.md / .github/CODEOWNERS
Approval record URL: Active GitHub Copilot Chat confirmation, 2026-12-06

Approved operation(s): None until technical activation evidence passes
Approved transport(s): None until technical activation evidence passes
REST approval execution: HOLD
Canonical tenant/collection resource version and exact encoding: Candidate tenant-collection:v1 only; no final contract approval
Escaping, validation, and grant-administration contract reference: ai_context/api_contracts/auth.md and ai_context/api_contracts/transaction.md
MCP route-admin semantics: HOLD — no implicit admin grant
Approved credential providers and revisions: Static bearer only in internal committed tests; activation excluded
Explicitly excluded providers and operations: API key, JWT, mTLS, Kerberos, USB-protected scopes, external evaluators, network MCP mutations, REST approval
Requester/approver authorization and revocation ordering: Implemented internally for static bearer only; activation pending provider coverage
Tenant-directory lease and lock-order acceptance: Accepted as internal evidence; activation gate still blocked
Side-effect parity / rollback evidence references: tests/server/test_entity_api_raid_integration.cpp (UnscopedMutationsRejectSideEffectsBeforeAnyWrite; GeoEntityMutationsRejectBeforePrimaryOrSpatialWrites); tests/server/test_entity_batch_commit.cpp (GeoEnabledEntityRoutesRejectBeforeMutation); tests/transaction/test_transaction_manager.cpp (FailedEraseRollsBackItsStagingAndPreservesEarlierWrites). The selected incremental Release CTest run passed; broad external side-effect parity remains blocked.
HTTP/HTTPS/WS/WSS test-run references and commit/build identifiers: Latest scoped Release startup probes passed HTTP/WS and HTTPS/WSS; SDK fixture HTTP/HTTPS passed; entity PUTs were denied with 503 and not persisted; see MCP_BUILD_TEST_EVIDENCE_2026-12-06.md; source revision unavailable
Clean Release build, CTest, and source revision references: Full clean production profile not complete; scoped Release selection passed 23/23, with LLM/gRPC feature exclusions unresolved; MCP_CLEAN_RELEASE_EVIDENCE.md and MCP_BUILD_TEST_EVIDENCE_2026-12-06.md
Residual risks, exclusions, expiry/review date: Re-review before activation; no activation expiry is inferred
Rollback/disable owner and procedure: @makr-code; retain deny-all network dispatch and REST 503 until every activation gate passes
```

Activation remains blocked if any field is absent, any provider lacks a
commit-participating revocation contract, or the evidence does not match the
exact source revision and operation/transport scope approved.

## Evidence sources reviewed

- `AI_WIKI_INTEGRATION_PLAYBOOK.md`
- `ai_context/developer_llm_wiki/INDEX.md`
- `ai_context/developer_llm_wiki/WIKI_STATUS.json`
- `ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md`
- `ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md`
- `ai_context/developer_llm_wiki/MODULES_AND_APIS.md`
- `ai_working/MCP_AUTHORIZATION_APPROVAL_COMMIT_FENCING_ISSUE_PACKET.md`
- `ai_working/MCP_TENANT_COLLECTION_AUTH_IMPLEMENTATION_PLAN.md`
- `ai_working/MCP_CLEAN_RELEASE_EVIDENCE.md`
- `ai_working/MCP_BUILD_TEST_EVIDENCE_2026-12-06.md` — supplemental current
  Windows Debug direct/stdio/storage verification: graph/stdio 11/11, MCP KG
  1/1, RocksDB exact-key 1/1 on 2026-12-06; AuthMiddleware, tenant-directory,
  and MCP approval 3/3 on 2026-12-07. These incremental tests do not provide
  positive network mutation, full provider parity, side-effect parity, or
  clean production-profile evidence and do not change any activation gate.
- `ai_context/api_contracts/auth.md`
- `ai_context/api_contracts/transaction.md`
- `src/server/API.md`, `src/server/ROADMAP.md`, and
  `src/server/FUTURE_ENHANCEMENTS.md`
- `tests/server/test_mcp_http_approval.cpp` and
  `tests/server/test_mcp_network.cpp`
- `tests/test_tenant_manager.cpp` and
  `tests/server/test_entity_api_raid_integration.cpp`

Wiki health snapshot reviewed: generated `2026-12-06T13:21:16+00:00`,
8,120 sources, incremental mode, two changed sources
(`src/server/FUTURE_ENHANCEMENTS.md`, `src/server/ROADMAP.md`). This is a
freshness signal, not release or approval evidence.

## Documentation checks performed

- `python scripts\ai-dev-llm-wiki-sync.py --fail-on-findings` — PASS, zero
  findings, outputs not updated (2026-12-06 13:33:47 UTC).
- `python -m unittest tests.test_ai_dev_llm_wiki_sync -v` — PASS, 9 tests.
- All cited evidence paths exist in this checkout.
- No C++ test, network mutation, or REST approval was run as part of this
  documentation/sign-off preparation.
