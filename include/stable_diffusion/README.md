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

# stable_diffusion Module Headers

<!-- Status: current | validated: 2026-08-09 | Primary: include/stable_diffusion/ | Secondary: docs/de/stable_diffusion/ -->
<!-- Links: ../../src/stable_diffusion/README.md · ../../src/stable_diffusion/ROADMAP.md · ../../src/stable_diffusion/FUTURE_ENHANCEMENTS.md -->

Public headers for Stable Diffusion image-generation plugin integration.

## Headers

| Header | Purpose |
|---|---|
| `sd_config.h` | `SDConfig` struct with JSON round-trip (`fromJson` / `toJson`) for plugin initialization |
| `sd_generator.h` | `ISDGenerator` strategy interface; `SDStubGenerator` (CI/no-model); `InMemorySDGenerator` (test double); `SDCppGenerator` (real backend, compiled only when `THEMIS_ENABLE_STABLE_DIFFUSION` is defined) |
| `sd_plugin.h` | `SDPlugin` — top-level `IImageGenerationBackend` implementation wiring sanitizer, generator, and provenance stamps |
| `sd_plugin_registrar.h` | `SDPluginAdapter` (`IThemisPlugin` wrapper) and `SDPluginRegistrar` factory / hot-plug helpers |
| `sd_prompt_sanitizer.h` | `SDPromptSanitizer` — case-insensitive keyword blocklist; file-loadable |

## Public API Surface

### `SDPlugin` (`sd_plugin.h`)

- `SDPlugin()` — default constructor; uses the build-selected native strategy or explicitly degraded `SDStubGenerator`
- `SDPlugin(std::unique_ptr<ISDGenerator>, SDPromptSanitizer)` — injection constructor for tests
- `initialize(model_path, config)` — load model and apply `SDConfig`
- `isInitialized() const` — readiness check
- `generate(prompt, cfg)` — text-to-image; returns `GeneratedImage` with provenance stamps
- `generateBatch(prompts, cfg)` — generate multiple images; results in same order as input
- `generateImg2Img(prompt, cfg)` — image-to-image denoising; unsupported strategies fail explicitly
- `isPromptAllowed(prompt) const` — content-policy pre-check without generating
- `getModelId() const` — active model path or `"stub"`
- `getPluginVersion() const` — returns `"2.3.0"`
- `getBackendMode() const` — `"native"`, `"stub"`, `"test"`, `"unknown"`, or `"unavailable"`
- `isDegraded() const` — `true` unless the active strategy is native
- `getStatistics() const` — JSON counters plus initialization, model, backend mode, and degraded state

### `ISDGenerator` / concrete generators (`sd_generator.h`)

- `ISDGeneratorCapabilities` — optional mixin for model, img2img, ControlNet, LoRA,
  and backend-mode capability publication without changing the existing `ISDGenerator` vtable;
  strategies predating this mixin retain delegated-call behavior
- `ISDGenerator::initialize(cfg)` / `isInitialized()` / `getModelId()`
- `ISDGenerator::generate(prompt, cfg, out_width, out_height, out_seed)` — returns raw RGB byte buffer
- `ISDGenerator::generateImg2Img(prompt, cfg, ...)` — default fails closed; implementations opt in
- `SDStubGenerator` — always available; returns zero-filled RGB; img2img passes input image through
- `InMemorySDGenerator` — pre-settable pixel data; records img2img call details for assertions
- `SDCppGenerator` — delegates to `stable-diffusion.cpp` C API; available only when `THEMIS_ENABLE_STABLE_DIFFUSION` is defined

### `SDPromptSanitizer` (`sd_prompt_sanitizer.h`)

- `SDPromptSanitizer(blocked_keywords)` — construct from keyword vector
- `SDPromptSanitizer::fromFile(path)` — load one keyword per line (`#` = comment)
- `isAllowed(prompt) const` — `false` if any blocked keyword found (case-insensitive)
- `sanitize(prompt) const` — returns prompt with all blocked keywords removed
- `blockedCount() const` — number of active keywords

### `SDConfig` (`sd_config.h`)

- `SDConfig::fromJson(j)` — construct from `nlohmann::json`
- `SDConfig::toJson() const` — serialize to `nlohmann::json`

### `SDPluginRegistrar` / `SDPluginAdapter` (`sd_plugin_registrar.h`)

- `SDPluginRegistrar::createPlugin(config)` — create standalone `SDPlugin`
- `SDPluginRegistrar::createAdapter(config)` — create `SDPluginAdapter` for `plugins::PluginManager`
- `SDPluginRegistrar::defaultReloadCallback()` — default hot-plug reload handler
- `SDPluginRegistrar::enableHotPlug(manager, directory)` / `disableHotPlug(manager)`
- `SDPluginAdapter::initialize(config_json)` / `shutdown()` / `getInstance()`

## Runtime Configuration Keys

`SDConfig` (used in `SDPlugin::initialize()` and `SDPluginRegistrar`) accepts:

| Key | Type | Default | Notes |
|---|---|---|---|
| `model_path` | string | `""` | Non-empty paths require a strategy capable of model loading; stub-only builds reject them |
| `width` | integer | `512` | Output image width; invalid initialization/request state is rejected (`1..8192`) |
| `height` | integer | `512` | Output image height; invalid initialization/request state is rejected (`1..8192`) |
| `steps` | integer | `20` | Diffusion steps; requests must be in `[1,1000]` |
| `cfg_scale` | float | `7.0` | Finite positive classifier-free guidance scale |
| `sampler` | string | `"euler_a"` | One of `euler`, `euler_a`, `heun`, `dpm2`, `dpm++2s_a`, `dpm++2m`, `dpm++2mv2`, `lcm`; unknown names fail |
| `seed` | integer | `-1` | Fixed seed; `-1` = random |
| `blocked_keywords_file` | string | `""` | Path to plain-text keyword blocklist (one per line) |
| `negative_prompt` | string | `""` | Negative conditioning text; screened by `SDPromptSanitizer` |
| `model_sha256` | string | `""` | Expected SHA-256; when non-empty, verification availability and a 64-digit hexadecimal match are required |

## Runtime Behavior, Errors, and Limits

- **Stub mode** is always available without a model file; `SDStubGenerator` returns a
  zero-filled RGB buffer (solid black), records the seed actually used, and reports
  `getBackendMode()=="stub"` / `isDegraded()==true` without changing `GeneratedImage` ABI
  layout. It cannot satisfy a non-empty requested model path.
- **Real inference** (`SDCppGenerator`) requires `THEMIS_ENABLE_STABLE_DIFFUSION=ON` at
  build time, the stable-diffusion.cpp library to be found and linked, and a valid GGUF or
  safetensors model at the path given to `initialize()`.
- **Content policy**: every `generate()`, `generateBatch()`, and `generateImg2Img()` call
  screens both `prompt` and `negative_prompt` through `SDPromptSanitizer::isAllowed()`
  before reaching the generator. Blocked prompts return `success=false` without calling
  the model and increment `blocked_count`. This is literal keyword-list filtering, not
  comprehensive content moderation or a safety guarantee.
- **Uninitialized plugin**: calling `generate*()` before `initialize()` returns
  `GeneratedImage{success=false, error_message="...not initialized..."}`.
- **Generator exception**: exceptions thrown by the generator are caught; the result is
  `success=false` with `error_message=exception.what()` and `error_count` is incremented.
- **Capability validation**: unsupported sampler, ControlNet, LoRA, img2img, or mask requests
  return `success=false`. The default `ISDGenerator::generateImg2Img()` does not substitute
  text-to-image behavior.
- **Thread safety**: `generate()`, `generateBatch()`, and `generateImg2Img()` are
  serialized by an internal `std::mutex`. `initialize()` and `shutdown()` are not
  concurrently safe with each other or with generate paths.
- **`SDCppGenerator` parallel calls** are serialized within the generator instance. An
  opt-in real-backend parallel-generation test exists in
  `SDPluginRealBackendE2ETests`; test presence alone is not evidence that a specific model
  or deployment runtime has been exercised. External deployment policy may require stricter
  process-level serialization.
- **Provenance stamps** are populated by `SDPlugin`, not by generators. `GeneratedImage`
  retains model identity and plugin version; concrete backend mode and degraded state are
  available from plugin getters/statistics for ABI compatibility. `generation_timestamp`
  is assigned on successful generation only.
- **`prompt_hash`** uses FNV-1a 64-bit (not cryptographic; the algorithm is fixed across
  plugin versions so hash values are stable and reproducible for the same sanitized prompt
  on accepted requests; blocked requests fingerprint the original prompt.

## Usage

### Stub mode (no model required)

```cpp
#include "stable_diffusion/sd_plugin.h"

auto plugin = std::make_unique<themis::imggen::SDPlugin>();
plugin->initialize("", {});

themis::imggen::SDGenerationConfig cfg;
cfg.width = 512; cfg.height = 512; cfg.steps = 20;

auto img = plugin->generate("a mountain landscape at sunset", cfg);
if (img.success) {
    // img.png_data contains valid PNG bytes
    // img.prompt_hash holds the FNV-1a fingerprint of the sanitised prompt
}
```

### Batch generation

```cpp
#include "stable_diffusion/sd_plugin.h"

themis::imggen::SDPlugin plugin;
plugin.initialize("", {});

themis::imggen::SDGenerationConfig cfg;
cfg.width = 256; cfg.height = 256; cfg.steps = 10;

auto results = plugin.generateBatch({"a cat", "a dog", "a house"}, cfg);
for (const auto& img : results) {
    if (img.success) { /* process img.png_data */ }
}
```

### Injecting a test double

```cpp
#include "stable_diffusion/sd_plugin.h"
#include "stable_diffusion/sd_generator.h"
#include "stable_diffusion/sd_prompt_sanitizer.h"

auto gen = std::make_unique<themis::imggen::InMemorySDGenerator>();
gen->setNextPixels({0xFF, 0x00, 0x00}, 1, 1);  // 1×1 red pixel

themis::imggen::SDPlugin plugin(std::move(gen),
    themis::imggen::SDPromptSanitizer({"nsfw"}));
plugin.initialize("", {});

auto img = plugin.generate("a red square", {});
// img.success == true, img.png_data == valid 1×1 PNG
```

### PluginManager integration via registrar

```cpp
#include "stable_diffusion/sd_plugin_registrar.h"
#include "plugins/plugin_manager.h"

nlohmann::json cfg = {{"model_path", "/models/sd-v1-5.gguf"}};
auto adapter = themis::imggen::SDPluginRegistrar::createAdapter(cfg);
// hand to plugins::PluginManager::registerPlugin() or enable hot-plug:
themis::imggen::SDPluginRegistrar::enableHotPlug(manager, "/models/");
```

## Installation

This module ships with ThemisDB. Add the repository `include/` directory to your
target's include path:

```cmake
target_include_directories(your_target PRIVATE ${THEMISDB_INCLUDE_DIR})
```

## Troubleshooting

- **Images are black and `degraded=true`**: `SDStubGenerator` is explicitly active. Build
  with `THEMIS_ENABLE_STABLE_DIFFUSION=ON` and initialize with a non-empty model path for
  native generation.
- **`generate()` returns `success=false` with "not initialized"**: call `initialize()`
  before any generate path.
- **Prompt blocked unexpectedly**: inspect `isPromptAllowed(prompt)` and check the
  keyword list passed to the constructor or loaded via `blocked_keywords_file`.
- **`SDCppGenerator` not available**: enabling
  `THEMIS_ENABLE_STABLE_DIFFUSION=ON` now fails CMake configuration if the native library
  cannot be found. Keep the option off only for explicitly degraded stub/test operation.
- **`generateImg2Img()` behavior depends on the generator**: supported test/native generators
  opt in. `SDStubGenerator` pass-through is degraded by contract; the generic strategy
  fallback is no longer treated as img2img capability.
- **Thread-safety concerns with `SDCppGenerator`**: parallel calls depend on the
  downstream `stable-diffusion.cpp` runtime. Run the opt-in real-backend test with the
  deployment model/runtime; serialize externally if that evidence is unavailable.

## See Also

- [`../../src/stable_diffusion/README.md`](../../src/stable_diffusion/README.md) — implementation overview and quick start
- [`../../src/stable_diffusion/ARCHITECTURE.md`](../../src/stable_diffusion/ARCHITECTURE.md) — component diagram and data-flow
- [`../../src/stable_diffusion/ROADMAP.md`](../../src/stable_diffusion/ROADMAP.md) — delivery status and planned features
- [`../../src/stable_diffusion/FUTURE_ENHANCEMENTS.md`](../../src/stable_diffusion/FUTURE_ENHANCEMENTS.md) — remaining hardening and E2E follow-ups
- [`../../src/stable_diffusion/SECURITY.md`](../../src/stable_diffusion/SECURITY.md) — module security notes
- [`../../src/stable_diffusion/PRODUCTION_REQUIREMENTS.md`](../../src/stable_diffusion/PRODUCTION_REQUIREMENTS.md) — production gates and release criteria
- [`../../src/stable_diffusion/PERFORMANCE_EXPECTATIONS.md`](../../src/stable_diffusion/PERFORMANCE_EXPECTATIONS.md) — benchmark expectations
- [`../../docs/en/stable_diffusion/index.md`](../../docs/en/stable_diffusion/index.md) — English secondary overview
- [`../../docs/de/stable_diffusion/index.md`](../../docs/de/stable_diffusion/index.md) — Deutsche Sekundärübersicht
