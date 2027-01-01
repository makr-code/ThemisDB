---
Author: "ThemisDB Contributors"
Created: "2026-10-30"
Last Updated: "2026-12-31"
Status: "review"
Source Level: "level1"
SOT Domain: "module-behavior"
Canonical References: "src/governance sources and include/governance headers; tests/governance/CMakeLists.txt; tests/audit/CMakeLists.txt; benchmarks/governance/CMakeLists.txt; audit/evidence/security_release_evidence_contract_manifest.md; root ROADMAP.md"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Related: "Issues #7349, #7422; DOC-WEEKLY-2026-W53"
---

Exact model backend not verifiable from final document text alone.

# Governance Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Last Updated: 2026-12-01 | v2.5.0/v3.0.0 evidence plan, Issues #7422 and #7520 -->
<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Exact model backend not verifiable from final document text alone.
-->

## Current Status

**Maturity: implemented capability base; release validation is incomplete.** The
module contains policy evaluation and lifecycle, compliance rules/reporting,
masking, lineage/model governance, audit utilities, and OPA integration. This is
a source-based maturity assessment, not a production-readiness or compliance
certification claim.

Evidence and limits:

- `src/governance/policy_engine.cpp`, `policy_manager*.cpp`, and
  `include/governance/policy_engine.h` provide policy evaluation and lifecycle
  surfaces. `OpaAdapter` supports REST and an injected WASM evaluator; there is
  no built-in WASM runtime. REST/WASM failure now returns a strict deny rather
  than authorizing through a different native policy. Explicit WASM mode still
  requires a working injected evaluator and never switches evaluator
  ([trust assumptions](TRUST.md)).
- Compliance, data protection, and model-governance implementations include
  `compliance_framework.cpp`, `data_masker.cpp`, `data_lineage.cpp`, and
  `model_governance.cpp`. These separate APIs are not an automatic enforcement
  pipeline; their callers must consume and enforce the decisions.
- Focused test sources cover OPA failure handling, policy simulation, lineage
  backpressure, compliance time windows, audit integrity, and lifecycle
  behavior. `tests/governance/CMakeLists.txt` registers the audit-evidence and
  versioning/approval suites; registration alone is not test-pass or release
  evidence. Separately, final focused builds on
  `F:\CopilotSessionBuilds\ThemisDB` passed all 15
  `AuditSecurityFindingsTests` cases, including CSV injection, purge source
  binding, external anchor deletion, checkpoint tamper, and crash rollback.
  `AuditWaveCIntegrityExportFocusedTests` passed all 18 cases and the final
  security review reports no findings; see
  [the evidence contract manifest](../../audit/evidence/security_release_evidence_contract_manifest.md).
  Strict Wave-C fixtures are migrated and bounded audit evidence is
  source-complete. On the final checked-out source,
  `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
  2317.10 seconds on `F:\CopilotSessionBuilds\ThemisDB`. The bounded focused
  evidence is complete, and the final security review reports no findings.
  Human release sign-off remains open; this is not certification or Wave C
  closure.
- The policy-latency benchmark target is optional
  (`THEMIS_BUILD_BENCHMARKS=ON`). YAML-backed cases now skip on load failure,
  preventing a heuristic fallback from being reported as configured-policy
  evidence. No current benchmark result or hardware baseline is asserted
  ([performance expectations](PERFORMANCE_EXPECTATIONS.md),
  [benchmark notes](../../benchmarks/governance/README.md)).
- Lineage and operational-audit surfaces have bounded in-process data; this does
  not establish durable retention. Compliance reports summarize supplied
  controls and evidence, not independent certification.
- Root [`../../ROADMAP.md`](../../ROADMAP.md) remains authoritative for
  project-wide release readiness and Wave C. This module roadmap cannot close
  those gates.

## In Progress / Planned Features

Priorities are proposed for release planning; release dates and milestone
assignments require maintainer confirmation.

- [ ] **P1: Establish policy-provider ownership at server boundaries**
  (Target: v3.0.0, proposed). `HttpServer` constructs
  `themis::PolicyEngine`, whereas `LLMApiHandler` accepts the distinct
  `themis::governance::PolicyEngine`; declarations and setters do not establish
  live injection. Inventory intended callers and decisions, define
  authorization and unavailable-policy behavior per HTTP/MCP/RPC/wire
  capability without silently unifying distinct policies, and test actual
  host wiring, denials, fallback and disabled-auth behavior. Coordinate with
  the [server plan](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

### Governance data contract follow-ups

These refine Waves 1, 3 and 6; the
[source-observed chains](ARCHITECTURE.md#source-observed-runtime-data-contracts)
distinguish present behavior from the proposed changes below. Targets remain
proposed and compatibility-sensitive changes require maintainer approval.

- [~] **GOV-DATA-01 — Coherent policy publication and identity** (P1;
  Target: v2.5.0, Wave 1). Owner: governance policy lifecycle;
  [`policy_manager.cpp`](policy_manager.cpp),
  [`policy_manager.h`](../../include/governance/policy_manager.h),
  [`policy_engine.cpp`](policy_engine.cpp), their callers and focused tests.
  Invariant: management/reporting and evaluation must identify the same
  published rule generation; a failed load must not silently publish a partial
  replacement. Stage direct YAML/JSON import before replacement; define a
  single explicit publication path for edits, rollback and reload, preserving
  immutable reader lifetime. Identify a generation by its full canonical
  effective content, not only rule IDs; return the generation with decisions
  and masking policy from one snapshot. Input: complete rules/profiles/masking
  configuration and explicit publish request; output: success plus generation,
  or structured failure and unchanged prior generation. Test malformed later
  rules, duplicate IDs, same-ID changed effects, sequential edits after reload,
  concurrent readers/edit/reloads and rollback, decision/mask generation match,
  persisted reload/restart and failure between publication steps. Define
  compatibility for current management callers before changing public results.
  Direct YAML/JSON rule imports now stage the complete candidate and preserve
  the prior map on parse, ID, or duplicate failure; generation identity and
  evaluation/masking snapshot unification remains open. Published manager
  generation tags now include canonical rule content; they are diagnostic, not
  integrity digests.

- [ ] **GOV-DATA-02 — Defined decision and classification precedence** (P1;
  Target: v3.0.0, Wave 6). Owner: governance policy evaluation and tenant
  inheritance; [`policy_manager.cpp`](policy_manager.cpp),
  [`cross_tenant_policy_inheritance.cpp`](cross_tenant_policy_inheritance.cpp),
  [`policy_coordinator.cpp`](policy_coordinator.cpp), their headers, report
  consumers and tests. Invariant: the same classification has one declared
  ordering and role/default outcomes are distinguishable from matched permits.
  Specify a validated classification order, unknown-value and no-match
  semantics, role mismatch, retention/redaction defaults, duplicate and equal
  priority conflicts, and parent/child aggregation before implementation.
  Input: tenant hierarchy, resource, action, roles and pinned generations;
  output: effective effects, matched tenant/rule/version and explicit decision
  reason. Test classification pairs including `geheim`/`vs-nfd`, all-role
  mismatch, missing tenant manager, overlapping rules, retention above/below
  default, equal priorities, concurrent parent/child changes and restart;
  compare reports to the same committed generation. Retain descriptive versus
  enforced distinction and document any approved semantic migration.

- [ ] **GOV-DATA-03 — Field-accurate masking at an owned consumer** (P1;
  Target: v2.5.0, Wave 3). Owner: governance masking plus the selected data
  consumer; [`data_masker.cpp`](data_masker.cpp),
  [`data_masker.h`](../../include/governance/data_masker.h),
  [`policy_engine.cpp`](policy_engine.cpp) and that consumer's tests.
  Invariant: an explicitly governed field is transformed or the operation
  reports a policy/type failure, rather than describing masking as applied.
  Select one real response/export boundary with its owner; define inputs
  `(tenant, resource, field path, JSON type, pinned policy generation)` and
  output transformed JSON plus explicit per-operation success/failure, without
  introducing a global wrapper. Decide duplicate rule, arrays, nested
  same-name fields, unsupported scalar and tokenization failure semantics.
  Test enabled/disabled rules, string/numeric/null/object/array values, short
  truncation, duplicate/path collisions, unavailable secret, reload during
  transformation and consumer-visible output; restart with the same configured
  generation and distinguish no matching field from failed transformation.
  Measure traversal/copy cost on a documented workload before any optimization.

- [ ] **GOV-DATA-04 — Correlated lineage outcomes and bounded traversal** (P1;
  Target: v2.5.0, Wave 3; durable evidence remains Wave 4). Owner:
  governance model/lineage and participating consumer;
  [`model_governance.cpp`](model_governance.cpp),
  [`data_lineage.cpp`](data_lineage.cpp),
  [`data_lineage.h`](../../include/governance/data_lineage.h) and tests.
  Invariant: a decision must not claim another event's ID or conflate a
  pre-operation permission record with completed export/training. Return the
  ID assigned to the exact append together with local-record and audit-forward
  outcomes; have the owning consumer explicitly record completion/failure
  under the same operation identity where supported. Input: job/dataset,
  operation identity, policy generation and event; output: exact correlation
  and explicit inserted/forwarded/partial status. Test concurrent same-job
  appends, empty ID, eviction, audit exception/open circuit, rejected insert,
  operation failure after permit and restart/ID reuse. Make graph traversal
  cycle-safe, interruptible and explicit about incomplete results, using
  caller-owned work bounds rather than an arbitrary global cap; test cycles,
  cancellation and large fan-out. Do not claim durability until Wave 4's
  selected sink and restart evidence exist.

### v2.5.0 — compatibility-preserving hardening

1. **P0 — close executable contract gaps (Wave 1):** build and run the registered
   audit-evidence and versioning/approval suites; retain the explicit strict
   outcomes across native, REST-OPA, and injected-WASM evaluation and validate
   conflict/failure cases.
2. **P1 — make performance evidence trustworthy (Wave 2):** fail or clearly mark
   benchmark cases when configuration loading fails; record reproducible build,
   policy, workload, hardware, and percentile results for policy and audit paths.
3. **P1 — verify enforcement and resilience at caller boundaries (Wave 3):**
   exercise masking, export/query permission, subject-rights, lineage limits,
   audit failure/backpressure, and policy rollback through representative
   integrations.

### v3.0.0 — explicit architecture and contract evolution

1. **P1 — durable evidence and lifecycle contracts (Wave 4):** specify and
   validate persistence, retention, recovery, and signing-key lifecycle through
   approved storage/key-management boundaries; in-memory state alone is not
   durable evidence.
2. **P1 — real local OPA WASM evaluation (Wave 5, blocked on approval):** select
   and approve a runtime/dependency, then implement compiled-bundle evaluation
   with strict failure behavior. Until approved and integrated, explicit WASM
   mode remains strict-deny when its evaluator is unavailable.
3. **P2 — versioned policy and AI-governance contracts (Wave 6):** define
   tenant-isolation and model lifecycle/evidence contracts, migration behavior,
   and compatibility policy before any v3 breaking API or policy-semantics
   change.

## Research and Gap Analysis

The research informs evaluation methods and design constraints; it does not
prove that this module meets a regulatory framework or benchmark target.

| Research / technical finding | Current code evidence | Gap and roadmap response |
|---|---|---|
| OPA's policy-performance guidance recommends policy profiling, workload-aware measurements, and suitable data structures for latency-sensitive decisions. | `bench_governance_policy_latency.cpp` has policy and permission cases and skips YAML-labelled cases when configuration loading fails; no current result is recorded. | Wave 2 records a reproducible baseline and applies regression gates only to verified configured runs. |
| NIST SP 800-92 treats log management as an organizational lifecycle involving infrastructure, processes, and operational handling, rather than merely generating log records. | `AuditBatchWriter` exposes bounded buffering, checkpoints, and backpressure; lineage/audit APIs may retain in-process data. Persistent sink, retention, and key lifecycle are not established by these declarations. | Wave 3 verifies integration/failure handling; Wave 4 specifies and validates durable evidence and lifecycle boundaries. |
| NIST AI RMF 1.0 organizes AI risk management around Govern, Map, Measure, and Manage, with governance cross-cutting and documented risk treatment. | `model_governance.cpp` and `AI_ML_IMPACT_ASSESSMENT.md` implement related controls, but the code inventory does not establish a complete, traceable AI lifecycle workflow. | Wave 6 maps lifecycle evidence and tenant boundaries to explicit contracts and tests. |

### State-of-the-art references

- Open Policy Agent, [Policy Performance](https://www.openpolicyagent.org/docs/policy-performance):
  profiling, policy structure, and performance measurement guidance.
- NIST, [SP 800-92: Guide to Computer Security Log Management](https://csrc.nist.gov/pubs/sp/800/92/final):
  log-management infrastructure and process guidance.
- NIST, [AI Risk Management Framework 1.0 — AI RMF Core](https://airc.nist.gov/airmf-resources/airmf/5-sec-core/):
  Govern, Map, Measure, Manage functions and documented risk management.

## Implementation Phases

Estimates are planning ranges in person-weeks, not commitments or measured
delivery durations. Waves may be resequenced only after dependency and release
scope review.

### Phase 1 — Design / API contract (Wave 1, v2.5.0; 1–2 person-weeks)

- **Goal:** define decision, conflict, fallback, error, and evidence contracts
  before implementation changes.
- **Tasks:** create a behavior matrix for native/REST/WASM, including absent,
  denied, malformed, timed-out, and unavailable evaluators; mark caller
  enforcement boundaries; build and run the two newly registered test targets.
- **Dependencies:** current module interfaces, `tests/governance/CMakeLists.txt`,
  and maintainer agreement on the intended external-policy semantics.
- **Risk / trade-off:** resolving linkage may expose wider core dependency
  coupling; avoid hiding it by treating omitted tests as passed.
- **Success metric / validation:** every evaluation state has a specified
  structured outcome and an assigned test; both registered suites build and run
  in the supported profile.

### Phase 2 — Core implementation (Wave 1, v2.5.0; 2–3 person-weeks)

- **Goal:** deliver the smallest compatibility-preserving fixes needed to meet
  the Phase 1 contract.
- **Tasks:** align diagnostics/metrics across fallback and denial paths; finish
  only the test/build wiring needed to run audit-evidence and
  versioning/approval coverage; do not enable unapproved evaluator or persistence
  implementations.
- **Dependencies:** Phase 1 contract and a buildable focused target.
- **Risk / trade-off:** strict-deny behavior changes can affect callers that
  relied on implicit native fallback; retain explicit migration notes and
  caller-level degraded-operation handling.
- **Success metric / validation:** all contract-matrix cases return the expected
  structured result; unavailable or failed selected evaluators never grant an
  allow decision.

### Phase 3 — Error handling and edge cases (Wave 3, v2.5.0; 2–4 person-weeks)

- **Goal:** verify that policy and data-governance controls hold at integration
  boundaries under failure and pressure.
- **Tasks:** add focused tests for caller-side enforcement, masking and export
  restrictions, lineage capacity/eviction, audit sink failure/backpressure,
  partial subject-rights operations, and rollback failure reporting.
- **Dependencies:** Phases 1–2 and availability of representative callers/test
  fixtures; identify the owning module when a caller is outside governance.
- **Risk / trade-off:** module-only tests cannot prove enforcement by every
  downstream caller; scope claims to tested integrations.
- **Success metric / validation:** all identified high-risk failure cases have
  assertions on structured outcomes and no fail-open behavior; focused suites
  pass in the supported build profile.

### Phase 4 — Tests and reproducible benchmark baseline (Wave 2, v2.5.0;
2–3 person-weeks)

- **Goal:** make performance and reliability comparisons repeatable and
  workload-valid.
- **Tasks:** require successful YAML load for YAML-labelled cases; identify
  effective policy and benchmark outcome; record binary, case/filter, build,
  policy, hardware, p50/p95/p99, and baseline; validate audit benchmark
  counters and result checks before treating its source-commented gates as
  release criteria.
- **Dependencies:** Phase 1 case definitions and a representative runner.
- **Risk / trade-off:** stricter setup checks may reveal missing configuration
  or unstable results; do not replace unavailable hardware data with synthetic
  estimates.
- **Success metric / validation:** 100% of mapped cases report the intended
  configuration and outcome; a same-host baseline is available. The existing
  source-commented policy p99 target (<0.5 ms) and 10% regression ceiling remain
  provisional until measured and approved for a named release profile.

### Phase 5 — Performance and security hardening (Waves 3–5, v2.5.0/v3.0.0;
3–8 person-weeks per release scope)

- **Goal:** close measured hot-path and evidence-durability risks without
  weakening fail-closed behavior.
- **Tasks:** apply only baseline-supported optimizations; for v3, design durable
  audit/lineage integration and evaluate an approved WASM runtime against a
  threat model, policy corpus, and resource limits.
- **Dependencies:** Phases 1–4; Wave 4 requires approved storage/key-management
  contracts, and Wave 5 requires maintainer approval of runtime and dependency.
- **Risk / trade-off:** durable sinks and WASM add operational/dependency costs;
  no persistence or evaluator may be implied by an in-memory helper or bundle
  path.
- **Success metric / validation:** no >10% regression from the approved same-host
  baseline; prove recovery/retention guarantees against the selected sink.
  WASM enablement additionally requires allow/deny parity for the approved
  corpus and fail-closed tests for missing, invalid, and failed evaluation.

### Phase 6 — Documentation and acceptance (Waves 1–6; 1–2 person-weeks)

- **Goal:** publish accurate operational and migration contracts and complete
  human acceptance for the planned release scope.
- **Tasks:** update API/runbook/trust and migration documentation where behavior
  changes; publish benchmark manifests and test evidence; map residual risks to
  root release gates without claiming to close them.
- **Dependencies:** implementation and validation evidence for the selected
  release waves; maintainer decision on v2.5.0/v3.0.0 milestone dates.
- **Risk / trade-off:** documentation may overstate deployment guarantees if
  evidence or caller ownership is unclear; label unverified claims as open.
- **Success metric / validation:** every shipped roadmap item links to code,
  tests, and (where relevant) a measured benchmark; the module owner and release
  reviewer sign off the residual-risk list.

## Wave Plan and Release Gates

Each wave below has its goal, tasks, dependencies, risk, and measurable exit
criteria; the phases above give the corresponding validation and design
sequence.

### v2.5.0

| Wave | Goal and tasks | Dependencies | Primary risk / trade-off | Validation strategy | Measurable exit criteria |
|---|---|---|---|---|---|
| **Wave 1 — Contracts and runnable coverage** (P0; 3–5 person-weeks) | Enforce strict evaluator/failure contracts; build/run registered audit and versioning suites; implement only contract-required diagnostics or fixes. | Maintainer semantics review; focused build dependencies. | Registration may still expose unresolved dependency coupling. | Build and run the two focused targets plus table-driven native/REST/WASM success, deny, timeout, malformed, and unavailable-evaluator cases. | 100% of contract states have expected results and tests; both registered suites pass; zero allow on selected-evaluator failure. |
| **Wave 2 — Measured hot paths** (P1; 2–3 person-weeks) | Correct YAML setup verification; capture policy and audit benchmark baseline and environment manifest; gate regressions. | Wave 1, representative hardware/build, benchmark harness corrections. | Existing 0.5 ms and audit throughput/signing/recovery figures are source-level targets, not verified measurements. | Run every mapped case against a verified policy/configuration; confirm benchmark outcomes and report p50/p95/p99 on the same host/build as baseline. | Every mapped benchmark case records successful setup, outcome, and percentiles; approved same-host policy p99 target and ≤10% regression budget are met. |
| **Wave 3 — Integration and resilience** (P1; 2–4 person-weeks) | Test caller enforcement, masking/export, lineage bounds, audit pressure/failure, subject rights, and rollback. | Wave 1 contracts; participating caller modules and their fixtures. | Governance unit tests cannot establish universal downstream enforcement or durable retention. | Run focused caller integration tests and deterministic stress/fault cases for rejected, partial, capacity, and sink-failure outcomes. | 100% of identified critical integration/failure cases are covered and pass; no tested protected action is authorized after failed selected evaluation. |

### v3.0.0

| Wave | Goal and tasks | Dependencies | Primary risk / trade-off | Validation strategy | Measurable exit criteria |
|---|---|---|---|---|---|
| **Wave 4 — Durable evidence and lifecycle** (P1; 4–6 person-weeks) | Define storage adapter, retention/deletion, recovery, and signing-key lifecycle contracts; validate with an approved durable backend. | Storage and key-management owners approve interfaces and operational ownership. | Stronger retention improves evidence but raises privacy, cost, and deletion obligations. | Run crash/restart, retention/deletion, integrity-tamper, and key-rotation tests against the selected backend; review operational recovery evidence. | Crash/restart tests meet a maintainer-approved retention/recovery SLO; integrity verification and key-rotation tests pass; no durability claim relies only on process memory. |
| **Wave 5 — Local OPA WASM runtime** (P1; 4–8 person-weeks after approval) | Select runtime; evaluate compiled bundles; enforce resource/error limits; preserve explicit evaluator selection. | Maintainer approval of runtime/dependency, licensing/security review, bundle format and policy corpus. | Runtime footprint and policy feature compatibility may constrain deployment; no runtime is currently integrated. | Execute approved allow/deny and REST-comparison fixtures; inject missing, malformed, unsupported, timeout, and runtime-error cases; measure target-hardware latency and memory. | Approved allow/deny corpus has 100% expected parity; failure cases all fail closed; latency and memory budgets are set from recorded target-hardware results before enablement. |
| **Wave 6 — Versioned tenant and AI-governance contracts** (P2; 3–6 person-weeks) | Define tenant-isolation and AI model lifecycle evidence; version policy semantics and APIs; publish migration/deprecation path for any approved breaking change. | Waves 1, 3, and 4; caller and model-governance owners agree on boundaries. | Broader policy expressiveness can increase evaluation cost and migration burden. | Run cross-tenant positive/negative policy matrix, model lifecycle evidence tests, API compatibility checks, and migration fixtures. | Cross-tenant negative tests show zero unauthorized decisions in the defined corpus; every governed model lifecycle state has traceable evidence and tests; all breaking changes have migration guidance and version approval. |

## Risk and Trade-offs

- **Availability vs. policy equivalence:** selected REST evaluation failure
  now preserves safety through a strict deny and the
  `governance_opa_fallback_total` diagnostic. Operators must restore the
  intended evaluator before resuming sensitive traffic.
- **Fail-closed vs. operability:** strict deny when selected WASM evaluation is
  absent protects authorization, but is not a usable substitute for a real
  evaluator. Block production enablement until Wave 5 passes.
- **Evidence vs. privacy/retention:** durable audit improves investigation and
  compliance evidence but introduces retention, deletion, key-management, and
  sensitive-data risks. Wave 4 must define ownership and lifecycle before
  implementation.
- **Performance vs. measurement validity:** a fast fallback benchmark is not
  evidence of configured-policy performance. Validate configuration, outcome,
  workload, and hardware before using thresholds for release decisions.
- **Framework mapping vs. certification:** NIST/OPA references guide engineering
  practices; neither roadmap completion nor a generated report certifies legal
  or regulatory compliance.

## Production Readiness Checklist

- [x] Bounded audit release-evidence consumer readiness is source-complete:
  final focused execution passed 15 `AuditSecurityFindingsTests` cases and 18
  `AuditWaveCIntegrityExportFocusedTests` cases, and the final checked-out
  source `AuditWaveCIntegrityExportLoadTests` passed 1/1 for 14,000 events in
  2317.10 seconds; strict Wave-C fixtures are migrated and the final security
  review reports no findings (2026-12-31).
- [ ] All focused governance tests, including the audit-evidence and
  versioning/approval suites, build and pass in the supported release profile;
  the bounded consumer run does not close this aggregate gate.
- [ ] Policy, masking, export, OPA selection, and fallback integration evidence
  is reviewed by the owning callers.
- [ ] Benchmarks use verified configuration and publish reproducible environment
  and percentile data against an approved baseline.
- [ ] Audit/lineage durability, retention, and key lifecycle are stated
  accurately; no in-memory-only evidence is described as durable.
- [ ] Wave C security-production evidence is refreshed and accepted through the
  root roadmap. The bounded focused evidence is complete, including the final
  checked-out source 14,000-event load pass in 2317.10 seconds, but human
  release sign-off and root-roadmap acceptance remain open. Governance alone
  cannot close Wave C.
- [ ] Any v3 breaking API or policy-semantics change has an approved migration
  plan and release notes.
- [ ] Residual risks and human release sign-off are recorded.

## Known Issues & Limitations

- A failed selected OPA REST evaluation returns a strict deny. Availability is
  intentionally reduced until the configured evaluator is restored.
- Explicit WASM mode requires an injected evaluator; a bundle path alone is not
  evaluation, and missing/failed evaluation returns strict deny.
- The formerly quarantined focused tests are registered, but registration and
  source presence are not proof of passing execution in a release profile. The
  retained audit consumer run is bounded evidence only.
- YAML-backed policy benchmark cases reject/skip load failure; no current result,
  release baseline, or target-hardware measurement is asserted.
- Bounded in-process lineage/audit state does not establish durable evidence,
  retention, or crash recovery.
- Compliance and AI-impact reports are summaries of configured rules and input
  evidence, not independent legal findings or certification.
- Release dates, performance hardware/profile, OPA WASM dependency/runtime, and
  durable backend/key-management ownership remain open assumptions requiring
  maintainer decisions. Signer operational provisioning, cross-platform
  qualification, target-hardware baselines, long-duration evidence and release
  certification remain open.

## Breaking Changes

Issue #7520 changes v2.5 failure semantics: selected-evaluator unavailability,
unknown model classifications, no matching managed rule, invalid configuration,
and weakening header overrides no longer authorize through a permissive fallback.
Consumers that depended on those paths must update their operational fallback
to an explicit deny handling flow. v3.0.0 may further revise tenant-isolation or
public interfaces through Wave 6 migration work.

## Research and Source References

- [Governance architecture](ARCHITECTURE.md), [trust assumptions](TRUST.md),
  [performance expectations](PERFORMANCE_EXPECTATIONS.md), and
  [module test guide](MODULE_GUIDE.md).
- [Policy latency benchmark](../../benchmarks/governance/bench_governance_policy_latency.cpp),
  [audit benchmark](../../benchmarks/governance/bench_audit_export_high_volume.cpp),
  [governance tests](../../tests/governance/CMakeLists.txt), and
  [benchmark registration](../../benchmarks/governance/CMakeLists.txt).
- [Repository release readiness](../../ROADMAP.md) and
  [release strategy](../../RELEASE_STRATEGY.md).
- Research sources: [OPA policy performance](https://www.openpolicyagent.org/docs/policy-performance),
  [NIST SP 800-92](https://csrc.nist.gov/pubs/sp/800/92/final), and
  [NIST AI RMF Core](https://airc.nist.gov/airmf-resources/airmf/5-sec-core/).
