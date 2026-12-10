# Distributed Tensor Test Evidence Collection

**Last Updated:** 2026-12-10
**Source level:** Level 1 — module implementation
**SOT domain:** build-test
**Canonical references:** `src/server/lora_api_handler.cpp`, `src/server/http_server.cpp`, `tests/CMakeLists.txt`, `tests/server/CMakeLists.txt`, `tests/server/test_api_integration.cpp`, `tests/server/test_lora_api_handler_focused.cpp`, `tests/tensor/CMakeLists.txt`, `tests/tensor/test_adapter_repository_snapshot.cpp`, `tests/distributed_tensor/CMakeLists.txt`, `tests/epic3_distributed_tensor/CMakeLists.txt`, `tests/integration/CMakeLists.txt`, `tests/sharding/CMakeLists.txt`, `tests/sharding/test_shard_transfer_store.cpp`, `tests/sharding/test_shard_transfer_grpc.cpp`, `benchmarks/CMakeLists.txt`, `benchmarks/epic3_distributed_tensor/CMakeLists.txt`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot Coding Agent
Human_Review: false
Human_Author: ThemisDB Team
Exact model backend not verifiable from final document text alone.
-->

## Current configured test inventory

`tests/distributed_tensor/CMakeLists.txt` registers the following focused tests
from local sources:

| Source | CMake executable target | Registered CTest name |
|---|---|---|
| `test_tensor_allocation.cpp` | `module_distributed_tensor_test_tensor_allocation_focused` | `test_tensor_allocation_distributed_tensor_FocusedTests` |
| `test_tensor_operations.cpp` | `module_distributed_tensor_test_tensor_operations_focused` | `test_tensor_operations_distributed_tensor_FocusedTests` |
| `test_tensor_performance.cpp` | `module_distributed_tensor_test_tensor_performance_focused` | `test_tensor_performance_distributed_tensor_FocusedTests` |

The registration applies the `distributed_tensor` label and a 120-second
timeout. This is a source/CMake inventory only: no configure, build, CTest
execution, pass count, coverage result, or CI result is asserted here.

`tests/CMakeLists.txt` also conditionally adds
`tests/epic3_distributed_tensor/`. Its CMake file registers the EPIC 3
phase/contract sources, including `distributed_planner_test.cc`,
`test_manifest_store_phase_a.cpp`,
`test_lifecycle_staleness_management.cpp`, `test_tensor_delta_log.cpp`,
`test_tensor_rebuild_fallback.cpp`, `test_tensor_shard_summary.cpp`,
`test_phase3_failure_semantics.cpp`, `test_phase4_contract_coverage.cpp`,
`test_tensor_storage_strategy.cpp`, `test_tensor_training_coordinator.cpp`,
`test_tensor_update_worker.cpp`, `integrity_verification_test.cc`, and
`test_phase_b_edge_cases.cpp`. It conditionally adds the separate
`integrity_verification_bench.cc` target when the benchmark dependency is
available. See that CMake file for exact guards, target names, labels, and
timeouts.

`DistributedPlannerContractTests` now includes source regressions for
projection encoding/decoding, canonical ordering, malformed and unsupported
payload rejection, deterministic multi-fragment merge, graph-backed planner
validation, and unsupported fragment payload failure. These test cases are
registered through the existing EPIC 3 planner target; none was built or run
for this change.

The root `tests/CMakeLists.txt` adds `tests/integration/` outside the legacy
root-test guard in both modular and non-modular configurations. No
distributed-tensor soak is registered there: the former
`test_distributed_tensor_soak.cpp` used only in-process queue, sync, and
routing stubs and has been removed. A Linux/gRPC-conditional
`ShardTransferGrpcTests` target in `tests/sharding/CMakeLists.txt` includes the
real mTLS fragment stream and manifest adapter with a test storage reader. An
additional case publishes a fixture summary through the local publisher, reopens
the database, fetches it via mTLS and the planner, and checks rejection of
an incorrect manifest digest and an unbound certificate. Its graph-validation
assertions are compiled only when the query and LLM targets exist. This is
fixture-driven publication, not an automatically wired production producer.
`ShardTransferStoreTests` also contains RocksDB-backed regressions for the
principal/shard/artifact mapping, immutable replay/conflict, size and digest
checks, and restart persistence. On 2026-11-24 the target passed 1/1 in CTest;
the complete `test_shard_transfer_grpc` executable passed 8/8 and its CTest
selection passed 1/1 on retry. A separate local minimal-profile `themis_server`
startup smoke published a projection, and a helper reopened RocksDB after
process exit to read its manifest and nonempty fragment. That smoke did not
test production configuration, graceful shutdown, power-loss durability, or a
client RPC against the running host.

## Benchmark registration

- `benchmarks/distributed_tensor/CMakeLists.txt` globs `bench_*.cpp`; its
  current local source is `bench_distributed_tensor_dedicated_gates.cpp`,
  which uses in-process stubs.
- `benchmarks/epic3_distributed_tensor/CMakeLists.txt` configures four
  standard benchmark sources (placement, integrity, recovery, distributed
  retrieval), plus partial-refit and summary-first targets, when
  `THEMIS_BUILD_BENCHMARKS` is enabled.

These registrations do not indicate that any executable was built or run.

## Nightly coverage gate

The nightly coverage workflow runs all CTest cases carrying the
`distributed_tensor` label and uploads the module LCOV/JSON report and a
per-path evidence file. The release-critical gate requires at least 70% line
and 60% branch coverage for `src/distributed_tensor/src/manifest_store.cpp`
and `src/distributed_tensor/src/artifact_manifest.cc`. A failed threshold is
not waived automatically; no path-specific exception is currently approved.
Workflow configuration is not evidence that a particular run passed. Use the
uploaded evidence from the exact commit when recording measured results.

## Collecting evidence

For a future validation run, use the repository's configured build preset and
record:

1. The exact commit, preset, compiler, platform, and CMake options.
2. The configure/build result for all applicable target names above.
3. CTest output and the exact registered test names, including failures and
   skipped tests, from the local, EPIC 3, and integration groups as applicable.
4. The benchmark binary/output separately from test results. Distinguish the
   local stub benchmark from EPIC 3 workload benchmarks; see
   [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md).
5. Any representative-hardware results with hardware and topology disclosed.

The EPIC 3 paths and registrations are present in the current CMake
configuration. Historical test counts and pass-status statements still require
their original execution artifacts; source registration alone does not confirm
that they passed.

## Focused validation evidence (2026-11-24)

The Linux WSL Debug build passed `ShardTransferStoreTests` (1/1) and
`ShardTransferGrpcTests` (1/1 on retry); direct execution of
`test_shard_transfer_grpc` passed 8/8. A separate manual minimal-profile host
smoke published artifact
`tspj1-524ac927fe0140255f04d6d3d9de9ec54f0b60d06ef605190e8e7e11a1c7e677`;
after the server process exited, a helper reopened the database and read the
manifest and a nonempty fragment. The host smoke used an HTTP-disabled build
with HSM unavailable and explicitly opted into the HSM stub. It is not
production-profile, graceful-shutdown, power-loss, or RPC-client evidence.
Trusted discovery, freshness/invalidation, continuous updates, benchmarks, and
soak coverage remain open.

## Startup snapshot under source mutation (2026-12-07)

The host now calls the same internal startup functions exercised by
`ShardFragmentGrpc.StartupProjectionUsesAtomicTenantSnapshotDuringMutations`.
The fixture runs a real RocksDB writer committing complete generations of a
query and 32 peers while startup loads one tenant snapshot, builds the
graph and publishes. Another 512 stable adapters lengthen the real snapshot
read. The test checks the returned train markers and compares each persisted
fragment byte-for-byte with
independently constructed complete old/new projections; cross-generation
query/peer combinations produce distinct reference bytes. It also checks all
544 decoded candidate keys and a foreign tenant record. At least two writer
counter advances must occur during one snapshot-loading call. This is a
function-level startup fixture, not a configured host-process or RPC test.

Linux/WSL, GCC 13.3, modular Debug/diagnostic, gRPC enabled, LLM and HTTP
disabled, existing source/build mirrors:

- `cmake --build /mnt/f/themis-e2e-tensor-modular-20261206 --target test_shard_transfer_grpc --parallel 2`:
  CMake regeneration stalled on filesystem I/O and was stopped; no CMake
  build or new CTest registration was verified.
- `ctest --test-dir /mnt/f/themis-e2e-tensor-modular-20261206 -R '^TensorStartupSnapshotTests$' --no-tests=error --output-on-failure`:
  failed before test selection with a maximum recursion-depth error in
  `module_erasure_test_erasure_coding_backend_focused[1]_include.cmake`.
  The interrupted build tree requires successful CMake regeneration before
  further CTest use.
- The existing Ninja compile and link rules were executed manually on an
  in-memory translation unit containing the unchanged fixture and new test
  from `test_shard_transfer_grpc.cpp`, with the real startup header and
  previously built module libraries. This compile/link passed. A direct
  compile of the entire current test source against the older mirror failed
  because unrelated current MVCC APIs are absent from that mirror.
- From `/mnt/f/themis-e2e-tensor-modular-20261206`:
  `bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc --gtest_filter=ShardFragmentGrpc.StartupProjectionUsesAtomicTenantSnapshotDuringMutations --gtest_repeat=5`
  passed 5/5 iterations. The manually linked binary contains only this
  excerpt, not the complete gRPC test suite; rebuild the normal target before
  using that build tree for other tests.
- Earlier 16- and 128-read versions with only 32 peers failed the overlap
  assertion in 3/5 and 1/5 iterations respectively; the final fixture uses
  the 512 additional real records to increase the overlap window. Scheduling
  remains nondeterministic and can still fail if no overlap is observed.
- The generated Ninja compile rule for `src/main_server.cpp` passed separately.
  The host was not linked or launched for this change.

The fixture does not test host configuration/authorization, listener startup,
production-profile execution, continuous refresh, crash/power-loss recovery,
or multi-node behavior. The source ID remains an operator label, not a revision
guarantee.

## Focused Linux gRPC validation evidence (2026-12-06)

- Environment: Linux/WSL Debug build tree
  `/mnt/f/themis-e2e-tensor-20261205`, gRPC enabled and LLM disabled.
- `tests/tensor/test_adapter_repository_snapshot.cpp` is discovered by the
  tensor test source glob. Its translation unit was manually compiled with the
  configured test flags because CMake did not regenerate after the source was
  added. The new `AdapterRepositorySnapshot.NeverMixesAtomicUpdates` case
  passed 1/1.
- The generated Ninja link rule was invoked with the current adapter-repository,
  tensor-storage, ANN frontdoor, and LLM-off codec objects before
  `cmake/libthemis_core.a`. The focused snapshot case passed 1/1, and the full
  executable passed 14/14 on a complete rerun. An initial full run had one
  transient `RaftPeerGrpc.AuthenticatedVoteAndDurableAppendEntries` mTLS
  failure; the isolated case and complete rerun passed.
- CMake regeneration in that WSL tree did not complete because of stalled
  Plan9-filesystem I/O. This Linux gRPC result is runtime evidence from a
  manually linked executable, not a CMake build of the gRPC target. The
  monolithic source-list entries for `AnnFrontdoor` and the
  `AdapterManifestCommand` LLM-off codec remain unverified.

## Focused Windows CMake/CTest snapshot validation (2026-12-06)

- Environment: Windows/MSVC 2022, Ninja, isolated Debug build, modular mode,
  tests enabled, documentation database, LLM, GPU, Vulkan, and HTTP server
  disabled. The isolated build directory was outside the repository.
- Configure command:

  ```sh
  cmake --preset windows-debug -B <build-dir> -DTHEMIS_BUILD_MODULAR=ON -DTHEMIS_BUILD_DOCS_DB=OFF -DTHEMIS_ENABLE_LLM=OFF -DTHEMIS_ENABLE_GPU=OFF -DTHEMIS_ENABLE_VULKAN=OFF -DTHEMIS_ENABLE_HTTP_SERVER=OFF
  ```

  Result: passed; CMake generated the Ninja build and discovered
  `test_adapter_repository_snapshot_tensor_FocusedTests`.
- Build command:

  ```sh
  cmake --build <build-dir> --target module_tensor_test_adapter_repository_snapshot_focused --parallel 4
  ```

  Result: passed.
- CTest command:

  ```sh
  $env:THEMIS_CTEST_STRICT_EVIDENCE='1'
  $env:THEMIS_CTEST_EMIT_TEST_OUTPUT='1'
  ctest --test-dir F:\CopilotSessionBuilds\ThemisDB-snapshot-502d2bad -C Debug -R '^test_adapter_repository_snapshot_tensor_FocusedTests$' -V
  ```

  Result: passed, 1/1 CTest test; the executable registered and passed both
  GoogleTests (`NeverMixesAtomicUpdates` and
  `PersistsAdapterForStartupPublisher`) in 2.08 seconds. Strict evidence mode
  was enabled to reject empty test registries.
- This verifies CMake discovery, compilation, and execution of the focused
  snapshot regression in this modular Windows configuration. It does not
  validate the Linux gRPC target's CMake linkage, the monolithic core source
  list, the distributed-tensor/EPIC 3 suites, or production startup.

## Startup snapshot and source-mutation validation (2026-12-07)

- `src/main_server.cpp` now uses `detail::loadStartupAdaptersSnapshot()` and
  `detail::publishStartupProjection()` to keep startup graph construction tied
  to exactly one tenant snapshot.
- The Linux gRPC fixture
  `ShardFragmentGrpc.StartupProjectionUsesAtomicTenantSnapshotDuringMutations`
  ran five repeated iterations. All 5/5 passed while 33 tenant adapter keys
  were mutated concurrently; 512 stable adapters and one foreign-tenant adapter
  covered tenant isolation and mixed-generation rejection.
- A fresh Windows serial build of `themis_server --parallel 1` passed and linked
  the startup helper. This is compile/link evidence for the configured host
  path, not a running production-profile host process.
- Remaining E2E gaps: live configured host startup under source mutation,
  production profile startup, power-loss durability, multi-node recovery,
  and release/benchmark sign-off.

## Focused Windows write-policy and commit-fault validation (2026-12-07)

- `RocksDBWrapper::Config::write_policy` now defaults to `WriteCommitted`.
  This removes the default startup/publication path from the previously
  observed `WriteUnprepared` debug `PreparedHeap` assertion case.
- `ShardArtifactFragmentStore::putBatch()` now calls
  `TransactionWrapper::rollbackWithStatus()` after a commit failure instead of
  discarding the rollback result. The public `StorageError` contract remains
  indeterminate and requires reconciliation by immutable artifact ID.
- A default-policy WAL `Sync()` fault direct run passed:

  ```powershell
  test_shard_transfer_store.exe --gtest_filter=ShardArtifactFragmentStoreTest.CommitSyncFailureRecoversAtomicPublicationAndAllowsRetry
  ```

  Result: 1/1 GoogleTest passed. The injected fault reached the batch commit,
  RocksDB was reopened, and the retry either found the complete batch unchanged
  or stored the complete batch.
- The snapshot CTest also passed 1/1:

  ```powershell
  ctest --test-dir build-msvc-windows-debug -C Debug -R '^test_adapter_repository_snapshot_tensor_FocusedTests$' --output-on-failure
  ```

  Result: passed, 1/1 CTest test.
- The complete `ShardTransferStoreTests` CTest passed 12/15 cases. Three
  teardown cases in Windows reported "The process cannot access the file
  because it is being used by another process"; all seven fragment-store cases,
  including the commit-sync fault, passed. This cleanup issue is not evidence
  of a storage commit failure.
- This verifies the default-policy fault path and snapshot components only.
  Configured host startup during concurrent source mutation, production
  profile startup, power-loss durability, multi-node recovery, and benchmark
  acceptance remain open.

## Focused Windows mTLS host E2E validation (2026-12-06)

- Revision: `8d2936d4d185531d72406fad7ea345da0b6f5cca` on `develop`.
- Environment: Windows/MSVC 2022 (MSVC 14.44.35207), Ninja, isolated Debug
  modular build tree `F:\CopilotSessionBuilds\ThemisDB-snapshot-502d2bad`;
  tests enabled and HTTP server disabled. This was a local degraded-development
  run, not a release or production profile.
- A fresh RocksDB database was seeded by
  `AdapterRepositorySnapshot.PersistsAdapterForStartupPublisher` with the
  configured query adapter and a separate same-tenant peer candidate. The
  focused test passed 1/1 when run directly with
  `THEMIS_E2E_ADAPTER_DB_PATH` set to the isolated database path.
- Host command:

  ```powershell
  & 'F:\CopilotSessionBuilds\ThemisDB-snapshot-502d2bad\bin\themis_server.exe' `
    --config "$env:TEMP\themis-distributed-tensor-e2e-502d2bad\server-e2e.json" `
    --data-dir "$env:TEMP\themis-distributed-tensor-e2e-502d2bad\adapter-db-e2e2" `
    --server-profile minimal --allow-stub-hsm --allow-degraded-build
  ```

  Result: the server opened the seeded database, started the ShardRPC listener
  on `127.0.0.1:61923` with mTLS, and completed startup publication. The
  configuration bound `principal-live` to `tenant-live`.
- A descriptor-set-driven Python gRPC client authenticated with the configured
  SPIFFE client certificate and CA, then verified:
  - one fresh catalog entry for `tenant-live`;
  - successful manifest (`tspjm1-...`) and projection payload (`tspj1-...`)
    stream retrieval, including sequence, correlation, final-frame, and
    declared-size checks;
  - manifest identity/scope fields and payload size/digest binding;
  - manifest SHA-256
    `f267584d12fd6d8907fe94e52509f038f66821d7498894a7a7d57950d2a4ce07`;
  - payload size 129 bytes and SHA-256
    `cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`;
  - a request for `wrong-shard` was rejected with `PERMISSION_DENIED`.
- After an ungraceful process termination, the host restarted against the same
  RocksDB and served the same artifact ID, manifest SHA-256, and payload
  SHA-256. A further publisher restart retained catalog timestamp
  `1796564187147` rather than refreshing it. This verifies process-restart
  persistence and non-refreshing idempotent publication, but does not simulate
  power loss or verify graceful shutdown.
- Negative startup check: the mTLS binding mapped `principal-live` to
  `tenant-other` while the publisher still requested `tenant-live`. The server
  exited with code 1 on the required RPC-authorized principal/tenant binding,
  stopped the listener, closed RocksDB, and did not publish a startup artifact.
- The configured 10-second maximum RPC deadline rejected a client request at
  exactly 10 seconds; the complete client run passed when bounded to 8 seconds.
  Each server process was stopped by terminating its specific process after
  validation, so graceful shutdown was not tested. Power-loss durability,
  production profile, wrong-principal/tenant startup rejection, concurrent
  source mutation, partial publication failure, and stale-catalog rejection
  remain open.

## Startup-order regression retest (2026-12-06)

- Rebuild command:

  ```powershell
  cmake --build 'F:\CopilotSessionBuilds\ThemisDB-snapshot-502d2bad' --target themis_server --parallel 4
  ```

  Result: passed. MSVC emitted the existing `THEMIS_HAS_CORE_GRPC` macro
  redefinition warning from `src/server/themis_core_grpc_service.cpp`.
- With the rebuilt server and the valid `tenant-live` fixture, startup logs
  recorded projection publication before the ShardRPC listener started. The
  external mTLS client again listed one catalog entry, fetched and verified
  the 426-byte manifest and 129-byte payload, and received
  `PERMISSION_DENIED` for `wrong-shard`. The manifest and payload SHA-256
  values matched the preceding E2E run.
- With `server-e2e-wrong-tenant.json`, the process exited with code 1 and logged
  the principal/tenant authorization error. Neither the gRPC service listening
  line nor the host's ShardRPC listening line appeared; the listener was never
  started for the rejected configuration.
- A live mTLS catalog request with `max_age_ms=1` returned zero entries; a
  subsequent `max_age_ms=86400000` request returned one `tenant-live` entry.
  This verifies the RPC catalog's age filter, not stale rejection through the
  integrated `LocalProjectionPublisher::loadRemote()` consumer. A stale-
  rejection assertion was added to the Linux fixture and its translation unit
  compiled with `THEMIS_TEST_HAS_DISTRIBUTED_TENSOR_RPC_ADAPTER=1`; the linked
  executable and CTest case have not yet run.
- This is Windows Debug/degraded-development evidence, not production-profile
  validation. Power-loss durability, concurrent source mutation, partial
  publication failure, and integrated `loadRemote()` stale rejection remain
  open. Listener-bind failure after publication was subsequently injected; see
  the readback validation below.

## Focused Windows listener-bind failure and catalog readback (2026-12-06)

- Environment: the same Windows Debug/degraded-development host fixture and
  RocksDB database described above. A temporary TCP listener occupied
  `127.0.0.1:61923`, while the publisher used
  `source_snapshot_id=snapshot-bind-failure-20261206`.
- The host logged publication of artifact
  `tspj1-a7337af7d03eca14c60d48997b17757d56fdf5fd609936d90873f4fcc78a36ea`
  before gRPC reported the address-in-use bind error. Startup then aborted with
  exit code 1 and RocksDB closed cleanly.
- After releasing the port, the same database was reopened with the publisher
  disabled. A descriptor-set-driven mTLS client called
  `ListTensorArtifacts` and received exactly one catalog entry for
  `tenant-live`, with the same artifact ID and publication timestamp
  `1796572357463`. This proves that the artifact remained discoverable after
  the failed startup and a clean database close/reopen, without republishing.
- The client then fetched the manifest and projection from that restarted host.
  It verified frame sequence, correlation IDs, final-frame and declared-size
  metadata, and both SHA-256 digests. The 435-byte manifest digest was
  `1170c5ecda3aa4ac81c8cb29a4bb2691dc38dd374511b677370c47426c293da7`; the
  129-byte projection digest was
  `cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`.
  The manifest's tenant, principal, shard, node, source label, artifact ID,
  size, and payload digest matched the fetched projection.
- Repeat run at 17:27 CET used the unique label
  `snapshot-bind-failure-repeat-20261206-1726`. Publication again preceded the
  bind failure and the host exited with code 1. After reopening the same
  database with publication disabled, the catalog page contained two fresh
  entries from the two runs; exactly one matched the repeat artifact
  `tspj1-3652d60b25cd54b87c8a4cb3ab58450f3bff36331feef068362ed905e59eee31`.
  The mTLS client fetched its 447-byte manifest
  (`1757671d7faa4c232b91770aed024a593e11daa92cd147d07cf141b4a1e685cc`) and
  129-byte projection
  (`cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`),
  verifying frame metadata, manifest scope, and payload digest again.
- This controlled development-profile check establishes the observed
  post-publication bind-failure behavior; it does not prove power-loss
  durability, production-profile behavior, or integrated `loadRemote()`
  stale rejection. The Linux gRPC target's CMake integration and updated CTest
  remain unverified.

## Focused Windows graceful-shutdown validation (2026-12-06)

- Environment: the Windows Debug/degraded-development host fixture described
  above, with the opt-in mTLS ShardRPC listener and RocksDB publisher enabled.
- The host received Ctrl+C and exited with code 0. The captured
  `graceful-verified-0734eeb3bdae4edba81ed859497d5f09.stderr.log` records
  shutdown signal handling, stopping the tensor fragment ShardRPC server,
  stopping `ShardService`, closing the database cleanly, and completing
  shutdown.
- This verifies controlled process shutdown and resource stop ordering for
  this development profile. It does not establish production-profile behavior,
  active-RPC drain under load, or power-loss durability.

## Linux gRPC CMake integration attempt (2026-12-06)

- Configure command:

  ```sh
  cmake -S /mnt/c/Projects/ThemisDB -B /tmp/themis-distributed-tensor-modular -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE= \
    -DTHEMIS_BUILD_MODULAR=ON -DTHEMIS_BUILD_TESTS=ON \
    -DTHEMIS_BUILD_DOCS_DB=OFF -DTHEMIS_BUILD_BENCHMARKS=OFF \
    -DTHEMIS_ENABLE_GRPC=ON -DTHEMIS_ENABLE_HTTP_SERVER=OFF \
    -DTHEMIS_ENABLE_LLM=OFF -DTHEMIS_ENABLE_GPU=OFF \
    -DTHEMIS_ENABLE_VULKAN=OFF -DTHEMIS_ENABLE_HSM=OFF \
    -DTHEMIS_AUTO_BOOTSTRAP_DEPS=OFF -DTHEMIS_MODELS_MODE=SKIP \
    -DTHEMIS_DIAGNOSTIC_MODE=ON -DTHEMIS_ALLOW_MISSING_ROCKSDB=OFF
  ```

- Result: configuration reached the module test-registration stage, then
  blocked in WSL `p9_client_rpc` while reading the repository from `/mnt/c`.
  The process was stopped after about seven minutes; no `build.ninja` was
  generated, so the updated Linux gRPC target was not built or run in that
  attempt. A later fresh mirrored-source configure/build/CTest run is recorded
  below.

## Focused Linux `loadRemote()` freshness execution (2026-12-06)

- Environment: Linux/WSL Debug build tree
  `/mnt/f/themis-e2e-tensor-20261205`, gRPC enabled and LLM disabled.
- The existing test translation-unit object contains
  `ShardFragmentGrpc.StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner`
  and its stale-catalog assertion. The missing distributed-tensor and integrity
  objects were compiled using entries from that tree's existing
  `compile_commands.json`. A separate executable was linked from the generated
  Ninja link command with those objects and the existing adapter objects;
  neither the configured test executable nor its build-tree output was
  overwritten.
- Command:

  ```sh
  /tmp/test_shard_transfer_grpc_freshness \
    --gtest_filter=ShardFragmentGrpc.StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner
  ```

  Result: passed, 1/1 GoogleTest case. The case exercises the mTLS-backed
  manifest-bound load and verifies that `loadRemote()` rejects the artifact
  after a 10 ms fixture delay when `max_age_ms` is 1.
- The same manually linked executable then ran without a filter in the same
  WSL invocation: all 14 tests across five suites passed in 81.31 seconds,
  including the integrated freshness case.
- This is focused runtime evidence from a manually linked executable. It does
  not establish a regenerated Linux CMake build, the configured target's
  linkage, CTest registration/execution, or the monolithic source-list state.
  The configure attempt above remains blocked on WSL filesystem I/O.

## Fresh modular Linux CMake/CTest validation (2026-12-06)

- Source: a local mirror of the current tracked and non-generated untracked
  worktree at `F:\themisdb-wsl-src-20261206` (`/mnt/f/themisdb-wsl-src-20261206`
  in WSL). This avoided the slow `/mnt/c` source path. The mirror has no Git
  metadata, so CMake used a configure-time build timestamp; this is not
  reproducible-build evidence.
- Configuration:

  ```sh
  cmake -S /mnt/f/themisdb-wsl-src-20261206 \
    -B /mnt/f/themis-e2e-tensor-modular-20261206 -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE= \
    -DTHEMIS_BUILD_MODULAR=ON -DTHEMIS_BUILD_TESTS=ON \
    -DTHEMIS_BUILD_DOCS_DB=OFF -DTHEMIS_BUILD_BENCHMARKS=OFF \
    -DTHEMIS_ENABLE_GRPC=ON -DTHEMIS_ENABLE_HTTP_SERVER=OFF \
    -DTHEMIS_ENABLE_LLM=OFF -DTHEMIS_ENABLE_GPU=OFF \
    -DTHEMIS_ENABLE_VULKAN=OFF -DTHEMIS_ENABLE_HSM=OFF \
    -DTHEMIS_AUTO_BOOTSTRAP_DEPS=OFF -DTHEMIS_MODELS_MODE=SKIP \
    -DTHEMIS_DIAGNOSTIC_MODE=ON -DTHEMIS_ALLOW_MISSING_ROCKSDB=OFF
  ```

  Result: passed; CMake generated the Ninja build and registered
  `ShardTransferGrpcTests`. Configuration and generation took 563.4 and
  580.8 seconds respectively.
- Build:

  ```sh
  cmake --build /mnt/f/themis-e2e-tensor-modular-20261206 \
    --target test_shard_transfer_grpc --parallel 12
  ```

  Result: passed, all 1,257 build actions completed, including the
  distributed-tensor library, ShardRPC adapter, and test executable.
- CTest:

  ```sh
  THEMIS_CTEST_STRICT_EVIDENCE=1 THEMIS_CTEST_EMIT_TEST_OUTPUT=1 \
    ctest --test-dir /mnt/f/themis-e2e-tensor-modular-20261206 \
    -R '^ShardTransferGrpcTests$' --output-on-failure
  ```

  Result: passed, 1/1 CTest test in 40.17 seconds. The registered executable
  includes `ShardFragmentGrpc.StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner`,
  including the stale `loadRemote()` rejection assertion.
- This establishes the modular Linux CMake target's linkage, registration, and
  runtime behavior in the stated Debug/diagnostic configuration. It does not
  validate the monolithic source list, production-profile behavior, or
  reproducible-build metadata.

## Automated startup publication and listener-bind failure regression (2026-12-07)

- The existing `ShardFragmentGrpc.StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner`
  fixture now holds an OS-assigned loopback port open while starting ShardRPC.
  The test requires the listener start to fail with the address already in use
  after a valid projection has been published.
- It then releases the port, destroys the failed server/publisher/store,
closes and reopens RocksDB, and verifies the committed manifest, exact
payload bytes, and payload SHA-256 are retained before starting the listener
successfully on the same endpoint. This proves clean-reopen retention after
listener startup failure; it is not power-loss evidence or a production
host-process run.
- Build command:

  ```sh
  cmake --build /mnt/f/themis-e2e-tensor-modular-20261206 \
    --target test_shard_transfer_grpc --parallel 12
  ```

  Result: passed in the existing modular Debug/diagnostic mirror.
- Focused runtime command:

  ```sh
  ./bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc \
    --gtest_filter=ShardFragmentGrpc.StoredProjectionFlowsThroughMtlsAndManifestBoundPlanner
  ```

  Result: passed, 1/1 GoogleTest case; gRPC reported the expected `Address
  already in use` while the test asserted the listener-start failure.
- Registered CTest command:

  ```sh
  THEMIS_CTEST_STRICT_EVIDENCE=1 THEMIS_CTEST_EMIT_TEST_OUTPUT=1 \
    ctest --test-dir /mnt/f/themis-e2e-tensor-modular-20261206 \
    -R '^ShardTransferGrpcTests$' --output-on-failure --no-tests=error
  ```

  Result: passed, 1/1 CTest test in 37.17 seconds after the exact-byte and
  digest assertions were added.

## Durable publication commit-sync fault and retry recovery (2026-12-07)

- The fragment-store test injects one `WritableFile::Sync()` error through the
  existing RocksDB `Env` configuration seam while `putBatch()` commits payload,
  manifest, and catalog records in one durable transaction.
- `putBatch()` returns `StorageError`. After clean close/reopen, the test checks
  that all three records are present or all are absent; retrying the same
  immutable IDs returns `Unchanged` or `Stored` according to the recovered
  state. This records commit-outcome ambiguity without accepting a partial
  publication.
- The test uses the supported `WriteCommitted` transaction policy. Injecting
  the same sync failure with the default `WriteUnprepared` policy triggers a
  RocksDB `PreparedHeap` debug assertion, so default-policy commit-error
  recovery is still unverified.
- Build command:

  ```sh
  cmake --build /mnt/f/themis-e2e-tensor-modular-20261206 \
    --target test_shard_transfer_store --parallel 12
  ```

  Result: passed in the existing modular Debug/diagnostic mirror.
- Focused runtime command:

  ```sh
  ./bin/tests_by_module/sharding/Debug/test_shard_transfer_store \
    --gtest_filter=ShardArtifactFragmentStoreTest.CommitSyncFailureRecoversAtomicPublicationAndAllowsRetry
  ```

  Result: passed, 1/1 GoogleTest case.
- Registered CTest command:

  ```sh
  THEMIS_CTEST_STRICT_EVIDENCE=1 THEMIS_CTEST_EMIT_TEST_OUTPUT=1 \
    ctest --test-dir /mnt/f/themis-e2e-tensor-modular-20261206 \
    -R '^ShardTransferStoreTests$' --output-on-failure --no-tests=error
  ```

  Result: passed, 1/1 CTest test in 10.16 seconds.

## Standard-profile Windows host smoke (2026-12-07)

- A Debug build of `themis_server.exe` was started with
  `--server-profile standard`, loopback host `127.0.0.1`, port `18765`, and a
  fresh temporary data directory. The process was started without
  `--allow-stub-hsm` or `--allow-degraded-build`.
- `GET http://127.0.0.1:18765/health` returned HTTP 200 with
  `status: "healthy"` and database edition/license metadata. The process held
  the expected listener on port `18765`.
- The server process was terminated specifically through the attached PowerShell
  session and the port was released. This verifies one standard-profile startup
  and health response in this Debug build; it does not verify graceful signal
  handling, production compiler/profile packaging, configured tensor
  publication, live source mutation, or release sign-off.

## Windows Release host smoke (2026-12-07)

- A focused build of `themis_server` in
  `C:\Projects\ThemisDB\build-msvc-windows-release` completed successfully.
- The Release binary started with `--server-profile standard`, loopback host
  `127.0.0.1`, port `18766`, and a fresh temporary data directory. It was
  started without `--allow-stub-hsm` or `--allow-degraded-build`.
- `GET http://127.0.0.1:18766/health` returned HTTP 200 with
  `status: "healthy"` and Community edition/license metadata. The listener was
  owned by the Release server process and port `18766` was released after the
  targeted process stop.
- Two earlier attempts on ports `28765` and `28766` exited with Windows socket
  bind error 10013 in this environment. They are not evidence of an application
  protocol or database failure.
- Startup logged a release build with gRPC build capability but inactive
  runtime gRPC feature request, an existing audit-chain integrity warning, and
  a provenance-store corruption warning tied to shared local state. These
  warnings do not block the health smoke but prevent a clean production
  startup/release claim.

## Windows Release configured tensor-publisher smoke (2026-12-07)

- The focused Windows Release `themis_server` binary started against the
  existing `server-e2e.json` configuration and
  `adapter-db-e2e2` data directory. The configuration enabled
  `tensor_fragment_rpc` with mTLS and
  `tensor_projection_publisher` for `tenant-live`.
- Startup logged publication of
  `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`
  for `tenant-live` on `shard-live`, before the `gRPC ShardService` listener
  started. The mTLS listener then reported
  `127.0.0.1:61923` and remained reachable.
- The HTTP listener at `127.0.0.1:18767` returned `/health` HTTP 200 while the
  tensor host was running.
- A descriptor-set-based Python gRPC client authenticated with the fixture CA,
  client certificate, and client key. `ListTensorArtifacts` returned entries
  for `tenant-live`, and a direct `FetchTensorFragment` request for the live
  startup artifact returned 129 bytes with SHA-256
  `cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`.
- The host process was targeted and stopped; TCP checks confirmed ports `61923`
  and `18767` were released.
- This proves configured Release startup, startup publication, mTLS catalog
  discovery, and payload fetch with the persisted adapter DB. It does not prove
  live source mutation during startup, multi-node replication, power-loss
  durability, or release sign-off.

## RocksDB host durability configuration (2026-12-07)

- `src/main_server.cpp` now maps `storage.force_sync_on_write` and
  `storage.wal_bytes_per_sync` into `RocksDBWrapper::Config`.
- `THEMIS_ROCKSDB_SYNC=1|0` now overrides the host database sync setting.
  Invalid environment values fail startup with an explicit configuration error.
- `RocksDBWrapper` now reports the effective per-write sync state instead of
  always warning that sync is disabled before applying `force_sync_on_write`.
- A focused Windows test
  `ShardArtifactFragmentStoreTest.ForceSyncOnWriteRequestsWalFsync` passed 1/1.
- Registered `ShardTransferStoreTests` CTest passed 1/1 in 9.06 seconds with
  the complete shard-artifact store suite.
- Build targets `test_shard_transfer_store` and `themis_server` passed in the
  Windows Debug CMake build.
- This proves effective configuration and WAL sync-ticker activity under a
  process test. It does not prove storage-media power-loss behavior, hardware
  fsync semantics, or that every host write path uses the wrapper options.
- This verifies a Windows Release standard-profile health response only. It
  does not verify TensorProjectionPublisher publication, live source mutation,
  gRPC/Tensor transport, TLS, graceful signal handling, power-loss durability,
  sustained load, or release sign-off.

## Sync-enabled Windows Release tensor host (2026-12-07)

- The rebuilt Windows Release `themis_server` was started with
  `THEMIS_ROCKSDB_SYNC=1`, the configured tensor mTLS publisher, and the
  persisted `adapter-db-e2e2`.
- The startup log reported
  `[DURABILITY] write_options_->sync=true` for the main database before
  publication, then recorded startup publication of
  `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`.
- The mTLS ShardRPC listener on `127.0.0.1:61923`, the HTTP health listener on
  `127.0.0.1:18768`, and `/health` HTTP 200 were all verified.
- The mTLS fetch returned 129 bytes with SHA-256
  `cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`.
- Targeted process stop released both listener ports.
- Separate cache wrapper instances (`.test-artifacts/themis_admin_cache` and
  the async-jobs cache) independently reported `sync=false`. This run proves
  the main database and tensor publication path applied the environment override;
  it does not claim that every internal cache DB also inherited it.
- This remains process/runtime evidence, not a hardware power-loss or media
  durability test.

## Opt-in startup-projection refresh implementation (2026-12-09)

- `src/main_server.cpp` now supports
  `tensor_projection_publisher.refresh_interval_ms`.
  `0` keeps startup-only behavior; positive values from `1000` through
  `86400000` start a bounded stop-aware refresh worker after the mTLS listener
  starts.
- Each cycle reloads one tenant point-in-time snapshot, rebuilds the graph,
  publishes the current projection, and keeps the previous artifact if refresh
  fails. Controlled host shutdown requests the worker to stop and joins it
  before ShardRPC/DB shutdown.
- `startup_projection.h` exposes `refreshStartupProjection()` and the existing
  `ShardFragmentGrpc.StartupProjectionUsesAtomicTenantSnapshotDuringMutations`
  test invokes it during source mutation.
- Windows Debug `themis_server` rebuilt successfully after the refresh-worker
  changes. A full Linux CMake rebuild of `test_shard_transfer_grpc` was started
  against the mirrored source but exceeded the focused validation timebox and
  was stopped before a CTest/result claim.
- Live Windows Debug runtime evidence on 2026-12-09 used
  `refresh_interval_ms: 1000` with `THEMIS_ROCKSDB_SYNC=1`. The host logged
  45 `Refreshed startup tensor projection snapshot` cycles for the unchanged
  artifact `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`.
  `/health` returned HTTP 200 and ports `61923`/`18770` were owned by the host.
  Stopping the process tree released both listener ports.
- An earlier post-refresh fetch using the expired fixture certificate failed
  before reaching the RPC; fresh-certificate readback is recorded below.
- On 2026-12-10, Linux CTest `TensorStartupSnapshotTests` passed 1/1 in
  58.28 seconds using the matching source mirror
  `F:\themisdb-wsl-src-20261206`. It overlaps atomic RocksDB source mutations
  with snapshot loading and `refreshStartupProjection()`, and verifies that
  each published fragment matches one complete source generation. The separate
  authenticated HTTP/refresh-helper case is recorded below; it does not exercise
  the private `main_server` refresh worker.
- Exact CTest command:
  `wsl.exe -d Ubuntu -- bash -lc 'THEMIS_CTEST_DISABLE_ON_DEMAND_BUILD=1 ctest --test-dir /mnt/f/themis-e2e-tensor-modular-20261206 -R "^TensorStartupSnapshotTests$" --output-on-failure'`
- The current source extends that test with a corrupt tenant record after a
  successful refresh. It expects snapshot loading to fail, checks the previous
  fragment and catalog remain unchanged, removes the corrupt record, and
  retries. This added coverage has not been built or executed; the earlier
  1/1 result does not cover it. It does not inject a publication-commit failure
  or exercise the private host worker.

## Bounded tenant snapshot visitor source coverage (2026-12-10)

- Added source regressions in
  `tests/tensor/test_adapter_repository_snapshot.cpp` for exact and
  one-over-record/byte limits, elapsed-time rejection, cancellation between
  callbacks, decoded TTTrain per-record and aggregate limits, and corrupt-record
  failure without a returned partial set. `tests/storage/test_tensor_train_decomposer.cpp`
  also checks exact and one-under decoded-size limits. Existing cases continue
  to cover tenant isolation, reopen, and atomic multi-record replacement.
- The opt-in host path now streams validated adapter descriptors from one
  backend snapshot into the fingerprint graph, with configurable record,
  aggregate-byte, per-record-byte, elapsed-time and decoded-train limits. It
  passes the worker stop token through snapshot enumeration and checks
  cancellation before publication. It decodes the borrowed backend value view
  without an intermediate serialized-vector copy. Graph exact trains are
  retained once per adapter; allocator overhead, graph-derived memory, and peak
  RSS are not measured.
- These new tests and host wiring are source-only under the user's no-build
  constraint. They have not been compiled or executed; the existing
  `TensorStartupSnapshotTests` pass does not cover these changes.

## Authenticated HTTP mutation during projection refresh (2026-12-10)

- `AuthenticatedTensorProjectionIntegrationTest.HttpTensorMutationSurvivesConcurrentProjectionRefresh`
  uses the real in-process HTTP server route
  `PUT /api/v1/llm/lora/adapters/{base_model_id}/tensor` with an `llm`-scoped,
  tenant-bound token and a test-only policy restricted to the two tensor routes
  used by the case. No production authorization configuration is changed.
- A `std::jthread` repeatedly calls the real
  `detail::refreshStartupProjection()` helper while eight authenticated HTTP
  PUTs update the peer adapter. The test records mutation/refresh overlap,
  performs a final refresh, and verifies that the published artifact ID and
  bytes change and that the persisted peer train contains the final vector.
- This is in-process route/helper evidence. It does not start the private
  `main_server` refresh worker or validate host-process startup, shutdown, or
  networked ShardRPC behavior.
- Windows Debug modular build command:
  `ninja -C "F:\CopilotSessionBuilds\ThemisDB\build\windows-debug" -j 8 module_server_test_api_integration_focused`
  passed.
- Isolated GoogleTest command:
  `"F:\CopilotSessionBuilds\ThemisDB\build\windows-debug\bin\tests_by_module\server\Debug\module_server_test_api_integration_focused.exe" --gtest_filter=AuthenticatedTensorProjectionIntegrationTest.HttpTensorMutationSurvivesConcurrentProjectionRefresh`
  passed 1/1 in 31.86 seconds.
- The registered wrapper command
  `ctest --test-dir "F:\CopilotSessionBuilds\ThemisDB\build\windows-debug" -R "^test_api_integration_server_FocusedTests$" --no-tests=error --output-on-failure`
  ran 11 GoogleTests: 10 passed, including this case, and one failed.
  `IsolatedTransactionApiIntegrationTest.CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress`
  failed because `persisted_after_pending.has_value()` was false at
  `tests/server/test_api_integration.cpp:2168`; running that transaction case
  alone reproduced the same failure. The registered server target is therefore
  not fully green.

## Authenticated host-process mutation reaches periodic refresh worker (2026-12-10)

- A Windows Debug/degraded-development `themis_server` process used an isolated
  F:-drive RocksDB fixture, `refresh_interval_ms: 1000`, HTTP listener
  `127.0.0.1:18786`, and ShardRPC listener `127.0.0.1:61984`.
- An authenticated tenant-bound
  `PUT /api/v1/llm/lora/adapters/model-peer/tensor` returned HTTP 200 with
  `{"adapter_id":"model-peer","domain":"legal","status":"stored","tenant_id":"tenant-live"}`.
- Before the mutation, the host logged artifact
  `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`.
  The next observed periodic refresh after the PUT logged
  `tspj1-ceeffb0c27fc8a54d9e37b448bf78944d6d5632e036392aa3b4ee29cd539523e`;
  subsequent refreshes retained the new ID. `/health` returned HTTP 200.
- This verifies that a persisted HTTP tensor mutation is consumed by the
  private `main_server` periodic worker in one host process. It is a manual
  process run, not a registered regression test; no post-mutation gRPC fragment
  readback was performed. The process was stopped by targeted PID termination,
  so this run does not add graceful-shutdown evidence. Production-profile
  behavior and power-loss durability remain unverified.
- The process, config, fixture database, and logs were isolated under
  `F:\CopilotSessionBuilds\ThemisDB\tmp\refresh-worker-e2e-20261210-1241`;
  that temporary directory was removed after capturing these results. The
  server binary and build tree were under
  `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug`.

## Post-mutation mTLS catalog and fragment readback (2026-12-10)

- A second isolated Windows Debug/degraded-development host run copied the
  unchanged adapter seed database to `F:\`, generated a fresh 30-day mTLS
  fixture, and enabled the 1-second publisher refresh. The client certificate
  SAN was `spiffe://themisdb.test/principal-live`.
- Authenticated `PUT /api/v1/llm/lora/adapters/model-peer/tensor` stored the
  tenant-bound peer tensor and returned HTTP 200. The host started with
  `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`;
  the next scheduled refresh published
  `tspj1-b2e4b63761072105a9cdb869f0c51c70f8b0448f0b3154beb3c4b14a3d5c7c72`.
  The updated ID appeared in 49 refresh log records, and `/health` remained
  HTTP 200.
- A fresh mTLS client found exactly one matching entry through
  `ListTensorArtifacts`, then fetched the new ID through `FetchTensorFragment`.
  It verified shard/artifact/correlation identity, zero-based frame sequence,
  declared total size, one final frame, and the payload digest: 129 bytes,
  SHA-256
  `27483d81faabbc2da5dd54b704f3d0740a4db2f9498d069d78b0c9adb7d64ff0`.
  The client used a 5-second RPC deadline under the configured 10-second
  maximum; a deadline equal to 10 seconds was rejected by the server's cap.
- The process was stopped by targeted PID termination and ports `18786` and
  `61984` were released. This remains a manual Debug/degraded-development
  process run; it does not establish production-profile or power-loss
  behavior. The transient run directory was
  `F:\CopilotSessionBuilds\ThemisDB\tmp\refresh-mtls-readback-20261210-1300`;
  it was removed after capturing the result.

## Fresh-certificate live refresh mTLS verification (2026-12-09)

- A fresh 30-day CA/server/client fixture was generated in WSL for
  `127.0.0.1` and SAN
  `spiffe://themisdb.test/principal-live`.
- The Windows Debug host ran the refresh worker with
  `refresh_interval_ms: 1000`, sync-enabled main DB, mTLS listener
  `127.0.0.1:61924`, and HTTP health listener `127.0.0.1:18772`.
- `/health` returned HTTP 200. The refresh host started and continued logging
  unchanged refresh cycles.
- A descriptor-set-driven gRPC client authenticated with the fresh fixture.
  `FetchTensorFragment` returned artifact
  `tspj1-5c75fcc53e276ff8345f939897be4306b4a99345745de291d5f86e7421e9e161`,
  129 bytes and SHA-256
  `cbcdcd2dfec08ac3a537c58d569dd7faeee954273be0b3082cbb742c1fe643e6`.
- A 24-hour catalog query returned zero entries because the persisted fixture
  timestamps were older than 24 hours. The maximum 365-day window returned
  three `tenant-live` catalog entries, including the fetched artifact.
- Targeted process stop released ports `61924` and `18772`.
- This verifies live refresh worker execution and a fresh-certificate mTLS
  catalog/fetch path. It does not prove source mutation during refresh or
  hardware power-loss durability.

## Focused snapshot/store rerun (2026-12-09)

- `test_adapter_repository_snapshot_tensor_FocusedTests` passed 1/1 in
  30.54 seconds under the current Windows Debug build.
- `ShardTransferStoreTests` passed historically 1/1 in 9.06 seconds. A new
  parallel rerun reached the existing 60-second CTest timeout, while an isolated
  rerun was blocked by a transient PowerShell host error
  `C:\Program Files\PowerShell\7\pwsh.dll` not found. This is a validation
  environment issue, not a demonstrated store-test failure.

## Tenant tensor live-mutation API implementation (2026-12-10)

- `LoRAApiHandler` now routes
  `PUT /api/v1/llm/lora/adapters/{base_model_id}/tensor` through an
  authorized tenant mutator. The route requires the server authorizer and
  verified tenant, validates TT mode sizes/core dimensions/bond ranks/finite
  data and byte/count ceilings, and calls `AdapterRepository::store()` under
  the tenant namespace.
- Focused tests cover successful tenant/model/domain mutation, missing-tenant
  rejection and malformed-core rejection.
- The Windows Debug configuration and artifacts used the F:-based
  `vscode-windows-debug` configure preset with its MSVC/Windows SDK environment:
  `cmake --preset vscode-windows-debug` — passed; build tree:
  `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug`.
- Focused build:
  `cmake --build F:\CopilotSessionBuilds\ThemisDB\build\windows-debug --target module_server_test_lora_api_handler_focused_focused --parallel 8`
  — passed.
- Focused test:
  `F:\CopilotSessionBuilds\ThemisDB\build\windows-debug\bin\tests_by_module\server\Debug\module_server_test_lora_api_handler_focused_focused.exe --gtest_filter=LoraApiTrainingTest.TenantTensorMutation*`
  — 3/3 tests passed in 59 ms.

## Three-node Raft leader-crash recovery (2026-12-07)

The Linux gRPC executable in the complete mirror
`/mnt/f/themis-e2e-tensor-20261205` ran
`RaftPeerGrpc.LeaderProcessCrashAndRestartPreservesJournalCommit`
with `--gtest_repeat=3`.

- Result: 3/3 passed.
- The 3-node fixture replicated a committed Raft prefix to both followers,
  SIGKILL-terminated the leader, elected a follower, and verified that the
  elected term and commit index advanced without losing the committed prefix.
- Restarting the old leader preserved its durable term and committed index and
  restored the mTLS Raft peer endpoint.
- This test was manually executed from the complete mirror executable.
  CMake regeneration and CTest execution of the newly registered
  `RaftLeaderCrashRecoveryTests` target remain open.
- This proves 3-node Raft transport/crash recovery, not distributed-tensor
  manifest replication, real production topology, storage-media power loss,
  or release sign-off.

## Post-commit process-exit recovery (2026-12-07)

The Linux-only `TensorFragmentProcessRecoveryTests` registration selects
`ShardArtifactFragmentProcessRecovery.CommittedBatchSurvivesImmediateExit`.
A freshly exec'd child opens RocksDB with the configured default write policy,
commits the payload, manifest fragment and catalog record in one `putBatch()`,
then calls `_exit(77)` without closing or destructing the store or database.
The parent checks that exit code, reopens RocksDB, compares all three records
byte-for-byte, verifies catalog discovery and timestamp, and retries the same
batch expecting `Unchanged`. This covers recovery after a successful commit,
not crashes during commit.

Linux WSL, GCC 13.3, modular Debug/diagnostic mirror
`/mnt/f/themis-e2e-tensor-modular-20261206`:

- `cmake --build . --target test_shard_transfer_store --parallel 2` was stopped
  during CMake regeneration after over three minutes of filesystem I/O; no
  regenerated CTest registration or completed CMake build is claimed.
- The existing Ninja compile and link commands were executed directly against
  the updated mirror; both passed:

  ```sh
  ninja -t commands test_shard_transfer_store | grep '^/usr/bin/c++ .* -c .*test_shard_transfer_store.cpp$' | sh
  ninja -t commands test_shard_transfer_store | grep '^: && /usr/bin/c++ .*test_shard_transfer_store.cpp.o -o bin/tests_by_module/sharding/Debug/test_shard_transfer_store ' | sh
  ```

  The mirrored fragment-store and RocksDB wrapper sources and headers match
  the workspace. This uses previously built module libraries.
- `bin/tests_by_module/sharding/Debug/test_shard_transfer_store
  --gtest_filter=ShardArtifactFragmentProcessRecovery.CommittedBatchSurvivesImmediateExit`
  passed 1/1 in 887 ms from that build directory.

This is process-exit recovery evidence on the test filesystem, not proof of
production-profile behavior, storage-media power-loss durability, or
multi-node recovery. The registration itself remains unverified until
successful CMake regeneration and CTest execution.

## Validation attempt (2026-10-31)

- Configure command: `cmake -S . -B /tmp/themis-distributed-tensor-build
  -DCMAKE_TOOLCHAIN_FILE= -DTHEMIS_ALLOW_MISSING_ROCKSDB=ON
  -DTHEMIS_DIAGNOSTIC_MODE=ON -DTHEMIS_BUILD_TESTS=ON
  -DTHEMIS_BUILD_BENCHMARKS=ON -DCMAKE_BUILD_TYPE=Debug`.
- Environment: CMake 3.31.6, GNU 13.3.0, Linux x86_64.
- Result: configuration stopped at `cmake/Dependencies.cmake:727` because the
  required `fmt` library was not found. The build tree was not generated, so no
  module or EPIC 3 test/benchmark target could be built or run.
- A standalone syntax-only compile of
  `include/distributed_tensor/tensor_storage_strategy.h` passed with C++20; the
  same header was rejected with C++17 at `std::span`, confirming its language
  requirement. This does not substitute for building the CMake target.
- `python3 tests/test_ai_dev_llm_wiki_sync.py` passed all 3 wiki-sync regression
  tests; these do not test the distributed-tensor module.

## Focused Windows Debug distributed-tensor CTest label (2026-12-10)

- Exact command:
  `ctest --test-dir "F:\CopilotSessionBuilds\ThemisDB\build\windows-debug" -L distributed_tensor --output-on-failure -j 1 --timeout 60`
- Result: 17/17 tests passed in 224.44 seconds: three focused module tests
  and fourteen focused EPIC 3 tests. The last test, `PhaseBEdgeCaseTests`, took
  148.16 seconds and completed within its test timeout.
- The command executed the configured Windows Debug CTest label; it did not
  rebuild targets. This is focused test evidence, not production-profile,
  benchmark, or soak evidence.

## Current evidence gaps

- The focused `distributed_tensor` CTest label passed 17/17; broader soak and
  representative-production coverage remain open. The focused gRPC executable
  has separate Linux runtime evidence recorded above, and its modular Linux
  CMake target and CTest pass in the mirrored Debug/diagnostic configuration.
  The monolithic source-list changes remain unverified.
- No benchmark was built or run; no representative-hardware measurements or
  production sign-off are recorded here.
- The configured sources do not, on their own, establish coverage adequacy for
  every production integration path.
- The catalog timestamp replay regression confirms that
  `CreateIfAbsentWithNewFragment` retains the first timestamp when the same
  fragment is retried with a later timestamp, and the original timestamp is
  still observable within its age bound. On 2026-12-06, the modular Linux
  mirrored-source build of `test_shard_transfer_store` passed and strict CTest
  selection passed `ShardTransferStoreTests` 1/1.
- On 2026-12-07, the modular Linux mirror reran strict CTest and passed
  `test_adapter_repository_snapshot_tensor_FocusedTests` 1/1 in 10.36 seconds.
  The target exercises concurrent atomic adapter updates and snapshot reads,
  including tenant isolation and reopen/persisted snapshot behavior. It
  proves snapshot consistency, not configured host startup under concurrent
  mutation or power-loss durability.
