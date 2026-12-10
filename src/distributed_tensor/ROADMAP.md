# Distributed Tensor Module Roadmap

**Last Updated:** 2026-12-10
**Source level:** Level 1 — module implementation
**SOT domain:** module-behavior
**Canonical references:** `src/distributed_tensor/CMakeLists.txt`, `include/distributed_tensor/local_projection_publisher.h`, `include/distributed_tensor/shard_rpc_fragment_fetcher.h`, `include/sharding/shard_artifact_fragment_store.h`, `include/sharding/shard_rpc_client.h`, `include/sharding/shard_rpc_server.h`, `src/sharding/shard_artifact_fragment_store.cpp`, `src/sharding/shard_rpc_client.cpp`, `src/sharding/shard_rpc_server.cpp`, `src/server/lora_api_handler.cpp`, `src/server/http_server.cpp`, `proto/sharding/shard_rpc.proto`, `src/main_server.cpp`, `cmake/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/server/CMakeLists.txt`, `tests/server/test_api_integration.cpp`, `tests/server/test_lora_api_handler_focused.cpp`, `tests/tensor/CMakeLists.txt`, `tests/tensor/test_adapter_repository_snapshot.cpp`, `tests/distributed_tensor/CMakeLists.txt`, `tests/epic3_distributed_tensor/CMakeLists.txt`, `tests/integration/CMakeLists.txt`, `tests/sharding/CMakeLists.txt`, `tests/sharding/test_shard_transfer_grpc.cpp`, `benchmarks/CMakeLists.txt`, `benchmarks/distributed_tensor/CMakeLists.txt`, `benchmarks/epic3_distributed_tensor/CMakeLists.txt`
**Related:** Issues #7341, #7414

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: unknown
Exact model backend not verifiable from final document text alone.
-->

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Source inventory reconciled: 2026-10-31 -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->
<!-- Rollout Plan: ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §4 (Phases A–D) -->

## Current Status

The current module target is `themis_distributed_tensor`, built from the source
list in `src/distributed_tensor/CMakeLists.txt`. It declares ten public headers.
The target publicly requests `cxx_std_20`, matching the `std::span` API in
`tensor_storage_strategy.h`; CMake consumers linking the target inherit the
requirement, and direct header consumers must compile as C++20. Local CMake
files register three focused test executables and
one in-process benchmark under `tests/distributed_tensor/` and
`benchmarks/distributed_tensor/`. Separately, `tests/CMakeLists.txt` adds
`tests/epic3_distributed_tensor/`, whose CMake registers the EPIC 3
phase/contract sources. No distributed-tensor soak is registered under
`tests/integration`: the former in-process stub-only source was removed because
it exercised no production transport. A focused ShardRPC gRPC/mTLS
fragment-fetch test is conditionally registered as `ShardTransferGrpcTests`
under `tests/sharding/`; its original case uses a test reader. An additional
source case stores tenant adapters through `AdapterRepository`, closes and
reopens RocksDB, reloads the records to build a fixture fingerprint graph,
then publishes and retrieves its summary through mTLS and the manifest-bound
adapter; graph validation is included when the query and LLM module targets
are available. The two `ShardFragmentGrpc.*` tests passed 2/2, the complete
test executable passed 8/8, and `ShardTransferGrpcTests` passed 1/1 in CTest
on 2026-11-24. This fixture path does not exercise production host
configuration or a distributed-tensor soak.
A versioned principal/shard/artifact RocksDB mapping
and opt-in `main_server.cpp` startup are implemented in source. A local
single-shard publisher atomically persists the payload fragment, local manifest,
remote-readable manifest record, and first-publication catalog timestamp.
Consumers can enumerate a bounded, tenant-scoped catalog over authenticated
mTLS and apply a freshness window before fetching an artifact. Identical
publication retries do not refresh the original timestamp. Publications made
before catalog timestamps existed are intentionally undiscoverable and must be
republished as new artifacts. A durable revoke contract now stops local/mTLS
reads and catalog discovery for the projection and manifest IDs, without
cluster-wide propagation or revocation of consumer-held copies. An opt-in
`main_server.cpp` startup publisher now loads and validates one configured
tenant's adapter records, builds the fingerprint graph, and publishes one
configured query projection when the ShardRPC adapter target is linked. The
ShardRPC listener starts only after publisher validation and publication
succeed. The source snapshot is recorded as an explicit operator label; no
exact source revision is inferred. The
server link is independent of test-target registration, so production wiring
does not disappear when focused sharding tests are disabled.
`AdapterRepository::loadAdaptersSnapshot()` now reads the tenant's keys and
serialized adapter records from one backend point-in-time view; unsupported
backends and malformed records fail closed. Continuous producer updates,
cluster-wide revocation, and multi-shard publication remain open. The
snapshot regression passed when manually compiled and linked into the Linux
gRPC test executable, and its separate tensor test target built and passed
CTest 1/1 with 2/2 registered GoogleTests in an isolated Windows Debug modular
configuration. That Windows result alone did not verify Linux gRPC linkage;
the separate mirrored-source Linux modular target and CTest pass are recorded
below. The monolithic core remains unverified.
The host's shared startup publication function now has a RocksDB-backed
concurrent-mutation fixture comparing every published candidate against
complete old/new tenant projections. A manually compiled excerpt passed five
iterations; CMake regeneration remains unverified. A separate Windows
Debug/degraded-development host-process run verified that an authenticated
HTTP tensor mutation is picked up by the private periodic refresh worker and
that the resulting artifact is readable over mTLS with a verified payload
digest. See `TEST_EVIDENCE_COLLECTION.md` for the precise scope and limits.
The snapshot regression now also contains corrupt-record retention and retry
assertions, but those additions are not yet built or run; publication-commit
failure and private-worker failure behavior remain separate open gates.
A versioned
adapter-similarity graph projection and fail-closed planner validation are
source-implemented and were built and exercised by the focused mTLS test. The
new local catalog regressions passed 6/6 in the Windows Debug executable.
On 2026-12-06 the manually linked Linux gRPC executable passed 14/14 tests,
including the adapter snapshot concurrency regression. An initial run had one
transient Raft mTLS failure; the isolated case and a complete rerun passed.
The separate adapter snapshot tensor target was discovered, built, and passed
CTest 1/1 in an isolated Windows Debug modular configuration. The Linux gRPC
target built from a fresh mirrored source tree and passed its registered
`ShardTransferGrpcTests` CTest 1/1 in a modular Debug/diagnostic configuration;
the monolithic source-list changes remain unverified.
The RocksDB fragment-store
regressions also built and passed in `ShardTransferStoreTests` on 2026-11-24.
A Linux-only `TensorFragmentProcessRecoveryTests` regression now exercises a
fresh subprocess that exits immediately after a successful fragment, manifest,
and catalog batch commit, followed by parent-process reopen and identical
retry. See `TEST_EVIDENCE_COLLECTION.md` for execution evidence and limits;
this is not production-profile or storage-media power-loss validation.
On 2026-12-07, the default RocksDB transaction write policy was changed to
`WriteCommitted` so startup/publication sync faults use the policy for which
atomic commit and idempotent retry behavior is verified. `putBatch()` now
calls `rollbackWithStatus()` after commit uncertainty and continues to require
caller reconciliation by immutable artifact ID. The focused
`CommitSyncFailureRecoversAtomicPublicationAndAllowsRetry` GoogleTest passed
1/1 under the default policy. The complete Windows store CTest passed 12/15
tests; three unrelated teardown cases reported a Windows file-lock cleanup
error, while all seven fragment-store cases passed. Default WriteUnprepared
recovery is therefore no longer a claim or requirement for the safe default
path. The authenticated host-mutation E2E is now verified; production-profile
and power-loss validation remain open.
`themis_server` also built with
the ShardRPC adapter linked while `THEMIS_ENABLE_HTTP_SERVER=OFF`. A local
minimal-profile host run with a fresh persisted query/peer adapter pair then
published a projection; an external mTLS gRPC client listed the tenant-scoped
catalog entry and fetched both manifest and payload, verifying frame metadata,
payload size, SHA-256 binding, and wrong-shard rejection. This was a Windows
Debug/degraded-development run, not a production profile. A separate
controlled Ctrl+C run exited with code 0 after stopping ShardRPC, gRPC, and
RocksDB cleanly. The principal/tenant mismatch path was also verified to fail
startup without publishing. Production-profile behavior, power-loss durability, source mutations racing
host startup, and partial publication failure remain unverified. The adapter snapshot itself passed
concurrent-update/reopen Linux CTest 1/1 on 2026-12-06. On that date the
integrated stale `loadRemote()` rejection
assertion passed in the manually linked executable and the fresh modular Linux
CMake target; the full manual executable passed 14/14 and the registered CTest
passed 1/1. This was a Debug/diagnostic mirror build, not a production profile.
A controlled Windows
Debug/degraded-development listener-bind failure after publication returned
exit code 1, but a publisher-disabled restart of the same database still
listed the committed artifact over mTLS and fetched its manifest and payload,
verifying frame metadata and manifest-bound SHA-256 after clean close/reopen.
This verifies post-failure local artifact retention and retrieval, not
power-loss durability. An ungraceful process restart served the same artifact
and hashes, and a further publisher restart retained the original catalog
timestamp. The
benchmark parent configuration adds
`benchmarks/epic3_distributed_tensor/` and its placement, integrity, recovery,
retrieval, partial-refit, and summary-first sources. The separate private
integrity test and benchmark are registered only when OpenSSL Crypto is found.

Historical validation note (2026-10-31): a diagnostic configure stopped at
`cmake/Dependencies.cmake:727` because `fmt` was unavailable. That attempt
generated no targets and is superseded for the focused paths by the
2026-11-24 Linux validation:

- `cmake --build build-linux-raft-grpc --target test_shard_transfer_store --parallel 6` — passed.
- `ctest --test-dir build-linux-raft-grpc -R "^ShardTransferStoreTests$" --output-on-failure` — passed, 1/1 CTest test.
- `cmake --build build-linux-raft-grpc --target themis_server --parallel 6` — passed; compile/link evidence only, not a production startup test.
- Manual Linux WSL minimal-profile startup smoke with the opt-in publisher — published artifact `tspj1-524ac927fe0140255f04d6d3d9de9ec54f0b60d06ef605190e8e7e11a1c7e677`; a separate helper reopened RocksDB after process exit and read the manifest plus nonempty fragment. The build had HTTP/HSM disabled and used explicit HSM-stub opt-in; no graceful shutdown, power-loss, production-profile, or host RPC-client test is claimed.
- `./build-linux-raft-grpc/bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc --gtest_filter="ShardFragmentGrpc.*"` — passed, 2/2 tests.
- `./build-linux-raft-grpc/bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc` — passed, 8/8 tests.
- `THEMIS_CTEST_EMIT_TEST_OUTPUT=1 ctest --test-dir build-linux-raft-grpc -R "^ShardTransferGrpcTests$" --output-on-failure` — passed, 1/1 CTest test on retry; the first attempt timed out at 90 seconds.
- The changed test translation unit compiled from its existing `compile_commands.json` entry and linked using the generated Ninja link command. A standard CMake rebuild was stopped after regeneration expanded the target to 731 actions (8 had started).
- On 2026-12-06, the updated Linux gRPC test executable was linked by invoking
  the generated Ninja link rule with
  `/tmp/themis-adapter-manifest-command.o` inserted before
  `cmake/libthemis_core.a`. The focused catalog/manifest filter passed 3/3 and
  the later full executable, including the snapshot regression, passed 14/14
  after an isolated rerun of one transient Raft mTLS failure. CMake regeneration
  stalled on WSL Plan9-filesystem I/O; this manual link does not verify the
  regenerated Linux gRPC target, monolithic source list, server build, or CTest
  registration. The separate Windows snapshot-test CMake result is recorded in
  `TEST_EVIDENCE_COLLECTION.md`.

No full module suite, benchmark, production-profile startup, or soak test
was run. Source registration and this focused evidence do not establish
production enablement or release readiness.

The source inventory establishes implementation surfaces, but not production
enablement, release readiness, or measured runtime behavior. Phase labels and
gate targets below remain planning/status records unless backed by current
source and separately verified evidence.

**Integrity/training source caveat:** The active library target now uses
OpenSSL EVP SHA-256 when OpenSSL Crypto is found at configure time and fails
closed otherwise. It accepts only SHA-256 and uses versioned, length-prefixed
receipt inputs with sorted shard IDs; hashing does not authenticate a producer.
`ArtifactManifest::compute_manifest_hash()` remains a separate
non-cryptographic checksum, and the nested integrity implementation is still
outside the target. No build or test was run for this change by request.
`TensorTrainingCoordinator` executes registered worker callbacks synchronously
in-process; it does not provide networked or distributed worker coordination.
Its public state is now synchronized, with single-flight job execution,
cooperative cancellation, and worker snapshots. New focused concurrency tests
are source-only; build, runtime, and TSan validation remain pending.

**Tensor-Update Rollout Track**: dynamic tensor-update infrastructure is staged across four
phases (A–D) in `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md` (issue #5468). Phase A
(manifest schema + advisory-only policy) is complete. Phase B (delta log + partial refit)
targets Q3 2026. Phase C (shard summary coordination) targets Q4 2026. Phase D (optional
acceleration) targets 2027+.

**Module readiness**: the module implementation and test/benchmark source
registrations are present. Phase 3/4 pass status, benchmark evidence,
acceptance, and production enablement require execution evidence and remain
unverified. Representative-hardware performance and production sign-off remain
pending.

## In Progress

- [~] EPIC 3 documentation-governance alignment across roadmap/future/audit files (Target: Q3 2026)
- [~] phase-gate acceptance criteria definition for distributed test/benchmark readiness (Target: Q3 2026)
- [~] Phase 5: Adapter-Distribution & Sharding-Kopplung — LoRA artifact distribution interfaces,
  RAID/Merkle proof engine, distribution receipts, shard snapshots, and recovery ordering (Issue #5418, Target: Q3 2026)
- [x] startup snapshot helper: configured-host startup loads and publishes one tenant-filtered
  RocksDB point-in-time snapshot without re-reading adapters during graph construction
  (Target: Q4 2026)
- [x] three-node Raft leader-crash and restart recovery: after SIGKILL, a follower
  elects, the committed journal prefix is preserved, and the restarted leader
  restores durable term/index state (Target: Q4 2026)
- [x] standard-profile Windows host health startup smoke: one Debug build
  started on loopback with `--server-profile standard` and returned `/health`
  HTTP 200 (Target: Q4 2026)
- [x] Windows Release host health startup smoke: a strict Release build returned
  `/health` HTTP 200 on loopback without stub-HSM/degraded overrides
  (Target: Q4 2026)
- [x] configured Windows Release tensor-publisher smoke: startup published a
  tenant projection, served an mTLS catalog and fetched the 129-byte payload
  with a verified SHA-256 (Target: Q4 2026)
- [x] host RocksDB WAL sync configuration: `storage.force_sync_on_write`,
  `storage.wal_bytes_per_sync`, and `THEMIS_ROCKSDB_SYNC` are mapped into the
  production wrapper; focused force-sync and store CTests pass
  (Target: Q4 2026)
- [x] sync-enabled Windows Release tensor host: the main database startup log
  reported `write_options_->sync=true`, then mTLS publication/fetch remained
  healthy with the same 129-byte verified payload (Target: Q4 2026)
- [x] opt-in periodic startup-projection refresh: source implementation is built;
  a live 1-second Windows interval ran 45 unchanged refresh cycles and released
  HTTP/mTLS listeners on stop; a separate authenticated HTTP mutation during
  host runtime changed the artifact ID on the next scheduled cycle, and a fresh
  mTLS client cataloged and fetched that updated artifact with digest validation
  (Target: Q4 2026)
- [x] fresh-certificate live mTLS refresh readback: a fresh 30-day CA/client/server
  fixture verified the unchanged 129-byte payload and 365-day catalog page
  (Target: Q4 2026)
- [x] tenant tensor live-mutation API: authenticated TTTrain mutation route
  passed its focused Windows Debug build and all three tenant-mutation tests
  (Target: Q4 2026)
- [~] tensor artifact manifest schema and update-worker persistence (Target: Q3 2026).
  `SnapshotBasedUpdateWorker` now publishes through its injected durable
  `ManifestStore`; an absent store, identity mismatch, or rejected write fails
  closed, and `processTask()` reports the persistence failure. Regression
  sources verify actual store reads and the no-store failure path, but remain
  unbuilt and unrun. No production host construction site is established;
  Phase A production enablement remains gated below.
- [x] derived-artifact lifecycle and staleness management: LifecycleState FSM, ArtifactClassifier, manifest fields, invalidation manager (issue #5442, Target: Q3 2026)
- [x] phase-4 distributed contract and fault-path coverage expansion beyond the focused regression suite (Target: Q4 2026)

## Planned Features

### Tensor-Update Infrastructure Track (issue #5468)

#### Phase A — Exact-First Infrastructure (Q3 2026, start)
- [x] tensor delta log schema (DeltaLogEntry, DeltaWindow, TensorDeltaLog in src/distributed_tensor/include/tensor_delta_log.h; 309 LOC)
- [x] manifest schema committed with advisory-only artifact policy documented (Target: Q3 2026)
- [x] Prometheus freshness metrics wired (`tensor_freshness_age_seconds`, `tensor_delta_log_entries_total`) (Target: Q3 2026)
- [x] snapshot-based rebuild worker (src/distributed_tensor/src/snapshot_update_worker.cc; 524 LOC; patch/refit/rebuild thresholds)
- [x] exact graph fallback guarantee documented and tested (src/distributed_tensor/include/exact_graph_fallback.h; tests/epic3_distributed_tensor/test_tensor_rebuild_fallback.cpp)

#### Phase B — Local Tensor Maintenance (Q3 2026, weeks 6–9)
- [x] patch path for small tensor deltas (bounded delta window) (patch_threshold_pct_ in snapshot_update_worker.cc)
- [x] partial refit for bounded windows (refit_threshold_pct_ in snapshot_update_worker.cc)
- [x] rebuild fallback for unstable or large update sets (fallback rebuild in snapshot_update_worker.cc:139-146)
- [x] planner freshness gates (`tensor_freshness_age_seconds` threshold checks) (Prometheus metric wired)
- [x] ctest gate: `test_tensor_delta_log` (tests/epic3_distributed_tensor/test_tensor_delta_log.cpp)
- [x] ctest gate: `test_tensor_rebuild_fallback` (tests/epic3_distributed_tensor/test_tensor_rebuild_fallback.cpp)
- [x] ctest gate: `test_phase_b_edge_cases` (tests/epic3_distributed_tensor/test_phase_b_edge_cases.cpp) — Phase B comprehensive edge case testing
- [x] benchmark gate: `bench_tensor_partial_refit` (benchmarks/epic3_distributed_tensor/bench_tensor_partial_refit.cc) — Performance targets: p99 <= 30ms for bounded windows

**Phase B Implementation (2026-08-17 Completion)**:
- [x] Enhanced patch path with delta window bounds checking (sequence continuity, age validation, structural mutation detection)
- [x] Partial refit with state machine transitions (PARTIAL_REFITTED state, rank cap enforcement, residual thresholds)
- [x] Rebuild fallback triggering on:
  - [x] Delta log overflow detection (95% threshold on max entries)
  - [x] Instability detection heuristics (high mutation frequency, residual thresholds)
  - [x] Fail-closed behavior on manifest validation failure
- [x] Comprehensive edge case test suite (PBE-01..24): 24 tests covering patch bounds, overflow, instability, state transitions
- [x] Full benchmark suite with performance targets:
  - Patch path: p99 <= 5ms (10-50 entry windows)
  - Partial refit: p99 <= 30ms (100-3200 entry windows)
  - Rebuild fallback: p99 <= 100ms
  - Decision logic: < 100µs per call
- [x] Production-ready error handling: manifest validation, rank cap checks, residual enforcement
- [x] State machine transitions for all three paths (PATCHED, PARTIAL_REFITTED, REBUILT)

#### Phase C — Distributed Tensor Artifact Coordination (Q4 2026) ✅ COMPLETE
- [x] shard summary refresh with freshness timestamps (✅ Implemented 2026-08-17)
- [x] summary-first routing with escalation to exact-on-demand (✅ Implemented 2026-08-17)
- [x] exact-on-demand tensor fetch (replaces summary when accuracy required) (✅ Implemented 2026-08-17)
- [x] multi-shard freshness consensus (✅ Implemented 2026-08-17)
- [x] ctest gate: `module_epic3_distributed_tensor_tensor_shard_summary_focused` (✅ 41 tests 2026-08-17)
- [x] benchmark gate: `module_epic3_distributed_tensor_bench_summary_first_focused` (✅ 12 benchmarks 2026-08-17)

#### Phase D — Optional Acceleration (2027+)
- [~] CPU/GPU break-even validation for tensor operations (Target: 2027)
- [~] bounded GPU refinement after break-even proven (Target: 2027)
- [ ] no unconditional GPU dependency on any tensor path (Target: 2027)

### Short-term (3-6 months)
- [~] Define and enforce the concurrency and shutdown contract for
  [`TensorTrainingCoordinator`](tensor_training_coordinator.cc): its worker,
  job and result containers are now synchronized; callbacks execute outside
  the mutex, only one run is active, and worker snapshots retain replacements
  through in-flight calls. Cancellation cannot preempt a callback and stops
  subsequent work after the callback returns. Focused source regressions cover
  concurrent submit/run/cancel, worker replacement/lifetime and callback
  exceptions; build, execution and TSan validation remain pending (Target:
  v2.5.0).
- [x] implement phase-3 runtime failure and degraded-mode semantics (Target: Q4 2026)
- [x] deliver phase-4 distributed contract and fault-path tests (Target: Q4 2026)
- [x] establish phase-5 distributed benchmark and hardening baselines (Wave D: bench_distributed_tensor_dedicated_gates.cpp — DT-BM-01..04 delivered 2026-09-16)

### Mid-term (6-12 months)
- [ ] complete phase-6 acceptance documentation from measured evidence (Target: Q1 2027)
- [ ] complete phase-7 default workflow integration after gates pass (Target: Q1 2027)

## Implementation Phases

### Phase 1: Design / API Contract
- [x] EPIC 3.1 (Artifact Classes) contract ownership mapped and documented
- [x] EPIC 3.2 (Manifest Schema) contract ownership mapped and documented
- [x] EPIC 3.3 (Shard Placement) contract ownership mapped and documented
- [x] EPIC 3.4 (Integrity Model) contract ownership mapped and documented
- [x] tensor-update rollout track staged (Phases A–D) in `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md`
- [x] advisory-only artifact policy documented with invariant: tensor artifacts never replace graph-verified results (Target: Q3 2026)
- [x] derived-artifact lifecycle model: `LifecycleState` (READY/STALE/INVALIDATED/REBUILDING/FAILED), `TruthSemantic`, `ArtifactClass`, `RebuildState`, `UpdateMode`, `InvalidationReason` defined in `artifact_manifest.h` (issue #5442, Target: Q3 2026)
- [x] manifest lifecycle fields defined: `source_seq_start`, `source_seq_end`, `delta_lag`, `artifact_age_ms`, `residual`, `rank_cap`, `lifecycle_state`, `invalidation_reason` (issue #5442, Target: Q3 2026)
- [x] advisory-only enforcement: `ArtifactClassifier::isValidCombination` prevents DERIVED/EPHEMERAL from acquiring GROUND_TRUTH semantic (issue #5442, Target: Q3 2026)

### Phase 2: Core Implementation
- [x] production translation units and public headers implemented
- [x] `themis_distributed_tensor` wired into the active community build graph
- [x] integrity translation units created for EPIC 3.4
- [x] deterministic JSON hashing and manifest-facing proof/receipt serialization implemented
- [x] cached-receipt versus fresh-verification rules documented for query-path consumers
- [x] 3.4 runtime distributed failure semantics completed across recovery/planner integration
- [x] lifecycle transition helpers (`transitionToRebuilding`, `transitionToReadyAfterRebuild`, `transitionToFailed`) and planner freshness gate helper (`shouldRejectForPlanner`) implemented in `ArtifactInvalidationManager` (issue #5442, Target: Q3 2026)
- [x] Phase A: tensor delta log + manifest store wired (Target: Q3 2026) ✅ **TDL-01..18 in tests/epic3_distributed_tensor/test_tensor_delta_log.cpp**
- [x] Phase A: snapshot-based rebuild worker implemented (Target: Q3 2026) ✅ **RFB-01..10 in tests/epic3_distributed_tensor/test_tensor_rebuild_fallback.cpp**
- [x] Phase B: patch path + partial refit + rebuild fallback implemented (Target: Q3 2026) ✅ **2026-08-17 complete: tests/epic3_distributed_tensor/test_phase_b_edge_cases.cpp (24 tests), benchmarks/epic3_distributed_tensor/bench_tensor_partial_refit.cc**
- [x] Phase C: shard summary refresh + summary-first routing + exact-on-demand fetch implemented (Target: Q4 2026) ✅ **2026-08-17 complete: tests/epic3_distributed_tensor/test_tensor_shard_summary.cpp (41 tests), benchmarks/epic3_distributed_tensor/bench_tensor_summary_first.cc (12 benchmarks)**

### Phase 3: Error Handling and Edge Cases
- [x] runtime distributed failure semantics implemented and verified
- [~] Active receipt hashing uses OpenSSL EVP SHA-256 when available, rejects unsupported/malformed inputs, and fails closed without OpenSSL; hashing does not authenticate the producer. The dedicated receipt-hashing test target has not been linked or run; this is separate from the ShardRPC gRPC integration target built and tested below.
- [x] partial-receipt and stale-receipt edge case handling implemented
- [x] recovery coordination hooks implemented (EPIC 3.5 integration ready)
- [x] Phase B: rebuild fallback triggered on delta log overflow and instability (Target: Q3 2026) ✅ **2026-08-17: delta log overflow detection (95% threshold), instability detection heuristics, fail-closed behavior**
- [x] Phase C: exact-on-demand fallback when summary freshness threshold exceeded (Target: Q4 2026) ✅ **2026-08-17: multi-shard freshness consensus, exact-on-demand escalation logic**

### Phase 4: Tests
- [x] focused Phase 3 regression suite implemented in `tests/epic3_distributed_tensor/`
- [x] broaden contract and fault-path coverage across all EPIC 3 components — `test_phase4_contract_coverage.cpp` (58 tests, sub-issues 3.1–3.7)
- [~] Exercise immediate post-commit process-exit recovery for a fragment,
  manifest and catalog batch, including same-ID retry; production-profile and
  storage-media power-loss validation remain open (Target: Q1 2027).
- [~] RocksDB fragment-store regressions and opt-in host startup publication are implemented in source. The Linux mTLS fixture case built and passed through publisher, RocksDB reopen, transport, and manifest-bound retrieval. A Windows minimal-profile host run with persisted query/peer adapters published a projection; an external mTLS client listed its catalog entry, fetched and SHA-256-verified its manifest and payload, and confirmed wrong-shard rejection. An ungraceful process restart served the same artifact and hashes, and a further restart retained the catalog timestamp. A separate controlled Ctrl+C shutdown exited cleanly and closed RocksDB. Production configuration and power-loss behavior remain untested.
- [?] Historical test-source/pass claims remain unvalidated; they do not establish current behavior. New SHA-256 regressions are registered in focused test sources but have not been run.
- [?] Integrity test and benchmark sources are configured, but their results and cryptographic behavior are unverified.
- [x] lifecycle & staleness management unit tests — `test_lifecycle_staleness_management.cpp` (31 tests, LSM-01..LSM-31, issue #5442)
- [x] `test_tensor_delta_log` — Phase A ctest gate ✅ **Done; TDL-01..TDL-18, TDL-A1..A3 (tests/epic3_distributed_tensor/test_tensor_delta_log.cpp)**
- [x] `test_tensor_rebuild_fallback` — Phase A/B ctest gate ✅ **Done; RFB-01..RFB-10, RFB-A1..A5 (tests/epic3_distributed_tensor/test_tensor_rebuild_fallback.cpp)**
- [x] `test_phase_b_edge_cases` — Phase B edge case ctest gate ✅ **Done; PBE-01..PBE-24 (24 tests, tests/epic3_distributed_tensor/test_phase_b_edge_cases.cpp)**
- [x] `test_tensor_shard_summary` — Phase C ctest gate ✅ **Done; 41 tests (tests/epic3_distributed_tensor/test_tensor_shard_summary.cpp), 2026-08-17 completion**

### Phase 5: Performance and Hardening
- [~] Adapter-Distribution & Sharding-Kopplung: LoRA artifact distribution APIs,
  RAID/Merkle proof engine, distribution receipts, shard snapshots, recovery ordering (Issue #5418)
- [x] benchmark suite implemented in `benchmarks/epic3_distributed_tensor/`
- [x] benchmark suite implemented in `tests/epic3_distributed_tensor/integrity_verification_bench.cc`
- [~] performance optimization with hardware acceleration (SHA-NI, AVX-512)
- [ ] alignment with graph provenance performance targets
- [x] `bench_tensor_partial_refit` — Phase B benchmark gate ✅ **Done; 8 benchmarks with performance targets: p99 <= 30ms for 100-3200 entry windows, 2026-08-17 completion**
- [x] `bench_tensor_summary_first` — Phase C benchmark gate ✅ **Done; 12 benchmarks validating summary-first routing and exact-on-demand escalation, 2026-08-17 completion**

### Phase 6: Documentation and Acceptance
- [x] core distributed tensor docs aligned to source-verifiable implementation state
- [x] tensor-update rollout track documented in `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md` (issue #5468)
- [~] acceptance docs tied to measured runtime behavior ⏳ **Phase 6 Acceptance Checklist updated 2026-08-17; benchmark evidence collection pending**

### Phase 7: Production Integration
- [ ] default pipeline integration enabled after gates are met
- [~] Phase A production enable: manifest schema + advisory policy validation gates pending (Target: Q3 2026)
- [~] Phase B production enable: rebuild fallback & instability detection gates pending (Target: Q3 2026)
- [~] Phase C production enable: shard summary coordination gates pending (after sharding Phase C gates at 70% ready) (Target: Q4 2026)

## Production Readiness Checklist

- Current source registration is summarized below; test-pass and benchmark-pass
  status is not established by source presence.
- Earlier checklist entries for Phase A/B/C tests, benchmark outcomes, and
  dependency gap percentages are dated roadmap assertions. Their cited
  `epic3_distributed_tensor` paths/targets are absent from the current local
  module CMake inventories, so those status values are unresolved as current
  readiness evidence.

## Current Test and Benchmark Registration

The current configured inventory is maintained in
[`../../tests/distributed_tensor/CMakeLists.txt`](../../tests/distributed_tensor/CMakeLists.txt)
and [`../../benchmarks/distributed_tensor/CMakeLists.txt`](../../benchmarks/distributed_tensor/CMakeLists.txt):

- `module_distributed_tensor_test_tensor_allocation_focused`
- `module_distributed_tensor_test_tensor_operations_focused`
- `module_distributed_tensor_test_tensor_performance_focused`
- `bench_distributed_tensor_dedicated_gates` (when
  `THEMIS_BUILD_BENCHMARKS` is enabled; source uses in-process stubs)

`tests/epic3_distributed_tensor/` additionally configures phase/contract tests
and an integrity-verification benchmark test; see its `CMakeLists.txt` for
guards and exact targets. A real ShardRPC fragment-transport integration test
is conditionally configured under `tests/sharding/`; one case uses the
local publisher and RocksDB reader with a fixture summary, but does not exercise
production startup or automatic publication. `ShardTransferStoreTests` also
contains RocksDB-backed regressions for the dedicated mapping; its focused
target built and passed 1/1 in the Linux WSL build tree on 2026-11-24.
`benchmarks/epic3_distributed_tensor/`
configures four standard benchmark sources and the partial-refit and
summary-first targets when benchmarks are enabled.

The corresponding CTest registration names and evidence requirements are in
[`TEST_EVIDENCE_COLLECTION.md`](TEST_EVIDENCE_COLLECTION.md). Registration is
not evidence of build or test success. The prior EPIC 3 source/target paths are
present in current CMake; their dated pass-status claims have not been
revalidated in this source-only review.

## Known Issues & Limitations

- Benchmark evidence and final acceptance documentation are still pending before default pipeline integration can be enabled.
- Phase A/B/C enablement and the Phase D GPU plan are described in dated
  planning material; their current gate status and cross-module percentage
  dependencies were not verified in this source review.
- Advisory artifact handling is specified in the relevant public headers; its
  enforcement across all consumers was not validated in this review.

## Research-Based Release Roadmap (Issue #7414)

### Short assessment

**Maturity: component prototype; not yet a production distributed-tensor runtime.**
The module has public contracts for manifests, placement, retrieval planning,
integrity, and recovery, but the reviewed code does not establish a complete
networked execution path or production performance.
The plausible current use is caller-managed placement and advisory retrieval of
derived tensor artifacts; general remote shard fetching and distributed training
are not established module capabilities.

| Area | Source evidence | Gap and consequence |
|---|---|---|
| Application and API | `include/distributed_tensor/distributed_planner.h` exposes summary-first planning and an injectable `IFragmentFetcher`; `ShardRPCFragmentFetcher` supplies manifest-verifying gRPC/mTLS transport. `GraphSummaryProjectionCodec` accepts only the versioned adapter-similarity payload and the planner requires graph-backed evidence. `ShardArtifactFragmentStore` maps `(principal_id, shard_id, artifact_id)` into a versioned RocksDB keyspace and supports atomic publication batches, timestamped catalog discovery, freshness filtering, and durable local/mTLS revocation. `main_server.cpp` can serve fragments, publish one validated tenant adapter snapshot at startup, and optionally refresh it from a new tenant snapshot at a configured interval. `TensorTrainingCoordinator` invokes worker callbacks in-process (`tensor_training_coordinator.cc`). | The operator-supplied source ID remains a label, not a backend revision. Cluster-wide revocation propagation, multi-shard publication and distributed manifest consensus remain open. Catalog timestamps establish local first-publication age only, not source freshness or producer authenticity. The mapping is not a `TensorNetworkStorageEngine` field mapping; arbitrary tensor bytes are not projectable. Fixture, Windows Debug/degraded-development host mTLS, and ungraceful-restart evidence is recorded below; production-profile configuration remains unverified. |
| Integrity and security | The active target includes `src/distributed_tensor/integrity_verification.cc`, which now uses OpenSSL EVP SHA-256 conditionally and fails closed without it. The nested implementation remains outside the target. See `CMakeLists.txt` and `SECURITY.md`. | Hashing does not authenticate a producer; the manifest's separate `compute_manifest_hash()` remains non-cryptographic. The active implementation compiled as a modular dependency, but the dedicated receipt-hashing test target remains unbuilt and unrun; no production trust claim is established. |
| Recovery and resilience | `recovery_manager.cc` creates in-memory jobs with timestamp-based IDs and heuristic recovery-time estimates; `recovery_manager.h` describes retries and degraded modes. | Durable job state, real shard transfer/reconstruction, idempotency, and observed recovery objectives are not established by this module source. |
| Tests | `tests/distributed_tensor/CMakeLists.txt` registers allocation, operations, and performance tests; a separate EPIC 3 suite is registered from `tests/epic3_distributed_tensor/`. `tests/server/test_api_integration.cpp` covers authenticated HTTP tensor mutations during repeated `refreshStartupProjection()` calls. | The adapter snapshot regression passed 1/1 through CMake/CTest in an isolated Windows Debug modular configuration. The Linux gRPC target passed `ShardTransferGrpcTests` 1/1 and `TensorStartupSnapshotTests` 1/1 in the mirrored Debug/diagnostic configuration; the latter overlaps direct transactional source mutations with `refreshStartupProjection()`. The Windows Debug authenticated HTTP/refresh-helper case passed 1/1; a separate manual Windows Debug/degraded host process accepted an authenticated tensor PUT, published a changed artifact ID through its private periodic worker, and fetched the updated 129-byte payload over mTLS with matching SHA-256. Production-profile behavior remains unverified. The server CTest wrapper had 10/11 GoogleTests pass because `IsolatedTransactionApiIntegrationTest.CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress` failed independently at its persisted-record assertion. The Windows LoRA API target passed all three tenant mutation cases. The complete configured `distributed_tensor` CTest label passed 17/17 (three module and fourteen EPIC 3 tests) in the F:-drive Windows Debug build; broader soak coverage remains open. |
| Performance and operations | `benchmarks/distributed_tensor/bench_distributed_tensor_dedicated_gates.cpp` benchmarks in-process stubs. Separate EPIC 3 benchmark sources are configured independently. | Stub thresholds are not network/GPU measurements. No representative-hardware p95/p99 baseline, SLO, or production runbook validation is established. |

### Research basis and design implications

Research results motivate experiments; they are not ThemisDB results or
guaranteed speedups. Any performance target below is a proposed acceptance
criterion to be checked against a recorded baseline.

| Research / technical source | Finding relevant to this module | Design implication |
|---|---|---|
| Kandadi et al., [*NCCL M2N: A Layout- and Topology-Aware Collective for Distributed Tensor Resharding*](https://arxiv.org/abs/2610.07516) (2026) | Describes avoiding replica-multiplied network traffic through layout-aware transfer scheduling and hierarchical topology routes; reports workload-specific speedups on a 256-GPU system. | Measure bytes moved and latency by topology; compare against an explicitly defined baseline. Do not transfer the paper’s speedup to ThemisDB or assume GPU/NCCL availability. |
| Lian et al., [*Universal Checkpointing: Efficient and Flexible Checkpointing for Large Scale Distributed Training*](https://arxiv.org/abs/2406.18820) (arXiv:2406.18820, revised 2025) | Separates distributed checkpoint saving from representation used to load/restart under a different parallelism configuration. | Version checkpoint metadata and test restore compatibility across worker counts and layouts before promising elastic recovery. |
| Gandhi and Kozyrakis, [*Sparse Checkpointing for Fast and Reliable MoE Training*](https://arxiv.org/abs/2412.15411) (MoEvement; NSDI 2026) | Evaluates incremental checkpointing and localized recovery, reporting trade-offs and gains for its MoE workloads. | Evaluate checkpoint cost, recovery scope, and consistency together; use results only to select experiments, not as module acceptance results. |
| NIST [FIPS 180-4, *Secure Hash Standard*](https://doi.org/10.6028/NIST.FIPS.180-4) | Specifies secure hash algorithms whose digests detect message changes; a digest alone does not authenticate its producer. | Use a vetted cryptographic implementation and known-answer tests for integrity. Design authentication/key ownership separately; do not describe an unauthenticated digest as proof of origin. |

### Release boundary and estimates

- **v2.5.0:** make the existing component contracts safe to evaluate and
  integrate; close cryptographic-integrity and bounded-failure gaps; produce
  repeatable integration and performance evidence. This milestone does not
  imply a built-in distributed training service.
- **v3.0.0:** add topology-aware distributed execution and portable recovery
  only after a concrete transport/ownership boundary is agreed and v2.5.0
  evidence is available.
- Estimates are engineering weeks (five working days per engineer-week), exclude
  review and external hardware/cluster provisioning, and are planning ranges,
  not commitments.

### v2.5.0 — Component hardening and evidence

#### Wave 1 — Evidence and contract closure (P0; 1–2 engineering weeks)

- **Goal:** establish one verified contract and baseline for every implemented
  path before expanding the API.
- **Dependencies:** none.
- **Tasks:**
  - [ ] Reconcile the active CMake target, public headers, and registered local/EPIC 3 test and benchmark targets; label source registration separately from executed evidence (Target: v2.5.0).
  - [~] Specify manifest/receipt versioning, shard identity and ordering, freshness, graph-truth fallback, and failure semantics in the module contracts; the adapter-similarity projection and fail-closed planner path are now specified in source/docs, while runtime evidence remains open (Target: v2.5.0).
  - [x] Select ShardRPC gRPC/mTLS as the optional fragment transport and add the manifest-bound adapter; host storage and opt-in startup are source-implemented, while durable-job-state ownership remains unresolved (Target: v2.5.0).
  - [~] Integrate fragment writes into the owner-side artifact publication path and validate the production startup/storage composition; source registration alone is not acceptance evidence (Target: v2.5.0).
  - [~] Define and test publication recovery across payload, manifest, and catalog writes; a controlled Windows Debug/degraded-development listener-bind failure after commit left the artifact discoverable and its manifest/payload retrievable over mTLS after clean close/reopen with publication disabled, with frame and SHA-256 checks. A Linux modular regression confirms `CreateIfAbsentWithNewFragment` preserves the first catalog timestamp across different-timestamp retries while returning `Unchanged`. A WAL `Sync()` failure regression under `WriteCommitted` verifies after reopen that payload, manifest, and catalog are all present or all absent, and that same-ID retry returns `Unchanged` or `Stored`; `ShardTransferStoreTests` passed 1/1. This does not establish the default `WriteUnprepared` commit-error path, which reaches a RocksDB `PreparedHeap` debug assertion under the same injected failure. Other write/rollback faults and power-loss durability remain open (Target: v2.5.0).
  - [~] Bind the configured publisher principal to the configured tenant using an approved host authorization policy; identity bindings now require tenant IDs, reject cross-tenant principal reuse, and the startup publisher requires an exact principal/tenant pair. The Windows host mTLS run passed with the exact binding; the mismatch regression exits with code 1 before listener startup and does not publish (Target: v2.5.0).
  - [~] Define adapter snapshot identity and consistency (Target: v2.5.0). `AdapterRepository::forEachAdapterSnapshot()` now streams validated records from one bounded RocksDB point-in-time snapshot into the host graph; the collecting API uses bounded defaults. Exact storage-limit, decoded-byte, elapsed-time and cancellation regressions are source-only and have not been built or run. Logical TTTrain budgets are checked before vector allocation but exclude allocator overhead and derived graph state; peak RSS remains unmeasured. The graph retains one exact-train copy per adapter. `source_snapshot_id` remains an operator label and is not bound to that RocksDB snapshot revision; production-profile evidence remains open. See the [tensor roadmap](../tensor/ROADMAP.md) for snapshot limits and remaining memory validation.
  - [~] Implement bounded tenant-scoped artifact discovery, local-publication freshness/expiry, and durable local revocation; focused store tests pass, and the Linux gRPC target built through modular CMake with `ShardTransferGrpcTests` passing 1/1, including the integrated `loadRemote()` stale-rejection assertion. The adapter snapshot regression separately passed its generated Windows tensor CMake target and CTest 1/1. A Windows mTLS host query returned zero records for a 1 ms age window and one for a 24-hour window. Catalog timestamps do not prove source revision or producer authenticity (Target: v2.5.0).
- **Risk / trade-off:** premature API commitments can create compatibility debt; limit changes to additive/versioned contracts and record unresolved integration ownership.
- **Exit metrics:** 100% of public distributed operations have a documented owner, input/validation rule, failure outcome, and test target; every current performance claim is either linked to a raw result or marked as a target/unverified.
- **Validation:** review CMake inventories and call paths; run focused tests after the required dependencies are available; retain exact configure/build/CTest output and mark unavailable runs as blocked, not passed.

#### Wave 2 — Cryptographic integrity and manifest compatibility (P0; 2–4 engineering weeks)

- **Goal:** remove the active demonstration-hash ambiguity and make receipts
  verifiable across supported builds and manifest versions.
- **Dependencies:** Wave 1; selection of an already-approved cryptographic implementation available in the repository’s supported build matrix.
- **Tasks:**
  - [~] Route the active `themis_distributed_tensor` target through OpenSSL EVP SHA-256 when available; reject unsupported algorithms and fail closed without OpenSSL. Build/security validation is pending (Target: v2.5.0).
  - [~] Define canonical, unambiguous receipt inputs with a format tag, length-prefixed fields, manifest version, artifact identity, and sorted shard IDs/content hashes; document that hashing alone does not authenticate a producer (Target: v2.5.0).
  - [~] Add known-answer, empty/malformed input, missing-shard-hash, reordered-shard, bit-flip, and legacy-receipt regression tests to configured focused suites; execution remains pending (Target: v2.5.0).
- **Risk / trade-off:** a secure hash costs more CPU than the demonstration hash and changing digest inputs invalidates old receipts; version receipts and require explicit re-verification/migration rather than silently accepting old digests.
- **Exit metrics:** all selected standard known-answer vectors pass; every tested content or identity mutation is rejected; unsupported algorithms never produce a verified receipt; record hashing throughput by payload size and compare it to the pre-change baseline.
- **Validation:** focused unit tests, sanitizer-enabled integrity tests where available, and a dependency/license/security review; do not claim cryptographic security from source names or test registration alone.

#### Wave 3 — Bounded execution and recovery contracts (P0; 3–5 engineering weeks)

- **Goal:** make delegated fetch and recovery behavior observable, bounded, and
  safe under partial failure without introducing an implicit transport.
- **Dependencies:** Wave 1 interface ownership; Wave 2 integrity verification; publisher-side fragment writes, recovery-persistence ownership, and runtime validation before end-to-end production acceptance.
- **Tasks:**
  - [~] Define the manifest-bound adapter contract for deadlines, byte ceilings, shard/artifact identity, digest verification, and structured failures; caller-driven cancellation remains unsupported (Target: v2.5.0).
  - [ ] Bound retries by both count and elapsed time, make retry eligibility/idempotency explicit, and prevent incomplete or unverified shards from becoming successful results (Target: v2.5.0).
  - [ ] Define persistence and restart semantics for recovery jobs; keep the in-memory `DefaultRecoveryManager` explicitly non-durable until a compatible persistence backend is selected (Target: v2.5.0).
  - [ ] Add contract tests for missing fetcher, timeout, cancellation, duplicate/unknown shard, partial response, corruption, exhausted retries, and primary-artifact degraded-mode rejection (Target: v2.5.0).
- **Risk / trade-off:** retries and degraded reads can amplify load or weaken correctness; default to bounded fail-closed behavior for primary/ground-truth artifacts and make any advisory path explicit.
- **Exit metrics:** 100% of injected failure cases terminate within the configured deadline plus documented test tolerance; retry count never exceeds the configured cap; zero incomplete, wrong-identity, or invalid-integrity results are accepted as success.
- **Validation:** deterministic fault-injection tests; concurrency/race checks for recovery state; the Linux ShardRPC mTLS fixture case is built and passed, and the Windows RocksDB store test passed. The Windows Debug/degraded-development host mTLS happy path and ungraceful restart persistence passed; production-profile startup, caller-driven cancellation, and failure-path runtime evidence remain unverified.

#### Wave 4 — v2.5.0 integration and performance evidence (P0; 2–4 engineering weeks)

- **Goal:** establish release evidence for correctness, latency, throughput, and
  recovery on an explicitly described deployment profile.
- **Dependencies:** Waves 1–3 and a provisioned representative multi-process or multi-node environment.
- **Tasks:**
  - [~] Add end-to-end tests that exercise placement → fetch → integrity check → fallback/recovery with the selected adapter, including a failed node and stale summary; the passing fixture case composes local graph-summary publication, RocksDB reopen, mTLS, manifest-bound fetch and conditional graph validation, but does not cover distributed recovery (Target: v2.5.0).
  - [~] Exercise the configured host startup publisher and remote consumer together, including tenant-principal mismatch, concurrent source mutation, partial publication failure, restart, and stale/discovery behavior; the Windows Debug/degraded-development happy path proves publication before listener startup, tenant catalog listing, manifest/payload retrieval with SHA-256 binding, and wrong-shard rejection over mTLS. A mismatched principal/tenant configuration exits before listener startup and without publishing; an ungraceful restart preserves the same artifact, hashes, and original catalog timestamp. A controlled listener-bind failure after publication returned exit code 1, and a publisher-disabled restart listed the committed artifact and fetched its manifest/payload over mTLS after clean close/reopen, validating frame metadata and manifest-bound SHA-256. A new Linux gRPC fixture regression occupies the selected loopback port, verifies listener startup fails after publication, closes/reopens RocksDB, and confirms the committed manifest and exact payload bytes/digest remain readable before a successful listener start; the focused case and `ShardTransferGrpcTests` CTest passed 1/1 on 2026-12-07. A separate controlled Ctrl+C shutdown exited with code 0 after stopping ShardRPC/gRPC and closing RocksDB. The mTLS catalog age filter returned zero records at 1 ms and one at 24 hours. The adapter snapshot concurrent-update/reopen regression passed Linux CTest 1/1, proving one atomic tenant point-in-time view under concurrent writes. Configured host startup under concurrent source mutation, partial publication failure, and power-loss remain open (Target: v2.5.0).
  - [ ] Replace any release decision based on DT-BM-01..04 stub thresholds with measurements from the real execution path; retain the stubs only as isolated microbenchmarks (Target: v2.5.0).
  - [ ] Capture p50/p95/p99 latency, throughput, bytes transferred, resource use, and recovery time for 1/2/4-node profiles and 1 MiB/64 MiB/1 GiB artifacts; run each profile at least three times and archive raw outputs with topology/build metadata (Target: v2.5.0).
- **Risk / trade-off:** representative hardware and network variability may block or dominate results; publish environment and variance, and do not generalize a single topology’s result.
- **Exit metrics:** all defined profiles have reproducible raw evidence; zero silent corruption or unsafe fallback across the failure matrix; p95/p99 thresholds are declared before the gate run and pass on the target profile. No throughput uplift is claimed without a measured baseline.
- **Validation:** focused tests plus end-to-end fault runs; benchmark rerun for any failed gate; release review checks source, test, security, and benchmark evidence together.

### v3.0.0 — Distributed execution and elastic operation

#### Wave 5 — Topology-aware placement and resharding (P1; 4–6 engineering weeks)

- **Goal:** reduce avoidable network movement for validated tensor layouts while
  retaining deterministic placement and correctness.
- **Dependencies:** v2.5.0 gates; selected transport; topology metadata and workload ownership supplied by the relevant cluster/accelerator modules.
- **Tasks:**
  - [ ] Extend placement and retrieval cost models to include source/destination layout, topology tiers, link bandwidth/latency, replication, and data volume (Target: v3.0.0).
  - [ ] Implement a deterministic transfer schedule that avoids duplicate inter-domain egress where replicas can be created locally; expose plan rationale and estimated versus observed cost (Target: v3.0.0).
  - [ ] Compare the schedule against the current supported baseline for at least three disclosed topology shapes and include exact-result parity tests (Target: v3.0.0).
- **Risk / trade-off:** topology-aware planning adds metadata and schedule complexity and may overfit a single fabric; retain a deterministic baseline strategy and avoid unconditional GPU/NCCL dependencies.
- **Exit metrics:** on preselected eligible reshard workloads, reduce median network bytes by at least 15% versus the recorded baseline with no correctness failures; p95 latency must not regress by more than 10% on any declared topology. Revisit these proposed thresholds if Wave 4 baselines show they are infeasible.
- **Validation:** deterministic planner/property tests, randomized layout parity, and representative-hardware benchmarks; report bytes, latency, throughput, and variance separately.

#### Wave 6 — Portable checkpoint and restart (P1; 5–8 engineering weeks)

- **Goal:** restore a consistent artifact after worker loss or topology changes
  without relying on process-local recovery state.
- **Dependencies:** versioned manifests and integrity from Wave 2; durable recovery ownership from Wave 3; topology-aware placement from Wave 5.
- **Tasks:**
  - [ ] Define a versioned checkpoint format separating shard payload representation from the metadata needed to map shards onto a new worker layout (Target: v3.0.0).
  - [ ] Implement checkpoint publication as an atomic, integrity-verified state transition; incomplete checkpoints must remain unavailable for restore (Target: v3.0.0).
  - [ ] Test restart after process/node loss and restore across at least two worker counts and two supported topology classes, including interrupted writes and incompatible versions (Target: v3.0.0).
- **Risk / trade-off:** layout-independent restore can increase metadata or conversion cost; benchmark save and restore separately and retain explicit compatibility windows.
- **Exit metrics:** restore succeeds for every supported matrix case; RPO is no greater than the configured checkpoint interval; p99 restore time is no greater than 2× the measured clean-restart baseline; corrupted or incomplete checkpoints are rejected.
- **Validation:** crash/fault injection at each publication boundary, compatibility tests across format versions, and repeated save/restore benchmarks with raw artifact and resource measurements.

#### Wave 7 — Operational, security, and governance readiness (P1; 3–5 engineering weeks)

- **Goal:** make distributed tensor behavior operable and auditable without
  overstating regulatory certification.
- **Dependencies:** Waves 4–6 and integration contracts for authorization, key management, metrics, and audit ownership.
- **Tasks:**
  - [ ] Define authorization checks for artifact/tenant access and authenticated provenance for manifests/receipts using the repository’s approved security services (Target: v3.0.0).
  - [ ] Emit bounded-cardinality metrics and structured audit events for plan, fetch, integrity, fallback, retry, checkpoint, and recovery outcomes; redact payloads and secrets (Target: v3.0.0).
  - [ ] Add operator guidance for degraded mode, capacity exhaustion, integrity failure, restore, rollback, and evidence retention; document supported deployment profiles (Target: v3.0.0).
  - [ ] Run threat-model review, dependency/license review, sustained-load and chaos tests, and record human security/operations sign-off (Target: v3.0.0).
- **Risk / trade-off:** signatures and audit retention add key-management and storage burden; delegate key custody and retention to approved shared services, and fail closed when trust cannot be established.
- **Exit metrics:** every external artifact operation is authorized before data release; all security/fault scenarios have an explicit test and outcome; all required metrics and audit fields are present without payload/secret leakage; no open critical/high finding is accepted without the repository’s formal exception process.
- **Validation:** security review and focused authorization/integrity tests; sustained-load and node-failure drills; audit redaction tests; runbook exercise and named human sign-off. Passing these checks is not a compliance certification.

### Open assumptions and decision points

- The root roadmap currently identifies v2.4.0-alpha as the current release; v2.5.0 and v3.0.0 are planning targets in this issue, not release dates or approved compatibility commitments.
- The ShardRPC adapter, principal/shard/artifact mapping and opt-in startup have focused build, fixture, Windows Debug/degraded-development host mTLS, ungraceful-restart, and controlled-shutdown evidence described above, not production-profile validation. Continuous owner-side publication, durable recovery jobs, authorization/key-management ownership beyond configured principals, and representative cluster evidence remain open. Waves depending on those gaps remain blocked.
- The target hash library, receipt migration policy, supported topology matrix, workload mix, and deployment SLOs require maintainer decisions. Numeric performance targets above are proposed gates, not measured baselines.
- Research papers report results for their own systems and hardware. Reproduce relevant comparisons using ThemisDB’s real execution path before adopting algorithmic or performance claims.

## Breaking Changes

- No roadmap-level breaking change planned. Phase transitions are additive and gated.
- Any change to the ArtifactManifest schema must be backward-compatible or versioned.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `distributed_tensor`
- A 2026-09-16 entry reported a high-cardinality test and runbook; their
  current source/artifact availability was not verified here.
- The previous `tests/integration/test_distributed_tensor_soak.cpp` used only
  in-process queue, sync, and routing stubs; it has been removed and is not
  integration evidence. A focused ShardRPC mTLS integration test now
  exercises real fragment transport with a test-only storage reader; its
  fixture-graph case composing the production fragment store and mTLS adapter
  passed in the Linux focused CTest run on 2026-11-24. The
  production storage mapping, optional mTLS serving, and an opt-in one-shot
  startup publisher now build successfully. The fixture path has runtime test
  evidence. A Windows Debug/degraded-development minimal-profile host run also
  published from a persisted adapter snapshot; an external mTLS client listed
  its catalog entry, fetched the manifest and payload, checked frame/correlation
  metadata and SHA-256 binding, and confirmed wrong-shard rejection. An
  ungraceful process restart served the same artifact and hashes, and a further
  restart preserved its catalog timestamp. A separate controlled Ctrl+C run
  exited cleanly after stopping the ShardRPC service and closing RocksDB.
  Production configuration and power-loss durability remain unverified.
  Bounded tenant-scoped artifact discovery and local-publication freshness are
  now source-implemented. On 2026-12-06 the Linux gRPC test executable passed
  14/14 tests, including the catalog and manifest-state cases, after a manual
  link workaround for the LLM-off codec symbol. The adapter snapshot tensor
  test separately passed its generated Windows Debug CMake target and CTest
  1/1. This does not validate the Linux gRPC target's CMake linkage or the
  monolithic source list. Periodic refresh has a 45-cycle unchanged Windows
  runtime run, and a separate authenticated HTTP mutation has been observed
  changing the artifact ID through the private host worker. Exact source
  revision binding, cluster-wide revocation, and a distributed-tensor soak
  remain open. A bounded adapter-similarity projection and planner validation
  path are exercised by the fixture case; production ownership and deployment
  gates remain open.

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [ ] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
- [ ] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027)
- [?] Operator-critical runbook coverage was reported in a 2026-09-16 snapshot; current artifact availability and validation are unresolved.
