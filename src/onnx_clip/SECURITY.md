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

# Security — ONNX CLIP Reference Backend

Exact model backend not verifiable from final document text alone.

## Scope and trust boundaries

This assessment describes the live implementation in
[`onnx_clip_plugin.cpp`](./onnx_clip_plugin.cpp), not a future ONNX inference
runtime. The plugin accepts config and caller-controlled byte/text inputs,
returns deterministic hash/PRNG vectors, and may read or map a configured file.
It does not decode images, execute model operators, authenticate callers,
authorize index access, enforce rate limits, persist vectors, or export audit
events.

The host application remains responsible for authorization, request-size
limits, vector-store access, retention, privacy review, and incident logging.
See [`TRUST.md`](./TRUST.md) for a boundary-by-boundary trust model.

## Current risks and controls

| Risk | Current behavior | Required control / limitation |
|---|---|---|
| Large/untrusted payloads | The image path accepts opaque byte vectors and text is tokenized in memory. Hard and configurable limits reject excessive bytes, dimensions, and total items before normal output work. | Keep host/API quotas below the configured plugin limits; plugin checks are not authentication or admission control. |
| Oversized output allocation | Dimension and batch chunk size are capped, but accepted batch results still allocate per item. Chunking does not make total result storage constant. | Validate total request allocation at the host and set `limits.max_batch_items` for the deployment. |
| Model path substitution | A configured file may be read for hashing or mapped read-only. Mapping does not make the file trusted and its bytes are not used in inference. | Use immutable, access-controlled paths and an artifact digest from a trusted deployment source. |
| Digest check bypass | Digest checking requires a valid path and 64-character expected digest. OpenSSL builds compute SHA-256; non-OpenSSL builds require the injected `ModelHashFn`, otherwise activation fails. | Hardened builds must ensure an active verifier and test the actual build configuration. |
| Misleading model/backend labels | `model.name` is reported as a label. `AUTO` selects CPU; other backend enum values reject activation and no provider is executed. | Do not infer model loading, provider use, or semantic capability from labels or `isReady()`. |
| Sensitive input-derived data | Outputs are deterministic and depend on input bytes/text; repeated inputs yield repeatable vectors. | Treat derived vectors and inputs under the host's data-classification, access, encryption, and retention policies. Do not claim anonymity or non-biometric status. |
| Reload timeout ambiguity | `reloadModel()` publishes a valid new state before waiting for old requests. A drain timeout returns false after the new state is active. | On false, inspect statistics/config before deciding whether to roll back. |

## Integrity and file handling

`model.expected_sha256` is compared byte-for-byte with the computed or injected
digest. When OpenSSL is enabled, unreadable files or mismatches fail
initialization/reload. Without OpenSSL, a registered `ModelHashFn` can provide
the digest; if none is registered, candidate activation fails.
There is no signature, trusted manifest, format validation, or provenance
check.

`enable_mmap_loading` requests a read-only mapping for a non-empty path on the
implemented POSIX/Windows code paths. Mapping failures are ignored and
initialization can still become ready. The mapped pointer is not connected to
an inference session. Do not treat mmap success as a model-validity or security
check.

## Incident handling

If an expected digest fails, keep the plugin out of traffic and verify the
artifact and digest through the trusted deployment pipeline; do not turn off
verification as an availability workaround. If a non-OpenSSL deployment has
no callback, classify that as a configuration-control failure when integrity
verification is required.

For suspected path replacement, preserve deployment metadata and host
filesystem/audit evidence, then replace the file only through the approved
artifact deployment process. For possible input/vector exposure, follow the
host service's privacy/security incident process; the plugin itself cannot
identify callers or determine whether stored vectors were accessed.

On `reloadModel()` returning false, check `getStatistics()` because a
post-publication drain timeout leaves the new state active. To revert, use the
saved prior config in another reload and verify the resulting model label,
dimension, and readiness.

## Changes requiring security re-review

Introducing actual ONNX model execution changes the risk surface. Reassess
model provenance and operator execution, graph/resource limits, image
decoder/preprocessing behavior, tokenizer bounds, provider isolation,
concurrency, reload rollback, and output sensitivity. Require tests against
real model files and update [`TRUST.md`](./TRUST.md),
[`RUNBOOK.md`](./RUNBOOK.md), and [`OPERATIONS.md`](./OPERATIONS.md) with the
implementation.
