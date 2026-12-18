---
Author: "ThemisDB Team"
Created: "2026-12-13"
Last Updated: "2026-12-13"
Status: "in_progress"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Scoped Vector Generation Contract Enforcement

## Scope

Require every server-configured scoped vector collection to declare its model,
model hash, embedding dimension, chunk profile, chunk hash, index schema and
actual built-in ANN backend. Keep direct legacy `initScoped()` callers
compatible; do not implement ANN snapshots or migration in this change.

## Acceptance

- Server startup rejects missing, partial, dimension-mismatched or backend-
  mismatched scoped contracts before creating namespace metadata.
- Valid contracts are passed to `VectorIndexManager` and persisted/reopen-
  checked; the real process E2E seed uses the identical contract.
- JSON schema, API docs and focused startup/process tests describe the required
  contract and its limits.
