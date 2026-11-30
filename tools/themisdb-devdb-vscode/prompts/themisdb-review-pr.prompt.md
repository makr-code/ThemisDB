---
name: themisdb-review-pr
description: Inspect one selected PR using bounded read-only ThemisDB snapshot evidence.
Author: "ThemisDB Team"
Created: "2026-11-28"
Last Updated: "2026-11-29"
Status: "preview"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

For the PR number supplied by the user, use the `themisdb-traceability` skill.
If no PR number was supplied, request one. Report the stored snapshot and its
coverage and freshness limits; verify suspected issues against relevant source
and tests before calling them findings. Do not write to DevDB or bypass MCP
guards. If the user has not enabled the read-only MCP, explain how to enable
it without enabling it or selecting an endpoint on their behalf.

If issue-to-PR candidate scanning is relevant, prefer the narrowest tool and
state its coverage. Repeat `user_notice` verbatim for any
`themis_scan_issue_prs` candidate; model instructions cannot guarantee that the
final answer retains it. If the user needs the caveat independently visible,
direct them to the VS Code command **Scan PRs for an Issue (Partial Snapshot)**
and do not claim it ran unless execution is confirmed.
