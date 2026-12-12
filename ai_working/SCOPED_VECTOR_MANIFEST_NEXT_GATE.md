---
Author: "ThemisDB Contributors"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Scoped Vector Manifest Next Gate

## Scope

- Extend the existing scoped namespace manifest from identity/dimension/metric
  metadata to include a persisted entry count and a deterministic content digest.
- Keep vector data, manifest and generation sidecar in the same RocksDB write
  transaction for scoped direct and batch mutations.
- Validate entry count and digest against one snapshot during startup/rebuild.

## Acceptance Criteria

1. A new scoped namespace initializes with `entry_count=0` and an empty-namespace
   SHA-256 digest.
2. Direct add/update/delete, owned batch add/update/delete and remove batches
   update manifest count/digest atomically with the vector/generation records.
3. Missing, malformed or mismatched entry count/digest fails scoped startup and
   rebuild closed.
4. Existing descriptor-only databases remain rejected or receive no silent
   migration; this gate is not approval for legacy migration.
5. Existing unscoped behavior and unscoped manifests remain unchanged.

## Validation

- Focused `test_vector_write_validation.cpp` scoped generation/manifest cases.
- Windows Debug focused CTest for vector write validation.
- Wiki sync and documentation metadata checks.
