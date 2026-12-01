---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Failover Operations Guide

## Purpose

This guide describes the operational surfaces and safe operating boundaries for automatic failover and disaster recovery. Consult [RUNBOOK.md](RUNBOOK.md) for incident procedures.

## Signals and alert actions

The inspected failover runtime does not publish named Prometheus metrics or create trace spans. Do not configure alerts against metric series or spans that this module does not emit. Use the manager's state/statistics, lifecycle events, and `spdlog` messages; visibility through an administrative/export surface depends on deployment integration.

| Signal | Source | Action |
|---|---|---|
| Current state, in-progress flag, last result, failing nodes | `AutoFailoverManager::getState()`, `isFailoverInProgress()`, `getLastFailoverResult()`, `getFailingNodes()` | Verify the detected failure and the current operation before submitting another request. |
| Failover success/failure, duration, retry/recovery totals | `AutoFailoverManager::getStatistics()` | Investigate sustained failures or retry growth; confirm success with a healthy replica and quorum. |
| Required spare activation failure / degraded outcome | `getState() == DEGRADED`, `getLastFailoverResult()`, `getStatistics().degraded_failovers`, `FAILOVER_DEGRADED` callback, and `SPARE_ACTIVATION_FAILED` error log | Treat the promoted replica as reduced-capacity service. Do not assume failover completed or retry blindly; reconcile spare state and follow the runbook before further failover actions. |
| Queue depth, dropped-full requests, queue-pressure events | `AutoFailoverManager::getStatistics()` and `QUEUE_PRESSURE` callbacks | Stop duplicate submissions; repair slow dependencies before retrying. |
| Quorum/partition/fencing and node lifecycle events | Registered `FailoverEventCallback` and `spdlog` messages | Treat quorum uncertainty, log append failure, or split-brain risk as promotion blockers. |
| DR state, result, failed step, and duration | `DisasterRecoveryManager::getState()`, `getStatistics()`, and `DisasterRecoveryResult::step_results` | Stop at the failed step and reconcile completed mutations before recovery resumes. |

These are in-process API surfaces, not metric names guaranteed to be scraped by an external backend. Configure external monitoring only from signals actually exported by the deployment integration.

## Routine checks

- Confirm the manager is running and the last result is understood.
- Track the `current_queue_depth`, `tasks_dropped_queue_full`, `failed_failovers`, retry totals, and `failed_runs` trends.
- Verify quorum, replica health, and fencing before planned failover/DR activity.
- Automatic promotion fails closed without actual quorum, a nonzero scoped epoch
  token, a writable `quorum_log_path`, and a configured `FencedPromotionHook`.
  The adapter receives the token and must validate it atomically at the
  authoritative promotion boundary. Do not treat the local quorum log or an
  adapter acknowledgement without real writer activation as distributed proof.
- Required spare activation receives the same epoch token and also requires
  independent `ACTIVE` read-back; stale-token or adapter failure blocks
  completion.
- A built-in dry run skips quorum checks, snapshot lookup, fencing, restore, catch-up, traffic shift, and verification. Non-dry-run execution fails at the first required external operation whose step hook is absent. Review registered hooks and their independent verification behavior before running a plan.
- Retain quorum-log and DR step-result evidence through incident closure.

## Operating safeguards

- Defaults include three consecutive failures before action, a 5-second health-check call timeout, a 30-second quorum timeout, and a queue capacity of two pending requests. Tune only with owner review and after checking deployment-specific quorum and latency.
- Queue pressure is diagnostic, not permission to increase concurrency.
- Quorum/fencing/log append failures must remain fail-closed.
- `FailoverResult::fenced_epoch` records the token epoch for the attempted
  transition. It does not certify cluster-wide consensus; only the configured
  adapter can establish the authoritative promotion outcome.
- Failed DR steps can leave prior steps applied. The manager does not provide a compensating rollback.
- Results with a non-empty `plan_id` are cached, including failures; do not replay a failed plan under the same ID and expect a retry.

## References

- [RUNBOOK.md](RUNBOOK.md)
- [ARCHITECTURE.md](ARCHITECTURE.md)
- `include/failover/auto_failover_manager.h`
- `include/failover/disaster_recovery_manager.h`
