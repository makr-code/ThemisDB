---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Index

Datum: 2026-11-30
Status: Active
Bezug: CI-verwaltete Entwickler-Wissensbasis fuer Coder-LLMs
Primary (Quelle der Wahrheit): DOCUMENTATION_GOVERNANCE.md, ROADMAP.md, FUTURE_ENHANCEMENTS.md, ai_context/COPILOT_INSTRUCTIONS.md

## Scope

- Ziel: Onboarding- und Coding-relevantes Wissen fuer Entwickler-LLMs
- Laufmodus: INCREMENTAL
- Quellen gesamt: 8122
- Quellen-Hash: `70c6afe2919ea77e8b43456716b956ddcfecc3a94389634acec27f5bd24195fa`

Diese Zahlen beschreiben den inkrementellen Generator-Snapshot vom
2026-11-30, nicht den aktuellen Arbeitsbaum. Fruehere Snapshots und der
begrenzte schreibfreie Abgleich vom 2026-11-29 sind im
[Delta Report](WIKI_DELTA_REPORT.md) beschrieben. Dieser Merge ist keine
vollstaendige Wiki-Synchronisierung.
Abgleich: AI_Used: true; AI_Models: unknown; AI_Contributor: GitHub Copilot;
Human_Review: false.

## Status And Source-of-Truth Governance

- Release-readiness, GA status, blocker state, and implementation posture are canonical only in `ROADMAP.md` and active governance/release docs.
- `ai_context/developer_llm_wiki/` is operational context; it must not redefine project status.
- `ai_working/` artifacts are historical evidence unless explicitly promoted by root governance.

## Artefakte

- [MODULES_AND_APIS.md](MODULES_AND_APIS.md)
- [Analytics module context](../../src/analytics/ARCHITECTURE.md), [API contract](../../src/analytics/API.md), and [roadmap](../../src/analytics/ROADMAP.md) — source-backed ML/data-mining paths, a partial RocksDB store plus authenticated HTTP CRUD slice, and remaining lifecycle proposal
- [BUILD_TEST_CI_AND_OPERATIONS.md](BUILD_TEST_CI_AND_OPERATIONS.md)
- [GOVERNANCE_AND_ROADMAP.md](GOVERNANCE_AND_ROADMAP.md)
- [VECTOR_WRITE_VALIDATION.md](VECTOR_WRITE_VALIDATION.md) — vector write/cache publication boundaries
- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [IMPORTERS.md](IMPORTERS.md) — curated importer module context
- [UPDATES.md](UPDATES.md) — curated updates module context
- [Tensor module architecture](../../src/tensor/ARCHITECTURE.md), [API contract](../../src/tensor/API.md), and [roadmap](../../src/tensor/ROADMAP.md) — current source-of-truth links for tensor index and retrieval contracts
- [DISTRIBUTED_TENSOR.md](DISTRIBUTED_TENSOR.md) — curated distributed tensor module context
- [TENSOR_DREAM_MODE.md](TENSOR_DREAM_MODE.md) — Dream-Mode candidate persistence, atomic duplicate rejection, logical isolation, and evidence boundaries
- [PROCESS.md](PROCESS.md) — curated Process module context
- [TEMPORAL.md](TEMPORAL.md) — temporal runtime/API boundaries, test and benchmark evidence limits
- [Evaluation module context](../../src/evaluation/README.md) — module contracts and evidence boundaries
- [STORAGE.md](STORAGE.md) — curated storage API boundaries, test evidence, and contract gaps
- [USER_STORAGE_ENCRYPTED.md](USER_STORAGE_ENCRYPTED.md) — encrypted user-storage architecture, configuration, and evidence boundaries
- [MAINTENANCE.md](MAINTENANCE.md) — maintenance runtime API, CRUD churn enforcement, persistence, and unverified benchmark gates
- [DOCUMENT.md](DOCUMENT.md) — document API/schema semantics and evidence limits
- [AI_WORKING.md](AI_WORKING.md) — working-artifact authority boundaries, compaction/archive semantics, tests, and current workflow evidence
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.
- [SOURCE_MANIFEST.json](SOURCE_MANIFEST.json)
- [WIKI_STATUS.json](WIKI_STATUS.json)
- [WIKI_DELTA_REPORT.md](WIKI_DELTA_REPORT.md)

## Source Distribution

- modules_and_api: 2408
- build_test_ci: 211
- governance_and_docs: 5503
- misc: 0

## Source-Priority / Konfliktregel

1. Root Governance/SOT-Dokumente
2. Modul-ROADMAP/FUTURE_ENHANCEMENTS/README
3. Sonstige docs/ und ai_context/ Wissensseiten
4. CI-/Workflow- und Script-Metadaten

Bei widerspruechlichen Aussagen wird markiert statt still ueberschrieben. Root-SOT und aktive Governance gehen vor Modul-Synthese; Modulquellen gehen vor Wiki-Zusammenfassungen.
