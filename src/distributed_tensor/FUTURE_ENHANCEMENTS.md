# Distributed Tensor Module - Future Enhancements

**Last Updated:** 2026-12-10
**Source level:** Level 1 — module implementation
**SOT domain:** module-behavior
**Canonical references:** `src/distributed_tensor/CMakeLists.txt`, `include/distributed_tensor/graph_summary_projection.h`, `include/distributed_tensor/shard_rpc_fragment_fetcher.h`, `include/sharding/shard_artifact_fragment_store.h`, `include/sharding/shard_rpc_server.h`, `src/main_server.cpp`, `proto/sharding/shard_rpc.proto`, `tests/sharding/CMakeLists.txt`, `tests/sharding/test_shard_transfer_store.cpp`, `tests/sharding/test_shard_transfer_grpc.cpp`, `tests/epic3_distributed_tensor/CMakeLists.txt`, `tests/distributed_tensor/CMakeLists.txt`, `benchmarks/epic3_distributed_tensor/CMakeLists.txt`, `benchmarks/distributed_tensor/CMakeLists.txt`, `PERFORMANCE_EXPECTATIONS.md`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot Coding Agent
Human_Review: false
Human_Author: unknown
Exact model backend not verifiable from final document text alone.
-->

<!-- Status: current | validated: 2026-07-17 -->
<!-- Links: README.md · ROADMAP.md · PERFORMANCE_EXPECTATIONS.md -->

> The EPIC 3 phase-5 source paths below exist and are configured by
> `benchmarks/epic3_distributed_tensor/CMakeLists.txt` when benchmarks are
> enabled. Their numeric targets are criteria, not measured outcomes. The
> separate `bench_distributed_tensor_dedicated_gates.cpp` uses in-process
> stubs and is not production performance evidence. See
> [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md).

## Scope

- evolve EPIC 3 contracts into production distributed tensor behavior
- harden resiliency and integrity guarantees across distributed lifecycle paths
- promote only from deterministic benchmark and fault-test evidence

## Design Constraints

- preserve compatibility across EPIC 1/2/3 dependency boundaries
- maintain explicit integrity/recovery semantics under failure conditions
- keep distributed behavior diagnosable and bounded under degraded states

## Required Interfaces

- placement, planner, integrity, recovery, and infrastructure runtime APIs must emit benchmarkable metrics
- planned EPIC 3 benchmark targets should remain mapped to their workload sources in `benchmarks/epic3_distributed_tensor/`
- result bundles must satisfy the gate schema referenced by `release_gate_manifest_epic3.json`
- exact fragment fetches must bind peer, shard, artifact, manifest SHA-256, deadline, and byte ceilings; the optional ShardRPC adapter provides this transport contract when gRPC and sharding are enabled
- The host has a versioned `(principal_id, shard_id, artifact_id)` RocksDB
  mapping, opt-in mTLS serving, and a one-shot startup publisher from validated
  tenant adapter records. Startup enumeration must read keys and adapter bytes
  from one backend point-in-time snapshot and fail closed when atomic snapshot
  reads are unsupported or any key/record is invalid. The operator-provided
  `source_snapshot_id` is a label, not a backend revision. Bounded tenant-scoped catalog discovery,
  first-publication timestamps, freshness filtering, and durable local
  revocation are implemented. Catalog time is not an exact source revision or
  producer-authenticity proof. The host starts the ShardRPC listener only after
  publisher configuration validation and startup publication succeed. An opt-in
  periodic refresh reloads one tenant point-in-time snapshot through a bounded
  visitor with configurable record/serialized-byte/time limits, logical
  decoded-train budgets, and cooperative cancellation; decoded accounting
  excludes allocator overhead and derived graph state. Cluster-wide revocation
  and multi-shard publication remain
  future work. Focused boundary and cancellation tests are not yet validated.

## Implementation Notes

- phase-5 metadata now defines canonical seed `42`, representative topologies, and gate identities
- runtime benchmark sources should be added only alongside the corresponding distributed tensor implementation sources
- phase-6 acceptance documentation must consume recorded pass/fail outputs instead of narrative-only status claims
- `ShardArtifactFragmentStore` owns immutable, principal-scoped payload
  persistence with synchronous WAL commits. It supports atomic
  fragment/catalog/auxiliary-record publication batches, non-refreshing
  first-publication timestamps, bounded tenant-scoped catalog listing,
  stale/revoked filtering, and durable artifact revocation. Adapter startup
  enumeration uses `AdapterRepository::forEachAdapterSnapshot()` for a single
  tenant-scoped backend view and does not retain a separate serialized and
  decoded full-set buffer. Deserialization applies aggregate and per-record
  logical train-byte budgets before vector allocation; these are not RSS
  guarantees. Its concurrent-update regression passed in a
  manually linked Linux test run and separately passed 1/1 through the generated
  tensor CMake target and CTest in an isolated Windows Debug modular build. This
  does not verify the Linux gRPC target's CMake linkage or the monolithic source
  list. The Windows Debug
  build passed for `test_shard_transfer_store` and `themis_server`; the focused
  catalog gtests passed 6/6. On 2026-12-06 the manually linked Linux gRPC
  executable passed 14/14 tests, including catalog/manifest cases and the
  adapter snapshot regression. An initial run had one transient Raft mTLS
  failure; the isolated case and a complete rerun passed. The manual link
  supplied the LLM-off codec and ANN frontdoor objects. CMake regeneration
  stalled on WSL filesystem I/O, so the Linux gRPC target's CMake link
  configuration, monolithic source-list integration, and Linux server build
  remain unverified. Existing Linux `ShardTransferGrpcTests`
  fixture evidence from 2026-11-24 covers local publication, RocksDB reopen,
  mTLS manifest retrieval, and manifest-bound planning, but predates the
  catalog RPC. A local
  Windows Debug/degraded-development minimal-profile host run published from a
  persisted query/peer adapter pair. An external mTLS gRPC client listed the
  tenant catalog entry, fetched the manifest and payload, verified frame
  metadata and SHA-256 binding, and confirmed wrong-shard rejection. This is
  not production-profile or power-loss evidence. A separate controlled Ctrl+C
  shutdown exited with code 0 after stopping ShardRPC/gRPC and closing RocksDB.
  An ungraceful process restart served the same artifact and hashes, and a
  further publisher restart retained the original catalog timestamp. A
  principal/tenant mismatch configuration exited startup without publishing.
  A controlled listener-bind failure after commit was subsequently observed:
  the Windows Debug/degraded-development host aborted with exit code 1, and a
  publisher-disabled restart still listed the committed artifact and fetched
  its manifest/payload over mTLS after clean close/reopen, verifying frame
  metadata and manifest-bound SHA-256. Source mutation, partial publication
  failure, power loss, and stale-catalog consumer behavior remain open. A
  `loadRemote()` stale-rejection assertion is now in the Linux gRPC fixture and
  passed in a fresh modular CMake build; `ShardTransferGrpcTests` passed 1/1 in
  the mirrored Debug/diagnostic configuration. The earlier `/mnt/c` configure
  remains blocked on WSL filesystem I/O, but the mirrored-source build and CTest
  completed. The publisher can run an opt-in bounded refresh interval; its source
  snapshot field remains an explicit operator label, not an exact source revision.
  Publications without catalog timestamps are intentionally undiscoverable and
  require republication.
- `GraphSummaryProjectionCodec` defines the bounded `TSPJ` version-1 adapter-similarity payload and the planner merges decoded candidates before `GraphTruthValidator`. Unknown or invalid formats remain fail-closed; arbitrary tensor weights are not projectable through this contract

## Test Strategy

- extend the configured tests in `tests/epic3_distributed_tensor/` for contract, degraded-mode, and fault-path scenarios
- keep catalog tests covering deterministic bounded paging, tenant isolation, stale/revoked filtering, non-refreshing replay, persistence across reopen, and mTLS response binding; require a regenerated CMake target build and CTest run in addition to the passing manual-link Linux gRPC execution before treating build integration as verified
- automate the ShardRPC listener-bind failure case after startup publication and assert that the committed artifact remains discoverable after clean close/reopen without republishing; retain power-loss durability as a separate gate
- keep integrity and recovery tests aligned with the benchmark profile topology assumptions
- require isolated reruns for any failed benchmark gate before thresholds are reconsidered

## Performance Targets

- planner latency p99 `<= 750 µs`
- placement throughput `>= 25,000 ops/s`
- integrity verification success ratio `>= 0.999`
- degraded rebuild convergence `<= 30,000 ms`
- control-plane degraded availability ratio `>= 0.99`
- variance ceiling `<= 5.0%`

## Security / Reliability

- integrity regressions must be visible in both test and benchmark evidence
- degraded-mode behavior must never be promoted without explicit gate outcomes
- acceptance remains blocked until runtime evidence is attached for every Phase 5 profile
