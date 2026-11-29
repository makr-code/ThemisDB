---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-11-23"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Embedding and Retrieval Notes

AI provenance note: Exact model backend not verifiable from final document text alone.

This document covers the embedding path and the runtime assumptions around semantic vector generation in the LLM module. The concrete implementation is in:

- `include/llm/embedded_llm.h`
- `src/llm/embedded_llm.cpp`
- `src/llm/lora_router.cpp`
- `src/llm/llm_prefix_cache.cpp` and related cache code

## Public embedding interface

`EmbeddedLLM` exposes the relevant embedding APIs in `include/llm/embedded_llm.h`:

- `embed(const std::string& text)`
- `embedBatch(const std::vector<std::string>& texts)`
- `setEmbedFn()` for externally injected embedding implementations

The interface requires a real model-backed or explicitly injected embedding
implementation. It never substitutes a deterministic or hash-based vector for
missing or failed model output.

## Runtime behavior

For non-empty text, the runtime calls the configured embedding callback or
loaded model. Returned vectors must be non-empty, finite, and non-zero; valid
vectors are L2-normalized before return. Empty text returns an empty vector
without backend work. Backend exceptions and invalid outputs propagate to the
caller, and failed results are not cached.

The model-backed cache is protected by `cache_mutex_`. A cache hit is valid
only for the lifetime of the configured model instance; changing model identity
requires a new instance or an explicit cache clear.

`LlamaWrapper` extracts the final output token's hidden state for decoder
models. The earlier first-output extraction could return a text-independent
BOS representation. Rebuild indexes containing such vectors; do not mix them
with vectors produced by the corrected extraction. This representation alone
does not establish that a generative model is suitable for semantic retrieval.
The llama.cpp plugin also rejects missing backends and empty, zero, or
non-finite output, and propagates backend exceptions instead of returning a
zero-vector placeholder. Injected plugin callbacks retain their own scaling.
The identified llama.cpp API binds the output to the SHA-256 captured for the
loaded model and the `llama-final-token-l2-v1` extraction algorithm while
holding the model lock. Keep model files immutable while loaded. Store the
returned identity and dimension with the index and rebuild it when either
changes; the raw vector index does not enforce this invariant.

## Relationship to routing and adapters

`src/llm/lora_router.cpp` shows that embedding results are also used as a decision signal for adapter routing. The router computes candidate adapters using a semantic similarity model and a configurable similarity threshold. This means embedding quality is part of request classification and adapter selection, not just isolated vector generation.

The expected behavior is:

- use model embeddings to produce similarity scores
- reject the request when the embedding path is unavailable or returns invalid data
- avoid silently picking an arbitrary adapter without a reasoned decision

## Operational constraints

The embedding subsystem has several practical constraints encoded by the code:

- a model may be missing, partially loaded, or degraded
- embedding generation is concurrency-sensitive and uses `cache_mutex_`
- adapter routing depends on score quality and thresholding, so poor-quality embeddings can drive incorrect route selection

These constraints are exactly why the module keeps the embedding contract narrow and explicit.

## Failure modes and expected behavior

The runtime should treat the following as operationally relevant outcomes:

- no model loaded: embedding fails with an explicit backend error
- custom embed function failure: propagated without a synthetic fallback
- empty, zero, or non-finite backend output: rejected and not cached
- cache contention: serialized under mutex to avoid undefined behavior
- routing ambiguity: no silent default; the decision should be traceable to a route or fallback policy

## Conclusion

The LLM module treats embedding as a model capability. If no valid model-backed
result is available, callers receive an error rather than a success-shaped
placeholder that could contaminate vector indexes.
