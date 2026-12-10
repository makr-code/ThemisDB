# Distributed Tensor Module

**Last Updated:** 2026-12-10
**Source level:** Level 1 — module implementation
**SOT domain:** module-behavior
**Canonical references:** `src/distributed_tensor/CMakeLists.txt`, `include/distributed_tensor/*.h`, `include/sharding/shard_artifact_fragment_store.h`, `include/sharding/shard_rpc_server.h`, `src/main_server.cpp`, `proto/sharding/shard_rpc.proto`, `tests/CMakeLists.txt`, `tests/server/CMakeLists.txt`, `tests/server/test_api_integration.cpp`, `tests/tensor/CMakeLists.txt`, `tests/tensor/test_adapter_repository_snapshot.cpp`, `tests/distributed_tensor/CMakeLists.txt`, `tests/epic3_distributed_tensor/CMakeLists.txt`, `tests/integration/CMakeLists.txt`, `tests/sharding/CMakeLists.txt`, `tests/sharding/test_shard_transfer_store.cpp`, `tests/sharding/test_shard_transfer_grpc.cpp`, `benchmarks/CMakeLists.txt`, `benchmarks/distributed_tensor/CMakeLists.txt`, `benchmarks/epic3_distributed_tensor/CMakeLists.txt`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: unknown
Exact model backend not verifiable from final document text alone.
-->

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot Coding Agent
Human_Review: false
Human_Author: ThemisDB Team
Exact model backend not verifiable from final document text alone.
-->

## Zweck

The module provides C++ interfaces and implementations for distributed tensor
artifacts, manifests, shard placement, integrity verification, recovery,
retrieval planning, infrastructure coordination, in-process training-job
coordination, and storage-strategy assessment. Its exact build source list is
maintained in [`CMakeLists.txt`](CMakeLists.txt); this README does not imply
production readiness or measured performance.

## Scope

The public header directory currently contains contracts for artifact classes,
manifests, shard placement, integrity verification, recovery, distributed
planning and graph-summary projection, tensor infrastructure, in-process
training-job coordination, and storage strategy.
The module target is the static library `themis_distributed_tensor`. The
`include/distributed_tensor/tensor_storage_strategy.h` includes `<span>` and
exposes `std::span`, so the public API requires C++20. The target declares
`cxx_std_20` as a `PUBLIC` compile feature so CMake consumers linking the target
inherit the requirement. Direct users of the installed headers must also
compile as C++20. The source CMake file links `themis_base` and conditionally
links `themis_core` and `themis_tensor` when those targets exist.

The module target's root-level `integrity_verification.cc` uses OpenSSL EVP
SHA-256 when OpenSSL Crypto is available at configure time and fails closed
when it is not. The engine supports only SHA-256; versioned receipt digests
bind artifact identity, manifest version, and sorted shard IDs, but hashing
does not authenticate the producer. Receipts from the former demonstration
hash are incompatible and must be recomputed. The separate nested
`src/integrity_verification.cc` remains outside the module target.
Its private EPIC-3 test and benchmark compile it separately only when OpenSSL
Crypto is found.
`ArtifactManifest::compute_manifest_hash()` remains a non-cryptographic
checksum and is not an integrity or authenticity guarantee.

## Quickstart (Build/Run)

- The module is added by `cmake/CMakeLists.txt` when its module CMake file exists.
- Build the configured module target with
  `cmake --build <build-dir> --target themis_distributed_tensor`.
- Run the focused manifest durability test with
  `ctest --test-dir <build-dir> -R ManifestStorePhaseATests --output-on-failure`.
- `tests/distributed_tensor/CMakeLists.txt` registers three focused test
  executables from `test_tensor_allocation.cpp`, `test_tensor_operations.cpp`,
  and `test_tensor_performance.cpp`. Their existence and registration do not
  establish that they were built or passed.
- `tests/epic3_distributed_tensor/CMakeLists.txt` separately registers the
  EPIC 3 contract/update test sources and an integrity benchmark test target;
  `tests/CMakeLists.txt` conditionally adds that directory. No distributed
  tensor soak test is registered under `tests/integration`: its former
  in-process stub-only source was removed because it did not exercise a real
  shard transport. A focused mTLS fragment-fetch test is registered in
  `tests/sharding/test_shard_transfer_grpc.cpp`; it exercises the real
  ShardRPC stream and a test-only storage reader. The focused CTest selection
  passed 1/1 on 2026-11-24. An
  additional source case stores two tenant adapters through
  `AdapterRepository`, closes and reopens RocksDB, reloads those records to
  build the fixture fingerprint graph, then publishes and fetches its summary
  over mTLS using a manifest-bound planner. It also checks graph validation
  when the query and LLM module targets exist. The two
  `ShardFragmentGrpc.*` gtests passed 2/2, and the complete executable passed
  8/8 on 2026-11-24. This does not exercise production host configuration. The
  existing `ShardTransferStoreTests` target now also registers RocksDB-backed
  fragment-store regressions for principal/shard isolation, immutable replay,
  digest/size checks, WAL sync, and restart persistence; its focused target
  built and passed 1/1 in the Linux WSL build tree on 2026-11-24. These tests
  do not exercise production startup. Production server startup is opt-in through
  `sharding.tensor_fragment_rpc`; see the runbook and `src/sharding/API.md` for
  required mTLS configuration and the canonical storage mapping.
  A separate local minimal-profile host startup smoke published a projection;
  a helper reopened RocksDB after process exit and read its manifest and
  nonempty fragment. A later Windows Debug/degraded-development run deliberately
  occupied the ShardRPC port: startup published before the bind error and
  aborted with exit code 1, then a publisher-disabled restart listed the same
  artifact and fetched its manifest/payload over mTLS from the reopened
  database, verifying frame metadata and manifest-bound SHA-256. These checks
  do not validate production configuration or power-loss durability.
  On 2026-12-06 the Linux `test_shard_transfer_grpc` executable passed 14/14
  tests after a manual link workaround for the LLM-off codec symbol. The new
  adapter snapshot regression was separately discovered, built, and passed
  1/1 in an isolated Windows Debug modular CMake/CTest run with LLM, GPU,
  Vulkan, and the HTTP server disabled. This verifies that tensor test target
  only; regenerated gRPC target linkage, monolithic source registration, and
  production startup remain unverified. See
  [`TEST_EVIDENCE_COLLECTION.md`](TEST_EVIDENCE_COLLECTION.md).
- `benchmarks/distributed_tensor/CMakeLists.txt` conditionally registers
  `bench_distributed_tensor_dedicated_gates.cpp` when
  `THEMIS_BUILD_BENCHMARKS` is enabled. That benchmark uses in-process stubs;
  it is not evidence of network, GPU, or production workload performance.
- `benchmarks/epic3_distributed_tensor/CMakeLists.txt` separately configures
  the placement, integrity, recovery, retrieval, partial-refit, and
  summary-first benchmark sources when benchmarks are enabled.

## API/CLI Einstieg

This module provides C++ APIs and no standalone CLI. `ManifestStore` is an
internal API; callers construct it with a persistent RocksDB directory and
check the `[[nodiscard]]` result of `store()`. `SnapshotBasedUpdateWorker`
publishes successful updates through an injected `ManifestStore`; a missing
store or rejected write fails the update instead of treating validation alone
as successful publication. The store is borrowed and must outlive the worker.

The manifest-bound planner overload and ShardRPC adapter are additive C++ APIs,
but public struct additions require consumers to rebuild against matching
headers; mixed-version binary ABI compatibility is not claimed. Strict graph
validation accepts only the versioned adapter-similarity projection defined by
`GraphSummaryProjectionCodec`; arbitrary tensor bytes and unknown formats
remain fail-closed.
When the optional ShardRPC adapter is built, `main_server` can be configured
with `sharding.tensor_projection_publisher.enabled: true` to publish one
startup snapshot from the tenant-scoped adapter repository. The host requires
an explicit principal, tenant, source snapshot label, node, query domain/model,
and bounded top-k; the exact principal/tenant pair must also be present in the
fragment RPC identity bindings. Each principal is bound to one tenant, and
startup fails closed for missing or conflicting tenant assignments. It loads
and validates the tenant's stored adapter trains through a single-snapshot
visitor. Default limits are 10,000 records, 256 MiB aggregate key/value bytes,
32 MiB per record, and 30 seconds; configure
`snapshot_max_records`, `snapshot_max_bytes`,
`snapshot_max_record_bytes`, `snapshot_max_elapsed_ms`,
`snapshot_max_decoded_bytes`, or
`snapshot_max_decoded_record_bytes` under
`tensor_projection_publisher` to override them. The publisher streams decoded
records into the fingerprint graph and checks the refresh worker's stop token
between records. It also caps aggregate and per-record logical TTTrain bytes
before vector allocations; these are not RSS limits. The graph retains each
exact train once for similarity. Snapshot record views are decoded without an
intermediate serialized-vector copy, and the host then persists the projection
and remote manifest. Startup fails closed on invalid configuration, a missing query,
invalid adapter, or a storage/publication error. Adapter enumeration reads
tenant keys and payloads from one backend point-in-time snapshot; the source
label is not an exact backend revision. With a positive
`refresh_interval_ms` (1000-86400000), `main_server` periodically reloads that
tenant snapshot and republishes the projection; `0` disables periodic refresh.
This is polling, not write-triggered publication, so a persisted adapter
mutation becomes visible on a later successful refresh. A failed refresh logs
the error; previously committed immutable publications are not deleted by the
worker. A source-level regression for a corrupt snapshot and subsequent retry
has not yet been built or run; commit-error and host-worker failure behavior
remain separate validation gaps. Each successful first publication also records
a local catalog timestamp; an authenticated mTLS
catalog RPC can enumerate fresh, non-revoked artifacts for the bound
principal, tenant, and shard.
Consumers choose the age window (default 24 hours in `loadRemote()`, maximum
365 days). Identical retries do not refresh the timestamp. Pre-catalog
publications are not discoverable and must be republished as new artifacts.
The fragment keyspace is not a `TensorFieldKey` mapping.
`LocalProjectionPublisher` provides a single-shard local publisher and
persistent public-manifest reader. Publication now commits the projection
fragment, remote-readable manifest fragment and local manifest record in one
synchronous RocksDB WAL transaction. Retry is idempotent for identical state;
mismatched immutable state rejects the complete batch. `revoke()` durably
revokes the projection and manifest fragments from local reads, mTLS serving,
and future catalog listings; it does not erase bytes already held by consumers
or propagate cluster-wide.
`publishFromGraph()` builds the summary from a tenant-checked fingerprint
graph query and requires query metadata and candidate keys to match the tenant.
Its `loadRemote()` reads an immutable manifest record over the existing mTLS
fragment transport, for an artifact ID supplied by the caller, and verifies the
referenced projection's digest, scope and candidate keys before returning. The caller must
supply authenticated tenant/principal and authoritative placement, verify
summary provenance, and establish peer-to-node trust. Catalog enumeration is
authenticated and tenant-scoped but reports only local first-publication age;
it does not authenticate the original producer, prove an exact backend
revision, coordinate across shards, or provide dynamic authorization. Tenant
bindings remain static operator-managed policy.

## Graph-summary projection

`GraphSummaryProjectionCodec` uses a versioned `TSPJ` binary envelope
(`themis.tensor.adapter-similarity/v1`) rather than serializing C++ object
layouts. The big-endian header carries version, zero-valued flags, and a
candidate count. Length-prefixed UTF-8 fields carry one scope key and, per
candidate, adapter key, domain, base-model ID, and an IEEE-754 binary32 cosine
score.

The codec caps payloads at 16 MiB, each text field at 4096 bytes, and each
summary at 1024 candidates. It rejects invalid UTF-8/control characters,
non-finite or out-of-range scores, duplicate/non-canonical candidates,
unknown versions or flags, truncation, and trailing bytes. Merge requires one
identical scope; duplicate adapter IDs must agree on domain and base model,
then retain the highest score. Encoding accepts only non-federated Adapter or
FingerprintSummary summaries with Adapter ANN scope. This format carries
advisory adapter candidates only, not arbitrary tensor weights or graph
assertions.

The planner requires complete request/result identity and a manifest-bound
digest reported as verified by the fetcher before decoding. It merges the
decoded candidates and invokes `GraphTruthValidator`; strict validation passes
only when every evidence item is validated, meets the configured graph-score
threshold, and has supporting graph nodes. Missing, malformed, conflicting, or
unsupported projections fail closed. The opt-in startup publisher encodes
this format from stored tenant adapters. Bounded catalog discovery, freshness
filtering, local revocation, and opt-in periodic source refresh are implemented.
Refresh is polling rather than write-triggered and does not bind the source to
an exact backend revision; cluster-wide revocation and multi-shard publication
are not implemented. The
publisher, host wiring, codec, and planner built in the focused Linux targets;
the mTLS fixture case passed. A local minimal-profile startup smoke published
a projection and verified manifest/fragment readback after process exit.
Production-profile configuration and power-loss behavior remain unverified;
worker shutdown evidence is limited to the separate Windows runtime run below.

This integration applies to the public
`themis::distributed_tensor::DistributedTensorPlanner`. The separate
source-private `detail::DistributedTensorPlanner` remains fail-closed and is
covered by its internal contract test; it is not the public planner entry point.

## Integrationsueberblick

```mermaid
flowchart LR
  Caller --> ManifestStore
  Caller --> UpdateWorker[SnapshotBasedUpdateWorker]
  UpdateWorker --> ManifestStore
  ManifestStore --> RocksDB[(RocksDB WAL)]
  RocksDB --> Restart[Validated restart state]
  Caller --> Placement[Placement plan]
  Placement -. caller applies .-> ManifestStore
  Caller --> Planner[Manifest-bound planner]
  Planner --> Fetcher[ShardRPCFragmentFetcher]
  Fetcher --> ShardRPC[Verified mTLS stream]
  ShardRPC --> Reader[Principal-scoped RocksDB fragment store]
  Publisher --> Reader
  Host[main_server opt-in startup] --> ShardRPC
```

**Kurzinterpretation:** Manifest metadata is durable on the local node;
placement plans remain caller-applied. The host can explicitly enable the
gRPC/mTLS server; fragment storage uses a versioned, principal/shard/artifact
key and verifies stored size and SHA-256. Publishers still own the write and
manifest-publication sequence. The codec projects only the explicit
adapter-similarity payload; the adapter does not replicate metadata, and the
publisher must produce the supported payload format.

`DistributedTensorPlanner::validateAgainstGraphTruth()` decodes and merges the
explicit projection format before calling `GraphTruthValidator`.
Fragment-load success alone remains insufficient: identity, digest metadata,
projection validity, and graph-backed evidence are all required.
The codec, planner, publisher, and host composition have now built, and the
focused mTLS fixture test passed. A local minimal-profile startup smoke also
published a projection and verified manifest/fragment readback after process
exit. The periodic host refresh completed 45 one-second cycles in a Windows
run; authenticated HTTP mutation during repeated refresh-helper calls is
covered by a focused in-process integration test. A separate Windows
Debug/degraded-development host run also verified that a persisted authenticated
HTTP mutation changed the artifact ID on the private `main_server` worker's
next scheduled refresh. A fresh mTLS client then cataloged and fetched that
updated artifact, verifying its 129-byte payload and SHA-256. This is manual
process evidence, not production-profile evidence. Production-profile
configuration, power-loss behavior, cluster-wide revocation, and multi-shard
publication remain unverified or unimplemented.
Catalog discovery and freshness are implemented in source; validation of the
new Linux gRPC catalog path is tracked separately.

## Historical verification attempt (2026-10-31)

A diagnostic configure with tests and benchmarks enabled used CMake 3.31.6,
GNU 13.3.0, Debug mode, and an empty toolchain file. Configuration stopped at
`cmake/Dependencies.cmake:727` because the required `fmt` library was not
available; no build tree targets were generated. Consequently, no
distributed-tensor test or benchmark executable was built or run. A standalone
syntax check of `tensor_storage_strategy.h` passed with `-std=c++20` and was
rejected with `-std=c++17` at `std::span`, as expected.

## Focused verification (2026-11-24)

In the existing Linux Debug build tree (`build-linux-raft-grpc`), the
latest persisted-adapter test source compiled and the test executable was
relinked using the generated compile and link commands. The focused CTest,
storage-regression, and server-link evidence is:

```sh
cmake --build build-linux-raft-grpc --target test_shard_transfer_store --parallel 6
ctest --test-dir build-linux-raft-grpc -R "^ShardTransferStoreTests$" --output-on-failure
cmake --build build-linux-raft-grpc --target themis_server --parallel 6
./build-linux-raft-grpc/bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc --gtest_filter="ShardFragmentGrpc.*"
./build-linux-raft-grpc/bin/tests_by_module/sharding/Debug/test_shard_transfer_grpc
THEMIS_CTEST_EMIT_TEST_OUTPUT=1 ctest --test-dir build-linux-raft-grpc -R "^ShardTransferGrpcTests$" --output-on-failure
```

The two direct ShardFragmentGrpc tests passed 2/2; the complete executable
passed 8/8; and the CTest selection passed 1/1 on its retry (the first CTest
attempt timed out at 90 seconds). The fixture case loads persisted adapters
after a RocksDB reopen before graph-based publication, mTLS manifest retrieval,
and manifest-bound planner validation. The fragment-store regressions cover WAL sync, immutable principal/shard/
artifact mapping, bounds, digest verification, and reopen. The server build verifies compilation and linkage of the
opt-in host composition with gRPC enabled and `THEMIS_ENABLE_HTTP_SERVER=OFF`;
it does not run the configured production startup. Trusted discovery,
freshness/invalidation, continuous updates, benchmarks, and soak coverage
remain open.

The changed gRPC test translation unit was compiled from the existing
`compile_commands.json` entry and relinked with the target's generated Ninja
link command. A normal CMake rebuild was stopped after CMake regeneration
expanded the target to 731 actions (8 had started); the focused test source
and executable were validated separately as described above. A later isolated
Windows CMake build verified registration and execution of the separate
adapter-snapshot tensor test, not the gRPC target; exact commands and scope are
recorded in [`TEST_EVIDENCE_COLLECTION.md`](TEST_EVIDENCE_COLLECTION.md).

## Verweise

| Area | Public interface | Implementation source(s) |
|---|---|---|
| Artifact classes and manifests | `tensor_artifact_classes.h`, `artifact_manifest.h` | `tensor_artifact_classes.cc`, `artifact_manifest.cc`, `src/artifact_manifest.cc` |
| Placement and retrieval | `shard_placement.h`, `distributed_planner.h` | `shard_placement.cc`, `distributed_planner.cc`, `src/distributed_planner.cc` |
| Integrity and recovery | `integrity_verification.h`, `recovery_manager.h` | `integrity_verification.cc`, `recovery_manager.cc` |
| Infrastructure and in-process training jobs | `tensor_infrastructure.h`, `tensor_training_coordinator.h` | `tensor_infrastructure.cc`, `tensor_training_coordinator.cc` |
| Storage strategy | `tensor_storage_strategy.h` | `src/tensor_storage_strategy.cc` |

Additional implementation sources, including delta-log, manifest-store,
checkpoint, snapshot-update, and shard-summary components, are listed directly
in the module CMake file. This table is an orientation aid, not a complete source
inventory.

## Manifest persistence guarantees

The internal `ManifestStore` uses the project's RocksDB-backed
`RocksDBWrapper`; callers must provide a non-empty database directory. It does
not maintain an in-memory-only production mode. Manifest updates and eviction
batches are written through the RocksDB WAL with synchronous commits, so a
successful write is acknowledged only after the commit is synced. On open, all
stored manifest records are parsed, validated, and checked against their
storage keys; database-open or record-validation errors fail construction
closed. Read and eviction paths also fail closed rather than serving malformed
records.

The durable metadata includes manifest identity, version, placement, integrity
fields, and creation time used by local freshness decisions. The host fragment
store persists payload, SHA-256 metadata, and the first-publication catalog
timestamp atomically in a separate RocksDB keyspace; the server starts only
under explicit mTLS configuration. Catalog discovery is tenant-scoped and
bounded. The startup read is internally snapshot-consistent, but payload
refresh, backend revision/freshness proof, and multi-node manifest recovery
remain caller responsibilities.
The nightly coverage
workflow runs the tests labelled `distributed_tensor`, publishes module-level
summaries and LCOV reports, and enforces 70% line / 60% branch coverage on
`manifest_store.cpp` and `src/artifact_manifest.cc`.
The workflow emits per-path coverage evidence; no measured pass result or
path-specific exception is claimed here.

## Known Limitations

`TensorTrainingCoordinator` runs callbacks synchronously on the calling thread
and serializes job execution. Its public operations are synchronized while the
object remains alive, and callbacks run outside its mutex. Cancellation is
cooperative between callbacks; it does not interrupt an active callback.
Replacing a worker affects later jobs because active jobs retain a shared
snapshot of their workers. Callers must keep the coordinator alive until all
concurrent operations return. This does not provide networked or distributed
worker execution. The synchronization member changes the public class layout;
prebuilt consumers must rebuild, and the coordinator is no longer copyable or
movable. The concurrency regressions added for this contract have not been
built or run. Production enablement, cross-module deployment, and benchmark
outcomes remain unverified. Historical EPIC 3 plans and evidence records
remain historical; consult the current source, build registration, and
[`ROADMAP.md`](ROADMAP.md) before making status claims.
