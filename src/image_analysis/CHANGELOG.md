> WARNING: Historical changelog entries describe implementation state at the time they were recorded.

<!-- Status: current | synchronized: 2026-12-15 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->
<!-- Source level: level 1 | SOT domain: module-behavior -->

# Changelog - Image Analysis Module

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

All notable changes to the image analysis module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Changed
- Reconciled current readiness, runtime-failure, ONNX tensor-shape, explicit
  CUDA fallback, and test-registration claims with the 2026-12-15 source.
- Recorded the available 2026-12-15 validation boundary: metadata tests pass,
  while the requested CTest and direct-Doxygen checks have no configured
  execution/XML artifacts in this checkout.
- Restored and reconciled the required module governance documents against the live plugin sources, including the declaration-only manager boundary, explicit dependency-absent behavior, and the distinction between source/test registration and real-runtime evidence.
- Corrected CMake documentation: root CMake adds `src/image_analysis/` when either image plugin option is enabled; [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) independently auto-discovers focused module tests.
- Archived the stale machine-local generated Doxygen snapshot and retained Doxygen regeneration as a CI/local-artifact requirement.
- Clarified benchmark registration from [`benchmarks/CMakeLists.txt`](../../benchmarks/CMakeLists.txt): two synthetic targets are registered under `image_analysis`; the third synthetic program is registered under `benchmark_image`. None provides real OCR/detection performance evidence.

## [1.0.0] - 2026-08-10

> Historical entry retained with source-backed corrections; its version label and listed capabilities are not current production-readiness or release-validation evidence.

### Added
- **Phase 1–3 delivery (Q3 2026)** — The image-analysis module was expanded around the shared plugin API and manager API declaration.
  - `include/plugins/image_analysis_interface.h` — canonical backend contract and result payloads.
  - `include/plugins/image_analysis_manager.h` — discovery, registration, and capability-based backend selection.
  - `include/plugins/tesseract_ocr_plugin.h` and `include/plugins/yolov8_onnx_plugin.h` — OCR and object-detection plugin contracts.
  - Error handling remains explicit and dependency-gated for optional native runtimes.
- **Tesseract OCR plugin (Phase 2)** — `src/image_analysis/tesseract_ocr_plugin.cpp`.
  - Multi-language text recognition with layout analysis and confidence scoring when the dependency is available. The current implementation does not enforce a request timeout.
  - Dual compilation path: real Tesseract API when `HAVE_TESSERACT` is defined; well-formed failure result otherwise.
  - OpenCV image decoding path when `HAVE_OPENCV` is defined.
- **YOLOv8 ONNX object detection plugin (Phase 2)** — `src/image_analysis/yolov8_onnx_plugin.cpp`.
  - ~80 COCO object classes, bounding box computation, NMS, confidence thresholds, and runtime backend selection.
  - ONNX model loading and inference via ONNX Runtime when available.
- **Error handling and edge cases (Phase 3)** — dependency-aware fallback and structured error paths are present; actual behavior varies with optional dependencies.
- **Test sources (Phase 4)** — focused, integration, stress, and legacy test files exist, including:
  - `tests/image_analysis/test_image_analysis_phase1_focused.cpp`
  - `tests/image_analysis/test_image_analysis_highcardinality_stress.cpp`
  - `tests/integration/test_image_analysis_soak.cpp`
  - `tests/legacy/image/test_image_analysis_interface.cpp`
- Additional test files under `tests/legacy/image/` and `tests/`.
- **Benchmark sources (Phase 5)** — three synthetic/mock benchmark programs; two are registered under benchmark module `image_analysis` and the third under `benchmark_image`. They are not real Tesseract or YOLOv8 latency/throughput validation:
  - `benchmarks/image_analysis/bench_image_analysis.cpp`
  - `benchmarks/image_analysis/bench_image_analysis_latency.cpp`
  - `benchmarks/image_analysis/benchmark_image_analysis.cpp`
- **Documentation (Phase 6)** — source-aligned governance docs and module narrative restored under `src/image_analysis/`.

### Fixed
- Historical release note; no current production-readiness assertion.

### Removed
- No removal recorded in this historical entry.

## [0.x] - Pre-production (Internal)

### Added
- Initial plugin scaffolding and backend abstraction prototypes.
