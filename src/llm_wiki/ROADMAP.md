---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-12-15"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki Module Roadmap

> Root [`ROADMAP.md`](../../ROADMAP.md), release strategy, and maintainer sign-off
> remain canonical for project release dates and readiness. The v2.5.0 and
> v3.0.0 targets below are proposed module delivery scopes, not release
> commitments. Current root roadmap version is 2.4.0-alpha.

## Current Status

**Maturity: prototype / pre-production.** This is a qualitative assessment of
the inspected code and declared evidence, not a standardized score or a claim
that a configured CI lane has passed.

| Area | Source-grounded status | Consequence |
|---|---|---|
| Ingestion and use cases | Core file ingestion now reads real content and reports validation, per-file, and partial-batch outcomes. Wikipedia ingestion is explicitly unsupported rather than reporting fixed counts (`MODULE_GAPS.md`, LW-GAP-01/03). | Durable, bounded, large-corpus ingest evidence is still required. |
| Retrieval and quality | Plugin `query()` now performs deterministic process-local lexical ranking and honors `top_k`/`min_score`; status and explicit degradation replace ambiguous empty success. It is not a production index path and has no labeled quality baseline (LW-GAP-02). | Define a labeled corpus and connect a durable production index before making quality or latency claims. |
| Performance | The two module benchmarks exercise stubs or synthetic article strings (`PERFORMANCE_EXPECTATIONS.md`). The root RAG roadmap separately sets a Phase B target of at least 2x query throughput at 50K chunks and p95 below 100 ms. | The Phase B numbers are targets, not a measured baseline for this plugin. |
| Security and resilience | Pattern screening is heuristic. The default rejects flagged input; explicit `fail_open=true` is observable through `degraded`. Edition selection is compile-time, workspace authorization is an integration responsibility, and the workspace checksum is FNV-1a despite its `sha256:` prefix (`SECURITY.md`, LW-GAP-04/06/09). | Do not represent these as authorization, prompt-injection prevention, or cryptographic integrity controls. |
| Governance and operations | Policy and knowledge-sphere artifacts exist, but not all declared behaviors are runtime-integrated (LW-GAP-05/08). Workspace persistence and recovery have limited guarantees. | Complete and test the supported contract before promoting lifecycle or compliance claims. |
| Tests and benchmarks | Focused tests are present in `tests/llm_wiki/`; CMake discovers them as focused targets. Their presence does not establish that they were configured or passed. Benchmark registration exists, but current workloads are not production-path measurements. | Release evidence must include the exact build, discovered tests, run results, and reproducible benchmark artifacts. |

Issue #8354's historical compliance snapshot does not establish current
implementation or validation status. Issue #8848 completes the current
alignment pass: the six named governance files are present, and the
[audit](AUDIT.md) records the source findings, unavailable local validation
evidence, and outstanding maintainer gate.

### Research basis and design implications

The research supports measuring retrieval quality on diverse, held-out tasks
rather than optimizing a single corpus: BEIR reports that BM25 is a robust
baseline and that reranking/late-interaction systems may improve average
zero-shot effectiveness at higher computational cost. RAGAS separates retrieval
context quality, answer faithfulness, and answer quality; its reference-free
scores are useful diagnostics, not substitutes for human relevance judgments.
OWASP's 2025 LLM risks explicitly cover prompt injection, vector/embedding
weaknesses, and unbounded consumption; RAG alone is not a security boundary.
NIST AI 600-1 provides a voluntary risk-management profile for generative AI.
These sources inform the evaluation and control plan; none is evidence that
`llm_wiki` currently meets a benchmark, security standard, or legal obligation.
Full references are listed under [Research references](#research-references).

## Planned Features

### Excerpt migration proposal

The [ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md) defines
the Domain-/Personal-Entity direction and standalone `excerpt` target
(`themis_excerpt`). On 2026-12-02 the user directed a hard migration to
Excerpt, without compatibility aliases or dual-write. This confirms the
destination, not completion of the cutover: unresolved operation mappings,
consumer inventory, private-plugin ownership and migration evidence remain
open. The current `llm_wiki` module remains the runtime implementation until
the coordinated replacement is evidence-complete; it is not the target module.
Existing `LW-GAP-*`, `LWP-*` and release requirements remain open; this plan
does not imply their completion. The
[gap and acceptance crosswalk](../../docs/architecture/ADR-excerpt-knowledge-entities.md#existing-gap-and-acceptance-traceability)
connects them to proposed work without replacing the original gates.

Excerpt and Agent Skills are independent modules coordinated by a trusted
host. Excerpt owns entity/evidence contracts and may store a reference to an
admitted skill revision; it does not depend on or call the skill registry.
Package discovery/loading belongs to the `agent_skills` module; the
host/LLM adapter resolves bindings and separately authorizes operations. The
architecture decision and intended layouts are recorded in the
[module-boundary ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md#planned-module-boundaries).

The [separate base-entity/data-contract specification](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md)
requires a dedicated knowledge aggregate root, not changes to storage
`BaseEntity` or reuse of the Wiki record discriminator. Track its foundations
before the coordinated rename or runtime integration:

- [~] EXC-E01: Implement `KnowledgeBaseEntity` and separate domain/personal profile contracts with independent version rules, reference identity and strict validation; reject missing/mixed/wrong-kind profiles. The user authorized a version-1 codec slice; the isolated Community target and standalone Windows Debug and Release focused targets pass. Other supported configurations and remaining G2 evidence are open. (Target: entity implementation gate)
- [~] EXC-E02: Define separate source/excerpt/synthesis and entity-skill-binding data contracts; preserve distinct record/base/skill identities and prohibit shared content/grant property bags. Bounded excerpt/synthesis codecs, exact same-entity reference checks, source-binding snapshot checks, and version-1 `SourceRevision`/`EntitySourceBinding` DTO codecs are implemented. The Windows Debug Community target passed 1/1 CTest, the relocated root package consumer passed 1/1, and the standalone focused suite plus relocated consumer passed 2/2 CTests in both Windows Debug and Release on 2026-12-11. Authoritative source resolution, admission, rights and trusted-host checks remain open. Depends on EXC-E01. (Target: evidence/binding contract gate; prerequisite of EXC-S01)
- [?] EXC-E03: Implement trusted host context and explicit generic-storage mapping, with atomic base/profile readiness and revision conflict handling; test forged authority and cross-entity references. Blocked until the integration owner selects the canonical host identity/policy provider and storage transaction contract. `IStorageEngine` has no atomic compare-and-write API; `RocksDBWrapper::TransactionWrapper` is backend-specific and is not an approved generic adapter. Caller-supplied context must not be represented as trusted authority. Depends on EXC-E01. (Target: entity integration gate; prerequisite of EXC-S03)
- [ ] EXC-E04: Map installed records to base/profile/evidence identities through a rehearsed versioned migration with quarantine, reindex and restore. Depends on EXC-E01, EXC-E02, EXC-E03 and EXC-03. (Target: entity migration gate; prerequisite of EXC-04)
  - Classify actual writer and format, preserve the captured source snapshot,
    and reconcile each inventoried unit to a converted, quarantined or
    explicitly excluded outcome. Detect source/slug collisions, missing
    provenance and incomplete enumeration; do not treat the legacy
    `sha256:`-prefixed FNV checksum as SHA-256. Follow the
    [migration discovery and reconciliation contract](../../docs/architecture/ADR-excerpt-knowledge-entities.md#data-migration-discovery-and-reconciliation-contract).

- [~] EXC-01: Approve the entity model and classified inventory of SDK, CLI, build, schema, deployment and private-plugin consumers; distinguish knowledge-entity identity from existing record identity. The in-tree inventory and operation crosswalk are underway; external/deployed consumers and private-plugin ownership remain unresolved. (Target: design gate G1)
  - Checkout evidence: `plugins/themisdb_llm_wiki/` is tracked as a regular
    directory, not a Git submodule. The root build compiles a static target
    from `src/llm_wiki/`; the plugin directory independently builds a static
    implementation and shared plugin from its own source tree. Their
    same-named implementation, workspace orchestrator and factory sources
    differ. The root install copies the public `include/` tree but its modular
    install-target list excludes `themis_llm_wiki`; the separate plugin CMake
    has install rules for its library, plugin and headers. Confirm actual
    package outputs, source ownership, authoritative implementation and
    approved destination before consolidation, file moves, deletion or
    packaging. The CMake private-plugin registration uses the root plugin path,
    while its implementation header describes `plugins/private/...` and the
    architecture diagram places it under that path. The source-archive script,
    CPack source configuration, runtime install and ZIP staging exclude this
    tracked plugin tree from Community/Minimal packages. Private-plugin
    registration rejects `WITH_PRIVATE_LLM_WIKI=ON` in those editions, so
    explicit plugin install rules cannot bypass the directory filter. Edition
    behavior is covered by isolated archive/package probes, not published
    packages.
  - The root build adds static `themis_llm_wiki` whenever its source directory
    exists, but it is absent from `THEMIS_ALL_MODULES`; tracked CMake shows no
    product link declaration beyond test wiring. Treat it as an in-tree build
    target, not proof of a shipped runtime or SDK library. A lexical source
    search found no literal `PluginManager::load("llm_wiki")` call outside the
    public-header example; dynamic configuration and external consumers remain
    unverified.
  - The standalone
    [`llm_wiki_mvp.py`](../../scripts/llm_wiki_mvp.py) CLI is another in-tree
    workspace writer: it emits `wiki-mvp-2` state and separate `mvp-1` index
    artifacts containing chunk text, source locations and embeddings. Its
    documented commands and tests establish repository surfaces, not actual
    deployments or owner/entity mappings. Classify it as Developer Wiki
    tooling or product data before retirement or migration. The Excerpt
    inventory can hash and shape-check a standalone `mvp-1` artifact without
    emitting its content; this still does not establish actual deployment,
    source rights or ownership.
  - A separate retrieval consumer exists in `src/llm`: `JsonWikiIndexReader`
    accepts a top-level `chunks` envelope, reads chunk text and source
    locations, and ignores stored vectors; `WikiRagSource` adapts its results
    to RAG candidates. In monorepo mode, the private-plugin target compiles
    these sources, but the [LLM roadmap](../llm/ROADMAP.md)
    explicitly says the core plugin is not connected to this index. Track it
    as a source-backed consumer, not an Excerpt entity/rights provider; direct
    MVP-writer integration, runtime wiring and deployed use remain unverified.
  - A targeted source search found `retrieveFromWiki` invocations only in the
    API example and tests. C++ language-service reference queries remained at
    "Parsing is still underway", so this is not complete semantic caller
    coverage or proof of no dynamic/external callers. Combine successful
    symbol references with tracked source/build/test evidence, and keep
    external or deployed consumers unresolved until owners provide evidence.
- [~] EXC-02: Define supported operations, trusted entity context, publication/revocation, errors, lifecycle and schema mapping; separately record core/plugin test source and linkage per configuration and retain the real baseline. The operation crosswalk is drafted but not owner-approved. Depends on EXC-01 and the EXC-E01 contract design, not its implementation. (Target: contract gate G2)
  - Review and approve the operation-by-operation crosswalk in the
    [ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md#legacy-api-operation-crosswalk-g1g2):
    identify each public method's declared behavior, provider/consumer/host
    owner, replacement contract or explicit retirement, failure semantics and
    focused acceptance test. Do not remove any operation based on a symbol
    rename alone.
  - Record the authoritative implementation and selected translation units
    for both the root static target and private-plugin build in each supported
    configuration. Source registration now shows that `tests/llm_wiki`
    compiles root `src/llm_wiki` sources, with its runtime-hardening target
    also compiling the root plugin implementation/workspace orchestrator;
    `tests/llm` links `themis_llm_wiki` or compiles root fallback sources.
    Its provenance-focused target conditionally links
    `themisdb_llm_wiki_cpp` or compiles the plugin workspace source alongside
    the root implementation, while Phase B integration uses self-contained
    mock types. The plugin CMake test option points to an absent `tests/`
    subdirectory in this checkout. These are source-list observations, not
    build/run evidence or proof of deployment equivalence. See the
    [ADR test-ownership row](../../docs/architecture/ADR-excerpt-knowledge-entities.md#build-plugin-and-test-ownership-observed-snapshot).
  - Specify retry identity, scope and retention, including rejection of changed
    payloads under the same identity and resolution of an ambiguous commit
    after restart; report per-source partial-ingest outcomes without duplicate
    accepted revisions.
  - Define publication validation over the complete contributing dependency
    set, including source revisions/rights, entity/profile and binding/skill
    state. Record the approved consistency boundary and stale/conflict outcome
    when any contributing dependency changes; independent prechecks alone
    must not be described as a publication fence.
  - Define the authorization/disclosure boundary for in-flight and cached
    reads, including revocation during materialization or streaming. Specify
    stop/failure behavior for not-yet-disclosed output and acknowledge that
    already disclosed bytes cannot be recalled.
  - Acceptance for EXC-05: deterministic multi-source publication races,
    changed-payload retries, lost commit acknowledgments, crash/reopen and
    revocation during reads produce the specified durable outcomes without
    duplicate publication or unqualified completeness claims.
- [ ] EXC-03: Create the standalone `excerpt` public/internal/test layout and
  `themis_excerpt` target; coordinate source/header/namespace/SDK/factory/
  configuration renames and all proven consumers without reusing the
  `llm_wiki` target. The in-repository architecture-model metadata migration
  to `developer_wiki` is already complete at schema version `2.0.0`; classify
  external generated-JSON consumers under G1 and do not repeat this as a
  product-cutover deliverable. Depends on EXC-02. (Target: cutover gate G3)
- [ ] EXC-04: Rehearse offline migration with explicit entity/owner mapping, quarantine of unverified records, reference checks, reindex and tested restore; no silent legacy fallback. Depends on EXC-02, EXC-03 and EXC-E04. (Target: data gate G4)
- [ ] EXC-05: Deliver real entity-bound source ingestion, excerpts, review/publication, authorized retrieval and RAG integration with restart, revocation, cancellation and isolation evidence. The skill-enabled slice depends on EXC-04, EXC-S02 and EXC-S03. (Target: functional gate G5)
- [ ] EXC-06: Retain configured test results, representative measurements, operator procedures and human acceptance; update canonical docs and derived Developer Wiki without claiming implementation from documentation. Depends on EXC-05 and EXC-S04. (Target: acceptance gate G6)

The skill integration is a host-coordinated contract between independent
modules, not a package auto-execution mechanism. The
[integration contract](../../docs/architecture/ADR-excerpt-knowledge-entities.md#skill-system-independent-modules-host-coordinated-integration)
does not assume that current registry/delegation primitives enforce Excerpt or
RAG operations:

- [ ] EXC-S01: Define per-entity skill bindings, host ownership and exact tenant/entity/action resource mapping; keep knowledge-record identity, skill revision and authenticated principal distinct. Depends on EXC-01, EXC-02 and EXC-E02. (Target: skill contract gate)
  - Specify request, context, evidence, result and lifecycle handoffs and
    separate entity/source/tool/model-transfer permissions using the
    [provider/consumer contract](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md#5-providerconsumer-handoff).
    Define failure and disclosure behavior for partial results and revocation.
- [ ] EXC-S02: Resolve admitted packages/resources through the independent `agent_skills` contract to verifiable loaded revisions; preserve read-only explicit loading and reject binding/content mismatch instead of relying on a mutable name/path. Depends on EXC-S01 and the [Agent Skills module contract](../llm/ROADMAP.md#agent-skills-module-extraction). (Target: skill loading gate)
- [ ] EXC-S03: Integrate both modules through a trusted host adapter; bind actual Excerpt/RAG executors to entity context, current rights and attenuated shared budgets; prevent ordinary-handler bypass and automatic publication or skill installation. Depends on EXC-S01, EXC-E03 and EXC-04. (Target: skill execution gate)
- [ ] EXC-S04: Demonstrate same-skill/two-entity isolation, nested attenuation, aggregate exhaustion, changed resources, revocation, source/skill provenance and draft-only generated updates over real registered paths. Depends on EXC-S02, EXC-S03 and EXC-05. (Target: skill acceptance gate)

The ADR's [cutover, recovery and gate evidence](../../docs/architecture/ADR-excerpt-knowledge-entities.md#cutover-and-recovery-sequence)
make the proposed ordering and decision owners explicit. These are planning
artifacts; approvals, migration and runtime evidence remain open. The shipped
`excerpt-knowledge-entity` guidance package does not satisfy the entity or
executor gates.
The [decision packet](../../docs/architecture/ADR-excerpt-knowledge-entities.md#decision-packet-for-design-review)
records unresolved design details and the evidence required for the gates.
The [proceeding authorization and baseline](../../docs/architecture/ADR-excerpt-knowledge-entities.md#proceeding-authorization-and-baseline)
records the user's authorization and the discovery that three existing Wiki
test executables report zero tests despite successful exit codes. A fresh
ad-hoc source build ran 22 workspace/edition tests successfully; a configured
baseline with nonzero test counts remains necessary.

### v2.5.0 — Complete and verifiable module behavior

- [~] Implement bounded source ingestion with accurate partial-failure results; implement Wikipedia processing or explicitly disable the unsupported operation. Content parsing, 10,000-file/16-MiB bounds, an enforced aggregate process-local chunk-text cap (64 MiB default, 256 MiB hard maximum), and explicit Wikipedia failure are implemented; total heap/disk bounds and durability evidence remain. (Target: v2.5.0)
- [~] Connect queries to the intended retrieval index and honor top-k, minimum-score, workspace, and save-page options. Option-aware lexical baseline and save-page wiring are implemented; production/durable indexing remains. (Target: v2.5.0)
- [ ] Add a fixed, versioned evaluation corpus with human relevance labels; report Recall@k/MRR separately from latency and automatic diagnostics. (Target: v2.5.0)
- [ ] Close critical workspace integrity, policy failure, edition-gate, authorization-boundary, and resource-limit gaps, with explicit integration responsibilities. (Target: v2.5.0)
- [ ] Demonstrate configured focused-test execution and reproducible production-path performance on representative hardware. (Target: v2.5.0)

### v3.0.0 — Governed, evolvable knowledge and retrieval

- [ ] Integrate knowledge spheres as a versioned runtime contract with provenance, access scope, lifecycle, deterministic migration, and rollback. (Target: v3.0.0)
- [ ] Compare lexical, dense, hybrid/fusion, and optional reranking strategies without changing corpus or relevance judgments between runs. (Target: v3.0.0)
- [ ] Enforce workspace/tenant boundaries at the integration seam; make lifecycle, backup, recovery, resource, and policy rollout behavior observable. (Target: v3.0.0)
- [ ] Require governance and compatibility evidence for persisted-schema or public-contract changes; do not imply regulatory compliance from technical controls alone. (Target: v3.0.0)

## Implementation Phases

Effort is a planning estimate in **person-weeks** for module engineering only.
It excludes external service/identity work, hardware procurement, and release
calendar time. Re-estimate after Wave 1. Waves are gates: a later wave must not
mask a failed earlier acceptance criterion.

### Phase 1 — Design / API Contract

- [~] Define supported operations, ownership, failure semantics, and thread-safety; explicit lifecycle/result status and implementation deltas are documented, while the versioned evaluation corpus and query set remain. (Wave 1). (Target: v2.5.0)

### Phase 2 — Core Implementation

- [~] Harden the implemented content ingestion path, define partial-write/idempotency behavior, and integrate or disable Wikipedia ingestion. Content chunking, explicit unsupported Wikipedia failure, and the aggregate accepted chunk-text cap are implemented; idempotency and transaction recovery remain. (Wave 2). (Target: v2.5.0)
- [~] Connect option-aware plugin queries to the supported retrieval index and preserve evidence attribution. The lexical baseline, options, status, and persisted provenance are covered; durable production-index wiring remains. (Wave 3). (Target: v2.5.0)

### Phase 3 — Error Handling & Edge Cases

- [ ] Enforce input/resource boundaries, policy reload behavior, workspace integrity, and the agreed authorization seam (Wave 4). (Target: v2.5.0)
- [ ] Define fail-closed validation and rollback for versioned knowledge-sphere migrations (Wave 6). (Target: v3.0.0)

### Phase 4 — Tests

- [ ] Run focused tests for ingestion, retrieval options, persistence, concurrency, and security failures in configured build lanes (Waves 1–4). (Target: v2.5.0)
- [ ] Add schema, lifecycle, migration, rollback, and mixed-version coverage (Wave 6). (Target: v3.0.0)

### Phase 5 — Performance / Hardening

- [ ] Establish production-path latency, throughput, memory, and relevance baselines, then compare retrieval strategies under the same workload (Waves 3 and 7). (Target: v3.0.0)
- [ ] Verify resource limits, recovery, isolation, and degraded-provider behavior before promotion (Waves 4, 7, and 8). (Target: v3.0.0)

### Phase 6 — Documentation & Acceptance

- [ ] Publish v2.5.0 evidence for configured tests, representative benchmarks, security review, and known exceptions (Wave 5). (Target: v2.5.0)
- [ ] Document v3.0.0 lifecycle, governance, operator procedures, and compatibility decisions and obtain maintainer sign-off (Wave 8). (Target: v3.0.0)

## Open functional packets

These packets refine existing Waves 1-4; they are implementation tasks, not
closure claims. The suite below intentionally stops at four open packets.

### LLMWIKI-FUNC-01 — Commit identity and bounded ingest

- [ ] Define source/revision identity separately from basename/title slug.
- [ ] Add collision detection and a per-artifact/per-source acknowledgement contract.
- [x] Define and enforce an aggregate process-local chunk-text bound for the
  implemented heading-aware chunking path. `max_corpus_bytes` defaults to
  64 MiB, accepts a positive value up to 256 MiB, and rejects a whole file
  before per-source workspace or memory publication when capacity would be
  exceeded. This
  is not a total-heap, disk, or restart guarantee.
- [ ] Define total heap/disk bounds and restart behavior for the implemented
  heading-aware chunking path.
- [ ] Implement retry idempotency and interrupted-commit/restart outcomes.

**Scope:** `include/llm_wiki/llm_wiki_plugin_interface.h` and
`src/llm_wiki/wikipedia/{llm_wiki_plugin_impl.cpp,wiki_workspace_orchestrator.cpp}`.

**Source evidence:** ingest now reads and splits matched files
[`LLMWikiPluginImpl::ingest()`]. Raw copies still use basename and pages/state
use title slug [`wiki_workspace_orchestrator.cpp`]. Counts and memory updates
still do not provide a single durable transaction over copy/page/state/index/log.

**Validation:** Add core tests for duplicate revision, same slug/different
basename, same basename/different source, copy/page/state failure,
restart/reopen and lost acknowledgement. Reproduce through configured CMake,
then run only the relevant CTest names; no mock-only result is release evidence.

**Acceptance:** [ ] every accepted file has a content-derived or explicitly
disabled outcome; [ ] counts are durable accepted revisions only; [ ] retries
do not duplicate memory/page/revision records; [ ] partial failures name each
successful and failed artifact and contain no tenant/authorization claim.

### LLMWIKI-FUNC-02 — Option-aware retrieval and truthful result status

- [ ] Connect plugin query to one named index-reader/provider contract and stop
  conflating core memory scan with direct orchestrator reader retrieval.
- [ ] Honor top-k, minimum score, workspace selection and save-page only where
  supported; preserve source/chunk attribution.
- [ ] Add unavailable/backend-failure/empty-result distinctions and cancellation
  or deadline propagation where the owner contract supports it.

**Scope:** `include/llm_wiki/llm_wiki_plugin_interface.h`,
`include/llm/wiki_index_store.h`,
`src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`,
`src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp`, and the direct reader
owner in `src/llm/wiki_index_store.cpp`.

**Source evidence:** core query filters `chunks_`, honors `top_k` and
`min_score`, and uses a process-local lexical scorer
[`LLMWikiPluginImpl::query()`]. The direct reader overload
calls `IWikiIndexReader::query()` but can save/write without a status-bearing
backend result [`wiki_workspace_orchestrator.cpp`, lines 593-700;
`wiki_index_store.h`, lines 136-151]. The separate `llm` reader logs failed
lookup work and continues fusion [`src/llm/wiki_index_store.cpp`, lines
368-444].

**Validation:** Test ready/empty/unavailable/exception/partial reader outcomes,
top-k/min-score boundaries, restart, reader lifetime and save-only success
after commit. Add configured plugin and direct-reader suites rather than
counting the focused fake-reader test as production binding.

**Acceptance:** [ ] no silent backend-empty-as-no-match conversion; [ ] public
options have implemented or documented-disabled semantics; [ ] result
attribution names source/revision; [ ] save/log effects are reported
separately and survive only the defined commit.

### LLMWIKI-FUNC-03 — Reload, shutdown and lock lifetime

- [ ] Define reinitialize-after-shutdown and policy reload behavior, including
  prior memory/pages and process-policy state.
- [ ] Ensure plugin, workspace and state-manager locking has one documented
  ownership boundary; cover concurrent ingest/query/lint/stats.
- [ ] Bound resource growth for repeated ingest and in-memory query materialization.

**Scope:** `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`,
`src/llm_wiki/wikipedia/wiki_workspace_orchestrator.cpp`,
`src/llm_wiki/workspace_state_manager.cpp`, and
`include/llm_wiki/llm_wiki_plugin_interface.h`.

**Source evidence:** shutdown clears workspace and `chunks_`, while initialize
returns without restoring memory [`llm_wiki_plugin_impl.cpp`, lines 159-188,
204-245]. Reload retains prior policy after validation failure
[`llm_wiki_plugin_impl.cpp`, lines 370-399]. Plugin, orchestrator and state
manager use separate mutexes [`llm_wiki_plugin_impl.cpp`, lines 271-361;
`wiki_workspace_orchestrator.cpp`, lines 593-613].

**Validation:** crash/reopen, initialize/shutdown/reinitialize,
invalid/valid reload, concurrent ingest/query/lint/stats and memory/disk growth
under the supported build and sanitizers where available. Retain CTest
results and exact configuration.

**Acceptance:** [ ] shutdown/reinitialize has deterministic memory and policy
state; [ ] concurrent calls have no deadlock/race in the chosen test matrix;
[ ] reload and memory limits are enforced or assigned to a named integration
boundary; [ ] no read occurs after a destroyed borrowed reader.

### LLMWIKI-FUNC-04 — Authority, policy and provider separation

- [ ] Define caller identity/tenant/workspace authorization at the integration
  seam; edition gating is compile-time policy, not caller authorization.
- [ ] Separate process-policy authority from fixed-pattern prompt/content
  screening and decide fail-open/fail-closed outcomes explicitly.
- [ ] Treat RocksDB and an index provider as separate optional implementations,
  with no claim from CMake target or wrapper presence alone.
- [ ] Attach actual build/test/host evidence to provider activation and shutdown.

**Scope:** `src/llm_wiki/edition_gate.cpp`,
`src/llm_wiki/process_policy_manager.cpp`,
`src/llm_wiki/guardrail_patterns.h`,
`src/llm_wiki/rocksdb_wiki_store.cpp`,
`src/llm_wiki/CMakeLists.txt`, and
`tests/llm/CMakeLists.txt`.

**Source evidence:** edition denial is initialization-only
[`llm_wiki_plugin_impl.cpp`, lines 204-213]; reload is in-memory process
policy [`llm_wiki_plugin_impl.cpp`, lines 370-399]; the core target includes
RocksDB wrapper but ingest/query do not call it
[`src/llm_wiki/CMakeLists.txt`, lines 8-43].
The provenance test supplies a fake reader and CMake can mix core/private
sources [`tests/llm/test_llm_wiki_provenance_focused.cpp`, lines 20-82;
`tests/llm/CMakeLists.txt`, lines 485-512].

**Validation:** Core-only, enterprise/community, and private-plugin-enabled
CMake configurations; edition/policy/screening negative cases; cross-workspace
negative cases; wrapper activation and shutdown where the provider is
configured. Discover and run the relevant CTests and retain exact build/link
maps.

**Acceptance:** [ ] edition, process policy, screening and caller authority
have separate documented outcomes; [ ] no cross-workspace result is
demonstrably allowed; [ ] no wrapper/build presence is described as plugin
persistence; [ ] host binding and test implementation are explicit for each
accepted result.

## Wave Plan

### v2.5.0 — Core behavior and release evidence

#### Wave 1 — Contract, baseline, and test discovery (P0; 2–3 person-weeks)

- **Goal:** Fix the supported v2.5 behavior and create a reproducible baseline.
- **Tasks:**
  - [ ] Reconcile `include/llm_wiki/llm_wiki_plugin_interface.h` with the implementation and define supported inputs, failure/status semantics, workspace ownership, and thread-safety. (Target: v2.5.0)
  - [ ] Confirm candidate use cases (documentation-grounded Q&A, gated public-corpus import, and workspace-scoped retrieval), then version their corpus/query sets and human relevance judgments. (Target: v2.5.0)
  - [ ] Record which focused tests are registered and run in the supported build. (Target: v2.5.0)
  - [ ] Separate core and private-plugin test wiring in
    [`tests/llm/CMakeLists.txt`](../../tests/llm/CMakeLists.txt): the focused
    block may link `themis_llm_wiki` while also adding the private orchestrator
    source or library, and
    [`test_llm_wiki_block4_backend_gate.cpp`](../../tests/llm/test_llm_wiki_block4_backend_gate.cpp)
    has enterprise assertions for backend and dump behavior absent from the
    [core implementation](wikipedia/llm_wiki_plugin_impl.cpp). Assign each
    suite to its intended implementation and avoid mixed definitions.
    **Proposed target:** v2.5.0. Validate configured core-only and
    private-plugin-enabled builds, including missing-private-source and
    enterprise/community cases; inspect target sources and link maps, discover
    and run the relevant CTests, and retain results. Treat duplicate-symbol,
    ABI/header mismatch, unexpected skip, or assertions against the wrong
    implementation as failures; no such build outcome is asserted here.
- **Dependencies:** None.
- **Risk / trade-off:** Narrowing unsupported API behavior may require a
  compatibility decision; synthetic results can be mistaken for product
  evidence.
- **Success measures:** Every public operation has an explicit supported or
  disabled status; corpus, query-set, build, and hardware revisions are
  recorded; all chosen tests appear in CTest and have retained results.
- **Validation:** API/compatibility review; focused CMake/CTest discovery and
  execution; baseline Recall@1/3/5/10, MRR, latency, throughput, memory, and
  failure counts on the fixed workload.

#### Wave 2 — Content ingestion and persistence (P0; 4–6 person-weeks)

- **Goal:** Ingest real source content, preserve provenance, and report
  deterministic outcomes.
- **Tasks:**
  - [~] Harden heading-aware parsing/chunking and validation for invalid,
    missing, unreadable, and oversized inputs. File-count, per-file, and
    aggregate accepted chunk-text limits are implemented; total heap/disk
    resource bounds and broader fixtures remain.
    (Target: v2.5.0)
  - [~] Define idempotency and partial-write behavior; Wikipedia is now explicitly unsupported. Restart idempotency and commit acknowledgement remain. (Target: v2.5.0)
    - For core plugin → workspace ingestion, make counts and memory/index
      visibility reflect the documented commit boundary, not attempted
      writes. Cover copy/page/state/index/log failures, repeated input,
      basename/slug collisions, interrupted commit and restart. Preserve
      explicit partial outcomes rather than acknowledging missing artifacts.
  - [ ] Reconcile workspace persistence format and migration behavior. (Target: v2.5.0)
- **Dependencies:** Wave 1 contract and fixture corpus.
- **Risk / trade-off:** Parsing and persistence add I/O and storage costs;
  backward-compatible handling of existing placeholder records is unresolved.
- **Success measures:** 100% of accepted test fixtures produce content-derived
  chunks and source provenance; malformed/denied fixtures return documented
  errors; retries do not silently duplicate records; no fixed-result ingestion
  path remains enabled.
- **Validation:** Unit and integration tests for valid/invalid input, filters,
  partial failures, retries, persistence restart, and gated Wikipedia fixtures;
  inspect stored records against the declared schema.

#### Wave 3 — Option-aware retrieval and quality (P0; 4–6 person-weeks)

- **Goal:** Make plugin queries retrieve real indexed content and measure
  relevance independently of latency.
- **Tasks:**
  - [ ] Connect the plugin to the supported index reader and honor top-k, minimum score, workspace selection, and save-page behavior. (Target: v2.5.0)
    - Distinguish the plugin's in-memory scan from direct workspace reader
      calls. Define error-bearing reader outcomes, scoped identity and
      reader lifetime; test unavailable versus truly empty results, restart,
      option handling and cancellation. Decide whether query logging and
      page writes are separately authorized effects; report a save only
      after the chosen commit succeeds. Coordinate with the `llm` reader
      owner so BM25/vector lookup failures and partial results are not
      silently converted into successful RAG output.
  - [ ] Establish lexical retrieval as a measured baseline before adding embedding or reranking complexity. (Target: v2.5.0)
  - [ ] Retain source/evidence attribution in query results. (Target: v2.5.0)
- **Dependencies:** Waves 1–2; a configured index/backend and fixed judgments.
- **Risk / trade-off:** Dense retrieval or reranking may improve some queries
  while increasing latency, memory, and provider dependencies.
- **Success measures:** All public query options pass behavioral tests;
  Recall@k and MRR are reported on the held-out set. For the existing root
  LWP-01..08 acceptance set, target Recall@k >= 0.80; root Phase B remains the
  separate target of >=2x query throughput over Phase A at 50K chunks and p95
  <100 ms on representative hardware. Neither target is considered met without
  production-path results.
- **Validation:** Focused retrieval tests, held-out relevance evaluation,
  same-corpus backend comparison, and representative-hardware p50/p95/p99,
  throughput, and memory benchmarks. Use RAGAS-like measures only as
  complementary diagnostics, with human labels as the quality gate.

#### Wave 4 — Security, resilience, and operations (P0; 3–5 person-weeks)

- **Goal:** Bound failure and resource behavior and make security claims match
  enforced controls.
- **Tasks:**
  - [ ] Remove or strictly constrain fail-open screening where rejection is required; establish request, document, concurrency, timeout, memory, and disk limits or document enforceable integration limits. (Target: v2.5.0)
  - [ ] Rename the FNV-1a checksum or replace it with a keyed integrity mechanism appropriate to the threat model; test corruption and specify policy reload/recovery. (Target: v2.5.0)
  - [ ] Specify edition-gating and authorization responsibilities and align the thread-safety contract with implementation. (Target: v2.5.0)
- **Dependencies:** Waves 1–2; Wave 3 query boundary for request budgets.
- **Risk / trade-off:** Fail-closed handling can reduce availability; stronger
  integrity checks and logging add cost. The plugin cannot itself provide
  caller identity or tenant routing without an agreed integration contract.
- **Success measures:** Zero unauthorized cross-workspace results in the
  defined test matrix; every configured resource limit is enforced or assigned
  to a named integration boundary; workspace integrity failures are detected
  within the declared threat model; failed reload preserves the last-known-good
  policy; concurrent API tests pass under sanitizers where available.
- **Validation:** Security review against OWASP LLM risks and NIST AI RMF
  categories; negative tests for policy, gate, authorization, injection-like
  corpus/query inputs, corruption, and exhaustion; crash/restart and
  concurrent-load tests; verify operational instructions against observed
  behavior.

#### Wave 5 — v2.5.0 acceptance and release packet (P0; 1–2 person-weeks)

- **Goal:** Make v2.5.0 module readiness reviewable and repeatable.
- **Tasks:**
  - [ ] Close or explicitly defer each P0 gap with an owner and evidence. (Target: v2.5.0)
  - [ ] Update API, security, operations, and performance docs from final behavior. (Target: v2.5.0)
  - [ ] Attach source revision, configured test results, benchmark artifacts, and maintainer review. (Target: v2.5.0)
- **Dependencies:** Waves 1–4.
- **Risk / trade-off:** Unavailable representative hardware or external
  authorization integration can defer the release gate; do not substitute
  synthetic measurements.
- **Success measures:** All v2.5.0 production-readiness checklist items below
  have evidence or a documented release-blocking exception; no release
  readiness is inferred from this roadmap alone.
- **Validation:** Fresh supported build/test lane, reproducible benchmark
  rerun, security and governance sign-off, and link/source consistency check.

### v3.0.0 — Versioned knowledge and scalable retrieval

#### Wave 6 — Knowledge-sphere lifecycle and migrations (P1; 6–8 person-weeks)

- **Goal:** Turn existing sphere schema/configuration artifacts into an
  explicit, versioned runtime contract.
- **Tasks:**
  - [ ] Define registry, descriptor, validator, and migrator interfaces; enforce canonical, derived, ingested, and protected boundaries. (Target: v3.0.0)
  - [ ] Persist owner, source-of-truth, schema version, access scope, retention, lifecycle, and migration target. (Target: v3.0.0)
  - [ ] Implement deterministic, idempotent migration and rollback. (Target: v3.0.0)
- **Dependencies:** v2.5.0 persistence and provenance contract (Waves 1–2);
  architecture review before public API or persisted-format changes.
- **Risk / trade-off:** A richer registry and dual-version migration increase
  storage and compatibility complexity; do not silently promote the current
  design-only artifacts into runtime policy.
- **Success measures:** 100% of persisted spheres validate against a versioned
  schema and have required provenance/ownership; migration is idempotent;
  failed migration retains readable last-known-good data; protected content
  cannot enter a public scope in the test matrix.
- **Validation:** Schema/contract tests; old-to-new and rollback integration
  tests; mixed-version reader/writer tests; access-isolation tests; audit
  review of lifecycle transitions.

#### Wave 7 — Retrieval strategy and scale (P1; 6–10 person-weeks)

- **Goal:** Select retrieval complexity using quality, latency, and cost
  evidence rather than assumptions.
- **Tasks:**
  - [ ] Compare lexical, dense, hybrid/fusion, and optional reranking strategies using identical corpus revisions and labels. (Target: v3.0.0)
  - [ ] Keep providers replaceable and report fallback/degradation explicitly. (Target: v3.0.0)
  - [ ] Revisit chunking, cache, and index configuration only with benchmark evidence. (Target: v3.0.0)
- **Dependencies:** v2.5.0 production retrieval and evaluation set (Wave 3);
  Wave 6 provenance/scope contract for filtered retrieval.
- **Risk / trade-off:** Reranking can improve quality at added compute cost;
  embedding/model changes can invalidate caches or reduce out-of-domain
  effectiveness.
- **Success measures:** The selected strategy has a reproducible Recall@k/MRR
  and p95/throughput/cost profile across the fixed and held-out domain sets;
  it meets root Phase B latency/throughput targets or has an explicit,
  maintainer-approved alternative. No quality gain is accepted if it violates
  the agreed resource budget or scope isolation.
- **Validation:** Heterogeneous held-out evaluation informed by BEIR;
  relevance judgments plus complementary faithfulness/context diagnostics;
  representative 50K-chunk and larger-scale runs where supported; cold/warm
  cache, provider unavailable, and degraded-mode tests.

#### Wave 8 — Governance, tenancy, and operational maturity (P1; 4–7 person-weeks)

- **Goal:** Make lifecycle, isolation, recovery, and change control
  observable across supported deployments.
- **Tasks:**
  - [ ] Define the plugin-to-service identity/authorization seam and add actor-attributed lifecycle/audit events where identity is available. (Target: v3.0.0)
  - [ ] Specify backup, restore, retention, policy rollout, and rollback procedures. (Target: v3.0.0)
  - [ ] Map controls to a selected governance framework without claiming certification or legal compliance. (Target: v3.0.0)
- **Dependencies:** Waves 4 and 6; integration owners for identity,
  retention, and audit sinks.
- **Risk / trade-off:** Stronger audit and isolation controls can add storage
  and latency; external identity and compliance obligations vary by deployment.
- **Success measures:** Every supported deployment has an owned identity and
  workspace boundary, a tested backup/restore procedure, auditable lifecycle
  changes, and documented SLO/resource limits; unresolved control gaps are
  visible in the release evidence packet.
- **Validation:** Cross-workspace and failover tests; policy rollback and
  recovery drills; access review; security/governance sign-off; operator
  runbook exercise.

## Production Readiness Checklist

- [~] Public API behavior, ownership, failure semantics, and thread-safety agree with implementation; configured concurrency evidence remains.
- [~] Ingestion processes real content, preserves provenance, and reports partial failures; resource bounds and restart durability remain.
- [~] Query honors supported lexical options and exposes failure/degradation; production retrieval is not yet wired.
- [x] Wikipedia ingestion processes input behind the intended feature gate or is explicitly unsupported.
- [ ] Workspace persistence has tested integrity, migration, recovery, and concurrency guarantees.
- [ ] Authorization and tenant/workspace isolation are enforced at a documented and tested boundary.
- [ ] Focused tests are configured, discovered, and pass in supported build lanes.
- [ ] Production-path quality and performance results are reproducible and meet accepted targets on representative hardware.
- [ ] Security, operational, and governance reviews are recorded; no technical control is overstated as legal compliance.

## Known Issues & Limitations

See [`MODULE_GAPS.md`](MODULE_GAPS.md), [`SECURITY.md`](SECURITY.md), and
[`PERFORMANCE_EXPECTATIONS.md`](PERFORMANCE_EXPECTATIONS.md) for source-verified
detail. At planning time, process-local non-indexed plugin queries,
unsupported Wikipedia processing, compile-time-only edition selection, heuristic
screening, non-cryptographic workspace checksum, incomplete policy/sphere
runtime integration, and synthetic-only module benchmarks remain material
gaps. No module-specific production benchmark result or release test result is
claimed here.

## Breaking Changes

- Public request/result structures, plugin lifecycle, thread-safety guarantees,
  and workspace/persisted schema changes require API/ABI and data migration
  review before v2.5.0. Status/degradation fields change the public result
  layout and the beta plugin contract therefore advances from 0.1.0 to 0.2.0;
  mixed 0.1.0/0.2.0 host-plugin binaries are not supported.
- v3.0.0 is the proposed point to adopt versioned knowledge-sphere and
  migration contracts. No compatibility alias or silent legacy path is planned;
  any required transition must have an approved scope, owner, and sunset.

## Research References

1. N. Thakur et al., “BEIR: A Heterogeneous Benchmark for Zero-shot Evaluation
   of Information Retrieval Models,” NeurIPS 2021,
   [arXiv:2104.08663](https://arxiv.org/abs/2104.08663). Supports heterogeneous
   retrieval evaluation and cost/quality comparisons; it is not an `llm_wiki`
   benchmark result.
2. S. Es et al., “Ragas: Automated Evaluation of Retrieval Augmented
   Generation,” 2023, [arXiv:2309.15217](https://arxiv.org/abs/2309.15217).
   Supports separating retrieval context, faithfulness, and generation
   diagnostics; automatic metrics remain proxies.
3. OWASP GenAI Security Project, [Top 10 for LLM Applications 2025](https://genai.owasp.org/llm-top-10/).
   Relevant risks include prompt injection, vector/embedding weaknesses, and
   unbounded consumption; retrieval augmentation is not a substitute for
   authorization or input/resource controls.
4. NIST, [AI 600-1: Artificial Intelligence Risk Management Framework:
   Generative Artificial Intelligence Profile](https://doi.org/10.6028/NIST.AI.600-1),
   July 2024. Used as a voluntary risk-management reference, not a compliance
   certification.

## Open Assumptions and Knowledge Gaps

- The root roadmap's 50K-chunk p95/throughput targets are project targets for
  WikiIndexStore Phase B; a production benchmark must confirm whether the
  `llm_wiki` plugin path can use that implementation and workload.
- No fixed production corpus, query set, labeled relevance judgments, hardware
  baseline, or passing module release-test report is recorded in this plan.
- External identity, tenant routing, retention, and audit ownership are
  service/deployment responsibilities until an integration contract assigns
  them to the module.
- Schedule and person-week estimates are provisional and must be revised after
  Wave 1.
- Product-owner confirmation is needed for the prioritized user groups and
  canonical use cases before the evaluation corpus is frozen.
- Developer wiki health was generated on 2026-12-07 and reports 8,162
  sources (`ai_context/developer_llm_wiki/WIKI_STATUS.json`); it explicitly
  describes a historical incremental snapshot, not the merged worktree.
  The curated Excerpt proposal links in `MODULES_AND_APIS.md` describe targets,
  not current plugin behavior. This roadmap relies on current source and
  module-local documents for the latter.

> Exact model backend not verifiable from final document text alone.
