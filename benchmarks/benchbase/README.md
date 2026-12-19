---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-19"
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

Execution is deliberately blocked. The checked-in capability manifest does
not yet prove a production PostgreSQL listener, framed PostgreSQL protocol,
provider-backed DDL/DML, complete relational SELECT execution, or durable
transaction semantics. The existing TPC-C/YCSB Lite binaries must not be
published as BenchBase-compatible or official reference results.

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
2. Prove fragmented and coalesced startup, simple-query and extended-protocol
   frames with a real PostgreSQL JDBC driver.
3. Execute BenchBase `CREATE TABLE`/index setup through the listener.
4. Execute JDBC prepared INSERT/UPDATE/DELETE with row-count semantics.
5. Execute relation-complete SELECTs used by all three workloads, including
   joins, ordering, aggregates and result types.
6. Prove commit, rollback, abort state and restart persistence.
7. Add TPC-C consistency checks, YCSB readback and SmallBank balance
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
