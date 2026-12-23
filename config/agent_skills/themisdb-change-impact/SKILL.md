---
name: themisdb-change-impact
description: Assess one selected development PR's source, test, and documentation impact using separately authorized evidence tools.
metadata:
  AI_Used: true
  AI_Models: "unknown"
  AI_Contributor: "GitHub Copilot"
  Human_Review: false
  Human_Author: "unknown"
---

> AI provenance: Exact model backend not verifiable from this document alone.

# Analyze development change impact

Use this skill for one selected PR. It guides evidence use but does not expose
a repository, entity, graph or file tool.

1. Establish the PR, revision identity and authorized data scope. If no
   host-bound read capability exists, return a plan and stop.
2. Read the smallest available PR and file/commit snapshot subset. Keep stored
   path lists and SHA identities separate from current repository state.
3. Compare named paths with authorized source, test and documentation evidence.
   Verify callers and overrides with actual code evidence; path counts are not
   proof of missing tests or documentation.
4. Report affected surfaces, evidence, limitations and revision boundaries.
   Do not infer graph edges, commit-to-file mappings, defects or completeness.

The similarly named VSIX skill uses its eight bounded Copilot MCP tools; this
runtime package must independently rely on tools registered for the host.
