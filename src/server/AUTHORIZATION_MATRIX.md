---
Author: "ThemisDB Contributors"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "OpenAI"
Human_Review: false
Human_Author: "unknown"
---

# Server authorization matrix — #7543

Exact model backend not verifiable from final document text alone.

Primary: [`route_auth_policy.inc`](../../include/server/route_auth_policy.inc),
[`http_server.cpp`](http_server.cpp), [`auth_middleware.cpp`](auth_middleware.cpp),
[`jwt_validator.cpp`](../auth/jwt_validator.cpp),
[`server_authorization_evidence.py`](../../tools/ci/server_authorization_evidence.py).

## Runtime boundary

Every HTTP dispatcher enum entry has an explicit ingress scope. Compilation
fails if the enum and policy inventory diverge. HTTP/1.1, HTTP/2, HTTP/3 and
HTTP SSE use `routeRequest`; both plain and TLS WebSocket sessions enforce the
exact upgrade-path inventory before accepting. Module-owned early routers have
explicit, slash-terminated prefix registrations. Unknown policies return 403,
including for admin and in unauthenticated development mode.

The registry is an **additional ingress gate**, not a replacement for handler
tenant/resource checks, maintenance force-run elevation, MCP Origin/peer checks,
or per-message authorization. Scope grants are exact; the `admin` identity does
not imply every scope. Deployments must provision the scopes listed in the
registry. Registered routes retain the existing explicitly unauthenticated
development mode; this is not authenticated production isolation.

Public exceptions are explicit registry entries: health/liveness/readiness,
version, capabilities, OpenAPI, gRPC-Web preflight and the SAML protocol
bootstrap/callback endpoints. CORS OPTIONS remains a protocol preflight, not
permission to dispatch a handler. No other absent/empty policy defaults public.

Maintenance resources are exactly `/api/v1/maintenance` and descendants, not
similarly named prefixes. When authentication is enabled they require an
explicit matching resource/action policy, even for admin. Missing/empty/denying
policies fail closed. Existing `maintenance:write` plus conditional
`maintenance:admin` checks for forced execution remain additive.

Invalid JWTs remain 401; missing scope is 403. A failed JWKS refresh or bounded
single-flight wait is a typed validator outage: deny with 503, emit the sanitized
`auth_validator_unavailable` security event, and increment the separately
published `themis_auth_validator_unavailable_total` counter. It does not increment
the invalid-token counter or return a stale key cache after a refresh timeout.
No token or provider exception text is included in the outage decision/event.
`AuthResult` now carries a typed failure classification and `httpStatus()`;
C++ consumers must rebuild against the changed result layout.

## Static transport inventory and mandatory tests

Generate a source inventory with:

```sh
python3 tools/ci/server_authorization_evidence.py inventory --output /tmp/server-transport-inventory.json
```

It includes every dispatcher entry/selection expression, GraphQL paths,
WebSocket/TLS paths, early-router prefixes and **every RPC declaration in every
tracked `.proto` file**, including streaming direction and source ownership.
Native service declarations are explicitly marked **not runtime verified**;
they do not inherit HTTP authorization or establish a listening service.
HTTP/2/3 are build-gated; the inventory does not imply enabled-transport tests.

The PR build-components gate explicitly builds/runs both
`test_route_authorization_{matrix,ingress}_server_FocusedTests` with
`--no-tests=error`, independently of the broad focused-label exclusion. Its
separate static-inventory job also runs for Minimal. The Minimal edition has no
HTTP ingress target and is excluded from that existing Community runtime-build
job, not from static inventory validation. PR source filters include server,
auth, API, network, proto and evidence-tool/test paths; documentation-only
changes retain the surrounding workflow's existing path-filter behavior.

## Nightly coverage: required 70/60

Nightly coverage enables the HTTP server and publishes `server-coverage.lcov`,
`server-coverage-evidence.json`, the static transport inventory and focused
JUnit results, including when the coverage threshold check fails.

Each of these release-critical files independently requires **at least 70%
line and 60% branch coverage**:

- `src/server/http_server.cpp`
- `src/server/auth_middleware.cpp`
- `src/server/policy_engine.cpp`
- `src/auth/jwt_validator.cpp`

Missing files, no executable lines, missing branch instrumentation, and unknown
branch counts fail the gate; they are not zero-denominator passes. Duplicate
LCOV records are merged by line/branch identity.

Path exceptions: system/vcpkg/third-party sources retain the existing capture
exclusions. Other server files are published but are not individually threshold
gated by this authorization change. Headers, the `.inc` inventory and generated
protobuf code are not substitutes for the four implementation files. Optional
native RPC/HTTP2/HTTP3 runtime qualification remains separate; there is **no
coverage waiver for a missing release-critical file**.

Local test results and measured coverage must be reported separately from this
CI wiring. This document does not assert a measured 70/60 pass or release sign-off.
