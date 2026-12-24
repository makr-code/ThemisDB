---
Author: "ThemisDB Team"
Created: "2026-12-24"
Last Updated: "2026-12-24"
Status: "draft"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Plan: modul-eigene Endpoint-Registrierung

## Ziel

HTTP, MCP, gRPC, WebSocket, MQTT und PostgreSQL Wire sollen ausschließlich
Transport, Protokolladaption und Verbindungslebenszeit besitzen. Fachliche
Operationen, Endpoint-Verträge und deren Registrierung werden von den
zuständigen Modulen bereitgestellt. `main_server.cpp` bleibt der einzige
Composition Root und aktiviert registrierte Endpoints explizit.

Das Ziel ist **keine** automatische Veröffentlichung öffentlicher C++-APIs,
kein universeller Service-Locator, kein globales Modul-Singleton und kein
transportneutraler Super-Adapter. Pro Transport entstehen nur die tatsächlich
benötigten Registrierungsverträge.

## Verbindliche Nichtziele

- Keine Shims, Wrapper, Fallbacks, Dual-API-Pfade, Kompatibilitäts-Aliase oder
  Simulationen in Produktionscode.
- Kein stilles Weiterleiten zwischen Transporten; ein MCP-Tool darf z. B. nicht
  intern einen HTTP-Request auslösen.
- Keine statische Selbstregistrierung aus Konstruktoren oder globalen Objekten.
- Keine automatische Route-/Tool-/Service-Freigabe allein aufgrund eines
  vorhandenen Providers, Plugins oder öffentlichen C++-Symbols.
- Keine success-shaped Responses bei fehlendem Provider, fehlender Autorisierung,
  Teilfehlern, Timeout oder Cancellation.
- Keine Migration, bei der derselbe Endpoint gleichzeitig zentral und
  modul-eigen sein darf. Der zentrale Pfad wird im selben Change-Set entfernt.
- Keine neuen Test-Doubles in Produktionszielen.

## Verbindlicher Ausgangszustand

- `HttpServer` besitzt aktuell die zentrale Route-Klassifizierung, Handler-
  Konstruktion und große Teile des Dispatchings.
- `McpServer::start()` registriert Default-Tools/Resources/Prompts selbst;
  `attachDatabase()` konstruiert dabei zusätzliche Query-/Index-/Schema-
  Provider statt die Host-Instanzen zu konsumieren.
- `main_server.cpp` konstruiert und registriert die gRPC-Services direkt.
- `PostgresWireListener` ist bereits nah am Zielbild: Er erhält den
  host-eigenen `RelationalSqlExecutor`.
- MQTT verwendet noch den globalen `MqttBroker::getInstance()` und besitzt
  keine explizite Topic-Provider-Grenze.
- Der OpenAPI-`RouteRegistry` enthält ausschließlich Metadaten und ist kein
  Laufzeit-Dispatcher. Er wird nicht als Laufzeit-Service-Registry umgewidmet.

## Acceptance Criteria

1. Jeder unterstützte Endpoint, jedes MCP-Tool und jeder gRPC-Service hat
   genau einen Owner und genau einen aktiven Registrierungsort.
2. Jede Registrierung enthält mindestens:
   - stabile öffentliche Identität;
   - Version und Capability-/Feature-Gate;
   - Owner-Modul;
   - Schema bzw. protokolltypisierte Eingabe;
   - Scope-, Resource-, Tenant- und Policy-Vertrag;
   - Operation-Callback;
   - definierte Fehler-, Timeout-, Cancellation- und Shutdown-Semantik.
3. Doppelte oder kollidierende Registrierungen verhindern den Start des
   betroffenen Hosts vor Listener-Readiness. Läuft ein optionales Modul nicht,
   ist seine Capability explizit nicht vorhanden und wird nicht durch einen
   Fallback ersetzt.
4. `HttpServer`, `McpServer`, gRPC-Listener, WebSocket-Session und MQTT-Listener
   erzeugen keine fachlichen Provider intern. Fehlende erforderliche Provider
   führen zu sichtbarem Startup-Fehler; optionale Provider führen zu einer
   explizit deaktivierten Capability.
5. Der Host verwendet für HTTP und MCP dieselbe konkret injizierte Provider-
   Instanz, wenn beide Transporte dieselbe fachliche Operation freigeben.
6. Registrierung erteilt keine Berechtigung. Protokollidentität,
   Ressourcenfreigabe und Modulpolicy werden pro Aufruf separat durchgesetzt.
7. Principal, Tenant, Resource, Deadline, Cancellation und Trace-Kontext
   werden aus dem vertrauenswürdigen Transportpunkt bis zur fachlichen
   Operation propagiert.
8. Start und Stop erfolgen in Abhängigkeitsreihenfolge. Kein registrierter
   Callback darf nach Freigabe seiner Provider-Lebenszeit laufen.
9. Öffentliche URL-, MCP-, gRPC- und Wire-Verträge bleiben innerhalb der
   aktuellen Major-Version kompatibel. Geplante Brüche werden nicht durch
   Fallbacks, sondern nur durch den genehmigten v3.0-Migrationsprozess
   umgesetzt.
10. Jedes Migrationsbatch entfernt den alten zentralen Pfad atomar und enthält
    reale Provider-/Transporttests.
11. Kein Produktionsziel enthält stubs, fixture-only oder simulierte
    Endpoint-Pfade. Tests allein dürfen reale Fehlerfälle kontrolliert
    injizieren.
12. `scripts/run-changed-scope.ps1` plant ausschließlich tatsächlich
    veränderte, fokussierte Ziele; ein Full-Release-Build ist kein Teil eines
    einzelnen Batches.

## Architektur

### 1. Fachlicher Operation-Owner

Jedes betroffene Modul exportiert eine kleine, konkrete Operation mit
getyptem Input, Resultat/Fehler und dokumentierter Lebenszeit. Das ist keine
universelle Operation-Schnittstelle.

Beispiele:

- `metadata`: lesender Schema-/Capability-Provider;
- `query`: AQL-Operation mit Limits und Cancellation;
- `index`: eindeutig autorisierte Index-Leseoperationen;
- `cdc`: Event-/Subscription-Operation;
- `maintenance`: Zustandsabfrage und klar bestätigte Admin-Operationen.

### Architekturpilot über ein neues Protokoll: RESP3

RESP3 wird als erstes neues Transportprotokoll implementiert, weil im
Repository derzeit kein RESP-Server existiert und ein realer Pilot deshalb die
folgende Architektur sichtbar prüft, ohne bestehende HTTP-/MCP-Verträge
parallel umzubauen:

- Asio-basierter TCP-Listener, RESP-Parser und Response-Encoder;
- Pipeline- und Coalescing-sicheres Framing;
- binary-safe Bulk Strings;
- explizite Authentifizierung und Tenant-/Collection-Policy;
- limits für Framezahl, Argumentzahl, Argumentgröße und Ergebnisgröße;
- Idle-, Read- und Operation-Deadlines;
- Connection/Queue-Backpressure;
- Startup-, Duplicate-Registrierungs- und Shutdown-Gates;
- echter `redis-cli`-/RESP3-Clienttest gegen einen laufenden ThemisDB-Server.

Der Pilot ist **kein Redis-kompatibler Datenbankmodus**. Es werden keine
Redis-Datentypen, Replikation, Persistence-Kommandos, Scripting, Pub/Sub,
Transactions oder eine implizite globale Keyspace-Semantik vorgetäuscht.
Unterstützte Kommandos sind exakt begrenzt und sichtbar über Capability
Discovery. Unbekannte Kommandos liefern einen RESP-Fehler; es gibt keine
Fallbacks.

#### Produktiver Read-only-Vertikalschnitt

Die erste veröffentlichte Operation verwendet eine echte, host-injizierte
tenantgebundene Entity-Read-Operation:

```text
HELLO 3
AUTH <bearer-credential>
GET <collection> <primary-key>
PING [message]
QUIT
```

`GET` liefert entweder den serialisierten, zulässigen Entity-JSON-Wert als RESP
Bulk String, `null` bei bestätigter Nicht-Existenz oder einen konkreten
RESP-Fehler. Vor dem Provideraufruf werden Credential, Tenant, exakte
Collection, Read-Scope und aktuelle Policy verifiziert. Das Client-Argument
darf weder Principal noch Tenant setzen.

Die RESP-Session besitzt ausschließlich Protokoll-, Authentifizierungs- und
Lebenszeitkontext. Die fachliche Operation wird von dem zuständigen Modul
registriert und durch den Composition Root injiziert. Der Listener erzeugt
weder `TenantManager`, `TransactionManager`, `PolicyEngine`,
`SchemaManager` noch eine zweite Query-/Entity-Facade.

#### Warum dieser Pilot die Zielarchitektur beweist

- Das neue Protokoll kann nicht versehentlich bestehende, direkte
  Serververdrahtung wiederverwenden.
- Die Registrierung muss ohne globalen Service-Locator funktionieren.
- Der Listener kann von Beginn an schlank bleiben.
- Der Pilot erzwingt eine echte Moduloperation, Authentifizierung, Limits,
  Lifecycle, Discovery und reale Netzwerkfehlerbehandlung.
- Die Architektur kann anschließend auf HTTP/MCP/gRPC übertragen werden,
  ohne bereits laufende Transportverträge zu destabilisieren.

#### Gewählte erste Operation

Für den Pilot wird ausschließlich die vorhandene exakte, transaktional
gesicherte Read-Grenze `TenantEntityOperationService::read(...)` verwendet.
REST- und MCP-seitige Behavior werden dadurch nicht als Implementierung
importiert; beide sind andere Adapter über dieselbe kanonische Operation.

`PUT`, `DEL`, `MGET`, Scan-, Query-, Graph-, Vector-, Index- und
Administrative-Kommandos werden nicht in diesem Pilot veröffentlicht. Sie
gelangen erst nach ihren jeweiligen Transaktions-, Cancellation-,
Budget- und Autorisierungsgates in separate Batches.

### 2. Transportbezogene Registrierungsverträge

Kleine, separate Verträge in `include/api/` sind zulässig:

- HTTP-Endpoint-Registrierung;
- MCP-Tool-, Resource- und Prompt-Registrierung;
- gRPC-Service-Registrierung;
- WebSocket-/Stream-Kanalregistrierung;
- MQTT-Topic-/Subscription-Registrierung.
- RESP3-Kommando- und Capability-Registrierung.

Die Verträge speichern konkrete, explizite Beiträge. Sie dürfen weder Provider
erzeugen noch dynamisch nach Capabilities suchen. Handler-Typen, Pfad-Matcher,
Schema und Policy bleiben pro Transport sichtbar.

### 3. Modulbeitrag

Ein Modul legt seine Transportbeiträge in modul-eigenen Dateien an, z. B.

- `src/<module>/endpoints/http_*.cpp`;
- `src/<module>/endpoints/mcp_*.cpp`;
- `src/<module>/endpoints/grpc_*.cpp`;
- `src/<module>/endpoints/mqtt_*.cpp`.
- `src/<module>/endpoints/resp_*.cpp`.

`main_server.cpp` ruft die konkreten Beitragsfunktionen für aktivierte Module
auf. Das ist eine explizite Composition-Root-Entscheidung, keine statische
Selbstregistrierung.

### 4. Transport-Server

Die Transport-Server besitzen danach nur:

- Protokollparsing und -serialisierung;
- Listener/Session/Connection-Lifecycle;
- Transportlimits, Admission und Backpressure;
- Transportauthentifizierung und Übergabe eines verifizierten Kontexts;
- Dispatch zum registrierten Beitrag;
- protokollspezifische Status-/Fehlerabbildung;
- Metriken, Trace- und Auditgrenzen.

Fachliche Provider, Domain-Writes oder Modulinitialisierung gehören nicht in
den Transport-Server.

## Implementierungsphasen

### Phase 0: RESP3-Architekturpilot

**Pilot:** echter RESP3-Listener über TCP mit einer registrierten,
tenantgebundenen Entity-Read-Operation.

1. `include/api/resp_endpoint.h` und `include/api/resp_endpoint_registry.h`
   definieren die konkrete Registrierung: Commandname, Arity, Argumentform,
   Auth-/Scope-/Resource-Anforderung, Handler und Capability.
2. `src/network/resp_server.cpp` enthält nur Listener, Session,
   RESP-Framing, Limits, Shutdown und Dispatch.
3. `src/server/endpoints/resp_entity_read.cpp` bindet die bereits vorhandene
   host-eigene `TenantEntityOperationService::read()`-Operation. Dies ist die
   einzige Pilotregistrierung.
4. `main_server.cpp` erzeugt einen gemeinsamen Entity-Operation-Provider,
   registriert den `GET`-Beitrag und übergibt ihn dem RESP-Listener.
5. Der Listener startet erst, wenn alle Pflichtregistrierungen einzigartig und
   Provider sowie Auth-/Policy-Abhängigkeiten verfügbar sind.
6. `redis-cli` oder ein unabhängiger RESP3-Clienttest führt
   `HELLO`, `AUTH`, `PING`, `GET existing`, `GET missing`, denied collection,
   malformed frame, oversized frame, pipeline und Shutdown aus.
7. Der Pilot läuft opt-in und erhält eigene Build-/Runtime-Konfiguration. Ein
   nicht gebauter oder deaktivierter RESP-Listener meldet sich explizit
   disabled/unavailable; er verwendet keinen alternativen TCP- oder HTTP-Pfad.

**Erwartete Dateigruppen:**

- `include/api/resp_endpoint*.h`, `src/api/resp_endpoint*.cpp`;
- `include/network/resp_server.h`, `src/network/resp_server.cpp`;
- `src/server/endpoints/resp_entity_read.cpp`;
- `include/server/tenant_entity_operation_service.h` bleibt Domänenvertrag;
- `src/main_server.cpp`, `config/config.yaml`,
  `cmake/features/NetworkFeatures.cmake`, `cmake/EditionMatrix.cmake`;
- `tests/network/test_resp_*`;
- `src/network/ARCHITECTURE.md`, `src/network/API.md`,
  `src/network/ROADMAP.md`, `src/server/ARCHITECTURE.md`;
- `src/api/ARCHITECTURE.md`, `src/api/ROADMAP.md`, `CHANGELOG.md`.

**Exit-Gate:** Ein externer RESP3-Client erreicht über den neuen Listener einen
echten, autorisierten RocksDB-backed Entity-Read. Providerfehler, fehlende
Autorisierung, malformed/coalesced/pipelined Frames, Oversize und Shutdown
liefern nachweisbar keinen success-shaped Wert. Duplicate registration,
fehlender Provider und Bindfehler verhindern Listener-Readiness.

### Phase 1: Vertrag und atomarer Read-only Pilot für vorhandene Transporte

**Pilot:** gemeinsam injizierter Schema-/Metadata-Read über HTTP und MCP.

1. Die konkrete Schema-Read-Operation und den aktuellen Host-Provider im
   `metadata`-Modul bestimmen; keinen zweiten `SchemaManager` erzeugen.
2. Transportregistrierungen in `include/api/` mit konkreten Doxygen-Verträgen
   einführen:
   - Method/Path oder Toolname;
   - Schema;
   - Scope/Action/Resource-Regel;
   - Handler;
   - Feature-/Edition-Gate;
   - Lifecycle- und Fehlervertrag.
3. HTTP und MCP erhalten produktive Registries mit deterministischen
   Kollisionsprüfungen. Registrierungen werden vor dem Listenerstart
   abgeschlossen.
4. `src/metadata/endpoints/` erstellt den HTTP- und MCP-Beitrag und bindet die
   eine host-eigene Schema-Read-Operation.
5. `HttpServer` und `McpServer` werden auf den registrierten Beitrag
   umgestellt; die bisherigen Schema-Route-/Tool-Registrierungen und die
   zugehörigen Domain-Verzweigungen werden in demselben Change-Set entfernt.
6. `McpServer::attachDatabase()` verliert die Schema/Query/Index-Konstruktion.
   Provider werden durch den Host injiziert.
7. Live-HTTP- und echte MCP-Dispatchtests über TCP/stdio verwenden dieselbe
   RocksDB-/Schema-Providerinstanz.

**Erwartete Dateigruppen:**

- `include/api/*endpoint*`, `src/api/*endpoint*`;
- `include/metadata/*`, `src/metadata/*`;
- `include/server/http_server.h`, `src/server/http_server.cpp`;
- `include/server/mcp_server.h`, `src/server/mcp_server.cpp`;
- `src/main_server.cpp`;
- `src/server/route_auth_policy.inc`,
  `src/server/request_validation_middleware.cpp`;
- `tests/server/test_route_authorization_*.cpp`;
- neue fokussierte `tests/metadata/`- und `tests/server/`-Integrationstests;
- `src/metadata/ARCHITECTURE.md`, `src/server/ARCHITECTURE.md`,
  `src/api/ARCHITECTURE.md` sowie die betroffenen Roadmaps/API-Verträge.

**Exit-Gate:** HTTP und MCP erreichen einen echten, identischen Schema-Read-
Provider; alle bestehenden Antwortformen, Authentifizierungsfehler und
Discovery-Verträge bleiben intakt. Bei fehlendem Provider oder verweigerter
Collection gibt es keinen Erfolgspfad.

### Phase 2: Read-only Operationen in kohärenten Modulbatches

Jeder Batch wird vollständig migriert und der alte Pfad gelöscht.

1. Query/Explain und Count.
2. Index-, Graph- und Vector-Read.
3. Monitoring, Health, Audit-Read und Metrics.
4. CDC-/Subscription-Read mit realer Backpressure- und Revocation-Semantik.
5. RAG/Search nur nach Nachweis von echter Provider-, Budget- und
   Collection-Semantik.

`McpServer` behält keine fachlichen Default-Implementierungen. Seine
`start()`-Methode startet nur Transporte über bereits registrierte Beiträge.
`HttpServer` reduziert enum-/switch-basiertes Domain-Dispatching je Batch.

**Exit-Gate:** Kein migrierter MCP-Handler erzeugt SQL/AQL, Storage-Manager oder
Index-Provider selbst; jeder Read hat reale HTTP- und MCP-Providerparität,
negative Authorizationstests und Backendfehlerverifikation.

### Phase 3: MCP Tool-Schema und Trusted Context

1. Toolargumente werden vor Handler-Aufruf gegen das registrierte Schema
   validiert.
2. Handler und Schema werden unter demselben Registry-Snapshot ausgewählt.
3. Principal, Tenant, Resource, Deadline, Cancellation und Trace-Kontext
   erreichen die Operation.
4. Netzwerkfreigabe eines Tools ist eine separate, explizite
   Registrierungsentscheidung.
5. Verzögerte Approval-Ausführung erhält keine Identität aus JSON; sie
   revalidiert Credential-, Policy-, Resource- und Tenantzustand.

**Exit-Gate:** Ungültige Argumente und verweigerte Ressourcen führen zu null
Provider-Aufrufen; Revocation und Ablauf während Pending Approval werden
sichtbar abgewiesen.

### Phase 4: gRPC, GraphQL und PostgreSQL Wire

1. `GrpcApiServer` wird zum kanonischen Listener-/Registrierungsowner. Die
   direkte Service-`builder.RegisterService()`-Logik in `main_server.cpp`
   wird entfernt.
2. Module liefern gRPC-Service-Beiträge und host-eigene Dependencies.
   Service-Owner und Listener-Owner bleiben getrennt.
3. GraphQL bindet die gleiche Query-Operation wie HTTP/MCP, ohne eigenen
   `QueryEngine`-Provider.
4. PostgreSQL nutzt weiterhin einen protocol-spezifischen
   `RelationalSqlExecutor`, erhält aber dessen Registrierung/Lifecycle über den
   gleichen Host-Kompositionsmechanismus.
5. Kernservice, ThemisDB-Service, WAL-Service und Plugin-RPC werden einzeln
   registriert; ihre Lifecycle- und Autorisierungsverträge dürfen nicht
   zusammenfallen.

**Exit-Gate:** Jeder gRPC-/Wire-Service ist real registriert, besitzt explizite
Startup-/Shutdown-Verträge und verwendet dieselben autorisierten Read-Provider
wie die vergleichbare HTTP/MCP-Operation, soweit die Protokollsemantik gleich
ist.

### Phase 5: WebSocket und MQTT

1. WebSocket-Upgrade und Stream-Auth bleiben im Transport. CDC, GraphQL-WS oder
   Query-Streams registrieren nur ihre Kanal-/Message-Operationen.
2. MQTT wird von globalem Broker-Zugriff entkoppelt:
   - Session besitzt Protokollzustand;
   - Broker besitzt Verbindung/Subskriptionszustand unter Host-Lifetime;
   - fachliche Publish-/Subscribe-Consumer werden explizit pro Topic-Bereich
     registriert;
   - CDC-Producer konsumiert den veröffentlichten MQTT-Provider.
3. Queuegrenzen, Backpressure, Disconnect, Reconnect, QoS, Revocation und
   Shutdown werden pro registriertem Consumer getestet.

**Exit-Gate:** MQTT- und WebSocket-Modulcode greift nicht über globale
Singletons auf Fachprovider zu; unregistrierte Topics/Kanäle sind explizit
unverfügbar.

### Phase 6: Write-Operationen

Writes werden erst nach erfolgreichem Read-only-Rollout freigegeben.

1. Vor Migration muss jeder Write eine kanonische Transaktionsgrenze,
   Idempotenz-/Retry-Regel und CDC-Capture besitzen.
2. HTTP, MCP und gRPC binden dieselbe mutationfähige Operation, aber behalten
   transporteigene Authentifizierung und Fehlerabbildung.
3. Delayed Approval, Timeouts und Cancellation definieren eindeutig: keine
   Mutation, bestätigtes Rollback oder ausdrücklich unbestimmter Commit.
4. Netzwerk-MCP-Entity-/Indexoperationen bleiben bis zu diesem Gate entfernt
   und werden nicht über einen alternativen Pfad aktiviert.
5. Partial Success ist nur zulässig, wenn das äußere Protokoll genaue
   Item-Ergebnisse und eine stabile Persistenzsemantik liefert.

**Exit-Gate:** Keine Write-Route meldet Erfolg vor bestätigter Transaktion;
Cross-tenant, Revocation, Approval Replay, Backendfehler und CDC-Outbox sind
live getestet.

### Phase 7: Entfernung der zentralen Restpfade und Hardening

1. Nicht mehr verwendete Route-Enum-Einträge, Handler-Member,
   `registerDefault*()`-Pfad, Providerkonstruktion im `HttpServer`/`McpServer`
   und tote Registrierungsverträge löschen.
2. Zentralen OpenAPI-Katalog weiterhin aus realen HTTP-Registrierungen
   ableiten; Metadaten bleiben vom Dispatch getrennt.
3. Startup-, Duplicate-, Missing-Provider-, Shutdown- und Partial-Startup-
   Fehler systematisch injizieren.
4. P50/P95/P99, Throughput, Peak Memory, Lock- und Allocationprofil des
   vorherigen und neuen Pfads mit identischer Konfiguration messen.
5. Budget: maximal 5 % Regression bei Median-Throughput, P95, P99 und Peak
   Memory; jede Abweichung muss vor Freigabe isoliert und genehmigt werden.

## Stop-Kriterien

Die aktuelle Implementierung wird gestoppt und kein Übergangspfad gebaut, wenn:

- eine bestehende Transportkapabilität nicht direkt auf eine kanonische
  Domain-Operation abgebildet werden kann;
- die dafür nötige Operation keine eindeutige Ownership, Transaktions- oder
  Fehlersemantik besitzt;
- ein vorhandener externer Consumer die direkte Entfernung blockiert und keine
  major-version-fähige Migration geklärt ist;
- native Plugins keine für Unload/In-Flight-Aufrufe sichere Lebenszeit besitzen;
- exakt gleiche Autorisierung und Cancellation nicht von Transport und
  Domain-Owner getrennt nachgewiesen werden können.

Der Blocker wird dann mit betroffenen Dateien, Call-Sites, Daten-/ABI-Vertrag,
Owner und erforderlicher Governance-Entscheidung dokumentiert.

## Testmatrix

### Registry-/Vertragstests

- Leerstand eines optionalen Moduls.
- Fehlender Pflichtprovider.
- Doppelregistrierung gleichen Namens/Pfads/Services.
- Kollision unterschiedlicher Owner für dasselbe öffentliche Symbol.
- Registrierungsfehler vor Listener-Readiness.
- Schema-/Feature-/Version-Mismatch.
- Shutdown mit registriertem In-Flight-Handler.

### Transporttests

- HTTP/1.1 live plus TLS, soweit das Profil es unterstützt.
- MCP stdio sowie HTTP/SSE/WebSocket entsprechend aktiviertem Build.
- gRPC realer Listener, mTLS und realer Service.
- PostgreSQL realer Socket/JDBC-Pilot.
- MQTT Topic-Publish/Subscribe, QoS, Disconnect und Revocation.
- WebSocket Upgrade, Callback-Lifetime, Backpressure und Shutdown.

### Fachtests

- vorhandene, leere, unzulässige und übergroße Eingaben;
- unbekannte Collection, Tenant-Mismatch und aktuelle Policy-Verweigerung;
- Backend unavailable, corrupt state und Timeout;
- Cancellation vor und während Providerarbeit;
- Ergebnisgrenzen und partielle Publish-Fehler;
- Write-Commit, bestätigtes Rollback und unbestimmte Commit-Ausgänge.

### Kompatibilitätsnachweis

- bestehende URLs, HTTP-Status, JSON-Form und Header;
- bestehende MCP-Toolnamen, Schemas und Fehlerobjekte;
- bestehende gRPC-Protos, Statuscodes und Streamingsemantik;
- aktuelle PostgreSQL-Fehlercodes und OID-Formate;
- Discovery/OpenAPI nur als Metadaten der real registrierten Endpoints.

## Validierungsablauf pro Batch

1. Isolierten Feature-Worktree auf `develop`-Basis verwenden; die aktuellen
   uncommitteten CDC-Änderungen nicht in diesen Batches anfassen.
2. Scope planen:

```powershell
pwsh -NoProfile -File scripts/run-changed-scope.ps1 `
  -BuildDir F:\CopilotSessionBuilds\ThemisDB-server-endpoints `
  -PlanOnly
```

3. Nur die vom Plan gelieferten exakten Buildziele und CTests ausführen:

```powershell
pwsh -NoProfile -File scripts/run-changed-scope.ps1 `
  -BuildDir F:\CopilotSessionBuilds\ThemisDB-server-endpoints
```

4. Bei Transportfeature-Gates zusätzlich die exakten CMake-Targets aus
   `tests/server/CMakeLists.txt`, `tests/api/CMakeLists.txt`,
   `tests/network/CMakeLists.txt` und dem betroffenen Modul bauen.
5. Doxygen- und Dokumentationsmetadaten für jede geänderte öffentliche API
   aktualisieren.
6. Ergebnis mit exaktem Buildtarget, CTest-Namen, Profil, Source-SHA und
   verbleibender Evidenzgrenze dokumentieren.

## Vorgeschlagene Delivery-Batches

1. **Batch R0:** RESP3-Listener + Entity-Read Architekturpilot.
2. **Batch A:** API-Registrierungsverträge + Schema-Read Pilot HTTP/MCP.
3. **Batch B:** Remaining MCP Reads + Entfernen fachlicher
   `McpServer::registerDefault*()`-Implementierungen.
4. **Batch C:** HTTP Read-only Routes mit kohärenter Domain-Owner-Migration.
5. **Batch D:** gRPC-Service-Registrierung und Query-/Vector-Read-Parität.
6. **Batch E:** WebSocket/MQTT-Channel-Registrierung und Broker-Ownership.
7. **Batch F:** Writes nach Transaction/CDC/Security-Gate.
8. **Batch G:** Legacy-Entfernung, Performance- und Release-Hardening.

Kein Batch darf die zentrale Registry als permanente zweite Wahrheit neben dem
modul-eigenen Beitrag beibehalten.

## Dokumentation

Für jeden Batch synchron aktualisieren:

- `src/<module>/ARCHITECTURE.md`;
- `src/<module>/API.md` bzw. `README.md`, falls vorhanden;
- `src/<module>/ROADMAP.md`;
- `src/server/ARCHITECTURE.md`;
- `src/api/ARCHITECTURE.md`;
- `src/server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md`;
- öffentliche Migrations-/API-Dokumentation bei extern sichtbarer Änderung;
- `CHANGELOG.md` bei Produktionsverhaltensänderung.

Das Wiki erhält nur quellengestützte, downstream abgeleitete Aktualisierungen
nach Abschluss des jeweiligen Batches. Die Modulquelle bleibt führend.

## Risiken

- Große bestehende `HttpServer`-Größe erhöht Merge- und Konfliktrisiko; deshalb
  kohärente, kleine Modulbatches.
- Transportspezifische Fehler- und Authsemantik darf nicht durch generische
  Normalisierung verloren gehen.
- Zusätzliche Registry-Lookups und Funktionsaufrufe sind Hot-Path-Risiken und
  müssen vor dem jeweiligen Abschluss gemessen werden.
- MCP besitzt aktuell divergente Provider- und Auditsemantik; Provideridentität
  ist ein Blocker, nicht nur ein Refactoring.
- MQTT und Plugin-Transporte haben zusätzlich Singleton-/Lifetime-Risiken.
- Die bestehende C++-Language-Service-Analyse meldet während der Planerstellung
  weiterhin `Parsing is still underway`; vor C++-Änderungen müssen Call-
  Hierarchien und Referenzen erneut semantisch geprüft werden.
