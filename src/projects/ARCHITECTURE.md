---
Author: "ThemisDB Team"
Created: "2026-05-31"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Architecture - Projects Module

<!-- Status: current | validated: 2026-10-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The projects module composes lifecycle state management, immutable project snapshots, structural diff/merge behavior, template-driven project initialization, and bounded collaboration/audit support into a single project-domain subsystem.

## Main Execution Planes

1. Lifecycle and versioning plane
- `ProjectLifecycle` validates transitions and atomically writes lifecycle state
  and its transition record through a locked RocksDB transaction.
- FENCED mode acquires a persisted project lease with a monotonic epoch and
  validates it in the same transaction as the state mutation. Released,
  mismatched, or stale owners fail closed. Leases have no wall-clock expiry:
  explicit force-acquire records a reason and actor and advances the epoch.
- `getAuditTrailChecked()` exposes complete, degraded, and unavailable reads;
  malformed records are counted and storage scan failures are not hidden.
- `ProjectVersioning` captures project document metadata, stores snapshot metadata/content, and checks its SHA-256 checksum on restore.

2. Diff/template plane
- structural delta computation and merge conflict reporting
- template validation and project bootstrap behavior

3. Collaboration/observability plane
- `CollaborationManager` stores sharing and change records, maintains in-process object locks, and synchronously invokes subscribers.
- Its change feed is bounded to 10,000 entries per manager. Metrics and an optional audit sink are injected separately; the provided audit implementation is in-memory and bounded.

## Core Contracts

| Contract | Behavior |
|---|---|
| lifecycle contract | deterministic, validation-gated state transitions |
| versioning contract | immutable snapshot semantics with explicit restore behavior |
| diff contract | explicit delta and merge conflict surfaces |
| collaboration contract | sharing/permission-record operations, object-lock ownership checks, and bounded change feed behavior |
| project API error codes | `ProjError` declares four numeric values (7700–7703); comments in that header refer to membership/audit methods not declared by the current interfaces |
| bundle API | `IProjectBundleManager` is an interface declaration; this module has no concrete bundle implementation |

## Failure Semantics

- null lifecycle storage, empty identifiers/actors, invalid transitions,
  unavailable storage, and malformed persisted transition records fail
  explicitly or are labeled degraded.
- missing or invalid snapshot payloads fail deterministically.
- invalid sharing inputs and lock violations are surfaced as explicit errors.
- merge conflicts are returned explicitly for caller handling.
- the module has no general authentication/authorization middleware or module-level configuration object; callers must enforce deployment access control.

## Provider / consumer boundary

- **Provides:** [`ProjectLifecycle`](../../include/projects/project_lifecycle.h), [`ProjectVersioning`](../../include/projects/project_versioning.h) and [`CollaborationManager`](../../include/projects/collaboration_manager.h) expose typed state, metadata snapshot and sharing/change operations. [`test_projects.cpp`](../../tests/projects/test_projects.cpp) directly constructs these managers; no production endpoint wiring for these representative APIs is established by that fixture. Bundle management remains an interface only.
- **Consumes:** managers retain shared RocksDB ownership; collaboration optionally retains shared audit and metrics sinks and invokes registered callbacks synchronously. Project sources are gated by `THEMIS_ENABLE_CONTENT` in [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) and [`cmake/ModularBuild.cmake`](../../cmake/ModularBuild.cmake); registration in [tests](../../tests/projects/CMakeLists.txt) is not a passing build.
- **Contract:** FENCED lifecycle state/audit writes lock the persisted lease
  and state in one RocksDB transaction, so separate managers using the
  authoritative store cannot acknowledge a stale transition. The legacy
  constructor is explicitly single-writer; it still rejects mutations while a
  persisted FENCED lease is active, preventing mixed-version bypass. Callback execution
  holds the subscriber shared lock; slow or reentrant subscription changes need
  care, and no cancellation contract is established. `shareProject` writes users
  sequentially, so a failed write can leave earlier grants; `revokeAccess`
  ignores the storage delete result. `notifyChange` ignores its storage write
  result; its bounded in-memory feed and provided audit sink are not durable
  retention. Permission records and caller-supplied actor/project IDs are not
  authentication or tenant isolation; an owning caller must authorize every
  operation.
- **Target (proposed):** maintain separate typed lifecycle, versioning and collaboration responsibilities; validate the sharing failure boundary in the [roadmap](ROADMAP.md#planned-features), alongside existing audit and caller-authorization work. No throughput or durability guarantee follows from source or test presence.

## Source-traced project contracts (2026-11-30)

This is a project metadata/collaboration library, not the process or scheduler
engine. The following three paths are direct C++ operations, not an established
HTTP service or a task/workflow-run implementation. In scoped `src/` and
`include/` references the managers below have definitions but no discovered
production instantiation; the [project fixture](../../tests/projects/test_projects.cpp)
and [workflow benchmark](../../benchmarks/projects/bench_projects_workflows.cpp)
are explicit callers, not deployment proof. The project-scoped document
manager header declares an API, while the
[deprecated document header](../../include/document/document_manager_deprecated.h)
only aliases its types; neither establishes a production bridge. Sources take
precedence over contradictory public-header comments and the incremental
developer-wiki snapshot is not proof of the current worktree.

### Template creation to lifecycle state and reads

* [`instantiateFromDefinition`](project_template.cpp#L229) validates JSON
  `{name:string, objects:[{type:string,name:string,...}]}` and a nonempty
  `TemplateOptions.project_name`, generates a UUID-shaped string, and writes
  `project:<id>` JSON `{id,name,description,template,extra_config,created_at}`
  followed by `template_obj:<id>:<type>:<name>` JSON with the original
  `definition` and optional sample data. These are stored definitions, not
  evidence of collection/index creation. The returned
  `TemplateInstantiationResult` contains `ok`, project ID, object names and
  message. No lifecycle initialization, share, task, event, or tenant/workspace
  binding is called in this path.
* On an object failure, [rollback](project_template.cpp#L270) uses the **failed
  object's type** with each earlier object's name; heterogeneous objects can
  therefore survive, and delete outcomes are ignored. Failure returns no
  project ID, complicating reconciliation. There is no atomic batch or durable
  retry token. [`initProject`](project_lifecycle.cpp#L191) is an independent
  call; it accepts an arbitrary nonempty project ID and even an empty actor
  without checking `project:<id>`. A caller must explicitly compose the two.
* Lifecycle stores `lifecycle:<id>` as a lowercase state and
  `lifecycle_log:<id>:<wall-clock-nanoseconds>` as JSON
  `{project_id,from_state,to_state,timestamp,actor,reason}` with seconds in
  the value. Init uses `created → created` as a sentinel. Transitions require
  a nonempty actor: created→active, active→archived/deleted,
  archived→active/deleted; deleted is terminal. `getState` reads that key;
  `getAuditTrail` scans the log and skips malformed entries
  ([implementation](project_lifecycle.cpp#L122)). Archive does not itself
  enforce read-only document access; delete is a logical state change, not a
  cascade over project, template, snapshot, share, object, document or index
  records. No verified caller enforces these states.
* State and the audit record now commit in one locked RocksDB transaction, and
  a failed commit reports no accepted transition. In FENCED mode, the owning
  process must acquire a project lease first; mutation and fence validation are
  one transaction. Audit reads label malformed, historical actor-less, or
  unfenced records as degraded and storage scan failure as unavailable.
  Clock-derived log keys use bounded collision checks. The implementation
  requires an actor and fencing identity but does not prove authorization or
  tamper evidence; an owning caller must provide those controls.

### Snapshot to restore and diff consumers

[`ProjectVersioning`](project_versioning.cpp#L123) scans
`doc_proj:<project_id>:<doc_id>`, then separately gets each value and serializes
one JSON array. `SnapshotId` is the string `snap:<uuid>`; its metadata at that
key contains `{id,project_id,description,created_at,checksum,document_count,
metadata}`, content is **one** `snap_data:<uuid>` array, and
`snap_idx:<project_id>:<uuid>` has an empty value. There is no snapshot schema
version. SHA-256 covers the serialized content, not authenticity or a consistent
database read snapshot. `document_count` counts scanned keys even if a later
get fails; malformed JSON becomes a string. The scan and point reads race other
writers; the instance lock is not a storage snapshot. The workflow benchmark
explicitly seeds this keyspace
([fixture](../../benchmarks/projects/bench_projects_workflows.cpp#L55)); no
normal document-manager producer of `doc_proj:` was found in the scoped source.
In particular, [`DocumentMeta`](../../include/projects/DocumentManager/document_manager.h#L30)
declares `doc:<uuid>`, not `doc_proj:`. No document blob, chunk, vector or
graph-index capture is established.

`listSnapshots` resolves index entries to metadata and sorts by second-resolution
creation time, skipping bad/missing entries. Create performs three separate
writes and best-effort cleanup; `deleteSnapshot` ignores delete failures and
corrupt metadata can leave the project index. `restoreSnapshot` verifies the
checksum and array then writes object entries with nonempty `id` one at a time
to `doc_proj:<target>:<id>`; it skips other entries, does not remove extra target
documents, rewrite embedded ownership, or recreate document/index records.
A later failure leaves prior writes. `ProjectDiff::diff` reads the same content
keys without metadata/checksum verification and treats missing/unparseable
content as an empty array; [`ProjectMerge`](project_diff.cpp#L218) consumes
those deltas. A missing version can thus look like real additions/removals;
no tenant, ownership, snapshot-existence, or lifecycle authorization is checked.
See [PRJ-CONTRACT-03](ROADMAP.md#project-contract-hardening).

### Sharing and explicit notification to read consumers

[`shareProject`](collaboration_manager.cpp#L92) validates nonempty project and
user IDs, then sequentially writes `collab_share:<project>:<user>` values
`read|write|admin`; a later failure leaves earlier grants. `revokeAccess`
ignores `del` failure and returns success; `getUserPermission` reads this key
and maps unknown/missing values to `nullopt`. These records are not
authentication, actual consent, or access enforcement. IDs are caller-supplied
strings and colon-separated composites are not escaped, so distinct tuples can
collide; no tenant/workspace namespace or foreign-project check is present.

[`notifyChange`](collaboration_manager.cpp#L331) is a separate **void**
caller operation, not automatically coupled to the above writes or lifecycle
commit. `Change` JSON contains `{project_id,object_name,field_path,old_value,
new_value,timestamp,actor}`; the caller supplies seconds timestamp while the
storage key `collab_change:<project>:<wall-clock-nanoseconds>` is generated
locally. Its put result is ignored; the manager appends to its 10,000-entry
in-memory feed, invokes subscribers synchronously under a shared subscriber
lock, then optionally records an audit event and metric. A throwing callback
can prevent later callbacks/audit/metrics; reentrant unsubscribe can block.
`getChanges` scans only that manager's memory and uses `timestamp >= since`,
not a durable cursor; restart loses feed/subscriptions/locks despite persisted
change records. Locks are in-process maps, not enforcement on writes or
cross-instance leases. There is no queue, cancellation, replay, or established
delivery guarantee. Shared ownership keeps supplied storage/audit/metrics alive
for the manager; callbacks must manage their own captured lifetimes.

These are source-derived risks, not executed failures or latency measurements.
Snapshot creation/listing and change-feed reads scan/copy collections; per-item
storage I/O and synchronous callbacks can dominate large or slow workloads.
The [registered workflow benchmark](../../benchmarks/projects/CMakeLists.txt)
contains some real runtime cases but is not evidence that any ran or met an SLO.
Proposed repairs and fault/concurrency/restart acceptance are in
[PRJ-CONTRACT-01–04](ROADMAP.md#project-contract-hardening).

## Sourcecode Verification (Module: projects/architecture)

- Verified files:
  - src/projects/project_lifecycle.cpp
  - src/projects/project_versioning.cpp
  - src/projects/project_diff.cpp
  - src/projects/project_template.cpp
  - src/projects/collaboration_manager.cpp
  - src/projects/in_memory_project_audit_log.cpp
  - include/projects/projects_api_contract.h
  - include/projects/project_bundle.h
- Verified architecture claims:
  - lifecycle/versioning + diff/template + collaboration/observability plane split
  - explicit failure boundaries for invalid transitions, snapshots, locks, and conflicts
  - module-local ownership of project-domain behavior surfaces
  - the bundle and membership-like surfaces above are declarations/contracts, not implemented module features
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `document` | `include/document/document_manager_deprecated.h` | Deprecated aliases expose projects-scoped declarations; a live document-manager integration is not established by the alias. |
