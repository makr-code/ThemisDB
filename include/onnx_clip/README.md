---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-10-31"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "ThemisDB documentation orchestration assistant"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "api-contract"
Canonical_Sources:
  - "src/onnx_clip/onnx_clip_plugin.h"
  - "src/onnx_clip/onnx_clip_plugin.cpp"
  - "src/onnx_clip/CMakeLists.txt"
  - "tests/onnx_clip/CMakeLists.txt"
Related_Issue: "#7365"
---

Exact model backend not verifiable from final document text alone.

# onnx_clip module documentation

<!-- Links: ../../src/onnx_clip/README.md · ../../src/onnx_clip/ROADMAP.md · ../../src/onnx_clip/FUTURE_ENHANCEMENTS.md -->

This directory contains documentation only; it has no ONNX CLIP C++ header.
The plugin declaration is source-local at
[`src/onnx_clip/onnx_clip_plugin.h`](../../src/onnx_clip/onnx_clip_plugin.h), which
in-tree targets include as `onnx_clip/onnx_clip_plugin.h` when the repository
`src/` directory is on the include path. It declares
`themis::plugins::image::ONNXClipPlugin`, not a type in `themis::onnx_clip`.

## In-tree Entry Point

| Header / Entry Point | Purpose |
|---|---|
| `onnx_clip/onnx_clip_plugin.h` | `ONNXClipPlugin` implementation of `IImageAnalysisBackend` for deterministic image and text embeddings, batching, health/status, and optional model hash validation |
| `THEMIS_IMAGE_PLUGIN(themis::plugins::image::ONNXClipPlugin)` | Dynamic plugin export; disabled in test targets that compile the source directly |

## Source-local API Surface

- Lifecycle: `ONNXClipPlugin()`, `initialize(config, backend)`, `shutdown()`, `isReady()`
- Capability / metadata: `getInfo()`, `getBackend()`, `healthCheck()`, `getStatistics()`, `warmup()`
- Embedding APIs: `generateEmbedding(image_data, metadata)`, `generateEmbeddingBatch(images)`, `generateTextEmbedding(text)`
- Integrity fallback hook: `setModelHashFn(fn)` for non-OpenSSL builds that still need SHA-256 verification

## Runtime Configuration Keys

The `PluginConfig` consumed by `initialize()` currently reads:

| Key | Type | Default | Behavior |
|---|---|---|---|
| `model.name` | string | `clip-vit-base-patch32` | Model label reported in results/statistics |
| `model.embedding_dim` | integer | `512` | Embedding dimension; present values must be in the inclusive range 1–16384 |
| `max_batch_size` | integer | `16` | Upper bound for sub-batch splitting; present values must be in the inclusive range 1–4096 |
| `model.path` | string | empty | Optional model file path used for integrity verification |
| `model.expected_sha256` | string | empty | If set together with `model.path`, `initialize()` verifies the file hash and fails on mismatch |
| `enable_mmap_loading` | boolean | `false` | Top-level option to attempt a read-only mapping; mapped bytes are not used for inference |
| `limits.max_image_bytes` | integer | `67108864` | Per-image payload bound; valid range 1–67108864 |
| `limits.max_text_bytes` | integer | `1048576` | Per-text payload bound; valid range 1–1048576 |
| `limits.max_batch_items` | integer | `65536` | Total batch-item bound; valid range 1–65536 |

## Runtime Behavior, Errors, and Limits

- `BackendType::AUTO` resolves to `CPU` in the current portable implementation.
- Initialization accepts only CPU/AUTO; other backend enum values reject.
  Reload accepts only the `cpu` and `auto` configuration strings.
- `generateEmbeddingBatch()` preserves input order and processes items in sub-batches up to `max_batch_size`; it does not issue a single native batched ONNX call yet.
- Empty image payloads return `EmbeddingResult{success=false, error_message="Image data is empty"}`.
- Empty text input returns `EmbeddingResult{success=false, error_message="Text input is empty"}`.
- Calling embedding APIs before `initialize()` returns `success=false` results and increments error counters.
- Statistics include readiness, backend, model name, `max_batch_size`, totals for image/text/batch calls, and Prometheus-style counters.
- A configured expected digest fails closed when OpenSSL is unavailable unless
  `setModelHashFn()` has installed a usable verifier.

## Usage

```cpp
#include "onnx_clip/onnx_clip_plugin.h"
#include <nlohmann/json.hpp>

using namespace themis::plugins::image;

ONNXClipPlugin plugin;
nlohmann::json settings = {
    {"model", {
        {"name", "clip-vit-large-patch14"},
        {"embedding_dim", 768}
    }},
    {"max_batch_size", 8}
};

PluginConfig config(settings);
plugin.initialize(config, BackendType::CPU);

auto image_result = plugin.generateEmbedding(std::vector<uint8_t>{1, 2, 3, 4});
auto text_result = plugin.generateTextEmbedding("a photo of a lighthouse");
auto stats = plugin.getStatistics();
```

## Installation

This module ships with ThemisDB. For in-tree targets, make sure the repository `include/`
and `src/` directories are available on the include path for the current target.

```cmake
target_include_directories(your_target PRIVATE
    ${THEMISDB_INCLUDE_DIR}
    ${THEMISDB_SOURCE_DIR}/src
)
```

## Troubleshooting

- **A non-CPU backend was requested**: initialization or reload rejects the request and leaves the last published state unchanged.
- **`generateEmbeddingBatch()` is slower than expected for large batches**: the module currently sub-splits into sequential batches; see `FUTURE_ENHANCEMENTS.md` for the native-batch follow-up.
- **Integrity verification fails in local builds**: set `model.path` and `model.expected_sha256`, then ensure OpenSSL is available or register `setModelHashFn()` before initializing a non-OpenSSL build.

## See Also

- [`../../src/onnx_clip/README.md`](../../src/onnx_clip/README.md) — implementation overview
- [`../../src/onnx_clip/ARCHITECTURE.md`](../../src/onnx_clip/ARCHITECTURE.md) — architecture and data flow
- [`../../src/onnx_clip/ROADMAP.md`](../../src/onnx_clip/ROADMAP.md) — delivery status and phased roadmap
- [`../../src/onnx_clip/FUTURE_ENHANCEMENTS.md`](../../src/onnx_clip/FUTURE_ENHANCEMENTS.md) — open enhancement work
- [`../../src/onnx_clip/SECURITY.md`](../../src/onnx_clip/SECURITY.md) — module security notes
- [`../../src/onnx_clip/PERFORMANCE_EXPECTATIONS.md`](../../src/onnx_clip/PERFORMANCE_EXPECTATIONS.md) — performance evidence boundary; no validated module results
- [`../../docs/en/onnx_clip/index.md`](../../docs/en/onnx_clip/index.md) — English secondary overview
- [`../../docs/de/onnx_clip/index.md`](../../docs/de/onnx_clip/index.md) — Deutsche Sekundärübersicht
