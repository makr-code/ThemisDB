---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Index

Datum: 2026-12-01
Status: Active
Bezug: CI-verwaltete Entwickler-Wissensbasis fuer Coder-LLMs
Primary (Quelle der Wahrheit): DOCUMENTATION_GOVERNANCE.md, ROADMAP.md, FUTURE_ENHANCEMENTS.md, ai_context/COPILOT_INSTRUCTIONS.md

## Scope

- Ziel: Onboarding- und Coding-relevantes Wissen fuer Entwickler-LLMs
- Laufmodus: FULL_SYNC
- Quellen gesamt: 9609
- Quellen-Hash: `f8d7046d59a10cee5fc6f62533413c569774a2635fe0bcb3d7d6c5487cd7bb6d`

## Status And Source-of-Truth Governance

- Release-readiness, GA status, blocker state, and implementation posture are canonical only in `ROADMAP.md` and active governance/release docs.
- `ai_context/developer_llm_wiki/` is operational context; it must not redefine project status.
- `ai_working/` artifacts are historical evidence unless explicitly promoted by root governance.

## Artefakte

- [MODULES_AND_APIS.md](MODULES_AND_APIS.md)
- [BUILD_TEST_CI_AND_OPERATIONS.md](BUILD_TEST_CI_AND_OPERATIONS.md)
- [GOVERNANCE_AND_ROADMAP.md](GOVERNANCE_AND_ROADMAP.md)
- [VECTOR_WRITE_VALIDATION.md](VECTOR_WRITE_VALIDATION.md) — vector write/cache publication boundaries
- [AQL module context](AQL.md) — assistance API boundaries, validation behavior, and test/benchmark registration.
- [Graph module context](GRAPH.md) — graph execution boundaries, RotatE evidence, focused tests, and archived artifacts
- [Ethics AI module context](ETHICS_AI.md) — in-tree API/runtime boundaries, LDM helper limits, test/benchmark registration, and canonical plugin source boundary.
- [Prompt engineering module context](PROMPT_ENGINEERING.md) — prompt runtime boundaries, trust caveats, and test/benchmark registration.
- [LLM Agent Skills context](LLM_SKILLS.md) — opt-in package format, registry behavior, host integration and security limits.
- [LLM-L-Wiki context](LLM_L_WIKI.md) — documentation-only path, absent runtime contract, and approval gates.
- [LLM Wiki context](LLM_WIKI.md) — runtime contract, bounded lexical path, explicit degradation, provenance, tests, and evidence gaps.
- [ONNX CLIP context](ONNX_CLIP.md) — degraded reference contract, bounded lifecycle, actual-plugin benchmark boundary, and model-evidence blockers.
- [Stable Diffusion context](STABLE_DIFFUSION.md) — explicit degraded runtime contract, fail-closed capability validation, and native evidence gates.
- [IMPORTERS.md](IMPORTERS.md) — curated importer module context
- [UPDATES.md](UPDATES.md) — curated updates module context
- [DISTRIBUTED_TENSOR.md](DISTRIBUTED_TENSOR.md) — curated distributed tensor module context
- [TENSOR_DREAM_MODE.md](TENSOR_DREAM_MODE.md) — Dream-Mode candidate persistence, atomic duplicate rejection, logical isolation, and evidence boundaries
- [TENSOR.md](TENSOR.md) — tensor shape validation, degraded execution, bounded fallback/admission, and release evidence gates
- [VOICE.md](VOICE.md) — explicit streaming degradation, bounded finalization/recovery, runtime contract, and evidence boundaries
- [PROCESS.md](PROCESS.md) — curated Process module context
- [TEMPORAL.md](TEMPORAL.md) — temporal runtime/API boundaries, test and benchmark evidence limits
- [STORAGE.md](STORAGE.md) — curated storage API boundaries, test evidence, and contract gaps
- [RETRIEVAL.md](RETRIEVAL.md) — fail-closed dual-read evidence, bounded failure semantics, and open live-adapter gates
- [USER_STORAGE_ENCRYPTED.md](USER_STORAGE_ENCRYPTED.md) — encrypted user-storage architecture, configuration, and evidence boundaries
- [MAINTENANCE.md](MAINTENANCE.md) — maintenance runtime API, CRUD churn enforcement, persistence, and unverified benchmark gates
- [SCRAPER.md](SCRAPER.md) — evidence-first scraper validation, degradation, bounded failure, and remaining release gates
- [PROJECTS.md](PROJECTS.md) — lifecycle atomicity, explicit degraded audit state, configuration/trust boundaries, and release evidence gates
- [AI_WORKING.md](AI_WORKING.md) — working-artifact authority boundaries, compaction/archive semantics, tests, and current workflow evidence
- [Vector write validation](VECTOR_WRITE_VALIDATION.md) — manager-owned publication guarantees, rejected external writes, and remaining cache-coordination limits.
- [SOURCE_MANIFEST.json](SOURCE_MANIFEST.json)
- [WIKI_STATUS.json](WIKI_STATUS.json)
- [WIKI_DELTA_REPORT.md](WIKI_DELTA_REPORT.md)

## Source Distribution

- modules_and_api: 3871
- build_test_ci: 214
- governance_and_docs: 5524
- misc: 0

## Source-Priority / Konfliktregel

1. Root Governance/SOT-Dokumente
2. Modul-ROADMAP/FUTURE_ENHANCEMENTS/README
3. Sonstige docs/ und ai_context/ Wissensseiten
4. CI-/Workflow- und Script-Metadaten

Bei widerspruechlichen Aussagen wird markiert statt still ueberschrieben. Root-SOT und aktive Governance gehen vor Modul-Synthese; Modulquellen gehen vor Wiki-Zusammenfassungen.
