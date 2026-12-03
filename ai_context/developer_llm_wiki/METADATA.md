---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-03"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Metadata module context

## Authority and boundaries

- Public contracts live in [`include/metadata`](../../include/metadata/);
  implementations live in [`src/metadata`](../../src/metadata/). The server
  owns HTTP route response mapping, while `SchemaManager` owns schema
  discovery, cache publication, and persisted custom overrides.
- This page is compiled developer context, not a release-status source. Use the
  [module roadmap](../../src/metadata/ROADMAP.md) and current module documents
  for canonical status and behavior.
- AQL DDL currently owns a separate in-memory `SchemaRegistry`; it does not
  persist through `SchemaManager` or install indexes, and the metadata-to-AQL
  snapshot adapter has no production call site. See the canonical
  [AQL DDL roadmap](../../src/query/AQL_DDL_ROADMAP.md) for the production
  integration task; `META-CONTRACT-03` remains the descriptor/enforcement
  contract.

## Schema override lifecycle

- `SchemaManager` loads `config:schema:<table>` records during construction.
  An override is accepted only when its JSON field shape and parsed schema
  validate and the descriptor `name` exactly matches the key suffix. Invalid
  records are warning-logged and excluded; existing data can still yield an
  inferred schema through normal discovery. The loader does not repair or
  delete rejected records.
- `setTableSchema()` retains the boolean contract; the detailed
  `setTableSchemaWithResult()` reports invalid input versus persistence
  failure. Both require table-key/name identity and commit through a
  synchronous-WAL RocksDB transaction before publishing to the in-memory maps.
- `patchTableSchemaWithResult()` additionally distinguishes a missing table.
  PATCH uses the current cache/custom override and does not discover an
  uncached table. Failed validation or storage leaves the previously published
  schema unchanged. Successful set/patch publication updates the table and
  relationship caches together: `graph_edge` adds or replaces a `node -> node`
  relationship and a non-edge type removes the prior relationship.
- HTTP PUT/PATCH map invalid or missing-target requests to 400 and persistence
  failures to 500. Client disconnect is not cancellation; a client cannot
  infer that an in-progress write failed.
- Schema write/delete acknowledgment follows synchronous WAL commit. A process
  stop between that commit and local cache publication is still possible, but
  a POSIX SIGKILL test verifies construction reloads the committed table and
  relationship before local publication occurred. PUT/PATCH/DELETE lock the authoritative
  storage key while mutating, and refresh reloads the complete validated
  override snapshot, so separate managers converge at TTL expiry or explicit
  refresh. This is bounded eventual read coherence, not push notification. It
  does not prove that declared indexes were installed/backfilled. Focused
  concurrency and two-manager tests passed under ThreadSanitizer without a race
  report. A real 1,000-table RocksDB stress test passed, and cache benchmarks
  now cover 1,000/10,000 tables; representative hardware and approved
  p95/p99/SLO evidence remain open. The release manifest and runner now
  classify helper-only sources, execute five independent processes per mapped
  case, and record p50/p95/p99, peak RSS, commands, seed, and host context
  without claiming a pass.

## Consistency outcomes

- `scan_failed` is an unavailable/incomplete scan, and `scan_truncated` marks
  the bounded 5,000-key orphan scan as partial. Neither is a healthy complete
  reconciliation.
- Optional collaborators are not checked when omitted; an empty report cannot
  be interpreted as evidence that those check surfaces are healthy.

## Validation entry points

- Schema mutation and reload regressions are registered in
  [`tests/metadata/CMakeLists.txt`](../../tests/metadata/CMakeLists.txt) under
  `SchemaManagerFocusedTests`. Coverage includes close/reopen recovery,
  invalid persisted-override fallback, relationship-cache retyping, and
  concurrent set/patch/refresh reads.
- HTTP metadata handler tests are registered there under
  `SchemaApiMetadataSecurityFocusedTests`.
- Consult the [API contract](../../src/metadata/API.md),
  [architecture evidence](../../src/metadata/ARCHITECTURE.md), and
  [operations guidance](../../src/metadata/OPERATIONS.md) before changing
  lifecycle or failure behavior.

## Remaining release evidence

- Process-stop windows between storage acknowledgment and local publication
  remain untested.
- Concurrent mutations and refreshes across real manager instances need
  dedicated evidence; the per-instance cache mutex does not provide
  cross-manager coherence.
- Restart checks should verify identity and storage state; invalid persisted
  overrides are ignored rather than migrated or repaired automatically.
