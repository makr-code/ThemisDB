---
Author: "ThemisDB Contributors"
Created: "2026-12-05"
Last Updated: "2026-12-05"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# ThemisDB Production Hardening Review

## Scope

This review was source-only and did not claim a build, runtime, benchmark,
sanitizer, Kubernetes, or GitHub Actions pass. The scope included the server,
authentication, query, SAGA, storage/transaction, CDC, metadata, observability,
plugins/base, distributed knowledge, ethics, scraper, operator, Docker, and
release workflow surfaces.

## Security findings

| # | Severity | File | Lines | Vulnerability | Confidence |
|---|----------|------|-------|---------------|------------|
| 1 | 🟠 HIGH | `src/server/http_server.cpp`, `src/server/auth_middleware.cpp` | 12926, 603, 10134 | Protected operations can proceed when authentication is disabled or not configured | 9/10 |
| 2 | 🟠 HIGH | `src/server/query_api_handler.cpp`, `include/server/route_auth_policy.inc` | 286-300, 359-378, 446-464, 739-776, 4420-4456 | Query authorization is route-scope-only instead of tenant/collection-bound | 8/10 |
| 3 | 🟡 MEDIUM | `include/server/http_server.h`, `src/main_server.cpp`, `include/server/server_listen_settings.h` | 314-320, 1984-1989, 25-29 | Authenticated traffic can be exposed by a plaintext wildcard listener | 9/10 |

### Finding 1 — Auth-disabled fail-open behavior

`AuthMiddleware::isEnabled()` can be false and `requireScope()`/`requireAccess()`
can admit a request in that state. The HTTP listener can bind to `0.0.0.0`.
Non-loopback deployments without credentials must fail startup or require an
explicit development-only loopback mode.

Focused validation: start with no auth provider and wildcard bind; verify
admin, maintenance and protected read/mutation routes deny before side effects.

### Finding 2 — Missing resource/tenant context in query handlers

The `/query` route requires a route scope but does not carry a verified tenant
or enforce a collection grant before building and executing a caller-selected
query. The HTTP and MCP paths must authorize the resolved table/collection
before storage or index access.

Focused validation: two tenant identities and a protected table; mismatched or
missing tenant context must deny before storage/index access.

### Finding 3 — Plaintext listener

The listener defaults to TLS-disabled and wildcard-bind settings. A
non-loopback bearer-token deployment should require TLS or an explicitly
protected trusted-proxy topology.

Focused validation: reject auth-enabled/non-loopback plaintext startup unless
the deployment's trusted-proxy mode is explicit and verified.

## Provider / consumer review

The gap verification confirmed 16 WR items. The strongest production gaps were:

- **WR-02 / Critical:** gRPC AQL RPCs exist, but the default host does not
  inject `IQueryEngine`.
- **WR-04 / Critical:** SAGA HTTP and logger APIs exist, but no production
  `SAGALogger::logStep()` producer was found.
- **WR-16 / Critical:** Kubernetes operator environment/config and topology
  status are not proven against the real server image/runtime.
- **WR-05 / WR-06 / WR-08:** History/conflict binding, CDC lifecycle/cursors,
  and distributed metadata catalog ownership remain incomplete.
- **WR-12 / WR-13 / WR-14 / WR-15:** distributed knowledge, ethics, scraper,
  and plugin lifecycles need explicit host/provider/authorization/evidence
  contracts.

The verification corrected two overstatements: constraint consumers have partial
production wiring in `HttpServer`; plugin/hot-reload construction is partially
present in `main_server`, while policy and in-flight unload remain open.

## API compatibility review

The overall API compatibility posture is **conditionally compatible**.
Preserving existing signatures and disabled defaults can keep closures
additive. Public gateway removal, gRPC/SAGA status or format changes,
mandatory history binding, and operator port/data-path changes must be treated
as breaking migrations or provide compatibility/readback paths.

Required migration notes include:

1. Preserve public APIs unless a breaking-change issue is approved.
2. Version persistent SAGA, history/conflict, CDC, and operator data contracts.
3. Synchronize Doxygen, API docs, release notes and feature gates.
4. Roll out operator changes against the real image and PVC/data path.
5. Add real call-site, authorization, timeout, cancellation, failure and
   partial-outcome tests.

## Executed validation

- Wiki sync test module: 7/7 passed.
- Documentation metadata gate tests: 13/13 passed.
- Workflow boundary guard: passed.
- Local actionlint: blocked because Docker Desktop Engine was not running.
- Windows `windows-release` configure: not completed; vcpkg dependency
  provisioning was interrupted. It was not evidence of compile/link success.
- `themis_server` target build: not run because configure did not complete.
- Windows workflow unit suite: 126 tests had environment-dependent failures;
  it was not used as GitHub workflow evidence.

## Required follow-up

1. Fix and test auth startup/route fail-open behavior.
2. Add tenant/collection authorization to query/MCP/AQL/CDC consumers.
3. Close WR-02, WR-04 and WR-16 before production release sign-off.
4. Retain one real executed build, CTest, sanitizer, Kubernetes, chaos/recovery,
   and performance evidence set per release lane.
5. Require human review for publication and security findings.

## Remediation status (2026-12-05)

The first high-severity auth startup and query tenant/collection findings
have been patched and covered by focused Windows Debug tests:

- Wildcard bind without authentication fails construction unless
  `THEMIS_ALLOW_UNAUTHENTICATED=true` explicitly enables development mode.
- Authenticated non-loopback listeners require TLS or
  `THEMIS_TRUSTED_PROXY=true`.
- `/query` and `/query/aql` resolve collections before execution and require
  a verified tenant plus an exact `collection:<table>` policy for authenticated
  requests.
- Auth-disabled direct-query construction remains allowed only when the
  existing trusted-single-tenant mode is explicitly set.

Executed verification:

- `windows-debug` configured successfully.
- `module_server_test_route_authorization_ingress_focused` built.
- `module_api_test_api_query_deadline_focused` built.
- CTest selection `test_(route_authorization_ingress|api_query_deadline)` passed
  2/2 tests on Windows in the current Debug preset.

These tests do not replace a full production-preset build, Kubernetes cluster
test, chaos/sanitizer suite or live TLS/tenant deployment verification.

The gRPC `WR-02` host-wiring gap has also been closed at the source composition
level: `main_server` now constructs a host-owned `QueryEngine`, adapts it to
`IQueryEngine`, and passes it to `ThemisDBGrpcService`. VectorIndex remains
separate until its IVectorIndex adapter and real authorization contract are
completed.

Executed verification for this step:

- `themis_server` built successfully in the Windows Debug preset.
- `themis_server --version` returned `2.4.0 (a187bc52-82ca-5d1a-8b54-a61ff5390c06)`.
- The gRPC host-wiring source test and cancellation suite passed.
- Combined CTest selection for gRPC, route authorization and query/tenant
  returned 3/3 passed.
