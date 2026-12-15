---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Excerpt Future Enhancements

## Scope

Move Excerpt from versioned data contracts and bounded consistency checks to a
trusted, persistent product module for Domain and Personal knowledge entities.
The user-directed hard `llm_wiki` cutover is the destination; this file does not
mark any legacy operation, consumer, plugin or persisted format as migrated.
The [module roadmap](ROADMAP.md) owns task status and gates; the
[cutover ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md) owns
the operation crosswalk, source inventory and migration acceptance contract.

## Design Constraints

- Keep knowledge-entity identity distinct from tenant, workspace, owner,
  source, excerpt, synthesis, skill and legacy Wiki record identities.
- Domain and Personal profiles remain separate typed contracts. Entity IDs,
  paths, filenames, persisted metadata and caller-provided snapshots are
  selectors, not authenticated identity or permission.
- Keep current-rights record resolution at the trusted source-provider
  boundary; source admission, per-operation authorization and publication
  decisions remain at the trusted host boundary. Excerpt codecs and reference
  checks cannot grant access or establish source fidelity.
- Do not reinterpret `llm_wiki`'s `entity_type` / `entity_id`, or storage
  `BaseEntity`, as the Excerpt entity model. Old chunks may be retained as
  source fragments; promote none automatically to accepted excerpts.
- Preserve the separation between Excerpt, Developer Wiki, Agent Skills,
  Wikipedia import and GitHub Wiki publication. No compatibility alias,
  dual-write, silent fallback or global `wiki` rename is in scope.
- Stop migration when source enumeration, writer identity, source/owner
  mapping, rights or restore evidence is incomplete. Keep original snapshots
  unchanged and quarantine unverified records under their existing access and
  retention controls.

## Required Interfaces

| Boundary | Required contract before implementation |
|---|---|
| Trusted host | Authenticated principal and tenant; exact entity-scoped policy decision; operation-level authorization; revocation and disclosure behavior. The proposed entity collection is `excerpt_` plus lowercase hex of the opaque UTF-8 entity ID, with `read`, `write`, `approve` and `delete` action mapping. Client-supplied identifiers never establish authority; verify the mapping against a real host ingress before use. |
| Entity storage | The proposed backend-neutral repository contract provides atomic base/profile creation, coherent paired reads, expected-revision pair replacement, durable idempotency outcomes and explicit conflict, no-commit failure and ambiguous-commit results. Each concrete adapter must prove these guarantees and restart recovery. The generic `IStorageEngine` does not currently define them; source-binding persistence needs a separate rights-fencing contract. |
| Source provider | Source-specific providers own stable source/revision identity, content digest, locator scheme, origin and current-rights record lookup. A trusted host separately owns admission and per-operation principal/entity authorization. A source location or digest alone is not proof of rights or authenticity. The DTO shape codecs follow the accepted [source-revision and entity-binding baseline](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#accepted-source-revision-and-entity-binding-baseline); no concrete provider or persistence behavior is implemented. |
| Migration adapter | Writer/version identification, complete consistent snapshot/export, deterministic source-to-destination mappings, and a status-bearing enumeration path. Workspace JSON, workspace-state-manager JSON and RocksDB data are distinct candidate formats. |
| Evidence and retrieval | Entity-scoped source bindings, source-located quotation/paraphrase drafts, review/publication lifecycle, and retrieval results that preserve source revision, locator, freshness and authorization outcomes. A retrieval error must remain distinct from zero matches. |
| Host integration | A trusted host coordinates Excerpt with independent storage, retrieval, LLM and Agent Skills providers. Excerpt must not discover or execute skills or infer grants from a binding. |

## Implementation Notes

1. Implement the accepted EXC-01/02 (G1/G2) baseline: bind each legacy
   operation to its replacement or retirement, host provider, entity context,
   failure semantics and acceptance test. Keep external-deployment evidence
   and G3-G6 cutover gates separate from this accepted design direction.
2. Apply the selected EXC-E02 responsibility split from the
   [module roadmap](ROADMAP.md): source-specific providers own immutable
   revisions and current-rights record lookup; the trusted host owns admission
   and per-operation authorization. Inventory deployed source families and
   verify each provider's revision, locator, rights and revocation behavior
   before enabling it. This working topology does not approve any concrete
   provider.
3. Verify the proposed EXC-E03 repository and host-policy contracts in the
   [canonical data specification](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#proposed-entity-repository-contract).
   Select and test the concrete trusted-host and backend adapters separately.
   A RocksDB-specific transaction is only a candidate; no adapter may claim
   support before transaction, policy fencing, retry, restart and recovery
   behavior is proven. The proposed entity resource encoding does not confer
   source usage rights or establish a production policy mapping.
4. Close EXC-E04 and EXC-04 (G4): identify deployed writers and formats,
   snapshot without mutation, map owner/entity/source explicitly, reconcile
   every inventoried unit as converted, quarantined or explicitly excluded,
   rebuild indexes, and rehearse interruption, rerun and restore.
   The initial
   [`excerpt_migration_inventory.py`](../../tools/excerpt/excerpt_migration_inventory.py)
   is read-only discovery for filesystem workspaces; it does not inventory
   RocksDB, parse/replay workspace logs, prove source-copy identity or perform
   conversion. The in-repository Python MVP also writes `wiki-mvp-2`
   workspaces and separate `mvp-1` index artifacts containing chunk text and
   embeddings; its `--index-artifact` mode checks index structure and vector
   dimensions while emitting no source paths, chunk text or vector values.
   Neither inventory mode establishes actual deployments, owner mappings or
   source rights.
5. Close EXC-03 (G3) only after G2: migrate classified SDK, factory, build,
   configuration and test consumers without retaining a legacy API alias.
   The in-repository architecture-model metadata already uses
   `developer_wiki`; classify any external schema consumers separately and
   keep the `llm_wiki_*` Developer Wiki workflow inputs out of the product
   ABI cutover. Keep the two divergent Wiki source trees separate until
   implementation ownership and deployment roles are confirmed.
6. Close EXC-05 (G5): implement bounded authorized ingestion, evidence review,
   publication fencing and entity-scoped retrieval; then connect RAG through
   the existing host injection seam. Query must not implicitly save or publish
   content.
7. Close EXC-06 (G6): retain configured test/build evidence, measured
   performance, recovery procedures and maintainer acceptance before making
   production or migration-complete claims.

## Test Strategy

- Exercise disclosure leases for acquisition, async hold, final
  revalidation, expiry, binding revocation, missing revalidation providers,
  authentication failure and cross-tenant fallback. HTTP 401/403/503 mappings
  must be explicit and must never expose tenant/entity/source details. Invalid
  JSON and selectors return 400. Binding revisions must accept only positive
  decimal `uint64_t` values with no sign or overflow. Keep lease pruning
  bounded and verify eviction/revoke/reacquisition remain fail-closed.

- Keep codec tests for valid/invalid Domain and Personal aggregates, malformed
  revisions, foreign-tenant references and bounded input. Source contract
  codecs must also reject unsupported schema versions, unsupported digest
  algorithms, non-lowercase or malformed SHA-256 digests, missing rights
  references, invalid binding state and negative, fractional or overflowing
  timestamp/revision values. Accept exactly 65,536 input bytes and reject
  larger documents.
- For the selected persistent adapter, test atomic base/profile creation,
  duplicate create, expected-revision conflict, commit failure, restart,
  concurrent writers, idempotent retry and ambiguous acknowledgement
  recovery against the real configured backend.
- For each supported legacy format, test complete inventory, unreadable and
  partial enumeration, duplicate basename/slug, missing source/locator,
  unknown owner/kind, invalid legacy checksum, deterministic mapping,
  interrupted conversion, conflicting rerun and verified restore.
- The filesystem inventory utility tests recognized candidate shapes,
  content-free reports, missing page/source artifacts, duplicate JSON-key
  rejection, deterministic output, symlink exclusion and CLI status for
  known/unsupported shapes. Added disposition tests reconcile one workspace
  or index-artifact unit as quarantined, with converted/excluded/unclassified
  counts explicit. The standalone `mvp-1` artifact checks cover chunk counts,
  dimension mismatches, redacted reports and CLI mode. These tests do not
  establish snapshot consistency or deployed-format coverage.
- Verify every migration input unit has exactly one reconciled disposition;
  no raw personal content appears in normal reports, and unknown or
  rights-unverified material is never published.
- Verify authorization and revocation for tenant, entity, workspace, source,
  personal-private and explicitly shared access at the trusted host's real
  ingress, including revocation during result materialization.
- Measure retrieval relevance separately from latency using a versioned,
  human-labeled corpus. Do not count mocks, in-memory fixtures or synthetic
  data as production-path evidence.

## Performance Targets

- No Excerpt runtime latency or throughput threshold is approved yet. Before
  G5 acceptance, record a reproducible baseline on a named corpus, backend,
  hardware and build profile, including p50/p95/p99 latency, throughput,
  memory, ingestion cost and index rebuild time.
- Migration runs must report elapsed time, input bytes, disposition counts,
  peak memory and index rebuild time for the identified deployment snapshot.
  A numerical pass threshold requires the supported corpus size and operator
  maintenance window to be agreed before G4; do not infer one from legacy
  synthetic benchmarks or the separate RAG roadmap.

## Security / Reliability

- Fail closed on missing identity, tenant/entity mismatch, unresolved source
  revision, unavailable rights/policy state, incomplete snapshot enumeration,
  storage conflict or failed restore.
- Never infer Domain/Personal kind, owner, source rights or authorization from
  filenames, path layout, Wiki `entity_type`, a digest or a caller-provided
  binding snapshot.
- Keep quarantine, captured snapshots and manifests under the source's
  applicable access and retention policy. Reports should expose counts,
  reason codes and digests, not private source text. The initial inventory
  report also contains relative paths and must be protected like the source
  manifest.
- A digest detects byte changes only when compared with a trusted manifest; it
  does not authenticate the writer, prove completeness or establish permission.
- Preserve old data until destination reconciliation and restore are verified.
  Rollback after new destination writes requires an explicit data reconciliation
  plan; it is not a lossless pointer switch.
