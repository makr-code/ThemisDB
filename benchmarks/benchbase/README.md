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

The bounded protocol implementation now covers JDBC-required binary Bind and
DataRow formats for bool, int2/int4/int8, float4/float8, numeric,
text/varchar, date and timestamp. The focused production-listener CTest
exercises every admitted OID and NULL. A repository-owned Java smoke uses an
externally pinned upstream PostgreSQL JDBC JAR and the same `PostgresSession`
through an in-process-composed listener fixture. No JDBC artifact is vendored
or downloaded by the repository. The checked-in `jdbc_interoperability`
capability is verified by a bounded smoke with PostgreSQL JDBC 42.7.8; full
BenchBase workload and transaction semantics remain blocked.

Full BenchBase execution remains blocked on an upstream workload run and full
transaction semantics. The checked-in capability manifest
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
and the adapter does not define complete PostgreSQL compatibility. These tests are provider/protocol evidence unless the Java/PostgreSQL-JDBC
harness has produced a passing manifest for an explicitly supplied revision
and JAR hash.
The existing TPC-C/YCSB Lite binaries must not be published as
BenchBase-compatible or official reference results. No full BenchBase run may
start until both `jdbc_interoperability` and `transaction_semantics` are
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
evidence. Binary formats are admitted only for the explicitly tested OID set.

`run_benchbase.py` is fail-closed:

- full runs require all capability entries to be `verified: true` and suite
  status `verified`; bounded `--smoke` uses the narrower runtime JDBC evidence
  contract documented below;
- the BenchBase JAR must match an explicitly supplied SHA-256;
- the upstream revision must be recorded;
- unsupported transaction lists and malformed XML are rejected;
- generated configurations containing credentials are temporary and removed;
- failed BenchBase processes do not publish a completed run manifest.

The opt-in `--smoke` mode is narrower than full BenchBase compatibility. It
admits only YCSB, one terminal, scale factor 1, at most five measurement
seconds and 100 load records, with only `ReadRecord` executed. It still runs
all three upstream phases (`--create`, `--load`, `--execute`), verifies
nonempty result artifacts, and requires a passed JDBC smoke manifest. The
checked-in `transaction_semantics` capability deliberately remains false; the
smoke is not a full transaction or performance claim.

## Required Production Gates

1. Start one production-owned PostgreSQL wire listener on a configured port.
2. [verified for synthetic frames] Prove fragmented/coalesced startup,
   simple-query, extended Parse/Bind/Describe/Execute and error-to-Sync
   framing. The bounded real PostgreSQL JDBC completion gate passed separately.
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
7. [JDBC verified; BenchBase execution-gated] The pinned real JDBC smoke
   passed. The tiny upstream YCSB create/load/execute run still requires its
   externally pinned BenchBase artifact.
8. [verified by focused socket CTest] PostgreSQL binary parameter/result
   interoperability for every admitted JDBC OID.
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

For the bounded smoke, provision the PostgreSQL JDBC and BenchBase JARs
externally and run the one-step owned-output gate. The gate starts the pinned
server on an isolated data directory, runs JDBC against its live endpoint, and
then runs BenchBase against the same verified endpoint:

```powershell
pwsh -NoProfile -File tools\ci\run_postgres_jdbc_benchbase_gate.ps1 `
  -ServerBinary F:\build\bin\themis_server.exe `
  -ServerConfig F:\build\config.json `
  -ExpectedServerSha256 <server-sha> `
  -ExpectedServerConfigSha256 <config-sha> `
  -ServerSourceRevision <full-git-sha> `
  -PostgresPort 5432 `
  -JdbcDriverJar F:\external\postgresql.jar `
  -JdbcDriverSha256 <driver-sha> `
  -JdbcDriverRevision <driver-revision> `
  -BenchBaseJar F:\BenchBase\benchbase.jar `
  -BenchBaseSha256 <benchbase-sha> `
  -BenchBaseRevision <revision> `
  -OutputDirectory F:\ThemisDBBuildArtifacts\jdbc-benchbase-smoke
```

The manual workflow
`.github/workflows/postgres-jdbc-benchbase-smoke.yml` is restricted to
self-hosted Windows and accepts these paths/hashes as explicit dispatch
inputs. It never downloads either external artifact.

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
