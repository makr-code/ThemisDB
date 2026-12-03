---
Author: "ThemisDB Team"
Created: "2026-08-07"
Last Updated: "2026-12-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Themis Core Module - Future Enhancements

<!-- Status: current | validated: 2026-08-07 -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md -->

## Scope

- hardening and refinement of themis core runtime behavior
- deterministic reliability improvements for gating/load/verify/wire paths
- stronger benchmark-backed guardrails for core hot paths

## Design Constraints

- core contracts remain backward compatible within major release line.
- license and edition decisions remain explicit and deterministic.
- loader and verifier outcomes remain observable and non-silent.
- wire runtime behavior remains bounded and diagnosable.

## Required Interfaces

| Interface | Requirement |
|---|---|
| identity interfaces | deterministic build/runtime metadata behavior |
| gating interfaces | stable license and edition decision semantics |
| lifecycle interfaces | explicit secure load/verify/dependency contracts |
| wire interfaces | bounded session and error behavior |

### Wire authentication contract

The Protobuf authentication message now has a separately versioned credential
envelope. The active contract requires authentication version `1`, a
non-empty scheme and credential, explicit trusted-transport attestation, a
provider-derived principal, and a per-operation authorization decision.
The legacy username/namespace fields remain non-authoritative for migration.
Missing, invalid, expired, revoked, tenant-mismatched and degraded-provider
states are denied without retries or fallback. An allowed request passes an
immutable `WireRequestContext` to backend adapters; context-free legacy
callbacks are not used for authenticated dispatch.
The principal carries an opaque credential identity and optional fixed expiry.
Expiration is enforced on every protected operation; deployed authorization
providers own bounded revocation checks for that identifier.

The listener can own TLS or mTLS through `WireProtocolServer::enableTls()`;
certificate configuration is validated before acceptance, and failed or
stalled handshakes are bounded and cannot downgrade to plaintext. A complete
certificate-context replacement can be reloaded atomically for new sessions;
failed reload validation retains the active context. Deployments
can enforce mTLS client revocation by provisioning `client_crl_file`; reload
validation rejects missing or invalid CRL material. Deployments still need
operator-owned rotation scheduling and CRL distribution policy. External
trusted-ingress attestation remains available only for explicit plaintext
compatibility deployments. BPMN and other direct engine dispatches require
context-aware adapters before they can consume authenticated principal state.
`AuthMiddleware::authenticateCredential()` now exposes the verified identity
metadata needed to construct a `WirePrincipal`; operation-to-scope and
resource-policy decisions remain explicit deployment wiring rather than an
implicit default permit.

## Implementation Notes

- tighten parity between trust verification and module loader diagnostics.
- standardize incident taxonomy for license/verify/wire classes.
- expand resilience tests for sustained loader and wire runtime pressure.
- broaden benchmark depth for module lifecycle and core session workloads.

Module-loader policy changes must preserve the current invariant: signature
verification cannot be disabled and unsigned modules are not a compatibility
fallback. Signer pins originate from
`THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS`; malformed pins are configuration
errors, not permission to degrade to unverified loading.

## Test Strategy

- unit and integration suites for identity, gating, and lifecycle behavior.
- regressions for signature/hash/dependency and wire edge scenarios.
- deterministic stress runs for concurrent wire-session and loader workloads.
- release-profile benchmark runs for mapped themis targets.

## Performance Targets

- themis core hot paths remain inside regression budgets.
- loader/wire-sensitive operations remain stable at p95/p99 envelopes.
- mapped benchmark manifests reach no-missing-case status for release gating.

## Security / Reliability

- maintain strict bounded behavior for license and trust transitions.
- preserve explicit failure signaling for verify and wire faults.
- enforce predictable degradation under runtime pressure.
- keep diagnostics actionable for production core incidents.