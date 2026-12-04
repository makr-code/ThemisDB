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
  - "../../../src/security/ROADMAP.md"
  - "../../../src/security/pki_key_provider.cpp"
  - "../../../include/security/pki_key_provider.h"
Related_Milestone: "DOC-WEEKLY-2026-W49"
---

Exact model backend not verifiable from final document text alone.

# Key-Rotation-Strategie für ThemisDB

**Stand:** 6. April 2026  
**Version:** 1.0.0  
**Kategorie:** Security


## 📑 Inhaltsverzeichnis

- [1. Übersicht](#1-übersicht)
- [2. Vorhandene Infrastruktur](#2-vorhandene-infrastruktur)
- [3. Lazy Re-Encryption](#3-lazy-re-encryption-write-back-on-read)
- [4. Group-DEK Rotation](#4-group-dek-rotation)
- [5. Best Practices](#5-best-practices)

---


## 1. Übersicht

`PKIKeyProvider` kann DEKs innerhalb eines Prozesses rotieren und neu erzeugte
DEKs verschlüsselt in RocksDB speichern. Das belegt weder unterbrechungsfreie
Systemrotation noch die Wiederherstellung der aktiven DEK-Version nach einem
Neustart. Dieses Dokument trennt daher den beobachteten Provider-Mechanismus
von noch offenen Rotations-/Persistenzverträgen.

## 2. Vorhandene Infrastruktur

### 2.1 Komponenten

- **EncryptedBlob.key_version**: Jeder verschlüsselte Blob speichert seine Schlüssel-Version
- **PKIKeyProvider::rotateDEK()**: Erhöht die aktive Version im Provider-Prozess und legt die neue DEK-Wrap-Version in RocksDB ab; aktive Version wird nicht für Neustarts restauriert
- **PKIKeyProvider::rotateGroupDEK(group)**: Rotation für Gruppen-Schlüssel

`current_dek_version_` startet bei 1 im Speicher. Eine Rotation schreibt
neuerstellte DEKs unter Versionsschlüsseln in RocksDB, persistiert aber keinen
aktiven Versionszeiger. Nach erneutem Erzeugen des Providers wird deshalb
Version 1 als aktuell angenommen; vorhandene vN-Datensätze allein stellen die
vorherige aktuelle Version nicht wieder her. Alte Versionen können im laufenden
Provider über Cache oder expliziten Versionszugriff verwendet werden, solange
der gespeicherte Wrap vorhanden und lesbar ist. Für den Neustart-/Altversions-
pfad ist hier kein Ausführungsnachweis vorhanden. Siehe
[Quellvertrag](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract)
und [offene Aufgabe](../../../src/security/ROADMAP.md#in-progress).

### 2.2 Rotation-Ablauf

```cpp
// 1. Neue DEK-Version erstellen
uint32_t new_version = key_provider_->rotateKey("dek");
// → current_dek_version_ steigt im laufenden Provider-Prozess
// → neue zufällige DEK wird gewrappt unter dek:encrypted:vN in RocksDB abgelegt
// → der aktive Versionszeiger wird nicht für einen Neustart persistiert

// 2. Neue Verschlüsselungen nutzen im selben Provider-Prozess die aktuelle Version
auto blob = field_encryption_->encryptWithKey(data, "dek", new_version, key_v2);
// blob.key_version = 2

// 3. Expliziter Zugriff auf eine gespeicherte alte Version ist kein Nachweis,
//    dass nach Neustart die richtige aktive Version wiederhergestellt wurde.
auto plaintext = field_encryption_->decryptWithKey(old_blob, key_v1);
// old_blob.key_version = 1 → nutzt dek_cache_[1]
```

## 3. Lazy Re-Encryption (Write-Back on Read)

### 3.1 Designziel, kein belegter Produktionsablauf

Lazy Re-Encryption/Write-Back ist in dieser Strategie ein Designziel und darf
nicht als allgemein implementierter Produktionsablauf gelesen werden. Der
Quellenabgleich zeigt für den Standard-`content_blob`-Key einen abgeleiteten
Nicht-DEK-Key, dessen Metadaten Version 1 melden; angeforderte
Nicht-DEK-Versionen werden ignoriert. Ein Vergleich mit der aktuellen
DEK-Version belegt deshalb für diesen Pfad keine Rotationserkennung oder
erfolgreiche Migration. Siehe den
[Security-Architekturvertrag](../../../src/security/ARCHITECTURE.md#field-encryption-provider-and-consumer-contract).

### 3.2 Noch zu spezifizierende Arbeit

Vor einer Umsetzung müssen aktive Versionsrestaurierung, alte Schlüssel-
Auswahl, Autorisierung, atomarer Write-Back und Fehlerverhalten spezifiziert
werden. Die messbaren Akzeptanzkriterien stehen in der
[Security-Roadmap](../../../src/security/ROADMAP.md#in-progress); die obige
Pseudocode-Implementierung ist entfernt, da sie nicht als Source-Truth belegt
ist.

### 3.3 Vorteile

✅ **Keine Downtime**: Rotation erfolgt ohne Service-Unterbrechung
✅ **Keine Full-Scan**: Nur gelesene Daten werden migriert (Hot Data zuerst)
✅ **Organisch**: Migration erfolgt bei normaler Nutzung
✅ **Transparenz**: Client merkt nichts von Re-Encryption
✅ **Monitoring**: Key-Version in Blob ermöglicht Progress-Tracking

### 3.4 Monitoring

```bash
# Anzahl noch nicht migrierter Felder
curl "http://localhost:8080/query" -d '{
  "table": "users",
  "predicates": []
}' | jq '.results[] | select(.email_encrypted | contains("\"key_version\":1"))'
```

**Prometheus Metrics (geplant):**
```
# HELP themis_encryption_key_version_distribution Distribution of key versions in use
# TYPE themis_encryption_key_version_distribution gauge
themis_encryption_key_version_distribution{version="1"} 1234
themis_encryption_key_version_distribution{version="2"} 5678
```

## 4. Group-DEK Rotation

### 4.1 Anwendungsfall

**Szenario:** Ein Betreiber rotiert den Group-DEK nach einer
Gruppenmitgliedschaftsänderung. `PKIKeyProvider::rotateGroupDEK()` verwaltet
Gruppen-DEK-Versionen und Metadaten; diese Methode allein belegt weder eine
HTTP-Route noch Mitgliedschaftsautorisierung oder den Entzug des Zugriffs auf
alte Datensätze. Alte Gruppen-DEK-Versionen und Lazy-Re-Encryption dürfen
deshalb nicht als automatisch restart-sicher oder zugriffssicher vorausgesetzt
werden. Die Zugriffspolitik und Tests sind vor operativem Einsatz gegen den
kanonischen [Security-Quellvertrag](../../../src/security/ARCHITECTURE.md) zu
prüfen.

### 4.2 Implementierung

```cpp
// PKIKeyProvider::rotateGroupDEK bereits implementiert
uint32_t PKIKeyProvider::rotateGroupDEK(const std::string& group_name) {
    std::scoped_lock lk(mu_);
    
    // Load current metadata
    auto meta_key = groupMetadataDbKey(group_name);
    auto meta_str_opt = db_->get(meta_key);
    
    uint32_t old_version = 1;
    if (meta_str_opt.has_value()) {
        std::string meta_str(meta_str_opt->begin(), meta_str_opt->end());
        auto pos = meta_str.find('|');
        if (pos != std::string::npos) {
            old_version = std::stoul(meta_str.substr(0, pos));
        }
    }
    
    uint32_t new_version = old_version + 1;
    
    // Create new Group-DEK
    loadOrCreateGroupDEK(group_name, new_version);
    
    // Update metadata
    auto ts = std::chrono::system_clock::now().time_since_epoch().count();
    std::string new_meta = std::to_string(new_version) + "|" + std::to_string(ts);
    db_->put(meta_key, toBytes(new_meta));
    
    // Clear cache
    group_dek_cache_.erase(group_name);
    
    return new_version;
}
```

## 5. Best Practices

### 5.1 Rotation-Frequenz

**Empfehlung:**
- **DEK**: Alle 90 Tage (compliance-driven)
- **Group-DEK**: Bei User-Austritt aus Gruppe (event-driven)
- **KEK/IKM**: Keine Zertifikat-Rotationskopplung für den beschriebenen lokalen HTTP-Key-Pfad belegt; Erneuerungs-/Migrationsregeln müssen separat festgelegt werden.

### 5.2 Migration-Monitoring

**Vor Rotation:**
```bash
# Check: Alle Daten auf aktueller Version?
curl -H "Authorization: Bearer $TOKEN" \
  "http://localhost:8080/metrics" | grep themis_encryption_key_version

# Falls v1 noch > 10% → Warten oder manuellen Full-Scan triggern
```

**Nach Rotation:**
```bash
# Progress tracking
watch -n 60 'curl -s http://localhost:8080/metrics | grep key_version'
```

### 5.3 Alte Schlüssel löschen

**Nach vollständiger Migration:**
```bash
# Verify: Keine v1 Blobs mehr
SELECT COUNT(*) FROM ... WHERE key_version = 1;  # → 0

```

⚠️ **Warnung**: Keine gespeicherten DEKs manuell löschen, solange
Aktivversionswiederherstellung, Altversionslesbarkeit und vollständige
Re-Encryption nicht durch den kanonischen Provider-Vertrag und Tests belegt
sind.

## 6. Roadmap

| Feature | Status | Priorität |
|---------|--------|-----------|
| `PKIKeyProvider::rotateDEK()` | Im Quellcode vorhanden; aktive Version pro Prozess | - |
| `PKIKeyProvider::rotateGroupDEK()` | Im Quellcode vorhanden | - |
| Lazy Re-Encryption | 🟡 Design | Medium |
| Prometheus Metrics | ❌ TODO | Low |
| Automated Migration Job | ❌ TODO | Low |
| Old Key Cleanup API | ❌ TODO | Low |

## 7. Testing

### 7.1 DEK Rotation Test

```cpp
TEST(KeyRotation, DEKRotationPreservesOldData) {
    // 1. Encrypt data with DEK v1
    auto blob_v1 = encrypt("sensitive", "dek", 1, dek_v1);
    
    // 2. Rotate DEK
    uint32_t new_version = provider.rotateKey("dek");
    EXPECT_EQ(new_version, 2);
    
    // 3. Old data still decryptable
    auto decrypted = decrypt(blob_v1, provider.getKey("dek", 1));
    EXPECT_EQ(decrypted, "sensitive");
    
    // 4. New data uses v2
    auto blob_v2 = encrypt("new_data", "dek", new_version, provider.getKey("dek"));
    EXPECT_EQ(blob_v2.key_version, 2);
}
```

### 7.2 Lazy Re-Encryption Test

```cpp
TEST(KeyRotation, LazyReEncryptionOnRead) {
    // Setup: Old encrypted data (v1)
    storage->put("user:1", encrypt_entity_v1());
    
    // Rotate
    provider.rotateKey("dek");
    
    // Read with decrypt=true
    auto resp = GET("/entities/user:1?decrypt=true");
    EXPECT_EQ(resp.status, 200);
    
    // Verify: Data re-encrypted to v2
    auto entity = storage->get("user:1");
    auto blob = parse_encrypted_field(entity, "email");
    EXPECT_EQ(blob.key_version, 2);
}
```

---

**Status:** Prozessinterne DEK-Rotation ist im Quellcode vorhanden; aktive
DEK-Version nach Neustart und Lazy Re-Encryption/Write-Back sind nicht als
erfolgreich belegter End-to-End-Ablauf etabliert. Testquellcode ist kein
Ausführungs- oder Passnachweis; dieser Trace hat keine Runtime-Tests
ausgeführt.
