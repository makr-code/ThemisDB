# LLM Stub/Fallback Audit Plan

Scope: `gpu_tensor.cpp`, `llama_lora_adapter.cpp`, and `llm_plugin_manager.cpp`.

## Evidence

- CUDA FP16/BF16 conversion kernels already exist and are linked for CUDA builds.
- `MultiLoRAManager` uses the pinned `llama_adapter_lora_init` and
  `llama_set_adapters_lora` API directly; the old dynamic LoRA shim has no
  callers and targets symbols absent from the pinned API.
- `createLlamaWrapper()` already has a real `LlamaWrapper` production path and
  fail-closed handling for unavailable LLM support or missing model paths.

## Changes

1. Replace GPU dtype callback/host round-trip behavior with direct CUDA kernel
   dispatch; fail closed for enabled backends without a native conversion path.
2. Remove the obsolete dynamic LoRA shim.
3. Retain the plugin-manager test-only stub gate unchanged; it does not
   participate in the production dtype gap and the non-stub path already fails
   closed on missing feature configuration or model paths.
4. Add focused tests for CPU dtype precision.
5. Append evidence to LLM `ROADMAP`, `ARCHITECTURE`, `README`, `API`, and
   `OPERATIONS` without replacing concurrent edits.

## Acceptance criteria

- No dtype callback injection or CPU fallback for enabled GPU conversion paths.
- No old LoRA compatibility shim remains in the source tree.
- Production plugin registration behavior and its existing
  `THEMIS_LLAMA_CPP_STUB_MODE` test gate remain unchanged.
- Focused tests and the smallest affected LLM build target pass.
