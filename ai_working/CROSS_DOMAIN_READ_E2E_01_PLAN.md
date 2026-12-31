# CROSS_DOMAIN_READ_E2E_01

## Dependency state (2026-12-31)

The graph-v2 agent owns the in-progress exact graph read changes in
`graph_index.*` and `GRAPH_V2_BOUNDARY_PLAN.md`. The transaction/vector agent
owns `CROSS_DOMAIN_TX_VECTOR_01_PLAN.md`.

At this checkpoint `TransactionManager::Transaction::addVector`,
`updateVector`, and `removeVector` still fail closed before staging. Therefore
the cross-domain transaction write/restart acceptance case remains blocked on
commit-aware scoped-vector staging and post-commit cache/HNSW publication.

## Bounded read implementation

1. Add one query-owned all-or-error operation that consumes only trusted
   host identity and exact configured collection bindings.
2. Hold the existing tenant/entity authorization publication lease while
   composing checked relational, exact scoped-vector, and bounded graph reads.
3. Publish a query-module MCP host endpoint with typed failures and no
   owner/tenant field accepted from the client.
4. Test real RocksDB host reads, restart, cross-tenant denial, missing provider,
   and corrupt storage. Use separate existing write APIs in the fixture only;
   do not claim transaction-publication coverage.
5. Once `CROSS_DOMAIN_TX_VECTOR_01` lands, extend the same E2E once to perform
   entity+graph+vector in one managed transaction and verify commit/restart.

