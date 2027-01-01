# SH-REPAIR-01 implementation plan

## Scope

Implement deterministic `ShardRepairEngine` drain-and-join shutdown for the
open repair-worker lifetime roadmap item without changing the engine's
borrowed-dependency public constructor.

## Planned files

- `include/sharding/shard_repair_engine.h`
- `src/sharding/shard_repair_engine.cpp`
- `src/server/shard_repair_api_handler.cpp`
- `tests/test_sharding_repair.cpp`
- `tests/sharding/CMakeLists.txt`
- `src/sharding/ROADMAP.md`
- `src/sharding/README.md`

## Invariants

1. Requests admitted before shutdown remain durable in the in-process job
   registry and are drained to a terminal result before `stop()` returns.
2. Once stopping begins, new requests are rejected rather than reported as
   queued.
3. `stop()` waits for scan callbacks, scan-band tasks, and repair callbacks;
   no worker or pool task is detached.
4. `start()` and `stop()` are idempotent and serialized, including restart
   after a completed stop.
5. The host keeps repaired dependencies alive until the unbounded join
   completes; destruction follows the same stop contract.
6. The shard-repair HTTP handler reports 503 while lifecycle state is
   `Stopping`, including an active callback blocking `stop()`.

## Verification

- Run the changed-scope plan-only command.
- Build `test_rs_repair_parallelisation_focused`.
- Run the exact focused CTest `RSRepairParallelisationFocusedTests`.
- Run lifecycle-specific GoogleTest filters directly if narrower diagnosis is
  required.
- Exercise the production `ShardRepairApiHandler` directly with a live HTTP
  request during a blocked stopping transition.
- Record only commands and outcomes actually observed.

## Verification completed

- Windows Debug target `test_rs_repair_parallelisation_focused` built
  successfully in `F:\CopilotSessionBuilds\ThemisDB` with the sharding module
  enabled.
- `RSRepairParallelisationFocusedTests` passed (1/1 CTest, 43.82 seconds).
- The direct six-test lifecycle filter passed blocked repair/scan/destruction,
  drain, rejection, wakeup, and idempotent restart checks.
- The production `ShardRepairApiHandler` transition test passed: a callback
  blocked `stop()`, POST `/v1/admin/repair` returned HTTP 503 with
  `stopping or stopped`, and shutdown then completed after callback release.
- The initial worktree plan exceeded the repository's default 20-test cap
  because unrelated dirty files were present; the plan-only command completed
  with `-MaxTests 30`, and validation remained narrowed to the repair target.

## Out of scope

- Anti-entropy inventory completeness (SH-REPAIR-02).
- Cancellation of caller callbacks.
- Production test doubles, fallbacks, compatibility aliases, or detached
  workers.
