---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_Sources: "src/llama_cpp/llama_cpp_plugin.cpp; src/llm/llama_wrapper.cpp; include/llm/llama_wrapper.h; include/llm/llm_plugin_interface.h"
Related_Milestone: "DOC-WEEKLY-2026-44"
---

# llama_cpp Embedding Path

This is the implementation and evaluation guide for maintainers using `LlamaCppPlugin::embed()`. It distinguishes wrapper output from injected callbacks; it reports no embedding-quality result.

> Exact model backend not verifiable from final document text alone.

## Actual method and outputs

When the plugin's loaded state is false, `embed(text)` throws `std::runtime_error`. With `THEMIS_LLM_ENABLED` and a non-null wrapper, it calls `LlamaWrapper::embed(text)`. The wrapper checks the model and context, tokenizes the input, evaluates a llama batch with `llama_decode`, reads the final output with `llama_get_embeddings_ith`, uses `llama_model_n_embd` for the dimension, and L2-normalizes a valid vector. Wrapper exceptions propagate through the plugin.

Only when no wrapper is present does the plugin call an injected `EmbedFn`; absent both it throws. It rejects empty, all-zero, and non-finite results from either backend with `std::runtime_error`. Callback exceptions propagate. There is no callback retry after wrapper failure and no zero-vector fallback. The plugin does not validate callback vector dimension or normalize it.

`LlamaWrapper::Config::enable_embeddings` defaults to false in [`../../include/llm/llama_wrapper.h`](../../include/llm/llama_wrapper.h); the plugin does not set that config member when constructing the wrapper. The wrapper's embedding path temporarily enables embeddings on the context and restores the configured setting afterward. Verify the actual model and context rather than assuming `supports_embeddings` means the path is operational. See [`llama_cpp_plugin.cpp`](llama_cpp_plugin.cpp) and [`llama_wrapper.cpp`](../llm/llama_wrapper.cpp).

## Evaluation and reproducibility

No embedding model, vector dimension, accuracy score or benchmark result is claimed here. For a real-backend evaluation:

1. Record build flags, model artifact checksum/identity, model metadata, embedding configuration and deployment hardware.
2. Run a fixed, versioned set of input texts; record whether each result is real or injected and record failures separately. Current `embed()` does not expose a backend-origin flag, so arrange an external diagnostic or test harness that can distinguish the path.
3. Check nonempty output, consistent dimension, finite values, and L2 norm; verify zero-vector inputs from a test callback are rejected.
4. Measure latency and throughput under a fixed workload; report repeated-run distributions and warm/cold conditions.
5. For semantic utility, evaluate a documented labeled retrieval dataset with a selected metric such as Recall@k or MRR. Include corpus construction and query splits; do not infer quality from vector shape or normalization.

The module focused test suite is linked from [`RESEARCH.md`](RESEARCH.md). The llama_cpp soak test is simulation-only, and its operation-rate assertion is not embedding throughput evidence. The repository performance target mapping is in [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md); confirm that the mapped benchmark really exercises the plugin and active model before using it.

## Failure and edge cases

- A not-loaded plugin or a loaded plugin without a wrapper or callback throws.
- Empty, all-zero and non-finite backend vectors throw; wrapper and callback
  exceptions propagate without fallback.
- A callback returning a dimension different from previously indexed vectors is accepted unchanged and may cause downstream vector-store incompatibility.
- `getCapabilities().supports_embeddings` is static, including configurations without a usable backend.

The [focused tests](tests/test_llama_cpp_plugin.cpp) cover unloaded and
missing-backend failures, injected invalid vectors, and callback exceptions in
stub mode; they do not prove real-model embedding quality or wrapper failure
handling in a deployed build.

## Related module documents

[`RESEARCH.md`](RESEARCH.md) · [`MODELING.md`](MODELING.md) · [`IMPLEMENTATION.md`](IMPLEMENTATION.md) · [`API.md`](API.md) · [`MODULE_GUIDE.md`](MODULE_GUIDE.md) · [`RUNBOOK.md`](RUNBOOK.md) · [`OPERATIONS.md`](OPERATIONS.md) · [`TRUST.md`](TRUST.md)

Also see [`README.md`](README.md), [`ARCHITECTURE.md`](ARCHITECTURE.md), [`ROADMAP.md`](ROADMAP.md), [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md), [`SECURITY.md`](SECURITY.md), and [`../../include/llama_cpp/README.md`](../../include/llama_cpp/README.md).
