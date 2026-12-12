---
Author: "ThemisDB Team"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Sharding — Developer LLM Wiki

## Phase A/I1 and bounded I2 implementation boundary

`ADR-sharding-peer-identity-genesis.md` was human-accepted on 2026-12-12.
That acceptance establishes architecture requirements, not production
activation. Phase A/I1 now integrates the pure ownership-record contract into
optional fail-closed Raft manager startup:

- strong C++ types for `data_shard_id`, `raft_group_id`, `node_id`,
  `raid_group_id`, database generation, local storage instance, trust-policy
  identity, and authorization identity;
- a versioned trust-policy and exactly one authorized-genesis or committed-
  configuration epoch;
- exactly one canonical root for database, database WAL, secondary indexes,
  Raft journal, Raft snapshots, and recovery staging;
- deterministic compact JSON, strict canonical decode, exact expected-binding
  comparison, and a canonical SHA-256 byte digest.
- manager validation of the resolved group, configured local node, durable
  journal path, and supported DB state-machine group/database generation
  before consumer resolution, Raft construction, snapshots, or genesis
  permission consumption.
- a concrete local RAII OS fence across all six existing roots, with native
  path/device/object identity, alias/nesting/reparse/symlink/hard-link
  rejection and process-level contention evidence;
- a mandatory injected `IRaftStorageOwnershipAuthority` proof in
  ownership-enabled manager mode, exactly binding the canonical record and
  inspected local fence and failing closed on absence, exception, denial,
  stale/invalid binding, or changed fence.

Canonical references:

- `include/sharding/raft_storage_ownership.h`
- `src/sharding/raft_storage_ownership.cpp`
- `tests/sharding/test_peer_identity_config.cpp`
- `src/sharding/API.md`
- `src/sharding/ARCHITECTURE.md`
- `src/sharding/ROADMAP.md`

## Fail-closed behavior

Missing/unknown fields, duplicate JSON keys or root roles, malformed
identifiers/paths, duplicate or nested roots, unsupported versions, conflicting
authority fields, and noncanonical encodings are rejected. Equal text in
different typed identity namespaces is valid; the namespaces are not inferred
from string equality.

The canonical SHA-256 digest identifies bytes. It does not authenticate a
record, bind a certificate, prove anti-rollback, or prove filesystem
exclusivity.

## Explicit non-claims

I1 performed no external ownership I/O. The bounded I2 increment performs
only local OS fencing and consumes an injected deployment authority; it does
not implement:

- a concrete authenticated cross-host authority, cluster lease/renewal,
  stale-host fencing implementation, or supported deployment evidence;
- complete bind/mount/clone/shared-volume exclusion across hosts;
- provisioning authentication, mTLS policy, revocation, or key rotation;
- concurrent genesis, durable record authority, anti-rollback, or non-empty
  database inspection;
- recovery activation, production server composition, or Raft readiness.

No legacy fallback exists for unknown ownership-record versions. Local OS locks
must never be represented as cluster authority. The bounded I2 increment is
integrated; Phase D/I2 remains open, as do Phase A overall, G2, G3, production
server wiring, recovery activation, and E2E release readiness.

## Focused verification

`PeerIdentityConfigTests` is registered in `tests/sharding/CMakeLists.txt` as a
unit-tier, fail-closed ownership/configuration suite and affected manager tests
exercise startup integration. The suite includes process-level contention and
authority failure/exception/staleness cases. Verification evidence must be
updated with the exact build revision. This is bounded local-fence/contract
evidence only, not a cross-host authority, production, Phase A, or Phase D/I2
pass.
