---
Author: "ThemisDB Team"
Created: "2026-07-27"
Last Updated: "2026-12-03"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# AQL DDL Implementation Roadmap

<!-- Status: [x] done | [~] in progress | [ ] open | [I] issue | [P] PR | [?] blocked -->

**Status:** ⚠️ PARTIAL — parser/executor prototype delivered; production catalog integration remains open
**Target Release:** v2.5.0 beta (production integration; original prototype target v2.0.0)
**Owner:** query module / Team B

---

## Executive Summary

DDL syntax and an in-memory executor path exist for **CREATE COLLECTION, DROP
COLLECTION, CREATE INDEX, DROP INDEX, CREATE VIEW, DROP VIEW**. The current
`DDLExecutor` owns a separate in-memory `SchemaRegistry`; it does not replace
the persisted `SchemaManager` or install indexes through the index managers.
Production AQL consumers also do not receive the metadata-to-AQL schema
snapshot adapter.

---

## Current State

| Feature | Status | Evidence |
|---------|--------|----------|
| CREATE COLLECTION | Prototype: in-memory registry only | `src/query/ddl_executor.cpp` + `include/query/ddl_executor.h` |
| DROP COLLECTION | Prototype: in-memory registry only | `src/query/ddl_executor.cpp` |
| CREATE INDEX (HASH, SKIPLIST, GEO, VECTOR, FULLTEXT) | Prototype: registry only; installed-index behavior not established | `src/query/ddl_executor.cpp` |
| DROP INDEX | Prototype: registry only; installed-index behavior not established | `src/query/ddl_executor.cpp` |
| CREATE VIEW | Prototype: in-memory registry only | `src/query/ddl_executor.cpp` |
| DROP VIEW | Prototype: in-memory registry only | `src/query/ddl_executor.cpp` |
| Parser token wiring (CREATE, DROP, COLLECTION, INDEX, VIEW, UNIQUE, SPARSE) | Implemented | `src/query/aql_parser.cpp` |
| DDL validation and conflict detection | Implemented for the in-memory registry path | `src/query/aql_mutation_validator.cpp` |
| Tests (32 cases) | In-memory registry behavior only; persistence/index convergence not covered | `tests/aql/` |

---

## Delivered Phases

### Phase 1: Parser Extension — ✅ COMPLETE (2026-07-22)
- [x] Added DDL tokens: CREATE, DROP, COLLECTION, INDEX, VIEW, UNIQUE, SPARSE, GEO, FULLTEXT, VECTOR
- [x] Extend `ASTNodeType` enum: `CreateCollectionNode`, `CreateIndexNode`, `CreateViewNode`, `DropNode`
- [x] Implement `parseCreateCollection()`, `parseCreateIndex()`, `parseCreateView()`, `parseDrop()`
- [x] AST structure for index types (HASH, SKIPLIST, GEO, VECTOR, FULLTEXT)

### Phase 2: Metadata & Catalog — ⚠️ IN-MEMORY PROTOTYPE
- [x] DDL execution entry points and collection/index/view registry
- [ ] Replace the separate in-memory catalog with direct composition against
  persisted `SchemaManager` and authoritative index operations (Target: v2.5.0 beta)
- [ ] Define restart, cache invalidation, and failure semantics for DDL state (Target: v2.5.0 beta)

### Phase 3: Execution & Validation — ⚠️ REGISTRY PATH DELIVERED
- [x] `DDLExecutor` prototype for in-memory collection/index/view mutations
- [x] Registry-level name and conflict checks
- [ ] Production execution against persisted schema and installed-index APIs (Target: v2.5.0 beta)

### Phase 4: Testing & Documentation — ⚠️ REGISTRY TESTS DELIVERED
- [x] 32 tests covering in-memory registry statement and error behavior
- [x] Header documentation (`include/query/ddl_executor.h`)
- [x] Wired into `release_critical` label in `tests/aql/CMakeLists.txt`
- [ ] RocksDB-backed DDL integration and restart/invalidation tests (Target: v2.5.0 beta)

---

## Production Readiness Checklist

- [x] All DDL keywords tokenise correctly
- [x] Parser generates correct AST for all DDL syntaxes
- [ ] DDLExecutor applies changes through persisted schema and authoritative index APIs
- [x] Conflict detection returns structured errors
- [x] 32 in-memory registry test cases are registered; persistence and
  cross-component behavior are not established by them
- [!] Backward compatibility with existing AQL consumers requires production-path
  integration evidence; registry-only tests do not establish it
- [ ] Security audit: ensure DDL cannot bypass collection-level permissions (Target: Q4 2026)
- [ ] Migration guide: documenting DDL vs. API-level collection management (Target: Q4 2026)

## Production Integration Follow-up

- [ ] Replace the query DDL `SchemaRegistry` as an independent authority with
  direct composition against persisted `SchemaManager` and authoritative
  index operations. Wire production AQL schema-aware consumers through one
  `SchemaManager::TableSchema` → `aql::CollectionMetadata` snapshot boundary
  with explicit generation/TTL semantics; do not add another service facade
  or treat descriptor PUT/PATCH as DDL or index installation. Through the
  actual AQL-to-RocksDB path, verify CREATE/DROP collection and index
  visibility in `SchemaManager`, query validation and index writes; verify
  plan/schema invalidation, process restart recovery, and explicit failure
  outcomes. Add integration tests for these cases; existing registry-only
  tests are insufficient. Coordinate descriptor authority with
  [`META-CONTRACT-03`](../metadata/ROADMAP.md#meta-contract-03-descriptor-authority-and-write-enforcement)
  (Target: v2.5.0 beta).

---

## Known Limitations

- Advanced DDL (ALTER COLLECTION, RENAME, schema migration) was outside the
  original v2.0.0 prototype scope and remains tracked in `src/query/ROADMAP.md`.
- Savepoint support for DDL-within-transaction not yet implemented.
- Distributed DDL (fan-out to all shards) not yet fully validated under concurrent load.

---

## References

- [AQL_V2_0_0_COMPLETE_ROADMAP.md](./AQL_V2_0_0_COMPLETE_ROADMAP.md) — Master v2.0.0 language standard roadmap
- [AQL_MUTATIONS_ROADMAP.md](./AQL_MUTATIONS_ROADMAP.md) — DML roadmap (foundation for DDL)
- `src/query/ddl_executor.cpp` — DDL executor implementation
- `include/query/ddl_executor.h` — Public DDL API
