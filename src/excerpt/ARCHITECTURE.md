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
interface and does not persist source bindings. `HttpServer` recognizes the
create, read, replace and operation-resolution routes but returns `503` before
calling the dedicated `ExcerptEntityApiHandler`. Mutation outcomes also
contain protected metadata, so the network gate covers all four operations.
The internal handler is not a revocation-safe network disclosure boundary.

### Trusted-server adapter and authorization boundary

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
remains disabled. In this checkout, that MCP service-attachment call appears
in a test fixture, not a production MCP host construction path. The generic
`EntityApiHandler` is separate from the Excerpt-specific HTTP handler. The
repository is callable only from trusted server code; the Excerpt HTTP routes
are fail-closed in `HttpServer`. The host must enforce authorization at the
actual disclosure boundary before enabling those routes. Current source
providers still lack the rights/currentness contract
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
Before the network gate, the live TLS listener test for create/replay,
replace/replay, operation resolution and read passed in the isolated Windows Debug
`windows-debug-hnsw-isolated` profile on 2026-12-12. The enclosing API
integration CTest passed after transaction recovery assertions were corrected
to inspect the relational record. That historical test also verified denial
between requests after policy, tenant or credential revocation; policy and
tenant restoration permitted access again. It did not test revocation during
transmission, and no longer describes current network availability. Production PKI/mTLS,
source-rights enforcement and host authorization for evidence/read disclosure remain
unverified; see the [module roadmap](ROADMAP.md).
