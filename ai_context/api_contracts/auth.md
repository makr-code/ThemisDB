---
Author: "ThemisDB Team"
Created: "2026-10-29"
Last Updated: "2026-12-25"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Auth Module Contract

Datum: 2026-10-29
**Status:** Active  
**Module:** auth (Authentication, authorization, principal contracts)  
**Primary:** include/auth/auth_principal_contract.h, src/auth/ROADMAP.md

## Public API Surface

| API | Namespace | Input Contract | Output Contract | Errors | Thread-Safety | Ownership/Lifetime | Notes |
|---|---|---|---|---|---|---|---|
| `authenticate()` | `themis::auth::IAuthProvider` | Credentials (JWT/OAuth2/SAML, max 8KB), context (IP, UA) | AuthResult (principal, permissions, expiry_timestamp) | InvalidCredentialError, ExpiredTokenError, RateLimitError | ✅ Thread-safe (stateless validator) | Principal owned by return; valid until expiry | P0; GATE-AUTH-01 ≤5µs (JWT) |
| `authorize()` | `themis::auth::IAuthProvider` | Principal (from authenticate), resource, action (READ/WRITE/DELETE/ADMIN) | AuthorizationDecision (allowed=true/false, reason) | None (always returns decision; log denials) | ✅ Thread-safe (RBAC matrix lookup) | Decision owned by return | P0; GATE-AUTH-02 ≤1µs |
| `validatePrincipal()` | `themis::auth::IPrincipal` | N/A (called on principal itself) | bool (true if principal still valid, not revoked/expired) | None | ✅ Lock-free snapshot | N/A (validation only) | P0; GATE-AUTH-03 ≤1µs |
| `getPrincipal()` | `themis::auth::IAuthProvider` | Principal ID or name (string) | IPrincipal* (borrowed) or null if not found | None (returns null if not found) | ✅ Thread-safe (registry lookup) | Borrowed reference; valid for session lifetime | P1 (lookup) |
| `createPrincipal()` | `themis::auth::IAuthProvider` | PrincipalSpec (name, type, initial_roles), admin_context | std::unique_ptr<IPrincipal> | InvalidSpecError (bad name/type), PermissionError (not admin) | 🔒 Single-threaded (must serialize principal creation) | Caller owns returned principal; typically stored in registry | P1 (admin op); rare |
| `revokePrincipal()` | `themis::auth::IAuthProvider` | Principal ID (string) | void (principal immediately invalid; active sessions notified) | PrincipalNotFoundError, PermissionError | ✅ Thread-safe (atomic revocation) | N/A (mutation only) | P1 (admin); async notification |
| `grantRole()` | `themis::auth::IAuthProvider` | Principal, Role name (e.g., "data_analyst", "admin"), expires_at (optional) | void (role added to principal; takes effect immediately) | RoleNotFoundError, PermissionError | ✅ Thread-safe (atomic) | N/A (mutation only) | P1; role is string token |
| `revokeRole()` | `themis::auth::IAuthProvider` | Principal, Role name | void (role removed; existing tokens still valid until expiry) | RoleNotFoundError, PermissionError | ✅ Thread-safe (atomic) | N/A (mutation only) | P1; revocation doesn't recall tokens |
| `checkPermission()` | `themis::auth::IPrincipal` | Resource (string), action (READ/WRITE/DELETE/ADMIN) | bool (true if principal has permission) | None | ✅ Lock-free (role set immutable per session) | N/A (query only) | P0; called per-query |

## Principal Contract (v1.x Frozen)

| Property | Type | Immutable? | Details |
|---|---|---|---|
| principal_id | UUID | Yes | Unique identifier; set at creation |
| name | String | Yes (in v1.x) | Human-readable name; unique per type |
| principal_type | Enum (USER/SERVICE/ROLE) | Yes | Determines auth flow (JWT vs service key) |
| roles | Set<String> | No (may change) | Role membership; changes take effect in new sessions |
| expires_at | Timestamp | No (may extend) | Account expiration; null = no expiration |
| attributes | Map<String, String> | No | Custom metadata (team, department, etc.) |
| created_at | Timestamp | Yes | Audit trail |
| last_auth_at | Timestamp | No (updated) | Last successful authentication |

## Authentication Flows

| Flow | Input | Output | Timeout | Test |
|---|---|---|---|---|
| **JWT** | ****** (3 parts: header.payload.sig) | Principal + expiry | 5ms (sig verify) | test_auth_jwt_validation.cpp |
| **OAuth2** | Code + state (authorization code flow) | Access token + principal | 500ms (provider call) | test_auth_oauth2_flow.cpp |
| **SAML** | Assertion XML (signed) | Principal + session | 100ms (sig verify) | test_auth_saml_assertion.cpp |
| **Service Key** | API key (base64, 32B random) | Principal (service account) | 1ms (cache lookup) | test_auth_service_key.cpp |

## Authorization (RBAC)

| Pattern | Rules | Enforcement |
|---|---|---|
| **Role-Based Access Control (RBAC)** | Principal has set of roles; each role grants actions on resources | Checked per request via role membership |
| **Resource-Level** | `data_analyst` role grants READ on schema.tables, no WRITE | Fine-grained role definition |
| **Action-Level** | READ (query), WRITE (insert/update), DELETE, ADMIN (schema changes) | Mapped to HTTP methods (GET, POST/PUT, DELETE, special) |

**Example:**
```
Principal: alice (roles: [data_analyst, project_lead])
Resource: project_123.dataset_1
Action: WRITE
Authorization: DENY (data_analyst role grants READ only on datasets)
```

## Concurrency & Session Management

| Scenario | Behavior | Test |
|---|---|---|
| Concurrent logins (same principal) | Multiple sessions allowed; each gets unique session_id | test_auth_concurrent_sessions.cpp |
| Revoke principal + active sessions | Sessions remain valid until natural expiry or token refresh | test_auth_principal_revocation.cpp |
| Role change during session | New role assignments take effect on next request (not retroactive) | test_auth_role_update_during_session.cpp |

## Error Categories & Codes

| Error | Code | When | Recovery |
|---|---|---|---|
| InvalidCredentialError | 401 Unauthorized | Bad signature, expired, tampered token | Retry with fresh credential |
| ExpiredTokenError | 401 Unauthorized | Token past expiry_at | Refresh token or re-authenticate |
| RateLimitError | 429 Too Many Requests | >100 failed auth attempts in 60s | Backoff + retry; account may be locked |
| PermissionError | 403 Forbidden | Principal lacks required role/permission | Escalate to admin or use different principal |
| PrincipalNotFoundError | 404 Not Found | Principal ID doesn't exist (never created or revoked) | Check principal ID; create if needed |
| InvalidSpecError | 400 Bad Request | PrincipalSpec has invalid field | Validate spec fields; retry |

## Cryptographic & Security Commitments

| Aspect | Requirement | Notes |
|---|---|---|
| **JWT Signature** | RS256 (RSA) or ES256 (ECDSA); min 2048-bit RSA | Verified in P0 gate ≤5µs |
| **SAML Signature** | RSA-SHA256 or ECDSA-SHA256 | Verified; assertion must have NotOnOrAfter attribute |
| **Service Keys** | 256-bit random (base64 encoded); rotated yearly | Stored hashed (Argon2id); never logged plain |
| **Password Hashing** | Argon2id (t=2, m=19, p=1) if password-based | Min 8 char; enforced by policy |
| **Rate Limiting** | Max 10 failed attempts / 60s per IP → 5min lockout | Configurable; defaults in code |

## Performance Commitments (Release Gates)

| Gate | Latency | Concurrency | Credential Type | Test |
|---|---|---|---|---|
| GATE-AUTH-01 | authenticate() ≤5 µs | 64 concurrent | JWT (cached key) | bench_auth_release_gates.cpp |
| GATE-AUTH-02 | authorize() ≤1 µs | 1K concurrent | RBAC matrix lookup | bench_auth_rbac_gates.cpp |
| GATE-AUTH-03 | validatePrincipal() ≤1 µs | 64 concurrent | Cache hit | bench_auth_validation_gates.cpp |
| GATE-AUTH-04 | grantRole() ≤10 µs | 1 admin | Atomic update | bench_auth_admin_gates.cpp |

## API Stability & Versioning

| Item | Status | Notes |
|---|---|---|
| IPrincipal interface | Public v1.x | Frozen; stored in persisted sessions |
| Principal contract (properties) | Frozen | Breaking changes = major version |
| Authentication flows (JWT/OAuth2/SAML) | Public v1.x | Stable; new flows in v2.0 |
| Authorization (RBAC) | Public v1.x | Stable; new models (ABAC, PBAC) in v2.0 |
| Error codes (12 auth codes) | Public v1.x | Frozen; new codes = new enum value |
| PrincipalSpec proto | Internal | May change; not exposed directly |

## Multi-Tenancy & Isolation

| Feature | Contract | Notes |
|---|---|---|
| Tenant ID | Copied from the successful provider result | The server must not accept client-supplied tenant overrides |
| Tenant collection access | Exact tenant/collection/action grant interface exists | Shared fenced entity service integration is incomplete; HTTP enforcement is not established by this interface |
| Cross-tenant access | Denied unless the exact other-tenant grant is present | The new server grant interface has no administrator bypass |
| Credential revision | Revalidates supported static bearer/API-key revisions | Commit fences support static bearer and non-expiring API keys in one middleware instance; expiring API keys and other providers fail closed |

---

**Zuletzt geprueft (Auth contracts):** 2026-08-03

## JWT scope claim configuration (2026-12-07)

`AuthMiddleware::JWTConfig::scope_claim` is propagated to `JWTValidatorConfig`
and normalized into the verified `JWTClaims::scopes` result. A configured
string claim is split on whitespace; an array claim must contain only strings.
The additional claim defaults to empty and must be explicitly configured.
The standard JWT `scope` and `scp` claims are supported; `scope` takes
precedence when both are present.
Required scopes are matched exactly, and malformed configured claim types
reject authentication. This maps claims to request scopes only; it does not
grant tenant/collection access or provide a credential revision/commit fence.
The auth contract remains in review, and this note does not approve any MCP
network or REST approval activation.

## Server tenant/collection grant boundary (2026-12-05)

`PolicyEngine::authorizeTenantCollection()` accepts only a trusted non-empty
principal and tenant, a validated logical collection, and the server-selected
`read`, `write`, `delete`, or `approve` action. `approve` is a distinct exact
tenant/collection grant; it is not implied by the HTTP `admin` scope. Its exact resource representation is
`tenant-collection:v1:<tenant-bytes-hex>:<collection-bytes-hex>`. Local policy
subject and resource matches are exact; wildcard subjects/resources, empty
policy state, and external evaluators without a participating generation deny.
Policy replacement, add/remove, and evaluator replacement advance the live
policy generation.

The resulting `TenantCollectionGrant` is only a local policy snapshot.
`acquireTenantCollectionCommitFence()` revalidates it while holding a shared
policy lease, so policy revocation waits for a mutation that already acquired
the lease. This lease does not independently cover `AuthMiddleware` credential
revocation, tenant-directory state, or an external OPA provider. It does not
authorize an administrator shortcut. [`TenantEntityOperationService`](../../src/server/tenant_entity_operation_service.cpp)
now uses
[`TransactionManager::commitTransactionWithFence()`](../../include/transaction/transaction_manager.h)
and composes policy,
credential-revision and tenant-directory leases through synchronous commit or
abort. This is an implemented transaction seam, not a missing API. The service
is not wired into the HTTP entity handler. The process host composes one
service and injects the same shared identity into `HttpServer` and MCP.
`McpServer` retains tenant-service-backed mutation handlers for suppressed
local registrations. The explicit Batch B2 `get_entity` endpoint and Batch B3
graph-owned `kg_node_properties` endpoint use the same service with trusted MCP
principal, tenant and credential revision only.
Absent service or trusted identity fails closed; the production network
registry still does not publish raw entity mutations.

`AuthMiddleware::acquireCredentialCommitFence()` separately revalidates one or
more trusted requester/approver revisions, exact principal and tenant bindings,
and nonempty required scopes while holding the middleware mutex. Static-token
removal, replacement and clearing cannot finish until that lease is released.
API-key fences additionally verify the exact active key revision and reject
every credential with an expiry, because a wall-clock expiration cannot be
serialized by a mutex. API-key changes through this middleware cannot finish
until the lease is released. Relevant source regressions require execution in
the target worktree; earlier snapshot results do not validate this integration.
Acquire the policy lease first, then the
credential lease, and keep both on the same thread through synchronous commit
or abort; do not reenter the middleware while holding the lease. The middleware
must outlive the lease. Lock waits are unbounded and block other middleware
authentication. The ordering is local to this middleware instance; other
instances, processes and external revocation systems do not participate.
The current limited service binds grants to the trusted principal and tenant
and acquires leases in policy/credential/directory order. Its integration into
the production host, HTTP handlers, entity-specific policy and wider
storage-side-effect contracts are not established. The standalone
`JWTValidator` can check a JTI
blacklist and revoked-KID state during validation when directly configured, but
`AuthMiddleware` exposes no blacklist wiring, issues no JWT revision handle,
and does not fence these changes through commit. Kerberos evaluates direct
role-name matches and the server role-to-scope mapping per request, but
ticket/role state has no supported stable revision or commit fence. mTLS checks certificate expiry
during authentication; the standalone `MTLSAuthenticator` supports runtime
revocation, but `AuthMiddleware` exposes no revocation mutation or trusted role
grants, and has no commit fence. These providers, expiring API keys,
USB-protected scopes, and external providers fail closed for the commit lease.
It does not fence external policy, token-independent identity changes, or side
effects outside the transaction. REST approval remains HTTP 503. In the current
checkout, `get_entity` is explicitly published over the production host-owned
service, while entity writes and deletes remain suppressed on network MCP.
Focused endpoint and real HTTP/WebSocket evidence exists for the read path;
sustained-load and production-profile validation remain open.
