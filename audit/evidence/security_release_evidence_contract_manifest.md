---
Author: ThemisDB Team
Created: 2026-12-30
Last Updated: 2026-12-31
Status: active
Scope: audit-governance consumer qualification
Source Level: level2
SOT Domain: security
Canonical References: tests/audit/test_audit_security_findings.cpp; tests/audit/test_audit_wavec_integrity_export_focused.cpp; tests/audit/CMakeLists.txt; audit/AUDIT.md; audit/README.md
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Team
Related: DOC-WEEKLY-2026-W53
---

Exact model backend not verifiable from final document text alone.

# Security Release-Evidence Contract Manifest

## Retained source state

- Final focused validation builds: `F:\CopilotSessionBuilds\ThemisDB`
- The final-source focused evidence applies to the checked-out source and
  focused build tree represented by the retained commands and results below.
- The strict Wave-C fixtures are migrated. The bounded audit evidence consumer,
  including startup, purge, and API CSV hardening paths, is source-complete for
  this evidence scope.

## Contract retained

The audit consumer reports each retained record with:

- payload type: `plaintext` or `ciphertext`;
- qualification state: `verified`, `malformed`, `decryption_failed`,
  `signature_failed`, `chain_failed`, or `anchor_failed`;
- aggregate `verified` only when `failed == 0`.

Malformed retained records cannot be removed from qualification by filters.
Every signature, chain, decryption, and malformed failure is counted before
selection filters. Filtered payload selection therefore cannot change global
qualification status. CSV export includes the per-record payload and
qualification columns; the HTTP export carries qualification status and
counts in `X-Themis-Audit-Verification`,
`X-Themis-Audit-Verified-Count`, and `X-Themis-Audit-Failed-Count`.

## Build and registration evidence

The final focused builds were executed under
`F:\CopilotSessionBuilds\ThemisDB`; the exact build tree is retained as the
execution-evidence location rather than inferred as a repository build.

## Final focused execution evidence

- `AuditSecurityFindingsTests` passed and currently contains 15 GoogleTest
  cases. Coverage includes CSV injection, purge source binding, external anchor
  deletion, checkpoint tamper, and crash rollback.
- `AuditWaveCIntegrityExportFocusedTests` passed all 18 cases.
- The final security review reports no findings.
- The server full focused build remains unresolved because of 74 unrelated link
  symbols. Earlier retained **1/1 readiness evidence** is still historical
  evidence for its original revision/profile; it is not promoted as a final
  full-server result for the later source.

## Final-source load evidence

- `AuditWaveCIntegrityExportLoadTests` passed for 14,000 events in
  **2317.10 seconds** on the final checked-out source represented by this
  manifest.

## Exact acceptance boundary

The bounded audit evidence is source-complete, and the migrated strict
fixtures, 15-case findings suite, 18-case focused Wave-C suite, and clean final
security review are accepted within that bounded scope. These results do not
close the project release gate or establish full-server readiness.

## Evidence limits

- Human release review and sign-off: **open**.
- Server full focused link qualification: **open** because the final build
  reports 74 unrelated unresolved symbols.
- This manifest records the scoped query/export consumer contract and focused
  runtime tests. It does not promote unrelated roadmap items, establish release
  certification, or replace human governance sign-off.
