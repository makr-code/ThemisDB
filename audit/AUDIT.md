# ThemisDB — Security & Compliance Audit Record

**Author:** ThemisDB Contributors
**Created:** 2026-09-13
**Last Updated:** 2026-12-12
**Status:** active
**Repository Metadata:** `VERSION=2.4.0-alpha`
**Evidence Snapshot:** v2.4.0-rc1 GA-hardening trail on `develop` *(audit-evidence snapshot; distinct from current repo `VERSION=2.4.0-alpha`)*
**Scope:** Root audit summary across current module, compliance, and release-readiness evidence

<!--
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Exact model backend not verifiable from final document text alone.
-->

> **CURRENT STATUS (source reality check, 2026-12-12):** The current source-tree inventory and corrections to stale claims are recorded below against checkout `copilot/inventory-check-report-update` at `95ea8d9dff642216d616cdae15c9c219a09879ec`. This checkout is not asserted to be `develop`; the shallow clone does not contain the 2026-12-08 audit commit for a full range comparison. The [2026-12-08 delta audit](DELTA_AUDIT_2026-12-08.md) remains the latest commit-pinned runtime/CI evidence and is historical as of its stated observation time, not evidence about later runs. Historical percentages, maturity tables and gate PASS rows below are not current measurements, certifications or release approvals.
> **BASELINE SYNC (2026-09-30):** This undated canonical document was refreshed to align with `IMPLEMENTATION_AUDIT_2026-09-30.md` and the source-verified audit baseline of that date.
> **ROADMAP Evidence Rule (2026-08-31):** ROADMAP checkbox states are planning/documentation signals only; audit or release evidence requires source-verified traces (code paths, tests, benchmarks, or runbooks).

> **NOTE:** Resolve conflicts by `DOCUMENTATION_GOVERNANCE.md` source-of-truth precedence. Current release posture is canonical in root governance/release documents; this dated audit records its evidence and limitations. Older reports below are historical snapshots, ordered by date, and cannot override current source, test, CI or release evidence.
> **DELTA REFRESH (2026-09-30):** `IMPLEMENTATION_AUDIT_2026-09-30.md` revalidated canonical audit claims against current source and refreshed baseline pointers. It explicitly marks stale/contradicted/unverifiable claims, keeps historical module snapshots visible as historical context, and reaffirms marker-snapshot artifacts as historical unless regenerated.
> **NEW (Aug 2026):** EU AI Act compliance documentation added (canonical in `/audit`, downstream mirrors may lag):
> - `docs/compliance/EU_AI_ACT_COMPLIANCE.md` — Risk classification & deployment checklist
> - `docs/compliance/EU_AI_ACT_RISK_MAPPING.md` — Module-by-module risk assessment
> - `docs/compliance/EU_AI_ACT_EVIDENCE_BUNDLE.md` — Testing & audit trail evidence
> - `docs/audit-framework/AUDIT_GOVERNANCE_STRUCTURE.md` — Governance & compliance cadence

---

## Overview

> **Historical snapshot notice:** Unless explicitly revalidated by the 2026-12-08 delta report above, the status descriptions, figures, tables and PASS labels in the following sections reproduce older audit snapshots. Do not use them to infer current module maturity, compliance coverage, test execution or release readiness.

This document is the **root-level security and compliance audit record** for ThemisDB. It aggregates:

1. **Historical security-hardening milestones and evidence** per release (not proof that all current gates are closed)
2. **Known vulnerabilities and remediation status** (the historical Wave AB review identified a TSA stub-gating issue; a later source review found production guards and a regression-test source, while execution evidence and full marker triage remain open)
3. **Compliance coverage matrix** (GDPR 98%, ISO 27001 95%, BSI C5 92%, **EU AI Act 65%** [NEW], NIS2 94%, SOC 2 90%)
4. **Static analysis results** (CodeQL, Sanitizers, Pentest evidence bundles)
5. **Selected historical module audit status** (24 rows; not a complete or current inventory)
6. **EU AI Act compliance framework** (NEW Aug 2026) — risk classification, evidence bundles, governance

### Historical source-verified implementation snapshot (2026-09-30)

The production audit stack is materially present in source code and is not merely a documentation placeholder:

- `include/utils/audit_logger.h` and `src/utils/audit_logger.cpp` implement the canonical audit logger, including hash-chain state tracking, queue safeguards, log rotation, fsync support, encryption/signature metadata, SIEM forwarding, and fail-closed error handling.
- Encrypted audit writes reject events when the provider/key is unavailable or encryption fails; the logger never falls back to plaintext. `HttpServer` selects plaintext mode explicitly only in builds compiled without field-encryption support, where hash chaining and configured PKI signing remain available. Its audit settings are currently hardcoded rather than loaded from `config/audit.yaml`.
- The Wave-C focused harness in `tests/audit/test_audit_wavec_integrity_export_focused.cpp` now runs against the production `themis::utils::AuditLogger` path, including the JSONL sink and persisted chain-state file. It is therefore stronger source-backed evidence than the earlier mock-only harness, while broader release certification still depends on governance sign-off.
- Current source-backed assessment: the audit subsystem is implemented and structurally strong, but the strongest Wave-C “all gates pass” wording remains provisional unless backed by an integration run against the real production sink and persistence path.

### Source reality check and inventory (2026-12-12)

This is a structural inventory of the checked-out source tree, not a module-by-module
security assessment or maturity score. The checkout is `95ea8d9dff642216d616cdae15c9c219a09879ec`;
because this clone is shallow and does not contain the prior delta audit's examined
commit, no complete source diff from that audit revision is claimed.

- `src/` contains 75 top-level directories. This count is a directory inventory,
  not a claim that every directory is an independently deployable module:

  `acceleration`, `access_model`, `agent_skills`, `ai`, `ai_working`, `analytics`,
  `api`, `aql`, `auth`, `base`, `cache`, `cdc`, `chaos`, `chimera`, `config`,
  `content`, `core`, `distributed_knowledge`, `distributed_tensor`, `document`,
  `ethics_ai`, `evaluation`, `excerpt`, `execution`, `exporters`, `failover`,
  `geo`, `governance`, `gpu`, `graph`, `image_analysis`, `importers`, `index`,
  `ingestion`, `llama_cpp`, `llm`, `llm_l_wiki`, `llm_streaming`, `llm_wiki`,
  `maintenance`, `metadata`, `network`, `observability`, `onnx_clip`,
  `performance`, `plugins`, `process`, `projects`, `prompt_engineering`, `query`,
  `rag`, `replication`, `retrieval`, `rpc_grpc`, `scheduler`, `scraper`, `search`,
  `security`, `server`, `sharding`, `stable_diffusion`, `storage`, `temporal`,
  `tensor`, `themis`, `timeseries`, `toolbox`, `training`, `transaction`, `updates`,
  `user_storage_encrypted`, `utils`, `vector_search`, `voice`, `whisper`.
- The v2.4.0-rc1 appendix below contains 24 selected rows, not coverage of all
  source directories. Its maturity percentages and test counts remain historical
  and were not recalculated.
- The AI decision auditor exists at `src/llm/ai_decision_auditor.cpp`, with its
  interface in `include/llm/ai_decision_auditor.h` and test source in
  `tests/ai/test_ai_decision_auditor.cpp`. The implementation writes audit
  records to RocksDB; the claimed `src/utils/ai_decision_auditing.cpp` path does
  not exist. No 90-day/three-year retention policy or evidence that all AI
  decisions pass through this auditor was found in these source files.
- The compliance percentages and 92.3% weighted score below have no
  reproducible control-level calculation in this report. They are retained only
  as historical, unverified self-assessment values and must not be presented as
  current compliance or certification results.

### Historical delta refresh notice (2026-11-09)

- Current implementation-sync baseline: `IMPLEMENTATION_AUDIT_2026-09-30.md`
- Current marker evidence baseline: `MARKER_LOCATIONS_2026-11-09.md` and `MARKER_GAP_CLASSIFICATION_2026-11-09.md`
- The 2026-11-09 commit-pinned scan found 131 raw marker lines (128 `STUB`, 3 `MOCK`) and no `TODO`/`FIXME` hits in its stated scope. This is not a gap count; candidate-level classification remains in progress.
- `MARKER_LOCATIONS_2026-10-01.md`, `MARKER_GAP_CLASSIFICATION_2026-10-01.md`, and `ACTIONABLE_TODOS_2026-10-01.md` are historical snapshots, not current counts.
- Current Wave-C integrated chain baseline: `audit/evidence/waves/manifests/security_wave_c_integrated_evidence_chain_2026-10-01.md` (sustained-load artifact gap remains open)
- Source-verified security follow-up: `src/security/timestamp_authority.cpp` previously allowed the explicit stub flag to bypass production-mode rejection; see the current Wave AB classification and manifest. Do not treat the finding as closed until focused regression evidence is recorded.
- Historical marker evidence warning: treat 2026-08-31, 2026-09-30, and 2026-10-01 marker reports as dated snapshots, not as current raw marker counts for `src/`.
- Module snapshot warning: the `v2.4.0-rc1` table below remains useful as a historical maturity view, but multiple rows lag the current source-backed implementation delta documented in `IMPLEMENTATION_AUDIT_2026-09-30.md`

### Historical release-gate status snapshot (not current)

| Gate | Status | Evidence | Owner |
|------|--------|----------|-------|
| **Core Module Quality** | ✅ Passed | `MATURITY_REPORT_2026-08.md` + `IMPLEMENTATION_AUDIT_CORRECTED_2026-08-08.md` | Core Team |
| **Wave 6-9 Test Coverage** | ✅ Passed | RCJ-01..08 + SSS-01..08 + FIR-01..08 (tests/integration/WAVE6_TEST_COVERAGE.md) | QA |
| **Security Testing** | ✅ Passed | CodeQL clean, Sanitizers clean (Batch C 2026-08-04), Pentest no critical (GA_PENTEST_EVIDENCE_BUNDLE.md) | Security |
| **EU AI Act Compliance** | 🟡 65% Complete | EU_AI_ACT_COMPLIANCE.md, Risk mapping ready, Model Cards Q3 2026 | Governance |
| **Performance Gates** | ✅ Passed | Wave 7 benchmarks: Failover <100µs, Cache <50µs, Graph <200µs, LLM <5s p95 | Perf Team |
| **Documentation** | ✅ Complete | `ROADMAP.md` (2026-09-09) + `IMPLEMENTATION_AUDIT_2026-09-30.md` + current `audit/` sync | Tech Writers |

### Wave Closure Package Governance (2026-09-13)

- Dedicated Wave execution workflows now publish source-validated closure manifests (`json` + `md`) as CI artifacts for hardening gates.
- Repository-tracked baseline manifests now live in `audit/evidence/waves/manifests/` (Wave A GPU, Wave B Transaction, Wave C Security, Wave D Operability) and must be refreshed with authoritative run IDs/artifacts after each closure rerun.
- Canonical format and required fields are defined in `audit/evidence/waves/README.md`.
- Automated manifest completeness + A→B→C→D ordering validation now runs via `.github/workflows/14-wave-closure-governance.yml` (`tools/ci/validate_wave_closure_packages.py`).
- Root status promotion remains blocked unless closure packages contain code/test/CI/benchmark evidence signals.

---

## Audit Status Legend

| Symbol | Meaning |
|--------|---------|
| ✅ | Audit passed / no findings |
| 🟡 | Minor findings – addressed or accepted risk |
| 🔴 | Critical finding – remediation required |
| 🚧 | Audit in progress |
| 📋 | Audit scheduled / planned |
| ❌ | Audit failed – blocking issue |

---

## Module Audit Status (Historical Appendix — v2.4.0-rc1 Snapshot)

> **Historical-context notice (2026-09-30):** The following table is retained as a historical snapshot and not as current-state promotion evidence. For current source-validated status, use `IMPLEMENTATION_AUDIT_2026-09-30.md` plus root/module roadmap evidence.

**Legend:** ✅ = 90–100% (Production-Ready), 🟢 = 75–89% (Production-Ready, Minor Gaps), 🟡 = 50–74% (Substantial, Hardening Pending), 🔴 = 25–49% (Partial), ⬛ = 0–24% (Scaffold)

**Summary:** ~80% overall LOC-weighted maturity. Core modules (A.1–A.4) at 85%+ avg. AI/ML modules (B.3) at 72% avg (LLM Phase 2, RAG production-ready). Optional modules (C.1–C.7) at 68% avg. Private plugins (D.1–D.4) at deployment-ready.

### Core Modules (A.1–A.4)

| Module | Maturity | Key Status | Test Coverage | Last Audit |
|--------|:--------:|------------|----------------|-----------|
| **server** | 🟢 85% | HTTP/1-3, WS, gRPC, MQTT, PostgreSQL-Wire; P5-S01/S02 delivered | 8 focused | 2026-08-07 |
| **storage** | 🟢 78% | MVCC, WAL, Backup/PITR, Blob/Tiering; S3/Azure optional | 14 focused | 2026-08-07 |
| **query** | 🟡 70% | Multi-Model Parser, Optimizer, Federation; Hybrid-Retrieval 55% | 44 focused | 2026-08-07 |
| **index** | 🟡 72% | Vector/Secondary/Spatial/Graph; ANN Frontdoor; Tiering | 18 focused | 2026-08-07 |
| **transaction** | 🟡 68% | ACID, MVCC, Savepoints, 2PC/3PC/SAGA; Hardening in progress | 16 focused | 2026-08-07 |
| **sharding** | 🟡 72% | Routing, Placement, Cross-Shard-TX, Rebalancing | 23 focused | 2026-08-07 |
| **auth** | ✅ 92% | JWT/OIDC, Kerberos, MFA, LDAP, WebAuthn; Phase 1-6 complete | 13 focused | 2026-08-07 |
| **security** | 🟢 78% | Crypto/KM, Access-Control, Audit, Threat-Detection | 83 focused | 2026-08-07 |
| **network** | 🟢 88% | TCP, WebSocket, UDP, QUIC/HTTP3, gRPC | 71 focused | 2026-08-07 |
| **config** | 🟢 82% | Path Traversal Protection, Schema Validation, Hot-Reload | 9 focused | 2026-08-07 |

### AI/ML Modules (B.1–B.3)

| Module | Maturity | Key Status | Test Coverage | Last Audit |
|--------|:--------:|------------|----------------|-----------|
| **llm** | 🟢 78% | Phase 2 prompt optimization; model versioning; audit logging ✅ | 10 focused (120s) | 2026-08-07 |
| **rag** | ✅ 85% | Hybrid retrieval, reranking, source attribution; Phase 2 production | 12 focused | 2026-08-07 |
| **governance** | 🔴 HIGH-RISK | Ethics policies, fairness auditing (Q4 2026), bias detection framework | 6 focused | 2026-08-07 |

### Optional & Auxiliary Modules (C.1–C.7)

| Module | Maturity | Key Status | Test Coverage | Last Audit |
|--------|:--------:|------------|----------------|-----------|
| **analytics** | ✅ 85% | CEP Engine, Exporters, Dashboards | 15 focused | 2026-08-07 |
| **failover** | ✅ 90% | Phase 2-3 hardening complete (FP23-01..06 gates) | 8 focused | 2026-08-07 |
| **geo** | 🟢 80% | WGS84, spatial indexing, geospatial queries | 12 focused | 2026-08-07 |
| **graph** | 🟢 82% | Path queries, reachability, distributed graph manager | 18 focused | 2026-08-07 |
| **process** | ✅ 88% | BPMN/YAML orchestration; Phase 1-6 hardening complete | 20 focused | 2026-08-07 |
| **timeseries** | ✅ 85% | SIMD Gorilla encoding, retention policies, downsampling | 11 focused | 2026-08-07 |
| **updates** | ✅ 90% | Manifest signing (SHA-256 + RSA-4096), token masking | 8 focused | 2026-08-07 |

### Private Plugin Modules (D.1–D.4)

| Plugin | Maturity | Scope | Status | Editions | Last Audit |
|--------|:--------:|--------|--------|----------|-----------|
| **ethics_ai** | 🟡 65% | Fairness auditing, bias detection | Phase 1 scaffolding | Enterprise+ | 2026-08-07 |
| **llm_wiki** | 🟢 75% | Wikipedia integration, semantic search | Phase 2 in progress | Enterprise+ | 2026-08-07 |
| **storage** | 🟢 78% | Encrypted user storage, S3/Azure adapters | Production-ready | Enterprise+ | 2026-08-07 |
| **importer** | 🟢 76% | MySQL, MongoDB, Kafka, S3 connectors | Production-ready | Enterprise+ | 2026-08-07 |

**Overall Release Status:** The production audit stack is source-backed and materially implemented, but it is not fully end-to-end GA-/production-certified without a live run against the real sink and persistence path. Core modules are implemented, but the strongest Wave-C pass claims remain design-level validation rather than final production confirmation.

For detailed per-module findings, see `src/<module>/AUDIT.md`, `MATURITY_REPORT_2026-08.md`, or `IMPLEMENTATION_AUDIT_CORRECTED_2026-08-08.md`.

---

## Security Toolchain

| Tool | Purpose | CI Integration | Last Run |
|------|---------|:--------------:|---------|
| **Gitleaks** | Secret detection in source code | ✅ | Continuous |
| **clang-tidy** | C++ static analysis | ✅ | Per PR |
| **cppcheck** | Additional C++ security checks | ✅ | Per PR |
| **Trivy** | Container image vulnerability scanning | ✅ | Per release |
| **Semgrep** | Semantic code pattern analysis | ✅ | Per PR |
| **OWASP ZAP** | Dynamic application security testing | 📋 Planned | — |
| **Comprehensive Audit Script** | SAST + dependency scan + secret detection | ✅ | On demand |

Run the comprehensive audit locally:

```bash
# Full audit (requires: cppcheck, clang-tidy, trivy, gitleaks, semgrep)
./scripts/comprehensive-code-audit.sh

# Quick audit (skip time-consuming checks)
AUDIT_QUICK=1 ./scripts/comprehensive-code-audit.sh
```

Reports are saved to `audit-results-<timestamp>/comprehensive-audit-report.md`.

---

## Quality Audit Wave 1 (Q2 2026)

A reproducible, cross-axis quality audit run for duplicate code, performance, concurrency/race risk, maintainability, and build/test reliability was completed for Wave 1.

- 📄 Consolidated report: [docs/audit-reports/q2-2026-quality-wave-1/AUDIT.md](docs/audit-reports/q2-2026-quality-wave-1/AUDIT.md)
- 📌 Follow-up backlog: [docs/audit-reports/q2-2026-quality-wave-1/FOLLOWUP_ISSUES.md](../docs/audit-reports/q2-2026-quality-wave-1/FOLLOWUP_ISSUES.md)

---

## Compliance Coverage Matrix

> The percentages and checkmarks in this matrix are retained historical
> self-assessments. Their control-level inputs and calculations were not
> revalidated for this report update; they are not current compliance
> measurements or independent certification results.

| Standard | Coverage | Notes | Documentation |
|----------|:--------:|-------|----------------|
| **GDPR / DSGVO** | ✅ 98% | PII detection, field encryption, data lineage, right-to-erasure hooks | `docs/de/compliance/compliance_dpia.md` |
| **eIDAS** | ✅ 95% | PKI integration, RFC 3161 TSA timestamp authority | `docs/de/compliance/` |
| **SOC 2 Type II** | ✅ 90% | Automated evidence collection, annual audit trail | `docs/de/compliance/compliance_full_checklist.md` |
| **HIPAA** | ✅ 95% | Field-level encryption, audit logging, access controls | `docs/de/compliance/` |
| **ISO 27001:2022** | ✅ 95% | Controls mapped and implemented; 93 controls verified | `docs/de/compliance/compliance_full_checklist.md` |
| **BSI C5 (2026 Delta)** | ✅ 92% | Baseline mapped + 2026 delta review; see `BSI_C5_2026_THEMISDB_AUDIT.md` | `audit/BSI_C5_2026_THEMISDB_AUDIT.md` |
| **NIS2 / NIS2-D** | ✅ 94% | Incident response, continuity, vulnerability disclosure | `docs/de/compliance/compliance_bcp_drp.md` |
| **OWASP ASVS** | ✅ 92% | Level 2-3 controls implemented (v4.0) | `docs/security/` |
| **🆕 EU AI Act (2024/1689)** | 🟡 65% | Risk classification, model cards (Q3 2026), bias audits (Q4 2026) | `docs/compliance/EU_AI_ACT_COMPLIANCE.md` |

**Historical weighted self-assessment (unverified, not current):** 92.3%

For EU AI Act details (NEW Aug 2026), see:
- **Overview & Compliance Checklist:** `docs/compliance/EU_AI_ACT_COMPLIANCE.md`
- **Risk Mapping (per module):** `docs/compliance/EU_AI_ACT_RISK_MAPPING.md`
- **Testing & Evidence Bundle:** `docs/compliance/EU_AI_ACT_EVIDENCE_BUNDLE.md`
- **Governance & Audit Cadence:** `docs/audit-framework/AUDIT_GOVERNANCE_STRUCTURE.md`

---

## 🆕 EU AI Act Compliance Framework (August 2026)

**Regulatory Deadline:** 2026-09-10 (transitional period expires)
**Historical self-assessment:** 65% (not source-verified or current; not a certification)

### Quick Facts

- **Risk Classification:** Historical counts of 7 HIGH-RISK, 11 LIMITED-RISK and 68 MINIMAL-RISK modules; the classification and counts were not revalidated against current deployment/use contexts.
- **Transparency Requirements:** Historical status only; audit logging, model documentation and user disclosure status were not revalidated for this report update.
- **AI decision audit source:** `src/llm/ai_decision_auditor.cpp` persists `AIDecisionAudit` records to RocksDB; see the source reality check above. Retention duration and coverage of all AI-driven decisions are not established by this implementation.
- **Test evidence:** Historical references to LLM-focused and Wave 6-9 tests; current build, registration and execution status was not revalidated here.

### Compliance Roadmap

| Deliverable | Owner | Target | Status |
|------------|-------|--------|--------|
| Model Cards (LLM, RAG, Graph) | AI Team | 2026-09-15 (Q3) | 📋 Spec ready |
| Bias & Fairness Audit Framework | Governance | 2026-12-15 (Q4) | 🚧 Design in progress |
| Continuous Monitoring Dashboard | Ops | 2027-03-31 (Q1) | 📋 Architecture defined |
| External Certification Assessment | Compliance | 2027-06-30 (Q2) | 📋 Planned |

### Key Documents

- **Comprehensive Assessment:** `docs/compliance/EU_AI_ACT_COMPLIANCE.md` — 9 sections covering KI components, gap analysis, implementation status
- **Risk Assessment:** `docs/compliance/EU_AI_ACT_RISK_MAPPING.md` — Per-module risk classification with use-case aggregation
- **Testing Evidence:** `docs/compliance/EU_AI_ACT_EVIDENCE_BUNDLE.md` — Wave 6-9 tests, sanitizers, pentest, audit trail evidence
- **AI Decision Logging:** `src/llm/ai_decision_auditor.cpp` and `include/llm/ai_decision_auditor.h` — RocksDB-backed decision records; retention policy and complete AI-path coverage are unverified.

---

## BSI C5 (2026) Delta Review

### Status

- ✅ Existing C5 baseline mapping available in project documentation and module audits.
- 🟡 New 2026 delta review integrated into the central audit.
- 🟡 Follow-up evidence hardening required for provider/operational controls.

### 2026-focused control priorities (ThemisDB audit update)

1. **Nachweisqualität & Evidenzketten**
   - Control evidence must be traceable from requirement → implementation → test/operation proof.
   - ThemisDB action: standardize evidence IDs and retention windows in audit exports.
2. **Cloud-Betrieb & geteilte Verantwortlichkeiten**
   - Explicit provider/customer responsibility matrix per deployment mode is required.
   - ThemisDB action: add deployment-profile-specific control ownership (self-hosted, managed cloud).
3. **Supply-Chain & Build Integrity**
   - Stronger SBOM/signing/verification evidence expected in recurring audits.
   - ThemisDB action: include signed SBOM + build attestation references in release audit bundles.
4. **Incident Readiness & Recovery Evidence**
   - Demonstrable incident handling drills and recovery proof must be auditable.
   - ThemisDB action: link tabletop and restore-test artifacts in quarterly audit packages.
5. **Key Management & Crypto Governance**
   - Formalized lifecycle evidence for key rotation, revocation, and break-glass processes.
   - ThemisDB action: extend key-operation audit events and map to C5 crypto controls.

### Open C5-2026 remediation backlog

- [~] Add unified C5 evidence manifest for each release (`audit/evidence/c5/<release>/manifest.json`) — automated manifest packaging added in `.github/workflows/compliance-supply-chain.yml` via `tools/ci/generate_c5_evidence_manifest.py`; quarterly evidence population remains open
- [~] Add provider/shared-responsibility matrix to deployment compliance docs — baseline added at `audit/evidence/c5/SHARED_RESPONSIBILITY_MATRIX.md`; deployment-specific ownership evidence remains open
- [~] Add signed SBOM + provenance references to audit completion checklist — manifest now links SBOM artifact and workflow run; recurring tag/release provenance capture remains open
- [~] Add recurring incident drill evidence links to audit reports — canonical index added at `audit/evidence/c5/INCIDENT_DRILL_EVIDENCE_INDEX.md`; entries remain open
- [~] Expand cryptographic lifecycle audit logging coverage — `key_rotated` API operation has a test and configured JUnit/JSONL CI artifacts, but application-runtime wiring, canonical metadata, and CI execution remain unverified; five required event classes lack production emitters. See `audit/evidence/c5/KEY_LIFECYCLE_AUDIT_EVENTS.md`.

For details see: [BSI_C5_2026_THEMISDB_AUDIT.md](BSI_C5_2026_THEMISDB_AUDIT.md)

---

## Known Open Findings

| # | Severity | Module | Description | Target | Issue |
|---|----------|--------|-------------|--------|-------|
| 1 | 🟡 Medium | acceleration | Vulkan compute shaders — distance kernel not yet hardened | Q2 2026 | [#1394](https://github.com/makr-code/ThemisDB/issues/1394) |
| 2 | 🟡 Medium | query / gpu / sharding | Hybrid-Retrieval Phase B thread-safety hardening remains open | Q3 2026 | [#5468](https://github.com/makr-code/ThemisDB/issues/5468) |
| 3 | 🟡 Medium | plugins/private | Wave-1 private plugin commit pins are present; remaining work is CI/license/hash/SBOM policy enforcement for Community vs private lanes | Q4 2026 | — |
| 4 | 🟡 Medium | security | Zero-trust continuous verification framework not implemented | Q1 2027 | [#1541](https://github.com/makr-code/ThemisDB/issues/1541) |
| 5 | 🟡 Medium | compliance | BSI C5 2026 release evidence manifest and linked drill/SBOM traces remain open | Q3–Q4 2026 | — |

---

## Recent Security Work

### Archival release notes — v1.3.4 (2026-01)

**RocksDB Wrapper:**
- ✅ 7 critical vulnerabilities fixed (use-after-free, null-pointer, memory leaks)
- ✅ 8 medium-severity issues resolved (deadlocks, resource leaks)
- 📖 [Full Audit Report](docs/Audit/ROCKSDB_WRAPPER_AUDIT_REPORT.md)

**Docker:**
- ✅ Ubuntu 24.04 LTS base image (extended security support)
- ✅ Automated security updates during build
- ✅ 80%+ reduction in CVEs
- 📖 [Docker Security Fixes](../docs/en/deployment/DOCKER_SECURITY_FIXES.md)

**Update Checker:**
- ✅ Token masking and secure handling
- ✅ HTTPS-only communication
- ✅ Thread-safe implementation

### Archival release notes — v1.5.0 (2026-Q1)

**Security & PKI:**
- ✅ PKCS#11 real HSM provider (`src/security/hsm_provider_pkcs11.cpp`)
- ✅ HSM stub fail-fast guards in production mode
- ✅ RFC 3161 TSA timestamp authority full stack
- ✅ Audit log fsync + rotation + mirror (`src/security/` + `src/observability/`)
- ✅ `QueryMaskingPolicy` — dynamic PII field masking (PR: [#3050](https://github.com/makr-code/ThemisDB/pull/3050))
- 📖 [HSM Production Setup](../docs/security/HSM_PRODUCTION_SETUP.md)

**Maintenance Module (new):**
- ✅ `DatabaseMaintenanceOrchestrator` — all mutations audit-logged via `AuditLogger`
- ✅ RBAC roles `maintenance:read`, `maintenance:write`, `maintenance:admin` enforced

### Archival release notes — v1.7.0 (2026-Q1)

**Documentation & Quality Audit (PRs #3472–#3484):**
- ✅ Full 44-module documentation audit and sync — stale references removed, undocumented components added
- ✅ Documentation validation CI workflow (`docs/DOCUMENTATION_VALIDATION.md`) — 5 jobs: link-check, markdown-lint, spell-check, structure-check, summary
- ✅ Auth docs corrected: Kerberos/TOTP status aligned, non-existent file references replaced
- ✅ Acceleration docs corrected: full ~30-file directory layout documented, GPU backend selection flow corrected

**Observability:**
- ✅ `RootCauseAnalyzer` — `analyzeIssue`, `findCorrelations`, `buildCausalGraph` (Issue #84)

### Archival release notes — v1.8.0 (2026-03-22)

**Authentication & Authorization:**
- ✅ JWT scope enforcement — `JWTClaims.scopes`, `role_scope_map_`, OAuth2 `scope`/`scp` claim extraction (PR [#4279](https://github.com/makr-code/ThemisDB/pull/4279))
- ✅ `ArrowUserRegistrationPlugin` — Apache Arrow-backed user store, SHA-256 password authentication (PR [#4280](https://github.com/makr-code/ThemisDB/pull/4280))

**PKI & Certificate Management:**
- ✅ CRL / OCSP certificate revocation checking in `PluginSecurityVerifier` (PR [#4283](https://github.com/makr-code/ThemisDB/pull/4283))
- ✅ `PKIClient` v1.8.0 — fallback stub replaced with real implementation; PII streaming pipeline complete (PR [#4263](https://github.com/makr-code/ThemisDB/pull/4263))

**Audit Trail & User Context:**
- ✅ `TaskScheduler` — authenticated user context propagated to audit events via `currentUserId()` (PR [#4278](https://github.com/makr-code/ThemisDB/pull/4278))
- ✅ `LLMDeploymentPlugin` — audit entries use `scheduler::TaskScheduler::currentUserId()` with "system" fallback
- ✅ Config Audit Trail — atomic hot-path write path with concurrency tests (PR [#4286](https://github.com/makr-code/ThemisDB/pull/4286))

**Concurrency & Lock Safety:**
- ✅ `ConfigEncryptedStore` mutex upgraded to `std::shared_mutex` for safe concurrent reads (PR [#4295](https://github.com/makr-code/ThemisDB/pull/4295))
- ✅ `PluginRegistry` global mutex upgraded to `std::shared_mutex` (PR [#4256](https://github.com/makr-code/ThemisDB/pull/4256))
- ✅ `MetricsCollector` mutex upgraded to `std::shared_mutex` for concurrent Prometheus read path (PR [#4272](https://github.com/makr-code/ThemisDB/pull/4272))
- ✅ `DistributedGraphManager` read-path upgraded to `std::shared_mutex` (PR [#4299](https://github.com/makr-code/ThemisDB/pull/4299))
- ✅ `CEPEngine` deadlock fix — window lock released before invoking user callbacks (PR [#4291](https://github.com/makr-code/ThemisDB/pull/4291))

**Serializable Isolation:**
- ✅ Serializable Snapshot Isolation (SSI) — `IsolationLevel::SerializableSnapshot`, 38 tests (PR [#4281](https://github.com/makr-code/ThemisDB/pull/4281))
- ✅ SAGA Orchestration Engine — execute/validate/getStatus/template management, 23 tests

**API Security:**
- ✅ Versioned API Routing — `RouteVersionRouter`, `/v1/` + `/v2/` surface; unversioned paths 301-redirect (PR [#4285](https://github.com/makr-code/ThemisDB/pull/4285))
- ✅ SIGHUP hot-reload for config — inotify / kqueue / ReadDirectoryChangesW (PR [#4253](https://github.com/makr-code/ThemisDB/pull/4253))

---

## Automated ROADMAP Audit

The acceleration module roadmap is subject to an automated consistency audit.
See the [audit script](../scripts/acceleration_roadmap_audit.py) for its scope
and usage.

Before using ROADMAP status as evidence, validate each relevant claim against source artifacts in `src/`, `tests/`, and benchmark/runbook evidence where applicable.

---

## References

- [../SECURITY.md](../SECURITY.md) — Security policy and vulnerability reporting
- [../ARCHITECTURE.md](../ARCHITECTURE.md) — System architecture
- [../ROADMAP.md](../ROADMAP.md) — Development roadmap
- [../docs/de/compliance/compliance_full_checklist.md](../docs/de/compliance/compliance_full_checklist.md) — Full BSI C5, ISO 27001, DSGVO checklist
- [../docs/security/](../docs/security/) — Security guides and reference documentation
- [../docs/production/SECURITY_POSTURE.md](../docs/production/SECURITY_POSTURE.md) — Production hardening guide
- [docs/Audit/ROCKSDB_WRAPPER_AUDIT_REPORT.md](docs/Audit/ROCKSDB_WRAPPER_AUDIT_REPORT.md) — RocksDB security audit
