---
Author: "ThemisDB Team"
Created: "2026-01-26"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

<!-- Status: current | validated: 2026-12-15 | Source: src/llm/multi_lora_manager.cpp, src/llm/llama_wrapper.cpp (pinned llama.cpp submodule), tests/llm/test_lora_adapters.cpp, tests/llm/test_lora_hot_loading.cpp -->
<!-- Links: README.md · ARCHITECTURE.md · SECURITY.md · AUDIT.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

# LoRA Adapter Implementation for ThemisDB

> **Scope:** LoRA serving against the API exposed by the pinned llama.cpp root submodule (`MultiLoRAManager`,
> `LlamaWrapper`) and the adapter GGUF metadata contract (`include/llm/llama_lora_adapter.h`).
> For GGUF model loading see [GGUF_LOADER_README.md](GGUF_LOADER_README.md).
> For the LoRA training framework see `src/llm/lora_framework/`.

## Overview

LoRA/AdaLoRA adapters are distributed **independently of the base model** and loaded
**dynamically at runtime** as standalone GGUF adapter files. They are never merged into the
base-model weights. AdaLoRA adapters are exported as an equivalent plain-LoRA GGUF.

## llama.cpp API used

`MultiLoRAManager` and `LlamaWrapper` call the public functions from `<llama.h>` directly:

```cpp
llama_adapter_lora* llama_adapter_lora_init(llama_model* model, const char* path_lora);
int32_t llama_set_adapters_lora(
    llama_context* ctx,
    llama_adapter_lora** adapters,
    size_t n_adapters,
    float* scales);
```

`llama_set_adapters_lora()` replaces the complete active adapter set on a context. The manager
rebuilds that set when adding or removing an adapter, preserving other tracked bindings.
Adapter handles remain owned by the associated `llama_model`; the manager does not manually
free them and drops its references when unloading or invalidating a model binding.

## Ownership and lifecycle

| Step | Call | Notes |
|------|------|-------|
| Register | `MultiLoRAManager::loadLoRA(id, path, base_model_id, scale)` | Path must be inside the trusted adapter directory; the GGUF KV metadata is read and exposed as `LoRAInfo::metadata["gguf"]`. |
| Hot-load | `initializeLoRAWithModel(id, model, BaseModelIdentity)` | Verifies GGUF KV (see below), then `llama_adapter_lora_init`. Idempotent per (adapter, model instance); handles of the same file on the same model instance are reused. |
| Apply per request | `applyLoRA(id, ctx)` | Rebuilds the full active set with `llama_set_adapters_lora`; existing tracked adapters remain active. |
| Detach | `removeLoRA(id, ctx)` | Rebuilds the set without the selected adapter; a rejected update is returned as failure. |
| Unload | `unloadLoRA(id)` | Detaches from all contexts it was applied to and drops the handle reference. Memory is freed with the model. |
| Model reload | `invalidateModelBindings(model or nullptr)` | Called by `LlamaWrapper::unloadModel()`. Handles bound to a previous model instance (detected via `BaseModelIdentity::generation`) are re-initialised on next use. |

`LlamaWrapper::generate()` binds the requested adapter per request with an RAII guard
(`ScopedRequestLoRA`), both in regular and speculative decoding:

- **Fail-closed:** an unknown adapter, a failed hot-load (incompatible/invalid GGUF) or a failed
  apply returns `InferenceResponse{success=false, error_message=...}`; the request is never
  served by the bare base model. `lora_used` is only set when the adapter was applied.
- After the request (also on exceptions) the adapter is detached, so the next request on the
  same context does not inherit it.
- The response cache key is `prompt|model_id|lora=<id>@<scale>` (or `|lora=<none>`).
  `AsyncInferenceEngine` and `InferenceEngineEnhanced` use adapter-qualified keys as well;
  `InferenceEngineEnhanced` rejects requests that name an unregistered adapter.

The manager is reachable for server wiring via `LlamaWrapper::loraManager()` /
`EmbeddedLLM::loraManager()` (non-owning; valid for the lifetime of the wrapper), e.g. to
install `MultiLoRAManager::setAdapterMetadataVerifier()`.

## Adapter GGUF metadata contract

All adapter/training metadata lives in the GGUF KV store. Before `llama_adapter_lora_init`
the manager reads it with the ggml `gguf.h` API (`gguf_init_from_file` with `no_alloc=true`,
RAII-freed) and enforces:

| Key | Rule |
|-----|------|
| `adapter.type` | must be `"lora"` |
| `general.architecture` | required; must equal the loaded model's `general.architecture` |
| `themis.base_model.gguf` | when present and the base-model file name is known: must match |
| `themis.base_model.sha256` | when present and the base-model sha256 is configured: must match (case-insensitive) |
| `themis.base_model.name` | mismatch is logged only |
| (optional) | `setAdapterMetadataVerifier()` callback, e.g. provenance signature check |

`general.*`, `adapter.*` and `themis.*` keys are exposed as JSON in `LoRAInfo::metadata["gguf"]`.

## Export / import (distribution between shards)

- `exportLoRA(id)` returns the exact bytes of the registered standalone adapter GGUF (checked
  for the `GGUF` magic and size ≤ 2 × `max_lora_vram_mb`). No base-model weights, no merging.
- `importLoRA(id, bytes, base_model_id)` validates the payload (size, magic, parseable GGUF,
  `adapter.type == "lora"`, architecture present), writes it atomically to
  `<lora_base_dir>/imported/<id>/<themis.adapter.version|unversioned>/adapter.gguf` and
  registers it for dynamic loading. Requires `Config::lora_base_dir`; existing ids are rejected.
- The safetensors distribution package (`adapter_model.safetensors` + `__metadata__`) is
  validated and converted to GGUF by the training/orchestration layer before registration.

## Retired compatibility shim

`src/llm/llama_lora_adapter.cpp`, its old C-style symbol surface, and the
`themis_lora_inject_api_functions()` test hook have been removed. There is no
production fallback through legacy symbols and no migration injection point.
Serving calls the pinned llama.cpp adapter functions directly through
`MultiLoRAManager`.

This is a migration note only. Current behavior and test coverage are defined by
`multi_lora_manager.cpp`, `llama_wrapper.cpp`, and the retained LoRA manager and
integration tests; historical references in `ai_working/` are evidence, not the
active contract.

## Supported Adapter File Formats

| Format | Role | Notes |
|--------|------|-------|
| LoRA adapter GGUF (`general.type=adapter`, `adapter.type=lora`) | Serving | Only format passed to `llama_adapter_lora_init`; metadata contract above |
| SafeTensors (`adapter_model.safetensors` + `adapter_config.json`) | Distribution | Validated and converted to GGUF before registration; never loaded by llama.cpp directly |
| Pickle checkpoints (`.bin`, `.pt`, `.pkl`, `.ckpt`) | — | Rejected (code-execution risk) |

Path validation (trusted-directory enforcement) applies to **all** formats.

## Security & Path Validation

> **AUDIT.md F1-1 / F1-2 / F2-1:** LoRA adapter paths are validated against the configured trusted
> adapter directory (`MultiLoRAManager::isLoRAPathTrusted`) before any file I/O; imported adapters
> are written under `<lora_base_dir>/imported/`. The GGUF KV metadata is verified against the
> loaded base model before `llama_adapter_lora_init`. See [SECURITY.md](SECURITY.md) and
> [AUDIT.md](AUDIT.md) for the full threat model.

## Failure Modes

| Condition | Result | Log level |
|-----------|--------|-----------|
| Adapter id unknown in the request | `success=false`, `"Unknown LoRA adapter '<id>'"` | `ERROR` |
| GGUF unreadable / `adapter.type != lora` / architecture or base-model mismatch | `initializeLoRAWithModel` → `false`; request `success=false` | `ERROR` |
| `llama_adapter_lora_init` returns null | `initializeLoRAWithModel` → `false`; request `success=false` | `ERROR` |
| `llama_set_adapters_lora` non-zero | `applyLoRA`/`removeLoRA` → `false`; request `success=false` | `ERROR` |
| Export: file missing / not GGUF / too large | empty byte vector | `ERROR` |
| Import: invalid id, payload or missing `lora_base_dir` | `false` | `ERROR` |

## Compatibility

### llama.cpp Versions

- **Pinned**: the root llama.cpp submodule gitlink; see `cmake/README.md` and
  `cmake/LlamaCppSubmodule.cmake`. The serving path uses the public adapter-set API exposed by
  that pin; changing the pin requires compiling and validating the model and LoRA call sites.

### ThemisDB Integration

- **MultiLoRAManager**: Full integration with vLLM-style multi-LoRA support
- **LlamaWrapper**: Compatible with lazy model loading

## Performance

### Zero-Copy Design

- Direct pointer passing to llama.cpp
- No intermediate copies of adapter weights
- Minimal overhead (<1ms for adapter application)

### Memory Efficiency

- Adapters loaded once and shared across contexts
- LRU cache for frequently used adapters
- Memory tracking and automatic eviction

## Logging

The implementation provides detailed logging at multiple levels:

```
INFO:  Adapter registration, binding and lifecycle status
DEBUG: Detailed function call traces and parameter values
WARN:  Non-critical lifecycle and compatibility issues
ERROR: Critical failures with recovery instructions
```

## Error Codes

| Return Value | Meaning |
|--------------|---------|
| 0 | Success |
| -1 | General error (see logs) |
| Non-zero | llama.cpp specific error code |

## Security Considerations

1. **Path Validation**: Adapter paths must be validated against the trusted directory before loading (see AUDIT.md F1-1/F1-2/F2-1); see **Security & Path Validation** section above
2. **Null Checks**: All pointers checked before dereferencing
3. **Error Propagation**: Errors from llama.cpp properly propagated
4. **Memory Safety**: No manual memory management of adapter data
5. **Integrity Verification**: `lora_security_validator.cpp` enforces SHA-256 manifest check before any adapter is registered in `AdapterRegistry`

## Implemented Enhancements (since v1.3.1)

1. **Adapter Verification**: ✅ Implemented in `lora_security_validator.cpp` (SHA-256 + trusted manifest)
2. **Hot-Reloading**: ✅ Implemented via `AdapterRegistry::hotLoad()` (`src/llm/adapter_registry.cpp`, `include/llm/adapter_registry.h`)
3. **Multi-Adapter Composition**: ✅ Implemented in `multi_lora_manager.cpp` (vLLM-style multi-LoRA support)
4. **Quantized adapter format (GGUF-ST)**: ✅ Partial — quantized base models are fully supported via `model_quantization_pipeline.cpp`; GGUF-ST adapter weights (LoRA deltas) are loaded by `GGUFSTAdapter` (`include/llm/gguf_st_adapter.h`); raw quantized-weight LoRA training is not yet implemented (Target: Q3 2026, see [FUTURE_ENHANCEMENTS.md](FUTURE_ENHANCEMENTS.md))
5. **Direct production API coverage**: ✅ Retained manager and integration tests exercise registration, binding, apply/remove behavior, lifecycle and metadata validation without the removed injection shim.

## Retained tests

Current LoRA behavior is covered by:

- [`tests/llm/test_lora_adapters.cpp`](../../tests/llm/test_lora_adapters.cpp)
- [`tests/llm/test_lora_hot_loading.cpp`](../../tests/llm/test_lora_hot_loading.cpp)
- [`tests/llm/test_lora_adapter_application.cpp`](../../tests/llm/test_lora_adapter_application.cpp)
- [`tests/llm/test_lora_auto_binding.cpp`](../../tests/llm/test_lora_auto_binding.cpp)
- [`tests/llm/test_gpu_lora_integration.cpp`](../../tests/llm/test_gpu_lora_integration.cpp)

## Related Components

| Component | Role |
|-----------|------|
| `multi_lora_manager.cpp` | Production owner of native `llama_adapter_lora_init` / `llama_set_adapters_lora` binding and lifecycle |
| `llama_wrapper.cpp` | llama.cpp context/model lifecycle management |
| `adapter_registry.cpp` | Runtime hot-load registry with trusted-path enforcement |
| `lora_security_validator.cpp` | SHA-256 integrity verification before adapter registration |
| `lora_framework/` | LoRA training and GGUF/safetensors storage infrastructure |
| `include/llm/gguf_st_adapter.h` | GGUF-ST format loader for adapter weights |

## Core LLM Documentation

| Document | Description |
|----------|-------------|
| [README.md](README.md) | Module overview, configuration surfaces (AdapterRegistry knobs) |
| [ARCHITECTURE.md](ARCHITECTURE.md) | Component diagrams, LoRA hot-load flow |
| [SECURITY.md](SECURITY.md) | Threat model, LoRA trust model, path-injection mitigations |
| [AUDIT.md](AUDIT.md) | S0/S1/S2 findings (F1-1, F1-2, F2-1 — LoRA path validation) |
| [ROADMAP.md](ROADMAP.md) | LoRA hot-loading status (`[x]`, Issue #1929, #1935) |
| [FUTURE_ENHANCEMENTS.md](FUTURE_ENHANCEMENTS.md) | `LoraSecurityValidator` cert-store integration, quantized adapter format backlog |
| [GGUF_LOADER_README.md](GGUF_LOADER_README.md) | GGUF model file loading |

## External References

- [llama.cpp LoRA Documentation](https://github.com/ggerganov/llama.cpp)
- [ThemisDB LoRA Integration Guide](../../docs/en/llm/LLM_LORA_LLAMACPP_INTEGRATION.md)
- [LoRA Adapter Application Guide](../../docs/en/lora/LORA_ADAPTER_APPLICATION_GUIDE.md)
- [GGUF-ST Format](../../docs/llm_orchestration/GGUF_SUPPORT.md)

## Changelog

### v1.4.1 (2026-11-26)
- Serving aligned with the pinned llama.cpp model load/free/context and LoRA adapter-set APIs.
- Per-context adapter replacement preserves other tracked adapters and fails when the native
  adapter-set update is rejected.

### v1.4.0 (2026-11-10)
- Initial serving migration to model-owned dynamically loaded LoRA adapters.
- GGUF KV verification before hot-load; metadata exposed on `LoRAInfo`.
- Fail-closed per-request binding with detach after each request; adapter-qualified response-cache keys.
- `exportLoRA`/`importLoRA` transfer the standalone adapter GGUF.
- `LlamaWrapper::loraManager()` / `EmbeddedLLM::loraManager()` accessors.

### v1.3.1–v1.3.3 (historical, retired)
- These releases used a now-deleted compatibility shim, including dynamically
  detected C symbols and a temporary test-injection hook.
- The shim and shim-specific tests were retired; their symbols, source file and
  injection path are not part of the active API or production lifecycle.
- F1-1 / F1-2 / F2-1 path validation remains enforced by the active manager and
  registry, not by a legacy shim.

### v1.3.0
- Stub implementation returning -1
- Prevented real LoRA functionality

## Review / Audit Trail

| Date | Reviewer | Scope | Result |
|------|----------|-------|--------|
| 2026-04-21 | Copilot | `llama_lora_adapter.cpp` path injection (F1-1, F1-2, F2-1) | Fixed — trusted-directory enforcement at `AdapterRegistry` / call site |
| 2026-05-06 | Copilot | Historical shim test-injection API | Retired with the shim; not retained as an active test hook |
| 2026-05-13 | Copilot | Historical shim documentation sync | Superseded by the direct pinned llama.cpp API documentation |
| 2026-12-07 | Copilot | Remove legacy LoRA shim and shim-specific tests | Completed; retained tests now exercise `MultiLoRAManager` directly |

## Issue Scope Traceability

- Wave B tracking issue: `https://github.com/makr-code/ThemisDB/issues/5039`
- dependent Wave A issue: `https://github.com/makr-code/ThemisDB/issues/5038`
- follow-on Wave C issue: `https://github.com/makr-code/ThemisDB/issues/5040`
