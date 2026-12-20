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

Execution remains blocked on real JDBC interoperability and durable
multi-statement transactions. The checked-in capability manifest records
provider-backed DDL, prepared DML, bounded relational SELECT, and synthetic
PostgreSQL frame/Describe behavior verified by the focused socket CTest. These
tests are protocol evidence, not proof that a real PostgreSQL JDBC driver can
complete authentication, prepare, Describe, bind and transact against the
listener. The existing TPC-C/YCSB Lite binaries must not be published as
BenchBase-compatible or official reference results. No BenchBase run may start
until both `jdbc_interoperability` and `transaction_semantics` are
independently verified.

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
6. [blocked] Prove durable multi-statement commit, rollback, abort state and restart
   persistence; BEGIN/COMMIT/ROLLBACK currently fail closed.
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
