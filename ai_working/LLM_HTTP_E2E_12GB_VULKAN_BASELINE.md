---
Author: "ThemisDB Team"
Created: "2026-12-29"
Last Updated: "2026-12-29"
Status: "evidence"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# ThemisDB Release Baseline 12gb-vulkan-20261229

- Commit: `2a00f8623384a1c5a5866040fdd7727442205834`
- Branch: `develop`
- Profile: `themis-llm-http-e2e-v1`
- Comparison contract: `8c078a5afee6b68227c5422f4044a75af6ae987a378df6b838b1ce9d45b3533a`
- Source files: 2
- Raw rows: 10
- Benchmarks: 1
- Release status: Not Ready

## Stability by real_time

- stable: 0
- watch: 0
- unstable: 1
- insufficient_samples: 0
- not_measurable: 0

## Critical gates

| Benchmark | median | p99 | CV % | status |
|---|---:|---:|---:|---|

## Watch/unstable cases

- `unstable` 29.88% CV — `ThemisLLMHttpE2E/NativeInference/concurrency_1/max_tokens_16`: median 64454.6723 ms, p99 124489.2575 ms
