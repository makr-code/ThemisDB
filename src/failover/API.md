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
---

Exact model backend not verifiable from final document text alone.

- Source level: 1
- SOT domain: api-contract
- Canonical references: `include/failover/`, `src/failover/auto_failover_manager.cpp`, `src/failover/disaster_recovery_manager.cpp`
- Related milestone: DOC-WEEKLY-2026-W49

# Failover API

## Scope

The public C++ API is declared in `include/failover/`. This page summarizes
inputs, outcomes, and operational caveats for callers; the headers remain the
contract source.

## Automatic failover

`themis::failover::AutoFailoverManager` is constructed with an
`AutoFailoverConfig` and shared pointers to the replication, health-monitor,
hot-spare, and epoch-fencing managers.

| Method | Contract and caller action |
|---|---|
| `start()` / `stop()` | Start or stop the monitor/worker lifecycle. Both return `false` when the requested transition cannot be performed (including already-running/already-stopped cases). |
| `triggerManualFailover(failed_node_id, target_promote_id)` | Queue a request only while running and while capacity remains; returns `false` if stopped or full. The current worker does not use the queued `target_promote_id` when selecting a candidate, so callers must not rely on it to force a target. |
| `getState()`, `isFailoverInProgress()`, `getFailingNodes()`, `getLastFailoverResult()` | Read current in-process state and the latest result. |
| `updateConfig()` / `getConfig()` | Replace/read runtime configuration. Review timing and concurrency changes against quorum and fencing behavior. |
| `getStatistics()`, `resetStatistics()`, `registerEventCallback()` | Read/reset in-process counters and subscribe to lifecycle events. These are not a promise of externally exported metrics. |

Defaults include three consecutive failures before action, a queue capacity of
two pending requests, a 75% queue-pressure threshold, a 5-second health-check
call timeout, and a 30-second quorum wait. The automatic path requires observed
quorum, a nonzero scoped epoch token, a writable `quorum_log_path`, and a
configured `FencedPromotionHook`; it passes the same token to promotion,
required spare activation, and local decision-log writes. Missing adapters and
stale-token rejections fail closed. The promotion adapter must validate the
exact token atomically at the authoritative destination and return success only
after the real promotion is accepted. A test override can select a candidate
but cannot bypass that adapter. The local quorum log and the manager's quorum
observation are not a distributed consensus certificate, and this repository
supplies no production promotion adapter.

Queue rejection is surfaced to the caller and counted; there is no automatic
retry of a rejected manual enqueue. A queued
`target_promote_id` is not currently used to select the promotion candidate.
When `enable_spare_activation` is true, the failover path requires a configured
spare manager; absence emits the `SPARE_ACTIVATION_FAILED` diagnostic, notifies
callbacks with `FAILOVER_DEGRADED`, and blocks completion.
Setting the option to false explicitly skips spare activation. Otherwise a
token-aware runtime hook and independent `ACTIVE` read-back are required. The
result's `fenced_epoch` is the epoch used for the attempt; success still depends
on the adapter's authoritative validation. The metadata step appends a fenced
record and reads it back before completion. These local checks do not establish
distributed durability or end-to-end readiness.

## DIS-15 API migration

The failover promotion path no longer calls the tokenless
`ReplicationManager::triggerFailover()` API. Integrations must register a
`FencedPromotionHook` that performs the authoritative promotion and atomically
validates the supplied token; without it, promotion fails closed. The
`SpareActivationHook` callback now receives the same `EpochToken` as a third
argument and must validate it at the activation authority. Existing two-argument
spare hooks must be migrated; no un-tokened compatibility fallback is provided.
The module does not include a production distributed quorum/promotion adapter,
so deployments must provide one before enabling write-capable failover.

## Disaster recovery

`DisasterRecoveryManager::executePlan(const DisasterRecoveryPlan&)` returns a
`DisasterRecoveryResult`, including final state, error text, fenced epoch,
duration, and per-step outcomes. `validatePlan()` requires a non-empty
`plan_id`, `primary_site`, and `recovery_site`; non-dry-run plans also require a
non-empty `snapshot_id`, expected snapshot checksum, and required replication
LSN/term.

`executePlan()` runs prechecks, snapshot validation, epoch fencing, restore,
replica catch-up, traffic shift, and verification in that order. Only one
uncached execution may run at a time. Results for non-empty plan IDs are cached
for this manager instance, including failures; retrying with the same ID returns
the cached result. A new ID is not a safe retry until the caller has reconciled
partial state.

`setStepHook()` replaces a built-in handler for a step; `clearStepHooks()`
removes those replacements. Hooks are callable code, not automatically
side-effect-free test mocks. Protect hook registration from concurrent execution
and ensure any hook used in a dry run explicitly preserves dry-run safety.
Typed production integrations may implement
`DisasterRecoveryStorageAdapter`, `DisasterRecoveryTrafficAdapter`, and
`DisasterRecoveryMetadataAdapter`. Typed storage/traffic adapters provide
operation acknowledgement and a separate independent read-back proof. A typed
metadata adapter provides shared durable append/load operations; a configured
adapter supersedes the legacy local metadata log. These interfaces define the
contract only: the repository does not yet contain a production storage/traffic
implementation or a consensus-backed metadata implementation.
Configuring a shared metadata adapter reloads completed records immediately.
Shared load and append failures block DR execution; the legacy `.lock` file is
not used as a substitute for a deployment's authoritative metadata service.

For non-dry-run plans, snapshot validation, restore, replication-position
catch-up, requested traffic shift, and recovered-state verification each require
an operation hook plus a separate verification hook. Acknowledgement alone is
insufficient: checksum, LSN/term, or recovery-site evidence must match the plan.
Independent verification makes one initial read-back plus up to
`max_verification_retries` additional attempts. A proof returned after
`verification_timeout` is rejected; because hooks are synchronous, this
deadline does not interrupt a hook that is still running. Exhausted retries or
stale proof fail the step and prevent completion persistence.
A disabled traffic shift is treated as an explicit plan choice. Quorum and
epoch-fencing configuration plus a writable `metadata_log_path` are mandatory;
the checksummed completion record is appended before a successful result is
returned and replayed when the manager is constructed.

The local metadata log uses a persistent sibling `.lock` file to serialize
non-dry-run executions that use the same path, with a bounded lock-acquisition
wait and a durable record flush before success is returned. This coordinates
processes only when every writer uses this protocol and their filesystem
provides the required lock and sync semantics; mixed-version writers are not
covered. It is not a consensus-backed shared metadata service and cannot make
external adapter effects exactly-once across a crash between an effect and the
completion record. The manager-level checks are not a complete distributed
fencing guarantee, and networked multi-process failover/recovery remains
unverified.

## Supporting types

- `FailoverErrorCode`, epoch helpers, and quorum-size calculation are declared
  in `include/failover/failover_api_contract.h`.
- `QuorumLog` exposes append and recovery operations for an optional local log.
  Recovery can skip invalid records; CRC32 is not an authentication mechanism.
- `TopologySnapshot` captures node IDs and failure counts for deterministic
  topology comparisons.

The public API documents declarations, not proof of external side effects.
`AutoFailoverManager::stop()` uses direct thread joins; there is no enforced
timed-join bound.

## References

- [IMPLEMENTATION.md](IMPLEMENTATION.md)
- [TRUST.md](TRUST.md)
- `include/failover/auto_failover_manager.h`
- `include/failover/disaster_recovery_manager.h`
- `include/failover/failover_api_contract.h`
- `include/failover/quorum_log.h`
- `include/failover/topology_snapshot.h`
