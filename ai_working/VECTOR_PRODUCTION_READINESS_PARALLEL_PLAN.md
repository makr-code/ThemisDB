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

# Vector Production-Readiness Parallel Plan

## Workstreams

1. **A — Authoritative writers**
   - Inventory and bind every production vector writer to typed tenant/collection
     context and a scoped manager.
   - Acceptance: no production writer bypasses scoped publication; missing scope
     fails closed; source and vector publication outcomes are observable.

2. **B — Model, chunk and migration**
   - Persist embedding model ID, chunk profile, dimension and index schema in
     every managed generation.
   - Inventory legacy `vec:` records and stage a deterministic one-way cutover
     from authority or re-ingestion. Ambiguity fails closed.

3. **C — ANN generation and recovery**
   - Bind cache/HNSW/ANN state to generation and storage snapshot.
   - Acceptance: crash at every publication boundary, restart, rebuild,
     backup/restore and partial-publication behavior are tested without
     exposing incomplete generations.

4. **D — Transport, hybrid and cluster operations**
   - Verify TLS/mTLS, tenant-bound document resolution and listener cancellation.
   - Define collection-bounded filtered/dense hybrid behavior.
   - Measure release performance and add network/cluster fencing evidence.

## Dependency Order

1. Typed namespace and writer authority
2. Model/chunk/index manifest contract
3. Legacy inventory and staged cutover
4. Generation-bound ANN publication and recovery
5. Backup/restore and backup containment
6. Transport and document resolution
7. Filtered/dense hybrid and measured performance
8. Cluster fencing and multi-node cutover

No workstream is complete by source presence or unit-only evidence. Each
parallel result must include a focused runtime test matrix and current blockers.
