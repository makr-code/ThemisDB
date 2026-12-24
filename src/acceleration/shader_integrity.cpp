/**
 * @file shader_integrity.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.24
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/*
 * Acceleration module — GPU Shader Binary Integrity Verification
 * ==============================================================
 * Verifies the SHA-256 hash of SPIR-V / GLSL shader binaries against a
 * pre-registered expected-hash manifest before any GPU pipeline is created.
 * This prevents tampered or corrupted shaders from reaching the GPU driver.
 *
 * Dispatch chain position
 * -----------------------
 *   VulkanVectorBackend::initialize()           (graphics_backends.cpp)
 *       └─► ShaderIntegrityVerifier::verifyShader(name, bytes)   ← this file
 *               ├─ compute SHA-256 of binary blob (OpenSSL EVP_DigestUpdate)
 *               ├─ compare against expectedHashes_[name]
 *               └─ return Verified / HashMismatch / NotRegistered
 *
 *   OpenGLVectorBackend::compileShader()         (graphics_backends.cpp)
 *       └─► ShaderIntegrityVerifier::verifyShader(name, glsl_source)
 *
 * Manifest loading
 * ----------------
 *   ShaderIntegrityVerifier::loadManifest(path)  — parses "<name> <sha256>" lines
 *   ShaderIntegrityVerifier::registerExpectedHash(name, hex)  — register individual hash
 *
 * Key interfaces implemented / exposed
 * -------------------------------------
 *   ShaderIntegrityVerifier::instance()          — singleton access
 *   ShaderIntegrityVerifier::verifyShader()      — verify bytes against registered hash
 *   ShaderIntegrityVerifier::loadManifest()      — load hash manifest file
 *   ShaderIntegrityVerifier::registerExpectedHash() — register a single hash entry
 *
 * Related files
 * -------------
 *   include/acceleration/shader_integrity.h     — ShaderIntegrityVerifier declaration + VerifyResult
 *   src/acceleration/graphics_backends.cpp      — Vulkan / OpenGL backends that call verifyShader()
 *   src/acceleration/vulkan_backend_full.cpp    — additional Vulkan shader consumers
 *   src/acceleration/SECURITY.md               — "Untrusted kernel code execution" threat entry
 *   src/acceleration/ARCHITECTURE.md           — Section 8 (Security Considerations)
 */

// Public interface
#include "acceleration/shader_integrity.h"

// SHA-256 via OpenSSL (consistent with plugin_security.cpp)
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <memory>
#include <openssl/evp.h>
#include <sstream>

namespace themis {
namespace acceleration {
namespace {

bool isSha256Hex(const std::string& value) {
    return value.size() == 64 &&
           std::all_of(value.begin(), value.end(), [](unsigned char character) {
               return (character >= '0' && character <= '9') ||
                      (character >= 'a' && character <= 'f') ||
                      (character >= 'A' && character <= 'F');
           });
}

} // namespace

// ============================================================================
// Singleton
// ============================================================================

ShaderIntegrityVerifier &ShaderIntegrityVerifier::instance() {
    static ShaderIntegrityVerifier inst;
    return inst;
}

// ============================================================================
// Registration
// ============================================================================

/**
 * @brief Register Expected Hash.
 * @param[in] name Input parameter.
 * @param[in] hexHash Input parameter.
 * @details Calls: lk(), std::move().
 */
void ShaderIntegrityVerifier::registerExpectedHash(const std::string &name, const std::string &hexHash) {
    if (name.empty()) {
        return;
    }

    std::lock_guard<std::mutex> lk(mutex_);
    if (!isSha256Hex(hexHash)) {
        expectedHashes_.erase(name);
        return;
    }

    // Normalise to lower-case
    std::string lower = hexHash;
    for (char &c : lower) {
        if (c >= 'A' && c <= 'F') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    expectedHashes_[name] = std::move(lower);
}

/**
 * @brief Load Manifest.
 * @param[in] manifestPath Input parameter.
 * @return Return value.
 * @details Calls: f(), is_open(), std::getline(), find(), substr(), empty(), ss(), size().
 */
size_t ShaderIntegrityVerifier::loadManifest(const std::string &manifestPath) {
    std::ifstream f(manifestPath);
    if (!f.is_open()) {
        clearRegistry();
        return 0;
    }

    size_t count = 0;
    std::unordered_map<std::string, std::string> manifestHashes;
    std::string line = {};
    while (std::getline(f, line)) {
        // Strip comments and whitespace
        auto comment_pos = line.find('#');
        if (comment_pos != std::string::npos) {
            line = line.substr(0, comment_pos);
        }
        if (line.empty()) {
            continue;
        }

        std::istringstream ss(line);
        std::string name, hash, extra;
        if (!(ss >> name)) {
            continue;
        }
        if (!(ss >> hash) || (ss >> extra) || !isSha256Hex(hash)) {
            clearRegistry();
            return 0;
        }

        std::string lowerHash = hash;
        for (char& character : lowerHash) {
            if (character >= 'A' && character <= 'F') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
        if (!manifestHashes.emplace(name, std::move(lowerHash)).second) {
            clearRegistry();
            return 0;
        }
        ++count;
    }

    if (f.bad() || count == 0) {
        clearRegistry();
        return 0;
    }

    {
        std::lock_guard<std::mutex> lk(mutex_);
        expectedHashes_ = std::move(manifestHashes);
    }
    return count;
}

/**
 * @brief Clear Registry.
 * @details Calls: lk(), clear().
 */
void ShaderIntegrityVerifier::clearRegistry() {
    std::lock_guard<std::mutex> lk(mutex_);
    expectedHashes_.clear();
}

// ============================================================================
// Verification
// ============================================================================

ShaderIntegrityVerifier::VerifyResult ShaderIntegrityVerifier::verify(const std::string &name,
                                                                      const std::vector<uint32_t> &spvWords) const {
    return verify(name,
                  reinterpret_cast<const uint8_t*>(spvWords.data()),
                  spvWords.size() * sizeof(uint32_t));
}

ShaderIntegrityVerifier::VerifyResult ShaderIntegrityVerifier::verify(const std::string &name, const uint8_t *data,
                                                                      size_t byteLen) const {
    VerifyResult result;
    result.name       = name;
    result.actualHash = sha256Hex(data, byteLen);
    if (!isSha256Hex(result.actualHash)) {
        result.message = "Shader '" + name + "' could not be hashed";
        return result;
    }

    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    auto it = expectedHashes_.find(name);
    if (it == expectedHashes_.end()) {
        // No hash registered for this shader
        if (strict_) {
            result.passed  = false;
            result.message = "Shader '" + name
                             + "' has no registered expected hash "
                               "(strict mode enabled)";
        } else {
            result.passed  = true;
            result.message = "Shader '" + name
                             + "' not in integrity registry "
                               "(no-op in non-strict mode)";
        }
        return result;
    }

    result.expectedHash = it->second;
    if (result.actualHash == result.expectedHash) {
        result.passed  = true;
        result.message = "Shader '" + name + "' integrity OK";
    } else {
        result.passed  = false;
        result.message = "Shader '" + name
                         + "' integrity FAILED: "
                           "expected "
                         + result.expectedHash + " got " + result.actualHash;
    }
    return result;
}

// ============================================================================
// SHA-256 utility
// ============================================================================

/**
 * @brief Sha256 Hex.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Calls: EVP_MD_CTX_new(), EVP_DigestInit_ex(), EVP_sha256(), EVP_MD_CTX_free(), EVP_DigestUpdate(), EVP_DigestFinal_ex(), std::setw(), std::setfill().
 */
std::string ShaderIntegrityVerifier::sha256Hex(const uint8_t *data, size_t len) {
    if (len > 0 && data == nullptr) {
        return {};
    }

    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!ctx) {
        return {};
    }

    if (EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) != 1) {
        return {};
    }
    if (len > 0 && EVP_DigestUpdate(ctx.get(), data, len) != 1) {
        return {};
    }

    std::array<unsigned char, EVP_MAX_MD_SIZE> hash{};
    unsigned int hashLen = 0;
    if (EVP_DigestFinal_ex(ctx.get(), hash.data(), &hashLen) != 1 ||
        hashLen != 32) {
        return {};
    }

    std::ostringstream ss = {};
    for (unsigned int i = 0; i < hashLen; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(hash[i]);
    }
    return ss.str();
}

/**
 * @brief Sha256 Hex.
 * @param[in] spvWords Input parameter.
 * @return Return value.
 * @details Calls: data(), size().
 */
std::string ShaderIntegrityVerifier::sha256Hex(const std::vector<uint32_t> &spvWords) {
    return sha256Hex(reinterpret_cast<const uint8_t*>(spvWords.data()),
                     spvWords.size() * sizeof(uint32_t));
}

// ============================================================================
// Misc
// ============================================================================

/**
 * @brief Set Strict Mode.
 * @param[in] strict Input parameter.
 * @details Calls: lk().
 */
void ShaderIntegrityVerifier::setStrictMode(bool strict) {
    std::lock_guard<std::mutex> lk(mutex_);
    strict_ = strict;
}

bool ShaderIntegrityVerifier::strictMode() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return strict_;
}

bool ShaderIntegrityVerifier::isRegistered(const std::string &name) const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return expectedHashes_.count(name) > 0;
}

} // namespace acceleration
} // namespace themis

