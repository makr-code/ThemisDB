---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "MAI Code 2"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

# WAL-U1 Graph v1 bounded block

## Scope

Implement one production graph domain slice without changing the entity, vector,
geo, 2PC or Raft fail-closed behavior:

- exact `graph-v1` node/edge representation with optional complete batch identity;
- lazy, capability-owned `GraphIndexManager` writes inside `TransactionManager`
  RocksDB transactions;
- atomic graph data + adjacency + CDC outbox + canonical logical-WAL outbox
  staging on the primary;
- HTTP graph POST/DELETE use of that transaction path only when canonical WAL is
  required;
- HTTP/gRPC sender and receiver acceptance of `graph-v1`;
- receiver data/adjacency/marker/cursor/CDC application in one synchronous-WAL
  RocksDB transaction;
- exact replay, source epoch, batch and restart validation;
- no raw graph-key, PropertyGraph, vector, geo or 2PC bypass.

## Primary affected files

- `include/index/graph_index.h`, `src/index/graph_index.cpp`
- `include/storage/rocksdb_wrapper.h`, `src/storage/rocksdb_wrapper.cpp`
- `include/transaction/transaction_manager.h`, `src/transaction/transaction_manager.cpp`
- `src/sharding/wal_replica_apply.*`, `src/sharding/wal_applier.cpp`,
  `src/sharding/wal_shipper.cpp`
- `include/server/graph_api_handler.h`, `src/server/graph_api_handler.cpp`,
  `src/server/http_server.cpp`, `src/server/wal_api_handler.cpp`
- `tests/wal/test_wal_replica_apply.cpp`,
  `tests/wal/test_entity_wal_outbox.cpp`,
  `tests/transaction/test_transaction_finalization.cpp`
- graph, server, sharding and replication module docs plus root `ROADMAP.md`

## Acceptance criteria

1. Canonical mode no longer rejects the bounded GraphIndex edge POST/DELETE path,
   but direct graph batches, raw graph writes, PropertyGraph and ingestion paths
   without exact outbox ownership remain rejected.
2. A graph primary transaction rolls back all graph, index, CDC and WAL-outbox
   records on validation, staging or commit failure.
3. `graph-v1` supports exact node and edge upsert/delete identity; batch metadata
   is either wholly absent or complete, contiguous and common to one request.
4. Receiver replay accepts an exact source/epoch/LSN/type/data duplicate and
   rejects stale, conflicting or unsupported state without mutation.
5. Receiver startup fails on corrupt graph marker/cursor history and reopens to
   the same durable graph state.
6. HTTP and gRPC capabilities and parsers advertise and accept `graph-v1`; the
   sender requires that capability.
7. Vector/geo/2PC/Raft and property-graph paths remain fail-closed.
8. Focused CMake build and RocksDB CTests run from an isolated build tree on
   `F:` if the foreign root CMake gate remains unusable.

## Test scope

- Primary graph transaction: exact outbox match, rollback, savepoint, canonical
  coverage mismatch, node and edge mutation.
- Receiver: node/edge/index/CDC atomic apply, exact duplicate and conflicting
  duplicate, source epoch, malformed graph payload, whole-batch rollback,
  close/reopen recovery and retry.
- Transport: graph-v1 HTTP capability/apply and gRPC parse/apply.

## Stop boundary

PropertyGraph, graph auto-buffer, raw property graph keys, cross-sink ingestion
transactions, graph node HTTP CRUD and distributed graph traversal are outside
this block. They remain unsupported/fail-closed rather than receiving a shim.
