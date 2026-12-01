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

<!--
Last Updated: 2026-08-09
Source Level: level1
SOT Domain: module-behavior
Canonical Sources:
- src/stable_diffusion/sd_plugin.cpp
- include/stable_diffusion/sd_generator.h
- include/plugins/image_generation_interface.h
- src/stable_diffusion/tests/test_sd_plugin.cpp
Related Milestone: DOC-WEEKLY-2026-W32
-->

# Stable Diffusion Production Requirements

## Feature Gates

- [x] **ControlNet request handling**
  - `SDGenerationConfig` / `Img2ImgConfig` must carry `control_image_rgb`, `control_width`, `control_height`, `control_model_path`, `control_strength`.
  - Invalid control image shape or strength outside `[0.0, 1.0]` must fail request.
  - Evidence: `sd_plugin.cpp` validation + focused tests `N4`, `N6`.

- [x] **LoRA request handling**
  - `lora_adapter_path` + `lora_scale` must be validated (`scale > 0`, finite).
  - LoRA apply failure must fail request with actionable error.
  - Evidence: `sd_plugin.cpp` apply path + focused tests `N5`, `N4`.

- [x] **pHash metadata behavior**
  - Successful generations must attempt `GeneratedImage::perceptual_hash`.
  - pHash computation failure must be non-fatal.
  - Evidence: `sd_plugin.cpp::computePerceptualHash` + focused tests `P4`, `P5`.

- [x] **Model SHA-256 integrity check**
  - When `THEMIS_SD_ENABLE_SHA256` is enabled and OpenSSL is found, `initialize(model_path, config)`
    must reject a model when `model_sha256` does not match the computed SHA-256.
  - If a digest is configured but verification is unavailable, initialization fails closed.
  - Evidence: `src/stable_diffusion/CMakeLists.txt`, `sd_plugin.cpp` initialization gate, and
    focused tests `J4`, `J5`.

- [x] **Dimension guards**
  - Reject non-positive dimensions, dimensions above `8192`, and overflow-risk image sizes.
  - Require exact RGB buffer size for generation, img2img, and control input/output.
  - Evidence: `validateGenerationDimensions`, `validateRgbBufferShape`, focused test `K4`.

- [x] **Execution capability and degraded-state contract**
  - Non-empty model paths require model-loading capability.
  - Unsupported sampler, steps, CFG, ControlNet, LoRA, img2img, or mask state fails before inference.
  - Plugin getters/statistics identify backend mode and degradation while preserving the
    stable `GeneratedImage` ABI layout.
  - Native-option configuration without the native library fails CMake configuration.

- [x] **Trust/configuration fail-closed gate**
  - Wrong JSON types, invalid dimensions/steps/CFG/sampler, unreadable configured policy files,
    malformed SHA-256, and unavailable digest verification reject initialization.
  - Evidence: `initialize()`, modular initialization tests, and focused plugin error tests.

## Verification Gates

- [x] **Focused test gate**
  - `SDPluginFocusedTests` must pass (62 tests in `test_sd_plugin.cpp`).
  - `SDPluginRegistrarTests` must pass (12 tests in `test_sd_plugin_registrar.cpp`).
  - CMake registers these legacy targets only when OpenSSL is found.
  - Latest local evidence (2026-08-09): both suites pass on `community-release-allow-missing-rocksdb`
    with `THEMIS_AUTO_BOOTSTRAP_DEPS=ON`.

- [~] **Benchmark gate**
  - A stable_diffusion benchmark target must exist under `benchmarks/stable_diffusion/`.
  - Required release criterion: publish baseline (latency + memory) for stub and real backend.
  - Current state: benchmark target exists (`bench_stable_diffusion_release_gates`);
    proxy results must remain labeled non-native and baseline publication remains open.
  - Required native sign-off command records backend revision, model SHA-256, hardware,
    resolution, sampler, steps, seed, warm/cold state, p50/p95/p99, RSS and VRAM.

- [~] **E2E gate**
  - Real-backend E2E must run with `THEMIS_ENABLE_STABLE_DIFFUSION=ON` and a verified model file.
  - Required checks: initialization success with matching SHA-256, one text2img and one img2img path returning valid PNG.
  - Current state: dedicated target `SDPluginRealBackendE2ETests` is present (opt-in via `THEMIS_SD_E2E_MODEL_PATH`); CI wiring and evidence publication remain open.
  - Stub/test passes do not satisfy this gate and must retain `degraded=true` evidence.
