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
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_Sources:
  - "src/onnx_clip/onnx_clip_plugin.cpp"
  - "include/plugins/image_analysis_interface.h"
  - "tests/onnx_clip/"
Related_Milestone: "DOC-WEEKLY-2026-49"
---

# ONNX CLIP Plugin Architecture

Exact model backend not verifiable from final document text alone.

## Purpose and boundary

`src/onnx_clip` implements `themis::plugins::image::ONNXClipPlugin`, a concrete
`IImageAnalysisBackend` implementation. The active behavior is a deterministic
reference generator; it does not create an ONNX Runtime session or generate
learned CLIP features. The module owns plugin lifecycle, per-instance
configuration/state, reference vectors, request statistics, optional digest
verification, and optional read-only file mapping.

The host owns caller authentication, rate limiting, payload and total-batch
limits, vector persistence, access policy, and any actual model/provider
integration. The interface and component boundaries are defined in
[`onnx_clip_plugin.h`](./onnx_clip_plugin.h) and
[`include/plugins/image_analysis_interface.h`](../../include/plugins/image_analysis_interface.h).

## Components and build boundary

| Component | Responsibility |
|---|---|
| `onnx_clip_plugin.h` | Declares the public class, lifecycle and embedding methods, reload operation, and hash callback type. |
| `onnx_clip_plugin.cpp` | Implements deterministic image/text vector generation, config reads, batch chunking, statistics, request tracking, digest verification, and mmap resource lifetime. |
| `CMakeLists.txt` | The shared plugin target requires the ONNX image plugin option and a found `onnxruntime` package; OpenCV discovery/linking is optional. |
| `include/plugins/image_analysis_interface.h` | Defines shared result/config types, backend enum, plugin contract, and dynamic export macro. |
| `tests/onnx_clip/` and `tests/test_onnx_clip_*.cpp` | Exercise reference behavior and lifecycle contracts with generated inputs/mock model files. |

The CMake target's ONNX Runtime link dependency is not evidence that the current
source calls ONNX Runtime. The implementation source does not use ONNX Runtime
or OpenCV APIs.

## Provider / consumer boundary

- **Provides:** [`ONNXClipPlugin`](onnx_clip_plugin.h) implements typed image,
  batch and text embedding operations from the
  [shared interface](../../include/plugins/image_analysis_interface.h).
  [Hot-swap tests](../../tests/onnx_clip/test_onnx_clip_hot_swap_focused.cpp)
  construct it directly; an active production caller is not established here.
- **Consumes:** The [build](CMakeLists.txt) requires the image ONNX option and
  a discovered ONNX Runtime package, but
  [implementation](onnx_clip_plugin.cpp) generates deterministic reference
  vectors, not model inference. File mapping and optional hash callback are
  resource/configuration hooks, not a model-backed provider.
- **Contract:** Shared snapshots keep old `Impl` state alive across reload and
  reinitialization; request and management methods snapshot the pointer under
  `impl_swap_mtx_` before locking the selected generation. Management operations
  remain serialized by `lifecycle_mtx_`.
  A   drain timeout may return false after publication. A configured digest fails
  when no verifier is available; digest checking is not signer trust, native
  DLL admission/isolation, or per-caller authorization.
- **Target:** Keep typed direct composition; the [roadmap](ROADMAP.md) tracks
  real model execution, fail-closed artifact checks, conformance and measured
  performance. Fixture vectors do not demonstrate semantic quality.

`getInfo()` reports plugin metadata version `1.0.0`, model label `CLIP`, model
version `vit-b32`, advertised formats (`jpeg`, `jpg`, `png`, `bmp`, `webp`,
`tiff`), capability flags, and backend declarations (`CPU`, `CUDA`, `DIRECTML`,
`TENSORRT`, `AUTO`). These values describe the declared interface, not active
implementation paths: input bytes are not decoded according to the advertised
formats, and non-CPU backends are neither probed nor selected for inference
(`AUTO` resolves to CPU).

The export macro supplies `themis_create_image_plugin`,
`themis_destroy_image_plugin`, and `themis_get_image_plugin_api_version`
([interface, lines 570–581](../../include/plugins/image_analysis_interface.h#L570-L581));
creation returns a raw backend pointer and destruction deletes it. The
[image manager header](../../include/plugins/image_analysis_manager.h#L32-L120)
declares owning handles and load/lookup operations, but the bounded `src/**/*.cpp`
search found neither its implementation nor an image-export loader call site.
Direct `ONNXClipPlugin` construction is established in focused tests, not a
serving host. There is no RocksDB write/read in these module flows, nor an
established persisted-vector consumer. No index/RAG integration is inferred.

## Runtime flow

```text
host config / request
        |
        v
ONNXClipPlugin --- snapshot shared Impl under pointer-swap mutex
        |                     |
        |                     +-- per-Impl mutex + RequestGuard
        v
validate ready / empty input
        |
        +-- image: 64-bit byte hash + selected metadata -> xorshift64* -> L2 normalize
        |
        +-- text: lowercase/split/hash -> xorshift64* -> L2 normalize
        |
        v
EmbeddingResult(s) + counters/latency
```

`ImageMetadata` affects the image seed through width, height, channel count, and
bits per channel only. Image bytes are not decoded. The text tokenizer splits
on whitespace and punctuation and lowercases; it is not CLIP BPE. The two
outputs are not learned or semantically aligned. Details are in
[`MODELING.md`](./MODELING.md) and [`EMBEDDING.md`](./EMBEDDING.md).

## Source-traced request and result contracts

These are real method paths in the current source, not real model inference.
The [shared types](../../include/plugins/image_analysis_interface.h#L79-L105)
define `EmbeddingResult` as `bool success`, string error/model labels,
`std::vector<float> embedding`, `int dimension`, and `int64_t inference_time_ms`.
There is no tensor batch axis, dtype descriptor, artifact digest, model revision,
effective device/provider, preprocessing/tokenizer identity or snapshot generation.
Vectors are dimensionless reference coordinates, not probabilities or calibrated
similarities. `getInfo()`'s fixed model/version labels do not fill those omissions.

### Flow 1 — image and text calls to snapshot-bound results

- `generateEmbedding(bytes, metadata)` snapshots `Impl`, registers a guard and
  locks that snapshot; ready nonempty input produces exactly `D` floats with
  `dimension=D` and `model_name=config.model.name`
  ([compute](onnx_clip_plugin.cpp#L438-L472),
  [entry/counters](onnx_clip_plugin.cpp#L705-L746)).
  The seed uses all raw `uint8_t` bytes and, if supplied, metadata `int`
  width/height (nominal pixels), channels and bits/channel. `format`, EXIF and
  color space are ignored. Null metadata and a default metadata object need
  not agree. Values are not validated; signed-int arithmetic in the metadata
  mix can overflow before conversion to `uint64_t`
  ([mix](onnx_clip_plugin.cpp#L172-L180)).
- `generateTextEmbedding(std::string)` uses the raw string hash as well as
  lowercased whitespace/punctuation-delimited token hashes, with no BPE, UTF-8
  validation or 77-token enforcement. Case/punctuation can therefore change
  results despite token lowercasing. In particular, a single lowercase token
  such as `"dog"` hashes identically to the raw string: XOR makes the seed zero,
  xorshift stays zero, and every coordinate becomes `-1/sqrt(D)`. `"cat"` has
  the same vector at the same `D`; this is not semantic similarity
  ([tokenizer](onnx_clip_plugin.cpp#L204-L224),
  [text compute](onnx_clip_plugin.cpp#L474-L512)).
  Whitespace-only and punctuation-only nonempty strings succeed.
  The result model label is `model.name + "_text"`.
- Neither seed includes model name, model file bytes/digest, backend or mmap.
  Relabelling the same configuration dimension changes metadata, not values.
  Equal dimensions/labels cannot establish one compatible learned embedding
  space; text's suffix is not a revision or space identifier.
- Both helpers sum squared coordinates in `double`, normalize only when
  `l2 > 0`, then mark success. A zero PRNG seed yields nonzero `-1` coordinates,
  not a zero vector. There is no explicit zero-norm/nonfinite output rejection;
  ordinary finite PRNG arithmetic is not future ONNX output validation.
  Empty input returns failure with empty vector/model, dimension/time zero
  before the outer ready-call timer is assigned. Allocation exceptions are not
  converted to `EmbeddingResult` failures.

### Flow 2 — mixed image batch to ordered partial outcomes and accounting

`generateEmbeddingBatch(vector<vector<uint8_t>>)` captures one snapshot and holds
one mutex for the entire batch. It reserves all `N` results, sequentially calls
the image helper with **null metadata**, and returns one result per input in
order. For `[bytes, empty, bytes]`, the middle item fails without suppressing its
neighbors; batch-of-one equals a single call only with the same null metadata.
No native tensor batch or parallel provider execution occurs
([batch implementation](onnx_clip_plugin.cpp#L749-L809)).

Timing starts before snapshot/lock acquisition, truncates elapsed steady-clock
time to integral milliseconds, and includes contention. Each batch item,
including failed ones, receives the same whole-batch time, not per-item latency.
Ready calls count attempts: image/text singles increment `total_inferences` and
their modality counters even on empty-input failure; a batch adds `N` to
`total_images`, `total_inferences` and `clip_batch_embeddings_total`, but not
`clip_embeddings_total`. Errors add once per failed item. An empty ready batch
increments `total_batches` once; a not-ready batch adds only `N` errors.
Not-ready singles add only one error and return zero time. Successful warmup
is uncounted. `avg_latency_ms` divides the sum of single-call and whole-batch
durations by attempted items, so it is neither mean request latency nor isolated
provider time
([text/stats/warmup](onnx_clip_plugin.cpp#L822-L904)).

Chunk size does not release results or the lock: output storage is
`O(N*D*sizeof(float))` plus result/string overhead, while input bytes remain
caller-owned. Image work is proportional to bytes plus `D`; text token storage
scales with input length. There is no byte/RSS/VRAM quota or memory-usage statistic;
advertised memory requirements are not measured residency. See
[CLIP-FUNC-02](ROADMAP.md#clip-func-02--shape-batch-and-resource-accounting).

## State and concurrency

### Flow 3 — verification, publication, drain and caller interpretation

The plugin stores `std::shared_ptr<Impl>`. Embedding, reload and management
methods take `impl_swap_mtx_` to snapshot that pointer. Embedding methods then
register a `RequestGuard` while still holding the swap lock and serialize work
on the snapshot's mutex. The shared snapshot keeps old state alive if a
concurrent lifecycle operation replaces `impl_`.

`reloadModel()` creates and verifies a new `Impl`, takes the pointer-swap lock,
checks the current implementation is ready, copies cumulative counters, and
publishes the new pointer. It then waits up to 30 seconds for requests using
the old snapshot. A drain timeout returns `false` after publication; it does
not restore the old implementation. Hash/config failure before publication
leaves the old implementation in place. See
[`IMPLEMENTATION.md`](./IMPLEMENTATION.md) for the operator-visible distinction.

The `thread_safe` capability remains limited to the implemented synchronization
contract:

- Lifecycle operations use `lifecycle_mtx_`; state readers snapshot the current
  pointer under `impl_swap_mtx_`. Candidate construction is staged and failed
  initialization or reload leaves the prior published generation unchanged.
  No cancellation or admission protocol is provided by the plugin.
- Counter copying precedes drain. An old-snapshot request still queued for
  its mutex can complete after the copy; those increments are not merged into
  the published statistics. Request pointer capture and guard registration are
  protected by the swap mutex; observing zero guards is therefore meaningful
  only for this guarded drain protocol, not for management calls that do not
  register request guards.
- The 30-second deadline covers the condition-variable wait, not candidate
  hashing, waiting to copy counters under the old mutex, or acquiring the drain
  mutex. It is not a total reload latency bound. Reload does not call
  `loadModelMmap` separately because `buildImpl()` applies requested mapping
  before publication. Verification and mapping still reopen the supplied mutable
  path, so a stronger immutable-artifact/descriptor contract remains open.

These follow from [management](onnx_clip_plugin.cpp#L588-L699),
[guard registration](onnx_clip_plugin.cpp#L519-L544) and
[reload](onnx_clip_plugin.cpp#L912-L1045). Shutdown changes only the snapshotted
generation; retired snapshots remain alive for existing shared owners. The host
must coordinate object lifetime; no plugin-local cancellation/admission protocol
is established. Callers cannot identify the generation of an already-returned
vector using a subsequent stats read. Resolve this in
[CLIP-FUNC-03](ROADMAP.md#clip-func-03--atomic-lifecycle-integrity-and-drain).

## Configuration and resources

- `model.embedding_dim` defaults to 512 and present values must be 1–16384.
  `PluginConfig::getValidated` records conversion/type failures, so invalid
  present values reject candidate publication. Positive dimensions are not tied
  to a model shape. `model.variant` is not read. Initialization uses its backend
  enum argument, not the JSON `backend`; reload reads a lowercase JSON string
  and accepts only `auto` or `cpu`.
  See [config getter](../../include/plugins/image_analysis_interface.h#L248-L268)
  and [initialization/reload](onnx_clip_plugin.cpp#L588-L615).
- `max_batch_size` defaults to 16 and must be 1–4096. It controls sequential
  processing chunks only. Configurable image/text byte and total-item limits
  reject requests before result allocation beyond those bounds.
- `BackendType::AUTO` selects CPU in `initialize()`. Other enums reject;
  initialization and reload do not probe an inference provider.
- `model.path` and `model.expected_sha256` together enable digest verification.
  OpenSSL is used when compiled in; otherwise the static `ModelHashFn` callback
  is required. A configured digest fails closed when no verifier is available.
- Top-level `enable_mmap_loading=true` attempts a read-only mapping when a
  model path is set. The mapping is not passed to an inference runtime. Missing
  paths or mapping errors reject candidate activation.

## Failure domains

| Failure | Effect | Owner of next action |
|---|---|---|
| Empty image/text input | A failed `EmbeddingResult` with an explanatory message | Caller corrects or rejects request |
| Request before initialization/after shutdown | Failed result; batch returns one failed item per input | Host lifecycle and routing |
| Digest mismatch/read failure with verifier active | Initialization/reload fails before replacement publication | Deployment pipeline verifies artifact and expected digest |
| Non-OpenSSL build without hash callback | Initialization/reload rejects a configured digest | Install a verifier or remove the expected digest deliberately |
| Requested mmap unavailable or unreadable | Initialization/reload rejects candidate publication | Fix the path or mapping permissions before retry |
| Old-snapshot drain timeout | `reloadModel()` returns false after new snapshot has been published | Operator checks current statistics/config and explicitly reloads saved config if rollback is needed |
| Semantic retrieval quality absent | Expected limitation of reference vectors; not a provider outage | Use a model-backed implementation and evaluation gate before semantic use |

## Non-goals of the current implementation

- No model artifact parsing, image decoding, CLIP preprocessing, ONNX graph
  execution, GPU execution, tokenizer vocabulary, or cross-modal alignment.
- No dynamic provider detection, per-caller quotas, model provenance policy,
  vector storage, external metrics exporter, or plugin-local audit logging.
- No claim that a file mapping loads or accelerates a model.

## Direct-composition target and evidence limits

The four [functional packets](ROADMAP.md#bounded-functional-contract-packets)
refine the existing waves, not an additional architecture or reference-serving
mode. Keep `IImageAnalysisBackend` and the concrete `ONNXClipPlugin`, with approved
ONNX image/text sessions and model-matched preprocessing/tokenizer owned directly
by immutable `Impl` snapshots. Bind actual result identity to that snapshot,
coordinate management publication/lifetime, and keep persistence, transport,
authorization and admission in the real host. Do not introduce a universal
facade, service locator, generic result wrapper or per-operation pass-through.

[Focused registration](../../tests/onnx_clip/CMakeLists.txt#L11-L61) is optional
and may compile plugin source directly without an ONNX package. The
[golden fixture](../../tests/onnx_clip/test_onnx_clip_golden_embeddings_focused.cpp#L48-L72)
uses generated bytes, while the
[timeout case](../../tests/onnx_clip/test_onnx_clip_hot_swap_focused.cpp#L243-L260)
does not force publication followed by a drain timeout. Existing
[CPU](../../benchmarks/onnx_clip/bench_onnx_clip_cpu.cpp#L58-L66) and
[backend](../../benchmarks/onnx_clip/bench_onnx_clip_vit_backend.cpp#L76-L91)
benchmarks instantiate mocks. `bench_onnx_clip_plugin.cpp` separately measures
the real reference plugin and remains host-path evidence only. No build/test
execution, provider placement, semantic quality, speedup or measured SLO is
asserted by this docs-only review.

Wiki context was consulted: [module overview](../../ai_context/developer_llm_wiki/MODULES_AND_APIS.md)
and [status](../../ai_context/developer_llm_wiki/WIKI_STATUS.json) report snapshot
`2026-12-01T21:22:57+00:00`, 9609 sources and seven changed sources. The dedicated
[ONNX CLIP context](../../ai_context/developer_llm_wiki/ONNX_CLIP.md) is derived
guidance, not live worktree or execution proof. Canonical evidence remains the
source linked above.

## Source references

- [`onnx_clip_plugin.cpp`](./onnx_clip_plugin.cpp)
- [`onnx_clip_plugin.h`](./onnx_clip_plugin.h)
- [`include/plugins/image_analysis_interface.h`](../../include/plugins/image_analysis_interface.h)
- [`tests/onnx_clip/`](../../tests/onnx_clip/)
- [`PRODUCTION_REQUIREMENTS.md`](./PRODUCTION_REQUIREMENTS.md)
- [`CMakeLists.txt`](./CMakeLists.txt)
