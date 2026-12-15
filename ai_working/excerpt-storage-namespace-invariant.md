---
Author: "ThemisDB Team"
Created: "2026-12-13"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Excerpt Storage Namespace Invariant Plan

## Scope
- Centralize validation for tenant IDs, logical collection names, and primary keys.
- Cover production entry points in `TransactionManager`, `TenantEntityOperationService`,
  and `TrustedExcerptEntityRepository`.
- Reject reserved namespace aliases and colon-containing collection/key components.
- Keep existing global (`tenant_id.empty`) behavior and no legacy fallback.

## Acceptance
- `tenant:` and `rel:tenant:` cannot be reintroduced as aliases for a tenant namespace.
- Tenant IDs, collection names, and entity primary keys containing `:` are rejected.
- Excerpt collection derivation uses one canonical helper and cannot bypass validation.
- Focused regression tests pass for transaction, policy/service, and Excerpt repository paths.

## Stop conditions
- If source code defines a separate approved namespace contract outside the inspected
  storage/operation files, stop and report it rather than guessing.

## Verification
- `git diff --check` passed.
- Windows MSVC configure completed in
  `F:\CopilotSessionBuilds\ThemisDB\build\excerpt-storage-464976a6` with the
  repository vcpkg toolchain and `THEMIS_AUTO_BOOTSTRAP_DEPS=OFF`.
- The initial strict configure failure was a missing `llama.cpp` submodule; it was
  classified as an unavailable optional dependency and bypassed with
  `THEMIS_ENABLE_LLM=OFF` for the storage-focused build.
- `TenantTransactionNamespaceFocusedTests`: passed (14 tenant namespace tests).
- `test_excerpt_entity_repository_server_FocusedTests`: passed.
- KeySchema test objects compiled, but the unified `themis_tests` executable
  could not be completed within the session because its 3,328-object aggregate
  build exceeded the verification window.
