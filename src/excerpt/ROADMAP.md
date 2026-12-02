---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-02"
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

**Maturity: contract library / pre-production.** The independent
`themis_excerpt` target implements version-1 knowledge base/profile codecs,
draft-only excerpt and synthesis codecs, and bounded in-memory reference
checks for excerpt source bindings and synthesis excerpt revisions. Focused
tests exercise shape, exact references and failure bounds. None of these
operations provides persistence, trusted source admission, authorization,
publication or runtime Wiki migration. Root release status remains governed
by [`ROADMAP.md`](../../ROADMAP.md); this module roadmap tracks Excerpt work.
The user directed a hard `llm_wiki` cutover to Excerpt on 2026-12-02. That
direction does not mean the runtime migration, operation mapping, storage
integration or data conversion has been implemented or verified.

## In Progress

- [x] EXC-E02 bounded source-binding consistency: validate excerpt source
  selectors against caller-supplied same-entity binding snapshots without
  treating a match as authorization or admission. Standalone and Root
  Community focused targets pass. Authoritative source/provider ownership,
  rights and durable admission remain open in the broader EXC-E02 gate.
  (Target: evidence/binding contract gate)
- [~] EXC-E01/E02 contract quality: retain closed versioned shapes, bounded
  inputs, non-content-bearing errors and separate domain/personal, source,
  evidence and skill identities. (Target: contract gate G2)

## Planned Features

- [?] Define authoritative source revision and binding admission contracts,
  including rights, origin, content identity, revocation and host-owned
  resolution. The inspected
  [`SourceConfig`](../ingestion/API.md#inputs-outputs-and-defaults) identifies
  an ingestion source by ID, type and location but does not establish immutable
  revision identity or usage rights. The
  [`WikipediaRevisionRecord`](../../include/importers/wikipedia_types.hpp) is
  a Wikipedia-specific revision record, not a shared source contract. The
  generic [`IAuthorizationPolicy`](../../include/auth/authorization_policy.h)
  has no approved Excerpt subject/resource mapping or admission role. Before
  implementation, select the authoritative source owner and define revision
  identity/digest, locator stability, rights authority and revocation, and
  trusted-host resolution. (Target: source gate)
- [?] EXC-E03: Add trusted host/storage adapters with atomic base/profile
  creation, expected-revision writes, durable retries and explicit conflict
  outcomes. Blocked until the integration owner selects the canonical host
  identity/policy provider and a storage adapter contract with atomic
  conditional writes. The generic `IStorageEngine` interface has no
  compare-and-write operation; `RocksDBWrapper::TransactionWrapper` is a
  backend-specific option, not an approved generic contract. Caller-supplied
  entity/context DTOs must not be treated as trusted authority. (Target:
  integration gate G2)
- [ ] Rehearse versioned migration, quarantine, reindex and restore from
  identified deployed Wiki formats after consumer and ownership inventory.
  (Target: migration gate G4)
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
- [?] Select the authoritative source owner and define admission, rights,
  revision identity, revocation and host resolution before exposing mutation
  operations; see the source-gate evidence above.
- [?] Select the trusted host identity/policy provider and approve storage
  transaction, expected-revision, retry/idempotency and conflict semantics
  before exposing entity mutation APIs.

### Phase 2 — Core Implementation

- [x] Implement version-1 base/profile and draft codecs.
- [x] Implement bounded excerpt-to-source-binding and
  synthesis-to-excerpt-revision checks over caller-provided snapshots.
- [ ] Implement the separately approved source revision and binding
  persistence contracts.

### Phase 3 — Error Handling & Edge Cases

- [x] Reject invalid versions, duplicate/unknown fields, scope mismatches,
  unresolved exact references and configured fixed bounds.
- [ ] Specify and implement durable conflict, retry, revocation and partial
  ingestion outcomes at the trusted host boundary.

### Phase 4 — Tests

- [x] Exercise codecs, domain/personal separation and exact snapshot matching
  in focused unit tests.
- [ ] Add live persistent-store, restart, source-rights, race, revocation and
  rollback tests after selecting the production adapter.

### Phase 5 — Performance / Hardening

- [x] Bound JSON documents, nesting, collection counts and reference snapshots.
- [ ] Measure representative ingestion and retrieval workloads and verify
  resource use, concurrency, recovery and tenant isolation.

### Phase 6 — Documentation & Acceptance

- [x] Record public contracts, module boundaries and current limitations.
- [ ] Complete configured project matrix, cutover rehearsal, operations
  procedures and maintainer acceptance before any production claim.

## Production Readiness Checklist

- [x] Standalone target and focused contract-test registration exist.
- [ ] Authoritative sources, rights and entity bindings are implemented.
- [ ] Persistence, lifecycle and revision conflict handling are durable.
- [ ] Authorization, revocation and publication use trusted host enforcement.
- [ ] Existing Wiki consumers and formats are inventoried and migrated.
- [ ] Representative reliability/performance evidence and operator procedures
  are reviewed.

## Known Issues & Limitations

Snapshot checks cannot authenticate or authorize their caller and trust only
the bounded values passed to them. Source existence, admission, rights,
fidelity, freshness and atomic publication are unverified. No deployed Wiki
migration, production serving host, persistence adapter, RAG path or skill
executor is part of this module slice. The generic `IStorageEngine` contract
provides key-value operations and scans but no atomic conditional write or
multi-record transaction. The available RocksDB transaction wrapper is
backend-specific; no host/storage adapter has been selected or proven for
atomic base/profile readiness and revision conflict handling.

## Breaking Changes

No Wiki SDK or persisted-data cutover has occurred. New Excerpt interfaces are
versioned independently; no compatibility alias or automatic legacy fallback
is provided.
