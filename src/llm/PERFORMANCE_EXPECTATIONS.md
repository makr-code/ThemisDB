---
Author: "ThemisDB Contributors"
Created: "2026-11-09"
Last Updated: "2026-11-29"
Status: "review"
AI_Used: true
AI_Models: "GitHub Copilot (exact model backend not recorded)"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# PERFORMANCE_EXPECTATIONS - src/llm

## Scope
- Module: src/llm
- This file defines measurable LLM module performance expectations for release gating.

## Benchmark Reference
- Relevant benchmark files:
  - benchmarks/llm/bench_llm_real_models.cpp (built as `bench_llm_inference_performance`)
  - benchmarks/bench_llm_infrastructure.cpp
  - benchmarks/bench_llm_response_cache.cpp
  - benchmarks/bench_llm_raid_pipeline.cpp
  - benchmarks/bench_rag_hybrid_retriever.cpp
  - benchmarks/llm/bench_lora_training.cpp

## Specific Expectations
| Target ID | Expectation | Benchmark case |
|---|---|---|
| LLM-1 | Embedding calls return non-empty finite vectors | RealLLMBench/RealModel_TextEmbedding_Generation, RealLLMBench/RealModel_BatchEmbedding_100Docs |
| LLM-2 | Inference calls succeed and produce non-empty output | RealLLMBench/RealModel_TextGeneration_50Tokens, RealLLMBench/RealModel_ContextScaling |
| LLM-3 | Model load succeeds when a model artifact is configured | BM_RealModel_LoadingTime |
| LLM-5 | Cache hit/miss/mixed workload regressions remain bounded | BM_CacheGetExactHit, BM_CacheGetMiss, BM_CacheMixedWorkload |
| LLM-6 | RAID routing/fan-out overhead remains bounded | BM_DomainRouting_OverheadPerRequest, BM_BatchFanOut_LatencyScaling |
| LLM-7 | Hybrid retriever path remains within baseline budget | BM_HybridRetriever_BM25Baseline, BM_HybridRetriever_VectorizerPath |
| LORA-1 | Layer and attention construction <50 us at dimension 768 | BM_LoRALayer_Construction/768, BM_AttentionLoRA_Construction/768 |
| LORA-2 | Sequential construction <50 us per layer | BM_Sequential_Construction/1, BM_Sequential_Construction/16 |
| LORA-3 | Layer forward <100 us/sample; attention forward <150 us/sample at dimension 4096 | BM_LoRALayer_Forward/4096, BM_AttentionLoRA_Forward/4096 |
| LORA-4 | Layer backward <150 us/sample; attention backward <200 us/sample at dimension 4096 | BM_LoRALayer_Backward/4096, BM_AttentionLoRA_Backward/4096 |

## Module Hard Gates (v1.0 docs baseline)

| Gate ID | Expectation | Measurement |
|---|---|---|
| LG-1 | Regression <= 10 percent vs release baseline | (current - baseline) / baseline |
| LG-2 | Model-backed inference returns valid output when the configured artifact is available | RealLLMBench/RealModel_TextGeneration_50Tokens |
| LG-3 | Routing overhead p99 <= release threshold | p99 from BM_DomainRouting_OverheadPerRequest |
| LG-4 | No benchmark case missing in mapped release run | benchmark run manifest completeness |

## P0.3 — Absolute SLO Baselines per VRAM Class

These absolute gates supplement the relative LG-1..LG-4 guards.  Values are
**engineering targets derived from llama.cpp community benchmarks on equivalent
hardware** — marked as **ESTIMATE** until measured on ThemisDB hardware.

*Measurement conditions assumed:* single-user, q4_K_M quantization, no LoRA,
prompt = 512 tokens, generation = 256 tokens, context window = 4096.

### 8 GB VRAM (RTX 3060 / RTX 4060 class)

| SLO ID | Metric | Target | Status |
|--------|--------|--------|--------|
| SLO-8G-01 | TTFT (time-to-first-token), p50 | ≤ 800 ms | ESTIMATE |
| SLO-8G-02 | TTFT, p99 | ≤ 2 500 ms | ESTIMATE |
| SLO-8G-03 | Tokens/s (generation), p50 | ≥ 20 tok/s | ESTIMATE |
| SLO-8G-04 | Tokens/s (generation), p99 | ≥ 10 tok/s | ESTIMATE |
| SLO-8G-05 | End-to-end latency (512+256 tokens), p95 | ≤ 18 s | ESTIMATE |
| SLO-8G-06 | Max sustainable concurrency (no OOM) | 1 request | ESTIMATE |

*Applicable model*: 7B parameter models at Q4_K_M (≈ 4 GB VRAM).

### 12 GB VRAM (RTX 3080 / RTX 4070 class)

| SLO ID | Metric | Target | Status |
|--------|--------|--------|--------|
| SLO-12G-01 | TTFT, p50 | ≤ 500 ms | ESTIMATE |
| SLO-12G-02 | TTFT, p99 | ≤ 1 500 ms | ESTIMATE |
| SLO-12G-03 | Tokens/s (generation), p50 | ≥ 35 tok/s | ESTIMATE |
| SLO-12G-04 | Tokens/s (generation), p99 | ≥ 18 tok/s | ESTIMATE |
| SLO-12G-05 | End-to-end latency (512+256 tokens), p95 | ≤ 10 s | ESTIMATE |
| SLO-12G-06 | Max sustainable concurrency (no OOM) | 2 requests | ESTIMATE |

*Applicable models*: 7B Q8_0 (≈ 8 GB VRAM) or 13B Q4_K_M (≈ 8 GB VRAM).

### 24 GB VRAM (RTX 3090 / RTX 4090 / A5000 class)

| SLO ID | Metric | Target | Status |
|--------|--------|--------|--------|
| SLO-24G-01 | TTFT, p50 | ≤ 250 ms | ESTIMATE |
| SLO-24G-02 | TTFT, p99 | ≤ 800 ms | ESTIMATE |
| SLO-24G-03 | Tokens/s (generation), p50 | ≥ 55 tok/s | ESTIMATE |
| SLO-24G-04 | Tokens/s (generation), p99 | ≥ 30 tok/s | ESTIMATE |
| SLO-24G-05 | End-to-end latency (512+256 tokens), p95 | ≤ 6 s | ESTIMATE |
| SLO-24G-06 | Max sustainable concurrency (no OOM) | 4 requests | ESTIMATE |

*Applicable models*: 13B Q8_0 (≈ 14 GB VRAM) or 34B Q4_K_M (≈ 20 GB VRAM).

### Absolute Regression Gate

| Gate ID | Condition | Action |
|---------|-----------|--------|
| SLO-REG-01 | p99 Tokens/s drops > 20% vs preceding release run on same hardware class | Block release — requires investigation |
| SLO-REG-02 | p99 TTFT exceeds class target by > 50% | Block release — requires investigation |
| SLO-REG-03 | Concurrent-request OOM at rated concurrency | Block release |

### Measurement Methodology

- Run benchmarks with `kCanonicalRngSeed=42` (consistent with `benchmarks/bench_fixtures.h`).
- Use `UseRealTime()` for all latency measurements.
- Record hardware class, driver version, model path, quantization level, and context size in
  each benchmark result artifact.
- Promote ESTIMATE → MEASURED once a reproducible baseline run is captured on ThemisDB CI
  hardware and merged to `RELEASE_GATE_MANIFEST_LLM.json` (to be created).
- Wave-B execution workflow `build-wave-b-llm-benchmarks.yml` now emits `break_even_summary_<scenario>.json` artifacts as baseline-candidate evidence for ANN/Tensor/LLM dispatch decisions; ESTIMATE values remain non-release until promoted to MEASURED with representative hardware proof.

## Validation
- Expectations are considered met when mapped benchmarks run reproducibly in release profile and stay within configured thresholds.
- For proxy-only targets, follow-up benchmark hardening tasks must remain tracked.
- A local Release run on 2026-11-22 (4096 dimensions, 1 s minimum time, 3 repetitions) measured LoRA forward at 52.2 us (pass), AttentionLoRA forward at 286–304 us (fail vs. 150 us), LoRA backward at 139–173.5 us (2/3 repetitions fail vs. 150 us), and AttentionLoRA backward at 578.6–654.9 us (fail vs. 200 us). These are diagnostic local values, not a release baseline. The relinked `BM_AttentionLoRA_Construction/768` measurement was pending in that report; see the subsequent verification below.

### Windows LoRA diagnostic verification before initialization batching — 2026-11-28

- Build: `build-msvc-windows-bench`, MSVC 19.44 Release, `/O2 /arch:AVX2 /fp:precise`;
  Intel CPU, 20 logical processors, benchmark-reported 3696 MHz.
- Plan/acceptance: isolate initialization and backward components; preserve rank 8,
  all four adapters, initialization distribution, workloads and thresholds; verify
  ordered scalar gradients before accepting an optimization.
- Batch-one backward now interleaves independent rank reductions and uses AVX2
  elementwise gradient stores. Each reduction retains its original float order;
  there is no zero-input shortcut, reassociation or fused multiply-add.
- Full direct run: **55 cases, one JSON `error_occurred`**, attention construction
  at **140.521 us** (LORA-1 FAIL). Attention backward was **126.264 us** and layer
  backward **30.116 us** (LORA-4 PASS). Three subsequent serial focused runs
  measured construction **158.811 / 152.508 / 143.891 us** (all FAIL) and attention
  backward **129.475 / 122.309 / 136.301 us** (all PASS).
- Construction was still a blocker at this stage: isolated Kaiming initialization measured
  **48.468 us** per `(768, 8)` matrix versus **0.451 us** for zero allocation.
  Sampling-engine/buffering experiments did not demonstrate enough improvement
  and were removed. Initialization was unchanged in this earlier measurement.
- Numerical verification: **17/17 PASS**, combining the existing
  `LoRAWeightManipulation` tests and focused `LoRAGradientLifecycle` tests against
  the current library. Exact scalar-reference comparisons cover nonzero signed
  data, rank/SIMD tails, dimension 4096, buffer reuse and rank-one gradient aliasing.
  The same 17 tests pass with the explicit intrinsic branch disabled using
  `/U__AVX2__` (still the same compiler/hardware, not non-AVX hardware qualification).
- Commands (from the repository root; prepend build `bin` and
  `vcpkg_installed/x64-windows/bin` to `PATH`):
  - `cmake --build build-msvc-windows-bench --target help`
  - `cmake --build build-msvc-windows-bench --target bench_lora_training module_llm_test_lora_gradient_lifecycle_focused --parallel 2`
  - `build-msvc-windows-bench/bin/bench_lora_training.exe --benchmark_format=json`
  - `build-msvc-windows-bench/bin/bench_lora_training.exe --benchmark_filter=BM_AttentionLoRA_(Construction/768|Backward/4096)/ --benchmark_format=json` (quote the filter in shells)
  - `build-msvc-windows-bench/bin/tests_by_module/llm/Release/module_llm_test_lora_gradient_lifecycle_focused.exe`
  - Existing numerical tests were linked from the targeted
    `cmake/tests/CMakeFiles/themis_tests.dir/test_lora_weight_manipulation.cpp.obj`
    into a verification executable using the focused target's retained response
    file and current libraries; run with
    `--gtest_filter=LoRAWeightManipulation.*:LoRAGradientLifecycle.*`.
- Benchmark exit code zero does **not** establish gate success: inspect JSON
  `error_occurred`/`error_message`. No all-build or RunCtest was invoked.
  These local results do not establish release-wide compliance.

### Windows LoRA CTest verification after initialization batching — 2026-11-28

- Private `detail::BatchedMt19937` implements the standard seeded MT19937 stream.
  Its twist and temper operations are batched; MSVC 19.44+ AVX2 uniform conversion
  preserves the canonical float distribution and separate multiply/add rounding.
  Other compiler/ISA paths retain standard distribution conversion. Seeds remain
  per-thread and originate from `std::random_device`; no weights are reused.
- Construction now samples 10000 fresh instances per case, rather than a
  millisecond-scale 100-instance window. Dimensions, rank, four attention adapters,
  initialization bounds and all performance thresholds are unchanged.
- Input-gradient reductions interleave four independent input dimensions, while
  retaining each sum's original rank order. The existing exact scalar-reference
  test covers this path and its tails.
- CMake Tools built `bench_lora_training` and
  `module_llm_test_lora_gradient_lifecycle_focused` successfully.
  `RunCtest_CMakeTools(tests=["bench_lora_training"])`: **4/4 PASS**, including
  the numerical/random-stream fixture, result preparation, benchmark and
  postprocessing, in **13.12 seconds**.
- Canonical JSON: **55 cases, zero case errors**. Attention construction at
  dimension 768 was **18.109 us** (LORA-1 PASS); attention backward at dimension
  4096 was **170.502 us** (LORA-4 PASS).
- The focused correctness fixture includes exact MT19937 stream comparisons
  across four seeds and 100000 draws each, plus uniform-distribution comparisons
  across empty, partial, full and multiple state blocks. It also retains the
  signed scalar-gradient, tail, reuse and aliasing checks.
- These are local focused results. A complete benchmark CTest rerun and
  representative release baseline remain separate evidence requirements.

### Complete Windows benchmark CTest diagnostic run — 2026-11-28

- The VS Code benchmark preset completed **415/420 PASS** in **8849.67 seconds**.
  This included the focused LoRA correctness fixture. It was not a green run:
  LDM and LoRA data paths emitted nonfinite CPU-based rates, W7A exhausted its
  process budget, and expectation postprocessing failed.
- LoRA attention construction measured **19.045 us** at dimension 768 and
  attention backward **116.217 us** at dimension 4096; both gates passed.
  Attention forward measured **187.997 us** against the unchanged **150 us**
  gate and failed. Earlier focused success did not establish full-run compliance.
- The subsequent forward optimization keeps eight independent output sums in
  AVX2 registers for narrow matrix products, preserving each element's original
  reduction order. It neither reuses zero outputs nor changes the four-adapter
  workload. The correctness fixture adds exact ordered scalar comparisons for
  empty dimensions, multiple rows, narrow reductions and vector/scalar tails.
- CMake Tools rebuilt the four affected benchmark targets successfully.
  `RunCtest_CMakeTools(tests=["bench_ethics_ai_ldm", "bench_lora_data_paths",
  "bench_lora_training", "bench_w7a_release_critical_signoff"])` then passed
  **7/7 CTests** in **317.77 seconds**, including correctness, result setup and
  postprocessing. The four canonical result files contain **159 cases** with
  zero case errors and no nonfinite JSON numbers.
- Attention construction measured **27.657 us**, forward **40.537 us** and
  backward **113.451 us** in that focused rerun; all three gates passed.
  W7A completed all eight families in **287.92 seconds**. This is focused local
  evidence, not a new all-suite or representative release-baseline result.

### Complete Windows benchmark CTest diagnostic run — 2026-11-29

- The VS Code benchmark preset passed **418/420 CTests** in **8758.74 seconds**.
  `bench_lora_framework` emitted nonfinite CPU-time-based rates and the
  expectation postprocessing failed; this was not a green full run.
- Framework cases now use wall time for their rates. The two training cases
  require an explicitly configured GGUF tokenizer and reject unsuccessful
  training; without model configuration they report a skip rather than
  measuring failed attempts. A focused rerun passed **3/3 CTests** with 11
  finite-rate cases and two explicit model skips. Missing and invalid configured
  models produced case errors in both training cases.
- One direct iteration of each training case with `models/default.gguf`
  completed successfully. The default service configuration trains a standalone
  LoRA layer using token-derived synthetic inputs, not a loaded base model;
  these cases are not evidence of full-model training throughput. Benchmark
  checkpoint writes now use a unique owned directory and remove it after the
  service is destroyed, without changing whether checkpoints are enabled.
- Filesystem storage and orchestrator cases also use unique owned directories.
  Previously the fixed list directory retained 1,000 adapters from earlier
  runs even for the 10-, 64- and 512-adapter cases. Setup and timed storage
  failures now invalidate the case, and each list result must contain exactly
  the requested number of adapters. The corrected cases therefore are not
  directly comparable to measurements from contaminated directories.

## Sourcecode Verification (Module: llm/performance)

- Verified benchmark sources:
  - benchmarks/llm/bench_llm_real_models.cpp
  - benchmarks/bench_llm_infrastructure.cpp
  - benchmarks/bench_llm_response_cache.cpp
  - benchmarks/bench_llm_raid_pipeline.cpp
  - benchmarks/bench_rag_hybrid_retriever.cpp
- Verified mapping surfaces:
  - model load, real model embedding, and inference output validation (RealLLMBench/RealModel_*)
  - cache behavior (BM_Cache*)
  - routing and fan-out overhead (BM_DomainRouting_*, BM_BatchFanOut_*)
  - retrieval path overhead (BM_HybridRetriever_*)
- Result:
  - RealModel cases call `LLMPluginManager`; synthetic token generation and fabricated `llama_context` benchmarks have been removed.
  - This suite does not yet measure request-level TTFT/TPOT percentiles or establish numeric performance thresholds; those remain open until suitable model artifacts and representative hardware evidence are available.

## Issue Scope Traceability

- Wave B tracking issue: `https://github.com/makr-code/ThemisDB/issues/5039`
- dependent Wave A issue: `https://github.com/makr-code/ThemisDB/issues/5038`
- follow-on Wave C issue: `https://github.com/makr-code/ThemisDB/issues/5040`
