# ThemisDB Workflow Registry (Comprehensive Governance)

> Author: ThemisDB Contributors
> Created: 2026-09-09
> Last Updated: 2026-12-22
> Update Note: Mainline CTest evidence now includes Linux and Windows full-suite artifacts; both are checked against the current `develop` commit daily.
> Update Note: PR CI runs one release-critical build, one final-runtime gate, and path-filtered ASan+UBSan for core-module changes; full sanitizer and Wave B transaction campaigns retain nightly/manual scope.
> Update Note: The patched llama.cpp submodule build is registered with its native training verification.
> Update Note: Weekly source, test, benchmark, and coverage evidence audit creates one delta-gated tracker with authoritative Copilot assignment.
> Status: active
> Total Workflows: 116 YAML files (verified 2026-12-22)
> AI_Used: true
> AI_Models: "GitHub Copilot agent; exact model backend not verifiable from final document text alone"
> AI_Contributor: "GitHub Copilot"
> Human_Review: false
> Human_Author: "ThemisDB Team"
> Source level: 1; SOT domain: build-test
> Canonical references: `.github/workflows/`
> Related milestone: DOC-WEEKLY-2026-W52

Job-level outcome policy: `.github/workflow-job-outcomes.json` classifies the
committed job inventory as `error-issue`, `error-summary`, `warning-summary`, or
`info-summary`. The live 2026-12-22 tree has 116 workflows and 428 top-level
job IDs. The checked-in manifest is regenerated to the same inventory and is
drift-gated before merge. The checker is documented in
`.github/docs/WORKFLOW_JOB_OUTCOMES.md`.

## Zielbild

Dieses Repository nutzt ein bewusst strukturiertes, release-orientiertes CI/CD-System.
Alle Workflows sind dokumentiert und validiert gegen WORKFLOW_GUIDELINES.md.

### CI/CD-Bestandsaufnahme (2026-12-21)

Die aktuelle Dateiinventur erfasst **116 Workflow-Dateien und 428 Top-Level-Jobs**
unter `.github/workflows/`. Davon deklarieren 28 `workflow_call`, 31
`pull_request`, 16 `push`, 40 `schedule`, 77 `workflow_dispatch`, 12
`workflow_run` und 1 `pull_request_target`. Diese Zahlen sind additive
Triggerzählungen; ein Workflow kann mehrere Ereignisse unterstützen.

Der Zielzustand ist nicht "noch mehr Automation", sondern eine möglichst
vollautomatische, task-spezifische Pipeline mit kleinstem notwendigen
Build-Scope:

1. PR- und Moduländerungen starten nur fachlich betroffene, enge Lanes.
2. Identische und kompatible Ergebnisse werden anhand von Source-SHA,
   Toolchain, Preset, Plattform, Architektur, Edition und Paketmanifest
   wiederverwendet.
3. Build-Artefakte sind die primäre Wiederverwendung zwischen Producer- und
   Consumer-Läufen; `sccache` und Dependency-Caches beschleunigen echte
   Neu-Builds.
4. Cache- oder Artefakt-Miss ist sichtbar, validiert den angeforderten
   Identitätsvertrag und löst nur den erforderlichen Teil-Build aus.
5. Security-, Release-, Benchmark- und Wartungsläufe bleiben von schnellen
   PR-Signalen getrennt und teilen nur explizit definierte wiederverwendbare
   Bausteine.

Die Bestandsaufnahme ist kein Nachweis, dass alle Workflows erfolgreich,
erforderlich, branch-protection-relevant oder frei von Doppelarbeit sind.
Aktuelle Risikopunkte sind 48 Dateien mit direkter
CMake/CTest-Erwähnung, die parallelen Build-/Release-Orchestratoren, zwölf
`workflow_run`-Ketten und die historische Anzahl von Spezial- und
Freigabe-Workflows. Diese Punkte werden in der nächsten Phase gezielt gemessen
und anschließend einzeln konsolidiert.

Verifizierte Blocker für diese Optimierungsphase:

P0-Korrekturen wurden auf den kanonischen Verträgen umgesetzt:

- `compliance-governance-gates.yml` verwendet den vorhandenen
  `tier0_gate_validator.py` für Modulphasen und Merge-Gates;
- unerreichbare tagbasierte `push`-Bedingungen wurden aus
  `release-mainline.yml` entfernt; Staging erfolgt kontrolliert über
  Dispatch, Veröffentlichung separat über den Approval-Workflow;
- die Mainline-Validierung verwendet statt `|| true` eine explizite
  Cleanup-Ausnahme, sodass der Fail-Open-Check wieder grün ist;
- die Dateigrößenprüfung besitzt einen PR-Wrapper und genau einen
  wiederverwendbaren Policy-Workflow mit dem kanonischen
  `repo_artifact_policy.py`-Validator und einer Allowlist.
- sieben Validierungsworkflows mit identischer Push-/PR-Arbeit verwenden nur
  noch den PR-Pfad; Housekeeping trennt sicheren PR-Target-Lesezugriff von
  post-merge Schreibvorgängen.
- zehn bestätigte Remote-Schattenworkflows wurden deaktiviert; fünf durch
  lokale Konsolidierungen ersetzte Pfade bleiben bis zum Merge des Code-Standes
  bewusst aktiv;
- vier issue-basierte Downstream-Freigaben wurden zu einem
  `release-publication-approval.yml`-Router über dem kanonischen Reusable
  zusammengeführt.

### CI remediation (2026-10-31)

- Alle 50 Aufrufe der lokalen Run-Summary-Action führen den Checkout im eigenen Job
  ohne persistierte Zugangsdaten aus; Workflow-Anzahl, Trigger und Gate-Ergebnisse bleiben unverändert.
- `benchmark-gate.yml` nutzt das Linux-Release-Preset explizit und führt den
  Benchmark im Build-Job mit dessen Shared Libraries aus. Nur JSON-Ergebnisse
  werden als Artifact zum Baseline-Vergleich übertragen.
- `coverage-report-nightly.yml` installiert RocksDB und verbietet fehlende RocksDB-Abhängigkeiten;
  `reusable-benchmark-build-run-report.yml` installiert Boost.Filesystem.
- `msvc.yml` installiert nlohmann-json und erkennt das Importer-Projekt direkt,
  statt ein vom Visual-Studio-Generator nicht unterstütztes `help`-Target abzufragen.
- `gate-pr-core.yml` delegiert `issues: write` nur am Build-Components-Aufruf;
  RAG-Phasen 7–10 und ihr Reusable benötigen `pull-requests: write` für
  PR-Labels/-Kommentare; `issues: write` allein genügt dort nicht.
- Housekeeping und Release-Promotion brechen nur überholte PR-Läufe ab;
  manuelle Release-/Wartungsläufe bleiben gegen Abbruch geschützt.
- Docker-Consumer, Plattform-Builder und Modell-Cache nutzen getrennte
  Concurrency-Namensräume. AMD64 und ARM64 haben eigene Plattformgruppen;
  Cache-Vorbereitung serialisiert unabhängig von ihren wartenden Aufrufern.
  Builds verwenden native AMD64-/ARM64-Runner. Provenance/SBOM bleiben für
  Registry-Pushes aktiv, aber nicht für den inkompatiblen lokalen Docker-Exporter.
- Der Core-Preflight erkennt lokale Action-/Workflow-Referenzen und kommentierte
  SHA-Pins korrekt; neue Policy-Verstöße werden anhand der hinzugefügten Zeilen geprüft.
- Der Reusable-CMake-Build nutzt den vorhandenen dateibasierten vcpkg-Cache statt
  eines unvorbereiteten NuGet-Feeds. Bei sccache-Backendfehlern deaktiviert der
  bestehende Retry die CMake-Cache-Option tatsächlich, erhält die Toolchain und
  propagiert Reconfigure-Fehler. Custom-Caller deklarieren ihre tatsächlichen
  Binärverzeichnisse über `build_directory` für Cache und Recovery.
  Release-Critical-Builds erhalten 120 statt 45 Minuten;
  ein vollständiger erfolgreicher Build bleibt separat nachzuweisen.
- Abgelaufene Ausführungsfreigaben benötigen eine Maintainer-Aktion. Der im
  MSVC-Lauf beobachtete C1060-Analyser-Speicherfehler bleibt separat zu verifizieren;
  die Reparaturen unterdrücken ihn nicht.
- Linux-AMD64-, Linux-ARM64- und Windows-Release-Matrix-Lanes aktivieren GHA-sccache;
  die aktive Backend-Angabe wird aus sccache-Statistiken protokolliert. macOS behält
  seine lokale Backend-Konfiguration.

### WAL process-crash callers (2026-11-03)

- `gate-pr-core.yml`: storage source/header and harness PR paths trigger the
  existing workflow; it keeps one required release-critical suite and runs
  CMake-registration and WAL-report contracts as fast Python preflight checks.
- `build-sanitizer-nightly.yml`: the scheduled/manual sanitizer job builds the
  worker and runs 1,000 ACK-boundary iterations, declaring a JSON artifact with
  ten-day retention. It no longer runs on PRs.
- `reusable-cmake-build.yml`: declared secondary artifacts are attempted after
  failures as well as success, unless cancelled. Declared primary uploads are
  also attempted after failure unless cancelled; missing-file handling depends
  on `ctest_junit_path`.
- No new workflows or publication privileges were added. Linux/sanitizer runs
  and actual uploads remain unverified until these changes execute on GitHub.
- The nightly caller additionally requests the `unobserved-append` scenario
  with 1,000 iterations and `wal-unobserved-append.json` output.

### PR gate cost consolidation (2026-11-23)

- `gate-pr-core.yml` no longer runs a second apt-based release-critical build
  and CTest lane; the required suite remains in
  `reusable-pr-build-components-gate.yml`.
- `gate-pr-merge-readiness.yml` owns the single Final Runtime API invocation;
  the build-components reusable workflow now checks only its release-critical
  suite.
- `build-sanitizer-nightly.yml`, `wave-a-gpu-ci-execution.yml`, `msvc.yml`, and
  advanced `security-codeql.yml` retain their scheduled/manual evidence runs but
  do not run for routine pushes or PRs. GitHub-managed Default CodeQL remains
  the authoritative PR/push scanner; MSVC, sanitizer, GPU and advanced CodeQL
  analyses run periodically to avoid duplicate heavy work on every merge.
- Branch-protection requirements remain unchanged: the release-critical check
  and all-path file-size check stay required. This repository workflow change
  does not alter live branch-protection settings.

### Core-module sanitizer PR lane (2026-11-30)

- `build-sanitizer-nightly.yml` now runs ASan+UBSan for changed storage,
  transaction, network, query, and auth paths in scheduled/manual evidence lanes.
  The existing changed-file selector builds only affected focused targets; the
  PR run is limited to 45 minutes.
- The scheduled/manual ASan+UBSan suite and TSan suite for transaction,
  sharding, and LLM are unchanged. GitHub execution, artifact retention, and
  required branch-protection status remain to be verified. The PR run for
  `ceb454c98cedf2d8047b1149eeeadb0297ab2b3d` ended `action_required` with zero
  jobs ([run 46432991448](https://github.com/makr-code/ThemisDB/actions/runs/46432991448));
  it proves the trigger was reached, not sanitizer execution or merge protection.

### Build-Cache-Aktualisierung (2026-11-23)

| Workflow | Aktualisierter Cache-Vertrag |
|---|---|
| [reusable-cmake-build.yml](workflows/reusable-cmake-build.yml) | Persistiert vcpkg-Downloads, Binary-Archive und sccache-Speicher. GHA-sccache-Lanes verwenden einen stabilen, plattform-/Toolchain-/Manifest-gebundenen Schlüssel und migrieren passende Snapshot-Caches; Run-Snapshots bleiben für übrige Lanes erhalten. Das Setup stellt das von der Action gelieferte sccache-Binary vor Runner-Versionen in `PATH`. |
| [release-build-matrix.yml](workflows/release-build-matrix.yml) | Linux AMD64/ARM64 und Windows aktivieren GHA-sccache; das Backend wird pro Plattform aus sccache-Statistiken ausgewiesen. Windows-Parallelitätslimits bleiben unverändert. |
| [msvc.yml](workflows/msvc.yml) | Initialisiert das vcpkg-Submodul vor Restore, cached den klassischen Installationspfad `vcpkg/installed` und bindet den Schlüssel an Submodul-Commit und Manifest-/Configuration-Hash. Aktiviert den dateibasierten Binary-Cache explizit. |

Der Reusable und die MSVC-Analyse verwenden weiterhin getrennte Cache-Namensräume.
Die Reparatur führt weder einen gemeinsamen Windows-Paketfeed noch einen
Cache-Warming-Workflow ein.

### Geteilte Mainline-Release-Builds und Validierungsgates (2026-11-23)

`build-mainline.yml` bleibt Build-Orchestrator und ruft
`release-build-matrix.yml` als plattformübergreifenden Release-Build-Provider
sowie `reusable-mainline-validation-gates.yml` für Linux- und Windows-CTest,
Benchmarks und macOS-kqueue-Tests auf. CTest- und Benchmark-Kommandos liegen nicht in
`build-mainline.yml`. Ein erfolgreicher Mainline-Lauf veröffentlicht
pro-Plattform-Paketartefakte mit Manifest, Konfigurationsdigest, Toolchain-
Provenienz und Paketchecksummen. `release-nightly.yml` und `release-mainline.yml`
starten nach diesem Lauf per `workflow_run`; die Matrix übernimmt nur Artefakte,
deren Source-SHA, Edition, Plattform, Toolchain, Triplet, Build-Profil und
Konfigurationsdigest mit der angeforderten Lane übereinstimmen. Fehlt ein Artefakt
oder passt die Identität nicht, baut die jeweilige Lane selbst.

Der Reusable-CMake-Bericht trennt Configure-, Compile-, CTest- und CPack-Zeit.
vcpkg-Restore-Zähler aus dem Configure-Log und Ports mit neu erzeugten lokalen
Build-Logs werden separat ausgewiesen. Eine erfolgreiche sccache-Quote ist nicht
Voraussetzung für die Reduktion: Bei identischen Eingaben laufen Nightly und
Packaging je Plattform nur dann ohne neuen Release-Build, wenn ihr Mainline-Paket
die vollständige Identitäts- und Prüfsummenvalidierung besteht.

Zusätzlich verwenden Reusable und MSVC getrennte Restore-/Save-Schritte mit
Run-/Attempt-Snapshot-Schlüsseln für übrige Lanes. GHA-sccache-Lanes verwenden
einen stabilen Abhängigkeits-Schlüssel; nach exakt wiederhergestellten Caches wird
kein neuer Snapshot hochgeladen. Nur geänderte Dateiinventare werden gespeichert:
im Reusable nach Configure/Build (auch bei Fehlern), in MSVC nach erfolgreicher
Dependency-Vorbereitung und jeweils vor nachgelagerten Validierungs-/Analyseschritten.
Abgebrochene Läufe speichern nicht. Reusable-Restore-Präfixe bleiben innerhalb
derselben OS-/Architektur-/Compiler-/Triplet-Lane statt auf OS allein zurückzufallen.
Dependency-Schlüssel berücksichtigen auch Overlay-Ports und Triplets; der Reusable
liest zusätzlich die vcpkg-Gitlink-Revision des ausgecheckten Commits. MSVC wird vor
der Cache-Initialisierung eingerichtet, sodass seine Toolset-Version statt des
Git-Bash-GCC-Banners verwendet wird. Die Inventarprüfung nutzt Python statt
GNU-spezifischem `find -printf` und funktioniert damit auch auf macOS.
Gepinnte Release-Sources erhalten das Cache-Hilfsskript über einen separaten
Sparse-Checkout der Workflow-Revision, ohne den Build-Source-Commit zu ändern.

Die [Guidelines zur Cache-Diagnose](WORKFLOW_GUIDELINES.md#build-cache-betrieb-und-diagnose)
beschreiben die drei getrennten Messgrößen Actions-Restore, vcpkg-Paket-Restore
und Compiler-Treffer. Snapshot-Wachstum/Cache-Eviction und gleich große Änderungen
unter gleichen Dateinamen bleiben Grenzen der Inventar-basierten Save-Erkennung.
Die vorhandenen Regressionstests
prüfen den Workflow-Vertrag; verbesserte Online-Trefferraten und Windows-Laufzeiten
sind erst durch erfolgreiche Wiederholungsläufe nachzuweisen.

### Spezialisierte sccache-Präfixe (2026-11-01)

`build-wave-a-gpu.yml` (vier Cache-Schritte), `build-wave-b-transaction.yml`
(sechs) und `build-benchmarks.yml` (drei) verwenden nun übereinstimmende
Key-/Restore-Präfixe. OS, Architektur und Job stehen vor dem Source-Hash;
Benchmark-Matrix-Lanes behalten zusätzlich ihre Flow-Namen. Damit können
Source-Änderungen einen vorherigen Lane-Cache restaurieren, ohne verschiedene
Jobs unter denselben Cache-Key zusammenzufassen. Automatische Saves, Trigger
und Build-/Testverhalten bleiben unverändert. Einmaliger Cold-Start beim Wechsel
der Schlüsselstruktur und weiterhin erfolgsabhängige Saves sind zu beachten.

### Release-Critical-Quality-Recovery (2026-11-01; duplicate lane removed 2026-11-23)

Die frühere apt-basierte Quality-Build-Lane in `gate-pr-core.yml` wurde als
doppelter Release-Critical-Build entfernt. Der verpflichtende Testpfad bleibt
im Reusable-Build-Gate; dessen Cache-Recovery entfernt wie Configure-Recovery
beide Launcher-Umgebungsvariablen. Bestehende Toolchain-Verträge bleiben
unverändert und die Testselektion wird nicht abgeschwächt.

## Leitprinzipien

- **Keine Schatten-CI:** Alle 105 YAML-Workflow-Dateien sind in diesem Registry dokumentiert.
- **Klare Verantwortlichkeit:** Jeder Workflow hat definierte Trigger und Zweck.
- **Konsistente Governance:** Alle Workflows folgen Naming-, Concurrency- und Trigger-Policies.
- **Drift Prevention:** Registry-Update ist erforderlich bei neuen Workflows (Pre-Commit-Hook in Phase 3).

## Generated CMake-Reuse Audit (2026-12-19)

- `.github/workflows/cmake-reuse-audit.csv` wird reproduzierbar mit
  `python tools/ci/generate_cmake_reuse_audit.py` aus allen 104 lokalen
  Workflow-Dateien erzeugt.
- Klassifizierungslogik:
  - `uses reusable-cmake-build.yml`
  - `direct/inline CMake-or-CTest`
  - `exception-or-not-relevant`

### Audit-Summary (alle `.github/workflows/*.yml`)

| Klasse | Anzahl |
|---|---:|
| uses reusable-cmake-build.yml | 13 |
| direct/inline CMake-or-CTest | 19 |
| exception-or-not-relevant | 72 |

### Workflows mit direkter CMake/CTest-Logik (ohne `reusable-cmake-build.yml`) und begründete Ausnahmen

| Workflow | Ausnahmegrund |
|---|---|
| `benchmark-gate.yml` | Wave-4 Gate mit eigener Baseline-Manifest-Prüfung und benchmark-spezifischem Evidenz-Output; derzeit bewusst als eigenständige Gate-Lane. |
| `build-benchmarks.yml` | Stark spezialisierte Multi-Lane Benchmark-Orchestrierung (Voice/GPU/Soak/Wave-A) mit heterogenen Targets und Artefakten. |
| `build-content-regression.yml` | Content/Wave-D Regression mit eigener Test- und Soak-Orchestrierung außerhalb eines einzelnen Build-Line-Contracts. |
| `build-llm-inference.yml` | Modell-/Inference-spezifische Build+Test-Pipeline inkl. LLM-Artefakt-Vorbereitung. |
| `build-wave-a-gpu.yml` | GPU-spezifische Matrix-Lane mit Hardware-/Backend-spezifischer Ausführung und Artefakten; keine externen Writes. |
| `build-wave-b-transaction.yml` | Transaktionsspezifische Build-/Testlane; PR-Kommentar-Schreibzugriff bleibt auf den Testjob begrenzt. |
| `coverage-report-nightly.yml` | Coverage-Instrumentierung und Report-Erzeugung (nightly) als spezialisierter Ablauf. |
| `gate-pr-final-runtime-api.yml` | Wiederverwendbarer Final-Runtime-Gate-Workflow mit TinyLlama/docs.db + Runtime-API/Docker-Prüfungen. |
| `release-mainline.yml` | Kanonischer Release-Orchestrator (CPack/Release-Publish/Distribution) mit mehrstufigem Release-Vertrag. |
| `reusable-benchmark-build-run-report.yml` | Reusable Benchmark-Pipeline (Build/Run/Report) mit eigenem benchmark-zentriertem Vertrag. |
| `reusable-benchmark-runner.yml` | Reusable Benchmark-Runner mit eigener benchmark-zentrierter Build/Run-Semantik. |
| `reusable-pr-build-components-gate.yml` | Reusable PR-Components-Gate mit zielgerichteter Build+CTest-Selektion. |
| `wave-a-gpu-ci-execution.yml` | Wave-A GPU Execution/Baseline-Lane mit eigenem GPU-validierungsfokussiertem Ablauf. |
| `security-codeql.yml` | Security-Scan-Lane mit analyzer-spezifischen Build-Anforderungen. |
| `msvc.yml` | Windows/MSVC-analyzebezogene Build-Lane, separat vom Linux-zentrierten CMake-Reuse-Vertrag. |
| `reusable-cmake-build.yml` | Das CMake-Reuse-Template selbst (intentional inline CMake, kein Consumer). |

Die RAG-Security- und RAG-Version-Testjobs wurden auf
`reusable-cmake-build.yml` migriert; ihre fail-closed Target- und
CTest-Registrierungsprüfungen bleiben in den aufruferspezifischen
Build-/Validation-Kommandos.

### Konsolidierung in diesem Change

- `gate-distributed-knowledge.yml` wurde auf `reusable-cmake-build.yml` umgestellt.
- Ergebnis: diese Gate-Lane nutzt jetzt den gemeinsamen CMake-Reuse-Pfad und behält die bestehenden Consumer-Jobs (`ctest` gegen Producer-Artefakt) unverändert bei.

### Fokus-Dateien aus dem CI-Audit-Request

| Workflow | Status |
|---|---|
| `gate-pr-benchmark-ctest.yml` | `exception-or-not-relevant` (führt kein CMake/CTest-Build aus; validiert Benchmark-Registrierung via Python-Audit) |
| `benchmark-gate.yml` | `direct/inline CMake-or-CTest` (dokumentierte Ausnahme, siehe Tabelle oben) |
| `benchmark-performance-gate.yml` | `uses reusable-cmake-build.yml` |
| `build-benchmarks.yml` | `direct/inline CMake-or-CTest` (dokumentierte Ausnahme, siehe Tabelle oben) |
| `compliance-governance-gates.yml` | `exception-or-not-relevant` (Governance-/Policy-Lane ohne CMake/CTest-Build) |
| `nightly-governance-audit.yml` | `exception-or-not-relevant` (Nightly-Governance-Audit ohne CMake/CTest-Build) |

## Aktiver Workflow-Kern: Alle 116 Workflow-Dateien

### 1. BUILD & MAINLINE (17 Workflows)

| Workflow | Purpose | Status |
|----------|---------|--------|
| `build-mainline.yml` | Build: Mainline on `develop` pushes and schedule/manual dispatch (release matrix as sole runtime/package producer plus reusable Linux/Windows CTest, benchmark, and macOS kqueue gates) | active |
| `maintenance-ctest-evidence-monitor.yml` | Maintenance: inspect missing or expired Linux and Windows CTest evidence for the current `develop` commit | active |
| `build-llama-submodule.yml` | Build: Patched llama.cpp submodule (pinned source and native LoRA training validation) | active |
| `build-clang-fast.yml` | Build: Clang Fast (Quick clang-only validation) | active |
| `build-benchmarks.yml` | Build: Benchmarks (Specialized benchmark matrix; manual runs are read-only) | active |
| `build-sanitizer-nightly.yml` | Build: Sanitizer Nightly (scheduled/manual cache-free ASan+UBSan suite and TSan transaction/sharding/LLM; run evidence) | active |
| `build-wave-a-gpu.yml` | Build: Wave A GPU (CUDA/GPU feature validation) | active |
| `build-wave-b-transaction.yml` | Build: Wave B Transaction (registered targets built per runner; required Smoke/Full/Chaos suites with strict JUnit evidence; scheduled/manual baseline; fail-closed result gate) | active |
| `build-wave-b-llm-benchmarks.yml` | Build: Wave B LLM Benchmarks (LLM inference performance) | active |
| `build-llm-inference.yml` | Build: LLM Inferencing (TinyLlama + doku.db RAG + AdaLoRA; manual dry-run preserves tests/artifacts and previews tracker updates) | active |
| `build-content-regression.yml` | Build: Content Regression [Wave D] (Content processing validation) | active |
| `build-widget.yml` | Build: WinGet E2E Validation (manifest checks/artifacts always run; manual dry-run defaults to validation-only and previews submission) | active |
| `build-ollama-router.yml` | Build: Copilot Ollama Router (VS Code extension build) | active |
| `postgres-jdbc-benchbase-smoke.yml` | Build: PostgreSQL JDBC and BenchBase smoke validation against the wire listener | active |
| `benchmark-thematic-suites.yml` | Benchmark: Thematic Suites (Scheduled thematic benchmark suites via reusable pipeline) | active |
| `wave-a-gpu-ci-execution.yml` | Wave A GPU CI Execution (GPU + CPU Fallback matrix) | active |
| `wave-a-gpu-phase3-baseline-execution.yml` | Wave A GPU Phase 3: Baseline Capture & Measurement | active |

### 2. GATES: PR VALIDATION AND STATUS PROJECTION (31 Workflows)

| Workflow | Purpose | Gate Type |
|----------|---------|-----------|
| `gate-pr-core.yml` | Gate: PR Core (policy checks plus the single required release-critical suite) | core |
| `gate-pr-file-size.yml` | Gate: PR File Size (Rejects newly introduced or enlarged files above 5 MiB) | repository-hygiene |
| `gate-pr-community-failclosed.yml` | Gate: PR Core [Community Fail-Closed] (Community-specific gate) | fail-closed |
| `gate-pr-edition-license.yml` | Gate: PR Core [Edition & License] (Edition compliance) | compliance |
| `gate-pr-hash-sbom.yml` | Gate: PR Core [Hash & SBOM Integrity] (Supply chain security) | compliance |
| `gate-pr-plugin-boundary.yml` | Gate: PR Core [Plugin Boundary] (Plugin boundary enforcement) | compliance |
| `gate-pr-primary-doc-structure.yml` | Gate: PR Primary Doc Structure (README/ARCHITECTURE validation) | docs |
| `test-helm-chart.yml` | Gate: Helm Chart (config/version integrity, lint, rendered profile tests, and Kind smoke) | deployment |
| `gate-pr-doc-metadata.yml` | Gate: PR Doc Metadata (Markdown metadata & governance) | docs |
| `gate-pr-doxygen-governance.yml` | Gate: PR Doxygen Governance (C++ API doc validation) | docs |
| `gate-pr-module-doxygen-xml.yml` | Gate: PR Module Doxygen XML (Module-level Doxygen generation) | docs |
| `gate-pr-version-targeting.yml` | Gate: PR Version Targeting (PR body version field validation) | version-control |
| `gate-pr-merge-readiness.yml` | Gate: PR Merge Readiness (Pre-merge final validation) | pre-merge |
| `gate-pr-rag-eval.yml` | Gate: PR RAG Evaluation Contract (RAG system evaluation) | specialized |
| `gate-pr-rag-security.yml` | Gate: PR RAG Security Guardrails (RAG security validation) | security |
| `gate-pr-rag-version.yml` | Gate: PR RAG Embedding Version Governance (Embedding version tracking) | version-control |
| `gate-pr-rag-phase7.yml` | Gate: PR RAG Phase 7 (Freshness SLA) | specialized |
| `gate-pr-rag-phase8.yml` | Gate: PR RAG Phase 8 (Observability SLO) | specialized |
| `gate-pr-rag-phase9.yml` | Gate: PR RAG Phase 9 (Research Evaluation) | specialized |
| `gate-pr-rag-phase10.yml` | Gate: PR RAG Phase 10 (Cost Optimizer) | specialized |
| `gate-pr-benchmark-ctest.yml` | Gate: PR Benchmark CTest Coverage (Benchmark CTest registration coverage gate) | quality |
| `benchmark-gate.yml` | Benchmark: Wave 4 Release Gate (Wave 4 release-critical benchmark evidence and threshold validation) | quality |
| `gate-pr-final-runtime-api.yml` | Gate: PR Final Runtime API (TinyLlama model load + docs.db RAG + runtime API smoke) | runtime |
| `gate-wave-closure.yml` | Gate: Wave Closure Governance (Wave exit criteria validation) | governance |
| `gate-distributed-knowledge.yml` | Gate: Module Validation [distributed_knowledge] (Module-specific gate) | module-specific |
| `gate-workflow-guidelines.yml` | Gate: Workflow Guidelines Compliance (Automated workflow policy validation) | governance |
| `status-mainline-linux-amd64.yml` | Gate: Mainline Linux AMD64 Build (badge projection from exact Mainline lane job) | status-projection |
| `status-mainline-linux-arm64.yml` | Gate: Mainline Linux ARM64 Build (badge projection from exact Mainline lane job) | status-projection |
| `status-mainline-windows-amd64.yml` | Gate: Mainline Windows AMD64 Build (badge projection from exact Mainline lane job) | status-projection |
| `status-mainline-ctest.yml` | Gate: Mainline CTest (badge projection from Linux and Windows CTest jobs) | status-projection |
| `status-mainline-benchmarks.yml` | Gate: Mainline Benchmarks (badge projection from exact benchmark job) | status-projection |

### 3. RELEASE & PUBLICATION (19 Workflows)

| Workflow | Purpose | Stage |
|----------|---------|-------|
| `release-mainline.yml` | Release: Packaging (validated Mainline packages on workflow_run; manual/tag lanes may build independently) | canonical |
| `release-build-matrix.yml` | Release: Build Matrix (Multi-platform builds + isolated packaged runtime gate) | build |
| `release-changelog.yml` | Release: Changelog (Release notes generation) | docs |
| `release-docker-image.yml` | Release: Docker Image Consumer (Docker Hub publish) | distribution |
| `release-publication-approval.yml` | Release: Publication Approval Router (Docker, WinGet, Linux and Windows target authorization) | approval |
| `release-winget.yml` | Release: WinGet Consumer (WinGet publish) | distribution |
| `release-devdb-vscode.yml` | Independent nightly DevDB VSIX build/test and stable Marketplace publishing from `develop` | distribution |
| `release-windows-distribution.yml` | Release: Windows Distribution Consumer (Windows MSI/ZIP) | distribution |
| `release-linux-distribution.yml` | Release: Linux Distribution Consumer (Linux packages) | distribution |
| `release-mainline-approval.yml` | Release: GitHub Release Approval Gate (GitHub release approval) | approval |
| `release-nightly.yml` | Release: Nightly (consumes validated Mainline packages; native Docker runtime validation before tag promotion) | automation |
| `release-promote.yml` | Release: Promote (Semi-Automatic edition promotion) | automation |
| `release-evidence-chain.yml` | Release: Evidence Chain (Hash-linked release evidence ledger + verification) | governance |
| `release-rollback.yml` | Release: Rollback (Release rollback orchestration) | recovery |
| `release-wordpress-press.yml` | Release: WordPress Press (Blog/announcement publish) | communication |
| `edition-hyperscaler-ci.yml` | Edition: Hyperscaler [CI] (Hyperscaler-edition specific CI) | edition-specific |
| `ga-promotion-signoff.yml` | Governance: GA Promotion Sign-Off (GA promotion approval workflow) | governance |
| `benchmark-performance-gate.yml` | Benchmark: Performance Gate (Manual dry-run by default; scheduled tracker updates remain live) | quality |
| `gate-release-benchmark-validation.yml` | Gate: Release Benchmark Coverage Validation (Release benchmark coverage decision gate) | quality-gate |

### 4. MAINTENANCE & GOVERNANCE (26 Workflows)

| Workflow | Purpose | Category |
|----------|---------|----------|
| `maintenance-pr-failure-diagnosis.yml` | Maintenance: PR Failure Diagnosis [Recommend-Only] (Auto-diagnosis on PR failure) | support |
| `maintenance-ci-health.yml` | Maintenance: CI Health Dashboard (CI health metrics aggregation) | observability |
| `maintenance-build-issues.yml` | Maintenance: Build Error Issues (Automatic build error tracking) | issue-tracking |
| `maintenance-issues.yml` | Maintenance: Issues [GS3 + Security Alerts] (Default-on manual dry-run; scheduled triage remains live) | security |
| `maintenance-docs.yml` | Maintenance: Docs (Default-on manual dry-run; scheduled/push checks retain existing behavior) | docs |
| `nightly-governance-audit.yml` | Nightly: Governance Audit Scope (Nightly governance evidence and checklist validation) | governance |
| `coverage-report-nightly.yml` | Maintenance: Nightly Coverage Collection & Baseline Update (Manual dry-run by default; test-gated baseline refresh) | quality |
| `nightly-governance-audit.yml` | Nightly: Governance Audit Scope (Scheduled governance artifact and checklist audit) | governance |
| `maintenance-housekeeping.yml` | Maintenance: Housekeeping (Repository cleanup and maintenance) | maintenance |
| `maintenance-labels-canonical.yml` | Maintenance: Canonical Labels (registry sync and live drift report) | governance |
| `maintenance-milestones-canonical.yml` | Maintenance: Canonical Milestones (registry sync and trusted assignment) | governance |
| `maintenance-label-aliases.yml` | Maintenance: Migrate Label Aliases (bounded migration and zero-usage pruning) | governance |
| `maintenance-architecture-ci.yml` | Maintenance: Architecture CI (Read-only generation and validation; isolated PR publication) | docs |
| `maintenance-workflow-guardrails-observe.yml` | Maintenance: Workflow Guardrails [Observe] (Workflow policy observability) | governance |
| `nightly-governance-audit.yml` | Nightly: Governance Audit Scope (Scheduled governance artifact and checklist audit) | governance |
| `maintenance-soll-ist-gap-issues.yml` | Maintenance: SOLL-IST Gap Issues (Roadmap vs. reality tracking) | governance |
| `maintenance-source-audit.yml` | Maintenance: source, test, benchmark, and coverage evidence audit with review-only tracker and Copilot draft-PR handoff | governance |
| `maintenance-developer-diaries.yml` | Maintenance: Developer Diaries (Preview-first module diary, issue synchronization, review-only develop PR) | docs |
| `maintenance-copilot-roadmap-queue.yml` | Maintenance: Copilot Roadmap Queue (PR-event advancement, one active issue, required-check readiness, human merge boundary) | automation |
| `maintenance-ai-working.yml` | Maintenance: AI Working Cleanup - LLM Wiki (AI context cleanup) | automation |
| `nightly-governance-audit.yml` | Governance: Nightly Audit Scope (Nightly governance artifact and checklist audit) | governance |
| `maintenance-docs-db-build.yml` | Maintenance: Docs-to-ThemisDB Database Build (Documentation database sync) | automation |
| `maintenance-compendium-sync.yml` | Maintenance: Compendium Sync (Compendium documentation sync) | automation |
| `wiki-pr-gate.yml` | Maintenance: Wiki PR Gate (GitHub Wiki PR validation) | docs |
| `wiki-publish-from-issue.yml` | Wiki: Publish from Issue Approval (Wiki auto-publish from issues) | automation |
| `publish-wiki.yml` | Publish: GitHub Wiki (Wiki content publishing) | publication |
| `compliance-governance-gates.yml` | Compliance: Governance Gates (Multi-layer compliance validation) | compliance |
| `compliance-supply-chain.yml` | Compliance: Supply Chain (Supply chain security validation) | compliance |
| `gate-copilot-regression.yml` | Gate: Copilot Regression (Copilot code review regression detection) | quality |
| `copilot-setup-steps.yml` | Automation: Copilot Setup Steps (GitHub Cloud Agent dependency and cache preparation) | tooling |

### 5. SECURITY (6 Workflows)

| Workflow | Purpose | Frequency |
|----------|---------|-----------|
| `security-codeql.yml` | Security: CodeQL (CodeQL static analysis) | scheduled |
| `security-consolidated.yml` | Security: Consolidated Scans (Multi-tool security aggregation) | scheduled |
| `security-dast-zap.yml` | Security: OWASP ZAP DAST (Dynamic application security testing) | scheduled |
| `security-fortify.yml` | Security: Fortify AST Scan [Scheduled] (Fortify static analysis) | scheduled |
| `security-fuzzing.yml` | Security: Fuzzing (affected-parser deterministic corpus smoke on PR; scheduled/manual parser suite) | PR + scheduled/manual |
| `security-pentest-quarterly.yml` | Security: Quarterly Pentest Cadence (Quarterly penetration testing) | quarterly |

### 5b. SECURITY (ADDITIONAL SCANNERS, 3 Workflows)

| Workflow | Purpose | Frequency |
|----------|---------|-----------|
| `crda.yml` | Security: Trivy Dependency Scan (dependency vulnerability scanning + SARIF upload) | pull_request / manual |
| `msvc.yml` | Security: Microsoft C++ Code Analysis (Windows static analysis + SARIF upload) | scheduled |

### 6. REUSABLE WORKFLOWS (14 Workflows)

| Workflow | Purpose | Consumers |
|----------|---------|-----------|
| `reusable-cmake-build.yml` | Reusable CMake Build Pipeline (Build orchestration reusable) | mainline, gates, release |
| `reusable-benchmark-runner.yml` | Reusable: Benchmark Runner (Benchmark execution reusable) | build-benchmarks |
| `reusable-benchmark-build-run-report.yml` | Reusable: Benchmark Build/Run/Report (Thematic benchmark build/run/report pipeline) | benchmark-thematic-suites |
| `reusable-docs-db-builder.yml` | Reusable: Docs-to-ThemisDB Database Builder (Docs DB generation) | maintenance-docs-db-build |
| `reusable-status-flags-and-issues.yml` | Reusable: Status Flags and Issues (Status/issue automation) | maintenance, release |
| `reusable-docker-image-platform.yml` | Reusable: Docker Image Platform Build (Per-platform build + runtime gate + validated digest handoff) | release-docker-image |
| `reusable-llm-model-cache.yml` | Reusable: LLM Model Cache (Shared model-cache restore/save for LLM workflows) | reusable-docker-image-platform |
| `reusable-pr-build-components-gate.yml` | Reusable: PR Build Components Gate (single required release-critical suite for PRs) | gate-pr-core |
| `reusable-mainline-validation-gates.yml` | Reusable: Mainline Validation Gates (Linux CTest, benchmark execution, macOS kqueue tests) | build-mainline |
| `reusable-rag-phase-gate.yml` | Reusable: RAG Phase Gate (Shared PR gate for RAG phase file/semantic/compile checks) | gate-pr-rag-phase7/8/9/10 |
| `reusable-release-approval-comment-gate.yml` | Reusable: Release Approval Comment Gate (Maintainer-command issue_comment release dispatch gate) | release-publication-approval |
| `reusable-release-publication-gate.yml` | Reusable: Release Publication Gate (One protected final publication environment, with explicit overwrite policy) | release-docker-image, release-winget, release-linux-distribution, release-windows-distribution |
| `reusable-mainline-job-status.yml` | Reusable: Mainline Job Status (projects exact Mainline lane/gate results into badge workflows) | status-mainline-* |
| `reusable-pr-file-size.yml` | Reusable: PR File Size Policy (canonical 5 MiB added/enlarged-file enforcement) | gate-pr-file-size |

## Compliance Scorecard

| Category | Total | Status |
|----------|-------|--------|
| **BUILD & MAINLINE** | 17 | ✅ All documented |
| **GATES: PR VALIDATION** | 31 | ✅ All documented |
| **RELEASE & PUBLICATION** | 19 | ✅ All documented |
| **MAINTENANCE & GOVERNANCE** | 26 | ✅ All documented |
| **SECURITY** | 8 | ✅ All documented |
| **REUSABLE WORKFLOWS** | 14 | ✅ All documented |
| **TOTAL** | **116** | ✅ **All workflow YAML files are documented; legacy category totals are reconciled by filename inventory** |

## Complete Workflow Redesign and Consolidation Plan

> Status: active redesign target for the canonical CI/CD topology.
> Goal: one reusable build core, one release orchestrator, one artifact contract, and one approval policy layer.

### 1. Design principles

- Keep one canonical reusable engine for CMake builds: [reusable-cmake-build.yml](workflows/reusable-cmake-build.yml)
- Keep one canonical release orchestrator: [release-mainline.yml](workflows/release-mainline.yml)
- Keep downstream distribution workflows as consumers only, not as independent artifact producers
- Remove duplicate setup/configure/build logic from the top-level matrix files and standardize on a single parameterized contract
- Split quality validation into named build lines that reuse the same engine with different parameters: PR release-critical tests and benchmark execution/reporting
- Treat release approval and release packaging as separate concerns: approval = authorization; packaging = artifact assembly
- Make gate workflows remain fast, non-blocking when appropriate, and scoped by file or module

### 2. Canonical layered topology

#### Layer 0 — policy and gate

- [gate-pr-core.yml](workflows/gate-pr-core.yml)
- [gate-pr-final-runtime-api.yml](workflows/gate-pr-final-runtime-api.yml)
- [gate-pr-merge-readiness.yml](workflows/gate-pr-merge-readiness.yml)
- [gate-workflow-guidelines.yml](workflows/gate-workflow-guidelines.yml)
- [compliance-governance-gates.yml](workflows/compliance-governance-gates.yml)

Purpose:
- enforce repo policy
- verify workflow compliance and metadata
- gate PR merge and release readiness without heavy package work

#### Layer 1 — build orchestration

- [build-mainline.yml](workflows/build-mainline.yml)
- [reusable-cmake-build.yml](workflows/reusable-cmake-build.yml)
- [build-clang-fast.yml](workflows/build-clang-fast.yml)
- [build-content-regression.yml](workflows/build-content-regression.yml)
- specialized build lanes such as GPU/LLM/benchmarks remain in dedicated build workflows but must call the same reusable engine

Purpose:
- define build cost boundaries
- reuse one build pipeline contract for all platform and architecture lanes
- avoid copy-paste setup scripts for each entrypoint

#### Layer 2 — release orchestration

- [release-mainline.yml](workflows/release-mainline.yml)
- [release-build-matrix.yml](workflows/release-build-matrix.yml)
- [release-changelog.yml](workflows/release-changelog.yml)
- [release-promote.yml](workflows/release-promote.yml)
- [release-rollback.yml](workflows/release-rollback.yml)

Purpose:
- define one official release pipeline
- package the canonical release artifacts
- validate tag and edition semantics before publication

#### Layer 3 — downstream delivery consumers

- [release-docker-image.yml](workflows/release-docker-image.yml)
- [release-winget.yml](workflows/release-winget.yml)
- [release-linux-distribution.yml](workflows/release-linux-distribution.yml)
- [release-windows-distribution.yml](workflows/release-windows-distribution.yml)

Purpose:
- consume final package outputs from the release orchestrator
- not create a second artifact identity or build path
- remain downstream of the canonical release contract

#### Layer 4 — security and compliance

- [security-codeql.yml](workflows/security-codeql.yml)
- [security-consolidated.yml](workflows/security-consolidated.yml)
- [security-dast-zap.yml](workflows/security-dast-zap.yml)
- [security-fortify.yml](workflows/security-fortify.yml)
- [security-fuzzing.yml](workflows/security-fuzzing.yml)
- [security-pentest-quarterly.yml](workflows/security-pentest-quarterly.yml)
- [compliance-supply-chain.yml](workflows/compliance-supply-chain.yml)

Purpose:
- keep security scanning isolated from product build speed
- avoid mixing release build logic with scheduled security scans

#### Layer 5 — maintenance and governance

- [maintenance-ci-health.yml](workflows/maintenance-ci-health.yml)
- [maintenance-build-issues.yml](workflows/maintenance-build-issues.yml)
- [maintenance-housekeeping.yml](workflows/maintenance-housekeeping.yml)
- [maintenance-labels-canonical.yml](workflows/maintenance-labels-canonical.yml)
- [maintenance-milestones-canonical.yml](workflows/maintenance-milestones-canonical.yml)
- [maintenance-label-aliases.yml](workflows/maintenance-label-aliases.yml)
- [maintenance-ai-working.yml](workflows/maintenance-ai-working.yml)
- [maintenance-developer-diaries.yml](workflows/maintenance-developer-diaries.yml)
- [maintenance-copilot-roadmap-queue.yml](workflows/maintenance-copilot-roadmap-queue.yml)
- [maintenance-docs.yml](workflows/maintenance-docs.yml)

Purpose:
- operational housekeeping
- build issue tracking and registry governance
- repository hygiene without impacting build correctness

### 3. Consolidation targets

The following patterns are explicitly identified as duplicate or drift-prone and should be normalized into the canonical model above.

#### 3.1 Build lane consolidation

Current duplication:
- [build-mainline.yml](workflows/build-mainline.yml) defines repeated platform setup blocks in `step2-*` jobs
- [release-build-matrix.yml](workflows/release-build-matrix.yml) repeats a second matrix definition with largely parallel setup/configure/build commands

Target:
- one build matrix contract with `platform`, `preset`, `runner`, `setup_script`, `configure_command`, `build_command`, `artifact_name`
- all platform jobs route through [reusable-cmake-build.yml](workflows/reusable-cmake-build.yml)
- no second shell-native configure logic outside the reusable engine

#### 3.2 Release approval consolidation

Implemented state:
- [release-mainline-approval.yml](workflows/release-mainline-approval.yml)
  owns the direct GitHub Release operation.
- [release-publication-approval.yml](workflows/release-publication-approval.yml)
  routes Docker, WinGet, Linux, and Windows commands through the canonical
  reusable approval policy.
- downstream distribution jobs remain consumers only.
- downstream release consumers do not carry independent release-signoff logic.

#### 3.3 Artifact contract normalization

Current drift:
- artifact naming is split between `build-*`, `packages-*`, and `dist/*` flows
- release packaging logic is spread between release orchestration and downstream package jobs

Target:
- canonical artifact naming:
  - `themisdb-<edition>-<version>-<platform>-<arch>` for final release bundles
  - `packages-<preset>-<run_number>` for package staging artifacts
  - `build-<preset>-<run_number>` for raw build outputs
- all downstream jobs must fetch from the canonical release artifact set only

#### 3.4 Concurrency and trigger tightening

The repo must enforce the following standard:
- PR gate workflows: `cancel-in-progress: true`
- release orchestrators: `cancel-in-progress: false`
- scheduled maintenance jobs: low-frequency only and structured by day/time bucket
- `paths` filters must be narrow and module- or file-specific; avoid broad repository-wide patterns unless explicitly justified

### 4. Consolidated workflow map (target state)

#### Canonical build and release chain

- [reusable-cmake-build.yml](workflows/reusable-cmake-build.yml) — universal build primitive
- [gate-pr-core.yml](workflows/gate-pr-core.yml) — parameterized PR release-critical test quality line consumer
- [benchmark-performance-gate.yml](workflows/benchmark-performance-gate.yml) — parameterized benchmark quality line consumer
- [build-mainline.yml](workflows/build-mainline.yml) — mainline build lane on develop
- [release-mainline.yml](workflows/release-mainline.yml) — release orchestrator
- [release-build-matrix.yml](workflows/release-build-matrix.yml) — matrix implementation of the release build contract
- [release-docker-image.yml](workflows/release-docker-image.yml) — downstream packaging consumer
- [release-winget.yml](workflows/release-winget.yml) — downstream delivery consumer
- [release-linux-distribution.yml](workflows/release-linux-distribution.yml) — downstream Linux package consumer
- [release-windows-distribution.yml](workflows/release-windows-distribution.yml) — downstream Windows package consumer

#### Canonical governance and support chain

- [gate-pr-core.yml](workflows/gate-pr-core.yml)
- [gate-pr-final-runtime-api.yml](workflows/gate-pr-final-runtime-api.yml)
- [gate-pr-merge-readiness.yml](workflows/gate-pr-merge-readiness.yml)
- [gate-workflow-guidelines.yml](workflows/gate-workflow-guidelines.yml)
- [maintenance-ci-health.yml](workflows/maintenance-ci-health.yml)
- [maintenance-build-issues.yml](workflows/maintenance-build-issues.yml)
- [compliance-governance-gates.yml](workflows/compliance-governance-gates.yml)

### 5. Deprecation and retirement policy

The following patterns are considered non-canonical and should be reduced or merged over time:

- near-duplicate setup blocks across multiple top-level workflows
- parallel release approval workflows with almost identical gating logic
- release package assembly distributed across both central and downstream workflows
- mixed build/release responsibilities in one file for packaging, governance, and publishing
- any workflow that creates a second artifact lineage without a clear consumer contract

### 6. Cutover rules

1. No new top-level workflow may be introduced unless it fills a missing responsibility not already covered by the canonical layers.
2. If a workflow duplicates another workflow's build or packaging logic, it must be merged or retired before release gating is considered complete.
3. Any consolidation change must keep [WORKFLOW_GUIDELINES.md](WORKFLOW_GUIDELINES.md) and [WORKFLOW_REGISTRY.md](WORKFLOW_REGISTRY.md) in sync.
4. Reusable workflows must remain the default choice for build and packaging logic; direct copy-paste implementation is a review blocker.
5. Downstream delivery jobs must consume from the canonical release artifact set, not generate a distinct, competing release identity.

### 7. Final target statement

The intended end-state is a single, clear CI/CD topology:

- fast policy gates at the top,
- one reusable build engine underneath,
- one canonical release orchestrator,
- downstream delivery consumers only,
- dedicated security and maintenance layers kept separate from runtime build and release logic.

This is the reference design for future workflow changes and should remain the default baseline for all workflow refactors.

## Critical Governance Rules (from WORKFLOW_GUIDELINES.md)

1. **Trigger Policy**: All workflows must constrain `push.tags` with `branches:` guard
2. **Concurrency**: All workflows must use qualified `group` names or `cancel-in-progress: false`
3. **Naming Convention**: Workflows must follow `Build:`, `Gate:`, `Release:`, `Maintenance:`, `Security:` prefixes
4. **Action Pinning**: All GitHub Actions must use SHA pinning (not `@latest` or `@main`)
5. **Registry Sync**: New workflows require WORKFLOW_REGISTRY.md update (enforce via pre-commit hook)

## Recent Updates

- **2026-10-29**: Reconciled the registry against the 99 active workflows; removed the stale community automation reference
- **2026-12-19**: Reconciled the registry inventory against 104 YAML files, disabled ten confirmed stale remote workflows, and consolidated downstream approval wrappers plus PR/file-size gates.
- **2026-11-09**: Added a PR-wide artifact-size gate; CI Doxygen, scan, benchmark, and issue-report outputs use workflow artifacts with explicit retention.
- **2026-09-26**: Comprehensive inventory of all 83 workflows; added categorization and governance scorecard
- **2026-09-09**: Initial lean registry (76 workflows documented)

## Next Steps: Pre-Commit Hook (Phase 3)

A pre-commit hook will enforce Registry sync on `git commit --allow-empty .github/workflows/*.yml`:
1. Scan for new workflow files
2. Verify all workflows are documented in REGISTRY
3. Block commit if discrepancy > 0 workflows

See `.github/pre-commit-hooks/workflow-registry-sync.sh` (Phase 3 implementation).
