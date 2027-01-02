---
Author: "ThemisDB Team"
Created: "2027-01-02"
Last Updated: "2027-01-02"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# CI Fix Plan: Current GitHub Workflow Failures

## Acceptance criteria

- Restore Mainline Linux linkage for `UrlPolicy::isAllowed`.
- Prevent the Windows `themis_storage` link from exceeding the MSVC library-object
  limit without weakening release exports.
- Register all four unregistered canonical benchmark sources.
- Make OCI metadata label generation valid under `jq` on both Docker lanes.
- Ensure SOC 2 Docker evidence builds initialize the pinned `llama.cpp` source.
- Classify Syft first-party client components by ecosystem instead of comparing
  Maven/Rust packages to the C++ vcpkg inventory.
- Install oneTBB in the Windows C++ analysis job when LLM is enabled.
- Provision a scoped audit logger for route authorization fixtures.
- Keep the distributed-knowledge release benchmark free of unrelated runtime
  linkage.
- Keep failed product tests fail-closed and document only verified workflow
  evidence.

## Focused validation

1. Run changed-scope planning for the resulting module/workflow batch.
2. Run focused CMake contract, workflow contract, benchmark audit, Docker
   metadata, and SBOM tests.
3. Build the smallest affected link targets and rerun their focused CTests.
4. Use a draft PR for GitHub job evidence before human merge.
