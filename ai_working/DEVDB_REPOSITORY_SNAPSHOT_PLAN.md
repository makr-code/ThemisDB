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

> Exact model backend not verifiable from final document text alone.

# DevDB Repository Snapshot Plan

## Acceptance criteria

- A VS Code user explicitly selects a trusted local workspace/repository folder.
- Ingest never follows symlinks and excludes `.git`, dependencies, build/cache,
  binary, credential and private-key material.
- Only regular UTF-8 text files within configured count, per-file and total-byte
  budgets are admitted.
- Documents contain source root fingerprint, repository-relative path, BLAKE2/
  SHA-256 content digest, byte size, text content, and sanitized sync metadata.
- Stable path-digest keys make reruns idempotent; deleted files are represented
  as tombstones without preserving prior content.
- `devdb_repo_sync:v1` checkpoints completed batches and the exact source root.
- A repository change must produce a separate explicit root selection; paths do
  not silently move between snapshots.
- The published read-only MCP does not expose `repo_files` until a separate
  bounded retrieval contract is reviewed.
- Cancellation, scanning failure, secret detection and oversized input fail
  without silently publishing a complete-looking manifest.

## Validation

- Unit tests for path confinement, symlinks, binary/secret/size rejection,
  deterministic ids, deletion tombstones, checkpoint resume and root mismatch.
- Full VSIX TypeScript suite and package file-list validation.
- Documentation and wiki gates.
