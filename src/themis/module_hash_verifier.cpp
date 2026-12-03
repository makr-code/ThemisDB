/**
 * @file module_hash_verifier.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SHA-256 hash verification for loaded ThemisDB modules.
// Uses OpenSSL EVP_Digest API to compute hashes (same approach as the rest
// of the ThemisDB codebase, e.g. plugin_security.cpp and lora_provenance.cpp).
//
// Roadmap item: Phase 3 – SHA-256 hash verification for loaded modules
// Issue: #2471

#include "themis/module_hash_verifier.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>

namespace themis {
namespace modules {

// ============================================================================
// Static helpers
// ============================================================================

/**
 * @brief Compute SHA256.
 * @param[in] filePath Input parameter.
 * @return Return value.
 * @details Calls: file(), spdlog::warn(), EVP_MD_CTX_new(), spdlog::error(), EVP_DigestInit_ex(), EVP_sha256(), EVP_MD_CTX_free(), read().
 */
std::string ModuleHashVerifier::computeSHA256(const std::string& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) {
        spdlog::warn("ModuleHashVerifier::computeSHA256: cannot open '{}'", filePath);
        return "";
    }

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) {
        spdlog::error("ModuleHashVerifier::computeSHA256: EVP_MD_CTX_new failed");
        return "";
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        spdlog::error("ModuleHashVerifier::computeSHA256: EVP_DigestInit_ex failed");
        return "";
    }

    constexpr std::size_t kBufSize = 32768;
    char buf[kBufSize];
    while (file.read(buf, kBufSize) || file.gcount() > 0) {
        if (EVP_DigestUpdate(ctx, buf, static_cast<std::size_t>(file.gcount())) != 1) {
            EVP_MD_CTX_free(ctx);
            spdlog::error("ModuleHashVerifier::computeSHA256: EVP_DigestUpdate failed");
            return "";
        }
    }

    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int  hashLen = 0;
    if (EVP_DigestFinal_ex(ctx, hash, &hashLen) != 1) {
        EVP_MD_CTX_free(ctx);
        spdlog::error("ModuleHashVerifier::computeSHA256: EVP_DigestFinal_ex failed");
        return "";
    }
    EVP_MD_CTX_free(ctx);

    std::ostringstream ss = {};
    for (unsigned int i = 0; i < hashLen; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<int>(hash[i]);
    }
    return ss.str();
}

/**
 * @brief Verify Hash.
 * @param[in] modulePath Input parameter.
 * @param[in] expectedHash Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: computeSHA256(), empty(), spdlog::error().
 */
bool ModuleHashVerifier::verifyHash(const std::string& modulePath,
                                    const std::string& expectedHash) {
    const std::string computed = computeSHA256(modulePath);
    if (computed.empty()) {
        return false;
    }
    const bool match = (computed == expectedHash);
    if (!match) {
        spdlog::error(
            "ModuleHashVerifier::verifyHash: hash mismatch for '{}': "
            "expected={} got={}",
            modulePath, expectedHash, computed);
    }
    return match;
}

// ============================================================================
// Manifest-driven API
// ============================================================================

/**
 * @brief Load Manifest.
 * @param[in] manifestPath Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: file(), spdlog::error(), is_object(), clear(), items(), is_string(), spdlog::warn(), spdlog::info().
 */
bool ModuleHashVerifier::loadManifest(const std::string& manifestPath) {
    std::ifstream file(manifestPath);
    if (!file) {
        spdlog::error("ModuleHashVerifier::loadManifest: cannot open '{}'",
                      manifestPath);
        return false;
    }

    try {
        nlohmann::json j;
        file >> j;

        if (!j.is_object()) {
            spdlog::error(
                "ModuleHashVerifier::loadManifest: '{}' is not a JSON object",
                manifestPath);
            return false;
        }

        if (j.empty()) {
            spdlog::error(
                "ModuleHashVerifier::loadManifest: '{}' contains no module entries",
                manifestPath);
            return false;
        }

        std::map<std::string, std::string> parsed_manifest;
        for (auto& [name, value] : j.items()) {
            if (!value.is_string()) {
                spdlog::error(
                    "ModuleHashVerifier::loadManifest: non-string hash for key '{}'",
                    name);
                return false;
            }
            const auto hash = value.get<std::string>();
            const bool valid_hash =
                hash.size() == 64 &&
                std::all_of(hash.begin(), hash.end(),
                            [](unsigned char ch) {
                                return (ch >= '0' && ch <= '9') ||
                                       (ch >= 'a' && ch <= 'f');
                            });
            if (name.empty() || !valid_hash) {
                spdlog::error(
                    "ModuleHashVerifier::loadManifest: invalid module/hash entry for '{}'",
                    name);
                return false;
            }
            parsed_manifest.emplace(name, hash);
        }
        manifest_ = std::move(parsed_manifest);

        spdlog::info(
            "ModuleHashVerifier::loadManifest: loaded {} entries from '{}'",
            manifest_.size(), manifestPath);
        return true;
    } catch (const std::exception& e) {
        spdlog::error(
            "ModuleHashVerifier::loadManifest: failed to parse '{}': {}",
            manifestPath, e.what());
        return false;
    }
}

bool ModuleHashVerifier::saveManifest(const std::string& outputPath) const {
    try {
        nlohmann::json j = nlohmann::json::object();
        for (const auto& [name, hash] : manifest_) {
            j[name] = hash;
        }

        /**
         * @brief File.
         * @param[in] outputPath Input parameter.
         * @return Return value.
         */
        std::ofstream file(outputPath);
        if (!file) {
            spdlog::error(
                "ModuleHashVerifier::saveManifest: cannot write to '{}'",
                outputPath);
            return false;
        }
        file << j.dump(2);
        spdlog::info(
            "ModuleHashVerifier::saveManifest: wrote {} entries to '{}'",
            manifest_.size(), outputPath);
        return true;
    } catch (const std::exception& e) {
        spdlog::error(
            "ModuleHashVerifier::saveManifest: failed to write '{}': {}",
            outputPath, e.what());
        return false;
    }
}

/**
 * @brief Add Expected Hash.
 * @param[in] moduleName Input parameter.
 * @param[in] expectedHash Input parameter.
 * @details Calls: spdlog::debug().
 */
void ModuleHashVerifier::addExpectedHash(const std::string& moduleName,
                                         const std::string& expectedHash) {
    manifest_[moduleName] = expectedHash;
    spdlog::debug(
        "ModuleHashVerifier::addExpectedHash: registered '{}' -> {}",
        moduleName, expectedHash);
}

ModuleHashVerificationResult ModuleHashVerifier::verifyModule(
    const std::string& moduleName,
    const std::string& modulePath) const {

    ModuleHashVerificationResult result;

    const auto it = manifest_.find(moduleName);
    if (it == manifest_.end()) {
        result.errorMessage =
            "Module '" + moduleName + "' not found in hash manifest";
        spdlog::warn("ModuleHashVerifier::verifyModule: {}", result.errorMessage);
        return result;
    }
    result.expectedHash = it->second;

    result.computedHash = computeSHA256(modulePath);
    if (result.computedHash.empty()) {
        result.errorMessage =
            "Failed to compute SHA-256 for '" + modulePath + "'";
        spdlog::error("ModuleHashVerifier::verifyModule: {}", result.errorMessage);
        return result;
    }

    if (result.computedHash != result.expectedHash) {
        result.errorMessage =
            "Integrity violation for module '" + moduleName +
            "': expected=" + result.expectedHash +
            " got=" + result.computedHash;
        spdlog::critical("ModuleHashVerifier::verifyModule: {}",
                         result.errorMessage);
        return result;
    }

    result.success = true;
    spdlog::info(
        "ModuleHashVerifier::verifyModule: integrity OK for '{}' ({})",
        moduleName, result.computedHash);
    return result;
}

size_t ModuleHashVerifier::manifestSize() const {
    return manifest_.size();
}

std::optional<std::string> ModuleHashVerifier::getExpectedHash(
    const std::string& moduleName) const {
    const auto it = manifest_.find(moduleName);
    if (it == manifest_.end()) {
        return std::nullopt;
    }
    return it->second;
}

/**
 * @brief Clear Manifest.
 * @details Calls: clear().
 */
void ModuleHashVerifier::clearManifest() {
    manifest_.clear();
}

} // namespace modules
} // namespace themis
