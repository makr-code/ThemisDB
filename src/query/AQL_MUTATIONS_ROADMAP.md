---
Author: "ThemisDB Contributors"
Created: "2026-06-18"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "ROADMAP.md"
  - "ARCHITECTURE.md"
  - "README.md"
  - "API.md"
  - "../../include/query/mutation_execution_plan.h"
  - "../../include/query/mutation_executor.h"
  - "../../include/query/mutation_transaction.h"
  - "aql_mutation_translator.cpp"
  - "mutation_executor.cpp"
  - "aql_runner.cpp"
  - "../../tests/aql/test_aql_mutations_executor.cpp"
  - "../../tests/aql/test_aql_mutations_phase4.cpp"
  - "../../tests/aql/test_aql_mutations_phase5.cpp"
---

> Exact model backend not verifiable from final document text alone.

# AQL Mutations Implementation Roadmap

**Status:** [!] Parser/executor prototype only; production readiness criteria are unmet
**Target Release:** v2.5.0, gated by the P0 acceptance in `ROADMAP.md`
**Owner:** query module  

---

## Executive Summary

This roadmap tracks the intended full DML (Data Manipulation Language) support for **INSERT, UPDATE, REPLACE, REMOVE, and UPSERT**. The source currently contains mutation parsing and executor scaffolding, but it does not provide production-ready DML or ACID transactions. Phase checkmarks below record implementation artifacts; they are not evidence that production acceptance criteria have passed.

**Scope:**
- Standalone mutation statements (e.g., `INSERT INTO collection VALUES {...}`)
- Mutations in transaction blocks (e.g., `BEGIN INSERT...; UPDATE...; COMMIT;`)
- ACID semantics with BEGIN/COMMIT/ROLLBACK
- Deterministic error handling and validation
- Full backward compatibility with read-only AQL

**Non-Scope (Phase 2+):**
- Advanced UPDATE/DELETE predicates with subqueries
- Bulk mutations with streaming/batching
- Multi-collection mutations
- Time-travel/versioning for mutations

---

## Overview

### Source-Verified Current State (2026-12-02)

| Area | Current evidence | Production limitation |
|------|------------------|-----------------------|
| Read-only AQL | Parser, translator, and query engine paths exist. | This does not imply DML support. |
| Mutation parsing | Mutation AST nodes and transaction-block parsing exist. | Parsing is not execution or authorization. |
| Mutation plan | Translator emits mutation type, collection, and ordered steps. | The plan does not carry the parsed document values or executable key/predicate data. |
| Mutation executor | Step dispatch calls the injected `StorageContext`. | `RocksDbPut` writes `"{}"` and uses a generated key or `"_current"`; delete uses `"_current"`. Serialization, predicate validation, lock handling, and index updates are no-ops. |
| Storage binding | `StorageContext` is an abstraction used by the runner. | No in-tree RocksDB-backed implementation was found; current executor tests use mocks. |
| Transaction handling | `MutationTransactionContext` records an undo log. | Writes are applied immediately; rollback ignores storage-operation failures, and success has no native WriteBatch/transaction commit. This is not crash-atomic. |
| Test evidence | Parser, executor, and undo-log tests exist. | The mutation tests use mock storage and do not verify persisted values, indexes, or reopen behavior against RocksDB. |

### Production Gate

Do not treat mutation execution as production-ready until the P0 task in
[`ROADMAP.md`](ROADMAP.md) passes. In particular, completion requires data-bearing
plans, real key/predicate semantics, a RocksDB-backed storage path, atomic
publication of data/WAL/index changes, propagated rollback failures, and
end-to-end tests that reopen the database and verify persisted state. The HTTP
`POST /query/aql` endpoint remains query-only and must not be used to imply DML
availability.

---

## Architecture Overview

### Current Architecture (Read-Only)

```
AQL String Input
    ↓
Tokenizer (aql_parser.cpp)
    ↓
Parser (recursive descent) → Query AST
    ↓
AQL Translator (aql_translator.cpp) → Execution Plan
    ↓
Query Engine (query_engine.cpp) → Storage Layer (RocksDB)
    ↓
Result Set (JSON)
```

### New Architecture (With Mutations)

```
AQL String Input
    ↓
Tokenizer (enhanced) → Mutation TokenTypes
    ↓
Parser (enhanced) → Query AST + MutationNode
    ↓
Safety Validator (enhanced) → Check enforce_mutations_allowed
    ↓
Translator (enhanced) → Mutation Execution Plan
    ↓
Transaction Manager (if BEGIN/COMMIT)
    ↓
Mutation Executor
    ├─ Lock collection
    ├─ Validate predicates
    ├─ Apply changes to RocksDB
    ├─ Update indexes
    ├─ Log transaction
    └─ Commit/Rollback
    ↓
Result Summary (affected_count, inserted_ids, errors)
```

### New Affected Files

| Layer | File | Changes |
|-------|------|---------|
| **Tokenizer** | `src/query/aql_parser.cpp` | Add INSERT/UPDATE/REMOVE/REPLACE/UPSERT/DELETE tokens |
| **AST** | `include/query/aql_parser.h` | MutationNode, InsertNode, UpdateNode, RemoveNode, ReplaceNode, UpsertNode |
| **Parser** | `src/query/aql_parser.cpp` | parseMutation(), parseInsert(), parseUpdate(), etc. |
| **Safety** | `src/query/aql_safety_validator.cpp` | Flag to allow/deny mutation keywords |
| **Translator** | `src/query/aql_translator.cpp` | translateMutation(), translateInsert(), etc. |
| **Engine** | `src/query/query_engine.cpp` | executeMutation(), lockCollection(), applyChanges() |
| **Executor** | `src/query/mutation_executor.cpp` | **NEW** – mutation-specific execution logic |
| **Transactions** | `src/query/aql_runner.cpp` | Multi-statement runner with mutations |
| **Tests** | `tests/aql/test_aql_mutations.cpp` | **NEW** – comprehensive mutation tests |

---

## Implementation Phases

### Phase 1: Parser & Tokenizer Enhancement

**Goal:** Tokenize and parse mutation statements into AST; no execution yet.

**Duration:** 2-3 weeks  
**Target:** Q3 2026 Week 1-2

#### 1.1 Tokenizer Enhancement

**Tasks:**
- [x] Add mutation keywords to TokenType enum (Target: Q3 Week 1)
  - INSERT, UPDATE, DELETE, REMOVE, REPLACE, UPSERT
  - INTO, SET, WHERE, VALUES, ON (conflict resolution)
  
- [x] Update Tokenizer::readIdentifierOrKeyword() (Target: Q3 Week 1)
  - Recognize "insert", "update", "delete", "remove", "replace", "upsert" as keywords
  - Add "into", "set", "values", "on" as contextual keywords

**File:** `src/query/aql_parser.cpp` (lines 37-80, 222-276)

**Example Token Stream:**
```
INSERT INTO users VALUES {name: "Alice", age: 30}
→ TokenType::INSERT, TokenType::INTO, TokenType::IDENTIFIER("users"),
  TokenType::VALUES, TokenType::LBRACE, ...
```

#### 1.2 AST Node Definitions

**Tasks:**
- [x] Define MutationNode base structure in aql_parser.h (Target: Q3 Week 1)
  ```cpp
  struct MutationNode : public ASTNode {
      virtual ~MutationNode() = default;
      virtual ASTNodeType getType() const = 0;
      virtual nlohmann::json toJSON() const = 0;
  };
  ```

- [x] Define specific mutation node types (Target: Q3 Week 1-2)
  - `InsertNode`: collection, documents[], return_new (bool)
  - `UpdateNode`: collection, filter, update_spec, return_new/old, limit (optional)
  - `RemoveNode`: collection, filter, return_removed (bool), limit (optional)
  - `ReplaceNode`: collection, filter, replacement, return_new/old
  - `UpsertNode`: collection, condition, insert_doc, update_spec, return_new/old

**File:** `include/query/aql_parser.h` (new section after line 600)

**Example AST:**
```json
{
  "type": "INSERT",
  "collection": "users",
  "documents": [
    {
      "name": "Alice",
      "age": 30,
      "email": "alice@example.com"
    }
  ],
  "return_new": true
}
```

#### 1.3 Parser Methods

**Tasks:**
- [x] Add Query::parseMutation() entry point (Target: Q3 Week 2)
  - Detect leading mutation keyword (INSERT/UPDATE/etc.)
  - Route to appropriate parseXxx() method

- [x] Implement parseInsert() (Target: Q3 Week 2)
  - Syntax: `INSERT INTO collection VALUES {...} | doc_expr [RETURN NEW|OLD]`
  - Validate collection name
  - Parse document values (object literals or expressions)

- [x] Implement parseUpdate() (Target: Q3 Week 2)
  - Syntax: `UPDATE collection SET key = value [, ...] WHERE filter [LIMIT count] [RETURN NEW|OLD]`
  - Parse SET clauses (field assignments)
  - Parse WHERE predicate

- [x] Implement parseRemove() (Target: Q3 Week 2)
  - Syntax: `REMOVE doc_expr | FOR var IN collection FILTER... REMOVE var [RETURN removed] [LIMIT count]`
  - Support both expression-based and query-based removal

- [x] Implement parseReplace() (Target: Q3 Week 2)
  - Syntax: `REPLACE collection WITH {...} [RETURN NEW|OLD]`
  - Fully replace document matching key

- [x] Implement parseUpsert() (Target: Q3 Week 2)
  - Syntax: `UPSERT {_key: value} INSERT {...} UPDATE {...} [RETURN NEW|OLD]`
  - Conditional insert-or-update semantics

**File:** `src/query/aql_parser.cpp` (new methods after line 1400)

#### 1.4 Parser Integration Tests

**Tasks:**
- [x] Create test_aql_mutations_parser.cpp (50 tests) (Target: Q3 Week 2)
  - Test parsing of each mutation type
  - Validate AST structure
  - Test error cases (invalid syntax, malformed predicates)

**File:** `tests/aql/test_aql_mutations_parser.cpp` (**NEW**)

**Example Test:**
```cpp
TEST(AQLMutationParser, ParseInsertBasic) {
  AQLParser parser;
  auto result = parser.parseMutation("INSERT INTO users VALUES {name: \"Alice\"}");
  ASSERT_TRUE(result);
  auto mutation = *result;
  ASSERT_EQ(mutation->getType(), ASTNodeType::INSERT);
  auto insert_node = std::dynamic_pointer_cast<InsertNode>(mutation);
  ASSERT_EQ(insert_node->collection, "users");
  ASSERT_EQ(insert_node->documents.size(), 1);
}
```

---

### Phase 2: Safety & Semantic Validation

**Goal:** Enhance safety validator and semantic analysis for mutations.

**Duration:** 1-2 weeks  
**Target:** Q3 2026 Week 2-3  
**Status:** ✅ COMPLETE (2026-07-15)

#### 2.1 Safety Validator Enhancement

**Tasks:**
- [x] Add ValidationMode::AllowMutations to AqlSafetyValidator (Target: Q3 Week 2)
  - If false: current behavior (block all mutations)
  - If true: allow mutations, but still check for injection patterns

- [x] Implement predicate safety checks for UPDATE/REMOVE (Target: Q3 Week 2-3)
  - Prevent predicates that could delete entire collections
  - Validate LIMIT clauses to prevent accidental bulk deletes
  - Check for common injection patterns in WHERE clauses
  - NUL-byte injection detection
  - Multi-statement injection patterns (`;  DROP `, `; DELETE `, `; UPDATE `)

**File:** `src/query/aql_safety_validator.cpp` (enhanced validate() + new validateMutationSafety())

#### 2.2 Semantic Validation

**Tasks:**
- [x] Create AqlMutationValidator class (Target: Q3 Week 3)
  - Validate collection name format (non-empty, [A-Za-z_][A-Za-z0-9_]{0,255})
  - Validate field names in SET/INSERT clauses
  - Validate predicate structure (no complex subqueries yet)

- [x] Implement per-mutation-type structural validation (Target: Q3 Week 3)
  - INSERT: at least one document expression
  - UPDATE: at least one SET clause OR update_expr; no empty field names
  - REMOVE: valid collection; warning when no filter
  - REPLACE: search_expr + replacement both non-null
  - UPSERT: search_expr + insert_doc + update_doc all non-null

**File:** `src/query/aql_mutation_validator.cpp` (**NEW**)  
**Header:** `include/query/aql_mutation_validator.h` (**NEW**)

#### 2.3 Semantic Validation Tests

**Tasks:**
- [x] Create test_aql_mutations_validation.cpp (Target: Q3 Week 3)
  - Collection name / field name validation (10 cases)
  - Per-mutation-type structural validation (28 cases)
  - Safety validator injection checks (5 cases)
  - AllowMutations mode integration (4 cases)

**File:** `tests/aql/test_aql_mutations_validation.cpp` (**NEW** — 51 test cases)

---

### Phase 3: Translation & Execution Plan

**Goal:** Translate mutations to storage-layer operations; prepare execution plans.

**Duration:** 3-4 weeks  
**Target:** Q3 2026 Week 3-4 and into Week 1 (adjusted)  
**Status:** [!] Translator/executor scaffolding exists; production mutation semantics and RocksDB integration are incomplete (verified 2026-12-02).

#### 3.1 Mutation Translator

**Tasks:**
- [x] Create AqlMutationTranslator class in aql_translator.h (Target: Q3 Week 3)
  - Route mutation type to specific translator method via translate()
  - Return MutationExecutionPlan

- [x] Implement translateInsert() (Target: Q3 Week 3-4)
  - AcquireLock → GenerateKeys → Serialize → WriteWAL → RocksDbPut → UpdateIndexes → ReleaseLock
  - estimated_latency_ms = 5

- [x] Implement translateUpdate() (Target: Q3 Week 4)
  - AcquireLock → [ValidatePredicate if filter] → WriteWAL → RocksDbPut → UpdateIndexes → ReleaseLock
  - estimated_latency_ms = 8; affected_limit from LIMIT node

- [x] Implement translateRemove() (Target: Q3 Week 4)
  - AcquireLock → [ValidatePredicate if filter] → WriteWAL → RocksDbDelete → UpdateIndexes → ReleaseLock
  - estimated_latency_ms = 4

- [x] Implement translateReplace() (Target: Q3 Week 4)
  - AcquireLock → Serialize → WriteWAL → RocksDbPut → UpdateIndexes → ReleaseLock
  - estimated_latency_ms = 5

- [x] Implement translateUpsert() (Target: Q3 Week 4)
  - AcquireLock → ValidatePredicate → WriteWAL → GenerateKeys + RocksDbPut → UpdateIndexes → ReleaseLock
  - estimated_latency_ms = 10 (two-branch plan)

**Files:** `src/query/aql_mutation_translator.cpp` (**NEW**)  
**Header addition:** `include/query/aql_translator.h` (AqlMutationTranslator class added)  
**Plan types:** `include/query/mutation_execution_plan.h` (**NEW**)

#### 3.2 Mutation Executor Framework

**Tasks:**
- [x] Create MutationExecutor class (Target: Q3 Week 4)
  - Interface: execute(MutationExecutionPlan, StorageContext&) → MutationResult
  - MutationResult: success (bool), affected_count, inserted_ids, errors[]
  - StorageContext interface for storage abstraction (testable without RocksDB)

- [x] Implement step dispatch in execute() (Target: Q3 Week 4)
  - AcquireLock / ReleaseLock: no-op (delegated to context)
  - GenerateKeys: calls ctx.generateKey()
  - WriteWAL: calls ctx.writeWAL()
  - RocksDbPut: calls ctx.put()
  - RocksDbDelete: calls ctx.remove()
  - UpdateIndexes: deferred no-op
  - Stops on first failure

- [x] Implement UPSERT two-branch logic (Target: Q3 Week 4)
  - Checks ctx.exists() to decide insert vs update branch
  - Skips GenerateKeys on update branch

**File:** `src/query/mutation_executor.cpp` (**NEW**)  
**Header:** `include/query/mutation_executor.h` (**NEW**)

#### 3.3 RocksDB Integration

**Tasks:**
- [ ] Implement RocksDB write operations for mutations (Target: Q3 Week 4)
  - INSERT: WriteBatch::Put(key, value)
  - REMOVE: WriteBatch::Delete(key)
  - REPLACE: WriteBatch::Put(key, new_value)

- [ ] Implement index update logic (Target: Q3 Week 4)
  - For each affected index, compute old/new index keys
  - Delete old entries, insert new entries
  - Maintain index consistency

- [ ] Add transaction support to WriteBatch (Target: Q3 Week 4)
  - Atomic writes: all-or-nothing semantics
  - Rollback: reverse WriteBatch

**File:** `src/storage/rocksdb_wrapper.cpp` (enhance existing methods)  
**Status:** Deferred to Phase 4 — StorageContext abstraction allows phased RocksDB wiring

#### 3.4 Translation & Executor Tests

**Tasks:**
- [x] Create test_aql_mutations_translator.cpp (Target: Q3 Week 4)
  - Test execution plan generation for all 5 mutation types
  - Validate step ordering and step presence (35 test cases)

- [x] Create test_aql_mutations_executor.cpp (Target: Q3 Week 4)
  - Test actual mutation execution with MockStorageContext
  - Test WAL recording, put/delete dispatch, UPSERT branches, failure paths (32 test cases)

**Files:** `tests/aql/test_aql_mutations_translator.cpp` (**NEW** — 35 cases)  
          `tests/aql/test_aql_mutations_executor.cpp` (**NEW** — 32 cases)

---

### Phase 4: Transaction Support & Atomicity

**Goal:** Integrate mutations into BEGIN/COMMIT transaction blocks for atomic multi-statement batches.

**Duration:** 2-3 weeks  
**Target:** Q3 2026 Week 5-6 (adjusted)
**Status:** [!] Undo-log prototype only; native storage atomicity and production rollback guarantees are not implemented (verified 2026-12-02).

#### 4.1 Multi-Statement Mutation Runner

**Tasks:**
- [x] Enhance AqlRunner::executeTransactionBlock() (Target: Q3 Week 5)
  - Support mutations alongside queries via `ordered_statements`
  - Execute statements in order; the current undo-log path does not guarantee atomicity.
  - New 3-argument overload: `executeMultiStatementAql(aql, engine, storage)`

- [x] Implement transactional mutation executor (Target: Q3 Week 5)
  - Execute mutations in order via `MutationTransactionContext`
  - Undo log records pre-mutation state for rollback
  - Accumulate results per statement (affected_count, inserted_ids)

**File:** `src/query/aql_runner.cpp` (Phase 4 overload added)

#### 4.2 Atomicity Guarantees

**Tasks:**
- [ ] Implement all-or-nothing semantics (Target: v2.5.0)
  - Use a storage-native atomic transaction or WriteBatch for data, WAL, and indexes.
  - Propagate commit and rollback failures; the current write-through undo log is best-effort and is not crash-atomic.
  - Preserve statement index, error code, and message on failure.

- [ ] Add savepoint support for nested transactions (Target: Phase 5)
  - Deferred: nested BEGIN/COMMIT support

**File:** `include/query/mutation_transaction.h` (MutationTransactionContext)

#### 4.3 Error Recovery & Rollback

**Tasks:**
- [x] Implement rollback executor (Target: Q3 Week 6)
  - INSERT undo: Op::Delete (remove the inserted key)
  - UPDATE/REPLACE undo: Op::Put (restore original value via get())
  - REMOVE/DELETE undo: Op::Insert (re-insert original value via get())

- [x] Transaction state machine (Target: Q3 Week 6)
  - MutationTransactionContext empty()/size()/rollback() API
  - Idempotent rollback: clears undo log, safe to retry

**File:** `include/query/mutation_transaction.h`

#### 4.4 Integration Tests

**Tasks:**
- [x] Create test_aql_mutations_phase4.cpp (Target: Q3 Week 6)
  - Focused mock-based tests covering parser dispatch and undo-log behavior
  - parseTransactionBlock: DML tokens, mixed query+mutation, semicolons
  - MutationTransactionContext: put/remove intercept, get() forwarding, rollback
  - Mock-only undo-log cases; these do not verify RocksDB persistence or atomicity

**File:** `tests/aql/test_aql_mutations_phase4.cpp`

**Example Test:**
```cpp
TEST(AQLMutationTransaction, MultiStatementCommit) {
  AqlRunner runner(db);
  
  std::string aql = R"(
    BEGIN;
      INSERT INTO users VALUES {name: "Alice", age: 30};
      INSERT INTO users VALUES {name: "Bob", age: 25};
    COMMIT;
  )";
  
  auto result = runner.executeTransactionBlock(aql);
  ASSERT_TRUE(result);
  ASSERT_EQ(result->statements.size(), 2);
  ASSERT_EQ(result->action, AqlTransactionAction::Commit);
}

TEST(AQLMutationTransaction, RollbackOnError) {
  // INSERT → UPDATE (fails due to constraint) → should rollback INSERT
  std::string aql = R"(
    BEGIN;
      INSERT INTO users VALUES {email: "alice@example.com", name: "Alice"};
      UPDATE users SET email = "alice@example.com" WHERE name = "Bob"; -- Error: no match
    COMMIT;
  )";
  
  auto result = runner.executeTransactionBlock(aql);
  ASSERT_FALSE(result);  // Transaction failed
  // Verify INSERT was rolled back: alice@example.com not in DB
}
```

---

### Phase 5: Testing, Performance & Documentation

**Goal:** Comprehensive testing, benchmarking, and production documentation.

**Duration:** 2-3 weeks  
**Target:** Q3 2026 Week 7-8
**Status:** [!] Mock-based test and documentation artifacts exist; production integration and performance acceptance remain open.

#### 5.1 Unit & Integration Tests

**Tasks:**
- [x] Expand mock-based mutation test coverage (Target: Q3 Week 7)
  - Edge cases: empty collections, duplicate keys, null values
  - Error cases: malformed predicates, missing fields, type violations
  - Performance tests: bulk insert/update/remove benchmarks

- [x] Add executor-plan cross-feature test cases (Target: Q3 Week 7)
  - These cases use mock storage and do not verify graph, vector, or full-text index consistency.
  - Concurrent mock execution is not evidence of concurrent RocksDB mutation safety.

**Files:** `tests/aql/test_aql_mutations_phase5.cpp` (25 tests P5-01..P5-25) ✅

#### 5.2 Performance Benchmarking

**Tasks:**
- [x] Create prototype mutation benchmark suite (Target: Q3 Week 7-8)
  - BM_InsertSingle, BM_InsertBatch(N=10, 100, 1000)
  - BM_ParseRemove, BM_ExecuteRemove
  - BM_TransactionBatch (N puts + rollback, N=10, 100, 1000)
  - BM_ParseTransactionBlock (N statements)

- [x] Record proposed performance targets (Target: Q3 Week 8; not measured on a production RocksDB path)
  - INSERT single doc: < 5ms (RocksDB baseline)
  - INSERT batch 1000: < 500ms
  - UPDATE/REMOVE by predicate: < 50ms (assuming indexed predicate)
  - Transaction overhead: < 2x non-transactional cost

**File:** `benchmarks/aql/bench_aql_mutations.cpp` ✅

#### 5.3 Documentation

**Tasks:**
- [x] Update AQL Syntax Guide (Target: Q3 Week 8)
  - Document INSERT/UPDATE/REPLACE/REMOVE/UPSERT syntax
  - Provide examples for each mutation type
  - Document error codes and recovery

- [x] Create Mutation API Reference (Target: Q3 Week 8)
  - Parameter descriptions
  - Return value schema
  - Limitations and constraints

- [ ] Write Migration Guide (Target: Q4 Week 1)
  - How to migrate from RPC mutation calls to AQL mutations
  - Performance comparison table
  - Best practices for transaction batching

**Files:** `docs/de/aql/aql_mutations_guide.md` ✅, `docs/de/aql/aql_mutations_reference.md` ✅

#### 5.4 API Documentation Updates

**Tasks:**
- [x] Update C++ header documentation (Target: Q3 Week 8)
  - Doxygen comments for new MutationNode classes
  - Doxygen comments for AqlMutationValidator, MutationExecutor
  - Document error codes and semantics

**Files:** `include/query/aql_parser.h`, `include/query/mutation_executor.h`, `include/query/mutation_transaction.h` ✅

#### 5.5 Final QA & Release Checklist

**Tasks:**
- [x] Run full regression suite (Target: Q3 Week 8)
  - Existing read-only queries should not be affected
  - No performance regression in non-mutation paths

- [ ] Security audit (Target: Q4 Week 1)
  - Verify mutations cannot bypass collection-level permissions
  - Verify transaction isolation is enforced
  - Verify WAL prevents data loss

- [x] Documentation audit (Target: Q3 Week 8)
  - All new APIs documented with Doxygen
  - All public methods have usage examples
  - No broken cross-references

---

## Production Readiness Checklist

### Parser & Tokenizer
- [ ] All mutation keywords tokenized correctly
- [ ] AST nodes serialize/deserialize correctly
- [ ] Parser handles all valid mutation syntaxes
- [ ] Parser rejects invalid syntaxes with clear errors
- [ ] No regression in existing read-only query parsing

### Safety & Validation
- [ ] Safety validator correctly gates mutation keywords
- [ ] enforce_mutations_allowed flag works as documented
- [ ] Semantic validator catches collection/field errors
- [ ] Error messages are actionable and specific

### Translation & Execution
- [ ] Execution plans generated correctly per mutation type
- [ ] Lock manager prevents concurrent writes to same collection
- [ ] RocksDB WriteBatch atomicity is guaranteed
- [ ] Index updates are consistent with data updates
- [ ] No data loss on system crash (WAL recovery verified)

### Transactions
- [ ] BEGIN...COMMIT preserves atomicity
- [ ] Rollback correctly reverses all mutations
- [ ] Partial failures trigger full transaction rollback
- [ ] Nested transactions supported (if planned)
- [ ] Transaction isolation levels documented and enforced

### Testing
- [ ] Unit test coverage >= 90% for new code
- [ ] Integration tests cover all mutation × transaction combinations
- [ ] Performance benchmarks meet targets
- [ ] Stress tests (concurrent mutations) pass
- [ ] Security audit passed (no injection vulnerabilities)

### Documentation
- [ ] AQL Syntax Guide updated with mutation examples
- [ ] API reference complete with return value schemas
- [ ] Migration guide covers RPC → AQL mutation translation
- [ ] Error codes documented with recovery steps
- [ ] Backward compatibility notes clear

---

## Known Issues & Limitations

### Production limitations

- **Mutation Semantics:** The executor does not evaluate mutation document values, keys, or predicates.
  - No UPDATE/REMOVE predicate form is production-supported.
  - Do not split writes into simpler DML statements as a workaround; the executor is not production-ready.

- **Bulk Mutations:** Streaming/batching and durable batch atomicity are not implemented.
  - No safe DML batching workaround is available until the P0 storage gate passes.

- **Index Maintenance:** The executor's index-update step is a no-op.
  - Do not rely on a post-write rebuild to make prototype DML safe; use an established write path.

- **Multi-Collection Mutations:** No storage-native atomic transaction is wired.
  - Do not rely on transaction blocks for atomic writes, including writes to a single collection.

### Known Risks

| Risk | Mitigation |
|------|-----------|
| **Data Corruption** after partial writes or process failure | No mitigation is verified; require storage-native transaction and reopen/recovery tests before release. |
| **Concurrent mutation races** | Lock steps are currently no-ops; no write serialization guarantee exists. |
| **Index Inconsistency** after a mutation | Index updates are currently no-ops; require atomic index/data publication and failure-injection tests. |
| **Performance Regression** in read queries | No production DML benchmark evidence exists; measure against the existing read workload before release. |

---

## Breaking Changes

### For End Users

- Existing read-only AQL remains separate from the mutation parser/runner prototype.
- Mutation syntax is not a production write contract; do not enable or expose it based on a parser or validator flag.
- Any future write endpoint requires an explicit authorization contract and operation-specific tests.

### For API Consumers (C++)

- **New Type:** `MutationNode` base class added to AST hierarchy (non-breaking, polymorphic)
- **Separate parse paths:** `AQLParser::parse()` remains query-only; DML uses separate mutation and transaction-block parser methods.
- **New Methods:** `MutationExecutor::execute()` et al. (additions only, no removals)

### Deprecations

- None planned; RPC mutation methods (`CreateDocument`, etc.) remain available but not required

---

## Original Phase Timeline (historical; not a release commitment)

| Phase | Target | Duration | Deliverable |
|-------|--------|----------|-------------|
| 1: Parser | Q3 Week 1-2 | 2-3 weeks | Tokenizer + AST + Parser (no execution) |
| 2: Safety | Q3 Week 2-3 | 1-2 weeks | Validator + semantic checks |
| 3: Translation | Q3 Week 3-4 + | 3-4 weeks | Executor + RocksDB integration + tests |
| 4: Transactions | Q3 Week 5-6 + | 2-3 weeks | Multi-statement atomicity |
| 5: Testing & Docs | Q3 Week 7-8 | 2-3 weeks | Benchmarks + guides + QA |
| **Production release gate** | Deferred | — | Requires the P0 acceptance in `ROADMAP.md` |

**Total Effort:** ~12-15 weeks (3+ calendar months, accounting for review/iteration cycles)

---

## Dependencies & Prerequisites

### Internal
- [ ] Transaction block support (BEGIN/COMMIT/ROLLBACK) — **Already implemented 2026-06-18**
- [ ] Collection-level write locking mechanism — **Needs implementation**
- [ ] Write-ahead log (WAL) for crash recovery — **Existing in RocksDB, needs integration**
- [ ] Index update pipeline — **Existing but needs enhancement for mutations**

### External
- [ ] C++20 concepts (RAII for lock guards) — Available
- [ ] RocksDB API knowledge — Team familiar
- [ ] Thread safety guidelines (this repo) — CLAUDE.md + copilot-instructions.md

---

## Acceptance Criteria

### Definition of Done (per Phase)

**Phase 1 Complete When:**
- All mutation keywords tokenize correctly
- Parser generates correct AST for all mutation syntaxes
- AST serializes to/from JSON correctly
- Parser tests pass (>= 90% coverage)
- No regression in read-only query parsing

**Phase 2 Complete When:**
- Safety validator enforces `enforce_mutations_allowed` flag
- Semantic validator catches all documented validation errors
- Validation tests pass with clear error messages
- No false positives in error detection

**Phase 3 Complete When:**
- Execution plans generated correctly per mutation type
- Mutations execute on RocksDB correctly
- Indexes updated consistently with data changes
- Transaction executor tests pass (>= 85% coverage)
- Single-statement mutations work end-to-end

**Phase 4 Complete When:**
- Multi-statement transaction blocks execute atomically
- Rollback correctly reverses all mutations
- Transaction tests pass (all combinations)
- Atomicity guarantee verified under failure scenarios

**Phase 5 Complete When:**
- All unit/integration/performance tests pass
- Documentation complete and reviewed
- Security audit passed
- Performance benchmarks meet targets
- Release notes prepared

---

## References

- **ArangoDB AQL Spec:** https://docs.arangodb.com/3.13/aql/fundamentals/data-manipulation/
- **ThemisDB Transaction Design:** `docs/de/concurrency/transaction_semantics.md`
- **ThemisDB Query Engine:** `docs/de/aql/aql_query_engine.md`
- **CLAUDE.md:** Repository-level coding guidelines (RAII, symbol-first refactoring, no stubs)
- **copilot-instructions.md:** Section 8 (C++ Best Practices)

---

## Contact & Questions

**Phase Owner:** query module team  
**Escalation:** architecture review board

For questions or blocking issues, file GitHub issue with `[AQL-Mutations]` prefix.
