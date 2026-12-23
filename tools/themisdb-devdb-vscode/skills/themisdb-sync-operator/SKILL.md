---
name: themisdb-sync-operator
description: Guide explicit, resumable ThemisDB DevDB synchronization without silently running setup, writes, or model operations.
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

# ThemisDB sync operator

Exact model backend not verifiable from final document text alone.

Use this skill when the user asks to update or recover the local DevDB.
Synchronization is an operator workflow, not a Copilot MCP capability.

1. Identify the exact operation and source:
   - **Sync GitHub Issue and PR Metadata** for the existing repository and
     durable `updated_at` watermark;
   - **Snapshot Selected Repository Files** for one trusted local root;
   - **Import Reviewed Chat Summary** only for a redacted, explicitly reviewed
     summary.
2. Direct the user to invoke the exact VS Code command and review its
   confirmation scope. Do not invoke setup, send a token, select a root,
   enable MCP, start a backend or claim the command ran unless execution is
   explicitly observed.
3. Preserve resumability: do not restart completed manifests, mix repositories
   or replace a database because a request is slow. A partial result remains
   partial; inspect the durable manifest and report confirmed versus unknown
   writes.
4. Require explicit evidence for completion: matching repository/origin,
   completed manifest, expected counts or scan identity, and health after
   restart when applicable. GitHub freshness, file provenance and chat review
   remain separate claims.
5. This skill never grants write permission, persists credentials, imports raw
   transcripts, lists `repo_files`, performs arbitrary queries, or enables
   graph/vector writes. Exact stored repository paths and bounded graph traversal
   are read-only tools only when already exposed by the enabled MCP server.
