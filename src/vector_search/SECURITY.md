---
Author: "ThemisDB Team"
Created: "2026-10-21"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Security — Vector Search

## Scope and trust boundary

The vector-search runtime is implemented by the shared index subsystem. The
manager receives vectors and query parameters from its caller, performs
dimension and operation checks, and reports failures through its `Status`
contract. Authentication and authorization are not provided by this module;
the integrating service is responsible for access control.

## Source-supported controls

- Index initialization requires a non-empty namespace, positive dimension,
  and positive HNSW tuning values.
- Direct and manager-owned batch writes validate the `embedding` field and
  dimension and reject non-finite values. External batch/MVCC writes reject
  before mutation. Retained overload-level execution evidence remains open.
- KNN, filtered KNN, and radius searches reject dimension mismatch and
  non-finite query values.
- Optional index encryption controls and an audit-logger hook are exposed by
  `VectorIndexManager`.
- Save/load and configuration methods expose status failures for their
  documented error cases; selected but unavailable advanced backends and
  advanced-index load/init failures return errors rather than silently falling
  back. Shutdown save failures remain explicitly reported through `Status`.

These interfaces do not establish that encryption is enabled in a deployment,
that key management is configured securely, or that audit events are retained.
Those are deployment responsibilities and require separate evidence.

## Risks and required handling

- **Malformed or mismatched vectors:** check operation status and reject
  failed writes or searches. The runtime validates supported direct and
  manager-owned paths, but the caller must still check every returned `Status`.
  Keep caller-side schema checks for defense in depth.
- **Optional backend mismatch:** confirm build support and configuration before
  enabling advanced indexing.
- **Persisted index state:** validate save/load and recovery behavior for the
  selected deployment; do not treat an index file as trusted solely because it
  exists.
- **Sensitive data and keys:** do not place vector payloads, key material, or
  credentials in module documentation or logs. Follow the repository security
  policy for access to persisted data and encryption keys.

## Validation boundary

The in-process flat-index stress/soak fixtures do not validate production
encryption, authorization, persistence, or backend security behavior. A security
review and deployment-specific validation are required before making security
assurance claims. A CTest preset with tests disabled provides no security
validation evidence.

## References

- [`VectorIndexManager`](../../include/index/vector_index.h)
- [Production requirements](PRODUCTION_REQUIREMENTS.md)
- [Runbook](RUNBOOK.md)
