# ThemisCore manager transaction implementation plan

## Roadmap item

`src/transaction/ROADMAP.md`: P0 “Enlist ThemisCoreService operations in the manager transaction”.

## Constraints

- Preserve the dirty `develop` tree and unrelated work.
- Use the existing host-owned RocksDB, transaction manager, tenant, auth and policy authorities.
- Do not retain direct-storage CRUD, synthetic transactions or fallback success.
- Treat the legacy core transport as unsupported when the production host cannot compose its full security/storage dependencies.

## Implementation steps

1. Make `ThemisCoreServiceImpl` resolve every CRUD and batch request to one active manager-owned transaction and reject empty, malformed, unknown and finished IDs.
2. Route entity reads and mutations through `TransactionManager::Transaction` so tenant namespacing, OCC, indexes, history and transactional outbox coverage use the same RocksDB transaction.
3. Bind the core service to authenticated tenant/principal transaction ownership and exact collection policy grants.
4. Register the concrete core service in the production gRPC host only when the HTTP host owns the required auth, tenant and policy dependencies; otherwise report the core transport as unavailable.
5. Replace direct-RocksDB service tests with live gRPC, real-RocksDB coverage for read-your-writes, CRUD/batch commit and rollback, malformed/unknown/finished IDs, storage errors and reopen.
6. Build the focused server test target, run its CTest, and update the transaction roadmap/API/architecture source-of-truth documents.

## Acceptance

- No core CRUD/batch handler calls `RocksDBWrapper::put`, `get`, `del`, `beginTransaction`, or commit for a separate write transaction.
- Every core mutation and read uses the exact manager handle named by the request.
- Failed batch staging leaves no partial state.
- Production registration is ownership-complete or absent with an explicit unsupported-state diagnostic.
- Focused live-gRPC tests pass against real RocksDB.
