# Architecture - Updates Module

<!-- Status: current | validated: 2026-05-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->
<!-- AI_Used: true | AI_Models: unknown | AI_Contributor: GitHub Copilot | Human_Review: false | Human_Author: unknown -->
<!-- Exact model backend not verifiable from final document text alone. -->

## Overview

The updates module composes update state management, release manifest and delta-pipeline behavior, migration and rollout control, and scheduling/notification/telemetry integration into a bounded subsystem.

## Provider / consumer boundary

- **Provides:** [`HotReloadEngine`](../../include/updates/hot_reload_engine.h)
  supplies download, verify, file apply and rollback results;
  [`UpdateStateMachine`](../../include/updates/update_state_machine.h)
  tracks transitions and optional journal state.
  [`TenantUpdateScheduler`](../../include/updates/tenant_update_scheduler.h)
  decides eligibility, not installation. The
  [server handler](../server/hot_reload_api_handler.cpp) calls manifest and
  reload operations on injected shared pointers, but its production
  construction and routing were not found in the inspected source; its
  existence or inclusion in a build does not prove an exposed endpoint.
  Server diagnostic emitters are separate consumers.
- **Consumes:** The engine holds shared manifest database and update-checker
  dependencies; it uses configured filesystem locations and optional progress
  and health callbacks. Manifest verification requires trust material and
  signature/hash verification
  ([implementation](manifest_database.cpp)). Coordinated updates borrow the
  deployment's topology and wait/signal callbacks
  ([interface](../../include/updates/coordinated_update_manager.h)); they are
  not consensus or remote rollback. Cluster updates invoke supplied node
  callbacks; without a node-update callback the
  [implementation](cluster_update_manager.cpp) defaults to no-op success, as
  the [fixture](../../tests/test_distributed_cluster_updates.cpp) explicitly
  demonstrates. This is not a completed deployment.
- **Contract:** Filesystem privileges and trusted update artifacts do not
  provide caller authentication, tenant authorization or plugin execution
  isolation. Tenant policy and consent are scheduling decisions, not identity
  checks; callers must enforce authorization and scope. No loaded plugin is
  established by a manifest, handler, or file replacement. A cluster cancel
  is checked between nodes and before applying a node, not an interrupt of an
  in-flight callback; a new run resets the flag. Results may contain partial
  node/file progress. File replacement is per file, not a cluster-wide
  transaction; backup/history are configurable and journal detection is not
  automatic recovery. In
  [apply](hot_reload_engine.cpp), rollback return values are not checked on
  failure, including the health-check failure path; do not infer restoration
  from its message. The focused health-check
  [tests](../../tests/updates/test_updates_production.cpp) override apply and
  rollback, so are simulations rather than real filesystem recovery proof.
  Serialize concurrent updates as required by the coordinated interface.
- **Target:** Proposed work on no-op cluster success and recovery reporting,
  and the server apply-request boundary, is tracked in the
  [roadmap](ROADMAP.md#provider-boundary-follow-up). Optional build/test
  registration is described by
  [`tests/updates/CMakeLists.txt`](../../tests/updates/CMakeLists.txt) and
  [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt); registration alone
  establishes neither execution nor readiness.

## Main Execution Planes

1. State and manifest plane
- update state machine, manifests, config, and history behavior

2. Patch and migration plane
- delta engine, schema migration, build verification, and dependency behavior

3. Rollout and operations plane
- cluster/coordinated update, canary/blue-green, scheduler, health-check, and telemetry behavior

## Core Contracts

| Contract | Behavior |
|---|---|
| state contract | explicit transitions; checkpoint state and file rollback are separate |
| manifest contract | explicit manifest serialization and validation behavior |
| patch/migration contract | delta and schema operations with API-specific failure handling |
| rollout contract | local rollout state and caller-supplied coordination and health checks |

## Failure Semantics

- Invalid transitions are rejected; file rollback failure is not always
  propagated by the apply path.
- Manifest and patch operations report failures through their respective APIs;
  inspect partial state before retrying.
- Migration, rollout and preflight outcomes depend on their specific operation
  and injected callbacks; do not assume cluster-wide atomic recovery.

## Sourcecode Verification (Module: updates/architecture)

- Verified files:
  - src/updates/update_state_machine.cpp
  - src/updates/release_manifest.cpp
  - src/updates/delta_update_engine.cpp
  - src/updates/in_place_schema_migrator.cpp
  - src/updates/schema_migration.cpp
  - src/updates/coordinated_update_manager.cpp
  - src/updates/cluster_update_manager.cpp
  - src/updates/preflight_health_check.cpp
  - src/updates/canary_rollout.cpp
  - src/updates/blue_green_deployment.cpp
- Verified architecture claims:
  - state/manifest + patch/migration + rollout/operations plane split
  - explicit failure boundaries for state, patch, migration, and rollout faults
  - module-local ownership of update behavior
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `server` | `include/updates/hot_reload_engine.h`, `include/updates/manifest_database.h`, `include/updates/updates_diagnostic_emitter.h` | Hot-reload handler calls injected update objects; live routing and plugin/config reload are not established. Async job, changefeed, entity handlers, and rate limiter emit update diagnostics (`include/server/hot_reload_api_handler.h`, `src/server/async_job_api_handler.cpp`, `src/server/changefeed_api_handler.cpp`, `src/server/entity_api_handler.cpp`, `src/server/rate_limiter_v2.cpp`). |
