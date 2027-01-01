/**
 * @file pki_key_provider.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "security/pki_key_provider.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/hkdf_helper.h"

#include <openssl/rand.h>
#include <openssl/evp.h>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <memory>
#include <spdlog/spdlog.h>

namespace themis {
namespace security {

namespace {

std::optional<std::vector<uint8_t>> checkedPkiStorageRead(
    RocksDBWrapper& db, std::string_view key) {
    auto read = db.get(key);
    if (!read) {
        throw StorageReadException(read.error());
    }
    return std::move(read.value());
}

// ── RAII Wrappers for OpenSSL objects ─────────────────────────────────────────
struct PKI_EVP_CIPHER_CTX_Deleter {
    void operator()(EVP_CIPHER_CTX* p) const { if (p) EVP_CIPHER_CTX_free(p); }
};
using PKI_EVP_CIPHER_CTX_ptr = std::unique_ptr<EVP_CIPHER_CTX, PKI_EVP_CIPHER_CTX_Deleter>;

uint32_t parseGroupDEKVersion(const std::vector<uint8_t>& metadata) {
    const std::string encoded(metadata.begin(), metadata.end());
    const auto first_separator = encoded.find('|');
    if (first_separator == std::string::npos || first_separator == 0) {
        throw std::runtime_error("Invalid Group DEK metadata format");
    }

    const auto second_separator = encoded.find('|', first_separator + 1);
    const auto timestamp_end =
        second_separator == std::string::npos ? encoded.size() : second_separator;
    const std::string timestamp_text =
        encoded.substr(first_separator + 1, timestamp_end - first_separator - 1);
    uint64_t timestamp = 0;
    const auto [timestamp_ptr, timestamp_ec] = std::from_chars(
        timestamp_text.data(), timestamp_text.data() + timestamp_text.size(), timestamp);
    if (timestamp_text.empty() || timestamp_ec != std::errc{} ||
        timestamp_ptr != timestamp_text.data() + timestamp_text.size()) {
        throw std::runtime_error("Invalid Group DEK metadata timestamp");
    }
    if (second_separator != std::string::npos &&
        encoded.substr(second_separator + 1) != "rotated") {
        throw std::runtime_error("Invalid Group DEK metadata marker");
    }

    uint32_t version = 0;
    const auto [version_ptr, version_ec] =
        std::from_chars(encoded.data(), encoded.data() + first_separator, version);
    if (version_ec != std::errc{} ||
        version_ptr != encoded.data() + first_separator || version == 0) {
        throw std::runtime_error("Invalid Group DEK metadata version");
    }
    return version;
}

} // anonymous namespace

PKIKeyProvider::PKIKeyProvider(std::shared_ptr<themis::RocksDBWrapper> db,
                               const std::string& service_id)
    : db_(std::move(db))
    , service_id_(service_id) {
    if (!db_) {
        throw std::runtime_error("PKIKeyProvider requires an open RocksDB");
    }

    kek_ = deriveKEK();
    initializeActiveDEK();
}

/**
 * @brief Derive KEK.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: get(), has_value(), hex(), begin(), end(), size(), std::to_string(), reserve().
 */
std::vector<uint8_t> PKIKeyProvider::deriveKEK() {
    // Persistente KEK-Ableitung:
    // Wir speichern ein zufälliges IKM (Initial Key Material) einmalig in RocksDB.
    // Dadurch bleibt der KEK über Neustarts stabil, ohne ein Zertifikat parsen zu müssen.
    // Format: Hex-codierte 32 Bytes unter Key "kek:ikm:{service_id}".
    // NOTE: This function is called during construction before the object is shared,
    // so no locking is needed here. Reads of kek_ after construction use mu_.

    const std::string ikm_db_key = "kek:ikm:" + service_id_;
    std::vector<uint8_t> ikm_raw;
    auto existing_opt = checkedPkiStorageRead(*db_, ikm_db_key);
    if (existing_opt.has_value()) {
        // Decode hex
        const std::string hex(existing_opt->begin(), existing_opt->end());
        if (hex.size() != 64) {
            throw std::runtime_error("Persisted IKM hat unerwartete Länge (" + std::to_string(hex.size()) + ")");
        }
        ikm_raw.reserve(32);
        for (size_t i = 0; i < hex.size(); i += 2) {
            auto byte_str = hex.substr(i, 2);
            uint8_t b = static_cast<uint8_t>(std::stoul(byte_str, nullptr, 16));
            ikm_raw.push_back(b);
        }
    } else {
        // Generiere neues IKM (32 zufällige Bytes) und speichere hex-codiert
        ikm_raw.resize(32);
        if (RAND_bytes(ikm_raw.data(), ikm_raw.size()) != 1) {
            throw std::runtime_error("RAND_bytes für IKM fehlgeschlagen");
        }
        static const char* hex_chars = "0123456789abcdef";
        std::string hex = {};
        hex.reserve(64);
        for (uint8_t b : ikm_raw) {
            hex.push_back(hex_chars[(b >> 4) & 0xF]);
            hex.push_back(hex_chars[b & 0xF]);
        }
        if (!db_->put(
                ikm_db_key,
                std::vector<uint8_t>(hex.begin(), hex.end()))) {
            throw std::runtime_error("Failed to persist local key authority IKM");
        }
        ikm_created_during_construction_ = true;
    }

    // HKDF zur Ableitung des KEK aus IKM + service_id Kontext
    std::string info = "KEK derivation:" + service_id_;
    std::vector<uint8_t> salt; // leerer Salt
    auto kek = utils::HKDFHelper::derive(ikm_raw, salt, info, 32);
    return kek;
}

std::string PKIKeyProvider::dekDbKey(uint32_t version) const {
    return "dek:encrypted:v" + std::to_string(version);
}

std::string PKIKeyProvider::activeDEKDbKey() const {
    return "dek:active-version";
}

uint32_t PKIKeyProvider::parseActiveDEKVersion(
    const std::vector<uint8_t>& state) {
    const std::string encoded(state.begin(), state.end());
    uint32_t version = 0;
    const auto [ptr, ec] =
        std::from_chars(encoded.data(), encoded.data() + encoded.size(), version);
    if (encoded.empty() || ec != std::errc{} ||
        ptr != encoded.data() + encoded.size() || version == 0) {
        throw std::runtime_error("Corrupt active DEK version state");
    }
    return version;
}

std::vector<uint8_t> PKIKeyProvider::encryptDEK(
    const std::vector<uint8_t>& dek) {
    if (dek.size() != 32) {
        throw std::runtime_error("Invalid DEK length");
    }
    std::vector<uint8_t> iv(12);
    if (RAND_bytes(iv.data(), static_cast<int>(iv.size())) != 1) {
        throw std::runtime_error("Failed to generate IV for DEK encryption");
    }

    PKI_EVP_CIPHER_CTX_ptr ctx(EVP_CIPHER_CTX_new());
    if (!ctx ||
        EVP_EncryptInit_ex(
            ctx.get(), EVP_aes_256_gcm(), nullptr, kek_.data(), iv.data()) != 1) {
        throw std::runtime_error("Failed to initialize DEK encryption");
    }

    std::vector<uint8_t> ciphertext(dek.size() + 16);
    int len = 0;
    int final_len = 0;
    if (EVP_EncryptUpdate(
            ctx.get(), ciphertext.data(), &len, dek.data(),
            static_cast<int>(dek.size())) != 1 ||
        EVP_EncryptFinal_ex(ctx.get(), ciphertext.data() + len, &final_len) != 1) {
        throw std::runtime_error("Failed to encrypt DEK");
    }
    ciphertext.resize(len + final_len);

    std::vector<uint8_t> tag(16);
    if (EVP_CIPHER_CTX_ctrl(
            ctx.get(), EVP_CTRL_GCM_GET_TAG,
            static_cast<int>(tag.size()), tag.data()) != 1) {
        throw std::runtime_error("Failed to authenticate encrypted DEK");
    }

    themis::EncryptedBlob blob;
    blob.iv = std::move(iv);
    blob.ciphertext = std::move(ciphertext);
    blob.tag = std::move(tag);
    const auto json = blob.toJson().dump();
    return std::vector<uint8_t>(json.begin(), json.end());
}

void PKIKeyProvider::initializeActiveDEK() {
    const auto active_state = checkedPkiStorageRead(*db_, activeDEKDbKey());
    if (active_state) {
        current_dek_version_ = parseActiveDEKVersion(*active_state);
        const auto encrypted =
            checkedPkiStorageRead(*db_, dekDbKey(current_dek_version_));
        if (!encrypted) {
            throw std::runtime_error(
                "Active DEK version state references a missing DEK");
        }
        loadOrCreateDEK(current_dek_version_);
        return;
    }

    const auto initial_dek =
        checkedPkiStorageRead(*db_, dekDbKey(current_dek_version_));
    if (initial_dek || !ikm_created_during_construction_) {
        throw std::runtime_error(
            "Missing active DEK version state for an initialized provider");
    }

    std::vector<uint8_t> dek(32);
    if (RAND_bytes(dek.data(), static_cast<int>(dek.size())) != 1) {
        throw std::runtime_error("Failed to generate initial random DEK");
    }
    const std::string version_text = std::to_string(current_dek_version_);
    const std::vector<themis::RocksDBWrapper::KeyValuePair> records{
        {dekDbKey(current_dek_version_), encryptDEK(dek)},
        {activeDEKDbKey(),
         std::vector<uint8_t>(version_text.begin(), version_text.end())}
    };
    if (db_->putBatchWithOutcome(records) !=
        themis::RocksDBWrapper::CommitOutcome::Committed) {
        throw std::runtime_error(
            "Failed to atomically persist initial DEK and active version");
    }
    dek_cache_[current_dek_version_] = std::move(dek);
}

/**
 * @brief Load Or Create DEK.
 * @param[in] version Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Caller holds mu_, except during construction before publication.
 */
std::vector<uint8_t> PKIKeyProvider::loadOrCreateDEK(uint32_t version) {
    auto it = dek_cache_.find(version);
    if (it != dek_cache_.end()) {
        return it->second;
    }
     
    // Try load from DB
    auto db_key_str = dekDbKey(version);
    auto encrypted_dek_opt = checkedPkiStorageRead(*db_, db_key_str);
    
    if (encrypted_dek_opt) {
        // Decrypt DEK with KEK using AES-GCM
        try {
            // First, try to parse as EncryptedBlob JSON as produced by EncryptedBlob::toJson()
            themis::EncryptedBlob blob;
            bool parsed = false;
            try {
                auto encrypted_json = nlohmann::json::parse(*encrypted_dek_opt);
                blob = themis::EncryptedBlob::fromJson(encrypted_json);
                parsed = true;
            } catch (...) {
                parsed = false;
            }
            
            // If JSON parsing failed, try legacy/binary format: iv||ciphertext||tag
            if (!parsed) {
                const auto& enc = *encrypted_dek_opt;
                if (enc.size() < 12 + 16) {
                    throw std::runtime_error("Invalid encrypted DEK format");
                }
                blob.iv.assign(enc.begin(), enc.begin() + 12);
                blob.ciphertext.assign(enc.begin() + 12, enc.end() - 16);
                blob.tag.assign(enc.end() - 16, enc.end());
            }
            
            // Decrypt manually with KEK
            PKI_EVP_CIPHER_CTX_ptr ctx(EVP_CIPHER_CTX_new());
            if (!ctx) {
              throw std::runtime_error("Failed to create cipher context");
            }
            
            if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, kek_.data(), blob.iv.data()) != 1) {
                throw std::runtime_error("DecryptInit failed");
            }
            
            std::vector<uint8_t> dek(blob.ciphertext.size());
            int len = 0;
            
            if (EVP_DecryptUpdate(ctx.get(), dek.data(), &len, blob.ciphertext.data(), blob.ciphertext.size()) != 1) {
                throw std::runtime_error("DecryptUpdate failed");
            }
            
            if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, blob.tag.size(), blob.tag.data()) != 1) {
                throw std::runtime_error("Set tag failed");
            }
            
            int final_len = 0;
            if (EVP_DecryptFinal_ex(ctx.get(), dek.data() + len, &final_len) != 1) {
                throw std::runtime_error("DecryptFinal failed (tag mismatch)");
            }
            
            dek.resize(len + final_len);
             
            dek_cache_[version] = dek;
            return dek;
            
        } catch (const std::exception& e) {
            throw std::runtime_error("Failed to decrypt DEK v" + std::to_string(version) + ": " + e.what());
        }
    } else {
        // Generate new DEK (used for explicit version reads only; active
        // versions are created atomically by initializeActiveDEK/rotateDEK).
        std::vector<uint8_t> dek(32); // 256-bit
        if (RAND_bytes(dek.data(), dek.size()) != 1) {
            throw std::runtime_error("Failed to generate random DEK");
        }
        
        const auto encrypted_record = encryptDEK(dek);
        if (!db_->put(db_key_str, encrypted_record)) {
            throw std::runtime_error(
                "Failed to persist generated DEK v" + std::to_string(version));
        }
         
        dek_cache_[version] = dek;
        return dek;
    }
}

/**
 * @brief Derive Field Key.
 * @param[in] field_context Input parameter.
 * @return Return value.
 * @details Caller holds mu_ across lookup, derivation and cache insertion.
 */
std::vector<uint8_t> PKIKeyProvider::deriveFieldKey(const std::string& field_context) {
    auto it = field_key_cache_.find(field_context);
    if (it != field_key_cache_.end()) {
        return it->second;
    }
     
    // Derive from current DEK using HKDF
    auto dek = loadOrCreateDEK(current_dek_version_);
     
    std::string info = "field:" + field_context;
    std::vector<uint8_t> salt;  // Empty salt
    auto field_key = utils::HKDFHelper::derive(dek, salt, info, 32);
     
    field_key_cache_[field_context] = field_key;
    return field_key;
}

/**
 * @brief Get Key.
 * @param[in] key_id Identifier of the key.
 * @return Return value.
 * @details Implements getKey without additional internal calls.
 */
std::vector<uint8_t> PKIKeyProvider::getKey(const std::string& key_id) {
    return getKey(key_id, 0);
}

/**
 * @brief Get Key.
 * @param[in] key_id Identifier of the key.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: lk(), rfind(), loadOrCreateDEK(), deriveFieldKey().
 */
std::vector<uint8_t> PKIKeyProvider::getKey(const std::string& key_id, uint32_t version) {
    std::scoped_lock lk(mu_);
    
    // Special handling for DEK
    if (key_id == "dek" || key_id.rfind("dek_v", 0) == 0) {
        uint32_t v = version > 0 ? version : current_dek_version_;
        return loadOrCreateDEK(v);
    }
    
    // Otherwise derive field key
    return deriveFieldKey(key_id);
}

/**
 * @brief Rotate Key.
 * @param[in] key_id Identifier of the key.
 * @return Return value.
 * @details Calls: rotateDEK(), lk(), erase().
 */
uint32_t PKIKeyProvider::rotateKey(const std::string& key_id) {
    if (key_id == "dek") {
        return rotateDEK();
    }
    
    // For field keys, just regenerate
    std::scoped_lock lk(mu_);
    field_key_cache_.erase(key_id);
    return 1;
}

/**
 * @brief List Keys.
 * @return Return value.
 * @details Calls: lk(), reserve(), size(), push_back().
 */
std::vector<KeyMetadata> PKIKeyProvider::listKeys() {
    std::scoped_lock lk(mu_);
    
    std::vector<KeyMetadata> keys = {};

    keys.reserve(1 + field_key_cache_.size() );
    
    // Add DEK
    KeyMetadata dek_meta;
    dek_meta.key_id = "dek";
    dek_meta.version = current_dek_version_;
    dek_meta.algorithm = "AES-256-GCM";
    dek_meta.status = KeyStatus::ACTIVE;
    keys.push_back(dek_meta);
    
    // Add cached field keys
    for (const auto& [key_id, _] : field_key_cache_) {
        KeyMetadata meta;
        meta.key_id = key_id;
        meta.version = 1;
        meta.algorithm = "AES-256-GCM";
        meta.status = KeyStatus::ACTIVE;
        keys.push_back(meta);
    }
    
    return keys;
}

/**
 * @brief Get Key Metadata.
 * @param[in] key_id Identifier of the key.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: lk().
 */
KeyMetadata PKIKeyProvider::getKeyMetadata(const std::string& key_id, uint32_t version) {
    std::scoped_lock lk(mu_);
    
    KeyMetadata meta;
    meta.key_id = key_id;
    meta.version = version > 0 ? version : (key_id == "dek" ? current_dek_version_ : 1);
    meta.algorithm = "AES-256-GCM";
    meta.status = KeyStatus::ACTIVE;
    
    return meta;
}

/**
 * @brief Delete Key.
 * @param[in] key_id Identifier of the key.
 * @param[in] version Input parameter.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lk(), erase().
 */
void PKIKeyProvider::deleteKey(const std::string& key_id, uint32_t version) {
    // unused parameter
    std::scoped_lock lk(mu_);
    
    if (key_id == "dek") {
        throw std::runtime_error("Cannot delete DEK");
    }
    
    field_key_cache_.erase(key_id);
}

/**
 * @brief Has Key.
 * @param[in] key_id Identifier of the key.
 * @param[in] version Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lk(), find(), end().
 */
bool PKIKeyProvider::hasKey(const std::string& key_id, uint32_t version) {
    std::scoped_lock lk(mu_);
    
    if (key_id == "dek") return true; // DEK always available
    
    if (version == 0) {
        return field_key_cache_.find(key_id) != field_key_cache_.end();
    }
    
    // For specific version, check if it exists
    return field_key_cache_.find(key_id) != field_key_cache_.end();
}

/**
 * @brief Create Key From Bytes.
 * @param[in] key_id Identifier of the key.
 * @param[in] key_bytes Input parameter.
 * @param[in] metadata Input parameter.
 * @return Return value.
 * @details Calls: lk().
 */
uint32_t PKIKeyProvider::createKeyFromBytes(
    const std::string& key_id,
    const std::vector<uint8_t>& key_bytes,
    const KeyMetadata& metadata) {
    // unused parameter
    
    std::scoped_lock lk(mu_);
    field_key_cache_[key_id] = key_bytes;
    return 1;
}

/**
 * @brief Rotate DEK.
 * @return Return value.
 * @details Calls: lk(), loadOrCreateDEK(), clear().
 */
uint32_t PKIKeyProvider::rotateDEK() {
    std::scoped_lock lk(mu_);

    if (current_dek_version_ == std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("DEK version space exhausted");
    }
    const uint32_t new_version = current_dek_version_ + 1;
    std::vector<uint8_t> dek(32);
    if (RAND_bytes(dek.data(), static_cast<int>(dek.size())) != 1) {
        throw std::runtime_error("Failed to generate rotated DEK");
    }
    const auto encrypted_record = encryptDEK(dek);
    const std::string version_text = std::to_string(new_version);
    const std::vector<themis::RocksDBWrapper::KeyValuePair> records{
        {dekDbKey(new_version), encrypted_record},
        {activeDEKDbKey(),
         std::vector<uint8_t>(version_text.begin(), version_text.end())}
    };
    if (db_->putBatchWithOutcome(records) !=
        themis::RocksDBWrapper::CommitOutcome::Committed) {
        throw std::runtime_error(
            "Failed to atomically persist rotated DEK and active version");
    }
    current_dek_version_ = new_version;
    dek_cache_[new_version] = std::move(dek);

    // Clear field key cache (will be re-derived with new DEK)
    field_key_cache_.clear();
    
    return current_dek_version_;
}

uint32_t PKIKeyProvider::getCurrentDEKVersion() const {
    /**
     * @brief Lk.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::scoped_lock lk(mu_);
    return current_dek_version_;
}

// ============================================================================
// Group DEK Management
// ============================================================================

std::string PKIKeyProvider::groupDekDbKey(const std::string& group_name, uint32_t version) const {
    return "key:group:" + group_name + ":v" + std::to_string(version);
}

std::string PKIKeyProvider::groupMetadataDbKey(const std::string& group_name) const {
    return "key:group:" + group_name + ":meta";
}

/**
 * @brief Load Or Create Group DEK.
 * @param[in] group_name Name of the group.
 * @param[in] version Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: groupDekDbKey(), get(), has_value(), size(), nonce(), begin(), ciphertext(), end().
 */
std::vector<uint8_t> PKIKeyProvider::loadOrCreateGroupDEK(const std::string& group_name, uint32_t version) {
    // Try load from DB
    auto db_key_str = groupDekDbKey(group_name, version);
    auto encrypted_dek_opt = checkedPkiStorageRead(*db_, db_key_str);
    
    std::vector<uint8_t> dek;
    
    if (encrypted_dek_opt.has_value()) {
        dek = decryptGroupDEKRecord(*encrypted_dek_opt);
    } else {
        // Generate new Group DEK
        dek.resize(32); // AES-256
        if (RAND_bytes(dek.data(), dek.size()) != 1) {
            throw std::runtime_error("RAND_bytes failed for Group DEK");
        }
        
        // Encrypt with KEK before storing
        std::vector<uint8_t> nonce(12);
        if (RAND_bytes(nonce.data(), nonce.size()) != 1) {
            throw std::runtime_error("RAND_bytes failed for nonce");
        }
        
        std::vector<uint8_t> ciphertext(dek.size());
        std::vector<uint8_t> tag(16);
         
        PKI_EVP_CIPHER_CTX_ptr ctx(EVP_CIPHER_CTX_new());
        if (!ctx) {
          throw std::runtime_error("EVP_CIPHER_CTX_new failed");
        }
         
        if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, kek_.data(), nonce.data()) != 1) {
            throw std::runtime_error("EVP_EncryptInit_ex failed");
        }
         
        int len = 0;
        if (EVP_EncryptUpdate(ctx.get(), ciphertext.data(), &len, dek.data(), dek.size()) != 1) {
            throw std::runtime_error("EVP_EncryptUpdate failed");
        }
         
        int final_len = 0;
        if (EVP_EncryptFinal_ex(ctx.get(), ciphertext.data() + len, &final_len) != 1) {
            throw std::runtime_error("EVP_EncryptFinal_ex failed");
        }
         
        if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag.data()) != 1) {
            throw std::runtime_error("EVP_CIPHER_CTX_ctrl (get tag) failed");
        }
        
        // Store: nonce + ciphertext + tag
        std::vector<uint8_t> encrypted = {};

        encrypted.reserve(nonce.size() + len + final_len + tag.size() );
        encrypted.insert(encrypted.end(), nonce.begin(), nonce.end());
        encrypted.insert(encrypted.end(), ciphertext.begin(), ciphertext.begin() + len + final_len);
        encrypted.insert(encrypted.end(), tag.begin(), tag.end());
        
        db_->put(db_key_str, encrypted);
        
        // Update metadata
        auto meta_key = groupMetadataDbKey(group_name);
        std::string meta_value = std::to_string(version) + "|" + std::to_string(std::time(nullptr));
        db_->put(meta_key, std::vector<uint8_t>(meta_value.begin(), meta_value.end()));
    }
    
    return dek;
}

std::vector<uint8_t> PKIKeyProvider::decryptGroupDEKRecord(
    const std::vector<uint8_t>& encrypted) const {
    constexpr std::size_t nonce_size = 12;
    constexpr std::size_t tag_size = 16;
    if (encrypted.size() != nonce_size + 32 + tag_size) {
        throw std::runtime_error("Invalid encrypted Group DEK format");
    }

    const std::vector<uint8_t> nonce(
        encrypted.begin(), encrypted.begin() + nonce_size);
    const std::vector<uint8_t> ciphertext(
        encrypted.begin() + nonce_size, encrypted.end() - tag_size);
    std::vector<uint8_t> tag(encrypted.end() - tag_size, encrypted.end());

    PKI_EVP_CIPHER_CTX_ptr ctx(EVP_CIPHER_CTX_new());
    if (!ctx) {
        throw std::runtime_error("EVP_CIPHER_CTX_new failed");
    }
    if (EVP_DecryptInit_ex(
            ctx.get(), EVP_aes_256_gcm(), nullptr, kek_.data(), nonce.data()) != 1) {
        throw std::runtime_error("EVP_DecryptInit_ex failed");
    }

    std::vector<uint8_t> dek(ciphertext.size());
    int len = 0;
    if (EVP_DecryptUpdate(
            ctx.get(), dek.data(), &len, ciphertext.data(),
            static_cast<int>(ciphertext.size())) != 1) {
        throw std::runtime_error("EVP_DecryptUpdate failed");
    }
    if (EVP_CIPHER_CTX_ctrl(
            ctx.get(), EVP_CTRL_GCM_SET_TAG, static_cast<int>(tag.size()),
            tag.data()) != 1) {
        throw std::runtime_error("EVP_CIPHER_CTX_ctrl (set tag) failed");
    }

    int final_len = 0;
    if (EVP_DecryptFinal_ex(ctx.get(), dek.data() + len, &final_len) != 1) {
        throw std::runtime_error(
            "Group DEK decryption failed (authentication failed)");
    }
    dek.resize(len + final_len);
    if (dek.size() != 32) {
        throw std::runtime_error("Invalid decrypted Group DEK length");
    }
    return dek;
}

/**
 * @brief Get Group DEK.
 * @param[in] group_name Name of the group.
 * @return Return value.
 * @details Calls: lk(), find(), end(), groupMetadataDbKey(), get(), has_value(), meta_str(), begin().
 */
std::vector<uint8_t> PKIKeyProvider::getGroupDEK(const std::string& group_name) {
    std::scoped_lock lk(mu_);
    
    // Get current version for this group
    uint32_t version = 1;
    auto ver_it = group_versions_.find(group_name);
    if (ver_it != group_versions_.end()) {
        version = ver_it->second;
    } else {
        // Try load from metadata
        auto meta_key = groupMetadataDbKey(group_name);
        auto meta_opt = checkedPkiStorageRead(*db_, meta_key);
        if (meta_opt.has_value()) {
            std::string meta_str(meta_opt->begin(), meta_opt->end());
            size_t pos = meta_str.find('|');
            if (pos != std::string::npos) {
                version = std::stoul(meta_str.substr(0, pos));
            }
        }
        group_versions_[group_name] = version;
    }
    
    // Check cache
    auto& group_cache = group_dek_cache_[group_name];
    auto it = group_cache.find(version);
    if (it != group_cache.end()) {
        return it->second;
    }
    
    // Load or create
    auto dek = loadOrCreateGroupDEK(group_name, version);
    group_cache[version] = dek;
    
    return dek;
}

std::optional<std::vector<uint8_t>>
PKIKeyProvider::getExistingGroupDEK(const std::string& group_name) {
    std::scoped_lock lk(mu_);

    auto metadata =
        checkedPkiStorageRead(*db_, groupMetadataDbKey(group_name));
    if (!metadata) {
        auto orphaned_v1 =
            checkedPkiStorageRead(*db_, groupDekDbKey(group_name, 1));
        if (orphaned_v1) {
            throw std::runtime_error(
                "Group DEK key record exists without metadata");
        }
        return std::nullopt;
    }
    const auto version = parseGroupDEKVersion(*metadata);

    auto encrypted = checkedPkiStorageRead(
        *db_, groupDekDbKey(group_name, version));
    if (!encrypted) {
        throw std::runtime_error(
            "Group DEK metadata exists but the encrypted key record is missing");
    }

    auto dek = decryptGroupDEKRecord(*encrypted);
    group_versions_[group_name] = version;
    group_dek_cache_[group_name][version] = dek;
    return dek;
}

/**
 * @brief Rotate Group DEK.
 * @param[in] group_name Name of the group.
 * @return Return value.
 * @details Calls: lk(), find(), end(), loadOrCreateGroupDEK(), groupMetadataDbKey(), std::to_string(), std::time(), put().
 */
uint32_t PKIKeyProvider::rotateGroupDEK(const std::string& group_name) {
    std::scoped_lock lk(mu_);
    
    // Get current version
    uint32_t current_version = 1;
    auto ver_it = group_versions_.find(group_name);
    if (ver_it != group_versions_.end()) {
        current_version = ver_it->second;
    }
    
    // Increment version
    uint32_t new_version = current_version + 1;
    group_versions_[group_name] = new_version;
    
    // Create new DEK
    auto dek = loadOrCreateGroupDEK(group_name, new_version);
    group_dek_cache_[group_name][new_version] = dek;
    
    // Mark old version as deprecated in metadata
    auto meta_key = groupMetadataDbKey(group_name);
    std::string meta_value = std::to_string(new_version) + "|" + std::to_string(std::time(nullptr)) + "|rotated";
    db_->put(meta_key, std::vector<uint8_t>(meta_value.begin(), meta_value.end()));
    
    return new_version;
}

uint32_t PKIKeyProvider::getGroupDEKVersion(const std::string& group_name) const {
    /**
     * @brief Lk.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::scoped_lock lk(mu_);
    
    auto ver_it = group_versions_.find(group_name);
    if (ver_it != group_versions_.end()) {
        return ver_it->second;
    }
    
    // Try load from DB
    auto meta_key = groupMetadataDbKey(group_name);
    auto meta_opt = checkedPkiStorageRead(*db_, meta_key);
    if (meta_opt.has_value()) {
        std::string meta_str(meta_opt->begin(), meta_opt->end());
        size_t pos = meta_str.find('|');
        if (pos != std::string::npos) {
            return std::stoul(meta_str.substr(0, pos));
        }
    }
    
    return 0; // Group doesn't exist
}

std::vector<std::string> PKIKeyProvider::listGroups() const {
    /**
     * @brief Lk.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::scoped_lock lk(mu_);
    
    std::vector<std::string> groups = {};

    groups.reserve(group_versions_.size());
    
    for (const auto& [group_name, version] : group_versions_) {
        groups.push_back(group_name);
    }
    
    return groups;
}

} // namespace security
} // namespace themis


