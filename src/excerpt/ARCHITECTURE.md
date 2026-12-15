---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt architecture

## Current module boundary

`themis_excerpt` owns versioned knowledge-entity, profile, excerpt-draft and
synthesis-draft data shapes. It also checks excerpt and synthesis references
against bounded caller-supplied snapshots. It is an independent C++ library,
not the old Wiki plugin under a new name. Standalone and root-project
development installs export the `ThemisExcerpt::themis_excerpt` CMake target.
The Developer Wiki remains repository engineering context and is not Excerpt
runtime data.

### Provides

- `SourceProvider` SPI and `admitEntitySourceBinding`: exact source revision
  resolution, current-rights lookup and fail-closed binding admission. Admission
  requires a trusted-host `SourceRightsObservation` and rejects stale, future,
  or provider validity-window mismatches. Each provider validity boundary is
  independently optional (`0` is unbounded); the check supports from-only,
  until-only, both-bounded and both-unbounded windows, and uses overflow-safe
  resolved/observed age comparison. The SPI has no concrete Wikipedia or
  other provider implementation in this module.
- `decodeKnowledgeEntity` / `encodeKnowledgeEntity`: strict base plus exactly
  one matching domain or personal profile.
- `decodeExcerptDraft` / `encodeExcerptDraft`: draft-only quotations or
  paraphrases, separate annotations and source locators.
- `checkExcerptDraftBindings`: exact source/revision selector matching against
  a bounded entity-scoped binding snapshot.
- `decodeSourceRevision` / `encodeSourceRevision` and
  `decodeEntitySourceBinding` / `encodeEntitySourceBinding`: closed version-1
  DTO codecs for immutable source revisions and entity-scoped binding
  revisions. These validate shape only; the trusted host still owns
  authoritative source resolution, rights, persistence and revocation.
- `decodeSynthesisDraft` / `encodeSynthesisDraft` and
  `checkSynthesisDraftReferences`: draft-only claims and exact excerpt-revision
  matching against a bounded entity-scoped snapshot.

Public headers are under `include/excerpt/`; implementation is under this
directory. The public CMake target is `themis_excerpt`.

### Consumes

The implementation depends on `nlohmann_json` for bounded JSON codecs. It has
no production dependency on Agent Skills, LLM inference, Wiki, RocksDB,
authorization, or RAG. The root build registers the module before focused
tests; both root and standalone CMake projects install the library and export
the package, while the root install provides the public headers through the
common SDK include-tree rule.

## Provider/consumer handoff and trust

Source-specific providers resolve immutable source revisions, origin/locator
metadata and current-rights records. The trusted host supplies authenticated
tenant/entity context, makes source-admission and per-operation authorization
decisions, resolves current binding revisions, and constructs the candidate
snapshots passed to the pure checkers. A successful checker call means only
that the supplied bounded values are structurally valid and mutually
consistent. It does not prove that a provider or snapshot is authoritative,
that a source or binding is admitted/current, or that a principal has rights.

The `agent_skills` registry and `llm` adapter remain separate providers; Excerpt
does not discover or execute skills. The host may coordinate them only after
the independent module contracts and host authorization are implemented.
The selected storage direction remains a backend-neutral Excerpt repository
contract. A separate internal server adapter now provides a bounded
`TransactionManager`/RocksDB implementation for the version-1 base/profile
aggregate: atomic create and replacement, coherent reads, expected logical
revisions, and durable idempotency outcomes. It is not a backend-neutral
interface, does not persist source bindings, and has no production ingress or
host attachment.

### Trusted-server adapter and authorization boundary

### Disclosure lease prototype

The four Excerpt HTTP operations share `DisclosureLeaseManager` and
`IDisclosureRevalidator`. They are:

- `GET /api/v1/excerpts/entities/{id}`
- `GET /api/v1/excerpts/drafts/{id}`
- `GET /api/v1/excerpts/synthesis/{id}`
- `POST /api/v1/excerpts/disclosures`

The trusted host must provide the central revalidator. Acquisition and final
response completion revalidate binding/source state; missing revalidators,
unknown rights, revocation and expiry fail closed. Cross-tenant input is 403,
and a missing host materializer also fails closed with 503. The host attaches
both dependencies through explicit `HttpServer` setters; no 200 success response
is synthesized by the disclosure handler itself.
`SourceBindingDisclosureRevalidator` bridges an injected `SourceProvider` and
durable `BindingHistoryProvider` into `IDisclosureRevalidator`. It does not
create a default provider or binding store; deployed hosts must inject
authoritative implementations. Without those implementations, disclosure
remains 503.
`SnapshotSourceProvider` and `SnapshotBindingHistoryProvider` are bounded
host-held adapters for already-authoritative revisions, current-rights records
and immutable binding histories. They reject duplicate, missing and out-of-scope
records. `CompositeSourceProvider` routes exact source IDs to unique borrowed
providers. These adapters do not discover, fetch or durably persist authority.
The server also provides `ExcerptBindingStore`, which persists append-only
binding revisions through tenant-exact authorization and OCC. This establishes
durable history, but does not establish external source-rights authority.
`ExcerptRightsStore` persists host-authoritative current-rights snapshots under
tenant-exact authorization and OCC, including Allowed/Denied/Unavailable
transitions. It remains fail-closed without a trusted disclosure identity and
does not infer or discover rights.
`HttpServer::configureExcerptDisclosure()` composes these stores with
`SourceBindingDisclosureRevalidator` and `ExcerptDisclosureMaterializer`.
Successful materialization covers entity, excerpt-draft and synthesis reads
after a fresh durable binding and rights decision. Publication is a separate
reviewed operation and is not enabled by a read route.
Durable `ExcerptDraftStore` and `SynthesisDraftStore` are now available under
tenant-exact authorization and OCC. The disclosure materializer serves these
draft records only after the enclosing entity binding/rights admission; excerpt
locators must exactly match the selected binding and source revision, while
synthesis references must resolve exact persisted excerpt revisions.
`ExcerptPublicationStore` requires two distinct same-tenant identities, exact
`write` and `approve` grants, a live Allowed rights record, exact artifact
revision, SHA-256 digest and append-only publication revision. No HTTP
publication enablement is implied by the store.
`ExcerptPublicationApiHandler` exposes reviewed-only GET/POST adapter routes.
The POST body requires a separate approver bearer credential; the store repeats
tenant, scope and credential validation. Without explicit
`HttpServer::configureExcerptDisclosure()`, both routes fail closed with 503.
The configured real-HTTP path is evidence-backed for entity read and reviewed
publication GET/POST; Draft/Synthesis writes and external provider certification
remain separate gates.
authentication failure is 401, and unavailable revalidation is 503. The routes
have no enable switch and never materialize source content when final
revalidation is denied.
POST disclosure materialization requires `data:write`; the three read
operations require `data:read`. Malformed JSON, non-object bodies and invalid or
empty entity/binding/source selectors return HTTP 400. Binding revisions are
strict positive decimal `uint64_t` values: signs, fractions, whitespace,
overflow and zero are rejected. Lease retention is bounded and expired entries
are pruned; capacity eviction and explicit revocation remain fail-closed.

[`PolicyEngine::authorizeTenantCollection`](../../include/server/policy_engine.h)
grants an exact principal/tenant/collection/action tuple for `read`, `write`,
`delete` or `approve`; empty policy sets and unsupported external evaluators fail
closed. Its commit fence protects the local policy generation only. The
[`TenantEntityOperationService`](../../include/server/tenant_entity_operation_service.h)
composes that fence with credential-revision and tenant-directory fences through
[`TransactionManager::commitTransactionWithFence`](../../include/transaction/transaction_manager.h),
and the internal
[`TrustedExcerptEntityRepository`](../../src/server/excerpt_entity_repository.h)
uses it for exact `read`/`write` grants and fenced aggregate operations. The
repository derives its logical collection from the tenant-scoped entity ID;
neither that ID nor persisted `policy_ref` grants access.

[`McpServer`](../../src/server/mcp_server.cpp) routes `put_entity` and
`delete_entity` through this service only when it is injected; `get_entity`
remains disabled. In this checkout, the service-attachment call appears in a
test fixture, not a production host construction path, and the service is not
wired into the HTTP entity handler. The repository is callable only from
trusted server code; no Excerpt route or production host attachment exists.
The host must also enforce authorization at the actual read-disclosure
boundary. Current source providers still lack the rights/currentness contract
required for source admission and binding writes.

### Existing ingestion seams (content adapters, not rights providers)

The shared
[`ImportOptions`](../../include/importers/importer_interface.h) permission
callback is optional and, when supplied, checks only `("import", "write")`.
[`SourceConfig`](../../include/ingestion/ingestion_manager.h) identifies a
configured connector by `source_id` and location; its in-memory lineage records
identify an ingestion run and outcome, not an immutable source revision or
current usage rights. These are potential content-adapter inputs, not an
Excerpt `SourceProvider` contract. The trusted host must independently resolve
and retain source revision, locator, origin and current rights before creating
an entity binding or excerpt. The accepted G1/G2 source-revision and
entity-binding baseline is documented in the
[data-contract SOT](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#accepted-source-revision-and-entity-binding-baseline);
it is not implemented by these adapters.

### Transactional storage implementation and remaining boundaries

The generic [`IStorageEngine`](../../include/themis/base/interfaces/storage_interface.h)
exposes key/value operations and scans, not transactional or conditional
revision writes. The internal adapter stores a base and exactly one matching
profile in one `BaseEntity` JSON row and uses `TransactionManager` OCC for
create/replace, with a durable operation record for retries and unresolved
outcomes. The focused server test uses a real RocksDB fixture. These guarantees
apply only to this adapter's writes; OCC markers are not shared by every
supported writer. Source-binding persistence, expiry/cleanup, restore evidence,
and broader recovery guarantees remain open.

## Failure, lifetime and concurrency

Codecs and snapshot checkers borrow inputs for the duration of a call and
return owned values. They are stateless; independent calls may run
concurrently. Invalid JSON, unsupported versions, malformed or duplicate
fields, invalid scope, unresolved references and fixed resource-limit
violations return `KnowledgeEntityErrorCode::InvalidArgument` with
non-content-bearing diagnostics. Allocation failures propagate.

Snapshot success is not a transaction, freshness check, authorization
decision, persistence result or publication fence. Callers must not use it as
a substitute for rechecking policy or committing the exact contributing
revisions atomically.

## Validation and open gaps

`tests/excerpt/` contains focused contract tests and a standalone installed
consumer; a build-free CMake configure/install regression configures a relocated
root-package consumer without compiling it. On 2026-12-11, the Windows Debug
Community build compiled `themis_excerpt` and
`module_excerpt_knowledge_entity_focused`; the
`knowledge_entity_excerpt_FocusedTests` CTest passed 1/1. A relocated root
development-package consumer including the source-revision and binding APIs
also built and passed 1/1. The standalone Windows Debug build passed both its
focused suite and relocated installed-package consumer (2/2 CTests); the
standalone Windows Release build passed the same 2/2 CTests. Source admission,
durable persistence, current-rights
enforcement, lifecycle transitions, publication fencing, RAG and old Wiki
cutover remain open in the [module roadmap](ROADMAP.md) and canonical
[data-contract specification](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md).
