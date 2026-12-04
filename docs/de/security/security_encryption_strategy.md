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
  - "../../../src/server/http_server.cpp"
  - "../../../src/utils/pki_client.cpp"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Verschlüsselungsstrategie für ThemisDB

**Stand:** 6. April 2026  
**Version:** 1.0.0  
**Kategorie:** Security


## 📑 Inhaltsverzeichnis

- [📋 Executive Summary](#executive-summary)
- [🏗️ Architektur-Übersicht](#1-architektur-übersicht)
- [🔑 Lokaler Key-Pfad und Audit-Signing](#2-lokaler-key-pfad-und-separates-audit-signing)
- [👤 User-Context](#3-user-context-integration-vcc-user)
- [💾 Datenmodell-Verschlüsselung](#4-datenmodell-spezifische-verschlüsselung)
- [Implementierungsplan](#5-implementierungsplan)
- [Konfiguration](#6-konfiguration)
- [Security Best-Practices](#7-security-best-practices)
- [Zusammenfassung](#8-zusammenfassung)


## Executive Summary

**Ziel:** Strategie und Quellverhalten zur Verschlüsselung sensibler Daten in
ThemisDB. Der hier geprüfte HTTP-Key-Pfad ist lokal (RocksDB/OpenSSL/HKDF);
eine VCC-PKI-Key-Authority ist dafür nicht belegt.

**Kernprinzipien:**
- 🔓 **Metadaten sichtbar**: Indexstrukturen, PKs, Timestamps, Kategorien bleiben unverschlüsselt für Query-Performance
- 🔐 **Verschlüsselungsziele**: Graph-Properties, Relational-Fields, Content-Blobs und Vector-Metadaten sind mögliche Schutzbereiche; tatsächliche persistierte Kopien und Abdeckung sind pfadabhängig und nicht pauschal vollständig.
- 🔑 **Lokaler Key-Pfad im HTTP-Host**: `PKIKeyProvider` persistiert IKM und gewrappte DEKs in RocksDB; ein externer PKI/Vault/HSM-Key-Authority-Pfad ist dort nicht verdrahtet
- 👤 **User-Context**: Per-User-Verschlüsselung via VCC-User-System (JWT-Propagation)
- 🚫 **Zero-Knowledge**: Ohne korrekten Schlüssel keine Datenrekonstruktion möglich

> **Quellenabgleich (2026-12-03):** Die obigen Aussagen zu Datenabdeckung,
> User-Kontext und Zero-Knowledge sind Strategie-/Scope-Aussagen, keine
> pauschale Produktionsgarantie. Benchmark- und Testangaben weiter unten sind
> historische Inventare, keine in diesem Quellenabgleich ausgeführten Tests.
> Im HTTP-Host wird `PKIKeyProvider` mit
> leerem `PKIConfig` und einem `themis::utils::VCCPKIClient` konstruiert; der
> Provider speichert den Client, ruft ihn aber für Schlüsseloperationen nicht
> auf. Der separate HTTP-signing-Client dient `AuditLogger`, nicht als
> Key-Authority. Siehe die source-first
> [Security-Architektur](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract).

---

## 1. Architektur-Übersicht

### 1.1 Threat Model

**Was wird geschützt:**
- Graph: Edge-Properties (z.B. `weight`, `metadata`, benutzerdefinierte Felder)
- Relational: Sensitive Spalten (z.B. `email`, `phone`, `address`, Custom-Fields)
- Content: Binärblobs (PDF, DOCX, Bilder mit EXIF, Audio mit Metadaten)
- Vector: Embeddings (768-dim float32, rekonstruierbar → Originaldokument)

**Was NICHT verschlüsselt wird (Performance/Query):**
- Primary Keys, Foreign Keys
- Index-Keys (SecondaryIndex, CompositeIndex)
- Timestamps (`created_at`, `modified_at`)
- Kategorien, Tags, MIME-Types
- Vector-Dimensionen (für Index-Initialisierung)
- Graph-Topologie (Knoten-IDs, Kanten-Richtung, Label)

**Angriffszenarien:**
1. ❌ Disk-Theft: Festplatte gestohlen → verschlüsselte Daten unlesbar
2. ❌ Backup-Leak: Backup-Datei im Netz → ohne Schlüssel nutzlos
3. ❌ Insider-Threat: DB-Admin ohne User-Key kann Daten nicht lesen
4. ❌ Memory-Dump: Angreifer kann nur kurzlebige In-Memory-Schlüssel extrahieren

---

## 2. Lokaler Key-Pfad und separates Audit-Signing

### 2.1 Tatsächlicher Key-Pfad des HTTP-Hosts

`HttpServer` konstruiert `PKIKeyProvider` mit RocksDB, Service-ID
`"themisdb"` und `std::make_shared<themis::utils::VCCPKIClient>(
themis::utils::PKIConfig{})`. Diese Konfiguration ist leer. Der Provider
speichert den Client nur in `pki_`; seine Schlüsseloperationen rufen ihn nicht
auf. Für diesen Host-Pfad ist die Key-Authority lokal:

1. Zufälliges IKM wird unter `kek:ikm:{service_id}` in RocksDB gespeichert.
2. Der KEK wird mit HKDF aus diesem IKM und der Service-ID abgeleitet.
3. Zufällige DEKs werden mit AES-256-GCM gewrappt und als
   `dek:encrypted:v{version}` in RocksDB gespeichert.
4. Feldschlüssel werden per HKDF aus dem aktuellen DEK abgeleitet.

Diese Ableitung bezieht den Schlüssel nicht aus einem Zertifikat, Vault oder
HSM. Quellen: [`HttpServer`](../../../src/server/http_server.cpp#L1049),
[`PKIKeyProvider`](../../../src/security/pki_key_provider.cpp#L58),
[IKM/KEK](../../../src/security/pki_key_provider.cpp#L174),
[DEK](../../../src/security/pki_key_provider.cpp#L231) und
[Feldschlüssel](../../../src/security/pki_key_provider.cpp#L363).

### 2.2 Separater Remote-Signing-Pfad für Audit

Der HTTP-Host konfiguriert separat `themis::utils::VCCPKIClient` aus
`THEMIS_PKI_ENDPOINT`, `THEMIS_PKI_CERT`, `THEMIS_PKI_KEY`,
`THEMIS_PKI_KEY_PASSPHRASE` und `THEMIS_PKI_SIG_ALG` und übergibt ihn an
`AuditLogger` und `AuditApiHandler`; er wird nicht an `PKIKeyProvider`
übergeben ([Setup](../../../src/server/http_server.cpp#L1151)). Der
`/sign`-Aufruf hängt `/sign` an den Endpoint, verwendet ein festes Timeout von
fünf Sekunden und wertet die Signatur-JSON aus, ohne zuvor den HTTP-Status zu
prüfen. Bei CURL-Fehlern fällt der Quellpfad auf lokale RSA-Signierung zurück,
wenn ein lokaler Schlüssel verfügbar ist
([Signierpfad](../../../src/utils/pki_client.cpp#L669)).

`themis::utils::VCCPKIClient` (`include/utils/pki_client.h`) und
`themis::VCCPKIClient` (`include/security/vcc_pki_client.h`) sind getrennte
Typen. Der zweite ist ein Zertifikatsdienst-Client mit HTTPS/mTLS/CA-
Verifikations-Konstruktionsoptionen; er ist nicht an `PKIKeyProvider`
angeschlossen. Diese Aussagen stammen aus Quelltextsichtung; ein Laufzeit-
TLS-/Transporttest wurde nicht durchgeführt.

#### 2.3 Group-DEKs (Mehrparteienzugriff)
- Pro Gruppe (`hr_team`, `finance_dept`, …) existiert ein eigener 256-bit DEK.
- Speicherung: AES-256-GCM unter KEK, Key `key:group:{group}:v{n}` → Binär `nonce||ciphertext||tag` (oder JSON `{iv,ciphertext,tag}`).
- Metadaten: `key:group:{group}:meta` → `"{current_version}|{timestamp}|{optional_status}"`.
- Rotation: `rotateGroupDEK(group)` erzeugt neue Version und aktualisiert Metadaten; alte Version kann für Lesepfad (optional) bereitgehalten werden (aktuell: sofortige Ungültigkeit).
- Vorteile:
  - Mehrere User können identische Datensätze entschlüsseln, ohne personenbezogene Schlüssel zu teilen.
  - Beim Austritt eines Nutzers genügt die Group-DEK-Rotation (Re-Encryption der Daten nötig; lazy Migration möglich).
  - Reduziert Speicher-Footprint gegenüber rein per-user Schlüsselmaterial.
## 3. User-Context-Integration (VCC-User)

### 3.1 VCC-User System (`c:\vcc\user`)

**Identity Propagation:**
- **Keycloak**: OIDC Identity Provider mit AD-Föderation
- **JWT-Token**: Durchgängige Propagation durch alle Services
- **Zero-Trust**: Jeder Service validiert JWT unabhängig

**JWT-Claims für ThemisDB:**
```json
{
  "sub": "user123",
  "email": "alice@vcc.local",
  "groups": ["data_scientists", "hr_team"],
  "roles": ["data_reader", "pii_access"],
  "iss": "https://keycloak.vcc.local/realms/vcc",
  "exp": 1730000000
}
```

### 3.2 Access-Control-basierte Verschlüsselung

**Idee:** Verschiedene User-Gruppen haben verschiedene Verschlüsselungskontext → Multi-User-Encryption

**Beispiel:**
```cpp
// In ThemisDB HTTP-Handler
std::string jwt_token = request.get_header("Authorization");
auto claims = jwt_validator_.parse_and_validate(jwt_token);
std::string user_id = claims["sub"];
std::vector<std::string> groups = claims["groups"];

// Ableitung eines gruppenspezifischen Schlüssels
std::string encryption_context = user_id; // oder group[0] für Gruppenschlüssel
auto field_key = key_provider_->deriveUserKey(dek_, encryption_context, field_name);

// Verschlüsseln mit User-Context
EncryptedBlob blob = field_encryption_->encrypt(sensitive_data, field_key);
```

**Vorteil:**
- 👤 **User-Isolation**: User A kann Daten von User B nicht entschlüsseln
- 👥 **Gruppenschlüssel**: HR-Gruppe verschlüsselt mit `group=hr_team` → alle HR-Mitglieder können lesen
- 🔄 **Key-Rotation**: Bei User-Austritt → Keys ungültig ohne Daten-Re-Encryption

---

## 4. Datenmodell-spezifische Verschlüsselung

### 4.1 Graph (Property Graph)

**Was verschlüsseln:**
```cpp
// BaseEntity für Graph-Edge
{
  "pk": "graph:edge:alice->bob",           // PLAIN (Index)
  "from": "alice",                          // PLAIN (Topologie)
  "to": "bob",                              // PLAIN (Topologie)
  "label": "KNOWS",                         // PLAIN (Query)
  "created_at": 1730000000,                 // PLAIN (Index)
  "weight": 0.95,                           // 🔐 ENCRYPTED
  "metadata": {                             // 🔐 ENCRYPTED (ganzes Objekt)
    "since": "2020-01-01",
    "context": "university"
  }
}
```

**Implementierung:**
```cpp
// In GraphIndexManager::addEdge()
BaseEntity::FieldMap fields;
fields["pk"] = edge.getPrimaryKey();
fields["from"] = edge.getFieldAsString("from");
fields["to"] = edge.getFieldAsString("to");
fields["label"] = edge.getFieldAsString("label");
fields["created_at"] = edge.getFieldAsInt("created_at");

// Sensitive Felder verschlüsseln
if (auto weight = edge.getField("weight")) {
    std::string user_key = deriveUserKey(jwt_context, "edge.weight");
    auto encrypted = field_enc_->encrypt(serializeValue(*weight), user_key);
    fields["weight_encrypted"] = encrypted.toBase64();
}
if (auto meta = edge.getField("metadata")) {
    std::string user_key = deriveUserKey(jwt_context, "edge.metadata");
    auto encrypted = field_enc_->encrypt(serializeValue(*meta), user_key);
    fields["metadata_encrypted"] = encrypted.toBase64();
}

BaseEntity encrypted_edge = BaseEntity::fromFields(pk, fields);
storage_->put(key, encrypted_edge.serialize());
```

**Aktuelle Implementierung (Schema-driven):**
Graph-Edges werden als `BaseEntity` gespeichert und nutzen die generische Schema-basierte Verschlüsselung:

```json
{
  "collections": {
    "edges": {
      "encryption": {
        "enabled": true,
        "fields": ["weight", "metadata", "properties"],
        "context_type": "user"  // oder "group" für Team-Graphen
      }
    }
  }
}
```

**Ablauf:**
1. Edge erstellen via `POST /entities` mit `table=edges` und Body `{id, _from, _to, weight, metadata}`
2. `handlePutEntity` lädt Schema → verschlüsselt `weight` und `metadata`
3. `GraphIndexManager::addEdge` speichert verschlüsselte Entity
4. Graph-Traversal (`/graph/traverse`) gibt verschlüsselte Daten zurück
5. Client setzt `?decrypt=true` für Entschlüsselung im Response

**Vorteile:**
- ✅ Keine Code-Duplikation (nutzt existierende Schema-Encryption)
- ✅ Konsistente Verschlüsselung über alle Datenmodelle
- ✅ JWT-Context automatisch propagiert

**Einschränkungen:**
- ⚠️ Graph-Traversal gibt verschlüsselte Edge-Properties zurück (Client muss nachträglich entschlüsseln)
- ⚠️ Gewichtete Algorithmen (Dijkstra) können nicht auf verschlüsselten Weights operieren

### 4.2 Relational (BaseEntity Fields)

**Schema-basierte Verschlüsselung:**
```json
{
  "schema": {
    "users": {
      "fields": {
        "id": { "type": "string", "encrypted": false, "indexed": true },
        "email": { "type": "string", "encrypted": true, "indexed": false },
        "name": { "type": "string", "encrypted": false, "indexed": true },
        "ssn": { "type": "string", "encrypted": true, "indexed": false },
        "salary": { "type": "int64", "encrypted": true, "indexed": false }
      }
    }
  }
}
```

**Automatische Verschlüsselung (erweiterte Version mit Kontextwahl und strukturierten Metafeldern):**
```cpp
// In QueryEngine beim INSERT
auto schema = loadSchema("users");
for (const auto& [field, config] : schema.fields) {
    if (config.encrypted) {
        auto value = entity.getField(field);
    std::vector<uint8_t> field_key;
    if (config.context_type == "user") {
      field_key = hkdf(DEK, jwt.sub, "field:" + field);    // per User
    } else {
      auto group = pick_group(jwt.claims, config.allowed_groups);
      auto gdek  = getGroupDEK(group);
      field_key  = hkdf(gdek, "", "field:" + field);      // per Gruppe
      entity.setField(field + "_group", group);             // Kontext speichern
    }
    auto enc = field_enc_->encryptWithKey(serializeValue(*value),
                        "field:" + field,
                        /*version*/1,
                        field_key);
    // Speicherung als strukturierter JSON-Blob
    entity.setField(field + "_encrypted", enc.toJson().dump()); // {iv,ciphertext,tag,key_id,key_version}
    entity.setField(field + "_enc", true);                      // bool Marker
    entity.setField(field, std::monostate{});                    // Klartext entfernen
    }
}
```

### 4.3 Content (Binärblobs)

**Chunk-Level-Verschlüsselung:**
```cpp
// In ContentManager::importContent()
if (config.encrypt_blobs && blob.has_value()) {
    std::string user_key = deriveUserKey(jwt, "content.blob:" + meta.id);
    auto encrypted = field_enc_->encrypt(*blob, user_key);
    
    // Meta-Flag setzen
    meta.encrypted = true;
    meta.encryption_type = "aes-256-gcm";
    meta.encryption_context = jwt_claims["sub"]; // oder group
    
    storage_->put("content_blob:" + meta.id, encrypted.toBase64());
}

// In ContentManager::getContentBlob()
if (meta.encrypted) {
    // User-Context validieren
    if (jwt_claims["sub"] != meta.encryption_context && 
        !hasGroupAccess(jwt_claims, meta.encryption_context)) {
        throw UnauthorizedException("No access to encrypted content");
    }
    
    auto user_key = deriveUserKey(jwt, "content.blob:" + meta.id);
    auto decrypted = field_enc_->decrypt(encrypted_blob, user_key);
    return decrypted;
}
```

### 4.4 Vector (Embeddings)

**Trade-off: Verschlüsselung vs. Nearest-Neighbor-Search**

**Problem:**
- ANN-Search (HNSW) benötigt float32-Vektoren im Klartext
- Verschlüsselte Vektoren → keine Distanz-Berechnung möglich

**Lösungen:**

#### Option A: Keine Vektor-Verschlüsselung (Default)
```cpp
// Vektoren bleiben unverschlüsselt für ANN
// Zugriff nur über authorizierte API-Calls
// Audit-Logging aller Vector-Queries
```

**Vorteil:** ✅ Volle ANN-Performance  
**Nachteil:** ⚠️ Vektoren at-rest rekonstruierbar

#### Option B: Encrypt-then-Search (Metadata-only)
```cpp
// Nur Vektor-Metadaten verschlüsseln
BaseEntity vector_entity;
vector_entity.setField("pk", pk);                    // PLAIN
vector_entity.setField("embedding", embedding);      // PLAIN (für HNSW)
vector_entity.setField("source_text_encrypted", enc_text);  // 🔐 ENCRYPTED
vector_entity.setField("metadata_encrypted", enc_meta);     // 🔐 ENCRYPTED
```

**Vorteil:** ✅ ANN funktioniert, Quelltext geschützt  
**Nachteil:** ⚠️ Embedding selbst im Klartext

#### Option C: Homomorphic Encryption (Future)
```cpp
// Fully Homomorphic Encryption (FHE) für Distanz-Berechnung
// Aktuell nicht produktionsreif (100-1000x Slowdown)
```

**Empfehlung:** Start mit **Option B** (Metadata-Verschlüsselung), später **Option C** evaluieren

---

## 5. Implementierungsplan

### 5.1 Phase 1: lokaler PKIKeyProvider und separater Audit-Signing-Client

`PKIKeyProvider` wird im HTTP-Host mit RocksDB und einem
`themis::utils::VCCPKIClient` aus leerem `PKIConfig` konstruiert. Er speichert
den Client, verwendet ihn aber nicht für Key-Operationen: IKM und DEKs werden
lokal verwaltet. Der HTTP-Host konfiguriert separat einen
`themis::utils::VCCPKIClient` mit `THEMIS_PKI_ENDPOINT`, `THEMIS_PKI_CERT`,
`THEMIS_PKI_KEY`, `THEMIS_PKI_KEY_PASSPHRASE` und `THEMIS_PKI_SIG_ALG` und
übergibt ihn an `AuditLogger`, nicht an den Key-Provider.

Die separaten Typen `themis::utils::VCCPKIClient` und
`themis::VCCPKIClient` (Zertifikatsdienst-Client) sind nicht austauschbar.
Die dokumentierten HTTPS/mTLS/CA-Konstruktionsoptionen des zweiten Typs
belegen keine Integration mit `PKIKeyProvider`. Details und Quellen stehen in
der [PKI-Architekturseite](security_pki_architecture.md) und der kanonischen
[Security-Modularchitektur](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract).

### 5.2 Phase 2: User-Context (Week 2)

**Tasks:**
1. 🟡 JWT-Validator (PARTIAL):
   ```cpp
   class JWTValidator {
   public:
     JWTClaims parseAndValidate(const std::string& token);   // Header/Payload-Parsing, exp-Check
   private:
     std::string jwks_url_;  // Keycloak JWKS-Endpoint
     // TODO: RS256 Signaturprüfung via JWKS (kid), iss/aud/nbf/iat, Clock-Skew
   };
   ```

2. ❌ User-Key-Derivation:
   ```cpp
   std::vector<uint8_t> deriveUserKey(
       const std::vector<uint8_t>& dek,
       const std::string& user_id,
       const std::string& field_name
   ) {
       return HKDF(dek, user_id, "field:" + field_name);
   }
   ```

### 5.3 Phase 3: Storage-Layer-Integration (Week 3)

**Tasks:**
1. ❌ GraphIndexManager: Verschlüssele `weight`, `metadata`
2. 🟡 ContentManager: PARTIAL (Flags/Wrapper vorhanden, End-to-End aktivieren)
3. ❌ VectorIndexManager: Verschlüssele Vektor-Metadaten (Option B)
4. ❌ QueryEngine: Schema-basierte Auto-Verschlüsselung

### 5.4 Phase 4: Testing & Audit (Week 4)

**Tests:**
- Unit-Tests: Encrypt/Decrypt-Roundtrip für alle Datentypen
- Integration: Multi-User-Szenarien (User A kann Daten von User B nicht lesen)
- Performance: Overhead-Messung (Encrypt: ~0.5ms/KB, Decrypt: ~0.5ms/KB)
- Security: Pen-Test mit gestohlenem Backup ohne Keys

---

## 6. Konfiguration

### 6.1 DB-Config (`config:encryption` in RocksDB)

```json
{
  "enabled": true,
  "algorithm": "aes-256-gcm",
  "key_provider": "pki",
  "pki": {
    "server_url": "https://localhost:8443/api/v1",
    "service_id": "themis-db",
    "cert_path": "/etc/themis/certs/themis-db.pem",
    "key_path": "/etc/themis/certs/themis-db-key.pem"
  },
  "user_context": {
    "enabled": true,
    "jwt_issuer": "https://keycloak.vcc.local/realms/vcc",
    "jwks_url": "https://keycloak.vcc.local/realms/vcc/protocol/openid-connect/certs"
  },
  "encrypt_fields": {
    "graph_edge_properties": true,
    "content_blobs": true,
    "vector_metadata": true,
    "relational_sensitive": true
  }
}
```

### 6.2 Schema-Definition (per Collection/Object)

```json
{
  "collections": {
    "users": {
      "encryption": {
        "enabled": true,
        "fields": ["email", "phone", "ssn", "address"],
        "context_type": "user"  // per-user oder "group"; falls "group" wird _group gespeichert
      }
    },
    "documents": {
      "encryption": {
        "enabled": true,
        "fields": ["content_blob"],
        "context_type": "group",
        "allowed_groups": ["legal_team", "executives"]
      }
    }
  }
}
```

### 6.3 Storage-Felder (Konventionen)
Für ein verschlüsseltes Feld `email` entstehen:
| Feld | Typ | Bedeutung |
|------|-----|-----------|
| `email_enc` | bool | Flag: Feld verschlüsselt |
| `email_encrypted` | string(JSON) | `{iv,ciphertext,tag,key_id,key_version}` |
| `email_group` | string(optional) | Gruppenname bei Kontext `group` |

Klartextfeld wird entfernt oder als `null` gesetzt. Query-Pfade prüfen das `_enc` Flag und entschlüsseln mittels passendem Schlüssel.

### 6.4 Key-Storage in RocksDB
| Schlüssel | Inhalt |
|-----------|--------|
| `kek:ikm:{service_id}` | 64 hex chars (32 Byte IKM) |
| `dek:encrypted:v{n}` | JSON `{iv,ciphertext,tag,...}` oder Binär `nonce||ct||tag` |
| `key:group:{group}:v{n}` | Binär `nonce||ct||tag` (Group-DEK verschlüsselt mit KEK) |
| `key:group:{group}:meta` | String: `{current_version}|{timestamp}[|status]` |

---

## 7. Security Best-Practices

### 7.1 Key-Management

Die folgende Implementierungsaussage gilt für den geprüften HTTP-Host: KEK
aus lokal persistentem IKM, lokal erzeugte DEKs AES-256-GCM-gewrappt in
RocksDB, Feldschlüssel per HKDF. Zertifikatserneuerung ist in diesem Pfad
keine KEK-Rotation. Eine aktive DEK-Version nach Neustart wird nicht
wiederhergestellt; Rotationstermine und Retention müssen als Betriebsrichtlinie
separat festgelegt werden.

❌ **DON'T:**
- Keys im Klartext in Config-Dateien
- Hardcoded Keys im Source-Code
- DEK unverschlüsselt in Environment Variables

### 7.2 Audit-Logging

Der hier geprüfte HTTP-Quellpfad konfiguriert einen separaten
`themis::utils::VCCPKIClient` für `AuditLogger` und `AuditApiHandler`.
Diese Beobachtung bestätigt keine tägliche LEK-Rotation, die unten früher
beschriebene Zertifikat-KEK-Ableitung oder ein vollständiges
Encrypt-then-Sign-Protokoll. Siehe die
[PKI-Architekturseite](security_pki_architecture.md#audit-signierung-separat-konfigurierter-http-client).

### 7.3 Zero-Knowledge-Compliance

„Zero Knowledge“ ist hier kein durch diesen Quellenabgleich verifiziertes
Deployment- oder Backup-Versprechen. Eine überprüfbare Aussage benötigt
vollständige Persistenzabdeckung, Schlüssel-/Restore-Vertrag und ausgeführte
Backup-/Restore-Tests; diese wurden hier nicht durchgeführt.

---

## 8. Zusammenfassung

| Feature | Status | Technologie | Nutzen |
|---------|--------|-------------|--------|
| **PKIKeyProvider-Key-Authority im HTTP-Host** | ✅ Quellpfad lokal | RocksDB + OpenSSL/HKDF | Persistiertes IKM, lokal gewrappte DEKs; kein Remote-PKI/Vault/HSM-Key-Source |
| **Audit-Signing-Client** | ⚠️ Separater Pfad | utils `VCCPKIClient` | Remote-Signing-Konfiguration wird an `AuditLogger`, nicht an `PKIKeyProvider`, übergeben |
| **User-/Group-Context** | Nicht durch diesen Trace belegt | VCC-User/JWT | Keine Aussage über Remote-Key-Authority oder vollständige Verschlüsselungsabdeckung |
| **JWT Claims Extraction** | ✅ Implementiert | AuthResult.groups, extractAuthContext() | User-ID + Groups aus Token für HKDF-Kontext |
| **Schema-Management-API** | ✅ Implementiert | GET/PUT /config/encryption-schema | REST API für Schema-CRUD mit Validierung |
| **Schema-based Auto-Enc (Write)** | ✅ Implementiert | Config-driven (handlePutEntity) | Alle BaseEntity::Value-Typen unterstützt |
| **Schema-based Auto-Dec (Read)** | ✅ Implementiert | Config-driven (handleGetEntity+handleQuery) | ?decrypt=true / body.decrypt für transparente Entschlüsselung |
| **Complex Type Support** | ✅ Implementiert | vector<float>, vector<uint8_t>, nested JSON | JSON-Serialisierung + Heuristik-Deserialisierung |
| **Graph-Encryption** | ✅ Implementiert | Schema-driven via handlePutEntity | Edge-Properties über normale Entity-Encryption (collections.edges config) |
| **QueryEngine Integration** | ✅ Implementiert | HTTP-Layer Decryption | Entschlüsselung nach Index-Scan im HTTP-Handler (handleGetEntity/handleQuery) |
| **Content-Encryption** | Pfadabhängig/optional | AES-256-GCM + HKDF | Blob-Pfad ist optional; keine vollständige Abdeckung aller Content-Kopien belegt |
| **Vector-Metadata-Enc** | ✅ Implementiert | Schema-driven batch_insert | Metadata-Felder (excl. Embedding) verschlüsselt, native BaseEntity |
| **Lazy Re-Encryption** | Nicht als erfolgreicher Ablauf belegt | Versionsvergleich im Content-Pfad | Standard-abgeleiteter `content_blob`-Key meldet Version 1; Rotationserkennung/Upgrade nicht belegt |
| **Key Rotation** | 🟡 DESIGN | Lazy Re-Encryption (Write-Back on Read) | Dokumentiert in key_rotation_strategy.md, full impl pending |
| **Performance Benchmarks** | Ausführung nicht belegt | `bench_encryption.cpp` (historische Referenz) | Resultate wurden in diesem Quellenabgleich nicht verifiziert |
| **E2E Integration Tests** | Ausführung nicht belegt | `test_encryption_e2e.cpp` (historische Referenz) | Keine Laufzeitausführung oder Pass-Rate durch diesen Trace behauptet |

**Implementierungsdetails Schema-based Encryption:**
- **Schreibpfad (`handlePutEntity`)**: 
  - Liest `config:encryption_schema` aus RocksDB
  - Extrahiert `user_id` und `groups` aus JWT via `extractAuthContext(req)`
  - Serialisiert alle BaseEntity::Value-Typen:
    - **Primitive**: `string`, `int64_t`, `double`, `bool` → UTF-8 String
    - **vector<float>**: JSON-Array `[0.1, 0.2, ...]`
    - **vector<uint8_t>**: Direkt als Binär-Bytes
    - **monostate**: Übersprungen (null-Wert)
  - Leitet Feldschlüssel per HKDF ab (User-Kontext: `HKDF(DEK, user_id, "field:<name>")`, Group-Kontext: `HKDF(Group-DEK, "", "field:<name>")`)
  - Verschlüsselt Felder → `{<field>_encrypted: JSON, <field>_enc: true, [<field>_group: "group_name"]}`
  - Entfernt Plaintext vor SecondaryIndex-Persistenz
- **Lesepfad (`handleGetEntity`, `handleQuery`)**: 
  - Optional via Query-Parameter `?decrypt=true` oder Body `{decrypt: true}`
  - Extrahiert `user_id` aus JWT für Schlüsselableitung (Fallback: `"anonymous"`)
  - Identische HKDF-Ableitung wie Schreibpfad
  - Deserialisiert basierend auf Heuristik:
    - Startet mit `[` oder `{` → JSON-Parse (vector/nested object)
    - Sonst → String (primitive Typen)
  - Rekonstruiert Plaintext für Client-Response
- **JWT Claims Integration**: `AuthResult` erweitert um `groups` Feld, `extractAuthContext()` nutzt `auth_->validateToken()` für Claims-Extraktion
- **Fehlerbehandlung**: WARN-Log bei Decrypt-Fehler, Request läuft weiter

**QueryEngine Integration (Aktueller Stand):**
- **Implementierung**: HTTP-Layer Decryption (Post-Processing nach Index-Scan)
- **Ablauf**:
  1. QueryEngine führt Query auf verschlüsselten Daten aus (`_encrypted` Felder bleiben im Result)
  2. HTTP-Handler (`handleQuery`) prüft `decrypt` Flag
  3. Falls `true`: Schema laden, pro Entity verschlüsselte Felder identifizieren und entschlüsseln
  4. Entschlüsselte Plaintext-Felder im Response zurückgeben
- **Einschränkungen**:
  - ❌ Filter auf verschlüsselten Feldern nicht möglich (Index kennt nur Ciphertext)
  - ❌ Sortierung nach verschlüsselten Feldern nicht unterstützt
  - ❌ Aggregation über verschlüsselte Felder limitiert
- **Vorteile**:
  - ✅ Keine Änderung an QueryEngine/Index-Strukturen erforderlich
  - ✅ Performance: Entschlüsselung nur für Result-Set (nicht alle gescannten Rows)
  - ✅ Einfache JWT-Context-Propagation (nur HTTP-Layer benötigt Token)
- **Zukünftige Verbesserungen (Roadmap)**:
  - Push-Down Decryption in QueryEngine für Filter-Support
  - Searchable Encryption (Order-Preserving Encryption) für Range-Queries
  - Field-Level Access Control im QueryEngine (ACL pro Feld)

**Performance Benchmarks (bench_encryption.cpp):**
Implementiert in `c:\VCC\themis\benchmarks\bench_encryption.cpp` mit Google Benchmark Framework:

1. **BM_HKDF_Derive_FieldKey**: Misst reine HKDF-Ableitung (Baseline für alle Feldschlüssel)
2. **BM_SchemaEncrypt_SingleField**: Full Stack Encrypt (HKDF + AES-GCM) für 64/256/1024 Byte Felder
3. **BM_SchemaDecrypt_SingleField**: Full Stack Decrypt mit identischen Größen
4. **BM_SchemaEncrypt_MultiField_Entity**: Realistische 4-Feld-Entität (email, phone, ssn, address)
5. **BM_VectorFloat_Encryption**: 768-dim BERT-Embedding (3072 Bytes Float Array)

**Performance-Ziele:**
- HKDF-Ableitung: <50 µs
- Einzelfeld-Verschlüsselung (256 Bytes): <500 µs  
- Multi-Field Entity (4 Felder): <2 ms
- Target: <1 ms pro Feld, <10% Throughput-Degradation

**E2E Integration Tests (test_encryption_e2e.cpp):**
Umfassende Testsuite mit 10 Szenarien:

1. **UserIsolation**: User A kann User B's Daten nicht entschlüsseln (HKDF mit user_id Salt)
2. **GroupSharing**: HR-Team teilt verschlüsselte Gehaltsdaten (gemeinsame Group-DEK)
3. **GroupDEKRotation**: User verliert Zugriff nach Group-Exit (v2 Key)
4. **SchemaEncryption_MultiField**: 3-Feld-Entität mit email/phone/ssn
5. **ComplexType_VectorFloat**: 768-dim Embedding Encryption/Decryption
6. **ComplexType_NestedJSON**: Verschachteltes JSON-Objekt (Metadaten)
7. **KeyRotation_VersionTracking**: DEK v1/v2 parallel nutzbar
8. **Performance_BulkEncryption**: 1000 Entitäten in <1s (Target: >1000 ops/sec)
9. **CrossField_Consistency**: Gleicher User, verschiedene Felder → verschiedene Keys
10. **EdgeCase_EmptyString**: Empty String Verschlüsselung/Entschlüsselung

**Test-Infrastruktur:**
- Google Test Framework (gtest)
- Helper-Funktionen: `encryptFieldForUser()`, `decryptFieldForUser()`, `encryptFieldForGroup()`
- Realistische Test-Daten: E-Mails, Telefonnummern, SSNs, BERT-Embeddings
- Performance-Assertions: >1000 ops/sec für Bulk-Operationen

**Nächste Schritte (Produktion):**
1. [ ] **Benchmarks ausführen**: `./build/bench_encryption --benchmark_filter="Schema"` → Zielwerte messen und Ergebnisse dokumentieren
2. [ ] **E2E Tests ausführen**: `./build/themis_tests --gtest_filter="EncryptionE2E.*"` → Ausführung und Resultate dokumentieren; hier nicht ausgeführt
3. **Performance-Tuning**: Falls Overhead >10%, SIMD-Optimierung für AES-GCM prüfen
4. **Production Deployment**: Encryption-Schema aktivieren für Pilot-Collections
5. **Monitoring**: Latenz-Metriken für Encrypt/Decrypt Operations (Prometheus/Grafana)
