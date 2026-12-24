# CDC Consumer-Group Ownership and Durability Plan

Scope: `include/cdc/consumer_group.h`, `src/cdc/consumer_group.cpp`,
the minimum required CDC WebSocket group call-site migration, focused CDC
tests/build registration, `src/cdc/ROADMAP.md`, and restoration of the
repository's `tests/test_adapter_sync.cpp` registration requested for this
work.

Acceptance:
- Partition progress is persisted independently and is monotonic within one
  assignment generation.
- One durable consumer identity owns a partition for a generation; a
  colliding/non-owner consumer cannot fetch or acknowledge its events.
- ACK accepts only an actually delivered in-flight sequence; duplicate,
  backward, unowned, and out-of-range ACKs fail.
- Offset/config writes use synchronous RocksDB WAL persistence; in-memory
  ownership/progress changes occur only after successful writes.
- Repartitioning creates a new generation and restarts safely without skipping
  events acknowledged only in an obsolete assignment.
- Missing/deleted groups fail closed.
- Real RocksDB tests cover injected sync failure and process-style manager/DB
  reopen with retained partition owner/progress.
- Existing WebSocket authentication remains unchanged; only group offset and
  delivery/ACK calls migrate to the strict manager API.

Execution:
1. Replace the shared group cursor with generation/partition ownership and
   offset records, and migrate all production/test call sites.
2. Make WebSocket subscription resume and ACK persist through the
   partition-aware manager without changing its auth/collection gates.
3. Add deterministic RocksDB fault/restart/rebalance tests and restore the
   adapter-sync focused test source/CMake contract.
4. Use the scoped changed-scope plan, build exact CDC targets under
   `F:\CopilotSessionBuilds\ThemisDB`, run focused CTests, and record only
   executed evidence in the CDC roadmap.

No compatibility alias or production fault simulation will be introduced.
