/**
 * @file shader_integrity.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.24
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

// ShaderIntegrityVerifier — Phase 4.1 Shader Integrity Verification
//
// Verifies SHA-256 hashes of SPIR-V shader bytes before they are submitted to
// the Vulkan runtime.  This prevents tampered or substituted shaders from
// executing on the GPU.
//
// Usage:
//   // Register expected hashes at startup (e.g. from a signed manifest):
//   ShaderIntegrityVerifier::instance().registerExpectedHash(
//       "l2_distance.comp.spv", "<hex-sha256>");
//
//   // Verify before loading:
//   ShaderIntegrityVerifier::VerifyResult r =
//       ShaderIntegrityVerifier::instance().verify(
//           "l2_distance.comp.spv", spv_bytes);
//   if (!r.passed) throw std::runtime_error(r.message);

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <mutex>

namespace themis {
namespace acceleration {

class ShaderIntegrityVerifier {
public:
    // -------------------------------------------------------------------------
    // Result of a single verification call
    // -------------------------------------------------------------------------
    struct VerifyResult {
        bool        passed  = false;
        std::string name;           // shader file name / identifier
        std::string actualHash;     // SHA-256 hex string of the bytes provided
        std::string expectedHash;   // registered expected hash (empty = not registered)
        std::string message;        // human-readable reason for failure
    };

    // -------------------------------------------------------------------------
    // Singleton access
    // -------------------------------------------------------------------------
    /**
     * @brief Instance.
     * @return Return value.
     */
    static ShaderIntegrityVerifier& instance();

    // Non-copyable, non-movable
    ShaderIntegrityVerifier(const ShaderIntegrityVerifier&) = delete;
    ShaderIntegrityVerifier& operator=(const ShaderIntegrityVerifier&) = delete;

    // -------------------------------------------------------------------------
    // Registration
    // -------------------------------------------------------------------------

    /**
     * @brief Register the expected SHA-256 digest for a shader identifier.
     * @param[in] name Non-empty shader identifier used by verification.
     * @param[in] hexHash Exactly 64 hexadecimal characters; invalid values are ignored.
     */
    void registerExpectedHash(const std::string& name, const std::string& hexHash);

    /**
     * @brief Atomically replace expected shader digests from a manifest.
     * @param[in] manifestPath Path to a text file containing exactly two fields per entry.
     * @return Number of entries loaded, or zero if the file is unavailable, malformed,
     *         or empty.
     * @note Any load failure clears the registry; no partial manifest is trusted.
     */
    size_t loadManifest(const std::string& manifestPath);

    /**
     * @brief Clear Registry.
     */
    void clearRegistry();

    // -------------------------------------------------------------------------
    // Verification
    // -------------------------------------------------------------------------

    /**
     * @brief Verify shader bytes against the registered SHA-256 digest.
     * @param[in] name Registered shader identifier.
     * @param[in] spvWords Shader bytes represented as 32-bit words.
     * @return Passed only when hashing succeeds and the digest matches, or when
     *         the shader is unregistered and strict mode is disabled.
     */
    VerifyResult verify(const std::string& name,
                        const std::vector<uint32_t>& spvWords) const;

    /**
     * @brief Verify shader bytes against the registered SHA-256 digest.
     * @param[in] name Registered shader identifier.
     * @param[in] data Shader bytes; may be null only when byteLen is zero.
     * @param[in] byteLen Number of bytes to verify.
     * @return Passed only when hashing succeeds and the digest matches, or when
     *         the shader is unregistered and strict mode is disabled. Invalid
     *         input and digest failures return a failed result.
     */
    VerifyResult verify(const std::string& name,
                        const uint8_t* data,
                        size_t byteLen) const;

    // -------------------------------------------------------------------------
    // Utility
    // -------------------------------------------------------------------------

    /**
     * @brief Compute the SHA-256 digest as lowercase hexadecimal.
     * @param[in] data Input bytes; may be null only when len is zero.
     * @param[in] len Number of input bytes.
     * @return A 64-character digest, or an empty string if hashing fails or
     *         data is null while len is nonzero.
     */
    static std::string sha256Hex(const uint8_t* data, size_t len);
    /**
     * @brief Sha256 Hex.
     * @param[in] spvWords Input parameter.
     * @return Return value.
     */
    static std::string sha256Hex(const std::vector<uint32_t>& spvWords);

    /**
     * @brief Control whether unregistered shader bytes are rejected.
     * @param[in] strict When true, verification fails if no expected hash is registered.
     * @note Strict verification is enabled by default; disabling it permits unregistered shaders.
     */
    void setStrictMode(bool strict);
    /**
     * @brief Strict Mode.
     * @return True when the operation succeeds.
     */
    bool strictMode() const;

    /**
     * @brief Is Registered.
     * @param[in] name Input parameter.
     * @return True when the operation succeeds.
     */
    bool isRegistered(const std::string& name) const;

private:
    ShaderIntegrityVerifier() = default;
    ~ShaderIntegrityVerifier() = default;

    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::string> expectedHashes_; // name → sha256hex
    bool strict_ = true;
};

} // namespace acceleration
} // namespace themis
