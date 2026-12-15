---
Author: "ThemisDB Contributors"
Created: "2026-02-24"
Last Updated: "2026-12-13"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Auth Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The auth module offers several separately wired authentication and verification
planes. Their results are not one shared runtime principal contract; the host
and consumer determine which identity and policy checks actually apply.

## Provider / consumer boundary

**Current:** [`JWTValidator`](../../include/auth/jwt_validator.h) and
`MTLSAuthenticator` provide identity-validation operations to server
`AuthMiddleware`; the middleware constructs them and maps outcomes at the
HTTP edge. Providers consume configured keys, JWKS and other backends as
applicable; host configuration and lifetime control which checks run.
Session and blacklist interfaces are separate, not automatically joined into
one revocation contract. [`tests/auth`](../../tests/auth/) contains test
sources, not proof of current execution.

**Target:** Each enabled server authenticates via its selected provider and
passes trusted identity to operation authorization; artifact signing does not
authenticate an end user. See [ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Functional identity chains (source inspection 2026-11-30)

These are representative paths, not a claim that every provider is installed.
The [compiled auth API summary](../../ai_context/api_contracts/auth.md) describes
an `IAuthProvider`/`IPrincipal` contract, immediate role and session semantics,
and timing commitments that cannot be inferred from these concrete paths.
Current source and the actual host configuration take precedence; the
[developer wiki snapshot](../../ai_context/developer_llm_wiki/WIKI_STATUS.json)
is incremental, not proof of this worktree.

### JWT or static bearer to tenant-scoped artifact storage

* [`HttpServer`](../server/http_server.cpp) constructs a shared
  `AuthMiddleware`, adds named static tokens from environment variables, and
  enables JWT only if `THEMIS_JWT_JWKS_URL` is set; that host requires expected
  issuer and audience and accepts `THEMIS_JWT_TENANT_CLAIM`. Middleware owns
  its JWT validator. The constructor rejects missing required issuer/audience.
  The modular [build](../../cmake/ModularBuild.cmake) includes auth middleware
  and gates the artifact handler on `THEMIS_ENABLE_HTTP_SERVER`. The handler
  is instantiated only with open storage and a positive body limit.
* [`JWTClaims`](../../include/auth/jwt_validator.h) is an owned value: subject,
  issuer, audience, tenant, groups, roles, scopes, JTI and clock timestamps.
  [`parseAndValidate`](jwt_validator.cpp) requires `exp`, checks `nbf`/`iat`
  and expiry with configured skew, expected issuer/audience and signature,
  fetches/caches JWKS, and optionally consults an injected JTI blacklist.
  `sub` and tenant can be empty here; missing JTI is accepted unless required.
  `scope` string takes precedence over `scp` array/string; groups and roles
  are arrays. This host's `enableJWT` neither injects a blacklist nor sets
  `require_jti`. Static token configuration owns user, tenant and scopes but
  has no expiry field.
* [`authorize`](../server/auth_middleware.cpp) checks direct JWT scopes or a
  configured role/group-to-scope map; `scope_claim`'s later mapping code lies
  after an unconditional return. Its owned `AuthResult` retains only user,
  tenant and groups, not issuer, roles, scopes, JTI or expiration. API-key
  results place roles in that same `groups` field; static tokens return no
  groups. `validateToken` and `authorize` have different provider dispatch:
  with API-key auth enabled, a token containing a dot reaches API-key
  authorization before JWT, while validation can continue to JWT.
* [`ModelArtifactApiHandler`](../server/model_artifact_api_handler.cpp) calls
  `authorize` with `analytics:artifacts:read`, `analytics:artifacts:write`,
  or the separate `analytics:artifacts:purge` scope,
  requires its returned tenant, and assigns it to the artifact identity passed
  to [`ModelArtifactStore`](../analytics/model_artifact_store.cpp) backed by
  RocksDB. It does not derive tenant from a request header. Provider subject,
  tenant and issuer meanings are therefore material to stored-key selection,
  even though issuer and expiry do not cross this middleware boundary.
  `JWTValidator::deriveUserKey` independently uses `sub` as salt and field name
  as info, while `hasAccess` compares subject/groups to an encryption context;
  no production caller of either helper was established in the inspected
  `src` tree. See [AUTH-FUNC-01](ROADMAP.md#functional-identity-contract-follow-ups).

### Bearer to session-management records

The same HTTP host creates a shared in-memory
[`SessionManager`](session_manager.cpp) and passes it with `auth_` to
[`SessionApiHandler`](../server/session_api_handler.cpp). Its create/list/
terminate operations authorize the bearer for `auth:sessions`; termination
also checks `admin:all` or compares the session's `user_id` to the caller.
The host's named environment tokens shown in its initialization do not list
`auth:sessions`; a suitable separately configured credential is needed.
Creation passes only user ID and device/IP/user-agent metadata, not tenant,
issuer, groups, token expiry or revocation generation. The returned session ID
is a random value; the manager indexes by its SHA-256 hash but retains the
original ID in the owned session record. Validation returns a copied record,
updates last-access time, and uses `system_clock` for independent idle and
absolute deadlines (defaults eight hours and 30 days, max ten sessions/user).
The map and mutex are per manager; restart loses these sessions. Session
termination erases a record, not a JWT JTI; this host's middleware does not
authenticate requests using that session ID. Thus session expiry and token
expiry/revocation are separate, not evidence of automatic token invalidation.
See [AUTH-FUNC-02](ROADMAP.md#functional-identity-contract-follow-ups).

### MCP request and deferred approval identity

In the modular [build](../../cmake/ModularBuild.cmake), MCP is conditional on
`THEMIS_ENABLE_MCP`; [feature validation](../../cmake/validation/FeatureValidation.cmake)
requires HTTP and WebSocket. The HTTP host additionally requires runtime MCP
and WebSocket enablement, configured auth, and loopback or TLS, attaches
storage and starts the MCP server. Network authorization requires `admin`,
nonempty user, and currently rejects a nonempty tenant. HTTP dispatch passes
only `user_id` to [`McpServer::handleProtocolRequest`](../server/mcp_server.cpp);
WebSocket retains a request copy and reauthorizes each message before the same
handoff ([source](../server/websocket_session.cpp)).

The synchronous MCP principal is a borrowed pointer in a thread-local RAII
scope; tool dispatch copies the requester string. Pending approval stores that
string, arguments and a handler by value plus its own deadline; approval later
claims it and calls the saved handler under a separate approval scope. The
queued record does not carry the original tenant, issuer, token expiry,
capabilities or revocation generation. The independent approver is passed as
an authenticated user ID. This is requester attribution, not proof that the
original authority remains current when the delayed handler executes. Direct
MCP calls without the principal overload use an empty identity. See
[AUTH-FUNC-04](ROADMAP.md#functional-identity-contract-follow-ups).

### Separate federation cache, not established HTTP wiring

[`FederatedIdentityManager`](federated_identity_manager.cpp) normalizes issuer
URLs to select a realm, holds a `shared_ptr` to that realm's `OIDCProvider`
during validation, and rejects an empty subject. The provider discovers JWKS
and sets expected issuer from discovery; it disables audience validation when
its expected audience is empty ([source](oidc_provider.cpp)). This is distinct
from the HTTP host's explicitly required audience. The manager hashes the
token for a bounded process-local LRU cache; a hit returns the copied claims
until `exp`, before realm lookup or provider validation. `removeRealm` does
not clear that cache, and in-flight validation can publish after removal.
No production caller of the manager was found in the inspected `src` tree,
so this is a directly usable module path, not an asserted HTTP integration.
See [AUTH-FUNC-03](ROADMAP.md#functional-identity-contract-follow-ups).

### Ownership, failure and performance boundaries

`AuthResult`, `JWTClaims` and session validation results own their returned
strings/collections; the validator's optional blacklist pointer is borrowed
and must outlive its use. JWT parsing/validation throws; middleware catches
and returns a denial; artifact handler maps missing tenant to a denial and
storage results separately. Provider/cache failures and restart outcomes need
consumer-specific tests, not a universal result envelope.

Source-based, **unmeasured** risks: middleware holds one mutex during
authorization/validation including potential JWKS work; session creation
prunes/scans all records and sorts a user's sessions under one mutex; federation
LRU promotion uses `list::remove` under its cache mutex. Contention and
latency depend on configured workloads and provider behavior. Existing
[session test registration](../../tests/CMakeLists.txt) and
[federation test registration](../../tests/auth/CMakeLists.txt) are source
evidence only; no build, test, or benchmark was run for this review.

## Main Execution Planes

1. Token and identity plane
- JWT/OIDC validation and key/JWKS handling
- principal extraction and identity normalization

2. Interactive and federated auth plane
- Kerberos, LDAP, SAML, OAuth, WebAuthn, mTLS, and API-key flows
- federated identity and provider coordination

3. Session and revocation plane
- session lifecycle and revocation management
- blacklist and replay/resilience controls

4. Trust and policy plane
- rate-limiting, policy checks, and zero-trust verification paths
- audit and metrics emission for auth decisions

## Core Contracts

| Contract | Behavior |
|---|---|
| authentication interfaces | validate credentials/tokens and produce principal context |
| session/revocation interfaces | track and enforce active/revoked identity state |
| policy interfaces | evaluate access constraints and trust posture |
| audit/metrics interfaces | emit operational and security decision signals |

## Failure Semantics

- JWT validator exceptions are mapped to middleware denials on the inspected
  paths; provider-specific errors and host handling differ.
- Session, revocation and downstream policy are separate checks; their wiring
  and guarantees cannot be inferred from authentication success.

## Module Dependencies

### Implementation dependencies (examples verified in source)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| utils | `include/utils/audit_logger.h` | Optional audit integration used by auth components |
| external libraries | OpenSSL, RocksDB, and feature-conditional LDAP/Kerberos/Redis integrations | Concrete cryptographic, persistence, and provider operations; availability depends on build configuration |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| server | `src/server/auth_middleware.cpp`, `src/server/session_api_handler.cpp`, `src/server/oauth2_provider.cpp`, `src/server/saml_auth_provider.cpp` | These source files include and use the corresponding auth interfaces; this does not imply every request uses every provider. |

## Verified integration points

### JWT validation

`JWTValidator::parseAndValidate()` returns `JWTClaims` and reports validation
failures by throwing `std::runtime_error`. `src/server/auth_middleware.cpp`
constructs and uses `JWTValidator`; its HTTP response mapping is server behavior,
not a contract of this module architecture page.

### Sessions and revocation

`SessionManager` owns in-memory session lifecycle operations. `TokenBlacklist`
implements the in-memory JTI blacklist; RocksDB, Redis, and distributed
blacklists are separate types. The public `SessionManager` API does not expose a
`revoke()` operation or atomically update a token blacklist. Applications must
wire session and token-revocation checks explicitly.

### mTLS

`MTLSAuthenticator` is configured and used by server auth middleware. No
`KeyProvider::getCertChain()` integration is established by the auth headers or
the inspected server integration; certificate freshness and transport-layer
TLS policy remain deployment-specific.