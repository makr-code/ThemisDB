---
Author: "ThemisDB Team"
Created: "2026-08-12"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Governance and Roadmap

Datum: 2026-11-30
Status: Active

Inventory hashes below are historical snapshot values, not verified hashes of
the merged worktree. See [WIKI_DELTA_REPORT.md](WIKI_DELTA_REPORT.md).

The [module documentation contract](../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md#provider-and-consumer-boundaries)
requires source-backed provider/consumer boundaries and distinguishes actual
wiring from targets. Transport servers and plugins use the same role model;
artifact admission is separate from operation authorization and publication.
The [server plan](../../src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md)
tracks a phased documentation and implementation rollout; it is not release
or implementation evidence.

## AI_WIKI_INTEGRATION_PLAYBOOK.md
- Kategorie: governance_and_docs
- Hash: `34faaeee0bd6b2fe`
- Titel: AI Wiki Integration Playbook fuer ThemisDB
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-07-28"

## BRANCHING_STRATEGY.md
- Kategorie: governance_and_docs
- Hash: `0e5e1cd9d6791b65`
- Titel: ThemisDB Branching Strategy
- Auszug:
  - > Status: Active
  - > Last Updated: 2026-08-28
  - This file is the canonical branch model reference used by root onboarding and release governance documents.

## CHANGELOG.md
- Kategorie: governance_and_docs
- Hash: `03c4276f0fc91508`
- Titel: Changelog
- Auszug:
  - All notable changes to ThemisDB will be documented in this file.
  - The format is based on Keep a Changelog (https://keepachangelog.com/en/1.0.0/),
  - and this project adheres to Semantic Versioning (https://semver.org/spec/v2.0.0.html).

## DOCUMENTATION_GOVERNANCE.md
- Kategorie: governance_and_docs
- Hash: `012844c2433c76e1`
- Titel: ThemisDB Documentation Governance
- Auszug:
  - > Author: ThemisDB Contributors
  - > Created: 2026-09-09
  - > Status: Active

## FUTURE_ENHANCEMENTS.md
- Kategorie: governance_and_docs
- Hash: `d9f033e9da09b940`
- Titel: ThemisDB Future Enhancements (Root Index)
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-08-28"

## INDEX.md
- Kategorie: governance_and_docs
- Hash: `7631bc2d5287b45a`
- Titel: ThemisDB Root Index
- Auszug:
  - ---
  - Author: ThemisDB Team
  - Created: 2026-09-23

## RELEASE_STRATEGY.md
- Kategorie: governance_and_docs
- Hash: `84ba2d2f1cc633e6`
- Titel: ThemisDB Release Strategy
- Auszug:
  - ---
  - Author: "ThemisDB Contributors"
  - Created: "2026-03-15"

## ROADMAP.md
- Kategorie: governance_and_docs
- Hash: `2950fdd7042f43ce`
- Titel: ThemisDB Project Roadmap
- Auszug:
  - <!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->
  - **Version:** 2.4.0-alpha
  - **Last Updated:** 2026-11-19 (Portable Agent Skill package proposal and module interface/acceptance plan added; source-backed status summary below reflects the 2026-11-09 reconciliation: STO-01/STO-10 source-backed implementation status synchronized; STO-07 and storage evidence gates remain open; TST-03 Geo, Timeseries, Process, Temporal, Storage, Index, Transaction, Query, Security, Metadata, Sharding, Performance, RAG, 66 LLM registrations, three remaining LLM provider variants, tensor shard-summary aliases, adaptive targets, 22 GPU targets, 13 exporter targets, GPU graph traversal, process-discovery, AdvancedCacheManager, process-mining-pattern, anomaly-detection, CEP, columnar-execution, expert-system, forecasting, LLM-process-analyzer, streaming-join, streaming-window, API interface/API-key authenticator, BaseEntity, Base reload-regression, 25 ingestion, 16 Network, 12 CDC, seven Auth targets, and two Plugin targets consolidated; Windows Debug profile multiple focused registrations reduced from 71 to 1 shared test runner; non-modular profile now has 278 multi-target sources and baseline review remains open; audit-derived production-readiness roadmap pointer and RotatE target clarification; Wave C evidence reviewed 2026-11-09; access_model Wave B and readiness claims reconciled to current source evidence)

## VERSIONING.md
- Kategorie: governance_and_docs
- Hash: `8c0ee234ed4b0393`
- Titel: ThemisDB — Versioning Policy
- Auszug:
  - > **Status:** Active
  - > **Applies to:** All ThemisDB editions (MINIMAL, COMMUNITY, ENTERPRISE, MILITARY, HYPERSCALER)
  - This document defines the versioning scheme, release cadence, and support lifecycle for ThemisDB.

## ai_context/AI_CONTEXT_NAMESPACE_INDEX.md
- Kategorie: governance_and_docs
- Hash: `3f8825ec499245ce`
- Titel: Namespace Index (Alphabetical)
- Auszug:
  - Datum: 2026-08-03
  - **Status:** Active
  - **Primary:** include/<module>/*.h, src/<module>/*.cpp

## ai_context/API_CONTRACT_TEMPLATES.md
- Kategorie: governance_and_docs
- Hash: `a03e8b7f84856f4b`
- Titel: API Contract Templates & Filling Guidelines
- Auszug:
  - Datum: 2026-08-03
  - **Status:** Active
  - **Primary:** api_contracts/README.md, include/**/*.h

## ai_context/API_MODULE_STATUS_2026_07_18.md
- Kategorie: governance_and_docs
- Hash: `80b2864199dec5a3`
- Titel: API Module Status 2026-07-18
- Auszug:
  - Datum: 2026-08-26
  - Status: Synchronized
  - Bezug: Issue #5618 - Development Status 2026-07-18

## ai_context/ARCHITECTURE_CLASSIFICATION.md
- Kategorie: governance_and_docs
- Hash: `57a7f2182a1193c8`
- Titel: ThemisDB Module Classification: Core, Integrated Modules, and Plugins
- Auszug:
  - Datum: 2026-08-07
  - **Status:** Active (Wave-1 Private Plugin Strategy)
  - **Primary (Quelle der Wahrheit):** ARCHITECTURE.md, ROADMAP.md, FUTURE_ENHANCEMENTS.md, src/plugins/ROADMAP.md

## ai_context/COPILOT_INSTRUCTIONS.md
- Kategorie: governance_and_docs
- Hash: `5867157d91092118`
- Titel: Copilot Instructions (Repository-wide)
- Auszug:
  - Datum: 2026-10-29
  - Status: Active
  - Bezug: Repository-weite AI-/Copilot-Arbeitsregeln fuer Dokumentation, Governance und Release-Sync; Module-Klassifizierung (T0–T5) aktualisiert

## ai_context/DEVELOPER_LLM_WIKI_FRAMEWORK.md
- Kategorie: governance_and_docs
- Hash: `645c2b94dcccd046`
- Titel: Developer LLM Wiki Framework (ThemisDB)
- Auszug:
  - Datum: 2026-08-12
  - Status: Active
  - Bezug: CI/CD-verwaltete Entwickler-Wissensbasis in `ai_context/`

## ai_context/DOCUMENTATION_UPDATE_EXECUTION_SUMMARY_2026_08_09.md
- Kategorie: governance_and_docs
- Hash: `a7654c592dcdd3d1`
- Titel: ThemisDB Documentation Update — Execution Summary (2026-08-09)
- Auszug:
  - Datum: 2026-08-09
  - **Status:** COMPLETE ✅
  - **Scope:** Full 4-phase documentation update implementation

## ai_context/FUNCTION_CLASSIFICATION.md
- Kategorie: governance_and_docs
- Hash: `c34df3b490895160`
- Titel: Function Classification Framework
- Auszug:
  - Datum: 2026-10-29
  - **Status:** Active
  - **Primary:** src/*/ROADMAP.md, include/**/*.h

## ai_context/GOVERNANCE_MODULE_STATUS_2026_07_18.md
- Kategorie: governance_and_docs
- Hash: `e37a17cc35237519`
- Titel: Governance Module Status 2026-07-18
- Auszug:
  - Datum: 2026-08-26
  - Status: Synchronized
  - Bezug: Issue #5647 - Development Status 2026-07-18

## ai_context/GOVERNANCE_PHASE2B_3A_3B_IMPLEMENTATION_REPORT.md
- Kategorie: governance_and_docs
- Hash: `1537044fd55cfa97`
- Titel: Governance Module Phase 2B-3A-3B Hardening Implementation Report
- Auszug:
  - Datum: 2026-08-02
  - **Issue**: Phase 2B-3A-3B continuation hardening
  - **Status**: Implementation Complete

## ai_context/GOVERNANCE_PHASE2_3_IMPLEMENTATION_REPORT.md
- Kategorie: governance_and_docs
- Hash: `1454216403addfb6`
- Titel: Governance Module Phase 2-3 Implementation Report
- Auszug:
  - Datum: 2026-08-01
  - **Issue**: #5647 (Development Status 2026-07-18) - Phase 2-3 Followup
  - **Status**: Phase 1 Implementation Complete

## ai_context/INDEX_MODULE_STATUS_2026_08_02.md
- Kategorie: governance_and_docs
- Hash: `8e49a463aecb9858`
- Titel: Index Module Status 2026-08-02
- Auszug:
  - Datum: 2026-08-02
  - Status: Synchronized and Validated
  - Bezug: Issue #5651 - Development Status 2026-07-18

## ai_context/INDEX_MODULE_STATUS_2026_08_09.md
- Kategorie: governance_and_docs
- Hash: `0c87a90f7ec64528`
- Titel: ThemisDB Module Status Index (2026-08-09)
- Auszug:
  - Datum: 2026-08-09
  - **Author:** ThemisDB Contributors
  - **Created:** 2026-08-09

## ai_context/ISSUE_5647_CLOSURE_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `dedc015da8ef2abd`
- Titel: Issue #5647 Closure Summary
- Auszug:
  - Datum: 2026-08-01
  - Status: Active
  - Bezug: Issue #5647 closure summary for governance module status synchronization

## ai_context/KNOWLEDGE_CONFLICTS.md
- Kategorie: governance_and_docs
- Hash: `fa57fdd836e98d26`
- Titel: KNOWLEDGE Conflicts Register
- Auszug:
  - Datum: 2026-10-29
  - Status: Active
  - Bezug: Zentrales Konfliktregister fuer AI-Wiki-Widersprueche und Klaerungen

## ai_context/KNOWLEDGE_LINT_REPORT.md
- Kategorie: governance_and_docs
- Hash: `4f8243087a177894`
- Titel: KNOWLEDGE Lint Report
- Auszug:
  - Datum: 2026-10-29
  - Status: Active
  - Bezug: Automatisierter AI-Context-Lintlauf

## ai_context/MODULES_AND_NAMESPACES.md
- Kategorie: governance_and_docs
- Hash: `bf42dba44a39f8cb`
- Titel: Modules & Namespaces Overview
- Auszug:
  - Datum: 2026-08-03
  - **Status:** Active
  - **Primary:** src/<module>/ROADMAP.md, include/<module>/*.h

## ai_context/MODULE_DOCUMENTATION_REMEDIATION_CHECKLIST.md
- Kategorie: governance_and_docs
- Hash: `0d88a2ad903b8d7d`
- Titel: Module Documentation Remediation Checklist (2026-08-09)
- Auszug:
  - Datum: 2026-08-09
  - **Status:** Phase 3 Documentation Gap Analysis
  - **Scope:** 66 tracked modules in ROADMAP.md vs existing src/<module>/README.md files

## ai_context/OOP_AND_SOC_PRINCIPLES.md
- Kategorie: governance_and_docs
- Hash: `47f15176330d4195`
- Titel: OOP & Separation of Concerns Principles
- Auszug:
  - Datum: 2026-10-29
  - **Status:** Active
  - **Primary:** include/**/*.h, src/*/ARCHITECTURE.md

## ai_context/PHASE_1_6_CHECKLIST.md
- Kategorie: governance_and_docs
- Hash: `b8c21f2e34d0cf5d`
- Titel: Phase 1-6 Implementation Checklist — Quick Reference
- Auszug:
  - **Version:** 2.4.0
  - Datum: 2026-08-15
  - **Status:** 🟢 Active

## ai_context/PHASE_1_6_IMPLEMENTATION_FRAMEWORK.md
- Kategorie: governance_and_docs
- Hash: `814fa68adbf92051`
- Titel: Phase 1-6 Implementation Framework for Module Development
- Auszug:
  - **Version:** 2.4.0
  - Datum: 2026-08-15
  - **Status:** 🟢 Active Guidance Document

## ai_context/README.md
- Kategorie: governance_and_docs
- Hash: `be122cfe160716c8`
- Titel: ai_context
- Auszug:
  - **Author:** ThemisDB Contributors
  - **Created:** 2026-09-23
  - **Last Updated:** 2026-10-02

## ai_context/RESEARCH_INTEGRATION_AUDIT_2026_08_09.md
- Kategorie: governance_and_docs
- Hash: `dabb705a7c053634`
- Titel: Research Integration Audit (2026-08-09)
- Auszug:
  - Datum: 2026-08-09
  - **Status:** Phase 4 Audit Complete
  - **Scope:** research/implementation_influence/by_module.md analysis

## ai_context/UTILS_MODULE_STATUS_2026_07_18.md
- Kategorie: governance_and_docs
- Hash: `e5a3d6893d9ab835`
- Titel: Utils Module Status 2026-07-18
- Auszug:
  - Datum: 2026-08-26
  - Status: Synchronized
  - Bezug: Issue #5682 - Development Status 2026-07-18

## ai_context/api_contracts/README.md
- Kategorie: governance_and_docs
- Hash: `adf2beee7887a42e`
- Titel: API Contracts (machine-readable)
- Auszug:
  - Datum: 2026-10-29
  - Status: Active
  - Bezug: Maschinenlesbare API-Vertragsuebersichten fuer AI-Agenten

## ai_context/api_contracts/api.md
- Kategorie: governance_and_docs
- Hash: `6a270650f4cd5a86`
- Titel: API Module Contract
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-29"

## ai_context/api_contracts/auth.md
- Kategorie: governance_and_docs
- Hash: `f0e3e4b4365011de`
- Titel: Auth Module Contract
- Auszug:
  - Datum: 2026-10-29
  - **Status:** Active
  - **Module:** auth (Authentication, authorization, principal contracts)

## ai_context/api_contracts/index.md
- Kategorie: governance_and_docs
- Hash: `cc1eb2ce4c672ffe`
- Titel: Index Module Contract
- Auszug:
  - Datum: 2026-10-29
  - **Status:** Active
  - **Module:** index (HNSW, B-tree, R-tree, index lifecycle)

## ai_context/api_contracts/llm.md
- Kategorie: governance_and_docs
- Hash: `81a4c31cc4dc9df0`
- Titel: LLM Module Contract
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-29"

## ai_context/api_contracts/storage.md
- Kategorie: governance_and_docs
- Hash: `9c5f8f5fd7673d9d`
- Titel: Storage API contract and conformance evidence
- Auszug:
  - ---
  - Author: "ThemisDB Contributors"
  - Created: "2026-10-31"

## ai_context/api_contracts/transaction.md
- Kategorie: governance_and_docs
- Hash: `33f10dce97bb256c`
- Titel: Transaction Module Contract
- Auszug:
  - ---
  - Author: "ThemisDB Contributors"
  - Created: "2026-10-29"

## ai_context/developer_llm_wiki/AI_METADATA_AND_PROVENANCE.md
- Kategorie: governance_and_docs
- Hash: `042b994f42dbe7c5`
- Titel: Developer LLM Wiki -- Canonical AI Metadata and Provenance
- Auszug:
  - Datum: 2026-10-29
  - Status: Active
  - Bezug: ThemisDB-weites Provenienz- und Degradationsmodell fuer menschliche, hybride und LLM-synthetische Inhalte

## ai_context/developer_llm_wiki/AI_WORKING.md
- Kategorie: governance_and_docs
- Hash: `7523242d05bf6e08`
- Titel: ai_working — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-18"

## ai_context/developer_llm_wiki/AQL.md
- Kategorie: governance_and_docs
- Hash: `306545e6369d9697`
- Titel: AQL — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/DISTRIBUTED_TENSOR.md
- Kategorie: governance_and_docs
- Hash: `654559b4c2be87b5`
- Titel: Distributed Tensor — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/DOCUMENT.md
- Kategorie: governance_and_docs
- Hash: `49f53e754d6fb7dc`
- Titel: Document — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-19"

## ai_context/developer_llm_wiki/ETHICS_AI.md
- Kategorie: governance_and_docs
- Hash: `5634e437b0a2d54b`
- Titel: Ethics AI — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/GRAPH.md
- Kategorie: governance_and_docs
- Hash: `826bacf256d509b2`
- Titel: Graph — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/IMPORTERS.md
- Kategorie: governance_and_docs
- Hash: `a911a66ac898123d`
- Titel: Importers — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/LLM_SKILLS.md
- Kategorie: governance_and_docs
- Hash: `438bb6e2ad06b3eb`
- Titel: LLM Agent Skills
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-17"

## ai_context/developer_llm_wiki/MAINTENANCE.md
- Kategorie: governance_and_docs
- Hash: `e315de50bf8e9588`
- Titel: Maintenance — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/MODULE_DIRECT_DOXYGEN_CHECK.md
- Kategorie: governance_and_docs
- Hash: `3d30d546388ef585`
- Titel: Direct Doxygen Check: vector_search
- Auszug:
  - - Source mode: direct_doxygen_markers
  - - Source files scanned: 2
  - - Source symbols (raw/filter): 2 / 2

## ai_context/developer_llm_wiki/MODULE_DOXYGEN_BASELINE_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `70bdaabe9198cd9f`
- Titel: Module Doxygen XML Artifact Summary
- Auszug:
  - Datum: 2026-09-23
  - Status: Generated
  - Bezug: Automated module doxygen analysis and documentation inventory

## ai_context/developer_llm_wiki/MODULE_DOXYGEN_BATCH_.md
- Kategorie: governance_and_docs
- Hash: `54bfc77e9f0da368`
- Titel: Module Doxygen XML Artifact Summary
- Auszug:
  - Datum: 2026-09-23
  - Status: Generated
  - Bezug: Automated module doxygen analysis and documentation inventory

## ai_context/developer_llm_wiki/MODULE_DOXYGEN_COVERAGE_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `e0dfe8624bb3756e`
- Titel: Module Doxygen Coverage Summary
- Auszug:
  - - Module: vector_search
  - - Source mode: direct_doxygen_markers
  - - Symbol presence ratio: 0.5

## ai_context/developer_llm_wiki/MODULE_DOXYGEN_SMOKE_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `ac011d4137a51fd5`
- Titel: Module Doxygen XML Artifact Summary
- Auszug:
  - Datum: 2026-09-23
  - Status: Generated
  - Bezug: Automated module doxygen analysis and documentation inventory

## ai_context/developer_llm_wiki/PROCESS.md
- Kategorie: governance_and_docs
- Hash: `5f2c442b079d2234`
- Titel: Process — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/PROMPT_ENGINEERING.md
- Kategorie: governance_and_docs
- Hash: `cb4e42e9e8d1328e`
- Titel: Prompt Engineering — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/RETRIEVAL_DIRECT_DOXYGEN_CHECK.md
- Kategorie: governance_and_docs
- Hash: `ff0a4aa5152fe57a`
- Titel: Direct Doxygen Check: retrieval
- Auszug:
  - Datum: 2026-09-23
  - Status: Generated
  - Bezug: Automated module doxygen analysis and documentation inventory

## ai_context/developer_llm_wiki/SOLL_IST_GAP_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `80978d7c340d4b6f`
- Titel: Soll-Ist Gap Summary
- Auszug:
  - - Generated At: 2026-09-28T16:29:22Z
  - - Modules: 72
  - - Modules with docs gaps: 7

## ai_context/developer_llm_wiki/STORAGE.md
- Kategorie: governance_and_docs
- Hash: `9e150e038ef494bd`
- Titel: Storage — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Contributors"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/TEMPORAL.md
- Kategorie: governance_and_docs
- Hash: `4f614935b868eb33`
- Titel: Temporal — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/TENSOR_DREAM_MODE.md
- Kategorie: governance_and_docs
- Hash: `44a3151ecf3e13e6`
- Titel: Tensor Dream-Mode — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-23"

## ai_context/developer_llm_wiki/UPDATES.md
- Kategorie: governance_and_docs
- Hash: `78ab134dbfecd1cb`
- Titel: Updates — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-10-31"

## ai_context/developer_llm_wiki/USER_STORAGE_ENCRYPTED.md
- Kategorie: governance_and_docs
- Hash: `e70d576660a2478a`
- Titel: User Storage Encrypted — Developer LLM Wiki
- Auszug:
  - ---
  - Author: "ThemisDB Contributors"
  - Created: "2026-11-01"

## ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md
- Kategorie: governance_and_docs
- Hash: `296677c22768dde5`
- Titel: Vector index write validation
- Auszug:
  - ---
  - Author: "ThemisDB Team"
  - Created: "2026-11-24"

## ai_context/developer_llm_wiki/module_doxygen_artifacts/temporal/direct_doxygen_coverage.md
- Kategorie: governance_and_docs
- Hash: `84e5aeb0d5994675`
- Titel: Module Doxygen Coverage Summary
- Auszug:
  - - Module: temporal
  - - Source mode: direct_doxygen_markers
  - - Symbol presence ratio: 0.897

## ai_context/developer_llm_wiki/module_doxygen_artifacts/temporal/direct_doxygen_summary.md
- Kategorie: governance_and_docs
- Hash: `780ad5c40b6206b9`
- Titel: Direct Doxygen Check: temporal
- Auszug:
  - - Source mode: direct_doxygen_markers
  - - Source files scanned: 56
  - - Source symbols (raw/filter): 351 / 324

## ai_context/legacy_status/STATUS_2026_08_01.md
- Kategorie: governance_and_docs
- Hash: `4b9fb2277f428edc`
- Titel: Historical
- Auszug:
  - **Author:** ThemisDB Contributors
  - **Created:** 2026-08-01
  - **Last Updated:** 2026-10-02

## ai_context/memory_management_policy.md
- Kategorie: governance_and_docs
- Hash: `dfe9ce223dae2a36`
- Titel: Memory Management Policy — Core Rules
- Auszug:
  - Datum: 2026-10-29
  - **Status:** Active, Enforced
  - **Primary:** src/base/resource.h, include/base/*.h

## docs/00_DOCUMENTATION_INDEX.md
- Kategorie: governance_and_docs
- Hash: `8f72c077dedd155c`
- Titel: ThemisDB Documentation Index
- Auszug:
  - Stand: 2026-08-12
  - Status: aktiv gepflegt
  - Diese Uebersicht verlinkt nur auf stabile Einstiegsseiten und reduziert Root-Rauschen.

## docs/API_TRANSPORT_RUNBOOK.md
- Kategorie: governance_and_docs
- Hash: `aeccbb6a8a2f6852`
- Titel: API Transport Operations Runbook
- Auszug:
  - **ThemisDB API Transport Critical-Path Operations Guide**
  - Version: 1.0
  - Last Updated: 2026-08-19

## docs/ARCHIVED/README.md
- Kategorie: governance_and_docs
- Hash: `5ad7b32ba7421985`
- Titel: ThemisDB Documentation Archive
- Auszug:
  - **Archive Updated:** 2026-08-24
  - **Version Status:** 2.4.0-rc1 (GA hardening)
  - ---

## docs/ARCHIVED/ai-working-history/01_WAVE_C_D_NEXT_ACTIONS_2026_09_02.md
- Kategorie: governance_and_docs
- Hash: `32bc306063602eb5`
- Titel: Wave C Validation + Wave D Execution Planning
- Auszug:
  - **Date:** 2026-09-02, 15:45 UTC
  - **Status:** Wave B Phase 1 complete; Wave C already complete; Wave D in progress
  - **Branch:** copilot/update-documentation-for-gaps-again

## docs/ARCHIVED/ai-working-history/03_WAVE_A_COMPLETION_PLAN_2026_09_02.md
- Kategorie: governance_and_docs
- Hash: `8988b6aa3ce9d068`
- Titel: Wave A Completion Plan — Runtime Reliability First
- Auszug:
  - **Date:** 2026-09-02, 16:30 UTC
  - **Status:** Wave A code delivery complete; CI execution + evidence validation required
  - **Branch:** copilot/update-documentation-for-gaps-again

## docs/ARCHIVED/ai-working-history/04_WAVE_A_COMPLETION_SUMMARY_2026_09_02.md
- Kategorie: governance_and_docs
- Hash: `b1eb8ddb4c01469c`
- Titel: Wave A Exit Criteria Validation Report
- Auszug:
  - **Status:** 🟢 All code deliverables complete; CI execution validation in progress
  - **Date:** 2026-09-02, 17:00 UTC
  - **Author:** Copilot Coding Agent

## docs/ARCHIVED/ai-working-history/06_WAVE_A_CI_EXECUTION_READINESS_2026_09_02.md
- Kategorie: governance_and_docs
- Hash: `ff5c5b8a3ecabf87`
- Titel: Wave A CI Execution Readiness Report
- Auszug:
  - **Date:** 2026-09-02, 16:20 UTC
  - **Status:** 🟡 **READY FOR EXECUTION** — Local environment dependency issues identified; GitHub Actions runners recommended
  - **Blocker Context:** Wave A exit gates A3 (CI Green) requires these test suites to pass by Sept 3

## docs/ARCHIVED/ai-working-history/07_WAVE_A_CI_EXECUTION_CHECKLIST_2026_09_03.md
- Kategorie: governance_and_docs
- Hash: `5e58b1d3216557ad`
- Titel: Wave A CI Execution Checklist — Sept 3, 2026
- Auszug:
  - **Status:** READY FOR GITHUB ACTIONS EXECUTION
  - **Deadline:** Sept 3, 18:00 UTC
  - **Expected Duration:** 35-40 minutes (parallel execution)

## docs/ARCHIVED/ai-working-history/08_BATCH_8_PHASE4_COMPLETION_SUMMARY_2026_09_04.md
- Kategorie: governance_and_docs
- Hash: `02de8ac7d806ad86`
- Titel: Batch 8 Phase 4: Sign-Compare Hardening - Completion Summary
- Auszug:
  - **Date:** 2026-09-04 07:31 – 07:45 UTC
  - **Duration:** ~14 minutes
  - **Status:** ✅ **COMPLETE** (101.4% of target achieved)

## docs/ARCHIVED/ai-working-history/08_BATCH_8_PHASE4_SIGN_COMPARE_HARDENING_2026_09_04.md
- Kategorie: governance_and_docs
- Hash: `8c48b296ac2ce76d`
- Titel: Batch 8 Phase 4: Sign-Compare Hardening Execution Plan
- Auszug:
  - **Date:** 2026-09-04 07:31 UTC
  - **Scope:** Fix -Wsign-compare warnings (target: 19,849 instances across 1,698 files)
  - **Target:** Q3 2026 hardening completion

## docs/ARCHIVED/ai-working-history/A2_REMEDIATION_COMPLETION.md
- Kategorie: governance_and_docs
- Hash: `c0736e515c4be679`
- Titel: Phase 2: A2 Critical Findings Remediation — Completion Report
- Auszug:
  - **Date**: 2026-08-07T15:42:27Z
  - **Status**: IMPLEMENTATION IN PROGRESS
  - **Phase**: Phase 2 A2 Remediation (Aug 15-21)

## docs/ARCHIVED/ai-working-history/ACCELERATION_MODULE_FIX_SUMMARY.md
- Kategorie: governance_and_docs
- Hash: `ed44d3c15be4aa60`
- Titel: Acceleration Module Fix Summary
- Auszug:
  - **Date**: 2026-07-19
  - **Objective**: Complete acceleration module production readiness per user request "fix all. Fehlende Implementierung ergänzen"
  - 1. **f9894e30**: epic3_distributed_tensor/CMakeLists.txt - Added missing `endforeach()` after foreach loop (line 17)
