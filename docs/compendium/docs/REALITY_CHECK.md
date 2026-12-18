---
Author: "ThemisDB Contributors"
Created: "2026-12-17"
Last Updated: "2026-12-18"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Compendium Reality Check

## Zweck

Dieses Dokument prüft die Versprechen des Compendiums gegen den tatsächlich
vorhandenen Quellcode und die aktiven Modul-Roadmaps. Ausgangspunkt ist die
Navigationsseite [`index.md`](index.md), die verbindliche
Feature-Matrix in [`appendix_d_feature_status.md`](appendix_d_feature_status.md)
und alle dort verlinkten Kapitel.

Ausgangsrevision der Erstprüfung: `de93d0c3` auf Branch
`copilot/reality-check-source-code`. Die nachfolgenden Konsolidierungen wurden
gegen den jeweils aktuellen Arbeitsstand dieses Branches durchgeführt.
Letzter Konsolidierungsstand: 2026-12-18.

## Kurzfazit

**ThemisDB ist kein leeres Marketing- oder Konzeptprojekt.** Im Repository
befindet sich umfangreicher C++-Quellcode für Storage, MVCC, Graph, Volltext,
Vektor, Geo, Time-Series, AQL, Analytics, LLM/RAG, Security, Netzwerk und SDKs.

**Das Compendium verspricht jedoch deutlich mehr als die aktuelle,
kanonisch belegte Release-Reife.** Es verwechselt wiederholt:

1. eine vorhandene Klasse oder API mit produktiver Host-Verdrahtung;
2. einen registrierten Unit-Test mit ausgeführter End-to-End-Evidenz;
3. eine dokumentierte Funktion mit einer vorhandenen AQL-/Wire-Syntax;
4. ein technisches Kontrollmittel mit Compliance-Zertifizierung;
5. einen Benchmark- oder Größenordnungsbeispiel mit einem reproduzierbaren
   Performance-Nachweis.

Die kanonische Aussage bleibt: ThemisDB ist aktuell **`v2.4.0-alpha` und weder
GA noch production-ready**. Der Root-Status nennt außerdem 2 Critical- und
22 High-Findings in der Audit-Ableitung
([`ROADMAP.md:114`](../../../ROADMAP.md#L114),
[`ROADMAP.md:118`](../../../ROADMAP.md#L118)).

Seit dem Erstbericht wurden Feature-Matrix und Kernkapitel repositoryweit gegen
die Root-/Modul-SOTs bereinigt. Verbleibende Zahlen in historischen Tabellen sind
nur mit Revision, Build, Hardware, Workload und Rohartefakt belastbar.

## Bewertungsskala

| Status | Bedeutung in diesem Bericht |
|---|---|
| **Implementiert** | Konkrete Produktionsquelle und ein nachvollziehbarer Aufrufer oder Host-Vertrag sind vorhanden. Das Wort bedeutet nicht automatisch GA. |
| **Kern implementiert** | Die zentrale Algorithmen-/API-Schicht existiert, aber Syntax, Host-Wiring, Persistenz, Recovery oder Security sind unvollständig. |
| **Teilweise** | Teilkomponenten, Tests oder Handler existieren; mindestens ein materieller Produktionspfad ist offen. |
| **Deklariert / konzeptionell** | Vor allem Kapiteltext, Beispiele, Prototypen oder Interfaces; kein belastbarer Produktionspfad gefunden. |
| **Nicht belegt** | Das Repository enthält keine Quelle, kein aufbewahrtes Ergebnis oder keinen belastbaren Vertrag für die konkrete Behauptung. |

## Statische Bestandsaufnahme

Die folgenden Zahlen sind als **Source-Inventar bzw. historische Prüfbasis**,
nicht als aktuelle Release-Metriken zu lesen:

- Der Provider-/Consumer-Audit inventarisiert 72 Top-Level-Pfade; davon sind
  69 codeführend.
- 17 dokumentierte Wiring-Lücken verteilen sich auf 10 partielle, 5 isolierte
  und 2 defekte Pfade
  ([`PROVIDER_CONSUMER_WIRING_GAPS.md:65`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L65),
  [`PROVIDER_CONSUMER_WIRING_GAPS.md:120`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L120)).
- Ein historischer Erstscan fand 209 rows mit `Production-Ready` und Symbolnamen;
  156 trafen exakt auf `src/`/`include/`, 53 nicht. Diese Zahlen werden nicht
  länger als aktuelles Inventar verwendet, weil die Matrix inzwischen auf
  historische/nicht autoritative Tabellen zurückgestuft und teilweise
  umformuliert wurde. Ein fehlender exakter Treffer kann weiterhin Umbenennung
  oder falsche Dokumentation bedeuten, beweist aber allein kein fehlendes Feature.
- Aktuelle Coverage ist laut Root-Roadmap nicht verfügbar. Die Benchmark-Matrix
  ist ein Inventar und kein ausgeführter Performance-Nachweis
  ([`ROADMAP.md:126`](../../../ROADMAP.md#L126)).

## Kapitelbezogener Reality Check

### Architektur, Installation und Multi-Model

| Kapitel | Realität | Beleg |
|---|---|---|
| 1–3, Architektur und Multi-Model | **Teilweise.** Separate Graph-, Vektor-, Volltext-, Geo-, Zeitreihen- und Storage-Komponenten existieren. Die behauptete einheitliche, atomare und transaktionssichere Produktionsintegration über alle Modelle ist nicht bewiesen. | [`ROADMAP.md:179`](../../../ROADMAP.md#L179), [`ROADMAP.md:185`](../../../ROADMAP.md#L185), [`src/query/ROADMAP.md:29`](../../../src/query/ROADMAP.md#L29) |
| 4, Installation | **Teilweise.** Docker- und Quell-Build-Pfade existieren, aber dokumentierte Ports, Volumes und vermeintliche fertige Images weichen von den aktuellen Artefakten ab. | Kapitel: Port `8765` und `/data`; tatsächlich Container-Port `8080` und `/var/lib/themis/data` in [`Dockerfile:253`](../../../Dockerfile#L253) und [`docker-compose.yml:27`](../../../docker-compose.yml#L27) |

### Datenmodelle

| Kapitel | Realität | Beleg |
|---|---|---|
| 5, Relational | **Teilweise / teilweise irreführend.** Ein SQL-Parser für `SELECT/INSERT/UPDATE/DELETE` ist vorhanden. Persistentes DDL, echte Constraints, automatische Index-Installation und die dokumentierte relationale Vollständigkeit sind nicht produktiv belegt. | [`include/query/sql_parser.h:17`](../../../include/query/sql_parser.h#L17), [`src/query/AQL_DDL_ROADMAP.md:36`](../../../src/query/AQL_DDL_ROADMAP.md#L36) |
| 6, Graph | **Kern implementiert.** Adjazenz, Traversierung, Ersatz und Graph-Analysen existieren. Die im Buch gezeigten SDK- und Optimizer-Verträge sind nicht durchgängig nachgewiesen. | [`include/index/graph_index.h:29`](../../../include/index/graph_index.h#L29), [`src/index/graph_analytics.cpp:96`](../../../src/index/graph_analytics.cpp#L96) |
| 7, Dokument | **Teilweise / durable Produktion offen.** Die öffentliche Implementierung enthält `InMemoryDocumentStore`; ein RocksDB-Adapter, transaktionsfähige Persistenz und produktive Sicherheit sind nicht etabliert. | [`include/document/document_store.h:12`](../../../include/document/document_store.h#L12), [`src/document/ROADMAP.md:159`](../../../src/document/ROADMAP.md#L159) |
| 8, Storage | **Kern implementiert.** RocksDB, MVCC, WAL und Recovery-Komponenten existieren. Kombinierte Recovery, sichere Restore-Pfade und End-to-End-ACID bleiben offen. | [`src/storage/ROADMAP.md:56`](../../../src/storage/ROADMAP.md#L56), [`src/storage/ROADMAP.md:66`](../../../src/storage/ROADMAP.md#L66) |
| 8, Vektor | **Kern implementiert.** `VectorIndexManager` und optionale HNSW/Backend-Pfade existieren. Das behauptete pgvector-ähnliche DDL, Recall-SLOs, Filtersemantik, Persistenz und representative Hardware-Evidenz sind nicht voll belegt. | [`include/index/vector_index.h:74`](../../../include/index/vector_index.h#L74), [`src/vector_search/ROADMAP.md:17`](../../../src/vector_search/ROADMAP.md#L17) |
| 9, Time-Series | **Kern implementiert.** Range-Queries, Aggregation, Tags und Gorilla-nahe Komponenten existieren. Automatische TTL/Retention, produktives Buffered-Ingest und Host-Registrierung sind nicht überall belegt. | [`include/timeseries/tsstore.h:97`](../../../include/timeseries/tsstore.h#L97), [`src/timeseries/ROADMAP.md:29`](../../../src/timeseries/ROADMAP.md#L29) |
| MVCC/HLC | **Komponente implementiert, Systemintegration teilweise.** HLC, Versionen, Snapshot-Reads und APIs sind real. Globale Isolation, Coordinator-Recovery und Branch-/Snapshot-Publikation sind nicht als kompletter Systemvertrag belegt. | [`include/storage/mvcc_store.h:20`](../../../include/storage/mvcc_store.h#L20), [`src/transaction/ROADMAP.md:44`](../../../src/transaction/ROADMAP.md#L44) |

### Suche, Geo, Query und AQL

| Kapitel | Realität | Beleg |
|---|---|---|
| 13, Volltext und Hybrid Search | **Kern implementiert / API-Syntax driftet.** BM25, Phrase/Fuzzy, Stemming und Postings existieren. Die dokumentierten Funktionsnamen und Signaturen stimmen teilweise nicht mit dem Quellvertrag überein. | [`include/index/inverted_index.h:16`](../../../include/index/inverted_index.h#L16), [`src/query/functions/fulltext_functions.cpp:381`](../../../src/query/functions/fulltext_functions.cpp#L381) |
| 14, Geospatial | **Kern implementiert / Ingress teilweise.** R-Tree, Intersect/Contains und Tests existieren. Automatisches spatial DDL, API/EWKB-Publikation und transaktionskonsistente Sidecar-Updates sind offen. | [`include/geo/geo_rtree.h:20`](../../../include/geo/geo_rtree.h#L20), [`src/geo/ROADMAP.md:68`](../../../src/geo/ROADMAP.md#L68) |
| 28, AQL | **Teilweise.** Parser und viele Funktionen sind real. Die Zahl „479 Elemente“, vollständige DML-Ausführung und persistentes DDL sind nicht belegt. AQL-Mutationen gelten im Root-Status weiter als Prototyp. | [`src/query/ROADMAP.md:29`](../../../src/query/ROADMAP.md#L29), [`ROADMAP.md:2192`](../../../ROADMAP.md#L2192) |
| 34, Query-Optimierung | **Teilweise.** Prädikatsordnung, Kostenwahl, parallele Ausführung und einige Join-/Vector-/Geo-Pfade existieren. Produktions-Query-Cache, adaptive Statistik und umfassende Join-/Window-/Federation-Ausführung bleiben offen. | [`include/query/query_optimizer.h:39`](../../../include/query/query_optimizer.h#L39), [`src/query/ROADMAP.md:47`](../../../src/query/ROADMAP.md#L47) |

### AI, ML, Analytics und Computer Vision

| Kapitel | Realität | Beleg |
|---|---|---|
| 12, Computer Vision | **Teilweise / viele Anwendungsszenarien konzeptionell.** YOLO/Tesseract/CLIP-Schnittstellen und Pluginpfade existieren. Einige Referenzbeispiele fehlen; der Standard-ONNX-CLIP-Pfad ist degradierte Deterministik statt echtes Bildmodell-Inferenz. | [`cmake/features/PluginFeatures.cmake:79`](../../../cmake/features/PluginFeatures.cmake#L79), [`src/image_analysis/ROADMAP.md:24`](../../../src/image_analysis/ROADMAP.md#L24) |
| 15 und 29, Analytics / Process Mining | **Kern implementiert.** OLAP, CEP, Views, Model-Serving, Event-Extraktion und Process-Discovery existieren. Mehrere SQL-artige Kapitelbeispiele sowie reale AQL-/LLM-E2E- und Benchmark-Nachweise fehlen. | [`src/analytics/ROADMAP.md:85`](../../../src/analytics/ROADMAP.md#L85), [`src/analytics/process_mining.cpp:480`](../../../src/analytics/process_mining.cpp#L480) |
| 16a/18a, ML | **Teilweise.** llama.cpp-Inferenz, CPU-Training, Model-Serving und einzelne Trainings-APIs sind real. Native GPU-/AdaLoRA-Trainingsproduktion, Modell-Lifecycle und breite MLOps-/Feature-Store-Aussagen sind nicht geschlossen. | [`include/llm/llama_wrapper.h:260`](../../../include/llm/llama_wrapper.h#L260), [`src/training/ROADMAP.md:23`](../../../src/training/ROADMAP.md#L23), [`src/training/ROADMAP.md:154`](../../../src/training/ROADMAP.md#L154) |
| 17a, LLM/RAG | **Funktionsreich, release-bedingt.** LLM- und RAG-Komponenten sind vorhanden. Die Kapitel-Syntax `PROMPT()`, `GENERATE()` und das behauptete echte `EMBED()` entsprechen nicht dem produktiven Parser-/Provider-Vertrag; Teile fallen auf Heuristiken oder deterministische Fallbacks zurück. | [`src/aql/aql_autocomplete.cpp:81`](../../../src/aql/aql_autocomplete.cpp#L81), [`include/query/functions/ai_ml_functions.h:123`](../../../include/query/functions/ai_ml_functions.h#L123), [`src/rag/ROADMAP.md:1054`](../../../src/rag/ROADMAP.md#L1054) |
| 24, AI Ethics | **Teilweise.** Keyword-/Kontextregeln und Policy-Manager existieren. Der kanonische Plugin-Quellstand, echte RAG-Judge-Verdrahtung und rechtliche Compliance sind nicht bewiesen. | [`src/llm/ethical_guidelines_manager.cpp:245`](../../../src/llm/ethical_guidelines_manager.cpp#L245), [`src/ethics_ai/ROADMAP.md:25`](../../../src/ethics_ai/ROADMAP.md#L25) |

### Verteilung, Hochverfügbarkeit und Recovery

| Kapitel | Realität | Beleg |
|---|---|---|
| 16b, Sharding | **Teilweise.** Substanzielle Raft-, 2PC-, Transfer- und Rebalancing-Komponenten sowie fokussierte Tests existieren. Produktions-Topologie, Recovery, Transport, Autorisierung und operative Cutover-Evidenz bleiben offen. | [`src/sharding/ROADMAP.md:287`](../../../src/sharding/ROADMAP.md#L287), [`src/sharding/ROADMAP.md:496`](../../../src/sharding/ROADMAP.md#L496) |
| 17b, Skalierung | **Teilweise / Performance-Zahlen nicht freigegeben.** Es gibt relevante Komponenten und Tests, aber keine dokumentierte, representative-hardware-basierte Produktionsskala. Die im Kapitel genannten 2/4/8-Node-Kurven sind keine Release-Baseline. | [`docs/compendium/docs/chapter_17_scaling.md:20`](chapter_17_scaling.md#L20), [`src/performance/ROADMAP.md:65`](../../../src/performance/ROADMAP.md#L65) |
| 18b, HA / Replication | **Teilweise.** WAL-, Replication- und Failover-Bausteine existieren, aber das produktive Peer-/Transport-/ACK-/Failover-Ziel ist nicht geschlossen. | [`src/replication/ROADMAP.md:40`](../../../src/replication/ROADMAP.md#L40), [`src/replication/ARCHITECTURE.md:170`](../../../src/replication/ARCHITECTURE.md#L170) |
| 20, Backup / PITR | **Teilweise, recovery-sicherheitskritisch.** Backup- und PITR-Manager existieren. Restore kann das aktive DB-Verzeichnis vor erfolgreichem Öffnen entfernen; PITR deckt nicht alle Datenquellen atomar ab. | [`src/storage/ROADMAP.md:286`](../../../src/storage/ROADMAP.md#L286), [`src/storage/ROADMAP.md:336`](../../../src/storage/ROADMAP.md#L336) |

### Security, Compliance, Betrieb und Protokolle

| Kapitel | Realität | Beleg |
|---|---|---|
| 10, 21, 36, Enterprise/Auth/Security | **Teilweise.** Zahlreiche Authentikatoren, RBAC-, Audit-, Encryption- und Policy-Klassen existieren. Produktiver Principal-/Tenant-Context, HSM-/Timestamp-/Policy-Grenzen und Wave-C-/Pentest-Nachweise sind offen. | [`ROADMAP.md:20`](../../../ROADMAP.md#L20), [`src/security/TRUST.md:84`](../../../src/security/TRUST.md#L84) |
| 19 und 38, Monitoring / SRE | **Teilweise.** Metriken, Handler, Dashboards und Trace-Klassen existieren. `QueryProfiler`, `AlertingEngine` und OTel-Export sind nicht vollständig produktiv verdrahtet; Wave D ist ausdrücklich frühe Arbeit. | [`src/PROVIDER_CONSUMER_WIRING_GAPS.md:129`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L129), [`src/observability/ROADMAP.md:48`](../../../src/observability/ROADMAP.md#L48) |
| 22, Clients / SDKs | **Vorhandene Client-Quellen, Reife uneinheitlich.** C#, Go, Java, JavaScript, PHP, Python, Ruby, Rust und Swift sind als Verzeichnisse vorhanden. Eine einheitliche, ausgeführte Conformance- und E2E-Matrix für alle Sprach-SDKs fehlt. | [`clients/README.md:17`](../../../clients/README.md#L17), [`clients/README.md:71`](../../../clients/README.md#L71) |
| 25 und 30, DevOps / Deployment | **Teilweise.** Helm-Chart, Operator und viele Workflows existieren. Das im Kapitel genannte `.github/workflows/themisdb-cicd.yml` sowie der dargestellte Terraform-Bestand fehlen; der Operator ist noch nicht mit realem Kubernetes/Server-Runtime-Smoke belegt. | [`src/PROVIDER_CONSUMER_WIRING_GAPS.md:135`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L135) |
| 31, APIs / Protokolle | **Teilweise.** HTTP, gRPC, WebSocket, GraphQL und MQTT-Quellen existieren. PostgreSQL Wire besitzt keinen produktiven Listener/Host-Aufrufer; gRPC Query/Search ist nur teilweise verdrahtet und autorisiert. | [`src/PROVIDER_CONSUMER_WIRING_GAPS.md:120`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L120), [`src/server/ROADMAP.md:30`](../../../src/server/ROADMAP.md#L30) |
| 36 und 40, Hardening / Compliance | **Technische Kontrollen teilweise; Zertifizierung nicht belegt.** Quellcode oder Policies sind keine unabhängige BSI-C5-, ISO-27001-, SOC-2-, DSGVO- oder HIPAA-Zertifizierung. Der aktuelle C5-Kandidat wurde strukturell validiert, nicht zertifiziert; Pentest-Ergebnisse waren simuliert. | [`audit/BSI_C5_2026_THEMISDB_AUDIT.md:59`](../../../audit/BSI_C5_2026_THEMISDB_AUDIT.md#L59), [`ROADMAP.md:20`](../../../ROADMAP.md#L20) |
| 39, Performance Cookbook | **Techniken und Komponenten vorhanden; Zahlen nicht release-belegt.** Ohne feste Hardware, Workload, Wiederholungen, Fehlerband und aufbewahrtes SHA-gebundenes Ergebnis sind Kapitelwerte keine Produktionsgarantie. | [`src/performance/ROADMAP.md:65`](../../../src/performance/ROADMAP.md#L65), [`ROADMAP.md:126`](../../../ROADMAP.md#L126) |

## Besonders klare Überversprechen

### 1. „Production-Ready“ und Prozentwerte

Die frühere Feature-Matrix definierte `Production-Ready` als vollständig
implementiert, mit über 85 % Coverage, dokumentiert und performance-validiert.
Der aktuelle Header ist nun als Inventar- und Evidenzgrenze formuliert; die
historischen Tabellen bleiben nur als nicht autoritative Spur erhalten.
Vor der Korrektur enthielt derselbe Appendix unter anderem:

- `40/46` Production-Ready bei
  [`appendix_d_feature_status.md:80`](appendix_d_feature_status.md#L80);
- `43/46` bzw. 93 % bei
  [`appendix_d_feature_status.md:690`](appendix_d_feature_status.md#L690);
- einen älteren Abschnitt mit `0 % Production-Ready` für 25 Features bei
  [`appendix_d_feature_status.md:914`](appendix_d_feature_status.md#L914).

Diese historischen Werte waren weder zueinander noch zum Root-Status konsistent.
Der korrigierte Appendix verwendet sie nicht mehr als aktuelle Prozent-
oder Reifeaussage; der Quell-Audit inventarisiert 72 statt 46 Module.

### 2. Security- und Compliance-Zertifizierung

Kapitel 10 enthielt früher die Behauptung „100 % BSI C5 Compliance“. Diese
wurde im Remediation-Durchlauf als Kontrollmapping statt Zertifizierung
umformuliert. Der Audit bestätigt weiterhin lediglich eine strukturelle
Validierung des Candidate Bundle; Wave C/C4 und Pentest-Findings bleiben offen.

### 3. PostgreSQL Wire und Netzwerk

Historische Matrix-/Kapitelzeilen bezeichneten PostgreSQL Wire, QUIC, UDP und
gRPC als produktionsreif. Diese Labels wurden eingegrenzt. `PostgresSession`
ist Quellcode, aber isoliert; gRPC ist teilweise verdrahtet, Vector Search
erhält keinen produktiven Provider und Query/Search nutzt nicht den
vollständigen Scope-Authorizer.

### 4. CDC, Materialized Views, Scheduler und Cache

Die Klassen und APIs existieren, aber die Produktionsverdrahtung fehlt oder
ist zweigeteilt:

- CDC-Writer und Kafka-/Materialized-View-Lifecycle sind nicht als ein
  verlässlicher Produktionspfad verbunden;
- Scheduler und Worker-Pool werden konstruiert, aber Produktionsanfragen
  werden nicht an diesen Pfad eingereiht;
- der Admin-Cache und ein möglicher Query-Result-Cache sind verschiedene
  Instanzen;
- SAGA-HTTP-Routen existieren, aber kein Produktionsproduzent ruft
  `SAGALogger::logStep()` auf.

Siehe die Einträge `WR-04`, `WR-06`, `WR-07` und `WR-17` in
[`PROVIDER_CONSUMER_WIRING_GAPS.md:123`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md#L123).

### 5. LLM, RAG und Training

Es gibt umfangreiche reale LLM-/RAG-/Training-Quellen. Nicht gerechtfertigt
sind jedoch pauschale Aussagen zu End-to-End-LoRA-Training, GPU-Training,
OpenAI-Kompatibilität, Multi-GPU-Produktion, LLM-as-Judge, kontinuierlichem
Lernen oder Modell-Lifecycle. Mehrere Pfade verwenden dokumentierte CPU-,
heuristische oder deterministische Fallbacks; produktive Provider-Injektion
und reproduzierbare Leistungswerte fehlen teilweise.

## Was nach aktuellem Stand sicher als „real“ gelten kann

Die folgende Formulierung ist mit dem Repository belegt:

> ThemisDB enthält eine breit angelegte Multi-Model-/AI-Quellplattform mit
> realen C++-Kernen für RocksDB-Storage, MVCC, Graph, Volltext, Vektor, Geo,
> Time-Series, AQL, Analytics/CEP, LLM/RAG, Auth/Security, CDC, Netzwerk,
> Operator/Helm und mehrere Sprach-SDKs. Viele dieser Fähigkeiten sind als
> Bibliothek, Handler oder fokussierter Test vorhanden. Die produktive
> Zusammensetzung, Ausführung, Recovery-Sicherheit, Autorisierung, Leistung
> und GA-Freigabe sind jedoch pro Pfad unterschiedlich und noch nicht
> repositoryweit nachgewiesen.

## Empfohlene Dokumentationsregeln

1. **Kein „Production-Ready“ ohne passendes Release-Gate.** Ein Modul darf nur
   „Quellcode vorhanden“, „fokussiert getestet“ oder „isoliert verifiziert“
   heißen, solange die kanonische Release-/Execution-Evidenz fehlt.
2. **Quellpräsenz, Build-Registrierung und Runtime-Wiring trennen.**
3. **AQL-/Wire-Syntax aus Tests generieren oder automatisiert abgleichen.**
4. **Jede Benchmarkzahl mit SHA, Branch, Hardware, Compiler, Workload,
   Wiederholungen, p50/p95/p99, Fehlern und Artefakt versehen.**
5. **Compliance als Control-Mapping, nicht als Zertifizierung bezeichnen.**
6. **Pro Kapitel ein explizites Label verwenden:**
   `implemented`, `source-present`, `component-tested`, `production-wired`,
   `execution-verified`, `release-approved`.
7. **Historische Versionen nicht vermischen.** Die historische Feature-Matrix
   enthält `v1.5.0-dev`, `v1.8.0`, `v1.9.x` und `v2.4.0-alpha`; diese
   Abschnitte sind als nicht autoritativ zu behandeln.

## Durchgeführte Korrekturen und verbleibende Evidenzarbeit

1. Feature-Status-Appendix und Kapitel wurden auf Root-SOT
   `v2.4.0-alpha / non-GA` ausgerichtet.
2. PostgreSQL Wire, gRPC, CDC, SAGA, Scheduler, Query-Cache, Observability und
   Operator-Pfade wurden auf ihre `WR-*`-Evidenzgrenze zurückgestuft.
3. BSI-/SOC-/ISO-/HIPAA-Aussagen wurden als Kontrollimplementierung,
   Kontrollmapping oder Nachweiskandidat formuliert.
4. Nicht verlinkte Performancewerte wurden als historisch, illustrativ oder
   Zielwert gekennzeichnet.
5. Verbleibend: Die historischen Symboltabellen bei Bedarf aus einem
   reproduzierbaren, revisiongebundenen Scan neu inventarisieren; die frühere
   Zahl von 53 nicht exakt aufgelösten Namen ist keine aktuelle Metrik mehr.
6. Verbleibend: SQL-/AQL-/DDL-/DML-Beispiele gegen parser- und
   storagebasierte Tests synchronisieren.
7. Verbleibend: Recovery-/PITR-, Transaction-, Multi-Node- und Security-
   Evidenz vor Performance- oder GA-Aussagen nachliefern.

Die Regression gegen bekannte Übertreibungen wird zusätzlich durch
[`scripts/compendium_claim_guard.py`](../../../scripts/compendium_claim_guard.py)
und `tests/test_compendium_claim_guard.py` geprüft. Der Guard ignoriert
Codeblöcke, Front Matter, explizit historische/illustrative Abschnitte und
negative/caveat-behaftete Aussagen; er blockiert insbesondere aktuelle
Production-Ready-/GA-Tabellen, unqualifizierte Zertifizierungsclaims und
bekannte Reifeclaims für produktiv noch nicht verdrahtete Pfade.

## Grenzen dieses Reports

- Die Prüfung ist eine statische Quell- und Dokumentationsprüfung.
- Es wurden in diesem Bericht keine vollständigen Builds, Test-Suiten,
  Benchmarks, Kubernetes-Deployments, Pentests oder Zertifizierungsverfahren
  ausgeführt.
- Ein vorhandener Test ist nicht automatisch ein aktuell ausgeführter Test.
- Ein isoliert bestandener Test beweist nicht die Produktionsverdrahtung.

## Kanonische Quellen

1. [`ROADMAP.md`](../../../ROADMAP.md)
2. [`FUTURE_ENHANCEMENTS.md`](../../../FUTURE_ENHANCEMENTS.md)
3. [`DOCUMENTATION_GOVERNANCE.md`](../../../DOCUMENTATION_GOVERNANCE.md)
4. [`src/PROVIDER_CONSUMER_WIRING_GAPS.md`](../../../src/PROVIDER_CONSUMER_WIRING_GAPS.md)
5. Modulnahe `src/<module>/ROADMAP.md`, `ARCHITECTURE.md` und API-Dokumente
6. Aufbewahrte, SHA-gebundene Build-, Test-, Benchmark- und Audit-Artefakte
