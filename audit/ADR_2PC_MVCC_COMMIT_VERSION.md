---
Author: "ThemisDB Contributors"
Created: "2026-12-07"
Last Updated: "2026-12-07"
Status: confirmed
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: true
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# ADR: 2PC-to-MVCC Commit-Version Contract

## Status and scope

**Status: confirmed; production contract ratified.** The additive MVCC-v2
primitive and primary-version 2PC batch slice are partial implementation
evidence, not by themselves completion of production readiness. Ratification
of this contract authorizes implementation and integration work for the
Participant-to-Raft-to-MVCC apply bridge and timestamp-bounded reads only after
all required implementation, migration, and validation gates below pass.

The scope is the contract required to apply an authoritative 2PC COMMIT
timestamp through Raft to primary MVCC versions and secondary-index mutations.
It does not select production server composition, per-shard database ownership,
the canonical PREPARE operation schema, or the complete RAID/Raft recovery
protocol. Those remain independent gates.

## Context

The current 2PC path carries a positive `commit_timestamp_ns` through the
coordinator decision, gRPC COMMIT, participant WAL intent and callback. The
`themisdb.db.2pc-batch.v1` state-machine command persists that timestamp in a
receipt and now also stages an identity-bearing primary MVCC-v2 version or
tombstone in the same transaction as the current entity/index projection,
receipt, and watermark. It does not provide versioned secondary-index history,
timestamp-bounded reads, or Participant COMMIT wiring.

`HLCTimestamp` stores physical milliseconds in the upper 44 bits and a logical
counter in the lower 20 bits. The numeric nanosecond remainder within one
millisecond fits in that logical field, but does not identify its source.
Independent local HLCs and Raft-derived counters can produce the same packed
value. `MVCCStore::putWithTimestamp()` advances the local clock but writes
directly through `RocksDBWrapper`, outside a caller transaction.
`putInTxn()` and `delInTxn()` allocate local timestamps; there is no verified
transactional explicit-timestamp path that stages primary versions and
secondary indexes together. A timestamp collision can therefore overwrite the
same version key, and the current snapshot contract has no way to detect
whether primary data and indexes represent the same commit.

## Proposed contract

1. Keep the signed positive nanosecond value as the authoritative 2PC commit
   time. Convert it exactly to the current HLC numeric layout:
   `physical_ms = commit_timestamp_ns / 1,000,000` and
   `logical = commit_timestamp_ns % 1,000,000`. Reject zero, negative values,
   arithmetic overflow, and any value outside the HLC physical range. This
   conversion preserves the integer timestamp; it does not by itself establish
   uniqueness or source identity.
2. Introduce a versioned MVCC key representation that stores both the packed
   HLC and a canonical, non-empty version identity. A 2PC version identity is
   `(coordinator_id, transaction_id)` and is identical on every participant.
   Local/Raft writes must also supply a stable identity from their durable
   write authority (for example, database generation plus a durable sequence,
   or Raft group plus committed index); callers must not invent a fresh
   identity on retry. If no stable identity can be supplied, the write fails
   closed. Encode fields unambiguously and order keys first by HLC, then by
   identity.
3. Treat the same logical key and HLC with a different version identity as a
   conflict, not as last-writer-wins. Detect and reject it within the same
   transaction that stages the write, serializing concurrent writers for that
   logical key and HLC; preserve the existing record. Repeating the same
   identity is idempotent only when the canonical operation payload matches;
   a different payload is a hard conflict. This prevents a timestamp collision
   from silently replacing a committed version. The decision does not claim
   that a timestamp provider is globally unique.
4. Advance the local HLC from the received exact timestamp before staging.
   Clock advancement is monotonic process state and is not rolled back if the
   storage transaction aborts; version rows and indexes are visible only if
   their shared RocksDB transaction commits. A failure after durable COMMIT
   remains in-doubt and must not be rewritten as ABORT.
5. Apply the primary version/tombstone, corresponding versioned secondary
   index membership changes, durable transaction receipt and Raft DB watermark
   in one synchronous-WAL RocksDB transaction. Index history uses the exact
   same HLC and version identity as its primary mutation. Replay of a matching
   receipt is a no-op on data and indexes while advancing only the permitted
   Raft watermark. Any identity, timestamp, payload, index or watermark
   mismatch fails closed.
6. Define a timestamp-bounded read over one RocksDB snapshot: select the
   latest non-conflicting version with HLC `<=` the requested boundary, and
   evaluate primary data and secondary indexes against that same storage
   snapshot and boundary. A snapshot must never combine a primary value from
   one commit boundary with index state from another. Retention/GC must honor
   active snapshot pins.

## Required history-completeness and cutover contract

The current primary-version batch path does not establish a complete history.
Ordinary Raft entity PUT/DELETE commands still update only the current
entity/index projection, and a pre-existing database may have no MVCC-v2
versions. Consequently, the presence of some primary v2 records, a DB
watermark, or an index scan is not proof that a timestamp-bounded result is
complete. A reader must not combine those records with current-state entities
or indexes and present the result as historical state.

The following is a proposed prerequisite for review, not a ratified migration
or permission to enable reads:

- Establish a durable completeness boundary `B` for one database generation.
  The boundary must bind the format/version, group and database generation,
  Raft applied watermark and log identity, index-schema identity, and the
  range of history known complete. It must be read from the same RocksDB
  snapshot as the primary versions and index membership.
- For an empty database, establish `B` before admitting writes. For existing
  current-only data, historical state before cutover cannot be reconstructed
  from the current rows. Any approved bootstrap must fence every writer,
  validate all primary rows and index definitions/memberships, create a
  baseline representing the complete state at `B`, and durably publish the
  baseline together with its Raft/2PC recovery boundary. Reads before `B` must
  return an explicit history-unavailable outcome, not not-found or current
  state. The exact bootstrap, activation and rollback protocol remains open;
  no in-place conversion or automatic adoption is authorized.
- After `B`, every mutation capable of changing primary data or index
  membership must stage its primary version, index additions/removals,
  completeness progress and applicable receipt/watermark atomically with one
  stable timestamp and identity. This includes non-2PC entity commands and
  index-schema changes. An unversioned write or unsupported schema transition
  must fail before acknowledgement or make the history capability unavailable
  before any bounded read can succeed. The current entity command format has
  no authoritative commit timestamp, so its replacement and any compatibility
  boundary require explicit design.
- A bounded read may succeed only when its requested timestamp is at or after
  `B`, its upper boundary is covered by the completeness record, and primary
  and index selection use the same RocksDB snapshot. Missing, stale, malformed
  or generation-mismatched completeness metadata fails closed. There is no
  fallback to a current projection or legacy MVCC scan.

Review must settle the timestamp authority and ordering for non-2PC Raft
mutations, how index-definition changes are represented, the complete
generation/manifest activation protocol, and what rollback is permitted after
the first post-cutover commit. Until those decisions are ratified and the
completeness protocol is implemented and tested, versioned secondary indexes
and timestamp-bounded reads remain blocked.

The existing v2 primitive uses a separately reserved namespace and does not
reinterpret legacy keys or provide a dual-read path. Before any production
consumer or cutover is enabled, an explicit, offline, integrity-checked
migration and operator rollback plan must be reviewed. No silent conversion
or automatic migration is authorized. The v2 namespace is excluded from
legacy MVCC discovery and export even when its bytes happen to match the
legacy suffix heuristic.

## Required implementation gates

- Ratify the timestamp conversion, identity sources, conflict policy, and
  persisted-format migration before enabling a production apply path or
  claiming this complete contract is accepted. The additive v2 API does not
  establish that approval or permit production writes.
- Ratify the history-completeness boundary, non-2PC mutation timestamp source,
  index-schema transition behavior, and cutover/rollback protocol before
  implementing timestamp-bounded reads or activating v2 history.
- Define the canonical operation schema shared by Participant PREPARE, the
  participant apply callback and the Raft DB state machine.
- Add a transaction-aware explicit-version API. It must stage the live value,
  version history, tombstone and secondary-index changes through the same
  active transaction and return errors without publishing partial state.
- Bind stable database ownership and generation to each Raft group/replica;
  do not bind multiple independent groups to the server's global RocksDB.
- Fence callback lifetime and stale registrations across shard removal and
  reinitialization. The participant may acknowledge COMMIT only after the
  durable Raft quorum commit and matching DB receipt/application proof.
- Keep `enable_raft_consensus` fail-closed until production composition and
  readiness gating use these contracts.

## Required validation

Focused tests must cover:

- exact nanosecond-to-HLC conversion at millisecond boundaries, maximum
  positive input and rejected range/invalid values;
- equal packed HLC values from different source domains, same-identity
  idempotent replay, conflicting identity and conflicting payload;
- multiple MVCC operations in one transaction, duplicate targets, rollback
  after each staged primary/index/receipt mutation, and reopen/replay;
- local-clock advancement on success and rollback, logical-counter boundary,
  and restart-stable write identity;
- snapshot reads at before/equal/after boundaries, tombstones, index lookup
  parity and active snapshot pins during GC;
- process crashes around quorum commit, transactional DB apply, receipt
  persistence and participant terminal acknowledgement.

Run the focused MVCC, secondary-index, Raft DB state-machine, participant WAL
and multi-process recovery suites on supported platforms. Source presence,
registration, isolated in-process tests, or documentation alone do not close
these gates.

## Consequences and open questions

- The existing `commit_timestamp_ns` remains authoritative decision/receipt
  data. The bounded Raft batch path now converts it exactly and writes primary
  MVCC-v2 history, but this partial implementation does not ratify the complete
  contract or establish an end-to-end Participant MVCC version.
- The proposed conflict policy favors preserving committed data over silently
  resolving same-key/same-HLC collisions. A committed 2PC transaction whose
  apply encounters such a conflict remains unresolved and blocks healthy
  readiness until an authoritative repair path exists.
- The canonical stable identity for non-2PC local writes and the exact offline
  migration/cutover mechanism require design review. No implementation may
  guess either.
- This ADR does not close WAL-U1, DIS-05, DIS-06, DB ownership, snapshot
  activation, production resolver wiring, or end-to-end RAID/Raft acceptance.

## Canonical references

- `src/sharding/ROADMAP.md` — current 2PC/Raft/DB-apply gates and source evidence.
- `include/storage/hlc.h` — packed timestamp representation and clock contract.
- `include/storage/mvcc_store.h`, `src/storage/mvcc_store.cpp` — current MVCC
  key layout and write/read behavior.
- `include/sharding/raft_db_state_machine.h`,
  `src/sharding/raft_db_state_machine.cpp` — current atomic batch, receipt and
  watermark behavior.
- `include/sharding/two_phase_commit_participant.h`,
  `src/sharding/two_phase_commit_participant.cpp` — timestamped participant
  COMMIT and apply callback.
- `include/storage/rocksdb_wrapper.h` — durable transaction boundary.
- `src/main_server.cpp` — current global database composition boundary.
- `tests/sharding/test_raft_db_state_machine.cpp`,
  `tests/test_mvcc_store.cpp`, `tests/test_two_phase_commit.cpp` — focused
  regression suites to extend after ratification.
- `audit/ADR_DIS-05_CANONICAL_2PC_COORDINATOR.md` — accepted coordinator
  selection; separate from this proposed storage-version contract.
