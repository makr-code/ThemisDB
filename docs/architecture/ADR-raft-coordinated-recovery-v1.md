---
Author: "ThemisDB Contributors"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: accepted
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: true
Human_Author: "@makr-code"
---

Exact model backend not verifiable from final document text alone.

# ADR: coordinated Raft/DB/2PC recovery set v1

## Status and decision request

**ACCEPTED AS AN ARCHITECTURAL CONTRACT — human-approved on 2026-12-12 by
`@makr-code`.** This ADR defines the concrete G2 recovery contract
after the accepted identity/ownership architecture. It does not implement,
activate, or authorize coordinated recovery and does not change release status.

The recovery protocol is approved. Implementation remains blocked on:

1. implementation of the accepted Raft Membership Configuration Protocol v1;
2. a deployment-provided cross-host ownership authority and stale-host fence;
3. a supported non-mutating quorum read-index proof;
4. implementation and validation of the approved ext4/NTFS durability
   profiles;
5. an exercised repair and anti-rollback runbook.

## Scope

The recovery set coordinates:

- canonical ownership record and capture-time local/external fence identity;
- committed membership configuration and snapshot extension;
- DB/index/checkpoint state and exact applied watermark;
- Raft journal/snapshot/hard-state anchor;
- coordinator 2PC decision-state projection;
- complete participant WAL generation and unresolved transaction state.

The contract is for a single `(raft_group_id,node_id)` and one immutable
storage generation per activation. Production server composition, epoch-pinned
multi-group 2PC, dynamic membership enablement, DIS-03 cutover, and release
activation are outside this ADR.

## Safety invariants

1. The exact selected set is determined only by one durable activation record.
2. Before durable activation the old set remains selected, or startup is
   blocked.
3. After durable activation the complete new set remains selected, or startup
   is blocked.
4. A mixed DB/Raft/membership/2PC/participant state must never serve or mutate.
5. Selected-set damage never falls back to an older generation.
6. Uncertain activation append requires strict reopen and selected-prefix
   determination before any further publication.
7. Ownership, trust, revocation, membership, DB, Raft, and 2PC authority remain
   separate named domains.
8. Integrity hashes are not authentication, provenance, ownership, quorum, or
   anti-rollback evidence.
9. A process crash, host reset, guest reset, and physical power loss are
   different evidence claims.
10. No manual bypass is a repair procedure.

## 1. Format and canonical body

Format identifier: `themisdb.recovery-set.v1`.

The manifest is canonical compact UTF-8 JSON with fixed field order:

```json
{
  "format": "themisdb.recovery-set.v1",
  "schema_version": 1,
  "recovery_set_id": "<sha256>",
  "captured_at_unix_ms": 0,
  "identity": {
    "data_shard_id": "placement-a",
    "raft_group_id": "group-a",
    "node_id": "node-a",
    "raid_group_id": "raid-a",
    "database_generation": "generation-1",
    "local_storage_instance": "storage-a"
  },
  "trust_policy": {
    "identity": "trust-main",
    "version": 1
  },
  "provenance": {
    "source_revision": "<sha>",
    "build_id": "<uuid>",
    "binary_sha256": "<sha256>",
    "capture_tool": "<version>",
    "platform": "<os-build>",
    "durability_profile": "<approved-profile>"
  },
  "quiesce": {
    "lease_id": "<opaque>",
    "read_index_proof_sha256": "<sha256>",
    "barrier_index": 0,
    "barrier_term": 0
  },
  "raft": {
    "journal_generation": "<opaque>",
    "snapshot_index": 0,
    "snapshot_term": 0,
    "commit_index": 0,
    "last_log_index": 0,
    "last_log_term": 0,
    "hard_state_term": 0,
    "hard_state_vote": "",
    "prefix_digest": "<sha256>"
  },
  "database": {
    "schema_generation": "<opaque>",
    "applied_index": 0,
    "applied_term": 0,
    "last_command_sha256": "<sha256>",
    "index_schema_sha256": "<sha256>"
  },
  "membership": {
    "protocol": "themisdb.raft.membership.v1",
    "epoch": 0,
    "config_sha256": "<sha256>",
    "committed_index": 0,
    "committed_term": 0,
    "transition": "stable"
  },
  "two_phase_commit": {
    "decision_extension": "themisdb.2pc.decision-state.v1",
    "decision_state_sha256": "<sha256>",
    "participant_stream_layout": "dedicated",
    "participant_stream_id": "participant-a",
    "participant_wal_manifest_sha256": "<sha256>",
    "unresolved_transaction_count": 0
  },
  "ownership": {
    "record_sha256": "<sha256>",
    "local_fence_sha256": "<sha256>",
    "authority_identity": "<opaque>",
    "authority_epoch": 0,
    "proof_sha256": "<sha256>"
  },
  "roots": [],
  "artifacts": []
}
```

Canonical rules:

- strict UTF-8; no BOM, duplicate key, unknown field, float, signed integer
  representation, trailing byte, alternate escape, or pretty whitespace;
- non-negative `uint64` values;
- ownership identity grammar follows
  `RaftStorageOwnershipRecord`;
- arrays use a defined sort order;
- schema and format versions are exact; no legacy interpretation;
- `recovery_set_id` is:

```text
SHA256("themisdb-recovery-set-id-v1\0" ||
       identity || quiesce boundary || artifact inventory)
```

## 2. Root and artifact inventory

`roots` contains exactly the six accepted ownership roles:

1. `database`
2. `database_wal`
3. `secondary_indexes`
4. `raft_journal`
5. `raft_snapshots`
6. `recovery_staging`

Each root records canonical path, inspected filesystem, storage device, and
storage object. It must equal the active ownership record and held local fence.
All roots for v1 must be on one approved durability domain.

Exactly these immutable artifacts are required:

1. `database_index_checkpoint`
2. `membership_state`
3. `ownership_record`
4. `participant_wal`
5. `raft_log_anchor`
6. `raft_snapshot`
7. `two_phase_commit_decision_state`

Each artifact records:

```text
role
format
relative_path
byte_length
entry_count
sha256
file_sync_confirmed
directory_sync_confirmed
durability_domain
```

The database checkpoint includes primary state, indexes, receipts, MVCC state,
and persisted watermark. The participant artifact is a complete physical WAL
generation plus shared-stream/codec/shard registration manifest; it is not an
in-memory transaction map and is not truncated. The Raft snapshot contains exact
membership and 2PC decision extensions.

File hashes cover exact bytes. Directory hashes use domain-separated, sorted
relative-path/type/length/content entries. Symlinks, reparse points, hard-link
aliases, devices, sockets, overlapping paths, concurrent mutation, and unknown
entries fail closed.

## 3. Exact capture preconditions and order

No capture starts until:

- ownership record and expected group/node/generation/trust/roots validate;
- a fresh local six-root fence and external ownership proof are valid;
- revocation/trust evidence is `FRESH_VALID`;
- the Phase C committed membership protocol is available and durably applied;
- a quorum-validated, non-mutating read-index barrier `B` is available;
- the node can prove an exact complete capture from an approved durability
  domain.

Capture order:

1. acquire one recovery capture lease;
2. block mutation, election, append, proposal, snapshot compaction/transfer,
   DB/index changes, 2PC PREPARE/COMMIT/ABORT, participant apply, and restore;
3. drain admitted callbacks to a stable WAL/application boundary;
4. revalidate barrier `B`;
5. require DB watermark/index/term/generation and applied Raft digest to equal
   the barrier;
6. require membership epoch/digest and 2PC decision boundary to be committed and
   applied at `B`;
7. create a unique immutable staging generation;
8. capture and freeze the full participant WAL generation;
9. capture exact membership and decision bytes;
10. create a staging-only Raft snapshot/log anchor at `B`;
11. create the exact DB/index checkpoint at `B`;
12. copy canonical ownership and capture-time root/fence descriptors;
13. close, reopen read-only, hash, and cross-validate every artifact;
14. sync every file, then every created directory bottom-up;
15. sync the immutable generation entry and the activation journal ancestry;
16. write the canonical manifest and its integrity hash;
17. release quiescence only after all staged state validates.

A preflight, validation, capture, hash, or sync failure never mutates live
state, compacts Raft, truncates WAL, or publishes an activation.

## 4. Activation records and state machine

The activation journal uses strict append-only records:

```text
RECOVERY_INSTALL_BEGIN
RECOVERY_SET_STAGED
RECOVERY_SET_ACTIVATE
RECOVERY_INSTALL_ABORT
RECOVERY_INSTALL_READY
```

Authoritative selection exists only in `RECOVERY_SET_ACTIVATE`.
`RECOVERY_INSTALL_READY` is advisory and never changes selection.

Visible states:

```text
OLD_ACTIVE
  -> INSTALLING
  -> NEW_ACTIVE_UNREADY
  -> NEW_READY

any uncertainty/corruption/selected-set failure -> BLOCKED
```

`INSTALL_BEGIN`/`STAGED` leave `OLD_ACTIVE` selected. `ABORT` is permitted only
before `ACTIVATE`.

After durable `ACTIVATE`:

- the complete new generation is selected;
- old state is retained but is never a fallback;
- the valid result is new ready, forward recovery, or blocked;
- a lost acknowledgement does not change the selected generation.

An uncertain activation append poisons the publisher until strict reopen
determines the exact durable prefix.

## 5. Activation envelope and authority

The signed activation body binds:

- scope and activation transaction ID;
- activation epoch and previous activation epoch;
- previous and target manifest SHA-256;
- recovery set ID;
- ownership authority identity/epoch;
- committed membership epoch/digest;
- Raft/DB barrier index/term/digest;
- trust and revocation identity;
- build/source provenance;
- publication timestamp.

Signing bytes are domain-separated canonical body bytes. The authority must
atomically enforce exact-next epoch, no rollback, exact predecessor, scope
uniqueness, idempotent duplicate, stale-owner fence, fresh revocation, and
independent anti-rollback state.

The local WAL journal alone is not the recovery authority.

## 6. Restore and readiness

Restore uses private generation-scoped paths and never destructively overwrites
the currently selected installation.

Order:

1. acquire external ownership fence and verify identity/trust;
2. strictly open activation journal and resolve exactly one selected manifest;
3. validate all artifacts, provenance, authority proof, anti-rollback witness,
   devices, membership, and durability profile;
4. restore Raft journal and exact snapshot anchor;
5. restore committed membership and 2PC decision extension;
6. restore DB/index checkpoint and exact watermark;
7. restore complete participant WAL and locks/transaction state;
8. replay committed Raft suffix in order;
9. reconcile coordinator WAL against the authoritative Raft decision view;
10. redeliver only the immutable authoritative phase-two decision;
11. catch up against a fresh trusted committed authority;
12. verify DB/index/consumer/watermark/decision equality;
13. atomically publish runtime handles;
14. enable elections, votes, proposals, PREPARE, writes, and serving.

No RPC handler, Raft role, DB consumer, coordinator, or participant becomes
active before readiness publication.

## 7. Supported storage profiles

Initial v1 support is approved only for:

- native Linux ext4 on directly attached fixed local storage;
- native Windows NTFS on directly attached `DRIVE_FIXED` storage.

Requirements:

- all six roots on one filesystem/device/durability domain;
- successful file sync and parent-directory entry sync;
- documented controller/NVMe cache, FUA/PLP or equivalent power-loss policy;
- stable mount/device/object identity and alias rejection;
- no cross-device/cross-filesystem activation;
- Windows directory-entry durability implemented and proved before enabling
  NTFS production support.

Diagnostic or unsupported for G2 v1:

- WSL 9p `/mnt/*`;
- tmpfs and overlayfs;
- NFS, SMB/CIFS, mapped or remote shares;
- symlink/junction/hard-link/bind aliases;
- cloned/shared writable volumes;
- ReFS, XFS, Btrfs until separately qualified;
- any cross-device recovery set.

## 8. Evidence classes

The following claims are distinct:

1. **Process crash**: process kill only.
2. **Guest/kernel reset**: OS/page-cache loss with explicit virtual-disk cache
   policy.
3. **Host reset**: physical BMC reset with storage powered.
4. **Physical power loss**: independent PDU/BMC power cut and storage-device
   cache/PLP evidence.

Each fault is injected:

- after artifact write;
- after file close and file sync;
- after directory/parent sync;
- before/after manifest validation;
- during uncertain activation append;
- after durable activation before ACK/install;
- after each component restore;
- during suffix replay and 2PC reconciliation;
- immediately before readiness publication.

Each run retains source/build/binary hashes, OS/kernel, CPU, memory, filesystem,
mount, volume/device IDs, controller/firmware/cache policy, CMake options,
dependency versions, fault timestamp, expected selection, observed state, logs,
hashes, and pass/fail/inconclusive/block status.

## 9. Repair policy

Permitted:

- fence writers and remove readiness;
- preserve the selected activation/artifacts read-only;
- copy evidence to an isolated incident location;
- validate hashes, ownership, membership, trust, DB and 2PC boundaries;
- stage a complete independently verified set under new immutable paths;
- publish only a newer activation after all barriers.

Forbidden:

- deleting, editing, truncating, or replacing activation history;
- selecting an older set because the latest is damaged;
- manufacturing missing artifacts;
- bypassing ownership, trust, fence, revocation, or replay failure;
- inferring COMMIT/ABORT from absence;
- publishing readiness after mixed restore.

## 10. Required tests

1. canonical manifest vectors and all corruption forms;
2. ownership/group/generation/root/authority mismatch with no side effects;
3. alias, reparse, hard-link, nested-root, clone, shared-volume rejection;
4. exact checkpoint and post-capture live-mutation isolation;
5. membership stable/joint snapshot equality once Phase C exists;
6. embedded/standalone 2PC decision mismatch;
7. dedicated and shared participant-WAL complete generation;
8. `PREPARED`, `COMMIT_INTENT`, lost ACK and unresolved transactions;
9. crash after every copy/sync/manifest/activation/restore boundary;
10. mixed old/new and selected-artifact damage no-fallback;
11. authority epoch and activation epoch rollback;
12. cross-device rejection and same-device publication;
13. 3-process leader loss, learner catch-up and restart;
14. ext4 and NTFS process/host/power-loss matrix;
15. downgrade and old-binary rejection;
16. repair runbook exercise with no manual bypass.

## Approved decisions

The following decisions are accepted:

1. the exact seven-artifact manifest;
2. non-mutating quorum read-index as a mandatory capture precondition;
3. immutable generation selection plus strict no-old-fallback semantics;
4. external signed activation authority and anti-rollback witness;
5. initial same-device ext4/NTFS-only support;
6. no ReFS/9p/NFS/SMB/bind/cross-device production support;
7. complete participant-WAL generations, including shared-WAL layout;
8. unresolved `PREPARED`/`IN_DOUBT` blocks readiness until authoritative
   reconciliation;
9. `NEW_READY` publication only after exact catch-up and all-component replay;
10. the repair policy forbidding manual activation or older-set fallback;
11. dependency on an accepted Membership Protocol v1;
12. separate release evidence for process, host reset, and physical power loss.

The G2 architecture is approved, but implementation may begin only when the
listed membership, authority, read-index, storage, and repair prerequisites are
implemented and their evidence is available.
