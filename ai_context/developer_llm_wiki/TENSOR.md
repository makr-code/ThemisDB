---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Tensor Module Context

## Runtime contract

- TT decomposition validates mode count, zero dimensions, shape overflow,
  input-size equality, finite input values and epsilon range. `eps == 0` is
  the supported exact setting.
- Butterfly application validates mode metadata, rank continuity, terminal
  ranks, overflow-safe core sizes, data lengths and finite core values before
  executing a native or injected transform. Callback fiber-length changes are
  rejected.
- Accelerator checked APIs distinguish successful empty output, invalid
  arguments, backend arithmetic failure and CUDA-to-CPU degraded execution.
  Legacy vector APIs throw for invalid arguments.
- Compression guards do not report unexecuted work as healthy and do not
  synthesize success from a ratio. Compression success requires a payload.
- Ingestion decomposition admission is bounded to 16 active operations.
  Saturation returns an empty train with an explicit `tt_failure` marker.
- Fallback compression is capped at eight non-null configured attempts. The
  cap bounds attempt count, not arbitrary custom-strategy wall time.

## Evidence and remaining gates

Focused coverage is registered in `tests/tensor/` for malformed TT state,
invalid/degraded accelerator outcomes, bounded ingestion admission, payload
semantics and fallback attempt limits. Release sign-off still requires linked
focused CTest results, sanitizer evidence, GPU fault injection where claims
are made, and reproducible release benchmark manifests.

## Canonical sources

- `src/tensor/API.md`
- `src/tensor/OPERATIONS.md`
- `src/tensor/ROADMAP.md`
- `src/tensor/PERFORMANCE_EXPECTATIONS.md`
- `include/tensor/tensor_compression_routing_accelerator.h`
- `include/tensor/tensor_butterfly_operator.h`
- `include/tensor/tensor_error_handling.h`
- `include/tensor/tensor_ingestion_bridge.h`
