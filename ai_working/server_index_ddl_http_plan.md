---
Author: "ThemisDB Team"
Created: "2026-12-21"
Last Updated: "2026-12-21"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# HTTP index DDL consistency plan

## Affected files

- `src/server/index_api_handler.cpp`
- `include/server/index_api_handler.h`
- `src/server/http_server.cpp`
- `tests/server/test_api_integration.cpp`
- `tests/server/CMakeLists.txt`
- `src/server/API.md`
- `src/server/ROADMAP.md`

## Acceptance criteria

- `/index/create` validates the production handler's `table` plus
  `column`/`columns` payload; obsolete `field` is not an accepted alias.
- Supported regular, range, sparse, geo, TTL, full-text, partial and composite
  create/drop types dispatch to the matching `SecondaryIndexManager` operation.
- Unknown types and incompatible options fail with 400 before mutation.
- Manager storage/scan/write/commit failures are not mislabeled as request
  validation failures.
- Live HTTP tests prove create/drop visibility and error outcomes.

## Validation

1. Run changed-scope planning for `F:\CopilotSessionBuilds\ThemisDB`.
2. Build the exact server integration target.
3. Run the dedicated HTTP index DDL CTest.
4. Run wiki and documentation gates.
