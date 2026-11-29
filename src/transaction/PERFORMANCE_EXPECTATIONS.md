---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-11-29"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

Source level: 1; SOT domain: module-behavior. Canonical references: `benchmarks/benchmark_target_mapping.json`, `benchmarks/transaction/bench_transaction_throughput.cpp`, `benchmarks/transaction/bench_transaction_phase4.cpp`, `benchmarks/transaction/bench_transaction_dedicated_gates.cpp`, and `benchmarks/maintenance/bench_saga_compensation.cpp`. Related issue: #7390.

# PERFORMANCE_EXPECTATIONS — src/transaction

## Scope
- Modul: `src/transaction`
- Diese Datei dokumentiert die modulspezifischen, messbaren Performance-Erwartungswerte (Ops/s, Latenz, Throughput) für Release-Gates.
- Primärquelle: `benchmarks/benchmark_target_mapping.json` (Ziel-ID ↔ Benchmark-Fall). Die Werte sind Zielvorgaben aus dem Mapping, keine hier bestätigten Messergebnisse.

## Benchmark-Bezug
- Relevante Benchmark-Dateien:
  - `benchmarks/transaction/bench_transaction_throughput.cpp`
  - `benchmarks/maintenance/bench_saga_compensation.cpp` (Mapping source; not registered in `benchmarks/transaction/CMakeLists.txt`)
  - `benchmarks/transaction/bench_transaction_phase4.cpp`
  - `benchmarks/transaction/bench_transaction_dedicated_gates.cpp`

`TransactionBenchmarkFixture/ReadOnlyTransaction` performs ten deterministic
point reads through `Transaction::readEntityJson` per transaction from the
1,000 pre-populated entities and validates each result. This case has no
standalone expectation here; the existing target mapping is unchanged.

`TransactionBenchmarkFixture/MixedTransaction` reads each selected user's
stored JSON, updates its existing numeric balance, and writes the entity back
within the same transaction. Missing entities, invalid balances, failed writes,
and failed commits invalidate the benchmark run rather than being measured as
successful work.

The commit-latency, abort, savepoint, and OCC put/erase cases likewise validate
transaction creation and every measured write, savepoint operation, rollback,
and commit. A failed operation stops the case instead of allowing a partial
transaction to count as a successful iteration; OCC conflict outcomes remain
separately counted by the read-version/update case.

All `TransactionBenchmarkFixture` workloads use Google Benchmark's
`UseRealTime()`, so their reported rates and latencies use wall time rather
than CPU time. This measurement-mode change does not alter thresholds or
target mappings.

The TX-BM-01..04 cases in `bench_transaction_dedicated_gates.cpp` are skipped
via `SkipWithMessage`:
they exercise only in-process no-op stubs and are not commit/abort/2PC latency
or throughput evidence. Their targets remain unverified; the production-API
measurement follow-up and required evidence are tracked in
`src/transaction/ROADMAP.md`.

## Spezifische Erwartungswerte
Parametrisierte Benchmark-Fälle werden mit dem exakten Argument-Suffix angegeben,
wenn ein SLO nur für eine Workload-Größe gilt. So prüft der Comparator nicht
versehentlich Geschwisterfälle mit anderen Größen.

| Ziel-ID | Erwartungswert | Benchmark-Fall |
|---|---|---|
| TX-1 | P50 <= 100 us | `TransactionBenchmarkFixture/CommitLatency/1` |
| TX-2 | P99 <= 5 ms | `TransactionBenchmarkFixture/CommitLatency/100` |
| TX-3 | > 6 k/s (items_per_second = ops/s; one item is one committed transaction) | `TransactionBenchmarkFixture/WriteOnlyTransaction` |
| TX-4 | <= 5 ms | `TwoPhaseCommitFixture/TwoPhaseCommitLatency/5` |
| TX-5 | <= 20 ms | `SagaBenchmarkFixture/DatabaseWriteCompensation/50` |
| TX-6 | <= 1 us direct predictor-call latency | `DeadlockDetectionFixture/DeadlockDetectionOverhead_Predict` |
| TX-7 | < 5 % (benchmark counter: false_conflict_rate_percent) | `TransactionBenchmarkFixture/OccReadVersionAndUpdate` |
| TX-8 | > 90 % (benchmark counter: success_rate_percent) | `TransactionBenchmarkFixture/OccOptimisticPut` |
| TX-9 | > 5 k/s (items_per_second = ops/s; one item is one completed 2PC transaction) | `DistributedPhase4Fixture/DistributedThroughput_2PC_3Participants` |
| TX-10 | P99 <= 50 ms | `DistributedPhase4Fixture/DistributedThroughput_2PC_3Participants` |
| TX-11 | P99 <= 50 ms | `DistributedPhase4Fixture/DistributedThroughput_AbortPath` |

## Validierung
- **Zweiter Voll-CTest 2026-11-29:** 416/420 Tests bestanden in 9145.03 s.
  TX-3 bestand; TX-4 verfehlte mit 74.120 ms, TX-9 mit 65/s,
  TX-10 mit 58.100 ms p99 und TX-11 mit 59.116 ms p99 ihre bestehenden
  Gates. Das Audit-Gate und zwei Benchmark-JSONs scheiterten separat.
  Der anschliessende fokussierte Lauf dieser drei Benchmarks bestand; er
  ersetzt weder den Volltest noch die fehlgeschlagenen Transaktions-Gates.
- **Vollstaendiger VS-Code-CTest 2026-11-29:** 418/420 Tests bestanden in
  8758.74 s; `bench_lora_framework` und das Erwartungs-Postprocessing
  scheiterten. Das unveraenderte Mapping meldete TX-3 mit 5.229 k/s,
  TX-4 mit 91.340 ms, TX-9 mit 43.415/s und TX-10 mit 67.394 ms p99 als
  FAIL; TX-11 bestand mit 47.774 ms p99 bei 21 Aborts. Bei dieser Samplezahl
  entspricht nearest-rank-p99 dem Maximum. Die Messungen auf dem gemeinsam
  genutzten Rechner sind keine freigegebene Baseline. TX-3 hatte trotz
  erfolgreicher vorheriger Smokes im Volltest keinen stabilen Gate-PASS.
  Die beiden TX-3-Laeufe massen fuer zehn Puts 140.81 bzw. 120.31 us und
  fuer Commit 74.82 bzw. 65.08 us. Der separate Storage-Komponentenfall
  mass zehn sekundaere Writes mit 71.28 bzw. 52.45 us; er ist kein
  TransactionManager-End-to-End-Profil.
- **Direkte WAL-Diagnose 2026-11-29:** Der separate Fall
  `DistributedWALFixture/SynchronousAppendAndConfirm` misst einen
  `WALManager::append` mit `sync_on_write=true` und anschliessendes
  `flushDurable` fuer einen repraesentativen BEGIN-Eintrag mit drei
  Teilnehmerdeskriptoren. Er verwendet denselben WAL-Konfigurationstyp und
  dasselbe lokale Volume wie der DTM-Benchmark, aber keinen TransactionManager
  und keine Teilnehmeraufrufe; die vorbereitete JSON-Nutzlast wird ausserhalb
  der Messung erstellt. Die Bestaetigung fuehrt nach erfolgreichem synchronem
  Append keinen zweiten Flush aus. Drei direkte Wiederholungen mit je 342
  Samples ergaben 13.999/24.618/34.964 ms Mittelwert und
  133.956/178.730/396.438 ms p99; der anschliessende CTest-Fall mass
  6.063 ms im Mittel bei 63 Samples. Die starke Streuung auf dem gemeinsam
  genutzten Rechner schraenkt Vergleiche ein; die Werte sind keine freigegebene
  Baseline und isolieren nicht die einzelnen Schreib- und Sync-Systemaufrufe.
  Der Phase-4-CTest bestand als Benchmark, sein Postprocessing meldete jedoch
  weiterhin TX-9/10/11 als FAIL.
- **TX-4-Telemetriediagnose 2026-11-29:** Ein separater Diagnose-Build
  aktivierte die vorhandenen Sharding-Prometheus-Metriken nur fuer den
  TX-4-Testprozess; danach wurde der normale Benchmark-Build
  wiederhergestellt. Drei Wiederholungen mit je neun erfolgreichen Commits
  ergaben 74.316/66.003/63.053 ms Gesamtlatenz. Die mittleren
  Coordinator-Prepare-Phasen lagen bei 36.114/18.504/31.145 ms; die Summen
  der fuenf Teilnehmer-Prepare-Zeiten pro Transaktion bei
  36.017/18.402/31.044 ms. Die mittleren Phase-2-Zeiten lagen bei
  17.323/37.083/19.855 ms und die entsprechenden Teilnehmer-Commit-Summen
  bei 17.230/36.989/19.765 ms. Die Phasen laufen seriell; sie dominieren
  in diesen Messungen den Gesamtwert. Teilnehmerzeiten enthalten mehr als
  WAL-I/O, und aktivierte Metriken beeinflussen die Messung. BEGIN,
  Entscheidung und Abschluss liegen ausserhalb der genannten Phase-Summen.
  Paralleles Fan-out waere eine Vertrags- und Concurrency-Aenderung, keine
  nachgewiesene Einhaltung des 5-ms-Gates.
- **TX-3-Optimierung 2026-11-29:** Ein gueltiger leerer
  Sekundaerindex-Metadaten-Cache vermeidet im transaktionalen Indexpfad die
  Erzeugung ungenutzter Index-Arbeitsstrukturen. Ein Cache-Miss oder ein
  vorhandener Index verwendet unveraendert die regulaere Wartung; der
  relationale Write und die extern erforderliche Schema-Serialisierung bleiben
  bestehen. `WriteOnlyStorageComponents` ist ein separates diagnostisches
  RocksDB-Profil, kein TX-3-Ersatz: Es misst Primaer- und Sekundaer-Writes
  getrennt und verwendet nicht den TransactionManager. Dessen gemessene zehn
  Sekundaer-Writes sanken lokal von 99.57–114.77 auf 51.43–55.58 us.
  Drei TX-3-Wiederholungen nach der Aenderung erreichten 6.638, 6.768 und
  7.308 k/s; der VS-Code-Smoke mass 7.496 k/s und bestand TX-3. Das sind
  kurze lokale Messungen mit zusaetzlichen Clock-Countern, keine freigegebene
  Baseline. TX-4 blieb mit 104.206 ms FAIL. Ein separater anschliessender
  Phase-4-CTest-Smoke meldete TX-9 mit 42 Commits/s, TX-10 mit 124.933 ms
  p99 und TX-11 mit 171.216 ms p99 als FAIL; beide Smokes bestanden als
  Benchmark, nicht aber beim Erwartungs-Postprocessing.
- **TX-3-Phasendiagnose 2026-11-29:** `WriteOnlyTransaction` exportiert
  Mittelwerte fuer Begin inklusive Lookup, die zehn `putEntity`-Aufrufe und
  Commit (`begin_lookup_mean_us`, `puts_mean_us`, `commit_mean_us`). Vier
  Clock-Abfragen sowie Counter-Akkumulation liegen im gemessenen
  Benchmark-Zeitfenster; die Phasensumme umfasst nicht die gesamte
  Benchmark-Iteration. Drei direkte Release-Wiederholungen (0,5 s Mindestzeit,
  je 3214 Transaktionen) massen Begin/Lookup 3.92–4.13 us, zehn Puts
  136.92–143.40 us und Commit 51.39–109.08 us. Der Durchsatz lag bei
  3.936–5.190 k/s gegen >6 k/s; ein Commit-Ausreisser beeinflusste den
  dritten Lauf. Der vor Instrumentierung gemessene Vergleich lag bei
  5.150–5.302 k/s; die abweichenden Werte erlauben keine genaue
  Overhead-Aussage.
- `BM_WriteOnlyEntitySerialization` misst separat zweimalige Serialisierung
  von zehn vorbereiteten Entities mit der TX-3-Feldstruktur; ein Item ist eine
  Entity mit zwei Serialisierungen. Drei Wiederholungen massen 5.13–5.24 us
  pro Zehnergruppe. Das isolierte Ergebnis belegt weder die exakten
  Serialisierungskosten im Put-Pfad noch eine Gate-Verbesserung; die
  dominierenden Put-Kosten erfordern weitere Analyse. Beide Messungen sind
  lokale Diagnose, keine freigegebene Baseline.
- TX-4 behandelt nun jede nicht bestaetigte Transaktion, einschliesslich
  ABORTED, als Benchmark-Fehler statt deren Latenz als Commit zu werten. Ein
  gezielter Test mit voruebergehend ablehnendem Teilnehmer erzeugte den
  erwarteten Case-Fehler; die regulaere Teilnehmerkonfiguration wurde danach
  wiederhergestellt. Der anschliessende VS-Code-CTest-Smoke bestand als
  Benchmark; sein Postprocessing meldete TX-4 mit 97.570 ms als FAIL und
  TX-3 mit 5.737 k/s als WARN. Das ist kein vollstaendiger Suite-Lauf.
- **DTM-Phasendiagnose 2026-11-29:** TX-9/10 exportieren zusaetzlich
  `begin_mean_ms`, `prepare_mean_ms`, `commit_mean_ms` und die jeweiligen
  `*_max_ms`; TX-11 exportiert entsprechende Begin-/Abort-Counter. Die
  Mittelwerte zerlegen das unveraenderte Gesamtzeitfenster; zwei zusaetzliche
  Clock-Abfragen beim Commit und eine beim Abort liegen innerhalb dieses
  Fensters. Maxima sind Einzelphasen-Maxima, keine gepaarten Transaktionen
  und keine p99-Werte. Die Phasen umfassen jeweils den gesamten API-Aufruf
  einschliesslich Statuspruefung, nicht allein WAL-I/O.
  Drei direkte Release-Wiederholungen (0,5 s Mindestzeit, 54 Commits bzw.
  72 Aborts je Wiederholung) ergaben Begin/Prepare/Commit-Mittelwerte von
  3.835/6.112/10.461, 3.213/3.195/9.925 und 4.037/3.112/8.397 ms.
  Begin/Abort-Mittelwerte waren 4.176/8.068, 3.876/9.118 und 3.556/7.325 ms.
  Commit-Maxima lagen zwischen 62.960 und 128.458 ms, Abort-Maxima zwischen
  57.383 und 80.726 ms; einzelne Spikes traten auch in Begin und Prepare auf.
  TX-9 erreichte 49.0–64.3 Commits/s, TX-10 p99 72.7–176.2 ms und TX-11
  p99 60.2–84.0 ms; alle drei Gates bleiben verfehlt. Bei weniger als 100
  Samples ist p99 das Maximum. Diese Messung weist keine einzelne WAL- oder
  Scheduler-Ursache nach und ist keine freigegebene Baseline.
- **Windows-Diagnose 2026-11-29:** Der Gesamtlauf vom 2026-11-28 enthaelt
  fuer TX-3 zwei Messungen derselben Workload: 3.886 k/s
  (`bench_transaction_throughput`, 720 Iterationen) und 5.939 k/s
  (`bench_transaction_throughput_wave_a_smoke`, 1567 Iterationen). Der
  Comparator verwendet bei doppelten Faellen die Messung mit mehr Iterationen;
  die WARN-Einstufung darf nicht als stabiler Durchsatz interpretiert werden.
  Drei anschliessende direkte Release-Wiederholungen (je 0,5 s Mindestzeit)
  ergaben 5.019, 5.552 und 5.045 k/s, alle unter >6 k/s.
- Die gleiche Diagnose ergab fuer TX-4 drei Mittelwerte von 105.289, 107.602
  und 222.862 ms (je 5 Transaktionen), fuer TX-9 31.65, 31.64 und 38.32
  Commits/s, fuer TX-10 p99 168.946, 162.327 und 91.015 ms (je 33 Samples)
  sowie fuer TX-11 p99 1765.603, 74.644 und 90.278 ms (je 43 Samples).
  Diese kurzen, stark streuenden lokalen Messungen sind keine freigegebene
  Baseline; bei weniger als 100 Samples ist nearest-rank-p99 das Maximum.
- Ein separater lokaler Probeversuch auf demselben C:-Volume mass 50
  sequenzielle 512-Byte-Dateischreibungen mit `FileStream.Flush(true)`:
  Median 2.801 ms, p95 9.647 ms, Maximum 69.865 ms. Das ist keine direkte
  Profilierung der WAL-Implementierung, stuetzt aber die I/O-Hypothese:
  DTM bestaetigt BEGIN, PREPARE, Entscheidung und Abschluss dauerhaft; der
  Sharding-2PC-Pfad bestaetigt zusaetzlich Teilnehmer-WALs. Das sequenzielle
  TX-9-Profil kann 5000 Commits/s nur bei unter 0,2 ms mittlerer Gesamtlatenz
  erreichen. Keine Dauerhaftigkeits- oder Fencing-Grenze wurde abgeschwaecht.
  Erforderlich bleiben gezieltes WAL-/CPU-Profiling, eine sichere Optimierung
  mit Crash-Recovery-Tests sowie erneute Messung auf dokumentierter Hardware.
- TX-1/TX-2: `CommitLatency` exportiert `p50_real_time` bzw. `p99_real_time` als nearest-rank-Perzentil einzelner `steady_clock`-Samples ausschließlich um den erfolgreichen `commitTransaction`-Aufruf; Setup und Writes liegen außerhalb dieses Messfensters. Der Comparator wertet diese Felder in `time_unit=us` aus. Lokale Release-Messwerte müssen weiterhin erhoben werden.
- TX-6 verwendet einen absoluten, direkt messbaren Grenzwert von 1 µs; es wird kein relatives Prozentverhältnis zu einem Transaktions-Baseline-Lauf behauptet. TX-7 und TX-8 deklarieren die exportierten Prozentzähler explizit, sodass der Comparator die Verhältnisse statt beliebiger Zeit- oder Durchsatzwerte prüft.
- TX-7 zählt konfliktbedingt abgebrochene OCC-Updates geteilt durch alle abgeschlossenen Versuche. Weil der Benchmark seriell läuft, sind solche OCC-Konflikte in diesem Profil false conflicts; andere Fehler brechen die Messung ab. TX-8 ist ausdrücklich ein nicht konkurrierender Einzelthread-Insert-Baseline-Fall, keine Contention-Messung.
- TX-3 bereitet pro Iteration zehn Entities mit festem Zufalls-Seed während `PauseTiming()` vor. Die gemessene Transaktion behält `beginTransaction`, Entity-Lookup, zehn `putEntity`-Aufrufe und Commit bei; Zufallswert- und Entity-Konstruktion sind nicht Teil der Transaktionsrate.
- TX-4 nutzt `UseRealTime()`, weil der gemessene 2PC-Pfad auf synchrone WAL-I/O wartet. So basieren Latenz und `kIsRate`-Durchsatzcounter auf Wandzeit statt CPU-Zeit; eine auf null gerundete CPU-Zeit darf kein `Infinity`-JSON erzeugen.
- TX-5 prüft Forward-Writes und Compensation-Erases; sein gemeldeter `real_time`-Wert ist nun mittels `UseManualTime()` die reine Kompensations-Wandzeit für den größten registrierten 50-Write-Fall. Das simulierte `SimpleCompensation`-Fallback wurde entfernt, und jedes Saga-Fixture bekommt ein isoliertes DB/WAL-Verzeichnis.
- Lokale TX-3-Messungen am 2026-11-21 sind nicht stabil: Zwei Smoke-Läufe mit `--benchmark_min_time=0.2s` ergaben 5.145 k/s (FAIL) und 6.003 k/s (knapper PASS). Drei Wiederholungen mit `--benchmark_min_time=1s` ergaben 5.185, 5.921 und 6.040 k/s (Mittelwert 5.715 k/s, CV 8.11 %). Das belegt keine reproduzierbare Erfüllung des bestehenden Ziels von >6 k/s und ist keine neue Baseline; Mapping und Schwelle bleiben unverändert.
- Der registrierte CTest-Smoke vom 2026-11-21 maß für TX-3 5.281 k/s (FAIL), für TX-4 90.418 ms gegen 5 ms (FAIL) und für TX-6 1.263 µs gegen 1 µs (FAIL). Diese kurz laufende, lokale Smoke-Evidenz ist keine Regressions-Baseline und ersetzt keine repräsentative Wiederholungsserie.
- Der erneute CTest-Lauf `bench_transaction_throughput_wave_a_smoke` vom 2026-11-21 (lokaler Release/Ninja-Build) maß TX-3 mit 5.596 k/s gegen >6 k/s, TX-4 mit 55.744 ms gegen <=5 ms und TX-6 mit 1.161 µs gegen <=1 µs; alle drei Gates bleiben verfehlt. Für TX-6 wurde die Erzeugung zufälliger Candidate-Strings aus der gemessenen Schleife verlagert; gegenüber dem unmittelbar vorherigen Wert von 1.283 µs ist dies eine Verbesserung, aber kein Gate-Pass. Schwellenwerte und Zielzuordnungen bleiben unverändert. Der lokale Smoke ist diagnostisch, nicht repräsentativ und keine Release-Baseline.
- Der CTest-Lauf `bench_transaction_throughput_wave_a_smoke` vom 2026-11-22 bestand den Benchmark-Smoke vor der anschließenden Wiederverwendung des TX-3-Entity-Vektors; TX-3 maß 2.036 k/s, TX-2 29.316 ms, TX-4 117.005 ms und TX-6 1.547 µs, jeweils außerhalb des bestehenden Gates. Drei direkte TX-3-Wiederholungen mit `--benchmark_min_time=1s` ergaben in diesem Stand im Mittel 2.164 k/s bei 29,14 % CV. Der nachgelagerte globale Postprozessor schlug erwartungsgemäß auch wegen 150 nicht ausgeführter Erwartungswerte fehl. Diese lokalen Werte sind diagnostisch und keine repräsentative Baseline; Grenzwerte und Zuordnungen bleiben unverändert.
- Nach Wiederverwendung des Entity-Vektors in TX-3 ergaben drei direkte Wiederholungen mit `--benchmark_min_time=1s` 5.876, 4.555 und 4.564 k/s (Mittelwert 4.998 k/s, CV 15,20 %). Die Entity-Konstruktion und -Zerstörung liegt damit außerhalb der gemessenen Transaktion; TX-3 verfehlt das unveränderte Ziel weiterhin, und eine CTest-Wiederholung dieses Quellstands steht noch aus.
- Der folgende CTest-Lauf vom 2026-11-22 nach dem TX-4-`UseRealTime()`-Fix bestand `bench_transaction_throughput_wave_a_smoke`; TX-3 maß 5.051 k/s und TX-4 423.301 ms, beide weiterhin außerhalb ihrer Gates. TX-6 bestand das 1-µs-Gate. Der Postprozessor akzeptierte die Benchmark-JSONs und meldete nur TX-3/TX-4 als Leistungsfehler; zusätzlich blieben 150 globale Ziele nicht ausgeführt. Drei direkte TX-6-Wiederholungen nach Wiederverwendung des begrenzten Pair-Key-Scratch-Puffers maßen 0.516, 0.553 und 0.621 µs (Mittelwert 0.563 µs). Der direkte TX-4-Export für 3 und 5 Shards war ebenfalls strict-JSON-valide und enthielt endliche Durchsatzwerte. Die Smoke-Messungen sind nicht repräsentativ und keine Release-Baseline.
- Nach Herabstufung der regulären Commit-/Rollback-Erfolgsmeldungen in `TransactionManager`, `DistributedTransactionManager` und `TwoPhaseCommitCoordinator` von INFO auf DEBUG ergab ein direkter Release-Lauf am 2026-11-22 (je Fall 1 s Mindestzeit, 3 Wiederholungen) für TX-3 5.247 k/s im Mittel (CV 1,25 %) und für TX-4/5 Shards 85,9 ms Median bzw. 88,2 ms Mittel (CV 10,71 %). Beide unveränderten Gates bleiben verfehlt; dies ist lokale Diagnostik, keine repräsentative Baseline. WAL-Synchronisierung und Fencing blieben unverändert.
- `OccReadVersionAndUpdate` liest jetzt den gespeicherten Zähler und schreibt den inkrementierten Wert mit der gelesenen OCC-Version; committed und konfliktbedingt abgebrochene Transaktionen werden getrennt gezählt. Der frühere `BM_TransactionContention`-Fall war wegen `Threads(1)` und fehlendem Read-Modify-Write keine Contention-Messung; er heißt nun `BM_TransactionHotKeyOverwrite` und ist kein TX-3-Fallback.
- `BM_TransactionConcurrentCommitUniform`, `BM_TransactionConcurrentCommitHotKey` und `BM_TransactionConcurrentCommitDisjoint` laufen mit 1, 8 und 32 Google-Benchmark-Workern auf einer gemeinsam genutzten RocksDB-Instanz und einem gemeinsamen `TransactionManager`. Jeder Versuch liest Version und Wert, inkrementiert den gespeicherten Zähler und committet per OCC. Die Hot-Key-/Uniform-Profile zählen OCC-Konflikte als Aborts; im Disjoint-Profil hat jeder Worker einen eigenen vorbereiteten Schlüssel. Es gilt `attempted = committed + aborted`; Retries sind 0, da die Fälle keine Wiederholung implementieren.
- Die Concurrent-Commit-Profile messen die vollständige Wandzeit vom Transaktionsbeginn bis Commit oder Konflikt-Rollback. `mean_worker_p50_us`, `mean_worker_p95_us` und `mean_worker_p99_us` sind nearest-rank-Perzentile je Worker, anschließend von Google Benchmark über die Worker gemittelt; sie sind keine gepoolten Perzentile über alle Samples.
- `BM_TransactionConcurrentAbortDisjoint` führt dasselbe Read-Modify-Write auf einem je Worker eigenen Schlüssel aus und misst bis zum bestätigten `rollbackTransaction`; jeder gemessene Versuch wird als Abort gezählt, Commits und Retries bleiben null. `BM_TransactionConcurrentLockWait` verwendet den echten `LockManager` des `TransactionManager`: Ein separater Holder gibt den gemeinsamen exklusiven Lock erst frei, nachdem alle Benchmark-Worker nachweislich in der Warteschlange stehen. So durchläuft jeder `acquireLock`-Aufruf bei 1, 8 und 32 Workern den blockierenden Wait-Pfad. Lock-Versuche, Erfolge, Timeouts, Denials und Wartelatenzen werden separat exportiert; dies ist keine vollständige Transaktions- oder Commit-Latenz.
- Für Abort- und Lock-Wait-Profile sind `mean_worker_p50_us`, `mean_worker_p95_us` und `mean_worker_p99_us` nearest-rank-Perzentile je Worker, anschließend von Google Benchmark über die Worker gemittelt. Die lokalen Smoke-Ergebnisse validieren nur Ausführung und Counter-Form; sie begründen weder SLO noch Release-Baseline.
- Reproduzierbare Release-Läufe verwenden `benchmarks/run_benchmarks_msvc.ps1`, das Revision/Dirty-Status, Binary-Hashes, CMake-Cache-Hash und ausgewählte CMake-Optionen, CPU/RAM, Betriebssystem, Volume-/Dateisystem-Metadaten, Benchmark-Argumente, Warm-up, Wiederholungen und die Pfade zu unveränderten Google-Benchmark-Roh-JSONs in `run_manifest.json` erfasst. Volume-Metadaten beschreiben weder das physische Laufwerksmodell noch I/O pro Operation.
- Das gemeinsame Transaktionsfixture seedet pro Programmstart 129 Entities: 1 Hot-Key, 64 Uniform-Keys, 32 worker-disjunkte Commit-Keys und 32 worker-disjunkte Abort-Keys. Die RocksDB- und WAL-Pfade liegen unter dem OS-Temp-Verzeichnis als `bench_transaction_concurrency_<run-id>/` und werden nach Prozessende entfernt.
- Reproduzierbarer Windows-Release-Aufruf (fünf Wiederholungen, 0,5 s Warm-up und 1 s Mindestmesszeit je Google-Benchmark-Lauf):
  ```powershell
  # Run from the ThemisDB checkout root.
  .\benchmarks\run_benchmarks_msvc.ps1 `
    -Config Release `
    -BuildRoot .\build-msvc-windows-bench `
    -Filter '^bench_transaction_throughput\.exe$' `
    -BenchmarkFilter '^BM_TransactionConcurrent(Commit|Abort|LockWait)' `
    -MinTime 1s `
    -WarmupTimeSeconds 0.5 `
    -Repetitions 5 `
    -TimeoutSeconds 900 `
    -OutRoot benchmarks\benchmark_results
  ```
  Der Lauf schreibt `bench_transaction_throughput.json` unverändert neben `run_manifest.json` unter `benchmarks/benchmark_results/<timestamp>/`. Das Ergebnis dieses lokalen Aufrufs ist zunächst nur Messmaterial; ein Regression-Budget wird erst aus einem geprüften, repräsentativen und freigegebenen Baseline-Lauf abgeleitet.
- Letzter lokaler Fünf-Wiederholungs-Lauf vom 2026-11-21: Release/Ninja, AVX2 an, ASAN aus; Intel Core i9-10900K, 20 logische Prozessoren, NTFS-Volume unter `C:\Projects\ThemisDB`. Er erfasste 75 Iterationszeilen (15 Fälle × 5 Wiederholungen) und bestand die Outcome-/Lock-Wait-Counter-Prüfungen. Der Manifest-CV (Stichproben-Standardabweichung / Betrag des Mittelwerts) markiert 3 von 15 Durchsatz-Metriken und 9 von 45 Worker-Perzentil-Metriken als >5 %. Auffälligster Wert: `mean_worker_p99_us` beim Lock-Wait/1 Worker mit CV 71,78 %; die 1-Worker-Konfiguration hat keinen konkurrierenden Warte-Worker und ist daher kein repräsentatives Lock-Wait-Profil. Der Worktree war dirty; der Lauf ist weder freigegebene Baseline noch Performance-Gate. Physisches Laufwerksmodell und Patch-Snapshot wurden nicht erfasst.
- Rohdaten: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-cv\20261121_110337\bench_transaction_throughput.json`; Metadaten und 60 CV-Diagnosen: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-cv\20261121_110337\run_manifest.json`.
- Längerer Diagnoselauf derselben 5 auffälligen Mehrthread-Fälle (2026-11-21, 2 s Warm-up, 2 s Mindestmesszeit, 5 Wiederholungen): 25 Rohmessungen, 6 von 20 CV-Metriken >5 %. Die Durchsatz-CVs von Disjoint/8, Uniform/32 und Lock-Wait/8/32 sanken auf 1,26 %, 2,33 %, 4,04 % bzw. 1,02 %; Hot-Key/32 blieb bei 5,93 % Durchsatz-CV und 6,36–9,74 % CV der Latenzperzentile. Lock-Wait/8 p99 lag noch bei 9,20 %. Das spricht für stabilere breite Profile bei längerer Messzeit, aber weiterhin für hohe Tail-Schwankung unter extremer Hot-Key-Konkurrenz. Dieser Diagnoselauf hatte ebenfalls einen dirty Worktree und wird nicht als Baseline verwendet.
- Erweiterte Diagnose-Rohdaten: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-extended\20261121_110741\bench_transaction_throughput.json`; Manifest und CV-Werte: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-extended\20261121_110741\run_manifest.json`.
- Zehn-Wiederholungs-Nachmessung von Hot-Key/32 und Lock-Wait/1 (je 2 s Warm-up und Mindestzeit): 20 Iterationszeilen, 8 CV-Metriken; sechs blieben >5 %. Hot-Key/32 zeigt 7,84 % Durchsatz-CV und 8,66–11,79 % Perzentil-CV. Lock-Wait/1 Durchsatz-CV beträgt 3,88 %, p50-CV 2,96 %, aber p99-CV bleibt 20,46 % bei einem mittleren p99 von 4,12 µs. Das stützt die Einordnung als sporadischer Scheduling-Tail bei kurzer Ein-Worker-Wartezeit, nicht als throughput-Instabilität.
- Hot-Key-/Lock-Wait-Nachmessungs-Rohdaten: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-tail\20261121_110912\bench_transaction_throughput.json`; Metadaten: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-tail\20261121_110912\run_manifest.json`. Zehn Wiederholungen für die zwei verbleibenden Fälle: `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-tail10\20261121_111020\bench_transaction_throughput.json` und `C:\Projects\ThemisDB\benchmarks\benchmark_results\transaction-wave1-tail10\20261121_111020\run_manifest.json`.
- TX-4 ordnet den 5-Teilnehmer-2PC-Fall `TwoPhaseCommitFixture/TwoPhaseCommitLatency/5` zu; Coordinator und Teilnehmer nutzen eindeutige WALs und gültige per-shard Fencing-Tokens. Storage-Anwendung bleibt no-op; der nicht vergleichbare Single-Node-`MixedTransaction`-Fallback wurde entfernt. Erfolgreich gezählte Durchsatz-Items des Phase-4-2PC-Benchmarks sind bestätigte Commits, und der Abort-Pfad prüft nach dem Aufruf den terminalen `ABORTED`-Status.
- `TwoPhaseCommitFixture` verwendet pro Lauf eindeutige Coordinator- und Teilnehmer-WALs sowie einen epoch-1-Test-Fencing-Provider, passend zu den expliziten In-Process-Teilnehmern. Ohne WAL oder gültige Fencing-Tokens schlagen echte Commits fail-closed fehl. Null-Storage-Callbacks bedeuten, dass der Fall Protokoll-/WAL-Arbeit misst, nicht persistente Anwendungswrites.
- Phase-4 latency percentiles now use nearest-rank order statistics over the measured steady-clock samples, rather than the shared fixed-bucket histogram (whose `floor(count * p)` rank becomes zero for small sample counts). The benchmark exports `p95_real_time` and `p99_real_time` in its declared `time_unit` for comparator evaluation.
- TX-9 maps the existing AC-17 internal gate (5,000 transactions/s) to the benchmark's completed-transaction `items_per_second`. Three local runs on 2026-11-21 measured 47.09, 16.07, and 61.83 transactions/s; each reported `gate_pass=0`. This is a mock-participant/coordinator-WAL microbenchmark, not evidence of networked or production 2PC throughput.
- The 2026-11-21 CTest phase-4 smoke measured 0.008 k/s for the three-participant throughput case (TX-9), 366.555 ms P99 for the commit case (TX-10), and 83.758 ms P99 for the abort case (TX-11). These results failed the existing short-run smoke gates and remain non-representative local evidence; they do not establish a release baseline.
- The 2026-11-22 CTest phase-4 smoke passed its benchmark executable but failed postprocessing: TX-9 measured 0.032 k/s, TX-10 97.271 ms P99, and TX-11 97.019 ms P99. The remaining 154 expectation targets were not run in this selective smoke. These values fail the unchanged gates and are local diagnostic evidence only.
- Ein direkter Release-Lauf von `bench_transaction_phase4` am 2026-11-22 (TX-9/TX-11, je 1 s Mindestzeit und 3 Wiederholungen, nach Umstellung routinemäßiger Transaktions-Erfolgsmeldungen auf DEBUG) maß für TX-9 durchschnittlich 24,206 Transaktionen/s und 194,644 ms mittleres P99; für TX-11 38,829 Aborts/s und 661,675 ms mittleres P99. Beide unveränderten AC-17-Gates verfehlten das Ziel deutlich; TX-11 zeigte 70,79 % CV. Die lokale Messung ist stark schwankende Diagnostik, keine Release-Baseline.
- TX-10/TX-11 map the existing AC-17 P99 gates for commit and abort paths. After correcting percentile calculation, a local run measured 51.64 ms and 52.51 ms respectively against the existing 50 ms limit: commit is within the comparator's 5% warning margin, while abort exceeds that margin and fails. The earlier bucket-based values understated these tails and are not valid evidence.
- Durable WAL append paths no longer issue a second `flushDurable()` immediately after `WALManager::append()` has already synchronously flushed under `sync_on_write=true`. Buffered WAL configurations still require and perform an explicit durable flush, and the five TX-4 participants still retain synchronous participant WAL writes and fencing. This removes redundant I/O without changing sync policy or durability guarantees; it does not make the required stable-storage operations free, so the existing TX-4/TX-9/TX-10/TX-11 targets remain independently gated by storage latency and must be remeasured.
- The Phase-4 AC-17 commit and abort cases export `attempted`, `committed`, `aborted`, and `retried` counters. Retries are explicitly zero because neither case implements retries; the commit case counts only successful commits, while the abort case counts transactions verified in the terminal `ABORTED` state.
- The AC-14–AC-16 phase-4 lifecycle cases and local read/write, savepoint, OCC, and 2PC benchmark cases export the same outcome counters for measured transactions. Setup work is excluded; rollback cases count verified rollbacks as aborted, OCC version conflicts count as aborted attempts, and predictor-only TX-6 calls are not transaction attempts. Retries are zero because these benchmarks do not implement retries.
- Erwartungswerte gelten erst als erfüllt, wenn die zugeordneten Benchmarks im Release-Profil reproduzierbar ausgeführt wurden und die Zielwerte erreichen. Ein einzelner lokaler Lauf belegt keine allgemeine oder release-repräsentative Leistung.
- Bei `proxy`/`not_measurable`-Ziel-IDs ist ein dedizierter Messpfad als Folgeaufgabe zu tracken; bis dahin gilt das dokumentierte Proxy-Ziel.

## Sourcecode Verification (Module: transaction/performance)

- Gepruefte Benchmark-Quellen:
  - `benchmarks/transaction/bench_transaction_throughput.cpp`
  - `benchmarks/transaction/bench_transaction_phase4.cpp`
  - `benchmarks/bench_saga_compensation.cpp`
- Gepruefte Ziel-Fall-Zuordnung:
  - Commit, read-only, write-only, mixed, OCC paths in `TransactionBenchmarkFixture`
  - Distributed 2PC throughput and latency paths in `DistributedPhase4Fixture` (TX-9..11; in-process mock participants)
  - Compensation path in `SagaBenchmarkFixture`
- Ergebnis:
  - TX-5 maps to a benchmark outside the transaction benchmark CMake directory; TX-9..11 map the AC-17 mock-participant cases in `bench_transaction_phase4.cpp`.
  - Registered transaction targets are declared in `benchmarks/transaction/CMakeLists.txt`; local measurements are not representative release baselines.
