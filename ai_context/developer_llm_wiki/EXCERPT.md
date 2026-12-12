---
Author: "ThemisDB Team"
Created: "2026-12-02"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Excerpt module context

## Scope and source priority

This page is operational context for contributors, not a product runtime
contract. The module-local [README](../../src/excerpt/README.md),
[architecture](../../src/excerpt/ARCHITECTURE.md), and
[roadmap](../../src/excerpt/ROADMAP.md), together with the
[data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md) and
[Excerpt cutover ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md),
are authoritative. Root [`ROADMAP.md`](../../ROADMAP.md) governs project
release status.

## Product Excerpt versus Developer Wiki

| Concern | Themis Excerpt | Developer Wiki |
|---|---|---|
| Purpose | Product-side, source-backed knowledge for Domain and Personal Entities, including excerpts and synthesis drafts. | Repository-derived operational context for coding agents and contributors. |
| Location | `include/excerpt/`, `src/excerpt/`, `tests/excerpt/`. | `ai_context/developer_llm_wiki/`, synchronized by `scripts/ai-dev-llm-wiki-sync.py`. |
| Runtime role | A standalone `themis_excerpt` contract library plus bounded server persistence; `HttpServer` recognizes but currently rejects Excerpt routes with `503`. | Documentation only; it is not a runtime data provider, entity store, or authorization source. |
| Authority | Module contracts define supported Excerpt data shapes and bounded checks. | Root/module source-of-truth documents outrank this generated/curated summary. |

The pre-existing [`llm_wiki`](../../src/llm_wiki/README.md) module and related
plugin/SDK contracts are not silently renamed or treated as equivalent to
Excerpt. The user directed a hard breaking cutover to Excerpt on 2026-12-02;
this confirms the target, not implementation or completion of the migration.
The user accepted G1/G2 on 2026-12-11, authorizing implementation against the
documented first-slice direction. This does not verify external deployments,
production host wiring, or G3-G6 cutover/release evidence.
The accepted `SourceRevision` / `EntitySourceBinding` baseline and JSON
contract are documented in the
[data-contract SOT](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#accepted-source-revision-and-entity-binding-baseline).
The working implementation topology assigns immutable revision/origin/locator
metadata and current-rights record lookup to source-specific providers, while
the trusted host owns admission and per-operation authorization. The standalone
`themis_excerpt` target remains independent. A separate internal
`TrustedExcerptEntityRepository` under `src/server/` uses the RocksDB-backed
`TransactionManager` for one-row base/profile aggregates, OCC logical
revisions and durable idempotency outcomes. It uses
`TenantEntityOperationService` exact grants and commit fences; dedicated
`HttpServer` routes are recognized but fail closed, and production deployment and
source-rights/currentness remain unimplemented. Actual read-disclosure
authorization also remains an open host responsibility.
The ADR includes a source-backed operation crosswalk; no legacy method is
considered migrated by symbol renaming alone. Their inventory and remaining
gates are governed by the ADR and module roadmap.

The current checkout has two separately built Wiki implementations: the root
static `themis_llm_wiki` target and a shared plugin built from the tracked
`plugins/themisdb_llm_wiki/` tree. Their implementation, workspace-orchestrator
and factory sources differ. Root installation copies `include/llm_wiki/`, but
the root modular install-target list excludes `themis_llm_wiki`; the separate
plugin CMake file has install rules for its library, plugin and headers.
Excerpt installs a static CMake package with contracts/codecs from standalone
and root-project development installs, not a replacement runtime. On
2026-12-11, the Windows Debug Community target compiled and the focused
`knowledge_entity_excerpt_FocusedTests` CTest passed 1/1. A relocated root
development-package consumer including the new source-revision/binding APIs
also built and passed 1/1. The standalone Windows Debug and Release builds
each passed the focused suite and relocated installed-package consumer (2/2
CTests per build). This validates the in-tree contract/package path, not a
replacement runtime.
`scripts/archive-version.sh` and root CPack exclude this tracked plugin tree
from Community and Minimal source archives.
Runtime install and ZIP staging also copy runtime directories from the source
tree, so the central `RuntimeLayout.cmake` policy excludes the Wiki source tree
from those editions while preserving other editions' behavior. Registration
also rejects `WITH_PRIVATE_LLM_WIKI=ON` in Community/Minimal, so the plugin's
explicit install rules cannot bypass that filter.
Temporary-repository and build-free CMake probes verified these local package
rules, not published releases. These are repository build declarations, not
evidence of deployed package contents or source ownership; see the ADR's
[build, plugin and test ownership inventory](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot).

## Verified implementation boundary

`themis_excerpt` provides versioned JSON codecs for a knowledge-entity base,
domain/personal profiles, source revisions, entity-source bindings, excerpt
drafts and synthesis drafts. The bounded `checkExcerptDraftBindings` check
compares an excerpt's source selectors with an entity-scoped snapshot supplied
by its caller. These checks establish structural and exact-reference
consistency only; they do not prove source provenance, current rights,
admission, authorization, freshness, or publication readiness.

The standalone module does not provide durable entity storage. The separate
trusted-server adapter persists the base and exactly one matching profile as
one versioned JSON row through `TransactionManager::optimisticPut`, with
serializable coherent reads and durable idempotency state. Create,
expected-logical-revision replace, create conflict, retry/replay and explicit
no-commit/unknown outcomes are covered by a focused test source using a real
RocksDB fixture; the focused Windows Debug CTest passed on 2026-12-11. Its host
authorization uses exact derived tenant/collection grants and the existing
credential, tenant-directory and policy commit fences. The dedicated
`ExcerptEntityApiHandler` implements trusted in-process operations.
`HttpServer` recognizes create/read/replace/resolve routes but returns `503`
before the handler to prevent unprotected network disclosure, including
mutation outcome metadata. Earlier live loopback and TLS round trips predate
this gate and do not describe current availability. The host must implement
revocation-safe disclosure before enabling network ingress.
The handler distinguishes missing/invalid credentials (`401`) from
authenticated scope, tenant or repository-policy denial (`403`) and
authentication-provider outage (`503`); denial responses do not disclose the
entity payload.
Request envelopes reject unknown fields and conflicting header/body
idempotency keys; read bodies, query parameters, fragments, malformed
percent-escapes and encoded path separators are rejected before repository
access. Entity IDs are percent-decoded once.
Before the network gate, the test-certificate TLS loopback test used peer-chain
and `localhost` hostname verification. On 2026-12-12,
`ExcerptApiIntegrationTest.LiveTlsListenerRoundTripsExcerptMutationsAndResolution`
passed directly in the isolated Windows Debug
`windows-debug-hnsw-isolated` profile. It exercised create/replay,
replace/replay, resolution of both operations and read of the replaced value.
The enclosing `test_api_integration_server_FocusedTests` CTest initially failed
because a separate transaction recovery test inspected the wrong storage key.
After correcting the assertion to inspect the relational row and its value,
four focused transaction/TLS cases passed directly and the enclosing CTest
passed 1/1. Earlier build attempts reported profile-specific module-link
failures; this profile linked and ran the test, but does not establish that
other profiles' link configurations are fixed. This does not prove production
PKI, certificate rotation, mTLS policy or deployed network configuration.
Direct handler coverage also verifies that matching committed create/replace
retries return HTTP 200 success responses marked `replayed: true`; a new create
returns HTTP 201. This does not establish a broader live-network idempotency
or recovery gate.
On 2026-12-11, the focused Windows Debug target was corrected to use GTest-only
linkage for this GTest fixture. The real-RocksDB CTest passed 1/1, and the
concurrent same-logical-revision replacement case passed 20/20 direct
repetitions. Policy revocation is covered between requests. In-flight
revocation, production deployment/TLS runtime proof, source-rights enforcement
and power-loss recovery remain absent.
On 2026-12-12, the focused repository CTest passed 1/1 in an isolated Windows
Debug modular build with gRPC, content and LLM modules disabled and Sharding
enabled. The separate live TLS integration test also passed directly in the
`windows-debug-hnsw-isolated` profile; its enclosing API integration CTest
passed after the transaction test correction described above.
The rebuilt suite also registers a durable terminal-state replay case for
committed, no-commit, unresolved/pending and corrupt `excerpt_operations`
records. It verifies the public repository outcome classification rather than
fabricating a source-rights or network-transport contract.
It also contains a cross-tenant regression covering read, create and operation-
status resolution; after both tenants receive exact grants, it verifies
independent storage and idempotency outcomes for the same entity ID and key.
Concurrent identical-payload and different-payload same-key create regressions
both passed 20/20 direct repetitions. The rebuilt focused binary lists 19 cases.
It also contains a live credential-revocation regression: stale requester
handles deny read, replace and resolve; the original live handle remains valid.
It also contains tenant-directory disable/re-enable coverage: disabled tenants
cannot read, mutate or resolve operation status, and stored data remains unchanged.
Source-revision admission, current rights, publication fencing, source
ingestion and completed `llm_wiki` migration remain absent. Do not describe
caller-supplied entity or binding snapshots as trusted host context.

The read-only
[`excerpt_migration_inventory.py`](../../tools/excerpt/excerpt_migration_inventory.py)
inventories filesystem files and classifies three source-backed workspace
state candidates, including the Python MVP's `wiki-mvp-2` format. Its
`--index-artifact` mode separately shape-checks `mvp-1` artifacts using
content-free metadata, hashes and counts; it does not emit chunk text, source
paths or vectors. Neither mode identifies the deployed writer, proves a
consistent snapshot, inspects RocksDB, maps ownership/rights or converts data;
the reports are not G4 migration evidence by themselves.

The G1 crosswalk also identifies `llm::JsonWikiIndexReader` and `WikiRagSource`
as a separate C++ retrieval consumer. It reads chunk text and source locations
from a `chunks` envelope, ignores cached vectors, and can adapt results to RAG
candidates. The LLM module roadmap says the core plugin is not connected to
this index; deployed wiring and trusted entity/rights integration are
unverified. This path is not an Excerpt provider. Do not conflate it with the
separate `themis::rag::WikiIndexStore` generic ID/text/vector ranking
component, which has no legacy Wiki JSON reader.

## Provider and consumer boundary

- **Provides:** versioned Excerpt data contracts, draft codecs, and bounded
  reference checks to a future trusted host.
- **Consumes:** explicit JSON inputs and caller-supplied reference snapshots;
  the module does not resolve them from authoritative storage.
- **Source-provider contract:** `SourceRevisionResolution` and
  `SnapshotSourceRevisionProvider` resolve exact revision/right snapshots and
  fail closed for missing, ambiguous, revoked, unknown or duplicate records.
  `isUseAllowed()` requires an exact revision plus granted rights. The adapter
  is host-held/test snapshot logic, not an authoritative source or rights
  provider and not evidence of deployed source admission.
  `admitSourceUse()` combines an active binding with exact granted resolution
  and rejects revoked, mismatched or missing/unknown rights snapshots.
  `CompositeSourceRevisionProvider` routes exact source IDs to unique providers;
  unknown or duplicate provider registrations fail closed.
  `WikipediaSourceRevisionProvider` maps imported Wikipedia snapshot revisions
  to Excerpt revision identity/digest/origin but always returns Unknown rights;
  it therefore fails source admission until a real rights provider is supplied.
  On 2026-12-11, the standalone Windows Release package consumer passed from a
  relocated install and exercised provider/admission composition through
  `ThemisExcerpt::themis_excerpt`; this is package evidence, not deployed
  source-rights or network-transport evidence.
- **Trusted host:** must resolve identity and current source state, enforce
  admission and per-operation authorization, coordinate persistence and
  revisions, and control publication. The bounded base/profile adapter uses
  the existing exact tenant/collection grants and commit fences; dedicated HTTP
  routes are attached, but production deployment, source-specific providers,
  admission, current-rights records, publication and read-disclosure fencing
  remain open under EXC-E02/E03.
- **Trusted-server persistence adapter:** `TrustedExcerptEntityRepository`
  persists a base/profile aggregate with `TransactionManager` OCC and durable
  idempotency outcomes through `TenantEntityOperationService` exact grants and
  commit fences. It is internal server code; `ExcerptEntityApiHandler` attaches
  dedicated HTTP routes; production TLS deployment, source-rights and evidence
  publication remain open. It does not provide source rights/currentness. The generic
  MCP service attachment remains test-fixture-only and is not Excerpt ingress.
- **Importer boundary:** shared importer permission checks are optional and
  cover only `("import", "write")`; connector `source_id` and in-memory run
  lineage are not immutable source revisions or current-rights decisions.
  Importers can be source-specific content providers only after they implement
  the Excerpt revision/current-rights contract; existing importer callbacks
  are not sufficient.
- **Storage boundary:** `IStorageEngine` is key/value. The internal adapter
  stores the entire Excerpt base/profile JSON document in one `BaseEntity`
  aggregate row through managed `TransactionManager` OCC. It is RocksDB-
  specific, internal to trusted server code, and does not change standalone
  module dependencies or prove other writers honor logical revisions.
- **Agent Skills:** a separate module. Excerpt may eventually hold an admitted
  skill identity/revision reference, but it must not discover, load, or execute
  skills. A trusted host coordinates and authorizes both modules.

## References

- [Excerpt API contract](../api_contracts/excerpt_api_contracts.md)
- [Excerpt data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md)
- [Module architecture](../../src/excerpt/ARCHITECTURE.md)
- [Module roadmap](../../src/excerpt/ROADMAP.md)
- [Future enhancements](../../src/excerpt/FUTURE_ENHANCEMENTS.md)
- [Excerpt cutover ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md)
- [Agent Skills boundary](LLM_SKILLS.md)
- [Legacy LLM Wiki status](../../src/llm_wiki/ROADMAP.md)
