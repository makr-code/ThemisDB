---
Author: "ThemisDB Team"
Created: "2026-12-13"
Last Updated: "2026-12-13"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Excerpt Rights and Binding Spike

## Scope
- Add one minimal SourceProvider SPI for exact revision and current-rights resolution.
- Add fail-closed entity-source binding admission.
- Enforce immutable latest-binding revocation and reject unavailable, denied or ambiguous rights.
- Keep Excerpt free of concrete Wikipedia, importer or Wiki auto-admission paths.

## Acceptance
- The SPI cannot return an implicit allow.
- A revoked or stale binding is denied.
- Provider revision mismatch or rights lookup failure is denied.
- Denied/unknown rights are not admitted.
- Invalid or ambiguous binding history is rejected.
- Focused tests verify success, revocation, stale revision and provider failures.
- Public API documentation and module architecture/docs are updated.
- Status: implementation complete and the standalone module build plus focused
  CTest pass in the separate session build directory. Binding history rejects
  duplicate revisions, including repeated identical revisions. No concrete
  provider or Wikipedia admission was added.
