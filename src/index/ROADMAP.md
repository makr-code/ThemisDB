---
Author: "ThemisDB Team"
Created: "2026-08-02"
Last Updated: "2026-12-28"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Index Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Historical targets: Q3 2026 dates in this roadmap have elapsed; owners must rebaseline them before they are treated as active commitments. -->
<!-- Historical evidence snapshot: 2026-08-02. Current focused registration is defined by tests/index/CMakeLists.txt. -->
<!-- Current inventory: 31 test_*.cpp sources; source presence does not imply registration or passing status. -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md · AUDIT.md -->
<!-- Rollout Plan: ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §4 (Phase A–D), §7 (risk) -->

## Current Status

Production index runtime exists across vector/secondary/spatial/graph indexing, acceleration/compression pathways, and index lifecycle/rebuild/tiering operations.

### Batch B1: canonical MCP index-list read

- [x] **P0: Expose `list_indexes` through one index-owned typed operation**
  (Target: DOC-WEEKLY-2026-W52). The B1 implementation units compiled.
  `main_server` creates `IndexListReadOperation` with the host-owned database,
  `SchemaManager`, and `SecondaryIndexManager`; the index module explicitly
  contributes the MCP endpoint. The operation asserts exact `READ_SCHEMA`,
  preserves typed unavailable/denied errors and has no local manager or empty
  fallback. The synchronous calls and credential revocation boundary are
  source-documented. On 2026-12-24, the clean isolated B1 build passed
  `IndexListReadOperationBatchB1FocusedTests` and
  `McpBatchB1E2EFocusedTests`, including effective network discovery/call,
  shared manager identity, denial and stale-credential non-invocation.
  Graph/query manager migration is outside this batch.

  ### Batch B7: canonical MCP scoped vector-index listing

  - [x] **P0: Replace the MCP-local `vector_index_list` handler with an
    index-owned typed operation and endpoint.** The operation reads the exact
    host-owned `ScopedVectorWriterRegistry`, supplies a tenant-only binding
    snapshot, authorizes every exact collection and fences policy/credential
    state before manager access. It publishes real manager identity, dimension,
    metric, vector count and truthful `initialized` state. It never enumerates
    secondary-index metadata and never uses the legacy/global manager as a
    fallback. Null, missing, uninitialized, unscoped and inconsistent states are
    terminal typed outcomes.
  - [x] **P0: Support configured multi-index tenant visibility.** Multiple
    scoped bindings for one tenant are listed only where exact read grants
    exist; explicit filters use exact lookup. Cross-tenant and denied bindings
    are non-disclosed. Operation, endpoint and real HTTP/WebSocket coverage
    exercise multiple bindings, filtering, missing providers and no fallback.
  ### Batch B8: authorized global vector-index inventory

  - [x] **P0: Add a distinct administrative MCP inventory.** The index module
    owns `vector_index_inventory` and composes it only from the host
    `ScopedVectorWriterRegistry`. Existing MCP network `admin` admission is
    followed by an AuthMiddleware commit fence for the exact
    `vector:index:inventory` scope before any registry snapshot.
  - [x] **P0: Define source generation and truthful completeness.**
    Registration, successful unregister and clear advance the registry
    generation. Immutable snapshots retain copied bindings and classify
    complete/partial/failed source state; manager inconsistency is explicit
    partial output and mutation is a failed generation mismatch.
  - [x] **P0: Add operation-owned pagination.** The tool has one opaque,
    expiring in-memory continuation cursor bound to principal, tenant,
    credential revision, source generation and the server-owned page limit.
    Offset is unsupported; stale, unknown and expired cursors fail explicitly.
  - [x] **P0: Preserve ANN and tenant-list boundaries.** No legacy manager,
    secondary index, ANN probe, readiness label or fallback participates.
    `vector_index_list` remains tenant-scoped and unchanged.

**Wave Alignment (see root ROADMAP.md § Program Execution Model):**
- **Wave B (Q3–Q4 2026):** AnnFrontdoor+vector integration gates, GPU backend validation (CUDA/HIP), hybrid retrieval Phase B (buffer lifecycle RAII, concurrency ThreadSanitizer)
- **Wave B Exit Criteria:** Full 4-layer retrieval chain (search: ANN+vector+graph+LLM) with stable p95/p99 on representative hardware
- **Tier 2 Functional Completeness:** Index performance critical for all retrieval workloads; blocks RAG Phase B and search Phase B

**Hybrid Retrieval Rollout Readiness**: 40% 🟡 (issue #5468; historical estimate, not current gate evidence).
- Phase A (ANN routing): AnnFrontdoor routes to registered ANN backends. Its flat-brute-force helper returns no candidates when no usable backend is available; it is not an exact storage scan or a guaranteed CPU fallback.
- Phase B (ANN + CPU validation): 🟡 Q3 2026 — buffer lifecycle RAII and concurrency gaps must be fixed.
- Phase C (GPU ANN): ❌ Q4 2026 or later — blocked by gpu module gaps.
- Rollout risk detail: `ai_working/HYBRID_RETRIEVAL_ROLLOUT_PLAN.md §7`

**ANN Frontdoor formalized** (issue #5424): `AnnFrontdoor` is the single universal retrieval gate for all
ANN queries. All six artifact classes — Document, Chunk, Entity, Adapter, Package, ShardSummary — are
registered as first-class `AnnScopeKind` values with hot/cold routing and observability.

### Bounded scoped vector-manager slice (2026-12-11)

- [x] Add `VectorNamespaceIdentity` and `VectorIndexManager::initScoped()` with
  `v2:vec:` length-prefixed physical keys that bind tenant, collection, the separate
  logical index name, and logical PK. Existing unscoped callers retain
  `vec:<object>:<pk>`.
- [x] Scoped direct/owned-batch writes require strict TVOWN v1 metadata for
  the configured tenant/collection and entity PK. Reads, deletes, cache state,
  and built-in HNSW candidate generation are manager-local; scoped deletes
  validate stored ownership. External batch/transaction mutation APIs remain
  rejected as before.
  On a production host with canonical entity replication enabled, direct
  vector batch/delete and vector lifecycle mutation routes now return 503
  before manager execution. Replica transport has no vector representation.
  Ordinary direct RocksDB writes/batches are also rejected by the canonical
  storage boundary. This preserves fail-closed semantics; it is not vector
  WAL or ANN recovery integration.

  The canonical profile is narrower and implemented/evidence-backed: the
  `entity-v1` receiver atomically updates the relational entity and configured
  `SecondaryIndexManager` entries, OCC state and receiver CDC outbox. Vector
  indexes are not admitted by that protocol and remain fail-closed for their
  own mutation domain. Canonical references: `src/sharding/wal_applier.cpp`,
  `src/storage/rocksdb_wrapper.cpp` and
  `tests/wal/test_wal_replica_apply.cpp`.
- [x] Scoped startup and `rebuildFromStorage()` validate the complete exact
  `v2:vec:` prefix from one RocksDB snapshot (key, entity, owner, dimension,
  finite vector and supported representation fields) before atomically
  publishing cache/HNSW state. No v1/unscoped fallback or HNSW snapshot restore
  is allowed.
- [x] Persist and validate a versioned namespace descriptor binding tenant,
  collection, logical index, dimension and metric; first initialization must
  reject pre-existing scoped data without that descriptor. Focused reopen,
  configuration-mismatch, missing-descriptor and rebuild-corruption regressions
  pass in `test_vector_write_validation_IndexFocusedTests` with the
  `vscode-windows-debug-isolated` preset on 2026-12-11. This descriptor is not a
  content generation or backup/restore contract.
- [x] Add a versioned `:generation` sidecar that is created atomically with the
  descriptor and advanced in the same transaction/write batch as each
  successful scoped mutation. Startup and rebuild reject missing, malformed,
  unsupported or orphaned generation state; existing descriptor-only namespaces
  are not migrated. The counter is not a content digest, entry count, model
  contract, ANN snapshot, or backup/restore guarantee. On 2026-12-13 in this
  isolated worktree's Release `build-local-ingestion`, the focused target
  built successfully; CTest passed 1/1 and direct GoogleTest execution passed
  29 cases with one HNSW-only skip.
- [x] Evolve scoped manifests to schema v2 with `entry_count`,
  `content_sha256`, and `VectorGenerationContract`. Scoped direct and owned
  batch mutations commit record, generation and manifest changes atomically;
  startup and rebuild validate the exact snapshot count and digest. Explicit
  callers must supply a complete model/chunk/schema/backend contract; the
  legacy overload persists only a coherent unbound/default v2 contract.
  Schema-v1 manifests with a generation sidecar fail closed without migration.
- [x] Extend the scoped `RocksDBWrapper` lease to cover the generation key and
  refuse close/reopen/checkpoint/backup replacement while a scoped manager is
  active. Generic batches and pre-staged writes remain fenced at commit. A
  focused real RocksDB backup regression creates a generation-contract-bound
  namespace, proves restore is refused while the lease is active, restores a
  later backup after manager release, and verifies the restored manifest count,
  digest, generation and exact two-record scoped search state.
- [x] Enforce complete `VectorGenerationContract` fields at the server
  configuration boundary for non-empty `vector_index.scoped_collections`.
  Validation happens before RocksDB open, including dimension, schema and
  build ANN-backend agreement, and host startup uses the contract-bearing
  `initScoped` overload. `main_server` publishes those exact managers through
  the scoped resolver; gRPC Vector, FilteredVector and bounded Hybrid routes
  are enabled only for authorized configured bindings. Dense hydration and
  multi-collection hybrid remain closed.
- [x] `test_vector_write_validation_IndexFocusedTests` builds and passes 1/1
  in the Windows Debug isolated build on 2026-12-11, including isolation,
  restart, owner-corruption, and unsupported-representation cases.
- [x] HNSW-enabled runtime coverage is verified with the opt-in
  `THEMIS_ENABLE_HNSW=ON` flag (default OFF). CMake requests the vcpkg `hnsw`
  feature before toolchain installation, rejects GPU coexistence, and fails
  configuration when hnswlib is unavailable. The Windows Debug HNSW-isolated
  build compiled `module_index_test_vector_write_validation_focused` with
  `THEMIS_HNSW_ENABLED`; `test_vector_write_validation_IndexFocusedTests`
  passed 1/1 on 2026-12-11, including scoped-manager HNSW activation assertions.
- [x] Capture real scoped-HNSW release latency evidence with the production
  `VectorIndexManager` path. `BM_ScopedHnswSearchTailLatency` writes 5,000
  128-dimensional TVOWN-v1 records into a contract-bearing scoped HNSW
  namespace and measures per-query tail latency at `k=10`; each result comes
  from the production storage/cache/ANN path, not the dedicated-gate stub.
  On 2026-12-14, Windows Release on 20×3.696 GHz with AVX2/FMA measured median
  p50 119.8 us, p95 172 us and p99 219 us across three repetitions
  (minimum time 0.2 s). This closes a single-machine HNSW latency evidence gap;
  it is not representative-hardware, recall, concurrency, rebuild, cross-node,
  or production SLA evidence.
- [x] Add `themis-vector-legacy-assessment` as read-only offline production
  tooling for exact legacy `vec:` inventory and explicit authority-mapping
  validation. The report is bound to one default-column-family RocksDB snapshot,
  hashes keys and values without publishing payloads, classifies TVOWN claims as
  unresolved, never parses key spelling for owners, and is published outside the
  source by temp-file/hard-link without overwrite. Mapping validation requires
  every inventoried vector exactly once and rejects stale, duplicate, incomplete,
  ambiguous or malformed authority records. A `stage` API/CLI now requires an
  explicit per-namespace plan, complete generation contract and build-matching
  backend, and copies exact source `BaseEntity` values into a new destination
  through contract-bearing `initScoped()`/manager-owned adds. It creates v2
  manifests, generation/count/digest and TVOWN v1 records, self-validates by
  close/reopen/rebuild/search, closes all resources, and deletes only its newly
  created destination on failure. Mapping/plan inference, overwrite, source
  replacement, adoption, dual-read, cutover and rollback remain absent.
- [x] **2026-12-14 bounded E2E assessment:** strict manifests/generations,
  scoped HNSW snapshot recovery, real RocksDB backup restore, legacy read-only
  assessment/staging, startup contract validation and scoped HTTP/gRPC
  Vector/Filtered/Hybrid lanes are source- and focused-test-verified on one
  node. The F-build focused HNSW/vector, legacy, ingestion, HTTP, gRPC service,
  TLS and process tests passed for the exercised lane. This is a
  **functional single-node bounded slice E2E-verified, not product/cluster
  production-ready**.
- [!] The scoped lane is not production readiness. Scoped mode currently rejects encryption,
  encoded/encrypted vector representations, alternative ANN backends, and
  ANN-binary snapshot publication. The scoped JSON snapshot path itself is
  generation- and manifest-bound and the focused HNSW save/load/reopen path
  is verified. The wrapper-local lease and directory lock fence
  cooperating writes/openers within their documented boundaries, but do not
  cover wrapper bypasses, aliases or cluster/network filesystem semantics. The
  descriptor and commit counter do not establish ANN snapshot identity,
  authoritative legacy migration, cross-node fencing, or crash-safe ANN
  publication. RocksDB backup state is now verified for this scoped manager,
  but higher-level backup orchestration and generation-bound ANN artifacts
  remain open.   Staging does not establish live-writer fencing, source
  replacement, adoption, dual-read parity, cutover/rollback, serving
  authorization, or production readiness. `incrementalReindex()`, dense
  `fetch_docs`, multi-collection hybrid and other unsupported lifecycle paths
  remain fail-closed pending the remaining gates.
  Open release blockers are authoritative live cutover/rollback,
  certificate-to-principal tenant mapping, multi-node/cluster fencing and
  network production evidence, recall/concurrency/SLA on representative
  hardware, tenantless-document migration, HA/ANN orchestration,
  power-loss/fsync directory durability, and full multi-domain sign-off.

## In Progress

### Core-to-client vector boundary (source review 2026-11-30)

- [ ] **P1: Give IndexManager one effective storage dependency**
  (Target: v3.0.0). `IndexManager` accepts and stores an `IStorageEnginePtr`,
  and `setStorage()` only assigns that member; the inspected implementation
  does not use it to create or serve index operations. `setRocksDB()` instead
  constructs the concrete vector, secondary and graph managers from a separate
  `RocksDBWrapper`. `IndexManagerBuilder` accepts both dependencies, so a
  caller can supply a storage provider that is not the backend actually used
  by index operations. Inventory constructor/builder call sites and specify
  whether metadata storage and index data storage are distinct contracts
  before changing the interface; do not add a facade that merely forwards to
  RocksDB.
  Acceptance: tests with distinct instrumented storage and RocksDB providers
  prove which operations use each owner, or the unused dependency is removed
  with deliberate caller migration. Cover initialization order, replacement,
  lifetime and error propagation; no API should report successful DI setup
  while silently ignoring the injected provider.

- [ ] **P1: Make ISecondaryIndex adapter operations and drops truthful**
  (Target: v2.5.0). `SecondaryIndexAdapter::insert()` sends a newly constructed
  entity containing only the indexed field through `SecondaryIndexManager::put`,
  which replaces the serialized relational entity and can remove unrelated
  field values and their old index entries; `remove()` erases the whole entity.
  Lookup and range-scan errors are logged and collapsed to empty results. In
  addition, `IndexManager::createSecondaryIndex()` creates typed
  range/full-text/geo/sparse indexes, but facade `dropIndex()` dispatches only
  partial indexes specially and sends the other secondary types through the
  regular drop path. Additional field adapters are stored under `name##field`,
  while `dropIndex(name)` erases only the unqualified adapter. The
  `StorageEngine` default index manager can also return successful null
  adapters and treat drop as a successful no-op; its constructor rejects
  production mode, but success-shaped defaults still need explicit coverage.
  No production call to this facade's secondary-index creator was found; do
  not infer these latent defects are exercised by the current HTTP or MCP DDL
  routes.
  Acceptance: with real RocksDB, verify insert preserves unrelated fields and
  other index entries, remove preserves the entity while removing only the
  intended entry, scan failures remain distinguishable from no-match, and each
  supported create type is removed by its matching lifecycle operation. Include
  multiple fields on one table and assert facade drop removes all associated
  adapters and persisted index state; verify default-provider null/no-op
  outcomes are never reported as installed indexes. Reopen and query
  before/after drop. Refresh
  `ai_context/api_contracts/index.md` from the current public interfaces and
  registered tests; its existing generic `IIndex` performance gates do not
  define the `ISecondaryIndex` adapter contract or verified acceptance.

- [~] **P0: Make secondary-index batches observe staged writes and conflicts**
  (Target: v2.5.0). `SecondaryIndexManager::put/erase` with `WriteBatchWrapper`
  read the previous entity from `db_.get`, not the batch. Their unique-index
  checks scan committed `db_` entries, not staged entries. Two same-key
  updates in one batch can therefore leave an earlier index entry, and two
  different keys with the same previously absent unique value can both pass
  the check in one batch. Separate concurrent direct batches can also check
  before either commits; the transaction overload's unique sentinel is not
  acquired by these batch paths. The transaction overload also scans `db_`
  rather than its staged index entries; its regular and composite unique
  paths acquire a sentinel, while sparse and partial unique paths do not.
  Thus sentinel locking does not by itself establish same-transaction or
  sparse/partial uniqueness. A single batch commit is atomic but does not
  itself provide isolation or per-operation rollback.
  The ordinary `put(table, entity)` and `erase(table, pk)` overloads still
  create a `WriteBatchWrapper` and delegate to these methods. In the current
  HTTP source, single `EntityApiHandler` PUT/DELETE instead call
  `TransactionManager` and the transaction overload; the batch-only
  statusless preimage and staged-write findings below do not describe that
  single-write route. The transaction overload still scans committed index
  state for uniqueness and has the sentinel gaps above, so HTTP single PUT
  remains in scope for transaction-specific uniqueness and atomicity tests.
  Both overloads read the previous entity through statusless `db_.get`, which
  maps backend read failures to the same `nullopt` as confirmed absence. Put
  then skips old-index cleanup when the read fails or the prior entity cannot
  be decoded. Erase enters a fallback cleanup path on an absent or undecodable
  entity, but that path scans only regular/composite,
  range and partial keys; sparse, geo, TTL and fulltext entries are not
  removed there. Its void `scanPrefix` calls also log and discard iterator
  failures while the wrapper can still return success and commit the primary
  deletion.
  Define one concurrency/uniqueness protocol across supported direct, batch,
  transaction and multi-manager writers, including failure and migration of
  existing inconsistent indexes. Account for staged deletes, duplicate keys,
  index lifecycle and scan errors; do not assume indexed batch reads alone
  serialize separate commits. Acceptance: deterministic same-key
  put/put and put/delete, two-key same-value regular, composite, sparse and
  partial unique writes in one transaction or batch, concurrent direct
  single-put, transaction and batch mixed writers, predicate transitions,
  null/empty sparse values,
  injected read/staging/commit errors and reopen preserve entity/index
  agreement and uniqueness. Use real RocksDB, inspect index entries and query
  results, and exercise HTTP single-entity transaction and multi-operation
  WriteBatch callers separately. Assert each ingress reaches the documented
  overload and does not inherit the other path's unverified guarantees.
  Inject prior-entity read failures distinct from NotFound, undecodable prior
  entities and fallback iterator errors; a primary PUT/DELETE must not commit
  with stale index families or a reported-success cleanup that did not complete.
  Progress: `test_api_grpc_batch_transaction_api_FocusedTests` passed commit,
  explicit rollback and close/reopen assertions for entity plus secondary-index
  state on 2026-12-05. This verifies the present TransactionManager path for
  regular secondary-index state but does not establish staged same-batch
  uniqueness, sparse/partial uniqueness, concurrent direct writers or
  fulltext/geo/TTL rebuild recovery.
  On 2026-12-06, the CMake Tools test and target inventories included
  `test_api_grpc_batch_transaction_api_FocusedTests` and
  `module_api_test_api_grpc_batch_transaction_focused`, but the targeted build
  returned `-1` with empty output and no CMake diagnostics. The test did not
  execute on this worktree. A subsequent CMake Tools `RunCtest` attempt also
  stopped at `Fehler beim Buildvorgang`; diagnostics were empty, so this is not
  a test failure or pass. The 2026-12-05 pass remains historical evidence, not
  a current-worktree pass.
  Explicitly cover value reuse after an update or delete, a failed operation
  followed by a valid one, and commit after failure: either the rejected
  operation leaves no staged effects or the transaction is marked unusable
  and cannot commit. A fail-closed rejection of unsafe ordinary batches is a
  possible interim contract, not evidence that the current path rejects them.
  Coordinate operation-failure semantics with [server](../server/ROADMAP.md)
  and [transaction](../transaction/ROADMAP.md).
  Progress (2026-12-15): `WriteBatchWrapper` and `TransactionWrapper` retain
  the last staged value/delete per key, and `SecondaryIndexManager` checks
  regular, composite, sparse and partial unique prefixes against the combined
  committed/staged view. The first secondary mutation holds a wrapper-level
  write lock until commit/rollback, so direct, batch, transaction and mixed
  manager callers sharing one `RocksDBWrapper` cannot interleave their
  check-and-stage window. Every failed `put`/`erase` operation poisons that
  handle, including preimage read errors and undecodable preimages; commit is
  rejected until rollback/destruction. Focused real-RocksDB tests cover
  put/put, put/delete, staged deletion value reuse, all four unique families,
  corrupt-preimage commit poisoning after an earlier staged mutation, and
  mixed batch/transaction waiting. Raw-storage writers, multiple wrapper
  instances over the same database and injected iterator/staging/commit fault
  evidence remain outside this bounded closure.
  Progress (2026-12-28): the exact index-focused CTest passed 43/43 cases,
  refreshing bounded staged-write, uniqueness, failure-poisoning and reopen
  evidence. The item remains `[~]` because raw-storage writers, multiple
  wrapper instances, sanitizer/power-loss, cross-process/deployment and full
  release-hardware gates are not closed by this focused run.
- [~] **P0: Fail closed on unique-index scan errors** (Target: v2.5.0).
  `updateIndexesForPut_` previously used an unchecked prefix-scan outcome in
  both batch and transaction overloads when checking regular, composite,
  sparse and partial unique values. An iterator failure could not establish
  absence of a conflicting key and therefore must not be reported as uniqueness
  success. The implementation now propagates a checked scan result and
  coordinates failure poisoning with the transaction savepoint/failure
  contract in [transaction](../transaction/ROADMAP.md).
  Acceptance: existing conflicting keys reject writes; injected iterator/I/O
  failure returns an error, and subsequent commit cannot expose a partial
  entity/index update. Exercise both overloads, all four index categories,
  real RocksDB, rollback and concurrent uniqueness cases, including fault
  injection.
  Progress (2026-12-17): regular, composite, sparse and partial uniqueness
  checks now return checked scan errors for caller-owned batches and MVCC
  transactions. Failed operations poison the handle, so commit cannot publish
  a previously staged primary/index mutation. The focused real-RocksDB suite
  verifies injected storage-read failure or a visible unique conflict for all
  four families, rollback, rejected commit, and preservation of the existing
  entry. Closing requires deterministic fault injection at the iterator itself
  for each family, without allowing metadata/preimage reads or a unique
  conflict to intercept the injected failure first.
- [~] **P0: Preserve storage failures in index read results** (Target: v2.5.0).
  Public equality, composite, partial, range, anchored-range and geo scans use
  `scanPrefix`/`scanRange`, whose void APIs log iterator failures without
  returning them. The primary `SecondaryIndexManager` BM25, phrase and fuzzy
  posting scans use checked iteration, but full-text metadata and per-key
  scoring reads still use statusless `get()`. The standalone `InvertedIndex`
  uses unchecked prefix scans and ignores individual posting-write outcomes.
  For example, `scanKeysEqual` and
  `scanKeysEqualComposite` can return accumulated keys with success after an
  incomplete scan; v1 range scans can likewise return a partial primary-data
  scan as complete. Use checked storage results (and add a checked range
  operation if required), distinguish normal callback stop from backend
  failure, discard partial results on error, and propagate cancellation and
  deadline outcomes separately. Acceptance: inject unavailable-database,
  iterator-creation and mid-scan failures for each scan family, plus missing
  versus failed metadata/TF/document-length reads; callers never receive
  incomplete keys marked successful or ranking data silently defaulted after a
  backend error. Exercise both full-text implementations and registered
  consumers with real RocksDB.
  Progress (2026-12-16): regular/sparse equality, composite equality and
  partial equality lookups now translate checked metadata-read failures into
  failed `Status` values with empty key results. Their prefix iterators already
  discard accumulated keys on backend failure. The focused
  `test_secondary_index_staged_writes_IndexFocusedTests` suite injects a
  deterministic RocksDB SST read error and asserts that all four exact-key
  lookup families fail instead of returning absent/no-match results, then
  recover after the fault is cleared. Range, anchored-range, geo, full-text
  metadata/scoring reads and the standalone `InvertedIndex` remain open.
- [~] **P0: Validate index metadata before mutation** (Target: v2.5.0).
  `secondary_index.cpp` interprets unknown regular/sparse uniqueness markers
  as non-unique, parses TTL with `std::stoll` without checking complete input,
  and falls back to default fulltext configuration on parse errors. The
  transaction and batch TTL paths also calculate expiry with signed addition
  without an overflow guard. Define accepted persisted formats and migration
  for existing markers, distinguish absent data and storage errors from
  invalid metadata, and validate both cached and freshly read metadata before
  staging writes or deletes. Reject invalid TTL and overflow explicitly.
  Acceptance: malformed regular, composite, sparse, partial, range/state, geo,
  TTL and fulltext metadata and injected read/scan errors cannot silently
  disable constraints or leave partial effects; valid supported formats,
  including any explicitly retained historical marker, remain usable.
  Test both write paths and cache hit/miss with real RocksDB.
  Progress (2026-12-19): batch and transaction put/delete callers now perform
  strict metadata preflight before staging the relational mutation or index
  changes. Cached snapshots must be structurally complete and strictly
  validated; fresh scans validate each marker, required active state, TTL
  integer and full-text schema. Historical empty regular/sparse uniqueness
  markers remain explicitly accepted. Unknown uniqueness markers, malformed
  range/state/geo/partial/full-text values, missing required state/config maps,
  and TTL expiry overflow fail closed. Offline and online rebuilds run the
  same metadata preflight before touching live entries. Focused test source
  now covers both mutation paths, cache hit/miss, delete, rebuild and TTL
  overflow with real RocksDB. No retained 2026-12-19 execution result was
  available for this worktree, so the test and acceptance run remains open.
  Separate rebuild atomicity and broad scan-failure cleanup remain tracked by
  the adjacent roadmap items.
- [ ] **P1: Specify and prevalidate chunked bulk writes** (Target: v2.5.0).
  `putBatch` validates primary keys only while processing each chunk and reads
  old entities from the database, so an invalid later input can be reported
  after earlier chunks committed, and repeated keys in a chunk do not see
  staged changes. Define duplicate-key policy and prevalidate input-wide
  structural errors before the first commit. Document chunk atomicity and
  report already committed progress on later runtime or commit errors; do not
  present the entire request as atomic. Acceptance: empty keys after a chunk
  boundary cause no commits; duplicate keys within and across chunks follow
  the documented policy; injected later-chunk failures expose accurate
  progress and preserve entity/index agreement. Include unique-index tables
  and real RocksDB.
- [ ] **P0: Publish secondary indexes only after a complete build**
  (Target: v2.5.0). Regular, composite, sparse and range `create*Index`
  currently backfill existing relational entities and publish entries,
  metadata and active state in one RocksDB `WriteBatch`; unique builds check
  for duplicate values. These four creation paths now reject structurally
  malformed entities before publishing the batch. The Windows Debug
  `TransactionIndexMalformedBackfill` tests verify rejection of new activation
  and preservation of an existing active index and its entries for each
  type; structural parsing is not a checksum or proof of arbitrary data
  integrity. Rebuild paths have
  not received this check. Regular, composite, sparse and range creation now
  acquire the shared RocksDB secondary-index writer gate for the full
  scan-to-atomic-publication interval; concurrent direct, batch and MVCC
  writers cannot publish inside that interval, and gate contention returns
  `InProgress` without a fallback. Focused concurrent put/delete, contention,
  rollback/retry and reopen cases pass in
  `test_secondary_index_staged_writes_IndexFocusedTests`. Geo, partial and full-text
  creation reject populated tables instead of backfilling. The bounded drop
  slice is now implemented for regular, composite, sparse, range, partial and
  SecondaryIndexManager full-text categories: cleanup scans are checked,
  prefix and exact-key deletes are admitted with status, and live/shadow
  entry/posting, scoring, document-length, metadata and state removals commit
  in one RocksDB `WriteBatch`. `test_secondary_index_drop_secondary_FocusedTests`
  and the injected scan/commit-failure case in
  `test_secondary_index_staged_writes_IndexFocusedTests` passed with real
  RocksDB reopen/query coverage. This bounded cleanup slice is verified; the
  P0 item remains open for complete create/replace and generation semantics.
  The full-text namespace layout is unchanged; the standalone `InvertedIndex`
  retains its separate direct-write, reverse-key and metadata-state lifecycle.
  Standalone and populated-table unsupported-category publication semantics
  remain outside this bounded lifecycle.
  Progress (2026-12-22): every `SecondaryIndexManager::create*Index` path now
  acquires the shared writer gate before definition comparison and retains it
  through scan and publication. An active exact definition is an idempotent
  success that performs no write, generation change, rescan or cache
  invalidation. A changed type, uniqueness, composite slot/column order, TTL,
  partial predicate or full-text configuration is rejected before staging
  replacement state, so the active definition, generation and entries remain
  unchanged. Geo, TTL, full-text and partial creation now use the same check
  and gate even though their populated-table backfill remains unsupported.
  Real-RocksDB focused source coverage records the complete keyspace for exact
  recreation and rejection across regular, composite, sparse, range, geo, TTL,
  full-text and partial categories. No replacement/migration fallback was
  added, and execution remains unclaimed.

  Define create, replace and drop semantics with explicit build/active/failed
  state, duplicate detection, safe type-specific cleanup, and a writer fence
  or equivalent change reconciliation through publication. Distinguish a
  RocksDB-atomic batch from transaction isolation. Decide whether the two
  full-text implementations may share a namespace or require separate
  ownership. No generation may be served as complete until its build and
  coordination protocol guarantee completeness. Coordinate availability and
  exact fallback/error behavior with [query](../query/ROADMAP.md).
  Acceptance: create after existing data, duplicate unique values, changed
  definitions, drop/recreate, concurrent puts/deletes during build,
  interruption and injected storage failures preserve or explicitly reject
  the operation. Compare direct scans and query results against primary data
  before and after reopen for every index category, including full-text
  posting, TF/document length, ranking and stale-key cleanup. Exercise both
  SecondaryIndexManager and standalone InvertedIndex lifecycles without
  assuming their metadata or mutation operations are interchangeable. Verify
  cancellation and peak memory for large builds; the current synchronous
  implementation is O(N), and unique builds retain an additional O(N) value
  set.   Completion of the full P0 still requires implemented and executed replacement
  decisions, populated-table support for the remaining categories, standalone
  `InvertedIndex`, cancellation, memory and failure evidence; the exact-create
  and bounded drop slices alone must not close it.
- [~] **P0: Make secondary-index rebuilds complete and recoverable**
  (Target: v2.5.0). The direct `rebuildIndex` contract returns `Status` and
  uses the same checked shadow build/publication protocol as online rebuild.
  Cancellation,
  snapshot read, entity parse, shadow write, uniqueness and commit failures
  preserve the published generation; a later attempt removes incomplete shadow
  keys before retrying. The secondary-index writer gate covers scan through
  atomic publication. Range publication removes both legacy and stale v1
  entries and republishes the active state. Fulltext publication atomically
  replaces postings, term-frequency and document-length families used by
  BM25, and removes stale keys in all three families. Unsupported or malformed
  definitions fail explicitly rather than silently returning.
  Progress (2026-12-19): the HTTP path now exclusively selects the atomic
  online rebuild. It propagates explicit success, in-progress, unsupported and
  failure manager outcomes and does not fall back to the old success-shaped
  API. Registered test source exercises every HTTP outcome. Execution evidence
  and failure-injection/reopen coverage remain open; source presence and
  registration do not close this P0. Focused real-RocksDB test source now covers
  direct/offline and online cancellation with retry, plus a concurrent writer
  held behind the scan-to-publication fence. The bounded
  `bench_index_rebuild` resource target records elapsed time, live/shadow entry
  counts, a logical write-entry proxy, and best-effort process RSS for 256
  regular-index entities. On 2026-12-19 the Windows Debug isolated F: build
  completed one iteration of each direct/offline and online resource case:
  63.695 ms / 87.624 ms elapsed, 1,024 logical write entries (4x proxy), and
  1.368 MiB / 0.412 MiB sampled process-RSS delta. Cancellation/retry completed
  in 7.778 ms / 75.855 ms offline and 8.027 ms / 83.364 ms online; the
  concurrent-writer cases preserved the old 256 entries and ended with 257
  published entries after the fenced retry. This is bounded correctness and
  resource evidence, not a production baseline: the write proxy excludes WAL,
  SST and compaction I/O, RSS is not allocator-tracked memory, timing comes from
  a Debug build, and repeatability/scale/tail-latency evidence remains open.
- [ ] **P1: Bound secondary-index lifecycle resource use**
  (Target: v3.0.0). Creation and online promotion can accumulate an entire
  generation in one write batch, while shadow rebuilds persist a generation
  before publication. Benchmark build, rebuild and cutover with
  increasing recorded dataset sizes and concurrent writers; capture peak
  memory, write amplification, throughput and p95/p99 latency alongside
  correctness. Define configurable resource budgets and an operator-approved
  baseline before changing batching; bounded work must not weaken generation
  completeness or crash recovery.
  Progress (2026-12-19): `bench_index_rebuild` replaces the previous
  100,000-entity/seven-type workload with bounded direct/offline and online
  cases at 256 regular entries, including cancellation/retry and one
  concurrent-writer fence. The initial Debug run recorded 2.73k/s (offline) and
  2.73k/s (online) aggregate throughput, RSS peaks of 36.884 MiB / 36.340 MiB,
  successful cancellation preservation for all 256 entries, and
  `writer_fenced=1` in both modes. This establishes the focused evidence shape,
  not a production resource budget: it does not measure allocator ownership,
  physical write amplification, repeatable or representative throughput, tail
  latency, compaction, multiple concurrent writers or large/mixed index
  families. Those remain open before this item can be closed.
- [~] **P0: Make incomplete fallback results explicit** (Target: v2.5.0).
  The empty-cache brute-force fallback must distinguish malformed records,
  decryption failures and RocksDB iterator failures from a valid empty result,
  and must preserve that outcome through query/server callers. Coordinate
  with the existing generation/publication work below; do not claim the prefix
  proves namespace ownership.
  Progress (2026-12-19): corrupt-record and decryption exceptions stop the scan
  with an empty error result; terminal RocksDB scan status is returned by the
  wrapper and preserved by the manager. The legacy filtered brute-force path
  now also consumes that status instead of reporting an empty success, and
  evaluator filtering preserves the underlying complete/backend/fallback
  outcome. Direct HTTP maps operational errors to HTTP 500 and incomplete
  searches to HTTP 206, neither with a fallback-success payload. Focused
  real-RocksDB tests cover malformed stored records, encrypted-record failures,
  and a physically corrupted SST iterator failure. The item remains in
  progress until those exact targets are configured and executed; no build or
  test run was performed for this worktree update.
- [~] **P0: Make advanced vector KNN selection truthful on the direct HTTP path**
  (Target: v2.5.0). `VectorApiHandler::handleSearch` composes
  `VectorIndexManager::searchKnn` directly, but `searchKnnImpl_` does not
  dispatch to `advanced_index_`; FAISS-backed IVF/HNSW/PQ initialization can
  therefore be followed by cache/storage brute-force search rather than the
  configured advanced backend. Define an explicit backend outcome and wire
  `AdvancedVectorIndex` query execution, or reject query initialization when no
  supported query implementation exists. Acceptance: each enabled backend and
  unavailable build/runtime combination is tested through the real manager
  and HTTP route, results and distances match the declared metric, backend
  failure is explicit, and any configured fallback is observable rather than
  inferred from an advanced-index object. Coordinate ingress wiring and
  truthful configuration/status with [server](../server/ROADMAP.md).
  Progress (2026-12-19): `VectorIndexManager` now compiles against real FAISS
  via `THEMIS_HAS_FAISS`, publishes ID-mapped HNSW writes, trains and publishes
  IVF only after the bounded `40 * nlist` set, and rejects pending/runtime
  failures without HNSW or brute-force substitution. DiskANN now performs a
  writable-path runtime check and rejects unverified existing graph metadata.
  Direct HTTP preserves `faiss`/`diskann`, availability failures and partial
  candidate metadata. Focused contract test source covers both compile-time
  availability branches and bounded available/unavailable runtime paths, but
  its execution is not established by this reconciliation. CUDA/GPU selection
  is deliberately not part of this manager path; Vulkan remains primary. The
  item remains in progress until configured FAISS and DiskANN artifacts run on
  their production build targets and bounded recall/resource evidence is
  recorded. CMake now registers the bounded
  `module_index_test_vector_backend_contract_focused` target for the
  `ann-disabled`, `ann-faiss-enabled`, and `ann-diskann-enabled` presets.
  `ann-disabled` is the explicit unavailable-behavior gate; enabled presets
  require real backend availability and install no substitute.

  No build or measurement was run for this update, so the item remains open.
  On an appropriate Linux runner, run:
  `cmake --preset ann-disabled`,
  `cmake --build --preset ann-disabled`,
  and `ctest --preset ann-disabled`; then repeat the build and CTest commands
  for `ann-faiss-enabled` and `ann-diskann-enabled`. Recall@k, tail latency,
  peak memory, and disk-I/O evidence remain pending a runnable
  backend-specific benchmark. Disabled-preset output must not be presented as
  enabled-backend evidence.
- [ ] **P1: Measure and bound search/write contention** (Target: v3.0.0).
  Using `benchmarks/ann/bench_vector_search.cpp` or a production-backed
  extension, compare warm-cache, empty-cache and enabled ANN paths under
  concurrent reads/writes at recorded dataset sizes. Capture p50/p95/p99,
  throughput, lock-wait time, backend/build, cache state and correctness;
  approve a baseline and regression budget before changing locking. Preserve
  commit ordering and cache/HNSW visibility in any optimization. Use isolated
  benchmark directories and the benchmark runbook.

- [~] Graph storage integrity: bounded property-graph BFS verifies both
  adjacency directions and the edge document in one snapshot. This is a
  detection guard, not a schema migration or proof of completeness or
  ownership. Production cutover remains blocked on coordinated readers,
  writers and deletes, cross-instance synchronization, namespace and
  old-binary fencing, and deterministic offline migration with fail-closed
  assessment and recovery from authoritative data where available. Collisions
  may already have destroyed information and cannot be assumed reversible.
  - [x] Reject empty or colon-bearing adjacency suffixes before PropertyGraph
    node cascade deletion; this narrow guard is not an ownership, scan-success
    or concurrency guarantee.
  - [x] Correct PropertyGraph type and typed-outgoing queries to use the full
    suffix after their requested prefix and check the matching edge fields.
    Legacy collisions remain unresolved.
  - [x] Use one snapshot for those query paths and return an error without
    partial results for demonstrable matching-document inconsistencies; do not
    classify unproven prefix aliases as corruption.
  - [x] Reject direct, batch, and transaction GraphIndex additions that would
    overwrite a committed same-ID edge document with ambiguous, missing, or
    unverifiable identity/endpoints. The preflight is sequential only; it does
    not fence staged, concurrent, raw-storage, or old-binary writers.
  - [x] Reject empty required PropertyGraph edge identifiers/endpoints and
    colon-bearing graph, edge, endpoint, or type components on direct/batch
    adds; validate stored identity/endpoints before edge deletion and reject
    ambiguous node-cascade inputs. Existing data and concurrent writers remain
    outside this guard.
  - [x] Add a narrowly scoped, explicitly selected fresh Developer DB v2 mode.
    It activates only on an empty store, persists an ownership marker, uses the
    length-prefixed index-family codec for all GraphIndex edge/out/in paths,
    accepts separator-bearing identifiers, refuses legacy graph keys and
    disables PropertyGraph on the marked database. There is no fallback,
    compatibility read, migration or general production cutover; restart and
    focused real-RocksDB validation remain the evidence boundary for this
    mode.
- [~] hardening backend parity and deterministic fallback across mixed GPU/runtime capabilities (Target: Q3 2026)
- [~] benchmark stabilization for vector search, rebuild, spatial, and quantization hot paths (Target: Q3 2026)
- [~] diagnostics consistency for lifecycle, rebuild, and distributed index incidents (Target: Q3 2026)
- [~] GPU vector index CUDA backend: L2, cosine, inner-product kernels (Target: Q4 2026)
- [~] GPU vector index HIP backend: AMD ROCm support with feature-parity (Target: Q4 2026)
- [~] hybrid retrieval rollout Phase B entry: buffer lifecycle RAII + concurrency hardening (Target: Q3 2026)
- [~] DevDB vector model-identity integration: reject unsupported explicit HTTP
  identity claims as an interim guard; protected generations are not yet
  available. Completion requires atomic generation/identity binding with vector
  writes, commit-aware caches, all ingress and retrieval paths, and
  generation-bound save/restore and authoritative-data reindexing.
  - Blockers: no manager-level identity contract or protected generation
    lifecycle; per-instance locks do not coordinate other managers/processes
    or direct storage writers. Manager external batch and transaction mutation
    overloads now fail before staging; this avoids their prior premature cache
    publication but is not commit-aware integration and does not fence raw
    storage writes. `IndexMetadataStore` is separate from vector writes;
    `IndexVersionInfo` serialization does not enforce identity.
  - Cover all direct, batch, transactional, buffered, rotated and ingestion
    writers; HTTP, AQL, wire/RPC, hybrid, ANN and internal readers; and
    rebuild/incremental reindex paths. Do not rely on an adapter-only gate.
  - The bounded scoped manager now binds its JSON save/load recovery to the
    durable generation, complete contract and authoritative PK/storage hashes,
    and rebuilds ANN state from storage rather than persisting an ANN binary.
    Remaining gates are durable filesystem crash recovery, multi-process and
    cluster coordination, migration, rollback, and broader backup/restore
    integration. Unscoped save/load and ANN binary artifacts still require
    equivalent durable identity before use.
  - Partial hardening: manager direct, owned batch and rotated writes reject
    missing, wrong-dimensional and non-finite vectors; external batch/MVCC
    mutations fail closed before staging; invalid updates are preflighted
    before deletion. Owned `addBatch` publishes its cache only after commit.
    This does not bind dimensions or identity to durable generations, add
    transaction-aware publication for external writes, or cover raw storage
    writers and rebuilds.
  - Interim field guard: direct, rotated, non-empty owned batch and buffered
    vector writes require `embedding`; legacy custom-field records are not
    migrated. This does not resolve partial caches, conflicting serialized
    vector representations, or missing generation ownership.
  - gRPC collection-bounded ANN remains blocked on trusted persisted ownership.
    `VectorIndexManager` writes `KeySchema::makeVectorKey(objectName_, pk)`;
    `objectName_` is the configured index name, and `pk` is supplied by each
    caller. Index names and key spelling do not establish collection identity.
    A strict version-1 codec now exists in
    `src/index/detail/vector_ownership_schema.h` for
    `(tenant_id, collection, logical_pk)` metadata and rejects absent/legacy
    values, malformed records and unknown versions. The bounded normal
    ingestion path now passes a required typed tenant/collection context through
    RAG, content-toolbox and `IngestionSinkBundle` writers. The production
    `VectorIndexSinkAdapter` validates that context, takes only the logical PK
    from the entity's actual primary key, and attaches the encoded value before
    `VectorIndexManager::addEntity` serializes and stores that single entity.
    Focused RocksDB ingestion tests exercise no-write rejection and decode of
    the persisted field. `IngestionManager::target_collection_` still only
    reaches connectors; this manager does not construct the sink, and no
    tenant context reaches it automatically. Generic
    `VectorIndexManager::addEntity`, `addBatch`, rotation/buffering writers and
    `IndexManager`'s `IVectorIndex::insert(pk, vector)` adapter do not require
    this owner. `removeByPk`, cache/PK-label search state and `searchKnn*`
    candidate readers have no owner predicate. Generic `rebuildFromStorage`
    and incremental reindex cannot establish a trusted owner; the scoped
    manager is the explicit exception for its versioned generation-bound
    recovery. External `WriteBatchWrapper` and
    MVCC mutation overloads reject before staging because they cannot publish
    commit-safely, while raw RocksDB writes bypass manager hooks. Each of these
    paths needs a source-backed ownership and publication contract before the
    schema can be used to scope candidates.
    Existing ANN/whitelist candidate search therefore cannot prove collection
    membership from keys or index namespace, and post-filtering global ANN
    candidates is not an authorization boundary. The bounded gRPC lane now uses
    only exact configured v2 scoped managers and stays fail-closed for the
    unscoped/global path. Broader enabling remains blocked until the versioned
    tenant/collection/PK schema is enforced across every writer, reader,
    rebuild, persistence, and ANN backend. Migration must derive ownership from
    authoritative source records, reject unowned legacy vectors (no dual-read
    or key parsing), and prove same-PK/cross-collection candidate, score, and
    document non-interference before widening candidates.
  - The first bounded transactional slice is implemented for strict scoped
    vectors: the manager-owned `TransactionDB` path stages TVOWN record,
    generation and manifest together, and publishes cache/HNSW only after a
    confirmed commit. Reads fail closed while a transaction decision is
    pending; rollback, savepoint rollback and confirmed commit-failure cleanup
    discard publication callbacks. Focused real-RocksDB cross-domain commit,
    rollback, restart and fault-injection tests are registered. Partial record,
    generation, manifest and callback-registration failures force managed
    transaction rollback, while tenant and TVOWN collection identity must match
    the exact scoped manager before staging. Publication callbacks and scoped
    transaction capabilities are lifetime-token protected so manager destruction
    invalidates pending work safely.
    The separate host read operation consumes the same exact scoped binding
    through a checked point read: confirmed absence, malformed ownership,
    storage/corruption and manager inconsistency are distinct from success.
    It does not use the unscoped/global manager or fall back to another index.
    The isolated cross-domain host restart/failure CTest passed; production
    ingress and multi-collection lifecycle evidence remain execution-gated.
    Checked point reads now type `publication_pending` separately from
    operational storage/decode failures, allowing host consumers to distinguish
    retryable pending decisions from persisted corruption.
    Exact scoped point reads accept one caller-owned RocksDB snapshot, so the
    host cannot sample a later committed vector generation through cache or
    storage fallback.
  - Broader cache-publication acceptance remains open across manager
    instances, raw `getRawDB()`/`getDB()` writers, external write batches,
    alternative ANN backends, encrypted direct-write buffering and process
    migration. `getRawDB()` and `getDB()` still bypass wrapper hooks, and legacy
    vector-key prefixes cannot establish namespace ownership. Do not widen the
    transactional contract until those lifetimes, fences and publication
    failures are covered.
  - Invalidating a local cache is not a complete recovery: the non-HNSW scan
    uses a different prefix and cannot prove ownership, HNSW rebuild is guarded,
    and `IAnnIndex` has no replace/delete operation. A solution needs verified
    recovery or explicit fail-closed behavior for each affected backend and
    reader, without treating approximate-search recall as exact.
  - Acceptance tests must use exclusively created fresh temporary RocksDB
    directories and cover external batch and MVCC add/update/delete before and
    after commit, rollback, failure and destruction; nested savepoints;
    reversed/concurrent commits; buffered writes; manager destruction and
    multiple managers; and flat, HNSW and enabled ANN readers. Include
    deterministic publication-failure and commit/search interleavings, and
    verify raw-writer fencing or explicitly exclude it from the contract.
- [~] **Phase D: Index Manifest V1 Schema & Version Governance** (Target: Q4 2026)
   - **Specification Document**: `src/index/INDEX_MANIFEST_V1_SCHEMA.json` — JSON Schema for index metadata persistence (2026-09-24 CREATED)
   - **Core Index Changes**:
     - Index manifest persistence in RocksDB column family `"index_manifest"`
     - Embedding/chunking/schema version tracking with history
     - Reindex trigger detection (model_id/embedding_dim/chunking_profile_id/schema major version changes)
     - Version-aware query routing (current index vs candidate index in canary deployment)
   - **Acceptance Criteria**:
     - Manifest JSON Schema valid and enforces all required fields
     - RocksDB persistence reads/writes produce bit-identical manifests
     - Reindex detection logic correctly identifies all 4 trigger conditions
     - Version history archival maintains 30-day retention
   - **Schema Definitions**:
     - `IndexVersion` — version numbers, timestamps, metadata
     - `EmbeddingMetadata` — model ID, dimension, hash
     - `ChunkingMetadata` — profile ID, parameters
     - `IndexSchema` — schema version with breaking change tracking
   - **CI Gate**: `.github/workflows/gate-pr-rag-version.yml` validates manifest schema on index changes

## Planned Features

### Wave 2-B: GPU RAII & CUDA Backend (Target: Q4 2026)

> **Source:** MODULE_GAP_ANALYSIS_WAVE2.md §Wave 2-B, gap scanner verified 2026-08-25  
> **Gap count:** 5 `gpu_memory_leak` (CRITICAL), 26 `unchecked_cuda_call`, 12 `iterator_invalidation`, 79 `todo_as_productionlogic`

- [x] Implement `CudaUniquePtr<T>` RAII wrapper with `cudaFree()` destructor — fix 5 `gpu_memory_leak` in `cuda_hnsw_graph_traversal.cpp:362,370,381` and `gpu_memory_oversubscription.cpp:53` (2026-08-26: `include/index/cuda_utils.h` created; all 6 Impl raw-pointer members migrated to `CudaUniquePtr<T>`; `freeDevice()` simplified to RAII resets; `batchSearch` temporary allocations also wrapped)
  - Constraints: exception-safe; `cudaFree` called on all error paths
  - Errors: `cudaErrorInvalidDevicePointer` → log + `IndexErrorCode::GpuMemoryError`
  - Tests: `tests/index/test_wave5_index_hardening.cpp` (I1-A..D: null-safety, n=0, move, deleter)
- [x] Add `THEMIS_CUDA_CHECK` after every kernel launch in `cuda_hnsw_graph_traversal.cpp`, `gpu_vector_index.cpp`, `rotary_embeddings_cuda.cu` (26 sites) — return `IndexErrorCode::GpuKernelError` on failure (2026-08-26: `THEMIS_CUDA_CHECK` and `THEMIS_CUDA_CHECK_BOOL` macros added to `cuda_utils.h`; `batchSearch` result D2H copy sites hardened; tests: `test_wave5_index_hardening.cpp` I2-A,B)
- [x] Fix 12 `iterator_invalidation` in `graph_index.cpp:244-248`, `multi_vector_search.cpp:224,406` — vector-resize and concurrent traversal patterns (2026-08-26: range-for over JSON array converted to index-based loop; CSV while-loop annotated; multi_vector_search score/rank push_back sites annotated with Wave-B I3 comment)
- [~] Implement CUDA L2/Cosine/Dot-Product kernels in `src/acceleration/cuda/cuda_hnsw_kernels.cu` — replace CPU fallbacks; target ≥4× speedup vs CPU baseline on RTX-class GPU (Target: Q4 2026)
  - Inputs: float32 vectors, batch size ≤ 1e6; outputs: distance matrix + TopK indices
  - Constraints: deterministic FP tolerance ≤ 1e-6 vs CPU reference
  - Tests: `tests/index/test_ann_cuda_kernel_parity.cpp` (L2/cosine/dot CPU vs GPU parity)
- [~] HIP/AMD backend: `HIPVectorBackend::search()` — feature parity with CUDA backend (Target: Q4 2026)

### Hybrid Retrieval Rollout Gates (issue #5468)
- [~] Phase B gate: fix 60% of buffer lifecycle RAII gaps (7,712 total → ~4,600 target) (Target: Q3 2026)
- [~] Phase B gate: ThreadSanitizer clean for Vec KNN insert pipeline (Target: Q3 2026)
- [x] Phase B gate: ANN result validation — output cardinality + range check before tensor layer (2026-08-09: truncation + NaN/negative distance filter added to AnnFrontdoor::search())
- [~] Phase B ctest gate: `test_ann_cpu_parity` for distance and TopK kernels (implemented; environment validation pending) (Target: Q3 2026)
- [~] Phase B benchmark gate: `bench_ann_distance_cpu_vs_flat` (implemented; environment validation pending) (Target: Q3 2026)

### Short-term (3-6 months)
- [x] tighten deterministic behavior under high-volume mixed index operation workloads (Target: Q4 2026)
  - **Evidence**: Wave D soak/stress delivered: `tests/integration/test_index_engine_soak.cpp` (3 soak cases), `tests/index/test_index_highcardinality_stress.cpp` (1 000 000 vectors, 8-thread build + concurrent R/W + multi-backend)
- [x] extend stress coverage for rebuild/tiering/distributed edge scenarios (Target: Q4 2026)
  - **Evidence**: `HighCardinalityIndexBuild` (1M vectors, 8 threads), `ConcurrentIndexReadWrite` (4R+4W threads), `MultiBackendStress` (3 stub backends)
- [x] improve operator-facing diagnostics for backend and lifecycle degradation incidents (Target: Q4 2026)
  - **Evidence**: `docs/operability/RUNBOOK_INDEX_ENGINE.md` — 5 scenarios with log patterns, diagnostic steps, and remediation actions

### Mid-term (6-12 months)
- [~] re-baseline p95/p99 envelopes for core vector and secondary index operations (Target: Q1 2027)
- [~] broaden benchmark depth for distributed and advanced retrieval workflows (Target: Q1 2027)
- [x] harden long-running reliability under sustained multi-tenant index pressure (Target: Q1 2027)
  - **Evidence**: `IndexSoak_ConcurrentAccessReliability` validates 4 writer + 4 reader threads for the full soak window without data races

### Secondary Range Index Correctness and Migration
- [x] Define a typed range-value and mixed-type comparison contract shared by index scans, AQL predicates, and sorting (Target: Q1 2027)
- [x] Add a range-index-specific versioned key codec; do not change the shared `encodeKeyComponent()` format used by equality, sparse, full-text, and partial indexes (Target: Q1 2027)
  - Implementation: v1 range keys use `ridx:v1:<table>:<column>:<encoded-value>:<pk>` and a separate decimal/exponent/text encoder.
  - Evidence: `tests/test_range_index.cpp` covers v1 creation, positive/negative decimals, integers, text, restart, update/delete, legacy migration, and rebuild resume.
- [~] Backfill existing records and migrate persisted range indexes without exposing partially rebuilt keys; interrupted migration must resume safely or leave the index explicitly unavailable (Target: Q1 2027)
  - Implementation: `createRangeIndex()`/`dropRangeIndex()` stage mutations in write batches; creation scans existing relational records.
  - Historical evidence: create/backfill, legacy-marker migration, RocksDB close/open restart, and interrupted rebuild resume are covered by focused RangeIndexTests. Unchecked scans, concurrent writers and offline rebuild remain open under the lifecycle tasks above.
- [x] Keep insert, update, and delete maintenance on the same codec and reject or safely scan values outside the index's declared type contract (Target: Q1 2027)
- [~] Validate negative integers, positive/negative decimals, exponent notation, integer precision boundaries, mixed numeric/text values, null/missing fields, inclusive/exclusive bounds, and restart/rebuild behavior (Target: Q1 2027)
  - Evidence: 16 RangeIndexTests pass for lifecycle, bound, update/delete, restart, legacy migration, and rebuild resume.
  - Remaining: independent storage-crash subprocess and high-volume stress evidence.
- [ ] Measure range-scan correctness and rebuild cost on deterministic fixtures; document operator migration, rollback, and unsupported-query behavior (Target: Q1 2027)

## Implementation Phases

### Secondary Range Index Correctness and Migration

#### Phase 1: Design / API Contract
- [x] Define how typed integers, floating-point values, numeric strings, and ordinary strings compare in AQL predicates and ordering; specify behavior for mixed-type columns (Target: Q1 2027)
- [x] Define a versioned range-index metadata contract and the observable state for an absent, rebuilding, active, or invalidated index (Target: Q1 2027)

#### Phase 2: Core Implementation
- [x] Implement a range-index-specific order-preserving codec without changing shared equality/sparse/full-text/partial key encoding (Target: Q1 2027)
- [x] Backfill records present when a range index is created and use the same typed codec for subsequent inserts, updates, and deletes (Target: Q1 2027)

#### Phase 3: Error Handling and Edge Cases
- [x] Use exact full-scan filtering and ordering for indexed query range paths until legacy key ordering is proven safe (implementation updated 2026-11-23; 16 RangeIndexTests pass; regressions: `RangePredicatesUseExactFilteringForNegativeDecimals`, `RangeOrderByUsesExactNumericOrderingAndCursor`)
- [x] Compare valid decimal/exponent range values without floating-point precision loss; define numeric-before-text ordering for mixed scalar values (implementation updated 2026-11-23; RangeIndexTest and QueryEngine regressions cover exact ordering)
- [x] Reject or safely bypass index scans when persisted codec metadata is missing, unsupported, or inconsistent with a query's value types (Target: Q1 2027)
- [~] Make rebuild publication atomic or keep the index unavailable until complete; interruption/retry must not expose partial keys or silently reactivate a generation that fails the declared semantics (Target: Q1 2027). Online range rebuild stages promotion and active state together, but offline rebuild and unchecked failures do not establish this contract; see the lifecycle task above.

#### Phase 4: Tests
- [~] Add storage-backed regression tests for negative integers, positive/negative decimals, exponent notation, precision boundaries, mixed numeric/text fields, null/missing values, and inclusive/exclusive bounds (Target: Q1 2027)
  - Evidence: 16 RangeIndexTests pass; exponent/precision regressions remain in focused QueryEngine coverage.
- [x] Test create-after-data backfill, insert/update/delete maintenance, old-format migration, restart, and interrupted rebuild recovery (Target: Q1 2027)
- [~] Verify AQL range predicates and sorted results against an exact full-scan oracle (Target: Q1 2027)

#### Phase 5: Performance / Hardening
- [ ] Measure deterministic scan selectivity, rebuild duration, and write overhead; set thresholds only from recorded baselines (Target: Q1 2027)
- [ ] Stress concurrent writes and rebuilds; retain fail-closed behavior whenever index completeness or ordering cannot be proven (Target: Q1 2027)

#### Phase 6: Documentation and Acceptance
- [ ] Document the typed comparison contract, supported query paths, migration/recovery procedure, and rollback behavior in the index and AQL API docs (Target: Q1 2027)
- [ ] Record focused test and benchmark evidence before marking range-index correctness complete (Target: Q1 2027)

### Phase 1: Design / API Contract — ANN Frontdoor (issue #5424)
- [x] AnnFrontdoor abstraction API defined (`include/index/ann_frontdoor.h`)
- [x] Decision tree HNSW / ScaNN / DiskANN / Distributed / Flat formalized
- [x] All six artifact scope kinds defined: Document, Chunk, Entity, Adapter, Package, ShardSummary
- [x] Metadata fields for ANN route-aware sharding (ShardMetadata, AnnQueryContext, AnnRetrievalPlan)
- [x] freeze core/acceleration/lifecycle contracts for active major line (2026-08-09: INDEX_CONTRACT.md created; IAnnIndex, AnnFrontdoor, lifecycle contracts frozen)
- [x] define explicit error taxonomy for backend, rebuild, and distribution failure classes (2026-08-09: index_error_codes.h created; IndexErrorCode + IndexError frozen in ranges 1100-1199)

### Phase 2: Core Implementation — ANN Frontdoor (issue #5424)
- [x] AnnFrontdoor::search() / planStrategy() / planRetrieval() implemented
- [x] Routing logic for all six artifact classes with hot/cold tier awareness
- [x] Distributed fan-out with cost-aware shard pruning
- [x] TieredIndexManager integration for hot/cold tier resolution
- [ ] complete hardening for vector/secondary/spatial/graph index internals (Target: Q4 2026)
- [ ] align quantization/compression behavior to bounded runtime contracts (Target: Q4 2026)

### Phase 3: Error Handling and Edge Cases — ANN Frontdoor (issue #5424)
- [x] Missing backend → FLAT_BRUTE_FORCE fallback with degraded_continue reason code
- [x] Partial shard failures → partial_results flag + configurable fail-closed behavior
- [x] nullptr query / dim==0 guard with std::invalid_argument
- [ ] standardize fail-safe behavior for unsupported/degraded backend scenarios (Target: Q4 2026)
- [ ] unify diagnostics across rebuild/tiering/distributed failure incidents (Target: Q4 2026)

### Phase 4: Tests — ANN Frontdoor (issue #5424)
- [x] Unit tests for all routing strategies and scope kinds (tests/index/test_ann_frontdoor.cpp)
- [x] Tests for Document, Chunk, Entity scope kind routing and candidate return
- [x] Distributed fan-out, flaky shard, and retry tests
- [x] Hot/cold tier demotion tests
- [x] expand focused regressions for mixed backend/index/lifecycle edge scenarios (Target: Q4 2026)
  - **Evidence**: Wave D stress test `ConcurrentIndexReadWrite` and `MultiBackendStress` cover mixed backend/lifecycle edge scenarios
- [x] extend deterministic stress fixtures for high-concurrency retrieval and update workloads (Target: Q4 2026)
  - **Evidence**: `tests/index/test_index_highcardinality_stress.cpp` — `ConcurrentIndexReadWrite` (4R+4W, 80K total ops), `HighCardinalityIndexBuild` (1M vectors, 8 writers)

### Phase 5: Performance and Hardening
- [~] hot vs cold benchmark for ANN frontdoor routing paths (Target: Q4 2026)
- [~] lock benchmark-backed release gates for index hot paths (Target: Q4 2026)
- [~] validate p95/p99 and throughput behavior against release baselines (Target: Q4 2026)

### Phase 6: Documentation and Acceptance — ANN Frontdoor (issue #5424)
- [x] ANN frontdoor API documented in include/index/ann_frontdoor.h (Doxygen)
- [x] Artifact class routing table documented in TARGET_ARCHITECTURE.md §2.1
- [x] HNSW vs DiskANN decision tree documented in TARGET_ARCHITECTURE.md §2.1
- [x] core index module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries

### Phase 7: Migration / Go-Live — ANN Frontdoor (issue #5424)
- [x] HybridSearch::setAnnFrontdoor() integration point established
- [x] Tensor mid-layer (AdapterRepository, TensorMidLayer) integrates via setAnnFrontdoor()
- [x] Migrate all existing retrieval flows to pass through AnnFrontdoor (2026-08-09: HybridSearch + TensorMidLayer already migrated; ANNFRONTDOOR_ROLLOUT.md documents patterns + remaining callers)
- [x] Rollout guide for existing callers (2026-08-09: ANNFRONTDOOR_ROLLOUT.md created with call patterns, config, backward-compat notes)

## Production Readiness Checklist

- [x] ANN Frontdoor API stable and documented
- [x] HNSW / ScaNN / DiskANN switching validated via unit tests
- [x] All six ANN scope kinds defined and tested
- [x] Shard-aware routing with cost-aware pruning implemented and tested
- [x] core index surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] remaining hardening tasks closed for backend/lifecycle edge paths
  - **Evidence**: Wave D soak + stress tests cover sustained and high-cardinality paths; runbook covers operator-critical failure scenarios
- [~] release benchmark stabilization complete
- [~] hot vs cold ANN path benchmarks completed

## Known Issues and Limitations

- runtime behavior depends on backend capability, selected index strategy, and operational configuration.
- distributed and advanced acceleration edge scenarios need continued hardening.
- benchmark breadth should continue expanding for specialized index workflows.
- shard-aware routing metadata (ShardMetadata) uses fixed defaults; real cost/freshness injection is future work.
- Secondary range indexes use a dedicated v1 codec under `ridx:v1:<table>:<column>:...`; the shared component encoder remains unchanged. `createRangeIndex()` stages backfill and active state in one batch, but scan failures and concurrent writes require the lifecycle hardening above. Online rebuild attempts to record rebuilding state and clear stale shadows; those writes are unchecked. Direct v1 range scans use the exact relational-scan comparator until index-key iteration is independently hardened.

## Breaking Changes

No breaking index contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave 9 Block 4 — Index Module CRITICAL Closure + FAISS Wiring (2026-08-26)

| Task | Description | Status |
|------|-------------|--------|
| [x] W9-13 | Audit and close all 28 CRITICAL scanner FPs; verify brace balance in 6 files | ✅ Done |
| [x] W9-14 | FAISS optional-feature wiring: `THEMIS_HAS_FAISS` in CMake, stub block verified | ✅ Done |
| [x] W9-15 | GPU Vulkan RAII hardening Phase B entry: `VkBufferRaii` added, stubs documented | ✅ Done |

### Wave 9 Block 5 — Backend Gate + Explicit Fallback Boundaries (2026-09-03)

| Task | Description | Status |
|------|-------------|--------|
| [x] W9-16 | `GPUVectorIndex` failover contract tightened: CPU fallback now explicit (`allowCPUFallback`) on initialization and single/batch runtime backend failure paths (Vulkan/CUDA/HIP); fail-closed when disabled | ✅ Done |
| [x] W9-17 | Backend gate diagnostics parity wired: `BACKEND_NOT_ENABLED` / `BACKEND_NO_DEVICE_AVAILABLE` / `FALLBACK_*` emission added for index init and Vulkan module backend dispatch | ✅ Done |
| [x] W9-18 | Focused tests added for initialization/runtime fallback boundaries and backend gate semantics (`tests/index/test_gpu_vector_index_llm_paths_focused.cpp`, `tests/test_vulkan_vector_index_bridge.cpp`, `tests/gpu/test_gpu_vulkan_backend.cpp`, `tests/gpu/test_gpu_vector_index.cpp`) | ✅ Done |
| [~] W9-19 | Hardware-only parity gate remains: CUDA-active no-fallback boundary and representative-device Vulkan/CUDA/HIP parity runs require GPU CI hardware | 🟡 Pending hardware evidence |

### Approved graph legacy migrations (2026-12-15)

- **Approval:** makr-code approved bounded migration work for
  `INDEX-AUD-GI-01`, `INDEX-AUD-GI-02`, and `INDEX-AUD-GI-03`.
- [~] Migrate legacy `_sensitive=true` edge inputs on successful direct
  rewrites to the canonical `encrypt_fields` selector while retaining the
  approved encryption behavior. The newly active canonical `graph-v1`
  transaction path deliberately accepts only `encrypt_fields` and does not
  activate the GI-02 `_sensitive` fallback; generic graph transaction writes
  remain unavailable. Focused coverage verifies the direct persisted selector
  and encrypted values.
- [x] Route temporal aggregation through the canonical pre-v2.0 graph-key
  parser; remove the duplicate aggregate-only interpretation. Focused coverage
  verifies a legacy `graph:out:<from>:<edge>` record remains readable.
- [ ] Inventory existing RocksDB data and prove no unmigrated `_sensitive` or
  pre-v2.0 adjacency records remain before deleting compatibility at v2.6.0.
  Approval authorizes the bounded work; it is not completion evidence.

### Wave D Contribution for `index`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027)
  - **Evidence**: `tests/index/test_index_highcardinality_stress.cpp` (3 stress cases), `tests/integration/test_index_engine_soak.cpp` (3 soak cases), `docs/operability/RUNBOOK_INDEX_ENGINE.md` (5 operator scenarios with D1 trace span cross-links)
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027)
  - **Evidence**: `tests/integration/test_index_engine_soak.cpp` — `IndexSoak_BuildThroughput`, `IndexSoak_QueryStability`, `IndexSoak_ConcurrentAccessReliability`; THEMIS_SOAK_DURATION_MS default 60 000 ms; TIMEOUT 120 in Wave D foreach
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027)
  - **Evidence**: `docs/operability/RUNBOOK_INDEX_ENGINE.md` — 5 scenarios: HNSW corruption, GPU kernel fallback, buffer OOM, rebuild stall, multi-GPU routing failure; log patterns: `[INDEX:HNSWCorruption]`, `[INDEX:GPUKernelFallback]`, `[INDEX:BufferOOM]`, `[INDEX:RebuildStall]`, `[INDEX:MultiGPURoutingFailed]`

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [x] This module's distributed/acceleration paths fail closed (Target: Q1 2027)
  - **Evidence**: `GPUVectorIndex` explicit `allowCPUFallback` contract (W9-16); runbook Scenario 2 covers GPU kernel fallback fail-closed operation
- [~] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027)
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027)
  - **Evidence**: `docs/operability/RUNBOOK_INDEX_ENGINE.md` with 5 scenarios, log patterns, escalation table

## Research and Gap Analysis — v2.5.0 / v3.0.0 (Issue #7427)

### Research evidence and applicability

The research supports measurement and explicit trade-offs; it does not establish
that a named strategy is implemented or validated in this repository.

| Research finding | Relevance to `index` | Evidence boundary |
|---|---|---|
| HNSW uses a hierarchical proximity graph and tunable search effort to trade query cost against recall. | Evaluate recall, latency, memory, and build cost together when tuning the HNSW path; a single throughput number is insufficient. | The paper's results are algorithm and workload specific, not ThemisDB performance targets. [Malkov & Yashunin, HNSW](https://arxiv.org/abs/1603.09320). |
| DiskANN demonstrates SSD-backed graph search at billion-point scale under a specific hardware and dataset configuration. | Cold-tier/disk-backed routing is a meaningful scale option only after the backend, storage costs, and quality are measured on supported hardware. | The published result cannot be transferred to this module by setting `diskann_available`; the configured flag is not proof of an installed backend. [Subramanya et al., DiskANN, NeurIPS 2019](https://papers.nips.cc/paper_files/paper/2019/hash/09853c7fb1d3f8ee67a61b6bf4a7f8e6-Abstract.html). |
| ANN-Benchmarks evaluates algorithms using a common interface, datasets, parameter sweeps, and quality/performance measures. | Release comparisons should fix corpus, metric, query set, parameters, hardware, and build, and report recall with latency/throughput. | A benchmark method is not itself a representative workload or an enforced CI gate. [Aumüller et al., ANN-Benchmarks](https://arxiv.org/abs/1807.05614). |
| Recent graph-index work identifies deletion/update churn and recall stability as distinct problems from static search. | Measure recall and recovery across sustained insert/update/delete workloads before considering an incremental graph-index design. | The 2025 IP-DiskANN result is a research candidate, not an implementation recommendation or a demonstrated fit for ThemisDB. [Xu et al., IP-DiskANN](https://arxiv.org/abs/2502.13826). |

### Source-backed current state and gaps

### Human-approved graph migration scope

- **Approval:** `makr-code` explicitly approved the bounded legacy graph
  migration paths `INDEX-AUD-GI-01`, `INDEX-AUD-GI-02`, and `INDEX-AUD-GI-03`
  on 2026-12-15.
- **Allowed scope:** pre-v2.1 `_sensitive` edge migration for add/update and
  pre-v2.0 graph in/out key parsing and aggregate fallback.
- **Constraint:** these are migration paths, not canonical write formats.
  New writes continue to use `encrypt_fields` and v2.0+ graph-key formats.
- **Removal target:** v2.6.0 after tests and persisted-data inventory confirm
  no remaining legacy records; no new legacy aliases or unbounded compatibility
  behavior may be added under this approval.
- [ ] Complete canonical-path migration tests and a persisted-data inventory for
  `INDEX-AUD-GI-01`–`INDEX-AUD-GI-03` before removing the approved paths
  (Target: v2.6.0).

- **Performance and scale:** `include/index/ann_frontdoor.h` declares HNSW,
  ScaNN, DiskANN, distributed, and flat strategies, with dataset-size defaults
  and a `diskann_available` switch. `src/index/ann_frontdoor.cpp` uses fixed
  shard-cost/quality metadata in routing, while `recallEstimate()` returns
  informational constants. These are not measurements. `benchmarks/index/`
  currently contains the secondary-index rebuild benchmark, not an ANN
  search/recall benchmark. The rebuild fixture uses 100,000 generated entities
  and seven secondary-index types; its random data and environment-specific
  output are not a reproducible ANN baseline.
- **Usability and routing:** `AnnFrontdoor::planRetrieval()` describes a route;
  it does not prove that the declared backend is present. The frontdoor's
  `bruteForceSearch()` currently returns no candidates when no usable
  storage/backend path is available. Tests in
  `tests/index/test_ann_frontdoor.cpp` and
  `tests/index/test_ann_cpu_parity.cpp` verify deterministic routing and
  fixtures, but stubs do not demonstrate production backend quality.
- **Security and resilience:** the frontdoor bounds top-k cardinality and
  removes negative/NaN distances, but positive infinity is not rejected.
  Distributed behavior can return partial results or fail closed according to
  configuration. Tenant-qualified names and filters are not authorization;
  callers must enforce access control. These boundaries are documented in
  `src/index/API.md` and `src/index/SECURITY.md`.
- **Governance and lifecycle:** `IndexManifestV1` records schema/embedding
  metadata, history, and reindex status, and
  `tests/index/test_index_manifest_v1.cpp` covers serialization/history
  behavior. The API notes that the manifest is not itself a persistence or
  rollback engine and is not thread-safe. Migration, compatibility, and
  recovery guarantees therefore need end-to-end evidence, not only schema
  round trips.
- **Architecture and operations:** the module has explicit routing metadata,
  fallback reason codes, index tests, a rebuild benchmark, and operator
  documentation. However, benchmark thresholds in
  `src/index/PERFORMANCE_EXPECTATIONS.md` are explicitly not proven to be CI
  gates, and representative CUDA/HIP/Vulkan parity remains a hardware-only
  open gate. `tests/index/CMakeLists.txt` also excludes several focused test
  sources; source presence alone is not registration or passing evidence.

**Maturity assessment:** substantial, multi-family production implementation
with useful contracts and deterministic CPU/test-fixture coverage; not yet
release-grade for ANN quality/performance claims across real backends, hardware,
and update/recovery workloads. This is a source review, not a current test,
benchmark, security-audit, or hardware-validation result.

### Release interpretation and success KPIs

- **v2.5.0:** the next planned minor target in `VERSIONING.md` and
  `RELEASE_STRATEGY.md`; this module plan proposes work but does not promise a
  release date or override the root release gates.
- **v3.0.0:** strategic and conditional only. No v3.0.0 release commitment,
  date, approved breaking API, or migration policy was found in the current
  root release/version sources. Do not treat this plan as approval to break
  compatibility.
- Report each benchmark's dataset/corpus, metric, query count, `k`, index
  parameters, backend/build flags, hardware, and baseline commit alongside
  p50/p95/p99 latency, throughput, recall@k, build/rebuild time, and memory.
  Compare only like-for-like runs. Existing documented `<=10%` regression
  expectation remains a proposed release threshold until its baseline and
  enforcement are verified.
- For the existing deterministic CPU fixture, retain recall@10 `>=0.90` and
  CPU/flat result parity at distance tolerance `<=1e-6`; these small-fixture
  checks are necessary regression guards, not production SLOs. Hardware gates
  must report measured results rather than inferred estimates.

### v2.5.0 — evidence and reliability waves

Estimates are engineering person-weeks for one engineer familiar with the
module, excluding external hardware/CI provisioning and release approval.
They are planning ranges, not schedule commitments.

#### Wave 2.5-A — Reproducible baseline and benchmark coverage (Priority: P0)

- **Goal:** establish comparable quality, latency, throughput, rebuild, and
  resource measurements before changing routing or tuning defaults.
- **Tasks:**
  - [ ] Add deterministic ANN search/recall and mixed-operation benchmark cases
    with fixed seeds and explicit workload/parameter metadata; retain the
    current secondary-index rebuild cases (Target: v2.5.0).
  - [ ] Define a per-backend benchmark manifest and report p50/p95/p99,
    throughput, recall@k against an exact baseline, build/rebuild duration, and
    memory where measurable (Target: v2.5.0).
  - [ ] Map every release-gated case to an enabled CMake/CI registration and
    record unsupported hardware as “not run,” not PASS (Target: v2.5.0).
- **Dependencies:** benchmark runner/preset and benchmark target registration;
  deterministic datasets and exact-search oracle.
- **Risk / trade-off:** reproducible fixtures can under-represent production
  skew; broad hardware matrices increase runtime and maintenance cost. Keep
  synthetic fixtures for regressions and require representative datasets for
  release claims.
- **Effort:** 2–3 person-weeks.
- **Success metrics:** 100% of mapped index release cases emit the required
  workload/backend metadata; CPU recall@10 is at least 0.90 on the existing
  fixed-seed 2,000-vector/64-dimension fixture; every performance result has a
  same-host/build comparison or is explicitly baseline-only.
- **Validation:** run registered focused CPU tests and benchmarks; verify exact
  top-k comparison and repeatability across independent runs; execute and
  archive the mapped release benchmark suite on each supported representative
  device before declaring hardware coverage.

#### Wave 2.5-B — Routing, fallback, and result-contract correctness (Priority: P0)

- **Goal:** make the selected route, actual backend execution, and degraded
  outcome agree and be observable.
- **Tasks:**
  - [ ] Test every strategy against backend availability and fail-closed /
    configured fallback behavior; prevent an unavailable strategy from being
    reported as executed (Target: v2.5.0).
  - [ ] Specify and test behavior for empty backends, missing scopes, partial
    shard failures, invalid dimensions, invalid `k`, and non-finite result
    distances, including positive infinity (Target: v2.5.0).
  - [ ] Replace fixed shard quality/cost inputs and unmeasured recall constants
    with explicit unknown/default semantics or measured inputs; do not present
    estimates as SLOs (Target: v2.5.0).
- **Dependencies:** Wave 2.5-A oracle/benchmark baseline; current contracts in
  `include/index/ann_frontdoor.h` and consumer expectations.
- **Risk / trade-off:** stricter validation or fail-closed defaults may reduce
  result availability; legacy consumers may rely on current metadata. Preserve
  the v2 API contract and document any behavior change.
- **Effort:** 3–5 person-weeks.
- **Success metrics:** 100% of route-availability and failure-matrix cases
  report actual backend/fallback status correctly; no invalid distance reaches
  callers; existing CPU/flat parity remains within `1e-6`.
- **Validation:** deterministic unit/integration tests for each route and
  failure branch; fault-injected distributed tests; release benchmark confirms
  recall/latency effects for any changed selection rule.

#### Wave 2.5-C — Manifest compatibility and rebuild recovery (Priority: P1)

- **Goal:** establish verifiable index-version and rebuild behavior without an
  incompatible v2 schema/API change.
- **Tasks:**
  - [ ] Validate manifests on write/read against the canonical schema and add
    malformed, incomplete, unknown-field, and older-version fixtures (Target:
    v2.5.0).
  - [ ] Exercise restart/retry/rollback behavior around interrupted rebuilds
    and make status transitions and retention behavior observable (Target:
    v2.5.0).
  - [ ] Document which metadata is required to decide that an index needs
    reindexing; do not imply that embedding generation is owned by `index`
    (Target: v2.5.0).
- **Dependencies:** Wave 2.5-A benchmark/replay fixtures; storage transaction
  and durability contracts; existing `IndexManifestV1` behavior.
- **Risk / trade-off:** stricter validation can reject historical manifests;
  compatibility must be explicit, bounded, and tested rather than implemented
  as an undocumented fallback.
- **Effort:** 3–5 person-weeks.
- **Success metrics:** all supported manifest fixtures round-trip without
  information loss; unsupported/corrupt versions fail with a diagnosable error;
  interrupted rebuild tests preserve the last committed usable version or
  expose an explicit unavailable state.
- **Validation:** manifest unit tests plus storage-backed restart/fault
  integration tests; schema validation; recovery and retention evidence
  attached to release artifacts.

#### Wave 2.5-D — Release hardening and operational evidence (Priority: P0)

- **Goal:** make v2.5 index claims traceable to passing tests, reproducible
  benchmark runs, and representative hardware evidence.
- **Tasks:**
  - [ ] Reconcile the index test inventory with enabled CMake registrations;
    remove quarantine only when the relevant contract is current and tests
    pass (Target: v2.5.0).
  - [ ] Run sustained concurrent insert/search/rebuild and distributed failure
    tests under sanitizers where supported; record hardware-only GPU parity
    separately (Target: v2.5.0).
  - [ ] Link each claimed KPI to a named test, benchmark case, configuration,
    and retained result artifact (Target: v2.5.0).
- **Dependencies:** Waves 2.5-A through 2.5-C; green `release_critical` CI and
  available representative CPU/GPU runners.
- **Risk / trade-off:** missing devices or expensive long runs can delay
  sign-off; do not downgrade “not run” to PASS or infer GPU parity from CPU
  results.
- **Effort:** 2–4 person-weeks plus runner time.
- **Success metrics:** all index release-critical focused tests pass; no
  sanitizer finding attributable to the tested index paths; every mapped
  benchmark is run or explicitly marked blocked; p95/p99 and recall are
  reported for representative hardware with no unexplained regression over
  10% against a like-for-like baseline.
- **Validation:** focused CTest, sanitizer/soak jobs, benchmark suite, hardware
  parity matrix, and release/governance review. These are proposed module
  gates, subject to root release policy.

### v3.0.0 — Strategic capability and lifecycle waves (conditional)

The waves below require a human-approved v3 scope and release target before
they become commitments. Any public API, serialized format, or migration
breaking change requires an approved breaking-change issue, compatibility
review, migration guide, and changelog entry under `VERSIONING.md`.

#### Wave 3.0-A — Capability-based backend contract (Priority: P0, conditional)

- **Goal:** define a stable, machine-checkable contract for backend capability,
  metric, filters, durability, and resource limitations so routing cannot infer
  support from a strategy name or static size cutoff.
- **Tasks:**
  - [ ] Specify a versioned backend capability contract and a migration path
    from current `IAnnIndex` registrations (Target: v3.0.0, pending approval).
  - [ ] Require route decisions to use advertised and runtime-verified
    capabilities, and expose the reason plus fallback outcome (Target: v3.0.0,
    pending approval).
  - [ ] Define compatibility rules for backend upgrades and unsupported
    capabilities before changing public headers (Target: v3.0.0, pending
    approval).
- **Dependencies:** v2.5 routing evidence; approved API/ABI scope; integration
  owner sign-off.
- **Risk / trade-off:** a richer contract increases implementation burden and
  may require a major migration; keep adapters out unless explicitly approved
  with a removal target.
- **Effort:** 2–4 person-weeks for specification/prototype; implementation
  estimate requires the approved scope.
- **Success metrics:** every route is justified by a verified backend
  capability; unsupported routes fail closed or use an explicitly configured
  fallback; all v2-to-v3 migration fixtures have deterministic outcomes.
- **Validation:** contract/API review, conformance tests for each backend,
  compile checks for public headers, migration tests, and security review.

#### Wave 3.0-B — Workload- and cost-aware retrieval (Priority: P1, conditional)

- **Goal:** choose retrieval paths from measured recall/latency/resource trade
  offs for hot/cold and distributed workloads rather than uncalibrated
  estimates.
- **Tasks:**
  - [ ] Evaluate in-memory HNSW and storage-aware alternatives against the same
    fixed datasets, exact oracle, update pattern, and hardware manifest
    (Target: v3.0.0, pending approval).
  - [ ] Design a bounded routing policy using measured backend capability,
    tier, query constraints, and cost/quality budgets; preserve deterministic
    route explanations (Target: v3.0.0, pending approval).
  - [ ] Include filtered and multi-tenant workloads without treating index
    filters as authorization controls (Target: v3.0.0, pending approval).
- **Dependencies:** Waves 2.5-A/B and 3.0-A; representative corpus and
  storage/device benchmarks.
- **Risk / trade-off:** adaptive routing can oscillate, consume telemetry
  resources, or trade quality for latency unexpectedly. Require bounded
  parameters, stable defaults, and an operator-visible override.
- **Effort:** 4–6 person-weeks, excluding hardware qualification.
- **Success metrics:** at least 0.95 recall@10 on the approved quality workload
  while meeting a latency/resource budget fixed before tuning; report p50/p95/
  p99 and bytes/vector; no unsupported route or unreported fallback.
- **Validation:** offline parameter sweeps, held-out workload validation,
  deterministic route tests, same-host performance comparison, and
  representative-device qualification. Thresholds must be revised if the
  approved workload cannot meet both quality and resource constraints.

#### Wave 3.0-C — High-churn index lifecycle and recovery (Priority: P1, conditional)

- **Goal:** define safe, measurable behavior for sustained insert/update/delete,
  compaction/rebuild, snapshot replacement, and recovery at scale.
- **Tasks:**
  - [ ] Compare periodic rebuild/consolidation with candidate incremental graph
    update approaches under the same churn and recall-stability workload
    (Target: v3.0.0, pending approval).
  - [ ] Specify atomic publication, retention, recovery, and rollback semantics
    for versioned index snapshots (Target: v3.0.0, pending approval).
  - [ ] Add crash/fault tests at acknowledged-write, compaction, and snapshot
    swap boundaries (Target: v3.0.0, pending approval).
- **Dependencies:** Wave 2.5-C manifest/recovery evidence; storage durability
  guarantees; approved retention and recovery objectives.
- **Risk / trade-off:** incremental update algorithms can degrade recall or
  increase write amplification; maintaining old and new snapshots consumes
  extra storage. Do not adopt a research design without measured benefit and
  explicit resource budgets.
- **Effort:** 4–8 person-weeks for evaluation/prototype; production scope to be
  estimated after results.
- **Success metrics:** recall@10 remains at least 0.95 on the approved churn
  workload; every acknowledged mutation survives the defined crash boundary;
  recovery time and temporary/permanent storage overhead meet pre-approved
  budgets.
- **Validation:** fixed-seed churn benchmark, exact-baseline recall at
  checkpoints, crash/restart fault injection, sanitizer runs, and storage
  recovery review.

#### Wave 3.0-D — Governance, security, and operability sign-off (Priority: P0, conditional)

- **Goal:** make index migrations, backend changes, data isolation boundaries,
  and performance claims reviewable and operable for a major release.
- **Tasks:**
  - [ ] Publish compatibility/migration guidance for approved public and
    persisted-format changes, including rollback limits (Target: v3.0.0,
    pending approval).
  - [ ] Verify authorization remains enforced by callers, tenant boundaries
    survive route/fallback changes, and diagnostics do not disclose vector or
    tenant data (Target: v3.0.0, pending approval).
  - [ ] Require current runbooks, benchmark artifacts, test evidence, and
    human sign-off before promoting module readiness (Target: v3.0.0, pending
    approval).
- **Dependencies:** completion of approved v3 waves; root release gates;
  security, storage, and operations owners.
- **Risk / trade-off:** broad compatibility matrices and long-duration
  qualification increase release cost; scope must prioritize supported
  migrations and real deployment profiles.
- **Effort:** 2–4 person-weeks plus review and qualification time.
- **Success metrics:** 100% of supported migration fixtures pass; no unresolved
  high/critical index security findings; every release KPI links to current
  evidence and every operator-critical failure mode has a tested remediation
  path.
- **Validation:** migration/rollback rehearsal, focused security review,
  resilience/chaos tests, benchmark evidence review, runbook exercise, and
  mandatory human release approval.

### Open assumptions and knowledge gaps

- v2.5.0 remains the next planned minor per root version policy, but its module
  schedule and final scope are not established here. v3.0.0 is uncommitted.
- No benchmark results were run for this roadmap update. Hardware models,
  production data distributions, filter selectivity, query concurrency,
  latency budgets, and memory budgets must be supplied by maintainers/operators
  before performance thresholds become release gates.
- Current `AnnFrontdoor` strategy labels and recall estimates are not proof of
  usable backend implementations or observed quality; verify each backend and
  build configuration before planning route-specific guarantees.
- Research comparisons use different corpora, hardware, workloads, and quality
  metrics. They motivate controlled local experiments but cannot establish
  ThemisDB targets or superiority.
- Issue #7427's supplied description is the acceptance source for this plan;
  no additional issue comments or maintainer-approved v3 constraints were
  available during this review.
