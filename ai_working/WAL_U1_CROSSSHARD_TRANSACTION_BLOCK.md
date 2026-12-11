---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# WAL-U1 CrossShard Transaction Block

## Objective

Add one bounded production wiring slice for the non-2PC CrossShard
`TransactionWAL` facade. Canonical 2PC remains owned by the existing
`COORDINATOR_2PC` stream. RocksDB internal WAL, replication, and quorum
semantics remain outside this block.

## Current Status

- Implemented: `TransactionWAL::readEntries()` now propagates owner-health,
  replay, and payload decoding exceptions instead of returning empty history.
- Implemented: a real-file shared-owner poison regression is registered in
  `tests/sharding/test_wal_type_domains.cpp`.
- Verified: the changed `transaction_wal.cpp` and test source compile
  successfully through the existing `windows-debug-isolated` compile database.
- Verified: both focused targets linked and CTest passed 2/2 on 2026-12-11:
  `ShardingWALTypeDomainsFocusedTests` in 3.98 seconds and
  `ShardingTransactionWALFocusedTests` in 0.33 seconds.
- Implemented: `CrossShardTransactionConfig::shared_transaction_wal_stream_id`
  wires non-2PC lifecycle records to a separate `themis.transaction/v1` stream.
- Implemented: `composeCrossShardWAL()` validates provider prerequisites,
  stream codecs/shards, synchronous owner policy and strict owner recovery
  without constructing coordinator, Raft, fencing, RPC or `/dtxn` providers.
- Implemented: `composeCrossShardWAL()` overload obtains a
  `RaftTwoPhaseCommitDecisionStore` from an existing `RaftShardManager` and
  `RaftSnapshotManager` without initializing or starting Raft.
- Verified: `CrossShardTransactionFocusedTests` passed 47/47 in 8.23 seconds,
  including two-stream close/reopen and missing transaction binding.
- Open: replica-wide owner construction/startup, consensus/fencing/endpoint
  provider composition, `/dtxn` migration, RocksDB/quorum boundaries.
- Blocked: source trace found no production `WALManagerSharedOwner::open()` /
  CrossShard startup call. `main_server.cpp` only creates dedicated
  `wal_replica` plus the legacy DistributedTransactionCoordinator; HTTP `/dtxn`
  is concrete-bound to that separate coordinator and cannot switch safely.
  No production Raft decision-store, fencing provider, trusted endpoint resolver,
  participant apply transport, or CrossShard HTTP admission provider is wired.
- Resolved: `plugins/saga/plugin.json.in` is tracked and present; the earlier
  CMake failure was transient and is not a repository file gap.

## Next Safe Provider-Composition Block

- Add a replica-owned shared WAL owner only after all provider prerequisites
  are available from startup configuration or an existing `RaftShardManager`.
- Compose exactly one physical owner with coordinator and transaction streams;
  bind each stream to the stable local shard/coordinator identity.
- Require and reuse a real quorum decision store, not a local-only substitute.
- Require a fencing-token issuer/provider and a trusted peer endpoint/mTLS
  resolver; missing values fail startup before RPC admission.
- Keep `/dtxn` on the existing coordinator unless a separately approved API
  migration defines CrossShard result semantics and quiescence.
- Add strict startup/restart tests for owner recovery, owner poison, missing
  providers, old WAL rejection, Raft decision authority and DB-apply receipts.
- Not started: explicit shared TransactionWAL wiring in the CrossShard
  facade. Production startup composition remains outside this partial block.

## Acceptance

- `CrossShardTransactionConfig` accepts an explicit shared transaction-stream
  identity for caller-owned shared WAL mode.
- With shared owner + transaction stream configured and
  `enable_persistence=true`, CrossShard creates `TransactionWAL` only in
  shared mode and never creates `data_dir/wal`.
- Snapshot storage remains at `data_dir/snapshots`; no dedicated
  transaction WAL directory is created.
- Missing/invalid shared transaction binding fails construction or
  initialization; it must not silently downgrade to volatile persistence.
- `TransactionWAL::readEntries()` propagates owner poison, recovery, and
  decoding failures instead of returning an empty vector.
- Real-file tests verify shared facade close/reopen, inter-stream LSN gaps,
  strict binding, and fail-closed reads after owner poison.

## Files

- `include/sharding/cross_shard_transaction.h`
- `src/sharding/cross_shard_transaction.cpp`
- `src/sharding/transaction_wal.cpp`
- `tests/test_cross_shard_transaction_focused.cpp`
- `tests/sharding/test_wal_type_domains.cpp`
- `src/sharding/API.md`
- `src/sharding/ARCHITECTURE.md`
- `src/sharding/ROADMAP.md`
- `ROADMAP.md`
