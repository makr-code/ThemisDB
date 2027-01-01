# CROSS_DOMAIN_READ_E2E_01

## Dependency state (2026-12-31)

The graph-v2 agent owns the in-progress exact graph read changes in
`graph_index.*` and `GRAPH_V2_BOUNDARY_PLAN.md`. The transaction/vector agent
owns `CROSS_DOMAIN_TX_VECTOR_01_PLAN.md`.

The transaction/vector stream is now source-complete:
`TransactionManager::Transaction::addVector`, `updateVector`, and `removeVector`
stage through strict scoped managers, and vector publication follows a confirmed
RocksDB outcome. This read stream consumes those APIs without duplicating the
publication implementation.

## Bounded read implementation

1. Add one query-owned all-or-error operation that consumes only trusted
   host identity and exact configured collection bindings.
2. Hold the existing tenant/entity authorization publication lease while
   composing checked relational, exact scoped-vector, and bounded graph reads.
3. Publish a query-module MCP host endpoint with typed failures and no
   owner/tenant field accepted from the client.
4. Capture one committed RocksDB snapshot and bind relational point lookup,
   scoped-vector point lookup, graph traversal and node hydration to that same
   snapshot. Revalidate authorization before publication only; authorization
   is not the data consistency fence.
5. Test one managed entity+graph+vector transaction, host read/restart,
   cross-tenant denial, missing provider and corrupt storage.
6. Test a transaction commit after snapshot capture and prove all returned
   domains remain on the same pre-commit generation; then verify the next read
   sees the committed generation.
7. Keep transaction publication owned by `CROSS_DOMAIN_TX_VECTOR_01`; add no
   read fallback, endpoint alias or second publication path.

## Verification

- Isolated MCP/WebSocket-enabled Debug configure completed.
- `module_query_test_cross_domain_read_e2e_focused` linked with its test
  registrations retained.
- `CrossDomainReadE2EFocusedTests` passed 7/7:
  atomic write/read/restart, cross-tenant and missing-provider denial, storage
  corruption, a pending vector transaction decision reported as
  `CROSS_DOMAIN_PROVIDER_TEMPORARILY_UNAVAILABLE` (not corruption), client
  owner rejection, and a concurrent post-snapshot entity/vector/graph commit
  that proves the first result remains wholly pre-commit while the next result
  is wholly post-commit. The direct binary run completed in 1.697 s.
- Rebuilt `CrossDomainCommitVectorFocusedTests` passed 10/10 in 89.946 s on the
  coordinated current transaction/vector implementation.
- A pending publication never yields domain data. Checked vector status is
  typed at the index boundary and mapped to transient provider unavailability;
  persisted malformed/invalid vector records remain storage-corruption
  outcomes, while other checked failures remain backend failures.
- No compatibility endpoint, alternate vector provider, global fallback or
  duplicate read implementation was added.

