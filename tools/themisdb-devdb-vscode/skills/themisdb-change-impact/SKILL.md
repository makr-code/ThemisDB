---
name: themisdb-change-impact
description: Assess one selected PR's likely source, test, and documentation impact from DevDB snapshots plus current repository evidence.
metadata:
  Author: "ThemisDB Team"
  Created: "2026-12-21"
  Last Updated: "2026-12-21"
  Status: "preview"
  AI_Used: "true"
  AI_Models: "unknown"
  AI_Contributor: "GitHub Copilot"
  Human_Review: "false"
  Human_Author: "unknown"
---

# ThemisDB change impact

Exact model backend not verifiable from final document text alone.

Use this skill for one explicitly selected PR number. It estimates affected
surfaces; it does not claim defect severity or complete dependency analysis.

1. Load `themisdb-traceability`, then call `themis_trace_pr` for the selected
   PR and paginate file/commit snapshots within the response limits.
2. Use `themis_analyze_pr_path_scope` only as a mechanical count of literal
   `src/`, `tests/`, and `docs` paths. Counts alone are not proof of missing
   tests, missing docs, correctness or freshness.
3. Inspect the currently checked-out files, tests and documentation named by
   the stored snapshot. Use repository symbol/reference tools for actual
   callers, overrides and dependencies; do not infer impact from paths alone.
   When an exact stored path is needed for historical snapshot content, use
   `themis_get_repo_file`; do not confuse it with the live checkout. Use
   `themis_graph_traverse` from `pr:<number>` only for bounded stored outgoing
   relationships and state the observed edge types.
4. Report the PR, stored head/base identities, snapshot completeness,
   affected modules, direct evidence and unverified boundaries. Verify
   suspected gaps against current source and, when separately authorized,
   current GitHub.
5. This skill never writes to DevDB, creates graph relationships or infers
   commit-to-file links that are not stored. It does not grant MCP, graph,
   vector or repository write permissions.
