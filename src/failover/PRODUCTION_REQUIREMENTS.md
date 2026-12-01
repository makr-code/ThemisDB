---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1
SOT domain: module-behavior
Canonical references: `include/sharding/epoch_fencing.h`, `include/sharding/two_phase_commit_participant.h`, `include/sharding/shard_rpc_client.h`, `include/sharding/shard_rpc_client_adapter.h`, `include/sharding/two_phase_commit_coordinator.h`, `include/sharding/distributed_transaction.h`, `include/sharding/cross_shard_transaction.h`, `src/sharding/epoch_fencing.cpp`, `src/sharding/two_phase_commit_participant.cpp`, `src/sharding/two_phase_commit_coordinator.cpp`, `src/sharding/shard_rpc_client.cpp`, `src/sharding/distributed_transaction.cpp`, `src/sharding/cross_shard_transaction.cpp`, `tests/test_epoch_fencing.cpp`
Related milestone: DOC-WEEKLY-2026-W45

# Failover Operational Requirements and Implementation Boundaries

> **Status:** Operator guidance, not an enforced production-readiness certification.
> This page is subordinate to root [`ROADMAP.md`](../../ROADMAP.md) for aggregate
> maturity and release status. Runtime behavior is defined by the public headers
> and `src/failover/*.cpp`.

## Enforced behavior in this module

- Automatic failover requires an available `ReplicationManager` to establish quorum
  and select a candidate. The quorum check always precedes token issuance and
  promotion. Missing quorum returns failure without bumping the fencing epoch
  or calling an operation adapter.
- Promotion requires split-brain prevention, a fencing manager that issues a
  nonzero token with issuer and shard scope, a writable `quorum_log_path`, and
  a configured `FencedPromotionHook`. The exact token is passed to the adapter;
  it must be validated atomically by the authoritative promotion boundary.
  Missing, throwing, rejecting, stale, or structurally invalid fencing and
  promotion dependencies fail closed. Candidate-selection test overrides do
  not bypass the production promotion hook.
- Required spare activation receives the same token, must validate it at its
  authoritative boundary, and still requires independent `ACTIVE` state
  read-back. The local quorum log appends quorum, promotion, and completion
  records under `EpochFencingManager::applyWithToken()` using that same epoch.
- The configured queue size, health-check timeout, failure threshold, quorum
  timeout, retry interval, and recovery-attempt count are read from
  `AutoFailoverConfig`.
- Shard transaction write paths now enforce epoch fencing: only a nonzero token
  for the configured shard with an exact current epoch and matching,
  non-empty issuer string is accepted. `applyWithToken()` holds the epoch
  transition shared guard through the storage callback, while `bumpEpoch()`
  requires the exclusive guard. 2PC validates before prepare-time locking,
  retains/persists the credential in participant state/WAL, and revalidates
  atomically immediately before COMMIT apply. Distributed and cross-shard
  PREPARE/SAGA writes fail closed without structurally valid target-scoped
  tokens.
- A configured `quorum_log_path` enables local append/recovery records. Write or
  flush failure blocks the corresponding quorum/promotion path. Startup logs the
  last valid record; it does not restore manager epoch or quorum state.
- `DisasterRecoveryManager::validatePlan()` requires non-empty plan, primary-site,
  and recovery-site IDs; non-dry-run plans also require a non-empty snapshot ID.
  Named plan results (success or failure) are cached in memory for that manager
  instance; empty IDs are not cached. Concurrent uncached execution is rejected.
- DR steps run in fixed order and stop at first failure. There is no compensation
  for previously completed steps.

## Integration gaps operators must account for

- Non-dry-run snapshot validation, restore, replication-position catch-up,
  requested traffic shift, and recovered-state verification require an operation
  adapter acknowledgement and a separate read-back proof. Checksums, required
  LSN/term, and recovery-site identity are compared with the plan. Quorum alone
  is not catch-up proof. Independent verification uses
  one initial attempt plus `max_verification_retries` and
  `verification_timeout`; transient mismatches may be retried. Synchronous
  verifier hooks cannot be interrupted, but any proof returned after the
  deadline is rejected; persistent mismatch or timeout blocks success.
- Non-dry-run DR additionally requires quorum, epoch fencing, and a writable
  `metadata_log_path`; a checksummed completion record is appended before
  success is returned and replayed on manager construction. An existing log
  that cannot be read or contains a malformed or checksum-invalid record blocks
  non-dry-run execution before external adapters run. The local log is not a
  substitute for shared durable metadata in a multi-node deployment. A
  persistent sibling lock serializes same-path processes, with lock acquisition
  bounded by `metadata_lock_timeout` and the completed record flushed before
  success. This requires filesystem support for the lock and sync operations;
  every writer must use this lock protocol (mixed-version writers are not
  covered); network-filesystem semantics and exactly-once external effects
  across a crash before record append are not established.
- Spare activation requires a configured runtime hook and independent
  `HotSpareManager` state of `ACTIVE`. Missing or failed activation leaves the
  orchestrator in `DEGRADED`, increments `degraded_failovers`, and emits the
  `FAILOVER_DEGRADED` callback event.
- Remote gRPC PREPARE resolves the authenticated X.509 auth-context
  property/value through an explicit `ShardRPCServer::Config`
  `coordinator_identity_bindings` entry before comparing the canonical shard ID
  with the request coordinator ID. Unconfigured, ambiguous, or mismatched
  identities are rejected; CN/SAN values are not implicitly normalized. This
  does not add a standalone token signature, and direct in-process participant
  calls remain inside the trusted process boundary. The mTLS binding integration
  tests have not yet been executed.
- Shared durable metadata for DR and genuine networked multi-process
  failover/recovery E2E evidence remain open blockers; local same-path process
  locking and shard transaction fencing do not close either gap. The
  `FencedPromotionHook` is an integration contract only: no production
  distributed authority or promotion adapter is supplied by this module.
- The public contract boundary is now explicit:
  `DisasterRecoveryStorageAdapter`, `DisasterRecoveryTrafficAdapter`, and
  `DisasterRecoveryMetadataAdapter` separate real side effects, independent
  read-back, traffic observation, and shared durable metadata from orchestration.
  Interface registration does not itself create a production adapter or prove
  network/consensus behavior. Implementations require deployment-specific
  ACK/durability semantics and networked multi-process acceptance evidence.
- A dry run skips built-in prechecks and operational steps. The
  `allow_dry_run_without_managers` configuration field does not change this
  behavior in the current implementation. Step hooks replace the built-in handler
  and may have side effects.
- `stop()` calls `std::thread::join()` directly. Although comments describe
  deadlines, there is no timed join or enforced upper bound in the implementation.
- Failover statistics, callbacks, and `spdlog` messages are in-process/runtime
  surfaces. This module does not publish named Prometheus metrics or trace spans.

## Deployment safeguards (recommendations)

These deployment recommendations are not validations performed by the module:

- Supply a promotion adapter that validates the token at the current
  authoritative destination and confirms the real write-authority handoff.
  Local quorum observations and a local CRC32 log are not distributed consensus
  evidence; do not treat missing fencing or uncertain quorum as an override.
- Choose a persistent, access-controlled location for `quorum_log_path` if local
  decision records are needed. CRC32 detects some accidental corruption; it is
  not authentication or tamper resistance.
- Place manager APIs behind the deployment's authenticated administrative
  boundary. The failover classes do not authenticate callers or authorize plans.
- Integrate actual restore, traffic movement, metadata updates, spare activation,
  and restored-state validation through trusted adapters, and verify those effects
  independently before serving writes.
- Set timeouts and retry/queue limits for the deployment. The constructor does
  not validate all configuration combinations or certify them as safe.
- Run focused tests and representative deployment-level failure tests. Presence
  of benchmark targets or tests is not evidence that they passed or that production
  SLOs are met.

## Source references

- `include/failover/auto_failover_manager.h`
- `include/failover/disaster_recovery_manager.h`
- `include/failover/quorum_log.h`
- `src/failover/auto_failover_manager.cpp`
- `src/failover/disaster_recovery_manager.cpp`
- `include/sharding/epoch_fencing.h` and `src/sharding/epoch_fencing.cpp`
- `include/sharding/two_phase_commit_participant.h` and `src/sharding/two_phase_commit_participant.cpp`
- `include/sharding/two_phase_commit_coordinator.h` and `src/sharding/two_phase_commit_coordinator.cpp`
- `include/sharding/shard_rpc_client.h` and `src/sharding/shard_rpc_client.cpp`
- `include/sharding/distributed_transaction.h` and `src/sharding/distributed_transaction.cpp`
- `include/sharding/cross_shard_transaction.h` and `src/sharding/cross_shard_transaction.cpp`
- [`ARCHITECTURE.md`](ARCHITECTURE.md), [`API.md`](API.md),
  [`RUNBOOK.md`](RUNBOOK.md), and [`TRUST.md`](TRUST.md)
