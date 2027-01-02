---
Author: "ThemisDB Team"
Created: "2026-03-12"
Last Updated: "2027-01-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

> WARNING: Historical changelog entries describe implementation state at the time they were recorded.

- Completed the approved internal artifact repository/lifecycle admission slice:
  trained AutoML and fitted forecast payloads are the only publishable kinds.
  Unknown, malformed and metadata-only payloads fail closed, immutable payloads
  are never overwritten, and alias promotion/resolution rejects incompatible
  legacy targets. HTTP maps admission failures to 422.

<!-- Status: current | validated: 2026-12-02 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md · MODULE_EVIDENCE.md -->

# Changelog - Analytics Module

All notable changes to the analytics module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Added
- Added deterministic `HashJoin`/`IntervalJoin` edge and stress fixtures plus
  direct component build/probe benchmarks for #9454. Regression-driven fixes
  length-frame string keys to prevent composite-key collisions and saturate
  interval/retention arithmetic at timestamp extrema, including pruning at
  `INT64_MAX`. These workloads do not establish production consumer wiring or
  representative-hardware performance.
- Exposed authenticated, bounded, tenant-scoped listing of internally created
  training-run metadata at `GET /api/v1/ml/artifacts/training-runs`. The route
  uses the existing artifact-read scope and explicitly marks dataset revision
  references unverified; it does not create or start training runs.
- Added durable tenant-scoped training-run metadata to `ModelArtifactStore`.
  Each run is one BaseEntity, starts Queued, and uses compare-and-swap for
  permitted `JobStatus` transitions. Bounded key-ordered listing uses
  tenant-bound cursors and returns no partial page on corruption or storage
  failure. Focused tests cover transitions, tenant separation, BaseEntity
  fields, restart and listing edge cases; the target builds, but CTest execution
  remains unverified. Dataset revision values remain unverified internal
  references: no authoritative revision provider or HTTP run-creation route is
  wired.
- Added BaseEntity-backed tenant-scoped serving aliases with compare-and-swap
  promotion and exact-version resolution through the authenticated HTTP
  adapter. Storage and handler tests cover restart, stale expectations,
  tenant isolation and tombstoned targets. The initial focused targets compiled,
  but the final stale-expectation edge-case change remains unbuilt and tests have
  not run because unrelated current-worktree compile errors block the rebuild.
- Added focused ForecastModel serialized-snapshot coverage through the existing
  ModelArtifactStore, registered as `ModelArtifactStoreFocusedTests`: the test
  checks one BaseEntity's metadata and payload, a real RocksDB close/reopen,
  and exact prediction parity. Not built or run yet; execution evidence is
  pending.
- Versioned AutoML KNN classification and regression snapshots preserve the
  normalized training matrix, targets, preprocessing and `k`; serving restore
  and BaseEntity-backed RocksDB restart coverage were added.
- Versioned AutoML `LOGISTIC_REGRESSION` snapshots preserve classifier weights,
  biases and preprocessing, including the existing binary regression-proxy
  path.
- Versioned AutoML `GRADIENT_BOOSTING` snapshots preserve regression and binary
  classification stages, their learning rates and preprocessing; multiclass
  classifier snapshots are rejected.
- Versioned AutoML `RANDOM_FOREST` classification and regression snapshots.
  Deserialization validates every tree; serving restoration is covered after
  a real RocksDB restart.

### Changed
- Security hardening (2026-08-19): `ModelServingEngine::loadModel` now supports explicit SHA-256 integrity verification and optional fail-closed enforcement via `ModelServingConfig::require_model_integrity`.
- Security hardening (2026-08-19): `TFServingConfig` switched to secure defaults (`https://`, `verify_ssl=true`) and blocks plaintext HTTP unless `allow_insecure_transport=true` is explicitly configured.
- Reliability hardening (2026-08-19): `LLMProcessAnalyzer::validateResponse` now enforces stricter schema/type/range checks and bounded payload limits for fraud, 5R, and prediction tasks.
- Test coverage extended for integrity verification, insecure transport gating, and strict LLM response validation behavior.
- Module documentation synchronized and validated (2026-07-19): All roadmap artifacts, future enhancements, and API documentation aligned to source-verifiable module behavior.
- Documentation governance: ROADMAP.md, FUTURE_ENHANCEMENTS.md, README.md, ARCHITECTURE.md, SECURITY.md, PRODUCTION_REQUIREMENTS.md, and CHANGELOG.md all updated with current validation date.
- Added MODULE_EVIDENCE.md to document build/test evidence and closure criteria verification.
- Doxygen API documentation verified: 100% coverage across 24 analytics headers; all public APIs documented with @brief, @param, @return, and @code examples.
- Production readiness checklist: All core runtime surfaces and security/failure behavior documented at module level.

## [2.0.0] - 2026-04-12

### Added
- Multi-stream join engine and focused join test coverage for analytics streaming joins.

## [1.9.0] - 2026-03-28

### Added
- Forecasting batch and streaming-oriented enhancements.

## [1.7.0] - 2026-03-09

### Added
- AutoML, external ML integration, model serving, and forecasting integration surfaces.

## [1.6.0] - 2026-02-15

### Added
- CEP checkpointing/backpressure, streaming windows, incremental views, and anomaly detection additions.

## [1.5.0] - 2026-01-10

### Added
- CEP core, process mining integration surfaces, NLP analyzer, diff engine, and distributed analytics.

## [1.0.0] - 2024-01-01

### Added
- Initial OLAP and export foundations for analytics runtime.