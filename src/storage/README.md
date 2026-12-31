---
Author: "ThemisDB Contributors"
Created: "2026-10-18"
Last Updated: "2026-12-31"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent; AI assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../include/storage/storage_engine.h"
  - "../../include/storage/rocksdb_wrapper.h"
  - "../../include/storage/mvcc_store.h"
  - "../../include/storage/wal_storage.h"
  - "../../include/storage/streaming_ingest_manager.h"
  - "../../include/storage/backup_manager.h"
  - "../../include/storage/tiered_storage.h"
  - "storage_engine.cpp"
  - "mvcc_store.cpp"
  - "wal_storage.cpp"
  - "streaming_ingest_manager.cpp"
  - "../replication/replication_manager.cpp"
  - "../../tests/storage/CMakeLists.txt"
  - "../../tests/CMakeLists.txt"
Related_Milestone: "DOC-WEEKLY-2026-W45"
Documentation_Update_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Storage module

## Zweck

The storage source tree contains several related but distinct components. This
overview makes no module-wide durability, ACID, recovery-time, or availability
claim; those depend on the component, configuration, backend, and caller.

## Scope

The module covers the storage engine and RocksDB wrapper, versioned storage,
WAL facilities, and separate backup, blob, tiering, and maintenance components.
See the [component interfaces](ARCHITECTURE.md#components-and-public-interfaces).

## Canonical storage keys

`KeySchema::parseKey()` is the strict reader for the supported `rel:`, `doc:`,
`node:`, `edge:`, `vec:`, `idx:`, and `graph:` grammars. Unknown, unprefixed,
incomplete, and extra-component keys return no parse result. Formatters throw
for components containing the reserved `:` separator. Scan-prefix formatting
continues to allow an empty trailing primary-key component, but that prefix is
not itself a valid complete key. The length-prefixed `graph:v2:` codec and
PropertyGraph's scoped keys are explicitly separate graph-owned domains;
consumers use `GraphIndexManager::readNodeDocument()` rather than
reconstructing them through `KeySchema`.

## Scalar secondary-index encoding

Equality-index payloads are type-tagged before key escaping: strings use
`s:`, signed integers `i:`, finite doubles `d:`, and booleans `b:`. This
prevents JSON values such as string `"42"`, number `42`, string `"true"`, and
boolean `true` from sharing an index key. `getFieldAsString()` remains an
ordinary scalar conversion; `extractField()` and
`extractAllFields()`/`extractFieldsWithPrefix()` return canonical index text.

This is a persisted-key format change with no automatic read fallback. Upgrade
procedures must rebuild all regular, composite, sparse, and partial scalar
indexes before queries or index maintenance use the database.

## Quickstart (Build/Run)

From the repository root, configure a build as described in
[`SETUP.md`](../../SETUP.md), with `-DTHEMIS_BUILD_TESTS=ON` (some presets
disable tests). For an existing configured build directory, build and run the
focused WAL test registered in
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt):

```sh
cmake --build <build-dir> --config Release --target test_wal_storage_focused
ctest --test-dir <build-dir> -C Release -R "^WALStorageFocusedTests$" --output-on-failure
```

Replace `<build-dir>` with the configured directory and `Release` with its
configuration. Registration is not evidence that the test has been executed.

## API/CLI Einstieg

Start with [`storage_engine.h`](../../include/storage/storage_engine.h) for
`StorageEngine`, or the [API contract](API.md) for the separate MVCC, WAL, and
ingest interfaces. Callers must inspect returned errors; `createDefault()` uses
development/test dependencies, not a production configuration.
Callers that need a definitive local write result must use the
`CommitOutcome`-returning direct, batch, transaction, `WriteBatch`, or
`WriteBatchWithIndex` API. Only `Committed` confirms the synchronous outcome;
unsupported durability and durability-unconfirmed failures do not fall back
or retry. Checked staging is all-or-nothing. The focused test source is
registered, but no passing result is implied here.

## Integrationsueberblick

```mermaid
flowchart LR
    Caller --> Engine[StorageEngine]
    Caller --> MVCC[MVCCStore]
    Caller --> Ingest[StreamingIngestManager]
    Engine --> Rocks[RocksDBWrapper]
    MVCC --> Rocks
    Ingest --> Rocks
    Replication[Replication manager] --> WAL[WALStorage]
```

**Interpretation:** These are separate integration surfaces, not a single
mandatory write pipeline: the engine, MVCC store, and ingest manager use a
RocksDB wrapper, while replication uses the separate WAL API. See
[`storage_engine.cpp`](storage_engine.cpp), [`mvcc_store.cpp`](mvcc_store.cpp),
[`streaming_ingest_manager.cpp`](streaming_ingest_manager.cpp), and
[`replication_manager.cpp`](../replication/replication_manager.cpp).

## Component map

- `StorageEngine` provides `open`, `close`, `put`, `get`, `del`, and callback
  scans over its `RocksDBWrapper`. Its default dependency implementations are
  development/test shims; production-mode checks are implemented in
  `storage_engine.cpp`.
- `MVCCStore` stores HLC-versioned keys in a supplied, already-open
  `RocksDBWrapper`. It exposes latest and timestamp-relative reads, history
  scans, and version garbage collection. It is not automatically the same write
  path as `StorageEngine`.
- `WALStorage` is a separate append/replay/checkpoint API. Its configured
  `fsync_on_write` policy affects sync behavior; this API must not be conflated
  with RocksDB's internal WAL or assumed to wrap every `StorageEngine` write.
- `WALStorage::open()` can report `Complete`, `TruncatedTail`, `Corrupted`,
  `TimedOut`, or `Failed` through its optional `RecoveryResult` output. Strict
  recovery is the default; the configurable millisecond timeout is unlimited
  at zero and rejects negative values. Progress observers receive synchronous
  per-record snapshots and a terminal status; reports include replay counters,
  segment, elapsed time, and error detail. Explicit `SkipCorrupted` quarantines a corrupt
  segment under `<wal_dir>/quarantine`; callback aborts and I/O errors fail
  open. These source-level behaviors do not establish crash-harness or benchmark
  evidence.
- Recovery progress and terminal metrics are recorded through `MetricsCollector`;
  non-complete outcomes emit to `storage.audit`. The synchronous progress
  observer should be fast and must not throw; blocking I/O and callbacks cannot
  be interrupted by the recovery deadline. Public structure layout changes
  require binary consumers to rebuild.
- `StreamingIngestManager::ingestBatch()` admits all events or none: BLOCK
  waits for full-batch capacity and times out without enqueueing; DROP returns
  zero and drops the entire batch if capacity is insufficient. Flush uses
  atomic RocksDB WriteBatch chunks; failed chunks and the remaining suffix are
  retained ahead of newer events for ordered, PUT-idempotent retry.
- Backup, PITR, blob, tiering, maintenance, integrity, and diagnostics
  components have their own interfaces and configuration. Their presence does
  not establish an end-to-end guarantee for every deployment.
- RocksDB transaction handles are close-guarded: close rejects new transaction
  creation, waits for admitted transactions to commit, roll back, or be
  destroyed, and releases the database only afterward. Destruction of an
  active transaction attempts rollback. This lifecycle guarantee is separate
  from durability: ordinary and durable commit profiles must be interpreted
  using their effective WAL/sync configuration.
- Options-based backup creation does not report success when a requested
  supported codec, remote delivery, or retention step fails. Unsupported
  compression and directory encryption fail closed; encrypted restore and
  remote durability remain separate roadmap gates. ZSTD/LZ4 backups remain
  discoverable because `MANIFEST.json` stays uncompressed; compressed payload
  files are materialized automatically for verification and full restore.
- New backup artifacts require `INTEGRITY_MANIFEST.json`. Verification and
  restore reject missing, malformed, incomplete, extra, symlinked, or
  size/checksum-mismatched payload files. This is corruption detection, not a
  cryptographic authenticity guarantee or a complete backup-chain contract.
- The optional GGML tensor bridge never exposes a fake tensor. Linked ggml or
  an injected allocator must populate mappings; absent allocation returns an
  invalid handle. Prefetch and TT-type registration require a compiled or
  injected backend and otherwise fail closed. Enabling ggml/io_uring build
  options requires the corresponding dependency at configure time.

## Known Limitations

- A WAL operation reports errors through `Result`; `fsync_on_write` defaults
  to true but is configurable. See [`API.md`](API.md) and
  [`IMPLEMENTATION.md`](IMPLEMENTATION.md).
- New WAL writes use v2 frames with a header CRC validated before lengths and
  an independent commit boundary. Legacy v1 frames remain readable, but
  ambiguous full-header v1 tails fail closed without truncation. New writes
  can follow legacy frames in a segment; downgrading to a v1 binary after the
  first v2 append requires restoring a pre-upgrade WAL/data backup. See
  [`wal_storage.h`](../../include/storage/wal_storage.h) and the
  [recovery contract](API.md#known-recovery-limitation).
- The all-64 length-bit, mixed-version, legacy-preservation, and incomplete-v2
  tail regressions are registered in source but are not yet execution evidence
  for this change.
- MVCC timestamp reads and the WAL's recovery callback are separate contracts;
  neither implies a transaction-isolation or recovery guarantee for all module
  components.
- The tiered-storage header declares a local three-tier manager and migration
  controls. Its declarations do not establish measured latency or universal
  non-blocking behavior.
- `EncryptedBlobBackend` encrypts data routed through that decorator only. It
  does not imply encryption of RocksDB, WAL, backup, or audit files.
- The source and test registration maps are in
  [`ARCHITECTURE.md`](ARCHITECTURE.md),
  [`tests/storage/CMakeLists.txt`](../../tests/storage/CMakeLists.txt), and
  [`benchmarks/storage/CMakeLists.txt`](../../benchmarks/storage/CMakeLists.txt).

## Verweise

- [`API.md`](API.md) — caller-facing contracts
- [`IMPLEMENTATION.md`](IMPLEMENTATION.md) — source boundaries and validation
- [`OPERATIONS.md`](OPERATIONS.md) — operational signals and limitations
- [`RUNBOOK.md`](RUNBOOK.md) — operational troubleshooting; verify recovery
  actions against the deployment
- [`ROADMAP.md`](ROADMAP.md) — module planning and evidence status
- [`SECURITY.md`](SECURITY.md) and [`TRUST.md`](TRUST.md) — security boundaries
