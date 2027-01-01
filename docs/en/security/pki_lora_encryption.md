# PKI-Based LoRA Adapter Encryption

This guide describes how to configure certificate-based encryption for LoRA adapters using the PKIKeyProvider.

## Overview

The PKIKeyProvider name is retained for the LoRA encryption selection, but its
key authority is RocksDB-local. It does not call a PKI client or consume a
certificate/private-key pair. This is suitable for:

- Development and testing environments
- Air-gapped deployments
- Deployments that back up and protect the local RocksDB authority

## Key Derivation Architecture

The PKIKeyProvider uses a 3-tier key hierarchy:

1. **KEK (Key Encryption Key)**: Derived with HKDF-SHA256 from a random IKM persisted once in RocksDB
2. **DEK (Data Encryption Key)**: Random 256-bit AES key, encrypted with KEK and stored in RocksDB
3. **Field Keys**: Derived from DEK using HKDF with field-specific context

This architecture enables:
- **Key versioning**: Multiple DEK versions retained after rotation
- **Persistent encryption**: Keys remain stable across service restarts

## Local Authority Preparation

No certificate generation is required. The supplied RocksDB must be writable
and must be protected, backed up, and restored as the durable local key
authority. Never replace it with an empty database while encrypted adapter
records still exist.

## Configuration

### C++ API Configuration

Configure LoRAStorageService to use PKI encryption:

```cpp
#include "llm/lora_framework/lora_storage_service.h"

// Configure storage service
themis::llm::lora::LoRAStorageService::Config config;
config.backend = themis::llm::lora::LoRAStorageService::Backend::ThemisDB;
config.db = rocksdb_instance;  // Your RocksDB instance

// Enable PKI-based encryption
config.enable_encryption = true;
config.use_pki_for_encryption = true;
// Initialize storage service
themis::llm::lora::LoRAStorageService storage(config);
```

### Configuration File (YAML)

Example YAML configuration:

```yaml
lora_storage:
  backend: themisdb
  collection_name: lora_adapters
  enable_encryption: true
  
  # Select the RocksDB-local PKIKeyProvider (certificate fields are unused)
  use_pki_for_encryption: true
```

### Environment Variables

Configuration can also be provided via environment variables:

```bash
export THEMIS_LORA_ENABLE_ENCRYPTION=true
export THEMIS_LORA_USE_PKI=true
```

## Key State Management

### DEK Rotation

DEK rotation atomically writes the new encrypted DEK and active-version record.
Old encrypted DEK versions remain in RocksDB and are available for decryption
after restart. Certificate rotation is not a PKIKeyProvider operation because
the provider has no certificate authority dependency.

## Security Best Practices

### RocksDB Protection

- Restrict RocksDB filesystem permissions to the ThemisDB service identity.
- Protect the IKM, active-version state, and encrypted DEKs in database backups.
- Never copy an active encryption database without its associated key records.
- Use encrypted storage and operational access controls for RocksDB.

### Fail-Closed State Validation

Provider construction rejects missing or corrupt active-DEK state instead of
silently selecting version 1.

### Key Rotation

Implement a key rotation schedule:
- **Certificate rotation**: Every 365 days (before expiration)
- **DEK rotation**: Every 90 days (optional, for defense in depth)

### Monitoring

Monitor the following metrics:
- Certificate expiration dates
- Encryption operation success/failure rates
- Key derivation latency
- Certificate validation failures

## Troubleshooting

### Error: "Failed to open certificate file"

**Cause**: Certificate file path is incorrect or file doesn't exist.

**Solution**: Verify the file path and permissions:
```bash
ls -la /etc/themis/certs/lora-encryption.crt
```

### Error: "Certificate has expired"

**Cause**: The certificate has passed its expiration date.

**Solution**: Generate a new certificate or obtain a renewed certificate from your CA.

### Error: "Failed to parse X.509 certificate"

**Cause**: Certificate file is corrupted or not in PEM format.

**Solution**: Verify the certificate file:
```bash
openssl x509 -in /etc/themis/certs/lora-encryption.crt -text -noout
```

### Error: "PKI encryption enabled but pki_cert_path is not configured"

**Cause**: `use_pki_for_encryption` is true but certificate path is not set.

**Solution**: Configure both certificate and private key paths:
```cpp
config.pki_cert_path = "/path/to/cert.crt";
config.pki_private_key_path = "/path/to/key.key";
```

## Performance Considerations

PKI-based encryption performance:

- **KEK derivation**: ~5ms (one-time at startup)
- **DEK loading**: ~2ms (cached after first load)
- **Encryption**: ~0.5ms per 1KB (AES-256-GCM)
- **Decryption**: ~0.5ms per 1KB (AES-256-GCM)

The PKIKeyProvider caches derived keys, so performance impact is minimal after initialization.

## Comparison with Other Providers

| Feature | PKIKeyProvider | VaultKeyProvider | HSMProvider | MockKeyProvider |
|---------|---------------|------------------|-------------|-----------------|
| External dependency | None | Vault server | HSM hardware | None |
| Certificate-based | Yes | No | Optional | No |
| Production-ready | Yes | Yes | Yes | **No** |
| Key rotation | Manual | Automatic | Manual | N/A |
| Offline operation | Yes | No | Yes | Yes |
| Complexity | Low | Medium | High | Low |

## References

- [OpenSSL X.509 Documentation](https://www.openssl.org/docs/man1.1.1/man3/X509_new.html)
- [HKDF (RFC 5869)](https://tools.ietf.org/html/rfc5869)
- [AES-GCM (NIST SP 800-38D)](https://csrc.nist.gov/publications/detail/sp/800-38d/final)
- ThemisDB Security Documentation

---

**Last Updated**: April 2026
**Version**: 1.0
