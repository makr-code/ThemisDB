/**
 * @file pki_key_provider.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "security/encryption.h"
#include "storage/rocksdb_wrapper.h"
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace themis {
namespace security {

class PKIKeyProvider : public KeyProvider {
public:
    /**
     * @brief Construct a provider whose key authority is the supplied RocksDB.
     * @param db Open RocksDB used for the persistent IKM, active-version state,
     *        and encrypted DEK versions.
     * @param service_id Stable key-derivation and IKM namespace.
     * @throws std::runtime_error if persisted active-version state is missing,
     *         corrupt, or references an unavailable/corrupt DEK.
     * @note No certificate, VCC-PKI client, HSM, or Vault participates in key
     *       derivation or DEK persistence for this provider.
     */
    PKIKeyProvider(std::shared_ptr<themis::RocksDBWrapper> db,
                   const std::string& service_id);
    
    /**
     * @brief Retrieve a DEK or derive a field key using the current DEK.
     * @param key_id Key identifier; "dek" or a "dek_v" prefix selects a DEK.
     * @return The owned key bytes.
     * @throws std::runtime_error if key derivation or retrieval fails.
     * @note Key lookup is serialized with DEK rotation and cache changes.
     */
    std::vector<uint8_t> getKey(const std::string& key_id) override;
    /**
     * @brief Retrieve a DEK version or derive a field key using the current DEK.
     * @param key_id Key identifier; "dek" or a "dek_v" prefix selects a DEK.
     * @param version DEK version, or zero for the current version; ignored for field keys.
     * @return The owned key bytes.
     * @throws std::runtime_error if key derivation or retrieval fails.
     * @note Key lookup is serialized with DEK rotation and cache changes.
     */
    std::vector<uint8_t> getKey(const std::string& key_id, uint32_t version) override;
    uint32_t rotateKey(const std::string& key_id) override;
    std::vector<KeyMetadata> listKeys() override;
    KeyMetadata getKeyMetadata(const std::string& key_id, uint32_t version = 0) override;
    void deleteKey(const std::string& key_id, uint32_t version) override;
    bool hasKey(const std::string& key_id, uint32_t version = 0) override;
    uint32_t createKeyFromBytes(
        const std::string& key_id,
        const std::vector<uint8_t>& key_bytes,
        const KeyMetadata& metadata = KeyMetadata()) override;
    
    /**
     * @brief Atomically persist a new DEK and make its version active.
     * @return The newly active DEK version.
     * @note Previous encrypted DEKs remain persisted and readable.
     */
    uint32_t rotateDEK();
    
    /**
     * @brief Get Current DEKVersion.
     * @return Return value.
     */
    uint32_t getCurrentDEKVersion() const;
    
    /**
     * @brief Get the current data-encryption key for a group.
     * @param[in] group_name Group identifier used to select the key and metadata.
     * @return The current group DEK. If a cache miss's storage read returns no
     *         value, this method generates a key and attempts to persist it.
     * @throws std::exception If metadata parsing, key validation, or a
     *         cryptographic operation or key generation fails.
     * @note This method does not authorize the caller or verify group membership.
     *       Callers must perform that check separately. This is a load-or-create
     *       operation, not a read-only lookup.
     * @note This operation propagates storage read failures and is intended for
     *       callers that explicitly allow provisioning. Read/decrypt callers
     *       must use getExistingGroupDEK().
     * @note Concurrent calls through the same provider instance are serialized
     *       while accessing group-key state.
     */
    std::vector<uint8_t> getGroupDEK(const std::string& group_name);

    /**
     * @brief Retrieve an existing group DEK without creating or writing key state.
     * @param group_name Group identifier used to select the current persisted key.
     * @return The existing current group DEK, or `std::nullopt` when metadata
     *         and key state are confirmed absent.
     * @throws StorageReadException if either storage read fails.
     * @throws std::runtime_error if metadata or encrypted key data is malformed,
     *         or if authenticated decryption fails.
     * @note The persisted records are checked even when an in-memory cache entry
     *       exists, so cache state cannot mask backend or deletion failures.
     * @note This method does not authorize the caller or verify group membership.
     *       It never writes key or metadata records and must be used by
     *       read/decrypt consumers that cannot create keys.
     */
    [[nodiscard]] std::optional<std::vector<uint8_t>>
    getExistingGroupDEK(const std::string& group_name);
    
    /**
     * @brief Rotate Group DEK.
     * @param[in] group_name Name of the group.
     * @return Return value.
     */
    uint32_t rotateGroupDEK(const std::string& group_name);
    
    /**
     * @brief Get Group DEKVersion.
     * @param[in] group_name Name of the group.
     * @return Return value.
     */
    uint32_t getGroupDEKVersion(const std::string& group_name) const;
    
    /**
     * @brief List Groups.
     * @return Return value.
     */
    std::vector<std::string> listGroups() const;

private:
    /**
     * @brief Derive KEK.
     * @return Return value.
     */
    std::vector<uint8_t> deriveKEK();
    /** @brief Load, validate, or initialize the active DEK state. */
    void initializeActiveDEK();
    /** @brief Encrypt a generated or supplied 32-byte DEK for persistence. */
    std::vector<uint8_t> encryptDEK(const std::vector<uint8_t>& dek);
    /** @brief Parse the canonical decimal active-DEK version value. */
    static uint32_t parseActiveDEKVersion(const std::vector<uint8_t>& state);
    /** @brief RocksDB key containing the active DEK version. */
    std::string activeDEKDbKey() const;
    /**
     * @brief Load Or Create DEK.
     * @param[in] version Input parameter.
     * @return Return value.
     * @note Caller holds mu_, except during construction before publication.
     */
    std::vector<uint8_t> loadOrCreateDEK(uint32_t version);
    /**
     * @brief Derive Field Key.
     * @param[in] field_context Input parameter.
     * @return Return value.
     * @note Caller holds mu_.
     */
    std::vector<uint8_t> deriveFieldKey(const std::string& field_context);
    /**
     * @brief Dek Db Key.
     * @param[in] version Input parameter.
     * @return Return value.
     */
    std::string dekDbKey(uint32_t version) const;
    
    /**
     * @brief Load Or Create Group DEK.
     * @param[in] group_name Name of the group.
     * @param[in] version Input parameter.
     * @return Return value.
     */
    std::vector<uint8_t> loadOrCreateGroupDEK(const std::string& group_name, uint32_t version);
    /**
     * @brief Decrypt and validate a persisted group-DEK record.
     * @param encrypted Persisted nonce || ciphertext || authentication-tag bytes.
     * @return The authenticated 32-byte group DEK.
     * @throws std::runtime_error if the record is malformed or authentication fails.
     */
    std::vector<uint8_t> decryptGroupDEKRecord(
        const std::vector<uint8_t>& encrypted) const;
    /**
     * @brief Group Dek Db Key.
     * @param[in] group_name Name of the group.
     * @param[in] version Input parameter.
     * @return Return value.
     */
    std::string groupDekDbKey(const std::string& group_name, uint32_t version) const;
    /**
     * @brief Group Metadata Db Key.
     * @param[in] group_name Name of the group.
     * @return Return value.
     */
    std::string groupMetadataDbKey(const std::string& group_name) const;
    
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::string service_id_;
    bool ikm_created_during_construction_ = false;
    
    mutable std::mutex mu_;
    std::vector<uint8_t> kek_;
    std::unordered_map<uint32_t, std::vector<uint8_t>> dek_cache_; // version -> DEK
    std::unordered_map<std::string, std::vector<uint8_t>> field_key_cache_;
    uint32_t current_dek_version_ = 1;
    
    // Group DEK cache: group_name -> {version -> DEK}
    std::unordered_map<std::string, std::unordered_map<uint32_t, std::vector<uint8_t>>> group_dek_cache_;
    std::unordered_map<std::string, uint32_t> group_versions_; // group_name -> current_version
};

} // namespace security
} // namespace themis
