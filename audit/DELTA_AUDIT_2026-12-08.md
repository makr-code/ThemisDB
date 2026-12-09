---
Author: "ThemisDB Contributors"
Created: "2026-12-08"
Last Updated: "2026-12-08"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Delta-Audit 2026-12-08 — Implementierung ist keine Freigabe

## Management-Zusammenfassung

Seit dem [Referenzaudit vom 1. Dezember](IMPLEMENTATION_AUDIT_2026-12-01.md)
wurden Trust-, Query-, LLM-, Transaktions- und Recovery-Grenzen materiell
bearbeitet. Die unten klassifizierten Diffs enthalten konkrete Implementierungen
und Regressionstestquellen, nicht nur geänderte Roadmap-Häkchen. Daraus folgt
**keine Produktionsreife, Zertifizierung oder GA-Freigabe**.

F-01 bis F-06 bleiben als Nachweis-/Freigabefindings offen. Insbesondere fehlen
weiterhin autoritative C3-Dauerlast- und C4-Compliance-Abnahmen, aktuelle
Wave-D-Drills/Soaks und menschliche Release-/Operations-Sign-offs.
Zusätzlich ist am Prüf-SHA der Live-Lauf `Gate: PR Core` fehlgeschlagen:
zwei Workflow-Regressionen melden ein fehlendes Benchmark-Executable im
Producer-Artefakt. Der nachgelagerte Build-Components-Orchestrator wurde
übersprungen. Eine grüne Summary oder Evidence-Ledger-Aufzeichnung ersetzt
dieses Ergebnis nicht.

Dieser Bericht ist eine öffentliche, bereinigte Review-Fassung für
[#8933](https://github.com/makr-code/ThemisDB/issues/8933) im bestehenden
Draft-PR [#8934](https://github.com/makr-code/ThemisDB/pull/8934), keine
Runtime-Remediation und keine automatische Merge-Empfehlung. Der PR wurde
gegen `develop` live als offen/Draft bestätigt; menschliche Prüfung steht aus.

## Revision, Vergleich und Suchregeln

| Merkmal | Gepinnter Wert / Abgrenzung |
|---|---|
| Prüfobjekt | `develop` **`d16a7b5d176eaf49642c1474c42d54f5c050fbc5`**, [Commit](https://github.com/makr-code/ThemisDB/commit/d16a7b5d176eaf49642c1474c42d54f5c050fbc5), Commitzeit 2026-12-08T08:08:34Z |
| Beobachtung | Beginn 2026-12-08T08:52Z; GitHub-Statusabfragen am selben Vormittag. Keine Aussage über spätere Runs, Retention oder Branch-Fortschritte. |
| Arbeitsbranch | `copilot/audit-refresh-delta-audit`; Start `d93d7ee5009b466ac43bc106c6a99c6ff7b05207` ist ein Plan-Commit mit dem Prüfobjekt als Parent, nicht das untersuchte `develop`-HEAD. |
| Vergleichsbasis | **`71ee648fca9dab378c225e49d8e3839730e14212`**, die im Referenzaudit genannte `develop`-Basis; Commitzeit 2026-12-01T07:28:39Z |
| Historischer Audit-Start | `bc3b1ca3d5afd1d671179b25e55cfafe9f7b61a4`; Bericht-Commit `e3f02162f499b63ce6aaed685c6fca4e01379c20`; Integration über #8483 |
| Merge-Basis | `git merge-base 71ee648… d16a7b5…` liefert `71ee648fca9dab378c225e49d8e3839730e14212`. |
| Delta | Graphbereich `71ee648…d16a7b5…`, nicht bloß „seit Mitternacht“; zusätzlich Kalenderabgleich der GitHub-Suche |

Repository-Wurzel der lokalen Prüfung:
`/home/runner/work/ThemisDB/ThemisDB`. Evidenzpfade unten sind relativ zu dieser
Wurzel; Zeilenangaben beziehen sich ausschließlich auf das Prüfobjekt. Für
historische Diffs gilt der jeweils genannte Merge-Commit, nicht der heutige
Branchname.

Reproduzierbare Auswahl:

```bash
R=/home/runner/work/ThemisDB/ThemisDB
B=71ee648fca9dab378c225e49d8e3839730e14212
T=d16a7b5d176eaf49642c1474c42d54f5c050fbc5
git -C "$R" merge-base "$B" "$T"
git -C "$R" log "$B..$T" --format='%H %s' --grep='Merge pull request'
git -C "$R" log --first-parent "$B..$T" --format='%H %s'
# Je PR-Merge M: tatsächlichen Integrationsdiff gegen Parent 1 prüfen.
git -C "$R" diff "$M^1" "$M" -- . ':(exclude).github/agents'
# Endzustand und direkte Änderungen zusätzlich prüfen:
git -C "$R" diff --name-status "$B" "$T" -- . ':(exclude).github/agents'
```

GitHub-Suche: `repo:makr-code/ThemisDB is:merged base:develop
merged:2026-12-01..2026-12-08`, drei Seiten mit je höchstens 100 Ergebnissen,
`incomplete_results=false`. Die Suche meldet **215** Einträge; der lokale
Graphfilter findet **197** PR-Merge-Subjects. #8471 liegt vor der Basis,
#8475 ist die Basis selbst. Die übrigen Differenzen werden in der
Abdeckungsmatrix gesondert behandelt. Die im Auftrag genannten **143** sind
damit weder Nenner noch Qualitätskennzahl dieses Audits.

Der verfügbare Bereich enthält 803 Commits (`--ancestry-path`: 788,
dieselben 197 PR-Merges). First-Parent allein liefert 61 Einträge:
8 PR-Merges, 24 Synchronisationsmerges und 29 direkte Commits. Eine reine
First-Parent-PR-Suche würde daher materielle Änderungen übersehen.

**Historiengrenze:** Der Clone ist shallow. Nachladen mit
`--shallow-since=2026-11-30` machte die Basis und zahlreiche Merge-Diffs
verfügbar; weitere `--unshallow`/`--depth`/`--deepen`-Versuche scheiterten mit
`error in object: unshallow 182bc7d7…`. Der nachgewiesene Merge-Base und
verfügbare Diffs sind nutzbar; eine vollständige, unveränderte Remote-Historie
wird daraus nicht behauptet. Kalenderliste, Graphfilter und direkte Commits
werden deshalb nicht stillschweigend gleichgesetzt.

**Filter:** einbezogen sind Trust/Auth/Audit, Locks/2PC/MVCC, Query/LLM/Modelle,
Raft/Recovery und ausführungs-/releasewirksame CI-/Packaging-Verträge.
Generierte Architektur-/Reifegradberichte, reine Navigation und Tooling-Updates
werden nur auf Scope/Statuswirkung gesichtet, nicht als Runtime-Nachweis
gezählt. Nicht gelesen werden Agent-Instruktionsdateien; private
Plugin-Inhalte, vertrauliche Pentestdetails und Produktionsdaten sind außerhalb
des Scopes. Große generierte Löschblöcke sind keine Datei-für-Datei-Codeprüfung.

## Evidenzmodell

| Stufe | Bedeutung | Nicht daraus ableitbar |
|---|---|---|
| I — Implementierung | konkrete Logik im gepinnten Source / Integrationsdiff | erfolgreiche Ausführung oder vollständige Produktionsverdrahtung |
| T — Testquelle | Assertions und ggf. CMake-/CTest-Registrierung vorhanden | gebaut, entdeckt und erfolgreich ausgeführt |
| E — Ausführung | bestimmter Run, SHA, Job/Schritt und Ergebnis nachgesehen | dass übersprungene Jobs oder andere Konfigurationen bestanden |
| A — Artefakt | ID, Herkunft, Digest, Retention und Abrufstatus getrennt erfasst | fachlich vollständiges Acceptance-Bundle oder verifizierter Paketinhalt |
| H — Abnahme | autorisierte menschliche, scope-/releasegebundene Unterschrift | aus Merge, geschlossenem Issue, grünem Bot-Job oder Roadmap-Häkchen ableitbar |

Die Source-/Testmatrix unten liefert I/T, sofern ausdrücklich genannt.
**Für diese Runtime-Änderungen wurde hier kein neuer Build, CTest, Benchmark,
Pentest, TSAN-, Hardware-, Recovery- oder Dauerlastlauf ausgeführt.**
Nicht einzeln verifizierte PR-Testbehauptungen werden nicht als E übernommen.
Für keine fachliche Gate-Schließung wurde H nachgewiesen.

## Zusätzlich sichtbar gewordene Risiken

- **D-01 — hoch, Ausführungs-/Releaseblocker (F-02/F-06):** Der aktuelle
  PR-Core-Run scheitert an der Producer-/Consumer-Benchmark-Artefaktgrenze
  (Run/Job/Fehler unten). Kein Nachweis eines bestandenen vollständigen
  `release_critical` am Kandidaten; nicht als bloßer kosmetischer Lintfehler
  behandeln. Follow-up: Artefaktlayout und registriertes Executable im
  zuständigen CI-Task korrigieren, danach kandidatengebunden neu ausführen.
- **D-02 — mittel, aktuelle Provider-/Vertragslücke:** Im Hostadapter verwirft
  `src/main_server.cpp`:219 `bind_vars_json`; `validate`:233-235 meldet ohne
  Queryprüfung Erfolg. Die gRPC-Servicekonstruktion:2865-2873 übergibt einen
  leeren `IVectorIndex`-Provider. AQL-Wiring ist damit nicht gleich vollständige
  Bind-Parameter-/Validierungs-/Vector-Unterstützung. Source-Sichtung, kein
  hier ausgeführter Exploit oder End-to-End-Repro; keine Aussage, dass alle
  Transportpfade betroffen sind. Follow-up: veröffentlichte Verträge mit dem
  konkreten Hostpfad abgleichen, fehlende Fähigkeiten explizit verweigern oder
  korrekt verdrahten und über den echten Transport testen.
- **D-03 — offene Funktions-/Recoverygrenze, kein neuer bewiesener Exploit:**
  Die direkte Nacharbeit `635f27b728c0a31db2888f37ee8e1e375996c416`
  deaktiviert unsichere Pseudo-2PC-gRPC-Pfade bewusst. Fail-closed ist
  sicherer als falscher Erfolg, aber kein produktiver verteilter Commit.
  RPC-Namens-/API-Präsenz darf nicht als vollständiger 2PC-/MVCC-/Failover-
  Nachweis ausgegeben werden.

Diese Punkte erweitern den Nachweisbedarf; sie sind keine Runtime-Änderungen
dieses PRs. Insbesondere D-02 ist ein Endzustandsbefund, keine ohne weitere
Bisektion bewiesene Regression eines einzelnen PRs.

## F-01 bis F-06 — Reconciliation

Schweregrade sind Audit-/Release-Risiken, keine CVSS-Werte.

| Finding | Alter Status (2026-12-01) | Neuer Stand am Prüf-SHA | Beleg / verbleibender Nachweis |
|---|---|---|---|
| **F-01 Hoch — Wave C / C3 / C4** | offen; C3 `pending`, C4 `in_progress`; Produktionslogger-Testquelle und Soak-Registrierung vorhanden | **unverändert offen**; zusätzliche Audit-Fehlerpfadredaktion ist kein C3/C4-Abschluss | [Wave-C-Manifest](evidence/waves/manifests/security_wave_c_closure_manifest.md):19-28,74-81; `tests/audit/CMakeLists.txt`:21-40. Es fehlen dedizierter Sustained-Load-Run mit SHA, Workload/Dauer, abrufbares Acceptance-Bundle und autorisierte Compliance-Abnahme. |
| **F-02 Hoch — Release/Betrieb** | aktuelle vollständige Suite, `release_critical`, Top-Risk- und Betriebsabnahmen nicht bestätigt | **offen; aktueller negativer CI-Beleg hinzugekommen**: PR Core fehlgeschlagen, Build-Components übersprungen; Mainline ausstehend | Live-Register unten; [VERSIONING](../VERSIONING.md):171-180; [GA-Sign-off](../docs/governance/GA_PROMOTION_SIGN_OFF.md):26-36,407-416. Kandidaten-Suite, `server`/`llm`/`sharding`-Abnahmen, repräsentative Plattform-/Paketnachweise und H fehlen. |
| **F-03 Hoch — Pentest/Compliance** | Q3-001 HIGH/OPEN; Q3-002–004 offen/unverifiziert trotz geschlossener Tracker | **offen**, keine neue autorisierte Finding-Disposition bestätigt | [Pentest-Bundle](../security/pentest/GA_PENTEST_EVIDENCE_BUNDLE.md):186-250 unverändert gegenüber Basis. Historischer Pentest-Job ist Simulation; heutiger Workflow verweigert ohne echten Provider die Ausführung. Erforderlich: bereinigte Findings-/Test-/TSAN-Evidenz, scopegebundene Security-Lead-Disposition und C5-/C4-Abnahme. |
| **F-04 Mittel — TSA** | Production-Guard und Regressionstestquelle vorhanden, ausgeführter Nachweis offen | **unverändert I/T vorhanden, E/A/H offen**; frühere Umgehung nicht erneut als reproduzierbarer Bug behauptet | `src/security/timestamp_authority.cpp`:170-204; `tests/security/test_timestamp_authority_production_gating.cpp`:63-147. Guard steht weiterhin vor injizierten Callbacks; Test prüft Production-Mode trotz Stub-Opt-in. Benötigt: Lauf in passender No-OpenSSL-Konfiguration sowie reale RFC-3161/QTSP-Integration. |
| **F-05 Mittel — Marker** | alte, unvollständige Inventur/Einzeltriage, kein aktueller Gap-Count | **offen**; neue Source-Hardening-PRs ersetzen keine Volltriage | [Markerinventur](MARKER_LOCATIONS_2026-11-09.md):22-34,56-71 und [Klassifikation](MARKER_GAP_CLASSIFICATION_2026-11-09.md):19,27-49 bleiben historisch. Erforderlich: aktueller SHA, Suchumfang/Ausschlüsse und Einzelklassifikation mit Aktivierungs-/Ausführungsbelegen; kein neuer Rohcount als Qualitätszahl. |
| **F-06 Mittel — Soak/Recovery/Performance** | repräsentative Dauerlast-, Recovery- und Hardware-Evidenz nicht bestätigt | **offen**; Raft- und Benchmark-Source verbessert, keine entsprechende Abnahme nachgewiesen | [Wave D](evidence/waves/manifests/operability_wave_d_closure_manifest.md):14-25,63-65; #8675/#8674 unten. Vier 24/48h-Szenarien, gemessene Recovery-/RPO-/RTO-Werte, Hardware/p95/p99 und signierte Operator-/Release-Abnahme fehlen. |

### Wave-, Release- und SOT-Abgleich

Die Wave-C-/Wave-D-Manifeste, der
[Remaining-Gates-Tracker](evidence/waves/REMAINING_OPEN_GATES_TRACKER.md),
das GA-Sign-off und das Pentest-Bundle sind im Endzustandsdiff gegenüber der
Basis **unverändert**. Das ist kein Frischenachweis: im Wave-C-Manifest
bezeichnet „Latest validator“ noch Run 41036260560 mit bereits abgelaufenem
Artefakt; live ist 46491784356 neuer, aber ebenfalls nur strukturell.
Auch historische Issue-Zustände in Manifesten können hinter den Trackern
zurückliegen. Kein solcher Status schließt ein Finding.

Wave D bleibt `overall=open`, D1 `in_progress`, D2/D3/D4 `pending`,
`Run ID=not-executed`. RUN-01 benötigt Operatorfreigabe und ausgeführten Drill;
vorgeschlagene RPO/RTO-Ziele sind keine gemessenen Ergebnisse.
Der Tracker:43-54,72-79 und das GA-Dokument:26-36 halten außerdem die
repräsentativen Wave-A-Lanes offen. Historische D-1/PASS-Zeilen und eine leere
Unterschriftenzeile in GA §9 sind kein aktueller Sign-off.

[RELEASE_STRATEGY.md](../RELEASE_STRATEGY.md):795-819 präzisiert im Delta:
Editionslabel, `THEMIS_CI_MODE`, erfolgreicher ZIP/CPack-Build und Diagnosemodus
belegen keine verfügbaren Required-Features. Edition, Branch, effektive
Features, Runtime-Payload, Private-Plugin-Ausschluss, Checksums/Signaturen/SBOM
und menschliche Publikationsfreigabe müssen zusammenpassen. Die
[Versionierung](../VERSIONING.md):171-180 verlangt weiterhin Wave-7-PASS,
grünes `release_critical`, Top-Risk-Abnahmen und Resilienz-/Security-/Operations-
Evidenz. Diese Regeln werden hier weder geändert noch als erfüllt erklärt.

## Live-Ausführungs- und Artefaktregister

| Run / SHA | Nachgesehener Umfang und Ergebnis | Artefakt / Grenze |
|---|---|---|
| [48016801845](https://github.com/makr-code/ThemisDB/actions/runs/48016801845), `d16a7b5d176eaf49642c1474c42d54f5c050fbc5` | `Gate: PR Core`, **failure**; [Job 147309819796](https://github.com/makr-code/ThemisDB/actions/runs/48016801845/job/147309819796), Schritt `Test transaction evidence gate`: 20 Tests, zwei Failures in `test_distributed_knowledge_consumers_restore_original_build_directory`, Layout `flattened`/`nested`; Log: `Benchmark executable missing from producer artifact … bench_dk_release_gates`. Build-Components-Orchestrator **skipped**. | Artefaktliste leer. Reproduzierbare Metadaten und Summary grün, aber kein grüner Runtime-/Release-Critical-Nachweis. Nicht in diesem Dokumentations-Task behoben oder erneut gestartet. |
| [48016801731](https://github.com/makr-code/ThemisDB/actions/runs/48016801731), gleicher Prüf-SHA | `Build: Mainline`, beobachtet **pending** | kein fertiger Suite-/Benchmark-/Hardware-Nachweis aus diesem Status; unmittelbare Vorgänger 48016773592/48016619861 `cancelled`, andere SHAs |
| [46491784356](https://github.com/makr-code/ThemisDB/actions/runs/46491784356), `df66f8df60d3224f2a7efdae06517f80eaefaa98` | 2026-11-30; Job 142105991106 `Validate: manifests and wave ordering` erfolgreich; kein neuerer `develop`-Run in der abgefragten Workflow-Liste | [15412538892](https://github.com/makr-code/ThemisDB/actions/runs/46491784356/artifacts/15412538892), `wave-closure-validation`, 1326 Bytes, `expired=false`, Retention bis 2026-12-30T19:14:15Z, Digest `sha256:17c5d5b7989d6932a2008d993fb3a5a3d2b58ff4c4b49a0a6a3ec9774831caf7`. Download-Endpunkt lieferte eine temporäre Abruf-URL; ZIP-Inhalt nicht erneut geprüft. Kein C3/C4-/Soak-PASS. |
| [48021784746](https://github.com/makr-code/ThemisDB/actions/runs/48021784746), Prüf-SHA | `Capture release/deploy evidence`, Job 147324394608 erfolgreich: Ledger anhängen, Kette prüfen, hochladen | [16150282488](https://github.com/makr-code/ThemisDB/actions/runs/48021784746/artifacts/16150282488), `release-evidence-chain-ledger`, 36952 Bytes, `expired=false`, bis 2027-03-08T08:40:12Z, Digest `sha256:6ab9521bb4619235e5960d281e9abcc05e7f7e3105bf0f8c9542770957ed0ef6`. Upload im Joblog bestätigt; Inhalt nicht heruntergeladen/verifiziert. Ledger-Erfolg ist weder Paketvalidierung noch Release-/GA-Abnahme. |
| [36261285860](https://github.com/makr-code/ThemisDB/actions/runs/36261285860), `5270a460706cfcfbc6b605fe8b85ca30d8ff310c` | jüngster gelisteter `develop`-Run der Quarterly-Pentest-Automation, 2026-09-26; Job 108457474929 enthält ausdrücklich `Execute Simulated Pentest Assessment` | kein echter Pentest-/Vendor-/Disposition-Nachweis. Aktueller Source `.github/workflows/security-pentest-quarterly.yml`:29-49 meldet fehlenden echten Provider statt simulierten Erfolg. |

„Gelistet, nicht abgelaufen“ und „Download-Endpunkt erreichbar“ sind schwächer
als heruntergeladen, inhaltlich verifiziert und für den Release-Scope
autoritativ. Temporäre signierte URLs werden nicht veröffentlicht.
Eine Anfrage an den vermuteten Workflow `release-critical.yml` lieferte 404;
anschließend wurden die tatsächlichen Workflows `gate-pr-core.yml`,
`reusable-pr-build-components-gate.yml` und `build-mainline.yml` geprüft.
Der fehlende Dateiname wurde nicht als fehlende Release-Critical-Implementierung
interpretiert.

## Änderungsmatrix und Abdeckung

Die folgenden Gruppen dokumentieren tatsächliche First-Parent-Diff-Sichtung
aller 197 gefundenen PR-Merges, nicht Titelklassifikation: 64 unter #8600,
84 von #8600 bis #8799, 49 ab #8800. I/T/E/A/H gelten wie oben.
Die **Breitensichtung ist eine Diff-/Scope-Triage**: bei großen Patches wurden
substantielle Source-/Testausschnitte gezielt geprüft; sie ist ausdrücklich
keine vollständige Zeilenprüfung aller geänderten Dateien. Generierte
Architektur-/Wiki-Blöcke und Build-Löschungen sind nicht einzeln auditiert.
Ein „ausgeschlossen“ ist begründet, kein PASS. Gruppierte IDs teilen
Klassifikation und Prüfgrenze, nicht notwendigerweise identischen Patchinhalt.

### Frühe PR-Gruppe — 64 Integrationen

| PRs | Klasse | Im Diff beobachtete Pfade / Änderung oder Ausschluss |
|---|---|---|
| #8472 | LLM | `src/llm/task_decomposer.cpp`: Grenze für kombinierte Prompt-Eingaben |
| #8474 | Release | `.github/workflows/release-build-matrix.yml`: Shard-gRPC für nicht-Minimal-Artefakte erforderlich |
| #8476 | Recovery | `src/sharding/stream_protocol.cpp`: asynchrone begrenzte Retries und Transfer-Deadline |
| #8480, #8511, #8587 | ausgeschlossen | `ARCHITECTURE.JSON`, `ARCHITECTURE.md`: generierte Architektur-/Hash-Aktualisierung, kein Runtime-Nachweis |
| #8481 | Tooling/ausgeschlossen aus Runtime | `tools/copilot-ollama-router/package-lock.json`: cross-spawn-Update; kein DB-/Release-Gate-Nachweis |
| #8483 | Audit | Referenzaudit und damaliger Current-Status-Pointer; keine Runtime-Remediation |
| #8487, #8572 | Evidenzwerkzeug | `scripts/developer_diary_sync.py`: Preview-/Issue-Sync und explizite HTTP-Methode; keine Produktabnahme |
| #8491 | Release/Security | `.github/workflows/release-nightly.yml`: Checkout an `develop` gebunden |
| #8497 | Konsistenz | `src/failover/auto_failover_manager.cpp`: Quorum und epochgebundene Promotion; Endzustand:932-990, Tests `tests/failover/test_failover_wave_a_fencing.cpp`:304-413, nicht ausgeführt |
| #8498 | Security/Deployment | `helm/themisdb/templates/networkpolicy.yaml`: standardmäßige Ingress-/Egress-Policy |
| #8499 | Dokumentation/Evidenz | `scripts/ai-dev-llm-wiki-sync.py`: LLM-L-Wiki-Kontext; kein Runtime-Plugin-Nachweis |
| #8500 | Evidenzhygiene | `tools/ci/repo_artifact_policy.py`: Artefaktpolicy; generierte XML-Löschungen gruppiert ausgeschlossen |
| #8501 | Evidenzmetrik | `ROADMAP.md`: reproduzierbare Checkboxmetrik, kein Qualitäts-/Closure-Nachweis |
| #8502 | Release/Trust | `.github/workflows/release-docker-image.yml`, Dockerfiles: Image-Signing und Base-Pins |
| #8507 | Testdokumentation | `src/aql/TESTING_COVERAGE.md`: bestehende Integerparser-Abdeckung; keine Parserimplementierung im Diff |
| #8508 | Query | `src/server/query_api_handler.cpp`: Request-Deadline-Kontext weitergeben |
| #8509 | Testquelle | `tests/gpu/test_gpu_module.cpp`: serialisierter CPU-Fallback-Status; keine GPU-Messung |
| #8512 | Security-Testquelle | `tests/plugins/test_plugin_security_implementation.cpp`: Signer-Pin-Ablehnung; keine neue Signerimplementierung im Patch |
| #8513 | Auth/Security | `src/auth/auth_error.cpp`: `RAND_bytes`; SAML-Request-ID-Tests |
| #8514 | Security-Testquelle | `tests/security/test_jwt_security.cpp`: Algorithm-Confusion-Regressionen |
| #8515 | Recovery-Testquelle | `tests/storage/test_streaming_ingest_rocksdb_failure.cpp`: Close/Reopen-/Retry-Abdeckung |
| #8516 | Testsemantik | `tests/legacy/vault/test_vault_key_provider.cpp`: explizite Skips bei fehlenden Integrationsdiensten, kein Integrationstest-PASS |
| #8517 | LLM/Promotion | `src/tensor/dream_orchestrator.cpp`: Manifestfinalisierung und Schemavalidierung |
| #8518 | LLM/Promotion | `src/tensor/dream_promotion_controller.cpp`: Promotion-Gates/Rollback; kein abgeschlossener Serving-/Freigabepfad |
| #8519, #8529 | Release | `Dockerfile`, `docker/Dockerfile.unified`: Grafana-Base-Update |
| #8520, #8527 | Release | dieselben Dockerfiles: Ubuntu-26.04-Update, spätere Pins separat berücksichtigt |
| #8521, #8526 | Release | dieselben Dockerfiles: Prometheus-Base-Update |
| #8528 | Release | `docker/Dockerfile.ethics-ai`: Python-Slim-Base-Update |
| #8538 | Query/Validierung | `src/geo/rtree_cursor.cpp`: endliche Bounding-Rectangles erzwingen |
| #8540 | Auth/Governance | `src/governance/policy_engine.cpp`: Evaluatorfehler fail-closed |
| #8541 | Modellgrenze | `src/image_analysis/tesseract_ocr_plugin.cpp`: Inputgrößen-/Initialisierungsprüfung |
| #8542 | Import/Konsistenz | `src/importers/flatfile_importer.cpp`: CSV-/Konfigurationsprüfung |
| #8544 | Ingestion/Konsistenz | `src/ingestion/ingestion_sinks.cpp`: Fehler je Sink statt implizitem Gesamterfolg; kein übergreifender Rollback |
| #8545 | LLM | `src/llama_cpp/llama_cpp_plugin.cpp`: Modell-Lifecycle-/Kontextlängenvalidierung |
| #8546 | LLM/Streaming | `src/llm/embedded_llm.cpp`: Generierungsfehler weitergeben, Streaming-Bridge |
| #8547 | LLM/Wiki | `src/llm_wiki/wikipedia/llm_wiki_plugin_impl.cpp`: begrenzte Ingestion und Degraded-Ergebnisse |
| #8548 | Metadaten/Konsistenz | `src/metadata/schema_manager.cpp`: persistiertes Schema prüfen, Mutationsfehler sichtbar machen |
| #8549 | Recovery/Lifecycle | `src/maintenance/database_maintenance_orchestrator.cpp`: Execution-Gate und begrenztes Stoppen |
| #8556 | Transport/Security | `src/network/quic_server.cpp`: deaktivierte TLS-Verifikation in Production zurückweisen |
| #8557 | Betrieb | `helm/themisdb/templates/servicemonitor.yaml`: Monitoring-/Alert-Konfiguration, keine ausgeführte Observability-Abnahme |
| #8558 | Modellgrenze | `src/onnx_clip/onnx_clip_plugin.cpp`: Embedding-/Batch-/Bildgrenzen |
| #8559 | Performance/Evidenz | `include/performance/performance_api_contract.h`: fehlende Cache-Samples als unavailable statt Messwert |
| #8560 | Plugin/Trust | `src/plugins/plugin_manager.cpp`: ABI-/Versions-/Capability-Eskalationsprüfung |
| #8562 | Recovery | `src/process/process_conflict_resolver.cpp`: begrenzte Callback-Zulassung und Fehlerbehandlung |
| #8563 | Audit/Konsistenz | `src/projects/project_lifecycle.cpp`: atomare Lifecycle-/Audit-Schreibvorgänge und Fencing |
| #8564 | Promptgrenze | `src/prompt_engineering/prompt_injection_detector.cpp`: zusätzliche mustergestützte Erkennung, keine allgemeine Isolation |
| #8565 | Retrieval/Query | `src/retrieval/dual_read_validator.cpp`: Metrikprüfung und Degraded-Outcomes |
| #8566 | Admin-Transport | `src/rpc_grpc/grpc_plugin.cpp`: Listener-/Transportsecurity-Verhalten |
| #8581 | Scheduler | `src/scheduler/task_scheduler.cpp`: Cancellation-Klassifikation und begrenzte Planung |
| #8582 | Scraper/Trust | `src/scraper/scraper_config.cpp`: URL-Grenzen/-Validierung und Fehlerzählung |
| #8583 | Auth | `src/server/http2_session.cpp`: CDC-Autorisierung vor Subscription; Route-Policy-Registry |
| #8584 | Modellgrenze | `src/stable_diffusion/sd_config.cpp`: Bilddimensionen und Generierungsschritte prüfen |
| #8591 | Temporal/Konsistenz | `src/temporal/bi_temporal.cpp`: monotone Systemzeitstempel und Lifecycle |
| #8592 | Tensor/Validierung | `src/storage/tensor_train_decomposer.cpp`: endliches Epsilon und Shapes |
| #8593 | Core/Trust | Wire-Authentisierung/-Autorisierung und Modulladung; Detailmatrix unten, CRUD/Vector weiter begrenzt |
| #8594 | Konsistenz | `src/toolbox/content_fingerprinter.cpp`: Nullbuffer bei Länge >0 zurückweisen; Ingestion-Wiring |
| #8595 | Timeseries/Recovery | `src/timeseries/tsstore.cpp`: Watermarkprüfung und Compactionfehler |
| #8596 | Update/Trust | `src/updates/manifest_database.cpp`:58-67 verlangt Issuer, Signer-Pin und Zertifikatskette; Tests `tests/updates/test_updates_production.cpp`:423-532 vorhanden, nicht ausgeführt |

### Mittlere PR-Gruppe — 84 Integrationen

| PRs | Klasse | Im Diff beobachtete Pfade / Änderung oder Ausschluss |
|---|---|---|
| #8604 | Storage/Security | `src/user_storage_encrypted/multi_level_storage.cpp`: Initialisierung/Rollback fail-closed; Mount-/Timeout-Behandlung |
| #8605 | Voice/Modellgrenze | `src/voice/voice_browser_streaming.cpp`: nicht verfügbare Transkription degraded; nicht autoritatives TTS unterdrücken |
| #8607 | Query/Vector | `src/index/vector_index.cpp`: ungültige Inputs/fehlende Filterabhängigkeiten zurückweisen; Detailmatrix |
| #8608 | Modellgrenze | `src/whisper/whisper_plugin.cpp`: Input/Output und Backendinitialisierung; nicht-produktiver Pfad benötigt expliziten Opt-in, keine Produktionsabnahme |
| #8609, #8610, #8611, #8617 | Dokumentation/ausgeschlossen aus Runtime | `src/execution/ARCHITECTURE.md`, archivierte llama_cpp-Dokumente, `src/image_analysis/README.md`, `src/onnx_clip/ARCHITECTURE.md`: Governance-/Archiv-/Readiness-Abgleich |
| #8612, #8698 | Tooling/ausgeschlossen aus DB-Runtime | `docs/compendium/package-lock.json`: ws-/dompurify-Updates; keine erneute Dependency-/CVE-Gesamtprüfung |
| #8616 | Query-Vertrag | `src/vector_search/API.md`: gemeinsamer Index-Runtime-Vertrag, dokumentations-only |
| #8641, #8663, #8673, #8680, #8683, #8689, #8693, #8695, #8720, #8758, #8788 | ausgeschlossen | generierte `ARCHITECTURE.JSON`/`ARCHITECTURE.md`-Hashes und Inventare; keine fachliche Runtime-/Freigabeevidenz |
| #8645 | LLM-Testquelle | `tests/test_llm_concurrency_claim.py`: Guard gegen unbelegte Concurrency-Claims |
| #8646 | LLM-Testquelle | `tests/llm/test_ssm_stub_removal.py`: Entfernung/Stale-References prüfen, kein Inferenzlauf |
| #8647 | LLM/Testquelle | `include/llm/vision_encoder.h`, `tests/llm/test_lora_adapters.cpp`: Konstruktorvertrag und konkurrierender Lifecycle/TSAN-Testdesign |
| #8648 | LLM | `src/llm/async_inference_engine.cpp`: kooperative Deadline-/Cancellation-Weitergabe; Detailmatrix |
| #8649 | CI/Trust | `tools/ci/check_workflow_boundaries.py`: repositoryweite `pull_request_target`-Grenzprüfung |
| #8650 | Release-Governance | `BRANCHING_STRATEGY.md`: historische Branchnamen klären |
| #8656, #8658 | ausgeschlossen | `VERSIONING.md` Editionsschreibweise bzw. `QUICKSTART.md` Sprache/Reviewdatum, keine neue Runtime-/Gate-Erfüllung |
| #8659 | Release/Testquelle | `tests/test_changelog_order.py`: chronologische Release-Reihenfolge prüfen |
| #8664 | Query/Test-CI | `tests/aql/test_aql_with_clause.cpp` und Workflow: WITH-Klauseltests und explizite CI-Auswahl |
| #8666 | Query/Evidenz | `src/query/query_optimizer.cpp`: Schätzungsprovenienz/-konfidenz, Visualisierung/Metriken |
| #8667 | Audit | `src/utils/audit_logger.cpp`: pfadfreie Diagnose; Detailmatrix |
| #8668 | Auth/Testquelle | `src/auth/detail/ldap_retry_jitter.h`: bestehenden CSPRNG-Jitter testbar extrahieren |
| #8670, #8697 | Tooling/ausgeschlossen aus DB-Runtime | Client-/VS-Code-Paketlock: cross-spawn-Updates |
| #8674 | Benchmark/Evidenz | `benchmarks/retrieval/CMakeLists.txt`: Smoke-Registrierung, Digest/Seeds; Detailmatrix |
| #8675 | Raft/Recovery | `src/sharding/raft_log.cpp`: Snapshot-Decode-/Installergrenzen; Detailmatrix |
| #8676 | Modellzulassung/Vertrag | `include/training/adalora_training_pipeline.h`: Export ist keine automatische Admission/Aktivierung; Testnamen angepasst |
| #8684 | Release-Dokumentation | DevOps-Kapitel: Alpha explizit nicht GA |
| #8685 | Packaging | `cmake/CMakeLists.txt`: Runtime-Install-Ausschlüsse hinter `OPTIONAL` verschoben |
| #8690 | Tooling/ausgeschlossen aus Runtime | `scripts/developer_diary_sync.py`: begrenzte konfigurierbare GitHub-API-Timeouts |
| #8694 | CI/Evidenz | `.github/scripts/ci-failure-report.js`: beleggebundene Failure-Issues/Kommentare |
| #8701, #8702, #8706, #8708, #8717, #8718 | Release/Linkvertrag | `cmake/Dependencies.cmake`: ZLIB-Libraryvariablen, statische Bibliothek und importierte Targets reparieren/weitergeben; keine eigenständige plattformweite Buildbestätigung |
| #8707, #8729, #8733, #8735, #8779 | ausgeschlossen | kein verbleibender First-Parent-Dateidiff nach Instruktionspfad-Ausschluss; keine Aussage über ausgeschlossene Inhalte |
| #8714 | Release-Testquelle | `tests/test_preflight_release_policy_regressions.py`: Linux-Modular-Build-Vertrag |
| #8715, #8716 | Release/Linkvertrag | `cmake/ModularBuild.cmake`: zlib für modulare Targets und Linux-`--as-needed` erhalten |
| #8721, #8748 | Build/Diagnostik | `cmake/Dependencies.cmake`, `cmake/CMakeLists.txt`: optionale OpenMP-/hnswlib-Suche quiet, kein Capability-Nachweis |
| #8730, #8731, #8734, #8737 | Release-Testquelle | `tests/test_docker_runtime_package_regressions.py`: Stage-Parser zwischen versionierter/digestgepinnt-flexibler Ubuntu-Auswahl und explizitem 24.04-/26.04-Matching geändert; kein Containerlauf |
| #8732 | Release | `Dockerfile`, `docker/Dockerfile.unified`: Ubuntu-24.04-Digests |
| #8746, #8749, #8750 | Release-Testquelle | derselbe Docker-Test: beliebige/digestgepinnte Images, `--platform`, Whitespace/CRLF im Stage-Parser |
| #8747 | Release/Dependency | `ports/faiss/vcpkg.json` und Portfile: LAPACK-Provider und Linksetup |
| #8751 | Release-Testquelle | `tests/test_docker_platform_validation.py`: Compose-Fixture kopieren; Runtime-Test wählt 24.04 |
| #8752, #8771, #8772 | Release-Testquelle | Docker-Runtime-Regressionen: neuere Ubuntu-Fixtures und Base-Guard |
| #8755 | Release/Build | `.github/workflows/reusable-cmake-build.yml`: Windows-Dependency-Jobs mit lokalem statt GHA-sccache |
| #8757 | Tooling/ausgeschlossen aus DB-Runtime | VS-Code-Packagingtool-Update in `tools/themisdb-devdb-vscode/package.json` |
| #8768 | Packaging-Testquelle | `tests/cmake/test_windows_runtime_packaging.cmake`: fehlende Edition abdecken |
| #8774 | Release-Policy | `.github/dependabot.yml` und Tests: Ubuntu-Major-Updates begrenzen, 24.04-Pin prüfen |
| #8776 | Release/Toolchain | `triplets/x64-windows.cmake`: externen Fortrancompiler deklarieren |
| #8778 | Release-Testquelle | Docker-Regressionstest: Stage-Matching in `match_stage` zusammenführen |
| #8781 | Release-Testquelle | Docker-Regressionstest: nativen ARM64-vcpkg-Bootstrap für 24.04/26.04 prüfen |
| #8782, #8783 | Release | `docker/Dockerfile.unified`, `Dockerfile`: Ubuntu-Pins auf 24.10, spätere 24.04-Rückführung separat klassifiziert |
| #8786 | Release-Testquelle | `tests/test_windows_dependency_preparation.py`: typisiertes `THEMIS_ENABLE_GRPC:BOOL` erwarten |
| #8792 | Release/Build | `.github/workflows/release-build-matrix.yml`: Ninja installieren/prüfen, CMake-Make-Program pinnen |

### Späte PR-Gruppe — 49 Integrationen

| PRs | Klasse | Im Diff beobachtete Pfade / Änderung oder Ausschluss |
|---|---|---|
| #8800 | WAL/Recovery | `src/sharding/wal_manager.cpp`: doppelter Manifest-Helferblock hinzugefügt, durch #8827 später entfernt; kein Endzustandsfehler allein aus Zwischenstand abgeleitet |
| #8801, #8802, #8806, #8808, #8818, #8905 | ausgeschlossen | kein verbleibender First-Parent-Dateidiff nach Instruktionspfad-Ausschluss; keine Aussage über ausgeschlossene Inhalte |
| #8803 | Packaging | `.github/workflows/release-build-matrix.yml`: WiX-Komponenten begrenzt, Fehler/Skips zunächst toleriert; spätere Fail-closed-Änderungen relevant |
| #8804 | WAL/Build | `src/sharding/wal_manager.cpp`: Shared-Envelope-Helfer nach Abhängigkeiten verschoben |
| #8805 | Packaging | `CMakeLists.txt`, Release-Matrix: Windows-Komponenten begrenzen, WiX-Ausgabe verlangen |
| #8807 | Release-Testquelle | Docker-Validierung: fehlenden vcpkg-Bootstrap klar diagnostizieren |
| #8809 | Release | beide Produkt-Dockerfiles: Ubuntu-Stages zurück auf 24.04 gepinnt |
| #8810, #8824, #8839, #8883, #8922 | ausgeschlossen | generierte Architekturmodelle/Hashes/Counts, kein Runtime-PASS |
| #8817, #8819 | Packaging | Release-Matrix: WiX-Toolvalidierung; fehlendes Tool, fehlgeschlagenes Packaging oder fehlendes MSI nicht als Erfolg behandeln |
| #8821 | WAL-Testquelle | `tests/test_mainline_compiler_regressions.py`: Helferreihenfolge prüfen |
| #8827 | WAL/Recovery | `src/sharding/wal_manager.cpp`: doppelte Manifest-Helfer entfernen, Eindeutigkeitsassertion |
| #8853 | Release/CI | `.github/workflows/release-docker-image.yml`, `reusable-docker-image-platform.yml`: ausgewählte Source-Preflights statt implizit kompletter Prüfmenge |
| #8854, #8855, #8860, #8861, #8863, #8865 | Release-Testquelle | Docker-Tests: ältere Runtime-Manifeste, optionale Gemma-Launcher, Logging-/Boost-Layouts und sourcezeitgerechte Preflight-Auswahl; Tests akzeptieren historische Layouts, kein neuer bewiesener Paketlauf |
| #8868 | Adapter/Raft | `src/sharding/adapter_manifest_state_machine.cpp`: Version-Lookup scopen, abgewiesene Aktivierung behandeln; Raft-Testquelle |
| #8869 | LLM/Security | Prompt-/Kontextfilter, URL-/Pfadprüfung, Cacheverzeichnis; Detailmatrix |
| #8870 | Streaming-Vertrag/Evidenz | `src/llm_streaming/AUDIT.md`, README/Roadmap: gepuffertes Streaming und Evidenzgrenzen dokumentieren; Narrative selektiv geprüft |
| #8872 | Wiki-Vertrag/Evidenz | `src/llm_wiki/API.md`, `AUDIT.md`: Ingestion-Durability und Testgrenzen; Narrative selektiv geprüft |
| #8874 | Transaktion/Konsistenz | Lock-Waiter-/Upgradebehandlung, PREPARE-Locking und Transportprüfung; Detailmatrix |
| #8876 | Query/Concurrency | Callback-Konfigurationssnapshot, Shutdown/Task-Cancellation; Detailmatrix |
| #8878 | Adapter/Build | Manifest-State-Machine: explizites `Json*` statt problematischer Pointerdeduktion |
| #8885 | CI und Shard-Fehlerpfad | `.github/scripts/ci-failure-report.js`: WiX-Fehlermatching enger; `shard_artifact_fragment_store.cpp`: Konfliktlog-Variablenreferenz korrigiert |
| #8906, #8908, #8913 | Release | `docker/Dockerfile.unified`: llama-App/Common/Tools-Flags entfernen/deaktivieren, Sourceassertionen ändern; keine erneute volle Link-/Imageabnahme belegt |
| #8911, #8931 | Release-Testquelle | Docker-Regressionen: ungenutzte Executables deaktiviert bzw. explizites Ninja-`llama`-Target |
| #8912 | Release | `docker/Dockerfile.unified`: Shared-Llama-Libraries aktivieren |
| #8914 | Release/Trust | `docker/Dockerfile.unified`: `libssl-dev`, Llama-Buildflags und OpenSSL-Pfadvorgaben |
| #8924, #8925, #8926 | Release | derselbe Dockerfile: ausschließlich `llama` bauen, zuletzt über `cmake --build`; zugehörige Assertions entfernt/geändert |
| #8927 | Release-Testquelle | Dockerfile-Kommentar zur OpenSSL-Konfiguration und zusätzliche Regressionstestassertionen; Titel ist kein eigener Linkfix-Nachweis |
| #8928 | Release | `cmake/CMakeLists.txt`, `cmake/Dependencies.cmake`: zusätzliche Llama-App-/Tools-Komponenten deaktivieren |
| #8930 | LLM/Filesystem | `src/llm/llm_prefix_cache.cpp`: Permission-Option korrigieren, Verzeichnisrechte-Testassertion |

### Direkte Commits und Synchronisationsauflösungen

Auch unscheinbare „Tests hinzufügen“-Subjects enthalten Produktionslogik.
Die 29 direkten First-Parent-Commits sind deshalb zusätzlich klassifiziert.
Die SHA-Präfixe sind im gepinnten Bereich eindeutig auflösbar; vollständige
Identitäten liefert der oben angegebene First-Parent-Befehl.

| Direkte Commits | Klasse / tatsächlich geprüfte Änderung |
|---|---|
| `4a942cb2`, `afdd175a` | generierte Reifegrad-/Badge-/Versiontrackingberichte, keine Ausführungsevidenz |
| `3c7c1c60` | `raft_log.cpp`/`raft_shard_manager.cpp`: Genesis-/Journalbindung; `rocksdb_wrapper.cpp`: prozessübergreifender DB-Ownership-Lock; `main_server.cpp`:1340-1350,1375-1384 verdrahtet `force_sync_on_write`, `wal_bytes_per_sync`, validierten `THEMIS_ROCKSDB_SYNC`-Override; Multi-LoRA-Unload/Rebind-Guards. Ältere Aussagen „Durability unverdrahtet“ sind damit überholt. |
| `25464034` | `mvcc_store.cpp`:258-331 explizite Timestamp-/Coordinator-/Tx-Identität und Kollisionsprüfung; Raft-2PC-Apply; portable Trainingssubprozesse. Keine allgemeine Sekundärindex-Snapshotparität daraus ableiten. |
| `635f27b7` | `grpc_rpc_adapter.cpp`:56-60,87-93 PREPARE=false/Phase-2-Ausnahme; `themis_core_grpc_service.cpp`:446-465 lehnt reservierte Pseudo-2PC-Optionen ab |
| `83e48c26` | Coordinator-WAL-Konfiguration/Codecprüfung; `crash_recovery_manager.cpp`: Published/RetryableFailure/UncertainFailure; Transaktions-API-Outcomes und Adapter-Blob-Retention |
| `dae87390` | Adapter-Manifest-State-Machine; gemeinsamer Participant-WAL-Codec und Zustandsübergangsprüfung vor Append/Replay |
| `d4312408` | `adapter_blob_store.cpp`: persistenter begrenzter Datei-CAS, Digest/Merkle, Empfangsfortschritt und Publication-Grants; Manifestcommand-Prüfung; persistente CDC-ACKs |
| `927d60df` | `distributed_transaction_manager.cpp`:709-725,1797 ungewisse Persistenz fencen, widersprüchliches Terminal-Replay ablehnen; Participant-Zeitstempel/Commit-Intent; Shared-WAL; immutable AutoML-Artefakte; Modellgeneration-/Adapterdigest-Cachetrennung |
| `6839b7d4` | gRPC-Host-AQL-Adapter vorhanden, aber Bind-Parameter/Validierung/Vectorprovider unvollständig (D-02) |
| `9458e7c6` | `http_server.cpp`:1069-1084 verlangt Auth außerhalb Loopback, TLS oder expliziten Trusted-Proxy; Entwicklungsbypass bleibt explizit. `query_api_handler.cpp`:4786-4824 verifizierter Tenant und Collectionpolicy; keine Vollabdeckung aller Queryformen behauptet |
| `b2ef9021` | `SECURITY-REVIEW.md`: Review-Narrativ, keine selbst ausgeführte Mitigation |
| `ed215e90` | Transaktions-/Update-/Release-Verträge und Wiki synchronisiert, keine Runtime-Implementierung |
| `09618fa0` | Transaktionsmanager bewahrt ungewissen Commit separat von Rollback-Cleanup, auch bei Moves; Spatial-Index-Statistikfilter |
| `8f3337e9` | Sekundärindex-Backfill vor atomarer Metadatenpublikation, Unique-Konfliktablehnung; Queryfehler statt still übersprungener korrupter/fehlender Zeilen; Policyprovider-Ausnahme verweigert Zugriff |
| `6b12b184` | wiederholbares Rollback-Cleanup ohne doppelte Kompensation; Predicate-Locks erst nach bestätigtem Cleanup freigeben |
| `3c26c6d2` | RocksDB-`RollbackPending` und Destruktor-Retry statt vorschnell terminalem Rollbackstatus |
| `9e0ae28f` | CMake hält CHIMERA-Quellen aus Produkttargets; Finalisierungstestfälle; keine geänderte produktive `.cpp`-Implementierung |
| `b9efa39c` | Wire-TLS-Timer-Cancel-Ausnahmen in Completion/`noexcept close` abfangen/loggen |
| `c427f343` | Header dokumentieren Finalisierungs-/Rollback-Outcomes, `rollbackOutcome()`; keine Runtime-`.cpp`-Änderung |
| `2d53e1fd` | Owner-Lifetime-Call-Guards/Shutdown-Fencing; offene Sessions finalisieren; Recovery-Publication-Ausnahmen gesondert loggen |
| `352756ec` | API-/Storage-/Transaktionsfinalisierung unterscheidet bestätigten Rollback, konkurrierende Entscheidung und unbekanntes Cleanup |
| `b63e3ba0` | Shard-RPC-X.509-Principal-/Tenantbindung, Mehrfach-Tenant-Mapping ablehnen; Projection-Publisher benötigt Bindung; GraphQL-Text ist kein neuer DML-Dispatcher |
| `838a4ad6` | Snapshotpins nach Ownerpräfix; tenantgetrennte Trainings-Lease-Owner verhindern fremde Freigabe |
| `2a74d52e` | tenantgebundene Trainingsselector/Fingerprints; physisches Metadata-WAL-Replay, unvollständige Recovery fail-closed; endliche Trainingswerte prüfen |
| `a4202670` | `metadata_shard.cpp`:200-210,882,905 lehnt persistenten Strong-Consistency-Modus und ungebundene Snapshots ab, Snapshot-Erstellung deaktiviert; Raft-Proposals bei Stop fencen/drainen |
| `1247d69e` | GGUF-Identität/Provenienz vor Finalisierung; Metadata-Serving nach Persistenzfehler verweigern; Adapter-Sync-/Distribution-Implementierungen entfernt; Excerptselector gegen begrenzten übergebenen Snapshot geprüft, nicht gegen autoritativ aufgelösten Storage |
| `db6a624a` | Journaltypdomänen für WAL/Metadata/Paxos/Transaction; Kompaktion/Truncation ohne verifizierten dauerhaften Snapshot-Anker fail-closed |
| `7dd5f622` | genaue Kerberos-Scope-/Rollenprüfung; checked MVCC-Ketten/Scans/Writes/Deletes und begrenzter Export; Cross-Shard-LoRA-Receive-Endpunkt entfernt |

24 Synchronisationsmerges wurden zusätzlich über kombinierte Diffs (`-c`,
bei Bedarf statt nur dichtem `--cc`) auf Konfliktauflösungen gesichtet:

| Merge-Präfixe | Auflösung / Prüfgrenze |
|---|---|
| `3441e510` | `shard_artifact_fragment_store.cpp`:306-312 erhält RequireIdentical-Prüfung und schreibt Konfliktschlüssel auf stderr. Das ist keine Garantie pfad-/PII-freier Diagnostik; mögliche Sensitivität hängt vom Schlüsselinhalt ab. Außerhalb der engeren #8667-Redaktion weiter zu triagieren. |
| `dd186fa5` | Raft-State-Machine-Tests kombinieren Manifestreceipt-/Aliasassertionen und MVCC-Includes; dichtes `--cc` allein blendet relevante Hunkkombinationen aus |
| `b267a34c` | `wal_manager.cpp`: Coordinator-Codec-/Domänen-/Recoveryprüfung bei Verschiebung von `encodeSharedEnvelope` erhalten |
| `b9ef4079`, `67bbe3db`, `3d67fdbb`, `b04e5002` | Changelog/Modul-/Wiki-Kombinationen: Tenantidentitäten, Metadata-Replay/-Anker, AdaLoRA-Artefakt statt Serving-Aktivierung; keine Laufzeitausführung |
| `08d60cc1`, `869fe1b7` | Test-/Benchmark-CMake und Dokumente kombiniert; ältere Durability-Lücke wird durch spätere direkte Sourceänderung überholt, nicht erneut als Istzustand übernommen |
| `a3eae412`, `8d2936d4`, `47c4de05`, `65406530`, `1401f7bc`, `6b075d55`, `58f0bd59`, `f3ac7a87`, `d85fde32`, `3b684a34`, `ff75d79a`, `e9b591b0`, `ecca1e33`, `9baf1979`, `1431d750` | keine kombinierten Konfliktpfade ausgegeben; **nicht** gleich leerer First-Parent-Import. Importierte PR-Änderungen bleiben in den obigen Gruppen, nicht pauschal als harmlos ausgeschlossen. |

### Zehn priorisierte Integrationsdiffs

Die Commitlinks pinnen den jeweiligen Integrationsstand; die Source-/Testzeilen
daneben bezeichnen den Endzustand `d16a7b5…`. Für alle zehn: **I/T-Sichtung,
keine hier bestätigte fachliche E/A/H-Kette**.

| PR / Merge-Commit | Source-/Test-Evidenz und materielle Änderung | Verbleibende Grenze |
|---|---|---|
| #8593 · [cd1a222](https://github.com/makr-code/ThemisDB/commit/cd1a222d9a9bd1c7afe157c5cc083f5753cd5153) | `src/themis/wire_protocol_server.cpp`:1386,1596: Credentialprüfung und Operationsautorisierung; `src/main_server.cpp`:2610: strengere Modulsignatur-Defaults. `tests/themis/test_themis_wire_protocol_server.cpp`:1331,1450; `test_themis_integration.cpp`:648,692. | Artefaktzulassung und Operationserlaubnis sind getrennte Grenzen. Wire-CRUD/Vector:1689-1696,1720-1724,1931-1934 bleiben nicht verdrahtet/503; sichere Startup-Prüfung:2364-2408 ist keine vollständige Funktionsimplementierung. Kein gesamter Transport-/Tenant-Pentest oder Laufnachweis. |
| #8607 · [6878a49](https://github.com/makr-code/ThemisDB/commit/6878a490d8e39a91620fcdcf8b3aee8b3c7bb6c3) | `src/index/vector_index.cpp`:1804,2221,2562: nicht-finite Vektoren, nicht unterstützte Evaluatoren und fehlende Filterabhängigkeiten werden abgewiesen; `tests/index/test_vector_write_validation.cpp`:165-209. | Fehlersemantik ist keine ANN-Recall-, GPU-Paritäts-, Cancel-Latenz- oder End-to-End-Abnahme. |
| #8648 · [2137cfe](https://github.com/makr-code/ThemisDB/commit/2137cfe0f5730f984667fd954fe562a176bcacfb) | `src/llm/async_inference_engine.cpp`:1018 und `tests/llm/test_llm_timeout_cancellation.cpp`:275: Deadline-/Cancellation-Weitergabe; `src/llm/OPERATIONS.md`:263 beschreibt kooperative Unterbrechung. | Kein harter Preemption-/Wall-Clock-Abbruch für nicht kooperierende Backends; keine gemessene Timeout-SLO. |
| #8675 · [0a99125](https://github.com/makr-code/ThemisDB/commit/0a99125a829c0164e83829abbe613fcdbdc7842a) | `src/sharding/raft_log.cpp`:2065, `src/sharding/shard_rpc_server.cpp`:1096 und `tests/test_raft_persistence_focused.cpp`:2944: begrenztes Snapshot-Decoding, Prüfung fehlgeschlagener Installer/Mutation. | Callback-Seiteneffekte sind nicht generell rückrollbar; kein ausgeführter Multi-Node-/Crash-/Lagging-Follower-Drill. |
| #8667 · [2e39709](https://github.com/makr-code/ThemisDB/commit/2e39709fdac4afff470c4fc56b44d8bcde62c722) | `src/utils/audit_logger.cpp`:88: konstanter redigierter Pfadbezeichner; `tests/utils/test_utils_audit_logger_hardening.cpp`:258 prüft u.a. gemischte Separatoren. | Redaktion der Fehlerdiagnostik, nicht vollständige Log-/PII-Auditierung oder C3-/C4-Abnahme. |
| #8668 · [d5d206b](https://github.com/makr-code/ThemisDB/commit/d5d206b1ca57ae21ef47de6059912d071d3f8f70) | `src/auth/ldap_connection_pool.cpp`:216 und `tests/auth/test_ldap_retry_jitter_focused.cpp`:41: bestehendes CSPRNG-Rejection-Sampling als testbarer Helfer abgegrenzt. | Kein Nachweis, dass jede Zufallsquelle im Produkt CSPRNG nutzt; die Einführung von CSPRNG ist nicht allein diesem Extraktionsdiff zuzuschreiben. |
| #8674 · [674d8fa](https://github.com/makr-code/ThemisDB/commit/674d8fa931d2627456025e2c8644a08fdd13675d) | `benchmarks/retrieval/CMakeLists.txt`:44: Benchmark-Smoke-Registrierung; `benchmarks/retrieval/bench_dual_read_validator.cpp`:193: deterministischer Fixture-Digest/Messhygiene. | Synthetisches Fixture ist keine repräsentative SLO-/Hardwaremessung; Registrierung ist kein „benchmark passed“. |
| #8869 · [20b4860](https://github.com/makr-code/ThemisDB/commit/20b4860e726516a58e070a52a82677c824b291e6) | `src/llm/docs_assistant.cpp`:518 und `tests/llm/test_llm_wave3_gap_fixes.cpp`:472,523: Prompt-/Dokumentgrenze; außerdem Downloader-/Cache-/Adapter-Hardening im Diff. | Promptfilter sind keine vollständige Prompt-Injection-Isolation; keine allgemeine Modell-/Adapter-/Downloader-Sicherheitsfreigabe. Generierte Build-Dateilöschungen nicht einzeln auditiert. |
| #8874 · [dde34da](https://github.com/makr-code/ThemisDB/commit/dde34dabc8d7e020194f2797460858856df7126a) | `src/transaction/lock_manager.cpp`: Waiter-Cancel und Upgrade-Deadlockprüfung; `src/transaction/global_transaction_manager.cpp`:298: Phase-1-Callbacks außerhalb Coordinator-Mutex; `tests/test_global_transaction_manager.cpp`:642. Fehlender Phase-2-Transport wird zurückgewiesen. | Kein Beweis atomarer Recovery aller Teilnehmer über Partition/Crash; RPC-/Identitäts- und MVCC-Nachweise zusätzlich erforderlich. |
| #8876 · [bc6a408](https://github.com/makr-code/ThemisDB/commit/bc6a40891a97017ec7f47afd3b4699b4355c4255) | `src/query/query_engine.cpp` / `include/query/query_engine.h`:1026: Access-Checker-Konfiguration vor Callback kopiert; Continuous-Query-Subscriber außerhalb Registry-Lock beendet; `tests/query/test_query_deadlock_concurrent_timeout.cpp`:420. | Einzelne Lock-order-Korrekturen und Regressionstestquellen sind weder globale Deadlock-Freiheit noch TSAN-/Lasttestbeleg. |

### Kalenderabgleich: 18 begründete Ausschlüsse aus dem PR-Mergefilter

#8471 ist bereits Vorfahr der Vergleichsbasis, #8475 ist die Basis selbst.
Die folgenden **16** als gemergt gelisteten PRs liefern über GitHub
`get_diff` und `get_files` jeweils einen leeren Diff/keine Dateien. Ihre
Head-Commits sind lokal leere `Initial plan`-Commits und Vorfahren des
Prüfobjekts. Daher **keine unabhängige Implementierungsänderung**, keine
Anrechnung von PR-Beschreibungs-/Testbehauptungen. Beispielsweise enthält
#8929 eine ausführliche Verifikationsbeschreibung, aber keinen eigenen Diff.

| PR | Gepinnter Head (ausdrücklich kein behaupteter Merge-SHA) |
|---|---|
| #8537 | `1c8cb9e9c6fe020ae47bbe1ebfc3fd2d963fbbeb` |
| #8539 | `d7f83baac736e565b47d181432be017e9d6a8369` |
| #8543 | `6f4c22d65b847f6d61bcc850f41d15579cc416dc` |
| #8606 | `ea6e879b387144edd8f39d2c92aa8b4389b7948b` |
| #8657 | `2fc5bcbbb0e0bc58868a8263e0e420a6840fc517` |
| #8665 | `1e16254df16f07f56d27912f02cdae49ddb141d3` |
| #8780 | `65e84496e7aaa89caea3c3db44755ada1675e0d6` |
| #8866 | `b2637be28da4f9a201cc84d1467223b0f04cdab4` |
| #8867 | `14965894e13de702af0687bb23ded0d89e2ed4fe` |
| #8871 | `685ff5771c6f9d0f17792dd832d980d5739d1ceb` |
| #8873 | `9549e4d471506b3b853f5c66bfb92a3dd19ac898` |
| #8875 | `f954c0adbb4355740c96b453385cca4705d7849b` |
| #8907, #8909, #8910 | `0c9543ecc0c1aa78ea7c431bb4f6c5b4e75abe23` |
| #8929 | `40c2dfd2eae7c3225c5b58a3a78f4a0275727462` |

GitHub `get` lieferte hier keinen `merge_commit_sha`; eine REST-Ergänzung
scheiterte mit HTTP 403. Es wird deshalb nur die nachgewiesene
**Head-Ancestry**, nicht eine erfundene Merge-SHA-Zuordnung behauptet.
Reconciliation: **197 Graph-PR-Merges + 16 leere PRs + 2 Basis-/Vorab-PRs =
215 Kalenderergebnisse**. Abdeckung meint Diff-/Scopeklassifikation mit den
genannten Ausschlüssen, nicht vollständige Laufzeitverifikation.

## Nicht geprüfte Bereiche und Review-Auftrag

- Keine vollständige Call-Graph-, Interleaving- oder formale
  Konsistenzprüfung sämtlicher 1985 geänderter Pfade; kein Voll-Pentest.
- Keine externen SIEM-/TSA-/HSM-/Produktionssysteme, privaten Plugin-Artefakte,
  vertraulichen Pentestberichte oder personenbezogenen Produktionsdaten.
- Keine vollständige Prüfung aller historischen PR-CI-Läufe oder
  heruntergeladenen Release-Pakete, Signaturen, SBOMs und Plattform-Payloads.
- Wiki-Pflichtkontext wurde gelesen: Playbook, Index, Modules/APIs,
  Build/Test/CI/Operations und Governance/Roadmap. `WIKI_STATUS.json` meldet
  `generated_at=2026-12-07T16:43:38+00:00`, `source_count=9634`,
  Delta 0 hinzugefügt/0 entfernt/4 geändert. Es ist eine vor dem Prüf-HEAD
  erzeugte Synthese, kein Frischenachweis für alle Änderungen. Root-SOT,
  gepinnte Quellen und Live-Jobs haben Vorrang. Kein Wiki-/Governance-Verhalten
  wurde verändert; keine zusätzliche parallele Status-SOT angelegt.
- Menschlicher Review muss die Abdeckungs-/Historiengrenzen bestätigen und
  für jedes Gate eine aktuelle, abrufbare Ausführungskette samt autorisierter
  Disposition verlangen. Ein Merge dieses Berichts genehmigt keine Runtime.

## Validierung dieses Dokumentations-Änderungssatzes

Nur der neue Bericht, der Current-Status-Pointer, der Audit-Index und die
Root-Navigation werden geändert. Bestehende Runtime-Failures werden berichtet,
nicht außerhalb des Scopes repariert.

| Lokale Prüfung | Ergebnis / Scope |
|---|---|
| `python3 "$R/scripts/validate_doc_metadata.py" --repo-root "$R" --config .github/doc-metadata-gate.json --files-from /tmp/themis-audit-doc-files.txt --report-json /tmp/themis-audit-metadata.json` | PASS für die drei Audit-Dateien; Root-`AUDIT.md` laut Konfiguration übersprungen, nicht als geprüft gezählt. Eingabeliste enthält genau die vier geänderten Markdownpfade. |
| Bestehender Parser `validate_doc_metadata.validate_file`, gleiche Konfiguration, explizit auf alle vier Dateien angewendet | Alle vier ohne Metadatenfehler, einschließlich Root-Pointer. `AI_Used`, unbekanntes Modell, Contributor, ausstehender Human-Review und Human-Autor-Metadaten vorhanden. |
| `python3 "$R/tests/test_doc_metadata_gate.py"` | 13 Tests bestanden; Tests des Dokumentationsparsers, keine Produkttests. |
| `python3 "$R/scripts/link-check.py" "$R/AUDIT.md" "$R/audit/AUDIT.md" "$R/audit/README.md" "$R/audit/DELTA_AUDIT_2026-12-08.md" --internal-only --format text` | Keine defekten internen Links. Eine unveränderte, schon im Referenzaudit bekannte Ankerwarnung in `audit/AUDIT.md` zum Ziel `../ARCHITECTURE.md#acceleration-module-roadmap-audit`; keine pauschale externe Linkvalidierung behauptet. |
| `git -C "$R" diff --check` | Keine Whitespacefehler. |
| Identifierabgleich der drei Matrixabschnitte gegen die per `git log "$B..$T" --format='%H %s' --grep='Merge pull request'` ermittelten IDs; zusätzlich SHA-Präfixabgleich gegen First-Parent-Liste | 64/84/49 IDs, jeweils keine fehlende oder zusätzliche ID; alle 53 direkten/Synchronisations-SHA-Präfixe enthalten. Ein Standardbibliotheks-Mengenvergleich, kein zusätzlicher Produkt- oder Laufzeittest. |
| Secret-Scan der vier geänderten Dateien | Keine Secrets gemeldet; keine temporären Download-URLs oder privaten Pentestdetails übernommen. |
| CodeQL-Anfrage für diesen Dokumentationsdiff | Vom Prüftool als ausschließlich triviale Markdownänderung **übersprungen**. Kein „CodeQL clean“-Ergebnis für diesen oder den untersuchten Runtime-Stand behauptet. |
| Unabhängiger Dokumentationsreview | Zwei widersprüchliche Altzeilen im Index korrigiert: Wave-C-Test ist produktionsloggerbasiert statt mockbasiert; aktuelle Drift-Navigation verweist auf Dezember statt September. Dies ist AI-Review, kein menschlicher Sign-off. |

Namens-/Struktur-/SOT-Abgleich: ein datierter neuer Audit, keine semantische
Dateidublette; Referenzaudit unverändert, drei Pointer synchron, Root-Datei
bleibt Navigation statt zweiter Status-SOT. Keine geänderten Gatezustände,
keine Runtime-Dateien, Secrets oder privaten Befunde vorgesehen.

**Release-/GA-Urteil:** Nicht freigegeben durch diesen Audit. Verbesserter
Source ist anerkannt; erfolgreiche vollständige Kandidatenausführung,
autoritative fachliche Artefakte und menschliche Abnahme sind nicht belegt.
