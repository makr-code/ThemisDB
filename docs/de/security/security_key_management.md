---
Author: "ThemisDB Security Team"
Created: "2025-12-22"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "OpenAI API assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "security"
Canonical_References:
  - "../../../src/security/API.md"
  - "../../../src/security/ARCHITECTURE.md"
  - "../../../src/security/ROADMAP.md"
  - "../../../src/server/http_server.cpp"
  - "../../../src/server/keys_api_handler.cpp"
  - "../../../include/server/route_auth_policy.inc"
  - "../../../include/server/route_version_router.h"
  - "../../../include/security/key_provider.h"
  - "../../../tests/security/test_pki_key_provider.cpp"
  - "../../../tests/security/CMakeLists.txt"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Schlüsselverwaltung (Key Management)

Diese Seite beschreibt den im HTTP-Host belegten Schlüsselverwaltungspfad und
grenzt ihn von Provider-Interfaces und separat vorhandenen Providerklassen ab.
Sie ist eine nachgelagerte Betriebserklärung; maßgeblich sind die
[Security-API](../../../src/security/API.md), die
[Security-Architektur](../../../src/security/ARCHITECTURE.md) und die
[Security-Roadmap](../../../src/security/ROADMAP.md).

## Produktionspfad und Providergrenze

Der HTTP-Host erzeugt einen gemeinsam genutzten `PKIKeyProvider` mit lokalem
RocksDB und einer mit leerer Konfiguration erzeugten
`themis::utils::VCCPKIClient`-Instanz und injiziert denselben Provider in den
`KeysApiHandler`. Für diesen Pfad ist die Schlüsselautorität lokal; die
separat konfigurierte PKI-Clientverbindung für Audit-Signaturen ist nicht der
Schlüsselprovider. Siehe die
[Quellverfolgung](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract).

`KeyProvider` deklariert mehr Operationen als der HTTP-Handler veröffentlicht.
Die Existenz separater Vault- oder HSM-Providerklassen belegt nicht, dass sie
für diesen HTTP-Host auswählbar oder dort produktiv verdrahtet sind. Diese
Seite trifft daher keine Aussage über Produktionsreife oder Deployment-
Konfiguration dieser Provider.

## Aktuelle HTTP-Oberfläche

Der Host-Classifier registriert:

| Methode und Pfad | Handlerfunktion | Policy |
|---|---|---|
| `GET /keys` | Schlüsselmetadaten auflisten | `admin:all` |
| `POST /keys/rotate` | Einen angegebenen Schlüssel rotieren | `admin:all` |

Der Handler stellt keine HTTP-Operation zum Anlegen, Löschen, Abrufen von
Schlüsselmaterial oder für andere Providermethoden bereit. Die Listenantwort
enthält Metadaten wie ID, Version, Status, Erstellungszeit, Algorithmus und
gegebenenfalls Ablaufzeit, aber keinen Eigentümer/Tenant und kein Schlüssel-
material. `/api/keys` ist davon getrennt und dient API-Token-/Account-CRUD,
nicht der Verwaltung von Verschlüsselungsschlüsseln.

Der Handler erhält keine Tenant-Identität und filtert weder Liste noch Rotation
nach Eigentümer. `admin:all` ist die belegte zentrale Policy. Das ist eine
Vertragslücke bzw. Betriebsbedingung für Deployments mit Mandantentrennung,
nicht allein der Nachweis einer ausnutzbaren Schwachstelle. Vor einer
mandantenfähigen Nutzung muss die erforderliche Eigentümer-/Tenant-Policy
explizit festgelegt werden.

### Routing und Statuscodes: ungeklärte Implementierungsgrenzen

Die Quellen zeigen eine Routing-Inkonsistenz: Der Classifier erkennt die
unversionierten `/keys`-Pfade; der Version-Router leitet `/keys` auf
`/v1/keys` um, während der Classifier keine `/v1/keys`-Route registriert.
Das ist ein ungeklärter Route-/Dispatch-Konflikt aus Quellinspektion. Ein
Laufzeittest der Weiterleitung oder finalen Antwort wurde nicht ausgeführt;
die tatsächliche Erreichbarkeit ist damit nicht belegt.

Fehlerantworten des Handlers können JSON-Felder für 404, 503 oder 500 enthalten,
der Host sendet für Handlerantworten jedoch HTTP 200. Ein fehlendes `key_id`
wird vom Host als HTTP 400 behandelt; fehlerhaftes JSON fällt laut Quellpfad
ohne entsprechende Fehlerantwort weiter. Exception-Text kann in der
Handlernachricht erscheinen. Für Schlüsseloperationen ist kein dediziertes
Lifecycle-Auditereignis belegt; vorhanden sind generische Logs/Spans und ein
globaler, nicht schlüsselspezifischer Rate-Limiter.

**Betriebshinweis:** Diese Endpunkte nicht als verifizierte, eigenständige
Schlüsselverwaltungsoberfläche voraussetzen. Vor operativem Einsatz sind
Route/Dispatch und HTTP-Statusverhalten zur Laufzeit zu prüfen; der Zugang
unterliegt derzeit `admin:all`. In mandantenfähigen Deployments ist die
Eigentümer-/Tenant-Policy zusätzlich zu klären. Reverse-Proxy- oder
Netzwerkbegrenzungen ersetzen keine anwendungsseitige Autorisierung.

## Testnachweis und offene Arbeit

Die Provider-Tests sind in der Security-CMake-Registrierung enthalten und
prüfen ausgewählte Lookup- und prozessinterne Rotationspfade. Ein breiter
Live-Server-Integrationstest enthält lediglich eine `/keys`-Prüfung; eine
dedizierte `KeysApiHandler`-HTTP-Suite oder ein Neustartvertrag ist damit nicht
belegt. Ein registrierter Test ist kein Ausführungs- oder Passnachweis. Dieser
Dokumentationstrace hat keine Tests oder Server-Laufzeitprüfung ausgeführt.

Die konkrete Arbeit zu Lifecycle, Revocation, Routing, Tenant-/Owner-Policy,
Statusabbildung, Auditierung und Handler-Tests ist in der
[Security-Roadmap](../../../src/security/ROADMAP.md#in-progress) gebündelt.
Auch die [Key-Rotationsseite](security_key_rotation.md) unterscheidet den
Providermechanismus von nicht belegten HTTP- und Neustartverträgen.
