---
Author: "ThemisDB Team"
Created: "2026-12-13"
Last Updated: "2026-12-15"
Status: active
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Storage/RocksDB Error Boundary E2E Plan

## Scope and affected files

- Typed read outcomes and RocksDB status classification:
  `include/storage/rocksdb_wrapper.h`,
  `src/storage/rocksdb_wrapper.cpp`.
- Consumer propagation through StorageEngine, MVCC, history/conflict and
  transaction boundaries:
  `include/storage/storage_engine.h`,
  `src/storage/storage_engine.cpp`,
  `include/storage/mvcc_store.h`,
  `src/storage/mvcc_store.cpp`,
  `include/storage/history_manager.h`,
  `src/storage/history_manager.cpp`,
  affected transaction/query/server/API sources and headers.
- Lifecycle/quiescence and scoped-vector lease enforcement:
  the wrapper header/source plus the existing vector manager/lease consumers.
- Synchronized contracts and roadmap status:
  `src/storage/ARCHITECTURE.md`, `src/storage/API.md`,
  `src/storage/ROADMAP.md`, and only directly affected module roadmaps.
- Focused real-RocksDB, fault, lifecycle, consumer-E2E and concurrency tests in
  the existing storage/transaction/query/server/network CMake test ownership.

## Acceptance criteria

1. A successful read contains a value; `NotFound` is represented by an empty
   optional; closed/closing, I/O, corruption and invalid-state outcomes remain
   distinguishable errors.
2. Single and async MultiGet return exactly one result per input key, including
   duplicate keys, with independent Found/NotFound/Error status and no silent
   partial success.
3. `StorageEngine`, `MVCCStore`, `HistoryManager`, `ConflictManager`,
   transaction, query, RPC/wire and HTTP consumers preserve the same contract;
   backend errors cannot become 404 or an empty successful collection.
4. `close()` is a documented quiescence barrier. `open()`, `close()` and
   restore are serialized; close while active reads, writes or transactions is
   drained, and closing/open failures reject new work.
5. Restore/backup cannot report success while scoped-vector leases are active.
   Generic mutations remain fenced from leased scoped namespaces.
6. No wrapper hierarchy, universal service registry, legacy shim, stub, mock,
   simulation path or compatibility fallback is added.

## Test scope

- Real RocksDB: found, missing, mixed, duplicate, empty and large batches;
  single and async MultiGet.
- Fault/lifecycle: injected I/O/corruption where supported, closed DB, close
  during reads, open/close races, async MultiGet error, restore with active
  scoped-vector lease.
- Consumer E2E: MVCC/history/conflict/transaction, query, RPC/wire and HTTP,
  including false-404 and partial-result assertions.
- Restart/reopen and concurrency: close vs get/multiGet/WriteBatch, restore vs
  active operations and scoped leases.
- Windows focused CMake/CTest build; TSAN and focused fault injection only when
  supported by the selected toolchain/build profile.
- Documentation metadata/lint and internal-link validation for changed docs.

## Executed evidence

- 24/24 real-RocksDB typed-read/lifecycle tests passed on Windows/MSVC in the
  isolated F:-drive build, including external `wal_dir`/`db_paths` checkpoint
  and backup restore. The snapshot fallback copies live file storage data
  consistently and restores through staged validation and rollback.

## Worktree safety

Implementation is isolated in
`C:\Projects\ThemisDB-worktrees\storage-rocksdb-error-e2e` on `develop`.
`C:\Projects\ThemisDB`, `C:\Projects\ThemisDB-worktrees\devdb-vector-e2e`, and
`C:\Projects\ThemisDB-worktrees\wiring-audit` were inspected read-only. Their
changes are not merged, copied, committed, or modified here.
