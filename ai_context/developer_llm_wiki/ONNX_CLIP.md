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

Exact model backend not verifiable from final document text alone.

# ONNX CLIP — Developer Context

## Scope and source priority

This page summarizes the deterministic reference module in `src/onnx_clip/`
for development work. Canonical behavior is in:

- `src/onnx_clip/onnx_clip_plugin.h`
- `src/onnx_clip/onnx_clip_plugin.cpp`
- `src/onnx_clip/ROADMAP.md`
- `src/onnx_clip/API.md`
- `tests/onnx_clip/`
- `tests/test_onnx_clip_plugin_contract_hardening_focused.cpp`

Root `ROADMAP.md` remains authoritative for release status.

## Runtime boundary

- The module produces deterministic hash/PRNG reference vectors. It does not
  load CLIP weights, decode image pixels, tokenize with a model vocabulary, or
  create an ONNX Runtime session.
- Successful reference results are explicitly marked `degraded=true` with a
  reason. Callers must not admit them as semantic CLIP output.
- Only CPU and AUTO (resolved to CPU) are accepted. Other provider labels fail.
- Initialization and reload stage a candidate state before publication. Rejected
  candidates leave the active state unchanged.
- A requested digest requires a path and available verifier. Missing paths,
  malformed digests, verifier absence, read failure, and mismatch reject.
- Requested mmap loading fails on an unreadable path or mapping error; there is
  no silent mmap fallback.
- Image, text, dimension, batch-chunk, and total-batch bounds fail closed before
  output allocation beyond the configured limit. The reload drain timeout is
  bounded at 30 seconds and exposed through statistics.

## Test and benchmark evidence

Focused CTest coverage exercises normal lifecycle, invalid configuration,
degraded labeling, digest failure, mmap failure, batching, counters, and
reload behavior. `bench_onnx_clip_plugin` measures the actual reference plugin;
the older CPU/backend benchmark targets remain synthetic and cannot be used as
model-performance evidence.

Reference benchmark results establish only host/reference-path overhead. They
do not establish CLIP quality, ONNX Runtime execution, provider placement,
model startup, memory footprint for weights, or semantic retrieval quality.

## Open release blockers

Real learned inference remains blocked on an approved model/license/digest,
model-matched preprocessing and tokenizer, ONNX Runtime dependency policy,
pinned text and image graph contracts, a licensed evaluation set, and named
hardware/provider lanes. Those decisions must precede any attempt to replace
the reference path with an ONNX session.

The host image-analysis manager is declaration-only; a concrete owner and
plugin-ABI integration path must be established before claiming host delivery.
