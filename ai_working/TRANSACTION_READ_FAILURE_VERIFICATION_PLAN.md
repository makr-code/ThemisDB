---
Author: "ThemisDB Team"
Created: "2026-12-29"
Last Updated: "2026-12-29"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Transaction Read-Failure Verification Plan

## Scope

Close the bounded execution gap in `src/transaction/ROADMAP.md`: checked
transaction reads must distinguish confirmed absence from inactive transaction,
backend failure, malformed entity data, and response-size/namespace violations.

Expected surfaces: `TransactionManager`, gRPC transaction readers, entity HTTP
handlers, excerpt/tenant entity services, batch consumers, and focused tests.

## Acceptance

1. Confirmed absence remains a successful empty optional.
2. Closed DB, backend read failure, corruption, invalid key/tenant, inactive
   transaction, and oversized output propagate exact typed errors.
3. No gRPC, HTTP, batch, excerpt, or tenant service consumer maps a read error
   to 404/empty success.
4. Real RocksDB and injected fault tests cover close/reopen and the affected
   consumer mappings.
5. No compatibility wrapper or success-shaped fallback is introduced.
6. Build exact affected targets on F: and run exact focused CTests.

## Out of scope

- New crash-recovery ownership, 24/72-hour soak, power-loss qualification,
  representative-hardware benchmarks, and unrelated mutation-path expansion.
