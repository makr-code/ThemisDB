---
Author: "ThemisDB Team"
Created: "2026-12-27"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM Efficient Inference: 12 GB Vulkan Evidence

## Scope

This evidence qualifies only the **8–16 GB discrete GPU, partial-offload**
profile from the efficient-inference implementation plan. It does not qualify
the 24 GB discrete-GPU or 48 GB unified-memory profiles and does not establish
ThemisDB end-to-end serving quality.

## Pinned inputs

- ThemisDB source revision: `0e7f6bf684af06d8e02977e79264f77ea4e0a572`
- llama.cpp revision: `5795cac5b0002c70e177dab685a0c979b82074c9`
- Model:
  `C:\Projects\ThemisDB\models\qwen3-coder_latest.gguf`
- Model SHA-256:
  `1194192CF2A187EB02722EDCC3F77B11D21F537048CE04B67CCF8BA78863006A`
- GGUF name: `Qwen3 Coder 30B A3B Instruct`
- Architecture: `qwen3moe`
- Parameters: 30,532,122,624
- Quantization: `Q4_K_M`
- Layers: 48
- Experts: 128
- Context limit in artifact: 262,144 tokens
- Runtime backend: Vulkan
- GPU: NVIDIA GeForce RTX 3060, 12,288 MiB
- GPU driver: `32.0.16.1088`
- CPU: Intel Core i9-10900K
- Host RAM: 68,645,400,576 bytes
- OS: Windows 11 Pro build 26100

## Runtime configuration

- Effective Vulkan device: `Vulkan0`
- GPU layers: 20
- Configured context: 8,192 tokens
- Batch / micro-batch: 128 / 128
- CPU threads: 8
- Temperature: 0.0
- Flash Attention: explicitly disabled by llama.cpp because Vulkan K/V-row
  support was unavailable; no fallback or forced enable was used.

## Cold/warm smoke

The one-shot Vulkan CLI smoke completed at 8K context with 32 generated tokens:

- Prompt evaluation: 3.6 tokens/s
- Generation: 7.7 tokens/s
- No OOM, placement mismatch or fallback was observed.

The separate 32K cold-load smoke also completed with 32 generated tokens:

- Prompt evaluation: 4.5 tokens/s
- Generation: 1.3 tokens/s
- No OOM, placement mismatch or fallback was observed.
- 256K was not attempted on this 12 GB partial-offload profile.

A dedicated 256K cold-load probe was subsequently attempted with the retained
20-layer Vulkan placement and GPU-only KV. It failed closed while creating the
KV context: Vulkan could not allocate the required 1 GiB `Vulkan0` buffer
(`ErrorOutOfDeviceMemory`). No implicit fallback or hidden placement reduction
was used.

Repeating the same 256K placement with the explicit `HOST_ONLY` KV policy
(`--no-kv-offload`) completed model/context creation and generated one token.
The measured one-prompt run achieved 0.4 prompt tokens/s and reported 0.0
generation tokens/s at the displayed precision. 256K is therefore recorded as
**operationally reachable by explicit host-KV configuration, but not
performance-qualified on this 12 GB partial-offload profile**.

## Vulkan placement tuning

Controlled 8K/32-token layer comparisons were run with Flash Attention and
automatic fit selection disabled. The 20-layer placement is retained:

| GPU layers | Peak VRAM | Minimum free VRAM | Prompt | Generation | Disposition |
|---:|---:|---:|---:|---:|---|
| 20 | 8,417 MiB | 3,697 MiB | 5.3 t/s | 9.2 t/s | Retained |
| 21 | 8,769 MiB | 3,345 MiB | 7.6 t/s | 3.5 t/s | Safe but rejected: lower generation rate and only 273 MiB reserve margin |
| 22 | ~9,121 MiB | ~2,993 MiB | — | — | Rejected before run: below 3 GiB free reserve |
| 24 | ~9,825 MiB | ~2,289 MiB | — | — | Rejected before run: below 3 GiB free reserve |
| 28 | ~11,233 MiB | ~881 MiB | — | — | Rejected before run: below 3 GiB free reserve |
| 32 | >12 GiB | <0 MiB | — | — | Rejected before run: infeasible |

## 30-minute mixed workload

The warm server workload ran from
`2026-12-27T08:50:45.2734286+01:00` through
`2026-12-27T09:20:43.0769998+01:00` for 1,797.803571 seconds.

- Requests: 137
- Successful HTTP 200 responses: 137
- Errors: 0
- Requested output tokens: 16, 32, 64 and 128 in a repeating mixed workload
- Aggregate requested output tokens: 8,176
- End-to-end latency p50: 5,861 ms
- End-to-end latency p95: 32,480 ms
- End-to-end latency p99: 62,809 ms
- End-to-end mean: 10,196.2 ms
- Approximate aggregate output throughput: 5.853 output tokens/s
- Backend prompt-evaluation p50: 489.81 ms
- Backend prompt-evaluation p95: 3,774.69 ms
- Backend prompt-evaluation p99: 11,532.76 ms
- Backend generation p50: 4,744.45 ms
- Backend generation p95: 31,872.25 ms
- Backend generation p99: 61,570.27 ms
- Backend decode throughput mean: 11.044 tokens/s
- Peak GPU memory: 8,449 MiB
- Minimum observed free GPU memory: 3,665 MiB
- Peak GPU utilization: 44%
- Peak observed server RSS: 16,176,386,048 bytes
- OOM/error log matches: 0

## Retained local measurements

- `LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.json`
- `F:\CopilotSessionBuilds\ThemisDB\llama-batch-f-vulkan\mixed-30m.csv`
- `F:\CopilotSessionBuilds\ThemisDB\llama-batch-f-vulkan\resources-30m.csv`
- `F:\CopilotSessionBuilds\ThemisDB\llama-batch-f-vulkan\bin\llama-server.exe`

## Evidence boundary

This is direct pinned llama.cpp/Vulkan backend evidence for the partial-offload
profile. It is not a ThemisDB `LLMPluginManager` benchmark because the current
repository build cannot be freshly configured while the existing llama.cpp
gitlink is dirty and its other unrelated build blockers remain. The available
RAM counter was not localized on this host, so available-RAM values are
recorded as unavailable rather than inferred. Quality, 256K-context behavior,
24 GB discrete-GPU behavior and 48 GB unified-memory behavior remain
unqualified.
