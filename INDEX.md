---
Author: ThemisDB Team
Created: 2026-09-23
Last Updated: 2026-12-21
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot coding agent
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level3
SOT_Domain: architecture-governance
Canonical_References:
  - DOCUMENTATION_GOVERNANCE.md
  - ai_context/developer_llm_wiki/INDEX.md
  - ai_context/developer_llm_wiki/MODULES_AND_APIS.md
  - ai_context/developer_llm_wiki/STORAGE.md
Related_Milestone: DOC-WEEKLY-2026-W52
---

# ThemisDB Root Index

Exact model backend not verifiable from final document text alone.

> Canonical root navigation and onboarding order.

---

## Canonical Onboarding Order

1. [README.md](README.md) — product overview and entry point
2. [QUICKSTART.md](QUICKSTART.md) — first install/start in minutes
3. [SETUP.md](SETUP.md) — full development environment setup
4. [SUPPORT.md](SUPPORT.md) — help channels and escalation paths
5. [RELEASE_STRATEGY.md](RELEASE_STRATEGY.md) — release lanes and lifecycle
6. [CTEST.md](CTEST.md) — current test inventory and known test-state context
7. [AI_WIKI_INTEGRATION_PLAYBOOK.md](AI_WIKI_INTEGRATION_PLAYBOOK.md) — operating model for AI wiki integration
8. [LOG.md](LOG.md) — append-only timeline for AI wiki operations

---

## Core Root Documents

- [ROADMAP.md](ROADMAP.md) — cross-module delivery roadmap
- [CHANGELOG.md](CHANGELOG.md) — released changes
- [AUDIT.md](AUDIT.md) — root audit navigation (points to canonical `audit/` hub)
- [VERSIONING.md](VERSIONING.md) — semantic versioning policy
- [SECURITY.md](SECURITY.md) — vulnerability reporting and security policy
- [CONTRIBUTING.md](CONTRIBUTING.md) — contribution process
- [CMakePresets.json](CMakePresets.json) — canonical configure/build/test presets
- [VERSION](VERSION) — current project version marker

## Root Documentation Library

### Product and development

- [ARCHITECTURE.md](ARCHITECTURE.md) — generated module and dependency overview
- [TARGET_ARCHITECTURE.md](TARGET_ARCHITECTURE.md) — target retrieval and reasoning architecture
- [ThemisDB.md](ThemisDB.md) — source-grounded database-first LLM hybrid analysis and proposed data contracts
- [MODULE_INDEX.md](MODULE_INDEX.md) — module navigation
- [CMAKE.md](CMAKE.md) — build-system overview
- [CTEST.md](CTEST.md) — dated test evidence and focused test guidance

### Contribution and operations

- [CONTRIBUTING.md](CONTRIBUTING.md) — contribution workflow
- [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) — community expectations
- [CODE_REVIEW_PROTOCOL.md](CODE_REVIEW_PROTOCOL.md) — review protocol for Wave 10 Phase 1
- [GOVERNANCE.md](GOVERNANCE.md) — project roles and decision-making
- [MAINTAINERS.md](MAINTAINERS.md) — maintainer and ownership information
- [SOP.md](SOP.md) — recurring project procedures
- [.github/WORKFLOW_REGISTRY.md](.github/WORKFLOW_REGISTRY.md) — live workflow
  inventory, job topology, and Mainline status-projector coverage
- [docs/CI_CD_WORKFLOWS.md](docs/CI_CD_WORKFLOWS.md) — operator-facing CI/CD
  architecture, cache, evidence, and release-publication flow
- [.github/BENCHMARK_CI.md](.github/BENCHMARK_CI.md) — canonical benchmark CI
  lane definitions and evidence limits
- [packaging/PUBLISHING_METADATA.json](packaging/PUBLISHING_METADATA.json) —
  one-source GitHub, Docker Hub, and WinGet publishing metadata

### Documentation and AI operations

- [DOCUMENTATION_GOVERNANCE.md](DOCUMENTATION_GOVERNANCE.md) — documentation source-of-truth and sync rules
- [DOCUMENTATION_RESTRUCTURING_PLAN.md](DOCUMENTATION_RESTRUCTURING_PLAN.md) — documentation migration plan
- [AI_WIKI_INTEGRATION_PLAYBOOK.md](AI_WIKI_INTEGRATION_PLAYBOOK.md) — AI-wiki operating model
- [LOG.md](LOG.md) — append-only AI-wiki operations history
- [docs/README.md](docs/README.md) — documentation hub
- [docs/ARCHIVED/root-reports/2026-10-31/README.md](docs/ARCHIVED/root-reports/2026-10-31/README.md) — archived root reports and prompts

---

## Developer Area Entry Points

- [src/README.md](src/README.md)
- [include/README.md](include/README.md)
- [tests/README.md](tests/README.md)
- [examples/README.md](examples/README.md)
- [tools/README.md](tools/README.md)

---

## AI Wiki Operations (Root)

- [AI_WIKI_INTEGRATION_PLAYBOOK.md](AI_WIKI_INTEGRATION_PLAYBOOK.md) — verbindliche Analyse, SOP, Routing und Rollenmodell
- [LOG.md](LOG.md) — chronologisches Betriebslog (append-only)
- [ai_context/COPILOT_INSTRUCTIONS.md](ai_context/COPILOT_INSTRUCTIONS.md) — agentische Arbeitsregeln im Repository
- [ai_context/KNOWLEDGE_LINT_REPORT.md](ai_context/KNOWLEDGE_LINT_REPORT.md) — Standardvorlage fuer periodische Knowledge-Lintpruefungen
- [ai_context/KNOWLEDGE_CONFLICTS.md](ai_context/KNOWLEDGE_CONFLICTS.md) — zentrales Konfliktregister fuer Wissenswidersprueche
- [DOCUMENTATION_GOVERNANCE.md](DOCUMENTATION_GOVERNANCE.md) — SOT-Domains, Prioritaeten und Doku-Governance

### AI Context Inventory

The canonical AI docs base is the `ai_context/` hub plus its module indexes. Keep all active registry, policy, and wiki artifacts linked from here so the hygiene checker does not treat them as orphaned:

- [ai_context/README.md](ai_context/README.md) — root AI context overview and retention rules
- [ai_context/developer_llm_wiki/INDEX.md](ai_context/developer_llm_wiki/INDEX.md) — developer LLM wiki index and module status registry
- [ai_context/developer_llm_wiki/MODULES_AND_APIS.md](ai_context/developer_llm_wiki/MODULES_AND_APIS.md) — module/API contract map
- [ai_context/developer_llm_wiki/STORAGE.md](ai_context/developer_llm_wiki/STORAGE.md) — curated storage context, source/test evidence, and contract gaps
- [ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md](ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md) — build/test/CI and operations context
- [ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md](ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md) — roadmap and governance status
- [ai_context/api_contracts/README.md](ai_context/api_contracts/README.md) — API contract landing page
- [ai_context/memory_management_policy.md](ai_context/memory_management_policy.md) — ownership and RAII guidance
- [ai_context/OOP_AND_SOC_PRINCIPLES.md](ai_context/OOP_AND_SOC_PRINCIPLES.md) — architecture and separation-of-concerns guidance
- [ai_context/FUNCTION_CLASSIFICATION.md](ai_context/FUNCTION_CLASSIFICATION.md) — function classification and hot-path guidance
- [ai_context/legacy_status/STATUS_2026_08_01.md](ai_context/legacy_status/STATUS_2026_08_01.md) — retained historical legacy-status snapshot for audit continuity

Historical or superseded AI working artifacts are archived in [docs/ARCHIVED/ai-working-history/README.md](docs/ARCHIVED/ai-working-history/README.md) rather than kept as active root state.

---

## AI Context Reference Library

### Developer LLM Wiki

- [ai_context/developer_llm_wiki/INDEX.md](ai_context/developer_llm_wiki/INDEX.md) — hub for module-level API and operational documentation
- [ai_context/developer_llm_wiki/MODULES_AND_APIS.md](ai_context/developer_llm_wiki/MODULES_AND_APIS.md) — API contracts, module boundaries, and symbol relationships
- [ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md](ai_context/developer_llm_wiki/BUILD_TEST_CI_AND_OPERATIONS.md) — CI/CD workflows, test infrastructure, and operational runbooks
- [ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md](ai_context/developer_llm_wiki/GOVERNANCE_AND_ROADMAP.md) — governance rules, release gates, and roadmap tracking
- [ai_context/developer_llm_wiki/AI_METADATA_AND_PROVENANCE.md](ai_context/developer_llm_wiki/AI_METADATA_AND_PROVENANCE.md) — AI decision history and knowledge evolution

### API Contracts

- [ai_context/api_contracts/](ai_context/api_contracts/) — API contract specifications by module:
  - [api_contracts/api.md](ai_context/api_contracts/api.md)
  - [api_contracts/auth.md](ai_context/api_contracts/auth.md)
  - [api_contracts/index.md](ai_context/api_contracts/index.md)
  - [api_contracts/llm.md](ai_context/api_contracts/llm.md)
  - [api_contracts/storage.md](ai_context/api_contracts/storage.md)
  - [api_contracts/transaction.md](ai_context/api_contracts/transaction.md)

### Core Development Policies

- [ai_context/memory_management_policy.md](ai_context/memory_management_policy.md) — RAII, ownership, and resource management guidelines
- [ai_context/OOP_AND_SOC_PRINCIPLES.md](ai_context/OOP_AND_SOC_PRINCIPLES.md) — object-oriented design and separation of concerns
- [ai_context/FUNCTION_CLASSIFICATION.md](ai_context/FUNCTION_CLASSIFICATION.md) — function categorization (hot-path, concurrency, plugin boundaries)
- [ai_context/COPILOT_INSTRUCTIONS.md](ai_context/COPILOT_INSTRUCTIONS.md) — (also cross-listed above)

### AI Context Archive

The following files are kept for historical reference and are no longer actively maintained:

#### Root ai_context/ — Status Reports & Analysis

- **Module Status Reports** (2026-07-18 — 2026-08-09):
  - [ai_context/GOVERNANCE_MODULE_STATUS_2026_07_18.md](ai_context/GOVERNANCE_MODULE_STATUS_2026_07_18.md)
  - [ai_context/API_MODULE_STATUS_2026_07_18.md](ai_context/API_MODULE_STATUS_2026_07_18.md)
  - [ai_context/UTILS_MODULE_STATUS_2026_07_18.md](ai_context/UTILS_MODULE_STATUS_2026_07_18.md)
  - [ai_context/INDEX_MODULE_STATUS_2026_08_02.md](ai_context/INDEX_MODULE_STATUS_2026_08_02.md)
  - [ai_context/INDEX_MODULE_STATUS_2026_08_09.md](ai_context/INDEX_MODULE_STATUS_2026_08_09.md)

- **Implementation & Audit Reports** (2026-08-09):
  - [ai_context/DOCUMENTATION_UPDATE_EXECUTION_SUMMARY_2026_08_09.md](ai_context/DOCUMENTATION_UPDATE_EXECUTION_SUMMARY_2026_08_09.md)
  - [ai_context/RESEARCH_INTEGRATION_AUDIT_2026_08_09.md](ai_context/RESEARCH_INTEGRATION_AUDIT_2026_08_09.md)

- **Governance Phase Reports** (2026-07-18 — 2026-08-09):
  - [ai_context/GOVERNANCE_PHASE2_3_IMPLEMENTATION_REPORT.md](ai_context/GOVERNANCE_PHASE2_3_IMPLEMENTATION_REPORT.md)
  - [ai_context/GOVERNANCE_PHASE2B_3A_3B_IMPLEMENTATION_REPORT.md](ai_context/GOVERNANCE_PHASE2B_3A_3B_IMPLEMENTATION_REPORT.md)

- **Architecture & Namespace Analysis** (2026-07-28):
  - [ai_context/AI_CONTEXT_NAMESPACE_INDEX.md](ai_context/AI_CONTEXT_NAMESPACE_INDEX.md)
  - [ai_context/API_CONTRACT_TEMPLATES.md](ai_context/API_CONTRACT_TEMPLATES.md)
  - [ai_context/ARCHITECTURE_CLASSIFICATION.md](ai_context/ARCHITECTURE_CLASSIFICATION.md)
  - [ai_context/MODULES_AND_NAMESPACES.md](ai_context/MODULES_AND_NAMESPACES.md)

- **Phase Implementation Checklists** (2026-08-23 — 2026-08-26):
  - [ai_context/PHASE_1_6_CHECKLIST.md](ai_context/PHASE_1_6_CHECKLIST.md)
  - [ai_context/PHASE_1_6_IMPLEMENTATION_FRAMEWORK.md](ai_context/PHASE_1_6_IMPLEMENTATION_FRAMEWORK.md)

- **Closure & Issue Reports**:
  - [ai_context/ISSUE_5647_CLOSURE_SUMMARY.md](ai_context/ISSUE_5647_CLOSURE_SUMMARY.md)
  - [ai_context/MODULE_DOCUMENTATION_REMEDIATION_CHECKLIST.md](ai_context/MODULE_DOCUMENTATION_REMEDIATION_CHECKLIST.md)

- **Developer LLM Wiki Framework** (2026-08-14):
  - [ai_context/DEVELOPER_LLM_WIKI_FRAMEWORK.md](ai_context/DEVELOPER_LLM_WIKI_FRAMEWORK.md)

- **Reference Root**:
  - [ai_context/README.md](ai_context/README.md)

#### API Contracts Directory

- [ai_context/api_contracts/README.md](ai_context/api_contracts/README.md)

#### Developer LLM Wiki — Doxygen & Module Analysis

- [ai_context/developer_llm_wiki/MODULE_DIRECT_DOXYGEN_CHECK.md](ai_context/developer_llm_wiki/MODULE_DIRECT_DOXYGEN_CHECK.md)
- [ai_context/developer_llm_wiki/MODULE_DOXYGEN_BASELINE_SUMMARY.md](ai_context/developer_llm_wiki/MODULE_DOXYGEN_BASELINE_SUMMARY.md)
- [ai_context/developer_llm_wiki/MODULE_DOXYGEN_BATCH_.md](ai_context/developer_llm_wiki/MODULE_DOXYGEN_BATCH_.md)
- [ai_context/developer_llm_wiki/MODULE_DOXYGEN_COVERAGE_SUMMARY.md](ai_context/developer_llm_wiki/MODULE_DOXYGEN_COVERAGE_SUMMARY.md)
- [ai_context/developer_llm_wiki/MODULE_DOXYGEN_SMOKE_SUMMARY.md](ai_context/developer_llm_wiki/MODULE_DOXYGEN_SMOKE_SUMMARY.md)
- [ai_context/developer_llm_wiki/RETRIEVAL_DIRECT_DOXYGEN_CHECK.md](ai_context/developer_llm_wiki/RETRIEVAL_DIRECT_DOXYGEN_CHECK.md)
- [ai_context/developer_llm_wiki/SOLL_IST_GAP_SUMMARY.md](ai_context/developer_llm_wiki/SOLL_IST_GAP_SUMMARY.md)
- [ai_context/developer_llm_wiki/WIKI_DELTA_REPORT.md](ai_context/developer_llm_wiki/WIKI_DELTA_REPORT.md)

#### Research Exports (2026-02 — 2026-11)

External research and analysis documents:

- [ai_context/research/gemini_exports/README.md](ai_context/research/gemini_exports/README.md)
- [ai_context/research/gemini_exports/Architektur_der_verteilten_Intelligenz__Vorzüge_des_Themis-Sharding_für_militärische_Operationsführung.md](ai_context/research/gemini_exports/Architektur_der_verteilten_Intelligenz__Vorzüge_des_Themis-Sharding_für_militärische_Operationsführung.md)
- [ai_context/research/gemini_exports/Die_Architektur_der_digitalen_Souveränität__Eine_strategische_und_technische_Analyse_von_ThemisDB_im_Kontext_der_Datenökonomie_2025_2026.md](ai_context/research/gemini_exports/Die_Architektur_der_digitalen_Souveränität__Eine_strategische_und_technische_Analyse_von_ThemisDB_im_Kontext_der_Datenökonomie_2025_2026.md)
- [ai_context/research/gemini_exports/Forschungsbericht_ThemisDB_2025_THEMISDB_PUBLIC_REPORT.md](ai_context/research/gemini_exports/Forschungsbericht_ThemisDB_2025_THEMISDB_PUBLIC_REPORT.md)
- [ai_context/research/gemini_exports/Gemini-Export_2._November_2025_um_11_44_32_MEZ.md](ai_context/research/gemini_exports/Gemini-Export_2._November_2025_um_11_44_32_MEZ.md)
- [ai_context/research/gemini_exports/Gemini-Export_2._November_2025_um_11_45_21_MEZ.md](ai_context/research/gemini_exports/Gemini-Export_2._November_2025_um_11_45_21_MEZ.md)
- [ai_context/research/gemini_exports/Hybride_Datenbankarchitektur_C++_Rust_variant.md](ai_context/research/gemini_exports/Hybride_Datenbankarchitektur_C++_Rust_variant.md)
- [ai_context/research/gemini_exports/Hyperscaler-Einordnung_für_ThemisDB-Bericht.md](ai_context/research/gemini_exports/Hyperscaler-Einordnung_für_ThemisDB-Bericht.md)
- [ai_context/research/gemini_exports/In_der_Architekturanalyse_fehlt_der_Vergleich_zu....md](ai_context/research/gemini_exports/In_der_Architekturanalyse_fehlt_der_Vergleich_zu....md)
- [ai_context/research/gemini_exports/KI-Strategie__ThemisDB,_Hyperscaler,_Ethik.md](ai_context/research/gemini_exports/KI-Strategie__ThemisDB,_Hyperscaler,_Ethik.md)
- [ai_context/research/gemini_exports/Konvergente_Datenarchitekturen_für_souveräne_KI__ThemisDB_v1.0.0.md](ai_context/research/gemini_exports/Konvergente_Datenarchitekturen_für_souveräne_KI__ThemisDB_v1.0.0.md)
- [ai_context/research/gemini_exports/Strategische_Analyse__ThemisDB_–_Bewertung_einer_nativen_Multi-Modell-Architektur_im_Kontext_von_Sovereign-Cloud-Plattformen_und_On-Premise-RAG-Alternativen.md](ai_context/research/gemini_exports/Strategische_Analyse__ThemisDB_–_Bewertung_einer_nativen_Multi-Modell-Architektur_im_Kontext_von_Sovereign-Cloud-Plattformen_und_On-Premise-RAG-Alternativen.md)
- [ai_context/research/gemini_exports/Strategische_Gesamtanalyse__ThemisDB_als_ACID-Fundament_für_die_RAG-LLM-Strategie_der_deutschen_Verwaltung_–_Eine_komparative_Analyse_zur_Ablösung_der_UDS3-Architektur.md](ai_context/research/gemini_exports/Strategische_Gesamtanalyse__ThemisDB_als_ACID-Fundament_für_die_RAG-LLM-Strategie_der_deutschen_Verwaltung_–_Eine_komparative_Analyse_zur_Ablösung_der_UDS3-Architektur.md)
- [ai_context/research/gemini_exports/Technische_Tiefenanalyse__ThemisDB_v1.0.0_vs._Hyperscaler.md](ai_context/research/gemini_exports/Technische_Tiefenanalyse__ThemisDB_v1.0.0_vs._Hyperscaler.md)
- [ai_context/research/gemini_exports/Themis_DB,_eher_ein_Skalpell_als_schweizer_Taschenmesser_für_die_deutsche_Verwaltung.md](ai_context/research/gemini_exports/Themis_DB,_eher_ein_Skalpell_als_schweizer_Taschenmesser_für_die_deutsche_Verwaltung.md)
- [ai_context/research/gemini_exports/Themis_vs._Hyperscaler_Datenbanken_Vergleich.md](ai_context/research/gemini_exports/Themis_vs._Hyperscaler_Datenbanken_Vergleich.md)
- [ai_context/research/gemini_exports/Themis,_Llama.cpp_und_KMU-Cloud-Vergleich.md](ai_context/research/gemini_exports/Themis,_Llama.cpp_und_KMU-Cloud-Vergleich.md)
- [ai_context/research/gemini_exports/ThemisDB_Dokumentation_und_Berichtsanalyse.md](ai_context/research/gemini_exports/ThemisDB_Dokumentation_und_Berichtsanalyse.md)
- [ai_context/research/gemini_exports/ThemisDB_Marktanalyse_&_Validierung.md](ai_context/research/gemini_exports/ThemisDB_Marktanalyse_&_Validierung.md)
- [ai_context/research/gemini_exports/ThemisDB_Recherche__Fehlende_Dokumentation_identifizieren.md](ai_context/research/gemini_exports/ThemisDB_Recherche__Fehlende_Dokumentation_identifizieren.md)
- [ai_context/research/gemini_exports/ThemisDB_Retry-Strategien_und_MVCC.md](ai_context/research/gemini_exports/ThemisDB_Retry-Strategien_und_MVCC.md)
- [ai_context/research/gemini_exports/ThemisDB_Skalierbarkeit_mit_RAID-Sharding.md](ai_context/research/gemini_exports/ThemisDB_Skalierbarkeit_mit_RAID-Sharding.md)
- [ai_context/research/gemini_exports/ThemisDB_v1.0.0__Strategische_und_Technische_Gesamtanalyse.md](ai_context/research/gemini_exports/ThemisDB_v1.0.0__Strategische_und_Technische_Gesamtanalyse.md)
- [ai_context/research/gemini_exports/ThemisDB__Analyse_und_Vergleich.md](ai_context/research/gemini_exports/ThemisDB__Analyse_und_Vergleich.md)
- [ai_context/research/gemini_exports/VCCDB_Design_variant.md](ai_context/research/gemini_exports/VCCDB_Design_variant.md)

---

## Documentation & Review/Audit References

- [docs/README.md](docs/README.md) — documentation hub
- [docs/Home.md](docs/Home.md) — language selector
- [docs/governance/documentation-history/DOCUMENTATION_REVIEW_SCHEDULE.md](docs/governance/documentation-history/DOCUMENTATION_REVIEW_SCHEDULE.md)
- [docs/PR_DOCUMENTATION_CHECKLIST.md](docs/PR_DOCUMENTATION_CHECKLIST.md)
- [docs/de/development/SOURCE_CODE_AUDIT.md](docs/de/development/SOURCE_CODE_AUDIT.md)
- [audit/AUDIT.md](audit/AUDIT.md)
- [audit/docs/audit-framework/AUDIT_RUNBOOK.md](audit/docs/audit-framework/AUDIT_RUNBOOK.md)

---
Zuletzt geprueft (Root-Sync): 2026-10-31
