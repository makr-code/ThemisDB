# WAL-U1 source-bound receiver apply plan

## Affected files

- `include/sharding/wal_applier.h`
- `src/sharding/wal_applier.cpp`
- `src/sharding/wal_replica_apply.h`
- `src/server/wal_api_handler.cpp`
- `src/main_server.cpp`
- `tests/wal/test_wal_replica_apply.cpp`
- `tests/wal/test_wal_http_transport.cpp`
- replication/sharding architecture and roadmap notes

## Contract

- Require HTTP `primary_id` to be a non-empty JSON string before decoding or
  applying entries; return 400 with no storage or applier mutation otherwise.
- Preserve generic `WALApplier` callers while adding a separate source-aware
  handler/batch API. HTTP must use only that path and bind the applier instance
  permanently to the first recovered or accepted source.
- Replace the unversioned `replica_applied/<lsn>` marker. Store a versioned
  source-bound marker containing source, LSN, type and data, plus a versioned
  singleton source cursor, in the same synchronous-WAL RocksDB transaction as
  the user mutation. Encode source bytes safely in marker keys and reserve the
  receiver namespace; reject legacy marker state instead of migrating it.
- Recover and validate marker/cursor/source state at server startup. Empty state
  is `0/0` with no source; corrupt, ambiguous, multi-source, incomplete, scan
  error and legacy state fail startup.

## Acceptance and verification

- Real RocksDB coverage for two sources at one LSN, exact/conflicting duplicate
  identity, restart with next-LSN apply, corrupt recovery, legacy rejection and
  closed storage.
- Direct HTTP handler coverage for valid compressed identity transport and
  missing, empty or wrong-type `primary_id` with no mutation.
- Build focused WAL test targets and `themis_server` in
  `F:\CopilotSessionBuilds\ThemisDB\wal-u1-worktree\build`; run the real test
  executables/CTest registrations and report exact commands and outcomes.
- Documentation must retain the evidence boundary: this hardens receiver apply
  and restart state, not a full entity/index/network end-to-end topology.
