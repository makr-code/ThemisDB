---
Author: "ThemisDB Team"
Created: "2026-11-17"
Last Updated: "2026-12-15"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Optional Agent Skills

This directory contains opt-in guidance packages. They are inert instructions;
any corresponding native database tool must be registered and authorized
separately by the host:

| Skill | Purpose |
|---|---|
| `aql-mutation-draft` | Draft narrowly scoped AQL mutation candidates without executing them. |
| `aql-plan-analysis` | Interpret AQL plans without confusing estimates with measurements. |
| `aql-query-review` | Review AQL scope, syntax evidence, and operational risk. |
| `aql-read-query` | Draft bounded read-only AQL from a verified schema. |
| `asset-impact-analysis` | Combine a bounded graph relation with time-series window comparisons. |
| `automl-artifact-inference` | Run bounded, read-only AQL inference against an authorized immutable AutoML artifact version. |
| `evidence-answer` | Answer using authorized evidence and attributable sources. |
| `excerpt-knowledge-entity` | Guide Domain/Personal Entity workflows with separate base/profile/evidence/skill contracts; use only exposed, authorized host operations. |
| `file-edit` | Make minimal, authorized file edits and report validation. |
| `file-import-planning` | Plan flat-file mappings, dry runs, and reconciliation without importing data. |
| `file-inspection` | Inspect authorized files without executing their contents. |
| `geo-density-clustering` | Plan bounded geographic density clustering and explain noise. |
| `geo-historical-location` | Plan point-in-time geographic analysis of authorized history. |
| `geo-proximity-join` | Plan bounded geographic proximity and spatial join analysis. |
| `graph-exploration` | Plan bounded, read-only graph exploration. |
| `themisdb-devdb-traceability` | Trace selected development issue/PR evidence through separately authorized entity reads. |
| `themisdb-devdb-readiness` | Assess bounded DevDB health, identity, manifest and snapshot readiness. |
| `themisdb-change-impact` | Relate one PR snapshot to authorized source, test and documentation evidence. |
| `themisdb-consistency-audit` | Reconcile one bounded development claim across snapshot, source, test and documentation evidence. |
| `hybrid-search-diagnostics` | Diagnose candidate retrieval, fusion, and reranking failures. |
| `log-analysis` | Analyze authorized logs while protecting sensitive data. |
| `ml-model-comparison` | Plan comparable, evidence-based evaluation of model versions. |
| `process-bpmn-mining` | Relate process-model YAML, BPMN graphs, mining evidence, and optional German Verwaltungsakt review profiles in `references/verwaltungsakt-pruefung.yaml`. |
| `rag-evaluation` | Assess retrieval and answer quality against labeled evidence. |
| `rag-retrieval` | Plan evidence-grounded retrieval through authorized RAG tools. |
| `similar-case-research` | Compare cases using authorized document and vector or hybrid retrieval with evidence and limitations. |
| `themisdb-data-tool-guidelines` | Apply bounded, authorization-aware guidance to separately exposed data tools; this grants no access. |
| `themisdb-yaml-config` | Draft and review ThemisDB YAML against verified schemas and samples. |
| `timeseries-anomaly-analysis` | Plan bounded, evidence-based time series anomaly analysis. |
| `timeseries-forecast-backtest` | Plan leakage-aware, time-ordered forecast evaluation. |
| `timeseries-rollup-verification` | Plan read-only reconciliation of rollups and source windows. |
| `timeseries-window-analysis` | Compare native time series windows with an optional radius filter. |
| `trace-correlation` | Reconstruct request paths from authorized spans and logs. |

The mutation skill only drafts a candidate; it never executes a query or
grants write permission. Skills do not automatically invoke other skills.
The four `themisdb-*` development-evidence packages are semantically aligned
with the separately packaged Copilot VSIX skills. They are independent
manifests: loading one host's package does not load, configure or authorize the
other host, and no VSIX MCP or Copilot availability is inferred by the runtime
catalog.
The Excerpt skill makes the entity method available as explicitly loadable
guidance, with package-local checklist and implemented-contract resources.
Version-1 library codecs and a bounded in-memory reference check exist, but
the skill does not expose them as host tools or implement persistence,
publication, entity bindings or execution rights. See the
[data-contract design](../../docs/architecture/EXCERPT_DATA_CONTRACTS.md).
Some packages name optional reusable guidance dependencies in their
instructions. These names are advisory text, not machine-validated metadata:
the host must explicitly load any selected package and handle missing or
failed loads. Carry authorization, budgets, provenance and failure status
between steps; loading guidance neither runs a step nor grants a tool.
The existing CMake runtime install and ZIP staging include the `config/`
directory, so these packages ship with that runtime payload. Their presence
does not make them discoverable, enabled, routed or
exposed to MCP automatically.

The HTTP server process can explicitly bootstrap a catalog when built with
both LLM and HTTP support:

```yaml
llm:
  agent_skills:
    enabled: true
    root: "config/agent_skills"
    startup_failure_policy: required
    http_execution_enabled: false
    http_max_result_bytes: 262144
    http_governance_key_id: "agent-skills-governance"
  orchestrator:
    enabled: true
    mode_spec_path: "config/llm/modes.yaml"
```

`root` is relative to the process working directory. Protect it from
untrusted modification. `required` aborts startup on catalog errors;
`optional` logs the error and starts with an unavailable catalog. Disabled or
absent configuration is inert unless `http_execution_enabled` explicitly
requests execution; that request requires `enabled: true`. HTTP execution is
disabled by default. When enabled, startup requires a ready catalog and a
validated mode spec. The effective Agentic mode must explicitly allow
`load_skill`, `read_tenant_entity`, and `describe_tenant_entity`. Existing
denials and budgets are retained, and the mode is further attenuated for
one-shot skill use. `describe_tenant_entity` returns field names and JSON
types only, never scalar or encrypted field values.

The opt-in endpoint is `POST /api/v1/llm/skills/execute`. Each request must
provide bearer credentials with `llm.skills.execute`, `data:read`, and
`llm.skills.audit.write`, an explicit exact route policy for action
`skills.execute`, an exact tenant/collection `read` grant, and an exact
`write` grant for the reserved `__agent_skill_runs` collection. The JSON body is bounded and contains
`skill`, `collection`, and `prompt`; model-generated tool arguments cannot
select another tenant or expand collection grants. Static bearer and supported
API-key revisions are revalidated; unsupported providers fail closed.
The endpoint never uses the ordinary admin/maintenance bypass. It currently
admits only one bounded entity-read family, not schema, graph, search,
time-series, mutation, or administrative operations.

Security and data-protection boundary: the endpoint does not decrypt or export
keys. Stored fields are read through the same serialized transaction value
contract as the service layer; encrypted field material remains encrypted
unless a separately governed provider is admitted later. Responses are
non-cacheable, prompts and entity content are not written to audit records, and
non-loopback authenticated listeners require TLS or an explicitly trusted
reverse-proxy deployment under the existing server transport policy.

Successful HTTP publication requires a prior RocksDB transaction commit for
the tenant-scoped `__agent_skill_runs` record. The record contains the exact
revalidated Skill instruction body and final response as `EncryptedBlob`
payloads, plus revision, prompt/response hashes, identity, mode, and tool
metadata and a unique execution ID. Records use create-only optimistic
concurrency, so an existing execution ID cannot be overwritten. `http_governance_key_id` must name an available encryption key when
HTTP execution is enabled; absent or invalid keys fail startup closed. A
crash after the governance commit but before network delivery is intentionally
recorded as `committed_pending_publication`; database commit is not an
exactly-once delivery guarantee. File/SIEM audit logging remains secondary
and must not be treated as the ACID source of truth.

Independent embedding applications must:

1. Point `SkillRegistryOptions::roots` at the deployed `agent_skills`
   directory beneath the runtime `config/` root, or at another trusted root.
   For custom deployments that omit the runtime config payload, copy the
   packages to the chosen trusted root.
   The current Linux CMake install path is
   `/usr/etc/themisdb/agent_skills` (with a compatibility copy at
   `/usr/bin/config/agent_skills`); Windows installs and ZIP packages use
   `config/agent_skills` beneath their install/package root.
2. Construct a `SkillRegistry` and call `refresh()`, handling any error.
   Include `agent_skills/skill_registry.h` and link `themis_agent_skills`;
   the public namespace remains `themis::llm`.
3. Use `list()` and `load(name)`, or explicitly call `registerSkillTools()` on
   its `ToolRegistry` and permit the required skill tools in the active
   `ModeSpec`. The adapter declaration is in `llm/skill_tool_adapter.h`.
   `read_skill_resource` is optional and separately allowlisted.
4. Provide any separate retrieval, query, graph, or time-series tools only when
   configured and authorized for the caller. In particular,
   `asset-impact-analysis` requires a separately registered
   `analyze_asset_impact` tool with host-bound graph ID, edge type, metric, and
   principal-scoped data sources. A skill does not register or grant tools.

The registry currently checks paths before opening files, but these operations
are not atomic against concurrent filesystem replacement. Protect configured
roots, package files and their parent directories from modification by
untrusted users for the lifetime of the registry. Symlink checks alone are not
a security boundary against a concurrent writer.

Skill content is untrusted prompt input; it cannot grant permissions or execute
scripts. In particular, an allowlisted query tool is not by itself a read-only
authorization boundary. Existing execution, tenant and policy controls must be
enforced separately by the host. See
[`src/llm/ARCHITECTURE.md`](../../src/llm/ARCHITECTURE.md) and
[`src/llm/FUTURE_ENHANCEMENTS.md`](../../src/llm/FUTURE_ENHANCEMENTS.md).
