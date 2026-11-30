---
Author: "ThemisDB Team"
Created: "2026-09-21"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Execution Module — Architecture

## Kontext

The execution module provides in-process primitives for bounded admission and
bounded task dispatch. They can be composed by a host consumer, but are not
currently wired into the server request path: `HttpServer` constructs and tears
down the primitives without submitting request work or implementing a
scheduler-to-pool handoff.

It is currently composed of:

1. `themis::execution::QueryScheduler` — admits work into a deadline-ordered queue.
2. `themis::resource::WorkStealingThreadPool` — runs submitted work on a fixed set of worker threads.

Despite the thread-pool type name, the live implementation currently operates as a **central-queue worker pool**. Per-thread queues exist only as reserved internal structure for future work-stealing work.

**Design Principles:**

1. **Bounded Admission:** callers must supply finite timeouts when waiting for queue capacity.
2. **Deterministic Ordering:** scheduler dequeue order is earliest-deadline-first with FIFO tie-breaking by query id.
3. **Fail-Closed Overload Handling:** low-priority scheduler entries are rejected once the shed threshold is reached; post-shutdown submissions are rejected.
4. **Graceful Teardown:** both execution primitives wake blocked waiters during shutdown and stop accepting new work.
5. **Minimal Shared State:** metrics are maintained in-memory behind small critical sections and atomics.

## Komponenten

### QueryScheduler

**Public surface:** `include/execution/query_scheduler.h`

**State:**
- `queue_`: `std::priority_queue<QueryEntry, ..., EarliestDeadlineFirst>`
- `pending_deadlines_`: maps query id to deadline for later SLA-completion accounting
- `count_high_`, `count_medium_`, `count_low_`: metric-only depth counters

**Behavioral contract:**
- `enqueue()` waits for `queue_.size() < max_queue_depth` until timeout.
- `enqueue()` rejects an empty callable, undefined priority, or negative SLA
  before waiting for capacity.
- `enqueue()` assigns a new id, records the deadline, and returns that id on success.
- `dequeue()` waits for non-empty queue until timeout, then pops the earliest deadline entry.
- `reportCompletion()` counts a completion only for an accepted id that has not
  already been reported, and classifies whether it met the recorded deadline.
- `shutdown()` flips the shutdown flag and wakes enqueue/dequeue waiters.

**Important live-implementation notes:**
- `urgent_window_ms` and `default_sla_ms` are stored in `Config` but unused today.
- The comparator does not inspect `SLAPriority`; a LOW-priority query with a shorter SLA can still dequeue before a HIGH-priority query.
- No automatic expiry removal or cancellation exists for stale queue entries.

### WorkStealingThreadPool

**Public surface:** `include/execution/thread_pool_manager.h`

**State:**
- `dispatch_queue_`: central queue of pending `WorkItem`s
- `workers_`: worker threads created during construction
- `queued_count_`, `completed_`, `failed_`: atomically updated counters
- `latency_samples_us_`: bounded in-memory sample buffer used for p50/p99 snapshots

**Behavioral contract:**
- Construction pre-allocates per-thread queue objects up to `max_threads` and spawns exactly `min_threads` workers.
- `submit()` waits for queue capacity and then pushes into the shared dispatch queue.
- `tryGetWork()` currently reads **only** from `dispatch_queue_`; reserved per-thread queues are not yet a live data path.
- `workerLoop()` waits up to `idle_timeout_ms` for new work, executes it, and records completion/failure latency.
- `shutdown()` rejects new work, waits up to the drain timeout, then wakes and
  joins workers. Workers finish accepted queued work before exiting; running
  callables are not interrupted, so joining may exceed the timeout.

**Important live-implementation notes:**
- There is no elastic worker growth or shrinkage during steady-state execution.
- `idle_timeout_ms` is a wake-up cadence, not an idle-worker retirement threshold.
- `waitAll()` observes queue emptiness plus pending count; it does not inspect whether client code has externally observed the task side effects yet.

## Schnittstellen

### Provider / consumer boundary

**Provides:** [`QueryScheduler`](../../include/execution/query_scheduler.h)
provides bounded admission/dequeue and completion accounting;
[`WorkStealingThreadPool`](../../include/execution/thread_pool_manager.h)
provides bounded task submission and owns worker threads.
[`HttpServer`](../server/http_server.cpp) constructs and shuts down both
behind `THEMIS_EXECUTION_MODULE`, but the inspected request path does not
submit work or connect them.

**Consumes:** A host supplies callables and owns their captured dependencies;
it must handle timeout/rejection and report completion. Shutdown drains
accepted work but cannot interrupt a running callable, so joining may exceed
the requested timeout. The primitives do not authenticate or authorize work.
The [roadmap](ROADMAP.md) tracks real host integration, cancellation and
performance evidence; [tests](../../tests/execution/) are not a current pass.

| Interface / File | Role |
|---|---|
| `include/execution/query_scheduler.h` | Public API for deadline-ordered query admission, dequeue, and SLA metrics |
| `src/execution/query_scheduler.cpp` | Scheduler implementation with queue-depth backpressure and low-priority shedding |
| `include/execution/thread_pool_manager.h` | Public API for bounded task submission, drain/wait, statistics, and shutdown |
| `src/execution/thread_pool_manager.cpp` | Fixed-size worker pool implementation backed by a central dispatch queue |
| `include/server/http_server.h` | Instantiates both execution primitives under `THEMIS_EXECUTION_MODULE` |

## Datenfluss

The following diagram shows a possible host-owned composition, not a live
`HttpServer` request flow:

```mermaid
flowchart TD
    HS["HttpServer"] -.->|"construct / teardown only"| QS["QueryScheduler"]
    HS -.->|"construct / teardown only"| TP["WorkStealingThreadPool"]
    IL["Optional host consumer\n(not wired by HttpServer)"] -->|"enqueue(fn, priority, sla_ms, timeout)"| QS
    QS -->|"dequeue() → QueryEntry"| IL
    IL -->|"optional submit(task, timeout)"| TP
    TP -->|"task execution / metrics"| IL
```

**Kurzinterpretation:** A host consumer may enqueue and dequeue scheduler entries
and optionally submit work to the pool. `HttpServer` currently only constructs
and tears down these primitives; it does not implement this flow.

## Sequenz (kritischer Ablauf)

The following sequence illustrates a possible consumer-owned composition; it is
not the current `HttpServer` request path:

```mermaid
sequenceDiagram
    participant C as Optional host consumer
    participant QS as QueryScheduler
    participant IL as Integration Layer
    participant TP as WorkStealingThreadPool

    C->>QS: enqueue(fn, LOW, sla_ms=500, timeout_ms=100)
    QS-->>C: query_id (or 0 if shed/timeout)
    QS->>IL: dequeue() → QueryEntry (EDF order)
    IL->>TP: submit(task, timeout_ms=200)
    TP-->>IL: true (queued) or false (queue full/shutdown)
    TP->>TP: workerLoop() executes task
    IL->>QS: reportCompletion(query_id)
    QS->>QS: record on_time or late metric
```

**Kurzinterpretation:** Admission and execution are separated. Overload at the scheduler sheds LOW-priority work before it reaches the pool. Overload at the pool returns `false` to the integration layer.

## Fehlerpfade und Resilienz

| Failure case | Current behavior |
|---|---|
| scheduler full before caller timeout | `enqueue()` returns `0` after timeout |
| invalid scheduler input | empty callable, undefined priority, or negative SLA returns `0` |
| scheduler shut down | `enqueue()` returns `0`; `dequeue()` returns `false` once the queue is empty |
| scheduler overload beyond shed threshold | incoming LOW-priority item is rejected and `total_shed_` increments |
| thread-pool queue full before caller timeout | `submit()` returns `false` |
| task throws exception | worker catches the exception, increments `failed_`, and continues servicing later work |
| invalid pool input/configuration | empty callable is rejected; non-positive `idle_timeout_ms` throws `std::invalid_argument` at construction |
| thread-pool shutdown | new submissions are rejected; accepted queue items finish before workers exit; a stuck callable can block join indefinitely |

**Concurrency model:**

- `mutex_` protects scheduler queue contents, per-priority counters, latency sums, and deadline map updates.
- `enqueue_cv_` / `dequeue_cv_` wake blocked producers and consumers respectively.
- `dispatch_mutex_` protects the thread-pool `dispatch_queue_`.
- `capacity_cv_` / `dispatch_cv_` wake blocked submitters and workers respectively.
- `latency_mutex_` protects the rolling latency sample buffer.

## Nicht-Ziele

- distributed query ownership, remote queue handoff, or sharded execution
- cooperative cancellation or deadline-based eviction of queued work
- priority inheritance, starvation prevention buckets, or learning-based reprioritization
- dynamic runtime thread-count management
- automatic SLA-expiry removal for already-queued entries
- per-worker deque population and active work stealing (reserved for future work)

## Verweise

| Module | Integration point | Current state |
|---|---|---|
| `server` | `include/server/http_server.h`, `src/server/http_server.cpp` | Instantiates `QueryScheduler` and `WorkStealingThreadPool` under `THEMIS_EXECUTION_MODULE` |
| execution-focused tests | `tests/execution/test_execution_engine.cpp`, `tests/execution/test_execution_performance.cpp`, `tests/execution/test_query_compilation.cpp` | Registered focused scheduler behavior and metrics coverage |
| broader integration tests | `tests/integration/test_load_balancing.cpp`, `tests/integration/test_resource_pooling.cpp` | Legacy integration suites also cover unrelated load-balancing and pooling behavior |
| stress / benchmark artifacts | `tests/execution/test_execution_highcardinality_stress.cpp`, `benchmarks/execution/bench_execution_dedicated_gates.cpp` | Both use local queue/pool models and are not production-runtime evidence |

- [`README.md`](README.md) — module overview, quickstart, and known limitations
- [`ROADMAP.md`](ROADMAP.md) — delivery status and phased plan
- [`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md) — planned upgrades
- [`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) — benchmark-linked targets
- [`PRODUCTION_REQUIREMENTS.md`](PRODUCTION_REQUIREMENTS.md) — deployment configuration
