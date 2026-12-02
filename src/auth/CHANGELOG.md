> WARNING: Historical changelog entries describe implementation state at the time they were recorded.

<!-- Status: current | validated: 2026-05-31 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

# Changelog - Auth Module

All notable changes to the auth module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Added
- SEC-08 hardening: LDAP retry jitter generation now uses `src/auth/detail/ldap_retry_jitter.h` with injectable RNG provider wiring, OpenSSL `RAND_bytes` in production, unbiased rejection-sampled `[-20, 19]` output, and focused deterministic regression tests in `tests/auth/test_ldap_retry_jitter_focused.cpp`.

### Changed
- Documentation governance sync: README, ARCHITECTURE, SECURITY, ROADMAP, FUTURE_ENHANCEMENTS, AUDIT, and PERFORMANCE_EXPECTATIONS aligned to source-verifiable module behavior.
- Performance expectations updated to explicit existing benchmark symbols from current auth benchmark sources.

## [1.9.1] - 2026-04-08

### Added
- expanded auth test-target registration and related hardening coverage.

## [1.9.0] - 2026-03-24

### Added
- eID authenticator related integration surface additions.

## [1.8.0] - 2026-03-22

### Added
- expanded JWT algorithm support and comprehensive curve/algorithm tests.

## [1.7.0] - 2026-03-09

### Added
- mTLS, zero-trust, session management, and password-policy related additions.

## [1.6.0] - 2026-01-20

### Added
- ABAC, PKCE, API-key, LDAP, federated identity, and auth metrics/rate additions.

## [1.5.0] - 2025-11-15

### Added
- OAuth device flow, SAML, OIDC provider, WebAuthn, and key/JWKS additions.

## [1.0.0] - 2024-01-01

### Added
- initial JWT/Kerberos/MFA and principal-mapping auth foundations.