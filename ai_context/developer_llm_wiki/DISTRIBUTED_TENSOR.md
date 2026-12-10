---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-10"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/distributed_tensor/*.h; include/sharding/shard_artifact_fragment_store.h; include/sharding/shard_rpc_client.h; include/sharding/shard_rpc_server.h; src/distributed_tensor/CMakeLists.txt; src/distributed_tensor/README.md; src/distributed_tensor/ARCHITECTURE.md; src/sharding/shard_artifact_fragment_store.cpp; src/sharding/shard_rpc_client.cpp; src/sharding/shard_rpc_server.cpp; proto/sharding/shard_rpc.proto; tests/distributed_tensor/CMakeLists.txt; tests/epic3_distributed_tensor/CMakeLists.txt; tests/sharding/test_shard_transfer_store.cpp; tests/sharding/test_shard_transfer_grpc.cpp; benchmarks/distributed_tensor/CMakeLists.txt; benchmarks/epic3_distributed_tensor/CMakeLists.txt"
---

> Exact model backend not verifiable from final document text alone.

# Distributed Tensor — Developer LLM Wiki

Curated orientation for implementation and review in `distributed_tensor`.
This is secondary context, not a source of release status: public headers and
implementation establish behavior, CMake files establish registration, and
recorded test/benchmark output establishes execution evidence.

## Module shape and flow

The module builds the static `themis_distributed_tensor` library. Its public
headers are in [`include/distributed_tensor/`](../../include/distributed_tensor/);
implementation and internal support code are in
[`src/distributed_tensor/`](../../src/distributed_tensor/). The target links
`themis_base` and conditionally links `themis_core` and `themis_tensor` when
those targets exist.

The public surfaces compose, but do not by themselves establish a networked
end-to-end service:

1. A caller creates an `ArtifactManifest` with metadata and shard placements.
2. `DefaultShardPlacementStrategy::compute_placement()` returns a plan from
   artifact/shard sizes, node capacity, and constraints; the caller applies the
   placements.
3. `DefaultDistributedTensorPlanner::plan_tensor_retrieval()` validates
   manifest and lifecycle conditions and returns shard IDs and estimates; it
   does not fetch shard data.
4. The separate `DistributedTensorPlanner` supports summary-first routing and
   exact-on-demand requests. Its manifest overload binds peer, shard, artifact,
   digest, and response ceiling. When gRPC and sharding are enabled,
   `ShardRPCFragmentFetcher` implements `IFragmentFetcher` over the real
   ShardRPC gRPC/mTLS stream and verifies returned bytes against the trusted
   manifest digest. `ShardArtifactFragmentStore` provides an immutable,
   versioned RocksDB mapping from `(principal_id, shard_id, artifact_id)` to
   complete payload bytes and a verified SHA-256. `main_server.cpp` starts the
   server/reader only when `sharding.tensor_fragment_rpc.enabled` is explicit
   and requires verified mTLS plus identity-to-principal bindings. Publishers
   must persist bytes before publishing the matching manifest. The Linux
   `ShardTransferGrpcTests` fixture stores tenant adapters through
   `AdapterRepository`, reopens RocksDB, reloads the records to build its
   fingerprint graph, then exercises publication, mTLS retrieval, and
   manifest-bound planning. The two focused gtests passed 2/2, the complete
   executable passed 8/8, and the CTest selection passed 1/1 on 2026-11-24.
   `LocalProjectionPublisher` commits the payload fragment, local manifest record,
   mTLS-readable manifest fragment, and first-publication catalog timestamp in
   one synchronous RocksDB transaction;
   identical retries are unchanged and mismatched batches fail closed.
   `revoke()` durably revokes both artifact fragment IDs from local/mTLS reads
   and catalog listings.
   `publishFromGraph()` derives a summary from a tenant-checked
   fingerprint graph. Remote loading requires a trusted artifact ID and established
   peer/principal bindings. An opt-in `main_server` configuration now loads
   validated adapter trains for one tenant and publishes one query projection
   at startup; a positive
   `sharding.tensor_projection_publisher.refresh_interval_ms` (1000-86400000)
   enables periodic polling, while `0` keeps startup-only behavior. Persisted
   writes are observed on a later successful refresh, not through write-triggered
   publication. Its source ID is operator-supplied, and it requires an exact
   principal/tenant pair in the mTLS identity bindings. Each principal is
   configured for one tenant; missing or conflicting assignments fail startup.
   The RPC listener starts only after publisher
   validation and publication succeed, so an authorization mismatch exits
   before listener startup. A controlled Windows Debug/degraded-development
   bind-failure run confirmed that publication was committed before the
   listener error; after startup aborted, a publisher-disabled restart still
   listed the artifact and fetched its manifest/payload over mTLS from the
   reopened RocksDB, checking frame metadata and manifest-bound SHA-256.
   Startup does not automatically roll it back. This proves clean
   close/reopen retention and retrieval, not power-loss durability. This is
   static operator-managed policy, not a
   dynamic authorization service. Adapter keys and bytes are loaded through
   one `loadAdaptersSnapshot()` RocksDB point-in-time snapshot before graph
   construction. The publication manifest explicitly identifies
   `source_kind=operator_snapshot_label` plus `source_revision=none`.
   This is an operator-label contract, not a backend/source revision guarantee.
   A Windows Debug/degraded-development minimal-profile host run published
   from a persisted query/peer adapter pair. An external mTLS gRPC client
   listed the tenant-scoped catalog entry, fetched and SHA-256-verified the
   manifest and payload, and confirmed wrong-shard rejection. A separate
   controlled Ctrl+C shutdown exited with code 0 after stopping ShardRPC/gRPC
   and closing RocksDB. A controlled Windows Debug/degraded-development
   listener-bind failure returned exit code 1 after publication; a
   publisher-disabled restart listed the retained catalog entry and fetched
   its manifest/payload over mTLS after clean close/reopen. Production
   configuration and power-loss behavior remain unverified. A bounded
   tenant-scoped `ListTensorArtifacts`
   RPC lists non-revoked publications within a consumer-selected age window
   (maximum 365 days); `loadRemote()` defaults to 24 hours and uses a shared
   catalog/fragment deadline. Identical replay does not refresh publication
   time, and pre-catalog records are undiscoverable and require republication.
   Catalog time is local publication age, not an exact source revision or
   producer-authenticity proof. Revocation is local/durable and does not
   propagate cluster-wide. Repository-level backend snapshot consistency is
   now implemented and its tensor CTest is recorded as passing. The configured
   host-publication happy path is verified in the Windows Debug/degraded-
   development run; an ungraceful restart served the same artifact and hashes,
   and a further publisher restart retained its catalog timestamp. A
   principal/tenant mismatch configuration exited startup before listener
   startup and without publishing. A live mTLS catalog request returned no
   entries for a 1 ms age window and one entry for 24 hours. On 2026-12-06 the
   integrated `loadRemote()` stale-rejection assertion passed 1/1 in a
   manually linked Linux gRPC executable, using a 10 ms fixture delay and a
   1 ms maximum age; the complete manually linked executable passed 14/14
   tests including this case. A fresh modular CMake build from a local source
   mirror then built the registered gRPC target and passed
   `ShardTransferGrpcTests` 1/1 with strict evidence. The `/mnt/c` configure
   attempt remains blocked on WSL filesystem I/O; the mirrored Debug/diagnostic
   build is not production-profile evidence. A separate authenticated HTTP
   mutation was observed changing the artifact ID through the private periodic
   host worker in a Windows Debug/degraded-development process run. A fresh
   mTLS client cataloged and fetched the updated artifact, verifying its
   129-byte payload and SHA-256; partial-refresh failure behavior, production
   profile, and power-loss remain unverified. The snapshot test now includes
   corrupt-record retention and retry assertions in source; these additions
   have not been built or run and do not test commit faults or the host worker.
   Snapshot loading still materializes the complete tenant set
   without byte/record bounds or cancellation; this is tracked in the tensor
   roadmap. Periodic refresh is implemented, with a 45-cycle unchanged Windows
   run recorded below; cluster-wide revocation and multi-shard publication
   remain open.
   On 2026-12-06 the Linux gRPC test executable passed 14/14 tests, including
   catalog, manifest-state, and adapter-snapshot cases, after a manual link
   workaround for the LLM-off codec symbol. A separate adapter-snapshot tensor
   target was discovered, built, and passed CTest 1/1 in an isolated Windows
   Debug modular configuration. The Linux gRPC target's CMake linkage and the
   monolithic source list remain unverified. When `TensorMidLayer`
   queries an adapter repository, it rejects a mismatched or empty tenant;
   graph fallback also checks the registered query tenant under the graph lock.
   Neither check authenticates the caller or validates injected candidates.
   `TensorRAGPipeline` now requires an explicit tenant and scope when a tensor
   mid-layer is attached; its session ID is only correlation data. The host
   must authenticate and authorize that context.
   `TensorMidLayer::summarizeFederatedShards()` loops over local providers; it
   does not invoke ShardRPC and must not be described as remote shard execution.
   There is no mapping to
   `TensorNetworkStorageEngine` field keys.
   `GraphSummaryProjectionCodec` accepts only a bounded, versioned
   adapter-similarity payload and the public planner passes its merged
   candidates to `GraphTruthValidator`; arbitrary tensor payloads remain
   unsupported.
5. Integrity and recovery APIs operate on the supplied manifest, receipt, and
   recovery request; they do not execute placement or network operations.
6. The internal `ManifestStore` persists validated manifest metadata through
   the RocksDB-backed `RocksDBWrapper`. It requires a caller-provided database
   path, writes WAL-backed synchronous batches, and rejects corrupt records on
   open. This persists local placement metadata only; it does not replicate
   records or shard payloads to other nodes. Lifecycle invalidation, exact-graph
   fallback, staleness, recovery, lock, and snapshot-update implementations are
   part of the module target's private source set. `SnapshotBasedUpdateWorker`
   requires the injected borrowed store for successful update publication;
   missing-store and rejected-write paths fail closed and surface an error.
   Source regressions now verify persisted metadata and no-store failure, but
   have not been built or run. No production host construction site is
   established for this internal worker.

`TensorTrainingCoordinator` invokes worker callbacks synchronously in-process
and does not implement distributed worker execution. Its job, result, queue,
and worker state is synchronized; only one job runs per coordinator at a time.
Callbacks execute outside its mutex, and each run retains immutable job and
worker snapshots. Cancellation is cooperative and cannot interrupt a callback
already in progress. Worker exceptions become failed attempts within the
configured retry limit; a worker shared across coordinator instances must
synchronize its own state. Configuration is supplied through API value types,
including planner, transport, storage strategy, and placement options; there is
no module configuration file. See the [architecture guide](../../src/distributed_tensor/ARCHITECTURE.md)
for the component map and configuration inventory.

The public declarations under `include/distributed_tensor/` remain in
`themis::distributed_tensor`. Source-private manifest/class definitions and
summary-first planner types under `src/distributed_tensor/include/` use
`themis::distributed_tensor::detail`; these similarly named manifest, class,
planner, routing, retrieval, and fragment types are distinct from the public
API types.

## Public contract and limitations

- The public API requires C++20: `tensor_storage_strategy.h` includes
  `<span>` and exposes `std::span`. The CMake target propagates
  `cxx_std_20` to consumers linking the target. Direct users of the installed
  headers must also compile as C++20.
- The default module target compiles root-level `integrity_verification.cc`,
  which now uses OpenSSL EVP SHA-256 when OpenSSL Crypto is available and fails
  closed otherwise. The versioned receipt binds the artifact ID, manifest
  content hash/version, and declared shard digests, not all metadata or raw
  shard bytes; callers must use `verify_shard()` for raw bytes. Neither
  operation authenticates the producer. The nested implementation remains
  outside the product target and is compiled into EPIC-3 test/benchmark
  targets only when OpenSSL is found. `ArtifactManifest::compute_manifest_hash()`
  remains non-cryptographic. The active implementation compiled in the
  verified target; dedicated integrity regression sources have not been run.
- Placement plans are not automatically persisted or applied; callers may
  persist placement metadata through `ManifestStore`. The planner itself does
  not fetch fragments; the optional ShardRPC adapter transports manifest-bound
  bytes. The Linux mTLS fixture path passed and `themis_server` compiled and
  linked with the optional adapter in an HTTP-server-disabled build. A Windows
  Debug/degraded-development minimal-profile host run verified configured
  startup publication before ShardRPC listener startup and external mTLS
  catalog, manifest, and payload reads, including SHA-256 binding and
  wrong-shard rejection. A mismatched publisher principal/tenant configuration
  exited before listener startup and without publishing; an mTLS catalog
  request returned zero entries at 1 ms and one at 24 hours. The integrated
  `loadRemote()` stale-rejection assertion passed in the full manual Linux
  executable and in the fresh mirrored-source modular CMake target; its
  registered `ShardTransferGrpcTests` CTest passed 1/1. A separate
  controlled-shutdown run is recorded above. This is not production-profile
  or power-loss evidence. Bounded
  tenant-scoped catalog discovery and local-publication
  freshness are source-implemented. The Linux gRPC executable passed 14/14 on
  2026-12-06 with a manual link workaround. The adapter-snapshot tensor target
  separately passed its generated Windows Debug CMake build and CTest 1/1
  with 2/2 GoogleTests. The earlier `/mnt/c` configure remains blocked on WSL
  filesystem I/O; the mirrored Debug/diagnostic build is not production-profile
  evidence, and monolithic source-list integration remains unverified.
  Periodic refresh is implemented; the 45-cycle Windows run exercised unchanged
  state, the authenticated HTTP/helper mutation case passed 1/1, and a separate
  host-process run observed a changed artifact ID after authenticated HTTP
  mutation on the private worker's next cycle. Exact source freshness and
  multi-shard coordination remain unverified. The mapping is not
  a `TensorNetworkStorageEngine` mapping.
  Graph-truth validation fails closed for missing, invalid, or unsupported
  projections.

Follow the public headers for exact signatures and edge behavior. The module
[README](../../src/distributed_tensor/README.md),
[public-header guide](../../include/distributed_tensor/README.md), and
[security guide](../../src/distributed_tensor/SECURITY.md) provide additional
source-linked context.

## Build, tests, and benchmarks

The root CMake configuration now registers `themis_tensor` before tests and
benchmarks, independently of `THEMIS_BUILD_ENTERPRISE_PLUGINS`. The
distributed tensor target can link that tensor module in non-enterprise
configurations too. Static owners and shared owners with exported symbols are
de-duplicated against `themis_tensor`, which links those owners privately.
Tensor test targets filter direct source additions against the same owners.
Non-exporting shared owners still overlap. The Linux configuration built
`test_shard_transfer_grpc` and `themis_server` on 2026-11-24; this verifies the
focused integration and server composition, not every tensor test target or
owner-deduplication combination.

The module-local focused test CMake registers three executables and CTest cases
from allocation, operations, and performance test sources; see
[`tests/distributed_tensor/CMakeLists.txt`](../../tests/distributed_tensor/CMakeLists.txt).
the separately included EPIC 3 directory registers contract and phase tests,
including durable manifest restart, corrupt-record rejection, WAL recovery, and
concurrent update coverage. No distributed-tensor soak test is registered in
`tests/integration`: the former in-process stub-only source was removed because
it did not exercise a production transport. A Linux-only `ShardTransferGrpcTests`
target under `tests/sharding/` includes the mTLS stream and manifest
adapter with a test storage reader. Its fixture case reloads persisted
adapters after reopening RocksDB, builds a graph summary, and composes the
local publisher and fragment store with mTLS retrieval and manifest-bound
planning. The two focused gtests passed 2/2, the complete executable passed
8/8, and the CTest selection passed 1/1 on 2026-11-24. This does not validate
configured production startup.
The updated Linux gRPC executable passed 14/14 tests on 2026-12-06 after a
manual link workaround for the LLM-off codec symbol. A fresh mirrored-source
modular Debug/diagnostic CMake configure and target build later succeeded, and
`ShardTransferGrpcTests` passed CTest 1/1 with strict evidence. The separate
adapter-snapshot tensor target built and passed CTest 1/1 in an isolated
Windows Debug modular build. The Linux monolithic source list and production
profile remain unverified. See the
[test evidence guide](../../src/distributed_tensor/TEST_EVIDENCE_COLLECTION.md)
for the exact validation boundary.
The existing `ShardTransferStoreTests` target also contains RocksDB-backed
fragment-store regressions; the target built and passed 1/1 in the Linux WSL
build tree on 2026-11-24. The regressions cover WAL sync, immutable
principal/shard/artifact mapping, size and digest checks, and reopen. Neither
fixture test validates configured production startup. A separate Windows
Debug/degraded-development host run published from a persisted adapter
snapshot; an external mTLS client verified catalog discovery, manifest and
payload retrieval, digest binding, and wrong-shard rejection. Ungraceful
process restart preserved the same artifact and hashes, and a further startup
retained its original catalog timestamp. A mismatched principal/tenant
configuration failed startup without publishing. A separate controlled Ctrl+C
shutdown exited cleanly and closed RocksDB. Production configuration and
power-loss behavior remain unverified.
On 2026-12-10, the focused Windows Debug authenticated HTTP mutation test
passed 1/1 in 31.86 seconds while repeated refresh-helper calls overlapped
tenant-bound tensor PUTs; it verified changed artifact bytes and the persisted
final vector. It does not start the private `main_server` refresh worker. The
registered server CTest wrapper ran 11 GoogleTests: 10 passed, while the
separate `IsolatedTransactionApiIntegrationTest.CommitRecoveryRecordOpenFailureRetriesOnlyOverHttpIngress`
failed its persisted-record assertion and reproduced when run alone. The
wrapper is therefore not fully green; exact commands and evidence are in the
[test evidence guide](../../src/distributed_tensor/TEST_EVIDENCE_COLLECTION.md).
A separate Windows Debug/degraded-development host-process run on the same day
accepted an authenticated tensor PUT and observed the private 1-second refresh
worker publish a different artifact ID; `/health` remained HTTP 200. A fresh
mTLS client found that exact ID in the catalog and fetched its 129-byte
fragment with a matching SHA-256. This remains manual Debug/degraded-development
evidence, not production-profile verification.
The nightly coverage workflow runs `distributed_tensor`-labelled tests,
publishes module-level summaries and LCOV data, and enforces 70% line / 60%
branch coverage for `manifest_store.cpp` and `src/artifact_manifest.cc`.
Generated evidence records the per-path measurements. Workflow configuration
does not imply a measured passing result; no path-specific exception is
approved.

Build the module library in an existing configured build tree with:

```sh
cmake --build <build-dir> --target themis_distributed_tensor
```

For exact target names, labels, and benchmark guards, consult the module CMake
files and [test evidence guide](../../src/distributed_tensor/TEST_EVIDENCE_COLLECTION.md).
The local benchmark under `benchmarks/distributed_tensor/` uses in-process
stubs; its output is not distributed-system, GPU, or production performance
evidence. EPIC 3 benchmarks are separate and only configured when benchmark
support is enabled.

For the 2026-10-31 validation attempt, the module configure stopped before
generating targets because the required `fmt` library was unavailable. Thus no
module test or benchmark was run. The public storage-strategy header passed a
standalone C++20 syntax check and was rejected by C++17 at `std::span`; this
confirms the header language requirement but not a full target build. The wiki
sync regression tests passed, but they do not exercise this module.

Current test and benchmark execution evidence is maintained in the module test
evidence guide, not inferred from source registration. Production enablement
requires the gates and human sign-offs in the module's
[production enable gates](../../src/distributed_tensor/PRODUCTION_ENABLE_GATES.md)
and canonical root governance. No representative-hardware performance or
production-release approval should be claimed without recorded evidence.

## Source priority and freshness

Use the module [README](../../src/distributed_tensor/README.md) as the
documentation entry point. For contract changes, prefer the public header and
implementation source, then current module documentation and CMake/test
registration, then this summary. Root governance is authoritative for release
status. If this page conflicts with those sources, correct it from source and
retain unresolved evidence gaps explicitly.
