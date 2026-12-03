---
Author: ThemisDB Team
Created: 2026-10-31
Last Updated: 2026-12-03
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
Source level: 1
SOT domain: module-behavior
Canonical references: include/scheduler/task_scheduler.h; include/scheduler/scheduler_api_contract.h; src/scheduler/*.cpp
Related issue: #7376; DOC-WEEKLY-2026-W44
---

Exact model backend not verifiable from final document text alone.

# Scheduler Module Architecture

## Scope and source layout

The scheduler implementation is split across task lifecycle/execution, coordination
and adapter, retention, trigger, audit, result, and anomaly components. The public
declarations are in `include/scheduler/`; implementations are in `src/scheduler/`.
The contracts below describe source-visible behavior, not a distributed-systems
guarantee or production-readiness certification.

| Surface | Canonical implementation | Source-visible responsibility |
|---|---|---|
| `TaskScheduler`, `ScheduledTask` | `task_scheduler.cpp` | Task registration, validation, execution, scheduling, stats, and optional persistence/observability integrations |
| `DistributedTaskCoordinator` | `distributed_task_coordinator.cpp` | Leadership callbacks and activation/deactivation of a local `TaskScheduler` |
| `ExternalSchedulerAdapter` | `external_scheduler_adapter.cpp` | Conversion to/from supported external scheduler representations and status-related operations |
| `HybridRetentionManager` | `hybrid_retention_manager.cpp` | Scheduled time-series retention stages |
| `EventTrigger` | `event_trigger.cpp` | Changefeed filtering, condition checks, debounce, and callback circuit-breaker state |
| `TaskAuditManager`, audit event types | `task_audit_manager.cpp`, `task_audit_event.cpp` | Audit/security event recording, queries, serialization, and related configuration |
| `TaskResultStore` | `task_result_store.cpp`, `task_execution_result.cpp` | Result serialization and per-task result storage/retrieval |
| `TaskAnomalyDetector` | `task_anomaly_detector.cpp` | Per-task statistics, anomaly metrics, and optional callback delivery |

These are separate classes and integration surfaces. `DistributedTaskCoordinator`
attaches a shared execution gate to its `TaskScheduler`; immediate, scheduled, and
DAG dispatch are denied while that gate is closed. Standalone schedulers without
an attached coordinator remain local.

## Provider / consumer boundary

- **Provides:** [`TaskScheduler`](../../include/scheduler/task_scheduler.h)
  registers tasks/functions and executes tasks; real callers include the
  [maintenance orchestrator](../maintenance/database_maintenance_orchestrator.cpp)
  and [HTTP task handler](../server/task_scheduler_api_handler.cpp). The
  [server](../server/http_server.cpp) constructs and starts a local scheduler;
  this does not establish that it constructs a distributed coordinator.
- **Consumes:** a required non-null `QueryEngine*`, optional changefeed,
  audit logger and result storage; a
  [`DistributedTaskCoordinator`](../../include/scheduler/distributed_task_coordinator.h)
  separately accepts non-owning scheduler/coordinator pointers and attaches a
  shared execution gate. Scheduler sources are HTTP-build-gated as described
  below; test registration alone is not deployment evidence.
- **Contract:** dependencies must remain valid while used; result storage must
  outlive the scheduler. Destruction calls `stop()`: its 30-second polling
  window is followed by thread joins, so it is not a bounded shutdown
  ([implementation](task_scheduler.cpp)). `stop()` joins tracked scheduled/CDC
  workers, but synchronous caller-thread `executeTaskNow()` calls are not
  tracked or cancelled. Callers must keep the scheduler and dependencies alive
  and quiesce manual executions before destruction. The shared gate closes on
  coordination loss, not as proof of end-to-end exactly-once effects. Route
  authorization and scheduler request-context permissions are separate checks.
  If sandbox launch fails, `executeFunction` logs a warning and executes
  without it; isolation
  is therefore not guaranteed. Production-path coordination tests and
  representative performance evidence remain open.
- **Target:** use direct typed composition and prove lifecycle, failure,
  authorization and sandbox policies via the [roadmap](ROADMAP.md); avoid
  adding a generic provider wrapper or unmeasured performance promises.

## Error and failure behavior

`include/scheduler/scheduler_api_contract.h` declares `SchedulerError` values
0 and 8400–8407. Its `isSchedulerFailClosed()` helper returns true only for
`kCoordinationError` and `kInternalError`. That enum is not a universal return
type for scheduler operations: for example, `executeTaskNow` reports authorization,
rate-limit, and missing-task failures as JSON, while registration validation can
throw exceptions.

| Path | Verified behavior |
|---|---|
| Task registration | Checks `task:register`, validates applicable task fields, and can throw for invalid input. Conflicting re-registration is rejected. |
| Immediate execution | Checks `task:execute`, applies the execution rate limiter, looks up the task, serializes same-task execution with a per-task lock, and checks the distributed execution gate before dispatch. |
| Result retention | `TaskResultStore::store` returns `kRetentionLimitExceeded` when the configured positive per-task cap is already full. The post-write prune is a safety net, not the normal full-capacity policy. |
| Event conditions | Construction and updates reject malformed predicates, unknown fields, and unsupported operators. Runtime parser/evaluator errors reject the event. |
| Anomaly reporting | The detector returns metrics and can queue callbacks when configured. `TaskAuditManager` also has a separately configured anomaly callback. Neither is represented by a universal `kAnomalyDetected` execution result. |

Distributed dispatch is denied when the shared coordinator gate is closed. The
gate is lifetime-safe and is closed on leadership loss, heartbeat failure, and
coordinator shutdown; standalone scheduler instances have no distributed gate.

## Functional lifecycle: observed host paths

The following are distinct activation paths, not a claim that this scheduler
owns every job registry. The HTTP server creates its local scheduler with
`persist_tasks=false`, passes the storage-backed query engine and changefeed,
and starts it; result storage is also disabled by the default config despite
the storage pointer ([host](../server/http_server.cpp),
[defaults and types](../../include/scheduler/task_scheduler.h)).

1. **HTTP task → interval/cron AQL or registered function.** The
   [handler](../server/task_scheduler_api_handler.cpp) parses JSON into
   `ScheduledTask` and returns `{"status":"created","id":...}` after
   registration. The task ID is supplied or derived from name, AQL hash, or
   function name; there is no task revision or durable occurrence ID in this
   path. Duplicate registration compares selected fields, not every field.
   The registry holds shared task objects; a tick scans enabled, non-running
   entries, selects up to available tick slots, then starts one thread per
   selected entry. Interval due time starts at registration and advances from
   completion; cron dispatch checks whether **current local wall-clock minute**
   matches, not whether `next_run` is due. There is no recorded cron occurrence
   claim: a fast task can run more than once in the same matching minute, and
   a missed minute is not replayed. Clock adjustment, downtime and tick phase
   therefore matter ([scheduler](task_scheduler.cpp),
   [cron parser](../utils/cron_parser.cpp)). AQL goes to `QueryEngine`; a
   function name resolves to a registered `json -> json` callback.
2. **HTTP task → manual execution.** The same handler calls
   `executeTaskNow(id)` synchronously. Permission, rate limit, lookup,
   per-ID lock and optional coordination gate precede callback/AQL invocation;
   this path does not check `enabled` or the scheduler's running flag. A normal
   JSON return is scheduler success; exceptions drive retry and ultimately an
   `{"error":...}` result. The handler treats any returned object containing
   `error` as an error even if the scheduler counted it as a success.
   The caller receives the callback result, not a durable delivery receipt.
3. **Maintenance schedule → cron → domain handler.** The
   [server](../server/http_server.cpp) starts
   `DatabaseMaintenanceOrchestrator` with the scheduler pointer only, so its
   optional schedule store is absent in this host. In other compositions a
   supplied `IStorageEngine` saves `MaintenanceScheduleEntry` JSON by schedule
   ID before in-memory CRUD; the
   [store](../maintenance/maintenance_schedule_store.cpp) uses `put`, `del`
   and prefix scan. A schedule UUID maps to scheduler task/function ID
   `maintenance_schedule_<id>`; a callback creates a separate in-memory job
   UUID, looks up the current schedule, and calls `executeSchedule`, which
   snapshots the entry, guards concurrent schedule IDs and optionally takes a
   distributed lock. It invokes ordered domain handlers and records job
   `SUCCEEDED`, `FAILED`, `SKIPPED` or `CANCELLED`
   ([orchestrator](../maintenance/database_maintenance_orchestrator.cpp)).
   `triggerNow` is a separate detached-thread path, not a scheduler dispatch.
   Cancellation is checked between handlers, not an interruption of an active
   handler; final schedule summary can still report success/failure after
   cancellation during the final handler. Job records and execution progress
   are not restored by the schedule store.

Scheduled execution retries exceptions, not returned error/status JSON; a
maintenance callback returning a failed, skipped or missing-schedule JSON can
therefore be counted as scheduler success without retry. A retry after a
side effect may repeat that effect: neither the per-ID process mutex nor the
optional coordinator gate fences a domain commit. The interval/cron path checks
the gate before taking the execution mutex, not at every retry or commit.
`timeout` uses a start time captured before the retry loop, so failed-attempt
time and backoff consume the same cumulative budget. Expiry is checked only
after a callback returns: this is not a per-attempt deadline, does not cancel
an active callback, and a later retry can begin after the budget expires.
SLA-breach reporting is advisory.

An optional fourth **trigger mechanism**, not a separately asserted host job,
uses the host-provided changefeed: an `EventTrigger` advances its in-memory
sequence before filtering and callback delivery, starts from the latest
sequence when initialized, and invokes a callback that starts an asynchronous
task. Callback return means dispatch, not completed domain work; filtered,
debounced, circuit-open, disabled or already-running events are not durable
task acknowledgements ([listener](event_trigger.cpp),
[dispatch](task_scheduler.cpp)). CDC dispatch bypasses the tick slot counter.
Its worker erases its own thread-map entry: if that entry is already installed
and still joinable, destruction of the thread object terminates the process;
if completion races insertion, cleanup and shutdown ownership differ.

The tick's pending count is a count of due entries rejected for lack of slots,
not a durable queue; selection happens before priority sorting. Repeated scans
and per-run threads are source-visible cost risks, not benchmark conclusions.
Selected shared task objects can outlive unregister; update mutates an existing
object and disable does not cancel an already selected run. The optional JSON
task-definition file omits occurrence/run progress, recomputes next times on
load, and logs save errors rather than returning them; it is not the optional
RocksDB result store. That store keys results by task ID and millisecond
timestamp, rejects writes at its configured positive limit, and its status is
ignored by execution. Same-ID same-millisecond writes can collide. No atomic
transaction connects domain side effects, schedule progress and result write
([persistence](task_scheduler.cpp), [result store](task_result_store.cpp)).
These observations motivate the bounded [lifecycle tasks](ROADMAP.md)
and do not assert exactly-once delivery or validated throughput.

## Concurrency and ownership

The headers declare synchronization primitives for individual components, and
the coordinator documents non-owning pointers to its scheduler and distributed
coordinator. This does not establish one global lock hierarchy or prove that all
public methods across all classes are thread-safe. Consult the class declaration
and implementation before adding cross-component locking or making ownership
assumptions.

## Build and test registration

- The main and modular CMake source lists guard the scheduler implementation
  files with `THEMIS_ENABLE_HTTP_SERVER`; `task_execution_result.cpp` is an
  exception, listed unconditionally in `cmake/ModularBuild.cmake`.
- `tests/scheduler/CMakeLists.txt` discovers `test_scheduler_*.cpp` and registers
  focused module tests. Several registered tests are scaffolds: the coordination
  failure fixture skips, and the burst/retention test contains simulated or
  placeholder cases.
- `benchmarks/scheduler/CMakeLists.txt` discovers `bench_*.cpp` when
  `THEMIS_BUILD_BENCHMARKS` is enabled. Some benchmark files measure stubs or
  generic thread-pool behavior rather than the production `TaskScheduler`.

See [the module overview](README.md), [API headers](../../include/scheduler/README.md),
[roadmap](ROADMAP.md), [security notes](SECURITY.md), and
[performance mapping](PERFORMANCE_EXPECTATIONS.md).
