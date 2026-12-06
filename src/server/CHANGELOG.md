---
Author: "ThemisDB Contributors"
Created: "2026-03-12"
Last Updated: "2026-12-05"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

> WARNING: Historical changelog entries describe implementation state at the time they were recorded.

<!-- Status: current | validated: 2026-08-17 -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md -->

# Changelog - Server Module

All notable changes to the server module are documented here.
The format is based on Keep a Changelog.

## [Unreleased]

### Added
- Added authenticated, bounded listing of internally created Analytics
  training-run metadata at `/api/v1/ml/artifacts/training-runs`. It is
  tenant-scoped, uses the artifact-read scope, and reports dataset revision
  references as unverified; no HTTP create or training-start operation is
  provided.
- Added authenticated HTTP alias promotion and resolution at
  `/api/v1/ml/artifacts/{kind}/{model_id}/aliases/{alias}`. Promotion requires
  an explicit expected version (or null for create-if-absent); resolution
  returns verified bytes for the exact target and never falls back. The initial
  handler target compiled, but the final CAS edge-case test has not run; an
  unrelated current-worktree build failure prevents the latest rebuild.

### Changed
- Entity batch PUT/DELETE now use one transaction-managed entity/index write
  path, including canonical OCC markers. Preparation errors remain
  per-operation; a transactional write failure aborts the executable batch.
  Best-effort CDC and geo hooks run only after commit, and batch PUT CDC uses
  the post-encryption entity representation.
- Single PUT's non-ONE logical WAL value and single/batch PUT geo-hook inputs
  now use the post-encryption entity representation. Protected geometry fields
  are not copied into new spatial-index entries. PUT also attempts to remove
  the previous sidecar from its transaction preimage before indexing the new
  representation; this remains best-effort and non-transactional. Single
  DELETE now passes its transaction JSON preimage to the post-commit geo hook.
- **Breaking: LoRA push receiver removed.** `LoRAApiHandler` no longer handles
  `POST /api/v1/lora/receive`; authorized requests to it return 404. The
  standalone `AdapterSyncManager` sender and in-memory sharding distribution
  implementation have also been removed. There is no migration or compatibility
  path; Raft-bound adapter distribution remains unimplemented and is not
  available.
- **LoRA snapshot tenant boundary** — the direct handler rejects dataset-backed
  training without a verified tenant; regeneration fails closed because the
  adapter registry is not tenant-scoped. The HTTP server training/job routes
  remain unavailable. A tenant namespace does not authorize an operation.
- New endpoints:
  - `GET /api/v1/llm/lora/jobs/{job_id}`: real job state.
  - Admin: `POST /api/v1/llm/lora/adapters/{id}/regenerate` → `regenerateAdapter()`.
  - Admin: `DELETE /api/v1/llm/lora/snapshot-pins/{lease_id}` → `releaseSnapshotPin()`.
- `LoRAApiHandler::setRequestAuthorizer()` delegates auth to the server. Without an authorizer, admin endpoints answer 403 (fail closed).
- `/status` includes `latest_job`.
- Server wiring (`HttpServer` routing and construction in `main_server.cpp`) is still pending, so these routes are not reachable from the running server yet.
- Documentation governance sync: README, ARCHITECTURE, SECURITY, CHANGELOG, and PERFORMANCE_EXPECTATIONS aligned to source-verifiable server behavior.
- Performance expectations updated from mixed network/security proxy mapping to explicit benchmark symbols from bench_api_endpoints.cpp and bench_stream_protocol.cpp.

## [2.0.0] - 2026-08

### Fixed
- **noexcept build-blocker cleanup (2026-08-17)** — A-5 ThreadSanitizer cleanup pass resolved all remaining noexcept-related build blockers on `develop`.

### Added
- **Phase 5-S01: Wire-protocol retry with exponential backoff (Q3 2026)** — configurable `max_retries`, `base_delay`, global budget cap, and optional jitter; retry eligibility gating (kTransient only; kFatal/kInvalidArg fail-fast); per-request retry-count tracking with thread-safe reset; concurrent sessions validated (2 threads × 8 retries). 16 deterministic WSR test cases in `tests/server/test_server_phase5_hardening.cpp`. Canonical source: `src/server/ROADMAP.md` §Phase 5.
- **Phase 5-S02: HTTP timeout + graceful-shutdown drain (Q3 2026)** — per-request deadline enforcement (kTimedOut on overrun); graceful-shutdown state machine (kRunning → kDraining → kStopped); idle-connection and keepalive-timeout recycling semantics. 12 deterministic HST test cases in `tests/server/test_server_phase5_hardening.cpp`. Canonical source: `src/server/ROADMAP.md` §Phase 5.
- **Phase 1 Security/Auth Hardening (Q2 2026)** — route-by-route auth gate audit complete; API contract frozen at `include/server/server_api_contract.h` (§2 Auth Gate Contract, §6 Error Taxonomy, §8 Threading Guarantees); all 12+ error classes documented with fail-closed semantics. Canonical source: `src/server/ROADMAP.md` §Phase 1.
- **Phase 4 contract hardening test suite (Q2 2026)** — SCH-01..SCH-20: 20 deterministic GTest cases in `tests/server/test_server_contract_hardening_focused.cpp` covering auth, retry, timeout, rate-limit, and protocol contracts (including SCH-15 distributed backend fail-closed, SCH-17..SCH-20 protocol/quorum fault injection). Canonical source: `src/server/ROADMAP.md` §Phase 4.
- **39 focused SRV-01..SRV-39 tests** — retry exhaustion/backoff (SRV-01..08), timeout edge cases (SRV-09..16), graceful-shutdown ordering (SRV-17..24), fault-recovery (SRV-25..31), chaos/failure injection (SRV-32..39); all registered `release_critical;server;phase1`.
- **8 benchmark release gates SVR-01..SVR-08** — `benchmarks/server/bench_server_hotpaths.cpp`; Wave-7 latency baselines (read p99≤200µs, write ≥80k ops/s) confirmed with no regressions from retry/timeout logic.

## [1.9.x] - 2026

### Added
- broader server runtime hardening across request lifecycle, protocol sessions, and reliability paths.

## [1.5.x] - 2026

### Added
- HTTP/3, MCP, extended rate-limiting, and expanded server runtime surfaces.

## [1.0.x] - 2024-2025

### Added
- foundational HTTP server, middleware, and API endpoint runtime infrastructure.