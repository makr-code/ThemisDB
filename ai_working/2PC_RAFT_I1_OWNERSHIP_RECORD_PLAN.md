# 2PC/Raft Phase A — I1 ownership-record plan

## Scope

Implement only the pure, versioned storage-ownership record contract:

- strong identity types for placement, Raft, node, RAID, database generation,
  storage instance, trust policy, and authorization epoch;
- one complete, duplicate-free, lexically disjoint storage-root set;
- deterministic canonical JSON encode/decode, structural validation, expected-
  record comparison, and a canonical SHA-256 identity;
- focused `PeerIdentityConfigTests` and CMake registration;
- module API/architecture/roadmap and curated developer-wiki documentation.

## Exclusions

No filesystem ownership/fencing authority, authentication, cross-process
behavior, server wiring, recovery activation, production configuration, or
legacy fallback is added. G2/G3 and Phase A as a whole remain open.

## Acceptance checks

1. Missing, duplicate, malformed, aliased, unsupported, or conflicting input
   throws without side effects.
2. Equal text in different typed identity namespaces remains valid.
3. Decode accepts exactly the canonical v1 representation; encode/decode is
   deterministic and round-trips.
4. Focused Windows target builds and `PeerIdentityConfigTests` passes.
5. A practical non-Windows build/test is attempted separately.
