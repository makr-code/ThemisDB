---
Author: "ThemisDB Contributors"
Created: "2026-09-09"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Related: "Issues #7349, #7520"
---

Exact model backend not verifiable from final document text alone.

# Governance Module Architecture

This module groups policy decisions and lifecycle management, compliance
evaluation/reporting, data-governance controls, and audit-oriented support
interfaces. The code does not, by itself, enforce every decision at downstream
operation boundaries; consuming callers must apply the returned result.

## Provider / consumer boundary

**Current:** [`themis::governance::PolicyEngine`](../../include/governance/policy_engine.h)
provides policy decisions; [`LLMApiHandler`](../server/llm_api_handler.cpp)
accepts a pointer to that engine and consults it when present, which does not
prove host wiring. `HttpServer` instead constructs the distinct
[`themis::PolicyEngine`](../../include/server/policy_engine.h); it does not
establish that the governance engine is injected. The governance engine
consumes configured policy input and optional evaluators; REST OPA failures
and explicit WASM mode have different behavior described below. The caller
owns enforcement and evaluator lifetimes; a decision record is not durable
audit evidence.
[`tests/governance`](../../tests/governance/) contains test sources.

**Target:** Plugin admission policy and per-operation authorization have
separate owners and explicit failure semantics; never infer a global
fail-closed guarantee from this module's presence. See [ROADMAP.md](ROADMAP.md)
and the [server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md).

## Runtime paths

```text
Policy YAML ──> PolicyEngine ──> native decision ─────────┐
                         └──> attached evaluator (OPA) ──┴─> PolicyDecision
                                                                    │
                                             consuming caller applies gates

PolicyManager / version history / approval / change manager
                         └──> lifecycle, review, rollback result surfaces

Compliance rules/mappings ──> validators and reporters ──> structured reports

DataMasker ──> transformed JSON (only when caller invokes it)
DataLineageTracker ──> bounded in-memory records ──> optional audit forwarding
OperationalAuditLogger ──> bounded event storage / export / correlation helpers
```

The diagram represents independent module surfaces, not an automatic pipeline.
In particular, calling `PolicyEngine::checkQueryPermission()` does not itself
mask a response or execute/cancel a query. OPA REST failure can produce
`std::nullopt`, after which `PolicyEngine` returns an explicit strict deny.
Explicit WASM mode uses only an injected evaluator and also returns strict deny
when unavailable, preventing evaluator substitution; see
[`TRUST.md`](TRUST.md).

## Component ownership

- **Policy engine:** `policy_engine.cpp` loads supported YAML sections, evaluates
  classification/route context, and returns a decision. Hot reload is exposed
  separately; see [`IMPLEMENTATION.md`](IMPLEMENTATION.md).
- **Policy lifecycle:** managers, version history, review/approval, conflict
  detection, and change-management types are separate interfaces. Their
  existence does not imply durable storage or atomicity across external systems.
- **Compliance:** framework mappings, rule/control evaluators, validation, and
  report generation produce software-level results from configured inputs.
  Reports are not independent certification or legal conclusions.
- **Data governance:** masking, lineage, subject-rights, cross-border transfer,
  tenant inheritance, and model-export checks have distinct APIs. The caller
  owns applying their outcomes.
- **Audit-related support:** `governance_audit_integrity.*`,
  `audit_batch_writer.*`, and `operational_audit.*` are separate implementations.
  Do not assume one shared persistent store or a durable end-to-end audit
  pipeline from their class names.

## Implementation file map

The following 35 translation units are grouped by their primary code area. A
filename grouping describes repository organization, not an automatic runtime
call graph.

| Area | Implementation files |
|---|---|
| Policy evaluation, lifecycle, and integration | `policy_engine.cpp`, `opa_adapter.cpp`, `policy_manager.cpp`, `policy_manager_versioned.cpp`, `policy_version_history.cpp`, `policy_approval_workflow.cpp`, `policy_change_manager.cpp`, `policy_conflict_detector.cpp`, `policy_coordinator.cpp`, `policy_file_watcher.cpp`, `policy_review.cpp`, `policy_template.cpp`, `policy_validation.cpp`, `policy_validator.cpp`, `review_scheduler.cpp` |
| Compliance rules, mapping, validation, and reports | `ccpa_rules.cpp`, `compliance_framework.cpp`, `compliance_mapping.cpp`, `compliance_reporter.cpp`, `compliance_reporting.cpp`, `compliance_validator.cpp`, `gdpr_subject_rights.cpp`, `hipaa_rules.cpp`, `iso27001_rules.cpp`, `pci_dss_rules.cpp`, `soc2_controls.cpp` |
| Data governance | `cross_border_transfer.cpp`, `cross_tenant_policy_inheritance.cpp`, `data_lineage.cpp`, `data_masker.cpp`, `model_governance.cpp` |
| Audit and diagnostics | `audit_batch_writer.cpp`, `governance_audit_integrity.cpp`, `governance_diagnostics.cpp`, `operational_audit.cpp` |

## Failure and storage boundaries

- `PolicyEngine::loadFromYAML`, `PolicyManager::reloadPolicies`, direct
  `PolicyManager::loadRules`, and `importRules` stage candidates before
  publication. Parse, semantic, duplicate-ID, and conversion failures retain
  the previously published state.
- Selected OPA REST failure returns strict deny through `PolicyEngine`. This is
  availability degradation, not native approval and not external-policy
  evaluation.
- Without an injected WASM evaluator, explicit WASM mode returns an enforced
  strict deny. Bundle-file presence does not produce an allow, and the adapter
  does not fall back to REST or native evaluation in this mode.
- `DataLineageTracker` and `OperationalAuditLogger` retain bounded in-process
  data; they are not documented here as durable stores.
- Compliance and audit result types depend on caller-provided evidence, keys,
  and storage/configuration. Durable retention, key lifecycle, and deployment
  controls must be verified outside these module declarations.

## Source-observed runtime data contracts

These are three separate compositions, not a RocksDB-wide governance pipeline.
Source inspection establishes possible calls and effects, not deployed wiring,
successful tests, or measured performance. The developer wiki is a historical
incremental snapshot, not proof of the current worktree.

### Rule management → evaluation → report

[`PolicyRule`](../../include/governance/policy_manager.h) identifies a rule by
string ID, resources/prefix patterns, actions, roles, classification string,
effects, priority, and per-rule version. There is no tenant in this rule key.
[`PolicyManager`](policy_manager.cpp) loads YAML or JSON into an in-memory
ID-keyed map; duplicate IDs reject the candidate. YAML does not load the
per-rule `version` fields that JSON reads. `saveRules` writes JSON rather than
RocksDB, and its result is not a storage transaction. `listRules` reads the
management map; [`ComplianceReporter::generatePolicySummary`](compliance_reporting.cpp)
counts that map's enabled flags and configured effects, not actual data actions.
[`PolicyManagerApiHandler`](../server/policy_manager_api_handler.cpp) accepts a
shared manager and returns rule/evaluation JSON; its declaration and methods
alone do not establish an HTTP host route.

`findApplicableRules` matches enabled rules on exact or trailing-star resource
prefix and exact or `*` action; empty resource/action lists match all. A role
mismatch removes a rule rather than yielding denial. Results are priority-sorted
but all matching effects aggregate: requirements/audit flags OR, export/cache
AND, minimum retention against the 365-day default, strictest recognized
redaction against `standard`, and **lexicographic** classification maximum.
No match now returns strict denial. Role mismatch therefore cannot silently
become permission, while a matched rule set retains the existing aggregation
semantics.
[`CrossTenantPolicyInheritance`](cross_tenant_policy_inheritance.cpp) snapshots
shared manager pointers for the ancestor chain and merges their decisions; it
uses a different explicit classification ranking, skips absent managers, and
does not pin one generation across managers. These are decision metadata, not
retention deletion, field transformation, or evidence that an action occurred.

`reloadPolicies` stages and validates, publishes an immutable shared snapshot,
then separately replaces the management map. Readers holding the old snapshot
remain alive, but concurrent reload/management operations can see or produce
different generations. After the first reload evaluation uses the snapshot,
while add/update/remove and reporting use the management map. Its version tag
hashes only sorted IDs, not effects or per-rule versions, and is not an
integrity digest. Direct load/import failures retain prior management state;
the generation is still not shared atomically with the evaluation snapshot.
See [GOV-DATA-01 and GOV-DATA-02](ROADMAP.md#governance-data-contract-follow-ups).

### Classification and masking policy → JSON helper

[`PolicyEngine::loadFromYAML`](policy_engine.cpp) stages classification
profiles, resource mappings, mode and `data_masking` rules and swaps them
under its mutex. A masking rule holds only a leaf field name, strategy,
truncate length and collection secret: no tenant, resource, path, scalar type,
or policy generation. Unknown strategy or invalid truncate/tokenize
configuration rejects the candidate. `checkQueryPermission`
evaluates first and copies the masking policy under a separate lock, so a reload
can mix decision and masking generations. The returned policy is descriptive
until a consumer applies it.

[`DataMasker`](data_masker.cpp) creates a copied JSON tree, indexes rules by
field name (first duplicate wins), and traverses objects and arrays; matching
**string** leaves are transformed at any nesting depth. Non-string scalars
pass through, as do all fields when disabled or without rules. REDACT emits
`[REDACTED]`; TRUNCATE preserves short values and otherwise a byte prefix;
HASH emits `sha_` plus SHA-256, TOKENIZE `tkn_` plus HMAC-SHA256, falling back
to unkeyed SHA-256 on missing secret/HMAC failure. The temporary rule index
borrows pointers only for the synchronous call. A scoped search found helper
calls in tests, not a production `maskFields`/`maskFieldsArray` caller. Thus
neither a redaction level nor the helper's existence proves a masked response
or write. See [GOV-DATA-03](ROADMAP.md#governance-data-contract-follow-ups).

### Model decision → optional export and lineage effects

[`ExportApiHandler`](../server/export_api_handler.cpp) owns a shared
`RocksDBWrapper`, scans it into `BaseEntity` values and passes the vector to
an exporter plugin; the shown scan stops after 100,000 accepted records, skips
decode/filter failures and has no cancellation/restart cursor in this path.
[`JSONLLLMExporter`](../exporters/jsonl_llm_exporter.cpp) calls
`enforceExportPolicy` before its own writer; this happens **after** the HTTP
handler's scan. Its request carries job ID, optional collection, user and
field selectors, with empty classification unless separately populated;
the helper is bypassed when its non-owning engine pointer is null.
[`HttpServer`](../server/http_server.cpp) documents that its distinct server
policy engine is not injected into this governance-engine slot. Other export
entrypoints and their propagation are tracked in the exporter/server plans;
this example is not evidence that every export is governed.

With an attached [`ModelGovernancePolicy`](model_governance.cpp), the engine
delegates to a shared pointer snapshot. The policy snapshots its restricted
collection set and optional shared audit/lineage pointers; it denies the two
named classifications or any restricted collection, otherwise permits. Field
selectors and purpose are recorded metadata, not per-field decisions or JSON
transforms. Without that policy, the engine's classification-only fallback
permits only the recognized `offen` and `vs-nfd` values and has no
restricted-collection or lineage decision.

On permit, the policy records a `MODEL_TRAINING` lineage event **before** the
consumer completes export/training, ignores `recordEvent`'s outcome, then reads
the last chronologically sorted event for the job ID as its correlation ID.
Concurrent same-job events or a failed insert can therefore select another
event; audit failure/circuit-open can coexist with a local insert. The lineage
tracker owns bounded in-process data; its event IDs are process-local sequences,
and optional audit forwarding is not proof of durable retention. Its upstream
walk has a depth bound; downstream traversal repeatedly scans the event index
and has no visited set/cancellation, so cyclic relationships can fail to
terminate. These are source-based costs/risks, not benchmark results. See
[GOV-DATA-04](ROADMAP.md#governance-data-contract-follow-ups).

The separate [`GdprSubjectRightsManager`](gdpr_subject_rights.cpp) snapshots
caller-registered shared targets, serializes erasure per subject, and returns
per-store results; zero targets currently reports fully erased. Portability
concatenates target bytes, suppresses target exceptions and may return/sign a
partial or empty-looking package. Scoped source search found no production
registration or call, only test fixtures: it is not evidence of a RocksDB
erasure/export implementation. Its source appears in test build lists, unlike
the cited core governance lists.

Build scope: [`cmake/CMakeLists.txt`](../../cmake/CMakeLists.txt) includes the
policy, masking, model and lineage sources in its core list;
[`cmake/ModularBuild.cmake`](../../cmake/ModularBuild.cmake) includes them in
the modular security source list under modular build configuration. Inclusion
is not proof of runtime construction, configured features or successful build.

## References

- [Module overview](README.md) · [Public API](API.md)
- [Implementation/configuration](IMPLEMENTATION.md) · [Trust boundaries](TRUST.md)
- [Public-header inventory](../../include/governance/README.md)
- [Test registration](../../tests/governance/CMakeLists.txt)
- [Benchmark registration](../../benchmarks/governance/CMakeLists.txt)
