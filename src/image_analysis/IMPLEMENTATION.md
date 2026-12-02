---
Author: ThemisDB Team
Created: 2026-10-30
Last Updated: 2026-12-01
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
---

Exact model backend not verifiable from final document text alone.

# Image Analysis Implementation Guide

<!-- Source level: level 1 | SOT domain: module-behavior -->

## Purpose and ownership

This guide is for developers building or changing the module. Implementations
are in `src/image_analysis/`; the shared contracts and plugin classes are in
`include/plugins/`. The implementations in scope are Tesseract OCR and YOLOv8
detection—not every capability declared in the shared interface.

## Build composition and dependency modes

[`src/image_analysis/CMakeLists.txt`](CMakeLists.txt) uses
`THEMIS_PLUGIN_IMAGE_YOLOV8` and `THEMIS_PLUGIN_IMAGE_TESSERACT` to decide
whether to create each shared plugin target when that CMake file is configured.
The root CMake orchestration declares both options (default `OFF`) and adds
`src/image_analysis/` when either is enabled.
ONNX Runtime and Tesseract are
searched optionally. When a plugin target is enabled but its native runtime
is absent, CMake still creates the library but initialization fails explicitly;
it does not enable real inference. `HAVE_ONNXRUNTIME` and `HAVE_TESSERACT` are
private compile definitions set only when their respective packages are
found. OpenCV (`core`, `imgproc`, `imgcodecs`) is also optional and enables
`HAVE_OPENCV` for either plugin. A static test library is added when tests are
enabled.

“Plugin initialized” and “ready” are usable-state signals. Failed native
runtime, model, decoder, or configuration activation remains unready.

## Runtime invariants and edge cases

* **Tesseract:** defaults to `eng`; an empty `tessdata_path` is passed as a
  null path to `TessBaseAPI::Init`, which relies on Tesseract's environment or
  system configuration. Inference serializes access to one API instance with
  a mutex. With OpenCV, input bytes are decoded as grayscale. Without OpenCV,
  inference returns an explicit decoder-unavailable error.
* **YOLOv8:** with ONNX Runtime, `model_path` is required and session creation
  failure makes initialization fail. With no ONNX Runtime, initialization also
  fails and inference returns a
  `success=false` result. With OpenCV, images are decoded and resized. Without
  OpenCV, preprocessing rejects the request rather than supplying fabricated
  pixels.
* Both plugins return unsupported-operation errors for `generateEmbedding()`.
  YOLO validates the float rank-3 output layout against configured labels.
* Error results are structured. Encoded input bytes and model dimensions are
  bounded, but execution timeout, model integrity, and request admission remain
  deployment responsibilities.

## Configuration and integration checklist

Use `PluginConfig` (JSON-backed) with documented keys. For YOLO provide a
readable compatible `model_path`; optionally provide a matching one-label-per-
line `labels_path`, `input_width`, `input_height`, `confidence_threshold`,
`nms_iou_threshold`, and `max_detections`. For OCR set `tessdata_path` and
`language` explicitly in controlled deployments; optionally set `page_seg_mode`,
`dpi`, `whitelist_chars`, and `min_confidence`. The plugin headers are the
canonical key definitions:
[`YOLOv8OnnxPlugin`](../../include/plugins/yolov8_onnx_plugin.h) and
[`TesseractOCRPlugin`](../../include/plugins/tesseract_ocr_plugin.h).

When changing result schemas or preprocessing, update the API and operational
docs, add real-backend validation where feasible, and keep the module roadmap
and performance targets honest about pending evidence.

## Focused validation

[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) discovers
[`tests/image_analysis/CMakeLists.txt`](../../tests/image_analysis/CMakeLists.txt) while
tests are enabled. That module CMake file compiles plugin sources into
standalone test executables and enables/links OpenCV, ONNX Runtime, and
Tesseract independently when found. In the dependency-absent configuration
the focused targets do not execute native OCR or ONNX inference. Build the
target `module_image_analysis_test_image_analysis_phase1_focused_focused` and
run the registered CTest case
`test_image_analysis_phase1_focused_ImageAnalysisFocusedTests` to validate
interface/stub behavior. Treat this as contract coverage, not model accuracy,
real inference, or benchmark validation. The separate stress and soak files
use in-process stubs; see [RESEARCH.md](RESEARCH.md).

## Related docs

* [API and result contract](API.md)
* [Module onboarding](MODULE_GUIDE.md)
* [Operational diagnosis](RUNBOOK.md)
* [Current release acceptance state](ROADMAP.md)
