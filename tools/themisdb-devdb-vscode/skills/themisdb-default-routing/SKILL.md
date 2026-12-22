---
name: themisdb-default-routing
description: Route explicit developer-traceability and change-history questions to the already-enabled local ThemisDB DevDB.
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

# ThemisDB default routing

Exact model backend not verifiable from final document text alone.

Use this skill for explicit issue, PR, stored commit, changed-file, traceability,
change-impact or consistency questions in a workspace configured for the
ThemisDB DevDB.

1. Start with `themis_health` when DevDB availability or endpoint identity is
   uncertain. If the MCP tools are unavailable, report that the user must
   separately enable the **Unauthenticated Read-Only MCP**; never enable MCP,
   choose an endpoint, store a token or invoke setup on the user's behalf.
2. Prefer DevDB evidence for the stored-snapshot portion of the request:
   `themis_get_entity` or `themis_get_entities` for exact selected records,
   `themis_trace_pr` for one PR, `themis_trace_issue` for 1–20 caller-selected
   PRs, and `themis_suggest_issue_prs` only for bounded candidates. For
   graph relationships, use `themis_graph_traverse` with depth at most four.
   For one exact stored repository path, use `themis_get_repo_file`; inspect
   `content_omitted` and `content_bytes` for large verified snapshots. For
   bounded collection counts or numeric-ID pages, use `themis_read_query`;
   arbitrary AQL remains unavailable.
3. Then verify current source, tests and documentation in the repository.
   Use live GitHub only when the question requires present GitHub state and the
   user authorizes that separate source. Keep those evidence layers distinct.
4. Use `themis_scan_issue_prs` only when its partial, unordered page semantics
   exactly match the request, and preserve `user_notice` verbatim.
5. This routing does not grant tools, permissions or consent. It does not make
   DevDB the answer to unrelated requests, and it never permits AQL, HTTP,
   graph, vector or write bypasses. `themis_hybrid_readiness` reports
   capability and index identity only; it never executes hybrid or vector
   search.

The corresponding ThemisDB runtime agent-skill catalog is a separate host:
matching intent or names do not prove that either host loaded the other package.
