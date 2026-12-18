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

# ADR: Raft membership configuration protocol v1

## Status and decision request

**ACCEPTED AS AN ARCHITECTURAL CONTRACT — human-approved on 2026-12-12 by
`@makr-code`.** This ADR defines the concrete Phase C protocol
required after acceptance of
`ADR-sharding-peer-identity-genesis.md`. It does not enable dynamic membership,
change quorum behavior, migrate existing journals, or authorize a production
release.

The approved decisions in this document authorize Phase C implementation. The
prior identity ADR established architecture boundaries; this ADR now fixes
the record, transition, catch-up, revocation, RPC, replay, and migration
protocol for that implementation.

## Scope

The first protocol supports:

- one Raft group with one committed membership history;
- stable voter and learner roles;
- learner catch-up before voter promotion;
- add/remove through joint consensus;
- durable replay from Raft journal and snapshot;
- committed-configuration fencing on Raft RPCs and durable operations;
- a fresh, out-of-band revocation/trust decision.

Discovery, production server composition, coordinated recovery installation,
epoch-pinned 2PC, DIS-03 cutover, parity/striping, and release activation are
outside this ADR.

## Accepted invariants

The following safety properties are mandatory:

1. A configuration changes only after its Raft entry is committed and applied;
   append alone never changes voters, learners, quorum, or transport authority.
2. Learners receive committed log/snapshot data but never vote, campaign, lead,
   count toward quorum, or submit ordinary proposals.
3. A joint configuration requires a majority of both `C_old` and `C_new`.
4. A removed or revoked peer never restores quorum availability by presenting
   valid-but-stale TLS credentials.
5. Vote, AppendEntries, and snapshot mutation reject stale/future/conflicting
   configuration fences before changing term, vote, leader, or journal state.
6. Configuration epoch is distinct from database generation, Raft term,
   ownership-authority epoch, topology epoch, and 2PC fencing epoch.
7. Unknown record versions, malformed state, missing snapshot extension,
   replay conflicts, stale revocation evidence, and unprovable membership state
   fail closed and keep the node unavailable for durable progress.
8. Existing static journals are not auto-adopted.

## 1. Durable configuration record

Membership records use a reserved Raft command prefix:

```text
themisdb.raft.membership.v1\n
```

The command payload is canonical compact UTF-8 JSON:

```json
{
  "schema_version": 1,
  "record_type": "raft_membership_configuration",
  "raft_group_id": "group-a",
  "database_generation": "generation-1",
  "epoch": 8,
  "previous_epoch": 7,
  "previous_config_digest": "<sha256>",
  "change_id": "<sha256>",
  "transition": "stable",
  "trust_policy": {
    "identity": "trust-main",
    "version": 3
  },
  "members": [
    {
      "node_id": "node-a",
      "endpoint": "node-a.example.test:50051",
      "certificate_property": "x509_subject_alternative_name",
      "certificate_dns_san": "node-a.example.test",
      "identity_binding_digest": "<sha256>"
    }
  ],
  "c_old_voters": [],
  "c_new_voters": ["node-a", "node-b", "node-c"],
  "learners": ["node-d"],
  "retired_nodes": [
    {
      "node_id": "node-old",
      "identity_binding_digest": "<sha256>",
      "retired_epoch": 6
    }
  ]
}
```

Canonical requirements:

- `transition` is `stable`, `enter_joint`, or `finalize_joint`;
- node IDs, voters, learners, members, and tombstones are sorted and unique;
- every voter/learner has exactly one member descriptor;
- a node has one role; overlap between `c_old_voters` and `c_new_voters` is
  allowed only in joint state;
- voters, endpoints, and certificate identities are non-empty and unique;
- `previous_config_digest` identifies the canonical prior committed record;
- `change_id` identifies one immutable logical change and remains retained;
- `identity_binding_digest` refers to the exact accepted genesis/admission
  artifact;
- `trust_policy`, group, and database generation equal the active provisioned
  binding;
- unknown fields, duplicate keys, noncanonical JSON, unknown versions, floats,
  trailing bytes, and commands above the existing Raft command limit are
  rejected.

Raft quorum commitment is the membership state authority. A separate externally
signed administrative authorization may authorize proposal creation, but does
not replace Raft commit/application.

## 2. Transition state machine

### Learner add

```text
stable(E) -> stable(E+1)
```

Only `learners` changes. The voter set is unchanged and the existing stable
majority commits the record. After apply, the learner may receive AppendEntries
and snapshots but cannot vote or affect quorum.

### Promotion or removal

```text
stable(E) -> enter_joint(E+1) -> finalize_joint(E+2)
```

- `enter_joint` persists exact old/new sets and commits under a majority of
  `C_old` and `C_new`;
- voter-role activation occurs only after `enter_joint` is committed and
  applied;
- `finalize_joint` commits under joint rules;
- after final apply, membership becomes `C_new`;
- no second transition starts while a joint transition is active;
- exact replay of the same index/term/config digest is idempotent;
- same epoch or `change_id` with different bytes is fatal.

For removal, the removed peer remains in the old joint side until finalization.
Credential revocation can deny transport immediately; quorum configuration
changes only through the committed sequence.

## 3. Learner catch-up proof

### Committed prefix digest

The log maintains:

```text
prefix_digest(0) = SHA256(domain || group || database_generation)
prefix_digest(i) =
  SHA256(prefix_digest(i-1) || index || term || timestamp_ns ||
         command_length || command)
```

Compaction retains `prefix_digest(snapshot_index)`. This is a content/cause
chain, not a substitute for quorum or identity authentication.

### Snapshot anchor

The snapshot must carry:

```text
raft_group_id
database_generation
snapshot_index
snapshot_term
snapshot_prefix_digest
committed_config_epoch
committed_config_digest
database_applied_index
database_applied_term
database_command_digest
snapshot_state_sha256
```

### Barrier and proof

The leader appends and commits a current-term `CATCHUP_BARRIER`. The learner
must durably install the snapshot or retained suffix and apply through `B`.

Its proof binds:

```text
admission_id
raft_group_id
database_generation
learner_id
authenticated SAN
leader_id and leader_term
barrier_index and barrier_term
prefix_digest(B)
state_sha256
applied_config_epoch and config digest
issued_at and expiry
```

Approved defaults:

- maximum proof age: 30 seconds;
- proof is invalid after leader-term change;
- proof expires no later than the admission descriptor;
- no unbounded lag is permitted at `enter_joint` submission;
- stale proofs cannot be promoted but may continue catch-up.

The leader independently verifies `matchIndex >= B`, exact digests, ownership
generation, configuration, current leadership, and fresh revocation evidence.

## 4. Durable membership application

For every configuration entry:

1. Validate canonical record, provenance bindings, group, generation, trust,
   role and transition.
2. Append the Raft entry.
3. Replicate and commit under the configuration effective before this entry.
4. Advance commit durably.
5. Atomically apply membership and persist the apply cursor.
6. Reconfigure transport, vote, election, quorum, and snapshot sender sets.
7. Only then acknowledge the follower append or report success.

A crash after durable commit and before step 5 remains unavailable until
deterministic replay completes. Configuration application is a core reserved
consumer, not an optional delegated application callback.

## 5. Snapshot state and replay

Snapshot extension name:

```text
themisdb.raft.membership.v1
```

The extension contains the current canonical configuration, apply cursor,
committed index/term, configuration digest, retained `change_id` values, and
permanent node tombstones.

Restart order:

1. validate the selected Raft journal boundary;
2. require and validate the membership extension;
3. restore identity/configuration and apply cursor;
4. replay only the committed suffix;
5. verify epoch, digest, group, generation, and trust on every entry;
6. complete DB, index, decision and participant recovery;
7. enable elections, serving, or mutation.

The journal selects its exact snapshot. There is no “latest snapshot” fallback.

## 6. RPC configuration fence

Vote, AppendEntries, snapshot request/response, leadership transfer, learner
catch-up, 2PC, and transfer envelopes carry:

```text
protocol_version
raft_group_id
database_generation
committed_epoch
configuration_sha256
committed_config_index
committed_config_term
trust_policy_version
revocation_generation
```

Validation order:

1. mTLS and authenticated peer identity;
2. group/database generation;
3. trust and revocation freshness;
4. committed epoch and digest;
5. sender role/member eligibility;
6. term/log/protocol validation;
7. durable mutation.

Stale/future/conflicting fences are rejected before term, vote, leader,
journal, or application state changes. Configuration epoch is never inferred
from Raft term or another repository epoch.

## 7. Revocation and rotation

Credential state is one of:

- `FRESH_VALID`
- `REVOKED`
- `STALE`
- `UNAVAILABLE`

Only `FRESH_VALID` peers vote, ACK, propose, lead, execute 2PC, or publish a
cutover. Proposed policy is fail closed for stale/unavailable evidence: ordinary
read-only state may remain available, but no durable progress occurs.

Known revocation fences sessions and pending transport immediately. Removal
from committed membership still follows the joint transition. A revoked peer is
not counted to recover availability.

Same-node certificate rotation requires one stable node ID and an approved
overlap policy. Trust-root rotation requires an independently authorized trust
policy transition. Old roots or credentials never become fallback authority.

## 8. Existing-journal compatibility

Protocol-enabled mode is additive only for new groups. Existing static journals
are not automatically migrated, relabeled, or adopted. A future offline migration
requires a separate ADR covering:

- complete quorum shutdown and stale-host fencing;
- authenticated full-history/provenance validation;
- known committed snapshot/log boundary;
- exact static-roster equivalence;
- one-time migration authorization;
- complete old-set retention and rollback;
- anti-rollback witness.

Older binaries reject protocol history rather than applying it as ordinary
database commands.

## 9. Required `RaftMembershipCommittedConfigTests`

At minimum:

1. canonical codec vectors and corruption rejection;
2. learner cannot vote/campaign/count toward quorum;
3. catch-up barrier, digest, generation, config, term, expiry, and leader
   mismatch rejection;
4. joint-majority required for commit on both sides;
5. crash before/after learner append, commit, apply;
6. crash before/after joint append, commit, apply;
7. crash before/after final append, commit, apply;
8. all-node restart and exact idempotent replay;
9. partition cannot commit two conflicting voter configurations;
10. stale/future/mismatched fences on vote/append/snapshot;
11. revocation at every admission and durable boundary;
12. missing/corrupt/conflicting membership snapshot extension;
13. compaction during learner catch-up and restart;
14. tombstone/node-ID reuse rejection;
15. stale or unavailable revocation blocks durable progress;
16. removed peer cannot source or install active-voter state;
17. downgrade/older binary rejects the reserved history;
18. no static-journal auto-adoption.

## Approved decisions

The following decisions are accepted:

1. 30-second catch-up proof TTL;
2. learner configuration commit before snapshot/append authorization;
3. leader-observed SHA-256 chain proof as the catch-up primitive;
4. two-entry `enter_joint`/`finalize_joint` with epochs `E+1`/`E+2`;
5. stale/unavailable revocation blocks all durable Raft progress;
6. `C_old`/`C_new` dual-majority and no old-only fallback under target-quorum
   loss;
7. no automatic migration of existing static-voter journals;
8. Raft commit as membership authority, with external trust/revocation
   authority limited to credential/fencing authorization;
9. separately bound `ownership.authority_epoch`, committed configuration
   epoch, topology epoch, and 2PC fencing epoch;
10. a deployment-required authoritative revocation source and freshness
    limit before protocol mode can be enabled.

Phase C implementation may begin. Enabling dynamic membership or claiming
release readiness still requires the prescribed tests and dependent gates.
