---
Author: "ThemisDB Team"
Created: "2026-12-13"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

# Excerpt Disclosure Lease Plan

## Scope

Implement a minimal revocation-safe disclosure lease seam for Excerpt read/materialization
operations. No feature switch, legacy fallback, mock route, or disabled-to-enabled shortcut.

## Acceptance criteria

- One central revalidation path is called before every disclosure materialization.
- A lease can remain held across async storage/write work and HTTP response completion.
- Revoked, expired, unavailable, cross-tenant and unauthorized leases fail closed.
- HTTP mapping is explicit: 401 authentication, 403 authorization/cross-tenant, 503
  unavailable/revalidation failure.
- Four Excerpt disclosure operations share the same lease and revalidation implementation.
- Focused tests cover success, revocation, expiry, cross-tenant fallback and async hold.
- Public API documentation and module docs are synchronized.

## Files

- `include/excerpt/disclosure_lease.h`
- `src/excerpt/disclosure_lease.cpp`
- `include/server/excerpt_disclosure_api_handler.h`
- `src/server/excerpt_disclosure_api_handler.cpp`
- `tests/excerpt/test_excerpt_disclosure_lease.cpp`
- `tests/server/test_excerpt_disclosure_api_handler.cpp` if HTTP harness permits it
- `src/excerpt/ROADMAP.md`, `src/excerpt/FUTURE_ENHANCEMENTS.md`, `src/excerpt/ARCHITECTURE.md`

## Verification

- Configure the existing Windows preset and build the focused Excerpt targets.
- Run focused CTest entries with `-j 1 --timeout 60`.
