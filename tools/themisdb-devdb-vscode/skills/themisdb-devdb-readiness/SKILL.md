---
name: themisdb-devdb-readiness
description: Assess whether the configured local ThemisDB DevDB snapshot is reachable and suitable for a narrowly selected task.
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

# ThemisDB DevDB readiness

Exact model backend not verifiable from final document text alone.

Use this skill when the user asks whether DevDB is ready, synchronized or safe
for a selected traceability task. A successful health check is availability
evidence only.

1. Call `themis_health` to establish reachability and version. Treat compatibility
   or manifest failures as not-ready evidence, not as an empty database.
2. Use exact `themis_get_entity` calls for 1–8 known issue/PR/file/commit records
   needed by the task. Never infer full corpus counts or completeness from a
   successful sample.
3. Ask the user to run **Show Sanitized Setup State** when bootstrap evidence,
   origin identity, schema version, issue/PR counts or MCP phase is required.
   The command writes an allowlisted manifest to the extension output channel;
   do not claim it ran unless that output is supplied.
4. Report health, selected sample IDs, displayed setup phase, version,
   completeness evidence and failures separately. State explicitly that
   GitHub freshness is not established by readiness.
5. This skill does not grant setup, endpoint selection, database writes,
   imports, MCP enablement, authentication or backup privileges. Do not
   enable MCP, inspect secrets or bypass the extension with direct HTTP/AQL.
