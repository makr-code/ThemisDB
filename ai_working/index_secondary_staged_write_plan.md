# Secondary-index staged-write conflict plan

## Selected roadmap item

`src/index/ROADMAP.md`: **P0: Make secondary-index batches observe staged writes and conflicts**.

## Bounded production change

- Track the final staged value/deletion for every write-batch and transaction key.
- Read staged relational preimages before committed storage.
- Check unique-index prefixes against committed state plus staged puts/deletes.
- Serialize secondary-index mutation spans through commit/rollback for one `RocksDBWrapper`, covering batch/transaction/mixed writers.
- Preserve rollback and checked-scan failure behavior.

## Acceptance tests

- Same-key put/put and put/delete remove stale index entries.
- Same-value regular, composite, sparse and partial unique writes reject in one
  batch and one transaction.
- Staged deletion allows value reuse in the same handle.
- A second batch or transaction cannot pass a unique check while the first
  conflicting handle remains uncommitted.

## Files

- `include/storage/rocksdb_wrapper.h`
- `src/storage/rocksdb_wrapper.cpp`
- `include/index/secondary_index.h`
- `src/index/secondary_index.cpp`
- one focused `tests/index/` source
- owning index ROADMAP/ARCHITECTURE/README/API docs

## Verification

Build the focused index test target, then run its registered CTest.
