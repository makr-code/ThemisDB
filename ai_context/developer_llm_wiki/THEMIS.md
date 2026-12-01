---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Themis Core Module Context

## Scope and authority

This page summarizes evidence for `src/themis/`; canonical behavior remains in
the implementation, public headers, and module-local docs. Root release
readiness is authoritative in `ROADMAP.md`.

## Runtime invariants

- `ModuleSecurityVerifier` builds its effective policy from the required
  `PluginSecurityPolicy` defaults and signer pins read from
  `THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS`. Disabling signatures or allowing
  unsigned modules throws before module admission.
- The v1 Protobuf `AuthResponse` has a username and namespace but no
  credential. `WireProtocolSession` rejects every such assertion, clears
  identity state, and keeps the session unauthenticated.
- A missing AQL, geospatial, time-series, or graph backend is an explicit
  degraded state. The handler sends error `503`; it does not throw from the
  asynchronous dispatch path and does not silently succeed.
- Hash, signer, dependency, ABI, and platform-load decisions remain separate
  gates. One successful check does not permit a failed later check.

## Evidence and tests

- Focused contract test: `tests/themis/test_themis_contract_hardening_focused.cpp`
  rejects runtime attempts to weaken module signature policy.
- Focused wire test: `tests/themis/test_themis_wire_protocol_server.cpp`
  sends a real v1 authentication frame and verifies an error response plus an
  unauthenticated session.
- Current stress and dedicated-gate benchmark sources that use substitutes are
  diagnostic evidence only; they do not prove production-path capacity.

## Remaining release gates

- Add a credential-bearing, versioned authentication exchange and carry a
  verified principal into per-operation authorization callbacks.
- Validate signer-pin provisioning, rotation, revocation, and signed fixtures
  on every supported platform.
- Replace or explicitly classify substitute-based stress/benchmark cases;
  retain repeatable p50/p95/p99, error, saturation, and environment evidence.

See `src/themis/API.md`, `src/themis/ARCHITECTURE.md`,
`src/themis/ROADMAP.md`, and `src/themis/PERFORMANCE_EXPECTATIONS.md`.
