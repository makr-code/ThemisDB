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

# ONNX CLIP API

Exact model backend not verifiable from final document text alone.

## Interface

`themis::plugins::image::ONNXClipPlugin` is declared in
[`onnx_clip_plugin.h`](./onnx_clip_plugin.h). It implements
[`IImageAnalysisBackend`](../../include/plugins/image_analysis_interface.h).
The source header is currently in `src/onnx_clip/`; in-tree consumers need the
repository `src/` include directory as well as `include/`.

| Method | Contract |
|---|---|
| `getInfo() const` | Returns plugin identity and the actual CPU/AUTO capability list. The description and model identity identify this build as a degraded deterministic reference backend. |
| `initialize(config, backend)` | Stages and validates a replacement state before publishing it. Returns false on invalid types/ranges, unsupported backends, incomplete integrity configuration, unavailable digest verification, or a requested mmap failure. `AUTO` selects CPU. |
| `shutdown()` | Marks the current implementation not ready and releases any mapping it owns. |
| `isReady() const` | Returns the current implementation's ready flag. |
| `getBackend() const` | Returns the stored backend enum, not a provider health/probe result. |
| `generateEmbedding(bytes, metadata)` | Generates one normalized reference vector from non-empty bytes and selected metadata fields. |
| `generateEmbeddingBatch(images)` | Returns one result per item in order, processed sequentially in configured chunks. |
| `generateTextEmbedding(text)` | Generates one normalized reference vector from non-empty text. |
| `healthCheck() const` | True when ready and configured dimension is positive; does not validate an ONNX model or provider. |
| `getStatistics() const` | Returns local JSON counters and average integer-millisecond latency; no exporter is created by this API. |
| `warmup()` | If ready, computes one deterministic embedding from a fixed four-byte payload. It does not load a model or compile provider kernels. |
| `reloadModel(config)` | Validates digest inputs and publishes a replacement state, then waits up to 30 seconds for old-snapshot requests. See timeout semantics below. |
| `setModelHashFn(fn)` | Installs the process-wide digest callback used when OpenSSL support is absent. |

## Result semantics

All embedding methods return `EmbeddingResult`. Check `success` and
`error_message` before consuming `embedding`, and check `degraded` plus
`degradation_reason` before admitting output as semantic/model-generated data.
`dimension` is the output length and `model_name` is a configured label.
Reference outputs are successful but explicitly degraded. Empty image bytes fail with
`"Image data is empty"` and empty text fails with `"Text input is empty"`.
Calls before successful initialization fail with
`"ONNXClipPlugin not initialized"`. Batch calls return individual failures
rather than stopping at the first empty item.

The reference implementation rejects image payloads above 64 MiB and text
payloads above 1 MiB. Embedding dimensions must be 1–16384 and
`max_batch_size` must be 1–4096. Configurable `limits.max_image_bytes`,
`limits.max_text_bytes`, and `limits.max_batch_items` may lower those
hard-coded maxima. A batch above `max_batch_items` returns no results and
records a batch-wide error; callers must verify the result count.

Outputs are normalized deterministic reference vectors, not outputs from a
pretrained CLIP model. Image and text vector spaces are not semantically
aligned. See [`EMBEDDING.md`](./EMBEDDING.md).

## Configuration

Configuration uses `PluginConfig::getValidated`; absent values use the documented
default, while present values with invalid types reject activation.

| Key | Type | Default / handling |
|---|---|---|
| `model.name` | string | `clip-vit-base-patch32`; result/statistics label |
| `model.embedding_dim` | integer | `512`; present values must be 1–16384 |
| `max_batch_size` | integer | `16`; present values must be 1–4096 |
| `model.path` | string | Empty; used for digest verification and optional mmap |
| `model.expected_sha256` | string | Empty; when non-empty, `model.path` and an available verifier are required and the value must contain 64 hex characters |
| `enable_mmap_loading` | boolean | `false`; when true, `model.path` is required and mmap failure rejects activation |
| `limits.max_image_bytes` | integer | `67108864`; valid range 1–67108864 |
| `limits.max_text_bytes` | integer | `1048576`; valid range 1–1048576 |
| `limits.max_batch_items` | integer | `65536`; valid range 1–65536 |

`initialize()` accepts only `CPU` and `AUTO`. `reloadModel()` reads the
top-level string key `backend` and accepts only `auto` or `cpu`. Other values
fail closed. `AUTO` resolves to CPU. No ONNX provider is probed because this
version performs no model inference.

## Statistics keys

`getStatistics()` returns `ready`, `backend`, `model_name`, `embedding_dim`,
`max_batch_size`, `max_image_bytes`, `max_text_bytes`, `max_batch_items`,
`total_inferences`, `total_successes`, `total_batches`, `total_images`,
`total_text_inferences`, `total_timed_requests`, `total_errors`, `avg_latency_ms`, `runtime_mode`,
`degraded`, `degradation_reason`, `integrity_verified`, `mmap_enabled`,
`last_error`, `reload_generation`, `reload_drain_timeout_total`, and
`last_reload_drain_timeout`, plus
`clip_embeddings_total`, `clip_text_embeddings_total`, and
`clip_batch_embeddings_total`. Batch metrics count images for the
`clip_batch_embeddings_total` value and now count only successful items. These
are per-plugin JSON values, not a Prometheus endpoint or process-wide metric registry.

## Reload timeout contract

On configuration/hash failure before pointer publication, the previous
implementation remains active and `last_error` records the rejection. A valid
new implementation is published before
the old snapshot's in-flight requests are drained. If that drain exceeds 30
seconds, `reloadModel()` returns `false` while the new implementation remains
active. The return value alone cannot distinguish this case from pre-publication
failure; inspect readiness/statistics before taking corrective action.
`last_reload_drain_timeout` and `reload_drain_timeout_total` make the
post-publication state observable.

## Ownership and concurrency

Embedding calls snapshot a shared implementation and serialize on its mutex.
Reload uses a short pointer-swap lock and a per-old-snapshot drain condition.
Callers own input buffers for the duration of a call; results own their vectors.
The static model-hash callback is shared across plugin instances. No caller
authentication, rate limiting, or persistence policy is provided by this API.
