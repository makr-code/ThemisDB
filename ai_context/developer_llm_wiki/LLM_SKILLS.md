---
Author: "ThemisDB Team"
Created: "2026-11-17"
Last Updated: "2026-12-15"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM Agent Skills

## Current placement and target modules

The registry core lives in `src/agent_skills/` as `themis_agent_skills` and
owns package discovery, validation and explicit loading. Its existing
`themis::llm` namespace is retained. The LLM module retains optional orchestration/ToolRegistry
adapters. The separate `themis_excerpt` contract library implements
knowledge-entity and draft codecs and bounded reference checks; it does not
provide durable entities or evidence storage. A future admitted skill
identity/revision reference must not make Excerpt depend on or call the skill
registry. The trusted host coordinates both modules and authorizes every
operation. See the [Agent Skills extraction plan](../../src/llm/ROADMAP.md#agent-skills-module-extraction)
and [module-boundary ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md#planned-module-boundaries).

## Scope and runtime behavior

The Agent Skills module provides `themis::llm::SkillRegistry`, an opt-in,
read-only catalog for portable skill packages. A package is a child directory
of an explicitly configured root containing a `SKILL.md` with YAML frontmatter.
`refresh()` validates package metadata and atomically publishes a snapshot;
`list()` returns sorted metadata including the manifest digest, while `load(name)` and
`readResource(name, relative_path)` return selected content only on request.
Discovery reads the bounded whole manifest, enforces the separate configured
instruction-body limit, and records its SHA-256; it reads each manifest once.
Each refresh defaults to 4,096 immediate entries and 64 MiB of aggregate
manifest bytes across all roots; both budgets can be explicitly configured and
non-directory entries count toward the entry budget. Exceeding either budget
returns `ERR_LLM_SKILL_SCAN_LIMIT` and preserves the prior metadata snapshot.
The aggregate read includes instruction bodies; zero body-byte I/O is not
provided. These public option fields are appended for source compatibility,
but prebuilt consumers must be rebuilt because the struct layout changes.
Existing catalogs above either default now fail refresh unless the host raises
the relevant budget explicitly. Hosts supplying the shared error registry must
register the new scan-limit code. Load and resource reads reject a changed manifest.
`readResourceWithRevision()` also returns the manifest and resource hashes for
the bytes read. Resource bytes can change independently, so this is not an
atomic package revision.
The standalone development install exports the relocatable
`ThemisAgentSkills::themis_agent_skills` CMake target; dependencies and the
shared error-registry implementation, when needed, remain the host's
responsibility. This export does not apply to the root-build install.
On 2026-12-11, a fresh Ubuntu/WSL2 Debug standalone build rebuilt the current
library and passed both its focused registry suite and
`agent_skills_installed_package_consumer` CTest (2/2), including relocation and
host-supplied error-registry linkage for the current scan-limit contract.
A fresh Windows/MSVC Debug standalone build passed the same two CTests after
the package consumer harness was updated to propagate spdlog's transitive
`fmt_DIR` and scope the vcpkg runtime DLL path for the nested CTest. The
Ubuntu/WSL2 pair passed again after that change. A later source-wired
read-only `HttpServer` catalog path is described below; production qualification
and an exhaustive platform matrix remain open.

The optional `registerSkillTools()` helper exposes `list_skills`, `load_skill`,
and `read_skill_resource` through the existing `ToolRegistry`. Registration
does not enable these tools: the active `ModeSpec` allow/deny rules still
control calls. List entries and load output include `revision_sha256`; resource output includes
`manifest_sha256` and `resource_sha256`. Load and resource calls accept an
optional `revision_sha256` from the list result and fail closed for malformed
or stale selections. See the [package catalog](../../config/agent_skills/README.md)
for the shipped skills and their purposes. They do not
automatically invoke one another. Mutation and file-edit guidance does not
grant execution or filesystem permission. The YAML configuration skill treats
the main config schema as configuration-specific, not universal, and records
the config validator's partial Draft 7 support.
The process/BPMN skill keeps model YAML, BPMN conversion, and mining as
separately verified host-orchestrated stages. It records the conflicting AQL
implementation claims, the Windows stub, and the absence of an assumed
administrative YAML file; it does not claim automatic model changes.
The similar-case research skill coordinates only separately authorized
retrieval and document-read capabilities; it does not provide an executor,
automatically fuse search paths, or establish source completeness.
The `themisdb-data-tool-guidelines` package provides opt-in guidance for
bounded use and reporting across data-tool families. It does not expose
tools, enforce policy, or automatically attach itself to other skills.
The internal tenant entity read acquires policy, credential and tenant fences
before its checked storage read. Oversized values are rejected before their
result copy, but it has no deadline. The Agent Skills HTTP host separately
acquires the same fence set for publication and holds it through response
construction.
An internal delegated single-entity adapter fixes host identity and limits and
requires exact resource grants and budgets. Current policy is rechecked around
the provider read. An opt-in HTTP route composes it with the pinned one-shot
execution after live scope, exact route-policy and tenant/collection checks.
The companion shape tool returns only field names and JSON type names, never
stored values or ciphertext.
Startup and HTTP execution remain disabled by default, and MCP exposure remains
absent. The provider operation is still not cancellable. Successful HTTP
execution first commits an encrypted, tenant-scoped `__agent_skill_runs`
governance record through fenced `TransactionManager` commit, then acquires a
publication lease before building HTTP 200. The configured governance key must
exist; missing scopes, exact write policy, invalid key material or commit
failure suppress publication. The persisted record contains the full pinned
`SKILL.md` and response only as encrypted blobs, plus bounded integrity and
execution metadata. Network delivery remains outside the database transaction.
The C++ `bootstrapAgentSkillsHost()` helper can initialize an opt-in catalog;
`SkillSelectionIssuer` binds host-supplied identity and a selected manifest,
optionally a resource, to digest-checked revalidation. The HTTP server uses
these primitives only when execution is separately enabled; the issuer does
not itself authenticate a caller. The HTTP process stops its intake before
shutting down the catalog so in-flight routes cannot outlive their registry.
`restrictToSkillMode()` preserves configured denials while restricting a
validated mode pack to catalog tools; a host must explicitly apply it.
`registerSelectedSkillTool()` provides delegated access to one pinned
manifest or resource with exact grants and a live host policy callback checked
before and after bounded reads. Checks are snapshots, not atomic revocation;
it does not wire a server or authorize database operations.
`SelectedSkillExecution` is an isolated one-shot orchestrator. The base
constructor remains manifest-only, while an explicit host overload admits only
named delegated tools already allowed by the mode. The tenant entity host
composes the one bounded read provider through that overload.
Some skill bodies name optional reusable guidance dependencies. They are
advisory text, not registry-validated dependencies: hosts explicitly load
selected packages and remain responsible for authorization, budgets, and
propagating errors and provenance.

`SkillDelegationContext` provides a separate host-side attenuation primitive:
exact action/resource grants, fixed principal and tenant, monotonic expiry,
and atomic aggregate tool-call/candidate/content-byte accounting shared by
derived contexts. Root creation requires a trusted host callback to approve
every exact grant for the authenticated principal and tenant; a missing
callback, denied grant, or standard policy exception fails closed. It rejects
wildcard grants, added permissions, and later child expiry.
`ToolRegistry::registerDelegatedTool()` requires this context, a matching
`tool.invoke` capability, and an available shared tool-call budget; ordinary
dispatch cannot invoke such handlers. Handlers must still enforce
resource-specific capabilities and account candidate/content usage. Existing
handlers and RAG remain on their prior authorization paths and are not
constrained by this context.

`SkillSelectionIssuer` adds the host-owned selection-association boundary in
`llm`. A trusted host must create the non-JSON-serializable association from
authenticated principal/tenant and resolved mode state. It binds an opaque
handle to canonical package root, exact name, pinned manifest revision,
optional normalized resource path/revision, an allow policy decision and a
steady-clock evaluation time. `revalidate()` calls the existing pinned
`SkillRegistry` APIs and rejects root, name, manifest, or resource mismatches.
This block performs no tool dispatch, package execution, database access, or
production host activation; selection handles and identity must never be
accepted from tool JSON or model output. Public list/load/resource result JSON
is unchanged.

## Excerpt contract and proposed integration

The [proposed ADR](../../docs/architecture/ADR-excerpt-knowledge-entities.md#skill-system-independent-modules-host-coordinated-integration)
defines host-coordinated integration between separate `excerpt` and
`agent_skills` modules. Excerpt provides entity-scoped evidence and skills
provide procedural guidance. Explicit entity/skill bindings, loaded
package/resource revision evidence, current authorization checks and delegated
executor paths are proposed, not implemented by the registry. The existing
delegation primitive fixes principal and tenant but has no explicit
knowledge-entity field; ordinary handlers and RAG do not inherit its checks.

The [separate data contracts](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md)
place identity/lifecycle in a dedicated `KnowledgeBaseEntity`. Domain/personal
profiles, evidence, skill bindings and host-only execution context have distinct
contracts and revisions; the base is neither storage `BaseEntity` nor a skill
descriptor, and a persisted binding cannot grant execution authority.

The shipped [excerpt-knowledge-entity skill](../../config/agent_skills/excerpt-knowledge-entity/SKILL.md)
provides this workflow as explicitly loaded guidance, including a package-local
contract checklist and examples of the implemented library slice. Excerpt's
codecs and bounded caller-supplied snapshot checks validate structure and
references, not source admission, rights, freshness or publication. A
[cross-module test](../../tests/excerpt/test_skill_contract.cpp) checks
the examples against those codecs; it is not production host integration.
Durable entity persistence, immutable skill revisions, entity bindings and
entity-aware executors remain proposed. Loading the package alone activates
none of them.

The host remains responsible for admitted selection, exact entity-resource
grants, shared budgets and lifetime. Generated knowledge is draft-only until
separately approved; generated skills cannot self-install or activate tools.
The [Excerpt host-integration backlog](../../src/llm_wiki/ROADMAP.md#excerpt-migration-proposal)
and [LLM gate](../../src/llm/ROADMAP.md#proposed-excerpt-and-skill-integration)
track revision, isolation, revocation and provenance evidence. This addition
does not claim configured test execution or refresh the wiki source snapshot.

## Trust and deployment boundaries

Skill instructions and resources are untrusted prompt input. They cannot grant
permissions, execute scripts, access database state, or authorize query or
graph operations. Any retrieval or executor tool must be separately configured
and enforce caller scope, read-only policy, and resource limits itself.

The registry validates paths and content, including symlinks, path escapes,
UTF-8 and configured size limits. Discovery rejects an instruction body above
its separate configured limit before publishing its descriptor. If a file
grows after its size preflight, each read is capped at the remaining allowance
plus one overflow-detection byte; instrumented physical-read accounting is
still open. The count cap also limits the number of such sentinel reads per
refresh. Each selected manifest or resource is opened component-by-component
without following POSIX symlinks or Windows reparse points and is read through
the validated native handle. Separate files still do not form one atomic
package revision, so configured roots remain trusted admission sources.
Concurrent refresh calls scan independently and publish complete snapshots in
completion order; hosts requiring invocation order or latest-started-wins
semantics must serialize calls externally. Discovery reads the bounded whole
manifest, including its body.

The CMake runtime install and ZIP staging include the complete `config/`
directory, which contains these packages. Package presence does not make them
discoverable or activate tools. A host must configure
`SkillRegistryOptions::roots` to the deployed `agent_skills` directory (or
another trusted root), call `refresh()`, handle failures, and explicitly
register and allow any skill tools it intends to expose.

The `llm.agent_skills` bootstrap helper is disabled by default, requires an
explicit canonical root, performs the initial refresh before reporting
readiness, supports an explicit required or optional startup policy, and
serializes later host refresh calls. A host-supplied platform packaged root is
selected only by explicit opt-in; there is no fallback scan or watcher.
`AgentSkillsHostRuntime` composes the catalog with a successfully loaded and
validated mode spec, retains the base `AIOrchestrator` and
`SkillSelectionIssuer`, and is activated by `main_server` before listeners.
Exactly one Agentic mode is required before readiness. Each selected Agentic
inference forwards only registered tools accepted by `ToolRegistry::isAllowed`,
including mode denies; other modes receive no tool definitions. Provider
failure status is preserved even if a failed response contains partial text.
A successful catalog refresh restores readiness after a transient catalog
failure when the validated mode pack is still available. Some providers use
`InferenceRequest::tools` to force grammar-constrained tool-call JSON, so the
one-shot endpoint may not permit a free-form final answer and does not run a
follow-up inference after a tool call. Required failures block startup; optional
failures remain unavailable. Tools are not attached to network MCP, and the
HTTP route does not authorize effects.
Custom deployments that omit the runtime config payload must copy the packages
to their chosen trusted root.

With the current CMake Linux package prefix `/usr`, the primary installed
directory is `/usr/etc/themisdb/agent_skills`; a compatibility copy is also
installed under `/usr/bin/config/agent_skills`. Windows installs and ZIP
packages carry it under `config/agent_skills` at the install/package root.
These paths describe current packaging behavior, not a default registry root.

`src/main_server.cpp` now accepts an explicit `THEMIS_AGENT_SKILLS_ROOT`
environment setting and passes it to `HttpServer`. A configured root must be
absolute and successfully scan at startup or server construction fails; the
snapshot is refreshed only by restarting the server. With no root configured,
the endpoints return unavailable. The authenticated HTTP catalog exposes
`GET /api/v1/llm/skills` (metadata only) and
`POST /api/v1/llm/skills/load` (exact listed manifest SHA-256 required).
Requests require the general `llm` access gate plus explicit
`llm.skill.list`/`llm.skill.read` policy grants over the catalog or exact skill
resource. Verified principal and optional tenant come from the authorization
result, not request payloads. Loaded instructions are returned as
`trust_level: "untrusted"`; this route does not invoke an LLM, ToolRegistry,
RAG, script, Excerpt operation, or publication. Operator-managed roots remain
trusted admission inputs and should not be writable by untrusted processes.
This closes only a read-only host attachment slice, not production
qualification or the planned action/delegation flow.

## AutoML artifact inference skill

The `automl-artifact-inference` skill is guidance for authorized, version-pinned
read-only AQL inference. The authenticated HTTP provider validates exact raw
feature names and numeric preprocessing against the pinned model. The caller
must still establish feature meaning and provenance independently; other AutoML
prediction APIs remain permissive. The skill does not enforce checks or grant access; see the
[query API](../../src/query/API.md).

## Native time series tool

`timeseries-window-analysis` can invoke the separately registered, read-only
`compare_timeseries_windows` tool. The host binds a caller-authorized
collection and metric; optional geography does not restrict supported source
domains. See the [tool contract](../api_contracts/llm.md).

## Native graph and time-series tool

`asset-impact-analysis` can invoke the separately registered, read-only
`analyze_asset_impact` tool. The host fixes the authorized graph ID, outgoing
edge type, metric, and principal scope; the tool accepts a start asset and
bounded time-window/depth arguments. Traversal overflow or storage errors fail
the whole request rather than returning a partial graph. Optional GeoJSON
radius filtering is also bounded. Graph and TSStore reads are synchronous and
do not share a snapshot. `edges_examined` counts incoming preflight and outgoing
traversal entries, not unique edges. JSON-backed node serialization and field
updates preserve nested locations; previously discarded fields are not
recoverable. For host-side delegated execution, register with
`registerDelegatedAssetImpactAnalysisTool()` and issue exact `graph.read`
and `timeseries.read` grants for the bound graph ID and metric. The handler
meters adjacency entries, node documents, time-series records/chunks, decoded
samples, and serialized/decrypted payload bytes against the shared context
budget. Payload bytes are charged after storage retrieval and before parsing
or decoding; this is not physical storage-I/O admission. See the
[tool contract](../api_contracts/llm.md) and
[package instructions](../../config/agent_skills/asset-impact-analysis/SKILL.md).

## Focused coverage

`tests/agent_skills/test_skill_registry.cpp` covers registry validation,
snapshot behavior and concurrency without linking LLM. The separate
`tests/llm/test_skill_registry.cpp` covers optional tool policy and
discovery/loading of the shipped packages. With the built-in time series module it also checks the
native comparison and asset impact tool against RocksDB and TSStore. The CTest
entry is `test_skill_registry_LlmFocusedTests`.
`tests/llm/test_ai_orchestrator.cpp` covers delegated ToolRegistry admission,
context propagation through agentic dispatch, budget charging, and rejection
of context-free or legacy-handler dispatch. The bounded graph API coverage is
registered as `test_graph_bounded_bfs_GraphFocusedTests`.
`tests/llm/test_skill_registry.cpp` also covers delegated asset-impact grants,
shared candidate/content exhaustion, and metering of compressed TSStore chunks;
the CPU-only modular LLM build ran 14 cases with 13 passing before the JSON
round-trip correction. On 2026-12-11, a fresh Ubuntu/WSL2 Debug modular build
under `/mnt/f/ThemisDB/build-agent-skills-llm-integration` completed the focused
LLM target with pinned `llama.cpp` commit
`5795cac5b0002c70e177dab685a0c979b82074c9`. Both
`registry_AgentSkillsFocusedTests` and
`test_skill_registry_LlmFocusedTests` passed (2/2); this closes the earlier
post-correction rerun gap. The same build then passed the separate
`test_ai_orchestrator_LlmFocusedTests` and
`test_graph_bounded_bfs_GraphFocusedTests` CTests (2/2) after aligning their
fixtures with current successful-response and fail-closed key-validation
contracts. After the 2026-12-11 entry-count and aggregate-manifest limits were
added, the same build rebuilt the registry target and passed
`registry_AgentSkillsFocusedTests`; this verifies the boundary, retention and
1,000-package fixtures without changing the existing performance-evidence
limitations.
On 2026-12-11, `AgentSkillsRegistryBenchmarkSmoke` passed in a fresh WSL2
Release build. For 1,000 packages and 85,780 manifest bytes, 20 one-iteration
repetitions reported nearest-rank p95 of 51.377 ms for refresh, 1.107 ms for
list and 88.318 us for one selected load. After handle-bound no-follow opens
were implemented, the same profile measured 69.085 ms refresh p95, 1.190 ms
list p95 and 88.586 us load p95. This is local benchmark evidence on the F:
Windows-mounted filesystem, not an approved release-CI storage profile or a
qualified latency gate.
On the active Windows/MSVC Debug build
`F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-e2e`, direct CTest
execution passed `registry_AgentSkillsFocusedTests` in 12.89 seconds on
2026-12-11. This closes the Windows Registry rerun gap for the
bounded-discovery change; it is not evidence for a Windows LLM focused build
or a standalone installed-package consumer rerun.
On the standalone WSL2/GCC build
`F:\ThemisDB\build-agent-skills-standalone`, the 2026-12-11 rerun passed
both `agent_skills_installed_package_consumer` (35.92 seconds) and
`registry_AgentSkillsFocusedTests` (0.38 seconds), a combined 2/2 CTest
result. This qualifies the standalone install/consumer path for this revision
but not Windows consumer or release evidence.
The repeat standalone run after the host-handoff change passed
`agent_skills_installed_package_consumer` in 169.17 seconds and
`registry_AgentSkillsFocusedTests` in 0.53 seconds, combined 2/2. The repeat
Windows/MSVC Registry CTest passed in 27.74 seconds. These are functional
repeat results, not latency or release benchmarks.
On 2026-12-11, the separate Windows LLM focused-target build in
`F:\CopilotSessionBuilds\ThemisDB\build\windows-debug-e2e` stopped with
C1083/Permission denied on `vec_knn.cpp.obj`; Ninja stopped while the shared
build directory was active. CMake reported no source diagnostic. This is a
build-directory lock/environment blocker, not a test pass or source failure,
and the Windows LLM rerun remains open.
On 2026-12-11, the standalone WSL2/GCC and Windows/MSVC Registry suites passed a
package-directory removal/recovery fixture. Load and resource reads returned
NOT_FOUND while the package directory was absent and retained list metadata
stayed visible; recreating the package and refreshing restored load and
resource operations. This strengthens snapshot-lifetime coverage but does not
establish a multi-file package transaction or untrusted-source admission policy.
The optional tool adapter now rejects extra JSON fields in
`list_skills`, `load_skill`, and `read_skill_resource` at runtime with
`ERR_TOOL_INVALID_INPUT`, matching the schemas' `additionalProperties: false`.
The 2026-12-11 WSL focused rebuild completed after fixing a shared
`HttpServer` lambda capture that blocked the network dependency. The adapter
fixtures now pass explicit `json::object()` values to `list_skills`, matching
its object schema; `test_skill_registry_LlmFocusedTests` passed with all 18
GTest cases (1/1 CTest). Host identity association and production activation
remain open. A fresh bounded search of production `src/`, `include/` and
`examples/` found no registry construction or `registerSkillTools()` call;
therefore activation remains an explicit host-implementation decision rather
than an incomplete automatic wiring path.
After the shared build became idle on 2026-12-11, Ninja reported no work to
do and the post-change `test_skill_registry_LlmFocusedTests` rerun passed 1/1
in 6.11 seconds. This closes the immediate cache/build rerun gap for the
extra-field fixture, not Windows build-matrix or production activation.
Additive pinned overloads now bind `load()` and resource reads to an exact
manifest SHA-256; malformed, mismatched and stale pins fail without success
payload fields. The standalone WSL2/GCC 35-test Registry suite and Windows/MSVC
Registry CTest pass the revision-pin and race coverage. Resource reads remain
per-read identities and do not promise atomic package/resource revision.
The shipped-package case includes `excerpt-knowledge-entity` and its checklist.
The focused build does not establish production host activation or release
qualification.

`SKILL-OPEN-01` is implemented: POSIX uses a full `openat`/`O_NOFOLLOW` chain,
Windows rejects reparse components and validates each opened handle against
the expected final path, and the cross-platform registry suites pass. Approval
to proceed with `SKILL-HOST-01` was accepted by `makr-code` on 2026-12-14.
The authenticated `HttpServer` has an opt-in catalog and a separate pinned,
read-only Skill-to-RAG handoff through `THEMIS_AGENT_SKILLS_ROOT`. RAG requires
skill-read plus collection-read authorization for the same non-empty verified
principal and non-empty tenant, allows one 16 KiB-default skill body per
request, and treats it as untrusted context only. Each new request rechecks the
active policy; policy reload timing and in-flight cancellation are not
guaranteed, and the existing
retrieval deadline does not cancel synchronous inference. No tool execution,
scripts, or mutations are enabled. The HTTP source and focused tests are
present, but this run has not qualified their execution or supported platforms.
Package signatures/immutable multi-file revisions and operation-level
delegated authorization remain open. MCP network handler dispatch remains
disabled pending resource authorization. Excerpt operations remain blocked on
their separate admission, rights and ingress gates. See the
[Agent Skills roadmap](../../src/agent_skills/ROADMAP.md).
Separately, on 2026-12-12, `main_server` activation was narrowed to a process-owned
runtime. It performs initial refresh plus mode-spec validation before listener
readiness and retains catalog/orchestrator/issuer lifetime. The approved
authenticated HTTP transport is `GET/POST /api/v1/agent/skills`; its route is
registered under `llm` scope, requires verified principal and tenant context,
applies exact policy grants to non-admin callers, and treats a supplied tenant
header only as a consistency check. GET exposes metadata only. POST accepts a
name, pinned manifest revision and prompt, rejects stale selection before
inference, and creates a fresh orchestrator per request. The selected
instructions are passed as untrusted guidance; retrieval is disabled and the
orchestrator exposes only metadata, instruction and package-relative resource
read tools bound to the host-selected skill. Tool JSON cannot carry principal,
tenant, package, root or revision identity. This is a one-shot HTTP operation,
not a multi-step agent loop, and it grants no database, retrieval or effect
operation. No network MCP Agent Skills route exists. The focused server target
built successfully in the Windows Debug modular profile after adding
`domain_follower.cpp` to the modular LLM source inventory.
`test_route_authorization_ingress_server_FocusedTests` passed and covers the
actual loopback TCP listener, authorization and revision behavior,
successful fake-provider inference, and draining two concurrent in-flight
inferences during shutdown. On 2026-12-13, the rebuilt listener CTest passed
1/1 in 109.54 seconds; the direct
`AgentSkillsInferenceDrainsBeforeServerStopReturns` GoogleTest passed 1/1 in
8.198 seconds and passed three additional consecutive repetitions (3/3).
Both provider calls entered before shutdown; stop waited until release and
both HTTP 200 responses completed. This is bounded two-request
coverage, not sustained-load or bounded-shutdown evidence. The focused
`test_agent_skills_host_bootstrap_LlmFocusedTests` CTest also passed 1/1. The
launched `agent_skills_server_process_e2e` passed,
verifying metadata-only listing, unauthenticated denial, tenant binding, and
list-only policy denial of POST. The listener and process tests passed
together 2/2 on the earlier final rerun. A fresh Windows Debug run also staged
the `runtime` install component with `cmake --install ... --component runtime`
and passed the same process E2E against the staged `bin\themis_server.exe`.
A follow-up CPack run generated a component-scoped ZIP with
`CPACK_ARCHIVE_COMPONENT_INSTALL=ON` and `CPACK_COMPONENTS_ALL=runtime`;
after extraction, the same process E2E passed against the ZIP's
`bin\themis_server.exe`. This verifies the Windows Debug runtime-component
archive. A subsequent full monolithic Windows Debug CPack ZIP was generated
after building the missing Geo shader and `themis-vector-legacy-assessment`
tool. Extraction confirmed the server, `haversine_distance.comp.spv`, and
assessment tool were present; the process E2E passed against the archived
`bin\themis_server.exe`. CPack emitted developer warnings for CMP0207 path
normalization. This verifies the Debug ZIP, not the WIX installer or a release
package. WIX generation initially lacked `candle.exe`; a
repository-signature-verified WiX 3.14.1 NuGet package was staged temporarily.
WiX Light failed with LGHT0103 under a long temp path (283 characters) even
though the staged files existed. With the short output prefix
`C:\wxs-agent\packages`, CPack generated the 151,114,552-byte MSI.
Administrative extraction succeeded, and the Skills process E2E passed
against the extracted `themis_server.exe`; this was not a registered
install/upgrade/uninstall. The MSI component allow-list omits `shaders`, and
the extracted MSI had no SPIR-V files, unlike the ZIP; shader availability is
not covered by this Skills E2E.
The two Skills-specific listener GTests passed directly together (2/2, 12.4
seconds). A later combined CTest rerun passed the process E2E but timed out
the full listener suite at its 120-second limit during concurrent builds.
Human transport and E2E acceptance for this Agent Skills scope was granted on
2026-12-13. Registered WIX install/upgrade/uninstall, release-package
qualification, broader drain-under-load evidence, separate delegated action
authorization, the full product/platform build matrix, and overall
production/GA readiness remain open; these focused results do not close
`SKILL-HOST-01`.

Focused 2026-12-12 packaging validation passed on both available standalone
toolchains. The WSL2/GCC Debug build in
`/tmp/themis-agent-skills-standalone-validation` passed
`agent_skills_installed_package_consumer`,
`registry_AgentSkillsFocusedTests`, and
`selection_AgentSkillsFocusedTests` (3/3, 19.97 seconds). The corresponding
Windows/MSVC Debug standalone build in
`F:/CopilotSessionBuilds/ThemisDB/build/agent-skills-standalone-validation`
passed the same three CTests (3/3, 32.89 seconds). These runs verify package
relocation/consumer linkage plus current-platform selection tests; they do not
claim a root server release package.

The Windows root modular Debug build
`F:/CopilotSessionBuilds/ThemisDB/build/windows-debug-e2e` passed
`registry_AgentSkillsFocusedTests`, `selection_AgentSkillsFocusedTests`, and
`test_agent_skills_host_bootstrap_LlmFocusedTests` (3/3, 21.99 seconds). The
host runtime cases cover disabled/default startup, required versus optional
activation failures, explicit packaged-root selection, atomic selection-tool
publication, stale manifest/resource rejection, serialized refresh/activation,
and terminal shutdown. This evidence alone does not establish HTTP or network
MCP Agent Skills route coverage.

The main Draft-7 schema now models `llm.orchestrator` under
`llm.properties` rather than as an unknown keyword inside the Agent Skills
`allOf` clause. Boundary cases verify disabled skills, enabled skills plus
orchestrator, enabled skills without `root`, invalid orchestrator types and
unknown orchestrator fields. The focused host runtime CTest passed 1/1 after
adding this schema-placement regression.

## Canonical sources

- [`SkillRegistry` API](../../include/agent_skills/skill_registry.h)
- [Optional LLM tool adapter](../../include/llm/skill_tool_adapter.h)
- [`SkillDelegationContext` API](../../include/llm/skill_delegation_context.h)
- [LLM architecture](../../src/llm/ARCHITECTURE.md)
- [LLM API contract](../api_contracts/llm.md)
- [Skill package catalog and host setup](../../config/agent_skills/README.md)
- [AQL mutation drafting skill](../../config/agent_skills/aql-mutation-draft/SKILL.md)
- [AQL plan analysis skill](../../config/agent_skills/aql-plan-analysis/SKILL.md)
- [AQL query review skill](../../config/agent_skills/aql-query-review/SKILL.md)
- [AQL read-query skill](../../config/agent_skills/aql-read-query/SKILL.md)
- [Excerpt knowledge entity skill](../../config/agent_skills/excerpt-knowledge-entity/SKILL.md)
- [File edit skill](../../config/agent_skills/file-edit/SKILL.md)
- [File import planning skill](../../config/agent_skills/file-import-planning/SKILL.md)
- [File inspection skill](../../config/agent_skills/file-inspection/SKILL.md)
- [Hybrid search diagnostics skill](../../config/agent_skills/hybrid-search-diagnostics/SKILL.md)
- [Log analysis skill](../../config/agent_skills/log-analysis/SKILL.md)
- [BPMN and process mining skill](../../config/agent_skills/process-bpmn-mining/SKILL.md)
- [RAG retrieval skill](../../config/agent_skills/rag-retrieval/SKILL.md)
- [RAG evaluation skill](../../config/agent_skills/rag-evaluation/SKILL.md)
- [Similar case research skill](../../config/agent_skills/similar-case-research/SKILL.md)
- [ThemisDB YAML configuration skill](../../config/agent_skills/themisdb-yaml-config/SKILL.md)
- [Time series window analysis skill](../../config/agent_skills/timeseries-window-analysis/SKILL.md)
- [Asset impact analysis skill](../../config/agent_skills/asset-impact-analysis/SKILL.md)
- [Trace correlation skill](../../config/agent_skills/trace-correlation/SKILL.md)
- [Runtime layout](../../docs/packaging/runtime-layout.md)
- [Runtime layout definition](../../cmake/packaging/RuntimeLayout.cmake)
- [Runtime install rules](../../cmake/CMakeLists.txt)
- [ZIP staging](../../cmake/packaging/CreateZipPackage.cmake)
- [Registry implementation](../../src/agent_skills/skill_registry.cpp)
- [Focused tests](../../tests/llm/test_skill_registry.cpp)
