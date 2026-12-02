---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-02
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
---

Exact model backend not verifiable from final document text alone.

# Architecture - Temporal Module

<!-- Status: current | source review: 2026-12-02 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The temporal C++ interfaces and implementation cover system-versioned and
bitemporal records, query helpers, interval indexes, aggregation, snapshots,
retention, CDC, conflict handling, compression, migration, and tier/cold-store
operations. This is a source inventory, not a claim that every path is durable,
production-ready, or wired to a query language.

## Main Execution Planes

1. Query and version-semantics plane
- temporal query engine, bitemporal table/join, and system-versioned behavior

2. Lifecycle and consistency plane
- snapshot/retention/conflict-resolution and migration behavior

3. Indexing and throughput plane
- temporal/interval indexing, aggregation, CDC, and compression behavior

## Core Contracts

### Provider / consumer boundary

**Provides:** [`SystemVersionedTable`](../../include/temporal/system_versioned_table.h)
offers current, as-of and history operations.
[`TemporalQueryEngine`](../../include/temporal/temporal_query_engine.h)
and [`TemporalSpatialQuery`](../geo/temporal_spatial_query.cpp) consume
caller-supplied table references; this does not establish automatic AQL
integration or a deployed server route.

**Consumes:** [`RetentionManager`](../../include/temporal/retention_manager.h)
borrows scheduled table pointers, which must remain valid until scheduler
stop or manager destruction. Stopping does not remove scheduled entries, so
their pointers must also remain valid if the scheduler is restarted; its
optional pre-delete archive is in memory.
Tier and cold-store backends have separate lifetime and persistence contracts.
Callers own authorization and must not infer durable recovery from snapshots
or the archive. [Temporal tests](../../tests/temporal/) are definitions, not
evidence of a current pass.

**Target:** Verify scheduler teardown, concurrency and any durable archival
integration in the [roadmap](ROADMAP.md).

### Write, historical read, and cleanup: observed chains

This section is a source review, not evidence of executed tests or a deployed
temporal service. The storage and temporal APIs below are distinct providers;
there is no demonstrated automatic bridge between their representations.

1. **RocksDB entity history.** `TransactionManager::Transaction::putEntity`
   and `eraseEntity` serialize a `BaseEntity` or delete its live key, optionally
   call `HistoryManager::recordPut`/`recordDel`, then update the secondary
   index in the same `TransactionWrapper`
   ([transaction_manager.cpp](../transaction/transaction_manager.cpp), lines
   1205–1311). History is conditional on a borrowed manager injected through
   `setHistoryManager`; the inspected `src` tree contains no call to that
   setter, whereas the [history test fixture](../../tests/test_mvcc_history.cpp)
   explicitly injects it. A history, version-marker, live-write, or
   secondary-index staging failure calls the transaction rollback path before
   returning an error. Atomic publication still requires a successful commit;
   an `OK` staging result is not proof of commit or crash durability.
   [`history_manager.cpp`](../storage/history_manager.cpp), lines 174–218 and
   258–369, stores `hist:<base_key>\0<8-byte big-endian HLC>` and JSON
   `{v,base_key,ts,op,value,txn_id}` plus CRC; `value` is hex and `del` is an
   explicit operation. The HLC packs 44-bit physical milliseconds and a
   20-bit logical counter ([hlc.h](../../include/storage/hlc.h), lines 24–57).
   These are ordered event records, not stored `[start,end)` intervals.
   `readEntityAtTimestamp` reverse-seeks the latest record at or before the
   supplied HLC and returns the record including a delete; the Unix-ms helper
   uses the maximum logical component
   ([transaction_manager.cpp](../transaction/transaction_manager.cpp), lines
   2350–2415). Absence also covers missing manager, iterator failure or
   undecodable record. Writes prefix a nonempty tenant as
   `tenant:<tenant>:entity:<table>:<pk>`
   ([transaction_manager.h](../../include/transaction/transaction_manager.h),
   lines 441–455); these read helpers construct only
   `entity:<table>:<pk>`, with no tenant argument. Neither this path nor the
   in-memory tables supplies authorization. See
   [TEMP-B01](ROADMAP.md#temporal-write-read-contract-follow-ups).

2. **In-memory temporal write to as-of/range consumer.**
   [`SystemVersionedTable`](../../include/temporal/system_versioned_table.h),
   lines 299–310, owns a map from caller-supplied key to vectors of
   `VersionedDocument`, guarded per operation by its mutex; table name and
   `_history` name are metadata, not RocksDB keyspaces. Insert opens a version;
   update/upsert closes its `sys_time` at a strictly increasing millisecond
   timestamp and appends a merged JSON document; delete closes the open version
   ([system_versioned_table.cpp](system_versioned_table.cpp), lines 107–223,
   569–581). `Timestamp` is signed Unix milliseconds; `sys_time` and
   `valid_time` are half-open, and `kMaxTimestamp` means open/current
   ([temporal_types.h](../../include/temporal/temporal_types.h), lines 30–105).
   System-table creation initializes both intervals, but closing a version
   changes only system time. `nextSystemTimestamp` waits at most two
   milliseconds for a same-millisecond tick, permits at most 1 ms of clock
   regression, and throws on a larger regression or exhausted sentinel. There
   is no separate revision ID, and clock failures are exceptions rather than an
   error-code envelope. Merge/allocation is staged before the old interval is
   closed. `deleteRow` returns false if no current version exists.
   `getAsOf` returns the first containing interval;
   `getHistoryInRange` returns overlaps; `scan(kMaxTimestamp)` specially
   selects current rows
   ([system_versioned_table.cpp](system_versioned_table.cpp), lines 212–313).
   `TemporalQueryEngine::queryAsOf` scans a caller-supplied table;
   `queryFromTo` enumerates keys then separately reads each history, and
   `queryBetween` converts an inclusive upper millisecond to an exclusive one
   ([temporal_query_engine.cpp](temporal_query_engine.cpp), lines 37–103,
   260–272). Concurrent writes/purge can therefore yield a mixed range view.
   Geo `locationAtTime` directly calls `getAsOf`, then parses the requested
   geometry; missing row and invalid geometry both yield empty
   ([temporal_spatial_query.cpp](../geo/temporal_spatial_query.cpp), lines
   46–104). The migrator consumes caller-provided documents, creates this
   in-memory table at migration time, and its closed-history backfill stages an
   exact copied batch before replacing table state. Invalid/open-ended entries
   or overlap reject the entire batch
   ([temporal_migrator.cpp](temporal_migrator.cpp), lines 256–365;
   [system_versioned_table.cpp](system_versioned_table.cpp), lines 569–628).
   See [TEMP-B02](ROADMAP.md#temporal-write-read-contract-follow-ups).

3. **Derived reads and cleanup.** `TemporalIndex` is separately populated;
   `queryAsOfWithIndex` currently discards the index and always delegates to
   the authoritative table scan. This is correctness-safe for stale or partial
   index state, but provides no indexed-read performance path
   ([temporal_index.cpp](temporal_index.cpp), lines 41–122;
   [temporal_query_engine.cpp](temporal_query_engine.cpp), lines 359–399).
   `QueryCache` is keyed by table name and timestamp; invalidation is explicit,
   not coupled to writes or purge (same query source, lines 410–424, 467–480,
   769–795). Same-named table objects can therefore share cached results, and
   a stale cache entry can omit or resurrect revisions.
   Neither is a tenant identity. See
   [TEMP-B03](ROADMAP.md#temporal-write-read-contract-follow-ups).

   `RetentionManager` copies policy by table name, enumerates keys/history and
   then separately purges closed versions; the default table retention uses
   `sys_end < cutoff`, whereas manager time-based retention uses `<= cutoff`
   ([system_versioned_table.cpp](system_versioned_table.cpp), lines 503–515;
   [retention_manager.cpp](retention_manager.cpp), lines 334–355, 563–655).
   The manager's count policy sorts copied candidates but purges by vector
   order; archive entries and counts are recorded before the later purge,
   without a shared table/archive transaction. The archive is process memory,
   not a recovery source; concurrent changes can make the report/archive differ
   from removals. The manager's table-filtered archive compares `modified_by`
   or a tag substring, not an exact stored table identity (same source, lines
   157–168, 472–551). Multi-key queries and sequential multi-table snapshot
   scans also do not establish an atomic snapshot against cleanup
   ([snapshot_manager.cpp](snapshot_manager.cpp), lines 37–61). Full scans,
   copies, per-key locking and pairwise joins can grow with history or result
   size; no current measurement is asserted. See
   [TEMP-B04](ROADMAP.md#temporal-write-read-contract-follow-ups).

`BiTemporalTable` is another in-memory map: insertion rejects invalid ranges
and overlap with current valid-time rows for the same key;
its two-coordinate query requires containment in both intervals
([bi_temporal.cpp](bi_temporal.cpp), lines 71–91, 174–196). The separate
[`temporal_api_contract.h`](../../include/temporal/temporal_api_contract.h)
declares nanosecond-named limits and stronger snapshot/retention/PITR rules;
those declarations do not establish conformance of the runtime paths above.

| Contract | Behavior |
|---|---|
| Version and time semantics | `themisdb::temporal::Timestamp` is milliseconds since epoch; `TimeRange` is half-open `[start, end)`. |
| System-versioned records | `SystemVersionedTable` exposes current/as-of/history operations and historical-version purge methods. |
| Bitemporal records | `BiTemporalTable` exposes system-time and valid-time operations; current valid-time overlap is rejected on insertion. |
| Lifecycle | Snapshots are captured in process memory; retention operations can remove historical versions. |
| Events and conflicts | CDC and conflict behavior are exposed through separate APIs with operation-specific return/error semantics. |

## Verified caller boundary

- The RocksDB history path is opt-in: inspected production sources do not call
  `setHistoryManager` or call the `readEntityAt*`/`listEntityVersions` APIs.
  Their callers are currently tests, so successful staged history is defined
  by the storage/transaction code but is not evidence of a deployed API.
- `SystemVersionedTable` and `TemporalQueryEngine` are not wired into the
  inspected server/query production call graph. `TemporalMigrator` composes
  with the table and geo helpers call its direct reads, but there is no
  demonstrated AQL/HTTP temporal endpoint.
- `TemporalSnapshotManager` deep-copies per-table scans in process memory;
  multi-table scans are not a cross-table transaction. The distinct
  `transaction::SnapshotManager` persists a changefeed-sequence/tag timestamp
  in RocksDB, and tagged entity reads use that timestamp with
  `HistoryManager`, not a RocksDB point snapshot or the tag sequence. Neither
  snapshot form is a documented retention watermark.

## Failure Semantics

- Failure reporting differs by interface: methods return `bool`, optional values,
  collections, statistics, or throw exceptions as declared by each header.
- Do not assume one shared error-code system across runtime APIs.
- The distinct `themis::temporal` contract header is not the runtime's
  `themisdb::temporal` API; its declared rules must not be generalized to the
  implementation.

## Source and build boundaries

- Verified files:
  - src/temporal/temporal_query_engine.cpp
  - src/temporal/bi_temporal.cpp
  - src/temporal/system_versioned_table.cpp
  - src/temporal/temporal_index.cpp
  - src/temporal/interval_tree_index.cpp
  - src/temporal/snapshot_manager.cpp
  - src/temporal/retention_manager.cpp
  - src/temporal/temporal_conflict_resolver.cpp
  - src/temporal/temporal_cdc.cpp
  - src/temporal/temporal_compressor.cpp
- `cmake/ModularBuild.cmake` lists temporal implementation translation units in
  the repository's modular source sets. The module-specific test and benchmark
  registration behavior is defined in `tests/temporal/CMakeLists.txt` and
  `benchmarks/temporal/CMakeLists.txt`.
- CMake conditionally links a `themis_temporal` target in focused tests, but no
  target definition was found in the inspected CMake files. Do not rely on that
  optional target name without confirming the consuming build configuration.

## Module Dependencies

### Internal composition

- `TemporalTierManager` composes with the temporal module's
  `TemporalColdStore`/backend interfaces.
- Query helpers consume the module's table/index interfaces. The inspected
  sources do not substantiate a general SQL/AQL parser integration contract.
- Authorization, deployment configuration, persistence guarantees, and
  operational telemetry are owned by the consuming service unless an explicit
  integration provides them.