---
Author: "ThemisDB Contributors"
Created: "2026-12-12"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "@makr-code"
---

# Raft membership configuration v1 bounded implementation plan

## Approval boundary

Implement the human-accepted 2026-12-12 membership ADR as an opt-in
production core block. Preserve the unconfigured/static Raft path exactly.
Do not add discovery, generic registration gRPC, server composition, Recovery
G2 implementation, 2PC epoch binding, DIS-03, or dynamic-membership activation.

## Affected surfaces

- New strict membership record, codec, transition state, fence, and snapshot
  extension contracts under `include/sharding` and `src/sharding`.
- `RaftLog` durable membership apply cursor/state, `RaftState` role/quorum/fence
  admission, and `RaftConsensus` apply-before-consumer/ACK ordering.
- Existing Raft request fence data and client/server/proto mapping only; no
  registration RPC.
- Learner proposal/role APIs in `RaftConsensus` and the adapter.
- Focused CMake registration and `RaftMembershipCommittedConfigTests`.
- Canonical sharding API/architecture/roadmap, ADR evidence, and developer wiki.

## Acceptance

1. Canonical v1 bytes reject unknown versions, duplicate fields, malformed or
   conflicting bindings, unsafe roles/transitions, and noncanonical encodings.
2. Stable learner add, stable voter quorum, and exact old/new joint majorities
   are represented and applied only from committed entries.
3. Membership apply is durable and precedes later committed consumers and ACK.
4. Exact epoch/digest/index/term/trust fences fail before Raft mutations.
5. Protocol-mode snapshots require and validate the exact membership extension;
   missing extension never adopts static state.
6. Static/unconfigured behavior remains unchanged; focused and relevant existing
   Raft suites pass on Windows.
