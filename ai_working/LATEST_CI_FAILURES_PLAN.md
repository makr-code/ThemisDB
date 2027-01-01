---
Author: "ThemisDB Team"
Created: "2026-12-31"
Last Updated: "2026-12-31"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Latest CI Failures Plan

## Acceptance criteria

- Mainline CTest compilation uses the current `EntityApiHandler` argument order.
- `bench_phase4_performance` starts Google Benchmark iteration tracking exactly
  once for each state and runs each memory size as one parametrized instance.
- Focused server integration and benchmark targets build and execute.
- Additional failure clusters are either reproduced and fixed or classified as
  stale infrastructure/approval outcomes with evidence.

## Affected surfaces

- `tests/server/test_api_integration.cpp`
- `benchmarks/query/bench_phase4_performance.cpp`
- benchmark migration/registration and coverage audit
- focused workflow failures (coverage, Wave A GPU, governance, CTest retention,
  sanitizer, roadmap queue)
- Copilot Ollama Router dependency lock
- focused Mainline CTest and benchmark registration

## Verification

1. Changed-scope plan and exact focused target selection.
2. Build `module_server_test_api_integration_focused` and `bench_phase4_performance`.
3. Run the focused CTest and a short benchmark smoke.
4. Re-run workflow contract checks for any CI configuration edits.
5. Validate benchmark coverage, maturity observation, npm audit, and queue
   contracts.
