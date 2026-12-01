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

> **Build (Linux):** `cmake --preset linux-release && cmake --build --preset linux-release`<br>
> **Build (Windows):** `cmake --preset windows-release && cmake --build --preset windows-release`

<!-- Status: current | validated: 2026-10-31 | Primary: src/stable_diffusion/ -->
<!-- Links: ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

# Stable Diffusion Image Generation Plugin

Image generation plugin for ThemisDB backed by stable-diffusion.cpp.

## Module Purpose

Implements text-to-image generation for ThemisDB. Provides an `IImageGenerationBackend`
interface with configurable keyword filtering and an implementation (`SDPlugin`) backed by
[stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp) and a stub mode that
does not require that backend library or a model file.

Keyword-based content-policy filtering is built in: prompts are screened by `SDPromptSanitizer`
before reaching the generator. Blocked prompts return a `GeneratedImage` with
`success=false` without ever calling the model.

## Subsystem Scope

**In scope:** Text-to-image generation, prompt sanitization, content-policy keyword filtering,
PNG output encoding, provenance stamp injection, per-generation statistics.

**Out of scope:** Video/animation generation, image upscaling (external),
integration with the document storage pipeline (handled by `document` module).

## Relevant Interfaces

- `include/plugins/image_generation_interface.h` — `IImageGenerationBackend`, `GeneratedImage`, `SDGenerationConfig`
- `include/stable_diffusion/sd_plugin.h` — `SDPlugin` (top-level)
- `include/stable_diffusion/sd_generator.h` — `ISDGenerator`, `SDStubGenerator`, `InMemorySDGenerator`
- `include/stable_diffusion/sd_prompt_sanitizer.h` — `SDPromptSanitizer`
- `include/stable_diffusion/sd_config.h` — `SDConfig`

## Current Delivery Status

**Maturity:** EXPERIMENTAL (v2.3.0; root `ROADMAP.md` aggregate) — Core pipeline is available
in stub mode; real inference requires `THEMIS_ENABLE_STABLE_DIFFUSION=ON`, the
stable-diffusion.cpp library to be found and linked, and a model file.

Successful stub/test execution is explicitly reported by plugin getters and statistics
with `backend_mode="stub"` or `"test"` and `degraded=true`. Results retain the stable
public layout and identify the active model in `model_id`. A non-empty model path cannot initialize against a
strategy that cannot load models, and enabling the native build option without the
native library is a configure-time error rather than a silent stub fallback.

## Quick Start

```cpp
#include "stable_diffusion/sd_plugin.h"

// Stub mode (no model required)
auto plugin = std::make_unique<themis::imggen::SDPlugin>();
plugin->initialize("", {});

themis::imggen::SDGenerationConfig cfg;
cfg.width = 512; cfg.height = 512; cfg.steps = 20;
auto img = plugin->generate("a mountain landscape at sunset", cfg);
if (img.success) {
    // img.png_data contains the PNG bytes
    // plugin->getBackendMode() == "stub", plugin->isDegraded() == true
}

// With injected generator (tests)
auto gen = std::make_unique<themis::imggen::InMemorySDGenerator>();
gen->setNextPixels({0,0,0}, 1, 1);
auto plugin = std::make_unique<themis::imggen::SDPlugin>(std::move(gen),
    themis::imggen::SDPromptSanitizer({"nsfw"}));
```

## Architecture Overview

```
┌──────────────────────────────────────┐
│            SDPlugin                  │  ← IImageGenerationBackend
│  ┌────────────────────────────────┐  │
│  │     SDPromptSanitizer          │  │  content-policy keyword blocklist
│  └────────────────────────────────┘  │
│  ┌────────────────────────────────┐  │
│  │       ISDGenerator             │  │  ← strategy
│  │  ├── SDStubGenerator           │  │     (no model, CI)
│  │  ├── InMemorySDGenerator       │  │     (test double)
│  │  └── (SDCppGenerator)          │  │     (real model, optional)
│  └────────────────────────────────┘  │
└──────────────────────────────────────┘
```

## Build

```cmake
# Stub mode (default)
cmake -B build && cmake --build build --target test_sd_plugin

# Real inference
cmake -B build -DTHEMIS_ENABLE_STABLE_DIFFUSION=ON
```

## Test Suite

| Suite | Count | Labels |
|---|---|---|
| `SDPluginFocusedTests` | 62 | `plugins;stable_diffusion;image_generation;v2.3.0` |
| `SDPluginRegistrarTests` | 12 | `plugins;stable_diffusion;image_generation;registrar;v2.3.0` |
| `SDPluginRealBackendE2ETests` | 2 | `plugins;stable_diffusion;image_generation;e2e;real_backend;v2.3.0` (opt-in) |
| Modular focused suites | 5 source files under `tests/stable_diffusion/` | CTest names are `<source-stem>_StableDiffusionFocusedTests`; high-cardinality test is simulation-only |

The legacy focused and registrar targets are registered only when CMake finds OpenSSL.
The real-backend E2E target additionally requires `THEMIS_ENABLE_STABLE_DIFFUSION=ON` and
the stable-diffusion.cpp library to be found and linked.
Registrar factories now reject a supplied model path when initialization fails; an object
without an explicit model remains uninitialized until the adapter is initialized by its owner.

```bash
ctest -R "SDPlugin(Focused|Registrar)Tests" --output-on-failure
ctest -R StableDiffusionFocusedTests --output-on-failure
# real-backend opt-in:
# THEMIS_SD_E2E_MODEL_PATH=/path/to/model.gguf ctest -R SDPluginRealBackendE2ETests --output-on-failure
```

## Dependencies

| Dependency | Required | Purpose |
|---|---|---|
| `nlohmann_json` | ✅ | config / stats |
| `stable-diffusion.cpp` | ❌ optional | real model inference |
| OpenSSL | ❌ optional | model SHA-256 gate when found and enabled |

## Provenance Fields

Successful generated images carry:

| Field | Value |
|---|---|
| `plugin_version` | `"2.3.0"` |
| `generation_timestamp` | Unix epoch milliseconds |
| `prompt_hash` | FNV-1a 64-bit hex of sanitised prompt |
| `perceptual_hash` | optional 64-bit perceptual hash (non-fatal if unavailable) |
| `model_id` | model path or `"stub"` |
Failure results do not necessarily contain every provenance field: for example,
`generation_timestamp` is assigned on successful generation only. Backend identity and
degradation state are populated for both success and failure results. This module does not
claim image quality or runtime compatibility from stub/test execution.

## Failure Contract

- Malformed JSON, unreadable configured policy files, unavailable requested model capability,
  malformed SHA-256, or unavailable digest verification return `initialize()==false`.
- `steps` must be in `[1, 1000]`, `cfg_scale` finite and positive, and sampler names must
  match the documented set; unsupported options return `success=false` before inference.
- Exact RGB output shape is required. Undersized or trailing bytes are rejected.
- Img2img strength must be finite and in `[0,1]`; masks are rejected until explicitly supported.
- Unsupported ControlNet, LoRA, or img2img capability returns `success=false`; there is no
  silent text-to-image substitution at the strategy boundary.

## Installation

This module is built as part of ThemisDB. See the root `CMakeLists.txt` for build configuration.

## Usage

The implementation files in this module are compiled into the ThemisDB library.
See [`../../include/stable_diffusion/README.md`](../../include/stable_diffusion/README.md) for the public API.

## See Also

- [`../../include/stable_diffusion/README.md`](../../include/stable_diffusion/README.md) — public API reference (headers, config, usage, troubleshooting)
- [`ARCHITECTURE.md`](./ARCHITECTURE.md) — component diagram and data-flow
- [`ROADMAP.md`](./ROADMAP.md) — delivery status and planned features
- [`FUTURE_ENHANCEMENTS.md`](./FUTURE_ENHANCEMENTS.md) — remaining hardening and E2E follow-ups
- [`SECURITY.md`](./SECURITY.md) — module security notes
- [`PRODUCTION_REQUIREMENTS.md`](./PRODUCTION_REQUIREMENTS.md) — production gates and release criteria
- [`PERFORMANCE_EXPECTATIONS.md`](./PERFORMANCE_EXPECTATIONS.md) — benchmark expectations
- [`../../docs/en/stable_diffusion/index.md`](../../docs/en/stable_diffusion/index.md) — English secondary overview
- [`../../docs/de/stable_diffusion/index.md`](../../docs/de/stable_diffusion/index.md) — Deutsche Sekundärübersicht
