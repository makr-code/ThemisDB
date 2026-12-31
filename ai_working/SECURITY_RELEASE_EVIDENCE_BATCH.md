---
Author: "ThemisDB Team"
Created: "2026-12-30"
Last Updated: "2026-12-30"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Security Release-Evidence Batch

## Streams

1. Make `PKIKeyProvider` use one documented RocksDB-local authority contract,
   persist and restore the active DEK version, and remove the unused external
   PKI-client implication from the provider path.
2. Make server startup aggregate durable audit/provider readiness before HTTP
   readiness and retain one authoritative provider/logger owner.
3. Tighten release evidence only after exact focused tests pass; do not promote
   registration, syntax, or zero-test CTest success into completion evidence.

## Invariants

- No `MockKeyProvider`, compatibility overload, no-op signer, or production
  fallback.
- Old persisted DEKs remain readable after rotation and restart.
- Missing/corrupt active-version state fails explicitly.
- Audit/provider initialization failure blocks required startup readiness.
- Tests are real RocksDB/provider/HTTP tests, not stub-only execution.

## Validation

Run exact focused security, audit, server, and documentation targets on an
isolated F: tree. Retain command, target, profile, source state, and output
evidence before any roadmap closure.
