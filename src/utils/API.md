---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot; OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../include/utils/audit_logger.h"
  - "audit_logger.cpp"
  - "../server/http_server.cpp"
  - "../../cmake/ModularBuild.cmake"
  - "../../tests/audit/CMakeLists.txt"
  - "../../benchmarks/CMakeLists.txt"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Utils API Contracts

## Audience and source of truth

This page is an integration map for consumers of the public
[`include/utils`](../../include/utils/README.md) headers. The header declaration
and implementation define the exact signature and behavior; this summary does
not supersede them. Internal `.cpp` files under `src/utils` are not public API.

## Main interface groups

| Group | Public entry points | Contract and caller responsibility |
|---|---|---|
| Privacy | `PIIDetector`, `IPIIDetectionEngine`, `PIIStreamScanner`, `PIIPseudonymizer` | Findings include type, value, offsets, confidence, and engine identity. Validate results and distinguish errors from no findings; configure streaming lookahead for cross-chunk spans. |
| Audit and logs | `AuditLogger`, `Logger`, `SagaLogger` | Use the dedicated helpers for structured/audit events. `AuditLogger::logEvent` is synchronous and does not return a persistence result; follow its concrete error and shutdown contract rather than assuming enqueue/flush semantics. |
| Crypto and keys | `HKDFHelper`, `HKDFCache`, `LEKManager`, `VCCPKIClient` | Keep key-provider and storage lifetimes valid. Validate all result flags; key retrieval and configured signature verification can fail. |
| Compression | `zstd_*_safe`, `lz4_*_safe`, streaming Zstd classes | Prefer `Result`-based APIs. Validate encoded sizes, decompression bounds, and codec availability. LZ4 block decoding also requires the original size. |
| Runtime | `ThreadPool`, `ThreadPoolManager`, `RateLimiter`, connection pools | Handle rejected submissions, exhausted capacity, and timeout returns. Stop/join owned workers during shutdown. |
| Data and time helpers | `BloomFilter`, `ConsistentHash`, SIMD/geospatial helpers, `CronParser`, timestamp utilities | Follow each header's input constraints and synchronization guarantees; do not infer thread safety across unrelated helpers. |

## Important edge behavior

- `PIIDetectionEngineFactory::createSigned` requires signature metadata and
  successful PKI verification. The current factory recognizes `regex` and
  `ner`; see [`EMBEDDING.md`](EMBEDDING.md) for the advertised-but-not-
  instantiable embedding name.
- `PIIDetector` catches individual engine exceptions and logs them before
  merging remaining findings. A direct detector result may therefore be
  incomplete after an engine failure. `PIIStreamScanner` has a separate
  fail-closed exception contract; select the API based on the caller's
  fail-open/fail-closed requirement.
- The safe Zstd/LZ4 APIs return explicit success/error values. Legacy
  vector-returning wrappers can return an empty vector on failure or when the
  optional codec is unavailable.
- A `RateLimiter` request for non-positive tokens is a no-op according to its
  header contract. Requests larger than the burst capacity cannot succeed;
  bounded acquisition can return false on timeout.
- `ThreadPool::submit` returns false when stopped or when queue capacity is
  not available within the requested wait. Do not silently discard that
  result.
- `AuditLogger::logEvent` does not propagate failures to callers. When
  encryption is enabled, a missing provider or encryption failure rejects the
  event and never writes plaintext; callers must monitor the emitted safe
  diagnostic on stderr because the interface has no persistence result. These
  diagnostics are not appended as unencrypted, unchained audit records.
- The traced `AuditLogger` implementation has no event queue or asynchronous
  batching: request/auth/index/export producers perform serialization,
  optional encryption, signing, chain calculation and primary append inline,
  followed by optional SIEM forwarding. `max_queued_events` caps lifetime
  `entry_count`, not queue depth. Signing failure is not retried; the record is
  still persisted with `signature.ok=false`. With encryption enabled the
  signature input is SHA-256 of `iv || ciphertext || tag`, not the timestamp,
  category, chain or signature metadata; plaintext mode signs serialized JSON.
  These are source behavior observations, not runtime test results
  ([implementation](audit_logger.cpp)).
- Audit persistence and verification diagnostics identify the affected audit
  backend with a constant path-free label. Configured directory and filename
  components are never included in externally visible errors, including paths
  using mixed POSIX/Windows separators.
- Audit chain updates are serialized with the primary append and follow a
  successful append. The log and chain-state files are not an atomic crash
  transaction; a crash between their writes requires integrity investigation.
- A successful `ofstream::flush()` is not a stable-storage durability guarantee.
  Production leaves fsync disabled; when enabled, the platform sync result is
  ignored. Chain-state save/flush errors and secondary stream errors are not
  propagated, and a chain-state update can fail after the primary append.
  Optional SIEM forwarding is synchronous best effort without a durable retry
  queue. Do not promise durable persistence or delivery from these behaviors
  ([append and chain-state paths](audit_logger.cpp)).
- `AuditLogger::generateComplianceReportWithEntries` returns the report and
  matching chronological records from one locked file scan. Its range is
  `[from, to)`, while chain verification covers the full log; the existing
  `generateComplianceReport` contract remains available unchanged.
- In modular builds, `AuditWaveCIntegrityExportFocusedTests` covers the
  bounded audit regressions; `AuditWaveCIntegrityExportLoadTests` runs the
  concurrent and high-volume cases with the `soak` label
  ([registration](../../tests/audit/CMakeLists.txt)). `audit_logger.cpp` is
  built into `themis_security`; the audit handler is part of server sources.
  Registration is not execution evidence: no runtime tests were run in this
  trace. A benchmark named for governance/high volume may use a separate writer
  and is not automatically production-`AuditLogger` performance evidence
  ([modular targets](../../cmake/ModularBuild.cmake),
  [benchmark registrations](../../benchmarks/CMakeLists.txt)).

## Error and compatibility policy

Utility failures are represented per API as an error result, exception,
boolean/optional return, diagnostic context, or legacy empty value. Consumers
must not assume one uniform error mechanism. The common taxonomy and
diagnostic helpers are declared in
[`error_contracts.h`](../../include/utils/error_contracts.h); check the
individual header for exact categories and recoverability.

Shared public contracts are consumed broadly. A behavior change requires
focused regression coverage and documentation of compatibility impact; do not
add an undocumented fallback that hides configuration, storage, key, or
resource errors. See [`IMPLEMENTATION.md`](IMPLEMENTATION.md) and
[`MODULE_GUIDE.md`](MODULE_GUIDE.md).
