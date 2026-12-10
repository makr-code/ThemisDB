# Distributed Tensor Module Architecture

**Last Updated:** 2026-12-10
**Source level:** Level 1 — module implementation
**SOT domain:** architecture-governance
**Canonical references:** `src/distributed_tensor/CMakeLists.txt`, `include/distributed_tensor/*.h`, `include/sharding/shard_artifact_fragment_store.h`, `include/sharding/shard_rpc_server.h`, `src/sharding/shard_artifact_fragment_store.cpp`, `src/main_server.cpp`, `cmake/CMakeLists.txt`, `tests/server/CMakeLists.txt`, `tests/server/test_api_integration.cpp`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
Exact model backend not verifiable from final document text alone.
-->

## Kontext

The module's public contracts are in `include/distributed_tensor/`; its
implementation sources are listed in `src/distributed_tensor/CMakeLists.txt`.
That CMake file builds the static target `themis_distributed_tensor`, links
`themis_base`, and conditionally links `themis_core` and `themis_tensor` if
those targets are available. The project CMake default is C++20, but the module
target publicly requests `cxx_std_20`. The public
`tensor_storage_strategy.h` includes `<span>` and exposes `std::span`, so C++20
is a public-header requirement. Consumers linking the CMake target inherit the
feature requirement; direct users of the installed headers must select C++20
themselves.

## Komponenten

| Area | Public interface | Implementation sources in the module target |
|---|---|---|
| Artifact classes and manifests | `tensor_artifact_classes.h`, `artifact_manifest.h` | `tensor_artifact_classes.cc`, `artifact_manifest.cc`, `src/artifact_manifest.cc` |
| Placement and retrieval | `shard_placement.h`, `distributed_planner.h` | `shard_placement.cc`, `distributed_planner.cc`, `src/distributed_planner.cc` |
| Integrity and recovery | `integrity_verification.h`, `recovery_manager.h` | `integrity_verification.cc`, `recovery_manager.cc` |
| Infrastructure and in-process training jobs | `tensor_infrastructure.h`, `tensor_training_coordinator.h` | `tensor_infrastructure.cc`, `tensor_training_coordinator.cc` |
| Storage strategy | `tensor_storage_strategy.h` | `src/tensor_storage_strategy.cc` |
| Update and coordination support | Private headers under `src/distributed_tensor/include/` | Delta log, RocksDB-backed manifest store, checkpoint, snapshot-update worker, shard-summary, artifact invalidation, exact-graph fallback, staleness, recovery, and lock-manager sources listed in CMake |
| Host fragment storage and RPC startup | `ShardArtifactFragmentStore`, `ShardRPCServer` | `src/sharding/shard_artifact_fragment_store.cpp`, opt-in composition in `src/main_server.cpp` |

This table highlights component groups; the CMake file is the authoritative
complete target source list.

The public declarations in `include/distributed_tensor/` remain in
`themis::distributed_tensor`. The colliding source-private manifest/class
definitions and summary-first planner model under
`src/distributed_tensor/include/` are isolated in
`themis::distributed_tensor::detail`; their `ArtifactManifest`,
`ArtifactClass`, planner, routing, retrieval, and fragment types are distinct
from the public API types.

## Schnittstellen

The module exposes placement, retrieval, integrity, recovery, manifest-store,
and training-coordinator interfaces described below. An optional ShardRPC
adapter provides bounded shard-payload transport; the module does not own
storage selection or distributed manifest consensus.

## Provider / consumer boundary

- **Provides:** [Placement and retrieval plans](../../include/distributed_tensor/distributed_planner.h)
  and a manifest-bound `IFragmentFetcher` contract. The
  [host](../main_server.cpp) invokes `LocalProjectionPublisher` for an
  explicitly configured startup snapshot; the
  [mTLS fixture](../../tests/sharding/test_shard_transfer_grpc.cpp) composes
  publication, fetching and planning. That fixture is not evidence of a
  production planner consumer or automatic discovery.
- **Consumes:** The planner retains injected fetcher and graph-validator
  `shared_ptr`s; the publisher retains a caller-supplied database. The separate
  [RPC adapter target](CMakeLists.txt) requires `themis_sharding`,
  `themis_shard_proto` and `THEMIS_ENABLE_GRPC`; host publication additionally
  requires its config and an enabled fragment server
  ([host](../main_server.cpp), [build](../../cmake/CMakeLists.txt)).
- **Contract:** Keep the database open through publisher destruction and
  exclude graph mutation during publication
  ([header](../../include/distributed_tensor/local_projection_publisher.h)).
  Publication commits the projection, remote-readable manifest fragment and
  local manifest record in one synchronous RocksDB WAL transaction. Retry is
  idempotent for identical state and revocation is durable for local/mTLS
  reads. No distributed revocation or discovery propagation is implemented.
  Fetch failures remain unsuccessful, missing validation fails
  closed, and SHA-256 does not authenticate a producer. The host authenticates
  the mTLS principal and binds each fragment identity to exactly one tenant;
  startup rejects principals mapped to multiple tenants. The startup publisher
  must match the configured principal/tenant pair. This is static operator-owned
  host policy, not a dynamic authorization service. The in-process training
  coordinator holds workers by shared ownership but has no established
  concurrent-access contract ([implementation](tensor_training_coordinator.cc)).
- **Target:** Preserve the separate typed adapter rather than creating a
  generic transport layer; [roadmap](ROADMAP.md) tracks coordinator
  concurrency, recovery, discovery, security and measured real-path
  performance. The [training simulation](../../tests/epic3_distributed_tensor/test_tensor_training_coordinator.cpp)
  and [stub benchmark](../../benchmarks/distributed_tensor/bench_distributed_tensor_dedicated_gates.cpp)
  do not prove distributed execution or production performance.

## Datenfluss

The public interfaces expose these composable steps; they do not establish an
end-to-end network execution pipeline:

1. A caller creates an `ArtifactManifest` and supplies metadata and shard
   placements.
2. `DefaultShardPlacementStrategy::compute_placement()` accepts artifact/shard
   sizes, node-capacity records, and placement constraints; it returns a
   `PlacementPlan`. The caller is responsible for applying any returned
   placements to a manifest.
3. `DefaultDistributedTensorPlanner::plan_tensor_retrieval()` validates
   manifest completeness, any invalid integrity receipt, lifecycle requirements,
   and dependencies, then returns a retrieval plan with shard IDs and estimates.
   It does not fetch shard data.
4. The separate `DistributedTensorPlanner` builds summary-first routing and
   exact-on-demand requests. Its manifest overload binds each request to the
   artifact ID, selected peer, shard digest, and response-size ceiling.
   `ShardRPCFragmentFetcher` implements the public `IFragmentFetcher` contract
   when both gRPC and sharding are enabled; it requires configured mTLS clients
   and verifies the returned bytes against the manifest SHA-256 before success.
   The shard server streams only through an explicitly configured storage-owner
   callback and rejects unbound identities, wrong local shard IDs, expired or
   oversized requests, incomplete streams, and invalid digests.
   `main_server.cpp` installs the RocksDB-backed reader only when
   `sharding.tensor_fragment_rpc.enabled` is true. The storage key is the
   versioned, principal-scoped tuple `(principal_id, shard_id, artifact_id)`;
   metadata and payload writes are atomic, replacement is immutable, and reads
   validate size before loading and verify SHA-256 afterward. Publishers must
   persist payloads under a tenant-bound principal before publishing their
   manifest placement. `GraphSummaryProjectionCodec` decodes only the
   versioned, bounded adapter-similarity format into `TensorLayerSummary`;
   arbitrary tensor bytes, unknown versions, malformed data, and conflicting
   fragment scopes fail closed. The planner merges these advisory candidates
   and calls `GraphTruthValidator`; transport success is not graph truth.
5. Integrity and recovery APIs operate on the supplied manifest/receipt and
   recovery request; they do not turn placement plans into network operations.
6. `ManifestStore` persists validated manifest metadata in the caller-provided
   RocksDB database. WAL-backed synchronous batches make acknowledged manifest
   writes durable across process restart; corrupt records fail store opening.
   The store does not replicate metadata across nodes, and does not persist
   shard payloads or provide a network recovery protocol.
   `SnapshotBasedUpdateWorker` consumes a borrowed store and reports update
   success only after manifest persistence; an absent store or rejected write
   fails closed. No production host construction site is established for this
   internal worker, and the Phase A production-enable gates remain pending.

Configuration is supplied through API values rather than a module configuration
file:

| Surface | Declared settings |
|---|---|
| `DistributedTensorPlanner::Config` | Summary TTL, minimum fragment success rate, fallback routing, fragment-load timeout, strict graph validation |
| `FragmentLoadRequest` / `ShardRPCFragmentFetcher::Config` | Manifest-selected peer and digest, positive timeout, per-fragment and aggregate response byte ceilings |
| `sharding.tensor_fragment_rpc` host config | Explicit enable flag, listen address, certificate/key/client CA, X.509 identity-to-principal-and-tenant bindings (one tenant per principal), maximum payload, chunk size, and maximum deadline |
| `sharding.tensor_projection_publisher` host config | Explicit opt-in; principal/tenant, operator snapshot label, node, query domain/model, bounded top-k, and configurable serialized plus decoded adapter snapshot budgets; requires the fragment RPC server and exact principal/tenant binding |
| `StripeTransport` | Protocol, compression/encryption flags and algorithms, streams, timeout, retries, backoff |
| `StorageStrategyAssessor::Config` | Quantization constraints, NVMe, multi-consumer, mmap support, and page-lock availability |
| `ShardPlacementStrategy::compute_placement()` | Node capacities, optional factorization hints, and placement constraints |

The host-owned fragment store and opt-in server startup are implemented in
source, but they are not a `TensorNetworkStorageEngine` field mapping. When the
optional ShardRPC adapter is linked, `sharding.tensor_projection_publisher`
can opt into one startup publication from the configured tenant's persisted
adapter repository. Startup constructs a tenant-scoped `AdapterRepository`,
streams each key/value record from one RocksDB point-in-time snapshot, validates
and decodes it, and adds it to the fingerprint graph before publishing bounded
output candidates. Snapshot count, aggregate bytes, per-record bytes, and
elapsed time have configurable limits; aggregate and per-record logical
TTTrain-byte budgets are also enforced before vector allocation. These
deterministic budgets exclude allocator overhead, spare vector capacity, and
derived graph state, so they are not RSS limits. The visitor decodes its
borrowed record view directly without a serialized-vector staging copy. The
refresh worker passes its stop token through the visitor. The collecting `loadAdaptersSnapshot()` API
uses bounded defaults but retains its decoded result. The repository test
covers concurrent atomic updates and reopen; new storage-boundary,
decoded-budget and cancellation tests are not yet built or run. A
separate authenticated HTTP integration test interleaves tenant tensor
mutations with repeated `refreshStartupProjection()` calls and verifies that
the resulting persisted projection changes. It exercises the real HTTP route
and refresh helper, but not host configuration, mTLS identity binding, or the
private `main_server` refresh worker in the same process.

Publication uses explicit principal, source-snapshot label, node, and query
settings. The source-snapshot ID is an explicit operator label, not proof of a
source revision. `LocalProjectionPublisher` records
`source_kind=operator_snapshot_label` and `source_revision=none`; exact source
revision consistency requires a separate trusted revision contract.
`LocalProjectionPublisher::publish()`
commits the payload fragment, local manifest record and remote-readable
manifest fragment as one synchronous RocksDB publication batch. Retry is
idempotent for identical state and revocation is atomic across the two
artifact fragment IDs. Cluster-wide revocation propagation and discovery
remain unimplemented.
The configured principal/tenant pair must match an explicit mTLS identity
binding; the server rejects missing tenant assignments and any principal bound
to multiple tenants. Startup publication is one-time; when
`refresh_interval_ms` is positive, `main_server` periodically captures a new
tenant snapshot and republishes. This polling is not write-triggered, and a
failed refresh does not explicitly delete previous publications. The added
corrupt-snapshot retention and retry regression is not yet built or run; it
does not cover a commit failure or the private host worker. A mutation is
therefore visible only after a later successful cycle. Local catalog discovery,
freshness filtering, and durable local revocation are implemented, but
cluster-wide revocation and multi-shard coordination remain open. Invalid
publisher configuration or publication
failure aborts startup before the ShardRPC listener starts. Since publication
commits before socket binding, a later listener-bind failure can leave the
artifact durably stored; startup does not automatically roll it back.
`TensorMidLayer::summarizeFederatedShards()` is a separate in-process loop over
local repository/graph dependencies and does not call this transport.
`ShardTransferStoreTests` built and passed 1/1 in the Linux WSL
build tree on 2026-11-24; these focused regressions cover the durable fragment
mapping, not configured host startup. The Linux mTLS fixture test stores tenant
adapters through `AdapterRepository`, reopens RocksDB, reloads them to build
the graph, and composes the local publisher and fragment store with mTLS
retrieval and manifest-bound planning. Its two focused gtests passed 2/2 and
the complete executable passed 8/8; its CTest selection passed 1/1 on retry.
It does not exercise host config. A separate local minimal-profile host startup
smoke published a projection; a helper reopened RocksDB after process exit and
read the manifest and nonempty fragment. This was not a production-profile,
graceful-shutdown, or power-loss test.

The module target compiles the root-level `integrity_verification.cc`, which
uses OpenSSL EVP SHA-256 when OpenSSL Crypto is found at configure time and
fails closed when it is unavailable. The engine accepts only SHA-256 and uses
versioned, length-prefixed receipt inputs with sorted shard IDs. Receipts bind
the artifact ID, manifest content hash and version, and declared shard
digests—not all manifest metadata or the shard bytes themselves. Callers must
use `verify_shard()` to check raw bytes. Neither operation authenticates the
producer. The separate nested
`src/integrity_verification.cc` implementation remains outside this target and
is compiled only into its EPIC-3 test/benchmark targets when OpenSSL is found.
`ArtifactManifest::compute_manifest_hash()` is a separate non-cryptographic
checksum and must not be used as an integrity or authenticity guarantee.

`TensorTrainingCoordinator::runNextJob()` calls registered
`ITensorTrainingWorker::processShard()` callbacks synchronously in-process.
The coordinator protects job, result, queue, and worker state with one mutex
and allows one active run at a time. Each job uses an immutable shared
specification and a snapshot of registered `shared_ptr` workers; this avoids
copying tensor vectors under the mutex and lets the coordinator release the
lock before invoking callbacks. Replacing a registration therefore affects
later jobs and cannot destroy a worker used by an active callback.
`cancelJob()` marks queued or active jobs cancelled under the same mutex. A
callback already in progress is not preempted; the runner observes cancellation
between callback attempts, shards, and iterations. Worker exceptions are
recorded as failed attempts and follow the configured retry limit. A worker
shared across coordinator instances must provide its own synchronization. The
caller must keep the coordinator alive until all concurrent API calls return.
This remains synchronous in-process coordination; no network transport or
distributed worker protocol is implemented.

## Integration surfaces established by source

- The public planner header includes tensor summary types and the graph-truth
  validator interface.
- The target's direct CMake dependency is `themis_base`; `themis_core` and
  `themis_tensor` are optional target dependencies.
- `cmake/CMakeLists.txt` conditionally adds the module and conditionally links
  selected benchmark targets to it.
- The `tests/distributed_tensor/` and `benchmarks/distributed_tensor/`
  directories each register their local module-focused sources. Separate
  `tests/epic3_distributed_tensor/` and
  `benchmarks/epic3_distributed_tensor/` CMake files are also added by their
  parent configurations. No distributed-tensor soak source is currently
  registered in `tests/integration/`; the former stub-only source was removed.
  The focused real mTLS fragment-transport tests are registered under
  `tests/sharding/`; one uses a test-only reader and another composes the
  local publisher, RocksDB store, and adapter with adapters reloaded from
  RocksDB after reopen. The same
  `ShardTransferStoreTests` target includes RocksDB-backed fragment-store
  regressions and passed 1/1 in the Linux WSL build tree on 2026-11-24. The
  a separate local minimal-profile startup smoke published a projection and a
  helper read the manifest and fragment after process exit. Production
  configuration, graceful shutdown, and power-loss behavior remain unverified.

The earlier architecture text described a direct LLM-training pipeline and
overstated storage persistence and sharding integration. The current ShardRPC
path has a canonical principal/shard/artifact key mapping and opt-in production
server composition. A local publisher commits the fragment, local manifest and
remote-readable manifest record in order. An opt-in startup producer builds
its input graph from stored tenant adapters and publishes one projection. A
consumer with a trusted artifact ID can fetch that record via mTLS, but trusted
bounded tenant-scoped discovery and local-publication freshness are now
available over mTLS, but catalog time does not establish source freshness or
producer authenticity. There is no mapping to `TensorNetworkStorageEngine`
field keys.
The graph projection codec and planner path were built and exercised by the
focused Linux mTLS fixture test on 2026-11-24. The `themis_server` target also
compiled and linked with the adapter in an HTTP-server-disabled configuration;
a local minimal-profile startup smoke exercised publication and local
manifest/fragment readback after process exit. Production host configuration
and graceful lifecycle remain unverified.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
  participant Caller
  participant Store as ManifestStore
  participant DB as RocksDB
  Caller->>Store: store(valid manifest)
  Store->>DB: version check + synchronous WAL batch
  DB-->>Store: durable commit status
  Store-->>Caller: success only after commit
  Caller->>Store: reopen after restart
  Store->>DB: scan and validate records and keys
  DB-->>Store: persisted state or corruption/error
```

**Kurzinterpretation:** The successful return follows a synchronous local
commit; startup rejects unreadable or invalid persisted records. Neither step
replicates state or shard payloads to another node.

## Fehlerpfade und Resilienz

An empty database path is rejected. Database-open failures and persisted
records that fail schema, manifest, or key validation prevent store creation.
Writes return failure on database read/commit errors, and malformed records
are not served by read paths. These guarantees are local to the configured
RocksDB instance.

## Nicht-Ziele

The core module does not by itself provide manifest consensus, multi-node
replication, or distributed training execution. Remote shard fetching requires
the optional adapter described above. Placement plans must be applied by the
caller, and RocksDB durability alone does not establish cluster recovery.

## Verweise

Source registration is not evidence that tests passed or that the module is
enabled in a production workflow. See [`README.md`](README.md) for the current
test/benchmark inventory and [`ROADMAP.md`](ROADMAP.md) for phase planning.
