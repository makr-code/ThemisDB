---
Author: "ThemisDB Team"
Created: "2026-12-15"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# WAL-U1 receiver batch atomicity plan

## Scope

- Tag entity-v1 outbox operations with primary transaction batch identity.
- Keep complete logical entity batches intact in one shipped HTTP request.
- Apply complete entity-v1 batches as one synchronous RocksDB
  data/index/marker/cursor transaction.
- Preserve the existing sequential path for unbatched entity and raw-key WAL
  entries.

## Acceptance criteria

- A two-operation primary batch carries the same non-empty `batch_id`, distinct
  zero-based indexes and the same operation count.
- WAL shipping never splits a logical group for entry-count or byte limits.
  A group that cannot fit stalls shipping without acknowledging a prefix.
- Receiver validation rejects missing, duplicate, partial or reordered members.
- Failure in a later entity operation leaves no first-operation data, secondary
  index, marker or receiver cursor from that request.
- Exact replay succeeds without duplicate mutations.
- Focused WAL tests and the server target build in the F: build tree only.

## Affected code

- `src/server/entity_api_handler.cpp`
- `src/transaction/transaction_manager.cpp`
- `include/sharding/wal_applier.h`, `src/sharding/wal_applier.cpp`
- `include/sharding/wal_shipper.h`, `src/sharding/wal_shipper.cpp`
- `src/sharding/wal_replica_apply.*`
- Focused WAL tests and transaction API/roadmap documentation.
