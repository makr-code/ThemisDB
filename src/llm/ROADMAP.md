---
Author: "ThemisDB Team"
Created: "2026-02-21"
Last Updated: "2026-12-28"
Status: "review"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

## Phase 1 capability and selection baseline (implemented 2026-12-26)

- [x] Versioned strict model manifest/profile/placement-plan contracts, immutable
  artifact/tokenizer identity, typed fail-closed policy, plugin extension v1 and
  deterministic decision digest (Target: v2.5.0).
- [x] Focused malformed schema, digest mismatch, stale/duplicate/conflict,
  tokenizer/task/license/locality/capability and deterministic tie tests.
- [ ] Phase 2 exact host inventory, residency planner, lease and runtime
  placement verification (Target: v3.0.0).
- [~] Phase 3.2 immutable lookup-table persistence: source and focused
  persistence tests implement versioned, scope-digested, bounded mmap records,
  integrity validation and staged replacement. Production admission, end-to-end
  target verification, net-yield measurement and retained benchmark evidence
  remain open; every proposal remains target-verification-required.

# LLM Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: current | research plan updated: 2026-11-06 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

## Current Status

The module provides runtime surfaces across async inference, enhanced multi-model orchestration, adapter/plugin management, routing, streaming, and safety/policy controls. Maturity and validation are backend-specific; managed inference hardening remains in audit preview with focused validation pending.

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave A (Q3–Q4 2026):** Distributed end-to-end optimization (SpeculativeDecoder + cross-node inference hardening)
- **Wave B (Q3–Q4 2026):** Wiki Phase B (RocksDB retrieval, cache hit-rate, query-latency gates)
- **Wave A Exit Criteria:** Deterministic chaos evidence + fail-closed verification + release-critical CI GREEN
- **Wave B Exit Criteria:** Full 4-layer retrieval chain with stable p95/p99 on representative hardware

## v2.5.0 / v3.0.0 Research and Wave Plan (proposed 2026-11-06)

This plan is a research-backed proposal, not a release commitment. It separates existing component capability from demonstrated end-to-end quality: source presence and unit tests do not establish production throughput, latency, or safety SLOs.

### Module assessment and code-to-research gap

| Area | Current evidence in this repository | Assessment / remaining gap |
|---|---|---|
| Performance and scaling | `ContinuousBatchScheduler` supports priority scheduling, chunked prefill, queue backpressure, and paged-cache integration (`include/llm/continuous_batch_scheduler.h`); `InferenceEngineEnhanced` resolves the selected model and exact prompt/system token IDs through the versioned tokenizer extension before queue admission. Metrics include first-token, per-token, end-to-end latency and token counts (`include/llm/grafana_metrics.h`). | Strong component coverage; representative model-backed throughput, TTFT/TPOT, queueing and memory results across supported hardware are not established by source alone. Token-budget admission is exact for tokenizer-capable selected models; providers without the extension fail closed rather than using a character heuristic. |
| Cache and inference efficiency | Paged cache, prefix sharing, speculative decoding and KV-quantization types are present (`include/llm/paged_kv_cache.h`, `include/llm/speculative_decoder.h`). Runtime KV quantization is disabled by default in the cache config. | Measure integrated behavior and quality for each supported backend/model/device; enum/configuration presence is not evidence that quantization is production-enabled or beneficial. |
| Application usability | Streaming, OpenAI-compatible adaptation, model routing, plugins and RAG-facing tests exist (`include/llm/streaming_handler.h`, `include/llm/openai_compat_adapter.h`, `tests/llm/`). | Verify consistent error, timeout, cancellation and capability behavior across actual plugin variants; tests should exercise user-visible flows as well as components. |
| Retrieval quality | `test_wiki_rag_quality.cpp` checks Recall@5 ≥ 80% on five synthetic probes and a 100-chunk latency fixture. | This is a useful regression fixture, not evidence of answer faithfulness, answer relevance or production-corpus quality. Add a versioned, human-reviewed evaluation set. |
| Security and resilience | Queue rejection, KV exhaustion handling, prompt policy, model-integrity checks, cancellation/resilience tests, and an audit logger exist (`src/llm/continuous_batch_scheduler.cpp`, `src/llm/llm_model_audit_logger.cpp`, `tests/llm/test_llm_resilience.cpp`). | Close end-to-end fault and policy-path coverage; explicitly test that telemetry/audit output does not disclose prompt or secret content. |
| Governance and maintainability | API contracts, metrics, and module tests are present. Root roadmap records unresolved `llm` coupling to `server` and `query` as a barrier to independent compilation. | Publish versioned benchmark/evaluation artifacts and dependency/capability contracts; define a supported-backend matrix and data-retention/privacy rules. |

**Benchmark evidence boundary:** `tests/llm/bench_continuous_batch_scheduler.cpp` explicitly runs without a loaded model or GPU; `benchmarks/llm/bench_llm_hotpaths.cpp` labels its inference/plugin/embed paths as stubs; and `bench_phase1_flash_attention.cpp` contains simulated timing. These are valid component or harness checks, not model-serving results. `benchmarks/llm/bench_llm_real_models.cpp` provides a direct real-model manager path. `benchmarks/llm_http_e2e.py` adds the real production HTTP path through `/api/v1/llm/inference` and records model, request, source, server, hardware, TTFT, TPOT, E2E and concurrency evidence. Results count toward release evidence only when the model, hardware, runtime, source/server hashes, workload and output artifacts are recorded and the runner reports `release_evidence_ready=true`. Do not promote paper results, direct backend measurements or synthetic measurements to ThemisDB HTTP SLO evidence.

- [~] Release-qualify `ThemisLLMHttpE2E/NativeInference` on the supported
  hardware/backend matrix; the operator runner and provenance contract are
  implemented, while retained clean-build runs remain execution evidence
  (Target: v3.0.0).

### Inference chain contract reconciliation

These are source-derived acceptance refinements to Waves 2 and 4, not
evidence of a running backend. See the
[observed chains](ARCHITECTURE.md#inference-request-to-result-chains-observed-source).
Maintain direct typed composition; do not introduce a universal inference
envelope or silently emulate unsupported provider capabilities.

- [ ] **INF-C1 — Render and honor the selected provider's generation contract**
  (Owner: `llm` inference and `server` adapter; Target: v2.5.0).
  Invariant: the text and settings accepted for a request are applied by the
  selected model/tokenizer or rejected as unsupported, and token counts describe
  the rendered input and generated token IDs. In
  [`openai_compat_adapter.cpp`](openai_compat_adapter.cpp#L73-L194) and
  [`llama_wrapper.cpp`](llama_wrapper.cpp#L3228-L3388), connect the selected
  model's supported chat rendering to `{messages/system,prompt}` and enforce
  accepted `{temperature,top_p,top_k,repetition_penalty,stop,tools,grammar}`;
  otherwise return an explicit capability error rather than ignore a field.
  Correct sampler selection, including zero and `top_p=1`, without assuming a
  particular model template. Return actual input/output token counts. Verify
  multiple system/user/assistant turns, Unicode, stop crossing token
  boundaries, zero/one sampling values, unsupported structured output and
  context exhaustion. Switch model/tokenizer between requests and check
  rendering and counts change only with the selected generation; include
  cancellation and deadline at prefill/decode boundaries. Measure sampler
  costs on representative profiles, not inferred speedups.
- [ ] **INF-C2 — Preserve failure and terminal reason end to end**
  (Owner: `llm`, `llama_cpp`, `server`; Target: v2.5.0).
  Invariant: a failed provider result is never HTTP success or a successful
  final stream, and successful termination distinguishes EOS/stop from token
  limit and backend failure. Preserve wrapper `success/error` in
  [`llama_cpp_plugin.cpp`](../llama_cpp/llama_cpp_plugin.cpp#L385-L405);
  propagate status through both
  [`HttpServer`](../server/http_server.cpp#L6385-L6451) and
  [`LLMApiHandler`](../server/llm_api_handler.cpp#L2443-L2523). Define the
  smallest provider-specific terminal-reason extension needed by
  [`OpenAICompatAdapter`](openai_compat_adapter.cpp#L207-L265), with any
  public compatibility decision reviewed. For `{request,provider result}`,
  produce either `{text,actual model,usage,reason}` or a documented error,
  not a fabricated `stop`. Test failed LoRA bind, policy denial, unloaded
  model, thrown and returned backend errors, decode failure after partial
  output, EOS, stop and max-token completion, buffered stream and ordinary
  response, cancellation/timeout and a model switch during execution. Do not
  infer network-incremental streaming from buffered handler tests.
  All supported HTTP, OpenAI and streaming routes must use the handler's
  injected LLM manager; no route may bypass it for
  `LLMPluginManager::instance()` or a separately initialized
  `EmbeddedLLMManager`. Verify with an isolated fake manager that inference,
  streaming, model lifecycle and provider-failure status all use the injected
  authority.
- [ ] **INF-C3 — Couple async completion to cooperative execution lifetime**
  (Owner: `llm` async engine and backend implementers; Target: v2.5.0).
  Invariant: completion, callbacks and resource lifetime reflect whether work
  is queued, executing, cancelled, expired or finished; a resolved future is
  not proof that the backend stopped. In
  [`async_inference_engine.cpp`](async_inference_engine.cpp#L1014-L1047),
  propagate the request's engine cancellation signal and earliest deadline
  without discarding caller signals, and document/implement capability-aware
  behavior where a backend cannot interrupt. Ensure exactly one terminal
  outcome and drain or otherwise safely own shared-pool work through shutdown;
  pin the selected plugin and model generation for in-flight work, or reject
  switch/unload until safe. Test queued and in-flight cancellation/deadline,
  backend that cooperates and one that does not, late callback, concurrent
  swap/unload, shutdown with shared-pool work and raw-pointer owner lifetime.
  Coordinate model-resource details with the existing llama.cpp lifecycle
  task rather than duplicate its loading work.
- [x] **INF-C4 — Bind async dedup to authority, policy and execution identity**
  (Owner: `llm` async engine/cache; Target: v2.5.0).
  Invariant: optional dedup may return a response only after the current policy
  authorizes the effective request and its tenant, rendered prompt, generation
  settings and immutable provider/model/tokenizer/adapter generation match.
  Fix or disable unsafe caching in
  [`async_inference_engine.cpp`](async_inference_engine.cpp#L1049-L1155):
  its input key currently omits those dimensions and lookup precedes policy and
  plugin selection. Return a fresh request correlation identity on a hit.
  Cover same prompt across tenants, different system text/settings, newly
  blocking or redacting policy, same-name model/adapter replacement,
  plugin swap/unload, concurrent policy changes, cancellation/timeout and
  failed response; a miss or explicit rejection is acceptable when trustworthy
  identity is unavailable. Completed in v2.5.0 development: async dedup now
  applies the current policy before exact-only lookup, partitions by trusted
  tenant, effective input/settings, policy revision, plugin/model generation
  and loaded adapter identity, reissues the current correlation ID on hits, and
  deliberately misses when model or adapter generation cannot be established.
  File-backed multimodal inputs are bound by ordered path, byte length and
  SHA-256 content identity; unreadable or concurrently changed images fail
  explicitly instead of falling back to path-only caching. Focused tests cover
  policy changes, tenant/system/sampling isolation, same-path image replacement,
  unreadable images, provider swap, adapter replacement and unavailable
  identity. This is the async dedup cache, distinct from the existing
  enhanced-inference cache task.

- [ ] **INF-C5 — Establish one owned llama.cpp composition path**
  (Owner: `llm`, `llama_cpp`, `server`; Target: v2.5.0). Establish one
  canonical ownership/composition path per configured llama.cpp runtime,
  through `LLMPluginManager` → `LlamaCppPlugin` → its owned `LlamaWrapper`.
  Route supported inference and legacy streaming paths through that authority,
  or explicitly retire unsupported alternatives; preserve `ILLMPlugin` as the
  genuine dynamic provider boundary and do not add a universal inference
  facade. Keep model identity, configuration, policy, cancellation, cache and
  lifecycle state consistent across routes.
  Acceptance: normal/OpenAI/streaming routes observe the same configured
  model; injected test managers remain authoritative; load, unload and switch
  safely pin or reject in-flight execution; duplicate runtime/model creation
  is absent from the supported composition. Cover startup, reload, failed
  load, provider failure, streaming, cancellation and concurrent
  switch/unload with focused lifecycle tests.

### Research findings and engineering implications

- **Serving systems:** Orca's iteration-level scheduling motivates measuring request-level latency as well as aggregate throughput; PagedAttention motivates measuring KV-cache utilization and fragmentation alongside scheduler performance. KIVI demonstrates that low-bit KV-cache methods can be effective in its evaluated settings, but its reported gains are not transferable guarantees for ThemisDB. [Orca (OSDI 2022)](https://www.usenix.org/conference/osdi22/presentation/yu), [PagedAttention (SOSP 2023)](https://arxiv.org/abs/2309.06180), [KIVI (2024)](https://arxiv.org/abs/2402.02750).
- **Interactive performance:** MLPerf Inference v5.0's interactive LLM track treats TTFT and time-per-output-token as responsiveness measures. Adopt TTFT, TPOT, end-to-end latency, queue wait and output-token throughput together; a tokens/second-only result can hide poor interactive latency. [MLPerf Inference v5.0 (2025)](https://mlcommons.org/2025/04/mlperf-inference-v5-0-results/).
- **Architecture-aware decoding and attention:** draft/verify speculation and
  the in-memory `LookupDecoder` already provide bounded multi-token proposal
  paths, while the model catalog contains MoE model entries. That is not
  evidence of production support for native multi-token-prediction heads,
  expert residency/offload, sparse or linear attention, or looped model layers.
  Evaluate these only as explicit backend/model capabilities; do not emulate
  them through generic C++ fallback logic.
- **Laptop-sized open models under 40B:** Epoch AI's December 2026 analysis
  measured open-weight models below 40B as practical on a 48 GB laptop and
  found that this class matched the frontier capability trend on average 11.2
  months later (90% CI 9.8–12.2 months). The same source reports task-skewed
  gaps: roughly 5–7 months for coding/science and substantially longer for
  factual recall. Treat this as workload-quality context, not a ThemisDB SLO.
  For local deployment, 4-bit weight size is only the first term; KV cache,
  compute buffers, expert residency, context length, model overhead and page
  I/O can dominate. [Epoch AI analysis](https://epoch.ai/data-insights/laptop-open-models-eci-gap).
- **Leaderboard use and target portfolios:** Onyx's October 2026 open-weight
  ranking exposes useful candidates across overall knowledge, coding, STEM,
  agentic software engineering and long context, but many scores are `N/A`
  and the underlying results come from model reports rather than one pinned
  hardware/runtime profile. Use leaderboard rank only to refresh candidate
  discovery. Admission into a ThemisDB portfolio requires a pinned artifact,
  declared task, license, context, architecture, placement plan, quality
  delta, TTFT/TPOT and memory evidence on a supported profile.
  [Onyx open LLM leaderboard](https://onyx.app/open-llm-leaderboard).
- **RAG evaluation:** ARES evaluates context relevance, answer faithfulness and answer relevance, and calibrates automated judges using human labels. Retrieval Recall@k alone does not demonstrate grounded answer quality. [ARES (NAACL 2024)](https://aclanthology.org/2024.naacl-long.20/); [CRAG (2024)](https://arxiv.org/abs/2406.04744).
- **Risk and observability:** OWASP's LLM application risks and NIST's GenAI Profile provide risk-control taxonomies, not certifications. OpenTelemetry GenAI semantic conventions are marked Development; pin the adopted version and expect schema evolution. [OWASP LLM/GenAI Top 10](https://genai.owasp.org/initiatives/top-10-for-llm-and-genai/), [NIST AI 600-1](https://doi.org/10.6028/NIST.AI.600-1), [OpenTelemetry GenAI conventions](https://github.com/open-telemetry/semantic-conventions-genai/blob/main/docs/gen-ai/client-inference.md).

### v2.5.0 — establish dependable serving and evaluation evidence

**Release intent:** preserve current public inference interfaces; focus on repeatable evidence, bounded operation and measurable quality rather than adding unvalidated optimization paths.

#### Wave 1 — Reproducible performance baseline (P0; estimate: 2–3 engineer-weeks)

- **Goal:** define a reproducible model-backed baseline for each supported model/backend/hardware profile.
- **Tasks:**
  - [ ] Add a release benchmark manifest covering model and tokenizer fingerprints, quantization, hardware/driver, backend, prompt/output-length distribution, concurrency, seed and build profile (Target: v2.5.0).
  - [ ] Run real-model benchmark repetitions and publish p50/p95/p99 TTFT, TPOT, end-to-end latency, output tokens/s, queue wait, KV memory/occupancy, cache hit rate, OOM and error/rejection rates (Target: v2.5.0).
  - [ ] Keep stub and synthetic benchmark results in a separate component tier; compare each release only against the same supported hardware/model profile (Target: v2.5.0).
- **Dependencies:** pinned/downloadable benchmark model artifacts; benchmark runner and artifact retention on representative CI or release hardware.
- **Risk / trade-off:** hardware drift and model changes can invalidate comparisons; requiring representative hardware may slow PR feedback. Retain fast component tests and gate release claims on the slower measured tier.
- **Success metric / validation:** 100% of declared supported profiles have complete provenance and at least five measured repetitions; all latency/throughput percentiles are reported; any >5% regression against the same-profile baseline is investigated, consistent with the existing `llm_bench.cpp` criterion. No absolute SLO is considered measured until captured on target hardware.

#### Wave 2 — Admission, quota and failure-path consistency (P0; estimate: 3–5 engineer-weeks)

- **Goal:** ensure request limits and recovery behavior remain bounded and consistent under load across supported backends.
- **Tasks:**
  - [ ] Replace or explicitly bound character-based token estimation for supported tokenizer-aware paths; define fail-closed behavior where exact tokenization is unavailable before quota/admission decisions (Target: v2.5.0).
  - [ ] Exercise queue saturation, KV exhaustion, timeout, cancellation storms, model-load failure, backend loss and recovery through the real request path, including streaming completion/error behavior (Target: v2.5.0).
  - [ ] Verify quota and cache isolation under concurrent tenant/adapter churn and document overload/retry semantics for callers (Target: v2.5.0).
- **Dependencies:** Wave 1 workload profile; plugin capability reporting and existing focused resilience/cancellation tests.
- **Risk / trade-off:** conservative admission may reject work earlier and exact tokenization adds cost; backend timeout cooperation differs. Avoid silent fallback and report capability-specific limits.
- **Success metric / validation:** zero token-policy decisions based solely on the fixed character heuristic for tokenizer-aware profiles; 100% of overload/failure cases produce the documented error or cancellation outcome; queue depth remains within configured bounds; no sanitizer-detected leak/race in the focused stress suite.

#### Wave 3 — Grounded-answer quality, security and operations (P1; estimate: 3–4 engineer-weeks)

- **Goal:** move RAG and safety claims from retrieval-only fixtures to versioned, auditable application-level evidence.
- **Tasks:**
  - [~] Content-free portfolio response metadata and Prometheus recording
    paths are implemented for the selected plan and bounded operational fields.
    Production telemetry wiring, label-cardinality review and retained focused
    CTest/build evidence remain open. Digests and arbitrary failure text must not
    be emitted as metric labels, and catalog/leaderboard entries have no runtime
    selection authority.
  - [ ] Create a versioned query/evidence/gold-answer set spanning supported application scenarios, and report Recall@k/nDCG, context relevance, answer faithfulness, answer relevance and abstention behavior (Target: v2.5.0).
  - [ ] Calibrate automated evaluation against a human-reviewed sample; extend tests to prompt injection, sensitive-data disclosure, untrusted retrieved content and resource-exhaustion cases across streaming and non-streaming routes (Target: v2.5.0).
  - [ ] Define allowlisted audit/trace fields, retention and access controls; verify model/prompt-policy/version provenance without recording prompt contents or test secrets (Target: v2.5.0).
- **Dependencies:** Wave 1 fixed runtime profiles; a maintainer-approved corpus and human evaluation set; security/privacy review.
- **Risk / trade-off:** judge scores can drift and application corpora may be sensitive; retain test-set versions, human calibration and access-controlled artifacts.
- **Success metric / validation:** preserve the existing ≥80% Recall@5 fixture gate and report expanded-set confidence intervals; no regression greater than 2 percentage points in human-reviewed faithfulness/relevance versus the approved baseline; zero seeded secret/prompt-content matches in emitted audit/trace artifacts; publish all test-set and judge versions.

### v3.0.0 — versioned capabilities, scalable operation and governance

**Strategic intent:** consider public contract changes only after v2.5 evidence identifies a need. No v3 release date or API break is committed by this module plan.

#### Wave 4 — Versioned backend and model capability contracts (P0; estimate: 4–6 engineer-weeks)

- **Goal:** make backend differences explicit and make model/plugin compatibility testable.
- **Tasks:**
  - [ ] Specify versioned capability and model manifests for tokenizer, streaming, cancellation/deadlines, context limits, embeddings, KV-cache modes and supported quantization; include draft/verify and native multi-token prediction, MoE expert topology/residency/offload, attention kernels (full/sparse/linear/flash), layer-looping support and lookup-table residency; map every maintained plugin to the contract (Target: v3.0.0).
  - [ ] Extend the model manifest with immutable artifact digest, source/license, task profile, benchmark snapshot/version, total/active parameter counts, supported quantizations, hardware-tier eligibility, residency/offload requirements and locality/egress class. A leaderboard tier or model name must not be executable capability evidence (Target: v3.0.0).
  - [ ] Define compatibility, deprecation and migration rules for any breaking inference/plugin API changes; keep old and new paths from silently diverging (Target: v3.0.0).
  - [ ] Add contract conformance tests for success, unsupported capability, malformed metadata and backend failure across supported plugins (Target: v3.0.0).
- **Dependencies:** v2.5.0 Wave 2 behavior and supported-backend inventory; explicit maintainer approval for any breaking change.
- **Risk / trade-off:** a stricter contract may expose unsupported backends and require caller migrations; prefer capability-gated behavior over universal assumptions.
- **Success metric / validation:** 100% of supported plugins pass the same contract suite; unsupported operations fail explicitly; migration examples and compatibility results are published before API freeze.

#### Wave 5 — Quality-gated scheduling and memory efficiency (P1; estimate: 6–10 engineer-weeks)

- **Goal:** improve useful throughput and memory capacity without violating latency or answer-quality limits.
- **Tasks:**
  - [ ] Evaluate continuous-batching/preemption policies, prefix reuse and supported KV-cache precision modes against the Wave 1 workload and quality sets; ship only capability-supported configurations (Target: v3.0.0).
  - [~] **8–16 GB partial-offload backend profile — measured, not
    product-complete:** retained direct llama.cpp/Vulkan evidence for a
    `Qwen3 Coder 30B A3B Instruct` Q4_K_M artifact on an RTX 3060 12 GiB
    records 20 GPU layers, 8K and 32K smoke, a 30-minute mixed 8K workload,
    137/137 HTTP 200 responses, p50/p95/p99 end-to-end latency of
    5,861/32,480/62,809 ms, no OOM/error matches, and 8,449 MiB peak GPU
    memory. See
    [`ai_working/LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md`](../../ai_working/LLM_EFFICIENT_INFERENCE_12GB_VULKAN_EVIDENCE.md).
    This evidence is only a pinned backend measurement: ThemisDB E2E serving,
    quality, 256K context, production placement verification and the clean
    CMake/repository build gates remain open (Target: v3.0.0).
  - [ ] **24 GB discrete-GPU profile — open:** qualify 30B–35B Q4 partial/full
    placement with 48–64 GB RAM, exact model/hardware provenance, residency
    verification and retained 8K/32K/qualified-maximum evidence (Target:
    v3.0.0).
  - [ ] **48 GB unified-memory profile — open:** qualify 30B–35B Q4
    dense/MoE placement with mmap and retained 8K/32K/256K evidence where
    supported, plus quality and production acceptance (Target: v3.0.0).
  - [ ] Complete the shared qualification matrix for all three profiles:
    exact GGUF quantization/file digest, model architecture, total/active
    parameters, mmap/mlock state, GPU layers, residency split, SSD paging, KV
    precision/bytes, prompt/output distribution, TTFT/TPOT, output tokens/s,
    OOM/rejection, ThemisDB E2E, quality/task scores and a clean CMake build
    (Target: v3.0.0).
  - [ ] Define three deterministic portfolio paths instead of one global "best model":
    **local primary** (27B–35B general/document workload),
    **local specialist** (coding/reasoning/multilingual or RAG task model with
    pinned narrow qualifications), and
    **large/cluster provider** (explicit remote or multi-node execution for
    models whose total/active residency exceeds the host). Selection must
    optimize a request's task, quality floor, hardware budget, deadline,
    locality/egress policy and license; ranking order is an advisory input
    only (Target: v3.0.0).
  - [ ] Bootstrap the local-primary reference set from artifacts already
    represented in `config/llm_open_weight_library.yaml` (including Gemma 4
    31B, Qwen 27B/32B-class entries and existing 32B reasoning/code models).
    Treat newer Onyx candidates such as Muse Glimmer 30B, Nemotron Nano 30B,
    Qwen3.6 27B and Qwen3.6 35B-A3B as discovery-only until source
    model/architecture, GGUF quantization, digest, license and llama.cpp
    compatibility are added to the catalog and the same ThemisDB acceptance
    suite passes (Target: v3.0.0).
  - [ ] Add a placement planner and decision trace that turns manifest and
    host inventory into one canonical placement: GPU layers, CPU/mmap
    residency, KV precision/length, expert residency, offload tier and
    concurrency. Return a typed hard limit or a separate, explicitly selected
    fallback profile; prohibit silent cloud escalation, silent CPU fallback
    or swapping between model/quantization identities (Target: v3.0.0).
  - [ ] Establish quarterly model-candidate refresh from maintained open
    leaderboards, with no automatic production promotion. Candidate closure
    requires artifact availability, license review, conformance tests,
    same-task/same-hardware benchmark parity, quality and security evaluation,
    operational runbook and an approved rollback model (Target: v3.0.0).
  - [ ] Add a preflight memory plan for 27B–35B models that separates weight storage, GPU layer residency, KV cache, runtime buffers and expert-cache/offload tier before model loading. Return a typed hard limit or explicit degraded placement result; never describe mmap or SSD page-in as resident RAM/VRAM and never silently fall back from requested GPU placement to CPU execution (Target: v3.0.0).
  - [ ] Qualify multi-token generation as two distinct paths: the existing exact draft/verify path and, only for backends that advertise it, native multi-token prediction. Publish acceptance rate, rejected-token work, output-distribution/quality delta, TTFT/TPOT and peak VRAM/RAM for prompt/output classes where both paths are supported (Target: v3.0.0).
  - [ ] Define an MoE execution matrix for total versus active parameters, expert count/activation, CPU/GPU residency, expert-cache eviction and offload I/O. Require explicit `UNSUPPORTED`/memory-pressure outcomes; never treat the catalog label alone as a runtime guarantee (Target: v3.0.0).
  - [ ] Evaluate full, flash, sparse and linear attention separately for long-context correctness, retrieval/quality, allocator fragmentation, TTFT, TPOT, peak KV memory and p99 at 8K/32K/128K tokens where the backend/model supports those lengths (Target: v3.0.0).
  - [ ] Evaluate architecture-native layer looping only through a model/backend capability and immutable model manifest. Reject incompatible weights/configuration and quantify loop count, result drift, latency and peak working memory; do not repeat generic model layers in ThemisDB as a synthetic approximation (Target: v3.0.0).
  - [ ] Extend the existing bounded n-gram `LookupDecoder` with an explicitly versioned RAM/SSD-resident table format only after documenting tokenization/model compatibility, integrity, admission/eviction, I/O latency, tenant/content isolation and fallback. Measure hit rate, proposal yield, accepted tokens, p99 lookup latency and memory/SSD bytes; prompt/output correctness must remain governed by target-model verification (Target: v3.0.0).
  - [ ] Benchmark at least two representative hardware classes and mixed prompt/output lengths under concurrency; report TTFT/TPOT, output tokens/s, peak KV memory, OOM and quality deltas (Target: v3.0.0).
  - [ ] Add distributed/tenant saturation and recovery tests before enabling cross-node policy changes by default (Target: v3.0.0).
- **Dependencies:** Waves 1, 2 and 4; working representative hardware and model artifacts.
- **Risk / trade-off:** quantization may reduce memory while changing model quality; preemption may increase tail latency; GPU-specific tuning can fragment support.
- **Success metric / validation:** proposed target of ≥20% aggregate output-token throughput gain at matched concurrency with p99 TTFT/TPOT within the approved SLO and ≤0.5 percentage-point change on human-reviewed quality metrics; otherwise retain the baseline. Long-context candidates must report exact output equivalence or a separately approved quality bound, bounded memory, and no cross-tenant cache/lookup leakage. Each 27B–35B hardware profile must complete a fixed 30-minute mixed-workload run with no unreported OOM, swap storm or placement mismatch; a 4-bit weight file alone is insufficient evidence that the configured context and latency profile fit. Portfolio routing must reproduce the same selected model/placement for identical policy, hardware and artifact inputs, and any fallback must appear in the response metadata/audit event. RAM/SSD lookup is accepted only when verified-token yield exceeds baseline draft/lookup overhead on the approved workload. Re-run the same-profile benchmark, quality, fault-injection and sanitizer suites.

#### Wave 6 — Auditable operation and release qualification (P1; estimate: 4–6 engineer-weeks)

- **Goal:** make deployment, monitoring and model lifecycle reproducible across editions and supported backends.
- **Tasks:**
  - [ ] Version and document trace/metric schemas, model and adapter provenance, policy configuration, audit access/retention, and incident-response ownership (Target: v3.0.0).
  - [ ] Add release artifacts linking benchmark/evaluation outputs to source revision, model/tokenizer fingerprints, configuration and supported backend matrix (Target: v3.0.0).
  - [ ] Validate least-privilege model loading, tenant isolation, data deletion/retention and fail-closed behavior in release qualification (Target: v3.0.0).
- **Dependencies:** Waves 3 and 4; governance, security and operations owner sign-off.
- **Risk / trade-off:** observability and provenance increase storage/operational burden; minimize collected content and make retention configurable.
- **Success metric / validation:** every release candidate has a complete, immutable evidence bundle; all tenant-isolation and policy-negative tests pass; no prompt or secret content is present in telemetry artifacts; required security/governance sign-offs are recorded.

### Risks, trade-offs and open assumptions

- The effort figures are preliminary engineer-week estimates, not schedule commitments; they exclude upstream backend work and hardware procurement.
- The v2.5.0 scope is aligned with the repository's next planned minor version. v3.0.0 remains strategic; release timing and whether public APIs break require maintainer approval under the root release/versioning process.
- The target hardware/model matrix and release SLOs are not fixed by this research task. Establish them in Wave 1 before treating any proposed threshold as a release gate.
- Research-paper gains are workload-, model- and hardware-specific. In particular, do not assume KIVI/PagedAttention/Orca results transfer directly to llama.cpp, current plugin implementations or supported accelerators.
- The five-probe synthetic RAG fixture is too small to support broad quality claims. Dataset licensing, privacy, representative languages and human-review capacity remain open.
- Current scheduler quotas use `request_id` as the available user key in `continuous_batch_scheduler.cpp`; tenant identity and authenticated principal propagation must be agreed before treating quota isolation as a production control.

### Module Evidence Summary (2026-07-19)

**Doxygen Documentation:**
- [x] All 90 .cpp source files have Doxygen @file headers with maturity/quality metadata
- [x] Canonical Doxygen format applied to final_layer_orchestrator.cpp and model_switch_workflow.cpp

**Build & Test Evidence:**
- Build preset: `windows-release`
- Test target: `module_llm_test_active_vram_allocator_focused`
- Latest validation: 2026-07-19
- Result: PASS (exit 0, [  PASSED  ] 45 tests)
- Test timeout budget: 120s

## Wiki Secondary Index — Phase A (2026-07-27)

### Implementation units delivered

- [x] `wiki_index_store.cpp` — `WikiIndexStore` (BM25 + HNSW + RRF) + `JsonWikiIndexReader`
- [x] `wiki_chunk_splitter.cpp` — `WikiChunkSplitter` (heading-aware, sliding-window)
- [x] `wiki_rag_source.cpp` — `WikiRagSource` (RAGStageHandler, fail-closed default with explicit fail-open compatibility mode)

### Test coverage

- [x] `tests/llm/test_wiki_index_store.cpp` — WIS-01..17 unit tests
- [x] `tests/llm/test_wiki_rag_quality.cpp` — WISQ-01..05 quality gate tests
  (Recall@5 ≥ 80 %, latency < 200 ms/10 queries on 100 chunks)
- [x] `tests/llm/test_llm_doku_rag.cpp` — RAG-01..12 doku.db CI test suite (2026-08-24)
  - RAG-01..07: existing BM25/HNSW/RRF/phase/AdaLoRA/community/latency gates
  - RAG-08: Golden dataset keyword gate (≥ 1 expected keyword per entry in Top-5)
  - RAG-09: Golden dataset Recall@5 ≥ 80 % across all curated entries
  - RAG-10: Source-hint presence gate (expected doc source in Top-5 results)
  - RAG-11: Median query latency < 500 ms across all golden-dataset queries
  - RAG-12: Golden dataset schema/size/distribution guard:
    - minimum dataset size ≥ 110 entries
    - distribution 20 % general / 30 % specific / 50 % specialized (±3 % tolerance)
    - specialized entries must be tagged as rare/non-generic knowledge points
- [x] `tests/llm/data/themisdb_rag_golden_dataset.yaml` — 110 curated Q/A entries (2026-08-24)
  - Levels: 22 general (20 %), 33 specific (30 %), 55 specialized (50 %)
  - Categories: architecture, roadmap, AdaLoRA/training, branch/release, build, API contracts
  - Generated bootstrap script: `scripts/generate_rag_golden_dataset.py`

### Phase B (2026-07-27, partial delivery)

**Delivered:**

- [x] Fix `ingestion::BaseEntity` → `themis::BaseEntity` type mismatch in
      `wiki_index_store.cpp` — `writeChunk()` and `writeBatch()` now build
      storage-compatible entities via `chunkToEntity()` that uses
      `themis::BaseEntity::setField()`.  The `entityToChunk()` dead-code stub
      (which referenced the non-existent `getProperty()` API) was removed.
- [x] `tests/llm/test_wiki_index_store_phase_b.cpp` — WIS-B-01..16
      RocksDB-backed integration tests covering: construction, empty query,
      BM25-only retrieval, KNN-only retrieval, hybrid RRF, `writeBatch()`,
      `top_k`, `min_score`, pre-embedded chunks, concurrent reads,
      writer+reader concurrency, score monotonicity, `flush()` no-op, query
      embedding cache, and multi-doc-id ingestion.
- [x] Thread-safety hardening: removed `const_cast<EmbeddedLLM&>(llm_)` from
      `query()`; added `mutable EmbeddedLLM* llm_ptr_` +
      `mutable std::mutex query_embed_mutex_` +
      `mutable std::unordered_map<...> query_embed_cache_` so query-embedding
      caching is race-free under concurrent readers.

**Remaining (Target: Q3–Q4 2026):**

- [ ] Reconcile `WikiIndexStore` → `IWikiIndexReader` → `WikiRagSource`
  failure/completeness and batch-write contracts with the
  [LLM Wiki integration plan](../llm_wiki/ARCHITECTURE.md#direct-workspace-reader-query).
  The current vector-only result cannot convey BM25/KNN failures, and batch
  secondary/vector writes have no documented all-or-nothing guarantee.
  Define explicit error/partial outcomes and a recoverable index consistency
  strategy; test each backend failure, genuinely empty results, partial batch
  writes, retries and restart using the actual reader and RAG adapter. Do not
  claim the core plugin is already connected to this index. (Target: Wave B
  contract gate)
  - Make readiness reflect selected backend initialization, and hydrate
    content plus source/line metadata from the authoritative stored record
    before producing a RAG candidate; report missing/corrupt records explicitly.
    Test BM25-only, vector-only and hybrid reads before and after reopening
    RocksDB, including deleted records and backend initialization failures.
  - Bind chunk and query embedding-cache identity to the actual model/adapter
    revision and scope, and specify finite limits and invalidation on model
    change; gate legacy cache migration on verifiable identity. Test same
    content/query across different model revisions, eviction, and restart.
- [x] Persistent embedding cache keyed by chunk_id in RocksDB (2026-08-09: WikiIndexConfig::enable_persistent_cache; lazy RocksDB lookup via fetchPersistedEmbedding + persistEmbedding)
- [x] Embedding dimension auto-probe on first `embed()` call (2026-08-09: WikiIndexConfig::auto_probe_dim; probeEmbeddingDim() called on first write; dim_probed_ atomic guard)
- [x] Streaming ingest via `WriteBatch` with configurable batch size (2026-08-09: WikiIndexConfig::batch_size, default=32; writeBatch() uses config batch size instead of hardcoded 32)

---

## In Progress

- [~] Cross-node and shard-aware inference hardening (Target: Q3 2026) — COMPLETE 2026-08-16
- [~] Runtime cancellation semantics and timeout behavior consistency across engine variants (Target: Q3 2026) — cancellation remains backend-dependent; synchronous `ILLMPlugin::generate()` cannot guarantee a wall-clock deadline for a non-cooperative backend.
- [~] Managed inference bounds: explicit model/plugin routing, fail-closed unknown-model handling, non-queueing limits of 8 active operations process-wide and 4 per resolved model, one combined 1 MiB input byte cap, 4096 generated/response-budget token limit, and 32768 RAG context-window token ceiling. In-tree direct generation, RAG, embedding, subagent, draft-token and target-logit dispatches now share admission with manager calls. GPU-backed operations require a backend-provided peak incremental VRAM reservation and configured per-device inference budget; `LlamaCppPlugin` reads `inference_vram_device_id`, `inference_vram_budget_mb` and `inference_vram_reservation_mb`. Reservations are aggregated per device and released on return/exception; missing or over-budget estimates reject without queueing, retry, CPU fallback or eviction. Focused regressions are added, but configured CMake/CTest execution, real-model, TSan, platform, hardware and 2×-capacity OOM evidence remain open. The byte cap is not a token estimate; token settings remain backend token budgets.
- [x] **AI-08 / #8191 — concurrency-claim truth reset:** the unsupported 1024-request/single-GPU throughput statement was removed from `THREADING.md`. The documentation now describes only source-enforced admission limits and explicitly separates admission behavior from hardware throughput evidence; focused C++ regressions plus the documentation-claim guard prevent reintroduction.
- [~] Runtime benchmark and regression gate alignment for RAID/RAG-heavy inference paths (Target: Q3 2026) — COMPLETE 2026-08-16
- [x] Source-validated runtime gap closure follow-up (Target: Q4 2026)
  - [x] remove the remaining STUB #261 / STUB #263 draft-token fallback paths in `inference_engine_enhanced.cpp` so speculative decode no longer falls back to byte-modulo token IDs in production-style execution
    - [x] remote speculative-draft wiring now auto-uses `LlamaWrapper` tokenization when the draft or target plugin is a live llama.cpp backend, reducing byte-modulo fallback use in production-style execution
    - [x] remote speculative-draft text no longer byte-modulo-falls back when no tokenizer bridge is available; it now retries the local draft model instead
    - [x] local speculative-draft fallback now also auto-uses `LlamaWrapper` tokenization when the draft or target plugin is a live llama.cpp backend
    - [x] local speculative-draft tokenizer-bridge failures now fail closed back to the target-model path instead of synthesizing byte-modulo token IDs
    - [x] generic non-llama plugin paths now fail closed back to the target-model path when no tokenizer bridge or known native llama-backed draft-token implementation is available
  - [x] replace the STUB #262 target-logit heuristic in `inference_engine_enhanced.cpp` with a real llama-backed bridge or fail-closed target path
    - [x] `LlamaWrapper` / `LlamaCppPlugin` target plugins now compute exact `K+1` target-logit rows for the supplied speculative draft tokens
    - [x] invalid or missing `TargetLogitsFn` injections now auto-retry the native llama-backed target-logit bridge before giving up
    - [x] unsupported generic target plugins now fail closed back to normal target generation instead of fabricating peaked target logits
  - [~] replace simulation-backed validation/telemetry defaults in `gpu_memory_manager.cpp` and `production_validator.cpp` with hardware-backed checks or explicit disabled-state contracts
    - [x] `production_validator.cpp` stress-test execution now fails closed without an attached inference engine instead of synthesizing local responses
    - [x] `gpu_memory_manager.cpp` now keeps CUDA-absent / no-runtime paths in an explicit unavailable state instead of reporting simulated healthy/available GPUs or simulated peer-access success
  - [x] close `GPUTensor` CUDA dtype-conversion gap (Target: Q4 2026)
    - [x] FP32/FP16/BFLOAT16 conversions now dispatch the linked native CUDA
      kernels for CUDA tensors; mixed-precision cross-conversion uses an
      on-device FP32 staging tensor
    - [x] removed the callback/injected-host-data bridge and GPU-to-host
      round-trip fallback; CUDA errors and unsupported enabled GPU backends
      now fail closed
    - [x] retained the real CPU conversion path and replaced bridge-only
      assertions with focused reduced-precision CPU regression tests
    - [x] made upload/download allocation-ABI correct for FP16/BF16 transfers,
      preserved result dtype for clone/fill/arithmetic/transpose/matmul, and
      rejected dtype-mismatched operands
    - [x] dispatched CUDA reduced-precision arithmetic to the matching native
      kernels; unsupported HIP reduced-precision operations fail closed, and
      Vulkan/DirectX use only dtype-aware transfer staging
    - [~] CUDA runtime/hardware and sanitizer evidence for the dtype-specific
      kernel paths remains open; focused CPU transfer/arithmetic regressions
      are the available non-accelerator gate
  - [x] close the remaining simulation-heavy distributed-training paths in `distributed_training_coordinator.cpp`
    - [x] gradient collection/broadcast/health now fail closed or mark shards unavailable when no `ShardRouter` transport is configured
  - [x] source-integrity remediation for orchestration control path completed: compile-breaking token corruption in `ai_orchestrator.cpp` (token estimation, tenant budget override resolution, and cost-model method signature) removed and source-validated (Delivered: 2026-09-07)
- [x] GA Sign-off evidence bundling for delivered P5-L01/P5-L02 hardening (Target: Q3 2026 → delivered 2026-08-04)
  - [x] P5-L01 EXS tests (28 exception-safety tests) and P5-L02 MEM tests (24 memory-leak tests) PASS (`tests/llm/test_llm_phase5_hardening.cpp`)
  - [x] Residual-risk items documented in `docs/governance/GA_PROMOTION_SIGN_OFF.md`
  - [x] Evidence linked into root gate board and `FINAL_GA_READINESS_CHECKLIST.md`
  - [x] Attach residual-risk register for exception-safety/memory/recovery paths (Target: Q3 2026)
  - [x] Reconfirm focused + release-critical regression proof on current `develop` baseline (Target: Q3 2026)
  - [x] Link ownership/failure-mode sign-off evidence into root gate board docs (Target: Q3 2026)
- [~] **Multi-Subagent LLM Orchestration** (Target: Q3 2026, Phases A–E)
  - [x] **Phase A**: SubagentConfig + SubagentFactory API contracts (`include/llm/subagent_config.h`, `include/llm/subagent_factory.h`) → non-breaking, opt-in
  - [x] **Phase B**: SubagentLifecycleManager with resource tracking (integrated in `src/llm/subagent_factory_impl.cpp`)
    - Evidence: Runtime lifecycle now uses plugin load/warm/infer/unload paths with deterministic error codes and quota reset implementation (`src/llm/subagent_factory_impl.cpp`, tests in `tests/llm/test_subagent_orchestration_focused.cpp`)
  - [x] **Phase C**: SubagentCoordinator with parallel fan-out + merge strategies (`include/llm/subagent_coordinator.h`, `src/llm/subagent_coordinator_impl.cpp`)
    - Evidence: MAJORITY_VOTE/BEST_SCORE now apply normalized semantic buckets, quality scoring, and merge diagnostics (`src/llm/subagent_coordinator_impl.cpp`, tests in `tests/llm/test_subagent_orchestration_focused.cpp`)
  - [x] **Phase D**: Comprehensive hardening tests SO-01..SO-48 (`tests/llm/test_subagent_orchestration_focused.cpp`)
    - Evidence: Added focused runtime/negative-path coverage for subagent lifecycle and coordinator partial-failure merge behavior (`tests/llm/test_subagent_orchestration_focused.cpp`)
  - [~] **Phase E**: Operational deployment guide + ROADMAP updates (in progress)
  - [x] Runtime closure: enhanced, async and subagent inference acquire one exact `RuntimeSlotManager` slot per call, reject absent/mismatched identities, and keep SharedWorkerPool/AIOrchestrator fanout on TBB. Slot LoRA activation validates and materializes through `loadLoRAForSlot`; the subagent plugin compatibility adapter was removed.
- [~] **MODULE_GAPS.md Closure** (Target: 2026-08-31, Parallel Execution)
  - [~] Phase 1: Critical Structural Fixes (braces, thread-safety, RAII) → 4 parallel sub-agents
    - [~] Braces imbalance in 37 files (Sub-Agent: llm-braces-critical-fixes)
    - [~] Data-race synchronization fixes (Sub-Agent: llm-thread-safety-fixes)
    - [~] Resource leak / RAII wrappers (Sub-Agent: llm-raii-resource-fixes)
  - [~] Phase 2: Documentation Enhancements (11,074 DOC gaps)
    - [~] Module architecture & design docs (Sub-Agent: llm-documentation-enhancements)
    - [~] Inline code comments & Doxygen headers (Sub-Agent: llm-documentation-enhancements)
    - [~] Operational runbooks & troubleshooting guides (Sub-Agent: llm-documentation-enhancements)
  - [x] Phase 3: Code Quality & Performance (150+ medium/low gaps) — Completed 2026-08-26
    - [x] Exception-safety patterns & tests — top-5 methods hardened (`~MLModelManager` noexcept, `deployModel`/`updateModel` rollback on exception, `loadModel` VRAM cleanup on throw); 20 tests in `tests/server/test_wave7_server_llm_hardening.cpp`
    - [x] Performance optimization (copy overhead) — `inferAsync` callback moved into lambda; `loadLoRA`/`unloadLoRA` gossip shard_id moved to announcement struct (eliminates second copy)
    - [x] Security hardening (LLM input validation, injection prevention) — combined 1 MiB prompt/system/RAG input byte limit (not token estimation), lora_id alphanumeric regex, max_tokens 1–4096, temperature 0–2; `THEMIS_WARN("[SEC] ...")` on each rejection (`llm_api_handler.cpp` B2)
  - [x] Phase 4: Testing & Validation
    - [x] 40+ focused hardening tests (thread-safety, exception-safety, resource cleanup)
    - [x] Performance regression gates established
    - [x] AddressSanitizer / ThreadSanitizer validation
  - [x] Deliverables
    - [x] GAP_CLOSURE_IMPLEMENTATION_GUIDE.md (created 2026-08-17)
    - [x] REMEDIATION_PATTERNS.md with standardized fix patterns (created 2026-08-17)
    - [x] All 12,474 gaps tracked, closed, or deferred with justification

## Planned Features

- [x] End-to-end distributed draft/verify optimization in speculative decoding paths (COMPLETE 2026-08-16) — `SpeculativeDecoder` remote-draft shard wiring and distributed end-to-end optimization completed in Wave A-8. Batch aggregation ≥8× speedup verified.
- [x] Stronger operational isolation for multi-tenant adapter lifecycle and cache surfaces (Target: Q4 2026)
- [x] Extended operator diagnostics for model routing, queue pressure, and policy-deny causes (Target: Q4 2026)
- [~] Wave B B3: multi-task LoRA shared-base/domain-gating/joint-loss rollout (Target: Q1–Q2 2027) — core impl + ablation/benchmark tests done
- [ ] Qualify smaller local-model/tokenizer/quantization capabilities and approved local model/LoRA routing before expanding optional provider adapters (Target: Q2 2027 proposal).
- [ ] Specify bounded native retrieval/tool/prompt-planning loops, locality/egress policy and aggregate resource admission without framework dependencies in core (Target: Q2 2027 proposal).
- [~] Implement the file-based Agent Skill MVP with metadata-only discovery, explicit instruction/resource loading, and mode-scoped tool access; representative performance evidence remains pending (Target: Q2 2027 proposal; design and phase gates below).
- [~] Add host-side skill delegation contexts with exact permission attenuation, fixed principal/tenant, monotonic expiry, and shared aggregate budgets; delegated ToolRegistry/agentic dispatch and first native executor enforcement are implemented, while RAG enforcement and focused CTest execution remain pending (Target: Q2 2027 proposal).
- [~] Add opt-in native cross-model skill executors beginning with `asset-impact-analysis`: graph-scoped outgoing traversal plus host-bound TSStore window comparison now has delegated registration and shared candidate/content metering; focused CTest execution remains pending (Target: Q2 2027 proposal).
- [ ] Integrate tokenizer-exact final RAG admission and verify ordinary database availability and p95/p99 under concurrent native inference (Target: Q2 2027 proposal).
- [~] Qualify AdaLoRA artifact promotion and Multi-LoRA request activation/
  composition separately, including base compatibility, cache validity,
  in-flight lifecycle and explicit required-adapter failure
  (Target: Q2 2027 proposal).
  - [~] Scope MVCC training snapshots to an explicit tenant and reject
    unscoped selectors. This does not authorize callers or isolate the adapter
    registry; regeneration and HTTP training remain blocked until trusted
    principal propagation and tenant-scoped adapter lifecycle are implemented.
  - Breaking change (2026-12): the removed HTTP push receiver's standalone
    `AdapterSyncManager` sender and the in-memory sharding distribution path
    are retired, with no shim or migration fallback. Generic secure transport,
    local adapter storage and consistency checking remain. A strict canonical
    manifest-command codec is implemented. The local file-backed
    `AdapterBlobStore` and domain-separated 1 MiB SHA-256 Merkle primitives are
    also implemented, including durable local `PublicationGrant` retention
    metadata. Grant persistence is not authorization; caller-side admission
    remains required. `AdapterBlobStore` now also supports checksummed,
    durable local resumable receive staging and verified CAS finalization;
    bounded range reads scan once per range and produce individual proofs.
    Durable local version references and explicit-deadline GC are implemented,
    but require authoritative caller reconciliation. These are not RPC wiring
    or peer authorization. WP-T3 also has a local two-file CAS preparation
    helper that produces manifest artifact descriptors from stored byte
    metadata; it is not wired to publication and does not verify admission,
    retain blobs or establish authority. A separate bounded preparation entry
    point requires signed portable binding v1 for tensor descriptors, metadata
    and data first; it does not bind the GGUF or validate LoRA semantics.
    The production orchestrator publication path now prepares both CAS
    artifacts, waits for owner commit/apply and persists a shard publication
    grant. mTLS ShardRPC exposes strict manifest read/publish and bounded blob
    streaming with explicit identity bindings. Consumer follow validates pinned
    federation/domain identity, verifies and retains blobs before consumer Raft,
    then activates only after consumer apply. Native AdaLoRA GGUF/checkpoint
    training remains a separate local path because it has no signed portable
    artifact. Remaining qualification is multi-process mTLS/restart, failover,
    throughput and tenant-scoped HTTP admission.
  - Providers/consumers: training orchestrator, HTTP ingress, manifest/transport
    and Multi-LoRA runtime. Invariant: a tenant/domain/model has one fenced
    owner and consumers serve only a verified, committed compatible digest;
    no source documents are distributed. The direct HTTP job routes currently
    fail closed with 503; wire a genuine job and keep local artifact,
    registration and replicated activation outcomes distinct. Test real
    ingress, absent backend/signer, partial transfer, wrong tenant/model,
    stale owner, leader failover, idempotent retry and replica restart.
  - Runtime provider/consumer: `MultiLoRAManager` and all request/cache paths.
    Bind immutable artifact identity and model generation, pin in-flight
    residency and invalidate or reject stale cache hits. Test same-ID changed
    weights/base/scale, revoked/unloaded adapter, application failure, concurrent
    unload/generation, cross-tenant same-key and similar-prompt cross-model/
    cross-adapter cache hits, and restart; no base-only response may claim the
    adapter.
  - Bound queued training data and transfer buffering with explicit admission
    and cancellation/shutdown behavior; test saturation and interrupted
    transfers. Measure on real workloads rather than asserting speedups.
- [ ] Qualify GPU-trained native Attention/MLP LoRA artifacts with Multi-LoRA
  serving and shared VRAM/inference admission; track real GPU training and
  CPU/GPU parity gates in [the training roadmap](../training/ROADMAP.md)
  rather than equate GPU inference offload with training support
  (Target: Q2 2027 proposal).
- [ ] Verify tensor-layer selection-to-llama.cpp handoff with measured
  reconstruction/task-quality bounds; do not infer direct tensor execution
  from storage/summary interfaces (Target: Q2 2027 proposal).

### Native Hybrid and Application Interoperability (Proposed; Target: Q2 2027)

- **Phase 1 — Design / API Contract:** inventory `ILLMPlugin`
  implementations, `ModelRouter`, `OpenAICompatAdapter`, MCP tool calls, and
  their current tests; specify local model/tokenizer capabilities, trusted
  execution boundaries and aggregate session/locality budgets.
- **Phase 2 — Core Implementation:** implement the approved versioned
  native capability and admission contract using existing llama.cpp/RAG/tool
  surfaces; keep framework dependencies optional and outside core.
- **Phase 3 — Error Handling & Edge Cases:** define unsupported features,
  malformed responses, credential failure, rate limiting, deadlines,
  cancellation, partial streams, insufficient evidence, denied egress,
  exhausted resources and retry/idempotency behavior.
- **Phase 4 — Tests:** run the same contract suite against each declared
  provider for tool calls, streaming, structured output, errors, and policy
  enforcement; cover final token budgets, loop termination, native model
  failure, and database progress under inference load. Registration alone is
  not evidence of compatibility or isolation.
- **Phase 5 — Performance / Hardening:** benchmark matched direct and adapted
  local-model requests at fixed context budgets; measure task quality,
  database p95/p99, prefill/decode and shared RAM/VRAM under contention.
- **Phase 6 — Documentation & Acceptance:** publish the provider capability
  matrix, compatibility/migration policy, operational guidance, test results,
  and owner approval before changing public APIs.

**Acceptance:** every declared supported model/backend passes its capability
suite; admitted final prompts plus reserved output fit the selected model
window; configured loops/fan-out terminate within their defined budgets;
unauthorized tools/egress are rejected; inference unavailability does not
disable ordinary database operations. Performance thresholds require matched
mixed-workload baselines and owner approval. See
[`ARCHITECTURE.md`](ARCHITECTURE.md) and
[`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md); none of these targets asserts
current end-to-end enforcement or new external-provider support.

### Skill-accessible data toolbox (proposed; owner: `llm` and `server`)

This work extends the portable skills MVP; it is not evidence that data tools
are available to a skill or that an HTTP host has been merged. Existing MCP
tools and ordinary `ToolRegistry` handlers do not automatically enforce
`SkillDelegationContext`. Admission, operation authorization and execution
must remain separate. The contract and test matrix are specified in
[FUTURE_ENHANCEMENTS.md](FUTURE_ENHANCEMENTS.md#skill-accessible-data-toolbox).
The `themisdb-data-tool-guidelines` package supplies optional instructions;
it does not automatically attach to other skills or grant tool access.
The HTTP server process bootstraps the opt-in catalog and shuts it down with
the server when LLM and HTTP support are built. Pinned selection and
non-expanding skill-mode restriction are composed by the separately opt-in
HTTP one-shot execution route; they do not enable ordinary MCP or global
provider access.

- [ ] **TOOLBOX-01 — Inventory and classify data tools** (Target: v2.5.0).
  Inventory MCP, native registry and module operations with their actual
  registration, caller, provider, authorization, read/write effects and
  limits; mark missing or unverified wiring unavailable. Include AQL,
  entity/schema, graph, vector, time-series, ingestion and administrative
  operations. Tool names alone are not authorization or read-only evidence.
- [ ] **TOOLBOX-02 — Define host admission and execution contracts**
  (Target: v2.5.0). Bind authenticated principal, tenant, selected skill and
  revision to host-issued exact capabilities; intersect them with mode and
  per-resource policy. Define schema, bounded budgets, deadline/cancellation,
  result provenance and errors before exposing any new handler.
- [ ] **TOOLBOX-03 — Integrate bounded read operations** (Target: v2.5.0).
  Admit one data-operation family at a time through delegated handlers with
  verified tenant/resource enforcement before provider access. Reject
  unsupported or unscoped operations; ordinary MCP bridging is not a
  delegation boundary. The internal fenced single-entity read is not admitted
  to skills: it rejects oversized values before their result copy, but lacks a deadline,
  and its direct leases do not cover later response publication.
  The production host now opt-in registers one bounded single-entity adapter
  behind authenticated HTTP one-shot execution. Exact mode intersection,
  route policy, credential/tenant fencing, collection grants, budgets and
  end-to-end composition are verified. The original exact read authorization
  is fenced through response construction and sensitive responses are
  non-cacheable with content-redacted audit records. Successful runs commit a
  closed-schema, encrypted, append-only tenant governance record before HTTP
  publication and survive storage restart; key, scope, collection-policy and
  record-schema failures suppress the answer. Cancellation, atomic external-
  policy revocation, at-rest field decryption semantics and all other data
  families remain open.
  Time-series admission is explicitly blocked: the current `TSStore` identity
  is global `(metric, entity)`, so a collection grant cannot establish series
  isolation. Do not wrap the ordinary `compare_timeseries_windows` registration
  as a delegated tool until storage identity and migration are tenant-safe.
- [!] Schema/metadata admission remains blocked. Build a dedicated
  tenant-scoped metadata provider rather than delegating the ordinary
  `SchemaManager` global scan/cache. Acceptance requires exact collection
  policy before provider access, bounded sampled-row and output-byte limits,
  values/ciphertext exclusion, corrupt-record failure semantics, cross-tenant
  negative tests and publication revocation coverage.
- [ ] **TOOLBOX-04 — Add a bounded multi-step host** (Target: v2.5.0).
  Preserve the existing one-shot contract; add opt-in bounded orchestration
  only after TOOLBOX-02/03, with explicit step, call, byte and time limits,
  cancellation, provenance and end-to-end failure propagation.
- [ ] **TOOLBOX-05 — Qualify effects separately** (Target: v2.5.0+).
  For each mutation or administrative operation define exact permissions,
  approval policy, idempotency, transaction outcomes and audit evidence.
  Until individually qualified, no write or administrative operation is
  granted through the skill host.
- [ ] **TOOLBOX-06 — Verify and document** (Target: v2.5.0+).
  Execute denied-before-provider, cross-tenant, prompt-injection, budget,
  timeout, cancellation and concurrent-call tests for every admitted family,
  plus end-to-end host tests and a reproducible performance baseline. Publish
  operator guidelines and record unresolved platform and release gates.

### Portable Agent Skill Packages (MVP; Target: Q2 2027 proposal)

The file-based MVP now provides metadata-only discovery results, explicit
instruction and resource loading, and opt-in tools gated by the active mode's
existing allowlist. Buffered discovery may read ahead into instruction bodies;
zero body-byte I/O remains unverified. Skill text remains untrusted guidance,
not authority to invoke tools.
The authenticated `HttpServer` also source-wires an opt-in pinned
Skill-to-RAG path: one selected skill is attached as untrusted context only
after separate skill-read and collection-read checks bind to the same non-empty
verified principal and non-empty tenant. Its default instruction cap is 16 KiB
and authorization is rechecked per request; the flow creates no reusable
delegation capability.
Policy reload timing, in-flight inference cancellation, focused HTTP test
execution and supported-platform qualification remain open. It is not
constrained by `SkillDelegationContext` and does not enable tool execution.
This implementation does not execute bundled scripts or persist packages in
ThemisDB. Guidance packages under `config/agent_skills/` remain inert; the
separately registered `analyze_asset_impact` executor is an opt-in native
graph/time-series tool and is not activated by package presence. The latency
target and default enablement remain proposals.

- **Phase 1 — Design / API Contract**
  - [x] Define `SKILL.md` metadata, package layout, registry operations, byte
    limits, and typed errors; use the existing mode/tool boundary without
    changing inference or plugin APIs.
- **Phase 2 — Core Implementation**
  - [~] Add read-only directory discovery that parses metadata only, with
    explicit instruction/resource loading and opt-in `ToolRegistry` tools.
    Remove buffered body read-ahead to meet the zero-body-byte I/O target.
- **Phase 3 — Error Handling & Edge Cases**
  - [~] Reject malformed/duplicate metadata, invalid encoding, oversized
    content, traversal, and observed symlinked package entries; publish refresh
    snapshots only after a complete successful scan. Path validation and file
    opening are not atomic against concurrent filesystem replacement; roots
    and their parents must be protected from untrusted writers.
  - [x] Revalidate the manifest path at load time so a post-refresh symlink
    replacement fails closed.
- **Phase 4 — Tests**
  - [~] Add focused discovery, loading, resource isolation, mode allowlist,
    invalid-input, symlink, and shipped-package regression tests; compile and
    execute the test target before marking the phase complete.
- **Phase 5 — Performance / Hardening**
  - [ ] Benchmark metadata-only discovery for 1,000 packages; proposed target
    is p95 <= 100 ms on documented release-CI storage, with zero
    instruction/resource bytes loaded during discovery. Keep the latency target
    provisional until a reproducible baseline and hardware profile are approved.
- **Phase 6 — Documentation & Acceptance**
  - [~] Document the supported format subset, package trust model, limits, and
    mode integration; publish focused test evidence before default enablement.

**Acceptance:** discovery returns names/descriptions without reading instruction
bodies or references (not yet demonstrated; buffered read-ahead remains);
content loads only through an explicit registry request;
only tools allowed by the active mode can execute; invalid or out-of-root
resources observed during validation fail closed when package roots and parents
are protected from untrusted modification; skills cannot grant permissions or
execute bundled scripts; existing mode packs and inference callers remain
compatible. The
initial implementation is filesystem-backed and read-only; database
materialization, vector-based catalog selection, dependency graphs, package
signing, and script execution require separate designs and approval.

### Agent Skills module extraction

The registry core now resides under `src/agent_skills/` in the
`themis_agent_skills` target; the ToolRegistry adapter remains in `llm`.
The existing `themis::llm` namespace is retained, while header paths change.
Package/revision identity, complete build matrix and release acceptance remain
open; see the [module roadmap](../agent_skills/ROADMAP.md).
The [source/build inventory](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot)
also identifies modular and root focused-test registrations that may compile
the registry directly or alias a canonical target. Record the actual configured
path before moving registry-only tests and retaining LLM adapter tests.

The module must not depend on LLM inference or `ToolRegistry`, execute scripts,
access Excerpt records, or grant permissions. The package/registry core is in
`include/agent_skills/` and `src/agent_skills/`; the optional
`ToolRegistry` adapter in `llm`. Keep `SkillDelegationContext` with the current
host/orchestrator boundary unless independent non-LLM consumers justify a
separately reviewed shared module. No compatibility alias or silent namespace
migration is assumed.

- **Phase 1 — Design / API Contract:** inventory current registry, package,
  adapter and call sites; define package/revision identity, ownership, errors,
  trust limits and source/API migration before changing public headers.
- **Phase 2 — Core Implementation:** add the independent `agent_skills`
  include/source layout and `themis_agent_skills` target; move only package
  discovery, validation and explicit loading into it; wire `llm` through a
  one-way adapter with no reverse dependency.
- **Phase 3 — Error Handling & Edge Cases:** preserve fail-closed validation,
  bounded reads, resource path isolation and current filesystem trust
  assumptions; define changed-package and load-time revision behavior without
  script execution, automatic installation or untrusted-root fallback.
- **Phase 4 — Tests:** add module-owned registry tests under
  `tests/agent_skills/`; retain separate LLM adapter/dispatch tests; prove the
  core target builds and tests without linking `themis_llm`, and verify mode
  allowlists and failure propagation through the adapter.
- **Phase 5 — Performance / Hardening:** establish reproducible discovery and
  explicit-load baselines, including the proposed 1,000-package p95 target and
  zero instruction-body bytes during metadata discovery; retain filesystem
  race and untrusted-writer limitations until mitigated and tested.
- **Phase 6 — Documentation & Acceptance:** add the new module's required
  architecture, roadmap, API and operational/security docs; update install,
  package and migration guidance; record exact build, focused CTest and
  performance evidence before marking extraction complete.

**Extraction acceptance:** `agent_skills` has an independent public contract,
target and focused tests; it has no LLM/Excerpt dependency; orchestration
adapters depend on it in one direction; the existing package trust, mode and
authorization constraints remain explicit. Namespace/API compatibility,
release timing and any migration alias require explicit review. The retained
namespace and changed header paths were selected for this extraction.

The `SKILL-HOST-01` selection-association slice is implemented as
`SkillSelectionIssuer` in `llm`: trusted hosts can issue an opaque association
that pins canonical root, name, manifest/resource revisions, authenticated
principal/tenant, resolved mode, allow decision and monotonic evaluation time.
Immediate revalidation is exact and read-only. `main_server` now owns an Agent Skills runtime activated from a validated mode
spec before listeners. The authenticated `HttpServer` route
`GET/POST /api/v1/agent/skills` receives the host-owned selection only after
scope, principal, tenant and policy checks; POST rejects stale manifest
revisions before inference and creates an isolated per-request orchestrator.
Its mode disables retrieval, injects the selected instructions as untrusted
guidance, and allows only the three selection-bound read-only skill tools.
Bootstrap now rejects a mode pack unless it contains exactly one Agentic mode.
Each selected Agentic inference forwards only registered tools accepted by
`ToolRegistry::isAllowed`, including the active deny rules; other mode types
receive no tool definitions. Returned provider failures remain failed even
when the provider includes partial text. A successful catalog refresh restores
runtime readiness after a transient refresh failure when the validated mode
pack remains available.
There is no network MCP route and the HTTP operation is one-shot, not a
multi-step loop. It grants no database, retrieval or effect operation. The
providers that translate `InferenceRequest::tools` into mandatory
grammar-constrained tool-call output may not support a free-form final answer
in this one-shot operation; it does not dispatch a tool and then request a
second model response.
The incomplete `domain_follower.cpp` integration is no longer in the modular
LLM source inventory. LoRA manifest RPC owner publication, artifact streaming
and consumer replication remain unsupported; `sharding.lora_manifest_rpc`
must not be enabled until the full server contracts and end-to-end tests exist.
The Windows Debug `themis_server` build reported on 2026-12-12 predates this
rollback and does not validate the current LoRA RPC startup path.
`test_route_authorization_ingress_server_FocusedTests` passed and covers the
actual loopback TCP listener, authorization and revision behavior,
successful fake-provider inference, and drain of two concurrent in-flight
inferences during shutdown. On 2026-12-13, the rebuilt listener CTest passed
1/1 in 109.54 seconds and the direct
`AgentSkillsInferenceDrainsBeforeServerStopReturns` GoogleTest passed 1/1 in
8.198 seconds and passed three additional consecutive repetitions (3/3).
Both provider calls entered before shutdown; the stop waited until release
and both HTTP 200 responses completed. This is bounded
two-request coverage, not sustained-load or bounded-shutdown evidence. The
focused host-bootstrap CTest passed 1/1. The launched
`agent_skills_server_process_e2e` also passed, verifying metadata-only
listing, unauthenticated denial, tenant binding, and list-only policy denial
of POST. The listener and process tests passed together 2/2 on the final
rerun. A fresh Windows Debug process run also passed against the staged
`runtime` install component's `bin\themis_server.exe`; this does not verify a
generated CPack archive or installer. A component-scoped CPack ZIP was then
generated with `CPACK_ARCHIVE_COMPONENT_INSTALL=ON` and
`CPACK_COMPONENTS_ALL=runtime`. After extraction, the process E2E passed
against the ZIP's `bin\themis_server.exe`, covering authenticated listing,
tenant binding and exact list-only policy. This verifies only the Windows
Debug runtime-component ZIP. A subsequent full monolithic Windows Debug CPack
ZIP was generated after building the missing Geo shader and
`themis-vector-legacy-assessment` tool. Extraction confirmed the server,
`haversine_distance.comp.spv`, and assessment tool were present; the process
E2E passed against the archived `bin\themis_server.exe`. CPack emitted
developer warnings for CMP0207 path normalization. This verifies the Debug
ZIP, not a release package. WIX generation initially lacked `candle.exe`; a
repository-signature-verified WiX 3.14.1 NuGet package was staged temporarily.
WiX Light failed under the long temp path with LGHT0103 for staged files whose
path length was 283 characters, even though those files existed. Repeating
with the short output prefix `C:\wxs-agent\packages` generated the
151,114,552-byte MSI. Windows Installer administrative extraction succeeded
and the Skills process E2E passed against the extracted `themis_server.exe`.
This validates MSI payload extraction, not a registered install, upgrade or
uninstall. The configured MSI component allow-list
`runtime;tools;models;documentation` omits `shaders`; the extracted MSI had no
SPIR-V files, unlike the ZIP, so shader availability is not covered by this
Skills E2E. The two Skills-specific listener GTests passed directly together
(2/2, 12.4 seconds). A later combined CTest rerun passed the process E2E but
timed out the full listener suite at 120 seconds during concurrent builds.
Human transport and E2E acceptance for this Agent Skills scope was granted on
2026-12-13. Broader drain-under-load evidence, delegated action
authorization, registered MSI install/upgrade/uninstall, the full
product/platform build matrix, and overall production/GA readiness remain open
gates; these focused results do not close `SKILL-HOST-01`.

### Proposed Excerpt and Skill integration

`agent_skills` and `excerpt` are separate target modules. Excerpt may persist a
reference to an admitted skill identity/revision, but does not embed or call the
skill registry. The trusted host/LLM adapter resolves that reference and
coordinates separately authorized calls. Excerpt-owned entity/evidence
contracts and the Agent Skills package/revision contract must be accepted
independently before the skill-enabled Excerpt slice.

The [proposed entity ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md#skill-system-independent-modules-host-coordinated-integration)
defines the separate module boundaries and host-coordinated integration.
Current registry behavior remains read-only and opt-in; it does not yet provide
immutable skill revisions or entity bindings. Existing RAG handlers are not
automatically delegated or authorized.

- [ ] Coordinate the host-integration portions of [EXC-S01 through EXC-S04](../llm_wiki/ROADMAP.md#excerpt-migration-proposal) after both module contracts are accepted: explicit entity binding, verified loaded package/resource revisions, delegated Excerpt/RAG enforcement and real-path isolation/budget/revocation/provenance tests. Preserve fixed principal/tenant, exact attenuation and shared aggregate budgets; no generated package installation or automatic publication. Excerpt and Agent Skills implementation gates remain owned by their respective roadmaps. (Target: proposed Excerpt skill acceptance gate; no release commitment)

### Wave 2-B: RAII & Resource Safety (Target: Q4 2026)

> **Source:** MODULE_GAP_ANALYSIS_WAVE2.md §Wave 2-B, gap scanner verified 2026-08-25  
> **Gap count:** 192 `db_connection_leak` (CRITICAL), 108 `resource_leaked_in_exception`, 118 `pointer_arithmetic_unbounded`

- [~] Implement `ScopedDbConnection` RAII wrapper — replace all 192 raw DB-connection acquires in `ml_model_manager.cpp`, `lora_storage_service_themisdb.cpp`, `inference_engine_enhanced.cpp` (Target: Q4 2026)
  - [x] `include/llm/scoped_db_connection.h` created (2026-08-26)
  - [x] `inference_engine_enhanced.cpp`: replaced `std::shared_ptr<void>` RAII hack with `ScopedDbConnection` for model-plugin acquisition guard (Wave-B L2, 2026-08-26)
  - Inputs: raw `getConnection()` call sites; bounded pool size config
  - Outputs: RAII-wrapped connections released on scope exit or exception
  - Constraints: zero new `db_connection_leak` findings post-fix; `valgrind --leak-check=full` clean
  - Errors: pool exhaustion → `ErrorCode::LLM_RESOURCE_EXHAUSTED`; test: `tests/llm/test_llm_raii_db_connections.cpp`
  - Perf: no throughput regression (benchmark: `bench_llm_hotpaths` LLM-01..LLM-08)
- [x] Fix `resource_leaked_in_exception` — `distributed_training_coordinator.cpp`: `saveCheckpoint` now writes to a `.tmp` file and renames atomically; partial-write on exception no longer corrupts checkpoint (Wave-B L3, 2026-08-26)
- [x] Bounds-check all pointer arithmetic in `gpu_memory_manager.cpp` — 5 `pointer_arithmetic_unbounded` sites in GPU/CPU defrag paths guarded with explicit `offset + bytes > total` check before every `memcpy`/`cudaMemcpy` (Wave-B L4, 2026-08-26)

### Wave 2-C: LLM Stub Replacement (Target: Q4 2026)

> **Source:** Semantic analysis 2026-08-25 — `inference_engine_enhanced.cpp` (8 stubs), `inline_training_engine.cpp` (5 stubs)

- [x] Replace the remaining speculative-decode fallback stubs in `inference_engine_enhanced.cpp` after the Wave-7 bridge work (Target: Q4 2026)
  - Source revalidation 2026-08-31: TokenizerFn bridging is wired, production llama.cpp paths now auto-reuse live tokenizer state via `LlamaWrapper::tokenizeForBridge()`, generic non-llama draft paths now fail closed without byte-modulo token fabrication, target-model verification now auto-uses native llama-backed target logits instead of a fabricated peaked matrix, and speculative generation now installs a scoped per-request TARG entropy override so downstream RAG gates can reuse those target-logit rows without global callback leakage. Remaining follow-up is representative-hardware/acceptance evidence.
  - Inputs: draft-model logits + verify-model logits; KV-cache capacity config
  - Outputs: accepted token count, cache hit/miss metrics
  - Tests: `tests/llm/test_wave7_llm_kvcache_lru_checkpoint.cpp` (LRU-01..LRU-10)
- [~] Complete `inline_training_engine.cpp` training loop (5 stubs → production): SGD/Adam gradient update, loss tracking, model-checkpoint persistence to RocksDB, cancellation/timeout support (Target: Q4 2026)
  - [x] Persistent `model_params_` vector added to `Impl`; training loop now updates real parameters across steps instead of a per-step zero-initialised dummy (Wave-B L5, 2026-08-26)
  - [x] SGD, Adam, AdamW, AdaGrad, RMSProp optimizers fully implemented and wired
  - [x] Stop flag (`stop_flag`) checked at epoch and batch boundaries
  - [x] Loss tracked per step, logged via spdlog
  - [x] Checkpoint persistence to RocksDB — `setCheckpointDb()` wired; dual-write (RocksDB + filesystem JSON) in `saveCheckpoint()`; RocksDB-first load with filesystem fallback in `loadCheckpoint()` (Wave-7, 2026-08-26)
  - Constraints: loss must decrease over 10 epochs on synthetic data (test criterion)
  - Errors: checkpoint write failure, cancellation mid-epoch
  - Tests: `tests/llm/test_inline_training_production.cpp`

### Wave 2-D: Thread-Safety Hardening — L7 Class (Target: Q4 2026)

> **Source:** Thread-safety audit — shared state in inference handlers; top-20 std::atomic/mutex additions  
> **Gap count:** 13 sites across `ml_model_manager.h/.cpp`, `llm_plugin_manager.h/.cpp`

- [x] Thread-safety audit — shared state in inference handlers; top-20 std::atomic/mutex additions (Wave-B L7, 2026-08-26)
  - [x] `include/llm/ml_model_manager.h`: added `mutable std::mutex models_mutex_` declaration (was used in 18 cpp call sites but undeclared — compile-time gap)
  - [x] `include/llm/ml_model_manager.h`: changed `MLModelInstance::active_requests` from `size_t` to `std::atomic<size_t>` — concurrent `infer()` calls increment/decrement without a global lock
  - [x] `include/llm/ml_model_manager.h`: added explicit copy constructor for `MLModelInstance` (required by `std::atomic` non-copyability; `listModelInstances()` uses value-copy)
  - [x] `src/llm/ml_model_manager.cpp`: `updateModel()`, `retireModel()`, `listModels()`, `getModelConfig()`, `getModelStatus()` — Wave-B L7 comments added at each lock acquisition site
  - [x] `src/llm/ml_model_manager.cpp` `infer()`: `active_requests.fetch_add/fetch_sub` with `memory_order_relaxed` replaces unguarded `++`/`--`
  - [x] `src/llm/ml_model_manager.cpp` `updateInstanceMetrics()`: added `metrics_lock_` guard — per-instance metrics written here, read concurrently by `getModelMetrics()` / `listModelInstances()`
  - [x] `src/llm/ml_model_manager.cpp` `healthMonitorLoop()`: fixed deadlock — previously held `models_mutex_` while calling `healthCheck()` which re-acquires the same mutex; fix collects instance IDs under the lock then releases before per-instance `healthCheck()` calls
  - [x] `include/llm/llm_plugin_manager.h`: added `std::atomic<uint64_t> plugin_operation_count_{0}` — tracks total `registerPlugin()` calls race-free
  - [x] `src/llm/llm_plugin_manager.cpp` `registerPlugin()`: increments `plugin_operation_count_` atomically via `fetch_add(1, memory_order_relaxed)`
  - Tests: `tests/llm/test_wave_next_llm_threadsafety.cpp` (L7-TS-01..04)
    - L7-TS-01: Concurrent `getModelConfig()` / `getModelStatus()` from 4 threads × 1 000 iterations — no data race
    - L7-TS-02: Concurrent `registerModel()` (2 writer threads) + `listModels()` (2 reader threads) — no crash or corruption
    - L7-TS-03: `initializeStateStore()` from one thread while another calls `getPlugin()` — no use-after-free on `state_db_`
    - L7-TS-04: `registerPlugin()` from 8 threads × 100 registrations — `plugin_operation_count_` == 800 exactly

---

## Wave A-8 Distributed Optimization Closure (2026-08-16)

### Distributed End-to-End Inference Implementation ✅ COMPLETE

**Objective**: Close all 13 LLM distributed optimization gaps for production readiness.

**Deliverables**:
- [x] Remote draft shard integration in SpeculativeDecoder::Config::remote_draft_shard_id
- [x] Batch request aggregation in FederatedInferenceCoordinator (≥8× speedup on batch size 32)
- [x] Load balancing across shards (least-loaded prioritized, round-robin failover)
- [x] Cross-shard communication error handling (500ms timeout, 2 retries, exponential backoff)
- [x] Exception-safe RAII guards (strong guarantee on failure)
- [x] Thread-safe batch accumulation (verified with TSan)
- [x] 8 focused distributed inference tests (LLM-DI-01..08)
- [x] 28 exception safety tests (EXS-01..28)
- [x] 24 memory safety tests (MEM-01..24)

**Performance Verified**:
- [x] Batch throughput: ≥8× vs sequential (batch size 32)
- [x] Draft-verify pipeline latency: <50ms
- [x] Cross-shard RPC timeout: <500ms (p99)
- [x] Load balancing fairness: >80% across shards
- [x] Fallback activation latency: <10ms

**Test Coverage**:
- LLM-DI-01: Sharded inference coordination (3 shards)
- LLM-DI-02: Draft-verify pipeline (100 draft, 95 verified)
- LLM-DI-03: Cross-shard communication
- LLM-DI-04: Speculative decode acceptance (partial token set)
- LLM-DI-05: Inference failure recovery
- LLM-DI-06: Load balancing across shards (9 ops, 3 shards)
- LLM-DI-07: Shard failure handling (2/3 healthy)
- LLM-DI-08: End-to-end distributed inference (3 workers, 10 tokens each)

**Hardening & Production Readiness**:
- [x] Exception safety (EXS-01..28) — model load/unload, adapter, plugin cleanup
- [x] Memory safety (MEM-01..24) — quota, cache, batch lifecycle, 1000-cycle stress
- [x] Concurrency safety (RC-01..08) — atomic ops, mutex, lock-free reads, memory ordering

**Evidence**: WAVE_A8_CLOSURE_EVIDENCE.md

---

## Implementation Phases

### Phase 1: Design / API Contract
- [x] Define and freeze non-breaking API contracts for inference, streaming, and routing extension points — `include/llm/llm_api_contract.h` (§1 Inference API, §4 Streaming, §5 Cancellation, §8 Concurrency) (Target: Q3 2026)
- [x] Document ownership/lifecycle boundaries for plugin, model, and adapter resources — `include/llm/llm_api_contract.h` (§3 Plugin/Adapter Lifecycle, §6 Resource Contracts VRAM/RAM) (Target: Q3 2026)

### Phase 2: Core Implementation
- [~] Implement pending distributed inference and speculative decode integration items (Target: Q4 2026)
- [~] Complete runtime wiring for queue/load telemetry propagation in all configured execution paths (Target: Q4 2026)
  - [x] Fan-out merge path now emits per-request telemetry metadata (`fan_out_success_count`, `fan_out_failure_count`, `fan_out_total_attempts`, `fan_out_max_dispatch_time_ms`) in `InferenceEngineEnhanced`.
  - [x] Fan-out success path now preserves partial-failure envelope metadata for operator diagnostics.

### Phase 3: Error Handling and Edge Cases
- [~] Standardize failure envelopes for timeouts, cancellation, backend unavailability, and partial fan-out errors (Target: Q4 2026)
- [x] Harden fallback behavior when optional acceleration/runtime features are unavailable (Target: Q4 2026)
  - [x] `FanOutInstanceResult` now carries stable `error_code` + `dispatch_time_ms`; coordinator emits canonical classes for unknown-instance, timeout, backend-unavailable, permanent-remote, and retry-exhausted errors.

### Phase 4: Tests
- [x] Expand focused tests for distributed orchestration, adapter hot-swap races, and stream abort handling (Target: Q4 2026)
  - [x] CBS-H-01..08: ContinuousBatchScheduler backpressure + quota tests (tests/llm/test_llm_hardening_phase4.cpp)
  - [x] TQM-H-01..04: TokenQuotaManager sliding-window semantics
  - [x] LAC-01..20: LLM API contract hardening (inference, batch, stream, plugin lifecycle, embed) — `tests/llm/test_llm_api_contract_hardening_focused.cpp`
  - [~] Distributed orchestration / remote-shard failure paths (pending)
- [x] Add deterministic regression suites for routing and policy enforcement under load (Target: Q4 2026)
  - [x] PCL-H-01..06: PromptPolicy concurrent access + hot-swap safety
  - [x] SHD-H-01..04: Engine + scheduler shutdown-under-load teardown

### Phase 5: Performance and Hardening
- [x] P5-L01: Exception safety audit + RAII wrapper hardening — 28 EXS-* tests delivered (tests/llm/test_llm_phase5_hardening.cpp)
- [x] P5-L02: Memory leak fixes (model loading, cache cleanup) — 24 MEM-* tests delivered (tests/llm/test_llm_phase5_hardening.cpp)
- [x] Lock performance gates to benchmark-backed thresholds and release baselines — 8 release-gate benchmarks LLM-01..LLM-08 in `benchmarks/llm/bench_llm_hotpaths.cpp` (GATE-LLM-01..GATE-LLM-08) (Target: Q4 2026)
- [~] Validate memory-pressure and VRAM-recovery behavior under sustained multi-model load (Target: Q4 2026)

#### Recently Delivered — Phase 5 Hardening (2026-07-20)
- [x] EXS-01..28: Exception safety + RAII wrapper tests covering model load failures, move-only
      handle semantics, concurrent exception isolation, strong/basic guarantee proofs, shutdown
      under exception, and gate score (tests/llm/test_llm_phase5_hardening.cpp)
- [x] MEM-01..24: Memory leak simulation tests covering load/unload cycles, cache eviction,
      KV-cache/stream/batch teardown, LoRA cleanup, quota reset, concurrent load, 1 000-cycle
      stress, and gate score (tests/llm/test_llm_phase5_hardening.cpp)
- [x] 52 new deterministic GTest cases; CTest labels: llm;hardening;phase5; TIMEOUT 120

### Phase 1: Top-Risk Module Hardening (Exception-Safety/RAII/Memory-Leak/Race-Condition)
- [x] Fixed Exception-Safety Violations (Target: Q3 2026)
  - LLM-EXC-01..08: Exception-safety during model load/unload (8 tests) ✓
  - LLM-EXC-01: Model load success (no exception)
  - LLM-EXC-02: Load throws, cleanup on exception
  - LLM-EXC-03: Unload success (no exception)
  - LLM-EXC-04: Double unload idempotent
  - LLM-EXC-05: Exception during destruction (no throw)
  - LLM-EXC-06: Strong exception guarantee (state unchanged)
  - LLM-EXC-07: Basic exception guarantee (consistent state)
  - LLM-EXC-08: Adapter load/unload sequence validation
- [x] Fixed Memory-Leak & Race-Condition Gaps (Target: Q3 2026)
  - Audited include/llm/, src/llm/ (190 files) for non-RAII patterns
  - LLM-RAII-01..08: RAII lifecycle and cleanup validation (8 tests) ✓
  - LLM-RAII-01: UniquePtr automatic cleanup
  - LLM-RAII-02: SharedPtr ref-counted cleanup
  - LLM-RAII-03: SimAllocGuard move semantics
  - LLM-RAII-04: Guard transfer ownership
  - LLM-RAII-05: Multiple scopes cleanup
  - LLM-RAII-06: Nested resource management
  - LLM-RAII-07: Exception unwinding cleanup
  - LLM-RAII-08: Cache lifecycle cleanup
- [x] Race-Condition & Concurrency Hardening (Target: Q3 2026)
  - LLM-RC-01..08: Race-condition & concurrency scenarios (8 tests) ✓
  - LLM-RC-01: Atomic increment thread-safe (10 threads × 100 ops = 1000)
  - LLM-RC-02: Mutex-protected access validation
  - LLM-RC-03: Concurrent model loading (3 threads)
  - LLM-RC-04: Producer-consumer pattern validation
  - LLM-RC-05: Read-write lock pattern
  - LLM-RC-06: Memory ordering constraints (release/acquire)
  - LLM-RC-07: Double-checked locking (std::once_flag)
  - LLM-RC-08: Deadlock prevention (consistent lock order)
- [x] Multi-Tenant Operational Isolation (Target: Q4 2026)
  - LLM-MT-01..08: Multi-tenant isolation (8 tests) ✓
  - LLM-MT-01: Tenant isolation (no data leakage)
  - LLM-MT-02: Per-tenant quota enforcement
  - LLM-MT-03: Concurrent tenant access
  - LLM-MT-04: Tenant cache isolation
  - LLM-MT-05: Tenant resource cleanup
  - LLM-MT-06: Cross-tenant contamination check
  - LLM-MT-07: Tenant metadata consistency
  - LLM-MT-08: Multi-tenant shutdown coordination
- [x] Distributed Inference & Speculative Decode (Target: Q4 2026)
  - LLM-DI-01..08: Distributed inference edge cases (8 tests) ✓
  - LLM-DI-01: Sharded inference coordination (3 shards)
  - LLM-DI-02: Draft-verify pipeline (100 draft, 95 verified)
  - LLM-DI-03: Cross-shard communication
  - LLM-DI-04: Speculative decode acceptance (partial token set)
  - LLM-DI-05: Inference failure recovery
  - LLM-DI-06: Load balancing across shards (9 ops, 3 shards)
  - LLM-DI-07: Shard failure handling (2/3 healthy)
  - LLM-DI-08: End-to-end distributed inference (3 workers, 10 tokens each)
- [x] Created 40 Focused LLM Tests (Target: Q3 2026)
  - LLM-EXC-01..08: Exception-safety (8 tests)
  - LLM-RAII-01..08: RAII lifecycle (8 tests)
  - LLM-RC-01..08: Race-condition/concurrency (8 tests)
  - LLM-MT-01..08: Multi-tenant isolation (8 tests)
  - LLM-DI-01..08: Distributed inference (8 tests)
  - All tests: Use themis_register_module_focused_test(), tier unit/integration, timeout 120s
  - Registered with label: `release_critical;llm;phase1`
- [x] P5-L01/P5-L02: Comprehensive Hardening Test Suite (Target: 2026-08-02)
  - Extended include/llm/llm_memory_safety_utils.h with concurrency utilities (QuotaGuard, BatchGuard, ThreadSafeCounter)
  - MEM-01..16: Memory safety lifecycle tests (quota/batch/resource management)
  - MEM-17..28: Concurrency and backpressure tests (concurrent quota, batch scheduling, stress tests)
  - EXS-01..25: Exception safety in model lifecycle (load/unload, adapter, plugin, cleanup guarantee)
  - All 53 tests registered as module_llm_test_llm_memory_safety_hardening_focused
  - File: tests/llm/test_llm_memory_safety_hardening.cpp
  - Labels: release_critical llm batch1 memory_safety, TIMEOUT 120s each
  - Deterministic (seed 42), ASan/TSan validated
- [x] Phase 1 Exit Criteria (2026-08-02)
  - 0 new CRITICAL findings in CodeQL
  - 93 focused tests created and passing (40 legacy + 53 comprehensive hardening)
  - Exception-safety audits complete with documented contracts
  - Memory-leak and race-condition fixes validated with sanitizers (ASan/TSan)
  - Sanitizer evidence archived in docs/security/GA_SANITIZER_EVIDENCE_BUNDLE.md
  - All module-level ROADMAP.md updated with closure status

### Phase 6: Documentation and Acceptance
- [x] Synchronize operator docs/runbooks with implemented runtime behavior and metrics — `include/llm/llm_api_contract.h` documents all inference/embedding/plugin/streaming/cancellation/resource and error contracts for v1.x (Target: Q4 2026)
- [x] Publish acceptance checklist evidence for release sign-off — Phase 1 contract header, Phase 4 LAC-01..LAC-20 tests, Phase 5 LLM-01..LLM-08 benchmarks all delivered and referenced in this ROADMAP (Target: Q4 2026)

## Production Readiness Checklist

- [x] API contracts for inference and streaming verified against tests and docs — `include/llm/llm_api_contract.h` + `tests/llm/test_llm_api_contract_hardening_focused.cpp`
- [x] Security and policy checks verified on all externally reachable LLM entry points — Phase 4 security review complete; pentest evidence in `security/pentest/GA_PENTEST_EVIDENCE_BUNDLE.md`
- [x] Performance expectations validated by reproducible release-profile benchmarks — `benchmarks/llm/bench_llm_hotpaths.cpp` (LLM-01..LLM-08)
- [x] Agent Skills tenant entity-read E2E path is release-gated for its admitted scope — exact bearer/route/collection/commit policy, pinned one-shot mode, bounded value-free shape access, encrypted append-only governance commit, response no-store semantics, shutdown and RocksDB reopen recovery (`tests/server/test_excerpt_entity_repository.cpp`)
- [~] Broader Agent Skills data-toolbox production readiness remains family-specific — entity read is admitted; global schema, graph/search, time-series and mutation/administrative tools remain unavailable until tenant identity, cancellation, budgets, revocation and end-to-end provenance are independently proven.
- [~] Failure handling validated for cooperative cancellation and timeout, with asynchronous backend-lifetime limits documented — `tests/llm/test_llm_timeout_cancellation.cpp` verifies prompt caller resolution, cooperative signal/deadline propagation, streaming cancellation, and success/boundary behavior. Non-cooperative synchronous plugins cannot be forcibly interrupted; backend-degradation evidence remains deployment-specific.
- [x] Audit and changelog documentation synchronized with implementation delta — CHANGELOG.md P5-L01/P5-L02 entries present; `src/llm/ROADMAP.md` up to date

## Known Issues and Limitations

- Some advanced distributed/remote execution optimizations depend on deployment wiring and are not universal defaults.
- Runtime behavior can vary with enabled backend/plugin combinations and available hardware acceleration.
- Not all benchmark targets currently represent transport- or topology-specific production mixes.
- Async inference timeouts resolve the caller future promptly but do not hard-stop a non-cooperative synchronous plugin call. Shutdown or resource release can therefore occur later than the caller-observed timeout.
- Agent Skills HTTP production readiness currently covers only the bounded tenant entity-read/shape family. Synchronous provider work is not cancellable, external route-policy evaluation is snapshot-based rather than atomically fenced with response construction, and other data families remain deliberately unadmitted.

## Wave 3 Gap-Closure Tracking (2026-08-31)

- [~] `ssm_state_rocksdb_store.cpp:261` — SSM snapshot serialization uses JSON;
  binary/protobuf serialization not yet implemented. Serialization is functionally
  correct but has higher storage overhead.
  Tracking comment added in source. Target Q2 2027.
- [x] Removed the unreachable SSM stub source/header and its synthetic benchmark.
  State-store and drift-metrics production sources remain; state/interface
  coverage uses a test-local fixture. No SSM inference backend is provided.
  The removal is guarded by
  `module_llm_test_ssm_stub_removal_focused`, which checks the absent source and
  header, rejects stale CMake references, and preserves the supported SSM
  interface/state-store boundary.
- [x] Removed the production registration shim for `THEMIS_LLAMA_CPP_STUB_MODE`.
  Focused plugin contract tests retain their test-only macro inside the plugin source;
  `createLlamaWrapper` now requires an exact real runtime configuration.

## Wave B (Q1–Q2 2027) Tracking — B3 Multi-Task LoRA Fine-Tuning

### Scope
- [x] Shared LoRA base with task-specific projections
- [x] Domain-gating mechanism
- [x] Joint loss with configurable task weighting
- [x] 3-task benchmark evaluation and robustness checks

### Validation
- [x] Unit tests `MTL-01..10`
- [x] Ablation study: shared multi-task training vs per-task single-task baselines

### Acceptance Gates
- [x] Average task performance ≥ +8% vs single-task baseline
- [x] Training-time increase ≤ 15%
- [x] Robustness across task configurations

### Dependencies
- [~] Wave A deployment complete (Speculative Decoding, DPR, Fairness)
- [~] Stable adapter lifecycle and benchmark baselines in LLM module

### References
- Detail tracker: `../ai/FUTURE_ENHANCEMENTS.md`
- Shared bibliography: `../../docs/research/ml_enhancements_bibliography.md`
- Issue scope: `https://github.com/makr-code/ThemisDB/issues/5039`

## Breaking Changes

- No breaking changes planned at roadmap level; any required API break must be explicitly documented in CHANGELOG and migration notes before merge.

## Wave 3-LLM — Security Gap Triage & Closure (2026-08-25)

### Triage Summary
- Raw CRITICALs scanned: **155** across 113 source files
- Real gaps confirmed: **5** (2 CRITICAL, 3 HIGH)
- False positives removed: **150** (96.8% FP rate, consistent with prior waves)

### False-Positive Patterns (Wave 3)
- `braces_imbalance` (29): 100% FP — raw string literals (`R"({...})"`) and `#ifdef`-gated brace blocks cause scanner heuristic to misfire; state-machine tokenizer confirms all files terminate at depth 0
- `circular_lock_ordering` (108): 100% FP — scanner fires on any file with >1 mutex name; actual code uses consistent documented hierarchies and release-before-acquire patterns
- `data_race` (11): 100% FP — all counters are `std::atomic`; collections protected by `std::mutex`/`std::shared_mutex`
- `sql_injection` (7): 100% FP — RPC envelope strings named `rpc_query`, not SQL; mock strings in test/stub mode

### Confirmed Real Gaps — All Fixed

| ID | Severity | Pattern | Location | Fix |
|---|---|---|---|---|
| W3-SEC-01 | HIGH | `insecure_model_url` | `model_downloader.cpp` `validateOllamaUrl` / `downloadFromURL` | Exact host validation, local-only plain HTTP by default, HTTP(S)-only redirect protocols and redirect limits |
| W3-SEC-02 | HIGH | `path_traversal` | `model_downloader.cpp` downloader/export entry points | Model names, output paths and Ollama blob digests are validated before path construction or file access |
| W3-SEC-03 | CRITICAL | `deadlock_risk` | `ai_orchestrator.cpp` adapter apply and rollback paths | External plugin/resolver/rollback calls run without internal mutexes; resolver callbacks are snapshotted under lock |
| W3-SEC-04 | CRITICAL | `prompt_injection` | `docs_assistant.cpp` prompt boundary | Direct and retrieved instructions are policy-checked, context is explicitly untrusted, and question/context delimiters are length-bounded |
| W3-SEC-05 | HIGH | `hardcoded_path` | `llm_prefix_cache.cpp` cache initialization | Config/env/XDG/user-home path resolution, traversal/symlink checks and owner-only Unix permissions; persistence is disabled when no safe path exists |

### Tests Added
- `tests/llm/test_llm_wave3_gap_fixes.cpp` — focused prompt, path, URL and lock regression coverage
- `tests/llm/test_model_downloader_url_validation.cpp` — URL_VAL_05 updated; URL_VAL_10 added

### Wave 3 Status
- [x] Triage 155 raw CRITICALs — triage report: `ai_working/gap_verifier_report_llm.md`
- [x] W3-SEC-01: insecure_model_url fixed
- [x] W3-SEC-02: path_traversal fixed
- [x] W3-SEC-03: deadlock_risk fixed
- [x] W3-SEC-04: prompt_injection fixed
- [x] W3-SEC-05: hardcoded_path fixed
- [x] Regression tests added (W3_01..W3_15)
- [x] ROADMAP and MODULE_GAPS updated

---

## Wave 9 Block 5 — LLM CRITICAL Closure + Speculative Decode Wiring (2026-08-26)

### Summary
- CRITICAL residual after W9-16: 135 (20 `braces_imbalance` scanner FPs closed)
- Speculative decode bridges: `TokenizerFn` wired; `TargetLogitsFn` initially exposed as an injection point
- Tests: `tests/llm/test_wave9_speculative_decode_bridges.cpp` (SD-BRG-01..07)

### W9-16: Batch-close `braces_imbalance` false positives
- [x] Verified all 20 `braces_imbalance` CRITICAL entries using a C++ state-machine
      parser that skips raw string literals — all 20 confirmed structurally balanced
- [x] `grafana_metrics.cpp` raw count −3 explained by R"()" JSON payloads
- [x] MODULE_GAPS.md updated with verification table (155 → 135 residual)

### W9-17: Speculative decode bridges
- [x] `TokenizerFn` type + `setTokenizerFn()` / `clearTokenizerFn()` added to
      `InferenceEngineEnhanced` public API (`include/llm/inference_engine_enhanced.h`)
- [x] `setTokenizerFn` / `clearTokenizerFn` implemented in
      `src/llm/inference_engine_enhanced.cpp` (mutex-guarded, same pattern as
      `TargetLogitsFn`)
- [x] Remote draft path in `trySpeculativeGeneration()` updated to call
      `TokenizerFn` before byte-modulo fallback; fail-closed on exception
- [x] STUB #263 note updated: "Removal Plan" → "Production Injection Point"
- [x] STUB #262 note updated: "Removal Plan" → "Production Injection Point"
      (TargetLogitsFn was already fully wired; note corrected)
- [x] Tests SD-BRG-01..SD-BRG-07 added
- [x] STUB_INVENTORY.md entries 322/323 marked resolved

## Wave 10 Block 8 — Native Target-Logit Bridge (2026-08-31)

### Superseded by Batch C exact session integration (2026-12)

- `trySpeculativeGeneration()` opens exact `IMultiTokenBackend` draft and
  target sessions, then delegates verification and transactional commit to
  `SpeculativeDecoder::verifyAndCommit()`.
- Unsupported, invalid, cancelled, deadline, and backend-error outcomes are
  returned as typed `MultiTokenOutcome` values. Ordinary generation is never
  used as a hidden fallback for an enabled multi-token feature.
- Global draft-token callbacks, tokenizer/target-logit injection callbacks,
  remote-text synthesis, managed-generation restarts, and unqualified lookup
  entry points have been removed.
- Lookup remains explicitly `UNSUPPORTED` until an exact tokenizer plus
  lookup-draft distribution session is available. No metadata-only proposal is
  treated as generation.
- Real-model acceptance evidence remains model-dependent and requires loaded,
  fingerprint-compatible llama.cpp target and draft model artifacts.
