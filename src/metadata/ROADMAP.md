# Metadata Module Roadmap

<!-- Checkbox legend: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Historical note: research-backed version and wave plan added 2026-11-07; release measurements not revalidated -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md -->

**Author:** ThemisDB Contributors  
**Created:** 2026-10-31  
**Last Updated:** 2026-12-24
**Status:** review  
**AI_Used:** true  
**AI_Models:** unknown  
**AI_Contributor:** GitHub Copilot
**Human_Review:** false  
**Human_Author:** ThemisDB Contributors  
**Source level:** level1 — module-local  
**SOT domain:** module-behavior  
**Canonical source references:** [metadata benchmark mappings](./PERFORMANCE_EXPECTATIONS.md), [benchmark sources](../../benchmarks/metadata/), [module runbook](./RUNBOOK.md)  
**Related issue / milestone:** [#7435](https://github.com/makr-code/ThemisDB/issues/7435) · v2.5.0 / v3.0.0 research and wave plan

> Exact model backend not verifiable from final document text alone.

## Current Status

Production metadata runtime covers schema discovery, consistency diagnostics,
lineage/export behavior, and information-schema/statistics support. The
distributed catalog remains a test-only in-memory composition, and the
metadata-to-AQL adapter has no production call site. `HttpServer` loads
`SchemaConstraints` and injects it into `SchemaApiHandler` and the consistency
checker; the batch-validation endpoint calls `enforce()` on supplied rows but
does not write them. The entity-write path does not call `enforce()`, so
explicit validation is not DML enforcement. See
[`WR-08`](../PROVIDER_CONSUMER_WIRING_GAPS.md#issue-backlog) and
[`META-CONTRACT-03`](#meta-contract-03-descriptor-authority-and-write-enforcement).

### Batch A: canonical schema read

- [x] **P0: Retain one host-owned authorized schema-read operation across
  HTTP and MCP** (Target: DOC-WEEKLY-2026-W52). The source now preserves
  `GET /api/v1/schema`, `get_schema`, and `schema://database` through explicit
  registrations over one `metadata::SchemaReadOperation` and one host-owned
  `SchemaManager`. MCP-local construction and the local schema-resource
  implementation for this path were removed. The operation enforces trusted
  identity, exact `READ_SCHEMA`, typed provider/denial outcomes, and pre/post
  deadline or cancellation publication checks. `SchemaManager` remains
  synchronous, so a deadline is not in-flight interruption. No shim, fallback,
  alternate route, or dual provider is present. Object compilation for the
  affected implementation units and `themis_server` passed. The 2026-12-24
  focused evidence passed `SchemaReadOperationBatchAFocusedTests` (2/2),
  `SchemaReadBatchAE2EFocusedTests` with real HTTP/MCP ingress (7/7),
  `SchemaApiMetadataSecurityFocusedTests` (11/11), and
  `test_mcp_network_server_FocusedTests`.

### Batch B1: canonical MCP statistics read

- [x] **P0: Retain module-owned MCP statistics reads over the host-owned
  provider** (Target: DOC-WEEKLY-2026-W52). Source compilation is recorded for
  the B1 implementation units. `main_server` composes
  `MetadataStatsReadOperation` with the shared database, one host-owned
  `SchemaManager`, and the metadata security provider. Metadata explicitly
  contributes `get_stats` and `stats://database`; `McpServer` no longer owns a
  statistics implementation. The operation enforces trusted identity and
  exact `READ_STATISTICS`, with typed unavailable, denied, deadline,
  cancellation and backend outcomes. The synchronous manager call cannot be
  interrupted, and the MCP adapter supplies no deadline/stop token. No
  fallback or duplicate registration is present. On 2026-12-24, the clean
  isolated B1 build passed `MetadataStatsReadOperationBatchB1FocusedTests`
  and `McpBatchB1E2EFocusedTests`; the E2E exercises shared provider identity,
  discovery, exact authorization, missing providers and revocation.

### Batch B4: canonical MCP schema validation

- [x] **P0: Publish `schema_validate` as a metadata-owned operation and
  endpoint contribution** (Target: 2026-12-25). Metadata composes
  `SchemaValidationOperation` over the one host-owned
  `SchemaReadOperation`, reusing its `SchemaManager` and metadata security
  identities. The explicit MCP adapter preserves the existing tool name,
  input schema and `{valid,errors,validation_scope}` success envelope.
  Collection-specific `READ_SCHEMA` is required before table-schema access.
  Required/nullability and declared `string`, `integer`, `double`, `boolean`,
  `vector`, `binary` and `null` JSON types are checked; an unknown declared
  type is a typed `unsupported_type` operation error rather than an empty
  successful validation. Invalid input, denied access, unavailable provider,
  missing table and backend failures remain explicit. The old `McpServer`
  registration/helper was removed. The isolated F: Debug build linked
  `themis_server`; the operation, endpoint-registry, and full MCP network
  CTests passed, including real HTTP/WebSocket success, invalid documents,
  exact denial, stale credential, missing provider and unsupported type.

### Batch B9: canonical MCP schema diff

- [x] **P0: Publish `schema_diff` through one metadata-owned version-history
  operation** (Target: 2026-12-26). Metadata owns the explicit endpoint and
  `SchemaDiffReadOperation`; `McpServer` no longer registers or implements the
  tool. The operation retains the exact shared `SchemaVersionManager`,
  metadata security provider and `AuthMiddleware`. Exact collection
  `READ_SCHEMA` and a current administrative credential fence precede every
  manager call. The preserved input shape accepts optional string versions;
  strict positive decimal parsing and omitted-version current resolution are
  enforced. Successful publication augments the real manager diff with
  `collection` and `diff_available=true`, including a truthful empty same-
  version diff. No history parser, synthetic current schema or second manager
  exists. `SchemaVersionManager` now serializes all public reads and writes
  internally to support concurrent HTTP/MCP ownership without caller locks.

## In Progress

- [x] **P0: Hold the cache lock through stale-cache reads**
  (Closed 2026-12-01; Target: v2.5.0). The stale-cache branches in
  `getAllTables`, `getTable`, `getAllRelationships`, and
  `getDatabaseMetadata` revalidate and rebuild under the unique cache lock,
  then copy/read cache state before releasing it. Warm paths retain the shared
  lock; `getDatabaseMetadata` reads `last_refresh_` while either lock is held.
  `ConcurrentMetadataReadsWithSetPatchRefresh` and
  `HighCardinalityOverrideRefreshAndConcurrency` use the real RocksDB fixture.
  Recorded evidence includes 10 shuffled concurrency-test repetitions and a
  GCC ThreadSanitizer run without a race report. This closes the per-instance
  cache-lock issue only; TTL reconfiguration, multi-call snapshots and
  simultaneous cross-manager coordination remain separate concerns.
- [x] **P1: Define schema snapshot, TTL and empty-cache semantics**
  (Closed 2026-12-15; Target: v2.5.0). `toJSON()` now copies tables,
  relationships and database metadata while holding one `SchemaManager` cache
  lock, so a returned document is one cache generation. This is deliberately
  not a database-wide RocksDB snapshot. Fixed/adaptive TTL state, including
  concurrent reconfiguration, is synchronized by `mutation_mutex_`; the cache
  mutex is always acquired before that mutex when both are needed. A successful
  empty discovery sets an explicit initialized state and follows the same TTL
  and explicit-refresh rules as a non-empty cache. Focused real-RocksDB tests
  cover empty-cache retention, concurrent TTL/adaptive-mode operations and
  table/relationship coherence while schema overrides are mutated.
- [~] re-baseline p95/p99 envelopes for metadata access and cache operations (Target: Q1 2027) — independent-process p50/p95/p99 plus peak-RSS runner delivered; representative hardware and approved thresholds pending
- [~] broaden benchmark depth beyond cache-centric metadata hot paths (Target: Q1 2027)
- [~] harden long-running reliability under sustained schema mutation pressure (Target: Q1 2027)

### Schema data-contract action packets

These refine Wave 2.5-A's contract inventory and Wave 2.5-B's existing
real-schema malformed-input/concurrency/restart task, rather than adding a
parallel release program. Evidence and three actual caller chains:
[source-traced schema contracts](ARCHITECTURE.md#source-traced-schema-contracts).
They do not duplicate the remaining TTL/empty-cache/snapshot work, separate
HTTP/MCP caches or multi-call `toJSON()` snapshot tasks above. Ownership below
identifies responsible modules, not a maintainer assignment. Each packet's
status and recorded evidence are authoritative; no unrecorded runtime or
performance result is implied.

#### META-CONTRACT-01: keyspace-bound discovery

- [ ] **P1: Bind discovery to the keys real entity writers produce**
  (Target: v2.5.0 beta).
  - **Owner / files:** metadata with storage key-contract review;
    `src/metadata/schema_manager.cpp`, `include/metadata/schema_manager.h`,
    `src/storage/key_schema.cpp`, existing schema-manager focused tests.
    Storage owns the parser contract under
    [`STO-KEY-01`](../storage/ROADMAP.md);
    metadata must consume that contract rather than add a second parser.
  - **Violated invariant / evidence:** a discovered table must identify the
    logical writer table, not a storage-kind prefix.
    [`discoverTableNames`](schema_manager.cpp#L620) collapses
    `rel:users:42` / `rel:orders:7` to `rel`; property/count/index discovery
    consequently addresses the wrong collection. The real HTTP entity writer
    persists `rel:<table>:<pk>`, but existing
    `tests/metadata/test_schema_manager.cpp` discovery fixtures use bare
    `<table>:<pk>` keys and therefore do not reproduce the production format.
    `KeySchema::parseKeyType()` also defaults unknown keys to `DOCUMENT`, and
    `extractPrimaryKey()` accepts a key with no separator unchanged; these
    legacy fallbacks and their preserving tests are owned by `STO-KEY-01`.
  - **Minimal change / shapes:** use the canonical supported entity-key
    grammar for enumeration and matching samples/counts/index lookup; exclude
    non-entity records by recognized key kind, not an ever-growing negative
    prefix list. Input is stored key/value plus the supplied DB scope; output
    remains `TableSchema` for the actual table/collection. Decide explicitly
    how equal names across relational/document kinds and pre-existing bare
    keys are represented/rejected before changing the public identity shape;
    add no silent compatibility fallback or metadata-only legacy read path.
    Record that no tenant identity is available here rather than inventing one.
    A `doc:` reader is not evidence of a production document writer:
    `KeySchema::makeDocumentKey()` currently has no production caller in
    `src/`. Exercise document discovery only after its writer is identified;
    exercise vector keys through their actual `VectorIndexManager` path.
  - **Validation / acceptance:** use real HTTP entity writes for two tables
    with disjoint fields/indexes and verify they remain distinct after cold
    read, refresh and reopen. Replace bare-key fixtures with keys produced by
    `KeySchema` or the production writer. Cover graph endpoints, empty stores,
    internal records, malformed values and iterator faults without classifying
    unsupported key kinds as documents. Define missing/null and
    heterogeneous-type inference as observation, not enforced required/type
    guarantees. Exercise a concurrent writer and check the documented scan
    consistency, not a fabricated database snapshot.
    Report visited-key/sample counts for malformed-heavy and many-table stores:
    the current successful-parse budget must not be described as a scan bound.
    There is currently no cancellation/deadline parameter; explicitly specify
    synchronous completion/failure and do not claim that a disconnected caller
    interrupts a scan. No arbitrary new row limit or measured speedup is required.

#### META-CONTRACT-02: checked schema publication

- [~] **P0: Make failed schema mutation leave no published override**
  (Target: v2.5.0 beta).
  - **Owner / files:** metadata; server owns response mapping;
    `src/metadata/schema_manager.cpp`, `include/metadata/schema_manager.h`,
    `src/server/schema_api_handler.cpp`, schema-manager/server focused tests.
  - **Historical defects corrected / current invariant:** earlier mutation
    paths could modify the live custom record before validation, hide failed
    persistence, or report successful deletion after a storage failure. The
    current contract remains that failure preserves the published descriptor
    and success follows checked persistence; current implementation evidence
    is recorded below.
  - **Minimal change / shapes:** prepare a local `TableSchema` candidate;
    validate table-key/name equality and all updates before changing the live
    maps; return checked persistence outcomes through the existing mutation
    result/HTTP boundary, then publish table and relationship state together.
    Preserve the old maps on error/exception. Input is table name plus full
    schema or JSON patch; output remains an explicit success/failure, with
    HTTP distinguishing invalid input from storage failure. Validate loaded
    overrides and define malformed-record diagnostics instead of publishing
    a parseable but invalid descriptor. Define PATCH-on-cold-cache behavior.
  - **Validation / acceptance:** invalid property/type/index references and
    JSON conversion exceptions must leave GET, forced refresh and reopen
    unchanged; a failed promotion of an inferred table must not freeze it as a
    custom override. Inject PUT/DELETE failure: no success/event, no local
    disappearance followed by restart resurrection. Test edge/non-edge
    overrides, relationship removal and concurrent PUT/PATCH/DELETE/refresh,
    including a process stop after persistence and before local publication.
    Acknowledged updates must reload under the same identity; document the
    wrapper's effective durability rather than promising power-loss survival.
    Mutations expose no cancellation input: define client disconnect as an
    unknown client outcome after commit, not rollback or proof of failure.
    Do not conflate this local publication fix with cross-manager coherence.
  - **Delivered 2026-12-01:** `setTableSchema` requires key/name identity and
    persists before publication; PATCH validates a local candidate and rejects
    malformed JSON kinds; DELETE deletes storage before local removal. Detailed
    mutation outcomes distinguish invalid input, missing PATCH targets, and
    storage failures while preserving the existing boolean C++ entry points.
    HTTP PUT/PATCH return 400 for invalid input and 500 for persistence failure.
    Startup loading rejects invalid JSON shape, semantic schema failures, and
    persisted key/name mismatches with warning diagnostics; the invalid
    override is not published and normal discovery remains available. Focused
    tests cover HTTP response categories, invalid-patch and unavailable-storage
    mutations, and invalid persisted-override fallback.
  - **Delivered 2026-12-01 (follow-up):** set/patch keep `rel_cache_`
    coherent with the published override (graph_edge adds/replaces, non-edge
    erases). Real SchemaManager/RocksDB tests in
    `tests/metadata/test_schema_manager.cpp`
    (`SetSchemaRetypesRelationshipCache`, `PatchSchemaRetypesRelationshipCache`,
    `ConcurrentMetadataReadsWithSetPatchRefresh`) cover relationship
    add/retype/removal across refresh and concurrent reads with set/patch/
    refresh. The changed translation units were syntax-checked; focused
    relationship and concurrency tests subsequently passed in a minimal
    metadata/storage-linked executable. A later follow-up changed schema
    writes/deletes to synchronous-WAL transactions and added
    `AcknowledgedCustomSchemaSurvivesDatabaseReopen`; an acknowledged
    override therefore reloads with the persisted identity after close/reopen.
    Cache rebuilds now reload a complete validated persisted snapshot; PUT/
    PATCH/DELETE lock the authoritative storage key, so separate managers do
    not patch or delete from stale whole-record state. A real two-manager test
    covers create, non-overlapping property patches, retype, refresh convergence,
    and deletion by a manager that never loaded the override. **Remaining:**
    representative-hardware stress evidence. POSIX
    `ProcessStopAfterDurableCommitRecoversOverride` now SIGKILLs a writer after
    the synchronous schema commit and before in-memory publication; a new
    manager recovers the table and relationship. The focused concurrent
    set/patch/refresh test also passed 10 shuffled repetitions; this is
    bounded regression evidence, not a representative-hardware stress run.
    The concurrency and two-manager tests additionally passed under GCC
    ThreadSanitizer with no race report. A real SchemaManager/RocksDB test now
    exercises 1,000 persisted override tables, 500 relationships, and 100
    concurrent patches while 0-TTL readers rebuild; it passed in a Release
    build in 713 ms locally. The cache benchmark gained 1,000/10,000-table
    cases and a five-run local Release-binary sample: median cold scan 19.5 ms
    / 224 ms and median warm copy 91.7 us / 3.244 ms respectively. These are
    measurements from one 4-vCPU environment with CPU scaling enabled, not an
    approved p95/p99 release gate or representative-hardware baseline.
  - **Remaining acceptance:** keep this packet `[~]` until the registered
    focused CTest target completes successfully and concurrent DELETE/refresh
    is covered; the current concurrent read test exercises set/patch/refresh,
    while storage-delete failure coverage is single-threaded. The process-stop
    regression is POSIX-only. The per-instance publication fix does not claim
    simultaneous cross-manager coordination.

#### META-CONTRACT-03: descriptor authority and write enforcement

- [ ] **P1: Make schema declarations and actual enforcement distinguishable**
  (Target: v2.5.0 beta).
  - **Owner / files:** metadata contract owner with server/index writer owners;
    `include/metadata/schema_manager.h`, `src/metadata/schema_manager.cpp`,
    `src/metadata/information_schema.cpp`,
    `src/metadata/schema_constraints.cpp`,
    `src/server/schema_api_handler.cpp`,
    `src/metadata/schema_validation_operation.cpp`,
    `src/server/entity_api_handler.cpp`, and owning integration tests.
  - **Violated invariant / evidence:** descriptive metadata must not be
    presented as an installed index, migration or enforced row contract.
    [`custom override merge`](schema_manager.cpp#L1135) replaces live index
    observations with declarations; metadata-owned
    [`schema_validate`](endpoints/mcp_schema_validation.cpp) validates the
    active descriptor's supported required/nullability and declared JSON
    types, but this does not make the descriptor a writer-enforced contract; the
    [`HTTP entity writer`](../server/entity_api_handler.cpp#L528) delegates
    writes to `SecondaryIndexManager::put` and does not read these
    `SchemaManager` declarations or invoke `SchemaConstraints`.
  - **Minimal change / shapes:** retain descriptor-only PUT/PATCH semantics
    explicitly at the existing API/view boundaries and distinguish inferred,
    declared and installed-index authority before consumers rely on it.
    Do not make metadata PUT silently execute DDL. Define how the SchemaManager
    table-schema cache observes independently installed or dropped indexes so
    reported installed-index facts cannot remain stale until TTL/manual
    refresh. Inventory the actual
    `{collection,document}`, `{rows:[...]}`, `PropertyInfo`, `ColumnValue`
    and index-metadata conversions. Resolve the discovered `partial` versus
    mutation-validator vocabulary mismatch. Specify nullable versus missing,
    heterogeneous types, DEFAULT-on-null versus absent, and unvalidated
    UNIQUE/FK outcomes; `column_default:null` and inferred `fk_*` rows must not
    imply constraint-store truth. If enforced-schema mode is approved, add
    direct typed validation at the existing authoritative writer and use
    index-owned installation/backfill with an explicit existing-data policy;
    do not introduce a wrapper/service locator or approve new legacy paths.
  - **Validation / acceptance:** through real ingress, declare integer,
    non-null, default, unique and FK metadata over pre-existing conflicting
    rows. Assert accurately scoped validation results and unchanged entity/
    index bytes for descriptor-only updates; prove that an independently
    installed index, not its declaration, controls indexed writes. Cover
    missing/null/wrong-type values, same-name tables, partial-index schema
    round trips, restart, updates concurrent with writers/rebuild, and index
    visibility before TTL expiry and after refresh/reopen. Keep
    explicit version-history creation separate from ordinary PUT/PATCH and
    cache generation. Include the optional HTTP learning-loop cooldown/failure
    case: its discarded result cannot certify reindex completion. Disconnect
    or cancellation of a validation request must not be described as cancelling
    a separate entity/index commit. Any future enforced mode requires tests of
    validation-to-commit schema revision changes, backfill failure and restart
    before claiming enforcement; no such mode is delivered by this docs task.

#### META-CONTRACT-04: distributed catalog consumer and failure contract

- [?] **P1: Decide whether to wire or retire the distributed catalog API**
  (Target: v2.5.0 beta).
  - **Owner / files:** metadata with sharding;
    `include/metadata/distributed_catalog.h`,
    `src/metadata/distributed_catalog.cpp`,
    `include/sharding/metadata_shard.h`, `src/sharding/metadata_shard.cpp`,
    and the focused metadata tests/docs.
  - **Violated invariant / evidence:** a public API described as a distributed
    catalog must have an identified production owner and truthful durability,
    routing, and failure semantics. C++ symbol references resolve to the
    declaration/implementation and test fixtures, not a production caller.
    The focused fixture creates three process-local `MetadataShard` objects
    with persistence disabled. `MetadataShardRouter` uses `std::hash` over
    the key, keeps its registry mutex while invoking shard operations, and
    accepts a zero shard count that later reaches modulo-by-zero. The shard
    config defaults persistence off; persistent strong-consistency startup
    and snapshot creation remain disabled in the current implementation.
  - **Minimal change / shapes:** first establish whether a supported
    production consumer is required. If retained, wire an explicit owner and
    lifecycle to a real distributed/durable provider, document key placement,
    restart and topology-change behavior, and distinguish missing records,
    malformed schema, unavailable shards, and partial synchronization.
    `syncFromSchemaManager()` must not imply an atomic snapshot;
    `removeSchema()` currently performs a separate read before delete. If no
    supported consumer exists, remove the unused public API and its
    registrations/docs after a complete caller audit rather than adding a
    forwarding wrapper or silent fallback. Router safety work is tracked by
    the [sharding owner task](../sharding/ROADMAP.md#metadata-shard-router-registry-safety).
  - **Validation / acceptance:** for a retained API, exercise the actual
    production composition across process restart and shard/topology failure;
    verify partial sync and concurrent remove semantics; prove that unavailable
    and malformed data are distinguishable from not-found; and test routing
    under concurrent operations without global serialization. A source-only
    in-memory unit fixture is insufficient for a distributed or durability
    claim. For retirement, verify there are no production consumers, remove
    the public surface and test/docs references together, and build all
    affected modules.

## Planned Features

### Mid-term (6-12 months)
- [~] expand deep concurrent-access stress coverage beyond focused unit tests (Target: Q2 2027) — `tests/metadata/test_metadata_highcardinality_stress.cpp` (HC-MD-03) delivered; Q2 2027 extended coverage in progress
- [?] confirm whether the deployment runbook meets the planned incident-triage scope (Target: Q2 2027) — a module developer runbook exists at `RUNBOOK.md`; deployment command coverage and completion status are not verified here

## Version Roadmap: v2.5.0 and v3.0.0

This plan is a module-level proposal based on the source evidence summarized in
[`RESEARCH.md`](./RESEARCH.md), the public contracts under
[`include/metadata/`](../../include/metadata/), focused tests under
[`tests/metadata/`](../../tests/metadata/), and benchmark sources under
[`benchmarks/metadata/`](../../benchmarks/metadata/). It distinguishes
implemented behavior from test/benchmark source presence and from executed
release evidence. `v2.5.0` follows the repository's next-minor release policy;
`v3.0.0` is a strategic horizon only and is not a committed release date or
scope.

### v2.5.0 — evidence, reliability, and compatible hardening

**Outcome:** retain the current public contract while establishing production-
representative evidence and closing integration/reliability gaps.

#### Wave 2.5-A — Workload baseline and contract inventory

- **Priority / estimate:** P0; S (1–2 person-weeks), excluding shared hardware/CI wait.
- **Goal:** produce a reproducible baseline and a source-to-test-to-benchmark map before selecting optimizations.
- **Tasks:**
  - [ ] Define representative metadata workloads and scale points for table count (initial candidates: 100, 1,000, and 10,000), entity count, schema churn, concurrent readers/writers, and export volume; finalize against production workload evidence and record hardware, build profile, seed, and database state (Target: v2.5.0 alpha).
  - [ ] Extend the release benchmark manifest to cover actual `SchemaManager` cold/warm access, refresh/churn, consistency scan, lineage traversal, and exporter outcomes; label helper-only and stub-only cases as such (Target: v2.5.0 alpha).
  - [ ] Record repeated-run p50/p95/p99, throughput, and memory results against the same workload; set the absolute p99 gate only after maintainers approve a measured SLO (Target: v2.5.0 beta) — process-level runner and local 1,000/10,000-table latency, throughput, and RSS evidence delivered; representative-hardware identity and approved SLO remain open.
  - [ ] Inventory public metadata contracts and classify the stale `metadata_api_contract.h` as retained/frozen, corrected, or deprecated before any API change (Target: v2.5.0 beta).
- **Dependencies:** representative release hardware and benchmark runner; release-owner decision for workload and p99 SLO.
- **Risk / trade-off:** hardware and workload variability can produce misleading thresholds; extra benchmark coverage increases CI/runtime cost. Do not treat initial runs as universal limits.
- **Success metric / validation:** every required benchmark case appears in a machine-readable run manifest; at least five independent process-level repetitions per benchmark, with p50/p95/p99 derived from per-operation samples or another approved statistical method and memory context; run-to-run variance and environment metadata are reported; no performance pass is claimed until the approved threshold and baseline are present. Validate using the registered targets in [`benchmarks/metadata/CMakeLists.txt`](../../benchmarks/metadata/CMakeLists.txt) and compare results with [`PERFORMANCE_EXPECTATIONS.md`](./PERFORMANCE_EXPECTATIONS.md).

#### Wave 2.5-B — Runtime security and reliability evidence

- **Priority / estimate:** P0; M (3–5 person-weeks), dependent on Wave 2.5-A's test workload.
- **Goal:** verify security and failure behavior through real metadata paths rather than inferred interface presence.
- **Tasks:**
  - [ ] Add/extend tests using the real `SchemaManager` and RocksDB for concurrent read/mutation, cache invalidation, malformed schema, and restart/recovery behavior; implement the scoped identity/publication/authority acceptance cases in [META-CONTRACT-01–03](#schema-data-contract-action-packets), and keep test doubles explicitly separated (Target: v2.5.0 beta).
  - [ ] Trace metadata security-provider and export-policy use from public entry points to server/export callers; test denied and allowed export behavior at the integration boundary, or document the unimplemented enforcement boundary (Target: v2.5.0 beta).
  - [ ] Exercise exporter timeout, transport failure, partial response, and retry/idempotency behavior; assert typed outcomes and absence of sensitive payloads in diagnostics (Target: v2.5.0 beta).
  - [x] Validate that consistency findings remain explicitly bounded and that callers do not interpret a partial 5,000-key scan as full reconciliation (Target: v2.5.0 RC) — `scan_truncated` and `scan_failed` are explicit issues and focused regressions cover both states (2026-12-01).
- **Dependencies:** Wave 2.5-A workload and benchmark fixtures; server/export caller owners for integration tests.
- **Risk / trade-off:** integration tests can be slower and more environment-sensitive than focused tests; tightening an unenforced policy boundary may expose compatibility or ownership questions.
- **Success metric / validation:** zero lost updates or inconsistent cache observations in deterministic concurrency/restart tests; all tested denied exports fail closed; every injected exporter failure yields an explicit outcome; sanitizer/repeated stress runs report no data races or memory errors. Register tests in [`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt) or the owning integration suite, and retain test output as release evidence.

#### Wave 2.5-C — Release gates and operator acceptance

- **Priority / estimate:** P1; M (2–4 person-weeks), after Waves 2.5-A and 2.5-B.
- **Goal:** make the metadata release decision auditable and operable without introducing a breaking API.
- **Tasks:**
  - [ ] Re-run the complete metadata benchmark manifest on representative hardware and compare with Wave 2.5-A baseline; investigate every regression above the existing 10% relative guard (Target: v2.5.0 RC).
  - [ ] Agree and record the absolute p99 SLO, or explicitly leave the gate blocked rather than inventing a threshold (Target: v2.5.0 RC).
  - [ ] Verify deployment/runbook commands, symptoms, observability signals, rollback and recovery steps against actual server behavior; resolve the runbook status discrepancy noted in [`RESEARCH.md`](./RESEARCH.md) (Target: v2.5.0 RC).
  - [ ] Retain test, benchmark, security review, and operator sign-off evidence with the release record (Target: v2.5.0 stable).
- **Dependencies:** successful Wave 2.5-A and 2.5-B; representative hardware; release and operations sign-off.
- **Risk / trade-off:** an unapproved SLO or unavailable hardware can delay the release gate; accepting a source-only benchmark or runbook would overstate readiness.
- **Success metric / validation:** no mapped benchmark case missing; no unexplained regression greater than 10% against the recorded baseline; p99 is within the approved SLO; all operator procedures are executed successfully in a documented validation environment; security and release evidence is linked and reviewed.

### v3.0.0 — versioned governance and scale architecture

**Outcome:** consider deliberate major-version contract evolution only after v2.5.0
evidence confirms a product need. The items below are design candidates, not
commitments to add durable lineage, snapshots, or a new storage model.

#### Wave 3.0-A — Contract and governance design

- **Priority / estimate:** P1; M (3–6 person-weeks), beginning after the v2.5.0 contract inventory.
- **Goal:** establish one versioned, supportable metadata contract and decide which persistence/interoperability capabilities are required.
- **Tasks:**
  - [ ] Decide the lifecycle of the stale `metadata_api_contract.h` and define a versioned schema/metadata compatibility policy with upgrade and rollback rules (Target: v3.0.0 design freeze).
  - [ ] Decide, with consumers, whether lineage and metadata snapshots require durable storage, retention/deletion controls, or remain explicitly in-memory; document ownership, privacy, and recovery requirements before implementation (Target: v3.0.0 design freeze).
  - [ ] Specify export authorization, tenant/data minimization, auditability, and failure semantics at the actual caller boundary; map any lineage interoperability proposal to a versioned external schema such as OpenLineage facets (Target: v3.0.0 design freeze).
  - [ ] Publish compatibility fixtures and migration examples for every approved contract change (Target: v3.0.0 beta).
- **Dependencies:** v2.5.0 test/benchmark evidence; product, security, and API-owner decisions; no API-breaking implementation before human approval.
- **Risk / trade-off:** a unified contract may require a migration burden for consumers; adopting external conventions can create long-term compatibility obligations.
- **Success metric / validation:** all public metadata APIs have an identified owner, version policy, error/ownership/thread-safety contract, and compatibility test; every proposed breaking change has a migration and rollback case; security and data-retention requirements receive explicit review.

#### Wave 3.0-B — Scale, durability, and interoperability

- **Priority / estimate:** P1; L (6–12 person-weeks); estimate is conditional on Wave 3.0-A's approved scope.
- **Goal:** implement only the architecture choices supported by measured workloads and approved contracts.
- **Tasks:**
  - [ ] Benchmark candidate incremental discovery/indexing against the v2.5.0 scan baseline at workload sizes beyond the current 100-table benchmark ceiling; adopt it only if end-to-end benefit exceeds its write/space cost (Target: v3.0.0 beta).
  - [ ] If durable lineage or snapshots are approved, implement versioned persistence, bounded retention, restart/recovery, and backward-compatible migration tests; otherwise retain and document the in-memory limitation (Target: v3.0.0 beta).
  - [ ] Add end-to-end catalog/lineage interoperability tests for versioned payloads, authorization, retries, and schema evolution (Target: v3.0.0 RC).
  - [ ] Validate sustained concurrent mutation, restart recovery, and high-cardinality behavior using production code and representative hardware (Target: v3.0.0 RC).
- **Dependencies:** Wave 3.0-A design sign-off; Wave 2.5.0 baseline; storage and catalog integration owners.
- **Risk / trade-off:** incremental indexes and durable lineage add write amplification, storage/retention cost, and migration complexity; external catalog behavior may vary by server implementation.
- **Success metric / validation:** at the approved ≥10,000-table workload, p95 discovery latency improves by at least 2× over the recorded v2.5.0 scan baseline, with p99 at the 100-table control workload no more than 10% worse; if persistence is approved, all acknowledged records survive restart and retention/deletion tests pass; all versioned interop fixtures pass. These are proposed gates and must be confirmed against measured Wave 2.5-A hardware/workloads before v3.0.0 implementation commitment.

## Assumptions and Open Decisions

- Effort estimates are engineering person-week ranges, exclude shared release/hardware wait, and require team sizing before commitment.
- `v2.5.0` is the next planned minor version in [`VERSIONING.md`](../../VERSIONING.md). The repository's current canonical release is still v2.4.0-alpha; this module plan does not assert release readiness.
- No v3.0.0 date or scope is currently established by the root roadmap or version policy. Release governance must approve the strategic horizon.
- No current representative-hardware benchmark output or p95/p99 result was validated for this plan; all such gates remain pending evidence.
- The 2× discovery goal is a proposed decision threshold, contingent on an approved workload and repeatable v2.5.0 baseline, not a measured capability claim.

## Implementation Phases

### Phase 1: Design / API Contract
- [x] freeze schema/consistency/export contracts for active major line (Target: Q3 2026)
- [x] define explicit error taxonomy for schema/export/distributed metadata failure classes (Target: Q3 2026)

### Phase 2: Core Implementation
- [x] complete hardening for metadata orchestration internals (Target: Q4 2026)
- [x] align consistency/lineage/export behavior to bounded runtime contracts (Target: Q4 2026)

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for malformed schema and export failure scenarios (Target: Q4 2026)
- [x] unify diagnostics across schema/consistency/export incidents (Target: Q4 2026)

### Phase 4: Tests
- [x] expand focused regressions for metadata consistency and export edge scenarios (Target: Q4 2026)
- [x] extend deterministic stress fixtures for metadata cache and schema mutation operations (Target: Q4 2026)
- [x] Phase A: schema churn stress + SchemaVersionManager lock contract (MCH-S01..S08, MCH-L01..L04)
  — historical delivery label; the inspected
  [`test_metadata_schema_churn_stress_focused.cpp`](../../tests/metadata/test_metadata_schema_churn_stress_focused.cpp)
  MCH-S01..S08 bodies exercise schema values and serialization, not concurrent
  real-RocksDB cache churn. They do not close the open concurrency tasks above.
- [x] Phase B: consistency edge cases + lineage traversal + export failure paths (MCH-C01..C08, MCH-LN01..LN04, MCH-EX01..EX04)
- [x] Phase C: distributed catalog diagnostics + RBAC diagnostics (MCH-DC01..DC04, MCH-SEC01..SEC04)

### Phase 5: Performance and Hardening
- [~] maintain benchmark cases and gate targets for metadata hot paths (Target: Q4 2026) — case presence is documented; a passing release run is not established by this source review
- [?] validate p95/p99 and throughput behavior against recorded release baselines (Target: Q4 2026) — measurement output and baseline comparison not verified
- [x] Phase D: broaden benchmarks to consistency/lineage hot paths (GATE-MCL-01..04)
- [x] fix blocking_no_timeout gaps in schema_manager: removed unbounded shared-lock re-acquisition in getTable/getAllRelationships/getDatabaseMetadata (2026-08-04)
  — historical entry; in the current `getDatabaseMetadata` stale-cache path the
  write-lock scope ends before the cache read. See the open P0 task above.
- [x] fix circular_lock_ordering / deadlock_risk in statistics_collector: release refresh_mutex_ before acquiring cache_mutex_ in refreshLoop_ (2026-08-04)

### Phase 6: Documentation and Acceptance
- [x] core metadata module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries
- [x] benchmark README extended with full gate table (GATE-MET-01..04, GATE-MCL-01..04)
- [x] fix schema_consistency_checker: removed const_cast in runCheck() — results_mutex_ already declared mutable (2026-08-04)

## Production Readiness Checklist

- [x] core metadata surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] Phase 2/3 hardening closed: ConsistencyIssue diagnostics, ColumnRef contracts, fail-safe edge paths (MCH-01..MCH-08)
- [x] Phase A–D tests and benchmarks delivered and registered (MCH-S/L/C/LN/EX/DC/SEC + GATE-MCL-01..04)
- [?] release benchmark stabilization — pending recorded representative-hardware results and baseline evidence
- [x] CRITICAL gap closure: blocking_no_timeout (schema_manager), circular_lock_ordering (statistics_collector), const_cast (schema_consistency_checker) — resolved 2026-08-04

## Known Issues and Limitations

- runtime behavior depends on schema scale, cache state, and configured integration/export paths.
- deep concurrent-access stress beyond focused unit level still expanding (Q2 2027).
- a module developer runbook exists at `RUNBOOK.md`; deployment-runbook scope and the conflicting status claims in this roadmap and `FUTURE_ENHANCEMENTS.md` require follow-up.
- the older gap-scanner severity/count snapshot is undated and not revalidated;
  rerun/review it before using its findings or severity labels to prioritize the
  Q2 2027 maintenance sweep (see [`MODULE_GAPS.md`](./MODULE_GAPS.md)).

## Breaking Changes

No breaking metadata contract planned. Any contract-breaking change requires migration notes and changelog entry before merge.

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `metadata`
- [~] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Target: Q1 2027) — high-cardinality test source is present; deployment-runbook coverage is not verified here
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Target: Q1 2027) — `tests/integration/test_metadata_store_soak.cpp` delivered (MD-SOAK-01..03); registered in Wave D foreach with TIMEOUT 120
- [?] Ensure runbook coverage for operator-critical scenarios in this module (Target: Q1 2027) — verify deployment-runbook coverage and status before sign-off

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [x] This module's distributed/acceleration paths fail closed (Target: Q1 2027) — partition inconsistency and index corruption paths tested in soak and stress suites
- [~] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027) — re-baseline in progress (Q1 2027); representative hardware sign-off pending
- [?] Operator-critical paths have diagnostics, alerts, and runbooks (Target: Q1 2027) — deployment evidence not reviewed for this update
