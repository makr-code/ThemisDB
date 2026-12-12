---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Excerpt HTTP production ingress plan

## Acceptance criteria

- Add dedicated `/api/v1/excerpt/entities*` routes; do not reuse generic `/entities`.
- Authenticate every mutation/read with bearer identity and exact tenant/credential context.
- Reject missing X-Tenant-ID mismatch or unsupported request fields before repository calls.
- Support create, read, replace and idempotency resolution as bounded HTTP operations.
- Map repository outcomes to explicit 4xx/5xx statuses without entity content in error bodies.
- Keep source-rights and evidence ingestion outside this first HTTP slice.
- Add focused HTTP and repository tests for success, mismatch, credential/policy denial,
  idempotency replay/conflict and malformed payload.

## Implementation files

- `include/server/excerpt_entity_api_handler.h`
- `src/server/excerpt_entity_api_handler.cpp`
- `include/server/http_server.h`
- `src/server/http_server.cpp`
- `tests/server/test_excerpt_entity_api_handler.cpp`
- `tests/server/CMakeLists.txt`
- Excerpt server/module documentation and wiki sync.

## Verification

- Build `module_server_test_excerpt_entity_api_handler_focused`.
- Run the new CTest and `test_excerpt_entity_repository_server_FocusedTests`.
- Run `git diff --check`.
- Regenerate/sync the Developer LLM Wiki.
