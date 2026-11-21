---
Author: "ThemisDB Contributors"
Created: "2026-10-19"
Last Updated: "2026-11-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: api-contract
Canonical references: `include/storage/storage_engine.h`, `include/storage/mvcc_store.h`, `include/storage/wal_storage.h`, `src/storage/storage_engine.cpp`, `src/storage/wal_storage.cpp`
Related issues: #7093, #7167

# Storage API contract

## Public surfaces

- `StorageEngine` implements `IStorageEngine` operations including `open`, `put`, `get`, `del`, and callback-based scans. The operations use `Result` return values.
- `MVCCStore` writes timestamped versions, offers transaction-aware history writes, and exposes snapshot/version-read operations. Its constructor takes an already-open `RocksDBWrapper`; a null clock causes an internal HLC to be created.
- `WALStorage::open()` returns a result containing the WAL instance. Append, checkpoint, and flush operations also return `Result`; recovery is supplied through a callback. Optional `RecoveryResult` output reports lifecycle status, last valid LSN, replayed entries/bytes, total bytes/segments, truncated bytes, elapsed time, and failure detail on both success and failure. The process-wide `MetricsCollector` receives `storage_wal_recovery_entries_total`, `storage_wal_recovery_bytes_total`, and terminal `storage_wal_recovery_attempts_total{status}` / `storage_wal_recovery_duration_ms{status}` metrics; an optional synchronous `RecoveryProgressCallback` also receives per-record snapshots for caller-side metrics. Non-complete recovery outcomes are sent to the existing `storage.audit` diagnostic channel. The callback must be fast and must not throw. `Config::recovery_timeout_seconds` sets one deadline across all segments; `0` disables the timeout. Blocking file I/O and callbacks cannot be interrupted; an overrun is reported at the next recovery check. This added `Config` field changes the public structure layout; binary consumers must rebuild.

## Contract details callers must preserve

- Inspect and propagate `Result` errors instead of treating failed reads, writes, or replay as success.
- A WAL delete is represented as a delete/tombstone entry. `WALStorage::Config::fsync_on_write` defaults to true but is configurable.
- Snapshot reads are timestamp-relative; do not substitute a latest-value read when the caller supplied a snapshot timestamp.
- The `StorageEngine` constructor’s dependency requirements and production-mode behavior are implemented in `src/storage/storage_engine.cpp`; use the header and implementation rather than assuming optional dependencies are interchangeable.

## Known recovery limitation

The current WAL frame CRC includes the header, but recovery evaluates it only
after declared key/value lengths fit within the remaining segment. In a real
fixture with 12 fsynced, acknowledged PUTs, flipping the low bit in any of the
64 individual bit flips across the eight length bytes of the final frame:
61 caused `TruncatedTail`, replayed only 11 entries, and truncated the newest
segment from 117 to 78 bytes; three smaller length values failed CRC validation
without mutation. Thus many damaged length fields in the newest segment are
currently indistinguishable from an incomplete append for this recovery path;
do not treat tail truncation as fail-closed corruption handling. The report
`wal-tail-length-all-bits.json` records per-bit outcomes. A versioned
frame/commit-boundary design and explicit migration/rollback policy are
required before this gap can be closed.

Separately, the current frame fixture has been tested with all eight bit
positions flipped individually at each non-length header, payload, and CRC
byte: 2,832 mutations across all 12 frames were rejected twice without WAL
mutation. This does not mitigate the length-field gap above; its report is
`wal-all-protected-bits.json`.

## Failure and validation

Test dependency validation with `tests/storage/test_storage_engine_di.cpp` and `tests/storage/test_storage_engine_prod.cpp`. For MVCC, WAL replay, and checkpoint changes, add or run the closest test registered in `tests/storage/CMakeLists.txt`.

See `IMPLEMENTATION.md` for change boundaries and `MODULE_GUIDE.md` for maintainer steps.
