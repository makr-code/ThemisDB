---
Author: "ThemisDB Contributors"
Created: "2026-11-29"
Last Updated: "2026-12-12"
Status: accepted
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: true
Human_Author: "@makr-code"
---

> Exact model backend not verifiable from final document text alone.

# ADR: Raft peer identity, genesis, and storage ownership

## Status and scope

**ACCEPTED AS AN ARCHITECTURAL CONTRACT — human-approved on 2026-12-12 by
`@makr-code`.** Acceptance confirms the identity, ownership, fencing, trust,
bootstrap and recovery boundaries defined here. It is not a current API,
implementation, migration, filesystem, storage-authority, or release
approval. The MUST/MUST NOT clauses are binding acceptance requirements for the
subsequent implementation work. All implementation, test, security, operational
and release gates below remain **OPEN**. Until those gates are satisfied,
`enable_raft_consensus` remains fail-closed; this ADR does not change any
existing non-Raft deployment contract.

The scope is the first shared-nothing, full-copy MIRROR slice, including identity,
genesis and coordinated local recovery. Discovery, membership, 2PC and CRUD
integration are dependencies, not decisions that this document implements.
Parity and striping remain outside this slice. No proposed mechanism here may
override the root roadmap, accepted governance, or the canonical 2PC authority.

## Source of truth and context

| Source | Relevant boundary |
|---|---|
| [Root roadmap](../../ROADMAP.md#issue-5373---commitprepareabortwalrecovery-inventory-sharding--replication) | DIS-05/06 and open recovery evidence; replication and coordinator WALs have separate responsibilities. Earlier Sharding closure entries do not approve this proposed E2E slice. |
| [Sharding roadmap — proposed delivery phases](../../src/sharding/ROADMAP.md#proposed-delivery-phases-and-measurable-acceptance) | Phases A–F, fail-closed acceptance, identity, per-member storage, coordinated recovery and first MIRROR E2E scope. |
| [Sharding architecture — proposed target](../../src/sharding/ARCHITECTURE.md#proposed-target-dynamically-formed-authenticated-raft-groups-open) | Separate identities, authenticated discovery versus committed membership, storage and transaction invariants. |
| [Sharding future enhancements](../../src/sharding/FUTURE_ENHANCEMENTS.md#proposed-decentralized-peer-network-open-not-implemented) | Shared-nothing ownership, durable generation, unresolved production wiring and no global DB resolver. |
| [DIS-05 ADR](../../audit/ADR_DIS-05_CANONICAL_2PC_COORDINATOR.md) | Canonical coordinator for the named pair only; not evidence of per-shard Raft-backed 2PC or repo-wide coordinator convergence. |
| [Documentation governance](../../DOCUMENTATION_GOVERNANCE.md#source-of-truth-sot-precedence) | Root governance and roadmap precede module material; proposals do not change authoritative status. |

These are roadmap-derived constraints plus the accepted design boundaries, not
statements that the proposals already exist. In particular, the module roadmap
reports a global server DB/index and no production Raft DB resolver; its
opt-in group-ID and watermark checks do not prove durable DB ownership or
coordinated DB/Raft/2PC recovery. The roadmap's current implementation boundary
and the proposed target must not be conflated.

The root roadmap also describes a separate replication `raft_v2` membership
path; that is not evidence that the sharding Raft manager has the Phase C
committed-membership contract. The developer wiki has no dedicated sharding
context in its index/module summaries. The accepted decision must therefore be
propagated into the source-backed module docs and tracked as a missing dedicated
wiki page; generated wiki output does not imply implementation approval.

## Accepted contract

### Identity and durable mapping

1. Treat `data_shard_id` (placement), `raft_group_id` (one durable consensus
   history), `node_id` (authenticated member), and `raid_group_id` (placement
   redundancy) as distinct typed namespaces. Do not infer one from another or
   reinterpret `SHARD_ID`, `RAID_GROUP`, or `RAID_MEMBER_INDEX`. An explicitly
   configured mapping may relate these identities; equal strings across
   namespaces alone do not prove or disprove an authorized mapping.
2. Before readiness **or any application, Raft or 2PC mutation**, an authenticated
   and versioned provisioning record MUST unambiguously bind the local
   `(raft_group_id, node_id)` to its group database generation, local storage
   instance and complete root set, trust policy identity/version, and authorized
   genesis or committed configuration epoch. It MUST bind placement separately
   when routing depends on it. Missing, duplicate, malformed, conflicting,
   unverifiable or unsupported fields fail closed. No record may be created
   just because a path or a peer was discovered.
3. One stable **group database generation** identifies the logical
   database incarnation shared across replicas of a group. A separate local
   storage-instance identity distinguishes their physical DBs and MUST NOT
   substitute for the group generation. A fresh group/incarnation receives a
   new non-reused generation; restart and normal catch-up preserve it. Any
   change to generation, group identity or DB association requires an
   explicitly authorized transition and compatible history, not an automatic
   rewrite. Configuration epoch identifies committed membership, not the DB
   generation; membership changes do not silently create a new generation.
4. Persist and validate the binding and its version at a durable, authenticated
   recovery boundary, including group ID, member ID, generation and storage
   instance identity. Binding, DB watermark, Raft journal/snapshot and 2PC
   recovery evidence must agree. Neither a caller-supplied ID, a path string, a
   checksum, nor the DB watermark alone establishes ownership or authenticity.
   The exact record format, authority, integrity protection, atomicity and
   anti-rollback mechanism are **OPEN gates**.
5. IDs, generations and committed configuration history must remain
   interpretable while any retained log, snapshot or unresolved transaction
   refers to them. Dissolution requires a committed/fenced transition, resolution
   or safe retention of such references, and a durable tombstone preventing
   identity reuse. The authority and retention protocol are **OPEN gates**.

### Authentication, trust and membership

- Provision an explicit, administrator-authorized trust root and local
  identity policy out of band. Seeds and discovery results are hints only;
  they cannot install trust, create a group, authorize storage, or change
  voters. The provisioning artifact and trust root require an independently
  authenticated bootstrap path; no trust-on-first-use is assumed.
- mTLS MUST validate the certificate chain, validity, approved key use and
  revocation according to a defined policy, and bind the authenticated
  certificate identity unambiguously to the configured `node_id` on each
  relevant peer RPC before durable vote, append, snapshot or admission effects.
  The local certificate must likewise bind to the local `node_id`. Unknown,
  ambiguous, expired, revoked or unverifiable identity/trust fails closed.
  SAN syntax, name canonicalization, certificate profile, revocation source,
  freshness, clock-failure policy and platform behavior are **OPEN gates**.
- Authentication is not membership: authorization checks the committed group
  configuration and epoch independently. A leader accepts registration only
  as an admission request. A learner must be verified and caught up before a
  quorum-committed joint-consensus transition admits it as a voter. Discovery
  failure, expiry or timeout must never alter membership or quorum.
- A proposed certificate/key renewal for the **same** node must preserve the
  authenticated node binding and be authorized under a versioned trust policy;
  a different node ID is not a rotation. Trust-root replacement requires an
  authenticated, auditable transition from an authorized trust policy and an
  anti-rollback boundary, not arbitrary fallback to old roots. Details of
  overlap, policy authority, recovery and rollout are **OPEN gates**. Until a
  particular transition is specified, implemented and verified, reject it.
  Encryption-key rotation is separate and must preserve decryptability and
  follow the applicable [key-management policy](../security/ENCRYPTION_KEY_MANAGEMENT_POLICY.md).
- On revocation or compromise, reject affected credentials immediately once a
  trustworthy revocation is known; fence existing sessions and in-flight work
  at defined durable-operation boundaries. Voter removal still requires a
  committed membership transition and fencing. Loss of quorum or unavailable/
  stale revocation evidence blocks unsafe progress; never count a revoked peer
  merely to restore availability. Ordering, propagation, fencing and recovery
  under partition are **OPEN gates**.

### Genesis and adoption

- A new group requires an authenticated, unique creation authorization defining
  group identity, generation, initial trust and intended genesis configuration.
  Competing or replayed creation authorizations, conflicting roots or ambiguous
  initial voters fail closed. The bootstrap protocol, including how one initial
  configuration becomes authoritative without circularly assuming an existing
  quorum, is an **OPEN gate**. No peer-discovery or single-leader response is
  such proof.
- Genesis is allowed only after exclusive ownership has been established and
  **every storage component** in the configured root set has been proved empty
  under a startup barrier. A durable, crash-recoverable initialization must bind
  genesis identity, DB/index state, Raft configuration/journal and 2PC state
  before publication. Partial, corrupt or unverifiable initialization blocks
  readiness and mutations; it must not be guessed to be empty.
- A non-empty, unmarked, foreign, or mismatched DB/root is rejected: no
  automatic adoption, deletion, relabeling, migration or fallback to a global
  DB. This proposal does **not** authorize adoption of existing data. Any future
  adoption requires a separate approved protocol proving provenance, ownership,
  schema/index and transaction state, committed history, consistent snapshot
  boundary and rollback safety; until then it is an **OPEN gate**.

### Root exclusivity and lifecycle

- Each active `(raft_group_id,node_id)` has an independently owned local
  DB/index and non-overlapping authoritative writable storage. The inventory
  includes DB, WAL, Raft journal, snapshots, index files, recovery staging,
  and any separate configured data paths; key material is governed by its own
  access and key-management policy. Different replicas MUST NOT share a writable
  volume even if configured paths appear disjoint. Server/storage composition
  owns lifetime and injects matching DB/index handles. It MUST NOT map the global
  server DB to multiple groups or allow direct writes around the Raft state
  machine.
- Exclusive ownership must cover different processes and hosts for the entire
  active lifetime, not just an in-process pointer or an initial path check.
  Detect or exclude nested/overlapping roots and aliases including relative
  paths, symlinks/junctions, hard links where relevant, bind mounts, alternate
  mount namespaces, device/volume aliases, cloned/snapshotted volumes and
  remotely shared writable storage. Path normalization or RocksDB file locking
  alone is insufficient; enforce stable underlying storage identity,
  authenticated inventory and an enforceable exclusive lease/fence appropriate
  to the platform. Unknown identity, aliases that cannot be excluded, lost
  fence, changed mounts, or a duplicate writable owner must fail closed.
- A local process cannot by itself prove remote volume exclusivity or prevent
  stale hosts from writing. The trusted storage/cluster authority, lease
  semantics, stale-owner fencing, alias inventory, platform-specific guarantees
  and behavior when the authority is unavailable are **OPEN gates**. A
  deployment without demonstrated enforcement is unsupported for this slice.
  Checks must remain valid through DB close, restart, restore and reconfiguration
  and prevent check/use races; a lease expiration alone is not proof of fencing.
- For the ownership-configured Raft composition, the held local fence and its
  fixed time-bounded external proof are re-inspected at Raft mutation admission
  boundaries: local proposal, inbound AppendEntries/votes, snapshot receive and
  install, committed-entry consumer dispatch, and durable election/term/log
  transitions. Rejection returns a negative result with a diagnostic before that
  boundary performs Raft log, hard-state, applied-state, or publication work.
  The callback retains the fence/proof values, never a raw owning manager
  pointer, and must be configured before startup and committed replay. It does
  **not** renew authority; expiration blocks progress until the separately
  governed authority and recovery protocol is exercised. Unconfigured Raft
  retains its existing standalone behavior. This admission hook is not evidence
  that the I2 external-authority, lease-renewal, alias, or release gates are
  complete.

### Crash recovery, snapshot and restore

The following is a **proposed observable atomicity contract**, not an assertion
that a filesystem rename or a multi-component atomic transaction exists:

1. Before recovery, fence prior writers and exclude serving, voting, append,
   replay and ordinary mutation until ownership, trust and the recovery
   authority are established. Retain the old complete state and the evidence
   needed to recover unresolved transactions.
2. Stage a complete, authenticated snapshot/recovery set away from active
   state. Validate identity, generation, committed configuration/epoch, DB
   and index contents and watermark, matching Raft snapshot/log position and
   term, and the separate 2PC decision and participant recovery state. Verify
   integrity **and provenance**; a hash or equal index/term by itself does not
   prove history, completeness or authorization. Reject missing, foreign,
   stale, corrupt, conflicting or unverifiable components.
3. Durably publish one recoverable activation decision referencing the entire
   validated set. The publication protocol must specify durable writes and
   barriers for every underlying storage device, atomic selection of an old
   or new complete set, fencing, and restart behavior after each failure.
   Cross-volume rename or a write acknowledgement alone is not proof. Crashes
   before publication select the complete old set or remain blocked; crashes
   after a durable publication recover the complete new set or remain blocked.
   Mixed or ambiguous sets MUST NOT serve or mutate.
4. Recover committed Raft membership/log, DB/index and both relevant 2PC
   recovery views consistently, then replay only the committed prefix from the
   verified boundary. Preserve `PREPARED`/`IN_DOUBT` work and the original
   durable decision and pinned participant group/configuration epochs. The DB
   state machine's decision no-op is not the decision-store projection; never
   infer an abort or commit from timeout, absent evidence or a DB watermark.
5. Enable readiness and mutations only after identity, exclusive ownership,
   trust/revocation, committed configuration, recovery and replay agree and all
   relevant runtime gates pass. Any IO, sync, validation, fencing or replay
   failure stays unavailable/read-only as appropriate and exposes a diagnostic;
   it never produces a success acknowledgement for an unproven write.

Snapshot format, coordinated capture boundary, exact 2PC authority integration,
activation protocol, durable anti-rollback witness and repair procedure are
**OPEN gates**. In particular, a crash-consistent old local set is not
necessarily safe to serve if acknowledged later commits exist: establish
freshness from a trusted committed authority and catch up before readiness.
No unsupported storage semantics may be treated as atomic.

### Compatibility and operational consequences

- Existing standalone/non-Raft deployments retain their current contract.
  This proposal introduces no silent reinterpretation of current config, no
  legacy fallback and no automatic conversion of pre-existing databases.
  Unknown record/format versions and downgrade to software unable to enforce
  the binding fail closed for the new slice. A supported upgrade, downgrade,
  rollback and recovery procedure requires separate approval, preserving
  unresolved transactions and old-format evidence; versioning and major-line
  compatibility remain governed by [VERSIONING.md](../../VERSIONING.md).
- Stronger fencing and trust checks can reduce availability under partitions,
  stale trust data, storage ambiguity or quorum loss. Operators need explicit
  diagnostics, safe backup/restore and an approved repair runbook; manually
  bypassing a failed identity, trust, ownership or recovery check is not a
  recovery procedure.

## Open decisions and acceptance gates

The Phase A architectural decision is accepted. The implementation and evidence
gates below remain **unmet**; names describe required tests, not evidence that
they exist or pass.

| Gate | Required evidence before relevant acceptance |
|---|---|
| A: authority and identity | **Architectural contract accepted 2026-12-12.** Implement and verify bootstrap trust, the versioned record schema, group creation/dissolution, identity namespace rules, generation lifecycle, anti-rollback and credential policy. `PeerIdentityConfigTests`: missing/duplicate/aliased mappings; equal cross-namespace strings versus actual aliasing; wrong node/group/generation/root/trust; malformed or unknown versions; non-empty DB; partial genesis; concurrent creation and replay. No side effects on rejection. |
| A: security and storage | Platform-specific, multi-process and multi-host evidence for path/volume aliases, nested roots, clone and shared-volume detection, TOCTOU, exclusive ownership and fencing. Certificate/SAN mismatch, spoofing, expired/revoked credentials, stale/unavailable revocation, unauthorized root changes, unsupported key rotation and rollback must fail before effects. Validate authorized rotation only after its protocol is approved. |
| B/C: admission and membership | `PeerAdmissionDescriptorTests` and `RaftMembershipCommittedConfigTests` from the roadmap, including learner catch-up, quorum-committed joint transitions, persistent epoch and revocation fencing under partitions/crashes. |
| D: storage and recovery | `RaftGroupDatabaseIsolationTests` and `RaftDbIndexWatermarkTests`: separate processes/roots and indexes, no direct bypass, cross-group isolation, wrong generation, shared or aliased volume rejection and replay/readiness gates. Crash/fault matrix at each genesis, snapshot capture, component write/sync, activation and replay boundary; corrupt/missing/mixed/stale components and lost fence remain unavailable with no mixed activation or unproven mutation. |
| E: 2PC | `DynamicGroup2PCCrashRecoveryTests`: crash/reconfiguration at `PREPARED`, `IN_DOUBT`, durable decision and phase two; recover identical authoritative decision and pinned participants, without timeout-based decision. Verify DB watermark and separate decision projection. |
| F: release | `DynamicRaftMirrorE2ETests`: at least three independent processes, isolated roots, multiple groups and multi-group 2PC, quorum loss, crash, partition, leader loss and revocation; convergence, no write success without quorum, recovery and recorded fault/performance evidence. Preserve all root governance and human release sign-offs. |

Accepting this ADR does not close the implementation/evidence gates or enable
Raft-backed redundancy. Implementation must resolve the concrete record and
authority formats within the accepted constraints, and tests must demonstrate
trust/root authority, physical exclusivity, snapshot consistency, crash
atomicity, downgrade and operational recovery **before the slice is treated as
production-safe**.
