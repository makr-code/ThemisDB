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
4. Test one managed entity+graph+vector transaction, host read/restart,
   cross-tenant denial, missing provider and corrupt storage.
5. Keep transaction publication owned by `CROSS_DOMAIN_TX_VECTOR_01`; add no
   read fallback, endpoint alias or second publication path.

## Verification

- Isolated MCP/WebSocket-enabled Debug configure completed.
- `module_query_test_cross_domain_read_e2e_focused` linked.
- `CrossDomainReadE2EFocusedTests` passed 4/4 in 9.75 s, covering atomic
  write/read/restart, denial, missing provider, owner rejection and corruption.
- The transaction-agent target built, but its
  `CrossDomainCommitVectorFocusedTests` ran 4 cases with 2 failures:
  `CommitPublishesOneAtomicCrossDomainSlice` rejects an edge fixture lacking the
  now-required exact edge identity field, and
  `CommitFailureDoesNotPublishVector` observes the injected commit as successful.
  The write-agent must correct or resolve those exact fixture/fault outcomes;
  this stream does not duplicate that implementation.

