---
Author: "ThemisDB Contributors"
Created: "2026-08-17"
Last Updated: "2026-12-31"
Status: "review"
Source Level: "level1"
SOT Domain: "module-behavior"
Canonical References: "src/security and include/security sources; tests/security/CMakeLists.txt; tests/audit/CMakeLists.txt; audit/evidence/security_release_evidence_contract_manifest.md; root ROADMAP.md"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Related: "DOC-WEEKLY-2026-W53"
---

Exact model backend not verifiable from final document text alone.

> **Roadmap-Hinweis:** Vage Bullets ohne Akzeptanzkriterien in Checkbox-Tasks ueberfuehren. Format: `- [ ] <Task> (Target: <Q/Jahr>)`.

<!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->

# Security Module Roadmap

## Current Status
Security provides transport/auth/access-control, encryption/key-management, auditing, and threat-detection components. Component availability and selected host wiring do not establish complete data protection, runtime validation, or release sign-off for every consumer; see the source-backed [field-encryption contract](ARCHITECTURE.md#field-encryption-provider-and-consumer-contract).

## In Progress
- [~] Security hardening wave Phase 2+3: cryptographic assurance, policy enforcement consistency, and operational resilience (Target: Q4 2026)
  - [~] Phase 2 Cryptography & Key Management Hardening (Target: Q4 2026)
    - [x] Key-lifecycle validation tests: K-LIFE-01..K-LIFE-04 (tests/security/test_security_phase2_crypto_hardening_focused.cpp) (2026-08-07)
    - [x] Crypto error-path tests: K-ERR-01..K-ERR-04 (fail-closed enforcement) (2026-08-07)
    - [x] Key-provider failover tests: K-PROV-01..K-PROV-04 (Vault, HSM, PKI) (2026-08-07)
    - [x] Phase 2 benchmarks: K-ROT-01..K-ROT-04 in bench_security_phase2_crypto_gates.cpp (2026-08-07)
    - [x] Production validation: Vault/HSM/PKI hardening + failover/fail-closed matrix tests (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [~] Phase 3 Policy & Data-Protection Hardening (Target: Q4 2026)
    - [x] RLS regression tests: P-RLS-01..P-RLS-04 (tests/security/test_security_phase3_policy_hardening_focused.cpp) (2026-08-07)
    - [x] Policy-merge tests: P-MRG-01..P-MRG-04 (deny precedence, precedence rules) (2026-08-07)
    - [x] Deny-by-default tests: P-DENY-01..P-DENY-04 (timeout, concurrent updates) (2026-08-07)
    - [x] Query masking tests: P-MASK-01..P-MASK-02 (PII redaction, audit trail) (2026-08-07)
    - [x] Phase 3 benchmarks: P-MRG-01..P-MRG-05 in bench_security_phase3_policy_gates.cpp (2026-08-07)
    - [x] Production validation: real-query-workload simulation + policy-merge/atomicity validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [~] Phase 4a Audit Export Hardening — Wave C Batch 1 (Target: Q4 2026)
    > The dated `[x]` entries below preserve historical implementation,
    > test, and benchmark checkpoint claims for the
    > audit-export work. They are not production `AuditLogger` sink reliability
    > evidence: the HTTP host audit logger has separate synchronous append,
    > chain-state, and best-effort SIEM behavior
    > ([host wiring](../server/http_server.cpp),
    > [logger implementation](../utils/audit_logger.cpp)). Final focused
    > execution on `F:\CopilotSessionBuilds\ThemisDB` now bounds the current
    > audit consumer evidence: `AuditSecurityFindingsTests` passed 15 cases,
    > including CSV injection, purge source binding, external anchor deletion,
    > checkpoint tamper, and crash rollback; and
    > `AuditWaveCIntegrityExportFocusedTests` passed 18 cases. Strict Wave-C
    > fixtures are migrated. On the final checked-out source,
    > `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
    > 2317.10 seconds on `F:\CopilotSessionBuilds\ThemisDB`. The bounded
    > focused evidence is complete, and the final security review reports no
    > findings; human release sign-off remains open.
    - [~] High-volume stress tests for audit export reliability (Target: Q4 2026)
      - [x] EXPORT-STRESS-01..EXPORT-STRESS-10: 10 focused stress test cases in `src/security/test_audit_export_stress_focused.cpp` (2026-08-18)
      - [x] Sustained load validation: 1000+ events/sec for 5 seconds (2026-08-18)
      - [x] Atomicity under concurrent exports: 4 threads × 10 exports each (2026-08-18)
      - [x] Idempotency with duplicate detection via bundle IDs (2026-08-18)
      - [x] Crash-recovery checkpoint validation at 10% intervals (2026-08-18)
      - [x] Client disconnect and recovery scenarios (2026-08-18)
      - [x] Memory pressure graceful degradation (2026-08-18)
      - [x] Event loss detection and reliability gates (2026-08-18)
      - [x] Export latency p95/p99 under sustained load (2026-08-18)
      - [x] Recovery time after disconnect: ≤2s gate (2026-08-18)
    - [~] Audit export reliability gates and metrics (Target: Q4 2026)
      - [x] ExportMetrics struct: export_start_ms, export_end_ms, events_sent, events_confirmed, resend_count (include/security/security_evidence_collector.h) (2026-08-18)
      - [x] export_atomicity_guarantee() method: all-or-nothing semantics (2026-08-18)
      - [x] export_idempotency_check() method: deduplication on retry (2026-08-18)
      - [x] lastExportMetrics() method: retrieve metrics from last export (2026-08-18)
      - [x] Crash-recovery mechanism: checkpoint at 10% export intervals (2026-08-18)
    - [~] Export performance benchmark gates (Target: Q4 2026)
      - [x] bench_audit_export_gates.cpp with 5 benchmarks: latency, rate, file throughput, recovery time, atomicity/idempotency checks (2026-08-18)
      - [x] Export rate gate: ≥10,000 events/sec (p99) (2026-08-18)
      - [x] Export latency gate: ≤500ms per 1000-event batch (p99) (2026-08-18)
      - [x] Recovery time gate: ≤2s after disconnect (p99) (2026-08-18)
      - [x] Gate manifest baseline: benchmarks/wave9/audit_export_gate_manifest.json (2026-08-18)
  - [~] **Phase 4b Retrieval Policy Enforcement (Deny-by-Default Security Guardrails)** (Target: Q4 2026)
    - **Specification Document**: `src/security/RETRIEVAL_POLICY_ENFORCEMENT.md` (2026-09-24 CREATED)
    - **Core Security Components**:
      - `RetrievalPolicyEnforcer` — tenant-isolated policy validation with multi-tenant access control
      - `PolicyContextGate` — three-stage gate (credentials validation → policy fetch → enforcement) with hard DENY on missing policy
      - `TenantRetrievalPolicy` schema for multi-tenant retrieval control
      - OTLP audit trail logging all access (tenant_id, policy_version, enforcement_result, timestamp, request_id)
    - **Key Security Guarantees**:
      - **Tenant Isolation**: Per-tenant credential and policy boundaries with zero cross-tenant leakage
      - **Deny-by-Default**: Missing policy → hard DENY via `NullRetrievalBackend` (deterministic exception, never silent fallback)
      - **Policy Expiration**: Expired policies automatically denied without grace period
      - **Audit Completeness**: All retrieval access logged via OTLP with complete context trail
    - **Test Coverage**: 13+ security-focused tests covering tenant isolation, policy expiration, audit trail completeness
    - **Acceptance Criteria**:
      - 0 cross-tenant data leaks verified via isolation test suite
      - Deny-by-default semantics enforced on all control paths (no silent fallbacks)
      - OTLP audit trail logs all 6 required fields per retrieval access
      - Policy expiration enforcement validated via time-mocking tests
    - **CI Gate**: `.github/workflows/gate-pr-rag-security.yml` validates security guardrail compliance on security/RAG changes

- [x] **P0: Provide a read-only group-DEK lookup for decryption** (Target: v2.5.0; completed 2026-12-15).
  `PKIKeyProvider::getGroupDEK()` currently loads or creates a group DEK; on a
  missing key, it generates a key and attempts to persist both key material and
  metadata. The resolved gap was that read/decrypt consumers used that mutating
  path, allowing an absent or unreadable key state to reach provisioning logic.
  `PKIKeyProvider::getExistingGroupDEK()` now provides the distinct read-only
  contract for the server's read/decrypt consumers: confirmed absence is
  `std::nullopt`, while storage, metadata/key-format and authenticated-decrypt
  failures throw. It never creates or writes group key state. Focused tests
  cover existing keys, confirmed absence, backend read failure, malformed key
  records, write-free failure paths, and reopen readability.

- [~] **P0: Require authorization before server group-DEK reads** (Target:
  v2.5.0). Entity and query readers now verify exact principal-group,
  persisted `<field>_group`, and schema `allowed_groups` agreement before the
  first existing group-DEK lookup. Missing/wrong/schema-disallowed membership
  is 403, absent persisted context/key is 404, and provider failure is 503.
  Focused authorization cases are registered, but runtime test execution and
  backend/corrupt-record/multi-field failure evidence remain required before
  release sign-off.

- [ ] **Define version-aware derived-key lifecycle, revocation, direct-helper, and HTTP key-management contracts** (Target: v2.5.0). `PKIKeyProvider` reports non-DEK derived keys as version 1/ACTIVE, ignores requested non-DEK versions, and implements non-DEK deletion as cache removal; the derived key can be recreated. The content caller also uses `FieldEncryption::encryptWithKey()`/`decryptWithKey()`, which bypass the in-class runtime-license gate and operation metrics. Define explicit version retention/readability and revocation semantics for derived keys, durable/process-local cache invalidation expectations, and the intended license/metrics behavior of direct helpers. The HTTP host exposes only `GET /keys` and `POST /keys/rotate`, both under `admin:all`, over a shared provider without tenant ownership/filtering. The version router/classifier have an unresolved source-level path mismatch, and handler status values, lifecycle audit coverage, and handler-level tests need an explicit contract. Define whether tenant/owner scoping is required for multi-tenant deployment and do not infer route availability from source inspection. Acceptance: focused provider tests exercise old/new DEK readability across rotation, revoked/deleted-key behavior (including re-derivation), cache invalidation, and direct-helper license/metrics contracts; handler/API tests cover list, rotate, missing/unavailable/provider errors, HTTP status mapping, versioned/unversioned dispatch, authorization and lifecycle audit behavior. Resolve the route mismatch, document the tenant/owner decision, and record test results from execution, not inferred registration. Coordinate content-specific persisted copies and fail-closed write requirements with the [content roadmap](../content/ROADMAP.md).

- [x] **Define the PKIKeyProvider authority and active-DEK restart contract**
  (Target: v2.5.0; source-complete 2026-12-30, bounded). The provider now
  declares the supplied RocksDB as its field-encryption key authority; the
  unused external `VCCPKIClient` provider path was removed. Active DEK version
  state is persisted atomically with rotation, restored on reopen, and required
  to reference a present DEK. Missing or corrupt active-version state and an
  active version that references a missing DEK fail explicitly; old DEKs remain
  readable after rotation and restart. Final focused CTest
  `test_pki_key_provider_SecurityFocusedTests` passed **1/1**, with no scoped
  security findings. Canonical evidence is
  [provider implementation](pki_key_provider.cpp),
  [provider contract](../../include/security/pki_key_provider.h), and
  [focused provider tests](../../tests/security/test_pki_key_provider.cpp).
  This closes only the documented local-authority and active-DEK restart
  boundary; release certification, cross-platform qualification, hardware
  baselines, and production external-signer/key-provisioning policy remain
  open.

- [ ] **Resolve and verify the production security composition boundary** (Target: v2.5.0). Decide whether `SecurityLayerBuilder` becomes part of `HttpServer` startup or remains a non-production factory with requirements and labels corrected to avoid implying host use. Reconcile provider, Auth/JWT, RBAC/`PolicyEngine`, TLS and audit controls; production-mode gates; fail-open/fail-closed behavior; configuration and instance ownership; and startup-failure unwind/shutdown lifecycle. Acceptance: production-startup integration tests assert required controls are active and reject missing required configuration; evidence proves one authoritative configuration/owner source and verifies failure behavior and shutdown. If the builder remains non-production, explicitly align `PRODUCTION_REQUIREMENTS.md` and builder-facing labels. For the host PolicyEngine path, acceptance must also establish the effective posture for absent/invalid startup policy input, OPA outage fallback, trusted-proxy provenance for policy client IP, and an explicit reload lifecycle (or documented absence of live reload); caller-specific empty-policy defaults and route-scope versus handler-policy coverage must not be collapsed into a global fail-closed claim. Trusted-proxy remediation must define one verified policy across HTTP/1, HTTP/2 and HTTP/3, enforce the configured proxy allowlist in the actual request path, normalize the selected client address, and include executed behavior tests separately for each protocol proving allowed proxy handling and that forwarded metadata from peers outside the allowlist cannot alter the normalized address. **Remove the legacy `PolicyEngine::authorize()` default-allow contract; do not retain a compatibility alias or fallback for it. Audit and migrate every production caller and protected route to strict fail-closed behavior. Missing, invalid, malformed or empty required policy configuration must fail startup or deny protected production access, never silently authorize it. Update regression tests to prove empty/malformed/unavailable policy cannot permit protected production access and verify OPA outage fallback under strict behavior; preserve any non-security/test-only exception only with source evidence and explicit separation.** Record executed test evidence, not registration alone; coordinate overall closure with the existing [root Wave-C security evidence task](../../ROADMAP.md#wave-c-security-production-validation-q4-2026). Source trace and design boundary: [security architecture](ARCHITECTURE.md#production-http-startup-composition-source-trace-2026-12-04).

## Planned Features

### Short-term (3-6 months)
- [ ] Harden policy evaluation consistency across RBAC/ABAC/RLS enforcement paths (Target: Q4 2026)
- [ ] Expand key-rotation and key-provider failover validation under degraded external dependencies (Target: Q4 2026)
- [ ] Strengthen audit-evidence integrity and export reliability under high event volume (Target: Q4 2026)

### Mid-term (6-12 months)
- [ ] Advance crypto-provider hardening and migration readiness across classical and PQ modes (Target: Q1 2027)
- [ ] Expand detection and response coverage for auth abuse and injection-style attack patterns (Target: Q1 2027)
- [ ] Improve zero-trust policy diagnostics and deny-by-default explainability for operators (Target: Q1 2027)

## Implementation Phases

### Phase 1: Access and Identity Hardening
- [x] Freeze security module API contract — transport/TLS, key lifecycle, policy evaluation, audit, threat detection, error taxonomy (include/security/security_api_contract.h) (Target: Q3 2026)
- [x] Define explicit SecurityErrorCode taxonomy (12+ codes: CERT_VALIDATION_FAILED, KEY_NOT_FOUND, KEY_ROTATION_IN_PROGRESS, POLICY_DENY, AUDIT_WRITE_FAILED, THREAT_DETECTED, ACCESS_DENIED, ENCRYPTION_FAILED, …) (Target: Q3 2026)
- [x] Re-validate authentication/session/control paths for fail-closed behavior under edge cases (Target: Q3 2026)
- [x] Strengthen token/session invalidation and revocation guarantees (Target: Q3 2026)

### Phase 2: Cryptography and Key Management Hardening
- [~] Expand key lifecycle validation (create/rotate/revoke/recover) across providers (Target: Q4 2026)
  - [x] Key-lifecycle tests K-LIFE-01..K-LIFE-04 (2026-08-07)
  - [x] Key-provider benchmarks K-ROT-01..K-ROT-04 (2026-08-07)
  - [x] Vault provider production-config and fail-closed validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [x] HSM provider production-mode/stub-guard validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [x] PKI-oriented fail-closed dependency validation (matrix coverage) (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
- [~] Tighten crypto error-path handling and secure-default enforcement (Target: Q4 2026)
  - [x] Crypto error-path tests K-ERR-01..K-ERR-04 (2026-08-07)
  - [x] Key-provider failover tests K-PROV-01..K-PROV-04 (2026-08-07)
  - [x] Production failure-injection matrix validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [x] Fix `TimestampAuthority::generateNonce()` — replaced sequential-byte counter with `RAND_bytes` (cryptographic security gap, wave1 gap-closure 2026-08-31)
  - [x] Add fail-closed guard to `hsm_provider_pkcs11.cpp` `getCertificate()` fallback — stub PEM now requires `THEMIS_ALLOW_HSM_STUB=1` opt-in (wave1 gap-closure 2026-08-31)
  - [x] Add STUB/SIMULATION NOTE template to `HSMKeyProviderAdapter` injectable DEK bridge (#47/#48) (wave1 gap-closure 2026-08-31)
  - [x] Add STUB/SIMULATION NOTE template + per-call WARN to `hsm_provider_pkcs11.cpp` fallback sign path (wave1 gap-closure 2026-08-31)
  - [x] Add STUB/SIMULATION NOTE template + WARN to `HSMPKIClient::getCertSerial()` silent stub (wave1 gap-closure 2026-08-31)
- [I] PKCS#11 real HSM signing integration (`hsm_provider_pkcs11.cpp` — stub sign path active when real_ready==false) (Target: Wave 2 / Q1 2027)
- [I] RFC 3161 / eIDAS qualified timestamp implementation (`timestamp_authority_openssl.cpp` — requires -DTHEMIS_USE_OPENSSL_TSA=ON + libcurl) (Target: Wave 2 / Q1 2027)

### Phase 3: Policy and Data-Protection Hardening
- [~] Expand RLS/masking/policy-enforcement regression coverage under mixed query workloads (Target: Q4 2026)
  - [x] RLS tests P-RLS-01..P-RLS-04 (2026-08-07)
  - [x] Query masking tests P-MASK-01..P-MASK-02 (2026-08-07)
  - [x] Policy benchmarks P-MRG-01..P-MRG-05 (2026-08-07)
  - [x] Real query workload testing (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [x] Mixed RLS+ABAC scenarios (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
- [~] Validate deny-by-default and policy-merge semantics under conflicting rule sets (Target: Q4 2026)
  - [x] Policy-merge tests P-MRG-01..P-MRG-04 (2026-08-07)
  - [x] Deny-by-default tests P-DENY-01..P-DENY-04 (2026-08-07)
  - [x] Conflict resolution edge case validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
  - [x] Concurrent policy update atomicity (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)

### Phase 4: Threat Detection and Audit Hardening
- [x] Contract-hardening focused tests SEC-01..SEC-16 covering TLS/cert, key management, policy evaluation, and audit invariants (tests/security/test_security_contract_hardening_focused.cpp) (Target: Q1 2027)
- [x] Re-baseline detection latency and false-positive controls for security signal paths (Target: Q1 2027)
- [x] Ensure tamper-evidence and audit export behavior remains bounded and reliable at scale (Target: Q1 2027)

### Phase 5: Documentation and Release Readiness
- [x] Lock benchmark-backed release gates for security hot paths: SRG-01..SRG-06 in benchmarks/security/bench_security_release_gates.cpp (policy eval p99≤1ms, JWT p99≤500µs, key lookup p99≤100µs, audit write p99≤500µs, RBAC p99≤200µs, cert validation p99≤2ms) (Target: Q3 2026)
- [x] Keep security docs source-aligned with explicit sourcecode verification evidence per cycle (Target: ongoing)
- [x] Keep completed roadmap items exclusively in changelog (Target: ongoing)

## Production Readiness Checklist
- [x] Tracking in progress
- [x] Contract header frozen: include/security/security_api_contract.h (Phase 1)
- [x] Contract-hardening tests: tests/security/test_security_contract_hardening_focused.cpp (Phase 4, SEC-01..SEC-16)
- [x] Release-gate benchmarks: benchmarks/security/bench_security_release_gates.cpp (Phase 5, SRG-01..SRG-06)
- [~] Phase 2 crypto hardening: key-lifecycle + error-path + failover tests + benchmarks (K-LIFE, K-ERR, K-PROV, K-ROT gates) (Target: Q4 2026)
  - [x] Tests: test_security_phase2_crypto_hardening_focused.cpp (2026-08-07)
  - [x] Benchmarks: bench_security_phase2_crypto_gates.cpp (2026-08-07)
  - [x] Production integration validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
- [~] Phase 3 policy hardening: RLS + policy-merge + deny-by-default + masking tests + benchmarks (P-RLS, P-MRG, P-DENY, P-MASK gates) (Target: Q4 2026)
  - [x] Tests: test_security_phase3_policy_hardening_focused.cpp (2026-08-07)
  - [x] Benchmarks: bench_security_phase3_policy_gates.cpp (2026-08-07)
  - [x] Production integration validation (`tests/security/test_security_wavec_production_validation_focused.cpp`) (2026-08-17)
- [~] Phase 4a audit export hardening: high-volume stress tests + reliability gates + benchmarks (EXPORT-STRESS-01..10, E-ATOMIC, E-IDEM, E-LATENCY gates) (Target: Q4 2026)
  - [x] Tests: test_audit_export_stress_focused.cpp with 10 focused stress cases (2026-08-18)
  - [x] Benchmarks: bench_audit_export_gates.cpp with export rate/latency/recovery gates (2026-08-18)
  - [x] Metrics implementation: ExportMetrics + reliability gate methods (2026-08-18)
  - [x] Gate baseline: benchmarks/wave9/audit_export_gate_manifest.json (2026-08-18)
- [x] Benchmark CMakeLists registered: benchmarks/security/CMakeLists.txt
- Nachweise: security focused tests, auth/policy regressions, crypto/key-provider tests, security benchmarks, audit export stress/gates (Phase 1-4a)
- Hinweis: Abgeschlossene Arbeit wird ausschliesslich in CHANGELOG dokumentiert.

## Known Issues and Limitations
- Some high-assurance runtime envelopes still require broader benchmark and regression evidence.
- Certain external dependency failure combinations need additional hardening validation.
- Policy explainability and operator-facing diagnostics continue to be refined.

## Breaking Changes
- Security public APIs in active major lines remain additive-first.
- Any behavior change requiring migration must be versioned and documented in changelog/migration notes.

## Program Execution Model — Wave Context

This module is scoped to **Wave C — Security Production Validation** in the program-level wave model.
Wave C begins only after Wave B exit criteria are met.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full Wave A → B → C → D gate model and exit criteria.

### Wave C Scope for `security`
- [~] Security: bounded Vault/HSM/PKI integration, provider failover, RLS/query,
  concurrent policy, and policy-conflict evidence is retained
  (`tests/security/test_security_wavec_production_validation_focused.cpp`).
  The audit strict-fixture migration is complete: final focused builds on
  `F:\CopilotSessionBuilds\ThemisDB` passed 15
  `AuditSecurityFindingsTests` cases and 18
  `AuditWaveCIntegrityExportFocusedTests` cases, and the final security review
  reports no findings. On the final checked-out source,
  `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
  2317.10 seconds on that build path. The bounded focused evidence is complete;
  human release sign-off remains open, and overall module release acceptance is
  not complete. (Target: Q4 2026)

### Wave C Entry Gate (prerequisite from Wave B)
- [ ] Wave B gate is closed: retrieval chain baselines stable, ACM observability gates closed, hardware baselines confirmed (Target: Q4 2026)

### Wave C Exit Criteria (this module's contribution)
- [~] Production-style security integration evidence remains bounded. Current
  final focused audit evidence passes 15 findings cases and 18 strict Wave-C
  integrity/export cases; strict fixtures are migrated and the final security
  review reports no findings. The final checked-out source
  `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
  2317.10 seconds, completing the bounded focused evidence; human release
  sign-off remains open (Target: Q4 2026).
- [ ] Integrity, reliability, long-duration, cross-platform and target-hardware
  evidence is accepted for the release profile (Target: Q4 2026).
- [~] Bounded policy-gate cases pass, but project-wide Wave C acceptance and
  release sign-off remain open (Target: Q4 2026).

### Dependencies on Later Waves
- Wave D operability hardening depends on stable Wave C security controls.
