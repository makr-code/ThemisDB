---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-17"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Architecture - Updates Module

The Created date records this metadata declaration; the pre-existing document
had no Created field, so it is not a claim about its original creation.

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
| hardware telemetry | Server startup starts the run-scoped reporter after readiness unless `updates.telemetry.enabled: false`; see [operations](OPERATIONS.md) for payload and cadence. |

## Source-traced update lifecycle (2026-12-04)

This is a source analysis, not an executed install or restart. The
[developer wiki](../../ai_context/developer_llm_wiki/UPDATES.md) is a secondary
orientation; its incremental snapshot is not proof of this worktree.

### Manifest and full-file apply

1. A deployment supplies a shared `RocksDBWrapper` and verifier to
   [`ManifestDatabase`](manifest_database.cpp); it uses column families
   `release_manifests`, `file_registry`, `signature_cache`, and
   `download_cache`, or the default family if initialization fails. Manifest
   JSON is keyed by `version`; file records by `path:version`; cached download
   locations by `version:path`. `storeManifest` writes the manifest via
   `getRawDB()->Put(rocksdb::WriteOptions())` while holding `cf_mutex_`, then
   calls `storeFile`, which locks that same non-recursive mutex: a nonempty
   file list attempts an invalid self-lock after the manifest Put, so the call
   can block instead of completing. The raw write uses fresh RocksDB options,
   not the wrapper's configured write options. If a `storeFile` call returns
   false, `storeManifest` only logs a warning and can still return true; the
   manifest and file records have no single atomic publication outcome. Tests
   call this API, but the
   inspected production sources have no manifest-ingest caller
   ([fixtures](../../tests/test_manifest_database_file_deletion.cpp)).
2. [`ReleaseManifest`](../../include/updates/release_manifest.h) carries version,
   tag, file vector, build metadata, dependencies, `min_upgrade_from`, and
   `schema_version` (default 1). A `ReleaseFile` has path, type, SHA-256,
   size, platform, architecture, permissions, URL and metadata. No typed
   package/component/edition identity exists in this contract. The parser
   defaults missing fields; download/apply iterate every file without selecting
   platform or architecture, and do not enforce schema-version or dependency
   compatibility. These fields do not establish RocksDB data-schema
   compatibility; schema migration is a separate API.
3. The [handler](../server/hot_reload_api_handler.cpp) maps POST
   `/api/updates/download/{version}` and `/apply/{version}` to the injected
   engine; apply accepts JSON `verify_only`, default false, including on parse
   errors. Construction and live route registration were not established;
   the [handler fixture](../../tests/test_hot_reload_api_handler.cpp) only
   exercises invalid identifiers with null dependencies. Separately,
   [`TenantUpdateScheduler`](tenant_update_scheduler.cpp) borrows an engine
   and calls apply after an eligibility/consent check; tenant ID does not alter
   the engine's install directory. Coordinated, canary and blue/green
   controllers also call this engine, but their existence does not prove a
   deployment host invokes them.
4. `downloadRelease(version)` gets the pre-existing manifest by version,
   verifies it through the database, and stages each URL at
   `<download_directory>/<version>/<path>`, checking hash and size.
   CURL is build-gated and has a 300-second timeout per file; without CURL a
   cache miss fails. The loop is sequential and has no engine cancellation.
   A valid cached file at a different path is accepted without copying it to
   the staging path. [`applyHotReload`](hot_reload_engine.cpp) separately
   verifies existing files under `<download_directory>/<manifest.version>`;
   missing files are warnings, even for `verify_only`. Actual apply reads
   `<download_directory>/<requested version>/<path>` and fails on absence.
   Thus cache success, verification success and install readiness differ.
   Compatibility only compares parsed current/target versions and a parseable
   minimum; it does not bind package, platform, edition or schema.
5. Apply reads the current version from the injected checker config, not an
   installed-version registry. With backup enabled it copies existing target
   files to `<backup_directory>/<rollback_id>/<path>`, then writes
   `rollback.json` containing `rollback_id`, numeric `timestamp`, and
   `files:[{"path":...}]`; a backup failure returns an empty ID but apply
   proceeds. For each file it copies staged bytes to `<install>/<path>.tmp`
   and calls `filesystem::rename` to the destination. This is per-file, not
   a package transaction; replace-existing and running-executable behavior
   depend on host/filesystem and are not proven by this source. There is no
   process restart or plugin activation in this path. `Config::dry_run` is
   declared but not consulted here; the separate `verify_only` argument is.
   Success does not update the checker version.
6. On missing source, replacement or health failure the engine attempts file
   rollback if an ID exists, but ignores its boolean. Rollback copies only
   backup files that exist; files absent before install are not removed, and
   absent backup files are skipped. The handler's failure response omits
   `files_updated`, `rollback_id` and `health_check_failed` even though the
   engine result can contain them. The rollback-list reader requests a string
   timestamp although the writer stores a number; a type error is caught and
   the point is skipped. The optional history logger stores a JSON
   array of actor, timestamp, from/to version, event type, success and error;
   it reloads and rewrites that whole array on each record, with errors logged
   rather than returned. The health-failure branch does not record an update
   history entry. Large histories therefore create source-visible linear
   memory/I/O per record, not a measured performance result.

### State journal and coordinated rollback are separate

[`UpdateStateMachine`](update_state_machine.cpp) is not composed into the
above apply path. Its optional JSON-lines journal entries have `from_state`,
`to_state`, `version`, `message`, `timestamp`; checkpoints separately store
`id`, `state`, `version`, `description`, `timestamp`. Transitions update
memory then append, and append/open failure does not change the returned
transition result. Construction reads valid lines and sets an in-flight flag
and version for a last non-IDLE/non-FAILED entry; it does not restore the
actual state or reconcile installed files. A checkpoint rollback changes state
and version, not bytes. No journal entry binds a backup ID to individual
replacement progress. The coordinated manager retains a local rollback ID
only after engine success; on failed apply it can mark the node rolled back
before calling rollback, ignore that result and count a rollback even with no
ID ([implementation](coordinated_update_manager.cpp)). Neither status proves
restoration or process restart.

### Direct delta API, not an established host route

The [`DeltaUpdateEngine`](delta_update_engine.cpp) registry is in-memory and
keyed by `(from_version,to_version)`. A `FileDelta` supplies relative path,
base/target hashes, patch URL/size, target size, algorithm and optional
ordering dependencies. The caller must stage `<download>/<path>.patch`;
apply checks a supplied base hash, reconstructs `<path>.patched`, checks
supplied target hash/size, then renames that file from download directory to
install directory. Different volumes or OS replacement behavior can make
rename fail. Failures add paths to `files_fallback` while other files remain
patched; `success=true` with fallbacks means the caller must perform full
download, not that it happened. The path has no file-backup or state-journal
composition and is not thread-safe. It reads base and reconstructed bytes
into memory, potentially multiple times; no benchmark or bound is inferred.
The discovered callers are direct [tests](../../tests/test_binary_delta_patches.cpp),
not proof that the hot-reload handler uses deltas.

The focused follow-ups [ULF-1 through ULF-4](ROADMAP.md#update-lifecycle-contract-follow-up)
are proposed targets, not implemented guarantees.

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
