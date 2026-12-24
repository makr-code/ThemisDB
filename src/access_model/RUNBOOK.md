---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-24"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Access Model Runbook

## Purpose and safety boundary

Use this runbook to diagnose coordinator events that are missing, delayed, or
reported as successful without a corresponding tier-side effect. It applies to
the in-process coordinator in `src/access_model`; it is not a runbook for
database authentication or authorization.

The module does not expose an HTTP status endpoint or queue-drain command.
Operators must use the application integration that owns the coordinator,
`AccessCoordinator` query methods, and the project logger. Do not use
unverified endpoints or treat a coordinator success counter as proof of data
movement.

## First response

1. Record the incident time window, affected tier pair, configuration/policy
   version, and whether the coordinator reports `isRunning()`.
2. Capture `getAccessModelMetrics()` and a bounded `getRecentTransitions(limit)`
   sample. Inspect `pending_queue_depth`, `max_queue_depth`, failure counters,
   and newest-first transition records; retained history is capped at 1,000.
3. Collect access-model log entries (`access_model::eviction`,
   `access_model::promotion_decision`, `access_model::tier_transition`, and
   `access_model::coordinator_lifecycle`) for that window.
4. Check that `initialize()` returned true, all registered adapters report the
   expected tier identity and health, and both cache and storage tiers exist.
   The coordinator does not initialize adapters for the application.
5. Verify source and destination backend state independently. Promotion reads
   then writes; demotion writes then invalidates. A reported failure after
   destination placement can mean both copies remain.

Redact keys and other customer identifiers before sharing logs outside the
restricted incident channel; keys are included in structured log records.

## Symptom: no promotion decision

- Confirm `setAgePolicy()` was called before sending events. Without a policy,
  event handlers increment observation counters and return.
- Compare the event's `access_count` with `storage_promotion_threshold`.
- For cold-storage access, verify that `STORAGE_WARM` is in the caller's tier
  map; otherwise the event handler cannot queue its selected destination.
- Confirm listener setters were given live host-owned bridge pointers. The
  bridges must implement the listener interfaces and forward to a running
  coordinator; `AccessCoordinator` is not itself an `EvictionListener` or
  `PromotionListener`.

If the queue is full, a callback cannot return an admission status. The
coordinator records a failed transition/counter; reduce event ingress or raise
capacity only after workload sizing and adapter checks. For `promoteAsync()`,
inspect the completed failure future.

If these checks pass but no transition record appears, preserve the policy,
event metadata, counters, logs, and a minimal reproducer for engineering review.

## Symptom: result says success but data did not move

Inspect the result's `error_message` and the transition record. A successful
promotion means source `get()` and destination `put()` succeeded; promotion
retains the source. A successful demotion also requires source invalidation
after destination placement. If invalidation fails, the result is a failure and
both copies may remain. Compare backend contents before retrying or cleaning up;
the coordinator does not provide cross-tier transactions, retries, or
deduplication.

Disable the integration at its owner by unregistering the cache/storage
listener. If the owner has no safe live toggle, use its established deployment
rollback procedure; this module does not define one.

## Reconcile partial or uncertain transfers

Treat failed demotions as potentially partial, not as proof that no destination
write occurred. A successful destination `put()` followed by failed or
throwing source invalidation is reported as a failed transfer, and both copies
may remain. A failed or throwing `put()` can also have an uncertain backend
outcome if the adapter committed before reporting the error.

1. Read both tiers independently and retain the source while the destination
   outcome is uncertain.
2. Use the owning application's version, checksum, or equivalent consistency
   metadata to decide whether the copies represent the same value; do not infer
   equivalence from the coordinator result or transition record alone.
3. Apply the embedding application's authority and conflict-resolution rules.
   Remove a duplicate only after that validation; if authority or equivalence
   cannot be established, retain both copies and escalate to the storage owner.
4. Record the decision and backend evidence with the failed transition's
   correlation ID. The coordinator does not retry, deduplicate, roll back a
   destination write, or select an authoritative copy.

## Symptom: shutdown or pending work

Stop event producers and unregister listener bridges before calling
`shutdown()`. Shutdown rejects new queued work, lets accepted queued tasks
finish, completes any associated futures with their results, and joins workers.
It does not gate or join direct synchronous `executeDemotion()` calls; quiesce
those callers along with event producers before teardown. Keep the coordinator's
caller-owned adapters alive until shutdown returns; the coordinator validates
adapters but does not initialize or shut them down. Adapter operations have no
coordinator-enforced timeout or cancellation, so a slow but returning call
delays shutdown until it completes and an indefinitely blocked call can block
shutdown indefinitely. The module has no cancellation or force-drain API.

If shutdown is delayed, preserve logs and backend state and follow the owning
application's established process-level recovery procedure. Do not destroy
adapter state or assume queued work was cancelled while shutdown is waiting.

## Escalation packet

Include build/revision, policy values, tier registration summary, listener
ownership/lifetime, coordinator lifecycle state, metrics snapshot, transition
records, relevant redacted logs, and independent backend read/write evidence.
Escalate to the access-model and owning cache/storage maintainers when backend
state differs from the reported result, queue-full rejection persists, an
adapter reports partial demotion, a future fails to complete, or shutdown
exceeds the adapter's expected operation window.

For normal metric interpretation see [`OPERATIONS.md`](./OPERATIONS.md); for
source-level failure modes see [`TRUST.md`](./TRUST.md).

---

**AI provenance:** Exact model backend not verifiable from final document text alone.
