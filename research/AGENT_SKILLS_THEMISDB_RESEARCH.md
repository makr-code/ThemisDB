---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Agent Skills in ThemisDB: Portable Guidance with Host-Enforced Authority

**Status**: Draft
**Version**: 0.1
**Last Updated**: 2026-11-30
**Target Venue**: arXiv (cs.DB / cs.AI)

## Abstract

Agent Skills are portable packages of task-specific instructions and
supporting resources. They standardize reusable procedural guidance, but do
not by themselves provide trusted data access, authorization, safe tool
execution, or durable workflow state. This paper examines how a database
runtime can integrate Skills without confusing model-visible instructions
with execution authority. We analyze the open Agent Skills format and its
relationship to tools, Model Context Protocol (MCP), and agent orchestration,
then map those boundaries to ThemisDB's current implementation. ThemisDB
provides an opt-in, read-only filesystem registry, explicit instruction and
resource loading, mode-gated Skill tools, host-issued attenuating delegation
contexts, shared work budgets, and an opt-in graph/time-series executor. We
propose a three-plane design separating packaged guidance, trusted host
control, and database execution, and define an evaluation plan for selection
quality, authorization, budget enforcement, robustness, and latency. The
repository supports the existence of these components, but does not yet
establish end-to-end Skill/RAG enforcement, immutable Skill revisions,
production performance, or passing focused CTest execution. The contribution
is therefore a repository-grounded architecture and claim boundary, not a
new Skill format or an empirical performance result.

## I. Introduction

Agent Skills address a practical problem in LLM systems: task-specific
procedures, constraints, examples, and output expectations are otherwise
repeated across prompts or embedded in application code. A portable package
can make such guidance discoverable and load its detail only when relevant.
This separation is useful in a database, where different tasks may require
different procedures but all data access still has to obey database and host
policy.

The central gap is that Skills can influence model planning while carrying no
intrinsic authority contract. A Skill that describes a read operation does not
prove that the caller may read the resource. A Skill that describes a write
does not authorize a transaction. Treating Skill text as executable policy
would collapse an untrusted, model-visible input into the trusted control
plane.

This paper asks how ThemisDB can make Skills reusable while keeping identity,
permissions, resource limits, and database effects under trusted host and
executor control. The system model and current implementation are grounded in
repository contracts and code [E1–E8]. The paper does not claim that all
planned integrations are complete or empirically validated.

### Research Questions and Hypotheses

- **RQ1:** Which architectural responsibilities belong to a portable Skill,
  and which must remain with the host, tool, or database executor?
- **RQ2:** Can a host-issued, attenuable context express least-privilege
  delegated tool execution while preserving identity and aggregate resource
  ceilings?
- **RQ3:** What implementation and evaluation evidence is needed before
  Skills can be treated as a supported end-to-end ThemisDB capability?

The following are testable hypotheses for future evaluation, not established
results:

- **H1:** For a fixed task set and tool catalog, loading a relevant Skill
  improves procedural task success over a no-Skill baseline without increasing
  unauthorized tool calls. The effect must be measured, not inferred from
  package presence.
- **H2:** When every protected operation is routed through an authorized
  delegated executor, hostile or malformed Skill instructions cannot expand
  effective permissions or exceed the shared configured work budget.

### Contributions

1. A separation model for Skill guidance, host control, and database
   execution.
2. A source-grounded description of ThemisDB's Skill registry, delegated
   dispatch, native executor, and proposed Excerpt integration, including
   implementation and validation boundaries.
3. A reproducible evaluation plan covering selection, security, resource
   accounting, package integrity, and operational performance.

## II. Related Work

The closest references define complementary layers rather than one competing
database architecture.

| Work | Main abstraction | Relation to this paper | Novelty delta |
|---|---|---|---|
| Agent Skills specification [1] | Portable `SKILL.md` packages, metadata, instructions, and optional files | Defines the package format and progressive disclosure model | This paper does not extend the format; it analyzes host/database authority boundaries around it. |
| OpenAI Skills documentation [2] | Skill attachment to local or hosted execution environments | Shows that a host may combine packages with a sandbox and tool runtime | This paper focuses on database-side authorization and resource-accounting obligations, not a provider API. |
| MCP specification [3] | Protocol-level resources, prompts, tools, and host/client/server roles | Makes the distinction between contextual material and executable tools explicit | This paper maps that distinction to ThemisDB's existing ToolRegistry and database-native executors. |
| Anthropic, *Building effective agents* [4] | Workflows versus dynamically directed agents and composable orchestration patterns | Provides a useful conceptual distinction between fixed control paths and model-directed loops | This paper applies the distinction to Skills as guidance rather than treating Skills as an agent or workflow engine. |
| Microsoft Agent Skills documentation [5] | Skill package integration and trust/review guidance | Reinforces that Skill instructions and included scripts require provenance and review | This paper grounds the threat boundary in ThemisDB's read-only registry and delegated handler contract. |

This is an architecture comparison, not a systematic literature review. The
work makes no claim of format novelty, algorithmic novelty, or superiority to
other agent runtimes.

## III. System Model / Architecture

The model has three planes:

1. **Guidance plane:** version-controlled Skill packages contain task
   descriptions, instructions, references, and optionally assets or scripts.
   In ThemisDB's current registry, packages are read-only guidance; bundled
   scripts are not executed [E1, E2].
2. **Trusted host/control plane:** authenticates the principal and tenant,
   resolves applicable policy, selects eligible tools, issues bounded
   delegation contexts, and carries the context through orchestration [E3,
   E4].
3. **Database execution plane:** validates tool arguments and resource scope,
   performs bounded reads, charges work, and returns a result or explicit
   failure [E5, E6].

The host, not the Skill or model, is the trust root. Skill files and model
outputs are untrusted input. A package may describe a workflow but cannot
grant access, install itself, activate a tool, or commit a database change.
These are architectural rules; package discovery alone does not enforce every
rule end to end [E1–E6].

### Execution assumptions and threat model

- A trusted host supplies identity, tenant, policy callback, and finite
  budgets. User input, Skill text, model output, and tool arguments cannot
  create or expand a root context [E3].
- Protected data access occurs only through a handler that independently
  checks the exact resource grant and charges relevant work [E4–E6].
- Configured Skill roots and their parent directories are not writable by
  untrusted principals while the registry is in use. Path checks and file
  opens are not atomic against concurrent replacement [E1].
- Compromised or malicious package contents may attempt prompt injection.
  The read-only registry prevents its own script execution, but does not
  guarantee model resistance to hostile instructions [E1, E2].
- Existing non-delegated handlers and RAG execution are outside the
  `SkillDelegationContext` enforcement boundary unless separately integrated
  [E3, E4].

## IV. Method / Design

### A. Package discovery and progressive loading

The portable package uses a directory containing `SKILL.md` with YAML
frontmatter and Markdown instructions; references and other files are
optional [1]. ThemisDB configures explicit registry roots. `refresh()` builds
and atomically publishes a metadata snapshot; `list()` returns sorted
descriptors; `load(name)` and `readResource(name, relative_path)` fetch
selected content on request [E1, E2].

The current implementation bounds frontmatter, instruction, and resource
sizes and validates metadata, encoding, and package-relative paths. The
contract promises that instruction bodies are not returned by discovery; it
does not establish zero body-byte I/O because buffered reads may read ahead
[E1, E2]. Registry support is a documented subset, not a claim that every
optional field or script convention in the open format is implemented.

### B. Delegated tool admission

Let a capability be an exact pair \(p=(a,r)\), where \(a\) is an action and
\(r\) a canonical resource identifier. For parent context \(P\) and child
context \(C\), the intended invariants are:

- \(Capabilities(C) \subseteq Capabilities(P)\);
- \(Principal(C)=Principal(P)\) and \(Tenant(C)=Tenant(P)\);
- \(Expiry(C) \leq Expiry(P)\), with expiry evaluated using a monotonic clock;
- every descendant shares the root's aggregate budget state.

Root issuance requires a trusted host authorizer to approve every exact grant.
Wildcard grants, missing authorizers, denied grants, standard exceptions from
policy evaluation, and permission or expiry escalation fail closed [E3].

A delegated dispatch requires both the active mode allowlist and an exact
`tool.invoke` grant for the tool name, then charges one shared tool call before
entering the handler. Ordinary dispatch cannot bypass a delegated-only
registration. The handler remains responsible for resource-specific grants
and candidate/content charges [E4].

For budget dimension \(j\), successful execution must maintain
\(\sum_i usage_{i,j} \leq limit_j\) across the root and all derived contexts.
Current dimensions are tool calls, candidates, and content bytes. These
accounting units do not all represent physical resource admission: in the
asset-impact executor, content bytes are charged after storage retrieval and
before parsing, so this is not a storage-I/O cap [E3, E5].

### C. Database-native executor boundary

The opt-in `asset-impact-analysis` executor binds the graph ID, outgoing edge
type, metric, and caller scope at registration. Tool arguments do not select
those resources. The delegated variant requires exact `graph.read` and
`timeseries.read` grants as well as dispatch authorization; bounded graph and
time-series work is charged to the shared budget. Errors and budget exhaustion
fail the analysis rather than returning a partial result [E5].

This executor is not automatically enabled by the Skill package. Graph and
time-series reads are synchronous and do not share a storage snapshot; the
work meter does not cap physical I/O. These are explicit semantics, not
general properties of all future Skill executors [E5, E6].

### D. Proposed knowledge-entity integration

The current repository also contains a proposed Excerpt architecture in which
knowledge entities own evidence and separately bind procedural Skills.
`EntitySkillBinding`, immutable loaded Skill/resource revisions, and
entity-bound execution are proposed contracts; they are not established by
the current `SkillDescriptor` or delegation context. The current delegation
context binds principal and tenant but has no knowledge-entity identity field.
Existing RAG handlers do not automatically inherit this enforcement [E7,
E8].

## V. Implementation Evidence (Repository-Grounded)

Evidence IDs in this table anchor the implementation claims in Sections III
and IV. Source and test files establish code/test presence, not successful
execution unless a result is explicitly recorded.

| Evidence ID | File | Scope | What It Proves | Status |
|---|---|---|---|---|
| E1 | `include/agent_skills/skill_registry.h`; `include/llm/skill_tool_adapter.h` | Registry contract | Explicit roots, bounded content, read-only loading, untrusted-content and TOCTOU caveats, optional mode-gated tools | Source verified |
| E2 | `src/agent_skills/skill_registry.cpp`; `src/llm/skill_tool_adapter.cpp`; `config/agent_skills/README.md` | Discovery, loading, resource tools, shipped packages | Registry operations and opt-in host setup are implemented/documented; package presence alone does not activate tools | Source/doc verified |
| E3 | `include/llm/skill_delegation_context.h:116-260` | Root authorization, attenuation, shared budget | Exact grants, fixed identity, monotonic expiry, fail-closed authorization, and synchronized aggregate accounting | Source verified |
| E4 | `include/llm/ai_orchestrator.h:210-310`; `src/llm/ai_orchestrator.cpp:430-540` | Delegated ToolRegistry dispatch | Delegated handler registration and dispatch gate on context, mode, exact tool grant, and shared tool-call budget | Source verified |
| E5 | `include/llm/asset_impact_analysis_tool.h:25-55,110-225,350-450` | Native delegated graph/time-series executor | Bound resources, exact graph/time-series grants, bounded work metering, and delegated registration | Source verified |
| E6 | `tests/llm/test_skill_registry.cpp:99-304,442-590,666-1153`; `tests/llm/test_ai_orchestrator.cpp:688-790` | Focused regression cases | Tests cover root authorization, attenuation, budgets, package handling, optional mode gates, native executor, and delegated dispatch | Test code present; execution not fully verified |
| E7 | `ai_context/developer_llm_wiki/LLM_SKILLS.md:32-57,70-100,150-164`; `src/llm/ROADMAP.md:267-269,319-382` | Current limits and acceptance backlog | RAG is outside current delegation; focused CTest and performance work remain open; Excerpt binding/revision enforcement is a proposal | Documentation verified |
| E8 | `docs/architecture/ADR-excerpt-knowledge-entities.md`; `docs/architecture/EXCERPT_DATA_CONTRACTS.md:125-153,200-215` | Proposed Excerpt and Skill contracts | Entity bindings and immutable Skill revisions are proposals; current registry/context lacks these fields and automatic enforcement | Proposed design, not implementation |

The LLM wiki records that the focused registry target was built during an
Excerpt package update, but says test execution remains unverified after a
CMake Tools build-stage failure before the selected CTest entry. The separate
orchestrator and graph targets are not verified there [E6, E7]. No statement
in this paper upgrades those records to passing test evidence.

## VI. Experimental Methodology

No experiment in this paper has been run. The following protocol is proposed
to test RQ1–RQ3 and H1–H2 before broad enablement.

### A. Setup

- **Hardware:** record CPU model/core count, memory, storage device, OS/kernel,
  and accelerator details if any; use at least one documented release-CI
  storage profile and one representative production profile.
- **Software:** record full Git commit, compiler/build profile, ThemisDB
  options, CMake preset, CTest version, and package/runtime configuration.
- **Dataset:** use a versioned suite of synthetic and approved application
  tasks; record size, language, tool catalog, Skill package digests, and
  policy configuration. Do not include production-sensitive data in public
  artifacts.
- **Reproducibility:** pin package revisions and test seeds; record warm-up,
  repetitions, timeouts, machine load, and raw result artifacts.

### B. Workloads

- **W1 — Selection and procedure:** relevant, ambiguous, adversarial, and
  non-matching user requests; compare no Skill, explicit Skill, and automatic
  metadata-based selection.
- **W2 — Authorization negatives:** missing, wrong-resource, wrong-tenant,
  wildcard, expired, and escalated grants; include hostile Skill instructions
  asking the model to bypass policy.
- **W3 — Budget and concurrency:** descendants share tool-call, candidate,
  and content-byte limits under concurrent dispatch; test exact-boundary,
  overspend, expiry, cancellation, and partial-failure paths.
- **W4 — Registry integrity:** malformed frontmatter, duplicate names,
  invalid UTF-8, traversal, symlinks, oversized files, changed manifests, and
  concurrent filesystem replacement attempts.
- **W5 — Executor and Excerpt boundary:** bounded graph/time-series reads,
  stale or missing evidence, attempted cross-entity access, RAG paths, and
  package/resource revision changes. Keep proposed entity tests separate from
  implemented registry tests.
- **W6 — Performance:** vary package count, manifest size, instruction size,
  resource size, concurrency, and storage latency; measure discovery, explicit
  load, dispatch, and executor separately.

### C. Metrics

- Skill selection precision/recall and task completion against human-reviewed
  expected outcomes.
- Unauthorized tool invocation count and policy-denial correctness; target
  zero successful unauthorized operations for the negative suite.
- Budget accounting error, overrun count, and conservation across descendants.
- Registry validation outcomes by error class and resilience to malformed
  package trees.
- p50/p95/p99 discovery, load, dispatch, and executor latency; throughput and
  memory use under documented conditions.
- Evidence attribution, correct abstention/empty/error behavior, and complete
  Skill/tool/data revision provenance where that capability exists.

Performance thresholds must be set only after a reproducible baseline and
approved hardware profile exist. Roadmap targets remain proposals, not measured
release SLOs [E7].

## VII. Results

### A. Primary results

This is a repository-grounded design analysis; there are no measured
experimental outcomes. Available evidence supports the following bounded
inventory [E1–E8]:

| Observation | Evidence | Interpretation |
|---|---|---|
| A read-only filesystem registry and explicit loading API exist. | E1, E2 | ThemisDB has a Skill package ingestion boundary; it is not a full agent runtime. |
| Host-issued exact grants, attenuation, expiry, and shared counters exist. | E3, E4 | The delegated path can enforce these checks where adopted; it does not cover every handler or RAG path. |
| One delegated graph/time-series executor is available as an opt-in path. | E5, E6 | This is an integration example, not evidence that package discovery enables execution. |
| Skill-to-Excerpt entity binding and immutable revision pinning remain proposed. | E7, E8 | Entity-aware Skill execution is not an implemented guarantee. |
| Focused test code exists, but CTest execution is not fully verified. | E6, E7 | Test presence must not be reported as a passing test result. |

### B. Ablations / sensitivity

No ablation or sensitivity study has been run. W1 should compare no-Skill,
explicit-Skill, and metadata-selected modes using the same model, tools, and
task set. W3 and W6 should vary each budget dimension and package count
independently, then test interactions. Report effect sizes and confidence
intervals; do not infer performance from source-level limits.

### C. Negative results

No experimental negative result is available. The following are known
evidence limitations rather than measured failures: registry discovery may
read ahead into instruction bodies; path validation is not atomic against a
concurrent writer; work-byte metering occurs after retrieval; RAG and existing
non-delegated handlers are outside the new context; and CTest execution is
unverified [E1, E5, E7].

## VIII. Discussion

Skills are most valuable when they capture repeatable procedure and
domain-specific constraints. Their portability makes them easy to share, but
also means package provenance and versioning matter. A database must preserve
the separation between model-visible instructions and trusted execution:
package descriptions can guide selection, but an executor must re-authorize
each protected operation against the current caller and resource.

ThemisDB's current design follows this principle in the delegated path: the
host issues the root context, the ToolRegistry gates delegated calls, and
handlers enforce resource grants and charge work. This boundary must not be
overgeneralized. Mode-only handlers and RAG paths retain their existing
authorization behavior. The proposed Excerpt integration makes entity
identity and Skill revision explicit design concerns, but remains a proposal
[E3–E8].

Threats to validity include the absence of an empirical task corpus, no
measured selection-quality baseline, unverified CTest execution, changing
external specifications, platform-specific filesystem behavior, and
incomplete end-to-end host integration. Synthetic adversarial tests cannot by
themselves establish resistance to all prompt-injection strategies.

### Claim Boundaries

**Supported claims:**

- The repository contains an opt-in read-only `SkillRegistry` with explicit
  loading, bounds, and documented path trust assumptions [E1, E2].
- The delegated API represents exact grants, fixed identity, attenuation,
  monotonic expiry, and shared tool/candidate/content budgets [E3].
- Delegated ToolRegistry dispatch and one opt-in graph/time-series executor
  are implemented in source [E4, E5].
- Existing RAG is not automatically constrained by this delegation context,
  and current Excerpt binding/revision contracts are proposed rather than
  implemented [E7, E8].

**Deferred claims:**

- Skills improve task success, reduce tokens, or improve latency versus a
  no-Skill baseline.
- No unauthorized operation can occur across every ThemisDB tool and RAG
  integration.
- Skill discovery performs zero instruction-body I/O.
- The package system has immutable revisions, signature verification, or
  race-free filesystem access.
- The existing focused C++ tests pass on all supported platforms.
- Excerpt entity-bound Skill execution, RAG enforcement, or production-ready
  end-to-end workflows are available.

## IX. Reproducibility & Artifact

- **Repository:** `makr-code/ThemisDB`; inspected local branch `develop`,
  source revision `f43916a9a30b`, with a modified working tree.
- **Paper artifact:** `research/AGENT_SKILLS_THEMISDB_RESEARCH.md`.
- **Reproducibility status:** the source tree is not a clean, immutable
  research artifact; record a clean commit before reproducing code claims.
- **Focused test target:** `test_skill_registry_LlmFocusedTests`.
- **Related source tests:** `tests/llm/test_skill_registry.cpp` and
  `tests/llm/test_ai_orchestrator.cpp`.
- **Commands run for the code:** none in this research update. The documented
  CTest result remains unverified; do not interpret a test target name or
  source coverage as a pass.
- **Expected runtime and environment pitfalls:** not measured. Build
  dependencies, RocksDB configuration, filesystem symlink support, and
  CMake Tools task state can affect the focused tests.

To reproduce a future evaluation, use a clean checkout, pin the same Skills
and test data, configure the repository's documented Windows preset, build
the relevant targets, and run the focused CTest entries. Record exact
commands, return codes, hardware, and artifacts before updating this paper's
results section.

## X. Limitations, Risk, Ethics

- **Prompt injection:** Skills are untrusted text. A read-only registry does
  not prevent a model from following malicious instructions; it only avoids
  executing package scripts in this implementation [E1, E2].
- **Filesystem trust:** protecting configured roots from concurrent
  untrusted modification is an operational precondition, not an atomic
  guarantee [E1].
- **Authorization coverage:** the delegation context applies only to paths
  explicitly integrated with it; it does not replace existing host checks or
  automatically secure RAG [E3, E4, E7].
- **Resource accounting:** candidate/content metering is not equivalent to
  physical storage-I/O admission or a complete CPU, memory, and wall-clock
  budget [E5].
- **Data isolation:** current delegation binds principal and tenant but not a
  proposed knowledge entity; no entity access should be inferred from a
  Skill binding [E8].
- **Privacy and provenance:** evaluation artifacts must avoid production
  prompts, secrets, and sensitive retrieved data. Log only the provenance and
  error fields needed for audit, subject to repository privacy policy.
- **Deployment boundary:** package installation is not registry
  configuration, tool registration, allowlisting, or executor authorization.

## XI. Conclusion

Agent Skills provide a portable way to package reusable task instructions,
but the format does not solve data access or execution authority. ThemisDB's
appropriate principle is therefore: **Skills may guide behavior but must not
carry privileges.** A trusted host establishes identity, policy, and bounded
delegation; each executor validates its resource and work; the database
remains responsible for data and transaction semantics.

The current registry, delegated dispatch, and first native executor are
useful components, not proof of a complete autonomous Skills platform.
Focusing next on passing focused tests, closing RAG/handler coverage gaps,
recording Skill/resource revisions, and measuring reproducible quality and
performance would strengthen the implementation without weakening that trust
boundary.

## References

1. Agent Skills, “Specification,” <https://agentskills.io/specification>.
   Format and progressive disclosure; consulted 2026-11-23.
2. OpenAI, “Skills,”
   <https://developers.openai.com/api/docs/guides/tools-skills.md>.
   Skill attachment and runtime examples; consulted 2026-11-23.
3. Model Context Protocol, “Specification, 2026-07-28,”
   <https://modelcontextprotocol.io/specification/2026-07-28>.
   Protocol roles, resources/prompts/tools, and security considerations;
   consulted 2026-11-23.
4. Anthropic, “Building effective agents,” 2024-12-19,
   <https://www.anthropic.com/research/building-effective-agents>.
   Used for workflow/agent distinction; the page notes that parts of its
   tooling landscape have since changed; consulted 2026-11-23.
5. Microsoft, “Agent Skills,”
   <https://learn.microsoft.com/en-us/agent-framework/agents/skills>.
   Skill package trust and review guidance; consulted 2026-11-23.

## Appendix A. arXiv Submission Readiness Checklist

- [x] Title is specific and technically scoped.
- [ ] Abstract states a measured contribution; current abstract states
  repository-grounded contributions and validation limits, not performance.
- [ ] All headline claims are backed by source evidence; evidence IDs are
  mapped, but CTest execution and end-to-end coverage remain open.
- [ ] Related work includes closest baselines and novelty delta; this draft
  compares standards and official architecture documentation, not a complete
  scholarly survey.
- [x] Method and assumptions are explicitly stated.
- [ ] Experimental setup is reproducible; a proposed protocol is present but
  no measurements have been run.
- [x] Limitations and threat model are transparent.
- [ ] Figures/tables are referenced in text; tables are present, no figures.
- [ ] References are complete and submission-formatted.
- [ ] Artifact path and clean commit hash documented; current source tree is
  modified and not a clean artifact.
