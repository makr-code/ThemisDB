---
Author: ThemisDB Contributors
Created: 2026-06-13
Last Updated: 2026-12-22
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References: `ROADMAP.md`, `API.md`, `../../tests/sharding/CMakeLists.txt`
Related_Issue: "#7381"
Related_Milestone: DOC-WEEKLY-2026-W44
---

> Exact model backend not verifiable from final document text alone.

# Historical TODO: Critical Gaps in the sharding Module

> **Historical/unverified snapshot (generated 2026-06-13):** Counts, file/line references, and
> remediation suggestions below are not a current code audit. Several named files, findings, or
> tests may have changed; the proposed timeout/consensus/versioning rules are not universal
> sharding contracts. Do not execute this list as an active remediation plan without checking the
> current implementation and registered tests. **TODO:** regenerate and review a current findings
> report before converting any entry into work.
>
> **2026-12-22 triage:** The source-backed review for issue #9281 found no
> single implementation contract in this aggregate. Bounded joins are
> already used by the cooperative shutdown paths that originally needed
> them; several remaining direct joins intentionally drain workers before
> their captured owner or dependencies are destroyed. The generic consensus,
> resource-leak, and version-tracking statements are not tied to a failing
> operation or registered reproduction. Entries below remain blocked until
> they are split into separately reviewable contracts with one exact
> operation, failure mode, ownership/lifetime rule, and test oracle each.

> Generated: 2026-06-13
> Source: MODULE_GAPS.md (1371 total findings, 997 Critical+High)
> Priority: Fix Critical issues first, then High, then Medium

---

## 🔴 CRITICAL PRIORITY (Must Fix Before Production)

### 1. Thread Join Without Timeout (38 occurrences)
**Status:** Partially Fixed (W4-Sharding fixed 12 files on 2026-06-10)
**Remaining:** ~26 occurrences across multiple files
**Files to Check:**
- [?] Remaining files with `thread.join()` without timeout — blocked on a
  component-by-component shutdown contract. A timeout must not move a worker
  referencing an owner into a detached path unless that owner is retained
  until quiescence. Current concrete drain/lifetime work is tracked by
  `SH-REPAIR-01` in [`ROADMAP.md`](ROADMAP.md#repair-worker-lifetime-and-inventory)
  and the CrossShard lifecycle limitations in that roadmap.
**Blocked action:** Define per-worker cancellation, ownership retention, and
timeout outcome reporting before selecting a bounded join. Do not mechanically
replace `join()` calls.
**Reference:** The existing helper is [`thread_join_utils.h`](../../include/utils/thread_join_utils.h)
(`joinThreadWithin()`); it detaches a watcher on timeout, so the owner must
remain alive until the underlying worker actually finishes.

---

### 2. Resource Leaked in Exception (79 occurrences)
**Top Files:**
- [?] `redundancy_strategy.cpp` — requires one identified resource, exception
  path, and registered failing test; current code cannot be remediated from a
  file-level scanner category.
- [?] `stream_protocol.cpp` — requires one identified resource, exception
  path, and registered failing test.
- [?] `gossip_protocol.cpp` — requires one identified resource, exception
  path, and registered failing test.
- [?] `mtls_connection_pool.cpp` — requires one identified resource,
  exception path, and registered failing test.
- [?] `paxos_consensus.cpp` — requires one identified resource, exception
  path, and registered failing test.
- [?] `distributed_transaction.cpp` — requires one identified resource,
  exception path, and registered failing test.
**Blocked action:**
- Ensure all resource acquisitions have matching releases in exception paths
- Use RAII wrappers (unique_ptr, lock_guard, etc.)
- Replace this aggregate only with reproducible, symbol-specific findings;
  adding generic `try`/`catch` blocks is not evidence of a leak.

---

### 3. Missing Consensus (84 occurrences)
**Description:** Write operations without consensus/replication acknowledgment
**Top Files:**
- [?] `redundancy_strategy.cpp` (10+ occurrences) — container insertion and
  local read helpers are not consensus boundaries. The active contract
  deliberately rejects Raft-backed redundancy configuration until a durable
  shard state machine is wired; split only a named write operation whose
  required acknowledgement differs from its implementation.
- [?] `stream_protocol.cpp` — requires a named transferred artifact and the
  durable acknowledgement/consistency contract expected before completion.
- [?] `gossip_consensus_adapter.cpp` — requires the exact consensus event and
  quorum/durability expectation; this is not established by file-level
  write scanning.
- [?] `paxos_consensus.cpp` — requires a named proposal/apply path and a
  concrete state-machine acknowledgement gap.
- [?] `distributed_transaction.cpp` — requires a named 2PC/Percolator
  transition and evidence that the existing commit decision or WAL
  acknowledgement is insufficient.
**Example Issues:**
```cpp
// Line 356, 415, 660, 725, 796, 1083, 1164, 1266, 1332, 1639, etc.
recovered.insert(recovered.end(), chunk.begin(), chunk.end());
result.insert(result.end(), chunk.begin(), chunk.end());
```
**Blocked action:** Define the authoritative durability/consensus boundary for
each named operation. Do not add consensus to local aggregation, protocol
notification, or in-memory update code merely because it performs an insertion.

---

### 4. Missing Version Tracking (86 occurrences)
**Description:** Concurrent updates without version vector or causal ordering
**Top Files:**
- [?] `redundancy_strategy.cpp` (historical lines 2352-2370) — current
  redundancy reads and results already carry version tokens; identify one
  concurrent update whose required ordering token is missing before coding.
- [?] `stream_protocol.cpp` — requires a named transfer state and the
  version/ordering domain to be preserved across retries and restarts.
- [?] `gossip_protocol.cpp` — requires a named mutable record and a causal
  ordering conflict case; file-wide version vectors are not a valid contract.
**Blocked action:** Define the version domain and ordering comparison for the
specific mutation. Process-local tokens and distributed version vectors solve
different problems and are not interchangeable.

---

### 5. Unspecified Consistency (171 occurrences)
**Description:** Operations with unclear consistency guarantees
**Action:** 
- Add explicit consistency level documentation
- Use consistent terminology (strong, eventual, causal, etc.)
- Add assertions/validations where consistency is required

---

## 🟠 HIGH PRIORITY (Should Fix Before Production)

### 6. Uninitialized Access (71 occurrences)
**Top Files:**
- [?] `redundancy_strategy.cpp` (historical line 5) — blocked on a
  reproduced uninitialized access at a current source location.
- [?] `stream_protocol.cpp` — blocked on a reproduced uninitialized access at
  a current source location.
- [?] `gossip_protocol.cpp` — blocked on a reproduced uninitialized access at
  a current source location.
**Action:** 
- Ensure all containers are initialized before access
- Add bounds checking
- Use safe access patterns

---

### 7. Manual Cleanup (29 occurrences)
**Description:** Manual resource cleanup outside exception handlers
**Top Files:**
- [x] whisper_transcriber.cpp (Line 28) - **FIXED** via RAII
- [?] `stream_protocol.cpp` — blocked on a named cleanup site that escapes its
  owning RAII object.
- [?] `paxos_consensus.cpp` — blocked on a named cleanup site that escapes its
  owning RAII object.
- [?] `mtls_connection_pool.cpp` — blocked on a named cleanup site that
  escapes its owning RAII object.
**Action:** Replace manual cleanup with RAII wrappers (unique_ptr, shared_ptr)

---

### 8. DB Connection Leak (35 occurrences)
**Top Files:**
- [?] `stream_protocol.cpp` — blocked on an identified connection or handle
  leak and exception-path test.
- [?] `gossip_protocol.cpp` — blocked on an identified connection or handle
  leak and exception-path test.
- [?] `mtls_connection_pool.cpp` — blocked on an identified connection or
  handle leak and exception-path test.
- [?] `distributed_transaction.cpp` — blocked on an identified connection or
  handle leak and exception-path test.
**Action:** 
- Ensure all DB connections are closed in destructors
- Use RAII for connection management
- Add connection pooling with proper cleanup

---

### 9. Data Race (23 occurrences)
**Top Files:**
- [x] stream_protocol.cpp (historical lines 218-222) - **FIXED** in W5-Sharding
- [?] `redundancy_strategy.cpp` — blocked on a named shared object, lock
  order, and deterministic race reproduction.
- [?] `gossip_protocol.cpp` — blocked on a named shared object, lock order,
  and deterministic race reproduction.
**Action:** 
- Use mutexes/locks for shared data
- Use copy-under-lock pattern for snapshots
- Use atomic operations where appropriate

---

### 10. No Retry Logic (28 occurrences)
**Top Files:**
- [?] `stream_protocol.cpp` — blocked on a named transient failure and
  measured retry/cancellation contract.
- [?] `gossip_protocol.cpp` — blocked on a named transient failure and
  measured retry/cancellation contract.
- [?] `mtls_connection_pool.cpp` — blocked on a named transient failure and
  measured retry/cancellation contract.
**Action:** Add exponential backoff retry logic for transient failures

---

### 11. Explicit Delete (22 occurrences)
**Description:** Explicit delete statements (prefer smart pointers)
**Action:** Replace raw `delete` with `std::unique_ptr` or `std::shared_ptr`

---

### 12. Generic Catch (4 occurrences)
**Action:** Replace `catch (...)` with specific exception type catches

---

## 📊 FILE-SPECIFIC TASKS

### redundancy_strategy.cpp (115 findings, 20 Critical, 53 High)
- [?] Fix missing_consensus issues (historical lines 356, 415, 660, 725,
  796, 1083, 1164, 1266, 1332, 2115, 2295, 2352-2356, 2754, 2821) — blocked on
  operation-specific consensus requirements and a current reproduction.
- [?] Fix unchecked_memcpy (historical line 660) — blocked on a current symbol
  and length-invariant reproduction.
- [?] Fix uninitialized_access (historical line 5) — blocked on a current
  symbol and reproduction.
- [?] Fix arithmetic_overflow (historical line 295) — blocked on current input
  bounds and an overflow reproduction.
- [?] Fix pointer_arithmetic_unbounded (historical line 408) — blocked on a
  current symbol and bounds proof.
- [?] Fix uncaught_exception (historical line 393) — blocked on a current
  operation and exception-path contract.

### shard_router.cpp (78 findings, 32 Critical, 37 High)
- [ ] Fix thread_join_no_timeout
- [ ] Fix missing_consensus
- [ ] Fix resource_leaked_in_exception
- [ ] Fix unspecified_consistency

### cross_shard_transaction.cpp (77 findings, 6 Critical, 32 High)
- [ ] Fix thread_join_no_timeout
- [ ] Fix missing_consensus
- [ ] Fix resource_leaked_in_exception

### cloud_backup.cpp (69 findings, 0 Critical, 43 High)
- [ ] Fix all High priority issues

### paxos_consensus.cpp (45 findings, 5 Critical, 30 High)
- [x] Fix thread_join_no_timeout — bounded by `joinThreadWithin()` in the
  current shutdown path.
- [?] Fix missing_consensus — blocked on a named proposal/apply path and
  acknowledgement gap.
- [?] Fix resource_leaked_in_exception — blocked on a named resource and
  registered exception-path reproduction.

---

## ✅ ALREADY FIXED (From Remediation Log)

### W4-Sharding (2026-06-10)
- [x] thread_join_no_timeout in 12 files:
  - cloud_agent.cpp
  - distributed_coordinator.cpp
  - gossip_protocol.cpp
  - gossip_consensus_adapter.cpp
  - health_monitor.cpp
  - mtls_connection_pool.cpp
  - partition_detector.cpp
  - paxos_consensus.cpp
  - predictive_detector.cpp
  - raft_consensus.cpp
  - shard_repair_engine.cpp
  - shard_resource_manager.cpp
  - truetime.cpp

### W5-Sharding (2026-06-10)
- [x] stream_protocol.cpp: data race fixes via copy-under-lock
- [x] shard_router.cpp: mergeResults() now emits version_token metadata
- [x] redundancy_strategy.cpp: geo failover state updates use shared/unique lock snapshots

---

## 📋 IMPLEMENTATION CHECKLIST

- [ ] Add `#include <chrono>` to all files using thread joins
- [ ] Create utility function for thread join with timeout only if one is not available in `include/utils/thread_join_utils.h`; verify its guarantees before adopting it.
- [ ] Replace all `th.join()` with timeout versions
- [ ] Audit all resource acquisitions for exception safety
- [ ] Add consensus checks to all write operations
- [ ] Add version tracking to all concurrent data structures
- [ ] Replace manual cleanup with RAII wrappers
- [ ] Add retry logic with exponential backoff

---

## 🔗 REFERENCES

- [MODULE_GAPS.md](./MODULE_GAPS.md) - Full scanner findings
- [PRODUCTION_REQUIREMENTS.md](./PRODUCTION_REQUIREMENTS.md) - Production readiness criteria
- [Thread join utilities](../../include/utils/thread_join_utils.h) — existing header; its API and suitability for these historical findings still require review.

---

## 📝 NOTES

1. **Thread Timeout Standard:** Use 30 seconds as default timeout for thread joins
2. **RAII Principle:** Always prefer smart pointers over raw pointers
3. **Consensus Requirement:** All distributed writes must have consensus acknowledgment
4. **Version Tracking:** All concurrent data must have version vectors/tokens
5. **Exception Safety:** All resource acquisitions must have matching releases in exception paths

---

**Total Estimated Effort:** ~40-80 hours (depending on code complexity)
**Priority Order:** Critical first, then High, then Medium
**Review Required:** Yes, before merging to main branch
