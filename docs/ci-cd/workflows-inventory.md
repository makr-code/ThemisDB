---
Author: "ThemisDB Contributors"
Created: "2026-02-21"
Last Updated: "2026-12-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# GitHub Actions Workflows Inventory

**Generated:** 2026-12-30 08:08:23

**Total Workflows:** 116

## Table of Contents

1. [Summary Statistics](#summary-statistics)
2. [Workflows by Category](#workflows-by-category)
3. [Detailed Workflow Inventory](#detailed-workflow-inventory)
4. [Common Patterns Analysis](#common-patterns-analysis)
5. [Actions Usage Summary](#actions-usage-summary)

## Summary Statistics

- **Total Workflows:** 116
- **Total Jobs:** 429
- **Unique Actions Used:** 68

### Workflows by Category

- **Branch CI:** 20 workflows
- **Container & Deployment:** 2 workflows
- **Cross-Compilation:** 1 workflows
- **Documentation:** 6 workflows
- **LoRA/LLM:** 2 workflows
- **Other:** 16 workflows
- **Performance & Benchmarking:** 9 workflows
- **Release:** 18 workflows
- **SDK Testing:** 2 workflows
- **Sanitizers:** 1 workflows
- **Scheduled & Manual:** 28 workflows
- **Security & Compliance:** 9 workflows
- **Testing:** 2 workflows

## Workflows by Category

### Branch CI

- **build-mainline.yml** - Build: Mainline
- **maintenance-ai-working.yml** - Maintenance: AI Working Cleanup - LLM Wiki
- **maintenance-architecture-ci.yml** - Maintenance: Architecture CI
- **maintenance-build-issues.yml** - Maintenance: Build Error Issues
- **maintenance-ci-health.yml** - Maintenance: CI Health Dashboard
- **maintenance-compendium-sync.yml** - Maintenance: Compendium Sync
- **maintenance-copilot-roadmap-queue.yml** - Maintenance: Copilot Roadmap Queue
- **maintenance-developer-diaries.yml** - Maintenance: Source Backlogs, Diaries and Issue Preview
- **maintenance-housekeeping.yml** - Maintenance: Housekeeping
- **maintenance-issues.yml** - Maintenance: Issues [GS3 + Security Alerts]
- **maintenance-label-aliases.yml** - Maintenance: Migrate Label Aliases
- **maintenance-labels-canonical.yml** - Maintenance: Canonical Labels
- **maintenance-milestones-canonical.yml** - Maintenance: Canonical Milestones
- **maintenance-pr-failure-diagnosis.yml** - Maintenance: PR Failure Diagnosis [Recommend-Only]
- **maintenance-soll-ist-gap-issues.yml** - Maintenance: Soll-Ist Gap Issues
- **maintenance-workflow-guardrails-observe.yml** - Maintenance: Workflow Guardrails [Observe]
- **reusable-mainline-job-status.yml** - Reusable: Mainline Job Status
- **reusable-mainline-validation-gates.yml** - Reusable: Mainline Validation Gates
- **status-mainline-linux-amd64.yml** - Gate: Mainline Linux AMD64 Build
- **status-mainline-windows-amd64.yml** - Gate: Mainline Windows AMD64 Build

### Container & Deployment

- **reusable-docker-image-platform.yml** - Reusable: Docker Image Platform Build
- **test-helm-chart.yml** - Gate: Helm Chart

### Cross-Compilation

- **status-mainline-linux-arm64.yml** - Gate: Mainline Linux ARM64 Build

### Documentation

- **maintenance-docs-db-build.yml** - Maintenance: Docs-to-ThemisDB Database Build
- **maintenance-docs.yml** - Maintenance: Docs
- **publish-wiki.yml** - Publish: GitHub Wiki
- **reusable-docs-db-builder.yml** - Reusable: Docs-to-ThemisDB Database Builder
- **wiki-pr-gate.yml** - Maintenance: Wiki PR Gate
- **wiki-publish-from-issue.yml** - Publish: Wiki from Issue Approval

### LoRA/LLM

- **build-llama-submodule.yml** - Build: Patched llama.cpp submodule
- **build-ollama-router.yml** - Build: Copilot Ollama Router

### Other

- **gate-pr-file-size.yml** - Gate: PR File Size
- **gate-pr-final-runtime-api.yml** - Reusable: PR Final Runtime API Gate
- **gate-pr-merge-readiness.yml** - Gate: PR Merge Readiness
- **gate-pr-rag-eval.yml** - Gate: PR RAG Evaluation Contract
- **gate-pr-rag-phase10.yml** - Gate: PR RAG Phase 10 (Cost Optimizer)
- **gate-pr-rag-phase7.yml** - Gate: PR RAG Phase 7 (Freshness SLA)
- **gate-pr-rag-phase8.yml** - Gate: PR RAG Phase 8 (Observability SLO)
- **gate-pr-rag-phase9.yml** - Gate: PR RAG Phase 9 (Research Evaluation)
- **gate-pr-rag-version.yml** - Gate: PR RAG Embedding Version Governance
- **gate-pr-version-targeting.yml** - Gate: PR Version Targeting
- **reusable-cmake-build.yml** - Reusable: CMake Build Pipeline
- **reusable-llm-model-cache.yml** - Reusable: LLM Model Cache
- **reusable-pr-build-components-gate.yml** - Reusable: PR Build Components Gate
- **reusable-pr-file-size.yml** - Reusable: PR File Size Policy
- **reusable-rag-phase-gate.yml** - Reusable: RAG Phase Gate
- **reusable-status-flags-and-issues.yml** - Reusable: Status Flags and Issues

### Performance & Benchmarking

- **benchmark-gate.yml** - Benchmark: Wave 4 Smoke (not a performance gate)
- **benchmark-performance-gate.yml** - Benchmark: Expectations Diagnostic (not a performance gate)
- **benchmark-thematic-suites.yml** - Benchmark: Thematic Diagnostics (not a performance gate)
- **build-benchmarks.yml** - Build: Benchmarks
- **build-wave-b-llm-benchmarks.yml** - Build: Wave B LLM Benchmarks
- **gate-pr-benchmark-ctest.yml** - Gate: PR Benchmark CTest Coverage
- **reusable-benchmark-build-run-report.yml** - Reusable: Benchmark Build/Run/Report
- **reusable-benchmark-runner.yml** - Reusable: Benchmark Runner
- **status-mainline-benchmarks.yml** - Gate: Mainline Benchmarks

### Release

- **gate-release-benchmark-validation.yml** - Gate: Release Benchmark Coverage Validation
- **release-build-matrix.yml** - Release: Build Matrix
- **release-changelog.yml** - Release: Changelog
- **release-devdb-vscode.yml** - Release: DevDB VS Code extension
- **release-docker-image.yml** - Release: Docker Image Consumer
- **release-evidence-chain.yml** - Governance: Release Evidence Chain
- **release-linux-distribution.yml** - Release: Linux Distribution Consumer
- **release-mainline-approval.yml** - Release: GitHub Release Approval Gate
- **release-mainline.yml** - Release: Packaging
- **release-nightly.yml** - Release: Nightly
- **release-promote.yml** - Release: Promote (Semi-Automatic)
- **release-publication-approval.yml** - Release: Publication Approval Router
- **release-rollback.yml** - Release: Rollback
- **release-windows-distribution.yml** - Release: Windows Distribution Consumer
- **release-winget.yml** - Release: WinGet Consumer
- **release-wordpress-press.yml** - Release: WordPress Press
- **reusable-release-approval-comment-gate.yml** - Reusable: Release Approval Comment Gate
- **reusable-release-publication-gate.yml** - Reusable: Release Publication Gate

### SDK Testing

- **compliance-governance-gates.yml** - Compliance: Governance Gates
- **gate-pr-doxygen-governance.yml** - Gate: PR Doxygen Governance

### Sanitizers

- **build-sanitizer-nightly.yml** - Build: Sanitizer Nightly

### Scheduled & Manual

- **build-clang-fast.yml** - Build: Clang Fast
- **build-content-regression.yml** - Build: Content Regression [Wave D]
- **build-llm-inference.yml** - Build: LLM Inferencing [TinyLlama + embeddings + RAG + LoRA]
- **build-wave-a-gpu.yml** - Build: Wave A GPU
- **build-wave-b-transaction.yml** - Build: Wave B Transaction
- **build-widget.yml** - Build: WinGet E2E Validation
- **compliance-supply-chain.yml** - Compliance: Supply Chain
- **copilot-setup-steps.yml** - Automation: Copilot Setup Steps
- **coverage-report-nightly.yml** - Maintenance: Nightly Coverage Collection & Baseline Update
- **crda.yml** - Security: Trivy Dependency Scan
- **edition-hyperscaler-ci.yml** - Edition: Hyperscaler [CI]
- **ga-promotion-signoff.yml** - Governance: GA Promotion Sign-Off
- **gate-copilot-regression.yml** - Gate: Copilot Regression
- **gate-distributed-knowledge.yml** - Gate: Module Validation [distributed_knowledge]
- **gate-pr-community-failclosed.yml** - Gate: PR Core [Community Fail-Closed]
- **gate-pr-core.yml** - Gate: PR Core
- **gate-pr-doc-metadata.yml** - Gate: PR Doc Metadata
- **gate-pr-edition-license.yml** - Gate: PR Core [Edition & License]
- **gate-pr-hash-sbom.yml** - Gate: PR Core [Hash & SBOM Integrity]
- **gate-pr-module-doxygen-xml.yml** - Maintenance: Module Doxygen XML
- **gate-pr-plugin-boundary.yml** - Gate: PR Core [Plugin Boundary]
- **gate-pr-primary-doc-structure.yml** - Gate: PR Primary Doc Structure
- **gate-wave-closure.yml** - Gate: Wave Closure Governance
- **gate-workflow-guidelines.yml** - Gate: Workflow Guidelines Compliance
- **msvc.yml** - Security: Microsoft C++ Code Analysis
- **postgres-jdbc-benchbase-smoke.yml** - Build: PostgreSQL JDBC / BenchBase Bounded Smoke
- **wave-a-gpu-ci-execution.yml** - Build: Wave A GPU CI Execution (GPU + CPU Fallback)
- **wave-a-gpu-phase3-baseline-execution.yml** - Build: Wave A GPU Phase 3 Baseline Capture & Measurement

### Security & Compliance

- **gate-pr-rag-security.yml** - Gate: PR RAG Security Guardrails
- **maintenance-source-audit.yml** - Maintenance: Developer Documentation Evidence Audit
- **nightly-governance-audit.yml** - Governance: Nightly Audit Scope
- **security-codeql.yml** - Security: CodeQL
- **security-consolidated.yml** - Security: Consolidated Scans
- **security-dast-zap.yml** - Security: OWASP ZAP DAST
- **security-fortify.yml** - Security: Fortify AST Scan [Scheduled]
- **security-fuzzing.yml** - Security: Fuzzing
- **security-pentest-quarterly.yml** - Security: Quarterly Pentest Cadence

### Testing

- **maintenance-ctest-evidence-monitor.yml** - Maintenance: CTest Evidence Expiry Monitor
- **status-mainline-ctest.yml** - Gate: Mainline CTest

## Detailed Workflow Inventory

### benchmark-gate.yml

**Name:** Benchmark: Wave 4 Smoke (not a performance gate)

**Path:** `.github\workflows\benchmark-gate.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 7 path filters

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `build-wave4-release-gates`: Build and run: Wave 4 smoke (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `run-wave4-release-gates`: Validate: Wave 4 smoke artifact (runs-on: ubuntu-24.04)
  - Timeout: `60` minutes

**Technologies:** CMake, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: benchmark-gate-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (6):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### benchmark-performance-gate.yml

**Name:** Benchmark: Expectations Diagnostic (not a performance gate)

**Path:** `.github\workflows\benchmark-performance-gate.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 2 * * 1

**Jobs (4):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `benchmark-quality-build`: Build: Benchmark Quality Line (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `build-and-run`: Validate: Benchmark Execution (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-benchmark-runner.yml`
- `report`: Validate: Benchmark Report (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-benchmark-gate-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (8):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-benchmark-runner.yml`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### benchmark-thematic-suites.yml

**Name:** Benchmark: Thematic Diagnostics (not a performance gate)

**Path:** `.github\workflows\benchmark-thematic-suites.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 20 * * 0, 5 6 * * 2

**Jobs (4):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `hardware-detection`: Validate: Hardware Detection (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `thematic-suite-daily`: Benchmark: ${{ matrix.suite }} (daily) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-benchmark-build-run-report.yml`
- `thematic-suite-weekly`: Benchmark: ${{ matrix.suite }} (weekly) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-benchmark-build-run-report.yml`

**Permissions:**
- contents: read

**Concurrency:**
- group: benchmark-thematic-suites-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-benchmark-build-run-report.yml`

---

### build-benchmarks.yml

**Name:** Build: Benchmarks

**Path:** `.github\workflows\build-benchmarks.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 3 * * 0

**Jobs (12):**
- `preflight-build-status`: Validate: Preflight Build Status Gate (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `voice-benchmarks`: Benchmark: Voice (${{ matrix.os }}) (runs-on: ${{ matrix.os }})
  - Timeout: `60` minutes
- `critical-module-baselines`: Benchmark: Critical Module Baselines (auth/query/voice) (runs-on: ubuntu-latest)
  - Timeout: `120` minutes
- `wave-a-flow-benchmark-gates`: Benchmark: Wave A Flow Gates (${{ matrix.flow_name }}) (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `wave-a-longrun-evidence`: Benchmark: Wave A Long-Run Evidence (${{ matrix.flow_name }}) (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `gpu-bench-cuda`: Benchmark: GPU (CUDA, ${{ matrix.cuda_arch }}) (runs-on: self-hosted, gpu-cuda)
  - Timeout: `90` minutes
- `gpu-bench-hip`: Benchmark: GPU (HIP/ROCm) (runs-on: self-hosted, gpu-hip)
  - Timeout: `90` minutes
- `gpu-bench-cpu-fallback`: Benchmark: GPU (CPU fallback disabled-stub compile check) (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `nightly-benchmark-sweep`: Benchmark: Nightly Sweep (modules 2-35) (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `wave-d-observability-gates`: Gate: Wave D Observability (Trace, Metrics, Exporter Stress) (runs-on: ubuntu-latest)
  - Timeout: `120` minutes
- `sharding-release-gates`: Gate: Sharding Release-Gate Benchmarks (SRG-01..06) (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `wave-d-soak-tests`: Benchmark: Wave D Soak Tests (12-hour Endurance) (runs-on: ubuntu-latest)
  - Timeout: `720` minutes

**Technologies:** CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-benchmarks-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/bootstrap-build-tracker`
- `./.github/actions/build-telemetry`
- `./.github/actions/check-build-status`
- `actions/cache`
- `actions/checkout`
- `actions/upload-artifact`

---

### build-clang-fast.yml

**Name:** Build: Clang Fast

**Path:** `.github\workflows\build-clang-fast.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community
- Paths: 31 path filters

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `build-clang-fast`: build-clang-fast (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`

**Technologies:** CMake, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-build-clang-fast-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### build-content-regression.yml

**Name:** Build: Content Regression [Wave D]

**Path:** `.github\workflows\build-content-regression.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 30 5 * * 0

**Jobs (3):**
- `content-regression`: Validate: Content Regression (ctest --label-include "content") (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `wave-d-soak`: Benchmark: Wave-D Soak (ctest --label-include "soak" --timeout 600) (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, LoRA/LLM, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: build-content-regression-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`

---

### build-llama-submodule.yml

**Name:** Build: Patched llama.cpp submodule

**Path:** `.github\workflows\build-llama-submodule.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop
- Paths: 9 path filters

**Jobs (1):**
- `patched-training`: patched-training (runs-on: ${{ matrix.os }})
  - Timeout: `30` minutes

**Technologies:** CMake, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: llama-submodule-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/build-telemetry`
- `actions/checkout`
- `actions/upload-artifact`

---

### build-llm-inference.yml

**Name:** Build: LLM Inferencing [TinyLlama + embeddings + RAG + LoRA]

**Path:** `.github\workflows\build-llm-inference.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 3 * * 1

**Jobs (7):**
- `setup-and-download`: Build: Download SHA256-pinned TinyLlama (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-llm-model-cache.yml`
- `build-with-llm-tests`: Build: THEMIS_LLM_INFERENCE_TESTS=ON (runs-on: ubuntu-24.04)
  - Timeout: `90` minutes
- `build-doku-db`: Build: doku.db (documentation knowledge base) (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `run-inference-suite`: Validate: TinyLlama inference, embedding, LoRA, and Wiki integration (runs-on: ubuntu-24.04)
  - Timeout: `30` minutes
- `run-rag-suite`: Validate: CTest llm_rag_doku (RAG-01..07) (runs-on: ubuntu-24.04)
  - Timeout: `30` minutes
- `run-adalora-suite`: Validate: CTest adalora_training (LORA-01..07) (runs-on: ubuntu-24.04)
  - Timeout: `30` minutes
- `report`: Automation: Summary Report (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** CMake, Go, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-llm-inference-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (7):**
- `./.github/actions/build-telemetry`
- `./.github/actions/status-flags-and-issues`
- `actions/cache`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-llm-model-cache.yml`

---

### build-mainline.yml

**Name:** Build: Mainline

**Path:** `.github\workflows\build-mainline.yml`

**Triggers:**
- Events: push, schedule, workflow_dispatch
- Branches: develop
- Paths: 21 path filters
- Schedule: 5 2 * * *

**Jobs (6):**
- `mark-build-pending`: Build: Mark Pending State (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes
- `step2-platform-matrix`: Build: Step 2 · Matrix (Mainline Orchestration) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/release-build-matrix.yml`
- `validation-gates`: Gate: Mainline CTest, Benchmarks, and macOS (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-validation-gates.yml`
- `dispatch-nightly-release`: Release: Dispatch Runtime-Validated Nightly (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes
- `update-nightly-release-evidence`: Release: Append Mainline Evidence (runs-on: ubuntu-24.04)
  - Timeout: `45` minutes
- `update-build-labels`: Build: Update build-status labels (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes

**Technologies:** CMake, Docker, LoRA/LLM, Sanitizers, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-build-mainline-${{ github.event_name == 'push' && 'push' || 'protected' }}-${{ github.ref }}-matrix.mainline
- cancel-in-progress: ${{ github.event_name == 'push' }}

**Actions Used (5):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/github-script`
- `workflow:./.github/workflows/release-build-matrix.yml`
- `workflow:./.github/workflows/reusable-mainline-validation-gates.yml`

---

### build-ollama-router.yml

**Name:** Build: Copilot Ollama Router

**Path:** `.github\workflows\build-ollama-router.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 8 path filters

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `ci`: Build: Compile · Lint · Test (runs-on: ubuntu-latest)
  - Timeout: `360` minutes

**Technologies:** LoRA/LLM, Node.js

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/setup-node`

---

### build-sanitizer-nightly.yml

**Name:** Build: Sanitizer Nightly

**Path:** `.github\workflows\build-sanitizer-nightly.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 20 2 * * *

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `sanitizer-build`: sanitizer-build (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `tsan-build`: tsan-build (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`

**Technologies:** CMake, LoRA/LLM, Python, Sanitizers

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-sanitizer-nightly-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### build-wave-a-gpu.yml

**Name:** Build: Wave A GPU

**Path:** `.github\workflows\build-wave-a-gpu.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 8 * * *

**Jobs (9):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `configure`: Build: CMake Configuration (GPU) (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `compile-tests`: Build: Compile GPU Tests (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `full-gpu-test-suite`: Validate: Full GPU Test Suite (36 tests) (runs-on: ubuntu-latest)
  - Timeout: `45` minutes
- `cuda-audit`: Security: CUDA-Call Audit Verification (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `representative-hardware-baselines`: Benchmark: Representative GPU Hardware Baselines (runs-on: self-hosted, gpu-cuda)
  - Timeout: `90` minutes
- `collect-artifacts`: Automation: Collect GPU Build Artifacts (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `publish-results`: Build: GPU CI Results (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `verify-results`: Validate: GPU Test Results (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: build-wave-a-gpu-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/cache`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`

---

### build-wave-b-llm-benchmarks.yml

**Name:** Build: Wave B LLM Benchmarks

**Path:** `.github\workflows\build-wave-b-llm-benchmarks.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `hardware-detection`: Validate: Hardware Detection (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `benchmark-execution`: Benchmark: (${{ matrix.scenario }}) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-benchmark-build-run-report.yml`

**Technologies:** Go

**Permissions:**
- contents: read

**Concurrency:**
- group: build-wave-b-llm-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-benchmark-build-run-report.yml`

---

### build-wave-b-transaction.yml

**Name:** Build: Wave B Transaction

**Path:** `.github\workflows\build-wave-b-transaction.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 30 4 * * *

**Jobs (10):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `configure`: Build: CMake Configuration (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `compile-tests`: Build: Compile Transaction Tests (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `smoke-tests`: Validate: Transaction Closure Smoke Suite (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `full-transaction-test-suite`: Validate: Registered Transaction Test Suite (runs-on: ubuntu-latest)
  - Timeout: `120` minutes
- `chaos-recovery-evidence`: Validate: Chaos and Recovery Evidence (runs-on: ubuntu-latest)
  - Timeout: `120` minutes
- `phase4-benchmark-baseline`: Benchmark: Phase 4 Baseline (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `collect-artifacts`: Automation: Collect Build Artifacts (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `publish-results`: Build: CI Results (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `check-results`: Gate: Verify Test Results (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** .NET, CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: build-wave-b-transaction-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (7):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/cache`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- `actions/upload-artifact`

---

### build-widget.yml

**Name:** Build: WinGet E2E Validation

**Path:** `.github\workflows\build-widget.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (7):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `download-release-assets`: Release: Download Release Assets (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `generate-checksums`: Build: Generate Checksums (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `generate-manifests`: Build: Generate WinGet Manifests (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `validate-manifests`: Validate: WinGet Manifests (runs-on: windows-latest)
  - Timeout: `15` minutes
- `submit-winget-pr`: Build: WinGet (fork PR) (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `notify`: Automation: Widget Pipeline Summary (runs-on: ubuntu-latest)
  - Timeout: `5` minutes

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: build-widget-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`

---

### compliance-governance-gates.yml

**Name:** Compliance: Governance Gates

**Path:** `.github\workflows\compliance-governance-gates.yml`

**Triggers:**
- Events: push, pull_request_review, issue_comment, schedule, workflow_dispatch
- Branches: develop
- Tags: v*-rc.*
- Paths: 7 path filters
- Schedule: 30 3 * * *, 5 8 * * MON, 5 8 1 1,4,7,10 *
- Types: submitted, created

**Jobs (12):**
- `gate-event-context`: Governance: Gate Event Context (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `maturity-verification`: Validate: Maturity Evidence and Gate Verification (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `module-phase-gate`: Validate: Module Phase Closure (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `merge-gate-enforcer`: Gate: Merge Enforcer (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `rc-validation`: Release: Candidate Validation (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `sbom-hash-verification`: Security: SBOM & Hash Integrity (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `gate-audit-summary`: Compliance: Weekly Gate Audit Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `gate-command-help`: Governance: Gate Command Help (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `doxygen-waiver-commands`: Governance: Doxygen Waiver Commands (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `waiver-expiration-check`: Governance: Waiver Expiration Check (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `wave-gate-automation`: Gate: Wave Automation (ROADMAP checkbox parser) (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `branch-protection-drift`: Governance: Branch Protection Drift Detection (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Go, LoRA/LLM, Python, SBOM/Anchore, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.event_name }}-${{ github.event.pull_request.number || github.event.issue.number || github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### compliance-supply-chain.yml

**Name:** Compliance: Supply Chain

**Path:** `.github\workflows\compliance-supply-chain.yml`

**Triggers:**
- Events: release, schedule, workflow_dispatch
- Schedule: 5 1 * * 6
- Types: published

**Jobs (6):**
- `license-gate`: Compliance: License Policy Gate (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `license-release-assets`: Build: License Release Assets (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `sbom`: Compliance: SBOM Generation & Verification (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `c5-evidence-manifest`: Compliance: C5 Evidence Manifest Packaging (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `dependency-freshness`: Compliance: Dependency Freshness Gate (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `soc2-evidence`: Compliance: SOC 2 Evidence Export (runs-on: ubuntu-latest)
  - Timeout: `60` minutes

**Technologies:** CodeQL, Docker, Go, Python, SBOM/Anchore, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: compliance-${{ github.event.pull_request.number || github.ref }}-${{ github.event_name }}
- cancel-in-progress: False

**Actions Used (11):**
- `./.github/actions/status-flags-and-issues`
- `actions/attest-build-provenance`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`
- `anchore/sbom-action`
- `anchore/sbom-action/download-syft`
- `github/codeql-action/upload-sarif`
- `sigstore/cosign-installer`
- ... and 1 more

---

### copilot-setup-steps.yml

**Name:** Automation: Copilot Setup Steps

**Path:** `.github\workflows\copilot-setup-steps.yml`

**Triggers:**
- Events: workflow_dispatch, pull_request
- Branches: develop, community
- Paths: 1 path filters

**Jobs (1):**
- `copilot-setup-steps`: copilot-setup-steps (runs-on: ubuntu-24.04)
  - Timeout: `45` minutes

**Technologies:** CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: copilot-setup-steps-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (2):**
- `actions/cache`
- `actions/checkout`

---

### coverage-report-nightly.yml

**Name:** Maintenance: Nightly Coverage Collection & Baseline Update

**Path:** `.github\workflows\coverage-report-nightly.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 10 * * *

**Jobs (1):**
- `coverage-collection`: Collect Coverage & Update Baseline (runs-on: ubuntu-latest)
  - Timeout: `120` minutes

**Technologies:** CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: coverage-report-nightly-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `actions/cache`
- `actions/checkout`
- `actions/github-script`
- `actions/upload-artifact`

---

### crda.yml

**Name:** Security: Trivy Dependency Scan

**Path:** `.github\workflows\crda.yml`

**Triggers:**
- Events: workflow_call, workflow_dispatch, pull_request, schedule
- Branches: develop
- Paths: 15 path filters
- Schedule: 35 6 * * 1
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `crda-scan`: Scan project vulnerabilities with CRDA (runs-on: ubuntu-latest)
  - Timeout: `60` minutes

**Technologies:** CodeQL, Docker, Go, Rust, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: crda-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `github/codeql-action/upload-sarif`

---

### edition-hyperscaler-ci.yml

**Name:** Edition: Hyperscaler [CI]

**Path:** `.github\workflows\edition-hyperscaler-ci.yml`

**Triggers:**
- Events: workflow_dispatch, push
- Branches: hyperscaler
- Paths: 37 path filters

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `hyperscaler-build`: hyperscaler-build (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`

**Technologies:** CMake, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### ga-promotion-signoff.yml

**Name:** Governance: GA Promotion Sign-Off

**Path:** `.github\workflows\ga-promotion-signoff.yml`

**Triggers:**
- Events: pull_request, pull_request_review, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 7 path filters
- Types: opened, synchronize, reopened, ready_for_review, submitted

**Jobs (2):**
- `request-validation`: Governance: GA Sign-Off Request Validation (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `finalize-signoff`: Governance: GA Sign-Off Finalize (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ga-promotion-signoff-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-copilot-regression.yml

**Name:** Gate: Copilot Regression

**Path:** `.github\workflows\gate-copilot-regression.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: community, develop
- Paths: 18 path filters

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `copilot-regression-guard`: Gate: Copilot regression guard (build + pattern checks) (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `gate-feedback`: Gate: Feedback (label + comment on failure) (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (5):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-distributed-knowledge.yml

**Name:** Gate: Module Validation [distributed_knowledge]

**Path:** `.github\workflows\gate-distributed-knowledge.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop
- Paths: 36 path filters

**Jobs (5):**
- `build-distributed-knowledge`: Build: Producer (distributed_knowledge) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `validate-unit-tests`: Validate: Unit Tests Consumer (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `validate-benchmarks`: Benchmark: Consumer (runs-on: ubuntu-latest)
  - Timeout: `25` minutes
- `verify-gap-closure`: Validate: Gap Closure Pattern (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `gate-feedback`: Gate: Feedback (label + comment on failure) (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-gate-distributed-knowledge-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (6):**
- `./.github/actions/build-telemetry`
- `./.github/actions/setup-cpp-build`
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/download-artifact`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### gate-pr-benchmark-ctest.yml

**Name:** Gate: PR Benchmark CTest Coverage

**Path:** `.github\workflows\gate-pr-benchmark-ctest.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 16 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (3):**
- `benchmark-ctest-coverage`: Gate: Benchmark CTest Coverage ≥95% (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `gate-feedback`: Gate: PR Feedback (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: benchmark-ctest-gate-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`

---

### gate-pr-community-failclosed.yml

**Name:** Gate: PR Core [Community Fail-Closed]

**Path:** `.github\workflows\gate-pr-community-failclosed.yml`

**Triggers:**
- Events: workflow_call, push, workflow_dispatch
- Branches: community, minimal
- Paths: 27 path filters

**Jobs (3):**
- `community-fail-closed-validation`: Gate: Community Fail-Closed Validation (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake

**Permissions:**
- contents: read

**Concurrency:**
- group: community-fail-closed-${{ github.workflow }}-${{ github.event_name }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/post-failure-comment`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### gate-pr-core.yml

**Name:** Gate: PR Core

**Path:** `.github\workflows\gate-pr-core.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 56 path filters
- Types: opened, edited, synchronize, reopened

**Jobs (14):**
- `preflight-ci-policy`: Validate: CI Policy + Workflow Lint (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `community-pipeline-policy`: Validate: Community Pipeline Policy (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `high-exception-record`: Validate: High Exception Record Guard (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `private-plugin-boundary`: Validate: Private Plugin Boundary Guard (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `build-components-gate`: Gate: PR Build Components Orchestrator (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-pr-build-components-gate.yml`
- `reproducible-builds`: Validate: Reproducible Build Metadata (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `scanner-delta-report`: Validate: Scanner Delta Report (runs-on: ubuntu-latest)
  - Timeout: `25` minutes
- `submodule-commit-pins`: Validate: Submodule Commit-Pin Gate (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `workflow-boundary-guard`: Validate: Workflow Boundary Guard (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `scoped-checkout-validation`: Validate: Private Plugin Checkout Boundary (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `manifest-edition-gates`: Validate: Plugin Manifest Edition & License Policy (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `private-credential-scan`: Validate: Private Credential Exposure (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `secret-scan`: Validate: Secret Scanning (TruffleHog) (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `gates-summary`: Validate: PR Gates Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Docker, Go, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-pr-gates-matrix.${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: ${{ github.event_name == 'pull_request' }}

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-pr-build-components-gate.yml`

---

### gate-pr-doc-metadata.yml

**Name:** Gate: PR Doc Metadata

**Path:** `.github\workflows\gate-pr-doc-metadata.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 34 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (1):**
- `doc-metadata-gate`: Gate: Docs Metadata (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: doc-metadata-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-pr-doxygen-governance.yml

**Name:** Gate: PR Doxygen Governance

**Path:** `.github\workflows\gate-pr-doxygen-governance.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 21 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `doxygen-governance`: Gate: Doxygen Governance (runs-on: ubuntu-latest)
  - Timeout: `25` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: doxygen-governance-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-pr-edition-license.yml

**Name:** Gate: PR Core [Edition & License]

**Path:** `.github\workflows\gate-pr-edition-license.yml`

**Triggers:**
- Events: workflow_call, push, workflow_dispatch
- Branches: develop
- Paths: 29 path filters

**Jobs (3):**
- `edition-license-validation`: Validate: Edition & License Validation (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake

**Permissions:**
- contents: read

**Concurrency:**
- group: edition-license-${{ github.workflow }}-${{ github.event_name }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/post-failure-comment`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### gate-pr-file-size.yml

**Name:** Gate: PR File Size

**Path:** `.github\workflows\gate-pr-file-size.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (3):**
- `file-size-policy`: Gate: Canonical PR File Size Policy (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-pr-file-size.yml`
- `gate-feedback`: Gate: File Size Feedback (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes
- `gate-summary`: Gate: File Size Summary (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: gate-pr-file-size-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-pr-file-size.yml`

---

### gate-pr-final-runtime-api.yml

**Name:** Reusable: PR Final Runtime API Gate

**Path:** `.github\workflows\gate-pr-final-runtime-api.yml`

**Triggers:**
- Events: workflow_call

**Jobs (3):**
- `llm-docsdb-inference-gate`: Validate: TinyLlama + docs.db Inference Gate (runs-on: ubuntu-24.04)
  - Timeout: `90` minutes
- `final-runtime-api-gate`: Validate: Final Runtime API Gate (runs-on: ubuntu-latest)
  - Timeout: `45` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Docker, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: gate-pr-final-runtime-api-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/cache`
- `actions/checkout`
- `actions/upload-artifact`

---

### gate-pr-hash-sbom.yml

**Name:** Gate: PR Core [Hash & SBOM Integrity]

**Path:** `.github\workflows\gate-pr-hash-sbom.yml`

**Triggers:**
- Events: workflow_call, push, workflow_dispatch
- Branches: develop
- Paths: 5 path filters

**Jobs (3):**
- `hash-sbom-validation`: Security: Hash & SBOM Integrity Validation (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake, Go, SBOM/Anchore, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: hash-sbom-${{ github.workflow }}-${{ github.event_name }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/post-failure-comment`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### gate-pr-merge-readiness.yml

**Name:** Gate: PR Merge Readiness

**Path:** `.github\workflows\gate-pr-merge-readiness.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 44 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (6):**
- `call-community-failclosed`: Gate: Community Fail-Closed (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/gate-pr-community-failclosed.yml`
- `call-edition-license`: Gate: Edition & License (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/gate-pr-edition-license.yml`
- `call-hash-sbom`: Gate: Hash & SBOM Integrity (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/gate-pr-hash-sbom.yml`
- `call-plugin-boundary`: Gate: Plugin Boundary (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/gate-pr-plugin-boundary.yml`
- `call-final-runtime-api`: Gate: Final Runtime API (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/gate-pr-final-runtime-api.yml`
- `merge-readiness`: Validate: Merge Readiness (runs-on: ubuntu-latest)
  - Timeout: `5` minutes

**Technologies:** CMake, SBOM/Anchore, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: gate-pr-merge-readiness-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (8):**
- `./.github/actions/post-failure-comment`
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `workflow:./.github/workflows/gate-pr-community-failclosed.yml`
- `workflow:./.github/workflows/gate-pr-edition-license.yml`
- `workflow:./.github/workflows/gate-pr-final-runtime-api.yml`
- `workflow:./.github/workflows/gate-pr-hash-sbom.yml`
- `workflow:./.github/workflows/gate-pr-plugin-boundary.yml`

---

### gate-pr-module-doxygen-xml.yml

**Name:** Maintenance: Module Doxygen XML

**Path:** `.github\workflows\gate-pr-module-doxygen-xml.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 9 * * 1

**Jobs (2):**
- `module-doxygen-xml`: Build: Module Doxygen XML Artifacts (runs-on: ubuntu-latest)
  - Timeout: `35` minutes
- `gate-feedback`: Gate: Feedback (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: module-doxygen-xml-${{ github.ref_name || github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-pr-plugin-boundary.yml

**Name:** Gate: PR Core [Plugin Boundary]

**Path:** `.github\workflows\gate-pr-plugin-boundary.yml`

**Triggers:**
- Events: workflow_call, push, workflow_dispatch
- Branches: develop
- Paths: 25 path filters

**Jobs (3):**
- `private-plugin-boundary-check`: Gate: Private Plugin Boundary Enforcement (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake

**Permissions:**
- contents: read

**Concurrency:**
- group: private-plugin-boundary-${{ github.workflow }}-${{ github.event_name }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/post-failure-comment`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### gate-pr-primary-doc-structure.yml

**Name:** Gate: PR Primary Doc Structure

**Path:** `.github\workflows\gate-pr-primary-doc-structure.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 5 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `primary-doc-structure-gate`: Gate: Primary Doc Structure (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `gate-feedback`: Gate: Feedback (label + comment on failure) (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: primary-doc-structure-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### gate-pr-rag-eval.yml

**Name:** Gate: PR RAG Evaluation Contract

**Path:** `.github\workflows\gate-pr-rag-eval.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 5 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (5):**
- `eval_contract_validation`: Validate: RAG Eval Contract v1 (runs-on: ubuntu-22.04)
  - Timeout: `30` minutes
- `release_critical_rag_tests`: Build: release_critical RAG Tests (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `gate_status`: Validate: Gate Status Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake, Go, Python, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-eval-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `actions/checkout`
- `actions/github-script`
- `workflow:./.github/workflows/reusable-cmake-build.yml`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### gate-pr-rag-phase10.yml

**Name:** Gate: PR RAG Phase 10 (Cost Optimizer)

**Path:** `.github\workflows\gate-pr-rag-phase10.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 11 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `phase10_validation`: phase10_validation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-rag-phase-gate.yml`
- `wrapper_summary`: Validate: Wrapper Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-phase10-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`

---

### gate-pr-rag-phase7.yml

**Name:** Gate: PR RAG Phase 7 (Freshness SLA)

**Path:** `.github\workflows\gate-pr-rag-phase7.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 14 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (4):**
- `phase7_validation`: phase7_validation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-rag-phase-gate.yml`
- `phase7_tests`: Validate: Phase 7 Tests (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `gate_status`: Validate: Gate Status Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes
- `wrapper_summary`: Validate: Wrapper Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-phase7-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (2):**
- `workflow:./.github/workflows/reusable-cmake-build.yml`
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`

---

### gate-pr-rag-phase8.yml

**Name:** Gate: PR RAG Phase 8 (Observability SLO)

**Path:** `.github\workflows\gate-pr-rag-phase8.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 11 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `phase8_validation`: phase8_validation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-rag-phase-gate.yml`
- `wrapper_summary`: Validate: Wrapper Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-phase8-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`

---

### gate-pr-rag-phase9.yml

**Name:** Gate: PR RAG Phase 9 (Research Evaluation)

**Path:** `.github\workflows\gate-pr-rag-phase9.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 11 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (2):**
- `phase9_validation`: phase9_validation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-rag-phase-gate.yml`
- `wrapper_summary`: Validate: Wrapper Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-phase9-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`

---

### gate-pr-rag-security.yml

**Name:** Gate: PR RAG Security Guardrails

**Path:** `.github\workflows\gate-pr-rag-security.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 7 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (5):**
- `security_guardrails_validation`: Gate: RAG Security Guardrails (runs-on: ubuntu-22.04)
  - Timeout: `30` minutes
- `isolation_tests`: Gate: Tenant Isolation & Policy Enforcement (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `gate_status`: Validate: Gate Status Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes
- `apply-release-critical-label`: Gate: Apply release_critical Label (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-security-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### gate-pr-rag-version.yml

**Name:** Gate: PR RAG Embedding Version Governance

**Path:** `.github\workflows\gate-pr-rag-version.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 10 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (5):**
- `version_governance_validation`: Gate: Embedding Version Governance (runs-on: ubuntu-22.04)
  - Timeout: `30` minutes
- `reindex_decision_tests`: Gate: Reindex Decision Logic (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `gate_status`: Validate: Gate Status Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes
- `apply-release-critical-label`: Gate: Apply release_critical Label (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-version-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### gate-pr-version-targeting.yml

**Name:** Gate: PR Version Targeting

**Path:** `.github\workflows\gate-pr-version-targeting.yml`

**Triggers:**
- Events: pull_request
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 5 path filters
- Types: opened, edited, synchronize, reopened, ready_for_review

**Jobs (3):**
- `validate-target-version`: Validate: PR Version Targeting (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `gate-feedback`: Gate: Feedback (label + comment on failure) (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Go, Node.js, Python

**Permissions:**
- pull-requests: read
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`

---

### gate-release-benchmark-validation.yml

**Name:** Gate: Release Benchmark Coverage Validation

**Path:** `.github\workflows\gate-release-benchmark-validation.yml`

**Triggers:**
- Events: push, schedule, workflow_dispatch
- Branches: release/**
- Tags: v*, enterprise-v*, hyperscaler-v*, military-v*, minimal-v*
- Schedule: 2 4 * * *

**Jobs (3):**
- `audit_benchmarks`: Audit: Benchmark Coverage by Module (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `release_gate_decision`: Gate: Release Readiness Decision (runs-on: ubuntu-24.04)
  - Timeout: `60` minutes
- `gate_summary`: Summary: Release Benchmark Gate (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: release-benchmark-gate-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/github-script`
- `actions/upload-artifact`

---

### gate-wave-closure.yml

**Name:** Gate: Wave Closure Governance

**Path:** `.github\workflows\gate-wave-closure.yml`

**Triggers:**
- Events: workflow_dispatch, pull_request
- Branches: develop
- Paths: 5 path filters

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `validate-wave-closure-packages`: Validate: Wave A→D closure packages (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `gate-feedback`: Gate: Feedback (label + comment on failure) (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: gate-wave-closure-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/upload-artifact`

---

### gate-workflow-guidelines.yml

**Name:** Gate: Workflow Guidelines Compliance

**Path:** `.github\workflows\gate-workflow-guidelines.yml`

**Triggers:**
- Events: pull_request, schedule, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 5 path filters
- Schedule: 30 10 * * 1

**Jobs (1):**
- `validate-workflow-guidelines`: Validate: Workflow Guidelines Compliance Check (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CodeQL, Docker, Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: gate-workflow-guidelines-${{ github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`

---

### maintenance-ai-working.yml

**Name:** Maintenance: AI Working Cleanup - LLM Wiki

**Path:** `.github\workflows\maintenance-ai-working.yml`

**Triggers:**
- Events: schedule, push, workflow_dispatch
- Branches: develop, community
- Paths: 4 path filters
- Schedule: 30 9 * * 1

**Jobs (2):**
- `ai-working-compact`: Maintenance: AI Working Compaction & Archive (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `llm-wiki-sync`: Build: Developer LLM Wiki Sync (runs-on: ubuntu-latest)
  - Timeout: `20` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-ai-working-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-architecture-ci.yml

**Name:** Maintenance: Architecture CI

**Path:** `.github\workflows\maintenance-architecture-ci.yml`

**Triggers:**
- Events: schedule, workflow_dispatch, push
- Branches: develop
- Paths: 5 path filters
- Schedule: 30 6 * * 1

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `generate-architecture`: Maintenance: Generate Architecture Model (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `publish-architecture`: Maintenance: Publish Architecture Update (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: architecture-ci-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-build-issues.yml

**Name:** Maintenance: Build Error Issues

**Path:** `.github\workflows\maintenance-build-issues.yml`

**Triggers:**
- Events: workflow_run, schedule, workflow_dispatch
- Schedule: 5 9 * * MON-FRI
- Types: completed

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `aggregate-build-errors`: Maintenance: Aggregate & Create Build Error Issues (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Docker, LoRA/LLM, Node.js, Python, Sanitizers

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-maintenance-build-issues
- cancel-in-progress: False

**Actions Used (8):**
- `./.github/actions/notify-chronic-errors`
- `./.github/actions/publish-error-dashboard`
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-node`
- `actions/upload-artifact`

---

### maintenance-ci-health.yml

**Name:** Maintenance: CI Health Dashboard

**Path:** `.github\workflows\maintenance-ci-health.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 6 * * 0

**Jobs (3):**
- `ci-health-dashboard`: Maintenance: CI Health Dashboard (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `update-chronic-issue`: Maintenance: Update CI health issue (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-maintenance-ci-health-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/upload-artifact`

---

### maintenance-compendium-sync.yml

**Name:** Maintenance: Compendium Sync

**Path:** `.github\workflows\maintenance-compendium-sync.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 30 12 * * 1

**Jobs (4):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `drift-scan`: Maintenance: Compendium Drift Scan (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `open-tracker-issue`: Maintenance: Open / Update Tracker Issue (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `no-drift-close-issue`: Maintenance: Close Tracker Issue (no drift) (runs-on: ubuntu-latest)
  - Timeout: `5` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-compendium-sync-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-copilot-roadmap-queue.yml

**Name:** Maintenance: Copilot Roadmap Queue

**Path:** `.github\workflows\maintenance-copilot-roadmap-queue.yml`

**Triggers:**
- Events: schedule, push, workflow_run, workflow_dispatch
- Branches: develop
- Schedule: 0 */2 * * *
- Types: completed

**Jobs (1):**
- `queue`: Route: One Copilot Roadmap Issue (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** CodeQL, Python, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: copilot-roadmap-queue
- cancel-in-progress: True

**Actions Used (2):**
- `actions/checkout`
- `actions/upload-artifact`

---

### maintenance-ctest-evidence-monitor.yml

**Name:** Maintenance: CTest Evidence Expiry Monitor

**Path:** `.github\workflows\maintenance-ctest-evidence-monitor.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 12 * * *

**Jobs (1):**
- `inspect-latest-develop-evidence`: Validate: Latest develop CTest evidence retention (runs-on: ubuntu-24.04)
  - Timeout: `60` minutes

**Permissions:**
- actions: read
- contents: read

**Concurrency:**
- group: ctest-evidence-expiry-monitor
- cancel-in-progress: False

---

### maintenance-developer-diaries.yml

**Name:** Maintenance: Source Backlogs, Diaries and Issue Preview

**Path:** `.github\workflows\maintenance-developer-diaries.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 15 3 * * 2, 15 3 * * 0,1,3,4,5,6

**Jobs (7):**
- `scan`: Analyze: Module Task Sources (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `copilot-summary`: Analyze: Optional Copilot Issue Proposals (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `render`: Build: Source-backed Diary Preview (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `issue-preview`: Preview: Issue Matches and Proposals (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `issue-sync`: Sync: Explicitly Enabled Issues (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `documentation-pr`: Publish: Review-only Source Backlog Draft PR (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Node.js, Python, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-developer-diaries-develop
- cancel-in-progress: False

**Actions Used (7):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/create-github-app-token`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`
- `peter-evans/create-pull-request`

---

### maintenance-docs-db-build.yml

**Name:** Maintenance: Docs-to-ThemisDB Database Build

**Path:** `.github\workflows\maintenance-docs-db-build.yml`

**Triggers:**
- Events: push, schedule, workflow_dispatch
- Branches: develop, community
- Paths: 6 path filters
- Schedule: 5 15 * * 0

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `build-docs-db`: Build: Docs DB: docs/ → ThemisDB (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-docs-db-builder.yml`

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-docs-db-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-docs-db-builder.yml`

---

### maintenance-docs.yml

**Name:** Maintenance: Docs

**Path:** `.github\workflows\maintenance-docs.yml`

**Triggers:**
- Events: push, schedule, workflow_dispatch
- Branches: develop, community
- Paths: 30 path filters
- Schedule: 5 7 * * *, 10 5 * * 1

**Jobs (12):**
- `ai-context-sync`: Validate: AI Context lint and sync (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `developer-llm-wiki`: Validate: Developer LLM Wiki sync (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `code-maturity`: Validate: Code Maturity Analysis (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `code-maturity-commit`: Build: Commit Code Maturity Artifacts (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `docs-orphan-check`: Validate: docs/de + docs/en Orphan Check (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `root-docs-hygiene`: Validate: Repo root markdown hygiene (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `src-docs-alignment`: Validate: src/include ↔ docs/de Alignment (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `docs-audit-issue-seed`: Validate: Docs audit issue seeding (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `roadmap-status-drift`: Validate: ROADMAP [~] status drift (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `docs-reconciliation`: Validate: Docs issue/PR reconciliation (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `ai-working-hygiene`: Validate: ai_working + ai_context Hygiene (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `doxygen-api-extraction`: Build: Doxygen XML → API Reference wiki pages (runs-on: ubuntu-latest)
  - Timeout: `20` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-docs-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/setup-ci-python`
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/upload-artifact`

---

### maintenance-housekeeping.yml

**Name:** Maintenance: Housekeeping

**Path:** `.github\workflows\maintenance-housekeeping.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 5 * * 1

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `recommend-closures`: Maintenance: Recommend Issue Closures (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Node.js

**Concurrency:**
- group: maintenance-housekeeping-${{ github.event_name }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: ${{ github.event_name == 'pull_request' }}

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`

---

### maintenance-issues.yml

**Name:** Maintenance: Issues [GS3 + Security Alerts]

**Path:** `.github\workflows\maintenance-issues.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 4 * * 2, 5 4 * * 4

**Jobs (3):**
- `gs3-gap-triage`: Maintenance: GS3 Gap Triage (runs-on: ubuntu-latest)
  - Timeout: `35` minutes
- `security-alert-triage`: Security: Alert SLA Triage (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `doxygen-header-update`: Maintenance: Doxygen Header Update (GS3-driven) (runs-on: ubuntu-latest)
  - Timeout: `40` minutes

**Technologies:** LoRA/LLM, Python

**Permissions:**
- contents: read
- actions: read
- security-events: read

**Concurrency:**
- group: ci-maintenance-issues-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-label-aliases.yml

**Name:** Maintenance: Migrate Label Aliases

**Path:** `.github\workflows\maintenance-label-aliases.yml`

**Triggers:**
- Events: workflow_dispatch, schedule
- Schedule: 35 5 * * 1

**Jobs (1):**
- `migrate`: Canonical: Migrate duplicate labels (runs-on: ubuntu-24.04)
  - Timeout: `20` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: label-alias-migration
- cancel-in-progress: False

**Actions Used (2):**
- `actions/checkout`
- `actions/setup-python`

---

### maintenance-labels-canonical.yml

**Name:** Maintenance: Canonical Labels

**Path:** `.github\workflows\maintenance-labels-canonical.yml`

**Triggers:**
- Events: schedule, push, workflow_dispatch
- Branches: develop
- Paths: 3 path filters
- Schedule: 5 5 * * 1

**Jobs (1):**
- `sync`: Canonical: Sync and report labels (runs-on: ubuntu-24.04)
  - Timeout: `10` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: canonical-labels
- cancel-in-progress: False

**Actions Used (2):**
- `actions/checkout`
- `actions/setup-python`

---

### maintenance-milestones-canonical.yml

**Name:** Maintenance: Canonical Milestones

**Path:** `.github\workflows\maintenance-milestones-canonical.yml`

**Triggers:**
- Events: schedule, push, workflow_dispatch
- Branches: develop
- Paths: 3 path filters
- Schedule: 20 5 * * 1

**Jobs (1):**
- `sync`: Canonical: Sync milestones (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** Python, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: canonical-milestones
- cancel-in-progress: False

**Actions Used (2):**
- `actions/checkout`
- `actions/setup-python`

---

### maintenance-pr-failure-diagnosis.yml

**Name:** Maintenance: PR Failure Diagnosis [Recommend-Only]

**Path:** `.github\workflows\maintenance-pr-failure-diagnosis.yml`

**Triggers:**
- Events: workflow_run, workflow_dispatch
- Types: completed

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `diagnose-pr-failure`: Maintenance: PR Failure Diagnosebericht (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Go, Rust

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-maintenance-pr-failure-diagnosis-${{ github.event.workflow_run.id || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`

---

### maintenance-soll-ist-gap-issues.yml

**Name:** Maintenance: Soll-Ist Gap Issues

**Path:** `.github\workflows\maintenance-soll-ist-gap-issues.yml`

**Triggers:**
- Events: workflow_dispatch, schedule
- Schedule: 30 2 * * 1

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `soll_ist_sync`: soll_ist_sync (runs-on: ubuntu-latest)
  - Timeout: `20` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: maintenance-soll-ist-gap-${{ github.ref_name || github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-source-audit.yml

**Name:** Maintenance: Developer Documentation Evidence Audit

**Path:** `.github\workflows\maintenance-source-audit.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 10 * * 1

**Jobs (3):**
- `scan`: Validate: Source Implementation Audit (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `dispatch`: Maintenance: Dispatch Copilot Developer Docs Task (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `run-summary`: Validate: Source Audit Workflow Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read
- actions: read
- issues: read
- pull-requests: read

**Concurrency:**
- group: maintenance-source-audit-${{ inputs.target_branch || 'develop' }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/setup-python`
- `actions/upload-artifact`

---

### maintenance-workflow-guardrails-observe.yml

**Name:** Maintenance: Workflow Guardrails [Observe]

**Path:** `.github\workflows\maintenance-workflow-guardrails-observe.yml`

**Triggers:**
- Events: pull_request, schedule, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 1 path filters
- Schedule: 15 4 * * 1

**Jobs (2):**
- `workflow-guardrails`: Maintenance: Workflow Guardrails Observe (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Docker, Node.js, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ci-maintenance-workflow-guardrails-observe-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`

---

### msvc.yml

**Name:** Security: Microsoft C++ Code Analysis

**Path:** `.github\workflows\msvc.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 24 20 * * 5

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `analyze`: Analyze (runs-on: windows-latest)
  - Timeout: `360` minutes

**Technologies:** CMake, CodeQL, LoRA/LLM, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: msvc-analysis-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (7):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/cache/restore`
- `actions/cache/save`
- `actions/checkout`
- `github/codeql-action/upload-sarif`
- `microsoft/msvc-code-analysis-action`

---

### nightly-governance-audit.yml

**Name:** Governance: Nightly Audit Scope

**Path:** `.github\workflows\nightly-governance-audit.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 30 7 * * *

**Jobs (1):**
- `governance-audit`: Audit governance docs and release evidence (runs-on: ubuntu-latest)
  - Timeout: `25` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: nightly-governance-audit-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### postgres-jdbc-benchbase-smoke.yml

**Name:** Build: PostgreSQL JDBC / BenchBase Bounded Smoke

**Path:** `.github\workflows\postgres-jdbc-benchbase-smoke.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `bounded-smoke`: Bounded JDBC and YCSB smoke (not compatibility evidence) (runs-on: self-hosted, Windows)
  - Timeout: `30` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: postgres-jdbc-benchbase-smoke
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`

---

### publish-wiki.yml

**Name:** Publish: GitHub Wiki

**Path:** `.github\workflows\publish-wiki.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 1 * * *

**Jobs (1):**
- `publish-wiki`: Publish: Validate and publish wiki (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: publish-wiki-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### release-build-matrix.yml

**Name:** Release: Build Matrix

**Path:** `.github\workflows\release-build-matrix.yml`

**Triggers:**
- Events: workflow_call

**Jobs (7):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `linux-release`: Build: Linux Release (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `windows-release`: Build: Windows Release (runs-on: windows-latest)
  - Timeout: `180` minutes
- `prepare-release-matrix`: Build: Prepare Release Build Matrix (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `windows-dependencies`: Prepare: Windows Release Dependencies (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `release-platform-matrix`: Build: ${{ matrix.summary_title }} (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `runtime-artifact-gate`: Validate: Packaged Runtime (${{ matrix.id }}) (runs-on: ${{ matrix.runs_on }})
  - Timeout: `30` minutes

**Technologies:** CMake, Docker, LoRA/LLM, Node.js, Python, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-release-matrix-${{ github.workflow }}-${{ github.ref_name || github.ref }}-${{ inputs.build_matrix }}-${{ inputs.os }}-${{ inputs.architecture }}
- cancel-in-progress: False

**Actions Used (7):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### release-changelog.yml

**Name:** Release: Changelog

**Path:** `.github\workflows\release-changelog.yml`

**Triggers:**
- Events: workflow_dispatch, workflow_call

**Jobs (2):**
- `update`: Release: Update CHANGELOG.md (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `backfill`: Release: Changelog Backfill (runs-on: ubuntu-latest)
  - Timeout: `180` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: changelog-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### release-devdb-vscode.yml

**Name:** Release: DevDB VS Code extension

**Path:** `.github\workflows\release-devdb-vscode.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 6 * * *

**Jobs (2):**
- `build`: build (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `publish`: publish (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Node.js, Python

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: devdb-vscode-marketplace-nightly
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/setup-devdb-vsix`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`

---

### release-docker-image.yml

**Name:** Release: Docker Image Consumer

**Path:** `.github\workflows\release-docker-image.yml`

**Triggers:**
- Events: workflow_call, workflow_dispatch

**Jobs (8):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `mark-release-pending`: Release: Mark Docker Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `prepare-release-context`: Release: Prepare Docker Context (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `build-platforms`: Build: Docker Platform Images (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-docker-image-platform.yml`
- `publication-gate`: Authorize: Docker Registry Publication (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-publication-gate.yml`
- `create-release-tag`: Release: Create Missing Tag (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `merge-image-manifest`: Publish: Docker Multi-Arch Manifest (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `finalize-release-status`: Release: Finalize Docker Status (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Docker, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: docker-image-${{ github.workflow }}-${{ github.ref_type || 'ref' }}-${{ github.ref_name || github.sha }}-${{ inputs.registry || github.event.inputs.registry || 'ghcr.io' }}-${{ inputs.push_to_registry || github.event.inputs.push_to_registry || 'false' }}-${{ inputs.dry_run || github.event.inputs.dry_run || 'false' }}
- cancel-in-progress: False

**Actions Used (11):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/attest-build-provenance`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- `actions/upload-artifact`
- `docker/login-action`
- `sigstore/cosign-installer`
- `workflow:./.github/workflows/reusable-docker-image-platform.yml`
- ... and 1 more

---

### release-evidence-chain.yml

**Name:** Governance: Release Evidence Chain

**Path:** `.github\workflows\release-evidence-chain.yml`

**Triggers:**
- Events: workflow_run, workflow_dispatch
- Types: completed

**Jobs (1):**
- `capture-evidence`: Capture release/deploy evidence (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** Docker, Go, Python, SBOM/Anchore

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: release-evidence-chain-${{ github.event.workflow_run.id || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### release-linux-distribution.yml

**Name:** Release: Linux Distribution Consumer

**Path:** `.github\workflows\release-linux-distribution.yml`

**Triggers:**
- Events: workflow_call, workflow_dispatch

**Jobs (8):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `mark-release-pending`: Release: Mark Linux Distro Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `detect-release`: Release: Detect Context (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `download-assets`: Release: Download Assets (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `prepare-linux-distro-bundle`: Build: Prepare Linux Distro Bundle (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `publication-gate`: Authorize: Linux Distro Publication (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-publication-gate.yml`
- `publish-linux-distro-bundle`: Publish: Linux Distro Bundle (semi-automated) (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize Linux Distro Status (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Python

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: release-linux-distribution-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-release-publication-gate.yml`

---

### release-mainline-approval.yml

**Name:** Release: GitHub Release Approval Gate

**Path:** `.github\workflows\release-mainline-approval.yml`

**Triggers:**
- Events: issue_comment
- Types: created

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `release_publish_from_issue`: Publish: GitHub Release on Approval Comment (runs-on: ubuntu-24.04)
  - Timeout: `10` minutes

**Technologies:** Docker

**Permissions:**
- contents: read

**Concurrency:**
- group: release-publish-${{ github.event.issue.number }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`

---

### release-mainline.yml

**Name:** Release: Packaging

**Path:** `.github\workflows\release-mainline.yml`

**Triggers:**
- Events: workflow_dispatch, workflow_call

**Jobs (12):**
- `mark-release-pending`: Release: Mark Pending State (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes
- `preflight-release-policy`: Validate: Preflight Release Policy (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `build-matrix`: build-matrix (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/release-build-matrix.yml`
- `package`: Build: Package Release Artifacts (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `validate-release-manifest`: Validate: Release Manifest (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `ci-widget`: Automation: Trigger CI Widget Workflow (dry-run, non-blocking) (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `publish-community`: Publish: Community Release (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `publish-private`: Publish: ${{ github.event_name == 'workflow_dispatch' && inputs.edition || 'private' }} Release (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize Status (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `run-summary`: Validate: Release Run Summary (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes
- `changelog`: Release: Update Changelog (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/release-changelog.yml`
- `llm-inference-gate`: Gate: LLM Inference (optional) (runs-on: ubuntu-24.04)
  - Timeout: `90` minutes

**Technologies:** CMake, Docker, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read
- actions: read
- pull-requests: read

**Concurrency:**
- group: ci-release-matrix.${{ github.ref_name || github.ref }}-${{ inputs.scope_profile || 'standard' }}-${{ inputs.scope_profile == 'custom' && inputs.build_matrix || 'preset' }}-${{ inputs.scope_profile == 'custom' && inputs.os || 'preset' }}-${{ inputs.scope_profile == 'custom' && inputs.architecture || 'preset' }}
- cancel-in-progress: False

**Actions Used (14):**
- `./.github/actions/bootstrap-build-tracker`
- `./.github/actions/build-telemetry`
- `./.github/actions/check-build-status`
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/attest-build-provenance`
- `actions/cache`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- ... and 4 more

---

### release-nightly.yml

**Name:** Release: Nightly

**Path:** `.github\workflows\release-nightly.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (13):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `mark-release-pending`: Release: Mark Nightly Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `check-changes`: Validate: Changes Since Last Nightly (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `set-release-type`: Release: Set Type to Nightly (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `build-matrix`: Build: Nightly (Matrix) (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/release-build-matrix.yml`
- `reuse-mainline-packages`: Reuse: Validated Mainline Packages (runs-on: ubuntu-24.04)
  - Timeout: `20` minutes
- `generate-metadata`: Release: Generate Build Metadata (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `publish-release`: Publish: GitHub Release (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `track-downstream`: Release: Track Downstream Approvals (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `publish-docker`: Validate: Nightly Docker Runtime (${{ matrix.arch }}) (runs-on: ${{ matrix.runner }})
  - Timeout: `240` minutes
- `publish-docker-manifest`: Publish: Validated Nightly Docker Manifests (runs-on: ubuntu-24.04)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize Nightly Status (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `notify`: Automation: Notify Build Completion (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Docker, Go, LoRA/LLM, Python, Rust

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-release-nightly-develop
- cancel-in-progress: False

**Actions Used (11):**
- `./.github/actions/generate-build-metadata`
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- `actions/upload-artifact`
- `docker/build-push-action`
- `docker/login-action`
- `docker/setup-buildx-action`
- ... and 1 more

---

### release-promote.yml

**Name:** Release: Promote (Semi-Automatic)

**Path:** `.github\workflows\release-promote.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, release/**
- Paths: 5 path filters
- Types: labeled, unlabeled, opened, synchronize

**Jobs (6):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `extract-release-context`: Release: Extract Context (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `bump-version`: Release: Bump Version and RELEASE_TYPE (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `update-changelog`: Release: Update CHANGELOG (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `create-release-pr`: Release: Create PR (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `notify`: Automation: Notify Release Promotion (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ci-release-promote-${{ github.ref }}
- cancel-in-progress: ${{ github.event_name == 'pull_request' }}

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `peter-evans/create-pull-request`

---

### release-publication-approval.yml

**Name:** Release: Publication Approval Router

**Path:** `.github\workflows\release-publication-approval.yml`

**Triggers:**
- Events: issue_comment
- Types: created

**Jobs (5):**
- `docker-publish`: Authorize: Docker Publication (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-approval-comment-gate.yml`
- `winget-publish`: Authorize: WinGet Submission (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-approval-comment-gate.yml`
- `linux-distro-publish`: Authorize: Linux Distribution (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-approval-comment-gate.yml`
- `windows-distro-publish`: Authorize: Windows Distribution (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-approval-comment-gate.yml`
- `summary`: Validate: Publication Approval Summary (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes

**Technologies:** Docker

**Permissions:**
- contents: read

**Concurrency:**
- group: release-publication-approval-${{ github.event.issue.number }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `workflow:./.github/workflows/reusable-release-approval-comment-gate.yml`

---

### release-rollback.yml

**Name:** Release: Rollback

**Path:** `.github\workflows\release-rollback.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (7):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `validate-rollback`: Validate: Rollback Request (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `delete-github-release`: Release: Delete GitHub Release (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `delete-docker-tags`: Release: Plan Docker Tag Cleanup (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `revert-version`: Release: Plan Version Revert (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `create-rollback-pr`: Release: Create Rollback PR (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `notify-rollback`: Automation: Notify Rollback (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Docker

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: release-rollback-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `peter-evans/create-pull-request`

---

### release-windows-distribution.yml

**Name:** Release: Windows Distribution Consumer

**Path:** `.github\workflows\release-windows-distribution.yml`

**Triggers:**
- Events: workflow_call, workflow_dispatch

**Jobs (8):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `mark-release-pending`: Release: Mark Windows Distro Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `detect-release`: Release: Detect Context (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `download-assets`: Release: Download Windows Assets (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `prepare-windows-distro-bundle`: Build: Prepare Windows Distro Bundle (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `publication-gate`: Authorize: Windows Distro Publication (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-publication-gate.yml`
- `publish-windows-distro-bundle`: Publish: Windows Distro Bundle (semi-automated) (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize Windows Distro Status (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** Python

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: release-windows-distribution-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-release-publication-gate.yml`

---

### release-winget.yml

**Name:** Release: WinGet Consumer

**Path:** `.github\workflows\release-winget.yml`

**Triggers:**
- Events: workflow_call, workflow_dispatch

**Jobs (11):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `mark-release-pending`: Release: Mark WinGet Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `detect-release`: Release: Detect Type (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `download-artifacts`: Release: Download Artifacts (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `generate-checksums`: Validate: Checksums for Windows Binaries (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `generate-manifests`: Build: Generate WinGet Manifests (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `validate-manifests`: Validate: WinGet Manifests (runs-on: windows-latest)
  - Timeout: `180` minutes
- `publication-gate`: Authorize: WinGet Submission (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-release-publication-gate.yml`
- `create-fork-pr`: Publish: Create PR to WinGet Community Repository (runs-on: windows-latest)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize WinGet Status (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `notify`: Automation: Notify WinGet Submission (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** LoRA/LLM, Python, SBOM/Anchore

**Permissions:**
- contents: read
- packages: read
- actions: read

**Concurrency:**
- group: release-winget-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-release-publication-gate.yml`

---

### release-wordpress-press.yml

**Name:** Release: WordPress Press

**Path:** `.github\workflows\release-wordpress-press.yml`

**Triggers:**
- Events: release, workflow_dispatch
- Types: published

**Jobs (3):**
- `mark-release-pending`: Release: Mark WordPress Status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes
- `wordpress-press`: Publish: WordPress Press Post (runs-on: ubuntu-latest)
  - Timeout: `180` minutes
- `finalize-release-status`: Release: Finalize WordPress Status (runs-on: ubuntu-latest)
  - Timeout: `10` minutes

**Technologies:** Go, Java, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: release-wordpress-press-${{ github.ref_name || github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/github-script`
- `actions/upload-artifact`

---

### reusable-benchmark-build-run-report.yml

**Name:** Reusable: Benchmark Build/Run/Report

**Path:** `.github\workflows\reusable-benchmark-build-run-report.yml`

**Triggers:**
- Events: workflow_call

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `benchmark-pipeline`: Benchmark Pipeline: ${{ inputs.scenario_label }} / ${{ inputs.benchmark_suite }} (runs-on: ubuntu-latest)
  - Timeout: `${{ inputs.timeout_minutes }}` minutes

**Technologies:** CMake, Go, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`

---

### reusable-benchmark-runner.yml

**Name:** Reusable: Benchmark Runner

**Path:** `.github\workflows\reusable-benchmark-runner.yml`

**Triggers:**
- Events: workflow_call

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `run-benchmarks`: Validate: Benchmark Execution (runs-on: ${{ inputs.runs_on }})
  - Timeout: `${{ inputs.timeout_minutes }}` minutes

**Technologies:** CMake, Go, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `mozilla-actions/sccache-action`

---

### reusable-cmake-build.yml

**Name:** Reusable: CMake Build Pipeline

**Path:** `.github\workflows\reusable-cmake-build.yml`

**Triggers:**
- Events: workflow_call

**Jobs (1):**
- `build`: Reusable: ${{ inputs.summary_title }} (runs-on: ${{ inputs.runs_on }})
  - Timeout: `${{ fromJSON(inputs.timeout_minutes) }}` minutes

**Technologies:** CMake, LoRA/LLM, Python, vcpkg

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref_name || github.ref }}-${{ inputs.runs_on }}-${{ inputs.summary_title }}
- cancel-in-progress: False

**Actions Used (10):**
- `./.ci-cache-tools/.github/actions/build-telemetry`
- `./.github/actions/build-telemetry`
- `actions/cache`
- `actions/cache/restore`
- `actions/cache/save`
- `actions/checkout`
- `actions/download-artifact`
- `actions/upload-artifact`
- `ilammy/msvc-dev-cmd`
- `mozilla-actions/sccache-action`

---

### reusable-docker-image-platform.yml

**Name:** Reusable: Docker Image Platform Build

**Path:** `.github\workflows\reusable-docker-image-platform.yml`

**Triggers:**
- Events: workflow_call

**Jobs (3):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `prepare-llm-model-cache`: prepare-llm-model-cache (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-llm-model-cache.yml`
- `build`: Build: Docker ${{ inputs.platform }} (runs-on: ${{ inputs.platform == 'linux/arm64' && 'ubuntu-24.04-arm' || 'ubuntu-24.04' }})
  - Timeout: `180` minutes

**Technologies:** CMake, Docker, Go, LoRA/LLM, Python, SBOM/Anchore, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: docker-platform-${{ github.workflow }}-${{ github.ref }}-${{ inputs.platform }}
- cancel-in-progress: False

**Actions Used (9):**
- `./.ci-cache-tools/.github/actions/build-telemetry`
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `docker/build-push-action`
- `docker/login-action`
- `docker/setup-buildx-action`
- `workflow:./.github/workflows/reusable-llm-model-cache.yml`

---

### reusable-docs-db-builder.yml

**Name:** Reusable: Docs-to-ThemisDB Database Builder

**Path:** `.github\workflows\reusable-docs-db-builder.yml`

**Triggers:**
- Events: workflow_call

**Jobs (1):**
- `build-db`: Build: ${{ inputs.output_name }} (${{ inputs.input_dir }}) (runs-on: ubuntu-latest)
  - Timeout: `60` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `actions/cache`
- `actions/checkout`
- `actions/setup-python`
- `actions/upload-artifact`

---

### reusable-llm-model-cache.yml

**Name:** Reusable: LLM Model Cache

**Path:** `.github\workflows\reusable-llm-model-cache.yml`

**Triggers:**
- Events: workflow_call

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `prepare`: Prepare: LLM model cache (runs-on: ubuntu-latest)
  - Timeout: `20` minutes

**Technologies:** LoRA/LLM

**Permissions:**
- contents: read

**Concurrency:**
- group: llm-model-cache-${{ github.workflow }}-${{ github.ref }}-${{ inputs.llm_model }}-${{ inputs.cache_key_suffix }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/write-run-summary`
- `actions/cache`
- `actions/cache/save`
- `actions/checkout`
- `actions/upload-artifact`

---

### reusable-mainline-job-status.yml

**Name:** Reusable: Mainline Job Status

**Path:** `.github\workflows\reusable-mainline-job-status.yml`

**Triggers:**
- Events: workflow_call

**Jobs (1):**
- `project`: Gate: ${{ inputs.summary }} (runs-on: ubuntu-24.04)
  - Timeout: `10` minutes

**Technologies:** Python

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-job-status-${{ github.event.workflow_run.id }}-${{ inputs.summary }}
- cancel-in-progress: False

**Actions Used (1):**
- `actions/checkout`

---

### reusable-mainline-validation-gates.yml

**Name:** Reusable: Mainline Validation Gates

**Path:** `.github\workflows\reusable-mainline-validation-gates.yml`

**Triggers:**
- Events: workflow_call

**Jobs (5):**
- `linux-ctest`: Gate: Mainline Linux CTest (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `windows-ctest`: Gate: Mainline Windows CTest (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `benchmarks`: Gate: Mainline Benchmarks (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-benchmark-runner.yml`
- `macos-kqueue`: Gate: Mainline macOS kqueue Tests (runs-on: macos-latest)
  - Timeout: `45` minutes
- `gate-summary`: Validate: Mainline Gate Summary (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, LoRA/LLM, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: mainline-validation-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `actions/checkout`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-benchmark-runner.yml`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### reusable-pr-build-components-gate.yml

**Name:** Reusable: PR Build Components Gate

**Path:** `.github\workflows\reusable-pr-build-components-gate.yml`

**Triggers:**
- Events: workflow_call

**Jobs (5):**
- `server-authorization-inventory`: Validate: Server Authorization Transport Inventory (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes
- `release-critical-tests`: Validate: Release-Critical Test Suite (runs-on: ubuntu-24.04)
  - Timeout: `120` minutes
- `build-components-summary`: Validate: Build Components Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** CMake, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: pr-build-components-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/build-telemetry`
- `./.github/actions/setup-cpp-build`
- `actions/checkout`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### reusable-pr-file-size.yml

**Name:** Reusable: PR File Size Policy

**Path:** `.github\workflows\reusable-pr-file-size.yml`

**Triggers:**
- Events: workflow_call

**Jobs (1):**
- `validate-file-size`: Validate: Added or Enlarged File Size (runs-on: ubuntu-24.04)
  - Timeout: `5` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: reusable-pr-file-size-${{ inputs.base_ref }}-${{ inputs.head_ref }}
- cancel-in-progress: True

**Actions Used (1):**
- `actions/checkout`

---

### reusable-rag-phase-gate.yml

**Name:** Reusable: RAG Phase Gate

**Path:** `.github\workflows\reusable-rag-phase-gate.yml`

**Triggers:**
- Events: workflow_call

**Jobs (4):**
- `phase_validation`: Validate: ${{ inputs.phase_title }} (runs-on: ubuntu-22.04)
  - Timeout: `${{ fromJSON(inputs.timeout_minutes) }}` minutes
- `gate_status`: Validate: Gate Status Summary (runs-on: ubuntu-22.04)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`
- `human-loop-resolution`: Validate: Human-in-the-loop Resolution Labels (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: rag-phase-gate-${{ inputs.phase_id }}-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `actions/checkout`
- `actions/github-script`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### reusable-release-approval-comment-gate.yml

**Name:** Reusable: Release Approval Comment Gate

**Path:** `.github\workflows\reusable-release-approval-comment-gate.yml`

**Triggers:**
- Events: workflow_call

**Jobs (4):**
- `pre-validation`: Validate: Maintainer and Command (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `approval-gate`: Publish: Approved Release Dispatch (runs-on: ubuntu-latest)
  - Timeout: `60` minutes
- `summary`: Validate: Approval Gate Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `human-loop-escalation`: Validate: Human-in-the-loop Escalation (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-status-flags-and-issues.yml`

**Permissions:**
- contents: read

**Concurrency:**
- group: release-approval-gate-${{ github.event.issue.number || github.ref }}
- cancel-in-progress: False

**Actions Used (2):**
- `actions/github-script`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

---

### reusable-release-publication-gate.yml

**Name:** Reusable: Release Publication Gate

**Path:** `.github\workflows\reusable-release-publication-gate.yml`

**Triggers:**
- Events: workflow_call

**Jobs (1):**
- `approve`: Authorize: ${{ inputs.subject }} (runs-on: ubuntu-24.04)
  - Timeout: `60` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: release-publication-gate-${{ inputs.environment_name }}-${{ inputs.version }}
- cancel-in-progress: False

---

### reusable-status-flags-and-issues.yml

**Name:** Reusable: Status Flags and Issues

**Path:** `.github\workflows\reusable-status-flags-and-issues.yml`

**Triggers:**
- Events: workflow_call

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `status`: status (runs-on: ubuntu-latest)
  - Timeout: `5` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}-${{ inputs.operation }}-${{ inputs.issue-number || inputs.issue-marker || inputs.issue-title || 'unscoped' }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/status-flags-and-issues`
- `./.github/actions/write-run-summary`
- `actions/checkout`

---

### security-codeql.yml

**Name:** Security: CodeQL

**Path:** `.github\workflows\security-codeql.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 12 * * 0

**Jobs (6):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `detect-default-setup`: Security: Detect CodeQL setup mode (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `analyze`: Security: Analyze (c-cpp) (runs-on: ubuntu-latest)
  - Timeout: `120` minutes
- `analyze-csharp`: Security: Analyze (csharp) (runs-on: windows-latest)
  - Timeout: `60` minutes
- `analyze-rust`: Security: Analyze (rust) (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `codeql-gate`: Security: CodeQL Gate (runs-on: ubuntu-latest)
  - Timeout: `360` minutes

**Technologies:** .NET, CMake, CodeQL, Go, LoRA/LLM, Python, Rust

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (8):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/setup-dotnet`
- `actions/upload-artifact`
- `github/codeql-action/analyze`
- `github/codeql-action/autobuild`
- `github/codeql-action/init`

---

### security-consolidated.yml

**Name:** Security: Consolidated Scans

**Path:** `.github\workflows\security-consolidated.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 21 11 * * 1, 5 13 * * 0

**Jobs (4):**
- `trivy`: Security: Trivy Vulnerability Scan (runs-on: ubuntu-latest)
  - Timeout: `30` minutes
- `gitleaks`: Security: Gitleaks Secret Scan (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `kubesec`: Security: Kubesec — Kubernetes Manifest Scan (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CodeQL, Docker, Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: security-consolidated-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (5):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `controlplaneio/kubesec-action`
- `github/codeql-action/upload-sarif`

---

### security-dast-zap.yml

**Name:** Security: OWASP ZAP DAST

**Path:** `.github\workflows\security-dast-zap.yml`

**Triggers:**
- Events: schedule, workflow_dispatch, workflow_call
- Schedule: 5 14 * * 0

**Jobs (5):**
- `validate-inputs`: Validate: ZAP Scan Inputs (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `zap-baseline`: Security: ZAP Baseline Scan (passive) (runs-on: ubuntu-latest)
  - Timeout: `75` minutes
- `run-summary`: Workflow run summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `zap-api-scan`: Security: ZAP API Scan (OpenAPI-driven) (runs-on: ubuntu-latest)
  - Timeout: `90` minutes
- `zap-full-scan`: Security: ZAP Full Scan (active attack — manual only) (runs-on: ubuntu-latest)
  - Timeout: `150` minutes

**Technologies:** CodeQL, Docker, Go, LoRA/LLM, OWASP ZAP, Python, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: security-dast-zap-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (8):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`
- `docker/setup-buildx-action`
- `github/codeql-action/upload-sarif`
- `zaproxy/action-api-scan`
- `zaproxy/action-baseline`
- `zaproxy/action-full-scan`

---

### security-fortify.yml

**Name:** Security: Fortify AST Scan [Scheduled]

**Path:** `.github\workflows\security-fortify.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 16 20 * * 1

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `Fortify-AST-Scan`: Fortify-AST-Scan (runs-on: ubuntu-24.04)
  - Timeout: `360` minutes

**Permissions:**
- actions: read
- contents: read

**Concurrency:**
- group: ${{ github.workflow }}-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `fortify/github-action`

---

### security-fuzzing.yml

**Name:** Security: Fuzzing

**Path:** `.github\workflows\security-fuzzing.yml`

**Triggers:**
- Events: pull_request, schedule, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 38 path filters
- Schedule: 5 0 * * 0

**Jobs (4):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `parser-smoke`: parser-smoke (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`
- `pr-fuzz`: Validate: PR AFL++ Parser Fuzz (runs-on: ubuntu-24.04)
  - Timeout: `45` minutes
- `afl-fuzz`: afl-fuzz (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-cmake-build.yml`

**Technologies:** CMake, Fuzzing, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: security-fuzzing-${{ github.ref }}
- cancel-in-progress: ${{ github.event_name == 'pull_request' }}

**Actions Used (7):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/cache/restore`
- `actions/cache/save`
- `actions/checkout`
- `actions/upload-artifact`
- `workflow:./.github/workflows/reusable-cmake-build.yml`

---

### security-pentest-quarterly.yml

**Name:** Security: Quarterly Pentest Cadence

**Path:** `.github\workflows\security-pentest-quarterly.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 5 18 28 3 *, 5 18 27 6 *, 5 18 26 9 *, 5 18 20 12 *

**Jobs (2):**
- `pentest-readiness`: Security: Quarterly Pentest Readiness (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Permissions:**
- contents: read

**Concurrency:**
- group: security-pentest-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (2):**
- `./.github/actions/write-run-summary`
- `actions/checkout`

---

### status-mainline-benchmarks.yml

**Name:** Gate: Mainline Benchmarks

**Path:** `.github\workflows\status-mainline-benchmarks.yml`

**Triggers:**
- Events: workflow_run
- Branches: develop
- Types: completed

**Jobs (1):**
- `status`: status (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-job-status.yml`

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-status-benchmarks-${{ github.event.workflow_run.id }}
- cancel-in-progress: False

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`

---

### status-mainline-ctest.yml

**Name:** Gate: Mainline CTest

**Path:** `.github\workflows\status-mainline-ctest.yml`

**Triggers:**
- Events: workflow_run
- Branches: develop
- Types: completed

**Jobs (1):**
- `status`: status (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-job-status.yml`

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-status-ctest-${{ github.event.workflow_run.id }}
- cancel-in-progress: False

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`

---

### status-mainline-linux-amd64.yml

**Name:** Gate: Mainline Linux AMD64 Build

**Path:** `.github\workflows\status-mainline-linux-amd64.yml`

**Triggers:**
- Events: workflow_run
- Branches: develop
- Types: completed

**Jobs (1):**
- `status`: status (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-job-status.yml`

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-status-linux-amd64-${{ github.event.workflow_run.id }}
- cancel-in-progress: False

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`

---

### status-mainline-linux-arm64.yml

**Name:** Gate: Mainline Linux ARM64 Build

**Path:** `.github\workflows\status-mainline-linux-arm64.yml`

**Triggers:**
- Events: workflow_run
- Branches: develop
- Types: completed

**Jobs (1):**
- `status`: status (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-job-status.yml`

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-status-linux-arm64-${{ github.event.workflow_run.id }}
- cancel-in-progress: False

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`

---

### status-mainline-windows-amd64.yml

**Name:** Gate: Mainline Windows AMD64 Build

**Path:** `.github\workflows\status-mainline-windows-amd64.yml`

**Triggers:**
- Events: workflow_run
- Branches: develop
- Types: completed

**Jobs (1):**
- `status`: status (runs-on: N/A)
  - Reusable workflow: `./.github/workflows/reusable-mainline-job-status.yml`

**Permissions:**
- contents: read
- actions: read

**Concurrency:**
- group: mainline-status-windows-amd64-${{ github.event.workflow_run.id }}
- cancel-in-progress: False

**Actions Used (1):**
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`

---

### test-helm-chart.yml

**Name:** Gate: Helm Chart

**Path:** `.github\workflows\test-helm-chart.yml`

**Triggers:**
- Events: pull_request, workflow_dispatch
- Branches: develop, community, enterprise, hyperscaler, military, minimal
- Paths: 25 path filters
- Types: opened, synchronize, reopened, ready_for_review

**Jobs (4):**
- `detect-changes`: Detect Config and Helm Changes (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `config-version-integrity`: Gate: Config and Package Version Integrity (runs-on: ubuntu-latest)
  - Timeout: `10` minutes
- `helm-chart`: Gate: Helm Chart Lint, Render, and Kind Smoke (runs-on: ubuntu-latest)
  - Timeout: `20` minutes
- `gate-feedback`: Gate: Config and Helm Failure Feedback (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, Helm, Java, Python, Ruby, Rust, vcpkg

**Permissions:**
- contents: read

**Concurrency:**
- group: helm-chart-${{ github.event.pull_request.number || github.ref }}
- cancel-in-progress: True

**Actions Used (6):**
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`
- `azure/setup-helm`
- `helm/kind-action`

---

### wave-a-gpu-ci-execution.yml

**Name:** Build: Wave A GPU CI Execution (GPU + CPU Fallback)

**Path:** `.github\workflows\wave-a-gpu-ci-execution.yml`

**Triggers:**
- Events: schedule, workflow_dispatch
- Schedule: 15 8 * * *

**Jobs (6):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `phase1-health-check`: Validate: Phase 1 - Health Check & GPU/CPU Detection (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase2-build-gpu-module`: Build: Phase 2 - Build GPU Module (CUDA optional) (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase3-test-execution`: Validate: Phase 3 - Wave A GPU Test Execution (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase4-baseline-validation`: Validate: Phase 4 - Baseline Validation (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase5-summary`: Automation: Phase 5 - Wave A CI Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, LoRA/LLM, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: wave-a-gpu-ci-exec-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/build-telemetry`
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/upload-artifact`

---

### wave-a-gpu-phase3-baseline-execution.yml

**Name:** Build: Wave A GPU Phase 3 Baseline Capture & Measurement

**Path:** `.github\workflows\wave-a-gpu-phase3-baseline-execution.yml`

**Triggers:**
- Events: workflow_dispatch

**Jobs (6):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `phase3-setup`: Benchmark: Phase 3 Setup & Infrastructure Validation (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase3-gpu-measurement`: Benchmark: Phase 3 GPU Measurement (runs-on: ubuntu-latest)
  - Timeout: `45` minutes
- `phase3-cpu-measurement`: Benchmark: Phase 3 CPU Fallback Measurement (runs-on: ubuntu-latest)
  - Timeout: `45` minutes
- `phase3-consolidate`: Automation: Phase 3 Consolidate & Generate Evidence (runs-on: ubuntu-latest)
  - Timeout: `360` minutes
- `phase3-report`: Automation: Phase 3 Completion Report (runs-on: ubuntu-latest)
  - Timeout: `15` minutes

**Technologies:** CMake, Go, Python

**Permissions:**
- contents: read

**Concurrency:**
- group: wave-a-gpu-phase3-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (6):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/download-artifact`
- `actions/github-script`
- `actions/setup-python`
- `actions/upload-artifact`

---

### wiki-pr-gate.yml

**Name:** Maintenance: Wiki PR Gate

**Path:** `.github\workflows\wiki-pr-gate.yml`

**Triggers:**
- Events: workflow_run, workflow_dispatch
- Types: completed

**Jobs (1):**
- `wiki_pr_gate`: Validate: Wiki Human Review PR (runs-on: ubuntu-24.04)
  - Timeout: `20` minutes

**Technologies:** Python

**Permissions:**
- contents: read

**Concurrency:**
- group: wiki-pr-gate-${{ github.ref }}
- cancel-in-progress: False

**Actions Used (3):**
- `./.github/actions/status-flags-and-issues`
- `actions/checkout`
- `actions/setup-python`

---

### wiki-publish-from-issue.yml

**Name:** Publish: Wiki from Issue Approval

**Path:** `.github\workflows\wiki-publish-from-issue.yml`

**Triggers:**
- Events: issue_comment
- Types: created, edited

**Jobs (2):**
- `run-summary`: Validate: Run Summary (runs-on: ubuntu-latest)
  - Timeout: `15` minutes
- `wiki_publish_from_issue`: Publish: Wiki on approval comment (runs-on: ubuntu-24.04)
  - Timeout: `15` minutes

**Technologies:** Python, Rust

**Permissions:**
- contents: read

**Concurrency:**
- group: wiki-publish-${{ github.event.issue.number }}
- cancel-in-progress: False

**Actions Used (4):**
- `./.github/actions/write-run-summary`
- `actions/checkout`
- `actions/github-script`
- `actions/setup-python`

---

## Common Patterns Analysis

### Most Used Actions

- `actions/checkout`: used in 104 workflows
- `actions/upload-artifact`: used in 65 workflows
- `./.github/actions/write-run-summary`: used in 59 workflows
- `actions/setup-python`: used in 33 workflows
- `actions/github-script`: used in 33 workflows
- `./.github/actions/status-flags-and-issues`: used in 28 workflows
- `actions/download-artifact`: used in 22 workflows
- `./.github/actions/build-telemetry`: used in 21 workflows
- `workflow:./.github/workflows/reusable-cmake-build.yml`: used in 13 workflows
- `actions/cache`: used in 11 workflows
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`: used in 8 workflows
- `github/codeql-action/upload-sarif`: used in 5 workflows
- `./.github/actions/post-failure-comment`: used in 5 workflows
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`: used in 5 workflows
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`: used in 4 workflows

### Technology Distribution

- Python: 75 workflows
- CMake: 44 workflows
- Go: 38 workflows
- LoRA/LLM: 36 workflows
- vcpkg: 27 workflows
- Docker: 19 workflows
- Rust: 11 workflows
- Node.js: 8 workflows
- CodeQL: 8 workflows
- SBOM/Anchore: 7 workflows
- Sanitizers: 3 workflows
- .NET: 2 workflows
- Java: 2 workflows
- OWASP ZAP: 1 workflows
- Fuzzing: 1 workflows
- Helm: 1 workflows
- Ruby: 1 workflows

### Runner Distribution

- ubuntu-latest: 273 jobs
- ubuntu-24.04: 55 jobs
- ubuntu-22.04: 13 jobs
- windows-latest: 6 jobs
- self-hosted: 4 jobs
- ${{ matrix.os }}: 2 jobs
- gpu-cuda: 2 jobs
- ${{ inputs.runs_on }}: 2 jobs
- gpu-hip: 1 jobs
- Windows: 1 jobs
- ${{ matrix.runs_on }}: 1 jobs
- ${{ matrix.runner }}: 1 jobs
- ${{ inputs.platform == 'linux/arm64' && 'ubuntu-24.04-arm' || 'ubuntu-24.04' }}: 1 jobs
- macos-latest: 1 jobs

## Actions Usage Summary

**Total Unique Actions:** 68

- GitHub Official Actions: 12
- Third-Party Actions: 35
- Reusable Workflows: 21

### GitHub Official Actions

- `actions/attest-build-provenance`
- `actions/cache`
- `actions/cache/restore`
- `actions/cache/save`
- `actions/checkout`
- `actions/create-github-app-token`
- `actions/download-artifact`
- `actions/github-script`
- `actions/setup-dotnet`
- `actions/setup-node`
- `actions/setup-python`
- `actions/upload-artifact`

### Reusable Workflows

- `workflow:./.github/workflows/gate-pr-community-failclosed.yml`
- `workflow:./.github/workflows/gate-pr-edition-license.yml`
- `workflow:./.github/workflows/gate-pr-final-runtime-api.yml`
- `workflow:./.github/workflows/gate-pr-hash-sbom.yml`
- `workflow:./.github/workflows/gate-pr-plugin-boundary.yml`
- `workflow:./.github/workflows/release-build-matrix.yml`
- `workflow:./.github/workflows/release-changelog.yml`
- `workflow:./.github/workflows/reusable-benchmark-build-run-report.yml`
- `workflow:./.github/workflows/reusable-benchmark-runner.yml`
- `workflow:./.github/workflows/reusable-cmake-build.yml`
- `workflow:./.github/workflows/reusable-docker-image-platform.yml`
- `workflow:./.github/workflows/reusable-docs-db-builder.yml`
- `workflow:./.github/workflows/reusable-llm-model-cache.yml`
- `workflow:./.github/workflows/reusable-mainline-job-status.yml`
- `workflow:./.github/workflows/reusable-mainline-validation-gates.yml`
- `workflow:./.github/workflows/reusable-pr-build-components-gate.yml`
- `workflow:./.github/workflows/reusable-pr-file-size.yml`
- `workflow:./.github/workflows/reusable-rag-phase-gate.yml`
- `workflow:./.github/workflows/reusable-release-approval-comment-gate.yml`
- `workflow:./.github/workflows/reusable-release-publication-gate.yml`
- `workflow:./.github/workflows/reusable-status-flags-and-issues.yml`

