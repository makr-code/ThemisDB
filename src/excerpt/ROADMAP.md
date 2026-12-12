---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-12"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt module roadmap

## Current Status

**Maturity: contract library plus bounded trusted-server persistence slice /
pre-production.** The independent
`themis_excerpt` target implements version-1 knowledge base/profile codecs,
draft-only excerpt and synthesis codecs, versioned source-revision and
entity-binding DTO codecs, and bounded in-memory reference checks for excerpt
source bindings and synthesis excerpt revisions. Focused tests exercise shape,
digest/state validation, exact references and failure bounds. A separate
internal server adapter now persists a base and exactly one matching profile
in one JSON aggregate row using `TransactionManager` OCC. It provides
tenant-scoped create/read/replace, logical-revision checks, durable idempotency
outcomes and the existing exact-grant/commit-fence service. It is not part of
the standalone library. `HttpServer` recognizes the dedicated Excerpt routes
but currently returns `503` before invoking the handler. Network ingress and
production disclosure authorization are not ready. Source admission/current rights, publication and
runtime Wiki migration remain unimplemented. Root release status remains governed
by [`ROADMAP.md`](../../ROADMAP.md); this module roadmap tracks Excerpt work.
The user directed a hard `llm_wiki` cutover to Excerpt on 2026-12-02. That direction does not mean the
runtime migration, production deployment/hardening, source rights or data conversion
has been implemented or verified.
The user accepted G1/G2 on 2026-12-11, authorizing implementation against the
documented first-slice direction. External deployments remain unverified; this
acceptance does not mark source rights, persistence, runtime wiring or G3-G6
cutover evidence complete.

## In Progress

- [x] EXC-E02 bounded source-binding consistency: validate excerpt source
  selectors against caller-supplied same-entity binding snapshots without
  treating a match as authorization or admission. Standalone and Root
  Community focused targets pass. The working responsibility split assigns
  immutable revision metadata and current-rights record resolution to each
  source-specific provider, while the trusted host owns admission and
  per-operation authorization. Concrete providers, rights semantics and
  durable admission remain open in the broader EXC-E02 gate.
  (Target: evidence/binding contract gate)
- [~] EXC-E01/E02 contract quality: retain closed versioned shapes, bounded
  inputs, non-content-bearing errors and separate domain/personal, source,
  evidence and skill identities. (Target: contract gate G2)

## Planned Features

- [~] EXC-E02 source-authority boundary: use source-specific providers for
  immutable revision identity, digest, origin/locator resolution and current
  rights-record lookup; the trusted host owns source admission and
  per-operation entity authorization. A bounded
  `SnapshotSourceRevisionProvider` now provides exact revision/right-snapshot
  resolution and fail-closed behavior for missing, ambiguous, revoked, unknown
  and duplicate rights. `admitSourceUse()` additionally requires an active
  binding, exact source/revision identity, matching rights reference and
  Granted rights. `CompositeSourceRevisionProvider` routes one exact source ID
  to at most one borrowed provider and rejects unknown or duplicate
  registrations. `WikipediaSourceRevisionProvider` resolves exact Wikipedia
  revision text/digest/origin from an imported snapshot but deliberately
  returns Unknown rights and never grants source use. It is not an
  authoritative external rights or revocation provider. This working topology was selected
  under the user's request to choose pragmatic defaults when unavailable; it
  does not name or verify any deployed provider. `SourceConfig`,
  `WikipediaRevisionRecord` and generic `IAuthorizationPolicy` do not
  implement the complete boundary. Identify each deployed source family and
  verify its provider and revocation semantics before enabling it. (Target:
  source gate)
- [ ] Implement source-specific `SourceRevision` providers and current-rights
  record lookups for inventoried source families. The selected responsibility
  split keeps source admission and per-operation authorization at the trusted
  host; durable binding persistence is tracked under EXC-E03. Version-1 DTO
  codecs are implemented;
  the Windows Debug Community target and relocated package consumer passed on
  2026-12-11. They do not implement a provider or persistence. The contract
  target is the
  [G1/G2 source-revision baseline](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#accepted-source-revision-and-entity-binding-baseline);
  it does not imply a running provider. The inspected
  [`SourceConfig`](../ingestion/API.md#inputs-outputs-and-defaults) identifies
  an ingestion source by ID, type and location but does not establish immutable
  revision identity or usage rights. The
  [`WikipediaRevisionRecord`](../../include/importers/wikipedia_types.hpp) is
  a Wikipedia-specific revision record, not a shared source contract. The
  generic [`IAuthorizationPolicy`](../../include/auth/authorization_policy.h)
  has no approved Excerpt subject/resource mapping or admission role. The
  responsibility split does not establish a concrete provider, source format,
  locator stability or revocation behavior. Keep unauthorized or
  unknown-rights inputs denied until each provider is verified. (Target:
  source gate)
- [~] EXC-E03 trusted-server persistence slice: `src/server/
  excerpt_entity_repository.cpp` stores base/profile as one JSON aggregate row
  and uses `TransactionManager::optimisticPut` for OCC. Create, coherent
  serializable read, expected-logical-revision replace, durable operation
  reservation/outcome, replay, conflict, and safe no-commit/unknown outcomes
  are implemented. The exact collection is derived as `excerpt_` plus
  lowercase hexadecimal entity-ID bytes; reads and writes require explicit
  `TenantEntityOperationService` grants, with the existing credential,
  tenant-directory and policy fences held through transaction completion.
  A dedicated `ExcerptEntityApiHandler` implements in-process
  create/read/replace/resolve handling. `HttpServer` currently rejects all
  four routes with `503` before repository access because neither protected
  documents nor mutation outcome metadata have a revocation-safe transport
  disclosure fence. There is no unsafe network enable switch. Focused direct
  handler tests and one live listener Create/Read process probe passed on
  2026-12-11 before this gate. On 2026-12-12, before the gate,
  `ExcerptApiIntegrationTest.LiveTlsListenerRoundTripsExcerptMutationsAndResolution`
  passed directly in the isolated Windows Debug
  `windows-debug-hnsw-isolated` profile. The test verifies certificate-chain
  and localhost hostname validation, create/replay, replace/replay, operation
  resolution for both mutations, and read of the replaced value over the live
  TLS listener. It also checks denial of subsequent read and resolution
  requests after policy, tenant or credential revocation, with access restored
  after policy and tenant re-enablement. It does not cover revocation during a
  response write. The enclosing `test_api_integration_server_FocusedTests` CTest
  initially failed on a transaction recovery assertion that inspected the
  wrong storage key. After correcting that test to inspect the actual
  relational row and its value, the four focused transaction/TLS cases passed
  directly and the enclosing CTest passed 1/1. Earlier build attempts reported
  profile-specific module-link failures; the current profile
  linked and ran the TLS test, but does not establish that other profiles'
  link configurations are fixed. The focused real-RocksDB CTest
  `test_excerpt_entity_repository_server_FocusedTests` passed 1/1 on
  2026-12-12 in an isolated Windows Debug modular build with gRPC, content and
  LLM modules disabled and Sharding enabled. Production PKI/mTLS, source-rights
  enforcement, and host authorization for evidence and read disclosure remain
  unverified. Historical live round-trip results do not describe the current
  fail-closed network behavior.
  `IStorageEngine` still has no atomic
  compare-and-write operation; this concrete slice intentionally uses the
  existing RocksDB-backed `TransactionManager` path only. New regressions
  verify cross-tenant storage and idempotency isolation for the same entity ID
  and key when both tenants have exact grants. Concurrent identical-payload
  and different-payload same-key tests passed 20/20 direct repetitions.
  Source-rights, read-disclosure, rollback fault-injection and broader recovery
  evidence remains required.
  (Target: integration gate G2)
- [ ] Complete production deployment/hardening, read-disclosure fencing, recovery
  and cleanup policy, source-rights separation, tenant-isolation/race/revocation
  evidence, and data migration before claiming complete EXC-E03/G2.
  Caller-supplied entity/context DTOs must never be treated as authority.
  (Target: integration gate G2)
- [~] Rehearse versioned migration, quarantine, reindex and restore from
  identified deployed Wiki formats after consumer and ownership inventory.
  (Target: migration gate G4)
  - The read-only
    [`excerpt_migration_inventory.py`](../../tools/excerpt/excerpt_migration_inventory.py)
    inventories filesystem files and classifies the three source-backed
    workspace state candidates, including the Python MVP's `wiki-mvp-2`
    format; its `--index-artifact` mode separately inventories `mvp-1`
    artifacts using hashes, counts and shape checks without exposing chunk
    text, source paths or vectors. Neither mode proves writer identity or
    snapshot consistency, inspects RocksDB, maps owners/rights, converts,
    reindexes or restores. Its report is discovery evidence only;
    deployed-format identification and G4 remain open.
  - The G1 crosswalk also identifies `llm::JsonWikiIndexReader` and
    `WikiRagSource` as a separate C++ retrieval consumer: it reads chunk text
    and source locations from a `chunks` envelope, ignores cached vectors, and
    can adapt results to RAG candidates. The LLM module roadmap says the core
    plugin is not connected to this index; deployment and trusted
    entity/rights wiring remain unverified. This path is not an Excerpt
    provider. Do not conflate it with `themis::rag::WikiIndexStore`, a separate
    generic ID/text/vector ranking component with no legacy Wiki JSON reader.
- [ ] Deliver authorized source ingestion, evidence review/publication and
  entity-scoped retrieval only after host rights, lifecycle and publication
  fencing are implemented. (Target: functional gate G5)
- [ ] Integrate with Agent Skills and RAG through a trusted host only, retaining
  verifiable selected revisions and aggregate authorization/budget checks.
  (Target: integration gate)

## Implementation Phases

### Phase 1 — Design / API Contract

- [x] Define distinct entity, profile, excerpt and synthesis identities.
- [x] Define caller-supplied source binding snapshots as consistency inputs;
  bounded snapshot consistency checks are implemented.
- [~] Apply the source-specific provider / trusted-host responsibility split
  defined above; identify and verify concrete providers and current-rights
  behavior before enabling source admission or mutation operations.
- [~] Implement and test the bounded RocksDB/TransactionManager adapter and
  exact tenant/entity read/write policy mapping described in the canonical
  data specification. A backend-neutral abstraction, production deployment
  profile, disclosure boundary and source-rights contract remain open.

### Phase 2 — Core Implementation

- [x] Implement version-1 base/profile and draft codecs.
- [x] Implement bounded excerpt-to-source-binding and
  synthesis-to-excerpt-revision checks over caller-provided snapshots.
- [x] Implement version-1 source-revision and entity-binding DTO codecs; the
  focused Windows Debug Community target and relocated package consumer pass.
  Source-provider integration and durable persistence remain open.
- [x] Implement the internal server persistence adapter for one base/profile
  aggregate row, OCC create/replace, coherent read, exact server grants/fences
  and durable idempotency outcomes. It is not standalone-library code or
  production deployment/read-disclosure enforcement.

### Phase 3 — Error Handling & Edge Cases

- [x] Reject invalid versions, duplicate/unknown fields, scope mismatches,
  unresolved exact references and configured fixed bounds.
- [ ] Specify and implement durable conflict, retry, revocation and partial
  ingestion outcomes at the trusted host boundary.

### Phase 4 — Tests

- [x] Exercise codecs, domain/personal separation and exact snapshot matching
  in focused unit tests. The source-revision/binding codec cases passed in
  the Windows Debug Community target (1/1 CTest); the standalone focused suite
  and relocated package consumer passed 2/2 CTests in both Windows Debug and
  Release standalone builds on 2026-12-11.
- [~] Add live persistent-store, restart and retry tests for the adapter using
  real `TransactionManager`/RocksDB fixtures. Restart/retry, policy revocation,
  live requester-credential revocation, tenant-directory disable/re-enable,
  cross-tenant read/mutation/status denial,
  cross-tenant isolation with valid exact grants for the same entity ID and
  idempotency key, and concurrent identical/different-payload same-key creates
  are covered on 2026-12-12. Both same-key race tests passed 20/20 direct
  repetitions. The earlier parallel replacement case passed 20/20 direct
  repetitions after the focused Windows Debug target was rebuilt with GTest-only
  linkage. Durable terminal-state replay now covers committed, no-commit,
  unresolved/pending and corrupt operation records in a real-RocksDB fixture.
  Source-rights, rollback fault-injection and broader recovery tests remain open.
- [x] Execute the historical pre-gate test-certificate TLS listener round trip for
  create/replay, replace/replay, operation resolution and read. The focused
  GoogleTest and enclosing API CTest passed in `windows-debug-hnsw-isolated`
  on 2026-12-12. (Target: integration gate G2)

### Phase 5 — Performance / Hardening

- [x] Bound JSON documents, nesting, collection counts and reference snapshots.
- [ ] Measure representative ingestion and retrieval workloads and verify
  resource use, concurrency, recovery and tenant isolation.

### Phase 6 — Documentation & Acceptance

- [x] Record public contracts, module boundaries and current limitations.
- [ ] Complete configured project matrix, cutover rehearsal, operations
  procedures and maintainer acceptance before any production claim.

## Production Readiness Checklist

- [x] Standalone Windows Debug library and focused target build; the focused
  suite and relocated installed-package consumer passed 2/2 CTests in both
  Windows Debug and Release standalone builds on 2026-12-11.
- [x] Root and standalone development installs export
  `ThemisExcerpt::themis_excerpt`. The relocated root development-package
  consumer built and passed 1/1 CTest, and the standalone installed-package
  consumer built and passed in the Debug and Release 2/2 standalone CTest runs
  on 2026-12-11. On 2026-12-11, the standalone Windows Release package
  consumer also passed after explicit MSVC/SDK environment setup and exercised
  `SnapshotSourceRevisionProvider` plus `admitSourceUse()` through the
  relocated public package.
- [ ] Authoritative sources, rights and entity bindings are implemented.
- [~] The bounded aggregate persistence, logical revision conflict and
  idempotency slice uses real RocksDB/TransactionManager transactions;
  lifecycle, production wiring, full recovery, race and rollback evidence
  remain open.
- [ ] Authorization, revocation and publication use trusted host enforcement.
- [ ] Existing Wiki consumers and formats are inventoried and migrated.
- [ ] Representative reliability/performance evidence and operator procedures
  are reviewed.

## Known Issues & Limitations

Snapshot checks cannot authenticate or authorize their caller and trust only
the bounded values passed to them. Source existence, admission, rights,
fidelity, freshness and atomic publication are unverified. No deployed Wiki
migration, production deployment/read-disclosure fence, RAG path or skill
executor is part of this module slice. The internal adapter uses the
RocksDB-backed TransactionManager and is backend-specific; other storage
engines, host disclosure fencing, source-rights currentness, lifecycle and
operational recovery remain unsupported.

## Breaking Changes

No Wiki SDK or persisted-data cutover has occurred. New Excerpt interfaces are
versioned independently; no compatibility alias or automatic legacy fallback
is provided.
