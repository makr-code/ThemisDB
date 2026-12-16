---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Developer LLM Wiki — Delta Report

Datum: 2026-12-15
Status: Active

## Summary

- Added: 9700
- Removed: 0
- Changed: 0

## Added

- .github/workflows/benchmark-gate.yml
- .github/workflows/benchmark-performance-gate.yml
- .github/workflows/benchmark-thematic-suites.yml
- .github/workflows/build-benchmarks.yml
- .github/workflows/build-clang-fast.yml
- .github/workflows/build-content-regression.yml
- .github/workflows/build-llama-submodule.yml
- .github/workflows/build-llm-inference.yml
- .github/workflows/build-mainline.yml
- .github/workflows/build-ollama-router.yml
- .github/workflows/build-sanitizer-nightly.yml
- .github/workflows/build-wave-a-gpu.yml
- .github/workflows/build-wave-b-llm-benchmarks.yml
- .github/workflows/build-wave-b-transaction.yml
- .github/workflows/build-widget.yml
- .github/workflows/codeql.yml
- .github/workflows/compliance-governance-gates.yml
- .github/workflows/compliance-supply-chain.yml
- .github/workflows/copilot-code-review.yml
- .github/workflows/coverage-report-nightly.yml
- .github/workflows/crda.yml
- .github/workflows/edition-hyperscaler-ci.yml
- .github/workflows/ga-promotion-signoff.yml
- .github/workflows/gate-copilot-regression.yml
- .github/workflows/gate-distributed-knowledge.yml
- .github/workflows/gate-pr-artifact-size.yml
- .github/workflows/gate-pr-benchmark-ctest.yml
- .github/workflows/gate-pr-community-failclosed.yml
- .github/workflows/gate-pr-core.yml
- .github/workflows/gate-pr-doc-metadata.yml
- .github/workflows/gate-pr-doxygen-governance.yml
- .github/workflows/gate-pr-edition-license.yml
- .github/workflows/gate-pr-file-size.yml
- .github/workflows/gate-pr-final-runtime-api.yml
- .github/workflows/gate-pr-hash-sbom.yml
- .github/workflows/gate-pr-merge-readiness.yml
- .github/workflows/gate-pr-module-doxygen-xml.yml
- .github/workflows/gate-pr-plugin-boundary.yml
- .github/workflows/gate-pr-primary-doc-structure.yml
- .github/workflows/gate-pr-rag-eval.yml
- .github/workflows/gate-pr-rag-phase10.yml
- .github/workflows/gate-pr-rag-phase7.yml
- .github/workflows/gate-pr-rag-phase8.yml
- .github/workflows/gate-pr-rag-phase9.yml
- .github/workflows/gate-pr-rag-security.yml
- .github/workflows/gate-pr-rag-version.yml
- .github/workflows/gate-pr-version-targeting.yml
- .github/workflows/gate-release-benchmark-validation.yml
- .github/workflows/gate-wave-closure.yml
- .github/workflows/gate-workflow-guidelines.yml
- .github/workflows/maintenance-ai-working.yml
- .github/workflows/maintenance-architecture-ci.yml
- .github/workflows/maintenance-build-issues.yml
- .github/workflows/maintenance-ci-health.yml
- .github/workflows/maintenance-compendium-sync.yml
- .github/workflows/maintenance-ctest-evidence-monitor.yml
- .github/workflows/maintenance-developer-diaries.yml
- .github/workflows/maintenance-docs-db-build.yml
- .github/workflows/maintenance-docs.yml
- .github/workflows/maintenance-housekeeping.yml
- .github/workflows/maintenance-issues.yml
- .github/workflows/maintenance-pr-failure-diagnosis.yml
- .github/workflows/maintenance-soll-ist-gap-issues.yml
- .github/workflows/maintenance-source-audit.yml
- .github/workflows/maintenance-workflow-guardrails-observe.yml
- .github/workflows/msvc.yml
- .github/workflows/nightly-governance-audit.yml
- .github/workflows/publish-wiki.yml
- .github/workflows/release-build-matrix.yml
- .github/workflows/release-changelog.yml
- .github/workflows/release-devdb-vscode.yml
- .github/workflows/release-docker-approval.yml
- .github/workflows/release-docker-image.yml
- .github/workflows/release-evidence-chain.yml
- .github/workflows/release-linux-distribution.yml
- .github/workflows/release-linux-distro-approval.yml
- .github/workflows/release-mainline-approval.yml
- .github/workflows/release-mainline.yml
- .github/workflows/release-nightly.yml
- .github/workflows/release-promote.yml
- .github/workflows/release-rollback.yml
- .github/workflows/release-windows-distribution.yml
- .github/workflows/release-windows-distro-approval.yml
- .github/workflows/release-winget-approval.yml
- .github/workflows/release-winget.yml
- .github/workflows/release-wordpress-press.yml
- .github/workflows/reusable-benchmark-build-run-report.yml
- .github/workflows/reusable-benchmark-runner.yml
- .github/workflows/reusable-cmake-build.yml
- .github/workflows/reusable-docker-image-platform.yml
- .github/workflows/reusable-docs-db-builder.yml
- .github/workflows/reusable-llm-model-cache.yml
- .github/workflows/reusable-mainline-validation-gates.yml
- .github/workflows/reusable-pr-build-components-gate.yml
- .github/workflows/reusable-rag-phase-gate.yml
- .github/workflows/reusable-release-approval-comment-gate.yml
- .github/workflows/reusable-status-flags-and-issues.yml
- .github/workflows/security-codeql.yml
- .github/workflows/security-consolidated.yml
- .github/workflows/security-dast-zap.yml
- .github/workflows/security-fortify.yml
- .github/workflows/security-fuzzing.yml
- .github/workflows/security-pentest-quarterly.yml
- .github/workflows/test-helm-chart.yml
- .github/workflows/wave-a-gpu-ci-execution.yml
- .github/workflows/wave-a-gpu-phase3-baseline-execution.yml
- .github/workflows/wiki-pr-gate.yml
- .github/workflows/wiki-publish-from-issue.yml
- AI_WIKI_INTEGRATION_PLAYBOOK.md
- BRANCHING_STRATEGY.md
- CHANGELOG.md
- DOCUMENTATION_GOVERNANCE.md
- FUTURE_ENHANCEMENTS.md
- INDEX.md
- RELEASE_STRATEGY.md
- ROADMAP.md
- VERSIONING.md
- ai_context/AI_CONTEXT_NAMESPACE_INDEX.md
- ai_context/API_CONTRACT_TEMPLATES.md
- ai_context/API_MODULE_STATUS_2026_07_18.md
- ai_context/ARCHITECTURE_CLASSIFICATION.md
- ai_context/COPILOT_INSTRUCTIONS.md
- ai_context/DEVELOPER_LLM_WIKI_FRAMEWORK.md
- ai_context/DOCUMENTATION_UPDATE_EXECUTION_SUMMARY_2026_08_09.md
- ai_context/FUNCTION_CLASSIFICATION.md
- ai_context/GOVERNANCE_MODULE_STATUS_2026_07_18.md
- ai_context/GOVERNANCE_PHASE2B_3A_3B_IMPLEMENTATION_REPORT.md
- ai_context/GOVERNANCE_PHASE2_3_IMPLEMENTATION_REPORT.md
- ai_context/INDEX_MODULE_STATUS_2026_08_02.md
- ai_context/INDEX_MODULE_STATUS_2026_08_09.md
- ai_context/ISSUE_5647_CLOSURE_SUMMARY.md
- ai_context/KNOWLEDGE_CONFLICTS.md
- ai_context/KNOWLEDGE_LINT_REPORT.md
- ai_context/MODULES_AND_NAMESPACES.md
- ai_context/MODULE_DOCUMENTATION_REMEDIATION_CHECKLIST.md
- ai_context/OOP_AND_SOC_PRINCIPLES.md
- ai_context/PHASE_1_6_CHECKLIST.md
- ai_context/PHASE_1_6_IMPLEMENTATION_FRAMEWORK.md
- ai_context/README.md
- ai_context/RESEARCH_INTEGRATION_AUDIT_2026_08_09.md
- ai_context/UTILS_MODULE_STATUS_2026_07_18.md
- ai_context/api_contracts/README.md
- ai_context/api_contracts/api.md
- ai_context/api_contracts/auth.md
- ai_context/api_contracts/excerpt_api_contracts.md
- ai_context/api_contracts/index.md
- ai_context/api_contracts/llm.md
- ai_context/api_contracts/storage.md
- ai_context/api_contracts/transaction.md
- ai_context/developer_llm_wiki/AI_METADATA_AND_PROVENANCE.md
- ai_context/developer_llm_wiki/AI_WORKING.md
- ai_context/developer_llm_wiki/ANALYTICS.md
- ai_context/developer_llm_wiki/AQL.md
- ai_context/developer_llm_wiki/DEVELOPER_DOC_REFRESH_CONTRACT.md
- ai_context/developer_llm_wiki/DISTRIBUTED_TENSOR.md
- ai_context/developer_llm_wiki/DOCUMENT.md
- ai_context/developer_llm_wiki/ETHICS_AI.md
- ai_context/developer_llm_wiki/EXCERPT.md
- ai_context/developer_llm_wiki/GEO.md
- ai_context/developer_llm_wiki/GRAPH.md
- ai_context/developer_llm_wiki/IMPORTERS.md
- ai_context/developer_llm_wiki/LLM_L_WIKI.md
- ai_context/developer_llm_wiki/LLM_SKILLS.md
- ai_context/developer_llm_wiki/LLM_STREAMING.md
- ai_context/developer_llm_wiki/LLM_WIKI.md
- ai_context/developer_llm_wiki/MAINTENANCE.md
- ai_context/developer_llm_wiki/METADATA.md
- ai_context/developer_llm_wiki/MODULE_DIRECT_DOXYGEN_CHECK.md
- ai_context/developer_llm_wiki/MODULE_DOXYGEN_BASELINE_SUMMARY.md
- ai_context/developer_llm_wiki/MODULE_DOXYGEN_BATCH_.md
- ai_context/developer_llm_wiki/MODULE_DOXYGEN_COVERAGE_SUMMARY.md
- ai_context/developer_llm_wiki/MODULE_DOXYGEN_SMOKE_SUMMARY.md
- ai_context/developer_llm_wiki/ONNX_CLIP.md
- ai_context/developer_llm_wiki/PROCESS.md
- ai_context/developer_llm_wiki/PROJECTS.md
- ai_context/developer_llm_wiki/PROMPT_ENGINEERING.md
- ai_context/developer_llm_wiki/RETRIEVAL.md
- ai_context/developer_llm_wiki/RETRIEVAL_DIRECT_DOXYGEN_CHECK.md
- ai_context/developer_llm_wiki/SCRAPER.md
- ai_context/developer_llm_wiki/SOLL_IST_GAP_SUMMARY.md
- ai_context/developer_llm_wiki/STABLE_DIFFUSION.md
- ai_context/developer_llm_wiki/STORAGE.md
- ai_context/developer_llm_wiki/TEMPORAL.md
- ai_context/developer_llm_wiki/TENSOR.md
- ai_context/developer_llm_wiki/TENSOR_DREAM_MODE.md
- ai_context/developer_llm_wiki/THEMIS.md
- ai_context/developer_llm_wiki/TOOLBOX.md
- ai_context/developer_llm_wiki/UPDATES.md
- ai_context/developer_llm_wiki/USER_STORAGE_ENCRYPTED.md
- ai_context/developer_llm_wiki/VECTOR_WRITE_VALIDATION.md
- ai_context/developer_llm_wiki/VOICE.md
- ai_context/developer_llm_wiki/module_doxygen_artifacts/temporal/direct_doxygen_coverage.md
- ai_context/developer_llm_wiki/module_doxygen_artifacts/temporal/direct_doxygen_summary.md
- ai_context/legacy_status/STATUS_2026_08_01.md
- ai_context/memory_management_policy.md
- docs/00_DOCUMENTATION_INDEX.md
- docs/API_TRANSPORT_RUNBOOK.md
- docs/ARCHIVED/README.md
- docs/ARCHIVED/ai-working-history/01_WAVE_C_D_NEXT_ACTIONS_2026_09_02.md
- docs/ARCHIVED/ai-working-history/03_WAVE_A_COMPLETION_PLAN_2026_09_02.md
- ... truncated (9500 more)

## Removed

- none

## Changed

- none
