# PITR Complete, Isolated and Reversible Plan

## Scope

- Make `PITRManager` stage every reverse entity mutation, secondary-index
  repair, OCC update and history cleanup in one durable RocksDB transaction.
- Require identity-complete, contiguous changefeed history and real
  before-images. Reject redacted, mismatched, malformed, or incomplete
  history before commit.
- Fence ordinary wrapper operations and changefeed appends during restore.
- Create a real, reopenable RocksDB checkpoint for requested auto-backup.
- Remove partial-replay and direct per-event write paths.

## Files

- `include/storage/pitr_manager.h`
- `src/storage/pitr_manager.cpp`
- `include/storage/rocksdb_wrapper.h`
- `include/cdc/changefeed.h`
- Focused PITR tests and CMake registration
- Storage architecture/roadmap and root roadmap evidence

## Acceptance

1. Reverse PUT uses the validated before-image; reverse DELETE cannot fall back.
2. A late validation/staging failure leaves primary, index, OCC and history
   byte-equivalent to the pre-restore state.
3. Missing/invalid before-images, identities, sequence ranges or event state
   fail closed.
4. Overlapping restores and normal wrapper/changefeed mutation are rejected or
   excluded by ownership fences.
5. Real close/reopen sees either the complete restored transaction or none.
6. Auto-backup is a real checkpoint that independently reopens.

## Verification

- Focused PITR target build.
- Focused in-process failure, concurrency and reopen CTests.
- Process crash CTest at an uncommitted boundary and a committed acknowledgement
  boundary.
