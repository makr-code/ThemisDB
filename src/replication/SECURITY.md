---
Author: ThemisDB Contributors
Created: 2026-05-31
Last Updated: 2026-12-19
Status: review
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot
Human_Review: false
Human_Author: ThemisDB Contributors
Source_Level: level1
SOT_Domain: security
Canonical_References:
  - ../../include/replication/replication_manager.h
  - ../../include/replication/async_wal_shipper.h
  - ../../include/replication/replication_slot.h
  - ../../include/replication/replication_api_contract.h
  - ../../src/replication/replication_manager.cpp
  - ../../include/sharding/mtls_client.h
  - ../../include/sharding/wal_shipper.h
  - ../../include/server/wal_grpc_service.h
  - ../../src/main_server.cpp
  - ../../src/server/wal_api_handler.cpp
  - ../../src/server/wal_grpc_service.cpp
  - ../../src/sharding/mtls_client.cpp
  - ../../src/sharding/wal_manager.cpp
  - ../../src/sharding/wal_shipper.cpp
  - ../../tests/wal/test_wal_http_transport.cpp
  - ../../SECURITY.md
Related_Issue: "#7373"
Related_Milestone: "DOC-WEEKLY-2026-W44"
---

Exact model backend not verifiable from final document text alone.

# Replication security boundaries

Report vulnerabilities through the project-level [SECURITY.md](../../SECURITY.md).
This page records security-relevant interfaces; it is not a security assessment or
attestation.

## Relevant surfaces

- `ReplicationConfig` declares `cert_path`, `key_path`, `ca_path`, and
  `require_mtls`. Their presence in a struct does not prove that every replication
  transport loads or enforces them.
- `AsyncWalShipper` delegates actual transport to an injected callback. The
  header has no default success handler, so an unhandled segment is dropped rather than
  counted as shipped. Transport authentication, encryption, peer identity,
  retries, and error policy are the handler/integration owner's responsibility.
- Manager APIs expose health, quorum, failover/promotion, and placement operations.
  Remote source handoff currently fails closed. Integration callers still require
  authorization and must not interpret membership or local leader state as a
  verified remote data-delivery boundary.
- The canonical WAL shipper treats mTLS as ready only after SSL context
  initialization succeeds with configured certificate, key and CA material.
  A replica then requires a successful protected capabilities response whose
  replica ID, source ID, positive source epoch and `entity-v1` representation
  match exactly. Production shipping requires a non-empty Authorization value
  and sends it on both capabilities and apply requests; the HTTP routes are
  also admin-protected.
- The WAL gRPC service is admitted only when both receiver identity and
  authorization are non-empty. `ApplyWalBatch` checks the authorization
  metadata exactly and rejects a `replica_id` mismatch with `PERMISSION_DENIED`.
  Direct `ReplicateData` entity mutation remains unavailable.
- Dedicated WAL admission checks recovery-record and byte capacity before I/O.
  Entity PUT/batch transport admission checks exact logical entry/byte limits
  before primary commit. These resource bounds do not turn a post-commit WAL
  failure into rollback: the API reports a locally committed, indeterminate
  outcome.
- `replication_api_contract.h` documents an error taxonomy and stream/CRDT contract.
  It does not alone demonstrate that all runtime paths enforce every listed contract.

## Threats to assess

| Area | Source-backed observation | Not established by these sources |
|---|---|---|
| Configuration and credentials | Canonical production shipping checks SSL-context initialization, complete mTLS paths, exact source/replica capability identity, a positive epoch, `entity-v1`, and protected authorization. | Credential rotation, all deployment-wide secret handling, and repository-wide protocol attestation. |
| State transitions | Manager exposes explicit role, promotion, failover, and quorum APIs. | Authentication/authorization of all callers or all deployment controls. |
| Queue and transport | Queue capacity and enqueue result are exposed; transport is injected. Canonical WAL HTTP/gRPC ingress applies exact identity and authorization checks. | End-to-end delivery guarantees across every domain, topology change, or retention gap. |
| Slots and streams | Slot progress and logical changes have public APIs. | Complete persistence, replay, and data-loss guarantees across all failure paths. |
| Contract claims | A contract header and focused tests exist. | Full conformance of every implementation and integration. |

## Follow-up

**TODO:** Security owners should verify transport implementations, authorization at
all call sites, secret handling, replay/integrity behavior, and fail-closed behavior
against deployed configurations. The bounded `entity-v1` profile is not a
security certification or repository-wide GA claim. Graph, vector and geo own
separate WAL protocols; 2PC, Raft, Paxos, metadata, snapshots and dynamic
membership remain unsupported or separate in this profile. No security tests or
runtime validation were run for this documentation task.
