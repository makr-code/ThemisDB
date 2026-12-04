---
Author: "ThemisDB Security Team"
Created: "2025-12-22"
Last Updated: "2026-12-03"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "themisdb-doc-orchestrator; GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "security"
Canonical_References:
  - "../../../src/security/ARCHITECTURE.md"
  - "../../../src/security/pki_key_provider.cpp"
  - "../../../include/security/pki_key_provider.h"
  - "../../../src/server/http_server.cpp"
  - "../../../src/utils/pki_client.cpp"
  - "../../../include/security/vcc_pki_client.h"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# PKI- und Key-Provider-Architektur

## Geltungsbereich und Status

Diese Seite trennt den lokalen Schlüsselpfad der Feldverschlüsselung vom
separaten HTTP-Signing-Pfad für Audit-Ereignisse. Sie beschreibt den geprüften
Quelltextpfad, nicht einen Laufzeitnachweis für TLS/Transport, Zertifikate,
Remote-PKI oder erfolgreiche Tests.

## Feldverschlüsselung: lokaler Key-Pfad

`HttpServer` konstruiert `PKIKeyProvider` mit Storage, Service-ID
`"themisdb"` und einem `themis::utils::VCCPKIClient`, der mit leerem
`themis::utils::PKIConfig{}` erzeugt wird
([HTTP-Komposition](../../../src/server/http_server.cpp#L1049-L1054)). Der Provider
speichert dieses Client-Objekt in `pki_`; seine Schlüsseloperationen rufen es
nicht auf ([Konstruktor](../../../src/security/pki_key_provider.cpp#L58-L79),
[Provider-Implementierung](../../../src/security/pki_key_provider.cpp#L174)).
Daher ist die Key-Authority dieses Host-Pfads lokal, nicht ein externer
PKI-Dienst, Vault oder HSM.

Der Pfad in `PKIKeyProvider`:

1. Erzeugt zufälliges IKM und speichert dessen Hex-Form in RocksDB unter
   `kek:ikm:{service_id}`.
2. Leitet daraus mit HKDF den KEK für die Service-ID ab.
3. Erzeugt DEKs lokal; speichert sie AES-256-GCM-gewrappt unter
   `dek:encrypted:v{version}` in RocksDB.
4. Leitet Feldschlüssel mit HKDF aus dem aktuellen DEK ab.

Quellreferenzen: [IKM/KEK](../../../src/security/pki_key_provider.cpp#L174),
[DEK load/create](../../../src/security/pki_key_provider.cpp#L231),
[Feldschlüssel](../../../src/security/pki_key_provider.cpp#L363).
Die Zertifikat-/Vault-basierten KEK-Diagramme und APIs älterer Fassungen
beschreiben diesen HTTP-Host-Pfad nicht.

### Aktive DEK-Version und Neustart

`current_dek_version_` wird im Objekt auf 1 initialisiert. Der Konstruktor
lädt oder erzeugt die DEK dieser Version; eine persistierte aktive
Versionsnummer wird beim Neustart nicht wiederhergestellt
([Deklaration](../../../include/security/pki_key_provider.h#L171),
[Initialisierung](../../../src/security/pki_key_provider.cpp#L58)).
Rotation erhöht die In-Memory-Version und legt die neue gewrappte DEK in
RocksDB ab; das macht die aktive Versionsauswahl nicht restart-persistent
([Rotation](../../../src/security/pki_key_provider.cpp#L541)). Deshalb ist
die Aussage „alte und aktuelle Version bleiben nach Neustart verfügbar“ nicht
belegt. Die offene Implementierungs- und Testarbeit steht in der
[Security-Roadmap](../../../src/security/ROADMAP.md#in-progress).

## Audit-Signierung: separat konfigurierter HTTP-Client

Der HTTP-Host baut einen anderen `themis::utils::VCCPKIClient` aus den
Umgebungsvariablen `THEMIS_PKI_ENDPOINT`, `THEMIS_PKI_CERT`,
`THEMIS_PKI_KEY`, `THEMIS_PKI_KEY_PASSPHRASE` und `THEMIS_PKI_SIG_ALG`.
Diese Instanz wird an `AuditLogger` und `AuditApiHandler` übergeben, nicht an
`PKIKeyProvider` ([Audit-Komposition](../../../src/server/http_server.cpp#L1151)).
Variablennamen werden hier dokumentiert; es werden keine Werte oder Secrets
ausgegeben.

Der Signing-Quellpfad sendet an `{endpoint}/sign` und setzt ein festes
fünfsekündiges Timeout. Bei erfolgreichem CURL-Aufruf wird die JSON-Antwort
auf `signature_b64` geprüft, nicht zuvor der HTTP-Status. Bei CURL-Fehlern
fällt der Code auf lokale RSA-Signierung zurück, wenn ein lokaler privater
Schlüssel verfügbar ist
([Remote- und Fallback-Pfad](../../../src/utils/pki_client.cpp#L669)).
Dies sind Quelltextbeobachtungen; ein Laufzeit-TLS-/Transporttest wurde nicht
durchgeführt.

## Zwei unterschiedliche Client-Typen

- `themis::utils::VCCPKIClient` aus `include/utils/pki_client.h` wird im
  beschriebenen HTTP-Pfad für Audit-Signierung konfiguriert.
- `themis::VCCPKIClient` aus
  [`include/security/vcc_pki_client.h`](../../../include/security/vcc_pki_client.h#L103)
  ist ein separater Zertifikatsdienst-Client. Sein Konstruktor und seine
  TLS-Konfiguration enthalten HTTPS/mTLS/CA-Verifikationsoptionen; diese
  Klasse wird nicht an `PKIKeyProvider` übergeben.

Der gemeinsame Klassenname bedeutet keine gemeinsame Implementierung oder
automatische Integration.

## Test- und Evidenzgrenze

`tests/security/test_pki_key_provider.cpp` enthält einen fokussierten Test für
Key-Lookup und Rotation im selben Provider-Prozess
([Testquelle](../../../tests/security/test_pki_key_provider.cpp)). Die
Security-CMake-Konfiguration sammelt `test_*.cpp` und führt diese Quellen
durch den fokussierten Testregistrierungspfad
([CMake](../../../tests/security/CMakeLists.txt#L3)). Die geprüfte Testquelle
belegt keinen Neustart-/Versionswiederherstellungsfall. Für diese Trace-Arbeit
wurde kein Laufzeittest ausgeführt; ein Build oder eine Registrierung wäre
kein Ausführungs-/Passnachweis.

## Kanonische Referenzen

- [Security-Modularchitektur](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract)
- [Security-Roadmap](../../../src/security/ROADMAP.md#in-progress)
- [HTTP-Server-Komposition](../../../src/server/http_server.cpp)
- [Audit-Signing-Implementierung](../../../src/utils/pki_client.cpp)
