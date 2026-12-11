---
Author: "ThemisDB Contributors"
Created: "2026-05-31"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.
>
> Historical changelog entries describe implementation state at the time they
> were recorded.

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

# Changelog - Tensor Module

All notable changes to the tensor module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Added
- Added tenant-scoped `POST /api/v1/tensor/index/add` and
  `POST /api/v1/tensor/index/search` ingress for startup-declared indexes.
  The host injects its manager; tenant selection is derived from trusted server
  identity, and snapshot persistence remains tied to clean-shutdown flush.
- Added `ITensorStorageBackend::visitPrefixSnapshot()` and
  `AdapterRepository::forEachAdapterSnapshot()` for bounded, cancellable
  tenant-scoped streaming from one consistent backend view. The opt-in
  projection publisher streams decoded adapters into its graph and accepts
  configurable storage, elapsed-time, cancellation, aggregate decoded-train,
  and per-record decoded-train limits. Focused boundary and cancellation tests
  are source-only and have not been built or run; peak RSS remains unmeasured.
  The snapshot publisher decodes borrowed backend views without staging an
  intermediate serialized vector. `setFingerprintGraph()` now hydrates from
  one bounded atomic snapshot into a staging graph, avoiding separate list/get
  reads and a complete intermediate vector of decoded trains. Its focused
  source regression has not been built or run.
- Dream-Mode manifest finalization with canonical-schema validation, mandatory
  decision/rationale/approval references, stored-evidence consistency checks,
  and fail-closed audit rejection (#6850). This does not activate production
  behavior or authenticate approvers. Run creation now rejects negative seeds
  so finalized manifests can satisfy the schema's nonnegative seed constraint.

### Changed
- `TensorIndexManager::createIndex(dim > 0)` now applies the
  dimension-derived HNSW/HYBRID/TENSOR_TRAIN route. HNSW and HYBRID use
  `HnswTTBridge`, TENSOR_TRAIN uses the flat TT index, and route-specific
  persistence selects `.htb` versus `.ttidx`. TIM-29 through TIM-32 verify
  route registration, HNSW snapshot round-trip, route ambiguity rejection,
  and dual-snapshot deletion. TIM-29 through TIM-34 verify these paths; no
  build or C++ tests were run.
- The server startup status now identifies the tensor-index subsystem as
  TT/HNSW rather than flat-TT-only; actual per-scope index creation remains
  delegated to `TensorIndexManager`. `tensor_index.indexes` declarations may
  now create or restore tenant/collection/field scopes during server startup.
- `HnswTTBridge` now falls back to a complete TT-store scan when HNSW search
  fails and includes entries that could not be inserted into the graph in
  normal candidate retrieval. Removing these fallback-only entries and
  reporting the layer size now remain consistent when an HNSW graph exists.
  Concurrent search accounting uses an atomic counter. Incompatible
  first-core dimensions are rejected before HNSW access. `.htb` loading now
  bounds untrusted counts and payload sizes, validates TT rank chains and
  duplicate IDs, cross-entry mode shapes, and TT rank chains, and preserves
  the current index on invalid input. HTB-10 through HTB-22 are source
  regressions; no build or C++ tests were run.
- `themis_tensor` and tensor test targets now omit source files already compiled into static owners or eligible shared owners. Shared owners require Windows auto-export or non-hidden C++ visibility on other platforms. The module owner link is private; controlled by `THEMIS_TENSOR_DEDUP_OWNER_SOURCES` (default `ON`). CMake Tools built `themis_tensor`, four focused Tensor test targets, and `test_tensor_recompress`; the recompress target now links `tensor_compaction_filter.cpp` directly. CTest execution remained blocked by CMake Tools build-process failures; non-exporting shared-library overlap remains unresolved.
- Registered `themis_tensor` independently of `THEMIS_BUILD_ENTERPRISE_PLUGINS` and before tests/benchmarks, so guarded tensor test registrations see the module target. No configure, build, or test was run for this change.
- Documentation now distinguishes implemented tensor behavior from planned requirements and historical benchmark claims; added current C++17 build/test guidance and marked unverified benchmark snapshots as historical.
- Documentation governance sync: README, ARCHITECTURE, SECURITY, ROADMAP, FUTURE_ENHANCEMENTS, AUDIT, and PERFORMANCE_EXPECTATIONS aligned to source-verifiable module behavior.
- Performance expectations updated to explicit verified benchmark symbols from tensor fingerprint graph, tensor fingerprint, and tensor dedup benchmark suites.
- Hardened `TensorCoreStorageBridge` fail-closed behavior: backend `put()` exceptions are now converted to `ERR_STORAGE_TRANSACTION_FAILED` results, and `getRaw()` now returns `nullopt` when backend `get()` throws.
- Hardened `FlatTensorIndex::load()`: `.ttidx` input is treated as untrusted (bounded counts, overflow-checked core sizes, TT rank-chain validation, duplicate-ID rejection); on any failure the previous contents are kept and no exception escapes.
- `TensorIndexManager::createIndex()` now honours `max_rank`/`epsilon` via the new `createFlatTensorIndex()` factory and returns `nullptr` for epsilon outside (0, 1); the concurrent-create gate now uses an atomic compare-exchange loop.
- Removed the `#include "tensor/tensor_index.cpp"` from `tensor_index_manager.cpp`; `tensor_index.cpp` is now listed in every source list that compiles the manager.
- The `main_server.cpp` tensor-index bootstrap now injects its live decomposition and RocksDB core-storage bridges into the server's `ToolboxRegistry` when `tensor_index` is configured.

## [2.1.x] - 2026

### Added
- tensor index/bridge/graph hardening improvements.

## [2.0.x] - 2025-2026

### Added
- expanded tensor bridge, fingerprint graph, and structural helper surfaces.

## [1.x] - 2024-2025

### Added
- foundational tensor index and bridge infrastructure.