# Image Analysis Module

**Author:** ThemisDB Contributors
**Created:** 2026-10-31
**Last Updated:** 2026-12-15
**Status:** active
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** GitHub Copilot
**Human_Review:** false
**Human_Author:** ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

<!-- Status: plugin implementation sources present; root opt-in build wiring exists; real-runtime release validation remains open -->
<!-- Source level: level 1 | SOT domain: module-behavior -->
<!-- Canonical sources: include/plugins/{image_analysis_interface.h,tesseract_ocr_plugin.h,yolov8_onnx_plugin.h}; src/image_analysis/{tesseract_ocr_plugin.cpp,yolov8_onnx_plugin.cpp,CMakeLists.txt}; tests/image_analysis/CMakeLists.txt; benchmarks/CMakeLists.txt -->

## Zweck

The source tree contains optional OCR and object-detection plugin implementations. Their shared contract is `include/plugins/image_analysis_interface.h`; concrete plugin headers are under `include/plugins/`. `include/plugins/image_analysis_manager.h` declares manager APIs, but this module has no manager implementation. `src/image_analysis/CMakeLists.txt` defines plugin targets behind `THEMIS_PLUGIN_IMAGE_YOLOV8` and `THEMIS_PLUGIN_IMAGE_TESSERACT`; the root CMake orchestration adds the directory when either explicit option is enabled. The options default to `OFF`, so these backends are available build paths, not default runtime dependencies.

The current source-backed implementation focuses on:
- OCR via the Tesseract plugin (`src/image_analysis/tesseract_ocr_plugin.cpp`)
- Object detection via the YOLOv8 ONNX plugin (`src/image_analysis/yolov8_onnx_plugin.cpp`)
- Structured error results when Tesseract or ONNX Runtime is absent
- Optional OpenCV decoding for encoded image data

The focused test CMake directory is included through the tests tree's module-directory discovery and compiles the plugin sources directly into test executables. It discovers OpenCV, ONNX Runtime, and Tesseract independently and enables the matching compile definition and link dependency when available. Native inference evidence still depends on usable model and language data. The three benchmark source files are synthetic/mock workloads; only `bench_image_analysis` and `bench_image_analysis_latency` are registered under benchmark module `image_analysis`. `benchmark_image_analysis` is registered under `benchmark_image`. None is real-backend OCR/detection performance evidence.

## Relevant Interfaces

| Interface / File | Role |
|---|---|
| `include/plugins/image_analysis_interface.h` | Canonical image-analysis backend contract and result types |
| `include/plugins/image_analysis_manager.h` | Manager API declarations; manager implementation is not built by this module's CMake file |
| `include/plugins/tesseract_ocr_plugin.h` | OCR plugin interface and OCR-result structures |
| `include/plugins/yolov8_onnx_plugin.h` | YOLOv8 object-detection plugin interface |
| `src/image_analysis/CMakeLists.txt` | Optional dependency wiring for Tesseract and ONNX Runtime |

## Scope

In scope:
- OCR text extraction and region detection
- Object detection with bounding boxes and confidence scores
- Optional plugin deployment under build-time feature gates
- Structured inference errors when Tesseract or ONNX Runtime is unavailable

Out of scope:
- Real-time video analytics
- Custom model training pipelines
- Broad image-generation or multimodal captioning features beyond the plugin interface contract
- Embedding generation in the Tesseract and YOLOv8 plugins (both return unsupported-operation errors)

## Quickstart (Build/Run)

Enable one or both opt-in targets while configuring the repository:

```sh
cmake -S . -B build -DTHEMIS_PLUGIN_IMAGE_TESSERACT=ON \
  -DTHEMIS_PLUGIN_IMAGE_YOLOV8=ON
cmake --build build --target themis_image_tesseract themis_image_yolov8
```

The target still requires the matching native runtime and model/language data
for real inference. Focused test targets are registered separately by
`tests/image_analysis/CMakeLists.txt`; registration is not test execution.

## API/CLI Einstieg

The public C++ entry point is `IImageAnalysisBackend` in
`include/plugins/image_analysis_interface.h`. Use
`TesseractOCRPlugin` or `YOLOv8OnnxPlugin` directly for their implemented
detection operations. `ImageAnalysisManager` is declaration-only in the
inspected source tree, and this module defines no standalone CLI.

## Integrationsueberblick

```mermaid
flowchart LR
    Caller --> Contract[IImageAnalysisBackend]
    Contract --> OCR[Tesseract OCR]
    Contract --> YOLO[YOLOv8 ONNX]
    OCR --> OCRData[Tessdata and OpenCV]
    YOLO --> Model[ONNX model and OpenCV]
```

Kurzinterpretation: callers select an existing typed backend; dependency and
model/language assets are external inputs, and no production manager wiring is
established by this module.

## Known Limitations

- OCR and detection operate as optional plugins and succeed only when their supporting dependency is enabled.
- Missing Tesseract or ONNX Runtime, missing required configuration, and invalid types/ranges fail initialization. `isReady()` and `healthCheck()` do not advertise an unusable degraded backend.
- OpenCV is required for encoded-image decoding. Without it, OCR and YOLO inference return an explicit preprocessing error instead of fabricating image pixels.
- Empty or oversized encoded input, invalid confidence values, and incompatible YOLO output tensors return structured failures.
- The plugin metadata reports batch processing and thread safety as unsupported for both backends.
- Numeric values in `PERFORMANCE_EXPECTATIONS.md` are unverified proposals, not measured release gates. The available benchmarks use mock/synthetic plugins.

## Validation

The requested repository checks are:

```text
ctest --preset windows-release -R 'image_analysis' --output-on-failure
python scripts/check_module_direct_doxygen.py --module image_analysis
```

On 2026-12-15, CTest found no registered matching tests in this checkout because
the preset has no configured test project. The Doxygen gate could not run
because `build/module-doxygen` contains no `image_analysis` XML artifact.
These are environment/evidence limitations, not passing validation results.
The documentation metadata tests pass. The stale generated
`DOXYGEN.md` remains archived as
[`IMAGE_ANALYSIS_DOXYGEN_2026-09-20.md`](../../docs/ARCHIVED/image-analysis/IMAGE_ANALYSIS_DOXYGEN_2026-09-20.md);
it must not be cited as current symbol or runtime evidence.

## Sourcecode Verification (Module: image_analysis/readme)

- Verified files:
  - `src/image_analysis/tesseract_ocr_plugin.cpp`
  - `src/image_analysis/yolov8_onnx_plugin.cpp`
  - `src/image_analysis/CMakeLists.txt`
  - `include/plugins/image_analysis_interface.h`
  - `include/plugins/image_analysis_manager.h`
- Verified behavior surfaces:
  - OCR text extraction and confidence scoring when `HAVE_TESSERACT` is enabled
  - Object detection with bounding boxes when `HAVE_ONNXRUNTIME` is enabled
  - Fail-closed initialization and structured errors for unavailable runtimes, invalid configuration, malformed input, and incompatible outputs
  - No manager implementation or real-backend test/benchmark execution is asserted here
  - Plugin lifecycle and configuration in the two backend implementations
- Note:
  - forward planning is tracked in `ROADMAP.md` and `FUTURE_ENHANCEMENTS.md`
  - historical entries remain in `CHANGELOG.md`

## Verweise

- [Architecture](ARCHITECTURE.md)
- [Roadmap](ROADMAP.md)
- [API contract](API.md)
- [Operations](OPERATIONS.md) and [Security](SECURITY.md)
- [Performance evidence boundary](PERFORMANCE_EXPECTATIONS.md)
