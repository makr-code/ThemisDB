# Security - Image Analysis Module

**Author:** ThemisDB Contributors
**Created:** 2026-10-31
**Last Updated:** 2026-12-15
**Status:** active
**AI_Used:** true
**AI_Models:** unknown
**AI_Contributor:** OpenAI ChatGPT
**Human_Review:** false
**Human_Author:** ThemisDB Contributors

Exact model backend not verifiable from final document text alone.

<!-- Status: source review: 2026-12-15; security tests not run -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

Report vulnerabilities via the project-level `SECURITY.md` in the repository root.

## Security Scope

This module accepts image bytes and configurable model/label paths. The source review below describes visible controls and limits; it is not a security certification. Optional dependency fallback behavior does not itself establish safety against malformed or resource-exhausting inputs.

## Threat Model

| Threat | Current Mitigation Surface |
|---|---|
| Malformed or oversized image input | Encoded input is bounded to 64 MiB by default (hard maximum 256 MiB); decode failure and decoder absence return structured errors. |
| Missing Tesseract / ONNX Runtime | Compile-time guards produce structured inference errors when the respective runtime is absent. This does not validate real-runtime input handling. |
| Untrusted model or label paths | YOLO passes `model_path` to ONNX Runtime and opens `labels_path` as a file. No path allowlist or model-integrity check is present in the inspected implementation. |
| OCR text used in queries or UI | The plugin returns recognized text; consumers must treat it as untrusted data and apply context-appropriate escaping/parameterization. |
| Resource exhaustion / inference hangs | Input bytes and model dimensions are bounded. Request timeout/cancellation is still absent and remains a blocker for untrusted workloads. |
| Plugin loading / signature verification | The manager header declares verification APIs, but this module build does not compile a manager implementation; no active image-plugin verification control is claimed here. |

## Controls Observed in Source

- Tesseract and ONNX Runtime use compile-time feature guards; absent-runtime inference returns an error result.
- When OpenCV is compiled in, both plugins attempt to decode the provided image bytes and reject decode failures.
- Required-runtime, decoder, model, label, configuration, encoded-input and
  tensor-shape failures leave readiness false or return `success=false`;
  explicit CUDA initialization fails rather than silently claiming CUDA.
- YOLO catches ONNX Runtime exceptions during model creation/inference and returns an error result for those paths.
- These controls do not establish that all malformed inputs, exceptions, model files, or resource-exhaustion cases are safely handled.

## Required Follow-up

- Set and enforce maximum encoded input size, dimensions, and processing budget before production exposure.
- Make the no-OpenCV behavior explicit in build policy or reject encoded-image inference when decoding is unavailable.
- Validate model/label paths and add integrity/authenticity controls before accepting untrusted model artifacts.
- Add malformed-image, oversized-input, dependency-matrix, and failure-path tests against real plugin builds.
- Ensure downstream query and display consumers handle OCR text as untrusted.

## Sources Reviewed

- `src/image_analysis/{tesseract_ocr_plugin.cpp,yolov8_onnx_plugin.cpp,CMakeLists.txt}`
- `include/plugins/{image_analysis_interface.h,image_analysis_manager.h,tesseract_ocr_plugin.h,yolov8_onnx_plugin.h}`

No security tests were executed as part of this review.
