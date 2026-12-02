---
Author: "ThemisDB Team"
Created: "2026-08-02"
Last Updated: "2026-12-02"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "benchmarks/importers/bench_importers_release_gates.cpp; benchmarks/importers/bench_importer_throughput.cpp; benchmarks/importers/CMakeLists.txt"
Related_Reference: "makr-code/ThemisDB#7353"
---

> Creation-date note: Original creation date is not recorded in the available checkout; the front-matter `Created` date is a metadata placeholder, not independently verified.

> Exact model backend not verifiable from final document text alone.

# PERFORMANCE_EXPECTATIONS - src/importers

> Thresholds below are target labels declared by benchmark sources. They are
> not current measured results, computed p99 values, or enforced release gates.
> On 2026-10-31 both benchmark sources were compiled directly with GCC 13.3.0
> and run with Google Benchmark 1.8.3 on a 4-vCPU runner. The benchmark library
> reported that it was built as DEBUG. These exploratory runs use synthetic or
> in-memory work; they do not establish production performance or threshold
> compliance. See [`BUILD_STATUS.md`](./BUILD_STATUS.md).

## Scope

- Module: src/importers
- This file maps source-declared performance targets and benchmark scenarios; it
  does not itself enforce gates or record run results.

## Benchmark Reference

- Phase 5 Release Gates (Phase 5 — Performance and Hardening):
  - benchmarks/importers/bench_importers_release_gates.cpp (IMRG-01..IMRG-06, primary gates)
  
- Legacy/Extended benchmarks (historical reference):
  - benchmarks/importers/bench_importer_throughput.cpp (mock/synthetic scan and helper scenarios)

## Specific Expectations

| Target ID | Expectation | Benchmark case |
|---|---|---|
| IMPP-1 | Synthetic PostgreSQL-like dump scan (counts INSERT statements and COPY declarations, not individual COPY data rows) | BM_Importer_Postgres |
| IMPP-2 | Synthetic SQLite-like dump scan over generated dump text | BM_Importer_Sqlite |
| IMPP-3 | Synthetic MongoDB NDJSON and JSON-array payload line scans | BM_Importer_MongoNdjson, BM_Importer_MongoJsonArray |
| IMPP-4 | Synthetic MySQL-like dump scan over generated dump text | BM_Importer_Mysql |
| IMPP-5 | Generated Kafka JSON payload parsing | BM_Importer_KafkaJsonParse |
| IMPP-6 | In-memory conflict-resolution parity check over generated row IDs; this does not invoke `ConflictResolver` | BM_Importer_ConflictResolve |

These are not connector execution benchmarks: PostgreSQL/SQLite/MySQL and
Mongo cases scan generated text rather than invoking the production importer.

## Source-declared target labels (IMRG-01..IMRG-06)

### Benchmark-source target labels

| Gate ID | Expectation | Threshold | Measurement | Benchmark |
|---|---|---|---|---|
| GATE-IMRG-01 | CSV row parse throughput | ≥5M rows/s | throughput | BM_IMRG01_CsvRowParse |
| GATE-IMRG-02 | Schema validation latency | p99 ≤50µs | latency | BM_IMRG02_PerRowSchemaValidation |
| GATE-IMRG-03 | Duplicate key check latency | p99 ≤100µs | latency | BM_IMRG03_DuplicateKeyCheck |
| GATE-IMRG-04 | Row buffer commit latency | p99 ≤5ms RT | latency (RealTime) | BM_IMRG04_RowBufferCommit |
| GATE-IMRG-05 | Import quota check latency | p99 ≤50µs | latency | BM_IMRG05_ImportQuotaCheck |
| GATE-IMRG-06 | Schema evolution check latency | p99 ≤200µs | latency | BM_IMRG06_SchemaEvolutionCheck |

**Source configuration:** seed constant 42; five benchmark repetitions; 200
explicit warmup calls in each body; in-memory/mock work. The source does not
calculate p99 or contain threshold assertions.

## Validation

Correctness and degraded-state gates are release prerequisites, separate from
throughput:

- build and run
  `module_importers_test_importers_flatfile_validation_focused_focused`;
- require pass results for invalid configuration, absent sink, zero batch size,
  unsupported Parquet capability, CSV width mismatch, mapping collisions, and
  callback-stop partial progress;
- treat any result that reports imported rows after an invalid/degraded
  precondition as a release blocker.

- Phase 5 Release Gates (IMRG-01..IMRG-06):
  - A target is evaluated only after running the corresponding binary and retaining
    its output, toolchain/build profile, and machine context.
  - Source labels and repeated runs alone do not define a pass/fail threshold.
  - Only the duplicate-key gate uses the seed constant for generated key selection;
    do not infer a benchmark-wide seeded data generator.
  - The 2026-10-31 standalone run completed all six cases, but its DEBUG
    Google Benchmark library and small repetition count make it unsuitable as
    release-profile or p99 evidence.
  - A v2.5.0 performance sign-off additionally requires five independent
    Release-profile runs, retained JSON output, compiler/build/hardware
    metadata, error counts, and p50/p95/p99 values. Connector throughput remains
    unclaimed until a named end-to-end workload invokes production importer I/O
    rather than the current in-memory helpers.
  
- Historical IMPP-1..IMPP-7 references from earlier versions are not treated as
  current cases; use only symbols present in the benchmark sources above.

## Source References (not evidence of a passing run)

### IMRG target cases
- Verified benchmark source:
  - benchmarks/importers/bench_importers_release_gates.cpp
- Source-declared benchmark cases: IMRG-01..IMRG-06 (6 cases)
  - CSV parser, schema validator, dedup checker, row commit, quota check, schema evolution check
  - All six use in-memory/mock work; the seed constant is used for duplicate-key selection
- Status: implemented benchmark cases; the 2026-10-31 standalone run is
  exploratory only. No threshold enforcement or production performance claim
  is established by the source or that run.

### Throughput benchmark cases
- Verified benchmark sources:
  - benchmarks/importers/bench_importer_throughput.cpp
- Verified mapping surfaces:
  - PostgreSQL, SQLite, Mongo, MySQL, Kafka, and conflict-resolution throughput scenarios
  - process import/export/list helper benchmark scenarios are not in this
    importer benchmark source; TODO: identify a current primary source before
    documenting such cases.