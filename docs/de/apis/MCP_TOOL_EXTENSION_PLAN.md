---
Author: "ThemisDB Team"
Created: "2026-08-17"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# MCP Tool Extension Plan — ThemisDB

**Version:** 1.0  
**Status:** 📋 Planungsphase  
**Erstellt:** 2026-08-17  
**Ziel-Branch:** `develop`  
**Wave-Alignment:** Wave B/C (Q4 2026 – Q1 2027)

---

## Inhaltsverzeichnis

- [Ausgangslage](#ausgangslage)
- [Ziel](#ziel)
- [Aktuell registrierte Tools (Bestand)](#aktuell-registrierte-tools-bestand)
- [Neue Tool-Gruppen](#neue-tool-gruppen)
  - [Gruppe 1: Knowledge Graph / Retrieval](#gruppe-1-knowledge-graph-retrieval)
  - [Gruppe 2: Vector Search & Hybrid Search](#gruppe-2-vector-search-hybrid-search)
  - [Gruppe 3: Plugin & LLM Management](#gruppe-3-plugin-llm-management)
  - [Gruppe 4: Operations & Monitoring](#gruppe-4-operations-monitoring)
  - [Gruppe 5: Updates & Maintenance](#gruppe-5-updates-maintenance)
  - [Gruppe 6: Security & Audit](#gruppe-6-security-audit)
  - [Gruppe 7: Schema & Index (Ergänzungen)](#gruppe-7-schema-index-ergänzungen)
- [Implementierungsphasen](#implementierungsphasen)
- [API-Kontrakt je Tool](#api-kontrakt-je-tool)
- [Integrationspunkte in mcp_server.cpp](#integrationspunkte-in-mcp_servercpp)
- [Test-Strategie](#test-strategie)
- [Fehlerbehandlung & Fehlercodes](#fehlerbehandlung-fehlercodes)
- [Akzeptanzkriterien](#akzeptanzkriterien)
- [Production Readiness Checklist](#production-readiness-checklist)
- [Known Issues & Limitations](#known-issues-limitations)
- [Breaking Changes](#breaking-changes)

---

## Ausgangslage

Der ThemisDB MCP Server (`src/server/mcp_server.cpp`, `include/server/mcp_server.h`)
registriert eingebaute Tools via `registerDefaultTools()` und optional
`attachAIOrchestrator()`. Die folgenden Gruppen sind ein Plan; Registrierung,
Transport-Verfügbarkeit und Freigabe müssen je Tool im aktuellen Build
nachgewiesen werden. Die [Server-Roadmap](../../../src/server/ROADMAP.md) führt
die offenen Sicherheits- und Betriebs-Gates; ein Maturity-Score allein belegt
keine Produktionsreife.

**Bestehende Implementierung:**
- Historischer Maturity-Score: 86/100; kein Nachweis aktueller Freigabe
- Registrierung via `McpServer::registerTool(name, description, input_schema, handler)`
- Handler-Typ: `std::function<json(const json& args)>`

---

## Ziel

Die Tool-Palette des ThemisDB MCP Servers von 19 auf **~40 Tools** erweitern, um:

1. KI-gestützte RAG/Retrieval-Workflows vollständig abzudecken
2. Knowledge-Graph-Navigation für LLM-Agenten bereitzustellen
3. Betriebliche Observability-Tools für Agenten zugänglich zu machen
4. Plugin- und LLM-Lifecycle-Management über MCP zu ermöglichen
5. Security- und Audit-Operationen für privilegierte Agenten zu exponieren

---

## Aktuell registrierte Tools (Bestand)

| Tool-Name | Gruppe | Status |
|---|---|---|
| `query` | Data Access | ✅ Produktiv |
| `put_entity` | Data Access | ✅ Produktiv |
| `get_entity` | Data Access | ✅ Produktiv |
| `delete_entity` | Data Access | ✅ Produktiv |
| `get_schema` | Schema | ✅ Produktiv |
| `get_stats` | Monitoring | ✅ Produktiv |
| `create_index` | Index | ✅ Produktiv |
| `drop_index` | Index | ✅ Produktiv |
| `list_indexes` | Index | ✅ Produktiv |
| `ai_cleanup_snapshots` | Maintenance | ⚠️ Stub |
| `llm_complete` | LLM | ✅ Produktiv |
| `llm_embed` | LLM | ✅ Produktiv |
| `llm_chat` | LLM | ✅ Produktiv |
| `database_query_with_llm` | LLM + Query | ✅ Produktiv |
| `get_error_info` | Diagnostics | ✅ Produktiv |
| `search_errors` | Diagnostics | ✅ Produktiv |
| `introspect_database` | Diagnostics | ✅ Produktiv |
| `llm_orchestrate` | AI Orchestration | ✅ Produktiv |
| `llm_list_modes` | AI Orchestration | ✅ Produktiv |

---

## Neue Tool-Gruppen

### Gruppe 1: Knowledge Graph / Retrieval

**Wave:** B (Q4 2026 initial registrations; completion target Q1 2027)

**Priorität:** Hoch  
**Implementierungsaufwand:** Offen; die vorhandenen Handler sind nicht an einen Graph-Provider gebunden.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `kg_neighbours` | Nachbarn eines Knotens abrufen (Tiefe, Kantentypen konfigurierbar) | Q4 2026 |
| `kg_shortest_path` | Kürzester Pfad zwischen zwei Knoten (Dijkstra / BFS) | Q4 2026 |
| `kg_subgraph` | Teilgraph um einen Anker-Knoten extrahieren | Q1 2027 |
| `kg_node_properties` | Alle Eigenschaften eines Knotens abrufen | Q4 2026 |

**Design Constraints:**
- Maximale Antwortgröße begrenzen (default: 1.000 Knoten/Kanten, konfigurierbar)
- Zyklen im Graphen müssen sicher behandelt werden (Besuchsliste)
- Fehlerpfad bei nicht-existierendem Knoten: JSON-Fehler mit Code, keine Exception

**Quellstatus (2026-12-01):** [`toolKgNeighbours`,
`toolKgShortestPath` und `toolKgNodeProperties`](../../../src/server/mcp_server.cpp)
sind registriert; `kg_subgraph` ist weder registriert noch implementiert.
Die Handler bauen AQL und rufen `toolQuery` auf, statt einen typisierten
Graph-Provider zu verwenden. `kg_neighbours` begrenzt
`max_nodes` erst beim Mapping des bereits vollständig zurückgegebenen
Query-Ergebnisses. `kg_shortest_path` führt eine nicht begrenzte
`ANY SHORTEST_PATH`-Abfrage aus; `max_hops` weist nur negative Werte zurück
und beeinflusst nachträglich das Feld `found`, ohne einen zu langen Pfad aus
der Antwort zu entfernen. Die Werte begrenzen somit nicht zuverlässig
Backend-Arbeit oder Speicherbedarf. Die separate P0-Anforderung für den nicht
auf die Collection begrenzten Rohschlüsselzugriff von `kg_node_properties`
steht in der [Server-Roadmap](../../../src/server/ROADMAP.md#in-progress).
Details und Abnahmekriterien stehen unter
[SVR-MCP-GRAPH-01](../../../src/server/ROADMAP.md#short-term-3-6-months).

### Gruppe 2: Vector Search & Hybrid Search

**Wave:** B (Q4 2026)  
**Priorität:** Hoch  
**Implementierungsaufwand:** Offen; es ist kein Vector-/Retrieval-Provider in die Handler injiziert.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `semantic_search` | Vektor-basiertes semantisches Retrieval (kNN) | Q4 2026 |
| `hybrid_search` | BM25 + Vektor kombiniert mit Gewichtungsparameter | Q4 2026 |
| `rag_retrieve` | RAG-Pipeline: Embed → Search → Rerank → Return | Q4 2026 |
| `vector_index_list` | Verfügbare Vektor-Indizes auflisten | Q4 2026 |

**Design Constraints:**
- `semantic_search` und `hybrid_search` akzeptieren sowohl Text-Query (auto-embed) als auch direkten Embedding-Vektor
- `rag_retrieve` gibt Quellen + relevante Chunks in strukturierter Form zurück (für LLM-Context)
- Maximale Kandidatenanzahl (`top_k`) begrenzt auf 200 (konfigurierbar)

**Quellstatus (2026-12-01):** Die vier Tools sind registriert, aber nicht
end-to-end funktionsfähig. `toolSemanticSearch` übergibt Embedding,
Schwellwert und `top_k` als nichtleere `bind_vars` an `toolQuery`; dieser
weist Bindungen zurück. Ohne `THEMIS_ENABLE_LLM` scheitert die Suche bereits
mit fehlendem Embedding-Backend. `hybrid_search` und `rag_retrieve` brechen
über denselben semantischen Pfad ab. Die Handler nutzen keinen
`VectorIndexManager`; die AQL-Suche berechnet Cosine-Scores über Dokumente,
ignoriert `filter` und interpoliert den Collection-Namen ungeprüft. Die
Hybrid-Suche verwendet `CONTAINS` statt BM25 und einen konstanten BM25-Score.
RAG sortiert vorhandene Scores erneut statt einen Reranker aufzurufen, gibt
als Quelle nur ID/Collection zurück und schätzt Tokens mit Zeichen/4 ohne
Validierung von `max_chunk_tokens`. `vector_index_list` liest generische
Index-Metadaten und setzt den Status stets auf `ready`. Der Server-Roadmap-
Eintrag [SVR-MCP-VECTOR-01](../../../src/server/ROADMAP.md#short-term-3-6-months)
enthält die vollständigen Provider-, Autorisierungs-, Bounds- und Test-Gates.

### Gruppe 3: Plugin & LLM Management

**Wave:** B/C (Q4 2026 – Q1 2027)  
**Priorität:** Mittel  
**Implementierungsaufwand:** Mittel (Anbindung an LLMPluginManager)

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `plugin_list` | Geladene Plugins auflisten mit Status und Metadaten | Q4 2026 |
| `plugin_load` | Plugin dynamisch laden (mit Signaturvalidierung) | Q1 2027 |
| `plugin_unload` | Plugin entladen (mit Drain-Wartezeit) | Q1 2027 |
| `llm_model_list` | Verfügbare LLM-Modelle und deren Status | Q4 2026 |
| `llm_model_status` | Detailierter Status eines spezifischen Modells | Q4 2026 |

**Design Constraints:**
- `plugin_load` und `plugin_unload` erfordern erhöhte Berechtigungen (`admin`-Scope)
- `plugin_load` muss Signaturvalidierung synchron durchführen; lädt nicht bei Validierungsfehler
- Status-Tools sind read-only, keine Berechtigungsanforderung über Standard-Auth hinaus

### Gruppe 4: Operations & Monitoring

**Wave:** C (Q1 2027)  
**Priorität:** Mittel  
**Implementierungsaufwand:** Noch zu bestimmen; die Provider- und Autorisierungsgrenzen sind im MCP-Pfad nicht belegt.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `health_check` | Server-Health inkl. Shard-Status und Subsystem-Zustand | Q1 2027 |
| `metrics_snapshot` | Aktuelle Performance-Metriken (Latenz-Perzentile, Durchsatz) | Q1 2027 |
| `shard_status` | Sharding-Topologie, Verteilung und Replikationsstatus | Q1 2027 |
| `compaction_trigger` | RocksDB Compaction manuell anstoßen | Q1 2027 |
| `connection_pool_status` | Status des Connection Pools | Q1 2027 |

**Design Constraints:**
- Die Scope-Zuordnung ist ein Entwurfsziel, noch keine implementierte MCP-Autorisierung. `ToolHandler` erhält derzeit nur JSON-Argumente; vertrauenswürdige Caller-Identität muss am MCP-Ingress verfügbar sein.
- Bestehende Health-, Monitoring- und Shard-Reparatur-Handler sind separate Server-/HTTP-Oberflächen und dürfen nicht als bereits verdrahtete MCP-Provider behandelt werden.
- Wenn HTTP-Auth aktiviert ist, verwendet der Shard-Reparatur-HTTP-Pfad `admin:sharding:read` für Health und `admin:sharding:write` für Mutationen; eine MCP-Abbildung muss diesen Vertrag explizit festlegen.
- `compaction_trigger` erfordert eine explizite Admin-Autorisierung sowie Rate-Limit, Timeout und Abbruchsemantik; ein konkreter MCP-Provider ist noch nicht identifiziert.
- Metriken sind Snapshot-basiert (nicht Streaming) — für Streaming: SSE-Endpoint
- `shard_status` gibt strukturiertes JSON zurück, das direkt für LLM-Analyse geeignet ist

**Quellstatus (2026-12-01):** `McpServer::registerDefaultTools()` enthält
keines der fünf Group-4-Tools. `MonitoringApiHandler`,
`HealthErrorService` und `ShardRepairApiHandler` sind vorhanden, aber nicht
als MCP-Provider angebunden. `connection_pool_status` und
`compaction_trigger` haben im geprüften MCP-Pfad keinen nachgewiesenen
Provider. Die Roadmap führt diese Arbeit als offen unter
[SVR-MCP-OPS-01](../../../src/server/ROADMAP.md#mid-term-6-12-months); die Datei
`tests/server/test_mcp_ops_tools.cpp` ist nicht vorhanden.

### Gruppe 5: Updates & Maintenance

**Wave:** C (Q1 2027)  
**Priorität:** Mittel  
**Implementierungsaufwand:** Noch zu bestimmen; der bestehende Update-HTTP-Adapter bildet die geplanten Lifecycle-Operationen nicht ab.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `update_list_pending` | Ausstehende Updates/Migrationen auflisten | Q1 2027 |
| `update_apply` | Schema-/Daten-Migration anwenden | Q1 2027 |
| `update_rollback` | Letzten Update-Batch zurückrollen | Q1 2027 |
| `backup_create` | Snapshot/Backup initiieren | Q1 2027 |
| `backup_list` | Verfügbare Backups auflisten | Q1 2027 |
| `backup_restore` | Backup wiederherstellen (mit Bestätigungs-Token) | Q2 2027 |

**Design Constraints:**
- `backup_restore` ist destruktiv: erfordert `confirm_token` (einmaliges Token aus `backup_list`) zur Bestätigung
- `confirm_token` ersetzt keine Autorisierung. Mutationstools benötigen vertrauenswürdige Caller-Identität am Ingress; IDs und Tokens aus JSON-Argumenten sind keine Identitätsnachweise.
- `UpdateApiHandler` verwendet `utils::UpdateChecker` und exponiert Status, manuellen Check und Konfiguration. Er ist kein Provider für pending migrations, `update_apply` oder `update_rollback`.
- Update-Lifecycle muss an eine explizite `themis::updates`-Capability gebunden werden; Software-Deployment, Schema-Migration und Update-Checker-Konfiguration sind getrennte Operationen mit eigenen Fehler- und Rollback-Verträgen.
- Die drei Backup-Tools und der Bestätigungs-Token sind im geprüften
  eingebauten MCP-Toolset nicht implementiert; Host-Registrierungen können
  abweichen.
- Vor Veröffentlichung: vertrauenswürdige Identität und Berechtigung am
  tatsächlichen Ingress prüfen; den einmaligen, ablaufenden Token an
  Principal, Backup und genaue Restore-Operation binden und konkurrierende
  Einlösung, Wiederholung, Abbruch und Ergebnis behandeln. Keine Identität
  aus Tool-Argumenten als vertrauenswürdig übernehmen.
- Backup/Restore als direkt komponierte Domain-Fähigkeit anbinden, nicht über
  einen transportfremden Update-Handler. Erst nach den Wiederherstellungs-,
  Integritäts- und Outcome-Gates der
  [Storage-Roadmap](../../../src/storage/ROADMAP.md) und bei Shard-Backups der
  [Sharding-Roadmap](../../../src/sharding/ROADMAP.md) veröffentlichen.
- `update_apply` und `update_rollback` erfordern `admin`-Scope
- Fehlercodes folgen dem Updates-Modul-Bereich [7400–7499]
- `update_rollback` nutzt das bestehende Isolation-Modell aus dem Updates-Modul

**Quellstatus (2026-12-01):** `McpServer::registerDefaultTools()` enthält
keines der sechs Group-5-Tools. `UpdateApiHandler` bedient ausschließlich
`utils::UpdateChecker`-Status, manuellen Check und Konfiguration. Die
`BackupManager`- und `CloudBackupCoordinator`-Implementierungen begründen
keine sichere MCP-Restore-Freigabe: Die Storage-Roadmap führt nicht-atomare
Restore-Cutover- und Integritätslücken, die Sharding-Roadmap einen
Restore-Pfad ohne tatsächlich angewandten Zustand. Die Arbeit ist offen als
[SVR-MCP-UPD-01 und SVR-MCP-BKP-01](../../../src/server/ROADMAP.md#mid-term-6-12-months).
`tests/server/test_mcp_update_tools.cpp` ist nicht vorhanden.

### Gruppe 6: Security & Audit

**Wave:** C/D (Q1–Q2 2027)  
**Priorität:** Niedrig–Mittel  
**Implementierungsaufwand:** Noch zu bestimmen; die MCP-Identitäts-, Scope- und Ergebnisgrenzen sind nicht implementiert.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `audit_log_query` | Audit-Log abfragen (RBAC-gefiltert, nur eigene Scopes) | Q1 2027 |
| `permission_check` | Berechtigungs-Check für Ressource/Aktion | Q1 2027 |
| `token_validate` | Auth-Token validieren und Claims inspizieren | Q1 2027 |
| `security_scan_status` | Letzten Sicherheits-Scan-Status abrufen | Q2 2027 |

**Design Constraints:**
- `audit_log_query` muss serverseitig an den authentifizierten Principal gebunden und auf eine explizite Feld-Allowlist beschränkt sein. Ein `user`-Filter aus Request-Argumenten ist keine Autorisierungsgrenze.
- `token_validate` gibt Claims zurück, aber **niemals** den Token selbst zurück
- Die MCP-Tools dürfen keine beliebigen, vom Aufrufer gelieferten Tokens als Validierungs-/Berechtigungsoracle akzeptieren. Caller-Identität und benötigter Scope müssen aus vertrauenswürdigem MCP-Kontext stammen.
- `security_scan_status` ist read-only, kein `admin`-Scope erforderlich

**Quellstatus (2026-12-01):** [`McpServer::registerDefaultTools()`](../../../src/server/mcp_server.cpp)
enthält keines der vier Group-6-Tools.
[`AuditApiHandler`](../../../src/server/audit_api_handler.cpp) ist ein
HTTP-seitiger Logleser ohne Caller-Kontext; die
[`HTTP-Route`](../../../src/server/http_server.cpp) prüft `audit:read` nur bei
aktivierter Authentifizierung und übergibt den Request-Filter `user` an den
Handler. Die Antwort enthält unter anderem `oldValue`, `newValue`, IP-,
Session- und Fehlerfelder. Der Handler liest und sortiert den gesamten Log
vor der Seitenauswahl; eine fehlende Datei wird als leeres Ergebnis
behandelt, fehlerhafte Zeilen werden übersprungen. Das belegt weder
caller-scoped RBAC, Datenminimierung, begrenzte Paging-Kosten noch einen
expliziten Vollständigkeitsstatus.
[`AuthMiddleware`](../../../include/server/auth_middleware.h) hat
Token-/Scope-APIs, aber `ToolHandler` erhält ausschließlich JSON-Argumente. Für
`security_scan_status` wurde kein Provider gefunden;
`tests/server/test_mcp_audit_tools.cpp` ist nicht vorhanden.
Die Arbeit ist offen als
[SVR-MCP-SEC-01](../../../src/server/ROADMAP.md#mid-term-6-12-months).

### Gruppe 7: Schema & Index (Ergänzungen)

**Wave:** B (Q4 2026)  
**Priorität:** Hoch  
**Implementierungsaufwand:** Für `explain_query` noch offen; Schema-Diff und
Schema-Validierung sind als explizite Metadata-Beiträge kanonisch verdrahtet.

| Tool-Name | Beschreibung | Ziel |
|---|---|---|
| `schema_diff` | Schema-Vergleich zwischen zwei Versionen | Q4 2026 |
| `schema_validate` | Schema gegen bekannte Constraints validieren | Q4 2026 |
| `explain_query` | Query-Execution-Plan ohne Ausführung abrufen | Q4 2026 |

**Quellstatus (2026-12-26):** `schema_diff` ist im Batch B9 als
`registerSchemaDiffMcpEndpoint()` der Metadata-Schicht publiziert. Die
Operation verwendet genau den hosteigenen
[`SchemaVersionManager`](../../../include/metadata/schema_version_manager.h),
nicht den unabhängigen statischen
[`SchemaDiffEngine`](../../../include/metadata/schema_diff.h). Die
Versionsstrings werden streng als positive Dezimalzahlen gelesen; fehlende
Versionen werden auf `current` aufgelöst, und gleiche Versionen ergeben einen
echten leeren Diff. Exaktes `READ_SCHEMA` und die aktuelle MCP-
Credential-Bindung werden vor jedem History-Zugriff geprüft.
`schema_validate` wird durch die Metadata-Schicht über den hosteigenen
kanonischen Schema-Read publiziert. Die Operation prüft vor dem Provider-Zugriff
exaktes `READ_SCHEMA` für die Collection, validiert Pflicht/Nullability und
unterstützte JSON-Typen (`string`, `integer`, `double`, `boolean`, `vector`,
`binary`, `null`) und meldet unbekannte deklarierte Typen ausdrücklich als
Fehler. Die alte lokale Registrierung und der Handler in `McpServer` sind
entfernt. `explain_query` gibt stets leere Plan-Knoten
und Kosten `0` zurück, ohne den Query Planner aufzurufen. Eine AQL-Explain-API
existiert in [`aql_runner.h`](../../../include/query/aql_runner.h), ist aber
nicht angebunden; andere deklarierte Sprachen benötigen einen echten Planner
oder eine explizite Unsupported-Antwort. Die Tests in
`test_mcp_search_tools.cpp` prüfen für Schema/Explain JSON-Fixtures statt der
Handler. Batch-B4/B9-spezifische Operation-, Registry- sowie reale HTTP/WS-Tests
decken `schema_validate` und `schema_diff`. Siehe
[SVR-MCP-SCHEMA-01](../../../src/server/ROADMAP.md#short-term-3-6-months).

---

## Implementierungsphasen

### Phase 1: Design / API-Kontrakt (Q3 2026)

- [x] JSON-Schema für alle neuen Tools definieren (input + output)
- [x] Auth-Scope-Anforderungen pro Tool festlegen (read / write / admin)
- [x] Fehlercode-Mapping für neue Gruppen dokumentieren
- [x] Rückwärtskompatibilität bestehender Tools verifizieren

### Phase 2: Core-Implementierung (Q4 2026 — Gruppe 1, 2, 7)

- [x] Initiale Handler für `kg_neighbours`, `kg_shortest_path` und `kg_node_properties` registriert (2026-08-26); begrenzte Provider-Ausführung und Ergebnisverträge bleiben offen, `kg_subgraph` ist nicht registriert: [SVR-MCP-GRAPH-01](../../../src/server/ROADMAP.md#short-term-3-6-months)
- [x] Initiale Registrierungen für `semantic_search`, `hybrid_search`, `rag_retrieve` und `vector_index_list` angelegt (2026-08-26); reale Provider-Ausführung und Ergebnisverträge bleiben offen: [SVR-MCP-VECTOR-01](../../../src/server/ROADMAP.md#short-term-3-6-months)
- [x] Initiale Registrierungen für `schema_diff`, `schema_validate`, `explain_query` angelegt (2026-08-26); `schema_validate` und `schema_diff` sind in den Batches B4/B9 auf kanonische Metadata-Provider migriert, der Explain-Provider-Vertrag bleibt unter [SVR-MCP-SCHEMA-01](../../../src/server/ROADMAP.md#short-term-3-6-months) offen.
- [ ] `plugin_list`, `llm_model_list`, `llm_model_status` implementieren

### Phase 3: Fehlerbehandlung & Edge Cases (Q4 2026)

- [ ] Alle neuen Handler mit vollständiger Exception-Safety ausstatten
- [ ] `inputSchema`-Verträge vor dem Handler-Aufruf zentral prüfen; gültige Dialekte und Constraints sowie die Fehlerabbildung unter [SVR-MCP-TOOL-01](../../../src/server/ROADMAP.md#short-term-3-6-months) festlegen
- [ ] Timeout-Handling für langlaufende Tools (Abbruch nach konfigurierbarem Budget)
- [ ] Leerer-Ergebnis-Pfad für alle Such-Tools definieren und testen

**Quellstatus (2026-12-01):** `registerTool` speichert das Schema und
`tools/list` gibt es als `inputSchema` aus. `tools/call` prüft jedoch nur,
dass `arguments` ein Objekt ist; fehlen die Argumente, wird `{}` an den
Handler übergeben. Erforderliche Felder, Typen und weitere Schema-Constraints
werden an der Dispatch-Grenze nicht geprüft. Der bestehende Dispatch-Test
weist nur ein Array bei leerem Schema zurück, der Netzwerk-Test kontrolliert
nur den Schema-Objekttyp in `tools/list`. Siehe
[SVR-MCP-TOOL-01](../../../src/server/ROADMAP.md#short-term-3-6-months).

**Prompt-Argumente (Quellstatus 2026-12-01):** `prompts/list` liefert über
`handleRequest` die registrierten JSON-Schema-Objekte zurück. Der Protokoll-
Pfad `handleProtocolRequest` konvertiert diese dagegen in MCP-Argument-
Deskriptoren; stdio/SSE/Standalone-WebSocket und HTTP/HTTP-WebSocket haben
damit unterschiedliche Ausgabeformen. `prompts/get` validiert die Argumente
nicht gegen das registrierte Schema. Der Standard-Prompt `simple_query`
deklariert `limit` als Integer, erhält über das Prompt-Protokoll aber einen
String und liest ihn als Integer. `complex_query` und `entity_operation`
ignorieren ihre deklarierten Argumente. Siehe
[SVR-MCP-PROMPT-01](../../../src/server/ROADMAP.md#short-term-3-6-months).

### Phase 4: Tests (Q4 2026 – Q1 2027)

- [ ] Unit-Tests für jeden neuen Tool-Handler (GTest)
- [ ] Integration-Tests mit echtem MCP-Client-Protokoll
- [ ] Negative-Tests: ungültige Argumente, fehlende Pflichtfelder, Scope-Verletzungen
- [ ] Fuzz-Tests für Query-/Search-Parameter

### Phase 5: Performance / Hardening (Q1 2027 — Gruppe 1, 3, 4, 5)

- [ ] Benchmarks für `semantic_search` und `rag_retrieve` (Ziel: p99 ≤ 500ms bei `top_k=10`, 100k Dokumenten; erst nach funktionalem Providerpfad und gegen eine konfigurationsgleiche Baseline)
- [ ] Benchmarks für `kg_neighbours` (Ziel: p99 ≤ 200ms bei depth=3, fan-out=50; erst nach Begrenzung der Backend-Arbeit aussagekräftig)
- [ ] `plugin_load` / `plugin_unload` mit Drain-Semantik implementieren
- [ ] `update_apply` / `update_rollback` mit Updates-Modul-Integration implementieren
- [ ] Alle Operations & Monitoring Tools implementieren

### Phase 6: Dokumentation & Abnahme (Q1–Q2 2027 — Gruppe 6)

- [ ] `audit_log_query`, `permission_check`, `token_validate` implementieren
- [ ] `MCP_API_SPECIFICATION.md` mit neuen Tools aktualisieren
- [ ] Beispiele und Integration-Guides ergänzen
- [ ] Production Readiness Checklist für alle Gruppen abzeichnen

---

## API-Kontrakt je Tool

### `kg_neighbours`

```json
{
  "name": "kg_neighbours",
  "description": "Retrieve neighbours of a node in the knowledge graph",
  "inputSchema": {
    "type": "object",
    "required": ["node_id"],
    "properties": {
      "node_id":    { "type": "string", "description": "Node identifier" },
      "depth":      { "type": "integer", "minimum": 1, "maximum": 5, "default": 1 },
      "edge_types": { "type": "array", "items": { "type": "string" }, "description": "Filter by edge type; empty = all" },
      "max_nodes":  { "type": "integer", "minimum": 1, "maximum": 1000, "default": 100 },
      "collection": { "type": "string", "description": "Graph collection name" }
    }
  }
}
```

**Ausgabe:**
```json
{
  "node_id": "node/42",
  "depth_reached": 2,
  "nodes": [{ "id": "...", "properties": {} }],
  "edges": [{ "from": "...", "to": "...", "type": "...", "weight": 1.0 }],
  "truncated": false
}
```

### `semantic_search`

```json
{
  "name": "semantic_search",
  "description": "Semantic vector search over embedded documents",
  "inputSchema": {
    "type": "object",
    "required": ["query"],
    "properties": {
      "query":      { "type": "string", "description": "Text query (auto-embedded) OR base64 float32 vector" },
      "top_k":      { "type": "integer", "minimum": 1, "maximum": 200, "default": 10 },
      "collection": { "type": "string" },
      "filter":     { "type": "object", "description": "Optional metadata pre-filter" },
      "threshold":  { "type": "number", "minimum": 0.0, "maximum": 1.0, "description": "Minimum similarity score" }
    }
  }
}
```

**Ausgabe:**
```json
{
  "results": [
    { "id": "...", "score": 0.92, "content": "...", "metadata": {} }
  ],
  "total_candidates_scanned": 50000,
  "query_embedding_model": "nomic-embed-text"
}
```

### `rag_retrieve`

```json
{
  "name": "rag_retrieve",
  "description": "Full RAG pipeline: embed query, search, rerank, return context chunks",
  "inputSchema": {
    "type": "object",
    "required": ["query"],
    "properties": {
      "query":           { "type": "string" },
      "top_k":           { "type": "integer", "default": 5, "maximum": 20 },
      "collection":      { "type": "string" },
      "rerank":          { "type": "boolean", "default": true },
      "include_sources": { "type": "boolean", "default": true },
      "max_chunk_tokens":{ "type": "integer", "default": 512 }
    }
  }
}
```

**Ausgabe:**
```json
{
  "context_chunks": [
    { "rank": 1, "content": "...", "score": 0.95, "source": { "id": "...", "collection": "..." } }
  ],
  "total_tokens_estimate": 1024,
  "retrieval_latency_ms": 45
}
```

### `health_check`

```json
{
  "name": "health_check",
  "description": "Get server health status including shard and subsystem state",
  "inputSchema": {
    "type": "object",
    "properties": {
      "include_shards":     { "type": "boolean", "default": true },
      "include_subsystems": { "type": "boolean", "default": true }
    }
  }
}
```

**Ausgabe:**
```json
{
  "status": "healthy",
  "uptime_seconds": 86400,
  "shards": [{ "id": 0, "status": "ok", "leader": true }],
  "subsystems": { "rocksdb": "ok", "llm": "ok", "network": "ok" },
  "version": "1.5.0"
}
```

### `explain_query`

```json
{
  "name": "explain_query",
  "description": "Retrieve query execution plan without executing the query",
  "inputSchema": {
    "type": "object",
    "required": ["query"],
    "properties": {
      "query":    { "type": "string" },
      "language": { "type": "string", "enum": ["aql", "cypher", "sql"], "default": "aql" }
    }
  }
}
```

**Ausgabe:**
```json
{
  "plan": {
    "nodes": [{ "type": "IndexScan", "index": "idx_name", "estimated_cost": 12.5 }],
    "estimated_total_cost": 12.5,
    "optimizations_applied": ["index_scan", "filter_pushdown"]
  }
}
```

---

## Integrationspunkte in mcp_server.cpp

Alle neuen Tools werden in `McpServer::registerDefaultTools()` registriert.  
Handler-Methoden werden als private Member in `McpServer` deklariert (analog zu bestehenden `toolQuery`, `toolLLMChat` etc.).

**Neue private Handler (Deklaration in `mcp_server.h`):**

```cpp
// Gruppe 1: Knowledge Graph
json toolKgNeighbours(const json& args);
json toolKgShortestPath(const json& args);
json toolKgSubgraph(const json& args);
json toolKgNodeProperties(const json& args);

// Gruppe 2: Vector / Hybrid / RAG
json toolSemanticSearch(const json& args);
json toolHybridSearch(const json& args);
json toolRagRetrieve(const json& args);
json toolVectorIndexList(const json& args);

// Gruppe 3: Plugin & LLM Management
json toolPluginList(const json& args);
json toolPluginLoad(const json& args);
json toolPluginUnload(const json& args);
json toolLlmModelList(const json& args);
json toolLlmModelStatus(const json& args);

// Gruppe 4: Operations
json toolHealthCheck(const json& args);
json toolMetricsSnapshot(const json& args);
json toolShardStatus(const json& args);
json toolCompactionTrigger(const json& args);
json toolConnectionPoolStatus(const json& args);

// Gruppe 5: Updates & Backup
json toolUpdateListPending(const json& args);
json toolUpdateApply(const json& args);
json toolUpdateRollback(const json& args);
json toolBackupCreate(const json& args);
json toolBackupList(const json& args);
json toolBackupRestore(const json& args);

// Gruppe 6: Security & Audit
json toolAuditLogQuery(const json& args);
json toolPermissionCheck(const json& args);
json toolTokenValidate(const json& args);
json toolSecurityScanStatus(const json& args);

// Gruppe 7: Schema (Ergänzungen)
json toolExplainQuery(const json& args);
// schema_diff/schema_validate: explizite Metadata-Beiträge
```

**Backend-Abhängigkeiten:**

| Handler-Gruppe | Voraussetzung (inject via McpServer::Config oder constructor) |
|---|---|
| KG-Tools | Aktuell AQL über MCP-`toolQuery`; kein injizierter Graph-Provider. Typisierte Operation und begrenzte Ausführung sind offen unter [SVR-MCP-GRAPH-01](../../../src/server/ROADMAP.md#short-term-3-6-months) |
| Vector/RAG-Tools | Aktuell `QueryEngine`/AQL und `THEMIS_LLM_EMBED`; kein injizierter `VectorIndexManager` oder Retrieval-Provider. Erfolgreicher Bindungs-/Providerpfad ist offen unter [SVR-MCP-VECTOR-01](../../../src/server/ROADMAP.md#short-term-3-6-months) |
| Plugin-Tools | `LLMPluginManager` (schon via `attachAIOrchestrator` verfügbar) |
| Operations-Tools | `health_error_service.h`, `monitoring_api_handler.h`, `shard_repair_api_handler.h` |
| Schema-Validierung | Host-eigene `SchemaReadOperation` und `IMetadataSecurityProvider` über `SchemaValidationOperation`; kein zweiter SchemaManager |
| Updates-Tools | `update_api_handler.h` |
| Audit-Tools | Vorhandene Kandidaten `audit_api_handler.h`, `auth_middleware.h`; kein MCP-Provider oder vertrauenswürdiger Caller-Kontext |
| Schema-Diff | Ein hosteigener, intern synchronisierter `SchemaVersionManager`, Metadata-RBAC und `AuthMiddleware`; kein zweiter History-Provider |
| Schema-Explain | Query-/AQL-Explain-Provider ist noch nicht mit dem MCP-Handler verbunden |

---

## Test-Strategie

### Unit-Tests (vorhandene und geplante Abdeckung)

| Datei | Testfälle |
|---|---|
| [`tests/server/test_mcp_kg_tools.cpp`](../../../tests/server/test_mcp_kg_tools.cpp) | Drei Tests: fehlende Pflichtfelder, Datenbank nicht angebunden und gleicher Start-/Zielknoten ohne Datenbank; keine Backend-Ergebnis-, Zyklus-, Limit- oder `kg_subgraph`-Abdeckung |
| `tests/server/test_mcp_search_tools.cpp` | 19 Group-2-Tests mit lokalen Argumentberechnungen und JSON-Fixtures; keine MCP-Handleraufrufe. Die sieben Group-7-Fälle sind ebenfalls Fixture-/Formtests |
| [`tests/server/test_mcp_graph_query.cpp`](../../../tests/server/test_mcp_graph_query.cpp) | Direkte AQL-Traversierung; Graph-Tool-Fehlerfälle inklusive negativer `max_hops`, aber keine erfolgreiche Graph-Ergebnisabbildung oder positive Ausführungsgrenzen; Search-Handler werden nur bei nicht angebundener Datenbank auf Fehler geprüft. Der Dispatcher-Test weist nur Nicht-Objekt-Argumente zurück, nicht Verletzungen des registrierten Schemas. `schema_validate`/`schema_diff` werden durch B4/B9-Operation-, Registry- und Netzwerk-Tests abgedeckt; `explain_query` bleibt ohne Handlerabdeckung |
| `tests/server/test_mcp_network.cpp` | Prüft die HTTP-Umwandlung eines registrierten Prompt-Schemas in Argumentdeskriptoren; kein Transport-Paritätstest für stdio/SSE/Standalone-WebSocket und keine Ausführung der typisierten Standardargumente |
| `tests/server/test_mcp_sdk_interop.py` | Ruft `simple_query` mit `node_type` auf; prüft weder das als Integer deklarierte `limit` noch die Argumentverwendung der anderen Standard-Prompts |
| `tests/server/test_mcp_plugin_tools.cpp` | Geplant, derzeit nicht vorhanden: plugin_list, plugin_load (Signatur OK/NOK), plugin_unload |
| `tests/server/test_mcp_ops_tools.cpp` | Geplant, derzeit nicht vorhanden: health_check, metrics_snapshot, shard_status, compaction_trigger und connection_pool_status |
| `tests/server/test_mcp_update_tools.cpp` | Geplant, derzeit nicht vorhanden: Update-Registrierung, vertrauenswürdige Autorisierung, Verifikation, Apply/Rollback sowie Backup-Registrierung, Token-Bindung/-Ablauf/-Wiederverwendung, Backendfehler, Abbruch und persistierter Restore-Zustand |
| `tests/server/test_mcp_audit_tools.cpp` | Geplant, derzeit nicht vorhanden: caller-scoped audit filtering, redaction, permission decision, token non-disclosure und provider failures |

### Integration-Tests

- [ ] End-to-end MCP-Protokoll-Test mit stdio-Transport für alle neuen Tool-Gruppen
- [ ] Auth-Scope-Tests: Anfragen ohne ausreichende Berechtigungen müssen mit `-32003` (Unauthorized) fehlschlagen
- [ ] Timeout-Tests: Tools die länger als Budget dauern, müssen abgebrochen werden

---

## Fehlerbehandlung & Fehlercodes

Neue Tools folgen der bestehenden Fehler-Taxonomie. Neue MCP-spezifische Codes:

| Code | Bedeutung |
|---|---|
| `-32001` | Internal error (generisch) |
| `-32003` | Unauthorized / insufficient scope |
| `-32601` | Tool handler not available |
| `-32602` | Invalid params / schema violation |
| `7400–7499` | Updates-Modul-Fehler (bestehender Bereich) |

Alle Handler müssen `try/catch` für `std::exception` implementieren und niemals eine Exception nach außen propagieren.

---

## Akzeptanzkriterien

- [ ] Alle neuen Tools erscheinen in der `tools/list`-Antwort des MCP-Servers
- [ ] Jedes Tool hat ein vollständiges `inputSchema` (JSON-Schema Draft 7)
- [ ] Alle Tools mit `admin`-Scope geben `-32003` bei fehlendem Scope zurück
- [ ] `semantic_search` p99 Latenz ≤ 500ms bei `top_k=10`, 100k Dokumente
- [ ] `kg_neighbours` p99 Latenz ≤ 200ms bei `depth=3`, fan-out ≤ 50
- [ ] `rag_retrieve` gibt strukturierte Chunks zurück, direkt verwendbar als LLM-Kontext
- [ ] `backup_restore` ohne `confirm_token` schlägt fehl (kein unbeabsichtigtes Restore)
- [ ] Alle Tests GREEN auf `develop`
- [ ] `MCP_API_SPECIFICATION.md` vollständig aktualisiert

---

## Production Readiness Checklist

- [ ] Phase 1 (API-Kontrakt) abgeschlossen
- [ ] Phase 2 (KG + Search + Schema) implementiert und getestet
- [ ] Phase 3 (Fehlerbehandlung) vollständig
- [ ] Phase 4 (Tests) alle GREEN
- [ ] Phase 5 (Plugin + Ops + Updates) implementiert
- [ ] Phase 6 (Audit + Docs) abgeschlossen
- [ ] `release_critical` CI Gate GREEN auf `develop`
- [ ] Server-Modul-ROADMAP.md aktualisiert
- [ ] MCP_API_SPECIFICATION.md v2.0 veröffentlicht
- [ ] Kein Tool als Stub registriert (alle Handler implementiert)

---

## Known Issues & Limitations

- `ai_cleanup_snapshots` ist im Bestand als Stub markiert — wird im Rahmen von Gruppe 5 (Backup-Tools) vollständig implementiert
- `plugin_load` und `plugin_unload` sind von der Plugin-Governance (private Plugin-Submodule) abhängig — Community-Edition erhält ggf. eingeschränkte Plugin-Liste
- `compaction_trigger` wirkt sich direkt auf RocksDB-Performance aus; darf nicht von automatisierten Agenten ohne Rate-Limit aufgerufen werden

---

## Breaking Changes

Keine. Alle neuen Tools sind additiv. Bestehende Tool-Registrierungen bleiben unverändert.

Die `tools/list`-Antwort wächst von ~19 auf ~40 Einträge — MCP-Clients müssen dies tolerieren (konform mit MCP-Protokoll-Spezifikation).
