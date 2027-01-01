# CROSS_DOMAIN_TX_VECTOR_01 Plan

## Goal

Implement the first production transaction slice so one RocksDB `TransactionDB`
transaction atomically stages entity/secondary-index, graph, and scoped vector
storage while vector cache/HNSW publication occurs only after confirmed commit.

## Constraints

- Preserve the in-progress graph read work in `graph_index.*`.
- Use the existing transaction batch contract and TVOWN/generation/manifest schemas.
- Do not add direct-batch fallback, compatibility shim, or partial publication paths.
- Leave unrelated dirty work untouched.

## Steps

1. Inspect transaction and vector symbols plus current dirty diffs.
2. Add transaction-aware vector staging and commit/rollback publication callbacks.
3. Replace rejection-only vector transaction overloads with canonical behavior.
4. Add focused real-RocksDB tests for commit, rollback, restart, and commit failure.
5. Build focused targets and run focused tests; report exact results and blockers.
6. Update transaction/index roadmaps only where completed behavior is externally relevant.

## Verification Status

- Exact target rebuilt successfully with MSVC/Ninja.
- `CrossDomainCommitVectorFocusedTests` passed after rebuilding.
- Ten focused real-RocksDB cases cover commit, rollback, restart, commit
  failure, tenant/TVOWN scope rejection, record/generation/manifest/callback
  staging failures, savepoint rollback, and manager destruction with a pending
  transaction.
- `TransactionManager` automatically rolls back managed transactions after a
  `write_staged` vector failure; record preflight failures remain uncommitted.
- Scoped vector capabilities and publication callbacks carry lifetime state, so
  destruction invalidates pending commit/abort work without dereferencing freed
  manager or lease memory.
