---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone. Original creation dates
> could not be verified from available history; `Created` records this AI-assisted revision.

> **Roadmap-Hinweis:** Vage Bullets ohne Akzeptanzkriterien in Checkbox-Tasks überführen. Format: `- [ ] <Task> (Target: <Q/Jahr>)`.

# Stable Diffusion Plugin Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] Issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Roadmap-Status: current | source-reviewed: 2026-11-30 | Primary: src/stable_diffusion/ -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

## Current Status

Core pipeline source provides stub mode and an optional native path when the
stable-diffusion.cpp library is found and linked; this source review does not establish
an executed native build or inference. Root maturity remains EXPERIMENTAL.
ControlNet request fields, LoRA request handling, perceptual hash metadata,
request dimension guards, and the optional model SHA-256 gate are implemented
in `SDPlugin` and covered by focused tests; SHA-256 enforcement depends on the build gate.
The 2026-12-01 hardening pass makes stub/test degradation explicit, rejects unsupported
capability/configuration states before inference, fails closed for unreadable required policy
and unverifiable configured digests, and makes missing native build dependencies fatal.
Real-model compatibility, runtime performance, and image-quality evidence remain open.

## Completed ✅

- [x] `IImageGenerationBackend` interface + `THEMIS_IMGGEN_PLUGIN()` export macro
- [x] `SDPromptSanitizer` — keyword blocklist (case-insensitive, file-loadable)
- [x] `ISDGenerator` strategy interface
- [x] `SDStubGenerator` (CI / no model) with img2img pass-through
- [x] `InMemorySDGenerator` test double (with img2img inspection helpers)
- [x] `SDPlugin` — provenance stamps, blocked_count, DL entry points
- [x] `SDConfig::fromJson` / `toJson` with fail-closed validation
- [x] Real PNG encoder with IDAT chunk (stored-deflate, CRC-32, Adler-32 — no external deps)
- [x] `generateBatch(prompts, cfg)` on `IImageGenerationBackend` and `SDPlugin`
- [x] `generateImg2Img(prompt, cfg)` + `Img2ImgConfig` struct
- [x] `ISDGenerator::generateImg2Img()` explicit unsupported failure by default
- [x] `SDStubGenerator::generateImg2Img()` — input-image pass-through
- [x] `SDCppGenerator` — real stable-diffusion.cpp wrapper (`THEMIS_ENABLE_STABLE_DIFFUSION` guard)
- [x] Thread-safety: `generate_mutex_` serialises all generate paths
- [x] `negative_prompt` content-policy enforcement (SECURITY.md gap SD-NP-01 resolved)
- [x] ControlNet request fields (`control_image_rgb`, `control_model_path`, `control_strength`)
- [x] LoRA request application (`applyLoRA`) with per-request scale validation
- [x] Perceptual hash metadata (`GeneratedImage::perceptual_hash`) with non-fatal fallback
- [x] Model SHA-256 verification gate in `initialize()` (`model_sha256`)
- [x] Dimension guards (`<=8192`, overflow-safe, positive dimensions)
- [x] Explicit `backend_mode` / `degraded` plugin and statistics metadata
- [x] Fail-closed request validation for steps, CFG scale, sampler, img2img strength and masks
- [x] Capability checks for model loading, ControlNet, LoRA and img2img
- [x] Optional capability mixin preserves the existing `ISDGenerator` vtable and retains delegated behavior for pre-existing injected strategies
- [x] Exact RGB output-shape validation and native non-RGB rejection
- [x] Native build option rejects missing stable-diffusion.cpp library
- [x] 62 unit tests (`SDPluginFocusedTests`, groups A–Q)
- [x] Plugin manifest + CMake registration
- [x] **`SDCppGenerator`** — wraps `stable-diffusion.cpp` C API under `THEMIS_ENABLE_STABLE_DIFFUSION` guard (Issue: #4590) (2026-04-12)
- [x] **Real PNG IDAT encoder** — `encodeMinimalPng()` produces valid IDAT block via stored-deflate + CRC32 + Adler32 (Issue: #4590) (2026-04-12)
- [x] **`SDStubGenerator::generateImg2Img`** — returns input-image pass-through (Issue: #4590) (2026-04-12)
- [x] **51 unit tests** (`SDPluginFocusedTests`, groups A–Q) — 6 new tests groups P–Q for SDCppGenerator + real PNG encoder (Issue: #4590) (2026-04-12)
- [x] **`SDPluginAdapter` + `SDPluginRegistrar`** — `IThemisPlugin` adapter wrapping `SDPlugin`; `createPlugin`, `createAdapter`, `defaultReloadCallback`, `enableHotPlug`, `disableHotPlug`; 12 unit tests (`SDPluginRegistrarTests`, groups A–D) (2026-04-16)

## In Progress

*(none)*

## Planned Features

- [ ] Publish a representative real-model benchmark baseline and environment manifest (Target: v2.5.0)
- [ ] Execute the opt-in real-backend E2E suite against a pinned model/runtime and publish evidence (Target: v2.5.0)
- [ ] Verify `SDCppGenerator` concurrency, lifecycle, and resource behavior on the configured backend (Target: v2.5.0)

### Priority functional packets — source review 2026-11-30

Level1 module-behavior / API-contract; canonical evidence is linked per packet and in the
[three traced flows](ARCHITECTURE.md#43-source-traced-functional-review-2026-11-30).
These refine existing configuration/blocklist, provenance, native E2E and reload/lifecycle
work (Waves 1–4), not four new serving abstractions. Targets remain **proposed v2.5.0**,
subject to owner confirmation; `DOC-WEEKLY-2026-49` tracks this documentation review only.
Keep the existing v2.5.0/v3.0.0 and Q1 2027 milestone proposals below.
Core fail-closed/capability checks are delivered below; packets remain OPEN for pinned native
acceptance and lifecycle evidence. Fixture acceptance proves only glue semantics. Run native acceptance
only with an approved/available pinned model, compatible library/header and licensed runner;
otherwise record BLOCKED/unverified, never a fixture-as-inference pass.

<a id="sd-func-01"></a>
#### SD-FUNC-01 — effective configuration and options

- [~] **OPEN — SD-FUNC-01:** supplied unsupported options now fail explicitly; remain open for
  effective initialization-default publication and pinned native option parity
  (Target: proposed v2.5.0).
- **Affected files / evidence:** [`sd_config.cpp`](sd_config.cpp),
  [`sd_plugin.cpp`](sd_plugin.cpp), [`sd_prompt_sanitizer.cpp`](sd_prompt_sanitizer.cpp),
  [`sd_config.h`](../../include/stable_diffusion/sd_config.h),
  [`sd_generator.h`](../../include/stable_diffusion/sd_generator.h),
  [`image_generation_interface.h`](../../include/plugins/image_generation_interface.h),
  [`test_sd_plugin.cpp`](tests/test_sd_plugin.cpp).
- **Current → target:** JSON generation fields do not become request defaults, and the explicit
  model argument wins. Unknown samplers, invalid steps/CFG and unreadable required policy now
  fail explicitly. Native LoRA scale still needs ABI-level verification. Define precedence and
  supported settings, validate before mutation/inference and report effective settings truthfully.
  Do not invent device selection or LoRA support; implement against a pinned native API only
  when supported, otherwise reject unsupported requests.
- **Error cases:** wrong JSON types, conflicting model paths, non-positive/excessive steps,
  non-finite CFG scale, unknown sampler, unavailable backend, missing/unreadable policy and
  failed reinitialization. Define whether optional policy fallback is allowed explicitly.
- **Deterministic consumer acceptance:**
  - [ ] A recording generator asserts the exact model and request fields for differing init/request
    widths, steps, seed, sampler and negative prompt; invalid inputs cause zero generator calls.
  - [ ] Missing/unreadable required blocklists prevent generation; explicit optional-policy and
    repeated-init cases preserve the documented baseline/configuration publication behavior.
  - [ ] On an approved native build, verify sampler mapping, fixed/random seed reporting and
    supported LoRA path/scale handling at the ABI seam; unsupported settings return failure,
    not success with echoed-but-ineffective settings. Device labels require execution evidence.

<a id="sd-func-02"></a>
#### SD-FUNC-02 — img2img capability and pixel/result shape

- [~] **OPEN — SD-FUNC-02:** exact RGB shape, native channel checks, strength validation and
  unsupported-mask rejection are implemented; remain open for source-sized target semantics and
  real-backend pixel evidence (Target: proposed v2.5.0).
- **Affected files / evidence:** [`sd_plugin.cpp`](sd_plugin.cpp),
  [`sd_generator.h`](../../include/stable_diffusion/sd_generator.h),
  [`image_generation_interface.h`](../../include/plugins/image_generation_interface.h),
  [`sd_plugin.h`](../../include/stable_diffusion/sd_plugin.h),
  [`test_sd_plugin.cpp`](tests/test_sd_plugin.cpp),
  [`test_sd_plugin_real_backend_e2e.cpp`](tests/test_sd_plugin_real_backend_e2e.cpp).
- **Current → target:** img2img strength is unchecked, masks ignored, inherited dimensions
  default to 512, and native channel-count copies become assumed RGB. Define exact input/output
  shape, source-versus-target sizing and supported capabilities; validate native shape/channels
  before copying/encoding and convert supported layouts or reject them. PNG remains the typed
  output; no new format/MIME surface or text2img fallback is authorized.
- **Error cases:** NaN/out-of-range strength, malformed/non-empty masks, truncated/trailing
  source/control/output bytes, zero/oversized native dimensions, non-RGB channels and null output.
- **Deterministic consumer acceptance:**
  - [ ] Recording-generator tests use distinct source/control pixels, explicit and source-sized
    targets, negative prompt and seed; unsupported mask/strength cases never invoke inference.
  - [ ] Decode resulting PNGs and compare dimensions and pixels with known RGB; test non-RGB and
    oversized/truncated output rejection before unsafe native copying. Do not equate stub
    pass-through or strategy default text2img with img2img capability.
  - [ ] With an approved native fixture, verify source/target dimensions and option forwarding,
    decode real PNG output and record supported channels/capabilities; no image-quality or
    denoising-equivalence claim follows from a PNG signature.

<a id="sd-func-03"></a>
#### SD-FUNC-03 — attributable bounded completion and counters

- [ ] **OPEN — SD-FUNC-03:** bind outcomes to request, model/context generation and source image,
  with bounded serial batch work and synchronized accounting (Target: proposed v2.5.0;
  cancellation/deadline API design remains the existing v3.0.0 proposal).
- **Affected files / evidence:** [`sd_plugin.cpp`](sd_plugin.cpp),
  [`sd_plugin.h`](../../include/stable_diffusion/sd_plugin.h),
  [`image_generation_interface.h`](../../include/plugins/image_generation_interface.h),
  [`test_sd_plugin.cpp`](tests/test_sd_plugin.cpp).
- **Current → target:** whole-batch locking/materialization has no count/aggregate-work bound;
  ordinary item failures continue, but not every exception has completion status. Success-only
  timestamps/path labels and prompt-only hashes cannot identify source/config/context revision.
  Counters are plain integers read without the write lock and survive direct reinitialization.
  Reconcile mandatory-provenance comments with actual outcomes through these existing typed
  contracts, with compatibility review and privacy-safe identity (no raw-prompt persistence).
- **Error cases:** uninitialized/blocked requests, LoRA failure, generator exception, malformed
  RGB, encoding failure, mixed/empty/rejected batches and context reset between requests.
  Define any exceptional whole-call exit separately from returned per-item failures.
- **Deterministic consumer acceptance:**
  - [ ] A mixed success/blocked/throw/invalid-output batch preserves order and exact completed
    statuses; generation/blocked/error counters change once per documented category.
  - [ ] Same prompt with distinct source bytes/options/model generation is distinguishable;
    every returned failure has the agreed request/model-generation identity and provenance
    availability semantics. Define reinit/adapter-replacement counter reset and snapshot behavior.
  - [ ] Tests reject configured count, aggregate-byte and step-work excess before inference;
    verify concurrent statistics snapshots and serialized completion without timing-based speed
    claims. Cancellation is explicitly unsupported until approved; later acceptance must retain
    identity and distinguish completed, failed and not-started items, not fabricate success.

<a id="sd-func-04"></a>
#### SD-FUNC-04 — host publication, reload and borrowed lifetime

- [ ] **OPEN — SD-FUNC-04:** reconcile initialization/reload status and prove the selected host
  binding plus safe adapter replacement (Target: proposed v2.5.0; confirm with PluginManager owner).
- **Affected files / evidence:** [`sd_plugin_registrar.cpp`](sd_plugin_registrar.cpp),
  [`sd_plugin_registrar.h`](../../include/stable_diffusion/sd_plugin_registrar.h),
  [`sd_generator.h`](../../include/stable_diffusion/sd_generator.h),
  [module CMake](CMakeLists.txt), [`plugins/CMakeLists.txt`](../../plugins/CMakeLists.txt),
  [`plugin_manager.cpp`](../plugins/plugin_manager.cpp), [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt),
  [`test_sd_plugin_registrar.cpp`](tests/test_sd_plugin_registrar.cpp),
  [`test_plugin_registrar_fail_closed.cpp`](../../tests/plugins/test_plugin_registrar_fail_closed.cpp)
  and [`test_sd_plugin_real_backend_e2e.cpp`](tests/test_sd_plugin_real_backend_e2e.cpp).
- **Current → target:** factory ignores init failure; reload returns true without a valid model
  path; native reinit loses the previous context on failure. Shutdown replaces the plugin and
  invalidates borrowed pointers without draining. Static target/manifest and image-generation
  exports do not match the manager's `createPlugin` ABI. Confirm direct/static versus dynamic host
  ownership first; do not invent a server route or add a facade. Publish only initialized replacements,
  retain the previous active instance on rejection where the owner supports it, and specify
  quiesce/borrow lifetime around shutdown and reload.
- **Error cases:** missing/empty/wrong-type/invalid paths, parse or native-init failure, failed
  LoRA/ControlNet context recreation, reload during generation and stale borrowed handles.
- **Deterministic consumer acceptance:**
  - [ ] Extend the existing fail-closed test for invalid paths/init failure; reconcile conflicting
    registrar success expectations. Verify rejected replacement leaves the old owned instance
    usable, or explicitly document unavailable state if rollback is unsupported.
  - [ ] Barrier-controlled tests establish no destruction while a permitted borrower is active,
    shutdown admission/drain rules, post-shutdown uninitialized state and generation/counter reset.
  - [ ] Record the selected host caller or explicitly retain plugin-only/unwired status. Verify
    native header include path, library/header ABI revision and required export contract in an
    approved build; absent native dependencies must not qualify as native success.
  - [ ] Repair/verify E2E helper buildability and digest compile gate (OpenSSL linkage is not that
    macro), then record actual non-skipped text2img/img2img/concurrent-call results only when
    approved/available. Existing fixtures, source registration and CTest timeout are not lifecycle,
    shutdown-time, resource-envelope or performance evidence.

**Validation plan (not executed here):** in a configured fixture build run
`ctest --test-dir <build> -R "SDPlugin(Focused|Registrar)Tests|PluginRegistrarFailClosed" --output-on-failure`;
confirm discovered test names/counts first. With approved native prerequisites run
`ctest --test-dir <native-build> -R SDPluginRealBackendE2ETests --output-on-failure`
with `THEMIS_SD_E2E_MODEL_PATH` set and verify no skips. Source/shape/identity assertions above
must be added before these commands constitute packet acceptance.

## Research-Based Roadmap: v2.5.0 and v3.0.0

### Research method and current maturity

**Evidence snapshot:** repository sources and tests under `src/stable_diffusion/`,
`include/stable_diffusion/`, `tests/stable_diffusion/`, and
`benchmarks/stable_diffusion/`, checked 2026-11-07, plus the external references below.
The module is **experimental / integration-capable, not yet operationally qualified**:
there is a public plugin contract, a stub path, and an optional `stable-diffusion.cpp`
backend, but the repository does not publish an executed real-model benchmark or soak
result. This is consistent with the maturity statement in `src/stable_diffusion/README.md`.

| Focus | Code and evidence today | Gap / consequence |
|---|---|---|
| Performance and scaling | `benchmarks/stable_diffusion/bench_stable_diffusion_release_gates.cpp` measures 512×512 stub and in-memory proxy time-to-PNG plus a 1/4-thread stability case. `benchmarks/stable_diffusion/BASELINE.md` has no measurements. `SDPlugin` and `SDCppGenerator` serialize inference calls with mutexes. | No real-model latency, throughput, startup, host-memory, or VRAM baseline; existing tests do not establish parallel speedup. Do not promise production throughput or extrapolate proxy numbers to GPU inference. |
| Use cases and usability | Public APIs cover text-to-image, batch, image-to-image, ControlNet fields, and LoRA; the real-backend E2E target is opt-in. | A direct server/API request path is unverified in `ARCHITECTURE.md`; deployment workflow, model acquisition, and user-facing use cases need confirmation before expanding the contract. |
| Safety and resilience | Prompt and negative-prompt checks, dimension/buffer validation, exception isolation, and an optional model SHA-256 gate exist. `SECURITY.md` correctly limits the keyword filter to a non-comprehensive control. | The literal blocklist is not a moderation guarantee; the digest is ignored unless its build gate and OpenSSL are available. Rate limiting is outside this module. The high-cardinality stress test uses in-process simulations, not `SDPlugin` or a real model. |
| Governance and maintainability | Plugin strategy, test doubles, CMake registration, provenance fields, and module security/production documents exist. | Failure paths do not populate every provenance field; prompt fingerprints are non-cryptographic; model/license ownership and retention policy are not evidenced. The generated `MODULE_GAPS.md` is stale and must not be used as current source evidence. |
| Architecture and operations | The optional backend is isolated behind `ISDGenerator`; 62 focused plugin tests, 12 registrar tests, two opt-in real-backend cases, and five modular test sources are documented. | Build-option/dependency and model requirements impede reproducibility; no executed real-backend E2E, hardware baseline, long-running soak, or module-specific operator runbook is evidenced. |

### Research-to-plan mapping

| Source | Relevant finding | Application to this module |
|---|---|---|
| Hugging Face, [Diffusers inference optimization](https://huggingface.co/docs/diffusers/optimization/fp16) | Diffusion generation is iterative; scheduler choice, precision, memory-efficient attention, and other optimizations trade latency and memory. The project publishes pipeline latency and memory benchmark data. | Measure end-to-end latency and memory on the actual backend first. Treat these methods as candidates only; stable-diffusion.cpp support and output quality must be verified before adoption. |
| Gong et al., [GreenStableYolo](https://arxiv.org/abs/2407.14982) (2024) | Reports a search-based time/quality trade-off for a particular Stable Diffusion setup; its results are configuration-specific, not transferable performance guarantees. | Compare optimizations at matched model, sampler, steps, seed policy, resolution, and hardware; record quality alongside speed. |
| NIST, [AI RMF Generative AI Profile, AI 600-1](https://doi.org/10.6028/NIST.AI.600-1) (2024) | Provides a voluntary risk-management profile for generative AI, organized around governance, mapping, measurement, and management. | Track intended use, threat assumptions, evaluation evidence, and deployment mitigations together; this is guidance, not a claim of regulatory compliance. |
| C2PA, [Content Credentials Technical Specification 2.5](https://spec.c2pa.org/specifications/specifications/2.5/specs/C2PA_Specification.html) | Defines technical claims and bindings for digital-media provenance; validity of provenance does not make a judgment about whether the content is good or trustworthy. | Consider opt-in asset provenance for generated PNGs, but keep content-policy decisions separate and validate privacy, codec, key-management, and consumer compatibility first. |

These references inform testable hypotheses, not evidence that the current backend supports
any particular optimization or meets a performance, safety, legal, or compliance target.

### v2.5.0 — evidence and production-boundary hardening

Scope: complete the missing proof and deployment controls for the existing plugin surface;
do not add a new serving architecture before real-backend behavior and consumers are verified.
Effort estimates are engineering person-weeks, not calendar commitments.

#### Wave 1 — Reproducible real-backend baseline (1–2 person-weeks)

- **Goal:** establish comparable baseline evidence for the real model path.
- **Tasks:**
  - [ ] Add an opt-in real-backend benchmark path to `bench_stable_diffusion_release_gates` (or a separately registered target) with model/runtime configuration supplied explicitly (Target: v2.5.0).
  - [ ] Publish hardware, OS, compiler, backend revision, model identifier and SHA-256, resolution, sampler, steps, seed policy, warm/cold state, and benchmark command with every result (Target: v2.5.0).
  - [ ] Capture p50/p95/p99 latency, images/second, initialization time, host RSS, and peak VRAM for stub, proxy, and real backend; use at least five independent repetitions (Target: v2.5.0).
- **Dependencies:** a licensed, integrity-pinned model fixture and a supported reference CPU/GPU runner; the benchmark target must build.
- **Risk / trade-off:** GPU availability and model licensing may block CI; proxy measurements must remain clearly separated from inference measurements.
- **Success metrics:** one reproducible real-backend baseline is published with all listed environment fields and percentile/resource measurements; repeated-run variance is reported, not hidden.

#### Wave 2 — Runtime reliability and resource limits (2–3 person-weeks)

- **Goal:** prove lifecycle, failure, and serialized-call behavior on the actual backend.
- **Tasks:**
  - [ ] Run `SDPluginRealBackendE2ETests` with the pinned model and record text-to-image and image-to-image results, PNG validity, model initialization, and shutdown behavior (Target: v2.5.0).
  - [ ] Add real-backend tests for concurrent callers, failed initialization, inference exceptions, invalid/oversized outputs, and repeated generation without resource growth (Target: v2.5.0).
  - [ ] Run and publish a minimum one-hour real-backend soak, recording request count, failures, latency percentiles, RSS, and VRAM (Target: v2.5.0).
- **Dependencies:** Wave 1 runner, pinned model/runtime, and deterministic test configuration.
- **Risk / trade-off:** the current mutexes serialize requests; changing that for throughput before the dependency's thread-safety contract is known risks corruption and VRAM exhaustion.
- **Success metrics:** all real-backend E2E cases pass; zero corrupt outputs or uncaught failures in the soak; memory returns to the measured steady-state envelope after requests; concurrent-call behavior is documented as serialized or proven safe.

#### Wave 3 — Threat controls and model trust (2–4 person-weeks)

- **Goal:** make the security boundary and model-integrity behavior explicit for production deployments.
- **Tasks:**
  - [x] Fail closed when a supplied model digest is malformed, mismatched, unreadable, or cannot be verified (Target: v2.5.0).
  - [ ] Validate model and LoRA path authorization, file size/format limits, and deployment ownership at the loading boundary; document caller responsibilities where enforcement belongs outside the plugin (Target: v2.5.0).
  - [ ] Map every text2img, batch, img2img, ControlNet, and negative-prompt path to the configured content-policy check; document that literal keyword matching is not comprehensive moderation (Target: v2.5.0).
  - [ ] Establish a model/license inventory and approved-use decision for the pinned E2E fixture (Target: v2.5.0).
- **Dependencies:** Wave 1 fixture and threat-model review; rate limiting remains an API/deployment responsibility unless a server integration is established.
- **Risk / trade-off:** fail-closed integrity requirements may reduce optional-build portability; a blocklist-only filter must not be marketed as a safety guarantee.
- **Success metrics:** wrong/missing required digest and unauthorized model/adapter paths are rejected; tests cover policy screening on every generation path; model ID, digest, backend revision, and approved-use status are recorded for the reference fixture.

#### Wave 4 — API, provenance, and operator acceptance (1–3 person-weeks)

- **Goal:** confirm the consumer contract and make failure and deployment behavior supportable.
- **Tasks:**
  - [ ] Verify whether the server exposes a direct Stable Diffusion request path; either link its integration tests or explicitly retain plugin-only status (Target: v2.5.0).
  - [~] Reconcile the public provenance contract: backend/degraded readiness is exposed
    without changing the result ABI, while request/context identity and logging policy remain open (Target: v2.5.0).
  - [ ] Add a concise operator procedure for model provisioning/verification, backend availability, resource exhaustion, and safe disablement (Target: v2.5.0).
  - [ ] Publish a v2.5.0 gate report linking Waves 1–3 evidence and unresolved limitations (Target: v2.5.0).
- **Dependencies:** Waves 1–3 and a confirmed caller/deployment owner.
- **Risk / trade-off:** adding metadata can expose sensitive prompt or model-path information; any public API change requires compatibility review.
- **Success metrics:** every advertised API has a verified integration path or is explicitly documented as plugin-only; provenance behavior matches the header contract; a reviewer can reproduce the baseline and follow the operator procedure without unstated model/runtime setup.

### v3.0.0 — scalable, governed inference service

Scope: only proceed after v2.5.0 provides real-backend evidence and the intended server/deployment use cases are approved. API/architecture work is subject to major-version compatibility review.

#### Wave 5 — Serving and resource-control design (3–5 person-weeks)

- **Goal:** specify an admission-controlled serving contract rather than exposing unbounded inference calls.
- **Tasks:**
  - [ ] Design an additive/major-version request lifecycle covering bounded queueing, cancellation/deadlines, per-tenant quotas, back-pressure, and shutdown semantics (Target: v3.0.0).
  - [ ] Specify model residency, load/unload, health reporting, and CPU/GPU fallback behavior against the confirmed server integration (Target: v3.0.0).
  - [ ] Review the contract for thread safety, ownership, privacy, and compatibility before implementation (Target: v3.0.0).
- **Dependencies:** v2.5.0 Waves 1–4, confirmed consumers, and the backend's model/context lifecycle guarantees.
- **Risk / trade-off:** queued requests improve utilization but increase tail latency and resource contention; cancellation may not be supported inside the inference backend.
- **Success metrics:** the design specifies finite queue and per-tenant limits, observable states for every request, defined cancellation/shutdown outcomes, and no unbounded resource-growth path.

#### Wave 6 — Measured throughput and quality optimization (4–8 person-weeks)

- **Goal:** improve useful throughput only where a matched benchmark demonstrates a real gain.
- **Tasks:**
  - [ ] Profile the v2.5.0 baseline and evaluate only backend-supported precision, attention, scheduler, batching, and quantization options (Target: v3.0.0).
  - [ ] Add a pinned prompt/evaluation set and compare latency, throughput, memory, and image/text alignment under matched model and generation settings (Target: v3.0.0).
  - [ ] Implement the best validated option behind an explicit configuration gate and retain the reference path for parity testing (Target: v3.0.0).
- **Dependencies:** Wave 1 benchmark harness, Wave 5 admission design, backend feature support, and an approved image-quality acceptance set.
- **Risk / trade-off:** speed, memory, and perceived quality may move in different directions; optimization results from Diffusers/PyTorch cannot be assumed to apply to stable-diffusion.cpp.
- **Success metrics:** demonstrate at least 1.5× throughput over the v2.5.0 baseline at the same hardware and request mix, without exceeding the pre-approved quality envelope (proposed: CLIP alignment decline ≤1% and FID degradation ≤5% on the pinned evaluation set); otherwise do not make the optimization a default.

#### Wave 7 — Provenance, policy, and release governance (3–5 person-weeks)

- **Goal:** make model and artifact lineage verifiable while preserving privacy and deployment choice.
- **Tasks:**
  - [ ] Define a versioned model manifest for source, license/approved use, digest, backend revision, and supported capabilities; reject artifacts that fail configured verification (Target: v3.0.0).
  - [ ] Evaluate opt-in C2PA-compatible provenance for generated images, including independent validation, key lifecycle, metadata stripping, and prompt privacy; implement only after security/legal review (Target: v3.0.0).
  - [ ] Define policy evaluation, incident handling, retention, and deletion responsibilities with the deploying product owner; do not treat provenance as proof of content safety (Target: v3.0.0).
  - [ ] Complete multi-tenant isolation, abuse/resource-exhaustion tests, dependency/model supply-chain review, and operator acceptance for the chosen deployment profile (Target: v3.0.0).
- **Dependencies:** Wave 3 model trust controls, Wave 4 consumer confirmation, Wave 5 serving contract, and legal/security review.
- **Risk / trade-off:** signed provenance improves traceability but adds key-management and compatibility costs; storing prompts or stable prompt hashes may create privacy and linkability risks.
- **Success metrics:** invalid signed manifests are rejected; 100% of generated results in the validated profile identify model digest and backend version; external provenance validation succeeds for supported output formats; isolation and resource-abuse suites pass with no cross-tenant result leakage.

### Cross-wave assumptions, risks, and decision gates

- Effort estimates assume one engineer-week equals focused implementation/test time; they exclude external model licensing, runner provisioning, review queues, and blocked dependency/build remediation. Re-estimate after Wave 1.
- The default benchmark fixture, target hardware, server consumer, model license, and required content policy are **open assumptions**, not established repository facts. Wave 1/4 must resolve them before release commitments.
- The inspected Developer LLM Wiki snapshot is `2026-11-30T19:03:26+00:00`, with 8,126
  sources and one changed `STORAGE.md`; it is secondary inventory, not worktree proof.
  No dedicated diffusion wiki was found. Module code, headers, tests and build definitions
  remain the behavioral evidence sources.
- A release gate cannot be called complete solely because a test or benchmark target exists: publish command, configuration, environment, and run result. No real-backend or performance pass is claimed by this plan.
- If real-model or representative-hardware evidence is unavailable, retain `[~]`/`[!]` status and do not claim production readiness. Preserve stub mode for ordinary CI without treating it as inference validation.

## Implementation Phases

### Phase 1 — Design / API Contract ✅
- [x] `IImageGenerationBackend`, `GeneratedImage`, `SDGenerationConfig` defined
- [x] `SDPromptSanitizer` separating content policy from inference

### Phase 2 — Core Implementation ✅
- [x] `SDPlugin` wiring sanitizer → generator → provenance → PNG
- [x] `SDConfig` with JSON round-trip

### Phase 3 — Error Handling & Edge Cases ✅
- [x] Blocked prompts: `success=false`, `blocked_count++`, no generator call
- [x] Uninitialised state: `success=false`, `error_message`
- [x] Generator exception isolation

### Phase 4 — Tests ✅
- [x] Focused coverage expanded to 62 tests across groups A–Q
- [x] Added coverage for model SHA-256 gate, dimension guards, ControlNet+LoRA request flow, pHash behavior

### Phase 5 — Performance / Hardening
- [x] Thread-safe generate/generateBatch/generateImg2Img (v2.1.0)
- [x] `negative_prompt` content-policy enforcement (v2.1.0)
- [x] Real PNG encoder — stored-deflate zlib with CRC-32 and Adler-32 (v2.2.0)
- [x] Dimension guard enforcement for generation/img2img/control image paths
- [x] Model SHA-256 verification gate at initialization
- [~] Benchmark: time-to-PNG target added (`bench_stable_diffusion_release_gates`); real-model baseline pending
- [~] Thread-safety audit for SDCppGenerator (parallel calls) — opt-in real-backend audit target added

### Phase 6 — Documentation & Acceptance ✅
- [x] README, CHANGELOG, ROADMAP, ARCHITECTURE, FUTURE_ENHANCEMENTS, AUDIT, SECURITY

## Production Readiness Checklist

- [x] Unit tests present (62 tests)
- [x] Stub mode for CI without model file
- [x] Injection constructor for test doubles
- [x] Content-policy sanitizer before every generate call
- [ ] Complete the agreed provenance contract for every outcome (SD-FUNC-03; Target: proposed v2.5.0)
- [x] Thread-safe generate/generateBatch/generateImg2Img
- [x] `negative_prompt` content-policy enforcement
- [x] Batch generation API
- [x] Img2img interface with stub pass-through
- [x] Real PNG encoder (IDAT chunk, CRC-32, Adler-32 — no external deps)
- [x] `SDCppGenerator` — real stable-diffusion.cpp integration (compiled when `THEMIS_ENABLE_STABLE_DIFFUSION=ON`)
- [~] End-to-end integration test with a real GGUF model file — opt-in target present
- [~] `SDCppGenerator` thread-safety audit for parallel calls — opt-in target present
- [x] Invalid/unavailable runtime capability fails explicitly; stub/test plugins report degraded state
- [x] Configured policy and integrity state fail closed when unavailable or invalid

### Phase 7 — PluginManager Hot-Plug Integration ✅ (v2.3.0)
- [x] `SDPluginAdapter : IThemisPlugin` — wraps `SDPlugin`, implements `initialize(config_json)`, `shutdown()`, `getType()`, `getCapabilities()`, `getInstance()`; `PluginType::IMAGE_GENERATION`
- [x] `SDPluginRegistrar` — `createPlugin()`, `createAdapter()`, `defaultReloadCallback()`, `enableHotPlug()`, `disableHotPlug()`
- [x] 12 unit tests (`SDPluginRegistrarTests`, groups A–D) in `src/stable_diffusion/tests/test_sd_plugin_registrar.cpp`

## Known Issues & Limitations

- `SDCppGenerator` requires the `stable-diffusion.cpp` submodule and `THEMIS_ENABLE_STABLE_DIFFUSION=ON`;
  enabling it without the library fails configuration. `SDStubGenerator` is selected only
  when native execution is disabled and plugin readiness reports degraded state.
- `SDPlugin` thread-safety applies to individual method calls; external callers must not
  share an `SDPlugin` instance across threads without external synchronisation for
  `initialize()` calls.
- `SDCppGenerator` parallel-call safety depends on stable-diffusion.cpp's own thread model;
  an opt-in real-backend parallel-generation test exists, but this document has no evidence
  that it has been run against a configured deployment model/runtime.
- Generated `DOXYGEN.md` (2026-09-20) and `MODULE_GAPS.md` (2026-06-04) are stale snapshots.
  **TODO:** regenerate them with their documented tools and revalidate their findings; Doxygen
  was unavailable during this documentation audit.
- No real-model latency, compatibility, image-quality, or memory envelope is published;
  source/test presence and stub/test benchmark results cannot qualify native release behavior.

## Breaking Changes

None (v2.0.0 is the initial release).

## Historical Unused-Functions Snapshot

The 2026-04-20 [`src/UNUSED_FUNCTIONS_REPORT.md`](../UNUSED_FUNCTIONS_REPORT.md) is historical
and is not a current usage inventory.
Current source defines and uses `samplerFromString` in `include/stable_diffusion/sd_generator.h`;
the plugin and registrar are also present in source and CMake registration.
**TODO:** refresh `src/UNUSED_FUNCTIONS_REPORT.md` before using its classifications for cleanup.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `stable_diffusion`
- [!] TODO: confirm which Wave-D tracing/exporter/operator-remediation requirements apply; the
  inspected module source does not establish those capabilities. The scoped high-cardinality
  stress test uses in-process simulations and does not exercise `SDPlugin`.
- [ ] Provide or link long-duration soak evidence for the module's actual generation paths
  (Target: Q1 2027); no such evidence was found in the scoped tests.
- [!] TODO: link an operator runbook for module-critical scenarios or confirm that none is required.

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [!] TODO: confirm applicability of distributed/acceleration fail-closed criteria; no such
  runtime path is evidenced by the scoped Stable Diffusion source/header set.
- [ ] Publish representative-hardware p95/p99 measurements; `benchmarks/stable_diffusion/BASELINE.md`
  currently records pending runs, not published measurements (Target: Q1 2027).
- [!] TODO: provide evidence or confirm applicability for diagnostics, alerts, and operator runbooks.
