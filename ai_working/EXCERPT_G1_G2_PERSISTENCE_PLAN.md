# Excerpt G1/G2 persistence slice plan

## Scope

- Add a trusted-server-only adapter for the version-1 knowledge base aggregate.
- Store base/profile as one JSON entity row and durable idempotency state through
  `TransactionManager` optimistic transactions.
- Reuse `TenantEntityOperationService` exact-grant authorization and commit
  fences for writes; expose no transport route and make no source-rights claim.

## Acceptance

- Create, coherent read, and expected-logical-revision replace use real RocksDB
  transactions; base/profile are never separate rows.
- Safe results distinguish success/replay, conflict, invalid/corrupt data,
  definite no-commit, and unknown commit.
- Real TransactionManager/RocksDB tests cover shape, conflict/update,
  idempotency, and reopen/retry.
- Keep `themis_excerpt` standalone; register only server adapter and focused
  integration test in root CMake. Update Excerpt source docs/roadmap and Wiki.

## Validation

- Resolve transaction and server source behavior from declarations/implementation.
- Use available C++ language service; fall back to source inspection if symbol
  reference support is unavailable.
- Build and run the focused Windows test target if the configured toolchain and
  dependencies are available.
