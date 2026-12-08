---
Author: ThemisDB Contributors
Created: 2026-10-21
Last Updated: 2026-12-07
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: unknown
---

# Auth Module API Reference

Exact model backend not verifiable from final document text alone.

This page is a compact guide to the public auth surface and the contract semantics visible from `include/auth` and the module implementation under `src/auth`.

## 1. Core identity and session APIs

### JWT validation

Source: `include/auth/jwt_validator.h`, `include/auth/jwks_validator.h`

Purpose:

- validate JWT and OIDC tokens before they are accepted as user identity
- enforce issuer, audience, and key trust rules when configured
- refresh and cache JWKS material with bounded behavior

Key behavior and constraints:

- invalid or unsigned tokens are rejected
- with the `JWTValidatorConfig` constructor, required issuer/audience values are checked during construction; the URL-only constructor disables those two requirements unless configured through another path
- `JWTValidatorConfig::tenant_claim` selects the verified JWT payload key copied into `JWTClaims::tenant_id`; the default is `tenant_id`. A missing claim produces an empty tenant, and a claim whose value is not a string fails validation.
- `AuthMiddleware::JWTConfig::tenant_claim` is propagated into `JWTValidatorConfig`. This maps identity only; it does not grant collection access or require a tenant claim.
- `AuthMiddleware::JWTConfig::scope_claim` is propagated into `JWTValidatorConfig`; it defaults to empty, so direct scopes from another claim require explicit configuration. A configured string claim is split on whitespace and an array claim must contain only strings. Its values are exact scopes; `scope` is preferred over `scp` when both standard claims are present. A malformed configured claim rejects the token.
- `JWTValidatorConfig` layout changes require binary consumers to rebuild.
- JWKS refresh is single-flight and cache-aware to avoid concurrent fetch races

### Session lifecycle

Source: `include/auth/session_manager.h`

Purpose:

- create, validate, and terminate user sessions
- apply expiry and per-user session limits
- preserve fail-closed semantics under unknown or expired state

Core invariants:

- empty session IDs fail immediately
- expired sessions are pruned before new creation under the configured limits
- session validation returns explicit status rather than silently treating unknown state as success

## 2. Revocation and replay APIs

### Token blacklist

Source: `include/auth/token_blacklist.h`, `include/auth/distributed_token_blacklist.h`

Purpose:

- record revoked tokens or JTIs
- answer revocation lookups fast and deterministically
- enable distributed sync when multi-node auth is in use

`TokenBlacklist` is the in-memory implementation. Redis, RocksDB, and
`DistributedTokenBlacklist` are separate implementations with their own
configuration and failure behavior; callers must select and wire the intended
backend. Do not infer that session lifecycle automatically invokes token
revocation.

### Replay protection

Source: `include/auth/totp_replay_cache.h`, related MFA and challenge flows

Purpose:

- prevent replay or duplicates in multi-step authentication flows
- keep authentication challenge usage bounded and auditable

## 3. Provider and protocol adapter APIs

The module exposes a wide range of protocol adapters, including:

- `ldap_authenticator.h` — LDAP bind and directory validation
- `oauth_device_flow.h` and `oauth_pkce_flow.h` — OAuth device and PKCE flows
- `oidc_provider.h` — OIDC discovery and token exchange paths
- `saml_authenticator.h` — SAML assertion handling
- `mfa_authenticator.h` — MFA challenge management and verification
- `webauthn_authenticator.h`, `passkey_authenticator.h` — WebAuthn and passkey validation
- `mtls_authenticator.h` — mTLS client certificate validation
- `gssapi_authenticator.h` and `kerberos_security.h` — Kerberos/GSSAPI flows
- `api_key_authenticator.h` — static API-key authentication

Return and error contracts vary by adapter. For example,
`JWTValidator::parseAndValidate()` returns `JWTClaims` and throws
`std::runtime_error` on validation errors, while other adapters return result
objects or use `AuthException`. Do not assume every failure is an `AuthError`.

## 4. Trust and policy APIs

Source: `include/auth/zero_trust_auth_verifier.h`, `include/auth/principal_validator.h`, `include/auth/authorization_policy.h`

Purpose:

- verify trust state before continuing execution
- validate principal identity and decision context
- keep policy decisions explicit and observable

This layer is responsible for the eventual authz boundary and is intentionally not a generic 'best effort' adapter.

## 5. Observability and error APIs

### Error taxonomy

Source: `include/auth/auth_error.h`

This is the canonical typed error layer for auth failures. The module uses it to distinguish:

- invalid token state
- provider outage
- session invalidity
- policy mismatch
- revocation or replay failures
- asynchronous and distributed backend timeouts

### Audit and metrics

Source: `include/auth/auth_audit_logger.h`, `include/auth/auth_metrics.h`, `include/auth/auth_event_bus.h`

These APIs expose audit and metrics facilities. Whether a component emits a
particular event or metric depends on its implementation and whether a logger
or metrics object is configured.

## 6. Compatibility posture

The public API is designed to be explicit and fail-closed. That means compatibility is generally additive and predictable, not permissive. An auth change that broadens trust or suppresses a typed failure should be treated as a release-impacting change.

## 7. Credential revision revalidation

`AuthMiddleware::authorize()` and `validateToken()` return an opaque
`credential_revision_handle` only for successfully authenticated static bearer
tokens and API keys. `AuthMiddleware::validateCredentialRevision(handle, scope)`
checks the handle against the current provider state and verifies that the
requested scope is still granted. API-key claims also expose the handle from
`ApiKeyAuthenticator::authenticate()`; the authenticator provides the same
live check for callers that use it directly.

Each credential installation receives a CSPRNG-generated 256-bit revision.
Removing or replacing a credential rotates or removes that revision even when
the visible token, API-key ID, principal, secret, or scopes are unchanged.
Reinstalling a credential with altered scopes also invalidates the prior
revision. Expired and inactive API keys fail revalidation even if initial
authentication was configured to ignore API-key expiry. Handles contain no
credential material, but must be treated as sensitive: do not log them or use
them as bearer credentials. Revision state is in-memory and a restart causes
previous handles to fail validation; failure to obtain secure randomness aborts
credential installation rather than installing a revisionless credential.

Adding the handle field changes the layout of `AuthMiddleware::AuthResult` and
`ApiKeyClaims`; binary consumers must rebuild.

JWT, Kerberos, and mTLS decisions do not issue revalidation handles; validation
of an empty, malformed, stale, or unsupported-provider handle returns false.
An empty required scope checks only that the supported credential revision
remains active; a non-empty scope is checked by exact match. State lookup is
thread-safe and linearized while the provider state is locked. A later
credential mutation may race after the check returns; this API does not make
the subsequent operation atomic with credential changes and is not, by itself,
approval-execution authorization.

When USB admin authentication is enabled, `AuthMiddleware::authorize()` applies
the configured USB-protected scope gate to successful static-token, API-key,
JWT, Kerberos and mTLS provider decisions. The gate uses the authenticated
provider principal and the server-selected required scope; it denies if the USB
license is missing, expired, does not allow the scope, or validation fails.
Kerberos grants a nonempty scope when an authenticated principal's role exactly
matches that scope or has an exact grant in the server-side role-to-scope
mapping. An empty mapping does not disable direct role-name matches.
The current Kerberos provider assigns `readonly` when no principal mapping
matches; operators must review any grants for that role. The current mTLS
provider does not populate trusted roles, so the middleware denies every
nonempty mTLS scope, regardless of certificate fields or configured role
mapping. Both providers retain empty-scope authentication; that is not
operation authorization. This is a restrictive behavior change for callers
that previously relied on the missing checks. Positive Kerberos integration
requires a real Kerberos service and tickets; positive mTLS scope authorization
requires a future trusted role-grant implementation and integration tests.
The middleware PEM-path test uses the existing client certificate with chain
verification disabled because the fixture CA fails OpenSSL strict validation;
it does not establish trusted identity or prove TLS private-key possession.

A caller must select the scope from trusted server-side operation policy, not from client
input, and must not treat an empty scope or `validateToken()` as authorization
for an operation. The USB authenticator checks expiration on each protected
operation but caches USB status for up to approximately five seconds. Its
built-in signature verifier currently uses a placeholder public key; the
middleware does not expose the verifier-injection hook, so deployments must
resolve that existing verification limitation before relying on successful
USB-protected authorization.

This changes API-key behavior: a configured USB-protected scope no longer
authorizes without a valid USB license. In addition, middleware revision
validation now returns false for nonempty USB-protected scopes on API keys as
well as static tokens, even if a license is present: a revision check cannot
establish current USB authorization. Empty-scope revision checks still test
credential activity only. Direct `ApiKeyAuthenticator` revision checks do not
apply middleware USB policy.

## 8. Usage guidance

When using this API surface, callers should keep the following in mind:

- validate identity before business logic
- check session and revocation state for all privileged operations
- classify provider or network failures as typed auth errors
- avoid hidden fallback paths that would accept unknown trust state
- keep audit and metrics integrity alongside the decision itself

The auth module is designed around explicit trust decisions, not ambient trust.
