# Image Analysis Module — Architecture

**Author:** ThemisDB Contributors
**Created:** 2026-10-31
**Last Updated:** 2026-11-30
**Status:** active
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot
**Human_Review:** false
**Human_Author:** ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

<!-- Status: plugin architecture | source reviewed: 2026-11-30; runtime validation not run -->
<!-- Source level: level 1 | SOT domain: module-behavior -->
<!-- Canonical sources: include/plugins/{image_analysis_interface.h,tesseract_ocr_plugin.h,yolov8_onnx_plugin.h,image_analysis_manager.h}; src/image_analysis/{tesseract_ocr_plugin.cpp,yolov8_onnx_plugin.cpp,CMakeLists.txt}; tests/image_analysis/{CMakeLists.txt,test_image_analysis_phase1_focused.cpp} -->
<!-- Milestone: DOC-WEEKLY-2026-49 -->

## Kontext

The image-analysis source directory contains two plugin implementations against the shared contract in `include/plugins/image_analysis_interface.h`. Its local `CMakeLists.txt` defines optional plugin targets, but the root CMake files do not currently add `src/image_analysis/` or declare its `THEMIS_PLUGIN_IMAGE_YOLOV8` / `THEMIS_PLUGIN_IMAGE_TESSERACT` options. The manager API is declared in `include/plugins/image_analysis_manager.h`; the module CMake file does not build an `ImageAnalysisManager` implementation.

## Design Principles

1. **Plugin abstraction:** backend implementations use `IImageAnalysisBackend`; manager APIs are declared separately in `image_analysis_manager.h`.
2. **Optional dependency gating:** the plugin targets are optional; Tesseract and ONNX Runtime support is compiled only when found.
3. **OpenCV is independently optional:** without OpenCV, input bytes are not decoded as encoded images (OCR expects raw grayscale bytes; YOLO uses a zero-filled tensor).
4. **Structured outcomes:** unsupported operations and missing-runtime inference paths return structured failure results.
5. **Source-first validation:** the checked-in performance benchmarks are synthetic and do not establish OCR/detection performance.

## Architecture Diagram

```
┌──────────────────────────────────────────────────────────────┐
│ Host / PluginConfig                                            │
│ • creates/configures a backend through the shared contract    │
└──────────────────────────────┬───────────────────────────────┘
                              │
                              ▼
                   ┌──────────────────────────────┐
                   │ IImageAnalysisBackend        │
                   │ declared in include/plugins/ │
                   └──────────────┬───────────────┘
                                  │
                 ┌────────────────┼────────────────┐
                 │                │                │
                 ▼                ▼                ▼
      ┌────────────────────┐ ┌────────────────────┐ ┌────────────────────┐
      │ TesseractOCRPlugin  │ │ YOLOv8OnnxPlugin    │ │ Future plugin(s)    │
      │ OCR + layout boxes  │ │ detection + NMS     │ │ adapter expansion   │
      └────────────────────┘ └────────────────────┘ └────────────────────┘
                                  │
                                  ▼
                   DetectionResult (implemented operation)
                   EmbeddingResult (unsupported by these plugins)
```

## Komponenten

### ImageAnalysisManager declaration

`include/plugins/image_analysis_manager.h` declares a manager API for plugin discovery, loading, capability selection, and convenience operations. The `src/image_analysis/CMakeLists.txt` builds no corresponding manager implementation, so this module documentation does not claim that those operations are available in the module's built targets.

### Backend build targets

When configured directly with its plugin options, `src/image_analysis/CMakeLists.txt` can build `themis_image_yolov8` and `themis_image_tesseract`. It also defines `themis_image_analysis_test_lib` when test builds are enabled. ONNX Runtime, Tesseract, and OpenCV are discovered independently. The root test tree separately auto-discovers `tests/image_analysis/CMakeLists.txt`; this does not add the plugin shared-library targets to the root build.

### OCR Backend (Tesseract)

**Purpose:** Extract OCR text and word-level bounding boxes from input images.

**Actual implementation:**
- `src/image_analysis/tesseract_ocr_plugin.cpp`
- `include/plugins/tesseract_ocr_plugin.h`

**Behavior:**
- when `HAVE_TESSERACT` is defined, real OCR runs with Tesseract API
- without the dependency, return a well-formed failure result with an explanatory error message
- without OpenCV, the input vector is interpreted as raw grayscale pixel bytes rather than decoded from JPEG/PNG

### Object Detection Backend (YOLOv8 ONNX)

**Purpose:** Run YOLOv8 detection and return normalised bounding boxes with confidence scores.

**Actual implementation:**
- `src/image_analysis/yolov8_onnx_plugin.cpp`
- `include/plugins/yolov8_onnx_plugin.h`

**Behavior:**
- when `HAVE_ONNXRUNTIME` is defined, model inference runs with ONNX Runtime
- otherwise, the plugin reports a controlled failure rather than failing the process
- with ONNX Runtime but without OpenCV, preprocessing supplies a zero-filled tensor and does not use the encoded image bytes

## Schnittstellen

- `include/plugins/image_analysis_interface.h` defines the canonical backend contract.
- `include/plugins/image_analysis_manager.h` declares discovery, registration, and capability-routing APIs; this module build contains no manager implementation.
- `src/image_analysis/CMakeLists.txt` gates optional Tesseract / ONNX Runtime dependencies.

## Provider / consumer boundary

- **Provides:** [`IImageAnalysisBackend`](../../include/plugins/image_analysis_interface.h)
  supplies typed detection results; the
  [focused test](../../tests/image_analysis/test_image_analysis_phase1_focused.cpp)
  directly constructs both backends. A production caller or manager wiring for
  these two implementations is not established by the inspected sources;
  ONNX CLIP implements the same interface and is a peer, not a consumer.
- **Consumes:** [`CMakeLists.txt`](CMakeLists.txt) gates separate YOLO and OCR
  targets and discovers ONNX Runtime, Tesseract and OpenCV independently; it
  is not added by the root build. The focused fixture is not real-model evidence.
- **Contract:** Instances own their backend state; shutdown/in-flight safety
  differs between implementations as traced below.
  Initialization may succeed without a runtime while detection returns an
  error; without OpenCV the input handling limitations above apply. The
  [OCR header](../../include/plugins/tesseract_ocr_plugin.h) prohibits sharing
  an instance across threads; the
  [YOLO header](../../include/plugins/yolov8_onnx_plugin.h) restricts
  overlapping lifecycle operations. Model/tessdata provenance and native
  plugin admission/isolation are separate from caller authorization; none is
  established by this interface.
- **Target:** Prefer direct typed composition, not a universal base or
  pass-through layer. Build integration, manager routing, dependency failure
  tests and real-backend measurements remain in [ROADMAP.md](ROADMAP.md).

## Datenfluss

### Source-traced functional paths

Review boundary: the two concrete backends, shared/header contracts, local and
root build registration, focused tests and bounded host/caller searches.
No C++ semantic symbol/reference/call-hierarchy tool or deferred-tool discovery
interface was exposed to this review; evidence below comes from file reads and
bounded text searches, not semantic call-graph coverage.
The read `ai_context/developer_llm_wiki/WIKI_STATUS.json` snapshot is
`2026-11-30T19:03:26+00:00`, 8126 sources, delta one (`STORAGE.md`); it is
not current worktree/build evidence. `MODULES_AND_APIS.md` and the API-contract
landing page supplied navigation; no dedicated image-analysis wiki/contract
page was found in the bounded lookup. The code/header references below govern
the functional findings.

#### 1. Image bytes and OCR configuration to word boxes and transcript

[`tesseract_ocr_plugin.cpp`](tesseract_ocr_plugin.cpp) lines 97–200 and 295–356:

1. `initialize()` reads language, tessdata path, page segmentation, DPI,
   whitelist and `min_confidence`; execution is always CPU. With OpenCV,
   `runOcr()` decodes encoded bytes to grayscale and passes the decoded width,
   height and row stride to Tesseract. `ImageMetadata` is ignored.
2. Without OpenCV, it instead infers `floor(sqrt(byte_count))` for **both**
   dimensions and uses one byte/channel with that stride. Non-square tails
   are unused; supplied metadata cannot express a rectangular raw image here.
   There is no explicit empty/byte/dimension/product budget before this path.
3. Full UTF-8 page text is extracted before filtering word results. Words are
   retained when `word_confidence / 100 >= effective_threshold`, and their
   pixel boxes are divided by decoded (or inferred square) dimensions.
   The bounding-box API return value is not checked. `OcrResult.words` keeps
   confidence on the 0–100 scale; `DetectionResult` uses 0–1 and word text
   as `label`. Filtering boxes does not filter `full_text`.
4. The typed OCR result is copied into the per-instance last-result cache,
   then mapped to generic detections; the generic result has no transcript.
   The header documents configured `min_confidence` as 0–100, but the code
   compares it directly against normalized confidence. A value of `50`
   therefore differs from a per-call threshold of `0.5`.

Decoded dimensions are the coordinate reference, not metadata dimensions;
neither result carries those dimensions or an image/request identity. No EXIF
orientation identity contract is established. Empty text can still accompany
`success=true`; absence of text is not itself a reported recognition failure.
See [IMG-FUNC-01](ROADMAP.md#img-func-01).

#### 2. Encoded image and model configuration to YOLO detections

[`yolov8_onnx_plugin.cpp`](yolov8_onnx_plugin.cpp) lines 177–456:

1. OpenCV decodes BGR, saves decoded dimensions, stretches directly to
   configured `input_width × input_height` (**no letterboxing**), converts RGB
   and writes float32 CHW values divided by 255. ONNX receives
   `[1,3,input_height,input_width]` in request-local host memory.
2. The first named input/output are used without validating the model's full
   input/output schema at activation. Output is read as float, dimension
   products are multiplied unchecked and copied to a second vector.
   Only `session->Run()` is inside the ONNX exception handler; decode,
   allocation, tensor creation and output inspection are not uniformly
   translated into structured errors.
3. Postprocessing assumes channel-major `[1,84,8400]`, checks only a minimum
   element count, and scans 8400 anchors and up to `min(labels.size(),80)`
   class scores. It does not actually transpose, despite the file comment.
   Best class score is confidence; there is no separate objectness factor.
   A shorter custom label list drops classes from scoring; unreadable/empty
   files silently retain COCO labels.
4. Center/pixel coordinates are divided by configured input dimensions.
   Top-left is lower-clipped and bottom-right upper-clipped; malformed,
   negative or nonfinite boxes are not fully validated. Greedy confidence-
   sorted NMS suppresses **same-class** candidates only when IoU is strictly
   greater than the configured threshold, then caps returned detections.
   Zero/negative `max_detections` and out-of-range thresholds are unchecked.

For valid boxes under this stretch transform, normalized coordinates map back
to the decoded image by multiplying each axis by its original dimension.
The saved original dimensions are otherwise unused in postprocessing and not
returned; a letterboxed export would need a different inverse transform.
Configurable input sizes do not change the fixed 8400-anchor parser.
Results contain label strings, not class IDs or a truncation flag, and
`model_name="yolov8"` does not identify the loaded artifact.
See [IMG-FUNC-02](ROADMAP.md#img-func-02).

#### 3. Backend result to actual consumers and completion

The shared [`DetectionResult`](../../include/plugins/image_analysis_interface.h)
(lines 126–147) contains only success, error text, normalized boxes with label/
confidence, model name and elapsed milliseconds. It has no image size,
class ID, typed error/status category or completeness marker. Both concrete
overrides ignore `ImageMetadata`. Their concrete default confidence is `0`,
meaning use configuration, whereas the shared virtual default is `0.5`:
omitting the argument through a base pointer changes the effective threshold.

The actual direct callers found are in
[`test_image_analysis_phase1_focused.cpp`](../../tests/image_analysis/test_image_analysis_phase1_focused.cpp)
(lines 98–106, 145–163, 205–215, 252–270, 303–310): they construct concrete
plugins, pass an embedded white JPEG and inspect result shape and OCR cached
success. Empty detection loops can pass; YOLO setup supplies **no model**.
The [test CMake file](../../tests/image_analysis/CMakeLists.txt) compiles both
sources directly but does not itself enable/link Tesseract or ONNX Runtime;
it optionally enables OpenCV. This is not decoded-image/model-backed proof.
The high-cardinality stress file and integration soak use local stubs; the
root interface/quality tests use mock/deterministic plugins.

Bounded searches of `src/` and `examples/` found no manager out-of-line
definitions or production calls consuming these backends' detections.
The [image-analysis example](../../examples/image_analysis/image_analysis_example.cpp)
only includes the manager header and prints a banner (lines 20–28).
[`ImageProcessor::detectObjects`](../content/image_processor.cpp) (lines
491–498) returns an empty JSON array and does not call either backend.
Thus no persisted content/RocksDB, HTTP or other production result handoff is
established by this review. Header declarations and shared-interface peers
are not runtime consumer evidence.

There is **no detection batch API** in the inspected shared interface and both
plugins advertise batch support false. The inherited embedding batch method
is a sequential vector of individual unsupported-operation results, not
partial-failure support for OCR/detection. Future callers must not infer batch
atomicity, ordering or retry semantics from it.
See [IMG-FUNC-03](ROADMAP.md#img-func-03) and
[IMG-FUNC-04](ROADMAP.md#img-func-04).

## Sequenz (kritischer Ablauf)

### Effective capability and configuration

`PluginConfig::get()` silently returns defaults on missing/wrongly typed values
([shared header](../../include/plugins/image_analysis_interface.h), lines
245–266). Both plugins advertise detection and may report ready/healthy with
their inference runtime absent. These are configuration/lifecycle states,
not proof that an image can be processed. OCR applies DPI/PSM and attempts the
whitelist setting without checking its return. YOLO documents
`enable_mmap_loading` but does not read it; the code requests one intra-op
thread. Only CUDA/AUTO attempt a CUDA provider; other requested backend enum
values can remain reported even though no matching provider is attached.
Even successful CUDA attachment is not evidence that every graph node ran
on CUDA. Static format/capability flags do not reflect decoder/runtime
availability. Correct effective reporting remains [IMG-FUNC-03](ROADMAP.md#img-func-03).

### Buffers, lifecycle and concurrent calls

- Calls synchronously borrow the byte vector; callers must retain it and not
  mutate it until return. OCR/OpenCV Mats and YOLO input/output vectors are
  local; returned detections and OCR cache snapshots own their strings/vectors.
- OCR serializes native OCR with `tess_mtx`, but ready/API checks and
  initialization are not one guarded lifecycle transaction. The header's
  **no shared instance across threads** restriction remains the safe
  documented boundary. Cache locking makes a copy safe to read, not bound
  to a particular call. A not-ready return bypasses cache replacement and
  shutdown does not clear it, so a previous successful transcript can remain.
- YOLO snapshots a shared `Impl` for inference; initialize/reload publish a new
  instance, so old inference can retain the old session and counters.
  However shutdown resets the session in the **same** `Impl` without waiting
  for those snapshots. Shared ownership alone does not ensure in-flight
  session survival. `reloadModel()` reads the old backend outside the swap
  lock. The header promises concurrent detect/health calls, while metadata
  says `thread_safe=false`; these need one explicit supported policy.
- Inference error strings are structured on selected paths only. Not-ready
  early returns do not update inference counters; YOLO health checks only
  readiness, not a probe inference. Neither backend defines cancellation.
  See [IMG-FUNC-04](ROADMAP.md#img-func-04).

### Direct-composition target (not current host wiring)

An identified host should own the existing typed OCR or YOLO backend, pass
explicit thresholds and retain input identity/dimensions with each result.
Use `getLastOcrResult()` only under the supported single-owner sequencing
until transcript/result correlation is defined. Validate supported runtime,
decoder, tensor shape and options at activation, and join in-flight operations
before session destruction. Keep OCR text and detection boxes distinct; do
not add a universal provider, wrapper, facade or service locator to hide
backend differences. Declared manager routing remains optional future work,
not a prerequisite for direct typed composition.

## Performance Characteristics

The numerical values in `PERFORMANCE_EXPECTATIONS.md` are unverified proposals. The three checked-in benchmark programs use mock/synthetic plugins and do not measure Tesseract or YOLOv8. Only two are registered under benchmark module `image_analysis`; `benchmark_image_analysis` is registered under `benchmark_image`. No real-backend performance result is asserted here.

Source-derived costs, not measured gates: YOLO preprocessing writes `3HW`
floats plus decoded/resized/RGB buffers; the copied output adds `O(output
elements)` memory. Candidate scoring is `O(8400 × min(labels,80))`, sorting
`O(K log K)` and greedy NMS worst-case `O(K²)` with `O(K)` candidate state.
The result cap does not cap candidate allocation or decoding. OCR retains a
transcript/word cache and copies words into detections and accessor snapshots;
no source-backed native OCR time bound is established. Reload can temporarily
retain old and new YOLO sessions. Acceptance must measure these paths with
named images/models rather than recycle mock benchmark numbers.

## Fehlerpfade und Resilienz

### Graceful Degradation

1. **Tesseract unavailable** → plugin inference reports a structured error
2. **ONNX Runtime unavailable** → detection reports a structured error
3. **OpenCV unavailable** → OCR expects raw grayscale bytes; YOLO's preprocessing uses a zero tensor, not the supplied encoded image
4. **Invalid/undecodable image with OpenCV** → empty decode reports failure; thrown decode/allocation/output-inspection exceptions are not uniformly caught
5. **Backend startup failure** → plugin initialization can return false; manager recovery is not established by this module build

### Error Codes / failures

The operational contract is the plugin interface's structured result types and the concrete overrides in the two plugin implementations.

## Nicht-Ziele

- Kein stilles Fallback auf ungepruefte Backends ohne explizite Fehleroberflaeche.
- Keine implizite Erzwingung optionaler Laufzeitabhaengigkeiten zur Build-Zeit.
- Keine Umgehung der Plugin-Vertragsgrenzen durch modulspezifische Sonderpfade.

## Verweise

- [`README.md`](README.md) — module overview and current status
- [`ROADMAP.md`](ROADMAP.md) — implementation phases and open items
- [`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md) — planned module enhancements
- [`../../include/plugins/image_analysis_interface.h`](../../include/plugins/image_analysis_interface.h) — canonical contract
- [`../../CMakeLists.txt`](../../CMakeLists.txt) and [`../../cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) — root build integration check
- [`../../tests/CMakeLists.txt`](../../tests/CMakeLists.txt) and [`../../benchmarks/CMakeLists.txt`](../../benchmarks/CMakeLists.txt) — test and benchmark registration

---

### Shared-interface peer and downstream callers

| Module | Via | Notes |
|--------|-----|-------|
| `onnx_clip` | `include/plugins/image_analysis_interface.h` | Peer implementation of the shared contract, not an established consumer |
| Other callers | shared interface | Direct integration with the two backends is not asserted by this module build |
