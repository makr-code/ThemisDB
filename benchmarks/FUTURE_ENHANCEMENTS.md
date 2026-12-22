# FUTURE_ENHANCEMENTS

## benchmarks

### Scope
- Ausbau des wissenschaftlichen Evaluations-Frameworks für langfristige Trendanalysen und strengere Release-Governance.
- Erweiterung der Evidenzbasis für Performance-, Qualitäts-, Stabilitäts- und Kostenentscheidungen.

### Design Constraints
- Backward-kompatibel: bestehende Benchmark-Skripte und Reports dürfen nicht brechen.
- Determinismus: seeded Auswertung muss bei identischem Input identische Statistik liefern.
- Revisionssicherheit: Reports und Ticket-Artefakte müssen unveränderlich archiviert werden können.

### Required Interfaces
- `benchmarks/scripts/scientific_evaluation_framework.py --input --output [--tickets-output]`
- JSON-Verträge:
  - Input: `baseline_freeze`, `experiments[]`, `metric`, `hypothesis`, `scenario`
  - Output: `summary`, `results[]`, `regression_tickets[]`
- CI-Gate Interface: Exit/Policy basierend auf `summary.gate_violations`.

### Implementation Notes
- Historische Report-Aggregation (rolling windows: 7/30/90 Tage) in separatem Aggregator ergänzen.
- Performance-Budget-Policies pro Subsystem zentral in versionierter Konfigurationsdatei verwalten.
- Ticket-Dispatcher an echte Tracker-Schnittstelle (GitHub Issues/Jira) anbinden, ohne Core-Auswertung zu koppeln.
- Wave-6-Suite (`ci_wave6_release_candidate_experiments.json`) um zusätzliche Degradation-Profile erweitern (Netzwerklatenz + partielle Ausfälle + Ressourcenkappung).
- W3-Suite (`wave3_benchmark_suite.py`) um automatische Baseline-Promotion pro Branch (`develop/community`) erweitern.

### Test Strategy
- Unit-Tests für neue Statistikpfade (Bootstrap/Permutation) mit deterministischen Seeds.
- Contract-Tests für Input-/Output-Schema und Rückwärtskompatibilität.
- Integrations-Tests für CI-Gating inkl. Ticketerzeugung bei Budgetverletzungen.
- W3-spezifische Tests für Profil-Lademechanik, p50/p95/p99-Berechnung, Guardrail-Breach/Pass-Entscheidungen beibehalten.

### Performance Targets
- Statistische Auswertung für 10 Experimente mit je 2×1000 Samples in <= 120s auf Standard-CI-Runner.
- Deterministische Reproduzierbarkeit: Delta der Kernmetriken zwischen Wiederholungen <= 1e-9 bei identischem Seed/Input.
- Wave-6-Final-Gates: `summary.wave6_gate_violations == 0` für release-kritische RC-Runs.

### Security / Reliability
- Strikte Validierung aller numerischen Inputs (NaN/Inf, negative Größen, fehlende Pflichtfelder).
- Kein externer Netzwerkzugriff im Core-Evaluator.
- Fehlerpfade mit eindeutigen Meldungen, damit CI-Abbrüche reproduzierbar debugbar sind.

## BenchBase Reference Workloads

### Scope
- Integrate pinned BenchBase TPC-C, YCSB and SmallBank workloads through the
  ThemisDB PostgreSQL/JDBC compatibility boundary.
- Retain only runs with workload correctness checks and complete result
  artifacts.

### Design Constraints
- Fail closed until every PostgreSQL capability gate is independently verified.
- Preserve separate create/load, warmup, measurement and validation phases.
- Do not relabel the current C++ Lite or HTTP-inspired benchmarks as BenchBase.

### Required Interfaces
- `benchmarks/benchbase/run_benchbase.py`
- `benchmarks/benchbase/benchbase_profiles.json`
- PostgreSQL/JDBC listener with real DDL, prepared DML, relational SELECT and
  serializable transaction semantics.

### Implementation Notes
- Pin BenchBase revision and JAR SHA-256 for each accepted run.
- Keep generated credential-bearing XML temporary; publish only sanitized
  manifests and hashes.
- Add workload-specific correctness: TPC-C consistency queries, YCSB readback,
  SmallBank account-balance invariants.

### Test Strategy
- Contract tests for every template, pin mismatch, missing capability and
  empty-result rejection.
- End-to-end JDBC tests for each required protocol/SQL surface.
- A repository-owned Java/PostgreSQL-JDBC smoke must pass before setting
  `jdbc_interoperability`; the `binary_formats` gate requires every admitted
  OID to be exercised through a production-composed `PostgresSession`.
- The first external BenchBase run is a one-terminal, 100-record, read-only
  YCSB execute smoke; it is not throughput or full-workload evidence.
- Three independent TPC-C/YCSB/SmallBank runs before baseline promotion.

### Performance Targets
- No throughput target before first correctness-qualified run.
- Release comparison requires fixed scale factor, terminals, duration, rate,
  isolation and identical BenchBase revision/JAR.

### Security / Reliability
- Do not persist passwords in benchmark artifacts.
- Reject unsupported SQL and transaction paths; no success-shaped placeholders.
- Retain failed/timeout logs as failed evidence, never as a partial pass.

## MAP-Bench Multi-Model Reference Workload

### Scope
- Integrate all 19 MAP-Bench OpenAlex H/A/V/G analytical pipelines as a
  correctness-qualified AQL contract for relational, document, graph and
  vector paths.
- Use MAP-Bench for the direct architecture comparison of native
  pre-filtering, cross-model plans and Graph-RAG pipelines.

### Design Constraints
- Do not vendor or execute upstream artifacts before licensing and checksums
  are reviewed; the inspected repository currently declares no license.
- Preserve each paper's data-model stage and result semantics; no simplified
  MMDB-E query may stand in for MAP-Bench.
- Separate cold and hot independent invocations and prohibit partial query
  publication.

### Required Interfaces
- `benchmarks/map_bench/mapbench_contract.json`
- `benchmarks/map_bench/validate_contract.py`
- Native AQL adapter, result validator, plan exporter and resource observer.

### Implementation Notes
- Pin upstream revision, OpenAlex snapshot, ETL revision and MAP-S/M/L hashes.
- Validate ANN result identity/recall and filtered-ranking semantics.
- Cover all H1-H5, A1-A6, V1-V4 and G1-G4 query IDs; do not report a subset as
  full MAP-Bench conformance.

### Test Strategy
- Static contract tests for exact query catalog and model coverage.
- Dataset cross-model global-ID and count validation.
- Per-query result fixtures plus cold/hot repeatability tests.
- End-to-end AQL plan/resource capture for all 19 queries.

### Performance Targets
- No throughput claim before correctness and dataset admission.
- Publish median latency, IQR/confidence, cold/hot state, storage footprint and
  query complexity for every admitted query.

### Security / Reliability
- Legal and provenance gates are release blockers.
- No remote benchmark download in test or runtime code.
- Fail on missing query, ANN quality, graph correctness or resource evidence.
