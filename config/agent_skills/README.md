---
Author: "ThemisDB Team"
Created: "2026-11-17"
Last Updated: "2026-12-12"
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
| `graph-exploration` | Plan bounded, read-only graph exploration. |
| `hybrid-search-diagnostics` | Diagnose candidate retrieval, fusion, and reranking failures. |
| `log-analysis` | Analyze authorized logs while protecting sensitive data. |
| `process-bpmn-mining` | Relate process-model YAML, BPMN graphs, mining evidence, and optional German Verwaltungsakt review profiles in `references/verwaltungsakt-pruefung.yaml`. |
| `rag-evaluation` | Assess retrieval and answer quality against labeled evidence. |
| `rag-retrieval` | Plan evidence-grounded retrieval through authorized RAG tools. |
| `similar-case-research` | Compare cases using authorized document and vector or hybrid retrieval with evidence and limitations. |
| `themisdb-yaml-config` | Draft and review ThemisDB YAML against verified schemas and samples. |
| `timeseries-window-analysis` | Compare native time series windows with an optional radius filter. |
| `trace-correlation` | Reconstruct request paths from authorized spans and logs. |

The mutation skill only drafts a candidate; it never executes a query or
grants write permission. Skills do not automatically invoke other skills.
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
exposed to MCP automatically. Production hosts can use
`bootstrapAgentSkillsHost()` from `llm/agent_skills_host_bootstrap.h` to apply
the explicit `llm.agent_skills` configuration:

```yaml
llm:
  agent_skills:
    enabled: false
    root: /usr/etc/themisdb/agent_skills
    use_platform_packaged_root: false
    startup_failure_policy: required
  orchestrator:
    enabled: false
    mode_spec_path: config/llm/themis_mode_pack.yaml
```

The default is disabled. When enabled, `root` is mandatory. The host performs
the initial refresh synchronously before reporting the catalog ready. `required`
blocks readiness on configuration or refresh failure; `optional` records an
unavailable catalog without blocking startup. `use_platform_packaged_root`
only opts into a platform-specific root supplied explicitly by the packaging
host; there is no automatic platform search or compatibility fallback. Later
refresh is an explicit serialized host call. No watcher or timer is created.
When `agent_skills.enabled` is true, set `orchestrator.enabled` to true and
provide a valid `mode_spec_path`, or pass `--mode-spec` explicitly.

With LLM support compiled in, `main_server` owns an
`AgentSkillsHostRuntime`. An enabled host must also configure
`llm.orchestrator.mode_spec_path` (or pass `--mode-spec`). Initial catalog
refresh and mode-pack loading/validation complete before listener readiness.
`required` failures abort this startup path; `optional` failures retain an
unavailable process-owned runtime without making it ready.

The host retains a base `AIOrchestrator` and `SkillSelectionIssuer`, but no
Agent Skills endpoint is registered in HTTP, custom MCP, or network MCP. The
current production transport does not yet provide one safe serving boundary
that supplies authenticated principal/tenant plus a host-owned selected
association.

A future trusted in-process serving component can call
`activateSelection(SkillSelectionRequest)`. This C++ boundary uses the retained
issuer to pin principal, tenant, root, name, mode and revisions. It then creates
another orchestrator from the validated mode pack, registers all three
read-only selected-skill tools, and publishes it only after complete
registration. `load_skill` takes no identity fields and
`read_skill_resource` accepts only a package-relative path. Principal, tenant,
package, root and revision cannot come from tool JSON.

Loading guidance performs only bounded registry reads. It cannot execute a
package, access a database, publish work, bridge MCP or invoke an effect tool.
No action/effect tool is added by the runtime; those require a separate
trusted, delegated authorization path.

For a future transport integration:

1. Point `SkillRegistryOptions::roots` at the deployed `agent_skills`
   directory beneath the runtime `config/` root, or at another trusted root.
   For custom deployments that omit the runtime config payload, copy the
   packages to the chosen trusted root.
   The current Linux CMake install path is
   `/usr/etc/themisdb/agent_skills`; Windows installs and ZIP packages use
   `config/agent_skills` beneath their install/package root. The process host
   uses only these canonical platform roots when
   `use_platform_packaged_root` is explicitly enabled; it does not search the
   Linux compatibility copy at `/usr/bin/config/agent_skills`.
2. Construct a `SkillRegistry` and call `refresh()`, handling any error.
   Include `agent_skills/skill_registry.h` and link `themis_agent_skills`;
   the public namespace remains `themis::llm`.
3. Use the process host's trusted C++ `activateSelection()` boundary. Do not
   register the generic unselected `registerSkillTools()` adapter on a
   network-exposed orchestrator because its caller-selected name creates a
   separate identity channel. The selected adapter lives in
   `llm/skill_tool_adapter.h` and accepts no package identity from tool JSON.
4. Provide any separate retrieval, query, graph, or time-series tools only when
   configured and authorized for the caller. In particular,
   `asset-impact-analysis` requires a separately registered
   `analyze_asset_impact` tool with host-bound graph ID, edge type, metric, and
   principal-scoped data sources. A skill does not register or grant tools.

Each selected file is read through the native handle returned by the
component-checked open: POSIX walks using `openat`/`O_NOFOLLOW`; Windows rejects
reparse points and verifies the opened handle's final path. Later pathname
replacement does not switch an already-open handle. This is not a lock against
concurrent content changes or an atomic revision across separate
manifest/resource calls. Configured roots remain trusted admission sources and
must not be writable by untrusted users.

Skill content is untrusted prompt input; it cannot grant permissions or execute
scripts. In particular, an allowlisted query tool is not by itself a read-only
authorization boundary. Existing execution, tenant and policy controls must be
enforced separately by the host. See
[`src/llm/ARCHITECTURE.md`](../../src/llm/ARCHITECTURE.md) and
[`src/llm/FUTURE_ENHANCEMENTS.md`](../../src/llm/FUTURE_ENHANCEMENTS.md).
