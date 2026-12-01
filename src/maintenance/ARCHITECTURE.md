# Architecture - Maintenance Module

---
Author: ThemisDB Contributors
Created: 2026-10-31
Last Updated: 2026-12-01
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
Source level: 1
SOT domain: module-behavior
Canonical references: include/maintenance/; src/maintenance/*.cpp; src/server/http_server.cpp
Related milestone: DOC-WEEKLY-2026-W49
---

Exact model backend not verifiable from final document text alone.

<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The maintenance module provides an orchestration layer for schedule definition, job execution, optional persistence/reload, and handler-driven task dispatch.

## Provider / consumer boundary

- **Provides:** [`DatabaseMaintenanceOrchestrator`](../../include/maintenance/database_maintenance_orchestrator.h)
  offers schedule CRUD, triggering and job/health reporting; the
  [server handler](../server/maintenance_api_handler.cpp) translates requests.
  [Production-path tests](../../tests/database/test_database_maintenance_orchestrator.cpp)
  are distinct from maintenance model fixtures.
- **Consumes:** a non-owning `TaskScheduler*`, optional storage/index/audit,
  optional distributed lock and registered handlers. The
  [HTTP server construction](../server/http_server.cpp) passes only its scheduler
  to the orchestrator and then registers compaction and conditional MVCC/replica
  handlers; that construction does not configure schedule persistence or direct
  index maintenance. The [main](../../cmake/CMakeLists.txt) and
  [modular](../../cmake/ModularBuild.cmake) lists gate orchestrator sources on
  `THEMIS_ENABLE_HTTP_SERVER`.
- **Contract:** the scheduler must outlive the orchestrator. Ad-hoc work is
  owned by joinable `std::jthread` records; scheduled callbacks acquire a
  shared admission gate before accessing orchestrator state. `stop()` closes
  both paths, requests cancellation, deregisters schedules, and drains workers
  and callbacks before returning. Cooperative stop targets 5 seconds, while a
  non-cooperative handler can extend the drain to preserve lifetime safety.
  Missing handlers skip, failed tasks do not roll back prior effects, and the
  optional lock has no fencing token
  ([interface](../../include/maintenance/i_distributed_lock.h)). HTTP route
  checks for maintenance scopes are separate from in-process calls
  ([server](../server/http_server.cpp)).
- **Target:** retain handler-owned operations rather than duplicating storage
  logic; prove lifecycle/drain safety, fencing and production-path performance
  under the [roadmap](ROADMAP.md), not from proxy benchmarks.

## Main Execution Planes

1. Schedule orchestration plane
- schedule lifecycle operations and run coordination
- job state tracking and execution sequencing

2. Persistence and recovery plane
- optional maintenance schedule storage and reload behavior
- valid entries are restored; malformed JSON entries are skipped and scan errors are surfaced by the store

3. Registry and setup plane
- creation of four disabled default schedules
- maintenance bootstrap and integration hooks

## Core Contracts

| Contract | Behavior |
|---|---|
| schedule contract | deterministic create/update/delete/list and run behavior |
| execution contract | per-schedule in-flight guard, optional lock/quota/window checks, tracking, and error propagation |
| persistence contract | write-through schedule mutations and partial reload of valid records |
| registry contract | deterministic default setup registration behavior |

## Failure Semantics

- invalid schedule input and failed writes return errors; malformed stored JSON is skipped, while a failed prefix scan is logged and startup can continue.
- a missing delegated handler yields a task-level skip (`SKIPPED_NO_HANDLER`), not a schedule-creation rejection.
- a failure from an available handler or missing direct index dependency marks the task failed; prior task side effects are not rolled back.

## Module Dependencies

### Direct Upstream Dependencies (this module uses)
| Module | Interface / File | Purpose |
|--------|-----------------|---------|
| scheduler | `include/scheduler/task_scheduler.h` | Registers and removes recurring cron tasks |
| index maintenance | `include/storage/index_maintenance.h` | Handles selected index task tokens through `IndexMaintenanceManager::triggerMaintenanceCheck()` |
| storage | `include/themis/base/interfaces/storage_interface.h` | Schedule-store persistence through `IStorageEngine` |
| observability | `include/observability/metrics_collector.h`, `include/utils/audit_logger.h` | Emits metrics and optional maintenance audit events |

### Direct Downstream Consumers (modules that use this module)
| Module | Via | Notes |
|--------|-----|-------|
| server | `include/server/maintenance_api_handler.h`, `include/maintenance/database_maintenance_orchestrator.h` | Translates HTTP requests to orchestrator calls; route authorization is owned by the HTTP server |

## Integration Points

### Critical Integration: DatabaseMaintenanceOrchestrator ↔ Server API Handler
**Files:** `include/maintenance/database_maintenance_orchestrator.h`, `include/server/maintenance_api_handler.h` ↔ `src/server/`
**Contract:** `MaintenanceApiHandler` translates HTTP requests into orchestrator calls; the orchestrator owns the in-memory schedule state and dispatches task work. The handler does not own schedule state. Authorization is enforced by HTTP route registration, not by the handler or orchestrator.
**Execution:** Scheduled callbacks call `executeSchedule`; `triggerNow` starts
an orchestrator-owned cancellable worker. Stop drains both execution paths
before destruction. Orchestrator state access is guarded by its mutexes; this
is not a separate serialized dispatch queue.
**Failure Mode:** A missing delegated task handler produces `SKIPPED_NO_HANDLER` at task level. Direct index tasks fail when `IndexMaintenanceManager` is unavailable. Neither condition rejects schedule creation solely because the capability is absent.

### Task dispatch ↔ owning module
**Contract:** `INDEX_REBUILD`, `INDEX_REORGANIZE`, `STATISTICS_UPDATE`, `ORPHAN_CLEANUP`, `FRAGMENTATION_MONITORING`, `VECTOR_REINDEX`, and `CONSISTENCY_CHECK` are handled directly using `IndexMaintenanceManager` (the first four and vector re-index trigger `triggerMaintenanceCheck`; the latter two report active index-job counts). Other task types, including `STORAGE_COMPACTION` and `MVCC_CLEANUP`, require a registered `IMaintenanceTaskHandler`.
**Boundary:** `StorageCompactionHandler` calls `CompactionManager::compactAll()` and `MvccCleanupHandler` calls `MVCCStore::gcAllBefore()`. These are optional handler implementations, not direct storage/transaction calls in `DatabaseMaintenanceOrchestrator`.
**Failure Mode:** Missing handlers create a task-level skip; delegated errors and unavailable direct index dependencies are reported as task failures. A later task failure does not roll back earlier side effects.

## Domain effects at the storage boundary (source inspection 2026-11-30)

The [HTTP API](../server/maintenance_api_handler.cpp) accepts a schedule and
returns an accepted job for an asynchronous run; it does not return proof of
any storage effect. The [server composition](../server/http_server.cpp)
constructs the orchestrator with only its scheduler, starts it, then registers
compaction and, when available, MVCC and replica handlers. The
[registry](maintenance_registry.cpp) describes disabled default schedules; its
monthly backup-verification task is not itself a handler. The server wiring
shown does not call that setup or register a backup-verification handler.
Other hosts can register callbacks; fixture callbacks are not evidence of
production wiring. The orchestrator sources are gated by
`THEMIS_ENABLE_HTTP_SERVER` in the [main](../../cmake/CMakeLists.txt) and
[modular](../../cmake/ModularBuild.cmake) build lists; only the inspected
modular list explicitly includes `maintenance_registry.cpp`.

The handler interface passes only `job_id` and task type, not tenant, key
range, table, index, cutoff, snapshot or backup identity
([interface](../../include/maintenance/i_maintenance_task_handler.h)).
Schedule tenant policy is not operation-level tenant isolation. Handler
objects own shared references to their providers; the orchestrator copies the
registered shared handler before executing it. No universal provider or
result abstraction is needed to preserve these direct boundaries.

### Compaction: registered handler to RocksDB

`STORAGE_COMPACTION` → [StorageCompactionHandler](../../include/maintenance/maintenance_task_handler_impls.h)
→ [CompactionManager::compactAll](../storage/compaction_manager.cpp) →
[RocksDBWrapper::compactRange](../storage/rocksdb_wrapper.cpp) →
RocksDB `CompactRange`. The handler ignores job and task parameters; the
manager holds the shared DB and tests whether it is open. It passes empty
start/end strings intending a whole-keyspace compaction, but the wrapper passes
two **non-null empty slices**, not unbounded null endpoints, and discards the
RocksDB status. Thus neither whole-range coverage nor a successful physical
compaction is established by its `OkVoid()` and success text. The call has no
tenant/table selector and uses the wrapper's default-column-family overload.
The call is synchronous; repeated or concurrent schedules may contend with
foreground I/O, but no measured regression is claimed. [MTN-EFFECT-1](ROADMAP.md#domain-effect-acceptance) tracks the consumer-specific correction.

### MVCC cleanup: registered handler to version keys

When the server creates an [MVCCStore with a snapshot-pin registry](../server/http_server.cpp),
it shares that store with `MvccCleanupHandler`. The handler rejects a negative
watermark, computes `HLCTimestamp::from(max(now_ms - watermark_ms, 0), 0)`
(default 24 hours), then calls
[`gcAllBefore`](../storage/mvcc_store.cpp). MVCC keys are
`base_key || 0x00 || big-endian 8-byte HLC`; the global scan infers version
keys by suffix, materializes and sorts base keys, then scans each prefix.
There is no tenant/key-range argument. For each key, GC keeps at least one
latest version and versions visible at registered pinned HLCs while holding
the pin GC guard; this is an HLC visibility pin, not a RocksDB snapshot
sequence or checkpoint/backup identity. The normal server attaches the
registry; another host must wire it.

The `gcVersionsBefore` path ignores scan completion and individual `del`
results while incrementing its count for selected victims. The returned
`"removed N"` string therefore counts attempted victims, not verified durable
deletions; partial work may have occurred. Full scan, materialization, repeated
prefix scans and deletes are source-based resource-contention risks, not
measured costs. Cancellation is checked between tasks, not inside this call;
retry recomputes the wall-clock cutoff. [MTN-EFFECT-2](ROADMAP.md#domain-effect-acceptance)
tracks the maintenance consumer's checked outcome and bounded operation.

### Index tokens: direct consumer of policy check, not an index handler

An alternate host may inject `IndexMaintenanceManager`; the shown HTTP server
does not. The [orchestrator switch](database_maintenance_orchestrator.cpp)
maps rebuild, reorganize, statistics update, orphan cleanup and vector reindex
to the same `triggerMaintenanceCheck()`; fragmentation and consistency tokens
only report the active-job count. The
[provider](../storage/index_maintenance.cpp) returns success after notifying a
running worker, with no index identity or operation job ID. Its worker uses a
predicate wait for `!running_`, so a notification while still running does not
by itself satisfy the predicate; a policy interval may elapse before checking.
Its discovery currently names `primary` and `secondary`, not a per-request
index catalog. None of these acknowledgements proves the named operation or a
consistent index publication; the index provider owns its separate rebuild and
recovery backlog. [MTN-EFFECT-3](ROADMAP.md#domain-effect-acceptance) concerns
only the maintenance consumer's honest request/outcome contract.

### Publication, backup identity and recovery evidence

Each handler's `Result<std::string>` becomes a temporary sub-job summary;
the [execution loop](database_maintenance_orchestrator.cpp) does not copy
that summary or per-task results into the retained parent job. The parent
records aggregate state and last error; diagnostic events are bounded in
memory. A skip is not treated as a failed sub-job in the aggregate loop.
Optional [`MaintenanceScheduleStore`](maintenance_schedule_store.cpp) stores
schedule JSON under `maint_sched::` keys, not task execution checkpoints or
durable evidence of completed effects. Restart, cancellation or later task
failure cannot establish or undo a prior partial effect.

`BACKUP_VERIFICATION` is delegated and, without a host callback, skipped. The
separate [`BackupManager::verifyBackup(backup_dir)`](../../include/storage/backup_manager.h)
requires a backup directory; its [implementation](../storage/backup_manager.cpp)
checks manifest readability, a nonempty full-backup checkpoint directory and,
when configured, RAID shard presence; a missing WAL directory only warns.
This is not a restore or comprehensive data-integrity proof. Its
`createSnapshot` returns a snapshot directory identity. Neither is supplied
by the maintenance handler interface or linked
to a job in this server composition. A schedule, HLC pin, RocksDB checkpoint
and backup directory are distinct identities; no scheduled completion proves
backup integrity or recoverability. [MTN-EFFECT-4](ROADMAP.md#domain-effect-acceptance)
is a proposed consumer contract, not an implemented backup path.

- Verified files:
  - src/maintenance/database_maintenance_orchestrator.cpp
  - src/maintenance/maintenance_schedule_store.cpp
  - src/maintenance/maintenance_registry.cpp
- Verified architecture claims:
  - explicit orchestration, persistence, and registry planes
  - deterministic failure boundaries for schedule and handler paths
  - module-local ownership of maintenance orchestration behavior