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

# ThemisDB LLM HTTP E2E Evidence — 12 GiB Vulkan

## Bound claim

This evidence qualifies one local ThemisDB native HTTP inference profile on
the available representative host:

- ThemisDB source: `6e86716f278233c2488c6e1418f4398ecd9c875c`
- source tree: clean at benchmark time
- server binary SHA-256:
  `3f2decab227fef1486d801b285b4c89703b8d906eb55fb22f5ffee5cded0f831`
- route: `POST /api/v1/llm/inference`
- model: Qwen3 Coder 30B A3B Instruct Q4_K_M
- model SHA-256:
  `1194192cf2a187eb02722edcc3f77b11d21f537048ce04b67ccf8ba78863006a`
- backend/device: Vulkan, `Vulkan0`, NVIDIA GeForce RTX 3060 12 GiB
- placement: 20 GPU layers, 8448 runtime context tokens, exact
  `gpu-only` planner policy, 3 GiB safety reserve

The request asks for 8192 input context plus 64 output tokens. The retained
planner rounds that sum to llama.cpp's 256-token boundary before hashing,
reservation, load conversion and post-load comparison, yielding 8448 planned
tokens.

## Exact runtime identity

- placement decision:
  `7838433df0aee7cf30e11988e3c3a1ceb208b588a047ed6b18ea111ec2543e2c`
- quantization digest:
  `906c6627b3b2ab30003a3e2028623d127ef10dd31c146a21b5a28ecb02bcdbce`
- runtime slot:
  `inference:17c51162f4f87131cefc60a45a6b2d989dc01d20e98784b29e3ac088a47bbfb9`
- GPU model bytes: `7506191360`
- GPU KV bytes: `328728576`
- host-visible KV bytes: `501743616`
- total KV bytes: `830472192`
- Vulkan compute bytes: `198558720`
- host compute bytes: `9048064`
- mapped model RAM bytes: `11044525056`

Host-visible KV bytes do not negate `offload_kqv`. The post-load authority is
the exact planner flag plus exact device/host memory breakdown, not the
`kv_bytes_host == 0` heuristic.

## Workload

- prompt: `Explain database indexing in one concise sentence.`
- prompt SHA-256:
  `ee4a726dab6e1b3f1310fbbab9650e1f2c8e106754660dcc34d297d7519d8fd5`
- request SHA-256:
  `6c4f08e81c0d55bb8dc596fe330404b2c6bfed5df505bb2ccf830aaac4f02c44`
- maximum output tokens: 16
- warmup: 2 across two runs
- measured requests: 10 across two runs
- concurrency: 1
- HTTP errors: 0
- output tokens: 160

## Results

| Metric | Result |
| --- | ---: |
| client E2E median | 64454.672 ms |
| client E2E p95 | 124489.258 ms |
| client E2E p99 | 124489.258 ms |
| client E2E CV | 29.88% (`unstable`) |
| server TTFT median | 29305.145 ms |
| server TTFT CV | 10.95% (`watch`) |
| server TPOT median | 2223.220 ms/token |
| server TPOT CV | 46.28% (`unstable`) |
| output throughput median | 0.248977 tokens/s |
| output throughput CV | 22.34% (`unstable`) |

The measured server response reported the expected model identity and artifact
digest for every request. All five measured runs generated 16 output tokens.

## Release evidence status

The two source files,
`LLM_HTTP_E2E_12GB_VULKAN_EVIDENCE.json` and
`LLM_HTTP_E2E_12GB_VULKAN_EVIDENCE_RUN2.json`, are individually
release-evidence-ready under the native benchmark contract. The aggregate in
`LLM_HTTP_E2E_12GB_VULKAN_BASELINE.{json,md}` meets the contract's 10-sample
minimum but is **Not Ready** because the 29.88% `real_time` CV exceeds the
20% unstable/watch boundary:

- `source.dirty = false`
- source commit recorded
- server binary SHA-256 recorded
- local model SHA-256 recorded and matched
- hardware manifest bound
- request payload hash bound
- server placement and artifact telemetry validated
- workload ID:
  `themisdb:e2e/llm-http-native-inference@1`

## Limitations

- This Debug-build profile is slow and unstable; it is not a performance or
  release target claim.
- TTFT and TPOT are server telemetry, not independently timed client metrics.
- The sample covers 16-token, concurrency-1 requests; it does not establish
  24 GiB, 48 GiB, multi-GPU, multi-LoRA, concurrent-slot, or 256K performance.
- The run does not establish answer quality or matched-baseline improvement.
- Startup requires an explicit local development opt-in for the otherwise
  separately gated WAL gRPC service. This does not change production TLS
  policy.
- The retained direct llama.cpp 30-minute evidence remains separate evidence;
  the two evidence classes must not be merged into one unsupported claim.
- A Release-profile rerun with the same identity and contract is required
  before any performance release gate can be promoted.
