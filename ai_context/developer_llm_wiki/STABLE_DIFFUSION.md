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

# Stable Diffusion Context

## Canonical Sources

Runtime behavior is defined by `src/stable_diffusion/`, the public contracts in
`include/stable_diffusion/` and `include/plugins/image_generation_interface.h`,
focused tests under `src/stable_diffusion/tests/` and `tests/stable_diffusion/`,
and the release benchmark under `benchmarks/stable_diffusion/`.

## Current Runtime Boundary

- `SDPlugin` owns policy screening, request validation, PNG encoding, provenance and counters.
- Native inference is optional. Enabling `THEMIS_ENABLE_STABLE_DIFFUSION` without the
  stable-diffusion.cpp library fails CMake configuration.
- Stub/test output is valid only as explicitly degraded execution. Plugin readiness/statistics
  expose `backend_mode` and `degraded`; a non-empty model request cannot initialize a stub
  strategy.
- Unsupported model capability, sampler, ControlNet, LoRA, img2img, mask, digest, policy-file,
  step, CFG, strength, dimension, channel, or RGB-buffer state fails before inference.
- Bounded local loops exist, but serving queues, deadlines, cancellation, tenant quotas, and
  rate limiting are not implemented by this module.

## Evidence Gaps

- No executed pinned native-model E2E, soak, compatibility, memory, or image-quality report is
  claimed.
- Proxy benchmarks measure PNG/serialization only and cannot qualify native inference.
- Server integration and loadable PluginManager ABI publication remain unverified.
- Repeated native initialization loses the previous live context on failure and requires
  lifecycle hardening before host replacement can claim rollback.

## Reproducible Gates

- Focused CTest: `ctest -R "SDPlugin(Focused|Registrar)Tests|StableDiffusionFocusedTests" --output-on-failure`
- Native E2E requires a valid `THEMIS_SD_E2E_MODEL_PATH` and a compatible linked backend.
- Benchmark publication requires at least five repetitions plus environment, model digest,
  backend revision, p50/p95/p99, RSS/VRAM, and failure-count evidence.

See `src/stable_diffusion/ROADMAP.md`, `PRODUCTION_REQUIREMENTS.md`, and
`PERFORMANCE_EXPECTATIONS.md` for the release gate state.
