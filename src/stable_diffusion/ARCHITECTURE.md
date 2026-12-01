---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone. Original creation dates
> could not be verified from available history; `Created` records this AI-assisted revision.

> **Architektur-Hinweis:** Klassen/Typen/Namespaces mit aktuellem Sourcecode abgleichen. Symbole, die nicht im Source gefunden werden, mit `<!-- TODO: verify symbol -->` markieren.

# Stable Diffusion Plugin — Architecture Guide

<!-- Status: current | source-reviewed: 2026-11-30 | Primary: src/stable_diffusion/ -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

**Version:** 1.0
**Last Updated:** 2026-11-30
**Module Path:** `src/stable_diffusion/`

---

## 1. Overview

The Stable Diffusion plugin integrates [stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp)
into ThemisDB's plugin system as an `IImageGenerationBackend`. It converts text prompts into PNG
images with success-path provenance metadata and configurable keyword-based prompt filtering.

The plugin separates three orthogonal concerns:

1. **Content policy** — `SDPromptSanitizer` screens and sanitises prompts before inference.
2. **Inference** — `ISDGenerator` (strategy) decouples model execution from lifecycle.
3. **Provenance** — `SDPlugin` populates provenance fields along the request path; not every
   failure result currently has every field. **TODO:** reconcile this with the public interface
   header, which describes provenance fields as mandatory.

---

## 2. Design Principles

- **Policy-first** — prompts are screened before reaching the generator; blocked prompts
  never touch the model.
- **Build-selected strategy** — the default build selects `SDStubGenerator`;
  stable-diffusion.cpp is optional. Stub success is not inference qualification.
- **Injection-friendly** — `SDPlugin(std::unique_ptr<ISDGenerator>, SDPromptSanitizer)`
  constructor enables full unit testing.
- **Provenance owned by the plugin** — `SDPlugin`, not the generator, populates provenance
  fields. `generation_timestamp` is currently assigned only after successful generation;
  prompt hashes are absent on some early error paths.
- **Non-cryptographic prompt fingerprint** — `prompt_hash` uses FNV-1a 64-bit. Optional
  model SHA-256 verification is separate and requires the build-time SHA-256 gate/OpenSSL.

## Provider / consumer boundary

- **Provides:** [`SDPlugin`](../../include/stable_diffusion/sd_plugin.h)
  implements typed generation, batch and img2img;
  [`SDPluginAdapter` / registrar](sd_plugin_registrar.cpp) provide
  PluginManager integration helpers, not evidence of a wired server route.
- **Consumes:** The plugin owns an injected `ISDGenerator` and sanitizer.
  [Build gates](CMakeLists.txt) select the optional linked
  stable-diffusion.cpp backend or stub; the
  [real-model E2E](tests/test_sd_plugin_real_backend_e2e.cpp) is opt-in,
  whereas focused fixtures do not establish production inference.
- **Contract:** Generation calls serialize; lifecycle concurrency is not
  established. Adapter shutdown replaces the owned plugin. Invalid requests
  return failure and some failure provenance is incomplete. An unreadable
  configured blocklist leaves the baseline sanitizer in use
  ([source](sd_plugin.cpp)); keyword screening is not comprehensive moderation.
  The optional model digest is not a signer trust chain; DLL admission,
  execution isolation and caller authorization are separate host concerns.
- **Target:** Direct typed strategies, with no universal base or extra
  pass-through. The [roadmap](ROADMAP.md) tracks real-backend evidence and
  the blocklist and reload failure contracts.

---

## 3. Component Diagram

```
┌──────────────────────────────────────────────────────────────────┐
│  IImageGenerationBackend  (include/plugins/image_generation_interface.h) │
└───────────────────────────┬──────────────────────────────────────┘
                            │ implements
                ┌───────────▼──────────────────┐
                │         SDPlugin             │
                │  ┌─────────────────────────┐ │
                │  │   SDPromptSanitizer      │ │  content-policy
                │  └─────────────────────────┘ │
                │  ┌─────────────────────────┐ │
                │  │     ISDGenerator         │ │  ← strategy
                │  │  ┌──────────────────┐   │ │
                │  │  │ SDStubGenerator  │   │ │  (CI / no model)
                │  │  ├──────────────────┤   │ │
                │  │  │ InMemorySDGen.   │   │ │  (test double)
                │  │  ├──────────────────┤   │ │
                │  │  │ (SDCppGenerator) │   │ │  (real model, optional)
                │  │  └──────────────────┘   │ │
                │  └─────────────────────────┘ │
                └──────────────────────────────┘
```

---

## 4. Key Data Flows

### 4.1 generate(prompt, cfg)

```
SDPlugin::generate(prompt, cfg)
  ├─ check initialized / SDPromptSanitizer::isAllowed(prompt)
  │                                      → if blocked: error + hash of original prompt
  ├─ check negative_prompt policy       → if blocked: error + hash of original prompt
  ├─ SDPromptSanitizer::sanitize(prompt)    → sanitised_prompt
  ├─ compute prompt_hash = FNV-1a(sanitised_prompt)
  ├─ validate dimensions / control inputs / LoRA scale
  ├─ optional applyLoRA(cfg.lora_adapter_path, cfg.lora_scale)
  ├─ ISDGenerator::generate(sanitised, cfg) → rgb_bytes, width, height, seed_used
  ├─ encodeMinimalPng(rgb, width, height)   → png_data
  ├─ computePerceptualHash(rgb, width, height) → optional perceptual_hash
  ├─ on success, set generation_timestamp and remaining result metadata
  └─ return GeneratedImage { success=true, png_data, prompt_hash, ... }
```

### 4.2 Error Paths

| Condition | Behaviour |
|-----------|-----------|
| Plugin not initialised | `success=false`; `plugin_version` set, no prompt hash or timestamp |
| Blocked prompt | `success=false`, `blocked_count++`; hash uses original prompt, no timestamp |
| Other early error | `success=false`; hash may be set after policy checks, no timestamp |
| Successful generation | `success=true`; hash uses sanitised prompt and timestamp is set |

### 4.3 Source-traced functional review (2026-11-30)

**Scope / authority:** level1, module-behavior and API-contract; the linked repository-owned
headers, implementation and test registrations are canonical for these observations.
This is source inspection, not an executed build, inference or performance result.
The [wiki inventory](../../ai_context/developer_llm_wiki/WIKI_STATUS.json) records
`2026-11-30T19:03:26+00:00`, 8,126 sources and one changed `STORAGE.md`; that snapshot
does not prove worktree coverage. No dedicated diffusion wiki/API-contract page was found
in the inspected wiki and `ai_context/api_contracts` context. The
[root maturity aggregate](../../ROADMAP.md) remains EXPERIMENTAL.

#### Flow A — configuration / factory → initialization → text-to-image

- [`SDConfig::fromJson`](sd_config.cpp) uses typed JSON extraction (wrong types can throw),
  resets non-positive width/height to **512** and steps to **1**, and has no upper-dimension
  clamp. [`SDPlugin::initialize`](sd_plugin.cpp) overrides JSON `model_path` with its explicit
  argument; it does not retain JSON width/height/steps/seed/sampler/negative prompt as
  defaults for subsequent calls. A supplied `SDGenerationConfig` is the effective request.
  Initialization mutates the saved path before parsing and resets the sanitizer before
  generator initialization; there is no atomic configuration-publication contract.
- Direct initialization accepts whatever the injected generator accepts, including empty
  paths for the stub. [`createPlugin`](sd_plugin_registrar.cpp) skips initialization for
  absent/empty/non-string paths and ignores the initialization boolean; adapter initialization
  instead rejects those paths and catches parse/initialization exceptions. These are not
  equivalent readiness signals.
- `generateLocked` screens both prompts, validates output dimensions/control buffer/strength
  and non-empty-path LoRA scale, then calls `applyLoRA` and `generate`. It does **not** validate
  positive steps, finite CFG scale or a recognized sampler. The native
  [`SDCppGenerator`](../../include/stable_diffusion/sd_generator.h) forwards the negative prompt,
  steps, CFG scale and requested dimensions to `txt2img`; any negative seed becomes a
  clock-derived value (stub: zero). Unknown sampler names execute as `EULER_A`, while
  `GeneratedImage::sampler` echoes the supplied name.
- Native context construction fixes F32, automatic thread count and CPU-placement flags;
  no request device selector or effective-device result exists. `applyLoRA` uses path/scale
  changes to trigger context recreation, but `recreateContext` only validates the scale and
  passes the path as `lora_model_dir`; it makes no native call carrying that scale.
  Neither field-forwarding fixtures nor the adapter's fixed GPU capability flag prove
  effective device selection, LoRA scaling or successful model execution.

**Target:** make effective defaults/options explicit or reject unsupported settings at the
existing typed boundary; do not add another fallback. See [SD-FUNC-01](ROADMAP.md#sd-func-01).

#### Flow B — img2img input → native bytes → PNG result

- [`generateImg2ImgLocked`](sd_plugin.cpp) validates source/control buffers and chooses each
  target dimension from the request when positive, otherwise from the source. Thus inherited
  `512×512` defaults are not automatic source-size preservation. Buffer validation requires
  **at least** `width * height * 3`, not exact shape. `strength` is not checked for finiteness
  or `[0,1]`; `mask_rgb` is neither validated nor consumed.
- The native wrapper copies source and optional control bytes for synchronous `img2img`,
  forwarding negative prompt and strength but no mask. The stub returns source pixels and
  source dimensions unchanged; the strategy's default img2img delegates to text-to-image.
  Those existing behaviors must not be advertised as denoising/masking support.
- Both native paths copy `width * height * images[0].channel` bytes before plugin-side
  dimension validation, with no explicit native channel check. The plugin then treats the
  buffer as packed RGB: undersized data fails, trailing data is accepted, and four-channel
  data would not be converted to RGB before encoding.
- `encodeMinimalPng` emits 8-bit RGB PNG (IHDR/IDAT/IEND, stored deflate), using returned
  dimensions, not necessarily requested dimensions. The
  [`GeneratedImage`](../../include/plugins/image_generation_interface.h) contract has
  `png_data`, status and metadata, **no selectable format or MIME field**. A transport
  consumer must not infer JPEG/other formats or an existing HTTP content-type contract.

**Target:** explicit supported capabilities, validated source/strength/mask behavior and
channel-correct output at the existing generator/encoder seam; see
[SD-FUNC-02](ROADMAP.md#sd-func-02).

#### Flow C — ordered batch / result accounting → reload / shutdown

- [`generateBatch`](sd_plugin.cpp) holds one mutex for the whole loop and returns an ordered,
  fully materialized vector. Ordinary blocked/validation/`std::exception` generation failures
  are per-item and later items continue. Allocation/reserve/policy work outside the inner
  try and non-standard exceptions do not have a guaranteed per-item completion result.
  There is no batch-count, aggregate-output, prompt-size or step-work limit, deadline,
  cancellation token or bounded mutex wait in this contract.
- Successful PNG completion increments `generation_count`; policy rejection increments
  `blocked_count` only; other handled failures increment `error_count`. Plain integer counters
  persist across direct reinitialization. `getStatistics`, model/readiness getters and policy
  reads do not acquire the generation mutex; concurrent snapshots/lifecycle are not proven safe.
- Success identifies model **path**, requested sampler, actual seed and completion timestamp.
  Failure metadata is path-dependent; no result binds request ID, model/context generation,
  source-image identity, negative prompt or complete effective options. Prompt hash alone cannot
  distinguish two img2img requests with the same prompt and different source images. Context
  recreation for LoRA/ControlNet is not represented in result identity.
- Native reinitialization frees the old context first; on failure it restores saved configuration
  labels, **not the old live context**. By contrast, request-time context recreation constructs
  the replacement before freeing the previous context. Those different failure effects are not
  rollback equivalence. Adapter `shutdown` replaces its owned plugin with a fresh, uninitialized
  build-selected instance (not necessarily a stub); borrowed `getInstance`/`getSDPlugin` pointers
  become invalid and counters reset. No drain or concurrent pointer-lifetime protocol is present.

**Target:** direct `SDPlugin` + sanitizer + `ISDGenerator` composition, with the existing adapter
only at the host ownership boundary. Keep result identity and limits on these typed contracts;
no universal facade/result wrapper/locator. Track completion/accounting in
[SD-FUNC-03](ROADMAP.md#sd-func-03), publication/lifetime in
[SD-FUNC-04](ROADMAP.md#sd-func-04). Cancellation remains unsupported today; any later contract
must distinguish not-started work from completed/partially completed batch work.

---

## 5. Configuration (`SDConfig`)

| Field | Default | Constraint |
|---|---|---|
| `model_path` | `""` | path to model file |
| `width` | `512` | values below 1 reset to 512; request dimensions separately limited to 8192 |
| `height` | `512` | values below 1 reset to 512; request dimensions separately limited to 8192 |
| `steps` | `20` | JSON values below 1 reset to 1; per-request steps not validated |
| `cfg_scale` | `7.0` | classifier-free guidance |
| `sampler` | `"euler_a"` | sampler name |
| `seed` | `-1` | `-1` = random |
| `blocked_keywords_file` | `""` | path to keyword blocklist |
| `negative_prompt` | `""` | negative conditioning |
| `model_sha256` | `""` | optional expected digest; enforced only when the SHA-256 build gate is enabled |

---

## 6. Content Policy (`SDPromptSanitizer`)

- Keywords are stored lower-case; matching is case-insensitive.
- `isAllowed(prompt)` returns `false` if any keyword is found in the prompt.
- `sanitize(prompt)` removes all occurrences of blocked keywords.
- Loaded from file via `SDPromptSanitizer::fromFile(path)` (one keyword per line, `#` = comment).

---

## 7. PNG Encoding

v2.2.0 includes a real PNG encoder that writes IHDR + IDAT + IEND using stored-deflate
(zlib stream), CRC-32, and Adler-32 in `SDPlugin::encodeMinimalPng`.

---

## 8. Thread Safety

`SDPlugin` serialises `generate()`, `generateBatch()`, and `generateImg2Img()` with
`generate_mutex_`; `SDCppGenerator` also guards its API calls with `api_mutex_`.
An opt-in real-backend parallel-generation test exists in
`src/stable_diffusion/tests/test_sd_plugin_real_backend_e2e.cpp`; execution against a
configured model/runtime is not established by the presence of that test.
The counters are plain `uint64_t`, not atomics; the public header's atomic-update wording
does not establish synchronized reads. Initialization and adapter destruction/replacement
are outside this generation lock.

## 9. Request Validation Gates

- positive dimensions only, max dimension `8192`
- overflow-safe RGB shape validation (`width * height * 3`)
- ControlNet image shape validation and `control_strength ∈ [0,1]`
- LoRA scale validation (`>0`, finite)

---

## 10. Testing Strategy

| Suite | Source | Cases / condition |
|---|---|---|
| Focused plugin tests | `src/stable_diffusion/tests/test_sd_plugin.cpp` | 62; CMake registration requires OpenSSL |
| Registrar tests | `src/stable_diffusion/tests/test_sd_plugin_registrar.cpp` | 12; CMake registration requires OpenSSL |
| Real-backend E2E | `src/stable_diffusion/tests/test_sd_plugin_real_backend_e2e.cpp` | 2; additionally requires the feature option, OpenSSL, and linked library |
| Modular focused tests | `tests/stable_diffusion/test_*.cpp` | 5 CTest targets discovered from the module CMake file; the high-cardinality test uses simulations, not `SDPlugin` |

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| stable-diffusion.cpp | optional external library | Linked into `stable_diffusion_plugin` when enabled and found |

### Downstream Integration
| Consumer | Evidence | Notes |
|----------|----------|-------|
| PluginManager | `SDPluginAdapter` / `SDPluginRegistrar` | Adapter implements `IThemisPlugin` and provides registration helpers |
| server | TODO | Only generic image-generation plugin-type handling was found; direct Stable Diffusion registration/API use is unconfirmed |

## Integration Points

### Potential Server Integration (unverified)
The plugin exposes `IImageGenerationBackend` and a `PluginManager` adapter. The scoped source
does not establish a direct Stable Diffusion server registration or request path.
**TODO:** verify server integration before documenting a server-facing contract.

### Actual build, loader and test boundary

[`plugins/CMakeLists.txt`](../../plugins/CMakeLists.txt) conditionally adds the module;
the module [CMake file](CMakeLists.txt) builds a **STATIC** library and configures a manifest.
Its native option defaults OFF; ON with no found library warns and retains stub compilation.
Finding a library adds a link and macro but no explicit native-header include directory or
ABI/version probe in this file. The generic
[`PluginManager`](../plugins/plugin_manager.cpp) loader resolves `createPlugin` returning
`IThemisPlugin*`; the module's conditional exports are `themis_imggen_create/destroy` returning
`IImageGenerationBackend*`. These are different contracts, not proof of a loadable manager plugin.
The registrar only enables generic directory monitoring; it does not install its reload callback
or publish a generation route. The scoped server match is only the image-generation type mapping.

[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) registers focused/registrar tests with
OpenSSL and a separate native E2E target gated on the feature and found library. The E2E target
sets the native macro, but its local definitions do not set `THEMIS_SD_ENABLE_SHA256`; linking
OpenSSL alone is not proof its named digest gate is exercised. Its
[source](tests/test_sd_plugin_real_backend_e2e.cpp) requires `THEMIS_SD_E2E_MODEL_PATH`,
checks PNG signatures/positive dimensions and runs concurrent callers; it does not establish
full PNG decode, option parity, model-generation identity, cancellation, reload or resource bounds.
Its non-void `requireEnv` uses `GTEST_SKIP()`; build compatibility of that helper is unverified.
The [modular tests](../../tests/stable_diffusion/CMakeLists.txt) compile module sources directly
and optionally link the static target; fixtures and simulation are not native/host acceptance.
No configured build, ABI compatibility, deployed route, real-model run or benchmark is claimed.
Resolve these boundaries in [SD-FUNC-04](ROADMAP.md#sd-func-04) before native qualification.

### Critical Integration: stable-diffusion.cpp Plugin Binding
**Files:** `src/stable_diffusion/` ↔ stable-diffusion.cpp (external)
**Contract:** Model and ControlNet weights are loaded at initialisation; LoRA adapters are applied per-request within validated scale bounds.
**Thread Safety:** `SDCppGenerator` serializes access to its context. The downstream
library's broader runtime/threading guarantees are not established here.
**TODO:** `include/stable_diffusion/sd_plugin.h` still describes real `SDCppGenerator`
img2img denoising as future work, while the current `sd_generator.h` implementation
provides an img2img override.
