---
Author: "ThemisDB Team"
Created: "2026-12-28"
Last Updated: "2026-12-28"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# LLM HTTP End-to-End Benchmark

## Acceptance criteria

- Benchmark requests use the production ThemisDB OpenAI-compatible
  `/v1/chat/completions` route; no test double or simulation enters production.
- The harness records client end-to-end latency, request rate, output-token
  throughput, and server telemetry for `ttft_ms`, `tpot_ms`, backend `e2e_ms`,
  prompt/output tokens, model/placement digests, GPU layers and resource data
  when the server returns them.
- Every measured run binds the exact request payload, ThemisDB commit, optional
  server binary SHA-256, model SHA-256, hardware manifest, timeout, warmup,
  concurrency and repetition counts.
- Output is valid Google Benchmark JSON so the existing release baseline
  builder can aggregate repeated samples and report p50/p95/p99/CV status.
- Missing or inconsistent model identity, malformed success responses, no
  generated tokens, HTTP failures, and non-finite metrics fail the run.
- The benchmark is opt-in: ordinary PR CI does not require a model or running
  ThemisDB server. Test transport mocks remain under `benchmarks/tests/`.
- Focused tests cover payload hashing, concurrency, response identity
  validation, malformed telemetry, HTTP errors and non-overwrite behavior.

## Non-goals

- No synthetic or stubbed LLM result is labeled as release E2E evidence.
- No implicit local model discovery. Operators must provide model and hardware
  identities explicitly.
- No native TTFT claim from the currently buffered server streaming response.
  TTFT comes only from server telemetry.
- No automatic provider fallback, cloud endpoint, or model download is added.

## Affected files

- `benchmarks/llm_http_e2e.py`
- `benchmarks/tests/test_llm_http_e2e.py`
- `benchmarks/release_baseline_builder.py`
- `benchmarks/workload_profiles.json`
- `benchmarks/benchmark_suite_map.json`
- `benchmarks/baselines/contracts/themis-llm-http-e2e-v1.json`
- `scripts/run-llm-e2e-benchmark.ps1`
- LLM benchmark documentation and roadmap evidence-boundary text

## Verification

1. Focused Python tests.
2. Workload profile and benchmark catalog tests.
3. Python syntax and Pylance diagnostics.
4. `scripts/run-changed-scope.ps1 -PlanOnly`, followed by selected focused
   checks only.
5. Release baseline aggregation smoke with generated HTTP benchmark fixtures.
