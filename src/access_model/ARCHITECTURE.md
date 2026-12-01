---
Author: "ThemisDB Team"
Created: "2026-08-03"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Architecture - Access Model Module

**Version:** 1.0.0<br>
**Status:** Active; this document describes the implemented boundaries
**Validated:** 2026-10-30

## Kontext

`access_model` is a coordination layer between cache and storage tiers. The
embedding application owns adapter construction, adapter lifetime, and listener
registration. The coordinator owns policy evaluation, work admission, transfer
ordering, and in-memory observability. Separate adapters are not a shared
transaction boundary.

## Komponenten

| Component | Contract and responsibility |
|---|---|
| `AccessTier` | Adapter interface for tier identity, health, read, write, invalidation, and item state. |
| `AccessCoordinator` | Validates tier registration, accepts listener events and explicit requests, schedules bounded work, and exposes metrics/history. |
| `AgeBasedPolicy` | Validates age/access thresholds used by coordinator decisions; invalid policy updates are rejected. |
| `AccessMetrics` | Tracks counters and latency histograms; coordinator key counters and transition records have retention bounds. |
| Logging and trace context | Emits diagnostic transition records and correlation context; these are not durable audit evidence. |

## Schnittstellen

- Public declarations are in `include/access_model/`; implementation is in
  `src/access_model/`.
- The host calls `initialize(tiers)`, configures a policy, and then calls
  `start()`. The tier registry must contain healthy, non-null, correctly
  identified cache and storage tiers.
- Cache eviction and storage hot-access adapters notify listener implementations
  supplied by the host. `AccessCoordinator` does not derive from
  `EvictionListener` or `PromotionListener`; a host-owned bridge forwards to its
  `onCacheEvicted()` / `onStorageAccess()` methods. These callbacks return
  `void`; they do not return queue-admission status.
- Explicit asynchronous promotions return a future with a success/error result.
  Promotion reads the source and writes the destination while retaining the
  source. Demotion writes the destination before invalidating the source.
- The default worker count is four and the default queue capacity is 10,000;
  the capacity can be set through the factory overload.

## Provider / consumer boundary

**Current:** [`AccessCoordinator`](../../include/access_model/access_coordinator.h)
provides tier-transition requests and event handling to an embedding host; it
consumes host-supplied [`AccessTier`](../../include/access_model/access_tier_interface.h)
adapters. The host owns adapter construction, listener bridges and their
lifetimes. Stop event producers and unregister listeners before coordinator
destruction; bounded queue rejection and non-atomic cross-tier failures are
described below. [`tests/access_model`](../../tests/access_model/) contains
focused test sources, not evidence that they passed in this worktree.

### Source-verified placement rules and decision ownership (2026-11-30)

This module's “access” is **data-tier placement**, not authorization. It owns
no principal, tenant, group, role, permission, action, relationship graph,
allow/deny decision, or policy-version identity. A key is an opaque exact
`std::string`; neither events nor transfer options supply a tenant or object
version. An embedding host must establish any required namespace, authorization,
and adapter semantics itself. `UNKNOWN` is a tier sentinel, not an
authorization outcome.

The compiled coordinator is an opt-in library, not proof of a running host:
[`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) includes its sources in
`themis_core`; [`CMakeLists.txt`](CMakeLists.txt) also declares a standalone
target. In the inspected C++ source, construction of the coordinator occurs in
tests and a benchmark, not a production host; no production `AccessTier`
implementation or listener bridge was found in the inspected `src/` and
`include/`. The
[`cache/storage integration tests`](../../tests/access_model/test_cache_storage_integration.cpp)
use listener mocks; CAI-07 calls a mock directly and CAI-08 is skipped. These
are bounded search findings, not proof about external embedding applications.
In particular no RocksDB-to-coordinator decision path is established here.

**Rule mutation → in-memory policy → event decision.**
[`AgeBasedPolicy`](../../include/access_model/age_based_policy.h) defaults to
cache age days 1/7/14, storage age days 14/30/45/90, count thresholds
10/5/2 and storage 3, and a 24-hour storage window. `setAgePolicy` validates
then copies the whole policy under the coordinator mutex; invalid input throws
without replacement. `setPromotionThresholds` updates only the L1 and storage
counts under that mutex and does not set `policy_set_`. A fresh coordinator
therefore observes events but schedules nothing until `setAgePolicy` succeeds.
There is no durable policy, policy generation, automatic reload, or policy
version recorded with a task. Event decisions and policy replacement serialize
on the mutex, but accepted work is not re-evaluated after a replacement.
See [`age_based_policy.cpp`](age_based_policy.cpp) and
[`access_coordinator.cpp`](access_coordinator.cpp).

**Cache eviction → decision → asynchronous transfer, if a host wires it.**
[`AdaptiveQueryCache`](../cache/adaptive_query_cache.cpp) emits `(exact key,
L1/L2, size, count, elapsed seconds, reason)` before erasing the entry; elapsed
wall-clock milliseconds are clamped to zero on backward movement and truncated
to seconds. A host-supplied listener bridge may forward to `onEviction`. With
policy active the coordinator decides `RETAIN` for count >= L1 threshold;
otherwise `DEMOTE` to `STORAGE_WARM` only when age is strictly greater than
`hot_zero_access_days * 86400`; otherwise `DEFER`. No destination or a
stopped/full queue records failure, but the callback returns `void`. A worker
later reads the source by key, writes the destination and invalidates the
source. The callback carries neither value nor version and does not wait for
the worker: the cache may erase or change that key before the read/invalidation.
`RETAIN` is only a coordinator decision label, not a veto of cache erasure.
The event path's strict `>` comparison treats a zero threshold as zero seconds,
whereas the policy's inline storage age helper treats zero as disabled; other
policy predicates use `>=` at the age boundary.
The host owns listener lifetime, and unregistering a listener alone is not
proof that a cache callback which already copied its raw pointer has finished.

**Storage observation → decision → asynchronous copy, if a host wires it.**
[`TieredStorageManager::get`](../storage/tiered_storage.cpp) emits warm/cold
events with key, tier, count and a wall-clock duration since write. Its tracked
fast path snapshots before `recordRead`, so that event count precedes the
current read; its fallback snapshots after the read. The migration cycle emits
`L2_EPISODIC` for a warm-storage entry and uses time since last read instead.
`onHotAccess` compares count >= storage threshold, ignoring both the event
window and configured `storage_promotion_window`; cold goes to warm only if
warm is registered, otherwise to L3, and other source tiers target L3. A
registered target yields an asynchronous copy, retaining the source. It does
not return a decision to the listener caller. Storage's independent migration
cycle also applies its own size and age rules; a coordinator policy update does
not update those rules.

**Explicit requests and result lifetime.** `promoteAsync(key, from, to, size)`
validates inputs and queue admission, then returns a future of `PromotionResult`;
it does not evaluate the age policy. `planDemotion` stores a one-shot,
process-local plan by `plan-N`; `executeDemotion` removes it before synchronous
I/O and returns `nullopt` for unknown/consumed IDs or a success/failure result.
The plan's declared 600-second grace and scheduled time are not checked by
`executeDemotion`; its standalone executable-time helper is unused. Transfer
reads a string value then puts it before optional invalidation, without
version/CAS or per-key serialization. Thus the mutex protects coordinator
containers, not a cross-adapter snapshot; concurrent updates and transitions
need explicit adapter/host reconciliation. Event decision records and worker
completion records use separately generated correlation IDs. Plans, policy,
metrics and transition history are process-local; there is no restart recovery
in this module. See [`promotion_demotion.h`](../../include/access_model/promotion_demotion.h)
and [`promotion_demotion.cpp`](promotion_demotion.cpp).

**Source-based cost risks, not measurements:** event evaluation, logging and
key-metric maintenance run under one coordinator mutex; when the 10,000-key
retention bound is full, a new key scans retained entries for the oldest, and
transition retention erases from the front of a vector. Storage `get` copies a
tracker snapshot and may do so again on fallback. Their workload impact and
adapter latency remain unmeasured; no benchmark or runtime test was run here.

**Target:** Document and compose each tier provider explicitly without
confusing this data-placement module with caller authorization. See
[ROADMAP.md](ROADMAP.md) and the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Datenfluss

1. A listener event provides a key and source tier; policy selects a target.
   An explicit request instead supplies source and destination and bypasses
   event-policy evaluation.
2. Qualifying event work and explicit promotions use bounded queue admission;
   explicit planned demotions execute synchronously when the host calls
   `executeDemotion`.
3. The executing thread calls source `get()` and destination `put()`. For
   demotion, source invalidation follows only after destination placement succeeds.
4. The coordinator records success/failure counters, latency, and a bounded
   transition record; callbacks themselves have no result channel.

## Sequenz (kritischer Ablauf)

```mermaid
sequenceDiagram
    participant Host as Embedding host
    participant C as AccessCoordinator
    participant S as Source AccessTier
    participant D as Destination AccessTier
    Host->>C: initialize, configure policy, start
    Host->>C: request demotion(key)
    C->>C: create one-shot plan
    Host->>C: execute demotion(plan_id)
    C->>C: consume plan
    C->>S: get(key)
    S-->>C: value or error
    C->>D: put(key, value)
    D-->>C: write result
    alt destination write succeeded
        C->>S: invalidate(key)
        S-->>C: invalidation result
    end
    C-->>Host: result and observable metrics
```

Kurzinterpretation: The source is not invalidated until the destination write
has succeeded. Because the adapters are independent, this ordering reduces
loss risk but cannot provide atomic cross-tier movement.

## Fehlerpfade und Resilienz

- Initialization rejects empty/incomplete registries, null or unhealthy
  adapters, unknown levels, and adapter/tier identity mismatches.
- Invalid policy changes throw `std::invalid_argument` without replacing the
  active policy.
- A full work queue rejects admission. Listener callbacks cannot return that
  result; inspect failure counters and transition history. Explicit promotions
  report failure through their future.
- Source read or destination write failure stops the transition. If destination
  placement succeeds but source invalidation fails, both copies may remain and
  the demotion reports failure; there is no cross-adapter rollback or retry.
- Shutdown drains accepted work and joins workers. A blocked adapter call can
  delay shutdown, so stop event producers and unregister listeners before
  destroying the coordinator.
- Transition history is limited to 1,000 records, and per-key metrics retain up
  to 10,000 recently touched keys. Neither is durable audit storage.

## Nicht-Ziele

- Atomic transactions, rollback, retry, or deduplication across tier backends.
- Adapter creation, persistent storage, listener ownership, or a runtime
  configuration-file parser.
- Durable audit logging or unbounded per-key/history retention.
- Frequency-based policy, per-key/tag policy overrides, or automatic adapter
  recovery.

## Verweise

- [`README.md`](./README.md) — build, setup, integration, and known limitations
- [`IMPLEMENTATION.md`](./IMPLEMENTATION.md) — source ownership and runtime contracts
- [`API.md`](./API.md) — caller-facing interfaces and error behavior
- [`RUNBOOK.md`](./RUNBOOK.md) and [`OPERATIONS.md`](./OPERATIONS.md) — diagnosis and recovery
- [`TRUST.md`](./TRUST.md) and [`SECURITY.md`](./SECURITY.md) — trust boundaries and controls
- [`ROADMAP.md`](./ROADMAP.md) — delivery status and remaining evidence
- [`../../docs/architecture/UNIFIED_ACCESS_MODEL.md`](../../docs/architecture/UNIFIED_ACCESS_MODEL.md)
- [`../../docs/architecture/CACHE_STORAGE_INTEGRATION.md`](../../docs/architecture/CACHE_STORAGE_INTEGRATION.md)
- [`../cache/ARCHITECTURE.md`](../cache/ARCHITECTURE.md) and [`../storage/ARCHITECTURE.md`](../storage/ARCHITECTURE.md)

**AI provenance:** Exact model backend not verifiable from final document text alone.
