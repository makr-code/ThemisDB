/**
 * @file adapter_registry.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 92/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/adapter_registry.h"
#include "llm/raii_wrappers.h"
#include "llm/runtime_slot_manager.h"
#include "storage/security_signature.h"
#include "training/adalora_training_pipeline.h"
#include "utils/checksum_utils.h"
#include <spdlog/spdlog.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace themis {
namespace llm {

namespace {

/**
 * @brief Status To String.
 * @param[in] status Input parameter.
 * @return Pointer to the result.
 * @details Implements statusToString without additional internal calls.
 */
const char* statusToString(AdapterMetadata::Status status) {
    switch (status) {
        case AdapterMetadata::Status::TRAINING:
            return "TRAINING";
        case AdapterMetadata::Status::TRAINED:
            return "TRAINED";
        case AdapterMetadata::Status::DEPLOYED:
            return "DEPLOYED";
        case AdapterMetadata::Status::DEPRECATED:
            return "DEPRECATED";
        case AdapterMetadata::Status::FAILED:
            return "FAILED";
    }
    return "TRAINED";
}

/**
 * @brief Status From String.
 * @param[in] status Input parameter.
 * @return Return value.
 * @details Implements statusFromString without additional internal calls.
 */
AdapterMetadata::Status statusFromString(const std::string& status) {
    if (status == "TRAINING") {
      return AdapterMetadata::Status::TRAINING;
    }
    if (status == "TRAINED") {
      return AdapterMetadata::Status::TRAINED;
    }
    if (status == "DEPLOYED") {
      return AdapterMetadata::Status::DEPLOYED;
    }
    if (status == "DEPRECATED") {
      return AdapterMetadata::Status::DEPRECATED;
    }
    if (status == "FAILED") {
      return AdapterMetadata::Status::FAILED;
    }
    return AdapterMetadata::Status::TRAINED;
}

} // namespace

// ============================================================================
// AdapterSignature / AdapterMetadata JSON conversion
// ============================================================================

nlohmann::json AdapterSignature::toJson() const {
    return {
        {"content_hash", content_hash},
        {"signature", signature},
        {"signer_identity", signer_identity},
        {"public_key_pem", public_key_pem},
        {"signing_timestamp", signing_timestamp},
        {"parent_adapter_signature", parent_adapter_signature},
    };
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value().
 */
AdapterSignature AdapterSignature::fromJson(const nlohmann::json& j) {
    AdapterSignature s;
    s.content_hash = j.value("content_hash", "");
    s.signature = j.value("signature", "");
    s.signer_identity = j.value("signer_identity", "");
    s.public_key_pem = j.value("public_key_pem", "");
    s.signing_timestamp = j.value("signing_timestamp", "");
    s.parent_adapter_signature = j.value("parent_adapter_signature", "");
    return s;
}

nlohmann::json AdapterMetadata::toJson() const {
    nlohmann::json j;
    j["adapter_id"] = adapter_id;
    j["task_type"] = task_type;
    j["domain"] = domain;
    j["language"] = language;
    j["role"] = (role == AdapterRole::DRAFT ? "DRAFT" : "GENERAL");
    j["base_model_name"] = base_model_name;
    j["base_model_version"] = base_model_version;
    j["base_model_sha256"] = base_model_sha256;
    j["architecture"] = architecture;
    j["hidden_size"] = hidden_size;
    j["ffn_dimension"] = ffn_dimension;
    j["tokenizer_name"] = tokenizer_name;
    j["storage_path"] = storage_path;
    j["artifact_sha256"] = artifact_sha256;
    j["file_size_bytes"] = file_size_bytes;
    j["format"] = format;
    j["quantization"] = quantization;
    j["status"] = statusToString(status);
    j["created_at"] = created_at;
    j["updated_at"] = updated_at;
    j["signature"] = signature.toJson();
    return j;
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), statusFromString(), contains(), is_object().
 */
AdapterMetadata AdapterMetadata::fromJson(const nlohmann::json& j) {
    AdapterMetadata m;
    m.adapter_id = j.value("adapter_id", "");
    m.task_type = j.value("task_type", "");
    m.domain = j.value("domain", "");
    m.language = j.value("language", "en");

    const std::string role_str = j.value("role", "GENERAL");
    m.role = (role_str == "DRAFT") ? AdapterRole::DRAFT : AdapterRole::GENERAL;

    m.base_model_name = j.value("base_model_name", "");
    m.base_model_version = j.value("base_model_version", "");
    m.base_model_sha256 = j.value("base_model_sha256", "");
    m.architecture = j.value("architecture", "");
    m.hidden_size = j.value("hidden_size", 0);
    m.ffn_dimension = j.value("ffn_dimension", 0);
    m.tokenizer_name = j.value("tokenizer_name", "");
    m.storage_path = j.value("storage_path", "");
    m.artifact_sha256 = j.value("artifact_sha256", "");
    m.file_size_bytes = j.value("file_size_bytes", static_cast<size_t>(0));
    m.format = j.value("format", "GGUF-ST");
    m.quantization = j.value("quantization", "Q4_K_M");
    m.status = statusFromString(j.value("status", "TRAINED"));
    m.created_at = j.value("created_at", "");
    m.updated_at = j.value("updated_at", "");

    if (j.contains("signature") && j["signature"].is_object()) {
        m.signature = AdapterSignature::fromJson(j["signature"]);
    }
    return m;
}

// ============================================================================
// Pimpl
// ============================================================================

struct AdapterRegistry::Impl {
    mutable std::shared_mutex rw_mu;
    // Primary store: adapter_id → metadata
    std::unordered_map<std::string, AdapterMetadata> adapters;
    // Signature store: adapter_id → AdapterSignature
    std::unordered_map<std::string, AdapterSignature> signatures;
    // Hot-load observer callbacks (registration order preserved)
    std::vector<AdapterRegistry::HotLoadCallback> hot_load_callbacks;
};

// ============================================================================
// Constructor / destructor
// ============================================================================

AdapterRegistry::AdapterRegistry(std::shared_ptr<storage::SecuritySignatureManager> sig_manager)
    : sig_manager_(sig_manager)
    , impl_(std::make_unique<Impl>()) {
}

AdapterRegistry::~AdapterRegistry() = default;

// ============================================================================
// Key construction helpers
// ============================================================================

// Key construction helpers.
// These exist as named methods so that a future persistent backend (e.g. RocksDB)
// can override the namespace without changing callers.
std::string AdapterRegistry::makeAdapterKey(const std::string& adapter_id) const {
    return std::string(ADAPTER_KEY_PREFIX) + adapter_id;
}

std::string AdapterRegistry::makeBaseModelIndexKey(const std::string& base_model) const {
    return std::string(BASE_MODEL_INDEX_PREFIX) + base_model;
}

std::string AdapterRegistry::makeDomainIndexKey(const std::string& domain) const {
    return std::string(DOMAIN_INDEX_PREFIX) + domain;
}

// updateIndices is a no-op for the in-memory backend (the maps provide
// full scan capability without secondary indices).
// Reserved for a future persistent backend that maintains explicit index tables.
/**
 * @brief Update Indices.
 * @param[in] param Input parameter.
 * @param[in] bool Input parameter.
 * @details Implements updateIndices without additional internal calls.
 */
void AdapterRegistry::updateIndices(const AdapterMetadata& /*metadata*/, bool /*remove*/) {}

// ============================================================================
// CRUD operations
// ============================================================================

/**
 * @brief Register Adapter.
 * @param[in] metadata Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), lock(), count(), spdlog::warn(), spdlog::debug().
 */
bool AdapterRegistry::registerAdapter(const AdapterMetadata& metadata) {
    if (metadata.adapter_id.empty()) {
        spdlog::error("AdapterRegistry::registerAdapter: adapter_id must not be empty");
        return false;
    }
    std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
    if (impl_->adapters.count(metadata.adapter_id)) {
        spdlog::warn("AdapterRegistry::registerAdapter: adapter '{}' already registered",
                     metadata.adapter_id);
        return false;
    }
    impl_->adapters[metadata.adapter_id] = metadata;
    if (!metadata.signature.content_hash.empty() &&
        !metadata.signature.signature.empty()) {
        impl_->signatures[metadata.adapter_id] = metadata.signature;
    }
    spdlog::debug("AdapterRegistry: registered adapter '{}'", metadata.adapter_id);
    return true;
}

/**
 * @brief Get Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @return Return value.
 * @details Calls: lock(), find(), end().
 */
std::optional<AdapterMetadata> AdapterRegistry::getAdapter(const std::string& adapter_id) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    auto it = impl_->adapters.find(adapter_id);
    if (it == impl_->adapters.end()) {
        return std::nullopt;
    }
    return it->second;
}

/**
 * @brief Update Adapter.
 * @param[in] metadata Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), lock(), find(), end(), spdlog::warn(), spdlog::debug().
 */
bool AdapterRegistry::updateAdapter(const AdapterMetadata& metadata) {
    if (metadata.adapter_id.empty()) {
        spdlog::error("AdapterRegistry::updateAdapter: adapter_id must not be empty");
        return false;
    }
    std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
    auto it = impl_->adapters.find(metadata.adapter_id);
    if (it == impl_->adapters.end()) {
        spdlog::warn("AdapterRegistry::updateAdapter: adapter '{}' not found",
                     metadata.adapter_id);
        return false;
    }
    it->second = metadata;
    spdlog::debug("AdapterRegistry: updated adapter '{}'", metadata.adapter_id);
    return true;
}

/**
 * @brief Delete Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), erase(), spdlog::warn(), spdlog::debug().
 */
bool AdapterRegistry::deleteAdapter(const std::string& adapter_id) {
    std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
    auto erased = impl_->adapters.erase(adapter_id);
    if (erased == 0) {
        spdlog::warn("AdapterRegistry::deleteAdapter: adapter '{}' not found", adapter_id);
        return false;
    }
    impl_->signatures.erase(adapter_id);
    spdlog::debug("AdapterRegistry: deleted adapter '{}'", adapter_id);
    return true;
}

/**
 * @brief List Adapters.
 * @return Return value.
 * @details Calls: lock(), reserve(), size(), push_back().
 */
std::vector<AdapterMetadata> AdapterRegistry::listAdapters() {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> result = {};

    result.reserve(impl_->adapters.size());
    for (const auto& [id, meta] : impl_->adapters) {
        result.push_back(meta);
    }
    return result;
}

/**
 * @brief List Adapters By Base Model.
 * @param[in] base_model Input parameter.
 * @return Return value.
 * @details Calls: lock(), push_back().
 */
std::vector<AdapterMetadata> AdapterRegistry::listAdaptersByBaseModel(
    const std::string& base_model
) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> result = {};

    for (const auto& [id, meta] : impl_->adapters) {
        if (meta.base_model_name == base_model) {
            result.push_back(meta);
        }
    }
    return result;
}

/**
 * @brief List Adapters By Domain.
 * @param[in] domain Input parameter.
 * @return Return value.
 * @details Calls: lock(), push_back().
 */
std::vector<AdapterMetadata> AdapterRegistry::listAdaptersByDomain(
    const std::string& domain
) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> result = {};

    for (const auto& [id, meta] : impl_->adapters) {
        if (meta.domain == domain) {
            result.push_back(meta);
        }
    }
    return result;
}

/**
 * @brief List Adapters By Role.
 * @param[in] role Input parameter.
 * @return Return value.
 * @details Calls: lock(), push_back().
 */
std::vector<AdapterMetadata> AdapterRegistry::listAdaptersByRole(AdapterRole role) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> result = {};

    for (const auto& [id, meta] : impl_->adapters) {
        if (meta.role == role) {
            result.push_back(meta);
        }
    }
    return result;
}

/**
 * @brief Find Draft Adapter For Family.
 * @param[in] model_family Input parameter.
 * @return Return value.
 * @details Calls: empty(), std::transform(), begin(), end(), std::tolower(), lock(), find(), has_value().
 */
std::optional<AdapterMetadata> AdapterRegistry::findDraftAdapterForFamily(
    const std::string& model_family
) {
    if (model_family.empty()) {
        return std::nullopt;
    }

    // Build lowercase copy of family for case-insensitive matching.
    std::string family_lower = model_family;
    std::transform(family_lower.begin(), family_lower.end(),
                   family_lower.begin(), [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });

    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);

    std::optional<AdapterMetadata> best = {};

    for (const auto& [id, meta] : impl_->adapters) {
        if (meta.role != AdapterRole::DRAFT) {
            continue;
        }

        // Case-insensitive substring match on architecture field.
        std::string arch_lower = meta.architecture;
        std::transform(arch_lower.begin(), arch_lower.end(),
                       arch_lower.begin(), [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        if (arch_lower.find(family_lower) == std::string::npos) {
            continue;
        }

        if (!best.has_value()) {
            best = meta;
            continue;
        }

        // Prefer DEPLOYED status over other states.
        const bool meta_deployed = (meta.status == AdapterMetadata::Status::DEPLOYED);
        const bool best_deployed = (best->status == AdapterMetadata::Status::DEPLOYED);
        if (meta_deployed && !best_deployed) {
            best = meta;
            continue;
        }
        if (!meta_deployed && best_deployed) {
            continue;
        }

        // Among equal-status candidates prefer the highest version.
        if (best->version < meta.version) {
            best = meta;
        }
    }

    if (best.has_value()) {
        spdlog::debug("AdapterRegistry::findDraftAdapterForFamily: found '{}' for family '{}'",
                      best->adapter_id, model_family);
    } else {
        spdlog::debug("AdapterRegistry::findDraftAdapterForFamily: no DRAFT adapter for family '{}'",
                      model_family);
    }
    return best;
}

// ============================================================================
// Compatibility validation
// ============================================================================

/**
 * @brief Validate Compatibility.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] base_model Input parameter.
 * @param[in] model_version Input parameter.
 * @return Return value.
 * @details Calls: getAdapter(), push_back(), empty().
 */
AdapterRegistry::ValidationResult AdapterRegistry::validateCompatibility(
    const std::string& adapter_id,
    const std::string& base_model,
    const std::string& model_version
) {
    ValidationResult result;
    auto meta_opt = getAdapter(adapter_id);
    if (!meta_opt) {
        result.compatible = false;
        result.errors.push_back("Adapter '" + adapter_id + "' not found in registry");
        return result;
    }

    const auto& meta = *meta_opt;

    // Check base model name match
    if (!meta.base_model_name.empty() && meta.base_model_name != base_model) {
        result.errors.push_back(
            "Base model mismatch: adapter requires '" + meta.base_model_name +
            "', got '" + base_model + "'");
    }

    // Check version compatibility (exact or empty means "any")
    if (!meta.base_model_version.empty() && meta.base_model_version != model_version) {
        result.warnings.push_back(
            "Base model version mismatch: adapter trained on '" + meta.base_model_version +
            "', running '" + model_version + "'");
    }

    result.compatible = result.errors.empty();
    return result;
}

// ============================================================================
// Signature operations
// ============================================================================

/**
 * @brief Sign Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] private_key Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), count(), spdlog::warn(), storage::SecuritySignatureManager::computeFileHash(), std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), std::strftime(), std::gmtime().
 */
bool AdapterRegistry::signAdapter(const std::string& adapter_id,
                                   const std::string& private_key) {
    std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
    if (!impl_->adapters.count(adapter_id)) {
        spdlog::warn("AdapterRegistry::signAdapter: adapter '{}' not found", adapter_id);
        return false;
    }

    AdapterSignature sig;
    sig.signer_identity = "adapter_registry";
    const auto& metadata = impl_->adapters.find(adapter_id)->second;
    if (metadata.storage_path.empty()) {
        spdlog::warn("AdapterRegistry::signAdapter: adapter '{}' has no artifact path",
                     adapter_id);
        return false;
    }
    sig.content_hash =
        storage::SecuritySignatureManager::computeFileHash(metadata.storage_path);
    if (sig.content_hash.empty()) {
        return false;
    }
    auto now    = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&time_t));
    sig.signing_timestamp = buf;

    // A successful signing operation always requires a real private key.
    if (!private_key.empty()) {
        // BATCH 2: RAII wrapper for BIO - automatically freed at scope exit
        ScopedBIO bio(BIO_new_mem_buf(private_key.data(), static_cast<int>(private_key.size())));
        
        // BATCH 2: RAII wrapper for EVP_PKEY - automatically freed at scope exit
        ScopedEVPKey pkey(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr));

        if (!pkey) {
            spdlog::warn("AdapterRegistry::signAdapter: failed to parse private key for '{}'",
                         adapter_id);
            return false;
        }
        if (EVP_PKEY_is_a(pkey.get(), "ED25519") != 1) {
            spdlog::warn("AdapterRegistry::signAdapter: signing key must be Ed25519");
            return false;
        }
        ScopedBIO public_bio(BIO_new(BIO_s_mem()));
        if (!public_bio ||
            PEM_write_bio_PUBKEY(public_bio.get(), pkey.get()) != 1) {
            spdlog::warn("AdapterRegistry::signAdapter: failed to export public key");
            return false;
        }
        const int public_length = BIO_pending(public_bio.get());
        sig.public_key_pem.resize(static_cast<std::size_t>(public_length));
        if (public_length <= 0 ||
            BIO_read(public_bio.get(), sig.public_key_pem.data(),
                     public_length) != public_length) {
            spdlog::warn("AdapterRegistry::signAdapter: failed to read public key");
            return false;
        }

        // BATCH 2: RAII wrapper for EVP_MD_CTX - automatically freed at scope exit
        ScopedEVPContext ctx(EVP_MD_CTX_new());
        std::string signature_bytes = {};
        bool sign_ok = false;

        if (ctx && EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, pkey.get()) == 1) {
            std::size_t sig_len = 0;
            if (EVP_DigestSign(ctx.get(),
                               nullptr, &sig_len,
                               reinterpret_cast<const unsigned char*>(sig.content_hash.data()),
                               sig.content_hash.size()) == 1) {
                signature_bytes.resize(sig_len);
                if (EVP_DigestSign(ctx.get(),
                                   reinterpret_cast<unsigned char*>(signature_bytes.data()),
                                   &sig_len,
                                   reinterpret_cast<const unsigned char*>(sig.content_hash.data()),
                                   sig.content_hash.size()) == 1) {
                    signature_bytes.resize(sig_len);
                    sign_ok = true;
                }
            }
        }
        // BATCH 2: No manual cleanup needed - RAII destructors handle it automatically
        // bio, pkey, and ctx will be freed here when they go out of scope

        if (!sign_ok) {
            spdlog::warn("AdapterRegistry::signAdapter: Ed25519 sign failed for '{}'",
                         adapter_id);
            return false;
        }

        // Hex-encode the raw signature bytes for storage
        static constexpr char hex[] = "0123456789abcdef";
        std::string hex_sig = {};
        hex_sig.reserve(signature_bytes.size() * 2);
        for (unsigned char c : signature_bytes) {
            hex_sig += hex[(c >> 4) & 0xf];
            hex_sig += hex[c & 0xf];
        }
        sig.signature = "ed25519:" + hex_sig;
    } else {
        spdlog::warn("AdapterRegistry::signAdapter: private key is required for '{}'",
                     adapter_id);
        return false;
    }

    impl_->signatures[adapter_id] = sig;
    impl_->adapters[adapter_id].signature = sig;

    // Persist via SecuritySignatureManager if available
    if (sig_manager_) {
        storage::SecuritySignature stored_sig;
        stored_sig.resource_id = makeAdapterKey(adapter_id);
        stored_sig.hash        = sig.content_hash;
        stored_sig.algorithm   = "Ed25519";
        stored_sig.created_at  = static_cast<uint64_t>(time_t);
        sig_manager_->storeSignature(stored_sig);
    }

    spdlog::debug("AdapterRegistry: signed adapter '{}'", adapter_id);
    return true;
}

/**
 * @brief Verify Signature.
 * @param[in] adapter_id Identifier of the adapter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::debug(), storage::SecuritySignatureManager::computeFileHash().
 */
bool AdapterRegistry::verifySignature(const std::string& adapter_id) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    auto it = impl_->signatures.find(adapter_id);
    if (it == impl_->signatures.end()) {
        spdlog::debug("AdapterRegistry::verifySignature: no signature for '{}'", adapter_id);
        return false;
    }

    // Recompute hash and compare
    const auto metadata = impl_->adapters.find(adapter_id);
    if (metadata == impl_->adapters.end() ||
        metadata->second.storage_path.empty()) {
        return false;
    }
    std::string current_hash =
        storage::SecuritySignatureManager::computeFileHash(metadata->second.storage_path);
    bool valid = (it->second.content_hash == current_hash);
    if (valid) {
        constexpr std::string_view prefix = "ed25519:";
        const auto& encoded = it->second.signature;
        const auto& public_pem = it->second.public_key_pem;
        if (encoded.rfind(prefix.data(), 0) != 0 ||
            ((encoded.size() - prefix.size()) % 2 != 0) ||
            public_pem.empty()) {
            valid = false;
        } else {
            const auto hex_digit = [](char value) -> int {
                if (value >= '0' && value <= '9') return value - '0';
                if (value >= 'a' && value <= 'f') return value - 'a' + 10;
                if (value >= 'A' && value <= 'F') return value - 'A' + 10;
                return -1;
            };
            std::vector<unsigned char> signature_bytes;
            signature_bytes.reserve((encoded.size() - prefix.size()) / 2);
            for (std::size_t index = prefix.size();
                 index < encoded.size(); index += 2) {
                const int high = hex_digit(encoded[index]);
                const int low = hex_digit(encoded[index + 1]);
                if (high < 0 || low < 0) {
                    valid = false;
                    break;
                }
                signature_bytes.push_back(
                    static_cast<unsigned char>((high << 4) | low));
            }
            ScopedBIO bio(BIO_new_mem_buf(
                public_pem.data(), static_cast<int>(public_pem.size())));
            ScopedEVPKey public_key(
                PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr));
            ScopedEVPContext context(EVP_MD_CTX_new());
            valid = valid && public_key && context &&
                EVP_DigestVerifyInit(
                    context.get(), nullptr, nullptr, nullptr,
                    public_key.get()) == 1 &&
                EVP_DigestVerify(
                    context.get(), signature_bytes.data(),
                    signature_bytes.size(),
                    reinterpret_cast<const unsigned char*>(
                        it->second.content_hash.data()),
                    it->second.content_hash.size()) == 1;
        }
    }
    spdlog::debug("AdapterRegistry: signature for '{}' is {}", adapter_id,
                  valid ? "valid" : "invalid");
    return valid;
}

/**
 * @brief Get Signature.
 * @param[in] adapter_id Identifier of the adapter.
 * @return Return value.
 * @details Calls: lock(), find(), end().
 */
std::optional<AdapterSignature> AdapterRegistry::getSignature(const std::string& adapter_id) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    auto it = impl_->signatures.find(adapter_id);
    if (it == impl_->signatures.end()) {
        return std::nullopt;
    }
    return it->second;
}

// ============================================================================
// Version management
// ============================================================================

/**
 * @brief Get Latest Version.
 * @param[in] adapter_base_id Identifier of the adapter base.
 * @return Return value.
 * @details Calls: listVersions(), empty(), back().
 */
std::optional<AdapterMetadata> AdapterRegistry::getLatestVersion(
    const std::string& adapter_base_id
) {
    auto versions = listVersions(adapter_base_id);
    if (versions.empty()) {
        return std::nullopt;
    }
    // Versions are sorted ascending; return the last (latest)
    return versions.back();
}

/**
 * @brief Get Version.
 * @param[in] adapter_base_id Identifier of the adapter base.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: lock(), rfind().
 */
std::optional<AdapterMetadata> AdapterRegistry::getVersion(
    const std::string& adapter_base_id,
    const AdapterVersion& version
) {
    // Use a delimiter-aware prefix check to avoid matching "model_v2" when
    // searching for base id "model" (without a following ':' delimiter).
    std::string prefix = adapter_base_id + ":";
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    for (const auto& [id, meta] : impl_->adapters) {
        if ((meta.adapter_id == adapter_base_id || meta.adapter_id.rfind(prefix, 0) == 0) &&
            meta.version == version) {
            return meta;
        }
    }
    return std::nullopt;
}

/**
 * @brief List Versions.
 * @param[in] adapter_base_id Identifier of the adapter base.
 * @return Return value.
 * @details Calls: lock(), rfind(), push_back(), std::sort(), begin(), end().
 */
std::vector<AdapterMetadata> AdapterRegistry::listVersions(
    const std::string& adapter_base_id
) {
    // Same delimiter-aware prefix check used in getVersion().
    std::string prefix = adapter_base_id + ":";
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> versions = {};

    for (const auto& [id, meta] : impl_->adapters) {
        if (meta.adapter_id == adapter_base_id || meta.adapter_id.rfind(prefix, 0) == 0) {
            versions.push_back(meta);
        }
    }
    // Sort by version ascending
    std::sort(versions.begin(), versions.end(),
              [](const AdapterMetadata& a, const AdapterMetadata& b) {
                  return a.version < b.version;
              });
    return versions;
}

// ============================================================================
// Search and discovery
// ============================================================================

/**
 * @brief Search Adapters.
 * @param[in] criteria Input parameter.
 * @return Return value.
 * @details Calls: lock(), push_back().
 */
std::vector<AdapterMetadata> AdapterRegistry::searchAdapters(
    const SearchCriteria& criteria
) {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    std::vector<AdapterMetadata> result;

    for (const auto& [id, meta] : impl_->adapters) {
        if (criteria.base_model && meta.base_model_name != *criteria.base_model) {
          continue;
        }
        if (criteria.domain     && meta.domain          != *criteria.domain) {
          continue;
        }
        if (criteria.task_type  && meta.task_type        != *criteria.task_type) {
          continue;
        }
        if (criteria.language   && meta.language         != *criteria.language) {
          continue;
        }
        if (criteria.status     && meta.status           != *criteria.status) {
          continue;
        }
        result.push_back(meta);
    }
    return result;
}

// ============================================================================
// Statistics
// ============================================================================

AdapterRegistry::RegistryStats AdapterRegistry::getStats() const {
    std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
    RegistryStats stats;
    stats.total_adapters = impl_->adapters.size();
    stats.signed_adapters = impl_->signatures.size();

    std::unordered_map<std::string, size_t> by_model;
    std::unordered_map<std::string, size_t> by_domain = {};

    for (const auto& [id, meta] : impl_->adapters) {
        by_model[meta.base_model_name]++;
        by_domain[meta.domain]++;
        if (meta.status == AdapterMetadata::Status::DEPLOYED) {
            stats.deployed_adapters++;
        }
    }
    stats.total_base_models            = by_model.size();
    stats.adapters_per_base_model      = std::map<std::string, size_t>(by_model.begin(), by_model.end());
    stats.adapters_per_domain          = std::map<std::string, size_t>(by_domain.begin(), by_domain.end());
    return stats;
}

// ============================================================================
// Provenance Integration
// ============================================================================

/**
 * @brief Attach Provenance.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] record Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), count(), spdlog::warn(), storeProvenance().
 */
bool AdapterRegistry::attachProvenance(const std::string& adapter_id,
                                        const lora::LoRAProvenanceRecord& record) {
    // Verify the adapter exists before accepting provenance
    {
        std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
        if (!impl_->adapters.count(adapter_id)) {
            spdlog::warn("AdapterRegistry::attachProvenance: adapter '{}' not found",
                         adapter_id);
            return false;
        }
    }
    return provenance_mgr_.storeProvenance(adapter_id, record);
}

std::optional<lora::LoRAProvenanceRecord> AdapterRegistry::getProvenanceRecord(
    const std::string& adapter_id) const {
    return provenance_mgr_.getProvenance(adapter_id);
}

/**
 * @brief Record Inference Audit.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] entry Input parameter.
 * @return Return value.
 * @details Calls: appendAuditEntry(), std::move().
 */
lora::InferenceAuditEntry AdapterRegistry::recordInferenceAudit(
    const std::string& adapter_id,
    lora::InferenceAuditEntry entry) {
    return provenance_mgr_.appendAuditEntry(adapter_id, std::move(entry));
}

std::vector<lora::InferenceAuditEntry> AdapterRegistry::getInferenceAuditLog(
    const std::string& adapter_id) const {
    return provenance_mgr_.getAuditLog(adapter_id);
}

bool AdapterRegistry::verifyAuditChain(const std::string& adapter_id) const {
    return provenance_mgr_.verifyAuditChain(adapter_id);
}

// ============================================================================
// Hot-Loading Interface
// ============================================================================

/**
 * @brief Hot Load.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] weights_path Path to the weights.
 * @param[in] metadata Input parameter.
 * @param[in] scale Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), lock(), count(), spdlog::debug(), cb(), spdlog::info().
 */
bool AdapterRegistry::hotLoad(
    const std::string& adapter_id,
    const std::string& weights_path,
    const AdapterMetadata& metadata,
    float scale
) {
    if (adapter_id.empty()) {
        spdlog::error("AdapterRegistry::hotLoad: adapter_id must not be empty");
        return false;
    }
    if (weights_path.empty()) {
        spdlog::error("AdapterRegistry::hotLoad: weights_path must not be empty");
        return false;
    }

    // Register (or update) adapter metadata under an exclusive write lock.
    {
        AdapterMetadata meta = metadata;
        meta.adapter_id   = adapter_id;
        meta.storage_path = weights_path;

        std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
        bool existed = impl_->adapters.count(adapter_id) > 0;
        impl_->adapters[adapter_id] = meta;
        spdlog::debug("AdapterRegistry::hotLoad: {} adapter '{}'",
                      existed ? "updated" : "registered", adapter_id);
    }

    // Snapshot callbacks outside the lock to avoid lock inversion if a
    // callback itself calls back into the registry.
    std::vector<HotLoadCallback> callbacks;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->rw_mu);
        callbacks = impl_->hot_load_callbacks;
    }

    for (const auto& cb : callbacks) {
        if (cb) {
            cb(adapter_id, weights_path, scale);
        }
    }

    spdlog::info("AdapterRegistry: hot-loaded adapter '{}' (path='{}')",
                 adapter_id, weights_path);
    return true;
}

/**
 * @brief Add Hot Load Observer.
 * @param[in] callback Input parameter.
 * @details Calls: spdlog::warn(), lock(), push_back(), std::move(), spdlog::debug(), size().
 */
void AdapterRegistry::addHotLoadObserver(HotLoadCallback callback) {
    if (!callback) {
        spdlog::warn("AdapterRegistry::addHotLoadObserver: null callback ignored");
        return;
    }
    std::unique_lock<std::shared_mutex> lock(impl_->rw_mu);
    impl_->hot_load_callbacks.push_back(std::move(callback));
    spdlog::debug("AdapterRegistry: hot-load observer registered (total: {})",
                  impl_->hot_load_callbacks.size());
}

AdapterRegistryCandidateProvider::AdapterRegistryCandidateProvider(
    std::shared_ptr<AdapterRegistry> registry,
    std::string base_model_id,
    std::string base_model_sha256)
    : registry_(std::move(registry)),
      base_model_id_(std::move(base_model_id)),
      base_model_sha256_(std::move(base_model_sha256)) {
    if (!registry_ || base_model_id_.empty() ||
        base_model_sha256_.size() != 64) {
        throw std::invalid_argument(
            "AdapterRegistry candidate provider requires an exact base model identity");
    }
}

AdapterSelectionResult AdapterRegistryCandidateProvider::selectCandidates(
    const AdapterSelectionInput& input) const {
    AdapterSelectionResult result;
    std::vector<std::pair<float, AdapterCandidate>> ranked;
    for (const auto& metadata : registry_->listAdapters()) {
        if (metadata.status != AdapterMetadata::Status::DEPLOYED ||
            metadata.base_model_name != base_model_id_ ||
            metadata.base_model_sha256 != base_model_sha256_ ||
            metadata.storage_path.empty() ||
            metadata.artifact_sha256.empty() ||
            metadata.file_size_bytes == 0 ||
            (!input.domain_hint.empty() && metadata.domain != input.domain_hint)) {
            continue;
        }
        std::error_code size_error;
        const auto bytes =
            std::filesystem::file_size(metadata.storage_path, size_error);
        if (size_error || bytes != metadata.file_size_bytes ||
            utils::calculateSHA256(metadata.storage_path) !=
                metadata.artifact_sha256 ||
            !registry_->verifySignature(metadata.adapter_id)) {
            continue;
        }
        const float score = static_cast<float>(metadata.quality_metrics.accuracy);
        ranked.push_back({
            score,
            {metadata.adapter_id, score, "adapter_registry", input.tenant}
        });
    }
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& left, const auto& right) {
                  if (left.first != right.first) return left.first > right.first;
                  return left.second.adapter_id < right.second.adapter_id;
              });
    const auto limit = input.top_k == 0
        ? ranked.size()
        : std::min(input.top_k, ranked.size());
    result.candidates.reserve(limit);
    for (std::size_t index = 0; index < limit; ++index) {
        result.candidates.push_back(ranked[index].second);
    }
    if (!result.candidates.empty()) {
        result.selected_adapter_id = result.candidates.front().adapter_id;
        result.reason = "registry-promoted-exact-identity";
    } else {
        result.reason = "no-admitted-exact-identity-candidate";
    }
    return result;
}

struct AdapterLifecycleManager::Impl {
    struct Previous {
        std::string adapter_id;
        RuntimeLoRABindingIdentity binding;
        std::string artifact_path;
        float scale = 1.0F;
    };

    std::shared_ptr<AdapterRegistry> registry;
    RuntimeSlotManager& runtime;
    mutable std::mutex mutex;
    std::unordered_map<std::string, AdapterLifecycleSnapshot> snapshots;
    std::unordered_map<std::string, std::string> active_by_slot;
    std::unordered_map<std::string, float> active_scale_by_slot;
    std::unordered_map<std::string, Previous> previous_by_slot;
    std::unordered_set<std::string> transitioning_slots;

    Impl(std::shared_ptr<AdapterRegistry> registry_in,
         RuntimeSlotManager& runtime_in)
        : registry(std::move(registry_in)), runtime(runtime_in) {
        if (!registry) {
            throw std::invalid_argument(
                "AdapterLifecycleManager requires an AdapterRegistry");
        }
    }
};

AdapterLifecycleManager::AdapterLifecycleManager(
    std::shared_ptr<AdapterRegistry> registry,
    RuntimeSlotManager& runtime)
    : impl_(std::make_unique<Impl>(std::move(registry), runtime)) {}

AdapterLifecycleManager::~AdapterLifecycleManager() = default;

AdapterLifecycleOutcome AdapterLifecycleManager::registerCandidate(
    const training::AdaLoRATrainingResult& result) {
    AdapterLifecycleOutcome outcome;
    if (!result.success || result.adapter_id.empty() ||
        result.adapter_path.empty() || result.artifact_sha256.size() != 64 ||
        result.artifact_bytes == 0 || result.base_model_id.empty() ||
        result.base_model_sha256.size() != 64) {
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = "training result is not a complete successful artifact identity";
        return outcome;
    }
    std::error_code size_error;
    const auto artifact_bytes =
        std::filesystem::file_size(result.adapter_path, size_error);
    if (size_error || artifact_bytes != result.artifact_bytes ||
        utils::calculateSHA256(result.adapter_path) != result.artifact_sha256) {
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = "training artifact changed after export";
        return outcome;
    }

    AdapterMetadata metadata;
    metadata.adapter_id = result.adapter_id;
    metadata.base_model_name = result.base_model_id;
    metadata.base_model_sha256 = result.base_model_sha256;
    metadata.storage_path = result.adapter_path;
    metadata.artifact_sha256 = result.artifact_sha256;
    metadata.file_size_bytes = static_cast<std::size_t>(result.artifact_bytes);
    metadata.format = result.format;
    metadata.architecture = result.model_architecture;
    metadata.quality_metrics.final_loss = result.mean_loss;
    metadata.status = AdapterMetadata::Status::TRAINED;
    if (!impl_->registry->registerAdapter(metadata)) {
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = "adapter identity is already registered";
        return outcome;
    }

    AdapterLifecycleSnapshot snapshot;
    snapshot.adapter_id = result.adapter_id;
    snapshot.state = AdapterLifecycleState::Registered;
    snapshot.artifact_path = result.adapter_path;
    snapshot.base_model_path = result.base_model_path;
    snapshot.base_model_id = result.base_model_id;
    snapshot.artifact_sha256 = result.artifact_sha256;
    snapshot.artifact_bytes = result.artifact_bytes;
    snapshot.base_model_sha256 = result.base_model_sha256;
    snapshot.signature_state = "unsigned";
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->snapshots[result.adapter_id] = std::move(snapshot);
    }
    outcome.success = true;
    outcome.state = AdapterLifecycleState::Registered;
    return outcome;
}

RuntimeSlotOutcome<RuntimeLoRABindingIdentity>
AdapterLifecycleManager::bindingForSlot(
    const std::string& adapter_id,
    const std::string& runtime_slot_id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->snapshots.find(adapter_id);
    if (found == impl_->snapshots.end() || runtime_slot_id.empty() ||
        found->second.state == AdapterLifecycleState::Failed ||
        found->second.state == AdapterLifecycleState::Rejected) {
        return RuntimeSlotOutcome<RuntimeLoRABindingIdentity>::failure(
            RuntimeSlotErrorCode::InvalidLoraBinding,
            "complete registered adapter identity is required for slot binding");
    }
    const auto& snapshot = found->second;
    return RuntimeSlotOutcome<RuntimeLoRABindingIdentity>::success({
        adapter_id,
        snapshot.artifact_sha256,
        runtime_slot_id,
        snapshot.base_model_id,
        snapshot.base_model_sha256,
        snapshot.artifact_bytes
    });
}

AdapterLifecycleOutcome AdapterLifecycleManager::admit(
    const std::string& adapter_id,
    AdapterAdmissionDecision decision) {
    AdapterLifecycleOutcome outcome;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto found = impl_->snapshots.find(adapter_id);
    if (found == impl_->snapshots.end() ||
        found->second.state != AdapterLifecycleState::Registered) {
        outcome.error = "adapter must be a registered lifecycle candidate";
        return outcome;
    }
    if (!decision.approved || decision.policy_id.empty() ||
        decision.admitted_by.empty()) {
        found->second.state = AdapterLifecycleState::Rejected;
        found->second.admission = std::move(decision);
        found->second.detail = "admission policy rejected or incomplete";
        outcome.state = AdapterLifecycleState::Rejected;
        outcome.error = found->second.detail;
        return outcome;
    }
    if (!impl_->registry->verifySignature(adapter_id)) {
        found->second.state = AdapterLifecycleState::Failed;
        found->second.detail = "signature verification failed";
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = found->second.detail;
        return outcome;
    }
    found->second.admission = std::move(decision);
    found->second.signature_state = "verified";
    found->second.state = AdapterLifecycleState::Admitted;
    outcome.success = true;
    outcome.state = AdapterLifecycleState::Admitted;
    return outcome;
}

AdapterLifecycleOutcome AdapterLifecycleManager::promote(
    const std::string& adapter_id,
    const RuntimeLoRABindingIdentity& binding,
    const AdapterPromotionPolicy& policy,
    const float scale) {
    AdapterLifecycleOutcome outcome;
    outcome.binding = binding;
    std::unique_lock<std::mutex> lock(impl_->mutex);
    auto found = impl_->snapshots.find(adapter_id);
    if (found == impl_->snapshots.end() ||
        found->second.state != AdapterLifecycleState::Admitted) {
        outcome.error = "candidate is not admitted";
        return outcome;
    }
    auto metadata = impl_->registry->getAdapter(adapter_id);
    auto signature = impl_->registry->getSignature(adapter_id);
    const auto snapshot = found->second;
    if (!policy.require_exact_slot_binding || policy.policy_id.empty() ||
        policy.trusted_signer_identity.empty() ||
        policy.trusted_public_key_pem.empty() ||
        snapshot.admission.policy_id != policy.policy_id ||
        snapshot.admission.approved == false ||
        !signature ||
        signature->signer_identity != policy.trusted_signer_identity ||
        signature->public_key_pem != policy.trusted_public_key_pem ||
        binding.adapter_id != adapter_id ||
        binding.artifact_sha256 != snapshot.artifact_sha256 ||
        binding.adapter_bytes != snapshot.artifact_bytes ||
        binding.base_model_sha256 != snapshot.base_model_sha256 ||
        !metadata || metadata->base_model_name != binding.base_model_id ||
        metadata->base_model_sha256 != binding.base_model_sha256 ||
        metadata->storage_path != snapshot.artifact_path ||
        metadata->artifact_sha256 != binding.artifact_sha256 ||
        metadata->file_size_bytes != binding.adapter_bytes ||
        !impl_->registry->verifySignature(adapter_id)) {
        found->second.state = AdapterLifecycleState::Failed;
        found->second.detail =
            "promotion blocked by signature, admission, policy or exact identity mismatch";
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = found->second.detail;
        return outcome;
    }

    if (!impl_->transitioning_slots.insert(binding.runtime_slot_id).second) {
        outcome.error = "runtime slot adapter lifecycle transition is already in progress";
        return outcome;
    }
    found->second.state = AdapterLifecycleState::Binding;
    found->second.binding = binding;
    const auto previous_it = impl_->active_by_slot.find(binding.runtime_slot_id);
    Impl::Previous previous;
    bool has_previous = previous_it != impl_->active_by_slot.end() &&
                        previous_it->second != adapter_id;
    if (has_previous) {
        const auto previous_snapshot =
            impl_->snapshots.find(previous_it->second);
        if (previous_snapshot != impl_->snapshots.end()) {
            previous.adapter_id = previous_snapshot->second.adapter_id;
            previous.binding = previous_snapshot->second.binding;
            previous.artifact_path = previous_snapshot->second.artifact_path;
            const auto active_scale =
                impl_->active_scale_by_slot.find(binding.runtime_slot_id);
            previous.scale = active_scale == impl_->active_scale_by_slot.end()
                ? 1.0F : active_scale->second;
        } else {
            has_previous = false;
        }
    }
    lock.unlock();
    const auto loaded =
        impl_->runtime.loadLoRAForSlot(binding, snapshot.artifact_path, scale);
    lock.lock();
    found = impl_->snapshots.find(adapter_id);
    if (!loaded.ok()) {
        impl_->transitioning_slots.erase(binding.runtime_slot_id);
        if (found != impl_->snapshots.end()) {
            found->second.state = AdapterLifecycleState::Failed;
            found->second.detail = loaded.detail;
        }
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = loaded.detail;
        return outcome;
    }

    if (has_previous) {
        const auto unloaded = impl_->runtime.unloadLoRAForSlot(
            binding.runtime_slot_id, previous.adapter_id);
        if (!unloaded.ok()) {
            impl_->transitioning_slots.erase(binding.runtime_slot_id);
            (void)impl_->runtime.unloadLoRAForSlot(
                binding.runtime_slot_id, adapter_id);
            found->second.state = AdapterLifecycleState::Failed;
            found->second.detail =
                "could not retire prior active adapter: " + unloaded.detail;
            outcome.state = AdapterLifecycleState::Failed;
            outcome.error = found->second.detail;
            return outcome;
        }
        auto previous_snapshot = impl_->snapshots.find(previous.adapter_id);
        if (previous_snapshot != impl_->snapshots.end()) {
            previous_snapshot->second.state = AdapterLifecycleState::Admitted;
        }
        impl_->previous_by_slot[binding.runtime_slot_id] = previous;
    } else {
        impl_->previous_by_slot.erase(binding.runtime_slot_id);
    }
    impl_->active_by_slot[binding.runtime_slot_id] = adapter_id;
    impl_->active_scale_by_slot[binding.runtime_slot_id] = scale;
    found->second.state = AdapterLifecycleState::Active;
    AdapterMetadata promoted = *metadata;
    promoted.status = AdapterMetadata::Status::DEPLOYED;
    if (!impl_->registry->updateAdapter(promoted)) {
        (void)impl_->runtime.unloadLoRAForSlot(
            binding.runtime_slot_id, adapter_id);
        impl_->active_by_slot.erase(binding.runtime_slot_id);
        impl_->active_scale_by_slot.erase(binding.runtime_slot_id);
        impl_->transitioning_slots.erase(binding.runtime_slot_id);
        found->second.state = AdapterLifecycleState::Failed;
        found->second.detail = "could not publish promoted registry state";
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = found->second.detail;
        return outcome;
    }
    impl_->transitioning_slots.erase(binding.runtime_slot_id);
    outcome.success = true;
    outcome.state = AdapterLifecycleState::Active;
    return outcome;
}

AdapterLifecycleOutcome AdapterLifecycleManager::rollback(
    const std::string& runtime_slot_id,
    const std::string& reason) {
    AdapterLifecycleOutcome outcome;
    std::unique_lock<std::mutex> lock(impl_->mutex);
    const auto active = impl_->active_by_slot.find(runtime_slot_id);
    if (active == impl_->active_by_slot.end()) {
        outcome.error = "runtime slot has no lifecycle-managed active adapter";
        return outcome;
    }
    if (!impl_->transitioning_slots.insert(runtime_slot_id).second) {
        outcome.error = "runtime slot adapter lifecycle transition is already in progress";
        return outcome;
    }
    const std::string active_id = active->second;
    auto current = impl_->snapshots.find(active_id);
    if (current == impl_->snapshots.end()) {
        impl_->transitioning_slots.erase(runtime_slot_id);
        outcome.error = "active adapter has no lifecycle state";
        return outcome;
    }
    current->second.state = AdapterLifecycleState::RollbackPending;
    current->second.detail = reason;
    auto previous = impl_->previous_by_slot.find(runtime_slot_id);
    const auto previous_value = previous == impl_->previous_by_slot.end()
        ? std::optional<Impl::Previous>{}
        : std::optional<Impl::Previous>{previous->second};
    lock.unlock();
    const auto unloaded =
        impl_->runtime.unloadLoRAForSlot(runtime_slot_id, active_id);
    lock.lock();
    if (!unloaded.ok()) {
        impl_->transitioning_slots.erase(runtime_slot_id);
        current = impl_->snapshots.find(active_id);
        if (current != impl_->snapshots.end()) {
            current->second.state = AdapterLifecycleState::Failed;
            current->second.detail = "rollback unload failed: " + unloaded.detail;
        }
        outcome.state = AdapterLifecycleState::Failed;
        outcome.error = unloaded.detail;
        return outcome;
    }
    impl_->active_by_slot.erase(runtime_slot_id);
    impl_->active_scale_by_slot.erase(runtime_slot_id);
    current = impl_->snapshots.find(active_id);
    if (current != impl_->snapshots.end()) {
        current->second.state = AdapterLifecycleState::RolledBack;
    }
    if (auto metadata = impl_->registry->getAdapter(active_id)) {
        metadata->status = AdapterMetadata::Status::TRAINED;
        (void)impl_->registry->updateAdapter(*metadata);
    }

    if (previous_value) {
        lock.unlock();
        const auto restored = impl_->runtime.loadLoRAForSlot(
            previous_value->binding, previous_value->artifact_path,
            previous_value->scale);
        lock.lock();
        if (!restored.ok()) {
            impl_->transitioning_slots.erase(runtime_slot_id);
            current = impl_->snapshots.find(active_id);
            if (current != impl_->snapshots.end()) {
                current->second.state = AdapterLifecycleState::Failed;
                current->second.detail = "previous adapter restore failed: " + restored.detail;
            }
            outcome.state = AdapterLifecycleState::Failed;
            outcome.error = restored.detail;
            return outcome;
        }
        auto prior_snapshot =
            impl_->snapshots.find(previous_value->adapter_id);
        if (prior_snapshot != impl_->snapshots.end()) {
            prior_snapshot->second.state = AdapterLifecycleState::Active;
        }
        impl_->active_by_slot[runtime_slot_id] = previous_value->adapter_id;
        impl_->active_scale_by_slot[runtime_slot_id] = previous_value->scale;
        outcome.binding = previous_value->binding;
        if (auto metadata =
                impl_->registry->getAdapter(previous_value->adapter_id)) {
            metadata->status = AdapterMetadata::Status::DEPLOYED;
            (void)impl_->registry->updateAdapter(*metadata);
        }
    }
    impl_->previous_by_slot.erase(runtime_slot_id);
    impl_->transitioning_slots.erase(runtime_slot_id);
    outcome.success = true;
    outcome.state = AdapterLifecycleState::RolledBack;
    return outcome;
}

std::optional<AdapterLifecycleSnapshot> AdapterLifecycleManager::snapshot(
    const std::string& adapter_id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->snapshots.find(adapter_id);
    if (found == impl_->snapshots.end()) return std::nullopt;
    return found->second;
}

std::optional<std::string> AdapterLifecycleManager::activeAdapterForSlot(
    const std::string& runtime_slot_id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->active_by_slot.find(runtime_slot_id);
    if (found == impl_->active_by_slot.end()) {
        return std::nullopt;
    }
    return found->second;
}

} // namespace llm
} // namespace themis
