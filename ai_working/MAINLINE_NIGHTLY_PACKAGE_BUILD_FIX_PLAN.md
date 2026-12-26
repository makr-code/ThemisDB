---
Author: "ThemisDB Team"
Created: "2026-12-26"
Last Updated: "2026-12-26"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2; exact model backend not verifiable outside the final response"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Mainline / Nightly / Package Build Fix Plan

## Root Causes

- `build-mainline.yml` contains the unsupported `queue: max` concurrency key;
  push-triggered runs fail before any job is created.
- Modular query owns `docs_assistant_functions.cpp` while the required
  `DocsAssistant` definitions live in `themis_llm`; the resulting GNU static
  archive ordering leaves `themis_demo` with unresolved symbols.
- `release-nightly.yml` skips `check-changes` after a failed scheduled Mainline
  run, allowing the workflow to finish successfully with only skipped jobs.
- `release-devdb-vscode.yml` publishes on every schedule without checking
  whether the extension payload changed.

## Acceptance Criteria

- Mainline uses valid concurrency syntax and preserves separate push and
  protected-run groups.
- The modular LLM core owns both DocsAssistant implementation translation units;
  query does not create a static-library cycle back to LLM.
- A failed scheduled Mainline run makes Nightly fail visibly; successful push
  Mainline completions remain ineligible for Nightly publication.
- DevDB Marketplace publication is skipped when
  `tools/themisdb-devdb-vscode` is unchanged since the last successful publish
  job; manual dry-runs still validate the VSIX.
- Compiler/vcpkg caches and per-platform package artifacts survive later
  validation failures. Package commands are a distinct reusable phase and
  successful package output is always uploaded.
- Documentation setup is centralized in a local Python composite action and the
  daily/weekly work is separated by schedule.
- DevDB build/publish jobs share one lockfile-based setup action while retaining
  separate OIDC and artifact trust boundaries.
- Copilot queue uses immediate events with a two-hour fallback instead of hourly
  polling.
- Focused CMake/workflow contract tests and actionlint pass.

## Validation

- focused Python workflow/CMake contract tests;
- package-phase artifact preservation tests;
- generated workflow outcome policy;
- local actionlint;
- exact reproduction targets are scheduled Mainline Linux AMD64/ARM64 builds.
