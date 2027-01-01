---
Author: "ThemisDB Contributors"
Created: "2026-12-30"
Last Updated: "2026-12-30"
Status: "review"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# SOC / Separation-of-Concerns Sourcecode Reality Check — 2026-12-30

## Management Summary

**Gesamturteil:** ThemisDB ist am Prüfstand eine umfangreiche, weitgehend
implementierte `2.4.5-alpha`-Codebasis mit substantieller Security- und
Governance-Infrastruktur. Der aktuelle Quellstand ist **nicht als
produktionsreif, GA-fähig, SOC-2-zertifiziert oder extern attestiert zu
beurteilen**. Die Root-Roadmap, offenen Wave-C/D-Gates und das fehlende aktuelle
Ausführungs-/Sign-off-Paket verhindern eine solche Aussage.

Dieser Bericht verwendet „SOC“ in zwei bewusst getrennten Bedeutungen:

1. **SOC-2-ausgerichtete Kontrollprüfung:** Security, Availability,
   Processing Integrity, Confidentiality und Privacy werden als
   kontrollorientierte Prüffragen behandelt. Dies ist keine SOC-2-Attestation,
   Zertifizierung oder rechtliche Bewertung.
2. **Separation of Concerns (SoC):** Modul-, Transport-, Autorisierungs-,
   Persistenz-, Operations- und Konfigurationsgrenzen werden gegen den
   vorhandenen Quellcode geprüft.

Die wichtigste Realität ist eine widersprüchliche Reife: hochwertige
fail-closed-Muster und viele fokussierte Tests koexistieren mit aktiv
erreichbaren Kontrolllücken, nicht geladenen Auditkonfigurationen, markanten
Monolithen und einem deutlich veralteten kanonischen Source-Audit.

## Prüfidentität und Evidenzmodell

| Merkmal | Wert |
|---|---|
| Branch | `develop` |
| Prüf-HEAD am Arbeitsbeginn | `e1b63bd4e0c9819b40a9708c556d40b6905e8f9a` |
| Root-Version | `2.4.5-alpha` |
| Kanonischer Source-Audit | `audit/source/IMPLEMENTATION_AUDIT_2026-12-12.md`, SHA `95ea8d9dff642216d616cdae15c9c219a09879ec` |
| Drift zum Source-Audit | 468 Commits; 3.925 geänderte Dateien; 989.274 Inserts und 137.644 Deletes |
| Developer-Wiki | `WIKI_STATUS.json`, erzeugt 2026-12-28; nützlicher Kontext, aber keine Audit-SOT |
| Arbeitsbaum | Bereits vor Beginn verändert; fremde Änderungen wurden nicht zurückgesetzt |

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

- vollständige Zeilenprüfung aller 4.247 C/C++-Dateien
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
| F-05 | 🟠 HIGH | Offen | Audit / Control Failure | `AuditLogger::logEvent()` ist `void` und schluckt Persistenz-, Kapazitäts- und interne Fehler nach einem stderr-Diagnosepfad. Zahlreiche produktive Call-Sites behandeln Audit-Schreibfehler ebenfalls still. Der Server setzt den Betrieb fort, wenn Auditkomponenten nicht initialisiert werden konnten. | `include/utils/audit_logger.h`, `src/utils/audit_logger.cpp`, `src/server/http_server.cpp`. Die Implementierung kann im Kommentarkontrakt „fail-closed“ heißen, ohne dass der geschützte Businessvorgang den Auditverlust kennt. Remediation: Audit-Ergebnis typisieren; Start und Pflichtoperationen bei Verlust eines erforderlichen Audit-Sinks explizit verweigern; stille `catch (...) {}`-Pfade nur für ausdrücklich optionales Diagnostikauditing belassen. |
| F-06 | 🟠 HIGH | Offen | Audit Integrity / Recovery | Bei fehlender oder unlesbarer Chain-State-Datei wird auf Genesis zurückgesetzt. Der Konstruktor verifiziert nur, wenn `entry_count_ > 0`; dadurch kann eine vorhandene Logdatei mit fehlendem/beschädigtem State mit einem neuen Genesis-Kontext weiterlaufen. Archiv/Purge schreiben die Logdatei neu, ohne Kette und State atomar zu migrieren. | `src/utils/audit_logger.cpp` (`loadChainState`, Konstruktor, `archiveOldEntries`, `purgeOldEntries`). Remediation: State und Log als gemeinsame Invariante validieren, jeden vorhandenen Logzustand ohne passendes State-Datei-/Digest-Paar ablehnen, Rotation/Retention als chain-kompatible atomare Transaktion modellieren und Crash-Tests ergänzen. |
| F-07 | 🟠 HIGH | Offen | Cryptographic Boundary | Der Retention-Worker in `main_server` verwendet `MockKeyProvider` für verschlüsselte Audit-Logs. Der Provider hält Schlüssel nur im Prozessspeicher und verliert sie beim Neustart. | `src/main_server.cpp`, `include/security/mock_key_provider.h`, `src/security/mock_key_provider.cpp`. Selbst „encrypt-then-sign“ ist ohne persistenten produktiven Schlüsselprovider nicht wiederherstellbar. Remediation: Retention ausschließlich mit dem hosteigenen persistenten Provider verdrahten; bei Nichtverfügbarkeit die Featureaktivierung fail-closed verweigern; `MockKeyProvider` aus produktiven Targets/Call-Sites entfernen. |
| F-08 | 🟡 MEDIUM | Offen | Audit Reader / Configuration | `HttpServer` lädt `config/audit.yaml` bzw. `config/compliance/audit/audit.yaml` nicht, sondern erzeugt hardcoded Defaults mit `enable_fsync=false`, ohne Secondary/SIEM-Policy und mit nur editionsabhängiger Verschlüsselung. Der Audit-Reader kann den vom Logger erzeugten Plaintext-`data_b64`-Payloadpfad nicht als Event lesen und meldet dann Defaultwerte. | `src/server/http_server.cpp`, `src/server/audit_api_handler.cpp`, `config/audit.yaml`, `config/compliance/audit/audit.yaml`. Konfigurationsdokumentation suggeriert dadurch mehr wirksame Kontrolle als der Host tatsächlich anwendet. Remediation: einen einzigen typisierten Audit-Konfigurationsparser einführen, Logger/Reader aus derselben Config konstruieren und Schema-/Roundtrip-Tests ausführen. |
| F-09 | 🟡 MEDIUM | Offen | Separation of Concerns / Maintainability | `src/server/http_server.cpp` umfasst ca. 21.641 Zeilen, `src/query/query_engine.cpp` ca. 9.060, `src/main_server.cpp` ca. 7.489 und `src/storage/rocksdb_wrapper.cpp` ca. 6.514. Diese Konzentration erschwert unabhängige Security-, Lifecycle-, Transport- und Contract-Reviews. | Sourcezeileninventur 2026-12-30. Die Modularchitektur ist dokumentarisch gut getrennt; die Host-/Transportimplementierungen sind operational noch monolithisch. Remediation modularisierte Host-Services, aber keine zusätzlichen Wrapper: direkte Extraktion von Route-Registrierung, Auditbootstrap und Provider-Komposition in besitzklaren Modulen. |
| F-10 | 🟡 MEDIUM | Offen | Legacy / Marker Governance | Der aktuelle rohe Wortscan findet 754 `STUB`, 155 `MOCK`, 223 `SIMULATION`, 32 `TODO` und 1 `FIXME` in 4.247 Source-/Headerdateien. Das ist kein Defektcount, weil Kommentare, Build-Backends und Testpfade enthalten sind. | Aktueller Suchumfang: `src/**`, `include/**`, C/C++-Dateiendungen. Remediation bleibt die commit-gepinnte Einzeltriage mit Aktivierung, CMake-Pfad, Produktionsconsumer und Testevidenz; ein Rohcount darf keine Schließung begründen. |
| F-11 | 🟠 HIGH | Offen | Release / SOC Control Evidence | Wave C bleibt `overall=open` (`C3 pending`, `C4 in progress`); Wave D bleibt offen (`D2/D3/D4 pending`, kein aktueller Drill). Das Root-Release-Modell bleibt `alpha`; vollständiges `release_critical`, Top-Risk-Sign-offs sowie aktuelle Resilienz-/Pentest-/Operationsnachweise sind nicht belegt. | `ROADMAP.md`, `VERSIONING.md`, `audit/evidence/waves/REMAINING_OPEN_GATES_TRACKER.md`, Wave-C-/Wave-D-Manifeste. Remediation: exakte Kandidatenrevision, vollständige fokussierte und Release-Gates, operatorgebundene Recovery-/Soak-/Pentest-Artefakte und menschliche Abnahme. |

## SOC-2-orientierte Kontrollmatrix

Diese Matrix ist eine Source-/Evidenzsicht, keine Trust-Services-Criteria-
Abnahme.

| Kontrollfamilie | Positiver Source-/Prozesshinweis | Hauptlücke / Reality Check |
|---|---|---|
| Security | Auth-Scopeprüfungen, mTLS/JWT-Provider, Policy Engine, Inputlimits, TSA-Produktionsguards, Plugin-/Signaturpfade | Audit-Fail-open, OPA-Fallback wurde erst in diesem Arbeitsbaum geschlossen, Rest-Kontrollketten und aktuelle Pentest-Disposition fehlen |
| Availability | Timeouts, Circuit Breaker, Backpressure, Shutdown-/Lifecycle-Arbeit, Failover-/Raft-Komponenten | Wave-D-Soak/Recovery und aktuelle Produktionsreihenfolge nicht nachgewiesen; CI-Evidenz häufig strukturell statt workloadgebunden |
| Processing Integrity | MVCC/2PC-, Hash-Chain-, Signatur- und Fokus-Testquellen vorhanden | Audit-State/Retention-Konsistenz sowie mehrere Provider-/Consumer-Ketten sind nicht Ende-zu-Ende abgeschlossen |
| Confidentiality | Field Encryption, HSM/PKI-Abstraktionen, Editionsgrenzen, Plugin-/PKI-Prüfpfade | produktiver Retention-Pfad nutzt MockKeyProvider; Plaintext-Audits in Editionen; Auditkonfiguration nicht effektiv verdrahtet |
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
- Test-Only-/Fallback-Bezeichnungen sind nicht konsistent aus Produktionssource
  entfernt; `MockKeyProvider` hat einen realen Produktionscall im Retention-
  Worker.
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

Damit sind F-01 bis F-04 als **I/T/E im fokussierten Scope vorhanden**, aber
noch nicht als A/H abgeschlossen. Die Testläufe sind keine
Produktions-, Dauerlast-, Pentest- oder Releaseevidenz.

Das zusätzliche Ziel
`module_server_test_rag_collection_policy_focused` wurde nicht als PASS
übernommen: Der kombinierte Build scheiterte an nicht aufgelösten bestehenden
LLM-/HttpServer-/Sharding-Symbolen im Linkgraphen. Der OPA-fail-closed-Fall ist
deshalb zusätzlich durch den erfolgreichen
`test_access_control_manager_SecurityFocusedTests` abgedeckt; die RAG-spezifische
Zielverdrahtung bleibt ein separater Build-Blocker.

Der finale Configure/Build-Ausgabestand enthält die yaml-cpp-Deprecation-Warnung
nicht mehr; aktive Root-CMake-/Test-/Modulreferenzen verwenden
`yaml-cpp::yaml-cpp`. Die Dokumentations-Metadaten-Unit-Suite lief mit
**13/13 PASS**.

Kein Full-Release-, Nightly-, Hardware-, Sanitizer-, Penetrationstest- oder
Paketgate wurde für diesen Reality Check ausgeführt.

## Nächste belastbare Akzeptanzschritte

1. Aktuelle fokussierte CTests für Gateway, Policy, Access-Control und Scraper
   gegen denselben Source-SHA vollständig bauen und ausführen.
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

ThemisDB ist **engineering-seitig weit entwickelt, aber nach diesem Reality
Check nicht release- oder SOC-attestierungsbereit**. Die vier unmittelbar
geprüften Security-Findings sind im Arbeitsbaum korrigiert, aber noch nicht
vollständig durch laufzeitgebundene Evidenz geschlossen. Die offenen Audit-,
Key-Provider-, Retention- und Release-Evidenzrisiken verhindern eine
produktionsreife Gesamtbewertung.

## Offene Annahmen und Grenzen

1. Der Audit bewertet öffentliche Source- und Repositoryevidenz; vertrauliche
   Pentestdetails und private Plugins wurden nicht als technische Wahrheit
   angenommen.
2. DNS-Rebinding und Redirects bleiben für jeden später verdrahteten
   Browser-/Scraperpfad eine zusätzliche Egress-/Sandbox-Frage. Eine
   Allowlist allein ersetzt keinen prozess- oder netzwerkseitigen Egress-
   Enforcement.
3. Der Source-Audit 2026-12-12 ist die letzte kanonische Inventur, aber wegen
   468 Commits und 3.925 geänderten Dateien nicht mehr frisch genug für eine
   Current-Status-Promotion.
4. Die Ergebnisse dieses Dokuments sind Reviewmaterial mit
   `Human_Review: false`; sie verändern weder Roadmap- noch Release-Status.
