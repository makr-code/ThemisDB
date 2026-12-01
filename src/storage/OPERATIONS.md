---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-11-02"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "../../include/storage/wal_storage.h"
  - "../../include/storage/streaming_ingest_manager.h"
  - "wal_storage.cpp"
  - "streaming_ingest_manager.cpp"
  - "../replication/replication_manager.cpp"
Related_Milestone: "DOC-WEEKLY-2026-W45"
---

Exact model backend not verifiable from final document text alone.

# Storage Operations Guide

## Operational scope

This document covers the operator-visible actions required to keep the storage module healthy in production. It focuses on the lifecycle and operational behavior enforced by `storage_engine.cpp`, `mvcc_store.cpp`, `wal_storage.cpp`, `backup_manager.cpp`, `pitr_manager.cpp`, and the maintenance and diagnostics surfaces in the storage module.

## Core metrics and signals

Operators should pay attention to the following categories:

- WAL write and fsync health,
- MVCC snapshot and latest-version cache correctness,
- compaction and tier migration status,
- storage pressure and filesystem capacity,
- backup manifest and restore validation,
- integrity and audit signals from the security and audit layers.

### Concrete diagnostics and metrics

The storage error path emits diagnostics through the `storage.audit` logger with `code`, `incident`, `severity`, `op`, `resource`, `msg`, and `recovery` fields. In particular, `WAL_WRITE_FAILED`, `WAL_CORRUPTED`, `RECOVERY_INCOMPLETE`, `CHECKPOINT_FAILED`, `BACKUP_CORRUPTED`, `RESTORE_FAILED`, and `STORAGE_EXHAUSTED` require operator review. Recovery-fault events identify conditions such as `torn_wal_entry`, `checkpoint_invalid`, `recovery_timeout`, `wal_corruption`, and `recovery_retry_exhausted`.

The implemented Prometheus family for blob redundancy is:

- `themis_blob_redundancy_total_blobs`, `themis_blob_redundancy_healthy_blobs`,
  `themis_blob_redundancy_degraded_blobs`, and `themis_blob_redundancy_critical_blobs`
- `themis_blob_redundancy_logical_bytes`, `themis_blob_redundancy_physical_bytes`,
  `themis_blob_redundancy_storage_efficiency`, and
  `themis_blob_redundancy_repairs_total`

Alert on increasing critical/degraded blob counts or failed durability/recovery codes; correlate them with affected IDs and repair results. The source does not identify a single module-wide metric series for every WAL, MVCC, backup, and compaction path, so use the named error/audit diagnostics for those paths rather than assuming a metric exists.

## Daily operations

### Verify storage health

Check for explicit errors from the storage engine and recovery handlers. A healthy storage layer should not produce silent fallback warnings in production mode.

### Confirm WAL and write durability

Ensure the WAL path remains available and continues to flush successfully. Any failure in the write or fsync path is a direct durability issue and should be treated as production critical.
On POSIX, WAL segment activation also fsyncs the containing directory and its
ancestors before append can proceed; any directory open/fsync failure aborts
open or rotation. On Windows, `_commit` flushes the segment file, but this
implementation does not claim that the parent-directory entry is power-loss
durable: Microsoft documents no equivalent directory flush in the supported
Win32 path used here. Process-kill recovery tests do not establish that
stronger Windows power-loss guarantee.

If a frame write fails after writing a prefix, the active segment is truncated
back to its pre-append byte offset before another append can proceed. If that
rollback fails, the current WAL instance rejects subsequent appends; close and
reopen it to run recovery before retrying. Do not treat the failed write as
acknowledged.

For standalone `WALStorage`, inspect both the `open()` result and its optional
`RecoveryResult`. Strict mode is the default. `recovery_timeout` is configured
through `WALStorage::Config`; zero means unlimited and negative values are
rejected. A short final header is eligible for truncation only when its available bytes
match the recognized v1/v2 WAL magic prefix. A v2 record with a complete,
checksummed header whose declared frame extends beyond EOF is handled as a tail
only when no subsequent complete record is found; an incomplete record before
a later complete record is corruption and fails open. New writes use v2 frames:
recovery verifies the header CRC before
using key/value lengths, validates the payload CRC, and requires the independent
commit boundary. A valid v2 header followed by an incomplete final body or
commit boundary can be truncated after checking for a later complete record.
Existing v1 records remain readable and are not rewritten; after a full v1
header, lengths extending beyond EOF are ambiguous, so recovery fails closed
without changing the segment. Preserve that WAL and use the approved restore
procedure rather than retrying with destructive repair. V2 append-after-v1
does not rewrite old bytes, but a v1 binary cannot read v2 frames: rollback
after the first v2 append requires restoring the pre-upgrade WAL/data backup.
`SkipCorrupted` is an explicit
policy that quarantines the corrupt segment under `<wal_dir>/quarantine` and
can allow open to succeed with status `Corrupted`. It is not a default
recommendation: preserve the affected segment and follow the deployment's
approved incident procedure. Callback aborts and I/O errors fail open in either
mode. Do not infer the existence of a separate readiness or Prometheus metric
from `RecoveryResult`.

For replication startup, an invalid `WALEntry::deserialize` now aborts recovery
through the callback and fails startup; it is not a warning-and-skip path.

### Streaming batch admission and flush errors

`ingestBatch()` admits all events or none. BLOCK waits for room for the whole
batch and times out without enqueueing; DROP returns zero and drops the entire
batch when capacity is insufficient. A successful admission does not mean that
the whole flush has committed atomically: each RocksDB WriteBatch chunk is
atomic, and earlier chunks remain committed if a later chunk fails. The failed
chunk and remaining suffix are retried in order ahead of newer events; inspect
the error's `failed_offset` and `total`. This PUT retry behavior is idempotent.
After a WAL I/O error, check the database's health before retrying. The
regression test retries the retained suffix after closing and reopening
RocksDB; it does not establish that the same WAL writer can be reused
immediately or that the path is fsync/crash-safe.

### Review backup and PITR validation

A valid backup is only a valid backup when its manifest and payloads validate cleanly. Scheduled backups should therefore be checked not only for completion but also for structural and integrity correctness.

### Review maintenance actions

Compaction and tiering are maintenance surfaces that can affect latency and recovery time. Operators should review whether maintenance is completing within expected time windows and whether any fail-closed protections are triggering.

## Incident response flow

1. identify the failing layer: WAL, MVCC, recovery, tiering, or integrity,
2. confirm the explicit error and affected subsystem,
3. isolate write traffic if the issue impacts durability or recovery,
4. restore from a validated backup or snapshot if recovery cannot complete,
5. implement corrective action before re-enabling normal traffic.

## Readiness checks

Before release or after a storage change, verify:

- production fail-closed guards remain active,
- no default insecure storage implementations are deployed,
- backup and PITR logic remains manifest-validated,
- WAL durability tests continue to pass,
- compaction and tiering remain observable under load.

The source behavior above is not execution evidence. STO-01/STO-10 focused
test execution and the ≤5% WAL replay benchmark baseline are still pending.
STO-07 has a focused POSIX subprocess test source that kills a WAL worker after
acknowledged writes at rotation/checkpoint boundaries and checks replay, but it
has not been executed. Kills inside active syscalls, backup/restore and index
consistency, and the ≥50 PR/≥1,000 nightly artifact runs remain open.

## Escalation triggers

Escalate to the storage owner or release governance when:

- a backup or restore path has failed validation twice,
- a WAL failure prevents a safe restart,
- MVCC or latest-version correctness is in question,
- a config change affects the durable storage contract,
- compaction or tiering issues are coupled with data integrity risk.

## Operating principle

The storage module favors explicit, diagnosable failures over silent degradation. The operator's task is therefore not to guess whether the system is okay; it is to confirm that each critical subsystem remains validateable and recoverable.

## References

- [RUNBOOK.md](RUNBOOK.md)
- [ARCHITECTURE.md](ARCHITECTURE.md)
- `include/storage/storage_api_contract.h`
- `src/storage/storage_error_diagnostics.cpp`
- `src/storage/storage_recovery_fault_handler.cpp`
- `src/storage/blob_redundancy_manager.cpp`
