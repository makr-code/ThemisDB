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

# DevDB Chat Summary Ingest Plan

## Acceptance criteria

- One local VS Code chat export is explicitly selected by the user.
- Raw request/response text remains in memory during inspection and is never
  stored, logged, returned through MCP or sent to ThemisDB.
- Suggestions contain only explicit same-repository issue/PR URLs and must be
  reviewed.
- Reviewed ID, summary, timestamp and references are explicitly validated.
- The exact write contains only `id`, `summary`, `created_at`, and `refs`.
- Stable reviewed IDs use idempotent `chats:<sha256(reviewed_id)>` keys.
- Final write requires a separate redaction/evidence attestation.
- The read-only Copilot MCP remains unchanged and does not expose chats.
- Cloud chat discovery/session ingestion and automatic transcript collection are
  outside this change.

## Validation

- Export parsing, bounds, same-repository suggestion extraction and truncation.
- Summary/reference validation, stable keys and exact atomic write confirmation.
- Full VSIX tests, package file list, docs and wiki gates.
