---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-20"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "benchmark-reference-workloads"
---

# BenchBase Reference Workloads

This directory defines the intended ThemisDB integration point for the
upstream [BenchBase](https://github.com/cmu-db/benchbase) JDBC framework.
The supported workload names are `tpcc`, `ycsb`, and `smallbank`.

## Current Status

Execution remains blocked on real JDBC interoperability, PostgreSQL binary
formats and full transaction semantics. The checked-in capability manifest
records provider-backed DDL, prepared DML, bounded relational SELECT and
bounded multi-statement transaction mechanics verified by the focused socket
CTest, but `transaction_semantics` remains false. The canonical predicate
implementation is not complete SSI: a delayed write after an earlier predicate
transaction has committed is not rejected in every write-skew history. The
PostgreSQL compatibility adapter therefore admits only one explicit
SERIALIZABLE transaction at a time, rejects a second overlapping BEGIN, and
returns retryable SQLSTATE `40001` for autocommit INSERT/UPDATE/DELETE from
another PostgreSQL session while the explicit transaction is active.
Autocommit SELECT remains available, and blocked DML is not mutated and may be
retried after rollback or commit. This is a conservative bounded protocol
behavior, not full SERIALIZABLE proof.
The PostgreSQL path is an opt-in compatibility transport backed by AQL-independent
RocksDB, SecondaryIndex and TransactionManager providers; AQL remains canonical,
and the adapter does not define complete PostgreSQL compatibility. These tests
are provider/protocol evidence, not proof that a real PostgreSQL JDBC driver
can complete authentication, prepare, Describe, bind and transact against the
listener.
The existing TPC-C/YCSB Lite binaries must not be published as
BenchBase-compatible or official reference results. No BenchBase run may start
until both `jdbc_interoperability` and `transaction_semantics` are
independently verified.

Explicit compatibility transactions use the canonical TransactionManager at
SERIALIZABLE. Table-prefix scans merge own staged INSERT/UPDATE/DELETE values
with the transaction snapshot and track conservative predicate ranges. CTest
evidence covers own-write reads, non-unique/unique/composite secondary-index
maintenance and rollback state, cross-session precommit invisibility, commit
and database-reopen persistence, rollback absence, ignored statements after an
error, DDL rejection inside BEGIN, conservative rejection of overlapping
SERIALIZABLE BEGIN, the no-mutation autocommit DML admission gate, and
disconnect/listener-stop rollback. Session transaction
state is mutex-protected for stop/cleanup races with multiple listener workers.
Successful local manager commit establishes local RocksDB behavior for the
configured deployment; it is not a full-SSI, replica-ack or
power-loss-durability claim.

OID-0 bind values are inferred from column/operator context before text
conversion, and Describe(S) returns those inferred PostgreSQL OIDs. DDL
metadata is published only after physical UNIQUE/index creation succeeds;
failed CREATE INDEX can be retried after its underlying condition is fixed.
This ordered-publication behavior is not crash-atomic DDL. Direct provider
arithmetic/temporal/FK tests remain provider evidence rather than protocol
evidence. Binary formats remain blocked.

`run_benchbase.py` is fail-closed:

- all capability entries must be `verified: true`;
- suite status must be `verified`;
- the BenchBase JAR must match an explicitly supplied SHA-256;
- the upstream revision must be recorded;
- unsupported transaction lists and malformed XML are rejected;
- generated configurations containing credentials are temporary and removed;
- failed BenchBase processes do not publish a completed run manifest.

## Required Production Gates

1. Start one production-owned PostgreSQL wire listener on a configured port.
2. [verified for synthetic frames] Prove fragmented/coalesced startup,
   simple-query, extended Parse/Bind/Describe/Execute and error-to-Sync
   framing. Real PostgreSQL JDBC completion remains a separate gate.
3. [verified] Execute bounded BenchBase `CREATE TABLE`/index setup through the
   listener with persisted schema and index metadata after physical index
   success. This does not establish crash-atomic DDL.
4. [verified] Execute prepared INSERT/UPDATE/DELETE with row-count semantics.
5. [verified] Execute the admitted relation-complete SELECT subset used by the
   workloads, including joins, ordering, aggregates and result types.
6. [bounded mechanics verified; full capability blocked] Prove multi-statement
   commit, rollback, abort state, restart/reopen persistence, index state,
   cross-session visibility and disconnect/shutdown rollback. The canonical
   manager still lacks full SSI, so the adapter conservatively rejects
   overlapping explicit SERIALIZABLE sessions and this gate remains false.
7. [blocked] Verify a real upstream BenchBase/PostgreSQL JDBC run, separately
   from synthetic socket framing and Describe tests.
8. [blocked] Add PostgreSQL binary parameter/result format interoperability;
   current admission remains text-only.
9. Add TPC-C consistency checks, YCSB readback and SmallBank balance
   invariants before accepting throughput.

## Planned Invocation

Set credentials only in the process environment:

```powershell
$env:THEMIS_BENCHBASE_PASSWORD = "..."
python benchmarks\benchbase\run_benchbase.py tpcc `
  --jar F:\BenchBase\benchbase.jar `
  --expected-jar-sha256 <sha256> `
  --benchbase-revision <commit> `
  --jdbc-url "jdbc:postgresql://127.0.0.1:5432/benchbase?sslmode=disable" `
  --username bench `
  --output-dir F:\ThemisDBBuildArtifacts\benchbase\tpcc
```

Until every capability has independently reviewed evidence, this command exits
with an error before starting Java. A `--plan-only` invocation validates the
templates and prints the intended command without executing the benchmark or
requiring a password environment variable.

## Evidence

Templates are derived from the official BenchBase PostgreSQL configuration
shape for TPC-C, YCSB and SmallBank. They are inputs to a future measured run,
not evidence of compatibility. Each accepted run must retain:

- BenchBase revision and JAR SHA-256;
- ThemisDB revision/build and server configuration;
- rendered template hash, scale, terminals, duration and rate;
- upstream workload output and consistency/error results;
- host, database, resource and durability manifest data.

Exact model backend not verifiable from final document text alone.
