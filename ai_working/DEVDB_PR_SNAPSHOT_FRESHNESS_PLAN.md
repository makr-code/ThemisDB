---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# DevDB Incremental PR Snapshot Freshness

## Acceptance criteria

- Incrementally changed PRs refresh file and commit-SHA snapshots.
- Each refresh verifies stable PR identity and expected counts before and after
  paginated reads.
- GitHub file/commit API limits become explicit incomplete snapshots.
- Failed or cancelled snapshot writes leave the sync resumable.
- The read-only Copilot MCP allowlist remains unchanged.

## Affected files

- VSIX incremental sync and DevDB client.
- Focused sync/client tests.
- VSIX operator docs, root roadmap and changelog.

## Validation

- Focused PR snapshot and client tests.
- Complete VSIX test/package pipeline.
- Documentation metadata and structure gates.
