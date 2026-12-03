---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-03"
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
- Signature and configured-manifest admission complete before native module
  opening. Configured manifests reject partial, empty, malformed, or missing
  entries.
- Protobuf authentication version `1` accepts a scheme/credential only on a
  trusted encrypted ingress. Provider output creates the session principal;
  legacy username-only assertions remain rejected.
- Every protected operation requires `WireAuthorizationFn`; a denial,
  missing/degraded provider, or tenant mismatch prevents backend dispatch.
- `WireProtocolServer::enableTls()` owns TLS or mTLS for the whole listener:
  certificate/key state is validated before acceptance, TLS 1.2 is minimum,
  handshakes are deadline-bounded, and plaintext cannot downgrade after a
  failed negotiation. `reloadTls()` validates replacement material first and
  atomically applies it only to newly accepted sessions; failed reloads retain
  the active context. Optional mTLS `client_crl_file` enables OpenSSL CRL
  checking during the client-certificate handshake.
- A successful authorization creates an immutable `WireRequestContext`.
  AQL/geo/time-series/graph context-aware callbacks receive the provider
  identity; legacy context-free callbacks cannot execute authenticated work.
- Authentication requires a nonempty provider-derived tenant; request-provided
  namespaces cannot fill a missing trusted tenant.
- A missing AQL, geospatial, time-series, or graph backend is an explicit
  degraded state. The handler sends error `503`; it does not throw from the
  asynchronous dispatch path and does not silently succeed.
- For AQL, a configured backend exception is reported as protocol error
  `0x0007`; registered tests should assert these `503`/`0x0007` outcomes
  through the production handler rather than obsolete `501` logic mirrors.
- Hash, signer, dependency, ABI, and platform-load decisions remain separate
  gates. One successful check does not permit a failed later check.

## Evidence and tests

- Focused contract test: `tests/themis/test_themis_contract_hardening_focused.cpp`
  rejects runtime attempts to weaken module signature policy.
- Focused wire test: `tests/themis/test_themis_wire_protocol_server.cpp`
  sends real authentication frames, verifies legacy denial, and proves an
  authorization denial executes zero AQL backend callbacks.
- Added wire tests (source-level only): an already-expired provider credential
  is denied (`0x0401`); expiry between successful authentication and the next
  protected AQL operation clears identity and yields zero authorization and
  backend callbacks; authorization receives the opaque credential ID per
  request. They are registered by the existing `test_*.cpp` glob but have NOT
  been built or executed. This is not evidence of TLS implementation or live
  revocation; expiry uses only the provider-supplied timestamp.
- Native shared-library fixture tests verify trust failure before constructor
  execution and admit a signed, pinned, manifest-matched fixture.
- `BM_ModuleLoader_DenialBeforeNativeOpen` measures the canonical loader denial
  path. The older hash/direct-OS-open benchmark is diagnostic and non-gating.
- Current stress and dedicated-gate benchmark sources that use substitutes are
  diagnostic evidence only; they do not prove production-path capacity.
- A 2026-12-02 Linux diagnostic-profile focused CTest passed 115 wire cases,
  including TLS/mTLS/CRL, reload, plaintext rejection, handshake timeout,
  credential expiry, and authorization fail-closed behavior. This is not
  cross-platform, release-profile, stress, or soak evidence.
- A later secure-start gate added `startSecure()` and expanded the focused
  CTest to 116 passing cases in 4.59 seconds. Partial production TLS,
  authentication, authorization, or context-aware backend state is refused
  before acceptance with an explicit diagnostic. The secure gate subsequently
  required all BPMN start/task-complete/query context adapters as well.
- Endpoint-based constructors now support explicit IPv4 and IPv6 bind
  addresses; the prior port constructor remains a `tcp::v4()` compatibility
  overload. The completed secure-contract focused Linux run passed 118 cases
  in 4.08 seconds, including an explicit IPv6 loopback bind and complete BPMN
  prerequisite enforcement.

## Remaining release gates

- Validate signer-pin provisioning and signed fixtures on every supported
  platform.
- Validate listener-owned TLS/mTLS and configured CRL enforcement across
  supported platforms and define and evidence certificate, signer rotation,
  and operational revocation distribution. Explicit
  trusted-ingress attestation remains an operator boundary for compatibility
  deployments rather than proof of listener negotiation.
- Replace or explicitly classify substitute-based stress/benchmark cases;
  retain repeatable p50/p95/p99, error, saturation, and environment evidence.

See `src/themis/API.md`, `src/themis/ARCHITECTURE.md`,
`src/themis/ROADMAP.md`, and `src/themis/PERFORMANCE_EXPECTATIONS.md`.
