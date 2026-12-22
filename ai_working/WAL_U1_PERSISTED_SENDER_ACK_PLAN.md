# WAL-U1 persisted sender ACK cursor plan

## Affected files

- `include/sharding/wal_manager.h`, `src/sharding/wal_manager.cpp`
- `include/sharding/wal_shipper.h`, `src/sharding/wal_shipper.cpp`
- internal WAL shipping-state helper under `src/sharding/`
- focused `tests/wal/test_wal_manager.cpp`
- production startup diagnostics in `src/main_server.cpp`
- scoped sharding/replication roadmap and architecture notes

## Acceptance criteria

- Recover one exact ACK cursor per `(primary_id, replica_id)` from a versioned
  JSON record below the owning WAL directory.
- Use an unambiguous identity-derived file key and verify the record's full
  identity before use.
- Publish each record with a same-directory durable temporary file followed by
  atomic replace; treat corruption, mismatch, read failure and write failure as
  explicit unhealthy states.
- Never update `ReplicaInfo::last_confirmed_lsn` or success statistics before
  durable state publication.
- Preserve each batch cursor before shipping the next batch; retain state on
  replica removal and restart.
- Reject empty identities and duplicate replica registration.
- Add real-filesystem close/reopen, corruption, identity mismatch and write
  failure coverage without simulated production transport.

## Verification scope

- Focused WAL manager test target.
- Focused CTest invocation from the required F-drive build only.
- Targeted server build from the required F-drive build only.
