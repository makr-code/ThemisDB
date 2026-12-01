---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source level: 1
SOT domain: module-behavior
Canonical references: include/failover/; src/failover/*.cpp; tests/failover/
Related milestone: DOC-WEEKLY-2026-W49
---

Exact model backend not verifiable from final document text alone.

# Failover Module Architecture

## Scope and ownership

The `failover` module coordinates automatic failover requests and disaster
recovery plans. Public declarations live in `include/failover/`; implementation
is in `src/failover/`. It relies on replication, health-monitor, spare, and
epoch-fencing managers supplied by its caller. It does not own authentication,
the storage restore implementation, or traffic-management infrastructure.

## Provider / consumer boundary

- **Provides:** [`AutoFailoverManager`](../../include/failover/auto_failover_manager.h)
  offers queued failover requests and results; [`DisasterRecoveryManager`](../../include/failover/disaster_recovery_manager.h)
  executes plans using caller-provided hooks. [Focused tests](../../tests/failover/CMakeLists.txt)
  compile and consume these implementations. A search of `src/` found no
  external C++ manager construction; production composition remains unverified.
- **Consumes:** auto failover accepts shared replication, health, spare and
  fencing managers; DR accepts replication/fencing plus operation and
  verification hooks. The [DR header](../../include/failover/disaster_recovery_manager.h)
  requires real adapter effects and independent proof for non-dry-run steps.
  Focused test CMake explicitly adds implementation sources; the inspected
  [main](../../cmake/CMakeLists.txt) and [modular](../../cmake/ModularBuild.cmake)
  source lists do not list the two manager implementations.
- **Contract:** caller-provided dependencies define external side effects and
  their trust boundary; these in-process managers do not authenticate callers.
  Queue rejection, missing quorum/fencing or hooks, partial DR effects and
  unbounded synchronous hook/join waits are detailed below. Test overrides in
  [health timeout tests](../../tests/failover/test_failover_wave_a_health_timeout.cpp)
  are not networked fault injection or failover proof.
- **Target:** keep orchestration separate from adapters and authorization; the
  [roadmap](ROADMAP.md) tracks shared metadata, bounded shutdown, and real
  multi-process fault/recovery evidence. No failover latency or isolation claim
  follows from the test registrations.

## Components and runtime flow

1. `AutoFailoverManager` observes replication-manager health, tracks
   consecutive failures, and accepts requests into a bounded queue. A worker
   requires quorum, issues a nonzero scoped fencing token, and records the
   decision under the epoch guard before selecting a healthy non-witness
   replica. It then requires a `FencedPromotionHook` and passes the exact token
   to that adapter. The local observation and fencing manager do not establish
   distributed authority.
2. The manager reports lifecycle events, state, statistics, and the latest
   result through in-process API surfaces. Queue operations and state/statistics
   use internal synchronization; callers must not treat this as an externally
   exported metrics contract.
3. `DisasterRecoveryManager` validates required plan fields, rejects concurrent
   uncached executions, and runs its fixed ordered step pipeline. A failed step
   stops later steps; the manager does not compensate earlier steps.
4. `DisasterRecoveryManager` requires operation acknowledgements and separate
   read-back proof for each required non-dry-run external step. Before returning
   success it persists a checksummed completion record through a supplied
   metadata adapter or configured local log, and loads completed plan identities.
5. `QuorumLog` optionally appends local pipe-delimited records with CRC32.
   Startup logs the last valid record, but does not restore an epoch or quorum
   decision into the manager. `TopologySnapshot` copies failure counts and sorts
   node IDs for stable ordering; topology-change comparison checks node-set
   changes, not snapshot-version differences.

## Contracts and failure domains

| Boundary | Contract | Failure result |
|---|---|---|
| Request queue | Capacity is bounded by configuration | Submission while stopped or at capacity returns `false`; a full request is counted as dropped |
| Replication manager | Supplies quorum, replica health/roles, and the promotion request | Missing dependency, unavailable quorum, or failed promotion blocks or fails the operation |
| Epoch fencing manager | Supplies a non-zero epoch before guarded promotion | Missing manager when required or epoch 0 fails closed |
| DR plan and adapters | Non-dry-run operations require adapter acknowledgements and separate checksum/LSN-term/site proof | Missing adapter, failed ACK, stale proof, disabled safety gates, or failed metadata persistence returns a failed result; completed steps are not rolled back |
| Optional quorum log | Appends decisions when configured | Append failure blocks the corresponding quorum/promotion path; CRC32 is not authentication |

## Integration boundary and incomplete actions

The current implementation does not execute every action implied by the
orchestration names. Spare activation requires a runtime hook and independent
`ACTIVE` state read-back; failure blocks completion and leaves `DEGRADED` state.
The local DR completion log serializes processes using the same metadata path
through a persistent sibling lock and flushes completion records before
success. A supplied shared metadata adapter is another interface, not proof
that a host configured a consensus-backed store. Filesystem guarantees and
multi-process failover/recovery remain unverified. Shared durable metadata and
networked E2E evidence remain integration gaps. See [IMPLEMENTATION.md](IMPLEMENTATION.md).

## Source-traced failover lifecycle

The following are source-visible chains, not a claim that a deployed server
composes them. [`tests/failover/CMakeLists.txt`](../../tests/failover/CMakeLists.txt)
adds the two manager sources to selected test targets under `THEMIS_TEST_BUILD`;
the inspected [main](../../cmake/CMakeLists.txt) and
[modular](../../cmake/ModularBuild.cmake) lists include replication but not
either manager implementation. A scoped search of `src` and `include` found
manager definitions but no external production construction. Test overrides
are not runtime adapters. Registration is not execution evidence.

### Observation to queued decision

The `ReplicationManager` constructor creates a random local `node_id`;
`initialize()` creates its WAL and election object, and seeds `ReplicaInfo`
from endpoints without assigning their node IDs. `addReplica` separately
rejects empty node ID/endpoint
([replication manager:1397–1471, 1633–1665](../replication/replication_manager.cpp)).
Its heartbeat loop refreshes the local election timer, but does not send the
commented network heartbeat; health status is computed from stored heartbeat
age, not a durable applied position
([replication manager:444–481, 2039–2068](../replication/replication_manager.cpp)).
`getClusterHealth()` maps local readiness and replica `HEALTHY` booleans by
node ID; duplicate/empty IDs can collapse map entries. This is neither a
cluster ID nor a shard ID, and carries no observation version, term or LSN
([header](../../include/replication/replication_manager.h),
[implementation:1966–1982](../replication/replication_manager.cpp)).

The [auto manager:317–499](auto_failover_manager.cpp) polls that map
asynchronously. A timed-out call remains outstanding; subsequent cycles skip
observation until it completes, yet detection still runs against previous
failure counters. Missing nodes are not removed from those counters. Snapshot
comparison only checks tracked node-set changes, not changed health/version
([snapshot implementation](topology_snapshot.cpp)). Each qualifying node is
queued on each detection pass without deduplication; the shown detection path
does not check `enable_automatic_failover`. A manual `true` means queued, not
completed, and the stored requested target is not used in candidate selection.
The single worker processes queue entries serially; it labels
`VERIFYING_FAILURE` but does not re-read failure before quorum/promotion
([auto manager:144–226, 499–600](auto_failover_manager.cpp)). Configuration
updates lock `monitor_mutex_`, but several processing reads access `config_`
directly, so a coherent transition-wide configuration snapshot is not assured.

### Quorum, promotion and consumer activation

`hasQuorum()` counts locally stored voting replica health (`HEALTHY` or
`DEGRADED`; witnesses by heartbeat age) and counts self only when already
leader. It is not a recorded election vote or a shared membership/epoch proof.
`detectNetworkPartition()` returns `failed_count < replicas.size()/2`, despite
the opposite interpretation in its comment; the failover partition handler
only logs read-only mode, not a writer transition
([replication manager:2125–2161, 2199–2217](../replication/replication_manager.cpp);
[auto manager:973–988](auto_failover_manager.cpp)).

Selection takes separately copied replica and health views, accepts healthy
non-witness IDs and, when configured, picks the lexicographically smallest ID;
it does not compare the replica's `last_applied_sequence`/`last_applied_term`
with a durable committed position. Failover now issues one fencing token and
passes it to the required promotion adapter. Local quorum/promotion/completion
log appends use `applyWithToken()` so a local epoch transition cannot race
those writes. The adapter must independently validate the same exact token at
the authoritative operation boundary. The
[fencing manager](../sharding/epoch_fencing.cpp) increments an in-memory
per-manager epoch; sharing that manager or synchronizing its epoch across nodes
is not established by failover. An epoch is not the WAL term, an LSN, or a
cluster-wide lease. This repository does not supply a production promotion
adapter or networked multi-process authority.

The failover path no longer calls the tokenless `ReplicationManager::triggerFailover()`;
it requires a configured token-aware adapter to perform the promotion. The
separate replication API still has tokenless promotion methods and remains an
independent integration risk outside this failover-manager change. Local election
persists a WAL term, starts with its self vote and changes its local election role
upon quorum; the inspected heartbeat loop sends no peer RPC
([replication manager:950–1072, 1745–1777, 2039–2068](../replication/replication_manager.cpp)).
The separate `promoteReplica` checks its local `ReplicaInfo` sequence against
local WAL sequence and updates a replica role/term, but is not this caller;
`demoteToFollower` returns true without changing role
([replication manager:1798–1801, 1852–1918](../replication/replication_manager.cpp)).
Neither route proves durable follower apply or writer activation.

After an apparent promotion, the spare hook must receive and validate the same
epoch token, acknowledge activation, and `HotSpareManager` must independently
report `ACTIVE`. A failure produces
`degraded`/false after the promotion call, without compensation. Auto metadata
requires a local `QuorumLog` and fencing manager; it appends and reads back
epoch and promoted node, then checks local quorum and the last record. The
constructor only logs recovered state; `PROMOTE` entries now use the same
nonzero epoch token as the promotion adapter, and the log uses stream flush
rather than a demonstrated distributed commit
([auto manager:607–675, 803–925](auto_failover_manager.cpp);
[quorum log:76–180](quorum_log.cpp)). Completion checks do not read back the
selected writer, routing or applied data. `LEADER_ELECTED`, `FAILOVER_COMPLETED`
and `FailoverResult.success` are therefore orchestration observations, not
client write-ack guarantees. `ReplicationObserver::getTopology()` consumes
replica roles and a leader ID returned by a method named `getLeaderEndpoint`,
not an independently verified endpoint
([observer](../replication/observability.cpp),
[replication manager:1607–1616](../replication/replication_manager.cpp)).
The separate [API gateway:450–498](../server/api_gateway.cpp) delegates
conditional GET/PUT/DELETE to an injected shard router and maps a successful
router result to HTTP 200, otherwise to 404. The
[router:229–306, 914–983](../sharding/shard_router.cpp) resolves a primary
shard and returns local or injected remote-executor success; that boolean
contains no failover epoch or independent durable-writer proof. No
failover-to-router update or storage writer handoff is established by these
calls. Existing shard-read and replication-delivery gaps are tracked separately
in their module roadmaps.

### DR plan to traffic consumer

An external caller must construct the [DR manager](disaster_recovery_manager.cpp)
and supply operation/verification hooks or typed storage/traffic adapters and
metadata. `executePlan` validates `plan_id`, sites, snapshot ID/checksum and
nonzero required term/LSN; it rejects concurrent uncached execution, checks
the replication manager's local quorum/health, bumps the supplied fencing
manager, then runs restore, catch-up, optional traffic shift and verification
in order. Dry run skips external operations. Each non-dry-run adapter ACK is
followed by proof: exact checksum for snapshot/restore/final verification,
exact required term plus LSN at least required for catch-up, and matching site
for traffic ([DR implementation:497–735, 736–759, 849–1070](disaster_recovery_manager.cpp)).
The proof contract has no explicit cluster, shard, node, writer epoch or
durable-versus-applied position field
([DR header](../../include/failover/disaster_recovery_manager.h)). Site
observation does not prove that the correct shard writer serves acknowledged
reads/writes; the adapter owns real effects and the independence of read-back.
An earlier effect is not rolled back if later verification/persistence fails.
Local completion persistence or supplied metadata adapter is not automatic
activation of routing or old-writer demotion.

### Rejoin, cancellation and source-based costs

After success the worker waits five seconds, then recovery checks the separate
sharding health monitor by the failed node ID; a healthy response resets a
counter and emits `RECOVERY_COMPLETED`, without reattaching a replica,
catch-up, fencing its writer or establishing routing
([auto manager:541–553, 995–1092](auto_failover_manager.cpp)).
Node-ID to shard/monitor identity mapping is caller-owned and not verified.
Stop wakes the worker but monitoring sleep, synchronous hooks, quorum/recovery
sleeps and blocking `join()` have no enforced cancellation deadline. An event
callback is invoked while `callbacks_mutex_` is held; failure callbacks may
also run while tracking is locked, so slow or reentrant consumers can block
progress. Independent health/replica snapshots, repeated scans, asynchronous
health tasks and synchronous callbacks are source-visible cost/race risks,
not measured latency claims. DR verifier deadlines reject late returned proof
but cannot interrupt a blocked synchronous adapter
([auto manager:83–130, 474–497, 1296–1330](auto_failover_manager.cpp);
[DR implementation:946–996](disaster_recovery_manager.cpp)).

The proposed contracts and fault/restart cases are tracked as
[FO-OBS-01, FO-ACTIVATE-02, FO-LIFECYCLE-03 and FO-DR-04](ROADMAP.md#functional-lifecycle-work);
no common provider base, global result envelope, or implicit fallback is required.

## Observability boundary

The current `auto_failover_manager.cpp` and
`disaster_recovery_manager.cpp` use `spdlog`, callbacks, state, and statistics.
They do not publish named Prometheus metrics or create trace spans. Deployment
monitoring must consume an explicitly configured admin/export surface; do not
configure alerts against metric names or spans that this module does not emit.

## Shutdown boundary

`AutoFailoverManager::stop()` signals the worker and then calls `join()` on its
threads. The calculated deadlines in source comments are not enforced by a
timed-join mechanism, so shutdown duration is not bounded by those comments.

## Related documentation

- [API.md](API.md) — public interface contract
- [OPERATIONS.md](OPERATIONS.md) — in-process signals and operator safeguards
- [TRUST.md](TRUST.md) — dependency trust boundaries