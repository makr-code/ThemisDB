---
Author: "ThemisDB Contributors"
Created: "2026-12-30"
Last Updated: "2027-01-01"
Status: "review"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "makr-code"
---

# SOC / Separation-of-Concerns Sourcecode Reality Check — Jahresende 2026

## Management Summary

**Gesamturteil:** ThemisDB ist am Prüfstand eine umfangreiche, weitgehend
implementierte `2.4.5-alpha`-Codebasis mit substantieller Security- und
Governance-Infrastruktur. Der aktuelle Quellstand ist **nicht als
produktionsreif, GA-fähig, SOC-2-zertifiziert oder extern attestiert zu
beurteilen**. Die Root-Roadmap, offenen Wave-C/D-Gates und das fehlende aktuelle
Ausführungs-/Sign-off-Paket verhindern eine solche Aussage.

Das Jahr 2026 zeigt zugleich sehr hohe Delivery-Geschwindigkeit und deutlich
langsamere Nachweisreife: 24.063 über alle Refs erreichbare Commits, 2.799
First-Parent-Einträge auf `develop` und 978 Merge-PR-ähnliche Integrationen
stehen offenen Sustained-Load-, Recovery-, Pentest-, Plattform- und
Human-Sign-off-Gates gegenüber. Fortschritt ist deshalb real, aber nicht
gleichbedeutend mit Releasefortschritt.

Dieser Bericht verwendet „SOC“ in zwei bewusst getrennten Bedeutungen:

1. **SOC-2-ausgerichtete Kontrollprüfung:** Security, Availability,
   Processing Integrity, Confidentiality und Privacy werden als
   kontrollorientierte Prüffragen behandelt. Dies ist keine SOC-2-Attestation,
   Zertifizierung oder rechtliche Bewertung.
2. **Separation of Concerns (SoC):** Modul-, Transport-, Autorisierungs-,
   Persistenz-, Operations- und Konfigurationsgrenzen werden gegen den
   vorhandenen Quellcode geprüft.

Die wichtigste Realität zum Jahresende ist eine zweistufige Reife: Der
`develop`-HEAD ist weiterhin `2.4.5-alpha`; der Arbeitsbaum enthält jedoch
weitere Security-/Audit-Remediationen, die bereits durch fokussierte Tests
bestätigt wurden, aber noch nicht commit- bzw. revisionsgebunden sind. Diese
zweite Stufe verbessert die technische Evidenz, schließt jedoch noch keine
Release-, Compliance- oder Betriebsabnahme.

## Nachtrag 2027-01-01: CI/CD-Reality Check

Dieser Nachtrag aktualisiert ausschließlich die CI-/Evidenzaussage. Er ändert
den Jahresendstichtag, das Quell-Audit-Baseline-Datum und die Releasebewertung
nicht.

- Der Remote-`develop`-Stand `e9efaa4de0b0da26a4c6e306448d27fec2a89d0c` wurde
  gegen die jüngsten GitHub-Actions-Runs geprüft. Eine Stichprobe von 120 Runs
  enthielt 58 Erfolge, 27 `skipped`, 16 `action_required`, 9 Fehlschläge,
  7 Abbrüche und 3 noch nicht abgeschlossene Runs. Diese Zählung ist keine
  Release- oder Sicherheitsaussage.
- Der CI-Remediations-PR `#9535` ist am 2027-01-01T12:34Z weiterhin ein
  **Draft** und nicht gemergt. Er beseitigt reproduzierbare Build-/Workflow-
  Defekte, macht aus ihnen jedoch keine retrospektive Evidenz für den
  ursprünglichen Jahresendstand.
- Im PR-Stand sind 40 Checks erfolgreich, 7 übersprungen und 0 fehlgeschlagen;
  der `release_critical`-Build, der TinyLlama-/`docs.db`-Inference-Gate und der
  C++-CodeQL-Lauf waren bei der Beobachtung noch aktiv. Diese Werte sind
  zeitgebundene PR-Prüfdaten und kein Abschluss des Nachweises.
- Reproduzierte CI-Blocker waren unter anderem fehlende TBB-, Protobuf-, GTest-
  und GMock-Entwicklungsabhängigkeiten, veraltete Test-Callsites,
  Windows-Pfadabweichungen im Nightly-Evidenzvergleich und durch Job-Namen
  isolierte `sccache`-Keys. Der PR führt die Korrekturen aus, ohne CTest-,
  Benchmark-, Runtime- oder Human-Approval-Gates abzuschwächen.
- Zehn Produkt-/Workflow-Grenzen bleiben ausdrücklich offen: 12
  Transaktionsassertionen im Wave-B-Lauf, externe Sanitizer-/TSan-Abbrüche mit
  Exit 143, der über fünf Stunden laufende vollständige Mainline-Tail sowie die
  weiterhin nicht vorliegenden revisionsgebundenen C3/C4-, Wave-D-, Pentest-,
  Plattform- und Human-Sign-off-Artefakte.
- Erwartete `workflow_run`-Statusprojektoren mit `skipped`-Ergebnis sind keine
  CTest-, Benchmark- oder Paket-Evidenz. Ebenso ist ein vorhandenes Paket ohne
  exakte, erfolgreiche `runtime-smoke.json` nicht reuse- oder publish-fähig.

Der Nachtrag bestätigt die bestehende Gesamtbewertung: Die
**CI-Korrekturfähigkeit verbessert sich**, Release- oder SOC-Attestierungs-
Readiness wird dadurch nicht erreicht.

## Nachtrag 2027-01-01: Cross-Domain E2E Source-Reality

Dieser Nachtrag beschreibt ausschließlich den unveröffentlichten Arbeitsbaum
bei `8fd854f041e5` plus 33 Statuspfaden. Er ersetzt weder die Jahresendbasis
noch eine Release-/GA-Entscheidung.

- **Relational + Vector + Graph Write:** `TransactionManager` kann scoped
  Vector-Daten mit TVOWN, Generation und Manifest zusammen mit relationalen
  Entitäten und Graph-Mutationen in derselben RocksDB-Transaktion stagen.
  Cache/HNSW-Publikation erfolgt erst nach bestätigtem Commit; Rollback,
  Savepoint-Rollback, partielles Staging, Tenant-Mismatch und Commitfehler
  verwerfen die Veröffentlichung.
- **Cross-Domain Read:** Der kanonische `CrossDomainReadOperation`-Pfad erfasst
  genau einen RocksDB-Snapshot und verwendet ihn für relationale Point-Reads,
  scoped Vector-Reads, Graph-Traversal, Edge-Reads und Node-Hydration. Die
  Autorisierung wird separat revalidiert; Credential-Fencing wird nicht als
  Datensnapshot missverstanden. Alle Fehler bleiben all-or-error und liefern
  kein Teilresultat.
- **Graph-v2:** FreshV2-Edge-Reads prüfen zusätzlich `id` und `_graph` gegen
  den angeforderten Scope. Separator-tragende IDs und die AQL-`TYPE`-
  Propagation durch Traversal-/Shortest-Path-Pfade sind in den Produktions-
  und Testquellen vorhanden. Der legacy Schlüsselpfad wird nicht als
  Kompatibilitätsfallback für FreshV2 verwendet.
- **Fokussierte Evidenz:** `CrossDomainCommitVectorFocusedTests` erreichte
  10/10 direkte GTests und 1/1 CTest; `CrossDomainReadE2EFocusedTests`
  erreichte 7/7 direkte GTests und 1/1 CTest; der AQL-General-Traversal-CTest
  war 1/1. Der Graph-v2-Fresh-Cutover-CTest war in einem isolierten Agentenlauf
  1/1, während ein späterer Lauf im gemeinsam genutzten F:-Baum trotz
  erfolgreichem Link mit `0xC0000139` an kollidierenden Debug-CRT-DLLs endete.
  Der Fehler ist eine Laufzeitumgebungsgrenze, kein GoogleTest-Resultat.
- **Nicht geschlossen:** Produktions-Ingress-/Sustained-Qualifikation,
  TSan/Sanitizer und Abrupt-Kill zwischen RocksDB-Commit und
  Post-Commit-Vectorpublikation bleiben offen. Der Nachtrag begründet weder
  Release- noch Cluster-, Multi-Node-, Recovery- oder SOC-Abnahme.

## Prüfidentität und Evidenzmodell

| Merkmal | Wert |
|---|---|
| Branch | `develop` |
| Jahresendstichtag | 2026-12-31 |
| Letzter commitgebundener `develop`-Stand | `77803a6546dbebf0aadb3b9e463520e31801a038` (`2026-12-30T09:07:45+01:00`) |
| Root-Version | `2.4.5-alpha` |
| Kanonischer Source-Audit | `audit/source/IMPLEMENTATION_AUDIT_2026-12-12.md`, SHA `95ea8d9dff642216d616cdae15c9c219a09879ec` |
| Drift zum Source-Audit | 470 Commits; 3.925 geänderte Dateien; 989.296 Inserts und 137.644 Deletes |
| Developer-Wiki | `WIKI_STATUS.json`, erzeugt 2026-12-28; nützlicher Kontext, aber keine Audit-SOT |
| Arbeitsbaum | nicht sauber; 138 Statuspfade, 125 getrackte Änderungen und 13 ungetrackte Pfade. Fremde Arbeiten wurden nicht überschrieben |

Evidenzdimensionen bleiben getrennt:

- **I — Implementierung:** konkrete Logik im aktuellen Source.
- **T — Testquelle:** Assertions und Registrierungen vorhanden.
- **E — Ausführung:** fokussierte CTest-/Buildausführung gegen den aktuellen
  Source.
- **A — Artefakt:** persistierte, revisionsgebundene Evidenz.
- **H — Human Sign-off:** autorisierte Compliance-, Operations- oder
  Release-Abnahme.

Quellpräsenz, CMake-Registrierung, Testexistenz und Roadmap-Häkchen werden nicht
als `PASS`, `secure`, `production-ready` oder `certified` zusammengefasst.

## Fortschritt der letzten 365 Tage

### Quantifizierte Entwicklung

Der Vergleich beginnt am ersten über alle Refs erreichbaren Commit des
Jahres 2026 (`1bf51745419c5a9a097bba61a140b1910ff1480d`, `2026-01-01`) und
endet am letzten commitgebundenen `develop`-Stand des Jahres.

| Messgröße | 01.01.2026 | 31.12.2026 | Veränderung |
|---|---:|---:|---:|
| C/C++ Source/Header unter `src/` und `include/` | 588 | 4.247 | +3.659 / 7,22× |
| C/C++ Testquellen unter `tests/` | 259 | 4.878 | +4.619 / 18,83× |
| `CMakeLists.txt` im Gesamtbaum | 9 | 925 | +916 / 102,78× |
| GitHub-Workflow-YAML | 17 | 116 | +99 / 6,82× |
| Modul-Kerndokumente (`README/ARCHITECTURE/ROADMAP`) | 22 | 225 | +203 / 10,23× |
| Markdown im Gesamtbaum | 1.451 | 10.420 | +8.969 / 7,18× |
| Audit-Markdown unter `audit/` | 0 | 159 | +159 |

Zusätzliche Aktivitäts- und Releasekennzahlen:

| Kennzahl | 2026 |
|---|---:|
| Eindeutige, über alle Refs erreichbare Commits | 24.063 |
| First-Parent-Einträge auf `develop` | 2.799 |
| Integrationsmerges mit `Merge pull request`-Subject | 978 |
| Mittlere First-Parent-Aktivität | 7,67 / Tag |
| Mittlere PR-Merge-Integrationen | 81,5 / Monat |
| Monate mit Aktivität | 12 / 12 |
| Stärkster All-Refs-Monat | Februar: 3.596 Commits |
| Schwächster All-Refs-Monat | Juni: 743 Commits |
| Aufgezeichnete Autoridentitäten | 12, einschließlich Bot-/Agentidentitäten |
| Tags im Jahresfenster | 15, davon 6 Nightly und 1 Archivtag |
| Netto-Diff seit dem ersten Jahrescommit | 29.613 Dateien; 9.771.229 Inserts; 1.164.602 Deletes |

Die 24.063 Commits sind **all-refs**-Evidenz und dürfen nicht als 24.063
unabhängige `develop`-Änderungen gelesen werden. Für die Releaseprognose ist
deshalb die kleinere First-Parent-/PR-Integrationsrate maßgeblich.

### Delivery-Fortschritt versus Gate-Fortschritt

- **Delivery:** Quell-, Test-, Workflow-, Modul- und Auditfläche wurden 2026
  um Faktoren zwischen etwa 6× und 19× ausgebaut; Tagging und Nightly-Artefakte
  blieben über zwölf Monate kontinuierlich.
- **Härtung:** Die fokussierten Security-/Audit-Pfade sind im Jahresabschluss
  materially weiter als am Anfang des Jahres. Der Arbeitsbaum enthält
  fail-closed Startup, persistente Key Authority, atomare Checkpoints,
  rollbackfähige Audit-Appends und strikte Readerqualifikation.
- **Abnahme:** Wave C bleibt offen (`C3 pending`, `C4 in progress`); Wave D
  bleibt ohne aktuellen Drill offen (`D2/D3/D4 pending`). Diese Gates haben
  sich trotz hoher Deliveryrate nicht geschlossen.
- **Releasekanal:** Die Fortschreibung blieb bis `v2.4.5-alpha` im Alpha-Kanal.
  2026 wurde kein v2.x Beta-, RC- oder Stable-Gate erreicht.

**Jahresfazit:** Durchsatz ist nicht der Engpass. Der Engpass ist die
revisionsgebundene, representative Evidence-Kette — vollständige Builds,
soak/recovery runs, Plattformen, Pentest-Disposition, Operatornachweis und
menschliche Abnahme.

## Prüfbereich

Quellenpriorität:

1. `audit/AUDIT.md`, `audit/README.md`
2. `ROADMAP.md`, `RELEASE_STRATEGY.md`, `VERSIONING.md`
3. `include/**`, `src/**`, modulnahe Architektur- und Roadmap-Dokumente
4. `tests/**`, CMake-/CTest-Registrierungen
5. abgeleitete Wiki- und Historienartefakte

Fokusbereiche:

- Authentifizierung, Autorisierung und Tenant/Collection-Grenzen
- Input-/URL-/Deserialisierungsvalidierung
- Audit-Integrität, Verschlüsselung, Persistenz und Export
- OPA-/Policy-Ausfallverhalten
- Prozess- und Renderer-Grenzen
- C++-Ownership, Fehlerpropagation, Nebenläufigkeit und API-Verträge
- Modul-, Provider-/Consumer- und Hostverdrahtung
- Build-, Test-, Release- und Compliance-Nachweise

Nicht durchgeführt:

- vollständige Zeilenprüfung aller 4.248 C/C++-Dateien im Arbeitsbaum
- echter Penetrationstest gegen einen produktiven Dienst
- Hardware-, Dauerlast-, Recovery-, Chaos-, Sanitizer- oder Paketlauf
- Rechts-, Datenschutz- oder unabhängige SOC-2-Prüfung

## Findings First

Schweregrade sind Audit-/Release-Risiken, keine CVSS-Werte.

| # | Severity | Status | Bereich | Befund | Evidenz / Remediation |
|---|---|---|---|---|---|
| F-01 | 🟠 HIGH | Im Arbeitsbaum behoben; fokussierter CTest PASS | Distributed Authorization | Der Standalone-`APIGateway` authentifizierte Tokens nur, führte aber Shard-CRUD und Scatter-Gather ohne erforderlichen Scope oder Tenant/Collection-Policy aus. | `src/server/api_gateway.cpp`; neue Gate-Pfadlogik verlangt `data:read|write|delete`, exakte authentifizierte Tenant-Bindung und eine explizite Policy Engine. Fehlende Policy ist `503 fail-closed`. Aktive HTTP-Produktion verdrahtet `APIGateway` laut `src/PROVIDER_CONSUMER_WIRING_GAPS.md` nicht; deshalb ist der Pfad latent/isoliert, aber weiterhin buildbare Produktionsquelle. |
| F-02 | 🟠 HIGH | Im Arbeitsbaum behoben; fokussierter CTest PASS; Route weiter deaktiviert | Scraper / SSRF | Die optionale Scraper-HTTP-Route akzeptierte beliebige URLs, Scheme, private Adressen und Rendererargumente ohne gemeinsames Egress-Modell. | `src/server/scraper_plugin_api_handler.cpp`, `src/scraper/scraper_config.cpp`, `src/scraper/scraper_js_renderer.cpp`. Die API verlangt jetzt eine nicht leere URL-Allowlist, verwirft lokale/private/link-local Ziele und `extra_args`; Windows startet den Renderer über `CreateProcessA` statt `_popen`. Die Hostinitialisierung bleibt deaktiviert, bis ein durable Writer und die konkrete Egress-/Betriebsfreigabe existieren. |
| F-03 | 🟡 MEDIUM | Im Arbeitsbaum behoben; fokussierter Server-Build PASS | ABAC / Peer Identity | HTTP-Autorisierung übernahm `X-Forwarded-For` oder `X-Real-IP` direkt und konnte dadurch IP-bedingte Policies mit einem clientkontrollierten Header beeinflussen. | `src/server/http_server.cpp`: `requireAccess()` nutzt ausschließlich `client_ip_override` oder den von der Session gesetzten `X-Themis-Peer-Addr`. Forwarded-Header bleiben auf Rate-Limit-Identität begrenzt und werden nicht mehr als Policyidentität verwendet. |
| F-04 | 🟡 MEDIUM | Im Arbeitsbaum behoben; fokussierter CTest PASS | Policy / OPA Availability | Ein `nullopt` des konfigurierten OPA-Evaluators fiel auf native Policies oder den leeren Default-Allow-Pfad zurück. | `src/server/policy_engine.cpp`: konfigurierter OPA-Ausfall liefert `opa_unavailable_fail_closed`; native Regeln werden nur verwendet, wenn kein externer Evaluator installiert ist. Fokussierte OPA-, RAG- und Access-Control-Tests wurden angepasst. |
| F-05 | 🟠 HIGH | Working tree material behoben; Commit/E2E offen | Audit / Control Failure | Der Logger kann Persistenz-, Signatur-, Verschlüsselungs-, Größen- und Statefehler jetzt an den Aufrufer propagieren; `HttpServer` verweigert Auditinitialisierungsfehler und die retentiongebundene Loggeridentität. | `include/utils/audit_logger.h`, `src/utils/audit_logger.cpp`, `src/server/http_server.cpp`, `src/main_server.cpp`. 15 Audit-Security-Findings-Tests und 18 Wave-C-Fokustests liefen grün. Rest: 24 stille Audit-`catch`-Pfade in `http_server.cpp` müssen nach Pflicht- versus optionalem Audit klassifiziert werden; die Änderungen sind noch nicht commitgebunden. |
| F-06 | 🟠 HIGH | Working tree source-complete; Operator-/Full-Server-Evidenz offen | Audit Integrity / Recovery | Chain-State, Log, Journal und extern signierter Checkpoint werden gemeinsam geprüft; uncommitted Append und unterbrochener Purge werden wiederhergestellt; Readerqualifikation zählt Chain-/Anchorfehler global. | `src/utils/audit_logger.cpp`, `src/server/audit_api_handler.cpp`, `tests/audit/test_audit_security_findings.cpp`. Fokussierte Audit-Tests PASS. Rest: Produktionsprovisionierung des operator-eigenen `data/security/audit_checkpoint.anchor` ist nicht im Hostboot integriert; das Startup-Integrationstestziel bleibt wegen zweier bestehender GraphQL-Linksymbole ungelinkt. |
| F-07 | 🟠 HIGH | Working tree behoben; fokussierter PKI-CTest PASS | Cryptographic Boundary | Der Retention-Worker verwendet keinen `MockKeyProvider` mehr. Er konsumiert denselben Host-Logger; der neue `PKIKeyProvider` persistiert IKM, aktive DEK-Version und verschlüsselte DEKs atomar in RocksDB und erhält alte Versionen nach Restart/Rotation. | `src/main_server.cpp`, `include/security/pki_key_provider.h`, `src/security/pki_key_provider.cpp`, `tests/security/test_pki_key_provider.cpp`. `test_pki_key_provider_SecurityFocusedTests` PASS. Rest: lokaler RocksDB-Keyroot ist kein externes HSM/KMS; Produktions-KMG/HSM- und Betriebsnachweis bleibt separat zu qualifizieren. |
| F-08 | 🟡 MEDIUM | Teilweise behoben; Configdrift offen | Audit Reader / Configuration | Der Audit-Reader verarbeitet Plaintext- und Ciphertext-Format jetzt streng, validiert Signaturen/Chain/Anchor und kennzeichnet malformed/decryption/signature/chain/anchor failures. | `src/server/audit_api_handler.cpp`. Offen bleibt: `HttpServer` lädt `config/audit.yaml` nicht; Auditpfade, Key-ID, Secondary/SIEM und Edition werden weiterhin im Host hardcoded. Die Readerreparatur schließt nicht die Konfigurations-SOT-Lücke. |
| F-09 | 🟡 MEDIUM | Offen | Separation of Concerns / Maintainability | `src/server/http_server.cpp` umfasst 21.680 Zeilen, `src/query/query_engine.cpp` 9.044, `src/main_server.cpp` 7.521 und `src/storage/rocksdb_wrapper.cpp` 6.514. | Jahresendinventur 2026-12-31. Die dokumentierte Modultrennung steht weiter einer monolithischen Host-/Transportimplementierung gegenüber. Direkte Extraktion in besitzklare Module bleibt erforderlich; keine zusätzlichen Wrapper. |
| F-10 | 🟡 MEDIUM | Offen | Legacy / Marker Governance | Der aktuelle Rohwortscan findet 757 `STUB`, 154 `MOCK`, 224 `SIMULATION`, 33 `TODO` und 1 `FIXME` in 4.248 Source-/Headerdateien. | Das ist kein Defektcount; relevante Kandidaten benötigen Aktivierungs-, CMake-, Consumer- und Ausführungsbelege. Gegenüber 30.12.2026 ist das nur eine Breitenzählung, keine Volltriage. |
| F-11 | 🟠 HIGH | Offen | Release / SOC Control Evidence | Wave C bleibt `overall=open` (`C3 pending`, `C4 in progress`); Wave D bleibt offen (`D2/D3/D4 pending`, kein aktueller Drill). Das Root-Release-Modell bleibt `alpha`; vollständiges `release_critical`, Top-Risk-Sign-offs sowie aktuelle Resilienz-/Pentest-/Operationsnachweise sind nicht belegt. | `ROADMAP.md`, `VERSIONING.md`, `audit/evidence/waves/REMAINING_OPEN_GATES_TRACKER.md`, Wave-C-/Wave-D-Manifeste. Remediation: exakte Kandidatenrevision, vollständige fokussierte und Release-Gates, operatorgebundene Recovery-/Soak-/Pentest-Artefakte und menschliche Abnahme. |

## SOC-2-orientierte Kontrollmatrix

Diese Matrix ist eine Source-/Evidenzsicht, keine Trust-Services-Criteria-
Abnahme.

| Kontrollfamilie | Positiver Source-/Prozesshinweis | Hauptlücke / Reality Check |
|---|---|---|
| Security | Auth-Scopeprüfungen, mTLS/JWT-Provider, Policy Engine, Inputlimits, TSA-Produktionsguards, persistente Key Authority, strikter Auditconsumer | Uncommitted Auditremediation; vollständiger Full-Server-Link, aktuelle Pentest-Disposition und releasegebundene Sign-off fehlen |
| Availability | Timeouts, Circuit Breaker, Backpressure, Shutdown-/Lifecycle-Arbeit, Failover-/Raft-Komponenten | Wave-D-Soak/Recovery und aktuelle Produktionsreihenfolge nicht nachgewiesen; CI-Evidenz häufig strukturell statt workloadgebunden |
| Processing Integrity | Signierte Checkpoints, atomare DEK-Versionierung, fokussierte Crash-/Purge-/Signatur-Tests, MVCC/2PC-Quellen | Start-/E2E- und Releaseketten sind nicht vollständig gelinkt; die verbesserten Auditkontrollen sind noch nicht commitgebunden |
| Confidentiality | Field Encryption, persistenter RocksDB-Root-Key, HSM/PKI-Abstraktionen, Editionsgrenzen | lokaler Keyroot ist kein externes HSM/KMS; Community-Plaintext und hardcodierte Auditkonfiguration bleiben bewusst zu qualifizieren |
| Privacy | PII-Pfade, Pseudonymisierung, Retention- und Auditmodelle vorhanden | Schlüssel- und Aufbewahrungsnachweise, Exportvertrauen und aktuelle Datenschutz-/Betriebsabnahme nicht in einem revisionsgebundenen Bundle belegt |

## Best-Practice- und SoC-Bewertung

### Positiv

- 75 codeführende Top-Level-Verzeichnisse unter `src/` wurden geprüft; alle
  haben die Kern-Dokumente `README.md`, `ARCHITECTURE.md` und `ROADMAP.md`.
- Der Code nutzt viele explizite Result-/Error-Objekte, RAII-Wrapper, Smart
  Pointer, Mutex-Guards und C++20-Strukturen.
- Keine klassischen unsicheren C-String-/Formatfunktionen wie `strcpy`,
  `sprintf`, `gets` oder `scanf` wurden in `src/**`/`include/**` gefunden.
- Security- und Auditkomponenten besitzen umfangreiche fokussierte
  Testquellen, einschließlich realem dateibasiertem `AuditLogger`-Pfad.
- Aktuelle Governance trennt Implementierung, CMake-Registrierung, Ausführung,
  Artefakt, Akzeptanz und menschliche Freigabe ausdrücklich.

### Defizitär

- Hostkonfiguration und Auditpolicy sind nicht an einer einzigen Authorität
  verdrahtet; Defaultwerte und YAML-Dokumentation sind teilweise Scheinstatus.
- Transport-, Policy-, Audit- und Persistenzfehler werden in mehreren Pfaden
  unterschiedlich dargestellt und teils nicht zum Caller propagiert.
- Test-Only-/Fallback-Bezeichnungen bleiben in nicht-auditsensiblen Modulen;
  der Retention-Worker wurde im Arbeitsbaum von `MockKeyProvider` auf den
  persistenten Host-Provider migriert, andere optionale Non-Production-Pfade
  erfordern weiter Einzeltriage.
- Große Composition-/Transportdateien bündeln Routing, Lifecycle, Security und
  Operationsentscheidungen und erhöhen die Wahrscheinlichkeit divergierender
  Controls.
- `APIGateway` und Scraper-HTTP sind aktuell isoliert/deaktiviert. Ihr Fix ist
  trotzdem wichtig, verhindert aber keine Produktionsbehauptung über eine
  aktiv verdrahtete Route.

## Remediation in diesem Arbeitsbaum

Die nach der Security-Prüfung umgesetzten Änderungen:

1. Verteilte Gateway-Routen werden vor `ShardRouter`-Operationen auf Scope,
   Tenant, Collection und explizite Policy geprüft.
2. OPA-Ausfälle verweigern statt native/empty-policy Allow.
3. ABAC-IP-Entscheidungen verwenden den serverseitig gestempelten Socket-Peer,
   nicht Forwarded-Header.
4. Scraper-Egress verlangt eine explizite Allowlist und blockiert lokale,
   private und link-lokale Ziele; Renderer-`extra_args` sind über HTTP nicht
   zugelassen.
5. Windows-Renderer werden ohne Shell über `CreateProcessA` gestartet; Timeout
   und Ausgabebegrenzung werden im Parent erzwungen.
6. Veraltete Linkreferenzen auf `yaml-cpp` wurden auf
   `yaml-cpp::yaml-cpp` migriert.
7. Die laufende Arbeitsbaum-Batch verschärft Auditpersistenz, PKI-Key-Authority,
   Chain-/Anchorverifikation, Purge-Crash-Recovery, Readerqualification und
   Startup-Readiness. Diese Arbeiten sind neu, breiter als die vier
   ursprünglichen Security-Findings und noch nicht in `develop` committed.

Diese Remediationen sind kein H-Sign-off und belegen keine Releasefreigabe.

## Verifikation

### Plan und Buildumfang

Der Changed-Scope-Plan wurde mit

```text
pwsh -NoProfile -File scripts/run-changed-scope.ps1 -BuildDir F:\CopilotSessionBuilds\ThemisDB -PlanOnly
```

ausgeführt. Für diese Remediation wurden nur die fokussierten
Server-/Security-/Scraper-Targets und deren direkten Abhängigkeiten verwendet;
unveränderte parallele Arbeitsbaumänderungen wurden nicht als Teil des Audit-
Ergebnisses übernommen.

### Fokussierte Ausführung

Gebaut und erfolgreich gelinkt:

- `module_server_test_api_gateway_focused`
- `module_security_test_access_control_manager_focused`
- `module_scraper_test_scraper_plugin_focused`

Ausgeführt:

```text
ctest --test-dir F:\CopilotSessionBuilds\ThemisDB --output-on-failure \
  -R "test_api_gateway_server_FocusedTests|test_access_control_manager_SecurityFocusedTests|test_scraper_plugin_scraper_FocusedTests" \
  -j 1 --timeout 120
```

Ergebnis: **3/3 PASS** (`scraper`, `access-control`, `api-gateway`).

Zusätzliche Jahresend-Ausführung im aktuellen Arbeitsbaum:

- `AuditSecurityFindingsTests`: **PASS**, 15 GoogleTest-Fälle.
- `AuditWaveCIntegrityExportFocusedTests`: **PASS**, 18 Fälle.
- `test_pki_key_provider_SecurityFocusedTests`: **PASS**.
- `AuditWaveCIntegrityExportLoadTests`: gemäß
  `audit/evidence/security_release_evidence_contract_manifest.md` bereits für
  14.000 Events in 2.317,10 s gelaufen; dieser Lauf wurde am Jahresendstichtag
  nicht erneut ausgeführt.

Der Build des `test_audit_startup_fail_closed_server_FocusedTests` wurde bis
zum Linken vorbereitet, scheiterte jedoch an zwei bestehenden
`GraphQLApiHandler`-Symbolen. Das ist kein Startup-Test-PASS; der integrierte
Full-Server-Nachweis bleibt offen.

Damit sind F-01 bis F-04 und die audit-/key-spezifischen Teilpfade als
**I/T/E im fokussierten Scope vorhanden**, aber noch nicht als A/H
abgeschlossen. Die Testläufe sind keine
Produktions-, Dauerlast-, Pentest- oder Releaseevidenz.

Zusätzliche nicht geschlossene Buildziele:

- `module_server_test_rag_collection_policy_focused`: bestehende
  LLM-/HTTP-/Sharding-Linklücken; OPA-fail-closed ist durch
  `test_access_control_manager_SecurityFocusedTests` belegt.
- `module_server_test_audit_startup_fail_closed_focused`: Link scheitert an
  zwei `GraphQLApiHandler`-Symbolen; kein Startup-PASS wird beansprucht.

Der finale Configure/Build-Ausgabestand enthält die yaml-cpp-Deprecation-Warnung
nicht mehr; aktive Root-CMake-/Test-/Modulreferenzen verwenden
`yaml-cpp::yaml-cpp`. Die Dokumentations-Metadaten-Unit-Suite lief mit
**13/13 PASS**.

Kein Full-Release-, Nightly-, Hardware-, Sanitizer-, Penetrationstest- oder
Paketgate wurde für diesen Reality Check ausgeführt.

## 2027/2028-Prognose

Die Prognose ist evidenzbasiert, aber keine Zusage. Sie extrapoliert nicht
einfach den Commitdurchsatz, sondern verlangt Gate-Schließung.

### Modellannahmen

- Die 2026er Deliveryrate von rund 81,5 PR-Integrationen pro Monat setzt sich
  fort.
- Audit-/PKI-Remediationen im Arbeitsbaum werden im Januar 2027 integriert,
  ohne neue High-Findings.
- C3 und C4 werden nicht allein durch lokale CTests geschlossen, sondern
  brauchen revisionsgebundene Sustained-Load-, Pentest-, Compliance- und
  Sign-off-Artefakte.
- Multi-Node- und GA-Termine bleiben von Wave D, Full-Server-Link, Cross-Platform
  CTest, Recovery/Chaos und Human-Sign-off abhängig.
- SOC-2-Typ-II-Evidenz braucht zusätzlich eine ausreichend lange Beobachtungs-
  und Betriebsperiode; ein sofortiger Type-II-Termin wäre nicht belastbar.

### Szenarien

| Szenario | `v2.5.0` Single-Node RC | Multi-Node Beta / GA | SOC-/Compliance-Evidenz | Voraussetzungen |
|---|---|---|---|---|
| **Beschleunigt** | Q2 2027 | Beta Q4 2027; Single-Node GA H2 2027 | SOC-2-Type-I-Readiness H2 2028 | Audit/PKI- und Startup-E2E im Q1; C3/C4 und Full-Server-Linux/Windows im Q1–Q2; Wave-D-Drills ab Q2 |
| **Basisszenario** | Q3 2027, etwa ein Quartal nach dem aktuellen 31.03.-Plan | Multi-Node Beta Q1 2028; Single-Node GA H1 2028 | Type-I-readiness H2 2028; Type-II-Periode 2029 | Residual-Remediationen im Q1 integrieren; C3/C4 Q2; D2/D3/D4 und Pentest/Recovery bis H2 2027 |
| **Verzögert** | Q1 2028 oder später | Keine belastbare GA-Aussage vor H2 2028 | SOC-2-Evidenz erst nach 2028 | Full-Server-Link/Recovery/Pentest bleiben blockiert, neue Findings verdrängen Closure oder Betriebsartefakte werden nicht erzeugt |

**Arbeitshypothese:** Das Basisszenario ist wahrscheinlicher als das aktuelle
M1/M3-Planfenster, weil die technische Implementierungsrate hoch, die
Abnahmeproduktivität aber noch nicht proportional gewachsen ist. Hohe
Commitzahlen können M1/Q1 nicht kompensieren, solange C3/C4, D2–D4,
`release_critical` und Human-Sign-off offen sind.

### Prognose-Leitindikatoren der nächsten 90 Tage

Ein Basisszenario bleibt nur dann realistisch, wenn bis Ende Q1 2027:

1. Audit-/PKI-/Startup-Änderungen commitgebunden sind und alle vier fokussierten
   Auditziele inklusive Full-Server-Link grün ausführen.
2. Ein aktueller Linux- und Windows-`release_critical`-Lauf am selben
   Kandidaten-SHA mit JUnit/Artefakten vorliegt.
3. C3 als neuer 14.000+-Event-Sustained-Load- oder stärkerer repräsentativer
   Lauf mit Workload, Dauer, Ressourcen, SHA und Artifact manifestiert ist.
4. C4 mindestens Pentest-Disposition, Compliance-Matrix, Sign-off-Paket und
   keinen offenen High-Finding-Status enthält.
5. Der erste Wave-D-Realdrill mit RPO/RTO-Messung, Restore und Operatorprotokoll
   existiert.

Ohne mindestens 1–4 ist jede RC-/GA-Prognose in Richtung verzögertes Szenario
zu verschieben.

## Nächste belastbare Akzeptanzschritte

1. Aktuelle fokussierte CTests für Gateway, Policy, Access-Control und Scraper
   gegen denselben Source-SHA vollständig bauen und ausführen; die zwei
   GraphQL-Linklücken im Startup-Test schließen.
2. Auditlogger in drei Negativszenarien beweisen: Diskfull/Permission-denied,
   fehlendes/beschädigtes Chain-State und Retention-Rewrite nach Neustart.
3. Produktions-Retention-Path auf persistenten KeyProvider umstellen und
   Encrypted-Log-Roundtrip nach Prozessneustart testen.
4. `audit.yaml` tatsächlich parsen, validieren und bis zu Logger, Reader und
   SIEM wirksam machen.
5. Wave C C3/C4 und Wave D D2/D3/D4 mit neuen, revisionsgebundenen Artefakten
   schließen; danach erst Release-/SOC-Aussagen aktualisieren.
6. Den isolierten `APIGateway` entweder mit einem autorisierten Hostpfad
   qualifizieren oder als unverdrahteten Code entfernen; keine Statusbehauptung
   aus Buildfähigkeit ableiten.

## Ergebnis

ThemisDB ist **engineering-seitig deutlich weiter als zu Jahresbeginn 2026,
aber nach diesem Jahresabschluss nicht release- oder SOC-attestierungsbereit**.
2026 erhöhte den Umfang, die Automatisierung und die Hardening-Tests stark. Die
verbleibende Lücke liegt weniger in fehlendem Quellcode als in commitgebundener,
plattformweiter, operativer und menschlich abgenommener Evidenz.

Arbeitsbaum-Prognose: Die vier ursprünglichen Security-Findings und wesentliche
Audit-/Key-Risiken sind technisch bearbeitet; H-Sign-off, Full-Server-E2E,
Wave-C/D und Releasegates bleiben offen. Das Basisszenario verschiebt die
geplante Single-Node-RC/GA-Linie auf Q3 2027 / H1 2028 und eine belastbare
SOC-Type-I-Readiness auf H2 2028; Type II folgt erst nach einer ausreichenden
Betriebsperiode.

## Offene Annahmen und Grenzen

1. Der Audit bewertet öffentliche Source- und Repositoryevidenz; vertrauliche
   Pentestdetails und private Plugins wurden nicht als technische Wahrheit
   angenommen.
2. DNS-Rebinding und Redirects bleiben für jeden später verdrahteten
   Browser-/Scraperpfad eine zusätzliche Egress-/Sandbox-Frage. Eine
   Allowlist allein ersetzt keinen prozess- oder netzwerkseitigen Egress-
   Enforcement.
3. Der Source-Audit 2026-12-12 ist die letzte kanonische Inventur, aber wegen
   470 Commits und 3.925 geänderten Dateien nicht mehr frisch genug für eine
   Current-Status-Promotion.
4. Die Ergebnisse dieses Dokuments sind Reviewmaterial mit
   `Human_Review: false`; sie verändern weder Roadmap- noch Release-Status.
5. Prognosen beruhen auf Repositorytrend und Gatezustand, nicht auf GitHub-
   Kapazitäts-, Budget-, Personal- oder Kundenzusagen. 2027-Plantermine bleiben
   normative Ziele; die Szenarien hier sind bewusst keine Releasecommitments.
